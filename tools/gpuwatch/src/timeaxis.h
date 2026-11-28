// SPDX-License-Identifier: MIT
#pragma once

#include <vector>

// The logarithmically compressed time axis of the charts. age is the time
// before now in seconds; x runs from 0 (oldest, left) to 1 (now, right).
// Below tau the axis is nearly linear, above it logarithmic, so the last
// seconds keep their resolution while a quarter of an hour still fits.
struct TimeAxis
{
    double tau = 10.0;      // s
    double span = 900.0;    // s, age at the left edge

    double xOf(double age) const;
    // The inverse: age at x (0..1).
    double ageOf(double x) const;

    // Ages of the grid lines: every 10 s below a minute, every minute below
    // ten minutes, every five minutes beyond, up to span.
    std::vector<double> gridAges() const;
    // Whether a grid line is labelled (10 s, 1 min, 10 min, 15 min, 1 h).
    static bool isMajor(double age);
};

// A tick label to place: centre and width in pixels.
struct TickLabel
{
    double center = 0, width = 0;
};

// Places labels in the given order (most important first) on a strip of
// the given width: each is centred on its tick, kept inside the strip and
// left out (NaN) when it would come closer than gap to one placed before.
// Returns the left edge of each label.
std::vector<double> placeTickLabels(const std::vector<TickLabel> &labels, double width,
                                    double gap);
