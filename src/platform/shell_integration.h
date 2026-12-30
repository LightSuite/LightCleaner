#pragma once

#include <string>

// Desktop and Start Menu shortcuts for the current user (per-user, no admin).
// Shortcuts point at the current LightCleaner.exe; calling create_app_shortcuts
// again refreshes existing .lnk files in place (used after updates).

std::wstring desktop_shortcut_path();    // <Desktop>\LightCleaner.lnk
std::wstring start_menu_shortcut_path(); // <Programs>\LightCleaner.lnk
bool desktop_shortcut_exists();
bool start_menu_shortcut_exists();
bool create_desktop_shortcut();
bool remove_desktop_shortcut();
bool create_start_menu_shortcut();
bool remove_start_menu_shortcut();
bool create_app_shortcuts();
bool remove_app_shortcuts();

// Generic .lnk writer shared by the app and the setup/uninstaller.
bool create_shell_link(const std::wstring& lnk_path, const std::wstring& target, const std::wstring& args,
                       const std::wstring& working_dir, const std::wstring& description,
                       const std::wstring& icon_path, int icon_index = 0);
bool delete_shortcut(const std::wstring& lnk_path);

// Opens an explicit user-requested external link (About/Credits). Blocked in
// DEV mode; read-only otherwise (no network access from the app itself).
bool open_external_url(const std::wstring& url, std::wstring& error);
