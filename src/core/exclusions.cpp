#include "exclusions.h"

#include "env_expand.h"

#include <vector>

namespace {

bool has_wildcard(const std::wstring& s)
{
    return s.find(L'*') != std::wstring::npos || s.find(L'?') != std::wstring::npos;
}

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

std::wstring normalize_reg_key(const std::wstring& key_path)
{
    std::wstring hive;
    std::vector<std::wstring> comps;
    if (!split_reg_hive(key_path, hive, comps))
        return canonicalize_path(trim_ws(key_path));
    std::wstring out = hive;
    for (const std::wstring& comp : comps) {
        out.push_back(L'\\');
        out += comp;
    }
    return out;
}

bool path_matches_user_pattern(const std::wstring& candidate, const std::wstring& pattern)
{
    if (!has_wildcard(pattern))
        return path_is_within(candidate, pattern);
    if (wildcard_match(pattern, candidate))
        return true;
    std::wstring last = path_filename(pattern);
    if (!has_wildcard(last)) {
        // Wildcard directory pattern: exclude the matched directory and everything below it.
        std::wstring cur = candidate;
        for (int guard = 0; guard < 256; ++guard) {
            if (wildcard_match(pattern, cur))
                return true;
            std::wstring up = path_parent(cur);
            if (up.empty() || up == cur)
                break;
            cur = up;
        }
        return false;
    }
    std::wstring parent = path_parent(pattern);
    if (!parent.empty() && has_wildcard(parent)) {
        std::wstring fname = path_filename(candidate);
        if (!wildcard_match(last, fname))
            return false;
        std::wstring cur = path_parent(candidate);
        for (int guard = 0; guard < 256; ++guard) {
            if (cur.empty())
                break;
            if (wildcard_match(parent, cur))
                return true;
            std::wstring up = path_parent(cur);
            if (up.empty() || up == cur)
                break;
            cur = up;
        }
    }
    return false;
}

} // namespace

bool exclusion_line_valid(const std::wstring& line, std::wstring& error)
{
    error.clear();
    std::wstring t = trim_ws(line);
    if (t.empty()) {
        error = L"exclusion line is empty";
        return false;
    }
    size_t bar = t.find(L'|');
    if (bar == std::wstring::npos) {
        error = L"expected PATH|<path> or REG|<key>";
        return false;
    }
    std::wstring prefix = to_lower_ascii(trim_ws(t.substr(0, bar)));
    std::wstring rest = trim_ws(t.substr(bar + 1));
    if (prefix == L"path") {
        if (rest.empty()) {
            error = L"path is empty";
            return false;
        }
        std::wstring expanded = expand_env_vars(rest);
        if (trim_ws(expanded).empty()) {
            error = L"path is empty";
            return false;
        }
        if (expanded.find(L'%') != std::wstring::npos) {
            error = L"unresolved environment variable";
            return false;
        }
        return true;
    }
    if (prefix == L"reg") {
        if (rest.empty()) {
            error = L"registry key is empty";
            return false;
        }
        size_t vbar = rest.find(L'|');
        std::wstring key = trim_ws(vbar == std::wstring::npos ? rest : rest.substr(0, vbar));
        if (key.empty()) {
            error = L"registry key is empty";
            return false;
        }
        std::wstring hive;
        std::vector<std::wstring> comps;
        if (!split_reg_hive(key, hive, comps)) {
            error = L"invalid registry hive";
            return false;
        }
        if (comps.empty()) {
            error = L"registry hive root cannot be excluded";
            return false;
        }
        return true;
    }
    error = L"prefix must be PATH or REG";
    return false;
}

std::wstring normalize_exclusion_line(const std::wstring& line)
{
    std::wstring t = trim_ws(line);
    size_t bar = t.find(L'|');
    if (bar == std::wstring::npos)
        return t;
    std::wstring prefix = to_lower_ascii(trim_ws(t.substr(0, bar)));
    std::wstring rest = trim_ws(t.substr(bar + 1));
    if (prefix == L"path")
        return L"PATH|" + rest;
    if (prefix == L"reg")
        return L"REG|" + rest;
    return t;
}

bool user_excludes_path(const std::vector<std::wstring>& exclusions, const std::wstring& path)
{
    std::wstring candidate = canonicalize_path(expand_env_vars(trim_ws(path)));
    if (candidate.empty())
        return false;
    for (const std::wstring& line : exclusions) {
        std::wstring t = trim_ws(line);
        size_t bar = t.find(L'|');
        if (bar == std::wstring::npos)
            continue;
        if (to_lower_ascii(trim_ws(t.substr(0, bar))) != L"path")
            continue;
        std::wstring rest = trim_ws(t.substr(bar + 1));
        if (rest.empty())
            continue;
        std::wstring pattern = canonicalize_path(expand_env_vars(rest));
        if (pattern.empty())
            continue;
        if (path_matches_user_pattern(candidate, pattern))
            return true;
    }
    return false;
}

