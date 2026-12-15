// SPDX-License-Identifier: MIT
#include "statestrip.h"

#include <QPainter>
#include <QStringList>

#include <algorithm>
#include <tuple>
#include <utility>

#include "chartwidget.h"
#include "drivercounters.h"
#include "seriesstore.h"
#include "theme.h"

namespace {

constexpr int kRow = 6;     // px per row
constexpr int kGap = 1;     // between rows

// Opacity of a bucket's value in a row, 0..1; most is the most events of
// a bucket in view (Events rows).
double strength(const StateStrip::Row &row, const Bucket &b, double most)
{
    switch (row.kind) {
    case StateStrip::Row::Kind::Share:
        return b.avg();
    case StateStrip::Row::Kind::PState:
        // P0 full, P12 and above faint.
        return std::clamp(1.0 - b.avg() / 12.0, 0.08, 1.0);
    case StateStrip::Row::Kind::Link: {
        const double gen = std::floor(b.last / 100);
        return std::clamp(gen / 5.0, 0.1, 1.0);
    }
    case StateStrip::Row::Kind::Stack:
        return 1.0;
    case StateStrip::Row::Kind::Events:
        return eventStrength(b.sum, most);
    }
    return 0;
}

QString events(double count)
{
    const long n = std::lround(count);
    return n == 1 ? QStringLiteral("1 event") : QStringLiteral("%1 events").arg(n);
}

QString percent(double share)
{
    return share > 0 ? QStringLiteral("%1 %").arg(share * 100, 0, 'f', 0) : QString();
}

// The row's parts: its own, or those of a source that grows.
const std::vector<StateStrip::Part> &partsOf(const StateStrip::Row &row)
{
    return row.source ? *row.source : row.parts;
}

// Each part of a grouped row in the bucket at age_ns: its share, or its
// events in an Events row.
std::vector<double> partValues(const StateStrip::Row &row, int64_t now, int64_t age_ns)
{
    const bool events = row.kind == StateStrip::Row::Kind::Events;
    std::vector<double> values(partsOf(row).size(), 0.0);
    for (size_t k = 0; k < partsOf(row).size(); ++k) {
        const Bucket *pb = partsOf(row)[k].store->bucketAt(now, age_ns);
        const double v = pb && !pb->empty() ? (events ? pb->sum : pb->avg()) : 0.0;
        if (v > 0)
            values[k] = v;
    }
    return values;
}

// The colour of a grouped row's bucket at age_ns: its most severe part
// with a value, else the row's.
Category partColor(const StateStrip::Row &row, int64_t now, int64_t age_ns)
{
    if (partsOf(row).empty())
        return row.color;
    std::vector<int> ranks;
    for (const auto &part : partsOf(row))
        ranks.push_back(part.rank);
    const int k = mostSevere(partValues(row, now, age_ns), ranks);
    return k < 0 ? row.color : partsOf(row)[size_t(k)].color;
}

// A grouped row's bucket at age_ns: its largest share, and the colour of
// its most severe part with a share (the row's without).
std::pair<double, Category> partShare(const StateStrip::Row &row, int64_t now, int64_t age_ns)
{
    const std::vector<double> values = partValues(row, now, age_ns);
    std::vector<int> ranks;
    for (const auto &part : partsOf(row))
        ranks.push_back(part.rank);
    const int k = mostSevere(values, ranks);
    if (k < 0)
        return {0.0, row.color};
    return {*std::max_element(values.begin(), values.end()), partsOf(row)[size_t(k)].color};
}

} // namespace

StateStrip::StateStrip(const ChartWidget *chart, std::vector<Row> rows, QWidget *parent)
    : QWidget(parent)
    , m_chart(chart)
    , m_rows(std::move(rows))
    , m_stacks(m_rows.size())
{
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    setAttribute(Qt::WA_OpaquePaintEvent);
    // Every row stays, with or without something to show in view, so the
    // page keeps its layout from the start; the caller leaves out rows
    // without a source.
    m_visible.resize(m_rows.size());
    for (size_t i = 0; i < m_rows.size(); ++i)
        m_visible[i] = i;
    setFixedHeight(int(m_visible.size()) * (kRow + kGap));
}

void StateStrip::setCrosshair(double age)
{
    if (std::isnan(age) && std::isnan(m_crosshair))
        return;
    m_crosshair = age;
    update();
}

