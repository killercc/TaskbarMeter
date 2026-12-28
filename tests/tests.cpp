#include "sensors.h"
#include <psapi.h>
#include "display.h"
#include "tray.h"
#include "resource.h"
#include <commctrl.h>
#include <dwmapi.h>
#include "surface.h"
#include "taskbar.h"
#include <cstdio>
#include <cstdlib>
#include <vector>

using namespace meter;
static int failures = 0;
#define CHECK(test) do { if (!(test)) { std::printf("FAIL line %d: %s\n", __LINE__, #test); ++failures; } } while(false)

static void menuTests() {
    // Test the same registry code as the tray without adding a real login entry.
    wchar_t key[128]{};
    swprintf_s(key,L"Software\\TaskbarMeterTests-%lu-%llu",GetCurrentProcessId(),GetTickCount64());
    HKEY temp = nullptr;
    DWORD disposition = 0;
    const auto result = RegCreateKeyExW(HKEY_CURRENT_USER,key,0,nullptr,REG_OPTION_VOLATILE,
        KEY_QUERY_VALUE | KEY_SET_VALUE,nullptr,&temp,&disposition);
    if (result != ERROR_SUCCESS || disposition != REG_CREATED_NEW_KEY) {
        CHECK(false);
        if (temp) RegCloseKey(temp);
        return;
    }
    const StartupEntry startup{key};
    bool state = true;
    CHECK(startup.read(state) == ERROR_SUCCESS && !state);
    const DWORD before = GetGuiResources(GetCurrentProcess(), GR_USEROBJECTS);
    for (const bool enabled : {false, true}) {
        CHECK(startup.set(enabled) == ERROR_SUCCESS);
        CHECK(startup.set(enabled) == ERROR_SUCCESS);
        CHECK(startup.read(state) == ERROR_SUCCESS && state == enabled);
        for (const bool paused : {false, true}) {
            HMENU menu = makeTrayMenu(paused,startup);
            CHECK(menu);
            if (!menu) continue;
            CHECK(GetMenuItemCount(menu) == 6);
            CHECK(GetMenuItemID(menu,0) == (paused ? resumeMonitor : pauseMonitor));
            CHECK(GetMenuItemID(menu,1) == (enabled ? disableStartup : enableStartup));
            CHECK(GetMenuItemID(menu,2) == adjustPosition);
            CHECK(!!(GetMenuState(menu,2,MF_BYPOSITION) & MF_GRAYED) == paused);
            CHECK(GetMenuItemID(menu,3) == reloadOptions);
            CHECK(GetMenuState(menu,4,MF_BYPOSITION) & MF_SEPARATOR);
            CHECK(GetMenuItemID(menu,5) == exitProgram);
            wchar_t label[64]{};
            CHECK(GetMenuStringW(menu,0,label,ARRAYSIZE(label),MF_BYPOSITION) > 0);
            CHECK(wcsstr(label,paused ? L"恢复监控" : L"暂停监控"));
            CHECK(GetMenuStringW(menu,1,label,ARRAYSIZE(label),MF_BYPOSITION) > 0);
            CHECK(wcsstr(label,enabled ? L"关闭自启" : L"开启自启"));
            CHECK(GetMenuStringW(menu,2,label,ARRAYSIZE(label),MF_BYPOSITION) > 0);
            CHECK(wcsstr(label,L"调整位置"));
            CHECK(DestroyMenu(menu));
        }
    }
    wchar_t exe[MAX_PATH]{}, command[MAX_PATH+1]{};
    CHECK(GetModuleFileNameW(nullptr,exe,ARRAYSIZE(exe)));
    DWORD bytes = sizeof(command);
    CHECK(RegGetValueW(temp,nullptr,L"TaskbarMeter",RRF_RT_REG_SZ,nullptr,command,&bytes) == ERROR_SUCCESS);
    wchar_t expected[MAX_PATH + 16]{};
    swprintf_s(expected,L"\"%ls\" /show",exe);
    CHECK(!wcscmp(command,expected));
    CHECK(startup.set(false) == ERROR_SUCCESS);
    CHECK(startup.read(state) == ERROR_SUCCESS && !state);
    constexpr wchar_t other[] = L"\"C:\\Another copy\\TaskbarMeter.exe\" /show";
    CHECK(RegSetValueExW(temp,L"TaskbarMeter",0,REG_SZ,
        reinterpret_cast<const BYTE*>(other),sizeof(other)) == ERROR_SUCCESS);
    CHECK(startup.set(true) == ERROR_ALREADY_EXISTS);
    CHECK(startup.set(false) == ERROR_ALREADY_EXISTS);
    HMENU menu = makeTrayMenu(false,startup);
    if (menu) {
        CHECK(GetMenuItemID(menu,1) == startupProblem);
        CHECK(DestroyMenu(menu));
    } else {
        CHECK(false);
    }
    bytes = sizeof(command);
    CHECK(RegGetValueW(temp,nullptr,L"TaskbarMeter",RRF_RT_REG_SZ,nullptr,command,&bytes) == ERROR_SUCCESS);
    CHECK(!wcscmp(command,other));
    CHECK(RegCloseKey(temp) == ERROR_SUCCESS);
    CHECK(RegDeleteKeyW(HKEY_CURRENT_USER,key) == ERROR_SUCCESS);
    CHECK(GetGuiResources(GetCurrentProcess(), GR_USEROBJECTS) <= before + 1);
}

