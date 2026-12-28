#include "update.h"

#include <cctype>
#include <cstdlib>

namespace {

bool is_hex(wchar_t c)
{
    return (c >= L'0' && c <= L'9') || (c >= L'a' && c <= L'f') || (c >= L'A' && c <= L'F');
}

wchar_t lower_char(wchar_t c)
{
    if (c >= L'A' && c <= L'Z')
        return static_cast<wchar_t>(c - L'A' + L'a');
    return c;
}

std::wstring lower_copy(const std::wstring& s)
{
    std::wstring out = s;
    for (wchar_t& c : out)
        c = lower_char(c);
    return out;
}

bool starts_with(const std::wstring& s, const std::wstring& prefix)
{
    return s.size() >= prefix.size() && s.compare(0, prefix.size(), prefix) == 0;
}

bool ends_with(const std::wstring& s, const std::wstring& suffix)
{
    return s.size() >= suffix.size() && s.compare(s.size() - suffix.size(), suffix.size(), suffix) == 0;
}

void skip_ws(const std::wstring& s, size_t& i)
{
    while (i < s.size() && (s[i] == L' ' || s[i] == L'\t' || s[i] == L'\r' || s[i] == L'\n'))
        ++i;
}

bool parse_json_string(const std::wstring& s, size_t& i, std::wstring& out)
{
    out.clear();
    if (i >= s.size() || s[i] != L'"')
        return false;
    ++i;
    while (i < s.size()) {
        wchar_t c = s[i++];
        if (c == L'"')
            return true;
        if (c != L'\\') {
            out.push_back(c);
            continue;
        }
        if (i >= s.size())
            return false;
        wchar_t e = s[i++];
        switch (e) {
        case L'"': out.push_back(L'"'); break;
        case L'\\': out.push_back(L'\\'); break;
        case L'/': out.push_back(L'/'); break;
        case L'b': out.push_back(L'\b'); break;
        case L'f': out.push_back(L'\f'); break;
        case L'n': out.push_back(L'\n'); break;
        case L'r': out.push_back(L'\r'); break;
        case L't': out.push_back(L'\t'); break;
        case L'u': {
            if (i + 4 > s.size())
                return false;
            unsigned code = 0;
            for (int k = 0; k < 4; ++k) {
                const wchar_t h = s[i++];
                code <<= 4;
                if (h >= L'0' && h <= L'9')
                    code |= static_cast<unsigned>(h - L'0');
                else if (h >= L'a' && h <= L'f')
                    code |= static_cast<unsigned>(h - L'a' + 10);
                else if (h >= L'A' && h <= L'F')
                    code |= static_cast<unsigned>(h - L'A' + 10);
                else
                    return false;
            }
            out.push_back(static_cast<wchar_t>(code));
            break;
        }
        default:
            out.push_back(e);
            break;
        }
    }
    return false;
}

// Finds `"key"` followed by `:` and parses its string value anywhere in s.
bool find_json_string_value(const std::wstring& s, const std::wstring& key, std::wstring& out)
{
    const std::wstring needle = L"\"" + key + L"\"";
    size_t pos = 0;
    while ((pos = s.find(needle, pos)) != std::wstring::npos) {
        size_t i = pos + needle.size();
        skip_ws(s, i);
        if (i < s.size() && s[i] == L':') {
            ++i;
            skip_ws(s, i);
            if (parse_json_string(s, i, out))
                return true;
        }
        pos += needle.size();
    }
    return false;
}

bool find_json_uint_value(const std::wstring& s, const std::wstring& key, unsigned long long& out)
{
    const std::wstring needle = L"\"" + key + L"\"";
    size_t pos = s.find(needle);
    if (pos == std::wstring::npos)
        return false;
    size_t i = pos + needle.size();
    skip_ws(s, i);
    if (i >= s.size() || s[i] != L':')
        return false;
    ++i;
    skip_ws(s, i);
    if (i >= s.size() || !(s[i] >= L'0' && s[i] <= L'9'))
        return false;
    unsigned long long v = 0;
    while (i < s.size() && s[i] >= L'0' && s[i] <= L'9') {
        v = v * 10 + static_cast<unsigned long long>(s[i] - L'0');
        ++i;
    }
    out = v;
    return true;
}

size_t find_matching_brace(const std::wstring& s, size_t open_pos)
{
    int depth = 0;
    bool in_string = false;
    bool escaped = false;
    for (size_t i = open_pos; i < s.size(); ++i) {
        wchar_t c = s[i];
        if (in_string) {
            if (escaped)
                escaped = false;
            else if (c == L'\\')
                escaped = true;
            else if (c == L'"')
                in_string = false;
            continue;
        }
        if (c == L'"') {
            in_string = true;
        } else if (c == L'{') {
            ++depth;
        } else if (c == L'}') {
            --depth;
            if (depth == 0)
                return i;
        }
    }
    return std::wstring::npos;
}

} // namespace

