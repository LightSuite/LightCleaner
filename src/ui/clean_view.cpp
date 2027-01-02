#include "main_window.h"

#include <algorithm>
#include <cmath>
#include <cwctype>
#include <malloc.h>
#include <map>
#include <thread>

#include "../core/clean_plan.h"
#include "../core/env_expand.h"
#include "../core/exclusions.h"
#include "../core/format.h"
#include "../core/report.h"
#include "../core/session_guard.h"
#include "../platform/process_state.h"
#include "../platform/scan.h"
#include "../platform/storage.h"
#include "../platform/tune.h"
#include "../platform/util.h"

namespace {

std::wstring lower_str(const std::wstring& s)
{
    std::wstring out = s;
    for (wchar_t& ch : out) {
        if (ch >= L'A' && ch <= L'Z')
            ch = static_cast<wchar_t>(ch - L'A' + L'a');
    }
    return out;
}

bool contains_ci(const std::wstring& hay_lower, const std::wstring& needle_lower)
{
    return hay_lower.find(needle_lower) != std::wstring::npos;
}

struct AppProcess {
    const wchar_t* exe;
    const wchar_t* label;
};

bool rule_touches_path(const Rule& rule, const wchar_t* token)
{
    for (const FileKey& fk : rule.file_keys) {
        std::wstring dir = to_lower_ascii(canonicalize_path(expand_env_vars(fk.dir)));
        if (dir.find(token) != std::wstring::npos)
            return true;
    }
    return false;
}

std::vector<AppProcess> app_processes_for_rule(const Rule& rule)
{
    std::vector<AppProcess> out;
    auto add = [&](const wchar_t* exe, const wchar_t* label) {
        for (const AppProcess& p : out)
            if (_wcsicmp(p.exe, exe) == 0)
                return;
        out.push_back({ exe, label });
    };
    const std::wstring browser = browser_process_for_rule(rule);
    if (!browser.empty()) {
        static const AppProcess kBrowsers[] = {
            { L"msedge.exe", L"Microsoft Edge" },
            { L"chrome.exe", L"Google Chrome" },
            { L"firefox.exe", L"Mozilla Firefox" },
            { L"brave.exe", L"Brave" },
            { L"opera.exe", L"Opera" },
            { L"vivaldi.exe", L"Vivaldi" },
        };
        for (const AppProcess& b : kBrowsers) {
            if (_wcsicmp(browser.c_str(), b.exe) == 0) {
                add(b.exe, b.label);
                break;
            }
        }
    }
    if (rule_touches_path(rule, L"\\discord"))
        add(L"Discord.exe", L"Discord");
    if (rule_touches_path(rule, L"\\steam\\"))
        add(L"steam.exe", L"Steam");
    if (rule_touches_path(rule, L"\\appdata\\roaming\\code\\"))
        add(L"Code.exe", L"Visual Studio Code");
    if (rule_touches_path(rule, L"\\spotify\\"))
        add(L"Spotify.exe", L"Spotify");
    if (rule_touches_path(rule, L"\\slack\\"))
        add(L"slack.exe", L"Slack");
    if (rule_touches_path(rule, L"\\telegram desktop\\"))
        add(L"Telegram.exe", L"Telegram");
    if (rule_touches_path(rule, L"\\obs-studio\\"))
        add(L"obs64.exe", L"OBS Studio");
    return out;
}

std::wstring joined_file_key(const Rule& rule, const FileKey& fk)
{
    std::wstring text = expand_env_vars(fk.dir) + L"|";
    for (size_t i = 0; i < fk.patterns.size(); ++i) {
        if (i)
            text += L";";
        text += fk.patterns[i];
    }
    if (fk.remove_self)
        text += L"|REMOVESELF";
    else if (fk.recurse)
        text += L"|RECURSE";
    (void)rule;
    return text;
}

} // namespace

void MainWindow::build_expert_rows()
{
    expert_rows_.clear();
    expert_key_rules_.clear();
    std::vector<std::wstring> tokens;
    {
        std::wstring temp;
        for (wchar_t ch : lower_str(search_edit_.text)) {
            if (ch == L' ' || ch == L'\t') {
                if (!temp.empty()) {
                    tokens.push_back(temp);
                    temp.clear();
                }
            } else {
                temp.push_back(ch);
            }
        }
        if (!temp.empty())
            tokens.push_back(temp);
    }
    const bool filtering = !tokens.empty();

    struct Cat {
        std::wstring name;
        std::map<std::wstring, std::pair<std::wstring, std::vector<size_t>>> groups;
    };
    std::map<std::wstring, Cat> cats;
    std::vector<size_t> all_indices;
    for (size_t i = 0; i < model_.rules.size(); ++i) {
        const Rule& rule = model_.rules[i];
        if (!model_.settings.show_undetected && !rule.detected)
            continue;
        if (filtering) {
            std::wstring hay = lower_str(rule_label_text(rule) + L" " + rule.group + L" " + rule.category + L" " +
                                         rule.id + L" " + rule.app_name + L" " + rule_source_key(rule.source) + L" " +
                                         rule.warning);
            bool all = true;
            for (const std::wstring& t : tokens) {
                if (!contains_ci(hay, t)) {
                    all = false;
                    break;
                }
            }
            if (!all)
                continue;
        }
        all_indices.push_back(i);
        const std::wstring& cat_name = rule.category.empty() ? L"Applications" : rule.category;
        const std::wstring& grp_name = rule.group.empty() ? cat_name : rule.group;
        Cat& cat = cats[cat_name];
        cat.name = cat_name;
        auto& gp = cat.groups[lower_str(grp_name)];
        if (gp.first.empty())
            gp.first = grp_name;
        gp.second.push_back(i);
    }

    std::vector<const Cat*> ordered;
    for (auto& kv : cats)
        ordered.push_back(&kv.second);
    std::sort(ordered.begin(), ordered.end(), [](const Cat* a, const Cat* b) {
        int oa = category_order(a->name), ob = category_order(b->name);
        if (oa != ob)
            return oa < ob;
        return lower_str(a->name) < lower_str(b->name);
    });

    // Master row: select/clear every rule currently listed (respecting the
    // search filter and undetected visibility).
    {
        ExpertRow all_row;
        all_row.kind = ExpertRow::Category;
        all_row.label = L"All rules";
        all_row.key = L"all";
        all_row.depth = 0;
        expert_rows_.push_back(all_row);
        expert_key_rules_[L"all"] = all_indices;
    }

    for (const Cat* cat : ordered) {
        std::wstring cat_key = L"c:" + lower_str(cat->name);
        auto exp_it = expanded_.find(cat_key);
        bool cat_expanded = filtering ? true : (exp_it == expanded_.end() ? true : exp_it->second);
        ExpertRow cr;
        cr.kind = ExpertRow::Category;
        cr.label = cat->name;
        cr.key = cat_key;
        cr.depth = 0;
        expert_rows_.push_back(cr);
        {
            std::vector<size_t>& all_cat = expert_key_rules_[cat_key];
            for (const auto& gkv : cat->groups)
                all_cat.insert(all_cat.end(), gkv.second.second.begin(), gkv.second.second.end());
        }
        if (!cat_expanded)
            continue;
        for (const auto& gkv : cat->groups) {
            const auto& gp = gkv.second;
            std::wstring grp_key = L"g:" + cat_key + L"\x1f" + gkv.first;
            expert_key_rules_[grp_key] = gp.second;
            auto gexp_it = expanded_.find(grp_key);
            bool grp_expanded = filtering ? true : (gexp_it == expanded_.end() ? false : gexp_it->second);
            ExpertRow gr;
            gr.kind = ExpertRow::Group;
            gr.label = gp.first;
            gr.key = grp_key;
            gr.depth = 1;
            expert_rows_.push_back(gr);
            if (!grp_expanded)
                continue;
            std::vector<size_t> idx = gp.second;
            std::sort(idx.begin(), idx.end(), [this](size_t a, size_t b) {
                return lower_str(rule_label_text(model_.rules[a])) < lower_str(rule_label_text(model_.rules[b]));
            });
            for (size_t ri : idx) {
                ExpertRow rr;
                rr.kind = ExpertRow::RuleRow;
                rr.label = rule_label_text(model_.rules[ri]);
                rr.rule_index = ri;
                rr.depth = 2;
                expert_rows_.push_back(rr);
            }
        }
    }
}

bool MainWindow::expert_group_checked(const std::wstring& key, size_t* on_count, size_t* total_count,
                                      bool* has_session) const
{
    size_t on = 0, total = 0;
    bool session = false;
    auto it = expert_key_rules_.find(key);
    if (it != expert_key_rules_.end()) {
        for (size_t idx : it->second) {
            if (idx >= model_.rules.size())
                continue;
            const Rule& r = model_.rules[idx];
            if (r.risk == RiskClass::Session)
                session = true;
            // Standard-eligible rules only: aggressive, Winapp3 and (while
            // Session Guard is on) sign-out rules never block the group from
            // showing as fully checked and are excluded from batch toggles.
            if (r.risk == RiskClass::Aggressive || r.source == RuleSource::Winapp3)
                continue;
            if (r.risk == RiskClass::Session && model_.settings.session_guard)
                continue;
            ++total;
            if (enabled_set_.count(r.id))
                ++on;
        }
    }
    if (on_count)
        *on_count = on;
    if (total_count)
        *total_count = total;
    if (has_session)
        *has_session = session;
    return total > 0 && on == total;
}

RECT MainWindow::std_row_rect(int flat_index) const
{
    int y = lt_.std_list.top + s(6) - std_scroll_;
    for (int i = 0; i < static_cast<int>(std_flat_.size()); ++i) {
        int h = std_flat_[i].header ? s(30) : s(58);
        if (i == flat_index)
            // Rows stop before the scrollbar gutter so the Options button is
            // never underneath the scrollbar.
            return RECT{ lt_.std_list.left + s(1), y, lt_.std_list.right - s(kScrollContentInset), y + h };
        y += h;
    }
    return RECT{ 0, 0, 0, 0 };
}

RECT MainWindow::expert_row_rect(int row) const
{
    int y = lt_.tree_body.top + s(2) + row * s(30) - expert_scroll_;
    return RECT{ lt_.tree_body.left, y, lt_.tree_body.right - s(kScrollContentInset), y + s(30) };
}

RECT MainWindow::expert_check_rect(int row) const
{
    RECT r = expert_row_rect(row);
    int depth = row >= 0 && row < static_cast<int>(expert_rows_.size()) ? expert_rows_[row].depth : 0;
    int off = depth == 0 ? 32 : depth == 1 ? 46 : 60;
    const int cs = s(14);
    RECT box{ lt_.tree_card.left + s(off), r.top + (r.bottom - r.top - cs) / 2,
              lt_.tree_card.left + s(off) + cs, r.top + (r.bottom - r.top - cs) / 2 + cs };
    return box;
}

RECT MainWindow::expert_chevron_rect(int row) const
{
    RECT r = expert_row_rect(row);
    int depth = row >= 0 && row < static_cast<int>(expert_rows_.size()) ? expert_rows_[row].depth : 0;
    int x = depth == 0 ? 6 : 20;
    const int cs = s(24);
    return RECT{ lt_.tree_card.left + s(x), r.top + (r.bottom - r.top - cs) / 2,
                 lt_.tree_card.left + s(x) + cs, r.top + (r.bottom - r.top - cs) / 2 + cs };
}

RECT MainWindow::details_item_check_rect(const RECT& rr, int item_h) const
{
    const int cs = s(14);
    return RECT{ rr.left + s(2), rr.top + (item_h - cs) / 2, rr.left + s(2) + cs,
                 rr.top + (item_h - cs) / 2 + cs };
}

std::vector<size_t> MainWindow::all_enabled_available_rules() const
{
    std::vector<size_t> out;
    for (size_t i = 0; i < model_.rules.size(); ++i) {
        const Rule& rule = model_.rules[i];
        if (!rule_is_available(rule))
            continue;
        if (enabled_set_.count(rule.id))
            out.push_back(i);
    }
    return out;
}

// Recomputes per-rule deduped bytes/items: when several checked rules match the
// same file or registry value (builtin rule + overlapping Winapp2 entry), only
// the first owning rule (lowest index) is credited so totals and clean reports
// never count an item twice.
void MainWindow::recompute_effective_totals() const
{
    if (!totals_dirty_)
        return;
    totals_dirty_ = false;
    effective_rule_bytes_.assign(model_.rules.size(), 0);
    effective_rule_items_.assign(model_.rules.size(), 0);
    if (scan_results_.size() != model_.rules.size())
        return;
    std::unordered_set<std::wstring> seen;
    seen.reserve(4096);
    for (size_t i = 0; i < model_.rules.size(); ++i) {
        const Rule& rule = model_.rules[i];
        if (!enabled_set_.count(rule.id))
            continue;
        if (i >= scan_result_valid_.size() || !scan_result_valid_[i] || i >= scan_requested_.size() ||
            !scan_requested_[i])
            continue;
        const RuleScanResult& res = scan_results_[i];
        for (const ScanItem& it : res.items) {
            if (!it.selected)
                continue;
            std::wstring key = it.path;
            if (it.kind == ScanItem::Kind::RegValue) {
                key.push_back(L'|');
                key += it.value;
            }
            for (wchar_t& ch : key) {
                if (ch >= L'A' && ch <= L'Z')
                    ch = static_cast<wchar_t>(ch - L'A' + L'a');
            }
            if (!seen.insert(std::move(key)).second)
                continue;
            effective_rule_bytes_[i] += it.size;
            effective_rule_items_[i] += 1;
        }
    }
}

