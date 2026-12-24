#pragma once

#include <string>
#include <vector>

#include "rule.h"

// Standard vs Expert UX:
// - Standard mode groups rules by application and exposes three cleaning levels
//   per app: 1 Minimal (safe), 2 Standard (safe + privacy), 3 Full (adds session
//   rules; requires Session Guard confirmation and is never scheduled).
// - Expert mode exposes every individual rule with its own checkbox.
enum class CleanLevel { Off = 0, Minimal = 1, Standard = 2, Full = 3 };

const wchar_t* clean_level_name(CleanLevel level); // "Off", "Minimal", "Standard", "Full"
// "1 Minimal", "2 Standard", "3 Full" (short label for segmented controls).
const wchar_t* clean_level_short(CleanLevel level);

struct AppGroup {
    std::wstring key;        // normalized app key ("spotify")
    std::wstring name;       // "Spotify"
    std::wstring category;
    bool featured = false;   // curated app shown in Standard mode (has builtin rules)
    std::vector<size_t> rule_indices; // all rules mapped to this app (all sources)
};

// Fills Rule::app_key / Rule::app_name for every rule:
//  - builtin rules by id prefix (chrome.*, spotify.*, windows.*, ...)
//  - external rules from Section=/LangSecRef name, then the section name prefix
//    stripped of category words; curated apps match by token so Winapp2 entries
//    (Spotify, Google Chrome, Steam, Discord, ...) join their app bucket.
void apply_app_groups(std::vector<Rule>& rules);

// Builds the list of app groups in display order, optionally including only
// "available" rules (detected for external rules, detected or no-detect for
// builtin/custom) and optionally including non-featured apps (expert only).
std::vector<AppGroup> build_app_groups(const std::vector<Rule>& rules, bool available_only,
                                       bool include_non_featured);

// True when the rule counts as available on this machine (builtin/custom rules
// without detection keys are always available; everything else needs detected).
bool rule_is_available(const Rule& rule);

// Enables/disables the rules of one app group to reach `level`:
//  - Minimal: safe rules on, everything else off
//  - Standard: safe + privacy on, session/aggressive off
//  - Full: safe + privacy + session on, aggressive off (caller must confirm
//    Session Guard when session rules exist)
//  - Off: all group rules off
// Only available, non-aggressive rules take part. Returns the ids to enable
// and the ids to disable.
struct LevelChange {
    std::vector<std::wstring> enable_ids;
    std::vector<std::wstring> disable_ids;
    bool includes_session = false;
    int session_rule_count = 0;
};
LevelChange level_selection_for_group(const AppGroup& group, const std::vector<Rule>& rules, CleanLevel level);

// Derives the current level of a group from the enabled rule ids:
// 0 Off, 1 Minimal, 2 Standard, 3 Full, or -1 when the selection is a custom
// subset (expert mode edits that do not match a full level).
int derive_group_level(const AppGroup& group, const std::vector<Rule>& rules,
                       const std::vector<std::wstring>& enabled_ids);
