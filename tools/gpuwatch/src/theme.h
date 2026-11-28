// SPDX-License-Identifier: MIT
#pragma once

#include <QColor>
#include <QPalette>

// Category colors: strong pastels on dark, classic saturated tones on
// light, the same hue for each category in both. The *Alt colours are for
// the second series of a card, chosen to stand apart from its first.
enum class Category {
    Power, Clock, Temperature, Fan, Utilization, Memory, Pressure, FixHits, Bus,
    ClockAlt,       // memory clock next to the GPU clock
    UtilizationAlt, // memory controller next to the GPU utilization
    FanAlt,         // second fan, memory temperature
    Frames,         // frame rate of a Vulkan client
};

struct Theme
{
    bool dark = true;
    QColor inset, grid, gridMajor, text, muted;
    QColor frame;   // card outline
    double bandAlpha = 0.22;

    QColor color(Category c) const;

    // From the window color of the active palette (Breeze, Breeze Dark, ...).
    static Theme fromPalette(const QPalette &palette);
};