static void calculations() {
    CHECK(percent(0, 0) == unknown);
    CHECK(percent(33, 40) == 83);
    CHECK(percent(101, 100) == unknown);
    CHECK(cpuUsage({50,90,50}, {100,150,90}) == 50);
    CHECK(cpuUsage({10,20,0}, {60,70,0}) == 0);
    CHECK(cpuUsage({10,20,0}, {10,70,0}) == 100);
    CHECK(cpuUsage({10,20,0}, {9,70,0}) == unknown);
    CHECK(engineUsage(7500000, 1000) == 75);
    CHECK(engineUsage(31000000, 3000) == 100);
    CHECK(engineUsage(0, 0) == unknown);
    Reading traffic{};
    CHECK(addTraffic({1000, 0, 0}, {3000, 1024, 2000}, traffic));
    CHECK(traffic.connected && traffic.down == 512 && traffic.up == 1000);
    CHECK(addTraffic({2000, 100, 200}, {3000, 1100, 400}, traffic));
    CHECK(traffic.down == 1512 && traffic.up == 1200);
    CHECK(!addTraffic({1000, 1000, 0}, {3000, 0, 2000}, traffic));
    CHECK(!addTraffic({1000, 0, 0}, {1000, 4, 5}, traffic));
    auto rate = [](U64 bytes, const wchar_t* num, const wchar_t* unit) {
        auto result = formatRate(true, bytes);
        CHECK(!wcscmp(result.number, num) && !wcscmp(result.unit, unit));
    };
    rate(0, L"0", L"B/s");
    rate(999, L"999", L"B/s");
    rate(1000, L"1.0", L"KB/s");
    rate(999949, L"999.9", L"KB/s");
    rate(999950, L"1.0", L"MB/s");
    rate(123456789, L"123.5", L"MB/s");
    rate(3500000000, L"3.5", L"GB/s");
    CHECK(!wcscmp(formatRate(false, 0).number, L"\u2014"));
}

static constexpr U64 GiB = 1ull << 30;

static void diskTests() {
    CHECK(DiskSpace{}.usage() == unknown);
    CHECK((DiskSpace{101,100}.usage() == unknown));
    CHECK((DiskSpace{0,GiB}.usage() == 100));
    CHECK((DiskSpace{GiB,GiB}.usage() == 0));
    CHECK((DiskSpace{1018 * GiB,1907 * GiB}.usage() == 47));
    CHECK((DiskSpace{1ull << 59,1ull << 60}.usage() == 50));
    const auto check = [](U64 bytes, const wchar_t* number, const wchar_t* unit) {
        const auto q = formatSpace(bytes);
        CHECK(!wcscmp(q.number, number) && !wcscmp(q.unit, unit));
    };
    check(0,L"0",L"B");
    check(512,L"512",L"B");
    check(1024,L"1.00",L"KB");
    check(GiB / 2,L"512",L"MB");
    check(GiB * 5 / 4,L"1.25",L"GB");
    check(GiB * 32,L"32.0",L"GB");
    check(GiB * 1018,L"1018",L"GB");
    check(GiB * 1024 - 1,L"1.00",L"TB");
    check(GiB * 1536,L"1.50",L"TB");
    check(~U64{0},L"16.0",L"EB");
}

static void positionTests() {
    Taskbar bar{nullptr, {0, 2076, 3840, 2160}, 1337, 168};
    const auto plain = bar.positions(false, true);
    const auto widgets = bar.positions(true, true);
    CHECK(plain && plain.low == 0 && plain.high == 313);
    CHECK(bar.positions(false,true,false).high == 437);
    CHECK(plain.resolve(autoLeftDip) == 12 && plain.resolve(0) == 0);
    CHECK(bar.place(plain.resolve(autoLeftDip),true).x == 21);
    CHECK(widgets && widgets.resolve(autoLeftDip) == widgetsGap);
    CHECK(widgets.resolve(0) == widgetsGap && widgets.resolve(200) == 200);
    CHECK(plain.resolve(300) == 300 && plain.resolve(maxLeftDip) == plain.high);
    bar.start = 950;
    CHECK(bar.positions(false,true).resolve(300) < 300);
    CHECK(bar.positions(true,true).high < plain.high);
    bar.start = 0;
    CHECK(!bar.positions(false,true));
    for (int dpi : {96,120,144,168,192,216,240,288,384}) {
        for (int height : {32,48}) for (bool weather : {false,true})
        for (bool gpu : {false,true}) for (bool disk : {false,true}) {
            bar.dpi = dpi;
            bar.bounds = {-1920, 0, 1920, px(height,dpi)};
            bar.start = bar.bounds.left + px(710,dpi);
            const auto range = bar.positions(weather,gpu,disk);
            CHECK(range);
            if (!range) continue;
            const auto right = bar.place(range.high,gpu,disk);
            CHECK(right && right.gpu == gpu && right.disk == disk);
            CHECK(right.x + right.width + px(edgeGap,dpi) <= bar.start);
            CHECK(bar.bounds.left + px(range.high+1,dpi) + right.width + px(edgeGap,dpi) > bar.start);
        }
    }
}

