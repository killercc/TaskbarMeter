#pragma once
#include "core.h"
#include <windows.h>

namespace meter {
struct Taskbar {
    HWND handle = nullptr;
    RECT bounds{};
    int start = 0, dpi = 96;
    Layout place(int margin, bool gpu) const {
        return fit(bounds.left, bounds.top, bounds.bottom - bounds.top, start, dpi, margin, gpu);
    }
};

Taskbar primaryBar();
bool isFullscreen(HWND foreground, HMONITOR monitor);
bool lightTheme();
} // namespace meter
