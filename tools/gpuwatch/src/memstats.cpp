// SPDX-License-Identifier: MIT
#include "memstats.h"

#include <algorithm>

#include <cstdlib>
#include <fstream>
#include <sstream>

#include <unistd.h>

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
        else if (key == "pswpin")
            v.swapIn = value;
        else if (key == "zswpin")
            v.zswapIn = value;
        else if (key == "workingset_refault_anon")
            v.refaultAnon = value;
        else
            continue;
        v.ok = true;
    }
    return v;
}

void SwapIns::setPath(std::string file, bool cgroup)
{
    m_path = std::move(file);
    m_cgroup = cgroup;
    m_last = 0;
    m_lastNs = 0;
}

double SwapIns::sample(int64_t now_ns)
{
    if (m_path.empty())
        return NAN;
    std::ifstream f(m_path);
    std::stringstream text;
    text << f.rdbuf();
    const VmStat v = parseVmStat(text.str());
    if (!f || !v.ok) {
        m_lastNs = 0;
        return NAN;
    }
    const uint64_t pages = v.zswapIn + (m_cgroup ? v.refaultAnon : v.swapIn);
    const bool first = !m_lastNs || now_ns <= m_lastNs || pages < m_last;
    const double rate = first ? NAN : double(pages - m_last) * 1e9 / double(now_ns - m_lastNs);
    m_last = pages;
    m_lastNs = now_ns;
    return rate;
}

std::map<int, std::vector<uint64_t>> parseBuddyInfoNodes(const std::string &text, const std::string &zone)
{
    // "Node 0, zone   Normal 140793 42878 ..."
    std::map<int, std::vector<uint64_t>> nodes;
    std::istringstream lines(text);
    std::string line;
    while (std::getline(lines, line)) {
        std::istringstream in(line);
        std::string node, id, word, name;
        if (!(in >> node >> id >> word >> name) || node != "Node" || word != "zone" || name != zone)
            continue;
        std::vector<uint64_t> &blocks = nodes[std::atoi(id.c_str())];
        uint64_t count = 0;
        for (size_t order = 0; in >> count; ++order) {
            if (blocks.size() <= order)
                blocks.push_back(0);
            blocks[order] += count;
        }
    }
    return nodes;
}

std::vector<uint64_t> parseBuddyInfo(const std::string &text, const std::string &zone)
{
    std::vector<uint64_t> blocks;
    for (const auto &[node, counts] : parseBuddyInfoNodes(text, zone)) {
        if (blocks.size() < counts.size())
            blocks.resize(counts.size(), 0);
        for (size_t order = 0; order < counts.size(); ++order)
            blocks[order] += counts[order];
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

uint64_t freePagesFrom(const std::vector<uint64_t> &blocks, int minOrder)
{
    uint64_t pages = 0;
    for (size_t order = size_t(std::max(minOrder, 0)); order < blocks.size(); ++order)
        pages += blocks[order] << order;
    return pages;
}

std::map<int, Watermarks> parseZoneWatermarksNodes(const std::string &text, const std::string &zone)
{
    // "Node 0, zone   Normal" heads a zone's block, whose lines include
    // "        min      62456", "low" and "high".
    std::map<int, Watermarks> nodes;
    std::istringstream lines(text);
    std::string line;
    Watermarks *w = nullptr;
    while (std::getline(lines, line)) {
        std::istringstream words(line);
        std::string first, second, third, name;
        words >> first;
        if (first == "Node") {
            words >> second >> third >> name;
            w = third == "zone" && name == zone ? &nodes[std::atoi(second.c_str())] : nullptr;
            if (w)
                w->ok = true;
            continue;
        }
        if (!w)
            continue;
        if (first == "pages") {
            // "  pages free     2048"
            std::string what;
            uint64_t value = 0;
            if (words >> what >> value && what == "free")
                w->free += value;
            continue;
        }
        uint64_t value = 0;
        if (!(words >> value))
            continue;
        if (first == "min")
            w->min += value;
        else if (first == "low")
            w->low += value;
        else if (first == "high")
            w->high += value;
    }
    return nodes;
}

Watermarks parseZoneWatermarks(const std::string &text, const std::string &zone)
{
    Watermarks sum;
    for (const auto &[node, w] : parseZoneWatermarksNodes(text, zone)) {
        sum.free += w.free;
        sum.min += w.min;
        sum.low += w.low;
        sum.high += w.high;
        sum.ok = true;
    }
    return sum;
}

DriverSysmem parseDriverSysmem(const std::string &text)
{
    DriverSysmem p;
    std::istringstream lines(text);
    std::string line;
    while (std::getline(lines, line)) {
        if (line.rfind('#', 0) == 0) {
            // "key=value" words of the header
            std::istringstream words(line);
            std::string word;
            while (words >> word) {
                const size_t eq = word.find('=');
                if (eq == std::string::npos)
                    continue;
                const std::string key = word.substr(0, eq);
                const uint64_t value = std::strtoull(word.c_str() + eq + 1, nullptr, 10);
                if (key == "uncached_limit_pages")
                    p.uncachedLimit = value;
                else if (key == "used_cached_pages")
                    p.usedCached = value;
                else if (key == "used_wc_pages")
                    p.usedWc = value;
                else if (key == "used_uc_pages")
                    p.usedUc = value;
                else if (key == "reserve_pages")
                    p.reserve = value;
                else if (key == "reserve_target_pages")
                    p.reserveTarget = value;
                else if (key == "reserve_cma_pages")
                    p.reserveCma = value;
                else if (key == "arena_pages")
                    p.arena = value;
                else if (key == "arena_used_pages")
                    p.arenaUsed = value;
                else if (key == "arena_limit_pages")
                    p.arenaLimit = value;
                else
                    continue;
                p.ok = true;
            }
            continue;
        }
        std::istringstream words(line);
        std::string pool;
        int node = 0;
        unsigned order = 0;
        uint64_t pages = 0;
        if (!(words >> pool >> node >> order >> pages))
            continue;
        if (pool == "cached")
            p.poolCached += pages;
        else if (pool == "uncached")
            p.poolUncached += pages;
        else
            continue;
        p.ok = true;
    }
    return p;
}

double pagesToMiB(uint64_t pages)
{
    static const double pageMiB = double(sysconf(_SC_PAGESIZE)) / (1 << 20);
    return double(pages) * pageMiB;
}

} // namespace memstats
