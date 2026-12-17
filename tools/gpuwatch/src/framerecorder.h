// SPDX-License-Identifier: MIT
#pragma once

#include "bottleneck.h"
#include "cpusensors.h"
#include "frameclients.h"
#include "memstats.h"
#include "optimize.h"
#include "pressure.h"
#include "seriesstore.h"
#include "threadcpu.h"

#include <cstdint>
#include <deque>
#include <map>
#include <string>
#include <vector>

// The applications that present with the gpuwatch layer and what limits
// the chosen one, recorded once for all views: the frames from the
// layer's files, the CPU time of the chosen application's threads, the
// pressure of its cgroup and of the system, and the bottleneck verdict.
// The frames belong to the application, not to a GPU.
class FrameRecorder
{
public:
    // dir: where the layer's files are; proc: the root of procfs.
    explicit FrameRecorder(const std::string &dir = "/dev/shm", const std::string &proc = "/proc");

    FrameClients &clients() { return m_clients; }
    const FrameClients &clients() const { return m_clients; }

    // Looks for new and ended applications, about once a second, and
    // chooses the newest unless the user chose one that still runs, or
    // chose an ended one and no application started since.
    void scan(int64_t now_ns);
    // The application the user chose; null goes back to the newest.
    void select(const FrameClient *client);
    // The chosen application, null if there is none.
    const FrameClient *selected() const;
    // Counts the changes of the chosen application, for what the views
    // smooth or hold of the previous one.
    uint64_t selection() const { return m_selection; }

    // Reads the new frames and, while the chosen application runs, its
    // threads, the pressure and the verdict; cpu is the CPU's latest
    // reading for the verdict, gpu the clock and utilisation of the GPU
    // that renders.
    struct GpuClock
    {
        double share = NAN;     // over the highest, NaN unknown
        bool limited = false;   // held back by its driver
        double utilization = NAN;   // busy by its driver, 0..1, NaN unknown
        // Of the GPU the selected application renders on; false when that
        // one is not known and these are the busiest GPU's.
        bool attributed = true;
        // Its video memory used over total, 0..1, NaN unknown; the VRAM
        // allocations its driver refused since the last sample, NaN where
        // it does not count them (only the ogkm series does).
        double vramShare = NAN;
        double vramRefused = NAN;
        // Whether its driver holds the clocks at its power limit (or the
        // board's, or the power brake), or at a thermal one.
        bool powerLimited = false;
        bool thermalLimited = false;
        // Its video memory in bytes, 0 unknown.
        uint64_t vramUsed = 0, vramTotal = 0;
    };
    void sample(int64_t now_ns, int64_t interval_ns, const CpuSensors::Sample &cpu, const GpuClock &gpu);
    void sample(int64_t now_ns, int64_t interval_ns, const CpuSensors::Sample &cpu)
    {
        sample(now_ns, interval_ns, cpu, GpuClock{});
    }
    // The time the chosen application ended (its last frame), 0 while it
    // runs: its series then hold their last picture.
    int64_t endedAt() const { return m_endedAt; }

    // The chosen application's series: copies of its frame rate, frame
    // time (ms) and GPU time per frame (ms), so a chart keeps its store
    // whichever is chosen; the busiest thread (% of a core) and the
    // application (cores).
    const SeriesStore &fps() const { return m_fps; }
    const SeriesStore &frameTime() const { return m_frameTime; }
    const SeriesStore &gpuTime() const { return m_gpuTime; }
    // The share of each sample the chosen application was in a gap
    // without frames (see FrameClient::gapNs()).
    const SeriesStore &gaps() const { return m_gaps; }
    const SeriesStore &busiest() const { return m_busiest; }
    const SeriesStore &processCpu() const { return m_processCpu; }
    // In % of the frame time: the GPU busy, the waits of the presenting
    // thread; the run delay of the busiest thread and the I/O or memory
    // stall, %.
    const SeriesStore &gpuShare() const { return m_gpuShare; }
    const SeriesStore &waitShare() const { return m_waitShare; }
    const SeriesStore &delay() const { return m_delay; }
    const SeriesStore &stall() const { return m_stall; }
    // Per verdict from Cap on, 0/1 each sample (see bottleneck::Verdict).
    static constexpr int kVerdicts = 7;
    const SeriesStore &verdict(int v) const { return m_verdicts[v]; }

