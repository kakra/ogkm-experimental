// SPDX-License-Identifier: MIT
#include "efficiency.h"

#include <algorithm>
#include <cmath>
#include <charconv>

#include "seriesstore.h"

double EnergyPerFrame::perFrame() const
{
    return frames > 0 ? joules / frames : std::nan("");
}

double EnergyPerFrame::framesPerJoule() const
{
    return joules > 0 ? frames / joules : std::nan("");
}

EnergyPerFrame energyPerFrame(const SeriesStore &power, const SeriesStore &fps,
                              int64_t now_ns, int64_t oldest_ns, int64_t newest_ns)
{
    EnergyPerFrame e;
    const int64_t start = now_ns - oldest_ns;
    const int64_t end = now_ns - newest_ns;
    if (end <= start)
        return e;
    fps.forEachNewestFirst([&](const Bucket &b, int) {
        if (b.empty() || b.span_ns <= 0)
            return;
        // The bucket covers (end_ns - span_ns, end_ns].
        const int64_t from = std::max(b.end_ns - b.span_ns, start);
        const int64_t to = std::min(b.end_ns, end);
        if (to <= from)
            return;
        const auto p = power.rangeStats(now_ns, now_ns - from, now_ns - to);
        if (p.covered_ns <= 0 || std::isnan(p.avg))
            return;
        // The time with both: power's share of the part, the frames'
        // share of their bucket with data.
        const double share = b.samples ? double(b.n) / double(b.samples) : 1.0;
        const double t = double(std::min<int64_t>(p.covered_ns, to - from)) * share / 1e9;
        e.seconds += t;
        e.frames += b.avg() * t;
        e.joules += p.avg * t;
    });
    return e;
}

namespace {

// Fixed with a point, whatever the locale.
std::string fixed(double v, int decimals)
{
    char buf[32];
    const auto r = std::to_chars(buf, buf + sizeof buf, v, std::chars_format::fixed, decimals);
    return std::string(buf, r.ptr);
}

// Three significant figures, at most two decimals: 2.41, 38.5, 850.
std::string threeFigures(double v)
{
    return fixed(v, v < 9.995 ? 2 : v < 99.95 ? 1 : 0);
}

} // namespace

std::string formatJoules(double joules)
{
    if (std::isnan(joules))
        return "\u2013";
    // Below one joule in millijoules; what rounds to 1000 mJ is 1.00 J.
    if (joules < 0.9995)
        return threeFigures(joules * 1000) + " mJ";
    return threeFigures(joules) + " J";
}

std::string formatFramesPerJoule(double frames)
{
    if (std::isnan(frames))
        return "\u2013";
    return fixed(frames, frames < 1 ? 3 : frames < 10 ? 2 : 1);
}
