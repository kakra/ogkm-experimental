// SPDX-License-Identifier: MIT
#pragma once

#include <QWidget>

#include <cstdint>
#include <vector>

#include "vidmemmap.h"

class ContigFail;
class VidmemChannel;

// The video memory map of one GPU as a grid, like a defragmenter shows
// a disk: a cell per 2 MiB block (32 frames of 64 KiB), the cells as large
// as the widget's width and height allow, with a power of two from 64 on
// (128 MiB) to a row, so the rows' offsets stay round; coloured by the state of
// its frames. A partly used block is filled from the bottom by its share
// of used frames, so the gaps in the memory stand out. The largest free
// run is tinted. Over a cell, the
// tooltip gives the block's address, its frames by state and the free
// run at its first free frame.
class VidmemMapWidget : public QWidget
{
public:
    explicit VidmemMapWidget(const VidmemChannel &channel, QWidget *parent = nullptr);

    // Takes a new snapshot of the channel, if there is one.
    void refresh();

    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

protected:
    void paintEvent(QPaintEvent *event) override;
    bool event(QEvent *event) override;

private:
    struct Geometry
    {
        int label = 0, top = 0, columns = 0, pitch = 0, cell = 0, rows = 0;
        std::vector<int> firstRow;      // per region, the row it starts on
    };
    // The layout in a widget of this size; a height of 0 leaves it to the width.
    Geometry geometry(int width, int height) const;
    int rowsFor(int columns) const;
    // The region and block under p, false if none.
    bool cellAt(const QPoint &p, size_t &region, size_t &block) const;
    QString describe(size_t region, size_t block) const;

    const VidmemChannel &m_channel;
    uint64_t m_generation = 0;
    // Per region its blocks.
    std::vector<std::vector<vidmem::Block>> m_blocks;
};

// The free runs of the map by size, as a flat tile beside the figures:
// in power-of-two buckets from 64 KiB to 1 GiB and more, a bar per bucket
// with the MiB free in runs of that size; the tooltip over a bar gives
// their number and MiB. Dashed lines mark the size of the last and of
// the largest contiguous allocation the driver refused.
class RunHistogram : public QWidget
{
public:
    RunHistogram(const VidmemChannel &channel, const ContigFail &contig, QWidget *parent = nullptr);
    void refresh();
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

protected:
    void paintEvent(QPaintEvent *event) override;
    bool event(QEvent *event) override;

private:
    QRectF plot() const;
    // Runs and frames per bucket, the last one taking all larger runs.
    void buckets(std::vector<uint64_t> &runs, std::vector<uint64_t> &frames) const;

    const VidmemChannel &m_channel;
    const ContigFail &m_contig;
    uint64_t m_generation = 0;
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
