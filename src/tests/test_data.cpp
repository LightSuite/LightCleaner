#include <windows.h>

#include <ctime>
#include <string>
#include <vector>

#include "format.h"
#include "report.h"
#include "schedule.h"
#include "scan_types.h"
#include "settings.h"
#include "startup_logic.h"
#include "test_util.h"
#include "uninstall_logic.h"
#include "update.h"
#include "window_placement.h"

namespace {

std::wstring test_env(const wchar_t* name)
{
    wchar_t buf[4096];
    const DWORD n = GetEnvironmentVariableW(name, buf, sizeof(buf) / sizeof(buf[0]));
    if (n == 0 || n >= sizeof(buf) / sizeof(buf[0]))
        return std::wstring();
    return std::wstring(buf, n);
}

long long local_epoch(int year, int mon, int day, int hour, int min, int sec)
{
    struct tm t {};
    t.tm_year = year - 1900;
    t.tm_mon = mon - 1;
    t.tm_mday = day;
    t.tm_hour = hour;
    t.tm_min = min;
    t.tm_sec = sec;
    t.tm_isdst = -1;
    return static_cast<long long>(mktime(&t));
}

struct LocalFields {
    int year = 0;
    int mon = 0;
    int day = 0;
    int hour = 0;
    int min = 0;
    int wday = 0;
};

LocalFields local_fields(long long unix_utc)
{
    LocalFields f;
    const time_t t = static_cast<time_t>(unix_utc);
    struct tm tmv;
    if (localtime_s(&tmv, &t) == 0) {
        f.year = tmv.tm_year + 1900;
        f.mon = tmv.tm_mon + 1;
        f.day = tmv.tm_mday;
        f.hour = tmv.tm_hour;
        f.min = tmv.tm_min;
        f.wday = tmv.tm_wday;
    }
    return f;
}

bool contains_str(const std::vector<std::wstring>& list, const std::wstring& value)
{
    for (const std::wstring& s : list) {
        if (s == value)
            return true;
    }
    return false;
}

void test_settings()
{
    // Default profile.
    const ScheduleProfile def = make_default_profile();
    CHECK(def.id == L"daily");
    CHECK(def.name == L"Daily clean");
    CHECK(!def.enabled);
    CHECK(def.frequency == 0);
    CHECK(def.hour == 3);
    CHECK(def.minute == 0);
    CHECK(def.every_days == 3);
    CHECK(def.weekday_mask == 0x7F);
    CHECK(def.logon_delay_min == 5);
    CHECK(def.idle_min == 10);
    CHECK(def.skip_on_battery);
    CHECK(def.skip_fullscreen);
    CHECK(def.notify);
    CHECK(def.rule_ids.empty());

    // Round trip.
    AppSettings s;
    s.session_guard = false;
    s.recycle_user_data = false;
    s.show_undetected = true;
    s.tray_on_close = false;
    s.autostart = true;
    s.keep_registry_backups = false;
    s.log_keep_days = 90;
    s.last_page = 3;
    s.game_boost_mouse = false;
    s.game_boost_hags = true;
    s.game_boost_background = true;
    s.enabled_rule_ids.push_back(L"builtin:Temp");
    s.enabled_rule_ids.push_back(L"winapp2:Foo = Bar Baz");
    s.exclusions.push_back(L"PATH|C:\\Temp|*.log");
    s.exclusions.push_back(L"REG|HKCU\\Software\\Vendor\\App");
    ScheduleProfile p = make_default_profile();
    p.enabled = true;
    p.frequency = 2;
    p.hour = 4;
    p.minute = 30;
    p.weekday_mask = 0x0A;
    p.rule_ids.push_back(L"winapp2:Chrome = Cookies");
    s.profiles.push_back(p);
    ScheduleProfile p2 = make_default_profile();
    p2.id = L"weekly";
    p2.name = L"Weekly clean";
    p2.frequency = 1;
    p2.every_days = 7;
    s.profiles.push_back(p2);

    const std::wstring ini = settings_to_ini(s);
    CHECK(ini.find(L"[settings]") != std::wstring::npos);
    CHECK(ini.find(L"session_guard=0") != std::wstring::npos);
    CHECK(ini.find(L"autostart=1") != std::wstring::npos);
    CHECK(ini.find(L"log_keep_days=90") != std::wstring::npos);
    CHECK(ini.find(L"game_boost_mouse=0") != std::wstring::npos);
    CHECK(ini.find(L"game_boost_hags=1") != std::wstring::npos);
    CHECK(ini.find(L"[enabled]") != std::wstring::npos);
    CHECK(ini.find(L"rule=winapp2:Foo = Bar Baz") != std::wstring::npos);
    CHECK(ini.find(L"[exclusions]") != std::wstring::npos);
    CHECK(ini.find(L"exclusion=REG|HKCU\\Software\\Vendor\\App") != std::wstring::npos);
    CHECK(ini.find(L"[profile:daily]") != std::wstring::npos);
    CHECK(ini.find(L"[profile:weekly]") != std::wstring::npos);

    bool ok = false;
    const AppSettings r = settings_from_ini(ini, &ok);
    CHECK(ok);
    CHECK(!r.session_guard);
    CHECK(!r.recycle_user_data);
    CHECK(r.show_undetected);
    CHECK(!r.tray_on_close);
    CHECK(r.autostart);
    CHECK(!r.keep_registry_backups);
    CHECK(r.log_keep_days == 90);
    CHECK(r.last_page == 3);
    CHECK(!r.game_boost_mouse);
    CHECK(r.game_boost_hags);
    CHECK(r.game_boost_background);
    CHECK(r.game_boost_game_mode && r.game_boost_game_dvr && r.game_boost_mmcss);
    CHECK(r.game_boost_power && r.game_boost_multimedia && r.game_boost_priority);
    CHECK(r.enabled_rule_ids.size() == 2);
    CHECK(r.enabled_rule_ids.size() == 2 && r.enabled_rule_ids[0] == L"builtin:Temp");
    CHECK(r.enabled_rule_ids.size() == 2 && r.enabled_rule_ids[1] == L"winapp2:Foo = Bar Baz");
    CHECK(r.exclusions.size() == 2);
    CHECK(r.exclusions.size() == 2 && r.exclusions[0] == L"PATH|C:\\Temp|*.log");
    CHECK(r.profiles.size() == 2);
    const ScheduleProfile* dp = r.find_profile(L"daily");
    CHECK(dp != nullptr);
    if (dp) {
        CHECK(dp->name == L"Daily clean");
        CHECK(dp->enabled);
        CHECK(dp->frequency == 2);
        CHECK(dp->hour == 4);
        CHECK(dp->minute == 30);
        CHECK(dp->weekday_mask == 0x0A);
        CHECK(dp->rule_ids.size() == 1 && dp->rule_ids[0] == L"winapp2:Chrome = Cookies");
    }
    CHECK(r.find_profile(L"missing") == nullptr);

    // Sanitize on write.
    AppSettings dirty;
    dirty.enabled_rule_ids.push_back(L"  rule one  \n");
    dirty.enabled_rule_ids.push_back(L"bad\r\nid");
    dirty.exclusions.push_back(L" PATH|C:\\x\nsecond ");
    const std::wstring dirty_ini = settings_to_ini(dirty);
    bool dok = false;
    const AppSettings dr = settings_from_ini(dirty_ini, &dok);
    CHECK(dok);
    CHECK(dr.enabled_rule_ids.size() == 2);
    CHECK(dr.enabled_rule_ids.size() == 2 && dr.enabled_rule_ids[0] == L"rule one");
    CHECK(dr.enabled_rule_ids.size() == 2 && dr.enabled_rule_ids[1] == L"bad  id");
    CHECK(dr.exclusions.size() == 1 && dr.exclusions[0] == L"PATH|C:\\x second");

    // Tolerant parsing, clamping, defaults, duplicates, comments, BOM.
    const std::wstring messy =
        L"\xFEFF; comment line\r\n"
        L"# another comment\r\n"
        L"[unknown]\r\n"
        L"rule=ignored\r\n"
        L"[settings]\r\n"
        L"\r\n"
        L"session_guard=off\r\n"
        L"recycle_user_data=TRUE\r\n"
        L"show_undetected=On\r\n"
        L"tray_on_close=false\r\n"
        L"autostart=1\r\n"
        L"keep_registry_backups=0\r\n"
        L"log_keep_days=99999\r\n"
        L"last_page=99\r\n"
        L"unknown_key=123\r\n"
        L"[enabled]\r\n"
        L"rule=first = with = equals\r\n"
        L"other=skip\r\n"
        L"rule=\r\n"
        L"[exclusions]\r\n"
        L"exclusion=PATH|C:\\Foo|bar=baz\r\n"
        L"[profile:]\r\n"
        L"name=Skipped missing id\r\n"
        L"[profile:p1]\r\n"
        L"name=\r\n"
        L"enabled=yes\r\n"
        L"frequency=9\r\n"
        L"hour=99\r\n"
        L"minute=-5\r\n"
        L"every_days=0\r\n"
        L"weekday_mask=0\r\n"
        L"logon_delay_min=999\r\n"
        L"idle_min=0\r\n"
        L"skip_on_battery=off\r\n"
        L"skip_fullscreen=OFF\r\n"
        L"notify=False\r\n"
        L"rule=one=two\r\n"
        L"bogus=value\r\n"
        L"[profile:p1]\r\n"
        L"name=Duplicate ignored\r\n"
        L"[profile:p2]\r\n"
        L"name=Second\n"
        L"frequency=2\n"
        L"weekday_mask=200\n"
        L"hour=5\n"
        L"minute=6\n"
        L"logon_delay_min=-10\n"
        L"idle_min=500\n";
    bool mok = false;
    const AppSettings m = settings_from_ini(messy, &mok);
    CHECK(mok);
    CHECK(!m.session_guard);
    CHECK(m.recycle_user_data);
    CHECK(m.show_undetected);
    CHECK(!m.tray_on_close);
    CHECK(m.autostart);
    CHECK(!m.keep_registry_backups);
    CHECK(m.log_keep_days == 3650);
    CHECK(m.last_page == 9);
    CHECK(m.enabled_rule_ids.size() == 1 && m.enabled_rule_ids[0] == L"first = with = equals");
    CHECK(m.exclusions.size() == 1 && m.exclusions[0] == L"PATH|C:\\Foo|bar=baz");
    CHECK(m.profiles.size() == 2);
    if (m.profiles.size() == 2) {
        const ScheduleProfile& q = m.profiles[0];
        CHECK(q.id == L"p1");
        CHECK(q.name == L"Profile");
        CHECK(q.enabled == false);
        CHECK(q.frequency == 4);
        CHECK(q.hour == 23);
        CHECK(q.minute == 0);
        CHECK(q.every_days == 1);
        CHECK(q.weekday_mask == 0x7F);
        CHECK(q.logon_delay_min == 240);
        CHECK(q.idle_min == 1);
        CHECK(!q.skip_on_battery);
        CHECK(!q.skip_fullscreen);
        CHECK(!q.notify);
        CHECK(q.rule_ids.size() == 1 && q.rule_ids[0] == L"one=two");
        const ScheduleProfile& q2 = m.profiles[1];
        CHECK(q2.id == L"p2");
        CHECK(q2.name == L"Second");
        CHECK(q2.frequency == 2);
        CHECK(q2.weekday_mask == 0x7F);
        CHECK(q2.hour == 5);
        CHECK(q2.minute == 6);
        CHECK(q2.logon_delay_min == 0);
        CHECK(q2.idle_min == 240);
    }
    // Empty text: defaults, ok true.
    bool eok = false;
    const AppSettings e = settings_from_ini(L"", &eok);
    CHECK(eok);
    CHECK(e.session_guard);
    CHECK(e.recycle_user_data);
    CHECK(!e.show_undetected);
    CHECK(e.tray_on_close);
    CHECK(!e.autostart);
    CHECK(e.keep_registry_backups);
    CHECK(e.log_keep_days == 30);
    CHECK(e.last_page == 0);
    CHECK(e.profiles.empty());

    // find_profile non-const mutates.
    AppSettings f;
    f.profiles.push_back(make_default_profile());
    ScheduleProfile* fp = f.find_profile(L"daily");
    CHECK(fp != nullptr);
    if (fp)
        fp->name = L"Changed";
    CHECK(f.profiles.size() == 1 && f.profiles[0].name == L"Changed");
    CHECK(f.find_profile(L"nope") == nullptr);

    // make_profile_id.
    std::vector<ScheduleProfile> existing;
    CHECK(make_profile_id(L"Daily Clean", existing) == L"daily-clean");
    CHECK(make_profile_id(L"  Hello!! World  ", existing) == L"hello-world");
    CHECK(make_profile_id(L"---", existing) == L"profile");
    CHECK(make_profile_id(L"", existing) == L"profile");
    CHECK(make_profile_id(L"a--b", existing) == L"a-b");
    CHECK(make_profile_id(L"A_B", existing) == L"a-b");
    CHECK(make_profile_id(L"123", existing) == L"123");
    CHECK(make_profile_id(L"new", existing) == L"new-2");
    CHECK(make_profile_id(L"NEW", existing) == L"new-2");
    ScheduleProfile ex;
    ex.id = L"daily";
    existing.push_back(ex);
    CHECK(make_profile_id(L"Daily", existing) == L"daily-2");
    ex.id = L"daily-2";
    existing.push_back(ex);
    CHECK(make_profile_id(L"Daily", existing) == L"daily-3");

    // Window placement persistence round-trip + malformed placement reset.
    AppSettings wp;
    wp.window_maximized = true;
    wp.window_x = -120;
    wp.window_y = 40;
    wp.window_w = 1180;
    wp.window_h = 760;
    const std::wstring wp_ini = settings_to_ini(wp);
    CHECK(wp_ini.find(L"window_maximized=1") != std::wstring::npos);
    CHECK(wp_ini.find(L"window_w=1180") != std::wstring::npos);
    const AppSettings wpr = settings_from_ini(wp_ini);
    CHECK(wpr.window_maximized);
    CHECK(wpr.window_x == -120 && wpr.window_y == 40);
    CHECK(wpr.window_w == 1180 && wpr.window_h == 760);
    const AppSettings wp_bad = settings_from_ini(L"[settings]\nwindow_x=100\nwindow_y=100\nwindow_w=0\nwindow_h=500\n");
    CHECK(wp_bad.window_x == 0 && wp_bad.window_y == 0);
    CHECK(wp_bad.window_w == 0 && wp_bad.window_h == 0);
    CHECK(!wp_bad.window_maximized);

    // Pure clamp helper: off-screen, oversized, undersized and default rects.
    int x = 5000, y = -3000, w = 1180, h = 760;
    window_placement_clamp(x, y, w, h, 0, 0, 1920, 1040, 1000, 640, 1180, 760);
    CHECK(x == 740 && y == 0 && w == 1180 && h == 760);
    x = 100; y = 100; w = 4000; h = 3000;
    window_placement_clamp(x, y, w, h, 0, 0, 1920, 1040, 1000, 640, 1180, 760);
    CHECK(x == 0 && y == 0 && w == 1920 && h == 1040);
    x = 10; y = 20; w = 200; h = 100;
    window_placement_clamp(x, y, w, h, 100, 50, 2020, 1090, 1000, 640, 1180, 760);
    CHECK(x == 100 && y == 50 && w == 1000 && h == 640);
    x = 300; y = 400; w = 0; h = 0;
    window_placement_clamp(x, y, w, h, 0, 0, 1920, 1040, 1000, 640, 1180, 760);
    CHECK(x == 300 && y == 280 && w == 1180 && h == 760);
    // Work area smaller than the minimum: fill the work area, never overflow.
    x = -50; y = -50; w = 1500; h = 900;
    window_placement_clamp(x, y, w, h, 0, 0, 800, 600, 1000, 640, 1180, 760);
    CHECK(x == 0 && y == 0 && w == 800 && h == 600);
}

void test_schedule()
{
    CHECK(std::wstring(schedule_frequency_name(0)) == L"Daily");
    CHECK(std::wstring(schedule_frequency_name(1)) == L"Every N days");
    CHECK(std::wstring(schedule_frequency_name(2)) == L"Weekly");
    CHECK(std::wstring(schedule_frequency_name(3)) == L"At logon");
    CHECK(std::wstring(schedule_frequency_name(4)) == L"When idle");

    ScheduleProfile p;
    p.frequency = -3;
    p.hour = 30;
    p.minute = -1;
    p.every_days = 0;
    p.weekday_mask = 0;
    p.logon_delay_min = -5;
    p.idle_min = 0;
    schedule_profile_clamp(p);
    CHECK(p.frequency == 0);
    CHECK(p.hour == 23);
    CHECK(p.minute == 0);
    CHECK(p.every_days == 1);
    CHECK(p.weekday_mask == 0x7F);
    CHECK(p.logon_delay_min == 0);
    CHECK(p.idle_min == 1);

    p.frequency = 99;
    p.hour = -4;
    p.minute = 99;
    p.every_days = 999;
    p.weekday_mask = 200;
    p.logon_delay_min = 999;
    p.idle_min = 999;
    schedule_profile_clamp(p);
    CHECK(p.frequency == 4);
    CHECK(p.hour == 0);
    CHECK(p.minute == 59);
    CHECK(p.every_days == 365);
    CHECK(p.weekday_mask == 0x7F);
    CHECK(p.logon_delay_min == 240);
    CHECK(p.idle_min == 240);

    p.weekday_mask = 0x0A;
    schedule_profile_clamp(p);
    CHECK(p.weekday_mask == 0x0A);

    // Validation.
    ScheduleProfile v = make_default_profile();
    v.id = L"test";
    CHECK(schedule_profile_error(v).empty());
    v.name.clear();
    CHECK(!schedule_profile_error(v).empty());
    v.name = std::wstring(65, L'a');
    CHECK(!schedule_profile_error(v).empty());
    v.name = L"OK";
    v.id.clear();
    CHECK(!schedule_profile_error(v).empty());
    v.id = L"x";
    v.frequency = 5;
    CHECK(!schedule_profile_error(v).empty());
    v.frequency = 0;
    v.hour = 24;
    CHECK(!schedule_profile_error(v).empty());
    v.hour = 3;
    v.minute = 60;
    CHECK(!schedule_profile_error(v).empty());
    v.minute = 0;
    v.frequency = 1;
    v.every_days = 0;
    CHECK(!schedule_profile_error(v).empty());
    v.every_days = 366;
    CHECK(!schedule_profile_error(v).empty());
    v.every_days = 3;
    CHECK(schedule_profile_error(v).empty());
    v.frequency = 2;
    v.weekday_mask = 0;
    CHECK(!schedule_profile_error(v).empty());
    v.weekday_mask = 0x7F;
    CHECK(schedule_profile_error(v).empty());
    v.frequency = 3;
    v.logon_delay_min = 241;
    CHECK(!schedule_profile_error(v).empty());
    v.logon_delay_min = 240;
    CHECK(schedule_profile_error(v).empty());
    v.frequency = 4;
    v.idle_min = 0;
    CHECK(!schedule_profile_error(v).empty());
    v.idle_min = 241;
    CHECK(!schedule_profile_error(v).empty());
    v.idle_min = 1;
    CHECK(schedule_profile_error(v).empty());

    // Summaries.
    ScheduleProfile sp = make_default_profile();
    sp.frequency = 0;
    sp.hour = 3;
    sp.minute = 0;
    CHECK(schedule_summary_text(sp) == L"Daily at 03:00");
    sp.hour = 0;
    sp.minute = 5;
    CHECK(schedule_summary_text(sp) == L"Daily at 00:05");
    sp.frequency = 1;
    sp.every_days = 1;
    sp.hour = 4;
    sp.minute = 5;
    CHECK(schedule_summary_text(sp) == L"Every day at 04:05");
    sp.every_days = 3;
    sp.hour = 3;
    sp.minute = 0;
    CHECK(schedule_summary_text(sp) == L"Every 3 days at 03:00");
    sp.frequency = 2;
    sp.weekday_mask = (1 << 1) | (1 << 3);
    sp.hour = 4;
    sp.minute = 30;
    CHECK(schedule_summary_text(sp) == L"Weekly on Mon, Wed at 04:30");
    sp.weekday_mask = 0x7F;
    CHECK(schedule_summary_text(sp) == L"Weekly on Sun, Mon, Tue, Wed, Thu, Fri, Sat at 04:30");
    sp.frequency = 3;
    sp.logon_delay_min = 5;
    CHECK(schedule_summary_text(sp) == L"At logon (+5 min)");
    sp.frequency = 4;
    sp.idle_min = 10;
    CHECK(schedule_summary_text(sp) == L"When idle for 10 min");

    ScheduleProfile tp = make_default_profile();
    tp.name = L"Nightly";
    CHECK(task_name_for_profile(tp) == L"LightCleaner Auto Clean - Nightly");

    // Next run: disabled / unsupported frequencies.
    ScheduleProfile n = make_default_profile();
    n.id = L"n";
    n.enabled = false;
    n.frequency = 0;
    const long long now_noon = local_epoch(2026, 12, 24, 12, 0, 0);
    CHECK(now_noon > 0);
    CHECK(schedule_next_run_unix(n, now_noon) == 0);
    n.enabled = true;
    n.frequency = 3;
    CHECK(schedule_next_run_unix(n, now_noon) == 0);
    n.frequency = 4;
    CHECK(schedule_next_run_unix(n, now_noon) == 0);

    // Daily: past time -> next day.
    n.frequency = 0;
    n.hour = 3;
    n.minute = 0;
    long long next = schedule_next_run_unix(n, now_noon);
    CHECK(next > now_noon);
    CHECK(next == local_epoch(2026, 12, 25, 3, 0, 0));
    LocalFields lf = local_fields(next);
    CHECK(lf.year == 2026 && lf.mon == 12 && lf.day == 25 && lf.hour == 3 && lf.min == 0);

    // Daily: future time -> today.
    const long long now_early = local_epoch(2026, 12, 24, 2, 0, 0);
    next = schedule_next_run_unix(n, now_early);
    CHECK(next > now_early);
    CHECK(next == local_epoch(2026, 12, 24, 3, 0, 0));

    // Daily: exactly at the time -> tomorrow (strictly after now).
    const long long now_exact = local_epoch(2026, 12, 24, 3, 0, 0);
    next = schedule_next_run_unix(n, now_exact);
    CHECK(next > now_exact);
    CHECK(next == local_epoch(2026, 12, 25, 3, 0, 0));

    // Every N days: past -> today + N days; future -> today.
    n.frequency = 1;
    n.every_days = 3;
    n.hour = 3;
    n.minute = 0;
    next = schedule_next_run_unix(n, now_noon);
    CHECK(next > now_noon);
    CHECK(next == local_epoch(2026, 12, 27, 3, 0, 0));
    lf = local_fields(next);
    CHECK(lf.hour == 3 && lf.min == 0 && lf.day == 27);
    next = schedule_next_run_unix(n, now_early);
    CHECK(next == local_epoch(2026, 12, 24, 3, 0, 0));

    // Weekly: target weekday two days ahead.
    n.frequency = 2;
    n.hour = 4;
    n.minute = 30;
    const LocalFields nowf = local_fields(now_noon);
    const int target = (nowf.wday + 2) % 7;
    n.weekday_mask = 1 << target;
    next = schedule_next_run_unix(n, now_noon);
    CHECK(next > now_noon);
    lf = local_fields(next);
    CHECK(lf.wday == target);
    CHECK(lf.hour == 4 && lf.min == 30);
    CHECK(next <= now_noon + 8LL * 24 * 3600);

    // Weekly: same weekday later today -> today.
    const long long now_ten = local_epoch(2026, 12, 24, 10, 0, 0);
    const LocalFields tenf = local_fields(now_ten);
    n.weekday_mask = 1 << tenf.wday;
    n.hour = 11;
    n.minute = 15;
    next = schedule_next_run_unix(n, now_ten);
    CHECK(next == local_epoch(2026, 12, 24, 11, 15, 0));
    CHECK(next > now_ten);

    // Weekly: same weekday earlier time -> next week.
    n.hour = 9;
    n.minute = 0;
    next = schedule_next_run_unix(n, now_ten);
    CHECK(next == local_epoch(2026, 12, 31, 9, 0, 0));
    CHECK(local_fields(next).wday == tenf.wday);

    // Weekly with empty mask -> no next run.
    n.weekday_mask = 0;
    CHECK(schedule_next_run_unix(n, now_ten) == 0);
}

void test_format()
{
    CHECK(format_bytes(0) == L"0 B");
    CHECK(format_bytes(1) == L"1 B");
    CHECK(format_bytes(1023) == L"1023 B");
    CHECK(format_bytes(1024) == L"1.0 KB");
    CHECK(format_bytes(1536) == L"1.5 KB");
    CHECK(format_bytes(12800) == L"12.5 KB");
    CHECK(format_bytes(100ULL * 1024 * 1024) == L"100 MB");
    CHECK(format_bytes(412ULL * 1024 * 1024) == L"412 MB");
    CHECK(format_bytes(1536ULL * 1024 * 1024) == L"1.5 GB");
    CHECK(format_bytes(1024ULL * 1024 * 1024 + 200ULL * 1024 * 1024) == L"1.2 GB");
    CHECK(format_bytes(1024ULL * 1024 * 1024 * 1024) == L"1.0 TB");

    CHECK(format_count(0) == L"0");
    CHECK(format_count(999) == L"999");
    CHECK(format_count(1000) == L"1,000");
    CHECK(format_count(1203) == L"1,203");
    CHECK(format_count(1234567) == L"1,234,567");

    CHECK(format_duration_ms(0) == L"0 ms");
    CHECK(format_duration_ms(500) == L"500 ms");
    CHECK(format_duration_ms(999) == L"999 ms");
    CHECK(format_duration_ms(1000) == L"1.0 s");
    CHECK(format_duration_ms(1400) == L"1.4 s");
    CHECK(format_duration_ms(12300) == L"12.3 s");
    CHECK(format_duration_ms(60000) == L"1m 00s");
    CHECK(format_duration_ms(65000) == L"1m 05s");
    CHECK(format_duration_ms(3599000) == L"59m 59s");
    CHECK(format_duration_ms(3661000) == L"1h 01m");
    CHECK(format_duration_ms(3720000) == L"1h 02m");
    CHECK(format_duration_ms(-5) == L"0 ms");

    const long long t = local_epoch(2026, 12, 24, 3, 5, 9);
    CHECK(format_local_datetime(t) == L"2026-12-24 03:05");
    CHECK(format_local_date(t) == L"2026-12-24");
    CHECK(format_local_time(t) == L"03:05");
    const std::wstring now = now_local_datetime_string();
    CHECK(now.size() == 16);
    if (now.size() == 16) {
        CHECK(now[4] == L'-' && now[7] == L'-' && now[10] == L' ' && now[13] == L':');
    }
    const std::wstring slug = timestamp_slug_now();
    CHECK(slug.size() == 15);
    if (slug.size() == 15) {
        CHECK(slug[8] == L'-');
    }
}

void test_report()
{
    CHECK(csv_escape(L"") == L"");
    CHECK(csv_escape(L"plain") == L"plain");
    CHECK(csv_escape(L"a,b") == L"\"a,b\"");
    CHECK(csv_escape(L"a\"b") == L"\"a\"\"b\"");
    CHECK(csv_escape(L"a\nb") == L"\"a\nb\"");
    CHECK(csv_escape(L"a\rb") == L"\"a\rb\"");

    CleanReport r;
    r.timestamp = L"2026-12-24 03:00:00";
    r.mode = L"schedule:Daily clean";
    r.bytes = 100;
    r.cleaned = 3;
    r.skipped = 1;
    r.failed = 0;
    r.elapsed_ms = 1400;
    CleanReportRule rr;
    rr.rule_id = L"builtin:temp";
    rr.name = L"Temp files";
    rr.bytes = 60;
    rr.cleaned = 2;
    rr.skipped = 1;
    rr.failed = 0;
    r.rules.push_back(rr);
    rr.rule_id = L"winapp2:a = b";
    rr.name = L"App, \"quoted\"";
    rr.bytes = 40;
    rr.cleaned = 1;
    rr.skipped = 0;
    rr.failed = 0;
    r.rules.push_back(rr);

    const std::wstring csv = report_to_csv(r);
    const std::wstring header = L"timestamp,mode,rule_id,rule,bytes,cleaned,skipped,failed,elapsed_ms\r\n";
    CHECK(csv.compare(0, header.size(), header) == 0);
    CHECK(csv.find(L"2026-12-24 03:00:00,schedule:Daily clean,builtin:temp,Temp files,60,2,1,0,\r\n") != std::wstring::npos);
    CHECK(csv.find(L"\"App, \"\"quoted\"\"\"") != std::wstring::npos);
    CHECK(csv.find(L"2026-12-24 03:00:00,schedule:Daily clean,TOTAL,Total,100,3,1,0,1400\r\n") != std::wstring::npos);
    CHECK(csv.find(L'\n') != std::wstring::npos);

    unsigned long long bytes = 0;
    size_t cleaned = 0;
    size_t skipped = 0;
    size_t failed = 0;
    CHECK(report_parse_last_totals(csv, bytes, cleaned, skipped, failed));
    CHECK(bytes == 100);
    CHECK(cleaned == 3);
    CHECK(skipped == 1);
    CHECK(failed == 0);
    CHECK(!report_parse_last_totals(L"timestamp,mode,rule_id\r\n", bytes, cleaned, skipped, failed));
    CHECK(!report_parse_last_totals(L"", bytes, cleaned, skipped, failed));
    CHECK(!report_parse_last_totals(L"a,b,TOTAL,Total,notanumber,1,2,3\r\n", bytes, cleaned, skipped, failed));

    // Last TOTAL row wins in a multi-run log.
    const std::wstring multi = csv + csv;
    CleanReport r2 = r;
    r2.bytes = 999;
    r2.cleaned = 7;
    r2.skipped = 8;
    r2.failed = 9;
    r2.elapsed_ms = 50;
    const std::wstring csv2 = csv + report_to_csv(r2);
    CHECK(report_parse_last_totals(csv2, bytes, cleaned, skipped, failed));
    CHECK(bytes == 999 && cleaned == 7 && skipped == 8 && failed == 9);
    CHECK(report_parse_last_totals(multi, bytes, cleaned, skipped, failed));
    CHECK(bytes == 100);

    const std::wstring text = report_to_text(r);
    CHECK(text.find(L"LightCleaner clean log\r\n") == 0);
    CHECK(text.find(L"Timestamp: 2026-12-24 03:00:00\r\n") != std::wstring::npos);
    CHECK(text.find(L"Mode: schedule:Daily clean\r\n") != std::wstring::npos);
    CHECK(text.find(L"Rules (sorted by bytes freed, largest first):") != std::wstring::npos);
    CHECK(text.find(L"1. Temp files\r\n") != std::wstring::npos);
    CHECK(text.find(L"2. App, \"quoted\"\r\n") != std::wstring::npos);
    CHECK(text.find(L"   id: winapp2:a = b\r\n") != std::wstring::npos);
    CHECK(text.find(L"   freed 40 B  \u00B7  cleaned 1") != std::wstring::npos);

    CleanReport sum;
    sum.bytes = 412ULL * 1024 * 1024;
    sum.cleaned = 1203;
    sum.skipped = 12;
    sum.failed = 0;
    sum.elapsed_ms = 1400;
    CHECK(report_summary_line(sum) == L"Cleaned 412 MB (1,203 items), skipped 12, failed 0 in 1.4 s");
}

void test_startup()
{
    CHECK(startup_approval_enabled(std::vector<unsigned char>()));
    CHECK(startup_approval_enabled(std::vector<unsigned char>{0x02}));
    CHECK(startup_approval_enabled(std::vector<unsigned char>{0x06, 0x00}));
    CHECK(!startup_approval_enabled(std::vector<unsigned char>{0x03}));
    CHECK(startup_approval_enabled(std::vector<unsigned char>{0x01}));
    CHECK(startup_approval_enabled(std::vector<unsigned char>{0x99, 0x03}));

    const std::vector<unsigned char> on = startup_approval_bytes(true);
    const std::vector<unsigned char> off = startup_approval_bytes(false);
    CHECK(on.size() == 12);
    CHECK(off.size() == 12);
    if (on.size() == 12) {
        CHECK(on[0] == 0x02);
        bool rest_zero = true;
        for (size_t i = 1; i < on.size(); ++i)
            rest_zero = rest_zero && on[i] == 0;
        CHECK(rest_zero);
    }
    if (off.size() == 12) {
        CHECK(off[0] == 0x03);
        bool rest_zero = true;
        for (size_t i = 1; i < off.size(); ++i)
            rest_zero = rest_zero && off[i] == 0;
        CHECK(rest_zero);
    }
    CHECK(startup_approval_enabled(on));
    CHECK(!startup_approval_enabled(off));

    CHECK(startup_command_exe(L"\"C:\\Program Files\\App\\a.exe\" --flag") == L"C:\\Program Files\\App\\a.exe");
    CHECK(startup_command_exe(L"C:\\App\\a.exe --flag") == L"C:\\App\\a.exe");
    CHECK(startup_command_exe(L"  ctfmon.exe  ") == L"ctfmon.exe");
    CHECK(startup_command_exe(L"  ctfmon.exe /background") == L"ctfmon.exe");
    CHECK(startup_command_exe(L"\"C:\\NoClose\\a.exe") == L"C:\\NoClose\\a.exe");
    CHECK(startup_command_exe(L"\"\" --flag").empty());
    CHECK(startup_command_exe(L"").empty());
    CHECK(startup_command_exe(L"   ").empty());

    CHECK(startup_location_is_machine(L"HKLM Run"));
    CHECK(startup_location_is_machine(L"hklm runonce (32-bit)"));
    CHECK(startup_location_is_machine(L"Startup folder (common)"));
    CHECK(!startup_location_is_machine(L"HKCU Run"));
    CHECK(!startup_location_is_machine(L"Startup folder (user)"));

    CHECK(startup_location_order(L"HKCU Run") == 0);
    CHECK(startup_location_order(L"HKCU RunOnce") == 1);
    CHECK(startup_location_order(L"HKLM Run") == 2);
    CHECK(startup_location_order(L"HKLM RunOnce") == 3);
    CHECK(startup_location_order(L"HKLM Run (32-bit)") == 4);
    CHECK(startup_location_order(L"HKLM RunOnce (32-bit)") == 5);
    CHECK(startup_location_order(L"Startup folder (user)") == 6);
    CHECK(startup_location_order(L"Startup folder (common)") == 7);
    CHECK(startup_location_order(L"Something Else") == 8);
    CHECK(startup_location_order(L"hkcu run") == 0);
    CHECK(startup_location_order(L"HKLM RunOnce (32-bit)") == 5);

    CHECK(make_startup_id(L"HKCU Run", L"HKCU\\Software\\Microsoft\\Windows\\CurrentVersion\\Run", L"OneDrive", L"")
          == L"HKCU Run|HKCU\\Software\\Microsoft\\Windows\\CurrentVersion\\Run|OneDrive");
    CHECK(make_startup_id(L"Startup folder (user)", L"C:\\Users\\X\\Startup", L"", L"C:\\Users\\X\\Startup\\a.lnk")
          == L"Startup folder (user)|C:\\Users\\X\\Startup|C:\\Users\\X\\Startup\\a.lnk");
    CHECK(make_startup_id(L"loc", L"", L"name", L"") == L"loc|name");
    CHECK(make_startup_id(L"", L"", L"", L"").empty());
}

void test_uninstall()
{
    InstalledProgram prog;
    prog.display_name = L"Notepad++";
    std::vector<std::wstring> toks = uninstall_name_tokens(prog);
    CHECK(contains_str(toks, L"notepad"));
    CHECK(toks.size() == 1);

    prog.display_name = L"Google Chrome";
    prog.publisher = L"Google Inc.";
    toks = uninstall_name_tokens(prog);
    // Publisher names and generic multi-product vendors never become tokens:
    // "Google Update" must not match Chrome's %LocalAppData%\Google.
    CHECK(!contains_str(toks, L"google"));
    CHECK(contains_str(toks, L"chrome"));
    CHECK(contains_str(toks, L"googlechrome"));
    CHECK(!contains_str(toks, L"inc"));
    CHECK(!contains_str(toks, L"google inc"));

    prog.display_name = L"Microsoft Windows Software";
    prog.publisher = L"Microsoft Corporation";
    toks = uninstall_name_tokens(prog);
    CHECK(toks.size() == 1 && toks[0] == L"microsoftwindowssoftware");
    CHECK(!contains_str(toks, L"microsoft"));
    CHECK(!contains_str(toks, L"windows"));
    CHECK(!contains_str(toks, L"software"));
    CHECK(!contains_str(toks, L"corporation"));

    prog.display_name = L"Foo Foo Bar";
    prog.publisher = L"Foo";
    toks = uninstall_name_tokens(prog);
    size_t foo_count = 0;
    for (const std::wstring& t : toks) {
        if (t == L"foo")
            ++foo_count;
    }
    CHECK(foo_count == 0); // 3-char words are too broad for heuristics
    CHECK(contains_str(toks, L"foofoobar"));

    prog.display_name = L"alpha bravo charlie delta echo foxtrot golf hotel india juliet kilo lima mike";
    prog.publisher = L"acme";
    toks = uninstall_name_tokens(prog);
    CHECK(toks.size() == 8); // capped, publisher ignored

    prog.display_name = L"Tiny Tool";
    prog.publisher = L"Acme";
    toks = uninstall_name_tokens(prog);
    CHECK(!contains_str(toks, L"acme")); // publisher never used for guessing
    CHECK(contains_str(toks, L"tiny"));

    prog.display_name = L"My App";
    prog.publisher = L"";
    toks = uninstall_name_tokens(prog);
    CHECK(contains_str(toks, L"myapp"));

    // leftover_name_matches
    CHECK(leftover_name_matches(L"Spotify", std::vector<std::wstring>{L"spotify"}));
    CHECK(leftover_name_matches(L"Spotify Cache", std::vector<std::wstring>{L"spotify"}));
    CHECK(leftover_name_matches(L"NOTEPAD++", std::vector<std::wstring>{L"notepad"}));
    CHECK(!leftover_name_matches(L"Photos", std::vector<std::wstring>{L"spotify"}));
    CHECK(!leftover_name_matches(L"Spotify", std::vector<std::wstring>()));
    CHECK(!leftover_name_matches(L"", std::vector<std::wstring>{L"spotify"}));
    CHECK(leftover_name_matches(L"Foo", std::vector<std::wstring>{L"foo"}));   // exact name always matches
    CHECK(!leftover_name_matches(L"Foobar", std::vector<std::wstring>{L"foo"}));
    CHECK(leftover_name_matches(L"DBeaverData", std::vector<std::wstring>{L"dbeaver"})); // product prefix
    CHECK(!leftover_name_matches(L"Google", std::vector<std::wstring>{L"chrome"}));     // no substring match

    // normalize_uninstall_command
    InstalledProgram u;
    u.uninstall_string = L"MsiExec.exe /I{1234-ABCD}";
    CHECK(normalize_uninstall_command(u) == L"MsiExec.exe /X{1234-ABCD}");
    u.uninstall_string = L"MsiExec.exe /i {GUID} /qn";
    CHECK(normalize_uninstall_command(u) == L"MsiExec.exe /X {GUID} /qn");
    u.uninstall_string = L"  msiexec /I{abc}  ";
    CHECK(normalize_uninstall_command(u) == L"msiexec /X{abc}");
    u.uninstall_string = L"MsiExec.exe /X{GUID}";
    CHECK(normalize_uninstall_command(u) == L"MsiExec.exe /X{GUID}");
    u.uninstall_string = L"\"C:\\App\\uninstall.exe\" /S";
    CHECK(normalize_uninstall_command(u) == L"\"C:\\App\\uninstall.exe\" /S");
    u.uninstall_string.clear();
    u.quiet_uninstall_string = L"MsiExec.exe /I{GUID}";
    CHECK(normalize_uninstall_command(u) == L"MsiExec.exe /X{GUID}");
    u.quiet_uninstall_string.clear();
    CHECK(normalize_uninstall_command(u).empty());

    // uninstall_program_is_listable
    InstalledProgram l;
    CHECK(!uninstall_program_is_listable(l));
    l.display_name = L"   ";
    CHECK(!uninstall_program_is_listable(l));
    l.display_name = L"My App";
    l.uninstall_string = L"uninstall.exe";
    CHECK(uninstall_program_is_listable(l));
    l.system_component = true;
    CHECK(!uninstall_program_is_listable(l));
    l.system_component = false;
    l.display_name = L"Update for My App";
    CHECK(!uninstall_program_is_listable(l));
    l.display_name = L"Security Update for Windows";
    CHECK(!uninstall_program_is_listable(l));
    l.display_name = L"Hotfix for Something";
    CHECK(!uninstall_program_is_listable(l));
    l.display_name = L"Definition Update for Defender";
    CHECK(!uninstall_program_is_listable(l));
    l.display_name = L"KB123456";
    CHECK(!uninstall_program_is_listable(l));
    l.display_name = L"kb1234567";
    CHECK(!uninstall_program_is_listable(l));
    l.display_name = L"kb12345";
    CHECK(uninstall_program_is_listable(l));
    l.display_name = L"My App";
    l.uninstall_string.clear();
    l.quiet_uninstall_string.clear();
    l.install_location.clear();
    CHECK(!uninstall_program_is_listable(l));
    l.install_location = L"C:\\Program Files\\My App";
    CHECK(uninstall_program_is_listable(l));
    l.install_location.clear();
    l.quiet_uninstall_string = L"msiexec /x{GUID}";
    CHECK(uninstall_program_is_listable(l));

    // leftover_path_forbidden
    const std::wstring sys_drive = test_env(L"SystemDrive");
    const std::wstring win_dir = test_env(L"WinDir");
    const std::wstring prog_files = test_env(L"ProgramFiles");
    const std::wstring prog_files_x86 = test_env(L"ProgramFiles(x86)");
    const std::wstring prog_data = test_env(L"ProgramData");
    const std::wstring app_data = test_env(L"AppData");
    const std::wstring local_app_data = test_env(L"LocalAppData");
    const std::wstring user_profile = test_env(L"UserProfile");
    const std::wstring public_dir = test_env(L"Public");
    CHECK(!sys_drive.empty());
    CHECK(!win_dir.empty());
    CHECK(!user_profile.empty());

    CHECK(leftover_path_forbidden(L""));
    CHECK(leftover_path_forbidden(L"   "));
    CHECK(leftover_path_forbidden(L"C:\\Temp\\*"));
    CHECK(leftover_path_forbidden(L"C:\\Temp\\a?.txt"));
    CHECK(leftover_path_forbidden(sys_drive + L"\\Temp\\..\\Windows"));
    CHECK(leftover_path_forbidden(user_profile + L"\\..\\Windows"));
    CHECK(leftover_path_forbidden(L"relative\\path"));
    CHECK(leftover_path_forbidden(sys_drive + L"\\"));
    CHECK(leftover_path_forbidden(sys_drive + L"\\OnlyOne"));
    if (!win_dir.empty()) {
        CHECK(leftover_path_forbidden(win_dir));
        CHECK(leftover_path_forbidden(win_dir + L"\\System32"));
        CHECK(leftover_path_forbidden(win_dir + L"\\System32\\drivers\\x.sys"));
        CHECK(leftover_path_forbidden(win_dir + L"\\SysWOW64"));
        CHECK(leftover_path_forbidden(win_dir + L"\\Sysnative"));
        CHECK(leftover_path_forbidden(win_dir + L"\\WinSxS"));
        CHECK(leftover_path_forbidden(win_dir + L"\\Boot"));
        CHECK(leftover_path_forbidden(win_dir + L"\\Fonts"));
        CHECK(leftover_path_forbidden(win_dir + L"\\Fonts\\arial.ttf"));
        CHECK(!leftover_path_forbidden(win_dir + L"\\Temp\\leftover.tmp"));
        CHECK(!leftover_path_forbidden(L"%WinDir%\\Temp\\x.tmp"));
        CHECK(leftover_path_forbidden(L"%WinDir%\\System32"));
    }
    if (!prog_files.empty()) {
        CHECK(leftover_path_forbidden(prog_files));
        CHECK(!leftover_path_forbidden(prog_files + L"\\LightCleanerTestApp"));
    }
    if (!prog_files_x86.empty()) {
        CHECK(leftover_path_forbidden(prog_files_x86));
        CHECK(!leftover_path_forbidden(prog_files_x86 + L"\\LightCleanerTestApp"));
    }
    if (!prog_data.empty()) {
        CHECK(leftover_path_forbidden(prog_data));
        CHECK(!leftover_path_forbidden(prog_data + L"\\LightCleanerTestApp"));
    }
    if (!app_data.empty()) {
        CHECK(leftover_path_forbidden(app_data));
        CHECK(!leftover_path_forbidden(app_data + L"\\LightCleanerTestApp"));
    }
    if (!local_app_data.empty()) {
        CHECK(leftover_path_forbidden(local_app_data));
        CHECK(!leftover_path_forbidden(local_app_data + L"\\LightCleanerTestApp"));
    }
    if (!user_profile.empty()) {
        CHECK(leftover_path_forbidden(user_profile));
        CHECK(!leftover_path_forbidden(user_profile + L"\\LightCleanerTestApp"));
        static const wchar_t* const known[] = {
            L"Desktop", L"Documents", L"Downloads", L"Pictures", L"Music", L"Videos"};
        for (const wchar_t* folder : known) {
            CHECK(leftover_path_forbidden(user_profile + L"\\" + folder));
            CHECK(!leftover_path_forbidden(user_profile + L"\\" + folder + L"\\LightCleanerTestApp"));
        }
    }
    if (!public_dir.empty()) {
        CHECK(leftover_path_forbidden(public_dir));
        CHECK(!leftover_path_forbidden(public_dir + L"\\LightCleanerTestApp"));
    }
    if (!sys_drive.empty()) {
        CHECK(leftover_path_forbidden(sys_drive + L"\\Users"));
        CHECK(leftover_path_forbidden(sys_drive + L"\\Windows\\system32"));
        CHECK(!leftover_path_forbidden(sys_drive + L"\\LightCleanerTestRoot\\Sub"));
        CHECK(leftover_path_forbidden(sys_drive + L"\\Test\\..\\Windows\\System32"));
    }
    if (!win_dir.empty()) {
        std::wstring mixed = win_dir;
        for (wchar_t& c : mixed) {
            if (c >= L'a' && c <= L'z')
                c = static_cast<wchar_t>(c - L'a' + L'A');
        }
        CHECK(leftover_path_forbidden(mixed + L"\\SyStEm32"));
    }
    const std::wstring temp = test_env(L"TEMP");
    if (!temp.empty()) {
        CHECK(!leftover_path_forbidden(temp + L"\\LightCleaner-test-leftover"));
        CHECK(!leftover_path_forbidden(L"%TEMP%\\LightCleaner-test-leftover"));
    }

    // leftover_reg_forbidden
    CHECK(leftover_reg_forbidden(L""));
    CHECK(leftover_reg_forbidden(L"   "));
    CHECK(!leftover_reg_forbidden(L"HKCU\\Software\\Vendor\\App"));
    CHECK(!leftover_reg_forbidden(L"HKLM\\Software\\Vendor\\App"));
    CHECK(!leftover_reg_forbidden(L"HKCU/Software/Vendor/App"));
    CHECK(!leftover_reg_forbidden(L"hkcu\\software\\vendor\\app"));
    CHECK(leftover_reg_forbidden(L"HKCU\\Software"));
    CHECK(leftover_reg_forbidden(L"HKCU\\Software\\Vendor"));
    CHECK(leftover_reg_forbidden(L"HKCU"));
    CHECK(leftover_reg_forbidden(L"HKCU\\Software\\Policies\\Microsoft\\Windows"));
    CHECK(leftover_reg_forbidden(L"HKLM\\Software\\Policies\\Vendor\\App"));
    CHECK(leftover_reg_forbidden(L"HKCU\\Software\\Classes\\Foo\\Bar"));
    CHECK(leftover_reg_forbidden(L"HKLM\\Software\\Classes\\Foo\\Bar"));
    CHECK(leftover_reg_forbidden(L"HKLM\\Software\\Microsoft\\Windows\\CurrentVersion\\Run"));
    CHECK(leftover_reg_forbidden(L"HKLM\\Software\\Microsoft\\Windows\\CurrentVersion\\Run\\App"));
    CHECK(leftover_reg_forbidden(L"HKCU\\Software\\Microsoft\\Windows"));
    CHECK(leftover_reg_forbidden(L"HKCU\\Software\\Microsoft"));
    CHECK(leftover_reg_forbidden(L"HKCU\\Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall"));
    CHECK(!leftover_reg_forbidden(L"HKCU\\Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\MyApp"));
    CHECK(!leftover_reg_forbidden(L"HKLM\\Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\MyApp"));
    CHECK(!leftover_reg_forbidden(L"HKLM\\Software\\WOW6432Node\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\MyApp"));
    CHECK(!leftover_reg_forbidden(L"HKLM\\Software\\WOW6432Node\\Vendor\\App"));
    CHECK(leftover_reg_forbidden(L"HKLM\\Software\\WOW6432Node\\Vendor"));
    CHECK(leftover_reg_forbidden(L"HKLM\\Software\\WOW6432Node\\Microsoft\\Windows\\CurrentVersion\\Run"));
    CHECK(!leftover_reg_forbidden(L"HKCU\\Software\\Vendor\\App\\SubKey"));
    CHECK(leftover_reg_forbidden(L"HKCU\\Software\\WOW6432Node\\Vendor\\App"));
    CHECK(leftover_reg_forbidden(L"HKLM\\Software\\Windows NT\\CurrentVersion"));
    CHECK(leftover_reg_forbidden(L"HKCU\\System\\Vendor\\App"));
    CHECK(leftover_reg_forbidden(L"HKEY_CURRENT_USER\\Software\\Vendor\\App"));
    CHECK(leftover_reg_forbidden(L"HKCR\\Software\\Vendor\\App"));

    // unique_candidate
    CHECK(unique_candidate(L"New Folder", std::vector<std::wstring>()) == L"New Folder");
    CHECK(unique_candidate(L"New Folder", std::vector<std::wstring>{L"New Folder"}) == L"New Folder 2");
    CHECK(unique_candidate(L"New Folder", std::vector<std::wstring>{L"new folder"}) == L"New Folder 2");
    CHECK(unique_candidate(L"New Folder", std::vector<std::wstring>{L"New Folder", L"New Folder 2"}) == L"New Folder 3");
    CHECK(unique_candidate(L"New Folder", std::vector<std::wstring>{L"New Folder 2"}) == L"New Folder");
    CHECK(unique_candidate(L"A", std::vector<std::wstring>{L"A", L"A 2", L"a 3"}) == L"A 4");
}

} // namespace

