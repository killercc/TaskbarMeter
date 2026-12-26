#include "sensors.h"
#include <winternl.h>
#include <d3dkmthk.h>
#include <perflib.h>
#include <vector>

namespace meter {
// Windows' GPU Engine provider, counter 1 = Running Time in 100 ns units.
// A single local query avoids repeatedly asking the display driver for node clocks.
class EngineQuery {
    struct Entry {
        ULONG instance;
        U64 ticks;
        bool operator<(const Entry& other) const { return instance < other.instance; }
    };
    HANDLE handle = nullptr;
    std::vector<BYTE> buffer;
    std::vector<Entry> last, current;
    wchar_t prefix[64]{};
    size_t prefixLength = 0;

    const PERF_MULTI_INSTANCES* read() {
        DWORD used = 0;
        for (;;) {
            auto header = reinterpret_cast<PERF_DATA_HEADER*>(buffer.data());
            auto result = PerfQueryCounterData(handle, header, static_cast<DWORD>(buffer.size()), &used);
            if (result == ERROR_NOT_ENOUGH_MEMORY || result == ERROR_MORE_DATA) {
                if (used <= buffer.size() || used > 2 * 1024 * 1024) return nullptr;
                // The previous query is disposable. Avoid copying it when growing.
                std::vector<BYTE>(used + 4096).swap(buffer);
                continue;
            }
            constexpr auto head = sizeof(PERF_DATA_HEADER) + sizeof(PERF_COUNTER_HEADER);
            if (result || used < head + sizeof(PERF_MULTI_INSTANCES) || header->dwNumCounters != 1)
                return nullptr;
            const auto block = reinterpret_cast<const PERF_COUNTER_HEADER*>(header + 1);
            if (block->dwStatus || block->dwType != PERF_MULTIPLE_INSTANCES) return nullptr;
            const auto items = reinterpret_cast<const PERF_MULTI_INSTANCES*>(block + 1);
            if (items->dwTotalSize < sizeof(*items) || items->dwTotalSize > used - head)
                return nullptr;
            return items;
        }
    }

public:
    ~EngineQuery() { if (handle) PerfCloseQueryHandle(handle); }

    bool open(LUID id) {
        constexpr GUID engineSet{0x978c167d, 0x4764, 0x4d9c, {0x98,0x24,0x14,0x74,0x73,0x51,0xdc,0x81}};
        struct {
            PERF_COUNTER_IDENTIFIER counter;
            wchar_t wildcard[4];
        } request{};
        request.counter.CounterSetGuid = engineSet;
        request.counter.Size = sizeof(request);
        request.counter.CounterId = 1;
        request.counter.InstanceId = MAXDWORD;
        request.wildcard[0] = L'*';
        if (PerfOpenQueryHandle(nullptr, &handle) != ERROR_SUCCESS ||
            PerfAddCounters(handle, &request.counter, sizeof(request)) || request.counter.Status)
            return false;
        swprintf_s(prefix, L"_luid_0x%08lX_0x%08lX_phys_0_eng_", static_cast<DWORD>(id.HighPart), id.LowPart);
        prefixLength = wcslen(prefix);
        buffer.resize(16 * 1024);
        last.reserve(128);
        current.reserve(128);
        return true;
    }

