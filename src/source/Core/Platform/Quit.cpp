#include "stdafx.h"

#include "Quit.h"
#include "ErrorDialog.h"

#include "Core/Platform/WinCompat.h"
#include "Core/Utilities/Log/MuLogger.h"

#include <SDL3/SDL.h>

#include <atomic>
// [VEYLORA-CUSTOM START: Veylora modification]
#ifdef _WIN32
#include <windows.h>
#endif
// [VEYLORA-CUSTOM END]

namespace Core::Platform
{
namespace
{
std::atomic<bool> s_quitRequested = false;
// [VEYLORA-CUSTOM START: Veylora modification]

#ifdef _WIN32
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
#endif
} // namespace
// [VEYLORA-CUSTOM END]

void RequestQuit()
{
    s_quitRequested = true;
    // Wakes the loop sooner; before SDL's events run the push fails and the flag alone carries the request.
    SDL_Event quit;
    SDL_zero(quit);
    quit.type = SDL_EVENT_QUIT;
    if (!SDL_PushEvent(&quit))
    {
        MU_LOG_INFO(mu::log::Get("core"), "The quit request waits for the loop: {}", SDL_GetError());
    }
}

bool QuitRequested()
{
    return s_quitRequested;
}

void ShowFatalError(const std::string& title, const std::string& message)
{
    MU_LOG_ERROR(mu::log::Get("core"), "{}: {}", title, message);
    // A failed load often goes on and fails again before the loop quits: the player sees the first error only.
    if (!s_quitRequested.exchange(true))
    {
        ErrorDialog::Show(title, message, false);
    }
    RequestQuit();
}

void ShowFatalError(const wchar_t* title, const wchar_t* message)
{
    ShowFatalError(title != nullptr ? mu_wchar_to_utf8(title) : std::string("Error"), mu_wchar_to_utf8(message));
}

// [VEYLORA-CUSTOM START: Veylora modification]
void ShowNativeWarningAndQuit(const std::string& title, const std::string& message)
{
    MU_LOG_ERROR(mu::log::Get("core"), "{}: {}", title, message);
    if (!s_quitRequested.exchange(true))
    {
#ifdef _WIN32
        // Standalone top-most Win32 dialog so startup notices are visible even while g_sdlWindow is hidden.
        const std::wstring wideTitle = Utf8ToWide(title);
        const std::wstring wideMsg = Utf8ToWide(message);
        MessageBoxW(nullptr, wideMsg.c_str(), wideTitle.c_str(),
                    MB_OK | MB_ICONWARNING | MB_TOPMOST | MB_SETFOREGROUND);
#else
        (void)title;
        (void)message;
#endif
    }
    RequestQuit();
}

// [VEYLORA-CUSTOM END]
void ShowError(const std::string& title, const std::string& message)
{
    MU_LOG_ERROR(mu::log::Get("core"), "{}: {}", title, message);
    if (!s_quitRequested && ErrorDialog::Show(title, message, true) == ErrorDialog::Choice::Quit)
    {
        RequestQuit();
    }
}
} // namespace Core::Platform
