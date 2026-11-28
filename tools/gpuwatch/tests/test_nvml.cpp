// SPDX-License-Identifier: MIT
#include <QTest>

#include <cmath>

#include "nvml.h"

class TestNvml : public QObject
{
    Q_OBJECT

private slots:
    void counterRateWraps()
    {
        QCOMPARE(counterRate(1000, 3000, 0.5), 4000.0);
        // 0xFFFFFF00 -> 0x100 is 0x200 bytes across the wrap.
        QCOMPARE(counterRate(0xFFFFFF00u, 0x100u, 1.0), 512.0);
        QCOMPARE(counterRate(5, 5, 1.0), 0.0);
        QVERIFY(std::isnan(counterRate(1, 2, 0.0)));
    }

    void missingLibraryDisablesTheSource()
    {
        Nvml nvml;
        std::string error;
        QVERIFY(!nvml.open("0000:01:00.0", error, "libgpuwatch-no-such-nvml.so.1"));
        QVERIFY(!error.empty());
        QVERIFY(!nvml.isOpen());
        NvmlSample s = nvml.read(true);
        QVERIFY(!s.haveReasons);
        QCOMPARE(s.pstate, -1);
        QVERIFY(std::isnan(s.rxBytesPerSec));
        QVERIFY(s.fanPercent.empty());
    }
};

QTEST_GUILESS_MAIN(TestNvml)
#include "test_nvml.moc"
