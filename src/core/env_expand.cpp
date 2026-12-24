#include "env_expand.h"

#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <cwchar>

std::wstring to_lower_ascii(const std::wstring& s)
{
    std::wstring out;
    out.reserve(s.size());
    for (wchar_t ch : s) {
        if (ch >= L'A' && ch <= L'Z')
            out.push_back(static_cast<wchar_t>(ch + (L'a' - L'A')));
        else
            out.push_back(ch);
    }
    return out;
}

std::wstring trim_ws(const std::wstring& s)
{
    size_t begin = 0;
    size_t end = s.size();
    while (begin < end) {
        wchar_t ch = s[begin];
        if (ch == L' ' || ch == L'\t' || ch == L'\r' || ch == L'\n')
            ++begin;
        else
            break;
    }
    while (end > begin) {
        wchar_t ch = s[end - 1];
        if (ch == L' ' || ch == L'\t' || ch == L'\r' || ch == L'\n')
            --end;
        else
            break;
    }
    return s.substr(begin, end - begin);
}

namespace {

bool get_env_wide(const std::wstring& name, std::wstring& out)
{
    if (name.empty())
        return false;
    DWORD need = GetEnvironmentVariableW(name.c_str(), nullptr, 0);
    if (need == 0)
        return false;
    std::wstring buffer(need, L'\0');
    DWORD got = GetEnvironmentVariableW(name.c_str(), &buffer[0], need);
    if (got == 0)
        return false;
    buffer.resize(got);
    out = buffer;
    return true;
}

std::wstring expand_internal(const std::wstring& text, int depth);

bool resolve_variable(const std::wstring& name, std::wstring& out)
{
    std::wstring lower = to_lower_ascii(name);
    if (lower == L"locallowappdata") {
        std::wstring profile;
        if (!get_env_wide(L"USERPROFILE", profile) || profile.empty())
            return false;
        out = profile + L"\\AppData\\LocalLow";
        return true;
    }
    if (lower == L"commonappdata") {
        if (get_env_wide(L"ProgramData", out) && !out.empty())
            return true;
        std::wstring drive;
        if (get_env_wide(L"SystemDrive", drive) && !drive.empty()) {
            out = drive + L"\\ProgramData";
            return true;
        }
        return false;
    }
    if (lower == L"commonprogramfiles") {
        if (get_env_wide(L"CommonProgramFiles", out) && !out.empty())
            return true;
        std::wstring pf;
        if (get_env_wide(L"ProgramFiles", pf) && !pf.empty()) {
            out = pf + L"\\Common Files";
            return true;
        }
        return false;
    }
    if (lower == L"documents" || lower == L"music" || lower == L"pictures" || lower == L"video") {
        std::wstring profile;
        if (!get_env_wide(L"USERPROFILE", profile) || profile.empty())
            return false;
        if (lower == L"documents")
            out = profile + L"\\Documents";
        else if (lower == L"music")
            out = profile + L"\\Music";
        else if (lower == L"pictures")
            out = profile + L"\\Pictures";
        else
            out = profile + L"\\Videos";
        return true;
    }
    if (lower == L"temp" || lower == L"tmp") {
        if (get_env_wide(L"TEMP", out) && !out.empty())
            return true;
        if (get_env_wide(L"TMP", out) && !out.empty())
            return true;
        return false;
    }
    if (lower == L"username") {
        if (get_env_wide(L"USERNAME", out) && !out.empty())
            return true;
        return false;
    }
    if (get_env_wide(name, out) && !out.empty())
        return true;
    return false;
}

std::wstring expand_internal(const std::wstring& text, int depth)
{
    std::wstring out;
    out.reserve(text.size() + 16);
    size_t i = 0;
    while (i < text.size()) {
        if (text[i] != L'%') {
            out.push_back(text[i]);
            ++i;
            continue;
        }
        size_t close = text.find(L'%', i + 1);
        if (close == std::wstring::npos || close == i + 1) {
            out.push_back(text[i]);
            ++i;
            continue;
        }
        std::wstring name = text.substr(i + 1, close - i - 1);
        std::wstring value;
        if (depth < 8 && resolve_variable(name, value)) {
            out += expand_internal(value, depth + 1);
            i = close + 1;
        } else {
            out.append(text, i, close - i + 1);
            i = close + 1;
        }
    }
    return out;
}

wchar_t lower_ascii_ch(wchar_t ch)
{
    if (ch >= L'A' && ch <= L'Z')
        return static_cast<wchar_t>(ch + (L'a' - L'A'));
    return ch;
}

bool is_drive_abs(const std::wstring& p)
{
    if (p.size() < 3)
        return false;
    wchar_t d = p[0];
    bool alpha = (d >= L'A' && d <= L'Z') || (d >= L'a' && d <= L'z');
    return alpha && p[1] == L':' && p[2] == L'\\';
}

} // namespace

