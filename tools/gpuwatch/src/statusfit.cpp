// SPDX-License-Identifier: MIT
#include "statusfit.h"

#include <algorithm>

namespace statusfit {

std::vector<size_t> hideOrder(const std::vector<Item> &items, int64_t now_ns)
{
    std::vector<size_t> order;
    for (size_t i = 0; i < items.size(); ++i) {
        const Item &it = items[i];
        const bool held = it.lastActiveNs >= 0 && now_ns - it.lastActiveNs < kHoldNs;
        if (!it.lit && it.priority == kRoutine && !held)
            order.push_back(i);
    }
    // Never active (-1) counts as the longest ago.
    std::stable_sort(order.begin(), order.end(),
                     [&](size_t a, size_t b) { return items[a].lastActiveNs < items[b].lastActiveNs; });
    return order;
}

bool LayoutGate::due(int64_t now_ns, bool hovered)
{
    if (!m_pending || hovered || (m_lastNs && now_ns - m_lastNs < kIntervalNs))
        return false;
    m_pending = false;
    m_lastNs = now_ns;
    return true;
}

} // namespace statusfit
