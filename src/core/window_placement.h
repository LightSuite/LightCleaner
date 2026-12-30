#pragma once

#include <algorithm>

// Pure window-placement clamping shared by MainWindow restore logic and tests.
// All values are physical pixels (outer window rect + work area). The rect is
// resized to the work area when needed and then moved fully inside it so a
// saved position on a disconnected monitor never leaves the window off-screen.
inline void window_placement_clamp(int& x, int& y, int& w, int& h, int work_left, int work_top,
                                   int work_right, int work_bottom, int min_w, int min_h,
                                   int default_w, int default_h)
{
    const int work_w = std::max(1, work_right - work_left);
    const int work_h = std::max(1, work_bottom - work_top);
    if (w <= 0 || h <= 0) {
        w = default_w > 0 ? default_w : work_w;
        h = default_h > 0 ? default_h : work_h;
    }
    const int lo_w = std::min(std::max(1, min_w), work_w);
    const int lo_h = std::min(std::max(1, min_h), work_h);
    w = std::clamp(w, lo_w, work_w);
    h = std::clamp(h, lo_h, work_h);
    x = std::clamp(x, work_left, std::max(work_left, work_right - w));
    y = std::clamp(y, work_top, std::max(work_top, work_bottom - h));
}
