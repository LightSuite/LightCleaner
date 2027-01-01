// LightCleaner Setup - self-contained installer and uninstaller.
//
// Modes:
//   (no args)                     Installer UI (asInvoker; elevates on Install)
//   --uninstall                   Uninstaller UI
//   --unattended [--dir <path>] [--no-system] [--no-shortcuts]
//                                 Silent install for QA/automation
//   --uninstall-continue <dir> <0|1>
//                                 Internal: cleanup step run from a temp copy
//   --elevated                    Internal: marks the elevated relaunch
//
// The installer and app are the same executable: setup mode is selected by
// a "setup"/"uninstall" file name (or setup CLI flags), and installation
// copies this binary to LightCleaner.exe. No embedded PE payload.

#include <algorithm>
#include <cstdio>
#include <cwchar>
#include <cwctype>
#include <string>
#include <vector>

#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <windowsx.h>
#include <objbase.h>
#include <oleauto.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <initguid.h>
#include <knownfolders.h>
#include <taskschd.h>

#include "app_icon.h"
#include "app_version.h"
#include "gfx.h"
#include "text.h"
#include "theme.h"
#include "ui_style.h"
#include "widgets.h"
#include "../platform/default_apps.h"
#include "../platform/shell_entries.h"

namespace {

constexpr wchar_t kAppName[] = L"LightCleaner";
constexpr wchar_t kPublisher[] = L"Daniel Khadour";
constexpr wchar_t kRepoUrl[] = L"https://github.com/LightSuite/LightCleaner";
constexpr wchar_t kUninstallKey[] =
    L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\LightCleaner";
constexpr wchar_t kRunKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr UINT kMsgQuitApp = WM_APP + 21; // MainWindow::WM_APP_QUIT

struct Options {
    bool uninstall_mode = false;
    bool elevated = false;
    bool unattended = false;
    bool no_system = false;
    bool no_shortcuts = false;
    bool no_desktop = false;
    bool no_startmenu = false;
    bool no_launch = false;
    bool startup = false;
    bool startup_set = false;
    std::wstring dir_override;
    std::wstring uninstall_dir;
    bool uninstall_remove_data = false;
    bool uninstall_continue = false;
    bool auto_go = false;
};

Options g_opt;

struct SetupState {
    enum class Mode { Install, Uninstall };
    enum class Stage { Idle, Busy, Done };
    Mode mode = Mode::Install;
    Stage stage = Stage::Idle;
    bool opt_desktop = true;
    bool opt_start_menu = true;
    bool opt_launch = true;
    bool opt_startup = false;
    bool opt_remove_data = false;
    bool installed_before = false;
    bool install_ok = false;
    std::wstring install_dir;
    std::wstring status;
    bool status_error = false;
    HWND hwnd = nullptr;
    Theme theme;
    UiFonts fonts;
    int dpi = 96;
    HICON icon = nullptr;
    RECT rc_opt1{}, rc_opt2{}, rc_opt3{}, rc_opt4{}, rc_primary{}, rc_secondary{};
    bool hover_primary = false, hover_secondary = false;
    int s(int v) const { return MulDiv(v, dpi, 96); }
};

#ifdef LIGHTCLEANER_UX_HARNESS
// Tests-only seams (render/UX harness; never compiled into the app). When set,
// they replace the real install / uninstall / launch side effects.
bool (*g_ux_setup_install)(SetupState&, const std::wstring&, bool, bool, bool, bool, std::wstring&, bool&) = nullptr;
bool (*g_ux_setup_uninstall)(SetupState&) = nullptr;
void (*g_ux_setup_launch)(const std::wstring&) = nullptr;
#endif

std::wstring known_folder(REFKNOWNFOLDERID id)
{
    PWSTR raw = nullptr;
    std::wstring out;
    if (SUCCEEDED(SHGetKnownFolderPath(id, 0, nullptr, &raw)) && raw) {
        out = raw;
        CoTaskMemFree(raw);
    }
    return out;
}

std::wstring join_ws(const std::wstring& a, const std::wstring& b)
{
    if (a.empty())
        return b;
    if (a.back() == L'\\')
        return a + b;
    return a + L"\\" + b;
}

std::wstring lower_ws(const std::wstring& s)
{
    std::wstring out = s;
    for (wchar_t& c : out) {
        if (c >= L'A' && c <= L'Z')
            c = static_cast<wchar_t>(c - L'A' + L'a');
    }
    return out;
}

bool file_exists(const std::wstring& path)
{
    return GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES;
}

std::wstring module_path()
{
    wchar_t buf[MAX_PATH * 4] = L"";
    DWORD n = GetModuleFileNameW(nullptr, buf, static_cast<DWORD>(std::size(buf)));
    return std::wstring(buf, n);
}

std::wstring default_install_dir()
{
    std::wstring pf = known_folder(FOLDERID_ProgramFiles);
    if (pf.empty()) {
        wchar_t buf[MAX_PATH] = L"";
        if (GetEnvironmentVariableW(L"ProgramFiles", buf, MAX_PATH))
            pf = buf;
    }
    return join_ws(pf.empty() ? L"C:\\Program Files" : pf, L"LightCleaner");
}

// Shortcuts go to the all-users locations because LightCleaner installs for
// all users; legacy per-user links from older builds are removed on update
// and uninstall.
std::wstring shortcut_path(REFKNOWNFOLDERID folder, const wchar_t* name)
{
    const std::wstring dir = known_folder(folder);
    return dir.empty() ? std::wstring() : join_ws(dir, name);
}

std::wstring desktop_lnk()
{
    return shortcut_path(FOLDERID_PublicDesktop, L"LightCleaner.lnk");
}

std::wstring desktop_lnk_legacy()
{
    return shortcut_path(FOLDERID_Desktop, L"LightCleaner.lnk");
}

std::wstring startmenu_lnk()
{
    return shortcut_path(FOLDERID_CommonPrograms, L"LightCleaner.lnk");
}

std::wstring startmenu_lnk_legacy()
{
    return shortcut_path(FOLDERID_Programs, L"LightCleaner.lnk");
}

bool is_elevated()
{
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token))
        return false;
    TOKEN_ELEVATION elev{};
    DWORD size = 0;
    const bool ok = GetTokenInformation(token, TokenElevation, &elev, sizeof(elev), &size) && elev.TokenIsElevated;
    CloseHandle(token);
    return ok;
}

bool create_link(const std::wstring& lnk, const std::wstring& target, const std::wstring& workdir,
                 const std::wstring& desc, const std::wstring& icon)
{
    IShellLinkW* link = nullptr;
    if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_IShellLinkW,
                                reinterpret_cast<void**>(&link))) ||
        !link)
        return false;
    link->SetPath(target.c_str());
    if (!workdir.empty())
        link->SetWorkingDirectory(workdir.c_str());
    if (!desc.empty())
        link->SetDescription(desc.c_str());
    if (!icon.empty())
        link->SetIconLocation(icon.c_str(), 0);
    IPersistFile* file = nullptr;
    bool ok = false;
    if (SUCCEEDED(link->QueryInterface(IID_IPersistFile, reinterpret_cast<void**>(&file))) && file) {
        ok = SUCCEEDED(file->Save(lnk.c_str(), TRUE));
        file->Release();
    }
    link->Release();
    return ok;
}

bool delete_file_if_exists(const std::wstring& path)
{
    if (DeleteFileW(path.c_str()))
        return true;
    const DWORD e = GetLastError();
    return e == ERROR_FILE_NOT_FOUND || e == ERROR_PATH_NOT_FOUND;
}

