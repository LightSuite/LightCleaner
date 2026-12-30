#include "gfx.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>

namespace {

inline uint32_t pixel_value(COLORREF color)
{
    return (static_cast<uint32_t>(GetRValue(color)) << 16) |
           (static_cast<uint32_t>(GetGValue(color)) << 8) |
           static_cast<uint32_t>(GetBValue(color));
}

// Fluent ARGB tokens use a non-zero high byte. Legacy COLORREF/RGB values have
// a zero high byte and stay fully opaque (the alpha byte is effectively 255).
inline int color_alpha(COLORREF color)
{
    const int a = static_cast<int>((static_cast<uint32_t>(color) >> 24) & 0xFFu);
    return a == 0 ? 255 : a;
}

inline uint32_t blend_pixel(uint32_t dst, uint32_t src, int alpha)
{
    if (alpha >= 255)
        return src;
    if (alpha <= 0)
        return dst;
    const uint32_t inv = static_cast<uint32_t>(255 - alpha);
    const uint32_t a = static_cast<uint32_t>(alpha);
    const uint32_t r = (((src >> 16) & 0xFFu) * a + ((dst >> 16) & 0xFFu) * inv + 127u) / 255u;
    const uint32_t g = (((src >> 8) & 0xFFu) * a + ((dst >> 8) & 0xFFu) * inv + 127u) / 255u;
    const uint32_t b = ((src & 0xFFu) * a + (dst & 0xFFu) * inv + 127u) / 255u;
    return (r << 16) | (g << 8) | b;
}

void release_gdi(HDC& dc, HBITMAP& bitmap, HGDIOBJ& old_bitmap, uint32_t*& pixels,
                 IDWriteBitmapRenderTarget*& target)
{
    if (target) {
        text_release_render_target(target);
        target = nullptr;
    }
    if (dc) {
        if (old_bitmap)
            SelectObject(dc, old_bitmap);
        if (bitmap)
            DeleteObject(bitmap);
        DeleteDC(dc);
    }
    dc = nullptr;
    bitmap = nullptr;
    old_bitmap = nullptr;
    pixels = nullptr;
}

// Owns one GDI DIB surface and its DirectWrite render target. The thread-local
// cache keeps the common case alive across begin/end calls of the same size.
struct Surface {
    HDC dc = nullptr;
    HBITMAP bitmap = nullptr;
    HGDIOBJ old_bitmap = nullptr;
    uint32_t* pixels = nullptr;
    IDWriteBitmapRenderTarget* target = nullptr;
    int width = 0;
    int height = 0;

    void release()
    {
        release_gdi(dc, bitmap, old_bitmap, pixels, target);
        width = 0;
        height = 0;
    }

    bool create(HDC reference, int w, int h)
    {
        release();

        HDC new_dc = CreateCompatibleDC(reference);
        if (!new_dc)
            return false;

        BITMAPINFO info{};
        info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        info.bmiHeader.biWidth = w;
        info.bmiHeader.biHeight = -h;
        info.bmiHeader.biPlanes = 1;
        info.bmiHeader.biBitCount = 32;
        info.bmiHeader.biCompression = BI_RGB;

        void* bits = nullptr;
        HBITMAP new_bitmap = CreateDIBSection(reference, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
        if (!new_bitmap) {
            DeleteDC(new_dc);
            return false;
        }

        dc = new_dc;
        bitmap = new_bitmap;
        pixels = static_cast<uint32_t*>(bits);
        old_bitmap = SelectObject(dc, bitmap);
        target = text_create_render_target(dc, w, h);
        width = w;
        height = h;
        return true;
    }

    bool prepare(HDC reference, int w, int h)
    {
        // Grow-only surface: small dirty-rect repaints reuse the existing DIB
        // and DirectWrite render target instead of recreating them each paint.
        if (dc && width >= w && height >= h) {
            if (!target && pixels)
                target = text_create_render_target(dc, width, height);
            return true;
        }
        return create(reference, std::max(w, width), std::max(h, height));
    }
};

struct ThreadSurfaceCache {
    Surface surface;
    bool in_use = false;

