#include "main_window.h"

#include <algorithm>
#include <commdlg.h>

#include "../app_version.h"
#include "../core/session_guard.h"
#include "../platform/startup.h"
#include "../platform/storage.h"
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
    default:
        break;
    }
    persist_settings();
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
    const RECT card = lt_.set_card;
    c.boxed(card.left, card.top, card.right, card.bottom, s(8), theme_.card, theme_.border);
    const AppSettings& st = model_.settings;

    paint_check_row(c, RECT{ lt_.set_session_guard.left, lt_.set_session_guard.top - s(3), card.right - s(24), lt_.set_session_guard.bottom + s(3) },
                    lt_.set_session_guard, L"Session Guard \u2014 confirm before enabling sign-in rules; never scheduled", st.session_guard);
    paint_check_row(c, RECT{ lt_.set_recycle.left, lt_.set_recycle.top - s(3), card.right - s(24), lt_.set_recycle.bottom + s(3) },
                    lt_.set_recycle, L"Move user data deletions (privacy and aggressive rules) to the Recycle Bin", st.recycle_user_data);
    paint_check_row(c, RECT{ lt_.set_backups.left, lt_.set_backups.top - s(3), card.right - s(24), lt_.set_backups.bottom + s(3) },
                    lt_.set_backups, L"Keep registry backups (.reg export before every registry key delete)", st.keep_registry_backups);
    paint_check_row(c, RECT{ lt_.set_show_undetected.left, lt_.set_show_undetected.top - s(3), card.right - s(24), lt_.set_show_undetected.bottom + s(3) },
                    lt_.set_show_undetected, L"Show undetected Winapp2.ini entries in Expert mode", st.show_undetected);
    paint_check_row(c, RECT{ lt_.set_tray.left, lt_.set_tray.top - s(3), card.right - s(24), lt_.set_tray.bottom + s(3) },
                    lt_.set_tray, L"Close to tray instead of quitting", st.tray_on_close);
    paint_check_row(c, RECT{ lt_.set_autostart.left, lt_.set_autostart.top - s(3), card.right - s(24), lt_.set_autostart.bottom + s(3) },
                    lt_.set_autostart, L"Start LightCleaner with Windows (starts minimized in the tray)", st.autostart);

    paint_stepper(c, lt_.set_log_minus, lt_.set_log_val, lt_.set_log_plus, std::to_wstring(st.log_keep_days), mouse_);
    c.text(fonts_.small, L"days of clean logs and registry backups kept (0 = keep all)",
           RECT{ lt_.set_log_plus.right + s(12), lt_.set_log_minus.top, card.right - s(24), lt_.set_log_minus.bottom },
           DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, theme_.text2);

    c.text(fonts_.section, L"RULE DATABASE",
           RECT{ lt_.set_import_custom.left, lt_.set_import_custom.top - s(18), card.right - s(24), lt_.set_import_custom.top - s(2) },
           DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, theme_.text2);
    paint_btn(c, lt_.set_import_custom, L"Import custom rules...", ButtonKind::Neutral,
              rect_contains(lt_.set_import_custom, mouse_));
    paint_btn(c, lt_.set_import_winapp3, L"Import Winapp3.ini...", ButtonKind::Neutral,
              rect_contains(lt_.set_import_winapp3, mouse_));
    paint_btn(c, lt_.set_open_rules, L"Open rules folder", ButtonKind::Neutral,
              rect_contains(lt_.set_open_rules, mouse_));

    int x0 = lt_.set_import_custom.left;
    int x1 = card.right - s(24);
    int y = lt_.set_import_custom.bottom + s(10);
    std::wstring bundled = L"Bundled Winapp2.ini \u00B7 version " +
                           (model_.meta.winapp2_version.empty() ? L"?" : model_.meta.winapp2_version) + L" \u00B7 " +
                           std::to_wstring(model_.meta.winapp2_entries) + L" entries \u00B7 " +
                           std::to_wstring(model_.meta.detected_count) + L" detected on this PC \u00B7 builtin rules: " +
                           std::to_wstring(model_.meta.builtin_entries);
    c.text(fonts_.small, bundled, RECT{ x0, y, x1, y + s(18) },
           DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, theme_.text);
    y += s(20);
    std::wstring custom = model_.sources.custom_loaded
                              ? (L"Custom rules: " + std::to_wstring(model_.sources.custom_entries) + L" loaded from " +
                                 model_.sources.custom_path)
                              : L"Custom rules: none (import a Winapp2-syntax .ini to add your own entries)";
    c.text(fonts_.small, custom, RECT{ x0, y, x1, y + s(18) },
           DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, theme_.text2);
    y += s(20);
    std::wstring w3 = model_.sources.winapp3_loaded
                          ? (L"Winapp3.ini: " + std::to_wstring(model_.sources.winapp3_entries) +
                             L" aggressive rule(s) imported (Expert mode + confirmation only)")
                          : L"Winapp3.ini: not imported (aggressive power-user rules stay out of the app)";
    c.text(fonts_.small, w3, RECT{ x0, y, x1, y + s(18) },
           DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, theme_.text2);

    c.text(fonts_.section, L"ABOUT",
           RECT{ lt_.set_about_link.left, lt_.set_about_link.top - s(20), card.right - s(24), lt_.set_about_link.top - s(4) },
           DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, theme_.text2);
    paint_btn(c, lt_.set_about_link, L"Open Winapp2 project", ButtonKind::Link,
              rect_contains(lt_.set_about_link, mouse_));
    c.text(fonts_.small,
           L"LightCleaner v" LIGHTCLEANER_VERSION_WIDE
           L" \u2014 safe, fast Windows cleaner, scheduler, startup manager and uninstaller. No telemetry.",
           RECT{ x0, lt_.set_about_link.bottom + s(2), x1, lt_.set_about_link.bottom + s(20) },
           DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, theme_.text);
    c.text(fonts_.small,
           L"Winapp2.ini snapshot from github.com/MoscaDotTo/Winapp2, licensed CC-BY-SA-4.0. Loaded as data only.",
           RECT{ x0, lt_.set_about_link.bottom + s(20), x1, lt_.set_about_link.bottom + s(38) },
           DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, theme_.text2);
}

