#pragma once

#include <functional>
#include <string>
#include <vector>

#include "../core/default_apps.h"

// Live status callback for long association operations (worker thread).
using DefaultAppProgress = std::function<void(const std::wstring& status)>;

struct CategoryState {
    AppCategory category = AppCategory::Browser;
    std::wstring current_progid; // single effective ProgID when not mixed
    std::wstring current_app;    // friendly app name or "Mixed (N apps)"
    bool mixed = false;
    int mixed_count = 0;
    std::vector<DefaultAppCandidate> candidates;
};

struct DefaultAppsSnapshot {
    std::vector<CategoryState> categories;
    bool has_backup = false;
};

struct CategoryApplyResult {
    bool ok = false;
    int requested = 0;
    int applied = 0;
    int failed = 0;
    std::wstring error;
    std::vector<std::wstring> failed_assocs;
};

// Enumerates installed default-app candidates from RegisteredApplications,
// StartMenuInternet, HKCR\Applications and OpenWithProgids (registry only) and
// reports the effective default per category. Read-only, safe in DEV.
DefaultAppsSnapshot enumerate_default_apps();

// Applies app as the default for every association in category through one
// assoc_hash::apply_defaults_batch call (one context, one SHChangeNotify),
// saving the previous effective ProgIDs in assoc-backup.ini first. Blocked in
// DEV mode.
CategoryApplyResult apply_default_app_category(AppCategory category,
                                               const DefaultAppCandidate& app,
                                               const DefaultAppProgress& progress = {});

// Restores the ProgIDs saved in assoc-backup.ini with one batch and deletes /
// prunes the backup. Blocked in DEV mode.
bool restore_previous_defaults(std::wstring& summary, int& restored, int& failed,
                               const DefaultAppProgress& progress = {});

bool has_previous_defaults();

// Opens Windows Settings > Default apps (explicit manual fallback). Blocked
// in DEV mode.
bool open_default_apps_settings(std::wstring& error);
