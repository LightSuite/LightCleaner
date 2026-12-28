#include "update.h"

#include <windows.h>
#include <bcrypt.h>
#include <winhttp.h>

#include <algorithm>
#include <cstdio>
#include <string>
#include <vector>

#include "storage.h"
#include "util.h"

namespace {

constexpr DWORD kApiTimeoutMs = 15000;
constexpr size_t kMaxJsonBytes = 512 * 1024;

bool is_safe_asset_name(const std::wstring& name)
{
    if (name.empty() || name.size() > 200)
        return false;
    if (name == L"." || name == L"..")
        return false;
    for (wchar_t c : name) {
        if (c == L'\\' || c == L'/' || c == L':' || c == L'*' || c == L'?' || c == L'"' ||
            c == L'<' || c == L'>' || c == L'|' || c < 32)
            return false;
    }
    return true;
}

std::wstring winhttp_error_text(const wchar_t* what, DWORD err)
{
    return std::wstring(what) + L": " + format_win_error(err);
}

bool read_response(HINTERNET request, HANDLE out_file, size_t max_bytes, std::string& text,
                   std::wstring& error)
{
    text.clear();
    for (;;) {
        DWORD available = 0;
        if (!WinHttpQueryDataAvailable(request, &available)) {
            error = winhttp_error_text(L"Could not read the update response", GetLastError());
            return false;
        }
        if (available == 0)
            break;
        char buf[16384];
        DWORD to_read = std::min<DWORD>(available, static_cast<DWORD>(sizeof(buf)));
        DWORD read = 0;
        if (!WinHttpReadData(request, buf, to_read, &read)) {
            error = winhttp_error_text(L"Could not read the update response", GetLastError());
            return false;
        }
        if (read == 0)
            break;
        if (out_file) {
            DWORD wrote = 0;
            if (!WriteFile(out_file, buf, read, &wrote, nullptr) || wrote != read) {
                error = L"Could not write the update file.";
                return false;
            }
        } else {
            if (text.size() + read > max_bytes) {
                error = L"The update response is too large.";
                return false;
            }
            text.append(buf, read);
        }
    }
    return true;
}

bool http_get_impl(const std::wstring& url, bool to_file, const std::wstring& dest_path,
                   const std::wstring& extra_headers, size_t max_bytes, std::string& text,
                   std::wstring& error)
{
    error.clear();
    text.clear();
    if (url.rfind(L"https://", 0) != 0) {
        error = L"Refusing a non-HTTPS update URL.";
        return false;
    }
    if (lc_dev_mode()) {
        error = L"Disabled in DEV mode.";
        return false;
    }

    URL_COMPONENTS uc{};
    uc.dwStructSize = sizeof(uc);
    wchar_t host[256] = L"";
    wchar_t path[2048] = L"";
    wchar_t extra[1024] = L"";
    uc.lpszHostName = host;
    uc.dwHostNameLength = static_cast<DWORD>(std::size(host));
    uc.lpszUrlPath = path;
    uc.dwUrlPathLength = static_cast<DWORD>(std::size(path));
    uc.lpszExtraInfo = extra;
    uc.dwExtraInfoLength = static_cast<DWORD>(std::size(extra));
    if (!WinHttpCrackUrl(url.c_str(), static_cast<DWORD>(url.size()), 0, &uc) ||
        uc.nScheme != INTERNET_SCHEME_HTTPS) {
        error = L"Could not parse the update URL.";
        return false;
    }
    std::wstring target = path;
    if (uc.dwExtraInfoLength > 0)
        target += extra;

    HINTERNET session = WinHttpOpen(L"LightCleaner/1.0", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                                    WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!session) {
        session = WinHttpOpen(L"LightCleaner/1.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                              WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    }
    if (!session) {
        error = winhttp_error_text(L"Could not initialize HTTPS", GetLastError());
        return false;
    }
    WinHttpSetTimeouts(session, kApiTimeoutMs, kApiTimeoutMs, kApiTimeoutMs, kApiTimeoutMs);

    HINTERNET connect = WinHttpConnect(session, host, uc.nPort, 0);
    if (!connect) {
        error = winhttp_error_text(L"Could not connect for update", GetLastError());
        WinHttpCloseHandle(session);
        return false;
    }
    HINTERNET request = WinHttpOpenRequest(connect, L"GET", target.c_str(), nullptr,
                                           WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                           WINHTTP_FLAG_SECURE);
    if (!request) {
        error = winhttp_error_text(L"Could not create the update request", GetLastError());
        WinHttpCloseHandle(connect);
        WinHttpCloseHandle(session);
        return false;
    }
    DWORD redirect = WINHTTP_OPTION_REDIRECT_POLICY_DISALLOW_HTTPS_TO_HTTP;
    WinHttpSetOption(request, WINHTTP_OPTION_REDIRECT_POLICY, &redirect, sizeof(redirect));
    DWORD protocols = WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2;
#ifdef WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_3
    protocols |= WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_3;
#endif
    WinHttpSetOption(request, WINHTTP_OPTION_SECURE_PROTOCOLS, &protocols, sizeof(protocols));

    std::wstring headers = L"Accept: application/vnd.github+json\r\nX-GitHub-Api-Version: 2022-11-28\r\n";
    headers += extra_headers;
    bool ok = WinHttpSendRequest(request, headers.empty() ? WINHTTP_NO_ADDITIONAL_HEADERS : headers.c_str(),
                                 headers.empty() ? 0 : static_cast<DWORD>(headers.size()),
                                 WINHTTP_NO_REQUEST_DATA, 0, 0, 0) != FALSE &&
              WinHttpReceiveResponse(request, nullptr) != FALSE;
    if (!ok) {
        error = winhttp_error_text(L"Could not fetch the update", GetLastError());
    } else {
        DWORD status = 0;
        DWORD status_size = sizeof(status);
        if (!WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                                 WINHTTP_HEADER_NAME_BY_INDEX, &status, &status_size,
                                 WINHTTP_NO_HEADER_INDEX) ||
            status != 200) {
            error = L"The update server returned HTTP " + std::to_wstring(status) + L".";
            ok = false;
        } else if (to_file) {
            delete_path_any(dest_path);
            HANDLE file = CreateFileW(dest_path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                                      FILE_ATTRIBUTE_NORMAL, nullptr);
            if (file == INVALID_HANDLE_VALUE) {
                error = L"Could not create the update file.";
                ok = false;
            } else {
                ok = read_response(request, file, 0, text, error);
                CloseHandle(file);
                if (!ok)
                    delete_path_any(dest_path);
            }
        } else {
            ok = read_response(request, nullptr, max_bytes, text, error);
        }
    }
    WinHttpCloseHandle(request);
    WinHttpCloseHandle(connect);
    WinHttpCloseHandle(session);
    return ok;
}

bool http_get_text(const std::wstring& url, size_t max_bytes, std::wstring& out, std::wstring& error)
{
    std::string bytes;
    if (!http_get_impl(url, false, std::wstring(), std::wstring(), max_bytes, bytes, error))
        return false;
    if (bytes.empty()) {
        out.clear();
        return true;
    }
    int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, bytes.data(), static_cast<int>(bytes.size()),
                                nullptr, 0);
    if (n <= 0) {
        error = L"The update response is not valid UTF-8.";
        return false;
    }
    out.assign(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, bytes.data(), static_cast<int>(bytes.size()),
                        out.data(), n);
    return true;
}

bool http_get_file(const std::wstring& url, const std::wstring& dest, std::wstring& error)
{
    std::string ignored;
    return http_get_impl(url, true, dest, std::wstring(), 0, ignored, error);
}

bool file_sha256_hex(const std::wstring& path, std::wstring& out, std::wstring& error)
{
    out.clear();
    BCRYPT_ALG_HANDLE alg = nullptr;
    BCRYPT_HASH_HANDLE hash = nullptr;
    HANDLE file = INVALID_HANDLE_VALUE;
    bool ok = false;
    auto cleanup = [&]() {
        if (hash)
            BCryptDestroyHash(hash);
        if (alg)
            BCryptCloseAlgorithmProvider(alg, 0);
        if (file != INVALID_HANDLE_VALUE)
            CloseHandle(file);
    };
    if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) != 0 || !alg) {
        error = L"Could not initialize SHA-256.";
        cleanup();
        return false;
    }
    DWORD obj_len = 0;
    DWORD got = 0;
    if (BCryptGetProperty(alg, BCRYPT_OBJECT_LENGTH, reinterpret_cast<PUCHAR>(&obj_len), sizeof(obj_len),
                          &got, 0) != 0) {
        error = L"Could not initialize SHA-256.";
        cleanup();
        return false;
    }
    std::vector<UCHAR> obj(obj_len);
    if (BCryptCreateHash(alg, &hash, obj.data(), obj_len, nullptr, 0, 0) != 0 || !hash) {
        error = L"Could not initialize SHA-256.";
        cleanup();
        return false;
    }
    file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                       FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        error = L"Could not open the downloaded update.";
        cleanup();
        return false;
    }
    UCHAR buf[65536];
    for (;;) {
        DWORD read = 0;
        if (!ReadFile(file, buf, sizeof(buf), &read, nullptr)) {
            error = L"Could not read the downloaded update.";
            cleanup();
            return false;
        }
        if (read == 0)
            break;
        if (BCryptHashData(hash, buf, read, 0) != 0) {
            error = L"Could not hash the downloaded update.";
            cleanup();
            return false;
        }
    }
    UCHAR digest[32];
    if (BCryptFinishHash(hash, digest, sizeof(digest), 0) != 0) {
        error = L"Could not finish hashing the update.";
        cleanup();
        return false;
    }
    static const wchar_t kHex[] = L"0123456789abcdef";
    for (UCHAR b : digest) {
        out.push_back(kHex[b >> 4]);
        out.push_back(kHex[b & 0x0F]);
    }
    ok = true;
    cleanup();
    return ok;
}

