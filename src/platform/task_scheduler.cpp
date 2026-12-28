#include "task_scheduler.h"

#include <windows.h>
#include <objbase.h>
#include <oleauto.h>
#include <shellapi.h>
#include <taskschd.h>

#include <algorithm>
#include <cstdio>
#include <string>
#include <vector>

#include "util.h"
#include "../core/schedule.h"

namespace {

template <typename T>
struct ComPtr {
    T* p = nullptr;
    ComPtr() = default;
    ComPtr(const ComPtr&) = delete;
    ComPtr& operator=(const ComPtr&) = delete;
    ~ComPtr()
    {
        if (p)
            p->Release();
    }
    T* operator->() const { return p; }
    T* get() const { return p; }
    void reset()
    {
        if (p) {
            p->Release();
            p = nullptr;
        }
    }
};

struct Bstr {
    BSTR p = nullptr;
    Bstr() = default;
    explicit Bstr(const std::wstring& s)
        : p(SysAllocStringLen(s.data(), static_cast<UINT>(s.size())))
    {
    }
    Bstr(const Bstr&) = delete;
    Bstr& operator=(const Bstr&) = delete;
    ~Bstr()
    {
        if (p)
            SysFreeString(p);
    }
    operator BSTR() const { return p; }
    bool valid() const { return p != nullptr; }
};

std::wstring hresult_text(HRESULT hr)
{
    wchar_t hex[16] = {};
    swprintf(hex, 16, L"0x%08lX", static_cast<unsigned long>(hr));
    std::wstring message;
    if (HRESULT_FACILITY(hr) == FACILITY_WIN32) {
        DWORD code = HRESULT_CODE(hr);
        if (code != 0)
            message = format_win_error(code);
    } else {
        wchar_t buf[512] = {};
        DWORD n = FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr,
                                 static_cast<DWORD>(hr), 0, buf, 512, nullptr);
        if (n > 0) {
            while (n > 0 && (buf[n - 1] == L'\r' || buf[n - 1] == L'\n' || buf[n - 1] == L' '))
                --n;
            message.assign(buf, n);
        }
    }
    if (message.empty())
        return hex;
    return std::wstring(hex) + L": " + message;
}

std::wstring task_name_for(const std::wstring& profile_name)
{
    ScheduleProfile temp;
    temp.name = profile_name;
    return task_name_for_profile(temp);
}

bool is_not_found(HRESULT hr)
{
    if (HRESULT_FACILITY(hr) == FACILITY_WIN32) {
        DWORD code = HRESULT_CODE(hr);
        if (code == ERROR_FILE_NOT_FOUND || code == ERROR_PATH_NOT_FOUND)
            return true;
    }
    return false;
}

// Connects to the local Task Scheduler service. Caller must have COM initialized.
bool connect_service(ComPtr<ITaskService>& service, std::wstring& error)
{
    HRESULT hr = CoCreateInstance(CLSID_TaskScheduler, nullptr, CLSCTX_INPROC_SERVER, IID_ITaskService,
                                  reinterpret_cast<void**>(&service.p));
    if (FAILED(hr) || !service.p) {
        error = L"Could not connect to Task Scheduler: " + hresult_text(FAILED(hr) ? hr : E_FAIL);
        return false;
    }
    VARIANT empty;
    VariantInit(&empty);
    hr = service.p->Connect(empty, empty, empty, empty);
    if (FAILED(hr)) {
        error = L"Could not connect to Task Scheduler: " + hresult_text(hr);
        service.reset();
        return false;
    }
    return true;
}

bool get_root_folder(ComPtr<ITaskService>& service, ComPtr<ITaskFolder>& folder, std::wstring& error)
{
    if (!connect_service(service, error))
        return false;
    Bstr root(L"\\");
    if (!root.valid()) {
        error = L"Out of memory.";
        return false;
    }
    HRESULT hr = service.p->GetFolder(root, &folder.p);
    if (FAILED(hr) || !folder.p) {
        error = L"Could not open the Task Scheduler root folder: " +
                hresult_text(FAILED(hr) ? hr : E_FAIL);
        return false;
    }
    return true;
}

