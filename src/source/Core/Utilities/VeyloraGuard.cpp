#include "stdafx.h"
#include "Core/Utilities/VeyloraGuard.h"

#include "Core/Content/ContentStore.h"
#include "Core/Platform/Quit.h"
#include "Core/Utilities/Log/MuLogger.h"
#include "Core/Utilities/VeyloraSha256.h"
#include "Network/Server/WSclient.h"
#include "VeyloraGuardKey.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <cwctype>
#include <filesystem>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#ifdef _WIN32
#include <softpub.h>
#include <tlhelp32.h>
#include <wintrust.h>
#if defined(_MSC_VER) && (defined(_M_X64) || defined(_M_IX86))
#include <intrin.h>
#endif
#endif

extern BOOL g_bGameServerConnected;

namespace
{
constexpr std::array<BYTE, 4> kSerialMagic = {0xF3, 0xE2, 0x97, 0x93};
constexpr uint32_t kHeartbeatSalt = 0x5645594Cu; // "VEYL"
constexpr uint8_t kGuardPacketCode = 0xFAu;
constexpr uint8_t kNonceSubCode = 0x01u;
[[maybe_unused]] constexpr uint8_t kHeartbeatSubCode = 0x02u;
constexpr size_t kNonceLength = 16;
[[maybe_unused]] constexpr size_t kMacLength = 16;
constexpr size_t kDigestLength = 32;
constexpr size_t kNoncePacketLength = 4 + kNonceLength + 1;
[[maybe_unused]] constexpr size_t kHeartbeatPacketLength = 4 + 4 + 1 + kDigestLength + kMacLength;

[[maybe_unused]] constexpr uint8_t kFlagFilesOk = 0x01u;
[[maybe_unused]] constexpr uint8_t kFlagDebugger = 0x02u;
[[maybe_unused]] constexpr uint8_t kFlagInjectedModule = 0x04u;
constexpr uint8_t kFlagCodeTampered = 0x08u;
[[maybe_unused]] constexpr uint8_t kFlagBlacklistedTool = 0x10u;
[[maybe_unused]] constexpr uint8_t kFlagClockTampered = 0x20u;

constexpr uint64_t kHeartbeatIntervalMs = 20000;
constexpr uint64_t kScanIntervalMs = 5000;

template <typename CharT, size_t N, uint8_t Key> struct ObfStr
{
    std::array<CharT, N> data{};

    constexpr explicit ObfStr(const CharT (&str)[N])
    {
        for (size_t i = 0; i < N; ++i)
        {
            const CharT mask = static_cast<CharT>(static_cast<uint8_t>(Key ^ (i * 31u + 17u)));
            data[i] = static_cast<CharT>(str[i] ^ mask);
        }
    }

    std::basic_string<CharT> Decode() const
    {
        std::basic_string<CharT> out;
        out.resize(N - 1);
        for (size_t i = 0; i + 1 < N; ++i)
        {
            const CharT mask = static_cast<CharT>(static_cast<uint8_t>(Key ^ (i * 31u + 17u)));
            out[i] = static_cast<CharT>(data[i] ^ mask);
        }
        return out;
    }
};

#define VEYLORA_OBF_A(lit)                                                                                             \
    (                                                                                                                  \
        []() -> std::string                                                                                            \
        {                                                                                                              \
            constexpr ObfStr<char, sizeof(lit), 0x5Au> s(lit);                                                         \
            return s.Decode();                                                                                         \
        }())

#define VEYLORA_OBF_W(lit)                                                                                             \
    (                                                                                                                  \
        []() -> std::wstring                                                                                           \
        {                                                                                                              \
            constexpr ObfStr<wchar_t, sizeof(lit) / sizeof(wchar_t), 0xA5u> s(lit);                                    \
            return s.Decode();                                                                                         \
        }())

std::mutex g_guardMutex;
std::condition_variable g_guardCv;
std::thread g_guardThread;
std::atomic<bool> g_initialized{false};
std::atomic<bool> g_stopping{false};
std::atomic<bool> g_filesOk{true};
std::atomic<uint8_t> g_detectedReason{0};
std::atomic<uint8_t> g_detectedFlags{0};
std::atomic<uint8_t> g_heartbeatCounter{0};

std::mutex g_sessionMutex;
std::array<uint8_t, kNonceLength> g_sessionNonce{};
bool g_hasSessionNonce = false;
bool g_serverUsesSecureGuard = false;
uint32_t g_secureCounter = 1;

std::mutex g_digestMutex;
std::array<uint8_t, kDigestLength> g_filesSha256{};
bool g_hasFilesSha256 = false;

uint64_t g_expectedFilesDigest = 0;
bool g_cheatActionTriggered = false;
uint64_t g_lastHeartbeatMs = 0;

std::array<BYTE, 12> g_hwidBytes12{};
std::once_flag g_hwidOnce;

#ifdef _WIN32
std::array<uint8_t, 32> g_baselineTextHash{};
bool g_hasBaselineTextHash = false;
std::set<std::wstring> g_baselineModules;
std::wstring g_gameDirLower;
HANDLE g_mainThreadHandle = nullptr;
#endif

void Fnv1aUpdate(uint64_t& h, const void* data, size_t len)
{
    const auto* bytes = static_cast<const uint8_t*>(data);
    for (size_t i = 0; i < len; ++i)
    {
        h ^= bytes[i];
        h *= 1099511628211ULL;
    }
}

uint32_t ComputeTokenForMeta(const BYTE hwid12[12], uint8_t meta)
{
    uint32_t hash = 2166136261u ^ kHeartbeatSalt;
    for (int i = 0; i < 12; ++i)
    {
        hash ^= hwid12[i];
        hash *= 16777619u;
    }

    hash ^= meta;
    hash *= 16777619u;
    hash ^= (hash >> 15);
    hash *= 0x85EBCA6Bu;
    hash ^= (hash >> 13);
    hash *= 0xC2B2AE35u;
    hash ^= (hash >> 16);
    return (hash & 0xFFFFFF00u) | meta;
}

uint64_t NowMonotonicMs()
{
    return static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch())
            .count());
}

