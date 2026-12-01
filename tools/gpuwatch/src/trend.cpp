// SPDX-License-Identifier: MIT
#include "trend.h"

#include <algorithm>
#include <cmath>

namespace trend {

double minimumChange(const std::string &unit)
{
    struct Rule
    {
        const char *unit;
        double change;
    };
    static const Rule kRules[] = {
        {"°C", 2.0}, {"ms", 1.0}, {"%", 3.0}, {"fps", 2.0}, {"/s", 1.0},
        {"GiB", 0.2}, {"MiB", 16.0}, {"cores", 0.2}, {"W", 5.0}, {"rpm", 100.0},
    };
    for (const Rule &r : kRules) {
        if (unit == r.unit)
            return r.change;
    }
    return 0.0;
}

Verdict judge(double mean10s, double mean1min, double mean15min, Direction direction, double minChange)
{
    if (direction == Direction::Neutral || std::isnan(mean10s) || std::isnan(mean1min) || std::isnan(mean15min))
        return Verdict::Steady;
    const double d10 = mean10s - mean15min, d60 = mean1min - mean15min;
    // Both recent windows on the same side of the long one.
    if (d10 == 0 || d60 == 0 || (d10 > 0) != (d60 > 0))
        return Verdict::Steady;
    if (std::fabs(d10) <= std::max(kRelative * std::fabs(mean15min), minChange))
        return Verdict::Steady;
    const bool up = d10 > 0;
    return up == (direction == Direction::HigherBetter) ? Verdict::Better : Verdict::Worse;
}

} // namespace trend