static void renderTests() {
    const auto local = fit(0, 2076, 84, 1337, 168, widgetsGap, true);
    CHECK(local && local.x == 308 && local.y == 2083 && local.gpu);
    // At 175% the Widgets button ends at x=277, well beyond its weather text.
    CHECK(local.x - 277 >= px(16, 168));
    CHECK(local.x + local.width + px(12, 168) <= 1337);
    CHECK(fit(0, 2076, 84, 1337, 168, 144, true).x == 252);
    CHECK(local.disk && local.width == 767 && local.height == 70);
    CHECK(fit(0,2076,84,1337,168,widgetsGap,true,false).width == 550);
    const auto narrow = fit(0,0,48,449,96,0,true);
    CHECK(narrow.gpu && !narrow.disk && narrow.width == compactWidth + gpuColumn);
    CHECK(fit(0,0,48,450,96,0,true).disk);
    const auto noGpu = fit(0,0,48,400,96,0,false);
    CHECK(!noGpu.gpu && noGpu.disk && noGpu.width == compactWidth + diskColumn);
    CHECK(!fit(0,0,48,0,96,144,true));
    CHECK(!fit(0,0,48,350,96,144,true));
    CHECK(!fit(0,0,20,900,96,144,true));
    CHECK(!fit(0,0,48,410,96,144,true).gpu);
    CHECK(fit(0,0,48,410,96,144,true).width == compactWidth);
    CHECK(fit(-1920,1032,48,-900,96,144,false).x == -1776);
    const DWORD before = GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS);
    {
        Surface canvas;
        for (int dpi : {96, 120, 144, 168, 192, 216, 240, 288, 384}) {
            for (bool gpu : {true, false}) for (bool light : {false, true}) for (bool disk : {true,false}) {
                const auto layout = fit(0, 0, px(48,dpi), 3000, dpi, 144, gpu, disk);
                CHECK(canvas.draw(layout, light, {100,80,95,100,999900,999999000,true,{0,GiB}}));
                if (!canvas.data()) continue;
                unsigned covered = 0;
                for (int i=0; i < layout.width * layout.height; ++i) {
                    const DWORD pix = canvas.data()[i], alpha = pix >> 24;
                    if (alpha) ++covered;
                    CHECK((pix & 255) <= alpha && ((pix>>8)&255) <= alpha && ((pix>>16)&255) <= alpha);
                }
                CHECK(covered > 200);
                CHECK(canvas.draw(layout, light, {}));
                CHECK(canvas.draw(layout, light, {1,2,3,4,0,1,true}));
                Surface fresh;
                CHECK(fresh.draw(layout, light, {1,2,3,4,0,1,true}));
                CHECK(!memcmp(fresh.data(), canvas.data(), layout.width * layout.height * 4));
                // Upload changes only the upper row, download only the lower row.
                const int split = layout.width * px(20, dpi);
                const auto sameTop = [&] {
                    return std::equal(canvas.data(), canvas.data() + split, fresh.data());
                };
                const auto sameBottom = [&] {
                    return std::equal(canvas.data() + split, canvas.data() + layout.width * layout.height,
                                      fresh.data() + split);
                };
                Reading rates{1,2,3,4,0,1,true};
                rates.up = 1200000;
                CHECK(canvas.draw(layout, light, rates));
                CHECK(!sameTop() && sameBottom());
                rates.up = 1;
                rates.down = 12500000;
                CHECK(canvas.draw(layout, light, rates));
                CHECK(sameTop() && !sameBottom());
                rates.down = 0;
                rates.disk = {1018 * GiB,1907 * GiB};
                CHECK(canvas.draw(layout, light, rates));
                CHECK(sameTop() == !disk && sameBottom() == !disk);
                CHECK(fresh.draw(layout, light, rates));
                rates.disk.available -= GiB;
                CHECK(canvas.draw(layout, light, rates));
                CHECK(sameTop() && sameBottom() == !disk);
            }
        }
    }
    const DWORD after = GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS);
    CHECK(after <= before + 1);
}

// Preview is produced from the same BGRA buffer as UpdateLayeredWindow. No screen capture.
static void preview(const wchar_t* file, const Layout& layout, bool light, Reading reading) {
    Surface canvas;
    if (!canvas.draw(layout, light, reading)) { CHECK(false); return; }
    const int pad = px(16,layout.dpi), y = px(4, layout.dpi);
    const int width = layout.width + pad * 2, height = layout.height + y * 2;
    const DWORD background = light ? 0xfff3f3f3 : 0xff252323;
    std::vector<DWORD> image(width * height, background);
    for (int j=0; j<layout.height; ++j) {
        for (int i=0; i<layout.width; ++i) {
            const DWORD src = canvas.data()[j*layout.width+i];
            const DWORD factor = 255 - (src >> 24);
            DWORD pixel = 0xff000000;
            for (int shift : {0,8,16})
                pixel |= (((src>>shift)&255) + (((background>>shift)&255)*factor+127)/255) << shift;
            image[(j+y)*width+i+pad] = pixel;
        }
    }
    BITMAPFILEHEADER bf{};
    BITMAPINFOHEADER bi{};
    bi.biSize = sizeof(bi);
    bi.biWidth = width;
    bi.biHeight = -height;
    bi.biPlanes = 1;
    bi.biBitCount = 32;
    bf.bfType = 0x4d42;
    bf.bfOffBits = sizeof(bf) + sizeof(bi);
    bf.bfSize = bf.bfOffBits + static_cast<DWORD>(image.size()*4);
    FILE* f = nullptr;
    if (_wfopen_s(&f,file,L"wb")) { CHECK(false); return; }
    fwrite(&bf,sizeof(bf),1,f);
    fwrite(&bi,sizeof(bi),1,f);
    fwrite(image.data(),4,image.size(),f);
    fclose(f);
}

static bool meterAbove(HWND meterWindow, HWND tray) {
    HWND w = GetTopWindow(nullptr);
    for (int i = 0; w && i < 512; ++i, w = GetWindow(w,GW_HWNDNEXT)) {
        if (w == meterWindow) return true;
        if (w == tray) return false;
    }
    return false;
}

