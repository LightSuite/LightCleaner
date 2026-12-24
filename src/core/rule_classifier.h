#pragma once

#include <string>
#include <vector>

#include "rule.h"

// Returns true when the path/file expression looks like account/session state
// (cookies, local storage, indexeddb, login data, local state, app login dirs).
bool session_fingerprint_match(const std::wstring& path_expression);
// Returns true when the expression looks like history/recent records.
bool privacy_fingerprint_match(const std::wstring& path_expression);
// Returns true when the expression targets user content/config directly.
bool aggressive_fingerprint_match(const std::wstring& path_expression);

// Classifies one rule:
//  - explicit Risk= (builtin/custom) wins
//  - Winapp3 source is always Aggressive
//  - any session fingerprint in file/reg keys -> Session
//  - direct user-content/Recycle Bin/preferences targets -> Aggressive
//  - any privacy fingerprint -> Privacy
//  - everything else external -> Privacy (never silently Safe)
RiskClass classify_rule_risk(const Rule& rule);

// Applies classify_rule_risk to every rule, setting risk and explicit_risk.
void classify_all_rules(std::vector<Rule>& rules);

// Fingerprint tokens matched by a rule (for explanations in the details pane).
std::vector<std::wstring> rule_risk_signals(const Rule& rule);
