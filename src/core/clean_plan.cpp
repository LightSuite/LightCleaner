#include "clean_plan.h"

#include "env_expand.h"
#include "../platform/util.h"

#include <cwchar>
#include <vector>

namespace {

bool is_drive_abs(const std::wstring& p)
{
    if (p.size() < 3)
        return false;
    wchar_t d = p[0];
    bool alpha = (d >= L'A' && d <= L'Z') || (d >= L'a' && d <= L'z');
    return alpha && p[1] == L':' && p[2] == L'\\';
}

bool is_unc_path(const std::wstring& p)
{
    return p.size() >= 3 && p[0] == L'\\' && p[1] == L'\\';
}

bool is_abs_path(const std::wstring& p)
{
    if (is_drive_abs(p))
        return true;
    if (is_unc_path(p)) {
        // UNC needs at least \\server\share
        std::vector<std::wstring> comps = path_components(p);
        return comps.size() >= 2;
    }
    return false;
}

// Splits a registry path into a canonical hive token and subkey components.
bool split_reg_hive(const std::wstring& key_path, std::wstring& hive, std::vector<std::wstring>& comps)
{
    std::wstring t = trim_ws(key_path);
    if (t.empty())
        return false;
    size_t bar = t.find(L'\\');
    std::wstring head = to_lower_ascii(trim_ws(bar == std::wstring::npos ? t : t.substr(0, bar)));
    std::wstring rest = bar == std::wstring::npos ? std::wstring() : t.substr(bar + 1);

    if (head == L"hkcu" || head == L"hkey_current_user")
        hive = L"HKCU";
    else if (head == L"hklm" || head == L"hkey_local_machine")
        hive = L"HKLM";
    else if (head == L"hkcr" || head == L"hkey_classes_root")
        hive = L"HKCR";
    else if (head == L"hku" || head == L"hkey_users")
        hive = L"HKU";
    else if (head == L"hkcc" || head == L"hkey_current_config")
        hive = L"HKCC";
    else
        return false;

    comps.clear();
    size_t start = 0;
    while (start < rest.size()) {
        size_t pos = rest.find(L'\\', start);
        if (pos == std::wstring::npos)
            pos = rest.size();
        std::wstring comp = trim_ws(rest.substr(start, pos - start));
        if (!comp.empty())
            comps.push_back(comp);
        start = pos + 1;
    }
    return true;
}

std::wstring add_root_from_expr(const wchar_t* expr)
{
    std::wstring expanded = expand_env_vars(expr);
    if (expanded.empty() || expanded.find(L'%') != std::wstring::npos)
        return std::wstring();
    std::wstring canonical = canonicalize_path(expanded);
    if (!is_abs_path(canonical))
        return std::wstring();
    return to_lower_ascii(canonical);
}

const std::vector<std::wstring>& protected_roots()
{
    static const std::vector<std::wstring> roots = [] {
        std::vector<std::wstring> out;
        const wchar_t* env_roots[] = {
            L"%WinDir%",
            L"%SystemDrive%\\Windows",
            L"%USERPROFILE%",
            L"%APPDATA%",
            L"%LOCALAPPDATA%",
            L"%ProgramData%",
            L"%ProgramFiles%",
            L"%ProgramFiles(x86)%",
            L"%ProgramW6432%",
            L"%PUBLIC%",
            L"%PUBLIC%\\Desktop",
            L"%SystemDrive%\\Users\\Public",
            L"%SystemDrive%\\Users",
            L"%OneDrive%",
        };
        for (const wchar_t* expr : env_roots) {
            std::wstring r = add_root_from_expr(expr);
            if (!r.empty())
                out.push_back(r);
        }
        const wchar_t* known[] = {
            L"%USERPROFILE%\\Desktop",
            L"%USERPROFILE%\\Documents",
            L"%USERPROFILE%\\Downloads",
            L"%USERPROFILE%\\Pictures",
            L"%USERPROFILE%\\Music",
            L"%USERPROFILE%\\Videos",
            L"%USERPROFILE%\\Favorites",
            L"%USERPROFILE%\\Contacts",
            L"%USERPROFILE%\\Links",
            L"%USERPROFILE%\\Searches",
            L"%USERPROFILE%\\Saved Games",
            L"%USERPROFILE%\\OneDrive",
        };
        for (const wchar_t* expr : known) {
            std::wstring r = add_root_from_expr(expr);
            if (!r.empty())
                out.push_back(r);
        }
        return out;
    }();
    return roots;
}

const std::vector<std::wstring>& admin_roots()
{
    static const std::vector<std::wstring> roots = [] {
        std::vector<std::wstring> out;
        const wchar_t* exprs[] = {
            L"%WinDir%",
            L"%ProgramFiles%",
            L"%ProgramFiles(x86)%",
            L"%ProgramW6432%",
            L"%ProgramData%",
            L"%SystemDrive%\\Users\\Default",
            L"%SystemDrive%\\Users\\Public",
            L"%PUBLIC%",
        };
        for (const wchar_t* expr : exprs) {
            std::wstring r = add_root_from_expr(expr);
            if (!r.empty())
                out.push_back(r);
        }
        return out;
    }();
    return roots;
}

int depth_below_root(const std::wstring& canonical, bool& unc)
{
    unc = is_unc_path(canonical);
    std::vector<std::wstring> comps = path_components(canonical);
    if (unc) {
        if (comps.size() <= 2)
            return 0;
        return static_cast<int>(comps.size()) - 2;
    }
    if (comps.size() <= 1)
        return 0;
    return static_cast<int>(comps.size()) - 1;
}

std::wstring replace_wildcards(const std::wstring& text)
{
    std::wstring out = text;
    for (wchar_t& ch : out) {
        if (ch == L'*' || ch == L'?')
            ch = L'x';
    }
    return out;
}

bool is_protected_shell_registry(const std::vector<std::wstring>& comps)
{
    // Live Explorer/Start Menu/Taskbar state and file associations. Deleting
    // these while the shell is running corrupts in-memory state (Explorer and
    // sihost can spin at 100% CPU) and loses UserChoice associations.
    std::wstring path;
    for (const std::wstring& comp : comps) {
        if (!path.empty())
            path.push_back(L'\\');
        path += to_lower_ascii(comp);
    }
    static const wchar_t* const kPrefixes[] = {
        L"software\\classes\\mime",
        L"software\\microsoft\\windows\\currentversion\\explorer\\fileexts",
        L"software\\microsoft\\windows\\currentversion\\explorer\\taskband",
        L"software\\microsoft\\windows\\currentversion\\explorer\\streams",
        L"software\\microsoft\\windows\\currentversion\\explorer\\startpage",
        L"software\\microsoft\\windows\\currentversion\\explorer\\startpage2",
        L"software\\microsoft\\windows\\currentversion\\ufh",
        L"software\\microsoft\\windows\\currentversion\\shell extensions\\cached",
        L"software\\classes\\local settings\\software\\microsoft\\windows\\shell\\bagmru",
        L"software\\classes\\local settings\\software\\microsoft\\windows\\shell\\bags",
        L"software\\classes\\wow6432node\\local settings\\software\\microsoft\\windows\\shell\\bagmru",
        L"software\\classes\\wow6432node\\local settings\\software\\microsoft\\windows\\shell\\bags",
        L"software\\microsoft\\windows\\shell\\bagmru",
        L"software\\microsoft\\windows\\shell\\bags",
        L"software\\microsoft\\windows\\shellnoroam\\bagmru",
        L"software\\microsoft\\windows\\shellnoroam\\bags",
    };
    for (const wchar_t* prefix : kPrefixes) {
        const size_t len = wcslen(prefix);
        if (path.size() == len && path == prefix)
            return true;
        if (path.size() > len && path[len] == L'\\' && path.compare(0, len, prefix) == 0)
            return true;
    }
    // Never delete per-user file-association classes (HKCU\Software\Classes\.ext).
    if (comps.size() >= 3 && to_lower_ascii(comps[0]) == L"software" &&
        to_lower_ascii(comps[1]) == L"classes" && !comps[2].empty() && comps[2][0] == L'.')
        return true;
    // Also protect the whole Explorer / Shell Extensions branches at the
    // CurrentVersion depth so a broad whole-key rule cannot wipe them.
    if (path == L"software\\microsoft\\windows\\currentversion\\explorer")
        return true;
    const wchar_t* shell_ext = L"software\\microsoft\\windows\\currentversion\\shell extensions";
    const size_t shell_ext_len = wcslen(shell_ext);
    if (path == shell_ext ||
        (path.size() > shell_ext_len && path[shell_ext_len] == L'\\' &&
         path.compare(0, shell_ext_len, shell_ext) == 0))
        return true;
    return false;
}

const std::vector<std::wstring>& protected_shell_file_subtrees()
{
    static const std::vector<std::wstring> roots = [] {
        std::vector<std::wstring> out;
        const wchar_t* exprs[] = {
            L"%LocalAppData%\\Packages\\MicrosoftWindows.Client.CBS_cw5n1h2txyewy\\LocalState\\EBWebview",
            L"%LocalAppData%\\Packages\\MicrosoftWindows.Client.CBS_cw5n1h2txyewy\\AppData",
            L"%LocalAppData%\\Packages\\Microsoft.Windows.ShellExperienceHost_cw5n1h2txyewy\\LocalCache",
        };
        for (const wchar_t* expr : exprs) {
            std::wstring r = add_root_from_expr(expr);
            if (!r.empty())
                out.push_back(r);
        }
        return out;
    }();
    return roots;
}

} // namespace

