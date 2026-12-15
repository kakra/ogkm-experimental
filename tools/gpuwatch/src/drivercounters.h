// SPDX-License-Identifier: MIT
#pragma once

#include "activity.h"
#include "proccounters.h"
#include "seriesstore.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

// The driver's counter files of the ogkm series (vram_pressure,
// fix_hits) as gpuwatch records them, apart from what a view shows: the
// events per sample, summed over each file's counters and for each
// counter alone, and whether any grew. They belong to the driver, not to
// one GPU.
// How bad an event of a counter is, the least first: no pressure at all,
// only counted for the record (order-0 system memory taken as whole
// pageblocks); a fix of the series taking its path; a back-off; a
// fallback or retry (or a harmless failed unmap); a refused allocation
// or map. Decides the colour in the event strip. Info events are left
// out of the file's sum and activity, so they mark neither the strip nor
// the LED; only their own counter has them.
enum class EventClass { Info, Fix, Backoff, Fallback, Failure };
// By the counter's file and name; unknown names of vram_pressure count
// as fallbacks, those ending in "_fail" as failures.
EventClass eventClass(const std::string &file, const std::string &name);

class DriverCounters
{
public:
    // One line of a file: a fix or an event kind.
    struct Entry
    {
        std::string name;       // "hwmon_read_retry"
        SeriesStore store;      // its events per sample
        // From the latest read: the totals since the module was loaded
        // and the CLOCK_MONOTONIC time of the last hit, 0 for none.
        uint64_t count = 0;
        uint64_t bytes = 0;
        uint64_t last_ns = 0;
    };

    struct Counter
    {
        std::string name;       // the file's, "fix_hits"
        std::string path;
        bool ok = false;        // read at the latest sample
        SeriesStore store;      // events per sample, without Info ones
        Activity activity;      // a counter other than an Info one grew
        CounterSnapshot last;
        bool haveLast = false;
        // The file's lines in their order; one that appears later (another
        // module) is added at the end. Their addresses stay.
        std::vector<std::unique_ptr<Entry>> entries;
        const Entry *entry(const std::string &name) const;
    };

    // The files in dir (normally /proc/driver/nvidia) that can be read
    // now; the others are left out.
    void open(const std::string &dir);
    // In the order of the files; their addresses stay.
    const std::vector<std::unique_ptr<Counter>> &counters() const { return m_counters; }
    // Reads every file, taken at now_ns; interval_ns as for
    // SeriesStore::add().
    void sample(int64_t now_ns, int64_t interval_ns);

private:
    std::vector<std::unique_ptr<Counter>> m_counters;
};
