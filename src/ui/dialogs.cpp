#include "dialogs.h"

#include <algorithm>

#include <windowsx.h>

#include "gfx.h"
#include "text.h"
#include "ui_style.h"
#include "widgets.h"

// Runtime class name helper (platform/util.h); declared here so the windowless
// render harness can keep its util.h macro fakes scoped after dialogs.cpp.
const wchar_t* lc_runtime_window_class(const wchar_t* prod_class);

std::wstring clipboard_get_text()
{
    std::wstring out;
    if (!OpenClipboard(nullptr))
        return out;
    HANDLE data = GetClipboardData(CF_UNICODETEXT);
    if (data) {
        const wchar_t* ptr = static_cast<const wchar_t*>(GlobalLock(data));
        if (ptr) {
            out = ptr;
            GlobalUnlock(data);
        }
    }
    CloseClipboard();
    return out;
}

void clipboard_set_text(const std::wstring& text)
{
    if (!OpenClipboard(nullptr))
        return;
    EmptyClipboard();
    size_t bytes = (text.size() + 1) * sizeof(wchar_t);
    HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (mem) {
        void* ptr = GlobalLock(mem);
        if (ptr) {
            memcpy(ptr, text.c_str(), bytes);
            GlobalUnlock(mem);
            SetClipboardData(CF_UNICODETEXT, mem);
        } else {
            GlobalFree(mem);
        }
    }
    CloseClipboard();
}

namespace {

constexpr int kIdOk = 101;
constexpr int kIdCancel = 102;
constexpr UINT_PTR kCaretTimer = 1;

struct DialogState {
    std::wstring title;
    std::wstring message;
    std::wstring label;
    std::wstring placeholder;
    std::vector<std::wstring> buttons;
    int danger_button = -1;
    int primary_button = -1;
    bool prompt = false;
    bool has_placeholder = false;
    TextEdit edit;
    int result = -1;
    bool done = false;
    bool editing = false;
    bool caret_on = true;
    Theme theme;
    UiFonts fonts;
    int dpi = 96;
    HWND hwnd = nullptr;
    HWND owner = nullptr;
    bool owner_was_enabled = false;
    bool owner_restored = false;
    RECT rc_field{};
    std::vector<RECT> rc_buttons;
    RECT rc_body{};
    int width = 440;
    int height = 220;
    UINT dpi_aware = 0;