void SetDetection(uint8_t reason, uint8_t flagBit)
{
    g_detectedFlags.fetch_or(flagBit, std::memory_order_acq_rel);
    uint8_t expected = 0;
    g_detectedReason.compare_exchange_strong(expected, reason, std::memory_order_acq_rel);
}

void EnsureHwidComputed()
{
    std::call_once(g_hwidOnce,
                   []
                   {
                       uint64_t h1 = 14695981039346656037ULL;
                       uint64_t h2 = 0x9E3779B97F4A7C15ULL;

#ifdef _WIN32
                       const std::wstring regPath = VEYLORA_OBF_W(L"SOFTWARE\\Microsoft\\Cryptography");
                       const std::wstring valueName = VEYLORA_OBF_W(L"MachineGuid");
                       HKEY hKey = nullptr;
                       if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, regPath.c_str(), 0, KEY_READ | KEY_WOW64_64KEY, &hKey) ==
                           ERROR_SUCCESS)
                       {
                           wchar_t guidBuf[128]{};
                           DWORD bufSize = sizeof(guidBuf);
                           DWORD type = 0;
                           if (RegQueryValueExW(hKey, valueName.c_str(), nullptr, &type,
                                                reinterpret_cast<LPBYTE>(guidBuf), &bufSize) == ERROR_SUCCESS &&
                               bufSize > 0)
                           {
                               Fnv1aUpdate(h1, guidBuf, bufSize);
                               Fnv1aUpdate(h2, guidBuf, bufSize);
                           }
                           RegCloseKey(hKey);
                       }

                       DWORD volumeSerial = 0;
                       if (GetVolumeInformationW(L"C:\\", nullptr, 0, &volumeSerial, nullptr, nullptr, nullptr, 0))
                       {
                           Fnv1aUpdate(h1, &volumeSerial, sizeof(volumeSerial));
                       }

#if defined(_MSC_VER) && (defined(_M_X64) || defined(_M_IX86))
                       int cpuInfo[4]{};
                       __cpuid(cpuInfo, 0);
                       Fnv1aUpdate(h2, cpuInfo, sizeof(cpuInfo));
                       __cpuid(cpuInfo, 1);
                       cpuInfo[1] &= 0x00FFFFFF; // mask variable APIC ID
                       Fnv1aUpdate(h2, cpuInfo, sizeof(cpuInfo));
#endif
#else
                       const std::string fallbackSeed = VEYLORA_OBF_A("VeyloraNonWin32Fallback");
                       Fnv1aUpdate(h1, fallbackSeed.data(), fallbackSeed.size());
                       Fnv1aUpdate(h2, fallbackSeed.data(), fallbackSeed.size());
#endif

                       // Guarantee non-zero 12-byte fingerprint
                       h1 ^= 0x5645594C4F524131ULL;
                       h2 ^= 0x4755415244323032ULL;
                       std::memcpy(g_hwidBytes12.data(), &h1, 8);
                       std::memcpy(g_hwidBytes12.data() + 8, &h2, 4);

                       bool allZero = true;
                       for (BYTE b : g_hwidBytes12)
                       {
                           if (b != 0)
                           {
                               allZero = false;
                               break;
                           }
                       }
                       if (allZero)
                       {
                           g_hwidBytes12[0] = 0x56;
                       }
                   });
}

bool CheckCriticalDataFiles()
{
    static constexpr const char* kCriticalFiles[] = {
        "Data/World1/EncTerrain1.att",
        "Data/World7/EncTerrain7.att",
        "Data/World31/EncTerrain31.att",
        "Data/Items/Group12_Wing.json",
    };

    if (Content::List("Data").empty())
    {
        return true;
    }

    for (const char* rawPath : kCriticalFiles)
    {
        const auto path = Content::Path::From(rawPath);
        if (!path || !Content::Exists(*path))
        {
            return false;
        }
    }

    return true;
}

#ifdef _WIN32
std::atomic<bool> g_terminationNoticeShown{false};

std::wstring Utf8ToWide(const std::string& utf8)
{
    if (utf8.empty())
    {
        return {};
    }
    const int needed = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
    if (needed <= 0)
    {
        return {};
    }
    std::wstring wide(static_cast<size_t>(needed), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), wide.data(), needed);
    return wide;
}

std::wstring ToLowerCopy(const wchar_t* text)
{
    std::wstring s(text);
    for (wchar_t& ch : s)
    {
        if (ch >= L'A' && ch <= L'Z')
        {
            ch = static_cast<wchar_t>(ch + (L'a' - L'A'));
        }
    }
    return s;
}

