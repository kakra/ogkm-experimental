// SPDX-License-Identifier: MIT
#include "chartwidget.h"

#include <QEvent>
#include <QPainter>
#include <QPainterPath>

#include <algorithm>
#include <cmath>
#include <cstring>

#include "bandfill.h"
#include "seriesstore.h"
#include "theme.h"
#include "valuescale.h"

namespace {

constexpr int kTickHeight = 16;
constexpr double kMinBarWidth = 2.0;

QString formatValue(double v, const QString &unit)
{
    QString n = std::abs(v) >= 100 || v == std::floor(v) ? QString::number(v, 'f', 0)
                                                         : QString::number(v, 'f', 1);
    return unit.isEmpty() ? n : n + QLatin1Char(' ') + unit;
}

// Round an automatic range outwards to steps of 1, 2 or 5 × 10^n, so it
// stays the same while the values move a little.
double niceStep(double span)
{
    double mag = std::pow(10.0, std::floor(std::log10(span / 4)));
    for (double m : {1.0, 2.0, 5.0, 10.0})
        if (span / (m * mag) <= 5)
            return m * mag;
    return 10 * mag;
}

QString tickLabel(double age)
{
    if (age >= 3600)
        return ChartWidget::tr("%1 h").arg(age / 3600);
    if (age >= 60)
        return ChartWidget::tr("%1 min").arg(age / 60);
    return ChartWidget::tr("%1 s").arg(age);
}

} // namespace

ChartWidget::ChartWidget(QWidget *parent)
    : QWidget(parent)
{
    // The static layer covers every pixel, so Qt needn't fill the card
    // background under the chart before each repaint.
    setAttribute(Qt::WA_OpaquePaintEvent, true);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
}

bool ChartWidget::Mirror::shows(int index) const
{
    return only.empty() || std::find(only.begin(), only.end(), index) != only.end();
}

void ChartWidget::addMirror(ChartWidget *mirror, std::vector<int> only)
{
    m_mirrors.push_back({mirror, std::move(only)});
    const Mirror &m = m_mirrors.back();
    for (size_t i = 0; i < m_series.size(); ++i) {
        if (m.shows(int(i)))
            mirror->addSeries(m_series[i]);
    }
    mirror->setRange(m_left.lo, m_left.hi, m_left.unit, m_left.fromZero);
    mirror->setRightRange(m_right.lo, m_right.hi, m_right.unit, m_right.fromZero);
    mirror->setLogScale(m_logFloor, m_logLeast, m_logMarks);
    mirror->setTimeAxis(m_axis);
    mirror->setSmooth(m_smooth);
    mirror->setShowAverage(m_showAverage);
    mirror->setNow(m_now);
}

void ChartWidget::addSeries(const ChartSeries &series)
{
    m_series.push_back(series);
    if (series.rightAxis)
        m_haveRight = true;
    // The axis labels and their colours depend on the series.
    m_staticKey.clear();
    for (const auto &m : m_mirrors) {
        if (m.shows(int(m_series.size()) - 1))
            m.chart->addSeries(series);
    }
    update();
}

void ChartWidget::setRange(double lo, double hi, const QString &unit, bool fromZero)
{
    for (const auto &m : m_mirrors)
        m.chart->setRange(lo, hi, unit, fromZero);
    if (m_left.lo == lo && m_left.hi == hi && m_left.unit == unit && m_left.fromZero == fromZero)
        return;
    m_left = {lo, hi, unit, fromZero};
    m_staticKey.clear();
    update();
}

void ChartWidget::setLogScale(double floor, double least, std::vector<double> marks)
{
    for (const Mirror &m : m_mirrors)
        m.chart->setLogScale(floor, least, marks);
    if (m_logFloor == floor && m_logLeast == least && m_logMarks == marks)
        return;
    m_logFloor = floor;
    m_logLeast = least;
    m_logMarks = std::move(marks);
    update();
}

void ChartWidget::setRightRange(double lo, double hi, const QString &unit, bool fromZero)
{
    for (const auto &m : m_mirrors)
        m.chart->setRightRange(lo, hi, unit, fromZero);
    if (m_right.lo == lo && m_right.hi == hi && m_right.unit == unit && m_right.fromZero == fromZero)
        return;
    m_right = {lo, hi, unit, fromZero};
    m_staticKey.clear();
    update();
}

