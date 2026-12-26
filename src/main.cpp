#include "sensors.h"
#include "display.h"
#include "taskbar.h"
#include "tray.h"
#include "position.h"
#include <wtsapi32.h>

namespace {
using namespace meter;
constexpr UINT_PTR timerId = 1;
HWND controller = nullptr;

struct Options {
    int interval = 2000;
    Position position;
    bool gpu = true;
    bool disk = true;
    bool embedded = true;

    void read() {
        wchar_t path[MAX_PATH]{};
        const auto n = GetModuleFileNameW(nullptr, path, ARRAYSIZE(path));
        if (!n || n >= ARRAYSIZE(path)) return;
        wchar_t* ext = wcsrchr(path, L'.');
        if (!ext || wcslen(ext) < 4) return;
        wcscpy_s(ext, 5, L".ini");
        const auto setting = [&](const wchar_t* key, int fallback) {
            return static_cast<int>(GetPrivateProfileIntW(L"Meter", key, fallback, path));
        };
        interval = std::clamp(setting(L"IntervalMs", 2000), 1000, 10000);
        position.load(path);
        gpu = setting(L"GPU", 1) != 0;
        disk = setting(L"Disk", 1) != 0;
        wchar_t mode[32]{};
        GetPrivateProfileStringW(L"Meter", L"Host", L"Child", mode, ARRAYSIZE(mode), path);
        embedded = _wcsicmp(mode, L"Overlay") != 0;
    }
};

struct App {
    Options options;
    Display display;
    Tray tray;
    Sensors sensors;
    Gpu graphics;
    bool light = false, locked = false, off = false, suspended = false;
    bool visible = false, failedGpu = false;
    bool userPaused = false;
    bool widgets = true;
    UINT taskbarCreated = 0;
    UINT armedMs = 0;
    U64 nextSample = 0, nextGpu = 0;
    HPOWERNOTIFY displayNotify = nullptr;
    HWINEVENTHOOK focusHook = nullptr;
    Reading last{};

    void schedule(UINT ms) {
        if (ms == armedMs) return;
        if (armedMs) KillTimer(controller, timerId);
        armedMs = 0;
        if (ms && SetCoalescableTimer(controller, timerId, ms, nullptr, 120)) armedMs = ms;
    }

    void pause(bool sleep) {
        options.position.setRange({});
        if (visible) {
            display.publish({});
            visible = false;
        }
        sensors.reset();
        graphics.reset();
        nextSample = 0;
        // Keep only a low-frequency geometry check while the bar is unavailable.
        schedule(sleep ? 0 : 2000);
    }

    void configure() {
        options.read();
        widgets = widgetsEnabled();
        light = lightTheme();
        if (!options.gpu) graphics.close();
        nextGpu = nextSample = 0;
        failedGpu = false;
    }

    void setPaused(bool paused) {
        if (userPaused == paused) return;
        userPaused = paused;
        if (paused) graphics.close();
        failedGpu = false;
        nextGpu = 0;
        update(true);
        tray.show(controller, userPaused);
    }

