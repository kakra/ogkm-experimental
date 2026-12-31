// SPDX-License-Identifier: MIT
#include <QTest>

#include <cmath>

#include "theme.h"

namespace {

double linear(double c)
{
    return c <= 0.04045 ? c / 12.92 : std::pow((c + 0.055) / 1.055, 2.4);
}

double luminance(const QColor &c)
{
    return 0.2126 * linear(c.redF()) + 0.7152 * linear(c.greenF()) + 0.0722 * linear(c.blueF());
}

double contrast(const QColor &a, const QColor &b)
{
    const double la = luminance(a), lb = luminance(b);
    return (std::max(la, lb) + 0.05) / (std::min(la, lb) + 0.05);
}

// CIE76 distance in Lab (D65): about 2 is just noticeable; colours that
// share a chart should be far more apart.
double distance(const QColor &a, const QColor &b)
{
    auto lab = [](const QColor &c, double &l, double &u, double &v) {
        const double r = linear(c.redF()), g = linear(c.greenF()), bl = linear(c.blueF());
        const double x = (0.4124 * r + 0.3576 * g + 0.1805 * bl) / 0.95047;
        const double y = 0.2126 * r + 0.7152 * g + 0.0722 * bl;
        const double z = (0.0193 * r + 0.1192 * g + 0.9505 * bl) / 1.08883;
        auto f = [](double t) { return t > 0.008856 ? std::cbrt(t) : 7.787 * t + 16.0 / 116; };
        l = 116 * f(y) - 16;
        u = 500 * (f(x) - f(y));
        v = 200 * (f(y) - f(z));
    };
    double l1, a1, b1, l2, a2, b2;
    lab(a, l1, a1, b1);
    lab(b, l2, a2, b2);
    return std::hypot(l1 - l2, a1 - a2, b1 - b2);
}

Theme scheme(bool dark)
{
    QPalette p;
    p.setColor(QPalette::Window, dark ? QColor(0x20, 0x23, 0x26) : QColor(0xef, 0xf0, 0xf1));
    p.setColor(QPalette::WindowText, dark ? QColor(0xfc, 0xfc, 0xfc) : QColor(0x23, 0x26, 0x29));
    p.setColor(QPalette::Base, dark ? QColor(0x14, 0x16, 0x18) : QColor(0xff, 0xff, 0xff));
    return Theme::fromPalette(p);
}

} // namespace

class TestTheme : public QObject
{
    Q_OBJECT

private slots:
    void everyColourReadsOnItsBackground()
    {
        for (const bool dark : {true, false}) {
            const Theme t = scheme(dark);
            // The charts' inset, darker than Base on dark.
            const QColor ground = dark ? QColor(0x12, 0x14, 0x16) : QColor(0xff, 0xff, 0xff);
            for (int c = 0; c < int(Category::Count); ++c) {
                if (Category(c) == Category::Unclear)
                    continue;
                const QColor color = t.color(Category(c));
                QVERIFY2(color.isValid(), qPrintable(QString::number(c)));
                QVERIFY2(contrast(color, ground) >= (dark ? 6.0 : 3.5),
                         qPrintable(QStringLiteral("%1 %2 %3").arg(c).arg(color.name()).arg(dark)));
            }
        }
    }

    void noPureRedOnTheDarkGround()
    {
        // The dark ground is bluish; a saturated red on it flickers.
        const Theme t = scheme(true);
        for (int c = 0; c < int(Category::Count); ++c) {
            const QColor color = t.color(Category(c)).toHsv();
            const int hue = color.hsvHue();
            const bool red = hue >= 0 && (hue <= 15 || hue >= 345);
            QVERIFY2(!red || color.hsvSaturationF() < 0.6, qPrintable(color.name()));
        }
    }

    void quantitiesOnOneChartStandApart()
    {
        // The series that share a card, a strip or a stack.
        const std::pair<Category, Category> pairs[] = {
            {Category::GpuPower, Category::CpuPower},       {Category::GpuPower, Category::SocketPower},
            {Category::CpuPower, Category::EnergySum},      {Category::GpuTemp, Category::CpuTemp},
            {Category::GpuTemp, Category::MemTemp},         {Category::CpuTemp, Category::CpuCoreTemp},
            {Category::GpuClock, Category::CpuClock},       {Category::CpuClock, Category::CpuClockMean},
            {Category::GpuBusy, Category::CpuBusy},         {Category::GpuBusy, Category::MemBusy},
            {Category::CpuBusy, Category::BusiestThread},   {Category::GpuBusy, Category::BusiestThread},
            {Category::Vram, Category::Ram},                {Category::PcieRx, Category::PcieTx},
            {Category::VideoDecode, Category::VideoEncode}, {Category::Fps, Category::FrameTime},
            {Category::FrameTime, Category::GpuBusy},       {Category::Waiting, Category::Pressure},
            {Category::Pressure, Category::Stalls},         {Category::Waiting, Category::Stalls},
            {Category::VramPressure, Category::FixHits},    {Category::GpuFan, Category::SystemFan1},
            {Category::GpuFan, Category::SystemFan3},       {Category::GpuFan, Category::SystemFan5},
            {Category::GpuTemp, Category::Sensor1},         {Category::CpuTemp, Category::Sensor3},
            {Category::VramFragmentation, Category::VramPressure},
            {Category::VramFragmentation, Category::FixHits},
            {Category::VramFragmentation, Category::Fps},
            {Category::VramFragmentation, Category::GpuClock},
            {Category::VramFragmentation, Category::EventFailure},
        };
        for (const bool dark : {true, false}) {
            const Theme t = scheme(dark);
            for (const auto &[a, b] : pairs) {
                const double d = distance(t.color(a), t.color(b));
                QVERIFY2(d >= 15, qPrintable(QStringLiteral("%1/%2 %3 %4 %5").arg(int(a)).arg(int(b))
                                                 .arg(t.color(a).name(), t.color(b).name()).arg(d)));
            }
        }
    }

    void fansAndSensorsKeepTheirColourByIndex()
    {
        QCOMPARE(systemFanColor(0), Category::SystemFan1);
        QCOMPARE(systemFanColor(4), Category::SystemFan5);
        QCOMPARE(systemFanColor(5), Category::SystemFan1);
        QCOMPARE(sensorColor(1), Category::Sensor2);
    }
};

QTEST_GUILESS_MAIN(TestTheme)
#include "test_theme.moc"
