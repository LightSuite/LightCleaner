#include "rules_loader.h"

#include "clean_plan.h"
#include "env_expand.h"
#include "ini_parser.h"
#include "rule_classifier.h"
#include "../platform/registry.h"
#include "../platform/storage.h"

#include <chrono>
#include <unordered_set>

namespace {

std::vector<std::wstring> split_keep_empty(const std::wstring& s, wchar_t sep)
{
    std::vector<std::wstring> out;
    size_t start = 0;
    while (true) {
        size_t pos = s.find(sep, start);
        if (pos == std::wstring::npos) {
            out.push_back(s.substr(start));
            break;
        }
        out.push_back(s.substr(start, pos - start));
        start = pos + 1;
    }
    return out;
}

bool is_truthy(const std::wstring& value)
{
    std::wstring v = to_lower_ascii(trim_ws(value));
    return v == L"on" || v == L"true" || v == L"1";
}

int parse_int_value(const std::wstring& value)
{
    std::wstring v = trim_ws(value);
    long long out = 0;
    bool any = false;
    for (wchar_t ch : v) {
        if (ch >= L'0' && ch <= L'9') {
            out = out * 10 + (ch - L'0');
            any = true;
            if (out > 1000000000LL)
                break;
        } else if (any) {
            break;
        } else if (ch != L'+') {
            return 0;
        }
    }
    return any ? static_cast<int>(out) : 0;
}

bool parse_file_key(const std::wstring& value, FileKey& out)
{
    std::vector<std::wstring> parts = split_keep_empty(value, L'|');
    if (parts.empty())
        return false;
    std::wstring dir = trim_ws(parts[0]);
    if (dir.empty())
        return false;
    out.dir = dir;
    if (parts.size() > 1) {
        std::wstring pat_part = trim_ws(parts[1]);
        if (!pat_part.empty()) {
            size_t start = 0;
            while (start <= pat_part.size()) {
                size_t pos = pat_part.find(L';', start);
                if (pos == std::wstring::npos)
                    pos = pat_part.size();
                std::wstring pat = trim_ws(pat_part.substr(start, pos - start));
                if (!pat.empty())
                    out.patterns.push_back(pat);
                if (pos == pat_part.size())
                    break;
                start = pos + 1;
            }
        }
    }
    if (out.patterns.empty())
        out.patterns.push_back(L"*");
    for (size_t i = 2; i < parts.size(); ++i) {
        std::wstring flag = to_lower_ascii(trim_ws(parts[i]));
        if (flag == L"recurse") {
            out.recurse = true;
        } else if (flag == L"removeself") {
            out.remove_self = true;
            out.recurse = true;
        }
    }
    return true;
}

bool parse_reg_key(const std::wstring& value, RegKey& out)
{
    size_t bar = value.find(L'|');
    if (bar == std::wstring::npos) {
        out.path = trim_ws(value);
        out.value.clear();
        out.value_only = false;
    } else {
        out.path = trim_ws(value.substr(0, bar));
        std::wstring val = trim_ws(value.substr(bar + 1));
        if (!val.empty()) {
            out.value = val;
            out.value_only = true;
        } else {
            out.value.clear();
            out.value_only = false;
        }
    }
    if (out.path.empty())
        return false;
    return true;
}

bool parse_exclude_key(const std::wstring& value, ExcludeKey& out)
{
    size_t first = value.find(L'|');
    if (first == std::wstring::npos)
        return false;
    std::wstring kind = to_lower_ascii(trim_ws(value.substr(0, first)));
    std::wstring rest = value.substr(first + 1);
    if (kind == L"reg") {
        out.kind = ExcludeKey::Kind::Reg;
        out.path = trim_ws(rest);
        return !out.path.empty();
    }
    if (kind != L"file" && kind != L"path")
        return false;
    out.kind = kind == L"file" ? ExcludeKey::Kind::File : ExcludeKey::Kind::Path;
    std::vector<std::wstring> parts = split_keep_empty(rest, L'|');
    if (parts.empty())
        return false;
    out.path = trim_ws(parts[0]);
    if (out.path.empty())
        return false;
    if (parts.size() > 1) {
        out.pattern = trim_ws(parts[1]);
    }
    if (out.pattern.empty())
        out.pattern = L"*";
    return true;
}

std::wstring extract_header_version(const std::wstring& text)
{
    size_t start = 0;
    int lines = 0;
    while (start < text.size() && lines < 64) {
        size_t nl = text.find(L'\n', start);
        std::wstring line = (nl == std::wstring::npos) ? text.substr(start)
                                                       : text.substr(start, nl - start);
        start = (nl == std::wstring::npos) ? text.size() : nl + 1;
        ++lines;
        if (!line.empty() && line.back() == L'\r')
            line.pop_back();
        std::wstring t = trim_ws(line);
        if (t.empty())
            continue;
        if (t[0] != L';' && t[0] != L'#') {
            if (t[0] == L'[')
                break;
            continue;
        }
        std::wstring body = trim_ws(t.substr(1));
        std::wstring lower = to_lower_ascii(body);
        if (lower.rfind(L"version:", 0) == 0) {
            int v = parse_int_value(body.substr(8));
            if (v > 0)
                return std::to_wstring(v);
        }
    }
    return std::wstring();
}

DWORD current_windows_build()
{
    static DWORD cached = 0;
    if (cached != 0)
        return cached;
    typedef LONG(WINAPI * RtlGetVersionProc)(OSVERSIONINFOW*);
    HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
    if (ntdll) {
        RtlGetVersionProc fn = reinterpret_cast<RtlGetVersionProc>(
            reinterpret_cast<void*>(GetProcAddress(ntdll, "RtlGetVersion")));
        if (fn) {
            OSVERSIONINFOW info;
            ZeroMemory(&info, sizeof(info));
            info.dwOSVersionInfoSize = sizeof(info);
            if (fn(&info) == 0 && info.dwBuildNumber != 0) {
                cached = info.dwBuildNumber;
                return cached;
            }
        }
    }
    cached = 19045;
    return cached;
}

bool path_exists(const std::wstring& path)
{
    if (path.empty())
        return false;
    std::wstring long_path = to_long_path(path);
    return GetFileAttributesW(long_path.c_str()) != INVALID_FILE_ATTRIBUTES;
}

bool detect_file_matches(const std::wstring& target)
{
    std::wstring expanded = expand_env_vars(trim_ws(target));
    if (expanded.empty())
        return false;
    std::wstring path = canonicalize_path(expanded);
    if (path.empty())
        return false;
    bool has_wild = path.find(L'*') != std::wstring::npos || path.find(L'?') != std::wstring::npos;
    if (has_wild) {
        std::wstring long_path = to_long_path(path);
        WIN32_FIND_DATAW data;
        HANDLE handle = FindFirstFileW(long_path.c_str(), &data);
        if (handle != INVALID_HANDLE_VALUE) {
            FindClose(handle);
            return true;
        }
        return false;
    }
    return path_exists(path);
}

bool detect_reg_matches(const std::wstring& target)
{
    std::wstring t = trim_ws(target);
    if (t.empty())
        return false;
    size_t bar = t.find(L'|');
    if (bar != std::wstring::npos) {
        std::wstring key = trim_ws(t.substr(0, bar));
        std::wstring value = trim_ws(t.substr(bar + 1));
        if (key.empty())
            return false;
        if (!value.empty())
            return reg_value_exists(key, value);
        return reg_key_exists(key);
    }
    return reg_key_exists(t);
}

bool detect_special_token(const std::wstring& raw_token)
{
    std::wstring token = to_lower_ascii(trim_ws(raw_token));
    if (token.empty())
        return false;
    const wchar_t* expr = nullptr;
    if (token == L"det_chrome")
        expr = L"%LocalAppData%\\Google\\Chrome\\User Data";
    else if (token == L"det_firefox")
        expr = L"%AppData%\\Mozilla\\Firefox\\Profiles";
    else if (token == L"det_edge")
        expr = L"%LocalAppData%\\Microsoft\\Edge\\User Data";
    else if (token == L"det_opera")
        expr = L"%AppData%\\Opera Software";
    else if (token == L"det_vivaldi")
        expr = L"%LocalAppData%\\Vivaldi\\User Data";
    else if (token == L"det_brave")
        expr = L"%LocalAppData%\\BraveSoftware";
    else if (token == L"det_safari")
        return false;
    else if (token == L"det_thunderbird")
        expr = L"%AppData%\\Thunderbird\\Profiles";
    else
        return false;
    std::wstring path = canonicalize_path(expand_env_vars(expr));
    if (path.empty() || path.find(L'%') != std::wstring::npos)
        return false;
    return path_exists(path);
}

bool detect_special_matches(const std::wstring& special)
{
    std::wstring t = trim_ws(special);
    if (t.empty())
        return false;
    std::vector<std::wstring> tokens = split_keep_empty(t, L'|');
    for (const std::wstring& token : tokens) {
        if (detect_special_token(token))
            return true;
    }
    return false;
}

} // namespace

