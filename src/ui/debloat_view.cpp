#include "main_window.h"

#include <algorithm>
#include <cwchar>

#include "../core/debloat.h"
#include "../platform/debloat.h"
#include "../platform/shell_health.h"
#include "../platform/util.h"

namespace {

std::wstring debloat_restart_suffix(const DebloatTweak& t, bool applied)
{
    if (t.needs_reboot)
        return L" Restart Windows to apply.";
    if (t.needs_sign_out)
        return L" Sign out and back in to apply.";
    if (t.needs_explorer_restart)
        return L" Restart Explorer to apply.";
    (void)applied;
    return L"";
}

int status_at(const std::vector<int>& statuses, size_t i)
{
    return i < statuses.size() ? statuses[i] : 0;
}

} // namespace

void MainWindow::debloat_load_state()
{
    deb_safe_preview_ = false;
    deb_preset_level_ = 0;
    deb_safe_staged_.clear();
    deb_apply_failures_.clear();
    ::debloat_state_load(deb_saved_);
    debloat_refresh();
}

void MainWindow::debloat_refresh()
{
    ::debloat_refresh_states(deb_saved_, deb_status_, deb_available_, deb_at_default_);
}

void MainWindow::debloat_toggle(size_t index)
{
    if (deb_apply_active_)
        return;
    const auto& catalog = debloat_catalog();
    if (index >= catalog.size())
        return;
    const DebloatTweak& t = catalog[index];
    const int st = status_at(deb_status_, index);
    const bool available = index >= deb_available_.size() || deb_available_[index];
    if (st == static_cast<int>(DebloatRowStatus::Unavailable) || !available) {
        set_status(L"Not available on this PC.");
        return;
    }
    if (deb_safe_preview_) {
        const bool standard = deb_preset_level_ == 2;
        const bool candidate =
            (standard || !t.advanced) && !debloat_tweak_has_removal(t) &&
            (st == static_cast<int>(DebloatRowStatus::NotApplied) ||
             st == static_cast<int>(DebloatRowStatus::Drifted));
        if (candidate) {
            auto it = std::find(deb_safe_staged_.begin(), deb_safe_staged_.end(), index);
            if (it == deb_safe_staged_.end())
                deb_safe_staged_.push_back(index);
            else
                deb_safe_staged_.erase(it);
            std::sort(deb_safe_staged_.begin(), deb_safe_staged_.end());
            if (deb_safe_staged_.empty()) {
                deb_safe_preview_ = false;
                deb_preset_level_ = 0;
            }
            set_status(deb_safe_staged_.empty()
                           ? (standard ? std::wstring(L"Standard selection cleared.")
                                       : std::wstring(L"Safe selection cleared."))
                           : std::to_wstring(deb_safe_staged_.size()) +
                                 (standard
                                      ? L" standard tweaks marked. Click Apply Standard to apply them."
                                      : L" safe tweaks marked. Click Apply Safe to apply them."));
            return;
        }
        deb_safe_preview_ = false;
        deb_preset_level_ = 0;
        deb_safe_staged_.clear();
    }
    if (!lc_dev_mode() && (t.requires_admin || debloat_tweak_requires_admin(t)) &&
        !is_user_elevated()) {
        set_status(L"Run LightCleaner as administrator to use this option.");
        return;
    }
    const bool applied =
        st == static_cast<int>(DebloatRowStatus::Applied) ||
        st == static_cast<int>(DebloatRowStatus::Drifted);
    std::wstring err;
    std::wstring message;
    if (applied) {
        if (!find_debloat_saved(deb_saved_, t.id)) {
            const int r = dialog_message(
                hwnd_, theme_, dpi_, L"Revert without saved original",
                L"No saved restore record was found for \"" + t.title +
                    L"\". Reverting will write the catalog defaults instead of a captured "
                    L"original. Continue?",
                { L"Revert to defaults", L"Cancel" }, -1, 1);
            if (r != 0)
                return;
        }
        if (!::debloat_revert(t, deb_saved_, err, true)) {
            set_status(err.empty() ? L"Could not revert the option." : err);
            return;
        }
        message = L"Reverted: " + t.title + debloat_restart_suffix(t, false);
    } else {
        const bool removal = debloat_tweak_has_removal(t);
        if (t.advanced || removal) {
            std::wstring msg = L"\"" + t.title + L"\"\n\n" + t.description;
            if (removal) {
                msg += L"\n\nReinstalling requires internet (winget/Microsoft Store) and installs "
                       L"the latest available version. All other options restore exactly.";
            }
            if (t.needs_reboot)
                msg += L"\n\nRestart Windows after applying.";
            else if (t.needs_sign_out)
                msg += L"\n\nSign out and back in after applying.";
            else if (t.needs_explorer_restart)
                msg += L"\n\nRestart Explorer after applying.";
            msg += L"\n\nApply it?";
            const int r = dialog_message(
                hwnd_, theme_, dpi_,
                removal ? L"Remove preinstalled app?" : L"Apply advanced debloat option?", msg,
                { L"Apply", L"Cancel" }, -1, 0);
            if (r != 0)
                return;
        }
        if (!::debloat_apply(t, deb_saved_, err, true)) {
            set_status(err.empty() ? L"Could not apply the option." : err);
            return;
        }
        message = L"Applied: " + t.title + debloat_restart_suffix(t, true);
    }
    debloat_refresh();
    set_status(message);
}

