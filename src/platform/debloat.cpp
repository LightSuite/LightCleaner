#include "debloat.h"

#include "reg_backup.h"
#include "registry.h"
#include "storage.h"
#include "system_tasks.h"
#include "tune.h"
#include "util.h"

#include <algorithm>
#include <cwctype>
#include <map>

namespace {

std::wstring join_path(const std::wstring& a, const std::wstring& b)
{
    if (a.empty())
        return b;
    if (a.back() == L'\\' || a.back() == L'/')
        return a + b;
    return a + L"\\" + b;
}

std::wstring lower_copy(const std::wstring& s)
{
    std::wstring out = s;
    for (wchar_t& ch : out)
        ch = static_cast<wchar_t>(towlower(ch));
    return out;
}

std::wstring state_path()
{
    return join_path(storage_root(), L"debloat_state.ini");
}

std::wstring base64_encode(const std::vector<unsigned char>& data)
{
    static const char* chars = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve(((data.size() + 2) / 3) * 4);
    for (size_t i = 0; i < data.size(); i += 3) {
        const unsigned int b0 = data[i];
        const unsigned int b1 = i + 1 < data.size() ? data[i + 1] : 0;
        const unsigned int b2 = i + 2 < data.size() ? data[i + 2] : 0;
        const unsigned int v = (b0 << 16) | (b1 << 8) | b2;
        out.push_back(chars[(v >> 18) & 63]);
        out.push_back(chars[(v >> 12) & 63]);
        out.push_back(i + 1 < data.size() ? chars[(v >> 6) & 63] : '=');
        out.push_back(i + 2 < data.size() ? chars[v & 63] : '=');
    }
    return std::wstring(out.begin(), out.end());
}

std::wstring encode_ps_command(const std::wstring& script)
{
    std::vector<unsigned char> bytes(script.size() * 2);
    for (size_t i = 0; i < script.size(); ++i) {
        const wchar_t ch = script[i];
        bytes[i * 2] = static_cast<unsigned char>(ch & 0xFF);
        bytes[i * 2 + 1] = static_cast<unsigned char>((ch >> 8) & 0xFF);
    }
    return base64_encode(bytes);
}

std::wstring quote_arg(const std::wstring& arg)
{
    if (!arg.empty() && arg.find_first_of(L" \t\n\v\"") == std::wstring::npos)
        return arg;
    std::wstring out = L"\"";
    for (size_t i = 0; i < arg.size(); ++i) {
        size_t slashes = 0;
        while (i < arg.size() && arg[i] == L'\\') {
            ++slashes;
            ++i;
        }
        if (i == arg.size()) {
            out.append(slashes * 2, L'\\');
            break;
        }
        if (arg[i] == L'"') {
            out.append(slashes * 2 + 1, L'\\');
            out += L'"';
        } else {
            out.append(slashes, L'\\');
            out += arg[i];
        }
    }
    out += L'"';
    return out;
}

std::wstring powershell_exe()
{
    const std::wstring candidate =
        windows_dir() + L"\\System32\\WindowsPowerShell\\v1.0\\powershell.exe";
    if (file_exists(candidate))
        return candidate;
    return L"powershell.exe";
}

std::wstring bytes_to_wide(const std::string& bytes)
{
    if (bytes.empty())
        return {};
    std::wstring out;
    int need = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, bytes.data(),
                                   static_cast<int>(bytes.size()), nullptr, 0);
    UINT cp = CP_UTF8;
    DWORD flags = MB_ERR_INVALID_CHARS;
    if (need <= 0) {
        cp = CP_ACP;
        flags = 0;
        need = MultiByteToWideChar(cp, flags, bytes.data(), static_cast<int>(bytes.size()), nullptr, 0);
    }
    if (need <= 0)
        return {};
    out.assign(static_cast<size_t>(need), L'\0');
    MultiByteToWideChar(cp, flags, bytes.data(), static_cast<int>(bytes.size()), out.data(), need);
    return out;
}

