// SPDX-License-Identifier: MIT
#pragma once

#include <cstddef>
#include <cstdint>

// One point of a band: at x it reaches from top to bottom, in pixels of
// the image, y downwards.
struct BandPoint
{
    double x, top, bottom;
};

// The pixels a band may touch: columns x0 to x1 and rows y0 to y1, the
// ends excluded.
struct BandClip
{
    int x0, y0, x1, y1;
};

// Blends a colour over the band between the points' tops and bottoms,
// straight from point to point, into an image of opaque 0xffRRGGBB pixels
// (QImage::Format_RGB32); stride is the pixels from one row to the next.
// alpha is of 256. The points go by x, either way.
//
// A column has the band as it is at the column's centre, as Qt's polygon
// fill without antialiasing has it (a centre on the top or the left edge
// is out, one on the bottom or the right edge is in), and reaches at
// least to every point that lies in the column: a peak of one point
// narrower than a pixel keeps its height wherever it lies between two
// centres, and steps from one column to the next as the band moves.
// Where top and bottom meet there is no band.
//
// A chart's band has one top and one bottom per column, so each column
// is one run of pixels. A polygon rasterizer does not know that and
// keeps every edge and every span of every row: Qt's took 1.9 ms for a
// band of 496 points across 1500 pixels where this takes 0.2 ms.
void fillBand(uint32_t *pixels, std::ptrdiff_t stride, const BandClip &clip, const BandPoint *points, size_t count,
              uint32_t rgb, int alpha);
