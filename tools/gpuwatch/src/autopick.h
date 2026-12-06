// SPDX-License-Identifier: MIT
#pragma once

#include <cstddef>
#include <vector>

// Segments of a setting with an Auto choice: while Auto is checked, the
// segment Auto resolves to stays as it is and the others are dimmed, so
// what Auto picks shows without being checked.
namespace autopick {

// For each of count segments whether it is dimmed: checked is the
// checked segment, automatic the Auto segment and pick the one Auto
// resolves to; -1 for none. Nothing is dimmed unless Auto is checked and
// resolves to another segment.
std::vector<bool> dimmed(size_t count, int checked, int automatic, int pick);

} // namespace autopick
