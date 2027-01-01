#include "default_apps.h"

#include <algorithm>
#include <cstdint>
#include <set>

#include "shell_entries.h"

namespace {

const std::vector<AssocDef> kAssocs = {
    { AppCategory::Browser, L"http", true },
    { AppCategory::Browser, L"https", true },
    { AppCategory::Browser, L".html", false },
    { AppCategory::Browser, L".htm", false },
    { AppCategory::Music, L".mp3", false },
    { AppCategory::Music, L".flac", false },
    { AppCategory::Music, L".wav", false },
    { AppCategory::Music, L".m4a", false },
    { AppCategory::Music, L".aac", false },
    { AppCategory::Music, L".ogg", false },
    { AppCategory::Music, L".opus", false },
    { AppCategory::Music, L".wma", false },
    { AppCategory::Video, L".mp4", false },
    { AppCategory::Video, L".mkv", false },
    { AppCategory::Video, L".avi", false },
    { AppCategory::Video, L".mov", false },
    { AppCategory::Video, L".wmv", false },
    { AppCategory::Video, L".webm", false },
    { AppCategory::Video, L".m4v", false },
    { AppCategory::Images, L".jpg", false },
    { AppCategory::Images, L".jpeg", false },
    { AppCategory::Images, L".png", false },
    { AppCategory::Images, L".gif", false },
    { AppCategory::Images, L".bmp", false },
    { AppCategory::Images, L".webp", false },
    { AppCategory::Pdf, L".pdf", false },
    { AppCategory::Archives, L".zip", false },
    { AppCategory::Archives, L".7z", false },
    { AppCategory::Archives, L".rar", false },
    { AppCategory::Archives, L".tar", false },
    { AppCategory::Archives, L".gz", false },
    { AppCategory::Text, L".txt", false },
    { AppCategory::Text, L".md", false },
    { AppCategory::Text, L".log", false },
    { AppCategory::Text, L".ini", false },
    { AppCategory::Text, L".csv", false },
};

const wchar_t* const kCategoryNames[kAppCategoryCount] = {
    L"Browser", L"Music", L"Video", L"Images", L"PDF", L"Archives", L"Text",
};
const wchar_t* const kCategoryIds[kAppCategoryCount] = {
    L"browser", L"music", L"video", L"images", L"pdf", L"archives", L"text",
};

} // namespace

const std::vector<AssocDef>& default_app_assocs() { return kAssocs; }

std::vector<AssocDef> category_assocs(AppCategory category)
{
    std::vector<AssocDef> out;
    for (const AssocDef& a : kAssocs) {
        if (a.category == category)
            out.push_back(a);
    }
    return out;
}

const wchar_t* default_app_category_name(AppCategory category)
{
    const int i = static_cast<int>(category);
    return (i >= 0 && i < kAppCategoryCount) ? kCategoryNames[i] : L"";
}

const wchar_t* default_app_category_id(AppCategory category)
{
    const int i = static_cast<int>(category);
    return (i >= 0 && i < kAppCategoryCount) ? kCategoryIds[i] : L"";
}

const AssocDef* find_default_app_assoc(const std::wstring& assoc, bool* is_url)
{
    const std::wstring lower = shell_ascii_lower(assoc);
    for (const AssocDef& a : kAssocs) {
        if (shell_ascii_lower(a.assoc) == lower) {
            if (is_url)
                *is_url = a.is_url;
            return &a;
        }
    }
    if (is_url)
        *is_url = false;
    return nullptr;
}

std::wstring normalize_assoc_key(const std::wstring& assoc, bool is_url)
{
    std::wstring s = shell_ascii_lower(assoc);
    while (!s.empty() && (s.front() == L' ' || s.front() == L'\t'))
        s.erase(s.begin());
    while (!s.empty() && (s.back() == L' ' || s.back() == L'\t'))
        s.pop_back();
    if (!is_url && !s.empty() && s.front() != L'.')
        s.insert(s.begin(), L'.');
    return s;
}

int candidate_category_coverage(const DefaultAppCandidate& app, AppCategory category)
{
    int n = 0;
    for (const AssocDef& a : kAssocs) {
        if (a.category != category)
            continue;
        const std::wstring key = normalize_assoc_key(a.assoc, a.is_url);
        auto it = app.assoc_progids.find(key);
        if (it != app.assoc_progids.end() && !it->second.empty())
            ++n;
    }
    return n;
}

