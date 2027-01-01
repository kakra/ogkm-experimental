// SPDX-License-Identifier: MIT
#pragma once

// A chart's value axis on a logarithmic scale, for values such as frame
// times whose slow outliers are a hundred times the usual value.
namespace valuescale {

// Where v lies between lo and hi (both > 0) on a log scale, 0..1; values
// at or below lo, zero included, on 0.
double logFraction(double v, double lo, double hi);

// The top of a log axis for values up to max: the next of 1, 2, 5, 10,
// 20, 50, ... at or above it, at least least.
double logTop(double max, double least);

} // namespace valuescale
