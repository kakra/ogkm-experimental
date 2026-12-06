// SPDX-License-Identifier: MIT
#include "autopick.h"

namespace autopick {

std::vector<bool> dimmed(size_t count, int checked, int automatic, int pick)
{
    std::vector<bool> result(count, false);
    const bool shows = automatic >= 0 && checked == automatic && pick >= 0 && size_t(pick) < count
                       && pick != automatic;
    if (!shows)
        return result;
    for (size_t i = 0; i < count; ++i)
        result[i] = int(i) != automatic && int(i) != pick;
    return result;
}

} // namespace autopick
