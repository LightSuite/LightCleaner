#pragma once

#include <functional>
#include <string>
#include <vector>

#include "rule.h"

// Returns a reason when the path must never be deleted (drive root, Windows
// dir, user profile, AppData/ProgramData/Program Files roots, top-level known
// folders, shallow targets, unresolved %VAR% or wildcards). Empty = allowed.
// The path is expanded and canonicalized internally.
std::wstring delete_target_block_reason(const std::wstring& path, bool allow_shallow, bool allow_system);

// Same for registry keys: hive + at least two subkey components, not a whole
// hive root, not HKCU\Software / HKLM\SOFTWARE themselves.
std::wstring registry_target_block_reason(const std::wstring& key_path);

// Validates every FileKey/RegKey of a rule (expansion + block reasons).
std::vector<std::wstring> validate_rule_targets(const Rule& rule);

// True when the rule targets HKLM/HKCR/HKU/HKCC or a machine-wide location.
bool rule_requires_admin(const Rule& rule);
// Per-target checks used by the scanner/cleaner so mixed rules still clean
// their user-writable parts without elevation.
bool path_requires_admin(const std::wstring& expanded_dir);
bool reg_path_requires_admin(const std::wstring& key_path);

// Which browser process must not be running while a privacy/session rule that
// touches its profile is cleaned (empty when not browser-specific).
std::wstring browser_process_for_rule(const Rule& rule);

// True when the rule targets a browser profile whose process is currently
// running (is_running is injected for testability). Cleaning browser caches or
// service-worker data under a live browser leaves pages unstyled until reload,
// so callers skip the rule unless they already closed the browser.
bool rule_blocked_by_running_browser(const Rule& rule,
                                    const std::function<bool(const std::wstring&)>& is_running);

// True when the rule's cleanup should go through the Recycle Bin by default.
bool rule_prefers_recycle_bin(const Rule& rule);
