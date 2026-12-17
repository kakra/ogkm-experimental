// SPDX-License-Identifier: MIT
#include <QTest>

#include "bottleneck.h"

using namespace bottleneck;

namespace {

// A frame of 10 ms, steady, the GPU at 5 ms, a thread at 30 %.
Input base()
{
    Input in;
    in.frameMs = 10;
    in.jitter = 1.3;
    in.blockedMs = 0.5;
    in.gpuMs = 5;
    in.busiest = 30;
    in.busiestName = "dxvk-cs";
    in.busiestDelay = 1;
    return in;
}

} // namespace

class TestBottleneck : public QObject
{
    Q_OBJECT

private slots:
    void noFramesNoVerdict()
    {
        Input in;
        QCOMPARE(int(classify(in).verdict), int(Verdict::None));
        QCOMPARE(label(classify(in)), std::string());
    }

    void gpuLimited()
    {
        Input in = base();
        in.gpuMs = 9.2;
        // Waiting for the GPU in fences does not make it a cap.
        in.blockedMs = 6;
        const Result r = classify(in);
        QCOMPARE(int(r.verdict), int(Verdict::Gpu));
        QCOMPARE(label(r), std::string("GPU"));
        in.gpuMs = 8.9;
        QVERIFY(classify(in).verdict != Verdict::Gpu);
    }

    // A Steam Deck under a 40 fps cap: GPU busy through the frame at 1040
    // of 1600 MHz, nothing holding it back. It clocks down to the cap.
    void gpuAtALowClockIsACap()
    {
        Input in = base();
        in.gpuMs = 9.2;
        in.gpuClockShare = 1040.0 / 1600;
        Result r = classify(in);
        QCOMPARE(int(r.verdict), int(Verdict::Cap));
        // At its highest clock, or held back by a limit: the GPU.
        in.gpuClockShare = 0.95;
        QCOMPARE(int(classify(in).verdict), int(Verdict::Gpu));
        in.gpuClockShare = 0.5;
        in.gpuClockLimited = true;
        QCOMPARE(int(classify(in).verdict), int(Verdict::Gpu));
        // Without the highest clock (NVML) as before.
        in.gpuClockLimited = false;
        in.gpuClockShare = NAN;
        QCOMPARE(int(classify(in).verdict), int(Verdict::Gpu));
    }

        void gpuShareOfTheWindowWins()
    {
        // Medians can say 9.2 of 10 ms while the window's GPU time is half
        // of its frame time: the window's share decides.
        Input in = base();
        in.gpuMs = 9.2;
        in.gpuShare = 0.5;
        QVERIFY(classify(in).verdict != Verdict::Gpu);
        in.gpuShare = 0.95;
        QCOMPARE(int(classify(in).verdict), int(Verdict::Gpu));
    }

    void capByWaiting()
    {
        Input in = base();
        in.blockedMs = 3;   // 30 %
        QCOMPARE(int(classify(in).verdict), int(Verdict::Cap));
        QCOMPARE(label(classify(in)), std::string("VSync / cap"));
        in.blockedMs = 2.9;
        QVERIFY(classify(in).verdict != Verdict::Cap);
        // Without vsync the waits are for the GPU or the presentation
        // engine, not a cap.
        in.blockedMs = 6;
        in.vsync = false;
        QCOMPARE(int(classify(in).verdict), int(Verdict::Unclear));
    }

    void capBySteadyIdleFrames()
    {
        // A limiter inside the game: steady, nothing busy, little waiting.
        Input in = base();
        in.jitter = 1.05;
        QCOMPARE(int(classify(in).verdict), int(Verdict::Cap));
        // Not when a thread is busy.
        in.busiest = 80;
        QVERIFY(classify(in).verdict != Verdict::Cap);
    }

