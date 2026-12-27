#include "uninstall.h"

#include <windows.h>
#include <shellapi.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string>
#include <unordered_set>
#include <vector>

#include "util.h"
#include "registry.h"
#include "reg_backup.h"
#include "fs_clean.h"
#include "../core/env_expand.h"

namespace {

constexpr size_t kMaxLeftoverItems = 500;
constexpr size_t kMaxMatchesPerRoot = 64;
constexpr size_t kMaxRegistryHeuristicKeys = 16;
constexpr size_t kMaxShortcutsPerRoot = 100;
constexpr int kMaxDeleteDepth = 64;

std::wstring lower_ascii(const std::wstring& s)
{
    return to_lower_ascii(s);
}

bool starts_with_ci(const std::wstring& text, const wchar_t* prefix)
{
    const size_t len = wcslen(prefix);
    return text.size() >= len && _wcsnicmp(text.c_str(), prefix, len) == 0;
}

std::wstring normalize_reg_key(const std::wstring& key);

bool is_self_path(const std::wstring& path)
{
    if (path.empty())
        return false;
    const std::wstring pf86 = get_env_var(L"ProgramFiles(x86)");
    const std::wstring roots[] = {
        path_join(appdata_dir(), L"LightCleaner"),
        path_join(local_appdata_dir(), L"LightCleaner"),
        path_join(program_files_dir(), L"LightCleaner"),
        pf86.empty() ? std::wstring() : path_join(pf86, L"LightCleaner"),
    };
    for (const std::wstring& root : roots) {
        if (!root.empty() && path_is_within(path, root))
            return true;
    }
    const std::wstring exe = exe_path();
    return !exe.empty() && _wcsicmp(path.c_str(), exe.c_str()) == 0;
}

bool is_self_reg(const std::wstring& key)
{
    const std::wstring low = lower_ascii(normalize_reg_key(key));
    static const wchar_t* const prefixes[] = {
        L"hkcu\\software\\lightcleaner", L"hklm\\software\\lightcleaner",
        L"hklm\\software\\wow6432node\\lightcleaner", L"hkcu\\software\\classes\\lightcleaner"};
    for (const wchar_t* prefix : prefixes) {
        const size_t len = wcslen(prefix);
        if (low.compare(0, len, prefix) == 0 && (low.size() == len || low[len] == L'\\'))
            return true;
    }
    return false;
}

bool is_absolute_path(const std::wstring& path)
{
    if (path.size() >= 3 && ((path[0] >= L'A' && path[0] <= L'Z') || (path[0] >= L'a' && path[0] <= L'z')) &&
        path[1] == L':' && (path[2] == L'\\' || path[2] == L'/'))
        return true;
    return path.size() >= 2 && path[0] == L'\\' && path[1] == L'\\';
}

std::wstring normalize_reg_key(const std::wstring& key)
{
    std::wstring s = trim_ws(key);
    if (s.empty())
        return std::wstring();
    std::wstring out;
    out.reserve(s.size());
    bool last_sep = false;
    for (wchar_t c : s) {
        if (c == L'/' || c == L'\\') {
            if (!last_sep)
                out.push_back(L'\\');
            last_sep = true;
        } else {
            out.push_back(c);
            last_sep = false;
        }
    }
    while (!out.empty() && out.back() == L'\\')
        out.pop_back();
    return out;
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
    return out.empty() ? std::wstring(L"leftover") : out;
}

std::wstring last_key_component(const std::wstring& key)
{
    std::wstring s = key;
    while (!s.empty() && (s.back() == L'\\' || s.back() == L'/'))
        s.pop_back();
    const size_t pos = s.find_last_of(L"\\/");
    return pos == std::wstring::npos ? s : s.substr(pos + 1);
}

std::wstring trim_quotes(const std::wstring& value)
{
    std::wstring s = trim_ws(value);
    if (s.size() >= 2 && s.front() == L'"' && s.back() == L'"')
        s = trim_ws(s.substr(1, s.size() - 2));
    return s;
}

// ------------------------------------------------------------ enumeration

std::vector<std::wstring> software_roots()
{
    return {L"HKCU\\Software", L"HKLM\\Software", L"HKLM\\Software\\WOW6432Node"};
}

struct RootDir {
    std::wstring path;
    bool packages = false;
};

std::vector<RootDir> candidate_roots()
{
    std::vector<RootDir> roots;
    const std::wstring local = local_appdata_dir();
    if (!local.empty()) {
        roots.push_back({path_join(local, L"Programs"), false});
        roots.push_back({local, false});
        roots.push_back({path_join(local, L"Packages"), true});
    }
    const std::wstring roaming = appdata_dir();
    if (!roaming.empty())
        roots.push_back({roaming, false});
    const std::wstring common = program_data_dir();
    if (!common.empty())
        roots.push_back({common, false});
    const std::wstring pf = program_files_dir();
    if (!pf.empty())
        roots.push_back({pf, false});
    const std::wstring pf86 = get_env_var(L"ProgramFiles(x86)");
    if (!pf86.empty())
        roots.push_back({pf86, false});
    return roots;
}

std::vector<std::wstring> matching_subdirs(const RootDir& root, const std::vector<std::wstring>& tokens,
                                           size_t max_matches)
{
    std::vector<std::wstring> matches;
    if (tokens.empty() || root.path.empty() || !dir_exists(root.path))
        return matches;
    const std::wstring spec = path_join(root.path, L"*");
    WIN32_FIND_DATAW fd{};
    HANDLE h = FindFirstFileW(spec.c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE)
        return matches;
    size_t examined = 0;
    do {
        if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0)
            continue;
        if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0)
            continue;
        if ((fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0)
            continue;
        if (++examined > 2048)
            break;
        if (matches.size() >= max_matches)
            continue;
        if (!leftover_name_matches(fd.cFileName, tokens))
            continue;
        if (_wcsicmp(fd.cFileName, L"Microsoft") == 0 || _wcsicmp(fd.cFileName, L"Windows") == 0)
            continue;
        const std::wstring full = path_join(root.path, fd.cFileName);
        if (leftover_path_forbidden(full) || is_self_path(full))
            continue;
        if (_wcsicmp(fd.cFileName, L"LightCleaner") == 0)
            continue;
        matches.push_back(full);
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    return matches;
}

void add_unique_reg_path(std::vector<std::wstring>& out, const std::wstring& key, size_t max_total)
{
    if (out.size() >= max_total)
        return;
    const std::wstring norm = normalize_reg_key(key);
    if (norm.empty() || leftover_reg_forbidden(norm) || is_self_reg(norm))
        return;
    if (!reg_key_exists(norm))
        return;
    const std::wstring low = lower_ascii(norm);
    for (const std::wstring& existing : out) {
        if (lower_ascii(existing) == low)
            return;
    }
    out.push_back(norm);
}

std::vector<std::wstring> matching_reg_keys(const std::vector<std::wstring>& tokens, size_t max_keys)
{
    std::vector<std::wstring> out;
    if (tokens.empty() || max_keys == 0)
        return out;
    for (const std::wstring& root : software_roots()) {
        if (out.size() >= max_keys)
            break;
        std::vector<std::wstring> vendors;
        if (!reg_enum_subkeys(root, vendors))
            continue;
        for (const std::wstring& vendor : vendors) {
            if (out.size() >= max_keys)
                break;
            const std::wstring vendor_path = path_join(root, vendor);
            if (is_self_reg(vendor_path))
                continue;
            const bool vendor_match = leftover_name_matches(vendor, tokens);
            std::vector<std::wstring> subs;
            if (!reg_enum_subkeys(vendor_path, subs))
                continue;
            for (const std::wstring& sub : subs) {
                if (out.size() >= max_keys)
                    break;
                if (!vendor_match && !leftover_name_matches(sub, tokens))
                    continue;
                const std::wstring sub_path = path_join(vendor_path, sub);
                if (leftover_reg_forbidden(sub_path) || is_self_reg(sub_path))
                    continue;
                add_unique_reg_path(out, sub_path, max_keys);
            }
        }
    }
    return out;
}

void collect_shortcut_matches(const std::wstring& dir, int depth, int max_depth,
                              const std::vector<std::wstring>& tokens, std::vector<std::wstring>& out)
{
    if (tokens.empty() || dir.empty() || depth > max_depth || !dir_exists(dir) ||
        out.size() >= kMaxShortcutsPerRoot)
        return;
    const std::wstring spec = path_join(dir, L"*");
    WIN32_FIND_DATAW fd{};
    HANDLE h = FindFirstFileW(spec.c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE)
        return;
    do {
        if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0)
            continue;
        if (out.size() >= kMaxShortcutsPerRoot)
            break;
        const std::wstring full = path_join(dir, fd.cFileName);
        if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
            if ((fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) == 0 && depth < max_depth)
                collect_shortcut_matches(full, depth + 1, max_depth, tokens, out);
            continue;
        }
        const std::wstring filename = fd.cFileName;
        if (filename.size() <= 4)
            continue;
        const std::wstring ext = lower_ascii(filename.substr(filename.size() - 4));
        if (ext != L".lnk")
            continue;
        const std::wstring stem = filename.substr(0, filename.size() - 4);
        if (!leftover_name_matches(stem, tokens))
            continue;
        if (leftover_path_forbidden(full) || is_self_path(full))
            continue;
        out.push_back(full);
    } while (FindNextFileW(h, &fd));
    FindClose(h);
}

