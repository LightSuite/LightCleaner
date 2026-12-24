#include "process_state.h"
#include "util.h"

#include <cwchar>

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