bool ContainsBlacklistedName(const std::wstring& lowerText)
{
    // clang-format off
    static const std::vector<std::wstring> kBlacklist = {
        VEYLORA_OBF_W(L"cheat engine"),   VEYLORA_OBF_W(L"cheatengine"),    VEYLORA_OBF_W(L"x64dbg"),
        VEYLORA_OBF_W(L"x32dbg"),         VEYLORA_OBF_W(L"ollydbg"),        VEYLORA_OBF_W(L"wpe pro"),
        VEYLORA_OBF_W(L"wpepro"),         VEYLORA_OBF_W(L"hastymu"),        VEYLORA_OBF_W(L"muproxy"),
        VEYLORA_OBF_W(L"mu proxy"),       VEYLORA_OBF_W(L"process hacker"), VEYLORA_OBF_W(L"processhacker"),
        VEYLORA_OBF_W(L"artmoney"),       VEYLORA_OBF_W(L"hithack"),        VEYLORA_OBF_W(L"speedhack"),
        VEYLORA_OBF_W(L"cpoint"),         VEYLORA_OBF_W(L"cpotion"),        VEYLORA_OBF_W(L"xpotion"),
        VEYLORA_OBF_W(L"mupot"),          VEYLORA_OBF_W(L"autoqwe"),        VEYLORA_OBF_W(L"qweclicker"),
        VEYLORA_OBF_W(L"autoclicker"),    VEYLORA_OBF_W(L"auto clicker"),   VEYLORA_OBF_W(L"auto-clicker"),
        VEYLORA_OBF_W(L"autopot"),        VEYLORA_OBF_W(L"auto pot"),       VEYLORA_OBF_W(L"auto-pot"),
        VEYLORA_OBF_W(L"autohotkey"),     VEYLORA_OBF_W(L"combobot"),       VEYLORA_OBF_W(L"combo bot"),
        VEYLORA_OBF_W(L"muclicker"),      VEYLORA_OBF_W(L"mu clicker"),     VEYLORA_OBF_W(L"eliteclicker"),
        VEYLORA_OBF_W(L"tinytask"),       VEYLORA_OBF_W(L"macro recorder"), VEYLORA_OBF_W(L"clickermann"),
        VEYLORA_OBF_W(L"fastclicker"),    VEYLORA_OBF_W(L"pulover"),        VEYLORA_OBF_W(L"jitbit"),
        VEYLORA_OBF_W(L"keyran"),         VEYLORA_OBF_W(L"botmek"),         VEYLORA_OBF_W(L"scylla"),
        VEYLORA_OBF_W(L"extreme injector"),
    };
    // clang-format on

    for (const auto& sig : kBlacklist)
    {
        if (lowerText.find(sig) != std::wstring::npos)
        {
            return true;
        }
    }
    return false;
}

bool CheckPebAndBreakpoints()
{
#if defined(_MSC_VER) && (defined(_M_X64) || defined(_M_IX86))
#ifdef _M_X64
    const uint8_t* peb = reinterpret_cast<const uint8_t*>(__readgsqword(0x60));
    if (peb != nullptr)
    {
        if (peb[0x02] != 0)
        {
            return true;
        }
        const uint32_t ntGlobalFlag = *reinterpret_cast<const uint32_t*>(peb + 0xBC);
        if ((ntGlobalFlag & 0x70u) != 0)
        {
            return true;
        }
    }
#else
    const uint8_t* peb = reinterpret_cast<const uint8_t*>(__readfsdword(0x30));
    if (peb != nullptr)
    {
        if (peb[0x02] != 0)
        {
            return true;
        }
        const uint32_t ntGlobalFlag = *reinterpret_cast<const uint32_t*>(peb + 0x68);
        if ((ntGlobalFlag & 0x70u) != 0)
        {
            return true;
        }
    }
#endif
#endif

    CONTEXT ctx{};
    ctx.ContextFlags = CONTEXT_DEBUG_REGISTERS;
    if (GetThreadContext(GetCurrentThread(), &ctx))
    {
        if (ctx.Dr0 != 0 || ctx.Dr1 != 0 || ctx.Dr2 != 0 || ctx.Dr3 != 0)
        {
            return true;
        }
    }

    if (g_mainThreadHandle != nullptr)
    {
        CONTEXT mainCtx{};
        mainCtx.ContextFlags = CONTEXT_DEBUG_REGISTERS;
        if (GetThreadContext(g_mainThreadHandle, &mainCtx))
        {
            if (mainCtx.Dr0 != 0 || mainCtx.Dr1 != 0 || mainCtx.Dr2 != 0 || mainCtx.Dr3 != 0)
            {
                return true;
            }
        }
    }

    return false;
}

bool ComputeSelfTextSectionHash(std::array<uint8_t, 32>& outHash)
{
    HMODULE mod = GetModuleHandleW(nullptr);
    if (mod == nullptr)
    {
        return false;
    }

    const auto* base = reinterpret_cast<const uint8_t*>(mod);
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE)
    {
        return false;
    }

    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE)
    {
        return false;
    }

    const auto* sec = IMAGE_FIRST_SECTION(nt);
    for (WORD i = 0; i < nt->FileHeader.NumberOfSections; ++i, ++sec)
    {
        if (std::memcmp(sec->Name, ".text", 5) == 0 && sec->Name[5] == '\0')
        {
            const size_t size = sec->Misc.VirtualSize;
            if (size == 0 || size > 128u * 1024u * 1024u)
            {
                return false;
            }
            outHash = VeyloraCrypto::Sha256::Hash(base + sec->VirtualAddress, size);
            return true;
        }
    }

    return false;
}