std::wstring candidate_progid_for(const DefaultAppCandidate& app, const std::wstring& assoc_key,
                                  bool is_url)
{
    const std::wstring key = normalize_assoc_key(assoc_key, is_url);
    auto it = app.assoc_progids.find(key);
    if (it != app.assoc_progids.end() && !it->second.empty())
        return it->second;
    return app.progid;
}

namespace {

bool candidate_has_progid(const DefaultAppCandidate& app, const std::wstring& progid)
{
    if (progid.empty())
        return false;
    if (_wcsicmp(app.progid.c_str(), progid.c_str()) == 0)
        return true;
    for (const auto& kv : app.assoc_progids) {
        if (_wcsicmp(kv.second.c_str(), progid.c_str()) == 0)
            return true;
    }
    return false;
}

} // namespace

std::vector<DefaultAppCandidate> select_category_candidates(
    const std::vector<DefaultAppCandidate>& apps, AppCategory category,
    const std::wstring& current_progid, const std::wstring& current_name,
    const std::wstring& current_exe, size_t cap)
{
    std::vector<DefaultAppCandidate> pool;
    std::set<std::wstring> seen_ids;
    for (const DefaultAppCandidate& app : apps) {
        DefaultAppCandidate c = app;
        c.coverage = candidate_category_coverage(c, category);
        if (c.coverage <= 0)
            continue;
        const std::wstring id_key = !c.app_id.empty()
                                        ? c.app_id
                                        : (L"n:" + shell_ascii_lower(c.name));
        if (!seen_ids.insert(id_key).second)
            continue;
        pool.push_back(std::move(c));
    }
    std::sort(pool.begin(), pool.end(), [](const DefaultAppCandidate& a,
                                           const DefaultAppCandidate& b) {
        if (a.coverage != b.coverage)
            return a.coverage > b.coverage;
        const int c = _wcsicmp(a.name.c_str(), b.name.c_str());
        if (c != 0)
            return c < 0;
        return a.app_id < b.app_id;
    });

    std::vector<DefaultAppCandidate> out;
    bool current_included = false;
    if (!current_progid.empty()) {
        for (const DefaultAppCandidate& c : pool) {
            if (candidate_has_progid(c, current_progid)) {
                out.push_back(c);
                current_included = true;
                break;
            }
        }
    }
    for (const DefaultAppCandidate& c : pool) {
        if (!out.empty() && current_included && c.app_id == out[0].app_id)
            continue;
        bool dup = false;
        for (const DefaultAppCandidate& e : out) {
            if (e.app_id == c.app_id || _wcsicmp(e.name.c_str(), c.name.c_str()) == 0) {
                dup = true;
                break;
            }
        }
        if (!dup)
            out.push_back(c);
        if (out.size() >= cap)
            break;
    }
    if (!current_progid.empty() && !current_included) {
        DefaultAppCandidate cur;
        cur.app_id = current_progid;
        cur.name = current_name.empty() ? current_progid : current_name;
        cur.exe_path = current_exe;
        cur.progid = current_progid;
        out.insert(out.begin(), cur);
    }
    if (out.size() > cap)
        out.resize(cap);
    return out;
}

AssocApplyPlan plan_category_apply(const DefaultAppCandidate& app, AppCategory category)
{
    AssocApplyPlan plan;
    for (const AssocDef& a : kAssocs) {
        if (a.category != category)
            continue;
        const std::wstring key = normalize_assoc_key(a.assoc, a.is_url);
        const std::wstring progid = candidate_progid_for(app, key, a.is_url);
        if (progid.empty()) {
            plan.skipped.push_back(key);
            continue;
        }
        plan.assocs.push_back(key);
        plan.progids.push_back(progid);
        plan.is_url.push_back(a.is_url);
    }
    return plan;
}

