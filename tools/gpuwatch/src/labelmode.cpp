// SPDX-License-Identifier: MIT
#include "labelmode.h"

LabelMode chooseLabelMode(double available, double fullWidth, double shortWidth)
{
    if (fullWidth <= available)
        return LabelMode::Full;
    if (shortWidth <= available)
        return LabelMode::Short;
    return LabelMode::None;
}
