#include "stdafx.h"
#include "VeyloraGuard/VeyloraGuard.h"

#include "Core/Content/ContentStore.h"
#include "Core/Platform/Quit.h"
#include "Dotnet/Connection.h"
#include "Dotnet/ManagedSymbols.h"
#include "Network/Server/WSclient.h"
#include "VeyloraGuard/VeyloraSha256.h"
#include "VeyloraGuard/VeyloraSignatures.h"
#include "VeyloraGuardKey.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwctype>
#include <filesystem>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#ifdef _WIN32
#include <iphlpapi.h>
#include <softpub.h>
#include <tlhelp32.h>
#include <winioctl.h>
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
[[maybe_unused]] constexpr uint8_t kSessionSignalsSubCode = 0x04u;
[[maybe_unused]] constexpr uint8_t kHeartbeatV2SubCode = 0x05u;
[[maybe_unused]] constexpr uint8_t kSignaturePushSubCode = 0x06u;
[[maybe_unused]] constexpr uint8_t kSignatureMatchSubCode = 0x07u;
constexpr size_t kNonceLength = 16;
[[maybe_unused]] constexpr size_t kMacLength = 16;
constexpr size_t kDigestLength = 32;
constexpr size_t kSignalCount = 5;
constexpr size_t kSignalHashLength = 8;
constexpr size_t kNoncePacketLength = 4 + kNonceLength + 1;
[[maybe_unused]] constexpr size_t kHeartbeatPacketLength = 4 + 4 + 1 + kDigestLength + kMacLength;
[[maybe_unused]] constexpr size_t kSessionSignalsPacketLength =
    4 + 4 + (kSignalCount * kSignalHashLength) + kDigestLength + kMacLength;
[[maybe_unused]] constexpr size_t kHeartbeatV2PacketLength = 4 + 4 + 1 + 8 + kDigestLength + kMacLength;

[[maybe_unused]] constexpr uint8_t kFlagFilesOk = 0x01u;
[[maybe_unused]] constexpr uint8_t kFlagDebugger = 0x02u;
[[maybe_unused]] constexpr uint8_t kFlagInjectedModule = 0x04u;
constexpr uint8_t kFlagCodeTampered = 0x08u;
[[maybe_unused]] constexpr uint8_t kFlagBlacklistedTool = 0x10u;
[[maybe_unused]] constexpr uint8_t kFlagClockTampered = 0x20u;
[[maybe_unused]] constexpr uint8_t kFlagApiHook = 0x40u;
[[maybe_unused]] constexpr uint8_t kFlagVmDetected = 0x80u;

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
std::atomic<bool> g_guardKeyPushed{false};
std::atomic<bool> g_stopping{false};
std::atomic<bool> g_filesOk{true};
std::atomic<uint8_t> g_detectedReason{0};
std::atomic<uint8_t> g_detectedFlags{0};
std::atomic<uint8_t> g_heartbeatCounter{0};

std::mutex g_sessionMutex;
std::array<uint8_t, kNonceLength> g_sessionNonce{};
bool g_hasSessionNonce = false;
bool g_serverUsesSecureGuard = false;
bool g_sessionSignalsSent = false;
uint32_t g_secureCounter = 1;

std::mutex g_digestMutex;
std::array<uint8_t, kDigestLength> g_filesSha256{};
bool g_hasFilesSha256 = false;
[[maybe_unused]] std::array<uint8_t, kDigestLength> g_launcherTokenHash{};
[[maybe_unused]] bool g_hasLauncherTokenHash = false;

std::mutex g_sigMutex;
[[maybe_unused]] VeyloraSig::Database g_serverSigDb;
[[maybe_unused]] bool g_hasServerSigDb = false;
[[maybe_unused]] std::vector<uint8_t> g_sigReasmBuf;
[[maybe_unused]] uint32_t g_sigReasmExpectedTotal = 0;
[[maybe_unused]] uint32_t g_sigReasmExpectedRaw = 0;
[[maybe_unused]] uint8_t g_sigReasmChunksTotal = 0;
[[maybe_unused]] uint8_t g_sigReasmChunksReceived = 0;
[[maybe_unused]] std::array<uint8_t, kMacLength> g_sigReasmMac{};
std::set<std::string> g_reportedSigIds;
std::vector<std::pair<std::string, char>> g_pendingSigReports;

[[maybe_unused]] std::array<std::array<uint8_t, kSignalHashLength>, kSignalCount> g_hwidSignalHashes{};
[[maybe_unused]] uint8_t g_hwidPresentMask = 0;
[[maybe_unused]] uint8_t g_hwidSpoofMask = 0;
[[maybe_unused]] std::atomic<bool> g_isVmDetected{false};
[[maybe_unused]] std::once_flag g_signalsOnce;

uint64_t g_expectedFilesDigest = 0;
[[maybe_unused]] std::array<uint8_t, kDigestLength> g_expectedFilesSha256{};
[[maybe_unused]] bool g_hasExpectedFilesSha256 = false;
bool g_cheatActionTriggered = false;
uint64_t g_lastHeartbeatMs = 0;

std::array<BYTE, 12> g_hwidBytes12{};
std::once_flag g_hwidOnce;

#ifdef _WIN32
struct HookBaseline
{
    const char* moduleName;
    const char* funcName;
    void* address = nullptr;
    std::array<uint8_t, 16> prologue{};
    bool valid = false;
};

struct IatBaseline
{
    void** slot = nullptr;
    void* original = nullptr;
};

std::array<uint8_t, 32> g_baselineTextHash{};
bool g_hasBaselineTextHash = false;
std::set<std::wstring> g_baselineModules;
std::wstring g_gameDirLower;
std::wstring g_system32Lower;
std::wstring g_syswow64Lower;
HANDLE g_mainThreadHandle = nullptr;
std::vector<HookBaseline> g_hookBaselines;
std::vector<IatBaseline> g_iatBaselines;
bool g_invariantTsc = false;
bool g_tscBaselineReady = false;
uint64_t g_baseTsc = 0;
uint64_t g_baseTick64 = 0;
uint64_t g_baseQpcMs = 0;
uint64_t g_baseTgtMs = 0;
double g_baseTickPerTsc = 0.0;
double g_baseQpcPerTsc = 0.0;
double g_baseTgtPerTsc = 0.0;
int g_rdtscStrikes = 0;
std::map<std::wstring, std::string> g_processShaCache;
std::map<std::wstring, std::string> g_processCrcCache;
std::vector<std::pair<std::filesystem::path, uint32_t>> g_liveFileCrcBaselines;
size_t g_liveFileCrcCursor = 0;
uintptr_t g_patternScanCursor = 0;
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

uint32_t UpdateCrc32(uint32_t crc, const uint8_t* data, size_t len)
{
    for (size_t i = 0; i < len; ++i)
    {
        crc ^= data[i];
        for (int b = 0; b < 8; ++b)
        {
            const uint32_t mask = -(crc & 1u);
            crc = (crc >> 1) ^ (0xEDB88320u & mask);
        }
    }
    return crc;
}

uint32_t ComputeCrc32(const uint8_t* data, size_t len)
{
    return ~UpdateCrc32(0xFFFFFFFFu, data, len);
}

