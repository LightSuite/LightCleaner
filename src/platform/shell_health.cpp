#include "shell_health.h"

#include "../core/explorer_restart.h"
#include "util.h"

#include <tlhelp32.h>
#include <vector>

namespace {

DWORD current_session_id()
{
    DWORD session = 0;
    ProcessIdToSessionId(GetCurrentProcessId(), &session);
    return session;
}

// Collects explorer.exe PIDs in the current session only. Returns false when
// the process snapshot could not be created.
bool enumerate_explorer_pids(std::vector<DWORD>& pids)
{
    pids.clear();
    const DWORD session = current_session_id();
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE)
        return false;
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    if (Process32FirstW(snap, &pe)) {
        do {
            if (_wcsicmp(pe.szExeFile, L"explorer.exe") != 0)
                continue;
            DWORD sid = 0;
            if (ProcessIdToSessionId(pe.th32ProcessID, &sid) && sid != session)
                continue;
            pids.push_back(pe.th32ProcessID);
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
    return true;
}

// Graceful first attempt: ask the shell tray window to close (Explorer exits
// and the shell normally restarts it automatically).
bool request_graceful_explorer_close()
{
    HWND tray = FindWindowW(L"Shell_TrayWnd", nullptr);
    if (!tray)
        return false;
    return PostMessageW(tray, WM_CLOSE, 0, 0) != FALSE;
}

void terminate_explorer_pids(const std::vector<DWORD>& pids, int wait_ms)
{
    for (DWORD pid : pids) {
        HANDLE h = OpenProcess(PROCESS_TERMINATE | SYNCHRONIZE, FALSE, pid);
        if (!h)
            continue;
        if (TerminateProcess(h, 0))
            WaitForSingleObject(h, static_cast<DWORD>(wait_ms > 0 ? wait_ms : 0));
        CloseHandle(h);
    }
}

// Returns the number of explorer.exe processes stopped, or -1 when the
// process snapshot could not be created. Graceful WM_CLOSE is tried first;
// TerminateProcess is only a fallback after the graceful wait (and only when
// the plan allows it -- never in DEV).
int stop_explorer(const ExplorerRestartPlan& plan, std::wstring& error)
{
    error.clear();
    std::vector<DWORD> initial;
    if (!enumerate_explorer_pids(initial)) {
        error = L"Could not enumerate running processes.";
        return -1;
    }
    if (initial.empty())
        return 0;
    const bool graceful_sent = request_graceful_explorer_close();
    const ULONGLONG start = GetTickCount64();
    std::vector<DWORD> remaining = initial;
    bool forced = false;
    for (;;) {
        std::vector<DWORD> now;
        if (enumerate_explorer_pids(now))
            remaining = std::move(now);
        const bool elapsed =
            !graceful_sent ||
            (GetTickCount64() - start) >= static_cast<ULONGLONG>(plan.graceful_wait_ms);
        const ExplorerCloseAction action =
            decide_explorer_close_action(!remaining.empty(), elapsed, plan.fallback_to_terminate);
        if (action == ExplorerCloseAction::Wait) {
            Sleep(50);
            continue;
        }
        if (action == ExplorerCloseAction::ForceTerminate) {
            terminate_explorer_pids(remaining, plan.force_wait_ms);
            forced = true;
        }
        break;
    }
    if (forced || remaining.empty())
        return static_cast<int>(initial.size());
    return 0;
}

bool start_explorer(std::wstring& error)
{
    const std::wstring exe = windows_dir() + L"\\explorer.exe";
    if (!file_or_dir_exists(exe)) {
        error = L"explorer.exe was not found.";
        return false;
    }
    std::wstring cmd = L"\"" + exe + L"\"";
    std::vector<wchar_t> cmdline(cmd.begin(), cmd.end());
    cmdline.push_back(L'\0');
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(exe.c_str(), cmdline.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si,
                        &pi)) {
        error = L"Could not start Explorer: " + format_win_error(GetLastError());
        return false;
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return true;
}

bool delete_cache_files(const std::wstring& dir, std::wstring& error)
{
    const wchar_t* patterns[] = { L"iconcache_*.db", L"thumbcache_*.db" };
    bool any_failed = false;
    if (dir_exists(dir)) {
        for (const wchar_t* pattern : patterns) {
            const std::wstring spec = dir + L"\\" + pattern;
            WIN32_FIND_DATAW fd{};
            HANDLE h = FindFirstFileW(spec.c_str(), &fd);
            if (h == INVALID_HANDLE_VALUE)
                continue;
            do {
                if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
                    continue;
                const std::wstring file = dir + L"\\" + fd.cFileName;
                if (is_reparse_point(file))
                    continue;
                if (!DeleteFileW(file.c_str()) && GetLastError() != ERROR_FILE_NOT_FOUND)
                    any_failed = true;
            } while (FindNextFileW(h, &fd));
            FindClose(h);
        }
    }
    const std::wstring legacy = local_appdata_dir() + L"\\IconCache.db";
    if (file_exists(legacy) && !is_reparse_point(legacy))
        DeleteFileW(legacy.c_str());
    if (any_failed) {
        error = L"Some cache files are locked. Close File Explorer windows using them and retry.";
        return false;
    }
    return true;
}

} // namespace

bool shell_restart_explorer(std::wstring& error)
{
    error.clear();
    const ExplorerRestartPlan plan = explorer_restart_plan(lc_dev_mode());
    if (!plan.allow_restart) {
        error = L"Disabled in DEV mode.";
        return false;
    }
    std::wstring stop_error;
    const int stopped = stop_explorer(plan, stop_error);
    // Always attempt relaunch, even when stopping reported a problem.
    std::wstring start_error;
    if (!start_explorer(start_error)) {
        error = start_error;
        return false;
    }
    if (stopped < 0) {
        error = stop_error.empty() ? L"Could not enumerate running processes." : stop_error;
        return false;
    }
    return true;
}

bool shell_rebuild_caches(std::wstring& error)
{
    error.clear();
    const ExplorerRestartPlan plan = explorer_restart_plan(lc_dev_mode());
    if (!plan.allow_restart) {
        error = L"Disabled in DEV mode.";
        return false;
    }
    const std::wstring dir = local_appdata_dir() + L"\\Microsoft\\Windows\\Explorer";
    if (dir_exists(dir) && is_reparse_point(dir)) {
        error = L"Refusing to touch a reparse-point cache folder.";
        return false;
    }
    std::wstring stop_error;
    const int stopped = stop_explorer(plan, stop_error);
    std::wstring delete_error;
    const bool deleted = delete_cache_files(dir, delete_error);
    std::wstring start_error;
    const bool started = start_explorer(start_error);
    if (!started) {
        error = start_error;
        return false;
    }
    if (!deleted) {
        error = delete_error;
        return false;
    }
    if (stopped < 0) {
        error = stop_error.empty() ? L"Could not enumerate running processes." : stop_error;
        return false;
    }
    return true;
}
