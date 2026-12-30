#include "theme.h"

#include <cmath>

namespace {

bool dwm_set(HWND hwnd, DWORD attribute, DWORD value)
{
    using SetAttributeFn = HRESULT(WINAPI*)(HWND, DWORD, LPCVOID, DWORD);
    static SetAttributeFn fn = []() -> SetAttributeFn {
        HMODULE module = LoadLibraryW(L"dwmapi.dll");
        if (!module)
            return nullptr;
        return reinterpret_cast<SetAttributeFn>(
            reinterpret_cast<void*>(GetProcAddress(module, "DwmSetWindowAttribute")));
    }();
    return fn && fn(hwnd, attribute, &value, sizeof(value)) == 0;
}

bool system_uses_light_theme()
{
    DWORD light = 1;
    DWORD size = sizeof(light);
    if (RegGetValueW(HKEY_CURRENT_USER,
                     L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                     L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &light, &size) != ERROR_SUCCESS)
        return true;
    return light != 0;
}

bool system_uses_high_contrast()
{
    HIGHCONTRASTW hc{};
    hc.cbSize = sizeof(hc);
    if (!SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(hc), &hc, 0))
        return false;
    return (hc.dwFlags & HCF_HIGHCONTRASTON) != 0;
}

bool read_accent_palette(BYTE palette[32])
{
    DWORD bytes = 32;
    return RegGetValueW(HKEY_CURRENT_USER,
                        L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Accent",
                        L"AccentPalette", RRF_RT_REG_BINARY, nullptr, palette, &bytes) == ERROR_SUCCESS &&
           bytes == 32;
}

// The user's chosen Windows accent as stored by DWM (0xAABBGGRR). This is the
// exact color Explorer/Settings use for highlights, taskbar and tray icons.
bool read_system_accent(COLORREF& out)
{
    DWORD value = 0;
    DWORD bytes = sizeof(value);
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\DWM", L"AccentColor",
                     RRF_RT_REG_DWORD, nullptr, &value, &bytes) != ERROR_SUCCESS)
        return false;
    if ((value >> 24) == 0)
        return false;
    out = RGB(value & 0xFF, (value >> 8) & 0xFF, (value >> 16) & 0xFF);
    return true;
}

double color_luminance(COLORREF c)
{
    return (0.299 * GetRValue(c) + 0.587 * GetGValue(c) + 0.114 * GetBValue(c)) / 255.0;
}

void load_high_contrast_theme(Theme& theme)
{
    theme.high_contrast = true;
    theme.bg = GetSysColor(COLOR_WINDOW);
    theme.content = theme.bg;
    theme.card = GetSysColor(COLOR_WINDOW);
    theme.border = GetSysColor(COLOR_3DSHADOW);
    theme.divider = GetSysColor(COLOR_3DSHADOW);
    theme.text = GetSysColor(COLOR_WINDOWTEXT);
    theme.text2 = GetSysColor(COLOR_WINDOWTEXT);
    theme.disabled = GetSysColor(COLOR_GRAYTEXT);
    theme.accent = GetSysColor(COLOR_HIGHLIGHT);
    theme.on_accent = GetSysColor(COLOR_HIGHLIGHTTEXT);
    theme.icon_accent = theme.accent;
    theme.control = GetSysColor(COLOR_BTNFACE);
    theme.hover = GetSysColor(COLOR_HIGHLIGHT);
    theme.pressed = GetSysColor(COLOR_HIGHLIGHT);
    theme.control_disabled = GetSysColor(COLOR_BTNFACE);
    theme.button_border = GetSysColor(COLOR_3DSHADOW);
    theme.button_bottom = GetSysColor(COLOR_3DSHADOW);
    theme.nav_selected = GetSysColor(COLOR_HIGHLIGHT);
    theme.nav_hover = GetSysColor(COLOR_HIGHLIGHT);
    theme.row_hover = GetSysColor(COLOR_HIGHLIGHT);
    theme.row_pressed = GetSysColor(COLOR_HIGHLIGHT);
    theme.row_selected = GetSysColor(COLOR_HIGHLIGHT);
    theme.track = GetSysColor(COLOR_SCROLLBAR);
    theme.thumb = GetSysColor(COLOR_BTNTEXT);
    theme.good = theme.text;
    theme.warn = theme.text;
    theme.bad = theme.text;
}
} // namespace

