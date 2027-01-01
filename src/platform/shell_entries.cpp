#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "shell_entries.h"

#include <windows.h>
#include <shlobj.h>

#include <algorithm>
#include <iterator>
#include <map>
#include <mutex>

#include "util.h"
#include "storage.h"

namespace {

constexpr size_t kMaxShellEntries = 2000;
const wchar_t* const kBlockedKey =
    L"Software\\Microsoft\\Windows\\CurrentVersion\\Shell Extensions\\Blocked";

const wchar_t* const kScanClasses[] = {
    L"*", L"AllFilesystemObjects", L"Directory", L"Directory\\Background",
    L"Folder", L"Drive", L"Desktop", L"LibraryFolder",
    L".txt", L".jpg", L".jpeg", L".png", L".mp3", L".mp4", L".zip", L".pdf", L".rar", L".7z",
};

bool reg_get_sz(HKEY root, const std::wstring& subkey, const wchar_t* name, std::wstring& out,
                bool expand = false)
{
    out.clear();
    HKEY key = nullptr;
    if (RegOpenKeyExW(root, subkey.c_str(), 0, KEY_QUERY_VALUE, &key) != ERROR_SUCCESS)
        return false;
    DWORD type = 0;
    DWORD size = 0;
    LSTATUS st = RegQueryValueExW(key, name, nullptr, &type, nullptr, &size);
    if (st != ERROR_SUCCESS || (type != REG_SZ && type != REG_EXPAND_SZ) ||
        size < sizeof(wchar_t)) {
        RegCloseKey(key);
        return false;
    }
    std::vector<wchar_t> buf(size / sizeof(wchar_t) + 1, L'\0');
    st = RegQueryValueExW(key, name, nullptr, &type, reinterpret_cast<BYTE*>(buf.data()), &size);
    RegCloseKey(key);
    if (st != ERROR_SUCCESS)
        return false;
    out.assign(buf.data());
    if (expand || type == REG_EXPAND_SZ || out.find(L'%') != std::wstring::npos) {
        wchar_t expanded[4096] = L"";
        const DWORD n = ExpandEnvironmentStringsW(out.c_str(), expanded,
                                                  static_cast<DWORD>(std::size(expanded)));
        if (n > 0 && n <= std::size(expanded))
            out.assign(expanded);
    }
    return !out.empty();
}

bool reg_value_exists(HKEY root, const std::wstring& subkey, const wchar_t* name)
{
    HKEY key = nullptr;
    if (RegOpenKeyExW(root, subkey.c_str(), 0, KEY_QUERY_VALUE, &key) != ERROR_SUCCESS)
        return false;
    const LSTATUS st = RegQueryValueExW(key, name, nullptr, nullptr, nullptr, nullptr);
    RegCloseKey(key);
    return st == ERROR_SUCCESS;
}

bool reg_enum_subkeys(HKEY root, const std::wstring& subkey, std::vector<std::wstring>& names)
{
    names.clear();
    HKEY key = nullptr;
    if (RegOpenKeyExW(root, subkey.c_str(), 0, KEY_READ, &key) != ERROR_SUCCESS)
        return false;
    for (DWORD idx = 0;; ++idx) {
        wchar_t name[512];
        DWORD len = static_cast<DWORD>(std::size(name));
        const LSTATUS st = RegEnumKeyExW(key, idx, name, &len, nullptr, nullptr, nullptr, nullptr);
        if (st == ERROR_NO_MORE_ITEMS)
            break;
        if (st == ERROR_SUCCESS && len > 0)
            names.emplace_back(name, len);
    }
    RegCloseKey(key);
    return true;
}

bool reg_write_sz(HKEY root, const std::wstring& subkey, const wchar_t* name,
                  const std::wstring& value)
{
    HKEY key = nullptr;
    if (RegCreateKeyExW(root, subkey.c_str(), 0, nullptr, 0, KEY_WRITE, nullptr, &key, nullptr) !=
        ERROR_SUCCESS)
        return false;
    const LSTATUS st =
        RegSetValueExW(key, name, 0, REG_SZ, reinterpret_cast<const BYTE*>(value.c_str()),
                       static_cast<DWORD>((value.size() + 1) * sizeof(wchar_t)));
    RegCloseKey(key);
    return st == ERROR_SUCCESS;
}

bool reg_delete_value(HKEY root, const std::wstring& subkey, const wchar_t* name)
{
    HKEY key = nullptr;
    if (RegOpenKeyExW(root, subkey.c_str(), 0, KEY_SET_VALUE, &key) != ERROR_SUCCESS)
        return false;
    const LSTATUS st = RegDeleteValueW(key, name);
    RegCloseKey(key);
    return st == ERROR_SUCCESS || st == ERROR_FILE_NOT_FOUND;
}

bool reg_key_empty(HKEY root, const std::wstring& subkey, bool& exists)
{
    exists = false;
    HKEY key = nullptr;
    if (RegOpenKeyExW(root, subkey.c_str(), 0, KEY_READ, &key) != ERROR_SUCCESS)
        return true;
    exists = true;
    DWORD subkeys = 0, values = 0;
    const LSTATUS st =
        RegQueryInfoKeyW(key, nullptr, nullptr, nullptr, &subkeys, nullptr, nullptr, &values,
                         nullptr, nullptr, nullptr, nullptr);
    RegCloseKey(key);
    return st == ERROR_SUCCESS && subkeys == 0 && values == 0;
}

void reg_delete_key_if_empty(HKEY root, const std::wstring& subkey)
{
    bool exists = false;
    if (reg_key_empty(root, subkey, exists) && exists)
        RegDeleteKeyW(root, subkey.c_str());
}

std::wstring strip_quotes(std::wstring s)
{
    while (!s.empty() && (s.front() == L' ' || s.front() == L'"'))
        s.erase(s.begin());
    while (!s.empty() && (s.back() == L' ' || s.back() == L'"'))
        s.pop_back();
    return s;
}

std::wstring expand_env(const std::wstring& value)
{
    if (value.find(L'%') == std::wstring::npos)
        return value;
    wchar_t expanded[4096] = L"";
    const DWORD n =
        ExpandEnvironmentStringsW(value.c_str(), expanded, static_cast<DWORD>(std::size(expanded)));
    if (n > 0 && n <= std::size(expanded))
        return expanded;
    return value;
}

std::wstring file_name_part(const std::wstring& path)
{
    const size_t pos = path.find_last_of(L"\\/");
    return pos == std::wstring::npos ? path : path.substr(pos + 1);
}

std::wstring parent_dir_part(const std::wstring& path)
{
    const size_t pos = path.find_last_of(L"\\/");
    return pos == std::wstring::npos ? std::wstring() : path.substr(0, pos);
}

std::wstring file_stem(const std::wstring& path)
{
    std::wstring name = file_name_part(path);
    const size_t dot = name.find_last_of(L'.');
    if (dot != std::wstring::npos && dot > 0)
        name.resize(dot);
    return name;
}

// First executable token of a shell command line, quoted or bare.
std::wstring command_exe(const std::wstring& command)
{
    size_t i = 0;
    while (i < command.size() && (command[i] == L' ' || command[i] == L'\t'))
        ++i;
    if (i >= command.size())
        return {};
    std::wstring token;
    if (command[i] == L'"') {
        ++i;
        while (i < command.size() && command[i] != L'"')
            token.push_back(command[i++]);
    } else {
        while (i < command.size() && command[i] != L' ' && command[i] != L'\t')
            token.push_back(command[i++]);
    }
    token = strip_quotes(expand_env(token));
    if (token.empty() || token.find(L'%') != std::wstring::npos)
        return {};
    return token;
}

struct VersionStrings {
    std::wstring description;
    std::wstring product;
    std::wstring company;
};

const VersionStrings& version_info_for(const std::wstring& raw_path)
{
    static std::mutex m;
    static std::map<std::wstring, VersionStrings> cache;
    const std::wstring path = strip_quotes(expand_env(raw_path));
    const std::wstring key = shell_normalize_path(path);
    std::lock_guard<std::mutex> lk(m);
    auto it = cache.find(key);
    if (it != cache.end())
        return it->second;
    VersionStrings info;
    DWORD dummy = 0;
    const DWORD size = GetFileVersionInfoSizeW(path.c_str(), &dummy);
    if (size > 0) {
        std::vector<BYTE> data(size);
        if (GetFileVersionInfoW(path.c_str(), 0, size, data.data())) {
            struct LangCp {
                WORD lang;
                WORD cp;
            };
            LangCp* trans = nullptr;
            UINT trans_len = 0;
            auto read = [&](const wchar_t* field) -> std::wstring {
                if (!trans || trans_len < sizeof(LangCp))
                    return {};
                wchar_t sub[128];
                swprintf(sub, 128, L"\\StringFileInfo\\%04x%04x\\%ls", trans[0].lang,
                         trans[0].cp, field);
                wchar_t* value = nullptr;
                UINT value_len = 0;
                if (!VerQueryValueW(data.data(), sub, reinterpret_cast<void**>(&value), &value_len) ||
                    !value || value_len == 0)
                    return {};
                return strip_quotes(std::wstring(value));
            };
            if (VerQueryValueW(data.data(), L"\\VarFileInfo\\Translation",
                               reinterpret_cast<void**>(&trans), &trans_len)) {
                info.description = read(L"FileDescription");
                info.product = read(L"ProductName");
                info.company = read(L"CompanyName");
            }
        }
    }
    if (cache.size() >= 1024)
        cache.clear(); // bound long-session memory for rare/removed binaries
    return cache.emplace(key, std::move(info)).first->second;
}

std::wstring program_name_for(const std::wstring& exe_or_dll, const std::wstring& windows_dir,
                              bool& builtin)
{
    const std::wstring norm = shell_normalize_path(exe_or_dll);
    builtin = shell_path_is_windows_builtin(norm, windows_dir);
    if (builtin)
        return L"Windows";
    const VersionStrings& vi = version_info_for(exe_or_dll);
    if (!vi.description.empty())
        return vi.description;
    if (!vi.product.empty())
        return vi.product;
    const std::wstring parent = parent_dir_part(exe_or_dll);
    const std::wstring parent_name = file_name_part(parent);
    if (!parent_name.empty())
        return parent_name;
    const std::wstring stem = file_stem(exe_or_dll);
    return stem.empty() ? L"Unknown" : stem;
}

} // namespace