void test_data()
{
    test_settings();
    test_schedule();
    test_format();
    test_report();
    test_startup();
    test_uninstall();

    CHECK(compare_versions(L"v1.7.0", L"1.6.1") > 0);
    CHECK(compare_versions(L"1.6.1", L"v1.6.1") == 0);
    CHECK(compare_versions(L"1.6.0", L"1.6.1") < 0);
    int maj = 0, min = 0, pat = 0;
    CHECK(parse_version_int(L"v1.7.2-beta", maj, min, pat) && maj == 1 && min == 7 && pat == 2);
    CHECK(!parse_version_int(L"banana", maj, min, pat));

    const std::wstring release_json =
        L"{\"tag_name\":\"v1.8.0\","
        L"\"html_url\":\"https://github.com/LightSuite/LightCleaner/releases/tag/v1.8.0\","
        L"\"assets\":["
        L"{\"name\":\"LightCleaner-v1.8.0-win64-setup.exe\","
        L"\"browser_download_url\":\"https://github.com/LightSuite/LightCleaner/releases/download/v1.8.0/LightCleaner-v1.8.0-win64-setup.exe\","
        L"\"size\":123},"
        L"{\"name\":\"LightCleaner-v1.8.0-win64-setup.exe.sha256\","
        L"\"browser_download_url\":\"https://github.com/LightSuite/LightCleaner/releases/download/v1.8.0/LightCleaner-v1.8.0-win64-setup.exe.sha256\"}]}";
    const UpdateReleaseInfo rel =
        parse_latest_release_json(release_json, L"https://github.com/LightSuite/LightCleaner/releases/");
    CHECK(rel.valid);
    CHECK(rel.tag == L"v1.8.0");
    const UpdateAsset* setup_asset = pick_setup_asset(rel);
    CHECK(setup_asset != nullptr && setup_asset->size == 123);
    if (setup_asset) {
        const UpdateAsset* sum = find_checksum_asset(rel, *setup_asset);
        CHECK(sum != nullptr && sum->name == L"LightCleaner-v1.8.0-win64-setup.exe.sha256");
        CHECK(is_allowed_update_url(setup_asset->url));
    }
    CHECK(!is_allowed_update_url(L"https://evil.example/LightCleaner.exe"));
    const std::wstring hex64 = L"0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef";
    CHECK(extract_sha256_hex(hex64 + L"  file.exe") == hex64);
    CHECK(sha256_equal_hex(hex64, hex64));
    CHECK(!sha256_equal_hex(hex64, L"1123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef"));
    CHECK(!parse_latest_release_json(L"{\"tag_name\":\"v9\"}", L"https://github.com/LightSuite/LightCleaner/releases/").valid);
}
