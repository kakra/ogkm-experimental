// SPDX-License-Identifier: MIT
#pragma once

#include "nvml.h"

#include <cstdint>
#include <string>
#include <vector>

// A calm list of the processes on NVIDIA's video engines for the Video
// page, as ThreadRanking is for threads: values smoothed over a few
// seconds, and rows that keep their places. NVML gives a process's share
// in whole percent, so one that uses the engines little shows only now
// and then (Chrome playing a video: NVDEC at 1 % in about two readings of
// five a quarter second apart, at 0 in the others; gaps of up to 8 s). A
// sample sets the row's target; advance() moves the shown values towards
// it, so they change about as smoothly as the charts. A row stays until none of its samples used a video engine
// for kGone. A process moves up past the one above it only once it is
// ahead by kMargin points for kHold; new ones join at the bottom.
class VideoRanking
{
public:
    static constexpr double kTau = 3.0;         // s, smoothing
    static constexpr double kMargin = 5.0;      // percentage points of all video engines
    static constexpr int64_t kHold = 2'000'000'000LL;
    static constexpr int64_t kGone = 10'000'000'000LL;

    struct Row
    {
        unsigned pid = 0;
        std::string name;
        // Smoothed, %.
        double decoder = 0, encoder = 0, jpeg = 0, ofa = 0, sm = 0;
        NvmlProcess target;     // its last sample
        int64_t active = 0;     // its last sample that used a video engine
        int64_t aheadSince = 0; // since when it is ahead of the row above

        double video() const { return decoder + encoder + jpeg + ofa; }
    };

    // The processes of one NVML reading, named: new targets.
    void update(int64_t now_ns, const std::vector<NvmlProcess> &processes);
    // Moves the values towards their targets and the rows up where they
    // earned it.
    void advance(int64_t now_ns);
    // A process that has ended.
    void drop(unsigned pid);
    void clear()
    {
        m_rows.clear();
        m_last = 0;
    }
    // Top to bottom.
    const std::vector<Row> &rows() const { return m_rows; }

private:
    std::vector<Row> m_rows;
    int64_t m_last = 0;
};
