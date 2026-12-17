// SPDX-License-Identifier: MIT
#pragma once

#include <cmath>
#include <string>

// What limits the frame rate of an application, from a short window of
// frame, GPU and thread measurements. A heuristic: the rules and their
// thresholds are below, and the result says which rule decided.
namespace bottleneck {

// The GPU was busy for at least this share of the frame time.
constexpr double kGpuLimited = 0.90;
// A GPU that busy below this share of its highest clock, with its driver
// not holding the clocks back, clocks down to a frame cap: an APU or a
// Radeon picks the lowest clock that keeps the cap (the Steam Deck at
// 1040 of 1600 MHz with 86 % busy under a 40 fps cap).
constexpr double kGpuClockHeadroom = 0.80;
// Below this share the GPU is not what the frames wait for. Between it
// and kGpuLimited the GPU limits only where its driver holds its clocks
// at the power or a thermal limit: it works slower than it could, and
// the gaps between its submissions make the rest.
constexpr double kGpuNotBusy = 0.75;
// The GPU busy for at least this share of the time by its driver's count
// (hwmon, NVML, all processes) limits the frames even where the layer
// measured less: part of its work lies outside the submissions it times
// (ETS2 with DXVK at 68 % of the frame time, 97 to 99 % busy).
constexpr double kGpuUtilBusy = 0.95;
// Steady frames point to a cap only while the GPU is below this share
// busy by its driver's count.
constexpr double kGpuUtilCapMax = 0.90;
// With vsync (FIFO), the presenting thread waited for an image, in present
// or in fences for at least this share of the frame time: the display
// holds the frames back. Without vsync such waits are waits for the GPU or
// the presentation engine, not a cap.
constexpr double kCapWaitShare = 0.30;
// Frame times this steady (P95 / median) with neither GPU nor a thread
// busy also point to a cap, e.g. a limiter inside the game.
constexpr double kSteadyJitter = 1.10;
constexpr double kNotBusy = 75.0;           // % of a core
// A thread of the application at least this busy limits the frames.
constexpr double kThreadBusy = 90.0;        // % of a core
// A busy thread waiting this long for a core: other load takes the CPU.
constexpr double kContentionDelay = 20.0;   // % of the time
// Tasks of the application waited for a core this share of the time
// (cpu.pressure "some"): the CPU is saturated …
constexpr double kCpuPressure = 0.20;
// … by the application itself when it used at least this share of the
// busy core time of the system, else by other load.
constexpr double kOwnShare = 0.60;
// Frames suffer: steadier than this (P95 / median) and without spikes,
// a capped application is not held back by the CPU load beside it.
constexpr double kUnsteady = 1.25;
// Threads of the application at least this busy count as busy, for the
// "CPU busy in background" note.
constexpr double kBusyThread = 75.0;
constexpr int kBackgroundThreads = 4;
// Tasks of the application's cgroup (or the system, where its cgroup is
// out of sight) stalled on I/O or memory for this share of the time …
constexpr double kStallShare = 0.10;
// … together with frames this much longer than the median, or with
// this many major page faults a second: the stalls hit the frames.
constexpr double kSpike = 2.0;
constexpr double kFaultBurst = 50.0;
// … or with a median frame time this long: where every frame is slow (a
// few frames a second while the game thrashes), none is twice the median.
constexpr double kSlowFrameMs = 100.0;

// The video memory of the GPU the application renders on this full
// (used over total): it may overflow into system memory, where the
// frames wait for the GPU to read over PCIe and the system memory it
// takes may push the rest into swap. A note beside the verdict.
constexpr double kVramFull = 0.97;

enum class Verdict { None, Cap, Gpu, Cpu, Contention, Unclear, Io, CpuAll };

struct Input
{
    double frameMs = NAN;       // median frame time of the window
    double jitter = NAN;        // P95 / median frame time
    double blockedMs = NAN;     // median wait per frame (acquire, present, fences)
    double gpuMs = NAN;         // median GPU time, NaN if not measured
    // GPU time over frame time of the window, 0..1; NaN: gpuMs / frameMs.
    double gpuShare = NAN;
    // The GPU's busy share by its driver (hwmon, NVML), 0..1, of all
    // processes; NaN where unknown.
    double gpuUtilization = NAN;
    bool vsync = true;          // FIFO present mode
    double busiest = NAN;       // % of a core, busiest own thread
    std::string busiestName;
    double busiestDelay = NAN;  // its run delay, % of the time
    double spike = NAN;         // longest / median frame time of the window
    // Share of the time tasks stalled on I/O and on memory (PSI "some"),
    // of the application's cgroup, NaN where that is out of sight, and of
    // the whole system.
    double ioStall = NAN, memoryStall = NAN;
    double systemIoStall = NAN, systemMemoryStall = NAN;
    double majorFaults = NAN;   // per second, all threads of the application
    // Share of the time the application's tasks (its cgroup, NaN where out
    // of sight) or the system's waited for a core (PSI cpu "some").
    double cpuPressure = NAN, systemCpuPressure = NAN;
    double processCores = NAN;  // cores the application used
    double systemBusyCores = NAN;   // cores the whole system used
    int busyThreads = 0;        // threads of the application ≥ kBusyThread
    // The CPU package or a core was throttled for temperature, or the
    // package ran at its power limit.
    bool cpuThrottled = false;
    bool cpuPowerLimited = false;
    // The GPU's clock over its highest, 0..1, NaN where the highest is not
    // known (NVML); whether its driver says it holds the clocks back
    // (power, temperature, current).
    double gpuClockShare = NAN;
    bool gpuClockLimited = false;
    // Which limits: its power limit (or the board's, or the power brake),
    // a thermal one.
    bool gpuPowerLimited = false, gpuThermalLimited = false;
    // Whether gpuUtilization and the clock are of the GPU the application
    // renders on; false when it is not known which one that is, and they
    // are of the busiest GPU.
    bool gpuAttributed = true;
    // Video memory used over total of that GPU, 0..1, NaN unknown; whether
    // its driver refused allocations of it lately (the ogkm series' counter
    // vidmem_alloc_fail): 1 yes, 0 no, -1 where it does not count them.
    double vramShare = NAN;
    int vramRefused = -1;
};

struct Result
{
    Verdict verdict = Verdict::None;
    bool certain = true;        // false: a rule could not be checked (no GPU time)
    // The verdict rests on the driver's figures of a GPU that may not be
    // the application's (Input::gpuAttributed false); certain is false then.
    bool gpuUnattributed = false;
    std::string thread;         // for Cpu and Contention
    bool systemWide = false;    // Io: from the system's pressure, not the cgroup's
    int backgroundThreads = 0;  // Cap: busy threads beside the capped frames
    // A CPU verdict while the CPU was throttled for temperature: its
    // clocks were held down, so it did less than it could.
    bool throttled = false;
    bool powerLimited = false;      // the same for the CPU's power limit
    // A GPU verdict while the GPU's clocks were held at its power or a
    // thermal limit.
    bool gpuPowerLimited = false, gpuThermalLimited = false;
    // The video memory is full: its driver refused allocations of it, or,
    // where it does not count them, it is kVramFull used. A note beside
    // any verdict but None.
    bool vramFull = false;
    const char *rule = "";      // which rule decided, for the tooltip
};

Result classify(const Input &in);

// Short text: "GPU", "CPU · dxvk-cs", "CPU · other load", "VSync / cap",
// "I/O / memory stalls", "Unclear", with "?" where something could not be
// checked, "· power limit", "· thermal limit" or "· power and thermal
// limit" after a GPU verdict while its clocks were held there, "· VRAM
// full" while the video memory is, and "· CPU throttled
// (thermal)", "(power limit)" or both after a CPU verdict while the CPU
// was held back.
std::string label(const Result &r);

} // namespace bottleneck