std::vector<std::wstring> matching_shortcuts(const std::vector<std::wstring>& tokens)
{
    std::vector<std::wstring> out;
    if (tokens.empty())
        return out;
    collect_shortcut_matches(start_menu_programs_dir(), 0, 3, tokens, out);
    const size_t menu_count = out.size();
    collect_shortcut_matches(desktop_dir(), 0, 1, tokens, out);
    while (out.size() > menu_count + kMaxShortcutsPerRoot)
        out.pop_back();
    const size_t desktop_count = out.size();
    collect_shortcut_matches(public_desktop_dir(), 0, 1, tokens, out);
    while (out.size() > desktop_count + kMaxShortcutsPerRoot)
        out.pop_back();
    return out;
}

bool under_machine_directory(const std::wstring& path)
{
    const std::wstring roots[] = {
        program_files_dir(),
        get_env_var(L"ProgramFiles(x86)"),
        program_data_dir(),
        common_start_menu_programs_dir(),
        public_desktop_dir(),
        windows_dir(),
    };
    for (const std::wstring& root : roots) {
        if (root.empty())
            continue;
        if (path_is_within(path, root))
            return true;
    }
    return false;
}

std::wstring parse_icon_path(const std::wstring& display_icon)
{
    const std::wstring s = trim_ws(display_icon);
    if (s.empty())
        return std::wstring();
    bool in_quotes = false;
    std::wstring out;
    for (wchar_t c : s) {
        if (c == L'"') {
            in_quotes = !in_quotes;
            continue;
        }
        if (c == L',' && !in_quotes)
            break;
        out.push_back(c);
    }
    out = trim_ws(expand_env_vars(out));
    if (out.empty())
        return std::wstring();
    return canonicalize_path(out);
}

