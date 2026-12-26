#include "process_state.h"
#include "util.h"

#include <cwchar>
#include <tlhelp32.h>

namespace {

bool iequals(const wchar_t* a, const wchar_t* b)
{
    return _wcsicmp(a, b) == 0;
}

} // namespace

bool foreground_is_fullscreen()
{
    HWND fg = GetForegroundWindow();
    if (!fg) return false;
    if (fg == GetDesktopWindow() || fg == GetShellWindow()) return false;
    if (!IsWindowVisible(fg)) return false;
    if (IsIconic(fg)) return false;

    wchar_t cls[128] = {};
    if (GetClassNameW(fg, cls, 128) > 0) {
        if (iequals(cls, L"Progman") || iequals(cls, L"WorkerW") ||
            iequals(cls, L"Shell_TrayWnd") || iequals(cls, L"Shell_SecondaryTrayWnd")) {
            return false;
        }
    }

    RECT wr{};
    if (!GetWindowRect(fg, &wr)) return false;
    HMONITOR mon = MonitorFromWindow(fg, MONITOR_DEFAULTTONEAREST);
    if (!mon) return false;
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    if (!GetMonitorInfoW(mon, &mi)) return false;

    const RECT& mr = mi.rcMonitor;
    const LONG tolerance = 1;
    if (wr.left > mr.left + tolerance) return false;
    if (wr.top > mr.top + tolerance) return false;
    if (wr.right < mr.right - tolerance) return false;
    if (wr.bottom < mr.bottom - tolerance) return false;
    return true;
}

bool user_is_idle_for(int idle_seconds)
{
    if (idle_seconds <= 0) return true;
    LASTINPUTINFO lii{};
    lii.cbSize = sizeof(lii);
    if (!GetLastInputInfo(&lii)) return false;
    DWORD now = static_cast<DWORD>(GetTickCount64());
    DWORD idle_ms = now - lii.dwTime; // unsigned wrap handles 32-bit tick rollover
    return static_cast<unsigned long long>(idle_ms) >=
           static_cast<unsigned long long>(idle_seconds) * 1000ULL;
}

bool system_on_battery()
{
    SYSTEM_POWER_STATUS sps{};
    if (!GetSystemPowerStatus(&sps)) return false;
    const BYTE no_system_battery = 128;
    if ((sps.BatteryFlag & no_system_battery) != 0) return false;
    if (sps.ACLineStatus == 0) return true;
    if (sps.ACLineStatus == 1) return false;
    return false; // 255 = unknown
}

bool any_process_running(const std::wstring& exe_name)
{
    return is_process_running(exe_name);
}

std::unordered_set<std::wstring> running_process_exe_names()
{
    std::unordered_set<std::wstring> names;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE)
        return names;
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    if (Process32FirstW(snap, &pe)) {
        do {
            std::wstring name = pe.szExeFile;
            for (wchar_t& ch : name) {
                if (ch >= L'A' && ch <= L'Z')
                    ch = static_cast<wchar_t>(ch - L'A' + L'a');
            }
            if (!name.empty())
                names.insert(std::move(name));
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
    return names;
}

namespace {

std::vector<DWORD> process_ids_for(const std::vector<std::wstring>& exe_names)
{
    std::vector<DWORD> pids;
    if (exe_names.empty())
        return pids;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE)
        return pids;
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    if (Process32FirstW(snap, &pe)) {
        do {
            if (pe.th32ProcessID == GetCurrentProcessId())
                continue;
            for (const std::wstring& name : exe_names) {
                if (_wcsicmp(pe.szExeFile, name.c_str()) == 0) {
                    pids.push_back(pe.th32ProcessID);
                    break;
                }
            }
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
    return pids;
}

struct CloseEnumCtx {
    DWORD pid = 0;
    int posted = 0;
};

BOOL CALLBACK close_enum_proc(HWND hwnd, LPARAM lparam)
{
    auto* ctx = reinterpret_cast<CloseEnumCtx*>(lparam);
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (pid == ctx->pid && IsWindowVisible(hwnd)) {
        if (PostMessageW(hwnd, WM_CLOSE, 0, 0))
            ++ctx->posted;
    }
    return TRUE;
}

} // namespace

int memory_usage_percent()
{
    MEMORYSTATUSEX ms{};
    ms.dwLength = sizeof(ms);
    if (!GlobalMemoryStatusEx(&ms))
        return 0;
    return static_cast<int>(ms.dwMemoryLoad);
}

int release_working_sets()
{
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE)
        return 0;
    int trimmed = 0;
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    const DWORD self = GetCurrentProcessId();
    if (Process32FirstW(snap, &pe)) {
        do {
            if (pe.th32ProcessID == 0 || pe.th32ProcessID == 4 || pe.th32ProcessID == self)
                continue;
            HANDLE proc = OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_SET_QUOTA, FALSE,
                                      pe.th32ProcessID);
            if (!proc)
                continue;
            if (SetProcessWorkingSetSize(proc, static_cast<SIZE_T>(-1), static_cast<SIZE_T>(-1)))
                ++trimmed;
            CloseHandle(proc);
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
    return trimmed;
}

void close_running_processes(const std::vector<std::wstring>& exe_names, int wait_ms)
{
    std::vector<DWORD> pids = process_ids_for(exe_names);
    if (pids.empty())
        return;
    for (DWORD pid : pids) {
        CloseEnumCtx ctx{ pid, 0 };
        EnumWindows(close_enum_proc, reinterpret_cast<LPARAM>(&ctx));
    }
    const int step = 100;
    for (int waited = 0; waited < wait_ms && !pids.empty(); waited += step) {
        Sleep(static_cast<DWORD>(step));
        pids = process_ids_for(exe_names);
    }
    for (DWORD pid : pids) {
        HANDLE proc = OpenProcess(PROCESS_TERMINATE | SYNCHRONIZE, FALSE, pid);
        if (!proc)
            continue;
        TerminateProcess(proc, 1);
        WaitForSingleObject(proc, 1000);
        CloseHandle(proc);
    }
}
