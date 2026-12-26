#pragma once
#include "core.h"
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <iphlpapi.h>
#include <array>

namespace meter {
class EngineQuery;
class Gpu {
    EngineQuery* query = nullptr;
    LUID adapter{};
    std::array<U64, 64> running{};
    std::array<ULONG, 32> localSegments{};
    ULONG nodes = 0, segments = 0;
    U64 capacity = 0, previous = 0;
public:
    Gpu() = default;
    ~Gpu() { close(); }
    Gpu(const Gpu&) = delete;
    Gpu& operator=(const Gpu&) = delete;
    bool open(bool preferBatch = true);
    void reset() { previous = 0; }
    void close();
    bool sample(Reading& out, U64 now);
    bool available() const { return nodes > 0; }
    bool batched() const { return query != nullptr; }
};

class Sensors {
    struct Link {
        NET_LUID id{};
        Traffic last{};
        bool primed = false;
    };
    std::array<Link, 16> links{};
    unsigned count = 0;
    U64 nextScan = 0;
    DiskSpace disk{};
    U64 nextDisk = 0;
    CpuTimes lastCpu{};
    bool cpuPrimed = false;
    void scan(U64 now);
    void network(Reading& out, U64 now);
public:
    void reset();
    Reading read(U64 now);
    DiskSpace driveC(U64 now);
};
} // namespace meter
