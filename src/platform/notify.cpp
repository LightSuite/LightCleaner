#include "notify.h"
#include "util.h"

#include <shellapi.h>

#include <algorithm>
#include <string>

namespace {

constexpr UINT kNotifyId = 0x4C43;
constexpr UINT kNotifyMessage = WM_APP + 0x43;

HICON resolve_icon(HICON icon)
{
    if (icon)
        return icon;
    HMODULE module = GetModuleHandleW(nullptr);
    HICON loaded = static_cast<HICON>(LoadImageW(module, MAKEINTRESOURCEW(101), IMAGE_ICON, 0, 0,
                                                 LR_DEFAULTSIZE | LR_SHARED));
    if (!loaded)
        loaded = static_cast<HICON>(LoadImageW(nullptr, IDI_INFORMATION, IMAGE_ICON, 0, 0,
                                               LR_DEFAULTSIZE | LR_SHARED));
    return loaded;
}

void copy_limited(wchar_t* dest, size_t capacity, const std::wstring& text)
{
    if (capacity == 0)
        return;
    const size_t count = std::min(text.size(), capacity - 1);
    if (count > 0)
        wmemcpy(dest, text.data(), count);
    dest[count] = L'\0';
}

LRESULT CALLBACK notify_wnd_proc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam)
{
    return DefWindowProcW(hwnd, msg, wparam, lparam);
}

bool fill_info(NOTIFYICONDATAW& nid, HWND hwnd, HICON icon, const std::wstring& title,
               const std::wstring& text)
{
    nid = NOTIFYICONDATAW{};
    nid.cbSize = sizeof(NOTIFYICONDATAW);
    nid.hWnd = hwnd;
    nid.uID = kNotifyId;
    nid.uFlags = NIF_INFO | NIF_ICON | NIF_TIP | NIF_MESSAGE;
    nid.uCallbackMessage = kNotifyMessage;
    nid.hIcon = icon;
    copy_limited(nid.szTip, 128, title);
    nid.dwInfoFlags = NIIF_INFO;
    copy_limited(nid.szInfoTitle, 64, title);
    copy_limited(nid.szInfo, 256, text);
    return true;
}

} // namespace

bool show_tray_notification(HWND owner, HICON icon, const std::wstring& title,
                            const std::wstring& text)
{
    const HICON tray_icon = resolve_icon(icon);
    if (owner) {
        NOTIFYICONDATAW nid{};
        fill_info(nid, owner, tray_icon, title, text);
        nid.uFlags = NIF_ICON | NIF_TIP | NIF_MESSAGE;
        nid.dwInfoFlags = 0;
        nid.szInfoTitle[0] = L'\0';
        nid.szInfo[0] = L'\0';
        // Adds the icon if it does not exist yet; failure when already present is fine.
        Shell_NotifyIconW(NIM_ADD, &nid);

        fill_info(nid, owner, tray_icon, title, text);
        return Shell_NotifyIconW(NIM_MODIFY, &nid) != FALSE;
    }

    HINSTANCE instance = GetModuleHandleW(nullptr);
    const wchar_t* notify_class = lc_runtime_window_class(L"LightCleanerNotifyWnd");
    WNDCLASSW wc{};
    wc.lpfnWndProc = notify_wnd_proc;
    wc.hInstance = instance;
    wc.lpszClassName = notify_class;
    RegisterClassW(&wc); // Fails harmlessly when already registered.

    HWND hwnd = CreateWindowExW(0, notify_class, L"", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr,
                                instance, nullptr);
    if (!hwnd)
        return false;

    NOTIFYICONDATAW nid{};
    fill_info(nid, hwnd, tray_icon, title, text);
    nid.uFlags = NIF_ICON | NIF_TIP | NIF_MESSAGE;
    nid.dwInfoFlags = 0;
    nid.szInfoTitle[0] = L'\0';
    nid.szInfo[0] = L'\0';
    BOOL added = Shell_NotifyIconW(NIM_ADD, &nid);
    if (!added) {
        DestroyWindow(hwnd);
        return false;
    }

    fill_info(nid, hwnd, tray_icon, title, text);
    BOOL modified = Shell_NotifyIconW(NIM_MODIFY, &nid);

    // Pump messages while the balloon is visible.
    const ULONGLONG start = GetTickCount64();
    MSG msg{};
    while (GetTickCount64() - start < 3500) {
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        Sleep(50);
    }

    NOTIFYICONDATAW del{};
    del.cbSize = sizeof(NOTIFYICONDATAW);
    del.hWnd = hwnd;
    del.uID = kNotifyId;
    Shell_NotifyIconW(NIM_DELETE, &del);
    DestroyWindow(hwnd);
    return modified != FALSE;
}