HRESULT register_task_for_current_user(ITaskFolder* folder, const std::wstring& name, ITaskDefinition* def)
{
    if (!folder || !def)
        return E_INVALIDARG;
    ComPtr<IRegisteredTask> registered;
    Bstr task_name(name);
    if (!task_name.valid())
        return E_OUTOFMEMORY;
    VARIANT user;
    VARIANT password;
    VARIANT sddl;
    VariantInit(&user);
    VariantInit(&password);
    VariantInit(&sddl);
    HRESULT hr = folder->RegisterTaskDefinition(task_name, def, TASK_CREATE_OR_UPDATE, user, password,
                                                TASK_LOGON_INTERACTIVE_TOKEN, sddl, &registered.p);
    if (FAILED(hr)) {
        // Fall back to an explicit user name when the empty user variant is rejected.
        wchar_t user_buf[256] = {};
        DWORD user_len = 256;
        if (GetUserNameW(user_buf, &user_len)) {
            VARIANT named_user;
            VariantInit(&named_user);
            named_user.vt = VT_BSTR;
            named_user.bstrVal = SysAllocString(user_buf);
            if (named_user.bstrVal) {
                VariantInit(&password);
                VariantInit(&sddl);
                hr = folder->RegisterTaskDefinition(task_name, def, TASK_CREATE_OR_UPDATE, named_user,
                                                    password, TASK_LOGON_INTERACTIVE_TOKEN, sddl,
                                                    &registered.p);
                VariantClear(&named_user);
            }
        }
    }
    return hr;
}

