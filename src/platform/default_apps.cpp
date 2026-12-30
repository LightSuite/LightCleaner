#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "default_apps.h"

#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shlwapi.h>

#include <algorithm>
#include <cwchar>
#include <iterator>
#include <map>
#include <mutex>
#include <set>

#include "../core/shell_entries.h"
#include "assoc_hash.h"
#include "storage.h"
#include "util.h"

namespace {

const wchar_t* const kFileExtsRoot =
    L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\FileExts\\";
const wchar_t* const kUrlRoot =
    L"Software\\Microsoft\\Windows\\Shell\\Associations\\UrlAssociations\\";

std::wstring join_path(const std::wstring& a, const std::wstring& b)
{
    if (a.empty())
        return b;
    if (a.back() == L'\\')
        return a + b;
    return a + L"\\" + b;
}

std::wstring strip_quotes(std::wstring s)
{
    while (!s.empty() && (s.front() == L' ' || s.front() == L'"'))
        s.erase(s.begin());
    while (!s.empty() && (s.back() == L' ' || s.back() == L'"'))
        s.pop_back();
    return s;
}

// Resolves Windows indirect display strings ("@C:\...\x.exe,-4",
// "@{Package?ms-resource://...}") to the user-facing text. Plain strings are
// returned trimmed; unresolved indirect strings return empty so callers fall
// back to a real file name instead of showing the raw resource token.
std::wstring resolve_display_string(const std::wstring& raw)
{
    std::wstring s = raw;
    while (!s.empty() && (s.front() == L' ' || s.front() == L'\t'))
        s.erase(s.begin());
    while (!s.empty() && (s.back() == L' ' || s.back() == L'\t'))
        s.pop_back();
    if (s.empty())
        return {};
    if (s.front() != L'@')
        return s;
    wchar_t buf[1024] = L"";
    if (SUCCEEDED(SHLoadIndirectString(s.c_str(), buf, static_cast<UINT>(std::size(buf)), nullptr))) {
        std::wstring out = buf;
        while (!out.empty() && (out.front() == L' ' || out.front() == L'\t'))
            out.erase(out.begin());
        while (!out.empty() && (out.back() == L' ' || out.back() == L'\t'))
            out.pop_back();
        if (!out.empty() && out.front() != L'@')
            return out;
    }
    return {};
}

std::wstring expand_env(const std::wstring& value)
{
    if (value.find(L'%') == std::wstring::npos)
        return value;
    wchar_t expanded[4096] = L"";
    const DWORD n =
        ExpandEnvironmentStringsW(value.c_str(), expanded, static_cast<DWORD>(std::size(expanded)));
    if (n > 0 && n <= std::size(expanded))
        return expanded;
    return value;
}

bool reg_key_exists(HKEY root, const std::wstring& sub)
{
    HKEY key = nullptr;
    if (RegOpenKeyExW(root, sub.c_str(), 0, KEY_READ, &key) != ERROR_SUCCESS)
        return false;
    RegCloseKey(key);
    return true;
}

bool reg_get_sz(HKEY root, const std::wstring& sub, const wchar_t* name, std::wstring& out,
                bool expand = false)
{
    out.clear();
    HKEY key = nullptr;
    if (RegOpenKeyExW(root, sub.c_str(), 0, KEY_QUERY_VALUE, &key) != ERROR_SUCCESS)
        return false;
    DWORD type = 0;
    DWORD size = 0;
    LSTATUS st = RegQueryValueExW(key, name, nullptr, &type, nullptr, &size);
    if (st != ERROR_SUCCESS || (type != REG_SZ && type != REG_EXPAND_SZ) ||
        size < sizeof(wchar_t)) {
        RegCloseKey(key);
        return false;
    }
    std::vector<wchar_t> buf(size / sizeof(wchar_t) + 1, L'\0');
    st = RegQueryValueExW(key, name, nullptr, &type, reinterpret_cast<BYTE*>(buf.data()), &size);
    RegCloseKey(key);
    if (st != ERROR_SUCCESS)
        return false;
    out.assign(buf.data());
    if (expand || type == REG_EXPAND_SZ || out.find(L'%') != std::wstring::npos)
        out = expand_env(out);
    return !out.empty();
}

bool reg_set_sz(HKEY root, const std::wstring& sub, const wchar_t* name, const std::wstring& value)
{
    HKEY key = nullptr;
    if (RegCreateKeyExW(root, sub.c_str(), 0, nullptr, 0, KEY_WRITE, nullptr, &key, nullptr) !=
        ERROR_SUCCESS)
        return false;
    const LSTATUS st =
        RegSetValueExW(key, name, 0, REG_SZ, reinterpret_cast<const BYTE*>(value.c_str()),
                       static_cast<DWORD>((value.size() + 1) * sizeof(wchar_t)));
    RegCloseKey(key);
    return st == ERROR_SUCCESS;
}

bool reg_enum_subkeys(HKEY root, const std::wstring& sub, std::vector<std::wstring>& names)
{
    names.clear();
    HKEY key = nullptr;
    if (RegOpenKeyExW(root, sub.c_str(), 0, KEY_READ, &key) != ERROR_SUCCESS)
        return false;
    for (DWORD idx = 0;; ++idx) {
        wchar_t name[512];
        DWORD len = static_cast<DWORD>(std::size(name));
        const LSTATUS st = RegEnumKeyExW(key, idx, name, &len, nullptr, nullptr, nullptr, nullptr);
        if (st == ERROR_NO_MORE_ITEMS)
            break;
        if (st == ERROR_SUCCESS && len > 0)
            names.emplace_back(name, len);
    }
    RegCloseKey(key);
    return true;
}

// Enumerates value names and their string data (empty data allowed for names).
bool reg_enum_string_values(HKEY root, const std::wstring& sub,
                            std::vector<std::pair<std::wstring, std::wstring>>& out)
{
    out.clear();
    HKEY key = nullptr;
    if (RegOpenKeyExW(root, sub.c_str(), 0, KEY_READ, &key) != ERROR_SUCCESS)
        return false;
    for (DWORD idx = 0;; ++idx) {
        wchar_t name[512];
        DWORD name_len = static_cast<DWORD>(std::size(name));
        DWORD type = 0;
        DWORD size = 0;
        LSTATUS st = RegEnumValueW(key, idx, name, &name_len, nullptr, &type, nullptr, &size);
        if (st == ERROR_NO_MORE_ITEMS)
            break;
        if (st != ERROR_SUCCESS) {
            if (st == ERROR_MORE_DATA)
                continue;
            break;
        }
        std::wstring data;
        if ((type == REG_SZ || type == REG_EXPAND_SZ) && size >= sizeof(wchar_t)) {
            std::vector<wchar_t> buf(size / sizeof(wchar_t) + 1, L'\0');
            DWORD got = size;
            if (RegQueryValueExW(key, name, nullptr, &type, reinterpret_cast<BYTE*>(buf.data()),
                                 &got) == ERROR_SUCCESS) {
                data.assign(buf.data());
                if (type == REG_EXPAND_SZ || data.find(L'%') != std::wstring::npos)
                    data = expand_env(data);
            }
        }
        out.emplace_back(std::wstring(name, name_len), data);
    }
    RegCloseKey(key);
    return true;
}

bool reg_enum_value_names(HKEY root, const std::wstring& sub, std::vector<std::wstring>& names)
{
    names.clear();
    HKEY key = nullptr;
    if (RegOpenKeyExW(root, sub.c_str(), 0, KEY_READ, &key) != ERROR_SUCCESS)
        return false;
    for (DWORD idx = 0;; ++idx) {
        wchar_t name[512];
        DWORD name_len = static_cast<DWORD>(std::size(name));
        const LSTATUS st = RegEnumValueW(key, idx, name, &name_len, nullptr, nullptr, nullptr,
                                         nullptr);
        if (st == ERROR_NO_MORE_ITEMS)
            break;
        if (st == ERROR_SUCCESS && name_len > 0)
            names.emplace_back(name, name_len);
    }
    RegCloseKey(key);
    return true;
}

std::wstring file_name_part(const std::wstring& path)
{
    const size_t pos = path.find_last_of(L"\\/");
    return pos == std::wstring::npos ? path : path.substr(pos + 1);
}

std::wstring file_stem(const std::wstring& path)
{
    std::wstring name = file_name_part(path);
    const size_t dot = name.find_last_of(L'.');
    if (dot != std::wstring::npos && dot > 0)
        name.resize(dot);
    return name;
}

std::wstring command_exe(const std::wstring& command)
{
    size_t i = 0;
    while (i < command.size() && (command[i] == L' ' || command[i] == L'\t'))
        ++i;
    if (i >= command.size())
        return {};
    std::wstring token;
    if (command[i] == L'"') {
        ++i;
        while (i < command.size() && command[i] != L'"')
            token.push_back(command[i++]);
    } else {
        while (i < command.size() && command[i] != L' ' && command[i] != L'\t')
            token.push_back(command[i++]);
    }
    token = strip_quotes(expand_env(token));
    if (token.empty() || token.find(L'%') != std::wstring::npos)
        return {};
    return token;
}

struct ExeInfo {
    std::wstring description;
    std::wstring product;
};

const ExeInfo& exe_info_for(const std::wstring& raw_path)
{
    static std::mutex m;
    static std::map<std::wstring, ExeInfo> cache;
    const std::wstring path = strip_quotes(expand_env(raw_path));
    const std::wstring key = shell_normalize_path(path);
    std::lock_guard<std::mutex> lk(m);
    auto it = cache.find(key);
    if (it != cache.end())
        return it->second;
    ExeInfo info;
    DWORD dummy = 0;
    const DWORD size = GetFileVersionInfoSizeW(path.c_str(), &dummy);
    if (size > 0) {
        std::vector<BYTE> data(size);
        if (GetFileVersionInfoW(path.c_str(), 0, size, data.data())) {
            struct LangCp {
                WORD lang;
                WORD cp;
            };
            LangCp* trans = nullptr;
            UINT trans_len = 0;
            if (VerQueryValueW(data.data(), L"\\VarFileInfo\\Translation",
                               reinterpret_cast<void**>(&trans), &trans_len) &&
                trans && trans_len >= sizeof(LangCp)) {
                auto read = [&](const wchar_t* field) -> std::wstring {
                    wchar_t sub[128];
                    swprintf(sub, 128, L"\\StringFileInfo\\%04x%04x\\%ls", trans[0].lang,
                             trans[0].cp, field);
                    wchar_t* value = nullptr;
                    UINT value_len = 0;
                    if (!VerQueryValueW(data.data(), sub, reinterpret_cast<void**>(&value),
                                        &value_len) ||
                        !value || value_len == 0)
                        return {};
                    return strip_quotes(std::wstring(value));
                };
                info.description = resolve_display_string(read(L"FileDescription"));
                info.product = resolve_display_string(read(L"ProductName"));
            }
        }
    }
    if (cache.size() >= 1024)
        cache.clear(); // bound long-session memory for rare/removed binaries
    return cache.emplace(key, std::move(info)).first->second;
}

struct ProgIdInfo {
    bool exists = false;
    std::wstring name;
    std::wstring command;
    std::wstring exe;
};

ProgIdInfo load_progid_info(const std::wstring& progid)
{
    ProgIdInfo info;
    if (progid.empty())
        return info;
    const std::wstring key = progid;
    if (!reg_key_exists(HKEY_CLASSES_ROOT, key))
        return info;
    info.exists = true;
    reg_get_sz(HKEY_CLASSES_ROOT, key, nullptr, info.name);
    info.name = resolve_display_string(info.name);
    reg_get_sz(HKEY_CLASSES_ROOT, key + L"\\shell\\open\\command", nullptr, info.command, true);
    info.exe = command_exe(info.command);
    if (info.name.empty() && !info.exe.empty()) {
        const ExeInfo& ei = exe_info_for(info.exe);
        if (!ei.description.empty())
            info.name = ei.description;
        else if (!ei.product.empty())
            info.name = ei.product;
        else
            info.name = file_stem(info.exe);
    }
    if (info.name.empty())
        info.name = progid;
    return info;
}

struct Discovery {
    std::map<std::wstring, DefaultAppCandidate> apps; // app_id -> candidate
    std::map<std::wstring, ProgIdInfo> progids;       // lowercase progid -> info
    std::map<std::wstring, std::wstring> progid_names; // lowercase progid -> app name

