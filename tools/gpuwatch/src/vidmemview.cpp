// SPDX-License-Identifier: MIT
#include "vidmemview.h"

#include "kpitiles.h"
#include "sensorcard.h"
#include "theme.h"
#include "vidmemchannel.h"

#include <QEvent>
#include <QResizeEvent>
#include <QHelpEvent>
#include <QPainter>
#include <QToolTip>

#include <algorithm>
#include <cmath>
#include <vector>

namespace {

constexpr uint32_t kBlockFrames = 32;   // 2 MiB of 64 KiB frames
constexpr int kBuckets = 15;            // 64 KiB .. 512 MiB, then 1 GiB and more
constexpr qint64 kGlowMs = 700;         // a changed block's afterglow
constexpr qint64 kRefusalMs = 3000;     // the mark of a refused allocation

QString mib(double bytes)
{
    const double m = bytes / (1024.0 * 1024.0);
    if (m >= 1024)
        return QStringLiteral("%1 GiB").arg(m / 1024, 0, 'f', 2);
    if (m >= 10)
        return QStringLiteral("%1 MiB").arg(m, 0, 'f', 0);
    if (m >= 1)
        return QStringLiteral("%1 MiB").arg(m, 0, 'f', 2);
    return QStringLiteral("%1 KiB").arg(bytes / 1024, 0, 'f', 0);
}

QString address(uint64_t a)
{
    return QStringLiteral("0x%1").arg(a, 0, 16);
}

QColor mix(const QColor &a, const QColor &b, double t)
{
    return QColor::fromRgbF(float(a.redF() + (b.redF() - a.redF()) * t), float(a.greenF() + (b.greenF() - a.greenF()) * t),
                            float(a.blueF() + (b.blueF() - a.blueF()) * t));
}

// The size label of a bucket: 64K, 1M, 1G+.
QString bucketLabel(int bucket)
{
    const uint64_t kib = uint64_t(64) << bucket;
    if (bucket == kBuckets - 1)
        return QStringLiteral("%1G+").arg(kib >> 20);
    if (kib >= 1024 * 1024)
        return QStringLiteral("%1G").arg(kib >> 20);
    if (kib >= 1024)
        return QStringLiteral("%1M").arg(kib >> 10);
    return QStringLiteral("%1K").arg(kib);
}

} // namespace

VidmemMapWidget::VidmemMapWidget(const VidmemChannel &channel, QWidget *parent)
    : QWidget(parent)
    , m_channel(channel)
{
    setMouseTracking(true);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    m_clock.start();
    m_glowTimer.setInterval(40);
    connect(&m_glowTimer, &QTimer::timeout, this, [this]() {
        const qint64 now = m_clock.elapsed();
        m_glows.erase(std::remove_if(m_glows.begin(), m_glows.end(),
                                     [&](const Glow &g) { return now - g.at >= kGlowMs; }),
                      m_glows.end());
        if (m_refusal.region >= 0 && now - m_refusal.at >= kRefusalMs)
            m_refusal.region = -1;
        if (m_glows.empty() && m_refusal.region < 0)
            m_glowTimer.stop();
        update();
    });
    refresh();
}

double VidmemMapWidget::glowLeft(qint64 at, qint64 now, qint64 length) const
{
    return std::clamp(1.0 - double(now - at) / double(length), 0.0, 1.0);
}

void VidmemMapWidget::refresh(int64_t refused)
{
    if (m_channel.generation() == m_generation)
        return;
    const qint64 now = m_clock.elapsed();
    // Changes only against the snapshot right before: after a pause (the
    // page out of sight) the old one says nothing about the last second.
    const bool next = m_generation && m_channel.generation() == m_generation + 1 && m_lastRefresh >= 0
                      && now - m_lastRefresh < 3000;
    m_generation = m_channel.generation();
    m_lastRefresh = now;
    std::vector<std::vector<vidmem::Block>> blocks;
    for (const vidmem::RegionMap &map : m_channel.maps())
        blocks.push_back(vidmem::blocks(map, kBlockFrames));
    bool same = blocks.size() == m_blocks.size();
    for (size_t r = 0; same && r < blocks.size(); ++r)
        same = blocks[r].size() == m_blocks[r].size();
    if (next) {
        for (const vidmem::Change &c : vidmem::changes(m_blocks, blocks))
            m_glows.push_back({c.region, c.block, c.allocated, now});
    }
    // A refused allocation: no address of its own, so the place that was
    // too small is marked, the largest free run.
    const vidmem::Summary &summary = m_channel.summary();
    if (next && refused > m_refused && m_refused >= 0 && summary.largestRegion >= 0 && summary.largestRun)
        m_refusal = {summary.largestRegion, summary.largestStart, summary.largestRun, now};
    m_refused = refused;
    m_blocks = std::move(blocks);
    if (!same)
        updateGeometry();
    if ((!m_glows.empty() || m_refusal.region >= 0) && !m_glowTimer.isActive())
        m_glowTimer.start();
    update();
}