bool parse_version_int(const std::wstring& text, int& major, int& minor, int& patch)
{
    major = minor = patch = 0;
    size_t i = 0;
    if (i < text.size() && (text[i] == L'v' || text[i] == L'V'))
        ++i;
    int values[3] = { 0, 0, 0 };
    for (int part = 0; part < 3; ++part) {
        const size_t start = i;
        int v = 0;
        while (i < text.size() && text[i] >= L'0' && text[i] <= L'9') {
            if (v < 100000)
                v = v * 10 + static_cast<int>(text[i] - L'0');
            ++i;
        }
        if (i == start) {
            if (part == 0)
                return false;
            break;
        }
        values[part] = v;
        if (part < 2) {
            if (i < text.size() && text[i] == L'.') {
                ++i;
            } else {
                break;
            }
        }
    }
    // Require the version to end or be followed by a pre-release/build tag.
    if (i < text.size() && text[i] != L'-' && text[i] != L'+' && text[i] != L' ' && text[i] != L'\t')
        return false;
    major = values[0];
    minor = values[1];
    patch = values[2];
    return true;
}

int compare_versions(const std::wstring& a, const std::wstring& b)
{
    int amaj = 0, amin = 0, apat = 0;
    int bmaj = 0, bmin = 0, bpat = 0;
    if (!parse_version_int(a, amaj, amin, apat) || !parse_version_int(b, bmaj, bmin, bpat))
        return 0;
    if (amaj != bmaj)
        return amaj < bmaj ? -1 : 1;
    if (amin != bmin)
        return amin < bmin ? -1 : 1;
    if (apat != bpat)
        return apat < bpat ? -1 : 1;
    return 0;
}

UpdateReleaseInfo parse_latest_release_json(const std::wstring& json, const std::wstring& repo_url_prefix)
{
    UpdateReleaseInfo info;
    if (!find_json_string_value(json, L"tag_name", info.tag))
        return info;
    if (!find_json_string_value(json, L"html_url", info.html_url))
        return info;
    if (!starts_with(info.html_url, repo_url_prefix) || info.tag.empty())
        return info;

    const std::wstring assets_key = L"\"assets\"";
    size_t pos = json.find(assets_key);
    if (pos != std::wstring::npos) {
        size_t i = pos + assets_key.size();
        skip_ws(json, i);
        if (i < json.size() && json[i] == L':') {
            ++i;
            skip_ws(json, i);
            if (i < json.size() && json[i] == L'[') {
                ++i;
                while (i < json.size()) {
                    skip_ws(json, i);
                    if (i >= json.size())
                        break;
                    if (json[i] == L']')
                        break;
                    if (json[i] == L',') {
                        ++i;
                        continue;
                    }
                    if (json[i] != L'{') {
                        ++i;
                        continue;
                    }
                    const size_t end = find_matching_brace(json, i);
                    if (end == std::wstring::npos)
                        break;
                    const std::wstring obj = json.substr(i, end - i + 1);
                    UpdateAsset asset;
                    if (find_json_string_value(obj, L"name", asset.name) &&
                        find_json_string_value(obj, L"browser_download_url", asset.url)) {
                        unsigned long long sz = 0;
                        if (find_json_uint_value(obj, L"size", sz))
                            asset.size = sz;
                        info.assets.push_back(asset);
                    }
                    i = end + 1;
                }
            }
        }
    }
    info.valid = pick_setup_asset(info) != nullptr && is_allowed_update_url(info.html_url);
    return info;
}

const UpdateAsset* pick_setup_asset(const UpdateReleaseInfo& info)
{
    for (const UpdateAsset& a : info.assets) {
        const std::wstring name = lower_copy(a.name);
        if (ends_with(name, L".exe") && name.find(L"setup") != std::wstring::npos &&
            is_allowed_update_url(a.url))
            return &a;
    }
    for (const UpdateAsset& a : info.assets) {
        const std::wstring name = lower_copy(a.name);
        if (ends_with(name, L".exe") && is_allowed_update_url(a.url))
            return &a;
    }
    return nullptr;
}

const UpdateAsset* find_checksum_asset(const UpdateReleaseInfo& info, const UpdateAsset& setup)
{
    const std::wstring wanted = lower_copy(setup.name) + L".sha256";
    for (const UpdateAsset& a : info.assets) {
        if (lower_copy(a.name) == wanted && is_allowed_update_url(a.url))
            return &a;
    }
    return nullptr;
}

bool is_allowed_update_url(const std::wstring& url)
{
    return starts_with(url, L"https://github.com/LightSuite/LightCleaner/");
}

std::wstring extract_sha256_hex(const std::wstring& text)
{
    std::wstring run;
    for (wchar_t c : text) {
        if (is_hex(c)) {
            run.push_back(lower_char(c));
            if (run.size() == 64)
                return run;
        } else {
            run.clear();
        }
    }
    return std::wstring();
}

bool sha256_equal_hex(const std::wstring& a, const std::wstring& b)
{
    if (a.size() != 64 || b.size() != 64)
        return false;
    unsigned diff = 0;
    for (size_t i = 0; i < 64; ++i)
        diff |= static_cast<unsigned>(lower_char(a[i]) != lower_char(b[i]));
    return diff == 0;
}
