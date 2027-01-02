#include "app_model.h"

#include <algorithm>
#include <cstdio>
#include <malloc.h>

#include "app_version.h"
#include "core/session_guard.h"
#include "platform/scan.h"
#include "platform/startup.h"
#include "platform/storage.h"
#include "platform/util.h"

namespace {

bool contains_id(const std::vector<std::wstring>& ids, const std::wstring& id)
{
    return std::find(ids.begin(), ids.end(), id) != ids.end();
}

void compact_wstring(std::wstring& s)
{
    if (s.capacity() > s.size() + 1)
        s.shrink_to_fit();
}

// The parsed rule database is intentionally long-lived (tens of thousands of
// strings/vectors); release parser growth slack once so idle memory stays low.
void compact_rule_db(std::vector<Rule>& rules)
{
    rules.shrink_to_fit();
    for (Rule& r : rules) {
        compact_wstring(r.id);
        compact_wstring(r.section);
        compact_wstring(r.display_name);
        compact_wstring(r.description);
        compact_wstring(r.warning);
        compact_wstring(r.group);
        compact_wstring(r.category);
        compact_wstring(r.app_key);
        compact_wstring(r.app_name);
        compact_wstring(r.special_detect);
        for (std::wstring& os : r.detect_os)
            compact_wstring(os);
        r.detect_os.shrink_to_fit();
        r.detects.shrink_to_fit();
        for (DetectKey& d : r.detects)
            compact_wstring(d.target);
        r.file_keys.shrink_to_fit();
        for (FileKey& fk : r.file_keys) {
            compact_wstring(fk.dir);
            compact_wstring(fk.raw);
            fk.patterns.shrink_to_fit();
            for (std::wstring& pat : fk.patterns)
                compact_wstring(pat);
        }
        r.reg_keys.shrink_to_fit();
        for (RegKey& rk : r.reg_keys) {
            compact_wstring(rk.path);
            compact_wstring(rk.value);
            compact_wstring(rk.raw);
        }
        r.excludes.shrink_to_fit();
        for (ExcludeKey& ex : r.excludes) {
            compact_wstring(ex.path);
            compact_wstring(ex.pattern);
            compact_wstring(ex.raw);
        }
    }
}

std::string wide_to_utf8(const std::wstring& text)
{
    if (text.empty())
        return {};
    int need = WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0,
                                   nullptr, nullptr);
    if (need <= 0)
        return {};
    std::string out(static_cast<size_t>(need), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), out.data(), need, nullptr,
                        nullptr);
    return out;
}

std::string json_escape(const std::wstring& text)
{
    std::string out;
    for (char ch : wide_to_utf8(text)) {
        switch (ch) {
        case '"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        default:
            if (static_cast<unsigned char>(ch) < 0x20)
                out += ' ';
            else
                out += ch;
        }
    }
    return out;
}

} // namespace

bool AppModel::load(std::wstring& error)
{
    std::wstring config_text;
    bool have_config = read_text_file(config_path(), config_text);
    if (have_config) {
        bool ok = false;
        settings = settings_from_ini(config_text, &ok);
        first_run = false;
    } else {
        settings = AppSettings{};
        first_run = true;
    }

    std::wstring builtin_text = load_resource_text(301);
    std::wstring winapp2_text = load_resource_text(302);
    if (builtin_text.empty() || winapp2_text.empty()) {
        error = L"Embedded rule resources are missing from the executable.";
        return false;
    }

    sources.custom_path = custom_rules_path();
    sources.winapp3_path = winapp3_path();
    sources.custom_loaded = file_exists(sources.custom_path);
    sources.winapp3_loaded = file_exists(sources.winapp3_path);

    meta = load_all_rules(builtin_text, winapp2_text, sources.custom_path, sources.winapp3_path);
    builtin_text.clear();
    builtin_text.shrink_to_fit();
    winapp2_text.clear();
    winapp2_text.shrink_to_fit();
    rules = std::move(meta.rules);
    sources.custom_entries = meta.custom_entries;
    sources.winapp3_entries = meta.winapp3_entries;
    // load_all_rules() already evaluated detection for every rule.
    apply_app_groups(rules);
    compact_rule_db(rules);
    meta.warnings.shrink_to_fit();

    if (first_run) {
        settings.enabled_rule_ids.clear();
        for (const Rule& rule : rules) {
            if (rule_initially_checked(rule))
                settings.enabled_rule_ids.push_back(rule.id);
        }
        std::wstring exe;
        settings.autostart = startup_self_is_enabled(exe);
    }
    ensure_valid_selection();
    _heapmin();
    return true;
}

void AppModel::reload_rules()
{
    std::wstring builtin_text = load_resource_text(301);
    std::wstring winapp2_text = load_resource_text(302);
    if (builtin_text.empty() || winapp2_text.empty())
        return;
    sources.custom_loaded = file_exists(sources.custom_path);
    sources.winapp3_loaded = file_exists(sources.winapp3_path);
    meta = load_all_rules(builtin_text, winapp2_text, sources.custom_path, sources.winapp3_path);
    builtin_text.clear();
    builtin_text.shrink_to_fit();
    winapp2_text.clear();
    winapp2_text.shrink_to_fit();
    rules = std::move(meta.rules);
    sources.custom_entries = meta.custom_entries;
    sources.winapp3_entries = meta.winapp3_entries;
    apply_app_groups(rules);
    compact_rule_db(rules);
    meta.warnings.shrink_to_fit();
    ensure_valid_selection();
    _heapmin();
}

std::vector<AppGroup> AppModel::standard_groups() const
{
    return build_app_groups(rules, /*available_only=*/true, /*include_non_featured=*/true);
}