void MainWindow::debloat_apply_safe()
{
    debloat_preset_action(1);
}

void MainWindow::debloat_apply_standard()
{
    debloat_preset_action(2);
}

void MainWindow::debloat_preset_action(int level)
{
    const auto& catalog = debloat_catalog();
    const int preset = level == 2 ? 2 : 1;
    const wchar_t* preset_name = preset == 2 ? L"standard" : L"safe";
    const wchar_t* apply_name = preset == 2 ? L"Standard" : L"Safe";
    if (deb_safe_preview_ && deb_preset_level_ == preset && !deb_safe_staged_.empty()) {
        if (!lc_dev_mode() && !is_user_elevated()) {
            bool needs_admin = false;
            for (size_t i : deb_safe_staged_) {
                if (i < catalog.size() &&
                    (catalog[i].requires_admin || debloat_tweak_requires_admin(catalog[i])))
                    needs_admin = true;
            }
            if (needs_admin) {
                set_status(std::wstring(L"Run LightCleaner as administrator to apply the ") + preset_name +
                           L" selection.");
                return;
            }
        }
        deb_apply_queue_ = deb_safe_staged_;
        deb_apply_pos_ = 0;
        deb_apply_applied_ = 0;
        deb_apply_failed_ = 0;
        deb_apply_last_error_.clear();
        deb_apply_current_.clear();
        deb_safe_preview_ = false;
        deb_preset_level_ = 0;
        deb_safe_staged_.clear();
        deb_apply_level_ = preset;
        deb_apply_failures_.clear();
        deb_apply_active_ = true;
        set_status(std::wstring(L"Applying ") + preset_name + L" tweaks...", true);
        if (hwnd_)
            SetTimer(hwnd_, 5, 25, nullptr);
        InvalidateRect(hwnd_, nullptr, FALSE);
        return;
    }
    std::vector<size_t> staged;
    for (size_t i = 0; i < catalog.size(); ++i) {
        const DebloatTweak& t = catalog[i];
        if (debloat_tweak_has_removal(t))
            continue;
        if (preset == 1 && t.advanced)
            continue;
        const bool available = i >= deb_available_.size() || deb_available_[i];
        const int st = status_at(deb_status_, i);
        if (!available || st == static_cast<int>(DebloatRowStatus::Applied) ||
            st == static_cast<int>(DebloatRowStatus::Unavailable))
            continue;
        staged.push_back(i);
    }
    if (staged.empty()) {
        deb_safe_preview_ = false;
        deb_preset_level_ = 0;
        deb_safe_staged_.clear();
        set_status(std::wstring(L"The ") + preset_name + L" debloat preset is already applied.");
        return;
    }
    deb_safe_staged_ = std::move(staged);
    deb_safe_preview_ = true;
    deb_preset_level_ = preset;
    set_status(std::to_wstring(deb_safe_staged_.size()) + L" " + preset_name +
               L" tweaks marked. Review the checked rows, then click Apply " + apply_name + L".");
}