std::wstring delete_target_block_reason(const std::wstring& path, bool allow_shallow, bool allow_system)
{
    (void)allow_system; // system attribute handling lives in the scanner

    std::wstring trimmed = trim_ws(path);
    if (trimmed.empty())
        return L"empty path";

    std::wstring expanded = expand_env_vars(trimmed);
    std::wstring lower_expanded = to_lower_ascii(expanded);
    if (lower_expanded.rfind(L"\\\\.\\", 0) == 0 ||
        lower_expanded.rfind(L"\\\\?\\volume", 0) == 0 ||
        lower_expanded.rfind(L"\\\\?\\globalroot", 0) == 0)
        return L"device path is not allowed";

    std::wstring canonical = canonicalize_path(expanded);
    if (canonical.empty())
        return L"empty path";
    if (canonical.find(L'%') != std::wstring::npos)
        return L"unresolved environment variable";
    if (canonical.find(L'*') != std::wstring::npos || canonical.find(L'?') != std::wstring::npos)
        return L"wildcard in delete target";
    if (canonical.rfind(L"\\\\?\\", 0) == 0 || canonical.rfind(L"\\\\.\\", 0) == 0)
        return L"device path is not allowed";
    if (!is_abs_path(canonical))
        return L"path is not absolute";

    // DEV sandbox wall: every deletion target must resolve inside the injected
    // sandbox root. Fails closed when the root is missing; reparse segments
    // are never followed.
    if (lc_dev_mode()) {
        if (!lc_dev_root_resolved())
            return L"DEV sandbox root is not configured";
        if (path_has_reparse_segment(canonical))
            return L"reparse point in path is not allowed (DEV)";
        if (!path_is_within(canonical, lc_dev_root()))
            return L"path is outside the DEV sandbox root";
    }

    bool unc = false;
    int depth = depth_below_root(canonical, unc);
    if (depth <= 0)
        return unc ? L"network share root is protected" : L"drive root is protected";

    std::wstring lower = to_lower_ascii(canonical);
    if (!unc) {
        for (const std::wstring& root : protected_roots()) {
            if (lower == root)
                return L"protected system or user folder";
        }
        for (const std::wstring& root : protected_roots()) {
            if (path_is_within(root, canonical))
                return L"path contains a protected folder";
        }
        std::vector<std::wstring> comps = path_components(lower);
        if (comps.size() >= 2 && comps[1] == L"users") {
            if (comps.size() <= 3)
                return L"user profile folder is protected";
        }
        for (const std::wstring& subtree : protected_shell_file_subtrees()) {
            if (path_is_within(lower, subtree) || path_is_within(subtree, lower))
                return L"live Windows shell data is protected";
        }
    }

    int min_depth = allow_shallow ? 1 : 2;
    if (depth < min_depth)
        return L"path is too shallow";
    return std::wstring();
}

