// SPDX-License-Identifier: MIT
#include <QTest>

#include <dlfcn.h>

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
        QVERIFY(!nvml.load(error, "libgpuwatch-no-such-nvml.so.1"));
        QVERIFY(!error.empty());
        QVERIFY(!nvml.isLoaded());
        error.clear();
        QCOMPARE(nvml.addDevice("0000:01:00.0", error), -1);
        QVERIFY(!error.empty());
        NvmlSample s = nvml.read(0, true);
        QVERIFY(s.pci.empty());
        QVERIFY(!s.haveReasons);
        QCOMPARE(s.pstate, -1);
        QVERIFY(std::isnan(s.rxBytesPerSec));
        QVERIFY(s.fanPercent.empty());
    }

    // Two GPUs share one initialized library, each with what it supports.
    void readsSeveralGpus()
    {
        void *fake = dlopen(FAKE_NVML, RTLD_NOW | RTLD_LOCAL);
        QVERIFY2(fake, dlerror());
        auto inits = reinterpret_cast<int (*)()>(dlsym(fake, "fakeNvmlInits"));
        auto shutdowns = reinterpret_cast<int (*)()>(dlsym(fake, "fakeNvmlShutdowns"));
        QVERIFY(inits && shutdowns);
        const int initsBefore = inits(), shutdownsBefore = shutdowns();
        {
            Nvml nvml;
            std::string error;
            QVERIFY2(nvml.load(error, FAKE_NVML), error.c_str());
            const int a = nvml.addDevice("0000:01:00.0", error);
            const int b = nvml.addDevice("0000:02:00.0", error);
            QCOMPARE(a, 0);
            QCOMPARE(b, 1);
            QCOMPARE(nvml.addDevice("0000:03:00.0", error), -1);
            QVERIFY(error.find("0000:03:00.0") != std::string::npos);
            QCOMPARE(nvml.deviceCount(), 2);
            QCOMPARE(inits() - initsBefore, 1);

            QCOMPARE(nvml.name(a), std::string("NVIDIA GeForce RTX Fake"));
            QCOMPARE(nvml.pciAddress(b), std::string("0000:02:00.0"));
            QCOMPARE(nvml.fanCount(a), 2);
            QCOMPARE(nvml.fanCount(b), 0);
            QVERIFY(nvml.hasPcieCounters(a));
            QVERIFY(!nvml.hasPcieCounters(b));

            NvmlSample s = nvml.read(a, true);
            QCOMPARE(s.pci, std::string("0000:01:00.0"));
            QVERIFY(s.haveReasons);
            QCOMPARE(s.reasons, uint64_t(NvmlReason::SwPowerCap));
            QCOMPARE(s.pstate, 2);
            QCOMPARE(s.fanPercent, (std::vector<double>{30.0, 40.0}));
            QCOMPARE(s.replayCounter, int64_t(7));
            QVERIFY(std::isnan(s.txBytesPerSec));   // the first counter reading
            s = nvml.read(a, false);
            QVERIFY(s.txBytesPerSec > 0);           // across the wrap of the fake's counter
            QVERIFY(s.rxBytesPerSec > 0);
            QVERIFY(s.fanPercent.empty());
            QCOMPARE(s.replayCounter, int64_t(-1));

            s = nvml.read(b, true);
            QCOMPARE(s.pci, std::string("0000:02:00.0"));
            QCOMPARE(s.reasons, uint64_t(NvmlReason::GpuIdle));
            QCOMPARE(s.pstate, 8);
            QVERIFY(s.fanPercent.empty());
            QVERIFY(std::isnan(s.rxBytesPerSec));
        }
        QCOMPARE(shutdowns() - shutdownsBefore, 1);
        dlclose(fake);
    }
};

QTEST_GUILESS_MAIN(TestNvml)
#include "test_nvml.moc"
