// SPDX-License-Identifier: MIT
#include "memstats.h"

#include <cstdlib>
#include <sstream>

namespace memstats {

MemInfo parseMemInfo(const std::string &text)
{
    MemInfo m;
    std::istringstream in(text);
    std::string key;
    double kib = 0;
    std::string unit;
    while (in >> key >> kib) {
        std::getline(in, unit);
        const double gib = kib / (1024.0 * 1024.0);
        if (key == "MemTotal:")
            m.total = gib;
        else if (key == "MemAvailable:")
            m.available = gib;
        else if (key == "MemFree:")
            m.free = gib;
        else if (key == "Cached:")
            m.cached = gib;
        else if (key == "Buffers:")
            m.buffers = gib;
        else if (key == "Shmem:")
            m.shmem = gib;
        else if (key == "Dirty:")
            m.dirty = gib;
        else if (key == "Writeback:")
            m.writeback = gib;
        else if (key == "SwapTotal:")
            m.swapTotal = gib;
        else if (key == "SwapFree:")
            m.swapFree = gib;
    }
    return m;
}

VmStat parseVmStat(const std::string &text)
{
    VmStat v;
    std::istringstream in(text);
    std::string key;
    uint64_t value = 0;
    while (in >> key >> value) {
        if (key == "workingset_refault_file")
            v.refaultFile = value;
        else if (key == "pgmajfault")
            v.majorFaults = value;
        else if (key == "compact_stall")
            v.compactStall = value;
        else if (key == "thp_fault_fallback")
            v.thpFallback = value;
    }
    return v;
}

std::vector<uint64_t> parseBuddyInfo(const std::string &text, const std::string &zone)
{
    // "Node 0, zone   Normal 140793 42878 ..."
    std::vector<uint64_t> blocks;
    std::istringstream lines(text);
    std::string line;
    while (std::getline(lines, line)) {
        std::istringstream in(line);
        std::string node, id, word, name;
        if (!(in >> node >> id >> word >> name) || word != "zone" || name != zone)
            continue;
        uint64_t count = 0;
        for (size_t order = 0; in >> count; ++order) {
            if (blocks.size() <= order)
                blocks.push_back(0);
            blocks[order] += count;
        }
    }
    return blocks;
}

double fragmentationHealth(const std::vector<uint64_t> &blocks, int minOrder)
{
    double all = 0, large = 0;
    for (size_t order = 0; order < blocks.size(); ++order) {
        const double pages = double(blocks[order]) * double(uint64_t(1) << order);
        all += pages;
        if (int(order) >= minOrder)
            large += pages;
    }
    return all > 0 ? 100.0 * large / all : NAN;
}

} // namespace memstats