    // ETS2 without vsync: the layer times 68 % of the frame as GPU work,
    // the driver counts the GPU 98 % busy. Steady frames are no cap then.
    void gpuBusyByTheDriverIsTheGpu()
    {
        Input in = base();
        in.vsync = false;
        in.gpuShare = 0.68;
        in.jitter = 1.05;
        in.busiest = 60;
        in.gpuUtilization = 0.98;
        Result r = classify(in);
        QCOMPARE(int(r.verdict), int(Verdict::Gpu));
        QCOMPARE(label(r), std::string("GPU"));
        // The GPU idle half the time: the steady frames are a cap.
        in.gpuUtilization = 0.5;
        QCOMPARE(int(classify(in).verdict), int(Verdict::Cap));
        // Between the two: no GPU verdict, and no cap either.
        in.gpuUtilization = 0.92;
        r = classify(in);
        QVERIFY(r.verdict != Verdict::Gpu);
        QVERIFY(r.verdict != Verdict::Cap);
        // Unknown: as before.
        in.gpuUtilization = NAN;
        QCOMPARE(int(classify(in).verdict), int(Verdict::Cap));
    }

    // The driver's figures of a GPU that may not be the application's
    // (the busiest of several): the verdict stands, as a guess. The GPU
    // time the layer measured is the application's own and stays sure.
    void driverFiguresOfAnotherGpuAreAGuess()
    {
        Input in = base();
        in.vsync = false;
        in.gpuShare = 0.68;
        in.jitter = 1.05;
        in.busiest = 60;
        in.gpuUtilization = 0.98;
        in.gpuAttributed = false;
        Result r = classify(in);
        QCOMPARE(int(r.verdict), int(Verdict::Gpu));
        QVERIFY(r.gpuUnattributed);
        QVERIFY(!r.certain);
        in.gpuShare = 0.95;
        in.gpuClockShare = 1.0;
        r = classify(in);
        QCOMPARE(int(r.verdict), int(Verdict::Gpu));
        QVERIFY(!r.gpuUnattributed);
        QVERIFY(r.certain);
        // A low clock of a GPU that may be another: a cap, as a guess.
        in.gpuClockShare = 0.5;
        r = classify(in);
        QCOMPARE(int(r.verdict), int(Verdict::Cap));
        QVERIFY(r.gpuUnattributed);
        QVERIFY(!r.certain);
    }

    void cpuLimitedNamesTheThread()
    {
        Input in = base();
        in.busiest = 97;
        const Result r = classify(in);
        QCOMPARE(int(r.verdict), int(Verdict::Cpu));
        QCOMPARE(label(r), std::string("CPU · dxvk-cs"));
        // The GPU busy above 75 %: not clearly the CPU.
        in.gpuMs = 8;
        QVERIFY(classify(in).verdict != Verdict::Cpu);
    }

    void contention()
    {
        Input in = base();
        in.busiest = 60;
        in.busiestDelay = 25;
        QCOMPARE(int(classify(in).verdict), int(Verdict::Contention));
        QCOMPARE(label(classify(in)), std::string("CPU · other load"));
        in.busiestDelay = 19;
        QCOMPARE(int(classify(in).verdict), int(Verdict::Unclear));
    }

    void namesThermalThrottlingAfterACpuVerdict()
    {
        Input in = base();
        in.busiest = 60;
        in.busiestDelay = 25;
        in.cpuThrottled = true;
        QVERIFY(classify(in).throttled);
        QCOMPARE(label(classify(in)), std::string("CPU · other load · CPU throttled (thermal)"));
        in.cpuPowerLimited = true;
        QCOMPARE(label(classify(in)), std::string("CPU · other load · CPU throttled (thermal, power limit)"));
        in.cpuThrottled = false;
        QCOMPARE(label(classify(in)), std::string("CPU · other load · CPU throttled (power limit)"));
        in.cpuThrottled = true;
        in.cpuPowerLimited = false;
        // Not after a verdict that is not the CPU's.
        in.busiestDelay = 19;
        QVERIFY(!classify(in).throttled);
        QCOMPARE(label(classify(in)), std::string("Unclear"));
    }

