#include "uninstall_logic.h"

#include <cwchar>

#include "env_expand.h"

namespace {

std::wstring trim_copy(const std::wstring& s)
{
    size_t a = 0;
    size_t b = s.size();
    while (a < b && (s[a] == L' ' || s[a] == L'\t' || s[a] == L'\r' || s[a] == L'\n'))
        ++a;
    while (b > a && (s[b - 1] == L' ' || s[b - 1] == L'\t' || s[b - 1] == L'\r' || s[b - 1] == L'\n'))
        --b;
    return s.substr(a, b - a);
}

bool is_alnum_ascii(wchar_t c)
{
    return (c >= L'a' && c <= L'z') || (c >= L'A' && c <= L'Z') || (c >= L'0' && c <= L'9');
}

wchar_t lower_char(wchar_t c)
{
    if (c >= L'A' && c <= L'Z')
        return static_cast<wchar_t>(c - L'A' + L'a');
    return c;
}

std::wstring lower_ascii(const std::wstring& s)
{
    std::wstring out;
    out.reserve(s.size());
    for (wchar_t c : s)
        out.push_back(lower_char(c));
    return out;
}

std::wstring squeeze_alnum(const std::wstring& s)
{
    std::wstring out;
    out.reserve(s.size());
    for (wchar_t c : s) {
        const wchar_t lc = lower_char(c);
        if (is_alnum_ascii(lc))
            out.push_back(lc);
    }
    return out;
}

bool is_stopword(const std::wstring& w)
{
    static const wchar_t* const words[] = {
        L"the", L"and", L"for", L"inc", L"llc", L"ltd", L"corp", L"corporation",
        L"company", L"technologies", L"technology", L"software", L"systems", L"system",
        L"microsoft", L"windows", L"program", L"programs", L"app", L"apps",
        L"application", L"applications", L"version", L"edition", L"x64", L"x86",
        L"bit", L"suite", L"studio", L"tools", L"tool", L"player", L"desktop",
        L"classic", L"driver", L"drivers", L"runtime", L"redistributable", L"update",
        L"updates", L"help", L"support", L"service", L"services", L"pro", L"premium",
        L"free", L"home", L"personal", L"standard", L"enterprise", L"ultimate",
        L"beta", L"alpha", L"release", L"official", L"client", L"server", L"manager",
        L"launcher", L"platform", L"framework", L"component", L"components", L"package",
        L"module"};
    for (const wchar_t* word : words) {
        if (w == word)
            return true;
    }
    return false;
}

bool contains_token(const std::vector<std::wstring>& list, const std::wstring& token)
{
    for (const std::wstring& t : list) {
        if (t == token)
            return true;
    }
    return false;
}

std::wstring canonical_root(const wchar_t* expr)
{
    std::wstring expanded = expand_env_vars(expr);
    if (expanded.empty())
        return std::wstring();
    std::wstring canon = lower_ascii(canonicalize_path(expanded));
    while (canon.size() > 2 && canon.back() == L'\\')
        canon.pop_back();
    return canon;
}

bool is_absolute_drive_path(const std::wstring& low)
{
    return low.size() >= 3 && low[0] >= L'a' && low[0] <= L'z' && low[1] == L':' && low[2] == L'\\';
}

bool is_within(const std::wstring& path, const std::wstring& root)
{
    if (root.empty())
        return false;
    if (path == root)
        return true;
    return path.size() > root.size() && path.compare(0, root.size(), root) == 0 &&
           path[root.size()] == L'\\';
}

} // namespace

namespace {

bool is_generic_vendor_token(const std::wstring& w)
{
    // Multi-product vendors whose top-level folder/key holds other products'
    // data (Chrome/Drive under Google, Office under Microsoft, ...). Guessing
    // from these names would preselect unrelated data.
    static const wchar_t* const vendors[] = {
        L"google", L"microsoft", L"apple", L"meta", L"facebook", L"adobe", L"nvidia", L"amd",
        L"intel", L"realtek", L"valve", L"steam", L"python", L"github", L"docker", L"mozilla",
        L"jetbrains", L"oracle", L"ibm", L"epic", L"ea", L"ubisoft", L"amazon", L"cloudflare",
        L"tencent", L"opera", L"brave", L"lenovo", L"dell", L"hp", L"asus", L"acer",
        L"samsung", L"logitech", L"razer", L"corsair"};
    for (const wchar_t* vendor : vendors) {
        if (w == vendor)
            return true;
    }
    return false;
}

} // namespace

