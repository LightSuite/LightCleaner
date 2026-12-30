#pragma once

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
bool shell_entries_set_enabled(const std::vector<ShellEntry>& entries, bool enabled,
                               std::wstring& error);