std::string FormatCrc32Hex(uint32_t crc)
{
    char buf[9]{};
    std::snprintf(buf, sizeof(buf), "%08x", crc);
    return std::string(buf);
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

#ifdef _WIN32
std::string NormalizeAsciiLower(const std::string& input)
{
    std::string out;
    out.reserve(input.size());
    for (unsigned char ch : input)
    {
        if (ch <= 0x20 || ch == '\x7F')
        {
            continue;
        }
        if (ch >= 'A' && ch <= 'Z')
        {
            out.push_back(static_cast<char>(ch + ('a' - 'A')));
        }
        else
        {
            out.push_back(static_cast<char>(ch));
        }
    }
    return out;
}

std::string WideToUtf8(const wchar_t* wide)
{
    if (wide == nullptr || wide[0] == L'\0')
    {
        return {};
    }
    const int needed = WideCharToMultiByte(CP_UTF8, 0, wide, -1, nullptr, 0, nullptr, nullptr);
    if (needed <= 1)
    {
        return {};
    }
    std::string out(static_cast<size_t>(needed - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, wide, -1, out.data(), needed - 1, nullptr, nullptr);
    return out;
}

std::string BytesToHexLower(const uint8_t* data, size_t len)
{
    static constexpr char kHex[] = "0123456789abcdef";
    std::string out;
    out.resize(len * 2);
    for (size_t i = 0; i < len; ++i)
    {
        out[i * 2] = kHex[(data[i] >> 4) & 0x0Fu];
        out[i * 2 + 1] = kHex[data[i] & 0x0Fu];
    }
    return out;
}

bool ConstantTimeEqual(const uint8_t* a, const uint8_t* b, size_t len)
{
    uint8_t diff = 0;
    for (size_t i = 0; i < len; ++i)
    {
        diff |= static_cast<uint8_t>(a[i] ^ b[i]);
    }
    return diff == 0;
}

bool ParseHexExact(const std::string& hex, uint8_t* out, size_t expectedBytes)
{
    if (hex.size() != expectedBytes * 2)
    {
        return false;
    }
    auto nibble = [](char c) -> int
    {
        if (c >= '0' && c <= '9')
        {
            return c - '0';
        }
        if (c >= 'a' && c <= 'f')
        {
            return c - 'a' + 10;
        }
        if (c >= 'A' && c <= 'F')
        {
            return c - 'A' + 10;
        }
        return -1;
    };
    for (size_t i = 0; i < expectedBytes; ++i)
    {
        const int hi = nibble(hex[i * 2]);
        const int lo = nibble(hex[i * 2 + 1]);
        if (hi < 0 || lo < 0)
        {
            return false;
        }
        out[i] = static_cast<uint8_t>((hi << 4) | lo);
    }
    return true;
}

bool IsSpoofedSignalValue(size_t index, const std::string& norm)
{
    if (norm.empty())
    {
        return false;
    }

    bool allSame = true;
    for (size_t i = 1; i < norm.size(); ++i)
    {
        if (norm[i] != norm[0])
        {
            allSame = false;
            break;
        }
    }
    if (allSame && (norm[0] == '0' || norm[0] == 'f'))
    {
        return true;
    }

    if (norm.find("tobefilled") != std::string::npos || norm.find("defaultstring") != std::string::npos ||
        norm.find("o.e.m.") != std::string::npos || norm == "none" || norm == "unknown" || norm == "123456" ||
        norm == "123456789" || norm == "00000000")
    {
        return true;
    }

    if (index == 1 && norm == "03000200-0400-0500-0006-000700080009")
    {
        return true;
    }
    if (index == 2 && (norm.find("qemu") != std::string::npos || norm.find("vbox") != std::string::npos ||
                       norm.find("vmware") != std::string::npos))
    {
        return true;
    }
    if (index == 3)
    {
        if (norm.size() >= 6 &&
            (norm.rfind("000569", 0) == 0 || norm.rfind("000c29", 0) == 0 || norm.rfind("005056", 0) == 0 ||
             norm.rfind("080027", 0) == 0 || norm.rfind("525400", 0) == 0))
        {
            return true;
        }
    }
    return false;
}

void RecordHwidSignal(size_t index, const std::string& rawValue)
{
    if (index >= kSignalCount)
    {
        return;
    }
    const std::string norm = NormalizeAsciiLower(rawValue);
    if (norm.empty())
    {
        return;
    }
    g_hwidPresentMask = static_cast<uint8_t>(g_hwidPresentMask | (1u << index));
    if (IsSpoofedSignalValue(index, norm))
    {
        g_hwidSpoofMask = static_cast<uint8_t>(g_hwidSpoofMask | (1u << index));
    }

    const std::string salted = std::string("VLP-HWID-v1:") + std::to_string(index) + ":" + norm;
    const auto full = VeyloraCrypto::Sha256::Hash(salted.data(), salted.size());
    std::memcpy(g_hwidSignalHashes[index].data(), full.data(), kSignalHashLength);
}

std::string GetSmbiosString(const uint8_t* strStart, const uint8_t* tableEnd, uint8_t index)
{
    if (index == 0 || strStart >= tableEnd)
    {
        return {};
    }
    const uint8_t* p = strStart;
    uint8_t cur = 1;
    while (p < tableEnd)
    {
        const size_t maxLen = static_cast<size_t>(tableEnd - p);
        const size_t len = strnlen(reinterpret_cast<const char*>(p), maxLen);
        if (len == 0)
        {
            break;
        }
        if (cur == index)
        {
            return std::string(reinterpret_cast<const char*>(p), len);
        }
        p += len + 1;
        ++cur;
    }
    return {};
}

std::string ReadSmbiosUuidAndDetectVm(bool& outVmFound)
{
    using GetSystemFirmwareTableFn = UINT(WINAPI*)(DWORD, DWORD, PVOID, DWORD);
    static GetSystemFirmwareTableFn fn = []() -> GetSystemFirmwareTableFn
    {
        HMODULE mod = GetModuleHandleW(L"kernel32.dll");
        return mod != nullptr
                   ? reinterpret_cast<GetSystemFirmwareTableFn>(GetProcAddress(mod, "GetSystemFirmwareTable"))
                   : nullptr;
    }();
    if (fn == nullptr)
    {
        return {};
    }

    constexpr DWORD kRsmb = 0x52534D42u; // 'RSMB'
    const UINT size = fn(kRsmb, 0, nullptr, 0);
    if (size < 16 || size > 65536)
    {
        return {};
    }
    std::vector<uint8_t> buf(size);
    if (fn(kRsmb, 0, buf.data(), size) != size)
    {
        return {};
    }

    const uint32_t tableLen = *reinterpret_cast<const uint32_t*>(buf.data() + 4);
    const size_t avail = buf.size() - 8;
    const uint8_t* p = buf.data() + 8;
    const uint8_t* end = p + (tableLen < avail ? tableLen : avail);
    std::string uuidStr;

    while (p + 4 <= end)
    {
        const uint8_t type = p[0];
        const uint8_t len = p[1];
        if (len < 4 || p + len > end)
        {
            break;
        }
        const uint8_t* strStart = p + len;
        if (type == 1 && len >= 24)
        {
            const uint8_t* u = p + 8;
            char formatted[40]{};
            std::snprintf(formatted, sizeof(formatted),
                          "%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x", u[3], u[2], u[1],
                          u[0], u[5], u[4], u[7], u[6], u[8], u[9], u[10], u[11], u[12], u[13], u[14], u[15]);
            uuidStr = formatted;

            const std::string mfg = NormalizeAsciiLower(GetSmbiosString(strStart, end, p[4]));
            const std::string prod = NormalizeAsciiLower(GetSmbiosString(strStart, end, p[5]));
            if (mfg.find("vmware") != std::string::npos || mfg.find("virtualbox") != std::string::npos ||
                mfg.find("innotek") != std::string::npos || mfg.find("qemu") != std::string::npos ||
                mfg.find("bochs") != std::string::npos || prod.find("vmware") != std::string::npos ||
                prod.find("virtualbox") != std::string::npos || prod.find("qemu") != std::string::npos)
            {
                outVmFound = true;
            }
        }

        const uint8_t* next = strStart;
        while (next + 1 < end && !(next[0] == 0 && next[1] == 0))
        {
            ++next;
        }
        p = (next + 2 <= end) ? (next + 2) : end;
    }

    return uuidStr;
}

std::string ReadPhysicalDiskSerial()
{
    using OpenDeviceFn = HANDLE(WINAPI*)(LPCWSTR, DWORD, DWORD, LPSECURITY_ATTRIBUTES, DWORD, DWORD, HANDLE);
    static OpenDeviceFn openDev = []() -> OpenDeviceFn
    {
        HMODULE mod = GetModuleHandleW(L"kernel32.dll");
        const std::string apiName = VEYLORA_OBF_A("CreateFileW");
        return mod != nullptr ? reinterpret_cast<OpenDeviceFn>(GetProcAddress(mod, apiName.c_str())) : nullptr;
    }();
    if (openDev == nullptr)
    {
        return {};
    }

    const std::wstring devPath = VEYLORA_OBF_W(L"\\\\.\\PhysicalDrive0");
    HANDLE hDisk = openDev(devPath.c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (hDisk == INVALID_HANDLE_VALUE)
    {
        return {};
    }

    STORAGE_PROPERTY_QUERY query{};
    query.PropertyId = StorageDeviceProperty;
    query.QueryType = PropertyStandardQuery;
    std::array<uint8_t, 1024> outBuf{};
    DWORD bytesReturned = 0;
    std::string serial;
    if (DeviceIoControl(hDisk, IOCTL_STORAGE_QUERY_PROPERTY, &query, sizeof(query), outBuf.data(),
                        static_cast<DWORD>(outBuf.size()), &bytesReturned, nullptr) &&
        bytesReturned >= sizeof(STORAGE_DEVICE_DESCRIPTOR))
    {
        const auto* desc = reinterpret_cast<const STORAGE_DEVICE_DESCRIPTOR*>(outBuf.data());
        if (desc->SerialNumberOffset > 0 && desc->SerialNumberOffset < bytesReturned)
        {
            const char* raw = reinterpret_cast<const char*>(outBuf.data() + desc->SerialNumberOffset);
            const size_t maxLen = bytesReturned - desc->SerialNumberOffset;
            serial.assign(raw, strnlen(raw, maxLen));
        }
    }

    CloseHandle(hDisk);
    return serial;
}

std::string ReadPrimaryMac(bool& outVmOui)
{
    using GetAdaptersAddressesFn = ULONG(WINAPI*)(ULONG, ULONG, PVOID, PIP_ADAPTER_ADDRESSES, PULONG);
    static GetAdaptersAddressesFn fn = []() -> GetAdaptersAddressesFn
    {
        HMODULE mod = LoadLibraryW(L"iphlpapi.dll");
        return mod != nullptr ? reinterpret_cast<GetAdaptersAddressesFn>(GetProcAddress(mod, "GetAdaptersAddresses"))
                              : nullptr;
    }();
    if (fn == nullptr)
    {
        return {};
    }

    ULONG bufLen = 16384;
    std::vector<uint8_t> buf(bufLen);
    const ULONG flags = GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER;
    ULONG ret = fn(AF_UNSPEC, flags, nullptr, reinterpret_cast<PIP_ADAPTER_ADDRESSES>(buf.data()), &bufLen);
    if (ret == ERROR_BUFFER_OVERFLOW && bufLen <= 1024u * 1024u)
    {
        buf.resize(bufLen);
        ret = fn(AF_UNSPEC, flags, nullptr, reinterpret_cast<PIP_ADAPTER_ADDRESSES>(buf.data()), &bufLen);
    }
    if (ret != NO_ERROR)
    {
        return {};
    }

    std::string fallbackMac;
    for (auto* addr = reinterpret_cast<PIP_ADAPTER_ADDRESSES>(buf.data()); addr != nullptr; addr = addr->Next)
    {
        if (addr->IfType == IF_TYPE_SOFTWARE_LOOPBACK || addr->IfType == IF_TYPE_TUNNEL ||
            addr->PhysicalAddressLength != 6)
        {
            continue;
        }
        bool allZero = true;
        for (ULONG i = 0; i < 6; ++i)
        {
            if (addr->PhysicalAddress[i] != 0)
            {
                allZero = false;
                break;
            }
        }
        if (allZero)
        {
            continue;
        }
        const std::string mac = BytesToHexLower(addr->PhysicalAddress, 6);
        if (mac.rfind("000569", 0) == 0 || mac.rfind("000c29", 0) == 0 || mac.rfind("005056", 0) == 0 ||
            mac.rfind("080027", 0) == 0 || mac.rfind("525400", 0) == 0)
        {
            outVmOui = true;
            if (fallbackMac.empty())
            {
                fallbackMac = mac;
            }
            continue;
        }
        if (addr->IfType == IF_TYPE_ETHERNET_CSMACD || addr->IfType == IF_TYPE_IEEE80211)
        {
            return mac;
        }
        if (fallbackMac.empty())
        {
            fallbackMac = mac;
        }
    }
    return fallbackMac;
}

std::string ReadGpuAdapterId()
{
    DISPLAY_DEVICEW dd{};
    dd.cb = sizeof(dd);
    std::string fallback;
    for (DWORD i = 0; i < 16; ++i)
    {
        if (!EnumDisplayDevicesW(nullptr, i, &dd, 0))
        {
            break;
        }
        const std::string devId = WideToUtf8(dd.DeviceID);
        if (devId.empty())
        {
            continue;
        }
        const std::string norm = NormalizeAsciiLower(devId);
        if (norm.find("pci\\ven_") != std::string::npos)
        {
            return devId;
        }
        if (fallback.empty())
        {
            fallback = devId;
        }
    }
    return fallback;
}

bool DetectVmViaCpuid()
{
#if defined(_MSC_VER) && (defined(_M_X64) || defined(_M_IX86))
    int info[4]{};
    __cpuid(info, 1);
    if ((static_cast<uint32_t>(info[2]) & (1u << 31)) != 0)
    {
        return true;
    }
    int hvInfo[4]{};
    __cpuid(hvInfo, 0x40000000);
    char vendor[13]{};
    std::memcpy(vendor + 0, &hvInfo[1], 4);
    std::memcpy(vendor + 4, &hvInfo[2], 4);
    std::memcpy(vendor + 8, &hvInfo[3], 4);
    const std::string v(vendor);
    return v == "VMwareVMware" || v == "VBoxVBoxVBox" || v == "KVMKVMKVM" || v == "XenVMMXenVMM" ||
           v == "Microsoft Hv" || v == "prl hyperv  ";
#else
    return false;
#endif
}

uint64_t GetTimeGetTimeMs()
{
    using TimeGetTimeFn = DWORD(WINAPI*)();
    static TimeGetTimeFn fn = []() -> TimeGetTimeFn
    {
        HMODULE mod = LoadLibraryW(L"winmm.dll");
        return mod != nullptr ? reinterpret_cast<TimeGetTimeFn>(GetProcAddress(mod, "timeGetTime")) : nullptr;
    }();
    return fn != nullptr ? static_cast<uint64_t>(fn()) : GetTickCount64();
}

uint64_t GetQpcMs()
{
    static LARGE_INTEGER freq = []()
    {
        LARGE_INTEGER f{};
        QueryPerformanceFrequency(&f);
        return f;
    }();
    LARGE_INTEGER now{};
    if (freq.QuadPart <= 0 || !QueryPerformanceCounter(&now))
    {
        return 0;
    }
    return static_cast<uint64_t>((now.QuadPart * 1000LL) / freq.QuadPart);
}
#endif

void EnsureHwidSignalsCollected()
{
    std::call_once(g_signalsOnce,
                   []
                   {
#ifdef _WIN32
                       bool vmFound = DetectVmViaCpuid();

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
                               RecordHwidSignal(0, WideToUtf8(guidBuf));
                           }
                           RegCloseKey(hKey);
                       }

                       RecordHwidSignal(1, ReadSmbiosUuidAndDetectVm(vmFound));
                       RecordHwidSignal(2, ReadPhysicalDiskSerial());
                       RecordHwidSignal(3, ReadPrimaryMac(vmFound));
                       RecordHwidSignal(4, ReadGpuAdapterId());

                       g_isVmDetected.store(vmFound, std::memory_order_release);
#endif
                   });
}

[[maybe_unused]] void QueueSigReport(const std::string& id, char category)
{
    std::lock_guard<std::mutex> lock(g_sigMutex);
    if (g_reportedSigIds.insert(id).second)
    {
        g_pendingSigReports.emplace_back(id, category);
    }
}

void SendPendingSigReportsIfReady()
{
#if VEYLORA_GUARD_KEY_CONFIGURED
    std::vector<std::pair<std::string, char>> toSend;
    std::array<uint8_t, kNonceLength> nonce{};
    {
        std::lock_guard<std::mutex> slock(g_sessionMutex);
        if (!g_hasSessionNonce || !g_serverUsesSecureGuard)
        {
            return;
        }
        nonce = g_sessionNonce;
    }
    {
        std::lock_guard<std::mutex> lock(g_sigMutex);
        if (g_pendingSigReports.empty())
        {
            return;
        }
        toSend.swap(g_pendingSigReports);
    }

    std::array<uint8_t, kVeyloraGuardKeyMasked.size()> key{};
    for (size_t i = 0; i < key.size(); ++i)
    {
        key[i] = static_cast<uint8_t>(kVeyloraGuardKeyMasked[i] ^ kVeyloraGuardKeyMask[i]);
    }

    for (const auto& [sigId, category] : toSend)
    {
        if (sigId.empty() || sigId.size() > 64)
        {
            continue;
        }
        const uint8_t idLen = static_cast<uint8_t>(sigId.size());
        std::vector<uint8_t> macInput(kNonceLength + 12 + 2 + idLen);
        std::memcpy(macInput.data(), nonce.data(), kNonceLength);
        std::memcpy(macInput.data() + kNonceLength, g_hwidBytes12.data(), 12);
        macInput[kNonceLength + 12] = static_cast<uint8_t>(category);
        macInput[kNonceLength + 13] = idLen;
        std::memcpy(macInput.data() + kNonceLength + 14, sigId.data(), idLen);
        const auto fullMac = VeyloraCrypto::HmacSha256(key.data(), key.size(), macInput.data(), macInput.size());

        std::vector<BYTE> pkt(4 + 1 + idLen + 1 + kMacLength);
        pkt[0] = 0xC1u;
        pkt[1] = static_cast<BYTE>(pkt.size());
        pkt[2] = kGuardPacketCode;
        pkt[3] = kSignatureMatchSubCode;
        pkt[4] = idLen;
        std::memcpy(pkt.data() + 5, sigId.data(), idLen);
        pkt[5 + idLen] = static_cast<BYTE>(category);
        std::memcpy(pkt.data() + 6 + idLen, fullMac.data(), kMacLength);
        SocketClient->Send(pkt.data(), static_cast<int32_t>(pkt.size()));
    }

    VeyloraCrypto::SecureZero(key.data(), key.size());
#endif
}

void PushGuardKeyToNetwork()
{
#if VEYLORA_GUARD_KEY_CONFIGURED
    if (g_guardKeyPushed.load(std::memory_order_acquire))
    {
        return;
    }
    std::array<uint8_t, kVeyloraGuardKeyMasked.size()> key{};
    for (size_t i = 0; i < key.size(); ++i)
    {
        key[i] = static_cast<uint8_t>(kVeyloraGuardKeyMasked[i] ^ kVeyloraGuardKeyMask[i]);
    }
    SetConnectionGuardKey(key.data(), static_cast<int32_t>(key.size()));
    VeyloraCrypto::SecureZero(key.data(), key.size());
    if (DotNetBridge::ProcessManagedSymbols().State() == DotNetBridge::ManagedSymbolsState::Resolved)
    {
        g_guardKeyPushed.store(true, std::memory_order_release);
    }
#endif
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

bool IsAddressInAnyModule(const void* addr)
{
    if (addr == nullptr)
    {
        return true;
    }
    HMODULE owner = nullptr;
    return GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                              reinterpret_cast<LPCWSTR>(addr), &owner) != FALSE &&
           owner != nullptr;
}

bool IsAddressInSystemModule(const void* addr)
{
    if (addr == nullptr)
    {
        return false;
    }
    HMODULE owner = nullptr;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                            reinterpret_cast<LPCWSTR>(addr), &owner) ||
        owner == nullptr)
    {
        return false;
    }
    wchar_t pathBuf[MAX_PATH]{};
    const DWORD len = GetModuleFileNameW(owner, pathBuf, MAX_PATH);
    if (len == 0 || len >= MAX_PATH)
    {
        return false;
    }
    const std::wstring lower = ToLowerCopy(pathBuf);
    return (!g_system32Lower.empty() && lower.rfind(g_system32Lower, 0) == 0) ||
           (!g_syswow64Lower.empty() && lower.rfind(g_syswow64Lower, 0) == 0);
}

