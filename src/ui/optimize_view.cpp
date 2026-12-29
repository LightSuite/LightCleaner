#include "main_window.h"

#include <algorithm>
#include <cwchar>

#include "../core/tune.h"
#include "../platform/shell_health.h"
#include "../platform/tune.h"
#include "../platform/util.h"

void MainWindow::optimize_load_state()
{
    opt_safe_preview_ = false;
    opt_preset_level_ = 0;
    opt_safe_staged_.clear();
    opt_apply_failures_.clear();
    tune_state_load(opt_saved_);
    optimize_refresh_states();
}

void MainWindow::optimize_refresh_states()
{
    const auto& tweaks = tune_catalog();
    opt_applied_.assign(tweaks.size(), false);
    opt_at_default_.assign(tweaks.size(), false);
    for (size_t i = 0; i < tweaks.size(); ++i) {
        std::vector<TuneValue> current;
        tune_read_all(tweaks[i], current);
        opt_applied_[i] = tune_tweak_is_applied(tweaks[i], current);
        opt_at_default_[i] = tune_tweak_is_default(tweaks[i], current);
    }
}

void MainWindow::optimize_toggle(size_t index)
{
    if (opt_apply_active_)
        return;
    const auto& tweaks = tune_catalog();
    if (index >= tweaks.size())
        return;
    const TuneTweak& t = tweaks[index];
    const bool applied = index < opt_applied_.size() && opt_applied_[index];
    if (opt_safe_preview_) {
        const bool standard = opt_preset_level_ == 2;
        const bool candidate = !applied && (standard || !t.advanced);
        if (candidate) {
            auto it = std::find(opt_safe_staged_.begin(), opt_safe_staged_.end(), index);
            if (it == opt_safe_staged_.end())
                opt_safe_staged_.push_back(index);
            else
                opt_safe_staged_.erase(it);
            std::sort(opt_safe_staged_.begin(), opt_safe_staged_.end());
            if (opt_safe_staged_.empty()) {
                opt_safe_preview_ = false;
                opt_preset_level_ = 0;
            }
            set_status(opt_safe_staged_.empty()
                           ? (standard ? std::wstring(L"Standard selection cleared.")
                                       : std::wstring(L"Safe selection cleared."))
                           : std::to_wstring(opt_safe_staged_.size()) +
                                 (standard
                                      ? L" standard tweaks marked. Click Apply Standard to apply them."
                                      : L" safe tweaks marked. Click Apply Safe to apply them."));
            return;
        }
        opt_safe_preview_ = false;
        opt_preset_level_ = 0;
        opt_safe_staged_.clear();
    }
    if (!applied && t.advanced) {
        const int r = dialog_message(hwnd_, theme_, dpi_, L"Apply advanced tweak?",
                                     L"\"" + t.title +
                                         L"\" changes a Windows default behaviour (reversible from this "
                                         L"page).\n\n" +
                                         t.description + L"\n\nApply it?",
                                     { L"Apply", L"Cancel" }, -1, 0);
        if (r != 0)
            return;
    }
    if (!lc_dev_mode() && (t.requires_admin || tune_ops_require_admin(t.ops)) && !is_user_elevated()) {
        set_status(L"Run LightCleaner as administrator to use this tweak.");
        return;
    }
    std::wstring err;
    std::wstring message;
    if (applied) {
        if (!find_saved_tweak(opt_saved_, t.id)) {
            const int r = dialog_message(
                hwnd_, theme_, dpi_, L"Revert without saved original",
                L"No saved restore record was found for \"" + t.title +
                    L"\". Reverting will write the catalog defaults for its values instead of a "
                    L"captured original. Continue?",
                { L"Revert to defaults", L"Cancel" }, -1, 1);
            if (r != 0)
                return;
        }
        if (!tune_revert(t, opt_saved_, err, true)) {
            set_status(err.empty() ? L"Could not revert the tweak." : err);
            return;
        }
        message = L"Reverted: " + t.title;
        if (t.needs_reboot)
            message += L". Restart Windows to apply.";
        else if (t.needs_explorer_restart)
            message += L". Restart Explorer to apply.";
    } else {
        if (!tune_apply(t, opt_saved_, err, true)) {
            set_status(err.empty() ? L"Could not apply the tweak." : err);
            return;
        }
        if (t.needs_reboot)
            message = L"Applied: " + t.title + L". Restart Windows to apply.";
        else if (t.needs_explorer_restart)
            message = L"Applied: " + t.title + L". Restart Explorer to see it.";
        else
            message = L"Applied: " + t.title;
    }
    optimize_refresh_states();
    set_status(message);
}

