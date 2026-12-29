#include "levels.h"

#include <algorithm>
#include <cwctype>

namespace {

struct CuratedApp {
    const wchar_t* key;
    const wchar_t* name;
    const wchar_t* category;
    const wchar_t* id_prefix;
    const wchar_t* tokens[6]; // nullptr-terminated phrase list
};

const CuratedApp kCurated[] = {
    { L"windows", L"Windows", L"Windows", L"windows.", { L"windows", nullptr } },
    { L"google-chrome", L"Google Chrome", L"Browsers", L"chrome.", { L"google chrome", nullptr } },
    { L"microsoft-edge", L"Microsoft Edge", L"Browsers", L"edge.", { L"microsoft edge", nullptr } },
    { L"brave", L"Brave", L"Browsers", L"brave.", { L"brave", nullptr } },
    { L"opera", L"Opera", L"Browsers", L"opera.", { L"opera", nullptr } },
    { L"vivaldi", L"Vivaldi", L"Browsers", L"vivaldi.", { L"vivaldi", nullptr } },
    { L"mozilla-firefox", L"Mozilla Firefox", L"Browsers", L"firefox.", { L"mozilla firefox", nullptr } },
    { L"spotify", L"Spotify", L"Applications", L"spotify.", { L"spotify", nullptr } },
    { L"discord", L"Discord", L"Applications", L"discord.", { L"discord", nullptr } },
    { L"steam", L"Steam", L"Applications", L"steam.", { L"steam", nullptr } },
    { L"slack", L"Slack", L"Applications", L"slack.", { L"slack", nullptr } },
    { L"whatsapp", L"WhatsApp", L"Applications", L"whatsapp.", { L"whatsapp", nullptr } },
    { L"telegram", L"Telegram", L"Applications", L"telegram.", { L"telegram desktop", L"telegram", nullptr } },
    { L"vscode", L"Visual Studio Code", L"Applications", L"vscode.",
      { L"visual studio code", L"vs code", L"vscode", nullptr } },
    { L"obs-studio", L"OBS Studio", L"Applications", L"obs.", { L"obs studio", nullptr } },
    { L"microsoft-office", L"Microsoft Office", L"Applications", L"office.",
      { L"microsoft office", L"ms office", nullptr } },
};

std::wstring lower_ascii(const std::wstring& s)
{
    std::wstring out = s;
    for (wchar_t& ch : out) {
        if (ch >= L'A' && ch <= L'Z')
            ch = static_cast<wchar_t>(ch - L'A' + L'a');
    }
    return out;
}

bool is_alnum(wchar_t ch)
{
    return (ch >= L'a' && ch <= L'z') || (ch >= L'0' && ch <= L'9');
}

bool contains_phrase(const std::wstring& haystack_lower, const wchar_t* phrase)
{
    std::wstring p = lower_ascii(phrase);
    if (p.empty())
        return false;
    size_t pos = 0;
    while ((pos = haystack_lower.find(p, pos)) != std::wstring::npos) {
        bool left_ok = pos == 0 || !is_alnum(haystack_lower[pos - 1]);
        size_t end = pos + p.size();
        bool right_ok = end >= haystack_lower.size() || !is_alnum(haystack_lower[end]);
        if (left_ok && right_ok)
            return true;
        pos = end;
    }
    return false;
}

std::wstring trim_spaces(const std::wstring& s)
{
    size_t a = 0, b = s.size();
    while (a < b && (s[a] == L' ' || s[a] == L'\t'))
        ++a;
    while (b > a && (s[b - 1] == L' ' || s[b - 1] == L'\t'))
        --b;
    return s.substr(a, b - a);
}

std::wstring slugify(const std::wstring& s)
{
    std::wstring out;
    bool last_dash = false;
    for (wchar_t ch : lower_ascii(s)) {
        if (is_alnum(ch)) {
            out.push_back(ch);
            last_dash = false;
        } else if (!out.empty() && !last_dash) {
            out.push_back(L'-');
            last_dash = true;
        }
    }
    while (!out.empty() && out.back() == L'-')
        out.pop_back();
    return out;
}

bool is_generic_group(const std::wstring& g)
{
    static const wchar_t* kGeneric[] = { L"windows", L"applications", L"internet", L"multimedia",
                                         L"utilities", L"games", L"browsers", L"custom", L"microsoft store" };
    std::wstring lower = lower_ascii(g);
    for (const wchar_t* item : kGeneric) {
        if (lower == item)
            return true;
    }
    return false;
}

std::wstring strip_browser_suffix(const std::wstring& name)
{
    std::wstring out = trim_spaces(name);
    static const wchar_t* kSuffixes[] = { L" web browser", L" browser", L" internet browser" };
    std::wstring lower = lower_ascii(out);
    for (const wchar_t* suffix : kSuffixes) {
        size_t len = wcslen(suffix);
        if (lower.size() > len && lower.compare(lower.size() - len, len, suffix) == 0) {
            out = trim_spaces(out.substr(0, out.size() - len));
            break;
        }
    }
    return out;
}

std::wstring strip_category_words(std::wstring name)
{
    static const wchar_t* kWords[] = {
        L"caches", L"cache", L"cookies", L"cookie", L"history", L"settings", L"setting", L"logs", L"log",
        L"data", L"sessions", L"session", L"files", L"file", L"folders", L"folder", L"temp", L"temporary",
        L"recent", L"lists", L"list", L"preferences", L"extensions", L"extension", L"downloads", L"download",
        L"storage", L"autofill", L"search", L"engine", L"engines", L"telemetry", L"crash", L"reports",
        L"updates", L"update", L"backup", L"backups", L"installers", L"installer", L"old", L"uninstall",
        L"shortcuts", L"shortcut", L"icons", L"icon", L"thumbnails", L"thumbnail", L"saved", L"passwords",
        L"password", L"form", L"forms", L"web", L"browsing", L"database", L"databases", L"registry",
        L"config", L"configuration", L"profiles", L"profile", L"and", L"the"
    };
    bool changed = true;
    while (changed) {
        changed = false;
        name = trim_spaces(name);
        std::wstring lower = lower_ascii(name);
        size_t last_space = lower.rfind(L' ');
        std::wstring last_word = last_space == std::wstring::npos ? lower : lower.substr(last_space + 1);
        for (const wchar_t* w : kWords) {
            if (last_word == w) {
                name = trim_spaces(name.substr(0, last_space == std::wstring::npos ? 0 : last_space));
                changed = true;
                break;
            }
        }
    }
    return trim_spaces(name);
}

std::wstring derive_external_app_name(const Rule& rule)
{
    std::wstring group = strip_browser_suffix(rule.group);
    if (!group.empty() && !is_generic_group(group))
        return group;
    std::wstring name = rule_label_text(rule);
    if (name.empty())
        name = rule.section;
    size_t dash = name.find(L" - ");
    if (dash != std::wstring::npos)
        name = name.substr(0, dash);
    name = strip_category_words(name);
    if (name.empty() || name.size() > 48)
        return group.empty() ? rule.category : group;
    return name;
}

const CuratedApp* curated_by_key(const std::wstring& key);

const CuratedApp* match_curated(const Rule& rule)
{
    // Winapp2 Windows components (LangSecRef 3025) all join the curated
    // Windows app bucket instead of becoming dozens of one-rule apps.
    if (rule.category == L"Windows")
        return curated_by_key(L"windows");
    std::wstring hay = lower_ascii(rule.section + L" " + rule_label_text(rule) + L" " + rule.group);
    for (const CuratedApp& app : kCurated) {
        if (wcscmp(app.key, L"windows") == 0)
            continue;
        // Do not pull game entries (SteamWorld Dig, ...) into app buckets;
        // Steam's own entries keep "Steam" as the section prefix.
        if (rule.category == L"Games" && wcscmp(app.key, L"steam") != 0)
            continue;
        if (wcscmp(app.key, L"steam") == 0 && rule.category == L"Games") {
            if (contains_phrase(hay, L"steam") && rule.section.size() >= 5 &&
                lower_ascii(rule.section).compare(0, 5, L"steam") == 0)
                return &app;
            continue;
        }
        for (const wchar_t* token : app.tokens) {
            if (!token)
                break;
            if (contains_phrase(hay, token))
                return &app;
        }
    }
    return nullptr;
}

const CuratedApp* curated_by_key(const std::wstring& key)
{
    for (const CuratedApp& app : kCurated) {
        if (key == app.key)
            return &app;
    }
    return nullptr;
}

} // namespace