bool write_payload(const std::wstring& target, std::wstring& error)
{
    // The installer and app are the same binary, so install a copy of self.
    const std::wstring self = module_path();
    if (lower_ws(self) == lower_ws(target))
        return true;
    if (!CopyFileW(self.c_str(), target.c_str(), FALSE)) {
        error = L"Could not write " + target +
                L". If LightCleaner is running, close it and try again.";
        return false;
    }
    return true;
}

bool reg_set_string(HKEY root, const wchar_t* subkey, const wchar_t* name, const std::wstring& value)
{
    HKEY key = nullptr;
    if (RegCreateKeyExW(root, subkey, 0, nullptr, 0, KEY_WRITE | KEY_WOW64_64KEY, nullptr, &key, nullptr) !=
        ERROR_SUCCESS)
        return false;
    const DWORD bytes = static_cast<DWORD>((value.size() + 1) * sizeof(wchar_t));
    const LONG r = RegSetValueExW(key, name, 0, REG_SZ, reinterpret_cast<const BYTE*>(value.c_str()), bytes);
    RegCloseKey(key);
    return r == ERROR_SUCCESS;
}

bool reg_set_dword(HKEY root, const wchar_t* subkey, const wchar_t* name, DWORD value)
{
    HKEY key = nullptr;
    if (RegCreateKeyExW(root, subkey, 0, nullptr, 0, KEY_WRITE | KEY_WOW64_64KEY, nullptr, &key, nullptr) !=
        ERROR_SUCCESS)
        return false;
    const LONG r = RegSetValueExW(key, name, 0, REG_DWORD, reinterpret_cast<const BYTE*>(&value), sizeof(value));
    RegCloseKey(key);
    return r == ERROR_SUCCESS;
}

void reg_delete_tree(HKEY root, const wchar_t* subkey)
{
    RegDeleteTreeW(root, subkey);
}

void reg_delete_value(HKEY root, const wchar_t* subkey, const wchar_t* name)
{
    HKEY key = nullptr;
    if (RegOpenKeyExW(root, subkey, 0, KEY_SET_VALUE | KEY_WOW64_64KEY, &key) == ERROR_SUCCESS) {
        RegDeleteValueW(key, name);
        RegCloseKey(key);
    }
}

bool dir_exists(const std::wstring& p)
{
    const DWORD a = GetFileAttributesW(p.c_str());
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY) != 0;
}

// Recursive delete without following reparse points; best effort with retries.
bool remove_dir_recursive(const std::wstring& dir, int depth = 0)
{
    if (depth > 32)
        return false;
    WIN32_FIND_DATAW fd{};
    HANDLE h = FindFirstFileW(join_ws(dir, L"*").c_str(), &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0)
                continue;
            const std::wstring child = join_ws(dir, fd.cFileName);
            if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
                if ((fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0)
                    RemoveDirectoryW(child.c_str());
                else
                    remove_dir_recursive(child, depth + 1);
            } else {
                if ((fd.dwFileAttributes & FILE_ATTRIBUTE_READONLY) != 0)
                    SetFileAttributesW(child.c_str(), fd.dwFileAttributes & ~FILE_ATTRIBUTE_READONLY);
                DeleteFileW(child.c_str());
            }
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    for (int attempt = 0; attempt < 6; ++attempt) {
        if (RemoveDirectoryW(dir.c_str()))
            return true;
        if (GetLastError() == ERROR_FILE_NOT_FOUND || GetLastError() == ERROR_PATH_NOT_FOUND)
            return true;
        Sleep(120);
    }
    return !dir_exists(dir);
}

void close_running_app()
{
    HWND w = FindWindowW(L"LightCleaner.MainWindow", nullptr);
    if (!w)
        return;
    PostMessageW(w, kMsgQuitApp, 0, 0);
    for (int i = 0; i < 20 && IsWindow(w); ++i)
        Sleep(100);
}

bool ensure_launch_task(const std::wstring& exe, const std::wstring& workdir)
{
    ITaskService* service = nullptr;
    HRESULT hr = CoCreateInstance(CLSID_TaskScheduler, nullptr, CLSCTX_INPROC_SERVER, IID_ITaskService,
                                  reinterpret_cast<void**>(&service));
    if (FAILED(hr) || !service)
        return false;
    VARIANT empty;
    VariantInit(&empty);
    hr = service->Connect(empty, empty, empty, empty);
    if (FAILED(hr)) {
        service->Release();
        return false;
    }
    ITaskFolder* folder = nullptr;
    BSTR root_path = SysAllocString(L"\\");
    hr = root_path ? service->GetFolder(root_path, &folder) : E_OUTOFMEMORY;
    if (root_path)
        SysFreeString(root_path);
    if (FAILED(hr) || !folder) {
        service->Release();
        return false;
    }
    ITaskDefinition* def = nullptr;
    hr = service->NewTask(0, &def);
    service->Release();
    if (FAILED(hr) || !def) {
        folder->Release();
        return false;
    }
    auto finish = [&](bool result) {
        if (def)
            def->Release();
        if (folder)
            folder->Release();
        return result;
    };

    IPrincipal* principal = nullptr;
    if (SUCCEEDED(def->get_Principal(&principal)) && principal) {
        principal->put_LogonType(TASK_LOGON_INTERACTIVE_TOKEN);
        principal->put_RunLevel(TASK_RUNLEVEL_HIGHEST);
        principal->Release();
    }
    ITaskSettings* settings = nullptr;
    if (SUCCEEDED(def->get_Settings(&settings)) && settings) {
        settings->put_Enabled(VARIANT_TRUE);
        settings->put_AllowDemandStart(VARIANT_TRUE);
        settings->put_DisallowStartIfOnBatteries(VARIANT_FALSE);
        settings->put_StopIfGoingOnBatteries(VARIANT_FALSE);
        settings->put_StartWhenAvailable(VARIANT_TRUE);
        settings->put_MultipleInstances(TASK_INSTANCES_IGNORE_NEW);
        BSTR no_limit = SysAllocString(L"PT0S");
        if (no_limit) {
            settings->put_ExecutionTimeLimit(no_limit);
            SysFreeString(no_limit);
        }
        settings->Release();
    }
    IActionCollection* actions = nullptr;
    if (FAILED(def->get_Actions(&actions)) || !actions)
        return finish(false);
    IAction* action = nullptr;
    hr = actions->Create(TASK_ACTION_EXEC, &action);
    actions->Release();
    if (FAILED(hr) || !action)
        return finish(false);
    IExecAction* exec = nullptr;
    hr = action->QueryInterface(IID_IExecAction, reinterpret_cast<void**>(&exec));
    action->Release();
    if (FAILED(hr) || !exec)
        return finish(false);
    BSTR path = SysAllocString(exe.c_str());
    if (path) {
        exec->put_Path(path);
        SysFreeString(path);
    }
    BSTR args = SysAllocString(L"--elevated-launch");
    if (args) {
        exec->put_Arguments(args);
        SysFreeString(args);
    }
    if (!workdir.empty()) {
        BSTR wd = SysAllocString(workdir.c_str());
        if (wd) {
            exec->put_WorkingDirectory(wd);
            SysFreeString(wd);
        }
    }
    exec->Release();

    BSTR task_name = SysAllocString(L"LightCleaner Launch");
    if (!task_name)
        return finish(false);
    folder->DeleteTask(task_name, 0);
    VARIANT user;
    VARIANT password;
    VARIANT sddl;
    VariantInit(&user);
    VariantInit(&password);
    VariantInit(&sddl);
    IRegisteredTask* registered = nullptr;
    hr = folder->RegisterTaskDefinition(task_name, def, TASK_CREATE_OR_UPDATE, user, password,
                                        TASK_LOGON_INTERACTIVE_TOKEN, sddl, &registered);
    if (FAILED(hr)) {
        wchar_t user_buf[256] = L"";
        DWORD user_len = 256;
        if (GetUserNameW(user_buf, &user_len)) {
            VARIANT named_user;
            VariantInit(&named_user);
            named_user.vt = VT_BSTR;
            named_user.bstrVal = SysAllocString(user_buf);
            if (named_user.bstrVal) {
                VariantInit(&password);
                VariantInit(&sddl);
                hr = folder->RegisterTaskDefinition(task_name, def, TASK_CREATE_OR_UPDATE, named_user,
                                                    password, TASK_LOGON_INTERACTIVE_TOKEN, sddl,
                                                    &registered);
                VariantClear(&named_user);
            }
        }
    }
    if (registered)
        registered->Release();
    SysFreeString(task_name);
    return finish(SUCCEEDED(hr));
}