    ~ThreadSurfaceCache() { surface.release(); }
};

ThreadSurfaceCache& thread_cache()
{
    thread_local ThreadSurfaceCache cache;
    return cache;
}

} // namespace

Canvas::~Canvas()
{
    cleanup();
}

void Canvas::release_thread_cache()
{
    ThreadSurfaceCache& cache = thread_cache();
    if (!cache.in_use)
        cache.surface.release();
}

void Canvas::cleanup()
{
    if (using_cache_) {
        thread_cache().in_use = false;
        using_cache_ = false;
    }
    if (owns_surface_) {
        release_gdi(dc_, bitmap_, old_bitmap_, pixels_, text_target_);
        owns_surface_ = false;
    }
    target_ = nullptr;
    dc_ = nullptr;
    bitmap_ = nullptr;
    old_bitmap_ = nullptr;
    pixels_ = nullptr;
    text_target_ = nullptr;
    w_ = 0;
    h_ = 0;
    stride_ = 0;
    ox_ = 0;
    oy_ = 0;
}

bool Canvas::begin(HDC target, int width, int height, COLORREF background, int dpi,
                   int origin_x, int origin_y)
{
    if (width <= 0 || height <= 0)
        return false;

    cleanup();
    target_ = target;
    w_ = width;
    h_ = height;
    ox_ = origin_x;
    oy_ = origin_y;
    dpi_ = dpi > 0 ? dpi : 96;
    has_clip_ = false;

    ThreadSurfaceCache& cache = thread_cache();
    if (!cache.in_use) {
        cache.in_use = true;
        using_cache_ = true;
        if (!cache.surface.prepare(target, width, height)) {
            cleanup();
            return false;
        }
        dc_ = cache.surface.dc;
        bitmap_ = cache.surface.bitmap;
        old_bitmap_ = cache.surface.old_bitmap;
        pixels_ = cache.surface.pixels;
        text_target_ = cache.surface.target;
        stride_ = cache.surface.width;
    } else {
        // Nested begin on the same thread: keep a private surface so the
        // outer Canvas's cached surface is not overwritten.
        Surface surface;
        if (!surface.prepare(target, width, height)) {
            cleanup();
            return false;
        }
        dc_ = surface.dc;
        bitmap_ = surface.bitmap;
        old_bitmap_ = surface.old_bitmap;
        pixels_ = surface.pixels;
        text_target_ = surface.target;
        stride_ = surface.width;
        surface.dc = nullptr;
        surface.bitmap = nullptr;
        surface.old_bitmap = nullptr;
        surface.pixels = nullptr;
        surface.target = nullptr;
        owns_surface_ = true;
    }

    const uint32_t value = pixel_value(background);
    for (int y = 0; y < height; ++y)
        std::fill_n(pixels_ + static_cast<size_t>(y) * static_cast<size_t>(stride_),
                    static_cast<size_t>(width), value);
    return true;
}

void Canvas::end(int x, int y)
{
    if (!dc_) {
        cleanup();
        return;
    }
    GdiFlush();
    BitBlt(target_, x, y, w_, h_, dc_, 0, 0, SRCCOPY);
    // Flush before the cached surface is reused by a later begin(): a queued
    // blit executing after the next frame's CPU writes composites stale and
    // fresh frames (doubled glyphs on hover repaint).
    GdiFlush();
    cleanup();
}

void Canvas::discard()
{
    cleanup();
}

void Canvas::set_clip(int l, int t, int r, int b)
{
    clip_ = RECT{ l - ox_, t - oy_, r - ox_, b - oy_ };
    has_clip_ = true;
}

void Canvas::clear_clip()
{
    has_clip_ = false;
}

void Canvas::fill_rect(int l, int t, int r, int b, COLORREF color)
{
    l -= ox_;
    t -= oy_;
    r -= ox_;
    b -= oy_;
    if (has_clip_) {
        l = std::max(l, static_cast<int>(clip_.left));
        t = std::max(t, static_cast<int>(clip_.top));
        r = std::min(r, static_cast<int>(clip_.right));
        b = std::min(b, static_cast<int>(clip_.bottom));
    }
    l = std::max(l, 0);
    t = std::max(t, 0);
    r = std::min(r, w_);
    b = std::min(b, h_);
    if (r <= l || b <= t || !pixels_)
        return;

    GdiFlush(); // pending GDI ops must complete before direct bit writes
    const uint32_t value = pixel_value(color);
    const int alpha = color_alpha(color);
    for (int y = t; y < b; ++y) {
        uint32_t* row = pixels_ + static_cast<size_t>(y) * static_cast<size_t>(stride_);
        if (alpha >= 255) {
            for (int x = l; x < r; ++x)
                row[x] = value;
        } else {
            for (int x = l; x < r; ++x)
                row[x] = blend_pixel(row[x], value, alpha);
        }
    }
}

void Canvas::round_fill(int l, int t, int r, int b, int radius, COLORREF color)
{
    l -= ox_;
    t -= oy_;
    r -= ox_;
    b -= oy_;
    if (r <= l || b <= t || !pixels_)
        return;
    if (radius < 0)
        radius = 0;
    radius = std::min(radius, std::min((r - l) / 2, (b - t) / 2));
    if (radius == 0) {
        fill_rect(l, t, r, b, color);
        return;
    }

    GdiFlush(); // pending GDI ops must complete before direct bit writes
    const int cr = GetRValue(color);
    const int cg = GetGValue(color);
    const int cb = GetBValue(color);

    int y0 = std::max(t, 0);
    int y1 = std::min(b, h_);
    int x0 = std::max(l, 0);
    int x1 = std::min(r, w_);
    if (has_clip_) {
        y0 = std::max(y0, static_cast<int>(clip_.top));
        y1 = std::min(y1, static_cast<int>(clip_.bottom));
        x0 = std::max(x0, static_cast<int>(clip_.left));
        x1 = std::min(x1, static_cast<int>(clip_.right));
    }
    if (x1 <= x0 || y1 <= y0)
        return; // rect fully outside the surface (e.g. left of the origin)

    const uint32_t solid = (static_cast<uint32_t>(cr) << 16) | (static_cast<uint32_t>(cg) << 8) |
                           static_cast<uint32_t>(cb);
    const int alpha = color_alpha(color);
    for (int y = y0; y < y1; ++y) {
        const int cy = y < t + radius ? t + radius : (y >= b - radius ? b - radius : -1);
        uint32_t* row = pixels_ + static_cast<size_t>(y) * static_cast<size_t>(stride_);
        if (cy < 0) {
            // Middle band: fully covered row.
            if (alpha >= 255) {
                std::fill_n(row + x0, static_cast<size_t>(x1 - x0), solid);
            } else {
                for (int x = x0; x < x1; ++x)
                    row[x] = blend_pixel(row[x], solid, alpha);
            }
            continue;
        }
        for (int x = x0; x < x1; ++x) {
            const int cx = x < l + radius ? l + radius : (x >= r - radius ? r - radius : -1);
            int cover = 16;
            if (cx >= 0 && cy >= 0) {
                cover = 0;
                for (int i = 0; i < 4; ++i) {
                    for (int j = 0; j < 4; ++j) {
                        const double dx = x + (i + 0.5) / 4.0 - cx;
                        const double dy = y + (j + 0.5) / 4.0 - cy;
                        if (dx * dx + dy * dy <= static_cast<double>(radius) * radius)
                            ++cover;
                    }
                }
            }
            if (cover == 0)
                continue;
            const int a = cover == 16 ? alpha : (alpha * cover + 8) / 16;
            row[x] = blend_pixel(row[x], solid, a);
        }
    }
}

void Canvas::boxed(int l, int t, int r, int b, int radius, COLORREF fill, COLORREF edge)
{
    ring(l, t, r, b, radius, 1, edge, fill);
}

void Canvas::fill_circle(int cx, int cy, int radius, COLORREF color)
{
    if (radius <= 0)
        return;
    round_fill(cx - radius, cy - radius, cx + radius, cy + radius, radius, color);
}

void Canvas::ring(int l, int t, int r, int b, int radius, int thickness, COLORREF edge,
                  COLORREF fill)
{
    if (r <= l || b <= t)
        return;
    if (thickness < 1)
        thickness = 1;
    round_fill(l, t, r, b, radius, edge);
    const int inner_radius = radius > thickness ? radius - thickness : 0;
    round_fill(l + thickness, t + thickness, r - thickness, b - thickness, inner_radius, fill);
}

void Canvas::text(const UiFont& font, const std::wstring& value, RECT rect, UINT format,
                  COLORREF color)
{
    if (!dc_ || !pixels_ || !text_target_)
        return;
    if (rect.right <= ox_ || rect.left >= ox_ + w_ || rect.bottom <= oy_ ||
        rect.top >= oy_ + h_)
        return;
    rect.left -= ox_;
    rect.top -= oy_;
    rect.right -= ox_;
    rect.bottom -= oy_;
    if (has_clip_ &&
        (rect.right <= clip_.left || rect.left >= clip_.right || rect.bottom <= clip_.top ||
         rect.top >= clip_.bottom))
        return;
    text_draw(text_target_, dc_, w_, h_, font, value, rect,
              format | DT_VCENTER | DT_SINGLELINE, color, has_clip_ ? &clip_ : nullptr);
}

SIZE Canvas::text_size(const UiFont& font, const std::wstring& value)
{
    return text_measure(font, value);
}
