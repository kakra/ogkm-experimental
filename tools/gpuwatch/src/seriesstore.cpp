// SPDX-License-Identifier: MIT
#include "seriesstore.h"

#include <algorithm>
#include <cmath>

void Bucket::mergeOlder(const Bucket &older)
{
    if (older.n) {
        if (n) {
            min = std::min(min, older.min);
            max = std::max(max, older.max);
        } else {
            min = older.min;
            max = older.max;
            last = older.last;
        }
        sum += older.sum;
        n += older.n;
    }
    samples += older.samples;
    span_ns += older.span_ns;
    end_ns = std::max(end_ns, older.end_ns);
}

std::vector<double> stackShares(const std::vector<const Bucket *> &buckets)
{
    std::vector<double> shares(buckets.size(), 0.0);
    double total = 0;
    for (size_t k = 0; k < buckets.size(); ++k) {
        if (buckets[k] && !buckets[k]->empty())
            shares[k] = buckets[k]->avg();
        total += shares[k];
    }
    if (total > 0) {
        for (double &s : shares)
            s /= total;
    }
    return shares;
}

double eventStrength(double events, double most)
{
    if (!(events > 0))
        return 0.0;
    if (!(most > 1))
        return 1.0;
    const double t = std::log1p(events - 1) / std::log1p(most - 1);
    return std::clamp(kEventFloor + (1 - kEventFloor) * t, kEventFloor, 1.0);
}

int mostSevere(const std::vector<double> &values, const std::vector<int> &ranks)
{
    int best = -1;
    for (size_t i = 0; i < values.size() && i < ranks.size(); ++i) {
        if (values[i] > 0 && (best < 0 || ranks[i] > ranks[size_t(best)]))
            best = int(i);
    }
    return best;
}

SeriesStore::SeriesStore()
    : SeriesStore(Config())
{
}

SeriesStore::SeriesStore(const Config &config)
    : m_config(config)
{
    m_config.tier0 = std::max(m_config.tier0, 2);
    m_config.perTier = std::max(m_config.perTier, 2);
    m_config.tiers = std::max(m_config.tiers, 1);
    m_tiers.resize(m_config.tiers);
    m_generation.assign(m_config.tiers, 0);
}

int SeriesStore::capacity(int index) const
{
    return index == 0 ? m_config.tier0 : m_config.perTier;
}

void SeriesStore::add(int64_t t_ns, double value, int64_t interval_ns)
{
    addRange(t_ns, value, value, value, interval_ns);
}

void SeriesStore::addRange(int64_t t_ns, double min, double max, double mean, int64_t interval_ns)
{
    if (interval_ns <= 0) {
        interval_ns = m_haveLast ? std::max<int64_t>(t_ns - m_lastNs, 0) : 0;
    } else if (m_haveLast) {
        // A timer that fired late: the bucket reaches back to the previous
        // sample, so no sliver of a gap lies between them. A pause of more
        // than two intervals stays a gap.
        const int64_t since = t_ns - m_lastNs;
        if (since > interval_ns && since <= 2 * interval_ns)
            interval_ns = since;
    }

    Bucket b;
    b.end_ns = t_ns;
    b.span_ns = interval_ns;
    b.samples = 1;
    if (!std::isnan(mean)) {
        b.n = 1;
        b.sum = b.last = mean;
        b.min = std::isnan(min) ? mean : std::min(min, mean);
        b.max = std::isnan(max) ? mean : std::max(max, mean);
    }

    m_lastNs = t_ns;
    m_haveLast = true;
    push(0, b);
}

void SeriesStore::push(int index, const Bucket &bucket)
{
    auto &t = m_tiers[index];
    t.push_back(bucket);
    ++m_generation[index];

    if (static_cast<int>(t.size()) <= capacity(index))
        return;

    if (index + 1 == tierCount()) {
        t.pop_front();
        return;
    }

    // Merge the two oldest buckets and move them one tier up.
    Bucket merged = t[1];
    merged.mergeOlder(t[0]);
    t.pop_front();
    t.pop_front();
    push(index + 1, merged);
}

size_t SeriesStore::bucketCount() const
{
    size_t n = 0;
    for (const auto &t : m_tiers)
        n += t.size();
    return n;
}