// Compare the panel's static labels and arrows, plus C: values on request.
// Nothing from the desktop is stored on disk.
static U64 panelSignature = 0;
static void checkInk(const Taskbar& bar, HWND window, const RECT& bounds, bool verifyDisk) {
    const int height = bounds.bottom - bounds.top;
    const int width = bounds.right - bounds.left;
    Layout box;
    for (bool gpu : {false,true}) for (bool disk : {false,true}) {
        const auto candidate = bar.place(0, gpu, disk);
        if (candidate.width == width) box = candidate;
    }
    if (!box || box.height != height || width != box.width) { CHECK(false); return; }
    const bool gpu = box.gpu;
    Reading reading;
    if (verifyDisk) {
        Sensors sensors;
        reading.disk = sensors.driveC(GetTickCount64());
        CHECK(box.disk && reading.disk.usage() != unknown);
        std::printf("C: available=%llu total=%llu used=%d%%\n",
            reading.disk.available,reading.disk.total,reading.disk.usage());
    }
    Surface expected;
    const bool lightThemeValue = lightTheme();
    if (!expected.draw(box, lightThemeValue, reading)) { CHECK(false); return; }
    DwmFlush();
    HDC screen = GetDC(nullptr);
    HDC dc = CreateCompatibleDC(screen);
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = width;
    bi.bmiHeader.biHeight = -height;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    DWORD* color = nullptr;
    HBITMAP bmp = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, reinterpret_cast<void**>(&color), nullptr, 0);
    const auto original = SelectObject(dc, bmp);
    unsigned ink = 0, matched = 0, hits = 0, blocked = 0;
    unsigned diskInk = 0, diskMatched = 0;
    panelSignature = 0;
    if (bmp && color && BitBlt(dc,0,0,width,height,screen,bounds.left,bounds.top,SRCCOPY | CAPTUREBLT)) {
        GdiFlush();
        for (int i = 0; i < width * height; ++i) {
            const int x = i % width;
            const auto p = [&](int value){ return px(value,box.dpi); };
            const int arrow = p(box.networkIcon());
            if ((x >= p(33) && x < p(76)) || (gpu && x >= p(147) && x < p(184)) || x > arrow+p(10)) {
                // A small fingerprint of high-contrast value pixels for --updates.
                const int intensity = GetGValue(color[i]);
                if (lightThemeValue ? intensity < 65 : intensity > 210)
                    panelSignature = panelSignature * 131 + i;
            }
            const bool diskLabel = box.disk && x >= p(box.diskLeft()) && x < p(box.diskLeft()+34);
            const bool diskValue = verifyDisk && x >= p(box.diskLeft()+35) && x < p(box.diskLeft()+96);
            if (x >= p(32) && !(gpu && x >= p(106) && x < p(146)) &&
                !diskLabel && !diskValue && abs(x-arrow) > p(6)) continue;
            const DWORD mask = expected.data()[i], actual = color[i];
            if ((mask >> 24) != 255) continue;
            if (ink % 40 == 0) {
                HWND hit = WindowFromPoint({bounds.left + x,bounds.top + i / width});
                ++hits;
                if (hit == window || GetAncestor(hit, GA_ROOT) != bar.handle) ++blocked;
            }
            ++ink;
            if (diskValue) ++diskInk;
            if (abs(int(GetRValue(mask))-int(GetRValue(actual))) < 12 &&
                abs(int(GetGValue(mask))-int(GetGValue(actual))) < 12 &&
                abs(int(GetBValue(mask))-int(GetBValue(actual))) < 12) {
                ++matched;
                if (diskValue) ++diskMatched;
            }
        }
    }
    SelectObject(dc,original);
    DeleteObject(bmp);
    DeleteDC(dc);
    ReleaseDC(nullptr,screen);
    std::printf("on-screen static ink %u/%u, passed through %u/%u\n",matched,ink,hits-blocked,hits);
    CHECK(ink > 0 && matched * 100 >= ink * 95);
    CHECK(hits > 0 && blocked == 0);
    if (verifyDisk) {
        std::printf("C: on-screen values %u/%u\n",diskMatched,diskInk);
        CHECK(diskInk > 0 && diskMatched * 100 >= diskInk * 95);
    }
}

static void live(bool requireChild = false, bool verifyDisk = false) {
    const Taskbar bar = primaryBar();
    if (!bar.handle) { CHECK(false); return; }
    std::printf("bar = (%ld, %ld, %ld, %ld), dpi = %d, start = %d\n",bar.bounds.left,
        bar.bounds.top,bar.bounds.right,bar.bounds.bottom,bar.dpi,bar.start);
    HWND controller = FindWindowW(controlClass, nullptr);
    HWND child = FindWindowExW(bar.handle, nullptr, panelClass, nullptr);
    HWND overlay = FindWindowW(panelClass, nullptr);
    HWND window = child ? child : overlay;
    CHECK(controller && !IsWindowVisible(controller));
    CHECK(!requireChild || child);
    CHECK((child != nullptr) != (overlay != nullptr));
    if (!window || !IsWindowVisible(window)) { CHECK(false); return; }
    DWORD pid = 0, ownerPid = 0;
    const DWORD renderThread = GetWindowThreadProcessId(window,&pid);
    const DWORD controlThread = GetWindowThreadProcessId(controller,&ownerPid);
    CHECK(pid && pid == ownerPid && renderThread != controlThread);
    RECT box{};
    CHECK(GetWindowRect(window, &box));
    const DWORD style = GetWindowLongW(window,GWL_STYLE);
    const DWORD extra = GetWindowLongW(window,GWL_EXSTYLE);
    const DWORD mask = WS_EX_NOACTIVATE | WS_EX_TRANSPARENT | WS_EX_LAYERED;
    CHECK((extra & mask) == mask);
    CHECK(box.left >= bar.bounds.left && box.right < bar.start &&
          box.top >= bar.bounds.top && box.bottom <= bar.bounds.bottom);
    if (child) {
        CHECK((style & WS_CHILD) && !(style & WS_POPUP));
        CHECK(!(extra & WS_EX_TOPMOST));
        CHECK(GetParent(window) == bar.handle && GetAncestor(window,GA_ROOT) == bar.handle);
        CHECK(GetDpiForWindow(window) == GetDpiForWindow(bar.handle));
        CHECK(!FindWindowExW(bar.handle,child,panelClass,nullptr));
    } else {
        CHECK((extra & WS_EX_TOPMOST) && (style & WS_POPUP) && meterAbove(window,bar.handle));
    }
    std::printf("meter = (%ld, %ld, %ld, %ld), pid=%lu, child=%d topmost=%d style=%lx ex=%lx\n",
        box.left,box.top,box.right,box.bottom,pid,!!child,!!(extra & WS_EX_TOPMOST),style,extra);
    checkInk(bar,window,box,verifyDisk);
}

