#pragma once

#include <string>

// Headless entry points used by CLI flags and Task Scheduler:
//   --auto-clean --profile "<name>" [--quiet]
//   --analyze [--profile "<name>"] --json <path>
// Both return a process exit code (0 = success).
int run_auto_clean_cli(const std::wstring& profile_name, bool quiet);
int run_analyze_cli(const std::wstring& profile_name, const std::wstring& json_path);
