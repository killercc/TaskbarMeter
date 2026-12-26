#include "display.h"
#include "surface.h"
#include <process.h>

namespace meter {
namespace {
constexpr UINT checkOrder = WM_APP + 3;
struct Panel;
thread_local Panel* active = nullptr;
void CALLBACK onOrder(HWINEVENTHOOK, DWORD, HWND, LONG, LONG, DWORD, DWORD);

struct Panel {
    HWND controller = nullptr;
    HWND window = nullptr;
    HWND bar = nullptr;
    Surface surface;
    bool embedded = true;
    bool orderPending = false;
    HWINEVENTHOOK orderHook = nullptr;

    void close() {
        if (orderHook) UnhookWinEvent(orderHook);
        orderHook = nullptr;
        orderPending = false;
        const HWND old = window;
        window = nullptr; // Intentional removal must not trigger a reattach.
        if (old) DestroyWindow(old);
        bar = nullptr;
    }

    // Only used for an explicitly selected legacy overlay. The child path
    // never installs this hook or changes the desktop's topmost window list.
    void restoreOverlayOrder() const {
        if (embedded || !window || !bar) return;
        HWND w = GetTopWindow(nullptr);
        for (int i = 0; w && i < 128; ++i, w = GetWindow(w, GW_HWNDNEXT)) {
            if (w == window) return;
            if (w != bar) continue;
            SetWindowPos(window, HWND_TOPMOST, 0,0,0,0,
                SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
            return;
        }
    }

    static LRESULT CALLBACK proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
        switch (msg) {
        case WM_NCHITTEST: return HTTRANSPARENT;
        case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
        case checkOrder:
            if (active && active->window == hwnd) {
                active->orderPending = false;
                active->restoreOverlayOrder();
            }
            return 0;
        case WM_DPICHANGED:
        case WM_DPICHANGED_AFTERPARENT:
            if (active) PostMessageW(active->controller, refresh, 0, 0);
            break;
        case WM_NCDESTROY:
            if (active && active->window == hwnd) {
                active->window = nullptr;
                PostMessageW(active->controller, refresh, 0, 0);
            }
            break;
        }
        return DefWindowProcW(hwnd, msg, wp, lp);
    }

    bool create(const Frame& frame, POINT pos) {
        bar = frame.taskbar;
        embedded = frame.embedded;
        constexpr DWORD base = WS_EX_NOACTIVATE | WS_EX_LAYERED | WS_EX_TRANSPARENT;
        const DWORD extra = embedded ? WS_EX_NOPARENTNOTIFY : (WS_EX_TOOLWINDOW | WS_EX_TOPMOST);
        // Create a child directly, avoiding any cross-process SetParent conversion.
        window = CreateWindowExW(base | extra, panelClass, L"TaskbarMeter",
            embedded ? WS_CHILD : WS_POPUP, pos.x, pos.y, frame.box.width, frame.box.height,
            embedded ? bar : nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
        if (!window) return false;
        if (embedded) {
            return GetParent(window) == bar && GetDpiForWindow(window) == GetDpiForWindow(bar);
        }
        orderHook = SetWinEventHook(EVENT_OBJECT_REORDER, EVENT_OBJECT_REORDER, nullptr,
            onOrder, 0,0, WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
        return true;
    }

    void apply(const Frame& frame) {
        if (!frame.box || !frame.taskbar || !IsWindow(frame.taskbar)) {
            close();
            return;
        }
        if (window && (!IsWindow(window) || frame.taskbar != bar || embedded != frame.embedded ||
            (embedded && GetParent(window) != bar))) close();

        POINT pos{frame.box.x,frame.box.y};
        if (frame.embedded && !ScreenToClient(frame.taskbar, &pos)) { close(); return; }
        if (!window) {
            close();
            if (!create(frame, pos)) { close(); return; }
        }
        RECT r{};
        const bool show = !IsWindowVisible(window);
        const bool moved = show || !GetWindowRect(window, &r) ||
            r.left != frame.box.x || r.top != frame.box.y ||
            r.right - r.left != frame.box.width || r.bottom - r.top != frame.box.height;
        if (!surface.draw(frame.box, frame.light, frame.reading) ||
            ((moved || surface.dirty()) && !surface.present(window, pos.x, pos.y))) {
            close();
            return;
        }
        if (show) {
            // HWND_TOP is relative to siblings under the taskbar, once at creation.
            if (!SetWindowPos(window, embedded ? HWND_TOP : HWND_TOPMOST, 0,0,0,0,
                    SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_SHOWWINDOW))
                close();
        } else if (!embedded) {
            restoreOverlayOrder();
        }
    }
};

void CALLBACK onOrder(HWINEVENTHOOK, DWORD, HWND hwnd, LONG object, LONG, DWORD, DWORD) {
    if (!active || active->embedded || !active->window || active->orderPending ||
        hwnd != GetDesktopWindow() || (object != OBJID_CLIENT && object != OBJID_WINDOW)) return;
    active->orderPending = PostMessageW(active->window, checkOrder, 0, 0) != FALSE;
}
} // namespace

bool Display::start(HWND control) {
    controller = control;
    WNDCLASSW wc{};
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpfnWndProc = Panel::proc;
    wc.lpszClassName = panelClass;
    if (!RegisterClassW(&wc)) return false;
    wake = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (!wake) return false;
    thread = reinterpret_cast<HANDLE>(_beginthreadex(nullptr, 0, run, this, 0, nullptr));
    if (!thread) { CloseHandle(wake); wake = nullptr; return false; }
    return true;
}

void Display::publish(const Frame& frame) {
    AcquireSRWLockExclusive(&lock);
    latest = frame;
    ReleaseSRWLockExclusive(&lock);
    SetEvent(wake);
}

unsigned __stdcall Display::run(void* self) {
    static_cast<Display*>(self)->loop();
    return 0;
}

void Display::loop() {
    Panel panel;
    panel.controller = controller;
    active = &panel;
    for (;;) {
        const auto result = MsgWaitForMultipleObjectsEx(1, &wake, INFINITE, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
        if (result == WAIT_OBJECT_0) {
            AcquireSRWLockShared(&lock);
            const bool done = quitting;
            const Frame frame = latest;
            ReleaseSRWLockShared(&lock);
            if (done) break;
            panel.apply(frame);
        } else if (result != WAIT_OBJECT_0 + 1) {
            break;
        }
        MSG msg{};
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    panel.close();
    active = nullptr;
}

void Display::stop() {
    if (!thread) return;
    AcquireSRWLockExclusive(&lock);
    quitting = true;
    ReleaseSRWLockExclusive(&lock);
    SetEvent(wake);
    WaitForSingleObject(thread, INFINITE);
    CloseHandle(thread);
    CloseHandle(wake);
    thread = wake = nullptr;
}
} // namespace meter
