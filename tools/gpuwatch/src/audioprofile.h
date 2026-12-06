// SPDX-License-Identifier: MIT
#pragma once

#include <cstdint>
#include <string>
#include <vector>

// What PipeWire's profiler (module-profiler, the source of pw-top) says
// about one cycle of a driver, without PipeWire's types: parsing is in
// pwprofiler, the use of it in AudioChannel.
namespace audio {

// The times of one node in a cycle (CLOCK_MONOTONIC ns): signalled,
// woken up, done; and its counter of xruns since it was created.
struct Block
{
    uint32_t id = 0;
    std::string name;
    int64_t prevSignal = 0;
    int64_t signal = 0;
    int64_t awake = 0;
    int64_t finish = 0;
    int32_t status = 0;
    // Its quantum and rate, as a follower asks for them (frames, Hz).
    uint32_t latencyNum = 0;
    uint32_t latencyDenom = 0;
    bool hasXruns = false;      // servers before 0.3.x leave it out
    uint32_t xruns = 0;
    // Runs a cycle behind the driver: its times are of the cycle before.
    bool async = false;
};

// One cycle of a driver and the nodes it drove.
struct Point
{
    int64_t cycles = 0;         // the driver's cycles so far
    uint32_t xruns = 0;         // the driver's xruns so far
    // Its clock: the quantum is duration frames of rateNum/rateDenom s.
    uint32_t rateNum = 0;
    uint32_t rateDenom = 0;
    int64_t duration = 0;
    int64_t delay = 0;          // frames between the clock and the device
    bool hasDriver = false;
    Block driver;
    std::vector<Block> followers;
};

// The quantum in ns, 0 if unknown.
double quantumNs(const Point &p);
// The quantum in frames and the rate in Hz, as pw-top shows them.
uint32_t quantumFrames(const Point &p);
uint32_t rateHz(const Point &p);
// From signal to awake and from awake to finish, ns; negative where the
// node has not got that far in the cycle (pw-top's "---").
int64_t waitNs(const Block &b);
int64_t busyNs(const Block &b);
// The time the graph took of the cycle, ns: from the driver's signal to
// the last finish of the driver and its followers that run in step;
// negative if unknown. Over the quantum it is the share of the buffer's
// reserve the cycle used: at 1 the graph was late.
int64_t graphNs(const Point &p);

} // namespace audio
