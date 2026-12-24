#include <windows.h>
#include <objbase.h>
#include <shobjidl.h>

#include "fs_clean.h"
#include "util.h"
#include "../core/env_expand.h"

#include <string>
#include <vector>

namespace {

std::wstring join_path(const std::wstring& dir, const std::wstring& name)
{
    if (dir.empty()) return name;
    if (dir.back() == L'\\' || dir.back() == L'/') return dir + name;
    return dir + L"\\" + name;
}

// FIND_FIRST_EX_LARGE_FETCH is only a hint; retry without it on filesystems that reject it.
HANDLE find_first_entry(const std::wstring& dir, WIN32_FIND_DATAW& fd)
{
    std::wstring spec = join_path(dir, L"*");
    std::wstring lp = to_long_path(spec);
    HANDLE h = FindFirstFileExW(lp.c_str(), FindExInfoBasic, &fd, FindExSearchNameMatch, nullptr,
                                FIND_FIRST_EX_LARGE_FETCH);
    if (h == INVALID_HANDLE_VALUE && GetLastError() == ERROR_INVALID_PARAMETER) {
        h = FindFirstFileExW(lp.c_str(), FindExInfoBasic, &fd, FindExSearchNameMatch, nullptr, 0);
    }
    return h;
}

unsigned long long dir_size_rec(const std::wstring& dir, size_t& count, int depth)
{
    if (depth > 64) return 0;
    WIN32_FIND_DATAW fd{};
    HANDLE h = find_first_entry(dir, fd);
    if (h == INVALID_HANDLE_VALUE) return 0;
    unsigned long long total = 0;
    do {
        if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) continue;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) continue;
        std::wstring child = join_path(dir, fd.cFileName);
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            total += dir_size_rec(child, count, depth + 1);
        } else {
            total += (static_cast<unsigned long long>(fd.nFileSizeHigh) << 32) | fd.nFileSizeLow;
            ++count;
        }
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    return total;
}

void prune_rec(const std::wstring& dir, int depth)
{
    if (depth > 64) return;
    WIN32_FIND_DATAW fd{};
    HANDLE h = find_first_entry(dir, fd);
    if (h == INVALID_HANDLE_VALUE) return;
    std::vector<std::wstring> subdirs;
    do {
        if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) continue;
        if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0) continue;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) continue;
        subdirs.push_back(join_path(dir, fd.cFileName));
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    for (const auto& sub : subdirs) {
        prune_rec(sub, depth + 1);
        std::wstring lp = to_long_path(sub);
        RemoveDirectoryW(lp.c_str());
    }
}

std::wstring absolute_for_shell(const std::wstring& path)
{
    std::wstring in = path;
    if (in.rfind(L"\\\\?\\UNC\\", 0) == 0) in = L"\\\\" + in.substr(8);
    else if (in.rfind(L"\\\\?\\", 0) == 0) in = in.substr(4);
    DWORD need = GetFullPathNameW(in.c_str(), 0, nullptr, nullptr);
    if (need == 0) return L"";
    std::wstring buf(need, L'\0');
    DWORD n = GetFullPathNameW(in.c_str(), need, &buf[0], nullptr);
    if (n == 0) return L"";
    buf.resize(n);
    return buf;
}

} // namespace

bool fs_delete_file(const std::wstring& path, std::wstring& error)
{
    error.clear();
    if (path.empty()) {
        error = L"Empty path";
        return false;
    }
    std::wstring lp = to_long_path(path);
    if (DeleteFileW(lp.c_str())) return true;
    DWORD err = GetLastError();
    if (err == ERROR_FILE_NOT_FOUND || err == ERROR_PATH_NOT_FOUND) return true;
    if (err == ERROR_ACCESS_DENIED) {
        DWORD attrs = GetFileAttributesW(lp.c_str());
        if (attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_READONLY) != 0) {
            if (SetFileAttributesW(lp.c_str(), attrs & ~FILE_ATTRIBUTE_READONLY)) {
                if (DeleteFileW(lp.c_str())) return true;
                err = GetLastError();
                if (err == ERROR_FILE_NOT_FOUND || err == ERROR_PATH_NOT_FOUND) return true;
            }
        }
    }
    error = format_win_error(err) + L": " + path;
    return false;
}

