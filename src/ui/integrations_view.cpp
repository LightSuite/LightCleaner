#include "main_window.h"

#include <algorithm>
#include <thread>

#include "../platform/default_apps.h"
#include "../platform/shell_entries.h"
#include "../platform/util.h"
#include "themed_menu.h"

namespace {

bool category_state_for(const std::vector<CategoryState>& categories, AppCategory cat,
                        const CategoryState** out)
{
    for (const CategoryState& st : categories) {
        if (st.category == cat) {
            *out = &st;
            return true;
        }
    }
    return false;
}

bool candidate_is_current(const DefaultAppCandidate& c, const std::wstring& current_progid)
{
    if (current_progid.empty())
        return false;
    if (_wcsicmp(c.progid.c_str(), current_progid.c_str()) == 0)
        return true;
    for (const auto& kv : c.assoc_progids) {
        if (_wcsicmp(kv.second.c_str(), current_progid.c_str()) == 0)
            return true;
    }
    return false;
}

} // namespace

void MainWindow::integrations_start_shell_load()
{
    auto shared = std::make_shared<IntegrationsShellShared>();
    int_shell_shared_ = shared;
    int_shell_loading_ = true;
    int_shell_loaded_ = false;
    ++int_shell_seq_;
    if (hwnd_)
        SetTimer(hwnd_, 8, 120, nullptr);
    HWND hwnd = hwnd_;
    std::thread([shared, hwnd]() {
        std::vector<ShellEntry> entries = enumerate_shell_entries();
        const bool has_backup = shell_backup_exists();
        {
            std::lock_guard<std::mutex> lk(shared->m);
            shared->entries = std::move(entries);
            shared->has_backup = has_backup;
            shared->done = true;
        }
        if (hwnd)
            PostMessageW(hwnd, MainWindow::WM_APP_INT_SHELL, 0, 0);
    }).detach();
}

void MainWindow::integrations_start_defaults_load()
{
    auto shared = std::make_shared<IntegrationsDefaultsShared>();
    int_defaults_shared_ = shared;
    int_defaults_loading_ = true;
    int_defaults_loaded_ = false;
    ++int_defaults_seq_;
    if (hwnd_)
        SetTimer(hwnd_, 8, 120, nullptr);
    HWND hwnd = hwnd_;
    std::thread([shared, hwnd]() {
        DefaultAppsSnapshot snap = enumerate_default_apps();
        {
            std::lock_guard<std::mutex> lk(shared->m);
            shared->snapshot = std::move(snap);
            shared->done = true;
        }
        if (hwnd)
            PostMessageW(hwnd, MainWindow::WM_APP_INT_DEFAULTS, 0, 0);
    }).detach();
}

void MainWindow::integrations_ensure_loaded(bool force_shell, bool force_defaults)
{
    if (force_shell || (!int_shell_loaded_ && !int_shell_loading_))
        integrations_start_shell_load();
    if (force_defaults || (!int_defaults_loaded_ && !int_defaults_loading_))
        integrations_start_defaults_load();
}

void MainWindow::integrations_apply_snapshot(DefaultAppsSnapshot snap)
{
    int_categories_ = std::move(snap.categories);
    int_has_prev_defaults_ = snap.has_backup;
}

