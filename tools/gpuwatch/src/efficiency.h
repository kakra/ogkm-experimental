// SPDX-License-Identifier: MIT
#pragma once

#include <cstdint>
#include <string>

#include "seriesstore.h"

// The energy a range of frames took: the integral of a power series (W)
// over the time the frame rate (frames/s) has data in the range, and the
// frames in that time, the integral of the frame rate. Not the mean of
// momentary values: a minute at 30 fps and 300 W (10 J per frame) and
// one at 120 fps and 300 W (2.5 J per frame) take 4 J per frame over
// both, not 6.25 J.
struct EnergyPerFrame
{
    double joules = 0;  // energy in the time with both series' data
    double frames = 0;  // frames in that time
    double seconds = 0; // that time

    // Joules per frame; NaN without frames.
    double perFrame() const;
    // Frames per joule, the same as fps per watt; NaN without energy.
    double framesPerJoule() const;
};

// Over the range from oldest_ns to newest_ns before now_ns (as
// SeriesStore::rangeStats()). Each bucket of fps that overlaps the range
// gives its mean rate for the part in the range and the share of it with
// data (a merged bucket may hold a gap); power over the same part from
// its own buckets. Where either series has no data (a gap, no game, no
// power reading), the time counts for neither, so a gap in the frames
// does not add energy, and one in power no frames.
EnergyPerFrame energyPerFrame(const SeriesStore &power, const SeriesStore &fps,
                              int64_t now_ns, int64_t oldest_ns, int64_t newest_ns);

// Joules per frame as shown: "2.41 J", "38.5 J", "850 mJ", "42.0 mJ";
// "–" for NaN.
std::string formatJoules(double joules);
// Frames per joule as fps per watt: "0.415", "12.3", "–" for NaN.
std::string formatFramesPerJoule(double frames);

// Joules per frame as series, for a chart: with each sample, the energy
// per frame over the window before it (energyPerFrame()), of the GPU, the
// CPU package and both. A gap where the newest sample has no frames (no
// game, or it paused) or a power has no data in the window; the sum only
// where both have.
class EnergyPerFrameSeries
{
public:
    explicit EnergyPerFrameSeries(int64_t window_ns);

    // fps: the frame rate; gpu and cpu: power (W), nullptr where none.
    void sample(int64_t now_ns, int64_t interval_ns, const SeriesStore &fps, const SeriesStore *gpu,
                const SeriesStore *cpu);

    const SeriesStore &gpu() const { return m_gpu; }
    const SeriesStore &cpu() const { return m_cpu; }
    const SeriesStore &sum() const { return m_sum; }

private:
    int64_t m_window;
    SeriesStore m_gpu, m_cpu, m_sum;
};

// The energy of a power series since a start, summed from its samples
// as they come: unlike the series, it keeps all of it however long
// gpuwatch runs. Samples without data (a gap) add neither energy nor
// time.
class EnergyCounter
{
public:
    // Adds the samples of power newer than the last call.
    void sample(const SeriesStore &power);

    double joules() const { return m_joules; }
    double seconds() const { return m_seconds; }  // the time with data
    // The mean power over that time, NaN before any.
    double meanWatts() const;
    // The share of the time from the first to the last sample with data
    // that joules() covers, 0..1, NaN before any: the energy of gaps (the
    // source unreadable, gpuwatch stalled or suspended) is not in it.
    double coverage() const;

private:
    double m_joules = 0, m_seconds = 0;
    int64_t m_lastEnd = 0;
    int64_t m_firstStart = -1, m_lastDataEnd = 0;
};

// An energy as shown: joules below one watt-hour ("850 J", "2400 J"),
// then watt-hours ("1.00 Wh", "12.3 Wh", "412 Wh") and from 1000 Wh
// kilowatt-hours ("1.23 kWh"); "–" for NaN.
std::string formatEnergy(double joules);