int days_in_month(int year, int month)
{
    static const int kDays[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    if (month < 1 || month > 12)
        return 30;
    if (month == 2) {
        bool leap = (year % 4 == 0 && year % 100 != 0) || (year % 400 == 0);
        return leap ? 29 : 28;
    }
    return kDays[month - 1];
}

void add_days(SYSTEMTIME& st, int days)
{
    for (int i = 0; i < days; ++i) {
        st.wDay = static_cast<WORD>(st.wDay + 1);
        if (st.wDay > static_cast<WORD>(days_in_month(st.wYear, st.wMonth))) {
            st.wDay = 1;
            st.wMonth = static_cast<WORD>(st.wMonth + 1);
            if (st.wMonth > 12) {
                st.wMonth = 1;
                st.wYear = static_cast<WORD>(st.wYear + 1);
            }
        }
    }
}

int weekday_of(const SYSTEMTIME& st)
{
    SYSTEMTIME utc = st;
    utc.wHour = 12;
    utc.wMinute = 0;
    utc.wSecond = 0;
    utc.wMilliseconds = 0;
    utc.wDayOfWeek = 0;
    FILETIME ft{};
    SYSTEMTIME out{};
    if (SystemTimeToFileTime(&utc, &ft) && FileTimeToSystemTime(&ft, &out))
        return out.wDayOfWeek;
    return 0;
}

bool time_is_future(const SYSTEMTIME& now, int hour, int minute)
{
    if (hour != static_cast<int>(now.wHour))
        return hour > static_cast<int>(now.wHour);
    return minute > static_cast<int>(now.wMinute);
}

// Builds the local "YYYY-MM-DDTHH:MM:00" start boundary for the profile.
std::wstring next_start_boundary(const ScheduleProfile& profile, int weekday_mask)
{
    SYSTEMTIME now{};
    GetLocalTime(&now);
    SYSTEMTIME target = now;
    target.wMilliseconds = 0;
    target.wSecond = 0;

    const int hour = std::clamp(profile.hour, 0, 23);
    const int minute = std::clamp(profile.minute, 0, 59);

    if (profile.frequency == 2) {
        // Weekly: find the next day (today included if still in the future) in the mask.
        const int mask = weekday_mask == 0 ? 0x7F : weekday_mask;
        const int today_dow = weekday_of(now); // 0 = Sunday
        int offset = 0;
        for (int d = 0; d <= 7; ++d) {
            int wd = (today_dow + d) % 7;
            if ((mask & (1 << wd)) == 0)
                continue;
            if (d == 0 && !time_is_future(now, hour, minute))
                continue;
            offset = d;
            break;
        }
        add_days(target, offset);
    } else if (profile.frequency == 1) {
        // Every N days: start today when still ahead, otherwise tomorrow.
        if (!time_is_future(now, hour, minute))
            add_days(target, 1);
    } else {
        // Daily: today when still ahead, otherwise tomorrow.
        if (!time_is_future(now, hour, minute))
            add_days(target, 1);
    }

    wchar_t buf[48] = {};
    swprintf(buf, 48, L"%04d-%02d-%02dT%02d:%02d:00", static_cast<int>(target.wYear),
             static_cast<int>(target.wMonth), static_cast<int>(target.wDay), hour, minute);
    return buf;
}

std::wstring now_boundary()
{
    SYSTEMTIME now{};
    GetLocalTime(&now);
    wchar_t buf[48] = {};
    swprintf(buf, 48, L"%04d-%02d-%02dT%02d:%02d:00", static_cast<int>(now.wYear),
             static_cast<int>(now.wMonth), static_cast<int>(now.wDay), static_cast<int>(now.wHour),
             static_cast<int>(now.wMinute));
    return buf;
}

std::wstring parent_directory(const std::wstring& path)
{
    const size_t pos = path.find_last_of(L"\\/");
    if (pos == std::wstring::npos)
        return std::wstring();
    if (pos == 2 && path.size() > 2 && path[1] == L':')
        return path.substr(0, 3);
    return path.substr(0, pos);
}

long long systemtime_to_unix_utc(const SYSTEMTIME& utc_st)
{
    FILETIME ft{};
    if (!SystemTimeToFileTime(&utc_st, &ft))
        return 0;
    ULARGE_INTEGER uli;
    uli.LowPart = ft.dwLowDateTime;
    uli.HighPart = ft.dwHighDateTime;
    const unsigned long long epoch = 116444736000000000ULL;
    if (uli.QuadPart < epoch)
        return 0;
    return static_cast<long long>((uli.QuadPart - epoch) / 10000000ULL);
}

long long date_to_unix(DATE date)
{
    if (date <= 0.0)
        return 0;
    SYSTEMTIME local_st{};
    if (!VariantTimeToSystemTime(date, &local_st))
        return 0;
    // Task Scheduler returns run times as local wall-clock SYSTEMTIME values.
    SYSTEMTIME utc_st{};
    if (TzSpecificLocalTimeToSystemTime(nullptr, &local_st, &utc_st))
        return systemtime_to_unix_utc(utc_st);
    return systemtime_to_unix_utc(local_st);
}

HRESULT build_triggers(ITaskDefinition* def, const ScheduleProfile& profile)
{
    ComPtr<ITriggerCollection> triggers;
    HRESULT hr = def->get_Triggers(&triggers.p);
    if (FAILED(hr))
        return hr;

    if (profile.frequency == 0 || profile.frequency == 1 || profile.frequency == 2) {
        const TASK_TRIGGER_TYPE2 type = profile.frequency == 2 ? TASK_TRIGGER_WEEKLY : TASK_TRIGGER_DAILY;
        ComPtr<ITrigger> trigger;
        hr = triggers->Create(type, &trigger.p);
        if (FAILED(hr))
            return hr;

        int weekday_mask = profile.weekday_mask & 0x7F;
        if (weekday_mask == 0)
            weekday_mask = 0x7F;
        Bstr boundary(next_start_boundary(profile, weekday_mask));
        if (!boundary.valid())
            return E_OUTOFMEMORY;
        hr = trigger->put_StartBoundary(boundary);
        if (FAILED(hr))
            return hr;

        if (type == TASK_TRIGGER_DAILY) {
            ComPtr<IDailyTrigger> daily;
            hr = trigger->QueryInterface(IID_IDailyTrigger, reinterpret_cast<void**>(&daily.p));
            if (FAILED(hr))
                return hr;
            const int interval = profile.frequency == 1 ? std::clamp(profile.every_days, 1, 365) : 1;
            hr = daily->put_DaysInterval(static_cast<short>(interval));
            if (FAILED(hr))
                return hr;
        } else {
            ComPtr<IWeeklyTrigger> weekly;
            hr = trigger->QueryInterface(IID_IWeeklyTrigger, reinterpret_cast<void**>(&weekly.p));
            if (FAILED(hr))
                return hr;
            hr = weekly->put_WeeksInterval(static_cast<short>(1));
            if (FAILED(hr))
                return hr;
            // TASK_SUNDAY = 0x01 ... TASK_SATURDAY = 0x40; same bit order as weekday_mask.
            static const short kDayBits[7] = {0x01, 0x02, 0x04, 0x08, 0x10, 0x20, 0x40};
            short days = 0;
            for (int i = 0; i < 7; ++i) {
                if ((weekday_mask & (1 << i)) != 0)
                    days = static_cast<short>(days | kDayBits[i]);
            }
            if (days == 0)
                days = 0x7F;
            hr = weekly->put_DaysOfWeek(days);
            if (FAILED(hr))
                return hr;
        }
        return S_OK;
    }

    if (profile.frequency == 3) {
        ComPtr<ITrigger> trigger;
        hr = triggers->Create(TASK_TRIGGER_LOGON, &trigger.p);
        if (FAILED(hr))
            return hr;
        Bstr boundary(now_boundary());
        if (boundary.valid()) {
            hr = trigger->put_StartBoundary(boundary);
            if (FAILED(hr))
                return hr;
        }
        ComPtr<ILogonTrigger> logon;
        hr = trigger->QueryInterface(IID_ILogonTrigger, reinterpret_cast<void**>(&logon.p));
        if (FAILED(hr))
            return hr;
        const int delay_min = std::max(0, profile.logon_delay_min);
        Bstr delay(L"PT" + std::to_wstring(delay_min) + L"M");
        if (!delay.valid())
            return E_OUTOFMEMORY;
        hr = logon->put_Delay(delay);
        if (FAILED(hr))
            return hr;
        // Scope the trigger to the current interactive user; "any user" logon
        // triggers are rejected with access denied for non-admin callers.
        wchar_t user_buf[256] = {};
        DWORD user_len = 256;
        if (GetUserNameW(user_buf, &user_len)) {
            Bstr user(user_buf);
            if (user.valid()) {
                hr = logon->put_UserId(user);
                if (FAILED(hr))
                    return hr;
            }
        }
        return S_OK;
    }

    // frequency 4: idle trigger (idle duration is applied in IdleSettings).
    ComPtr<ITrigger> trigger;
    hr = triggers->Create(TASK_TRIGGER_IDLE, &trigger.p);
    if (FAILED(hr))
        return hr;
    Bstr boundary(now_boundary());
    if (boundary.valid()) {
        hr = trigger->put_StartBoundary(boundary);
        if (FAILED(hr))
            return hr;
    }
    return S_OK;
}

HRESULT build_definition(ITaskDefinition* def, const ScheduleProfile& profile, const std::wstring& exe_path)
{
    HRESULT hr = S_OK;

    ComPtr<IRegistrationInfo> info;
    hr = def->get_RegistrationInfo(&info.p);
    if (FAILED(hr))
        return hr;
    Bstr author(L"LightCleaner");
    if (!author.valid())
        return E_OUTOFMEMORY;
    hr = info->put_Author(author);
    if (FAILED(hr))
        return hr;
    Bstr description(L"LightCleaner scheduled clean: " + profile.name);
    if (!description.valid())
        return E_OUTOFMEMORY;
    hr = info->put_Description(description);
    if (FAILED(hr))
        return hr;

    ComPtr<IPrincipal> principal;
    hr = def->get_Principal(&principal.p);
    if (FAILED(hr))
        return hr;
    hr = principal->put_LogonType(TASK_LOGON_INTERACTIVE_TOKEN);
    if (FAILED(hr))
        return hr;
    // Highest only when allowed to register it; non-elevated callers keep LUA.
    hr = principal->put_RunLevel(is_user_elevated() ? TASK_RUNLEVEL_HIGHEST : TASK_RUNLEVEL_LUA);
    if (FAILED(hr))
        return hr;

    ComPtr<ITaskSettings> settings;
    hr = def->get_Settings(&settings.p);
    if (FAILED(hr))
        return hr;
    const VARIANT_BOOL skip_battery = profile.skip_on_battery ? VARIANT_TRUE : VARIANT_FALSE;
    settings->put_Enabled(profile.enabled ? VARIANT_TRUE : VARIANT_FALSE);
    settings->put_DisallowStartIfOnBatteries(skip_battery);
    settings->put_StopIfGoingOnBatteries(skip_battery);
    settings->put_StartWhenAvailable(VARIANT_TRUE);
    settings->put_MultipleInstances(TASK_INSTANCES_IGNORE_NEW);
    Bstr time_limit(L"PT30M");
    if (!time_limit.valid())
        return E_OUTOFMEMORY;
    hr = settings->put_ExecutionTimeLimit(time_limit);
    if (FAILED(hr))
        return hr;
    settings->put_AllowHardTerminate(VARIANT_TRUE);
    settings->put_RunOnlyIfIdle(profile.frequency == 4 ? VARIANT_TRUE : VARIANT_FALSE);

    ComPtr<IIdleSettings> idle;
    hr = settings->get_IdleSettings(&idle.p);
    if (FAILED(hr))
        return hr;
    const int idle_minutes = std::max(1, profile.idle_min);
    Bstr idle_duration(L"PT" + std::to_wstring(idle_minutes) + L"M");
    Bstr idle_wait(L"PT1H");
    if (!idle_duration.valid() || !idle_wait.valid())
        return E_OUTOFMEMORY;
    hr = idle->put_IdleDuration(idle_duration);
    if (FAILED(hr))
        return hr;
    hr = idle->put_WaitTimeout(idle_wait);
    if (FAILED(hr))
        return hr;
    idle->put_StopOnIdleEnd(VARIANT_FALSE);
    idle->put_RestartOnIdle(VARIANT_FALSE);

    hr = build_triggers(def, profile);
    if (FAILED(hr))
        return hr;

    ComPtr<IActionCollection> actions;
    hr = def->get_Actions(&actions.p);
    if (FAILED(hr))
        return hr;
    ComPtr<IAction> action;
    hr = actions->Create(TASK_ACTION_EXEC, &action.p);
    if (FAILED(hr))
        return hr;
    ComPtr<IExecAction> exec;
    hr = action->QueryInterface(IID_IExecAction, reinterpret_cast<void**>(&exec.p));
    if (FAILED(hr))
        return hr;

    Bstr path(exe_path);
    if (!path.valid())
        return E_OUTOFMEMORY;
    hr = exec->put_Path(path);
    if (FAILED(hr))
        return hr;
    Bstr arguments(L"--auto-clean --profile \"" + profile.name + L"\" --quiet");
    if (!arguments.valid())
        return E_OUTOFMEMORY;
    hr = exec->put_Arguments(arguments);
    if (FAILED(hr))
        return hr;
    const std::wstring work_dir = parent_directory(exe_path);
    if (!work_dir.empty()) {
        Bstr working(work_dir);
        if (!working.valid())
            return E_OUTOFMEMORY;
        hr = exec->put_WorkingDirectory(working);
        if (FAILED(hr))
            return hr;
    }
    return S_OK;
}

} // namespace

