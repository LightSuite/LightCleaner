#include "main_window.h"

#include <algorithm>

#include "../platform/startup.h"
#include "../platform/storage.h"
#include "../platform/util.h"

void MainWindow::startup_refresh()
{
    std::wstring previous_id = startup_keep_id_;
    if (startup_selected_ >= 0 && startup_selected_ < static_cast<int>(startup_entries_.size()))
        previous_id = startup_entries_[static_cast<size_t>(startup_selected_)].id;
    startup_keep_id_.clear();
    startup_entries_ = enumerate_startup_entries();
    startup_selected_ = -1;
    if (!previous_id.empty()) {
        for (size_t i = 0; i < startup_entries_.size(); ++i) {
            if (startup_entries_[i].id == previous_id) {
                startup_selected_ = static_cast<int>(i);
                break;
            }
        }
    }
    startup_scroll_ = 0;
}

void MainWindow::startup_toggle_selected()
{
    if (lc_dev_mode()) {
        startup_status_ = L"Disabled in DEV mode.";
        return;
    }
    if (startup_selected_ < 0 || startup_selected_ >= static_cast<int>(startup_entries_.size()))
        return;
    StartupEntry entry = startup_entries_[static_cast<size_t>(startup_selected_)];
    std::wstring err;
    if (startup_set_enabled(entry, !entry.enabled, err)) {
        startup_status_ = entry.enabled ? (L"Disabled \"" + entry.name + L"\" for startup.") : (L"Enabled \"" + entry.name + L"\" for startup.");
        startup_refresh();
    } else {
        startup_status_ = L"Could not change the startup state: " + err;
    }
}

void MainWindow::startup_delete_selected()
{
    if (lc_dev_mode()) {
        startup_status_ = L"Disabled in DEV mode.";
        return;
    }
    if (startup_selected_ < 0 || startup_selected_ >= static_cast<int>(startup_entries_.size()))
        return;
    const StartupEntry entry = startup_entries_[static_cast<size_t>(startup_selected_)];
    std::wstring msg = L"Delete this startup entry?\n\n" + entry.name + L"\n" + entry.command;
    if (entry.requires_admin)
        msg += L"\n\nThis item belongs to all users and requires administrator rights.";
    int r = dialog_message(hwnd_, theme_, dpi_, L"Delete startup entry", msg, { L"Delete", L"Cancel" }, 0);
    if (r != 0)
        return;
    std::wstring backup_dir;
    if (model_.settings.keep_registry_backups)
        backup_dir = make_backup_dir(model_.settings.log_keep_days);
    std::wstring err;
    if (startup_delete_entry(entry, backup_dir, err)) {
        startup_status_ = L"Deleted \"" + entry.name + L"\".";
        startup_refresh();
    } else {
        startup_status_ = L"Could not delete the entry: " + err;
    }
}

void MainWindow::startup_open_location()
{
    if (startup_selected_ < 0 || startup_selected_ >= static_cast<int>(startup_entries_.size()))
        return;
    const StartupEntry& entry = startup_entries_[static_cast<size_t>(startup_selected_)];
    std::wstring target = entry.is_folder_item ? entry.file_path : startup_resolve_command_path(entry.command);
    if (target.empty())
        target = entry.file_path;
    if (target.empty() || !file_exists(target)) {
        startup_status_ = L"Could not find the startup program on disk.";
        return;
    }
    std::wstring args = L"/select,\"" + target + L"\"";
    ShellExecuteW(hwnd_, L"open", L"explorer.exe", args.c_str(), nullptr, SW_SHOWNORMAL);
}

void MainWindow::startup_open_registry()
{
    if (startup_selected_ < 0 || startup_selected_ >= static_cast<int>(startup_entries_.size()))
        return;
    const StartupEntry& entry = startup_entries_[static_cast<size_t>(startup_selected_)];
    if (entry.reg_key.empty()) {
        startup_status_ = L"This item is a Startup folder shortcut; use Open file location.";
        return;
    }
    std::wstring args = L"\"" + entry.reg_key + L"\"";
    ShellExecuteW(hwnd_, L"open", L"regedit.exe", args.c_str(), nullptr, SW_SHOWNORMAL);
}

