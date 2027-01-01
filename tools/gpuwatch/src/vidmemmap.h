// SPDX-License-Identifier: MIT
#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <vector>

// The video memory map of the ogkm series: PMA's frame bitmap of one GPU
// in /proc/driver/nvidia/gpus/<bdf>/ (vidmem_layout, vidmem_bitmap,
// vidmem_stats) and the failed contiguous allocations of the driver
// (/proc/driver/nvidia/pma_contig_fail). See docs/driver-internals.md of
// the repository for the format.
namespace vidmem {

// The planes of the bitmap, in the order of vidmem_layout version 1. A
// frame with neither Unpinned nor Pinned set is free.
enum Plane : uint8_t {
    Unpinned = 1 << 0,
    Pinned = 1 << 1,
    Evicting = 1 << 2,
    Scrubbing = 1 << 3,
    Persistent = 1 << 4,
    NumaReuse = 1 << 5,
    Blacklist = 1 << 6,
};
constexpr int kPlanes = 7;
inline bool isFree(uint8_t frame) { return !(frame & (Unpinned | Pinned)); }

// A region of PMA: its frames from frame 0, at offset in vidmem_bitmap.
struct Region
{
    int id = 0;
    uint64_t base = 0, size = 0, frames = 0, offset = 0, bytes = 0;
};

// vidmem_layout. ok false unless it is version 1 with the seven planes
// in the known order and at least one region.
struct Layout
{
    uint64_t frameSize = 0, chunkFrames = 0, chunkBytes = 0, bitmapBytes = 0;
    std::vector<Region> regions;
    bool ok = false;
};
Layout parseLayout(const std::string &text);

// vidmem_stats: PMA's own sums, read without a scan.
struct Stats
{
    uint64_t totalFrames = 0, freeFrames = 0, total2m = 0, free2m = 0;
    bool ok = false;
};
Stats parseStats(const std::string &text);

// pma_contig_fail: "name value" per line, values decimal or 0x hex.
// Empty if the text has no "count" line.
std::map<std::string, uint64_t> parseContigFail(const std::string &text);

// pma_latency: how long the driver's PMA allocations waited, as counts
// per time bucket since the module was loaded. bounds are the upper
// edges in ns: bucket 0 below bounds[0], bucket k from bounds[k-1] to
// below bounds[k], the last one from the last bound on. A row per phase
// (lock_wait, scan, scrub_ok, scrub_fail, total_ok, total_fail), read
// by name; unknown rows and rows of another length are left out. ok
// only for version 1 with bounds.
struct Latency
{
    bool ok = false;
    std::vector<uint64_t> bounds;
    std::map<std::string, std::vector<uint64_t>> rows;
    size_t buckets() const { return bounds.size() + 1; }
    // The row by name, all zero if missing.
    std::vector<uint64_t> row(const std::string &name) const;
};
Latency parseLatency(const std::string &text);
// The counts of now less those of before, row by row: what happened in
// between. If before is not ok, has other bounds or counted more (a
// reloaded module), now itself.
Latency difference(const Latency &now, const Latency &before);

// The frames of one region: a byte of Plane bits per frame.
struct RegionMap
{
    Region region;
    std::vector<uint8_t> frames;
};

// The regions of vidmem_bitmap, decoded with its layout: each region in
// chunks of chunkFrames frames, the seven planes of a chunk one after the
// other, each ceil(frames / 64) little-endian 64-bit words. Empty if the
// data is shorter than the layout says.
std::vector<RegionMap> decode(const Layout &layout, const std::string &bitmap);

// The free memory of the map. Runs never span regions. 2 MiB blocks are
// counted from each region's frame 0, as PMA counts free_2m_pages.
struct Summary
{
    uint64_t frames = 0, freeFrames = 0;
    uint64_t unpinned = 0, pinned = 0, evicting = 0, scrubbing = 0, blacklist = 0;
    uint64_t runs = 0;              // runs of free frames
    uint64_t largestRun = 0;        // in frames
    int largestRegion = -1;         // index into the maps, -1 without a run
    uint64_t largestStart = 0;      // its first frame in that region
    uint64_t free2m = 0, blocks2m = 0;
    // The same for the 2 MiB blocks aligned in physical memory, as PMA
    // aligns an allocation of 2 MiB pages: those of each region whose
    // address (region base + frame * frame size) is a multiple of 2 MiB.
    // They differ from the blocks above when a region's base is not.
    uint64_t free2mAligned = 0, blocks2mAligned = 0;
    // Runs by size: bucket i holds the runs of 2^i to 2^(i+1) - 1
    // frames, their number and their frames.
    std::vector<uint64_t> bucketRuns, bucketFrames;
    // Share of the free memory outside the largest run: 0 when all of it
    // is one run (or nothing is free), towards 1 the more it is split.
    double fragmentation() const;
};
Summary summarize(const std::vector<RegionMap> &maps, uint64_t frameSize);

// The blocks of blockFrames frames of a region lie on multiples of
// blockFrames * frameSize in physical memory, as PMA aligns allocations
// of that page size: a region whose base is not on such a boundary
// starts with a partial block of lead frames up to the first one (the
// last block may be partial too). lead is 0 for an aligned base.
uint32_t leadFrames(const RegionMap &map, uint64_t frameSize, uint32_t blockFrames);
// The first frame of block in the region, and the block of a frame.
uint64_t blockStart(uint64_t block, uint32_t blockFrames, uint32_t lead);
uint64_t blockOf(uint64_t frame, uint32_t blockFrames, uint32_t lead);

// One block of a region: how many frames it has (fewer than blockFrames
// at the region's edges), how many are used, and of those, how many are
// unpinned, evicting or scrubbing; blacklisted frames.
struct Block
{
    uint32_t frames = 0, used = 0, unpinned = 0, evicting = 0, scrubbing = 0, blacklist = 0;
};
std::vector<Block> blocks(const RegionMap &map, uint32_t blockFrames, uint32_t lead = 0);

// How badly a used island, a run of used frames, splits the free memory
// around it, 0..1: the smaller of the free runs on either side (left,
// right; 0 at the region's edge), as a share of it and the island, times
// how large that run is on a log scale from one frame to 16384 (1 GiB of
// 64 KiB frames). A single frame between two runs of 100 MiB is hot
// (0.76), a large allocation between them or an island packed against
// other used memory is cold.
double islandHeat(uint64_t island, uint64_t left, uint64_t right);
// Per block of blockFrames, the heat of the hottest island in it; 0 for
// a free block.
std::vector<float> blockHeat(const RegionMap &map, uint32_t blockFrames, uint32_t lead = 0);

// A generalized Hilbert curve ("gilbert") through a rectangle of any
// width and height: per step the cell it visits, as y * width + x. It
// starts at the top left and ends on the right. Each cell is visited
// once; steps go to a neighbouring cell, with at most a diagonal one
// where both sides are odd.
std::vector<uint32_t> hilbertCurve(uint32_t width, uint32_t height);

// The run of free frames at frame of map: its first frame and length, or
// a length of 0 if the frame is used.
struct Run
{
    uint64_t start = 0, length = 0;
};
Run runAt(const RegionMap &map, uint64_t frame);

// The blocks whose used frames changed between two snapshots, per region
// and block, with whether more frames are used now. None if the regions
// or their blocks differ in number (another layout).
struct Change
{
    size_t region = 0, block = 0;
    bool allocated = false;
};
std::vector<Change> changes(const std::vector<std::vector<Block>> &before,
                            const std::vector<std::vector<Block>> &after);

} // namespace vidmem
