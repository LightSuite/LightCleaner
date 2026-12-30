#include "main_window.h"

#include <algorithm>

#include "../core/format.h"
#include "../core/schedule.h"
#include "../core/session_guard.h"
#include "../platform/task_scheduler.h"
#include "../platform/util.h"

namespace {

std::wstring trim_text(const std::wstring& s)
{
    size_t a = 0, b = s.size();
    while (a < b && (s[a] == L' ' || s[a] == L'\t'))
        ++a;
    while (b > a && (s[b - 1] == L' ' || s[b - 1] == L'\t'))
        --b;
    return s.substr(a, b - a);
}

} // namespace

void MainWindow::schedule_select(int index)
{
    if (index < 0 || index >= static_cast<int>(model_.settings.profiles.size()))
        index = -1;
    sched_selected_ = index;
    if (index >= 0) {
        sched_name_edit_.set(model_.settings.profiles[static_cast<size_t>(index)].name);
    } else {
        sched_name_edit_.clear();
    }
    sched_editor_scroll_ = 0;
    model_.settings.last_page = PageSchedule;
    if (page_ == PageSchedule && client_w_ > 0)
        relayout();
}

void MainWindow::schedule_refresh_tasks()
{
    if (page_ != PageSchedule) {
        sched_tasks_.clear();
        return;
    }
    sched_tasks_.assign(model_.settings.profiles.size(), TaskInfo{});
    for (size_t i = 0; i < model_.settings.profiles.size(); ++i) {
        TaskInfo info;
        task_query(model_.settings.profiles[i].name, info);
        sched_tasks_[i] = info;
    }
}

void MainWindow::schedule_sync_tasks(bool only_current)
{
    std::wstring error;
    std::wstring exe = exe_path();
    for (size_t i = 0; i < model_.settings.profiles.size(); ++i) {
        if (only_current && static_cast<int>(i) != sched_selected_)
            continue;
        ScheduleProfile& p = model_.settings.profiles[i];
        std::wstring err;
        bool ok = true;
        if (p.enabled)
            ok = task_upsert(p, exe, err);
        else
            ok = task_delete(p.name, err);
        if (!ok && error.empty())
            error = err;
    }
    schedule_refresh_tasks();
    if (!error.empty())
        sched_status_ = L"Task Scheduler error: " + error;
}

void MainWindow::schedule_commit(bool resync_task)
{
    if (sched_selected_ < 0 || sched_selected_ >= static_cast<int>(model_.settings.profiles.size()))
        return;
    ScheduleProfile& p = model_.settings.profiles[static_cast<size_t>(sched_selected_)];
    const std::wstring new_name = trim_text(sched_name_edit_.text);
    if (!new_name.empty() && new_name != p.name) {
        // Renaming must replace the old scheduled task.
        std::wstring err;
        task_delete(p.name, err);
        const std::wstring old_name = p.name;
        p.name = new_name.substr(0, 64);
        (void)old_name;
        sched_name_edit_.set(p.name);
    }
    schedule_profile_clamp(p);
    persist_settings();
    if (resync_task) {
        std::wstring err;
        if (p.enabled) {
            if (task_upsert(p, exe_path(), err))
                sched_status_ = L"Schedule saved.";
            else
                sched_status_ = L"Task Scheduler error: " + err;
        } else {
            if (task_delete(p.name, err))
                sched_status_ = L"Schedule saved (disabled).";
            else
                sched_status_ = L"Task Scheduler error: " + err;
        }
        schedule_refresh_tasks();
    }
}

