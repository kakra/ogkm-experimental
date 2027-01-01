// SPDX-License-Identifier: MIT AND BSD-2-Clause
#include "vidmemmap.h"

#include <algorithm>
#include <cmath>
#include <sstream>

namespace vidmem {

namespace {

bool toU64(const std::string &s, uint64_t &out)
{
    if (s.empty())
        return false;
    try {
        size_t used = 0;
        out = std::stoull(s, &used, 0);
        return used == s.size();
    } catch (...) {
        return false;
    }
}

// The words "key value key value ..." after the first ones of a line.
std::map<std::string, std::string> pairs(std::istringstream &in)
{
    std::map<std::string, std::string> out;
    std::string k, v;
    while (in >> k >> v)
        out[k] = v;
    return out;
}

} // namespace

Layout parseLayout(const std::string &text)
{
    Layout l;
    std::istringstream lines(text);
    std::string line;
    bool version = false, planes = false;
    uint64_t regions = 0;
    while (std::getline(lines, line)) {
        std::istringstream in(line);
        std::string key;
        if (!(in >> key))
            continue;
        if (key == "version") {
            std::string v;
            in >> v;
            version = v == "1";
        } else if (key == "planes") {
            std::vector<std::string> names;
            for (std::string n; in >> n;)
                names.push_back(n);
            planes = names == std::vector<std::string>{"unpinned", "pinned", "evicting", "scrubbing", "persistent",
                                                       "numa_reuse", "blacklist"};
        } else if (key == "region") {
            Region r;
            std::string id;
            in >> id;
            uint64_t n = 0;
            if (!toU64(id, n))
                return {};
            r.id = int(n);
            auto p = pairs(in);
            if (!toU64(p["base"], r.base) || !toU64(p["size"], r.size) || !toU64(p["frames"], r.frames) ||
                !toU64(p["offset"], r.offset) || !toU64(p["bytes"], r.bytes))
                return {};
            l.regions.push_back(r);
        } else {
            std::string v;
            in >> v;
            uint64_t n = 0;
            if (!toU64(v, n))
                continue;
            if (key == "frame_size")
                l.frameSize = n;
            else if (key == "chunk_frames")
                l.chunkFrames = n;
            else if (key == "chunk_bytes")
                l.chunkBytes = n;
            else if (key == "bitmap_bytes")
                l.bitmapBytes = n;
            else if (key == "regions")
                regions = n;
        }
    }
    l.ok = version && planes && l.frameSize && l.chunkFrames && l.chunkFrames % 64 == 0 && !l.regions.empty() &&
           l.regions.size() == regions;
    return l;
}

Stats parseStats(const std::string &text)
{
    Stats s;
    std::istringstream lines(text);
    std::string key, value;
    int seen = 0;
    while (lines >> key >> value) {
        uint64_t n = 0;
        if (!toU64(value, n))
            continue;
        if (key == "total_frames")
            s.totalFrames = n, seen |= 1;
        else if (key == "free_frames")
            s.freeFrames = n, seen |= 2;
        else if (key == "total_2m_pages")
            s.total2m = n, seen |= 4;
        else if (key == "free_2m_pages")
            s.free2m = n, seen |= 8;
    }
    s.ok = seen == 15;
    return s;
}

std::map<std::string, uint64_t> parseContigFail(const std::string &text)
{
    std::map<std::string, uint64_t> out;
    std::istringstream lines(text);
    std::string line;
    while (std::getline(lines, line)) {
        std::istringstream in(line);
        std::string key, value;
        uint64_t n = 0;
        if (in >> key >> value && toU64(value, n))
            out[key] = n;
    }
    if (!out.count("count"))
        out.clear();
    return out;
}

std::vector<uint64_t> Latency::row(const std::string &name) const
{
    const auto it = rows.find(name);
    return it != rows.end() ? it->second : std::vector<uint64_t>(buckets(), 0);
}

Latency parseLatency(const std::string &text)
{
    Latency out;
    bool version = false;
    std::istringstream lines(text);
    std::string line;
    std::vector<std::pair<std::string, std::vector<uint64_t>>> rows;
    while (std::getline(lines, line)) {
        std::istringstream in(line);
        std::string key, value;
        if (!(in >> key))
            continue;
        std::vector<uint64_t> numbers;
        uint64_t n = 0;
        bool good = true;
        while (in >> value) {
            if (!toU64(value, n)) {
                good = false;
                break;
            }
            numbers.push_back(n);
        }
        if (!good)
            continue;
        if (key == "version")
            version = numbers.size() == 1 && numbers[0] == 1;
        else if (key == "bounds_ns")
            out.bounds = numbers;
        else
            rows.emplace_back(key, std::move(numbers));
    }
    if (!version || out.bounds.empty())
        return Latency();
    for (auto &[key, numbers] : rows) {
        if (numbers.size() == out.buckets())
            out.rows[key] = std::move(numbers);
    }
    out.ok = true;
    return out;
}

Latency difference(const Latency &now, const Latency &before)
{
    if (!now.ok || !before.ok || now.bounds != before.bounds)
        return now;
    Latency out = now;
    for (auto &[key, counts] : out.rows) {
        const auto it = before.rows.find(key);
        if (it == before.rows.end())
            continue;
        for (size_t i = 0; i < counts.size(); ++i) {
            if (it->second[i] > counts[i])
                return now;
            counts[i] -= it->second[i];
        }
    }
    return out;
}

std::vector<RegionMap> decode(const Layout &layout, const std::string &bitmap)
{
    std::vector<RegionMap> maps;
    if (!layout.ok)
        return maps;
    const auto *data = reinterpret_cast<const unsigned char *>(bitmap.data());
    for (const Region &r : layout.regions) {
        RegionMap m;
        m.region = r;
        m.frames.assign(r.frames, 0);
        uint64_t pos = r.offset;
        for (uint64_t first = 0; first < r.frames; first += layout.chunkFrames) {
            const uint64_t n = std::min(layout.chunkFrames, r.frames - first);
            const uint64_t words = (n + 63) / 64;
            if (pos + kPlanes * words * 8 > bitmap.size())
                return {};
            for (int p = 0; p < kPlanes; ++p) {
                for (uint64_t w = 0; w < words; ++w, pos += 8) {
                    uint64_t word = 0;
                    for (int b = 0; b < 8; ++b)
                        word |= uint64_t(data[pos + b]) << (8 * b);
                    while (word) {
                        const int bit = __builtin_ctzll(word);
                        word &= word - 1;
                        const uint64_t f = first + w * 64 + bit;
                        if (f < first + n)
                            m.frames[f] |= uint8_t(1 << p);
                    }
                }
            }
        }
        maps.push_back(std::move(m));
    }
    return maps;
}

double Summary::fragmentation() const
{
    if (!freeFrames)
        return 0;
    return 1.0 - double(largestRun) / double(freeFrames);
}

Summary summarize(const std::vector<RegionMap> &maps, uint64_t frameSize)
{
    Summary s;
    const uint64_t per2m = frameSize ? (2u << 20) / frameSize : 0;
    auto addRun = [&](int region, uint64_t start, uint64_t length) {
        ++s.runs;
        const int bucket = 63 - __builtin_clzll(length);
        if (s.bucketRuns.size() <= size_t(bucket)) {
            s.bucketRuns.resize(bucket + 1);
            s.bucketFrames.resize(bucket + 1);
        }
        ++s.bucketRuns[bucket];
        s.bucketFrames[bucket] += length;
        if (length > s.largestRun) {
            s.largestRun = length;
            s.largestRegion = region;
            s.largestStart = start;
        }
    };
    for (size_t i = 0; i < maps.size(); ++i) {
        const auto &f = maps[i].frames;
        s.frames += f.size();
        uint64_t runStart = 0;
        bool inRun = false;
        for (uint64_t k = 0; k < f.size(); ++k) {
            const uint8_t v = f[k];
            s.unpinned += (v & Unpinned) != 0;
            s.pinned += (v & Pinned) != 0;
            s.evicting += (v & Evicting) != 0;
            s.scrubbing += (v & Scrubbing) != 0;
            s.blacklist += (v & Blacklist) != 0;
            if (isFree(v)) {
                ++s.freeFrames;
                if (!inRun)
                    runStart = k, inRun = true;
            } else if (inRun) {
                addRun(int(i), runStart, k - runStart);
                inRun = false;
            }
        }
        if (inRun)
            addRun(int(i), runStart, f.size() - runStart);
        if (per2m) {
            s.blocks2m += f.size() / per2m;
            for (uint64_t b = 0; b + per2m <= f.size(); b += per2m) {
                if (std::all_of(f.begin() + b, f.begin() + b + per2m, isFree))
                    ++s.free2m;
            }
            // The first frame on a physical 2 MiB boundary.
            const uint64_t baseFrame = maps[i].region.base / frameSize;
            for (uint64_t b = (per2m - baseFrame % per2m) % per2m; b + per2m <= f.size(); b += per2m) {
                ++s.blocks2mAligned;
                if (std::all_of(f.begin() + b, f.begin() + b + per2m, isFree))
                    ++s.free2mAligned;
            }
        }
    }
    return s;
}

uint32_t leadFrames(const RegionMap &map, uint64_t frameSize, uint32_t blockFrames)
{
    if (!frameSize || !blockFrames)
        return 0;
    const uint64_t into = (map.region.base / frameSize) % blockFrames;
    const uint64_t lead = into ? blockFrames - into : 0;
    return uint32_t(std::min<uint64_t>(lead, map.frames.size()));
}

uint64_t blockStart(uint64_t block, uint32_t blockFrames, uint32_t lead)
{
    if (!lead)
        return block * blockFrames;
    return block ? lead + (block - 1) * blockFrames : 0;
}

uint64_t blockOf(uint64_t frame, uint32_t blockFrames, uint32_t lead)
{
    if (!blockFrames)
        return 0;
    if (!lead)
        return frame / blockFrames;
    return frame < lead ? 0 : 1 + (frame - lead) / blockFrames;
}

std::vector<Block> blocks(const RegionMap &map, uint32_t blockFrames, uint32_t lead)
{
    std::vector<Block> out;
    if (!blockFrames)
        return out;
    const auto &f = map.frames;
    out.reserve(f.size() / blockFrames + 2);
    for (uint64_t b = 0; b < f.size(); b = blockStart(out.size(), blockFrames, lead)) {
        Block k;
        const uint64_t end = std::min<uint64_t>(f.size(), blockStart(out.size() + 1, blockFrames, lead));
        k.frames = uint32_t(end - b);
        for (uint64_t i = b; i < end; ++i) {
            const uint8_t v = f[i];
            k.blacklist += (v & Blacklist) != 0;
            if (isFree(v))
                continue;
            ++k.used;
            k.unpinned += (v & Unpinned) != 0;
            k.evicting += (v & Evicting) != 0;
            k.scrubbing += (v & Scrubbing) != 0;
        }
        out.push_back(k);
    }
    return out;
}

namespace {

int sign(int v) { return (v > 0) - (v < 0); }
// Division rounding down, also for negative numbers.
int floorHalf(int v) { return v >= 0 ? v / 2 : -((-v + 1) / 2); }

// After Jakub Červený's gilbert2d (github.com/jakubcerveny/gilbert): the
// curve from (x, y) through the rectangle spanned by the major axis
// (ax, ay) and the minor axis (bx, by). gilbert() is a derivative of that
// code and under its license:
//
// Copyright (c) 2018, Jakub Červený
// All rights reserved.
//
// Redistribution and use in source and binary forms, with or without
// modification, are permitted provided that the following conditions are
// met:
//
// * Redistributions of source code must retain the above copyright notice,
//   this list of conditions and the following disclaimer.
//
// * Redistributions in binary form must reproduce the above copyright
//   notice, this list of conditions and the following disclaimer in the
//   documentation and/or other materials provided with the distribution.
//
// THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS
// IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO,
// THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
// PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR
// CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL,
// EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO,
// PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR
// PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF
// LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING
// NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS
// SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
void gilbert(std::vector<uint32_t> &out, uint32_t width, int x, int y, int ax, int ay, int bx, int by)
{
    const int w = std::abs(ax + ay), h = std::abs(bx + by);
    const int dax = sign(ax), day = sign(ay), dbx = sign(bx), dby = sign(by);
    if (h == 1 || w == 1) {
        const int n = h == 1 ? w : h, dx = h == 1 ? dax : dbx, dy = h == 1 ? day : dby;
        for (int i = 0; i < n; ++i, x += dx, y += dy)
            out.push_back(uint32_t(y) * width + uint32_t(x));
        return;
    }
    int ax2 = floorHalf(ax), ay2 = floorHalf(ay), bx2 = floorHalf(bx), by2 = floorHalf(by);
    const int w2 = std::abs(ax2 + ay2), h2 = std::abs(bx2 + by2);
    if (2 * w > 3 * h) {
        // Long: two halves along the major axis.
        if ((w2 % 2) && w > 2) {
            ax2 += dax;
            ay2 += day;
        }
        gilbert(out, width, x, y, ax2, ay2, bx, by);
        gilbert(out, width, x + ax2, y + ay2, ax - ax2, ay - ay2, bx, by);
    } else {
        // Up the minor axis, along the major one, back down.
        if ((h2 % 2) && h > 2) {
            bx2 += dbx;
            by2 += dby;
        }
        gilbert(out, width, x, y, bx2, by2, ax2, ay2);
        gilbert(out, width, x + bx2, y + by2, ax, ay, bx - bx2, by - by2);
        gilbert(out, width, x + (ax - dax) + (bx2 - dbx), y + (ay - day) + (by2 - dby), -bx2, -by2, -(ax - ax2),
                -(ay - ay2));
    }
}

} // namespace

std::vector<uint32_t> hilbertCurve(uint32_t width, uint32_t height)
{
    std::vector<uint32_t> out;
    if (!width || !height)
        return out;
    out.reserve(size_t(width) * height);
    if (width >= height)
        gilbert(out, width, 0, 0, int(width), 0, 0, int(height));
    else
        gilbert(out, width, 0, 0, 0, int(height), int(width), 0);
    return out;
}

double islandHeat(uint64_t island, uint64_t left, uint64_t right)
{
    const double cut = double(std::min(left, right));
    if (cut <= 0 || island == 0)
        return 0;
    constexpr double kReach = 14;       // log2(16384 frames)
    const double share = cut / (cut + double(island));
    const double reach = std::clamp(std::log2(cut) / kReach, 0.0, 1.0);
    return share * reach;
}

std::vector<float> blockHeat(const RegionMap &map, uint32_t blockFrames, uint32_t lead)
{
    std::vector<float> out;
    if (!blockFrames)
        return out;
    const auto &f = map.frames;
    out.assign(f.empty() ? 0 : blockOf(f.size() - 1, blockFrames, lead) + 1, 0.0f);
    uint64_t left = 0;      // the free run before the current frame
    uint64_t i = 0;
    while (i < f.size()) {
        if (isFree(f[i])) {
            uint64_t j = i;
            while (j < f.size() && isFree(f[j]))
                ++j;
            left = j - i;
            i = j;
            continue;
        }
        uint64_t j = i;
        while (j < f.size() && !isFree(f[j]))
            ++j;
        uint64_t k = j;
        while (k < f.size() && isFree(f[k]))
            ++k;
        const float heat = float(islandHeat(j - i, left, k - j));
        for (uint64_t b = blockOf(i, blockFrames, lead); b <= blockOf(j - 1, blockFrames, lead); ++b)
            out[b] = std::max(out[b], heat);
        left = 0;           // set again by the free run that follows
        i = j;
    }
    return out;
}

Run runAt(const RegionMap &map, uint64_t frame)
{
    const auto &f = map.frames;
    if (frame >= f.size() || !isFree(f[frame]))
        return {};
    uint64_t a = frame, b = frame + 1;
    while (a > 0 && isFree(f[a - 1]))
        --a;
    while (b < f.size() && isFree(f[b]))
        ++b;
    return {a, b - a};
}

std::vector<Change> changes(const std::vector<std::vector<Block>> &before,
                            const std::vector<std::vector<Block>> &after)
{
    std::vector<Change> out;
    if (before.size() != after.size())
        return out;
    for (size_t r = 0; r < after.size(); ++r) {
        if (before[r].size() != after[r].size())
            return {};
    }
    for (size_t r = 0; r < after.size(); ++r) {
        for (size_t b = 0; b < after[r].size(); ++b) {
            if (after[r][b].used != before[r][b].used)
                out.push_back({r, b, after[r][b].used > before[r][b].used});
        }
    }
    return out;
}

} // namespace vidmem