int VidmemMapWidget::rowsFor(int columns) const
{
    int rows = 0;
    for (const auto &blocks : m_blocks)
        rows += int((blocks.size() + size_t(columns) - 1) / size_t(columns));
    return std::max(rows, 1);
}

VidmemMapWidget::Geometry VidmemMapWidget::geometry(int width, int height) const
{
    constexpr int kMaxPitch = 16;
    Geometry g;
    g.label = fontMetrics().horizontalAdvance(QStringLiteral("00 GiB")) + 8;
    // Room above the first row for its label, under the last for the legend.
    g.top = (fontMetrics().height() + 1) / 2;
    const int room = std::max(width - g.label, 64);
    const int grid = height > 0 ? height - g.top - fontMetrics().height() * 2 : 0;
    // The cells as large as width and height allow, with a power of two
    // from 64 on per row, so the rows' offsets stay round; of equal sizes
    // the fewest columns.
    g.columns = 64;
    g.pitch = 0;
    for (int columns = 64; columns <= 1024; columns *= 2) {
        int pitch = std::min(room / columns, kMaxPitch);
        if (grid > 0)
            pitch = std::min(pitch, grid / rowsFor(columns));
        if (pitch > g.pitch) {
            g.pitch = pitch;
            g.columns = columns;
        }
    }
    g.pitch = std::max(g.pitch, 2);
    g.cell = g.pitch >= 5 ? g.pitch - 1 : g.pitch;
    for (const auto &blocks : m_blocks) {
        g.firstRow.push_back(g.rows);
        g.rows += int((blocks.size() + size_t(g.columns) - 1) / size_t(g.columns));
    }
    g.rows = std::max(g.rows, 1);
    return g;
}

QSize VidmemMapWidget::sizeHint() const
{
    // Only as tall as needed, the spare height of the page comes by the
    // stretch, so the page does not scroll for the map's sake.
    return {128 * 7 + geometry(0, 0).label, minimumSizeHint().height()};
}

QSize VidmemMapWidget::minimumSizeHint() const
{
    // At least 3 px cells in a row of 256.
    const int w = 256 * 3 + geometry(0, 0).label;
    return {w, (fontMetrics().height() + 1) / 2 + rowsFor(256) * 3 + fontMetrics().height() * 2};
}