void MainWindow::schedule_new_profile()
{
    ScheduleProfile p = make_default_profile();
    int n = 2;
    std::wstring name = L"Daily clean";
    auto name_taken = [&](const std::wstring& cand) {
        for (const ScheduleProfile& x : model_.settings.profiles)
            if (x.name == cand)
                return true;
        return false;
    };
    while (name_taken(name))
        name = L"Daily clean " + std::to_wstring(n++);
    p.name = name;
    p.id = make_profile_id(name, model_.settings.profiles);
    model_.settings.profiles.push_back(p);
    persist_settings();
    schedule_refresh_tasks();
    schedule_select(static_cast<int>(model_.settings.profiles.size()) - 1);
    sched_status_ = L"New profile created. Pick its rules and enable it to schedule it.";
    relayout();
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void MainWindow::schedule_delete_profile()
{
    if (sched_selected_ < 0 || sched_selected_ >= static_cast<int>(model_.settings.profiles.size()))
        return;
    const ScheduleProfile& p = model_.settings.profiles[static_cast<size_t>(sched_selected_)];
    int r = dialog_message(hwnd_, theme_, dpi_, L"Delete schedule",
                           L"Delete the schedule profile \"" + p.name +
                               L"\" and its Windows scheduled task?",
                           { L"Delete", L"Cancel" }, 0);
    if (r != 0)
        return;
    std::wstring err;
    task_delete(p.name, err);
    model_.settings.profiles.erase(model_.settings.profiles.begin() + sched_selected_);
    persist_settings();
    schedule_refresh_tasks();
    schedule_select(std::min(sched_selected_, static_cast<int>(model_.settings.profiles.size()) - 1));
    sched_status_ = L"Profile deleted.";
    relayout();
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void MainWindow::schedule_run_now()
{
    if (sched_selected_ < 0 || sched_selected_ >= static_cast<int>(model_.settings.profiles.size()))
        return;
    if (scanning_ || cleaning_) {
        sched_status_ = L"A clean is already running. Wait for it to finish.";
        InvalidateRect(hwnd_, nullptr, FALSE);
        return;
    }
    const ScheduleProfile& p = model_.settings.profiles[static_cast<size_t>(sched_selected_)];
    std::vector<std::wstring> ids = filter_schedule_rule_ids(model_.rules, p.rule_ids);
    std::vector<size_t> indices;
    for (const std::wstring& id : ids) {
        int idx = model_.rule_index(id);
        if (idx >= 0 && rule_is_available(model_.rules[static_cast<size_t>(idx)]))
            indices.push_back(static_cast<size_t>(idx));
    }
    if (indices.empty()) {
        sched_status_ = L"This profile has no cleanable rules yet. Use 'Use Clean selection' first.";
        InvalidateRect(hwnd_, nullptr, FALSE);
        return;
    }
    switch_page(PageClean);
    start_analyze(indices, L"schedule:" + p.name, true);
}

void MainWindow::paint_schedule(Canvas& c)
{
    // Left: profile list card.
    const RECT lc = lt_.sched_list_card;
    c.boxed(lc.left, lc.top, lc.right, lc.bottom, s(8), theme_.card, theme_.border);
    RECT list = inset_rect(lt_.sched_list, s(2), s(2));
    const int row_h = s(58);
    const int n = static_cast<int>(model_.settings.profiles.size());
    const int total_h = n * row_h + s(8);
    const int view_h = std::max(1, static_cast<int>(list.bottom - list.top));
    const int max_scroll = std::max(0, total_h - view_h);
    if (sched_list_scroll_ > max_scroll)
        sched_list_scroll_ = max_scroll;

    if (n == 0) {
        paint_empty(c, list, L"No schedule profiles", L"Create one to clean automatically.");
    }
    for (int i = 0; i < n; ++i) {
        RECT r{ list.left + s(6), list.top + s(4) + i * row_h - sched_list_scroll_, list.right - s(kScrollContentInset),
                list.top + s(4) + (i + 1) * row_h - sched_list_scroll_ - s(4) };
        if (r.bottom <= list.top || r.top >= list.bottom)
            continue;
        if (r.top < list.top || r.bottom > list.bottom)
            continue;
        const ScheduleProfile& p = model_.settings.profiles[static_cast<size_t>(i)];
        bool hover = rect_contains(r, mouse_);
        if (i == sched_selected_)
            c.round_fill(r.left, r.top, r.right, r.bottom, s(6), style_selected_card(theme_));
        else if (hover)
            c.round_fill(r.left, r.top, r.right, r.bottom, s(6), style_hover_fill(theme_));
        c.text(fonts_.body_strong, p.name, RECT{ r.left + s(12), r.top + s(8), r.right - s(56), r.top + s(28) },
               DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, theme_.text);
        c.text(fonts_.small, schedule_summary_text(p), RECT{ r.left + s(12), r.top + s(28), r.right - s(12), r.top + s(46) },
               DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, theme_.text2);
        if (p.enabled)
            paint_badge(c, r.right - s(10), r.top + s(19), L"On", theme_.good,
                        blend_color(theme_.card, theme_.good, theme_.dark ? 0.2 : 0.13));
        else
            paint_badge(c, r.right - s(10), r.top + s(19), L"Off", theme_.text2, style_hover_fill(theme_));
    }
    if (total_h > view_h) {
        bool hover = rect_contains(lt_.sched_list, mouse_);
        draw_scrollbar(c, lt_.sched_scroll, total_h, view_h, sched_list_scroll_, hover, sched_drag_scroll_, theme_);
    }
    bool hover_new = rect_contains(lt_.sched_new, mouse_);
    paint_btn(c, lt_.sched_new, L"New profile", ButtonKind::Accent, hover_new);

    // Right: editor card.
    const RECT ec = lt_.sched_editor_card;
    c.boxed(ec.left, ec.top, ec.right, ec.bottom, s(8), theme_.card, theme_.border);
    if (sched_selected_ < 0 || sched_selected_ >= n) {
        paint_empty(c, ec, L"No profile selected", L"Select a profile or create a new one.");
        return;
    }
    ScheduleProfile& p = model_.settings.profiles[static_cast<size_t>(sched_selected_)];

    c.text(fonts_.section, L"PROFILE", RECT{ lt_.sched_name.left, ec.top + s(4), ec.right - s(20), ec.top + s(16) },
           DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, theme_.text2);
    draw_text_edit(c, fonts_.body, sched_name_edit_, lt_.sched_name, theme_.text, theme_.text2, L"Profile name",
                   focus_ == FocusScheduleName, theme_.control, theme_.border, theme_.accent, caret_on_);
    {
        bool hover = rect_contains(lt_.sched_enabled, mouse_);
        paint_check(c, lt_.sched_enabled, p.enabled, false, false, hover);
        c.text(fonts_.body, L"Enabled", RECT{ lt_.sched_enabled.right + s(10), lt_.sched_enabled.top - s(3), ec.right - s(20), lt_.sched_enabled.bottom + s(3) },
               DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, theme_.text);
    }

    // Frequency pills.
    {
        std::vector<RECT> pills;
        std::vector<std::wstring> labels;
        for (int i = 0; i < 5; ++i) {
            pills.push_back(lt_.sched_freq[i]);
            labels.push_back(schedule_frequency_name(i));
        }
        paint_segmented(c, pills, labels, p.frequency, mouse_);
    }

    auto label_above = [&](RECT anchor, const wchar_t* text) {
        c.text(fonts_.small, text,
               RECT{ anchor.left, anchor.top - s(15), anchor.right + s(80), anchor.top - s(1) },
               DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, theme_.text2);
    };
    if (p.frequency <= 2) {
        label_above(lt_.sched_hour_minus, L"Time (24h)");
        paint_stepper(c, lt_.sched_hour_minus, lt_.sched_hour_val, lt_.sched_hour_plus,
                      (p.hour < 10 ? L"0" : L"") + std::to_wstring(p.hour), mouse_);
        paint_stepper(c, lt_.sched_min_minus, lt_.sched_min_val, lt_.sched_min_plus,
                      (p.minute < 10 ? L"0" : L"") + std::to_wstring(p.minute), mouse_);
    }
    if (p.frequency == 1) {
        label_above(lt_.sched_days_minus, L"Every N days");
        paint_stepper(c, lt_.sched_days_minus, lt_.sched_days_val, lt_.sched_days_plus, std::to_wstring(p.every_days), mouse_);
    }
    if (p.frequency == 3) {
        label_above(lt_.sched_delay_minus, L"Delay after logon (min)");
        paint_stepper(c, lt_.sched_delay_minus, lt_.sched_delay_val, lt_.sched_delay_plus, std::to_wstring(p.logon_delay_min), mouse_);
    }
    if (p.frequency == 4) {
        label_above(lt_.sched_idle_minus, L"Idle time (min)");
        paint_stepper(c, lt_.sched_idle_minus, lt_.sched_idle_val, lt_.sched_idle_plus, std::to_wstring(p.idle_min), mouse_);
    }
    if (p.frequency == 2) {
        static const wchar_t* kDays[] = { L"S", L"M", L"T", L"W", L"T", L"F", L"S" };
        for (int i = 0; i < 7; ++i) {
            RECT r = lt_.sched_wd[i];
            bool active = (p.weekday_mask & (1 << i)) != 0;
            bool hover = rect_contains(r, mouse_);
            COLORREF fill = active ? theme_.accent : (hover ? theme_.hover : theme_.control);
            COLORREF edge = active ? theme_.accent : style_button_border(theme_);
            COLORREF fg = active ? theme_.on_accent : theme_.text;
            c.boxed(r.left, r.top, r.right, r.bottom, s(6), fill, edge);
            c.text(active ? fonts_.small_strong : fonts_.small, kDays[i], r,
                   DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, fg);
        }
    }

    // Conditions row.
    paint_check_row(c, RECT{ lt_.sched_skip_battery.left, lt_.sched_skip_battery.top - s(2), ec.right - s(20), lt_.sched_skip_battery.bottom + s(2) },
                    lt_.sched_skip_battery, L"Skip on battery", p.skip_on_battery);
    paint_check_row(c, RECT{ lt_.sched_skip_fullscreen.left, lt_.sched_skip_fullscreen.top - s(2), ec.right - s(20), lt_.sched_skip_fullscreen.bottom + s(2) },
                    lt_.sched_skip_fullscreen, L"Skip in fullscreen apps", p.skip_fullscreen);
    paint_check_row(c, RECT{ lt_.sched_notify.left, lt_.sched_notify.top - s(2), ec.right - s(20), lt_.sched_notify.bottom + s(2) },
                    lt_.sched_notify, L"Notify", p.notify);

    bool hover_use = rect_contains(lt_.sched_use_selection, mouse_);
    paint_btn(c, lt_.sched_use_selection, L"Use Clean selection", ButtonKind::Neutral, hover_use);
    {
        std::vector<std::wstring> allowed = filter_schedule_rule_ids(model_.rules, p.rule_ids);
        std::wstring rules_text = L"Profile rules: " + std::to_wstring(p.rule_ids.size());
        if (allowed.size() != p.rule_ids.size())
            rules_text += L" (" + std::to_wstring(allowed.size()) + L" schedulable; sign-in rules are never scheduled)";
        c.text(fonts_.small, rules_text,
               RECT{ lt_.sched_use_selection.right + s(12), lt_.sched_use_selection.top,
                     ec.right - s(20), lt_.sched_use_selection.bottom },
               DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, theme_.text2);
    }

    // Status / next run line above the buttons.
    std::wstring status_line = sched_status_;
    const TaskInfo* ti = sched_selected_ < static_cast<int>(sched_tasks_.size())
                             ? &sched_tasks_[static_cast<size_t>(sched_selected_)]
                             : nullptr;
    if (p.enabled && ti) {
        std::wstring next;
        if (!ti->error.empty())
            next = L"Task Scheduler error: " + ti->error;
        else if (ti->exists && ti->next_run_unix > 0)
            next = L"Next run: " + format_local_datetime(ti->next_run_unix) + L"  \u00B7  " +
                   (ti->enabled ? L"task enabled" : L"task disabled");
        else if (ti->exists)
            next = L"Task registered (no fixed next run time).";
        if (!next.empty()) {
            if (!status_line.empty())
                status_line += L"  \u00B7  ";
            status_line += next;
        }
    }
    if (!status_line.empty()) {
        c.text(fonts_.small_strong, status_line,
               RECT{ lt_.sched_run_now.left, lt_.sched_run_now.top - s(26), ec.right - s(20), lt_.sched_run_now.top - s(4) },
               DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX,
               status_line.find(L"error") != std::wstring::npos ? theme_.bad : theme_.accent);
    }

    bool hover_run = rect_contains(lt_.sched_run_now, mouse_);
    paint_btn(c, lt_.sched_run_now, L"Run now", ButtonKind::Accent, hover_run);
    bool hover_open = rect_contains(lt_.sched_open_task, mouse_);
    paint_btn(c, lt_.sched_open_task, L"Open Task Scheduler", ButtonKind::Neutral, hover_open);
    bool hover_del = rect_contains(lt_.sched_delete, mouse_);
    paint_btn(c, lt_.sched_delete, L"Delete", ButtonKind::Neutral, hover_del);
}

bool MainWindow::mouse_schedule_down(POINT pt)
{
    focus_ = FocusNone;
    if (rect_contains(lt_.sched_new, pt)) {
        schedule_new_profile();
        return true;
    }
    // List scrollbar.
    if (rect_contains(RECT{ lt_.sched_list_card.right - s(20), lt_.sched_list.top, lt_.sched_list_card.right,
                            lt_.sched_list.bottom },
                      pt)) {
        int n = static_cast<int>(model_.settings.profiles.size());
        int total_h = n * s(58) + s(8);
        int view_h = std::max(1, static_cast<int>(lt_.sched_list.bottom - lt_.sched_list.top));
        if (total_h > view_h) {
            sched_list_scroll_ = scrollbar_offset_from_point(lt_.sched_scroll, pt, total_h, view_h, sched_list_scroll_);
            sched_list_scroll_ = std::max(0, std::min(sched_list_scroll_, total_h - view_h));
        }
        return true;
    }
    if (rect_contains(lt_.sched_list, pt)) {
        int n = static_cast<int>(model_.settings.profiles.size());
        for (int i = 0; i < n; ++i) {
            RECT r{ lt_.sched_list.left + s(8), lt_.sched_list.top + s(4) + i * s(58) - sched_list_scroll_,
                    lt_.sched_list.right - s(8), lt_.sched_list.top + s(4) + (i + 1) * s(58) - sched_list_scroll_ - s(4) };
            if (rect_contains(r, pt)) {
                schedule_select(i);
                sched_status_.clear();
                return true;
            }
        }
        return true;
    }
    if (sched_selected_ < 0 || sched_selected_ >= static_cast<int>(model_.settings.profiles.size()))
        return false;
    ScheduleProfile& p = model_.settings.profiles[static_cast<size_t>(sched_selected_)];

    if (rect_contains(lt_.sched_name, pt)) {
        focus_ = FocusScheduleName;
        sched_name_edit_.active = true;
        sched_name_edit_.caret = sched_name_edit_.anchor = sched_name_edit_.text.size();
        return true;
    }
    if (rect_contains(lt_.sched_enabled, pt)) {
        p.enabled = !p.enabled;
        sched_status_.clear();
        schedule_commit(true);
        return true;
    }
    for (int i = 0; i < 5; ++i) {
        if (rect_contains(lt_.sched_freq[i], pt)) {
            p.frequency = i;
            sched_status_.clear();
            schedule_commit(true);
            relayout();
            return true;
        }
    }
    auto stepper_hit = [&](RECT minus_r, RECT plus_r, int& value, int lo, int hi, int step) {
        if (rect_contains(minus_r, pt)) {
            value = std::max(lo, value - step);
            sched_status_.clear();
            schedule_commit(p.frequency == 0 || p.frequency == 1 || p.frequency == 2);
            return true;
        }
        if (rect_contains(plus_r, pt)) {
            value = std::min(hi, value + step);
            sched_status_.clear();
            schedule_commit(p.frequency == 0 || p.frequency == 1 || p.frequency == 2);
            return true;
        }
        return false;
    };
    if (stepper_hit(lt_.sched_hour_minus, lt_.sched_hour_plus, p.hour, 0, 23, 1))
        return true;
    if (stepper_hit(lt_.sched_min_minus, lt_.sched_min_plus, p.minute, 0, 59, 1))
        return true;
    if (p.frequency == 1 && stepper_hit(lt_.sched_days_minus, lt_.sched_days_plus, p.every_days, 1, 365, 1))
        return true;
    if (p.frequency == 3 && stepper_hit(lt_.sched_delay_minus, lt_.sched_delay_plus, p.logon_delay_min, 0, 240, 1))
        return true;
    if (p.frequency == 4 && stepper_hit(lt_.sched_idle_minus, lt_.sched_idle_plus, p.idle_min, 1, 240, 1))
        return true;
    if (p.frequency == 2) {
        for (int i = 0; i < 7; ++i) {
            if (rect_contains(lt_.sched_wd[i], pt)) {
                int next = p.weekday_mask ^ (1 << i);
                if (next != 0)
                    p.weekday_mask = next;
                sched_status_.clear();
                schedule_commit(true);
                return true;
            }
        }
    }
    if (rect_contains(lt_.sched_skip_battery, pt)) {
        p.skip_on_battery = !p.skip_on_battery;
        schedule_commit(true);
        return true;
    }
    if (rect_contains(lt_.sched_skip_fullscreen, pt)) {
        p.skip_fullscreen = !p.skip_fullscreen;
        schedule_commit(true);
        return true;
    }
    if (rect_contains(lt_.sched_notify, pt)) {
        p.notify = !p.notify;
        schedule_commit(true);
        return true;
    }
    if (rect_contains(lt_.sched_use_selection, pt)) {
        std::vector<std::wstring> available_ids;
        for (const std::wstring& id : model_.settings.enabled_rule_ids) {
            const Rule* r = model_.find_rule(id);
            if (r && rule_is_available(*r))
                available_ids.push_back(id);
        }
        std::vector<std::wstring> ids = filter_schedule_rule_ids(model_.rules, available_ids);
        p.rule_ids = ids;
        sched_status_ = L"Profile now uses " + std::to_wstring(ids.size()) +
                        L" rules from the current Clean selection (sign-in rules excluded).";
        schedule_commit(false);
        return true;
    }
    if (rect_contains(lt_.sched_run_now, pt)) {
        schedule_run_now();
        return true;
    }
    if (rect_contains(lt_.sched_open_task, pt)) {
        task_open_in_windows(p.name);
        return true;
    }
    if (rect_contains(lt_.sched_delete, pt)) {
        schedule_delete_profile();
        return true;
    }
    return false;
}

bool MainWindow::mouse_schedule_move(POINT pt)
{
    (void)pt;
    return false;
}

bool MainWindow::wheel_schedule(int delta, POINT pt)
{
    int lines = delta / WHEEL_DELTA;
    if (lines == 0)
        return false;
    if (rect_contains(lt_.sched_list_card, pt)) {
        int n = static_cast<int>(model_.settings.profiles.size());
        int total_h = n * s(58) + s(8);
        int view_h = std::max(1, static_cast<int>(lt_.sched_list.bottom - lt_.sched_list.top));
        int max_off = std::max(0, total_h - view_h);
        sched_list_scroll_ = std::max(0, std::min(sched_list_scroll_ - lines * s(58) * 2, max_off));
        return true;
    }
    return false;
}

bool MainWindow::key_schedule_down(UINT vk, bool ctrl, bool shift)
{
    (void)vk;
    (void)ctrl;
    (void)shift;
    return false;
}