    const ProgIdInfo& info(const std::wstring& progid)
    {
        const std::wstring key = shell_ascii_lower(progid);
        auto it = progids.find(key);
        if (it != progids.end())
            return it->second;
        return progids.emplace(key, load_progid_info(progid)).first->second;
    }

    void add_mapping(const std::wstring& name_hint, const std::wstring& exe_hint,
                     const std::wstring& assoc, const std::wstring& progid, bool is_url)
    {
        if (progid.empty() || assoc.empty())
            return;
        const ProgIdInfo& pi = info(progid);
        std::wstring exe = !pi.exe.empty() ? pi.exe : exe_hint;
        const std::wstring app_id = !exe.empty() ? shell_normalize_path(exe)
                                                 : (L"progid:" + shell_ascii_lower(progid));
        DefaultAppCandidate& c = apps[app_id];
        if (c.app_id.empty()) {
            c.app_id = app_id;
            c.exe_path = exe;
        }
        if (c.exe_path.empty() && !exe.empty())
            c.exe_path = exe;
        if (c.name.empty()) {
            if (!name_hint.empty())
                c.name = name_hint;
            else if (!pi.name.empty())
                c.name = pi.name;
            else
                c.name = !exe.empty() ? file_stem(exe) : progid;
        }
        const std::wstring key = normalize_assoc_key(assoc, is_url);
        if (!key.empty()) {
            c.assoc_progids[key] = progid;
            if (c.progid.empty())
                c.progid = progid;
        }
    }

