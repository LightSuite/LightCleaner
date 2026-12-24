#pragma once

#include <atomic>
#include <string>
#include <vector>

#include "../core/rule.h"
#include "../core/scan_types.h"

// Scans all FileKeys and RegKeys of one rule. Thread-safe (no UI); uses the
// user exclusion lines and the rule's own ExcludeKey entries. Invalid or
// protected targets are counted as skipped and reported in warnings. When
// `cancel` becomes true the walk stops early and returns the partial result.
RuleScanResult scan_rule(const Rule& rule, const std::vector<std::wstring>& user_exclusions,
                         const std::atomic<bool>* cancel = nullptr);

// Executes the scanned items of one rule. Files/dirs go through fs_clean
// (Recycle Bin for privacy/aggressive file rules when recycle_files is set),
// registry keys are exported to backup_dir first when it is non-empty.
// Thread-safe. When `progress` is given it is incremented after each processed
// item so the UI can show live progress inside large rules.
RuleCleanResult clean_rule(const Rule& rule, const RuleScanResult& scan, bool recycle_files,
                           const std::wstring& backup_dir, std::atomic<size_t>* progress = nullptr);
