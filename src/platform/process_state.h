#pragma once

#include <string>
#include <unordered_set>
#include <vector>

// Returns true when the foreground window belongs to a fullscreen app/game
// (covers the whole monitor and has no visible caption). Used by schedules.
bool foreground_is_fullscreen();
// True when the user has been idle for at least idle_seconds (GetLastInputInfo).
bool user_is_idle_for(int idle_seconds);
// True when the system is running on battery (laptop unplugged).
bool system_on_battery();
// True when the foreground process is a browser/app from a list of exe names;
// used to skip cleaning browser profile data while it is open.
bool any_process_running(const std::wstring& exe_name);
// One Toolhelp snapshot of running exe names, lower-cased. Callers that need
// several process checks share this set instead of paying one
// CreateToolhelp32Snapshot per name.
std::unordered_set<std::wstring> running_process_exe_names();
// Closes running processes by exe name (graceful WM_CLOSE, then terminate if
// still alive after wait_ms). Used only by the explicit manual pre-clean prompt.
void close_running_processes(const std::vector<std::wstring>& exe_names, int wait_ms = 1800);
// Physical memory load percentage (0..100) and a best-effort trim of user
// process working sets (SetProcessWorkingSetSize(-1,-1)); returns trimmed count.
int memory_usage_percent();
int release_working_sets();
