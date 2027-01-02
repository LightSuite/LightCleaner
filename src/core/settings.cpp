#include "settings.h"

#include <cwchar>

#include "schedule.h"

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

std::wstring lower_copy(std::wstring s)
{
    for (wchar_t& c : s) {
        if (c >= L'A' && c <= L'Z')
            c = static_cast<wchar_t>(c - L'A' + L'a');
    }
    return s;
}

std::wstring sanitize_value(const std::wstring& s)
{
    std::wstring out = s;
    for (wchar_t& c : out) {
        if (c == L'\r' || c == L'\n')
            c = L' ';
    }
    return trim_copy(out);
}

bool parse_bool(const std::wstring& raw, bool& out)
{
    const std::wstring v = lower_copy(trim_copy(raw));
    if (v == L"1" || v == L"true" || v == L"on") {
        out = true;
        return true;
    }
    if (v == L"0" || v == L"false" || v == L"off") {
        out = false;
        return true;
    }
    return false;
}

bool parse_int_clamped(const std::wstring& raw, int lo, int hi, int& out)
{
    const std::wstring v = trim_copy(raw);
    if (v.empty())
        return false;
    wchar_t* end = nullptr;
    const long long n = std::wcstoll(v.c_str(), &end, 10);
    if (end == v.c_str())
        return false;
    while (*end == L' ' || *end == L'\t')
        ++end;
    if (*end != L'\0')
        return false;
    long long clamped = n;
    if (clamped < lo)
        clamped = lo;
    if (clamped > hi)
        clamped = hi;
    out = static_cast<int>(clamped);
    return true;
}

void append_kv(std::wstring& out, const wchar_t* key, const std::wstring& value)
{
    out += key;
    out += L'=';
    out += sanitize_value(value);
    out += L'\n';
}

void append_kv(std::wstring& out, const wchar_t* key, int value)
{
    out += key;
    out += L'=';
    out += std::to_wstring(value);
    out += L'\n';
}

void append_kv(std::wstring& out, const wchar_t* key, bool value)
{
    out += key;
    out += value ? L"=1\n" : L"=0\n";
}

} // namespace

const ScheduleProfile* AppSettings::find_profile(const std::wstring& id) const
{
    for (const ScheduleProfile& p : profiles) {
        if (p.id == id)
            return &p;
    }
    return nullptr;
}

ScheduleProfile* AppSettings::find_profile(const std::wstring& id)
{
    for (ScheduleProfile& p : profiles) {
        if (p.id == id)
            return &p;
    }
    return nullptr;
}

std::wstring settings_to_ini(const AppSettings& s)
{
    std::wstring out;
    out += L"[settings]\n";
    append_kv(out, L"session_guard", s.session_guard);
    append_kv(out, L"recycle_user_data", s.recycle_user_data);
    append_kv(out, L"show_undetected", s.show_undetected);
    append_kv(out, L"tray_on_close", s.tray_on_close);
    append_kv(out, L"tray_mini_layout", s.tray_mini_layout);
    append_kv(out, L"autostart", s.autostart);
    append_kv(out, L"keep_registry_backups", s.keep_registry_backups);
    append_kv(out, L"suppress_alerts", s.suppress_alerts);
    append_kv(out, L"expert_mode", s.expert_mode);
    append_kv(out, L"shortcuts_prompted", s.shortcuts_prompted);
    append_kv(out, L"game_boost_game_mode", s.game_boost_game_mode);
    append_kv(out, L"game_boost_game_dvr", s.game_boost_game_dvr);
    append_kv(out, L"game_boost_mmcss", s.game_boost_mmcss);
    append_kv(out, L"game_boost_mouse", s.game_boost_mouse);
    append_kv(out, L"game_boost_hags", s.game_boost_hags);
    append_kv(out, L"game_boost_power", s.game_boost_power);
    append_kv(out, L"game_boost_multimedia", s.game_boost_multimedia);
    append_kv(out, L"game_boost_priority", s.game_boost_priority);
    append_kv(out, L"game_boost_background", s.game_boost_background);
    append_kv(out, L"log_keep_days", s.log_keep_days);
    append_kv(out, L"last_page", s.last_page);
    append_kv(out, L"nav_version", s.nav_version < 2 ? 2 : s.nav_version);
    append_kv(out, L"window_maximized", s.window_maximized);
    append_kv(out, L"window_x", s.window_x);
    append_kv(out, L"window_y", s.window_y);
    append_kv(out, L"window_w", s.window_w);
    append_kv(out, L"window_h", s.window_h);

    out += L"[enabled]\n";
    for (const std::wstring& id : s.enabled_rule_ids) {
        const std::wstring v = sanitize_value(id);
        if (v.empty())
            continue;
        out += L"rule=";
        out += v;
        out += L'\n';
    }

    out += L"[exclusions]\n";
    for (const std::wstring& line : s.exclusions) {
        const std::wstring v = sanitize_value(line);
        if (v.empty())
            continue;
        out += L"exclusion=";
        out += v;
        out += L'\n';
    }

    for (const ScheduleProfile& p : s.profiles) {
        out += L"[profile:";
        out += sanitize_value(p.id);
        out += L"]\n";
        append_kv(out, L"name", p.name);
        append_kv(out, L"enabled", p.enabled);
        append_kv(out, L"frequency", p.frequency);
        append_kv(out, L"hour", p.hour);
        append_kv(out, L"minute", p.minute);
        append_kv(out, L"every_days", p.every_days);
        append_kv(out, L"weekday_mask", p.weekday_mask);
        append_kv(out, L"logon_delay_min", p.logon_delay_min);
        append_kv(out, L"idle_min", p.idle_min);
        append_kv(out, L"skip_on_battery", p.skip_on_battery);
        append_kv(out, L"skip_fullscreen", p.skip_fullscreen);
        append_kv(out, L"notify", p.notify);
        for (const std::wstring& id : p.rule_ids) {
            const std::wstring v = sanitize_value(id);
            if (v.empty())
                continue;
            out += L"rule=";
            out += v;
            out += L'\n';
        }
    }
    return out;
}

