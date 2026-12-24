#pragma once

#include <string>
#include <vector>

#include "rule.h"

// Policy helpers for the "never sign the user out" guarantee.
// Session Guard is a hard rule for unattended (scheduled) cleans and a
// confirmation gate for interactive checks.

// Default checkbox state on load: only builtin Safe rules with Default=on.
bool rule_initially_checked(const Rule& rule);

// Unchecked rules when Session Guard is on (session rules, and any external
// rule is already unchecked by rule_initially_checked).
bool rule_blocked_by_guard(const Rule& rule, bool session_guard_on);

// Applies safe defaults: clears DefaultOn for anything that is not a builtin
// Safe rule and forces session rules unchecked. Returns ids that were cleared.
std::vector<std::wstring> apply_session_guard_defaults(std::vector<Rule>& rules, bool session_guard_on);

// Confirmation message shown before checking a session rule manually.
std::wstring session_guard_warning_text(const Rule& rule);

// Unattended plans never include session rules, and (when guard is on)
// nothing outside builtin/custom Safe rules; returns violation descriptions.
std::vector<std::wstring> validate_unattended_rule_set(const std::vector<Rule>& rules,
                                                       const std::vector<std::wstring>& chosen_ids);

// Filters the chosen ids down to the ones a schedule may run (drops session
// rules, unknown ids and aggressive rules) and returns the kept ids.
std::vector<std::wstring> filter_schedule_rule_ids(const std::vector<Rule>& rules,
                                                   const std::vector<std::wstring>& chosen_ids);
