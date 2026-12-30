#pragma once

#include <string>
#include <vector>

// Pure shell context-menu entry model, grouping, filtering and master-toggle
// helpers shared by the Integrations UI, platform enumeration and tests.
// Win32-free.

enum class ShellEntryKind { ContextMenu = 0, Verb = 1 };

enum class ShellDisableSource {
    None = 0,
    UserBlocked,        // HKCU Shell Extensions\Blocked value (ours, reversible)
    SystemBlocked,      // HKLM Shell Extensions\Blocked value (never touched)
    UserLegacyDisable,  // HKCU\Software\Classes\<class>\shell\<verb> LegacyDisable
    SystemLegacyDisable // HKLM\Software\Classes\<class>\shell\<verb> LegacyDisable
};

struct ShellEntry {
    std::wstring id;            // stable id: "com|<class>|<CLSID>" or "verb|<class>|<verb>"
    std::wstring program_name;  // owning program display name
    std::wstring program_exe;   // normalized lowercase DLL/exe path (group identity)
    std::wstring entry_name;    // handler key name or verb display name
    std::wstring scope;         // display label ("Files (*)", "Folder", ".mp3")
    std::wstring class_key;     // raw registry class ("*", "Directory", ".mp3")
    ShellEntryKind kind = ShellEntryKind::ContextMenu;
    std::wstring clsid;         // canonical uppercase "{...}" for COM handlers
    std::wstring verb;          // verb subkey name for static verbs
    std::wstring command;       // static verb command line (search / display)
    std::wstring display_name;  // data written to the HKCU Blocked value
    bool enabled = true;
    bool system_blocked = false; // disabled by HKLM Blocked / HKLM LegacyDisable
    bool can_toggle = true;      // false when only a system block explains the state
    bool windows_builtin = false;
};

struct ShellProgramGroup {
    std::wstring program_name;
    std::wstring program_exe;
    bool windows_builtin = false;
    std::vector<ShellEntry> all_entries; // every entry of this program (master toggle)
    std::vector<ShellEntry> entries;     // entries matching the active filter
    int enabled_count = 0;
    int total_count = 0;
    // 0 = all disabled, 1 = all enabled, 2 = mixed
    int toggle_state() const;
};

struct ShellFilterResult {
    std::vector<ShellProgramGroup> groups;
    int total = 0;
    int enabled = 0;
    int disabled = 0;
};

std::wstring shell_ascii_lower(const std::wstring& text);
std::wstring shell_normalize_path(const std::wstring& path);
std::wstring shell_canonical_clsid(const std::wstring& raw);
// Built-in detection: empty path, under windows_dir, or under WindowsApps.
bool shell_path_is_windows_builtin(const std::wstring& path, const std::wstring& windows_dir);
std::wstring shell_scope_label(const std::wstring& class_key);
bool shell_entry_matches_search(const ShellEntry& entry, const std::wstring& query);
// filter: 0 = All, 1 = Enabled, 2 = Disabled.
// Groups are sorted third-party first then Windows, alphabetical within each.
ShellFilterResult shell_filter_entries(const std::vector<ShellEntry>& entries,
                                       const std::wstring& query, int filter);
// Program master toggle: any enabled togglable entry -> turn those off
// (enable_out=false); otherwise enable every disabled togglable entry.
std::vector<std::wstring> shell_program_toggle_ids(const ShellProgramGroup& group,
                                                   bool& enable_out);
// Entries "Restore all" should re-enable: disabled and togglable.
std::vector<std::wstring> shell_restore_all_ids(const std::vector<ShellEntry>& entries);
const ShellEntry* shell_find_entry(const std::vector<ShellEntry>& entries, const std::wstring& id);
