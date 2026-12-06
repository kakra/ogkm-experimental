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

    void reasonGroupsAndRanks()
    {
        QCOMPARE(reasonGroup(NvmlReason::SwPowerCap), ReasonGroup::Power);
        QCOMPARE(reasonGroup(NvmlReason::HwPowerBrake), ReasonGroup::Power);
        // As its LED: a limit of the board's power delivery, not routine.
        QCOMPARE(reasonGroup(NvmlReason::BoardLimit), ReasonGroup::Power);
        QCOMPARE(reasonGroup(NvmlReason::SwThermal), ReasonGroup::Thermal);
        QCOMPARE(reasonGroup(NvmlReason::HwThermal), ReasonGroup::Thermal);
        QCOMPARE(reasonGroup(NvmlReason::HwSlowdown), ReasonGroup::Hardware);
        for (uint64_t bit : {NvmlReason::GpuIdle, NvmlReason::ApplicationsClocks, NvmlReason::SyncBoost,
                             NvmlReason::DisplayClocks, NvmlReason::Reliability})
            QCOMPARE(reasonGroup(bit), ReasonGroup::Routine);
        // Hardware above thermal above power above routine.
        QVERIFY(reasonRank(NvmlReason::HwSlowdown) > reasonRank(NvmlReason::HwThermal));
        QVERIFY(reasonRank(NvmlReason::SwThermal) > reasonRank(NvmlReason::HwPowerBrake));
        QVERIFY(reasonRank(NvmlReason::HwPowerBrake) > reasonRank(NvmlReason::SwPowerCap));
        QVERIFY(reasonRank(NvmlReason::SwPowerCap) > reasonRank(NvmlReason::BoardLimit));
        QVERIFY(reasonRank(NvmlReason::Reliability) > reasonRank(NvmlReason::GpuIdle));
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
        QVERIFY(std::isnan(s.encoderPercent));
        QVERIFY(!s.haveProcesses);
    }

    // Two GPUs share one initialized library, each with what it supports.
    void readsSeveralGpus()
    {
        void *fake = dlopen(FAKE_NVML, RTLD_NOW | RTLD_LOCAL);
        QVERIFY2(fake, dlerror());
        auto inits = reinterpret_cast<int (*)()>(dlsym(fake, "fakeNvmlInits"));
        auto shutdowns = reinterpret_cast<int (*)()>(dlsym(fake, "fakeNvmlShutdowns"));
        QVERIFY(inits && shutdowns);
        auto addDecoderSamples = reinterpret_cast<void (*)(const unsigned *, unsigned)>(
            dlsym(fake, "fakeNvmlAddDecoderSamples"));
        QVERIFY(addDecoderSamples);
        // The driver's samples from before gpuwatch came are not read.
        const unsigned before[] = {50, 50};
        addDecoderSamples(before, 2);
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
            QCOMPARE(nvml.engines(a), NvmlEngine::Encoder | NvmlEngine::Decoder | NvmlEngine::Jpeg);
            QCOMPARE(s.encoderPercent, 25.0);
            QCOMPARE(s.decoderPercent, 60.0);
            QCOMPARE(s.jpegPercent, 5.0);
            QVERIFY(std::isnan(s.ofaPercent));
            // A process once, with the highest of its samples, by PID.
            QVERIFY(s.haveProcesses);
            QCOMPARE(s.processes.size(), size_t(2));
            QCOMPARE(s.processes[0].pid, 777u);
            QCOMPARE(s.processes[0].encoder, 25u);
            QCOMPARE(s.processes[1].pid, 4242u);
            QCOMPARE(s.processes[1].decoder, 55u);
            QCOMPARE(s.processes[1].sm, 5u);
            QVERIFY(std::isnan(s.txBytesPerSec));   // the first counter reading
            s = nvml.read(a, false);
            QVERIFY(s.txBytesPerSec > 0);           // across the wrap of the fake's counter
            QVERIFY(s.rxBytesPerSec > 0);
            QVERIFY(s.fanPercent.empty());
            QCOMPARE(s.replayCounter, int64_t(-1));
            QCOMPARE(s.encoderPercent, 25.0);
            QVERIFY(s.haveProcesses);     // every reading, none new since
            // Nothing new since the last reading.
            s = nvml.read(a, true);
            QVERIFY(s.haveProcesses);
            QVERIFY(s.processes.empty());

            // The decoder from the driver's samples (200 ms apart): the
            // mean of the last second of them, held while none came; the
            // latest value before the first.
            QCOMPARE(s.decoderPercent, 60.0);
            const unsigned flicker[] = {0, 1, 0, 1};
            addDecoderSamples(flicker, 4);
            s = nvml.read(a, false);
            QCOMPARE(s.decoderPercent, 0.5);
            QCOMPARE(s.encoderPercent, 25.0);   // no samples kept: the latest value
            s = nvml.read(a, false);
            QCOMPARE(s.decoderPercent, 0.5);
            // Five more: the window has the last five, 1 s.
            const unsigned steady[] = {5, 5, 0, 5, 5};
            addDecoderSamples(steady, 5);
            s = nvml.read(a, false);
            QCOMPARE(s.decoderPercent, 4.0);

            s = nvml.read(b, true);
            QCOMPARE(s.pci, std::string("0000:02:00.0"));
            QCOMPARE(s.reasons, uint64_t(NvmlReason::GpuIdle));
            QCOMPARE(s.pstate, 8);
            QVERIFY(s.fanPercent.empty());
            QVERIFY(std::isnan(s.rxBytesPerSec));
            QCOMPARE(nvml.engines(b), NvmlEngine::Encoder | NvmlEngine::Decoder);
            QCOMPARE(s.encoderPercent, 0.0);
            QVERIFY(std::isnan(s.jpegPercent));
            QVERIFY(s.haveProcesses);
            QVERIFY(s.processes.empty());
        }
        QCOMPARE(shutdowns() - shutdownsBefore, 1);
        dlclose(fake);
    }
};

QTEST_GUILESS_MAIN(TestNvml)
#include "test_nvml.moc"