bool run_capture(const std::wstring& command_line, DWORD timeout_ms, std::string& output,
                 DWORD& exit_code, std::wstring& error)
{
    output.clear();
    exit_code = 1;
    SECURITY_ATTRIBUTES sa{ sizeof(sa), nullptr, TRUE };
    HANDLE read_pipe = nullptr, write_pipe = nullptr;
    if (!CreatePipe(&read_pipe, &write_pipe, &sa, 0)) {
        error = L"Could not create output pipe: " + format_win_error(GetLastError());
        return false;
    }
    SetHandleInformation(read_pipe, HANDLE_FLAG_INHERIT, 0);
    HANDLE nul = CreateFileW(L"NUL", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                             &sa, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    si.hStdInput = nul;
    si.hStdOutput = write_pipe;
    si.hStdError = write_pipe;
    std::vector<wchar_t> cmd(command_line.begin(), command_line.end());
    cmd.push_back(L'\0');
    PROCESS_INFORMATION pi{};
    const BOOL ok = CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW,
                                   nullptr, nullptr, &si, &pi);
    CloseHandle(write_pipe);
    if (nul && nul != INVALID_HANDLE_VALUE)
        CloseHandle(nul);
    if (!ok) {
        error = L"Could not start helper process: " + format_win_error(GetLastError());
        CloseHandle(read_pipe);
        return false;
    }
    const ULONGLONG deadline = GetTickCount64() + timeout_ms;
    bool timed_out = false;
    for (;;) {
        DWORD avail = 0;
        if (PeekNamedPipe(read_pipe, nullptr, 0, nullptr, &avail, nullptr) && avail > 0) {
            char buf[4096];
            const DWORD want = std::min<DWORD>(avail, sizeof(buf));
            DWORD got = 0;
            if (ReadFile(read_pipe, buf, want, &got, nullptr) && got > 0)
                output.append(buf, got);
            continue;
        }
        const DWORD wait = WaitForSingleObject(pi.hProcess, 10);
        if (wait == WAIT_OBJECT_0)
            break;
        if (GetTickCount64() >= deadline) {
            TerminateProcess(pi.hProcess, 1);
            WaitForSingleObject(pi.hProcess, 2000);
            timed_out = true;
            break;
        }
    }
    for (;;) {
        DWORD avail = 0;
        if (!PeekNamedPipe(read_pipe, nullptr, 0, nullptr, &avail, nullptr) || avail == 0)
            break;
        char buf[4096];
        DWORD got = 0;
        if (!ReadFile(read_pipe, buf, std::min<DWORD>(avail, sizeof(buf)), &got, nullptr) || got == 0)
            break;
        output.append(buf, got);
    }
    GetExitCodeProcess(pi.hProcess, &exit_code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    CloseHandle(read_pipe);
    if (timed_out) {
        error = L"Helper process timed out.";
        return false;
    }
    return true;
}

bool run_powershell(const std::wstring& script, DWORD timeout_ms, std::string& output,
                    std::wstring& error)
{
    const std::wstring cmd = quote_arg(powershell_exe()) + L" -NoProfile -NonInteractive -ExecutionPolicy Bypass -EncodedCommand " +
                             encode_ps_command(script);
    DWORD code = 1;
    if (!run_capture(cmd, timeout_ms, output, code, error))
        return false;
    if (code != 0) {
        error = L"PowerShell helper failed (exit " + std::to_wstring(code) + L").";
        return false;
    }
    return true;
}

bool run_hidden_wait(const std::wstring& command_line, DWORD timeout_ms, DWORD& exit_code,
                     std::wstring& error)
{
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    std::vector<wchar_t> cmd(command_line.begin(), command_line.end());
    cmd.push_back(L'\0');
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr,
                        nullptr, &si, &pi)) {
        error = L"Could not start: " + format_win_error(GetLastError());
        return false;
    }
    const DWORD wait = WaitForSingleObject(pi.hProcess, timeout_ms);
    if (wait == WAIT_TIMEOUT) {
        TerminateProcess(pi.hProcess, 1);
        WaitForSingleObject(pi.hProcess, 2000);
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        error = L"Process timed out.";
        return false;
    }
    GetExitCodeProcess(pi.hProcess, &exit_code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return true;
}