bool VerifyAuthenticodeSignature(const std::wstring& filePath)
{
    using WinVerifyTrustFn = LONG(WINAPI*)(HWND, GUID*, LPVOID);
    static WinVerifyTrustFn fn = []() -> WinVerifyTrustFn
    {
        HMODULE mod = LoadLibraryW(L"wintrust.dll");
        if (mod == nullptr)
        {
            return nullptr;
        }
        return reinterpret_cast<WinVerifyTrustFn>(GetProcAddress(mod, "WinVerifyTrust"));
    }();

    if (fn == nullptr)
    {
        return true; // fail open if wintrust unavailable
    }

    WINTRUST_FILE_INFO fileInfo{};
    fileInfo.cbStruct = sizeof(fileInfo);
    fileInfo.pcwszFilePath = filePath.c_str();

    WINTRUST_DATA trustData{};
    trustData.cbStruct = sizeof(trustData);
    trustData.dwUIChoice = WTD_UI_NONE;
    trustData.fdwRevocationChecks = WTD_REVOKE_NONE;
    trustData.dwUnionChoice = WTD_CHOICE_FILE;
    trustData.pFile = &fileInfo;
    trustData.dwStateAction = WTD_STATEACTION_VERIFY;
    trustData.dwProvFlags = WTD_CACHE_ONLY_URL_RETRIEVAL;

    GUID actionId = WINTRUST_ACTION_GENERIC_VERIFY_V2;
    const LONG status = fn(nullptr, &actionId, &trustData);

    trustData.dwStateAction = WTD_STATEACTION_CLOSE;
    fn(nullptr, &actionId, &trustData);

    return status == ERROR_SUCCESS;
}

void CaptureBaselineModules()
{
    g_baselineModules.clear();
    wchar_t exeBuf[MAX_PATH]{};
    const DWORD len = GetModuleFileNameW(nullptr, exeBuf, MAX_PATH);
    if (len > 0 && len < MAX_PATH)
    {
        std::filesystem::path dir = std::filesystem::path(exeBuf).parent_path();
        g_gameDirLower = ToLowerCopy(dir.wstring().c_str());
        if (!g_gameDirLower.empty() && g_gameDirLower.back() != L'\\' && g_gameDirLower.back() != L'/')
        {
            g_gameDirLower.push_back(L'\\');
        }
    }

    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE, GetCurrentProcessId());
    if (snap == INVALID_HANDLE_VALUE)
    {
        return;
    }

    MODULEENTRY32W me{};
    me.dwSize = sizeof(me);
    if (Module32FirstW(snap, &me))
    {
        do
        {
            g_baselineModules.insert(ToLowerCopy(me.szExePath));
        } while (Module32NextW(snap, &me));
    }
    CloseHandle(snap);
}

uint8_t CheckLoadedModules()
{
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE, GetCurrentProcessId());
    if (snap == INVALID_HANDLE_VALUE)
    {
        return 0;
    }

    uint8_t result = 0;
    MODULEENTRY32W me{};
    me.dwSize = sizeof(me);
    if (Module32FirstW(snap, &me))
    {
        do
        {
            const std::wstring modNameLower = ToLowerCopy(me.szModule);
            if (ContainsBlacklistedName(modNameLower))
            {
                result = 1;
                break;
            }

            const std::wstring fullLower = ToLowerCopy(me.szExePath);
            if (!g_gameDirLower.empty() && fullLower.rfind(g_gameDirLower, 0) == 0 &&
                g_baselineModules.find(fullLower) == g_baselineModules.end())
            {
                if (!VerifyAuthenticodeSignature(me.szExePath))
                {
                    result = 6;
                    break;
                }
                g_baselineModules.insert(fullLower);
            }
        } while (Module32NextW(snap, &me));
    }

    CloseHandle(snap);
    return result;
}

BOOL CALLBACK EnumWindowsCheckProc(HWND hwnd, LPARAM lParam)
{
    if (!IsWindowVisible(hwnd))
    {
        return TRUE;
    }

    wchar_t title[256]{};
    const int len = GetWindowTextW(hwnd, title, 255);
    if (len > 0 && ContainsBlacklistedName(ToLowerCopy(title)))
    {
        *reinterpret_cast<bool*>(lParam) = true;
        return FALSE;
    }
    return TRUE;
}

