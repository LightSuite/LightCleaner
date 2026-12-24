#include "util.h"

#include <cstdio>
#include <cwchar>
#include <tlhelp32.h>
#include <vector>

namespace {

std::wstring add_long_prefix(const std::wstring& path)
{
    if (path.size() < 240) return path;
    if (path.rfind(L"\\\\?\\", 0) == 0) return path;
    if (path.rfind(L"\\\\", 0) == 0) return L"\\\\?\\UNC\\" + path.substr(2);
    return L"\\\\?\\" + path;
}

std::wstring strip_long_prefix(const std::wstring& path)
{
    if (path.rfind(L"\\\\?\\UNC\\", 0) == 0) return L"\\\\" + path.substr(8);
    if (path.rfind(L"\\\\?\\", 0) == 0) return path.substr(4);
    return path;
}

std::wstring join_tail(const std::wstring& base, const wchar_t* tail)
{
    if (base.empty()) return tail;
    if (base.back() == L'\\' || base.back() == L'/') return base + tail;
    return base + L"\\" + tail;
}

bool create_dir_raw(const std::wstring& path)
{
    std::wstring lp = add_long_prefix(path);
    if (CreateDirectoryW(lp.c_str(), nullptr)) return true;
    if (GetLastError() == ERROR_ALREADY_EXISTS) return dir_exists(path);
    return false;
}

std::wstring windows_dir_from_api()
{
    wchar_t buf[MAX_PATH + 1] = {};
    UINT n = GetWindowsDirectoryW(buf, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) return L"";
    return std::wstring(buf, n);
}

} // namespace

long long now_unix_seconds()
{
    FILETIME ft{};
    GetSystemTimeAsFileTime(&ft);
    ULARGE_INTEGER uli{};
    uli.LowPart = ft.dwLowDateTime;
    uli.HighPart = ft.dwHighDateTime;
    const unsigned long long epoch = 116444736000000000ULL; // 1970-01-01 in FILETIME ticks
    if (uli.QuadPart < epoch) return 0;
    return static_cast<long long>((uli.QuadPart - epoch) / 10000000ULL);
}

long long now_monotonic_ms()
{
    return static_cast<long long>(GetTickCount64());
}

std::wstring exe_path()
{
    std::vector<wchar_t> buf(512);
    for (;;) {
        SetLastError(0);
        DWORD n = GetModuleFileNameW(nullptr, buf.data(), static_cast<DWORD>(buf.size()));
        if (n == 0) return L"";
        if (n < buf.size() - 1 || buf.size() >= 32768) return std::wstring(buf.data(), n);
        buf.resize(buf.size() * 2);
    }
}

std::wstring exe_dir()
{
    std::wstring path = exe_path();
    size_t pos = path.find_last_of(L"\\/");
    if (pos == std::wstring::npos) return L"";
    if (pos == 2 && path[1] == L':') return path.substr(0, 3);
    return path.substr(0, pos);
}

std::wstring format_win_error(DWORD error)
{
    if (error == 0) return L"";
    LPWSTR buf = nullptr;
    DWORD n = FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM |
                                 FORMAT_MESSAGE_IGNORE_INSERTS,
                             nullptr, error, MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT),
                             reinterpret_cast<LPWSTR>(&buf), 0, nullptr);
    std::wstring text;
    if (n > 0 && buf) text.assign(buf, n);
    if (buf) LocalFree(buf);
    while (!text.empty()) {
        wchar_t ch = text.back();
        if (ch == L'\r' || ch == L'\n' || ch == L' ' || ch == L'\t' || ch == L'.') {
            text.pop_back();
            continue;
        }
        break;
    }
    if (text.empty()) {
        wchar_t tmp[64] = {};
        std::swprintf(tmp, 64, L"Error %lu", static_cast<unsigned long>(error));
        text = tmp;
    }
    return text;
}

std::wstring get_env_var(const wchar_t* name)
{
    if (!name || !*name) return L"";
    DWORD need = GetEnvironmentVariableW(name, nullptr, 0);
    if (need == 0) return L"";
    std::vector<wchar_t> buf(need);
    DWORD n = GetEnvironmentVariableW(name, buf.data(), need);
    if (n == 0 || n >= need) return L"";
    return std::wstring(buf.data(), n);
}

std::wstring appdata_dir()
{
    return get_env_var(L"APPDATA");
}

std::wstring local_appdata_dir()
{
    return get_env_var(L"LOCALAPPDATA");
}

std::wstring program_data_dir()
{
    std::wstring v = get_env_var(L"ProgramData");
    if (v.empty()) v = get_env_var(L"ALLUSERSPROFILE");
    return v;
}

std::wstring user_profile_dir()
{
    return get_env_var(L"USERPROFILE");
}

std::wstring windows_dir()
{
    std::wstring v = get_env_var(L"WinDir");
    if (v.empty()) v = get_env_var(L"SystemRoot");
    if (v.empty()) v = windows_dir_from_api();
    return v;
}

std::wstring temp_dir()
{
    std::wstring v = get_env_var(L"TEMP");
    if (v.empty()) v = get_env_var(L"TMP");
    if (v.empty()) {
        wchar_t buf[MAX_PATH + 1] = {};
        DWORD n = GetTempPathW(MAX_PATH, buf);
        if (n > 0 && n < MAX_PATH) v.assign(buf, n);
        while (!v.empty() && (v.back() == L'\\' || v.back() == L'/')) v.pop_back();
    }
    return v;
}

