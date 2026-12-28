#include "registry.h"
#include "util.h"

#include <algorithm>
#include <string>
#include <vector>

namespace {

bool iequals(const std::wstring& a, const wchar_t* b)
{
    return _wcsicmp(a.c_str(), b) == 0;
}

// HKCR is a merged view; the WOW64 flag is not used for it.
DWORD view_flag(HKEY hive)
{
    return (hive == HKEY_CLASSES_ROOT) ? 0 : KEY_WOW64_64KEY;
}

bool split_key(const std::wstring& path, HKEY& hive, std::wstring& subkey)
{
    HKEY h = nullptr;
    std::wstring sub;
    if (!reg_split_path(path, &h, &sub)) return false;
    hive = h;
    subkey = sub;
    return true;
}

LONG open_key_raw(HKEY hive, const std::wstring& subkey, DWORD access, DWORD extra,
                  HKEY& out)
{
    return RegOpenKeyExW(hive, subkey.empty() ? nullptr : subkey.c_str(), 0, access | extra, &out);
}

bool create_key_raw(HKEY hive, const std::wstring& subkey, DWORD access, HKEY& out)
{
    if (subkey.empty()) return false;
    return RegCreateKeyExW(hive, subkey.c_str(), 0, nullptr, REG_OPTION_NON_VOLATILE,
                           access | view_flag(hive), nullptr, &out, nullptr) == ERROR_SUCCESS;
}

const wchar_t* value_name_ptr(const std::wstring& name)
{
    return name.empty() ? L"" : name.c_str();
}

// Reads an enum name into `name`; returns false when there are no more entries.
bool enum_name_at(HKEY key, DWORD index, bool is_value, std::wstring& name, bool& fatal)
{
    DWORD cap = 260;
    for (;;) {
        if (cap > 65536) {
            fatal = true;
            return false;
        }
        std::wstring buf(cap, L'\0');
        DWORD len = cap;
        LONG r = is_value
                     ? RegEnumValueW(key, index, &buf[0], &len, nullptr, nullptr, nullptr, nullptr)
                     : RegEnumKeyExW(key, index, &buf[0], &len, nullptr, nullptr, nullptr, nullptr);
        if (r == ERROR_SUCCESS) {
            name.assign(buf.data(), len);
            return true;
        }
        if (r == ERROR_MORE_DATA) {
            cap *= 2;
            continue;
        }
        if (r != ERROR_NO_MORE_ITEMS) fatal = true;
        return false;
    }
}

void count_tree_rec(HKEY key, DWORD extra, size_t& keys, size_t& values, int depth)
{
    if (depth > 32) return;
    DWORD sub_count = 0;
    DWORD value_count = 0;
    if (RegQueryInfoKeyW(key, nullptr, nullptr, nullptr, &sub_count, nullptr, nullptr,
                         &value_count, nullptr, nullptr, nullptr, nullptr) == ERROR_SUCCESS) {
        values += value_count;
    }
    for (DWORD index = 0; index < sub_count; ++index) {
        std::wstring name;
        bool fatal = false;
        if (!enum_name_at(key, index, false, name, fatal)) break;
        ++keys;
        HKEY child = nullptr;
        if (RegOpenKeyExW(key, name.c_str(), 0, KEY_READ | extra, &child) == ERROR_SUCCESS) {
            count_tree_rec(child, extra, keys, values, depth + 1);
            RegCloseKey(child);
        }
    }
}

} // namespace