bool icon_parent_is_plausible(const std::wstring& dir)
{
    const std::wstring roots[] = {program_files_dir(), get_env_var(L"ProgramFiles(x86)"),
                                  program_data_dir(), local_appdata_dir(), appdata_dir()};
    for (const std::wstring& root : roots) {
        if (!root.empty() && path_is_within(dir, root))
            return true;
    }
    return false;
}

// -------------------------------------------------------- trace snapshot

void add_trace_dir(TraceSnapshot& snap, std::unordered_set<std::wstring>& seen, const std::wstring& raw,
                   bool allow_parent_of_existing)
{
    const std::wstring canon = canonicalize_path(expand_env_vars(trim_quotes(raw)));
    if (canon.empty() || !dir_exists(canon) || leftover_path_forbidden(canon) || is_self_path(canon))
        return;
    const std::wstring key = lower_ascii(canon);
    if (seen.count(key))
        return;
    if (!allow_parent_of_existing) {
        for (const std::wstring& existing : snap.dirs) {
            if (path_is_within(existing, canon))
                return;
        }
    }
    seen.insert(key);
    snap.dirs.push_back(canon);
}

void add_trace_reg(TraceSnapshot& snap, std::unordered_set<std::wstring>& seen, const std::wstring& raw)
{
    const std::wstring norm = normalize_reg_key(raw);
    if (norm.empty() || leftover_reg_forbidden(norm) || is_self_reg(norm) || !reg_key_exists(norm))
        return;
    if (seen.insert(lower_ascii(norm)).second)
        snap.regs.push_back(norm);
}

void add_trace_shortcut(TraceSnapshot& snap, std::unordered_set<std::wstring>& seen,
                        const std::wstring& raw)
{
    const std::wstring canon = canonicalize_path(raw);
    if (canon.empty() || !file_exists(canon) || leftover_path_forbidden(canon) || is_self_path(canon))
        return;
    if (seen.insert(lower_ascii(canon)).second)
        snap.shortcuts.push_back(canon);
}

// --------------------------------------------------------- command launch