std::pair<uint8_t, uint8_t> RunPlatformSecurityScan(uint64_t& prevTickMs, uint64_t& prevWallMs, int& clockStrikes)
{
    if (IsDebuggerPresent() || CheckPebAndBreakpoints())
    {
        return {2, kFlagDebugger};
    }

    BOOL remoteDebugger = FALSE;
    if (CheckRemoteDebuggerPresent(GetCurrentProcess(), &remoteDebugger) && remoteDebugger)
    {
        return {2, kFlagDebugger};
    }

    const uint64_t nowTickMs = GetTickCount64();
    FILETIME ft{};
    GetSystemTimeAsFileTime(&ft);
    ULARGE_INTEGER uli{};
    uli.LowPart = ft.dwLowDateTime;
    uli.HighPart = ft.dwHighDateTime;
    const uint64_t nowWallMs = uli.QuadPart / 10000ULL;

    if (prevWallMs != 0 && nowWallMs > prevWallMs && nowTickMs >= prevTickMs)
    {
        const uint64_t dtWall = nowWallMs - prevWallMs;
        const uint64_t dtTick = nowTickMs - prevTickMs;
        if (dtWall >= 3500 && dtWall <= 20000)
        {
            if (dtTick > (dtWall * 145ULL) / 100ULL || dtTick < (dtWall * 55ULL) / 100ULL)
            {
                if (++clockStrikes >= 3)
                {
                    return {3, kFlagClockTampered};
                }
            }
            else
            {
                clockStrikes = 0;
            }
        }
        else
        {
            clockStrikes = 0;
        }
    }
    prevTickMs = nowTickMs;
    prevWallMs = nowWallMs;

    const uint8_t modResult = CheckLoadedModules();
    if (modResult == 1)
    {
        return {1, kFlagBlacklistedTool};
    }
    if (modResult == 6)
    {
        return {6, kFlagInjectedModule};
    }

    bool foundWindow = false;
    EnumWindows(EnumWindowsCheckProc, reinterpret_cast<LPARAM>(&foundWindow));
    if (foundWindow)
    {
        return {1, kFlagBlacklistedTool};
    }

    const DWORD selfPid = GetCurrentProcessId();
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap != INVALID_HANDLE_VALUE)
    {
        PROCESSENTRY32W pe{};
        pe.dwSize = sizeof(pe);
        if (Process32FirstW(snap, &pe))
        {
            do
            {
                if (pe.th32ProcessID != selfPid && ContainsBlacklistedName(ToLowerCopy(pe.szExeFile)))
                {
                    CloseHandle(snap);
                    return {1, kFlagBlacklistedTool};
                }
            } while (Process32NextW(snap, &pe));
        }
        CloseHandle(snap);
    }

    return {0, 0};
}

void ShowCheatTerminationNotice(uint8_t reason)
{
    std::string msg = "[TR] Yasakli arac veya mudahale tespit edildi. Oyun kapatiliyor.\n"
                      "[EN] Forbidden tool or tampering detected. Closing game.\n"
                      "[RU] Обнаружена запрещенная программа. Игра закрывается.\n"
                      "[PL] Wykryto niedozwolone narzedzie lub ingerencje. Zamykanie gry.\n"
                      "[ES] Herramienta prohibida detectada. Cerrando el juego.\n"
                      "[PT] Ferramenta proibida detectada. Fechando o jogo.";

    if (reason == 2)
    {
        msg = "[TR] Debugger tespit edildi. Oyun kapatiliyor.\n"
              "[EN] Debugger detected. Closing game.\n"
              "[RU] Обнаружен отладчик. Игра закрывается.\n"
              "[PL] Wykryto debugger. Zamykanie gry.\n"
              "[ES] Depurador detectado. Cerrando el juego.\n"
              "[PT] Depurador detectado. Fechando o jogo.";
    }
    else if (reason == 3)
    {
        msg = "[TR] Zaman / Hiz hilesi tespit edildi. Oyun kapatiliyor.\n"
              "[EN] Speed / Clock manipulation detected. Closing game.\n"
              "[RU] Обнаружен спидхак (ускорение времени). Игра закрывается.\n"
              "[PL] Wykryto manipulacje predkoscia lub zegarem. Zamykanie gry.\n"
              "[ES] Manipulacion de velocidad detectada. Cerrando el juego.\n"
              "[PT] Manipulacao de velocidade detectada. Fechando o jogo.";
    }
    else if (reason == 4)
    {
        msg = "[TR] Oyun dosyalari eksik veya degistirilmis. Launcher ile onarin.\n"
              "[EN] Game files missing or modified. Repair via Launcher.\n"
              "[RU] Файлы игры изменены или повреждены. Запустите Launcher.\n"
              "[PL] Brakuje plikow gry lub zostaly zmodyfikowane. Napraw przez Launcher.\n"
              "[ES] Archivos del juego modificados o danados. Repare con el Launcher.\n"
              "[PT] Arquivos do jogo modificados ou corrompidos. Repare pelo Launcher.";
    }
    else if (reason == 5)
    {
        msg = "[TR] Oyun yalnizca Veylora Launcher uzerinden baslatilabilir. Lutfen oyunu Launcher ile acin.\n"
              "[EN] The game must be started via the Veylora Launcher. Please launch the game from the Launcher.\n"
              "[RU] Запуск игры возможен только через Veylora Launcher. Пожалуйста, запустите игру через Launcher.\n"
              "[PL] Gre mozna uruchomic wylacznie przez Veylora Launcher. Uruchom gre za pomoca Launchera.\n"
              "[ES] El juego solo puede iniciarse mediante Veylora Launcher. Inicie el juego desde el Launcher.\n"
              "[PT] O jogo so pode ser iniciado pelo Veylora Launcher. Inicie o jogo pelo Launcher.";
    }
    else if (reason == 6)
    {
        msg = "[TR] Yetkisiz DLL enjeksiyonu tespit edildi. Oyun kapatiliyor.\n"
              "[EN] Unauthorized DLL injection detected. Closing game.\n"
              "[RU] Обнаружено внедрение несанкционированной DLL. Игра закрывается.\n"
              "[PL] Wykryto nieautoryzowane wstrzykniecie DLL. Zamykanie gry.\n"
              "[ES] Inyeccion de DLL no autorizada detectada. Cerrando el juego.\n"
              "[PT] Injecao de DLL nao autorizada detectada. Fechando o jogo.";
    }
    else if (reason == 7)
    {
        msg = "[TR] Bellek / kod butunlugu bozuldu. Oyun kapatiliyor.\n"
              "[EN] Memory / code integrity violation detected. Closing game.\n"
              "[RU] Нарушена целостность памяти или кода. Игра закрывается.\n"
              "[PL] Wykryto naruszenie integralnosci pamieci lub kodu. Zamykanie gry.\n"
              "[ES] Violacion de integridad de memoria o codigo detectada. Cerrando el juego.\n"
              "[PT] Violacao de integridade de memoria ou codigo detectada. Fechando o jogo.";
    }

    const std::string title = VEYLORA_OBF_A("VeyloraGuard");
    MU_LOG_ERROR(mu::log::Get("core"), "{}: {}", title, msg);

    if (!g_terminationNoticeShown.exchange(true))
    {
        // Use a standalone top-most native Win32 dialog instead of ErrorDialog/SDL_ShowMessageBox,
        // because VeyloraGuard::Initialize runs while g_sdlWindow is still created with SDL_WINDOW_HIDDEN.
        const std::wstring wideTitle = Utf8ToWide(title);
        const std::wstring wideMsg = Utf8ToWide(msg);
        MessageBoxW(nullptr, wideMsg.c_str(), wideTitle.c_str(),
                    MB_OK | MB_ICONWARNING | MB_TOPMOST | MB_SETFOREGROUND);
    }

    Core::Platform::RequestQuit();
}