const void* ResolveJmpTarget(const uint8_t* code)
{
    if (code[0] == 0xE9)
    {
        int32_t rel = 0;
        std::memcpy(&rel, code + 1, 4);
        return code + 5 + rel;
    }
    if (code[0] == 0xEB)
    {
        int8_t rel = 0;
        std::memcpy(&rel, code + 1, 1);
        return code + 2 + rel;
    }
#ifdef _M_X64
    if (code[0] == 0xFF && code[1] == 0x25)
    {
        int32_t disp = 0;
        std::memcpy(&disp, code + 2, 4);
        const auto* slot = reinterpret_cast<const void* const*>(code + 6 + disp);
        MEMORY_BASIC_INFORMATION mbi{};
        if (VirtualQuery(slot, &mbi, sizeof(mbi)) && mbi.State == MEM_COMMIT)
        {
            return *slot;
        }
    }
    if (code[0] == 0x48 && code[1] == 0xB8 && code[10] == 0xFF && code[11] == 0xE0)
    {
        uint64_t target = 0;
        std::memcpy(&target, code + 2, 8);
        return reinterpret_cast<const void*>(static_cast<uintptr_t>(target));
    }
#endif
    return nullptr;
}

void CaptureHookAndIatBaselines()
{
    wchar_t winDir[MAX_PATH]{};
    const UINT winLen = GetWindowsDirectoryW(winDir, MAX_PATH);
    if (winLen > 0 && winLen < MAX_PATH)
    {
        const std::wstring base = ToLowerCopy(winDir);
        g_system32Lower = base + L"\\system32\\";
        g_syswow64Lower = base + L"\\syswow64\\";
    }

    static const std::pair<const char*, const char*> kTargets[] = {
        {"ws2_32.dll", "send"},
        {"ws2_32.dll", "recv"},
        {"ws2_32.dll", "WSASend"},
        {"kernel32.dll", "GetTickCount"},
        {"kernel32.dll", "QueryPerformanceCounter"},
        {"winmm.dll", "timeGetTime"},
    };

    g_hookBaselines.clear();
    for (const auto& [modName, fnName] : kTargets)
    {
        HMODULE mod = GetModuleHandleA(modName);
        if (mod == nullptr)
        {
            mod = LoadLibraryA(modName);
        }
        HookBaseline b{};
        b.moduleName = modName;
        b.funcName = fnName;
        if (mod != nullptr)
        {
            b.address = reinterpret_cast<void*>(GetProcAddress(mod, fnName));
            if (b.address != nullptr)
            {
                std::memcpy(b.prologue.data(), b.address, b.prologue.size());
                b.valid = true;
            }
        }
        g_hookBaselines.push_back(b);
    }

    g_iatBaselines.clear();
    HMODULE selfMod = GetModuleHandleW(nullptr);
    if (selfMod == nullptr)
    {
        return;
    }
    const auto* base = reinterpret_cast<const uint8_t*>(selfMod);
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE)
    {
        return;
    }
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE)
    {
        return;
    }
    const auto& dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (dir.VirtualAddress == 0 || dir.Size == 0)
    {
        return;
    }

    const auto* desc = reinterpret_cast<const IMAGE_IMPORT_DESCRIPTOR*>(base + dir.VirtualAddress);
    for (; desc->Name != 0; ++desc)
    {
        if (desc->OriginalFirstThunk == 0 || desc->FirstThunk == 0)
        {
            continue;
        }
        const auto* orig = reinterpret_cast<const IMAGE_THUNK_DATA*>(base + desc->OriginalFirstThunk);
        auto* iat = reinterpret_cast<IMAGE_THUNK_DATA*>(const_cast<uint8_t*>(base + desc->FirstThunk));
        for (; orig->u1.AddressOfData != 0; ++orig, ++iat)
        {
            if (IMAGE_SNAP_BY_ORDINAL(orig->u1.Ordinal))
            {
                continue;
            }
            const auto* byName = reinterpret_cast<const IMAGE_IMPORT_BY_NAME*>(base + orig->u1.AddressOfData);
            const char* name = reinterpret_cast<const char*>(byName->Name);
            for (const auto& target : kTargets)
            {
                if (std::strcmp(name, target.second) == 0)
                {
                    void** slot = reinterpret_cast<void**>(&iat->u1.Function);
                    g_iatBaselines.push_back({slot, *slot});
                    break;
                }
            }
        }
    }
}

