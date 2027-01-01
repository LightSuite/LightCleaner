#pragma once

#include <functional>
#include <string>
#include <vector>

#include "../core/shell_entries.h"

// Enumerates Explorer context-menu entries (COM ContextMenuHandlers and static
// shell verbs) from the merged HKCR view (HKCU\Software\Classes overrides
// HKLM) and reports the per-user disable state. Registry + version info only:
// no shell or process calls per entry.
std::vector<ShellEntry> enumerate_shell_entries();

// Applies a batch of entry state changes (single entry, program-level master
// toggle or Restore all): writes HKCU values only, then emits ONE
// SHChangeNotify(SHCNE_ASSOCCHANGED). Never touches HKLM Blocked/LegacyDisable.
// Returns false with a user-facing error when any entry failed or is
// system-blocked. Blocked entirely in DEV mode.
// Live progress: done/total entries and the label of the entry just handled.
using ShellProgress = std::function<void(int done, int total, const std::wstring& label)>;

bool shell_entries_set_enabled(const std::vector<ShellEntry>& entries, bool enabled,
                               std::wstring& error, const ShellProgress& progress = {});

// Saves the current enabled state of every togglable entry once (so Restore can
// return to the user's original shell menu). Later calls keep the first
// snapshot. Blocked in DEV mode; returns false on write failure.
bool shell_backup_save_if_missing(const std::vector<ShellEntry>& entries);
bool shell_backup_exists();

// Restores the states saved by shell_backup_save_if_missing for entries that
// still exist and are togglable, in one batch/notify; deletes the snapshot when
// fully restored. Blocked in DEV mode.
bool shell_entries_restore_backup(const std::vector<ShellEntry>& entries, int& restored,
                                  std::wstring& error, const ShellProgress& progress = {});

// Best-effort uninstall helper: enumerates entries and restores/removes the
// saved shell-backup.ini snapshot for the current user. Returns true when no
// snapshot remains. Blocked in DEV mode.
bool shell_entries_restore_on_uninstall(int& restored, std::wstring& error);
