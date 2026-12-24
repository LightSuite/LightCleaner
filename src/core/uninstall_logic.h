#pragma once

#include <string>
#include <vector>

struct InstalledProgram {
    std::wstring id;               // registry key path (stable id)
    std::wstring display_name;
    std::wstring publisher;
    std::wstring version;
    std::wstring install_location;
    std::wstring uninstall_string;
    std::wstring quiet_uninstall_string;
    std::wstring display_icon;
    std::wstring install_date;     // "YYYYMMDD" as stored (may be empty)
    unsigned long long estimated_size_kb = 0;
    std::wstring reg_key;          // full registry key path
    bool is_msi = false;
    bool requires_admin = false;   // entry lives under HKLM
    bool system_component = false;
    bool has_uninstaller = true;
};

// Pre-uninstall trace: what exists right now that belongs to the program.
struct TraceSnapshot {
    std::wstring program_id;
    std::wstring display_name;
    std::wstring publisher;
    std::vector<std::wstring> dirs;       // directories to check after uninstall
    std::vector<std::wstring> files;      // individual files to check after uninstall
    std::vector<std::wstring> regs;       // registry key paths to check after uninstall
    std::vector<std::wstring> shortcuts;  // .lnk files to check after uninstall
    // Subsets of dirs/regs/shortcuts that came from name heuristics rather than
    // from the uninstall entry itself. They are reported unchecked in leftover
    // scans so guessed matches never get removed without explicit opt-in.
    std::vector<std::wstring> guessed_dirs;
    std::vector<std::wstring> guessed_regs;
    std::vector<std::wstring> guessed_shortcuts;
};

struct LeftoverItem {
    enum class Kind { File, Dir, RegKey, Shortcut };
    Kind kind = Kind::File;
    std::wstring path;
    std::wstring value;      // registry value name (empty = whole key)
    unsigned long long bytes = 0;
    bool selected = true;
    bool requires_admin = false;
};

// Pure helpers shared by the uninstaller platform layer and tests.
// Lowercase alphanumeric tokens from name/publisher, dropping generic words
// ("microsoft", "corporation", "inc", "software", "windows", "the", ...).
std::vector<std::wstring> uninstall_name_tokens(const InstalledProgram& program);
// True when a file/dir name looks related to the program (token containment).
bool leftover_name_matches(const std::wstring& name, const std::vector<std::wstring>& tokens);
// Normalizes the uninstall command: MSI "/I{GUID}" -> "/X{GUID}", keeps quoting.
std::wstring normalize_uninstall_command(const InstalledProgram& program);
// Filters noise from the Uninstall registry keys (system components, updates).
bool uninstall_program_is_listable(const InstalledProgram& program);
// System-critical paths that leftover cleanup must never touch.
bool leftover_path_forbidden(const std::wstring& path);
// Registry keys that leftover cleanup must never touch (Microsoft\Windows, Policies, ...).
bool leftover_reg_forbidden(const std::wstring& key_path);
// Appends " <number>" when candidate exists in taken; returns unique candidate.
std::wstring unique_candidate(const std::wstring& candidate, const std::vector<std::wstring>& taken);
