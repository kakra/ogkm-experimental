// SPDX-License-Identifier: MIT
#pragma once

// How much text a row of indicators shows: full labels, short labels, or
// none (the LEDs alone, names in the tooltips).
enum class LabelMode { Full, Short, None };

// The most text that fits: full labels if fullWidth fits into available,
// else short labels if shortWidth fits, else none.
LabelMode chooseLabelMode(double available, double fullWidth, double shortWidth);