bool CheckInlineHooksAndIat()
{
    for (const auto& b : g_hookBaselines)
    {
        if (!b.valid || b.address == nullptr)
        {
            continue;
        }
        std::array<uint8_t, 16> current{};
        std::memcpy(current.data(), b.address, current.size());
        if (current != b.prologue)
        {
            const void* target = ResolveJmpTarget(current.data());
            if (target == nullptr || !IsAddressInSystemModule(target))
            {
                return true;
            }
        }
    }

    for (const auto& iat : g_iatBaselines)
    {
        if (iat.slot != nullptr && *iat.slot != iat.original)
        {
            return true;
        }
    }
    return false;
}

bool ScanUnbackedExecutableMemory()
{
    constexpr size_t kMaxRegions = 4096;
    uintptr_t addr = 0;
    MEMORY_BASIC_INFORMATION mbi{};
    for (size_t i = 0; i < kMaxRegions; ++i)
    {
        if (VirtualQuery(reinterpret_cast<LPCVOID>(addr), &mbi, sizeof(mbi)) == 0)
        {
            break;
        }
        const DWORD prot = mbi.Protect & 0xFFu;
        const bool isExec = prot == PAGE_EXECUTE || prot == PAGE_EXECUTE_READ || prot == PAGE_EXECUTE_READWRITE ||
                            prot == PAGE_EXECUTE_WRITECOPY;
        if (mbi.State == MEM_COMMIT && mbi.Type == MEM_PRIVATE && isExec && (mbi.Protect & PAGE_GUARD) == 0)
        {
            if (mbi.RegionSize >= 16384)
            {
                const auto* bytes = reinterpret_cast<const uint8_t*>(mbi.BaseAddress);
                if (bytes[0] == 'M' && bytes[1] == 'Z')
                {
                    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(bytes);
                    if (dos->e_lfanew > 0 && static_cast<size_t>(dos->e_lfanew) + 4 <= mbi.RegionSize &&
                        bytes[dos->e_lfanew] == 'P' && bytes[dos->e_lfanew + 1] == 'E' &&
                        bytes[dos->e_lfanew + 2] == 0 && bytes[dos->e_lfanew + 3] == 0)
                    {
                        return true;
                    }
                }
            }
            if (mbi.RegionSize >= 65536 && prot == PAGE_EXECUTE_READWRITE)
            {
                return true;
            }
        }
        const uintptr_t next = reinterpret_cast<uintptr_t>(mbi.BaseAddress) + mbi.RegionSize;
        if (next <= addr)
        {
            break;
        }
        addr = next;
    }
    return false;
}

bool ScanSuspiciousThreadStartAddresses()
{
    using NtQueryInformationThreadFn = LONG(WINAPI*)(HANDLE, ULONG, PVOID, ULONG, PULONG);
    static NtQueryInformationThreadFn fn = []() -> NtQueryInformationThreadFn
    {
        HMODULE mod = GetModuleHandleW(L"ntdll.dll");
        return mod != nullptr
                   ? reinterpret_cast<NtQueryInformationThreadFn>(GetProcAddress(mod, "NtQueryInformationThread"))
                   : nullptr;
    }();
    if (fn == nullptr)
    {
        return false;
    }

    const DWORD selfPid = GetCurrentProcessId();
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    if (snap == INVALID_HANDLE_VALUE)
    {
        return false;
    }

    bool suspicious = false;
    THREADENTRY32 te{};
    te.dwSize = sizeof(te);
    if (Thread32First(snap, &te))
    {
        do
        {
            if (te.th32OwnerProcessID != selfPid)
            {
                continue;
            }
            HANDLE hThread = OpenThread(THREAD_QUERY_INFORMATION, FALSE, te.th32ThreadID);
            if (hThread == nullptr)
            {
                continue;
            }
            void* startAddr = nullptr;
            constexpr ULONG kThreadQuerySetWin32StartAddress = 9;
            if (fn(hThread, kThreadQuerySetWin32StartAddress, &startAddr, sizeof(startAddr), nullptr) == 0 &&
                startAddr != nullptr && !IsAddressInAnyModule(startAddr))
            {
                MEMORY_BASIC_INFORMATION mbi{};
                if (VirtualQuery(startAddr, &mbi, sizeof(mbi)) && mbi.State == MEM_COMMIT && mbi.Type == MEM_PRIVATE)
                {
                    suspicious = true;
                }
            }
            CloseHandle(hThread);
        } while (!suspicious && Thread32Next(snap, &te));
    }

    CloseHandle(snap);
    return suspicious;
}

bool CheckRdtscSpeedhack()
{
#if defined(_MSC_VER) && (defined(_M_X64) || defined(_M_IX86))
    if (!g_invariantTsc)
    {
        return false;
    }
    const uint64_t nowTsc = __rdtsc();
    const uint64_t nowTick = GetTickCount64();
    const uint64_t nowQpc = GetQpcMs();
    const uint64_t nowTgt = GetTimeGetTimeMs();

    if (!g_tscBaselineReady)
    {
        g_baseTsc = nowTsc;
        g_baseTick64 = nowTick;
        g_baseQpcMs = nowQpc;
        g_baseTgtMs = nowTgt;
        g_tscBaselineReady = true;
        return false;
    }

    if (nowTsc <= g_baseTsc || nowTick < g_baseTick64)
    {
        return false;
    }
    const uint64_t dtTick = nowTick - g_baseTick64;
    if (dtTick < 3500)
    {
        return false;
    }
    const double dtTsc = static_cast<double>(nowTsc - g_baseTsc);
    const double tickPerTsc = static_cast<double>(dtTick) / dtTsc;
    const double qpcPerTsc = (nowQpc >= g_baseQpcMs) ? static_cast<double>(nowQpc - g_baseQpcMs) / dtTsc : 0.0;
    const double tgtPerTsc = (nowTgt >= g_baseTgtMs) ? static_cast<double>(nowTgt - g_baseTgtMs) / dtTsc : 0.0;

    if (g_baseTickPerTsc <= 0.0)
    {
        g_baseTickPerTsc = tickPerTsc;
        g_baseQpcPerTsc = qpcPerTsc;
        g_baseTgtPerTsc = tgtPerTsc;
        g_baseTsc = nowTsc;
        g_baseTick64 = nowTick;
        g_baseQpcMs = nowQpc;
        g_baseTgtMs = nowTgt;
        return false;
    }

    bool drift = false;
    if (tickPerTsc > g_baseTickPerTsc * 1.25 || tickPerTsc < g_baseTickPerTsc * 0.75)
    {
        drift = true;
    }
    if (g_baseQpcPerTsc > 0.0 && (qpcPerTsc > g_baseQpcPerTsc * 1.25 || qpcPerTsc < g_baseQpcPerTsc * 0.75))
    {
        drift = true;
    }
    if (g_baseTgtPerTsc > 0.0 && (tgtPerTsc > g_baseTgtPerTsc * 1.25 || tgtPerTsc < g_baseTgtPerTsc * 0.75))
    {
        drift = true;
    }

    g_baseTsc = nowTsc;
    g_baseTick64 = nowTick;
    g_baseQpcMs = nowQpc;
    g_baseTgtMs = nowTgt;

    if (drift)
    {
        if (++g_rdtscStrikes >= 3)
        {
            return true;
        }
    }
    else if (g_rdtscStrikes > 0)
    {
        --g_rdtscStrikes;
    }
#endif
    return false;
}

