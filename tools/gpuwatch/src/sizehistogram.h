// SPDX-License-Identifier: MIT
#pragma once

#include <QString>
#include <QWidget>

#include <cstdint>
#include <vector>

// Free memory by the size of its pieces, as a flat tile: a bar per size
// class with the memory free in pieces of that size, a label under it,
// and the counts in the tooltip over a bar. Dashed lines can mark sizes
// between the classes. Used for the free runs of the VRAM map and for
// the free blocks of the kernel's buddy allocator.
class SizeHistogram : public QWidget
{
public:
    struct Bucket
    {
        QString label;          // under the bar: "64K", "2M"
        QString range;          // in the tooltip: "2 MiB", "64 KiB to 128 KiB"
        uint64_t count = 0;     // pieces
        double bytes = 0;       // free in them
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
};

// "2.00 GiB", "565 MiB", "4.00 MiB", "64 KiB".
QString formatBytes(double bytes);