void MainWindow::debloat_apply_tick()
{
    if (!deb_apply_active_)
        return;
    const auto& catalog = debloat_catalog();
    auto finish = [&]() {
        if (hwnd_)
            KillTimer(hwnd_, 5);
        deb_apply_active_ = false;
        deb_apply_current_.clear();
        debloat_refresh();
        const int apply_level = deb_apply_level_;
        const std::wstring preset_name = apply_level == 2 ? L"Standard" : L"Safe";
        std::wstring msg;
        if (deb_apply_failed_ == 0) {
            msg = preset_name + L" preset applied: " + std::to_wstring(deb_apply_applied_) +
                  L" tweaks.";
        } else {
            msg = preset_name + L" preset: " + std::to_wstring(deb_apply_applied_) + L" applied, " +
                  std::to_wstring(deb_apply_failed_) + L" failed.";
            if (!deb_apply_failures_.empty()) {
                msg += L" " + deb_apply_failures_[0];
                if (deb_apply_failures_.size() > 1)
                    msg += L" (+" + std::to_wstring(deb_apply_failures_.size() - 1) + L" more)";
            } else if (!deb_apply_last_error_.empty()) {
                msg += L" " + deb_apply_last_error_;
            }
        }
        int unavailable = 0;
        std::wstring first_unavailable;
        for (size_t i = 0; i < catalog.size(); ++i) {
            const DebloatTweak& t = catalog[i];
            if (debloat_tweak_has_removal(t))
                continue;
            if (apply_level == 1 && t.advanced)
                continue;
            const bool available = i >= deb_available_.size() || deb_available_[i];
            if (!available) {
                ++unavailable;
                if (first_unavailable.empty())
                    first_unavailable = t.title;
            }
        }
        if (unavailable > 0) {
            msg += L" " + std::to_wstring(unavailable) + L" unavailable on this PC";
            if (!first_unavailable.empty())
                msg += L" (" + first_unavailable + L")";
            msg += L".";
        }
        set_status(msg, true);
        deb_apply_level_ = 0;
        InvalidateRect(hwnd_, nullptr, FALSE);
    };
    if (deb_apply_pos_ >= deb_apply_queue_.size()) {
        finish();
        return;
    }
    const size_t idx = deb_apply_queue_[deb_apply_pos_++];
    if (idx >= catalog.size()) {
        if (deb_apply_pos_ >= deb_apply_queue_.size())
            finish();
        else if (hwnd_)
            InvalidateRect(hwnd_, nullptr, FALSE);
        return;
    }
    deb_apply_current_ = catalog[idx].title;
    if (hwnd_) {
        InvalidateRect(hwnd_, nullptr, FALSE);
        UpdateWindow(hwnd_);
    }
    std::wstring err;
    if (::debloat_apply(catalog[idx], deb_saved_, err, true)) {
        ++deb_apply_applied_;
        if (idx < deb_status_.size())
            deb_status_[idx] = static_cast<int>(DebloatRowStatus::Applied);
    } else {
        ++deb_apply_failed_;
        if (!err.empty())
            deb_apply_last_error_ = err;
        deb_apply_failures_.push_back(catalog[idx].title +
                                      (err.empty() ? std::wstring() : L": " + err));
    }
    if (deb_apply_pos_ >= deb_apply_queue_.size()) {
        finish();
        return;
    }
    if (hwnd_)
        InvalidateRect(hwnd_, nullptr, FALSE);
}