    void scan_capabilities(HKEY root, const std::wstring& cap_path, const std::wstring& app_name,
                           const std::wstring& exe_hint)
    {
        std::vector<std::pair<std::wstring, std::wstring>> values;
        if (reg_enum_string_values(root, join_path(cap_path, L"FileAssociations"), values)) {
            for (const auto& kv : values)
                add_mapping(app_name, exe_hint, kv.first, kv.second, false);
        }
        if (reg_enum_string_values(root, join_path(cap_path, L"UrlAssociations"), values)) {
            for (const auto& kv : values)
                add_mapping(app_name, exe_hint, kv.first, kv.second, true);
        }
    }
};

void scan_registered_applications(Discovery& d)
{
    const HKEY roots[2] = { HKEY_LOCAL_MACHINE, HKEY_CURRENT_USER };
    for (HKEY root : roots) {
        std::vector<std::pair<std::wstring, std::wstring>> values;
        if (!reg_enum_string_values(root, L"SOFTWARE\\RegisteredApplications", values))
            continue;
        for (const auto& kv : values) {
            if (kv.second.empty())
                continue;
            const HKEY candidates[3] = { root, HKEY_LOCAL_MACHINE, HKEY_CURRENT_USER };
            for (HKEY r : candidates) {
                if (!reg_key_exists(r, kv.second))
                    continue;
                std::wstring app_name;
                if (!reg_get_sz(r, kv.second, L"ApplicationName", app_name))
                    app_name.clear();
                app_name = resolve_display_string(app_name);
                if (app_name.empty())
                    app_name = kv.first;
                d.scan_capabilities(r, kv.second, app_name, L"");
                break;
            }
        }
    }
}

void scan_start_menu_internet(Discovery& d)
{
    const HKEY roots[2] = { HKEY_LOCAL_MACHINE, HKEY_CURRENT_USER };
    for (HKEY root : roots) {
        std::vector<std::wstring> clients;
        if (!reg_enum_subkeys(root, L"SOFTWARE\\Clients\\StartMenuInternet", clients))
            continue;
        for (const std::wstring& client : clients) {
            const std::wstring base = L"SOFTWARE\\Clients\\StartMenuInternet\\" + client;
            std::wstring app_name;
            if (!reg_get_sz(root, base + L"\\Capabilities", L"ApplicationName", app_name))
                app_name.clear();
            app_name = resolve_display_string(app_name);
            if (app_name.empty())
                app_name = client;
            std::wstring command;
            reg_get_sz(root, base + L"\\shell\\open\\command", nullptr, command, true);
            const std::wstring exe = command_exe(command);
            d.scan_capabilities(root, base + L"\\Capabilities", app_name, exe);
        }
    }
}

void scan_applications(Discovery& d)
{
    std::vector<std::wstring> exes;
    if (!reg_enum_subkeys(HKEY_CLASSES_ROOT, L"Applications", exes))
        return;
    for (const std::wstring& exe_name : exes) {
        const std::wstring base = L"Applications\\" + exe_name;
        std::vector<std::wstring> types;
        if (!reg_enum_value_names(HKEY_CLASSES_ROOT, base + L"\\SupportedTypes", types) ||
            types.empty())
            continue;
        std::wstring command;
        reg_get_sz(HKEY_CLASSES_ROOT, base + L"\\shell\\open\\command", nullptr, command, true);
        std::wstring exe = command_exe(command);
        if (exe.empty())
            continue;
        const ExeInfo& ei = exe_info_for(exe);
        std::wstring app_name = !ei.description.empty()
                                    ? ei.description
                                    : (!ei.product.empty() ? ei.product : file_stem(exe));
        const std::wstring progid = base;
        for (const std::wstring& ext : types)
            d.add_mapping(app_name, exe, ext, progid, false);
    }
}

void scan_open_with_progids(Discovery& d)
{
    for (const AssocDef& a : default_app_assocs()) {
        if (a.is_url)
            continue;
        std::vector<std::wstring> names;
        if (!reg_enum_value_names(HKEY_CLASSES_ROOT, std::wstring(a.assoc) + L"\\OpenWithProgids",
                                  names))
            continue;
        for (const std::wstring& progid : names) {
            // OpenWithProgids also lists file-type handlers (e.g. jpegfile) and
            // packaged-app stubs without a command: only real apps with a
            // launchable executable belong in the default-app picker.
            const ProgIdInfo& pi = d.info(progid);
            if (pi.exe.empty())
                continue;
            d.add_mapping(L"", L"", a.assoc, progid, false);
        }
    }
}

std::wstring effective_progid(const std::wstring& assoc, bool is_url)
{
    const std::wstring base = std::wstring(is_url ? kUrlRoot : kFileExtsRoot) + assoc;
    std::wstring out;
    if (reg_get_sz(HKEY_CURRENT_USER, base + L"\\UserChoiceLatest\\ProgId", L"ProgId", out) ||
        reg_get_sz(HKEY_CURRENT_USER, base + L"\\UserChoiceLatest", L"ProgId", out) ||
        reg_get_sz(HKEY_CURRENT_USER, base + L"\\UserChoice", L"ProgId", out))
        return out;
    const std::wstring classes = L"Software\\Classes\\" + assoc;
    if (reg_get_sz(HKEY_CURRENT_USER, classes, nullptr, out))
        return out;
    if (reg_get_sz(HKEY_CLASSES_ROOT, assoc, nullptr, out))
        return out;
    return {};
}

std::wstring assoc_backup_path()
{
    return join_path(storage_root(), L"assoc-backup.ini");
}

bool read_backup(std::map<std::wstring, std::wstring>& out)
{
    std::wstring text;
    if (!read_text_file(assoc_backup_path(), text))
        return false;
    return parse_assoc_backup(text, out) && !out.empty();
}

void ensure_progid_registered(const std::wstring& progid, const std::wstring& app_name,
                              const std::wstring& exe_path)
{
    if (progid.empty())
        return;
    const std::wstring classes_key = L"Software\\Classes\\" + progid;
    std::wstring existing;
    if (!reg_get_sz(HKEY_CLASSES_ROOT, progid, nullptr, existing) && !app_name.empty())
        reg_set_sz(HKEY_CURRENT_USER, classes_key, nullptr, app_name);
    std::wstring command;
    if (!reg_get_sz(HKEY_CLASSES_ROOT, progid + L"\\shell\\open\\command", nullptr, command) &&
        !exe_path.empty() && file_exists(exe_path)) {
        reg_set_sz(HKEY_CURRENT_USER, classes_key + L"\\shell\\open\\command", nullptr,
                   L"\"" + exe_path + L"\" \"%1\"");
    }
    // Without a DefaultIcon the shell cannot show the chosen app's icon for
    // the extension (or keeps the stale icon from the previous handler).
    const std::wstring icon_key = classes_key + L"\\DefaultIcon";
    std::wstring icon;
    if (!reg_get_sz(HKEY_CLASSES_ROOT, progid + L"\\DefaultIcon", nullptr, icon) &&
        !reg_get_sz(HKEY_CURRENT_USER, icon_key, nullptr, icon) &&
        !exe_path.empty() && file_exists(exe_path)) {
        reg_set_sz(HKEY_CURRENT_USER, icon_key, nullptr, L"\"" + exe_path + L"\",0");
    }
}

} // namespace