    void update(bool event) {
        if (userPaused || locked || off || suspended) { pause(true); return; }
        const auto bar = primaryBar();
        if (!bar.handle || isFullscreen(GetForegroundWindow(),
                MonitorFromWindow(bar.handle, MONITOR_DEFAULTTONEAREST))) {
            pause(false);
            return;
        }
        const auto now = GetTickCount64();
        // Some Explorer builds don't broadcast a settings change for Widgets.
        // Recheck on the existing sampling tick, never on each slider movement.
        if (!event || !visible) widgets = widgetsEnabled();
        PositionRange bounds;
        const auto place = [&](bool gpu) {
            bounds = bar.positions(widgets, gpu, options.disk);
            return bounds ? bar.place(bounds.resolve(options.position.value()), gpu, options.disk) : Layout{};
        };
        Layout box = place(options.gpu);
        if (!box) { pause(false); return; }
        if (!box.gpu) graphics.reset();
        if (box.gpu && !graphics.available() && now >= nextGpu) {
            if (!graphics.open()) nextGpu = now + 300000;
            nextSample = 0;
        }
        if (box.gpu && !graphics.available()) box = place(false);

        LASTINPUTINFO input{sizeof(input), 0};
        const bool idle = GetLastInputInfo(&input) &&
            static_cast<DWORD>(now) - input.dwTime >= 60000;
        const int interval = idle ? std::max(options.interval, 5000) : options.interval;
        // Foreground changes need not trigger a fresh sensor read.
        if (!event || !visible || now >= nextSample) {
            last = sensors.read(now);
            if (box.gpu && !graphics.sample(last, now)) {
                if (failedGpu) {
                    graphics.close();
                    nextGpu = now + 60000;
                    box = place(false);
                }
                failedGpu = true;
            } else {
                failedGpu = false;
            }
            nextSample = now + interval;
        }

        if (box.disk) last.disk = sensors.driveC(now);
        options.position.setRange(bounds);
        display.publish({bar.handle, box, last, light, options.embedded});
        visible = true;
        schedule(static_cast<UINT>(interval));
    }
} app;

void CALLBACK foregroundChange(HWINEVENTHOOK, DWORD, HWND, LONG, LONG, DWORD, DWORD) {
    if (controller && !app.userPaused && !app.locked && !app.off && !app.suspended)
        PostMessageW(controller, refresh, 0, 0);
}

LRESULT CALLBACK windowProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (app.taskbarCreated && msg == app.taskbarCreated) {
        app.tray.show(hwnd, app.userPaused);
        PostMessageW(hwnd, refresh, 0, 0);
        return 0;
    }
    switch (msg) {
    case trayCallback:
        app.tray.handle(wp, lp, app.userPaused);
        return 0;
    case WM_COMMAND:
        switch (LOWORD(wp)) {
        case pauseMonitor: app.setPaused(true); break;
        case resumeMonitor: app.setPaused(false); break;
        case enableStartup:
        case disableStartup:
        case startupProblem: app.tray.changeStartup(LOWORD(wp)); break;
        case adjustPosition:
            if (!app.userPaused) {
                app.update(true);
                app.options.position.show(hwnd);
            }
            break;
        case reloadOptions: PostMessageW(hwnd, reload, 0, 0); break;
        case exitProgram: PostMessageW(hwnd, WM_CLOSE, 0, 0); break;
        }
        return 0;
    case WM_TIMER:
        if (wp == timerId) app.update(false);
        if (wp == trayRetry) app.tray.show(hwnd, app.userPaused);
        return 0;
    case WM_SETTINGCHANGE:
        app.widgets = widgetsEnabled();
        [[fallthrough]];
    case WM_THEMECHANGED:
        app.light = lightTheme();
        [[fallthrough]];
    case WM_DISPLAYCHANGE:
        if (msg == WM_DISPLAYCHANGE) {
            app.graphics.close();
            app.nextGpu = 0;
        }
        [[fallthrough]];
    case WM_DPICHANGED:
        if (msg == WM_DPICHANGED) app.tray.show(hwnd, app.userPaused);
        PostMessageW(hwnd, refresh, 0, 0);
        return 0;
    case reload:
        app.configure();
        [[fallthrough]];
    case refresh:
        app.update(true);
        return 0;
    case WM_WTSSESSION_CHANGE:
        if (wp == WTS_SESSION_LOCK || wp == WTS_SESSION_UNLOCK) {
            app.locked = wp == WTS_SESSION_LOCK;
            app.update(true);
        }
        return 0;
    case WM_POWERBROADCAST:
        if (wp == PBT_POWERSETTINGCHANGE && lp) {
            auto* s = reinterpret_cast<POWERBROADCAST_SETTING*>(lp);
            if (s->PowerSetting == GUID_SESSION_DISPLAY_STATUS && s->DataLength == sizeof(DWORD))
                app.off = s->Data[0] == 0;
        } else if (wp == PBT_APMSUSPEND) {
            app.suspended = true;
        } else if (wp == PBT_APMRESUMEAUTOMATIC || wp == PBT_APMRESUMESUSPEND) {
            app.suspended = false;
            app.nextGpu = 0;
        }
        PostMessageW(hwnd, refresh, 0, 0);
        return TRUE;
    case WM_DESTROY:
        app.tray.remove();
        app.schedule(0);
        if (app.focusHook) UnhookWinEvent(app.focusHook);
        if (app.displayNotify) UnregisterPowerSettingNotification(app.displayNotify);
        WTSUnRegisterSessionNotification(hwnd);
        PostQuitMessage(0);
        return 0;
    default: return DefWindowProcW(hwnd, msg, wp, lp);
    }
}
} // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR args, int) {
    // Windows only exposes a hard limit for the entire resident working set.
    // Leave some headroom below the 1 MB private working set target.
    if (!SetProcessWorkingSetSizeEx(GetCurrentProcess(), 64 * 1024, 960 * 1024,
            QUOTA_LIMITS_HARDWS_MIN_DISABLE | QUOTA_LIMITS_HARDWS_MAX_ENABLE))
        return static_cast<int>(GetLastError());
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    const bool stop = !_wcsicmp(args, L"/exit");
    const bool show = !_wcsicmp(args, L"/show");
    const bool read = !_wcsicmp(args, L"/reload");
    if (*args && !stop && !show && !read) return 2;
    if (HWND other = FindWindowW(controlClass, nullptr)) {
        if (!show) PostMessageW(other, read ? reload : WM_CLOSE, 0, 0);
        return 0;
    }
    if (stop || read) return 0;
    HANDLE mutex = CreateMutexW(nullptr, FALSE, L"Local\\TaskbarMeter.11.43DA382C");
    if (!mutex || GetLastError() == ERROR_ALREADY_EXISTS) {
        if (mutex) CloseHandle(mutex);
        return 0;
    }
    WNDCLASSW wc{};
    wc.hInstance = instance;
    wc.lpfnWndProc = windowProc;
    wc.lpszClassName = controlClass;
    if (!RegisterClassW(&wc)) return 1;
    constexpr DWORD styles = WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE;
    controller = CreateWindowExW(styles, controlClass, L"TaskbarMeter", WS_POPUP,
        0, 0, 1, 1, nullptr, nullptr, instance, nullptr);
    if (!controller || !app.display.start(controller)) return 1;
    SetPriorityClass(GetCurrentProcess(), BELOW_NORMAL_PRIORITY_CLASS);
    app.taskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");
    app.displayNotify = RegisterPowerSettingNotification(controller, &GUID_SESSION_DISPLAY_STATUS,
                                                         DEVICE_NOTIFY_WINDOW_HANDLE);
    WTSRegisterSessionNotification(controller, NOTIFY_FOR_THIS_SESSION);
    app.focusHook = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND,
        nullptr, foregroundChange, 0, 0, WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
    app.configure();
    app.tray.show(controller, app.userPaused);
    app.update(false);
    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (HWND dialog = app.options.position.window(); dialog && IsDialogMessageW(dialog, &msg)) continue;
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    app.display.stop();
    CloseHandle(mutex);
    return 0;
}