void StateStrip::setRangeMarks(std::vector<RangeMark> marks)
{
    if (marks.empty() && m_marks.empty())
        return;
    m_marks = std::move(marks);
    update();
}

QString StateStrip::toolTipAt(double age) const
{
    const int64_t now = m_chart->now();
    const Theme theme = Theme::fromPalette(palette());
    QString rows;
    bool any = false;
    // One line per state with a small LED: a filled circle in the state's
    // colour where it was active at that time, else an empty one in the
    // text colour (a yellow dot would hardly differ from the text).
    auto add = [&](Category color, bool on, const QString &name, const QString &value) {
        const QString led = on ? QStringLiteral("<td style=\"color:%1\">&#9679;</td>").arg(theme.color(color).name())
                               : QStringLiteral("<td>&#9675;</td>");
        rows += QStringLiteral("<tr>%1<td>&nbsp;%2</td><td align=\"right\">&nbsp;%3</td></tr>")
                    .arg(led, name.toHtmlEscaped(), value.toHtmlEscaped());
    };
    for (size_t i : m_visible) {
        const Row &row = m_rows[i];
        const Bucket *b = row.store->bucketAt(now, int64_t(age * 1e9));
        const bool have = b && !b->empty();
        any = any || have;
        switch (row.kind) {
        case Row::Kind::Share:
            if (!partsOf(row).empty()) {
                // The group, then each of its states that was active.
                const int64_t at = int64_t(age * 1e9);
                const auto [share, color] = partShare(row, now, at);
                add(color, share > 0, row.name, percent(share));
                const std::vector<double> values = partValues(row, now, at);
                for (size_t k = 0; k < partsOf(row).size(); ++k) {
                    if (values[k] > 0)
                        add(partsOf(row)[k].color, true, QStringLiteral("  ") + partsOf(row)[k].name, percent(values[k]));
                }
                break;
            }
            add(row.color, have && b->max > 0, row.name, have ? percent(b->avg()) : QString());
            break;
        case Row::Kind::PState:
            add(row.color, have, row.name, have ? QStringLiteral("P%1").arg(b->last, 0, 'f', 0) : QString());
            break;
        case Row::Kind::Link: {
            const int v = have ? int(b->last) : 0;
            add(row.color, have, row.name,
                have ? QStringLiteral("Gen%1 x%2").arg(v / 100).arg(v % 100) : QString());
            break;
        }
        case Row::Kind::Events: {
            const bool on = have && b->sum > 0;
            const int64_t at = int64_t(age * 1e9);
            add(on ? partColor(row, now, at) : row.color, on, row.name, on ? events(b->sum) : QString());
            // Below it each counter that counted, with its colour.
            if (on) {
                const std::vector<double> counts = partValues(row, now, at);
                for (size_t k = 0; k < partsOf(row).size(); ++k) {
                    if (counts[k] > 0)
                        add(partsOf(row)[k].color, true, QStringLiteral("  ") + partsOf(row)[k].name,
                            QString::number(std::lround(counts[k])));
                }
            }
            break;
        }
        case Row::Kind::Stack:
            // All states in their fixed order, so the LEDs keep their places.
            for (const Part &part : m_stacks[i]) {
                const Bucket *pb = part.store->bucketAt(now, int64_t(age * 1e9));
                const double share = pb && !pb->empty() ? pb->avg() : 0;
                add(part.color, share > 0, part.name, percent(share));
            }
            break;
        }
    }
    return !any ? QString()
                : QStringLiteral("<table cellspacing=\"0\" cellpadding=\"1\">%1</table>").arg(rows);
}

