#pragma once

#include <map>
#include <string>
#include <vector>

// Pure global-default-app model: category/association lists, candidate
// selection, read-only effective-ProgID resolution, Windows Settings URI
// selection/encoding and per-category plans. Win32-free; the platform layer
// enumerates apps read-only and opens Windows Settings for confirmation.

enum class AppCategory {
    Browser = 0,
    Music,
    Video,
    Images,
    Pdf,
    Archives,
    Text,
    Count
};

constexpr int kAppCategoryCount = static_cast<int>(AppCategory::Count);

struct AssocDef {
    AppCategory category;
    const wchar_t* assoc; // ".mp3" extension or "http" URL scheme
    bool is_url;
};

// Single source of truth for the categories and their associations.
const std::vector<AssocDef>& default_app_assocs();
std::vector<AssocDef> category_assocs(AppCategory category);
const wchar_t* default_app_category_name(AppCategory category);
const wchar_t* default_app_category_id(AppCategory category);
const AssocDef* find_default_app_assoc(const std::wstring& assoc, bool* is_url = nullptr);

// Lowercase key; extensions always carry a leading dot, URL schemes do not.
std::wstring normalize_assoc_key(const std::wstring& assoc, bool is_url);

struct DefaultAppCandidate {
    std::wstring app_id;    // normalized exe path, or current ProgID fallback
    std::wstring name;      // friendly app name
    std::wstring exe_path;  // display exe path (may be empty)
    std::wstring progid;    // generic/fallback ProgID for this app
    // RegisteredApplications value name when known (for the Settings
    // registeredAppUser filter); empty otherwise.
    std::wstring registered_name;
    // normalized assoc key -> ProgID declared by this app
    std::map<std::wstring, std::wstring> assoc_progids;
    int coverage = 0; // number of category assocs covered (computed by helper)
};

// Number of assocs in category that the app maps to a non-empty ProgID.
int candidate_category_coverage(const DefaultAppCandidate& app, AppCategory category);
// Maps an assoc key to the candidate's ProgID (declared mapping or fallback).
std::wstring candidate_progid_for(const DefaultAppCandidate& app, const std::wstring& assoc_key,
                                  bool is_url);

// Picks the candidates for a category: >= 1 mapped assoc, sorted by coverage
// desc then name, deduped by app_id/name, capped; the current default's app is
// always first (a synthetic candidate is created when its app is unknown).
std::vector<DefaultAppCandidate> select_category_candidates(
    const std::vector<DefaultAppCandidate>& apps, AppCategory category,
    const std::wstring& current_progid, const std::wstring& current_name,
    const std::wstring& current_exe = std::wstring(), size_t cap = 12);

struct AssocApplyPlan {
    std::vector<std::wstring> assocs;  // normalized keys in category order
    std::vector<std::wstring> progids; // parallel target ProgIDs
    std::vector<bool> is_url;          // parallel root selector
    std::vector<std::wstring> skipped; // assocs the app cannot handle
};

// Plan for setting app as the category default. Assocs the app does not
// declare use its generic fallback ProgID when one is known; otherwise skipped.
AssocApplyPlan plan_category_apply(const DefaultAppCandidate& app, AppCategory category);

// Summarizes effective ProgIDs for a category's assocs. progid_names maps
// lowercase ProgID -> friendly app name. Sets mixed when >1 distinct app.
std::wstring summarize_current_default(const std::vector<std::wstring>& progids,
                                       const std::map<std::wstring, std::wstring>& progid_names,
                                       bool& mixed, int& distinct);

// Read-only effective ProgID priority used by the probe:
// UserChoiceLatest > UserChoice > HKCU Classes > HKCR.
std::wstring resolve_effective_progid(const std::wstring& userchoice_latest,
                                      const std::wstring& userchoice,
                                      const std::wstring& hkcu_classes,
                                      const std::wstring& hkcr);

// Percent-encodes a query value as UTF-8 (unreserved: A-Z a-z 0-9 - _ . ~).
std::wstring encode_uri_component(const std::wstring& value);

// Documented Windows Settings Default apps URI. Uses the per-app filter when
// a registered application name is known, otherwise the generic page.
std::wstring default_apps_settings_uri(const std::wstring& registered_name);

struct DefaultSettingsPlan {
    std::wstring registered_name;
    std::wstring uri;
    std::vector<std::wstring> assocs; // category associations the app covers
};

// Plan for sending the user to Windows Settings to confirm app as the
// category default. Never produces registry writes.
DefaultSettingsPlan plan_default_app_settings(const DefaultAppCandidate& app,
                                              AppCategory category);