std::pair<uint64_t, std::array<uint8_t, kDigestLength>> ComputeCriticalFilesDigests()
{
    std::array<uint8_t, kDigestLength> sha{};
    wchar_t exeBuf[MAX_PATH]{};
    const DWORD len = GetModuleFileNameW(nullptr, exeBuf, MAX_PATH);
    if (len == 0 || len >= MAX_PATH)
    {
        return {0, sha};
    }

    const std::filesystem::path exePath(exeBuf);
    const std::filesystem::path baseDir = exePath.parent_path();

    const std::filesystem::path targets[] = {
        exePath,
        baseDir / L"Data" / L"World1" / L"EncTerrain1.att",
        baseDir / L"Data" / L"World7" / L"EncTerrain7.att",
        baseDir / L"Data" / L"World31" / L"EncTerrain31.att",
        baseDir / L"Data" / L"Items" / L"Group12_Wing.json",
        baseDir / L"Data" / L"Items" / L"Options" / L"Option.json",
        baseDir / L"Data" / L"Items" / L"Options" / L"Wings.json",
        baseDir / L"Data" / L"InGameShopScript" / L"512.2012.084" / L"IBSPackage.txt",
    };

    uint64_t fnv = 14695981039346656037ULL;
    VeyloraCrypto::Sha256 shaCtx;
    constexpr std::array<uint8_t, 4> kMissingSentinel = {0xFF, 0x00, 0xAA, 0x55};

    for (const auto& filePath : targets)
    {
        const std::optional<std::string> bytes = Content::ReadFile(filePath);
        if (!bytes)
        {
            Fnv1aUpdate(fnv, kMissingSentinel.data(), kMissingSentinel.size());
            shaCtx.Update(kMissingSentinel.data(), kMissingSentinel.size());
            continue;
        }

        if (!bytes->empty())
        {
            Fnv1aUpdate(fnv, bytes->data(), bytes->size());
            shaCtx.Update(bytes->data(), bytes->size());
        }
    }

    sha = shaCtx.Final();
    return {fnv, sha};
}

bool VerifyLauncherTokenAndFiles()
{
    const std::string envName = VEYLORA_OBF_A("VEYLORA_LAUNCH_TOKEN");
    char tokenBuf[256]{};
    const DWORD tokenLen = GetEnvironmentVariableA(envName.c_str(), tokenBuf, sizeof(tokenBuf));
    if (tokenLen == 0 || tokenLen >= sizeof(tokenBuf))
    {
        ShowCheatTerminationNotice(5);
        return false;
    }

    const std::string token(tokenBuf, tokenLen);
    const size_t p1 = token.find(':');
    const size_t p2 = p1 != std::string::npos ? token.find(':', p1 + 1) : std::string::npos;
    if (p1 == std::string::npos || p2 == std::string::npos || token.find(':', p2 + 1) != std::string::npos)
    {
        ShowCheatTerminationNotice(5);
        return false;
    }

    const std::string tsStr = token.substr(0, p1);
    const std::string digestHex = token.substr(p1 + 1, p2 - p1 - 1);
    const std::string sigHex = token.substr(p2 + 1);
    if (digestHex.size() != 16 || sigHex.size() != 16)
    {
        ShowCheatTerminationNotice(5);
        return false;
    }

    char* tsEnd = nullptr;
    const long long ts = std::strtoll(tsStr.c_str(), &tsEnd, 10);
    if (tsEnd == tsStr.c_str() || *tsEnd != '\0')
    {
        ShowCheatTerminationNotice(5);
        return false;
    }

    const long long nowSec =
        std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
    if (nowSec - ts > 300 || ts - nowSec > 300)
    {
        ShowCheatTerminationNotice(5);
        return false;
    }

    const std::string payload = tsStr + ":" + digestHex + ":" + VEYLORA_OBF_A("VeyloraMU_LaunchGuard_2026");
    uint64_t expectedSig = 14695981039346656037ULL;
    Fnv1aUpdate(expectedSig, payload.data(), payload.size());

    char* sigEnd = nullptr;
    const uint64_t providedSig = std::strtoull(sigHex.c_str(), &sigEnd, 16);
    if (sigEnd == sigHex.c_str() || *sigEnd != '\0' || providedSig != expectedSig)
    {
        ShowCheatTerminationNotice(5);
        return false;
    }

    char* digestEnd = nullptr;
    const uint64_t expectedDigest = std::strtoull(digestHex.c_str(), &digestEnd, 16);
    if (digestEnd == digestHex.c_str() || *digestEnd != '\0' || expectedDigest == 0)
    {
        ShowCheatTerminationNotice(5);
        return false;
    }

    const auto [actualFnv, actualSha] = ComputeCriticalFilesDigests();
    if (actualFnv == 0 || actualFnv != expectedDigest)
    {
        g_filesOk.store(false, std::memory_order_release);
        ShowCheatTerminationNotice(4);
        return false;
    }

    g_expectedFilesDigest = expectedDigest;
    {
        std::lock_guard<std::mutex> lock(g_digestMutex);
        g_filesSha256 = actualSha;
        g_hasFilesSha256 = true;
    }
    return true;
}