bool autostart_task_exists()
{
    ITaskService* service = nullptr;
    HRESULT hr = CoCreateInstance(CLSID_TaskScheduler, nullptr, CLSCTX_INPROC_SERVER, IID_ITaskService,
                                  reinterpret_cast<void**>(&service));
    if (FAILED(hr) || !service)
        return false;
    VARIANT empty;
    VariantInit(&empty);
    hr = service->Connect(empty, empty, empty, empty);
    ITaskFolder* folder = nullptr;
    if (SUCCEEDED(hr)) {
        BSTR root = SysAllocString(L"\\");
        if (root) {
            hr = service->GetFolder(root, &folder);
            SysFreeString(root);
        }
    }
    service->Release();
    if (FAILED(hr) || !folder)
        return false;
    BSTR name = SysAllocString(L"LightCleaner Autostart");
    IRegisteredTask* task = nullptr;
    hr = name ? folder->GetTask(name, &task) : E_OUTOFMEMORY;
    if (name)
        SysFreeString(name);
    if (task)
        task->Release();
    folder->Release();
    return SUCCEEDED(hr) && task != nullptr;
}

bool ensure_autostart_task(bool enable, const std::wstring& exe, const std::wstring& workdir)
{
    ITaskService* service = nullptr;
    HRESULT hr = CoCreateInstance(CLSID_TaskScheduler, nullptr, CLSCTX_INPROC_SERVER, IID_ITaskService,
                                  reinterpret_cast<void**>(&service));
    if (FAILED(hr) || !service)
        return false;
    VARIANT empty;
    VariantInit(&empty);
    hr = service->Connect(empty, empty, empty, empty);
    if (FAILED(hr)) {
        service->Release();
        return false;
    }
    ITaskFolder* folder = nullptr;
    BSTR root_path = SysAllocString(L"\\");
    hr = root_path ? service->GetFolder(root_path, &folder) : E_OUTOFMEMORY;
    if (root_path)
        SysFreeString(root_path);
    if (FAILED(hr) || !folder) {
        service->Release();
        return false;
    }
    BSTR task_name = SysAllocString(L"LightCleaner Autostart");
    if (!task_name) {
        service->Release();
        folder->Release();
        return false;
    }
    if (!enable) {
        hr = folder->DeleteTask(task_name, 0);
        const bool ok = SUCCEEDED(hr) || HRESULT_FACILITY(hr) == FACILITY_WIN32;
        SysFreeString(task_name);
        folder->Release();
        service->Release();
        return ok;
    }
    ITaskDefinition* def = nullptr;
    hr = service->NewTask(0, &def);
    service->Release();
    if (FAILED(hr) || !def) {
        SysFreeString(task_name);
        folder->Release();
        return false;
    }
    auto finish = [&](bool result) {
        if (def)
            def->Release();
        SysFreeString(task_name);
        folder->Release();
        return result;
    };

    IRegistrationInfo* reg_info = nullptr;
    if (SUCCEEDED(def->get_RegistrationInfo(&reg_info)) && reg_info) {
        BSTR author = SysAllocString(L"LightCleaner");
        if (author) {
            reg_info->put_Author(author);
            SysFreeString(author);
        }
        BSTR desc = SysAllocString(L"Start LightCleaner minimized in the tray at sign-in.");
        if (desc) {
            reg_info->put_Description(desc);
            SysFreeString(desc);
        }
        reg_info->Release();
    }
    IPrincipal* principal = nullptr;
    if (SUCCEEDED(def->get_Principal(&principal)) && principal) {
        principal->put_LogonType(TASK_LOGON_INTERACTIVE_TOKEN);
        principal->put_RunLevel(TASK_RUNLEVEL_HIGHEST);
        principal->Release();
    }
    ITaskSettings* settings = nullptr;
    if (SUCCEEDED(def->get_Settings(&settings)) && settings) {
        settings->put_Enabled(VARIANT_TRUE);
        settings->put_AllowDemandStart(VARIANT_TRUE);
        settings->put_DisallowStartIfOnBatteries(VARIANT_FALSE);
        settings->put_StopIfGoingOnBatteries(VARIANT_FALSE);
        settings->put_StartWhenAvailable(VARIANT_TRUE);
        settings->put_MultipleInstances(TASK_INSTANCES_IGNORE_NEW);
        BSTR no_limit = SysAllocString(L"PT0S");
        if (no_limit) {
            settings->put_ExecutionTimeLimit(no_limit);
            SysFreeString(no_limit);
        }
        settings->Release();
    }
    ITriggerCollection* triggers = nullptr;
    if (FAILED(def->get_Triggers(&triggers)) || !triggers)
        return finish(false);
    ITrigger* trigger = nullptr;
    hr = triggers->Create(TASK_TRIGGER_LOGON, &trigger);
    triggers->Release();
    if (FAILED(hr) || !trigger)
        return finish(false);
    ILogonTrigger* logon = nullptr;
    hr = trigger->QueryInterface(IID_ILogonTrigger, reinterpret_cast<void**>(&logon));
    trigger->Release();
    if (FAILED(hr) || !logon)
        return finish(false);
    wchar_t user_buf[256] = L"";
    DWORD user_len = 256;
    if (GetUserNameW(user_buf, &user_len)) {
        BSTR user = SysAllocString(user_buf);
        if (user) {
            logon->put_UserId(user);
            SysFreeString(user);
        }
    }
    BSTR delay = SysAllocString(L"PT5S");
    if (delay) {
        logon->put_Delay(delay);
        SysFreeString(delay);
    }
    logon->Release();
    IActionCollection* actions = nullptr;
    if (FAILED(def->get_Actions(&actions)) || !actions)
        return finish(false);
    IAction* action = nullptr;
    hr = actions->Create(TASK_ACTION_EXEC, &action);
    actions->Release();
    if (FAILED(hr) || !action)
        return finish(false);
    IExecAction* exec = nullptr;
    hr = action->QueryInterface(IID_IExecAction, reinterpret_cast<void**>(&exec));
    action->Release();
    if (FAILED(hr) || !exec)
        return finish(false);
    BSTR path = SysAllocString(exe.c_str());
    if (path) {
        exec->put_Path(path);
        SysFreeString(path);
    }
    BSTR args = SysAllocString(L"--minimized");
    if (args) {
        exec->put_Arguments(args);
        SysFreeString(args);
    }
    if (!workdir.empty()) {
        BSTR wd = SysAllocString(workdir.c_str());
        if (wd) {
            exec->put_WorkingDirectory(wd);
            SysFreeString(wd);
        }
    }
    exec->Release();

    folder->DeleteTask(task_name, 0);
    VARIANT user;
    VARIANT password;
    VARIANT sddl;
    VariantInit(&user);
    VariantInit(&password);
    VariantInit(&sddl);
    IRegisteredTask* registered = nullptr;
    hr = folder->RegisterTaskDefinition(task_name, def, TASK_CREATE_OR_UPDATE, user, password,
                                        TASK_LOGON_INTERACTIVE_TOKEN, sddl, &registered);
    if (FAILED(hr)) {
        wchar_t user_buf[256] = L"";
        DWORD user_len = 256;
        if (GetUserNameW(user_buf, &user_len)) {
            VARIANT named_user;
            VariantInit(&named_user);
            named_user.vt = VT_BSTR;
            named_user.bstrVal = SysAllocString(user_buf);
            if (named_user.bstrVal) {
                VariantInit(&password);
                VariantInit(&sddl);
                hr = folder->RegisterTaskDefinition(task_name, def, TASK_CREATE_OR_UPDATE, named_user,
                                                    password, TASK_LOGON_INTERACTIVE_TOKEN, sddl,
                                                    &registered);
                VariantClear(&named_user);
            }
        }
    }
    if (registered)
        registered->Release();
    return finish(SUCCEEDED(hr));
}

