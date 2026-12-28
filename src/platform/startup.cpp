#include "startup.h"

#include <algorithm>
#include <string>
#include <vector>

#include "util.h"
#include "registry.h"
#include "reg_backup.h"
#include "fs_clean.h"
#include "task_scheduler.h"
#include "../core/env_expand.h"

namespace {

// Windows stores the enabled/disabled flag in the entry's own hive: machine
// entries (HKLM Run/Run32, all-users Startup folder) use
// HKLM\SOFTWARE\Microsoft\Windows\CurrentVersion\Explorer\StartupApproved\*,
// per-user entries use the matching HKCU keys. Machine flags need admin.
const wchar_t* const kApprovedRun =
    L"HKCU\\Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\StartupApproved\\Run";
const wchar_t* const kApprovedRunOnce =
    L"HKCU\\Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\StartupApproved\\RunOnce";
const wchar_t* const kApprovedFolder =
    L"HKCU\\Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\StartupApproved\\StartupFolder";
const wchar_t* const kApprovedRunM =
    L"HKLM\\SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Explorer\\StartupApproved\\Run";
const wchar_t* const kApprovedRun32M =
    L"HKLM\\SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Explorer\\StartupApproved\\Run32";
const wchar_t* const kApprovedRunOnceM =
    L"HKLM\\SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Explorer\\StartupApproved\\RunOnce";
const wchar_t* const kApprovedFolderM =
    L"HKLM\\SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Explorer\\StartupApproved\\StartupFolder";
const wchar_t* const kSelfRunKey = L"HKCU\\Software\\Microsoft\\Windows\\CurrentVersion\\Run";
const wchar_t* const kSelfValue = L"LightCleaner";

struct RegLocation {
    const wchar_t* key;
    const wchar_t* location;
    const wchar_t* approval;
    bool machine;
};

const RegLocation kRegLocations[] = {
    {L"HKCU\\Software\\Microsoft\\Windows\\CurrentVersion\\Run", L"HKCU Run", kApprovedRun, false},
    {L"HKCU\\Software\\Microsoft\\Windows\\CurrentVersion\\RunOnce", L"HKCU RunOnce", kApprovedRunOnce,
     false},
    {L"HKLM\\Software\\Microsoft\\Windows\\CurrentVersion\\Run", L"HKLM Run", kApprovedRunM, true},
    {L"HKLM\\Software\\Microsoft\\Windows\\CurrentVersion\\RunOnce", L"HKLM RunOnce", kApprovedRunOnceM,
     true},
    {L"HKLM\\Software\\WOW6432Node\\Microsoft\\Windows\\CurrentVersion\\Run", L"HKLM Run (32-bit)",
     kApprovedRun32M, true},
    {L"HKLM\\Software\\WOW6432Node\\Microsoft\\Windows\\CurrentVersion\\RunOnce",
     L"HKLM RunOnce (32-bit)", kApprovedRunOnceM, true},
};

std::wstring lower_copy(const std::wstring& s)
{
    std::wstring out = s;
    for (wchar_t& c : out) {
        if (c >= L'A' && c <= L'Z')
            c = static_cast<wchar_t>(c - L'A' + L'a');
    }
    return out;
}

std::wstring approval_key_for_location(const std::wstring& location)
{
    const std::wstring low = lower_copy(location);
    const bool machine = low.find(L"hklm") != std::wstring::npos;
    if (low.find(L"runonce") != std::wstring::npos)
        return machine ? kApprovedRunOnceM : kApprovedRunOnce;
    if (low.find(L"run") != std::wstring::npos) {
        if (machine && low.find(L"32-bit") != std::wstring::npos)
            return kApprovedRun32M;
        return machine ? kApprovedRunM : kApprovedRun;
    }
    return std::wstring();
}

void read_approval(const std::wstring& approval_key, const std::wstring& value_name, bool& has_approval,
                   bool& enabled)
{
    has_approval = false;
    enabled = true;
    if (approval_key.empty() || value_name.empty())
        return;
    if (!reg_value_exists(approval_key, value_name))
        return;
    has_approval = true;
    std::vector<unsigned char> bytes;
    if (reg_read_binary(approval_key, value_name, bytes))
        enabled = startup_approval_enabled(bytes);
}

void enumerate_run_key(const RegLocation& loc, std::vector<StartupEntry>& entries)
{
    std::vector<std::wstring> names;
    if (!reg_enum_values(loc.key, names))
        return;
    for (const std::wstring& value_name : names) {
        if (value_name.empty())
            continue;
        std::wstring command;
        if (!reg_read_string(loc.key, value_name, command))
            continue;
        StartupEntry entry;
        entry.location = loc.location;
        entry.name = value_name;
        entry.command = command;
        entry.reg_key = loc.key;
        entry.reg_value = value_name;
        entry.approval_key = loc.approval;
        entry.requires_admin = loc.machine;
        entry.is_folder_item = false;
        read_approval(entry.approval_key, entry.reg_value, entry.has_approval, entry.enabled);
        entry.id = make_startup_id(entry.location, entry.reg_key, entry.reg_value, L"");
        entry.file_path = startup_resolve_command_path(entry.command);
        entries.push_back(entry);
    }
}

void enumerate_startup_folder(const std::wstring& dir, const wchar_t* location, bool machine,
                              std::vector<StartupEntry>& entries)
{
    if (dir.empty() || !dir_exists(dir))
        return;
    std::wstring spec = path_join(dir, L"*");
    WIN32_FIND_DATAW fd{};
    HANDLE h = FindFirstFileW(spec.c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE)
        return;
    do {
        if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0)
            continue;
        if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0)
            continue;
        if (_wcsicmp(fd.cFileName, L"desktop.ini") == 0 || _wcsicmp(fd.cFileName, L"Thumbs.db") == 0)
            continue;
        StartupEntry entry;
        entry.location = location;
        entry.name = fd.cFileName;
        entry.folder_path = dir;
        entry.file_path = path_join(dir, fd.cFileName);
        entry.command = entry.file_path;
        entry.approval_key = machine ? kApprovedFolderM : kApprovedFolder;
        entry.reg_key.clear();
        entry.reg_value.clear();
        entry.requires_admin = machine;
        entry.is_folder_item = true;
        read_approval(entry.approval_key, entry.name, entry.has_approval, entry.enabled);
        entry.id = make_startup_id(entry.location, L"", L"", entry.file_path);
        entries.push_back(entry);
    } while (FindNextFileW(h, &fd));
    FindClose(h);
}