    bool sample(U64& busy) {
        const auto data = read();
        if (!data) return false;
        std::array<U64, 64> engines{};
        const BYTE* ptr = reinterpret_cast<const BYTE*>(data + 1);
        const BYTE* end = reinterpret_cast<const BYTE*>(data) + data->dwTotalSize;
        current.clear();
        bool matched = false;
        for (ULONG i = 0; i < data->dwInstances; ++i) {
            if (size_t(end - ptr) < sizeof(PERF_INSTANCE_HEADER)) return false;
            const auto inst = reinterpret_cast<const PERF_INSTANCE_HEADER*>(ptr);
            if (inst->Size < sizeof(*inst) + sizeof(wchar_t) || inst->Size > size_t(end - ptr))
                return false;
            ptr += inst->Size;
            if (size_t(end - ptr) < sizeof(PERF_COUNTER_DATA)) return false;
            const auto counter = reinterpret_cast<const PERF_COUNTER_DATA*>(ptr);
            if (counter->dwDataSize != sizeof(U64) || counter->dwSize < sizeof(*counter) + sizeof(U64)
                || counter->dwSize > size_t(end - ptr)) return false;
            ptr += counter->dwSize;
            const wchar_t* name = reinterpret_cast<const wchar_t*>(inst + 1);
            const auto chars = (inst->Size - sizeof(*inst)) / sizeof(wchar_t);
            if (name[chars - 1] != 0) return false;
            const wchar_t* node = wcsstr(name, prefix);
            if (!node) continue;
            node += prefixLength;
            if (*node < L'0' || *node > L'9') continue;
            unsigned index = 0;
            while (*node >= L'0' && *node <= L'9') {
                index = index * 10 + (*node++ - L'0');
                if (index >= engines.size()) return false;
            }
            matched = true;
            const U64 time = *reinterpret_cast<const U64*>(counter + 1);
            if (!time) continue;
            const Entry value{inst->InstanceId, time};
            current.push_back(value);
            auto it = std::lower_bound(last.begin(), last.end(), value);
            // Track each instance independently. Exiting processes must not subtract
            // their cumulative runtime from a still-active process on the same node.
            if (it != last.end() && it->instance == value.instance && time >= it->ticks)
                engines[index] += time - it->ticks;
            else
                engines[index] += time;
        }
        if (!matched) return false;
        std::sort(current.begin(), current.end());
        last.swap(current);
        busy = *std::max_element(engines.begin(), engines.end());
        return true;
    }
};

void Gpu::close() {
    delete query;
    query = nullptr;
    nodes = segments = 0;
    capacity = previous = 0;
}

// Query Windows' existing WDDM counters. No rendering device or vendor DLL is needed.
bool Gpu::open(bool preferBatch) {
    close();
    MONITORINFOEXW monitor{};
    monitor.cbSize = sizeof(monitor);
    if (!GetMonitorInfoW(MonitorFromPoint({0, 0}, MONITOR_DEFAULTTOPRIMARY), &monitor))
        return false;
    D3DKMT_OPENADAPTERFROMGDIDISPLAYNAME open{};
    wcscpy_s(open.DeviceName, monitor.szDevice);
    if (D3DKMTOpenAdapterFromGdiDisplayName(&open) != 0) return false;
    adapter = open.AdapterLuid;
    D3DKMT_CLOSEADAPTER release{open.hAdapter};
    if (D3DKMTCloseAdapter(&release) != 0) return false;

    D3DKMT_QUERYSTATISTICS q{};
    q.AdapterLuid = adapter;
    q.Type = D3DKMT_QUERYSTATISTICS_ADAPTER;
    if (D3DKMTQueryStatistics(&q) != 0) return false;
    const auto nodeCount = q.QueryResult.AdapterInformation.NodeCount;
    const auto segmentCount = q.QueryResult.AdapterInformation.NbSegments;
    if (!nodeCount || nodeCount > running.size() || segmentCount > localSegments.size())
        return false;
    for (ULONG i = 0; i < segmentCount; ++i) {
        q.Type = D3DKMT_QUERYSTATISTICS_SEGMENT;
        q.QuerySegment.SegmentId = i;
        if (D3DKMTQueryStatistics(&q) != 0) return false;
        const auto& seg = q.QueryResult.SegmentInformation;
        if (!seg.Aperture && seg.CommitLimit && seg.CommitLimit != UINT64_MAX) {
            localSegments[segments++] = i;
            capacity += seg.CommitLimit;
        }
    }
    if (!capacity) return false;
    nodes = nodeCount;
    if (preferBatch) {
        query = new EngineQuery;
        if (!query->open(adapter)) {
            delete query;
            query = nullptr;
        }
    }
    return true;
}

bool Gpu::sample(Reading& out, U64 now) {
    if (!nodes) return false;
    D3DKMT_QUERYSTATISTICS q{};
    q.AdapterLuid = adapter;
    U64 busy = 0, bytes = 0;
    bool continuous = previous != 0 && previous < now;
    const auto elapsed = now - previous;
    previous = 0;
    if (query && !query->sample(busy)) {
        delete query;
        query = nullptr;
        continuous = false;
    }
    q.Type = D3DKMT_QUERYSTATISTICS_NODE;
    for (ULONG i = 0; !query && i < nodes; ++i) {
        q.QueryNode.NodeId = i;
        if (D3DKMTQueryStatistics(&q) != 0) return false;
        const U64 current = q.QueryResult.NodeInformation.GlobalInformation.RunningTime.QuadPart;
        if (current < running[i]) continuous = false;
        if (continuous) busy = std::max(busy, current - running[i]);
        running[i] = current;
    }
    q.Type = D3DKMT_QUERYSTATISTICS_SEGMENT;
    for (ULONG i = 0; i < segments; ++i) {
        q.QuerySegment.SegmentId = localSegments[i];
        if (D3DKMTQueryStatistics(&q) != 0) return false;
        bytes += q.QueryResult.SegmentInformation.BytesResident;
    }
    // Node running times use 100 ns ticks. Report the busiest engine, not their sum.
    if (continuous) out.gpu = engineUsage(busy, elapsed);
    out.vram = percent(std::min(bytes, capacity), capacity);
    previous = now;
    return true;
}
} // namespace meter