bool reg_split_path(const std::wstring& path, HKEY* hive_out, std::wstring* subkey_out)
{
    if (hive_out) *hive_out = nullptr;
    if (subkey_out) subkey_out->clear();

    std::wstring p = path;
    while (!p.empty() && (p.front() == L' ' || p.front() == L'\t')) p.erase(p.begin());
    while (!p.empty() && (p.back() == L' ' || p.back() == L'\t')) p.pop_back();
    if (p.empty()) return false;

    size_t sep = p.find(L'\\');
    std::wstring hive_name = (sep == std::wstring::npos) ? p : p.substr(0, sep);
    std::wstring sub = (sep == std::wstring::npos) ? L"" : p.substr(sep + 1);

    HKEY hive = nullptr;
    if (iequals(hive_name, L"HKCU") || iequals(hive_name, L"HKEY_CURRENT_USER")) {
        hive = HKEY_CURRENT_USER;
    } else if (iequals(hive_name, L"HKLM") || iequals(hive_name, L"HKEY_LOCAL_MACHINE")) {
        hive = HKEY_LOCAL_MACHINE;
    } else if (iequals(hive_name, L"HKCR") || iequals(hive_name, L"HKEY_CLASSES_ROOT")) {
        hive = HKEY_CLASSES_ROOT;
    } else if (iequals(hive_name, L"HKU") || iequals(hive_name, L"HKEY_USERS")) {
        hive = HKEY_USERS;
    } else if (iequals(hive_name, L"HKCC") || iequals(hive_name, L"HKEY_CURRENT_CONFIG")) {
        hive = HKEY_CURRENT_CONFIG;
    } else {
        return false;
    }

    while (!sub.empty() && sub.front() == L'\\') sub.erase(sub.begin());
    while (!sub.empty() && sub.back() == L'\\') sub.pop_back();

    if (hive_out) *hive_out = hive;
    if (subkey_out) *subkey_out = sub;
    return true;
}

bool reg_key_exists(const std::wstring& path)
{
    HKEY hive = nullptr;
    std::wstring sub;
    if (!split_key(path, hive, sub)) return false;
    HKEY key = nullptr;
    if (open_key_raw(hive, sub, KEY_READ, view_flag(hive), key) != ERROR_SUCCESS) return false;
    RegCloseKey(key);
    return true;
}

bool reg_value_exists(const std::wstring& key_path, const std::wstring& value_name)
{
    HKEY hive = nullptr;
    std::wstring sub;
    if (!split_key(key_path, hive, sub)) return false;
    HKEY key = nullptr;
    if (open_key_raw(hive, sub, KEY_READ, view_flag(hive), key) != ERROR_SUCCESS) return false;
    LONG r = RegQueryValueExW(key, value_name_ptr(value_name), nullptr, nullptr, nullptr, nullptr);
    RegCloseKey(key);
    return r == ERROR_SUCCESS;
}

RegKeyInfo reg_inspect_key(const std::wstring& path)
{
    RegKeyInfo info;
    HKEY hive = nullptr;
    std::wstring sub;
    if (!reg_split_path(path, &hive, &sub)) return info;
    info.requires_admin = (hive == HKEY_LOCAL_MACHINE) && !is_user_elevated();

    HKEY key = nullptr;
    if (open_key_raw(hive, sub, KEY_READ, view_flag(hive), key) != ERROR_SUCCESS) return info;
    info.exists = true;

    DWORD sub_count = 0;
    DWORD value_count = 0;
    if (RegQueryInfoKeyW(key, nullptr, nullptr, nullptr, &sub_count, nullptr, nullptr,
                         &value_count, nullptr, nullptr, nullptr, nullptr) == ERROR_SUCCESS) {
        info.subkey_count = sub_count;
        for (DWORD index = 0; index < value_count; ++index) {
            std::wstring name;
            bool fatal = false;
            if (!enum_name_at(key, index, true, name, fatal)) break;
            RegValueInfo vi;
            vi.name = name;
            DWORD type = 0;
            DWORD cb = 0;
            if (RegQueryValueExW(key, value_name_ptr(name), nullptr, &type, nullptr, &cb) ==
                ERROR_SUCCESS) {
                vi.size = cb;
            }
            info.values.push_back(vi);
        }
    }
    RegCloseKey(key);
    return info;
}

