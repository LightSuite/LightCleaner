#include "storage.h"
#include "util.h"

#include <algorithm>
#include <cstring>
#include <cwchar>
#include <vector>

// Raw LZNT1 buffer expansion from ntdll (linked directly; no runtime
// GetProcAddress/LoadLibrary lookups). Returns 0 (STATUS_SUCCESS) on success.
extern "C" LONG WINAPI RtlDecompressBuffer(USHORT compression_format,
                                           PVOID uncompressed_buffer,
                                           ULONG uncompressed_buffer_size,
                                           PVOID compressed_buffer,
                                           ULONG compressed_buffer_size,
                                           PULONG final_uncompressed_size);

namespace {

constexpr unsigned char kPackedResourceMagic[8] = { 'L', 'C', 'L', 'Z', 'N', 'T', '1', 0 };
constexpr USHORT kCompressionFormatLznt1 = 2;

std::wstring add_long_prefix(const std::wstring& path)
{
    if (path.size() < 240) return path;
    if (path.rfind(L"\\\\?\\", 0) == 0) return path;
    if (path.rfind(L"\\\\", 0) == 0) return L"\\\\?\\UNC\\" + path.substr(2);
    return L"\\\\?\\" + path;
}

bool decode_text_bytes(const unsigned char* data, size_t size, std::wstring& out)
{
    out.clear();
    if (!data || size == 0) return true;

    // UTF-16 LE BOM
    if (size >= 2 && data[0] == 0xFF && data[1] == 0xFE) {
        size_t count = (size - 2) / 2;
        std::wstring s(count, L'\0');
        const unsigned char* p = data + 2;
        for (size_t i = 0; i < count; ++i) {
            s[i] = static_cast<wchar_t>(static_cast<unsigned>(p[i * 2]) |
                                        (static_cast<unsigned>(p[i * 2 + 1]) << 8));
        }
        out.swap(s);
        return true;
    }
    // UTF-16 BE BOM
    if (size >= 2 && data[0] == 0xFE && data[1] == 0xFF) {
        size_t count = (size - 2) / 2;
        std::wstring s(count, L'\0');
        const unsigned char* p = data + 2;
        for (size_t i = 0; i < count; ++i) {
            s[i] = static_cast<wchar_t>((static_cast<unsigned>(p[i * 2]) << 8) |
                                        static_cast<unsigned>(p[i * 2 + 1]));
        }
        out.swap(s);
        return true;
    }

    const unsigned char* p = data;
    size_t bytes = size;
    if (bytes >= 3 && p[0] == 0xEF && p[1] == 0xBB && p[2] == 0xBF) {
        p += 3;
        bytes -= 3;
    }
    if (bytes == 0) return true;
    if (bytes > 0x7FFFFFFFULL) return false;

    int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, reinterpret_cast<const char*>(p),
                                static_cast<int>(bytes), nullptr, 0);
    UINT cp = CP_UTF8;
    DWORD flags = MB_ERR_INVALID_CHARS;
    if (n <= 0) {
        n = MultiByteToWideChar(CP_ACP, 0, reinterpret_cast<const char*>(p),
                                static_cast<int>(bytes), nullptr, 0);
        cp = CP_ACP;
        flags = 0;
    }
    if (n <= 0) return false;
    std::wstring s(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(cp, flags, reinterpret_cast<const char*>(p), static_cast<int>(bytes),
                        &s[0], n);
    out.swap(s);
    return true;
}

bool write_all(HANDLE h, const void* data, size_t size)
{
    const unsigned char* p = static_cast<const unsigned char*>(data);
    size_t done = 0;
    while (done < size) {
        DWORD chunk = 0;
        DWORD want = static_cast<DWORD>(std::min<size_t>(size - done, 1u << 20));
        if (!WriteFile(h, p + done, want, &chunk, nullptr) || chunk == 0) return false;
        done += chunk;
    }
    return true;
}

bool write_direct(const std::wstring& path, const void* data, size_t size, bool write_through)
{
    DWORD flags = FILE_ATTRIBUTE_NORMAL | (write_through ? FILE_FLAG_WRITE_THROUGH : 0);
    std::wstring lp = add_long_prefix(path);
    HANDLE h = CreateFileW(lp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, flags, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    bool ok = (size == 0) ? true : write_all(h, data, size);
    if (ok) FlushFileBuffers(h);
    CloseHandle(h);
    if (!ok) DeleteFileW(lp.c_str());
    return ok;
}

std::wstring join_path(const std::wstring& dir, const std::wstring& name)
{
    if (dir.empty()) return name;
    if (dir.back() == L'\\' || dir.back() == L'/') return dir + name;
    return dir + L"\\" + name;
}

void remove_tree_best_effort(const std::wstring& path, int depth)
{
    if (depth > 64) return;
    std::wstring lp = add_long_prefix(path);
    DWORD attrs = GetFileAttributesW(lp.c_str());
    if (attrs == INVALID_FILE_ATTRIBUTES) return;
    if ((attrs & FILE_ATTRIBUTE_DIRECTORY) == 0) {
        if (attrs & FILE_ATTRIBUTE_READONLY) {
            SetFileAttributesW(lp.c_str(), attrs & ~FILE_ATTRIBUTE_READONLY);
        }
        DeleteFileW(lp.c_str());
        return;
    }
    if (attrs & FILE_ATTRIBUTE_REPARSE_POINT) {
        // Remove the link itself, never traverse into the target.
        RemoveDirectoryW(lp.c_str());
        return;
    }
    WIN32_FIND_DATAW fd{};
    std::wstring spec = join_path(path, L"*");
    HANDLE h = FindFirstFileExW(add_long_prefix(spec).c_str(), FindExInfoBasic, &fd,
                                FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH);
    if (h == INVALID_HANDLE_VALUE) {
        h = FindFirstFileW(add_long_prefix(spec).c_str(), &fd);
    }
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) continue;
            remove_tree_best_effort(join_path(path, fd.cFileName), depth + 1);
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    RemoveDirectoryW(lp.c_str());
}

} // namespace

