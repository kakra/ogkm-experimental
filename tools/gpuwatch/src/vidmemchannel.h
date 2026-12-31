// SPDX-License-Identifier: MIT
#pragma once

#include "seriesstore.h"
#include "vidmemmap.h"

#include <cstdint>
#include <map>
#include <string>
#include <vector>

// The video memory map of one GPU as gpuwatch records it (ogkm series,
// /proc/driver/nvidia/gpus/<bdf>/vidmem_*): the latest snapshot of the
// map with its summary, and over time the free memory, the largest free
// run and the fragmentation. Reading the whole bitmap of a 12 GiB card
// holds PMA's spinlock for about 12 µs in all; gpuwatch reads it once a
// second.
class VidmemChannel
{
public:
    // dir: the GPU's directory in procfs. false if its vidmem_layout cannot
    // be read or has another format; the channel then stays unavailable.
    bool open(const std::string &dir);
    bool available() const { return m_available; }

    // Reads vidmem_stats, the layout and the bitmap, taken at now_ns;
    // interval_ns as for SeriesStore::add(). A failed read (the GPU lost
    // or in a reset) keeps the last snapshot and adds gaps.
    void sample(int64_t now_ns, int64_t interval_ns);

    // Whether the latest read succeeded, and why not.
    bool ok() const { return m_ok; }
    const std::string &error() const { return m_error; }
    // The latest snapshot read, and when (CLOCK_MONOTONIC, 0 for none).
    const vidmem::Layout &layout() const { return m_layout; }
    const std::vector<vidmem::RegionMap> &maps() const { return m_maps; }
    const vidmem::Summary &summary() const { return m_summary; }
    const vidmem::Stats &stats() const { return m_stats; }
    int64_t snapshotNs() const { return m_snapshotNs; }
    // Counts up with every new snapshot, for views that redraw on change.
    uint64_t generation() const { return m_generation; }

    // In MiB: the free memory (vidmem_stats) and the largest free run
    // (bitmap); the fragmentation 0..1 (vidmem::Summary::fragmentation()).
    const SeriesStore &freeStore() const { return m_free; }
    const SeriesStore &largestStore() const { return m_largest; }
    const SeriesStore &fragmentationStore() const { return m_fragmentation; }

private:
    std::string m_dir;
    bool m_available = false, m_ok = false;
    std::string m_error;
    vidmem::Layout m_layout;
    std::vector<vidmem::RegionMap> m_maps;
    vidmem::Summary m_summary;
    vidmem::Stats m_stats;
    int64_t m_snapshotNs = 0;
    uint64_t m_generation = 0;
    SeriesStore m_free, m_largest, m_fragmentation;
};

// The driver's failed contiguous VRAM allocations (ogkm series,
// /proc/driver/nvidia/pma_contig_fail), for all GPUs: the latest values
// and, per sample, how many failed because the free memory was split
// (frag_fail) while enough was free in total.
class ContigFail
{
public:
    // false without the file.
    bool open(const std::string &path);
    bool available() const { return m_available; }
    void sample(int64_t now_ns, int64_t interval_ns);
    // The latest values by name, empty before the first read.
    const std::map<std::string, uint64_t> &values() const { return m_values; }
    uint64_t value(const std::string &name) const;
    // frag_fail events per sample.
    const SeriesStore &fragStore() const { return m_frag; }

private:
    std::string m_path;
    bool m_available = false, m_haveLast = false;
    std::map<std::string, uint64_t> m_values;
    SeriesStore m_frag;
};
