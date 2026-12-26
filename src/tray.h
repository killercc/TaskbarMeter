#pragma once
#include <windows.h>
#include <shellapi.h>

namespace meter {
constexpr UINT trayCallback = WM_APP + 4;
constexpr UINT trayId = 1;
constexpr UINT_PTR trayRetry = 2;
enum TrayCommand : UINT {
    pauseMonitor = 101, resumeMonitor, reloadOptions, exitProgram
};

HMENU makeTrayMenu(bool paused);

class Tray {
    HWND owner = nullptr;
    bool added = false;
    bool version4 = false;
    bool menuOpen = false;
    NOTIFYICONDATAW identity() const;
public:
    void show(HWND hwnd, bool paused);
    void remove();
    void handle(WPARAM wp, LPARAM lp, bool paused);
};
} // namespace meter