    void ioAndMemoryStalls()
    {
        Input in = base();
        in.ioStall = 0.15;
        in.memoryStall = 0.0;
        // Stalls alone are not enough: they have to hit the frames.
        in.spike = 1.3;
        in.majorFaults = 0;
        QVERIFY(classify(in).verdict != Verdict::Io);
        in.spike = 2.5;
        Result r = classify(in);
        QCOMPARE(int(r.verdict), int(Verdict::Io));
        QCOMPARE(label(r), std::string("I/O / memory stalls"));
        QVERIFY(!r.systemWide);
        // Major faults count as a hit too; memory stalls as well as I/O.
        in.spike = 1.0;
        in.majorFaults = 80;
        in.ioStall = 0.0;
        in.memoryStall = 0.12;
        QCOMPARE(int(classify(in).verdict), int(Verdict::Io));
        // So do slow frames, where each one is slow and none stands out
        // (a few frames a second while the game thrashes).
        in.majorFaults = 0;
        QVERIFY(classify(in).verdict != Verdict::Io);
        in.frameMs = 400;
        in.blockedMs = 0;
        QCOMPARE(int(classify(in).verdict), int(Verdict::Io));
        in.frameMs = base().frameMs;
        in.blockedMs = base().blockedMs;
        in.majorFaults = 80;
        // Below 10 % no.
        in.memoryStall = 0.09;
        QVERIFY(classify(in).verdict != Verdict::Io);
        // The GPU rule comes first.
        in.memoryStall = 0.5;
        in.gpuMs = 9.5;
        QCOMPARE(int(classify(in).verdict), int(Verdict::Gpu));
        // Without the cgroup's pressure, the system's, marked uncertain.
        in.gpuMs = 5;
        in.ioStall = in.memoryStall = NAN;
        in.systemIoStall = 0.2;
        r = classify(in);
        QCOMPARE(int(r.verdict), int(Verdict::Io));
        QVERIFY(r.systemWide);
        QCOMPARE(label(r), std::string("I/O / memory stalls?"));
    }

    void gpuHeldAtItsPowerLimit()
    {
        // Horizon Zero Dawn at 4K under the power cap: the GPU busy 75 to
        // 90 % of the frame time, no thread busy, no stalls. Without a
        // limit no rule applies.
        Input in = base();
        in.gpuMs = 8.4;
        in.jitter = 1.3;
        in.vsync = false;
        QCOMPARE(int(classify(in).verdict), int(Verdict::Unclear));
        // Held at its power limit: the GPU.
        in.gpuClockLimited = true;
        in.gpuPowerLimited = true;
        Result r = classify(in);
        QCOMPARE(int(r.verdict), int(Verdict::Gpu));
        QCOMPARE(label(r), std::string("GPU · power limit"));
        in.gpuThermalLimited = true;
        QCOMPARE(label(classify(in)), std::string("GPU · power and thermal limit"));
        in.gpuPowerLimited = false;
        QCOMPARE(label(classify(in)), std::string("GPU · thermal limit"));
        // A routine limit (the reliability voltage) is not enough.
        in.gpuThermalLimited = false;
        QCOMPARE(int(classify(in).verdict), int(Verdict::Unclear));
        // Below 75 % the GPU waits for something else.
        in.gpuPowerLimited = true;
        in.gpuMs = 7.0;
        QCOMPARE(int(classify(in).verdict), int(Verdict::Unclear));
        // From 90 % on the GPU anyway, with its limit named.
        in.gpuMs = 9.5;
        QCOMPARE(label(classify(in)), std::string("GPU · power limit"));
        // Stalls that hit the frames come first.
        in.gpuMs = 8.4;
        in.memoryStall = 0.3;
        in.spike = 2.5;
        QCOMPARE(int(classify(in).verdict), int(Verdict::Io));
    }

