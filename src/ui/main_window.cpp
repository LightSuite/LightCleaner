#include "main_window.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <cwchar>
#include <functional>
#include <malloc.h>
#include <thread>

#include <windowsx.h>

#include "../app_version.h"
#include "../core/format.h"
#include "../core/schedule.h"
#include "../core/session_guard.h"
#include "../core/ui_scale.h"
#include "../core/window_placement.h"
#include "../platform/debloat.h"
#include "../platform/lightlink.h"
#include "../platform/process_state.h"
#include "../platform/shell_integration.h"
#include "../platform/startup.h"
#include "../platform/storage.h"
#include "../platform/task_scheduler.h"
#include "../platform/util.h"
#include "app_icon.h"
#include "themed_menu.h"

namespace {

constexpr int kMainLogicalWidth = 1180;
constexpr int kMainLogicalHeight = 760;

RECT work_area_for_window(HWND hwnd)
{
    MONITORINFO info{};
    info.cbSize = sizeof(info);
    const HMONITOR monitor = hwnd ? MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST) : nullptr;
    if (monitor && GetMonitorInfoW(monitor, &info))
        return info.rcWork;
    RECT work{};
    if (!SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0))
        work = RECT{ 0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN) };
    return work;
}

constexpr int kNavCount = 10;
const wchar_t* kNavLabels[] = { L"Clean", L"Boost", L"Optimize", L"Debloat", L"Schedule", L"Startup", L"Uninstaller", L"Integrations", L"Exclusions", L"Settings" };

// Caret blink period from the user's Windows setting (SPI/caret blink).
// INFINITE or 0 means the caret stays solid; poll slowly for setting changes.
constexpr UINT kCaretPollSolid = 1000;
UINT caret_blink_ms()
{
    const UINT blink = GetCaretBlinkTime();
    if (blink == 0 || blink == INFINITE)
        return kCaretPollSolid;
    return std::max<UINT>(100, blink);
}
bool caret_blinks()
{
    const UINT blink = GetCaretBlinkTime();
    return blink != 0 && blink != INFINITE;
}
const wchar_t* kNavGlyphs[] = { L"\uE74D", L"\uE945", L"\uE90F", L"\uE7C3", L"\uE823", L"\uE7E8", L"\uE71D", L"\uE774", L"\uE711", L"\uE713" };
const wchar_t* kPageTitles[] = { L"Clean", L"Boost", L"Optimize", L"Debloat", L"Schedule", L"Startup", L"Uninstaller", L"Integrations", L"Exclusions", L"Settings" };
const wchar_t* kPageSubtitlesStandard[] = {
    L"Pick a cleaning level per app. Nothing that signs you out is included below level 3.",
};
const wchar_t* kPageSubtitlesExpert[] = {
    L"Expert mode: every rule, including the bundled Winapp2.ini database.",
};
const wchar_t* kOtherSubtitles[] = {
    L"",
    L"Free up resources to help your PC run faster: temporary files and memory.",
    L"Real Explorer and Windows tweaks that keep default visuals and previews.",
    L"Turn off ads, suggestions, telemetry, AI and optional apps. Every row restores its original.",
    L"Automatic cleaning through Windows Task Scheduler. Runs even when the app is closed.",
    L"Programs that start with Windows. Disable first; delete only when you are sure.",
    L"Uninstall programs and remove leftover files, folders, shortcuts and registry keys.",
    L"Turn Explorer context-menu entries on or off and choose your default apps in one click.",
    L"Paths and registry keys that cleaning must never touch.",
    L"Safety, bundled database and application preferences.",
};

std::string wide_to_utf8(const std::wstring& text)
{
    if (text.empty())
        return {};
    int need = WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0,
                                   nullptr, nullptr);
    if (need <= 0)
        return {};
    std::string out(static_cast<size_t>(need), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), out.data(), need, nullptr,
                        nullptr);
    return out;
}

// ---- custom tray flyout (PC Manager style) --------------------------------

struct TrayRow {
    int id = 0;
    bool separator = false;
    std::wstring label;
    const wchar_t* glyph = L"";
};

struct TrayPopupState {
    HWND hwnd = nullptr;
    Theme theme;
    UiFonts fonts;
    int dpi = 96;
    int width = 0;
    int height = 0;
    std::vector<TrayRow> rows;
    std::wstring boost_status;
    std::wstring temp_text;
    int mem_pct = 0;
    int hover = -1;
    bool done = false;
    bool armed = false;
    int chosen = 0;
    bool boost_requested = false;
    std::function<void()> on_boost;
    std::function<bool()> boost_busy;
    std::function<std::wstring()> boost_result;
    std::function<std::wstring()> temp_text_fn;
    RECT rc_card{};
    RECT rc_boost{};
    std::vector<RECT> rc_rows;

    int s(int v) const { return MulDiv(v, dpi, 96); }
};

void tray_start_boost(TrayPopupState& st)
{
    if (st.boost_requested)
        return;
    st.boost_requested = true;
    st.boost_status = L"Boosting...";
    if (st.on_boost)
        st.on_boost();
    if (st.hwnd)
        SetTimer(st.hwnd, 1, 120, nullptr);
}

int tray_hit(const TrayPopupState& st, POINT pt)
{
    if (rect_contains(st.rc_boost, pt))
        return 4;
    for (size_t i = 0; i < st.rc_rows.size(); ++i) {
        if (!st.rows[i].separator && rect_contains(st.rc_rows[i], pt))
            return st.rows[i].id;
    }
    return -1;
}

void tray_layout(TrayPopupState& st)
{
    const int s = st.s(1);
    (void)s;
    const int pad = st.s(14);
    st.width = st.s(324);
    int y = pad;
    y += st.s(40) + st.s(12);
    st.rc_card = RECT{ pad, y, st.width - pad, y + st.s(148) };
    const int cpad = st.s(12);
    st.rc_boost = RECT{ st.rc_card.left + cpad, st.rc_card.bottom - cpad - st.s(34),
                        st.rc_card.right - cpad, st.rc_card.bottom - cpad };
    y = st.rc_card.bottom + st.s(10);
    st.rc_rows.clear();
    for (const TrayRow& row : st.rows) {
        const int h = row.separator ? st.s(9) : st.s(38);
        st.rc_rows.push_back(RECT{ pad - st.s(4), y, st.width - pad + st.s(4), y + h });
        y += h;
    }
    st.height = y + st.s(10);
}

void paint_tray_menu(TrayPopupState& st, HDC target, int w, int h)
{
    Canvas c;
    if (!c.begin(target, w, h, st.theme.card, st.dpi))
        return;
    const int pad = st.s(14);
    auto S = [&](int v) { return c.s(v); };
    c.ring(0, 0, w, h, S(12), 1, st.theme.border, st.theme.card);

    // Header: accent tile + app name/version.
    const int hdr_y = pad;
    const int tile = S(32);
    c.round_fill(pad, hdr_y, pad + tile, hdr_y + tile, S(8), st.theme.accent);
    c.text(st.fonts.icons, L"\uE945", RECT{ pad, hdr_y, pad + tile, hdr_y + tile },
           DT_CENTER, st.theme.on_accent);
    c.text(st.fonts.body_strong, L"LightCleaner",
           RECT{ pad + tile + S(10), hdr_y, w - pad, hdr_y + S(18) },
           DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, st.theme.text);
    c.text(st.fonts.small, L"v" LIGHTCLEANER_VERSION_WIDE,
           RECT{ pad + tile + S(10), hdr_y + S(17), w - pad, hdr_y + S(33) },
           DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, st.theme.text2);

    // PC boost card.
    const RECT card = st.rc_card;
    c.boxed(card.left, card.top, card.right, card.bottom, S(8), st.theme.bg, st.theme.border);
    const int cx0 = card.left + S(12), cx1 = card.right - S(12);
    int y = card.top + S(10);
    c.text(st.fonts.icons_small, L"\uE945", RECT{ cx0, y, cx0 + S(18), y + S(20) },
           DT_CENTER, st.theme.accent);
    c.text(st.fonts.body_strong, L"PC boost", RECT{ cx0 + S(22), y, cx1, y + S(20) },
           DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, st.theme.text);
    y += S(21);
    const std::wstring info = st.boost_requested
                                  ? L"Boosting... cleaning temp files and freeing memory"
                                  : (!st.boost_status.empty()
                                         ? st.boost_status
                                         : std::wstring(L"Free up resources to help your PC run faster."));
    c.text(st.fonts.small, info, RECT{ cx0, y, cx1, y + S(16) },
           DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX,
           (st.boost_requested || !st.boost_status.empty()) ? st.theme.accent : st.theme.text2);
    y += S(16) + S(7);
    const int col_gap = S(14);
    const int col_w = (cx1 - cx0 - col_gap) / 2;
    auto metric = [&](int x, const std::wstring& value, const std::wstring& label, double frac) {
        const int bar_w = S(5), bar_h = S(32);
        c.round_fill(x, y, x + bar_w, y + bar_h, bar_w / 2,
                     blend_color(st.theme.bg, st.theme.border, 0.7));
        const int fh = std::clamp(static_cast<int>(std::lround(bar_h * frac)), 0, bar_h);
        if (fh > 0)
            c.round_fill(x, y + bar_h - fh, x + bar_w, y + bar_h, bar_w / 2, st.theme.accent);
        const int tx = x + bar_w + S(8);
        c.text(st.fonts.body_strong, value, RECT{ tx, y - S(2), x + col_w, y + S(16) },
               DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, st.theme.text);
        c.text(st.fonts.small, label, RECT{ tx, y + S(15), x + col_w, y + S(32) },
               DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, st.theme.text2);
    };
    metric(cx0, std::to_wstring(st.mem_pct) + L"%", L"Memory usage", st.mem_pct / 100.0);
    metric(cx0 + col_w + col_gap, st.temp_text, L"Temporary files",
           st.boost_requested ? 0.35 : (st.temp_text != L"0 B" ? 0.9 : 0.0));
    const bool boost_hot = st.hover == 4 && !st.boost_requested;
    const COLORREF bfill = boost_hot ? style_accent_hover(st.theme) : st.theme.accent;
    c.round_fill(st.rc_boost.left, st.rc_boost.top, st.rc_boost.right, st.rc_boost.bottom, S(6),
                 bfill);
    c.text(st.fonts.button, st.boost_requested ? L"Boosting..." : L"Boost", st.rc_boost,
           DT_CENTER, st.theme.on_accent);

    // Rows.
    for (size_t i = 0; i < st.rows.size(); ++i) {
        const TrayRow& row = st.rows[i];
        const RECT r = st.rc_rows[i];
        if (row.separator) {
            const int sy = (r.top + r.bottom) / 2;
            c.fill_rect(pad, sy, w - pad, sy + 1, st.theme.border);
            continue;
        }
        const bool hot = st.hover == row.id;
        if (hot)
            c.round_fill(r.left, r.top + S(1), r.right, r.bottom - S(1), S(6),
                         row.id == 3 ? blend_color(st.theme.card, st.theme.bad, 0.14)
                                     : style_hover_card(st.theme));
        if (row.glyph && *row.glyph)
            c.text(st.fonts.icons_small, row.glyph,
                   RECT{ r.left + S(10), r.top, r.left + S(34), r.bottom }, DT_CENTER,
                   row.id == 3 && hot ? st.theme.bad : st.theme.text2);
        c.text(st.fonts.body, row.label,
               RECT{ r.left + S(40), r.top, r.right - S(10), r.bottom },
               DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX,
               row.id == 3 && hot ? st.theme.bad : st.theme.text);
    }
    c.end(0, 0);
}