DefaultAppsSnapshot enumerate_default_apps()
{
    DefaultAppsSnapshot snap;
    Discovery d;
    scan_registered_applications(d);
    scan_start_menu_internet(d);
    scan_applications(d);
    scan_open_with_progids(d);

    // Prefer the friendly application name for every ProgID the app declares.
    for (const auto& kv : d.apps) {
        const DefaultAppCandidate& c = kv.second;
        for (const auto& m : c.assoc_progids) {
            if (!m.second.empty())
                d.progid_names[shell_ascii_lower(m.second)] = c.name;
        }
        if (!c.progid.empty())
            d.progid_names[shell_ascii_lower(c.progid)] = c.name;
    }

    for (int ci = 0; ci < kAppCategoryCount; ++ci) {
        const AppCategory cat = static_cast<AppCategory>(ci);
        CategoryState st;
        st.category = cat;
        const std::vector<AssocDef> assocs = category_assocs(cat);
        std::vector<std::wstring> current_progids;
        std::map<std::wstring, std::wstring> progid_names = d.progid_names;
        std::vector<DefaultAppCandidate> local_apps;
        for (const auto& kv : d.apps)
            local_apps.push_back(kv.second);
        std::set<std::wstring> current_seen;
        for (const AssocDef& a : assocs) {
            const std::wstring key = normalize_assoc_key(a.assoc, a.is_url);
            const std::wstring cur = effective_progid(key, a.is_url);
            current_progids.push_back(cur);
            if (cur.empty())
                continue;
            const std::wstring cur_lower = shell_ascii_lower(cur);
            if (progid_names.find(cur_lower) == progid_names.end()) {
                const ProgIdInfo& pi = d.info(cur);
                progid_names[cur_lower] = pi.name;
            }
            if (!current_seen.insert(cur_lower).second)
                continue;
            // Make sure an app that owns the current default is offered even if
            // it never registered capabilities (e.g. ProgID-only installs).
            bool covered = false;
            for (const DefaultAppCandidate& app : local_apps) {
                if (shell_ascii_lower(app.progid) == cur_lower) {
                    covered = true;
                    break;
                }
                for (const auto& m : app.assoc_progids) {
                    if (shell_ascii_lower(m.second) == cur_lower) {
                        covered = true;
                        break;
                    }
                }
                if (covered)
                    break;
            }
            if (!covered) {
                const ProgIdInfo& pi = d.info(cur);
                DefaultAppCandidate syn;
                syn.app_id = cur;
                syn.name = progid_names[cur_lower];
                syn.exe_path = pi.exe;
                syn.progid = cur;
                syn.assoc_progids[key] = cur;
                local_apps.push_back(syn);
            }
        }
        bool mixed = false;
        int distinct = 0;
        st.current_app = summarize_current_default(current_progids, progid_names, mixed, distinct);
        st.mixed = mixed;
        st.mixed_count = distinct;
        st.current_progid = distinct == 1 ? current_progids.empty() ? std::wstring() : [&]() {
            for (const std::wstring& p : current_progids)
                if (!p.empty())
                    return p;
            return std::wstring();
        }() : std::wstring();
        std::wstring cur_name;
        std::wstring cur_exe;
        if (distinct == 1) {
            for (const std::wstring& p : current_progids) {
                if (p.empty())
                    continue;
                auto it = progid_names.find(shell_ascii_lower(p));
                cur_name = it != progid_names.end() ? it->second : p;
                cur_exe = d.info(p).exe;
                break;
            }
        }
        st.candidates = select_category_candidates(local_apps, cat, st.current_progid,
                                                   cur_name, cur_exe, 12);
        snap.categories.push_back(std::move(st));
    }
    snap.has_backup = has_previous_defaults();
    return snap;
}