void MainWindow::debloat_restore_defaults()
{
    if (deb_apply_active_)
        return;
    const std::vector<const DebloatTweak*> targets =
        debloat_restore_defaults_targets(deb_saved_, deb_available_, deb_at_default_);
    const bool has_preview = deb_safe_preview_ || !deb_safe_staged_.empty();
    if (targets.empty() && !has_preview) {
        set_status(L"Debloat settings are already at their defaults.");
        return;
    }
    const int r = dialog_message(
        hwnd_, theme_, dpi_, L"Restore Debloat defaults",
        L"Restore all Debloat rows and selections to their defaults? " +
            std::to_wstring(targets.size()) +
            L" rows will revert to their saved originals (or catalog defaults when no original was "
            L"saved) and any preview selection will be cleared. Apps/OneDrive may need internet to "
            L"reinstall; failures stay recorded for retry.",
        { L"Restore defaults", L"Cancel" }, -1, 1);
    if (r != 0)
        return;
    deb_safe_preview_ = false;
    deb_preset_level_ = 0;
    deb_safe_staged_.clear();
    deb_apply_failures_.clear();
    deb_apply_level_ = 0;
    deb_apply_current_.clear();
    deb_apply_last_error_.clear();
    if (targets.empty()) {
        debloat_refresh();
        set_status(L"Debloat selections cleared; rows are already at their defaults.");
        return;
    }
    if (!lc_dev_mode() && !is_user_elevated()) {
        bool needs_admin = false;
        for (const DebloatTweak* t : targets) {
            if (t->requires_admin || debloat_tweak_requires_admin(*t))
                needs_admin = true;
        }
        if (needs_admin) {
            set_status(L"Run LightCleaner as administrator to restore Debloat defaults.");
            return;
        }
    }
    int reverted = 0;
    int failed = 0;
    std::wstring last_error;
    for (const DebloatTweak* t : targets) {
        std::wstring err;
        if (::debloat_revert(*t, deb_saved_, err, true))
            ++reverted;
        else {
            ++failed;
            if (!err.empty())
                last_error = err;
        }
    }
    debloat_refresh();
    if (failed == 0)
        set_status(L"Restored " + std::to_wstring(reverted) + L" debloat rows to defaults.");
    else
        set_status(L"Restored " + std::to_wstring(reverted) + L"; " + std::to_wstring(failed) +
                   L" failed and stay pending." +
                   (last_error.empty() ? L"" : (L" " + last_error)));
}

void MainWindow::debloat_restart_explorer()
{
    if (deb_apply_active_)
        return;
    const int r = dialog_message(
        hwnd_, theme_, dpi_, L"Restart Explorer",
        L"Restart Explorer? Open Explorer windows and the taskbar will close for a moment.",
        { L"Restart Explorer", L"Cancel" }, -1, 0);
    if (r != 0)
        return;
    std::wstring err;
    if (!shell_restart_explorer(err)) {
        set_status(err.empty() ? L"Could not restart Explorer." : err);
        return;
    }
    set_status(L"Explorer restarted.");
}

