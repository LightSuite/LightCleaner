#pragma once

#include <string>

#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

// Shows a tray balloon notification. When owner is null a temporary hidden
// window + icon is created for the lifetime of the balloon (headless
// --auto-clean runs) and removed before returning. Returns true on success.
bool show_tray_notification(HWND owner, HICON icon, const std::wstring& title,
                            const std::wstring& text);
