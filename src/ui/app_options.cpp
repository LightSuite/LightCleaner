#include "main_window.h"

#include <algorithm>

#include <windowsx.h>

#include "../core/format.h"
#include "../platform/util.h"

namespace {

struct AppOptionsState {
    MainWindow* owner = nullptr;
    size_t group_index = 0;
    std::wstring title;
    std::wstring subtitle;
    std::vector<size_t> rows; // rule indices (available rules of the app)
    int scroll = 0;
    int dpi = 96;
    Theme theme;
    UiFonts fonts;
    HWND hwnd = nullptr;
    bool done = false;
    RECT rc_list{};
    RECT rc_done{};
    RECT rc_close{};
    RECT rc_scroll{};
    bool dragging = false;
    int drag_y = 0;
    int drag_offset = 0;

    int s(int v) const { return MulDiv(v, dpi, 96); }
};

// Paints into the caller-provided DC/size; the WM_PAINT handler owns
// BeginPaint/EndPaint (tests render calls this windowless into a DIB).
void app_options_paint(AppOptionsState& st, HDC dc, int w, int h)
{
    Canvas c;
    if (!c.begin(dc, w, h, st.theme.card, st.dpi))
        return;
    const int pad = st.s(20);
    c.text(st.fonts.title, st.title, RECT{ pad, st.s(16), w - pad, st.s(42) },
           DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, st.theme.text);
    c.text(st.fonts.small, st.subtitle, RECT{ pad, st.s(42), w - pad, st.s(60) },
           DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, st.theme.text2);
    c.fill_rect(pad, st.s(64), w - pad, st.s(65), st.theme.border);

    st.rc_list = RECT{ pad, st.s(72), w - pad, h - st.s(66) };
    st.rc_scroll = RECT{ st.rc_list.right - st.s(kScrollTrackInset + kScrollTrackWidth), st.rc_list.top + st.s(2),
                         st.rc_list.right - st.s(kScrollTrackInset),
                         st.rc_list.bottom - st.s(2) };
    const int row_h = st.s(30);
    const int n = static_cast<int>(st.rows.size());
    const int total_h = n * row_h + st.s(6);
    const int view_h = std::max(1, static_cast<int>(st.rc_list.bottom - st.rc_list.top));
    const int max_scroll = std::max(0, total_h - view_h);
    if (st.scroll > max_scroll)
        st.scroll = max_scroll;

    POINT mouse{ -100000, -100000 };
    if (st.hwnd) {
        GetCursorPos(&mouse);
        ScreenToClient(st.hwnd, &mouse);
    }

    // Clip vertically by skipping rows outside the list; rows are drawn on the
    // card background so a partially visible row is approximated by its rect.
    for (int i = 0; i < n; ++i) {
        int y = st.rc_list.top + st.s(2) + i * row_h - st.scroll;
        if (y + row_h <= st.rc_list.top || y >= st.rc_list.bottom)
            continue;
        if (y < st.rc_list.top || y + row_h > st.rc_list.bottom)
            continue;
        const size_t idx = st.rows[static_cast<size_t>(i)];
        const Rule& rule = st.owner->model_.rules[idx];
        RECT r{ st.rc_list.left + st.s(4), y, st.rc_list.right - st.s(kScrollContentInset), y + row_h };
        bool hover = rect_contains(r, mouse);
        if (hover)
            c.round_fill(r.left, r.top + st.s(1), r.right, r.bottom - st.s(1), st.s(5), style_hover_fill(st.theme));
        bool on = st.owner->enabled_set_.count(rule.id) != 0;
        RECT box{ r.left + st.s(8), y + (row_h - st.s(17)) / 2, r.left + st.s(25), y + (row_h - st.s(17)) / 2 + st.s(17) };
        st.owner->paint_check(c, box, on, false, false, hover);

        // Badges on the right, size next to them.
        int right = r.right - st.s(8);
        std::wstring size_text;
        if (idx < st.owner->scan_results_.size() && idx < st.owner->scan_result_valid_.size() &&
            st.owner->scan_result_valid_[idx] && idx < st.owner->scan_requested_.size() &&
            st.owner->scan_requested_[idx]) {
            size_text = format_bytes(st.owner->scan_results_[idx].bytes);
        }
        if (!size_text.empty()) {
            c.text(st.fonts.small, size_text, RECT{ right - st.s(74), y, right, y + row_h },
                   DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, st.theme.text2);
            right -= st.s(82);
        }
        if (rule.risk != RiskClass::Safe || rule.needs_admin) {
            st.owner->paint_risk_badge(c, right, y + row_h / 2, rule);
            int badge_w = 0;
            if (rule.risk != RiskClass::Safe) {
                std::wstring label = rule.risk == RiskClass::Session ? L"Signs out" : risk_class_label(rule.risk);
                badge_w += st.owner->badge_width(c, label) + st.s(6);
            }
            if (rule.needs_admin)
                badge_w += st.owner->badge_width(c, L"Admin") + st.s(6);
            right -= badge_w + st.s(8);
        }
        c.text(st.fonts.body, rule_label_text(rule), RECT{ box.right + st.s(10), y, std::max(static_cast<int>(box.right) + st.s(30), right), y + row_h },
               DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, st.theme.text);
    }
    if (n == 0)
        st.owner->paint_empty(c, st.rc_list, L"No individual rules available", L"This app has no detected rules on this PC.");
    if (total_h > view_h) {
        RECT track_zone{ st.rc_list.right - st.s(kScrollContentInset), st.rc_list.top, st.rc_list.right, st.rc_list.bottom };
        bool hover = rect_contains(track_zone, mouse);
        draw_scrollbar(c, st.rc_scroll, total_h, view_h, st.scroll, hover, st.dragging, st.theme);
    }
    c.fill_rect(pad, h - st.s(62), w - pad, h - st.s(61), st.theme.border);

    int enabled_count = 0;
    for (size_t idx : st.rows)
        if (st.owner->enabled_set_.count(st.owner->model_.rules[idx].id))
            ++enabled_count;
    std::wstring summary = std::to_wstring(enabled_count) + L" of " + std::to_wstring(st.rows.size()) + L" rules enabled";
    c.text(st.fonts.small, summary, RECT{ pad, h - st.s(54), w - pad - st.s(120), h - st.s(18) },
           DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, st.theme.text2);
    st.rc_done = RECT{ w - pad - st.s(96), h - st.s(52), w - pad, h - st.s(20) };
    bool hover_done = rect_contains(st.rc_done, mouse);
    st.owner->paint_btn(c, st.rc_done, L"Done", ButtonKind::Accent, hover_done);
    c.end(0, 0);
}

LRESULT CALLBACK app_options_proc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam)
{
    AppOptionsState* st = reinterpret_cast<AppOptionsState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (msg == WM_NCCREATE) {
        CREATESTRUCTW* cs = reinterpret_cast<CREATESTRUCTW*>(lparam);
        st = static_cast<AppOptionsState*>(cs->lpCreateParams);
        st->hwnd = hwnd;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(st));
        return TRUE;
    }
    if (!st)
        return DefWindowProcW(hwnd, msg, wparam, lparam);
    switch (msg) {
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(hwnd, &ps);
        RECT rc;
        GetClientRect(hwnd, &rc);
        app_options_paint(*st, dc, rc.right, rc.bottom);
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_ERASEBKGND:
        return 1;
    case WM_MOUSEMOVE: {
        POINT pt{ GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam) };
        if (st->dragging) {
            int total_h = static_cast<int>(st->rows.size()) * st->s(30) + st->s(6);
            int view_h = std::max(1, static_cast<int>(st->rc_list.bottom - st->rc_list.top));
            int max_off = std::max(0, total_h - view_h);
            int thumb_h = std::max(24, static_cast<int>(static_cast<long long>(view_h) * view_h / std::max(1, total_h)));
            int usable = std::max(1, view_h - thumb_h);
            int dy = pt.y - st->drag_y;
            st->scroll = std::max(0, std::min(st->drag_offset + static_cast<int>(static_cast<long long>(dy) * max_off / usable), max_off));
        }
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    }
    case WM_LBUTTONDOWN: {
        POINT pt{ GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam) };
        SetCapture(hwnd);
        if (rect_contains(st->rc_done, pt)) {
            st->done = true;
            PostMessageW(hwnd, WM_CLOSE, 0, 0);
            return 0;
        }
        if (rect_contains(RECT{ st->rc_list.right - st->s(kScrollContentInset), st->rc_list.top, st->rc_list.right, st->rc_list.bottom }, pt)) {
            int total_h = static_cast<int>(st->rows.size()) * st->s(30) + st->s(6);
            int view_h = std::max(1, static_cast<int>(st->rc_list.bottom - st->rc_list.top));
            if (total_h > view_h) {
                st->scroll = scrollbar_offset_from_point(st->rc_scroll, pt, total_h, view_h, st->scroll);
                st->scroll = std::max(0, std::min(st->scroll, total_h - view_h));
                st->dragging = true;
                st->drag_y = pt.y;
                st->drag_offset = st->scroll;
            }
            return 0;
        }
        if (rect_contains(st->rc_list, pt)) {
            int row = (pt.y - (st->rc_list.top + st->s(2)) + st->scroll) / st->s(30);
            int ry = st->rc_list.top + st->s(2) + row * st->s(30) - st->scroll;
            if (row >= 0 && row < static_cast<int>(st->rows.size()) && pt.x < st->rc_list.right - st->s(kScrollContentInset) &&
                ry >= st->rc_list.top && ry + st->s(30) <= st->rc_list.bottom) {
                size_t idx = st->rows[static_cast<size_t>(row)];
                const Rule& rule = st->owner->model_.rules[idx];
                bool on = st->owner->enabled_set_.count(rule.id) != 0;
                st->owner->toggle_rule(idx, !on, true);
                EnableWindow(st->owner->hwnd(), FALSE);
                InvalidateRect(hwnd, nullptr, FALSE);
                InvalidateRect(st->owner->hwnd(), nullptr, FALSE);
            }
        }
        return 0;
    }
    case WM_LBUTTONUP:
        if (GetCapture() == hwnd)
            ReleaseCapture();
        st->dragging = false;
        return 0;
    case WM_MOUSEWHEEL: {
        int lines = GET_WHEEL_DELTA_WPARAM(wparam) / WHEEL_DELTA;
        int total_h = static_cast<int>(st->rows.size()) * st->s(30) + st->s(6);
        int view_h = std::max(1, static_cast<int>(st->rc_list.bottom - st->rc_list.top));
        int max_off = std::max(0, total_h - view_h);
        st->scroll = std::max(0, std::min(st->scroll - lines * st->s(30) * 3, max_off));
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    }
    case WM_KEYDOWN:
        if (wparam == VK_ESCAPE || wparam == VK_RETURN) {
            st->done = true;
            PostMessageW(hwnd, WM_CLOSE, 0, 0);
        }
        return 0;
    case WM_CLOSE:
        DestroyWindow(hwnd);
        return 0;
    case WM_DESTROY:
        // Alt+F4 or external close must end the modal loop (otherwise the
        // disabled owner would stay blocked with GetMessage waiting forever).
        st->done = true;
        return 0;
    default:
        break;
    }
    return DefWindowProcW(hwnd, msg, wparam, lparam);
}

