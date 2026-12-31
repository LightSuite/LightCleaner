#pragma once

#include <string>
#include <vector>

#include "../core/debloat.h"

enum class DebloatRowStatus {
    NotApplied = 0,
    Applied = 1,
    Drifted = 2,
    Unavailable = 3
};

// State file: %APPDATA%\LightCleaner[-DEV]\debloat_state.ini (+ .bak).
void debloat_state_load(std::vector<DebloatSavedTweak>& out);
bool debloat_state_save(const std::vector<DebloatSavedTweak>& saved);

// Reads status, availability and default-equality for every catalog row
// (aligned with debloat_catalog()). Uses registry/SCM/task queries plus one
// batched Appx query. Read-only; safe in DEV.
void debloat_refresh_states(const std::vector<DebloatSavedTweak>& saved,
                            std::vector<int>& statuses, std::vector<bool>& available,
                            std::vector<bool>& at_default);

// Frees the batched AppX package cache retained across debloat refreshes and
// page visits (120 s TTL, invalidated on apply/revert, cleared on shutdown).
void debloat_clear_appx_cache();

// Apply/revert a row. With persist_state the restore record is written
// atomically BEFORE any mutation (write-ahead); failures roll back prior ops
// and restore the previous state file. All mutations are blocked in DEV.
bool debloat_apply(const DebloatTweak& tweak, std::vector<DebloatSavedTweak>& saved,
                   std::wstring& error, bool persist_state = true);
bool debloat_revert(const DebloatTweak& tweak, std::vector<DebloatSavedTweak>& saved,
                    std::wstring& error, bool persist_state = true);