bool user_excludes_reg(const std::vector<std::wstring>& exclusions, const std::wstring& key_path,
                       const std::wstring& value, bool value_only)
{
    std::wstring candidate = normalize_reg_key(key_path);
    if (candidate.empty())
        return false;
    for (const std::wstring& line : exclusions) {
        std::wstring t = trim_ws(line);
        size_t bar = t.find(L'|');
        if (bar == std::wstring::npos)
            continue;
        if (to_lower_ascii(trim_ws(t.substr(0, bar))) != L"reg")
            continue;
        std::wstring rest = trim_ws(t.substr(bar + 1));
        if (rest.empty())
            continue;
        size_t vbar = rest.find(L'|');
        bool has_value = vbar != std::wstring::npos;
        std::wstring ex_key = normalize_reg_key(has_value ? rest.substr(0, vbar) : rest);
        std::wstring ex_value = has_value ? trim_ws(rest.substr(vbar + 1)) : std::wstring();
        if (ex_key.empty())
            continue;
        if (!has_value) {
            if (path_is_within(candidate, ex_key))
                return true;
            if (!value_only && path_is_within(ex_key, candidate))
                return true;
        } else {
            if (value_only) {
                if (to_lower_ascii(candidate) == to_lower_ascii(ex_key) &&
                    wildcard_match(ex_value, trim_ws(value)))
                    return true;
            } else {
                if (path_is_within(ex_key, candidate))
                    return true;
            }
        }
    }
    return false;
}

bool rule_excludes_path(const Rule& rule, const std::wstring& path)
{
    std::wstring candidate = canonicalize_path(expand_env_vars(trim_ws(path)));
    if (candidate.empty())
        return false;
    std::wstring candidate_name = path_filename(candidate);
    std::wstring candidate_parent = path_parent(candidate);
    for (const ExcludeKey& ex : rule.excludes) {
        if (ex.kind == ExcludeKey::Kind::Reg)
            continue;
        std::wstring dir = canonicalize_path(expand_env_vars(trim_ws(ex.path)));
        if (dir.empty())
            continue;
        std::wstring pattern = trim_ws(ex.pattern);
        if (pattern.empty())
            pattern = L"*";
        bool dir_wild = has_wildcard(dir);
        if (ex.kind == ExcludeKey::Kind::File) {
            bool parent_matches = dir_wild ? wildcard_match(dir, candidate_parent)
                                           : (to_lower_ascii(candidate_parent) == to_lower_ascii(dir));
            if (!parent_matches)
                continue;
            if (wildcard_match(pattern, candidate_name))
                return true;
        } else {
            bool in_dir = false;
            if (dir_wild)
                in_dir = wildcard_match(dir, candidate) || wildcard_match(path_join(dir, L"*"), candidate);
            else
                in_dir = path_is_within(candidate, dir);
            if (!in_dir)
                continue;
            if (wildcard_match(pattern, candidate_name))
                return true;
        }
    }
    return false;
}

bool rule_excludes_reg(const Rule& rule, const std::wstring& key_path, const std::wstring& value,
                       bool value_only)
{
    std::wstring candidate = normalize_reg_key(key_path);
    if (candidate.empty())
        return false;
    for (const ExcludeKey& ex : rule.excludes) {
        if (ex.kind != ExcludeKey::Kind::Reg)
            continue;
        std::wstring raw = trim_ws(ex.path);
        if (raw.empty())
            continue;
        size_t vbar = raw.rfind(L'|');
        bool has_value = vbar != std::wstring::npos;
        std::wstring ex_key_raw = has_value ? raw.substr(0, vbar) : raw;
        std::wstring ex_value = has_value ? trim_ws(raw.substr(vbar + 1)) : std::wstring();
        std::wstring ex_key = normalize_reg_key(expand_env_vars(trim_ws(ex_key_raw)));
        if (ex_key.empty())
            continue;
        if (!has_value) {
            if (path_is_within(candidate, ex_key))
                return true;
            if (!value_only && path_is_within(ex_key, candidate))
                return true;
        } else {
            if (value_only) {
                if (to_lower_ascii(candidate) == to_lower_ascii(ex_key) &&
                    wildcard_match(ex_value, trim_ws(value)))
                    return true;
            } else {
                if (path_is_within(ex_key, candidate))
                    return true;
            }
        }
    }
    return false;
}
