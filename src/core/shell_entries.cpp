#include "shell_entries.h"

#include <algorithm>
#include <map>

std::wstring shell_ascii_lower(const std::wstring& text)
{
    std::wstring out = text;
    for (wchar_t& c : out) {
        if (c >= L'A' && c <= L'Z')
            c = static_cast<wchar_t>(c - L'A' + L'a');
    }
    return out;
}

std::wstring shell_normalize_path(const std::wstring& path)
{
    std::wstring s = path;
    while (!s.empty() && (s.front() == L' ' || s.front() == L'"'))
        s.erase(s.begin());
    while (!s.empty() && (s.back() == L' ' || s.back() == L'"'))
        s.pop_back();
    for (wchar_t& c : s) {
        if (c == L'/')
            c = L'\\';
    }
    return shell_ascii_lower(s);
}

std::wstring shell_canonical_clsid(const std::wstring& raw)
{
    std::wstring s;
    for (wchar_t c : raw) {
        if (c == L' ' || c == L'\t' || c == L'"')
            continue;
        s.push_back(c);
    }
    if (s.empty())
        return s;
    if (s.front() != L'{')
        s.insert(s.begin(), L'{');
    if (s.back() != L'}')
        s.push_back(L'}');
    for (wchar_t& c : s) {
        if (c >= L'a' && c <= L'z')
            c = static_cast<wchar_t>(c - L'a' + L'A');
    }
    return s;
}

bool shell_path_is_windows_builtin(const std::wstring& path, const std::wstring& windows_dir)
{
    const std::wstring p = shell_normalize_path(path);
    if (p.empty())
        return true;
    const std::wstring win = shell_normalize_path(windows_dir);
    if (!win.empty() && p.rfind(win + L"\\", 0) == 0)
        return true;
    if (p.find(L"\\windowsapps\\") != std::wstring::npos)
        return true;
    return false;
}

std::wstring shell_scope_label(const std::wstring& class_key)
{
    if (class_key == L"*")
        return L"Files (*)";
    if (class_key == L"AllFilesystemObjects")
        return L"All filesystem objects";
    if (class_key == L"Directory")
        return L"Folder";
    if (class_key == L"Directory\\Background")
        return L"Folder background";
    if (class_key == L"Folder")
        return L"Folder (legacy)";
    if (class_key == L"Drive")
        return L"Drive";
    if (class_key == L"Desktop")
        return L"Desktop";
    if (class_key == L"LibraryFolder")
        return L"Library folder";
    if (!class_key.empty() && class_key.front() == L'.')
        return class_key;
    return class_key;
}

bool shell_entry_matches_search(const ShellEntry& entry, const std::wstring& query)
{
    const std::wstring q = shell_ascii_lower(query);
    if (q.empty())
        return true;
    const std::wstring hay = shell_ascii_lower(entry.program_name + L"\n" + entry.entry_name + L"\n" +
                                               entry.scope + L"\n" + entry.command + L"\n" +
                                               entry.program_exe + L"\n" + entry.class_key + L"\n" +
                                               entry.verb + L"\n" + entry.clsid);
    // Every whitespace-separated token must match (AND search).
    size_t i = 0;
    while (i < q.size()) {
        while (i < q.size() && (q[i] == L' ' || q[i] == L'\t'))
            ++i;
        size_t j = i;
        while (j < q.size() && q[j] != L' ' && q[j] != L'\t')
            ++j;
        if (j > i) {
            const std::wstring token = q.substr(i, j - i);
            if (hay.find(token) == std::wstring::npos)
                return false;
        }
        i = j;
    }
    return true;
}

int ShellProgramGroup::toggle_state() const
{
    if (total_count <= 0)
        return 0;
    if (enabled_count >= total_count)
        return 1;
    if (enabled_count <= 0)
        return 0;
    return 2;
}

