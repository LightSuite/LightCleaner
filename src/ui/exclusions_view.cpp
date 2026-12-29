#include "main_window.h"

#include <algorithm>

#include "../core/env_expand.h"
#include "../core/exclusions.h"

void MainWindow::exclusions_add_from_input()
{
    std::wstring raw = trim_ws(excl_edit_.text);
    if (raw.empty())
        return;
    std::wstring err;
    if (!exclusion_line_valid(raw, err)) {
        set_status(L"Invalid exclusion: " + err);
        return;
    }
    std::wstring line = normalize_exclusion_line(raw);
    const auto& list = model_.settings.exclusions;
    if (std::find(list.begin(), list.end(), line) == list.end()) {
        model_.settings.exclusions.push_back(line);
        persist_settings();
        set_status(L"Exclusion added. Run Analyze again to refresh the sizes.");
    } else {
        set_status(L"That exclusion already exists.");
    }
    excl_edit_.clear();
    excl_scroll_ = 0;
    focus_ = FocusNone;
}

void MainWindow::exclusions_remove(size_t index)
{
    if (index >= model_.settings.exclusions.size())
        return;
    model_.settings.exclusions.erase(model_.settings.exclusions.begin() + static_cast<std::ptrdiff_t>(index));
    persist_settings();
    set_status(L"Exclusion removed.");
}