bool install_product(const std::wstring& dir, bool create_desktop, bool create_startmenu,
                     bool start_with_windows, bool elevated_allowed_system, std::wstring& status,
                     bool& error)
{
    error = false;
    auto fail = [&](const std::wstring& msg) {
        status = msg;
        error = true;
        return false;
    };
    const int mk = SHCreateDirectoryExW(nullptr, dir.c_str(), nullptr);
    if (mk != ERROR_SUCCESS && mk != ERROR_ALREADY_EXISTS && mk != ERROR_FILE_EXISTS)
        return fail(L"Could not create " + dir);
    const std::wstring exe = join_ws(dir, L"LightCleaner.exe");
    const std::wstring uninst = join_ws(dir, L"Uninstall.exe");
    close_running_app();
    std::wstring werr;
    if (!write_payload(exe, werr))
        return fail(werr);
    const std::wstring self = module_path();
    if (lower_ws(self) != lower_ws(uninst)) {
        if (!CopyFileW(self.c_str(), uninst.c_str(), FALSE))
            return fail(L"Could not install the uninstaller to " + uninst);
    }
    if (create_desktop) {
        const std::wstring lnk = desktop_lnk();
        if (!lnk.empty() && create_link(lnk, exe, dir, L"LightCleaner - safe, fast Windows cleaner", exe)) {
            const std::wstring legacy = desktop_lnk_legacy();
            if (!legacy.empty() && lower_ws(legacy) != lower_ws(lnk))
                delete_file_if_exists(legacy);
        }
    }
    if (create_startmenu) {
        const std::wstring lnk = startmenu_lnk();
        if (!lnk.empty() && create_link(lnk, exe, dir, L"LightCleaner - safe, fast Windows cleaner", exe)) {
            const std::wstring legacy = startmenu_lnk_legacy();
            if (!legacy.empty() && lower_ws(legacy) != lower_ws(lnk))
                delete_file_if_exists(legacy);
        }
    }
    if (elevated_allowed_system) {
        ensure_launch_task(exe, dir);
        ensure_autostart_task(start_with_windows, exe, dir);
        wchar_t date[16] = L"";
        SYSTEMTIME st{};
        GetLocalTime(&st);
        swprintf(date, 16, L"%04d%02d%02d", st.wYear, st.wMonth, st.wDay);
        unsigned long long size_bytes = 0;
        WIN32_FILE_ATTRIBUTE_DATA fad{};
        if (GetFileAttributesExW(exe.c_str(), GetFileExInfoStandard, &fad))
            size_bytes += (static_cast<unsigned long long>(fad.nFileSizeHigh) << 32) | fad.nFileSizeLow;
        if (GetFileAttributesExW(uninst.c_str(), GetFileExInfoStandard, &fad))
            size_bytes += (static_cast<unsigned long long>(fad.nFileSizeHigh) << 32) | fad.nFileSizeLow;
        reg_set_string(HKEY_LOCAL_MACHINE, kUninstallKey, L"DisplayName", kAppName);
        reg_set_string(HKEY_LOCAL_MACHINE, kUninstallKey, L"DisplayVersion", LIGHTCLEANER_VERSION_WIDE);
        reg_set_string(HKEY_LOCAL_MACHINE, kUninstallKey, L"Publisher", kPublisher);
        reg_set_string(HKEY_LOCAL_MACHINE, kUninstallKey, L"DisplayIcon", exe + L",0");
        reg_set_string(HKEY_LOCAL_MACHINE, kUninstallKey, L"InstallLocation", dir);
        reg_set_string(HKEY_LOCAL_MACHINE, kUninstallKey, L"UninstallString", L"\"" + uninst + L"\" --uninstall");
        reg_set_string(HKEY_LOCAL_MACHINE, kUninstallKey, L"QuietUninstallString",
                       L"\"" + uninst + L"\" --uninstall --unattended");
        reg_set_string(HKEY_LOCAL_MACHINE, kUninstallKey, L"InstallDate", date);
        reg_set_string(HKEY_LOCAL_MACHINE, kUninstallKey, L"URLInfoAbout", kRepoUrl);
        reg_set_dword(HKEY_LOCAL_MACHINE, kUninstallKey, L"EstimatedSize",
                      static_cast<DWORD>((size_bytes + 1023) / 1024));
        reg_set_dword(HKEY_LOCAL_MACHINE, kUninstallKey, L"NoModify", 1);
        reg_set_dword(HKEY_LOCAL_MACHINE, kUninstallKey, L"NoRepair", 1);
    }
    status = L"LightCleaner " LIGHTCLEANER_VERSION_WIDE L" installed to " + dir;
    return true;
}

bool is_own_task_name(const wchar_t* name)
{
    if (!name)
        return false;
    const wchar_t kAutostart[] = L"LightCleaner Autostart";
    const wchar_t kLaunch[] = L"LightCleaner Launch";
    const wchar_t kCleanPrefix[] = L"LightCleaner Auto Clean - ";
    return wcscmp(name, kAutostart) == 0 || wcscmp(name, kLaunch) == 0 ||
           wcsncmp(name, kCleanPrefix, std::size(kCleanPrefix) - 1) == 0;
}

HKEY open_uninstall_key()
{
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, kUninstallKey, 0, KEY_READ | KEY_WOW64_64KEY, &key) != ERROR_SUCCESS)
        return nullptr;
    return key;
}

std::wstring installed_dir_from_registry()
{
    const HKEY key = open_uninstall_key();
    if (!key)
        return std::wstring();
    wchar_t buf[MAX_PATH * 4] = L"";
    DWORD type = 0;
    DWORD bytes = sizeof(buf) - sizeof(wchar_t);
    std::wstring value;
    if (RegQueryValueExW(key, L"InstallLocation", nullptr, &type, reinterpret_cast<BYTE*>(buf), &bytes) ==
            ERROR_SUCCESS &&
        type == REG_SZ) {
        buf[(sizeof(buf) / sizeof(wchar_t)) - 1] = L'\0';
        value = buf;
    }
    RegCloseKey(key);
    return value;
}

