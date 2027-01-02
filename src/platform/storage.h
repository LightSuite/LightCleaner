#pragma once

#include <string>

// Filesystem storage under %APPDATA%\LightCleaner (DEV: \LightCleaner-DEV) and embedded resources.
std::wstring storage_root();          // %APPDATA%\LightCleaner[-DEV] (created)
std::wstring config_path();           // root\config.ini
std::wstring logs_dir();              // root\logs (created)
std::wstring backups_root();          // root\backups (created)
std::wstring custom_rules_path();     // root\rules\custom.ini
std::wstring winapp3_path();          // root\winapp3.ini
std::wstring rule_selection_cache();  // root\cache\rule_selection.dat (reserved)

// Reads a text file. UTF-8 (with/without BOM), UTF-16 LE/BE BOM, or ANSI
// fallback -> UTF-16 std::wstring. Returns false when the file is missing.
bool read_text_file(const std::wstring& path, std::wstring& out);
bool write_text_file_atomic(const std::wstring& path, const std::wstring& text);
bool write_bytes_atomic(const std::wstring& path, const void* data, size_t size);
bool delete_path_any(const std::wstring& path); // file or empty dir, best effort

// Loads an RCDATA resource as UTF-8 -> UTF-16 text (301 builtin_rules.ini,
// 302 packed winapp2.ini LZNT1 blob, 303 WINAPP2-NOTICE.txt). Returns empty on
// failure.
std::wstring load_resource_text(int resource_id);

// Creates %APPDATA%\LightCleaner\backups\registry\<timestamp>\ when called and
// returns the path (or empty on failure). Also prunes old backup folders when
// keep_days > 0 (best effort).
std::wstring make_backup_dir(int keep_days);
// Deletes app logs older than keep_days (best effort; 0 = keep all).
void prune_logs(int keep_days);