void ChartWidget::setTimeAxis(const TimeAxis &axis)
{
    m_axis = axis;
    m_staticKey.clear();
    for (const auto &m : m_mirrors)
        m.chart->setTimeAxis(axis);
    update();
}

void ChartWidget::freezeAt(int64_t now_ns)
{
    if (m_frozen == now_ns)
        return;
    m_frozen = now_ns;
    if (now_ns)
        m_now = now_ns;
    update();
}

void ChartWidget::setNow(int64_t now_ns)
{
    for (const auto &m : m_mirrors)
        m.chart->setNow(now_ns);
    if (m_frozen)
        return;
    m_now = now_ns;
    // A hidden chart (another page) needs no repaint.
    if (isVisible())
        update();
}

void ChartWidget::setSmooth(bool smooth)
{
    m_smooth = smooth;
    for (const auto &m : m_mirrors)
        m.chart->setSmooth(smooth);
    update();
}

void ChartWidget::setShowAverage(bool show)
{
    m_showAverage = show;
    for (const auto &m : m_mirrors)
        m.chart->setShowAverage(show);
    update();
}

void ChartWidget::setCrosshair(double age)
{
    if (std::isnan(age) && std::isnan(m_crosshair))
        return;
    m_crosshair = age;
    update();
}

void ChartWidget::setRangeMarks(std::vector<RangeMark> marks)
{
    if (marks.empty() && m_marks.empty())
        return;
    m_marks = std::move(marks);
    update();
}

void ChartWidget::setHighlight(int series)
{
    if (m_highlight == series)
        return;
    m_highlight = series;
    update();
}

void ChartWidget::changeEvent(QEvent *event)
{
    if (event->type() == QEvent::PaletteChange || event->type() == QEvent::FontChange)
        m_staticKey.clear();
    QWidget::changeEvent(event);
}

QSize ChartWidget::sizeHint() const
{
    return {480, 150 + kTickHeight};
}

QSize ChartWidget::minimumSizeHint() const
{
    return {200, 80 + kTickHeight};
}

ChartWidget::Range ChartWidget::resolved(const Range &r, bool right) const
{
    if (!right && m_logFloor > 0) {
        // From the floor to a round step above the largest value in view.
        double hi = r.hi > r.lo ? r.hi : 0;
        if (!(r.hi > r.lo)) {
            const int64_t window = int64_t(m_axis.span * 1e9);
            for (const auto &s : m_series) {
                if (s.kind != ChartSeries::Kind::Gauge || s.rightAxis || !s.store)
                    continue;
                const SeriesStore::Extent e = s.store->extent(m_now, window);
                if (!std::isnan(e.max))
                    hi = std::max(hi, e.max);
            }
        }
        return {m_logFloor, valuescale::logTop(hi, std::max(m_logLeast, m_logFloor * 10)), r.unit, r.fromZero};
    }
    if (r.hi > r.lo)
        return r;

    // What the chart shows: a store keeps more than its span.
    const int64_t window = int64_t(m_axis.span * 1e9);
    double lo = INFINITY, hi = -INFINITY;
    for (const auto &s : m_series) {
        if (s.kind != ChartSeries::Kind::Gauge || s.rightAxis != right || !s.store)
            continue;
        const SeriesStore::Extent e = s.store->extent(m_now, window);
        if (!std::isnan(e.min)) {
            lo = std::min(lo, e.min);
            hi = std::max(hi, e.max);
        }
    }
    if (!(hi >= lo))
        return {0, 1, r.unit, r.fromZero};
    double step = niceStep(std::max(hi - lo, std::abs(hi) * 0.02 + 1e-9));
    double nlo = std::floor(lo / step) * step;
    double nhi = std::ceil(hi / step) * step;
    if (nhi <= nlo)
        nhi = nlo + step;
    // Values that can't go negative keep zero as the floor.
    if (lo >= 0)
        nlo = r.fromZero ? 0.0 : std::max(0.0, nlo);
    return {nlo, nhi, r.unit, r.fromZero};
}