std::vector<std::wstring> uninstall_name_tokens(const InstalledProgram& program)
{
    // Display name only: publisher names are shared between unrelated products
    // (e.g. "Google Update" must not match Chrome's %LocalAppData%\Google).
    std::vector<std::wstring> tokens;
    std::wstring cur;
    auto flush = [&]() {
        if (cur.size() >= 4 && !is_stopword(cur) && !is_generic_vendor_token(cur) &&
            !contains_token(tokens, cur))
            tokens.push_back(cur);
        cur.clear();
    };
    for (wchar_t c : program.display_name) {
        const wchar_t lc = lower_char(c);
        if (is_alnum_ascii(lc))
            cur.push_back(lc);
        else
            flush();
    }
    flush();

    const std::wstring squeezed = squeeze_alnum(program.display_name);
    if (squeezed.size() >= 5 && !is_stopword(squeezed) && !is_generic_vendor_token(squeezed) &&
        !contains_token(tokens, squeezed))
        tokens.push_back(squeezed);

    if (tokens.size() > 8)
        tokens.resize(8);
    return tokens;
}

bool leftover_name_matches(const std::wstring& name, const std::vector<std::wstring>& tokens)
{
    if (tokens.empty())
        return false;
    const std::wstring squeezed = squeeze_alnum(name);
    if (squeezed.empty())
        return false;
    // Word list of the candidate name for boundary-aware matching.
    std::vector<std::wstring> words;
    std::wstring cur;
    for (wchar_t c : name) {
        const wchar_t lc = lower_char(c);
        if (is_alnum_ascii(lc)) {
            cur.push_back(lc);
        } else if (!cur.empty()) {
            words.push_back(cur);
            cur.clear();
        }
    }
    if (!cur.empty())
        words.push_back(cur);

    for (const std::wstring& raw : tokens) {
        const std::wstring token = lower_ascii(raw);
        if (token.empty())
            continue;
        // Exact name match is always allowed (short names included).
        if (squeezed == token)
            return true;
        if (token.size() < 4)
            continue;
        // Product prefix (DBeaverData, SpotifyCache, ...) or a word of the name
        // starting with a 5+ char token (avoids broad short-word matches).
        if (squeezed.compare(0, token.size(), token) == 0)
            return true;
        if (token.size() >= 5) {
            for (const std::wstring& word : words) {
                if (word == token || word.compare(0, token.size(), token) == 0)
                    return true;
            }
        }
    }
    return false;
}

std::wstring normalize_uninstall_command(const InstalledProgram& program)
{
    std::wstring cmd = trim_copy(program.uninstall_string);
    if (cmd.empty())
        cmd = trim_copy(program.quiet_uninstall_string);
    if (cmd.empty())
        return std::wstring();
    const std::wstring low = lower_ascii(cmd);
    if (low.find(L"msiexec") == std::wstring::npos)
        return cmd;
    for (size_t i = 0; i + 1 < cmd.size(); ++i) {
        if (low[i] != L'/' || low[i + 1] != L'i')
            continue;
        size_t j = i + 2;
        while (j < cmd.size() && (cmd[j] == L' ' || cmd[j] == L'\t'))
            ++j;
        if (j >= cmd.size() || cmd[j] != L'{')
            continue;
        cmd[i + 1] = L'X';
        break;
    }
    return cmd;
}

bool uninstall_program_is_listable(const InstalledProgram& program)
{
    const std::wstring name = trim_copy(program.display_name);
    if (name.empty())
        return false;
    if (program.system_component)
        return false;
    const std::wstring low = lower_ascii(name);
    static const wchar_t* const prefixes[] = {
        L"update for ", L"security update for ", L"hotfix for ", L"definition update for "};
    for (const wchar_t* prefix : prefixes) {
        const size_t len = std::wcslen(prefix);
        if (low.size() >= len && low.compare(0, len, prefix) == 0)
            return false;
    }
    if (low.size() >= 8 && low[0] == L'k' && low[1] == L'b') {
        size_t i = 2;
        while (i < low.size() && low[i] >= L'0' && low[i] <= L'9')
            ++i;
        if (i - 2 >= 6)
            return false;
    }
    if (trim_copy(program.uninstall_string).empty() &&
        trim_copy(program.quiet_uninstall_string).empty() &&
        trim_copy(program.install_location).empty())
        return false;
    return true;
}

