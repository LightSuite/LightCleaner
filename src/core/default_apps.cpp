#include "default_apps.h"

#include <algorithm>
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

std::wstring serialize_assoc_backup(const std::map<std::wstring, std::wstring>& entries)
{
    std::wstring out = L"[Assoc]\n";
    for (const auto& kv : entries) {
        if (kv.first.empty())
            continue;
        out += kv.first;
        out += L'=';
        std::wstring value = kv.second;
        for (wchar_t& c : value) {
            if (c == L'\r' || c == L'\n')
                c = L' ';
        }
        out += value;
        out += L'\n';
    }
    return out;
}

bool parse_assoc_backup(const std::wstring& text, std::map<std::wstring, std::wstring>& out)
{
    out.clear();
    bool in_assoc = false;
    bool saw_section = false;
    size_t pos = 0;
    while (pos <= text.size()) {
        size_t end = text.find(L'\n', pos);
        if (end == std::wstring::npos)
            end = text.size();
        std::wstring line = text.substr(pos, end - pos);
        if (!line.empty() && line.back() == L'\r')
            line.pop_back();
        pos = end + 1;
        while (!line.empty() && (line.front() == L' ' || line.front() == L'\t'))
            line.erase(line.begin());
        if (line.empty() || line[0] == L';' || line[0] == L'#')
            continue;
        if (line.front() == L'[') {
            const size_t close = line.find(L']');
            const std::wstring name = close == std::wstring::npos ? line.substr(1)
                                                                   : line.substr(1, close - 1);
            in_assoc = _wcsicmp(name.c_str(), L"Assoc") == 0;
            if (in_assoc)
                saw_section = true;
            continue;
        }
        if (!in_assoc)
            continue;
        const size_t eq = line.find(L'=');
        if (eq == std::wstring::npos)
            continue;
        std::wstring key = line.substr(0, eq);
        std::wstring value = line.substr(eq + 1);
        while (!key.empty() && (key.back() == L' ' || key.back() == L'\t'))
            key.pop_back();
        while (!value.empty() && (value.front() == L' ' || value.front() == L'\t'))
            value.erase(value.begin());
        while (!value.empty() && (value.back() == L' ' || value.back() == L'\t'))
            value.pop_back();
        if (key.empty())
            continue;
        out[shell_ascii_lower(key)] = value;
        if (end == text.size())
            break;
    }
    return saw_section;
}
