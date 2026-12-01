// SPDX-License-Identifier: MIT
#include "gridcolumns.h"

#include <algorithm>

namespace {

int rowsFor(int cards, int columns)
{
    return (cards + columns - 1) / columns;
}

// The fewest columns with the rows of `columns`.
int balanced(int cards, int columns)
{
    const int rows = rowsFor(cards, columns);
    return std::max(1, (cards + rows - 1) / rows);
}

} // namespace

int gridColumns(int cards, int widthFit, int preferred, int rowsFit)
{
    widthFit = std::max(widthFit, 1);
    if (cards <= 0)
        return std::min(std::max(preferred, 1), widthFit);
    int columns = balanced(cards, std::clamp(preferred, 1, widthFit));
    // Too high: more columns, as long as they fit and save a row.
    while (rowsFor(cards, columns) > rowsFit && columns < widthFit) {
        const int wider = columns + 1;
        if (rowsFor(cards, wider) == rowsFor(cards, columns)) {
            // Rows only fall with yet more columns; try them.
            int more = wider;
            while (more < widthFit && rowsFor(cards, more) == rowsFor(cards, columns))
                ++more;
            if (rowsFor(cards, more) == rowsFor(cards, columns))
                break;
            columns = balanced(cards, more);
        } else {
            columns = balanced(cards, wider);
        }
    }
    return columns;
}
