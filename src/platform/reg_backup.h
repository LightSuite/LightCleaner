#pragma once

#include <string>

// Exports a registry key (with subkeys) to a .reg file under backup_dir using
// the native registry API (no child process). Returns the written file path,
// empty on failure.
std::wstring reg_backup_export_key(const std::wstring& key_path, const std::wstring& backup_dir,
                                   const std::wstring& file_stem, std::wstring& error);
// Exports a single value by exporting its parent key (whole-key file), used for
// RegKey value-only rules. Returns the written .reg path or empty.
std::wstring reg_backup_export_value(const std::wstring& key_path, const std::wstring& value_name,
                                     const std::wstring& backup_dir, const std::wstring& file_stem,
                                     std::wstring& error);
// Imports a .reg file using the native registry API. Used by restore tests/tools.
bool reg_backup_import_file(const std::wstring& reg_file, std::wstring& error);