void InitializePlatformBaselines()
{
    DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(), &g_mainThreadHandle,
                    THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE, 0);
    CaptureBaselineModules();
    g_hasBaselineTextHash = ComputeSelfTextSectionHash(g_baselineTextHash);
}

void ShutdownPlatformBaselines()
{
    if (g_mainThreadHandle != nullptr)
    {
        CloseHandle(g_mainThreadHandle);
        g_mainThreadHandle = nullptr;
    }
}

bool CheckSelfTextIntegrity()
{
    if (!g_hasBaselineTextHash)
    {
        return true;
    }
    std::array<uint8_t, 32> current{};
    if (!ComputeSelfTextSectionHash(current))
    {
        return true;
    }
    return current == g_baselineTextHash;
}
#else
std::pair<uint8_t, uint8_t> RunPlatformSecurityScan(uint64_t&, uint64_t&, int&)
{
    return {0, 0};
}

void ShowCheatTerminationNotice(uint8_t reason)
{
    (void)reason;
    Core::Platform::RequestQuit();
}

std::pair<uint64_t, std::array<uint8_t, kDigestLength>> ComputeCriticalFilesDigests()
{
    return {0, {}};
}

bool VerifyLauncherTokenAndFiles()
{
    return true;
}

void InitializePlatformBaselines() {}

void ShutdownPlatformBaselines() {}

bool CheckSelfTextIntegrity()
{
    return true;
}
#endif

void GuardWorkerLoop()
{
    uint64_t prevTickMs = 0;
    uint64_t prevWallMs = 0;
    int clockStrikes = 0;
    int digestTick = 0;

    while (!g_stopping.load(std::memory_order_acquire))
    {
        const bool digestDue = (digestTick++ % 6) == 0;
        if (!CheckCriticalDataFiles())
        {
            g_filesOk.store(false, std::memory_order_release);
            SetDetection(4, 0);
            break;
        }

        if (digestDue)
        {
            if (g_expectedFilesDigest != 0)
            {
                const auto [actualFnv, actualSha] = ComputeCriticalFilesDigests();
                {
                    std::lock_guard<std::mutex> lock(g_digestMutex);
                    g_filesSha256 = actualSha;
                    g_hasFilesSha256 = true;
                }
                if (actualFnv != g_expectedFilesDigest)
                {
                    g_filesOk.store(false, std::memory_order_release);
                    SetDetection(4, 0);
                    break;
                }
            }

            if (!CheckSelfTextIntegrity())
            {
                SetDetection(7, kFlagCodeTampered);
                break;
            }
        }

        const auto [reason, flagBit] = RunPlatformSecurityScan(prevTickMs, prevWallMs, clockStrikes);
        if (reason != 0)
        {
            SetDetection(reason, flagBit);
            break;
        }

        std::unique_lock<std::mutex> lock(g_guardMutex);
        g_guardCv.wait_for(lock, std::chrono::milliseconds(kScanIntervalMs),
                           [] { return g_stopping.load(std::memory_order_acquire); });
    }
}

void SendSecureHeartbeatIfReady()
{
#if VEYLORA_GUARD_KEY_CONFIGURED
    std::array<uint8_t, kNonceLength> nonce{};
    uint32_t counter = 0;
    {
        std::lock_guard<std::mutex> lock(g_sessionMutex);
        if (!g_hasSessionNonce || !g_serverUsesSecureGuard)
        {
            return;
        }
        nonce = g_sessionNonce;
        counter = g_secureCounter++;
    }

    std::array<uint8_t, kDigestLength> digest{};
    {
        std::lock_guard<std::mutex> lock(g_digestMutex);
        if (g_hasFilesSha256)
        {
            digest = g_filesSha256;
        }
    }

    uint8_t flags = g_detectedFlags.load(std::memory_order_acquire);
    if (g_filesOk.load(std::memory_order_acquire))
    {
        flags = static_cast<uint8_t>(flags | kFlagFilesOk);
    }

    std::array<uint8_t, kNonceLength + 12 + 4 + 1 + kDigestLength> msg{};
    std::memcpy(msg.data(), nonce.data(), kNonceLength);
    std::memcpy(msg.data() + kNonceLength, g_hwidBytes12.data(), 12);
    msg[kNonceLength + 12] = static_cast<uint8_t>(counter & 0xFFu);
    msg[kNonceLength + 13] = static_cast<uint8_t>((counter >> 8) & 0xFFu);
    msg[kNonceLength + 14] = static_cast<uint8_t>((counter >> 16) & 0xFFu);
    msg[kNonceLength + 15] = static_cast<uint8_t>((counter >> 24) & 0xFFu);
    msg[kNonceLength + 16] = flags;
    std::memcpy(msg.data() + kNonceLength + 17, digest.data(), kDigestLength);

    std::array<uint8_t, kVeyloraGuardKeyMasked.size()> key{};
    for (size_t i = 0; i < key.size(); ++i)
    {
        key[i] = static_cast<uint8_t>(kVeyloraGuardKeyMasked[i] ^ kVeyloraGuardKeyMask[i]);
    }

    const auto fullMac = VeyloraCrypto::HmacSha256(key.data(), key.size(), msg.data(), msg.size());
    VeyloraCrypto::SecureZero(key.data(), key.size());

    std::array<BYTE, kHeartbeatPacketLength> pkt{};
    pkt[0] = 0xC1u;
    pkt[1] = static_cast<BYTE>(kHeartbeatPacketLength);
    pkt[2] = kGuardPacketCode;
    pkt[3] = kHeartbeatSubCode;
    std::memcpy(pkt.data() + 4, msg.data() + kNonceLength + 12, 4);
    pkt[8] = flags;
    std::memcpy(pkt.data() + 9, digest.data(), kDigestLength);
    std::memcpy(pkt.data() + 9 + kDigestLength, fullMac.data(), kMacLength);

    SocketClient->Send(pkt.data(), static_cast<int32_t>(pkt.size()));
#endif
}
} // namespace