void register_app_options_class()
{
    static bool registered = false;
    if (registered)
        return;
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = app_options_proc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = lc_runtime_window_class(L"LightCleaner.AppOptions");
    wc.style = CS_HREDRAW | CS_VREDRAW;
    RegisterClassExW(&wc);
    registered = true;
}

#ifdef LIGHTCLEANER_UX_HARNESS
// Tests-only seam (render/UX harness, never compiled into the app): receives
// the fully built per-app options state instead of showing a modal window.
bool (*g_ux_app_options_driver)(MainWindow&, AppOptionsState&) = nullptr;
#endif

} // namespace

void MainWindow::open_app_options_dialog(size_t group_index)
{
    if (group_index >= std_groups_.size())
        return;
    const AppGroup& group = std_groups_[group_index];
    register_app_options_class();

    AppOptionsState* st = new AppOptionsState();
    st->owner = this;
    st->group_index = group_index;
    st->title = group.name + L" options";
    st->subtitle = L"Every individual rule for this app (built-in and bundled Winapp2.ini). Sign-in rules ask first.";
    st->dpi = dpi_;
    st->theme = theme_;
    st->fonts = fonts_;
    for (size_t idx : group.rule_indices) {
        if (idx >= model_.rules.size())
            continue;
        if (!rule_is_available(model_.rules[idx]))
            continue;
        if (model_.rules[idx].source == RuleSource::Winapp3 && !model_.settings.show_undetected && !model_.rules[idx].detected)
            continue;
        st->rows.push_back(idx);
    }
    std::sort(st->rows.begin(), st->rows.end(), [this](size_t a, size_t b) {
        const Rule& ra = model_.rules[a];
        const Rule& rb = model_.rules[b];
        if (ra.risk != rb.risk)
            return static_cast<int>(ra.risk) < static_cast<int>(rb.risk);
        return rule_label_text(ra) < rule_label_text(rb);
    });

#ifdef LIGHTCLEANER_UX_HARNESS
    if (g_ux_app_options_driver && g_ux_app_options_driver(*this, *st)) {
        delete st;
        rebuild_clean_lists();
        InvalidateRect(hwnd_, nullptr, FALSE);
        return;
    }
#endif

    int w = s(560), h = s(560);
    RECT owner_rc{};
    GetWindowRect(hwnd_, &owner_rc);
    int x = owner_rc.left + ((owner_rc.right - owner_rc.left) - w) / 2;
    int y = owner_rc.top + ((owner_rc.bottom - owner_rc.top) - h) / 2;
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    if (GetMonitorInfoW(MonitorFromWindow(hwnd_, MONITOR_DEFAULTTONEAREST), &mi)) {
        if (x + w > mi.rcWork.right)
            x = mi.rcWork.right - w;
        if (y + h > mi.rcWork.bottom)
            y = mi.rcWork.bottom - h;
        if (x < mi.rcWork.left)
            x = mi.rcWork.left;
        if (y < mi.rcWork.top)
            y = mi.rcWork.top;
    }

    HWND dlg = CreateWindowExW(WS_EX_DLGMODALFRAME, lc_runtime_window_class(L"LightCleaner.AppOptions"),
                               st->title.c_str(), WS_POPUP | WS_VISIBLE | WS_CLIPCHILDREN, x, y, w, h, hwnd_,
                               nullptr, GetModuleHandleW(nullptr), st);
    if (!dlg) {
        delete st;
        return;
    }
    apply_window_theme(dlg, theme_);
    EnableWindow(hwnd_, FALSE);
    SetForegroundWindow(dlg);
    SetFocus(dlg);
    InvalidateRect(dlg, nullptr, FALSE);
    UpdateWindow(dlg);

    MSG msg{};
    bool saw_quit = false;
    UINT quit_code = 0;
    while (!st->done) {
        const BOOL got = GetMessageW(&msg, nullptr, 0, 0);
        if (got <= 0) {
            if (got == 0) {
                saw_quit = true;
                quit_code = static_cast<UINT>(msg.wParam);
            }
            break;
        }
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    if (IsWindow(dlg))
        DestroyWindow(dlg);
    EnableWindow(hwnd_, TRUE);
    SetForegroundWindow(hwnd_);
    delete st;
    if (saw_quit) {
        PostQuitMessage(static_cast<int>(quit_code));
        return;
    }

    // Recompute levels/sizes and refresh the window.
    rebuild_clean_lists();
    InvalidateRect(hwnd_, nullptr, FALSE);
}
