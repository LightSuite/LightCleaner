#pragma once

#include <string>
#include <vector>

#include "rule.h"

struct RulesLoadResult {
    std::vector<Rule> rules;
    std::wstring winapp2_version;
    int winapp2_entries = 0;
    int builtin_entries = 0;
    int custom_entries = 0;
    int winapp3_entries = 0;
    int duplicates_skipped = 0;
    int invalid_entries = 0;
    int detected_count = 0;
    double parse_ms = 0.0;
    std::vector<std::wstring> warnings;
};

// Maps CCleaner LangSecRef values (3001..3044) to readable names/categories.
const wchar_t* lang_sec_ref_name(int ref);
const wchar_t* lang_sec_ref_category(int ref);
// Top-level UI category order index (Windows, Browsers, Applications, ...).
int category_order(const std::wstring& category);

// Parses one Winapp2-syntax document into rules. source selects defaults:
// Builtin uses Id=/Risk=/Default=/Description=/AllowSystem=/AllowShallow=,
// Winapp2 / Winapp3 / Custom ignore those trust keys except that Custom files
// may carry Risk=/Default=/Description= for the user's own rules.
void parse_rules_document(const std::wstring& text, RuleSource source,
                          std::vector<Rule>& out, int* invalid_out,
                          std::vector<std::wstring>* warnings_out);

// Loads everything in priority order: builtin text, bundled winapp2 text,
// custom file, winapp3 file (paths may be empty / missing). Classifies every
// rule with classify_all_rules() from rule_classifier.h.
RulesLoadResult load_all_rules(const std::wstring& builtin_text,
                               const std::wstring& winapp2_text,
                               const std::wstring& custom_path,
                               const std::wstring& winapp3_path);

// Evaluates Detect/DetectFile/DetectOS/SpecialDetect against the live system.
bool evaluate_rule_detection(const Rule& rule);
// Sets detected and needs_admin on every rule. Returns detected count.
int evaluate_all_detections(std::vector<Rule>& rules);

// Stable id helper: "<source>:<section>".
std::wstring make_rule_id(RuleSource source, const std::wstring& section);
