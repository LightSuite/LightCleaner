#pragma once

#include <string>
#include <vector>

struct ScheduleProfile {
    std::wstring id;          // stable ascii slug ([a-z0-9_-])
    std::wstring name;
    bool enabled = false;
    int frequency = 0;        // 0 daily, 1 every N days, 2 weekly, 3 at logon, 4 idle
    int hour = 3;
    int minute = 0;
    int every_days = 3;
    int weekday_mask = 0x7F;  // bit 0 Sunday .. bit 6 Saturday
    int logon_delay_min = 5;
    int idle_min = 10;
    bool skip_on_battery = true;
    bool skip_fullscreen = true;
    bool notify = true;
    std::vector<std::wstring> rule_ids; // chosen rule ids snapshot
};

struct AppSettings {
    bool session_guard = true;
    bool recycle_user_data = true;
    bool show_undetected = false;
    bool tray_on_close = true;
    bool tray_mini_layout = true; // left-click tray opens the compact flyout
    bool autostart = false;
    bool keep_registry_backups = true;
    bool suppress_alerts = false; // skip confirmation/alert popups for rule & level changes
    bool expert_mode = false; // false = Standard (app levels), true = Expert (all rules)
    bool shortcuts_prompted = false; // first-run shortcut offer shown/answered
    // Optional Game boost selection on the Boost page (persisted per item).
    bool game_boost_game_mode = true;
    bool game_boost_game_dvr = true;
    bool game_boost_mmcss = true;
    bool game_boost_mouse = true;
    bool game_boost_hags = false;
    bool game_boost_power = true;
    bool game_boost_multimedia = true;
    bool game_boost_priority = true;
    bool game_boost_background = false;
    int log_keep_days = 30;
    int last_page = 0;
    int nav_version = 1; // 2 = Boost, 3 = Optimize, 4 = Debloat, 5 = Integrations inserted
    // Window placement (physical outer rect of the normal/restored window).
    // A zero width/height means no placement has been saved yet.
    bool window_maximized = false;
    int window_x = 0;
    int window_y = 0;
    int window_w = 0;
    int window_h = 0;

    std::vector<std::wstring> enabled_rule_ids; // checked rules (persisted)
    std::vector<std::wstring> exclusions;       // user exclusion lines
    std::vector<ScheduleProfile> profiles;

    const ScheduleProfile* find_profile(const std::wstring& id) const;
    ScheduleProfile* find_profile(const std::wstring& id);
};

// Line-based INI:
//   [settings] key=value scalars
//   [enabled]  rule=<id>
//   [exclusions] exclusion=<line>
//   [profile:<id>] scalars + rule=<id> lines
std::wstring settings_to_ini(const AppSettings& s);
AppSettings settings_from_ini(const std::wstring& text, bool* ok = nullptr);

// Default profile used for the first scheduled clean.
ScheduleProfile make_default_profile();
// Makes a unique ascii slug id from a display name (falls back to "profile").
std::wstring make_profile_id(const std::wstring& name, const std::vector<ScheduleProfile>& existing);
