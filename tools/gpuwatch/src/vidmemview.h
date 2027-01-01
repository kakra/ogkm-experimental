// SPDX-License-Identifier: MIT
#pragma once

#include <QElapsedTimer>
#include <QTimer>
#include <QWidget>

#include <cstdint>
#include <vector>

#include "sizehistogram.h"
#include "vidmemmap.h"

class ContigFail;
class PmaLatency;
class VidmemChannel;

// The video memory map of one GPU as a grid, like a defragmenter shows
// a disk: a cell per 2 MiB block (32 frames of 64 KiB), aligned to 2 MiB
// in physical memory, so a free cell is a free 2 MiB page (a region's
// first and last cell may be partial), the cells as large
// as the widget's width and height allow, with a power of two from 64 on
// (128 MiB) to a row, so the rows' offsets stay round; coloured by the state of
// its frames. A partly used block is filled from the bottom by its share
// of used frames, so the gaps in the memory stand out. The largest free
// run is tinted. Over a cell, the
// tooltip gives the block's address, its frames by state and the free
// run at its first free frame. The cells can instead follow Hilbert curves
// through bands of rows, so that runs of memory become compact areas.
//
// In the heat mode, a used cell is coloured instead by how badly the
// island of used frames in it splits the free memory around it
// (vidmem::islandHeat()): a single page between two large free runs is
// hot, a whole cell even if only one frame of it is used; a large
// allocation or one packed against other used memory is cold.
class VidmemMapWidget : public QWidget
{
public:
    explicit VidmemMapWidget(const VidmemChannel &channel, QWidget *parent = nullptr);

    // Takes a new snapshot of the channel, if there is one. refused is
    // the driver's count of refused video memory allocations so far
    // (vidmem_alloc_fail), or -1 without it.
    void refresh(int64_t refused = -1);

    enum class Mode { State, Heat };
    void setMode(Mode mode);
    Mode mode() const { return m_mode; }

    // The cells in address order row by row, or along Hilbert curves
    // through squares laid out row by row, so that blocks near each other
    // in memory stay near each other on screen.
    enum class Arrangement { Linear, Hilbert };
    void setArrangement(Arrangement arrangement);

    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

protected:
    void paintEvent(QPaintEvent *event) override;
    bool event(QEvent *event) override;

private:
    struct Geometry
    {
        int label = 0, top = 0, columns = 0, pitch = 0, cell = 0, rows = 0;
        bool curve = false;             // along Hilbert curves
        std::vector<int> firstRow;      // per region, the row it starts on
    };
    // The layout in a widget of this size; a height of 0 leaves it to the width.
    Geometry geometry(int width, int height) const;
    int rowsFor(int columns) const;
    // The rows of a region of blocks with columns to a row.
    static int regionRows(size_t blocks, int columns);
    // Along Hilbert curves: per region its bands (first row, rows, first
    // block), per block its cell in the region (row * columns + column)
    // and per cell its block or -1; made again when the columns or the
    // regions change.
    struct Curve
    {
        struct Band
        {
            int row = 0, rows = 0;
            size_t block = 0;
        };
        std::vector<Band> bands;
        std::vector<uint32_t> cellOf;
        std::vector<int32_t> blockAt;
    };
    const std::vector<Curve> &curves(int columns) const;
    mutable std::vector<Curve> m_curves;
    mutable int m_curveColumns = 0;
    mutable std::vector<size_t> m_curveSizes;
    // A block's cell.
    QRectF cellRect(const Geometry &g, size_t region, size_t block) const;
    // The frames of a region's partial first block (vidmem::leadFrames()).
    uint32_t lead(const vidmem::RegionMap &map) const;
    uint32_t leadOf(size_t region) const;
    // The region and block under p, false if none.
    bool cellAt(const QPoint &p, size_t &region, size_t &block) const;
    QString describe(size_t region, size_t block) const;

    const VidmemChannel &m_channel;
    uint64_t m_generation = 0;
    // Per region its blocks.
    std::vector<std::vector<vidmem::Block>> m_blocks;
    // Per region, per block the heat of its hottest island.
    std::vector<std::vector<float>> m_heat;
    Mode m_mode = Mode::State;
    Arrangement m_arrangement = Arrangement::Linear;

    // The afterglow: blocks whose used frames changed from one snapshot to
    // the next, lit for kGlowMs, and the largest free run at a refused
    // allocation. Repainted by m_glowTimer only while something is lit.
    struct Glow
    {
        size_t region = 0, block = 0;
        bool allocated = false;     // more frames used, else fewer
        qint64 at = 0;              // m_clock's ms
    };
    std::vector<Glow> m_glows;
    struct Refusal
    {
        int region = -1;
        uint64_t start = 0, frames = 0;
        qint64 at = 0;
    } m_refusal;
    int64_t m_refused = -1;
    qint64 m_lastRefresh = -1;
    QElapsedTimer m_clock;
    QTimer m_glowTimer;
    // 0..1, how much of a light started at at is left now.
    double glowLeft(qint64 at, qint64 now, qint64 length) const;
};

// The free runs of the map by size, as a flat tile beside the figures:
// in power-of-two buckets from 64 KiB to 1 GiB and more, a bar per bucket
// with the MiB free in runs of that size; the tooltip over a bar gives
// their number and MiB. Dashed lines mark the size of the last and of
// the largest contiguous allocation the driver refused.
class RunHistogram : public SizeHistogram
{
public:
    RunHistogram(const VidmemChannel &channel, const ContigFail &contig, QWidget *parent = nullptr);
    void refresh();

private:
    const VidmemChannel &m_channel;
    const ContigFail &m_contig;
    uint64_t m_generation = 0;
};

// How long PMA's allocations waited in the last minute, by time on a
// log scale from below 1 µs to 16 ms and more (pma_latency of the ogkm
// series): allocations that succeeded, that were refused, and the wait
// for the scrubber within them. The tooltip over a group gives every
// phase.
class LatencyHistogram : public SizeHistogram
{
public:
    explicit LatencyHistogram(const PmaLatency &latency, QWidget *parent = nullptr);
    // Takes the window anew.
    void refresh();
    static constexpr int64_t kWindowNs = 60'000'000'000LL;

private:
    const PmaLatency &m_latency;
};

// The figures and the histogram of the VRAM map page: side by side where
// the width allows, else the histogram under the figures.
class TilesRow : public QWidget
{
public:
    TilesRow(QWidget *tiles, QWidget *wide, QWidget *parent = nullptr);
    bool hasHeightForWidth() const override { return true; }
    int heightForWidth(int width) const override;

protected:
    void resizeEvent(QResizeEvent *event) override;

private:
    bool sideBySide(int width) const;
    // The tiles' width in one row.
    int tilesWidth() const;
    QWidget *m_tiles, *m_wide;
};
