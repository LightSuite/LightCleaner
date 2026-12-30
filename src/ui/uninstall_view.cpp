#include "main_window.h"

#include <algorithm>
#include <thread>

#include "../core/format.h"
#include "../platform/storage.h"
#include "../platform/uninstall.h"
#include "../platform/util.h"

#ifdef LIGHTCLEANER_UX_HARNESS
// Tests-only seam (render/flow harness, never compiled into the app): when set,
// uninstaller/leftover tasks complete synchronously instead of spawning threads,
// so windowless flows never need to wait on or post to a real HWND.
bool g_ux_uninstall_sync = true;
#endif

namespace {

std::wstring lower_u(const std::wstring& s)
{
    std::wstring out = s;
    for (wchar_t& ch : out) {
        if (ch >= L'A' && ch <= L'Z')
            ch = static_cast<wchar_t>(ch - L'A' + L'a');
    }
    return out;
}

} // namespace

void MainWindow::uninstall_refresh()
{
    std::wstring keep_id = uninst_keep_id_;
    if (uninst_selected_ >= 0 && uninst_selected_ < static_cast<int>(programs_.size()))
        keep_id = programs_[static_cast<size_t>(uninst_selected_)].id;
    uninst_keep_id_.clear();
    programs_ = enumerate_installed_programs();
    program_index_by_id_.clear();
    for (size_t i = 0; i < programs_.size(); ++i)
        program_index_by_id_[programs_[i].id] = static_cast<int>(i);
    uninstall_filter();
    if (!keep_id.empty()) {
        auto it = program_index_by_id_.find(keep_id);
        if (it != program_index_by_id_.end()) {
            // Select it only if the current filter still shows it.
            if (std::find(program_view_.begin(), program_view_.end(), static_cast<size_t>(it->second)) != program_view_.end())
                uninst_selected_ = it->second;
        }
    }
}

void MainWindow::uninstall_filter()
{
    const std::wstring needle = lower_u(uninst_search_edit_.text);
    program_view_.clear();
    for (size_t i = 0; i < programs_.size(); ++i) {
        const InstalledProgram& p = programs_[i];
        if (needle.empty()) {
            program_view_.push_back(i);
            continue;
        }
        std::wstring hay = lower_u(p.display_name + L" " + p.publisher + L" " + p.version);
        if (hay.find(needle) != std::wstring::npos)
            program_view_.push_back(i);
    }
    uninst_scroll_ = 0;
    if (uninst_selected_ >= 0) {
        if (std::find(program_view_.begin(), program_view_.end(), static_cast<size_t>(uninst_selected_)) ==
            program_view_.end())
            uninst_selected_ = -1;
    }
}

void MainWindow::uninstall_start_selected()
{
    if (lc_dev_mode()) {
        uninst_status_ = L"Disabled in DEV mode.";
        InvalidateRect(hwnd_, nullptr, FALSE);
        return;
    }
    if (uninst_task_stage_ != 0)
        return;
    if (uninst_selected_ < 0 || uninst_selected_ >= static_cast<int>(programs_.size()))
        return;
    const InstalledProgram program = programs_[static_cast<size_t>(uninst_selected_)];
    if (!program.has_uninstaller) {
        uninst_status_ = L"This program has no uninstall command. Use Scan leftovers to look for traces.";
        return;
    }
    std::wstring msg = L"Uninstall \"" + program.display_name + L"\"?\n\n";
    msg += L"LightCleaner runs the program's own uninstaller, waits for it to finish and then scans for leftover "
           L"files, folders, shortcuts and registry keys. Nothing is removed after the uninstaller until you review "
           L"and confirm the leftovers.";
    if (program.requires_admin)
        msg += L"\n\nThis program requires administrator rights; Windows will ask for elevation.";
    int r = dialog_message(hwnd_, theme_, dpi_, L"Uninstall program", msg, { L"Uninstall", L"Cancel" }, 0);
    if (r != 0)
        return;

    auto shared = std::make_shared<UninstallShared>();
    shared->program = program;
    shared->snapshot = capture_trace_snapshot(program);
    uninst_shared_ = shared;
    uninst_task_stage_ = 1;
    uninst_progress_program_ = uninst_selected_;
    uninst_status_.clear();
    uninst_show_leftovers_ = false;
    leftovers_.clear();
#ifdef LIGHTCLEANER_UX_HARNESS
    if (g_ux_uninstall_sync) {
        std::wstring err;
        bool ok = false;
        try {
            ok = run_program_uninstaller(shared->program, err);
        } catch (...) {
            err = L"Unexpected error while starting the uninstaller.";
        }
        {
            std::lock_guard<std::mutex> lock(shared->m);
            shared->ok = ok;
            shared->error = err;
        }
        on_uninstall_task(1);
        return;
    }
#endif
    HWND hwnd = hwnd_;
    std::thread([shared, hwnd]() {
        std::wstring err;
        bool ok = false;
        try {
            ok = run_program_uninstaller(shared->program, err);
        } catch (...) {
            err = L"Unexpected error while starting the uninstaller.";
        }
        {
            std::lock_guard<std::mutex> lock(shared->m);
            shared->ok = ok;
            shared->error = err;
        }
        if (hwnd)
            PostMessageW(hwnd, WM_APP_TASK, 1, 0);
    }).detach();
}

