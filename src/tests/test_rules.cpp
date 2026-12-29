#include "test_util.h"

#include "../core/ini_parser.h"
#include "../core/env_expand.h"
#include "../core/rules_loader.h"
#include "../core/rule_classifier.h"
#include "../core/session_guard.h"
#include "../core/clean_plan.h"
#include "../core/exclusions.h"
#include "../core/rule.h"
#include "../platform/storage.h"

#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <string>
#include <vector>

namespace {

std::wstring env_value(const wchar_t* name)
{
    wchar_t buffer[1024];
    DWORD n = GetEnvironmentVariableW(name, buffer, 1024);
    if (n == 0 || n >= 1024)
        return std::wstring();
    return std::wstring(buffer, n);
}

RiskClass classify_ini(const std::wstring& ini, RuleSource source = RuleSource::Winapp2)
{
    std::vector<Rule> rules;
    int invalid = 0;
    parse_rules_document(ini, source, rules, &invalid, nullptr);
    classify_all_rules(rules);
    if (rules.empty())
        return RiskClass::Safe;
    return rules[0].risk;
}

bool contains_ci(const std::wstring& hay, const wchar_t* needle)
{
    return to_lower_ascii(hay).find(to_lower_ascii(needle)) != std::wstring::npos;
}

Rule make_rule(const wchar_t* id, const wchar_t* name, RiskClass risk, RuleSource source)
{
    Rule r;
    r.id = id;
    r.section = name;
    r.display_name = name;
    r.risk = risk;
    r.source = source;
    return r;
}

void test_ini_parser()
{
    const std::wstring text =
        L"; Version: 261121\r\n"
        L"; # of entries: 4,068\r\n"
        L"\r\n"
        L"[Alpha *]\r\n"
        L"LangSecRef = 3025 \r\n"
        L"FileKey1=%Temp%\\Foo|*|RECURSE\r\n"
        L"; comment line\r\n"
        L"# another comment\r\n"
        L"malformed line without equals\r\n"
        L"[Beta]\r\n"
        L"RegKey1=HKCU\\Software\\X\r\n"
        L"filekey2 =  value with spaces  \r\n";
    IniDocument doc = parse_ini_text(text);
    CHECK(doc.version == 261121);
    CHECK(doc.declared_entries == 4068);
    CHECK(doc.entries.size() == 2);
    if (doc.entries.size() == 2) {
        CHECK(doc.entries[0].name == L"Alpha *");
        CHECK(doc.entries[0].line_number == 4);
        CHECK(doc.entries[0].key_values.size() == 2);
        if (doc.entries[0].key_values.size() == 2) {
            CHECK(doc.entries[0].key_values[0].first == L"LANGSECREF");
            CHECK(doc.entries[0].key_values[0].second == L"3025");
            CHECK(doc.entries[0].key_values[1].first == L"FILEKEY1");
            CHECK(doc.entries[0].key_values[1].second == L"%Temp%\\Foo|*|RECURSE");
        }
        CHECK(doc.entries[1].name == L"Beta");
        CHECK(doc.entries[1].line_number == 10);
        CHECK(doc.entries[1].key_values.size() == 2);
        if (doc.entries[1].key_values.size() == 2) {
            CHECK(doc.entries[1].key_values[0].first == L"REGKEY1");
            CHECK(doc.entries[1].key_values[1].first == L"FILEKEY2");
            CHECK(doc.entries[1].key_values[1].second == L"value with spaces");
        }
    }
    CHECK(!doc.warnings.empty());

    // Streaming parser produces the same document shape/warnings.
    std::vector<IniEntry> streamed;
    int s_version = 0, s_declared = 0;
    std::vector<std::wstring> s_warnings;
    parse_ini_text_stream(
        text, [&](IniEntry&& e) { streamed.push_back(std::move(e)); }, &s_version, &s_declared,
        &s_warnings);
    CHECK(s_version == doc.version);
    CHECK(s_declared == doc.declared_entries);
    CHECK(streamed.size() == doc.entries.size());
    CHECK(s_warnings.size() == doc.warnings.size());
    if (streamed.size() == 2)
        CHECK(streamed[1].name == L"Beta" && streamed[1].key_values.size() == 2);

    CHECK(ini_name_has_winapp_suffix(L"Name *"));
    CHECK(!ini_name_has_winapp_suffix(L"Name"));
    CHECK(ini_strip_winapp_suffix(L"Name *") == L"Name");
    CHECK(ini_strip_winapp_suffix(L"Name") == L"Name");
    CHECK(ini_strip_winapp_suffix(L"Inner * Name *") == L"Inner * Name");

    CHECK(ini_key_index(L"FILEKEY12", L"FILEKEY") == 12);
    CHECK(ini_key_index(L"FILEKEY", L"FILEKEY") == 0);
    CHECK(ini_key_index(L"FILEKEY0", L"FILEKEY") == -1);
    CHECK(ini_key_index(L"FILEKEYX", L"FILEKEY") == -1);
    CHECK(ini_key_index(L"REGKEY1", L"FILEKEY") == -1);
    CHECK(ini_key_index(L"DETECT", L"DETECT") == 0);
    CHECK(ini_key_index(L"DETECT1", L"DETECT") == 1);
    CHECK(ini_key_index(L"DETECTFILE1", L"DETECT") == -1);
    CHECK(ini_key_index(L"DETECTOS", L"DETECT") == -1);
    CHECK(ini_key_index(L"DETECTFILE2", L"DETECTFILE") == 2);
    CHECK(ini_key_index(L"DETECTFILE", L"DETECTFILE") == 0);
}

void test_env_and_paths()
{
    std::wstring temp = env_value(L"TEMP");
    if (!temp.empty()) {
        CHECK(to_lower_ascii(expand_env_vars(L"%Temp%")) == to_lower_ascii(temp));
        CHECK(to_lower_ascii(expand_env_vars(L"%TMP%")) == to_lower_ascii(temp));
        CHECK(to_lower_ascii(expand_env_vars(L"%TEMP%")) == to_lower_ascii(temp));
    }
    std::wstring profile = env_value(L"USERPROFILE");
    if (!profile.empty()) {
        CHECK(to_lower_ascii(expand_env_vars(L"%LocalLowAppData%")) ==
              to_lower_ascii(profile + L"\\AppData\\LocalLow"));
        CHECK(to_lower_ascii(expand_env_vars(L"%Documents%")) ==
              to_lower_ascii(profile + L"\\Documents"));
        CHECK(to_lower_ascii(expand_env_vars(L"%Music%")) == to_lower_ascii(profile + L"\\Music"));
        CHECK(to_lower_ascii(expand_env_vars(L"%Pictures%")) ==
              to_lower_ascii(profile + L"\\Pictures"));
        CHECK(to_lower_ascii(expand_env_vars(L"%Video%")) ==
              to_lower_ascii(profile + L"\\Videos"));
    }
    std::wstring user = env_value(L"USERNAME");
    if (!user.empty())
        CHECK(expand_env_vars(L"%UserName%") == user);
    std::wstring pd = env_value(L"ProgramData");
    if (!pd.empty())
        CHECK(to_lower_ascii(expand_env_vars(L"%CommonAppData%")) == to_lower_ascii(pd));
    CHECK(expand_env_vars(L"%ThisVarDoesNotExist_LC%") == L"%ThisVarDoesNotExist_LC%");
    CHECK(expand_env_vars(L"C:\\Foo\\%ThisVarDoesNotExist_LC%\\Bar") ==
          L"C:\\Foo\\%ThisVarDoesNotExist_LC%\\Bar");

    CHECK(canonicalize_path(L"C:/Foo//Bar/./Baz/../Qux/") == L"C:\\Foo\\Bar\\Qux");
    CHECK(canonicalize_path(L"C:\\") == L"C:\\");
    CHECK(canonicalize_path(L"c:\\Foo\\") == L"c:\\Foo");
    CHECK(canonicalize_path(L"\\\\server\\share\\dir\\..\\") == L"\\\\server\\share");
    CHECK(canonicalize_path(L"C:\\Foo\\*.tmp") == L"C:\\Foo\\*.tmp");
    CHECK(canonicalize_path(L"\\\\?\\C:\\Foo\\Bar") == L"C:\\Foo\\Bar");
    CHECK(canonicalize_path(L"\\\\?\\UNC\\server\\share\\dir") == L"\\\\server\\share\\dir");

    CHECK(to_lower_ascii(L"AbC\u00D1Z") == L"abc\u00D1z");

    CHECK(wildcard_match(L"*.tmp", L"a.TMP"));
    CHECK(wildcard_match(L"C:\\Foo\\*", L"c:\\foo\\bar.txt"));
    CHECK(!wildcard_match(L"*.tmp", L"a.txt"));
    CHECK(wildcard_match(L"a?c", L"AbC"));
    CHECK(!wildcard_match(L"a?c", L"ac"));
    CHECK(wildcard_match(L"", L""));
    CHECK(!wildcard_match(L"", L"x"));
    std::wstring many_stars(80, L'*');
    many_stars += L"x";
    std::wstring many_a(80, L'a');
    CHECK(!wildcard_match(many_stars, many_a));

    CHECK(path_is_within(L"C:\\Foo\\Bar", L"C:\\Foo"));
    CHECK(!path_is_within(L"C:\\FooBar", L"C:\\Foo"));
    CHECK(path_is_within(L"C:\\Foo", L"C:\\Foo"));
    CHECK(path_is_within(L"c:\\foo\\bar", L"C:\\FOO"));
    CHECK(path_is_within(L"C:\\Foo\\Bar", L"C:\\"));
    CHECK(!path_is_within(L"C:\\Foo", L"C:\\Bar"));
    CHECK(!path_is_within(L"", L"C:\\Foo"));

    CHECK(path_has_unresolved_tokens(L"C:\\Foo\\%BAR%"));
    CHECK(path_has_unresolved_tokens(L"C:\\Foo\\*"));
    CHECK(path_has_unresolved_tokens(L"C:\\Foo\\a?b"));
    CHECK(path_has_unresolved_tokens(L""));
    CHECK(path_has_unresolved_tokens(L"\\\\?\\C:\\Foo"));
    CHECK(!path_has_unresolved_tokens(L"C:\\Foo\\Bar"));

    CHECK(path_join(L"C:\\Foo", L"Bar") == L"C:\\Foo\\Bar");
    CHECK(path_join(L"C:\\", L"Bar") == L"C:\\Bar");
    CHECK(path_join(L"C:\\Foo\\", L"\\Bar") == L"C:\\Foo\\Bar");
    CHECK(path_parent(L"C:\\Foo\\Bar") == L"C:\\Foo");
    CHECK(path_parent(L"C:\\Foo") == L"C:\\");
    CHECK(path_parent(L"C:\\") == L"C:\\");
    CHECK(path_filename(L"C:\\Foo\\Bar.txt") == L"Bar.txt");
    CHECK(path_filename(L"C:\\") == L"");

    std::wstring long_path = L"C:\\" + std::wstring(260, L'a');
    std::wstring prefixed = to_long_path(long_path);
    CHECK(prefixed.rfind(L"\\\\?\\C:\\", 0) == 0);
    CHECK(to_long_path(L"C:\\short") == L"C:\\short");
    std::wstring long_unc = L"\\\\server\\share\\" + std::wstring(260, L'b');
    CHECK(to_long_path(long_unc).rfind(L"\\\\?\\UNC\\server\\share\\", 0) == 0);

    std::vector<std::wstring> comps = path_components(L"C:\\Foo\\Bar");
    CHECK(comps.size() == 3 && comps[0] == L"C:" && comps[1] == L"Foo" && comps[2] == L"Bar");
    std::vector<std::wstring> parts = split_char(L"a;;b;c;", L';');
    CHECK(parts.size() == 3 && parts[0] == L"a" && parts[2] == L"c");
    CHECK(trim_ws(L"  hi \t\r\n") == L"hi");
}

void test_rules_parsing()
{
    const std::wstring builtin_ini =
        L"; Version: 261121\r\n"
        L"[Temp Test *]\r\n"
        L"Id=test.temp\r\n"
        L"Category=Windows\r\n"
        L"Risk=safe\r\n"
        L"Default=on\r\n"
        L"AllowSystem=on\r\n"
        L"Description=Temp files.\r\n"
        L"FileKey1=%Temp%|*|REMOVESELF\r\n"
        L"RegKey2=HKCU\\Software\\Test|Value\r\n"
        L"RegKey1=HKCU\\Software\\WholeKey\r\n"
        L"RegKey3=HKCU\\Software\\EmptyVal|\r\n"
        L"ExcludeKey1=FILE|%Temp%\\Keep|important.txt\r\n"
        L"ExcludeKey2=PATH|%Temp%\\KeepDir|*.bak\r\n"
        L"ExcludeKey3=REG|HKCU\\Software\\Test\\Keep\r\n";
    std::vector<Rule> rules;
    int invalid = 0;
    std::vector<std::wstring> warnings;
    parse_rules_document(builtin_ini, RuleSource::Builtin, rules, &invalid, &warnings);
    CHECK(rules.size() == 1);
    CHECK(invalid == 0);
    CHECK(warnings.empty());
    if (rules.size() == 1) {
        const Rule& r = rules[0];
        CHECK(r.id == L"builtin:test.temp");
        CHECK(r.section == L"Temp Test");
        CHECK(r.display_name == L"Temp Test");
        CHECK(r.source == RuleSource::Builtin);
        CHECK(r.risk == RiskClass::Safe);
        CHECK(r.explicit_risk);
        CHECK(r.default_on);
        CHECK(r.allow_system);
        CHECK(!r.allow_shallow);
        CHECK(r.description == L"Temp files.");
        CHECK(r.category == L"Windows");
        CHECK(r.group == L"Windows");
        CHECK(r.file_keys.size() == 1);
        if (r.file_keys.size() == 1) {
            CHECK(r.file_keys[0].dir == L"%Temp%");
            CHECK(r.file_keys[0].patterns.size() == 1 && r.file_keys[0].patterns[0] == L"*");
            CHECK(r.file_keys[0].remove_self);
            CHECK(r.file_keys[0].recurse);
        }
        CHECK(r.reg_keys.size() == 3);
        if (r.reg_keys.size() == 3) {
            CHECK(r.reg_keys[0].path == L"HKCU\\Software\\Test");
            CHECK(r.reg_keys[0].value == L"Value");
            CHECK(r.reg_keys[0].value_only);
            CHECK(r.reg_keys[1].path == L"HKCU\\Software\\WholeKey");
            CHECK(!r.reg_keys[1].value_only);
            CHECK(r.reg_keys[2].path == L"HKCU\\Software\\EmptyVal");
            CHECK(!r.reg_keys[2].value_only);
        }
        CHECK(r.excludes.size() == 3);
        if (r.excludes.size() == 3) {
            CHECK(r.excludes[0].kind == ExcludeKey::Kind::File);
            CHECK(r.excludes[0].path == L"%Temp%\\Keep");
            CHECK(r.excludes[0].pattern == L"important.txt");
            CHECK(r.excludes[1].kind == ExcludeKey::Kind::Path);
            CHECK(r.excludes[1].pattern == L"*.bak");
            CHECK(r.excludes[2].kind == ExcludeKey::Kind::Reg);
            CHECK(r.excludes[2].path == L"HKCU\\Software\\Test\\Keep");
        }
    }

    // External Winapp2 entries ignore trust keys and never default on.
    const std::wstring ext_ini =
        L"[Ext App *]\r\n"
        L"LangSecRef=3022\r\n"
        L"Id=ignored\r\n"
        L"Risk=safe\r\n"
        L"Default=on\r\n"
        L"Description=should ignore\r\n"
        L"Category=Windows\r\n"
        L"AllowSystem=on\r\n"
        L"Warning=Be careful\r\n"
        L"Detect=HKCU\\Software\\NoSuchKeyLightCleaner\r\n"
        L"FileKey1=%AppData%\\ExtApp\\Cache|*|RECURSE\r\n"
        L"UnknownKey=whatever\r\n";
    rules.clear();
    invalid = 0;
    parse_rules_document(ext_ini, RuleSource::Winapp2, rules, &invalid, nullptr);
    CHECK(rules.size() == 1 && invalid == 0);
    if (rules.size() == 1) {
        const Rule& r = rules[0];
        CHECK(r.id == L"winapp2:Ext App");
        CHECK(r.source == RuleSource::Winapp2);
        CHECK(!r.explicit_risk);
        CHECK(!r.default_on);
        CHECK(r.description.empty());
        CHECK(!r.allow_system);
        CHECK(r.category == L"Internet");
        CHECK(r.group == L"Internet");
        CHECK(r.warning == L"Be careful");
        CHECK(r.has_warning);
        CHECK(r.detects.size() == 1);
        if (r.detects.size() == 1) {
            CHECK(!r.detects[0].is_file);
            CHECK(r.detects[0].target == L"HKCU\\Software\\NoSuchKeyLightCleaner");
        }
        // External rules skip duplicated display_name/raw strings but keep the
        // same user-visible labels through the pure helpers.
        CHECK(r.display_name.empty());
        CHECK(rule_label_text(r) == L"Ext App");
        CHECK(r.file_keys.size() == 1);
        if (r.file_keys.size() == 1) {
            CHECK(r.file_keys[0].raw.empty());
            CHECK(file_key_text(r.file_keys[0]) == L"%AppData%\\ExtApp\\Cache|*|RECURSE");
        }
    }

    // Custom rules honor Risk/Default/Description/Category.
    const std::wstring custom_ini =
        L"[My Rule *]\r\n"
        L"Risk=safe\r\n"
        L"Default=on\r\n"
        L"Description=Mine\r\n"
        L"Category=Utilities\r\n"
        L"Section=My Group\r\n"
        L"FileKey1=%LocalAppData%\\MyApp\\Cache|*|RECURSE\r\n";
    rules.clear();
    parse_rules_document(custom_ini, RuleSource::Custom, rules, &invalid, nullptr);
    CHECK(rules.size() == 1);
    if (rules.size() == 1) {
        const Rule& r = rules[0];
        CHECK(r.id == L"custom:My Rule");
        CHECK(r.risk == RiskClass::Safe);
        CHECK(r.explicit_risk);
        CHECK(r.default_on);
        CHECK(r.description == L"Mine");
        CHECK(r.category == L"Utilities");
        CHECK(r.group == L"My Group");
    }

    // Games section and LangSecRef fallbacks.
    const std::wstring games_ini =
        L"[My Game *]\r\n"
        L"Section=Games\r\n"
        L"FileKey1=%LocalAppData%\\MyGame\\Cache|*|RECURSE\r\n";
    rules.clear();
    parse_rules_document(games_ini, RuleSource::Winapp2, rules, &invalid, nullptr);
    CHECK(rules.size() == 1);
    if (rules.size() == 1) {
        CHECK(rules[0].category == L"Games");
        CHECK(rules[0].group == L"Games");
    }

    const std::wstring browser_ini =
        L"[Some Browser Entry *]\r\n"
        L"LangSecRef=3029\r\n"
        L"Section=Some Browser Group\r\n"
        L"FileKey1=%AppData%\\SomeBrowser\\Cache|*|RECURSE\r\n";
    rules.clear();
    parse_rules_document(browser_ini, RuleSource::Winapp2, rules, &invalid, nullptr);
    CHECK(rules.size() == 1);
    if (rules.size() == 1) {
        CHECK(rules[0].category == L"Browsers");
        CHECK(rules[0].group == L"Some Browser Group");
    }

    const std::wstring unknown_ref_ini =
        L"[Mystery *]\r\n"
        L"LangSecRef=9999\r\n"
        L"FileKey1=%AppData%\\Mystery\\Cache|*|RECURSE\r\n";
    rules.clear();
    parse_rules_document(unknown_ref_ini, RuleSource::Winapp2, rules, &invalid, nullptr);
    CHECK(rules.size() == 1);
    if (rules.size() == 1) {
        CHECK(rules[0].category == L"Applications");
        CHECK(rules[0].group == L"Applications");
    }

    // Rules without actions are invalid and skipped.
    rules.clear();
    invalid = 0;
    parse_rules_document(L"[No Actions *]\r\nLangSecRef=3021\r\nDetectFile=%TEMP%\r\n",
                         RuleSource::Winapp2, rules, &invalid, nullptr);
    CHECK(rules.empty());
    CHECK(invalid == 1);

    CHECK(std::wstring(lang_sec_ref_name(3001)) == L"Internet Explorer");
    CHECK(std::wstring(lang_sec_ref_name(3006)) == L"Microsoft Edge");
    CHECK(std::wstring(lang_sec_ref_name(3031)) == L"Microsoft Store");
    CHECK(std::wstring(lang_sec_ref_name(3044)) == L"Avira Secure Browser");
    CHECK(lang_sec_ref_name(3041) == nullptr);
    CHECK(lang_sec_ref_name(999) == nullptr);
    CHECK(std::wstring(lang_sec_ref_category(3029)) == L"Browsers");
    CHECK(std::wstring(lang_sec_ref_category(3025)) == L"Windows");
    CHECK(std::wstring(lang_sec_ref_category(3022)) == L"Internet");
    CHECK(std::wstring(lang_sec_ref_category(3024)) == L"Utilities");
    CHECK(std::wstring(lang_sec_ref_category(3021)) == L"Applications");
    CHECK(category_order(L"Windows") == 0);
    CHECK(category_order(L"Browsers") == 1);
    CHECK(category_order(L"Applications") == 2);
    CHECK(category_order(L"Internet") == 3);
    CHECK(category_order(L"Multimedia") == 4);
    CHECK(category_order(L"Utilities") == 5);
    CHECK(category_order(L"Games") == 6);
    CHECK(category_order(L"Custom") == 7);
    CHECK(category_order(L"Whatever") == 8);

    CHECK(make_rule_id(RuleSource::Winapp2, L"Foo") == L"winapp2:Foo");
    CHECK(make_rule_id(RuleSource::Builtin, L"Foo") == L"builtin:Foo");
    CHECK(make_rule_id(RuleSource::Custom, L"Foo") == L"custom:Foo");
    CHECK(make_rule_id(RuleSource::Winapp3, L"Foo") == L"winapp3:Foo");
}

void test_detection()
{
    Rule r;
    CHECK(evaluate_rule_detection(r)); // no conditions -> detected

    r = Rule();
    r.detects.push_back(DetectKey{true, L"%TEMP%"});
    CHECK(evaluate_rule_detection(r));

    r = Rule();
    r.detects.push_back(DetectKey{true, L"%TEMP%\\LightCleanerNoSuchFile_zzz_98765.txt"});
    CHECK(!evaluate_rule_detection(r));

    r = Rule();
    r.detects.push_back(DetectKey{true, L"%TEMP%\\LightCleanerNoSuchFile_*.txt"});
    CHECK(!evaluate_rule_detection(r));

    r = Rule();
    r.detects.push_back(DetectKey{true, L"%WinDir%\\System32\\kernel*.dll"});
    CHECK(evaluate_rule_detection(r));

    r = Rule();
    r.detects.push_back(DetectKey{false, L"HKCU\\Software\\Microsoft"});
    CHECK(evaluate_rule_detection(r));

    r = Rule();
    r.detects.push_back(DetectKey{false, L"HKCU\\Software\\LightCleanerNoSuchKey_98765"});
    CHECK(!evaluate_rule_detection(r));

    r = Rule();
    r.detect_os.push_back(L"Windows10");
    r.detect_os.push_back(L"Windows11");
    CHECK(evaluate_rule_detection(r));

    r = Rule();
    r.detect_os.push_back(L"Windows7");
    CHECK(!evaluate_rule_detection(r));

    r = Rule();
    r.detect_os.push_back(L"Windows10");
    r.detect_os.push_back(L"Windows11");
    r.detects.push_back(DetectKey{true, L"%TEMP%\\LightCleanerNoSuchFile_zzz_98765.txt"});
    CHECK(!evaluate_rule_detection(r));

    r = Rule();
    r.special_detect = L"DET_UNKNOWN_TOKEN_XYZ";
    CHECK(!evaluate_rule_detection(r));

    r = Rule();
    r.special_detect = L"DET_SAFARI";
    CHECK(!evaluate_rule_detection(r));

    r = Rule();
    r.special_detect = L"DET_UNKNOWN_TOKEN_XYZ";
    r.detects.push_back(DetectKey{true, L"%TEMP%"});
    CHECK(evaluate_rule_detection(r));

    std::vector<Rule> rules(2);
    rules[0] = Rule();
    rules[1] = Rule();
    rules[1].detects.push_back(DetectKey{true, L"%TEMP%"});
    rules[1].reg_keys.push_back(RegKey{L"HKLM\\Software\\Vendor\\App", L"", false, L""});
    int detected = evaluate_all_detections(rules);
    CHECK(detected == 2);
    CHECK(rules[0].detected);
    CHECK(rules[1].detected);
    CHECK(!rules[0].needs_admin);
    CHECK(rules[1].needs_admin);
}

void test_classifier()
{
    CHECK(classify_ini(L"[Chrome Cookies *]\r\nLangSecRef=3029\r\n"
                       L"FileKey1=%LocalAppData%\\Google\\Chrome\\User Data\\Default\\Network|Cookies*|RECURSE\r\n") ==
          RiskClass::Session);
    CHECK(classify_ini(L"[Chrome Storage *]\r\nLangSecRef=3029\r\n"
                       L"FileKey1=%LocalAppData%\\Google\\Chrome\\User Data\\Default\\Local Storage|*|RECURSE\r\n") ==
          RiskClass::Session);
    CHECK(classify_ini(L"[Chrome Storage 2 *]\r\nLangSecRef=3029\r\n"
                       L"FileKey1=%LocalAppData%\\Google\\Chrome\\User Data\\Default\\IndexedDB|*|RECURSE\r\n") ==
          RiskClass::Session);
    CHECK(classify_ini(L"[Chrome Logins *]\r\nLangSecRef=3029\r\n"
                       L"FileKey1=%LocalAppData%\\Google\\Chrome\\User Data\\Default|Login Data\r\n") ==
          RiskClass::Session);
    CHECK(classify_ini(L"[Chrome State *]\r\nLangSecRef=3029\r\n"
                       L"FileKey1=%LocalAppData%\\Google\\Chrome\\User Data|Local State\r\n") ==
          RiskClass::Session);
    CHECK(classify_ini(L"[Spotify Login *]\r\n"
                       L"FileKey1=%AppData%\\Spotify\\users\\*|*|RECURSE\r\n") == RiskClass::Session);
    CHECK(classify_ini(L"[Steam Userdata *]\r\n"
                       L"FileKey1=%LocalAppData%\\Steam\\userdata|*|RECURSE\r\n") == RiskClass::Session);
    CHECK(classify_ini(L"[Steam Config *]\r\n"
                       L"FileKey1=%AppData%\\Steam\\config|*|RECURSE\r\n") == RiskClass::Session);
    CHECK(classify_ini(L"[Discord Storage *]\r\n"
                       L"FileKey1=%AppData%\\Discord\\Local Storage|*|RECURSE\r\n") == RiskClass::Session);
    CHECK(classify_ini(L"[Discord DB *]\r\n"
                       L"FileKey1=%AppData%\\Discord\\IndexedDB|*|RECURSE\r\n") == RiskClass::Session);
    CHECK(classify_ini(L"[Telegram Data *]\r\n"
                       L"FileKey1=%AppData%\\Telegram Desktop\\tdata|*|RECURSE\r\n") == RiskClass::Session);
    CHECK(classify_ini(L"[WhatsApp Data *]\r\n"
                       L"FileKey1=%AppData%\\WhatsApp\\session|*|RECURSE\r\n") == RiskClass::Session);
    CHECK(classify_ini(L"[OneDrive Settings *]\r\n"
                       L"FileKey1=%LocalAppData%\\Microsoft\\OneDrive\\settings|*|RECURSE\r\n") ==
          RiskClass::Session);
    CHECK(classify_ini(L"[Cookie Thing *]\r\n"
                       L"FileKey1=%LocalAppData%\\FooApp\\Bar|*.dat\r\n") == RiskClass::Session);
    CHECK(classify_ini(L"[Saved Passwords Thing *]\r\n"
                       L"FileKey1=%LocalAppData%\\FooApp\\Bar|*.dat\r\n") == RiskClass::Session);

    CHECK(classify_ini(L"[Unnamed App *]\r\n"
                       L"FileKey1=%LocalAppData%\\UnnamedApp\\Cache|*|RECURSE\r\n") ==
          RiskClass::Privacy);
    // Rebuildable-sounding external entries become Safe when no fingerprint
    // matched: Winapp2 "Caches", "Logs", "Telemetry" etc. join level 1 and are
    // deleted permanently (no Recycle Bin round-trip for rebuildable data).
    CHECK(classify_ini(L"[Google Chrome Caches *]\r\n"
                       L"FileKey1=%LocalAppData%\\Google\\Chrome\\User Data\\*\\*Cache*|*|REMOVESELF\r\n") ==
          RiskClass::Safe);
    CHECK(classify_ini(L"[Microsoft Edge Telemetry *]\r\n"
                       L"FileKey1=%LocalAppData%\\Microsoft\\Edge\\User Data\\*\\*Cache*|*|REMOVESELF\r\n") ==
          RiskClass::Safe);
    CHECK(classify_ini(L"[Windows Error Reporting *]\r\n"
                       L"FileKey1=%LocalAppData%\\Microsoft\\Windows\\WER\\ReportQueue|*|RECURSE\r\n") ==
          RiskClass::Safe);
    // Warning=, history fingerprints and user-content targets still block Safe.
    CHECK(classify_ini(L"[Cached History *]\r\nWarning=Careful\r\n"
                       L"FileKey1=%LocalAppData%\\Foo\\Cache|*|RECURSE\r\n") == RiskClass::Privacy);
    CHECK(classify_ini(L"[Cache History *]\r\n"
                       L"FileKey1=%LocalAppData%\\Foo\\Cache|History\r\n") == RiskClass::Privacy);
    CHECK(classify_ini(L"[Docs Cache *]\r\n"
                       L"FileKey1=%USERPROFILE%\\Documents\\Foo\\Cache|*|RECURSE\r\n") ==
          RiskClass::Aggressive);
    CHECK(classify_ini(L"[Chrome History *]\r\nLangSecRef=3029\r\n"
                       L"FileKey1=%LocalAppData%\\Google\\Chrome\\User Data\\Default|History\r\n") ==
          RiskClass::Privacy);
    CHECK(classify_ini(L"[Firefox Places *]\r\nLangSecRef=3026\r\n"
                       L"FileKey1=%AppData%\\Mozilla\\Firefox\\Profiles\\*|places.sqlite*\r\n") ==
          RiskClass::Privacy);
    CHECK(classify_ini(L"[Recycle Bin *]\r\n"
                       L"FileKey1=%SystemDrive%\\$Recycle.Bin|*|RECURSE\r\n") ==
          RiskClass::Aggressive);
    CHECK(classify_ini(L"[App Config *]\r\n"
                       L"FileKey1=%AppData%\\FooApp|Preferences\r\n") == RiskClass::Aggressive);
    CHECK(classify_ini(L"[Docs Cleaner *]\r\n"
                       L"FileKey1=%USERPROFILE%\\Documents|*|RECURSE\r\n") ==
          RiskClass::Aggressive);
    CHECK(classify_ini(L"[Docs Cache *]\r\n"
                       L"FileKey1=%USERPROFILE%\\Documents\\SomeApp\\Cache|*|RECURSE\r\n") ==
          RiskClass::Aggressive);

    // Builtin explicit risk wins over fingerprints.
    CHECK(classify_ini(L"[Chrome Cache *]\r\nRisk=safe\r\nDefault=on\r\n"
                       L"FileKey1=%LocalAppData%\\Google\\Chrome\\User Data\\Default\\Cache|*|RECURSE\r\n",
                       RuleSource::Builtin) == RiskClass::Safe);

    // Builtin without explicit risk falls back to Safe, unless it has a warning.
    CHECK(classify_ini(L"[Plain *]\r\n"
                       L"FileKey1=%LocalAppData%\\PlainApp\\Logs|*.log\r\n",
                       RuleSource::Builtin) == RiskClass::Safe);
    CHECK(classify_ini(L"[Warned *]\r\nWarning=Be careful\r\n"
                       L"FileKey1=%LocalAppData%\\PlainApp\\Logs|*.log\r\n",
                       RuleSource::Builtin) == RiskClass::Privacy);

    // Winapp3 is always aggressive.
    CHECK(classify_ini(L"[Some App *]\r\n"
                       L"FileKey1=%LocalAppData%\\SomeApp\\Cache|*|RECURSE\r\n",
                       RuleSource::Winapp3) == RiskClass::Aggressive);

    // Fingerprint helpers.
    CHECK(session_fingerprint_match(L"C:\\x\\Cookies"));
    CHECK(session_fingerprint_match(L"C:\\x\\Login Data"));
    CHECK(session_fingerprint_match(L"C:\\x\\Local State"));
    CHECK(session_fingerprint_match(L"C:\\x\\Local Storage"));
    CHECK(session_fingerprint_match(L"C:\\x\\LevelDB\\000003.log"));
    CHECK(session_fingerprint_match(L"C:\\x\\key4.db"));
    CHECK(session_fingerprint_match(L"C:\\Users\\A\\AppData\\Roaming\\Spotify\\users\\abc"));
    CHECK(session_fingerprint_match(L"C:\\Users\\A\\AppData\\Local\\Steam\\userdata\\1"));
    CHECK(!session_fingerprint_match(L"C:\\Foo\\Cache\\data_0"));
    CHECK(!session_fingerprint_match(L"C:\\Foo\\Sessions\\data"));
    CHECK(session_fingerprint_match(
        L"C:\\Users\\A\\AppData\\Local\\Google\\Chrome\\User Data\\Default\\Sessions\\x"));
    CHECK(!session_fingerprint_match(L"C:\\x\\places.sqlite"));
    CHECK(privacy_fingerprint_match(L"C:\\x\\places.sqlite"));
    CHECK(privacy_fingerprint_match(L"C:\\x\\History"));
    CHECK(privacy_fingerprint_match(L"C:\\x\\Top Sites"));
    CHECK(privacy_fingerprint_match(L"C:\\x\\JumpList"));
    CHECK(!privacy_fingerprint_match(L"C:\\x\\thumbcache_128.db"));
    CHECK(aggressive_fingerprint_match(L"C:\\$Recycle.Bin|*|RECURSE"));
    CHECK(aggressive_fingerprint_match(L"C:\\Users\\X\\AppData\\Local\\Foo\\Preferences"));
    CHECK(aggressive_fingerprint_match(L"%USERPROFILE%\\Documents|*|RECURSE"));
    CHECK(aggressive_fingerprint_match(L"%USERPROFILE%\\Desktop|*"));
    CHECK(!aggressive_fingerprint_match(L"%LOCALAPPDATA%\\Google\\Chrome\\User Data\\Default\\Cache|*|RECURSE"));
    CHECK(aggressive_fingerprint_match(
        L"reg:hkcu\\software\\microsoft\\windows\\currentversion\\explorer\\fileexts"));
    CHECK(aggressive_fingerprint_match(
        L"reg:hkcu\\software\\microsoft\\windows\\currentversion\\shell extensions\\cached"));
    CHECK(aggressive_fingerprint_match(
        L"reg:hkcu\\software\\microsoft\\windows\\currentversion\\explorer\\taskband|favoriteschanges"));
    CHECK(aggressive_fingerprint_match(
        L"reg:hkcu\\software\\microsoft\\windows\\currentversion\\explorer\\streams"));
    CHECK(aggressive_fingerprint_match(
        L"reg:hkcu\\software\\microsoft\\windows\\currentversion\\explorer\\startpage2|programscache"));
    CHECK(aggressive_fingerprint_match(
        L"reg:hkcu\\software\\microsoft\\windows\\currentversion\\ufh\\shc"));
    CHECK(aggressive_fingerprint_match(
        L"reg:hkcu\\software\\classes\\local settings\\software\\microsoft\\windows\\shell\\bagmru"));
    CHECK(aggressive_fingerprint_match(
        L"reg:hkcu\\software\\microsoft\\windows\\currentversion\\explorer\\comdlg32"));
    CHECK(aggressive_fingerprint_match(
        L"%LOCALAPPDATA%\\Packages\\MicrosoftWindows.Client.CBS_cw5n1h2txyewy\\LocalState\\EBWebview|*|RECURSE"));
    CHECK(aggressive_fingerprint_match(
        L"reg:hkcu\\software\\classes\\mime\\database\\content type"));
    CHECK(classify_ini(L"[Windows Subsystems *]\r\n"
                       L"RegKey1=HKCU\\Software\\Classes\\MIME\\Database\\Content Type\r\n") ==
          RiskClass::Aggressive);
    CHECK(classify_ini(L"[Microsoft Edge Bookmark Favicons *]\r\n"
                       L"FileKey1=%LocalAppData%\\Microsoft\\Edge*\\User Data\\*|favicons*\r\n") ==
          RiskClass::Aggressive);
    CHECK(classify_ini(L"[Microsoft Edge Bookmark Backups *]\r\n"
                       L"FileKey1=%LocalAppData%\\Microsoft\\Edge*\\User Data\\*|Bookmarks.bak\r\n") ==
          RiskClass::Aggressive);
    CHECK(classify_ini(L"[Google Chrome Bookmark Favicons *]\r\n"
                       L"FileKey1=%LocalAppData%\\Google\\Chrome*\\User Data\\*|favicons*\r\n") ==
          RiskClass::Aggressive);
    // Any browser/engine rule touching favicons or bookmarks is Aggressive.
    CHECK(classify_ini(L"[Mozilla Firefox Bookmark Favicons *]\r\n"
                       L"FileKey1=%AppData%\\Mozilla\\Firefox\\Profiles\\*|favicons*\r\n") ==
          RiskClass::Aggressive);
    CHECK(classify_ini(L"[Sleipnir Bookmark Backups *]\r\n"
                       L"FileKey1=%AppData%\\Fenrir Inc\\Sleipnir5\\setting\\client|favorite*.bak\r\n") ==
          RiskClass::Aggressive);
    CHECK(classify_ini(L"[Dooble *]\r\n"
                       L"FileKey1=%SystemDrive%\\Dooble\\*\\.dooble|favicons.fb;history.db\r\n") ==
          RiskClass::Aggressive);
    CHECK(classify_ini(L"[Some WebView App *]\r\n"
                       L"FileKey1=%LocalAppData%\\SomeApp\\EBWebView\\Default|History;Bookmarks.bak;favicons*\r\n") ==
          RiskClass::Aggressive);
    CHECK(classify_ini(L"[Windows Shell *]\r\n"
                       L"RegKey1=HKCU\\Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\FileExts\r\n") ==
          RiskClass::Aggressive);

    std::vector<Rule> rules;
    int invalid = 0;
    parse_rules_document(L"[Chrome Cookies *]\r\nLangSecRef=3029\r\n"
                         L"FileKey1=%LocalAppData%\\Google\\Chrome\\User Data\\Default\\Network|Cookies*\r\n",
                         RuleSource::Winapp2, rules, &invalid, nullptr);
    classify_all_rules(rules);
    CHECK(rules.size() == 1);
    if (rules.size() == 1) {
        CHECK(!rules[0].explicit_risk);
        CHECK(rules[0].risk == RiskClass::Session);
        std::vector<std::wstring> signals = rule_risk_signals(rules[0]);
        bool has_session_signal = false;
        for (const std::wstring& s : signals) {
            if (contains_ci(s, L"session"))
                has_session_signal = true;
        }
        CHECK(has_session_signal);
    }
}

void test_session_guard()
{
    std::vector<Rule> parsed;
    int invalid = 0;
    parse_rules_document(L"[Builtin Safe *]\r\nId=b.safe\r\nRisk=safe\r\nDefault=on\r\n"
                         L"FileKey1=%TEMP%\\LC_Test|*.tmp\r\n"
                         L"[Builtin Privacy *]\r\nId=b.priv\r\nRisk=privacy\r\nDefault=on\r\n"
                         L"FileKey1=%TEMP%\\LC_Test2|*.tmp\r\n",
                         RuleSource::Builtin, parsed, &invalid, nullptr);
    CHECK(parsed.size() == 2);
    if (parsed.size() == 2) {
        CHECK(rule_initially_checked(parsed[0]));
        CHECK(!parsed[1].default_on);
        CHECK(!rule_initially_checked(parsed[1]));
    }

    Rule builtin_safe = make_rule(L"builtin:safe", L"Builtin Safe", RiskClass::Safe, RuleSource::Builtin);
    builtin_safe.default_on = true;
    Rule builtin_privacy = make_rule(L"builtin:priv", L"Builtin Privacy", RiskClass::Privacy, RuleSource::Builtin);
    builtin_privacy.default_on = true;
    Rule custom_safe = make_rule(L"custom:safe", L"Custom Safe", RiskClass::Safe, RuleSource::Custom);
    custom_safe.default_on = true;
    Rule session = make_rule(L"winapp2:sess", L"Chrome Cookies", RiskClass::Session, RuleSource::Winapp2);
    session.default_on = true;
    Rule aggressive = make_rule(L"winapp2:aggr", L"Recycle Bin", RiskClass::Aggressive, RuleSource::Winapp2);
    Rule winapp3_safe = make_rule(L"winapp3:ws", L"Winapp3 Odd", RiskClass::Safe, RuleSource::Winapp3);

    CHECK(!rule_initially_checked(session));
    CHECK(!rule_initially_checked(custom_safe));
    CHECK(rule_blocked_by_guard(session, true));
    CHECK(!rule_blocked_by_guard(session, false));
    CHECK(!rule_blocked_by_guard(builtin_safe, true));

    std::vector<Rule> rules = { builtin_safe, builtin_privacy, custom_safe, session };
    std::vector<std::wstring> cleared = apply_session_guard_defaults(rules, true);
    CHECK(rules[0].default_on);
    CHECK(!rules[1].default_on);
    CHECK(!rules[2].default_on);
    CHECK(!rules[3].default_on);
    CHECK(cleared.size() == 3);

    std::wstring warning = session_guard_warning_text(session);
    CHECK(warning.find(L"Chrome Cookies") != std::wstring::npos);
    CHECK(warning.find(L"sign you out") != std::wstring::npos);

    rules.clear();
    rules.push_back(builtin_safe);
    rules.push_back(builtin_privacy);
    rules.push_back(custom_safe);
    rules.push_back(session);
    rules.push_back(aggressive);
    rules.push_back(winapp3_safe);

    std::vector<std::wstring> chosen = { L"builtin:safe", L"builtin:priv", L"winapp2:sess",
                                         L"winapp2:aggr", L"missing-id", L"winapp3:ws" };
    std::vector<std::wstring> violations = validate_unattended_rule_set(rules, chosen);
    CHECK(violations.size() == 4);
    bool found_session = false;
    bool found_aggr = false;
    bool found_unknown = false;
    for (const std::wstring& v : violations) {
        if (contains_ci(v, L"Chrome Cookies") && contains_ci(v, L"sign you out"))
            found_session = true;
        if (contains_ci(v, L"Recycle Bin") && contains_ci(v, L"aggressive"))
            found_aggr = true;
        if (contains_ci(v, L"missing-id") && contains_ci(v, L"unknown"))
            found_unknown = true;
    }
    CHECK(found_session);
    CHECK(found_aggr);
    CHECK(found_unknown);

    std::vector<std::wstring> schedule_ids = { L"builtin:safe", L"builtin:priv", L"winapp2:sess",
                                               L"builtin:safe", L"winapp2:aggr", L"winapp3:ws",
                                               L"custom:safe", L"missing-id", L"builtin:priv" };
    std::vector<std::wstring> kept = filter_schedule_rule_ids(rules, schedule_ids);
    CHECK(kept.size() == 3);
    if (kept.size() == 3) {
        CHECK(kept[0] == L"builtin:safe");
        CHECK(kept[1] == L"builtin:priv");
        CHECK(kept[2] == L"custom:safe");
    }

    for (const std::wstring& id : kept) {
        std::vector<std::wstring> single = { id };
        CHECK(validate_unattended_rule_set(rules, single).empty());
    }
}

void test_clean_plan()
{
    CHECK(!delete_target_block_reason(L"C:\\", false, false).empty());
    CHECK(!delete_target_block_reason(L"C:\\", true, false).empty());
    CHECK(!delete_target_block_reason(L"C:\\Windows", false, false).empty());
    CHECK(!delete_target_block_reason(L"%WinDir%", false, false).empty());
    CHECK(!delete_target_block_reason(L"%USERPROFILE%", false, false).empty());
    CHECK(!delete_target_block_reason(L"%APPDATA%", false, false).empty());
    CHECK(!delete_target_block_reason(L"%LOCALAPPDATA%", false, false).empty());
    CHECK(!delete_target_block_reason(L"%ProgramData%", false, false).empty());
    CHECK(!delete_target_block_reason(L"%ProgramFiles%", false, false).empty());
    CHECK(!delete_target_block_reason(L"%USERPROFILE%\\Documents", false, false).empty());
    CHECK(!delete_target_block_reason(L"%USERPROFILE%\\Desktop", false, false).empty());
    CHECK(!delete_target_block_reason(L"%USERPROFILE%\\Downloads", false, false).empty());
    CHECK(!delete_target_block_reason(L"%USERPROFILE%\\AppData", false, false).empty());
    CHECK(!delete_target_block_reason(L"%SystemDrive%\\Users", false, false).empty());
    CHECK(!delete_target_block_reason(L"%SystemDrive%\\Users\\SomeOtherUser", false, false).empty());
    CHECK(!delete_target_block_reason(L"%LOCALAPPDATA%\\..", false, false).empty());
    CHECK(!delete_target_block_reason(L"%LOCALAPPDATA%\\Temp\\..\\..\\..\\..\\..", false, false).empty());
    CHECK(!delete_target_block_reason(L"%WinDir%\\Temp\\..", false, false).empty());
    CHECK(!delete_target_block_reason(L"%SystemDrive%\\Temp", false, false).empty());
    CHECK(!delete_target_block_reason(L"relative\\path", false, false).empty());
    CHECK(!delete_target_block_reason(L"", false, false).empty());
    CHECK(!delete_target_block_reason(L"%DEFINITELY_NOT_A_VAR_LC%\\Foo\\Bar", false, false).empty());
    CHECK(!delete_target_block_reason(L"C:\\Windows\\*", false, false).empty());

    CHECK(delete_target_block_reason(L"%LOCALAPPDATA%\\Temp\\LightCleanerTestDir", false, false).empty());
    CHECK(delete_target_block_reason(L"%WinDir%\\Temp\\LightCleanerTestDir", false, false).empty());
    CHECK(delete_target_block_reason(L"%SystemDrive%\\Temp", true, false).empty());
    CHECK(delete_target_block_reason(L"%ProgramFiles%\\Steam\\logs", false, false).empty());
    CHECK(delete_target_block_reason(L"%LOCALAPPDATA%\\Temp\\a\\..\\LightCleanerTestDir", false, false).empty());
    CHECK(!delete_target_block_reason(
              L"%LOCALAPPDATA%\\Packages\\MicrosoftWindows.Client.CBS_cw5n1h2txyewy\\LocalState\\EBWebview\\Default\\Cache",
              false, false)
              .empty());
    CHECK(!delete_target_block_reason(
              L"%LOCALAPPDATA%\\Packages\\MicrosoftWindows.Client.CBS_cw5n1h2txyewy\\AppData\\Local\\Foo",
              false, false)
              .empty());
    CHECK(!delete_target_block_reason(
              L"%LOCALAPPDATA%\\Packages\\Microsoft.Windows.ShellExperienceHost_cw5n1h2txyewy\\LocalCache\\Foo",
              false, false)
              .empty());

    CHECK(!registry_target_block_reason(L"").empty());
    CHECK(!registry_target_block_reason(L"HKCU").empty());
    CHECK(!registry_target_block_reason(L"HKCU\\Software").empty());
    CHECK(!registry_target_block_reason(L"HKLM\\SOFTWARE").empty());
    CHECK(!registry_target_block_reason(L"NOPE\\Foo\\Bar").empty());
    CHECK(registry_target_block_reason(L"HKCU\\Software\\Vendor").empty());
    CHECK(registry_target_block_reason(L"HKEY_CURRENT_USER\\Software\\Vendor").empty());
    CHECK(registry_target_block_reason(L"HKLM\\Software\\Vendor\\App").empty());
    CHECK(!registry_target_block_reason(
              L"HKCU\\Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\FileExts")
              .empty());
    CHECK(!registry_target_block_reason(
              L"HKCU\\Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\FileExts\\.mp3\\UserChoice")
              .empty());
    CHECK(!registry_target_block_reason(
              L"HKCU\\Software\\Microsoft\\Windows\\CurrentVersion\\Shell Extensions\\Cached")
              .empty());
    CHECK(!registry_target_block_reason(
              L"HKCU\\Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Taskband")
              .empty());
    CHECK(!registry_target_block_reason(
              L"HKCU\\Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Streams\\Desktop")
              .empty());
    CHECK(!registry_target_block_reason(
              L"HKCU\\Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\StartPage2")
              .empty());
    CHECK(!registry_target_block_reason(
              L"HKCU\\Software\\Microsoft\\Windows\\CurrentVersion\\UFH\\SHC")
              .empty());
    CHECK(registry_target_block_reason(
              L"HKCU\\Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\ComDlg32")
              .empty());
    CHECK(!registry_target_block_reason(
              L"HKCU\\Software\\Microsoft\\Windows\\CurrentVersion\\Explorer")
              .empty());
    CHECK(!registry_target_block_reason(
              L"HKCU\\Software\\Classes\\MIME\\Database\\Content Type")
              .empty());
    CHECK(!registry_target_block_reason(
              L"HKCU\\Software\\Classes\\.mp3\\OpenWithProgids")
              .empty());
    CHECK(!registry_target_block_reason(
              L"HKCU\\Software\\Classes\\Local Settings\\Software\\Microsoft\\Windows\\Shell\\BagMRU")
              .empty());
    CHECK(!registry_target_block_reason(
              L"HKCU\\Software\\Microsoft\\Windows\\ShellNoRoam\\Bags")
              .empty());
    CHECK(registry_target_block_reason(
              L"HKCU\\Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\FeatureUsage\\AppLaunch")
              .empty());

    Rule r = make_rule(L"winapp2:test", L"Test", RiskClass::Privacy, RuleSource::Winapp2);
    r.file_keys.push_back(FileKey{L"%TEMP%\\Foo", { L"*" }, true, false, L"%TEMP%\\Foo|*|RECURSE"});
    r.file_keys.push_back(FileKey{L"%LOCALAPPDATA%\\Google\\Chrome\\User Data\\Default\\Cache", { L"*" }, true, false, L""});
    r.reg_keys.push_back(RegKey{L"HKCU\\Software\\Vendor\\App", L"", false, L"HKCU\\Software\\Vendor\\App"});
    CHECK(validate_rule_targets(r).empty());
    CHECK(!rule_requires_admin(r));

    Rule bad = make_rule(L"winapp2:bad", L"Bad", RiskClass::Privacy, RuleSource::Winapp2);
    bad.file_keys.push_back(FileKey{L"%WinDir%", { L"*" }, true, false, L"%WinDir%|*|RECURSE"});
    std::vector<std::wstring> problems = validate_rule_targets(bad);
    CHECK(problems.size() == 1);
    if (!problems.empty()) {
        CHECK(problems[0].find(L"%WinDir%") != std::wstring::npos);
        CHECK(problems[0].find(L"protected") != std::wstring::npos);
    }

    Rule bad_reg = make_rule(L"winapp2:badreg", L"BadReg", RiskClass::Privacy, RuleSource::Winapp2);
    bad_reg.reg_keys.push_back(RegKey{L"HKCU\\Software", L"", false, L"HKCU\\Software"});
    CHECK(validate_rule_targets(bad_reg).size() == 1);

    // Wildcard dirs in FileKeys remain valid.
    Rule wildcard_rule = make_rule(L"builtin:wild", L"Wild", RiskClass::Safe, RuleSource::Builtin);
    wildcard_rule.file_keys.push_back(FileKey{L"%AppData%\\Discord*\\Cache", { L"*" }, true, false, L""});
    wildcard_rule.file_keys.push_back(FileKey{L"%LocalAppData%\\Google\\Chrome\\User Data\\*\\*Cache*", { L"*" }, true, false, L""});
    CHECK(validate_rule_targets(wildcard_rule).empty());

    Rule admin_reg = make_rule(L"winapp2:adminreg", L"AdminReg", RiskClass::Privacy, RuleSource::Winapp2);
    admin_reg.reg_keys.push_back(RegKey{L"HKLM\\Software\\Vendor\\App", L"", false, L""});
    CHECK(rule_requires_admin(admin_reg));

    Rule admin_file = make_rule(L"winapp2:adminfile", L"AdminFile", RiskClass::Privacy, RuleSource::Winapp2);
    admin_file.file_keys.push_back(FileKey{L"%WinDir%\\Temp\\Foo", { L"*" }, true, false, L""});
    CHECK(rule_requires_admin(admin_file));
    Rule admin_programdata = make_rule(L"winapp2:adminpd", L"AdminPD", RiskClass::Privacy, RuleSource::Winapp2);
    admin_programdata.file_keys.push_back(FileKey{L"%ProgramData%\\Vendor\\Cache", { L"*" }, true, false, L""});
    CHECK(rule_requires_admin(admin_programdata));

    Rule chrome_rule = make_rule(L"winapp2:chrome", L"Chrome", RiskClass::Privacy, RuleSource::Winapp2);
    chrome_rule.file_keys.push_back(FileKey{L"%LocalAppData%\\Google\\Chrome\\User Data\\Default", { L"Cookies*" }, false, false, L""});
    CHECK(browser_process_for_rule(chrome_rule) == L"chrome.exe");
    Rule edge_rule = make_rule(L"winapp2:edge", L"Edge", RiskClass::Privacy, RuleSource::Winapp2);
    edge_rule.file_keys.push_back(FileKey{L"%LocalAppData%\\Microsoft\\Edge\\User Data\\Default", { L"History" }, false, false, L""});
    CHECK(browser_process_for_rule(edge_rule) == L"msedge.exe");
    Rule ff_rule = make_rule(L"winapp2:ff", L"Firefox", RiskClass::Privacy, RuleSource::Winapp2);
    ff_rule.file_keys.push_back(FileKey{L"%AppData%\\Mozilla\\Firefox\\Profiles\\x", { L"places.sqlite" }, false, false, L""});
    CHECK(browser_process_for_rule(ff_rule) == L"firefox.exe");
    Rule temp_rule = make_rule(L"winapp2:temp", L"Temp", RiskClass::Safe, RuleSource::Winapp2);
    temp_rule.file_keys.push_back(FileKey{L"%TEMP%", { L"*" }, true, false, L""});
    CHECK(browser_process_for_rule(temp_rule).empty());
    CHECK(rule_blocked_by_running_browser(edge_rule, [](const std::wstring& exe) { return exe == L"msedge.exe"; }));
    CHECK(!rule_blocked_by_running_browser(edge_rule, [](const std::wstring&) { return false; }));
    CHECK(!rule_blocked_by_running_browser(temp_rule, [](const std::wstring&) { return true; }));

    Rule recycle = make_rule(L"winapp2:rb", L"RB", RiskClass::Aggressive, RuleSource::Winapp2);
    Rule safe_rule = make_rule(L"builtin:s", L"S", RiskClass::Safe, RuleSource::Builtin);
    Rule session_rule = make_rule(L"winapp2:sess", L"Sess", RiskClass::Session, RuleSource::Winapp2);
    CHECK(rule_prefers_recycle_bin(chrome_rule));
    CHECK(rule_prefers_recycle_bin(recycle));
    CHECK(!rule_prefers_recycle_bin(safe_rule));
    CHECK(!rule_prefers_recycle_bin(session_rule));
}

void test_exclusions()
{
    std::wstring err;
    CHECK(exclusion_line_valid(L"PATH|C:\\Foo\\Bar", err));
    CHECK(exclusion_line_valid(L"path|c:\\foo\\*.tmp", err));
    CHECK(exclusion_line_valid(L"REG|HKCU\\Software\\Foo", err));
    CHECK(exclusion_line_valid(L"REG|HKCU\\Software\\Foo|Value", err));
    CHECK(!exclusion_line_valid(L"FILE|C:\\Foo", err));
    CHECK(!exclusion_line_valid(L"PATH|", err));
    CHECK(!exclusion_line_valid(L"REG|NotAHive\\Foo", err));
    CHECK(!exclusion_line_valid(L"REG|HKCU", err));
    CHECK(!exclusion_line_valid(L"", err));
    CHECK(!exclusion_line_valid(L"no prefix here", err));

    CHECK(normalize_exclusion_line(L"  path|  C:\\Foo\\Bar  ") == L"PATH|C:\\Foo\\Bar");
    CHECK(normalize_exclusion_line(L"reg|HKCU\\Software\\Foo") == L"REG|HKCU\\Software\\Foo");

    std::vector<std::wstring> ex = { L"PATH|C:\\Foo\\Bar", L"PATH|%TEMP%\\SkipMe",
                                     L"PATH|C:\\Users\\*\\AppData\\Local\\WildDir",
                                     L"PATH|C:\\Foo\\*.log" };
    CHECK(user_excludes_path(ex, L"C:\\Foo\\Bar\\baz.txt"));
    CHECK(user_excludes_path(ex, L"C:\\Foo\\Bar"));
    CHECK(!user_excludes_path(ex, L"C:\\Foo\\BarBaz\\x"));
    CHECK(user_excludes_path(ex, expand_env_vars(L"%TEMP%") + L"\\SkipMe\\a.tmp"));
    CHECK(!user_excludes_path(ex, L"C:\\Other\\File.txt"));
    CHECK(user_excludes_path(ex, L"C:\\Users\\Alice\\AppData\\Local\\WildDir\\file.dat"));
    CHECK(user_excludes_path(ex, L"C:\\Users\\Alice\\AppData\\Local\\WildDir\\sub\\file.dat"));
    CHECK(!user_excludes_path(ex, L"C:\\Users\\Alice\\AppData\\Local\\OtherDir\\file.dat"));
    CHECK(user_excludes_path(ex, L"C:\\Foo\\debug.log"));
    CHECK(!user_excludes_path(ex, L"C:\\Foo\\debug.txt"));

    std::vector<std::wstring> rex = { L"REG|HKCU\\Software\\Foo", L"REG|HKCU\\Software\\Bar|Secret" };
    CHECK(user_excludes_reg(rex, L"HKCU\\Software\\Foo", L"", false));
    CHECK(user_excludes_reg(rex, L"HKCU\\Software\\Foo\\Child", L"x", true));
    CHECK(user_excludes_reg(rex, L"HKCU\\Software\\Foo\\Child", L"", false));
    CHECK(!user_excludes_reg(rex, L"HKCU\\Software\\FooBar", L"", false));
    CHECK(user_excludes_reg(rex, L"HKCU\\Software\\Bar", L"Secret", true));
    CHECK(!user_excludes_reg(rex, L"HKCU\\Software\\Bar", L"Other", true));
    CHECK(!user_excludes_reg(rex, L"HKCU\\Software\\Bar\\Child", L"Secret", true));
    CHECK(user_excludes_reg(rex, L"HKCU\\Software\\Bar", L"", false));
    CHECK(!user_excludes_reg(rex, L"HKCU\\Software\\Bar\\Child", L"", false));

    Rule rule = make_rule(L"winapp2:exc", L"Exc", RiskClass::Privacy, RuleSource::Winapp2);
    ExcludeKey file_ex;
    file_ex.kind = ExcludeKey::Kind::File;
    file_ex.path = L"%TEMP%\\Keep";
    file_ex.pattern = L"important.txt";
    rule.excludes.push_back(file_ex);
    ExcludeKey path_ex;
    path_ex.kind = ExcludeKey::Kind::Path;
    path_ex.path = L"%TEMP%\\KeepDir";
    path_ex.pattern = L"*.bak";
    rule.excludes.push_back(path_ex);
    ExcludeKey path_wild;
    path_wild.kind = ExcludeKey::Kind::Path;
    path_wild.path = L"%TEMP%\\Wild*\\Cache";
    path_wild.pattern = L"*";
    rule.excludes.push_back(path_wild);

    std::wstring temp = expand_env_vars(L"%TEMP%");
    CHECK(rule_excludes_path(rule, temp + L"\\Keep\\important.txt"));
    CHECK(rule_excludes_path(rule, temp + L"\\Keep\\IMPORTANT.TXT"));
    CHECK(!rule_excludes_path(rule, temp + L"\\Keep\\other.txt"));
    CHECK(!rule_excludes_path(rule, temp + L"\\Keep\\Sub\\important.txt"));
    CHECK(rule_excludes_path(rule, temp + L"\\KeepDir\\sub\\data.bak"));
    CHECK(!rule_excludes_path(rule, temp + L"\\KeepDir\\sub\\data.dat"));
    CHECK(rule_excludes_path(rule, temp + L"\\WildApp\\Cache\\x.bin"));
    CHECK(rule_excludes_path(rule, temp + L"\\WildApp\\Cache\\Sub\\x.bin"));
    CHECK(!rule_excludes_path(rule, temp + L"\\OtherApp\\Cache\\x.bin"));

    Rule rule_reg = make_rule(L"winapp2:excreg", L"ExcReg", RiskClass::Privacy, RuleSource::Winapp2);
    ExcludeKey reg_ex;
    reg_ex.kind = ExcludeKey::Kind::Reg;
    reg_ex.path = L"HKCU\\Software\\Foo\\Keep";
    rule_reg.excludes.push_back(reg_ex);
    ExcludeKey reg_val;
    reg_val.kind = ExcludeKey::Kind::Reg;
    reg_val.path = L"HKCU\\Software\\Bar|Secret";
    rule_reg.excludes.push_back(reg_val);

    CHECK(rule_excludes_reg(rule_reg, L"HKCU\\Software\\Foo\\Keep", L"", false));
    CHECK(rule_excludes_reg(rule_reg, L"HKCU\\Software\\Foo\\Keep\\Child", L"v", true));
    CHECK(!rule_excludes_reg(rule_reg, L"HKCU\\Software\\Foo\\Other", L"", false));
    CHECK(rule_excludes_reg(rule_reg, L"HKCU\\Software\\Foo", L"", false));
    CHECK(rule_excludes_reg(rule_reg, L"HKCU\\Software\\Bar", L"Secret", true));
    CHECK(!rule_excludes_reg(rule_reg, L"HKCU\\Software\\Bar", L"Other", true));
    CHECK(rule_excludes_reg(rule_reg, L"HKCU\\Software\\Bar", L"", false));
    CHECK(!rule_excludes_reg(rule_reg, L"HKCU\\Software\\Bar\\Child", L"", false));
}

void test_real_data()
{
    std::wstring winapp2_text;
    if (!read_text_file(L"data\\winapp2.ini", winapp2_text) || winapp2_text.empty()) {
        CHECK(true); // data file not available in this working directory
        return;
    }
    std::wstring builtin_text;
    read_text_file(L"data\\builtin_rules.ini", builtin_text);

    RulesLoadResult result = load_all_rules(builtin_text, winapp2_text, L"", L"");
    CHECK_MSG(result.winapp2_entries >= 4000, std::to_wstring(result.winapp2_entries));
    CHECK_MSG(result.winapp2_entries <= 4200, std::to_wstring(result.winapp2_entries));
    CHECK(result.winapp2_version == L"261121");
    CHECK(result.detected_count >= 0);
    CHECK(result.parse_ms >= 0.0);
    CHECK(result.builtin_entries >= 25);
    CHECK(result.rules.size() >= static_cast<size_t>(result.winapp2_entries));
    CHECK(result.invalid_entries == 0);

    bool found_dotnet = false;
    int external_safe = 0;
    bool chrome_cookies_session = false;
    for (const Rule& rule : result.rules) {
        if (rule.section == L".NET Framework") {
            found_dotnet = true;
            CHECK(!rule.file_keys.empty() || !rule.reg_keys.empty());
        }
        if (rule.source != RuleSource::Builtin && !rule.explicit_risk && rule.risk == RiskClass::Safe) {
            // Only external entries whose name says rebuildable data (Caches,
            // Logs, Telemetry, ...) may be Safe, and never with a Warning.
            ++external_safe;
            std::wstring name = rule.section + L" " + rule.display_name;
            for (wchar_t& ch : name) {
                if (ch >= L'A' && ch <= L'Z')
                    ch = static_cast<wchar_t>(ch - L'A' + L'a');
            }
            const bool rebuildable_name =
                name.find(L"cache") != std::wstring::npos || name.find(L"temporary") != std::wstring::npos ||
                name.find(L"logs") != std::wstring::npos || name.find(L"log file") != std::wstring::npos ||
                name.find(L"telemetry") != std::wstring::npos || name.find(L"crash") != std::wstring::npos ||
                name.find(L"dump") != std::wstring::npos || name.find(L"thumbnail") != std::wstring::npos ||
                name.find(L"diagnostic") != std::wstring::npos || name.find(L"error reporting") != std::wstring::npos;
            CHECK_MSG(rebuildable_name && !rule.has_warning && rule.warning.empty(), rule.section);
        }
        if (rule.section == L"Google Chrome Web Browsing Cookies")
            chrome_cookies_session = (rule.risk == RiskClass::Session);
        if (rule.source != RuleSource::Builtin && !rule.explicit_risk) {
            // Cookie/password entries must always stay in the Session class.
            const std::wstring& sec = rule.section;
            if (sec.find(L"Cookies") != std::wstring::npos || sec.find(L"Passwords") != std::wstring::npos)
                CHECK_MSG(rule.risk == RiskClass::Session, sec);
        }
        if (rule.source == RuleSource::Builtin) {
            std::vector<std::wstring> problems = validate_rule_targets(rule);
            CHECK_MSG(problems.empty(), rule.section + L": " +
                      (problems.empty() ? std::wstring() : problems[0]));
        }
    }
    CHECK(found_dotnet);
    CHECK_MSG(external_safe > 10, std::to_wstring(external_safe));
    CHECK(chrome_cookies_session);
}

} // namespace

void test_rules()
{
    test_ini_parser();
    test_env_and_paths();
    test_rules_parsing();
    test_detection();
    test_classifier();
    test_session_guard();
    test_clean_plan();
    test_exclusions();
    test_real_data();
}