void ChartWidget::updateStaticLayer(const Range &left, const Range &right,
                                    const QTransform &device)
{
    // The widget covers a fractional rectangle of device pixels at scales
    // like 1.25; the layer covers the pixels it touches and is drawn
    // shifted by the fraction, so it can be blitted 1:1.
    const qreal dpr = device.m11();
    const QRect pixels = device.mapRect(QRectF(rect())).toAlignedRect();
    const QPointF fraction = device.map(QPointF(0, 0)) - QPointF(pixels.topLeft());
    const QString key = QStringLiteral("%1x%2@%3+%4+%5 %6 %7 %8 %9 %10")
                            .arg(pixels.width()).arg(pixels.height()).arg(dpr)
                            .arg(fraction.x()).arg(fraction.y())
                            .arg(left.lo).arg(left.hi).arg(right.lo).arg(right.hi)
                            .arg(m_axis.span)
                          + (m_logFloor > 0 ? QStringLiteral(" log") : QString());
    m_staticOrigin = pixels.topLeft();
    if (key == m_staticKey && !m_static.isNull())
        return;
    m_staticKey = key;

    const Theme theme = Theme::fromPalette(palette());
    // RGB32: an opaque format lets Qt copy the rows instead of blending.
    m_static = QImage(pixels.size(), QImage::Format_RGB32);
    m_static.setDevicePixelRatio(dpr);
    // Opaque: what lies behind the chart is the card's background.
    const QWidget *behind = parentWidget() ? parentWidget() : this;
    m_static.fill(behind->palette().color(behind->backgroundRole()));
    m_staticView = QImage(m_static.constBits(), m_static.width(), m_static.height(),
                          m_static.bytesPerLine(), m_static.format());

    QPainter p(&m_static);
    p.translate(fraction / dpr);
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF plot(0, 0, width(), height() - kTickHeight);
    auto xOf = [&](double age) { return plot.left() + m_axis.xOf(age) * plot.width(); };

    QPainterPath frame;
    frame.addRoundedRect(plot, 6, 6);
    p.fillPath(frame, theme.inset);

    p.setRenderHint(QPainter::Antialiasing, false);
    for (double age : m_axis.gridAges()) {
        p.setPen(QPen(TimeAxis::isMajor(age) ? theme.gridMajor : theme.grid, 0));
        int x = int(std::round(xOf(age)));
        p.drawLine(x, int(plot.top()) + 1, x, int(plot.bottom()) - 2);
    }
    // A range that reaches below zero (only where a value does): a line
    // marks zero.
    if (left.lo < 0 && left.hi > 0) {
        const double f = -left.lo / (left.hi - left.lo);
        const int y = int(std::round(plot.bottom() - 2 - f * (plot.height() - 4)));
        p.setPen(QPen(theme.gridMajor, 0));
        p.drawLine(int(plot.left()) + 1, y, int(plot.right()) - 2, y);
    }
    p.setRenderHint(QPainter::Antialiasing);

    QFont small = font();
    small.setPointSizeF(small.pointSizeF() * 0.8);
    p.setFont(small);
    p.setPen(theme.muted);
    const QRectF inner = plot.adjusted(6, 2, -10, -2);
    bool gauges = std::any_of(m_series.begin(), m_series.end(), [](const ChartSeries &s) {
        return s.kind == ChartSeries::Kind::Gauge && !s.rightAxis;
    });
    // With two axes, each in the colour of its first line, so which line
    // reads on which axis shows.
    auto axisColor = [&](bool rightAxis) {
        if (!m_haveRight)
            return theme.muted;
        for (const ChartSeries &s : m_series) {
            if (s.rightAxis == rightAxis)
                return theme.color(s.category);
        }
        return theme.muted;
    };
    if (gauges) {
        p.setPen(axisColor(false));
        p.drawText(inner, Qt::AlignLeft | Qt::AlignTop, formatValue(left.hi, left.unit));
        p.drawText(inner, Qt::AlignLeft | Qt::AlignBottom, formatValue(left.lo, left.unit));
    }
    // On a log scale, a line at each mark in range with its value, left
    // out where it would crowd the top or bottom label.
    if (gauges && m_logFloor > 0) {
        const double rowHeight = QFontMetricsF(small).height();
        for (double mark : m_logMarks) {
            if (!(mark > left.lo && mark < left.hi))
                continue;
            const double f = valuescale::logFraction(mark, left.lo, left.hi);
            const double y = std::round(plot.bottom() - 2 - f * (plot.height() - 4));
            p.setRenderHint(QPainter::Antialiasing, false);
            p.setPen(QPen(theme.grid, 0, Qt::DashLine));
            p.drawLine(QPointF(plot.left() + 1, y), QPointF(plot.right() - 2, y));
            p.setRenderHint(QPainter::Antialiasing);
            if (y - plot.top() < rowHeight * 1.6 || plot.bottom() - y < rowHeight * 1.6)
                continue;
            p.setPen(theme.muted);
            const QString text = mark == std::round(mark) ? QString::number(mark, 'f', 0) : QString::number(mark, 'f', 1);
            p.drawText(QRectF(inner.left(), y - rowHeight, inner.width(), rowHeight), Qt::AlignLeft | Qt::AlignBottom,
                       text);
        }
    }
    if (m_haveRight) {
        p.setPen(axisColor(true));
        p.drawText(inner, Qt::AlignRight | Qt::AlignTop, formatValue(right.hi, right.unit));
        p.drawText(inner, Qt::AlignRight | Qt::AlignBottom, formatValue(right.lo, right.unit));
    }
    p.setPen(theme.muted);

    const QRectF ticks(0, plot.bottom(), width(), kTickHeight);
    QFontMetricsF fm(small);
    // "now" and the left edge come first, then the newer ticks; a label
    // that would touch one already placed is left out.
    std::vector<QString> texts{tr("now")};
    std::vector<TickLabel> labels{{double(width()), 0}};
    auto ages = m_axis.gridAges();
    for (auto it = ages.rbegin(); it != ages.rend(); ++it) {
        if (!TimeAxis::isMajor(*it))
            continue;
        texts.push_back(tickLabel(*it));
        labels.push_back({xOf(*it), 0});
    }
    for (size_t i = 0; i < texts.size(); ++i)
        labels[i].width = fm.horizontalAdvance(texts[i]);
    const auto placed = placeTickLabels(labels, width(), fm.horizontalAdvance(QLatin1Char(' ')));
    for (size_t i = 0; i < texts.size(); ++i) {
        if (!std::isnan(placed[i]))
            p.drawText(QRectF(placed[i], ticks.top(), labels[i].width, ticks.height()),
                       Qt::AlignVCenter, texts[i]);
    }
}