int64_t SeriesStore::spanNs() const
{
    int64_t span = 0;
    for (const auto &t : m_tiers)
        for (const auto &b : t)
            span += b.span_ns;
    return span;
}

double SeriesStore::recentMean(int64_t now_ns, int64_t window_ns) const
{
    const int64_t start = now_ns - window_ns;
    double weighted = 0;
    int64_t covered = 0;
    int64_t holdUntil = now_ns;     // the newer bucket's end
    bool done = false;
    forEachNewestFirst([&](const Bucket &b, int) {
        if (done)
            return;
        const int64_t from = std::max(b.end_ns, start);
        const int64_t to = std::min(holdUntil, now_ns);
        if (to > from && !b.empty()) {
            weighted += b.avg() * double(to - from);
            covered += to - from;
        }
        holdUntil = b.end_ns;
        done = b.end_ns <= start;
    });
    return covered > 0 ? weighted / double(covered) : std::nan("");
}

SeriesStore::Stats SeriesStore::windowStats(int64_t now_ns, int64_t window_ns) const
{
    double lo = INFINITY, hi = -INFINITY;
    bool any = false;
    forEachNewestFirst([&](const Bucket &b, int) {
        if (now_ns - b.end_ns >= window_ns || b.empty())
            return;
        lo = std::min(lo, b.min);
        hi = std::max(hi, b.max);
        any = true;
    });
    if (!any)
        return {std::nan(""), std::nan(""), std::nan("")};
    return {lo, hi, recentMean(now_ns, window_ns)};
}

SeriesStore::RangeStats SeriesStore::rangeStats(int64_t now_ns, int64_t oldest_ns, int64_t newest_ns) const
{
    const int64_t start = now_ns - oldest_ns;
    const int64_t end = now_ns - newest_ns;
    double lo = INFINITY, hi = -INFINITY, weighted = 0, sum = 0;
    int64_t covered = 0;
    bool any = false;
    forEachNewestFirst([&](const Bucket &b, int) {
        if (b.empty())
            return;
        // The bucket covers (end_ns - span_ns, end_ns]; a single sample
        // without span counts where its time lies in the range.
        const int64_t from = std::max(b.end_ns - b.span_ns, start);
        const int64_t to = std::min(b.end_ns, end);
        if (b.span_ns > 0 ? to <= from : (b.end_ns <= start || b.end_ns > end))
            return;
        lo = std::min(lo, b.min);
        hi = std::max(hi, b.max);
        any = true;
        if (b.span_ns > 0) {
            const int64_t part = to - from;
            weighted += b.avg() * double(part);
            covered += part;
            sum += b.sum * double(part) / double(b.span_ns);
        } else {
            sum += b.sum;
        }
    });
    if (!any)
        return {std::nan(""), std::nan(""), std::nan(""), 0.0, 0};
    return {lo, hi, covered > 0 ? weighted / double(covered) : std::nan(""), sum, covered};
}

SeriesStore::Extent SeriesStore::extent(int64_t now_ns, int64_t window_ns) const
{
    Extent e{std::nan(""), std::nan(""), 0.0};
    forEachNewestFirst([&](const Bucket &b, int) {
        if (now_ns - b.end_ns >= window_ns || b.empty())
            return;
        e.min = std::isnan(e.min) ? b.min : std::min(e.min, b.min);
        e.max = std::isnan(e.max) ? b.max : std::max(e.max, b.max);
        e.maxSum = std::max(e.maxSum, b.sum);
    });
    return e;
}

const Bucket *SeriesStore::bucketAt(int64_t now_ns, int64_t age_ns) const
{
    const int64_t t = now_ns - age_ns;
    // After the newest sample, until the next is due: the newest holds.
    if (!m_tiers.empty() && !m_tiers[0].empty()) {
        const Bucket &newest = m_tiers[0].back();
        if (t > newest.end_ns && t - newest.end_ns <= newest.span_ns)
            return &newest;
    }
    for (int k = 0; k < tierCount(); ++k) {
        const auto &tier = m_tiers[size_t(k)];
        for (auto it = tier.rbegin(); it != tier.rend(); ++it) {
            if (it->end_ns - it->span_ns < t && t <= it->end_ns)
                return &*it;
            if (it->end_ns < t)
                break;
        }
    }
    return nullptr;
}