void RunServerSignatureScan()
{
    VeyloraSig::Database db;
    {
        std::lock_guard<std::mutex> lock(g_sigMutex);
        if (!g_hasServerSigDb)
        {
            return;
        }
        db = g_serverSigDb;
    }

    // 1. Loaded modules
    if (!db.modules.empty())
    {
        HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE, GetCurrentProcessId());
        if (snap != INVALID_HANDLE_VALUE)
        {
            MODULEENTRY32W me{};
            me.dwSize = sizeof(me);
            if (Module32FirstW(snap, &me))
            {
                do
                {
                    const std::string name = NormalizeAsciiLower(WideToUtf8(me.szModule));
                    for (const auto& sig : db.modules)
                    {
                        if (name.find(sig.value) != std::string::npos)
                        {
                            QueueSigReport(sig.id, 'M');
                        }
                    }
                } while (Module32NextW(snap, &me));
            }
            CloseHandle(snap);
        }
    }

    // 2. Kernel drivers via K32EnumDeviceDrivers (dynamic lookup)
    if (!db.drivers.empty())
    {
        using EnumDriversFn = BOOL(WINAPI*)(LPVOID*, DWORD, LPDWORD);
        using DriverNameFn = DWORD(WINAPI*)(LPVOID, LPWSTR, DWORD);
        static EnumDriversFn enumFn = []() -> EnumDriversFn
        {
            HMODULE mod = GetModuleHandleW(L"kernel32.dll");
            auto p = mod != nullptr ? GetProcAddress(mod, "K32EnumDeviceDrivers") : nullptr;
            if (p == nullptr)
            {
                HMODULE psapi = LoadLibraryW(L"psapi.dll");
                p = psapi != nullptr ? GetProcAddress(psapi, "EnumDeviceDrivers") : nullptr;
            }
            return reinterpret_cast<EnumDriversFn>(p);
        }();
        static DriverNameFn nameFn = []() -> DriverNameFn
        {
            HMODULE mod = GetModuleHandleW(L"kernel32.dll");
            auto p = mod != nullptr ? GetProcAddress(mod, "K32GetDeviceDriverBaseNameW") : nullptr;
            if (p == nullptr)
            {
                HMODULE psapi = LoadLibraryW(L"psapi.dll");
                p = psapi != nullptr ? GetProcAddress(psapi, "GetDeviceDriverBaseNameW") : nullptr;
            }
            return reinterpret_cast<DriverNameFn>(p);
        }();
        if (enumFn != nullptr && nameFn != nullptr)
        {
            std::array<LPVOID, 512> drivers{};
            DWORD needed = 0;
            if (enumFn(drivers.data(), static_cast<DWORD>(drivers.size() * sizeof(LPVOID)), &needed))
            {
                const size_t count = std::min<size_t>(drivers.size(), needed / sizeof(LPVOID));
                wchar_t drvName[256]{};
                for (size_t i = 0; i < count; ++i)
                {
                    if (nameFn(drivers[i], drvName, 255) > 0)
                    {
                        const std::string lower = NormalizeAsciiLower(WideToUtf8(drvName));
                        for (const auto& sig : db.drivers)
                        {
                            if (lower.find(sig.value) != std::string::npos)
                            {
                                QueueSigReport(sig.id, 'D');
                            }
                        }
                    }
                }
            }
        }
    }

    // 3. Process list + cached SHA-256 / CRC32 of newly seen EXEs (capped at 5 new hashes / tick, <= 32 MB)
    if (!db.processes.empty() || !db.sha256.empty() || !db.crc32.empty())
    {
        using OpenFileFn = HANDLE(WINAPI*)(LPCWSTR, DWORD, DWORD, LPSECURITY_ATTRIBUTES, DWORD, DWORD, HANDLE);
        static OpenFileFn openFile = []() -> OpenFileFn
        {
            HMODULE mod = GetModuleHandleW(L"kernel32.dll");
            const std::string api = VEYLORA_OBF_A("CreateFileW");
            return mod != nullptr ? reinterpret_cast<OpenFileFn>(GetProcAddress(mod, api.c_str())) : nullptr;
        }();

        int hashedThisTick = 0;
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
                    if (pe.th32ProcessID == selfPid)
                    {
                        continue;
                    }
                    const std::string exeLower = NormalizeAsciiLower(WideToUtf8(pe.szExeFile));
                    for (const auto& sig : db.processes)
                    {
                        if (exeLower.find(sig.value) != std::string::npos)
                        {
                            QueueSigReport(sig.id, 'P');
                        }
                    }

                    if ((!db.sha256.empty() || !db.crc32.empty()) && hashedThisTick < 5 && openFile != nullptr)
                    {
                        HANDLE hProc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pe.th32ProcessID);
                        if (hProc != nullptr)
                        {
                            wchar_t pathBuf[MAX_PATH]{};
                            DWORD pathLen = MAX_PATH;
                            if (QueryFullProcessImageNameW(hProc, 0, pathBuf, &pathLen) && pathLen > 0)
                            {
                                const std::wstring key = ToLowerCopy(pathBuf);
                                const bool needSha = !db.sha256.empty() && g_processShaCache.find(key) == g_processShaCache.end();
                                const bool needCrc = !db.crc32.empty() && g_processCrcCache.find(key) == g_processCrcCache.end();
                                if (needSha || needCrc)
                                {
                                    std::string shaHex;
                                    std::string crcHex;
                                    HANDLE hFile = openFile(pathBuf, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                                            nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
                                    if (hFile != INVALID_HANDLE_VALUE)
                                    {
                                        LARGE_INTEGER fsize{};
                                        if (GetFileSizeEx(hFile, &fsize) && fsize.QuadPart > 0 &&
                                            fsize.QuadPart <= 32LL * 1024LL * 1024LL)
                                        {
                                            VeyloraCrypto::Sha256 sha;
                                            uint32_t crcState = 0xFFFFFFFFu;
                                            std::array<uint8_t, 65536> buf{};
                                            DWORD readBytes = 0;
                                            while (ReadFile(hFile, buf.data(), static_cast<DWORD>(buf.size()),
                                                            &readBytes, nullptr) &&
                                                   readBytes > 0)
                                            {
                                                if (needSha)
                                                {
                                                    sha.Update(buf.data(), readBytes);
                                                }
                                                if (needCrc)
                                                {
                                                    crcState = UpdateCrc32(crcState, buf.data(), readBytes);
                                                }
                                            }
                                            if (needSha)
                                            {
                                                const auto digest = sha.Final();
                                                shaHex = BytesToHexLower(digest.data(), digest.size());
                                            }
                                            if (needCrc)
                                            {
                                                crcHex = FormatCrc32Hex(~crcState);
                                            }
                                        }
                                        CloseHandle(hFile);
                                    }
                                    if (needSha)
                                    {
                                        if (g_processShaCache.size() > 2048)
                                        {
                                            g_processShaCache.clear();
                                        }
                                        g_processShaCache.emplace(key, shaHex);
                                    }
                                    if (needCrc)
                                    {
                                        if (g_processCrcCache.size() > 2048)
                                        {
                                            g_processCrcCache.clear();
                                        }
                                        g_processCrcCache.emplace(key, crcHex);
                                    }
                                    ++hashedThisTick;
                                }
                                if (!db.sha256.empty())
                                {
                                    const auto itSha = g_processShaCache.find(key);
                                    if (itSha != g_processShaCache.end() && !itSha->second.empty())
                                    {
                                        for (const auto& sig : db.sha256)
                                        {
                                            if (itSha->second == sig.value)
                                            {
                                                QueueSigReport(sig.id, 'H');
                                            }
                                        }
                                    }
                                }
                                if (!db.crc32.empty())
                                {
                                    const auto itCrc = g_processCrcCache.find(key);
                                    if (itCrc != g_processCrcCache.end() && !itCrc->second.empty())
                                    {
                                        for (const auto& sig : db.crc32)
                                        {
                                            if (itCrc->second == sig.value)
                                            {
                                                QueueSigReport(sig.id, 'C');
                                            }
                                        }
                                    }
                                }
                            }
                            CloseHandle(hProc);
                        }
                    }
                } while (Process32NextW(snap, &pe));
            }
            CloseHandle(snap);
        }
    }

    // 4. Window titles and class names
    if (!db.windows.empty())
    {
        struct WinCtx
        {
            const std::vector<VeyloraSig::Entry>* sigs;
        };
        WinCtx ctx{&db.windows};
        EnumWindows(
            [](HWND hwnd, LPARAM lParam) -> BOOL
            {
                if (!IsWindowVisible(hwnd))
                {
                    return TRUE;
                }
                const auto* c = reinterpret_cast<const WinCtx*>(lParam);
                wchar_t title[256]{};
                wchar_t cls[128]{};
                std::string tLower;
                std::string cLower;
                if (GetWindowTextW(hwnd, title, 255) > 0)
                {
                    tLower = NormalizeAsciiLower(WideToUtf8(title));
                }
                if (GetClassNameW(hwnd, cls, 127) > 0)
                {
                    cLower = NormalizeAsciiLower(WideToUtf8(cls));
                }
                for (const auto& sig : *c->sigs)
                {
                    if ((!tLower.empty() && tLower.find(sig.value) != std::string::npos) ||
                        (!cLower.empty() && cLower.find(sig.value) != std::string::npos))
                    {
                        QueueSigReport(sig.id, 'W');
                    }
                }
                return TRUE;
            },
            reinterpret_cast<LPARAM>(&ctx));
    }

    // 5. Own-process memory wildcard pattern scan (strictly capped to 4 MB / tick)
    if (!db.patterns.empty())
    {
        constexpr size_t kBudgetBytes = 4u * 1024u * 1024u;
        size_t scanned = 0;
        uintptr_t addr = g_patternScanCursor;
        MEMORY_BASIC_INFORMATION mbi{};
        for (int step = 0; step < 128 && scanned < kBudgetBytes; ++step)
        {
            if (VirtualQuery(reinterpret_cast<LPCVOID>(addr), &mbi, sizeof(mbi)) == 0)
            {
                addr = 0;
                break;
            }
            const DWORD prot = mbi.Protect & 0xFFu;
            const bool readable = prot == PAGE_READONLY || prot == PAGE_READWRITE || prot == PAGE_EXECUTE_READ ||
                                  prot == PAGE_EXECUTE_READWRITE;
            if (mbi.State == MEM_COMMIT && readable && (mbi.Protect & PAGE_GUARD) == 0 && mbi.RegionSize > 0)
            {
                const size_t take = std::min<size_t>(mbi.RegionSize, kBudgetBytes - scanned);
                const auto* bytes = reinterpret_cast<const uint8_t*>(mbi.BaseAddress);
                for (const auto& pat : db.patterns)
                {
                    if (VeyloraSig::BufferContainsPattern(bytes, take, pat))
                    {
                        QueueSigReport(pat.id, 'B');
                    }
                }
                scanned += take;
            }
            const uintptr_t next = reinterpret_cast<uintptr_t>(mbi.BaseAddress) + mbi.RegionSize;
            if (next <= addr)
            {
                addr = 0;
                break;
            }
            addr = next;
        }
        g_patternScanCursor = addr;
    }

    // 6. Named File Mapping scan (shared memory used by known cheats)
    if (!db.fileMappings.empty())
    {
        for (const auto& sig : db.fileMappings)
        {
            const int wlen = MultiByteToWideChar(CP_UTF8, 0, sig.value.c_str(), -1, nullptr, 0);
            if (wlen <= 1)
            {
                continue;
            }
            std::wstring wname(static_cast<size_t>(wlen - 1), L'\0');
            MultiByteToWideChar(CP_UTF8, 0, sig.value.c_str(), -1, wname.data(), wlen);
            HANDLE hMap = OpenFileMappingW(FILE_MAP_READ, FALSE, wname.c_str());
            if (hMap != nullptr)
            {
                CloseHandle(hMap);
                QueueSigReport(sig.id, 'F');
            }
            else if (GetLastError() == ERROR_ACCESS_DENIED)
            {
                QueueSigReport(sig.id, 'F');
            }
        }
    }

    // 7. Registry key scan (cheat drivers and tool traces)
    if (!db.registry.empty())
    {
        for (const auto& sig : db.registry)
        {
            HKEY rootKey = nullptr;
            std::string subkeyUtf8;
            if (sig.value.rfind("hkcu\\", 0) == 0)
            {
                rootKey = HKEY_CURRENT_USER;
                subkeyUtf8 = sig.value.substr(5);
            }
            else if (sig.value.rfind("hklm\\", 0) == 0)
            {
                rootKey = HKEY_LOCAL_MACHINE;
                subkeyUtf8 = sig.value.substr(5);
            }
            if (rootKey == nullptr || subkeyUtf8.empty())
            {
                continue;
            }
            const int wlen = MultiByteToWideChar(CP_UTF8, 0, subkeyUtf8.c_str(), -1, nullptr, 0);
            if (wlen <= 1)
            {
                continue;
            }
            std::wstring wsub(static_cast<size_t>(wlen - 1), L'\0');
            MultiByteToWideChar(CP_UTF8, 0, subkeyUtf8.c_str(), -1, wsub.data(), wlen);
            HKEY hKey = nullptr;
            LONG status = RegOpenKeyExW(rootKey, wsub.c_str(), 0, KEY_READ | KEY_WOW64_64KEY, &hKey);
            if (status != ERROR_SUCCESS)
            {
                status = RegOpenKeyExW(rootKey, wsub.c_str(), 0, KEY_READ | KEY_WOW64_32KEY, &hKey);
            }
            if (status == ERROR_SUCCESS)
            {
                RegCloseKey(hKey);
                QueueSigReport(sig.id, 'R');
            }
        }
    }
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

    if (CheckRdtscSpeedhack())
    {
        return {3, kFlagClockTampered};
    }

    if (CheckInlineHooksAndIat())
    {
        return {5, kFlagApiHook};
    }

    if (ScanUnbackedExecutableMemory() || ScanSuspiciousThreadStartAddresses())
    {
        return {6, kFlagInjectedModule};
    }

    // If a server-signed signature DB is loaded, run it (server decides log/kick/ban).
    // Keep hardcoded blacklist as fallback only when no server DB has arrived yet.
    bool hasServerDb = false;
    {
        std::lock_guard<std::mutex> lock(g_sigMutex);
        hasServerDb = g_hasServerSigDb;
    }
    if (hasServerDb)
    {
        RunServerSignatureScan();
        return {0, 0};
    }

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

    Core::Platform::ShowNativeWarningAndQuit(VEYLORA_OBF_A("VeyloraGuard"), msg);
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
    char tokenBuf[512]{};
    const DWORD tokenLen = GetEnvironmentVariableA(envName.c_str(), tokenBuf, sizeof(tokenBuf));
    SetEnvironmentVariableA(envName.c_str(), nullptr);
    if (tokenLen == 0 || tokenLen >= sizeof(tokenBuf))
    {
        ShowCheatTerminationNotice(5);
        return false;
    }

    const std::string token(tokenBuf, tokenLen);
    const auto tokenHash = VeyloraCrypto::Sha256::Hash(token.data(), token.size());

    if (token.rfind("v2:", 0) == 0)
    {
        // Format: v2:<expiryUnixSec>:<nonceHex32>:<sha256Hex64>:<hmacHex64>
        const size_t p1 = token.find(':', 3);
        const size_t p2 = p1 != std::string::npos ? token.find(':', p1 + 1) : std::string::npos;
        const size_t p3 = p2 != std::string::npos ? token.find(':', p2 + 1) : std::string::npos;
        if (p1 == std::string::npos || p2 == std::string::npos || p3 == std::string::npos ||
            token.find(':', p3 + 1) != std::string::npos)
        {
            ShowCheatTerminationNotice(5);
            return false;
        }

        const std::string expStr = token.substr(3, p1 - 3);
        const std::string nonceHex = token.substr(p1 + 1, p2 - p1 - 1);
        const std::string digestHex = token.substr(p2 + 1, p3 - p2 - 1);
        const std::string hmacHex = token.substr(p3 + 1);
        if (nonceHex.size() != 32 || digestHex.size() != 64 || hmacHex.size() != 64)
        {
            ShowCheatTerminationNotice(5);
            return false;
        }

        char* expEnd = nullptr;
        const long long expiry = std::strtoll(expStr.c_str(), &expEnd, 10);
        if (expEnd == expStr.c_str() || *expEnd != '\0')
        {
            ShowCheatTerminationNotice(5);
            return false;
        }

        const long long nowSec =
            std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch())
                .count();
        if (nowSec > expiry + 5 || expiry - nowSec > 120)
        {
            ShowCheatTerminationNotice(5);
            return false;
        }

        std::array<uint8_t, 32> providedMac{};
        std::array<uint8_t, kDigestLength> expectedSha{};
        if (!ParseHexExact(hmacHex, providedMac.data(), providedMac.size()) ||
            !ParseHexExact(digestHex, expectedSha.data(), expectedSha.size()))
        {
            ShowCheatTerminationNotice(5);
            return false;
        }

        const std::string launchSecret = VEYLORA_OBF_A("VeyloraMU_LaunchGuard_v2_2026!");
        const std::string signedPayload = "v2:" + expStr + ":" + nonceHex + ":" + digestHex;
        const auto* secPtr = reinterpret_cast<const uint8_t*>(launchSecret.data());
        const auto* payPtr = reinterpret_cast<const uint8_t*>(signedPayload.data());
        const auto expectedMac = VeyloraCrypto::HmacSha256(secPtr, launchSecret.size(), payPtr, signedPayload.size());
        if (!ConstantTimeEqual(expectedMac.data(), providedMac.data(), expectedMac.size()))
        {
            ShowCheatTerminationNotice(5);
            return false;
        }

        const auto [actualFnv, actualSha] = ComputeCriticalFilesDigests();
        if (actualFnv == 0 || !ConstantTimeEqual(actualSha.data(), expectedSha.data(), kDigestLength))
        {
            g_filesOk.store(false, std::memory_order_release);
            ShowCheatTerminationNotice(4);
            return false;
        }

        g_expectedFilesDigest = actualFnv;
        g_expectedFilesSha256 = actualSha;
        g_hasExpectedFilesSha256 = true;
        {
            std::lock_guard<std::mutex> lock(g_digestMutex);
            g_filesSha256 = actualSha;
            g_hasFilesSha256 = true;
            g_launcherTokenHash = tokenHash;
            g_hasLauncherTokenHash = true;
        }
        return true;
    }

    // Legacy FNV-1a token accepted only when explicitly enabled for rollback/backward compatibility.
    char legacyBuf[16]{};
    const DWORD legacyLen = GetEnvironmentVariableA("VEYLORA_ALLOW_LEGACY_LAUNCH_TOKEN", legacyBuf, sizeof(legacyBuf));
    if (legacyLen == 0 || legacyBuf[0] != '1')
    {
        ShowCheatTerminationNotice(5);
        return false;
    }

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
    g_expectedFilesSha256 = actualSha;
    g_hasExpectedFilesSha256 = true;
    {
        std::lock_guard<std::mutex> lock(g_digestMutex);
        g_filesSha256 = actualSha;
        g_hasFilesSha256 = true;
        g_launcherTokenHash = tokenHash;
        g_hasLauncherTokenHash = true;
    }
    return true;
}

