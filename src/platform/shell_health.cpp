#include "shell_health.h"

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

// Terminates explorer.exe processes in the current session only. Returns the
// number stopped, or -1 when the process snapshot could not be created.
int stop_explorer()
{
    const DWORD session = current_session_id();
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE)
        return -1;
    int stopped = 0;
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    if (Process32FirstW(snap, &pe)) {
        do {
            if (_wcsicmp(pe.szExeFile, L"explorer.exe") != 0)
                continue;
            DWORD sid = 0;
            if (ProcessIdToSessionId(pe.th32ProcessID, &sid) && sid != session)
                continue;
            HANDLE h = OpenProcess(PROCESS_TERMINATE | SYNCHRONIZE, FALSE, pe.th32ProcessID);
            if (!h)
                continue;
            if (TerminateProcess(h, 0)) {
                WaitForSingleObject(h, 5000);
                ++stopped;
            }
            CloseHandle(h);
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
    return stopped;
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
    if (lc_dev_mode()) {
        error = L"Disabled in DEV mode.";
        return false;
    }
    if (stop_explorer() < 0) {
        error = L"Could not enumerate running processes.";
        return false;
    }
    return start_explorer(error);
}

bool shell_rebuild_caches(std::wstring& error)
{
    error.clear();
    if (lc_dev_mode()) {
        error = L"Disabled in DEV mode.";
        return false;
    }
    const std::wstring dir = local_appdata_dir() + L"\\Microsoft\\Windows\\Explorer";
    if (dir_exists(dir) && is_reparse_point(dir)) {
        error = L"Refusing to touch a reparse-point cache folder.";
        return false;
    }
    if (stop_explorer() < 0) {
        error = L"Could not enumerate running processes.";
        return false;
    }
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
    return true;
}
