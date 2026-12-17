// SPDX-License-Identifier: MIT
#pragma once

#include "memstats.h"
#include "pressure.h"

#include <cstdint>
#include <deque>
#include <memory>
#include <string>
#include <vector>

class SeriesStore;

// The system's memory as gpuwatch records it, apart from what a window
// shows: use from /proc/meminfo, faults and compaction from /proc/vmstat,
// the free blocks from /proc/buddyinfo, the memory pressure, and the
// NVIDIA driver's system memory and page pools where the driver has the
// file.
class MemoryChannel
{
public:
    // proc is the root of procfs.
    explicit MemoryChannel(const std::string &proc = "/proc");
    ~MemoryChannel();
    MemoryChannel(const MemoryChannel &) = delete;
    MemoryChannel &operator=(const MemoryChannel &) = delete;

    // Reads everything and adds the values taken at now_ns to the stores;
    // interval_ns as for SeriesStore::add().
    void sample(int64_t now_ns, int64_t interval_ns);

    // The latest readings (GiB in MemInfo), the free blocks per order.
    // With more than one NUMA node, the free blocks, fragmentation(),
    // level(), watermarks() and costlyFreePages() are those of the node
    // worst off: an allocation that fails or falls back on one node does
    // so even when another has plenty, and a sum would hide it.
    const memstats::MemInfo &info() const { return m_info; }
    const std::vector<uint64_t> &buddy() const { return m_buddy; }
    // NUMA nodes with a Normal zone, and the one the figures above are of.
    int nodeCount() const { return m_nodeCount; }
    int node() const { return m_node; }
    // Cache refaults per second since the last sample, NaN on the first.
    double refaults() const { return m_refaults; }
    // Free memory not in blocks of the costly order (32 KiB) or more, %;
    // high is bad. Whether any 2 MiB block is free, for huge pages.
    double fragmentation() const { return m_fragmentation; }
    bool hugeBlocks() const { return m_hugeBlocks; }
    // The Normal zone as its allocations see it: Low with its free pages
    // below the low watermark (kswapd reclaims), Min below min
    // (allocations reclaim themselves) or without a free block of the
    // costly order (allocations up to 32 KiB compact themselves).
    enum class Level { Ok, Low, Min };
    Level level() const { return m_level; }
    const memstats::Watermarks &watermarks() const { return m_watermarks; }
    uint64_t costlyFreePages() const { return m_costlyFree; }
    // Share of the time stalled on memory since the last sample, 0..1.
    const PressureSource::Share &pressure() const { return m_pressure; }
    // Over the last 10 s: compaction stalls and THP fallbacks per second,
    // and whether swap grew.
    double compactRate() const { return m_compactRate; }
    double thpRate() const { return m_thpRate; }
    bool swapGrows() const { return m_swapGrows; }
    // The NVIDIA driver's system memory (driver/nvidia/sysmem of the ogkm
    // series): whether the file was there when the channel was made, and
    // the latest reading, ok false if it failed.
    bool hasDriverSysmem() const { return !m_sysmemPath.empty(); }
    const memstats::DriverSysmem &driverSysmem() const { return m_sysmem; }

    // GiB
    SeriesStore *used() const { return m_used.get(); }
    SeriesStore *total() const { return m_total.get(); }
    SeriesStore *available() const { return m_available.get(); }
    SeriesStore *cache() const { return m_cache.get(); }
    SeriesStore *free() const { return m_free.get(); }
    SeriesStore *swap() const { return m_swap.get(); }
    // Dirty and writeback, MiB
    SeriesStore *dirty() const { return m_dirty.get(); }
    // The NVIDIA driver's system memory in use, by caching type, in its
    // page pools, in its pageblock reserve and in its arena for small
    // allocations (held, and of it handed out), MiB; NaN while the file
    // can't be read
    SeriesStore *driverCached() const { return m_driverCached.get(); }
    SeriesStore *driverWc() const { return m_driverWc.get(); }
    SeriesStore *driverUc() const { return m_driverUc.get(); }
    SeriesStore *poolCached() const { return m_poolCached.get(); }
    SeriesStore *poolUncached() const { return m_poolUncached.get(); }
    SeriesStore *blockReserve() const { return m_blockReserve.get(); }
    SeriesStore *arena() const { return m_arena.get(); }
    SeriesStore *arenaUsed() const { return m_arenaUsed.get(); }
    // Per second
    SeriesStore *refaultStore() const { return m_refaultStore.get(); }
    SeriesStore *majorFaults() const { return m_majorFaults.get(); }
    SeriesStore *compactStalls() const { return m_compactStalls.get(); }
    SeriesStore *thpFallbacks() const { return m_thpFallbacks.get(); }
    // %
    SeriesStore *fragmentationStore() const { return m_fragStore.get(); }
    SeriesStore *pressureSome() const { return m_pressureSome.get(); }
    SeriesStore *pressureFull() const { return m_pressureFull.get(); }

private:
    std::string m_proc;
    std::string m_sysmemPath;
    memstats::DriverSysmem m_sysmem;
    memstats::MemInfo m_info;
    memstats::VmStat m_lastVm;
    int64_t m_lastVmNs = 0;
    std::vector<uint64_t> m_buddy;
    int m_nodeCount = 0, m_node = 0;
    PressureSource m_pressureSource;
    PressureSource::Share m_pressure;
    double m_refaults = NAN, m_fragmentation = NAN;
    bool m_hugeBlocks = false;
    Level m_level = Level::Ok;
    memstats::Watermarks m_watermarks;
    uint64_t m_costlyFree = 0;
    double m_compactRate = 0, m_thpRate = 0;
    bool m_swapGrows = false;
    // (time, swap used GiB, compact stalls, THP fallbacks), the last 10 s
    struct Point
    {
        int64_t t;
        double swap;
        uint64_t compact, thp;
    };
    std::deque<Point> m_history;
    std::unique_ptr<SeriesStore> m_used, m_total, m_available, m_cache, m_free, m_swap, m_dirty, m_refaultStore,
        m_majorFaults, m_compactStalls, m_thpFallbacks, m_fragStore, m_pressureSome, m_pressureFull, m_driverCached,
        m_driverWc, m_driverUc, m_poolCached, m_poolUncached, m_blockReserve, m_arena, m_arenaUsed;
};