void MainWindow::paint_debloat(Canvas& c)
{
    const RECT view = lt_.deb_card;
    const auto& catalog = debloat_catalog();
    const int head_h = s(36);
    const int pad_x = s(18);

    auto paint_rows = [&](RECT card, DebloatCategory category) {
        for (size_t i = 0; i < catalog.size() && i < lt_.deb_row.size(); ++i) {
            const DebloatTweak& t = catalog[i];
            if (t.category != category)
                continue;
            const RECT row = lt_.deb_row[i];
            if (row.top < view.top || row.bottom > view.bottom)
                continue;
            const RECT box = lt_.deb_check[i];
            const bool hover = rect_contains(row, mouse_);
            if (hover)
                c.round_fill(row.left, row.top + s(1), row.right, row.bottom - s(1), s(6),
                             style_hover_card(theme_));
            const int st = status_at(deb_status_, i);
            const bool available = i >= deb_available_.size() || deb_available_[i];
            const bool applied = st == static_cast<int>(DebloatRowStatus::Applied);
            const bool drifted = st == static_cast<int>(DebloatRowStatus::Drifted);
            const bool unavailable = !available || st == static_cast<int>(DebloatRowStatus::Unavailable);
            const bool staged =
                deb_safe_preview_ &&
                std::find(deb_safe_staged_.begin(), deb_safe_staged_.end(), i) != deb_safe_staged_.end();
            paint_check(c, box, applied || staged, false, unavailable, hover);
            const int tx = box.right + s(12);
            int right_limit = card.right - pad_x;
            const int mid_y = row.top + s(21);
            int meta_left = 0;
            const COLORREF neutral_bg = blend_color(theme_.card, theme_.text2, theme_.dark ? 0.16 : 0.08);
            auto meta = [&](const std::wstring& label, COLORREF fg, COLORREF bg) {
                paint_badge(c, right_limit, mid_y, label, fg, bg, &meta_left);
                right_limit = meta_left - s(8);
            };
            if (unavailable) {
                meta(L"Not available", style_disabled(theme_), neutral_bg);
            } else if (drifted) {
                meta(L"Restore pending", theme_.warn,
                     blend_color(theme_.card, theme_.warn, theme_.dark ? 0.16 : 0.09));
            } else {
                if (t.requires_admin || debloat_tweak_requires_admin(t))
                    meta(L"Admin", theme_.text2, neutral_bg);
                if (t.advanced)
                    meta(L"Advanced", theme_.text2, neutral_bg);
                if (staged)
                    meta(L"Will apply", theme_.accent,
                         blend_color(theme_.card, theme_.accent, theme_.dark ? 0.18 : 0.10));
            }
            c.text(fonts_.body_strong, t.title,
                   RECT{ tx, row.top + s(8), std::max(tx + s(40), right_limit), row.top + s(30) },
                   DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX,
                   unavailable ? style_disabled(theme_) : theme_.text);
            c.text(fonts_.small, t.description,
                   RECT{ tx, row.top + s(29), card.right - pad_x, row.top + s(53) },
                   DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX,
                   unavailable ? style_disabled(theme_) : theme_.text2);
            bool has_next = false;
            for (size_t j = i + 1; j < catalog.size(); ++j) {
                if (catalog[j].category == category) {
                    has_next = true;
                    break;
                }
            }
            if (has_next) {
                const int y = row.bottom - 1;
                if (y >= view.top && y < view.bottom)
                    c.fill_rect(card.left + pad_x, y, card.right - pad_x, y + 1,
                                blend_color(theme_.card, theme_.border, 0.75));
            }
        }
    };

    for (int ci = 0; ci < kDebloatCategoryCount && ci < static_cast<int>(lt_.deb_cat_card.size());
         ++ci) {
        const DebloatCategory category = static_cast<DebloatCategory>(ci);
        bool has = false;
        for (const DebloatTweak& t : catalog) {
            if (static_cast<int>(t.category) == ci) {
                has = true;
                break;
            }
        }
        if (!has)
            continue;
        const RECT card = lt_.deb_cat_card[static_cast<size_t>(ci)];
        if (card.bottom <= view.top || card.top >= view.bottom || card.bottom <= card.top)
            continue;
        const RECT clipped{ card.left, std::max(card.top, view.top), card.right,
                            std::min(card.bottom, view.bottom) };
        c.boxed(clipped.left, clipped.top, clipped.right, clipped.bottom, s(8), theme_.card,
                theme_.border);
        if (card.top >= view.top && card.top + head_h <= view.bottom) {
            c.text(fonts_.section, debloat_category_label(category),
                   RECT{ card.left + pad_x, card.top + s(10), card.right - pad_x, card.top + s(28) },
                   DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, theme_.text2);
        }
        paint_rows(card, category);
    }

    const int view_h = std::max(1, static_cast<int>(view.bottom - view.top));
    if (lt_.deb_content_h > view_h) {
        const bool hover = rect_contains(RECT{ view.right - s(20), view.top, view.right, view.bottom }, mouse_);
        draw_scrollbar(c, lt_.deb_scroll, lt_.deb_content_h, view_h, debloat_scroll_, hover,
                       deb_drag_scroll_, theme_);
    }

    // Sticky summary bar.
    const bool restore_disabled =
        debloat_restore_defaults_targets(deb_saved_, deb_available_, deb_at_default_).empty() &&
        !deb_safe_preview_ && deb_safe_staged_.empty();
    const RECT bar = lt_.deb_summary;
    c.boxed(bar.left, bar.top, bar.right, bar.bottom, s(8), theme_.card, theme_.border);
    int safe_total = 0, safe_applied = 0, standard_total = 0, standard_applied = 0, pending = 0;
    int standard_unavailable = 0;
    for (size_t i = 0; i < catalog.size(); ++i) {
        const DebloatTweak& t = catalog[i];
        const bool removal = debloat_tweak_has_removal(t);
        const bool safe = !t.advanced && !removal;
        const bool standard = !removal;
        const bool available = i >= deb_available_.size() || deb_available_[i];
        const int st = status_at(deb_status_, i);
        if (safe) {
            ++safe_total;
            if (st == static_cast<int>(DebloatRowStatus::Applied))
                ++safe_applied;
        }
        if (standard) {
            ++standard_total;
            if (!available)
                ++standard_unavailable;
            else if (st == static_cast<int>(DebloatRowStatus::Applied))
                ++standard_applied;
        }
        if (st == static_cast<int>(DebloatRowStatus::Drifted))
            ++pending;
    }
    if (deb_apply_active_) {
        const size_t total = deb_apply_queue_.size();
        const size_t done = std::min(deb_apply_pos_, total);
        const std::wstring preset_name = deb_apply_level_ == 2 ? L"standard" : L"safe";
        std::wstring summary = L"Applying " + preset_name + L" tweaks " + std::to_wstring(done) +
                               L"/" + std::to_wstring(total);
        if (!deb_apply_current_.empty())
            summary += L" \u00B7 " + deb_apply_current_;
        c.text(fonts_.small_strong, summary,
               RECT{ bar.left + pad_x, bar.top, bar.right - pad_x, bar.bottom - s(10) },
               DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, theme_.text);
        const int px0 = bar.left + pad_x;
        const int px1 = bar.right - pad_x;
        const int py = bar.bottom - s(12);
        c.round_fill(px0, py, px1, py + s(4), s(2),
                     blend_color(theme_.card, theme_.border, 0.7));
        const int fill =
            total > 0
                ? px0 + static_cast<int>((static_cast<long long>(px1 - px0) * done) /
                                         static_cast<long long>(total))
                : px0;
        if (fill > px0)
            c.round_fill(px0, py, fill, py + s(4), s(2), theme_.accent);
        const bool standard_active = deb_apply_level_ == 2;
        paint_btn(c, lt_.deb_btn_safe, standard_active ? L"Check Safe" : L"Applying...",
                  ButtonKind::Neutral, false, true);
        paint_btn(c, lt_.deb_btn_standard, standard_active ? L"Applying..." : L"Check Standard",
                  ButtonKind::Neutral, false, true);
        paint_btn(c, lt_.deb_btn_defaults, L"Restore defaults", ButtonKind::Neutral, false, true);
        paint_btn(c, lt_.deb_btn_explorer, L"Restart Explorer", ButtonKind::Neutral, false, true);
    } else {
        const bool preview = deb_safe_preview_ && !deb_safe_staged_.empty();
        const bool safe_preview = preview && deb_preset_level_ == 1;
        const bool standard_preview = preview && deb_preset_level_ == 2;
        std::wstring summary;
        if (preview)
            summary = std::wstring(safe_preview ? L"Safe preview" : L"Standard preview") +
                      L" \u00B7 Marked " + std::to_wstring(deb_safe_staged_.size());
        else {
            summary = L"Safe " + std::to_wstring(safe_applied) + L"/" +
                      std::to_wstring(safe_total) + L" \u00B7 Standard " +
                      std::to_wstring(standard_applied) + L"/" +
                      std::to_wstring(standard_total);
            if (pending > 0)
                summary += L" \u00B7 Pending " + std::to_wstring(pending);
            if (standard_unavailable > 0)
                summary += L" \u00B7 Unavailable " + std::to_wstring(standard_unavailable);
            if (!deb_apply_failures_.empty())
                summary += L" \u00B7 Failed " + std::to_wstring(deb_apply_failures_.size());
        }
        c.text(fonts_.small_strong, summary,
               RECT{ bar.left + pad_x, bar.top, lt_.deb_btn_safe.left - s(12), bar.bottom },
               DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX,
               !deb_apply_failures_.empty() ? theme_.bad
               : pending > 0                ? theme_.warn
                                            : theme_.text);
        const std::wstring safe_label =
            safe_preview ? (L"Apply Safe (" + std::to_wstring(deb_safe_staged_.size()) + L")")
                         : L"Check Safe";
        paint_btn(c, lt_.deb_btn_safe, safe_label,
                  safe_preview ? ButtonKind::Accent : ButtonKind::Neutral,
                  rect_contains(lt_.deb_btn_safe, mouse_));
        const std::wstring standard_label =
            standard_preview
                ? (L"Apply Standard (" + std::to_wstring(deb_safe_staged_.size()) + L")")
                : L"Check Standard";
        paint_btn(c, lt_.deb_btn_standard, standard_label,
                  standard_preview ? ButtonKind::Accent : ButtonKind::Neutral,
                  rect_contains(lt_.deb_btn_standard, mouse_));
        paint_btn(c, lt_.deb_btn_defaults, L"Restore defaults", ButtonKind::Neutral,
                  rect_contains(lt_.deb_btn_defaults, mouse_), restore_disabled);
        paint_btn(c, lt_.deb_btn_explorer, L"Restart Explorer", ButtonKind::Neutral,
                  rect_contains(lt_.deb_btn_explorer, mouse_));
    }
}