CategoryApplyResult apply_default_app_category(AppCategory category,
                                               const DefaultAppCandidate& app,
                                               const DefaultAppProgress& progress)
{
    auto report = [&](const std::wstring& s) {
        if (progress)
            progress(s);
    };
    report(L"Saving previous defaults...");
    CategoryApplyResult res;
    if (lc_dev_mode()) {
        res.error = L"Disabled in DEV mode.";
        return res;
    }
    const AssocApplyPlan plan = plan_category_apply(app, category);
    if (plan.assocs.empty()) {
        res.error = L"This app does not declare any file type or link for " +
                    std::wstring(default_app_category_name(category)) + L".";
        return res;
    }

    // Save previous effective ProgIDs once before the first change.
    std::map<std::wstring, std::wstring> backup;
    read_backup(backup);
    bool backup_changed = false;
    for (size_t i = 0; i < plan.assocs.size(); ++i) {
        const std::wstring& key = plan.assocs[i];
        if (backup.find(key) != backup.end())
            continue;
        backup[key] = effective_progid(key, plan.is_url[i]);
        backup_changed = true;
    }
    if (backup_changed) {
        if (!write_text_file_atomic(assoc_backup_path(), serialize_assoc_backup(backup))) {
            res.error = L"Could not save the association backup; nothing was changed.";
            return res;
        }
    }

    std::set<std::wstring> ensured;
    for (const std::wstring& progid : plan.progids) {
        if (ensured.insert(shell_ascii_lower(progid)).second)
            ensure_progid_registered(progid, app.name, app.exe_path);
    }
    report(L"Applying " + std::to_wstring(plan.assocs.size()) + L" file types...");

    std::vector<assoc_hash::DefaultRequest> requests;
    requests.reserve(plan.assocs.size());
    for (size_t i = 0; i < plan.assocs.size(); ++i) {
        assoc_hash::DefaultRequest r;
        r.ext = plan.assocs[i];
        r.progid = plan.progids[i];
        r.enable = true;
        r.is_url = plan.is_url[i];
        requests.push_back(std::move(r));
    }
    std::vector<bool> results;
    assoc_hash::apply_defaults_batch(requests, results, true);
    res.requested = static_cast<int>(requests.size());
    for (size_t i = 0; i < results.size(); ++i) {
        if (results[i]) {
            ++res.applied;
        } else {
            ++res.failed;
            res.failed_assocs.push_back(plan.assocs[i]);
        }
    }
    if (res.applied == 0) {
        res.error = L"Windows did not accept the change (the association hash could not be "
                    L"written); nothing was changed. Use Windows Settings > Default apps to pick "
                    L"the app manually.";
        return res;
    }
    res.ok = res.failed == 0;
    if (res.failed > 0) {
        res.error = L"Applied " + std::to_wstring(res.applied) + L" of " +
                    std::to_wstring(res.requested) + L". Windows kept the previous default for " +
                    std::to_wstring(res.failed) +
                    L" type(s); pick them in Settings > Default apps.";
    }
    return res;
}

