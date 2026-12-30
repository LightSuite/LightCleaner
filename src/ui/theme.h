#pragma once

#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

// Windows 11 Fluent tokens are 0xAARRGGBB. COLORREF's high byte is otherwise
// unused, so Canvas treats a zero high byte as opaque legacy RGB and a
// non-zero high byte as an alpha-blended Fluent fill.
inline COLORREF argb_color(unsigned alpha, unsigned r, unsigned g, unsigned b)
{
    return (static_cast<COLORREF>(alpha & 0xFFu) << 24) |
           (static_cast<COLORREF>(r & 0xFFu) << 16) |
           (static_cast<COLORREF>(g & 0xFFu) << 8) |
           static_cast<COLORREF>(b & 0xFFu);
}

struct Theme {
    bool dark = false;
    bool high_contrast = false;
    // Mica fallback / solid window surface.
    COLORREF bg = RGB(243, 243, 243);
    // Content layer over Mica: #80FFFFFF, cards #B3FFFFFF with #0F000000 edge.
    COLORREF content = argb_color(0x80, 255, 255, 255);
    COLORREF card = argb_color(0xB3, 255, 255, 255);
    COLORREF border = argb_color(0x0F, 0, 0, 0);
    COLORREF divider = argb_color(0x0F, 0, 0, 0);
    // Effective (composited over white) text colors for DirectWrite.
    COLORREF text = RGB(26, 26, 26);       // #E4000000
    COLORREF text2 = RGB(96, 96, 96);      // #9E000000
    COLORREF disabled = RGB(166, 166, 166); // #5C000000
    COLORREF accent = RGB(0, 95, 184);     // system accent, Dark1 in light mode
    COLORREF on_accent = RGB(255, 255, 255);
    // Actual system accent color (DWM AccentColor) used for the app/taskbar/
    // tray icons so they always match the user's Windows accent.
    COLORREF icon_accent = RGB(0, 120, 212);
    COLORREF control = argb_color(0xB3, 255, 255, 255);
    COLORREF hover = argb_color(0x80, 249, 249, 249);
    COLORREF pressed = argb_color(0x4D, 249, 249, 249);
    COLORREF control_disabled = argb_color(0x4D, 249, 249, 249);
    COLORREF button_border = argb_color(0x0F, 0, 0, 0);
    COLORREF button_bottom = argb_color(0x29, 0, 0, 0);
    // NavigationView / list states.
    COLORREF nav_selected = argb_color(0x09, 0, 0, 0);
    COLORREF nav_hover = argb_color(0x06, 0, 0, 0);
    COLORREF row_hover = argb_color(0x06, 0, 0, 0);
    COLORREF row_pressed = argb_color(0x0A, 0, 0, 0);
    COLORREF row_selected = argb_color(0x09, 0, 0, 0);
    COLORREF track = RGB(200, 200, 200);
    COLORREF thumb = RGB(140, 140, 140);
    COLORREF good = RGB(5, 150, 105);
    COLORREF warn = RGB(180, 83, 9);
    COLORREF bad = RGB(185, 28, 28);
};

// Follows the user's Windows light/dark/high-contrast setting and accent
// colour, unless theme_mode forces it: 0 = system, 1 = light, 2 = dark.
Theme load_theme(int theme_mode = 0);
void apply_window_theme(HWND hwnd, const Theme& theme);

// Linear mix: t = 0 returns a, t = 1 returns b. Alpha is ignored (result is
// an opaque COLORREF unless callers pass the result through argb_color).
COLORREF blend_color(COLORREF a, COLORREF b, double t);