bool MainWindow::mouse_settings_down(POINT pt)
{
    focus_ = FocusNone;
    if (rect_contains(lt_.set_session_guard, pt)) {
        settings_toggle_option(0);
        return true;
    }
    if (rect_contains(lt_.set_recycle, pt)) {
        settings_toggle_option(1);
        return true;
    }
    if (rect_contains(lt_.set_backups, pt)) {
        settings_toggle_option(2);
        return true;
    }
    if (rect_contains(lt_.set_show_undetected, pt)) {
        settings_toggle_option(3);
        return true;
    }
    if (rect_contains(lt_.set_tray, pt)) {
        settings_toggle_option(4);
        return true;
    }
    if (rect_contains(lt_.set_autostart, pt)) {
        settings_toggle_option(5);
        return true;
    }
    if (rect_contains(lt_.set_log_minus, pt)) {
        model_.settings.log_keep_days = std::max(0, model_.settings.log_keep_days - 5);
        persist_settings();
        return true;
    }
    if (rect_contains(lt_.set_log_plus, pt)) {
        model_.settings.log_keep_days = std::min(365, model_.settings.log_keep_days + 5);
        persist_settings();
        return true;
    }
    if (rect_contains(lt_.set_import_custom, pt)) {
        settings_import_rules(false);
        return true;
    }
    if (rect_contains(lt_.set_import_winapp3, pt)) {
        settings_import_rules(true);
        return true;
    }
    if (rect_contains(lt_.set_open_rules, pt)) {
        settings_open_rules_folder();
        return true;
    }
    if (rect_contains(lt_.set_about_link, pt)) {
        ShellExecuteW(hwnd_, L"open", L"https://github.com/MoscaDotTo/Winapp2", nullptr, nullptr, SW_SHOWNORMAL);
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
    (void)delta;
    (void)pt;
    return false;
}