QString StateStrip::describe(double age) const
{
    const int64_t now = m_chart->now();
    QStringList lines;
    for (size_t i : m_visible) {
        const Row &row = m_rows[i];
        const Bucket *b = row.store->bucketAt(now, int64_t(age * 1e9));
        if (!b || b->empty())
            continue;
        switch (row.kind) {
        case Row::Kind::Share:
            if (!partsOf(row).empty()) {
                const std::vector<double> values = partValues(row, now, int64_t(age * 1e9));
                QStringList parts;
                for (size_t k = 0; k < partsOf(row).size(); ++k) {
                    if (values[k] > 0)
                        parts << QStringLiteral("%1 %2").arg(partsOf(row)[k].name, percent(values[k]));
                }
                if (!parts.isEmpty())
                    lines << QStringLiteral("%1: %2").arg(row.name, parts.join(QStringLiteral(", ")));
                break;
            }
            if (b->max > 0)
                lines << QStringLiteral("%1 %2 %").arg(row.name).arg(b->avg() * 100, 0, 'f', 0);
            break;
        case Row::Kind::PState:
            lines << QStringLiteral("%1 P%2").arg(row.name).arg(b->last, 0, 'f', 0);
            break;
        case Row::Kind::Link: {
            const int v = int(b->last);
            lines << QStringLiteral("%1 Gen%2 x%3").arg(row.name).arg(v / 100).arg(v % 100);
            break;
        }
        case Row::Kind::Events: {
            if (!(b->sum > 0))
                break;
            const std::vector<double> counts = partValues(row, now, int64_t(age * 1e9));
            QStringList parts;
            for (size_t k = 0; k < partsOf(row).size(); ++k) {
                if (counts[k] > 0)
                    parts << QStringLiteral("%1 %2").arg(partsOf(row)[k].name).arg(std::lround(counts[k]));
            }
            lines << (parts.isEmpty() ? QStringLiteral("%1: %2").arg(row.name, events(b->sum))
                                      : QStringLiteral("%1: %2 (%3)").arg(row.name, events(b->sum),
                                                                         parts.join(QStringLiteral(", "))));
            break;
        }
        case Row::Kind::Stack: {
            // The shares of the states at that time, largest first.
            std::vector<std::pair<double, QString>> shares;
            for (const Part &part : m_stacks[i]) {
                const Bucket *pb = part.store->bucketAt(now, int64_t(age * 1e9));
                if (pb && !pb->empty() && pb->avg() > 0)
                    shares.push_back({pb->avg(), part.name});
            }
            std::sort(shares.begin(), shares.end(),
                      [](const auto &a, const auto &b) { return a.first > b.first; });
            QStringList parts;
            for (const auto &[share, name] : shares)
                parts << QStringLiteral("%1 %2 %").arg(name).arg(share * 100, 0, 'f', 0);
            if (!parts.isEmpty())
                lines << QStringLiteral("%1: %2").arg(row.name, parts.join(QStringLiteral(", ")));
            break;
        }
        }
    }
    return lines.join(QLatin1Char('\n'));
}

