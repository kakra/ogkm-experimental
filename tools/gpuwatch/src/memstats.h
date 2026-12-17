// SPDX-License-Identifier: MIT
#pragma once

#include <cmath>
#include <cstdint>
#include <map>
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
    // Pages read back from swap: from a swap device (pswpin), from zswap
    // (zswpin), and anonymous pages evicted lately and needed again
    // (workingset_refault_anon). A cgroup's memory.stat has the same
    // format, without pswpin.
    uint64_t swapIn = 0, zswapIn = 0, refaultAnon = 0;
    bool ok = false;                // one of them found: the read worked
};
VmStat parseVmStat(const std::string &text);

// Pages per second read back from swap, of a cgroup (memory.stat:
// workingset_refault_anon and zswpin) or of the system (/proc/vmstat:
// pswpin and zswpin): a game whose memory runs short reads its own pages
// back, one whose disk is slow reads files.
class SwapIns
{
public:
    // file: a memory.stat (cgroup true) or /proc/vmstat; empty for none.
    void setPath(std::string file, bool cgroup);
    const std::string &path() const { return m_path; }
    // The rate since the sample before; NaN on the first, without a file
    // or where it cannot be read.
    double sample(int64_t now_ns);

private:
    std::string m_path;
    bool m_cgroup = false;
    uint64_t m_last = 0;
    int64_t m_lastNs = 0;
};

// Free blocks per order (2^order pages) of one zone in /proc/buddyinfo,
// summed over the nodes; empty if the zone is missing.
std::vector<uint64_t> parseBuddyInfo(const std::string &text, const std::string &zone = "Normal");
// The same per NUMA node, by node number; nodes without the zone are
// missing.
std::map<int, std::vector<uint64_t>> parseBuddyInfoNodes(const std::string &text,
                                                         const std::string &zone = "Normal");

// The share of free memory in blocks of at least minOrder (9: 2 MiB, a
// huge page, with 4 KiB pages), in %: low means free memory is in small
// pieces, and large allocations and huge pages have to wait for
// compaction. NaN without free memory.
constexpr int kHealthyOrder = 9;
double fragmentationHealth(const std::vector<uint64_t> &blocks, int minOrder = kHealthyOrder);

// PAGE_ALLOC_COSTLY_ORDER: up to 8 pages (32 KiB) the kernel tries hard
// to allocate, with reclaim and compaction; driver and network buffers
// and kernel stacks are there. Free memory in blocks of this order and
// above is what such allocations find.
constexpr int kCostlyOrder = 3;
// Free pages in blocks of at least minOrder.
uint64_t freePagesFrom(const std::vector<uint64_t> &blocks, int minOrder);

// The free pages and watermarks of one zone in /proc/zoneinfo, summed
// over the nodes: with its free pages below low kswapd reclaims in the
// background, below min an allocation reclaims itself. An allocation of
// a higher order also needs a free block of that order (since Linux 4.4
// the watermark check looks for one rather than subtracting the smaller
// blocks); without, it compacts. ok false if the zone is missing.
struct Watermarks
{
    uint64_t free = 0, min = 0, low = 0, high = 0;
    bool ok = false;
};
Watermarks parseZoneWatermarks(const std::string &text, const std::string &zone = "Normal");
// The same per NUMA node, by node number.
std::map<int, Watermarks> parseZoneWatermarksNodes(const std::string &text, const std::string &zone = "Normal");

// The NVIDIA driver's system memory (ogkm series, /proc/driver/nvidia/sysmem),
// in OS pages: what it has allocated right now per caching type (cached,
// write-combined, uncached) from the header, and the freed pages its page
// pools keep for reuse, cached and uncached, summed over the nodes and
// orders, with the cap of the uncached pools (0 without them), and the
// free pageblocks it keeps in reserve for large allocations with their
// target (0 without the reserve) and the part of them taken from CMA (0
// without CMA or with an older driver), and the pageblocks of its arena
// for small allocations, of them handed out, and its limit (0 with the
// arena off or an older driver). The arena's lines per caching type are
// not pools and are skipped. ok false if the text has neither the header
// nor a pool line.
//
//   # pool node order pages uncached_limit_pages=65536 used_cached_pages=A used_wc_pages=B used_uc_pages=C
//     reserve_pages=R reserve_target_pages=T reserve_cma_pages=M
//     arena_pages=P arena_used_pages=U arena_limit_pages=L        (one line in the file)
//   cached 0 0 1024
//   uncached 0 0 512
//   arena_cached 0 9 2048
//   arena_uncached 0 9 512
struct DriverSysmem
{
    uint64_t usedCached = 0, usedWc = 0, usedUc = 0;
    uint64_t poolCached = 0, poolUncached = 0, uncachedLimit = 0;
    uint64_t reserve = 0, reserveTarget = 0, reserveCma = 0;
    uint64_t arena = 0, arenaUsed = 0, arenaLimit = 0;
    bool ok = false;
};
DriverSysmem parseDriverSysmem(const std::string &text);
// OS pages (of this system's page size) in MiB.
double pagesToMiB(uint64_t pages);

} // namespace memstats
