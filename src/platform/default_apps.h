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
};

// Result of opening Windows Settings for a category/app choice. No registry
// association writes are performed; Windows asks the user to confirm.
struct CategoryApplyResult {
    bool ok = false;
    int requested = 0;
    std::wstring app_name;
    std::wstring uri;     // Windows Settings URI opened
    std::wstring message; // confirmation note shown in the UI when ok
    std::wstring error;
};

// Enumerates installed default-app candidates from RegisteredApplications,
// StartMenuInternet, HKCR\Applications and OpenWithProgids (registry only) and
// reports the effective default per category read-only (UserChoiceLatest ->
// UserChoice -> HKCU Classes -> HKCR). Safe in DEV.
DefaultAppsSnapshot enumerate_default_apps();

// Opens Windows Settings > Default apps for the chosen app/category using the
// documented ms-settings URI (per-app registeredAppUser filter when known,
// generic fallback otherwise). Never writes UserChoice/UserChoiceLatest or any
// association registry value. Blocked in DEV mode.
CategoryApplyResult open_default_app_category_settings(
    AppCategory category, const DefaultAppCandidate& app,
    const DefaultAppProgress& progress = {});

// Opens Windows Settings > Default apps (generic page). Blocked in DEV mode.
bool open_default_apps_settings(std::wstring& error);

// Removes the legacy assoc-backup.ini left by older versions (informational
// only; protected UserChoice values are never restored or rewritten). Blocked
// in DEV mode.
void discard_legacy_assoc_backup();
