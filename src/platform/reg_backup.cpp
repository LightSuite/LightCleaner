#include "reg_backup.h"

#include "registry.h"
#include "storage.h"
#include "util.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <string>
#include <vector>

// Native registry backup/restore: writes and parses .reg (Registry Editor 5.00)
// text directly through the Win32 registry API. No child process is spawned.
namespace {

DWORD reg_view_flag(HKEY hive)
{
    return hive == HKEY_CLASSES_ROOT ? 0 : KEY_WOW64_64KEY;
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

const wchar_t* hive_name(HKEY hive)
{
    if (hive == HKEY_CURRENT_USER) return L"HKEY_CURRENT_USER";
    if (hive == HKEY_LOCAL_MACHINE) return L"HKEY_LOCAL_MACHINE";
    if (hive == HKEY_CLASSES_ROOT) return L"HKEY_CLASSES_ROOT";
    if (hive == HKEY_USERS) return L"HKEY_USERS";
    if (hive == HKEY_CURRENT_CONFIG) return L"HKEY_CURRENT_CONFIG";
    return L"HKEY_LOCAL_MACHINE";
}

std::wstring display_path(HKEY hive, const std::wstring& sub)
{
    std::wstring out = hive_name(hive);
    if (!sub.empty()) {
        out += L"\\";
        out += sub;
    }
    return out;
}

void append_escaped(std::wstring& out, const std::wstring& text)
{
    for (wchar_t ch : text) {
        switch (ch) {
        case L'\\': out += L"\\\\"; break;
        case L'"': out += L"\\\""; break;
        case L'\n': out += L"\\n"; break;
        case L'\r': out += L"\\r"; break;
        case L'\t': out += L"\\t"; break;
        default: out.push_back(ch); break;
        }
    }
}

void append_hex_bytes(std::wstring& out, const unsigned char* data, size_t size)
{
    static const wchar_t digits[] = L"0123456789abcdef";
    for (size_t i = 0; i < size; ++i) {
        if (i != 0) out.push_back(L',');
        if (i != 0 && (i % 60) == 0) out += L"\\\r\n  ";
        out.push_back(digits[(data[i] >> 4) & 0xF]);
        out.push_back(digits[data[i] & 0xF]);
    }
}

void append_value(std::wstring& out, const std::wstring& name, DWORD type,
                  const std::vector<unsigned char>& data)
{
    if (name.empty())
        out += L"@=";
    else {
        out += L"\"";
        append_escaped(out, name);
        out += L"\"=";
    }
    if (type == REG_SZ && data.size() >= sizeof(wchar_t)) {
        std::wstring text;
        const size_t chars = data.size() / sizeof(wchar_t);
        for (size_t i = 0; i < chars; ++i) {
            wchar_t ch = 0;
            memcpy(&ch, data.data() + i * sizeof(wchar_t), sizeof(ch));
            if (ch == L'\0') break;
            text.push_back(ch);
        }
        out += L"\"";
        append_escaped(out, text);
        out += L"\"\r\n";
        return;
    }
    if (type == REG_DWORD && data.size() == 4) {
        wchar_t buf[32];
        swprintf(buf, std::size(buf), L"dword:%08x", static_cast<unsigned long>(data[0]) |
                 (static_cast<unsigned long>(data[1]) << 8) |
                 (static_cast<unsigned long>(data[2]) << 16) |
                 (static_cast<unsigned long>(data[3]) << 24));
        out += buf;
        out += L"\r\n";
        return;
    }
    wchar_t prefix[32];
    swprintf(prefix, std::size(prefix), L"hex(%lx):", static_cast<unsigned long>(type));
    out += prefix;
    append_hex_bytes(out, data.data(), data.size());
    out += L"\r\n";
}

bool export_key_rec(HKEY hive, const std::wstring& sub, std::wstring& out,
                    std::wstring& error, int depth)
{
    if (depth > 64) {
        error = L"Registry key nesting too deep";
        return false;
    }
    HKEY key = nullptr;
    const LONG open_rc = RegOpenKeyExW(hive, sub.empty() ? nullptr : sub.c_str(), 0,
                                       KEY_READ | reg_view_flag(hive), &key);
    if (open_rc != ERROR_SUCCESS) {
        error = L"Cannot open registry key " + display_path(hive, sub) + L": " +
                format_win_error(static_cast<DWORD>(open_rc));
        return false;
    }
    out += L"[";
    out += display_path(hive, sub);
    out += L"]\r\n";

    DWORD sub_count = 0;
    DWORD value_count = 0;
    DWORD max_name = 0;
    DWORD max_data = 0;
    RegQueryInfoKeyW(key, nullptr, nullptr, nullptr, &sub_count, nullptr, nullptr, &value_count,
                     &max_name, &max_data, nullptr, nullptr);

    for (DWORD index = 0; index < value_count; ++index) {
        std::vector<wchar_t> name_buf(static_cast<size_t>(max_name) + 4);
        DWORD name_len = static_cast<DWORD>(name_buf.size());
        std::vector<unsigned char> data_buf(static_cast<size_t>(max_data) + 4);
        DWORD data_size = static_cast<DWORD>(data_buf.size());
        DWORD type = 0;
        LONG rc = RegEnumValueW(key, index, name_buf.data(), &name_len, nullptr, &type,
                                data_buf.data(), &data_size);
        if (rc == ERROR_MORE_DATA) {
            name_buf.resize(static_cast<size_t>(name_len) + 2);
            data_buf.resize(static_cast<size_t>(data_size) + 2);
            name_len = static_cast<DWORD>(name_buf.size());
            data_size = static_cast<DWORD>(data_buf.size());
            rc = RegEnumValueW(key, index, name_buf.data(), &name_len, nullptr, &type,
                               data_buf.data(), &data_size);
        }
        if (rc != ERROR_SUCCESS) {
            RegCloseKey(key);
            error = L"Cannot read registry value: " + format_win_error(static_cast<DWORD>(rc));
            return false;
        }
        data_buf.resize(data_size);
        append_value(out, std::wstring(name_buf.data(), name_len), type, data_buf);
    }
    out += L"\r\n";

    for (DWORD index = 0; index < sub_count; ++index) {
        DWORD cap = 260;
        std::wstring child;
        for (;;) {
            std::vector<wchar_t> buf(cap);
            DWORD len = cap;
            const LONG rc = RegEnumKeyExW(key, index, buf.data(), &len, nullptr, nullptr, nullptr,
                                          nullptr);
            if (rc == ERROR_SUCCESS) {
                child.assign(buf.data(), len);
                break;
            }
            if (rc == ERROR_MORE_DATA && cap < 65536) {
                cap *= 2;
                continue;
            }
            child.clear();
            break;
        }
        if (child.empty()) continue;
        const std::wstring child_sub = sub.empty() ? child : (sub + L"\\" + child);
        if (!export_key_rec(hive, child_sub, out, error, depth + 1)) {
            RegCloseKey(key);
            return false;
        }
    }
    RegCloseKey(key);
    return true;
}

bool write_utf16le_file(const std::wstring& path, const std::wstring& text, std::wstring& error)
{
    HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        error = L"Cannot create " + path + L": " + format_win_error(GetLastError());
        return false;
    }
    const unsigned char bom[2] = { 0xFF, 0xFE };
    DWORD written = 0;
    bool ok = WriteFile(h, bom, 2, &written, nullptr) && written == 2;
    std::vector<unsigned char> bytes(text.size() * sizeof(wchar_t));
    for (size_t i = 0; i < text.size(); ++i) {
        const unsigned short ch = static_cast<unsigned short>(text[i]);
        bytes[i * 2] = static_cast<unsigned char>(ch & 0xFF);
        bytes[i * 2 + 1] = static_cast<unsigned char>((ch >> 8) & 0xFF);
    }
    size_t done = 0;
    while (ok && done < bytes.size()) {
        const DWORD chunk = static_cast<DWORD>(std::min<size_t>(bytes.size() - done, 1u << 20));
        if (!WriteFile(h, bytes.data() + done, chunk, &written, nullptr) || written != chunk) {
            ok = false;
            break;
        }
        done += chunk;
    }
    CloseHandle(h);
    if (!ok) {
        DeleteFileW(path.c_str());
        error = L"Could not write the registry backup file.";
    }
    return ok;
}

// ---------------------------------------------------------------- import ----

std::wstring trim_ws_local(const std::wstring& s)
{
    size_t a = 0, b = s.size();
    while (a < b && (s[a] == L' ' || s[a] == L'\t' || s[a] == L'\r' || s[a] == L'\n')) ++a;
    while (b > a && (s[b - 1] == L' ' || s[b - 1] == L'\t' || s[b - 1] == L'\r' ||
                     s[b - 1] == L'\n'))
        --b;
    return s.substr(a, b - a);
}

bool parse_quoted(const std::wstring& s, size_t& pos, std::wstring& out)
{
    if (pos >= s.size() || s[pos] != L'"') return false;
    ++pos;
    out.clear();
    while (pos < s.size()) {
        wchar_t ch = s[pos++];
        if (ch == L'"') return true;
        if (ch == L'\\' && pos < s.size()) {
            const wchar_t esc = s[pos++];
            switch (esc) {
            case L'\\': out.push_back(L'\\'); break;
            case L'"': out.push_back(L'"'); break;
            case L'n': out.push_back(L'\n'); break;
            case L'r': out.push_back(L'\r'); break;
            case L't': out.push_back(L'\t'); break;
            case L'0': out.push_back(L'\0'); break;
            default: out.push_back(esc); break;
            }
        } else {
            out.push_back(ch);
        }
    }
    return false;
}

int hex_digit(wchar_t ch)
{
    if (ch >= L'0' && ch <= L'9') return ch - L'0';
    if (ch >= L'a' && ch <= L'f') return ch - L'a' + 10;
    if (ch >= L'A' && ch <= L'F') return ch - L'A' + 10;
    return -1;
}

bool parse_hex_bytes(const std::wstring& text, std::vector<unsigned char>& out)
{
    out.clear();
    int high = -1;
    for (wchar_t ch : text) {
        if (ch == L' ' || ch == L'\t' || ch == L',' || ch == L'\\' || ch == L'\r' || ch == L'\n')
            continue;
        const int d = hex_digit(ch);
        if (d < 0) return false;
        if (high < 0) {
            high = d;
        } else {
            out.push_back(static_cast<unsigned char>((high << 4) | d));
            high = -1;
        }
    }
    return high < 0;
}

bool set_import_value(HKEY key, const std::wstring& name, DWORD type,
                      const std::vector<unsigned char>& data)
{
    return RegSetValueExW(key, name.c_str(), 0, type, data.empty() ? nullptr : data.data(),
                          static_cast<DWORD>(data.size())) == ERROR_SUCCESS;
}

bool import_line_value(HKEY key, const std::wstring& line, std::wstring& error)
{
    size_t eq = std::wstring::npos;
    bool in_quotes = false;
    for (size_t i = 0; i < line.size(); ++i) {
        const wchar_t ch = line[i];
        if (in_quotes && ch == L'\\' && i + 1 < line.size()) {
            ++i;
            continue;
        }
        if (ch == L'"') in_quotes = !in_quotes;
        else if (ch == L'=' && !in_quotes) {
            eq = i;
            break;
        }
    }
    if (eq == std::wstring::npos) return true; // ignore unknown lines
    const std::wstring left = trim_ws_local(line.substr(0, eq));
    const std::wstring right = trim_ws_local(line.substr(eq + 1));
    std::wstring name;
    if (left == L"@") {
        name.clear();
    } else if (!left.empty() && left[0] == L'"') {
        size_t pos = 0;
        if (!parse_quoted(left, pos, name)) return true;
    } else {
        return true;
    }
    if (right.empty()) return true;
    if (right[0] == L'"') {
        size_t pos = 0;
        std::wstring value;
        if (!parse_quoted(right, pos, value)) {
            error = L"Malformed string value in backup file";
            return false;
        }
        std::vector<unsigned char> bytes((value.size() + 1) * sizeof(wchar_t), 0);
        if (!value.empty())
            memcpy(bytes.data(), value.data(), value.size() * sizeof(wchar_t));
        if (!set_import_value(key, name, REG_SZ, bytes)) {
            error = L"Could not restore a registry string value";
            return false;
        }
        return true;
    }
    if (right.rfind(L"dword:", 0) == 0) {
        const std::wstring hex = right.substr(6);
        unsigned long value = 0;
        size_t digits = 0;
        for (wchar_t ch : hex) {
            const int d = hex_digit(ch);
            if (d < 0) break;
            value = (value << 4) | static_cast<unsigned long>(d);
            ++digits;
        }
        if (digits == 0) return true;
        std::vector<unsigned char> bytes(4);
        bytes[0] = static_cast<unsigned char>(value & 0xFF);
        bytes[1] = static_cast<unsigned char>((value >> 8) & 0xFF);
        bytes[2] = static_cast<unsigned char>((value >> 16) & 0xFF);
        bytes[3] = static_cast<unsigned char>((value >> 24) & 0xFF);
        if (!set_import_value(key, name, REG_DWORD, bytes)) {
            error = L"Could not restore a registry DWORD value";
            return false;
        }
        return true;
    }
    if (right.rfind(L"hex(", 0) == 0) {
        const size_t close = right.find(L')', 4);
        if (close == std::wstring::npos || close + 1 >= right.size() || right[close + 1] != L':') {
            error = L"Malformed hex value in backup file";
            return false;
        }
        unsigned long type = 0;
        for (size_t i = 4; i < close; ++i) {
            const int d = hex_digit(right[i]);
            if (d < 0) break;
            type = (type << 4) | static_cast<unsigned long>(d);
        }
        std::vector<unsigned char> bytes;
        if (!parse_hex_bytes(right.substr(close + 2), bytes)) {
            error = L"Malformed hex data in backup file";
            return false;
        }
        if (!set_import_value(key, name, static_cast<DWORD>(type), bytes)) {
            error = L"Could not restore a registry value";
            return false;
        }
    }
    return true;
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
    HKEY hive = nullptr;
    std::wstring sub;
    if (!reg_split_path(key_path, &hive, &sub)) {
        error = L"Unsupported registry key path: " + key_path;
        return L"";
    }
    if (!ensure_directory(backup_dir)) {
        error = L"Cannot create backup directory: " + backup_dir;
        return L"";
    }
    std::wstring content = L"Windows Registry Editor Version 5.00\r\n\r\n";
    if (!export_key_rec(hive, sub, content, error, 0)) return L"";
    const std::wstring file = unique_reg_path(backup_dir, sanitize_stem(file_stem));
    if (!write_utf16le_file(file, content, error)) return L"";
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
    std::wstring text;
    if (!read_text_file(reg_file, text)) {
        error = L"Cannot read backup file: " + reg_file;
        return false;
    }
    std::vector<std::wstring> raw_lines;
    size_t start = 0;
    while (start <= text.size()) {
        size_t end = start;
        while (end < text.size() && text[end] != L'\r' && text[end] != L'\n') ++end;
        raw_lines.push_back(text.substr(start, end - start));
        if (end >= text.size()) break;
        if (text[end] == L'\r' && end + 1 < text.size() && text[end + 1] == L'\n') end += 2;
        else end += 1;
        start = end;
    }
    std::vector<std::wstring> lines;
    for (const std::wstring& raw : raw_lines) {
        if (!lines.empty() && !lines.back().empty() && lines.back().back() == L'\\') {
            lines.back().pop_back();
            lines.back() += trim_ws_local(raw);
        } else {
            lines.push_back(raw);
        }
    }

    HKEY current = nullptr;
    bool owns_current = false;
    auto close_current = [&]() {
        if (current && owns_current) RegCloseKey(current);
        current = nullptr;
        owns_current = false;
    };
    bool ok = true;
    for (const std::wstring& raw : lines) {
        const std::wstring line = trim_ws_local(raw);
        if (line.empty() || line[0] == L';') continue;
        if (line.rfind(L"Windows Registry Editor", 0) == 0) continue;
        if (line[0] == L'[' && line.back() == L']') {
            close_current();
            std::wstring path = line.substr(1, line.size() - 2);
            if (!path.empty() && path[0] == L'-') {
                reg_delete_key_tree(path.substr(1));
                continue;
            }
            HKEY hive = nullptr;
            std::wstring sub;
            if (!reg_split_path(path, &hive, &sub)) {
                error = L"Unsupported key path in backup file: " + path;
                ok = false;
                break;
            }
            if (sub.empty()) {
                current = hive;
                owns_current = false;
                continue;
            }
            if (RegCreateKeyExW(hive, sub.c_str(), 0, nullptr, REG_OPTION_NON_VOLATILE,
                                KEY_SET_VALUE | reg_view_flag(hive), nullptr, &current,
                                nullptr) != ERROR_SUCCESS) {
                error = L"Cannot restore registry key: " + path;
                ok = false;
                break;
            }
            owns_current = true;
            continue;
        }
        if (!current) continue;
        if (!import_line_value(current, line, error)) {
            ok = false;
            break;
        }
    }
    close_current();
    return ok;
}