AppSettings settings_from_ini(const std::wstring& text, bool* ok)
{
    AppSettings s;
    bool in_profile = false;
    bool profile_duplicate = false;
    ScheduleProfile profile;

    auto flush_profile = [&]() {
        if (in_profile && !profile_duplicate) {
            if (profile.name.empty())
                profile.name = L"Profile";
            schedule_profile_clamp(profile);
            s.profiles.push_back(profile);
        }
        in_profile = false;
        profile_duplicate = false;
        profile = ScheduleProfile();
    };

    enum class Section { None, Settings, Enabled, Exclusions, Profile };
    Section section = Section::None;

    size_t pos = (!text.empty() && text.front() == L'\xFEFF') ? 1 : 0;
    while (pos <= text.size()) {
        size_t nl = text.find(L'\n', pos);
        std::wstring line = (nl == std::wstring::npos) ? text.substr(pos) : text.substr(pos, nl - pos);
        if (nl == std::wstring::npos) {
            pos = text.size() + 1;
        } else {
            pos = nl + 1;
        }
        line = trim_copy(line);
        if (line.empty() || line.front() == L';' || line.front() == L'#')
            continue;
        if (line.front() == L'[') {
            if (line.back() != L']')
                continue;
            flush_profile();
            const std::wstring sec = trim_copy(line.substr(1, line.size() - 2));
            const std::wstring lower = lower_copy(sec);
            if (lower == L"settings") {
                section = Section::Settings;
            } else if (lower == L"enabled") {
                section = Section::Enabled;
            } else if (lower == L"exclusions") {
                section = Section::Exclusions;
            } else if (lower.compare(0, 8, L"profile:") == 0) {
                section = Section::Profile;
                const std::wstring id = trim_copy(sec.substr(8));
                if (!id.empty()) {
                    profile = ScheduleProfile();
                    profile.id = id;
                    in_profile = true;
                    profile_duplicate = false;
                    for (const ScheduleProfile& existing : s.profiles) {
                        if (existing.id == id) {
                            profile_duplicate = true;
                            break;
                        }
                    }
                } else {
                    in_profile = false;
                    profile_duplicate = true;
                }
            } else {
                section = Section::None;
            }
            continue;
        }
        const size_t eq = line.find(L'=');
        if (eq == std::wstring::npos)
            continue;
        const std::wstring key = lower_copy(trim_copy(line.substr(0, eq)));
        const std::wstring value = trim_copy(line.substr(eq + 1));
        if (section == Section::None)
            continue;
        if (section == Section::Settings) {
            if (key == L"session_guard") {
                parse_bool(value, s.session_guard);
            } else if (key == L"recycle_user_data") {
                parse_bool(value, s.recycle_user_data);
            } else if (key == L"show_undetected") {
                parse_bool(value, s.show_undetected);
            } else if (key == L"tray_on_close") {
                parse_bool(value, s.tray_on_close);
            } else if (key == L"tray_mini_layout") {
                parse_bool(value, s.tray_mini_layout);
            } else if (key == L"autostart") {
                parse_bool(value, s.autostart);
            } else if (key == L"keep_registry_backups") {
                parse_bool(value, s.keep_registry_backups);
            } else if (key == L"suppress_alerts") {
                parse_bool(value, s.suppress_alerts);
            } else if (key == L"expert_mode") {
                parse_bool(value, s.expert_mode);
            } else if (key == L"shortcuts_prompted") {
                parse_bool(value, s.shortcuts_prompted);
            } else if (key == L"game_boost_game_mode") {
                parse_bool(value, s.game_boost_game_mode);
            } else if (key == L"game_boost_game_dvr") {
                parse_bool(value, s.game_boost_game_dvr);
            } else if (key == L"game_boost_mmcss") {
                parse_bool(value, s.game_boost_mmcss);
            } else if (key == L"game_boost_mouse") {
                parse_bool(value, s.game_boost_mouse);
            } else if (key == L"game_boost_hags") {
                parse_bool(value, s.game_boost_hags);
            } else if (key == L"game_boost_power") {
                parse_bool(value, s.game_boost_power);
            } else if (key == L"game_boost_multimedia") {
                parse_bool(value, s.game_boost_multimedia);
            } else if (key == L"game_boost_priority") {
                parse_bool(value, s.game_boost_priority);
            } else if (key == L"game_boost_background") {
                parse_bool(value, s.game_boost_background);
            } else if (key == L"log_keep_days") {
                parse_int_clamped(value, 0, 3650, s.log_keep_days);
            } else if (key == L"last_page") {
                parse_int_clamped(value, 0, 9, s.last_page);
            } else if (key == L"nav_version") {
                parse_int_clamped(value, 1, 5, s.nav_version);
            } else if (key == L"window_maximized") {
                parse_bool(value, s.window_maximized);
            } else if (key == L"window_x") {
                parse_int_clamped(value, -100000, 100000, s.window_x);
            } else if (key == L"window_y") {
                parse_int_clamped(value, -100000, 100000, s.window_y);
            } else if (key == L"window_w") {
                parse_int_clamped(value, 0, 100000, s.window_w);
            } else if (key == L"window_h") {
                parse_int_clamped(value, 0, 100000, s.window_h);
            }
        } else if (section == Section::Enabled) {
            if (key == L"rule" && !value.empty())
                s.enabled_rule_ids.push_back(value);
        } else if (section == Section::Exclusions) {
            if (key == L"exclusion" && !value.empty())
                s.exclusions.push_back(value);
        } else if (section == Section::Profile) {
            if (!in_profile || profile_duplicate)
                continue;
            if (key == L"name") {
                profile.name = value;
            } else if (key == L"enabled") {
                parse_bool(value, profile.enabled);
            } else if (key == L"frequency") {
                parse_int_clamped(value, 0, 4, profile.frequency);
            } else if (key == L"hour") {
                parse_int_clamped(value, 0, 23, profile.hour);
            } else if (key == L"minute") {
                parse_int_clamped(value, 0, 59, profile.minute);
            } else if (key == L"every_days") {
                parse_int_clamped(value, 1, 365, profile.every_days);
            } else if (key == L"weekday_mask") {
                int mask = profile.weekday_mask;
                if (parse_int_clamped(value, 0, 127, mask))
                    profile.weekday_mask = mask;
            } else if (key == L"logon_delay_min") {
                parse_int_clamped(value, 0, 240, profile.logon_delay_min);
            } else if (key == L"idle_min") {
                parse_int_clamped(value, 1, 240, profile.idle_min);
            } else if (key == L"skip_on_battery") {
                parse_bool(value, profile.skip_on_battery);
            } else if (key == L"skip_fullscreen") {
                parse_bool(value, profile.skip_fullscreen);
            } else if (key == L"notify") {
                parse_bool(value, profile.notify);
            } else if (key == L"rule") {
                if (!value.empty())
                    profile.rule_ids.push_back(value);
            }
        }
    }
    flush_profile();

    // A placement is only usable when both dimensions were parsed.
    if (s.window_w <= 0 || s.window_h <= 0) {
        s.window_x = 0;
        s.window_y = 0;
        s.window_w = 0;
        s.window_h = 0;
    }

    if (ok)
        *ok = true;
    return s;
}