const wchar_t* lang_sec_ref_name(int ref)
{
    switch (ref) {
    case 3001: return L"Internet Explorer";
    case 3005: return L"Microsoft Edge (legacy)";
    case 3006: return L"Microsoft Edge";
    case 3021: return L"Applications";
    case 3022: return L"Internet";
    case 3023: return L"Multimedia";
    case 3024: return L"Utilities";
    case 3025: return L"Windows";
    case 3026: return L"Mozilla Firefox";
    case 3027: return L"Opera";
    case 3028: return L"Safari";
    case 3029: return L"Google Chrome";
    case 3030: return L"Thunderbird";
    case 3031: return L"Microsoft Store";
    case 3032: return L"CCleaner Browser";
    case 3033: return L"Vivaldi";
    case 3034: return L"Brave";
    case 3035: return L"Opera GX";
    case 3036: return L"Spotify";
    case 3037: return L"Avast Secure Browser";
    case 3038: return L"AVG Secure Browser";
    case 3039: return L"Arc Browser";
    case 3040: return L"iTunes";
    case 3042: return L"WhatsApp";
    case 3043: return L"Norton Private Browser";
    case 3044: return L"Avira Secure Browser";
    default: return nullptr;
    }
}

const wchar_t* lang_sec_ref_category(int ref)
{
    switch (ref) {
    case 3025:
        return L"Windows";
    case 3001:
    case 3005:
    case 3006:
    case 3026:
    case 3027:
    case 3028:
    case 3029:
    case 3032:
    case 3033:
    case 3034:
    case 3035:
    case 3037:
    case 3038:
    case 3039:
    case 3043:
    case 3044:
        return L"Browsers";
    case 3022:
    case 3030:
        return L"Internet";
    case 3024:
        return L"Utilities";
    case 3023:
    case 3036:
    case 3040:
    case 3042:
    case 3021:
    case 3031:
        return L"Applications";
    default:
        return L"Applications";
    }
}