void MainWindow::integrations_poll()
{
    bool changed = false;
    bool live_changed = false;
    if (int_shell_shared_) {
        bool done = false;
        bool has_backup = false;
        std::vector<ShellEntry> entries;
        {
            std::lock_guard<std::mutex> lk(int_shell_shared_->m);
            done = int_shell_shared_->done;
            if (done) {
                entries = std::move(int_shell_shared_->entries);
                has_backup = int_shell_shared_->has_backup;
            }
        }
        if (done && int_shell_loading_) {
            int_shell_entries_ = std::move(entries);
            int_shell_has_backup_ = has_backup;
            int_shell_loading_ = false;
            int_shell_loaded_ = true;
            int_shell_shared_.reset();
            integrations_rebuild_view();
            changed = true;
        }
    }
    if (int_shell_job_) {
        bool done = false;
        bool ok = false;
        bool has_backup = false;
        std::wstring status;
        std::wstring live;
        std::vector<ShellEntry> entries;
        {
            std::lock_guard<std::mutex> lk(int_shell_job_->m);
            done = int_shell_job_->done;
            live = int_shell_job_->live;
            if (done) {
                ok = int_shell_job_->ok;
                status = std::move(int_shell_job_->status);
                entries = std::move(int_shell_job_->entries);
                has_backup = int_shell_job_->has_backup;
            }
        }
        if (!done) {
            if (!live.empty() && live != int_shell_live_) {
                int_shell_live_ = std::move(live);
                live_changed = true;
            }
        } else {
            int_shell_busy_ = false;
            int_shell_live_.clear();
            int_shell_entries_ = std::move(entries);
            int_shell_has_backup_ = has_backup;
            int_shell_status_ = status;
            (void)ok;
            set_status(int_shell_status_, false);
            int_shell_job_.reset();
            integrations_rebuild_view();
            changed = true;
        }
    }
    if (int_defaults_shared_) {
        bool done = false;
        DefaultAppsSnapshot snap;
        {
            std::lock_guard<std::mutex> lk(int_defaults_shared_->m);
            done = int_defaults_shared_->done;
            if (done)
                snap = std::move(int_defaults_shared_->snapshot);
        }
        if (done && int_defaults_loading_) {
            integrations_apply_snapshot(std::move(snap));
            int_defaults_loading_ = false;
            int_defaults_loaded_ = true;
            int_defaults_shared_.reset();
            changed = true;
        }
    }
    if (int_apply_shared_) {
        bool done = false;
        IntegrationsApplyShared result;
        std::wstring live;
        {
            std::lock_guard<std::mutex> lk(int_apply_shared_->m);
            done = int_apply_shared_->done;
            if (done) {
                result.result = int_apply_shared_->result;
                result.snapshot = std::move(int_apply_shared_->snapshot);
                result.summary = std::move(int_apply_shared_->summary);
                result.restored = int_apply_shared_->restored;
                result.failed = int_apply_shared_->failed;
                result.restore = int_apply_shared_->restore;
                result.restore_ok = int_apply_shared_->restore_ok;
            } else {
                live = int_apply_shared_->live;
            }
        }
        if (!done) {
            if (!live.empty() && live != int_live_shown_) {
                int_live_shown_ = live;
                const int busy_ci = int_busy_category_;
                if (busy_ci >= 0 && busy_ci < kAppCategoryCount) {
                    int_cat_note_[busy_ci] = live;
                    int_cat_note_kind_[busy_ci] = 0;
                }
                int_defaults_status_ = live;
                int_defaults_status_kind_ = 0;
                live_changed = true;
            }
        } else {
            const int busy_ci = int_busy_category_;
            int_live_shown_.clear();
            int_restoring_ = false;
            int_defaults_busy_ = false;
            int_busy_category_ = -1;
            if (result.restore) {
                int_defaults_status_ = result.summary;
                int_defaults_status_kind_ = result.restore_ok ? 1 : 2;
            } else if (busy_ci >= 0 && busy_ci < kAppCategoryCount) {
                const CategoryApplyResult& res = result.result;
                std::wstring note;
                int kind = 2;
                if (res.ok && res.applied > 0) {
                    note = L"Applied " + std::to_wstring(res.applied) + L" of " +
                           std::to_wstring(res.requested) + L".";
                    kind = 1;
                } else if (res.applied > 0) {
                    note = res.error.empty()
                               ? (L"Applied " + std::to_wstring(res.applied) + L" of " +
                                  std::to_wstring(res.requested) + L".")
                               : res.error;
                    kind = 2;
                } else {
                    note = res.error.empty() ? L"Could not change the default app." : res.error;
                    kind = 2;
                }
                int_cat_note_[busy_ci] = note;
                int_cat_note_kind_[busy_ci] = kind;
                int_defaults_status_ = note;
                int_defaults_status_kind_ = kind;
            }
            int_apply_shared_.reset();
            integrations_apply_snapshot(std::move(result.snapshot));
            int_defaults_loaded_ = true;
            changed = true;
        }
    }
    if (hwnd_ && !int_shell_shared_ && !int_defaults_shared_ && !int_shell_job_ &&
        !int_apply_shared_ && !int_shell_loading_ && !int_defaults_loading_ &&
        !int_shell_busy_ && !int_defaults_busy_ && !int_restoring_)
        KillTimer(hwnd_, 8);
    if (changed || live_changed) {
        if (changed)
            relayout();
        if (hwnd_)
            InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::integrations_rebuild_view()
{
    int_filtered_ = shell_filter_entries(int_shell_entries_, int_search_edit_.text, int_filter_);
    relayout();
}

void MainWindow::integrations_set_filter(int filter)
{
    int_filter_ = std::max(0, std::min(2, filter));
    integrations_rebuild_view();
    if (hwnd_)
        InvalidateRect(hwnd_, nullptr, FALSE);
}

void MainWindow::integrations_show_section(int section)
{
    int_section_ = section == 1 ? 1 : 0;
    focus_ = FocusNone;
    int_search_edit_.active = false;
    relayout();
    if (hwnd_)
        InvalidateRect(hwnd_, nullptr, FALSE);
}

void MainWindow::integrations_refresh_snapshot()
{
    integrations_start_defaults_load();
}

void MainWindow::integrations_start_shell_set(std::vector<ShellEntry> batch, bool enable,
                                              std::wstring done_status, std::wstring fail_status)
{
    if (int_shell_busy_ || batch.empty())
        return;
    auto shared = std::make_shared<IntegrationsShellJobShared>();
    int_shell_job_ = shared;
    int_shell_busy_ = true;
    int_shell_live_.clear();
    int_shell_status_.clear();
    std::vector<ShellEntry> snapshot = int_shell_entries_;
    if (hwnd_)
        SetTimer(hwnd_, 8, 120, nullptr);
    HWND hwnd = hwnd_;
    std::thread([shared, hwnd, batch = std::move(batch), snapshot = std::move(snapshot), enable,
                 done_status = std::move(done_status),
                 fail_status = std::move(fail_status)]() mutable {
        auto report = [&](const std::wstring& s) {
            std::lock_guard<std::mutex> lk(shared->m);
            shared->live = s;
        };
        report(L"Saving shell menu snapshot...");
        shell_backup_save_if_missing(snapshot);
        std::wstring err;
        const bool ok = shell_entries_set_enabled(
            batch, enable, err, [&](int done, int total, const std::wstring& label) {
                report(L"Applying " + std::to_wstring(done) + L" of " +
                       std::to_wstring(total) + L" \u00B7 " + label);
            });
        report(L"Refreshing shell menu...");
        std::vector<ShellEntry> updated = enumerate_shell_entries();
        const bool has_backup = shell_backup_exists();
        {
            std::lock_guard<std::mutex> lk(shared->m);
            shared->ok = ok;
            shared->status = ok ? done_status : (err.empty() ? fail_status : err);
            shared->entries = std::move(updated);
            shared->has_backup = has_backup;
            shared->done = true;
        }
        if (hwnd)
            PostMessageW(hwnd, MainWindow::WM_APP_INT_SHELL, 0, 0);
    }).detach();
    relayout();
    if (hwnd_)
        InvalidateRect(hwnd_, nullptr, FALSE);
}

void MainWindow::integrations_toggle_entry(const std::wstring& id)
{
    if (int_shell_busy_)
        return;
    if (lc_dev_mode()) {
        int_shell_status_ = L"Disabled in DEV mode.";
        set_status(int_shell_status_, false);
        return;
    }
    const ShellEntry* entry = shell_find_entry(int_shell_entries_, id);
    if (!entry)
        return;
    if (!entry->can_toggle) {
        int_shell_status_ = L"\"" + entry->entry_name + L"\" is disabled system-wide.";
        set_status(int_shell_status_, false);
        return;
    }
    const bool target = !entry->enabled;
    const std::wstring name = entry->entry_name;
    integrations_start_shell_set({ *entry }, target,
                                 (target ? L"Enabled \"" : L"Disabled \"") + name + L"\".",
                                 L"Could not change the shell menu entry.");
}

void MainWindow::integrations_toggle_program(size_t group_index)
{
    if (int_shell_busy_)
        return;
    if (lc_dev_mode()) {
        int_shell_status_ = L"Disabled in DEV mode.";
        set_status(int_shell_status_, false);
        return;
    }
    if (group_index >= int_filtered_.groups.size())
        return;
    const ShellProgramGroup group = int_filtered_.groups[group_index];
    bool enable = false;
    const std::vector<std::wstring> ids = shell_program_toggle_ids(group, enable);
    if (ids.empty()) {
        int_shell_status_ = L"No changeable entries for " + group.program_name + L".";
        set_status(int_shell_status_, false);
        return;
    }
    std::vector<ShellEntry> batch;
    for (const ShellEntry& e : group.all_entries) {
        if (std::find(ids.begin(), ids.end(), e.id) != ids.end())
            batch.push_back(e);
    }
    integrations_start_shell_set(
        std::move(batch), enable,
        (enable ? L"Enabled " : L"Disabled ") + std::to_wstring(ids.size()) +
            L" entries for " + group.program_name + L".",
        L"Could not change the program entries.");
}

void MainWindow::integrations_reset_shell_defaults()
{
    if (int_shell_busy_)
        return;
    if (lc_dev_mode()) {
        int_shell_status_ = L"Disabled in DEV mode.";
        set_status(int_shell_status_, false);
        return;
    }
    const std::vector<std::wstring> ids = shell_restore_all_ids(int_shell_entries_);
    if (ids.empty()) {
        int_shell_status_ = L"All shell menu entries are already enabled.";
        set_status(int_shell_status_, false);
        return;
    }
    const std::wstring msg =
        L"Set " + std::to_wstring(ids.size()) +
        L" disabled shell menu entries to the Windows default (enabled)?\n\nOnly per-user "
        L"entries changed by LightCleaner are affected; system-blocked entries stay untouched.";
    const int r = dialog_message(hwnd_, theme_, dpi_, L"Default Windows shell menu", msg,
                                 { L"Default Windows", L"Cancel" }, -1, 0);
    if (r != 0)
        return;
    std::vector<ShellEntry> batch;
    for (const ShellEntry& e : int_shell_entries_) {
        if (std::find(ids.begin(), ids.end(), e.id) != ids.end())
            batch.push_back(e);
    }
    const size_t count = batch.size();
    integrations_start_shell_set(
        std::move(batch), true,
        L"Set " + std::to_wstring(count) + L" shell menu entries to the Windows default.",
        L"Could not set the Windows default shell menu.");
}

void MainWindow::integrations_restore_shell_backup()
{
    if (int_shell_busy_)
        return;
    if (lc_dev_mode()) {
        int_shell_status_ = L"Disabled in DEV mode.";
        set_status(int_shell_status_, false);
        return;
    }
    if (!int_shell_has_backup_) {
        int_shell_status_ = L"No previous shell menu state saved.";
        set_status(int_shell_status_, false);
        return;
    }
    const int r = dialog_message(
        hwnd_, theme_, dpi_, L"Restore shell menu",
        L"Restore your previous shell menu entries saved by LightCleaner?\n\nOnly per-user "
        L"entries that changed since the snapshot are touched.",
        { L"Restore", L"Cancel" }, -1, 0);
    if (r != 0)
        return;
    auto shared = std::make_shared<IntegrationsShellJobShared>();
    int_shell_job_ = shared;
    int_shell_busy_ = true;
    int_shell_live_.clear();
    int_shell_status_.clear();
    std::vector<ShellEntry> snapshot = int_shell_entries_;
    if (hwnd_)
        SetTimer(hwnd_, 8, 120, nullptr);
    HWND hwnd = hwnd_;
    std::thread([shared, hwnd, snapshot = std::move(snapshot)]() mutable {
        auto report = [&](const std::wstring& s) {
            std::lock_guard<std::mutex> lk(shared->m);
            shared->live = s;
        };
        report(L"Restoring previous shell menu...");
        int restored = 0;
        std::wstring err;
        const bool ok = shell_entries_restore_backup(
            snapshot, restored, err,
            [&](int done, int total, const std::wstring& label) {
                report(L"Restoring " + std::to_wstring(done) + L" of " +
                       std::to_wstring(total) + L" \u00B7 " + label);
            });
        report(L"Refreshing shell menu...");
        std::vector<ShellEntry> updated = enumerate_shell_entries();
        const bool has_backup = shell_backup_exists();
        {
            std::lock_guard<std::mutex> lk(shared->m);
            shared->ok = ok;
            if (ok)
                shared->status = restored > 0
                                     ? L"Restored " + std::to_wstring(restored) +
                                           L" shell menu entries."
                                     : L"Shell menu already matches the saved state.";
            else
                shared->status = err.empty() ? L"Could not restore the shell menu." : err;
            shared->entries = std::move(updated);
            shared->has_backup = has_backup;
            shared->done = true;
        }
        if (hwnd)
            PostMessageW(hwnd, MainWindow::WM_APP_INT_SHELL, 0, 0);
    }).detach();
    relayout();
    if (hwnd_)
        InvalidateRect(hwnd_, nullptr, FALSE);
}

void MainWindow::integrations_open_app_menu(AppCategory category, RECT anchor)
{
    if (int_defaults_busy_ || int_restoring_)
        return;
    const CategoryState* st = nullptr;
    if (!category_state_for(int_categories_, category, &st) || !st)
        return;
    if (st->candidates.empty()) {
        int_cat_note_[static_cast<int>(category)] = L"No installed apps found for this category.";
        int_cat_note_kind_[static_cast<int>(category)] = 2;
        return;
    }
    // Copy before the modal menu loop: a worker finishing while the menu is
    // open may replace int_categories_.
    const std::vector<DefaultAppCandidate> candidates = st->candidates;
    const std::wstring current_progid = st->current_progid;
    std::vector<ThemedMenuSpec> specs;
    for (size_t i = 0; i < candidates.size(); ++i) {
        const DefaultAppCandidate& c = candidates[i];
        std::wstring label = c.name;
        if (!c.exe_path.empty()) {
            const size_t slash = c.exe_path.find_last_of(L"\\/");
            const std::wstring exe_name = slash == std::wstring::npos ? c.exe_path : c.exe_path.substr(slash + 1);
            if (_wcsicmp(exe_name.c_str(), c.name.c_str()) != 0)
                label += L"  \u00B7  " + exe_name;
        }
        specs.emplace_back(label, 100 + static_cast<int>(i), false,
                           candidate_is_current(c, current_progid));
    }
    POINT screen_pt{ anchor.left, anchor.bottom };
    if (hwnd_)
        ClientToScreen(hwnd_, &screen_pt);
    const int cmd = show_themed_menu(hwnd_, theme_, fonts_, dpi_, screen_pt, specs);
    if (cmd >= 100) {
        const size_t idx = static_cast<size_t>(cmd - 100);
        if (idx < candidates.size())
            integrations_request_apply(category, candidates[idx]);
    }
}

void MainWindow::integrations_request_apply(AppCategory category, const DefaultAppCandidate& app)
{
    if (int_defaults_busy_ || int_restoring_)
        return;
    if (lc_dev_mode()) {
        const int ci = static_cast<int>(category);
        int_cat_note_[ci] = L"Disabled in DEV mode.";
        int_cat_note_kind_[ci] = 2;
        int_defaults_status_ = L"Disabled in DEV mode.";
        int_defaults_status_kind_ = 2;
        return;
    }
    const size_t count = category_assocs(category).size();
    const std::wstring msg = L"Set " + app.name + L" as default for " +
                             default_app_category_name(category) + L" (" +
                             std::to_wstring(count) +
                             L" file types)?\n\nPrevious defaults are saved so you can restore "
                             L"them later.";
    const int r = dialog_message(hwnd_, theme_, dpi_, L"Change default app", msg,
                                 { L"Set default", L"Cancel" }, -1, 0);
    if (r != 0)
        return;
    integrations_start_apply(category, app);
}

void MainWindow::integrations_start_apply(AppCategory category, const DefaultAppCandidate& app)
{
    auto shared = std::make_shared<IntegrationsApplyShared>();
    int_apply_shared_ = shared;
    int_defaults_busy_ = true;
    int_busy_category_ = static_cast<int>(category);
    int_cat_note_[static_cast<int>(category)] = L"Applying...";
    int_cat_note_kind_[static_cast<int>(category)] = 0;
    int_defaults_status_.clear();
    int_defaults_status_kind_ = 0;
    int_live_shown_.clear();
    ++int_apply_seq_;
    if (hwnd_)
        SetTimer(hwnd_, 8, 120, nullptr);
    HWND hwnd = hwnd_;
    std::thread([shared, hwnd, category, app]() {
        auto report = [&](const std::wstring& s) {
            std::lock_guard<std::mutex> lk(shared->m);
            shared->live = s;
        };
        CategoryApplyResult res = apply_default_app_category(category, app, report);
        report(L"Refreshing installed apps...");
        DefaultAppsSnapshot snap = enumerate_default_apps();
        {
            std::lock_guard<std::mutex> lk(shared->m);
            shared->result = std::move(res);
            shared->snapshot = std::move(snap);
            shared->restore = false;
            shared->done = true;
        }
        if (hwnd)
            PostMessageW(hwnd, MainWindow::WM_APP_INT_APPLY, 0, 0);
    }).detach();
    relayout();
    if (hwnd_)
        InvalidateRect(hwnd_, nullptr, FALSE);
}

void MainWindow::integrations_restore_defaults()
{
    if (int_defaults_busy_ || int_restoring_)
        return;
    if (lc_dev_mode()) {
        int_defaults_status_ = L"Disabled in DEV mode.";
        int_defaults_status_kind_ = 2;
        return;
    }
    if (!int_has_prev_defaults_) {
        int_defaults_status_ = L"No previous defaults saved.";
        int_defaults_status_kind_ = 0;
        return;
    }
    const int r = dialog_message(
        hwnd_, theme_, dpi_, L"Restore previous defaults",
        L"Restore the previous default apps saved by LightCleaner?\n\nWindows may keep some "
        L"types; you can pick them in Settings > Default apps.",
        { L"Restore", L"Cancel" }, -1, 0);
    if (r != 0)
        return;
    auto shared = std::make_shared<IntegrationsApplyShared>();
    int_apply_shared_ = shared;
    int_defaults_busy_ = true;
    int_restoring_ = true;
    int_defaults_status_ = L"Restoring previous defaults...";
    int_defaults_status_kind_ = 0;
    int_live_shown_.clear();
    ++int_apply_seq_;
    if (hwnd_)
        SetTimer(hwnd_, 8, 120, nullptr);
    HWND hwnd = hwnd_;
    std::thread([shared, hwnd]() {
        auto report = [&](const std::wstring& s) {
            std::lock_guard<std::mutex> lk(shared->m);
            shared->live = s;
        };
        std::wstring summary;
        int restored = 0;
        int failed = 0;
        const bool ok = restore_previous_defaults(summary, restored, failed, report);
        report(L"Refreshing installed apps...");
        DefaultAppsSnapshot snap = enumerate_default_apps();
        {
            std::lock_guard<std::mutex> lk(shared->m);
            shared->restore = true;
            shared->restore_ok = ok;
            shared->summary = std::move(summary);
            shared->restored = restored;
            shared->failed = failed;
            shared->snapshot = std::move(snap);
            shared->done = true;
        }
        if (hwnd)
            PostMessageW(hwnd, MainWindow::WM_APP_INT_APPLY, 0, 0);
    }).detach();
    relayout();
    if (hwnd_)
        InvalidateRect(hwnd_, nullptr, FALSE);
}

void MainWindow::integrations_open_settings()
{
    if (int_defaults_busy_ || int_restoring_)
        return;
    if (lc_dev_mode()) {
        int_defaults_status_ = L"Disabled in DEV mode.";
        int_defaults_status_kind_ = 2;
        return;
    }
    std::wstring err;
    if (open_default_apps_settings(err)) {
        int_defaults_status_ = L"Opened Windows Settings > Default apps.";
        int_defaults_status_kind_ = 1;
    } else {
        int_defaults_status_ = err.empty() ? L"Could not open Windows Settings." : err;
        int_defaults_status_kind_ = 2;
    }
    if (hwnd_)
        InvalidateRect(hwnd_, nullptr, FALSE);
}

void MainWindow::integrations_wait_for_tests()
{
    for (int i = 0; i < 3000; ++i) {
        integrations_poll();
        if (!int_shell_loading_ && !int_defaults_loading_ && !int_defaults_busy_ &&
            !int_restoring_ && !int_shell_busy_ && !int_shell_job_ && !int_apply_shared_)
            break;
        Sleep(2);
    }
    integrations_poll();
}

void MainWindow::paint_toggle(Canvas& c, RECT r, int state, bool hovered, bool pressed,
                              bool disabled)
{
    const int w = r.right - r.left;
    const int h = r.bottom - r.top;
    if (w <= 0 || h <= 0)
        return;
    const int radius = h / 2;
    if (disabled) {
        hovered = false;
        pressed = false;
    }
    COLORREF track;
    COLORREF edge;
    COLORREF thumb;
    if (state == 0) {
        track = pressed ? style_press_fill(theme_) : (hovered ? style_hover_fill(theme_) : theme_.control);
        edge = blend_color(theme_.bg, theme_.text2, disabled ? 0.35 : 0.65);
        thumb = disabled ? style_disabled(theme_) : (hovered ? theme_.text : theme_.text2);
    } else {
        track = pressed ? style_accent_pressed(theme_)
                        : (hovered ? style_accent_hover(theme_) : theme_.accent);
        edge = track;
        thumb = disabled ? style_disabled(theme_) : theme_.on_accent;
    }
    c.boxed(r.left, r.top, r.right, r.bottom, radius, track, edge);
    const int inset = std::max(2, h / 10);
    const int d = h - inset * 2;
    const int rad = d / 2;
    int cx;
    if (state == 0)
        cx = r.left + inset + rad;
    else if (state == 1)
        cx = r.right - inset - rad;
    else
        cx = (r.left + r.right) / 2;
    const int cy = (r.top + r.bottom) / 2;
    c.fill_circle(cx, cy, rad, thumb);
    if (state == 2 && !disabled) {
        const int dash_w = std::max(4, rad);
        const int dash_h = std::max(2, s(2));
        c.fill_rect(cx - dash_w / 2, cy - dash_h / 2, cx + dash_w / 2 + 1, cy - dash_h / 2 + dash_h,
                    theme_.accent);
    }
}

void MainWindow::paint_integrations(Canvas& c)
{
    std::vector<RECT> pills = { lt_.int_seg_shell, lt_.int_seg_defaults };
    std::vector<std::wstring> labels = { L"Shell menu", L"Default apps" };
    paint_segmented(c, pills, labels, int_section_, mouse_);
    const RECT area{ lt_.content.left, lt_.int_seg_shell.bottom + s(12), lt_.content.right,
                     client_h_ - s(16) };
    if (int_section_ == 0)
        paint_integrations_shell(c, area);
    else
        paint_integrations_defaults(c, area);
}

void MainWindow::paint_integrations_shell(Canvas& c, RECT area)
{
    (void)area;
    // Toolbar: search, filter segmented, count summary, Restore all.
    const bool search_focused = focus_ == FocusIntegrationsSearch;
    draw_text_edit(c, fonts_.body, int_search_edit_, lt_.int_search, theme_.text, theme_.text2,
                   L"Search programs, entries, scopes...", search_focused, theme_.control, theme_.border,
                   theme_.accent, caret_on_);
    std::vector<RECT> filter_pills = { lt_.int_filter[0], lt_.int_filter[1], lt_.int_filter[2] };
    std::vector<std::wstring> filter_labels = { L"All", L"Enabled", L"Disabled" };
    paint_segmented(c, filter_pills, filter_labels, int_filter_, mouse_);

    const std::vector<std::wstring> restore_ids = shell_restore_all_ids(int_shell_entries_);
    const bool defaults_disabled = restore_ids.empty() || int_shell_loading_ || int_shell_busy_;
    paint_btn(c, lt_.int_btn_default_windows, L"Default Windows", ButtonKind::Neutral,
              rect_contains(lt_.int_btn_default_windows, mouse_) && !defaults_disabled,
              defaults_disabled);
    const bool backup_disabled = !int_shell_has_backup_ || int_shell_loading_ || int_shell_busy_;
    paint_btn(c, lt_.int_btn_restore, L"Restore", ButtonKind::Neutral,
              rect_contains(lt_.int_btn_restore, mouse_) && !backup_disabled, backup_disabled);

    const std::wstring summary = std::to_wstring(int_filtered_.total) + L" entries \u00B7 " +
                                 std::to_wstring(int_filtered_.enabled) + L" on \u00B7 " +
                                 std::to_wstring(int_filtered_.disabled) + L" off";
    RECT sum_r{ lt_.int_filter[2].right + s(12), lt_.int_filter[2].top,
                lt_.int_btn_restore.left - s(12), lt_.int_filter[2].bottom };
    if (sum_r.right > sum_r.left + s(20)) {
        if (int_shell_busy_) {
            const std::wstring live =
                int_shell_live_.empty() ? L"Applying shell menu changes..." : int_shell_live_;
            c.text(fonts_.small_strong, live, sum_r,
                   DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX,
                   theme_.accent);
        } else if (!int_shell_status_.empty()) {
            c.text(fonts_.small_strong, int_shell_status_, sum_r,
                   DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX,
                   theme_.text);
        } else {
            c.text(fonts_.small, summary, sum_r,
                   DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX,
                   theme_.text2);
        }
    }

    // List card.
    const RECT card = lt_.int_list_card;
    c.boxed(card.left, card.top, card.right, card.bottom, s(4), theme_.card, theme_.border);

    const int pad = s(16);
    const int body_r = card.right - s(1);
    const int content_l = card.left + pad;
    const int content_r = body_r - s(kScrollContentInset);
    const int usable = std::max(1, content_r - content_l);
    const int col_prog = content_l;
    const int col_entry = col_prog + usable * 24 / 100;
    const int col_where = col_entry + usable * 27 / 100;
    const int col_type = col_where + usable * 24 / 100;
    const int col_on = col_type + usable * 15 / 100;
    const RECT head = lt_.int_list_head;
    c.text(fonts_.column, L"PROGRAM", RECT{ col_prog, head.top, col_entry - s(8), head.bottom },
           DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, theme_.text2);
    c.text(fonts_.column, L"ENTRY", RECT{ col_entry, head.top, col_where - s(8), head.bottom },
           DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, theme_.text2);
    c.text(fonts_.column, L"WHERE", RECT{ col_where, head.top, col_type - s(8), head.bottom },
           DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, theme_.text2);
    c.text(fonts_.column, L"TYPE", RECT{ col_type, head.top, col_on - s(8), head.bottom },
           DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, theme_.text2);
    c.text(fonts_.column, L"ON", RECT{ col_on, head.top, content_r, head.bottom },
           DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, theme_.text2);
    c.fill_rect(card.left + s(1), head.bottom - s(1), card.right - s(1), head.bottom, theme_.border);

    const RECT body = lt_.int_list_body;
    const int row_h = s(32);
    const int view_h = std::max(1, static_cast<int>(body.bottom - body.top));
    if (int_shell_loading_) {
        paint_empty(c, body, L"Loading shell menu entries...",
                    L"Reading Explorer context menus from the registry.");
    } else if (int_shell_entries_.empty()) {
        paint_empty(c, body, L"No shell menu entries found",
                    L"Nothing is registered for the scanned Explorer menus.");
    } else if (int_filtered_.groups.empty()) {
        paint_empty(c, body, L"No matching entries",
                    L"Try a different search or filter.");
    } else {
        c.set_clip(body.left, body.top, body.right, body.bottom);
        int y = body.top + s(4) - int_shell_scroll_;
        size_t entry_flat = 0;
        for (size_t gi = 0; gi < int_filtered_.groups.size(); ++gi) {
            const ShellProgramGroup& g = int_filtered_.groups[gi];
            // Program header row.
            RECT prow{ body.left + s(2), y, content_r, y + row_h };
            if (prow.bottom > body.top && prow.top < body.bottom) {
                const bool hover = rect_contains(prow, mouse_);
                c.round_fill(prow.left + s(4), prow.top, prow.right - s(4), prow.bottom, s(2),
                             hover ? style_hover_fill(theme_) : style_header_bg(theme_));
                c.text(fonts_.body_strong, g.program_name,
                       RECT{ col_prog, prow.top, col_entry - s(8), prow.bottom },
                       DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX,
                       theme_.text);
                const std::wstring cnt = std::to_wstring(g.total_count) +
                                         (g.total_count == 1 ? L" entry" : L" entries");
                c.text(fonts_.small, cnt,
                       RECT{ col_entry, prow.top, col_where - s(8), prow.bottom },
                       DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX,
                       theme_.text2);
                bool can_any = false;
                for (const ShellEntry& e : g.all_entries) {
                    if (e.can_toggle) {
                        can_any = true;
                        break;
                    }
                }
                const RECT sw = lt_.int_prog_switch[gi];
                const bool s_hover = can_any && !int_shell_busy_ && rect_contains(sw, mouse_);
                paint_toggle(c, sw, g.toggle_state(), s_hover, s_hover && mouse_pressed_,
                             !can_any || int_shell_busy_);
            }
            y += row_h;
            for (size_t ei = 0; ei < g.entries.size(); ++ei) {
                const ShellEntry& e = g.entries[ei];
                RECT row{ body.left + s(2), y, content_r, y + row_h };
                if (row.bottom > body.top && row.top < body.bottom) {
                    const bool hover = rect_contains(row, mouse_);
                    if (hover)
                        c.round_fill(row.left + s(4), row.top, row.right - s(4), row.bottom, s(2),
                                     style_hover_fill(theme_));
                    const COLORREF name_color = e.enabled ? theme_.text : theme_.text2;
                    const int indent = col_entry + s(12);
                    c.text(fonts_.body, e.entry_name,
                           RECT{ indent, row.top, col_where - s(8), row.bottom },
                           DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX,
                           name_color);
                    std::wstring where = e.scope;
                    if (e.system_blocked)
                        where += L" \u00B7 system blocked";
                    c.text(fonts_.small, where,
                           RECT{ col_where, row.top, col_type - s(8), row.bottom },
                           DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX,
                           e.system_blocked ? theme_.warn : theme_.text2);
                    c.text(fonts_.small,
                           e.kind == ShellEntryKind::ContextMenu ? L"Context menu" : L"Verb",
                           RECT{ col_type, row.top, col_on - s(8), row.bottom },
                           DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX,
                           theme_.text2);
                    if (entry_flat < lt_.int_entry_switch.size()) {
                        const RECT sw = lt_.int_entry_switch[entry_flat];
                        const bool s_hover = e.can_toggle && !int_shell_busy_ && rect_contains(sw, mouse_);
                        paint_toggle(c, sw, e.enabled ? 1 : 0, s_hover, s_hover && mouse_pressed_,
                                     !e.can_toggle || int_shell_busy_);
                    }
                }
                ++entry_flat;
                y += row_h;
            }
        }
        c.clear_clip();
    }

    const int total_h = lt_.int_shell_content_h;
    if (total_h > view_h) {
        const RECT gutter{ lt_.int_list_body.right - s(22), lt_.int_list_body.top,
                           lt_.int_list_body.right, lt_.int_list_body.bottom };
        draw_scrollbar(c, lt_.int_list_scroll, total_h, view_h, int_shell_scroll_,
                       rect_contains(gutter, mouse_), false, theme_);
    }
}

void MainWindow::paint_integrations_defaults(Canvas& c, RECT area)
{
    const int bottom_row_h = s(32);
    const int cards_bottom = area.bottom - bottom_row_h - s(12);
    const RECT viewport{ area.left, area.top, area.right, cards_bottom };

    if (int_defaults_loading_ && int_categories_.empty()) {
        paint_empty(c, viewport, L"Loading installed apps...",
                    L"Reading registered apps and current defaults.");
    } else if (int_categories_.empty()) {
        paint_empty(c, viewport, L"No default app information",
                    L"Could not read the registered applications.");
    } else {
        c.set_clip(viewport.left, viewport.top, viewport.right, viewport.bottom);
        for (int ci = 0; ci < kAppCategoryCount; ++ci) {
            if (static_cast<size_t>(ci) >= lt_.int_cat_card.size())
                break;
            const RECT card = lt_.int_cat_card[static_cast<size_t>(ci)];
            if (card.bottom <= viewport.top || card.top >= viewport.bottom)
                continue;
            c.boxed(card.left, card.top, card.right, card.bottom, s(4), theme_.card, theme_.border);
            const AppCategory cat = static_cast<AppCategory>(ci);
            const CategoryState* st = nullptr;
            category_state_for(int_categories_, cat, &st);
            const RECT btn = lt_.int_cat_change[static_cast<size_t>(ci)];
            const int text_l = card.left + s(16);
            const int text_r = btn.left - s(12);
            c.text(fonts_.body_strong, default_app_category_name(cat),
                   RECT{ text_l, card.top + s(16), text_r, card.top + s(16) + s(20) },
                   DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX,
                   theme_.text);
            const std::wstring current =
                st ? (L"Current default: " + st->current_app) : std::wstring(L"Current default: Not set");
            c.text(fonts_.small, current,
                   RECT{ text_l, card.top + s(38), text_r, card.top + s(56) },
                   DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX,
                   theme_.text2);
            const std::wstring& note = int_cat_note_[ci];
            if (!note.empty()) {
                const int kind = int_cat_note_kind_[ci];
                COLORREF nc = theme_.text2;
                if (kind == 1)
                    nc = theme_.good;
                else if (kind == 2)
                    nc = theme_.warn;
                else
                    nc = theme_.accent;
                c.text(fonts_.small_strong, note,
                       RECT{ text_l, card.top + s(62), card.right - s(16), card.top + s(80) },
                       DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, nc);
            }
            const bool no_candidates = !st || st->candidates.empty();
            const bool btn_disabled = int_defaults_busy_ || int_restoring_ || no_candidates;
            paint_btn(c, btn, L"Change \u25BE", ButtonKind::Neutral,
                      rect_contains(btn, mouse_) && !btn_disabled, btn_disabled);
        }
        c.clear_clip();
    }

    if (lt_.int_defaults_content_h > std::max(1, static_cast<int>(cards_bottom - area.top))) {
        const RECT gutter{ area.right - s(22), area.top, area.right, cards_bottom };
        draw_scrollbar(c, lt_.int_defaults_scroll, lt_.int_defaults_content_h,
                       std::max(1, static_cast<int>(cards_bottom - area.top)), int_defaults_scroll_,
                       rect_contains(gutter, mouse_), false, theme_);
    }

    const bool restore_disabled =
        int_defaults_busy_ || int_restoring_ || !int_has_prev_defaults_;
    paint_btn(c, lt_.int_btn_restore_defaults, L"Restore previous defaults", ButtonKind::Neutral,
              rect_contains(lt_.int_btn_restore_defaults, mouse_) && !restore_disabled,
              restore_disabled);
    const bool settings_disabled = int_defaults_busy_ || int_restoring_;
    paint_btn(c, lt_.int_btn_open_settings, L"Open Windows default apps", ButtonKind::Neutral,
              rect_contains(lt_.int_btn_open_settings, mouse_) && !settings_disabled,
              settings_disabled);
    if (!int_defaults_status_.empty()) {
        const int kind = int_defaults_status_kind_;
        const COLORREF sc = kind == 1 ? theme_.good : (kind == 2 ? theme_.warn : theme_.text2);
        c.text(fonts_.small_strong, int_defaults_status_,
               RECT{ lt_.int_btn_open_settings.right + s(12), lt_.int_btn_open_settings.top,
                     area.right, lt_.int_btn_open_settings.bottom },
               DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, sc);
    }
}

bool MainWindow::mouse_integrations_down(POINT pt)
{
    if (rect_contains(lt_.int_seg_shell, pt)) {
        integrations_show_section(0);
        return true;
    }
    if (rect_contains(lt_.int_seg_defaults, pt)) {
        integrations_show_section(1);
        return true;
    }
    if (int_section_ == 0) {
        if (rect_contains(lt_.int_search, pt)) {
            focus_ = FocusIntegrationsSearch;
            int_search_edit_.active = true;
            return true;
        }
        if (focus_ == FocusIntegrationsSearch) {
            focus_ = FocusNone;
            int_search_edit_.active = false;
        }
        for (int i = 0; i < 3; ++i) {
            if (rect_contains(lt_.int_filter[i], pt)) {
                integrations_set_filter(i);
                return true;
            }
        }
        if (rect_contains(lt_.int_btn_restore, pt)) {
            integrations_restore_shell_backup();
            return true;
        }
        if (rect_contains(lt_.int_btn_default_windows, pt)) {
            integrations_reset_shell_defaults();
            return true;
        }
        const RECT body = lt_.int_list_body;
        const int view_h = std::max(1, static_cast<int>(body.bottom - body.top));
        const RECT gutter{ body.right - s(22), body.top, body.right, body.bottom };
        if (rect_contains(gutter, pt) && lt_.int_shell_content_h > view_h) {
            int_shell_scroll_ = scrollbar_offset_from_point(lt_.int_list_scroll, pt,
                                                            lt_.int_shell_content_h, view_h,
                                                            int_shell_scroll_);
            int_shell_scroll_ = std::max(0, std::min(int_shell_scroll_,
                                                     lt_.int_shell_content_h - view_h));
            relayout();
            return true;
        }
        if (rect_contains(body, pt)) {
            // Shared switch rects from relayout; rows partially outside the
            // viewport are inert just like they are unpainted.
            const int row_h = s(32);
            int y = body.top + s(4) - int_shell_scroll_;
            for (size_t gi = 0; gi < int_filtered_.groups.size(); ++gi) {
                const ShellProgramGroup& g = int_filtered_.groups[gi];
                RECT prow{ body.left + s(2), y, body.right, y + row_h };
                if (prow.top >= body.top && prow.bottom <= body.bottom &&
                    gi < lt_.int_prog_switch.size() &&
                    rect_contains(lt_.int_prog_switch[gi], pt)) {
                    integrations_toggle_program(gi);
                    return true;
                }
                y += row_h;
                for (size_t ei = 0; ei < g.entries.size(); ++ei) {
                    RECT row{ body.left + s(2), y, body.right, y + row_h };
                    if (row.top >= body.top && row.bottom <= body.bottom) {
                        const RECT sw{ body.right - s(kScrollContentInset) - s(40),
                                       row.top + (row_h - s(20)) / 2,
                                       body.right - s(kScrollContentInset),
                                       row.top + (row_h + s(20)) / 2 };
                        if (rect_contains(sw, pt)) {
                            integrations_toggle_entry(g.entries[ei].id);
                            return true;
                        }
                    }
                    y += row_h;
                }
            }
            return true;
        }
        return false;
    }

    // Default apps section.
    const RECT cards_view{ lt_.content.left, lt_.int_seg_shell.bottom + s(12), lt_.content.right,
                           lt_.int_btn_restore_defaults.top - s(12) };
    const RECT gutter{ lt_.content.right - s(22), cards_view.top, lt_.content.right,
                       cards_view.bottom };
    if (rect_contains(gutter, pt) &&
        lt_.int_defaults_content_h > std::max(1, static_cast<int>(cards_view.bottom - cards_view.top))) {
        const int view_h = std::max(1, static_cast<int>(cards_view.bottom - cards_view.top));
        int_defaults_scroll_ = scrollbar_offset_from_point(lt_.int_defaults_scroll, pt,
                                                           lt_.int_defaults_content_h, view_h,
                                                           int_defaults_scroll_);
        int_defaults_scroll_ = std::max(0, std::min(int_defaults_scroll_,
                                                    lt_.int_defaults_content_h - view_h));
        relayout();
        return true;
    }
    if (rect_contains(cards_view, pt)) {
        for (int ci = 0; ci < kAppCategoryCount; ++ci) {
            if (static_cast<size_t>(ci) >= lt_.int_cat_card.size())
                break;
            const RECT card = lt_.int_cat_card[static_cast<size_t>(ci)];
            if (card.top < cards_view.top || card.bottom > cards_view.bottom)
                continue;
            if (rect_contains(card, pt)) {
                integrations_open_app_menu(static_cast<AppCategory>(ci),
                                           lt_.int_cat_change[static_cast<size_t>(ci)]);
                return true;
            }
        }
        return true;
    }
    if (rect_contains(lt_.int_btn_restore_defaults, pt)) {
        if (!int_defaults_busy_ && !int_restoring_ && int_has_prev_defaults_)
            integrations_restore_defaults();
        return true;
    }
    if (rect_contains(lt_.int_btn_open_settings, pt)) {
        if (!int_defaults_busy_ && !int_restoring_)
            integrations_open_settings();
        return true;
    }
    return false;
}

bool MainWindow::mouse_integrations_move(POINT pt)
{
    (void)pt;
    return false;
}

bool MainWindow::wheel_integrations(int delta, POINT pt)
{
    const int lines = delta / WHEEL_DELTA;
    if (lines == 0)
        return false;
    if (int_section_ == 0) {
        if (!rect_contains(lt_.int_list_card, pt))
            return false;
        const int view_h = std::max(1, static_cast<int>(lt_.int_list_body.bottom - lt_.int_list_body.top));
        const int max_off = std::max(0, lt_.int_shell_content_h - view_h);
        int_shell_scroll_ = std::max(0, std::min(int_shell_scroll_ - lines * s(32) * 3, max_off));
        relayout();
        return true;
    }
    const RECT cards_view{ lt_.content.left, lt_.int_seg_shell.bottom + s(12), lt_.content.right,
                           lt_.int_btn_restore_defaults.top - s(12) };
    if (!rect_contains(cards_view, pt))
        return false;
    const int view_h = std::max(1, static_cast<int>(cards_view.bottom - cards_view.top));
    const int max_off = std::max(0, lt_.int_defaults_content_h - view_h);
    int_defaults_scroll_ = std::max(0, std::min(int_defaults_scroll_ - lines * s(48), max_off));
    relayout();
    return true;
}
