// SPDX-License-Identifier: MIT
#include "valuescale.h"

#include <algorithm>
#include <cmath>

namespace valuescale {

double logFraction(double v, double lo, double hi)
{
    if (!(lo > 0) || !(hi > lo) || !(v > lo))
        return 0;
    return std::clamp(std::log(v / lo) / std::log(hi / lo), 0.0, 1.0);
}

double logTop(double max, double least)
{
    double top = least;
    if (!(max > top))
        return top;
    // 1-2-5 steps from the decade below max.
    double decade = std::pow(10.0, std::floor(std::log10(max)));
    for (;;) {
        for (double m : {1.0, 2.0, 5.0}) {
            if (decade * m >= max * (1 - 1e-9))
                return std::max(least, decade * m);
        }
        decade *= 10;
    }
}

} // namespace valuescale
