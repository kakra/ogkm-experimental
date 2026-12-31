// SPDX-License-Identifier: MIT
#pragma once

#include "theme.h"

#include <QString>
#include <QWidget>

#include <cstdint>
#include <vector>

// Free memory by the size of its pieces, as a flat tile: a bar per size
// class with the memory free in pieces of that size, a label under it,
// and the counts in the tooltip over a bar. Dashed lines can mark sizes
// between the classes. Used for the free runs of the VRAM map and for
// the free blocks of the kernel's buddy allocator. With series instead,
// a group of bars per class, one per series in its colour, optionally on
// a log scale, with a key in the top line: the waits of PMA by time.
class SizeHistogram : public QWidget
{
public:
    struct Bucket
    {
        QString label;          // under the bar: "64K", "2M"
        QString range;          // in the tooltip: "2 MiB", "64 KiB to 128 KiB"
        uint64_t count = 0;     // pieces
        double bytes = 0;       // free in them
        std::vector<double> values = {};    // with series: one per series
        QString tip = {};                   // instead of the tooltip made of the rest
    };
    struct Series
    {
        QString name;
        Category color = Category::MemFree;
    };
    struct Mark
    {
        double position = 0;    // in buckets from the left edge, 0..size
        QString text;           // also in the title line, on the right
    };

    explicit SizeHistogram(QWidget *parent = nullptr);
    // The title on the left of the top line, what a piece is called in
    // the tooltip ("runs", "blocks") and a note for its end.
    void setTitle(const QString &title, const QString &pieces, const QString &note = QString());
    void setBuckets(std::vector<Bucket> buckets);
    void setMarks(std::vector<Mark> marks);
    // Bars per series from Bucket::values instead of one from bytes.
    void setSeries(std::vector<Series> series, bool logScale);
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

protected:
    void paintEvent(QPaintEvent *event) override;
    bool event(QEvent *event) override;

private:
    QRectF plot() const;
    int count() const;

    QString m_title, m_pieces, m_note;
    std::vector<Bucket> m_buckets;
    std::vector<Mark> m_marks;
    std::vector<Series> m_series;
    bool m_log = false;
};

// "2.00 GiB", "565 MiB", "4.00 MiB", "64 KiB".
QString formatBytes(double bytes);
