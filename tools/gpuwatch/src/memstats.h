// SPDX-License-Identifier: MIT
#pragma once

#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

// The system's memory from procfs: how much is used and cached
// (/proc/meminfo), how the page cache and the allocator fare
// (/proc/vmstat), and how fragmented free memory is (/proc/buddyinfo).
namespace memstats {

// /proc/meminfo, in GiB.
struct MemInfo
{
    double total = NAN, available = NAN, free = NAN;
    double cached = NAN, buffers = NAN, shmem = NAN;
    double dirty = NAN, writeback = NAN;
    double swapTotal = NAN, swapFree = NAN;
    // Used: what is not available, so without the caches the kernel can
    // drop.
    double used() const { return total - available; }
    // The page cache, without shared memory (tmpfs, shm), which counts as
    // Cached but can't be dropped.
    double cache() const { return cached + buffers - shmem; }
    double swapUsed() const { return swapTotal - swapFree; }
};
MemInfo parseMemInfo(const std::string &text);

// The counters of /proc/vmstat gpuwatch takes, 0 where missing.
struct VmStat
{
    uint64_t refaultFile = 0;       // workingset_refault_file: evicted cache pages read again
    uint64_t majorFaults = 0;       // pgmajfault
    uint64_t compactStall = 0;      // allocations that had to compact memory first
    uint64_t thpFallback = 0;       // thp_fault_fallback: no huge page for a fault
};
VmStat parseVmStat(const std::string &text);

// Free blocks per order (2^order pages) of one zone in /proc/buddyinfo,
// summed over the nodes; empty if the zone is missing.
std::vector<uint64_t> parseBuddyInfo(const std::string &text, const std::string &zone = "Normal");

// The share of free memory in blocks of at least minOrder (9: 2 MiB, a
// huge page, with 4 KiB pages), in %: low means free memory is in small
// pieces, and large allocations and huge pages have to wait for
// compaction. NaN without free memory.
constexpr int kHealthyOrder = 9;
double fragmentationHealth(const std::vector<uint64_t> &blocks, int minOrder = kHealthyOrder);

} // namespace memstats