// Removes LightCleaner's autostart and scheduled-clean tasks. Missing tasks
// and unavailable Task Scheduler are not failures; a real delete denial is.
bool delete_own_scheduled_tasks()
{
    ITaskService* service = nullptr;
    HRESULT hr = CoCreateInstance(CLSID_TaskScheduler, nullptr, CLSCTX_INPROC_SERVER, IID_ITaskService,
                                  reinterpret_cast<void**>(&service));
    if (FAILED(hr) || !service)
        return true;
    VARIANT empty;
    VariantInit(&empty);
    hr = service->Connect(empty, empty, empty, empty);
    if (FAILED(hr)) {
        service->Release();
        return true;
    }
    ITaskFolder* folder = nullptr;
    BSTR root_path = SysAllocString(L"\\");
    hr = root_path ? service->GetFolder(root_path, &folder) : E_OUTOFMEMORY;
    if (root_path)
        SysFreeString(root_path);
    service->Release();
    if (FAILED(hr) || !folder)
        return true;

    bool ok = true;
    IRegisteredTaskCollection* tasks = nullptr;
    hr = folder->GetTasks(0, &tasks);
    if (SUCCEEDED(hr) && tasks) {
        LONG count = 0;
        tasks->get_Count(&count);
        for (LONG i = 1; i <= count; ++i) {
            VARIANT idx;
            VariantInit(&idx);
            idx.vt = VT_I4;
            idx.lVal = i;
            IRegisteredTask* task = nullptr;
            if (FAILED(tasks->get_Item(idx, &task)) || !task)
                continue;
            BSTR name = nullptr;
            if (SUCCEEDED(task->get_Name(&name)) && is_own_task_name(name)) {
                BSTR target = SysAllocString(name);
                if (!target || FAILED(folder->DeleteTask(target, 0)))
                    ok = false;
                if (target)
                    SysFreeString(target);
            }
            if (name)
                SysFreeString(name);
            task->Release();
        }
        tasks->Release();
    }
    folder->Release();
    return ok;
}

bool uninstall_cleanup(const std::wstring& dir, bool remove_data, bool remove_system, std::wstring& status)
{
    close_running_app();
    // Best-effort: restore Integrations-managed per-user backups before
    // removing data/install files. DEV blocks and legacy assoc backups are
    // discarded without touching protected UserChoice keys.
    {
        int restored = 0;
        std::wstring restore_error;
        (void)shell_entries_restore_on_uninstall(restored, restore_error);
        discard_legacy_assoc_backup();
    }
    bool files_ok = true;
    auto remove_lnk = [&](const std::wstring& path) {
        if (path.empty())
            return;
        if (!delete_file_if_exists(path))
            files_ok = false;
    };
    remove_lnk(desktop_lnk());
    remove_lnk(desktop_lnk_legacy());
    remove_lnk(startmenu_lnk());
    remove_lnk(startmenu_lnk_legacy());
    reg_delete_value(HKEY_CURRENT_USER, kRunKey, L"LightCleaner");
    bool tasks_ok = true;
    if (remove_system) {
        if (!delete_own_scheduled_tasks())
            tasks_ok = false;
        reg_delete_tree(HKEY_LOCAL_MACHINE, kUninstallKey);
    }
    if (remove_data) {
        std::wstring appdata;
        wchar_t buf[MAX_PATH] = L"";
        if (GetEnvironmentVariableW(L"APPDATA", buf, MAX_PATH))
            appdata = buf;
        if (!appdata.empty())
            remove_dir_recursive(join_ws(appdata, L"LightCleaner"));
    }
    if (!dir.empty() && !remove_dir_recursive(dir))
        files_ok = false;
    if (!files_ok)
        status = L"Some files could not be removed; close LightCleaner and try again.";
    else if (!tasks_ok)
        status = L"LightCleaner was removed, but some scheduled tasks could not be deleted in Task Scheduler.";
    else
        status = L"LightCleaner was uninstalled.";
    return files_ok && tasks_ok;
}

std::vector<std::wstring> split_args(const std::wstring& cmd)
{
    std::vector<std::wstring> out;
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(cmd.c_str(), &argc);
    if (!argv)
        return out;
    for (int i = 1; i < argc; ++i)
        out.emplace_back(argv[i]);
    LocalFree(argv);
    return out;
}

// Starts the cleanup step from a temp copy of this exe (so the install
// directory, including the running Uninstall.exe, can be fully deleted).
bool spawn_temp_uninstaller(const std::wstring& dir, bool remove_data, bool no_system)
{
    wchar_t tmp[MAX_PATH] = L"";
    GetTempPathW(MAX_PATH, tmp);
    wchar_t name[64] = L"";
    swprintf(name, std::size(name), L"LightCleanerUninstall-%lu.exe",
             static_cast<unsigned long>(GetCurrentProcessId()));
    const std::wstring temp_exe = join_ws(tmp, name);
    const std::wstring self = module_path();
    if (lower_ws(self) != lower_ws(temp_exe)) {
        if (!CopyFileW(self.c_str(), temp_exe.c_str(), FALSE))
            return false;
    }
    std::wstring args = L"--uninstall-continue \"" + dir + L"\" " + (remove_data ? L"1" : L"0");
    if (no_system)
        args += L" --no-system";
    std::wstring cmd = L"\"" + temp_exe + L"\" " + args;
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    std::vector<wchar_t> mutable_cmd(cmd.begin(), cmd.end());
    mutable_cmd.push_back(L'\0');
    if (!CreateProcessW(temp_exe.c_str(), mutable_cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si,
                        &pi))
        return false;
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return true;
}

bool elevate_and_relaunch(const std::wstring& extra_args)
{
    const std::wstring self = module_path();
    std::wstring args = extra_args;
    if (!args.empty())
        args.push_back(L' ');
    args += L"--elevated";
    SHELLEXECUTEINFOW sei{};
    sei.cbSize = sizeof(sei);
    sei.fMask = SEE_MASK_NOCLOSEPROCESS;
    sei.lpVerb = L"runas";
    sei.lpFile = self.c_str();
    sei.lpParameters = args.c_str();
    sei.nShow = SW_SHOWNORMAL;
    if (!ShellExecuteExW(&sei))
        return false;
    if (sei.hProcess)
        CloseHandle(sei.hProcess);
    return true;
}

std::wstring quote_arg(const std::wstring& arg)
{
    if (!arg.empty() && arg.find_first_of(L" \t\"") == std::wstring::npos)
        return arg;
    std::wstring out = L"\"";
    for (wchar_t c : arg) {
        if (c == L'"')
            out += L"\\\"";
        else
            out.append(1, c);
    }
    out += L'"';
    return out;
}

// Unattended install/uninstall relaunches itself elevated and waits, so a
// quiet uninstall from Settings/automation still removes Program Files, the
// HKLM entry and scheduled tasks instead of failing silently.
bool elevate_self_wait(DWORD& exit_code)
{
    const std::wstring self = module_path();
    std::wstring params;
    for (const std::wstring& a : split_args(GetCommandLineW())) {
        if (!params.empty())
            params.push_back(L' ');
        params += quote_arg(a);
    }
    if (!params.empty())
        params.push_back(L' ');
    params += L"--elevated";
    SHELLEXECUTEINFOW sei{};
    sei.cbSize = sizeof(sei);
    sei.fMask = SEE_MASK_NOCLOSEPROCESS;
    sei.lpVerb = L"runas";
    sei.lpFile = self.c_str();
    sei.lpParameters = params.c_str();
    sei.nShow = SW_HIDE;
    if (!ShellExecuteExW(&sei) || !sei.hProcess)
        return false;
    WaitForSingleObject(sei.hProcess, INFINITE);
    DWORD code = 1;
    if (!GetExitCodeProcess(sei.hProcess, &code))
        code = 1;
    CloseHandle(sei.hProcess);
    exit_code = code;
    return true;
}

std::wstring parent_dir(const std::wstring& path)
{
    const size_t pos = path.find_last_of(L"\\/");
    return pos == std::wstring::npos ? std::wstring() : path.substr(0, pos);
}

void allow_child_foreground(DWORD pid)
{
    if (pid != 0)
        AllowSetForegroundWindow(pid);
}

bool spawn_direct(const std::wstring& exe, DWORD& pid)
{
    const std::wstring cmd = L"\"" + exe + L"\"";
    std::vector<wchar_t> mutable_cmd(cmd.begin(), cmd.end());
    mutable_cmd.push_back(L'\0');
    const std::wstring workdir = parent_dir(exe);
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(exe.c_str(), mutable_cmd.data(), nullptr, nullptr, FALSE, 0, nullptr,
                        workdir.empty() ? nullptr : workdir.c_str(), &si, &pi))
        return false;
    pid = pi.dwProcessId;
    allow_child_foreground(pid);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return true;
}