bool MainWindow::mouse_debloat_down(POINT pt)
{
    if (deb_apply_active_)
        return true;
    focus_ = FocusNone;
    if (rect_contains(RECT{ lt_.deb_card.right - s(20), lt_.deb_card.top, lt_.deb_card.right,
                            lt_.deb_card.bottom },
                      pt)) {
        const int view_h = std::max(1, static_cast<int>(lt_.deb_card.bottom - lt_.deb_card.top));
        if (lt_.deb_content_h > view_h) {
            debloat_scroll_ =
                scrollbar_offset_from_point(lt_.deb_scroll, pt, lt_.deb_content_h, view_h, debloat_scroll_);
            debloat_scroll_ = std::max(0, std::min(debloat_scroll_, lt_.deb_content_h - view_h));
            drag_start_y_ = pt.y;
            drag_start_offset_ = debloat_scroll_;
            deb_drag_scroll_ = true;
            relayout();
            InvalidateRect(hwnd_, nullptr, FALSE);
        }
        return true;
    }
    const RECT view = lt_.deb_card;
    const auto& catalog = debloat_catalog();
    for (size_t i = 0; i < catalog.size() && i < lt_.deb_row.size(); ++i) {
        const RECT row = lt_.deb_row[i];
        if (row.top >= view.top && row.bottom <= view.bottom && rect_contains(row, pt)) {
            debloat_toggle(i);
            return true;
        }
    }
    if (rect_contains(lt_.deb_btn_standard, pt)) {
        debloat_apply_standard();
        return true;
    }
    if (rect_contains(lt_.deb_btn_safe, pt)) {
        debloat_apply_safe();
        return true;
    }
    if (rect_contains(lt_.deb_btn_defaults, pt)) {
        debloat_restore_defaults();
        return true;
    }
    if (rect_contains(lt_.deb_btn_explorer, pt)) {
        debloat_restart_explorer();
        return true;
    }
    return false;
}