LRESULT CALLBACK tray_menu_proc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam)
{
    TrayPopupState* st = reinterpret_cast<TrayPopupState*>(
        GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lparam);
        st = static_cast<TrayPopupState*>(cs->lpCreateParams);
        st->hwnd = hwnd;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(st));
        return TRUE;
    }
    if (!st)
        return DefWindowProcW(hwnd, msg, wparam, lparam);
    switch (msg) {
    case WM_NCHITTEST:
        // Always a client hit: the flyout has no resize borders or system
        // frame, so the OS must never show a sizing cursor over it.
        return HTCLIENT;
    case WM_SETCURSOR:
        // Force the arrow for every part of the flyout: never inherit a
        // resize/size-all or busy cursor from the owner or hit test.
        SetCursor(LoadCursorW(nullptr, IDC_ARROW));
        return TRUE;
    case WM_ERASEBKGND:
        return 1;
    case WM_ACTIVATE:
        if (st->armed && LOWORD(wparam) == WA_INACTIVE && !st->done) {
            st->done = true;
            PostMessageW(hwnd, WM_CLOSE, 0, 0);
        }
        return 0;
    case WM_CAPTURECHANGED:
        if (st->armed && !st->done && reinterpret_cast<HWND>(lparam) != hwnd) {
            st->done = true;
            PostMessageW(hwnd, WM_CLOSE, 0, 0);
        }
        return 0;
    case WM_PAINT: {
        PAINTSTRUCT ps{};
        HDC dc = BeginPaint(hwnd, &ps);
        RECT rc{};
        GetClientRect(hwnd, &rc);
        paint_tray_menu(*st, dc, rc.right - rc.left, rc.bottom - rc.top);
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_MOUSEMOVE: {
        SetCursor(LoadCursorW(nullptr, IDC_ARROW));
        POINT pt{ static_cast<short>(LOWORD(lparam)), static_cast<short>(HIWORD(lparam)) };
        const int hit = tray_hit(*st, pt);
        if (hit != st->hover) {
            st->hover = hit;
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;
    }
    case WM_LBUTTONUP: {
        POINT pt{ static_cast<short>(LOWORD(lparam)), static_cast<short>(HIWORD(lparam)) };
        RECT cr{};
        GetClientRect(hwnd, &cr);
        const int hit = rect_contains(cr, pt) ? tray_hit(*st, pt) : -1;
        if (hit == 4) {
            tray_start_boost(*st);
            InvalidateRect(hwnd, nullptr, FALSE);
        } else if (hit > 0) {
            st->chosen = hit;
            st->done = true;
            PostMessageW(hwnd, WM_CLOSE, 0, 0);
        } else if (!rect_contains(cr, pt)) {
            st->done = true;
            PostMessageW(hwnd, WM_CLOSE, 0, 0);
        }
        return 0;
    }
    case WM_RBUTTONUP:
    case WM_MBUTTONUP: {
        POINT pt{ static_cast<short>(LOWORD(lparam)), static_cast<short>(HIWORD(lparam)) };
        RECT cr{};
        GetClientRect(hwnd, &cr);
        if (!rect_contains(cr, pt) && !st->done) {
            st->done = true;
            PostMessageW(hwnd, WM_CLOSE, 0, 0);
        }
        return 0;
    }
    case WM_TIMER:
        if (wparam == 1) {
            st->mem_pct = memory_usage_percent();
            if (st->temp_text_fn)
                st->temp_text = st->temp_text_fn();
            if (st->boost_requested) {
                const bool busy = st->boost_busy ? st->boost_busy() : false;
                if (!busy) {
                    st->boost_requested = false;
                    if (st->boost_result)
                        st->boost_status = st->boost_result();
                    KillTimer(hwnd, 1);
                }
            }
            InvalidateRect(hwnd, nullptr, FALSE);
        } else if (wparam == 2) {
            if (st->armed && !st->done && GetForegroundWindow() != hwnd && GetCapture() != hwnd) {
                st->done = true;
                PostMessageW(hwnd, WM_CLOSE, 0, 0);
            }
        }
        return 0;
    case WM_KEYDOWN:
        if (wparam == VK_ESCAPE) {
            st->done = true;
            PostMessageW(hwnd, WM_CLOSE, 0, 0);
        } else if (wparam == VK_RETURN) {
            tray_start_boost(*st);
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;
    case WM_CLOSE:
        st->done = true;
        ReleaseCapture();
        DestroyWindow(hwnd);
        return 0;
    case WM_DESTROY:
        KillTimer(hwnd, 1);
        KillTimer(hwnd, 2);
        st->done = true;
        return 0;
    default:
        break;
    }
    return DefWindowProcW(hwnd, msg, wparam, lparam);
}

void register_tray_menu_class()
{
    static bool registered = false;
    if (registered)
        return;
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = tray_menu_proc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = lc_runtime_window_class(L"LightCleaner.TrayMenu");
    RegisterClassExW(&wc);
    registered = true;
}

int show_custom_tray_menu(HWND owner, const Theme& theme, const UiFonts& fonts, int dpi,
                          POINT screen_pt, const std::vector<std::wstring>& profiles,
                          const std::wstring& boost_status, bool boost_active,
                          const std::wstring& temp_text, std::function<void()> on_boost,
                          std::function<bool()> busy_fn, std::function<std::wstring()> result_fn,
                          std::function<std::wstring()> temp_fn)
{
    static bool open = false;
    if (open)
        return 0;
    register_tray_menu_class();
    TrayPopupState st;
    st.theme = theme;
    st.fonts = fonts;
    st.dpi = dpi > 0 ? dpi : 96;
    st.boost_status = boost_status;
    st.boost_requested = boost_active;
    st.temp_text = temp_text.empty() ? L"0 B" : temp_text;
    st.on_boost = std::move(on_boost);
    st.boost_busy = std::move(busy_fn);
    st.boost_result = std::move(result_fn);
    st.temp_text_fn = std::move(temp_fn);
    st.mem_pct = memory_usage_percent();
    st.rows.push_back({ 2, false, L"Analyze now", L"\uE721" });
    if (!profiles.empty()) {
        st.rows.push_back({ 0, true, L"", L"" });
        for (size_t i = 0; i < profiles.size(); ++i)
            st.rows.push_back({ 100 + static_cast<int>(i), false, profiles[i], L"\uE823" });
    }
    // Suite rule: the bottom row of every Light tray quick panel is always "Open Light<app>".
    st.rows.push_back({ 1, false, L"Open LightCleaner", L"\uE8A7" });
    tray_layout(st);

    // Unowned on purpose (nullptr parent, like the Suite/APM/Music tray
    // panels): an owned window is grouped with its owner in the z-order, so
    // foregrounding the panel raised the main window above whatever covered
    // it. Lifetime is handled explicitly by the modal loop below.
    (void)owner;
    const wchar_t* tray_cls = lc_runtime_window_class(L"LightCleaner.TrayMenu");
    HWND hwnd = CreateWindowExW(WS_EX_TOOLWINDOW, tray_cls,
                                lc_dev_mode() ? L"LightCleaner (DEV)" : L"LightCleaner",
                                WS_POPUP | WS_CLIPCHILDREN, 0, 0, st.width, st.height, nullptr, nullptr,
                                GetModuleHandleW(nullptr), &st);
    if (!hwnd)
        return 0;
    open = true;
    apply_window_theme(hwnd, theme);
    if (HRGN rgn = CreateRoundRectRgn(0, 0, st.width + 1, st.height + 1, st.s(24), st.s(24)))
        SetWindowRgn(hwnd, rgn, TRUE);
    RECT work{};
    HMONITOR mon = MonitorFromPoint(screen_pt, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    if (GetMonitorInfoW(mon, &mi))
        work = mi.rcWork;
    else
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
    const int margin = st.s(8);
    int x = work.right - st.width - margin;
    int y = work.bottom - st.height - margin;
    if (x < work.left)
        x = work.left;
    if (x + st.width > work.right)
        x = work.right - st.width;
    if (y < work.top)
        y = work.top;
    if (y + st.height > work.bottom)
        y = work.bottom - st.height;
    SetWindowPos(hwnd, HWND_TOPMOST, x, y, st.width, st.height, SWP_SHOWWINDOW);
    SetForegroundWindow(hwnd);
    SetFocus(hwnd);
    SetCapture(hwnd);
    st.armed = true;
    SetTimer(hwnd, 2, 200, nullptr);
    if (st.boost_requested)
        SetTimer(hwnd, 1, 120, nullptr);
    InvalidateRect(hwnd, nullptr, FALSE);
    UpdateWindow(hwnd);
    MSG msg{};
    bool saw_quit = false;
    UINT quit_code = 0;
    while (!st.done) {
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
    ReleaseCapture();
    if (IsWindow(hwnd))
        DestroyWindow(hwnd);
    open = false;
    if (saw_quit)
        PostQuitMessage(static_cast<int>(quit_code));
    return st.chosen;
}

} // namespace

const wchar_t* MainWindow::class_name()
{
    return lc_runtime_window_class(L"LightCleaner.MainWindow");
}

std::wstring MainWindow::window_title()
{
    // The product name lives in the integrated caption only; the version is
    // shown once, in Settings > About/Updates.
    return lc_dev_mode() ? std::wstring(L"LightCleaner (DEV)") : std::wstring(L"LightCleaner");
}

bool MainWindow::create(HINSTANCE instance, bool start_minimized, bool start_silent, std::wstring* error)
{
    instance_ = instance;
    start_minimized_ = start_minimized;
    silent_ = start_silent;
    theme_ = load_theme(0);

    monitor_dpi_ = static_cast<int>(GetDpiForSystem());
    if (monitor_dpi_ <= 0)
        monitor_dpi_ = 96;
    const RECT work = work_area_for_window(nullptr);
    dpi_ = resolve_ui_dpi(monitor_dpi_, work.right - work.left, work.bottom - work.top,
                          kMainLogicalWidth, kMainLogicalHeight);
    rebuild_fonts();
    icon_small_ = create_themed_app_icon(theme_, GetSystemMetrics(SM_CXSMICON));
    icon_big_ = create_themed_app_icon(theme_, GetSystemMetrics(SM_CXICON));
    icon_sidebar_ = create_themed_app_icon(theme_, s(24));

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = wnd_proc;
    wc.hInstance = instance;
    wc.hIcon = icon_big_;
    wc.hIconSm = icon_small_;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = class_name();
    RegisterClassExW(&wc);

    int w = s(kMainLogicalWidth), h = s(kMainLogicalHeight);
    if (w > work.right - work.left)
        w = work.right - work.left;
    if (h > work.bottom - work.top)
        h = work.bottom - work.top;
    int x = work.left + ((work.right - work.left) - w) / 2;
    int y = work.top + ((work.bottom - work.top) - h) / 2;

    std::wstring title = window_title();
    hwnd_ = CreateWindowExW(0, class_name(), title.c_str(), WS_OVERLAPPEDWINDOW, x, y, w, h, nullptr, nullptr,
                            instance, this);
    if (!hwnd_) {
        if (error)
            *error = create_error_.empty() ? L"Could not create the main window." : create_error_;
        return false;
    }
    sync_ui_scale(nullptr, true);
    if (!model_ok_) {
        if (error)
            *error = create_error_.empty() ? L"Could not load the rule database." : create_error_;
        return false;
    }
    apply_saved_placement();
    if (!start_minimized_ && !silent_) {
        ShowWindow(hwnd_, model_.settings.window_maximized ? SW_SHOWMAXIMIZED : SW_SHOW);
        UpdateWindow(hwnd_);
        bring_to_front();
        maybe_offer_shortcuts();
    }
    return true;
}

void MainWindow::apply_saved_placement()
{
    if (!hwnd_ || !model_ok_)
        return;
    const AppSettings& st = model_.settings;
    if (st.window_w <= 0 || st.window_h <= 0)
        return;
    RECT saved{ st.window_x, st.window_y, st.window_x + st.window_w, st.window_y + st.window_h };
    RECT work = work_area_for_window(hwnd_);
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    const HMONITOR mon = MonitorFromRect(&saved, MONITOR_DEFAULTTONEAREST);
    if (mon && GetMonitorInfoW(mon, &mi))
        work = mi.rcWork;
    int x = st.window_x, y = st.window_y, w = st.window_w, h = st.window_h;
    window_placement_clamp(x, y, w, h, work.left, work.top, work.right, work.bottom, s(1000), s(640),
                           s(kMainLogicalWidth), s(kMainLogicalHeight));
    adjusting_window_ = true;
    SetWindowPos(hwnd_, nullptr, x, y, w, h, SWP_NOZORDER | SWP_NOACTIVATE);
    adjusting_window_ = false;
    RECT rc{};
    GetClientRect(hwnd_, &rc);
    client_w_ = rc.right - rc.left;
    client_h_ = rc.bottom - rc.top;
    relayout();
}

void MainWindow::capture_window_placement()
{
    if (!hwnd_ || !model_ok_ || adjusting_window_)
        return;
    if (IsIconic(hwnd_))
        return; // keep the last normal rect and maximized state
    AppSettings& st = model_.settings;
    if (IsZoomed(hwnd_)) {
        st.window_maximized = true;
        return;
    }
    RECT rc{};
    if (!GetWindowRect(hwnd_, &rc))
        return;
    const int w = rc.right - rc.left;
    const int h = rc.bottom - rc.top;
    if (w <= 0 || h <= 0)
        return;
    st.window_maximized = false;
    st.window_x = rc.left;
    st.window_y = rc.top;
    st.window_w = w;
    st.window_h = h;
}

void MainWindow::maybe_offer_shortcuts()
{
    if (lc_dev_mode())
        return;
    const bool have_desktop = desktop_shortcut_exists();
    const bool have_start = start_menu_shortcut_exists();
    if (have_desktop && have_start)
        return;
    if (model_.settings.shortcuts_prompted)
        return;
    int r = dialog_message(hwnd_, theme_, dpi_, L"Create shortcuts",
                           L"Create Desktop and Start Menu shortcuts for LightCleaner?",
                           { L"Create shortcuts", L"Not now" }, -1, 0);
    if (r == 0 && create_app_shortcuts())
        set_status(L"Desktop and Start Menu shortcuts created.");
    model_.settings.shortcuts_prompted = true;
    persist_settings();
}

void MainWindow::destroy()
{
    if (hwnd_) {
        DestroyWindow(hwnd_);
        hwnd_ = nullptr;
    }
}

void MainWindow::bring_to_front()
{
    if (!hwnd_)
        return;
    HWND fg = GetForegroundWindow();
    const DWORD fg_tid = fg ? GetWindowThreadProcessId(fg, nullptr) : 0;
    const DWORD self_tid = GetCurrentThreadId();
    const bool attached = fg_tid && fg_tid != self_tid &&
                          AttachThreadInput(self_tid, fg_tid, TRUE) != FALSE;
    BringWindowToTop(hwnd_);
    SetForegroundWindow(hwnd_);
    SetActiveWindow(hwnd_);
    if (attached)
        AttachThreadInput(self_tid, fg_tid, FALSE);
    if (GetForegroundWindow() != hwnd_) {
        SetWindowPos(hwnd_, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
        SetWindowPos(hwnd_, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
        SetForegroundWindow(hwnd_);
    }
    if (GetForegroundWindow() != hwnd_)
        SwitchToThisWindow(hwnd_, TRUE);
    SetFocus(hwnd_);
}

void MainWindow::open_show()
{
    if (!hwnd_)
        return;
    if (silent_) {
        // Leaving --silent startup: restore the tray and republish visible=1.
        silent_ = false;
        if (!tray_added_)
            tray_added_ = tray_.add(hwnd_, icon_big_, lc_tray_tooltip(lc_dev_mode()));
    }
    if (IsIconic(hwnd_))
        ShowWindow(hwnd_, SW_RESTORE);
    else if (model_.settings.window_maximized)
        ShowWindow(hwnd_, SW_SHOWMAXIMIZED);
    else
        ShowWindow(hwnd_, SW_SHOW);
    bring_to_front();
    publish_link_state();
}

void MainWindow::request_auto_clean(const std::wstring& profile)
{
    (void)profile;
}

LRESULT CALLBACK MainWindow::wnd_proc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam)
{
    MainWindow* self = reinterpret_cast<MainWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (msg == WM_NCCREATE) {
        CREATESTRUCTW* cs = reinterpret_cast<CREATESTRUCTW*>(lparam);
        self = static_cast<MainWindow*>(cs->lpCreateParams);
        self->hwnd_ = hwnd;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        return DefWindowProcW(hwnd, msg, wparam, lparam);
    }
    if (!self)
        return DefWindowProcW(hwnd, msg, wparam, lparam);
    return self->handle_message(msg, wparam, lparam);
}

LRESULT MainWindow::handle_message(UINT msg, WPARAM wparam, LPARAM lparam)
{
    switch (msg) {
    case WM_CREATE:
        return on_create(reinterpret_cast<HINSTANCE>(GetWindowLongPtrW(hwnd_, GWLP_HINSTANCE))) ? 0 : -1;
    case WM_DESTROY:
        on_destroy();
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(hwnd_, &ps);
        on_paint(dc, &ps.rcPaint);
        EndPaint(hwnd_, &ps);
        return 0;
    }
    case WM_SIZE:
        client_w_ = LOWORD(lparam);
        client_h_ = HIWORD(lparam);
        on_size();
        capture_window_placement();
        return 0;
    case WM_DPICHANGED: {
        int nd = HIWORD(wparam);
        const RECT* suggested = reinterpret_cast<const RECT*>(lparam);
        on_dpi_changed(nd, suggested);
        return 0;
    }
    case WM_DISPLAYCHANGE:
        sync_ui_scale(nullptr, true);
        return 0;
    case WM_MOVE:
        if (!adjusting_window_ && last_monitor_) {
            const HMONITOR monitor = MonitorFromWindow(hwnd_, MONITOR_DEFAULTTONEAREST);
            if (monitor && monitor != last_monitor_)
                sync_ui_scale(nullptr, false);
        }
        capture_window_placement();
        return 0;
    case WM_GETMINMAXINFO: {
        MINMAXINFO* mmi = reinterpret_cast<MINMAXINFO*>(lparam);
        mmi->ptMinTrackSize.x = s(1000);
        mmi->ptMinTrackSize.y = s(640);
        return 0;
    }
    case WM_SETTINGCHANGE:
        if (lparam && wcscmp(reinterpret_cast<const wchar_t*>(lparam), L"WorkArea") == 0) {
            sync_ui_scale(nullptr, false);
            return 0;
        }
        if (lparam && wcscmp(reinterpret_cast<const wchar_t*>(lparam), L"ImmersiveColorSet") == 0)
            on_theme_changed();
        return 0;
    case WM_MEASUREITEM:
    case WM_DRAWITEM:
        if (themed_menu_handle_message(hwnd_, msg, wparam, lparam, theme_, fonts_, dpi_))
            return TRUE;
        break;
    case WM_MOUSEMOVE: {
        POINT pt{ GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam) };
        if (!mouse_tracking_) {
            TRACKMOUSEEVENT tme{ sizeof(tme), TME_LEAVE, hwnd_, 0 };
            TrackMouseEvent(&tme);
            mouse_tracking_ = true;
        }
        on_mouse_move(pt);
        return 0;
    }
    case WM_MOUSELEAVE:
        mouse_tracking_ = false;
        on_mouse_leave();
        return 0;
    case WM_LBUTTONDOWN: {
        POINT pt{ GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam) };
        SetCapture(hwnd_);
        on_lbutton_down(pt);
        return 0;
    }
    case WM_LBUTTONUP: {
        POINT pt{ GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam) };
        if (GetCapture() == hwnd_)
            ReleaseCapture();
        on_lbutton_up(pt);
        return 0;
    }
    case WM_MOUSEWHEEL: {
        POINT pt{ GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam) };
        ScreenToClient(hwnd_, &pt);
        on_mouse_wheel(GET_WHEEL_DELTA_WPARAM(wparam), pt);
        return 0;
    }
    case WM_KEYDOWN:
        on_key_down(static_cast<UINT>(wparam));
        return 0;
    case WM_CHAR:
        on_char(static_cast<wchar_t>(wparam));
        return 0;
    case WM_TIMER:
        on_timer(static_cast<UINT_PTR>(wparam));
        return 0;
    case WM_TRAYICON: {
        const UINT ev = LOWORD(lparam);
        if (ev == WM_LBUTTONUP) {
            if (GetTickCount() - last_tray_dblclick_tick_ > static_cast<DWORD>(GetDoubleClickTime())) {
                GetCursorPos(&tray_click_pt_);
                SetTimer(hwnd_, 4, static_cast<UINT>(GetDoubleClickTime()), nullptr);
            }
        } else if (ev == WM_LBUTTONDBLCLK) {
            KillTimer(hwnd_, 4);
            last_tray_dblclick_tick_ = GetTickCount();
            open_show();
        } else if (ev == WM_RBUTTONUP || ev == WM_CONTEXTMENU) {
            KillTimer(hwnd_, 4);
            POINT pt{};
            GetCursorPos(&pt);
            show_tray_context_menu(pt);
        }
        return 0;
    }
    case WM_APP_SHOW:
        open_show();
        return 0;
    case WM_APP_QUIT:
        DestroyWindow(hwnd_);
        return 0;
    case WM_APP_UPDATE: {
        std::unique_ptr<UpdateMessage> msg(reinterpret_cast<UpdateMessage*>(lparam));
        if (msg)
            settings_on_update_message(std::move(msg));
        return 0;
    }
    case WM_APP_INT_SHELL:
    case WM_APP_INT_DEFAULTS:
    case WM_APP_INT_APPLY:
        integrations_poll();
        return 0;
    case WM_APP_SCAN: {
        long long idx = static_cast<long long>(static_cast<LONG_PTR>(lparam));
        on_scan_update(static_cast<size_t>(wparam), idx);
        return 0;
    }
    case WM_APP_CLEAN:
        on_clean_update();
        return 0;
    case WM_APP_TASK:
        on_uninstall_task(static_cast<int>(wparam));
        return 0;
    case WM_CLOSE:
        if (model_.settings.tray_on_close && tray_added_ && !closing_) {
            capture_window_placement();
            persist_settings();
            ShowWindow(hwnd_, SW_HIDE);
            return 0;
        }
        DestroyWindow(hwnd_);
        return 0;
    default:
        break;
    }
    return DefWindowProcW(hwnd_, msg, wparam, lparam);
}