void launch_app_after_install(const std::wstring& exe)
{
    DWORD pid = 0;
    if (spawn_direct(exe, pid))
        return;
    wchar_t win[MAX_PATH] = L"";
    const UINT n = GetWindowsDirectoryW(win, static_cast<UINT>(std::size(win)));
    if (n == 0 || n >= std::size(win))
        return;
    const std::wstring explorer = join_ws(win, L"explorer.exe");
    const std::wstring cmd = L"\"" + explorer + L"\" \"" + exe + L"\"";
    std::vector<wchar_t> mutable_cmd(cmd.begin(), cmd.end());
    mutable_cmd.push_back(L'\0');
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    if (CreateProcessW(explorer.c_str(), mutable_cmd.data(), nullptr, nullptr, FALSE, 0, nullptr,
                       nullptr, &si, &pi)) {
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    }
}

// ------------------------------------------------------------------ UI ----

// Paints into the caller-provided DC/size; the WM_PAINT handler owns
// BeginPaint/EndPaint (tests render calls this windowless into a DIB).
void paint_setup(SetupState& st, HDC dc, int w, int h)
{
    Canvas c;
    if (!c.begin(dc, w, h, st.theme.bg, st.dpi))
        return;
    const int pad = st.s(24);
    if (st.icon) {
        DrawIconEx(c.dc(), pad, pad, st.icon, st.s(44), st.s(44), 0, nullptr, DI_NORMAL);
        c.sync_gdi();
    }
    const int tx = pad + st.s(58);
    const bool uninstall = st.mode == SetupState::Mode::Uninstall;
    c.text(st.fonts.title, uninstall ? L"Uninstall LightCleaner" : L"LightCleaner Setup",
           RECT{ tx, pad - st.s(2), w - pad, pad + st.s(24) }, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX,
           st.theme.text);
    std::wstring subtitle = uninstall ? (L"LightCleaner " LIGHTCLEANER_VERSION_WIDE)
                                      : (L"Version " LIGHTCLEANER_VERSION_WIDE L" \u00B7 Created by Daniel Khadour");
    c.text(st.fonts.small, subtitle, RECT{ tx, pad + st.s(22), w - pad, pad + st.s(42) },
           DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, st.theme.text2);

    int y = pad + st.s(68);
    const int left = pad;
    const int right = w - pad;

    auto checkbox = [&](RECT r, const std::wstring& label, bool checked) {
        const int size = st.s(18);
        RECT box{ r.left, r.top + (r.bottom - r.top - size) / 2, r.left + size,
                  r.top + (r.bottom - r.top - size) / 2 + size };
        c.boxed(box.left, box.top, box.right, box.bottom, st.s(4),
                checked ? st.theme.accent : st.theme.control,
                checked ? st.theme.accent : style_button_border(st.theme));
        if (checked)
            c.text(st.fonts.icons_small, L"\uE73E", box, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX,
                   st.theme.on_accent);
        c.text(st.fonts.body, label, RECT{ box.right + st.s(10), r.top, r.right, r.bottom },
               DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, st.theme.text);
    };
    auto button = [&](RECT r, const std::wstring& label, bool primary, bool danger, bool hover, bool enabled) {
        (void)primary;
        COLORREF fill = danger ? (hover ? blend_color(st.theme.bad, st.theme.text, 0.12) : st.theme.bad)
                               : (hover ? st.theme.hover : st.theme.control);
        COLORREF edge = danger ? fill : style_button_border(st.theme);
        COLORREF fg = danger ? (st.theme.dark ? RGB(0, 0, 0) : RGB(255, 255, 255))
                             : st.theme.text;
        if (!enabled) {
            fill = st.theme.control;
            edge = style_button_border(st.theme);
            fg = style_disabled(st.theme);
        }
        c.boxed(r.left, r.top, r.right, r.bottom, st.s(6), fill, edge);
        c.text(st.fonts.button, label, r, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, fg);
    };

    if (st.stage == SetupState::Stage::Done) {
        c.text(st.fonts.body_strong, uninstall ? L"LightCleaner was uninstalled." : L"LightCleaner is installed.",
               RECT{ left, y, right, y + st.s(26) }, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, st.theme.text);
        y += st.s(34);
        draw_wrapped(c, st.fonts.body, st.status, RECT{ left, y, right, y + st.s(80) }, st.theme.text2, st.s(20), 4);
        RECT btn{ right - st.s(116), h - pad - st.s(32), right, h - pad };
        st.rc_primary = btn;
        button(btn, uninstall ? L"Close" : L"Finish", true, false, st.hover_primary, true);
        c.end(0, 0);
        return;
    }

    if (uninstall) {
        draw_wrapped(c, st.fonts.body, L"Remove LightCleaner from this computer? The installed files, shortcuts and the "
                                     L"uninstall entry in Windows Settings will be removed.",
                     RECT{ left, y, right, y + st.s(70) }, st.theme.text2, st.s(20), 4);
        y += st.s(58);
        st.rc_opt1 = RECT{ left, y, right, y + st.s(26) };
        checkbox(st.rc_opt1, L"Also remove settings, logs, backups and saved selections", st.opt_remove_data);
        y += st.s(42);
        if (!st.status.empty()) {
            draw_wrapped(c, st.fonts.small_strong, st.status, RECT{ left, y, right, y + st.s(44) },
                         st.status_error ? st.theme.bad : st.theme.accent, st.s(17), 2);
        }
        const int bw = st.s(116), bh = st.s(32);
        st.rc_primary = RECT{ right - bw, h - pad - bh, right, h - pad };
        st.rc_secondary = RECT{ st.rc_primary.left - st.s(8) - st.s(96), h - pad - bh,
                                st.rc_primary.left - st.s(8), h - pad };
        button(st.rc_secondary, L"Cancel", false, false, st.hover_secondary, st.stage == SetupState::Stage::Idle);
        button(st.rc_primary, L"Uninstall", false, true, st.hover_primary, st.stage == SetupState::Stage::Idle);
        c.end(0, 0);
        return;
    }

    // Install / update.
    if (st.installed_before)
        c.text(st.fonts.small_strong, L"An existing installation will be updated in place.", RECT{ left, y, right, y + st.s(18) },
               DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, st.theme.accent);
    else
        c.text(st.fonts.small, L"Installs LightCleaner for all users. Windows will ask for administrator rights.",
               RECT{ left, y, right, y + st.s(18) }, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX,
               st.theme.text2);
    y += st.s(26);
    c.text(st.fonts.section, L"INSTALL LOCATION", RECT{ left, y, right, y + st.s(16) },
           DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, st.theme.text2);
    y += st.s(18);
    c.boxed(left, y, right, y + st.s(32), st.s(6), st.theme.card, st.theme.border);
    c.text(st.fonts.small, st.install_dir, RECT{ left + st.s(10), y, right - st.s(10), y + st.s(32) },
           DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_PATH_ELLIPSIS | DT_NOPREFIX, st.theme.text);
    y += st.s(44);

    st.rc_opt1 = RECT{ left, y, right, y + st.s(26) };
    checkbox(st.rc_opt1, L"Create a Desktop shortcut", st.opt_desktop);
    y += st.s(30);
    st.rc_opt2 = RECT{ left, y, right, y + st.s(26) };
    checkbox(st.rc_opt2, L"Create a Start Menu shortcut", st.opt_start_menu);
    y += st.s(30);
    st.rc_opt3 = RECT{ left, y, right, y + st.s(26) };
    checkbox(st.rc_opt3, L"Launch LightCleaner after installing", st.opt_launch);
    y += st.s(30);
    st.rc_opt4 = RECT{ left, y, right, y + st.s(26) };
    checkbox(st.rc_opt4, L"Start with Windows (minimized to tray)", st.opt_startup);
    y += st.s(34);
    if (!st.status.empty()) {
        draw_wrapped(c, st.fonts.small_strong, st.status, RECT{ left, y, right, y + st.s(44) },
                     st.status_error ? st.theme.bad : st.theme.accent, st.s(17), 2);
    }

    const int bw = st.s(116), bh = st.s(32);
    st.rc_primary = RECT{ right - bw, h - pad - bh, right, h - pad };
    st.rc_secondary = RECT{ st.rc_primary.left - st.s(8) - st.s(96), h - pad - bh,
                            st.rc_primary.left - st.s(8), h - pad };
    const bool idle = st.stage == SetupState::Stage::Idle;
    button(st.rc_secondary, L"Cancel", false, false, st.hover_secondary, idle);
    button(st.rc_primary, st.installed_before ? L"Update" : L"Install", true, false, st.hover_primary, idle);
    c.end(0, 0);
}

