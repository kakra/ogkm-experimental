// SPDX-License-Identifier: MIT
#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <vector>

// One bucket of a series: the samples of a time range, summarized.
//
// The same fields serve all kinds of series; only the display differs:
//   gauge    (temperature, power): band min..max, line avg()
//   counter  (vram_pressure deltas): bars of sum, max is the largest
//            delta of one sample interval, so a single event stays visible
//   state    (one bit of a bitmask, sampled as 0 or 1): avg() is the share
//            of time the bit was set
// A sample without data (NaN) counts into span but not into n, so a bucket
// with n == 0 is a gap and must not be drawn as zero.
struct Bucket
{
    int64_t end_ns = 0;     // CLOCK_MONOTONIC time of the newest sample
    int64_t span_ns = 0;    // time covered by the bucket
    uint32_t n = 0;         // number of samples with data
    uint32_t samples = 0;   // number of samples, with or without data
    double min = 0.0;
    double max = 0.0;
    double sum = 0.0;
    double last = 0.0;      // newest value with data

    bool empty() const { return n == 0; }
    double avg() const { return n ? sum / n : 0.0; }

    // Merge an older bucket into this (newer) one.
    void mergeOlder(const Bucket &older);
};

// Shares of exclusive states from buckets of 0/1 stores that sampled
// together (one bucket per state, same time range): each bucket's mean,
// normalized to sum to 1; all 0 where no bucket has data.
std::vector<double> stackShares(const std::vector<const Bucket *> &buckets);

// Opacity of a bucket of an event counter (events per sample, summed
// over the bucket) in an event strip, 0..1: 0 without events, else from
// kEventFloor for one event up to 1 for most, the most events of a
// bucket in view, on a logarithmic scale, so that a single event stays
// visible beside a burst.
constexpr double kEventFloor = 0.35;
double eventStrength(double events, double most);
// The part of a bucket that decides its colour in a grouped strip row:
// of the parts with a value above 0, the one of the highest rank (the
// first of equals); -1 if none has any. values and ranks per part.
int mostSevere(const std::vector<double> &values, const std::vector<int> &ranks);

// A series of samples on a logarithmically compressed time axis.
//
// Tier 0 keeps one bucket per sample. Each further tier keeps buckets of
// twice the width of the tier before: when a tier overflows, its two
// oldest buckets are merged into one bucket of the next tier. The last
// tier drops its oldest bucket. Memory is fixed, adding a sample is O(1)
// amortized, and a tier k bucket only changes every 2^k samples, so a
// chart can cache the image of the older tiers.
class SeriesStore
{
public:
    struct Config
    {
        int tier0 = 240;    // buckets in tier 0 (one per sample)
        int perTier = 32;   // buckets in each further tier
        int tiers = 9;      // number of tiers, including tier 0
    };

    SeriesStore();
    explicit SeriesStore(const Config &config);

    // Add a sample taken at t_ns (CLOCK_MONOTONIC). value may be NaN for
    // "no data". interval_ns is the time since the previous sample, the
    // nominal one of a timer: where the previous sample lies up to twice
    // that back, the distance to it; 0 uses that distance always.
    void add(int64_t t_ns, double value, int64_t interval_ns = 0);
    // A sample that summarizes several values of its interval, e.g. the
    // frame times of a quarter second: its bucket spans min..max with the
    // given mean, so a single spike survives every merge. NaN mean for no
    // data.
    void addRange(int64_t t_ns, double min, double max, double mean, int64_t interval_ns = 0);

    int tierCount() const { return static_cast<int>(m_tiers.size()); }
    // Buckets of one tier, oldest first.
    const std::deque<Bucket> &tier(int index) const { return m_tiers[index]; }
    // All buckets, newest first, with their tier.
    template<typename F>
    void forEachNewestFirst(F f) const
    {
        for (int k = 0; k < tierCount(); ++k) {
            const auto &t = m_tiers[k];
            for (auto it = t.rbegin(); it != t.rend(); ++it)
                f(*it, k);
        }
    }

    // Time-weighted mean over the window_ns before now_ns, the series
    // taken as sample-and-hold: each bucket's mean holds from its end until
    // the next bucket's end, the newest until now. As now advances the
    // mean glides, whatever the sample rate. Gaps don't count; NaN without
    // data in the window. For a counter it is the mean count per sample.
    double recentMean(int64_t now_ns, int64_t window_ns) const;

    // Min and max over the buckets of all tiers that end within window_ns
    // before now_ns, and the time-weighted mean of recentMean(); gaps are
    // left out, all NaN without data.
    struct Stats
    {
        double min, max, avg;
    };
    Stats windowStats(int64_t now_ns, int64_t window_ns) const;

    // A time range in the past: from oldest_ns to newest_ns before now_ns
    // (oldest_ns > newest_ns >= 0). Min and max of the buckets that
    // overlap it, the mean weighted by how much of each bucket lies in
    // it, and the sum of the samples in it, a partly covered bucket's sum
    // in proportion (events of a counter); gaps left out. All NaN and a
    // sum of 0 without data; covered_ns is the time with data in it.
    struct RangeStats
    {
        double min, max, avg, sum;
        int64_t covered_ns;
    };
    RangeStats rangeStats(int64_t now_ns, int64_t oldest_ns, int64_t newest_ns) const;

    // What a chart of window_ns before now_ns scales to, from the buckets
    // that end within it: the extremes (gauges) and the largest sum
    // (counters' bars); gaps left out, NaN (0 for the sum) without data.
    struct Extent
    {
        double min, max, maxSum;
    };
    Extent extent(int64_t now_ns, int64_t window_ns) const;

    // The bucket that covers the time age_ns before now_ns, nullptr if
    // none does; after the newest sample, for one of its intervals, the
    // newest.
    const Bucket *bucketAt(int64_t now_ns, int64_t age_ns) const;

    size_t bucketCount() const;
    int64_t spanNs() const;     // time covered by all buckets
    int64_t newestNs() const { return m_lastNs; }

    // Times each tier received a new bucket; a chart redraws tier k
    // only when its generation changed.
    uint64_t generation(int index) const { return m_generation[index]; }

private:
    int capacity(int index) const;
    void push(int index, const Bucket &bucket);

    Config m_config;
    std::vector<std::deque<Bucket>> m_tiers;
    std::vector<uint64_t> m_generation;
    int64_t m_lastNs = 0;
    bool m_haveLast = false;
};