std::wstring updates_dir()
{
    return storage_root() + L"\\updates";
}

} // namespace

bool update_check_latest(const std::wstring& current_version, UpdateCheckResult& out)
{
    out = UpdateCheckResult{};
    out.current_version = current_version;
    if (lc_dev_mode()) {
        out.error = L"Updates are disabled in DEV mode.";
        return false;
    }
    std::wstring json;
    if (!http_get_text(L"https://api.github.com/repos/LightSuite/LightCleaner/releases/latest",
                       kMaxJsonBytes, json, out.error))
        return false;
    const UpdateReleaseInfo rel =
        parse_latest_release_json(json, L"https://github.com/LightSuite/LightCleaner/releases/");
    if (!rel.valid) {
        out.error = L"Could not parse the latest release information.";
        return false;
    }
    const UpdateAsset* setup = pick_setup_asset(rel);
    if (!setup) {
        out.error = L"The latest release has no installer asset.";
        return false;
    }
    const UpdateAsset* checksum = find_checksum_asset(rel, *setup);
    out.latest_version = rel.tag;
    out.release_url = rel.html_url;
    out.setup_url = setup->url;
    out.checksum_url = checksum ? checksum->url : setup->url + L".sha256";
    out.asset_name = setup->name;
    out.update_available = compare_versions(rel.tag, current_version) > 0;
    out.ok = true;
    return true;
}