struct AppxInfo {
    std::wstring full_name;
    std::wstring family;
    std::wstring version;
};

std::map<std::wstring, AppxInfo> appx_query_all()
{
    std::map<std::wstring, AppxInfo> out;
    const std::wstring script =
        L"$ErrorActionPreference='SilentlyContinue';"
        L"Get-AppxPackage | ForEach-Object { $_.Name + \"`t\" + $_.PackageFullName + \"`t\" + "
        L"$_.PackageFamilyName + \"`t\" + $_.Version }";
    std::string raw;
    std::wstring error;
    if (!run_powershell(script, 30000, raw, error))
        return out;
    const std::wstring text = bytes_to_wide(raw);
    size_t pos = 0;
    while (pos <= text.size()) {
        const size_t nl = text.find(L'\n', pos);
        std::wstring line = (nl == std::wstring::npos) ? text.substr(pos) : text.substr(pos, nl - pos);
        if (nl == std::wstring::npos)
            pos = text.size() + 1;
        else
            pos = nl + 1;
        while (!line.empty() && (line.back() == L'\r' || line.back() == L' '))
            line.pop_back();
        if (line.empty())
            continue;
        std::vector<std::wstring> f;
        size_t start = 0;
        for (int i = 0; i < 3; ++i) {
            const size_t tab = line.find(L'\t', start);
            if (tab == std::wstring::npos)
                break;
            f.push_back(line.substr(start, tab - start));
            start = tab + 1;
        }
        if (f.size() != 3)
            continue;
        AppxInfo info;
        info.full_name = f[1];
        info.family = f[2];
        info.version = line.substr(start);
        out[lower_copy(f[0])] = info;
    }
    return out;
}

std::map<std::wstring, AppxInfo> g_appx_cache;
bool g_appx_cache_valid = false;
ULONGLONG g_appx_cache_tick = 0;

const std::map<std::wstring, AppxInfo>& appx_cached()
{
    const ULONGLONG now = GetTickCount64();
    if (!g_appx_cache_valid || now - g_appx_cache_tick > 120000) {
        g_appx_cache = appx_query_all();
        g_appx_cache_valid = true;
        g_appx_cache_tick = now;
    }
    return g_appx_cache;
}

void appx_invalidate()
{
    g_appx_cache_valid = false;
}

bool appx_remove(const std::wstring& full_name, std::wstring& error)
{
    std::wstring escaped;
    for (wchar_t ch : full_name) {
        if (ch == L'\'')
            escaped += L"''";
        else
            escaped += ch;
    }
    const std::wstring script =
        L"$ErrorActionPreference='Stop'; Remove-AppxPackage -Package '" + escaped + L"'";
    std::string raw;
    if (!run_powershell(script, 120000, raw, error))
        return false;
    return true;
}

bool appx_installed_now(const std::wstring& package_name, AppxInfo* info_out)
{
    const std::map<std::wstring, AppxInfo> all = appx_query_all();
    const auto it = all.find(lower_copy(package_name));
    if (it == all.end())
        return false;
    if (info_out)
        *info_out = it->second;
    return true;
}

bool appx_reinstall(const std::wstring& package_name, const std::wstring& store_id,
                    std::wstring& error)
{
    if (appx_installed_now(package_name, nullptr))
        return true;
    if (store_id.empty()) {
        error = L"No Store id recorded for " + package_name + L".";
        return false;
    }
    const std::wstring cmd = L"winget.exe install --id msstore:" + store_id +
                             L" -e --source msstore --accept-package-agreements --accept-source-agreements --silent";
    DWORD code = 1;
    if (!run_hidden_wait(cmd, 240000, code, error) || code != 0) {
        if (error.empty())
            error = L"winget could not reinstall " + package_name + L" (needs Store/network).";
        return false;
    }
    for (int i = 0; i < 10; ++i) {
        if (appx_installed_now(package_name, nullptr))
            return true;
        Sleep(1000);
    }
    error = L"Reinstall did not complete for " + package_name + L"; check Store/winget and retry.";
    return false;
}