void ChartWidget::paintEvent(QPaintEvent *)
{
    const Theme theme = Theme::fromPalette(palette());
    const Range left = resolved(m_left, false);
    const Range right = resolved(m_right, true);

    QPainter p(this);
    updateStaticLayer(left, right, p.deviceTransform());
    if (m_static.isNull())
        return;
    // This frame: the static layer, copied into an image that stays.
    if (m_frame.size() != m_static.size() || m_frame.format() != m_static.format()) {
        m_frame = QImage(m_static.size(), m_static.format());
        m_frameView = QImage(m_frame.constBits(), m_frame.width(), m_frame.height(), m_frame.bytesPerLine(),
                             m_frame.format());
    }
    std::memcpy(m_frame.bits(), m_static.constBits(), size_t(m_static.sizeInBytes()));
    m_frame.setDevicePixelRatio(m_static.devicePixelRatio());
    // The card's frosted ornament, over the plot too, under the bands
    // and lines.
    {
        const QPointF fraction = p.deviceTransform().map(QPointF(0, 0)) - QPointF(m_staticOrigin);
        QPainter g(&m_frame);
        g.translate(fraction / m_frame.devicePixelRatio());
        paintGlass(g, this, QRectF(rect()));
    }

    const QRectF plot(0, 0, width(), height() - kTickHeight);
    const double w = plot.width(), h = plot.height();
    auto xOf = [&](double age) { return plot.left() + m_axis.xOf(age) * w; };
    auto ageOf = [&](int64_t t) { return double(m_now - t) / 1e9; };

    // The series are drawn in device pixels: under a fractional scale a
    // 1 px line in logical coordinates falls between two pixel rows with
    // coverage that changes along the line and from frame to frame. Line
    // points and band edges sit on pixel row centres (y snapped, x free),
    // so a flat line is one even row.
    const QTransform device = p.deviceTransform();
    auto onRow = [](double y) { return std::floor(y) + 0.5; };
    auto dev = [&](double x, double y) {
        const QPointF d = device.map(QPointF(x, y));
        return QPointF(d.x(), onRow(d.y()));
    };
    auto devRaw = [&](double x, double y) { return device.map(QPointF(x, y)); };
    const double dpr = device.m11();

    // A cosmetic line across the plot at the mean of the last
    // kAverageWindow; for counters the mean count per sample, the scale of
    // the bars. The first series' is dashed, the second's dotted, so two
    // of them stay apart; a dimmed series' fades with it.
    auto drawAverage = [&](size_t index, const ChartSeries &s, const auto &yOf) {
        if (!m_showAverage)
            return;
        const double mean = s.store->recentMean(m_now, kAverageWindow);
        if (std::isnan(mean))
            return;
        QColor c = theme.color(s.category);
        const bool dimmed = m_highlight >= 0 && int(index) != m_highlight;
        c.setAlphaF(dimmed ? 0.1 : 0.5);
        QPen pen(c, 1.0);
        pen.setCosmetic(true);
        if (index == 0) {
            pen.setDashPattern({6, 4});
        } else {
            pen.setCapStyle(Qt::RoundCap);
            pen.setDashPattern({1.5, 3});
        }
        p.setRenderHint(QPainter::Antialiasing, false);
        p.setPen(pen);
        p.drawLine(dev(plot.left(), yOf(mean)), dev(plot.right(), yOf(mean)));
    };

    // A highlighted series is drawn last, over the dimmed others.
    std::vector<size_t> order;
    for (size_t i = 0; i < m_series.size(); ++i) {
        if (int(i) != m_highlight)
            order.push_back(i);
    }
    if (m_highlight >= 0 && size_t(m_highlight) < m_series.size())
        order.push_back(size_t(m_highlight));

    auto bandColor = [&](size_t index) {
        QColor band = theme.color(m_series[index].category);
        band.setAlphaF(theme.bandAlpha * (m_highlight >= 0 && int(index) != m_highlight ? 0.2 : 1.0));
        return band;
    };
    auto yIn = [&](const Range &r, double v) {
        double f = &r == &left && m_logFloor > 0 ? valuescale::logFraction(v, r.lo, r.hi) : (v - r.lo) / (r.hi - r.lo);
        return plot.bottom() - 2 - std::clamp(f, 0.0, 1.0) * (h - 4);
    };

    // The bands, written into the frame's pixels column by column: Qt's
    // polygon fill took most of a repaint's time, and the more the longer
    // and the less even the series. "Smooth" has them antialiased, from
    // Qt, with the lines below.
    if (!m_smooth) {
        const QRectF inside = device.mapRect(plot.adjusted(1, 1, -1, -1)).translated(-QPointF(m_staticOrigin));
        // Rounded as QPainter rounds the clip of the lines.
        const BandClip clip{std::max(0, qRound(inside.left())), std::max(0, qRound(inside.top())),
                            std::min(m_frame.width(), qRound(inside.right())),
                            std::min(m_frame.height(), qRound(inside.bottom()))};
        auto *pixels = reinterpret_cast<uint32_t *>(m_frame.bits());
        const std::ptrdiff_t stride = m_frame.bytesPerLine() / 4;
        std::vector<BandPoint> points;
        for (size_t index : order) {
            const ChartSeries &s = m_series[index];
            if (!s.store || s.kind != ChartSeries::Kind::Gauge)
                continue;
            const Range &r = s.rightAxis ? right : left;
            const QColor band = bandColor(index);
            auto flush = [&]() {
                fillBand(pixels, stride, clip, points.data(), points.size(), band.rgb() & 0xffffff,
                         int(std::lround(band.alphaF() * 256)));
                points.clear();
            };
            s.store->forEachNewestFirst([&](const Bucket &b, int) {
                const double age = ageOf(b.end_ns);
                if (age > m_axis.span)
                    return;
                if (b.empty()) {
                    flush();
                    return;
                }
                const double x = xOf(age);
                const QPointF top = dev(x, yIn(r, b.max)) - m_staticOrigin, bottom = dev(x, yIn(r, b.min)) - m_staticOrigin;
                points.push_back({top.x(), top.y(), bottom.y()});
            });
            flush();
        }
    }

    // Blit in device pixels: under a fractional scale Qt would send the
    // frame through its transformed (resampling) path.
    p.setWorldTransform(device.inverted());
    p.drawImage(m_staticOrigin, m_frameView);
    // A rectangle clip stays on the fast path; a rounded path clip would
    // send every primitive through the mask.
    p.resetTransform();
    p.setClipRect(plot.adjusted(1, 1, -1, -1));
    p.setWorldTransform(device.inverted());

    for (size_t index : order) {
        const ChartSeries &s = m_series[index];
        if (!s.store)
            continue;
        const bool dimmed = m_highlight >= 0 && int(index) != m_highlight;
        QColor color = theme.color(s.category);
        if (dimmed)
            color.setAlphaF(0.2);
        const QColor band = bandColor(index);

        if (s.kind == ChartSeries::Kind::Counter) {
            // Scaled to the bars in sight, not to a burst older than the
            // span that the store still keeps.
            const double top = std::max(1.0, s.store->extent(m_now, int64_t(m_axis.span * 1e9)).maxSum);
            s.store->forEachNewestFirst([&](const Bucket &b, int) {
                if (b.empty() || b.sum <= 0)
                    return;
                double x1 = xOf(ageOf(b.end_ns));
                double x0 = xOf(ageOf(b.end_ns) + b.span_ns / 1e9);
                if (x1 - x0 < kMinBarWidth)
                    x0 = x1 - kMinBarWidth;
                double bh = std::max(2.0, b.sum / top * (h - 4));
                p.fillRect(device.mapRect(QRectF(x0, plot.bottom() - bh, x1 - x0, bh)), color);
            });
            drawAverage(index, s, [&](double v) { return plot.bottom() - std::max(2.0, v / top * (h - 4)); });
            continue;
        }

        const Range &r = s.rightAxis ? right : left;
        auto yOf = [&](double v) { return yIn(r, v); };

        QPolygonF line, upper, lower;
        auto flush = [&]() {
            // The translucent band shows little difference with antialiasing
            // but costs about five times as much. Without, it is in the
            // frame already.
            if (m_smooth && upper.size() > 1) {
                QPolygonF poly = upper;
                for (auto it = lower.rbegin(); it != lower.rend(); ++it)
                    poly << *it;
                p.setRenderHint(QPainter::Antialiasing, true);
                p.setPen(Qt::NoPen);
                p.setBrush(band);
                p.drawPolygon(poly);
            }
            // A cosmetic 1 px pen takes the fast cosmetic stroker, about ten
            // times cheaper than a wide pen, and stays antialiased. "Smooth"
            // draws the wider stroked line.
            if (line.size() > 1) {
                p.setRenderHint(QPainter::Antialiasing, true);
                QPen pen = m_smooth ? QPen(color, 1.8 * dpr, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin)
                                    : QPen(color, 1.0);
                pen.setCosmetic(!m_smooth);
                p.setPen(pen);
                p.setBrush(Qt::NoBrush);
                p.drawPolyline(line);
            }
            line.clear();
            upper.clear();
            lower.clear();
        };

        double lastValue = NAN;
        s.store->forEachNewestFirst([&](const Bucket &b, int) {
            double age = ageOf(b.end_ns);
            if (age > m_axis.span)
                return;
            if (b.empty()) {
                flush();
                return;
            }
            if (std::isnan(lastValue))
                lastValue = b.last;
            double x = xOf(age);
            line << dev(x, yOf(b.avg()));
            upper << dev(x, yOf(b.max));
            lower << dev(x, yOf(b.min));
        });
        flush();

        if (!std::isnan(lastValue)) {
            double y = yOf(lastValue);
            QPolygonF marker{devRaw(plot.right(), y - 5), devRaw(plot.right() - 7, y),
                             devRaw(plot.right(), y + 5)};
            p.setPen(Qt::NoPen);
            p.setBrush(color);
            p.drawPolygon(marker);
        }
        drawAverage(index, s, yOf);
    }

    if (!m_marks.empty()) {
        p.save();
        p.resetTransform();
        for (const RangeMark &m : m_marks) {
            const double x0 = xOf(std::min(m.oldest, m_axis.span)), x1 = xOf(std::max(m.newest, 0.0));
            if (x1 > x0)
                paintRangeMark(p, theme, QRectF(x0, plot.top() + 1, x1 - x0, plot.height() - 2), m, true);
        }
        p.restore();
    }

    if (!std::isnan(m_crosshair)) {
        const QColor line = theme.text;
        p.setRenderHint(QPainter::Antialiasing, false);
        p.setPen(QPen(line, 0));
        const double x = std::floor(devRaw(xOf(m_crosshair), 0).x()) + 0.5;
        p.drawLine(QPointF(x, devRaw(0, plot.top()).y()), QPointF(x, devRaw(0, plot.bottom()).y()));
    }
}