std::wstring expand_env_vars(const std::wstring& text)
{
    return expand_internal(text, 0);
}

std::wstring canonicalize_path(const std::wstring& path)
{
    if (path.empty())
        return std::wstring();

    std::wstring p = path;
    for (wchar_t& ch : p) {
        if (ch == L'/')
            ch = L'\\';
    }

    // Unwrap the long-path prefix so canonicalization operates on the real path.
    if (p.rfind(L"\\\\?\\", 0) == 0) {
        if (p.size() >= 8 && to_lower_ascii(p.substr(4, 4)) == L"unc\\")
            p = L"\\\\" + p.substr(8);
        else
            p = p.substr(4);
    } else if (p.rfind(L"\\\\.\\", 0) == 0) {
        // Device paths are left as-is (validation rejects them).
        return p;
    }

    bool unc = p.size() >= 2 && p[0] == L'\\' && p[1] == L'\\';
    std::wstring root;
    size_t start = 0;
    if (unc) {
        root = L"\\\\";
        start = 2;
    } else if (p.size() >= 2 && p[1] == L':' &&
               ((p[0] >= L'A' && p[0] <= L'Z') || (p[0] >= L'a' && p[0] <= L'z'))) {
        root = p.substr(0, 2);
        root += L'\\';
        start = 2;
        while (start < p.size() && p[start] == L'\\')
            ++start;
    }

    std::vector<std::wstring> comps;
    size_t i = start;
    while (i < p.size()) {
        size_t j = p.find(L'\\', i);
        if (j == std::wstring::npos)
            j = p.size();
        std::wstring comp = p.substr(i, j - i);
        i = j + 1;
        if (comp.empty() || comp == L".")
            continue;
        if (comp == L"..") {
            if (!comps.empty() && comps.back() != L"..") {
                comps.pop_back();
            } else if (root.empty()) {
                comps.push_back(L"..");
            }
            continue;
        }
        comps.push_back(comp);
    }

    std::wstring out = root;
    for (size_t k = 0; k < comps.size(); ++k) {
        if (k > 0)
            out.push_back(L'\\');
        out += comps[k];
    }
    if (out.empty() && !unc)
        return std::wstring();
    return out;
}

std::vector<std::wstring> split_char(const std::wstring& s, wchar_t sep)
{
    // Drops empty tokens (path-like semantics).
    std::vector<std::wstring> out;
    size_t start = 0;
    while (start <= s.size()) {
        size_t pos = s.find(sep, start);
        if (pos == std::wstring::npos)
            pos = s.size();
        if (pos > start)
            out.push_back(s.substr(start, pos - start));
        if (pos == s.size())
            break;
        start = pos + 1;
    }
    return out;
}

std::vector<std::wstring> path_components(const std::wstring& canonical)
{
    std::vector<std::wstring> out;
    size_t start = 0;
    while (start < canonical.size()) {
        size_t pos = canonical.find(L'\\', start);
        if (pos == std::wstring::npos)
            pos = canonical.size();
        if (pos > start)
            out.push_back(canonical.substr(start, pos - start));
        start = pos + 1;
    }
    return out;
}