bool restore_previous_defaults(std::wstring& summary, int& restored, int& failed,
                               const DefaultAppProgress& progress)
{
    restored = 0;
    failed = 0;
    summary.clear();
    if (progress)
        progress(L"Restoring previous defaults...");
    if (lc_dev_mode()) {
        summary = L"Disabled in DEV mode.";
        return false;
    }
    std::map<std::wstring, std::wstring> backup;
    if (!read_backup(backup)) {
        summary = L"No previous defaults saved.";
        return true;
    }
    std::vector<assoc_hash::DefaultRequest> requests;
    std::vector<std::wstring> keys;
    for (const auto& kv : backup) {
        const std::wstring& assoc = kv.first;
        bool is_url = false;
        if (const AssocDef* def = find_default_app_assoc(assoc, &is_url)) {
            (void)def;
        } else {
            is_url = !assoc.empty() && assoc.front() != L'.';
        }
        assoc_hash::DefaultRequest r;
        r.ext = assoc;
        r.is_url = is_url;
        if (!kv.second.empty()) {
            r.progid = kv.second;
            r.enable = true;
        } else {
            const std::wstring cur = effective_progid(assoc, is_url);
            if (cur.empty())
                continue;
            r.progid = cur;
            r.enable = false;
        }
        requests.push_back(std::move(r));
        keys.push_back(assoc);
    }
    if (requests.empty()) {
        summary = L"Nothing to restore.";
        delete_path_any(assoc_backup_path());
        return true;
    }
    if (progress)
        progress(L"Applying " + std::to_wstring(requests.size()) + L" previous associations...");
    std::vector<bool> results;
    assoc_hash::apply_defaults_batch(requests, results, true);
    std::map<std::wstring, std::wstring> remaining;
    for (size_t i = 0; i < results.size(); ++i) {
        if (results[i])
            ++restored;
        else {
            ++failed;
            remaining[keys[i]] = backup[keys[i]];
        }
    }
    if (failed == 0) {
        delete_path_any(assoc_backup_path());
        summary = L"Restored " + std::to_wstring(restored) + L" previous default(s).";
        return true;
    }
    if (!remaining.empty())
        write_text_file_atomic(assoc_backup_path(), serialize_assoc_backup(remaining));
    summary = L"Restored " + std::to_wstring(restored) + L" of " +
              std::to_wstring(restored + failed) +
              L" previous defaults. Windows kept " + std::to_wstring(failed) +
              L" type(s); pick them in Settings > Default apps.";
    return false;
}

bool has_previous_defaults()
{
    std::map<std::wstring, std::wstring> backup;
    return read_backup(backup);
}

bool open_default_apps_settings(std::wstring& error)
{
    error.clear();
    if (lc_dev_mode()) {
        error = L"Disabled in DEV mode.";
        return false;
    }
    const HINSTANCE r = ShellExecuteW(nullptr, L"open", L"ms-settings:defaultapps", nullptr, nullptr,
                                      SW_SHOWNORMAL);
    if (reinterpret_cast<INT_PTR>(r) <= 32) {
        error = L"Could not open Windows Settings.";
        return false;
    }
    return true;
}
