// SPDX-License-Identifier: MIT
#include <QTest>

#include <cmath>
#include <random>
#include <vector>

#include "bandfill.h"

namespace {

constexpr int kW = 64, kH = 40;
constexpr uint32_t kBack = 0xff102030, kWhite = 0xffffff;

struct Image
{
    // A margin of a row and a column on every side, to see a write
    // outside the clip.
    std::vector<uint32_t> pixels = std::vector<uint32_t>(size_t(kW + 2) * (kH + 2), kBack);
    uint32_t *origin() { return pixels.data() + (kW + 2) + 1; }
    uint32_t at(int x, int y) const { return pixels[size_t(y + 1) * (kW + 2) + size_t(x + 1)]; }
    int filled() const
    {
        int n = 0;
        for (uint32_t p : pixels)
            n += p != kBack;
        return n;
    }
    void fill(const std::vector<BandPoint> &points, uint32_t rgb = kWhite, int alpha = 256,
              BandClip clip = {0, 0, kW, kH})
    {
        fillBand(origin(), kW + 2, clip, points.data(), points.size(), rgb, alpha);
    }
};

} // namespace

class TestBandFill : public QObject
{
    Q_OBJECT

private slots:
    void rectangle()
    {
        // Rows 11 to 15 between pixel row centres 10.5 and 15.5: the
        // centre at the bottom counts, the one at the top does not, as
        // QPainter fills the polygon of these points.
        Image img;
        img.fill({{4, 10.5, 15.5}, {20, 10.5, 15.5}});
        QCOMPARE(img.filled(), 16 * 5);
        QCOMPARE(img.at(4, 11), 0xffffffffu);
        QCOMPARE(img.at(19, 15), 0xffffffffu);
        QCOMPARE(img.at(3, 11), kBack);
        QCOMPARE(img.at(20, 11), kBack);
        QCOMPARE(img.at(4, 10), kBack);
        QCOMPARE(img.at(4, 16), kBack);
        // Columns the same way: 5 to 20 between 4.5 and 20.5.
        Image half;
        half.fill({{4.5, 10.5, 15.5}, {20.5, 10.5, 15.5}});
        QCOMPARE(half.filled(), 16 * 5);
        QCOMPARE(half.at(4, 11), kBack);
        QCOMPARE(half.at(20, 11), 0xffffffffu);

        // The same from the newest point to the oldest, as a chart has it.
        Image back;
        back.fill({{20, 10.5, 15.5}, {4, 10.5, 15.5}});
        QCOMPARE(back.pixels, img.pixels);
    }

    void slopeAndPointWithoutHeight()
    {
        // From nothing at x 0 to rows 0..19 at x 20: column x has the
        // rows whose centres lie at or above x + 0.5.
        Image img;
        img.fill({{0, 0, 0}, {20, 0, 20}});
        int expected = 0;
        for (int x = 0; x < 20; ++x) {
            for (int y = 0; y < kH; ++y) {
                const bool in = y + 0.5 <= x + 0.5;
                QCOMPARE(img.at(x, y) != kBack, in);
                expected += in;
            }
        }
        QCOMPARE(img.filled(), expected);

        // Where the minimum is the maximum there is no band.
        Image flat;
        flat.fill({{0, 12.5, 12.5}, {30, 12.5, 12.5}});
        QCOMPARE(flat.filled(), 0);
    }

    void blends()
    {
        Image img;
        img.fill({{0, 0, 2}, {2, 0, 2}}, 0x80c0ff, 64);
        // A quarter of the way from 0x10, 0x20, 0x30 to 0x80, 0xc0, 0xff.
        QCOMPARE(img.at(0, 0), 0xff2c4863u);
        // A colour below the background's goes down.
        Image dark;
        dark.fill({{0, 0, 2}, {2, 0, 2}}, 0x000000, 128);
        QCOMPARE(dark.at(1, 1), 0xff081018u);
        Image none;
        none.fill({{0, 0, 2}, {2, 0, 2}}, kWhite, 0);
        QCOMPARE(none.filled(), 0);
    }

    void clips()
    {
        // A band far larger than the image, and values no int holds.
        Image img;
        img.fill({{-1e12, -1e300, 1e300}, {1e12, -1e300, 1e300}}, kWhite, 256, {3, 2, 9, 7});
        QCOMPARE(img.filled(), 6 * 5);
        QCOMPARE(img.at(3, 2), 0xffffffffu);
        QCOMPARE(img.at(8, 6), 0xffffffffu);
        Image all;
        all.fill({{-5, -5, 100}, {200, -5, 100}});
        QCOMPARE(all.filled(), kW * kH);
        // One point, and none.
        Image empty;
        empty.fill({{5, 0, 10}});
        empty.fill({});
        QCOMPARE(empty.filled(), 0);
    }

    void keepsNarrowPeaks()
    {
        // A peak of one point between flat neighbours, narrower than a
        // pixel: wherever it lies in its column, the column has its full
        // height, and no other column has more than the flat band.
        for (double at : {20.05, 20.3, 20.5, 20.7, 20.95}) {
            Image img;
            img.fill({{4, 20.5, 22.5}, {at - 0.3, 20.5, 22.5}, {at, 5.5, 22.5}, {at + 0.3, 20.5, 22.5}, {40, 20.5, 22.5}});
            int peak = 0;
            for (int row = 0; row < kH; ++row)
                peak += img.at(20, row) != kBack;
            QCOMPARE(peak, 17);     // rows 6 to 22
            QCOMPARE(img.filled(), 36 * 2 + 15);
        }
        // Points beside the band's ends add no column.
        Image ends;
        ends.fill({{4.6, 10.5, 12.5}, {9.4, 10.5, 12.5}});
        QCOMPARE(ends.filled(), 4 * 2);     // columns 5 to 8
    }

    void asThePixelCentresSay()
    {
        // A random band of points more than a pixel apart against the
        // rule itself, pixel by pixel; segments must meet without a
        // column left out or filled twice.
        std::mt19937 rng(7);
        std::uniform_real_distribution<double> step(1.0, 6.0), y(4, kH - 4), half(0, 6);
        std::vector<BandPoint> points;
        for (double x = -3; x < kW + 3; x += step(rng)) {
            const double mid = y(rng), h = half(rng);
            points.push_back({x, mid - h, mid + h});
        }
        Image img;
        img.fill(points, kWhite, 128);
        const uint32_t once = 0xff000000u | 0x878f97;   // halfway to white
        for (int x = 0; x < kW; ++x) {
            const double cx = x + 0.5;
            size_t i = 0;
            while (i + 2 < points.size() && points[i + 1].x < cx)
                ++i;
            const BandPoint &l = points[i], &r = points[i + 1];
            const double f = (cx - l.x) / (r.x - l.x);
            const double top = l.top + (r.top - l.top) * f, bottom = l.bottom + (r.bottom - l.bottom) * f;
            for (int row = 0; row < kH; ++row) {
                // With the points in the column.
                double t2 = top, b2 = bottom;
                for (const BandPoint &p : points) {
                    if (p.x >= x && p.x < x + 1) {
                        t2 = std::min(t2, p.top);
                        b2 = std::max(b2, p.bottom);
                    }
                }
                const bool in = t2 < row + 0.5 && row + 0.5 <= b2;
                QCOMPARE(img.at(x, row), in ? once : kBack);
            }
        }
    }
};

QTEST_GUILESS_MAIN(TestBandFill)
#include "test_bandfill.moc"