std::wstring onedrive_exe_path()
{
    const wchar_t* candidates[] = { L"Microsoft\\OneDrive\\OneDrive.exe" };
    const std::wstring local = local_appdata_dir();
    if (!local.empty() && file_exists(join_path(local, candidates[0])))
        return join_path(local, candidates[0]);
    const std::wstring pf = program_files_dir();
    if (!pf.empty() && file_exists(join_path(pf, L"Microsoft OneDrive\\OneDrive.exe")))
        return join_path(pf, L"Microsoft OneDrive\\OneDrive.exe");
    return L"";
}

std::wstring onedrive_setup_path()
{
    const std::wstring sys = windows_dir();
    const std::wstring p1 = join_path(sys, L"System32\\OneDriveSetup.exe");
    if (file_exists(p1))
        return p1;
    const std::wstring p2 = join_path(sys, L"SysWOW64\\OneDriveSetup.exe");
    if (file_exists(p2))
        return p2;
    return L"";
}

bool onedrive_uninstall(std::wstring& meta_out, std::wstring& error)
{
    const std::wstring exe = onedrive_exe_path();
    const std::wstring setup = onedrive_setup_path();
    if (exe.empty()) {
        error = L"OneDrive is not installed.";
        return false;
    }
    if (setup.empty()) {
        error = L"OneDriveSetup.exe was not found; cannot run the official uninstaller.";
        return false;
    }
    DWORD code = 1;
    if (!run_hidden_wait(quote_arg(setup) + L" /uninstall", 180000, code, error)) {
        if (error.empty())
            error = L"Could not run the OneDrive uninstaller.";
        return false;
    }
    for (int i = 0; i < 15; ++i) {
        if (onedrive_exe_path().empty())
            break;
        Sleep(500);
    }
    if (!onedrive_exe_path().empty()) {
        error = L"OneDrive is still installed after running its uninstaller.";
        return false;
    }
    meta_out = setup;
    return true;
}

bool onedrive_restore(const std::wstring& meta, std::wstring& error)
{
    if (!onedrive_exe_path().empty())
        return true;
    const std::wstring cmd =
        L"winget.exe install --id Microsoft.OneDrive -e --source winget --accept-package-agreements --accept-source-agreements --silent";
    DWORD code = 1;
    std::wstring wingerr;
    if (run_hidden_wait(cmd, 240000, code, wingerr) && code == 0) {
        for (int i = 0; i < 10; ++i) {
            if (!onedrive_exe_path().empty())
                return true;
            Sleep(1000);
        }
    }
    if (!meta.empty() && file_exists(meta)) {
        code = 1;
        if (run_hidden_wait(quote_arg(meta) + L" --silent", 180000, code, wingerr)) {
            for (int i = 0; i < 10; ++i) {
                if (!onedrive_exe_path().empty())
                    return true;
                Sleep(1000);
            }
        }
    }
    error = L"Could not restore OneDrive automatically (needs winget/network or OneDriveSetup).";
    return false;
}