bool leftover_path_forbidden(const std::wstring& path)
{
    const std::wstring input = trim_copy(path);
    if (input.empty())
        return true;
    if (input.find(L'*') != std::wstring::npos || input.find(L'?') != std::wstring::npos)
        return true;

    const std::wstring expanded = trim_copy(expand_env_vars(input));
    if (expanded.empty())
        return true;
    if (expanded.find(L'*') != std::wstring::npos || expanded.find(L'?') != std::wstring::npos)
        return true;

    // Reject any ".." segment before canonicalization can resolve it.
    {
        std::wstring seg;
        auto check_seg = [&](const std::wstring& s) {
            return s == L"..";
        };
        for (wchar_t c : expanded) {
            if (c == L'\\' || c == L'/') {
                if (check_seg(seg))
                    return true;
                seg.clear();
            } else {
                seg.push_back(c);
            }
        }
        if (check_seg(seg))
            return true;
    }

    std::wstring canon = lower_ascii(canonicalize_path(expanded));
    if (canon.empty())
        return true;
    while (canon.size() > 3 && canon.back() == L'\\')
        canon.pop_back();
    if (!is_absolute_drive_path(canon))
        return true;

    // Depth: at least two components below the drive root.
    {
        std::vector<std::wstring> comps;
        std::wstring seg;
        for (wchar_t c : canon) {
            if (c == L'\\') {
                if (!seg.empty()) {
                    comps.push_back(seg);
                    seg.clear();
                }
            } else {
                seg.push_back(c);
            }
        }
        if (!seg.empty())
            comps.push_back(seg);
        if (comps.size() < 3)
            return true;
    }

    const std::wstring sys_drive = canonical_root(L"%SystemDrive%");
    const std::wstring win_dir = canonical_root(L"%WinDir%");
    const std::wstring prog_files = canonical_root(L"%ProgramFiles%");
    const std::wstring prog_files_x86 = canonical_root(L"%ProgramFiles(x86)%");
    const std::wstring prog_data = canonical_root(L"%ProgramData%");
    const std::wstring app_data = canonical_root(L"%AppData%");
    const std::wstring local_app_data = canonical_root(L"%LocalAppData%");
    const std::wstring user_profile = canonical_root(L"%UserProfile%");
    const std::wstring public_dir = canonical_root(L"%Public%");

    const std::wstring sys_users = sys_drive.empty() ? std::wstring() : sys_drive + L"\\users";

    const std::wstring exact_roots[] = {
        sys_drive, win_dir, prog_files, prog_files_x86, prog_data, app_data,
        local_app_data, user_profile, public_dir, sys_users};
    for (const std::wstring& root : exact_roots) {
        if (!root.empty() && canon == root)
            return true;
    }

    // System-drive root "x:\" (sys_drive has no trailing slash).
    if (!sys_drive.empty() && canon == sys_drive + L"\\")
        return true;

    // Known top-level user folders.
    if (!user_profile.empty()) {
        static const wchar_t* const folders[] = {
            L"desktop", L"documents", L"downloads", L"pictures", L"music", L"videos"};
        for (const wchar_t* folder : folders) {
            if (canon == user_profile + L"\\" + folder)
                return true;
        }
    }

    // Protected subtrees under %WinDir%.
    if (!win_dir.empty()) {
        static const wchar_t* const protected_dirs[] = {
            L"system32", L"syswow64", L"sysnative", L"winsxs", L"boot", L"fonts"};
        for (const wchar_t* dir : protected_dirs) {
            if (is_within(canon, win_dir + L"\\" + dir))
                return true;
        }
    }

    return false;
}

bool leftover_reg_forbidden(const std::wstring& key_path)
{
    std::wstring s = trim_copy(key_path);
    if (s.empty())
        return true;
    s = lower_ascii(s);
    for (wchar_t& c : s) {
        if (c == L'/')
            c = L'\\';
    }
    std::vector<std::wstring> comps;
    std::wstring cur;
    for (wchar_t c : s) {
        if (c == L'\\') {
            if (!cur.empty()) {
                comps.push_back(cur);
                cur.clear();
            }
        } else {
            cur.push_back(c);
        }
    }
    if (!cur.empty())
        comps.push_back(cur);

    if (comps.size() < 4)
        return true;
    if (!((comps[0] == L"hkcu" || comps[0] == L"hklm") && comps[1] == L"software"))
        return true;

    size_t start = 2;
    if (comps[0] == L"hklm" && comps[start] == L"wow6432node")
        ++start;
    if (comps.size() - start < 2)
        return true;

    const std::wstring& first = comps[start];
    if (first == L"policies" || first == L"classes" || first == L"wow6432node" ||
        first == L"windows nt" || first == L"windows")
        return true;
    if (first == L"microsoft") {
        const bool under_uninstall = comps.size() - start >= 5 &&
                                     comps[start + 1] == L"windows" &&
                                     comps[start + 2] == L"currentversion" &&
                                     comps[start + 3] == L"uninstall";
        if (!under_uninstall)
            return true;
    }
    return false;
}

std::wstring unique_candidate(const std::wstring& candidate, const std::vector<std::wstring>& taken)
{
    auto exists = [&](const std::wstring& value) {
        const std::wstring lc = lower_ascii(value);
        for (const std::wstring& t : taken) {
            if (lower_ascii(t) == lc)
                return true;
        }
        return false;
    };
    if (!exists(candidate))
        return candidate;
    for (int n = 2;; ++n) {
        const std::wstring next = candidate + L" " + std::to_wstring(n);
        if (!exists(next))
            return next;
    }
}