void do_install(SetupState& st)
{
    st.stage = SetupState::Stage::Busy;
    st.status = L"Installing...";
    st.status_error = false;
    InvalidateRect(st.hwnd, nullptr, FALSE);
    UpdateWindow(st.hwnd);
#ifdef LIGHTCLEANER_UX_HARNESS
    if (g_ux_setup_install) {
        const bool fake_ok = g_ux_setup_install(st, st.install_dir, st.opt_desktop, st.opt_start_menu,
                                                st.opt_launch, st.opt_startup, st.status, st.status_error);
        st.install_ok = fake_ok;
        st.stage = SetupState::Stage::Done;
        InvalidateRect(st.hwnd, nullptr, FALSE);
        return;
    }
#endif
    const bool system = !g_opt.no_system && g_opt.elevated;
    const bool ok = install_product(st.install_dir, st.opt_desktop, st.opt_start_menu, st.opt_startup,
                                    system, st.status, st.status_error);
    st.install_ok = ok;
    st.stage = SetupState::Stage::Done;
    InvalidateRect(st.hwnd, nullptr, FALSE);
}

void do_uninstall(SetupState& st)
{
#ifdef LIGHTCLEANER_UX_HARNESS
    if (g_ux_setup_uninstall) {
        g_ux_setup_uninstall(st);
        return;
    }
#endif
    if (!g_opt.elevated && !g_opt.no_system) {
        // Elevate: rerun self as elevated uninstaller (carry the data option).
        std::wstring args = L"--uninstall";
        if (st.opt_remove_data)
            args += L" --remove-data";
        if (!g_opt.dir_override.empty())
            args += L" --dir \"" + g_opt.dir_override + L"\"";
        args += L" --auto";
        if (!elevate_and_relaunch(args)) {
            st.status = L"Administrator rights are required to uninstall.";
            st.status_error = true;
            return;
        }
        PostMessageW(st.hwnd, WM_CLOSE, 0, 0);
        return;
    }
    st.stage = SetupState::Stage::Busy;
    close_running_app();
    if (!spawn_temp_uninstaller(st.install_dir, st.opt_remove_data, g_opt.no_system)) {
        st.stage = SetupState::Stage::Idle;
        st.status = L"Could not prepare the uninstaller.";
        st.status_error = true;
        return;
    }
    PostMessageW(st.hwnd, WM_CLOSE, 0, 0);
}