void MainWindow::paint_exclusions(Canvas& c)
{
    draw_text_edit(c, fonts_.body, excl_edit_, lt_.excl_input, theme_.text, theme_.text2,
                   L"PATH|C:\\folder\\file  or  REG|HKCU\\Software\\Vendor\\Key", focus_ == FocusExclInput,
                   theme_.bg, theme_.border, theme_.accent);
    bool hover_add = rect_contains(lt_.excl_add, mouse_);
    paint_btn(c, lt_.excl_add, L"Add exclusion", ButtonKind::Accent, hover_add, excl_edit_.text.empty());
    c.text(fonts_.small, L"PATH matches a file, folder or wildcard pattern (folders exclude everything inside). REG excludes a key subtree.",
           RECT{ lt_.excl_input.left, lt_.excl_input.bottom + s(1), lt_.excl_input.right, lt_.excl_list_card.top - s(1) },
           DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, theme_.text2);

    // User exclusions list.
    const RECT lc = lt_.excl_list_card;
    c.boxed(lc.left, lc.top, lc.right, lc.bottom, s(8), theme_.card, theme_.border);
    c.text(fonts_.section, L"YOUR EXCLUSIONS (" + std::to_wstring(model_.settings.exclusions.size()) + L")",
           RECT{ lc.left + s(16), lc.top + s(6), lc.right - s(16), lc.top + s(26) },
           DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, theme_.text2);
    RECT list = inset_rect(lt_.excl_list, s(2), s(2));
    const int n = static_cast<int>(model_.settings.exclusions.size());
    const int row_h = s(30);
    const int total_h = n * row_h + s(8);
    const int view_h = std::max(1, static_cast<int>(list.bottom - list.top));
    const int max_scroll = std::max(0, total_h - view_h);
    if (excl_scroll_ > max_scroll)
        excl_scroll_ = max_scroll;
    if (n == 0) {
        paint_empty(c, list, L"No exclusions yet",
                    L"Add a path or registry key above to protect it from every clean and schedule.");
    }
    for (int i = 0; i < n; ++i) {
        RECT r{ list.left + s(4), list.top + s(2) + i * row_h - excl_scroll_, list.right - s(kScrollContentInset),
                list.top + s(2) + (i + 1) * row_h - excl_scroll_ };
        if (r.bottom <= list.top || r.top >= list.bottom)
            continue;
        if (r.top < list.top || r.bottom > list.bottom)
            continue;
        bool hover = rect_contains(r, mouse_);
        if (hover)
            c.round_fill(r.left, r.top + s(1), r.right, r.bottom - s(1), s(5), style_hover_fill(theme_));
        RECT remove_r{ r.right - s(78), r.top + s(3), r.right - s(4), r.bottom - s(3) };
        c.text(fonts_.small, ellipsize_middle(c, fonts_.small, model_.settings.exclusions[static_cast<size_t>(i)],
                                              remove_r.left - r.left - s(16)),
               RECT{ r.left + s(10), r.top, remove_r.left - s(8), r.bottom },
               DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, theme_.text);
        paint_btn(c, remove_r, L"Remove", ButtonKind::Link, rect_contains(remove_r, mouse_));
    }
    if (total_h > view_h) {
        bool hover = rect_contains(lt_.excl_list, mouse_);
        draw_scrollbar(c, lt_.excl_scroll, total_h, view_h, excl_scroll_, hover, false, theme_);
    }

    // Rule-level excludes from the databases (read-only).
    const RECT rc_card = lt_.excl_rule_card;
    c.boxed(rc_card.left, rc_card.top, rc_card.right, rc_card.bottom, s(8), theme_.card, theme_.border);
    std::vector<std::pair<std::wstring, std::wstring>> rule_rows;
    for (const Rule& rule : model_.rules) {
        if (rule.excludes.empty() || !rule.detected)
            continue;
        for (const ExcludeKey& ex : rule.excludes)
            rule_rows.emplace_back(rule_label_text(rule), exclude_key_text(ex));
    }
    c.text(fonts_.section, L"RULE EXCLUSIONS FROM WINAPP2.INI (" + std::to_wstring(rule_rows.size()) + L") \u00B7 READ-ONLY",
           RECT{ rc_card.left + s(16), rc_card.top + s(6), rc_card.right - s(16), rc_card.top + s(26) },
           DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, theme_.text2);
    RECT rlist = inset_rect(lt_.excl_rule_list, s(2), s(2));
    const int rn = static_cast<int>(rule_rows.size());
    const int rrow_h = s(24);
    const int rtotal = rn * rrow_h + s(8);
    const int rview = std::max(1, static_cast<int>(rlist.bottom - rlist.top));
    const int rmax = std::max(0, rtotal - rview);
    if (excl_rule_scroll_ > rmax)
        excl_rule_scroll_ = rmax;
    if (rn == 0)
        paint_empty(c, rlist, L"No rule-level exclusions", L"Detected Winapp2.ini entries with ExcludeKey rules appear here.");
    const int split = rlist.left + (rlist.right - rlist.left) * 42 / 100;
    for (int i = 0; i < rn; ++i) {
        RECT r{ rlist.left + s(4), rlist.top + s(2) + i * rrow_h - excl_rule_scroll_, rlist.right - s(kScrollContentInset),
                rlist.top + s(2) + (i + 1) * rrow_h - excl_rule_scroll_ };
        if (r.bottom <= rlist.top || r.top >= rlist.bottom)
            continue;
        if (r.top < rlist.top || r.bottom > rlist.bottom)
            continue;
        c.text(fonts_.small, rule_rows[static_cast<size_t>(i)].first, RECT{ r.left + s(10), r.top, split - s(8), r.bottom },
               DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, theme_.text);
        c.text(fonts_.small, ellipsize_middle(c, fonts_.small, rule_rows[static_cast<size_t>(i)].second, r.right - split - s(8)),
               RECT{ split, r.top, r.right - s(8), r.bottom },
               DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, theme_.text2);
    }
    if (rtotal > rview) {
        bool hover = rect_contains(lt_.excl_rule_list, mouse_);
        draw_scrollbar(c, lt_.excl_rule_scroll, rtotal, rview, excl_rule_scroll_, hover, false, theme_);
    }
}