void HardenProcessDacl()
{
    using ConvertSddlFn = BOOL(WINAPI*)(LPCWSTR, DWORD, PSECURITY_DESCRIPTOR*, PULONG);
    using SetObjSecFn = BOOL(WINAPI*)(HANDLE, SECURITY_INFORMATION, PSECURITY_DESCRIPTOR);
    HMODULE advapi = GetModuleHandleW(L"advapi32.dll");
    if (advapi == nullptr)
    {
        advapi = LoadLibraryW(L"advapi32.dll");
    }
    if (advapi == nullptr)
    {
        return;
    }
    auto convertSddl = reinterpret_cast<ConvertSddlFn>(
        GetProcAddress(advapi, VEYLORA_OBF_A("ConvertStringSecurityDescriptorToSecurityDescriptorW").c_str()));
    auto setObjSec = reinterpret_cast<SetObjSecFn>(
        GetProcAddress(advapi, VEYLORA_OBF_A("SetKernelObjectSecurity").c_str()));
    if (convertSddl == nullptr || setObjSec == nullptr)
    {
        return;
    }
    // Deny VM write/operation, create thread, suspend/resume, terminate, dup handle to Everyone;
    // allow SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION to Everyone and GENERIC_ALL to LocalSystem.
    PSECURITY_DESCRIPTOR sd = nullptr;
    const std::wstring sddl = VEYLORA_OBF_W(L"D:P(D;;0x000D0BFB;;;WD)(A;;0x00101400;;;WD)(A;;GA;;;SY)");
    if (convertSddl(sddl.c_str(), 1 /* SDDL_REVISION_1 */, &sd, nullptr) && sd != nullptr)
    {
        setObjSec(GetCurrentProcess(), DACL_SECURITY_INFORMATION | PROTECTED_DACL_SECURITY_INFORMATION, sd);
        LocalFree(sd);
    }
}

