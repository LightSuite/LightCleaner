#pragma once

#include <string>
#include <vector>

// Risk classification shared by built-in, custom and external rules.
enum class RiskClass { Safe = 0, Privacy = 1, Session = 2, Aggressive = 3 };

// Where a rule came from (drives default selection and gating).
enum class RuleSource { Builtin = 0, Winapp2 = 1, Custom = 2, Winapp3 = 3 };

inline const wchar_t* risk_class_key(RiskClass r)
{
    switch (r) {
    case RiskClass::Safe: return L"safe";
    case RiskClass::Privacy: return L"privacy";
    case RiskClass::Session: return L"session";
    case RiskClass::Aggressive: return L"aggressive";
    }
    return L"privacy";
}

inline const wchar_t* risk_class_label(RiskClass r)
{
    switch (r) {
    case RiskClass::Safe: return L"Safe";
    case RiskClass::Privacy: return L"Privacy";
    case RiskClass::Session: return L"Signs you out";
    case RiskClass::Aggressive: return L"Aggressive";
    }
    return L"Privacy";
}

inline const wchar_t* rule_source_key(RuleSource s)
{
    switch (s) {
    case RuleSource::Builtin: return L"builtin";
    case RuleSource::Winapp2: return L"winapp2";
    case RuleSource::Custom: return L"custom";
    case RuleSource::Winapp3: return L"winapp3";
    }
    return L"winapp2";
}

inline bool rule_source_from_key(const std::wstring& text, RuleSource& out)
{
    if (text == L"builtin") { out = RuleSource::Builtin; return true; }
    if (text == L"winapp2") { out = RuleSource::Winapp2; return true; }
    if (text == L"custom") { out = RuleSource::Custom; return true; }
    if (text == L"winapp3") { out = RuleSource::Winapp3; return true; }
    return false;
}

inline bool parse_risk_class(const std::wstring& text, RiskClass& out)
{
    if (text == L"safe") { out = RiskClass::Safe; return true; }
    if (text == L"privacy") { out = RiskClass::Privacy; return true; }
    if (text == L"session") { out = RiskClass::Session; return true; }
    if (text == L"aggressive") { out = RiskClass::Aggressive; return true; }
    return false;
}

// FileKeyN=<dir>|<pattern[;pattern...]>[|RECURSE][|REMOVESELF]
// The directory part may contain %ENV% variables and path wildcards.
struct FileKey {
    std::wstring dir;                    // expanded/raw directory expression
    std::vector<std::wstring> patterns;  // wildcard patterns ("*", "*.tmp", ...)
    bool recurse = false;
    bool remove_self = false;
    std::wstring raw;                    // original value for the details pane
};

// RegKeyN=<HIVE\key>[|<value>]. Empty/absent value deletes the whole key.
struct RegKey {
    std::wstring path;       // hive\subkey
    std::wstring value;      // value name when value_only is true
    bool value_only = false;
    std::wstring raw;
};

// ExcludeKeyN=FILE|<dir>|<pattern>
// ExcludeKeyN=PATH|<dir>|<pattern>
// ExcludeKeyN=REG|<key path>
struct ExcludeKey {
    enum class Kind { File, Path, Reg };
    Kind kind = Kind::File;
    std::wstring path;       // dir for File/Path, full key path for Reg
    std::wstring pattern;    // FILE/PATH only
    std::wstring raw;
};

// DetectN=<registry key>, DetectFileN=<path> (wildcards allowed in last segment).
struct DetectKey {
    bool is_file = false;
    std::wstring target;
};

// Human-readable original key expression for details/validation labels.
// Parsed rules no longer retain a duplicate copy of every key value.
inline std::wstring file_key_text(const FileKey& fk)
{
    if (!fk.raw.empty())
        return fk.raw;
    std::wstring text = fk.dir + L"|";
    for (size_t i = 0; i < fk.patterns.size(); ++i) {
        if (i)
            text += L";";
        text += fk.patterns[i];
    }
    if (fk.remove_self)
        text += L"|REMOVESELF";
    else if (fk.recurse)
        text += L"|RECURSE";
    return text;
}

inline std::wstring reg_key_text(const RegKey& rk)
{
    if (!rk.raw.empty())
        return rk.raw;
    if (rk.value_only && !rk.value.empty())
        return rk.path + L"|" + rk.value;
    return rk.path;
}

inline std::wstring exclude_key_text(const ExcludeKey& ex)
{
    if (!ex.raw.empty())
        return ex.raw;
    const wchar_t* kind = ex.kind == ExcludeKey::Kind::File
                              ? L"FILE"
                              : (ex.kind == ExcludeKey::Kind::Path ? L"PATH" : L"REG");
    std::wstring text = std::wstring(kind) + L"|" + ex.path;
    if (ex.kind != ExcludeKey::Kind::Reg)
        text += L"|" + ex.pattern;
    return text;
}

struct Rule {
    std::wstring id;          // "<source>:<section>" (stable selection key)
    std::wstring section;     // source section name without the trailing " *"
    std::wstring display_name;
    std::wstring description;
    std::wstring warning;
    std::wstring group;       // UI group heading (Section= value or LangSecRef name)
    std::wstring category;    // top-level UI category ("Windows", "Browsers", ...)
    std::wstring app_key;     // normalized app bucket ("google-chrome", "spotify", ...)
    std::wstring app_name;    // display name of the app bucket ("Google Chrome", ...)
    RiskClass risk = RiskClass::Privacy;
    bool explicit_risk = false;
    bool default_on = false;
    bool allow_system = false;
    bool allow_shallow = false;
    RuleSource source = RuleSource::Winapp2;
    std::vector<FileKey> file_keys;
    std::vector<RegKey> reg_keys;
    std::vector<ExcludeKey> excludes;
    std::vector<DetectKey> detects;
    std::vector<std::wstring> detect_os;
    std::wstring special_detect;
    bool has_warning = false;
    bool detected = false;
    bool needs_admin = false;   // touches HKLM or a machine-wide location

    bool has_actions() const { return !file_keys.empty() || !reg_keys.empty(); }
};

// Display label for a rule; large external databases leave display_name empty
// to avoid duplicating the section string for every entry.
inline const std::wstring& rule_label_text(const Rule& rule)
{
    return rule.display_name.empty() ? rule.section : rule.display_name;
}