bool update_download_verified(const UpdateCheckResult& info, std::wstring& out_setup_path,
                              std::wstring& error)
{
    error.clear();
    out_setup_path.clear();
    if (lc_dev_mode()) {
        error = L"Updates are disabled in DEV mode.";
        return false;
    }
    if (info.setup_url.empty() || info.checksum_url.empty() ||
        !is_allowed_update_url(info.setup_url) || !is_allowed_update_url(info.checksum_url)) {
        error = L"The update download URLs are not trusted.";
        return false;
    }
    if (!is_safe_asset_name(info.asset_name)) {
        error = L"The release asset name is invalid.";
        return false;
    }
    const std::wstring dir = updates_dir();
    if (!ensure_directory(dir)) {
        error = L"Could not create the updates folder.";
        return false;
    }
    const std::wstring final_path = dir + L"\\" + info.asset_name;
    const std::wstring part_path = final_path + L".part";
    if (!http_get_file(info.setup_url, part_path, error))
        return false;
    if (!MoveFileExW(part_path.c_str(), final_path.c_str(), MOVEFILE_REPLACE_EXISTING)) {
        error = L"Could not finalize the downloaded update.";
        delete_path_any(part_path);
        return false;
    }
    std::wstring actual_hash;
    if (!file_sha256_hex(final_path, actual_hash, error)) {
        delete_path_any(final_path);
        return false;
    }
    std::wstring checksum_text;
    if (!http_get_text(info.checksum_url, 4096, checksum_text, error)) {
        delete_path_any(final_path);
        return false;
    }
    const std::wstring expected = extract_sha256_hex(checksum_text);
    if (expected.size() != 64) {
        delete_path_any(final_path);
        error = L"The update checksum file is invalid.";
        return false;
    }
    if (!sha256_equal_hex(actual_hash, expected)) {
        delete_path_any(final_path);
        error = L"The downloaded update failed SHA-256 verification.";
        return false;
    }
    out_setup_path = final_path;
    return true;
}

bool update_launch_installer(const std::wstring& setup_path, std::wstring& error)
{
    error.clear();
    if (lc_dev_mode()) {
        error = L"Updates are disabled in DEV mode.";
        return false;
    }
    if (!file_exists(setup_path)) {
        error = L"The downloaded installer is missing.";
        return false;
    }
    const std::wstring install_dir = exe_dir();
    const std::wstring cmd = L"\"" + setup_path + L"\" --unattended --dir \"" + install_dir + L"\"";
    std::vector<wchar_t> mutable_cmd(cmd.begin(), cmd.end());
    mutable_cmd.push_back(L'\0');
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(setup_path.c_str(), mutable_cmd.data(), nullptr, nullptr, FALSE, 0, nullptr,
                        install_dir.empty() ? nullptr : install_dir.c_str(), &si, &pi)) {
        error = L"Could not start the installer: " +
                format_win_error(GetLastError());
        return false;
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return true;
}
