// SPDX-License-Identifier: MIT
#include "drivercounters.h"

#include <cmath>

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
            continue;
        }
        uint64_t sum = 0;
        if (c->haveLast) {
            for (const auto &d : diffCounters(c->last, cur))
                sum += d.count;
        }
        c->store.add(now, double(sum), interval);
        c->activity.add(now, sum > 0, interval);
        c->last = std::move(cur);
        c->haveLast = true;
    }
}