// The only window closed here is the meter's own child. Explorer is left intact.
static void reconnect() {
    live(true);
    if (failures) return;
    auto bar = primaryBar();
    HWND old = FindWindowExW(bar.handle,nullptr,panelClass,nullptr);
    const auto foreground = GetForegroundWindow();
    DWORD owner = 0, panelPid = 0;
    GetWindowThreadProcessId(FindWindowW(controlClass,nullptr),&owner);
    GetWindowThreadProcessId(old,&panelPid);
    if (!old || !owner || owner != panelPid) { CHECK(false); return; }
    CHECK(PostMessageW(old,WM_CLOSE,0,0));
    HWND current = nullptr;
    const auto start = GetTickCount64();
    do {
        Sleep(15);
        current = FindWindowExW(bar.handle,nullptr,panelClass,nullptr);
    } while ((!current || current == old || !IsWindowVisible(current)) && GetTickCount64() - start < 1500);
    std::printf("previous child=%p replacement=%p elapsed=%llums\n",old,current,GetTickCount64()-start);
    CHECK(current && current != old && foreground == GetForegroundWindow());
    Sleep(100);
    live(true);
}

// Reproduce a loss of Z-order without sending mouse input or moving Explorer.
static void occlusion() {
    const Taskbar bar = primaryBar();
    HWND window = FindWindowW(panelClass, nullptr);
    if (!window || !IsWindowVisible(window) || !bar.handle) { CHECK(false); return; }
    const auto foreground = GetForegroundWindow();
    constexpr UINT flags = SWP_NOSIZE | SWP_NOMOVE | SWP_NOACTIVATE | SWP_NOOWNERZORDER;
    LARGE_INTEGER frequency{}, begin{}, end{};
    QueryPerformanceFrequency(&frequency);
    for (int i = 1; i <= 10; ++i) {
        QueryPerformanceCounter(&begin);
        CHECK(SetWindowPos(window, bar.handle, 0,0,0,0, flags));
        const auto start = GetTickCount64();
        while (!meterAbove(window, bar.handle) && GetTickCount64() - start < 500)
            Sleep(1);
        const bool recovered = meterAbove(window, bar.handle);
        QueryPerformanceCounter(&end);
        std::printf("order test %d: restored=%d in %.3fms, same foreground=%d\n", i,
            recovered, (end.QuadPart-begin.QuadPart)*1000.0/frequency.QuadPart,
            GetForegroundWindow() == foreground);
        if (!recovered) SetWindowPos(window, HWND_TOPMOST, 0,0,0,0,flags);
        CHECK(recovered && IsWindowVisible(window));
        CHECK(GetForegroundWindow() == foreground);
        if (!recovered) break;
        Sleep(60);
        CHECK(meterAbove(window, bar.handle));
    }
    live();
}

template<class Match>
static bool waitUntil(Match match, U64 timeoutMs = 1500) {
    const auto start = GetTickCount64();
    do {
        MSG msg;
        while (PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)) DispatchMessageW(&msg);
        if (match()) return true;
        Sleep(2);
    } while (GetTickCount64() - start < timeoutMs);
    return false;
}

// Reproduce the monitor-sized preview host without focusing or covering the desktop.
static void fullscreenTests() {
    const auto instance = GetModuleHandleW(nullptr);
    WNDCLASSW cls{};
    cls.hInstance = instance;
    cls.lpfnWndProc = DefWindowProcW;
    cls.lpszClassName = L"XamlExplorerHostIslandWindow";
    if (!RegisterClassW(&cls)) { CHECK(false); return; }
    const auto makeWindow = [&](const wchar_t* name, int height) {
        return CreateWindowExW(WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW | WS_EX_TRANSPARENT | WS_EX_LAYERED,
            name, L"", WS_POPUP, 0, 0, GetSystemMetrics(SM_CXSCREEN), height,
            nullptr, nullptr, instance, nullptr);
    };
    const auto bar = makeWindow(L"STATIC", 48);
    const auto preview = makeWindow(cls.lpszClassName, GetSystemMetrics(SM_CYSCREEN));
    const auto app = makeWindow(L"STATIC", GetSystemMetrics(SM_CYSCREEN));
    CHECK(bar && preview && app);
    if (bar && preview && app) {
        for (HWND window : {preview,app}) {
            if (!SetLayeredWindowAttributes(window,0,0,LWA_ALPHA)) { CHECK(false); continue; }
            CHECK(SetWindowPos(window,HWND_BOTTOM,0,0,0,0,
                SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW));
            CHECK(IsWindowVisible(window));
        }
        CHECK(!isFullscreen(preview,bar));
        CHECK(isFullscreen(app,bar));
        // A matching class in an unrelated process is still a fullscreen window.
        if (auto shell = FindWindowW(L"Shell_TrayWnd",nullptr))
            CHECK(isFullscreen(preview,shell));
    }
    for (HWND window : {preview,app,bar}) if (window) DestroyWindow(window);
    CHECK(UnregisterClassW(cls.lpszClassName,instance));
}

