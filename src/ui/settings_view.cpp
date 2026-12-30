#include "main_window.h"

#include <algorithm>
#include <commdlg.h>
#include <thread>

#include "../app_version.h"
#include "../core/session_guard.h"
#include "../platform/shell_integration.h"
#include "../platform/startup.h"
#include "../platform/storage.h"
#include "../platform/update.h"
#include "../platform/util.h"

void MainWindow::settings_toggle_option(int which)
{
    AppSettings& st = model_.settings;
    switch (which) {
    case 0: // Session Guard
        if (st.session_guard) {
            int r = dialog_message(hwnd_, theme_, dpi_, L"Turn off Session Guard",
                                   L"With Session Guard off, sign-in rules (cookies, local storage, saved logins) can be "
                                   L"checked and cleaned without a warning.\n\nSchedules still never include them.\n\n"
                                   L"Turn off Session Guard?",
                                   { L"Turn off Session Guard", L"Cancel" }, 0);
            if (r != 0)
                return;
            st.session_guard = false;
            set_status(L"Session Guard is off. Sign-in rules still start unchecked.");
        } else {
            st.session_guard = true;
            // Re-enabling the guard unchecks any session rule that was enabled.
            std::vector<std::wstring> kept;
            for (const std::wstring& id : st.enabled_rule_ids) {
                const Rule* rule = model_.find_rule(id);
                if (rule && rule->risk == RiskClass::Session)
                    continue;
                kept.push_back(id);
            }
            st.enabled_rule_ids.swap(kept);
            refresh_enabled_set();
            set_status(L"Session Guard is on. Sign-in rules are unchecked and never scheduled.");
        }
        break;
    case 1:
        st.recycle_user_data = !st.recycle_user_data;
        break;
    case 2:
        st.keep_registry_backups = !st.keep_registry_backups;
        break;
    case 3:
        st.show_undetected = !st.show_undetected;
        rebuild_clean_lists();
        break;
    case 4:
        st.tray_on_close = !st.tray_on_close;
        break;
    case 5: {
        if (lc_dev_mode()) {
            set_status(L"Disabled in DEV mode.");
            break;
        }
        bool target = !st.autostart;
        std::wstring err;
        if (startup_self_set_enabled(target, err)) {
            st.autostart = target;
            set_status(target ? L"LightCleaner will start with Windows." : L"LightCleaner will not start with Windows.");
        } else {
            set_status(L"Could not update the startup entry: " + err);
        }
        break;
    }
    case 6: {
        if (lc_dev_mode()) {
            set_status(L"Disabled in DEV mode.");
            break;
        }
        if (desktop_shortcut_exists()) {
            set_status(remove_desktop_shortcut() ? L"Desktop shortcut removed."
                                                 : L"Could not remove the desktop shortcut.");
        } else {
            set_status(create_desktop_shortcut() ? L"Desktop shortcut created."
                                                 : L"Could not create the desktop shortcut.");
        }
        break;
    }
    case 8: {
        if (lc_dev_mode()) {
            set_status(L"Disabled in DEV mode.");
            break;
        }
        if (start_menu_shortcut_exists()) {
            set_status(remove_start_menu_shortcut() ? L"Start Menu shortcut removed."
                                                    : L"Could not remove the Start Menu shortcut.");
        } else {
            set_status(create_start_menu_shortcut() ? L"Start Menu shortcut created."
                                                    : L"Could not create the Start Menu shortcut.");
        }
        break;
    }
    case 7:
        st.suppress_alerts = !st.suppress_alerts;
        set_status(st.suppress_alerts ? L"Alert popups are suppressed."
                                      : L"Alert popups are shown.");
        break;
    default:
        break;
    }
    persist_settings();
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void MainWindow::settings_update_action()
{
    if (update_state_ == UpdateUiState::Checking || update_state_ == UpdateUiState::Downloading ||
        update_state_ == UpdateUiState::Installing)
        return;
    if (lc_dev_mode()) {
        update_state_ = UpdateUiState::Error;
        update_status_ = L"Updates are disabled in DEV mode.";
        InvalidateRect(hwnd_, nullptr, FALSE);
        return;
    }
    if (update_state_ == UpdateUiState::Available && update_info_.ok)
        settings_start_update_install();
    else
        settings_start_update_check();
}

void MainWindow::settings_start_update_check()
{
    update_state_ = UpdateUiState::Checking;
    update_status_ = L"Checking GitHub for the latest release...";
    InvalidateRect(hwnd_, nullptr, FALSE);
    HWND hwnd = hwnd_;
    std::thread([hwnd]() {
        auto* msg = new UpdateMessage();
        msg->kind = 1;
        UpdateCheckResult info;
        msg->ok = update_check_latest(LIGHTCLEANER_VERSION_WIDE, info);
        msg->info = info;
        if (!msg->ok)
            msg->error = info.error;
        if (!PostMessageW(hwnd, MainWindow::WM_APP_UPDATE, 1, reinterpret_cast<LPARAM>(msg)))
            delete msg;
    }).detach();
}

void MainWindow::settings_start_update_install()
{
    if (!update_info_.ok || !update_info_.update_available)
        return;
    update_state_ = UpdateUiState::Downloading;
    update_status_ = L"Downloading and verifying the update...";
    InvalidateRect(hwnd_, nullptr, FALSE);
    HWND hwnd = hwnd_;
    const UpdateCheckResult info = update_info_;
    std::thread([hwnd, info]() {
        auto* msg = new UpdateMessage();
        msg->kind = 2;
        std::wstring setup_path;
        std::wstring error;
        if (!update_download_verified(info, setup_path, error)) {
            msg->ok = false;
            msg->error = error;
        } else if (!update_launch_installer(setup_path, error)) {
            msg->ok = false;
            msg->error = error;
        } else {
            msg->ok = true;
            msg->installing = true;
        }
        if (!PostMessageW(hwnd, MainWindow::WM_APP_UPDATE, 2, reinterpret_cast<LPARAM>(msg)))
            delete msg;
    }).detach();
}

void MainWindow::settings_on_update_message(std::unique_ptr<UpdateMessage> msg)
{
    if (!msg)
        return;
    if (msg->kind == 1) {
        if (!msg->ok) {
            update_state_ = UpdateUiState::Error;
            update_status_ = msg->error.empty() ? L"Could not check for updates." : msg->error;
        } else if (!msg->info.update_available) {
            update_state_ = UpdateUiState::UpToDate;
            update_info_ = UpdateCheckResult{};
            update_status_ = L"LightCleaner v" LIGHTCLEANER_VERSION_WIDE L" is up to date.";
        } else {
            update_state_ = UpdateUiState::Available;
            update_info_ = msg->info;
            update_status_ = L"Version " + msg->info.latest_version + L" is available.";
        }
    } else {
        if (!msg->ok) {
            update_state_ = UpdateUiState::Error;
            update_status_ = msg->error.empty() ? L"Could not install the update." : msg->error;
        } else {
            update_state_ = UpdateUiState::Installing;
            update_status_ = L"Update verified. Installing; LightCleaner will restart.";
        }
    }
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void MainWindow::settings_import_rules(bool winapp3)
{
    wchar_t file[1024] = L"";
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = hwnd_;
    ofn.lpstrFilter = L"INI rule files (*.ini)\0*.ini\0All files (*.*)\0*.*\0";
    ofn.lpstrFile = file;
    ofn.nMaxFile = static_cast<DWORD>(std::size(file));
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    ofn.lpstrTitle = winapp3 ? L"Import Winapp3.ini (aggressive rules)" : L"Import custom rules";
    if (!GetOpenFileNameW(&ofn))
        return;
    if (winapp3) {
        int r = dialog_message(hwnd_, theme_, dpi_, L"Import Winapp3.ini",
                               L"Winapp3.ini contains aggressive, power-user rules. Imported entries are always "
                               L"treated as Aggressive, stay unchecked, are hidden unless 'Show undetected' is on and "
                               L"require confirmation to enable in Expert mode.\n\nImport it?",
                               { L"Import Winapp3.ini", L"Cancel" }, 0);
        if (r != 0)
            return;
    }
    std::wstring text;
    if (!read_text_file(file, text) || text.empty()) {
        set_status(L"Could not read the selected file.");
        return;
    }
    const std::wstring target = winapp3 ? winapp3_path() : custom_rules_path();
    if (!write_text_file_atomic(target, text)) {
        set_status(L"Could not write " + target);
        return;
    }
    model_.reload_rules();
    refresh_enabled_set();
    rebuild_clean_lists();
    persist_settings();
    relayout();
    if (winapp3)
        set_status(L"Winapp3.ini imported: " + std::to_wstring(model_.sources.winapp3_entries) +
                   L" aggressive rule(s). Enable 'Show undetected' and use Expert mode to review them.");
    else
        set_status(L"Custom rules imported: " + std::to_wstring(model_.sources.custom_entries) + L" rule(s) loaded.");
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void MainWindow::settings_open_link(const wchar_t* url)
{
    std::wstring error;
    if (!open_external_url(url, error))
        set_status(error.empty() ? L"Could not open the link." : error);
}

void MainWindow::settings_open_rules_folder()
{
    std::wstring path = custom_rules_path();
    size_t slash = path.find_last_of(L'\\');
    std::wstring dir = slash == std::wstring::npos ? path : path.substr(0, slash);
    ensure_directory(dir);
    ShellExecuteW(hwnd_, L"open", L"explorer.exe", (L"\"" + dir + L"\"").c_str(), nullptr, SW_SHOWNORMAL);
}

void MainWindow::paint_settings(Canvas& c)
{
    const RECT view = lt_.set_card;
    const AppSettings& st = model_.settings;
    const int head_h = s(36);
    const int row_h = s(56);
    const int pad_x = s(16);
    c.set_clip(view.left, view.top, view.right, view.bottom);

    // Cards paint their full content; the viewport clip above keeps partially
    // visible cards clipped at the scroll edges instead of rendering blank
    // chunks or bleeding into the header/footer.
    auto begin_card = [&](RECT card, const wchar_t* header) -> bool {
        if (card.bottom <= view.top || card.top >= view.bottom)
            return false;
        c.boxed(card.left, card.top, card.right, card.bottom, s(8), theme_.card, theme_.border);
        c.text(fonts_.section, header,
               RECT{ card.left + pad_x, card.top + s(10), card.right - pad_x, card.top + s(28) },
               DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, theme_.text2);
        return true;
    };

    auto option_row = [&](RECT card, RECT box, const wchar_t* title, const wchar_t* desc, bool checked,
                          bool checked_is_tri = false) {
        const int row_top = box.top - s(18);
        RECT row{ card.left + s(2), row_top, card.right - s(2), row_top + row_h };
        const bool hover = rect_contains(row, mouse_);
        if (hover)
            c.round_fill(row.left, row.top + s(1), row.right, row.bottom - s(1), s(6), style_hover_card(theme_));
        paint_toggle(c, box, checked ? 1 : (checked_is_tri ? 2 : 0), hover, hover && mouse_pressed_, false);
        const int text_l = card.left + pad_x;
        const int text_r = box.left - s(12);
        c.text(fonts_.body_strong, title,
               RECT{ text_l, row_top + s(9), text_r, row_top + s(29) },
               DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, theme_.text);
        c.text(fonts_.small, desc,
               RECT{ text_l, row_top + s(28), text_r, row_top + s(47) },
               DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, theme_.text2);
    };

    auto row_divider = [&](RECT card, RECT box) {
        const int row_top = box.top - s(18);
        const int y = row_top + row_h;
        if (y < card.bottom - s(8))
            c.fill_rect(card.left + pad_x, y - 1, card.right - pad_x, y, blend_color(theme_.card, theme_.border, 0.75));
    };

    // ---- Safety & privacy -------------------------------------------------
    if (begin_card(lt_.set_card_safety, L"PRIVACY & SAFETY")) {
        option_row(lt_.set_card_safety, lt_.set_session_guard, L"Session Guard",
                   L"Confirm before enabling sign-in rules and never include them in schedules.", st.session_guard);
        row_divider(lt_.set_card_safety, lt_.set_session_guard);
        option_row(lt_.set_card_safety, lt_.set_recycle, L"Recycle Bin for user data",
                   L"Privacy and aggressive file deletions go to the Recycle Bin instead of being deleted permanently.",
                   st.recycle_user_data);
        row_divider(lt_.set_card_safety, lt_.set_recycle);
        option_row(lt_.set_card_safety, lt_.set_backups, L"Registry backups",
                   L"Export a .reg backup before every registry key or value delete.", st.keep_registry_backups);
        row_divider(lt_.set_card_safety, lt_.set_backups);
        option_row(lt_.set_card_safety, lt_.set_suppress_alerts, L"Suppress alert popups",
                   L"Apply levels, select-all and aggressive/session rules without confirmation dialogs.",
                   st.suppress_alerts);
    }

    // ---- Cleaning rules ---------------------------------------------------
    if (begin_card(lt_.set_card_cleaning, L"CLEANING RULES")) {
        option_row(lt_.set_card_cleaning, lt_.set_show_undetected, L"Show undetected Winapp2.ini entries",
                   L"Expert mode only. Entries that do not match this PC stay hidden by default.", st.show_undetected);
        row_divider(lt_.set_card_cleaning, lt_.set_show_undetected);
        const int row_top = lt_.set_card_cleaning.top + head_h + row_h;
        RECT row{ lt_.set_card_cleaning.left + s(2), row_top, lt_.set_card_cleaning.right - s(2), row_top + row_h };
        const bool hover = rect_contains(row, mouse_);
        if (hover)
            c.round_fill(row.left, row.top + s(1), row.right, row.bottom - s(1), s(6), style_hover_card(theme_));
        c.text(fonts_.body_strong, L"Log & backup retention",
               RECT{ lt_.set_card_cleaning.left + pad_x, row_top + s(9), lt_.set_log_minus.left - s(12), row_top + s(29) },
               DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, theme_.text);
        c.text(fonts_.small, L"Days of CSV clean logs and registry backups to keep (0 = keep all).",
               RECT{ lt_.set_card_cleaning.left + pad_x, row_top + s(28), lt_.set_log_minus.left - s(12), row_top + s(47) },
               DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, theme_.text2);
        paint_stepper(c, lt_.set_log_minus, lt_.set_log_val, lt_.set_log_plus, std::to_wstring(st.log_keep_days), mouse_);
        c.text(fonts_.small, L"days", RECT{ lt_.set_log_plus.right + s(8), lt_.set_log_plus.top, lt_.set_card_cleaning.right - pad_x, lt_.set_log_plus.bottom },
               DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, theme_.text2);
    }

    // ---- Application ------------------------------------------------------
    if (begin_card(lt_.set_card_apps, L"APPLICATION")) {
        option_row(lt_.set_card_apps, lt_.set_tray, L"Close to tray",
                   L"Closing the window keeps LightCleaner running in the notification area.", st.tray_on_close);
        row_divider(lt_.set_card_apps, lt_.set_tray);
        option_row(lt_.set_card_apps, lt_.set_autostart, L"Start with Windows",
                   L"Launch LightCleaner minimized in the tray at sign-in.", st.autostart);
        row_divider(lt_.set_card_apps, lt_.set_autostart);
        option_row(lt_.set_card_apps, lt_.set_shortcut_desktop, L"Desktop shortcut",
                   L"Create a desktop shortcut for the current user (kept up to date on updates).",
                   desktop_shortcut_exists());
        row_divider(lt_.set_card_apps, lt_.set_shortcut_desktop);
        option_row(lt_.set_card_apps, lt_.set_shortcut_startmenu, L"Start Menu shortcut",
                   L"Create a Start Menu shortcut for the current user (kept up to date on updates).",
                   start_menu_shortcut_exists());
    }

    // ---- Rule database ----------------------------------------------------
    if (begin_card(lt_.set_card_db, L"RULE DATABASE")) {
        paint_btn(c, lt_.set_import_custom, L"Import custom rules...", ButtonKind::Neutral,
                  rect_contains(lt_.set_import_custom, mouse_));
        paint_btn(c, lt_.set_import_winapp3, L"Import Winapp3.ini...", ButtonKind::Neutral,
                  rect_contains(lt_.set_import_winapp3, mouse_));
        paint_btn(c, lt_.set_open_rules, L"Open rules folder", ButtonKind::Neutral,
                  rect_contains(lt_.set_open_rules, mouse_));

        const int label_x0 = lt_.set_card_db.left + pad_x;
        const int label_x1 = label_x0 + s(164);
        const int val_x0 = label_x1 + s(10);
        const int val_x1 = lt_.set_card_db.right - pad_x;
        int y = lt_.set_card_db.top + head_h + s(46);
        auto info_row = [&](const wchar_t* label, const std::wstring& value) {
            c.text(fonts_.small_strong, label, RECT{ label_x0, y, label_x1, y + s(30) },
                   DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, theme_.text2);
            c.text(fonts_.small, value, RECT{ val_x0, y, val_x1, y + s(30) },
                   DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, theme_.text);
            y += s(34);
        };
        const std::wstring bundled =
            L"version " + (model_.meta.winapp2_version.empty() ? std::wstring(L"?") : model_.meta.winapp2_version) +
            L" \u00B7 " + std::to_wstring(model_.meta.winapp2_entries) + L" entries \u00B7 " +
            std::to_wstring(model_.meta.detected_count) + L" detected on this PC \u00B7 " +
            std::to_wstring(model_.meta.builtin_entries) + L" built-in rules";
        info_row(L"Bundled Winapp2.ini", bundled);
        const std::wstring custom =
            model_.sources.custom_loaded
                ? std::to_wstring(model_.sources.custom_entries) + L" rule(s) loaded from " + model_.sources.custom_path
                : L"None \u2014 import a Winapp2-syntax .ini to add your own entries";
        info_row(L"Custom rules", custom);
        const std::wstring w3 =
            model_.sources.winapp3_loaded
                ? std::to_wstring(model_.sources.winapp3_entries) +
                      L" aggressive rule(s) imported (Expert mode + confirmation only)"
                : L"Not imported (aggressive power-user rules stay out of the app)";
        info_row(L"Winapp3.ini", w3);
    }

    // ---- Updates ----------------------------------------------------------
    if (begin_card(lt_.set_card_update, L"UPDATES")) {
        const RECT card = lt_.set_card_update;
        const int tx = card.left + pad_x;
        const int tx1 = std::max(tx + s(40), static_cast<int>(lt_.set_update_btn.left) - s(12));
        const int ty = card.top + head_h;
        c.text(fonts_.body_strong, L"LightCleaner updates",
               RECT{ tx, ty + s(8), tx1, ty + s(28) },
               DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, theme_.text);
        const std::wstring default_status =
            L"Current version v" LIGHTCLEANER_VERSION_WIDE L". Check GitHub for the latest release.";
        const std::wstring& desc = update_status_.empty() ? default_status : update_status_;
        c.text(fonts_.small, desc, RECT{ tx, ty + s(27), tx1, ty + s(47) },
               DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX,
               update_state_ == UpdateUiState::Error ? theme_.bad : theme_.text2);

        std::wstring btn_label = L"Check for updates";
        bool busy = false;
        switch (update_state_) {
        case UpdateUiState::Checking:
            btn_label = L"Checking...";
            busy = true;
            break;
        case UpdateUiState::Downloading:
            btn_label = L"Downloading...";
            busy = true;
            break;
        case UpdateUiState::Installing:
            btn_label = L"Installing...";
            busy = true;
            break;
        case UpdateUiState::Available:
            btn_label = L"Download & install";
            break;
        default:
            break;
        }
        paint_btn(c, lt_.set_update_btn, btn_label, ButtonKind::Accent,
                  rect_contains(lt_.set_update_btn, mouse_), busy);
    }

    // ---- About & credits --------------------------------------------------
    if (begin_card(lt_.set_card_about, L"ABOUT")) {
        const RECT card = lt_.set_card_about;
        const int tx = card.left + pad_x;
        const int tx1 = card.right - pad_x;
        const int ty = card.top + head_h;
        c.text(fonts_.body_strong, L"LightCleaner v" LIGHTCLEANER_VERSION_WIDE,
               RECT{ tx, ty, tx1, ty + s(22) }, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, theme_.text);
        c.text(fonts_.small, L"Safe, fast Windows cleaner, scheduler, startup manager and uninstaller. No telemetry.",
               RECT{ tx, ty + s(22), tx1, ty + s(40) },
               DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, theme_.text2);
        c.text(fonts_.small_strong, L"Created by Daniel Khadour",
               RECT{ tx, ty + s(44), tx1, ty + s(62) },
               DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, theme_.accent);
        c.text(fonts_.small,
               L"LightCleaner is MIT licensed. Winapp2.ini snapshot from MoscaDotTo/Winapp2 (CC-BY-SA-4.0).",
               RECT{ tx, ty + s(70), tx1, ty + s(86) },
               DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, theme_.text2);
        paint_btn(c, lt_.set_repo_link, kAboutRepoLabel, ButtonKind::Neutral,
                  rect_contains(lt_.set_repo_link, mouse_));
    }

    // ---- Scrollbar --------------------------------------------------------
    c.clear_clip();
    const int view_h = std::max(1, static_cast<int>(view.bottom - view.top));
    if (lt_.settings_content_h > view_h) {
        const bool hover = rect_contains(RECT{ view.right - s(20), view.top, view.right, view.bottom }, mouse_);
        draw_scrollbar(c, lt_.set_scroll, lt_.settings_content_h, view_h, settings_scroll_, hover, false, theme_);
    }
}

bool MainWindow::mouse_settings_down(POINT pt)
{
    focus_ = FocusNone;
    // Scrollbar gutter.
    if (rect_contains(RECT{ lt_.set_card.right - s(20), lt_.set_card.top, lt_.set_card.right, lt_.set_card.bottom }, pt)) {
        const int view_h = std::max(1, static_cast<int>(lt_.set_card.bottom - lt_.set_card.top));
        if (lt_.settings_content_h > view_h) {
            settings_scroll_ = scrollbar_offset_from_point(lt_.set_scroll, pt, lt_.settings_content_h, view_h, settings_scroll_);
            relayout();
            InvalidateRect(hwnd_, nullptr, FALSE);
        }
        return true;
    }
    // Hits mirror paint visibility: the viewport clips partial cards, so a
    // point outside the viewport must never hit scrolled-out rows/buttons.
    const RECT view = lt_.set_card;
    if (!rect_contains(view, pt))
        return false;
    auto card_visible = [&](RECT card) {
        return card.bottom > view.top && card.top < view.bottom;
    };
    // Option rows: any click inside the row toggles its checkbox.
    auto hit_row = [&](RECT card, RECT box) {
        if (!card_visible(card))
            return false;
        RECT row{ card.left + s(2), box.top - s(18), card.right - s(2), box.top - s(18) + s(56) };
        return rect_contains(row, pt);
    };
    if (hit_row(lt_.set_card_safety, lt_.set_session_guard)) {
        settings_toggle_option(0);
        return true;
    }
    if (hit_row(lt_.set_card_safety, lt_.set_recycle)) {
        settings_toggle_option(1);
        return true;
    }
    if (hit_row(lt_.set_card_safety, lt_.set_backups)) {
        settings_toggle_option(2);
        return true;
    }
    if (hit_row(lt_.set_card_safety, lt_.set_suppress_alerts)) {
        settings_toggle_option(7);
        return true;
    }
    if (hit_row(lt_.set_card_cleaning, lt_.set_show_undetected)) {
        settings_toggle_option(3);
        return true;
    }
    if (hit_row(lt_.set_card_apps, lt_.set_tray)) {
        settings_toggle_option(4);
        return true;
    }
    if (hit_row(lt_.set_card_apps, lt_.set_autostart)) {
        settings_toggle_option(5);
        return true;
    }
    if (hit_row(lt_.set_card_apps, lt_.set_shortcut_desktop)) {
        settings_toggle_option(6);
        return true;
    }
    if (hit_row(lt_.set_card_apps, lt_.set_shortcut_startmenu)) {
        settings_toggle_option(8);
        return true;
    }
    if (card_visible(lt_.set_card_cleaning) && rect_contains(lt_.set_log_minus, pt)) {
        model_.settings.log_keep_days = std::max(0, model_.settings.log_keep_days - 5);
        persist_settings();
        InvalidateRect(hwnd_, nullptr, FALSE);
        return true;
    }
    if (card_visible(lt_.set_card_cleaning) && rect_contains(lt_.set_log_plus, pt)) {
        model_.settings.log_keep_days = std::min(365, model_.settings.log_keep_days + 5);
        persist_settings();
        InvalidateRect(hwnd_, nullptr, FALSE);
        return true;
    }
    if (card_visible(lt_.set_card_db) && rect_contains(lt_.set_import_custom, pt)) {
        settings_import_rules(false);
        return true;
    }
    if (card_visible(lt_.set_card_db) && rect_contains(lt_.set_import_winapp3, pt)) {
        settings_import_rules(true);
        return true;
    }
    if (card_visible(lt_.set_card_db) && rect_contains(lt_.set_open_rules, pt)) {
        settings_open_rules_folder();
        return true;
    }
    if (card_visible(lt_.set_card_update) && rect_contains(lt_.set_update_btn, pt)) {
        settings_update_action();
        return true;
    }
    if (card_visible(lt_.set_card_about) && rect_contains(lt_.set_repo_link, pt)) {
        settings_open_link(L"https://github.com/LightSuite/LightCleaner");
        return true;
    }
    return false;
}

bool MainWindow::mouse_settings_move(POINT pt)
{
    (void)pt;
    return false;
}

bool MainWindow::wheel_settings(int delta, POINT pt)
{
    const int lines = delta / WHEEL_DELTA;
    if (lines == 0 || !rect_contains(lt_.set_card, pt))
        return false;
    settings_scroll_ -= lines * s(72);
    relayout();
    return true;
}