void MainWindow::uninstall_scan_leftovers_selected()
{
    if (uninst_task_stage_ != 0)
        return;
    if (uninst_selected_ < 0 || uninst_selected_ >= static_cast<int>(programs_.size()))
        return;
    const InstalledProgram program = programs_[static_cast<size_t>(uninst_selected_)];
    auto shared = std::make_shared<UninstallShared>();
    shared->program = program;
    shared->snapshot = capture_trace_snapshot(program);
    uninst_shared_ = shared;
    uninst_task_stage_ = 2;
    uninst_progress_program_ = uninst_selected_;
    uninst_status_.clear();
#ifdef LIGHTCLEANER_UX_HARNESS
    if (g_ux_uninstall_sync) {
        LeftoverScanResult res;
        try {
            res = scan_leftovers(shared->program, shared->snapshot);
        } catch (...) {
        }
        {
            std::lock_guard<std::mutex> lock(shared->m);
            shared->leftovers = res;
        }
        on_uninstall_task(2);
        return;
    }
#endif
    HWND hwnd = hwnd_;
    std::thread([shared, hwnd]() {
        LeftoverScanResult res;
        try {
            res = scan_leftovers(shared->program, shared->snapshot);
        } catch (...) {
        }
        {
            std::lock_guard<std::mutex> lock(shared->m);
            shared->leftovers = res;
        }
        if (hwnd)
            PostMessageW(hwnd, WM_APP_TASK, 2, 0);
    }).detach();
}

void MainWindow::uninstall_remove_selected_leftovers()
{
    if (uninst_task_stage_ != 0)
        return;
    std::vector<LeftoverItem> selected;
    for (const LeftoverItem& it : leftovers_)
        if (it.selected)
            selected.push_back(it);
    if (selected.empty()) {
        uninst_status_ = L"Tick at least one leftover item to remove.";
        return;
    }
    unsigned long long bytes = 0;
    for (const LeftoverItem& it : selected)
        bytes += it.bytes;
    std::wstring msg = L"Remove " + std::to_wstring(selected.size()) + L" leftover item(s) (" +
                       format_bytes(bytes) + L")?\n\n";
    msg += model_.settings.recycle_user_data
               ? L"Files and folders go to the Recycle Bin. Registry keys are exported to a backup file first."
               : L"Files and folders are deleted permanently. Registry keys are exported to a backup file first.";
    int r = dialog_message(hwnd_, theme_, dpi_, L"Remove leftovers", msg, { L"Remove selected", L"Cancel" }, 0);
    if (r != 0)
        return;
    auto shared = std::make_shared<UninstallShared>();
    if (uninst_progress_program_ >= 0 && uninst_progress_program_ < static_cast<int>(programs_.size()))
        shared->program = programs_[static_cast<size_t>(uninst_progress_program_)];
    else if (uninst_selected_ >= 0 && uninst_selected_ < static_cast<int>(programs_.size()))
        shared->program = programs_[static_cast<size_t>(uninst_selected_)];
    uninst_shared_ = shared;
    uninst_task_stage_ = 3;
    std::wstring backup_dir;
    if (model_.settings.keep_registry_backups)
        backup_dir = make_backup_dir(model_.settings.log_keep_days);
    const bool recycle = model_.settings.recycle_user_data;
    const std::wstring mode = L"uninstall:" + shared->program.display_name;
#ifdef LIGHTCLEANER_UX_HARNESS
    if (g_ux_uninstall_sync) {
        CleanReport report;
        try {
            report = remove_leftovers(selected, recycle, backup_dir, mode);
        } catch (...) {
        }
        {
            std::lock_guard<std::mutex> lock(shared->m);
            shared->report = report;
        }
        on_uninstall_task(3);
        return;
    }
#endif
    HWND hwnd = hwnd_;
    std::thread([shared, selected, recycle, backup_dir, mode, hwnd]() {
        CleanReport report;
        try {
            report = remove_leftovers(selected, recycle, backup_dir, mode);
        } catch (...) {
        }
        {
            std::lock_guard<std::mutex> lock(shared->m);
            shared->report = report;
        }
        if (hwnd)
            PostMessageW(hwnd, WM_APP_TASK, 3, 0);
    }).detach();
}