// Offscreen test parents exercise native clipping and lifetime rules without
// hiding, moving, restarting, or injecting input into the user's shell.
static void hostTest() {
    const auto foreground = GetForegroundWindow();
    const int x = GetSystemMetrics(SM_XVIRTUALSCREEN) + GetSystemMetrics(SM_CXVIRTUALSCREEN) + 100;
    const auto makeHost = [x]() {
        return CreateWindowExW(WS_EX_NOACTIVATE|WS_EX_TOOLWINDOW,L"STATIC",L"",
            WS_POPUP|WS_VISIBLE,x,0,900,84,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
    };
    Display display;
    HWND control = CreateWindowExW(WS_EX_TOOLWINDOW,L"STATIC",L"",WS_POPUP,0,0,0,0,
        nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
    if (!control || !display.start(control)) { CHECK(false); return; }
    HWND host = makeHost();
    CHECK(host);
    auto attach = [&]() {
        RECT r{};
        GetWindowRect(host,&r);
        const auto box = fit(r.left,r.top,84,r.right,168,40,true);
        display.publish({host,box,{20,30,40,50,600,700,true},false,true});
        HWND child = nullptr;
        CHECK(waitUntil([&]{
            child = FindWindowExW(host,nullptr,panelClass,nullptr);
            return child && IsWindowVisible(child);
        }));
        return child;
    };
    HWND first = attach();
    if (first) {
        RECT a{}, b{};
        GetWindowRect(first,&a);
        CHECK(SetWindowPos(host,nullptr,x+40,100,0,0,SWP_NOZORDER|SWP_NOACTIVATE|SWP_NOSIZE));
        GetWindowRect(first,&b);
        CHECK(b.left == a.left+40 && b.top == a.top+100);
        ShowWindow(host,SW_HIDE);
        CHECK(!IsWindowVisible(first));
        ShowWindow(host,SW_SHOWNOACTIVATE);
        CHECK(IsWindowVisible(first));
    }
    DestroyWindow(host);
    CHECK(waitUntil([&]{ return !IsWindow(first); }));
    host = makeHost();
    HWND second = attach();
    CHECK(second && second != first);
    display.publish({});
    CHECK(waitUntil([&]{ return !IsWindow(second); }));
    DestroyWindow(host);
    display.stop();
    DestroyWindow(control);
    CHECK(foreground == GetForegroundWindow());
    std::printf("parent move/hide/show, parent replacement and pause: %d failure(s)\n",failures);
}

static bool findTrayIcon(HWND control, RECT& rect) {
    NOTIFYICONIDENTIFIER id{};
    id.cbSize = sizeof(id);
    id.hWnd = control;
    id.uID = trayId;
    const HRESULT result = Shell_NotifyIconGetRect(&id,&rect);
    std::printf("tray result=0x%lx rect=(%ld,%ld,%ld,%ld)\n",result,rect.left,rect.top,rect.right,rect.bottom);
    if (SUCCEEDED(result) && !IsRectEmpty(&rect)) {
        const int width = rect.right - rect.left, height = rect.bottom - rect.top;
        if (width > 256 || height > 256) return false;
        HDC screen = GetDC(nullptr);
        HDC dc = CreateCompatibleDC(screen);
        HBITMAP bmp = CreateCompatibleBitmap(screen,width,height);
        auto old = SelectObject(dc,bmp);
        int cyan = 0, amber = 0;
        if (BitBlt(dc,0,0,width,height,screen,rect.left,rect.top,SRCCOPY | CAPTUREBLT)) {
            for (int y=0; y<height; ++y) for (int x=0; x<width; ++x) {
                const COLORREF pixel = GetPixel(dc,x,y);
                const auto r = GetRValue(pixel), g = GetGValue(pixel), b = GetBValue(pixel);
                if (r >= 70 && r <= 90 && g >= 186 && g <= 238 && b >= 216) ++cyan;
                if (r >= 245 && g >= 183 && g <= 203 && b >= 70 && b <= 90) ++amber;
            }
        }
        SelectObject(dc,old);
        DeleteObject(bmp);
        DeleteDC(dc);
        ReleaseDC(nullptr,screen);
        std::printf("tray pixels: cyan=%d amber=%d\n",cyan,amber);
    }
    return SUCCEEDED(result);
}

// Send only TaskbarMeter's own callback messages. Do not send system mouse input.
static void trayTest(bool exitAfter) {
    HWND ctl = FindWindowW(controlClass,nullptr);
    RECT icon{};
    if (!ctl || !findTrayIcon(ctl,icon)) { CHECK(false); return; }
    if (exitAfter) {
        CHECK(PostMessageW(ctl,WM_COMMAND,exitProgram,0));
        CHECK(waitUntil([&]{ return !IsWindow(ctl); }));
        CHECK(!findTrayIcon(ctl,icon));
        return;
    }
    auto panel = []() {
        HWND bar = FindWindowW(L"Shell_TrayWnd",nullptr);
        return (bar && FindWindowExW(bar,nullptr,panelClass,nullptr)) || FindWindowW(panelClass,nullptr);
    };
    if (!panel()) { CHECK(false); return; }
    const auto thread = GetWindowThreadProcessId(ctl,nullptr);
    auto menuVisible = [&] {
        GUITHREADINFO state{};
        state.cbSize = sizeof(state);
        return GetGUIThreadInfo(thread,&state) && (state.flags & GUI_INMENUMODE);
    };
    const auto point = MAKELPARAM((icon.left + icon.right) / 2,(icon.top + icon.bottom) / 2);
    CHECK(PostMessageW(ctl,trayCallback,point,MAKELPARAM(WM_CONTEXTMENU,trayId)));
    const bool opened = waitUntil(menuVisible);
    CHECK(opened);
    CHECK(PostMessageW(ctl,WM_CANCELMODE,0,0));
    CHECK(waitUntil([&]{return !menuVisible();}));
    CHECK(PostMessageW(ctl,WM_COMMAND,pauseMonitor,0));
    CHECK(waitUntil([&]{return !panel();}));
    CHECK(PostMessageW(ctl,WM_COMMAND,reloadOptions,0));
    CHECK(PostMessageW(ctl,RegisterWindowMessageW(L"TaskbarCreated"),0,0));
    Sleep(2300);
    CHECK(!panel() && findTrayIcon(ctl,icon));
    CHECK(PostMessageW(ctl,WM_COMMAND,resumeMonitor,0));
    CHECK(waitUntil(panel));
    CHECK(PostMessageW(ctl,trayCallback,point,MAKELPARAM(NIN_SELECT,trayId)));
    CHECK(waitUntil([&]{return !panel();}));
    CHECK(PostMessageW(ctl,trayCallback,point,MAKELPARAM(NIN_SELECT,trayId)));
    CHECK(waitUntil(panel));
    if (!panel()) PostMessageW(ctl,WM_COMMAND,resumeMonitor,0);
    std::printf("menu opened=%d, paused/reloaded/resumed and left-click callback failures=%d\n",opened,failures);
    Sleep(150);
    live();
}

// Exercise the real slider without writing to the running instance's INI.
static void positionPreview() {
    const Taskbar bar = primaryBar();
    const HWND owner = FindWindowW(controlClass, nullptr);
    const HWND panel = FindWindowExW(bar.handle, nullptr, panelClass, nullptr);
    RECT original{};
    if (!owner || !panel || !GetWindowRect(panel,&original) || GetLastActivePopup(owner) != owner) {
        CHECK(false);
        return;
    }
    const auto start = GetTickCount64();
    CHECK(PostMessageW(owner,WM_COMMAND,adjustPosition,0));
    HWND dialog = nullptr, slider = nullptr;
    // Native dialog creation can take longer than the subsequent slider updates.
    CHECK(waitUntil([&] {
        dialog = GetLastActivePopup(owner);
        if (!dialog || GetWindow(dialog,GW_OWNER) != owner || !IsWindowVisible(dialog)) return false;
        slider = GetDlgItem(dialog,IDC_MARGIN);
        return slider != nullptr;
    },10000));
    if (!slider) return;
    std::printf("position dialog ready in %llu ms\n",GetTickCount64()-start);
    const int low = static_cast<int>(SendMessageW(slider,TBM_GETRANGEMIN,0,0));
    const int high = static_cast<int>(SendMessageW(slider,TBM_GETRANGEMAX,0,0));
    const auto moved = [&](int x) {
        return waitUntil([&] {
            RECT current{};
            return GetWindowRect(panel,&current) && current.left == x &&
                current.right - current.left == original.right - original.left && current.right < bar.start;
        });
    };
    const auto key = [&](UINT vk) {
        CHECK(PostMessageW(slider,WM_KEYDOWN,vk,1));
        CHECK(PostMessageW(slider,WM_KEYUP,vk,1));
    };
    if (high > low) {
        key(VK_END);
        CHECK(moved(bar.bounds.left + px(high,bar.dpi)));
        key(VK_LEFT);
        CHECK(moved(bar.bounds.left + px(high-1,bar.dpi)));
        key(VK_HOME);
        CHECK(moved(bar.bounds.left + px(low,bar.dpi)));
    }
    key(VK_ESCAPE);
    CHECK(waitUntil([&] { return !IsWindow(dialog); }));
    if (IsWindow(dialog)) PostMessageW(dialog, WM_CLOSE, 0, 0);
    CHECK(moved(original.left));
    std::printf("slider range=%d..%d DIP, restored x=%ld\n",low,high,original.left);
}

// Measure from another process so the monitor needs no instrumentation or polling.
static void memoryTest(int seconds) {
    DWORD pid = 0;
    GetWindowThreadProcessId(FindWindowW(controlClass,nullptr),&pid);
    HANDLE process = OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ | SYNCHRONIZE,FALSE,pid);
    if (!process) { CHECK(false); return; }
    SIZE_T minimum = 0, maximum = 0;
    DWORD flags = 0;
    CHECK(GetProcessWorkingSetSizeEx(process,&minimum,&maximum,&flags));
    CHECK((flags & QUOTA_LIMITS_HARDWS_MAX_ENABLE) && maximum == 960 * 1024);
    // Layout of PROCESS_MEMORY_COUNTERS_EX2, also available with older SDK headers.
    struct Counters : PROCESS_MEMORY_COUNTERS_EX {
        SIZE_T privateWorkingSet;
        ULONG64 sharedCommit;
    } data{};
    data.cb = sizeof(data);
    HANDLE timer = CreateWaitableTimerExW(nullptr,nullptr,CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,TIMER_ALL_ACCESS);
    LARGE_INTEGER due{};
    due.QuadPart = -10000;
    if (!timer || !SetWaitableTimer(timer,&due,2,nullptr,nullptr,FALSE)) {
        CHECK(false);
    } else {
        const HANDLE handles[] = {process,timer};
        SIZE_T peak = 0, total = 0, samples = 0;
        DWORD initialFaults = 0;
        const auto begin = GetTickCount64();
        do {
            if (!GetProcessMemoryInfo(process,reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&data),sizeof(data))) {
                CHECK(false);
                break;
            }
            if (!samples) initialFaults = data.PageFaultCount;
            peak = std::max(peak,data.privateWorkingSet);
            total += data.privateWorkingSet;
            ++samples;
            if (WaitForMultipleObjects(2,handles,FALSE,1000) != WAIT_OBJECT_0 + 1) { CHECK(false); break; }
        } while (GetTickCount64() - begin < static_cast<U64>(seconds) * 1000);
        std::printf("pid=%lu limit=%zu KiB, %zu samples in %llu ms, private WS mean/peak=%zu/%zu KiB, "
            "private commit=%zu KiB, faults=%lu\n",pid,maximum/1024,samples,GetTickCount64()-begin,
            samples ? total/samples/1024 : 0,peak/1024,data.PrivateUsage/1024,data.PageFaultCount-initialFaults);
        CHECK(samples && peak && peak <= 1'000'000);
    }
    if (timer) CloseHandle(timer);
    CloseHandle(process);
}