void VidmemMapWidget::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    const Theme theme = Theme::fromPalette(palette());
    const Geometry g = geometry(width(), height());
    const QColor free = mix(theme.inset, theme.text, 0.13);
    const QColor pinned = theme.color(Category::Vram);
    const QColor unpinned = theme.color(Category::GpuClock);
    const QColor busy = theme.color(Category::EventFallback);     // evicting, scrubbing
    const QColor bad = theme.color(Category::Critical);           // blacklisted
    const QColor outline = theme.color(Category::MemFree);
    const vidmem::Summary &summary = m_channel.summary();
    const int kColumns = g.columns;
    const double gib = double(kColumns) * kBlockFrames * double(m_channel.layout().frameSize) / double(1ULL << 30);
    // A label every so many rows that it is at least 1 GiB on and 3 rows apart.
    int every = 1;
    while (every * gib < 1 || every < 3)
        every *= 2;

    p.setFont(font());
    for (size_t r = 0; r < m_blocks.size(); ++r) {
        const auto &blocks = m_blocks[r];
        for (size_t b = 0; b < blocks.size(); ++b) {
            const int row = g.firstRow[r] + int(b / kColumns);
            const QRectF cell(g.label + int(b % kColumns) * g.pitch, g.top + row * g.pitch, g.cell, g.cell);
            const vidmem::Block &k = blocks[b];
            p.fillRect(cell, free);
            if (k.used) {
                QColor c = pinned;
                if (k.evicting + k.scrubbing > k.used / 2)
                    c = busy;
                else if (k.unpinned > k.used / 2)
                    c = unpinned;
                const double h = cell.height() * k.used / k.frames;
                p.fillRect(QRectF(cell.left(), cell.bottom() - h, cell.width(), h), c);
            }
            if (k.blacklist)
                p.fillRect(QRectF(cell.left(), cell.top(), cell.width(), std::max(1.0, cell.height() / 4)), bad);
        }
        // The rows' offsets in the region.
        const int rows = int((blocks.size() + kColumns - 1) / kColumns);
        p.setPen(theme.muted);
        for (int row = 0; row < rows; row += every) {
            const QRectF text(0, g.top + (g.firstRow[r] + row) * g.pitch - fontMetrics().height() / 2.0 + g.cell / 2.0,
                              g.label - 8, fontMetrics().height());
            p.drawText(text, Qt::AlignRight | Qt::AlignVCenter,
                       QStringLiteral("%1 GiB").arg(row * gib, 0, 'f', row * gib == std::floor(row * gib) ? 0 : 1));
        }
    }
    // The largest free run: its free part of each block tinted.
    if (summary.largestRegion >= 0 && size_t(summary.largestRegion) < m_blocks.size() && summary.largestRun) {
        const size_t r = size_t(summary.largestRegion);
        const uint64_t start = summary.largestStart, end = start + summary.largestRun;
        QColor tint = outline;
        tint.setAlphaF(0.55f);
        for (uint64_t b = start / kBlockFrames; b * kBlockFrames < end; ++b) {
            const uint64_t from = std::max(start, b * kBlockFrames), to = std::min(end, (b + 1) * kBlockFrames);
            const int row = g.firstRow[r] + int(b / kColumns);
            const QRectF cell(g.label + int(b % kColumns) * g.pitch, g.top + row * g.pitch, g.cell, g.cell);
            const double share = double(to - from) / m_blocks[r][b].frames;
            p.fillRect(QRectF(cell.left(), cell.top(), cell.width(), cell.height() * share), tint);
        }
    }

    // The afterglow of the blocks that changed in the last snapshot: their
    // new colour, taken or free, lightened and fading. Not in a colour of
    // its own: green is the largest free run's.
    const qint64 now = m_clock.elapsed();
    const QColor light = theme.text;
    for (const Glow &glow : m_glows) {
        if (glow.region >= m_blocks.size() || glow.block >= m_blocks[glow.region].size())
            continue;
        const int row = g.firstRow[glow.region] + int(glow.block / kColumns);
        const QRectF cell(g.label + int(glow.block % kColumns) * g.pitch, g.top + row * g.pitch, g.cell, g.cell);
        QColor c = light;
        // At most a 45 % tint, so the block's new colour shows from the start.
        c.setAlphaF(float(0.45 * glowLeft(glow.at, now, kGlowMs)));
        p.fillRect(cell.adjusted(-1, -1, 1, 1), c);
    }
    // A refused allocation: the largest free run of that moment tinted and
    // framed, with a dot on its first block.
    const QColor warn = theme.color(Category::Warn);
    if (m_refusal.region >= 0 && size_t(m_refusal.region) < m_blocks.size()) {
        const size_t r = size_t(m_refusal.region);
        const double left = glowLeft(m_refusal.at, now, kRefusalMs);
        QColor frame = warn;
        frame.setAlphaF(float(left));
        p.setPen(QPen(frame, 1));
        p.setBrush(Qt::NoBrush);
        const uint64_t first = m_refusal.start / kBlockFrames;
        for (uint64_t b = first; b * kBlockFrames < m_refusal.start + m_refusal.frames && b < m_blocks[r].size(); ++b) {
            const int row = g.firstRow[r] + int(b / kColumns);
            const QRectF cell(g.label + int(b % kColumns) * g.pitch, g.top + row * g.pitch, g.cell, g.cell);
            QColor fill = warn;
            fill.setAlphaF(float(0.45 * left));
            p.fillRect(cell, fill);
            p.drawRect(cell.adjusted(0.5, 0.5, -0.5, -0.5));
        }
        if (first < m_blocks[r].size()) {
            const int row = g.firstRow[r] + int(first / kColumns);
            const QPointF centre(g.label + int(first % kColumns) * g.pitch + g.cell / 2.0,
                                 g.top + row * g.pitch + g.cell / 2.0);
            p.setPen(Qt::NoPen);
            p.setBrush(frame);
            p.drawEllipse(centre, std::max(2.0, g.cell / 2.5), std::max(2.0, g.cell / 2.5));
        }
    }

    // The legend under the grid.
    const int y = g.top + g.rows * g.pitch + fontMetrics().height() / 2;
    const int box = fontMetrics().ascent() - 2;
    int x = g.label;
    auto key = [&](const QColor &c, double fill, const QString &text) {
        const QRectF r(x, y + (fontMetrics().height() - box) / 2.0, box, box);
        p.fillRect(r, free);
        if (fill > 0)
            p.fillRect(QRectF(r.left(), r.bottom() - r.height() * fill, r.width(), r.height() * fill), c);
        p.setPen(theme.muted);
        p.drawText(QRectF(x + box + 6, y, 1000, fontMetrics().height()), Qt::AlignLeft | Qt::AlignVCenter, text);
        x += box + 6 + fontMetrics().horizontalAdvance(text) + 18;
    };
    key(free, 0, tr("free"));
    key(pinned, 1, tr("pinned"));
    key(unpinned, 1, tr("unpinned (evictable)"));
    key(busy, 1, tr("evicting or scrubbing"));
    key(pinned, 0.35, tr("partly used (height)"));
    QColor tint = outline;
    tint.setAlphaF(0.55f);
    key(tint, 1, tr("largest free run"));
    QColor glowKey = mix(pinned, light, 0.45);
    key(glowKey, 1, tr("just changed"));
    key(warn, 1, tr("refused: largest run then"));
    if (summary.blacklist)
        key(bad, 0.25, tr("blacklisted"));
}

