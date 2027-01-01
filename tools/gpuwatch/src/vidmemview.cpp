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
        blocks.push_back(vidmem::blocks(map, kBlockFrames, lead(map)));
    m_heat.clear();
    for (const vidmem::RegionMap &map : m_channel.maps())
        m_heat.push_back(vidmem::blockHeat(map, kBlockFrames, lead(map)));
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

int VidmemMapWidget::regionRows(size_t blocks, int columns)
{
    return int((blocks + size_t(columns) - 1) / size_t(columns));
}

const std::vector<VidmemMapWidget::Curve> &VidmemMapWidget::curves(int columns) const
{
    std::vector<size_t> sizes;
    for (const auto &b : m_blocks)
        sizes.push_back(b.size());
    if (columns == m_curveColumns && sizes == m_curveSizes)
        return m_curves;
    m_curveColumns = columns;
    m_curveSizes = sizes;
    m_curves.clear();
    // Bands of about an eighth of the columns in rows (16 of 128), in
    // address order top to bottom, that together fill the region's rows:
    // the rows split as evenly as they go, the longer bands first. The
    // last band's curve ends short by what the last row lacks.
    const int target = std::clamp(columns / 8, 4, 32);
    for (size_t n : sizes) {
        Curve c;
        const int rows = regionRows(n, columns);
        const int count = std::max(1, (rows + target / 2) / target);
        c.cellOf.assign(n, 0);
        c.blockAt.assign(size_t(rows) * size_t(columns), -1);
        int row = 0;
        size_t block = 0;
        for (int k = 0; k < count && block < n; ++k) {
            const int height = rows / count + (k < rows % count);
            c.bands.push_back({row, height, block});
            for (uint32_t cell : vidmem::hilbertCurve(uint32_t(columns), uint32_t(height))) {
                if (block >= n)
                    break;
                const uint32_t at = uint32_t(row) * uint32_t(columns) + cell;
                c.cellOf[block] = at;
                c.blockAt[at] = int32_t(block);
                ++block;
            }
            row += height;
        }
        m_curves.push_back(std::move(c));
    }
    return m_curves;
}

int VidmemMapWidget::rowsFor(int columns) const
{
    int rows = 0;
    for (const auto &blocks : m_blocks)
        rows += regionRows(blocks.size(), columns);
    return std::max(rows, 1);
}