static void latency() {
    const auto bar = primaryBar();
    if (!bar.handle) { CHECK(false); return; }
    LARGE_INTEGER f{}, a{}, b{};
    QueryPerformanceFrequency(&f);
    std::array<double, 40> durations{};
    for (auto& delay : durations) {
        DWORD_PTR result = 0;
        QueryPerformanceCounter(&a);
        CHECK(SendMessageTimeoutW(bar.handle,WM_NULL,0,0,SMTO_ABORTIFHUNG | SMTO_BLOCK,200,&result));
        QueryPerformanceCounter(&b);
        delay = (b.QuadPart-a.QuadPart)*1000.0/f.QuadPart;
        Sleep(65);
    }
    std::sort(durations.begin(),durations.end());
    std::printf("taskbar WM_NULL x40: median %.3f ms, p95 %.3f ms, max %.3f ms\n",
        durations[19], durations[37], durations.back());
}

static void sample() {
    Sensors sensors;
    Gpu gpu, reference;
    const auto bar = primaryBar();
    const auto layout = bar.place(widgetsEnabled() ? widgetsGap : edgeGap, gpu.open());
    reference.open(false);
    LARGE_INTEGER a{}, b{}, c{}, freq{};
    QueryPerformanceFrequency(&freq);
    for (int i=0; i<4; ++i) {
        auto now = GetTickCount64();
        QueryPerformanceCounter(&a);
        Reading r = sensors.read(now);
        if (layout.disk) r.disk = sensors.driveC(now);
        QueryPerformanceCounter(&b);
        if (layout.gpu) CHECK(gpu.sample(r,now));
        QueryPerformanceCounter(&c);
        Reading comparison;
        reference.sample(comparison,now);
        std::printf("batch=%d reference=%d%% ",gpu.batched(),comparison.gpu);
        std::printf("cpu=%d ram=%d gpu=%d vram=%d rx=%llu tx=%llu connected=%d sensors=%.3fms gpu=%.3fms\n",
            r.cpu,r.ram,r.gpu,r.vram,r.down,r.up,r.connected,
            (b.QuadPart-a.QuadPart)*1000.0/freq.QuadPart,(c.QuadPart-b.QuadPart)*1000.0/freq.QuadPart);
        if (i == 3) preview(L"preview-live.bmp",layout,lightTheme(),r);
        else Sleep(2000);
    }
}