void apply_app_groups(std::vector<Rule>& rules)
{
    for (Rule& rule : rules) {
        rule.app_key.clear();
        rule.app_name.clear();
        // Undetected entries never appear in app groups; skip the derived
        // name/slug allocations for thousands of inactive Winapp2 rows.
        if (!rule.detected)
            continue;
        if (rule.source == RuleSource::Builtin) {
            std::wstring id = rule.id;
            size_t colon = id.find(L':');
            if (colon != std::wstring::npos)
                id = id.substr(colon + 1);
            std::wstring lower = lower_ascii(id);
            for (const CuratedApp& app : kCurated) {
                std::wstring prefix = app.id_prefix;
                if (lower.size() > prefix.size() && lower.compare(0, prefix.size(), prefix) == 0) {
                    rule.app_key = app.key;
                    rule.app_name = app.name;
                    break;
                }
            }
            if (rule.app_key.empty()) {
                // Builtin rule whose Id= has an unexpected prefix: fall back to
                // the category bucket.
                rule.app_name = rule.category.empty() ? L"Windows" : rule.category;
                rule.app_key = slugify(rule.app_name);
            }
            continue;
        }
        const CuratedApp* curated = match_curated(rule);
        if (curated) {
            rule.app_key = curated->key;
            rule.app_name = curated->name;
        } else {
            rule.app_name = derive_external_app_name(rule);
            rule.app_key = slugify(rule.app_name);
            if (rule.app_key.empty()) {
                rule.app_name = rule.category.empty() ? L"Other" : rule.category;
                rule.app_key = slugify(rule.app_name);
            }
        }
    }
}

