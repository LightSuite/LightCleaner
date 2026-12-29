#pragma once

// Resolution-aware UI scaling shared by the main window. The layout is
// authored in logical pixels at 96 DPI; resolve_ui_dpi converts the real
// monitor DPI and work area into the effective UI DPI so the window keeps its
// designed share of the screen on 720p notebooks, 1080p, 1440p and 4K instead
// of shrinking to a tiny box on high-resolution monitors at 100%.
int resolve_ui_dpi(int monitor_dpi, int work_width, int work_height,
                   int logical_width, int logical_height);