std::wstring registry_target_block_reason(const std::wstring& key_path)
{
    if (lc_dev_mode())
        return L"registry deletes are disabled in DEV mode";
    std::wstring trimmed = trim_ws(key_path);
    if (trimmed.empty())
        return L"empty registry path";
    std::wstring hive;
    std::vector<std::wstring> comps;
    if (!split_reg_hive(trimmed, hive, comps))
        return L"invalid registry hive";
    if (comps.empty())
        return L"registry hive root is protected";
    if (comps.size() < 2)
        return L"registry root key is protected";
    // Whole-tree deletes of broad shared branches at depth 2 are never safe
    // (HKCU\Software\Classes, HKLM\SOFTWARE\Microsoft, ...).
    if (comps.size() == 2 && to_lower_ascii(comps[0]) == L"software") {
        static const wchar_t* const kProtectedBranches[] = {
            L"classes", L"policies", L"microsoft", L"wow6432node", L"clients",
            L"registeredapplications", L"windows nt"};
        const std::wstring branch = to_lower_ascii(comps[1]);
        for (const wchar_t* blocked : kProtectedBranches) {
            if (branch == blocked)
                return L"protected registry branch";
        }
    }
    if (hive == L"HKCU" && is_protected_shell_registry(comps))
        return L"live Windows shell state is protected";
    return std::wstring();
}