QRectF VidmemMapWidget::cellRect(const Geometry &g, size_t region, size_t block) const
{
    int column = int(block % size_t(g.columns)), row = int(block / size_t(g.columns));
    if (g.curve) {
        const Curve &c = curves(g.columns)[region];
        column = int(c.cellOf[block] % uint32_t(g.columns));
        row = int(c.cellOf[block] / uint32_t(g.columns));
    }
    return QRectF(g.label + column * g.pitch, g.top + (g.firstRow[region] + row) * g.pitch, g.cell, g.cell);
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
    g.curve = m_arrangement == Arrangement::Hilbert;
    for (const auto &blocks : m_blocks) {
        g.firstRow.push_back(g.rows);
        g.rows += regionRows(blocks.size(), g.columns);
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

uint32_t VidmemMapWidget::lead(const vidmem::RegionMap &map) const
{
    return vidmem::leadFrames(map, m_channel.layout().frameSize, kBlockFrames);
}

uint32_t VidmemMapWidget::leadOf(size_t region) const
{
    const auto &maps = m_channel.maps();
    return region < maps.size() ? lead(maps[region]) : 0;
}

void VidmemMapWidget::setMode(Mode mode)
{
    if (m_mode == mode)
        return;
    m_mode = mode;
    update();
}

void VidmemMapWidget::setArrangement(Arrangement arrangement)
{
    if (m_arrangement == arrangement)
        return;
    m_arrangement = arrangement;
    updateGeometry();
    update();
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
    // The heat mode's ramp: from a used cell without colour to orange (no
    // pure red on the bluish background, no yellow: that marks refusals).
    const QColor cold = mix(free, theme.text, 0.32);
    const QColor hot = theme.color(Category::EventFailure);
    auto heatColor = [&](double h) { return mix(cold, hot, std::sqrt(std::clamp(h, 0.0, 1.0))); };
    const bool heatMode = m_mode == Mode::Heat;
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
            QRectF cell = cellRect(g, r, b);
            const vidmem::Block &k = blocks[b];
            // A partial block at a region's edge is as narrow as its share
            // of frames, from the side it meets the next full block.
            if (k.frames < kBlockFrames) {
                const double w = std::max(1.0, cell.width() * k.frames / kBlockFrames);
                cell = b == 0 ? QRectF(cell.right() - w, cell.top(), w, cell.height())
                              : QRectF(cell.left(), cell.top(), w, cell.height());
            }
            p.fillRect(cell, free);
            if (k.used && heatMode) {
                // Filled by its share of used frames as in the state mode,
                // but from a heat of 0.25 on the whole cell: a single hot
                // page must not be a thin line.
                const float h = r < m_heat.size() && b < m_heat[r].size() ? m_heat[r][b] : 0.0f;
                const double fill = std::max(double(k.used) / k.frames, std::min(1.0, h * 4.0));
                p.fillRect(QRectF(cell.left(), cell.bottom() - cell.height() * fill, cell.width(), cell.height() * fill),
                           heatColor(h));
            } else if (k.used) {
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
        // The rows' offsets in the region; along the curves, the bands'.
        // With a partial first block, a little before the round ones.
        const double blockGib = double(m_channel.layout().frameSize) / double(1ULL << 30);
        p.setPen(theme.muted);
        auto label = [&](int row, double at) {
            const QRectF text(0, g.top + (g.firstRow[r] + row) * g.pitch - fontMetrics().height() / 2.0 + g.cell / 2.0,
                              g.label - 8, fontMetrics().height());
            p.drawText(text, Qt::AlignRight | Qt::AlignVCenter,
                       QStringLiteral("%1 GiB").arg(at, 0, 'f', at == std::floor(at) ? 0 : 1));
        };
        if (g.curve) {
            int last = -fontMetrics().height();
            for (const Curve::Band &band : curves(kColumns)[r].bands) {
                if ((band.row - last) * g.pitch < fontMetrics().height())
                    continue;
                label(band.row, std::round(double(vidmem::blockStart(band.block, kBlockFrames, leadOf(r))) * blockGib * 10)
                                    / 10);
                last = band.row;
            }
        } else {
            const int rows = regionRows(blocks.size(), kColumns);
            for (int row = 0; row < rows; row += every)
                label(row, std::round(double(vidmem::blockStart(uint64_t(row) * kColumns, kBlockFrames, leadOf(r)))
                                      * blockGib * 10) / 10);
        }
    }
    // The largest free run: its free part of each block tinted.
    if (summary.largestRegion >= 0 && size_t(summary.largestRegion) < m_blocks.size() && summary.largestRun) {
        const size_t r = size_t(summary.largestRegion);
        const uint64_t start = summary.largestStart, end = start + summary.largestRun;
        QColor tint = outline;
        tint.setAlphaF(0.55f);
        const uint32_t l = leadOf(r);
        for (uint64_t b = vidmem::blockOf(start, kBlockFrames, l);
             b < m_blocks[r].size() && vidmem::blockStart(b, kBlockFrames, l) < end; ++b) {
            const uint64_t from = std::max(start, vidmem::blockStart(b, kBlockFrames, l));
            const uint64_t to = std::min(end, vidmem::blockStart(b + 1, kBlockFrames, l));
            const QRectF cell = cellRect(g, r, b);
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
        const QRectF cell = cellRect(g, glow.region, glow.block);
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
        const uint32_t l = leadOf(r);
        const uint64_t first = vidmem::blockOf(m_refusal.start, kBlockFrames, l);
        for (uint64_t b = first;
             b < m_blocks[r].size() && vidmem::blockStart(b, kBlockFrames, l) < m_refusal.start + m_refusal.frames; ++b) {
            const QRectF cell = cellRect(g, r, b);
            QColor fill = warn;
            fill.setAlphaF(float(0.45 * left));
            p.fillRect(cell, fill);
            p.drawRect(cell.adjusted(0.5, 0.5, -0.5, -0.5));
        }
        if (first < m_blocks[r].size()) {
            const QPointF centre = cellRect(g, r, first).center();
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
    if (heatMode) {
        key(cold, 1, tr("used, packed or large"));
        key(heatColor(0.25), 1, tr("splits free memory"));
        key(hot, 1, tr("small island between large free runs"));
    } else {
        key(pinned, 1, tr("pinned"));
        key(unpinned, 1, tr("unpinned (evictable)"));
        key(busy, 1, tr("evicting or scrubbing"));
        key(pinned, 0.35, tr("partly used (height)"));
    }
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
        const int rows = regionRows(m_blocks[r].size(), g.columns);
        if (row >= g.firstRow[r] && row < g.firstRow[r] + rows) {
            size_t b = size_t(row - g.firstRow[r]) * size_t(g.columns) + size_t(column);
            if (g.curve) {
                const int32_t at = curves(g.columns)[r].blockAt[b];
                if (at < 0)
                    return false;
                b = size_t(at);
            }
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
    const uint64_t first = vidmem::blockStart(block, kBlockFrames, leadOf(region));
    const uint64_t start = map.region.base + first * frameSize;
    QString text = QStringLiteral("<b>%1</b> – %2<br>")
                       .arg(address(start), address(start + uint64_t(k.frames) * frameSize - 1));
    if (k.frames < kBlockFrames)
        text += tr("partial block at the region's %1, %2 of %3 frames; never a free 2 MiB block")
                    .arg(block == 0 ? tr("start") : tr("end"))
                    .arg(k.frames)
                    .arg(kBlockFrames)
                + QStringLiteral("<br>");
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
    if (k.used && region < m_heat.size() && block < m_heat[region].size() && m_heat[region][block] > 0.005f)
        text += QStringLiteral("<br>") + tr("splits the free memory around it: heat %1 %").arg(qRound(m_heat[region][block] * 100));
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
    : SizeHistogram(parent)
    , m_channel(channel)
    , m_contig(contig)
{
    setTitle(tr("Free runs by size: MiB free per size"), tr("runs"));
}

void RunHistogram::refresh()
{
    if (m_channel.generation() == m_generation)
        return;
    m_generation = m_channel.generation();
    const vidmem::Summary &s = m_channel.summary();
    const double frame = double(m_channel.layout().frameSize);
    std::vector<Bucket> buckets(kBuckets);
    for (int i = 0; i < kBuckets; ++i) {
        const QString from = mib(frame * double(uint64_t(1) << i));
        buckets[size_t(i)].label = bucketLabel(i);
        buckets[size_t(i)].range = i == kBuckets - 1 ? tr("%1 and more").arg(from)
                                                     : tr("%1 to %2").arg(from, mib(frame * double(uint64_t(2) << i)));
    }
    for (size_t i = 0; i < s.bucketRuns.size(); ++i) {
        Bucket &b = buckets[std::min<size_t>(i, kBuckets - 1)];
        b.count += s.bucketRuns[i];
        b.bytes += frame * double(s.bucketFrames[i]);
    }
    setBuckets(std::move(buckets));
    // The refused requests: on the same log scale as the buckets, so a
    // request lies right of every run too small for it.
    std::vector<Mark> marks;
    if (m_contig.available() && m_contig.value("count") && frame > 0) {
        auto mark = [&](uint64_t bytes, const QString &text) {
            if (bytes)
                marks.push_back({std::log2(std::max(double(bytes) / frame, 1.0)), text.arg(mib(double(bytes)))});
        };
        mark(m_contig.value("last_bytes"), tr("last refused %1"));
        mark(m_contig.value("max_bytes"), tr("largest refused %1"));
    }
    setMarks(std::move(marks));
}

namespace {

// A bound in ns as a short label: 1µ, 512µ, 1m, 16m (16.384 ms; the
// tooltip has it exactly).
QString shortTime(uint64_t ns)
{
    if (ns >= 1'000'000)
        return QStringLiteral("%1m").arg(std::floor(double(ns) / 1e6), 0, 'f', 0);
    if (ns >= 1'000)
        return QStringLiteral("%1µ").arg(double(ns) / 1e3, 0, 'f', ns % 1'000 ? 1 : 0);
    return QStringLiteral("%1n").arg(ns);
}

QString longTime(uint64_t ns)
{
    if (ns >= 1'000'000)
        return QStringLiteral("%1 ms").arg(double(ns) / 1e6, 0, 'f', ns % 1'000'000 ? 3 : 0);
    if (ns >= 1'000)
        return QStringLiteral("%1 µs").arg(double(ns) / 1e3, 0, 'f', ns % 1'000 ? 1 : 0);
    return QStringLiteral("%1 ns").arg(ns);
}

} // namespace

LatencyHistogram::LatencyHistogram(const PmaLatency &latency, QWidget *parent)
    : SizeHistogram(parent)
    , m_latency(latency)
{
    setTitle(tr("VRAM allocation waits, last minute (log scale)"), tr("allocations"));
    setSeries({{tr("allocated"), Category::Good}, {tr("refused"), Category::EventFailure},
               {tr("scrub wait"), Category::Waiting}},
              true);
}

void LatencyHistogram::refresh()
{
    const vidmem::Latency l = m_latency.window(kWindowNs);
    std::vector<Bucket> buckets;
    if (!l.ok) {
        setBuckets(std::move(buckets));
        return;
    }
    const auto ok = l.row("total_ok"), fail = l.row("total_fail");
    const auto scrubOk = l.row("scrub_ok"), scrubFail = l.row("scrub_fail");
    const auto lock = l.row("lock_wait"), scan = l.row("scan");
    buckets.resize(l.buckets());
    for (size_t k = 0; k < buckets.size(); ++k) {
        Bucket &b = buckets[k];
        const QString range = k == 0                  ? tr("below %1").arg(longTime(l.bounds[0]))
                              : k == l.bounds.size() ? tr("%1 and more").arg(longTime(l.bounds[k - 1]))
                                                     : tr("%1 to %2").arg(longTime(l.bounds[k - 1]),
                                                                          longTime(l.bounds[k]));
        b.label = k == 0 ? QStringLiteral("<") + shortTime(l.bounds[0])
                         : shortTime(l.bounds[k - 1]) + (k == l.bounds.size() ? QStringLiteral("+") : QString());
        b.range = range;
        b.count = ok[k] + fail[k];
        b.values = {double(ok[k]), double(fail[k]), double(scrubOk[k] + scrubFail[k])};
        b.tip = tr("<b>Waits of %1</b>, last minute<br>"
                   "whole allocation: %2 allocated, %3 refused<br>"
                   "waiting for the scrubber: %4 then allocated, %5 then refused<br>"
                   "waiting for the lock: %6<br>searching for free memory: %7")
                    .arg(range)
                    .arg(ok[k])
                    .arg(fail[k])
                    .arg(scrubOk[k])
                    .arg(scrubFail[k])
                    .arg(lock[k])
                    .arg(scan[k]);
    }
    setBuckets(std::move(buckets));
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
