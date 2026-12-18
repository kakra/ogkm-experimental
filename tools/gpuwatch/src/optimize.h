// SPDX-License-Identifier: MIT
#pragma once

#include "bottleneck.h"

#include <cmath>
#include <cstdint>
#include <deque>
#include <map>
#include <string>
#include <utility>
#include <vector>

// Findings for the Optimize page: what limited an application over a
// stretch of time, how much of the time with frames and how many of its
// slow frames, from the bottleneck verdicts of its samples. Pure: the
// recorder hands in the samples, the page turns the findings into text
// and options (see catalog.h). The thresholds are guesses from a few
// measurements; they are here to be tuned.
namespace optimize {

// --- per sample ---------------------------------------------------------

// Video memory at least this full without a refusal: a warning before it
// overflows (the ogkm series counts refusals from about 97 %).
constexpr double kVramTight = 0.90;
// A frame at least this many times the median of its 1 s window is a
// spike: the same factor the I/O / memory stall rule takes as a sign that
// stalls hit the frames (bottleneck::kSpike).
constexpr double kSpikeFactor = bottleneck::kSpike;
// A limiter that does not hold: Unclear samples this unsteady (P95 over
// median, bottleneck::kUnsteady) whose median frame time lies within this
// share of the frame time of the window's capped samples. The cap verdict
// itself needs steady frames, so it never is unsteady.
constexpr double kUnsteadyJitter = bottleneck::kUnsteady;
constexpr double kCapMatch = 0.05;
// The GPU has room: capped or CPU-bound with the GPU below this share of
// the frame time and below this utilization by its driver's count.
constexpr double kHeadroomGpuShare = 0.60;
constexpr double kHeadroomGpuUtil = 0.70;
// Stalls with at least this many pages a second read back from swap
// (1 MiB/s at 4 KiB) are the memory running short, else the disk; where
// the rate is unknown, the longer of the memory and the I/O stall says.
constexpr double kSwapInRam = 256;

// --- over a window --------------------------------------------------------

// Impact of a finding: the share of the time with frames it held, or
// the share of the spikes that fell into that time (section 5 of the
// concept): a finding that holds 10 % of the time but explains 70 % of
// the stutter is high.
constexpr double kHighTime = 0.40, kHighSpikes = 0.50;
constexpr double kMediumTime = 0.15, kMediumSpikes = 0.20;
constexpr double kLowTime = 0.05, kLowSpikes = 0.10;
// Spike shares count only from this many spikes in the window on: two
// spikes say nothing about a cause.
constexpr int kMinSpikes = 5;
// Stutter: spikes per minute with frames. A guess: one every minute is
// noticed, one every 5 s spoils the run.
constexpr double kStutterLow = 1.0, kStutterMedium = 4.0, kStutterHigh = 12.0;
// Headroom only from this much time with frames on, and only where it
// held for this share of it with the resource never needed beyond: a
// quiet scene must not invite raising settings.
constexpr int64_t kHeadroomMinNs = 60'000'000'000LL;
constexpr double kHeadroomShare = 0.80;
// VRAM headroom: never above this share used, no refusal in the window.
constexpr double kHeadroomVram = 0.80;
// A frame cap is active where capped samples hold this share of the time;
// it is then the target instead of the refresh rate, if lower by more
// than kCapBelowRefresh.
constexpr double kCapShare = 0.30;
constexpr double kCapBelowRefresh = 0.03;
// The target counts as held while the median frame rate reaches this
// share of it.
constexpr double kTargetHeld = 0.95;
// A sample whose frame time is within this share of the target's frame
// interval, with steady frames (jitter at most kUnsteadyJitter), holds
// the target: what limited it then cost no frames, so its time does not
// count toward a problem; its spikes still do.
constexpr double kAtTarget = 0.05;
// No headroom, said in so many words, from this share of the frame time
// the GPU is busy (median) or this share of VRAM used (peak) on.
constexpr double kNoRoomGpu = 0.85;
constexpr double kNoRoomVram = kVramTight;

// One gpuwatch sample of the chosen application.
struct Sample
{
    int64_t t_ns = 0;
    int64_t interval_ns = 0;
    // The verdict of the sample; None: no frames (a gap, a pause), not
    // counted anywhere.
    bottleneck::Result result;
    double frameMs = NAN;           // median frame time of the 1 s window
    double jitter = NAN;            // P95 / median
    double gpuShare = NAN;          // of the frame time, 0..1
    double gpuUtilization = NAN;    // by its driver, 0..1
    double busiest = NAN;           // % of a core
    double vramShare = NAN;         // used over total, 0..1
    uint64_t vramUsed = 0, vramTotal = 0;   // bytes, 0 unknown
    double vramRefused = NAN;       // refusals in the sample, NaN where not counted
    // The stall shares the verdict took (the cgroup's, else the
    // system's), 0..1, and the major faults per second.
    double ioStall = NAN, memoryStall = NAN;
    double majorFaults = NAN;
    // Pages per second read back from swap (FrameRecorder::Inputs), NaN
    // unknown.
    double swapIns = NAN;
    int frames = 0;                 // presented in the interval
    int spikes = 0;                 // of them at least kSpikeFactor × the median
};

// Finding IDs, stable: the page links them to the wiki.
namespace id {
constexpr const char *VramFull = "vram-full";
constexpr const char *VramTight = "vram-tight";
constexpr const char *GpuBound = "gpu-bound";
// Parts of gpu-bound, not findings of their own (Figures::powerShare,
// thermalShare); the catalog names its options for them by these IDs.
constexpr const char *GpuPower = "gpu-power";
constexpr const char *GpuThermal = "gpu-thermal";
constexpr const char *CpuThread = "cpu-thread";
constexpr const char *CpuAll = "cpu-all";
constexpr const char *CpuOther = "cpu-other";
constexpr const char *CpuThrottled = "cpu-throttled";
constexpr const char *RamStalls = "ram-stalls";
constexpr const char *IoStalls = "io-stalls";
constexpr const char *Stutter = "stutter";
constexpr const char *HeadroomGpu = "headroom-gpu";
constexpr const char *HeadroomVram = "headroom-vram";
constexpr const char *UnsteadyCap = "unsteady-cap";
constexpr const char *VrrCeiling = "vrr-ceiling";
} // namespace id

// Problems are in the impact groups; headroom ("may go higher") and
// notes (hardware, cooling, background, early warnings: nothing a game
// setting changes) are sections of their own and never decide the
// status.
enum class Kind { Problem, Headroom, Note };
Kind kindOf(const std::string &id);

enum class Impact { None, Low, Medium, High };
Impact impactOf(double timeShare, double spikeShare);

// The figures that triggered a finding, those that apply to it; NaN or
// empty otherwise.
struct Figures
{
    double vramPeak = NAN, vramMedian = NAN;        // used over total, 0..1
    uint64_t vramPeakBytes = 0, vramTotal = 0;
    double refusedPerSecond = NAN;                  // while it held
    double gpuShareMedian = NAN, gpuSharePeak = NAN;    // 0..1
    double gpuUtilizationMedian = NAN;
    // gpu-bound: the share of its samples with the GPU at its power
    // limit, at a thermal limit.
    double powerShare = NAN, thermalShare = NAN;
    double busiestMedian = NAN;                     // % of a core
    // cpu-thread: the thread most often the limit, and its share of
    // the finding's samples; below kThreadConcentrated the limit moves
    // between threads.
    std::string thread;
    double threadShare = NAN;
    double stallMedian = NAN;                       // 0..1
    double faultsMedian = NAN;                      // per second
    double swapInsMedian = NAN;                     // pages per second
    double spikesPerMinute = NAN;
    double capFps = NAN;
    double jitterMedian = NAN;
    // stutter: the spikes by the finding that held when they came
    // (unclear where none did), the most first.
    std::vector<std::pair<std::string, int>> causes;
};
// One thread with this share of the CPU-bound samples limits; below it
// the limit moves between threads, and one setting helps little.
constexpr double kThreadConcentrated = 0.60;

struct Finding
{
    std::string id;
    Kind kind = Kind::Problem;
    Impact impact = Impact::None;
    // Of the time with frames; for a problem only the time it held while
    // the frames missed the target (atTarget()).
    double timeShare = 0;
    double spikeShare = NAN;        // of the spikes, NaN below kMinSpikes
    int64_t ns = 0;                 // time it held, at the target or not
    Figures figures;
};

// What the frames should reach: the refresh rate of the output the
// application presents on, NaN unknown; whether VRR is on there (1),
// off (0) or unknown (-1); whether the main swapchain waits for the
// vertical blank (FIFO, FIFO relaxed).
struct Display
{
    double refreshHz = NAN;
    int vrr = -1;
    bool fifo = false;
};

// VRR at its ceiling: VRR on, FIFO, and the frame rate within this many
// fps of the refresh rate for at least this share of the time. There the
// frames switch between VRR and vsync, the queue depth changes and the
// game's time step stops matching when its frames appear: motion looks
// uneven while the frame times stay smooth (an explanation from how
// FIFO and VRR work, not measured).
constexpr double kVrrCeilingFps = 1;
constexpr double kVrrCeilingShare = 0.50;

enum class Status { NoFrames, Smooth, Tight, NotSmooth };

struct Summary
{
    int64_t ns = 0;                 // time with frames
    int64_t frames = 0, spikes = 0;
    double medianFps = NAN;
    // The frame rate held 95 % of the time (5th percentile of the
    // samples' rates): what a frame cap may ask for.
    double lowFps = NAN;
    double capFps = NAN;            // the active frame cap, NaN none
    // The busiest thread, % of a core, in 95 % of the samples at most: CPU
    // settings may go higher only where no thread came near the limit.
    double busiestP95 = NAN;
    double targetFps = NAN;         // the cap, else the refresh rate
    bool targetIsCap = false;       // the cap, below the refresh rate
    bool targetHeld = false;
    // Over all samples with frames: GPU, VRAM, the GPU's power and
    // thermal limit (powerShare, thermalShare of all of them).
    Figures overall;
    Display display;
    Status status = Status::NoFrames;
    // Problems by impact (high first), then headroom, then notes; within
    // each by time share. Problems and notes below Low are left out and
    // counted in hidden.
    std::vector<Finding> findings;
    int hidden = 0;
    const Finding *find(const std::string &id) const;
};

// Whether the sample's frames hold the target (kAtTarget); false without
// a target.
bool atTarget(const Sample &s, double targetFps);

// The findings of a stretch of samples, oldest first.
Summary analyze(const std::vector<Sample> &samples, const Display &display);

// The per-sample findings: those that hold in one sample, given the frame
// time of the window's capped samples (NaN without). Stutter and headroom
// hold over a window only.
std::vector<const char *> sampleFindings(const Sample &s, double capFrameMs);

// Live: the last kLiveWindowNs, with hysteresis against scene changes. A
// finding turns on once it held for kLiveOnShare of the last kLiveOnNs,
// and off once it held for less than kLiveOffShare of the last
// kLiveOffNs; then it stays kLiveDimNs dimmed, so there is time to look.
// Headroom only once the window holds kHeadroomMinNs with frames.
constexpr int64_t kLiveWindowNs = 60'000'000'000LL;
constexpr int64_t kLiveOnNs = 10'000'000'000LL;
constexpr double kLiveOnShare = 0.50;
constexpr int64_t kLiveOffNs = 30'000'000'000LL;
constexpr double kLiveOffShare = 0.20;
constexpr int64_t kLiveDimNs = 60'000'000'000LL;

class Live
{
public:
    void add(const Sample &sample, const Display &display);
    void clear();

    struct Entry
    {
        Finding finding;            // its figures over the live window
        bool dimmed = false;        // turned off, still shown
        int64_t offNs = 0;          // when it turned off
    };
    // Those on, then the dimmed ones, at the time of the last sample.
    const std::vector<Entry> &entries() const { return m_entries; }
    // The analysis of the live window.
    const Summary &summary() const { return m_summary; }

private:
    double share(const std::string &id, int64_t span_ns) const;

    struct Held
    {
        Sample sample;
        // sampleFindings() of it, without the problems while it held the
        // target and had no spike.
        std::vector<const char *> ids;
    };
    std::deque<Held> m_samples;
    Summary m_summary;
    struct State
    {
        bool on = false;
        int64_t offNs = 0;
        Finding last;
    };
    std::map<std::string, State> m_state;
    std::vector<Entry> m_entries;
};

} // namespace optimize
