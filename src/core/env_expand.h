#pragma once

#include <string>
#include <vector>

// Expands %VAR% tokens using Windows environment variables plus the CCleaner
// aliases used by Winapp2.ini (%LocalLowAppData%, %CommonAppData%,
// %CommonProgramFiles%, %Documents%, %Music%, %Pictures%, %Video%, %Temp%,
// %UserName%). Unknown variables are left untouched so canonicalization can
// flag the path as invalid.
std::wstring expand_env_vars(const std::wstring& text);

// Backslash-only, collapsed separators, resolves "." and ".." segments, strips
// trailing separators except for drive roots ("C:\"). Wildcards are preserved.
std::wstring canonicalize_path(const std::wstring& path);

std::wstring to_lower_ascii(const std::wstring& s);
std::wstring trim_ws(const std::wstring& s);
std::vector<std::wstring> split_char(const std::wstring& s, wchar_t sep);
// Splits a path into non-empty components ("C:\Foo\Bar" -> {"C:", "Foo", "Bar"}).
std::vector<std::wstring> path_components(const std::wstring& canonical);

// Case-insensitive wildcard match supporting '*' and '?'.
bool wildcard_match(const std::wstring& pattern, const std::wstring& text);
// True when child equals parent or lives under it (case-insensitive, boundary aware).
bool path_is_within(const std::wstring& child, const std::wstring& parent);
// True when the path contains an unresolved %VAR% token, wildcard or device prefix.
bool path_has_unresolved_tokens(const std::wstring& path);

// Joins directory and relative segment with a single backslash.
std::wstring path_join(const std::wstring& dir, const std::wstring& rel);
// Returns the parent directory ("C:\Foo" -> "C:\", "C:\" -> "C:\").
std::wstring path_parent(const std::wstring& path);
// File name component without directory ("C:\Foo\Bar.txt" -> "Bar.txt").
std::wstring path_filename(const std::wstring& path);
// Adds the Win32 long-path prefix when the path is long or relative-safe.
std::wstring to_long_path(const std::wstring& canonical);