namespace {

bool group_less(const ShellProgramGroup& a, const ShellProgramGroup& b)
{
    if (a.windows_builtin != b.windows_builtin)
        return !a.windows_builtin; // third-party first
    const int c = _wcsicmp(a.program_name.c_str(), b.program_name.c_str());
    if (c != 0)
        return c < 0;
    const int e = _wcsicmp(a.program_exe.c_str(), b.program_exe.c_str());
    if (e != 0)
        return e < 0;
    return a.program_name < b.program_name;
}

int kind_order(ShellEntryKind kind)
{
    return kind == ShellEntryKind::ContextMenu ? 0 : 1;
}

bool entry_less(const ShellEntry& a, const ShellEntry& b)
{
    const int c = _wcsicmp(a.scope.c_str(), b.scope.c_str());
    if (c != 0)
        return c < 0;
    const int k = kind_order(a.kind) - kind_order(b.kind);
    if (k != 0)
        return k < 0;
    const int n = _wcsicmp(a.entry_name.c_str(), b.entry_name.c_str());
    if (n != 0)
        return n < 0;
    return a.id < b.id;
}

// Owning-program identity: all Windows built-ins share one "Windows" group;
// a COM DLL and the program exe in the same install directory share a group
// (e.g. 7-Zip's handler DLL + shell verbs), otherwise fall back to the
// normalized path or program name.
std::wstring program_group_key(const ShellEntry& e)
{
    if (e.windows_builtin)
        return L"windows";
    if (!e.program_exe.empty()) {
        const size_t slash = e.program_exe.find_last_of(L'\\');
        if (slash != std::wstring::npos && slash > 0)
            return L"dir:" + e.program_exe.substr(0, slash);
        return L"x:" + e.program_exe;
    }
    return L"n:" + shell_ascii_lower(e.program_name);
}

} // namespace

ShellFilterResult shell_filter_entries(const std::vector<ShellEntry>& entries,
                                       const std::wstring& query, int filter)
{
    ShellFilterResult out;
    for (const ShellEntry& e : entries) {
        ++out.total;
        if (e.enabled)
            ++out.enabled;
        else
            ++out.disabled;
    }
    // Group key: owning-program identity (see program_group_key).
    std::map<std::wstring, ShellProgramGroup> groups;
    for (const ShellEntry& e : entries) {
        const std::wstring key = program_group_key(e);
        ShellProgramGroup& g = groups[key];
        if (g.all_entries.empty()) {
            g.program_name = e.program_name;
            g.program_exe = e.program_exe;
            g.windows_builtin = e.windows_builtin;
        }
        g.all_entries.push_back(e);
        ++g.total_count;
        if (e.enabled)
            ++g.enabled_count;
        const bool state_ok = (filter == 0) || (filter == 1 && e.enabled) ||
                              (filter == 2 && !e.enabled);
        if (state_ok && shell_entry_matches_search(e, query))
            g.entries.push_back(e);
    }
    for (auto& kv : groups) {
        ShellProgramGroup& g = kv.second;
        if (g.entries.empty())
            continue;
        std::sort(g.all_entries.begin(), g.all_entries.end(), entry_less);
        std::sort(g.entries.begin(), g.entries.end(), entry_less);
        out.groups.push_back(std::move(g));
    }
    std::sort(out.groups.begin(), out.groups.end(), group_less);
    return out;
}

std::vector<std::wstring> shell_program_toggle_ids(const ShellProgramGroup& group, bool& enable_out)
{
    std::vector<std::wstring> ids;
    bool any_enabled = false;
    for (const ShellEntry& e : group.all_entries) {
        if (e.enabled && e.can_toggle) {
            any_enabled = true;
            break;
        }
    }
    // Mixed or all-on -> turn off currently enabled entries; all-off -> turn on.
    enable_out = !any_enabled;
    for (const ShellEntry& e : group.all_entries) {
        if (!e.can_toggle)
            continue;
        if (enable_out ? !e.enabled : e.enabled)
            ids.push_back(e.id);
    }
    return ids;
}

std::vector<std::wstring> shell_restore_all_ids(const std::vector<ShellEntry>& entries)
{
    std::vector<std::wstring> ids;
    for (const ShellEntry& e : entries) {
        if (!e.enabled && e.can_toggle)
            ids.push_back(e.id);
    }
    return ids;
}

const ShellEntry* shell_find_entry(const std::vector<ShellEntry>& entries, const std::wstring& id)
{
    for (const ShellEntry& e : entries) {
        if (e.id == id)
            return &e;
    }
    return nullptr;
}
