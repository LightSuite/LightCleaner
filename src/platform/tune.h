#pragma once

#include <string>
#include <vector>

#include "../core/tune.h"

// Reads one registry value as a TuneValue (Absent when missing). For service
// start-type ops the Service Control Manager is queried instead.
TuneValue tune_read_reg_value(const TuneOp& op);
void tune_read_all(const TuneTweak& tweak, std::vector<TuneValue>& out);

// SCM service state (start type + running flag). Returns false only when the
// SCM cannot be opened; a missing service returns true with exists=false.
bool tune_service_state(const std::wstring& name, bool& exists, unsigned long& start_type,
                        bool& running);

// Writes one original/target value preserving raw registry type+bytes.
// For service ops, start_service_if_was_running restarts the service after
// restoring its start type (used on revert).
bool tune_write_tune_value(const TuneOp& op, const TuneValue& value,
                           bool start_service_if_was_running, std::wstring& error);

// Applies all ops of a tweak. Before the first change the current values are
// recorded in `saved` (keeping existing originals when re-applying). With
// persist_state the restore record is written atomically BEFORE any mutation
// (write-ahead); a failed apply rolls back prior ops and the state file.
// Registry/service writes are blocked entirely in DEV mode.
bool tune_apply(const TuneTweak& tweak, std::vector<TuneSavedTweak>& saved, std::wstring& error,
                bool persist_state = false);
// Restores the recorded originals (or the catalog defaults only when no record
// exists; callers must confirm that fallback), then drops the saved record.
// Removes empty keys created by apply. Blocked in DEV mode.
bool tune_revert(const TuneTweak& tweak, std::vector<TuneSavedTweak>& saved, std::wstring& error,
                 bool persist_state = false);

// Saved original values live under the app data root (tune_state.ini + .bak).
void tune_state_load(std::vector<TuneSavedTweak>& out);
bool tune_state_save(const std::vector<TuneSavedTweak>& saved);