void refresh_flags(const std::vector<DebloatSavedTweak>& saved, std::vector<int>& statuses,
                   std::vector<bool>& available)
{
    const std::vector<DebloatTweak>& catalog = debloat_catalog();
    statuses.assign(catalog.size(), static_cast<int>(DebloatRowStatus::NotApplied));
    available.assign(catalog.size(), true);
    const std::map<std::wstring, AppxInfo>& appx = appx_cached();
    const bool one_drive_installed = !onedrive_exe_path().empty();
    for (size_t ti = 0; ti < catalog.size(); ++ti) {
        const DebloatTweak& t = catalog[ti];
        const DebloatSavedTweak* saved_entry = find_debloat_saved(saved, t.id);
        int present_ops = 0;
        int satisfied_ops = 0;
        for (const DebloatOp& op : t.ops) {
            bool present = false;
            bool satisfied = false;
            switch (op.kind) {
            case DebloatOpKind::Registry: {
                present = true;
                const TuneValue cur = tune_read_reg_value(op.tune);
                satisfied = tune_values_equal(op.tune.target, cur);
                break;
            }
            case DebloatOpKind::ServiceStart: {
                bool exists = false;
                unsigned long start = 0;
                bool running = false;
                tune_service_state(op.tune.service_name, exists, start, running);
                present = exists;
                satisfied = present && start == op.tune.target.number;
                break;
            }
            case DebloatOpKind::ScheduledTask: {
                SystemTaskInfo info;
                if (system_task_query(op.task_path, info) && info.exists) {
                    present = true;
                    satisfied = !info.enabled;
                }
                break;
            }
            case DebloatOpKind::AppxPackage: {
                const auto it = appx.find(lower_copy(op.package_name));
                if (it != appx.end()) {
                    present = true; // installed -> not removed
                    satisfied = false;
                } else if (saved_entry && find_debloat_saved_op(saved_entry, debloat_op_identity(op))) {
                    present = true; // removed by us -> applied
                    satisfied = true;
                }
                break;
            }
            case DebloatOpKind::Command: {
                if (op.command_id == L"onedrive_uninstall") {
                    if (one_drive_installed) {
                        present = true;
                        satisfied = false;
                    } else if (saved_entry &&
                               find_debloat_saved_op(saved_entry, debloat_op_identity(op))) {
                        present = true;
                        satisfied = true;
                    }
                }
                break;
            }
            }
            if (present) {
                ++present_ops;
                if (satisfied)
                    ++satisfied_ops;
            }
        }
        if (present_ops == 0) {
            statuses[ti] = static_cast<int>(DebloatRowStatus::Unavailable);
            available[ti] = false;
        } else if (satisfied_ops == present_ops) {
            statuses[ti] = static_cast<int>(DebloatRowStatus::Applied);
            available[ti] = true;
        } else if (saved_entry) {
            statuses[ti] = static_cast<int>(DebloatRowStatus::Drifted);
            available[ti] = true;
        } else {
            statuses[ti] = static_cast<int>(DebloatRowStatus::NotApplied);
            available[ti] = true;
        }
    }
}

bool op_capture_original(const DebloatOp& op, DebloatSavedOp& out,
                         const std::map<std::wstring, AppxInfo>& appx, std::wstring& error)
{
    out.identity = debloat_op_identity(op);
    out.kind = op.kind;
    switch (op.kind) {
    case DebloatOpKind::Registry:
        out.reg_value = tune_read_reg_value(op.tune);
        out.key_existed = reg_key_exists(op.tune.key_path);
        return true;
    case DebloatOpKind::ServiceStart: {
        bool exists = false;
        unsigned long start = 0;
        bool running = false;
        tune_service_state(op.tune.service_name, exists, start, running);
        out.service_existed = exists;
        out.service_running = running;
        out.reg_value = tune_dword(start);
        return true;
    }
    case DebloatOpKind::ScheduledTask: {
        SystemTaskInfo info;
        if (system_task_query(op.task_path, info)) {
            out.task_existed = info.exists;
            out.task_enabled = info.enabled;
        } else {
            out.task_existed = false;
            out.task_enabled = true;
        }
        return true;
    }
    case DebloatOpKind::AppxPackage: {
        const auto it = appx.find(lower_copy(op.package_name));
        out.appx_installed = it != appx.end();
        if (out.appx_installed) {
            out.appx_full_name = it->second.full_name;
            out.appx_family = it->second.family;
            out.appx_version = it->second.version;
        }
        return true;
    }
    case DebloatOpKind::Command:
        if (op.command_id == L"onedrive_uninstall") {
            out.command_installed = !onedrive_exe_path().empty();
            out.command_meta = onedrive_setup_path();
            return true;
        }
        error = L"Unknown debloat command.";
        return false;
    }
    error = L"Unknown debloat operation.";
    return false;
}