void MainWindow::optimize_apply_safe()
{
    optimize_preset_action(1);
}

void MainWindow::optimize_apply_standard()
{
    optimize_preset_action(2);
}

void MainWindow::optimize_preset_action(int level)
{
    const auto& tweaks = tune_catalog();
    const int preset = level == 2 ? 2 : 1;
    const wchar_t* preset_name = preset == 2 ? L"standard" : L"safe";
    const wchar_t* apply_name = preset == 2 ? L"Standard" : L"Safe";
    if (opt_safe_preview_ && opt_preset_level_ == preset && !opt_safe_staged_.empty()) {
        if (!lc_dev_mode() && !is_user_elevated()) {
            bool needs_admin = false;
            for (size_t i : opt_safe_staged_) {
                if (i < tweaks.size() &&
                    (tweaks[i].requires_admin || tune_ops_require_admin(tweaks[i].ops)))
                    needs_admin = true;
            }
            if (needs_admin) {
                set_status(std::wstring(L"Run LightCleaner as administrator to apply the ") + preset_name +
                           L" selection.");
                return;
            }
        }
        opt_apply_queue_ = opt_safe_staged_;
        opt_apply_pos_ = 0;
        opt_apply_applied_ = 0;
        opt_apply_failed_ = 0;
        opt_apply_last_error_.clear();
        opt_apply_current_.clear();
        opt_safe_preview_ = false;
        opt_preset_level_ = 0;
        opt_safe_staged_.clear();
        opt_apply_level_ = preset;
        opt_apply_failures_.clear();
        opt_apply_active_ = true;
        set_status(std::wstring(L"Applying ") + preset_name + L" tweaks...", true);
        if (hwnd_)
            SetTimer(hwnd_, 6, 25, nullptr);
        InvalidateRect(hwnd_, nullptr, FALSE);
        return;
    }
    std::vector<size_t> staged;
    for (size_t i = 0; i < tweaks.size(); ++i) {
        const TuneTweak& t = tweaks[i];
        if (preset == 1 && t.advanced)
            continue;
        const bool applied = i < opt_applied_.size() && opt_applied_[i];
        if (applied)
            continue;
        staged.push_back(i);
    }
    if (staged.empty()) {
        opt_safe_preview_ = false;
        opt_preset_level_ = 0;
        opt_safe_staged_.clear();
        set_status(std::wstring(L"The ") + preset_name + L" optimize preset is already applied.");
        return;
    }
    opt_safe_staged_ = std::move(staged);
    opt_safe_preview_ = true;
    opt_preset_level_ = preset;
    set_status(std::to_wstring(opt_safe_staged_.size()) + L" " + preset_name +
               L" tweaks marked. Review the checked rows, then click Apply " + apply_name + L".");
}

void MainWindow::optimize_apply_tick()
{
    if (!opt_apply_active_)
        return;
    const auto& tweaks = tune_catalog();
    auto finish = [&]() {
        if (hwnd_)
            KillTimer(hwnd_, 6);
        opt_apply_active_ = false;
        opt_apply_current_.clear();
        optimize_refresh_states();
        const std::wstring preset_name = opt_apply_level_ == 2 ? L"Standard" : L"Safe";
        std::wstring msg;
        if (opt_apply_failed_ == 0) {
            msg = preset_name + L" preset applied: " + std::to_wstring(opt_apply_applied_) + L" tweaks.";
        } else {
            msg = preset_name + L" preset: " + std::to_wstring(opt_apply_applied_) + L" applied, " +
                  std::to_wstring(opt_apply_failed_) + L" failed.";
            if (!opt_apply_failures_.empty()) {
                msg += L" " + opt_apply_failures_[0];
                if (opt_apply_failures_.size() > 1)
                    msg += L" (+" + std::to_wstring(opt_apply_failures_.size() - 1) + L" more)";
            } else if (!opt_apply_last_error_.empty()) {
                msg += L" " + opt_apply_last_error_;
            }
        }
        set_status(msg, true);
        opt_apply_level_ = 0;
        InvalidateRect(hwnd_, nullptr, FALSE);
    };
    if (opt_apply_pos_ >= opt_apply_queue_.size()) {
        finish();
        return;
    }
    const size_t idx = opt_apply_queue_[opt_apply_pos_++];
    if (idx >= tweaks.size()) {
        if (opt_apply_pos_ >= opt_apply_queue_.size())
            finish();
        else if (hwnd_)
            InvalidateRect(hwnd_, nullptr, FALSE);
        return;
    }
    opt_apply_current_ = tweaks[idx].title;
    if (hwnd_) {
        InvalidateRect(hwnd_, nullptr, FALSE);
        UpdateWindow(hwnd_);
    }
    std::wstring err;
    if (tune_apply(tweaks[idx], opt_saved_, err, true)) {
        ++opt_apply_applied_;
        if (idx < opt_applied_.size())
            opt_applied_[idx] = true;
    } else {
        ++opt_apply_failed_;
        if (!err.empty())
            opt_apply_last_error_ = err;
        opt_apply_failures_.push_back(tweaks[idx].title +
                                      (err.empty() ? std::wstring() : L": " + err));
    }
    if (opt_apply_pos_ >= opt_apply_queue_.size()) {
        finish();
        return;
    }
    if (hwnd_)
        InvalidateRect(hwnd_, nullptr, FALSE);
}