void split_command_line(const std::wstring& command, std::wstring& exe, std::wstring& args)
{
    exe.clear();
    args.clear();
    const std::wstring s = trim_ws(command);
    if (s.empty())
        return;
    if (s[0] == L'"') {
        const size_t end = s.find(L'"', 1);
        if (end == std::wstring::npos) {
            exe = trim_ws(s.substr(1));
            return;
        }
        exe = s.substr(1, end - 1);
        args = trim_ws(s.substr(end + 1));
        return;
    }
    const std::wstring low = lower_ascii(s);
    const size_t exe_pos = low.find(L".exe");
    if (exe_pos != std::wstring::npos) {
        const size_t end = exe_pos + 4;
        if (end == s.size() || s[end] == L' ' || s[end] == L'\t') {
            exe = s.substr(0, end);
            args = end < s.size() ? trim_ws(s.substr(end)) : std::wstring();
            return;
        }
    }
    const size_t sp = s.find_first_of(L" \t");
    if (sp == std::wstring::npos) {
        exe = s;
        return;
    }
    exe = s.substr(0, sp);
    args = trim_ws(s.substr(sp + 1));
}

std::wstring resolve_executable(const std::wstring& exe_in)
{
    std::wstring exe = trim_quotes(expand_env_vars(trim_ws(exe_in)));
    if (exe.empty())
        return std::wstring();
    if (is_absolute_path(exe)) {
        const std::wstring canon = canonicalize_path(exe);
        return (canon.empty() || !file_exists(canon)) ? exe : canon;
    }
    wchar_t buf[32768] = {};
    const DWORD n = SearchPathW(nullptr, exe.c_str(), L".exe", 32768, buf, nullptr);
    if (n > 0 && n < 32768) {
        const std::wstring found = canonicalize_path(std::wstring(buf, n));
        if (!found.empty() && file_exists(found))
            return found;
    }
    const std::wstring sys32 = path_join(windows_dir(), L"System32");
    if (!sys32.empty()) {
        const std::wstring candidates[] = {path_join(sys32, exe), path_join(sys32, exe + L".exe")};
        for (const std::wstring& candidate : candidates) {
            if (file_exists(candidate))
                return canonicalize_path(candidate);
        }
    }
    return exe;
}

bool run_elevated(const std::wstring& exe, const std::wstring& args, std::wstring& error)
{
    SHELLEXECUTEINFOW sei{};
    sei.cbSize = sizeof(sei);
    sei.fMask = SEE_MASK_NOCLOSEPROCESS;
    sei.lpVerb = L"runas";
    sei.lpFile = exe.c_str();
    sei.lpParameters = args.empty() ? nullptr : args.c_str();
    sei.nShow = SW_SHOWNORMAL;
    if (!ShellExecuteExW(&sei)) {
        error = format_win_error(GetLastError()) + L": " + exe;
        return false;
    }
    if (sei.hProcess) {
        WaitForSingleObject(sei.hProcess, INFINITE);
        CloseHandle(sei.hProcess);
    }
    return true;
}

// ----------------------------------------------------- permanent deletion

bool delete_tree_no_follow(const std::wstring& path, int depth, std::wstring& error)
{
    if (depth > kMaxDeleteDepth) {
        if (error.empty())
            error = L"Directory nesting too deep: " + path;
        return false;
    }
    const std::wstring long_path = to_long_path(path);
    const DWORD attrs = GetFileAttributesW(long_path.c_str());
    if (attrs == INVALID_FILE_ATTRIBUTES) {
        const DWORD e = GetLastError();
        if (e == ERROR_FILE_NOT_FOUND || e == ERROR_PATH_NOT_FOUND)
            return true;
        if (error.empty())
            error = format_win_error(e) + L": " + path;
        return false;
    }
    if ((attrs & FILE_ATTRIBUTE_DIRECTORY) == 0)
        return fs_delete_file(path, error);
    if ((attrs & FILE_ATTRIBUTE_REPARSE_POINT) != 0)
        return fs_remove_empty_dir(path, error);

    const std::wstring spec = path_join(path, L"*");
    WIN32_FIND_DATAW fd{};
    HANDLE h = FindFirstFileW(to_long_path(spec).c_str(), &fd);
    bool ok = true;
    if (h != INVALID_HANDLE_VALUE) {
        std::vector<std::wstring> children;
        do {
            if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0)
                continue;
            children.push_back(fd.cFileName);
        } while (FindNextFileW(h, &fd));
        FindClose(h);
        for (const std::wstring& name : children) {
            std::wstring child_error;
            if (!delete_tree_no_follow(path_join(path, name), depth + 1, child_error)) {
                ok = false;
                if (error.empty())
                    error = child_error;
            }
        }
    }
    std::wstring dir_error;
    if (!fs_remove_empty_dir(path, dir_error)) {
        ok = false;
        if (error.empty())
            error = dir_error;
    }
    return ok;
}

} // namespace