std::wstring sanitize_stem(const std::wstring& text)
{
    std::wstring out;
    for (wchar_t c : text) {
        if ((c >= L'a' && c <= L'z') || (c >= L'A' && c <= L'Z') || (c >= L'0' && c <= L'9') ||
            c == L'-' || c == L'_') {
            out.push_back(c);
        } else if (!out.empty() && out.back() != L'_') {
            out.push_back(L'_');
        }
        if (out.size() >= 60)
            break;
    }
    while (!out.empty() && out.back() == L'_')
        out.pop_back();
    if (out.empty())
        out = L"startup";
    return out;
}

bool is_absolute_path(const std::wstring& path)
{
    if (path.size() >= 3 && ((path[0] >= L'A' && path[0] <= L'Z') || (path[0] >= L'a' && path[0] <= L'z')) &&
        path[1] == L':' && (path[2] == L'\\' || path[2] == L'/'))
        return true;
    return path.size() >= 2 && path[0] == L'\\' && path[1] == L'\\';
}

bool move_to_backup(const std::wstring& source, const std::wstring& backup_dir, std::wstring& error)
{
    if (!ensure_directory(backup_dir)) {
        error = L"Could not create the backup directory.";
        return false;
    }
    const std::wstring filename = path_filename(source);
    std::wstring stem = filename;
    std::wstring ext;
    const size_t dot = filename.find_last_of(L'.');
    if (dot != std::wstring::npos && dot > 0) {
        stem = filename.substr(0, dot);
        ext = filename.substr(dot);
    }
    std::wstring target = path_join(backup_dir, filename);
    for (int n = 2; file_or_dir_exists(target) && n < 1000; ++n)
        target = path_join(backup_dir, stem + L" " + std::to_wstring(n) + ext);
    const std::wstring long_source = to_long_path(source);
    const std::wstring long_target = to_long_path(target);
    if (!MoveFileExW(long_source.c_str(), long_target.c_str(), 0)) {
        error = format_win_error(GetLastError()) + L": " + source;
        return false;
    }
    return true;
}

} // namespace