std::vector<ShellEntry> enumerate_shell_entries()
{
    std::vector<ShellEntry> out;
    const std::wstring win_dir = windows_dir();

    auto add_com = [&](const std::wstring& class_key, const std::wstring& handler_name) {
        if (out.size() >= kMaxShellEntries)
            return;
        const std::wstring key_path =
            class_key + L"\\shellex\\ContextMenuHandlers\\" + handler_name;
        std::wstring raw_clsid;
        if (!reg_get_sz(HKEY_CLASSES_ROOT, key_path, nullptr, raw_clsid))
            return;
        const std::wstring clsid = shell_canonical_clsid(raw_clsid);
        if (clsid.size() < 3 || clsid.front() != L'{')
            return;
        const std::wstring clsid_key = L"CLSID\\" + clsid;
        std::wstring dll;
        reg_get_sz(HKEY_CLASSES_ROOT, clsid_key + L"\\InprocServer32", nullptr, dll, true);
        dll = strip_quotes(expand_env(dll));
        std::wstring clsid_name;
        reg_get_sz(HKEY_CLASSES_ROOT, clsid_key, nullptr, clsid_name);
        if (clsid_name.rfind(L'@', 0) == 0)
            clsid_name.clear();
        const VersionStrings& vi = dll.empty() ? VersionStrings{} : version_info_for(dll);

        ShellEntry e;
        e.id = L"com|" + class_key + L"|" + clsid;
        e.class_key = class_key;
        e.scope = shell_scope_label(class_key);
        e.kind = ShellEntryKind::ContextMenu;
        e.clsid = clsid;
        e.command = dll;
        e.program_exe = shell_normalize_path(dll);
        if (dll.empty()) {
            e.windows_builtin = false;
            e.program_name = clsid_name.empty() ? L"Unknown" : clsid_name;
            e.entry_name = handler_name.empty() ? (clsid_name.empty() ? clsid : clsid_name)
                                                : handler_name;
        } else {
            e.program_name = program_name_for(dll, win_dir, e.windows_builtin);
            if (!handler_name.empty())
                e.entry_name = handler_name;
            else if (!clsid_name.empty())
                e.entry_name = clsid_name;
            else if (!vi.description.empty())
                e.entry_name = vi.description;
            else
                e.entry_name = clsid;
        }
        e.display_name = e.entry_name.empty() ? e.program_name : e.entry_name;
        const bool hkcu_blocked = reg_value_exists(HKEY_CURRENT_USER, kBlockedKey, clsid.c_str());
        const bool hklm_blocked = reg_value_exists(HKEY_LOCAL_MACHINE, kBlockedKey, clsid.c_str());
        e.system_blocked = hklm_blocked;
        e.can_toggle = !hklm_blocked;
        e.enabled = !(hkcu_blocked || hklm_blocked);
        out.push_back(std::move(e));
    };

    auto add_verb = [&](const std::wstring& class_key, const std::wstring& verb) {
        if (out.size() >= kMaxShellEntries || verb.empty())
            return;
        const std::wstring key_path = class_key + L"\\shell\\" + verb;
        std::wstring command;
        reg_get_sz(HKEY_CLASSES_ROOT, key_path + L"\\command", nullptr, command, true);
        if (command.empty() && reg_value_exists(HKEY_CLASSES_ROOT, key_path, L"SubCommands"))
            return; // container menu (cascading subcommands), not a single verb
        std::wstring name;
        if (!reg_get_sz(HKEY_CLASSES_ROOT, key_path, L"MUIVerb", name) || name.rfind(L'@', 0) == 0) {
            name.clear();
            reg_get_sz(HKEY_CLASSES_ROOT, key_path, nullptr, name);
            if (name.rfind(L'@', 0) == 0)
                name.clear();
        }
        if (name.empty())
            name = verb;
        if (command.empty() && name.empty())
            return;

        ShellEntry e;
        e.id = L"verb|" + class_key + L"|" + verb;
        e.class_key = class_key;
        e.scope = shell_scope_label(class_key);
        e.kind = ShellEntryKind::Verb;
        e.verb = verb;
        e.entry_name = name;
        e.command = command;
        const std::wstring exe = command_exe(command);
        e.program_exe = shell_normalize_path(exe);
        if (exe.empty()) {
            e.windows_builtin = true;
            e.program_name = L"Windows";
        } else {
            e.program_name = program_name_for(exe, win_dir, e.windows_builtin);
        }
        e.display_name = name;

        const std::wstring hkcu_key = L"Software\\Classes\\" + class_key + L"\\shell\\" + verb;
        const std::wstring hklm_key = L"Software\\Classes\\" + class_key + L"\\shell\\" + verb;
        const bool hklm_disabled =
            reg_value_exists(HKEY_LOCAL_MACHINE, hklm_key, L"LegacyDisable");
        const bool hkcu_disabled =
            reg_value_exists(HKEY_CURRENT_USER, hkcu_key, L"LegacyDisable");
        if (hklm_disabled) {
            e.enabled = false;
            e.system_blocked = true;
            e.can_toggle = false;
        } else if (hkcu_disabled) {
            e.enabled = false;
            e.can_toggle = true;
        } else {
            e.enabled = true;
            e.can_toggle = true;
        }
        out.push_back(std::move(e));
    };

    for (const wchar_t* cls : kScanClasses) {
        if (out.size() >= kMaxShellEntries)
            break;
        const std::wstring class_key = cls;
        std::vector<std::wstring> handlers;
        if (reg_enum_subkeys(HKEY_CLASSES_ROOT,
                             class_key + L"\\shellex\\ContextMenuHandlers", handlers)) {
            for (const std::wstring& h : handlers) {
                add_com(class_key, h);
                if (out.size() >= kMaxShellEntries)
                    break;
            }
        }
        if (out.size() >= kMaxShellEntries)
            break;
        std::vector<std::wstring> verbs;
        if (reg_enum_subkeys(HKEY_CLASSES_ROOT, class_key + L"\\shell", verbs)) {
            for (const std::wstring& v : verbs) {
                add_verb(class_key, v);
                if (out.size() >= kMaxShellEntries)
                    break;
            }
        }
    }
    return out;
}

