#pragma once
#include "core.h"
#include <windows.h>

namespace meter {
inline constexpr wchar_t controlClass[] = L"TaskbarMeter.Win32.11.43DA382C";
inline constexpr wchar_t panelClass[] = L"TaskbarMeter.Panel.43DA382C";
inline constexpr UINT refresh = WM_APP + 1;
inline constexpr UINT reload = WM_APP + 2;

struct Frame {
    HWND taskbar = nullptr;
    Layout box{};
    Reading reading{};
    bool light = false;
    bool embedded = true;
};

// The panel's message queue can be attached to Explorer's input queue. Only
// this thread touches the panel. Keep sensor work on the controller thread.
class Display {
    HWND controller = nullptr;
    HANDLE thread = nullptr, wake = nullptr;
    SRWLOCK lock = SRWLOCK_INIT;
    Frame latest{};
    bool quitting = false;
    static unsigned __stdcall run(void* self);
    void loop();
public:
    Display() = default;
    Display(const Display&) = delete;
    Display& operator=(const Display&) = delete;
    bool start(HWND control);
    void publish(const Frame& frame);
    void stop();
};
} // namespace meter
