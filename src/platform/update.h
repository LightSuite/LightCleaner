#pragma once

#include <string>

#include "../core/update.h"

// In-app updater platform layer (GitHub Releases + WinHTTP + SHA-256).
// DEV mode blocks all network and installer actions.

struct UpdateCheckResult {
    bool ok = false;
    bool update_available = false;
    std::wstring current_version;
    std::wstring latest_version;
    std::wstring release_url;
    std::wstring setup_url;
    std::wstring checksum_url;
    std::wstring asset_name;
    std::wstring error;
};

// Synchronous (call from a worker thread): fetches releases/latest, parses it
// and compares with current_version.
bool update_check_latest(const std::wstring& current_version, UpdateCheckResult& out);

// Downloads the setup asset + its .sha256 sidecar, verifies SHA-256 and returns
// the verified local setup path.
bool update_download_verified(const UpdateCheckResult& info, std::wstring& out_setup_path,
                              std::wstring& error);

// Starts the verified setup unattended in the current install directory. The
// setup closes the running app, replaces files and relaunches the new build.
bool update_launch_installer(const std::wstring& setup_path, std::wstring& error);
