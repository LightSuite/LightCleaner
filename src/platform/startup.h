#pragma once

#include <string>
#include <vector>

#include "../core/startup_logic.h"

// Enumerates Run/RunOnce entries (HKCU + HKLM 64/32 views) and shortcuts/files
// in the user and common Startup folders, with StartupApproved state applied.
std::vector<StartupEntry> enumerate_startup_entries();

// Enable/disable through StartupApproved (reversible, Task Manager semantics).
bool startup_set_enabled(const StartupEntry& entry, bool enabled, std::wstring& error);

// Deletes a registry value (with .reg backup in backup_dir) or a folder item
// (Recycle Bin). Never deletes anything else.
bool startup_delete_entry(const StartupEntry& entry, const std::wstring& backup_dir, std::wstring& error);

// Resolves a Run command to an existing executable path when possible.
std::wstring startup_resolve_command_path(const std::wstring& command);

// LightCleaner's own autostart entry (HKCU Run "LightCleaner").
bool startup_self_is_enabled(std::wstring& exe_out);
bool startup_self_set_enabled(bool enable, std::wstring& error);