namespace {

void append_error(std::wstring& error, const std::wstring& why)
{
    if (!error.empty())
        error += L" ";
    error += why;
}

// Applies one entry state change to HKCU. Returns false and appends a
// user-facing error when the entry is system-blocked or the write failed.
bool apply_shell_entry_change(const ShellEntry& entry, bool target, bool& any_changed,
                              std::wstring& error)
{
    if (!entry.can_toggle) {
        append_error(error, L"\"" + entry.entry_name +
                                L"\" is disabled system-wide and cannot be changed here.");
        return false;
    }
    if (entry.kind == ShellEntryKind::ContextMenu) {
        if (entry.clsid.empty()) {
            append_error(error, L"Missing CLSID for \"" + entry.entry_name + L"\".");
            return false;
        }
        if (target) {
            if (reg_value_exists(HKEY_CURRENT_USER, kBlockedKey, entry.clsid.c_str())) {
                if (!reg_delete_value(HKEY_CURRENT_USER, kBlockedKey, entry.clsid.c_str())) {
                    append_error(error,
                                 L"Could not remove \"" + entry.entry_name +
                                     L"\" from the blocked list.");
                    return false;
                }
                any_changed = true;
            }
        } else {
            const std::wstring data =
                entry.display_name.empty() ? entry.entry_name : entry.display_name;
            if (!reg_write_sz(HKEY_CURRENT_USER, kBlockedKey, entry.clsid.c_str(), data)) {
                append_error(error, L"Could not block \"" + entry.entry_name + L"\".");
                return false;
            }
            any_changed = true;
        }
        return true;
    }
    if (entry.verb.empty()) {
        append_error(error, L"Missing verb for \"" + entry.entry_name + L"\".");
        return false;
    }
    const std::wstring shadow_key =
        L"Software\\Classes\\" + entry.class_key + L"\\shell\\" + entry.verb;
    if (target) {
        if (reg_value_exists(HKEY_CURRENT_USER, shadow_key, L"LegacyDisable")) {
            if (!reg_delete_value(HKEY_CURRENT_USER, shadow_key, L"LegacyDisable")) {
                append_error(error, L"Could not re-enable \"" + entry.entry_name + L"\".");
                return false;
            }
            any_changed = true;
            // Remove only empty shadow keys we may have created.
            reg_delete_key_if_empty(HKEY_CURRENT_USER, shadow_key);
            reg_delete_key_if_empty(HKEY_CURRENT_USER,
                                    L"Software\\Classes\\" + entry.class_key + L"\\shell");
        }
    } else {
        if (!reg_write_sz(HKEY_CURRENT_USER, shadow_key, L"LegacyDisable", L"")) {
            append_error(error, L"Could not disable \"" + entry.entry_name + L"\".");
            return false;
        }
        any_changed = true;
    }
    return true;
}

} // namespace