int category_order(const std::wstring& category)
{
    std::wstring low = to_lower_ascii(trim_ws(category));
    if (low == L"windows")
        return 0;
    if (low == L"browsers")
        return 1;
    if (low == L"applications")
        return 2;
    if (low == L"internet")
        return 3;
    if (low == L"multimedia")
        return 4;
    if (low == L"utilities")
        return 5;
    if (low == L"games")
        return 6;
    if (low == L"custom")
        return 7;
    return 8;
}

void parse_rules_document(const std::wstring& text, RuleSource source,
                          std::vector<Rule>& out, int* invalid_out,
                          std::vector<std::wstring>* warnings_out)
{
    const bool builtin = source == RuleSource::Builtin;
    const bool custom = source == RuleSource::Custom;
    const bool trust_basic = builtin || custom;

    parse_ini_text_stream(
        text,
        [&](IniEntry&& entry) {
        Rule rule;
        rule.source = source;
        rule.section = ini_strip_winapp_suffix(entry.name);
        if (builtin || custom)
            rule.display_name = rule.section.empty() ? entry.name : rule.section;

        std::wstring explicit_id;
        std::wstring description;
        std::wstring explicit_category;
        bool has_explicit_category = false;
        std::wstring section_group;
        int lang_ref = 0;
        bool risk_requested = false;
        RiskClass requested_risk = RiskClass::Privacy;
        bool default_requested = false;
        bool allow_system = false;
        bool allow_shallow = false;

        for (const auto& kv : entry.key_values) {
            const std::wstring& key = kv.first;
            const std::wstring& value = kv.second;

            if (ini_key_index(key, L"FILEKEY") >= 0) {
                FileKey fk;
                if (parse_file_key(value, fk))
                    rule.file_keys.push_back(std::move(fk));
                continue;
            }
            if (ini_key_index(key, L"REGKEY") >= 0) {
                RegKey rk;
                if (parse_reg_key(value, rk))
                    rule.reg_keys.push_back(std::move(rk));
                continue;
            }
            if (ini_key_index(key, L"EXCLUDEKEY") >= 0) {
                ExcludeKey ek;
                if (parse_exclude_key(value, ek))
                    rule.excludes.push_back(std::move(ek));
                continue;
            }
            if (ini_key_index(key, L"DETECTFILE") >= 0) {
                std::wstring target = trim_ws(value);
                if (!target.empty())
                    rule.detects.push_back(DetectKey{true, target});
                continue;
            }
            if (ini_key_index(key, L"DETECT") >= 0) {
                std::wstring target = trim_ws(value);
                if (!target.empty())
                    rule.detects.push_back(DetectKey{false, target});
                continue;
            }
            if (key == L"LANGSECREF") {
                int ref = parse_int_value(value);
                if (ref > 0)
                    lang_ref = ref;
                continue;
            }
            if (key == L"SECTION") {
                section_group = trim_ws(value);
                continue;
            }
            if (key == L"WARNING") {
                rule.warning = value;
                continue;
            }
            if (key == L"DETECTOS") {
                std::vector<std::wstring> tokens = split_keep_empty(value, L'|');
                for (const std::wstring& token : tokens) {
                    std::wstring t = trim_ws(token);
                    if (!t.empty())
                        rule.detect_os.push_back(t);
                }
                continue;
            }
            if (key == L"SPECIALDETECT") {
                rule.special_detect = trim_ws(value);
                continue;
            }
            if (trust_basic) {
                if (builtin && key == L"ID") {
                    explicit_id = trim_ws(value);
                    continue;
                }
                if (key == L"RISK") {
                    RiskClass rc = RiskClass::Privacy;
                    if (parse_risk_class(to_lower_ascii(trim_ws(value)), rc)) {
                        requested_risk = rc;
                        risk_requested = true;
                    }
                    continue;
                }
                if (key == L"DEFAULT") {
                    default_requested = is_truthy(value);
                    continue;
                }
                if (key == L"DESCRIPTION") {
                    description = value;
                    continue;
                }
                if (key == L"CATEGORY") {
                    explicit_category = trim_ws(value);
                    if (!explicit_category.empty())
                        has_explicit_category = true;
                    continue;
                }
                if (builtin && key == L"ALLOWSYSTEM") {
                    allow_system = is_truthy(value);
                    continue;
                }
                if (builtin && key == L"ALLOWSHALLOW") {
                    allow_shallow = is_truthy(value);
                    continue;
                }
            }
            // Unknown keys and trust keys from untrusted sources are ignored.
        }

        rule.has_warning = !rule.warning.empty();

        if (builtin) {
            if (risk_requested) {
                rule.risk = requested_risk;
                rule.explicit_risk = true;
            }
            rule.default_on = default_requested && risk_requested && requested_risk == RiskClass::Safe;
            rule.description = description;
            rule.allow_system = allow_system;
            rule.allow_shallow = allow_shallow;
            rule.id = explicit_id.empty() ? make_rule_id(source, rule.section)
                                          : L"builtin:" + explicit_id;
        } else if (custom) {
            if (risk_requested) {
                rule.risk = requested_risk;
                rule.explicit_risk = true;
            }
            rule.default_on = default_requested && risk_requested && requested_risk == RiskClass::Safe;
            rule.description = description;
            rule.id = make_rule_id(source, rule.section);
        } else {
            rule.default_on = false;
            rule.id = make_rule_id(source, rule.section);
        }

        if (!rule.has_actions()) {
            if (invalid_out)
                ++(*invalid_out);
            return;
        }

        if (has_explicit_category) {
            rule.category = explicit_category;
        } else if (!section_group.empty() && to_lower_ascii(section_group) == L"games") {
            rule.category = L"Games";
        } else {
            const wchar_t* cat = lang_sec_ref_category(lang_ref);
            rule.category = cat ? cat : L"Applications";
        }

        if (!section_group.empty()) {
            rule.group = section_group;
        } else {
            const wchar_t* name = lang_sec_ref_name(lang_ref);
            if (name)
                rule.group = name;
            else if (has_explicit_category)
                rule.group = explicit_category;
            else
                rule.group = L"Applications";
        }

        out.push_back(std::move(rule));
        },
        nullptr, nullptr, warnings_out);
}