bool MainWindow::mouse_debloat_move(POINT pt)
{
    if (!deb_drag_scroll_ || deb_apply_active_)
        return false;
    const int view_h = std::max(1, static_cast<int>(lt_.deb_card.bottom - lt_.deb_card.top));
    const int max_off = std::max(0, lt_.deb_content_h - view_h);
    const int track_h = std::max(1, static_cast<int>(lt_.deb_scroll.bottom - lt_.deb_scroll.top));
    const int thumb_h =
        std::max(24, static_cast<int>(static_cast<long long>(track_h) * view_h /
                                      std::max(1, lt_.deb_content_h)));
    const int usable = std::max(1, track_h - thumb_h);
    const int dy = pt.y - drag_start_y_;
    const int delta = static_cast<int>(static_cast<long long>(dy) * max_off / usable);
    const int next = std::max(0, std::min(drag_start_offset_ + delta, max_off));
    if (next != debloat_scroll_) {
        debloat_scroll_ = next;
        relayout();
    }
    return true;
}

bool MainWindow::wheel_debloat(int delta, POINT pt)
{
    if (deb_apply_active_)
        return true;
    const int lines = delta / WHEEL_DELTA;
    if (lines == 0 || !(rect_contains(lt_.deb_card, pt) || rect_contains(lt_.deb_summary, pt)))
        return false;
    debloat_scroll_ -= lines * s(72);
    relayout();
    return true;
}
