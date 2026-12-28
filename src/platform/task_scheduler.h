#pragma once

#include <string>

#include "../core/settings.h"

// Per-user Task Scheduler helper (COM ITaskService). Tasks are created in the
// user's own folder with an interactive token. Cleaning tasks run at the
// highest level when created from an elevated process (LUA fallback otherwise),
// so scheduled runs are elevated without UAC. Callers must have COM initialized
// (CoInitializeEx).

struct TaskInfo {
    bool exists = false;
    bool enabled = false;
    long long next_run_unix = 0;  // 0 = none / not scheduled
    long long last_run_unix = 0;
    long long last_result = 0;
    std::wstring error;
};

// Creates or replaces "LightCleaner Auto Clean - <profile.name>" with action
//   "<exe_path>" --auto-clean --profile "<name>" --quiet
// and a trigger/settings derived from profile. Empty error = success.
bool task_upsert(const ScheduleProfile& profile, const std::wstring& exe_path, std::wstring& error);
bool task_delete(const std::wstring& profile_name, std::wstring& error);
bool task_run_now(const std::wstring& profile_name, std::wstring& error);
// Queries an existing task. missing tasks return exists=false and empty error.
bool task_query(const std::wstring& profile_name, TaskInfo& info);
// Opens the Windows Task Scheduler UI filtered to the task if possible.
bool task_open_in_windows(const std::wstring& profile_name);

// LightCleaner autostart: elevated logon task "<exe_path>" --minimized
// (highest run level, interactive current user). Requires elevation to create.
bool task_autostart_is_enabled();
bool task_autostart_set_enabled(bool enable, const std::wstring& exe_path, std::wstring& error);

// On-demand elevated launch task "LightCleaner Launch" (action
// "<exe_path> --elevated-launch", highest run level, interactive current
// user). Created by the elevated installer so normal GUI starts never need
// a UAC prompt. task_launch_run verifies the task points at exe_path before
// starting it; callers fall back to a runas relaunch when this returns false.
bool task_launch_run(const std::wstring& exe_path, std::wstring& error);