void VeyloraGuard::Initialize()
{
    EnsureHwidComputed();
    if (g_initialized.exchange(true))
    {
        return;
    }

    if (!VerifyLauncherTokenAndFiles())
    {
        return;
    }

    InitializePlatformBaselines();
    g_filesOk.store(CheckCriticalDataFiles(), std::memory_order_release);
    g_stopping.store(false, std::memory_order_release);
    g_detectedReason.store(0, std::memory_order_release);
    g_detectedFlags.store(0, std::memory_order_release);
    g_cheatActionTriggered = false;
    g_lastHeartbeatMs = 0;
    g_guardThread = std::thread(GuardWorkerLoop);
}

void VeyloraGuard::Shutdown()
{
    if (!g_initialized.exchange(false))
    {
        return;
    }

    g_stopping.store(true, std::memory_order_release);
    g_guardCv.notify_all();
    if (g_guardThread.joinable())
    {
        g_guardThread.join();
    }
    ShutdownPlatformBaselines();
}

void VeyloraGuard::BuildLoginSerial(BYTE outSerial[16])
{
    EnsureHwidComputed();
    std::memcpy(outSerial, kSerialMagic.data(), 4);
    std::memcpy(outSerial + 4, g_hwidBytes12.data(), 12);
}

uint32_t VeyloraGuard::ComputeHeartbeatToken()
{
    EnsureHwidComputed();
    const uint8_t counter = static_cast<uint8_t>(g_heartbeatCounter.fetch_add(1, std::memory_order_relaxed) & 0x7Fu);
    const uint8_t meta = static_cast<uint8_t>(counter | (g_filesOk.load(std::memory_order_acquire) ? 0x80u : 0x00u));
    return ComputeTokenForMeta(g_hwidBytes12.data(), meta);
}

void VeyloraGuard::OnServerNoncePacket(const BYTE* data, int32_t size)
{
    if (data == nullptr || size < static_cast<int32_t>(kNoncePacketLength))
    {
        return;
    }
    if (data[0] != 0xC1u || data[2] != kGuardPacketCode || data[3] != kNonceSubCode)
    {
        return;
    }

    std::lock_guard<std::mutex> lock(g_sessionMutex);
    std::memcpy(g_sessionNonce.data(), data + 4, kNonceLength);
    g_serverUsesSecureGuard = (data[4 + kNonceLength] & 0x01u) != 0;
    g_secureCounter = 1;
    g_hasSessionNonce = true;
    g_lastHeartbeatMs = 0;
}

void VeyloraGuard::Tick()
{
    if (!g_initialized.load(std::memory_order_acquire))
    {
        return;
    }

    const uint8_t detected = g_detectedReason.load(std::memory_order_acquire);
    if (detected != 0 && !g_cheatActionTriggered)
    {
        g_cheatActionTriggered = true;
        if (SocketClient != nullptr && SocketClient->State() == Network::ConnectionState::Open &&
            SocketClient->ToGameServer() != nullptr)
        {
            SendSecureHeartbeatIfReady();
            SocketClient->ToGameServer()->SendLogOutByCheatDetection(detected, 4);
        }
        ShowCheatTerminationNotice(detected);
        return;
    }

    if (!g_bGameServerConnected || SocketClient == nullptr || SocketClient->State() != Network::ConnectionState::Open ||
        SocketClient->ToGameServer() == nullptr)
    {
        std::lock_guard<std::mutex> lock(g_sessionMutex);
        g_hasSessionNonce = false;
        g_lastHeartbeatMs = 0;
        return;
    }

    const uint64_t nowMs = NowMonotonicMs();
    if (g_lastHeartbeatMs == 0 || (nowMs - g_lastHeartbeatMs) >= kHeartbeatIntervalMs)
    {
        g_lastHeartbeatMs = nowMs;
#if VEYLORA_GUARD_KEY_CONFIGURED
        bool useSecure = false;
        {
            std::lock_guard<std::mutex> lock(g_sessionMutex);
            useSecure = g_hasSessionNonce && g_serverUsesSecureGuard;
        }
        if (useSecure)
        {
            SendSecureHeartbeatIfReady();
            return;
        }
#endif
        SocketClient->ToGameServer()->SendChecksumResponse(ComputeHeartbeatToken());
    }
}