void AppModel::apply_group_level(const AppGroup& group, CleanLevel level)
{
    LevelChange change = level_selection_for_group(group, rules, level);
    for (const std::wstring& id : change.enable_ids) {
        if (!is_enabled(id))
            settings.enabled_rule_ids.push_back(id);
    }
    for (const std::wstring& id : change.disable_ids) {
        auto it = std::find(settings.enabled_rule_ids.begin(), settings.enabled_rule_ids.end(), id);
        if (it != settings.enabled_rule_ids.end())
            settings.enabled_rule_ids.erase(it);
    }
    save_settings();
}

int AppModel::group_level(const AppGroup& group) const
{
    return derive_group_level(group, rules, settings.enabled_rule_ids);
}

void AppModel::save_settings() const
{
    write_text_file_atomic(config_path(), settings_to_ini(settings));
}

void AppModel::ensure_valid_selection()
{
    std::vector<std::wstring> kept;
    kept.reserve(settings.enabled_rule_ids.size());
    for (const std::wstring& id : settings.enabled_rule_ids) {
        const Rule* rule = find_rule(id);
        if (!rule)
            continue;
        // Aggressive / Winapp3 rules never persist across runs: they require
        // an explicit confirmation every time and are never part of levels.
        if (rule->risk == RiskClass::Aggressive || rule->source == RuleSource::Winapp3)
            continue;
        // Manually confirmed session rules persist while Session Guard stays on;
        // they are still stripped from every schedule and headless auto-clean.
        if (!contains_id(kept, id))
            kept.push_back(id);
    }
    const bool changed = kept.size() != settings.enabled_rule_ids.size();
    settings.enabled_rule_ids.swap(kept);
    if (changed)
        save_settings();
}

const Rule* AppModel::find_rule(const std::wstring& id) const
{
    for (const Rule& rule : rules) {
        if (rule.id == id)
            return &rule;
    }
    return nullptr;
}

int AppModel::rule_index(const std::wstring& id) const
{
    for (size_t i = 0; i < rules.size(); ++i) {
        if (rules[i].id == id)
            return static_cast<int>(i);
    }
    return -1;
}

bool AppModel::is_enabled(const std::wstring& id) const
{
    return contains_id(settings.enabled_rule_ids, id);
}

void AppModel::set_enabled(const std::wstring& id, bool enabled, bool save)
{
    auto it = std::find(settings.enabled_rule_ids.begin(), settings.enabled_rule_ids.end(), id);
    if (enabled) {
        if (it == settings.enabled_rule_ids.end())
            settings.enabled_rule_ids.push_back(id);
    } else if (it != settings.enabled_rule_ids.end()) {
        settings.enabled_rule_ids.erase(it);
    }
    if (save)
        save_settings();
}

bool load_model_for_cli(AppModel& model, std::wstring& error)
{
    if (!model.load(error))
        return false;
    return true;
}

bool write_analyze_json(const AppModel& model, const std::vector<size_t>& indices, const std::string& path,
                        std::wstring& error)
{
    std::string json;
    json += "{\n";
    json += "  \"version\": \"" LIGHTCLEANER_VERSION_ANSI "\",\n";
    json += "  \"mode\": \"analyze\",\n";
    json += "  \"rules\": [\n";
    unsigned long long total_bytes = 0;
    size_t total_files = 0;
    size_t total_regs = 0;
    for (size_t n = 0; n < indices.size(); ++n) {
        size_t idx = indices[n];
        if (idx >= model.rules.size())
            continue;
        const Rule& rule = model.rules[idx];
        RuleScanResult result = scan_rule(rule, model.settings.exclusions);
        total_bytes += result.bytes;
        total_files += result.file_count;
        total_regs += result.reg_count;
        json += "    {\"id\": \"" + json_escape(rule.id) + "\", \"name\": \"" +
                json_escape(rule_label_text(rule)) + "\", \"risk\": \"" +
                std::string(wide_to_utf8(risk_class_key(rule.risk))) +
                "\", \"bytes\": " + std::to_string(result.bytes) + ", \"files\": " +
                std::to_string(result.file_count) + ", \"registry\": " +
                std::to_string(result.reg_count) + ", \"skipped\": " +
                std::to_string(result.skipped) + "}";
        if (n + 1 < indices.size())
            json += ",";
        json += "\n";
    }
    json += "  ],\n";
    json += "  \"total_bytes\": " + std::to_string(total_bytes) + ",\n";
    json += "  \"total_files\": " + std::to_string(total_files) + ",\n";
    json += "  \"total_registry\": " + std::to_string(total_regs) + "\n";
    json += "}\n";

    std::wstring wpath;
    {
        int need = MultiByteToWideChar(CP_UTF8, 0, path.data(), static_cast<int>(path.size()), nullptr, 0);
        if (need > 0) {
            wpath.assign(static_cast<size_t>(need), L'\0');
            MultiByteToWideChar(CP_UTF8, 0, path.data(), static_cast<int>(path.size()), wpath.data(), need);
        }
    }
    if (wpath.empty()) {
        error = L"Invalid JSON report path.";
        return false;
    }
    std::wstring wjson;
    {
        int need = MultiByteToWideChar(CP_UTF8, 0, json.data(), static_cast<int>(json.size()), nullptr, 0);
        if (need > 0) {
            wjson.assign(static_cast<size_t>(need), L'\0');
            MultiByteToWideChar(CP_UTF8, 0, json.data(), static_cast<int>(json.size()), wjson.data(), need);
        }
    }
    if (wjson.empty() || !write_text_file_atomic(wpath, wjson)) {
        error = L"Could not write the JSON report.";
        return false;
    }
    return true;
}
