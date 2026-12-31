// SPDX-License-Identifier: MIT
#pragma once

#include <QColor>
#include <QPalette>

#include <cstddef>

// One colour per measured quantity, the same on every page: in the
// counters of a card, its chart, the state strips and the sidebar. Each
// kind of quantity has a family of hues (power yellow, temperatures
// orange to pink, clocks blue to violet, busy green, fans cyan, memory
// violet to orchid, pressure rose, the bus sand, video teal, frames
// lime); the GPU takes the family's main tone, the CPU and second series
// tones of their own within it. Quantities that never share a chart or
// strip may share a colour. Strong pastels on dark, saturated tones on
// light. The signals at the end belong to no quantity.
enum class Category {
    GpuPower, CpuPower, SocketPower, EnergySum,
    GpuTemp, MemTemp, CpuTemp, CpuCoreTemp,
    Sensor1, Sensor2, Sensor3, Sensor4, Sensor5, // board and drive temperatures
    GpuClock, MemClock, CpuClock, CpuClockMean,
    GpuBusy, MemBusy, CpuBusy, BusiestThread,
    GpuFan, GpuFan2,
    SystemFan1, SystemFan2, SystemFan3, SystemFan4, SystemFan5,
    Vram, Ram, PageCache, MemFree, Swap, Fragmentation, Dirty, Faults,
    VramFragmentation, // video memory split into small free runs (ogkm series)
    Pressure,       // memory pressure, run delay, load of other processes
    Stalls,         // I/O and memory stalls
    PcieRx, PcieTx,
    VideoDecode, VideoEncode,
    Fps, FrameTime,
    Waiting,        // waits for vsync or a frame cap
    Unclear,        // no verdict: the muted text colour
    Audio,
    VramPressure, FixHits,
    EventFailure,   // event strip: refused allocations and maps
    EventFallback,  // event strip: fallbacks and retries
    EventBackoff,   // event strip: back-offs
    Routine,        // clock reasons that are normal states (idle, ...)
    HwSlowdown,     // the hardware cut the clocks
    // Signals, not quantities: the accent of controls that are on, good
    // and bad turns in tables and status dots, warnings and alarms.
    Accent,
    Good,
    Warn,
    Critical,
    Count
};

// The n-th system fan's and board sensor's colour (from 0), by its index
// among all, so it keeps its colour when others show or hide.
Category systemFanColor(size_t n);
Category sensorColor(size_t n);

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
