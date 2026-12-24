#include "schedule.h"

#include <algorithm>
#include <cstdio>
#include <ctime>
#include <cwchar>

namespace {

std::wstring format_hhmm(int hour, int minute)
{
    wchar_t buf[32];
    swprintf(buf, sizeof(buf) / sizeof(buf[0]), L"%02d:%02d", hour, minute);
    return buf;
}

bool local_tm_from_unix(long long unix_utc, struct tm& out)
{
    const time_t t = static_cast<time_t>(unix_utc);
    return localtime_s(&out, &t) == 0;
}

long long unix_from_local_tm(struct tm& tmv)
{
    tmv.tm_isdst = -1;
    const time_t t = mktime(&tmv);
    if (t == static_cast<time_t>(-1))
        return 0;
    return static_cast<long long>(t);
}

} // namespace

const wchar_t* schedule_frequency_name(int frequency)
{
    switch (frequency) {
    case 0: return L"Daily";
    case 1: return L"Every N days";
    case 2: return L"Weekly";
    case 3: return L"At logon";
    case 4: return L"When idle";
    }
    return L"Daily";
}

void schedule_profile_clamp(ScheduleProfile& p)
{
    p.frequency = std::max(0, std::min(4, p.frequency));
    p.hour = std::max(0, std::min(23, p.hour));
    p.minute = std::max(0, std::min(59, p.minute));
    p.every_days = std::max(1, std::min(365, p.every_days));
    if (p.weekday_mask <= 0)
        p.weekday_mask = 0x7F;
    else if (p.weekday_mask > 0x7F)
        p.weekday_mask = 0x7F;
    p.logon_delay_min = std::max(0, std::min(240, p.logon_delay_min));
    p.idle_min = std::max(1, std::min(240, p.idle_min));
}

std::wstring schedule_profile_error(const ScheduleProfile& p)
{
    if (p.name.empty())
        return L"Profile name is required";
    if (p.name.size() > 64)
        return L"Profile name must be 64 characters or fewer";
    if (p.id.empty())
        return L"Profile id is required";
    if (p.frequency < 0 || p.frequency > 4)
        return L"Frequency is out of range";
    if (p.hour < 0 || p.hour > 23)
        return L"Hour must be between 0 and 23";
    if (p.minute < 0 || p.minute > 59)
        return L"Minute must be between 0 and 59";
    if (p.frequency == 1 && (p.every_days < 1 || p.every_days > 365))
        return L"Every N days must be between 1 and 365";
    if (p.frequency == 2 && p.weekday_mask == 0)
        return L"Select at least one weekday";
    if (p.frequency == 2 && (p.weekday_mask < 0 || p.weekday_mask > 0x7F))
        return L"Weekday selection is out of range";
    if (p.frequency == 3 && (p.logon_delay_min < 0 || p.logon_delay_min > 240))
        return L"Logon delay must be between 0 and 240 minutes";
    if (p.frequency == 4 && (p.idle_min < 1 || p.idle_min > 240))
        return L"Idle time must be between 1 and 240 minutes";
    return std::wstring();
}

std::wstring schedule_summary_text(const ScheduleProfile& p)
{
    switch (p.frequency) {
    case 0:
        return L"Daily at " + format_hhmm(p.hour, p.minute);
    case 1:
        if (p.every_days == 1)
            return L"Every day at " + format_hhmm(p.hour, p.minute);
        return L"Every " + std::to_wstring(p.every_days) + L" days at " + format_hhmm(p.hour, p.minute);
    case 2: {
        static const wchar_t* const names[7] = {L"Sun", L"Mon", L"Tue", L"Wed", L"Thu", L"Fri", L"Sat"};
        std::wstring days;
        for (int i = 0; i < 7; ++i) {
            if ((p.weekday_mask & (1 << i)) == 0)
                continue;
            if (!days.empty())
                days += L", ";
            days += names[i];
        }
        if (days.empty())
            return L"Weekly at " + format_hhmm(p.hour, p.minute);
        return L"Weekly on " + days + L" at " + format_hhmm(p.hour, p.minute);
    }
    case 3:
        return L"At logon (+" + std::to_wstring(p.logon_delay_min) + L" min)";
    case 4:
        return L"When idle for " + std::to_wstring(p.idle_min) + L" min";
    }
    return L"Daily at " + format_hhmm(p.hour, p.minute);
}

long long schedule_next_run_unix(const ScheduleProfile& p, long long now_unix_utc)
{
    if (!p.enabled)
        return 0;
    if (p.frequency < 0 || p.frequency > 2)
        return 0;

    struct tm now_tm;
    if (!local_tm_from_unix(now_unix_utc, now_tm))
        return 0;

    struct tm base = now_tm;
    base.tm_hour = p.hour;
    base.tm_min = p.minute;
    base.tm_sec = 0;
    base.tm_isdst = -1;

    if (p.frequency == 0) {
        struct tm today = base;
        const long long cand = unix_from_local_tm(today);
        if (cand > now_unix_utc)
            return cand;
        struct tm tomorrow = base;
        tomorrow.tm_mday += 1;
        return unix_from_local_tm(tomorrow);
    }

    if (p.frequency == 1) {
        struct tm today = base;
        const long long cand = unix_from_local_tm(today);
        if (cand > now_unix_utc)
            return cand;
        const int days = p.every_days < 1 ? 1 : p.every_days;
        struct tm next = base;
        next.tm_mday += days;
        return unix_from_local_tm(next);
    }

    // Weekly
    const int mask = p.weekday_mask;
    if (mask == 0)
        return 0;
    for (int offset = 0; offset <= 7; ++offset) {
        struct tm cand_tm = base;
        cand_tm.tm_mday += offset;
        const long long cand = unix_from_local_tm(cand_tm);
        if (cand <= now_unix_utc)
            continue;
        if ((mask & (1 << cand_tm.tm_wday)) == 0)
            continue;
        return cand;
    }
    return 0;
}

std::wstring task_name_for_profile(const ScheduleProfile& p)
{
    return L"LightCleaner Auto Clean - " + p.name;
}
