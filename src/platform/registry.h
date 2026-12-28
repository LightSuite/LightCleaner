#pragma once

#include <string>
#include <vector>

#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

// Registry helpers. Paths use "HKCU\...", "HKLM\...", "HKCR\...", "HKU\...",
// "HKCC\..." (HKEY_* prefixes are accepted too). 64-bit view by default;
// explicit WOW6432Node paths are honored as written.

struct RegValueInfo {
    std::wstring name;       // "" for the default value
    unsigned long long size = 0;
};

struct RegKeyInfo {
    bool exists = false;
    size_t subkey_count = 0;
    std::vector<RegValueInfo> values; // direct values only
    bool requires_admin = false;
};

// Splits "HIVE\subkey" into hive + subkey; returns false on unknown hive.
bool reg_split_path(const std::wstring& path, HKEY* hive_out, std::wstring* subkey_out);
bool reg_key_exists(const std::wstring& path);
bool reg_value_exists(const std::wstring& key_path, const std::wstring& value_name);
// Inspects a key (subkey count and direct values).
RegKeyInfo reg_inspect_key(const std::wstring& path);
// Reads a REG_SZ / REG_EXPAND_SZ value as a string.
bool reg_read_string(const std::wstring& key_path, const std::wstring& value_name, std::wstring& out);
bool reg_read_dword(const std::wstring& key_path, const std::wstring& value_name, DWORD& out);
bool reg_read_binary(const std::wstring& key_path, const std::wstring& value_name,
                     std::vector<unsigned char>& out);
bool reg_write_string(const std::wstring& key_path, const std::wstring& value_name,
                      const std::wstring& value);
bool reg_write_binary(const std::wstring& key_path, const std::wstring& value_name,
                      const std::vector<unsigned char>& data);
bool reg_write_dword(const std::wstring& key_path, const std::wstring& value_name, DWORD value);
bool reg_delete_value(const std::wstring& key_path, const std::wstring& value_name);
bool reg_delete_key_tree(const std::wstring& key_path);
// Raw typed value read/write (preserves REG_QWORD, REG_BINARY, REG_EXPAND_SZ,
// REG_MULTI_SZ, REG_NONE and unknown REG_* types; 64-bit view).
bool reg_read_raw(const std::wstring& key_path, const std::wstring& value_name, DWORD& type_out,
                  std::vector<unsigned char>& data_out, bool& exists_out);
bool reg_write_raw(const std::wstring& key_path, const std::wstring& value_name, DWORD type,
                   const std::vector<unsigned char>& data);
// Deletes the key only when it has no values and no subkeys (cleanup of keys
// created by a tweak); missing or non-empty keys are left untouched.
bool reg_delete_key_if_empty(const std::wstring& key_path);
// Enumerates immediate subkey names (non-recursive).
bool reg_enum_subkeys(const std::wstring& key_path, std::vector<std::wstring>& names);
// Enumerates value names ("" is the default value).
bool reg_enum_values(const std::wstring& key_path, std::vector<std::wstring>& names);
// Recursively counts subkeys/values under a key (used for scan items).
void reg_count_tree(const std::wstring& key_path, size_t& keys, size_t& values);
// Converts an absolute registry path to the form reg.exe expects (no change needed).
std::wstring reg_display_path(const std::wstring& path);
