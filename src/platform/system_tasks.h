#pragma once

#include <string>

struct SystemTaskInfo {
    bool exists = false;
    bool enabled = true;
};

// Queries/sets the Enabled flag of an existing Task Scheduler task by full path
// (e.g. "\Microsoft\Windows\Application Experience\StartupAppTask").
// Never creates, deletes, or rewrites task definitions. Missing tasks return
// exists=false (query) / an error (set). Mutations are blocked in DEV mode.
bool system_task_query(const std::wstring& path, SystemTaskInfo& info);
bool system_task_set_enabled(const std::wstring& path, bool enabled, std::wstring& error);
