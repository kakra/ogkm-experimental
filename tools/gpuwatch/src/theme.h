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
    EventFailure,   // event strip: refused allocations and maps
    EventFallback,  // event strip: fallbacks and retries
    EventBackoff,   // event strip: back-offs
    // Signals, not quantities: the accent of controls that are on, good
    // and bad turns in tables and status dots, warnings and alarms.
    Accent,
    Good,
    Warn,
    Critical,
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

class QPainter;
class QPainterPath;
class QRectF;
class QWidget;

// A slight cast of a colour over the window's background and the cards'
// frames, e.g. the GPU vendor's: set as the property "gpuwatchTint"
// (a QColor, with its alpha the strength) on a widget, it applies to
// everything below it that asks. Invalid where none is set.
QColor tintOf(const QWidget *widget);
// c with the tint mixed in by the tint's alpha times strength.
QColor tinted(const QColor &c, const QColor &tint, double strength = 1.0);
// Frosted glass: the corner ornament, strongly blurred, shining faintly
// through the cards and charts that lie over it. A widget set as the
// view (with the property "gpuwatchGlass", a QPixmap for the window's top
// right corner, and "gpuwatchGlassOpacity") lends it to all below it;
// paintGlass() draws its part of it into area (in widget's coordinates),
// nothing where none is set or the glass doesn't reach.
void paintGlass(QPainter &p, const QWidget *widget, const QRectF &area, double strength = 1.0);
// A frosted plate behind a control that lies over the ornament (the
// header's buttons): the window's background, tinted, with the glass in
// it, so the control reads clearly over the sharp ornament.
void paintPlate(QPainter &p, const QWidget *widget, const QPainterPath &shape);

// A time range marked on a page, drawn as a translucent band over its
// charts and strips: from oldest to newest age (s), with the number of
// the summary window that belongs to it. A preview (while the mouse
// drags) has no number yet and dashed edges.
struct RangeMark
{
    double oldest = 0, newest = 0;
    int number = 0;
    bool preview = false;
};
// The colour of a range's band and window, by its number.
Category rangeMarkColor(int number);
// Draws a mark over area (the band, in the painter's coordinates); with
// label its number in the band's top left corner.
void paintRangeMark(QPainter &p, const Theme &theme, const QRectF &area, const RangeMark &mark, bool label);