bool rule_is_available(const Rule& rule)
{
    return rule.detected;
}

std::vector<AppGroup> build_app_groups(const std::vector<Rule>& rules, bool available_only,
                                       bool include_non_featured)
{
    std::vector<AppGroup> groups;
    auto find_group = [&](const std::wstring& key) -> AppGroup* {
        for (AppGroup& g : groups) {
            if (g.key == key)
                return &g;
        }
        return nullptr;
    };
    for (size_t i = 0; i < rules.size(); ++i) {
        const Rule& rule = rules[i];
        if (rule.app_key.empty())
            continue;
        if (available_only && !rule_is_available(rule))
            continue;
        bool curated = curated_by_key(rule.app_key) != nullptr;
        if (!curated && !include_non_featured)
            continue;
        // Standard-mode groups (available_only) never contain Winapp3 rules,
        // and aggressive rules (not reachable through levels) are left out too
        // so apps with nothing selectable do not show up as empty rows.
        if (rule.source == RuleSource::Winapp3 && (available_only || !include_non_featured))
            continue;
        if (available_only && rule.risk == RiskClass::Aggressive)
            continue;
        AppGroup* group = find_group(rule.app_key);
        if (!group) {
            AppGroup g;
            g.key = rule.app_key;
            g.name = rule.app_name;
            g.category = curated ? curated_by_key(rule.app_key)->category : rule.category;
            g.featured = curated;
            groups.push_back(std::move(g));
            group = &groups.back();
        }
        group->rule_indices.push_back(i);
        if (rule.source == RuleSource::Builtin)
            group->featured = true;
    }
    std::sort(groups.begin(), groups.end(), [](const AppGroup& a, const AppGroup& b) {
        int ca = a.category == L"Windows" ? 0 : a.category == L"Browsers" ? 1 : a.category == L"Applications" ? 2 : 3;
        int cb = b.category == L"Windows" ? 0 : b.category == L"Browsers" ? 1 : b.category == L"Applications" ? 2 : 3;
        if (ca != cb)
            return ca < cb;
        if (a.featured != b.featured)
            return a.featured; // curated (built-in) apps first
        return lower_ascii(a.name) < lower_ascii(b.name);
    });
    return groups;
}