void MainWindow::paint_startup(Canvas& c)
{
    // Header action.
    bool hover_refresh = rect_contains(lt_.btn_primary, mouse_);
    paint_btn(c, lt_.btn_primary, L"Refresh", ButtonKind::Neutral, hover_refresh);

    c.boxed(lt_.startup_card.left, lt_.startup_card.top, lt_.startup_card.right, lt_.startup_card.bottom, s(8),
            theme_.card, theme_.border);
    const RECT body = lt_.startup_body;
    const int card_l = lt_.startup_card.left;
    const int card_w = lt_.startup_card.right - card_l;
    const int col_name = card_l + s(16);
    const int col_loc = col_name + card_w * 30 / 100;
    const int col_status = col_loc + card_w * 22 / 100;
    const int col_cmd = col_status + card_w * 12 / 100;
    const int col_right = lt_.startup_body.right - s(kScrollContentInset);

    RECT head = lt_.startup_head;
    c.text(fonts_.column, L"NAME", RECT{ col_name, head.top, col_loc - s(8), head.bottom },
           DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, theme_.text2);
    c.text(fonts_.column, L"LOCATION", RECT{ col_loc, head.top, col_status - s(8), head.bottom },
           DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, theme_.text2);
    c.text(fonts_.column, L"STATUS", RECT{ col_status, head.top, col_cmd - s(8), head.bottom },
           DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, theme_.text2);
    c.text(fonts_.column, L"COMMAND", RECT{ col_cmd, head.top, col_right, head.bottom },
           DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, theme_.text2);
    c.fill_rect(card_l + s(1), head.bottom - s(1), lt_.startup_card.right - s(1), head.bottom, theme_.border);

    const int row_h = s(32);
    const int n = static_cast<int>(startup_entries_.size());
    const int total_h = n * row_h + s(8);
    const int view_h = std::max(1, static_cast<int>(body.bottom - body.top));
    const int max_scroll = std::max(0, total_h - view_h);
    if (startup_scroll_ > max_scroll)
        startup_scroll_ = max_scroll;

    if (n == 0) {
        paint_empty(c, body, L"No startup items found", L"Nothing is registered to start automatically.");
    }
    for (int i = 0; i < n; ++i) {
        RECT r{ body.left + s(2), body.top + s(2) + i * row_h - startup_scroll_, body.right - s(kScrollContentInset),
                body.top + s(2) + (i + 1) * row_h - startup_scroll_ };
        if (r.bottom <= body.top || r.top >= body.bottom)
            continue;
        if (r.top < body.top || r.bottom > body.bottom)
            continue;
        const StartupEntry& e = startup_entries_[static_cast<size_t>(i)];
        bool hover = rect_contains(r, mouse_);
        if (i == startup_selected_)
            c.round_fill(r.left + s(4), r.top + s(1), r.right - s(4), r.bottom - s(1), s(5), style_selected_card(theme_));
        else if (hover)
            c.round_fill(r.left + s(4), r.top + s(1), r.right - s(4), r.bottom - s(1), s(5), style_hover_fill(theme_));
        COLORREF name_color = e.enabled ? theme_.text : theme_.text2;
        c.text(fonts_.body_strong, e.name, RECT{ col_name, r.top, col_loc - s(8), r.bottom },
               DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, name_color);
        std::wstring loc = e.location + (e.requires_admin ? L" \u00B7 admin" : L"");
        c.text(fonts_.small, loc, RECT{ col_loc, r.top, col_status - s(8), r.bottom },
               DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, theme_.text2);
        if (e.enabled)
            paint_badge(c, col_status + s(58), (r.top + r.bottom) / 2, L"Enabled", theme_.good,
                        blend_color(theme_.card, theme_.good, theme_.dark ? 0.2 : 0.13));
        else
            paint_badge(c, col_status + s(58), (r.top + r.bottom) / 2, L"Disabled", theme_.text2, style_hover_fill(theme_));
        c.text(fonts_.small, ellipsize_middle(c, fonts_.small, e.command, col_right - col_cmd),
               RECT{ col_cmd, r.top, col_right, r.bottom }, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX,
               theme_.text2);
    }
    if (total_h > view_h) {
        bool hover = rect_contains(RECT{ lt_.startup_card.right - s(22), body.top, lt_.startup_card.right, body.bottom }, mouse_);
        draw_scrollbar(c, lt_.startup_scroll, total_h, view_h, startup_scroll_, hover, false, theme_);
    }

    // Details / actions card.
    const RECT dc = lt_.startup_detail;
    c.boxed(dc.left, dc.top, dc.right, dc.bottom, s(8), theme_.card, theme_.border);
    const bool has_sel = startup_selected_ >= 0 && startup_selected_ < n;
    const int text_right = lt_.startup_btn_toggle.left - s(12);
    int y = dc.top + s(10);
    if (has_sel) {
        const StartupEntry& e = startup_entries_[static_cast<size_t>(startup_selected_)];
        c.text(fonts_.body_strong, e.name, RECT{ dc.left + s(16), y, text_right, y + s(20) },
               DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, theme_.text);
        y += s(20);
        c.text(fonts_.small, ellipsize_middle(c, fonts_.small, e.command, text_right - (dc.left + s(16))),
               RECT{ dc.left + s(16), y, text_right, y + s(18) },
               DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, theme_.text2);
        y += s(18);
        std::wstring default_line;
        if (e.requires_admin && !is_user_elevated())
            default_line = L"Requires administrator to enable or disable this machine-wide item.";
        else
            default_line = e.enabled ? L"Starts with Windows." : L"Disabled through StartupApproved.";
        std::wstring line = startup_status_.empty() ? default_line : startup_status_;
        bool is_error = startup_status_.rfind(L"Could not", 0) == 0;
        c.text(fonts_.small_strong, line, RECT{ dc.left + s(16), y, text_right, y + s(18) },
               DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX,
               is_error ? theme_.bad : theme_.accent);
    } else {
        c.text(fonts_.body, startup_status_.empty() ? L"Select a startup item to see its actions." : startup_status_,
               RECT{ dc.left + s(16), y, text_right, y + s(24) },
               DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, theme_.text2);
    }

    const bool sel_admin_blocked = has_sel && startup_entries_[static_cast<size_t>(startup_selected_)].requires_admin &&
                                   !is_user_elevated();
    bool hover_toggle = rect_contains(lt_.startup_btn_toggle, mouse_) && has_sel && !sel_admin_blocked;
    std::wstring toggle_label = L"Disable";
    if (has_sel && !startup_entries_[static_cast<size_t>(startup_selected_)].enabled)
        toggle_label = L"Enable";
    paint_btn(c, lt_.startup_btn_toggle, toggle_label, ButtonKind::Accent, hover_toggle, !has_sel || sel_admin_blocked);
    paint_btn(c, lt_.startup_btn_delete, L"Delete...", ButtonKind::Neutral, rect_contains(lt_.startup_btn_delete, mouse_) && has_sel, !has_sel);
    bool has_file = has_sel && (startup_entries_[static_cast<size_t>(startup_selected_)].is_folder_item ||
                                !startup_entries_[static_cast<size_t>(startup_selected_)].file_path.empty());
    paint_btn(c, lt_.startup_btn_location, L"Open file location", ButtonKind::Neutral,
              rect_contains(lt_.startup_btn_location, mouse_) && has_file, !has_file);
    bool has_reg = has_sel && !startup_entries_[static_cast<size_t>(startup_selected_)].reg_key.empty();
    paint_btn(c, lt_.startup_btn_reg, L"Open registry key", ButtonKind::Neutral,
              rect_contains(lt_.startup_btn_reg, mouse_) && has_reg, !has_reg);
}