bool reg_read_string(const std::wstring& key_path, const std::wstring& value_name, std::wstring& out)
{
    out.clear();
    HKEY hive = nullptr;
    std::wstring sub;
    if (!split_key(key_path, hive, sub)) return false;
    HKEY key = nullptr;
    if (open_key_raw(hive, sub, KEY_READ, view_flag(hive), key) != ERROR_SUCCESS) return false;

    const wchar_t* vname = value_name_ptr(value_name);
    DWORD type = 0;
    DWORD cb = 0;
    LONG r = RegQueryValueExW(key, vname, nullptr, &type, nullptr, &cb);
    if (r != ERROR_SUCCESS || (type != REG_SZ && type != REG_EXPAND_SZ)) {
        RegCloseKey(key);
        return false;
    }
    if (cb == 0) {
        RegCloseKey(key);
        return true;
    }
    if (cb > 0x40000000) {
        RegCloseKey(key);
        return false;
    }
    std::vector<wchar_t> buf(cb / sizeof(wchar_t) + 2, L'\0');
    DWORD got = cb;
    r = RegQueryValueExW(key, vname, nullptr, &type, reinterpret_cast<LPBYTE>(buf.data()), &got);
    RegCloseKey(key);
    if (r != ERROR_SUCCESS) return false;
    size_t max_chars = std::min<size_t>(buf.size(), got / sizeof(wchar_t));
    size_t len = 0;
    while (len < max_chars && buf[len] != L'\0') ++len;
    out.assign(buf.data(), len);
    return true;
}

bool reg_read_dword(const std::wstring& key_path, const std::wstring& value_name, DWORD& out)
{
    HKEY hive = nullptr;
    std::wstring sub;
    if (!split_key(key_path, hive, sub)) return false;
    HKEY key = nullptr;
    if (open_key_raw(hive, sub, KEY_READ, view_flag(hive), key) != ERROR_SUCCESS) return false;
    const wchar_t* vname = value_name_ptr(value_name);
    DWORD type = 0;
    DWORD cb = 0;
    LONG r = RegQueryValueExW(key, vname, nullptr, &type, nullptr, &cb);
    if (r != ERROR_SUCCESS || type != REG_DWORD || cb != sizeof(DWORD)) {
        RegCloseKey(key);
        return false;
    }
    DWORD value = 0;
    cb = sizeof(value);
    r = RegQueryValueExW(key, vname, nullptr, &type, reinterpret_cast<LPBYTE>(&value), &cb);
    RegCloseKey(key);
    if (r != ERROR_SUCCESS) return false;
    out = value;
    return true;
}

bool reg_read_binary(const std::wstring& key_path, const std::wstring& value_name,
                     std::vector<unsigned char>& out)
{
    out.clear();
    HKEY hive = nullptr;
    std::wstring sub;
    if (!split_key(key_path, hive, sub)) return false;
    HKEY key = nullptr;
    if (open_key_raw(hive, sub, KEY_READ, view_flag(hive), key) != ERROR_SUCCESS) return false;
    const wchar_t* vname = value_name_ptr(value_name);
    DWORD type = 0;
    DWORD cb = 0;
    LONG r = RegQueryValueExW(key, vname, nullptr, &type, nullptr, &cb);
    if (r != ERROR_SUCCESS || type != REG_BINARY) {
        RegCloseKey(key);
        return false;
    }
    if (cb == 0) {
        RegCloseKey(key);
        return true;
    }
    if (cb > 0x40000000) {
        RegCloseKey(key);
        return false;
    }
    out.resize(cb);
    DWORD got = cb;
    r = RegQueryValueExW(key, vname, nullptr, &type, out.data(), &got);
    RegCloseKey(key);
    if (r != ERROR_SUCCESS) {
        out.clear();
        return false;
    }
    out.resize(std::min<size_t>(out.size(), got));
    return true;
}

bool reg_write_string(const std::wstring& key_path, const std::wstring& value_name,
                      const std::wstring& value)
{
    HKEY hive = nullptr;
    std::wstring sub;
    if (!split_key(key_path, hive, sub)) return false;
    HKEY key = nullptr;
    if (!create_key_raw(hive, sub, KEY_SET_VALUE | KEY_QUERY_VALUE, key)) return false;
    if (value.size() > 0x0FFFFFFFULL) {
        RegCloseKey(key);
        return false;
    }
    DWORD bytes = static_cast<DWORD>((value.size() + 1) * sizeof(wchar_t));
    LONG r = RegSetValueExW(key, value_name_ptr(value_name), 0, REG_SZ,
                            reinterpret_cast<const BYTE*>(value.c_str()), bytes);
    RegCloseKey(key);
    return r == ERROR_SUCCESS;
}

