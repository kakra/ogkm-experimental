// SPDX-License-Identifier: MIT
#pragma once

#include <string>

// Whether a quantity got better or worse lately, from its means over the
// last 10 s, minute and quarter hour, for the colour of a table row.
namespace trend {

// Which way is better for a quantity; Neutral where more is just more
// load (clocks, power, utilization) and never coloured.
enum class Direction { Neutral, HigherBetter, LowerBetter };
enum class Verdict { Steady, Better, Worse };

// The least change that counts, in the shown unit ("°C", "ms", "%", …),
// so a value near zero doesn't flip with every bit of noise; 0 where only
// the relative threshold applies.
double minimumChange(const std::string &unit);

// Better or worse where the 10 s and the 1 min mean both lie on the same
// side of the 15 min mean, and the 10 s mean by more than kRelative of it
// and more than minChange: a trend that holds, not one odd sample. NaN
// means are steady.
constexpr double kRelative = 0.10;
Verdict judge(double mean10s, double mean1min, double mean15min, Direction direction, double minChange);

} // namespace trend