    void notesFullVideoMemory()
    {
        // Thrashing with the VRAM overflowing into system memory: the note
        // beside the stall verdict.
        Input in = base();
        in.memoryStall = 0.4;
        in.ioStall = 0;
        in.frameMs = 400;
        in.blockedMs = 0;
        in.vramShare = 0.98;
        Result r = classify(in);
        QCOMPARE(int(r.verdict), int(Verdict::Io));
        QVERIFY(r.vramFull);
        QCOMPARE(label(r), std::string("I/O / memory stalls · VRAM full"));
        // A driver that counts its refusals decides: full only with one.
        in.vramRefused = 0;
        QVERIFY(!classify(in).vramFull);
        in.vramRefused = 1;
        in.vramShare = 0.90;
        QVERIFY(classify(in).vramFull);
        // Without a refusal count, below 97 % no.
        in.vramRefused = -1;
        QVERIFY(!classify(in).vramFull);
        in.vramShare = NAN;
        QVERIFY(!classify(in).vramFull);
        // Beside any verdict, and after the "?" of an uncertain one.
        in = base();
        in.gpuMs = 9.5;
        in.vramRefused = 1;
        QCOMPARE(label(classify(in)), std::string("GPU · VRAM full"));
        in.gpuMs = NAN;
        QVERIFY(label(classify(in)).find("? · VRAM full") != std::string::npos);
        // Not without a verdict.
        in.frameMs = NAN;
        QVERIFY(!classify(in).vramFull);
    }

    void cpuSaturatedByTheApplicationOrByOthers()
    {
        // Shader compilation on all cores: frames fluctuate, the game's
        // tasks wait for cores, and the game holds most of the busy time.
        Input in = base();
        in.vsync = true;
        in.blockedMs = 1;       // far from the cap
        in.jitter = 1.6;
        in.spike = 2.4;
        in.busiest = 97;
        in.busiestDelay = 2;    // the busiest thread itself waits little
        in.cpuPressure = 0.35;
        in.processCores = 14.5;
        in.systemBusyCores = 15.8;
        in.busyThreads = 14;
        Result r = classify(in);
        QCOMPARE(int(r.verdict), int(Verdict::CpuAll));
        QCOMPARE(label(r), std::string("CPU · all cores"));
        // The same waits behind someone else's load: contention.
        in.processCores = 3;
        QCOMPARE(int(classify(in).verdict), int(Verdict::Contention));
        // Without the cgroup's pressure the system's stands in, uncertain.
        in.processCores = 14.5;
        in.cpuPressure = NAN;
        in.systemCpuPressure = 0.4;
        r = classify(in);
        QCOMPARE(int(r.verdict), int(Verdict::CpuAll));
        QVERIFY(!r.certain);
    }

    void steadyCappedFramesOnlyGetANote()
    {
        // After the compilation: 60 fps held, the same load beside it.
        Input in = base();
        in.vsync = true;
        in.blockedMs = 8;
        in.jitter = 1.05;
        in.spike = 1.2;
        in.busiest = 99;
        in.cpuPressure = 0.3;
        in.processCores = 14;
        in.systemBusyCores = 15;
        in.busyThreads = 12;
        Result r = classify(in);
        QCOMPARE(int(r.verdict), int(Verdict::Cap));
        QCOMPARE(r.backgroundThreads, 12);
        QCOMPARE(label(r), std::string("VSync / cap · CPU busy in background"));
        // Nothing busy beside: no note.
        in.busyThreads = 0;
        in.cpuPressure = 0.01;
        QCOMPARE(label(classify(in)), std::string("VSync / cap"));
    }

    void oneThreadWithCoresToSpare()
    {
        Input in = base();
        in.busiest = 98;
        in.cpuPressure = 0.02;
        in.processCores = 1.4;
        in.systemBusyCores = 2;
        QCOMPARE(label(classify(in)), std::string("CPU · dxvk-cs"));
    }

    void unclear()
    {
        const Result r = classify(base());
        QCOMPARE(int(r.verdict), int(Verdict::Unclear));
        QVERIFY(r.certain);
    }

    void withoutGpuTimeTheVerdictIsUncertain()
    {
        Input in = base();
        in.gpuMs = NAN;
        in.busiest = 95;
        Result r = classify(in);
        QCOMPARE(int(r.verdict), int(Verdict::Cpu));
        QCOMPARE(label(r), std::string("CPU · dxvk-cs?"));
        in.busiest = 30;
        in.blockedMs = 5;
        r = classify(in);
        QCOMPARE(label(r), std::string("VSync / cap?"));
        // No steady-frames cap without knowing the GPU.
        in.blockedMs = 0.5;
        in.jitter = 1.0;
        QCOMPARE(label(classify(in)), std::string("Unclear?"));
    }
};

QTEST_GUILESS_MAIN(TestBottleneck)
#include "test_bottleneck.moc"
