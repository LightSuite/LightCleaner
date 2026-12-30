#include <cwchar>
#include <cwctype>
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
#include "platform/storage.h"
#include "platform/task_scheduler.h"
#include "platform/util.h"
#include "text.h"
#include "ui/main_window.h"

int WINAPI setup_entry(HINSTANCE, HINSTANCE, PWSTR, int);

namespace {

bool contains_ci(const std::wstring& text, const wchar_t* needle)
{
    const size_t n = wcslen(needle);
    if (n == 0 || text.size() < n)
        return false;
    for (size_t i = 0; i + n <= text.size(); ++i) {
        bool match = true;
        for (size_t j = 0; j < n; ++j) {
            if (towlower(text[i + j]) != towlower(needle[j])) {
                match = false;
                break;
            }
        }
        if (match)
            return true;
    }
    return false;
}

bool wants_setup_mode()
{
    std::wstring self = exe_path();
    const size_t slash = self.find_last_of(L"\\/");
    if (slash != std::wstring::npos)
        self = self.substr(slash + 1);
    if (contains_ci(self, L"setup") || contains_ci(self, L"uninstall"))
        return true;
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    bool setup_arg = false;
    if (argv) {
        for (int i = 1; i < argc && !setup_arg; ++i) {
            const std::wstring a = argv[i];
            setup_arg = a == L"--uninstall" || a == L"--uninstall-continue" ||
                        a == L"--unattended" || a == L"--elevated" ||
                        a == L"--no-system" || a == L"--no-shortcuts" ||
                        a == L"--no-desktop" || a == L"--no-startmenu" ||
                        a == L"--no-launch" || a == L"--startup" ||
                        a == L"--no-startup" || a == L"--remove-data" ||
                        a == L"--auto" || a == L"--dir";
        }
        LocalFree(argv);
    }
    return setup_arg;
}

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

std::wstring parameters_from_command_line(const wchar_t* cmd)
{
    if (!cmd)
        return std::wstring();
    const wchar_t* p = cmd;
    while (*p == L' ' || *p == L'\t')
        ++p;
    if (*p == L'"') {
        ++p;
        while (*p && *p != L'"')
            ++p;
        if (*p == L'"')
            ++p;
    } else {
        while (*p && *p != L' ' && *p != L'\t')
            ++p;
    }
    while (*p == L' ' || *p == L'\t')
        ++p;
    return std::wstring(p);
}

// Top-level startup/error alerts use the native Windows task dialog (Common
// Controls 6.0), falling back to MessageBoxW only if it cannot be shown.
void show_alert(const std::wstring& message, const std::wstring& title, bool warning = false)
{
    TASKDIALOGCONFIG cfg{};
    cfg.cbSize = sizeof(cfg);
    cfg.dwFlags = TDF_ALLOW_DIALOG_CANCELLATION;
    cfg.pszWindowTitle = title.c_str();
    cfg.pszMainIcon = warning ? TD_WARNING_ICON : TD_ERROR_ICON;
    cfg.pszContent = message.c_str();
    cfg.dwCommonButtons = TDCBF_OK_BUTTON;
    if (FAILED(TaskDialogIndirect(&cfg, nullptr, nullptr, nullptr)))
        MessageBoxW(nullptr, message.c_str(), title.c_str(),
                    (warning ? MB_ICONWARNING : MB_ICONERROR) | MB_OK);
}

// Hands foreground permission from this (usually medium-IL launcher) process
// to the already-running instance and asks it to restore/show its window.
// start_minimized/start_silent launches only ensure the instance exists.
void activate_existing(HWND existing, bool start_minimized, bool start_silent)
{
    if (!existing || start_minimized || start_silent)
        return;
    DWORD pid = 0;
    GetWindowThreadProcessId(existing, &pid);
    if (pid)
        AllowSetForegroundWindow(pid);
    if (IsIconic(existing))
        ShowWindow(existing, SW_RESTORE);
    PostMessageW(existing, MainWindow::WM_APP_SHOW, 0, 0);
}

// Relaunches this production GUI process elevated via the standard UAC "runas"
// verb, preserving the original arguments. Returns false after showing a clear
// message when the user declines or elevation is unavailable.
bool relaunch_elevated(bool start_minimized, bool start_silent)
{
    const std::wstring self = exe_path();
    if (self.empty()) {
        show_alert(L"LightCleaner could not resolve its executable path.", L"LightCleaner");
        return false;
    }
    std::wstring params = parameters_from_command_line(GetCommandLineW());
    if (!params.empty())
        params += L' ';
    params += L"--relaunch-elevated";

    SHELLEXECUTEINFOW sei{};
    sei.cbSize = sizeof(sei);
    sei.fMask = SEE_MASK_NOCLOSEPROCESS;
    sei.lpVerb = L"runas";
    sei.lpFile = self.c_str();
    sei.lpParameters = params.c_str();
    sei.nShow = start_silent ? SW_HIDE : (start_minimized ? SW_SHOWMINNOACTIVE : SW_SHOWNORMAL);
    if (!ShellExecuteExW(&sei)) {
        const DWORD err = GetLastError();
        std::wstring msg;
        if (err == ERROR_CANCELLED) {
            msg = L"LightCleaner needs administrator rights to clean and optimize Windows.\n\n"
                  L"Run it again and accept the User Account Control prompt.";
        } else {
            msg = L"LightCleaner could not start with administrator rights:\n\n" + format_win_error(err);
        }
        show_alert(msg, L"LightCleaner", true);
        return false;
    }
    if (sei.hProcess)
        CloseHandle(sei.hProcess);
    return true;
}

} // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int)
{
    if (wants_setup_mode())
        return setup_entry(instance, nullptr, nullptr, 0);
    enable_per_monitor_dpi();
    ComScope com;
    INITCOMMONCONTROLSEX controls{ sizeof(controls), ICC_STANDARD_CLASSES };
    InitCommonControlsEx(&controls);

    bool start_minimized = false;
    bool start_silent = false;
    bool auto_clean = false;
    bool quiet = false;
    bool quit_flag = false;
    bool version_flag = false;
    bool analyze_flag = false;
    bool relaunch_attempted = false;
    bool dev_mode = lc_exe_name_is_dev(exe_path());
    std::wstring profile_name;
    std::wstring json_path;
    std::wstring dev_root_arg;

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
            } else if (arg == L"--dev") {
                dev_mode = true;
            } else if (arg == L"--dev-root" && i + 1 < argc) {
                dev_root_arg = argv[++i];
            } else if (arg == L"--relaunch-elevated") {
                relaunch_attempted = true;
            } else if (arg == L"--elevated-launch") {
                relaunch_attempted = true;
            }
        }
        LocalFree(argv);
    }

    lc_set_dev_mode(dev_mode);

    if (dev_mode) {
        // Refuse to run elevated in dev: the harness must never be elevated.
        if (is_user_elevated()) {
            show_alert(L"LightCleaner DEV must not run elevated. Aborting.", L"LightCleaner DEV");
            return 1;
        }
        // Resolve the sandbox root (mandatory in dev).
        std::wstring root = dev_root_arg;
        if (root.empty()) {
            root = temp_dir() + L"\\LightCleaner-dev-sandbox";
        }
        lc_set_dev_root(root);
        std::wstring canon_root = lc_dev_root();
        if (canon_root.empty()) {
            show_alert(L"LightCleaner DEV could not resolve a valid sandbox root "
                       L"(--dev-root). Aborting.",
                       L"LightCleaner DEV");
            return 1;
        }
        ensure_directory(canon_root);

        // Fail closed: isolated storage must resolve to the DEV leaf.
        const std::wstring appdata = appdata_dir();
        const std::wstring expected = lc_data_root_path(appdata, true);
        const std::wstring roaming = appdata.empty() ? std::wstring() : storage_root();
        if (appdata.empty() || _wcsicmp(roaming.c_str(), expected.c_str()) != 0) {
            show_alert(L"LightCleaner DEV could not resolve its isolated data folders. "
                       L"Aborting instead of touching the installed app's data.",
                       L"LightCleaner DEV");
            return 1;
        }
    }

    SetCurrentProcessExplicitAppUserModelID(lc_app_user_model_id(dev_mode));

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
        HWND existing = FindWindowW(MainWindow::class_name(), nullptr);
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

    // Activate an existing main window before doing any elevation work: a
    // second launch from Start Menu/desktop must reuse the running instance
    // (including a tray-only one) instead of spawning another elevated copy.
    {
        HWND existing = FindWindowW(MainWindow::class_name(), nullptr);
        if (existing) {
            activate_existing(existing, start_minimized, start_silent);
            return 0;
        }
    }

    // Production GUI runs elevated by default so machine-wide cleaning,
    // schedules and Optimize tweaks are usable without manual "Run as
    // administrator". The installer registers an on-demand elevated launch
    // task; starting it avoids a UAC prompt on every launch. If the task is
    // missing or stale, fall back to a one-time runas relaunch. DEV never
    // takes this path.
    if (!dev_mode) {
        if (!is_user_elevated()) {
            if (relaunch_attempted) {
                show_alert(L"LightCleaner still does not have administrator rights after the elevation "
                           L"request.\n\nSign in with an administrator account or ask an administrator to "
                           L"allow LightCleaner.",
                           L"LightCleaner");
                return 1;
            }
            std::wstring task_error;
            if (task_launch_run(exe_path(), task_error))
                return 0;
            HWND existing = FindWindowW(MainWindow::class_name(), nullptr);
            if (existing) {
                activate_existing(existing, start_minimized, start_silent);
                return 0;
            }
            if (relaunch_elevated(start_minimized, start_silent))
                return 0;
            return 1;
        }
        HWND existing = FindWindowW(MainWindow::class_name(), nullptr);
        if (existing) {
            activate_existing(existing, start_minimized, start_silent);
            return 0;
        }
    }

    HANDLE mutex = CreateMutexW(nullptr, TRUE, lc_single_instance_mutex(dev_mode));
    if (dev_mode && !mutex) {
        // Fail closed: a DEV instance whose isolated mutex cannot be created
        // must abort, never fall through toward the prod single-instance path.
        show_alert(L"LightCleaner DEV could not create its single-instance mutex. "
                   L"Aborting instead of risking the installed app's instance.",
                   L"LightCleaner DEV");
        return 1;
    }
    if (mutex && GetLastError() == ERROR_ALREADY_EXISTS) {
        HWND existing = FindWindowW(MainWindow::class_name(), nullptr);
        if (existing)
            activate_existing(existing, start_minimized, start_silent);
        CloseHandle(mutex);
        return 0;
    }

    if (!text_init()) {
        show_alert(L"LightCleaner could not initialize DirectWrite text rendering.", L"LightCleaner");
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
            show_alert(msg, L"LightCleaner");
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
