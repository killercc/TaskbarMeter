#pragma once
#include "core.h"
#include <windows.h>
#include <array>
#include <memory>

namespace meter {
// One cached premultiplied BGRA bitmap, reused for the lifetime of the layout.
class Surface {
    HDC dc = nullptr;
    HBITMAP bitmap = nullptr;
    HGDIOBJ original = nullptr;
    HFONT label = nullptr, number = nullptr;
    DWORD* pixels = nullptr;
    int width = 0, height = 0, dpi = 0;
    bool gpu = false, disk = false, light = false;
    DiskSpace lastDisk{};
    bool changed = false;
    struct Cell { wchar_t text[16]{}; COLORREF color{}; };
    std::array<Cell, 11> cells{};
    struct Glyphs {
        const wchar_t* chars;
        int edge[16]{};
        int stride = 0;
        std::unique_ptr<BYTE[]> alpha;
    };
    Glyphs digits{L"0123456789.%\u2014"}, units{L"KMGTPEB/s"};
    void cache(Glyphs& glyphs, HFONT font);
    bool stamp(const Glyphs& glyphs, int left, int right, int row, const wchar_t* str,
               COLORREF color, bool alignRight);
    int p(int x) const { return px(x, dpi); }
    void rect(int left, int top, int right, int bottom, COLORREF color, unsigned opacity);
    void arrow(int x, int y, bool up, COLORREF color);
    void text(int left, int right, int row, const wchar_t* str, HFONT font,
              COLORREF color, bool alignRight = false);
    void value(int cell, int left, int right, int row, const wchar_t* str,
               HFONT font, COLORREF color, bool rightAligned);
    bool create(const Layout& box, bool isLight);
    void release();
public:
    Surface() = default;
    Surface(const Surface&) = delete;
    Surface& operator=(const Surface&) = delete;
    ~Surface() { release(); }
    bool draw(const Layout& box, bool isLight, const Reading& sample);
    bool present(HWND overlay, int x, int y);
    const DWORD* data() const { return pixels; }
    bool dirty() const { return changed; }
};
} // namespace meter