std::wstring program_files_dir()
{
    std::wstring v = get_env_var(L"ProgramFiles");
    if (v.empty()) v = get_env_var(L"ProgramW6432");
    return v;
}

std::wstring startup_user_dir()
{
    return join_tail(appdata_dir(), L"Microsoft\\Windows\\Start Menu\\Programs\\Startup");
}

std::wstring startup_common_dir()
{
    return join_tail(program_data_dir(), L"Microsoft\\Windows\\Start Menu\\Programs\\Startup");
}

std::wstring start_menu_programs_dir()
{
    return join_tail(appdata_dir(), L"Microsoft\\Windows\\Start Menu\\Programs");
}

std::wstring common_start_menu_programs_dir()
{
    return join_tail(program_data_dir(), L"Microsoft\\Windows\\Start Menu\\Programs");
}

std::wstring desktop_dir()
{
    return join_tail(user_profile_dir(), L"Desktop");
}

std::wstring public_desktop_dir()
{
    return join_tail(get_env_var(L"PUBLIC"), L"Desktop");
}

bool file_exists(const std::wstring& path)
{
    if (path.empty()) return false;
    std::wstring lp = add_long_prefix(path);
    DWORD attrs = GetFileAttributesW(lp.c_str());
    return attrs != INVALID_FILE_ATTRIBUTES;
}

bool dir_exists(const std::wstring& path)
{
    if (path.empty()) return false;
    std::wstring lp = add_long_prefix(path);
    DWORD attrs = GetFileAttributesW(lp.c_str());
    return attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY) != 0;
}

bool file_or_dir_exists(const std::wstring& path)
{
    return file_exists(path);
}

unsigned long long file_size(const std::wstring& path)
{
    if (path.empty()) return 0;
    std::wstring lp = add_long_prefix(path);
    WIN32_FILE_ATTRIBUTE_DATA fad{};
    if (!GetFileAttributesExW(lp.c_str(), GetFileExInfoStandard, &fad)) return 0;
    if (fad.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) return 0;
    return (static_cast<unsigned long long>(fad.nFileSizeHigh) << 32) | fad.nFileSizeLow;
}

bool is_reparse_point(const std::wstring& path)
{
    if (path.empty()) return false;
    std::wstring lp = add_long_prefix(path);
    DWORD attrs = GetFileAttributesW(lp.c_str());
    if (attrs == INVALID_FILE_ATTRIBUTES) return false;
    return (attrs & FILE_ATTRIBUTE_REPARSE_POINT) != 0;
}

bool path_is_directory(const std::wstring& path)
{
    return dir_exists(path);
}

bool ensure_directory(const std::wstring& path)
{
    if (path.empty()) return false;
    if (dir_exists(path)) return true;

    std::wstring p = strip_long_prefix(path);
    while (p.size() > 3 && (p.back() == L'\\' || p.back() == L'/')) p.pop_back();
    if (p.size() == 3 && p[1] == L':' && (p[2] == L'\\' || p[2] == L'/')) {
        return dir_exists(p);
    }

    // For UNC paths never try to create the server/share part.
    std::wstring unc_root;
    if (p.rfind(L"\\\\", 0) == 0) {
        size_t p1 = p.find(L'\\', 2);
        if (p1 != std::wstring::npos) {
            size_t p2 = p.find(L'\\', p1 + 1);
            unc_root = (p2 == std::wstring::npos) ? p : p.substr(0, p2);
        }
    }

    std::vector<std::wstring> pending;
    std::wstring cur = p;
    for (;;) {
        if (cur.empty()) break;
        if (dir_exists(cur)) break;
        if (!unc_root.empty() && _wcsicmp(cur.c_str(), unc_root.c_str()) == 0) break;
        pending.push_back(cur);
        size_t pos = cur.find_last_of(L"\\/");
        if (pos == std::wstring::npos) break;
        if (pos == 0) {
            cur = L"\\";
            if (dir_exists(cur)) break;
            continue;
        }
        if (pos == 2 && cur[1] == L':') {
            cur = cur.substr(0, 3);
            break;
        }
        cur = cur.substr(0, pos);
        if (cur.size() == 2 && cur[1] == L':') cur += L'\\';
    }

    for (auto it = pending.rbegin(); it != pending.rend(); ++it) {
        if (!create_dir_raw(*it)) return false;
    }
    return dir_exists(path);
}

bool is_process_running(const std::wstring& exe_name)
{
    if (exe_name.empty()) return false;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return false;
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    bool found = false;
    if (Process32FirstW(snap, &pe)) {
        do {
            if (_wcsicmp(pe.szExeFile, exe_name.c_str()) == 0) {
                found = true;
                break;
            }
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
    return found;
}

bool is_user_elevated()
{
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) return false;
    TOKEN_ELEVATION elevation{};
    DWORD size = 0;
    BOOL ok = GetTokenInformation(token, TokenElevation, &elevation, sizeof(elevation), &size);
    CloseHandle(token);
    if (!ok) return false;
    return elevation.TokenIsElevated != 0;
}

HWND find_window_by_class(const wchar_t* class_name)
{
    if (!class_name) return nullptr;
    return FindWindowW(class_name, nullptr);
}
