// SPDX-License-Identifier: MIT
#pragma once

#include "audioprofile.h"

#include <vector>

struct spa_pod;

// The cycles in one event of PipeWire's profiler: a struct of
// Profiler objects, one per driver cycle, with the properties info,
// clock, driverBlock and followerBlock (as module-profiler writes them
// and pw-top reads them). A cycle that does not parse is left out.
std::vector<audio::Point> parseProfile(const spa_pod *pod);