    int s(int v) const { return MulDiv(v, dpi, 96); }
};

void restore_dialog_owner(DialogState& st)
{
    if (st.owner && st.owner_was_enabled && !st.owner_restored && IsWindow(st.owner)) {
        st.owner_restored = true;
        EnableWindow(st.owner, TRUE);
        SetForegroundWindow(st.owner);
    }
}

int measure_buttons_width(DialogState& st)
{
    if (st.buttons.empty())
        return st.s(40);
    Canvas c;
    HDC screen = GetDC(nullptr);
    int total = 0;
    const int gap = st.s(8);
    if (c.begin(screen, st.s(800), st.s(40), RGB(0, 0, 0), st.dpi)) {
        for (size_t i = 0; i < st.buttons.size(); ++i) {
            SIZE ts = c.text_size(st.fonts.button, st.buttons[i]);
            total += std::max(st.s(104), static_cast<int>(ts.cx) + st.s(36));
            if (i > 0)
                total += gap;
        }
        c.discard();
    } else {
        total = static_cast<int>(st.buttons.size()) * st.s(104) + gap * (static_cast<int>(st.buttons.size()) - 1);
    }
    ReleaseDC(nullptr, screen);
    return total + st.s(40);
}

void place_buttons(DialogState& st, Canvas& c, int client_w, int bottom)
{
    const int bh = st.s(32);
    const int gap = st.s(8);
    int n = static_cast<int>(st.buttons.size());
    std::vector<int> widths(static_cast<size_t>(n), st.s(104));
    int total = 0;
    for (int i = 0; i < n; ++i) {
        SIZE ts = c.text_size(st.fonts.button, st.buttons[static_cast<size_t>(i)]);
        widths[static_cast<size_t>(i)] = std::max(st.s(104), static_cast<int>(ts.cx) + st.s(36));
        total += widths[static_cast<size_t>(i)] + (i ? gap : 0);
    }
    int x = client_w - st.s(20) - total;
    int y = bottom - st.s(20) - bh;
    st.rc_buttons.clear();
    for (int i = 0; i < n; ++i) {
        st.rc_buttons.push_back(RECT{ x, y, x + widths[static_cast<size_t>(i)], y + bh });
        x += widths[static_cast<size_t>(i)] + gap;
    }
}

int measure_message_height(DialogState& st, int width)
{
    Canvas c;
    HDC screen = GetDC(nullptr);
    bool ok = c.begin(screen, st.s(600), st.s(40), RGB(0, 0, 0), st.dpi);
    int h = 0;
    if (ok) {
        h = measure_wrapped(c, st.fonts.body, st.message, width - st.s(40), st.s(20));
        c.discard();
    }
    ReleaseDC(nullptr, screen);
    return h;
}

void compute_size(DialogState& st)
{
    st.width = std::max(st.s(st.prompt ? 460 : 440), measure_buttons_width(st));
    int msg_h = measure_message_height(st, st.width);
    int h = st.s(20) + st.s(26) + st.s(8);
    if (!st.message.empty())
        h += msg_h + st.s(12);
    if (st.prompt) {
        h += st.s(18) + st.s(6) + st.s(34) + st.s(14);
    } else {
        h += st.s(4);
    }
    h += st.s(32) + st.s(20);
    st.height = h;
}

void paint_dialog(DialogState& st, HDC target, int w, int h)
{
    Canvas c;
    if (!c.begin(target, w, h, st.theme.card, st.dpi))
        return;
    const int pad = st.s(20);
    int y = pad;
    c.text(st.fonts.title, st.title, RECT{ pad, y, w - pad, y + st.s(26) },
           DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, st.theme.text);
    y += st.s(26) + st.s(8);
    if (!st.message.empty()) {
        int used = draw_wrapped(c, st.fonts.body, st.message, RECT{ pad, y, w - pad, h }, st.theme.text2,
                                st.s(20));
        y += used + st.s(12);
    }
    if (st.prompt) {
        c.text(st.fonts.small, st.label, RECT{ pad, y, w - pad, y + st.s(18) },
               DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, st.theme.text2);
        y += st.s(18) + st.s(6);
        st.rc_field = RECT{ pad, y, w - pad, y + st.s(34) };
        draw_text_edit(c, st.fonts.body, st.edit, st.rc_field, st.theme.text, st.theme.text2,
                       st.has_placeholder ? st.placeholder : L"", true, st.theme.bg, st.theme.border,
                       st.theme.accent);
        if (st.editing && st.caret_on) {
            // Caret drawn by draw_text_edit only when focused; blinking handled
            // by the timer invalidating the field (second overlay skipped).
        }
    }
    place_buttons(st, c, w, h);
    for (size_t i = 0; i < st.buttons.size(); ++i) {
        RECT r = st.rc_buttons[i];
        const int ii = static_cast<int>(i);
        const int default_primary = static_cast<int>(st.buttons.size()) - 1;
        bool primary = st.prompt ? (ii == 0)
                                 : (ii == (st.primary_button >= 0 ? st.primary_button : default_primary));
        bool danger = ii == st.danger_button && !primary;
        bool cancel = !primary && !danger;
        COLORREF fill = primary ? st.theme.accent : danger ? st.theme.bad : st.theme.control;
        COLORREF fg = (primary || danger) ? (primary ? st.theme.on_accent : RGB(255, 255, 255)) : st.theme.text;
        COLORREF edge = cancel ? st.theme.border : fill;
        c.boxed(r.left, r.top, r.right, r.bottom, st.s(6), fill, edge);
        c.text(st.fonts.button, st.buttons[i], r, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, fg);
    }
    c.end(0, 0);
}

void finish_dialog(DialogState& st, int result)
{
    st.result = result;
    st.done = true;
    st.editing = false;
    KillTimer(st.hwnd, kCaretTimer);
    PostMessageW(st.hwnd, WM_CLOSE, 0, 0);
}

LRESULT CALLBACK dialog_proc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam)
{
    DialogState* st = reinterpret_cast<DialogState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (msg == WM_NCCREATE) {
        CREATESTRUCTW* cs = reinterpret_cast<CREATESTRUCTW*>(lparam);
        st = static_cast<DialogState*>(cs->lpCreateParams);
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
        paint_dialog(*st, dc, rc.right - rc.left, rc.bottom - rc.top);
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_ERASEBKGND:
        return 1;
    case WM_LBUTTONDOWN: {
        POINT pt{ GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam) };
        for (size_t i = 0; i < st->rc_buttons.size(); ++i) {
            if (rect_contains(st->rc_buttons[i], pt)) {
                if (st->prompt && i == 0) {
                    if (st->edit.text.empty())
                        return 0;
                    finish_dialog(*st, static_cast<int>(i));
                } else {
                    finish_dialog(*st, static_cast<int>(i));
                }
                return 0;
            }
        }
        if (st->prompt) {
            bool in = rect_contains(st->rc_field, pt);
            st->editing = in;
            SetFocus(hwnd);
            if (in) {
                st->edit.caret = st->edit.anchor = st->edit.text.size();
            }
        }
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    }
    case WM_KEYDOWN: {
        bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
        bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
        if (wparam == VK_ESCAPE) {
            finish_dialog(*st, st->prompt ? -1 : static_cast<int>(st->buttons.size()) - 1);
            return 0;
        }
        if (wparam == VK_RETURN) {
            if (st->prompt) {
                if (!st->edit.text.empty())
                    finish_dialog(*st, 0);
            } else {
                const int def = st->primary_button >= 0 ? st->primary_button
                                                        : static_cast<int>(st->buttons.size()) - 1;
                finish_dialog(*st, def);
            }
            return 0;
        }
        if (st->prompt && st->editing) {
            if (ctrl && (wparam == 'V' || wparam == 'v')) {
                std::wstring clip = clipboard_get_text();
                std::wstring single;
                for (wchar_t ch : clip) {
                    if (ch == L'\r' || ch == L'\n')
                        continue;
                    single.push_back(ch);
                }
                st->edit.insert(single);
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            if (ctrl && (wparam == 'C' || wparam == 'c' || wparam == 'X' || wparam == 'x')) {
                if (st->edit.has_selection()) {
                    size_t lo = std::min(st->edit.caret, st->edit.anchor), hi = std::max(st->edit.caret, st->edit.anchor);
                    if (wparam == 'C' || wparam == 'c') {
                        clipboard_set_text(st->edit.text.substr(lo, hi - lo));
                    } else {
                        st->edit.insert(L"");
                    }
                    InvalidateRect(hwnd, nullptr, FALSE);
                }
                return 0;
            }
            if (st->edit.handle_key(static_cast<UINT>(wparam), ctrl, shift)) {
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
        }
        break;
    }
    case WM_CHAR: {
        wchar_t ch = static_cast<wchar_t>(wparam);
        if (st->prompt && st->editing && ch >= 0x20 && ch != 0x7F) {
            st->edit.handle_char(ch, 1024);
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;
    }
    case WM_TIMER:
        if (wparam == kCaretTimer) {
            st->caret_on = !st->caret_on;
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;
    case WM_CLOSE:
        // Re-enable the owner before destroying so Windows activates it
        // directly instead of flashing the window underneath.
        restore_dialog_owner(*st);
        DestroyWindow(hwnd);
        return 0;
    case WM_DESTROY:
        // Alt+F4 / external close: unblock the modal loop with the default
        // (cancel) result instead of leaving the owner disabled forever.
        st->done = true;
        st->editing = false;
        return 0;
    default:
        break;
    }
    return DefWindowProcW(hwnd, msg, wparam, lparam);
}

void register_dialog_class()
{
    static bool registered = false;
    if (registered)
        return;
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = dialog_proc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = lc_runtime_window_class(L"LightCleaner.Dialog");
    wc.style = CS_HREDRAW | CS_VREDRAW;
    RegisterClassExW(&wc);
    registered = true;
}

void center_on_owner(HWND hwnd, HWND owner, int w, int h, int dpi)
{
    RECT area{};
    if (owner && IsWindowVisible(owner)) {
        GetWindowRect(owner, &area);
    } else {
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &area, 0);
    }
    int x = area.left + ((area.right - area.left) - w) / 2;
    int y = area.top + ((area.bottom - area.top) - h) / 2;
    // Clamp to the monitor work area of the owner.
    HMONITOR mon = MonitorFromWindow(owner ? owner : GetForegroundWindow(), MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    if (GetMonitorInfoW(mon, &mi)) {
        if (x + w > mi.rcWork.right)
            x = mi.rcWork.right - w;
        if (y + h > mi.rcWork.bottom)
            y = mi.rcWork.bottom - h;
        if (x < mi.rcWork.left)
            x = mi.rcWork.left;
        if (y < mi.rcWork.top)
            y = mi.rcWork.top;
    }
    (void)dpi;
    SetWindowPos(hwnd, HWND_TOP, x, y, w, h, SWP_NOACTIVATE | SWP_SHOWWINDOW);
}

int run_dialog(HWND owner, DialogState& st)
{
    register_dialog_class();
    compute_size(st);
    HWND hwnd = CreateWindowExW(WS_EX_DLGMODALFRAME, lc_runtime_window_class(L"LightCleaner.Dialog"),
                                st.title.c_str(), WS_POPUP | WS_CLIPCHILDREN, 0, 0, st.width, st.height,
                                owner, nullptr, GetModuleHandleW(nullptr), &st);
    if (!hwnd)
        return -1;
    apply_window_theme(hwnd, st.theme);
    st.owner = owner;
    st.owner_was_enabled = owner && IsWindowEnabled(owner);
    st.owner_restored = false;
    if (st.owner_was_enabled)
        EnableWindow(owner, FALSE);
    center_on_owner(hwnd, owner, st.width, st.height, st.dpi);
    SetForegroundWindow(hwnd);
    SetFocus(hwnd);
    st.caret_on = true;
    SetTimer(hwnd, kCaretTimer, 530, nullptr);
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
    restore_dialog_owner(st);
    if (IsWindow(hwnd))
        DestroyWindow(hwnd);
    if (saw_quit)
        PostQuitMessage(static_cast<int>(quit_code));
    return st.result;
}

DialogState make_state(HWND owner, const Theme& theme, int dpi)
{
    DialogState st;
    st.theme = theme;
    st.dpi = dpi;
    st.fonts = make_ui_fonts(dpi, 100);
    (void)owner;
    return st;
}

} // namespace

int dialog_message(HWND owner, const Theme& theme, int dpi, const std::wstring& title,
                   const std::wstring& message, const std::vector<std::wstring>& buttons,
                   int danger_button, int primary_button)
{
    DialogState st = make_state(owner, theme, dpi);
    st.title = title;
    st.message = message;
    st.buttons = buttons.empty() ? std::vector<std::wstring>{ L"OK" } : buttons;
    st.danger_button = danger_button;
    st.primary_button = primary_button;
    st.result = static_cast<int>(st.buttons.size()) - 1;
    // Copy the state into a heap object because the window stores a pointer.
    DialogState* heap = new DialogState(st);
    int r = run_dialog(owner, *heap);
    delete heap;
    return r;
}

bool dialog_prompt(HWND owner, const Theme& theme, int dpi, const std::wstring& title,
                   const std::wstring& label, const std::wstring& initial, std::wstring& out,
                   const std::wstring& ok_label)
{
    DialogState* st = new DialogState(make_state(owner, theme, dpi));
    st->prompt = true;
    st->title = title;
    st->label = label;
    st->buttons = { ok_label, L"Cancel" };
    st->edit.set(initial);
    st->result = -1;
    int r = run_dialog(owner, *st);
    bool ok = (r == 0 && !st->edit.text.empty());
    if (ok)
        out = st->edit.text;
    delete st;
    return ok;
}