bool fs_remove_empty_dir(const std::wstring& path, std::wstring& error)
{
    error.clear();
    if (path.empty()) {
        error = L"Empty path";
        return false;
    }
    std::wstring lp = to_long_path(path);
    if (RemoveDirectoryW(lp.c_str())) return true;
    DWORD err = GetLastError();
    if (err == ERROR_FILE_NOT_FOUND || err == ERROR_PATH_NOT_FOUND) return true;
    if (err == ERROR_ACCESS_DENIED) {
        DWORD attrs = GetFileAttributesW(lp.c_str());
        if (attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_READONLY) != 0) {
            if (SetFileAttributesW(lp.c_str(), attrs & ~FILE_ATTRIBUTE_READONLY)) {
                if (RemoveDirectoryW(lp.c_str())) return true;
                err = GetLastError();
                if (err == ERROR_FILE_NOT_FOUND || err == ERROR_PATH_NOT_FOUND) return true;
            }
        }
    }
    error = format_win_error(err) + L": " + path;
    return false;
}

unsigned long long fs_dir_size(const std::wstring& dir, size_t* file_count)
{
    size_t count = 0;
    unsigned long long total = 0;
    if (!dir.empty()) total = dir_size_rec(dir, count, 0);
    if (file_count) *file_count = count;
    return total;
}

bool fs_prune_empty_dirs(const std::wstring& root)
{
    if (root.empty()) return false;
    if (!dir_exists(root)) return true;
    prune_rec(root, 0);
    return true;
}

// Sends paths to the Recycle Bin. Never escalates to permanent deletion: when
// the shell operation cannot run or a path cannot be queued, it is reported as
// not processed (the caller counts it as failed) so recoverable data is never
// silently destroyed. Returns the number of paths handed to the shell.
size_t fs_recycle_paths(HWND owner, const std::vector<std::wstring>& paths, std::wstring& error)
{
    error.clear();
    if (paths.empty()) return 0;

    // Callers may run on worker threads without COM initialized (clean thread,
    // uninstaller thread). IFileOperation needs an STA on the calling thread.
    struct LocalCom {
        bool initialized = false;
        LocalCom()
        {
            const HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
            initialized = SUCCEEDED(hr);
        }
        ~LocalCom()
        {
            if (initialized)
                CoUninitialize();
        }
        LocalCom(const LocalCom&) = delete;
        LocalCom& operator=(const LocalCom&) = delete;
    } com_scope;

    IFileOperation* op = nullptr;
    HRESULT hr = CoCreateInstance(CLSID_FileOperation, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&op));
    if (FAILED(hr) || !op) {
        error = L"Recycle Bin is unavailable: " + format_win_error(static_cast<DWORD>(hr));
        return 0;
    }
    const DWORD flags = FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_SILENT | FOF_NOERRORUI;
    hr = op->SetOperationFlags(flags);
    if (FAILED(hr)) {
        op->Release();
        error = L"Recycle Bin setup failed: " + format_win_error(static_cast<DWORD>(hr));
        return 0;
    }
    if (owner) op->SetOwnerWindow(owner);
    size_t queued = 0;
    size_t not_queued = 0;
    for (const auto& p : paths) {
        std::wstring abs = absolute_for_shell(p);
        if (abs.empty()) {
            ++not_queued;
            continue;
        }
        IShellItem* item = nullptr;
        HRESULT ihr = SHCreateItemFromParsingName(abs.c_str(), nullptr, IID_PPV_ARGS(&item));
        if (SUCCEEDED(ihr) && item) {
            ihr = op->DeleteItem(item, nullptr);
            item->Release();
            if (SUCCEEDED(ihr)) {
                ++queued;
                continue;
            }
        }
        ++not_queued;
    }
    if (queued == 0) {
        op->Release();
        error = L"No path could be queued for the Recycle Bin.";
        return 0;
    }
    hr = op->PerformOperations();
    op->Release();
    if (FAILED(hr)) {
        error = L"Recycle Bin operation failed: " + format_win_error(static_cast<DWORD>(hr));
        return 0;
    }
    if (not_queued > 0)
        error = std::to_wstring(not_queued) + L" item(s) could not be queued for the Recycle Bin.";
    return queued;
}