std::vector<std::wstring> validate_rule_targets(const Rule& rule)
{
    std::vector<std::wstring> problems;
    for (const FileKey& fk : rule.file_keys) {
        std::wstring expanded = expand_env_vars(trim_ws(fk.dir));
        std::wstring canonical = replace_wildcards(canonicalize_path(expanded));
        std::wstring reason = delete_target_block_reason(canonical, rule.allow_shallow, rule.allow_system);
        if (!reason.empty()) {
            std::wstring label = fk.raw.empty() ? fk.dir : fk.raw;
            problems.push_back(label + L": " + reason);
        }
    }
    for (const RegKey& rk : rule.reg_keys) {
        std::wstring reason = registry_target_block_reason(rk.path);
        if (!reason.empty()) {
            std::wstring label = rk.raw.empty() ? rk.path : rk.raw;
            problems.push_back(label + L": " + reason);
        }
    }
    return problems;
}

bool path_requires_admin(const std::wstring& expanded_dir)
{
    if (expanded_dir.empty())
        return false;
    std::wstring dir = canonicalize_path(expanded_dir);
    if (dir.empty() || dir.find(L'%') != std::wstring::npos)
        return false;
    const std::vector<std::wstring>& roots = admin_roots();
    for (const std::wstring& root : roots) {
        if (path_is_within(dir, root))
            return true;
    }
    return false;
}

bool reg_path_requires_admin(const std::wstring& key_path)
{
    std::wstring hive;
    std::vector<std::wstring> comps;
    if (!split_reg_hive(key_path, hive, comps))
        return false;
    return hive != L"HKCU";
}

bool rule_requires_admin(const Rule& rule)
{
    for (const RegKey& rk : rule.reg_keys) {
        std::wstring hive;
        std::vector<std::wstring> comps;
        if (split_reg_hive(rk.path, hive, comps) &&
            (hive == L"HKLM" || hive == L"HKCR" || hive == L"HKU" || hive == L"HKCC"))
            return true;
    }
    const std::vector<std::wstring>& roots = admin_roots();
    for (const FileKey& fk : rule.file_keys) {
        std::wstring dir = canonicalize_path(expand_env_vars(fk.dir));
        if (dir.empty() || dir.find(L'%') != std::wstring::npos)
            continue;
        for (const std::wstring& root : roots) {
            if (path_is_within(dir, root))
                return true;
        }
    }
    return false;
}

std::wstring browser_process_for_rule(const Rule& rule)
{
    for (const FileKey& fk : rule.file_keys) {
        std::wstring dir = to_lower_ascii(canonicalize_path(expand_env_vars(fk.dir)));
        if (dir.find(L"google\\chrome") != std::wstring::npos)
            return L"chrome.exe";
        if (dir.find(L"microsoft\\edge") != std::wstring::npos)
            return L"msedge.exe";
        if (dir.find(L"mozilla\\firefox") != std::wstring::npos)
            return L"firefox.exe";
        if (dir.find(L"bravesoftware") != std::wstring::npos)
            return L"brave.exe";
        if (dir.find(L"opera software") != std::wstring::npos)
            return L"opera.exe";
        if (dir.find(L"vivaldi") != std::wstring::npos)
            return L"vivaldi.exe";
    }
    return std::wstring();
}

bool rule_blocked_by_running_browser(const Rule& rule,
                                     const std::function<bool(const std::wstring&)>& is_running)
{
    const std::wstring browser = browser_process_for_rule(rule);
    return !browser.empty() && is_running(browser);
}

bool rule_prefers_recycle_bin(const Rule& rule)
{
    return rule.risk == RiskClass::Privacy || rule.risk == RiskClass::Aggressive;
}