bool op_apply(const DebloatOp& op, const DebloatSavedOp& original, std::wstring& error)
{
    switch (op.kind) {
    case DebloatOpKind::Registry:
        return tune_write_tune_value(op.tune, op.tune.target, false, error);
    case DebloatOpKind::ServiceStart:
        if (!original.service_existed)
            return true;
        return tune_write_tune_value(op.tune, op.tune.target, false, error);
    case DebloatOpKind::ScheduledTask:
        if (!original.task_existed)
            return true;
        return system_task_set_enabled(op.task_path, false, error);
    case DebloatOpKind::AppxPackage:
        if (!original.appx_installed) {
            error = L"Package is not installed.";
            return false;
        }
        {
            const bool ok = appx_remove(original.appx_full_name, error);
            if (ok)
                appx_invalidate();
            return ok;
        }
    case DebloatOpKind::Command:
        if (!original.command_installed) {
            error = L"OneDrive is not installed.";
            return false;
        }
        if (op.command_id == L"onedrive_uninstall") {
            std::wstring meta;
            const bool ok = onedrive_uninstall(meta, error);
            if (ok)
                appx_invalidate();
            return ok;
        }
        error = L"Unknown debloat command.";
        return false;
    }
    error = L"Unknown debloat operation.";
    return false;
}

bool op_restore(const DebloatOp& op, const DebloatSavedOp& original, std::wstring& error)
{
    switch (op.kind) {
    case DebloatOpKind::Registry:
        if (!tune_write_tune_value(op.tune, original.reg_value, false, error))
            return false;
        if (original.reg_value.kind == TuneValueKind::Absent && !original.key_existed)
            reg_delete_key_if_empty(op.tune.key_path);
        return true;
    case DebloatOpKind::ServiceStart:
        if (!original.service_existed)
            return true;
        return tune_write_tune_value(op.tune, original.reg_value, original.service_running, error);
    case DebloatOpKind::ScheduledTask:
        if (!original.task_existed)
            return true;
        return system_task_set_enabled(op.task_path, original.task_enabled, error);
    case DebloatOpKind::AppxPackage:
        if (!original.appx_installed)
            return true;
        {
            const bool ok = appx_reinstall(op.package_name, op.store_id, error);
            if (ok)
                appx_invalidate();
            return ok;
        }
    case DebloatOpKind::Command:
        if (!original.command_installed)
            return true;
        if (op.command_id == L"onedrive_uninstall") {
            const bool ok = onedrive_restore(original.command_meta, error);
            if (ok)
                appx_invalidate();
            return ok;
        }
        error = L"Unknown debloat command.";
        return false;
    }
    error = L"Unknown debloat operation.";
    return false;
}

bool needs_admin(const DebloatTweak& tweak)
{
    return tweak.requires_admin || debloat_tweak_requires_admin(tweak);
}

} // namespace

void debloat_state_load(std::vector<DebloatSavedTweak>& out)
{
    out.clear();
    const std::wstring path = state_path();
    std::wstring text;
    if (read_text_file(path, text)) {
        out = debloat_state_from_ini(text);
        if (!out.empty() || text.find(L"[tweak:") == std::wstring::npos)
            return;
    }
    std::wstring backup;
    if (read_text_file(path + L".bak", backup))
        out = debloat_state_from_ini(backup);
}

bool debloat_state_save(const std::vector<DebloatSavedTweak>& saved)
{
    const std::wstring path = state_path();
    std::wstring old;
    if (read_text_file(path, old))
        write_text_file_atomic(path + L".bak", old);
    return write_text_file_atomic(path, debloat_state_to_ini(saved));
}

void debloat_refresh_states(const std::vector<DebloatSavedTweak>& saved,
                            std::vector<int>& statuses, std::vector<bool>& available)
{
    refresh_flags(saved, statuses, available);
}