LRESULT CALLBACK setup_proc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam)
{
    SetupState* st = reinterpret_cast<SetupState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (msg == WM_NCCREATE) {
        CREATESTRUCTW* cs = reinterpret_cast<CREATESTRUCTW*>(lparam);
        st = static_cast<SetupState*>(cs->lpCreateParams);
        st->hwnd = hwnd;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(st));
        return TRUE;
    }
    if (!st)
        return DefWindowProcW(hwnd, msg, wparam, lparam);
    switch (msg) {
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(hwnd, &ps);
        RECT rc{};
        GetClientRect(hwnd, &rc);
        paint_setup(*st, dc, rc.right, rc.bottom);
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_ERASEBKGND:
        return 1;
    case WM_MOUSEMOVE: {
        POINT pt{ GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam) };
        auto in = [&](RECT r) { return pt.x >= r.left && pt.x < r.right && pt.y >= r.top && pt.y < r.bottom; };
        st->hover_primary = in(st->rc_primary);
        st->hover_secondary = in(st->rc_secondary);
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    }
    case WM_LBUTTONDOWN: {
        POINT pt{ GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam) };
        auto in = [&](RECT r) { return pt.x >= r.left && pt.x < r.right && pt.y >= r.top && pt.y < r.bottom; };
        auto in_row = [&](RECT r) {
            return pt.x >= r.left && pt.x < r.right && pt.y >= r.top - st->s(3) && pt.y < r.bottom + st->s(3);
        };
        if (st->stage == SetupState::Stage::Done) {
            if (in(st->rc_primary)) {
                if (st->mode == SetupState::Mode::Install && st->install_ok && st->opt_launch) {
#ifdef LIGHTCLEANER_UX_HARNESS
                    if (g_ux_setup_launch)
                        g_ux_setup_launch(join_ws(st->install_dir, L"LightCleaner.exe"));
                    else
#endif
                    launch_app_after_install(join_ws(st->install_dir, L"LightCleaner.exe"));
                }
                PostMessageW(hwnd, WM_CLOSE, 0, 0);
            }
            return 0;
        }
        if (st->stage != SetupState::Stage::Idle)
            return 0;
        if (st->mode == SetupState::Mode::Uninstall) {
            if (in_row(st->rc_opt1)) {
                st->opt_remove_data = !st->opt_remove_data;
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            if (in(st->rc_primary)) {
                do_uninstall(*st);
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
        } else {
            if (in_row(st->rc_opt1)) {
                st->opt_desktop = !st->opt_desktop;
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            if (in_row(st->rc_opt2)) {
                st->opt_start_menu = !st->opt_start_menu;
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            if (in_row(st->rc_opt3)) {
                st->opt_launch = !st->opt_launch;
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            if (in_row(st->rc_opt4)) {
                st->opt_startup = !st->opt_startup;
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            if (in(st->rc_primary)) {
                if (!g_opt.elevated && !g_opt.no_system) {
                    std::wstring extra;
                    if (!st->opt_desktop)
                        extra += L" --no-desktop";
                    if (!st->opt_start_menu)
                        extra += L" --no-startmenu";
                    if (!st->opt_launch)
                        extra += L" --no-launch";
                    extra += st->opt_startup ? L" --startup" : L" --no-startup";
                    if (!g_opt.dir_override.empty())
                        extra += L" --dir \"" + g_opt.dir_override + L"\"";
                    extra += L" --auto";
                    if (!elevate_and_relaunch(extra)) {
                        st->status = L"Administrator rights are required to install for all users.";
                        st->status_error = true;
                        InvalidateRect(hwnd, nullptr, FALSE);
                    } else {
                        PostMessageW(hwnd, WM_CLOSE, 0, 0);
                    }
                    return 0;
                }
                do_install(*st);
                return 0;
            }
        }
        if (in(st->rc_secondary)) {
            PostMessageW(hwnd, WM_CLOSE, 0, 0);
            return 0;
        }
        return 0;
    }
    case WM_CLOSE:
        DestroyWindow(hwnd);
        return 0;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    default:
        break;
    }
    return DefWindowProcW(hwnd, msg, wparam, lparam);
}

void enable_dpi_awareness()
{
    using SetProcessDpiAwarenessContextFn = BOOL(WINAPI*)(DPI_AWARENESS_CONTEXT);
    HMODULE user32 = GetModuleHandleW(L"user32.dll");
    if (!user32)
        return;
    auto fn = reinterpret_cast<SetProcessDpiAwarenessContextFn>(
        reinterpret_cast<void*>(GetProcAddress(user32, "SetProcessDpiAwarenessContext")));
    if (fn && fn(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2))
        return;
    using SetProcessDPIAwareFn = BOOL(WINAPI*)();
    auto aware = reinterpret_cast<SetProcessDPIAwareFn>(
        reinterpret_cast<void*>(GetProcAddress(user32, "SetProcessDPIAware")));
    if (aware)
        aware();
}

Options parse_options()
{
    Options o;
    std::wstring leaf = module_path();
    const size_t slash = leaf.find_last_of(L"\\/");
    if (slash != std::wstring::npos)
        leaf = leaf.substr(slash + 1);
    for (wchar_t& ch : leaf)
        ch = static_cast<wchar_t>(towlower(ch));
    if (leaf.find(L"uninstall") != std::wstring::npos)
        o.uninstall_mode = true;
    for (const std::wstring& a : split_args(GetCommandLineW())) {
        if (a == L"--uninstall")
            o.uninstall_mode = true;
        else if (a == L"--elevated")
            o.elevated = true;
        else if (a == L"--unattended")
            o.unattended = true;
        else if (a == L"--no-system")
            o.no_system = true;
        else if (a == L"--no-shortcuts")
            o.no_shortcuts = true;
        else if (a == L"--no-desktop")
            o.no_desktop = true;
        else if (a == L"--no-startmenu")
            o.no_startmenu = true;
        else if (a == L"--no-launch")
            o.no_launch = true;
        else if (a == L"--startup") {
            o.startup = true;
            o.startup_set = true;
        } else if (a == L"--no-startup") {
            o.startup = false;
            o.startup_set = true;
        } else if (a == L"--remove-data")
            o.uninstall_remove_data = true;
        else if (a == L"--auto")
            o.auto_go = true;
        else if (a == L"--uninstall-continue")
            o.uninstall_continue = true;
    }
    // Second pass with index access for value-taking flags.
    std::vector<std::wstring> args = split_args(GetCommandLineW());
    for (size_t i = 0; i < args.size(); ++i) {
        if (args[i] == L"--dir" && i + 1 < args.size())
            o.dir_override = args[++i];
        else if (args[i] == L"--uninstall-continue" && i + 2 < args.size()) {
            o.uninstall_continue = true;
            o.uninstall_dir = args[++i];
            o.uninstall_remove_data = args[++i] == L"1";
        }
    }
    return o;
}

} // namespace

int WINAPI setup_entry(HINSTANCE instance, HINSTANCE, PWSTR, int)
{
    enable_dpi_awareness();
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    g_opt = parse_options();
    const bool elevated_hint = g_opt.elevated;
    g_opt.elevated = is_elevated();

    if (g_opt.uninstall_continue) {
        std::wstring status;
        const bool ok = uninstall_cleanup(g_opt.uninstall_dir, g_opt.uninstall_remove_data, !g_opt.no_system, status);
        // Self-delete the temp copy after this process exits.
        MoveFileExW(module_path().c_str(), nullptr, MOVEFILE_DELAY_UNTIL_REBOOT);
        return ok ? 0 : 1;
    }

    if (g_opt.unattended) {
        if (!g_opt.elevated && !g_opt.no_system) {
            if (elevated_hint)
                return 1;
            DWORD child_code = 1;
            return elevate_self_wait(child_code) ? static_cast<int>(child_code) : 1;
        }
        if (g_opt.uninstall_mode) {
            const std::wstring reg_dir = installed_dir_from_registry();
            const std::wstring dir = !g_opt.dir_override.empty() ? g_opt.dir_override
                                      : !g_opt.uninstall_dir.empty() ? g_opt.uninstall_dir
                                      : !reg_dir.empty() ? reg_dir
                                                         : default_install_dir();
            close_running_app();
            return spawn_temp_uninstaller(dir, g_opt.uninstall_remove_data, g_opt.no_system) ? 0 : 1;
        }
        const std::wstring dir = g_opt.dir_override.empty() ? default_install_dir() : g_opt.dir_override;
        std::wstring status;
        bool error = false;
        const bool start_with_windows =
            g_opt.startup_set ? g_opt.startup : autostart_task_exists();
        const bool ok = install_product(dir, !g_opt.no_shortcuts, !g_opt.no_shortcuts,
                                        start_with_windows, !g_opt.no_system && g_opt.elevated,
                                        status, error);
        if (ok && !g_opt.no_launch)
            launch_app_after_install(join_ws(dir, L"LightCleaner.exe"));
        return ok ? 0 : 1;
    }

    if (!text_init())
        return 1;

    auto* st = new SetupState();
    st->mode = g_opt.uninstall_mode ? SetupState::Mode::Uninstall : SetupState::Mode::Install;
    st->theme = load_theme(0);
    HDC screen = GetDC(nullptr);
    st->dpi = GetDeviceCaps(screen, LOGPIXELSX);
    ReleaseDC(nullptr, screen);
    if (st->dpi < 96)
        st->dpi = 96;
    st->fonts = make_ui_fonts(st->dpi, 100);
    st->icon = create_themed_app_icon(st->theme, st->s(44));
    st->install_dir = g_opt.dir_override.empty() ? default_install_dir() : g_opt.dir_override;
    if (st->mode == SetupState::Mode::Uninstall && g_opt.dir_override.empty()) {
        const std::wstring reg_dir = installed_dir_from_registry();
        if (!reg_dir.empty())
            st->install_dir = reg_dir;
    }
    if (st->mode == SetupState::Mode::Install) {
        st->installed_before = file_exists(join_ws(st->install_dir, L"LightCleaner.exe"));
        st->opt_desktop = !g_opt.no_desktop && !g_opt.no_shortcuts;
        st->opt_start_menu = !g_opt.no_startmenu && !g_opt.no_shortcuts;
        st->opt_launch = !g_opt.no_launch;
        st->opt_startup = g_opt.startup_set ? g_opt.startup
                                            : (st->installed_before && autostart_task_exists());
    }
    st->opt_remove_data = g_opt.uninstall_remove_data;

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = setup_proc;
    wc.hInstance = instance;
    wc.hIcon = LoadIconW(instance, MAKEINTRESOURCEW(101));
    wc.hIconSm = wc.hIcon;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = L"LightCleaner.Setup";
    RegisterClassExW(&wc);

    const int cw = st->s(560), ch = st->s(432);
    RECT work{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
    const DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_VISIBLE;
    RECT wr{ 0, 0, cw, ch };
    AdjustWindowRectEx(&wr, style, FALSE, 0);
    const int ww = wr.right - wr.left, wh = wr.bottom - wr.top;
    const int x = work.left + ((work.right - work.left) - ww) / 2;
    const int y = work.top + ((work.bottom - work.top) - wh) / 2;
    HWND hwnd = CreateWindowExW(0, wc.lpszClassName, st->mode == SetupState::Mode::Uninstall ? L"Uninstall LightCleaner" : L"LightCleaner Setup",
                                style, x, y, ww, wh, nullptr, nullptr, instance, st);
    if (!hwnd) {
        delete st;
        text_shutdown();
        return 1;
    }
    apply_window_theme(hwnd, st->theme);
    if (g_opt.auto_go) {
        UpdateWindow(hwnd);
        if (st->mode == SetupState::Mode::Uninstall)
            do_uninstall(*st);
        else
            do_install(*st);
    }
    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    if (st->icon)
        DestroyIcon(st->icon);
    delete st;
    text_shutdown();
    return 0;
}