std::vector<InstalledProgram> enumerate_installed_programs()
{
    std::vector<InstalledProgram> programs;
    struct Root {
        const wchar_t* path;
        bool machine;
    };
    const Root roots[] = {
        {L"HKCU\\Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall", false},
        {L"HKLM\\Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall", true},
        {L"HKLM\\Software\\WOW6432Node\\Microsoft\\Windows\\CurrentVersion\\Uninstall", true},
    };
    for (const Root& root : roots) {
        std::vector<std::wstring> subkeys;
        if (!reg_enum_subkeys(root.path, subkeys))
            continue;
        for (const std::wstring& sub : subkeys) {
            const std::wstring key = path_join(root.path, sub);
            InstalledProgram program;
            program.reg_key = key;
            program.id = key;
            program.requires_admin = root.machine;

            if (!reg_read_string(key, L"DisplayName", program.display_name))
                continue;
            program.display_name = trim_ws(program.display_name);
            if (program.display_name.empty())
                continue;
            {
                std::wstring v;
                if (reg_read_string(key, L"Publisher", v))
                    program.publisher = trim_ws(v);
            }
            {
                std::wstring v;
                if (reg_read_string(key, L"DisplayVersion", v))
                    program.version = trim_ws(v);
            }
            {
                std::wstring v;
                if (reg_read_string(key, L"InstallLocation", v)) {
                    const std::wstring trimmed = trim_quotes(v);
                    if (!trimmed.empty()) {
                        std::wstring expanded = expand_env_vars(trimmed);
                        std::wstring canon = canonicalize_path(expanded);
                        program.install_location = canon.empty() ? expanded : canon;
                    }
                }
            }
            reg_read_string(key, L"UninstallString", program.uninstall_string);
            program.uninstall_string = trim_ws(program.uninstall_string);
            reg_read_string(key, L"QuietUninstallString", program.quiet_uninstall_string);
            program.quiet_uninstall_string = trim_ws(program.quiet_uninstall_string);
            if (reg_read_string(key, L"DisplayIcon", program.display_icon))
                program.display_icon = trim_ws(program.display_icon);
            if (reg_read_string(key, L"InstallDate", program.install_date))
                program.install_date = trim_ws(program.install_date);

            DWORD value = 0;
            if (reg_read_dword(key, L"EstimatedSize", value))
                program.estimated_size_kb = value;
            if (reg_read_dword(key, L"SystemComponent", value))
                program.system_component = value == 1;
            if (reg_read_dword(key, L"WindowsInstaller", value) && value == 1)
                program.is_msi = true;
            const std::wstring low_uninstall = lower_ascii(program.uninstall_string);
            const std::wstring low_quiet = lower_ascii(program.quiet_uninstall_string);
            if (low_uninstall.find(L"msiexec") != std::wstring::npos ||
                low_quiet.find(L"msiexec") != std::wstring::npos)
                program.is_msi = true;
            program.has_uninstaller = !program.uninstall_string.empty() ||
                                      !program.quiet_uninstall_string.empty();

            if (!uninstall_program_is_listable(program))
                continue;
            programs.push_back(program);
        }
    }
    std::sort(programs.begin(), programs.end(), [](const InstalledProgram& a, const InstalledProgram& b) {
        const int cmp = _wcsicmp(a.display_name.c_str(), b.display_name.c_str());
        if (cmp != 0)
            return cmp < 0;
        return _wcsicmp(a.reg_key.c_str(), b.reg_key.c_str()) < 0;
    });
    return programs;
}

bool run_program_uninstaller(const InstalledProgram& program, std::wstring& error)
{
    error.clear();
    const std::wstring command = trim_ws(expand_env_vars(normalize_uninstall_command(program)));
    if (command.empty()) {
        error = L"No uninstall command";
        return false;
    }
    std::wstring exe_in;
    std::wstring args;
    split_command_line(command, exe_in, args);
    if (exe_in.empty()) {
        error = L"No uninstall command";
        return false;
    }
    const std::wstring resolved = resolve_executable(exe_in);
    const bool elevated = is_user_elevated();

    if (program.requires_admin && !elevated)
        return run_elevated(resolved.empty() ? exe_in : resolved, args, error);

    const std::wstring exe_for_cmd = resolved.empty() ? exe_in : resolved;
    std::wstring cmdline = L"\"" + exe_for_cmd + L"\"";
    if (!args.empty())
        cmdline += L" " + args;
    std::vector<wchar_t> mutable_cmd(cmdline.begin(), cmdline.end());
    mutable_cmd.push_back(L'\0');

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    const std::wstring work_dir = resolved.empty() ? std::wstring() : path_parent(resolved);
    const BOOL ok = CreateProcessW(resolved.empty() ? nullptr : resolved.c_str(), mutable_cmd.data(),
                                   nullptr, nullptr, FALSE, 0, nullptr,
                                   work_dir.empty() ? nullptr : work_dir.c_str(), &si, &pi);
    if (!ok) {
        const DWORD err = GetLastError();
        if (err == ERROR_ELEVATION_REQUIRED || (program.requires_admin && !elevated))
            return run_elevated(exe_for_cmd, args, error);
        error = format_win_error(err) + L": " + exe_for_cmd;
        return false;
    }
    WaitForSingleObject(pi.hProcess, INFINITE);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    return true;
}