bool MainWindow::on_create(HINSTANCE instance)
{
    instance_ = instance;
    // Allow an unelevated launcher/second instance to wake or quit this
    // elevated instance (--quit and the single-instance show path).
    ChangeWindowMessageFilterEx(hwnd_, WM_APP_SHOW, MSGFLT_ALLOW, nullptr);
    ChangeWindowMessageFilterEx(hwnd_, WM_APP_QUIT, MSGFLT_ALLOW, nullptr);
    if (!lc_dev_mode())
        startup_self_migrate_legacy();
    if (!model_.load(create_error_))
        return false;
    model_ok_ = true;
    if (model_.settings.nav_version < 2) {
        // Migrate persisted page indices: Boost was inserted after Clean.
        if (model_.settings.last_page >= 1)
            model_.settings.last_page += 1;
        model_.settings.nav_version = 2;
    }
    if (model_.settings.nav_version < 3) {
        // Optimize was inserted after Boost.
        if (model_.settings.last_page >= 2)
            model_.settings.last_page += 1;
        model_.settings.nav_version = 3;
    }
    if (model_.settings.nav_version < 4) {
        // Debloat was inserted after Optimize.
        if (model_.settings.last_page >= 3)
            model_.settings.last_page += 1;
        model_.settings.nav_version = 4;
    }
    if (model_.settings.nav_version < 5) {
        // Integrations was inserted after Uninstaller, before Exclusions.
        if (model_.settings.last_page >= 7)
            model_.settings.last_page += 1;
        model_.settings.nav_version = 5;
    }
    page_ = model_.settings.last_page;
    if (page_ < 0 || page_ >= kNavCount)
        page_ = PageClean;
    if (!lc_dev_mode() && page_ == PageSettings) {
        std::wstring autostart_exe;
        model_.settings.autostart = startup_self_is_enabled(autostart_exe);
    }

    rebuild_fonts();
    refresh_enabled_set();
    if (model_.first_run)
        model_.save_settings();
    if (page_ == PageClean) {
        rebuild_clean_lists();
    }
    if (page_ == PageSchedule) {
        schedule_select(0);
        schedule_refresh_tasks();
    } else if (page_ == PageStartup) {
        startup_refresh();
    } else if (page_ == PageUninstaller) {
        uninstall_refresh();
    }

    int threads = static_cast<int>(std::thread::hardware_concurrency());
    if (threads < 2)
        threads = 2;
    if (threads > 8)
        threads = 8;
    pool_.start(hwnd_, threads);

    if (!silent_)
        tray_added_ = tray_.add(hwnd_, icon_big_, lc_tray_tooltip(lc_dev_mode()));
    // No preview scan for a hidden/silent startup: Boost scans only when the
    // Boost page is opened or a command explicitly requests one.
    if (page_ == PageBoost)
        start_boost_preview();
    if (page_ == PageOptimize) {
        optimize_load_state();
    }
    if (page_ == PageDebloat) {
        debloat_load_state();
    }
    if (page_ == PageIntegrations) {
        integrations_ensure_loaded();
    }
    apply_window_theme(hwnd_, theme_);
    RECT rc{};
    GetClientRect(hwnd_, &rc);
    client_w_ = rc.right - rc.left;
    client_h_ = rc.bottom - rc.top;
    relayout();
    link_ready_ = false;
    if (!lc_dev_mode()) {
        link_ready_ = lightlink_init("cleaner") != 0;
        if (link_ready_) {
            refresh_link_last_clean();
            publish_link_state();
        }
    }
    SetTimer(hwnd_, 1, 530, nullptr);
    caret_blink_ms_ = caret_blink_ms();
    SetTimer(hwnd_, 7, caret_blink_ms_, nullptr);
    created_ = true;
    return true;
}

void MainWindow::on_destroy()
{
    capture_window_placement();
    if (model_ok_)
        persist_settings();
    closing_ = true;
    pool_.stop();
    KillTimer(hwnd_, 1);
    KillTimer(hwnd_, 2);
    KillTimer(hwnd_, 3);
    KillTimer(hwnd_, 4);
    KillTimer(hwnd_, 5);
    KillTimer(hwnd_, 6);
    KillTimer(hwnd_, 7);
    KillTimer(hwnd_, 8);
    if (tray_added_) {
        tray_.remove();
        tray_added_ = false;
    }
    debloat_clear_appx_cache();
    if (icon_big_) {
        DestroyIcon(icon_big_);
        icon_big_ = nullptr;
    }
    if (icon_small_) {
        DestroyIcon(icon_small_);
        icon_small_ = nullptr;
    }
    if (icon_sidebar_) {
        DestroyIcon(icon_sidebar_);
        icon_sidebar_ = nullptr;
    }
    PostQuitMessage(0);
}

void MainWindow::rebuild_fonts()
{
    fonts_ = make_ui_fonts(dpi_, 100);
}

void MainWindow::update_icons()
{
    HICON nb = create_themed_app_icon(theme_, GetSystemMetrics(SM_CXICON));
    HICON ns = create_themed_app_icon(theme_, GetSystemMetrics(SM_CXSMICON));
    if (nb) {
        if (icon_big_)
            DestroyIcon(icon_big_);
        icon_big_ = nb;
    }
    if (ns) {
        if (icon_small_)
            DestroyIcon(icon_small_);
        icon_small_ = ns;
    }
    // Sidebar wordmark icon: rendered at the exact physical size so it is
    // never resampled from the 16 px tray/window icon (which looks pixelated).
    if (HICON nb_side = create_themed_app_icon(theme_, s(24))) {
        if (icon_sidebar_)
            DestroyIcon(icon_sidebar_);
        icon_sidebar_ = nb_side;
    }
    if (hwnd_) {
        SendMessageW(hwnd_, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(icon_big_));
        SendMessageW(hwnd_, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(icon_small_));
        SetClassLongPtrW(hwnd_, GCLP_HICON, reinterpret_cast<LONG_PTR>(icon_big_));
        SetClassLongPtrW(hwnd_, GCLP_HICONSM, reinterpret_cast<LONG_PTR>(icon_small_));
    }
    if (tray_added_ && icon_big_)
        tray_.update_icon(icon_big_);
}

