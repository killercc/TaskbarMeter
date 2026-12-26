#include "tray.h"
#include <windowsx.h>
#include <algorithm>

namespace meter {
namespace {
// Draw only on startup, DPI changes or a pause/resume. No icon animation.
HICON statusIcon(int size, bool paused) {
    BITMAPINFO info{};
    auto& h = info.bmiHeader;
    h.biSize = sizeof(h);
    h.biWidth = size;
    h.biHeight = -size;
    h.biPlanes = 1;
    h.biBitCount = 32;
    DWORD* pixels = nullptr;
    HBITMAP color = CreateDIBSection(nullptr, &info, DIB_RGB_COLORS,
        reinterpret_cast<void**>(&pixels), nullptr, 0);
    if (!color) return nullptr;

    // Four-by-four subpixel coverage gives smooth corners at small tray sizes.
    for (int y = 0; y < size; ++y) for (int x = 0; x < size; ++x) {
        unsigned a = 0, r = 0, g = 0, b = 0;
        for (int i = 0; i < 16; ++i) {
            const int u = ((x * 8 + 2 * (i % 4) + 1) * 8) / size;
            const int v = ((y * 8 + 2 * (i / 4) + 1) * 8) / size;
            const int dx = std::max({0, 16 - u, u - 47});
            const int dy = std::max({0, 16 - v, v - 47});
            if (dx * dx + dy * dy > 14 * 14) continue;
            const bool ink = paused
                ? (v >= 16 && v < 48 && ((u >= 18 && u < 28) || (u >= 36 && u < 46)))
                : (v < 48 && ((u >= 14 && u < 22 && v >= 32) ||
                              (u >= 28 && u < 36 && v >= 16) ||
                              (u >= 42 && u < 50 && v >= 24)));
            a += 255;
            r += ink ? 9 : paused ? 255 : 80;
            g += ink ? 33 : paused ? 193 : 228 - v / 2;
            b += ink ? 52 : paused ? 80 : 226 + v / 3;
        }
        pixels[y * size + x] = ((a / 16) << 24) | ((r / 16) << 16) | ((g / 16) << 8) | (b / 16);
    }
    const BYTE empty[64 * 64 / 8]{};
    HBITMAP mask = CreateBitmap(size, size, 1, 1, empty);
    ICONINFO icon{TRUE, 0, 0, mask, color};
    HICON result = mask ? CreateIconIndirect(&icon) : nullptr;
    if (mask) DeleteObject(mask);
    DeleteObject(color);
    return result;
}
} // namespace

HMENU makeTrayMenu(bool paused, const StartupEntry& startup) {
    HMENU menu = CreatePopupMenu();
    if (!menu) return nullptr;
    bool enabled = false;
    const bool available = startup.read(enabled) == ERROR_SUCCESS;
    const UINT action = !available ? startupProblem : enabled ? disableStartup : enableStartup;
    const auto label = !available ? L"自启设置不可用(&A)…" : enabled ? L"关闭自启(&A)" : L"开启自启(&A)";
    if (!AppendMenuW(menu, MF_STRING, paused ? resumeMonitor : pauseMonitor,
                     paused ? L"恢复监控(&R)" : L"暂停监控(&P)") ||
        !AppendMenuW(menu, MF_STRING, action, label) ||
        !AppendMenuW(menu, MF_STRING | (paused ? MF_GRAYED : 0), adjustPosition, L"调整位置(&M)…") ||
        !AppendMenuW(menu, MF_STRING, reloadOptions, L"重新加载配置(&L)") ||
        !AppendMenuW(menu, MF_SEPARATOR, 0, nullptr) ||
        !AppendMenuW(menu, MF_STRING, exitProgram, L"退出 TaskbarMeter(&X)")) {
        DestroyMenu(menu);
        return nullptr;
    }
    return menu;
}

void Tray::changeStartup(UINT action) const {
    bool enabled = false;
    const StartupEntry entry;
    const LSTATUS status = action == startupProblem ? entry.read(enabled)
                                                    : entry.set(action == enableStartup);
    if (status == ERROR_SUCCESS) return;
    wchar_t message[256]{};
    if (status == ERROR_ALREADY_EXISTS) {
        wcscpy_s(message, L"已有其他命令使用 TaskbarMeter 自启项，已保留原设置。请检查是否有其他版本开启了自启。");
    } else if (status == ERROR_FILENAME_EXCED_RANGE) {
        wcscpy_s(message, L"程序路径过长，无法设置自启。请将程序移至路径较短的文件夹。");
    } else {
        swprintf_s(message, L"无法更改当前用户的登录自启设置（Windows 错误 %ld）。", status);
    }
    MessageBoxW(owner, message, L"TaskbarMeter", MB_OK | MB_ICONWARNING);
}

NOTIFYICONDATAW Tray::identity() const {
    NOTIFYICONDATAW data{};
    data.cbSize = sizeof(data);
    data.hWnd = owner;
    data.uID = trayId;
    return data;
}

void Tray::show(HWND hwnd, bool paused) {
    owner = hwnd;
    KillTimer(owner, trayRetry);
    auto data = identity();
    data.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP | NIF_SHOWTIP;
    data.uCallbackMessage = trayCallback;
    wcscpy_s(data.szTip, paused ? L"TaskbarMeter · 已暂停\n单击恢复，右键打开菜单"
                               : L"TaskbarMeter · 监控中\n单击暂停，右键打开菜单");
    const int size = std::clamp(GetSystemMetricsForDpi(SM_CXSMICON, GetDpiForWindow(owner)), 16, 64);
    HICON icon = statusIcon(size, paused);
    data.hIcon = icon ? icon : LoadIconW(nullptr, IDI_APPLICATION);

    // On TaskbarCreated the old entry might have been lost or might still exist.
    const bool updated = added && Shell_NotifyIconW(NIM_MODIFY, &data);
    added = updated || Shell_NotifyIconW(NIM_ADD, &data);
    if (icon) DestroyIcon(icon); // The shell retains its own copy.
    if (!added) {
        // Explorer may still be starting. Never poll after registration succeeds.
        SetCoalescableTimer(owner, trayRetry, 5000, nullptr, 500);
        return;
    }
    if (!updated) {
        auto version = identity();
        version.uVersion = NOTIFYICON_VERSION_4;
        version4 = Shell_NotifyIconW(NIM_SETVERSION, &version) != FALSE;
    }
}

void Tray::remove() {
    if (!owner) return;
    KillTimer(owner, trayRetry);
    auto data = identity();
    Shell_NotifyIconW(NIM_DELETE, &data);
    added = false;
    owner = nullptr;
}

void Tray::handle(WPARAM wp, LPARAM lp, bool paused) {
    if (!owner || menuOpen) return;
    const UINT event = LOWORD(lp);
    if (version4 ? HIWORD(lp) != trayId : wp != trayId) return;
    if (version4 ? (event == NIN_SELECT || event == NIN_KEYSELECT) : event == WM_LBUTTONUP) {
        PostMessageW(owner, WM_COMMAND, paused ? resumeMonitor : pauseMonitor, 0);
        return;
    }
    const UINT contextEvent = version4 ? WM_CONTEXTMENU : WM_RBUTTONUP;
    if (event != contextEvent) return;
    POINT pos{GET_X_LPARAM(wp), GET_Y_LPARAM(wp)};
    if (!version4 || (pos.x == -1 && pos.y == -1)) GetCursorPos(&pos);
    HMENU menu = makeTrayMenu(paused, StartupEntry{});
    if (!menu) return;
    menuOpen = true;
    SetForegroundWindow(owner);
    const UINT action = TrackPopupMenuEx(menu, TPM_RETURNCMD | TPM_NONOTIFY | TPM_RIGHTBUTTON |
        TPM_RIGHTALIGN | TPM_BOTTOMALIGN | TPM_WORKAREA, pos.x, pos.y, owner, nullptr);
    DestroyMenu(menu);
    menuOpen = false;
    if (!owner) return;
    PostMessageW(owner, WM_NULL, 0, 0);
    if (action) PostMessageW(owner, WM_COMMAND, action, 0);
    else {
        auto data = identity();
        Shell_NotifyIconW(NIM_SETFOCUS, &data);
    }
}
} // namespace meter
