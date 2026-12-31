// SPDX-License-Identifier: MIT
#include "theme.h"

#include <QFontMetricsF>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QVariant>
#include <QWidget>

#include <algorithm>
#include <iterator>

QColor Theme::color(Category c) const
{
    //                               dark        light
    static const char *const kColors[][2] = {
        /* GpuPower      */ {"#F6D365", "#A86A00"},
        /* CpuPower      */ {"#F59E4C", "#C25A00"},
        /* SocketPower   */ {"#D4E08A", "#7C7A00"},
        /* EnergySum     */ {"#FFF6D8", "#5A4A20"},
        /* GpuTemp       */ {"#FFA27A", "#C4501A"},
        /* MemTemp       */ {"#FFCDB0", "#8A2C00"},
        /* CpuTemp       */ {"#F48FB8", "#C0306E"},
        /* CpuCoreTemp   */ {"#FBC4DC", "#8E2458"},
        /* Sensor1       */ {"#D9C7A0", "#7A6A45"},
        /* Sensor2       */ {"#E3B68A", "#9A6030"},
        /* Sensor3       */ {"#C8B4C0", "#7A5A6A"},
        /* Sensor4       */ {"#B8C48E", "#5E6A20"},
        /* Sensor5       */ {"#D0A890", "#8A5040"},
        /* GpuClock      */ {"#7CB8FF", "#1B64C4"},
        /* MemClock      */ {"#D2E6FF", "#0E3F86"},
        /* CpuClock      */ {"#A49CFF", "#5A3FD8"},
        /* CpuClockMean  */ {"#D4D0FF", "#3A2A9A"},
        /* GpuBusy       */ {"#8EDFA4", "#23803F"},
        /* MemBusy       */ {"#3FC3B0", "#0B7A6E"},
        /* CpuBusy       */ {"#C2E37E", "#5E7F00"},
        /* BusiestThread */ {"#8FAE45", "#3F5600"},
        /* GpuFan        */ {"#7FD8E6", "#0E7F93"},
        /* GpuFan2       */ {"#A8E6F0", "#0A6676"},
        /* SystemFan1    */ {"#5FA8F0", "#2A6CC0"},
        /* SystemFan2    */ {"#9AA0F5", "#5A50C0"},
        /* SystemFan3    */ {"#6FC7B0", "#1F8A70"},
        /* SystemFan4    */ {"#B9B0D8", "#7A5A9A"},
        /* SystemFan5    */ {"#8FB8C8", "#8A5A30"},
        /* Vram          */ {"#C6A8FF", "#6F3FC8"},
        /* Ram           */ {"#E89BF2", "#A6329F"},
        /* PageCache     */ {"#F4D0F8", "#7A2276"},
        /* MemFree       */ {"#9BE3C0", "#1E7A50"},
        /* Swap          */ {"#C27FD0", "#8A3AA0"},
        /* Fragmentation */ {"#A98BE0", "#4E2A9A"},
        /* Dirty         */ {"#FFC78A", "#B05A1A"},
        /* Faults        */ {"#FFC0C6", "#8E1E2A"},
        /* VramFragment. */ {"#FF9ED8", "#B02C78"},
        /* Pressure      */ {"#FF8C98", "#C42F3E"},
        /* Stalls        */ {"#C27FD0", "#8A3AA0"},
        /* PcieRx        */ {"#D9C7A0", "#7A6A45"},
        /* PcieTx        */ {"#B89E70", "#4A3818"},
        /* VideoDecode   */ {"#6FDDD2", "#0B8278"},
        /* VideoEncode   */ {"#4FB0C8", "#105E78"},
        /* Fps           */ {"#DCEB7A", "#6E8500"},
        /* FrameTime     */ {"#C8C060", "#8A7A00"},
        /* Waiting       */ {"#BCC6D2", "#4A5868"},
        /* Unclear       */ {nullptr, nullptr},
        /* Audio         */ {"#9DB4FF", "#3A5AC8"},
        /* VramPressure  */ {"#FF8C98", "#C42F3E"},
        /* FixHits       */ {"#6FDDD2", "#0B8278"},
        /* EventFailure  */ {"#FF8F5E", "#D2481A"},
        /* EventFallback */ {"#FFC54D", "#B87300"},
        /* EventBackoff  */ {"#F3E36A", "#8C7A00"},
        /* Routine       */ {"#BCC6D2", "#4A5868"},
        /* HwSlowdown    */ {"#FF8C98", "#C42F3E"},
        /* Accent        */ {"#7CB8FF", "#1B64C4"},
        /* Good          */ {"#8EDFA4", "#23803F"},
        /* Warn          */ {"#F6D365", "#A86A00"},
        /* Critical      */ {"#FF8C98", "#C42F3E"},
    };
    static_assert(std::size(kColors) == size_t(Category::Count), "a colour for each category");
    if (c == Category::Unclear)
        return muted;
    return QColor(QLatin1String(kColors[int(c)][dark ? 0 : 1]));
}

Category systemFanColor(size_t n)
{
    static const Category kColors[] = {Category::SystemFan1, Category::SystemFan2, Category::SystemFan3,
                                       Category::SystemFan4, Category::SystemFan5};
    return kColors[n % std::size(kColors)];
}

Category sensorColor(size_t n)
{
    static const Category kColors[] = {Category::Sensor1, Category::Sensor2, Category::Sensor3, Category::Sensor4,
                                       Category::Sensor5};
    return kColors[n % std::size(kColors)];
}

