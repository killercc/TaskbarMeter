#pragma once
#include <windows.h>
#include <shellapi.h>
#include "startup.h"

namespace meter {
constexpr UINT trayCallback = WM_APP + 4;
constexpr UINT trayId = 1;
constexpr UINT_PTR trayRetry = 2;
enum TrayCommand : UINT {
    pauseMonitor = 101, resumeMonitor, reloadOptions, exitProgram,
    enableStartup, disableStartup, startupProblem, adjustPosition
};

HMENU makeTrayMenu(bool paused, const StartupEntry& startup);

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
    void changeStartup(UINT action) const;
};
} // namespace meter
