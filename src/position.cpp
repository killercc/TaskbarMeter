#include "position.h"
#include "display.h"
#include "resource.h"
#include <commctrl.h>

namespace meter {
void Position::load(const wchar_t* ini) {
    if (dialog) DestroyWindow(dialog);
    wcscpy_s(path, ini);
    wchar_t text[32]{};
    GetPrivateProfileStringW(L"Meter", L"LeftDip", L"Auto", text, ARRAYSIZE(text), path);
    wchar_t* end = nullptr;
    const long n = wcstol(text, &end, 10);
    saved = end != text && !*end && n >= 0 ? std::min(static_cast<int>(n), maxLeftDip) : autoLeftDip;
}

bool Position::save() {
    if (pending == saved) return true;
    wchar_t text[16]{};
    if (pending == autoLeftDip) wcscpy_s(text, L"Auto");
    else swprintf_s(text, L"%d", pending);
    if (!*path || !WritePrivateProfileStringW(L"Meter", L"LeftDip", text, path)) return false;
    saved = pending;
    return true;
}

void Position::setRange(PositionRange bounds) {
    if (bounds.low == range.low && bounds.high == range.high && bounds.dpi == range.dpi) return;
    range = bounds;
    if (dialog) sync();
}

void Position::sync() const {
    const HWND slider = GetDlgItem(dialog, IDC_MARGIN);
    EnableWindow(slider, range && range.low != range.high);
    if (!range) {
        SetDlgItemTextW(dialog, IDC_DISTANCE, L"暂无可用空间");
        return;
    }
    const int margin = range.resolve(pending);
    SendMessageW(slider, TBM_SETRANGE, FALSE, MAKELPARAM(range.low, range.high));
    SendMessageW(slider, TBM_SETPOS, TRUE, margin);
    wchar_t text[64]{};
    const auto mode = pending == autoLeftDip ? L"自动" : pending == margin ? L"自定义" : L"自动避让";
    swprintf_s(text, L"%ls · %d 像素", mode, px(margin, range.dpi));
    SetDlgItemTextW(dialog, IDC_DISTANCE, text);
}

void Position::preview(int value) {
    pending = value;
    sync();
    PostMessageW(GetParent(dialog), refresh, 0, 0);
}

INT_PTR CALLBACK Position::proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    auto* self = reinterpret_cast<Position*>(GetWindowLongPtrW(hwnd, DWLP_USER));
    if (msg == WM_INITDIALOG) {
        self = reinterpret_cast<Position*>(lp);
        SetWindowLongPtrW(hwnd, DWLP_USER, lp);
        self->dialog = hwnd;
        self->pending = self->saved;
        self->sync();
        RECT work{}, rect{};
        if (SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0) && GetWindowRect(hwnd, &rect)) {
            const int gap = px(edgeGap, GetDpiForWindow(hwnd));
            SetWindowPos(hwnd, nullptr, work.left + gap,
                std::max(work.top, work.bottom - (rect.bottom - rect.top) - gap),
                0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
        }
        return TRUE;
    }
    if (!self) return FALSE;
    switch (msg) {
    case WM_HSCROLL:
        if (self->range && reinterpret_cast<HWND>(lp) == GetDlgItem(hwnd, IDC_MARGIN)) {
            const int value = static_cast<int>(SendDlgItemMessageW(hwnd, IDC_MARGIN, TBM_GETPOS, 0, 0));
            if (value != self->range.resolve(self->pending)) self->preview(value);
        }
        return TRUE;
    case WM_COMMAND:
        switch (LOWORD(wp)) {
        case IDC_AUTO_LEFT:
            self->preview(autoLeftDip);
            SetFocus(GetDlgItem(hwnd, IDC_MARGIN));
            return TRUE;
        case IDOK:
            if (!self->save()) {
                MessageBoxW(hwnd, L"无法保存位置，请检查程序目录和配置文件的写入权限。", L"TaskbarMeter", MB_ICONWARNING);
                return TRUE;
            }
            [[fallthrough]];
        case IDCANCEL:
            DestroyWindow(hwnd);
            return TRUE;
        }
        break;
    case WM_CLOSE:
        DestroyWindow(hwnd);
        return TRUE;
    case WM_NCDESTROY:
        self->dialog = nullptr;
        PostMessageW(GetParent(hwnd), refresh, 0, 0);
        break;
    }
    return FALSE;
}

void Position::show(HWND owner) {
    if (!dialog) {
        INITCOMMONCONTROLSEX controls{sizeof(controls), ICC_BAR_CLASSES};
        if (!InitCommonControlsEx(&controls) ||
            !CreateDialogParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDD_POSITION),
                                owner, proc, reinterpret_cast<LPARAM>(this))) {
            MessageBoxW(owner, L"无法打开位置设置。", L"TaskbarMeter", MB_ICONWARNING);
            return;
        }
    }
    ShowWindow(dialog, SW_SHOW);
    SetForegroundWindow(dialog);
}
} // namespace meter