bool task_upsert(const ScheduleProfile& profile, const std::wstring& exe_path, std::wstring& error)
{
    error.clear();
    if (lc_dev_mode()) {
        error = L"Disabled in DEV mode.";
        return false;
    }
    if (profile.name.empty()) {
        error = L"Profile name is empty.";
        return false;
    }
    if (exe_path.empty()) {
        error = L"Executable path is empty.";
        return false;
    }

    ScheduleProfile p = profile;
    schedule_profile_clamp(p);

    ComPtr<ITaskService> service;
    ComPtr<ITaskFolder> folder;
    if (!get_root_folder(service, folder, error))
        return false;

    const std::wstring name = task_name_for_profile(p);
    Bstr task_name(name);
    if (!task_name.valid()) {
        error = L"Out of memory.";
        return false;
    }

    // Replace any existing task with the same name.
    HRESULT hr = folder->DeleteTask(task_name, 0);
    (void)hr;

    ComPtr<ITaskDefinition> def;
    hr = service.p->NewTask(0, &def.p);
    if (FAILED(hr) || !def.p) {
        error = L"Could not create the task definition: " + hresult_text(FAILED(hr) ? hr : E_FAIL);
        return false;
    }
    hr = build_definition(def.get(), p, exe_path);
    if (FAILED(hr)) {
        error = L"Could not build the task definition: " + hresult_text(hr);
        folder->DeleteTask(task_name, 0);
        return false;
    }

    hr = register_task_for_current_user(folder.get(), name, def.get());
    if (FAILED(hr)) {
        error = L"Could not register the task: " + hresult_text(hr);
        folder->DeleteTask(task_name, 0);
        return false;
    }
    return true;
}