bool shell_entries_set_enabled(const std::vector<ShellEntry>& entries, bool enabled,
                               std::wstring& error, const ShellProgress& progress)
{
    error.clear();
    if (lc_dev_mode()) {
        error = L"Disabled in DEV mode.";
        return false;
    }
    if (entries.empty())
        return true;
    bool any_changed = false;
    bool failed = false;
    const int total = static_cast<int>(entries.size());
    for (int i = 0; i < total; ++i) {
        const ShellEntry& entry = entries[static_cast<size_t>(i)];
        if (!apply_shell_entry_change(entry, enabled, any_changed, error))
            failed = true;
        if (progress)
            progress(i + 1, total, entry.entry_name);
    }
    if (any_changed)
        SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
    return !failed;
}

namespace {

std::wstring shell_backup_path()
{
    return storage_root() + L"\\shell-backup.ini";
}

std::map<std::wstring, bool> read_shell_backup()
{
    std::map<std::wstring, bool> out;
    std::wstring text;
    if (!read_text_file(shell_backup_path(), text))
        return out;
    bool in_shell = false;
    size_t pos = 0;
    while (pos <= text.size()) {
        size_t end = text.find(L'\n', pos);
        if (end == std::wstring::npos)
            end = text.size();
        std::wstring line = text.substr(pos, end - pos);
        if (!line.empty() && line.back() == L'\r')
            line.pop_back();
        pos = end + 1;
        if (line.empty())
            continue;
        if (line.front() == L'[') {
            const size_t close = line.find(L']');
            const std::wstring name =
                close == std::wstring::npos ? line.substr(1) : line.substr(1, close - 1);
            in_shell = _wcsicmp(name.c_str(), L"Shell") == 0;
            continue;
        }
        if (!in_shell)
            continue;
        const size_t eq = line.find(L'=');
        if (eq == std::wstring::npos)
            continue;
        out[line.substr(0, eq)] = line.substr(eq + 1) == L"1";
        if (end == text.size())
            break;
    }
    return out;
}

} // namespace

