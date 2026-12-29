#pragma once

#include <string>
#include <vector>

#include "tune.h"

enum class DebloatCategory {
    Ads = 0,
    Telemetry,
    Ai,
    Search,
    Shell,
    Cloud,
    Privacy,
    Apps,
    Tasks,
    Services
};
constexpr int kDebloatCategoryCount = 10;

enum class DebloatOpKind {
    Registry = 0,
    ServiceStart = 1,
    ScheduledTask = 2,
    AppxPackage = 3,
    Command = 4
};

struct DebloatOp {
    DebloatOpKind kind = DebloatOpKind::Registry;
    TuneOp tune;               // Registry / ServiceStart
    std::wstring task_path;    // ScheduledTask (full path)
    std::wstring package_name; // AppxPackage
    std::wstring store_id;     // AppxPackage Store product id
    std::wstring command_id;   // Command (currently "onedrive_uninstall")
};

struct DebloatTweak {
    std::wstring id;
    DebloatCategory category = DebloatCategory::Ads;
    std::wstring title;
    std::wstring description;
    bool advanced = false;
    bool requires_admin = false;
    bool needs_explorer_restart = false;
    bool needs_sign_out = false;
    bool needs_reboot = false;
    std::vector<DebloatOp> ops;
};

const std::vector<DebloatTweak>& debloat_catalog();
const DebloatTweak* find_debloat(const std::wstring& id);
std::wstring debloat_category_label(DebloatCategory category);
std::wstring debloat_op_identity(const DebloatOp& op);
bool debloat_tweak_requires_admin(const DebloatTweak& tweak);
bool debloat_tweak_has_removal(const DebloatTweak& tweak);
std::vector<const DebloatTweak*> debloat_safe_preset();
// Level 2 preset: all non-removal rows (safe + advanced policies, tasks and
// services). App/OneDrive removals stay manual with confirmation.
std::vector<const DebloatTweak*> debloat_standard_preset();

// Saved original state. One record per applied tweak, keyed by stable op
// identity so catalog reordering never restores the wrong original.
struct DebloatSavedOp {
    std::wstring identity;
    DebloatOpKind kind = DebloatOpKind::Registry;
    // Registry / service
    TuneValue reg_value;
    bool key_existed = true;
    bool service_existed = true;
    bool service_running = false;
    // Scheduled task
    bool task_existed = false;
    bool task_enabled = true;
    // Appx
    bool appx_installed = false;
    std::wstring appx_full_name;
    std::wstring appx_family;
    std::wstring appx_version;
    // Command (OneDrive)
    bool command_installed = false;
    std::wstring command_meta;
};
struct DebloatSavedTweak {
    std::wstring id;
    std::vector<DebloatSavedOp> ops;
};
const DebloatSavedTweak* find_debloat_saved(const std::vector<DebloatSavedTweak>& saved,
                                             const std::wstring& id);
std::vector<DebloatSavedTweak>& upsert_debloat_saved(std::vector<DebloatSavedTweak>& saved,
                                                     const DebloatSavedTweak& entry);
bool remove_debloat_saved(std::vector<DebloatSavedTweak>& saved, const std::wstring& id);
const DebloatSavedOp* find_debloat_saved_op(const DebloatSavedTweak* entry,
                                            const std::wstring& identity);
// Debloat rows that Restore defaults must revert, in reverse catalog order:
// every saved row plus every available row whose current state differs from
// the catalog defaults/unavailable default (at_default aligned with catalog).
std::vector<const DebloatTweak*> debloat_restore_defaults_targets(
    const std::vector<DebloatSavedTweak>& saved, const std::vector<bool>& available,
    const std::vector<bool>& at_default);

std::wstring debloat_state_to_ini(const std::vector<DebloatSavedTweak>& saved);
std::vector<DebloatSavedTweak> debloat_state_from_ini(const std::wstring& text);