TraceSnapshot capture_trace_snapshot(const InstalledProgram& program)
{
    TraceSnapshot snap;
    snap.program_id = program.id;
    snap.display_name = program.display_name;
    snap.publisher = program.publisher;

    const std::vector<std::wstring> tokens = uninstall_name_tokens(program);
    std::unordered_set<std::wstring> seen_dirs;
    std::unordered_set<std::wstring> seen_regs;
    std::unordered_set<std::wstring> seen_shortcuts;

    if (!program.install_location.empty()) {
        add_trace_dir(snap, seen_dirs, program.install_location, false);
    } else if (!program.display_icon.empty()) {
        const std::wstring icon_path = parse_icon_path(program.display_icon);
        if (!icon_path.empty() && file_exists(icon_path)) {
            std::wstring dir = path_is_directory(icon_path) ? icon_path : path_parent(icon_path);
            if (!dir.empty() && icon_parent_is_plausible(dir))
                add_trace_dir(snap, seen_dirs, dir, false);
        }
    }

    const std::vector<RootDir> roots = candidate_roots();
    for (const RootDir& root : roots) {
        const std::vector<std::wstring> matches = matching_subdirs(root, tokens, kMaxMatchesPerRoot);
        for (const std::wstring& match : matches) {
            const size_t before = snap.dirs.size();
            add_trace_dir(snap, seen_dirs, match, false);
            if (snap.dirs.size() > before)
                snap.guessed_dirs.push_back(snap.dirs.back());
        }
    }

    if (!program.reg_key.empty())
        add_trace_reg(snap, seen_regs, program.reg_key);
    const std::vector<std::wstring> reg_matches = matching_reg_keys(tokens, kMaxRegistryHeuristicKeys);
    for (const std::wstring& key : reg_matches) {
        if (snap.regs.size() >= kMaxRegistryHeuristicKeys + 1)
            break;
        const size_t before = snap.regs.size();
        add_trace_reg(snap, seen_regs, key);
        if (snap.regs.size() > before)
            snap.guessed_regs.push_back(snap.regs.back());
    }

    const std::vector<std::wstring> shortcuts = matching_shortcuts(tokens);
    for (const std::wstring& shortcut : shortcuts) {
        const size_t before = snap.shortcuts.size();
        add_trace_shortcut(snap, seen_shortcuts, shortcut);
        if (snap.shortcuts.size() > before)
            snap.guessed_shortcuts.push_back(snap.shortcuts.back());
    }

    return snap;
}