void MainWindow::optimize_restore_defaults()
{
    if (opt_apply_active_)
        return;
    const std::vector<const TuneTweak*> targets =
        tune_restore_defaults_targets(opt_saved_, opt_at_default_);
    const bool has_preview = opt_safe_preview_ || !opt_safe_staged_.empty();
    if (targets.empty() && !has_preview) {
        set_status(L"Optimize settings are already at their defaults.");
        return;
    }
    const int r = dialog_message(
        hwnd_, theme_, dpi_, L"Restore Optimize defaults",
        L"Restore all Optimize tweaks and selections to their defaults? " +
            std::to_wstring(targets.size()) +
            L" tweaks will revert to their saved originals (or catalog defaults when no original "
            L"was saved) and any preview selection will be cleared. Some may need Explorer or "
            L"Windows restarted to take effect.",
        { L"Restore defaults", L"Cancel" }, -1, 1);
    if (r != 0)
        return;
    opt_safe_preview_ = false;
    opt_preset_level_ = 0;
    opt_safe_staged_.clear();
    opt_apply_failures_.clear();
    opt_apply_level_ = 0;
    opt_apply_current_.clear();
    opt_apply_last_error_.clear();
    if (targets.empty()) {
        optimize_refresh_states();
        set_status(L"Optimize selections cleared; tweaks are already at their defaults.");
        return;
    }
    if (!lc_dev_mode() && !is_user_elevated()) {
        bool needs_admin = false;
        for (const TuneTweak* t : targets) {
            if (t->requires_admin || tune_ops_require_admin(t->ops))
                needs_admin = true;
        }
        if (needs_admin) {
            set_status(L"Run LightCleaner as administrator to restore Optimize defaults.");
            return;
        }
    }
    int reverted = 0;
    int failed = 0;
    std::wstring last_error;
    for (const TuneTweak* t : targets) {
        std::wstring err;
        if (tune_revert(*t, opt_saved_, err, true))
            ++reverted;
        else {
            ++failed;
            if (!err.empty())
                last_error = err;
        }
    }
    optimize_refresh_states();
    if (failed == 0)
        set_status(L"Restored " + std::to_wstring(reverted) + L" optimize tweaks to defaults.");
    else
        set_status(L"Restored " + std::to_wstring(reverted) + L"; " + std::to_wstring(failed) +
                   L" failed." + (last_error.empty() ? L"" : (L" " + last_error)));
}

void MainWindow::optimize_rebuild_cache()
{
    const int r = dialog_message(
        hwnd_, theme_, dpi_, L"Rebuild icon & thumbnail cache",
        L"Explorer will close briefly, iconcache_*.db and thumbcache_*.db will be deleted, then Explorer "
        L"restarts. Open Explorer windows will close; previews are rebuilt on demand.",
        { L"Rebuild cache", L"Cancel" }, -1, 0);
    if (r != 0)
        return;
    std::wstring err;
    if (!shell_rebuild_caches(err)) {
        set_status(err.empty() ? L"Could not rebuild the cache." : err);
        return;
    }
    set_status(L"Icon and thumbnail cache rebuilt. Explorer restarted.");
}

