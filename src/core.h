#pragma once

#include <algorithm>
#include <cstdint>
#include <cwchar>

namespace meter {
using U64 = std::uint64_t;
constexpr int unknown = -1;

struct DiskSpace {
    U64 available = 0, total = 0;
    int usage() const {
        if (!total || available > total) return unknown;
        return static_cast<int>(100.0 * (total - available) / total + 0.5);
    }
};

struct Reading {
    int cpu = unknown, ram = unknown, gpu = unknown, vram = unknown;
    U64 down = 0, up = 0;
    bool connected = false;
    DiskSpace disk{};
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

struct Quantity {
    wchar_t number[12]{};
    const wchar_t* unit = L"";
};

inline Quantity formatSpace(U64 bytes) {
    // Match Explorer's binary capacity units, independently of network rates.
    constexpr const wchar_t* units[] = { L"B", L"KB", L"MB", L"GB", L"TB", L"PB", L"EB" };
    double value = static_cast<double>(bytes);
    unsigned i = 0;
    while (value >= 1023.5) {
        value /= 1024.0;
        ++i;
    }
    Quantity space;
    space.unit = units[i];
    const int decimals = !i || value >= 100 ? 0 : value >= 10 ? 1 : 2;
    swprintf_s(space.number, L"%.*f", decimals, value);
    return space;
}

inline Quantity formatRate(bool known, U64 bytes) {
    Quantity r;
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

constexpr int autoLeftDip = -1;
constexpr int edgeGap = 12;
constexpr int widgetsGap = 176; // Includes the full hover target (about 158 DIP).
constexpr int maxLeftDip = 4096;
constexpr int panelHeight = 40;
constexpr int gpuColumn = 107;
constexpr int diskColumn = 124;
constexpr int compactWidth = 207; // CPU, RAM and network rates
inline int px(int dip, int dpi) { return (dip * dpi + 48) / 96; }

struct Layout {
    int x = 0, y = 0, dpi = 96, width = 0, height = 0;
    bool gpu = false, disk = false;
    int diskLeft() const { return 106 + (gpu ? gpuColumn : 0); }
    int networkIcon() const { return diskLeft() + (disk ? diskColumn : 0) + 5; }
    explicit operator bool() const { return width > 0; }
};
inline Layout fit(int left, int top, int barHeight, int start, int dpi,
                  int margin, bool gpu, bool disk = true) {
    if (dpi < 72 || dpi > 768 || barHeight < px(32, dpi)) return {};
    // Scale the typography down if small taskbar buttons reduce available height.
    const int scale = std::min(dpi, barHeight * 96 / panelHeight);
    const int x = left + px(margin, dpi);
    const int room = start - px(edgeGap, dpi) - x;
    if (room < px(compactWidth, scale)) return {};
    gpu = gpu && room >= px(compactWidth + gpuColumn, scale);
    const int base = compactWidth + (gpu ? gpuColumn : 0);
    disk = disk && room >= px(base + diskColumn, scale);
    const int width = px(base + (disk ? diskColumn : 0), scale);
    const int h = px(panelHeight, scale);
    return {x, top + (barHeight - h) / 2, scale, width, h, gpu, disk};
}
} // namespace meter
