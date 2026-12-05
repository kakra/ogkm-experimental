// SPDX-License-Identifier: MIT
#include <QTest>

#include <cmath>

#include "amdgpumetrics.h"
#include "nvml.h"

namespace {

// An RX 9060 XT under load (format 1.3), from a user's dump.
const char kRadeon[] =
    "78000103420057004200400036003d005a001e0000009000ffffffffffffffffaca10067481f0000180cffffd5091800"
    "180000000000180c5b05ea04190019001900190002400000e3050800a000ffffffffffffffffffffffffffffffffffff"
    "ffffffffffffffff1203f4034305ffff0100000010000000";

// A Steam Deck (Van Gogh, format 2.4) in a game with an fps cap.
const char kDeck[] =
    "a8000204ce18a2178318061864196a18ffffffffffffffff5118ffff6300000099261801f4740c00012a390b04032913"
    "b80224022f049e02ffffffffffffffff10045802af02af025802900110045802af02af02580290017909790979097909"
    "ffffffffffffffff7909ffff00000000ffffffffffffffff0000000000000000e918d517c318531837195218ffffffff"
    "ffffffff8518ffff2103a8029802040e7004d41cffffffff";

bool near(double a, double b, double eps = 1e-6)
{
    return std::fabs(a - b) < eps;
}

} // namespace

class TestAmdGpuMetrics : public QObject
{
    Q_OBJECT

private slots:
    void decodesADiscreteGpu()
    {
        const QByteArray b = QByteArray::fromHex(kRadeon);
        QCOMPARE(b.size(), 120);
        AmdGpuMetrics m;
        QVERIFY(parseAmdGpuMetrics(b.constData(), size_t(b.size()), m));
        QCOMPARE(m.format, 1);
        QCOMPARE(m.content, 3);
        QVERIFY(!m.integrated());
        QVERIFY(near(m.temp, 66));
        QVERIFY(near(m.hotspot, 87));
        QVERIFY(near(m.memTemp, 66));
        QVERIFY(std::isnan(m.socTemp));
        QVERIFY(near(m.socketPower, 144));
        QVERIFY(std::isnan(m.gfxPower));
        QVERIFY(near(m.gfxClock, 3096));
        QVERIFY(near(m.memClock, 1258));
        QVERIFY(near(m.fanRpm, 1507));
        // PPT0 and the hotspot: 155 of 160 W and 87 °C.
        QVERIFY(m.haveThrottle);
        QCOMPARE(m.throttle, uint64_t(1) | uint64_t(1) << 36);
    }

    void decodesAnApu()
    {
        const QByteArray b = QByteArray::fromHex(kDeck);
        QCOMPARE(b.size(), 168);
        AmdGpuMetrics m;
        QVERIFY(parseAmdGpuMetrics(b.constData(), size_t(b.size()), m));
        QCOMPARE(m.format, 2);
        QCOMPARE(m.content, 4);
        QVERIFY(m.integrated());
        QVERIFY(near(m.temp, 63.5));
        QVERIFY(near(m.socTemp, 60.5));
        QVERIFY(std::isnan(m.hotspot));
        QVERIFY(near(m.socketPower, 10.753));
        QVERIFY(near(m.gfxPower, 4.905));
        QVERIFY(near(m.cpuPower, 2.873));
        QVERIFY(near(m.socPower, 0.772));
        QVERIFY(near(m.gfxClock, 1040));
        QVERIFY(near(m.memClock, 687));
        QVERIFY(std::isnan(m.fanRpm));
        QVERIFY(m.haveThrottle);
        QCOMPARE(m.throttle, uint64_t(0));
    }

    void refusesWhatItDoesNotKnow()
    {
        AmdGpuMetrics m;
        QByteArray b = QByteArray::fromHex(kRadeon);
        QVERIFY(!parseAmdGpuMetrics(b.constData(), 100, m));   // cut short
        QCOMPARE(m.format, 0);
        b[2] = 3;   // format 3.3
        QVERIFY(!parseAmdGpuMetrics(b.constData(), size_t(b.size()), m));
        QVERIFY(!parseAmdGpuMetrics(b.constData(), 2, m));
        QVERIFY(!readAmdGpuMetrics("/nonexistent/gpu_metrics", m));
    }

    void mapsTheThrottleBitsToNvmlReasons()
    {
        // The RX 9060 XT's: PPT0 and the hotspot.
        QCOMPARE(amdThrottleReasons(uint64_t(1) | uint64_t(1) << 36), NvmlReason::SwPowerCap | NvmlReason::SwThermal);
        QCOMPARE(amdThrottleReasons(0), uint64_t(0));
        QCOMPARE(amdThrottleReasons(uint64_t(1) << 7), NvmlReason::SwPowerCap);   // SPPT_APU
        QCOMPARE(amdThrottleReasons(uint64_t(1) << 56), NvmlReason::SwPowerCap);  // PPM
        QCOMPARE(amdThrottleReasons(uint64_t(1) << 17), NvmlReason::BoardLimit);  // TDC_SOC
        QCOMPARE(amdThrottleReasons(uint64_t(1) << 45), NvmlReason::HwThermal);   // VRHOT1
        QCOMPARE(amdThrottleReasons(uint64_t(1) << 47), NvmlReason::HwSlowdown);  // PROCHOT_GFX
        QCOMPARE(amdThrottleReasons(uint64_t(1) << 57), NvmlReason::Reliability); // FIT
        // Bits the kernel does not define give nothing.
        QCOMPARE(amdThrottleReasons(uint64_t(1) << 10 | uint64_t(1) << 50 | uint64_t(1) << 63), uint64_t(0));
        QCOMPARE(amdThrottleReasons(~uint64_t(0)), amdThrottleReasonMask());
    }

    void leavesOutAnUnfilledThrottleStatus()
    {
        QByteArray b = QByteArray::fromHex(kRadeon);
        for (int i = 112; i < 120; ++i)
            b[i] = char(0xff);
        AmdGpuMetrics m;
        QVERIFY(parseAmdGpuMetrics(b.constData(), size_t(b.size()), m));
        QVERIFY(!m.haveThrottle);
        QCOMPARE(m.throttle, uint64_t(0));
    }
};

QTEST_GUILESS_MAIN(TestAmdGpuMetrics)
#include "test_amdgpumetrics.moc"
