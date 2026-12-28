#pragma once

#include <string>

// Stops Explorer, deletes icon/thumbnail cache files and starts Explorer again.
// Blocked in DEV mode.
bool shell_rebuild_caches(std::wstring& error);
// Stops and starts Explorer for the current session. Blocked in DEV mode.
bool shell_restart_explorer(std::wstring& error);
