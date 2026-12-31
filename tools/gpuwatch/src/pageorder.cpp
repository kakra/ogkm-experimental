// SPDX-License-Identifier: MIT
#include "pageorder.h"

#include <QCoreApplication>

#include <algorithm>

namespace pageorder {

const std::vector<std::vector<QString>> &groups()
{
    auto tr = [](const char *s) { return QCoreApplication::translate("GpuView", s); };
    static const std::vector<std::vector<QString>> order = {
        {tr("Overview"), tr("Bottleneck"), tr("Frames"), tr("Optimize")},
        {tr("Utilization"), tr("Clocks"), tr("Power"), tr("Temperature"), tr("Fans"), tr("Memory"), tr("VRAM map"), tr("PCIe"),
         tr("Video"), tr("Driver events")},
        {tr("CPU"), tr("Audio")},
    };
    return order;
}

std::vector<Slot> arrange(const std::vector<QString> &names, const std::vector<std::vector<QString>> &order,
                          size_t first)
{
    struct Key
    {
        size_t group, pos, page;
    };
    std::vector<Key> keys;
    for (size_t i = 0; i < names.size(); ++i) {
        Key k{order.size(), 0, i};
        for (size_t g = 0; g < order.size() && k.group == order.size(); ++g) {
            const auto it = std::find(order[g].begin(), order[g].end(), names[i]);
            if (it != order[g].end())
                k = {g, size_t(it - order[g].begin()), i};
        }
        if (k.group == order.size() && !order.empty())
            k = {order.size() - 1, order.back().size(), i};
        keys.push_back(k);
    }
    std::stable_sort(keys.begin(), keys.end(),
                     [](const Key &a, const Key &b) { return a.group != b.group ? a.group < b.group : a.pos < b.pos; });
    std::vector<Slot> placed;
    size_t group = first;
    for (const Key &k : keys) {
        placed.push_back({k.page, k.group != group});
        group = k.group;
    }
    return placed;
}

} // namespace pageorder
