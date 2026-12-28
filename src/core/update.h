#pragma once

#include <string>
#include <vector>

// Pure update/release helpers (no Win32/network). Used by the in-app updater.

struct UpdateAsset {
    std::wstring name;
    std::wstring url;
    unsigned long long size = 0;
};

struct UpdateReleaseInfo {
    std::wstring tag;
    std::wstring html_url;
    std::vector<UpdateAsset> assets;
    bool valid = false;
};

bool parse_version_int(const std::wstring& text, int& major, int& minor, int& patch);
// Returns -1, 0 or 1 comparing version strings such as "v1.7.0" / "1.6.1".
int compare_versions(const std::wstring& a, const std::wstring& b);

// Parses the flat GitHub "releases/latest" payload. html_url must start with
// repo_url_prefix ("https://github.com/LightSuite/LightCleaner/releases/").
UpdateReleaseInfo parse_latest_release_json(const std::wstring& json, const std::wstring& repo_url_prefix);
const UpdateAsset* pick_setup_asset(const UpdateReleaseInfo& info);
const UpdateAsset* find_checksum_asset(const UpdateReleaseInfo& info, const UpdateAsset& setup);
bool is_allowed_update_url(const std::wstring& url);
std::wstring extract_sha256_hex(const std::wstring& text);
bool sha256_equal_hex(const std::wstring& a, const std::wstring& b);