std::vector<StateStrip::SummaryLine> StateStrip::summary(double oldest, double newest) const
{
    const int64_t now = m_chart->now();
    const int64_t from = int64_t(oldest * 1e9), to = int64_t(newest * 1e9);
    auto stats = [&](const SeriesStore *store) { return store->rangeStats(now, from, to); };
    std::vector<SummaryLine> lines;
    const QString none = QStringLiteral("–");
    auto pstate = [](double v) { return QStringLiteral("P%1").arg(std::lround(v)); };
    auto link = [](double v) {
        const int l = int(std::lround(v));
        return QStringLiteral("Gen%1 x%2").arg(l / 100).arg(l % 100);
    };
    for (size_t i : m_visible) {
        const Row &row = m_rows[i];
        const SeriesStore::RangeStats r = stats(row.store);
        const bool have = !std::isnan(r.min);
        switch (row.kind) {
        case Row::Kind::Share:
            if (!partsOf(row).empty()) {
                std::vector<double> shares;
                std::vector<int> ranks;
                for (const Part &part : partsOf(row)) {
                    const double v = stats(part.store).avg;
                    shares.push_back(std::isnan(v) ? 0.0 : v);
                    ranks.push_back(part.rank);
                }
                const int k = mostSevere(shares, ranks);
                const double most = *std::max_element(shares.begin(), shares.end());
                lines.push_back({row.name, have ? QStringLiteral("%1 %").arg(most * 100, 0, 'f', 0) : none,
                                 k < 0 ? row.color : partsOf(row)[size_t(k)].color, false, k >= 0});
                for (size_t n = 0; n < partsOf(row).size(); ++n) {
                    if (shares[n] > 0)
                        lines.push_back({partsOf(row)[n].name, QStringLiteral("%1 %").arg(shares[n] * 100, 0, 'f', 0),
                                         partsOf(row)[n].color, true, true});
                }
                break;
            }
            lines.push_back({row.name, have ? QStringLiteral("%1 %").arg(r.avg * 100, 0, 'f', 0) : none, row.color,
                             false, have && r.max > 0});
            break;
        case Row::Kind::PState:
            lines.push_back({row.name,
                             !have ? none
                             : std::lround(r.min) == std::lround(r.max)
                                 ? pstate(r.min)
                                 : QStringLiteral("%1–%2, avg %3").arg(pstate(r.min), pstate(r.max)).arg(r.avg, 0, 'f', 1),
                             row.color, false, have});
            break;
        case Row::Kind::Link:
            lines.push_back({row.name,
                             !have ? none
                             : std::lround(r.min) == std::lround(r.max) ? link(r.max)
                                                                        : QStringLiteral("%1 – %2").arg(link(r.min), link(r.max)),
                             row.color, false, have});
            break;
        case Row::Kind::Events: {
            const long total = std::lround(r.sum);
            std::vector<double> counts;
            std::vector<int> ranks;
            for (const Part &part : partsOf(row)) {
                counts.push_back(stats(part.store).sum);
                ranks.push_back(part.rank);
            }
            const int k = mostSevere(counts, ranks);
            lines.push_back({row.name, !have ? none : events(double(total)),
                             k < 0 ? row.color : partsOf(row)[size_t(k)].color, false, total > 0});
            for (size_t n = 0; n < partsOf(row).size(); ++n) {
                if (std::lround(counts[n]) > 0)
                    lines.push_back({partsOf(row)[n].name, QString::number(std::lround(counts[n])), partsOf(row)[n].color,
                                     true, true});
            }
            break;
        }
        case Row::Kind::Stack: {
            // Each state's share, normalized as in the row.
            std::vector<double> shares;
            double sum = 0;
            for (const Part &part : m_stacks[i]) {
                const double v = stats(part.store).avg;
                shares.push_back(std::isnan(v) ? 0.0 : v);
                sum += shares.back();
            }
            lines.push_back({row.name, sum > 0 ? QString() : none, row.color, false, sum > 0});
            for (size_t n = 0; n < m_stacks[i].size(); ++n) {
                if (shares[n] > 0)
                    lines.push_back({m_stacks[i][n].name, QStringLiteral("%1 %").arg(shares[n] / sum * 100, 0, 'f', 0),
                                     m_stacks[i][n].color, true, true});
            }
            break;
        }
        }
    }
    return lines;
}

QSize StateStrip::sizeHint() const
{
    return {200, int(m_visible.size()) * (kRow + kGap)};
}

QSize StateStrip::minimumSizeHint() const
{
    return sizeHint();
}

void StateStrip::setStack(size_t row, std::vector<Part> parts)
{
    m_stacks[row] = std::move(parts);
    update();
}

void StateStrip::paintStack(QPainter &p, const Theme &theme, size_t row, int y)
{
    const std::vector<Part> &parts = m_stacks[row];
    if (parts.empty())
        return;
    const TimeAxis &axis = m_chart->timeAxis();
    const int64_t now = m_chart->now();
    const double w = width();
    // The parts' buckets, newest first; their stores sample together.
    std::vector<std::vector<const Bucket *>> buckets(parts.size());
    for (size_t k = 0; k < parts.size(); ++k)
        parts[k].store->forEachNewestFirst([&](const Bucket &b, int) { buckets[k].push_back(&b); });
    size_t count = buckets[0].size();
    for (const auto &list : buckets)
        count = std::min(count, list.size());
    std::vector<const Bucket *> column(parts.size());
    for (size_t n = 0; n < count; ++n) {
        const Bucket &b = *buckets[0][n];
        const double age = double(now - b.end_ns) / 1e9;
        if (age > axis.span)
            break;
        for (size_t k = 0; k < parts.size(); ++k)
            column[k] = buckets[k][n];
        const std::vector<double> shares = stackShares(column);
        // Edges on whole device pixels: neighbouring buckets share them, so
        // no seam shows between them.
        const double dpr = devicePixelRatioF();
        const double x1 = std::round(axis.xOf(age) * w * dpr) / dpr;
        double x0 = std::round(axis.xOf(age + double(b.span_ns) / 1e9) * w * dpr) / dpr;
        if (x1 - x0 < 1 / dpr)
            x0 = x1 - 1 / dpr;
        // Whole pixel rows from the bottom up, the rounding carried on, so
        // the parts always fill the row exactly.
        double sum = 0;
        int done = 0;
        for (size_t k = 0; k < parts.size(); ++k) {
            sum += shares[k];
            const int top = int(std::lround(sum * kRow));
            if (top > done)
                p.fillRect(QRectF(x0, y + kRow - top, x1 - x0, top - done),
                           theme.color(parts[k].color));
            done = std::max(done, top);
        }
    }
}