bool task_autostart_set_enabled(bool enable, const std::wstring& exe_path, std::wstring& error)
{
    error.clear();
    if (lc_dev_mode()) {
        error = L"Disabled in DEV mode.";
        return false;
    }
    if (enable && exe_path.empty()) {
        error = L"Executable path is empty.";
        return false;
    }
    ComPtr<ITaskService> service;
    ComPtr<ITaskFolder> folder;
    if (!get_root_folder(service, folder, error))
        return false;
    const std::wstring name = L"LightCleaner Autostart";
    Bstr task_name(name);
    if (!task_name.valid()) {
        error = L"Out of memory.";
        return false;
    }
    if (!enable) {
        HRESULT hr = folder->DeleteTask(task_name, 0);
        if (FAILED(hr) && !is_not_found(hr)) {
            error = L"Could not delete the startup task: " + hresult_text(hr);
            return false;
        }
        return true;
    }
    if (!is_user_elevated()) {
        error = L"Run LightCleaner as administrator to update autostart.";
        return false;
    }

    ComPtr<ITaskDefinition> def;
    HRESULT hr = service.p->NewTask(0, &def.p);
    if (FAILED(hr) || !def.p) {
        error = L"Could not create the startup task definition: " +
                hresult_text(FAILED(hr) ? hr : E_FAIL);
        return false;
    }
    ComPtr<IRegistrationInfo> info;
    if (SUCCEEDED(def.p->get_RegistrationInfo(&info.p)) && info.p) {
        Bstr author(L"LightCleaner");
        if (author.valid())
            info.p->put_Author(author);
        Bstr desc(L"Start LightCleaner minimized in the tray at sign-in.");
        if (desc.valid())
            info.p->put_Description(desc);
    }
    ComPtr<IPrincipal> principal;
    hr = def.p->get_Principal(&principal.p);
    if (FAILED(hr) || !principal.p) {
        error = L"Could not build the startup task principal: " +
                hresult_text(FAILED(hr) ? hr : E_FAIL);
        return false;
    }
    hr = principal.p->put_LogonType(TASK_LOGON_INTERACTIVE_TOKEN);
    if (FAILED(hr))
        goto build_failed;
    hr = principal.p->put_RunLevel(TASK_RUNLEVEL_HIGHEST);
    if (FAILED(hr))
        goto build_failed;

    {
        ComPtr<ITaskSettings> settings;
        hr = def.p->get_Settings(&settings.p);
        if (FAILED(hr) || !settings.p)
            goto build_failed;
        settings.p->put_Enabled(VARIANT_TRUE);
        settings.p->put_DisallowStartIfOnBatteries(VARIANT_FALSE);
        settings.p->put_StopIfGoingOnBatteries(VARIANT_FALSE);
        settings.p->put_StartWhenAvailable(VARIANT_TRUE);
        settings.p->put_MultipleInstances(TASK_INSTANCES_IGNORE_NEW);
        Bstr no_limit(L"PT0S");
        if (no_limit.valid())
            settings.p->put_ExecutionTimeLimit(no_limit);
    }
    {
        ComPtr<ITriggerCollection> triggers;
        hr = def.p->get_Triggers(&triggers.p);
        if (FAILED(hr) || !triggers.p)
            goto build_failed;
        ComPtr<ITrigger> trigger;
        hr = triggers.p->Create(TASK_TRIGGER_LOGON, &trigger.p);
        if (FAILED(hr) || !trigger.p)
            goto build_failed;
        ComPtr<ILogonTrigger> logon;
        hr = trigger.p->QueryInterface(IID_ILogonTrigger, reinterpret_cast<void**>(&logon.p));
        if (FAILED(hr) || !logon.p)
            goto build_failed;
        wchar_t user_buf[256] = {};
        DWORD user_len = 256;
        if (GetUserNameW(user_buf, &user_len)) {
            Bstr user(user_buf);
            if (user.valid()) {
                hr = logon.p->put_UserId(user);
                if (FAILED(hr))
                    goto build_failed;
            }
        }
        Bstr delay(L"PT5S");
        if (delay.valid()) {
            hr = logon.p->put_Delay(delay);
            if (FAILED(hr))
                goto build_failed;
        }
    }
    {
        ComPtr<IActionCollection> actions;
        hr = def.p->get_Actions(&actions.p);
        if (FAILED(hr) || !actions.p)
            goto build_failed;
        ComPtr<IAction> action;
        hr = actions.p->Create(TASK_ACTION_EXEC, &action.p);
        if (FAILED(hr) || !action.p)
            goto build_failed;
        ComPtr<IExecAction> exec;
        hr = action.p->QueryInterface(IID_IExecAction, reinterpret_cast<void**>(&exec.p));
        if (FAILED(hr) || !exec.p)
            goto build_failed;
        Bstr path(exe_path);
        if (!path.valid())
            goto build_failed;
        hr = exec.p->put_Path(path);
        if (FAILED(hr))
            goto build_failed;
        Bstr arguments(L"--minimized");
        if (!arguments.valid())
            goto build_failed;
        hr = exec.p->put_Arguments(arguments);
        if (FAILED(hr))
            goto build_failed;
        const std::wstring work_dir = parent_directory(exe_path);
        if (!work_dir.empty()) {
            Bstr working(work_dir);
            if (!working.valid())
                goto build_failed;
            hr = exec.p->put_WorkingDirectory(working);
            if (FAILED(hr))
                goto build_failed;
        }
    }
    hr = register_task_for_current_user(folder.get(), name, def.get());
    if (FAILED(hr)) {
        error = L"Could not register the startup task: " + hresult_text(hr);
        folder->DeleteTask(task_name, 0);
        return false;
    }
    return true;

build_failed:
    error = L"Could not build the startup task definition: " + hresult_text(FAILED(hr) ? hr : E_FAIL);
    return false;
}