void MainWindow::optimize_restart_explorer()
{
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

void MainWindow::paint_optimize(Canvas& c)
{
    const RECT view = lt_.opt_card;
    const auto& tweaks = tune_catalog();
    const int head_h = s(36);
    const int pad_x = s(18);

    auto paint_rows = [&](RECT card, TuneCategory category) {
        for (size_t i = 0; i < tweaks.size() && i < lt_.opt_tweak_row.size(); ++i) {
            const TuneTweak& t = tweaks[i];
            if (t.category != category)
                continue;
            const RECT row = lt_.opt_tweak_row[i];
            // Only paint rows fully inside the scroll viewport: Canvas text is
            // not clipped to the viewport rect, so partial rows would bleed
            // into the header or the pinned Shell Health card.
            if (row.top < view.top || row.bottom > view.bottom)
                continue;
            const RECT box = lt_.opt_tweak_check[i];
            const bool hover = rect_contains(row, mouse_);
            if (hover)
                c.round_fill(row.left, row.top + s(1), row.right, row.bottom - s(1), s(6),
                             style_hover_card(theme_));
            const bool applied = i < opt_applied_.size() && opt_applied_[i];
            const bool pending = !applied && find_saved_tweak(opt_saved_, t.id) != nullptr;
            const bool staged =
                opt_safe_preview_ &&
                std::find(opt_safe_staged_.begin(), opt_safe_staged_.end(), i) !=
                    opt_safe_staged_.end();
            paint_check(c, box, applied || staged, false, false, hover);

            const int tx = box.right + s(12);
            int right_limit = card.right - pad_x;
            const int mid_y = row.top + s(21);
            int meta_left = 0;
            const COLORREF neutral_bg = blend_color(theme_.card, theme_.text2, theme_.dark ? 0.16 : 0.08);
            auto meta = [&](const std::wstring& label, COLORREF fg, COLORREF bg) {
                paint_badge(c, right_limit, mid_y, label, fg, bg, &meta_left);
                right_limit = meta_left - s(8);
            };
            if (pending) {
                meta(L"Restore pending", theme_.warn,
                     blend_color(theme_.card, theme_.warn, theme_.dark ? 0.16 : 0.09));
            } else {
                if (t.requires_admin)
                    meta(L"Admin", theme_.text2, neutral_bg);
                if (t.advanced)
                    meta(L"Advanced", theme_.text2, neutral_bg);
                if (staged)
                    meta(L"Will apply", theme_.accent,
                         blend_color(theme_.card, theme_.accent, theme_.dark ? 0.18 : 0.10));
            }
            c.text(fonts_.body_strong, t.title,
                   RECT{ tx, row.top + s(8), std::max(tx + s(40), right_limit), row.top + s(30) },
                   DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, theme_.text);
            c.text(fonts_.small, t.description,
                   RECT{ tx, row.top + s(29), card.right - pad_x, row.top + s(53) },
                   DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, theme_.text2);
            bool has_next = false;
            for (size_t j = i + 1; j < tweaks.size(); ++j) {
                if (tweaks[j].category == category) {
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

    for (int ci = 0; ci < kTuneCategoryCount && ci < static_cast<int>(lt_.opt_cat_card.size());
         ++ci) {
        const TuneCategory category = static_cast<TuneCategory>(ci);
        bool has_tweak = false;
        for (const TuneTweak& t : tweaks) {
            if (static_cast<int>(t.category) == ci) {
                has_tweak = true;
                break;
            }
        }
        if (!has_tweak)
            continue;
        const RECT card = lt_.opt_cat_card[static_cast<size_t>(ci)];
        if (card.bottom <= view.top || card.top >= view.bottom || card.bottom <= card.top)
            continue;
        // Do not paint a headerless sliver of the next card at the viewport edge.
        if (card.top >= view.top && card.top + head_h > view.bottom)
            continue;
        const RECT clipped{ card.left, std::max(card.top, view.top), card.right,
                            std::min(card.bottom, view.bottom) };
        c.boxed(clipped.left, clipped.top, clipped.right, clipped.bottom, s(8), theme_.card,
                theme_.border);
        if (card.top >= view.top && card.top + head_h <= view.bottom) {
            c.text(fonts_.section, tune_category_label(category),
                   RECT{ card.left + pad_x, card.top + s(10), card.right - pad_x, card.top + s(28) },
                   DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, theme_.text2);
        }
        paint_rows(card, category);
    }

    // Sticky safe/apply summary bar.
    const bool restore_disabled =
        tune_restore_defaults_targets(opt_saved_, opt_at_default_).empty() &&
        !opt_safe_preview_ && opt_safe_staged_.empty();
    {
        const RECT bar = lt_.opt_summary;
        c.boxed(bar.left, bar.top, bar.right, bar.bottom, s(8), theme_.card, theme_.border);
        if (opt_apply_active_) {
            const size_t total = opt_apply_queue_.size();
            const size_t done = std::min(opt_apply_pos_, total);
            const std::wstring preset_name = opt_apply_level_ == 2 ? L"standard" : L"safe";
            std::wstring summary = L"Applying " + preset_name + L" tweaks " + std::to_wstring(done) +
                                   L"/" + std::to_wstring(total);
            if (!opt_apply_current_.empty())
                summary += L" \u00B7 " + opt_apply_current_;
            c.text(fonts_.small_strong, summary,
                   RECT{ bar.left + pad_x, bar.top, bar.right - pad_x, bar.bottom - s(10) },
                   DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX,
                   theme_.text);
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
            const bool standard_active = opt_apply_level_ == 2;
            paint_btn(c, lt_.opt_btn_safe, standard_active ? L"Check Safe" : L"Applying...",
                      ButtonKind::Neutral, false, true);
            paint_btn(c, lt_.opt_btn_standard, standard_active ? L"Applying..." : L"Check Standard",
                      ButtonKind::Neutral, false, true);
            paint_btn(c, lt_.opt_btn_defaults, L"Restore defaults", ButtonKind::Neutral, false, true);
            paint_btn(c, lt_.opt_btn_rebuild, L"Rebuild caches", ButtonKind::Neutral, false, true);
            paint_btn(c, lt_.opt_btn_explorer, L"Restart Explorer", ButtonKind::Neutral, false, true);
        } else {
            const size_t standard_total = tune_standard_preset().size();
            int safe_total = 0, safe_applied = 0, standard_applied = 0, pending = 0;
            for (size_t i = 0; i < tweaks.size(); ++i) {
                const TuneTweak& t = tweaks[i];
                const bool applied = i < opt_applied_.size() && opt_applied_[i];
                if (!t.advanced) {
                    ++safe_total;
                    if (applied)
                        ++safe_applied;
                }
                if (applied)
                    ++standard_applied;
                if (!applied && find_saved_tweak(opt_saved_, t.id) != nullptr)
                    ++pending;
            }
            const bool preview = opt_safe_preview_ && !opt_safe_staged_.empty();
            const bool safe_preview = preview && opt_preset_level_ == 1;
            const bool standard_preview = preview && opt_preset_level_ == 2;
            std::wstring summary;
            if (preview)
                summary = std::wstring(safe_preview ? L"Safe preview" : L"Standard preview") +
                          L" \u00B7 Marked " + std::to_wstring(opt_safe_staged_.size());
            else {
                summary = L"Safe " + std::to_wstring(safe_applied) + L"/" +
                          std::to_wstring(safe_total) + L" \u00B7 Standard " +
                          std::to_wstring(standard_applied) + L"/" +
                          std::to_wstring(standard_total);
                if (pending > 0)
                    summary += L" \u00B7 Pending " + std::to_wstring(pending);
                if (!opt_apply_failures_.empty())
                    summary += L" \u00B7 Failed " + std::to_wstring(opt_apply_failures_.size());
            }
            c.text(fonts_.small_strong, summary,
                   RECT{ bar.left + pad_x, bar.top, lt_.opt_btn_safe.left - s(12), bar.bottom },
                   DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX,
                   !opt_apply_failures_.empty() ? theme_.bad
                   : pending > 0               ? theme_.warn
                                               : theme_.text);
            const std::wstring safe_label =
                safe_preview ? (L"Apply Safe (" + std::to_wstring(opt_safe_staged_.size()) + L")")
                             : L"Check Safe";
            paint_btn(c, lt_.opt_btn_safe, safe_label,
                      safe_preview ? ButtonKind::Accent : ButtonKind::Neutral,
                      rect_contains(lt_.opt_btn_safe, mouse_));
            const std::wstring standard_label =
                standard_preview
                    ? (L"Apply Standard (" + std::to_wstring(opt_safe_staged_.size()) + L")")
                    : L"Check Standard";
            paint_btn(c, lt_.opt_btn_standard, standard_label,
                      standard_preview ? ButtonKind::Accent : ButtonKind::Neutral,
                      rect_contains(lt_.opt_btn_standard, mouse_));
            paint_btn(c, lt_.opt_btn_defaults, L"Restore defaults", ButtonKind::Neutral,
                      rect_contains(lt_.opt_btn_defaults, mouse_), restore_disabled);
            paint_btn(c, lt_.opt_btn_rebuild, L"Rebuild caches", ButtonKind::Neutral,
                      rect_contains(lt_.opt_btn_rebuild, mouse_));
            paint_btn(c, lt_.opt_btn_explorer, L"Restart Explorer", ButtonKind::Neutral,
                      rect_contains(lt_.opt_btn_explorer, mouse_));
        }
    }

    const int view_h = std::max(1, static_cast<int>(view.bottom - view.top));
    if (lt_.opt_content_h > view_h) {
        const bool hover = rect_contains(RECT{ view.right - s(20), view.top, view.right, view.bottom }, mouse_);
        draw_scrollbar(c, lt_.opt_scroll, lt_.opt_content_h, view_h, optimize_scroll_, hover,
                       opt_drag_scroll_, theme_);
    }
}

bool MainWindow::mouse_optimize_down(POINT pt)
{
    if (opt_apply_active_)
        return true;
    focus_ = FocusNone;
    if (rect_contains(RECT{ lt_.opt_card.right - s(20), lt_.opt_card.top, lt_.opt_card.right,
                            lt_.opt_card.bottom },
                      pt)) {
        const int view_h = std::max(1, static_cast<int>(lt_.opt_card.bottom - lt_.opt_card.top));
        if (lt_.opt_content_h > view_h) {
            optimize_scroll_ =
                scrollbar_offset_from_point(lt_.opt_scroll, pt, lt_.opt_content_h, view_h, optimize_scroll_);
            optimize_scroll_ = std::max(0, std::min(optimize_scroll_, lt_.opt_content_h - view_h));
            drag_start_y_ = pt.y;
            drag_start_offset_ = optimize_scroll_;
            opt_drag_scroll_ = true;
            relayout();
            InvalidateRect(hwnd_, nullptr, FALSE);
        }
        return true;
    }
    const RECT view = lt_.opt_card;
    const auto& tweaks = tune_catalog();
    for (size_t i = 0; i < tweaks.size() && i < lt_.opt_tweak_row.size(); ++i) {
        const RECT row = lt_.opt_tweak_row[i];
        if (row.top >= view.top && row.bottom <= view.bottom && rect_contains(row, pt)) {
            optimize_toggle(i);
            return true;
        }
    }
    if (rect_contains(lt_.opt_btn_standard, pt)) {
        optimize_apply_standard();
        return true;
    }
    if (rect_contains(lt_.opt_btn_safe, pt)) {
        optimize_apply_safe();
        return true;
    }
    if (rect_contains(lt_.opt_btn_defaults, pt)) {
        optimize_restore_defaults();
        return true;
    }
    if (rect_contains(lt_.opt_btn_explorer, pt)) {
        optimize_restart_explorer();
        return true;
    }
    if (rect_contains(lt_.opt_btn_rebuild, pt)) {
        optimize_rebuild_cache();
        return true;
    }
    return false;
}

bool MainWindow::mouse_optimize_move(POINT pt)
{
    if (!opt_drag_scroll_)
        return false;
    const int view_h = std::max(1, static_cast<int>(lt_.opt_card.bottom - lt_.opt_card.top));
    const int max_off = std::max(0, lt_.opt_content_h - view_h);
    const int track_h = std::max(1, static_cast<int>(lt_.opt_scroll.bottom - lt_.opt_scroll.top));
    const int thumb_h =
        std::max(24, static_cast<int>(static_cast<long long>(track_h) * view_h /
                                      std::max(1, lt_.opt_content_h)));
    const int usable = std::max(1, track_h - thumb_h);
    const int dy = pt.y - drag_start_y_;
    const int delta = static_cast<int>(static_cast<long long>(dy) * max_off / usable);
    const int next = std::max(0, std::min(drag_start_offset_ + delta, max_off));
    if (next != optimize_scroll_) {
        optimize_scroll_ = next;
        relayout();
    }
    return true;
}

bool MainWindow::wheel_optimize(int delta, POINT pt)
{
    if (opt_apply_active_)
        return true;
    const int lines = delta / WHEEL_DELTA;
    if (lines == 0 || !(rect_contains(lt_.opt_card, pt) || rect_contains(lt_.opt_summary, pt)))
        return false;
    optimize_scroll_ -= lines * s(72);
    relayout();
    return true;
}
