#include "reg_backup.h"
#include "util.h"

#include <cstdio>
#include <string>
#include <vector>

namespace {

std::wstring quote_arg(const std::wstring& arg)
{
    if (!arg.empty() && arg.find_first_of(L" \t\n\v\"") == std::wstring::npos) return arg;
    std::wstring out = L"\"";
    for (size_t i = 0; i < arg.size(); ++i) {
        size_t backslashes = 0;
        while (i < arg.size() && arg[i] == L'\\') {
            ++backslashes;
            ++i;
        }
        if (i == arg.size()) {
            out.append(backslashes * 2, L'\\');
        } else if (arg[i] == L'"') {
            out.append(backslashes * 2 + 1, L'\\');
            out += L'"';
        } else {
            out.append(backslashes, L'\\');
            out += arg[i];
        }
    }
    out += L'"';
    return out;
}

std::wstring reg_exe_path()
{
    std::wstring root = get_env_var(L"SystemRoot");
    if (root.empty()) root = windows_dir();
    std::wstring native = root.empty() ? L"" : (root + L"\\System32\\reg.exe");
    if (!native.empty() && file_or_dir_exists(native)) return native;
    wchar_t sysdir[MAX_PATH + 1] = {};
    UINT n = GetSystemDirectoryW(sysdir, MAX_PATH);
    if (n > 0 && n < MAX_PATH) {
        std::wstring alt = std::wstring(sysdir, n) + L"\\reg.exe";
        if (file_or_dir_exists(alt)) return alt;
    }
    return native.empty() ? L"reg.exe" : native;
}

bool run_reg(const std::wstring& args, std::wstring& error)
{
    std::wstring exe = reg_exe_path();
    std::wstring cmd = quote_arg(exe) + L" " + args;
    std::vector<wchar_t> mutable_cmd(cmd.begin(), cmd.end());
    mutable_cmd.push_back(L'\0');

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(exe.c_str(), mutable_cmd.data(), nullptr, nullptr, FALSE,
                        CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
        error = L"Cannot start reg.exe: " + format_win_error(GetLastError());
        return false;
    }
    DWORD wait = WaitForSingleObject(pi.hProcess, 120000);
    if (wait == WAIT_TIMEOUT) {
        TerminateProcess(pi.hProcess, 1);
        WaitForSingleObject(pi.hProcess, 5000);
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        error = L"reg.exe timed out";
        return false;
    }
    DWORD code = 0;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    if (code != 0) {
        wchar_t buf[64] = {};
        swprintf(buf, 64, L"reg.exe failed (exit code %lu)", static_cast<unsigned long>(code));
        error = buf;
        return false;
    }
    return true;
}

std::wstring sanitize_stem(const std::wstring& stem)
{
    std::wstring out;
    for (wchar_t ch : stem) {
        bool keep = (ch >= L'a' && ch <= L'z') || (ch >= L'A' && ch <= L'Z') ||
                    (ch >= L'0' && ch <= L'9') || ch == L'_' || ch == L'-';
        out.push_back(keep ? ch : L'_');
    }
    if (out.size() > 80) out.resize(80);
    if (out.empty()) return L"key";
    return out;
}

std::wstring unique_reg_path(const std::wstring& backup_dir, const std::wstring& stem)
{
    std::wstring base = backup_dir;
    while (!base.empty() && (base.back() == L'\\' || base.back() == L'/')) base.pop_back();
    std::wstring candidate = base + L"\\" + stem + L".reg";
    for (int i = 2; i < 10000 && file_or_dir_exists(candidate); ++i) {
        candidate = base + L"\\" + stem + L"_" + std::to_wstring(i) + L".reg";
    }
    return candidate;
}

} // namespace

std::wstring reg_backup_export_key(const std::wstring& key_path, const std::wstring& backup_dir,
                                   const std::wstring& file_stem, std::wstring& error)
{
    error.clear();
    if (backup_dir.empty()) {
        error = L"Empty backup directory";
        return L"";
    }
    if (key_path.empty()) {
        error = L"Empty registry key path";
        return L"";
    }
    if (!ensure_directory(backup_dir)) {
        error = L"Cannot create backup directory: " + backup_dir;
        return L"";
    }
    std::wstring file = unique_reg_path(backup_dir, sanitize_stem(file_stem));
    std::wstring args = L"export " + quote_arg(key_path) + L" " + quote_arg(file) + L" /y";
    if (!run_reg(args, error)) return L"";
    if (!file_or_dir_exists(file)) {
        error = L"reg.exe export did not write the backup file";
        return L"";
    }
    return file;
}

std::wstring reg_backup_export_value(const std::wstring& key_path, const std::wstring& value_name,
                                     const std::wstring& backup_dir, const std::wstring& file_stem,
                                     std::wstring& error)
{
    (void)value_name; // the whole parent key is exported
    return reg_backup_export_key(key_path, backup_dir, file_stem, error);
}

bool reg_backup_import_file(const std::wstring& reg_file, std::wstring& error)
{
    error.clear();
    if (reg_file.empty() || !file_or_dir_exists(reg_file)) {
        error = L"Backup file not found: " + reg_file;
        return false;
    }
    // Note: reg.exe import accepts only the file name (/s is not a valid switch
    // for reg.exe; it belongs to regedit). The exported file already carries the
    // full key paths, so a plain import restores the whole tree silently.
    return run_reg(L"import " + quote_arg(reg_file), error);
}
