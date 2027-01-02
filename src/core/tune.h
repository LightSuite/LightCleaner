#pragma once

#include <string>
#include <vector>

enum class TuneValueKind {
    Absent = 0,
    String = 1,
    Dword = 2,
    Qword = 3,
    ExpandString = 4,
    MultiString = 5,
    Binary = 6,
    None = 7
};

struct TuneValue {
    TuneValueKind kind = TuneValueKind::Absent;
    std::wstring text;
    unsigned long long number = 0;
    std::vector<unsigned char> bytes; // exact raw registry bytes when read
    unsigned long raw_type = 0;       // original REG_* type when read
};

TuneValue tune_absent();
TuneValue tune_string(const std::wstring& text);
TuneValue tune_dword(unsigned long number);
TuneValue tune_qword(unsigned long long number);
TuneValue tune_expand_string(const std::wstring& text);
TuneValue tune_multi_string(const std::vector<unsigned char>& bytes);
TuneValue tune_binary(const std::vector<unsigned char>& bytes);
TuneValue tune_none(const std::vector<unsigned char>& bytes);
bool tune_values_equal(const TuneValue& a, const TuneValue& b);

struct TuneOp {
    std::wstring key_path;
    std::wstring value_name;
    TuneValue target;
    TuneValue default_value;
    // Non-empty for service start-type ops (value_name == "Start"): the
    // platform layer applies/reads it through the Service Control Manager.
    std::wstring service_name{};
};

// Stable identity of an op (survives catalog reordering).
std::wstring tune_op_identity(const TuneOp& op);
std::wstring tune_value_to_field(const TuneValue& value);
bool tune_value_from_field(const std::wstring& field, TuneValue& out);

enum class TuneCategory { Explorer = 0, System = 1, Gaming = 2, Services = 3, MemoryDisk = 4 };
constexpr int kTuneCategoryCount = 5;

struct TuneTweak {
    std::wstring id;
    TuneCategory category = TuneCategory::Explorer;
    std::wstring title;
    std::wstring description;
    bool advanced = false;
    bool requires_admin = false;
    bool needs_explorer_restart = false;
    std::vector<TuneOp> ops;
    bool needs_reboot = false;
};

// Curated, reversible tweaks that keep Windows' default visuals and previews.
const std::vector<TuneTweak>& tune_catalog();
// Level 2 preset: every reversible tweak in the catalog (safe + advanced).
std::vector<const TuneTweak*> tune_standard_preset();
// Ordered tweaks offered by the Boost page's optional Game boost section.
std::vector<const TuneTweak*> game_boost_catalog();
const TuneTweak* find_tune(const std::wstring& id);
std::wstring tune_category_label(TuneCategory category);
bool tune_op_is_satisfied(const TuneOp& op, const TuneValue& current);
bool tune_tweak_is_applied(const TuneTweak& tweak, const std::vector<TuneValue>& current_values);
bool tune_tweak_is_default(const TuneTweak& tweak, const std::vector<TuneValue>& current_values);
bool tune_ops_require_admin(const std::vector<TuneOp>& ops);

// Original values captured before applying a tweak, persisted between runs.
struct TuneSavedTweak {
    std::wstring id;
    std::vector<TuneValue> originals;
    std::vector<bool> keys_existed;    // per op: registry key existed before apply
    std::vector<bool> service_running; // per op: service was running before apply
};
const TuneSavedTweak* find_saved_tweak(const std::vector<TuneSavedTweak>& saved, const std::wstring& id);
std::vector<TuneSavedTweak>& upsert_saved_tweak(std::vector<TuneSavedTweak>& saved,
                                                const TuneSavedTweak& entry);
bool remove_saved_tweak(std::vector<TuneSavedTweak>& saved, const std::wstring& id);
// Optimize rows that Restore defaults must revert, in reverse catalog order:
// every tweak with a saved original record or current values differing from
// the catalog defaults (at_default aligned with the catalog).
std::vector<const TuneTweak*> tune_restore_defaults_targets(
    const std::vector<TuneSavedTweak>& saved, const std::vector<bool>& at_default);

std::wstring tune_state_to_ini(const std::vector<TuneSavedTweak>& saved);
std::vector<TuneSavedTweak> tune_state_from_ini(const std::wstring& text);