unsigned long long MainWindow::selected_scan_bytes(size_t* selected_rules) const
{
    recompute_effective_totals();
    unsigned long long bytes = 0;
    size_t count = 0;
    for (size_t i = 0; i < model_.rules.size(); ++i) {
        if (!enabled_set_.count(model_.rules[i].id) || !rule_is_available(model_.rules[i]))
            continue;
        ++count;
        if (i < effective_rule_bytes_.size())
            bytes += effective_rule_bytes_[i];
    }
    if (selected_rules)
        *selected_rules = count;
    return bytes;
}

bool MainWindow::confirm_session_rules(const Rule& rule, const std::wstring& title_override)
{
    if (model_.settings.suppress_alerts)
        return true;
    std::wstring msg = session_guard_warning_text(rule);
    msg += L"\n\n";
    msg += rule_label_text(rule);
    if (rule.has_warning && !rule.warning.empty()) {
        msg += L"\n";
        msg += rule.warning;
    }
    std::wstring title = title_override.empty() ? L"Signs you out" : title_override;
    int r = dialog_message(hwnd_, theme_, dpi_, title, msg, { L"Enable anyway (signs out)", L"Cancel" }, 0);
    return r == 0;
}

bool MainWindow::confirm_aggressive_rule(const Rule& rule)
{
    if (model_.settings.suppress_alerts)
        return true;
    std::wstring msg = L"Aggressive rules can remove settings or user content that the app cannot rebuild.\n\n";
    msg += rule_label_text(rule);
    if (!rule.warning.empty()) {
        msg += L"\n";
        msg += rule.warning;
    }
    int r = dialog_message(hwnd_, theme_, dpi_, L"Aggressive rule", msg, { L"Enable anyway", L"Cancel" }, 0);
    return r == 0;
}

void MainWindow::toggle_rule(size_t idx, bool on, bool ask_confirm)
{
    if (idx >= model_.rules.size())
        return;
    const Rule& rule = model_.rules[idx];
    if (on) {
        if (ask_confirm) {
            if (rule.risk == RiskClass::Session && model_.settings.session_guard && !confirm_session_rules(rule))
                return;
            if (rule.risk == RiskClass::Aggressive && !confirm_aggressive_rule(rule))
                return;
        }
        model_.set_enabled(rule.id, true, false);
        enabled_set_.insert(rule.id);
    } else {
        model_.set_enabled(rule.id, false, false);
        enabled_set_.erase(rule.id);
    }
    totals_dirty_ = true; global_level_dirty_ = true; group_levels_dirty_ = true;
    persist_settings();
    schedule_auto_analyze();
}

void MainWindow::set_rules_enabled(const std::vector<size_t>& indices, bool on, bool skip_session)
{
    bool skip_aggressive = false;
    if (on) {
        // Batch enables (group/category checkboxes) must never turn on
        // aggressive or Winapp3 rules silently: ask once, with the option to
        // enable only the non-aggressive rules.
        int aggressive_count = 0;
        for (size_t idx : indices) {
            if (idx >= model_.rules.size())
                continue;
            const Rule& rule = model_.rules[idx];
            if (enabled_set_.count(rule.id))
                continue;
            if (rule.risk == RiskClass::Aggressive || rule.source == RuleSource::Winapp3)
                ++aggressive_count;
        }
        if (aggressive_count > 0) {
            if (model_.settings.suppress_alerts) {
                skip_aggressive = true; // never enable aggressive rules silently
            } else {
                std::wstring msg = L"This selection includes " + std::to_wstring(aggressive_count) +
                                   L" aggressive rule(s) that can remove settings or user content the app cannot "
                                   L"rebuild.\n\nHow do you want to continue?";
                int r = dialog_message(hwnd_, theme_, dpi_, L"Aggressive rules", msg,
                                       { L"Include aggressive rules", L"Skip aggressive rules", L"Cancel" }, 0);
                if (r == 2 || r < 0)
                    return;
                skip_aggressive = (r == 1);
            }
        }
    }
    bool changed = false;
    for (size_t idx : indices) {
        if (idx >= model_.rules.size())
            continue;
        const Rule& rule = model_.rules[idx];
        if (on && skip_aggressive && (rule.risk == RiskClass::Aggressive || rule.source == RuleSource::Winapp3))
            continue;
        if (on && skip_session && rule.risk == RiskClass::Session)
            continue;
        if (on) {
            if (!enabled_set_.count(rule.id)) {
                model_.settings.enabled_rule_ids.push_back(rule.id);
                enabled_set_.insert(rule.id);
                changed = true;
            }
        } else {
            if (enabled_set_.count(rule.id)) {
                model_.set_enabled(rule.id, false, false);
                enabled_set_.erase(rule.id);
                changed = true;
            }
        }
    }
    if (changed) {
        totals_dirty_ = true; global_level_dirty_ = true; group_levels_dirty_ = true;
        persist_settings();
        schedule_auto_analyze();
    }
}

void MainWindow::apply_group_level_impl(size_t group_index, CleanLevel level)
{
    if (group_index >= std_groups_.size())
        return;
    const AppGroup& group = std_groups_[group_index];
    LevelChange change = level_selection_for_group(group, model_.rules, level);
    for (const std::wstring& id : change.disable_ids) {
        if (enabled_set_.count(id)) {
            model_.set_enabled(id, false, false);
            enabled_set_.erase(id);
        }
    }
    for (const std::wstring& id : change.enable_ids) {
        if (!enabled_set_.count(id)) {
            model_.set_enabled(id, true, false);
            enabled_set_.insert(id);
        }
    }
    // Levels never include aggressive / Winapp3 rules: an aggressive rule
    // enabled earlier in Expert mode must not leak into a level selection.
    for (size_t i = 0; i < model_.rules.size(); ++i) {
        const Rule& r = model_.rules[i];
        if (r.risk != RiskClass::Aggressive && r.source != RuleSource::Winapp3)
            continue;
        if (enabled_set_.count(r.id)) {
            model_.set_enabled(r.id, false, false);
            enabled_set_.erase(r.id);
        }
    }
    totals_dirty_ = true; global_level_dirty_ = true; group_levels_dirty_ = true;
}

void MainWindow::apply_group_level(size_t group_index, CleanLevel level)
{
    if (group_index >= std_groups_.size())
        return;
    const AppGroup& group = std_groups_[group_index];
    LevelChange change = level_selection_for_group(group, model_.rules, level);
    if (level == CleanLevel::Full && change.includes_session && model_.settings.session_guard &&
        !model_.settings.suppress_alerts) {
        std::wstring msg = L"Full level for " + group.name +
                           L" includes cookies, site storage, saved logins and open sessions (" +
                           std::to_wstring(change.session_rule_count) +
                           L" sign-in rule(s)).\n\nThis signs you out of websites and apps and may delete saved "
                           L"passwords. Continue?";
        int r = dialog_message(hwnd_, theme_, dpi_, L"Signs you out", msg,
                               { L"Enable Full (signs you out)", L"Cancel" }, 0);
        if (r != 0)
            return;
    }
    apply_group_level_impl(group_index, level);
    persist_settings();
    schedule_auto_analyze();
    InvalidateRect(hwnd_, nullptr, FALSE);
}

int MainWindow::global_std_level() const
{
    if (std_groups_.empty())
        return -1;
    if (!global_level_dirty_)
        return cached_global_level_;
    // Report level L when every app's current selection equals exactly the set
    // that level L would produce for that app. Apps whose reachable selection
    // for L is empty (for example session-only apps at level 2) match as long
    // as nothing is enabled there.
    for (int lvl = 3; lvl >= 0; --lvl) {
        bool all = true;
        for (const AppGroup& g : std_groups_) {
            LevelChange ch = level_selection_for_group(g, model_.rules, static_cast<CleanLevel>(lvl));
            std::vector<std::wstring> want = ch.enable_ids;
            std::vector<std::wstring> have;
            for (size_t idx : g.rule_indices) {
                if (idx >= model_.rules.size())
                    continue;
                const Rule& r = model_.rules[idx];
                if (!rule_is_available(r) || r.source == RuleSource::Winapp3 || r.risk == RiskClass::Aggressive)
                    continue;
                if (enabled_set_.count(r.id))
                    have.push_back(r.id);
            }
            std::sort(want.begin(), want.end());
            std::sort(have.begin(), have.end());
            if (want != have) {
                all = false;
                break;
            }
        }
        if (all) {
            cached_global_level_ = lvl;
            global_level_dirty_ = false;
            return lvl;
        }
    }
    cached_global_level_ = -2;
    global_level_dirty_ = false;
    return -2;
}

void MainWindow::apply_global_level(CleanLevel level)
{
    if (std_groups_.empty())
        return;
    if (level == CleanLevel::Full && model_.settings.session_guard && !model_.settings.suppress_alerts) {
        int session_rules = 0;
        int apps_with_session = 0;
        for (const AppGroup& g : std_groups_) {
            LevelChange ch = level_selection_for_group(g, model_.rules, level);
            if (ch.includes_session) {
                ++apps_with_session;
                session_rules += ch.session_rule_count;
            }
        }
        if (session_rules > 0) {
            std::wstring msg = L"Full level for ALL apps includes cookies, site storage, saved logins and open sessions "
                               L"in " + std::to_wstring(apps_with_session) + L" app(s) (" +
                               std::to_wstring(session_rules) +
                               L" sign-in rule(s)).\n\nThis signs you out of websites and apps and may delete saved "
                               L"passwords. Continue?";
            int r = dialog_message(hwnd_, theme_, dpi_, L"Signs you out \u00B7 all apps", msg,
                                   { L"Enable Full for all apps (signs out)", L"Cancel" }, 0);
            if (r != 0)
                return;
        }
    }
    for (size_t i = 0; i < std_groups_.size(); ++i)
        apply_group_level_impl(i, level);
    persist_settings();
    schedule_auto_analyze();
    InvalidateRect(hwnd_, nullptr, FALSE);
}

// Selection changes never kick off dozens of invisible single-rule scans.
// After the user has analyzed at least once, a short debounce restarts one
// visible Analyze run (progress bar + Stop) that covers the new selection.
void MainWindow::schedule_auto_analyze()
{
    if (scan_gen_ == 0)
        return; // nothing analyzed yet: wait for an explicit Analyze click
    auto_analyze_pending_ = true;
    boost_bytes_valid_ = false; // selection changed; next paint recomputes from cached rules
    SetTimer(hwnd_, 3, 650, nullptr);
}