LeftoverScanResult scan_leftovers(const InstalledProgram& program, const TraceSnapshot& snapshot)
{
    LeftoverScanResult result;
    const std::vector<std::wstring> tokens = uninstall_name_tokens(program);
    const bool elevated = is_user_elevated();
    std::unordered_set<std::wstring> seen;

    auto add_item = [&](LeftoverItem::Kind kind, const std::wstring& raw_path, unsigned long long bytes,
                        bool requires_admin, bool selected = true) {
        if (result.items.size() >= kMaxLeftoverItems)
            return;
        std::wstring path = raw_path;
        if (kind != LeftoverItem::Kind::RegKey)
            path = canonicalize_path(raw_path);
        else
            path = normalize_reg_key(raw_path);
        if (path.empty())
            return;
        if (kind == LeftoverItem::Kind::RegKey) {
            if (leftover_reg_forbidden(path) || is_self_reg(path))
                return;
        } else {
            if (leftover_path_forbidden(path) || is_self_path(path))
                return;
        }
        const std::wstring key = lower_ascii(path);
        if (!seen.insert(key).second)
            return;
        LeftoverItem item;
        item.kind = kind;
        item.path = path;
        item.value.clear();
        item.bytes = kind == LeftoverItem::Kind::RegKey ? 0 : bytes;
        item.selected = selected;
        item.requires_admin = requires_admin;
        result.items.push_back(item);
        result.bytes += item.bytes;
    };

    // 1. Snapshot entries still present after the uninstall. Entries that came
    // from name heuristics start unchecked; only exact uninstall-entry targets
    // (install location, uninstall key, shortcuts captured from the entry) are
    // preselected.
    auto is_guessed = [](const std::wstring& path, const std::vector<std::wstring>& guesses) {
        for (const std::wstring& g : guesses) {
            if (_wcsicmp(g.c_str(), path.c_str()) == 0)
                return true;
        }
        return false;
    };
    for (const std::wstring& raw : snapshot.dirs) {
        const std::wstring dir = canonicalize_path(raw);
        if (dir.empty() || !dir_exists(dir))
            continue;
        const unsigned long long bytes = fs_dir_size(dir);
        add_item(LeftoverItem::Kind::Dir, dir, bytes, under_machine_directory(dir),
                 !is_guessed(raw, snapshot.guessed_dirs));
    }
    for (const std::wstring& raw : snapshot.files) {
        const std::wstring file = canonicalize_path(raw);
        if (file.empty() || !file_exists(file) || path_is_directory(file))
            continue;
        add_item(LeftoverItem::Kind::File, file, file_size(file), under_machine_directory(file));
    }
    for (const std::wstring& raw : snapshot.shortcuts) {
        const std::wstring shortcut = canonicalize_path(raw);
        if (shortcut.empty() || !file_exists(shortcut) || path_is_directory(shortcut))
            continue;
        add_item(LeftoverItem::Kind::Shortcut, shortcut, file_size(shortcut),
                 under_machine_directory(shortcut), !is_guessed(raw, snapshot.guessed_shortcuts));
    }
    for (const std::wstring& raw : snapshot.regs) {
        const std::wstring key = normalize_reg_key(raw);
        if (key.empty() || !reg_key_exists(key))
            continue;
        add_item(LeftoverItem::Kind::RegKey, key, 0, starts_with_ci(key, L"HKLM\\"),
                 !is_guessed(raw, snapshot.guessed_regs));
    }

    // 2. Heuristic findings (also covers standalone scans with an empty snapshot).
    const std::vector<RootDir> roots = candidate_roots();
    for (const RootDir& root : roots) {
        if (result.items.size() >= kMaxLeftoverItems)
            break;
        const std::vector<std::wstring> matches = matching_subdirs(root, tokens, kMaxMatchesPerRoot);
        for (const std::wstring& dir : matches) {
            if (result.items.size() >= kMaxLeftoverItems)
                break;
            if (!dir_exists(dir))
                continue;
            // Name-based guesses start unchecked: the user opts in explicitly.
            add_item(LeftoverItem::Kind::Dir, dir, fs_dir_size(dir), under_machine_directory(dir), false);
        }
    }

    const std::vector<std::wstring> reg_matches = matching_reg_keys(tokens, kMaxRegistryHeuristicKeys);
    for (const std::wstring& key : reg_matches) {
        if (result.items.size() >= kMaxLeftoverItems)
            break;
        if (!reg_key_exists(key))
            continue;
        add_item(LeftoverItem::Kind::RegKey, key, 0, starts_with_ci(key, L"HKLM\\"), false);
    }

    const std::vector<std::wstring> shortcuts = matching_shortcuts(tokens);
    for (const std::wstring& shortcut : shortcuts) {
        if (result.items.size() >= kMaxLeftoverItems)
            break;
        if (!file_exists(shortcut) || path_is_directory(shortcut))
            continue;
        add_item(LeftoverItem::Kind::Shortcut, shortcut, file_size(shortcut),
                 under_machine_directory(shortcut), false);
    }

    // 3. Sort: file-like items by size desc then path; registry keys last by path.
    auto kind_rank = [](LeftoverItem::Kind kind) {
        return kind == LeftoverItem::Kind::RegKey ? 1 : 0;
    };
    std::stable_sort(result.items.begin(), result.items.end(),
                     [&](const LeftoverItem& a, const LeftoverItem& b) {
                         const int ra = kind_rank(a.kind);
                         const int rb = kind_rank(b.kind);
                         if (ra != rb)
                             return ra < rb;
                         if (ra == 0 && a.bytes != b.bytes)
                             return a.bytes > b.bytes;
                         return _wcsicmp(a.path.c_str(), b.path.c_str()) < 0;
                     });

    result.bytes = 0;
    for (const LeftoverItem& item : result.items) {
        if (item.kind != LeftoverItem::Kind::RegKey)
            result.bytes += item.bytes;
    }
    (void)elevated;
    return result;
}

