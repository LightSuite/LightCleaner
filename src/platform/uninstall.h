#pragma once

#include <string>
#include <vector>

#include "../core/uninstall_logic.h"
#include "../core/scan_types.h"

// Result of a leftover scan: file-like items first, registry keys last; bytes
// excludes registry keys.
struct LeftoverScanResult {
    std::vector<LeftoverItem> items;
    unsigned long long bytes = 0;
};

// Enumerates listable installed programs from the Uninstall registry keys
// (HKCU + HKLM 64/32 views), filtered with uninstall_program_is_listable().
std::vector<InstalledProgram> enumerate_installed_programs();

// Launches the program's uninstaller (normalized MSI command) and blocks until
// it exits. Returns false with error when it cannot be started.
bool run_program_uninstaller(const InstalledProgram& program, std::wstring& error);

// Captures the pre-uninstall trace: install location, matching AppData /
// ProgramData / Program Files folders, uninstall/vendor registry keys and
// Start Menu / Desktop shortcuts. Never includes forbidden system paths/keys.
TraceSnapshot capture_trace_snapshot(const InstalledProgram& program);

// Scans leftovers after an uninstall (or standalone when snapshot is empty):
//  - snapshot paths/keys still present
//  - narrow name/publisher heuristics under AppData, ProgramData, Program Files,
//    HKCU\Software and HKLM\Software (for standalone scans)
// Sizes directories/files; registry keys report 0 bytes. Thread-safe.
LeftoverScanResult scan_leftovers(const InstalledProgram& program, const TraceSnapshot& snapshot);

// Removes the selected leftovers: files/dirs through the Recycle Bin when
// recycle_files is true (permanent fallback), registry keys exported to
// backup_dir first. Returns a report ("uninstall:<app>").
CleanReport remove_leftovers(const std::vector<LeftoverItem>& items, bool recycle_files,
                             const std::wstring& backup_dir, const std::wstring& mode);