void MainWindow::start_analyze(const std::vector<size_t>& indices_in, const std::wstring& mode, bool clean_after)
{
    KillTimer(hwnd_, 3);
    auto_analyze_pending_ = false;
    if (scanning_ || cleaning_)
        return;
    std::vector<size_t> indices;
    for (size_t idx : indices_in) {
        if (idx < model_.rules.size() && rule_is_available(model_.rules[idx]) &&
            std::find(indices.begin(), indices.end(), idx) == indices.end())
            indices.push_back(idx);
    }
    if (indices.empty()) {
        set_status(L"Nothing is selected. Pick a level or tick some rules first.");
        return;
    }
    const size_t n = model_.rules.size();
    scan_results_.assign(n, RuleScanResult{});
    scan_result_valid_.assign(n, false);
    scan_requested_.assign(n, false);
    totals_dirty_ = true; global_level_dirty_ = true; group_levels_dirty_ = true;
    for (size_t idx : indices)
        scan_requested_[idx] = true;
    boost_bytes_valid_ = false;
    scan_run_indices_ = indices;
    scan_run_seen_.assign(indices.size(), false);
    scan_gen_ = pool_.begin_generation(model_.settings.exclusions);
    scan_run_gen_ = scan_gen_;
    scanning_ = true;
    scan_done_count_ = 0;
    scan_total_count_ = static_cast<int>(indices.size());
    clean_after_scan_ = clean_after;
    active_mode_ = mode;
    show_last_report_ = false;
    for (size_t idx : indices)
        pool_.enqueue(idx, model_.rules[idx]);
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void MainWindow::on_scan_update(size_t generation, long long rule_index)
{
    if (generation != scan_gen_ || generation != pool_.generation())
        return;
    if (scan_results_.size() != model_.rules.size())
        return;
    if (rule_index >= 0 && static_cast<size_t>(rule_index) < model_.rules.size()) {
        size_t idx = static_cast<size_t>(rule_index);
        RuleScanResult res;
        if (pool_.take_result(idx, res)) {
            scan_results_[idx] = std::move(res);
            if (scan_result_valid_.size() != model_.rules.size())
                scan_result_valid_.assign(model_.rules.size(), false);
            scan_result_valid_[idx] = true;
            totals_dirty_ = true; global_level_dirty_ = true; group_levels_dirty_ = true;
            boost_bytes_valid_ = false;
        }
        if (scanning_ && generation == scan_run_gen_) {
            for (size_t k = 0; k < scan_run_indices_.size(); ++k) {
                if (scan_run_indices_[k] == idx && !scan_run_seen_[k]) {
                    scan_run_seen_[k] = true;
                    ++scan_done_count_;
                }
            }
            if (scan_done_count_ >= scan_total_count_) {
                scanning_ = false;
                bool will_clean = false;
                if (clean_after_scan_) {
                    clean_after_scan_ = false;
                    will_clean = true;
                    start_clean();
                } else if (boost_after_scan_) {
                    boost_after_scan_ = false;
                    active_mode_ = L"boost";
                    will_clean = true;
                    start_clean();
                }
                // Workers and the pool's duplicate result copy are no longer
                // needed once every rule in the run reported back.
                pool_.clear_results();
                pool_.reclaim_idle_workers();
                if (!will_clean && page_ != PageClean && page_ != PageBoost)
                    release_scan_caches();
            }
        }
    }
    if (page_ == PageClean || page_ == PageBoost)
        InvalidateRect(hwnd_, nullptr, FALSE);
}

void MainWindow::start_clean()
{
    if (cleaning_ || scanning_)
        return;
    const bool schedule_mode = active_mode_.rfind(L"schedule:", 0) == 0;
    struct Job {
        Rule rule;
        RuleScanResult scan;
    };
    std::vector<Job> jobs;
    // Cross-rule dedupe: a file or registry value matched by several checked
    // rules (builtin rule + overlapping Winapp2 entries) is cleaned only once,
    // by the first rule (lowest index), so reports never count it twice.
    std::unordered_set<std::wstring> seen_items;
    seen_items.reserve(4096);
    for (size_t idx = 0; idx < model_.rules.size() && idx < scan_results_.size(); ++idx) {
        if (!scan_requested_[idx] || !scan_result_valid_[idx])
            continue;
        const Rule& rule = model_.rules[idx];
        if (!rule_is_available(rule))
            continue;
        if (rule.source == RuleSource::Winapp3 || rule.risk == RiskClass::Aggressive) {
            if (schedule_mode || !enabled_set_.count(rule.id))
                continue;
        }
        if (schedule_mode && rule.risk == RiskClass::Session)
            continue; // Session Guard: schedules never clean sign-in data
        if (!schedule_mode && rule.risk == RiskClass::Session && model_.settings.session_guard &&
            !enabled_set_.count(rule.id))
            continue;
        RuleScanResult scan = scan_results_[idx];
        std::vector<ScanItem> unique_items;
        unique_items.reserve(scan.items.size());
        for (ScanItem& it : scan.items) {
            if (!it.selected)
                continue;
            std::wstring key = it.path;
            if (it.kind == ScanItem::Kind::RegValue) {
                key.push_back(L'|');
                key += it.value;
            }
            for (wchar_t& ch : key) {
                if (ch >= L'A' && ch <= L'Z')
                    ch = static_cast<wchar_t>(ch - L'A' + L'a');
            }
            if (!seen_items.insert(std::move(key)).second)
                continue;
            unique_items.push_back(std::move(it));
        }
        scan.items = std::move(unique_items);
        if (scan.items.empty())
            continue;
        Job job;
        job.rule = rule;
        job.scan = std::move(scan);
        jobs.push_back(std::move(job));
    }
    if (jobs.empty()) {
        set_status(L"Nothing to clean: the scan found no selected items.");
        show_last_report_ = false;
        InvalidateRect(hwnd_, nullptr, FALSE);
        return;
    }

    // Manual cleaning is destructive: confirm once with the exact item count
    // and size before anything runs (schedules and one-click Boost never ask;
    // suppress_alerts skips alert popups but never the close-apps prompt).
    if (!schedule_mode && active_mode_ != L"boost" && !model_.settings.suppress_alerts) {
        unsigned long long bytes = 0;
        size_t items = 0;
        for (const Job& job : jobs) {
            for (const ScanItem& it : job.scan.items) {
                bytes += it.size;
                ++items;
            }
        }
        std::wstring msg = L"Clean " + format_count(items) + (items == 1 ? L" item" : L" items") + L" (" +
                           format_bytes(bytes) + L") in " + std::to_wstring(jobs.size()) +
                           (jobs.size() == 1 ? L" rule" : L" rules") + L"?\n\n";
        msg += model_.settings.recycle_user_data
                   ? L"Privacy and aggressive files go to the Recycle Bin instead of being deleted permanently."
                   : L"Privacy and aggressive files are deleted permanently.";
        int r = dialog_message(hwnd_, theme_, dpi_, L"Clean now", msg, { L"Clean now", L"Cancel" }, -1, 0);
        if (r != 0) {
            set_status(L"Cleaning cancelled.");
            InvalidateRect(hwnd_, nullptr, FALSE);
            return;
        }
    }

    // Manual cleaning: offer to close running apps that hold selected targets
    // (schedules/auto-clean and one-click Boost never close anything).
    if (!lc_dev_mode() && !schedule_mode && active_mode_ != L"boost") {
        refresh_process_snapshot();
        std::vector<AppProcess> apps;
        for (const Job& job : jobs) {
            for (const AppProcess& app : app_processes_for_rule(job.rule)) {
                bool seen = false;
                for (const AppProcess& existing : apps)
                    if (_wcsicmp(existing.exe, app.exe) == 0)
                        seen = true;
                if (!seen && process_snapshot().count(lower_str(app.exe)))
                    apps.push_back(app);
            }
        }
        if (!apps.empty()) {
            std::wstring list;
            std::vector<std::wstring> exes;
            for (const AppProcess& app : apps) {
                if (!list.empty())
                    list += L"\n";
                list += std::wstring(L"  \u2022 ") + app.label + L" (" + app.exe + L")";
                exes.push_back(app.exe);
            }
            std::wstring msg = L"These apps are using files selected for cleaning:\n\n" + list +
                               L"\n\nClose them now and continue cleaning? Unsaved work in them may be lost.";
            int r = dialog_message(hwnd_, theme_, dpi_, L"Close running apps", msg,
                                   { L"Close apps and clean", L"Cancel" }, -1, 0);
            if (r != 0) {
                set_status(L"Cleaning cancelled. Close the apps or run Analyze again.");
                InvalidateRect(hwnd_, nullptr, FALSE);
                return;
            }
            close_running_processes(exes);
        }
    }

    if (active_mode_ == L"boost") {
        boost_mem_before_ = memory_usage_percent();
        boost_status_.clear();
    }

    std::wstring backup_dir;
    if (model_.settings.keep_registry_backups)
        backup_dir = make_backup_dir(model_.settings.log_keep_days);

    auto shared = std::make_shared<CleanShared>();
    shared->total = static_cast<int>(jobs.size());
    clean_shared_ = shared;
    cleaning_ = true;
    show_last_report_ = false;

    const bool recycle = model_.settings.recycle_user_data;
    const std::wstring mode = active_mode_;
    const int keep_days = model_.settings.log_keep_days;
    HWND hwnd = hwnd_;
    std::thread([shared, jobs = std::move(jobs), recycle, backup_dir, mode, keep_days, hwnd]() {
        CleanReport rep;
        rep.timestamp = format_local_datetime(now_unix_seconds());
        rep.mode = mode;
        long long start_ms = now_monotonic_ms();
        const int total = static_cast<int>(jobs.size());
        for (int i = 0; i < total; ++i) {
            if (shared->cancel.load())
                break;
            {
                std::lock_guard<std::mutex> lock(shared->name_mutex);
                shared->current_name = rule_label_text(jobs[static_cast<size_t>(i)].rule);
            }
            shared->current.store(i + 1);
            RuleCleanResult rr;
            try {
                rr = clean_rule(jobs[static_cast<size_t>(i)].rule, jobs[static_cast<size_t>(i)].scan, recycle,
                                backup_dir, &shared->items_done);
            } catch (...) {
                rr.failed = 1;
                rr.errors.push_back(L"Unexpected cleaning error.");
            }
            CleanReportRule crr;
            crr.rule_id = jobs[static_cast<size_t>(i)].rule.id;
            crr.name = rule_label_text(jobs[static_cast<size_t>(i)].rule);
            crr.bytes = rr.bytes;
            crr.cleaned = rr.cleaned;
            crr.skipped = rr.skipped;
            crr.failed = rr.failed;
            rep.rules.push_back(crr);
            rep.bytes += rr.bytes;
            rep.cleaned += rr.cleaned;
            rep.skipped += rr.skipped;
            rep.failed += rr.failed;
        }
        rep.elapsed_ms = now_monotonic_ms() - start_ms;
        try {
            prune_logs(keep_days);
            std::wstring log_path = logs_dir() + L"\\clean-" + timestamp_slug_now() + L".txt";
            if (write_text_file_atomic(log_path, report_to_text(rep)))
                shared->log_path = log_path;
        } catch (...) {
        }
        {
            std::lock_guard<std::mutex> lock(shared->m);
            shared->report = rep;
        }
        shared->finished.store(true);
        if (hwnd)
            PostMessageW(hwnd, WM_APP_CLEAN, 0, 0);
    }).detach();

    InvalidateRect(hwnd_, nullptr, FALSE);
}

void MainWindow::cancel_clean()
{
    if (cleaning_ && clean_shared_) {
        clean_shared_->cancel.store(true);
        set_status(L"Cancelling the clean...", true);
    }
}

void MainWindow::on_clean_update()
{
    if (clean_shared_ && clean_shared_->finished.load())
        finish_clean();
    else
        InvalidateRect(hwnd_, nullptr, FALSE);
}

void MainWindow::finish_clean()
{
    if (!clean_shared_)
        return;
    {
        std::lock_guard<std::mutex> lock(clean_shared_->m);
        last_report_ = clean_shared_->report;
    }
    last_log_path_ = clean_shared_->log_path;
    refresh_link_last_clean();
    if (link_last_clean_.empty() && !last_report_.timestamp.empty())
        link_last_clean_ = last_report_.timestamp;
    cleaning_ = false;
    clean_shared_.reset();
    const bool was_boost = active_mode_ == L"boost";
    show_last_report_ = !was_boost;
    if (was_boost && !lc_dev_mode()) {
        release_working_sets();
        const int mem_after = memory_usage_percent();
        boost_status_ = format_bytes(last_report_.bytes) + L" freed  \u00B7  memory " +
                        std::to_wstring(boost_mem_before_) + L"% \u2192 " +
                        std::to_wstring(mem_after) + L"%";
    } else if (active_mode_.rfind(L"schedule:", 0) == 0) {
        sched_status_ = L"Last scheduled run: " + report_summary_line(last_report_);
        schedule_refresh_tasks();
    }
    active_mode_ = L"manual";
    // Scanned items are gone now; release the scan caches and force a fresh
    // analysis before the next clean.
    release_scan_caches();
    _heapmin();
    global_level_dirty_ = true; group_levels_dirty_ = true;
    boost_bytes_valid_ = false;
    if (was_boost)
        set_status(boost_status_);
    else
        set_status(L"");
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void MainWindow::open_log_file()
{
    if (last_log_path_.empty() || !file_exists(last_log_path_)) {
        set_status(L"No log file is available for the last clean.");
        return;
    }
    ShellExecuteW(hwnd_, L"open", last_log_path_.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

const std::unordered_set<std::wstring>& MainWindow::process_snapshot() const
{
    if (process_snapshot_valid_)
        return process_snapshot_;
    static const wchar_t* kBrowsers[] = { L"chrome.exe", L"msedge.exe", L"firefox.exe",
                                          L"brave.exe", L"opera.exe",  L"vivaldi.exe" };
    process_snapshot_ = running_process_exe_names();
    std::unordered_set<std::wstring> browsers;
    for (const wchar_t* exe : kBrowsers) {
        if (process_snapshot_.count(exe))
            browsers.insert(exe);
    }
    if (browsers != process_snapshot_browsers_) {
        process_snapshot_browsers_ = std::move(browsers);
        boost_rules_valid_ = false;
        boost_bytes_valid_ = false;
    }
    process_snapshot_valid_ = true;
    return process_snapshot_;
}

void MainWindow::refresh_process_snapshot()
{
    process_snapshot_valid_ = false;
    (void)process_snapshot();
}

void MainWindow::invalidate_boost_cache()
{
    boost_rules_valid_ = false;
    boost_bytes_valid_ = false;
}

std::vector<size_t> MainWindow::safe_boost_rules() const
{
    if (boost_rules_valid_)
        return boost_rules_cache_;
    const std::unordered_set<std::wstring>& running = process_snapshot();
    std::vector<size_t> out;
    for (size_t i = 0; i < model_.rules.size(); ++i) {
        const Rule& rule = model_.rules[i];
        if (!rule_is_available(rule) || rule.risk != RiskClass::Safe)
            continue;
        const std::wstring browser = browser_process_for_rule(rule);
        if (!browser.empty() && running.count(browser))
            continue; // browser open: cleaning its profile data live breaks pages
        out.push_back(i);
    }
    boost_rules_cache_ = out;
    boost_rules_valid_ = true;
    return out;
}

bool MainWindow::safe_boost_scan_ready() const
{
    const std::vector<size_t> idxs = safe_boost_rules();
    if (idxs.empty())
        return true;
    if (scan_requested_.size() != model_.rules.size() || scan_result_valid_.size() != model_.rules.size())
        return false;
    for (size_t idx : idxs) {
        if (!scan_requested_[idx] || !scan_result_valid_[idx])
            return false;
    }
    return true;
}

unsigned long long MainWindow::safe_boost_bytes() const
{
    if (boost_bytes_valid_)
        return boost_bytes_cache_;
    if (scan_results_.size() != model_.rules.size())
        return 0;
    unsigned long long bytes = 0;
    for (size_t idx : safe_boost_rules()) {
        if (idx < scan_requested_.size() && scan_requested_[idx] && idx < scan_result_valid_.size() &&
            scan_result_valid_[idx])
            bytes += scan_results_[idx].bytes;
    }
    boost_bytes_cache_ = bytes;
    boost_bytes_valid_ = true;
    return bytes;
}

void MainWindow::start_boost_preview()
{
    if (scanning_ || cleaning_)
        return;
    const std::vector<size_t> idxs = safe_boost_rules();
    if (idxs.empty() || safe_boost_scan_ready())
        return;
    start_analyze(idxs, L"boost", false);
}

void MainWindow::start_boost_clean()
{
    if (cleaning_)
        return;
    if (scanning_) {
        boost_after_scan_ = true;
        active_mode_ = L"boost";
        return;
    }
    const std::vector<size_t> idxs = safe_boost_rules();
    if (idxs.empty()) {
        set_status(L"No safe temporary cleanup rules are available.");
        return;
    }
    active_mode_ = L"boost";
    if (!safe_boost_scan_ready()) {
        boost_after_scan_ = true;
        start_analyze(idxs, L"boost", false);
        return;
    }
    boost_after_scan_ = false;
    start_clean();
}

int MainWindow::apply_game_boost()
{
    const std::vector<const TuneTweak*> tweaks = game_boost_catalog();
    bool sel[9] = {
        model_.settings.game_boost_game_mode,
        model_.settings.game_boost_game_dvr,
        model_.settings.game_boost_mmcss,
        model_.settings.game_boost_mouse,
        model_.settings.game_boost_hags,
        model_.settings.game_boost_power,
        model_.settings.game_boost_multimedia,
        model_.settings.game_boost_priority,
        model_.settings.game_boost_background,
    };
    if (lc_dev_mode()) {
        boost_game_status_ = L"Game boost is disabled in DEV mode.";
        InvalidateRect(hwnd_, nullptr, FALSE);
        return 0;
    }
    std::vector<TuneSavedTweak> saved;
    tune_state_load(saved);
    int applied = 0, already = 0, failed = 0;
    std::wstring first_error;
    for (size_t i = 0; i < tweaks.size() && i < 9; ++i) {
        if (!sel[i])
            continue;
        const TuneTweak& t = *tweaks[i];
        std::vector<TuneValue> current;
        tune_read_all(t, current);
        if (tune_tweak_is_applied(t, current)) {
            ++already;
            continue;
        }
        std::wstring err;
        if (tune_apply(t, saved, err, true))
            ++applied;
        else {
            ++failed;
            if (first_error.empty())
                first_error = err;
        }
    }
    if (applied > 0) {
        optimize_load_state();
        optimize_scroll_ = 0;
    }
    if (failed > 0) {
        boost_game_status_ = L"Game boost: " + std::to_wstring(applied) + L" applied, " +
                             std::to_wstring(failed) + L" failed" +
                             (first_error.empty() ? L"" : L" \u00B7 " + first_error);
    } else if (applied > 0) {
        boost_game_status_ = L"Game boost applied: " + std::to_wstring(applied) +
                             (already > 0 ? L" new, " + std::to_wstring(already) + L" already active" : L" tweak(s)");
    } else if (already > 0) {
        boost_game_status_ = L"Game boost already active.";
    } else {
        boost_game_status_ = L"Select at least one game tweak.";
    }
    InvalidateRect(hwnd_, nullptr, FALSE);
    return applied;
}

bool MainWindow::mouse_boost_down(POINT pt)
{
    if (rect_contains(lt_.boost_btn, pt)) {
        start_boost_clean();
        return true;
    }
    for (int i = 0; i < 9; ++i) {
        if (rect_contains(lt_.boost_game_row[i], pt)) {
            bool* flags[9] = {
                &model_.settings.game_boost_game_mode,
                &model_.settings.game_boost_game_dvr,
                &model_.settings.game_boost_mmcss,
                &model_.settings.game_boost_mouse,
                &model_.settings.game_boost_hags,
                &model_.settings.game_boost_power,
                &model_.settings.game_boost_multimedia,
                &model_.settings.game_boost_priority,
                &model_.settings.game_boost_background,
            };
            *flags[i] = !*flags[i];
            persist_settings();
            InvalidateRect(hwnd_, nullptr, FALSE);
            return true;
        }
    }
    if (rect_contains(lt_.boost_btn_game, pt)) {
        apply_game_boost();
        return true;
    }
    if (rect_contains(lt_.boost_btn_all, pt)) {
        if (cleaning_)
            return true;
        apply_game_boost();
        start_boost_clean();
        return true;
    }
    return false;
}

void MainWindow::paint_boost(Canvas& c)
{
    const int pad = s(24);
    const RECT card = lt_.boost_card;
    c.boxed(card.left, card.top, card.right, card.bottom, s(8), theme_.card, theme_.border);
    const int x0 = card.left + pad;
    const int x1 = card.right - pad;
    int y = card.top + s(20);

    c.text(fonts_.title, L"PC boost & clean", RECT{ x0, y, x1, y + s(28) },
           DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, theme_.text);
    y += s(28) + s(2);
    c.text(fonts_.small, L"Cleans Safe temporary files, releases memory and trims background working sets.",
           RECT{ x0, y, x1, y + s(20) }, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX,
           theme_.text2);
    y += s(20) + s(16);

    const int mem = memory_usage_percent();
    const int col_gap = s(16);
    const int col_w = std::max(s(160), (x1 - x0 - col_gap) / 2);
    const bool scanning_boost = scanning_;
    const unsigned long long boost_bytes = scanning_boost ? 0 : safe_boost_bytes();
    const std::wstring temp_text = scanning_boost ? L"Scanning..." : format_bytes(boost_bytes);
    const int tile_h = s(84);
    auto metric = [&](int x, const std::wstring& value, const std::wstring& label, double frac) {
        c.boxed(x, y, x + col_w, y + tile_h, s(6), style_alt_row(theme_), theme_.border);
        const int bar_x = x + s(16), bar_y = y + s(14), bar_w = s(6), bar_h = tile_h - s(28);
        c.round_fill(bar_x, bar_y, bar_x + bar_w, bar_y + bar_h, bar_w / 2,
                     blend_color(theme_.card, theme_.border, 0.7));
        const int fill_h = std::clamp(static_cast<int>(std::lround(bar_h * frac)), 0, bar_h);
        if (fill_h > 0)
            c.round_fill(bar_x, bar_y + bar_h - fill_h, bar_x + bar_w, bar_y + bar_h, bar_w / 2,
                         theme_.accent);
        const int tx = bar_x + bar_w + s(14);
        c.text(fonts_.title, value, RECT{ tx, y + s(10), x + col_w - s(12), y + s(44) },
               DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, theme_.text);
        c.text(fonts_.small, label, RECT{ tx, y + s(46), x + col_w - s(12), y + s(68) },
               DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, theme_.text2);
    };
    metric(x0, std::to_wstring(mem) + L"%", L"Memory usage", mem / 100.0);
    metric(x0 + col_w + col_gap, temp_text, L"Temporary files",
           scanning_boost ? 0.35 : (boost_bytes > 0 ? 1.0 : 0.0));

    const int divider_y = lt_.boost_btn.top - s(12);
    const std::wstring hint = !boost_status_.empty()
                                  ? boost_status_
                                  : (scanning_boost ? L"Scanning temporary files..."
                                                    : L"Cleans Safe temporary files and releases memory.");
    c.text(fonts_.small, hint, RECT{ x0, divider_y - s(8) - s(20), x1, divider_y - s(8) },
           DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX,
           !boost_status_.empty() ? theme_.accent : theme_.text2);
    c.fill_rect(x0, divider_y, x1, divider_y + std::max(1, s(1)), theme_.border);

    const bool hot = rect_contains(lt_.boost_btn, mouse_) && !cleaning_;
    paint_btn(c, lt_.boost_btn, cleaning_ ? L"Boosting..." : L"Boost & clean", ButtonKind::Accent, hot, cleaning_);

    // Optional Game boost block: reversible gaming tweaks + combined Boost all.
    const RECT gc = lt_.boost_game_card;
    c.boxed(gc.left, gc.top, gc.right, gc.bottom, s(8), theme_.card, theme_.border);
    const int gx0 = gc.left + pad;
    const int gx1 = gc.right - pad;
    int gy = gc.top + s(20);
    c.text(fonts_.title, L"Game boost", RECT{ gx0, gy, gx1, gy + s(28) },
           DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, theme_.text);
    c.text(fonts_.small, L"Optional", RECT{ gx0, gy, gx1, gy + s(28) },
           DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, theme_.text2);
    gy += s(28) + s(2);
    c.text(fonts_.small, L"Optional gaming tweaks. Reversible anytime from Optimize.",
           RECT{ gx0, gy, gx1, gy + s(20) },
           DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, theme_.text2);

    static const wchar_t* kRowTitles[9] = {
        L"Enable Game Mode",
        L"Disable background recording",
        L"Prioritize games in MMCSS",
        L"Disable mouse acceleration",
        L"Hardware GPU scheduling (HAGS)",
        L"Disable Power Throttling",
        L"Multimedia & network responsiveness",
        L"Foreground CPU priority",
        L"Block background Store apps",
    };
    static const wchar_t* kRowHints[9] = {
        L"Focuses CPU/GPU on the active game; holds update/restart distractions",
        L"Turns off Game DVR / App Capture background recording",
        L"Higher scheduling priority for game audio and GPU work",
        L"Raw 1:1 aim without Enhance pointer precision",
        L"Needs a Windows restart; try off if a game stutters",
        L"Stops Windows throttling CPU work; may reduce battery life",
        L"Less CPU reserved for background audio; lifts network throttling",
        L"Longer CPU time slices for the foreground game or app",
        L"Stops Store/UWP apps in background; notifications may be delayed",
    };
    const bool gsel[9] = {
        model_.settings.game_boost_game_mode,
        model_.settings.game_boost_game_dvr,
        model_.settings.game_boost_mmcss,
        model_.settings.game_boost_mouse,
        model_.settings.game_boost_hags,
        model_.settings.game_boost_power,
        model_.settings.game_boost_multimedia,
        model_.settings.game_boost_priority,
        model_.settings.game_boost_background,
    };
    for (int i = 0; i < 9; ++i) {
        const RECT row = lt_.boost_game_row[i];
        const RECT box = lt_.boost_game_check[i];
        const bool hovered = rect_contains(row, mouse_);
        paint_check(c, box, gsel[i], false, false, hovered, hovered && mouse_pressed_);
        const int tx = box.right + s(10);
        const int split = gx0 + s(280);
        c.text(fonts_.body, kRowTitles[i], RECT{ tx, row.top, split - s(10), row.bottom },
               DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, theme_.text);
        c.text(fonts_.small, kRowHints[i], RECT{ split, row.top, gx1, row.bottom },
               DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, theme_.text2);
    }
    const int btn_y = lt_.boost_btn_all.top;
    const int divider_y2 = btn_y - s(10);
    c.fill_rect(gx0, divider_y2, gx1, divider_y2 + std::max(1, s(1)), theme_.border);
    const int status_right = lt_.boost_btn_game.left - s(12);
    if (!boost_game_status_.empty()) {
        const bool bad = boost_game_status_.find(L"failed") != std::wstring::npos;
        c.text(fonts_.small, boost_game_status_, RECT{ gx0, btn_y, status_right, btn_y + s(32) },
               DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX,
               bad ? theme_.bad : theme_.accent);
    }
    const bool game_hot = rect_contains(lt_.boost_btn_game, mouse_) && !cleaning_;
    paint_btn(c, lt_.boost_btn_game, L"Game boost", ButtonKind::Neutral, game_hot, cleaning_);
    const bool all_hot = rect_contains(lt_.boost_btn_all, mouse_) && !cleaning_;
    paint_btn(c, lt_.boost_btn_all, cleaning_ ? L"Boosting..." : L"Boost all", ButtonKind::Accent, all_hot, cleaning_);
}

void MainWindow::paint_clean(Canvas& c)
{
    bool expert = model_.settings.expert_mode;
    paint_segments(c, lt_.seg_std, lt_.seg_expert, expert);

    if (expert) {
        draw_text_edit(c, fonts_.body, search_edit_, lt_.search, theme_.text, theme_.text2, L"Search rules...",
                       focus_ == FocusCleanSearch, theme_.control, theme_.border, theme_.accent, caret_on_);
    }
    // One primary action per view: Clean when there is selected work, otherwise Analyze.
    bool busy = scanning_ || cleaning_;
    size_t selected_rules = 0;
    selected_scan_bytes(&selected_rules);
    const bool report_shown = show_last_report_ && !last_report_.rules.empty();
    const bool clean_primary = selected_rules > 0 && !busy && !report_shown;
    bool hover_primary = rect_contains(lt_.btn_primary, mouse_) && !busy;
    paint_btn(c, lt_.btn_primary, L"Analyze", clean_primary ? ButtonKind::Neutral : ButtonKind::Accent,
              hover_primary, busy);

    if (expert)
        paint_clean_expert(c);
    else
        paint_clean_standard(c);
    paint_clean_footer(c);
}

void MainWindow::paint_segments(Canvas& c, RECT a, RECT b, bool expert)
{
    paint_segmented(c, { a, b }, { L"Standard", L"Expert" }, expert ? 1 : 0, mouse_);
    if (clean_focus_ == CleanFocusSegments && clean_kbd_focus_) {
        RECT r = expert ? b : a;
        paint_focus_ring(c, r, s(6), theme_.accent, theme_.on_accent);
    }
}

void MainWindow::paint_global_level_bar(Canvas& c, bool expert)
{
    // Global level bar: apply one level to every app at once. In Expert mode
    // it sits above the detailed tree so both workflows are available.
    const RECT bar = lt_.std_global_bar;
    c.boxed(bar.left, bar.top, bar.right, bar.bottom, s(8), theme_.card, theme_.border);
    c.text(fonts_.body_strong, expert ? L"Levels" : L"All apps",
           RECT{ bar.left + s(16), bar.top, bar.left + s(100), bar.bottom },
           DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, theme_.text);
    int glvl = global_std_level();
    std::wstring hint;
    if (glvl >= 0)
        hint = L"Everything at level: " + std::wstring(clean_level_name(static_cast<CleanLevel>(glvl)));
    else
        hint = expert ? L"Custom selection \u00B7 click one to apply to all apps, or tick rules below"
                      : L"Custom per-app selection \u00B7 click one to apply to all apps";
    c.text(fonts_.small, hint, RECT{ bar.left + s(104), bar.top, lt_.std_global_pill[0].left - s(12), bar.bottom },
           DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, theme_.text2);
    std::vector<std::wstring> labels = { L"Off", L"1 Minimal", L"2 Standard", L"3 Full" };
    for (int k = 0; k < 4; ++k) {
        RECT pr = lt_.std_global_pill[k];
        bool is_active = (glvl == k);
        bool hov = rect_contains(pr, mouse_);
        bool pressed = hov && mouse_pressed_;
        COLORREF fill = is_active ? (pressed ? style_accent_pressed(theme_) : theme_.accent)
                                  : (pressed ? style_press_fill(theme_) : (hov ? theme_.hover : theme_.control));
        COLORREF edge = is_active ? theme_.accent : style_button_border(theme_);
        COLORREF fg = is_active ? theme_.on_accent : (hov ? theme_.text : theme_.text);
        c.boxed(pr.left, pr.top, pr.right, pr.bottom, s(6), fill, edge);
        c.text(is_active ? fonts_.small_strong : fonts_.small, labels[static_cast<size_t>(k)],
               inset_rect(pr, s(3), 0), DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, fg);
    }
}

void MainWindow::paint_clean_standard(Canvas& c)
{
    paint_global_level_bar(c, false);
    RECT card = lt_.std_list;
    c.boxed(card.left, card.top, card.right, card.bottom, s(8), theme_.card, theme_.border);
    if (std_flat_.empty()) {
        paint_empty(c, card, L"No featured apps are available",
                    L"Open Expert mode to see every detected rule.");
        return;
    }
    RECT view = inset_rect(card, s(2), s(2));
    // Per-group levels are cached (dirty-flagged with the selection totals):
    // deriving them per visible row per frame walks the whole rule DB.
    if (group_levels_dirty_ || cached_group_levels_.size() != std_groups_.size()) {
        cached_group_levels_.assign(std_groups_.size(), -2);
        for (size_t gi = 0; gi < std_groups_.size(); ++gi)
            cached_group_levels_[gi] = model_.group_level(std_groups_[gi]);
        group_levels_dirty_ = false;
    }
    for (int i = 0; i < static_cast<int>(std_flat_.size()); ++i) {
        RECT r = std_row_rect(i);
        if (r.bottom <= view.top || r.top >= view.bottom)
            continue;
        if (r.top < view.top || r.bottom > view.bottom)
            continue; // skip partial rows (keeps cards clean)
        const StdRow& row = std_flat_[i];
        if (row.header) {
            c.text(fonts_.small_strong, row.label, RECT{ r.left + s(14), r.top, r.right - s(20), r.bottom },
                   DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, theme_.text2);
            continue;
        }
        const AppGroup& g = std_groups_[row.group_index];
        bool hover = rect_contains(r, mouse_);
        bool pressed = hover && mouse_pressed_;
        bool selected = std_selected_ == static_cast<int>(row.group_index);
        bool focused = clean_focus_ == CleanFocusList && clean_kbd_focus_ &&
                       (clean_focus_row_ == i || (clean_focus_row_ < 0 && selected));
        COLORREF row_fill = selected ? (focused ? style_selected_focus_card(theme_) : style_selected_card(theme_))
                                     : (pressed ? style_pressed_card(theme_)
                                                : (hover ? style_hover_card(theme_) : theme_.card));
        if (hover || pressed || selected || focused) {
            RECT rr{ r.left + s(6), r.top + s(2), r.right - s(6), r.bottom - s(2) };
            if (focused)
                paint_focus_ring(c, rr, s(6), row_fill, theme_.accent);
            else
                c.round_fill(rr.left, rr.top, rr.right, rr.bottom, s(6), row_fill);
        }

        const int level = static_cast<size_t>(row.group_index) < cached_group_levels_.size()
                              ? cached_group_levels_[static_cast<size_t>(row.group_index)]
                              : -2;
        // Compute stats of available rules.
        int avail_rules = 0;
        int enabled_rules = 0;
        bool has_session = false;
        for (size_t idx : g.rule_indices) {
            if (idx >= model_.rules.size())
                continue;
            const Rule& rule = model_.rules[idx];
            if (!rule_is_available(rule))
                continue;
            ++avail_rules;
            if (enabled_set_.count(rule.id))
                ++enabled_rules;
            if (rule.risk == RiskClass::Session)
                has_session = true;
        }

        // Right side layout: Options button, level pills, size column.
        RECT opt{ r.right - s(12) - s(86), r.top + (r.bottom - r.top - s(28)) / 2, r.right - s(12),
                  r.top + (r.bottom - r.top - s(28)) / 2 + s(28) };
        int pill_w = s(80), pill_gap = s(4);
        int pills_w = pill_w * 4 + pill_gap * 3;
        RECT pills_base{ opt.left - s(12) - pills_w, opt.top, opt.left - s(12), opt.bottom };
        std::vector<RECT> pills;
        for (int k = 0; k < 4; ++k)
            pills.push_back(RECT{ pills_base.left + k * (pill_w + pill_gap), pills_base.top,
                                  pills_base.left + k * (pill_w + pill_gap) + pill_w, pills_base.bottom });
        int size_right = pills_base.left - s(16);
        RECT size_rect{ std::max(static_cast<int>(r.left) + s(14), size_right - s(96)), r.top + s(8), size_right, r.top + s(28) };
        RECT items_rect{ size_rect.left, r.top + s(28), size_right, r.top + s(46) };

        // Scan totals for enabled rules of this group (deduped across rules so
        // overlapping builtin + Winapp2 rules are never counted twice).
        recompute_effective_totals();
        unsigned long long bytes = 0;
        size_t items = 0;
        bool any_scanned = false;
        for (size_t idx : g.rule_indices) {
            if (idx >= model_.rules.size())
                continue;
            const Rule& rule = model_.rules[idx];
            if (!enabled_set_.count(rule.id) || !rule_is_available(rule))
                continue;
            if (idx < scan_requested_.size() && scan_requested_[idx] && idx < scan_result_valid_.size() &&
                scan_result_valid_[idx]) {
                any_scanned = true;
                if (idx < effective_rule_bytes_.size()) {
                    bytes += effective_rule_bytes_[idx];
                    items += effective_rule_items_[idx];
                }
            }
        }

        // App name + Custom badge + description. Reserve the badge width in
        // the name rect so a long name ellipsizes before the badge instead
        // of running underneath it.
        int name_x = r.left + s(14);
        const bool show_custom = level == -1;
        const int custom_bw = show_custom ? badge_width(c, L"Custom") : 0;
        int name_right = static_cast<int>(size_rect.left) - s(8) - (show_custom ? custom_bw + s(10) : 0);
        c.text(fonts_.body_strong, g.name, RECT{ name_x, r.top + s(6), std::max(name_x + s(40), name_right), r.top + s(28) },
               DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, theme_.text);
        if (show_custom) {
            SIZE ns = c.text_size(fonts_.body_strong, g.name);
            int bx = std::min(name_x + static_cast<int>(ns.cx) + s(10) + custom_bw, static_cast<int>(size_rect.left) - s(6));
            paint_badge(c, bx, r.top + s(17), L"Custom", theme_.warn,
                        blend_color(theme_.card, theme_.warn, theme_.dark ? 0.18 : 0.12));
        }
        std::wstring desc = std::to_wstring(avail_rules) + (avail_rules == 1 ? L" rule" : L" rules") +
                            L" available";
        if (has_session)
            desc += L" \u00B7 Full level includes sign-in data";
        c.text(fonts_.small, desc, RECT{ name_x, r.top + s(28), std::max(name_x + s(40), static_cast<int>(size_rect.left) - s(8)), r.top + s(46) },
               DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, theme_.text2);

        if (any_scanned) {
            c.text(fonts_.body_strong, format_bytes(bytes), size_rect,
                   DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, bytes > 0 ? theme_.accent : theme_.text2);
            c.text(fonts_.small, format_count(items) + L" items", items_rect,
                   DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, theme_.text2);
        } else {
            c.text(fonts_.small, enabled_rules ? L"Not analyzed" : L"", RECT{ size_rect.left, r.top + s(8), size_right, r.top + s(46) },
                   DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, style_disabled(theme_));
        }

        // Level pills.
        std::vector<std::wstring> labels = { L"Off", L"1 Minimal", L"2 Standard", L"3 Full" };
        int active = (level >= 0 && level <= 3) ? level : -1;
        for (int k = 0; k < 4; ++k) {
            RECT pr = pills[static_cast<size_t>(k)];
            bool is_active = k == active;
            bool hov = rect_contains(pr, mouse_);
            bool pressed = hov && mouse_pressed_;
            COLORREF fill = is_active ? (pressed ? style_accent_pressed(theme_) : theme_.accent)
                                      : (pressed ? style_press_fill(theme_) : (hov ? theme_.hover : theme_.control));
            COLORREF edge = is_active ? theme_.accent : style_button_border(theme_);
            COLORREF fg = is_active ? theme_.on_accent : theme_.text;
            if (k == 3 && has_session && !is_active)
                edge = blend_color(theme_.border, theme_.bad, 0.45);
            c.boxed(pr.left, pr.top, pr.right, pr.bottom, s(6), fill, edge);
            c.text(is_active ? fonts_.small_strong : fonts_.small, labels[static_cast<size_t>(k)],
                   inset_rect(pr, s(3), 0), DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, fg);
        }
        bool opt_hover = rect_contains(opt, mouse_);
        paint_btn(c, opt, L"Options", ButtonKind::Neutral, opt_hover);
    }
    // Scrollbar.
    int total_h = 0;
    for (const StdRow& row : std_flat_)
        total_h += row.header ? s(30) : s(58);
    total_h += s(12);
    int view_h = std::max(1, static_cast<int>(card.bottom - card.top));
    if (total_h > view_h) {
        RECT track = lt_.std_scroll;
        int max_off = std::max(0, total_h - view_h);
        int offset = std::min(std_scroll_, max_off);
        bool hover = rect_contains(RECT{ card.right - s(18), card.top, card.right, card.bottom }, mouse_);
        c.round_fill(track.left, track.top, track.right, track.bottom, s(4), blend_color(theme_.card, theme_.bg, 0.6));
        draw_scrollbar(c, track, total_h, view_h, offset, hover, std_drag_scroll_, theme_);
    }
}

void MainWindow::paint_clean_expert(Canvas& c)
{
    recompute_effective_totals();
    paint_global_level_bar(c, true);
    const RECT card = lt_.tree_card;
    c.boxed(card.left, card.top, card.right, card.bottom, s(8), theme_.card, theme_.border);

    // Column header.
    int size_right = lt_.tree_body.right - s(kScrollContentInset);
    c.text(fonts_.small_strong, L"Rule", RECT{ lt_.tree_head.left + s(86), lt_.tree_head.top, size_right - s(108), lt_.tree_head.bottom },
           DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, theme_.text2);
    c.text(fonts_.small_strong, L"Items", RECT{ size_right - s(108), lt_.tree_head.top, size_right, lt_.tree_head.bottom },
           DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, theme_.text2);
    c.fill_rect(card.left + s(1), lt_.tree_head.bottom - s(1), card.right - s(1), lt_.tree_head.bottom, theme_.border);

    const RECT view = lt_.tree_body;
    const int row_h = s(30);
    const int total_h = static_cast<int>(expert_rows_.size()) * row_h + s(6);
    const int view_h = std::max(1, static_cast<int>(view.bottom - view.top));
    const int max_scroll = std::max(0, total_h - view_h);
    if (expert_scroll_ > max_scroll)
        expert_scroll_ = max_scroll;

    if (expert_rows_.empty()) {
        paint_empty(c, view, L"No rules match", L"Clear the search or enable undetected entries in Settings.");
    }

    for (int i = 0; i < static_cast<int>(expert_rows_.size()); ++i) {
        RECT r = expert_row_rect(i);
        if (r.bottom <= view.top || r.top >= view.bottom)
            continue;
        if (r.top < view.top || r.bottom > view.bottom)
            continue;
        const ExpertRow& row = expert_rows_[i];
        const bool hover = rect_contains(r, mouse_);
        const bool pressed = hover && mouse_pressed_;
        const bool list_focused = clean_focus_ == CleanFocusList && clean_kbd_focus_ && clean_focus_row_ == i;
        const bool chev_focused = clean_focus_ == CleanFocusChevrons && clean_kbd_focus_ && clean_focus_row_ == i;
        auto paint_chevron = [&](bool expanded) {
            RECT chev = expert_chevron_rect(i);
            bool chov = rect_contains(chev, mouse_);
            bool cpress = chov && mouse_pressed_;
            COLORREF cfill = cpress ? style_press_fill(theme_) : (chov ? style_hover_fill(theme_) : theme_.card);
            if (chov || cpress || chev_focused) {
                if (chev_focused)
                    paint_focus_ring(c, chev, s(4), cfill, theme_.accent);
                else
                    c.round_fill(chev.left, chev.top, chev.right, chev.bottom, s(4), cfill);
            }
            c.text(fonts_.icons_small, expanded ? glyph::kChevronDown : glyph::kChevronRight, chev,
                   DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, chov ? theme_.text : theme_.text2);
        };
        if (row.kind == ExpertRow::Category) {
            COLORREF hfill = pressed ? style_pressed_card(theme_) : (hover ? style_hover_card(theme_) : style_header_bg(theme_));
            RECT hr{ r.left + s(4), r.top + s(1), r.right - s(4), r.bottom - s(1) };
            if (list_focused)
                paint_focus_ring(c, hr, s(5), hfill, theme_.accent);
            else
                c.round_fill(hr.left, hr.top, hr.right, hr.bottom, s(5), hfill);
            if (row.key != L"all") {
                auto it = expanded_.find(row.key);
                bool exp = search_edit_.text.empty() ? (it == expanded_.end() ? true : it->second) : true;
                paint_chevron(exp);
            }
            size_t on = 0, total = 0;
            bool hs = false;
            expert_group_checked(row.key, &on, &total, &hs);
            RECT box = expert_check_rect(i);
            paint_check(c, box, total > 0 && on == total, on > 0 && on < total, total == 0, hover,
                        pressed);
            // Upper-case category label.
            std::wstring label = row.label;
            for (wchar_t& ch : label) {
                if (ch >= L'a' && ch <= L'z')
                    ch = static_cast<wchar_t>(ch - L'a' + L'A');
            }
            c.text(fonts_.small_strong, label, RECT{ card.left + s(58), r.top, r.right - s(8), r.bottom },
                   DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, theme_.text2);
            if (total > 0) {
                c.text(fonts_.small, std::to_wstring(on) + L" / " + std::to_wstring(total),
                       RECT{ size_right - s(110), r.top, size_right, r.bottom },
                       DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, theme_.text2);
            }
            continue;
        }
        if (row.kind == ExpertRow::Group) {
            RECT hr{ r.left + s(4), r.top + s(1), r.right - s(4), r.bottom - s(1) };
            COLORREF gfill = pressed ? style_pressed_card(theme_) : (hover ? style_hover_card(theme_) : theme_.card);
            if (list_focused)
                paint_focus_ring(c, hr, s(5), gfill, theme_.accent);
            else if (hover || pressed || chev_focused)
                c.round_fill(hr.left, hr.top, hr.right, hr.bottom, s(5), gfill);
            auto it = expanded_.find(row.key);
            bool exp = search_edit_.text.empty() ? (it != expanded_.end() && it->second) : true;
            paint_chevron(exp);
            size_t on = 0, total = 0;
            bool hs = false;
            expert_group_checked(row.key, &on, &total, &hs);
            RECT box = expert_check_rect(i);
            paint_check(c, box, total > 0 && on == total, on > 0 && on < total, total == 0, hover, pressed);
            c.text(fonts_.body_strong, row.label, RECT{ card.left + s(72), r.top, r.right - s(8), r.bottom },
                   DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, theme_.text);
            if (total > 0) {
                c.text(fonts_.small, std::to_wstring(on) + L" / " + std::to_wstring(total),
                       RECT{ size_right - s(80), r.top, size_right, r.bottom },
                       DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, theme_.text2);
            }
            continue;
        }
        // Rule row.
        const Rule& rule = model_.rules[row.rule_index];
        const bool selected = expert_selected_rule_ == static_cast<int>(row.rule_index);
        const bool on = enabled_set_.count(rule.id) != 0;
        RECT hr{ r.left + s(4), r.top + s(1), r.right - s(4), r.bottom - s(1) };
        COLORREF rfill = selected ? (list_focused ? style_selected_focus_card(theme_) : style_selected_card(theme_))
                                  : (pressed ? style_pressed_card(theme_)
                                             : (hover ? style_hover_card(theme_) : theme_.card));
        if (list_focused)
            paint_focus_ring(c, hr, s(5), rfill, theme_.accent);
        else if (selected || hover || pressed)
            c.round_fill(hr.left, hr.top, hr.right, hr.bottom, s(5), rfill);
        RECT box = expert_check_rect(i);
        paint_check(c, box, on, false, false, hover, pressed);

        // Compute badge widths to clip the name.
        int badge_w = 0;
        if (rule.risk != RiskClass::Safe) {
            std::wstring label = rule.risk == RiskClass::Session ? L"Signs out" : risk_class_label(rule.risk);
            badge_w += badge_width(c, label) + s(6);
        }
        if (rule.needs_admin)
            badge_w += badge_width(c, L"Admin") + s(6);
        int size_left = size_right - s(108);
        int badge_right = size_left - s(8);
        int name_x = card.left + s(86);
        int name_right = std::max(name_x + s(30), badge_right - badge_w);
        c.text(fonts_.body, row.label, RECT{ name_x, r.top, name_right, r.bottom },
               DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, theme_.text);
        if (badge_w > 0)
            paint_risk_badge(c, badge_right, (r.top + r.bottom) / 2, rule);
        // Size + items column from the current scan.
        if (row.rule_index < scan_results_.size() && row.rule_index < scan_result_valid_.size() &&
            scan_result_valid_[row.rule_index] && row.rule_index < scan_requested_.size() &&
            scan_requested_[row.rule_index]) {
            const unsigned long long eff_bytes =
                row.rule_index < effective_rule_bytes_.size() ? effective_rule_bytes_[row.rule_index] : 0;
            const size_t eff_items =
                row.rule_index < effective_rule_items_.size() ? effective_rule_items_[row.rule_index] : 0;
            std::wstring text = format_bytes(eff_bytes) + L" \u00B7 " + format_count(eff_items);
            c.text(fonts_.small, text, RECT{ size_left, r.top, size_right, r.bottom },
                   DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX,
                   eff_bytes > 0 ? theme_.text : theme_.text2);
        } else if (rule.needs_admin) {
            c.text(fonts_.small, L"Admin", RECT{ size_left, r.top, size_right, r.bottom },
                   DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, style_disabled(theme_));
        }
    }

    // Scrollbar.
    if (total_h > view_h) {
        bool hover = rect_contains(RECT{ card.right - s(20), view.top, card.right, view.bottom }, mouse_);
        draw_scrollbar(c, lt_.tree_scroll, total_h, view_h, expert_scroll_, hover, expert_drag_scroll_, theme_);
    }

    paint_clean_details(c);
}

void MainWindow::paint_clean_details(Canvas& c)
{
    const RECT card = lt_.details_card;
    c.boxed(card.left, card.top, card.right, card.bottom, s(8), theme_.card, theme_.border);
    const int pad = s(16);
    const int x0 = card.left + pad, x1 = card.right - pad;

    if (expert_selected_rule_ < 0 || expert_selected_rule_ >= static_cast<int>(model_.rules.size())) {
        paint_empty(c, RECT{ card.left, card.top, card.right, card.bottom - s(40) }, L"No rule selected",
                    L"Click a rule to inspect its targets and scan items.", true);
        return;
    }
    const size_t idx = static_cast<size_t>(expert_selected_rule_);
    const Rule& rule = model_.rules[idx];
    const int rule_h = s(26);

    // Title + badges.
    paint_risk_badge(c, x1, card.top + pad + s(10), rule);
    c.text(fonts_.body_strong, rule_label_text(rule), RECT{ x0, card.top + pad, x1 - s(20), card.top + pad + rule_h },
           DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, theme_.text);

    int y = card.top + pad + rule_h + s(2);
    std::wstring meta = std::wstring(L"Source: ") + rule_source_key(rule.source) + L"  \u00B7  " + rule.category +
                        L"  \u00B7  " + rule.group;
    c.text(fonts_.small, meta, RECT{ x0, y, x1, y + s(18) }, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX,
           theme_.text2);
    y += s(22);

    // Description (wrapped, max 3 lines).
    if (!rule.description.empty()) {
        int used = draw_wrapped(c, fonts_.small, rule.description, RECT{ x0, y, x1, y + s(54) }, theme_.text2, s(17), 3);
        y += used + s(4);
    }
    if (rule.has_warning && !rule.warning.empty()) {
        int used = draw_wrapped(c, fonts_.small_strong, rule.warning, RECT{ x0, y, x1, y + s(52) },
                                rule.risk == RiskClass::Session ? theme_.bad : theme_.warn, s(17), 3);
        y += used + s(4);
    }

    // Targets list.
    int items_top = lt_.details_items.top;
    int targets_bottom = std::max(y + s(24), items_top - s(8));
    c.text(fonts_.small_strong, L"TARGETS", RECT{ x0, y, x1, y + s(16) },
           DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, theme_.text2);
    y += s(18);
    auto draw_target = [&](const std::wstring& text) -> bool {
        if (y + s(18) > targets_bottom)
            return false;
        c.text(fonts_.small, ellipsize_middle(c, fonts_.small, text, x1 - x0), RECT{ x0, y, x1, y + s(18) },
               DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, theme_.text);
        y += s(18);
        return true;
    };
    for (const FileKey& fk : rule.file_keys) {
        if (!draw_target(joined_file_key(rule, fk)))
            break;
    }
    for (const RegKey& rk : rule.reg_keys) {
        std::wstring text = rk.path + (rk.value_only ? L"|" + rk.value : L"");
        if (!draw_target(text))
            break;
    }

    // Divider above the items preview.
    c.fill_rect(x0, items_top - s(5), x1, items_top - s(4), theme_.border);

    const RuleScanResult* res = nullptr;
    if (idx < scan_results_.size() && idx < scan_result_valid_.size() && scan_result_valid_[idx] &&
        idx < scan_requested_.size() && scan_requested_[idx])
        res = &scan_results_[idx];

    if (show_items_) {
        if (!res) {
            c.text(fonts_.small, L"Run Analyze to list the exact items this rule matches.",
                   RECT{ x0, items_top, x1, items_top + s(30) }, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX,
                   theme_.text2);
        } else {
            int item_h = s(24);
            RECT list = inset_rect(lt_.details_items, s(4), s(4));
            int total_h = static_cast<int>(res->items.size()) * item_h + s(4);
            int view_h = std::max(1, static_cast<int>(list.bottom - list.top));
            int max_scroll = std::max(0, total_h - view_h);
            if (items_scroll_ > max_scroll)
                items_scroll_ = max_scroll;
            if (res->items.empty())
                c.text(fonts_.small, L"No items matched in the last scan.", RECT{ x0, items_top, x1, items_top + s(30) },
                       DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, theme_.text2);
            for (int i = 0; i < static_cast<int>(res->items.size()); ++i) {
                int ry = list.top + s(2) + i * item_h - items_scroll_;
                if (ry < list.top || ry + item_h > list.bottom)
                    continue;
                const ScanItem& it = res->items[static_cast<size_t>(i)];
                RECT rr{ list.left, ry, list.right - s(24), ry + item_h };
                bool hover = rect_contains(rr, mouse_);
                bool pressed = hover && mouse_pressed_;
                RECT box = details_item_check_rect(rr, item_h);
                paint_check(c, box, it.selected, false, false, hover, pressed);
                std::wstring label = (it.kind == ScanItem::Kind::RegValue)
                                         ? (it.path + L"|" + it.value)
                                         : it.path;
                c.text(fonts_.small, ellipsize_middle(c, fonts_.small, label, rr.right - rr.left - s(110)),
                       RECT{ box.right + s(6), ry, rr.right - s(64), ry + item_h },
                       DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, theme_.text);
                if (it.kind == ScanItem::Kind::File) {
                    c.text(fonts_.small, format_bytes(it.size), RECT{ rr.right - s(64), ry, rr.right, ry + item_h },
                           DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, theme_.text2);
                }
            }
            if (total_h > view_h) {
                bool hover = rect_contains(lt_.details_items, mouse_);
                draw_scrollbar(c, lt_.details_items_scroll, total_h, view_h, items_scroll_, hover, false, theme_);
            }
        }
    } else {
        const unsigned long long eff_b = idx < effective_rule_bytes_.size() ? effective_rule_bytes_[idx] : 0;
        const size_t eff_i = idx < effective_rule_items_.size() ? effective_rule_items_[idx] : 0;
        std::wstring hint = res ? (format_bytes(eff_b) + L" matched \u00B7 " + format_count(eff_i) + L" items")
                                : L"Not analyzed yet";
        if (res && res->skipped > 0)
            hint += L" \u00B7 " + format_count(res->skipped) + L" skipped";
        c.text(fonts_.small, hint, RECT{ x0, items_top, x1, items_top + s(26) },
               DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, theme_.text2);
    }

    // Bottom buttons.
    bool hover_view = rect_contains(lt_.details_btn_view, mouse_);
    paint_btn(c, lt_.details_btn_view, show_items_ ? L"Hide items" : L"View items", ButtonKind::Neutral, hover_view,
              res == nullptr && !show_items_);
    bool hover_ex = rect_contains(lt_.details_btn_exclude, mouse_);
    paint_btn(c, lt_.details_btn_exclude, L"Exclude...", ButtonKind::Neutral, hover_ex, rule.file_keys.empty());
}

void MainWindow::paint_clean_footer(Canvas& c)
{
    const RECT f = lt_.footer;
    c.boxed(f.left, f.top, f.right, f.bottom, s(8), theme_.card, theme_.border);
    const int tx = f.left + s(16);
    const int ty0 = f.top, ty1 = f.bottom;

    auto draw_progress = [&](const std::wstring& label, int done, int total, const std::wstring& button_label) {
        c.text(fonts_.body, label, RECT{ tx, ty0, f.left + s(420), ty1 },
               DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, theme_.text);
        RECT bar{ f.left + s(430), (f.top + f.bottom) / 2 - s(3), lt_.footer_action.left - s(16),
                  (f.top + f.bottom) / 2 + s(3) };
        (void)bar;
        if (bar.right > bar.left + s(20)) {
            c.round_fill(bar.left, bar.top, bar.right, bar.bottom, s(3), style_hover_fill(theme_));
            double frac = total > 0 ? static_cast<double>(done) / total : 0.0;
            frac = std::max(0.0, std::min(1.0, frac));
            int fill_r = bar.left + static_cast<int>((bar.right - bar.left) * frac);
            if (fill_r > bar.left + s(2))
                c.round_fill(bar.left, bar.top, fill_r, bar.bottom, s(3), theme_.accent);
        }
        bool hover = rect_contains(lt_.footer_action, mouse_);
        paint_btn(c, lt_.footer_action, button_label, ButtonKind::Neutral, hover);
    };

    if (cleaning_ && clean_shared_) {
        int total = clean_shared_->total;
        int cur = clean_shared_->current.load();
        std::wstring name;
        {
            std::lock_guard<std::mutex> lock(clean_shared_->name_mutex);
            name = clean_shared_->current_name;
        }
        std::wstring label = L"Cleaning \u00B7 " + name + L" \u00B7 " +
                             format_count(clean_shared_->items_done.load()) + L" items (" +
                             std::to_wstring(cur) + L"/" + std::to_wstring(total) + L")";
        draw_progress(label, cur, total, L"Cancel");
        return;
    }
    if (scanning_) {
        std::wstring label = L"Analyzing \u00B7 " + std::to_wstring(scan_done_count_) + L" / " +
                             std::to_wstring(scan_total_count_) + L" rules";
        draw_progress(label, scan_done_count_, scan_total_count_, L"Stop");
        return;
    }

    if (show_last_report_ && !last_report_.rules.empty()) {
        std::wstring text = report_summary_line(last_report_);
        if (!status_.empty())
            text = status_ + L"  \u00B7  " + text;
        c.text(fonts_.body, text, RECT{ tx, ty0, lt_.footer_dismiss.left - s(10), ty1 },
               DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, theme_.text);
        bool hover_dismiss = rect_contains(lt_.footer_action, mouse_);
        paint_btn(c, lt_.footer_action, L"Dismiss", ButtonKind::Neutral, hover_dismiss);
        if (!last_log_path_.empty()) {
            bool hover_log = rect_contains(lt_.footer_link, mouse_);
            paint_btn(c, lt_.footer_link, L"Open log", ButtonKind::Link, hover_log);
        }
        return;
    }

    size_t count = 0;
    unsigned long long bytes = selected_scan_bytes(&count);
    bool any_scanned = false;
    for (size_t i = 0; i < model_.rules.size() && i < scan_requested_.size(); ++i) {
        if (scan_requested_[i] && i < scan_result_valid_.size() && scan_result_valid_[i] &&
            enabled_set_.count(model_.rules[i].id)) {
            any_scanned = true;
            break;
        }
    }
    std::wstring summary;
    if (!status_.empty()) {
        summary = status_;
    } else if (count == 0) {
        summary = L"Nothing selected. Pick a level (Standard) or tick rules (Expert).";
    } else if (any_scanned) {
        summary = std::to_wstring(count) + (count == 1 ? L" rule selected \u00B7 " : L" rules selected \u00B7 ") +
                  format_bytes(bytes) + L" to clean";
    } else {
        summary = std::to_wstring(count) + (count == 1 ? L" rule selected \u00B7 " : L" rules selected \u00B7 ") +
                  L"press Analyze to see what will be cleaned";
    }
    c.text(fonts_.body, summary, RECT{ tx, ty0, lt_.footer_action.left - s(12), ty1 },
           DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, theme_.text);

    std::wstring btn_label = (any_scanned && bytes > 0) ? (L"Clean " + format_bytes(bytes)) : L"Clean";
    bool hover_clean = rect_contains(lt_.footer_action, mouse_);
    paint_btn(c, lt_.footer_action, btn_label, count > 0 ? ButtonKind::Accent : ButtonKind::Neutral,
              hover_clean, count == 0);
}

bool MainWindow::mouse_clean_down(POINT pt, bool ctrl, bool shift)
{
    // Header: mode toggle.
    if (rect_contains(lt_.seg_std, pt)) {
        clean_focus_ = CleanFocusSegments;
        if (model_.settings.expert_mode) {
            model_.settings.expert_mode = false;
            persist_settings();
            focus_ = FocusNone;
            rebuild_clean_lists();
            relayout();
        }
        return true;
    }
    if (rect_contains(lt_.seg_expert, pt)) {
        clean_focus_ = CleanFocusSegments;
        if (!model_.settings.expert_mode) {
            model_.settings.expert_mode = true;
            persist_settings();
            rebuild_clean_lists();
            relayout();
        }
        return true;
    }
    if (model_.settings.expert_mode && rect_contains(lt_.search, pt)) {
        focus_ = FocusCleanSearch;
        search_edit_.active = true;
        return true;
    }
    if (rect_contains(lt_.btn_primary, pt)) {
        if (scanning_ || cleaning_)
            return true;
        focus_ = FocusNone;
        start_analyze(all_enabled_available_rules(), L"manual", false);
        return true;
    }

    // Footer buttons.
    if (rect_contains(lt_.footer_action, pt)) {
        clean_focus_ = CleanFocusFooter;
        if (cleaning_) {
            cancel_clean();
        } else if (scanning_) {
            scanning_ = false;
            clean_after_scan_ = false;
            scan_gen_ = 0;
            scan_run_gen_ = 0;
            scan_results_.clear();
            scan_result_valid_.clear();
            scan_requested_.clear();
            scan_run_indices_.clear();
            status_.clear();
            // Drop whatever the running workers still return.
            pool_.begin_generation(model_.settings.exclusions);
            pool_.reclaim_idle_workers();
            set_status(L"Analysis stopped.");
        } else if (show_last_report_ && !last_report_.rules.empty()) {
            show_last_report_ = false;
            last_report_ = CleanReport{};
            status_.clear();
        } else {
            // Painted disabled when nothing is selected: never activates.
            if (all_enabled_available_rules().empty())
                return true;
            focus_ = FocusNone;
            start_analyze(all_enabled_available_rules(), L"manual", true);
        }
        return true;
    }
    if (rect_contains(lt_.footer_link, pt) && !last_log_path_.empty() && show_last_report_) {
        open_log_file();
        return true;
    }

    // Click outside a text field removes focus.
    focus_ = FocusNone;

    // Global level bar works in both Standard and Expert mode.
    if (rect_contains(lt_.std_global_bar, pt)) {
        for (int k = 0; k < 4; ++k) {
            if (rect_contains(lt_.std_global_pill[k], pt)) {
                apply_global_level(static_cast<CleanLevel>(k));
                return true;
            }
        }
        return true;
    }

    if (model_.settings.expert_mode) {
        // Scrollbar drag?
        RECT scroll_zone{ lt_.tree_card.right - s(22), lt_.tree_body.top, lt_.tree_card.right, lt_.tree_body.bottom };
        if (rect_contains(scroll_zone, pt)) {
            int total_h = static_cast<int>(expert_rows_.size()) * s(30) + s(6);
            int view_h = std::max(1, static_cast<int>(lt_.tree_body.bottom - lt_.tree_body.top));
            if (total_h > view_h) {
                expert_scroll_ = scrollbar_offset_from_point(lt_.tree_scroll, pt, total_h, view_h, expert_scroll_);
                expert_scroll_ = std::max(0, std::min(expert_scroll_, total_h - view_h));
                expert_drag_scroll_ = true;
                drag_start_y_ = pt.y;
                drag_start_offset_ = expert_scroll_;
            }
            return true;
        }
        if (rect_contains(lt_.tree_card, pt)) {
            clean_focus_ = CleanFocusList;
            for (int i = 0; i < static_cast<int>(expert_rows_.size()); ++i) {
                if (rect_contains(expert_row_rect(i), pt)) {
                    clean_focus_row_ = i;
                    RECT chev = expert_chevron_rect(i);
                    if ((expert_rows_[i].kind == ExpertRow::Category && expert_rows_[i].key != L"all") ||
                        expert_rows_[i].kind == ExpertRow::Group) {
                        if (rect_contains(chev, pt)) {
                            clean_focus_ = CleanFocusChevrons;
                            clean_focus_row_ = i;
                        }
                    }
                    break;
                }
            }
            on_expert_click(pt, ctrl, shift);
            return true;
        }
        // Details pane.
        if (expert_selected_rule_ >= 0) {
            size_t idx = static_cast<size_t>(expert_selected_rule_);
            if (rect_contains(lt_.details_btn_view, pt)) {
                show_items_ = !show_items_;
                items_scroll_ = 0;
                return true;
            }
            if (rect_contains(lt_.details_btn_exclude, pt)) {
                const Rule& rule = model_.rules[idx];
                if (!rule.file_keys.empty()) {
                    std::wstring initial = expand_env_vars(rule.file_keys[0].dir);
                    std::wstring out;
                    if (dialog_prompt(hwnd_, theme_, dpi_, L"Add exclusion",
                                      L"Path, folder or wildcard pattern to skip (stored as PATH|...):", initial, out)) {
                        std::wstring line = L"PATH|" + out;
                        std::wstring err;
                        if (!exclusion_line_valid(line, err)) {
                            set_status(L"Invalid exclusion: " + err);
                        } else if (std::find(model_.settings.exclusions.begin(), model_.settings.exclusions.end(),
                                              normalize_exclusion_line(line)) == model_.settings.exclusions.end()) {
                            model_.settings.exclusions.push_back(normalize_exclusion_line(line));
                            persist_settings();
                            set_status(L"Exclusion added. Run Analyze again to refresh sizes.");
                        }
                    }
                }
                return true;
            }
            if (show_items_ && rect_contains(lt_.details_items, pt) && idx < scan_results_.size() &&
                idx < scan_result_valid_.size() && scan_result_valid_[idx] && idx < scan_requested_.size() &&
                scan_requested_[idx]) {
                RECT list = inset_rect(lt_.details_items, s(4), s(4));
                int item_h = s(24);
                int row = (pt.y - (list.top + s(2)) + items_scroll_) / item_h;
                RuleScanResult& res = scan_results_[idx];
                int ry = list.top + s(2) + row * item_h - items_scroll_;
                if (row >= 0 && row < static_cast<int>(res.items.size()) && pt.x < list.right - s(14) &&
                    ry >= list.top && ry + item_h <= list.bottom) {
                    ScanItem& it = res.items[static_cast<size_t>(row)];
                    it.selected = !it.selected;
                    unsigned long long bytes = 0;
                    for (const ScanItem& x : res.items) {
                        if (x.selected && x.kind == ScanItem::Kind::File)
                            bytes += x.size;
                    }
                    res.bytes = bytes;
                    return true;
                }
            }
        }
        return false;
    }

    // Standard mode.
    // Scrollbar drag.
    if (rect_contains(lt_.std_scroll, pt)) {
        int total_h = 0;
        for (const StdRow& row : std_flat_)
            total_h += row.header ? s(30) : s(58);
        total_h += s(12);
        int view_h = std::max(1, static_cast<int>(lt_.std_list.bottom - lt_.std_list.top));
        if (total_h > view_h) {
            std_scroll_ = scrollbar_offset_from_point(lt_.std_scroll, pt, total_h, view_h, std_scroll_);
            std_scroll_ = std::max(0, std::min(std_scroll_, total_h - view_h));
            std_drag_scroll_ = true;
            drag_start_y_ = pt.y;
            drag_start_offset_ = std_scroll_;
        }
        return true;
    }
    if (rect_contains(lt_.std_list, pt)) {
        const RECT view = inset_rect(lt_.std_list, s(2), s(2));
        for (int i = 0; i < static_cast<int>(std_flat_.size()); ++i) {
            RECT r = std_row_rect(i);
            if (!rect_contains(r, pt))
                continue;
            if (r.top < view.top || r.bottom > view.bottom)
                return true; // partially visible rows are not painted; ignore clicks
            if (std_flat_[i].header)
                return true;
            size_t gi = std_flat_[i].group_index;
            std_selected_ = static_cast<int>(gi);
            clean_focus_ = CleanFocusList;
            clean_focus_row_ = i;
            RECT opt{ r.right - s(12) - s(86), r.top + (r.bottom - r.top - s(28)) / 2, r.right - s(12),
                      r.top + (r.bottom - r.top - s(28)) / 2 + s(28) };
            if (rect_contains(opt, pt)) {
                open_app_options_dialog(gi);
                return true;
            }
            int pill_w = s(80), pill_gap = s(4);
            int pills_w = pill_w * 4 + pill_gap * 3;
            RECT pills_base{ opt.left - s(12) - pills_w, opt.top, opt.left - s(12), opt.bottom };
            for (int k = 0; k < 4; ++k) {
                RECT pr{ pills_base.left + k * (pill_w + pill_gap), pills_base.top,
                         pills_base.left + k * (pill_w + pill_gap) + pill_w, pills_base.bottom };
                if (rect_contains(pr, pt)) {
                    apply_group_level(gi, static_cast<CleanLevel>(k));
                    return true;
                }
            }
            return true;
        }
    }
    return false;
}

bool MainWindow::mouse_clean_up(POINT pt)
{
    if (std_drag_scroll_ || expert_drag_scroll_) {
        std_drag_scroll_ = false;
        expert_drag_scroll_ = false;
        return true;
    }
    (void)pt;
    return false;
}

bool MainWindow::mouse_clean_move(POINT pt)
{
    if (std_drag_scroll_) {
        int total_h = 0;
        for (const StdRow& row : std_flat_)
            total_h += row.header ? s(30) : s(58);
        total_h += s(12);
        int view_h = std::max(1, static_cast<int>(lt_.std_list.bottom - lt_.std_list.top));
        int max_off = std::max(0, total_h - view_h);
        int thumb_h = std::max(24, static_cast<int>(static_cast<long long>(view_h) * view_h / std::max(1, total_h)));
        int usable = std::max(1, view_h - thumb_h);
        int dy = pt.y - drag_start_y_;
        int delta = static_cast<int>(static_cast<long long>(dy) * max_off / usable);
        std_scroll_ = std::max(0, std::min(drag_start_offset_ + delta, max_off));
        return true;
    }
    if (expert_drag_scroll_) {
        int total_h = static_cast<int>(expert_rows_.size()) * s(30) + s(6);
        int view_h = std::max(1, static_cast<int>(lt_.tree_body.bottom - lt_.tree_body.top));
        int max_off = std::max(0, total_h - view_h);
        int thumb_h = std::max(24, static_cast<int>(static_cast<long long>(view_h) * view_h / std::max(1, total_h)));
        int usable = std::max(1, view_h - thumb_h);
        int dy = pt.y - drag_start_y_;
        int delta = static_cast<int>(static_cast<long long>(dy) * max_off / usable);
        expert_scroll_ = std::max(0, std::min(drag_start_offset_ + delta, max_off));
        return true;
    }
    return false;
}

bool MainWindow::wheel_clean(int delta, POINT pt)
{
    int lines = delta / WHEEL_DELTA;
    if (lines == 0)
        return false;
    if (model_.settings.expert_mode) {
        if (rect_contains(lt_.details_items, pt) && show_items_) {
            items_scroll_ = std::max(0, items_scroll_ - lines * s(24) * 3);
            return true;
        }
        if (rect_contains(lt_.tree_card, pt)) {
            int total_h = static_cast<int>(expert_rows_.size()) * s(30) + s(6);
            int view_h = std::max(1, static_cast<int>(lt_.tree_body.bottom - lt_.tree_body.top));
            int max_off = std::max(0, total_h - view_h);
            expert_scroll_ = std::max(0, std::min(expert_scroll_ - lines * s(30) * 3, max_off));
            return true;
        }
        return false;
    }
    if (rect_contains(lt_.std_list, pt)) {
        int total_h = 0;
        for (const StdRow& row : std_flat_)
            total_h += row.header ? s(30) : s(58);
        total_h += s(12);
        int view_h = std::max(1, static_cast<int>(lt_.std_list.bottom - lt_.std_list.top));
        int max_off = std::max(0, total_h - view_h);
        std_scroll_ = std::max(0, std::min(std_scroll_ - lines * s(58) * 3, max_off));
        return true;
    }
    return false;
}

bool MainWindow::key_clean_down(UINT vk, bool ctrl, bool shift)
{
    (void)ctrl;
    if (vk == VK_TAB) {
        const bool expert = model_.settings.expert_mode;
        std::vector<int> order = { CleanFocusSegments, CleanFocusList, CleanFocusFooter };
        if (expert)
            order = { CleanFocusSegments, CleanFocusList, CleanFocusChevrons, CleanFocusFooter };
        int pos = -1;
        for (int i = 0; i < static_cast<int>(order.size()); ++i)
            if (order[static_cast<size_t>(i)] == clean_focus_)
                pos = i;
        int next = pos < 0 ? (shift ? static_cast<int>(order.size()) - 1 : 0)
                           : (pos + (shift ? -1 : 1) + static_cast<int>(order.size())) % static_cast<int>(order.size());
        clean_focus_ = order[static_cast<size_t>(next)];
        clean_kbd_focus_ = true;
        focus_ = FocusNone;
        clean_focus_row_ = -1;
        if (clean_focus_ == CleanFocusList) {
            if (expert) {
                for (int i = 0; i < static_cast<int>(expert_rows_.size()); ++i) {
                    if (expert_rows_[i].kind == ExpertRow::RuleRow &&
                        expert_selected_rule_ == static_cast<int>(expert_rows_[i].rule_index)) {
                        clean_focus_row_ = i;
                        break;
                    }
                }
            } else {
                for (int i = 0; i < static_cast<int>(std_flat_.size()); ++i) {
                    if (!std_flat_[i].header) {
                        clean_focus_row_ = i;
                        break;
                    }
                }
            }
        } else if (clean_focus_ == CleanFocusChevrons) {
            for (int i = 0; i < static_cast<int>(expert_rows_.size()); ++i) {
                const ExpertRow& r = expert_rows_[i];
                if (r.kind == ExpertRow::Group || (r.kind == ExpertRow::Category && r.key != L"all")) {
                    clean_focus_row_ = i;
                    break;
                }
            }
        }
        return true;
    }
    if (clean_focus_ == CleanFocusSegments && (vk == VK_LEFT || vk == VK_RIGHT || vk == VK_RETURN || vk == VK_SPACE)) {
        bool want_expert = (vk == VK_LEFT) ? false : (vk == VK_RIGHT) ? true : !model_.settings.expert_mode;
        if (model_.settings.expert_mode != want_expert) {
            model_.settings.expert_mode = want_expert;
            persist_settings();
            rebuild_clean_lists();
            relayout();
        }
        return true;
    }
    if (!model_.settings.expert_mode)
        return false;
    if (model_.rules.empty())
        return false;
    if (vk == VK_SPACE && clean_focus_ == CleanFocusChevrons && clean_focus_row_ >= 0 &&
        clean_focus_row_ < static_cast<int>(expert_rows_.size())) {
        const ExpertRow& row = expert_rows_[static_cast<size_t>(clean_focus_row_)];
        if (row.kind == ExpertRow::Group || (row.kind == ExpertRow::Category && row.key != L"all")) {
            auto it = expanded_.find(row.key);
            bool exp = row.kind == ExpertRow::Category
                           ? (it == expanded_.end() ? true : it->second)
                           : (it != expanded_.end() && it->second);
            expanded_[row.key] = !exp;
            build_expert_rows();
            return true;
        }
    }
    if (vk == VK_DOWN || vk == VK_UP) {
        int cur = expert_selected_rule_;
        int dir = vk == VK_DOWN ? 1 : -1;
        // Walk rule rows in order.
        std::vector<int> rule_rows;
        for (int i = 0; i < static_cast<int>(expert_rows_.size()); ++i) {
            if (expert_rows_[i].kind == ExpertRow::RuleRow)
                rule_rows.push_back(i);
        }
        if (rule_rows.empty())
            return true;
        int cur_pos = -1;
        for (int i = 0; i < static_cast<int>(rule_rows.size()); ++i) {
            if (expert_selected_rule_ == static_cast<int>(expert_rows_[rule_rows[i]].rule_index)) {
                cur_pos = i;
                break;
            }
        }
        int next_pos = cur_pos < 0 ? 0 : std::max(0, std::min(cur_pos + dir, static_cast<int>(rule_rows.size()) - 1));
        int row = rule_rows[static_cast<size_t>(next_pos)];
        expert_selected_rule_ = static_cast<int>(expert_rows_[row].rule_index);
        clean_focus_ = CleanFocusList;
        clean_kbd_focus_ = true;
        clean_focus_row_ = row;
        show_items_ = false;
        items_scroll_ = 0;
        int row_top = row * s(30);
        int view_h = std::max(1, static_cast<int>(lt_.tree_body.bottom - lt_.tree_body.top));
        if (row_top < expert_scroll_)
            expert_scroll_ = row_top;
        else if (row_top + s(30) > expert_scroll_ + view_h)
            expert_scroll_ = row_top + s(30) - view_h;
        expert_scroll_ = std::max(0, expert_scroll_);
        (void)cur;
        return true;
    }
    if (vk == VK_SPACE && expert_selected_rule_ >= 0) {
        size_t idx = static_cast<size_t>(expert_selected_rule_);
        bool on = enabled_set_.count(model_.rules[idx].id) != 0;
        toggle_rule(idx, !on, true);
        return true;
    }
    return false;
}

bool MainWindow::on_expert_click(POINT pt, bool ctrl, bool shift)
{
    (void)ctrl;
    (void)shift;
    for (int i = 0; i < static_cast<int>(expert_rows_.size()); ++i) {
        RECT r = expert_row_rect(i);
        if (!rect_contains(r, pt))
            continue;
        if (r.top < lt_.tree_body.top || r.bottom > lt_.tree_body.bottom)
            return true;
        const ExpertRow& row = expert_rows_[static_cast<size_t>(i)];
        RECT box = expert_check_rect(i);
        bool in_check = rect_contains(box, pt);
        bool in_chevron = false;
        if (row.kind == ExpertRow::Category && row.key != L"all")
            in_chevron = rect_contains(expert_chevron_rect(i), pt);
        else if (row.kind == ExpertRow::Group)
            in_chevron = rect_contains(expert_chevron_rect(i), pt);

        if (row.kind == ExpertRow::RuleRow) {
            if (in_check || pt.x < lt_.tree_card.left + s(84)) {
                size_t idx = row.rule_index;
                bool on = enabled_set_.count(model_.rules[idx].id) != 0;
                toggle_rule(idx, !on, true);
            }
            expert_selected_rule_ = static_cast<int>(row.rule_index);
            show_items_ = false;
            items_scroll_ = 0;
            return true;
        }
        if (in_check || row.key == L"all") {
            // Collect every rule under this category/group (expanded or not).
            std::vector<size_t> idxs;
            std::vector<size_t> eligible;
            auto kit = expert_key_rules_.find(row.key);
            if (kit != expert_key_rules_.end()) {
                for (size_t idx : kit->second) {
                    if (idx >= model_.rules.size())
                        continue;
                    idxs.push_back(idx);
                    const Rule& r = model_.rules[idx];
                    // Batch selection follows Standard defaults: aggressive,
                    // Winapp3 and sign-in rules are never enabled in batches,
                    // even with Session Guard off (no prompt, no selection).
                    if (r.risk == RiskClass::Aggressive || r.source == RuleSource::Winapp3)
                        continue;
                    if (r.risk == RiskClass::Session)
                        continue;
                    eligible.push_back(idx);
                }
            }
            size_t on = 0;
            for (size_t idx : eligible)
                if (enabled_set_.count(model_.rules[idx].id))
                    ++on;
            if (on < eligible.size())
                set_rules_enabled(eligible, true, false);
            else
                set_rules_enabled(idxs, false, false);
            return true;
        }
        if (in_chevron) {
            bool exp = false;
            auto it = expanded_.find(row.key);
            if (row.kind == ExpertRow::Category)
                exp = it == expanded_.end() ? true : it->second;
            else
                exp = it != expanded_.end() && it->second;
            expanded_[row.key] = !exp;
            build_expert_rows();
            return true;
        }
        if (row.kind == ExpertRow::Category) {
            auto it = expanded_.find(row.key);
            bool exp = it == expanded_.end() ? true : it->second;
            expanded_[row.key] = !exp;
            build_expert_rows();
            return true;
        }
        // Group row body click toggles expansion.
        auto it = expanded_.find(row.key);
        bool exp = it != expanded_.end() && it->second;
        expanded_[row.key] = !exp;
        build_expert_rows();
        return true;
    }
    return false;
}