std::wstring storage_root()
{
    std::wstring root = lc_data_root_path(appdata_dir(), lc_dev_mode());
    ensure_directory(root);
    return root;
}

std::wstring config_path()
{
    return join_path(storage_root(), L"config.ini");
}

std::wstring logs_dir()
{
    std::wstring dir = join_path(storage_root(), L"logs");
    ensure_directory(dir);
    return dir;
}

std::wstring backups_root()
{
    std::wstring dir = join_path(storage_root(), L"backups");
    ensure_directory(dir);
    return dir;
}

std::wstring custom_rules_path()
{
    return join_path(join_path(storage_root(), L"rules"), L"custom.ini");
}

std::wstring winapp3_path()
{
    return join_path(storage_root(), L"winapp3.ini");
}

std::wstring rule_selection_cache()
{
    return join_path(join_path(storage_root(), L"cache"), L"rule_selection.dat");
}

bool read_text_file(const std::wstring& path, std::wstring& out)
{
    out.clear();
    if (path.empty()) return false;
    std::wstring lp = add_long_prefix(path);
    HANDLE h = CreateFileW(lp.c_str(), GENERIC_READ,
                           FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER li{};
    if (!GetFileSizeEx(h, &li) || li.QuadPart < 0 || li.QuadPart > 0x10000000LL) {
        CloseHandle(h);
        return false;
    }
    size_t size = static_cast<size_t>(li.QuadPart);
    std::vector<unsigned char> data(size);
    size_t got = 0;
    while (got < size) {
        DWORD chunk = 0;
        DWORD want = static_cast<DWORD>(std::min<size_t>(size - got, 1u << 20));
        if (!ReadFile(h, data.data() + got, want, &chunk, nullptr) || chunk == 0) break;
        got += chunk;
    }
    CloseHandle(h);
    if (got != size) return false;
    return decode_text_bytes(data.empty() ? nullptr : data.data(), data.size(), out);
}

bool write_text_file_atomic(const std::wstring& path, const std::wstring& text)
{
    if (path.empty()) return false;
    if (text.empty()) return write_bytes_atomic(path, nullptr, 0);
    if (text.size() > 0x7FFFFFFFULL) return false;
    int bytes = WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()),
                                    nullptr, 0, nullptr, nullptr);
    if (bytes <= 0) return false;
    std::vector<char> utf8(static_cast<size_t>(bytes));
    WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), utf8.data(),
                        bytes, nullptr, nullptr);
    return write_bytes_atomic(path, utf8.data(), utf8.size());
}

