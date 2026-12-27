#include "util.h"

#include "../app_version.h"
#include "../core/env_expand.h"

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

bool g_lc_dev_mode = false;
std::wstring g_lc_dev_root;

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

void lc_set_dev_mode(bool dev)
{
    g_lc_dev_mode = dev;
}

bool lc_dev_mode()
{
    return g_lc_dev_mode;
}

const wchar_t* lc_data_folder_name()
{
    return g_lc_dev_mode ? L"LightCleaner-DEV" : L"LightCleaner";
}

bool lc_exe_name_is_dev(const std::wstring& exe_path)
{
    const size_t slash = exe_path.find_last_of(L"\\/");
    std::wstring name = slash == std::wstring::npos ? exe_path : exe_path.substr(slash + 1);
    for (wchar_t& c : name) {
        if (c >= L'a' && c <= L'z')
            c = static_cast<wchar_t>(c - L'a' + L'A');
    }
    return name.find(L"-DEV.") != std::wstring::npos;
}

std::wstring lc_data_root_path(const std::wstring& base_dir, bool dev)
{
    const wchar_t* leaf = dev ? L"LightCleaner-DEV" : L"LightCleaner";
    if (base_dir.empty()) return leaf;
    if (base_dir.back() == L'\\' || base_dir.back() == L'/') return base_dir + leaf;
    return base_dir + L"\\" + leaf;
}

std::wstring lc_app_title(bool dev)
{
    std::wstring t = L"LightCleaner v" LIGHTCLEANER_VERSION_WIDE;
    if (dev) t += L" (DEV)";
    return t;
}

std::wstring lc_tray_tooltip(bool dev)
{
    return dev ? lc_app_title(true) : std::wstring(L"LightCleaner");
}

std::wstring lc_window_class(const wchar_t* prod_class, bool dev)
{
    std::wstring name = prod_class ? prod_class : L"";
    if (!dev) return name;
    const size_t dot = name.find(L'.');
    if (dot == std::wstring::npos)
        return name + L"-DEV";
    return name.substr(0, dot) + L"-DEV" + name.substr(dot);
}

const wchar_t* lc_single_instance_mutex(bool dev)
{
    return dev ? L"Local\\LightCleaner-DEV.SingleInstance" : L"Local\\LightCleaner.SingleInstance";
}

const wchar_t* lc_auto_clean_mutex(bool dev)
{
    return dev ? L"Local\\LightCleaner-DEV.AutoClean" : L"Local\\LightCleaner.AutoClean";
}

const wchar_t* lc_app_user_model_id(bool dev)
{
    return dev ? L"LightSuite.LightCleaner-DEV" : L"LightSuite.LightCleaner";
}

const wchar_t* lc_runtime_window_class(const wchar_t* prod_class)
{
    static thread_local std::wstring cls;
    cls = lc_window_class(prod_class, g_lc_dev_mode);
    return cls.c_str();
}

bool lc_dev_root_is_sandbox(const std::wstring& root)
{
    std::wstring canon = canonicalize_path(root);
    if (canon.empty()) return false;
    if (path_has_reparse_segment(canon)) return false;
    std::wstring temp = canonicalize_path(temp_dir());
    if (temp.empty()) return false;
    if (canon.size() <= temp.size() || !path_is_within(canon, temp)) return false;
    // At least one component below %TEMP% must carry a "dev" marker so a
    // plain temp folder (or an arbitrary user folder) is never accepted.
    std::wstring rel = canon.substr(temp.size());
    size_t start = 0;
    while (start < rel.size()) {
        size_t next = rel.find(L'\\', start);
        if (next == std::wstring::npos) next = rel.size();
        if (next > start) {
            std::wstring comp = to_lower_ascii(rel.substr(start, next - start));
            if (comp.find(L"dev") != std::wstring::npos) return true;
        }
        start = next + 1;
    }
    return false;
}

void lc_set_dev_root(const std::wstring& path)
{
    g_lc_dev_root.clear();
    if (path.empty()) return;
    if (!lc_dev_root_is_sandbox(path)) return;
    g_lc_dev_root = canonicalize_path(path);
}

std::wstring lc_dev_root()
{
    return g_lc_dev_root;
}

bool lc_dev_root_resolved()
{
    return !g_lc_dev_root.empty();
}

bool path_has_reparse_segment(const std::wstring& path)
{
    if (path.empty()) return false;
    std::wstring canon = canonicalize_path(path);
    if (canon.empty()) return false;
    // Walk each existing prefix.
    std::wstring prefix;
    size_t pos = 0;
    if (canon.size() >= 3 && canon[1] == L':' && canon[2] == L'\\') {
        prefix = canon.substr(0, 3);
        if (is_reparse_point(prefix)) return true;
        pos = 3;
    } else if (canon.size() >= 2 && canon[0] == L'\\' && canon[1] == L'\\') {
        // UNC: \\server\share
        size_t s1 = canon.find(L'\\', 2);
        if (s1 == std::wstring::npos) return false;
        size_t s2 = canon.find(L'\\', s1 + 1);
        size_t end = (s2 == std::wstring::npos) ? canon.size() : s2;
        prefix = canon.substr(0, end);
        if (is_reparse_point(prefix)) return true;
        pos = end;
        if (pos < canon.size() && canon[pos] == L'\\') ++pos;
    } else {
        return false;
    }
    while (pos < canon.size()) {
        size_t next = canon.find(L'\\', pos);
        if (next == std::wstring::npos) next = canon.size();
        prefix = canon.substr(0, next);
        if (is_reparse_point(prefix)) return true;
        pos = next + 1;
    }
    return false;
}
