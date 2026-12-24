#pragma once

#include <string>

#include "settings.h"

const wchar_t* schedule_frequency_name(int frequency); // "Daily", "Every N days", ...
// Human summary: "Daily at 03:00", "Weekly on Mon, Wed at 04:30", ...
std::wstring schedule_summary_text(const ScheduleProfile& p);
// Validates editable fields; clamps are applied on load/save. Empty = valid.
std::wstring schedule_profile_error(const ScheduleProfile& p);
// Next run as Unix UTC seconds for fixed-time frequencies (daily, every N
// days, weekly), strictly after now_unix_utc. Returns 0 for logon/idle/disabled.
long long schedule_next_run_unix(const ScheduleProfile& p, long long now_unix_utc);
// Windows Task Scheduler task name for a profile ("LightCleaner Auto Clean - <name>").
std::wstring task_name_for_profile(const ScheduleProfile& p);
// Clamps out-of-range fields to valid values.
void schedule_profile_clamp(ScheduleProfile& p);
