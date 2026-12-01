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
    for (auto *store : {&m_used, &m_total, &m_available, &m_cache, &m_free, &m_swap, &m_dirty, &m_refaultStore,
                        &m_majorFaults, &m_compactStalls, &m_thpFallbacks, &m_fragStore, &m_pressureSome,
                        &m_pressureFull})
        *store = std::make_unique<SeriesStore>();
}

MemoryChannel::~MemoryChannel() = default;

void MemoryChannel::sample(int64_t now, int64_t interval)
{
    using namespace memstats;
    m_info = parseMemInfo(readFile(m_proc + "/meminfo"));
    const VmStat vm = parseVmStat(readFile(m_proc + "/vmstat"));
    m_buddy = parseBuddyInfo(readFile(m_proc + "/buddyinfo"));
    const double seconds = m_lastVmNs && now > m_lastVmNs ? double(now - m_lastVmNs) / 1e9 : 0;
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
    m_fragmentation = 100 - fragmentationHealth(m_buddy, kCostlyOrder);
    m_hugeBlocks = freePagesFrom(m_buddy, kHealthyOrder) > 0;
    m_costlyFree = freePagesFrom(m_buddy, kCostlyOrder);
    m_watermarks = parseZoneWatermarks(readFile(m_proc + "/zoneinfo"));
    m_level = !m_watermarks.ok || m_buddy.empty()                ? Level::Ok
              : m_watermarks.free < m_watermarks.min || !m_costlyFree ? Level::Min
              : m_watermarks.free < m_watermarks.low                 ? Level::Low
                                                                     : Level::Ok;
    m_fragStore->add(now, m_fragmentation, interval);
    m_compactStalls->add(now, rate(vm.compactStall, m_lastVm.compactStall), interval);
    m_thpFallbacks->add(now, rate(vm.thpFallback, m_lastVm.thpFallback), interval);
    m_pressure = m_pressureSource.sample(now);
    m_pressureSome->add(now, 100 * m_pressure.some, interval);
    m_pressureFull->add(now, 100 * m_pressure.full, interval);
    m_lastVm = vm;
    m_lastVmNs = now;

    m_history.push_back({now, m_info.swapUsed(), vm.compactStall, vm.thpFallback});
    while (m_history.size() > 1 && now - m_history.front().t > 10'000'000'000LL)
        m_history.pop_front();
    const Point &first = m_history.front();
    const double window = double(now - first.t) / 1e9;
    m_compactRate = window > 0 ? double(vm.compactStall - first.compact) / window : 0;
    m_thpRate = window > 0 ? double(vm.thpFallback - first.thp) / window : 0;
    m_swapGrows = m_info.swapUsed() > first.swap + 0.01;
}