bool VidmemMapWidget::cellAt(const QPoint &pos, size_t &region, size_t &block) const
{
    const Geometry g = geometry(width(), height());
    if (pos.x() < g.label || g.pitch <= 0 || pos.y() < g.top)
        return false;
    const int column = (pos.x() - g.label) / g.pitch;
    const int row = (pos.y() - g.top) / g.pitch;
    if (column >= g.columns)
        return false;
    for (size_t r = 0; r < m_blocks.size(); ++r) {
        const int rows = int((m_blocks[r].size() + size_t(g.columns) - 1) / size_t(g.columns));
        if (row >= g.firstRow[r] && row < g.firstRow[r] + rows) {
            const size_t b = size_t(row - g.firstRow[r]) * size_t(g.columns) + size_t(column);
            if (b >= m_blocks[r].size())
                return false;
            region = r;
            block = b;
            return true;
        }
    }
    return false;
}

QString VidmemMapWidget::describe(size_t region, size_t block) const
{
    const vidmem::RegionMap &map = m_channel.maps()[region];
    const vidmem::Block &k = m_blocks[region][block];
    const uint64_t frameSize = m_channel.layout().frameSize;
    const uint64_t first = uint64_t(block) * kBlockFrames;
    const uint64_t start = map.region.base + first * frameSize;
    QString text = QStringLiteral("<b>%1</b> – %2<br>")
                       .arg(address(start), address(start + uint64_t(k.frames) * frameSize - 1));
    if (!k.used)
        text += tr("free, %1 frames of %2").arg(k.frames).arg(mib(double(frameSize)));
    else
        text += tr("%1 of %2 frames used").arg(k.used).arg(k.frames);
    QStringList states;
    if (k.used > k.unpinned)
        states << tr("%1 pinned").arg(k.used - k.unpinned);
    if (k.unpinned)
        states << tr("%1 unpinned").arg(k.unpinned);
    if (k.evicting)
        states << tr("%1 evicting").arg(k.evicting);
    if (k.scrubbing)
        states << tr("%1 scrubbing").arg(k.scrubbing);
    if (k.blacklist)
        states << tr("%1 blacklisted").arg(k.blacklist);
    if (k.used && !states.isEmpty())
        text += QStringLiteral(": ") + states.join(QStringLiteral(", "));
    // The free run at the block's first free frame.
    for (uint64_t f = first; f < first + k.frames; ++f) {
        if (!vidmem::isFree(map.frames[f]))
            continue;
        const vidmem::Run run = vidmem::runAt(map, f);
        text += QStringLiteral("<br>") + tr("free run at %1: %2 (%3 frames)")
                                             .arg(address(map.region.base + run.start * frameSize))
                                             .arg(mib(double(run.length * frameSize)))
                                             .arg(run.length);
        const vidmem::Summary &s = m_channel.summary();
        if (int(region) == s.largestRegion && run.start == s.largestStart)
            text += QStringLiteral(", ") + tr("the largest");
        break;
    }
    if (m_channel.maps().size() > 1)
        text += QStringLiteral("<br>") + tr("region %1").arg(map.region.id);
    return text;
}

