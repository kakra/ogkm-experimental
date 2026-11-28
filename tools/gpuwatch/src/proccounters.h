// SPDX-License-Identifier: MIT
#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

// Counter files of the ogkm series in /proc/driver/nvidia:
//
//   vram_pressure  # event count bytes last_ns now_ns=<ns>
//   fix_hits       # fix count bytes last_ns now_ns=<ns>
//
// followed by one line per counter: name, count, bytes, CLOCK_MONOTONIC
// time of the last hit in ns. The counters only grow while the module is
// loaded; a sampler differences two reads.

struct CounterReading
{
    std::string name;
    uint64_t count = 0;
    uint64_t bytes = 0;
    uint64_t last_ns = 0;
};

struct CounterSnapshot
{
    int64_t now_ns = 0;     // read time from the header, 0 if missing
    std::vector<CounterReading> counters;   // in file order
};

struct CounterDelta
{
    std::string name;
    uint64_t count = 0;
    uint64_t bytes = 0;
};

// Parse the text of a counter file. Lines that don't fit are skipped;
// returns false if no counter line was found.
bool parseCounterFile(std::string_view text, CounterSnapshot &out);

// Read and parse a counter file. Returns false and sets error if the file
// can't be read or holds no counters.
bool readCounterFile(const std::string &path, CounterSnapshot &out, std::string &error);

// Growth of each counter of cur since prev, in the order of cur. A counter
// that went down (module reloaded) or is new counts from zero.
std::vector<CounterDelta> diffCounters(const CounterSnapshot &prev, const CounterSnapshot &cur);
