#pragma once

#include <algorithm>
#include <cstdint>
#include <cwchar>

namespace meter {
using U64 = std::uint64_t;
constexpr int unknown = -1;

struct Reading {
    int cpu = unknown, ram = unknown, gpu = unknown, vram = unknown;
    U64 down = 0, up = 0;
    bool connected = false;
};

inline int percent(U64 used, U64 total) {
    if (!total || used > total) return unknown;
    return static_cast<int>((used * 100 + total / 2) / total);
}

inline int engineUsage(U64 busy, U64 elapsedMs) {
    const auto elapsed = elapsedMs * 10000;
    return percent(std::min(busy, elapsed), elapsed);
}

struct CpuTimes {
    U64 idle, kernel, user;
};
inline int cpuUsage(CpuTimes before, CpuTimes after) {
    if (after.kernel < before.kernel || after.user < before.user || after.idle < before.idle)
        return unknown;
    // GetSystemTimes includes idle time in kernel time.
    const U64 total = after.kernel - before.kernel + after.user - before.user;
    const U64 idle = after.idle - before.idle;
    return idle <= total ? percent(total - idle, total) : unknown;
}

struct Traffic {
    U64 time = 0, received = 0, sent = 0;
};
inline bool addTraffic(Traffic prev, Traffic now, Reading& out) {
    if (now.time <= prev.time || now.received < prev.received || now.sent < prev.sent)
        return false;
    const auto ms = now.time - prev.time;
    out.down += (now.received - prev.received) * 1000 / ms;
    out.up += (now.sent - prev.sent) * 1000 / ms;
    out.connected = true;
    return true;
}

struct Rate {
    wchar_t number[12]{};
    const wchar_t* unit = L"";
};
inline Rate formatRate(bool known, U64 bytes) {
    Rate r;
    if (!known) {
        wcscpy_s(r.number, L"\u2014");
        return r;
    }
    constexpr const wchar_t* units[] = { L"B/s", L"KB/s", L"MB/s", L"GB/s", L"TB/s" };
    // Decimal network units. Promote values before rounding to 1000.0.
    unsigned i = 0;
    U64 scale = 1;
    while (i < 4 && bytes >= scale * 1000 - scale / 20) {
        scale *= 1000;
        ++i;
    }
    r.unit = units[i];
    if (!i) {
        swprintf_s(r.number, L"%u", static_cast<unsigned>(bytes));
    } else {
        const auto tenths = static_cast<unsigned>((bytes * 10 + scale / 2) / scale);
        swprintf_s(r.number, L"%u.%u", tenths / 10, tenths % 10);
    }
    return r;
}

// Leave space for the full Widgets hit target (about 158 DIP), including hover.
constexpr int defaultLeftDip = 176;
constexpr int panelHeight = 40;
constexpr int gpuColumn = 107;
constexpr int fullWidth = 314;
constexpr int compactWidth = fullWidth - gpuColumn;
inline int px(int dip, int dpi) { return (dip * dpi + 48) / 96; }

struct Layout {
    int x = 0, y = 0, dpi = 96, width = 0, height = 0;
    bool gpu = false;
    explicit operator bool() const { return width > 0; }
};
inline Layout fit(int left, int top, int barHeight, int start, int dpi,
                  int margin, bool gpu) {
    if (dpi < 72 || dpi > 768 || barHeight < px(32, dpi)) return {};
    // Scale the typography down if small taskbar buttons reduce available height.
    const int scale = std::min(dpi, barHeight * 96 / panelHeight);
    const int x = left + px(margin, dpi);
    const int room = start - px(12, dpi) - x;
    gpu = gpu && room >= px(fullWidth, scale);
    const int width = px(gpu ? fullWidth : compactWidth, scale);
    if (room < width) return {};
    const int h = px(panelHeight, scale);
    return {x, top + (barHeight - h) / 2, scale, width, h, gpu};
}
} // namespace meter