bool reg_write_binary(const std::wstring& key_path, const std::wstring& value_name,
                      const std::vector<unsigned char>& data)
{
    if (data.size() > 0x7FFFFFFFULL) return false;
    HKEY hive = nullptr;
    std::wstring sub;
    if (!split_key(key_path, hive, sub)) return false;
    HKEY key = nullptr;
    if (!create_key_raw(hive, sub, KEY_SET_VALUE | KEY_QUERY_VALUE, key)) return false;
    static const unsigned char empty = 0;
    const void* ptr = data.empty() ? static_cast<const void*>(&empty) : data.data();
    LONG r = RegSetValueExW(key, value_name_ptr(value_name), 0, REG_BINARY,
                            static_cast<const BYTE*>(ptr), static_cast<DWORD>(data.size()));
    RegCloseKey(key);
    return r == ERROR_SUCCESS;
}

bool reg_write_dword(const std::wstring& key_path, const std::wstring& value_name, DWORD value)
{
    HKEY hive = nullptr;
    std::wstring sub;
    if (!split_key(key_path, hive, sub)) return false;
    HKEY key = nullptr;
    if (!create_key_raw(hive, sub, KEY_SET_VALUE | KEY_QUERY_VALUE, key)) return false;
    LONG r = RegSetValueExW(key, value_name_ptr(value_name), 0, REG_DWORD,
                            reinterpret_cast<const BYTE*>(&value), sizeof(value));
    RegCloseKey(key);
    return r == ERROR_SUCCESS;
}

bool reg_delete_value(const std::wstring& key_path, const std::wstring& value_name)
{
    HKEY hive = nullptr;
    std::wstring sub;
    if (!split_key(key_path, hive, sub)) return false;
    if (sub.empty()) return false;
    HKEY key = nullptr;
    if (open_key_raw(hive, sub, KEY_SET_VALUE, view_flag(hive), key) != ERROR_SUCCESS) return false;
    LONG r = RegDeleteValueW(key, value_name_ptr(value_name));
    RegCloseKey(key);
    return r == ERROR_SUCCESS;
}

bool reg_delete_key_tree(const std::wstring& key_path)
{
    HKEY hive = nullptr;
    std::wstring sub;
    if (!split_key(key_path, hive, sub)) return false;
    if (sub.empty()) return false;
    LONG r = RegDeleteTreeW(hive, sub.c_str());
    if (r == ERROR_SUCCESS) return true;
    return r == ERROR_FILE_NOT_FOUND || r == ERROR_PATH_NOT_FOUND;
}

bool reg_read_raw(const std::wstring& key_path, const std::wstring& value_name, DWORD& type_out,
                  std::vector<unsigned char>& data_out, bool& exists_out)
{
    type_out = 0;
    data_out.clear();
    exists_out = false;
    HKEY hive = nullptr;
    std::wstring sub;
    if (!split_key(key_path, hive, sub))
        return false;
    HKEY key = nullptr;
    if (open_key_raw(hive, sub, KEY_READ, view_flag(hive), key) != ERROR_SUCCESS)
        return true; // missing key == value absent
    DWORD type = 0;
    DWORD cb = 0;
    LONG r = RegQueryValueExW(key, value_name_ptr(value_name), nullptr, &type, nullptr, &cb);
    if (r == ERROR_FILE_NOT_FOUND) {
        RegCloseKey(key);
        return true;
    }
    if (r != ERROR_SUCCESS || cb > 64u * 1024u * 1024u) {
        RegCloseKey(key);
        return r == ERROR_SUCCESS ? false : true;
    }
    if (cb > 0) {
        data_out.resize(cb);
        DWORD got = cb;
        r = RegQueryValueExW(key, value_name_ptr(value_name), nullptr, &type, data_out.data(), &got);
        if (r != ERROR_SUCCESS) {
            data_out.clear();
            RegCloseKey(key);
            return false;
        }
        if (got < data_out.size())
            data_out.resize(got);
    }
    type_out = type;
    exists_out = true;
    RegCloseKey(key);
    return true;
}