RulesLoadResult load_all_rules(const std::wstring& builtin_text,
                               const std::wstring& winapp2_text,
                               const std::wstring& custom_path,
                               const std::wstring& winapp3_path)
{
    auto started = std::chrono::steady_clock::now();
    RulesLoadResult result;
    std::vector<Rule> builtin_rules;
    std::vector<Rule> winapp2_rules;
    std::vector<Rule> custom_rules;
    std::vector<Rule> winapp3_rules;
    builtin_rules.reserve(64);
    winapp2_rules.reserve(4200);

    if (!builtin_text.empty()) {
        int invalid = 0;
        parse_rules_document(builtin_text, RuleSource::Builtin, builtin_rules, &invalid,
                             &result.warnings);
        result.invalid_entries += invalid;
        result.builtin_entries = static_cast<int>(builtin_rules.size());
    }

    if (!winapp2_text.empty()) {
        result.winapp2_version = extract_header_version(winapp2_text);
        int invalid = 0;
        parse_rules_document(winapp2_text, RuleSource::Winapp2, winapp2_rules, &invalid,
                             &result.warnings);
        result.invalid_entries += invalid;
        result.winapp2_entries = static_cast<int>(winapp2_rules.size());
    }

    if (!custom_path.empty()) {
        std::wstring text;
        if (read_text_file(custom_path, text) && !text.empty()) {
            int invalid = 0;
            parse_rules_document(text, RuleSource::Custom, custom_rules, &invalid,
                                 &result.warnings);
            result.invalid_entries += invalid;
            result.custom_entries = static_cast<int>(custom_rules.size());
        }
    }

    if (!winapp3_path.empty()) {
        std::wstring text;
        if (read_text_file(winapp3_path, text) && !text.empty()) {
            int invalid = 0;
            parse_rules_document(text, RuleSource::Winapp3, winapp3_rules, &invalid,
                                 &result.warnings);
            result.invalid_entries += invalid;
            result.winapp3_entries = static_cast<int>(winapp3_rules.size());
        }
    }

    std::unordered_set<std::wstring> seen_sections;
    seen_sections.reserve(builtin_rules.size() + winapp2_rules.size() + custom_rules.size() +
                          winapp3_rules.size());
    result.rules.reserve(builtin_rules.size() + winapp2_rules.size() + custom_rules.size() +
                         winapp3_rules.size());
    auto merge_source = [&](std::vector<Rule>& source_rules) {
        for (Rule& rule : source_rules) {
            std::wstring key = to_lower_ascii(rule.section);
            if (seen_sections.find(key) != seen_sections.end()) {
                ++result.duplicates_skipped;
                continue;
            }
            seen_sections.insert(key);
            result.rules.push_back(std::move(rule));
        }
    };
    merge_source(builtin_rules);
    merge_source(winapp2_rules);
    merge_source(custom_rules);
    merge_source(winapp3_rules);

    classify_all_rules(result.rules);
    result.detected_count = evaluate_all_detections(result.rules);

    auto finished = std::chrono::steady_clock::now();
    result.parse_ms = std::chrono::duration<double, std::milli>(finished - started).count();
    return result;
}