std::wstring summarize_current_default(const std::vector<std::wstring>& progids,
                                       const std::map<std::wstring, std::wstring>& progid_names,
                                       bool& mixed, int& distinct)
{
    mixed = false;
    distinct = 0;
    std::set<std::wstring> names;
    std::wstring first;
    for (const std::wstring& p : progids) {
        if (p.empty())
            continue;
        std::wstring label;
        auto it = progid_names.find(shell_ascii_lower(p));
        if (it != progid_names.end() && !it->second.empty())
            label = it->second;
        else
            label = p;
        if (names.insert(shell_ascii_lower(label)).second) {
            if (first.empty())
                first = label;
        }
    }
    distinct = static_cast<int>(names.size());
    if (distinct == 0)
        return L"Not set";
    if (distinct == 1)
        return first;
    mixed = true;
    return L"Mixed (" + std::to_wstring(distinct) + L" apps)";
}

std::wstring resolve_effective_progid(const std::wstring& userchoice_latest,
                                      const std::wstring& userchoice,
                                      const std::wstring& hkcu_classes,
                                      const std::wstring& hkcr)
{
    if (!userchoice_latest.empty())
        return userchoice_latest;
    if (!userchoice.empty())
        return userchoice;
    if (!hkcu_classes.empty())
        return hkcu_classes;
    return hkcr;
}

std::wstring encode_uri_component(const std::wstring& value)
{
    static const wchar_t kHex[] = L"0123456789ABCDEF";
    std::wstring out;
    auto append_byte = [&](uint8_t b) {
        const bool unreserved = (b >= 'A' && b <= 'Z') || (b >= 'a' && b <= 'z') ||
                                (b >= '0' && b <= '9') || b == '-' || b == '_' || b == '.' ||
                                b == '~';
        if (unreserved) {
            out.push_back(static_cast<wchar_t>(b));
        } else {
            out.push_back(L'%');
            out.push_back(kHex[(b >> 4) & 0xF]);
            out.push_back(kHex[b & 0xF]);
        }
    };
    for (size_t i = 0; i < value.size(); ++i) {
        uint32_t cp = static_cast<uint16_t>(value[i]);
        if (cp >= 0xD800 && cp <= 0xDBFF && i + 1 < value.size()) {
            const uint32_t lo = static_cast<uint16_t>(value[i + 1]);
            if (lo >= 0xDC00 && lo <= 0xDFFF) {
                cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                ++i;
            }
        }
        if (cp < 0x80) {
            append_byte(static_cast<uint8_t>(cp));
        } else if (cp < 0x800) {
            append_byte(static_cast<uint8_t>(0xC0 | (cp >> 6)));
            append_byte(static_cast<uint8_t>(0x80 | (cp & 0x3F)));
        } else if (cp < 0x10000) {
            append_byte(static_cast<uint8_t>(0xE0 | (cp >> 12)));
            append_byte(static_cast<uint8_t>(0x80 | ((cp >> 6) & 0x3F)));
            append_byte(static_cast<uint8_t>(0x80 | (cp & 0x3F)));
        } else {
            append_byte(static_cast<uint8_t>(0xF0 | (cp >> 18)));
            append_byte(static_cast<uint8_t>(0x80 | ((cp >> 12) & 0x3F)));
            append_byte(static_cast<uint8_t>(0x80 | ((cp >> 6) & 0x3F)));
            append_byte(static_cast<uint8_t>(0x80 | (cp & 0x3F)));
        }
    }
    return out;
}

std::wstring default_apps_settings_uri(const std::wstring& registered_name)
{
    std::wstring name = registered_name;
    while (!name.empty() && (name.front() == L' ' || name.front() == L'\t'))
        name.erase(name.begin());
    while (!name.empty() && (name.back() == L' ' || name.back() == L'\t'))
        name.pop_back();
    if (name.empty())
        return L"ms-settings:defaultapps";
    return L"ms-settings:defaultapps?registeredAppUser=" + encode_uri_component(name);
}

DefaultSettingsPlan plan_default_app_settings(const DefaultAppCandidate& app,
                                              AppCategory category)
{
    DefaultSettingsPlan plan;
    plan.registered_name = app.registered_name;
    plan.uri = default_apps_settings_uri(app.registered_name);
    const AssocApplyPlan assoc_plan = plan_category_apply(app, category);
    plan.assocs = assoc_plan.assocs;
    return plan;
}