void StateStrip::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    const Theme theme = Theme::fromPalette(palette());
    p.fillRect(rect(), palette().color(QPalette::Base));
    const TimeAxis &axis = m_chart->timeAxis();
    const int64_t now = m_chart->now();
    const double w = width();
    int y = 0;
    for (size_t i : m_visible) {
        const Row &row = m_rows[i];
        QColor track = theme.inset;
        p.fillRect(QRectF(0, y, w, kRow), track);
        if (row.kind == Row::Kind::Stack) {
            paintStack(p, theme, i, y);
            y += kRow + kGap;
            continue;
        }
        // The most events of a bucket in view, the top of an Events
        // row's scale.
        double most = 0;
        if (row.kind == Row::Kind::Events) {
            row.store->forEachNewestFirst([&](const Bucket &b, int) {
                if (!b.empty() && double(now - b.end_ns) / 1e9 <= axis.span)
                    most = std::max(most, b.sum);
            });
        }
        row.store->forEachNewestFirst([&](const Bucket &b, int) {
            if (b.empty())
                return;
            const double age = double(now - b.end_ns) / 1e9;
            if (age > axis.span)
                return;
            double s = strength(row, b, most);
            Category color = row.color;
            // A grouped row: its largest share, in the colour of its most
            // severe state, looked up in the middle of the bucket.
            if (row.kind == Row::Kind::Share && !partsOf(row).empty())
                std::tie(s, color) = partShare(row, now, (now - b.end_ns) + b.span_ns / 2);
            // Events: the colour of the bucket's most severe counter.
            if (row.kind == Row::Kind::Events)
                color = partColor(row, now, (now - b.end_ns) + b.span_ns / 2);
            if (s <= 0)
                return;
            const double x1 = axis.xOf(age) * w;
            const double x0 = axis.xOf(age + double(b.span_ns) / 1e9) * w;
            QColor c = theme.color(color);
            c.setAlphaF(s);
            p.fillRect(QRectF(x0, y, std::max(1.0, x1 - x0), kRow), c);
        });
        y += kRow + kGap;
    }
    for (const RangeMark &m : m_marks) {
        const double x0 = axis.xOf(std::min(m.oldest, axis.span)) * w, x1 = axis.xOf(std::max(m.newest, 0.0)) * w;
        if (x1 > x0)
            paintRangeMark(p, theme, QRectF(x0, 0, x1 - x0, height()), m, false);
    }
    if (!std::isnan(m_crosshair)) {
        const double x = std::round(axis.xOf(m_crosshair) * w) + 0.5;
        p.setPen(QPen(theme.text, 0));
        p.drawLine(QPointF(x, 0), QPointF(x, height()));
    }
}

std::vector<StateStrip::Row> eventRows(const DriverCounters &counters)
{
    std::vector<StateStrip::Row> rows;
    for (const auto &counter : counters.counters()) {
        const bool fix = counter->name == "fix_hits";
        StateStrip::Row row{fix ? QStringLiteral("Driver fixes") : QStringLiteral("VRAM pressure"), &counter->store,
                            fix ? Category::FixHits : Category::VramPressure, StateStrip::Row::Kind::Events};
        for (const auto &e : counter->entries) {
            const EventClass cls = eventClass(counter->name, e->name);
            // Not in the row's sum: it would only list them.
            if (cls == EventClass::Info)
                continue;
            Category color = Category::FixHits;
            switch (cls) {
            case EventClass::Info:
            case EventClass::Fix:
                break;
            case EventClass::Backoff:
                color = Category::EventBackoff;
                break;
            case EventClass::Fallback:
                color = Category::EventFallback;
                break;
            case EventClass::Failure:
                color = Category::EventFailure;
                break;
            }
            row.parts.push_back({QString::fromStdString(e->name), &e->store, color, int(cls)});
        }
        rows.push_back(std::move(row));
    }
    // VRAM pressure on top.
    std::stable_sort(rows.begin(), rows.end(), [](const StateStrip::Row &a, const StateStrip::Row &b) {
        return a.color == Category::VramPressure && b.color != Category::VramPressure;
    });
    return rows;
}