LevelChange level_selection_for_group(const AppGroup& group, const std::vector<Rule>& rules, CleanLevel level)
{
    LevelChange change;
    for (size_t idx : group.rule_indices) {
        if (idx >= rules.size())
            continue;
        const Rule& rule = rules[idx];
        if (!rule_is_available(rule))
            continue;
        if (rule.source == RuleSource::Winapp3 || rule.risk == RiskClass::Aggressive)
            continue;
        bool want = false;
        switch (level) {
        case CleanLevel::Off: want = false; break;
        case CleanLevel::Minimal: want = rule.risk == RiskClass::Safe; break;
        case CleanLevel::Standard: want = rule.risk == RiskClass::Safe || rule.risk == RiskClass::Privacy; break;
        case CleanLevel::Full: want = rule.risk != RiskClass::Aggressive; break;
        }
        if (want) {
            change.enable_ids.push_back(rule.id);
            if (rule.risk == RiskClass::Session) {
                change.includes_session = true;
                ++change.session_rule_count;
            }
        } else {
            change.disable_ids.push_back(rule.id);
        }
    }
    return change;
}

int derive_group_level(const AppGroup& group, const std::vector<Rule>& rules,
                       const std::vector<std::wstring>& enabled_ids)
{
    auto is_on = [&](const std::wstring& id) {
        return std::find(enabled_ids.begin(), enabled_ids.end(), id) != enabled_ids.end();
    };
    std::vector<std::wstring> safe, privacy, session;
    bool any_enabled_other = false;
    for (size_t idx : group.rule_indices) {
        if (idx >= rules.size())
            continue;
        const Rule& rule = rules[idx];
        if (!rule_is_available(rule))
            continue;
        if (rule.source == RuleSource::Winapp3 || rule.risk == RiskClass::Aggressive) {
            if (is_on(rule.id))
                any_enabled_other = true;
            continue;
        }
        if (rule.risk == RiskClass::Safe)
            safe.push_back(rule.id);
        else if (rule.risk == RiskClass::Privacy)
            privacy.push_back(rule.id);
        else if (rule.risk == RiskClass::Session)
            session.push_back(rule.id);
    }
    std::vector<std::wstring> enabled;
    for (const auto& list : { &safe, &privacy, &session }) {
        for (const std::wstring& id : *list) {
            if (is_on(id))
                enabled.push_back(id);
        }
    }
    if (enabled.empty())
        return any_enabled_other ? -1 : 0;
    if (any_enabled_other)
        return -1;
    std::vector<std::wstring> s1 = safe;
    std::vector<std::wstring> s2 = safe;
    s2.insert(s2.end(), privacy.begin(), privacy.end());
    std::vector<std::wstring> s3 = s2;
    s3.insert(s3.end(), session.begin(), session.end());
    auto same_set = [](std::vector<std::wstring> a, std::vector<std::wstring> b) {
        std::sort(a.begin(), a.end());
        std::sort(b.begin(), b.end());
        return a == b;
    };
    if (!session.empty() && same_set(enabled, s3))
        return 3;
    if (!privacy.empty() && same_set(enabled, s2))
        return 2;
    if (!safe.empty() && same_set(enabled, s1))
        return 1;
    return -1;
}

const wchar_t* clean_level_name(CleanLevel level)
{
    switch (level) {
    case CleanLevel::Off: return L"Off";
    case CleanLevel::Minimal: return L"Minimal";
    case CleanLevel::Standard: return L"Standard";
    case CleanLevel::Full: return L"Full";
    }
    return L"Off";
}

const wchar_t* clean_level_short(CleanLevel level)
{
    switch (level) {
    case CleanLevel::Off: return L"Off";
    case CleanLevel::Minimal: return L"1 Minimal";
    case CleanLevel::Standard: return L"2 Standard";
    case CleanLevel::Full: return L"3 Full";
    }
    return L"Off";
}
