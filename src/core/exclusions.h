#pragma once

#include <string>
#include <vector>

#include "rule.h"

// User exclusion lines:
//   PATH|<path or wildcard pattern>   excludes a file/dir (dir excludes subtree)
//   REG|<key path>[|<value name>]     excludes a key subtree or one value
// Rule-level Winapp2 ExcludeKey entries are also honored by the scan/clean layer.

// Validates and normalizes one user exclusion line. Empty error = valid.
bool exclusion_line_valid(const std::wstring& line, std::wstring& error);
std::wstring normalize_exclusion_line(const std::wstring& line);

// True when the path (or anything under it) is excluded by a user PATH| line.
bool user_excludes_path(const std::vector<std::wstring>& exclusions, const std::wstring& path);

// True when the registry key/value is excluded by a user REG| line.
bool user_excludes_reg(const std::vector<std::wstring>& exclusions, const std::wstring& key_path,
                       const std::wstring& value, bool value_only);

// Rule-level Winapp2 ExcludeKey matching.
bool rule_excludes_path(const Rule& rule, const std::wstring& path);
bool rule_excludes_reg(const Rule& rule, const std::wstring& key_path, const std::wstring& value,
                       bool value_only);