bool VidmemMapWidget::event(QEvent *e)
{
    if (e->type() == QEvent::ToolTip) {
        auto *help = static_cast<QHelpEvent *>(e);
        size_t region = 0, block = 0;
        if (cellAt(help->pos(), region, block))
            QToolTip::showText(help->globalPos(), describe(region, block), this);
        else
            QToolTip::hideText();
        return true;
    }
    if (e->type() == QEvent::MouseMove && QToolTip::isVisible()) {
        // Follow the mouse from cell to cell while the tooltip shows.
        auto *move = static_cast<QMouseEvent *>(e);
        size_t region = 0, block = 0;
        if (cellAt(move->position().toPoint(), region, block))
            QToolTip::showText(move->globalPosition().toPoint(), describe(region, block), this);
    }
    return QWidget::event(e);
}

RunHistogram::RunHistogram(const VidmemChannel &channel, const ContigFail &contig, QWidget *parent)
    : QWidget(parent)
    , m_channel(channel)
    , m_contig(contig)
{
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    setMouseTracking(true);
}

void RunHistogram::refresh()
{
    if (m_channel.generation() == m_generation)
        return;
    m_generation = m_channel.generation();
    update();
}

QSize RunHistogram::sizeHint() const
{
    return {kBuckets * 48 + 40, 80};
}

QSize RunHistogram::minimumSizeHint() const
{
    return {kBuckets * 30 + 40, 80};
}

QRectF RunHistogram::plot() const
{
    const QFontMetrics fm = fontMetrics();
    return QRectF(14, 10 + fm.height() + 4, width() - 28, height() - 10 - 8 - 2 * fm.height() - 6);
}

void RunHistogram::buckets(std::vector<uint64_t> &runs, std::vector<uint64_t> &frames) const
{
    const vidmem::Summary &s = m_channel.summary();
    runs.assign(kBuckets, 0);
    frames.assign(kBuckets, 0);
    for (size_t i = 0; i < s.bucketRuns.size(); ++i) {
        const size_t k = std::min<size_t>(i, kBuckets - 1);
        runs[k] += s.bucketRuns[i];
        frames[k] += s.bucketFrames[i];
    }
}