int wmain(int argc, wchar_t** argv) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    if (argc == 1) {
        calculations();
        diskTests();
        menuTests();
        positionTests();
        renderTests();
    } else if (!wcscmp(argv[1], L"--tray")) {
        trayTest(false);
    } else if (!wcscmp(argv[1], L"--tray-exit")) {
        trayTest(true);
    } else if (!wcscmp(argv[1], L"--tray-status")) {
        RECT icon{};
        CHECK(findTrayIcon(FindWindowW(controlClass,nullptr),icon));
    } else if (!wcscmp(argv[1], L"--live")) {
        live();
    } else if (!wcscmp(argv[1], L"--host")) {
        fullscreenTests();
        hostTest();
    } else if (!wcscmp(argv[1], L"--position")) {
        positionPreview();
    } else if (!wcscmp(argv[1], L"--memory")) {
        memoryTest(argc > 2 ? std::clamp(_wtoi(argv[2]),1,3600) : 10);
    } else if (!wcscmp(argv[1], L"--latency")) {
        latency();
    } else if (!wcscmp(argv[1], L"--updates")) {
        live(true);
        const auto initial = panelSignature;
        for (int i=0; i<3 && !failures && initial==panelSignature; ++i) {
            Sleep(5400);
            live(true);
        }
        CHECK(initial != panelSignature);
        std::printf("value pixels changed=%d\n",initial != panelSignature);
    } else if (!wcscmp(argv[1], L"--child")) {
        live(true);
    } else if (!wcscmp(argv[1], L"--disk")) {
        live(false,true);
    } else if (!wcscmp(argv[1], L"--reconnect")) {
        reconnect();
    } else if (!wcscmp(argv[1], L"--occlusion")) {
        occlusion();
    } else if (!wcscmp(argv[1], L"--sample")) {
        sample();
    } else if (!wcscmp(argv[1], L"--preview")) {
        auto layout = fit(0,0,84,1337,168,widgetsGap,true);
        const Reading demo{12,36,8,21,12500000,1200000,true,{384 * GiB,1024 * GiB}};
        preview(L"preview.bmp", layout, false, demo);
        preview(L"preview-light.bmp", layout, true, {100,80,95,100,999900,100,true,{12 * GiB,512 * GiB}});
        preview(L"preview-small.bmp", fit(0,0,48,640,96,widgetsGap,true),false,
                {12,36,8,21,12500000,1200000,true,{1018 * GiB,1907 * GiB}});
        preview(L"preview-compact.bmp", fit(0,0,84,1337,168,widgetsGap,false),false,demo);
    } else return 2;
    std::printf("%d failure(s)\n",failures);
    return failures ? 1 : 0;
}