std::vector<StartupEntry> enumerate_startup_entries()
{
    std::vector<StartupEntry> entries;
    for (const RegLocation& loc : kRegLocations)
        enumerate_run_key(loc, entries);
    enumerate_startup_folder(startup_user_dir(), L"Startup folder (user)", false, entries);
    enumerate_startup_folder(startup_common_dir(), L"Startup folder (common)", true, entries);

    std::sort(entries.begin(), entries.end(), [](const StartupEntry& a, const StartupEntry& b) {
        const int oa = startup_location_order(a.location);
        const int ob = startup_location_order(b.location);
        if (oa != ob)
            return oa < ob;
        const int cmp = _wcsicmp(a.name.c_str(), b.name.c_str());
        if (cmp != 0)
            return cmp < 0;
        return _wcsicmp(a.id.c_str(), b.id.c_str()) < 0;
    });
    return entries;
}

bool startup_set_enabled(const StartupEntry& entry, bool enabled, std::wstring& error)
{
    error.clear();
    if (lc_dev_mode()) {
        error = L"Disabled in DEV mode.";
        return false;
    }
    std::wstring key = entry.approval_key;
    if (key.empty())
        key = entry.is_folder_item ? std::wstring(kApprovedFolder)
                                   : approval_key_for_location(entry.location);
    if (key.empty()) {
        error = L"Unknown startup location.";
        return false;
    }
    if (key.rfind(L"HKLM\\", 0) == 0 && !is_user_elevated()) {
        error = L"Requires administrator";
        return false;
    }
    std::wstring value = entry.is_folder_item ? entry.name : entry.reg_value;
    if (entry.is_folder_item && value.empty())
        value = path_filename(entry.file_path);
    if (value.empty()) {
        error = L"Startup entry has no name.";
        return false;
    }
    if (!reg_write_binary(key, value, startup_approval_bytes(enabled))) {
        error = L"Could not update the startup approval state.";
        return false;
    }
    return true;
}

bool startup_delete_entry(const StartupEntry& entry, const std::wstring& backup_dir, std::wstring& error)
{
    error.clear();
    if (lc_dev_mode()) {
        error = L"Disabled in DEV mode.";
        return false;
    }
    if (entry.is_folder_item) {
        if (entry.requires_admin && !is_user_elevated()) {
            error = L"Requires administrator";
            return false;
        }
        if (entry.file_path.empty()) {
            error = L"Startup item has no file path.";
            return false;
        }
        std::wstring recycle_error;
        const size_t processed = fs_recycle_paths(nullptr, {entry.file_path}, recycle_error);
        if (processed == 1)
            return true;
        if (!backup_dir.empty()) {
            std::wstring move_error;
            if (move_to_backup(entry.file_path, backup_dir, move_error))
                return true;
            error = move_error;
            return false;
        }
        error = recycle_error.empty() ? L"Could not remove the startup item." : recycle_error;
        return false;
    }

    if (entry.requires_admin && !is_user_elevated()) {
        error = L"Requires administrator";
        return false;
    }
    if (entry.reg_key.empty() || entry.reg_value.empty()) {
        error = L"Startup entry has no registry location.";
        return false;
    }
    if (!backup_dir.empty()) {
        std::wstring export_error;
        const std::wstring file = reg_backup_export_key(
            entry.reg_key, backup_dir, L"startup-" + sanitize_stem(entry.reg_value), export_error);
        if (file.empty()) {
            error = export_error.empty() ? L"Could not back up the startup registry key." : export_error;
            return false;
        }
    }
    if (!reg_delete_value(entry.reg_key, entry.reg_value)) {
        error = L"Could not delete the startup entry.";
        return false;
    }
    return true;
}