bool task_autostart_is_enabled()
{
    if (lc_dev_mode())
        return false;
    ComPtr<ITaskService> service;
    ComPtr<ITaskFolder> folder;
    std::wstring error;
    if (!get_root_folder(service, folder, error))
        return false;
    Bstr task_name(L"LightCleaner Autostart");
    if (!task_name.valid())
        return false;
    ComPtr<IRegisteredTask> task;
    HRESULT hr = folder->GetTask(task_name, &task.p);
    if (FAILED(hr) || !task.p)
        return false;
    VARIANT_BOOL enabled = VARIANT_TRUE;
    if (SUCCEEDED(task->get_Enabled(&enabled)))
        return enabled != VARIANT_FALSE;
    return true;
}

bool task_delete(const std::wstring& profile_name, std::wstring& error)
{
    error.clear();
    if (lc_dev_mode()) {
        error = L"Disabled in DEV mode.";
        return false;
    }
    ComPtr<ITaskService> service;
    ComPtr<ITaskFolder> folder;
    if (!get_root_folder(service, folder, error))
        return false;

    Bstr task_name(task_name_for(profile_name));
    if (!task_name.valid()) {
        error = L"Out of memory.";
        return false;
    }
    HRESULT hr = folder->DeleteTask(task_name, 0);
    if (FAILED(hr) && !is_not_found(hr)) {
        error = L"Could not delete the task: " + hresult_text(hr);
        return false;
    }
    return true;
}