void HardenCurrentThreadDacl()
{
    using ConvertSddlFn = BOOL(WINAPI*)(LPCWSTR, DWORD, PSECURITY_DESCRIPTOR*, PULONG);
    using SetObjSecFn = BOOL(WINAPI*)(HANDLE, SECURITY_INFORMATION, PSECURITY_DESCRIPTOR);
    HMODULE advapi = GetModuleHandleW(L"advapi32.dll");
    if (advapi == nullptr)
    {
        advapi = LoadLibraryW(L"advapi32.dll");
    }
    if (advapi == nullptr)
    {
        return;
    }
    auto convertSddl = reinterpret_cast<ConvertSddlFn>(
        GetProcAddress(advapi, VEYLORA_OBF_A("ConvertStringSecurityDescriptorToSecurityDescriptorW").c_str()));
    auto setObjSec = reinterpret_cast<SetObjSecFn>(
        GetProcAddress(advapi, VEYLORA_OBF_A("SetKernelObjectSecurity").c_str()));
    if (convertSddl == nullptr || setObjSec == nullptr)
    {
        return;
    }
    // Deny suspend/resume, terminate, set context, write DAC/owner to Everyone;
    // allow SYNCHRONIZE | THREAD_QUERY_LIMITED_INFORMATION to Everyone and GENERIC_ALL to LocalSystem.
    PSECURITY_DESCRIPTOR sd = nullptr;
    const std::wstring sddl = VEYLORA_OBF_W(L"D:P(D;;0x000D01B3;;;WD)(A;;0x00100840;;;WD)(A;;GA;;;SY)");
    if (convertSddl(sddl.c_str(), 1 /* SDDL_REVISION_1 */, &sd, nullptr) && sd != nullptr)
    {
        setObjSec(GetCurrentThread(), DACL_SECURITY_INFORMATION | PROTECTED_DACL_SECURITY_INFORMATION, sd);
        LocalFree(sd);
    }
}

void CaptureLiveFileCrcBaselines()
{
    g_liveFileCrcBaselines.clear();
    g_liveFileCrcCursor = 0;

    wchar_t exeBuf[MAX_PATH]{};
    const DWORD len = GetModuleFileNameW(nullptr, exeBuf, MAX_PATH);
    if (len == 0 || len >= MAX_PATH)
    {
        return;
    }

    const std::filesystem::path exePath(exeBuf);
    const std::filesystem::path baseDir = exePath.parent_path();

    std::vector<std::filesystem::path> targets = {
        exePath,
        baseDir / L"Data" / L"World1" / L"EncTerrain1.att",
        baseDir / L"Data" / L"World7" / L"EncTerrain7.att",
        baseDir / L"Data" / L"World31" / L"EncTerrain31.att",
        baseDir / L"Data" / L"Items" / L"Group12_Wing.json",
        baseDir / L"Data" / L"Items" / L"Options" / L"Option.json",
        baseDir / L"Data" / L"Items" / L"Options" / L"Wings.json",
        baseDir / L"Data" / L"InGameShopScript" / L"512.2012.084" / L"IBSPackage.txt",
    };

    std::error_code ec;
    for (const auto& entry : std::filesystem::directory_iterator(baseDir, ec))
    {
        if (ec)
        {
            break;
        }
        if (!entry.is_regular_file(ec))
        {
            continue;
        }
        const std::wstring extLower = ToLowerCopy(entry.path().extension().c_str());
        if (extLower == L".dll")
        {
            targets.push_back(entry.path());
        }
    }

    for (const auto& filePath : targets)
    {
        const std::optional<std::string> bytes = Content::ReadFile(filePath);
        if (!bytes)
        {
            continue;
        }
        const uint32_t crc = ComputeCrc32(reinterpret_cast<const uint8_t*>(bytes->data()), bytes->size());
        g_liveFileCrcBaselines.emplace_back(filePath, crc);
    }
}

bool CheckLiveFileCrcIntegrity()
{
    if (g_liveFileCrcBaselines.empty())
    {
        return true;
    }
    const size_t total = g_liveFileCrcBaselines.size();
    const size_t checks = std::min<size_t>(4u, total);
    for (size_t i = 0; i < checks; ++i)
    {
        const size_t idx = (g_liveFileCrcCursor + i) % total;
        const auto& [filePath, expectedCrc] = g_liveFileCrcBaselines[idx];
        const std::optional<std::string> bytes = Content::ReadFile(filePath);
        if (!bytes)
        {
            return false;
        }
        const uint32_t actualCrc = ComputeCrc32(reinterpret_cast<const uint8_t*>(bytes->data()), bytes->size());
        if (actualCrc != expectedCrc)
        {
            return false;
        }
    }
    g_liveFileCrcCursor = (g_liveFileCrcCursor + checks) % total;
    return true;
}

void InitializePlatformBaselines()
{
    DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(), &g_mainThreadHandle,
                    THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE, 0);
    CaptureBaselineModules();
    CaptureHookAndIatBaselines();
#if defined(_MSC_VER) && (defined(_M_X64) || defined(_M_IX86))
    int extMax[4]{};
    __cpuid(extMax, 0x80000000);
    if (static_cast<uint32_t>(extMax[0]) >= 0x80000007u)
    {
        int ext7[4]{};
        __cpuid(ext7, 0x80000007);
        g_invariantTsc = (static_cast<uint32_t>(ext7[3]) & (1u << 8)) != 0;
    }
#endif
    g_hasBaselineTextHash = ComputeSelfTextSectionHash(g_baselineTextHash);
    CaptureLiveFileCrcBaselines();
    HardenProcessDacl();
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

void HardenCurrentThreadDacl() {}