bool MainWindow::mouse_exclusions_down(POINT pt)
{
    if (rect_contains(lt_.excl_input, pt)) {
        focus_ = FocusExclInput;
        excl_edit_.active = true;
        excl_edit_.caret = excl_edit_.anchor = excl_edit_.text.size();
        return true;
    }
    focus_ = FocusNone;
    if (rect_contains(lt_.excl_add, pt)) {
        exclusions_add_from_input();
        return true;
    }
    if (rect_contains(RECT{ lt_.excl_list_card.right - s(20), lt_.excl_list.top, lt_.excl_list_card.right,
                            lt_.excl_list.bottom },
                      pt)) {
        int total_h = static_cast<int>(model_.settings.exclusions.size()) * s(30) + s(8);
        int view_h = std::max(1, static_cast<int>(lt_.excl_list.bottom - lt_.excl_list.top));
        if (total_h > view_h) {
            excl_scroll_ = scrollbar_offset_from_point(lt_.excl_scroll, pt, total_h, view_h, excl_scroll_);
            excl_scroll_ = std::max(0, std::min(excl_scroll_, total_h - view_h));
        }
        return true;
    }
    if (rect_contains(lt_.excl_list, pt)) {
        const RECT list = inset_rect(lt_.excl_list, s(2), s(2));
        const int row_h = s(30);
        for (int i = 0; i < static_cast<int>(model_.settings.exclusions.size()); ++i) {
            RECT r{ list.left + s(4), list.top + s(2) + i * row_h - excl_scroll_, list.right - s(4),
                    list.top + s(2) + (i + 1) * row_h - excl_scroll_ };
            if (!rect_contains(r, pt))
                continue;
            if (r.top < list.top || r.bottom > list.bottom)
                return true;
            RECT remove_r{ r.right - s(78), r.top + s(3), r.right - s(4), r.bottom - s(3) };
            if (rect_contains(remove_r, pt))
                exclusions_remove(static_cast<size_t>(i));
            return true;
        }
        return true;
    }
    if (rect_contains(RECT{ lt_.excl_rule_card.right - s(20), lt_.excl_rule_list.top, lt_.excl_rule_card.right,
                            lt_.excl_rule_list.bottom },
                      pt)) {
        int total = 0;
        for (const Rule& rule : model_.rules)
            if (rule.detected)
                total += static_cast<int>(rule.excludes.size());
        int view_h = std::max(1, static_cast<int>(lt_.excl_rule_list.bottom - lt_.excl_rule_list.top));
        int total_h = total * s(24) + s(8);
        if (total_h > view_h) {
            excl_rule_scroll_ = scrollbar_offset_from_point(lt_.excl_rule_scroll, pt, total_h, view_h, excl_rule_scroll_);
            excl_rule_scroll_ = std::max(0, std::min(excl_rule_scroll_, total_h - view_h));
        }
        return true;
    }
    return false;
}

bool MainWindow::mouse_exclusions_move(POINT pt)
{
    (void)pt;
    return false;
}

bool MainWindow::wheel_exclusions(int delta, POINT pt)
{
    int lines = delta / WHEEL_DELTA;
    if (lines == 0)
        return false;
    if (rect_contains(lt_.excl_list_card, pt)) {
        int total_h = static_cast<int>(model_.settings.exclusions.size()) * s(30) + s(8);
        int view_h = std::max(1, static_cast<int>(lt_.excl_list.bottom - lt_.excl_list.top));
        int max_off = std::max(0, total_h - view_h);
        excl_scroll_ = std::max(0, std::min(excl_scroll_ - lines * s(30) * 3, max_off));
        return true;
    }
    if (rect_contains(lt_.excl_rule_card, pt)) {
        int total = 0;
        for (const Rule& rule : model_.rules)
            if (rule.detected)
                total += static_cast<int>(rule.excludes.size());
        int total_h = total * s(24) + s(8);
        int view_h = std::max(1, static_cast<int>(lt_.excl_rule_list.bottom - lt_.excl_rule_list.top));
        int max_off = std::max(0, total_h - view_h);
        excl_rule_scroll_ = std::max(0, std::min(excl_rule_scroll_ - lines * s(24) * 3, max_off));
        return true;
    }
    return false;
}

bool MainWindow::key_exclusions_down(UINT vk, bool ctrl, bool shift)
{
    (void)vk;
    (void)ctrl;
    (void)shift;
    return false;
}