Theme Theme::fromPalette(const QPalette &palette)
{
    Theme t;
    t.dark = palette.color(QPalette::Window).lightness() < 128;
    t.text = palette.color(QPalette::WindowText);
    // Not PlaceholderText: some platform themes (gtk3) leave it black on a
    // dark palette. A mix of text and window colour reads in any palette.
    const QColor window = palette.color(QPalette::Window);
    constexpr double kText = 0.55;
    t.muted = QColor::fromRgbF(float(kText * t.text.redF() + (1 - kText) * window.redF()),
                               float(kText * t.text.greenF() + (1 - kText) * window.greenF()),
                               float(kText * t.text.blueF() + (1 - kText) * window.blueF()));
    const QColor base = palette.color(QPalette::Base);
    constexpr double kFrame = 0.2;
    t.frame = QColor::fromRgbF(float(kFrame * t.text.redF() + (1 - kFrame) * base.redF()),
                               float(kFrame * t.text.greenF() + (1 - kFrame) * base.greenF()),
                               float(kFrame * t.text.blueF() + (1 - kFrame) * base.blueF()));
    if (t.dark) {
        t.inset = palette.color(QPalette::Base).darker(115);
        t.grid = QColor(255, 255, 255, 15);
        t.gridMajor = QColor(255, 255, 255, 41);
        t.bandAlpha = 0.22;
    } else {
        t.inset = palette.color(QPalette::Base).darker(102);
        t.grid = QColor(0, 0, 0, 15);
        t.gridMajor = QColor(0, 0, 0, 46);
        t.bandAlpha = 0.16;
    }
    return t;
}

QColor tintOf(const QWidget *widget)
{
    for (const QWidget *w = widget; w; w = w->parentWidget()) {
        const QVariant v = w->property("gpuwatchTint");
        if (v.isValid())
            return v.value<QColor>();
    }
    return QColor();
}

QColor tinted(const QColor &c, const QColor &tint, double strength)
{
    if (!tint.isValid())
        return c;
    const double t = tint.alphaF() * strength;
    return QColor::fromRgbF(float(c.redF() + (tint.redF() - c.redF()) * t),
                            float(c.greenF() + (tint.greenF() - c.greenF()) * t),
                            float(c.blueF() + (tint.blueF() - c.blueF()) * t), c.alphaF());
}

void paintGlass(QPainter &p, const QWidget *widget, const QRectF &area, double strength)
{
    const QWidget *view = widget;
    QVariant glass;
    for (; view; view = view->parentWidget()) {
        glass = view->property("gpuwatchGlass");
        if (glass.isValid())
            break;
    }
    if (!view)
        return;
    const QPixmap pixmap = glass.value<QPixmap>();
    const QPoint offset = widget->mapTo(view, QPoint(0, 0));
    const QSizeF size = pixmap.deviceIndependentSize();
    const QRectF at(view->width() - size.width() - offset.x(), -offset.y(), size.width(), size.height());
    if (!at.intersects(area))
        return;
    p.save();
    p.setClipRect(area, Qt::IntersectClip);
    p.setOpacity(std::min(1.0, p.opacity() * view->property("gpuwatchGlassOpacity").toDouble() * strength));
    p.drawPixmap(at.topLeft(), pixmap);
    p.restore();
}

void paintPlate(QPainter &p, const QWidget *widget, const QPainterPath &shape)
{
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(Qt::NoPen);
    p.setBrush(tinted(widget->palette().color(QPalette::Window), tintOf(widget)));
    p.drawPath(shape);
    p.setClipPath(shape, Qt::IntersectClip);
    // Weaker than the sharp ornament around it, so the label stands out.
    paintGlass(p, widget, shape.boundingRect(), 0.8);
    p.restore();
}

Category rangeMarkColor(int number)
{
    static const Category kColors[] = {Category::GpuClock, Category::GpuBusy, Category::GpuPower, Category::Fps,
                                       Category::GpuFan};
    return kColors[size_t(std::max(number - 1, 0)) % std::size(kColors)];
}

void paintRangeMark(QPainter &p, const Theme &theme, const QRectF &area, const RangeMark &mark, bool label)
{
    const QColor base = mark.preview ? theme.text : theme.color(rangeMarkColor(mark.number));
    QColor fill = base;
    fill.setAlphaF(mark.preview ? 0.10 : 0.16);
    p.save();
    p.setRenderHint(QPainter::Antialiasing, false);
    p.fillRect(area, fill);
    QColor edge = base;
    edge.setAlphaF(0.8);
    QPen pen(edge, 0);
    if (mark.preview)
        pen.setStyle(Qt::DashLine);
    p.setPen(pen);
    p.drawLine(QPointF(area.left(), area.top()), QPointF(area.left(), area.bottom()));
    p.drawLine(QPointF(area.right(), area.top()), QPointF(area.right(), area.bottom()));
    if (label && !mark.preview && mark.number > 0) {
        QFont f = p.font();
        f.setBold(true);
        p.setFont(f);
        const QString text = QString::number(mark.number);
        const QFontMetricsF fm(f);
        const double d = std::max(fm.height(), fm.horizontalAdvance(text) + 6);
        const QRectF badge(area.left() + 3, area.top() + 3, d, d);
        if (badge.right() < area.right() + d) {
            p.setRenderHint(QPainter::Antialiasing, true);
            p.setPen(Qt::NoPen);
            p.setBrush(base);
            p.drawEllipse(badge);
            p.setPen(theme.dark ? QColor(Qt::black) : QColor(Qt::white));
            p.drawText(badge, Qt::AlignCenter, text);
        }
    }
    p.restore();
}
