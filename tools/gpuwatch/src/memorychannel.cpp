// SPDX-License-Identifier: MIT
#include "memorychannel.h"

#include "seriesstore.h"

#include <fstream>
#include <sstream>

namespace {

std::string readFile(const std::string &path)
{
    std::ifstream in(path);
    std::stringstream text;
    text << in.rdbuf();
    return text.str();
}

} // namespace

MemoryChannel::MemoryChannel(const std::string &proc)
    : m_proc(proc)
{
    m_pressureSource.setPath(proc + "/pressure/memory");
    // Only a driver with the ogkm series has the file; without it the
    // driver's memory is left out, as its counter files.
    const std::string sysmem = proc + "/driver/nvidia/sysmem";
    if (std::ifstream(sysmem))
        m_sysmemPath = sysmem;
    for (auto *store : {&m_used, &m_total, &m_available, &m_cache, &m_free, &m_swap, &m_dirty, &m_refaultStore,
                        &m_majorFaults, &m_compactStalls, &m_thpFallbacks, &m_fragStore, &m_pressureSome,
                        &m_pressureFull, &m_driverCached, &m_driverWc, &m_driverUc, &m_poolCached,
                        &m_poolUncached, &m_blockReserve, &m_arena, &m_arenaUsed})
        *store = std::make_unique<SeriesStore>();
}

MemoryChannel::~MemoryChannel() = default;

void MemoryChannel::sample(int64_t now, int64_t interval)
{
    using namespace memstats;
    m_info = parseMemInfo(readFile(m_proc + "/meminfo"));
    const VmStat vm = parseVmStat(readFile(m_proc + "/vmstat"));
    const auto buddies = parseBuddyInfoNodes(readFile(m_proc + "/buddyinfo"));
    const auto watermarks = parseZoneWatermarksNodes(readFile(m_proc + "/zoneinfo"));
    // A failed read gives no rates and keeps the last good reading as the
    // base, so the next good one does not count from 0.
    const double seconds = vm.ok && m_lastVmNs && now > m_lastVmNs ? double(now - m_lastVmNs) / 1e9 : 0;
    auto rate = [&](uint64_t cur, uint64_t last) {
        return seconds > 0 && cur >= last ? double(cur - last) / seconds : NAN;
    };
    m_refaults = rate(vm.refaultFile, m_lastVm.refaultFile);
    m_used->add(now, m_info.used(), interval);
    m_total->add(now, m_info.total, interval);
    m_available->add(now, m_info.available, interval);
    m_cache->add(now, m_info.cache(), interval);
    m_dirty->add(now, (m_info.dirty + m_info.writeback) * 1024, interval);
    m_free->add(now, m_info.free, interval);
    m_swap->add(now, m_info.swapUsed(), interval);
    m_refaultStore->add(now, m_refaults, interval);
    m_majorFaults->add(now, rate(vm.majorFaults, m_lastVm.majorFaults), interval);
    // The node worst off: the highest level, then the most fragmented.
    m_nodeCount = int(buddies.size());
    m_buddy.clear();
    m_watermarks = Watermarks();
    m_fragmentation = NAN;
    m_hugeBlocks = false;
    m_costlyFree = 0;
    m_level = Level::Ok;
    bool none = true;
    for (const auto &[node, blocks] : buddies) {
        const auto it = watermarks.find(node);
        const Watermarks marks = it != watermarks.end() ? it->second : Watermarks();
        const uint64_t costlyFree = freePagesFrom(blocks, kCostlyOrder);
        const double fragmentation = 100 - fragmentationHealth(blocks, kCostlyOrder);
        const Level level = !marks.ok || blocks.empty()                ? Level::Ok
                            : marks.free < marks.min || !costlyFree    ? Level::Min
                            : marks.free < marks.low                   ? Level::Low
                                                                       : Level::Ok;
        const bool worse = level != m_level ? level > m_level
                                            : !std::isnan(fragmentation)
                                                  && (std::isnan(m_fragmentation) || fragmentation > m_fragmentation);
        if (!none && !worse)
            continue;
        none = false;
        m_node = node;
        m_buddy = blocks;
        m_watermarks = marks;
        m_fragmentation = fragmentation;
        m_hugeBlocks = freePagesFrom(blocks, kHealthyOrder) > 0;
        m_costlyFree = costlyFree;
        m_level = level;
    }
    m_fragStore->add(now, m_fragmentation, interval);
    m_compactStalls->add(now, rate(vm.compactStall, m_lastVm.compactStall), interval);
    m_thpFallbacks->add(now, rate(vm.thpFallback, m_lastVm.thpFallback), interval);
    m_pressure = m_pressureSource.sample(now);
    m_pressureSome->add(now, 100 * m_pressure.some, interval);
    m_pressureFull->add(now, 100 * m_pressure.full, interval);
    if (vm.ok) {
        m_lastVm = vm;
        m_lastVmNs = now;
    }

    if (hasDriverSysmem()) {
        m_sysmem = parseDriverSysmem(readFile(m_sysmemPath));
        const auto mib = [&](uint64_t pages) { return m_sysmem.ok ? pagesToMiB(pages) : NAN; };
        m_driverCached->add(now, mib(m_sysmem.usedCached), interval);
        m_driverWc->add(now, mib(m_sysmem.usedWc), interval);
        m_driverUc->add(now, mib(m_sysmem.usedUc), interval);
        m_poolCached->add(now, mib(m_sysmem.poolCached), interval);
        m_poolUncached->add(now, mib(m_sysmem.poolUncached), interval);
        m_blockReserve->add(now, mib(m_sysmem.reserve), interval);
        m_arena->add(now, mib(m_sysmem.arena), interval);
        m_arenaUsed->add(now, mib(m_sysmem.arenaUsed), interval);
    }

    // The 10 s rates from good readings only; a counter that went back
    // (no kernel resets them, but a failed or partial read may look so)
    // starts the window anew.
    if (vm.ok) {
        if (!m_history.empty()
            && (vm.compactStall < m_history.back().compact || vm.thpFallback < m_history.back().thp))
            m_history.clear();
        m_history.push_back({now, m_info.swapUsed(), vm.compactStall, vm.thpFallback});
    }
    while (m_history.size() > 1 && now - m_history.front().t > 10'000'000'000LL)
        m_history.pop_front();
    if (m_history.empty()) {
        m_compactRate = m_thpRate = NAN;
        m_swapGrows = false;
        return;
    }
    const Point &first = m_history.front();
    const Point &last = m_history.back();
    const double window = double(last.t - first.t) / 1e9;
    m_compactRate = !vm.ok ? NAN : window > 0 ? double(last.compact - first.compact) / window : 0;
    m_thpRate = !vm.ok ? NAN : window > 0 ? double(last.thp - first.thp) / window : 0;
    m_swapGrows = m_info.swapUsed() > first.swap + 0.01;
}
