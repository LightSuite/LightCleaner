#pragma once

#include <string>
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
// Closes running processes by exe name (graceful WM_CLOSE, then terminate if
// still alive after wait_ms). Used only by the explicit manual pre-clean prompt.
void close_running_processes(const std::vector<std::wstring>& exe_names, int wait_ms = 1800);