bool write_bytes_atomic(const std::wstring& path, const void* data, size_t size)
{
    if (path.empty()) return false;
    if (size > 0 && !data) return false;
    if (size > 0x7FFFFFFFULL) return false;

    size_t pos = path.find_last_of(L"\\/");
    if (pos != std::wstring::npos && pos > 0) {
        std::wstring parent = path.substr(0, pos);
        if (parent.size() == 2 && parent[1] == L':') parent += L'\\';
        ensure_directory(parent);
    }

    std::wstring tmp = path + L".tmp";
    if (write_direct(tmp, data, size, true)) {
        std::wstring lp_tmp = add_long_prefix(tmp);
        std::wstring lp_dst = add_long_prefix(path);
        if (MoveFileExW(lp_tmp.c_str(), lp_dst.c_str(),
                        MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
            return true;
        }
        if (MoveFileExW(lp_tmp.c_str(), lp_dst.c_str(), MOVEFILE_REPLACE_EXISTING)) {
            return true;
        }
        DeleteFileW(lp_tmp.c_str());
    }
    return write_direct(path, data, size, false);
}

bool delete_path_any(const std::wstring& path)
{
    if (path.empty()) return false;
    std::wstring lp = add_long_prefix(path);
    DWORD attrs = GetFileAttributesW(lp.c_str());
    if (attrs == INVALID_FILE_ATTRIBUTES) return true; // already gone
    if (attrs & FILE_ATTRIBUTE_DIRECTORY) {
        if (RemoveDirectoryW(lp.c_str())) return true;
        if (GetLastError() == ERROR_FILE_NOT_FOUND || GetLastError() == ERROR_PATH_NOT_FOUND) return true;
        return false;
    }
    if (attrs & FILE_ATTRIBUTE_READONLY) {
        SetFileAttributesW(lp.c_str(), attrs & ~FILE_ATTRIBUTE_READONLY);
    }
    if (DeleteFileW(lp.c_str())) return true;
    DWORD err = GetLastError();
    return err == ERROR_FILE_NOT_FOUND || err == ERROR_PATH_NOT_FOUND;
}

std::wstring load_resource_text(int resource_id)
{
    HMODULE mod = GetModuleHandleW(nullptr);
    if (!mod) return L"";
    HRSRC res = FindResourceW(mod, MAKEINTRESOURCEW(static_cast<WORD>(resource_id)), RT_RCDATA);
    if (!res) return L"";
    DWORD size = SizeofResource(mod, res);
    if (size == 0) return L"";
    HGLOBAL handle = LoadResource(mod, res);
    if (!handle) return L"";
    const void* ptr = LockResource(handle);
    if (!ptr) return L"";
    const unsigned char* bytes = static_cast<const unsigned char*>(ptr);
    std::vector<unsigned char> unpacked;
    if (size >= 12 && memcmp(bytes, kPackedResourceMagic, sizeof(kPackedResourceMagic)) == 0) {
        const unsigned long long original_size = static_cast<unsigned long long>(bytes[8]) |
                                                 (static_cast<unsigned long long>(bytes[9]) << 8) |
                                                 (static_cast<unsigned long long>(bytes[10]) << 16) |
                                                 (static_cast<unsigned long long>(bytes[11]) << 24);
        if (original_size == 0 || original_size > 64ULL * 1024 * 1024) return L"";
        unpacked.resize(static_cast<size_t>(original_size));
        ULONG final_size = 0;
        const LONG status = RtlDecompressBuffer(
            kCompressionFormatLznt1, unpacked.data(), static_cast<ULONG>(unpacked.size()),
            const_cast<unsigned char*>(bytes + 12), static_cast<ULONG>(size - 12), &final_size);
        if (status != 0 || final_size != unpacked.size()) return L"";
        bytes = unpacked.data();
        size = static_cast<DWORD>(unpacked.size());
    }
    std::wstring out;
    if (!decode_text_bytes(bytes, size, out)) return L"";
    return out;
}

std::wstring make_backup_dir(int keep_days)
{
    std::wstring root = join_path(backups_root(), L"registry");
    if (!ensure_directory(root)) return L"";

    SYSTEMTIME st{};
    GetLocalTime(&st);
    wchar_t stamp[32] = {};
    swprintf(stamp, 32, L"%04u%02u%02u-%02u%02u%02u", static_cast<unsigned>(st.wYear),
             static_cast<unsigned>(st.wMonth), static_cast<unsigned>(st.wDay),
             static_cast<unsigned>(st.wHour), static_cast<unsigned>(st.wMinute),
             static_cast<unsigned>(st.wSecond));
    std::wstring stampStr = stamp;

    std::wstring created;
    for (int suffix = 1; suffix < 1000; ++suffix) {
        std::wstring name = (suffix == 1) ? stampStr : (stampStr + L"-" + std::to_wstring(suffix));
        std::wstring candidate = join_path(root, name);
        std::wstring lp = add_long_prefix(candidate);
        if (CreateDirectoryW(lp.c_str(), nullptr)) {
            created = candidate;
            break;
        }
        if (GetLastError() != ERROR_ALREADY_EXISTS) break;
    }
    if (created.empty()) return L"";

    if (keep_days > 0) {
        FILETIME nowFt{};
        GetSystemTimeAsFileTime(&nowFt);
        ULARGE_INTEGER now{};
        now.LowPart = nowFt.dwLowDateTime;
        now.HighPart = nowFt.dwHighDateTime;
        unsigned long long cutoff = static_cast<unsigned long long>(keep_days) * 864000000000ULL;
        std::wstring spec = join_path(root, L"*");
        WIN32_FIND_DATAW fd{};
        HANDLE h = FindFirstFileExW(add_long_prefix(spec).c_str(), FindExInfoBasic, &fd,
                                    FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH);
        if (h == INVALID_HANDLE_VALUE) {
            h = FindFirstFileW(add_long_prefix(spec).c_str(), &fd);
        }
        if (h != INVALID_HANDLE_VALUE) {
            do {
                if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) continue;
                if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0) continue;
                if (fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) continue;
                std::wstring full = join_path(root, fd.cFileName);
                if (_wcsicmp(full.c_str(), created.c_str()) == 0) continue;
                ULARGE_INTEGER wt{};
                wt.LowPart = fd.ftLastWriteTime.dwLowDateTime;
                wt.HighPart = fd.ftLastWriteTime.dwHighDateTime;
                if (wt.QuadPart < now.QuadPart && (now.QuadPart - wt.QuadPart) > cutoff) {
                    remove_tree_best_effort(full, 0);
                }
            } while (FindNextFileW(h, &fd));
            FindClose(h);
        }
    }
    return created;
}

