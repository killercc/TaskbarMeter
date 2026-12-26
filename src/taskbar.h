#pragma once
#include "core.h"
#include <windows.h>

namespace meter {
struct PositionRange {
    int low = 0, high = -1, dpi = 96;
    explicit operator bool() const { return low <= high; }
    int resolve(int setting) const {
        return std::clamp(setting == autoLeftDip ? edgeGap : setting, low, high);
    }
};

struct Taskbar {
    HWND handle = nullptr;
    RECT bounds{};
    int start = 0, dpi = 96;
    Layout place(int margin, bool gpu, bool disk = true) const {
        return fit(bounds.left, bounds.top, bounds.bottom - bounds.top, start, dpi, margin, gpu, disk);
    }
    PositionRange positions(bool widgets, bool gpu, bool disk = true) const {
        const int low = widgets ? widgetsGap : 0;
        const auto box = place(low, gpu, disk);
        if (!box) return {};
        // Keep the whole panel visible, including when the icon group expands.
        // Invert px() with its half-up rounding at fractional display scales.
        const int room = start - bounds.left - px(edgeGap, dpi) - box.width;
        return {low, std::min(maxLeftDip, (room * 96 + 47) / dpi), dpi};
    }
};

Taskbar primaryBar();
bool isFullscreen(HWND foreground, HMONITOR monitor);
bool lightTheme();
bool widgetsEnabled();
} // namespace meter