bool debloat_apply(const DebloatTweak& tweak, std::vector<DebloatSavedTweak>& saved,
                   std::wstring& error, bool persist_state)
{
    error.clear();
    if (lc_dev_mode()) {
        error = L"Disabled in DEV mode.";
        return false;
    }
    if (needs_admin(tweak) && !is_user_elevated()) {
        error = L"Run LightCleaner as administrator to use this option.";
        return false;
    }
    if (tweak.ops.empty()) {
        error = L"Empty debloat row.";
        return false;
    }
    const std::map<std::wstring, AppxInfo>& appx = appx_cached();
    DebloatSavedTweak entry;
    entry.id = tweak.id;
    int applicable = 0;
    for (const DebloatOp& op : tweak.ops) {
        DebloatSavedOp original;
        if (!op_capture_original(op, original, appx, error))
            return false;
        if (op.kind == DebloatOpKind::Registry)
            ++applicable;
        else if (op.kind == DebloatOpKind::ServiceStart && original.service_existed)
            ++applicable;
        else if (op.kind == DebloatOpKind::ScheduledTask && original.task_existed)
            ++applicable;
        else if (op.kind == DebloatOpKind::AppxPackage && original.appx_installed)
            ++applicable;
        else if (op.kind == DebloatOpKind::Command && original.command_installed)
            ++applicable;
        entry.ops.push_back(std::move(original));
    }
    if (applicable == 0) {
        error = L"Not available on this PC.";
        return false;
    }
    const bool existing = find_debloat_saved(saved, tweak.id) != nullptr;
    std::vector<DebloatSavedTweak> candidate = saved;
    if (!existing)
        upsert_debloat_saved(candidate, entry);
    if (persist_state && !debloat_state_save(candidate)) {
        error = L"Could not save the restore record; nothing was changed.";
        return false;
    }
    for (size_t i = 0; i < tweak.ops.size(); ++i) {
        if (!op_apply(tweak.ops[i], entry.ops[i], error)) {
            for (size_t j = 0; j < i; ++j) {
                std::wstring ignored;
                op_restore(tweak.ops[j], entry.ops[j], ignored);
            }
            if (persist_state)
                debloat_state_save(saved);
            return false;
        }
    }
    saved = candidate;
    return true;
}

bool debloat_revert(const DebloatTweak& tweak, std::vector<DebloatSavedTweak>& saved,
                    std::wstring& error, bool persist_state)
{
    error.clear();
    if (lc_dev_mode()) {
        error = L"Disabled in DEV mode.";
        return false;
    }
    if (needs_admin(tweak) && !is_user_elevated()) {
        error = L"Run LightCleaner as administrator to use this option.";
        return false;
    }
    const DebloatSavedTweak* entry = find_debloat_saved(saved, tweak.id);
    if (!entry) {
        // Fallback restore to catalog defaults when no saved original exists.
        for (const DebloatOp& op : tweak.ops) {
            if (op.kind == DebloatOpKind::Registry) {
                if (!tune_write_tune_value(op.tune, op.tune.default_value, false, error))
                    return false;
            } else if (op.kind == DebloatOpKind::ServiceStart) {
                bool exists = false;
                unsigned long start = 0;
                bool running = false;
                tune_service_state(op.tune.service_name, exists, start, running);
                if (exists && !tune_write_tune_value(op.tune, op.tune.default_value, false, error))
                    return false;
            } else if (op.kind == DebloatOpKind::ScheduledTask) {
                SystemTaskInfo info;
                if (system_task_query(op.task_path, info) && info.exists &&
                    !system_task_set_enabled(op.task_path, true, error))
                    return false;
            } else if (op.kind == DebloatOpKind::AppxPackage) {
                if (!appx_reinstall(op.package_name, op.store_id, error))
                    return false;
            } else if (op.kind == DebloatOpKind::Command) {
                if (!onedrive_restore(L"", error))
                    return false;
            }
        }
        return true;
    }
    for (const DebloatOp& op : tweak.ops) {
        const DebloatSavedOp* original = find_debloat_saved_op(entry, debloat_op_identity(op));
        if (!original)
            continue;
        if (!op_restore(op, *original, error))
            return false;
    }
    remove_debloat_saved(saved, tweak.id);
    if (persist_state && !debloat_state_save(saved)) {
        error = L"Restored, but could not update the restore record.";
        return false;
    }
    return true;
}