void prune_logs(int keep_days)
{
    if (keep_days <= 0) return;
    std::wstring dir = logs_dir();
    if (!dir_exists(dir)) return;
    FILETIME nowFt{};
    GetSystemTimeAsFileTime(&nowFt);
    ULARGE_INTEGER now{};
    now.LowPart = nowFt.dwLowDateTime;
    now.HighPart = nowFt.dwHighDateTime;
    unsigned long long cutoff = static_cast<unsigned long long>(keep_days) * 864000000000ULL;

    std::wstring spec = join_path(dir, L"*");
    WIN32_FIND_DATAW fd{};
    HANDLE h = FindFirstFileExW(add_long_prefix(spec).c_str(), FindExInfoBasic, &fd,
                                FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH);
    if (h == INVALID_HANDLE_VALUE) {
        h = FindFirstFileW(add_long_prefix(spec).c_str(), &fd);
    }
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) continue;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) continue;
        ULARGE_INTEGER wt{};
        wt.LowPart = fd.ftLastWriteTime.dwLowDateTime;
        wt.HighPart = fd.ftLastWriteTime.dwHighDateTime;
        if (wt.QuadPart < now.QuadPart && (now.QuadPart - wt.QuadPart) > cutoff) {
            std::wstring full = join_path(dir, fd.cFileName);
            std::wstring lp = add_long_prefix(full);
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_READONLY) {
                SetFileAttributesW(lp.c_str(), fd.dwFileAttributes & ~FILE_ATTRIBUTE_READONLY);
            }
            DeleteFileW(lp.c_str());
        }
    } while (FindNextFileW(h, &fd));
    FindClose(h);
}
