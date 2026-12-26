#pragma once
#include "taskbar.h"

namespace meter {
class Position {
    wchar_t path[MAX_PATH]{};
    int saved = autoLeftDip, pending = autoLeftDip;
    HWND dialog = nullptr;
    PositionRange range{};

    static INT_PTR CALLBACK proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    void sync() const;
    void preview(int value);
    bool save();
public:
    void load(const wchar_t* ini);
    int value() const { return dialog ? pending : saved; }
    void setRange(PositionRange bounds);
    void show(HWND owner);
    HWND window() const { return dialog; }
};
} // namespace meter
