// SPDX-License-Identifier: MIT
#pragma once

#include <QString>

#include <vector>

// The order of the sidebar's pages, in groups: what an application does
// (Overview, Bottleneck, Frames, Optimize), the GPU's pages, the system's.
namespace pageorder {

// The pages by name, a group each.
const std::vector<std::vector<QString>> &groups();

struct Slot
{
    size_t page;            // index into the names given to arrange()
    bool groupStart;        // first of its group, after a page of another
};

// The order to add pages built in any order, by their names; first is
// the group that comes before them (that of the Overview, which is
// there from the start). Names not in the groups come last, in the
// order given.
std::vector<Slot> arrange(const std::vector<QString> &names,
                          const std::vector<std::vector<QString>> &order = groups(), size_t first = 0);

} // namespace pageorder
