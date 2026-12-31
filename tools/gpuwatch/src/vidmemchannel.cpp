// SPDX-License-Identifier: MIT
#include "vidmemchannel.h"

#include <cerrno>
#include <cmath>
#include <cstring>
#include <fcntl.h>
#include <iterator>
#include <unistd.h>

namespace {

// The whole file, up to max bytes, in reads of up to max bytes each:
// vidmem_bitmap in one read, so that the driver copies each chunk once
// and offsets stay multiples of 8. procfs files have no size, so read
// until the end. false with errno's text in error.
bool readAll(const std::string &path, std::string &out, std::string &error, size_t max = 1 << 16)
{
    out.assign(max, '\0');
    const int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        error = path + ": " + std::strerror(errno);
        out.clear();
        return false;
    }
    size_t have = 0;
    bool ok = true;
    while (have < max) {
        const ssize_t n = ::pread(fd, out.data() + have, max - have, off_t(have));
        if (n < 0) {
            if (errno == EINTR)
                continue;
            error = path + ": " + std::strerror(errno);
            ok = false;
            break;
        }
        if (n == 0)
            break;
        have += size_t(n);
    }
    ::close(fd);
    out.resize(have);
    return ok;
}

constexpr double kMiB = 1024.0 * 1024.0;

} // namespace

bool VidmemChannel::open(const std::string &dir)
{
    m_dir = dir;
    std::string text, error;
    m_available = readAll(dir + "/vidmem_layout", text, error) && vidmem::parseLayout(text).ok;
    return m_available;
}

void VidmemChannel::sample(int64_t now, int64_t interval)
{
    if (!m_available)
        return;
    std::string text, bitmap;
    vidmem::Stats stats;
    vidmem::Layout layout;
    std::vector<vidmem::RegionMap> maps;
    m_ok = false;
    if (readAll(m_dir + "/vidmem_stats", text, m_error)) {
        stats = vidmem::parseStats(text);
        if (!stats.ok)
            m_error = m_dir + "/vidmem_stats: unknown format";
    }
    if (stats.ok && readAll(m_dir + "/vidmem_layout", text, m_error)) {
        layout = vidmem::parseLayout(text);
        if (!layout.ok)
            m_error = m_dir + "/vidmem_layout: unknown format";
    }
    if (layout.ok && readAll(m_dir + "/vidmem_bitmap", bitmap, m_error, layout.bitmapBytes)) {
        maps = vidmem::decode(layout, bitmap);
        if (maps.empty())
            m_error = m_dir + "/vidmem_bitmap: shorter than its layout";
    }
    if (maps.empty()) {
        m_free.add(now, NAN, interval);
        m_largest.add(now, NAN, interval);
        m_fragmentation.add(now, NAN, interval);
        return;
    }
    m_ok = true;
    m_error.clear();
    m_stats = stats;
    m_layout = layout;
    m_maps = std::move(maps);
    m_summary = vidmem::summarize(m_maps, m_layout.frameSize);
    m_snapshotNs = now;
    ++m_generation;
    const double frame = double(m_layout.frameSize);
    m_free.add(now, double(m_stats.freeFrames) * frame / kMiB, interval);
    m_largest.add(now, double(m_summary.largestRun) * frame / kMiB, interval);
    m_fragmentation.add(now, m_summary.fragmentation(), interval);
}

bool ContigFail::open(const std::string &path)
{
    m_path = path;
    std::string text, error;
    m_available = readAll(path, text, error) && !vidmem::parseContigFail(text).empty();
    return m_available;
}

uint64_t ContigFail::value(const std::string &name) const
{
    const auto it = m_values.find(name);
    return it == m_values.end() ? 0 : it->second;
}

void ContigFail::sample(int64_t now, int64_t interval)
{
    if (!m_available)
        return;
    std::string text, error;
    std::map<std::string, uint64_t> values;
    if (readAll(m_path, text, error))
        values = vidmem::parseContigFail(text);
    if (values.empty()) {
        m_frag.add(now, NAN, interval);
        return;
    }
    const uint64_t last = value("frag_fail"), cur = values.count("frag_fail") ? values.at("frag_fail") : 0;
    // A reloaded module starts at 0 again.
    m_frag.add(now, m_haveLast && cur >= last ? double(cur - last) : 0.0, interval);
    m_values = std::move(values);
    m_haveLast = true;
}

bool PmaLatency::open(const std::string &path)
{
    m_path = path;
    m_reads.clear();
    std::string text, error;
    m_available = readAll(path, text, error) && vidmem::parseLatency(text).ok;
    return m_available;
}

const vidmem::Latency &PmaLatency::latest() const
{
    static const vidmem::Latency none;
    return m_reads.empty() ? none : m_reads.back().second;
}

void PmaLatency::sample(int64_t now)
{
    if (!m_available)
        return;
    std::string text, error;
    vidmem::Latency read;
    if (readAll(m_path, text, error))
        read = vidmem::parseLatency(text);
    if (!read.ok)
        return;
    // A reloaded module counts from 0 again: the older reads say nothing.
    if (!m_reads.empty()) {
        const vidmem::Latency &last = m_reads.back().second;
        bool fewer = last.bounds != read.bounds;
        for (const auto &[key, counts] : read.rows) {
            const auto it = last.rows.find(key);
            for (size_t i = 0; !fewer && it != last.rows.end() && i < counts.size(); ++i)
                fewer = counts[i] < it->second[i];
        }
        if (fewer)
            m_reads.clear();
    }
    m_reads.emplace_back(now, std::move(read));
    // Ten minutes are enough for any window a view asks for.
    constexpr int64_t kKeep = 600'000'000'000LL;
    while (m_reads.size() > 2 && m_reads.front().first < now - kKeep)
        m_reads.pop_front();
}

vidmem::Latency PmaLatency::window(int64_t window) const
{
    if (m_reads.size() < 2)
        return vidmem::Latency();
    const int64_t now = m_reads.back().first;
    // The oldest read at most window_ns before the latest.
    auto from = m_reads.begin();
    while (std::next(from) != m_reads.end() && from->first < now - window)
        ++from;
    if (std::next(from) == m_reads.end())
        --from;
    return vidmem::difference(m_reads.back().second, from->second);
}
