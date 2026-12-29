#include "stdafx.h"

#include "VeyloraModules/CrashReporter.h"

#ifdef _WIN32

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <windows.h>

namespace VeyloraModules::CrashReporter
{
namespace
{
std::atomic<bool> s_handling{false};

void WriteRaw(HANDLE file, const char* text, int length)
{
    if (file == INVALID_HANDLE_VALUE || text == nullptr || length <= 0)
    {
        return;
    }

    DWORD written = 0;
    WriteFile(file, text, static_cast<DWORD>(length), &written, nullptr);
}

void WriteLine(HANDLE file, const char* text)
{
    if (text == nullptr)
    {
        return;
    }

    const size_t len = std::strlen(text);
    if (len > 0)
    {
        WriteRaw(file, text, static_cast<int>(len));
    }
    WriteRaw(file, "\r\n", 2);
}

void FormatModuleOffset(const void* address, char* outName, size_t outNameSize, unsigned long long* outBase,
                        unsigned long long* outRva)
{
    std::snprintf(outName, outNameSize, "unknown");
    *outBase = 0;
    *outRva = 0;

    if (address == nullptr)
    {
        return;
    }

    HMODULE module = nullptr;
    if (!GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                            reinterpret_cast<LPCSTR>(address), &module) ||
        module == nullptr)
    {
        return;
    }

    char path[MAX_PATH] = {};
    const DWORD pathLen = GetModuleFileNameA(module, path, MAX_PATH);
    if (pathLen > 0)
    {
        const char* baseName = path;
        for (DWORD i = 0; i < pathLen; ++i)
        {
            if (path[i] == '\\' || path[i] == '/')
            {
                baseName = path + i + 1;
            }
        }
        std::snprintf(outName, outNameSize, "%s", baseName);
    }

    const auto addrVal = static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(address));
    const auto baseVal = static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(module));
    *outBase = baseVal;
    *outRva = (addrVal >= baseVal) ? (addrVal - baseVal) : 0;
}

const char* AccessTypeName(ULONG_PTR accessType)
{
    switch (accessType)
    {
    case 0:
        return "read";
    case 1:
        return "write";
    case 8:
        return "DEP";
    default:
        return "unknown";
    }
}

LONG WINAPI VeyloraUnhandledExceptionFilter(EXCEPTION_POINTERS* ep)
{
    bool expected = false;
    if (!s_handling.compare_exchange_strong(expected, true))
    {
        return EXCEPTION_CONTINUE_SEARCH;
    }

    HANDLE file = CreateFileA("VeyloraCrash.log", FILE_APPEND_DATA, FILE_SHARE_READ, nullptr, OPEN_ALWAYS,
                              FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE)
    {
        return EXCEPTION_CONTINUE_SEARCH;
    }

    char line[512] = {};
    SYSTEMTIME st = {};
    GetLocalTime(&st);

    WriteLine(file, "================================================================");
    int n = std::snprintf(line, sizeof(line), "[%04u-%02u-%02u %02u:%02u:%02u.%03u] Unhandled exception", st.wYear,
                          st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond, st.wMilliseconds);
    WriteLine(file, (n > 0) ? line : "Unhandled exception");

    if (ep != nullptr && ep->ExceptionRecord != nullptr)
    {
        const EXCEPTION_RECORD* rec = ep->ExceptionRecord;
        char modName[128] = {};
        unsigned long long modBase = 0;
        unsigned long long modRva = 0;
        FormatModuleOffset(rec->ExceptionAddress, modName, sizeof(modName), &modBase, &modRva);

        const auto excAddr = static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(rec->ExceptionAddress));
        n = std::snprintf(line, sizeof(line),
                          "Code:    0x%08lX\r\nAddress: 0x%016llX (%s + 0x%llX, base 0x%016llX)",
                          static_cast<unsigned long>(rec->ExceptionCode), excAddr, modName, modRva, modBase);
        WriteLine(file, (n > 0) ? line : "");

        if ((rec->ExceptionCode == EXCEPTION_ACCESS_VIOLATION || rec->ExceptionCode == EXCEPTION_IN_PAGE_ERROR) &&
            rec->NumberParameters >= 2)
        {
            const auto targetAddr = static_cast<unsigned long long>(rec->ExceptionInformation[1]);
            n = std::snprintf(line, sizeof(line), "Fault:   %s at 0x%016llX",
                              AccessTypeName(rec->ExceptionInformation[0]), targetAddr);
            WriteLine(file, (n > 0) ? line : "");
        }
    }

#if defined(_M_X64) || defined(__x86_64__)
    if (ep != nullptr && ep->ContextRecord != nullptr)
    {
        const CONTEXT* ctx = ep->ContextRecord;
        WriteLine(file, "Registers (x64):");
        n = std::snprintf(line, sizeof(line),
                          "  RIP=0x%016llX RSP=0x%016llX RBP=0x%016llX\r\n"
                          "  RAX=0x%016llX RBX=0x%016llX RCX=0x%016llX\r\n"
                          "  RDX=0x%016llX RSI=0x%016llX RDI=0x%016llX\r\n"
                          "  R8 =0x%016llX R9 =0x%016llX R10=0x%016llX\r\n"
                          "  R11=0x%016llX R12=0x%016llX R13=0x%016llX\r\n"
                          "  R14=0x%016llX R15=0x%016llX",
                          static_cast<unsigned long long>(ctx->Rip), static_cast<unsigned long long>(ctx->Rsp),
                          static_cast<unsigned long long>(ctx->Rbp), static_cast<unsigned long long>(ctx->Rax),
                          static_cast<unsigned long long>(ctx->Rbx), static_cast<unsigned long long>(ctx->Rcx),
                          static_cast<unsigned long long>(ctx->Rdx), static_cast<unsigned long long>(ctx->Rsi),
                          static_cast<unsigned long long>(ctx->Rdi), static_cast<unsigned long long>(ctx->R8),
                          static_cast<unsigned long long>(ctx->R9), static_cast<unsigned long long>(ctx->R10),
                          static_cast<unsigned long long>(ctx->R11), static_cast<unsigned long long>(ctx->R12),
                          static_cast<unsigned long long>(ctx->R13), static_cast<unsigned long long>(ctx->R14),
                          static_cast<unsigned long long>(ctx->R15));
        WriteLine(file, (n > 0) ? line : "");
    }
#endif

    void* frames[24] = {};
    const USHORT frameCount = CaptureStackBackTrace(0, 24, frames, nullptr);
    WriteLine(file, "Stack:");
    for (USHORT i = 0; i < frameCount; ++i)
    {
        char modName[128] = {};
        unsigned long long modBase = 0;
        unsigned long long modRva = 0;
        FormatModuleOffset(frames[i], modName, sizeof(modName), &modBase, &modRva);
        const auto frameAddr = static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(frames[i]));
        n = std::snprintf(line, sizeof(line), "  #%02u 0x%016llX (%s + 0x%llX)", static_cast<unsigned>(i), frameAddr,
                          modName, modRva);
        WriteLine(file, (n > 0) ? line : "");
    }

    CloseHandle(file);
    return EXCEPTION_CONTINUE_SEARCH;
}
} // namespace

void Install()
{
    SetUnhandledExceptionFilter(VeyloraUnhandledExceptionFilter);
}

} // namespace VeyloraModules::CrashReporter

#else

namespace VeyloraModules::CrashReporter
{
void Install()
{
}
} // namespace VeyloraModules::CrashReporter

#endif