bool MainWindow::mouse_startup_down(POINT pt)
{
    if (rect_contains(lt_.btn_primary, pt)) {
        startup_status_.clear();
        startup_refresh();
        return true;
    }
    if (rect_contains(RECT{ lt_.startup_card.right - s(22), lt_.startup_body.top, lt_.startup_card.right, lt_.startup_body.bottom }, pt)) {
        int total_h = static_cast<int>(startup_entries_.size()) * s(32) + s(8);
        int view_h = std::max(1, static_cast<int>(lt_.startup_body.bottom - lt_.startup_body.top));
        if (total_h > view_h) {
            startup_scroll_ = scrollbar_offset_from_point(lt_.startup_scroll, pt, total_h, view_h, startup_scroll_);
            startup_scroll_ = std::max(0, std::min(startup_scroll_, total_h - view_h));
        }
        return true;
    }
    if (rect_contains(lt_.startup_body, pt)) {
        const int row_h = s(32);
        for (int i = 0; i < static_cast<int>(startup_entries_.size()); ++i) {
            RECT r{ lt_.startup_body.left + s(2), lt_.startup_body.top + s(2) + i * row_h - startup_scroll_,
                    lt_.startup_body.right - s(2), lt_.startup_body.top + s(2) + (i + 1) * row_h - startup_scroll_ };
            if (!rect_contains(r, pt))
                continue;
            if (r.top < lt_.startup_body.top || r.bottom > lt_.startup_body.bottom)
                return true;
            startup_selected_ = i;
            startup_status_.clear();
            return true;
        }
        return true;
    }
    if (rect_contains(lt_.startup_btn_toggle, pt)) {
        if (!(startup_selected_ >= 0 && startup_selected_ < static_cast<int>(startup_entries_.size()) &&
              startup_entries_[static_cast<size_t>(startup_selected_)].requires_admin && !is_user_elevated()))
            startup_toggle_selected();
        return true;
    }
    if (rect_contains(lt_.startup_btn_delete, pt)) {
        startup_delete_selected();
        return true;
    }
    // Disabled buttons (no selection / no file / no registry key) never act.
    const bool has_sel = startup_selected_ >= 0 && startup_selected_ < static_cast<int>(startup_entries_.size());
    if (rect_contains(lt_.startup_btn_location, pt)) {
        if (has_sel) {
            const StartupEntry& e = startup_entries_[static_cast<size_t>(startup_selected_)];
            if (e.is_folder_item || !e.file_path.empty())
                startup_open_location();
        }
        return true;
    }
    if (rect_contains(lt_.startup_btn_reg, pt)) {
        if (has_sel && !startup_entries_[static_cast<size_t>(startup_selected_)].reg_key.empty())
            startup_open_registry();
        return true;
    }
    return false;
}

bool MainWindow::mouse_startup_move(POINT pt)
{
    (void)pt;
    return false;
}

bool MainWindow::wheel_startup(int delta, POINT pt)
{
    int lines = delta / WHEEL_DELTA;
    if (lines == 0 || !rect_contains(lt_.startup_card, pt))
        return false;
    int total_h = static_cast<int>(startup_entries_.size()) * s(32) + s(8);
    int view_h = std::max(1, static_cast<int>(lt_.startup_body.bottom - lt_.startup_body.top));
    int max_off = std::max(0, total_h - view_h);
    startup_scroll_ = std::max(0, std::min(startup_scroll_ - lines * s(32) * 3, max_off));
    return true;
}
