#pragma once

#include <string>
#include <vector>

// Result of analyzing one rule. items are the exact operations a clean will
// perform (files/directories to delete, registry keys/values to remove).
struct ScanItem {
    enum class Kind { File, Dir, RegValue, RegKey };
    Kind kind = Kind::File;
    std::wstring path;      // file/dir path, or registry key path
    std::wstring value;     // registry value name when kind == RegValue
    unsigned long long size = 0;
    bool selected = true;   // per-item toggle from the details preview
};

struct RuleScanResult {
    bool scanned = false;
    bool ok = true;
    unsigned long long bytes = 0;
    size_t file_count = 0;
    size_t dir_count = 0;
    size_t reg_count = 0;
    size_t skipped = 0; // locked, excluded by rule/user exclusions, or invalid
    std::vector<ScanItem> items;
    std::vector<std::wstring> warnings;
};

struct RuleCleanResult {
    unsigned long long bytes = 0;
    size_t cleaned = 0;
    size_t skipped = 0;
    size_t failed = 0;
    std::vector<std::wstring> errors; // capped by the platform layer
};

struct CleanOptions {
    bool recycle_user_data = true;   // privacy/aggressive file items go to Recycle Bin
    std::wstring backup_dir;         // registry backup directory (empty = no backup)
    bool keep_registry_backups = true;
};

struct CleanReportRule {
    std::wstring rule_id;
    std::wstring name;
    unsigned long long bytes = 0;
    size_t cleaned = 0;
    size_t skipped = 0;
    size_t failed = 0;
};

struct CleanReport {
    std::wstring timestamp;  // local "YYYY-MM-DD HH:MM:SS"
    std::wstring mode;       // "manual", "schedule:<name>", "uninstall:<app>"
    unsigned long long bytes = 0;
    size_t cleaned = 0;
    size_t skipped = 0;
    size_t failed = 0;
    long long elapsed_ms = 0;
    std::vector<CleanReportRule> rules;
};