bool task_run_now(const std::wstring& profile_name, std::wstring& error)
{
    error.clear();
    if (lc_dev_mode()) {
        error = L"Disabled in DEV mode.";
        return false;
    }
    ComPtr<ITaskService> service;
    ComPtr<ITaskFolder> folder;
    if (!get_root_folder(service, folder, error))
        return false;

    Bstr task_name(task_name_for(profile_name));
    if (!task_name.valid()) {
        error = L"Out of memory.";
        return false;
    }
    ComPtr<IRegisteredTask> task;
    HRESULT hr = folder->GetTask(task_name, &task.p);
    if (FAILED(hr) || !task.p) {
        error = is_not_found(hr) ? L"The scheduled task does not exist."
                                 : L"Could not open the scheduled task: " +
                                       hresult_text(FAILED(hr) ? hr : E_FAIL);
        return false;
    }
    VARIANT params;
    VariantInit(&params);
    ComPtr<IRunningTask> running;
    hr = task->Run(params, &running.p);
    if (FAILED(hr)) {
        error = L"Could not run the task: " + hresult_text(hr);
        return false;
    }
    return true;
}

bool task_query(const std::wstring& profile_name, TaskInfo& info)
{
    info = TaskInfo{};
    ComPtr<ITaskService> service;
    ComPtr<ITaskFolder> folder;
    if (!get_root_folder(service, folder, info.error))
        return false;

    Bstr task_name(task_name_for(profile_name));
    if (!task_name.valid()) {
        info.error = L"Out of memory.";
        return false;
    }
    ComPtr<IRegisteredTask> task;
    HRESULT hr = folder->GetTask(task_name, &task.p);
    if (FAILED(hr) || !task.p) {
        if (is_not_found(hr) || FAILED(hr)) {
            // A missing task is not an error; distinguish only clearly missing tasks.
            if (is_not_found(hr)) {
                info.exists = false;
                info.error.clear();
                return true;
            }
        }
        info.error = L"Could not open the scheduled task: " + hresult_text(FAILED(hr) ? hr : E_FAIL);
        return false;
    }

    info.exists = true;
    VARIANT_BOOL enabled = VARIANT_FALSE;
    if (SUCCEEDED(task->get_Enabled(&enabled)))
        info.enabled = enabled != VARIANT_FALSE;

    DATE next_date = 0;
    if (SUCCEEDED(task->get_NextRunTime(&next_date)))
        info.next_run_unix = date_to_unix(next_date);
    DATE last_date = 0;
    if (SUCCEEDED(task->get_LastRunTime(&last_date)))
        info.last_run_unix = date_to_unix(last_date);
    LONG result = 0;
    if (SUCCEEDED(task->get_LastTaskResult(&result)))
        info.last_result = result;
    return true;
}