ScheduleProfile make_default_profile()
{
    ScheduleProfile p;
    p.id = L"daily";
    p.name = L"Daily clean";
    p.enabled = false;
    p.frequency = 0;
    p.hour = 3;
    p.minute = 0;
    p.every_days = 3;
    p.weekday_mask = 0x7F;
    p.logon_delay_min = 5;
    p.idle_min = 10;
    p.skip_on_battery = true;
    p.skip_fullscreen = true;
    p.notify = true;
    p.rule_ids.clear();
    return p;
}

std::wstring make_profile_id(const std::wstring& name, const std::vector<ScheduleProfile>& existing)
{
    std::wstring slug;
    for (wchar_t c : name) {
        if (c >= L'A' && c <= L'Z')
            c = static_cast<wchar_t>(c - L'A' + L'a');
        if ((c >= L'a' && c <= L'z') || (c >= L'0' && c <= L'9')) {
            slug.push_back(c);
        } else if (!slug.empty() && slug.back() != L'-') {
            slug.push_back(L'-');
        }
    }
    while (!slug.empty() && slug.back() == L'-')
        slug.pop_back();
    if (slug.empty())
        slug = L"profile";

    auto taken = [&](const std::wstring& id) {
        if (id == L"new")
            return true;
        for (const ScheduleProfile& p : existing) {
            if (p.id == id)
                return true;
        }
        return false;
    };

    if (!taken(slug))
        return slug;
    for (int n = 2;; ++n) {
        const std::wstring candidate = slug + L"-" + std::to_wstring(n);
        if (!taken(candidate))
            return candidate;
    }
}
