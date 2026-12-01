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

class QWidget;

// A slight cast of a colour over the window's background and the cards'
// frames, e.g. the GPU vendor's: set as the property "gpuwatchTint"
// (a QColor, with its alpha the strength) on a widget, it applies to
// everything below it that asks. Invalid where none is set.
QColor tintOf(const QWidget *widget);
// c with the tint mixed in by the tint's alpha times strength.
QColor tinted(const QColor &c, const QColor &tint, double strength = 1.0);
