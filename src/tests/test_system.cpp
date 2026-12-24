#include <windows.h>
#include <objbase.h>

#include <cstdio>
#include <string>
#include <vector>

#include "test_util.h"

#include "../core/schedule.h"
#include "../core/settings.h"
#include "../core/startup_logic.h"
#include "../core/uninstall_logic.h"
#include "../platform/startup.h"
#include "../platform/task_scheduler.h"
#include "../platform/uninstall.h"
#include "../platform/util.h"

void test_system()
{
    // ------------------------------------------------------- startup (read-only)
    std::vector<StartupEntry> entries = enumerate_startup_entries();
    bool all_valid = true;
    for (const StartupEntry& entry : entries) {
        if (entry.name.empty() || entry.id.empty())
            all_valid = false;
    }
    CHECK(all_valid);

    std::wstring self_exe;
    const bool self_enabled = startup_self_is_enabled(self_exe);
    CHECK(self_enabled || self_exe.empty());
    CHECK(startup_resolve_command_path(L"").empty());

    // ------------------------------------------------ installed programs (read-only)
    std::vector<InstalledProgram> programs = enumerate_installed_programs();
    bool programs_valid = true;
    for (const InstalledProgram& program : programs) {
        if (program.display_name.empty() || program.reg_key.empty())
            programs_valid = false;
    }
    CHECK(programs_valid);

    // --------------------------------------------- task scheduler create/query/delete
    const HRESULT hr_com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    const bool com_initialized = SUCCEEDED(hr_com);
    const bool com_usable = com_initialized || hr_com == RPC_E_CHANGED_MODE;
    CHECK_MSG(com_usable, L"COM could not be initialized");

    wchar_t name_buf[96] = {};
    swprintf(name_buf, 96, L"LightCleaner test %lu", static_cast<unsigned long>(GetCurrentProcessId()));
    const std::wstring profile_name = name_buf;

    if (com_usable) {
        ScheduleProfile profile;
        profile.id = L"system_test";
        profile.name = profile_name;
        profile.enabled = true;
        profile.frequency = 0;
        profile.hour = 3;
        profile.minute = 0;

        std::wstring error;
        const bool created = task_upsert(profile, exe_path(), error);
        CHECK_MSG(created, error);
        if (created) {
            TaskInfo info;
            const bool queried = task_query(profile.name, info);
            CHECK_MSG(queried, info.error);
            CHECK(info.exists);
            CHECK(info.enabled);
            CHECK_MSG(info.next_run_unix > 0, info.error);
        }

        // Always clean up the task, even when a check above failed.
        std::wstring delete_error;
        const bool deleted = task_delete(profile.name, delete_error);
        CHECK_MSG(deleted, delete_error);

        TaskInfo after;
        CHECK(task_query(profile.name, after));
        CHECK(!after.exists);

        const std::wstring missing_name = profile_name + L" missing";
        std::wstring missing_error;
        CHECK_MSG(task_delete(missing_name, missing_error), missing_error);
        TaskInfo missing_info;
        CHECK(task_query(missing_name, missing_info));
        CHECK(!missing_info.exists);
        CHECK(missing_info.error.empty());
    }

    if (com_initialized)
        CoUninitialize();
}