Theme load_theme(int theme_mode)
{
    Theme theme;
    if (system_uses_high_contrast()) {
        load_high_contrast_theme(theme);
        return theme;
    }

    theme.dark = theme_mode == 2 ? true : theme_mode == 1 ? false : !system_uses_light_theme();

    if (theme.dark) {
        // Dark equivalents of the WinUI layer/card/control tokens. The solid
        // Mica fallback is #202020; translucent white layers step up to the
        // familiar Windows 11 dark surfaces.
        theme.bg = RGB(32, 32, 32);
        theme.content = argb_color(0x0D, 255, 255, 255);
        theme.card = argb_color(0x0D, 255, 255, 255);
        theme.border = argb_color(0x14, 255, 255, 255);
        theme.divider = argb_color(0x14, 255, 255, 255);
        theme.text = RGB(255, 255, 255);
        theme.text2 = RGB(196, 196, 196);
        theme.disabled = RGB(130, 130, 130);
        theme.accent = RGB(96, 205, 255);
        theme.on_accent = RGB(0, 0, 0);
        theme.control = argb_color(0x12, 255, 255, 255);
        theme.hover = argb_color(0x1A, 255, 255, 255);
        theme.pressed = argb_color(0x0D, 255, 255, 255);
        theme.control_disabled = argb_color(0x0A, 255, 255, 255);
        theme.button_border = argb_color(0x17, 255, 255, 255);
        theme.button_bottom = argb_color(0x26, 255, 255, 255);
        theme.nav_selected = argb_color(0x0F, 255, 255, 255);
        theme.nav_hover = argb_color(0x0A, 255, 255, 255);
        theme.row_hover = argb_color(0x0A, 255, 255, 255);
        theme.row_pressed = argb_color(0x12, 255, 255, 255);
        theme.row_selected = argb_color(0x10, 255, 255, 255);
        theme.track = RGB(110, 110, 110);
        theme.thumb = RGB(69, 69, 69);
        theme.good = RGB(52, 211, 153);
        theme.warn = RGB(251, 191, 36);
        theme.bad = RGB(248, 113, 113);
    } else {
        // Windows 11 light Fluent tokens. #F3F3F3 is the Mica fallback.
        theme.bg = RGB(243, 243, 243);
        theme.content = argb_color(0x80, 255, 255, 255);
        theme.card = argb_color(0xB3, 255, 255, 255);
        theme.border = argb_color(0x0F, 0, 0, 0);
        theme.divider = argb_color(0x0F, 0, 0, 0);
        // #E4000000 / #9E000000 / #5C000000 composited over the light surface.
        theme.text = RGB(26, 26, 26);
        theme.text2 = RGB(96, 96, 96);
        theme.disabled = RGB(166, 166, 166);
        theme.accent = RGB(0, 95, 184);
        theme.on_accent = RGB(255, 255, 255);
        theme.control = argb_color(0xB3, 255, 255, 255);
        theme.hover = argb_color(0x80, 249, 249, 249);
        theme.pressed = argb_color(0x4D, 249, 249, 249);
        theme.control_disabled = argb_color(0x4D, 249, 249, 249);
        theme.button_border = argb_color(0x0F, 0, 0, 0);
        theme.button_bottom = argb_color(0x29, 0, 0, 0);
        theme.nav_selected = argb_color(0x09, 0, 0, 0);
        theme.nav_hover = argb_color(0x06, 0, 0, 0);
        theme.row_hover = argb_color(0x06, 0, 0, 0);
        theme.row_pressed = argb_color(0x0A, 0, 0, 0);
        theme.row_selected = argb_color(0x09, 0, 0, 0);
        theme.track = RGB(180, 180, 180);
        theme.thumb = RGB(255, 255, 255);
        theme.good = RGB(5, 150, 105);
        theme.warn = RGB(180, 83, 9);
        theme.bad = RGB(185, 28, 28);
    }

    // Accent follows the real Windows colors:
    //  - light mode: the chosen system accent (palette entry 3, Dark1);
    //  - dark mode: the light accent variant Windows uses for dark toggles
    //    (palette entry 1);
    //  - icons (taskbar/tray/sidebar) always use the exact DWM AccentColor.
    COLORREF system_accent = RGB(0, 120, 212);
    const bool have_system_accent = read_system_accent(system_accent);
    theme.icon_accent = system_accent;
    BYTE palette[32];
    if (read_accent_palette(palette)) {
        const BYTE* color = palette + (theme.dark ? 1 : 3) * 4;
        theme.accent = RGB(color[0], color[1], color[2]);
        if (!have_system_accent) {
            const BYTE* c3 = palette + 3 * 4;
            theme.icon_accent = RGB(c3[0], c3[1], c3[2]);
        }
    } else if (theme.dark) {
        theme.accent = RGB(76, 194, 255);
    }
    theme.on_accent = color_luminance(theme.accent) > 0.55 ? RGB(16, 16, 16) : RGB(255, 255, 255);
    return theme;
}

void apply_window_theme(HWND hwnd, const Theme& theme)
{
    if (!hwnd)
        return;
    const DWORD dark = theme.dark ? 1u : 0u;
    /* 20 = DWMWA_USE_IMMERSIVE_DARK_MODE (Win10 1809+). */
    dwm_set(hwnd, 20, dark);
    /* 33 = DWMWA_WINDOW_CORNER_PREFERENCE (Win11); 2 = rounded corners. */
    dwm_set(hwnd, 33, 2);
    if (theme.high_contrast) {
        dwm_set(hwnd, 38, 1); // DWMSBT_NONE: no Mica under high contrast.
        dwm_set(hwnd, 34, static_cast<DWORD>(theme.border));
        dwm_set(hwnd, 35, static_cast<DWORD>(theme.bg));
        dwm_set(hwnd, 36, static_cast<DWORD>(theme.text));
        return;
    }
    /* 38 = DWMWA_SYSTEMBACKDROP_TYPE (Win11 22H2); 2 = Mica main window.
       Attribute 1029 is the 21H2 Mica switch and is harmlessly ignored on
       systems that do not know it. */
    dwm_set(hwnd, 38, 2);
    dwm_set(hwnd, 1029, 1);
    /* Keep the caption transparent so Mica shows through; colors stay at the
       DWM defaults (0xFFFFFFFF) and follow the system light/dark setting. */
    dwm_set(hwnd, 34, 0xFFFFFFFFu);
    dwm_set(hwnd, 35, 0xFFFFFFFFu);
    dwm_set(hwnd, 36, theme.dark ? static_cast<DWORD>(RGB(255, 255, 255)) : static_cast<DWORD>(RGB(0, 0, 0)));
}

COLORREF blend_color(COLORREF a, COLORREF b, double t)
{
    if (t < 0.0)
        t = 0.0;
    if (t > 1.0)
        t = 1.0;
    auto mix = [t](int x, int y) {
        return static_cast<int>(std::lround(x * (1.0 - t) + y * t));
    };
    return RGB(mix(GetRValue(a), GetRValue(b)),
               mix(GetGValue(a), GetGValue(b)),
               mix(GetBValue(a), GetBValue(b)));
}
