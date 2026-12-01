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
// events per sample, summed over each file's counters, and whether any
// grew. They belong to the driver, not to one GPU.
class DriverCounters
{
public:
    struct Counter
    {
        std::string name;       // the file's, "fix_hits"
        std::string path;
        bool ok = false;        // read at the latest sample
        SeriesStore store;      // events per sample
        Activity activity;      // a counter grew
        CounterSnapshot last;
        bool haveLast = false;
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
