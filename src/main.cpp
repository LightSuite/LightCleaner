#include <cwchar>
#include <string>
#include <vector>

#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <objbase.h>
#include <shellapi.h>
#include <commctrl.h>
#include <shobjidl.h>

#include "app.h"
#include "app_version.h"
#include "auto_clean.h"
#include "text.h"
#include "ui/main_window.h"

namespace {

struct ComScope {
    HRESULT hr;
    ComScope()
        : hr(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE))
    {
    }
    ~ComScope()
    {
        if (SUCCEEDED(hr))
            CoUninitialize();
    }
    ComScope(const ComScope&) = delete;
    ComScope& operator=(const ComScope&) = delete;
};

void enable_per_monitor_dpi()
{
    HMODULE user32 = GetModuleHandleW(L"user32.dll");
    if (!user32)
        return;
    using SetProcessDpiAwarenessContextFn = BOOL(WINAPI*)(DPI_AWARENESS_CONTEXT);
    auto set_context = reinterpret_cast<SetProcessDpiAwarenessContextFn>(
        reinterpret_cast<void*>(GetProcAddress(user32, "SetProcessDpiAwarenessContext")));
    if (set_context) {
        if (set_context(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2))
            return;
        if (GetLastError() == ERROR_ACCESS_DENIED)
            return; // Already set by the manifest.
    }
    using SetProcessDpiAwareFn = BOOL(WINAPI*)();
    auto set_aware = reinterpret_cast<SetProcessDpiAwareFn>(
        reinterpret_cast<void*>(GetProcAddress(user32, "SetProcessDPIAware")));
    if (set_aware)
        set_aware();
}

void write_console_line(const std::wstring& text)
{
    if (AttachConsole(ATTACH_PARENT_PROCESS)) {
        HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
        if (out && out != INVALID_HANDLE_VALUE) {
            DWORD written = 0;
            std::wstring line = text + L"\r\n";
            WriteConsoleW(out, line.c_str(), static_cast<DWORD>(line.size()), &written, nullptr);
        }
        FreeConsole();
    }
}

} // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int)
{
    enable_per_monitor_dpi();
    ComScope com;
    SetCurrentProcessExplicitAppUserModelID(L"LightSuite.LightCleaner");
    INITCOMMONCONTROLSEX controls{ sizeof(controls), ICC_STANDARD_CLASSES };
    InitCommonControlsEx(&controls);

    bool start_minimized = false;
    bool start_silent = false;
    bool auto_clean = false;
    bool quiet = false;
    bool quit_flag = false;
    bool version_flag = false;
    bool analyze_flag = false;
    std::wstring profile_name;
    std::wstring json_path;

    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argv) {
        for (int i = 1; i < argc; ++i) {
            std::wstring arg = argv[i];
            if (arg == L"--minimized" || arg == L"--tray") {
                start_minimized = true;
            } else if (arg == L"--silent") {
                start_silent = true;
            } else if (arg == L"--auto-clean") {
                auto_clean = true;
            } else if (arg == L"--quiet") {
                quiet = true;
            } else if (arg == L"--quit") {
                quit_flag = true;
            } else if (arg == L"--version") {
                version_flag = true;
            } else if (arg == L"--analyze") {
                analyze_flag = true;
            } else if (arg == L"--profile" && i + 1 < argc) {
                profile_name = argv[++i];
            } else if (arg == L"--json" && i + 1 < argc) {
                json_path = argv[++i];
            }
        }
        LocalFree(argv);
    }

    if (version_flag) {
        write_console_line(L"LightCleaner v" LIGHTCLEANER_VERSION_WIDE);
        return 0;
    }

    if (analyze_flag) {
        if (json_path.empty()) {
            write_console_line(L"usage: LightCleaner --analyze [--profile \"<name>\"] --json <path>");
            return 12;
        }
        return run_analyze_cli(profile_name, json_path);
    }

    if (quit_flag) {
        HWND existing = FindWindowW(MainWindow::kClassName, nullptr);
        if (existing)
            PostMessageW(existing, MainWindow::WM_APP_QUIT, 0, 0);
        return 0;
    }

    if (auto_clean) {
        if (profile_name.empty()) {
            write_console_line(L"usage: LightCleaner --auto-clean --profile \"<name>\" [--quiet]");
            return 12;
        }
        return run_auto_clean_cli(profile_name, quiet);
    }

    HANDLE mutex = CreateMutexW(nullptr, TRUE, L"Local\\LightCleaner.SingleInstance");
    if (mutex && GetLastError() == ERROR_ALREADY_EXISTS) {
        HWND existing = FindWindowW(MainWindow::kClassName, nullptr);
        if (existing && !start_silent) {
            if (IsIconic(existing))
                ShowWindow(existing, SW_RESTORE);
            PostMessageW(existing, MainWindow::WM_APP_SHOW, 0, 0);
        }
        CloseHandle(mutex);
        return 0;
    }

    if (!text_init()) {
        MessageBoxW(nullptr, L"LightCleaner could not initialize DirectWrite text rendering.", L"LightCleaner",
                    MB_ICONERROR | MB_OK);
        if (mutex) {
            ReleaseMutex(mutex);
            CloseHandle(mutex);
        }
        return 1;
    }

    int exit_code = 0;
    {
        App app;
        std::wstring error;
        if (app.init(instance, start_minimized, start_silent, &error)) {
            app.run();
            app.shutdown();
        } else {
            std::wstring msg = L"LightCleaner could not start:\n\n" + error;
            MessageBoxW(nullptr, msg.c_str(), L"LightCleaner", MB_ICONERROR | MB_OK);
            exit_code = 1;
        }
    }
    text_shutdown();
    if (mutex) {
        ReleaseMutex(mutex);
        CloseHandle(mutex);
    }
    return exit_code;
}
