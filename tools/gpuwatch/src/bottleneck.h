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
// Below this share the GPU is not what the frames wait for.
constexpr double kGpuNotBusy = 0.75;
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

enum class Verdict { None, Cap, Gpu, Cpu, Contention, Unclear };

struct Input
{
    double frameMs = NAN;       // median frame time of the window
    double jitter = NAN;        // P95 / median frame time
    double blockedMs = NAN;     // median wait per frame (acquire, present, fences)
    double gpuMs = NAN;         // median GPU time, NaN if not measured
    // GPU time over frame time of the window, 0..1; NaN: gpuMs / frameMs.
    double gpuShare = NAN;
    bool vsync = true;          // FIFO present mode
    double busiest = NAN;       // % of a core, busiest own thread
    std::string busiestName;
    double busiestDelay = NAN;  // its run delay, % of the time
};

struct Result
{
    Verdict verdict = Verdict::None;
    bool certain = true;        // false: a rule could not be checked (no GPU time)
    std::string thread;         // for Cpu and Contention
    const char *rule = "";      // which rule decided, for the tooltip
};

Result classify(const Input &in);

// Short text: "GPU", "CPU · dxvk-cs", "CPU contention", "VSync / cap",
// "Unclear", with "?" where the GPU time was missing.
std::string label(const Result &r);

} // namespace bottleneck