bool shell_backup_exists()
{
    if (lc_dev_mode())
        return false;
    const DWORD attr = GetFileAttributesW(shell_backup_path().c_str());
    return attr != INVALID_FILE_ATTRIBUTES && !(attr & FILE_ATTRIBUTE_DIRECTORY);
}

bool shell_backup_save_if_missing(const std::vector<ShellEntry>& entries)
{
    if (lc_dev_mode())
        return false;
    if (shell_backup_exists())
        return true;
    std::wstring text = L"[Shell]\n";
    for (const ShellEntry& e : entries) {
        if (!e.can_toggle || e.id.empty())
            continue;
        text += e.id;
        text += e.enabled ? L"=1\n" : L"=0\n";
    }
    return write_text_file_atomic(shell_backup_path(), text);
}

bool shell_entries_restore_backup(const std::vector<ShellEntry>& entries, int& restored,
                                  std::wstring& error, const ShellProgress& progress)
{
    restored = 0;
    error.clear();
    if (lc_dev_mode()) {
        error = L"Disabled in DEV mode.";
        return false;
    }
    const std::map<std::wstring, bool> saved = read_shell_backup();
    if (saved.empty()) {
        error = L"No previous shell menu state saved.";
        return false;
    }
    std::vector<ShellEntry> batch;
    std::vector<bool> targets;
    for (const ShellEntry& e : entries) {
        if (!e.can_toggle)
            continue;
        auto it = saved.find(e.id);
        if (it == saved.end() || it->second == e.enabled)
            continue;
        batch.push_back(e);
        targets.push_back(it->second);
    }
    if (batch.empty()) {
        delete_path_any(shell_backup_path());
        return true;
    }
    bool any_changed = false;
    bool failed = false;
    const int total = static_cast<int>(batch.size());
    for (int i = 0; i < total; ++i) {
        if (!apply_shell_entry_change(batch[static_cast<size_t>(i)], targets[static_cast<size_t>(i)],
                                      any_changed, error))
            failed = true;
        if (progress)
            progress(i + 1, total, batch[static_cast<size_t>(i)].entry_name);
    }
    if (any_changed)
        SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
    if (failed)
        return false;
    restored = total;
    delete_path_any(shell_backup_path());
    return true;
}

bool shell_entries_restore_on_uninstall(int& restored, std::wstring& error)
{
    restored = 0;
    error.clear();
    if (lc_dev_mode()) {
        error = L"Disabled in DEV mode.";
        return false;
    }
    if (!shell_backup_exists())
        return true;
    const std::vector<ShellEntry> entries = enumerate_shell_entries();
    if (!shell_entries_restore_backup(entries, restored, error)) {
        // A malformed/empty snapshot is not restorable; still avoid leaving it
        // orphaned after uninstall.
        if (error == L"No previous shell menu state saved.") {
            delete_path_any(shell_backup_path());
            error.clear();
            return true;
        }
        return false;
    }
    return true;
}