bool reg_write_raw(const std::wstring& key_path, const std::wstring& value_name, DWORD type,
                   const std::vector<unsigned char>& data)
{
    if (data.size() > 0x7FFFFFFFULL)
        return false;
    HKEY hive = nullptr;
    std::wstring sub;
    if (!split_key(key_path, hive, sub))
        return false;
    HKEY key = nullptr;
    if (!create_key_raw(hive, sub, KEY_SET_VALUE | KEY_QUERY_VALUE, key))
        return false;
    static const unsigned char empty = 0;
    const void* ptr = data.empty() ? static_cast<const void*>(&empty) : data.data();
    LONG r = RegSetValueExW(key, value_name_ptr(value_name), 0, type,
                            static_cast<const BYTE*>(ptr), static_cast<DWORD>(data.size()));
    RegCloseKey(key);
    return r == ERROR_SUCCESS;
}

bool reg_delete_key_if_empty(const std::wstring& key_path)
{
    HKEY hive = nullptr;
    std::wstring sub;
    if (!split_key(key_path, hive, sub))
        return false;
    if (sub.empty())
        return false;
    HKEY key = nullptr;
    if (open_key_raw(hive, sub, KEY_READ | KEY_WRITE, view_flag(hive), key) != ERROR_SUCCESS)
        return true; // already gone
    DWORD sub_count = 0;
    DWORD value_count = 0;
    LONG info = RegQueryInfoKeyW(key, nullptr, nullptr, nullptr, &sub_count, nullptr, nullptr,
                                 &value_count, nullptr, nullptr, nullptr, nullptr);
    RegCloseKey(key);
    if (info != ERROR_SUCCESS || sub_count != 0 || value_count != 0)
        return true;
    LONG r = (hive == HKEY_CLASSES_ROOT)
                 ? RegDeleteKeyW(hive, sub.c_str())
                 : RegDeleteKeyExW(hive, sub.c_str(), KEY_WOW64_64KEY, 0);
    return r == ERROR_SUCCESS || r == ERROR_FILE_NOT_FOUND || r == ERROR_PATH_NOT_FOUND;
}

bool reg_enum_subkeys(const std::wstring& key_path, std::vector<std::wstring>& names)
{
    names.clear();
    HKEY hive = nullptr;
    std::wstring sub;
    if (!split_key(key_path, hive, sub)) return false;
    HKEY key = nullptr;
    if (open_key_raw(hive, sub, KEY_READ, view_flag(hive), key) != ERROR_SUCCESS) return false;
    for (DWORD index = 0;; ++index) {
        std::wstring name;
        bool fatal = false;
        if (!enum_name_at(key, index, false, name, fatal)) break;
        names.push_back(name);
    }
    RegCloseKey(key);
    return true;
}

bool reg_enum_values(const std::wstring& key_path, std::vector<std::wstring>& names)
{
    names.clear();
    HKEY hive = nullptr;
    std::wstring sub;
    if (!split_key(key_path, hive, sub)) return false;
    HKEY key = nullptr;
    if (open_key_raw(hive, sub, KEY_READ, view_flag(hive), key) != ERROR_SUCCESS) return false;
    for (DWORD index = 0;; ++index) {
        std::wstring name;
        bool fatal = false;
        if (!enum_name_at(key, index, true, name, fatal)) break;
        names.push_back(name);
    }
    RegCloseKey(key);
    return true;
}

void reg_count_tree(const std::wstring& key_path, size_t& keys, size_t& values)
{
    keys = 0;
    values = 0;
    HKEY hive = nullptr;
    std::wstring sub;
    if (!split_key(key_path, hive, sub)) return;
    HKEY key = nullptr;
    if (open_key_raw(hive, sub, KEY_READ, view_flag(hive), key) != ERROR_SUCCESS) return;
    count_tree_rec(key, view_flag(hive), keys, values, 0);
    RegCloseKey(key);
}

std::wstring reg_display_path(const std::wstring& path)
{
    return path;
}
