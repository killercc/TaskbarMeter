#include "sensors.h"

namespace meter {
static U64 ticks(FILETIME ft) {
    return (static_cast<U64>(ft.dwHighDateTime) << 32) | ft.dwLowDateTime;
}

void Sensors::reset() {
    cpuPrimed = false;
    count = 0;
    nextScan = 0;
}

void Sensors::scan(U64 now) {
    PMIB_IF_TABLE2 table = nullptr;
    nextScan = now + 30000;
    if (GetIfTable2Ex(MibIfTableNormalWithoutStatistics, &table) != NO_ERROR) {
        nextScan = now + 5000;
        return;
    }
    const auto previous = links;
    const unsigned oldCount = count;
    count = 0;
    for (ULONG i = 0; i < table->NumEntries && count < links.size(); ++i) {
        const auto& row = table->Table[i];
        if (!row.InterfaceAndOperStatusFlags.HardwareInterface ||
            row.OperStatus != IfOperStatusUp ||
            row.Type == IF_TYPE_SOFTWARE_LOOPBACK || row.Type == IF_TYPE_TUNNEL)
            continue;
        Link& link = links[count++];
        link = {row.InterfaceLuid, {}, false};
        for (unsigned j = 0; j < oldCount; ++j)
            if (previous[j].id.Value == link.id.Value) link = previous[j];
    }
    FreeMibTable(table);
    if (!count) nextScan = now + 5000;
}

void Sensors::network(Reading& out, U64 now) {
    if (now >= nextScan) scan(now);
    for (unsigned i = 0; i < count; ++i) {
        auto& link = links[i];
        MIB_IF_ROW2 row{};
        row.InterfaceLuid = link.id;
        if (GetIfEntry2(&row) != NO_ERROR || row.OperStatus != IfOperStatusUp) {
            link.primed = false;
            nextScan = 0;
            continue;
        }
        Traffic cur{now, row.InOctets, row.OutOctets};
        if (link.primed) addTraffic(link.last, cur, out);
        link.primed = true;
        link.last = cur;
    }
}

DiskSpace Sensors::driveC(U64 now) {
    if (now >= nextDisk) {
        ULARGE_INTEGER available{}, total{};
        disk = {};
        if (GetDiskFreeSpaceExW(L"C:\\", &available, &total, nullptr))
            disk = {available.QuadPart, total.QuadPart};
        nextDisk = now + 30000;
    }
    return disk;
}

Reading Sensors::read(U64 now) {
    Reading out;
    FILETIME idle{}, kernel{}, user{};
    if (GetSystemTimes(&idle, &kernel, &user)) {
        CpuTimes cur{ticks(idle), ticks(kernel), ticks(user)};
        if (cpuPrimed) out.cpu = cpuUsage(lastCpu, cur);
        lastCpu = cur;
        cpuPrimed = true;
    }
    MEMORYSTATUSEX mem{};
    mem.dwLength = sizeof(mem);
    if (GlobalMemoryStatusEx(&mem))
        out.ram = percent(mem.ullTotalPhys - mem.ullAvailPhys, mem.ullTotalPhys);
    network(out, now);
    return out;
}
} // namespace meter