void MainWindow::uninstall_back_to_details()
{
    uninst_show_leftovers_ = false;
    uninst_status_.clear();
}

void MainWindow::on_uninstall_task(int task_id)
{
    auto shared = uninst_shared_;
    if (!shared)
        return;
    if (task_id == 1) {
        std::wstring err;
        bool ok = false;
        {
            std::lock_guard<std::mutex> lock(shared->m);
            ok = shared->ok;
            err = shared->error;
        }
        if (!ok) {
            uninst_task_stage_ = 0;
            uninst_status_ = L"Could not run the uninstaller: " + err;
            InvalidateRect(hwnd_, nullptr, FALSE);
            return;
        }
        // Uninstaller exited: scan for leftovers now.
        uninst_task_stage_ = 2;
        uninst_status_ = L"Uninstaller finished. Scanning for leftovers...";
#ifdef LIGHTCLEANER_UX_HARNESS
        if (g_ux_uninstall_sync) {
            LeftoverScanResult res;
            try {
                res = scan_leftovers(shared->program, shared->snapshot);
            } catch (...) {
            }
            {
                std::lock_guard<std::mutex> lock(shared->m);
                shared->leftovers = res;
            }
            on_uninstall_task(2);
            return;
        }
#endif
        HWND hwnd = hwnd_;
        std::thread([shared, hwnd]() {
            LeftoverScanResult res;
            try {
                res = scan_leftovers(shared->program, shared->snapshot);
            } catch (...) {
            }
            {
                std::lock_guard<std::mutex> lock(shared->m);
                shared->leftovers = res;
            }
            if (hwnd)
                PostMessageW(hwnd, WM_APP_TASK, 2, 0);
        }).detach();
    } else if (task_id == 2) {
        {
            std::lock_guard<std::mutex> lock(shared->m);
            leftovers_ = shared->leftovers.items;
        }
        uninst_task_stage_ = 0;
        uninst_show_leftovers_ = true;
        leftover_scroll_ = 0;
        uninst_status_ = leftovers_.empty()
                             ? L"No leftovers were found. The uninstaller cleaned up after itself."
                             : L"Review the leftovers and remove what you do not need.";
        // Refresh the installed programs list (the uninstalled one may be gone).
        uninstall_refresh();
        InvalidateRect(hwnd_, nullptr, FALSE);
    } else if (task_id == 3) {
        CleanReport rep;
        {
            std::lock_guard<std::mutex> lock(shared->m);
            rep = shared->report;
        }
        uninst_task_stage_ = 0;
        // Drop selected items from the list; keep the rest if any.
        leftovers_.erase(std::remove_if(leftovers_.begin(), leftovers_.end(), [](const LeftoverItem& it) { return it.selected; }),
                         leftovers_.end());
        if (leftovers_.empty())
            uninst_show_leftovers_ = false;
        uninst_status_ = L"Removed " + format_count(rep.cleaned) + L" item(s), " + format_bytes(rep.bytes) +
                         (rep.skipped ? L" \u00B7 " + std::to_wstring(rep.skipped) + L" skipped" : L"") +
                         (rep.failed ? L" \u00B7 " + std::to_wstring(rep.failed) + L" failed" : L"") + L".";
        // Refresh the installed-programs list so a program entry removed as a
        // leftover disappears from the table right away.
        uninstall_refresh();
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::paint_uninstall(Canvas& c)
{
    bool hover_refresh = rect_contains(lt_.btn_primary, mouse_) && uninst_task_stage_ == 0;
    paint_btn(c, lt_.btn_primary, L"Refresh", ButtonKind::Neutral, hover_refresh, uninst_task_stage_ != 0);

    // Left: programs card.
    const RECT card = lt_.uninst_card;
    c.boxed(card.left, card.top, card.right, card.bottom, s(8), theme_.card, theme_.border);
    RECT search{ card.left + s(12), card.top + s(8), card.left + s(12) + std::min(s(260), static_cast<int>(card.right - card.left) - s(24)), card.top + s(38) };
    draw_text_edit(c, fonts_.body, uninst_search_edit_, search, theme_.text, theme_.text2, L"Search programs...",
                   focus_ == FocusUninstSearch, theme_.control, theme_.border, theme_.accent, caret_on_);

    const int body_l = card.left + s(12);
    const int body_r = lt_.uninst_body.right - s(kScrollContentInset);
    const int w = body_r - body_l;
    const int col_name = body_l;
    const int col_pub = body_l + w * 44 / 100;
    const int col_ver = body_l + w * 72 / 100;
    const int col_size = body_l + w * 86 / 100;
    RECT head{ card.left + s(1), lt_.uninst_head.bottom - s(24), card.right - s(1), lt_.uninst_head.bottom };
    c.text(fonts_.column, L"PROGRAM", RECT{ col_name, head.top, col_pub - s(8), head.bottom },
           DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, theme_.text2);
    c.text(fonts_.column, L"PUBLISHER", RECT{ col_pub, head.top, col_ver - s(8), head.bottom },
           DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, theme_.text2);
    c.text(fonts_.column, L"VERSION", RECT{ col_ver, head.top, col_size - s(8), head.bottom },
           DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, theme_.text2);
    c.text(fonts_.column, L"SIZE", RECT{ col_size, head.top, body_r, head.bottom },
           DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, theme_.text2);
    c.fill_rect(card.left + s(1), head.bottom, card.right - s(1), head.bottom + s(1), theme_.border);

    RECT body = lt_.uninst_body;
    const int row_h = s(30);
    const int n = static_cast<int>(program_view_.size());
    const int total_h = n * row_h + s(8);
    const int view_h = std::max(1, static_cast<int>(body.bottom - body.top));
    const int max_scroll = std::max(0, total_h - view_h);
    if (uninst_scroll_ > max_scroll)
        uninst_scroll_ = max_scroll;
    if (n == 0) {
        paint_empty(c, body, L"No programs found", L"Change the search or press Refresh.");
    }
    for (int i = 0; i < n; ++i) {
        RECT r{ body.left + s(2), body.top + s(2) + i * row_h - uninst_scroll_, body.right - s(kScrollContentInset),
                body.top + s(2) + (i + 1) * row_h - uninst_scroll_ };
        if (r.bottom <= body.top || r.top >= body.bottom)
            continue;
        if (r.top < body.top || r.bottom > body.bottom)
            continue;
        const size_t pi = program_view_[static_cast<size_t>(i)];
        const InstalledProgram& p = programs_[pi];
        bool hover = rect_contains(r, mouse_);
        if (static_cast<int>(pi) == uninst_selected_)
            c.round_fill(r.left + s(2), r.top + s(1), r.right - s(2), r.bottom - s(1), s(5), style_selected_card(theme_));
        else if (hover)
            c.round_fill(r.left + s(2), r.top + s(1), r.right - s(2), r.bottom - s(1), s(5), style_hover_fill(theme_));
        c.text(fonts_.body, p.display_name, RECT{ col_name, r.top, col_pub - s(8), r.bottom },
               DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, theme_.text);
        c.text(fonts_.small, p.publisher, RECT{ col_pub, r.top, col_ver - s(8), r.bottom },
               DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, theme_.text2);
        c.text(fonts_.small, p.version, RECT{ col_ver, r.top, col_size - s(8), r.bottom },
               DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, theme_.text2);
        c.text(fonts_.small, p.estimated_size_kb ? format_bytes(p.estimated_size_kb * 1024ULL) : L"",
               RECT{ col_size, r.top, body_r, r.bottom }, DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX,
               theme_.text2);
    }
    if (total_h > view_h) {
        bool hover = rect_contains(RECT{ card.right - s(22), body.top, card.right, body.bottom }, mouse_);
        draw_scrollbar(c, lt_.uninst_scroll, total_h, view_h, uninst_scroll_, hover, false, theme_);
    }

    // Right: details or leftovers.
    const RECT dc = lt_.uninst_detail;
    c.boxed(dc.left, dc.top, dc.right, dc.bottom, s(8), theme_.card, theme_.border);
    const int x0 = dc.left + s(16);
    const int x1 = dc.right - s(16);
    int y = dc.top + s(14);

    if (uninst_show_leftovers_) {
        const InstalledProgram* prog = nullptr;
        if (uninst_progress_program_ >= 0 && uninst_progress_program_ < static_cast<int>(programs_.size()))
            prog = &programs_[static_cast<size_t>(uninst_progress_program_)];
        c.text(fonts_.body_strong, prog ? (L"Leftovers \u00B7 " + prog->display_name) : L"Leftovers",
               RECT{ x0, y, x1, y + s(22) }, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX,
               theme_.text);
        y += s(24);
        unsigned long long sel_bytes = 0;
        size_t sel_count = 0;
        for (const LeftoverItem& it : leftovers_) {
            if (it.selected) {
                ++sel_count;
                sel_bytes += it.bytes;
            }
        }
        std::wstring sub = std::to_wstring(leftovers_.size()) + L" item(s) found \u00B7 " +
                           std::to_wstring(sel_count) + L" selected \u00B7 " + format_bytes(sel_bytes) + L" selected";
        c.text(fonts_.small, sub, RECT{ x0, y, x1, y + s(18) },
               DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, theme_.text2);
        y += s(24);

        RECT list{ dc.left + s(8), y, dc.right - s(8), lt_.uninst_btn_back.top - s(30) };
        const int item_h = s(26);
        const int ln = static_cast<int>(leftovers_.size());
        const int ltotal = ln * item_h + s(6);
        const int lview = std::max(1, static_cast<int>(list.bottom - list.top));
        const int lmax = std::max(0, ltotal - lview);
        if (leftover_scroll_ > lmax)
            leftover_scroll_ = lmax;
        if (ln == 0) {
            paint_empty(c, list, L"No leftovers", L"Nothing was found for this program.");
        }
        for (int i = 0; i < ln; ++i) {
            int ry = list.top + s(2) + i * item_h - leftover_scroll_;
            if (ry < list.top || ry + item_h > list.bottom)
                continue;
            const LeftoverItem& it = leftovers_[static_cast<size_t>(i)];
            RECT rr{ list.left + s(2), ry, list.right - s(kScrollContentInset), ry + item_h };
            bool hover = rect_contains(rr, mouse_);
            if (hover)
                c.round_fill(rr.left, rr.top + s(1), rr.right, rr.bottom - s(1), s(4), style_hover_fill(theme_));
            RECT box{ rr.left + s(2), ry + (item_h - s(16)) / 2, rr.left + s(18), ry + (item_h - s(16)) / 2 + s(16) };
            paint_check(c, box, it.selected, false, false, hover);
            const wchar_t* kind = it.kind == LeftoverItem::Kind::Dir    ? L"Folder"
                                  : it.kind == LeftoverItem::Kind::RegKey ? L"Registry"
                                  : it.kind == LeftoverItem::Kind::Shortcut ? L"Shortcut"
                                                                             : L"File";
            std::wstring path = it.path + (it.value.empty() ? L"" : L"|" + it.value);
            int path_right = rr.right - s(66);
            c.text(fonts_.small_strong, kind, RECT{ box.right + s(8), ry, box.right + s(8) + s(58), ry + item_h },
                   DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, theme_.text2);
            c.text(fonts_.small, ellipsize_middle(c, fonts_.small, path, path_right - (box.right + s(8) + s(64))),
                   RECT{ box.right + s(8) + s(64), ry, path_right, ry + item_h },
                   DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, theme_.text);
            if (it.bytes > 0)
                c.text(fonts_.small, format_bytes(it.bytes), RECT{ rr.right - s(62), ry, rr.right, ry + item_h },
                       DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, theme_.text2);
        }
        if (ltotal > lview) {
            RECT track{ list.right - s(kScrollTrackInset + kScrollTrackWidth), list.top, list.right - s(kScrollTrackInset), list.bottom };
            draw_scrollbar(c, track, ltotal, lview, leftover_scroll_, rect_contains(list, mouse_), false, theme_);
        }
        std::wstring status = uninst_status_;
        if (uninst_task_stage_ != 0)
            status = uninst_task_stage_ == 2 ? L"Scanning for leftovers..." : L"Removing selected leftovers...";
        c.text(fonts_.small_strong, status, RECT{ x0, lt_.uninst_btn_back.top - s(24), x1, lt_.uninst_btn_back.top - s(4) },
               DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, theme_.accent);
        paint_btn(c, lt_.uninst_btn_back, L"Back", ButtonKind::Neutral, rect_contains(lt_.uninst_btn_back, mouse_) && uninst_task_stage_ == 0,
                  uninst_task_stage_ != 0);
        bool can_remove = sel_count > 0 && uninst_task_stage_ == 0;
        paint_btn(c, lt_.uninst_btn_remove, L"Remove selected", ButtonKind::Accent,
                  rect_contains(lt_.uninst_btn_remove, mouse_) && can_remove, !can_remove);
        return;
    }

    if (uninst_selected_ < 0 || uninst_selected_ >= static_cast<int>(programs_.size())) {
        if (uninst_task_stage_ != 0) {
            std::wstring text = uninst_task_stage_ == 1 ? L"Waiting for the vendor uninstaller to finish..."
                                : uninst_task_stage_ == 2 ? L"Scanning for leftovers..."
                                                          : L"Removing selected leftovers...";
            paint_empty(c, dc, L"Working", text);
        } else {
            paint_empty(c, dc, L"Select a program", L"Details and uninstall actions appear here.");
        }
        if (!uninst_status_.empty())
            c.text(fonts_.small_strong, uninst_status_, RECT{ x0, lt_.uninst_btn_leftovers.top - s(26), x1, lt_.uninst_btn_leftovers.top - s(4) },
                   DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, theme_.bad);
        paint_btn(c, lt_.uninst_btn_leftovers, L"Scan leftovers", ButtonKind::Neutral, false, true);
        paint_btn(c, lt_.uninst_btn_uninstall, L"Uninstall...", ButtonKind::Accent, false, true);
        return;
    }
    const InstalledProgram& p = programs_[static_cast<size_t>(uninst_selected_)];
    c.text(fonts_.title, p.display_name, RECT{ x0, y, x1, y + s(24) },
           DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, theme_.text);
    y += s(26);
    std::wstring sub = p.publisher.empty() ? L"Unknown publisher" : p.publisher;
    if (!p.version.empty())
        sub += L"  \u00B7  v" + p.version;
    c.text(fonts_.small, sub, RECT{ x0, y, x1, y + s(18) },
           DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, theme_.text2);
    y += s(26);

    auto field = [&](const wchar_t* label, const std::wstring& value) {
        // Keep clear of the wrapped (up to 3-line) status block above the buttons.
        if (value.empty() || y + s(36) > lt_.uninst_btn_uninstall.top - s(68))
            return;
        c.text(fonts_.section, label, RECT{ x0, y, x1, y + s(16) },
               DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, theme_.text2);
        y += s(16);
        c.text(fonts_.small, ellipsize_middle(c, fonts_.small, value, x1 - x0), RECT{ x0, y, x1, y + s(18) },
               DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, theme_.text);
        y += s(20);
    };
    if (!p.install_date.empty() && p.install_date.size() == 8)
        field(L"INSTALLED", p.install_date.substr(0, 4) + L"-" + p.install_date.substr(4, 2) + L"-" + p.install_date.substr(6, 2));
    else if (!p.install_date.empty())
        field(L"INSTALLED", p.install_date);
    if (p.estimated_size_kb)
        field(L"SIZE", format_bytes(p.estimated_size_kb * 1024ULL));
    field(L"INSTALL LOCATION", p.install_location);
    field(L"UNINSTALL COMMAND", p.uninstall_string.empty() ? p.quiet_uninstall_string : p.uninstall_string);
    field(L"UNINSTALL REGISTRY KEY", p.reg_key);

    std::wstring status = uninst_status_;
    bool is_error = status.rfind(L"Could not", 0) == 0;
    if (uninst_task_stage_ != 0) {
        is_error = false;
        status = uninst_task_stage_ == 1 ? L"Waiting for the vendor uninstaller to finish. Complete it in its own window..."
                : uninst_task_stage_ == 2 ? L"Scanning for leftover files, shortcuts and registry keys..."
                                          : L"Removing selected leftovers...";
    }
    if (status.empty())
        status = L"Runs the vendor uninstaller, then scans for leftovers. You review before anything else is removed.";
    // Wrap (up to 3 lines) instead of ellipsizing mid-sentence.
    draw_wrapped(c, fonts_.small_strong, status,
                 RECT{ x0, lt_.uninst_btn_uninstall.top - s(58), x1, lt_.uninst_btn_uninstall.top - s(4) },
                 is_error ? theme_.bad : (uninst_task_stage_ != 0 ? theme_.accent : theme_.text2), s(18), 3);

    bool busy = uninst_task_stage_ != 0;
    paint_btn(c, lt_.uninst_btn_leftovers, L"Scan leftovers", ButtonKind::Neutral,
              rect_contains(lt_.uninst_btn_leftovers, mouse_) && !busy, busy);
    paint_btn(c, lt_.uninst_btn_uninstall, L"Uninstall...", ButtonKind::Accent,
              rect_contains(lt_.uninst_btn_uninstall, mouse_) && !busy, busy || !p.has_uninstaller);
}

bool MainWindow::mouse_uninstall_down(POINT pt)
{
    if (rect_contains(lt_.btn_primary, pt)) {
        if (uninst_task_stage_ == 0) {
            uninst_status_.clear();
            uninstall_refresh();
        }
        return true;
    }
    const RECT card = lt_.uninst_card;
    RECT search{ card.left + s(12), card.top + s(8), card.left + s(12) + std::min(s(260), static_cast<int>(card.right - card.left) - s(24)), card.top + s(38) };
    if (rect_contains(search, pt)) {
        focus_ = FocusUninstSearch;
        uninst_search_edit_.active = true;
        uninst_search_edit_.caret = uninst_search_edit_.anchor = uninst_search_edit_.text.size();
        return true;
    }
    focus_ = FocusNone;
    if (rect_contains(RECT{ card.right - s(22), lt_.uninst_body.top, card.right, lt_.uninst_body.bottom }, pt)) {
        int total_h = static_cast<int>(program_view_.size()) * s(30) + s(8);
        int view_h = std::max(1, static_cast<int>(lt_.uninst_body.bottom - lt_.uninst_body.top));
        if (total_h > view_h) {
            uninst_scroll_ = scrollbar_offset_from_point(lt_.uninst_scroll, pt, total_h, view_h, uninst_scroll_);
            uninst_scroll_ = std::max(0, std::min(uninst_scroll_, total_h - view_h));
        }
        return true;
    }
    if (rect_contains(lt_.uninst_body, pt)) {
        for (int i = 0; i < static_cast<int>(program_view_.size()); ++i) {
            RECT r{ lt_.uninst_body.left + s(2), lt_.uninst_body.top + s(2) + i * s(30) - uninst_scroll_,
                    lt_.uninst_body.right - s(2), lt_.uninst_body.top + s(2) + (i + 1) * s(30) - uninst_scroll_ };
            if (!rect_contains(r, pt))
                continue;
            if (r.top < lt_.uninst_body.top || r.bottom > lt_.uninst_body.bottom)
                return true;
            uninst_selected_ = static_cast<int>(program_view_[static_cast<size_t>(i)]);
            uninst_show_leftovers_ = false;
            uninst_status_.clear();
            return true;
        }
        return true;
    }

    if (uninst_show_leftovers_) {
        if (rect_contains(lt_.uninst_btn_back, pt)) {
            if (uninst_task_stage_ == 0)
                uninstall_back_to_details();
            return true;
        }
        if (rect_contains(lt_.uninst_btn_remove, pt)) {
            uninstall_remove_selected_leftovers();
            return true;
        }
        const RECT dc = lt_.uninst_detail;
        RECT list{ dc.left + s(8), dc.top + s(14) + s(24) + s(24), dc.right - s(8), lt_.uninst_btn_back.top - s(30) };
        if (rect_contains(list, pt)) {
            int item_h = s(26);
            int row = (pt.y - (list.top + s(2)) + leftover_scroll_) / item_h;
            int ry = list.top + s(2) + row * item_h - leftover_scroll_;
            if (row >= 0 && row < static_cast<int>(leftovers_.size()) && pt.x < list.right - s(16) &&
                ry >= list.top && ry + item_h <= list.bottom) {
                leftovers_[static_cast<size_t>(row)].selected = !leftovers_[static_cast<size_t>(row)].selected;
                return true;
            }
        }
        return false;
    }

    if (rect_contains(lt_.uninst_btn_leftovers, pt)) {
        uninstall_scan_leftovers_selected();
        return true;
    }
    if (rect_contains(lt_.uninst_btn_uninstall, pt)) {
        uninstall_start_selected();
        return true;
    }
    return false;
}

bool MainWindow::mouse_uninstall_move(POINT pt)
{
    (void)pt;
    return false;
}

bool MainWindow::wheel_uninstall(int delta, POINT pt)
{
    int lines = delta / WHEEL_DELTA;
    if (lines == 0)
        return false;
    if (rect_contains(lt_.uninst_body, pt)) {
        int total_h = static_cast<int>(program_view_.size()) * s(30) + s(8);
        int view_h = std::max(1, static_cast<int>(lt_.uninst_body.bottom - lt_.uninst_body.top));
        int max_off = std::max(0, total_h - view_h);
        uninst_scroll_ = std::max(0, std::min(uninst_scroll_ - lines * s(30) * 3, max_off));
        return true;
    }
    if (uninst_show_leftovers_ && rect_contains(lt_.uninst_detail, pt)) {
        int total_h = static_cast<int>(leftovers_.size()) * s(26) + s(6);
        int view_h = std::max(1, static_cast<int>(lt_.uninst_btn_back.top - s(30) - (lt_.uninst_detail.top + s(62))));
        int max_off = std::max(0, total_h - view_h);
        leftover_scroll_ = std::max(0, std::min(leftover_scroll_ - lines * s(26) * 3, max_off));
        return true;
    }
    return false;
}

bool MainWindow::key_uninstall_down(UINT vk, bool ctrl, bool shift)
{
    (void)ctrl;
    (void)shift;
    if (uninst_show_leftovers_ || program_view_.empty())
        return false;
    if (vk != VK_DOWN && vk != VK_UP)
        return false;
    int cur_view = -1;
    for (int i = 0; i < static_cast<int>(program_view_.size()); ++i) {
        if (static_cast<int>(program_view_[static_cast<size_t>(i)]) == uninst_selected_) {
            cur_view = i;
            break;
        }
    }
    int next = cur_view < 0 ? 0 : std::max(0, std::min(cur_view + (vk == VK_DOWN ? 1 : -1), static_cast<int>(program_view_.size()) - 1));
    uninst_selected_ = static_cast<int>(program_view_[static_cast<size_t>(next)]);
    int row_top = next * s(30);
    int view_h = std::max(1, static_cast<int>(lt_.uninst_body.bottom - lt_.uninst_body.top));
    if (row_top < uninst_scroll_)
        uninst_scroll_ = row_top;
    else if (row_top + s(30) > uninst_scroll_ + view_h)
        uninst_scroll_ = row_top + s(30) - view_h;
    uninst_scroll_ = std::max(0, uninst_scroll_);
    return true;
}
