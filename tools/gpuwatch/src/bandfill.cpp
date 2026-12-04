// SPDX-License-Identifier: MIT
#include "bandfill.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace {

// The first pixel whose centre is after v: an edge on a pixel's centre
// leaves the pixel before it in and that one out, as Qt's fill has it.
int firstCentre(double v)
{
    return int(std::floor(v - 0.5)) + 1;
}

} // namespace

void fillBand(uint32_t *pixels, std::ptrdiff_t stride, const BandClip &clip, const BandPoint *points, size_t count,
              uint32_t rgb, int alpha)
{
    if (count < 2 || alpha <= 0 || clip.x1 <= clip.x0 || clip.y1 <= clip.y0)
        return;
    const uint32_t a = uint32_t(std::min(alpha, 256));
    const uint32_t srcRb = rgb & 0xff00ff, srcG = rgb & 0x00ff00;

    // Top and bottom of each column: first the band at the column's
    // centre, top > bottom where there is none.
    struct Column
    {
        double top, bottom;
    };
    static thread_local std::vector<Column> columns;
    columns.assign(size_t(clip.x1 - clip.x0), Column{1.0, 0.0});
    const bool backwards = points[0].x > points[count - 1].x;
    for (size_t i = 0; i + 1 < count; ++i) {
        const BandPoint &l = backwards ? points[count - 1 - i] : points[i];
        const BandPoint &r = backwards ? points[count - 2 - i] : points[i + 1];
        const double dx = r.x - l.x;
        if (!(dx > 0))
            continue;
        // The columns whose centres lie in (l.x, r.x]; against values far
        // outside before they become an int.
        const double from = std::max(l.x, clip.x0 - 1.0), to = std::min(r.x, clip.x1 + 1.0);
        if (!(to > from))
            continue;
        const int x0 = std::max(clip.x0, firstCentre(from)), x1 = std::min(clip.x1, firstCentre(to));
        for (int x = x0; x < x1; ++x) {
            const double f = (x + 0.5 - l.x) / dx;
            columns[size_t(x - clip.x0)] = {l.top + (r.top - l.top) * f, l.bottom + (r.bottom - l.bottom) * f};
        }
    }
    // Then every point in the column: a peak narrower than a pixel lies
    // between two centres most of the time, and would rise and fall as
    // the band moves under them.
    for (size_t i = 0; i < count; ++i) {
        const BandPoint &p = points[i];
        if (!(p.x >= clip.x0 && p.x < clip.x1))
            continue;
        Column &c = columns[size_t(int(p.x) - clip.x0)];
        if (c.top > c.bottom)
            continue;
        c.top = std::min(c.top, p.top);
        c.bottom = std::max(c.bottom, p.bottom);
    }

    for (int x = clip.x0; x < clip.x1; ++x) {
        const Column &c = columns[size_t(x - clip.x0)];
        if (c.top > c.bottom)
            continue;
        const int y0 = std::max(clip.y0, firstCentre(std::max(c.top, clip.y0 - 1.0)));
        const int y1 = std::min(clip.y1, firstCentre(std::min(c.bottom, clip.y1 + 1.0)));
        uint32_t *p = pixels + std::ptrdiff_t(y0) * stride + x;
        for (int y = y0; y < y1; ++y, p += stride) {
            const uint32_t d = *p;
            // Red and blue in one multiplication, eight bits apart.
            const uint32_t rb = d & 0xff00ff, g = d & 0x00ff00;
            *p = 0xff000000u | ((rb + (((srcRb - rb) * a) >> 8)) & 0xff00ff)
                 | ((g + (((srcG - g) * a) >> 8)) & 0x00ff00);
        }
    }
}
