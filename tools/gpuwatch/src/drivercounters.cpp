// SPDX-License-Identifier: MIT
#include "drivercounters.h"

#include <cmath>

namespace {

DriverCounters::Entry &entryFor(DriverCounters::Counter &c, const std::string &name)
{
    for (auto &e : c.entries) {
        if (e->name == name)
            return *e;
    }
    c.entries.push_back(std::make_unique<DriverCounters::Entry>());
    c.entries.back()->name = name;
    return *c.entries.back();
}

void takeTotals(DriverCounters::Counter &c, const CounterSnapshot &snapshot)
{
    for (const auto &r : snapshot.counters) {
        DriverCounters::Entry &e = entryFor(c, r.name);
        e.count = r.count;
        e.bytes = r.bytes;
        e.last_ns = r.last_ns;
    }
}

} // namespace

EventClass eventClass(const std::string &file, const std::string &name)
{
    auto ends = [&](const char *suffix) {
        const std::string s(suffix);
        return name.size() >= s.size() && name.compare(name.size() - s.size(), s.size(), s) == 0;
    };
    if (file == "fix_hits")
        return EventClass::Fix;
    // Whole pageblocks taken, also from the driver's reserve and its CMA
    // blocks, tails the reserve has no pair of pageblocks for, idle page
    // pools given back, and small allocations served from the driver's
    // arena of pageblocks and the blocks it adds: no pressure.
    // sysmem_arena_fallback stays a fallback, like sysmem_block_fallback.
    if (name == "sysmem_block" || name == "sysmem_block_reserve" || name == "sysmem_block_cma" ||
        name == "sysmem_block_tail" || name == "page_pool_trim" || name == "sysmem_arena" ||
        name == "sysmem_arena_block")
        return EventClass::Info;
    if (name.find("backoff") != std::string::npos)
        return EventClass::Backoff;
    // Most failed unmaps are stale ones of the user space driver that RM
    // refuses without harm.
    if (name.rfind("dma_unmap_", 0) == 0)
        return EventClass::Fallback;
    if (ends("_fail"))
        return EventClass::Failure;
    return EventClass::Fallback;
}

const DriverCounters::Entry *DriverCounters::Counter::entry(const std::string &name) const
{
    for (const auto &e : entries) {
        if (e->name == name)
            return e.get();
    }
    return nullptr;
}

void DriverCounters::open(const std::string &dir)
{
    m_counters.clear();
    for (const char *file : {"vram_pressure", "fix_hits"}) {
        auto c = std::make_unique<Counter>();
        c->name = file;
        c->path = dir + '/' + file;
        std::string error;
        if (!readCounterFile(c->path, c->last, error))
            continue;
        c->haveLast = true;
        c->ok = true;
        takeTotals(*c, c->last);
        m_counters.push_back(std::move(c));
    }
}

void DriverCounters::sample(int64_t now, int64_t interval)
{
    for (auto &c : m_counters) {
        CounterSnapshot cur;
        std::string error;
        c->ok = readCounterFile(c->path, cur, error);
        if (!c->ok) {
            c->store.add(now, NAN, interval);
            for (auto &e : c->entries)
                e->store.add(now, NAN, interval);
            continue;
        }
        takeTotals(*c, cur);
        uint64_t sum = 0;
        std::vector<double> events(c->entries.size(), 0.0);
        if (c->haveLast) {
            for (const auto &d : diffCounters(c->last, cur)) {
                if (eventClass(c->name, d.name) != EventClass::Info)
                    sum += d.count;
                for (size_t i = 0; i < c->entries.size(); ++i) {
                    if (c->entries[i]->name == d.name)
                        events[i] = double(d.count);
                }
            }
        }
        // A line missing from this read counts no events.
        for (size_t i = 0; i < c->entries.size(); ++i)
            c->entries[i]->store.add(now, events[i], interval);
        c->store.add(now, double(sum), interval);
        c->activity.add(now, sum > 0, interval);
        c->last = std::move(cur);
        c->haveLast = true;
    }
}