bool task_open_in_windows(const std::wstring& profile_name)
{
    (void)profile_name;
    HINSTANCE inst = ShellExecuteW(nullptr, L"open", L"taskschd.msc", nullptr, nullptr, SW_SHOWNORMAL);
    return reinterpret_cast<INT_PTR>(inst) > 32;
}

bool task_launch_run(const std::wstring& exe_path, std::wstring& error)
{
    error.clear();
    if (lc_dev_mode()) {
        error = L"Disabled in DEV mode.";
        return false;
    }
    if (exe_path.empty()) {
        error = L"Executable path is empty.";
        return false;
    }
    ComPtr<ITaskService> service;
    ComPtr<ITaskFolder> folder;
    if (!get_root_folder(service, folder, error))
        return false;
    Bstr task_name(L"LightCleaner Launch");
    if (!task_name.valid()) {
        error = L"Out of memory.";
        return false;
    }
    ComPtr<IRegisteredTask> task;
    HRESULT hr = folder->GetTask(task_name, &task.p);
    if (FAILED(hr) || !task.p) {
        error = is_not_found(hr) ? L"The elevated launch task is not installed."
                                  : L"Could not open the elevated launch task: " +
                                        hresult_text(FAILED(hr) ? hr : E_FAIL);
        return false;
    }

    ComPtr<ITaskDefinition> def;
    hr = task.p->get_Definition(&def.p);
    if (FAILED(hr) || !def.p) {
        error = L"Could not read the elevated launch task: " + hresult_text(FAILED(hr) ? hr : E_FAIL);
        return false;
    }
    ComPtr<IPrincipal> principal;
    if (FAILED(def.p->get_Principal(&principal.p)) || !principal.p) {
        error = L"Could not validate the elevated launch task principal.";
        return false;
    }
    TASK_RUNLEVEL_TYPE level = TASK_RUNLEVEL_LUA;
    if (FAILED(principal.p->get_RunLevel(&level)) || level != TASK_RUNLEVEL_HIGHEST) {
        error = L"The elevated launch task is not set to highest privileges.";
        return false;
    }
    ComPtr<IActionCollection> actions;
    if (FAILED(def.p->get_Actions(&actions.p)) || !actions.p) {
        error = L"Could not validate the elevated launch task action.";
        return false;
    }
    LONG count = 0;
    actions.p->get_Count(&count);
    bool matched = false;
    for (LONG i = 1; i <= count && !matched; ++i) {
        ComPtr<IAction> action;
        if (FAILED(actions.p->get_Item(i, &action.p)) || !action.p)
            continue;
        ComPtr<IExecAction> exec;
        if (FAILED(action.p->QueryInterface(IID_IExecAction, reinterpret_cast<void**>(&exec.p))) || !exec.p)
            continue;
        BSTR path = nullptr;
        BSTR args = nullptr;
        if (SUCCEEDED(exec.p->get_Path(&path)) && path && SUCCEEDED(exec.p->get_Arguments(&args))) {
            const std::wstring task_path = path;
            const std::wstring task_args = args ? args : L"";
            if (task_args.find(L"--elevated-launch") != std::wstring::npos &&
                _wcsicmp(task_path.c_str(), exe_path.c_str()) == 0)
                matched = true;
        }
        if (path)
            SysFreeString(path);
        if (args)
            SysFreeString(args);
    }
    if (!matched) {
        error = L"The elevated launch task points at a different executable.";
        return false;
    }

    VARIANT params;
    VariantInit(&params);
    ComPtr<IRunningTask> running;
    hr = task.p->Run(params, &running.p);
    if (FAILED(hr)) {
        error = L"Could not start the elevated launch task: " + hresult_text(hr);
        return false;
    }
    return true;
}