CleanReport remove_leftovers(const std::vector<LeftoverItem>& items, bool recycle_files,
                             const std::wstring& backup_dir, const std::wstring& mode)
{
    CleanReport report;
    SYSTEMTIME now{};
    GetLocalTime(&now);
    wchar_t ts[48] = {};
    swprintf(ts, 48, L"%04d-%02d-%02d %02d:%02d:%02d", static_cast<int>(now.wYear),
             static_cast<int>(now.wMonth), static_cast<int>(now.wDay), static_cast<int>(now.wHour),
             static_cast<int>(now.wMinute), static_cast<int>(now.wSecond));
    report.timestamp = ts;
    report.mode = mode;
    const long long start_ms = now_monotonic_ms();

    const bool elevated = is_user_elevated();

    struct FileSelection {
        const LeftoverItem* item;
        std::wstring path;
    };
    std::vector<FileSelection> file_items;
    for (const LeftoverItem& item : items) {
        if (!item.selected || item.kind == LeftoverItem::Kind::RegKey)
            continue;
        file_items.push_back({&item, item.path});
    }

    unsigned long long bytes_total = 0;
    size_t cleaned = 0;
    size_t skipped = 0;
    size_t failed = 0;

    if (!file_items.empty()) {
        std::vector<FileSelection> removable;
        for (const FileSelection& fs : file_items) {
            const std::wstring canon = canonicalize_path(fs.path);
            if (canon.empty() || leftover_path_forbidden(canon) || is_self_path(canon)) {
                ++skipped;
                continue;
            }
            if (lc_dev_mode()) {
                if (!lc_dev_root_resolved() || path_has_reparse_segment(canon) ||
                    !path_is_within(canon, lc_dev_root())) {
                    ++skipped;
                    continue;
                }
            }
            const bool admin_needed = fs.item->requires_admin || under_machine_directory(canon);
            if (admin_needed && !elevated) {
                ++skipped;
                continue;
            }
            removable.push_back({fs.item, canon});
        }

        if (!removable.empty()) {
            if (recycle_files) {
                std::vector<std::wstring> paths;
                paths.reserve(removable.size());
                for (const FileSelection& fs : removable)
                    paths.push_back(fs.path);
                std::wstring recycle_error;
                // Measure sizes before the shell moves the items away.
                for (const FileSelection& fs : removable) {
                    if (fs.item->kind != LeftoverItem::Kind::RegKey)
                        bytes_total += fs.item->bytes ? fs.item->bytes
                                                      : (path_is_directory(fs.path) ? fs_dir_size(fs.path)
                                                                                    : file_size(fs.path));
                }
                const size_t processed = fs_recycle_paths(nullptr, paths, recycle_error);
                const size_t success = std::min(processed, paths.size());
                cleaned += success;
                failed += paths.size() - success;
                (void)recycle_error;
            } else {
                for (const FileSelection& fs : removable) {
                    std::wstring error;
                    bool ok = false;
                    if (fs.item->kind == LeftoverItem::Kind::Dir)
                        ok = delete_tree_no_follow(fs.path, 0, error);
                    else
                        ok = fs_delete_file(fs.path, error);
                    if (ok) {
                        ++cleaned;
                        bytes_total += fs.item->bytes;
                    } else {
                        ++failed;
                    }
                }
            }
        }
    }

    for (const LeftoverItem& item : items) {
        if (!item.selected || item.kind != LeftoverItem::Kind::RegKey)
            continue;
        if (lc_dev_mode()) {
            ++skipped;
            continue;
        }
        const std::wstring key = normalize_reg_key(item.path);
        if (key.empty() || leftover_reg_forbidden(key) || is_self_reg(key)) {
            ++skipped;
            continue;
        }
        const bool admin_needed =
            item.requires_admin || starts_with_ci(key, L"HKLM\\");
        if (admin_needed && !elevated) {
            ++skipped;
            continue;
        }
        if (!reg_key_exists(key)) {
            ++cleaned;
            continue;
        }
        if (!backup_dir.empty()) {
            std::wstring export_error;
            const std::wstring backup = reg_backup_export_key(
                key, backup_dir, L"leftover-" + sanitize_stem(last_key_component(key)), export_error);
            if (backup.empty()) {
                ++skipped;
                continue;
            }
        }
        if (reg_delete_key_tree(key))
            ++cleaned;
        else
            ++failed;
    }

    CleanReportRule rule;
    rule.rule_id = L"leftovers";
    rule.name = L"Leftovers";
    rule.bytes = bytes_total;
    rule.cleaned = cleaned;
    rule.skipped = skipped;
    rule.failed = failed;
    report.rules.push_back(rule);
    report.bytes = bytes_total;
    report.cleaned = cleaned;
    report.skipped = skipped;
    report.failed = failed;
    report.elapsed_ms = now_monotonic_ms() - start_ms;
    return report;
}
