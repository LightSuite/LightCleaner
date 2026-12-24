#pragma once

#include <string>
#include <vector>

struct StartupEntry {
    std::wstring id;              // "<location>|<reg key or folder>|<name>"
    std::wstring name;
    std::wstring command;
    std::wstring location;        // "HKCU Run", "HKLM Run (32-bit)", "Startup folder (user)"...
    std::wstring reg_key;         // full registry key path for registry items
    std::wstring reg_value;       // value name for registry items
    std::wstring approval_key;    // StartupApproved key path when known
    std::wstring folder_path;     // startup folder path for folder items
    std::wstring file_path;       // folder item path (.lnk or file)
    bool enabled = true;
    bool requires_admin = false;  // item lives in HKLM / common startup folder
    bool is_folder_item = false;
    bool has_approval = false;
};

// StartupApproved state: empty -> enabled; first byte 0x02/0x06 -> enabled;
// 0x03 -> disabled (matches Task Manager / Autoruns semantics).
bool startup_approval_enabled(const std::vector<unsigned char>& bytes);
std::vector<unsigned char> startup_approval_bytes(bool enabled);
// Extracts the executable path from a Run command line ("\"C:\x y\a.exe\" --flag"). Empty if none.
std::wstring startup_command_exe(const std::wstring& command);
// True when the location is in HKLM or the all-users startup folder.
bool startup_location_is_machine(const std::wstring& location);
// Task-name-free stable id helper.
std::wstring make_startup_id(const std::wstring& location, const std::wstring& reg_key,
                             const std::wstring& reg_value, const std::wstring& file_path);
// Location display order key ("HKCU Run" < "HKLM Run" < folders).
int startup_location_order(const std::wstring& location);