bool evaluate_rule_detection(const Rule& rule)
{
    if (!rule.detect_os.empty()) {
        std::wstring current = current_windows_build() >= 22000 ? L"windows11" : L"windows10";
        bool os_match = false;
        for (const std::wstring& token : rule.detect_os) {
            if (to_lower_ascii(trim_ws(token)) == current) {
                os_match = true;
                break;
            }
        }
        if (!os_match)
            return false;
    }

    const bool no_conditions = rule.detects.empty() && rule.detect_os.empty() &&
                               rule.special_detect.empty();
    if (no_conditions)
        return true;

    bool matched = false;
    for (const DetectKey& detect : rule.detects) {
        if (detect.is_file) {
            if (detect_file_matches(detect.target)) {
                matched = true;
                break;
            }
        } else {
            if (detect_reg_matches(detect.target)) {
                matched = true;
                break;
            }
        }
    }
    if (!matched && !rule.special_detect.empty() && detect_special_matches(rule.special_detect))
        matched = true;
    if (matched)
        return true;

    // A rule that only carries a matching DetectOS condition is detected.
    if (rule.detects.empty() && rule.special_detect.empty() && !rule.detect_os.empty())
        return true;
    return false;
}

int evaluate_all_detections(std::vector<Rule>& rules)
{
    int detected = 0;
    for (Rule& rule : rules) {
        rule.detected = evaluate_rule_detection(rule);
        rule.needs_admin = rule_requires_admin(rule);
        if (rule.detected)
            ++detected;
    }
    return detected;
}

std::wstring make_rule_id(RuleSource source, const std::wstring& section)
{
    return std::wstring(rule_source_key(source)) + L":" + section;
}
