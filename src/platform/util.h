#pragma once

#include <string>
#include <vector>

#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

// Shared Win32 utilities (no UI).
long long now_unix_seconds();
long long now_monotonic_ms();
std::wstring exe_path();
std::wstring exe_dir();
std::wstring format_win_error(DWORD error);
std::wstring get_env_var(const wchar_t* name);

// Shell known folders (never hardcoded user paths).
std::wstring appdata_dir();       // %APPDATA%
std::wstring local_appdata_dir(); // %LOCALAPPDATA%
std::wstring program_data_dir();  // %ProgramData%
std::wstring user_profile_dir();  // %USERPROFILE%
std::wstring windows_dir();       // %WinDir%
std::wstring temp_dir();          // %TEMP%
std::wstring program_files_dir(); // native Program Files
std::wstring startup_user_dir();  // %APPDATA%\Microsoft\Windows\Start Menu\Programs\Startup
std::wstring startup_common_dir();
std::wstring start_menu_programs_dir();
std::wstring common_start_menu_programs_dir();
std::wstring desktop_dir();
std::wstring public_desktop_dir();

bool file_exists(const std::wstring& path);      // file or directory
bool dir_exists(const std::wstring& path);
bool file_or_dir_exists(const std::wstring& path);
unsigned long long file_size(const std::wstring& path);
bool is_reparse_point(const std::wstring& path);
bool path_is_directory(const std::wstring& path);
bool ensure_directory(const std::wstring& path);

bool is_process_running(const std::wstring& exe_name); // e.g. L"chrome.exe"
bool is_user_elevated();
HWND find_window_by_class(const wchar_t* class_name);