    // The latest CPU time of the chosen application's threads, and
    // whether their I/O wait is known.
    const ThreadCpu::Result &cpu() const { return m_cpu; }
    bool hasIoWait() const { return m_threadCpu.hasIoWait(); }
    // What the latest verdict rests on.
    struct Inputs
    {
        FrameClient::Window window;
        PressureSource::Share ioCgroup, memoryCgroup, ioSystem, memorySystem, cpuCgroup, cpuSystem;
        double systemCores = NAN;   // busy, of all
        int cores = 0;
        double majorFaults = 0;     // per second, of all threads of the application
        bool cgroupSeen = false;    // the application's cgroup is in sight
        double stall = NAN;         // the larger of I/O and memory, %
        // Pages per second read back from swap, of the application's
        // cgroup where in sight, else of the system (memstats::SwapIns).
        double swapIns = NAN;
        double gpuUtilization = NAN;    // of the GPU that renders, 0..1
        double vramShare = NAN;         // its video memory used, 0..1
        // VRAM allocations its driver refused in the last kVramRefusedNs,
        // -1 where it does not count them.
        int vramRefused = -1;
        bool presenting = false;
        // In a gap: the time since the last frame, ns; 0 if not. The
        // verdict is then None: no frames, nothing to judge.
        int64_t gapNs = 0;
    };
    const Inputs &inputs() const { return m_inputs; }
    // The verdict shown: the most frequent of the last 2 s.
    const bottleneck::Result &shownVerdict() const { return m_shown; }
    // While the verdict is other load: the busiest other processes.
    const std::vector<::ProcessCpu::Group> &otherLoad() const { return m_otherLoad; }
    // For the Optimize page: the output the chosen application presents
    // on, set before each sample; its samples of the last kHistoryNs
    // (summary) and the live view of the last minute. Both start anew
    // with another application.
    void setDisplay(const optimize::Display &display) { m_display = display; }
    const optimize::Display &display() const { return m_display; }
    static constexpr int64_t kHistoryNs = 15 * 60'000'000'000LL;
    const std::deque<optimize::Sample> &history() const { return m_history; }
    const optimize::Live &live() const { return m_live; }
    // The busiest threads in a calm order; of an ended run the ones it had
    // at its end, if gpuwatch followed it then.
    const ThreadRanking &ranking() const { return m_ranking; }

private:
    void choose();
    void restart();
    // Follows another client: the one before keeps its Bottleneck series
    // (and its last threads if it ended), the new one gets its own back.
    void follow(int pid, uint64_t start);
    // How long a refused VRAM allocation marks the video memory full: the
    // window of the verdict and a bit, so the note does not flicker.
    static constexpr int64_t kVramRefusedNs = 2'000'000'000LL;
    // Keeps the sample for the Optimize page.
    void keep(const FrameClient *c, const bottleneck::Result &result, int64_t now, int64_t interval,
              const GpuClock &gpu);
    void judge(const FrameClient *c, int64_t now, int64_t interval, const CpuSensors::Sample &cpu, const GpuClock &gpu);

    std::string m_proc;
    FrameClients m_clients;
    int m_pid = 0;
    uint64_t m_start = 0;
    bool m_picked = false;
    // Picked when it had already ended, and the latest start of a client
    // then: a client started later ends the look back.
    bool m_pickedEnded = false;
    uint64_t m_pickedNewest = 0;
    uint64_t m_selection = 0;
    int64_t m_endedAt = 0;
    SeriesStore m_fps, m_frameTime, m_gpuTime, m_gaps, m_busiest, m_processCpu;
    SeriesStore m_gpuShare, m_waitShare, m_delay, m_stall, m_verdicts[kVerdicts];
    ThreadCpu m_threadCpu;
    ThreadCpu::Result m_cpu;
    PressureSource m_ioCgroup, m_memoryCgroup, m_ioSystem, m_memorySystem, m_cpuCgroup, m_cpuSystem;
    memstats::SwapIns m_swapIns;
    SystemCpu m_systemCpu;
    ::ProcessCpu m_processScan;
    std::vector<::ProcessCpu::Group> m_otherLoad;
    ThreadRanking m_ranking;
    // The series of the runs not followed now, by pid and start time,
    // while they are in the list; of an ended run also its last threads.
    struct Run
    {
        SeriesStore busiest, processCpu, gpuShare, waitShare, delay, stall, verdicts[kVerdicts];
        ThreadRanking ranking;
    };
    std::map<std::pair<int, uint64_t>, Run> m_runs;
    std::deque<bottleneck::Result> m_recent;
    bottleneck::Result m_shown;
    Inputs m_inputs;
    optimize::Display m_display;
    std::deque<optimize::Sample> m_history;
    optimize::Live m_live;
    // The refused VRAM allocations of the last kVramRefusedNs: when, how many.
    std::deque<std::pair<int64_t, double>> m_vramRefusals;
};