bool wildcard_match(const std::wstring& pattern, const std::wstring& text)
{
    size_t p = 0;
    size_t t = 0;
    size_t star = std::wstring::npos;
    size_t star_match = 0;
    while (t < text.size()) {
        if (p < pattern.size() &&
            (pattern[p] == L'?' || lower_ascii_ch(pattern[p]) == lower_ascii_ch(text[t]))) {
            ++p;
            ++t;
        } else if (p < pattern.size() && pattern[p] == L'*') {
            star = p++;
            star_match = t;
        } else if (star != std::wstring::npos) {
            p = star + 1;
            t = ++star_match;
        } else {
            return false;
        }
    }
    while (p < pattern.size() && pattern[p] == L'*')
        ++p;
    return p == pattern.size();
}

bool path_is_within(const std::wstring& child, const std::wstring& parent)
{
    std::wstring c = canonicalize_path(child);
    std::wstring p = canonicalize_path(parent);
    if (c.empty() || p.empty())
        return false;
    std::wstring lc = to_lower_ascii(c);
    std::wstring lp = to_lower_ascii(p);
    if (lc == lp)
        return true;
    if (lp.back() != L'\\')
        lp.push_back(L'\\');
    return lc.size() > lp.size() && lc.compare(0, lp.size(), lp) == 0;
}

bool path_has_unresolved_tokens(const std::wstring& path)
{
    if (trim_ws(path).empty())
        return true;
    for (wchar_t ch : path) {
        if (ch == L'%' || ch == L'*' || ch == L'?')
            return true;
    }
    if (path.rfind(L"\\\\?\\", 0) == 0 || path.rfind(L"\\\\.\\", 0) == 0)
        return true;
    return false;
}

std::wstring path_join(const std::wstring& dir, const std::wstring& rel)
{
    if (dir.empty())
        return rel;
    if (rel.empty())
        return dir;
    std::wstring d = dir;
    std::wstring r = rel;
    if (d.back() == L'\\') {
        if (r.front() == L'\\')
            r.erase(0, 1);
    } else {
        if (r.front() == L'\\')
            r.erase(0, 1);
        d.push_back(L'\\');
    }
    return d + r;
}

std::wstring path_parent(const std::wstring& path)
{
    std::wstring c = canonicalize_path(path);
    if (c.empty())
        return std::wstring();
    if (is_drive_abs(c) && c.size() == 3)
        return c;
    bool unc = c.size() >= 2 && c[0] == L'\\' && c[1] == L'\\';
    if (unc) {
        std::vector<std::wstring> comps = path_components(c);
        if (comps.size() <= 2)
            return c;
    }
    size_t pos = c.rfind(L'\\');
    if (pos == std::wstring::npos)
        return std::wstring();
    if (pos == 0)
        return std::wstring(1, L'\\');
    if (pos == 2 && c[1] == L':')
        return c.substr(0, 3);
    return c.substr(0, pos);
}

std::wstring path_filename(const std::wstring& path)
{
    std::wstring c = canonicalize_path(path);
    if (c.empty())
        return std::wstring();
    if (c.back() == L'\\')
        return std::wstring();
    size_t pos = c.rfind(L'\\');
    if (pos == std::wstring::npos)
        return c;
    return c.substr(pos + 1);
}

std::wstring to_long_path(const std::wstring& canonical)
{
    if (canonical.empty())
        return canonical;
    if (canonical.rfind(L"\\\\?\\", 0) == 0 || canonical.rfind(L"\\\\.\\", 0) == 0)
        return canonical;
    if (canonical.size() < 248)
        return canonical;
    bool unc = canonical.size() >= 2 && canonical[0] == L'\\' && canonical[1] == L'\\';
    if (unc)
        return L"\\\\?\\UNC\\" + canonical.substr(2);
    if (is_drive_abs(canonical))
        return L"\\\\?\\" + canonical;
    return canonical;
}