void MainWindow::on_size()
{
    if (client_w_ <= 0 || client_h_ <= 0)
        return;
    relayout();
    // No synchronous UpdateWindow: WM_SIZE arrives in bursts during the
    // modal sizing loop and each forced full paint makes resizing stutter.
    // The invalidated region paints on the normal WM_PAINT cadence.
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void MainWindow::sync_ui_scale(const RECT* suggested, bool recenter)
{
    if (!hwnd_)
        return;
    const int window_dpi = static_cast<int>(GetDpiForWindow(hwnd_));
    if (window_dpi > 0)
        monitor_dpi_ = window_dpi;
    const HMONITOR monitor = MonitorFromWindow(hwnd_, MONITOR_DEFAULTTONEAREST);
    const RECT work = work_area_for_window(hwnd_);
    const int work_w = work.right - work.left;
    const int work_h = work.bottom - work.top;
    const int new_dpi =
        resolve_ui_dpi(monitor_dpi_, work_w, work_h, kMainLogicalWidth, kMainLogicalHeight);
    const bool scale_changed = new_dpi != dpi_;
    dpi_ = new_dpi;
    last_monitor_ = monitor;
    if (scale_changed) {
        rebuild_fonts();
        update_icons();
    }

    RECT current{};
    GetWindowRect(hwnd_, &current);
    int outer_w = current.right - current.left;
    int outer_h = current.bottom - current.top;
    if (scale_changed || recenter) {
        outer_w = s(kMainLogicalWidth);
        outer_h = s(kMainLogicalHeight);
    }
    if (outer_w > work_w)
        outer_w = work_w;
    if (outer_h > work_h)
        outer_h = work_h;
    int x = suggested ? suggested->left : current.left;
    int y = suggested ? suggested->top : current.top;
    if (recenter || (!suggested && scale_changed)) {
        x = work.left + (work_w - outer_w) / 2;
        y = work.top + (work_h - outer_h) / 2;
    }
    x = std::clamp<int>(x, work.left, std::max<int>(work.left, work.right - outer_w));
    y = std::clamp<int>(y, work.top, std::max<int>(work.top, work.bottom - outer_h));

    adjusting_window_ = true;
    SetWindowPos(hwnd_, nullptr, x, y, outer_w, outer_h, SWP_NOZORDER | SWP_NOACTIVATE);
    adjusting_window_ = false;
    RECT rc{};
    GetClientRect(hwnd_, &rc);
    client_w_ = rc.right - rc.left;
    client_h_ = rc.bottom - rc.top;
    relayout();
    InvalidateRect(hwnd_, nullptr, FALSE);
    UpdateWindow(hwnd_);
}

void MainWindow::on_dpi_changed(int new_dpi, const RECT* suggested)
{
    if (new_dpi > 0)
        monitor_dpi_ = new_dpi;
    sync_ui_scale(suggested, false);
}

void MainWindow::on_theme_changed()
{
    theme_ = load_theme(0);
    update_icons();
    apply_window_theme(hwnd_, theme_);
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void MainWindow::relayout()
{
    const int W = client_w_, H = client_h_;
    lt_ = Layout{};
    // Mica navigation pane + rounded content layer (Windows 11 Settings).
    lt_.sidebar = RECT{ 0, 0, s(220), H };
    const int cx0 = s(220) + s(24);
    const int cx1 = W - s(24);
    lt_.content = RECT{ cx0, 0, cx1, H };
    lt_.title = RECT{ cx0, s(12), cx1, s(48) };
    lt_.subtitle = RECT{ cx0, s(48), cx1, s(68) };

    const int btn_w = s(124), btn_h = s(32), by = s(16);
    lt_.btn_primary = RECT{ cx1 - btn_w, by, cx1, by + btn_h };
    const int seg_w = s(92), seg_h = s(32), seg_y = by;
    lt_.seg_expert = RECT{ cx1 - btn_w - s(8) - seg_w, seg_y, cx1 - btn_w - s(8), seg_y + seg_h };
    lt_.seg_std = RECT{ lt_.seg_expert.left - seg_w, seg_y, lt_.seg_expert.left, seg_y + seg_h };
    const int search_w = s(240);
    lt_.search = RECT{ lt_.seg_std.left - s(12) - search_w, seg_y, lt_.seg_std.left - s(12), seg_y + seg_h };
    lt_.btn_stop = RECT{ lt_.btn_primary.left - s(8) - s(92), by, lt_.btn_primary.left - s(8), by + btn_h };

    const int top = s(80);
    const int bottom = H - s(24);

    if (page_ == PageBoost) {
        const int card_h = std::min(s(330), std::max(s(280), bottom - top));
        lt_.boost_card = RECT{ cx0, top, cx1, top + card_h };
        const int pad = s(24);
        lt_.boost_btn = RECT{ lt_.boost_card.left + pad, lt_.boost_card.bottom - pad - s(44),
                              lt_.boost_card.right - pad, lt_.boost_card.bottom - pad };
    } else if (page_ == PageOptimize) {
        const auto& tweaks = tune_catalog();
        const int head_h = s(36);
        const int row_h = s(64);
        const int card_gap = s(10);
        const int pad_x = s(18);
        int counts[kTuneCategoryCount] = {};
        for (const TuneTweak& t : tweaks) {
            const int ci = static_cast<int>(t.category);
            if (ci >= 0 && ci < kTuneCategoryCount)
                ++counts[ci];
        }
        const int summary_h = s(64);
        // Sticky bottom bar matches Debloat; the tweak cards fill the area above.
        const int summary_top = bottom - summary_h;
        const int tweak_bottom = summary_top - s(8);
        int content_h = s(8) + s(8);
        int used_cats = 0;
        for (int c = 0; c < kTuneCategoryCount; ++c) {
            if (counts[c] == 0)
                continue;
            content_h += head_h + counts[c] * row_h + s(8);
            ++used_cats;
        }
        if (used_cats > 1)
            content_h += (used_cats - 1) * card_gap;
        lt_.opt_content_h = content_h;
        const int view_h = std::max(1, tweak_bottom - top);
        const int max_scroll = std::max(0, content_h - view_h);
        if (optimize_scroll_ > max_scroll)
            optimize_scroll_ = max_scroll;
        if (optimize_scroll_ < 0)
            optimize_scroll_ = 0;
        lt_.opt_card = RECT{ cx0, top, cx1, tweak_bottom };
        lt_.opt_scroll = RECT{ cx1 - s(kScrollTrackInset + kScrollTrackWidth), top + s(12), cx1 - s(kScrollTrackInset), tweak_bottom - s(12) };
        const int opt_card_r = cx1 - s(kScrollContentInset);
        lt_.opt_cat_card.assign(kTuneCategoryCount, RECT{});
        lt_.opt_tweak_row.assign(tweaks.size(), RECT{});
        lt_.opt_tweak_check.assign(tweaks.size(), RECT{});
        int y = top + s(8) - optimize_scroll_;
        bool first_cat = true;
        for (int c = 0; c < kTuneCategoryCount; ++c) {
            if (counts[c] == 0)
                continue;
            if (!first_cat)
                y += card_gap;
            first_cat = false;
            const int h = head_h + counts[c] * row_h + s(8);
            lt_.opt_cat_card[static_cast<size_t>(c)] = RECT{ cx0, y, opt_card_r, y + h };
            y += h;
        }
        lt_.opt_summary = RECT{ cx0, summary_top, cx1, bottom };
        {
            const int btn_y = summary_top + (summary_h - s(32)) / 2;
            int bx = cx1 - pad_x;
            lt_.opt_btn_explorer = RECT{ bx - s(142), btn_y, bx, btn_y + s(32) };
            bx = lt_.opt_btn_explorer.left - s(8);
            lt_.opt_btn_rebuild = RECT{ bx - s(132), btn_y, bx, btn_y + s(32) };
            bx = lt_.opt_btn_rebuild.left - s(8);
            lt_.opt_btn_defaults = RECT{ bx - s(140), btn_y, bx, btn_y + s(32) };
            bx = lt_.opt_btn_defaults.left - s(8);
            lt_.opt_btn_standard = RECT{ bx - s(168), btn_y, bx, btn_y + s(32) };
            bx = lt_.opt_btn_standard.left - s(8);
            lt_.opt_btn_safe = RECT{ bx - s(130), btn_y, bx, btn_y + s(32) };
        }
        int ry[kTuneCategoryCount] = {};
        for (int c = 0; c < kTuneCategoryCount; ++c)
            ry[c] = lt_.opt_cat_card[static_cast<size_t>(c)].top + head_h;
        for (size_t i = 0; i < tweaks.size(); ++i) {
            const int ci = static_cast<int>(tweaks[i].category);
            if (ci < 0 || ci >= kTuneCategoryCount)
                continue;
            const RECT card = lt_.opt_cat_card[static_cast<size_t>(ci)];
            int& row_y = ry[ci];
            lt_.opt_tweak_row[i] = RECT{ card.left + s(2), row_y, card.right - s(2), row_y + row_h };
            lt_.opt_tweak_check[i] = RECT{ card.left + pad_x, row_y + (row_h - s(20)) / 2,
                                           card.left + pad_x + s(20), row_y + (row_h + s(20)) / 2 };
            row_y += row_h;
        }
    } else if (page_ == PageDebloat) {
        const auto& tweaks = debloat_catalog();
        const int head_h = s(36);
        const int row_h = s(64);
        const int card_gap = s(10);
        const int pad_x = s(18);
        int counts[kDebloatCategoryCount] = {};
        for (const DebloatTweak& t : tweaks) {
            const int ci = static_cast<int>(t.category);
            if (ci >= 0 && ci < kDebloatCategoryCount)
                ++counts[ci];
        }
        const int summary_h = s(64);
        const int summary_top = bottom - summary_h;
        const int list_bottom = summary_top - s(8);
        int content_h = s(8) + s(8);
        int used_cats = 0;
        for (int c = 0; c < kDebloatCategoryCount; ++c) {
            if (counts[c] == 0)
                continue;
            content_h += head_h + counts[c] * row_h + s(8);
            ++used_cats;
        }
        if (used_cats > 1)
            content_h += (used_cats - 1) * card_gap;
        lt_.deb_content_h = content_h;
        const int view_h = std::max(1, list_bottom - top);
        const int max_scroll = std::max(0, content_h - view_h);
        if (debloat_scroll_ > max_scroll)
            debloat_scroll_ = max_scroll;
        if (debloat_scroll_ < 0)
            debloat_scroll_ = 0;
        lt_.deb_card = RECT{ cx0, top, cx1, list_bottom };
        lt_.deb_scroll = RECT{ cx1 - s(kScrollTrackInset + kScrollTrackWidth), top + s(12), cx1 - s(kScrollTrackInset), list_bottom - s(12) };
        const int deb_card_r = cx1 - s(kScrollContentInset);
        lt_.deb_cat_card.assign(kDebloatCategoryCount, RECT{});
        lt_.deb_row.assign(tweaks.size(), RECT{});
        lt_.deb_check.assign(tweaks.size(), RECT{});
        int y = top + s(8) - debloat_scroll_;
        bool first_cat = true;
        for (int c = 0; c < kDebloatCategoryCount; ++c) {
            if (counts[c] == 0)
                continue;
            if (!first_cat)
                y += card_gap;
            first_cat = false;
            const int h = head_h + counts[c] * row_h + s(8);
            lt_.deb_cat_card[static_cast<size_t>(c)] = RECT{ cx0, y, deb_card_r, y + h };
            y += h;
        }
        int ry[kDebloatCategoryCount] = {};
        for (int c = 0; c < kDebloatCategoryCount; ++c)
            ry[c] = lt_.deb_cat_card[static_cast<size_t>(c)].top + head_h;
        for (size_t i = 0; i < tweaks.size(); ++i) {
            const int ci = static_cast<int>(tweaks[i].category);
            if (ci < 0 || ci >= kDebloatCategoryCount)
                continue;
            const RECT card = lt_.deb_cat_card[static_cast<size_t>(ci)];
            int& row_y = ry[ci];
            lt_.deb_row[i] = RECT{ card.left + s(2), row_y, card.right - s(2), row_y + row_h };
            lt_.deb_check[i] = RECT{ card.left + pad_x, row_y + (row_h - s(20)) / 2,
                                     card.left + pad_x + s(20), row_y + (row_h + s(20)) / 2 };
            row_y += row_h;
        }
        lt_.deb_summary = RECT{ cx0, summary_top, cx1, bottom };
        const int btn_y = summary_top + (summary_h - s(32)) / 2;
        int bx = cx1 - pad_x;
        lt_.deb_btn_explorer = RECT{ bx - s(142), btn_y, bx, btn_y + s(32) };
        bx = lt_.deb_btn_explorer.left - s(8);
        lt_.deb_btn_defaults = RECT{ bx - s(140), btn_y, bx, btn_y + s(32) };
        bx = lt_.deb_btn_defaults.left - s(8);
        lt_.deb_btn_standard = RECT{ bx - s(168), btn_y, bx, btn_y + s(32) };
        bx = lt_.deb_btn_standard.left - s(8);
        lt_.deb_btn_safe = RECT{ bx - s(130), btn_y, bx, btn_y + s(32) };
    } else if (page_ == PageClean) {
        lt_.footer = RECT{ cx0, H - s(24) - s(48), cx1, H - s(24) };
        lt_.footer_action = RECT{ lt_.footer.right - s(16) - s(132), lt_.footer.top + s(8), lt_.footer.right - s(16),
                                  lt_.footer.bottom - s(8) };
        lt_.footer_link = RECT{ lt_.footer_action.left - s(8) - s(92), lt_.footer.top + s(8),
                                lt_.footer_action.left - s(8), lt_.footer.bottom - s(8) };
        lt_.footer_dismiss = RECT{ lt_.footer_link.left - s(6) - s(88), lt_.footer.top + s(8),
                                   lt_.footer_link.left - s(6), lt_.footer.bottom - s(8) };
        const int body_top = top;
        const int body_bottom = lt_.footer.top - s(8);
        // Shared global level bar (Off / 1 Minimal / 2 Standard / 3 Full) in
        // both Standard and Expert mode; Expert keeps the detailed tree below.
        lt_.std_global_bar = RECT{ cx0, body_top, cx1, body_top + s(42) };
        {
            int gw = s(92), ggap = s(4);
            int gx = cx1 - s(16) - (gw * 4 + ggap * 3);
            int gy = body_top + (s(42) - s(28)) / 2;
            for (int k = 0; k < 4; ++k)
                lt_.std_global_pill[k] = RECT{ gx + k * (gw + ggap), gy, gx + k * (gw + ggap) + gw, gy + s(28) };
        }
        const int content_top = body_top + s(42) + s(8);
        if (model_.settings.expert_mode) {
            int total_w = cx1 - cx0 - s(8);
            int tree_w = total_w * 60 / 100;
            lt_.tree_card = RECT{ cx0, content_top, cx0 + tree_w, body_bottom };
            lt_.tree_head = RECT{ lt_.tree_card.left, content_top, lt_.tree_card.right, content_top + s(30) };
            lt_.tree_body = RECT{ lt_.tree_card.left + s(1), content_top + s(30), lt_.tree_card.right - s(1),
                                  body_bottom - s(1) };
            lt_.tree_scroll = RECT{ lt_.tree_body.right - s(kScrollTrackInset + kScrollTrackWidth), lt_.tree_body.top + s(2),
                                    lt_.tree_body.right - s(kScrollTrackInset), lt_.tree_body.bottom - s(4) };
            lt_.details_card = RECT{ lt_.tree_card.right + s(8), content_top, cx1, body_bottom };
            int d_h = body_bottom - content_top;
            lt_.details_btn_view = RECT{ lt_.details_card.left + s(16), body_bottom - s(16) - s(32),
                                         lt_.details_card.left + s(16) + s(96), body_bottom - s(16) };
            lt_.details_btn_exclude = RECT{ lt_.details_btn_view.right + s(8), lt_.details_btn_view.top,
                                            lt_.details_btn_view.right + s(8) + s(104), lt_.details_btn_view.bottom };
            int items_top = content_top + d_h * 56 / 100;
            lt_.details_items = RECT{ lt_.details_card.left + s(1), items_top, lt_.details_card.right - s(1),
                                      lt_.details_btn_view.top - s(8) };
            lt_.details_items_scroll = RECT{ lt_.details_items.right - s(kScrollTrackInset + kScrollTrackWidth), lt_.details_items.top + s(2),
                                             lt_.details_items.right - s(kScrollTrackInset), lt_.details_items.bottom - s(2) };
        } else {
            lt_.std_list = RECT{ cx0, content_top, cx1, body_bottom };
            lt_.std_scroll = RECT{ cx1 - s(kScrollTrackInset + kScrollTrackWidth), content_top + s(4), cx1 - s(kScrollTrackInset), body_bottom - s(4) };
        }
    } else if (page_ == PageSchedule) {
        lt_.sched_list_card = RECT{ cx0, top, cx0 + s(268), bottom };
        lt_.sched_list = RECT{ lt_.sched_list_card.left + s(1), lt_.sched_list_card.top + s(8),
                               lt_.sched_list_card.right - s(1), bottom - s(52) };
        lt_.sched_scroll = RECT{ lt_.sched_list.right - s(kScrollTrackInset + kScrollTrackWidth), lt_.sched_list.top + s(2),
                                 lt_.sched_list.right - s(kScrollTrackInset), lt_.sched_list.bottom - s(2) };
        lt_.sched_new = RECT{ lt_.sched_list_card.left + s(12), bottom - s(12) - s(30),
                              lt_.sched_list_card.right - s(12), bottom - s(12) };
        lt_.sched_editor_card = RECT{ lt_.sched_list_card.right + s(8), top, cx1, bottom };
        const int px = lt_.sched_editor_card.left + s(20);
        const int pr = lt_.sched_editor_card.right - s(20);
        const int cw = pr - px;
        int y = top + s(18);
        lt_.sched_name = RECT{ px, y, px + cw / 2, y + s(32) };
        lt_.sched_enabled = RECT{ px + cw / 2 + s(16), y + s(4), px + cw / 2 + s(16) + s(24), y + s(28) };
        y += s(32) + s(16);
        int fw = cw / 5;
        for (int i = 0; i < 5; ++i)
            lt_.sched_freq[i] = RECT{ px + i * fw, y, px + (i + 1) * fw - (i < 4 ? s(4) : 0), y + s(28) };
        y += s(28) + s(24);
        // Schedule value row: controls are placed from px according to the
        // selected profile's frequency so they always fit the editor card,
        // even at the minimum window size.
        int sched_freq = 0;
        if (sched_selected_ >= 0 && sched_selected_ < static_cast<int>(model_.settings.profiles.size()))
            sched_freq = model_.settings.profiles[static_cast<size_t>(sched_selected_)].frequency;
        auto place_stepper = [&](RECT& minus_r, RECT& val_r, RECT& plus_r, int xoff) {
            minus_r = RECT{ px + xoff, y, px + xoff + s(28), y + s(28) };
            val_r = RECT{ px + xoff + s(28), y, px + xoff + s(64), y + s(28) };
            plus_r = RECT{ px + xoff + s(64), y, px + xoff + s(92), y + s(28) };
        };
        if (sched_freq <= 2) {
            place_stepper(lt_.sched_hour_minus, lt_.sched_hour_val, lt_.sched_hour_plus, 0);
            place_stepper(lt_.sched_min_minus, lt_.sched_min_val, lt_.sched_min_plus, s(112));
        }
        if (sched_freq == 1)
            place_stepper(lt_.sched_days_minus, lt_.sched_days_val, lt_.sched_days_plus, s(232));
        if (sched_freq == 3)
            place_stepper(lt_.sched_delay_minus, lt_.sched_delay_val, lt_.sched_delay_plus, 0);
        if (sched_freq == 4)
            place_stepper(lt_.sched_idle_minus, lt_.sched_idle_val, lt_.sched_idle_plus, 0);
        y += s(28) + s(14);
        int ww = s(36);
        for (int i = 0; i < 7; ++i)
            lt_.sched_wd[i] = RECT{ px + i * (ww + s(4)), y, px + i * (ww + s(4)) + ww, y + s(28) };
        y += s(28) + s(18);
        if (cw >= s(560)) {
            int col = cw / 3;
            lt_.sched_skip_battery = RECT{ px, y, px + s(26), y + s(24) };
            lt_.sched_skip_fullscreen = RECT{ px + col, y, px + col + s(26), y + s(24) };
            lt_.sched_notify = RECT{ px + col * 2, y, px + col * 2 + s(26), y + s(24) };
            y += s(24) + s(18);
        } else {
            int col = cw / 2;
            lt_.sched_skip_battery = RECT{ px, y, px + s(26), y + s(24) };
            lt_.sched_skip_fullscreen = RECT{ px + col, y, px + col + s(26), y + s(24) };
            lt_.sched_notify = RECT{ px, y + s(30), px + s(26), y + s(54) };
            y += s(54) + s(18);
        }
        lt_.sched_use_selection = RECT{ px, y, px + s(190), y + s(30) };
        y += s(30) + s(16);
        const int bw = s(112), bh = s(32);
        lt_.sched_run_now = RECT{ px, bottom - s(16) - bh, px + bw, bottom - s(16) };
        lt_.sched_open_task = RECT{ lt_.sched_run_now.right + s(8), lt_.sched_run_now.top,
                                    lt_.sched_run_now.right + s(8) + s(160), lt_.sched_run_now.bottom };
        lt_.sched_delete = RECT{ pr - s(96), lt_.sched_run_now.top, pr, lt_.sched_run_now.bottom };
    } else if (page_ == PageStartup) {
        lt_.startup_card = RECT{ cx0, top, cx1, bottom - s(100) };
        lt_.startup_head = RECT{ lt_.startup_card.left, top, lt_.startup_card.right, top + s(30) };
        lt_.startup_body = RECT{ lt_.startup_card.left + s(1), top + s(30), lt_.startup_card.right - s(1),
                                 lt_.startup_card.bottom - s(1) };
        lt_.startup_scroll = RECT{ lt_.startup_body.right - s(kScrollTrackInset + kScrollTrackWidth), lt_.startup_body.top + s(2),
                                   lt_.startup_body.right - s(kScrollTrackInset), lt_.startup_body.bottom - s(4) };
        lt_.startup_detail = RECT{ cx0, bottom - s(92), cx1, bottom };
        const int bh = s(30), byy = lt_.startup_detail.top + s(12);
        lt_.startup_btn_reg = RECT{ lt_.startup_detail.right - s(12) - s(148), byy,
                                    lt_.startup_detail.right - s(12), byy + bh };
        lt_.startup_btn_location = RECT{ lt_.startup_btn_reg.left - s(8) - s(132), byy,
                                         lt_.startup_btn_reg.left - s(8), byy + bh };
        lt_.startup_btn_delete = RECT{ lt_.startup_btn_location.left - s(8) - s(88), byy,
                                       lt_.startup_btn_location.left - s(8), byy + bh };
        lt_.startup_btn_toggle = RECT{ lt_.startup_btn_delete.left - s(8) - s(92), byy,
                                       lt_.startup_btn_delete.left - s(8), byy + bh };
    } else if (page_ == PageUninstaller) {
        int total_w = cx1 - cx0 - s(8);
        int list_w = total_w * 62 / 100;
        lt_.uninst_card = RECT{ cx0, top, cx0 + list_w, bottom };
        lt_.uninst_head = RECT{ lt_.uninst_card.left, top, lt_.uninst_card.right, top + s(70) };
        lt_.uninst_body = RECT{ lt_.uninst_card.left + s(1), top + s(70), lt_.uninst_card.right - s(1),
                                bottom - s(1) };
        lt_.uninst_scroll = RECT{ lt_.uninst_body.right - s(kScrollTrackInset + kScrollTrackWidth), lt_.uninst_body.top + s(2),
                                  lt_.uninst_body.right - s(kScrollTrackInset), lt_.uninst_body.bottom - s(4) };
        lt_.uninst_detail = RECT{ lt_.uninst_card.right + s(8), top, cx1, bottom };
        const int bh = s(32);
        lt_.uninst_btn_leftovers = RECT{ lt_.uninst_detail.left + s(12), bottom - s(12) - bh,
                                         lt_.uninst_detail.left + s(12) + s(132), bottom - s(12) };
        lt_.uninst_btn_uninstall = RECT{ lt_.uninst_detail.right - s(12) - s(112), lt_.uninst_btn_leftovers.top,
                                         lt_.uninst_detail.right - s(12), lt_.uninst_btn_leftovers.bottom };
        lt_.uninst_btn_remove = RECT{ lt_.uninst_detail.right - s(12) - s(136), lt_.uninst_btn_leftovers.top,
                                      lt_.uninst_detail.right - s(12), lt_.uninst_btn_leftovers.bottom };
        lt_.uninst_btn_back = RECT{ lt_.uninst_detail.left + s(12), lt_.uninst_btn_leftovers.top,
                                    lt_.uninst_detail.left + s(12) + s(88), lt_.uninst_btn_leftovers.bottom };
        lt_.uninst_detail_scroll = RECT{ lt_.uninst_detail.left + s(1), lt_.uninst_detail.top + s(1),
                                         lt_.uninst_detail.right - s(1), lt_.uninst_btn_leftovers.top - s(8) };
    } else if (page_ == PageIntegrations) {
        // Section switch at the top, then per-section content down to the
        // bottom margin (bottom margin == side margin).
        const int seg_w = s(132), seg_h = s(32);
        lt_.int_seg_shell = RECT{ cx0, top, cx0 + seg_w, top + seg_h };
        lt_.int_seg_defaults = RECT{ cx0 + seg_w, top, cx0 + seg_w * 2, top + seg_h };
        const int section_top = top + seg_h + s(12);
        if (int_section_ == 0) {
            const int toolbar_h = s(32);
            const int search_w = s(260);
            lt_.int_search = RECT{ cx0, section_top, cx0 + search_w, section_top + toolbar_h };
            const int fw = s(76);
            const int fx = lt_.int_search.right + s(8);
            for (int i = 0; i < 3; ++i)
                lt_.int_filter[i] = RECT{ fx + i * fw, section_top, fx + (i + 1) * fw, section_top + toolbar_h };
            const int restore_w = s(96);
            const int default_w = s(148);
            lt_.int_btn_default_windows =
                RECT{ cx1 - default_w, section_top, cx1, section_top + toolbar_h };
            lt_.int_btn_restore = RECT{ lt_.int_btn_default_windows.left - s(8) - restore_w,
                                        section_top,
                                        lt_.int_btn_default_windows.left - s(8),
                                        section_top + toolbar_h };
            const int card_top = section_top + toolbar_h + s(12);
            lt_.int_list_card = RECT{ cx0, card_top, cx1, bottom };
            const int head_h = s(34);
            lt_.int_list_head = RECT{ lt_.int_list_card.left, card_top, lt_.int_list_card.right, card_top + head_h };
            lt_.int_list_body = RECT{ lt_.int_list_card.left + s(1), card_top + head_h,
                                      lt_.int_list_card.right - s(1), lt_.int_list_card.bottom - s(1) };
            lt_.int_list_scroll = RECT{ lt_.int_list_body.right - s(kScrollTrackInset + kScrollTrackWidth),
                                        lt_.int_list_body.top + s(2),
                                        lt_.int_list_body.right - s(kScrollTrackInset),
                                        lt_.int_list_body.bottom - s(4) };
            // Rows: 32px program header + 32px per entry. Rects are computed
            // from the filtered groups and the current scroll offset so paint
            // and hit-testing read the exact same switch boxes.
            const int row_h = s(32);
            int content_h = s(6);
            for (const ShellProgramGroup& g : int_filtered_.groups)
                content_h += row_h * (1 + static_cast<int>(g.entries.size()));
            content_h += s(6);
            lt_.int_shell_content_h = content_h;
            const int view_h = std::max(1, static_cast<int>(lt_.int_list_body.bottom - lt_.int_list_body.top));
            const int max_scroll = std::max(0, content_h - view_h);
            if (int_shell_scroll_ > max_scroll)
                int_shell_scroll_ = max_scroll;
            if (int_shell_scroll_ < 0)
                int_shell_scroll_ = 0;
            const int body_r = lt_.int_list_body.right - s(kScrollContentInset);
            const int on_right = body_r;
            lt_.int_prog_switch.assign(int_filtered_.groups.size(), RECT{});
            lt_.int_entry_switch.clear();
            int y = lt_.int_list_body.top + s(4) - int_shell_scroll_;
            for (size_t gi = 0; gi < int_filtered_.groups.size(); ++gi) {
                const ShellProgramGroup& g = int_filtered_.groups[gi];
                const int mid = y + row_h / 2;
                lt_.int_prog_switch[gi] = RECT{ on_right - s(40), mid - s(10), on_right, mid + s(10) };
                y += row_h;
                for (size_t ei = 0; ei < g.entries.size(); ++ei) {
                    const int emid = y + row_h / 2;
                    lt_.int_entry_switch.push_back(
                        RECT{ on_right - s(40), emid - s(10), on_right, emid + s(10) });
                    y += row_h;
                }
            }
        } else {
            const int row_h = s(32);
            const int bottom_row_h = row_h;
            const int cards_bottom = bottom - bottom_row_h - s(12);
            lt_.int_btn_restore_defaults = RECT{ cx0, bottom - row_h, cx0 + s(156), bottom };
            lt_.int_btn_open_settings = RECT{ lt_.int_btn_restore_defaults.right + s(8),
                                              bottom - row_h,
                                              lt_.int_btn_restore_defaults.right + s(8) + s(196), bottom };
            lt_.int_defaults_scroll = RECT{ cx1 - s(kScrollTrackInset + kScrollTrackWidth),
                                            section_top + s(2), cx1 - s(kScrollTrackInset),
                                            cards_bottom - s(2) };
            const int card_r = cx1 - s(kScrollContentInset);
            const int card_h = s(96);
            const int gap = s(12);
            const int content_h = s(4) + kAppCategoryCount * card_h +
                                  (kAppCategoryCount - 1) * gap + s(4);
            lt_.int_defaults_content_h = content_h;
            const int view_h = std::max(1, cards_bottom - section_top);
            const int max_scroll = std::max(0, content_h - view_h);
            if (int_defaults_scroll_ > max_scroll)
                int_defaults_scroll_ = max_scroll;
            if (int_defaults_scroll_ < 0)
                int_defaults_scroll_ = 0;
            lt_.int_cat_card.assign(kAppCategoryCount, RECT{});
            lt_.int_cat_change.assign(kAppCategoryCount, RECT{});
            int y = section_top + s(4) - int_defaults_scroll_;
            for (int c = 0; c < kAppCategoryCount; ++c) {
                const RECT card{ cx0, y, card_r, y + card_h };
                lt_.int_cat_card[static_cast<size_t>(c)] = card;
                const int bw = s(96), bh = s(32);
                lt_.int_cat_change[static_cast<size_t>(c)] = RECT{ card.right - s(16) - bw,
                                                                   card.top + s(16),
                                                                   card.right - s(16),
                                                                   card.top + s(16) + bh };
                y += card_h + gap;
            }
        }
    } else if (page_ == PageExclusions) {
        // Input (+ button) -> 8 -> description (20) -> 12 -> cards.
        lt_.excl_input = RECT{ cx0, top, cx1 - s(120), top + s(32) };
        lt_.excl_add = RECT{ lt_.excl_input.right + s(8), top, cx1, top + s(32) };
        lt_.excl_desc = RECT{ cx0, lt_.excl_input.bottom + s(8), cx1,
                              lt_.excl_input.bottom + s(8) + s(20) };
        const int cards_top = lt_.excl_desc.bottom + s(12);
        int avail = bottom - cards_top;
        int card_h = std::max(s(80), (avail - s(12)) * 52 / 100);
        lt_.excl_list_card = RECT{ cx0, cards_top, cx1, cards_top + card_h };
        lt_.excl_list = RECT{ lt_.excl_list_card.left + s(1), lt_.excl_list_card.top + s(30),
                              lt_.excl_list_card.right - s(1), lt_.excl_list_card.bottom - s(1) };
        lt_.excl_scroll = RECT{ lt_.excl_list.right - s(kScrollTrackInset + kScrollTrackWidth), lt_.excl_list.top + s(2),
                                lt_.excl_list.right - s(kScrollTrackInset), lt_.excl_list.bottom - s(4) };
        lt_.excl_rule_card = RECT{ cx0, lt_.excl_list_card.bottom + s(12), cx1, bottom };
        lt_.excl_rule_list = RECT{ lt_.excl_rule_card.left + s(1), lt_.excl_rule_card.top + s(30),
                                   lt_.excl_rule_card.right - s(1), lt_.excl_rule_card.bottom - s(1) };
        lt_.excl_rule_scroll = RECT{ lt_.excl_rule_list.right - s(kScrollTrackInset + kScrollTrackWidth), lt_.excl_rule_list.top + s(2),
                                     lt_.excl_rule_list.right - s(kScrollTrackInset), lt_.excl_rule_list.bottom - s(4) };
    } else if (page_ == PageSettings) {
        // Windows 11 Settings style: scrollable cards with title + description
        // rows. All rects are derived here from settings_scroll_ so paint and
        // hit-testing always agree.
        const int head_h = s(36);
        const int row_h = s(56);
        const int card_gap = s(12);
        const int card_safety_h = head_h + 4 * row_h + s(10);
        const int card_cleaning_h = head_h + 2 * row_h + s(10);
        const int card_apps_h = head_h + 4 * row_h + s(10);
        const int card_db_h = head_h + s(44) + 3 * s(34) + s(12);
        const int card_update_h = head_h + row_h + s(10);
        const int card_about_h = head_h + s(146);
        const int content_h = s(14) + card_safety_h + card_gap + card_cleaning_h + card_gap + card_apps_h +
                              card_gap + card_db_h + card_gap + card_update_h + card_gap + card_about_h +
                              s(14);
        lt_.settings_content_h = content_h;
        const int view_h = bottom - top;
        const int max_scroll = std::max(0, content_h - view_h);
        if (settings_scroll_ > max_scroll)
            settings_scroll_ = max_scroll;
        if (settings_scroll_ < 0)
            settings_scroll_ = 0;
        lt_.set_card = RECT{ cx0, top, cx1, bottom };
        lt_.set_scroll = RECT{ cx1 - s(kScrollTrackInset + kScrollTrackWidth), top + s(4),
                               cx1 - s(kScrollTrackInset), bottom - s(4) };
        const int card_r = cx1 - s(kScrollContentInset);
        const int bx = cx0 + s(16);
        const int toggle_r = card_r - s(16);
        auto place_check = [&](RECT& box, int row_top) {
            const int ty = row_top + (row_h - s(20)) / 2;
            box = RECT{ toggle_r - s(40), ty, toggle_r, ty + s(20) };
        };
        int y = top + s(14) - settings_scroll_;
        lt_.set_card_update = RECT{ cx0, y, card_r, y + card_update_h };
        {
            const int bw = s(190), bh = s(32);
            const int by = lt_.set_card_update.top + head_h + (row_h - bh) / 2;
            lt_.set_update_btn = RECT{ card_r - s(16) - bw, by, card_r - s(16), by + bh };
        }
        y = lt_.set_card_update.bottom + card_gap;

        lt_.set_card_safety = RECT{ cx0, y, card_r, y + card_safety_h };
        int ry = lt_.set_card_safety.top + head_h;
        place_check(lt_.set_session_guard, ry);
        place_check(lt_.set_recycle, ry + row_h);
        place_check(lt_.set_backups, ry + 2 * row_h);
        place_check(lt_.set_suppress_alerts, ry + 3 * row_h);
        y = lt_.set_card_safety.bottom + card_gap;

        lt_.set_card_cleaning = RECT{ cx0, y, card_r, y + card_cleaning_h };
        ry = lt_.set_card_cleaning.top + head_h;
        place_check(lt_.set_show_undetected, ry);
        {
            const int st_w = s(28), st_val = s(52);
            const int sx = card_r - s(16) - (st_w * 2 + st_val);
            const int sy = ry + row_h + s(16);
            lt_.set_log_minus = RECT{ sx, sy, sx + st_w, sy + s(28) };
            lt_.set_log_val = RECT{ sx + st_w, sy, sx + st_w + st_val, sy + s(28) };
            lt_.set_log_plus = RECT{ sx + st_w + st_val, sy, sx + st_w * 2 + st_val, sy + s(28) };
        }
        y = lt_.set_card_cleaning.bottom + card_gap;

        lt_.set_card_apps = RECT{ cx0, y, card_r, y + card_apps_h };
        ry = lt_.set_card_apps.top + head_h;
        place_check(lt_.set_tray, ry);
        place_check(lt_.set_autostart, ry + row_h);
        place_check(lt_.set_shortcut_desktop, ry + 2 * row_h);
        place_check(lt_.set_shortcut_startmenu, ry + 3 * row_h);
        y = lt_.set_card_apps.bottom + card_gap;

        lt_.set_card_db = RECT{ cx0, y, card_r, y + card_db_h };
        {
            const int by = lt_.set_card_db.top + head_h + s(2);
            lt_.set_import_custom = RECT{ bx, by, bx + s(164), by + s(32) };
            lt_.set_import_winapp3 = RECT{ lt_.set_import_custom.right + s(8), by,
                                           lt_.set_import_custom.right + s(8) + s(164), by + s(32) };
            lt_.set_open_rules = RECT{ lt_.set_import_winapp3.right + s(8), by,
                                       lt_.set_import_winapp3.right + s(8) + s(148), by + s(32) };
        }
        y = lt_.set_card_db.bottom + card_gap;

        lt_.set_card_about = RECT{ cx0, y, card_r, y + card_about_h };
        {
            int text_w = s(96) - s(24);
            Canvas c;
            HDC screen = GetDC(nullptr);
            if (c.begin(screen, s(400), s(32), theme_.bg, dpi_)) {
                text_w = static_cast<int>(c.text_size(fonts_.button, kAboutRepoLabel).cx);
                c.discard();
            }
            ReleaseDC(nullptr, screen);
            const int bw = std::max(s(96), text_w + s(24));
            const int bh = s(32);
            const int right = card_r - s(16);
            const int bottom = lt_.set_card_about.bottom - s(16);
            lt_.set_repo_link = RECT{ right - bw, bottom - bh, right, bottom };
        }
    }
}

void MainWindow::switch_page(int page)
{
    if (page == page_)
        return;
    const int leaving = page_;
    release_page_caches(leaving, page);
    page_ = page;
    focus_ = FocusNone;
    model_.settings.last_page = page;
    persist_settings();
    if (page == PageClean) {
        rebuild_clean_lists();
    } else if (page == PageBoost) {
        start_boost_preview();
    } else if (page == PageOptimize) {
        optimize_scroll_ = 0;
        if (!opt_apply_active_)
            optimize_load_state();
    } else if (page == PageDebloat) {
        debloat_scroll_ = 0;
        if (!deb_apply_active_)
            debloat_load_state();
    } else if (page == PageSchedule) {
        schedule_refresh_tasks();
        if (sched_selected_ < 0 && !model_.settings.profiles.empty())
            schedule_select(0);
    } else if (page == PageStartup) {
        startup_refresh();
    } else if (page == PageUninstaller) {
        uninstall_refresh();
    } else if (page == PageIntegrations) {
        integrations_ensure_loaded();
    } else if (page == PageSettings) {
        settings_scroll_ = 0;
        if (!lc_dev_mode()) {
            std::wstring autostart_exe;
            model_.settings.autostart = startup_self_is_enabled(autostart_exe);
        }
    }
    relayout();
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void MainWindow::set_status(const std::wstring& text, bool sticky)
{
    status_ = text;
    status_sticky_ = sticky;
    if (hwnd_) {
        KillTimer(hwnd_, 2);
        if (!sticky && !text.empty())
            SetTimer(hwnd_, 2, 5000, nullptr);
    }
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void MainWindow::persist_settings()
{
    model_.save_settings();
}

void MainWindow::refresh_enabled_set()
{
    enabled_set_.clear();
    for (const std::wstring& id : model_.settings.enabled_rule_ids)
        enabled_set_.insert(id);
}

void MainWindow::release_scan_caches()
{
    if (scanning_ || cleaning_)
        return;
    scan_results_.clear();
    scan_result_valid_.clear();
    scan_requested_.clear();
    scan_run_indices_.clear();
    scan_run_seen_.clear();
    pool_.clear_results();
    boost_rules_cache_.clear();
    boost_rules_valid_ = false;
    boost_bytes_valid_ = false;
    totals_dirty_ = true;
}

void MainWindow::release_page_caches(int leaving_page, int entering_page)
{
    const bool scan_pages = entering_page == PageClean || entering_page == PageBoost;
    switch (leaving_page) {
    case PageClean:
        std_groups_.clear();
        std_flat_.clear();
        expert_rows_.clear();
        expert_key_rules_.clear();
        if (!scan_pages)
            release_scan_caches();
        break;
    case PageBoost:
        if (!scan_pages)
            release_scan_caches();
        break;
    case PageOptimize:
        if (!opt_apply_active_) {
            opt_applied_.clear();
            opt_at_default_.clear();
            opt_saved_.clear();
            opt_safe_staged_.clear();
            opt_apply_failures_.clear();
            opt_apply_queue_.clear();
            opt_apply_current_.clear();
            opt_apply_last_error_.clear();
        }
        break;
    case PageDebloat:
        if (!deb_apply_active_) {
            deb_status_.clear();
            deb_available_.clear();
            deb_at_default_.clear();
            deb_saved_.clear();
            deb_safe_staged_.clear();
            deb_apply_failures_.clear();
            deb_apply_queue_.clear();
            deb_apply_current_.clear();
            deb_apply_last_error_.clear();
            debloat_clear_appx_cache();
        }
        break;
    case PageSchedule:
        sched_tasks_.clear();
        break;
    case PageStartup:
        if (startup_selected_ >= 0 &&
            startup_selected_ < static_cast<int>(startup_entries_.size()))
            startup_keep_id_ = startup_entries_[static_cast<size_t>(startup_selected_)].id;
        startup_entries_.clear();
        startup_selected_ = -1;
        break;
    case PageUninstaller:
        if (uninst_task_stage_ == 0) {
            if (uninst_selected_ >= 0 &&
                uninst_selected_ < static_cast<int>(programs_.size()))
                uninst_keep_id_ = programs_[static_cast<size_t>(uninst_selected_)].id;
            programs_.clear();
            program_view_.clear();
            program_index_by_id_.clear();
            leftovers_.clear();
            uninst_shared_.reset();
            uninst_show_leftovers_ = false;
        }
        break;
    case PageIntegrations:
        // Shell/default-app snapshots can be large; drop them on leave and
        // reload on entry (unless a worker is still running).
        if (!int_shell_loading_ && !int_defaults_loading_ && !int_shell_busy_ &&
            !int_defaults_busy_ && !int_restoring_ && !int_shell_job_ && !int_apply_shared_) {
            int_shell_entries_.clear();
            int_shell_entries_.shrink_to_fit();
            int_filtered_ = ShellFilterResult{};
            int_categories_.clear();
            int_categories_.shrink_to_fit();
            int_shell_loaded_ = false;
            int_defaults_loaded_ = false;
            int_shell_scroll_ = 0;
            int_defaults_scroll_ = 0;
            int_shell_status_.clear();
            int_shell_live_.clear();
            int_defaults_status_.clear();
            int_live_shown_.clear();
            for (int i = 0; i < kAppCategoryCount; ++i)
                int_cat_note_[i].clear();
        }
        break;
    default:
        break;
    }
    if (leaving_page != PageClean && leaving_page != PageBoost)
        _heapmin();
}

void MainWindow::rebuild_clean_lists()
{
    std_groups_ = model_.standard_groups();
    std_flat_.clear();
    auto lower_ci = [](const std::wstring& value) {
        std::wstring out = value;
        for (wchar_t& ch : out)
            if (ch >= L'A' && ch <= L'Z')
                ch = static_cast<wchar_t>(ch - L'A' + L'a');
        return out;
    };
    std::wstring last_cat;
    size_t i = 0;
    while (i < std_groups_.size()) {
        size_t run_end = i + 1;
        while (run_end < std_groups_.size() && std_groups_[run_end].category == std_groups_[i].category)
            ++run_end;
        const std::wstring& cat = std_groups_[i].category;
        // Flatten a category that has a single child with the same name
        // (WINDOWS > Windows, GAMES > Games).
        const bool flat = (run_end - i == 1) && lower_ci(std_groups_[i].name) == lower_ci(cat);
        if (!flat && cat != last_cat) {
            StdRow h;
            h.header = true;
            h.label = cat;
            std_flat_.push_back(h);
        }
        last_cat = cat;
        for (; i < run_end; ++i) {
            StdRow r;
            r.header = false;
            r.group_index = i;
            std_flat_.push_back(r);
        }
    }
    // Expert rows are only built in Expert mode; in Standard mode they stay
    // empty instead of quoting every rule at startup / on each rebuild.
    if (model_.settings.expert_mode) {
        build_expert_rows();
    } else {
        expert_rows_.clear();
        expert_key_rules_.clear();
    }
    invalidate_boost_cache(); // rules may have been reloaded
    global_level_dirty_ = true;
    group_levels_dirty_ = true;
    int max_scroll = scroll_max(static_cast<int>(std_flat_.size()), 1);
    (void)max_scroll;
}

void MainWindow::on_mouse_move(POINT pt)
{
    const POINT prev = mouse_;
    mouse_ = pt;
    bool handled = false;
    if (page_ == PageClean)
        handled = mouse_clean_move(pt);
    else if (page_ == PageOptimize)
        handled = mouse_optimize_move(pt);
    else if (page_ == PageDebloat)
        handled = mouse_debloat_move(pt);
    else if (page_ == PageSchedule)
        handled = mouse_schedule_move(pt);
    else if (page_ == PageStartup)
        handled = mouse_startup_move(pt);
    else if (page_ == PageUninstaller)
        handled = mouse_uninstall_move(pt);
    else if (page_ == PageIntegrations)
        handled = mouse_integrations_move(pt);
    else if (page_ == PageExclusions)
        handled = mouse_exclusions_move(pt);
    else if (page_ == PageSettings)
        handled = mouse_settings_move(pt);
    (void)handled;
    (void)prev;
    // Full repaint on every move (pre-rewrite behavior): hover highlights are
    // painted from mouse_, and per-item/coalesced invalidation paths glitched
    // direction-dependently. Keep this unconditional.
    last_hover_pt_ = pt;
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void MainWindow::on_lbutton_down(POINT pt)
{
    mouse_ = pt;
    mouse_pressed_ = true;
    clean_kbd_focus_ = false;
    caret_on_ = true;
    const bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
    const bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;

    // Sidebar navigation.
    if (rect_contains(lt_.sidebar, pt)) {
        if (deb_apply_active_ || opt_apply_active_)
            return;
        int item = -1;
        for (int i = 0; i < kNavCount; ++i) {
            RECT r{ s(12), s(84) + i * s(40), s(204) - s(12), s(84) + i * s(40) + s(36) };
            if (rect_contains(r, pt))
                item = i;
        }
        if (item >= 0) {
            switch_page(item);
            return;
        }
    }

    // Page-level hits first, then header buttons handled inside the views.
    bool handled = false;
    if (page_ == PageClean)
        handled = mouse_clean_down(pt, ctrl, shift);
    else if (page_ == PageBoost)
        handled = mouse_boost_down(pt);
    else if (page_ == PageOptimize)
        handled = mouse_optimize_down(pt);
    else if (page_ == PageDebloat)
        handled = mouse_debloat_down(pt);
    else if (page_ == PageSchedule)
        handled = mouse_schedule_down(pt);
    else if (page_ == PageStartup)
        handled = mouse_startup_down(pt);
    else if (page_ == PageUninstaller)
        handled = mouse_uninstall_down(pt);
    else if (page_ == PageIntegrations)
        handled = mouse_integrations_down(pt);
    else if (page_ == PageExclusions)
        handled = mouse_exclusions_down(pt);
    else if (page_ == PageSettings)
        handled = mouse_settings_down(pt);
    (void)handled;
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void MainWindow::on_lbutton_up(POINT pt)
{
    mouse_ = pt;
    mouse_pressed_ = false;
    if (page_ == PageClean)
        mouse_clean_up(pt);
    else if (page_ == PageOptimize)
        opt_drag_scroll_ = false;
    else if (page_ == PageDebloat)
        deb_drag_scroll_ = false;
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void MainWindow::on_mouse_wheel(int delta, POINT pt)
{
    int lines = delta / WHEEL_DELTA;
    if (lines == 0)
        return;
    bool handled = false;
    if (page_ == PageClean)
        handled = wheel_clean(delta, pt);
    else if (page_ == PageOptimize)
        handled = wheel_optimize(delta, pt);
    else if (page_ == PageDebloat)
        handled = wheel_debloat(delta, pt);
    else if (page_ == PageSchedule)
        handled = wheel_schedule(delta, pt);
    else if (page_ == PageStartup)
        handled = wheel_startup(delta, pt);
    else if (page_ == PageUninstaller)
        handled = wheel_uninstall(delta, pt);
    else if (page_ == PageIntegrations)
        handled = wheel_integrations(delta, pt);
    else if (page_ == PageExclusions)
        handled = wheel_exclusions(delta, pt);
    else if (page_ == PageSettings)
        handled = wheel_settings(delta, pt);
    if (handled)
        InvalidateRect(hwnd_, nullptr, FALSE);
}

void MainWindow::on_mouse_leave()
{
    mouse_ = POINT{ -100000, -100000 };
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void MainWindow::on_key_down(UINT vk)
{
    const bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
    const bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;

    if (vk == VK_ESCAPE) {
        if (focus_ != FocusNone) {
            focus_ = FocusNone;
            caret_on_ = true;
            InvalidateRect(hwnd_, nullptr, FALSE);
            return;
        }
        if (cleaning_) {
            cancel_clean();
            return;
        }
    }
    if (vk == 'F' && ctrl && page_ == PageClean && model_.settings.expert_mode) {
        focus_ = FocusCleanSearch;
        search_edit_.active = true;
        InvalidateRect(hwnd_, nullptr, FALSE);
        return;
    }

    TextEdit* edit = nullptr;
    if (focus_ == FocusCleanSearch)
        edit = &search_edit_;
    else if (focus_ == FocusScheduleName)
        edit = &sched_name_edit_;
    else if (focus_ == FocusUninstSearch)
        edit = &uninst_search_edit_;
    else if (focus_ == FocusExclInput)
        edit = &excl_edit_;
    else if (focus_ == FocusIntegrationsSearch)
        edit = &int_search_edit_;
    if (edit) {
        caret_on_ = true;
        bool is_search = (focus_ == FocusCleanSearch || focus_ == FocusUninstSearch ||
                          focus_ == FocusIntegrationsSearch);
        if (vk == VK_RETURN) {
            if (focus_ == FocusExclInput)
                exclusions_add_from_input();
            else if (focus_ == FocusScheduleName) {
                schedule_commit(true);
                focus_ = FocusNone;
            }
            InvalidateRect(hwnd_, nullptr, FALSE);
            return;
        }
        if (ctrl && (vk == 'V' || vk == 'v')) {
            std::wstring clip = clipboard_get_text();
            std::wstring single;
            for (wchar_t ch : clip) {
                if (ch == L'\r' || ch == L'\n')
                    continue;
                single.push_back(ch);
            }
            edit->insert(single);
            if (focus_ == FocusCleanSearch)
                rebuild_clean_lists();
            else if (focus_ == FocusUninstSearch)
                uninstall_filter();
            else if (focus_ == FocusIntegrationsSearch)
                integrations_rebuild_view();
            InvalidateRect(hwnd_, nullptr, FALSE);
            return;
        }
        if (ctrl && (vk == 'C' || vk == 'c')) {
            if (edit->has_selection()) {
                size_t lo = std::min(edit->caret, edit->anchor), hi = std::max(edit->caret, edit->anchor);
                clipboard_set_text(edit->text.substr(lo, hi - lo));
            }
            return;
        }
        if (edit->handle_key(vk, ctrl, shift)) {
            if (focus_ == FocusCleanSearch)
                rebuild_clean_lists();
            else if (focus_ == FocusUninstSearch)
                uninstall_filter();
            else if (focus_ == FocusIntegrationsSearch)
                integrations_rebuild_view();
            else if (!is_search)
                rebuild_clean_lists();
            InvalidateRect(hwnd_, nullptr, FALSE);
            return;
        }
    }

    bool handled = false;
    if (page_ == PageClean)
        handled = key_clean_down(vk, ctrl, shift);
    else if (page_ == PageSchedule)
        handled = key_schedule_down(vk, ctrl, shift);
    else if (page_ == PageUninstaller)
        handled = key_uninstall_down(vk, ctrl, shift);
    else if (page_ == PageExclusions)
        handled = key_exclusions_down(vk, ctrl, shift);
    if (handled)
        InvalidateRect(hwnd_, nullptr, FALSE);
}

void MainWindow::on_char(wchar_t ch)
{
    if (ch < 0x20 && ch != L'\t')
        return;
    TextEdit* edit = nullptr;
    if (focus_ == FocusCleanSearch)
        edit = &search_edit_;
    else if (focus_ == FocusScheduleName)
        edit = &sched_name_edit_;
    else if (focus_ == FocusUninstSearch)
        edit = &uninst_search_edit_;
    else if (focus_ == FocusExclInput)
        edit = &excl_edit_;
    else if (focus_ == FocusIntegrationsSearch)
        edit = &int_search_edit_;
    if (!edit)
        return;
    caret_on_ = true;
    edit->handle_char(ch, 256);
    if (focus_ == FocusCleanSearch)
        rebuild_clean_lists();
    else if (focus_ == FocusUninstSearch)
        uninstall_filter();
    else if (focus_ == FocusIntegrationsSearch)
        integrations_rebuild_view();
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void MainWindow::on_timer(UINT_PTR id)
{
    if (id == 1) {
        // The running-app snapshot is only consumed by the Boost view; other
        // pages refresh it lazily when needed (clean dialog/tray panel/LightLink).
        if (page_ == PageBoost)
            refresh_process_snapshot();
        poll_link_commands();
        publish_link_state();
        if (page_ == PageIntegrations)
            integrations_poll();
        // Keep the footer (analysis/clean progress) refreshing while busy.
        if ((focus_ != FocusNone || scanning_ || cleaning_ || page_ == PageBoost) &&
            IsWindowVisible(hwnd_))
            InvalidateRect(hwnd_, nullptr, FALSE);
    } else if (id == 2) {
        KillTimer(hwnd_, 2);
        status_.clear();
        status_sticky_ = false;
        InvalidateRect(hwnd_, nullptr, FALSE);
    } else if (id == 3) {
        // Debounced auto-analyze after a selection/level change.
        KillTimer(hwnd_, 3);
        if (auto_analyze_pending_ && !scanning_ && !cleaning_ && scan_gen_ != 0) {
            auto_analyze_pending_ = false;
            start_analyze(all_enabled_available_rules(), L"manual", false);
        }
    } else if (id == 4) {
        KillTimer(hwnd_, 4);
        if (model_.settings.tray_mini_layout)
            show_tray_menu(tray_click_pt_);
    } else if (id == 5) {
        debloat_apply_tick();
    } else if (id == 6) {
        optimize_apply_tick();
    } else if (id == 7) {
        const UINT period = caret_blink_ms();
        if (period != caret_blink_ms_) {
            caret_blink_ms_ = period;
            SetTimer(hwnd_, 7, period, nullptr);
        }
        if (!caret_blinks()) {
            caret_on_ = true;
        } else {
            caret_on_ = !caret_on_;
            if (focus_ != FocusNone && IsWindowVisible(hwnd_))
                InvalidateRect(hwnd_, nullptr, FALSE);
        }
    } else if (id == 8) {
        // Live progress polling while shell/default-app workers run (120 ms).
        if (page_ == PageIntegrations || int_shell_busy_ || int_defaults_busy_ ||
            int_restoring_ || int_shell_loading_ || int_defaults_loading_)
            integrations_poll();
    } else if (id == 9) {
        // Coalesced hover repaint (see on_mouse_move).
        KillTimer(hwnd_, 9);
        if (hover_pending_) {
            hover_pending_ = false;
            last_hover_paint_ms_ = GetTickCount64();
            InvalidateRect(hwnd_, nullptr, FALSE);
        }
    }
}

// ---- LightLink bus (main_window.cpp) --------------------------------------
// Publishes a small maintenance snapshot for the LightSuite hub and drains
// refresh/analyze/show_window/boost commands from
// %LOCALAPPDATA%\LightSuite\link. Boost reuses the panel Boost action exactly
// (start_boost_clean: Safe rules only, no modal confirmation, no closing of
// running apps); analyze never cleans.

void MainWindow::refresh_link_last_clean()
{
    if (lc_dev_mode())
        return; // DEV never consumes or publishes LightLink state
    link_last_clean_.clear();
    std::wstring pattern = logs_dir() + L"\\clean-*.txt";
    WIN32_FIND_DATAW fd{};
    HANDLE ff = FindFirstFileW(pattern.c_str(), &fd);
    if (ff == INVALID_HANDLE_VALUE)
        return;
    std::wstring best;
    do {
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
            continue;
        std::wstring name = fd.cFileName;
        if (name.size() != 25 || name.compare(0, 6, L"clean-") != 0 || name.compare(21, 4, L".txt") != 0)
            continue;
        bool valid = true;
        for (size_t i = 6; i < 21 && valid; ++i) {
            if (i == 14) {
                if (name[i] != L'-')
                    valid = false;
            } else if (name[i] < L'0' || name[i] > L'9') {
                valid = false;
            }
        }
        if (!valid)
            continue;
        const std::wstring slug = name.substr(6, 15);
        if (slug > best)
            best = slug;
    } while (FindNextFileW(ff, &fd));
    FindClose(ff);
    if (best.size() == 15)
        link_last_clean_ = best.substr(0, 4) + L"-" + best.substr(4, 2) + L"-" + best.substr(6, 2) + L" " +
                           best.substr(9, 2) + L":" + best.substr(11, 2);
}

void MainWindow::publish_link_state()
{
    if (lc_dev_mode() || !link_ready_)
        return;
    LightLinkState st;
    lightlink_state_clear(&st);
    const bool busy = scanning_ || cleaning_;
    const char* status = cleaning_ ? "cleaning" : (scanning_ ? "scanning" : "idle");
    lightlink_state_set(&st, "busy", busy ? "1" : "0");
    lightlink_state_set(&st, "status", status);
    const std::string last = wide_to_utf8(link_last_clean_);
    lightlink_state_set(&st, "last_clean", last.c_str());
    bool scheduled = false;
    for (const ScheduleProfile& p : model_.settings.profiles) {
        if (p.enabled) {
            scheduled = true;
            break;
        }
    }
    lightlink_state_set(&st, "schedule", scheduled ? "1" : "0");
    const long long now = now_unix_seconds();
    long long best_next = 0;
    std::wstring fallback;
    for (const ScheduleProfile& p : model_.settings.profiles) {
        if (!p.enabled)
            continue;
        const long long next = schedule_next_run_unix(p, now);
        if (next > 0) {
            if (best_next == 0 || next < best_next)
                best_next = next;
        } else if (fallback.empty()) {
            fallback = schedule_summary_text(p);
        }
    }
    const std::wstring next_text = best_next > 0 ? format_local_datetime(best_next) : fallback;
    const std::string next_utf8 = wide_to_utf8(next_text);
    lightlink_state_set(&st, "next_clean", next_utf8.c_str());
    lightlink_state_set(&st, "visible", silent_ ? "0" : "1");
    // Boost card mirror: memory % is cheap (every publish); the temporary
    // files total reuses the cached panel value (see refresh_link_boost_temp).
    lightlink_state_set_int(&st, "boost_mem_pct", memory_usage_percent());
    refresh_link_boost_temp(false);
    lightlink_state_set_int(&st, "boost_temp_bytes", link_boost_temp_);
    // Single changegate: lightlink_publish serializes internally and skips
    // the file write while fields are unchanged (2 s heartbeat; the hub
    // treats state older than 4 s as unlinked).
    lightlink_publish("cleaner", &st);
}

void MainWindow::refresh_link_boost_temp(bool force)
{
    if (lc_dev_mode())
        return;
    // Exact panel computation: ready ? safe_boost_bytes() : last cached value.
    // Background publishes (force=false) never kick a scan; only an explicit
    // command (force=true) or opening the Boost page starts one.
    if (scanning_ || cleaning_)
        return;
    // safe_boost_bytes walks the Safe rules and snapshots processes per
    // browser rule; at publish cadence that dominated idle CPU. Cache the
    // computed total for 5 s between publishes.
    const ULONGLONG tick_now = GetTickCount64();
    if (!force && link_boost_temp_tick_ != 0 && tick_now - link_boost_temp_tick_ < 5000)
        return;
    refresh_process_snapshot();
    if (safe_boost_scan_ready()) {
        link_boost_temp_ = static_cast<long long>(safe_boost_bytes());
        link_boost_temp_tick_ = tick_now;
        if (!force)
            return;
    }
    // Background publishes may rescan for a fresh temp total, at most once
    // every 30 s (and only where may_scan below allows); explicit commands
    // (force) always may.
    const ULONGLONG now = GetTickCount64();
    if (!force && link_boost_scan_tick_ != 0 && now - link_boost_scan_tick_ < 30000)
        return;
    // Never clobber a visible manual scan from a background refresh: only
    // scan when silent, on the Boost page, or while the window is hidden.
    const bool may_scan = silent_ || page_ == PageBoost || !hwnd_ || !IsWindowVisible(hwnd_);
    if (!may_scan)
        return;
    const std::vector<size_t> idxs = safe_boost_rules();
    if (idxs.empty())
        return;
    link_boost_scan_tick_ = now;
    if (safe_boost_scan_ready())
        start_analyze(idxs, L"boost", false); // forced rescan (preview skips ready scans)
    else
        start_boost_preview();
}

void MainWindow::poll_link_commands()
{
    if (lc_dev_mode() || !link_ready_ || closing_)
        return;
    const ULONGLONG now = GetTickCount64();
    if (link_last_poll_tick_ != 0 && now - link_last_poll_tick_ < 150)
        return; // the 120 ms tick polls LightLink commands at most every ~150 ms
    link_last_poll_tick_ = now;
    lightlink_poll_commands(
        "cleaner",
        [](const char* cmd, const char* arg, void* user) {
            static_cast<MainWindow*>(user)->on_link_command(cmd, arg);
        },
        this);
}

void MainWindow::on_link_command(const char* cmd, const char* arg)
{
    (void)arg;
    if (lc_dev_mode() || !cmd || closing_)
        return;
    if (std::strcmp(cmd, "refresh") == 0) {
        // Re-sync read-only metadata (task status + latest log + boost card)
        // and republish.
        schedule_refresh_tasks();
        refresh_link_last_clean();
        refresh_link_boost_temp(true);
        publish_link_state();
        if (hwnd_ && IsWindowVisible(hwnd_))
            InvalidateRect(hwnd_, nullptr, FALSE);
    } else if (std::strcmp(cmd, "show_window") == 0) {
        // Unsilence and surface the main window (same path as a second
        // normal launch / tray Open).
        open_show();
    } else if (std::strcmp(cmd, "boost") == 0) {
        // Same action as the panel Boost button (tray on_boost and the
        // Boost page button both call start_boost_clean). That flow shows
        // no modal confirmation: Safe rules only, it never closes running
        // apps, queues behind an in-flight scan and logs mode "boost".
        if (!hwnd_ || !IsWindowEnabled(hwnd_))
            return;
        start_boost_clean();
        refresh_link_boost_temp(true);
        publish_link_state();
    } else if (std::strcmp(cmd, "analyze") == 0) {
        // Same non-destructive scan as the Analyze button; never cleans and
        // never runs under a modal dialog or while busy.
        if (!hwnd_ || scanning_ || cleaning_ || !IsWindowEnabled(hwnd_))
            return;
        focus_ = FocusNone;
        start_analyze(all_enabled_available_rules(), L"manual", false);
        publish_link_state();
    }
}

void MainWindow::show_tray_menu(POINT screen_pt)
{
    refresh_process_snapshot();
    std::vector<std::wstring> profile_names;
    for (const ScheduleProfile& p : model_.settings.profiles)
        profile_names.push_back(p.name);
    const std::wstring temp_text =
        safe_boost_scan_ready() ? format_bytes(safe_boost_bytes()) : std::wstring(L"0 B");
    const bool boost_active =
        (active_mode_ == L"boost" && (scanning_ || cleaning_)) || boost_after_scan_;
    int chosen = show_custom_tray_menu(
        hwnd_, theme_, fonts_, dpi_, screen_pt, profile_names, boost_status_, boost_active,
        temp_text, [this]() { start_boost_clean(); },
        [this]() {
            return (active_mode_ == L"boost" && (scanning_ || cleaning_)) || boost_after_scan_;
        },
        [this]() { return boost_status_; },
        [this]() {
            return safe_boost_scan_ready() ? format_bytes(safe_boost_bytes()) : std::wstring(L"0 B");
        });
    if (chosen == 1) {
        open_show();
    } else if (chosen == 2) {
        open_show();
        switch_page(PageClean);
        start_analyze(all_enabled_available_rules(), L"manual", false);
    } else if (chosen >= 100 && chosen - 100 < static_cast<int>(model_.settings.profiles.size())) {
        open_show();
        switch_page(PageSchedule);
        schedule_select(chosen - 100);
    }
}

void MainWindow::show_tray_context_menu(POINT screen_pt)
{
    constexpr int kIdShowMini = 1;
    constexpr int kIdQuit = 2;
    std::vector<ThemedMenuSpec> specs;
    specs.emplace_back(L"Show quick panel", kIdShowMini, false, model_.settings.tray_mini_layout);
    specs.emplace_back(L"", 0, true);
    specs.emplace_back(L"Quit", kIdQuit);
    const int cmd = show_themed_menu(hwnd_, theme_, fonts_, dpi_, screen_pt, specs);
    if (cmd == kIdShowMini) {
        model_.settings.tray_mini_layout = !model_.settings.tray_mini_layout;
        persist_settings();
    } else if (cmd == kIdQuit) {
        PostMessageW(hwnd_, WM_APP_QUIT, 0, 0);
    }
}

void MainWindow::on_paint(HDC dc, const RECT* dirty)
{
    if (client_w_ <= 0 || client_h_ <= 0)
        return;
    Canvas c;
    (void)dirty;
    // Always paint the full client surface at a zero origin. Partial
    // dirty-rect paints (origin-offset sub-surfaces) glitched on hover,
    // direction-dependently; full paints are immune by construction.
    const int ox = 0;
    const int oy = 0;
    const int sw = client_w_;
    const int sh = client_h_;
    if (!c.begin(dc, sw, sh, theme_.bg, dpi_, ox, oy))
        return;
    draw_frame(c);
    if (page_ == PageClean)
        paint_clean(c);
    else if (page_ == PageBoost)
        paint_boost(c);
    else if (page_ == PageOptimize)
        paint_optimize(c);
    else if (page_ == PageDebloat)
        paint_debloat(c);
    else if (page_ == PageSchedule)
        paint_schedule(c);
    else if (page_ == PageStartup)
        paint_startup(c);
    else if (page_ == PageUninstaller)
        paint_uninstall(c);
    else if (page_ == PageIntegrations)
        paint_integrations(c);
    else if (page_ == PageExclusions)
        paint_exclusions(c);
    else if (page_ == PageSettings)
        paint_settings(c);
    c.end(ox, oy);
}

void MainWindow::draw_frame(Canvas& c)
{
    const int W = client_w_, H = client_h_;
    // Mica fallback fills the client; the navigation pane stays transparent
    // over it and the content surface is a rounded #80FFFFFF layer.
    draw_sidebar(c);
    if (!theme_.high_contrast)
        c.round_fill(lt_.sidebar.right, 0, W + s(8), H + s(8), s(8), theme_.content);
    else
        c.fill_rect(lt_.sidebar.right, 0, W, H, theme_.content);
    draw_header(c);

    // Status toast (bottom-right, above the content edge) for non-clean pages.
    if (!status_.empty() && page_ != PageClean) {
        int pad = s(12);
        SIZE ts = c.text_size(fonts_.small, status_);
        int tw = std::min(static_cast<int>(ts.cx) + pad * 2, W - s(48));
        RECT r{ W - s(24) - tw, H - s(24) - s(32), W - s(24), H - s(24) };
        c.boxed(r.left, r.top, r.right, r.bottom, s(4), theme_.card, theme_.border);
        c.text(fonts_.small, status_, RECT{ r.left + pad, r.top, r.right - pad, r.bottom },
               DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, theme_.text2);
    }
}

void MainWindow::draw_sidebar(Canvas& c)
{
    const int left = s(12), right = lt_.sidebar.right - s(12);
    // NavigationView: no repeated wordmark/version; the name lives once in the
    // integrated caption and the version only in Settings.
    for (int i = 0; i < kNavCount; ++i) {
        RECT r{ left, s(24) + i * s(40), right, s(24) + i * s(40) + s(36) };
        bool selected = (page_ == i);
        bool hover = rect_contains(r, mouse_);
        if (selected)
            c.round_fill(r.left, r.top, r.right, r.bottom, s(4), theme_.nav_selected);
        else if (hover)
            c.round_fill(r.left, r.top, r.right, r.bottom, s(4), theme_.nav_hover);
        if (selected)
            c.round_fill(r.left, r.top + s(10), r.left + s(3), r.top + s(26), s(1), theme_.accent);
        COLORREF fg = selected ? theme_.text : (hover ? theme_.text : theme_.text2);
        c.text(fonts_.icons, kNavGlyphs[i], RECT{ r.left + s(12), r.top, r.left + s(40), r.bottom },
               DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, selected ? theme_.accent : fg);
        c.text(selected ? fonts_.body_strong : fonts_.body, kNavLabels[i],
               RECT{ r.left + s(48), r.top, r.right - s(8), r.bottom },
               DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, fg);
    }
}

void MainWindow::draw_header(Canvas& c)
{
    bool expert = page_ == PageClean && model_.settings.expert_mode;
    const wchar_t* subtitle = nullptr;
    if (page_ == PageClean)
        subtitle = expert ? kPageSubtitlesExpert[0] : kPageSubtitlesStandard[0];
    else
        subtitle = kOtherSubtitles[page_];

    c.text(fonts_.page_title, kPageTitles[page_], lt_.title,
           DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, theme_.text);
    // Reserve right side for header buttons: clip subtitle to the free width.
    int sub_right = lt_.subtitle.right;
    if (page_ == PageClean)
        sub_right = (expert ? lt_.search.left : lt_.seg_std.left) - s(12);
    else if (page_ == PageStartup || page_ == PageUninstaller)
        sub_right = lt_.btn_primary.left - s(12);
    c.text(fonts_.body, subtitle,
           RECT{ lt_.subtitle.left, lt_.subtitle.top, std::max(static_cast<int>(lt_.subtitle.left) + s(40), sub_right), lt_.subtitle.bottom },
           DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, theme_.text2);
}

void MainWindow::paint_focus_ring(Canvas& c, RECT r, int radius, COLORREF fill, COLORREF edge)
{
    if (r.right > r.left && r.bottom > r.top)
        c.ring(r.left, r.top, r.right, r.bottom, radius, std::max(1, s(2)), edge, fill);
}

void MainWindow::paint_button_surface(Canvas& c, RECT r, int radius, COLORREF fill, COLORREF border,
                                      COLORREF bottom)
{
    if (r.right <= r.left || r.bottom <= r.top)
        return;
    c.ring(r.left, r.top, r.right, r.bottom, radius, 1, border, fill);
    if (bottom != 0 && r.bottom - r.top > s(4)) {
        const int inset = std::min(radius, std::max(0, static_cast<int>(r.right - r.left) / 2));
        c.fill_rect(r.left + inset, r.bottom - 1, r.right - inset, r.bottom, bottom);
    }
}

void MainWindow::paint_btn(Canvas& c, RECT r, const std::wstring& label, ButtonKind kind, bool hovered,
                           bool disabled)
{
    if (disabled)
        hovered = false;
    const bool pressed = hovered && mouse_pressed_;
    const int radius = s(4);
    COLORREF fill = theme_.control, edge = theme_.button_border, bottom = theme_.button_bottom, fg = theme_.text;
    switch (kind) {
    case ButtonKind::Accent:
        fill = pressed ? style_accent_pressed(theme_) : (hovered ? style_accent_hover(theme_) : theme_.accent);
        edge = fill;
        bottom = pressed ? fill : blend_color(theme_.accent, RGB(0, 0, 0), theme_.dark ? 0.10 : 0.16);
        fg = theme_.on_accent;
        break;
    case ButtonKind::Neutral:
        fill = pressed ? theme_.pressed : (hovered ? theme_.hover : theme_.control);
        bottom = pressed ? theme_.button_border : theme_.button_bottom;
        fg = theme_.text;
        break;
    case ButtonKind::Danger:
        fill = pressed ? blend_color(theme_.bad, theme_.text, 0.22)
                       : (hovered ? blend_color(theme_.bad, theme_.text, 0.12) : theme_.bad);
        edge = fill;
        bottom = blend_color(theme_.bad, RGB(0, 0, 0), 0.20);
        fg = theme_.on_accent;
        break;
    case ButtonKind::Link:
        if (hovered)
            c.round_fill(r.left, r.top, r.right, r.bottom, radius,
                         pressed ? theme_.row_pressed : theme_.row_hover);
        c.text(fonts_.button, label, inset_rect(r, s(6), 0), DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX,
               disabled ? style_disabled(theme_) : theme_.accent);
        return;
    case ButtonKind::Ghost:
        fill = pressed ? theme_.pressed : (hovered ? theme_.hover : theme_.control);
        bottom = pressed ? theme_.button_border : theme_.button_bottom;
        fg = theme_.text2;
        break;
    }
    if (disabled) {
        fill = theme_.control_disabled;
        edge = theme_.button_border;
        bottom = 0;
        fg = style_disabled(theme_);
    }
    paint_button_surface(c, r, radius, fill, edge, bottom);
    c.text(fonts_.button, label, inset_rect(r, s(8), 0), DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, fg);
}

void MainWindow::paint_check(Canvas& c, RECT box, bool checked, bool tri_mid, bool disabled, bool hovered,
                             bool pressed)
{
    const int rad = s(4);
    COLORREF bg = theme_.control, edge = style_button_border(theme_);
    if (checked || tri_mid) {
        bg = theme_.accent;
        edge = theme_.accent;
    }
    if (hovered && !disabled && !checked && !tri_mid)
        edge = pressed ? theme_.text : theme_.accent;
    if (pressed && !disabled && !checked && !tri_mid)
        bg = style_press_fill(theme_);
    if (disabled) {
        bg = theme_.control;
        edge = style_button_border(theme_);
    }
    c.boxed(box.left, box.top, box.right, box.bottom, rad, bg, edge);
    int cx = (box.left + box.right) / 2, cy = (box.top + box.bottom) / 2;
    if (disabled)
        return;
    if (checked) {
        c.text(fonts_.icons_small, L"\uE73E", box, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, theme_.on_accent);
    } else if (tri_mid) {
        int h = std::max(2, s(2)), w = std::max(6, static_cast<int>(box.right - box.left) / 2 - s(1));
        c.fill_rect(cx - w / 2, cy - h / 2, cx + w / 2, cy + h / 2, theme_.on_accent);
    }
}

void MainWindow::paint_check_row(Canvas& c, RECT row, RECT box, const std::wstring& label, bool checked,
                                 bool disabled)
{
    bool hovered = rect_contains(row, mouse_);
    paint_check(c, box, checked, false, disabled, hovered);
    c.text(fonts_.body, label, RECT{ box.right + s(10), row.top, row.right, row.bottom },
           DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX,
           disabled ? style_disabled(theme_) : theme_.text);
}

int MainWindow::badge_width(Canvas& c, const std::wstring& text) const
{
    const SIZE ts = c.text_size(fonts_.small_strong, text);
    return static_cast<int>(ts.cx) + s(16);
}

void MainWindow::paint_badge(Canvas& c, int right_x, int mid_y, const std::wstring& text, COLORREF fg, COLORREF bg,
                             int* left_out)
{
    const int w = badge_width(c, text);
    const int h = s(20);
    RECT r{ right_x - w, mid_y - h / 2, right_x, mid_y + h / 2 };
    const COLORREF edge = blend_color(bg, fg, theme_.dark ? 0.30 : 0.20);
    c.boxed(r.left, r.top, r.right, r.bottom, s(4), bg, edge);
    c.text(fonts_.small_strong, text, r, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, fg);
    if (left_out)
        *left_out = r.left;
}

void MainWindow::paint_risk_badge(Canvas& c, int right_x, int mid_y, const Rule& rule)
{
    int left = right_x;
    if (rule.risk != RiskClass::Safe) {
        COLORREF fg = theme_.text2, bg = blend_color(theme_.card, theme_.text2, theme_.dark ? 0.16 : 0.08);
        if (rule.risk == RiskClass::Privacy) {
            fg = theme_.warn;
            bg = blend_color(theme_.card, theme_.warn, theme_.dark ? 0.16 : 0.09);
        } else if (rule.risk == RiskClass::Session) {
            fg = theme_.bad;
            bg = blend_color(theme_.card, theme_.bad, theme_.dark ? 0.20 : 0.10);
        } else {
            fg = theme_.bad;
            bg = blend_color(theme_.card, theme_.bad, theme_.dark ? 0.28 : 0.16);
        }
        paint_badge(c, left, mid_y, risk_class_label(rule.risk), fg, bg, &left);
        left -= s(6);
    }
    if (rule.needs_admin) {
        paint_badge(c, left, mid_y, L"Admin", theme_.text2,
                    blend_color(theme_.card, theme_.text2, theme_.dark ? 0.16 : 0.08), &left);
        left -= s(6);
    }
}

void MainWindow::paint_segmented(Canvas& c, const std::vector<RECT>& pills, const std::vector<std::wstring>& labels,
                                 int active_idx, POINT mouse_pt)
{
    if (pills.empty())
        return;
    const RECT group{ pills.front().left, pills.front().top, pills.back().right, pills.back().bottom };
    paint_button_surface(c, group, s(4), theme_.control, theme_.button_border, theme_.button_bottom);
    for (size_t i = 0; i < pills.size() && i < labels.size(); ++i) {
        RECT r = pills[i];
        bool active = static_cast<int>(i) == active_idx;
        bool hover = rect_contains(r, mouse_pt);
        bool pressed = hover && mouse_pressed_;
        if (active)
            paint_button_surface(c, r, s(4), pressed ? style_accent_pressed(theme_) : theme_.accent,
                                 theme_.accent, blend_color(theme_.accent, RGB(0, 0, 0), theme_.dark ? 0.10 : 0.16));
        else if (hover || pressed)
            c.round_fill(r.left + s(1), r.top + s(1), r.right - s(1), r.bottom - s(1), s(3),
                         pressed ? theme_.row_pressed : theme_.row_hover);
        COLORREF fg = active ? theme_.on_accent : theme_.text;
        c.text(active ? fonts_.small_strong : fonts_.small, labels[i], inset_rect(r, s(3), 0),
               DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, fg);
    }
}

void MainWindow::paint_selector_bar(Canvas& c, RECT first, RECT second, bool second_active)
{
    const RECT rects[2] = { first, second };
    const wchar_t* labels[2] = { L"Standard", L"Expert" };
    for (int i = 0; i < 2; ++i) {
        const RECT r = rects[i];
        const bool active = (i == 1) == second_active;
        const bool hover = rect_contains(r, mouse_);
        if (hover)
            c.round_fill(r.left + s(2), r.top, r.right - s(2), r.bottom, s(4),
                         mouse_pressed_ ? theme_.row_pressed : theme_.row_hover);
        c.text(active ? fonts_.body_strong : fonts_.body, labels[i], r,
               DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX,
               active ? theme_.text : (hover ? theme_.text : theme_.text2));
        if (active) {
            const int ux0 = r.left + s(14);
            const int ux1 = r.right - s(14);
            if (ux1 > ux0)
                c.round_fill(ux0, r.bottom - s(4), ux1, r.bottom - s(1), s(2), theme_.accent);
        }
    }
}

void MainWindow::paint_level_segments(Canvas& c, const std::vector<RECT>& pills, int active_idx, bool has_session,
                                      bool enabled)
{
    if (pills.empty())
        return;
    const RECT group{ pills.front().left, pills.front().top, pills.back().right, pills.back().bottom };
    paint_button_surface(c, group, s(4), enabled ? theme_.control : theme_.control_disabled,
                         theme_.button_border, enabled ? theme_.button_bottom : 0);
    static const wchar_t* kLabels[4] = { L"Off", L"1 Minimal", L"2 Standard", L"3 Full" };
    for (size_t i = 0; i < pills.size(); ++i) {
        const RECT r = pills[i];
        const bool active = static_cast<int>(i) == active_idx;
        const bool hover = enabled && rect_contains(r, mouse_);
        const bool pressed = hover && mouse_pressed_;
        if (active) {
            paint_button_surface(c, r, s(4), pressed ? style_accent_pressed(theme_) : theme_.accent,
                                 theme_.accent, blend_color(theme_.accent, RGB(0, 0, 0), theme_.dark ? 0.10 : 0.16));
        } else if (hover || pressed) {
            c.round_fill(r.left + s(1), r.top + s(1), r.right - s(1), r.bottom - s(1), s(3),
                         pressed ? theme_.pressed : theme_.hover);
        }
        const wchar_t* label = i < 4 ? kLabels[i] : L"";
        COLORREF fg = active ? theme_.on_accent : (enabled ? theme_.text : theme_.disabled);
        if (!enabled && active)
            fg = theme_.disabled;
        c.text(active ? fonts_.small_strong : fonts_.small, label, inset_rect(r, s(3), 0),
               DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, fg);
    }
    (void)has_session;
}

void MainWindow::paint_empty(Canvas& c, RECT area, const std::wstring& title, const std::wstring& hint,
                             bool strong_hint)
{
    const int cx = (area.left + area.right) / 2;
    const int cy = (area.top + area.bottom) / 2;
    RECT ir{ cx - s(24), cy - s(88), cx + s(24), cy - s(40) };
    c.text(fonts_.icons_empty, L"\uE721", ir, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX,
           theme_.disabled);
    RECT tr{ area.left + s(24), cy - s(24), area.right - s(24), cy + s(2) };
    c.text(fonts_.body_strong, title, tr, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX,
           theme_.text);
    RECT hr{ area.left + s(24), cy + s(2), area.right - s(24), cy + s(24) };
    c.text(fonts_.small, hint, hr, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX,
           strong_hint ? theme_.text2 : theme_.disabled);
}

void MainWindow::paint_stepper(Canvas& c, RECT minus_r, RECT val_r, RECT plus_r, const std::wstring& value,
                               POINT mouse_pt, bool enabled)
{
    auto draw_step = [&](RECT r, const wchar_t* glyph) {
        bool hover = enabled && rect_contains(r, mouse_pt);
        COLORREF fill = hover ? theme_.hover : theme_.control;
        COLORREF edge = style_button_border(theme_);
        if (!enabled) {
            fill = theme_.control;
            edge = style_button_border(theme_);
        }
        c.boxed(r.left, r.top, r.right, r.bottom, s(5), fill, edge);
        c.text(fonts_.icons_small, glyph, r, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX,
               enabled ? theme_.text : style_disabled(theme_));
    };
    draw_step(minus_r, L"\uE738"); // Remove (minus)
    draw_step(plus_r, L"\uE710");  // Add (plus)
    c.text(fonts_.body_strong, value, val_r, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX,
           enabled ? theme_.text : style_disabled(theme_));
}
