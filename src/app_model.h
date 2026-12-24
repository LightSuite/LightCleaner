#pragma once

#include <string>
#include <vector>

#include "core/levels.h"
#include "core/rule.h"
#include "core/rules_loader.h"
#include "core/settings.h"

struct RuleSourceInfo {
    std::wstring custom_path;
    std::wstring winapp3_path;
    bool custom_loaded = false;
    bool winapp3_loaded = false;
    int custom_entries = 0;
    int winapp3_entries = 0;
};

// Owns the persisted settings + loaded rule database (builtin, bundled
// Winapp2.ini, custom file, optional imported Winapp3.ini).
struct AppModel {
    AppSettings settings;
    std::vector<Rule> rules;
    RulesLoadResult meta;
    RuleSourceInfo sources;
    bool first_run = false;

    // Reads config + embedded resources + external rule files and evaluates
    // detection. Returns false with error only when embedded data is missing.
    bool load(std::wstring& error);
    // Re-reads the rule database (after importing custom/Winapp3.ini) and
    // re-applies valid selection.
    void reload_rules();
    void save_settings() const;
    // Drops stale ids and (with Session Guard on) session rules from
    // enabled_rule_ids; on first run selects builtin safe defaults.
    void ensure_valid_selection();
    const Rule* find_rule(const std::wstring& id) const;
    int rule_index(const std::wstring& id) const;
    bool is_enabled(const std::wstring& id) const;
    void set_enabled(const std::wstring& id, bool enabled, bool save = true);

    // Standard-mode app groups: every detected app on this PC (curated apps
    // with built-in rules first, then all other detected Winapp2.ini apps).
    std::vector<AppGroup> standard_groups() const;
    // Applies Off/Minimal/Standard/Full to every rule of one app group.
    void apply_group_level(const AppGroup& group, CleanLevel level);
    // Current level of a group: 0..3 or -1 for a custom (expert) selection.
    int group_level(const AppGroup& group) const;
};

// Loads the embedded rules + config without touching startup state (headless flows).
bool load_model_for_cli(AppModel& model, std::wstring& error);
// Writes the --analyze JSON dry-run summary.
bool write_analyze_json(const AppModel& model, const std::vector<size_t>& indices, const std::string& path,
                        std::wstring& error);
