#include "auto_clean.h"

#include <algorithm>
#include <unordered_set>
#include <vector>

#include "app_model.h"
#include "core/format.h"
#include "core/report.h"
#include "core/scan_types.h"
#include "core/session_guard.h"
#include "platform/notify.h"
#include "platform/process_state.h"
#include "platform/scan.h"
#include "platform/storage.h"
#include "platform/util.h"

namespace {

std::wstring lower_copy(const std::wstring& s)
{
    std::wstring out = s;
    for (wchar_t& ch : out) {
        if (ch >= L'A' && ch <= L'Z')
            ch = static_cast<wchar_t>(ch - L'A' + L'a');
    }
    return out;
}

std::string wide_to_utf8(const std::wstring& text)
{
    if (text.empty())
        return {};
    int need = WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0, nullptr, nullptr);
    if (need <= 0)
        return {};
    std::string out(static_cast<size_t>(need), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), out.data(), need, nullptr, nullptr);
    return out;
}

int run_profile_clean(AppModel& model, const ScheduleProfile& profile, bool quiet)
{
    std::vector<std::wstring> ids = filter_schedule_rule_ids(model.rules, profile.rule_ids);
    std::vector<size_t> indices;
    for (const std::wstring& id : ids) {
        int idx = model.rule_index(id);
        if (idx >= 0 && rule_is_available(model.rules[static_cast<size_t>(idx)]))
            indices.push_back(static_cast<size_t>(idx));
    }
    if (indices.empty())
        return 4;

    struct Job {
        Rule rule;
        RuleScanResult scan;
    };
    std::vector<Job> jobs;
    // Cross-rule dedupe: the same file/registry value matched by overlapping
    // rules is cleaned once (first owning rule) so reports are accurate.
    std::unordered_set<std::wstring> seen_items;
    for (size_t idx : indices) {
        const Rule& rule = model.rules[idx];
        if (rule.source == RuleSource::Winapp3 || rule.risk == RiskClass::Session || rule.risk == RiskClass::Aggressive)
            continue; // hard Session Guard for schedules
        RuleScanResult res = scan_rule(rule, model.settings.exclusions);
        std::vector<ScanItem> unique_items;
        unique_items.reserve(res.items.size());
        for (ScanItem& it : res.items) {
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
        res.items = std::move(unique_items);
        if (res.items.empty())
            continue;
        Job job;
        job.rule = rule;
        job.scan = std::move(res);
        jobs.push_back(std::move(job));
    }
    if (jobs.empty())
        return 0;

    std::wstring backup_dir;
    if (model.settings.keep_registry_backups)
        backup_dir = make_backup_dir(model.settings.log_keep_days);

    CleanReport rep;
    rep.timestamp = format_local_datetime(now_unix_seconds());
    rep.mode = L"schedule:" + profile.name;
    long long start_ms = now_monotonic_ms();
    for (const Job& job : jobs) {
        RuleCleanResult rr;
        try {
            rr = clean_rule(job.rule, job.scan, model.settings.recycle_user_data, backup_dir);
        } catch (...) {
            rr.failed = 1;
            rr.errors.push_back(L"Unexpected cleaning error.");
        }
        CleanReportRule crr;
        crr.rule_id = job.rule.id;
        crr.name = rule_label_text(job.rule);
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
        prune_logs(model.settings.log_keep_days);
        std::wstring log_path = logs_dir() + L"\\clean-" + timestamp_slug_now() + L".txt";
        write_text_file_atomic(log_path, report_to_text(rep));
    } catch (...) {
    }
    if (profile.notify) {
        std::wstring title = L"LightCleaner \u00B7 " + profile.name;
        std::wstring body = report_summary_line(rep);
        if (body.empty())
            body = L"Nothing needed cleaning.";
        show_tray_notification(nullptr, nullptr, title, body);
    }
    (void)quiet;
    return 0;
}

} // namespace

int run_auto_clean_cli(const std::wstring& profile_name, bool quiet)
{
    HANDLE mutex = CreateMutexW(nullptr, TRUE, lc_auto_clean_mutex(lc_dev_mode()));
    if (mutex && GetLastError() == ERROR_ALREADY_EXISTS) {
        if (mutex)
            CloseHandle(mutex);
        return 2; // another scheduled clean is still running
    }

    int exit_code = 1;
    {
        AppModel model;
        std::wstring error;
        if (!load_model_for_cli(model, error))
            exit_code = 10;
        else {
            const ScheduleProfile* profile = nullptr;
            for (const ScheduleProfile& p : model.settings.profiles) {
                if (p.name == profile_name) {
                    profile = &p;
                    break;
                }
            }
            if (!profile) {
                const std::wstring wanted = lower_copy(profile_name);
                for (const ScheduleProfile& p : model.settings.profiles) {
                    if (lower_copy(p.name) == wanted) {
                        profile = &p;
                        break;
                    }
                }
            }
            if (!profile) {
                exit_code = 3;
            } else {
                bool skip = false;
                if (profile->skip_on_battery && system_on_battery())
                    skip = true;
                if (profile->frequency == 4 && !user_is_idle_for(profile->idle_min * 60))
                    skip = true;
                if (profile->skip_fullscreen && foreground_is_fullscreen())
                    skip = true;
                exit_code = skip ? 0 : run_profile_clean(model, *profile, quiet);
            }
        }
    }
    if (mutex) {
        ReleaseMutex(mutex);
        CloseHandle(mutex);
    }
    return exit_code;
}

int run_analyze_cli(const std::wstring& profile_name, const std::wstring& json_path)
{
    AppModel model;
    std::wstring error;
    if (!load_model_for_cli(model, error))
        return 10;

    std::vector<size_t> indices;
    if (!profile_name.empty()) {
        const ScheduleProfile* profile = nullptr;
        for (const ScheduleProfile& p : model.settings.profiles) {
            if (p.name == profile_name) {
                profile = &p;
                break;
            }
        }
        if (!profile)
            return 3;
        for (const std::wstring& id : filter_schedule_rule_ids(model.rules, profile->rule_ids)) {
            int idx = model.rule_index(id);
            if (idx >= 0 && rule_is_available(model.rules[static_cast<size_t>(idx)]))
                indices.push_back(static_cast<size_t>(idx));
        }
    } else {
        for (size_t i = 0; i < model.rules.size(); ++i) {
            if (model.is_enabled(model.rules[i].id) && rule_is_available(model.rules[i]))
                indices.push_back(i);
        }
    }
    if (!write_analyze_json(model, indices, wide_to_utf8(json_path), error))
        return 11;
    return 0;
}
