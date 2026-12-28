#include "taskbar.h"

namespace meter {
Taskbar primaryBar() {
    Taskbar bar;
    bar.handle = FindWindowW(L"Shell_TrayWnd", nullptr);
    if (!bar.handle || !IsWindowVisible(bar.handle) ||
        !GetWindowRect(bar.handle, &bar.bounds)) return {};
    const RECT& r = bar.bounds;
    MONITORINFO info{};
    info.cbSize = sizeof(info);
    auto monitor = MonitorFromWindow(bar.handle, MONITOR_DEFAULTTONEAREST);
    if (!GetMonitorInfoW(monitor, &info) || r.bottom > info.rcMonitor.bottom ||
        r.top < info.rcMonitor.top || r.right - r.left < r.bottom - r.top)
        return {}; // Auto-hidden or vertical.
    bar.dpi = static_cast<int>(GetDpiForWindow(bar.handle));
    // Windows 11 keeps a non-visible Start HWND with physical button coordinates.
    // The ReBar also follows the centered button group on current builds.
    bar.start = r.right;
    bool found = false;
    for (const auto cls : {L"Start", L"ReBarWindow32"}) {
        HWND child = FindWindowExW(bar.handle, nullptr, cls, nullptr);
        RECT b{};
        if (child && GetWindowRect(child, &b) && b.right > b.left &&
            b.left >= r.left && b.left < r.right && b.bottom > r.top && b.top < r.bottom) {
            bar.start = std::min(bar.start, static_cast<int>(b.left));
            found = true;
        }
    }
    if (!found) return {}; // Never guess a safe space on unsupported shells.
    return bar;
}

bool isFullscreen(HWND fg, HWND taskbar) {
    if (!fg || fg == taskbar || IsIconic(fg) || !IsWindowVisible(fg)) return false;
    const auto monitor = MonitorFromWindow(taskbar, MONITOR_DEFAULTTONEAREST);
    if (MonitorFromWindow(fg, MONITOR_DEFAULTTONULL) != monitor) return false;
    MONITORINFO info{};
    info.cbSize = sizeof(info);
    RECT r{};
    if (!GetMonitorInfoW(monitor, &info) || !GetWindowRect(fg, &r)) return false;
    const RECT& s = info.rcMonitor;
    if (r.left > s.left || r.top > s.top || r.right < s.right || r.bottom < s.bottom)
        return false;
    wchar_t cls[128]{};
    GetClassNameW(fg, cls, ARRAYSIZE(cls));
    // Win11 group thumbnails take focus through a monitor-sized XAML host.
    // Only exclude Explorer's host, so real fullscreen apps still pause sampling.
    if (!wcscmp(cls, L"XamlExplorerHostIslandWindow")) {
        DWORD shellPid = 0, foregroundPid = 0;
        GetWindowThreadProcessId(taskbar, &shellPid);
        GetWindowThreadProcessId(fg, &foregroundPid);
        if (shellPid && foregroundPid == shellPid) return false;
    }
    return wcscmp(cls, L"Progman") && wcscmp(cls, L"WorkerW") &&
           wcscmp(cls, L"Shell_TrayWnd");
}

bool widgetsEnabled() {
    DWORD enabled = 1, size = sizeof(enabled);
    const auto result = RegGetValueW(HKEY_CURRENT_USER,
        L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Advanced",
        L"TaskbarDa", RRF_RT_REG_DWORD, nullptr, &enabled, &size);
    // A missing value is the Windows default. Leave room for Widgets.
    return result != ERROR_SUCCESS || enabled != 0;
}

bool lightTheme() {
    DWORD light = 0;
    DWORD size = sizeof(light);
    RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
        L"SystemUsesLightTheme", RRF_RT_REG_DWORD, nullptr, &light, &size);
    return light != 0;
}
} // namespace meter