void RunHistogram::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    // paintCard() leaves the painter in device pixels.
    p.save();
    paintCard(p, this);
    p.restore();
    const Theme theme = Theme::fromPalette(palette());
    QFont small = font();
    small.setPointSizeF(small.pointSizeF() * 0.85);
    p.setFont(small);
    const QFontMetrics fm(small);
    const double frame = double(m_channel.layout().frameSize);
    const QRectF plot = this->plot();

    p.setPen(theme.muted);
    p.drawText(QRectF(14, 10, width() - 28, fm.height()), Qt::AlignLeft | Qt::AlignVCenter,
               tr("Free runs by size: MiB free per size"));

    std::vector<uint64_t> runs, frames;
    buckets(runs, frames);
    double most = 0;
    for (uint64_t f : frames)
        most = std::max(most, double(f));
    const double bw = plot.width() / kBuckets;
    const QColor bar = theme.color(Category::MemFree);
    p.setPen(QPen(theme.grid, 1));
    p.drawLine(QPointF(plot.left(), plot.bottom() + 0.5), QPointF(plot.right(), plot.bottom() + 0.5));
    for (int i = 0; i < kBuckets; ++i) {
        const double x = plot.left() + i * bw;
        if (runs[size_t(i)] && most > 0) {
            // At least a sliver for a bucket with runs, so it shows.
            const double h = std::max(1.5, plot.height() * double(frames[size_t(i)]) / most);
            p.fillRect(QRectF(x + bw * 0.15, plot.bottom() - h, bw * 0.7, h), bar);
        }
        p.setPen(theme.muted);
        p.drawText(QRectF(x, plot.bottom() + 2, bw, fm.height()), Qt::AlignCenter, bucketLabel(i));
    }

    // The refused requests: on the same log scale as the buckets, so a
    // request lies right of every run too small for it.
    if (m_contig.available() && m_contig.value("count") && frame > 0) {
        const QColor mark = theme.color(Category::EventFailure);
        QString labels;
        auto line = [&](uint64_t bytes, const QString &text) {
            if (!bytes)
                return;
            const double pos = std::clamp(std::log2(std::max(double(bytes) / frame, 1.0)), 0.0, double(kBuckets));
            const double x = plot.left() + pos * bw;
            p.setPen(QPen(mark, 1.5, Qt::DashLine));
            p.drawLine(QPointF(x, plot.top()), QPointF(x, plot.bottom()));
            labels += (labels.isEmpty() ? QString() : QStringLiteral(" · ")) + text.arg(mib(double(bytes)));
        };
        line(m_contig.value("last_bytes"), tr("last refused %1"));
        line(m_contig.value("max_bytes"), tr("largest refused %1"));
        p.setPen(mark);
        p.drawText(QRectF(14, 10, width() - 28, fm.height()), Qt::AlignRight | Qt::AlignVCenter, labels);
    }
}

bool RunHistogram::event(QEvent *e)
{
    if (e->type() == QEvent::ToolTip) {
        auto *help = static_cast<QHelpEvent *>(e);
        const QRectF plot = this->plot();
        const int i = int((help->pos().x() - plot.left()) / (plot.width() / kBuckets));
        if (i < 0 || i >= kBuckets || plot.width() <= 0) {
            QToolTip::hideText();
            return true;
        }
        std::vector<uint64_t> runs, frames;
        buckets(runs, frames);
        const double frame = double(m_channel.layout().frameSize);
        const QString from = mib(frame * double(uint64_t(1) << i));
        const QString range = i == kBuckets - 1 ? tr("%1 and more").arg(from)
                                                : tr("%1 to %2").arg(from, mib(frame * double(uint64_t(2) << i)));
        QToolTip::showText(help->globalPos(),
                           tr("<b>Runs of %1</b><br>%2 runs, %3 free").arg(range).arg(runs[size_t(i)])
                               .arg(mib(frame * double(frames[size_t(i)]))),
                           this);
        return true;
    }
    return QWidget::event(e);
}

TilesRow::TilesRow(QWidget *tiles, QWidget *wide, QWidget *parent)
    : QWidget(parent)
    , m_tiles(tiles)
    , m_wide(wide)
{
    tiles->setParent(this);
    wide->setParent(this);
    QSizePolicy policy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    policy.setHeightForWidth(true);
    setSizePolicy(policy);
}

int TilesRow::tilesWidth() const
{
    QLayout *layout = m_tiles->layout();
    int w = 0;
    for (int i = 0; layout && i < layout->count(); ++i)
        w += layout->itemAt(i)->sizeHint().width() + (i ? 8 : 0);     // FlowLayout's spacing
    return w;
}

bool TilesRow::sideBySide(int width) const
{
    return width >= tilesWidth() + 8 + m_wide->minimumSizeHint().width();
}

int TilesRow::heightForWidth(int width) const
{
    if (sideBySide(width))
        return std::max(m_tiles->heightForWidth(tilesWidth()), m_wide->sizeHint().height());
    return m_tiles->heightForWidth(width) + 8 + m_wide->sizeHint().height();
}

void TilesRow::resizeEvent(QResizeEvent *)
{
    const int w = width();
    if (sideBySide(w)) {
        const int tw = tilesWidth();
        m_tiles->setGeometry(0, 0, tw, m_tiles->heightForWidth(tw));
        m_wide->setGeometry(tw + 8, 0, w - tw - 8, m_wide->sizeHint().height());
    } else {
        const int th = m_tiles->heightForWidth(w);
        m_tiles->setGeometry(0, 0, w, th);
        m_wide->setGeometry(0, th + 8, w, m_wide->sizeHint().height());
    }
    updateGeometry();
}
