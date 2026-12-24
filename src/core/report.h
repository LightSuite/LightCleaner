#pragma once

#include <string>

#include "scan_types.h"

// One-line human summary: "Cleaned 412 MB (1,203 files), skipped 12, failed 0 in 1.4 s".
std::wstring report_summary_line(const CleanReport& r);
// Human-readable ordered TXT log: header/totals + rules sorted by bytes freed.
std::wstring report_to_text(const CleanReport& r);
// Legacy CSV log content (kept for parsing older logs/tests).
std::wstring report_to_csv(const CleanReport& r);
// CSV field escaping (quotes doubled, wrapped when needed).
std::wstring csv_escape(const std::wstring& value);
// Parses the total row back from a CSV log (used by the schedule "last run").
bool report_parse_last_totals(const std::wstring& csv, unsigned long long& bytes, size_t& cleaned,
                              size_t& skipped, size_t& failed);