bool CheckLiveFileCrcIntegrity()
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
    HardenCurrentThreadDacl();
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
                if (actualFnv != g_expectedFilesDigest ||
                    (g_hasExpectedFilesSha256 && actualSha != g_expectedFilesSha256))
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

            if (!CheckLiveFileCrcIntegrity())
            {
                g_filesOk.store(false, std::memory_order_release);
                SetDetection(4, kFlagCodeTampered);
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

void SendSessionSignalsIfReady()
{
#if VEYLORA_GUARD_KEY_CONFIGURED
    std::array<uint8_t, kNonceLength> nonce{};
    {
        std::lock_guard<std::mutex> lock(g_sessionMutex);
        if (!g_hasSessionNonce || !g_serverUsesSecureGuard || g_sessionSignalsSent)
        {
            return;
        }
        nonce = g_sessionNonce;
        g_sessionSignalsSent = true;
    }

    EnsureHwidSignalsCollected();
    std::array<uint8_t, kDigestLength> tokenHash{};
    {
        std::lock_guard<std::mutex> lock(g_digestMutex);
        if (g_hasLauncherTokenHash)
        {
            tokenHash = g_launcherTokenHash;
        }
    }

    const uint8_t envFlags = g_isVmDetected.load(std::memory_order_acquire) ? 0x01u : 0x00u;
    constexpr size_t kBodyLen = 4 + (kSignalCount * kSignalHashLength) + kDigestLength; // 76
    std::array<uint8_t, kNonceLength + 12 + kBodyLen> macInput{};
    std::memcpy(macInput.data(), nonce.data(), kNonceLength);
    std::memcpy(macInput.data() + kNonceLength, g_hwidBytes12.data(), 12);
    uint8_t* body = macInput.data() + kNonceLength + 12;
    body[0] = 1; // version
    body[1] = g_hwidPresentMask;
    body[2] = g_hwidSpoofMask;
    body[3] = envFlags;
    for (size_t i = 0; i < kSignalCount; ++i)
    {
        std::memcpy(body + 4 + (i * kSignalHashLength), g_hwidSignalHashes[i].data(), kSignalHashLength);
    }
    std::memcpy(body + 4 + (kSignalCount * kSignalHashLength), tokenHash.data(), kDigestLength);

    std::array<uint8_t, kVeyloraGuardKeyMasked.size()> key{};
    for (size_t i = 0; i < key.size(); ++i)
    {
        key[i] = static_cast<uint8_t>(kVeyloraGuardKeyMasked[i] ^ kVeyloraGuardKeyMask[i]);
    }
    const auto fullMac = VeyloraCrypto::HmacSha256(key.data(), key.size(), macInput.data(), macInput.size());
    VeyloraCrypto::SecureZero(key.data(), key.size());

    std::array<BYTE, kSessionSignalsPacketLength> pkt{};
    pkt[0] = 0xC1u;
    pkt[1] = static_cast<BYTE>(kSessionSignalsPacketLength);
    pkt[2] = kGuardPacketCode;
    pkt[3] = kSessionSignalsSubCode;
    std::memcpy(pkt.data() + 4, body, kBodyLen);
    std::memcpy(pkt.data() + 4 + kBodyLen, fullMac.data(), kMacLength);

    SocketClient->Send(pkt.data(), static_cast<int32_t>(pkt.size()));
#endif
}

void SendSecureHeartbeatIfReady()
{
#if VEYLORA_GUARD_KEY_CONFIGURED
    SendSessionSignalsIfReady();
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
    if (g_isVmDetected.load(std::memory_order_acquire))
    {
        flags = static_cast<uint8_t>(flags | kFlagVmDetected);
    }

#ifdef _WIN32
    const uint64_t clientTickMs = GetTickCount64();
#else
    const uint64_t clientTickMs = NowMonotonicMs();
#endif

    // Send v2 heartbeat (0xFA 0x05) including clientTickMs for server wall-clock drift detection.
    std::array<uint8_t, kNonceLength + 12 + 4 + 1 + 8 + kDigestLength> msg{};
    std::memcpy(msg.data(), nonce.data(), kNonceLength);
    std::memcpy(msg.data() + kNonceLength, g_hwidBytes12.data(), 12);
    const size_t counterOff = kNonceLength + 12;
    msg[counterOff + 0] = static_cast<uint8_t>(counter & 0xFFu);
    msg[counterOff + 1] = static_cast<uint8_t>((counter >> 8) & 0xFFu);
    msg[counterOff + 2] = static_cast<uint8_t>((counter >> 16) & 0xFFu);
    msg[counterOff + 3] = static_cast<uint8_t>((counter >> 24) & 0xFFu);
    msg[counterOff + 4] = flags;
    for (size_t i = 0; i < 8; ++i)
    {
        msg[counterOff + 5 + i] = static_cast<uint8_t>((clientTickMs >> (i * 8)) & 0xFFu);
    }
    std::memcpy(msg.data() + counterOff + 13, digest.data(), kDigestLength);

    std::array<uint8_t, kVeyloraGuardKeyMasked.size()> key{};
    for (size_t i = 0; i < key.size(); ++i)
    {
        key[i] = static_cast<uint8_t>(kVeyloraGuardKeyMasked[i] ^ kVeyloraGuardKeyMask[i]);
    }

    const auto fullMac = VeyloraCrypto::HmacSha256(key.data(), key.size(), msg.data(), msg.size());
    VeyloraCrypto::SecureZero(key.data(), key.size());

    std::array<BYTE, kHeartbeatV2PacketLength> pkt{};
    pkt[0] = 0xC1u;
    pkt[1] = static_cast<BYTE>(kHeartbeatV2PacketLength);
    pkt[2] = kGuardPacketCode;
    pkt[3] = kHeartbeatV2SubCode;
    std::memcpy(pkt.data() + 4, msg.data() + counterOff, 4 + 1 + 8 + kDigestLength);
    std::memcpy(pkt.data() + 4 + 4 + 1 + 8 + kDigestLength, fullMac.data(), kMacLength);

    SocketClient->Send(pkt.data(), static_cast<int32_t>(pkt.size()));
#endif
}
} // namespace

bool VeyloraGuard::EnsureLaunchedViaLauncherEarly()
{
#ifdef _WIN32
    const std::string envName = VEYLORA_OBF_A("VEYLORA_LAUNCH_TOKEN");
    char tokenBuf[512]{};
    const DWORD tokenLen = GetEnvironmentVariableA(envName.c_str(), tokenBuf, sizeof(tokenBuf));
    if (tokenLen == 0 || tokenLen >= sizeof(tokenBuf))
    {
        ShowCheatTerminationNotice(5);
        return false;
    }
#endif
    return true;
}

void VeyloraGuard::EnsureGuardKeyPushed()
{
    PushGuardKeyToNetwork();
}

void VeyloraGuard::Initialize()
{
    EnsureHwidComputed();
    if (g_initialized.exchange(true))
    {
        return;
    }

    PushGuardKeyToNetwork();
    if (!VerifyLauncherTokenAndFiles())
    {
        return;
    }

    EnsureHwidSignalsCollected();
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

    {
        std::lock_guard<std::mutex> lock(g_sessionMutex);
        std::memcpy(g_sessionNonce.data(), data + 4, kNonceLength);
        g_serverUsesSecureGuard = (data[4 + kNonceLength] & 0x01u) != 0;
        g_sessionSignalsSent = false;
        g_secureCounter = 1;
        g_hasSessionNonce = true;
        g_lastHeartbeatMs = 0;
    }
    std::lock_guard<std::mutex> sigLock(g_sigMutex);
    g_reportedSigIds.clear();
    g_pendingSigReports.clear();
}

void VeyloraGuard::OnServerSignaturePacket(const BYTE* data, int32_t size)
{
#if VEYLORA_GUARD_KEY_CONFIGURED
    // C2 lenHi lenLo FA 06 chunkIdx chunkCount totalLen[4] rawLen[4] mac[16] payload[...]
    if (data == nullptr || size < 31 || data[0] != 0xC2u || data[3] != kGuardPacketCode ||
        data[4] != kSignaturePushSubCode)
    {
        return;
    }
    const uint8_t chunkIdx = data[5];
    const uint8_t chunkCount = data[6];
    uint32_t totalLen = 0;
    uint32_t rawLen = 0;
    std::memcpy(&totalLen, data + 7, 4);
    std::memcpy(&rawLen, data + 11, 4);
    if (chunkCount == 0 || chunkIdx >= chunkCount || totalLen > VeyloraSig::kMaxRawDbBytes ||
        rawLen > VeyloraSig::kMaxRawDbBytes)
    {
        return;
    }

    const size_t chunkLen = static_cast<size_t>(size - 31);
    std::vector<uint8_t> completed;
    std::array<uint8_t, kMacLength> expectedBlobMac{};
    bool ready = false;
    {
        std::lock_guard<std::mutex> lock(g_sigMutex);
        if (chunkIdx == 0)
        {
            g_sigReasmBuf.clear();
            g_sigReasmBuf.reserve(totalLen);
            g_sigReasmExpectedTotal = totalLen;
            g_sigReasmExpectedRaw = rawLen;
            g_sigReasmChunksTotal = chunkCount;
            g_sigReasmChunksReceived = 0;
            std::memcpy(g_sigReasmMac.data(), data + 15, kMacLength);
        }
        if (chunkCount != g_sigReasmChunksTotal || totalLen != g_sigReasmExpectedTotal ||
            rawLen != g_sigReasmExpectedRaw || chunkIdx != g_sigReasmChunksReceived ||
            g_sigReasmBuf.size() + chunkLen > totalLen)
        {
            g_sigReasmBuf.clear();
            g_sigReasmChunksReceived = 0;
            return;
        }
        if (chunkLen > 0)
        {
            g_sigReasmBuf.insert(g_sigReasmBuf.end(), data + 31, data + 31 + chunkLen);
        }
        ++g_sigReasmChunksReceived;
        if (g_sigReasmChunksReceived == g_sigReasmChunksTotal && g_sigReasmBuf.size() == totalLen)
        {
            completed.swap(g_sigReasmBuf);
            expectedBlobMac = g_sigReasmMac;
            g_sigReasmChunksReceived = 0;
            ready = true;
        }
    }

    if (!ready)
    {
        return;
    }

    std::array<uint8_t, kNonceLength> nonce{};
    {
        std::lock_guard<std::mutex> slock(g_sessionMutex);
        if (!g_hasSessionNonce)
        {
            return;
        }
        nonce = g_sessionNonce;
    }

    // Verify HMAC-SHA256(key, "VLSIG1" || nonce || compLen[4] || rawLen[4] || completed)
    std::vector<uint8_t> macInput(6 + kNonceLength + 8 + completed.size());
    std::memcpy(macInput.data(), "VLSIG1", 6);
    std::memcpy(macInput.data() + 6, nonce.data(), kNonceLength);
    std::memcpy(macInput.data() + 6 + kNonceLength, &totalLen, 4);
    std::memcpy(macInput.data() + 10 + kNonceLength, &rawLen, 4);
    if (!completed.empty())
    {
        std::memcpy(macInput.data() + 14 + kNonceLength, completed.data(), completed.size());
    }

    std::array<uint8_t, kVeyloraGuardKeyMasked.size()> key{};
    for (size_t i = 0; i < key.size(); ++i)
    {
        key[i] = static_cast<uint8_t>(kVeyloraGuardKeyMasked[i] ^ kVeyloraGuardKeyMask[i]);
    }
    const auto computed = VeyloraCrypto::HmacSha256(key.data(), key.size(), macInput.data(), macInput.size());
    VeyloraCrypto::SecureZero(key.data(), key.size());

    uint8_t diff = 0;
    for (size_t i = 0; i < kMacLength; ++i)
    {
        diff |= static_cast<uint8_t>(computed[i] ^ expectedBlobMac[i]);
    }
    if (diff != 0)
    {
        return; // Reject forged/tampered signature DB; keep previous/fallback table.
    }

    std::vector<uint8_t> raw;
    if (!VeyloraSig::DecompressLz(completed.data(), completed.size(), rawLen, raw))
    {
        return;
    }

    const std::string canonical(reinterpret_cast<const char*>(raw.data()), raw.size());
    VeyloraSig::Database parsed;
    if (!VeyloraSig::ParseCanonicalDb(canonical, parsed))
    {
        return;
    }

    std::lock_guard<std::mutex> lock(g_sigMutex);
    g_serverSigDb = std::move(parsed);
    g_hasServerSigDb = true;
#else
    (void)data;
    (void)size;
#endif
}

void VeyloraGuard::Tick()
{
    if (!g_initialized.load(std::memory_order_acquire))
    {
        return;
    }

    if (!g_guardKeyPushed.load(std::memory_order_acquire))
    {
        PushGuardKeyToNetwork();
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
        g_sessionSignalsSent = false;
        g_lastHeartbeatMs = 0;
        return;
    }

    SendPendingSigReportsIfReady();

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
