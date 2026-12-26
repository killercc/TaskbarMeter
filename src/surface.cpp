#include "surface.h"

namespace meter {
static DWORD premultiply(COLORREF color, unsigned a) {
    const auto component = [a](unsigned v) { return (v * a + 127) / 255; };
    return (a << 24) | (component(GetRValue(color)) << 16) |
        (component(GetGValue(color)) << 8) | component(GetBValue(color));
}

void Surface::release() {
    if (dc && original) SelectObject(dc, original);
    if (dc) DeleteDC(dc);
    if (bitmap) DeleteObject(bitmap);
    if (label) DeleteObject(label);
    if (number) DeleteObject(number);
    dc = nullptr;
    bitmap = nullptr;
    original = nullptr;
    label = number = nullptr;
    pixels = nullptr;
    cells = {};
}

void Surface::rect(int l, int t, int r, int b, COLORREF color, unsigned opacity) {
    const DWORD ink = premultiply(color, opacity);
    for (int y = t; y < b; ++y)
        std::fill(pixels + y * width + l, pixels + y * width + r, ink);
}

void Surface::arrow(int x, int y, bool up, COLORREF color) {
    const int cx = p(x), cy = p(y);
    const int stem = std::max(1, p(1));
    const int half = p(6), head = p(4);
    const int dir = up ? -1 : 1;
    const int dx = cx - stem / 2;
    rect(dx, cy - half, dx + stem, cy + half + 1, color, 255);
    for (int i = 0; i <= head; ++i) {
        const int line = cy + dir * (half - i);
        for (int side : {-1, 1}) {
            const int start = dx + side * i;
            rect(start, line, start + stem, line + 1, color, 255);
            if (i > 0) {
                const int edge = side < 0 ? start + stem : start - 1;
                if (edge < dx || edge >= dx + stem)
                    rect(edge, line, edge + 1, line + 1, color, 145);
            }
        }
    }
}

void Surface::text(int left, int right, int row, const wchar_t* str, HFONT font,
                   COLORREF color, bool alignRight) {
    const int l = p(left), r = p(right), t = row ? p(20) : 0, b = row ? height : p(20);
    rect(l, t, r, b, RGB(0,0,0), 0);
    if (!*str) return;
    // GDI writes a grayscale coverage mask. Convert only this cell to BGRA.
    RECT clip{l, t, r, b};
    const HGDIOBJ old = SelectObject(dc, font);
    DrawTextW(dc, str, -1, &clip, DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX |
              (alignRight ? DT_RIGHT : DT_LEFT));
    SelectObject(dc, old);
    GdiFlush();
    for (int y = t; y < b; ++y) {
        DWORD* rowPixels = pixels + y * width;
        for (int x = l; x < r; ++x) {
            const DWORD mask = rowPixels[x];
            if (!mask) continue;
            // Collapse subpixel samples to one coverage value for transparent surfaces.
            const unsigned a = (GetRValue(mask) + 2u * GetGValue(mask) + GetBValue(mask) + 2) / 4;
            rowPixels[x] = premultiply(color, a);
        }
    }
}

void Surface::value(int index, int left, int right, int row, const wchar_t* str,
                    HFONT font, COLORREF color, bool rightAligned) {
    auto& c = cells[index];
    if (color == c.color && !wcscmp(c.text, str)) return;
    wcscpy_s(c.text, str);
    c.color = color;
    text(left, right, row, str, font, color, rightAligned);
    changed = true;
}

bool Surface::create(const Layout& box, bool isLight) {
    release();
    width = box.width;
    height = box.height;
    dpi = box.dpi;
    gpu = box.gpu;
    light = isLight;
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = width;
    bi.bmiHeader.biHeight = -height;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    dc = CreateCompatibleDC(nullptr);
    if (!dc) return false;
    bitmap = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, reinterpret_cast<void**>(&pixels), nullptr, 0);
    if (!bitmap || !pixels) { release(); return false; }
    original = SelectObject(dc, bitmap);
    auto font = [&](int size, int weight) {
        return CreateFontW(-p(size), 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
            OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
            DEFAULT_PITCH | FF_SWISS, weight == FW_SEMIBOLD ? L"Segoe UI Semibold" : L"Segoe UI");
    };
    label = font(12, FW_NORMAL);
    number = font(13, FW_SEMIBOLD);
    if (!label || !number || !original) { release(); return false; }
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, RGB(255,255,255));
    std::fill_n(pixels, width * height, 0u);
    const auto muted = light ? RGB(67,74,83) : RGB(206,211,219);
    text(0, 32, 0, L"CPU", label, muted);
    text(0, 32, 1, L"RAM", label, muted);
    auto divider = [&](int x) {
        rect(p(x), p(5), p(x) + 1, p(35), light ? RGB(0,0,0) : RGB(255,255,255), 60);
    };
    divider(91);
    if (gpu) {
        text(106, 146, 0, L"GPU", label, muted);
        text(106, 146, 1, L"VRAM", label, muted);
        divider(198);
    }
    const int icon = gpu ? 218 : 218 - gpuColumn;
    arrow(icon, 10, true, light ? RGB(0,113,84) : RGB(110,226,188));
    arrow(icon, 30, false, light ? RGB(0,93,162) : RGB(111,202,255));
    changed = true;
    return true;
}

bool Surface::draw(const Layout& box, bool isLight, const Reading& sample) {
    if (!box) return false;
    if (!pixels || dpi != box.dpi || gpu != box.gpu || light != isLight) {
        if (!create(box, isLight)) return false;
    }
    const auto main = light ? RGB(25,28,34) : RGB(250,251,253);
    const auto muted = light ? RGB(67,74,83) : RGB(206,211,219);
    const auto amber = light ? RGB(155,75,0) : RGB(255,190,95);
    const auto red = light ? RGB(180,28,32) : RGB(255,114,119);
    const auto pct = [&](int id, int l, int r, int v) {
        wchar_t s[12]{};
        if (v == unknown) wcscpy_s(s, L"\u2014");
        else swprintf_s(s, L"%d%%", v);
        value(id, l, r, id % 2, s, number, v >= 95 ? red : v >= 80 ? amber : main, true);
    };
    pct(0, 33, 76, sample.cpu);
    pct(1, 33, 76, sample.ram);
    if (gpu) {
        pct(2, 147, 184, sample.gpu);
        pct(3, 147, 184, sample.vram);
    }
    const int offset = gpu ? 0 : gpuColumn;
    for (int i = 0; i < 2; ++i) {
        const auto rate = formatRate(sample.connected, i == 0 ? sample.up : sample.down);
        value(4 + i, 228 - offset, 273 - offset, i, rate.number, number, main, true);
        value(6 + i, 278 - offset, 314 - offset, i, rate.unit, label, muted, false);
    }
    return true;
}

bool Surface::present(HWND overlay, int x, int y) {
    POINT pos{x,y}, from{};
    SIZE size{width,height};
    BLENDFUNCTION blend{AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
    if (!UpdateLayeredWindow(overlay, nullptr, &pos, &size, dc, &from, 0, &blend, ULW_ALPHA))
        return false;
    changed = false;
    return true;
}
} // namespace meter