std::wstring startup_resolve_command_path(const std::wstring& command)
{
    std::wstring exe = trim_ws(startup_command_exe(command));
    if (exe.empty())
        return std::wstring();
    if (exe.size() >= 2 && exe.front() == L'"' && exe.back() == L'"')
        exe = trim_ws(exe.substr(1, exe.size() - 2));
    if (exe.empty())
        return std::wstring();

    const std::wstring expanded = trim_ws(expand_env_vars(exe));
    if (expanded.empty())
        return std::wstring();
    std::wstring canonical = canonicalize_path(expanded);
    if (canonical.empty())
        return std::wstring();

    if (is_absolute_path(canonical)) {
        if (file_exists(canonical))
            return canonical;
        return std::wstring();
    }

    if (canonical.find(L'\\') != std::wstring::npos || canonical.find(L'/') != std::wstring::npos) {
        const DWORD need = GetFullPathNameW(canonical.c_str(), 0, nullptr, nullptr);
        if (need == 0)
            return std::wstring();
        std::wstring full(need, L'\0');
        const DWORD n = GetFullPathNameW(canonical.c_str(), need, &full[0], nullptr);
        if (n == 0 || n >= need)
            return std::wstring();
        full.resize(n);
        const std::wstring full_canon = canonicalize_path(full);
        if (!full_canon.empty() && file_exists(full_canon))
            return full_canon;
        return std::wstring();
    }

    wchar_t buf[32768] = {};
    const DWORD n = SearchPathW(nullptr, canonical.c_str(), L".exe", 32768, buf, nullptr);
    if (n == 0 || n >= 32768)
        return std::wstring();
    const std::wstring found = canonicalize_path(std::wstring(buf, n));
    if (!found.empty() && file_exists(found))
        return found;
    return std::wstring();
}

bool startup_self_is_enabled(std::wstring& exe_out)
{
    exe_out.clear();
    if (!lc_dev_mode() && task_autostart_is_enabled()) {
        exe_out = exe_path();
        return true;
    }
    std::wstring value;
    if (!reg_read_string(kSelfRunKey, kSelfValue, value))
        return false;
    exe_out = value;
    return true;
}

bool startup_self_set_enabled(bool enable, std::wstring& error)
{
    error.clear();
    if (lc_dev_mode()) {
        error = L"Disabled in DEV mode.";
        return false;
    }
    if (!task_autostart_set_enabled(enable, exe_path(), error)) {
        if (error.empty())
            error = enable ? L"Could not update the Windows startup task."
                           : L"Could not remove the Windows startup task.";
        return false;
    }
    // Remove any legacy HKCU Run value so only the elevated task remains.
    if (reg_value_exists(kSelfRunKey, kSelfValue))
        reg_delete_value(kSelfRunKey, kSelfValue);
    return true;
}

void startup_self_migrate_legacy()
{
    if (lc_dev_mode() || !is_user_elevated())
        return;
    if (!reg_value_exists(kSelfRunKey, kSelfValue))
        return;
    if (task_autostart_is_enabled()) {
        reg_delete_value(kSelfRunKey, kSelfValue);
        return;
    }
    std::wstring error;
    if (task_autostart_set_enabled(true, exe_path(), error))
        reg_delete_value(kSelfRunKey, kSelfValue);
}
