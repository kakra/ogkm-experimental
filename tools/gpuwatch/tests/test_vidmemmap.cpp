// SPDX-License-Identifier: MIT
#include <QTest>

#include "vidmemmap.h"

using namespace vidmem;

namespace {

// A bitmap as the driver writes it: per chunk the seven planes, each
// ceil(n / 64) little-endian words, from frames given per plane.
std::string bitmap(uint64_t frames, uint64_t chunkFrames, const std::vector<std::vector<uint64_t>> &set)
{
    std::string out;
    for (uint64_t first = 0; first < frames; first += chunkFrames) {
        const uint64_t n = std::min(chunkFrames, frames - first);
        const uint64_t words = (n + 63) / 64;
        for (int p = 0; p < kPlanes; ++p) {
            std::vector<uint64_t> w(words, 0);
            for (uint64_t f : set[p]) {
                if (f >= first && f < first + n)
                    w[(f - first) / 64] |= uint64_t(1) << ((f - first) % 64);
            }
            for (uint64_t word : w) {
                for (int b = 0; b < 8; ++b)
                    out.push_back(char((word >> (8 * b)) & 0xff));
            }
        }
    }
    return out;
}

const char *kLayout = "version 1\n"
                      "clock monotonic\n"
                      "now_ns 2956643337154\n"
                      "frame_size 65536\n"
                      "chunk_frames 128\n"
                      "chunk_bytes 112\n"
                      "planes unpinned pinned evicting scrubbing persistent numa_reuse blacklist\n"
                      "regions 1\n"
                      "region 0 base 0x5380000 size 13107200 frames 200 first_frame 0 offset 0 bytes 224\n"
                      "bitmap_bytes 224\n";

} // namespace

class TestVidmemMap : public QObject
{
    Q_OBJECT

private slots:
    void parsesTheLayout()
    {
        const Layout l = parseLayout(kLayout);
        QVERIFY(l.ok);
        QCOMPARE(l.frameSize, uint64_t(65536));
        QCOMPARE(l.chunkFrames, uint64_t(128));
        QCOMPARE(l.regions.size(), size_t(1));
        QCOMPARE(l.regions[0].base, uint64_t(0x5380000));
        QCOMPARE(l.regions[0].frames, uint64_t(200));
        QCOMPARE(l.regions[0].bytes, uint64_t(224));
    }

    void refusesOtherLayouts()
    {
        std::string v2 = kLayout;
        v2.replace(v2.find("version 1"), 9, "version 2");
        QVERIFY(!parseLayout(v2).ok);
        std::string planes = kLayout;
        planes.replace(planes.find("pinned evicting"), 15, "evicting pinned");
        QVERIFY(!parseLayout(planes).ok);
        std::string count = kLayout;
        count.replace(count.find("regions 1"), 9, "regions 2");
        QVERIFY(!parseLayout(count).ok);
        QVERIFY(!parseLayout("").ok);
    }

    void parsesStatsAndContigFail()
    {
        const Stats s = parseStats("now_ns 1\ntotal_frames 190363\nfree_frames 126956\n"
                                   "total_2m_pages 5948\nfree_2m_pages 3725\n");
        QVERIFY(s.ok);
        QCOMPARE(s.freeFrames, uint64_t(126956));
        QCOMPARE(s.free2m, uint64_t(3725));
        QVERIFY(!parseStats("total_frames 1\n").ok);

        const auto c = parseContigFail("now_ns 5\ncount 5368\nlast_bytes 6291456\nlast_flags 0x242\nfrag_fail 5213\n");
        QCOMPARE(c.at("count"), uint64_t(5368));
        QCOMPARE(c.at("last_flags"), uint64_t(0x242));
        QCOMPARE(c.at("frag_fail"), uint64_t(5213));
        QVERIFY(parseContigFail("frag_fail 1\n").empty());
    }

    // Frames 0-9 pinned, 40-49 unpinned, 70 scrubbing (and pinned),
    // 130-139 pinned (second chunk), 199 blacklisted only (free).
    void decodesAndSummarizes()
    {
        std::vector<std::vector<uint64_t>> set(kPlanes);
        for (uint64_t f = 0; f < 10; ++f)
            set[1].push_back(f);
        for (uint64_t f = 40; f < 50; ++f)
            set[0].push_back(f);
        set[1].push_back(70);
        set[3].push_back(70);
        for (uint64_t f = 130; f < 140; ++f)
            set[1].push_back(f);
        set[6].push_back(199);
        const Layout l = parseLayout(kLayout);
        const auto maps = decode(l, bitmap(200, 128, set));
        QCOMPARE(maps.size(), size_t(1));
        const auto &f = maps[0].frames;
        QCOMPARE(f.size(), size_t(200));
        QCOMPARE(f[0], uint8_t(Pinned));
        QCOMPARE(f[45], uint8_t(Unpinned));
        QCOMPARE(f[70], uint8_t(Pinned | Scrubbing));
        QCOMPARE(f[135], uint8_t(Pinned));
        QCOMPARE(f[199], uint8_t(Blacklist));
        QVERIFY(isFree(f[199]));

        const Summary s = summarize(maps, l.frameSize);
        QCOMPARE(s.frames, uint64_t(200));
        QCOMPARE(s.freeFrames, uint64_t(200 - 31));
        QCOMPARE(s.pinned, uint64_t(21));
        QCOMPARE(s.unpinned, uint64_t(10));
        QCOMPARE(s.scrubbing, uint64_t(1));
        QCOMPARE(s.blacklist, uint64_t(1));
        // Free runs: 10-39 (30), 50-69 (20), 71-129 (59), 140-199 (60).
        QCOMPARE(s.runs, uint64_t(4));
        QCOMPARE(s.largestRun, uint64_t(60));
        QCOMPARE(s.largestStart, uint64_t(140));
        QCOMPARE(s.largestRegion, 0);
        // 2 MiB = 32 frames, from frame 0: blocks 0..5, free are
        // 96-127 and 160-191.
        QCOMPARE(s.blocks2m, uint64_t(6));
        QCOMPARE(s.free2m, uint64_t(2));
        // Aligned in physical memory: the base 0x5380000 is frame 1336,
        // 24 frames past a 2 MiB boundary, so the blocks start at 8, 40,
        // 72, 104, 136 and 168; free are 72-103 and 168-199.
        QCOMPARE(s.blocks2mAligned, uint64_t(6));
        QCOMPARE(s.free2mAligned, uint64_t(2));
        // Buckets: 16..31 (30, 20), 32..63 (59, 60).
        QCOMPARE(s.bucketRuns.size(), size_t(6));
        QCOMPARE(s.bucketRuns[4], uint64_t(2));
        QCOMPARE(s.bucketFrames[4], uint64_t(50));
        QCOMPARE(s.bucketRuns[5], uint64_t(2));
        QCOMPARE(s.bucketFrames[5], uint64_t(119));
        QCOMPARE(s.fragmentation(), 1.0 - 60.0 / 169.0);

        const auto b = blocks(maps[0], 32);
        QCOMPARE(b.size(), size_t(7));
        QCOMPARE(b[0].used, 10u);
        QCOMPARE(b[1].used, 10u);
        QCOMPARE(b[1].unpinned, 10u);
        QCOMPARE(b[2].scrubbing, 1u);
        QCOMPARE(b[6].frames, 8u);
        QCOMPARE(b[6].used, 0u);
        QCOMPARE(b[6].blacklist, 1u);

        const Run r = runAt(maps[0], 100);
        QCOMPARE(r.start, uint64_t(71));
        QCOMPARE(r.length, uint64_t(59));
        QCOMPARE(runAt(maps[0], 5).length, uint64_t(0));
        QCOMPARE(runAt(maps[0], 500).length, uint64_t(0));
    }

    void countsAligned2mBlocks()
    {
        // One used frame, 30: from the region's start, block 32-63 is
        // free, but no physically aligned block is.
        RegionMap m;
        m.region.base = 0x5380000;
        m.region.frames = 64;
        m.frames.assign(64, 0);
        m.frames[30] = Pinned;
        Summary s = summarize({m}, 65536);
        QCOMPARE(s.blocks2m, uint64_t(2));
        QCOMPARE(s.free2m, uint64_t(1));
        QCOMPARE(s.blocks2mAligned, uint64_t(1));
        QCOMPARE(s.free2mAligned, uint64_t(0));

        // The same frames on a 2 MiB boundary: both counts agree.
        m.region.base = 0x5400000;
        s = summarize({m}, 65536);
        QCOMPARE(s.blocks2mAligned, uint64_t(2));
        QCOMPARE(s.free2mAligned, uint64_t(1));

        // 16 frames further, 8 past a boundary: the aligned block 24-55
        // holds frame 30, the next does not fit.
        m.region.base = 0x5380000 + 16 * 65536;
        s = summarize({m}, 65536);
        QCOMPARE(s.blocks2mAligned, uint64_t(1));
        QCOMPARE(s.free2mAligned, uint64_t(0));
    }

    void refusesShortData()
    {
        const Layout l = parseLayout(kLayout);
        QVERIFY(decode(l, std::string(100, '\0')).empty());
        const auto maps = decode(l, std::string(224, '\0'));
        QCOMPARE(maps.size(), size_t(1));
        const Summary s = summarize(maps, l.frameSize);
        QCOMPARE(s.freeFrames, uint64_t(200));
        QCOMPARE(s.fragmentation(), 0.0);
    }

    void findsChangedBlocks()
    {
        const std::vector<std::vector<Block>> before = {{{32, 0}, {32, 10}, {32, 32}}};
        std::vector<std::vector<Block>> after = before;
        QVERIFY(changes(before, after).empty());
        after[0][0].used = 4;      // taken
        after[0][2].used = 31;     // freed
        const auto c = changes(before, after);
        QCOMPARE(c.size(), size_t(2));
        QCOMPARE(c[0].block, size_t(0));
        QVERIFY(c[0].allocated);
        QCOMPARE(c[1].block, size_t(2));
        QVERIFY(!c[1].allocated);
        // Another layout: nothing to compare.
        after[0].pop_back();
        QVERIFY(changes(before, after).empty());
        QVERIFY(changes(before, {}).empty());
    }

    void parsesLatency()
    {
        const std::string text = "version 1\n"
                                 "bounds_ns 1000 2000 4000\n"
                                 "lock_wait 5 1 0 0\n"
                                 "scrub_ok 0 0 2 7\n"
                                 "total_fail 1 2\n"          // too short: left out
                                 "future_row 1 2 3 4\n";
        const Latency l = parseLatency(text);
        QVERIFY(l.ok);
        QCOMPARE(l.buckets(), size_t(4));
        QCOMPARE(l.row("scrub_ok"), (std::vector<uint64_t>{0, 0, 2, 7}));
        QCOMPARE(l.row("total_fail"), (std::vector<uint64_t>{0, 0, 0, 0}));
        QCOMPARE(l.rows.size(), size_t(3));
        QVERIFY(!parseLatency("version 2\nbounds_ns 1000\nscan 1 2\n").ok);
        QVERIFY(!parseLatency("version 1\nscan 1 2\n").ok);

        const Latency later = parseLatency("version 1\nbounds_ns 1000 2000 4000\nlock_wait 6 1 0 0\nscrub_ok 0 0 3 9\n");
        const Latency d = difference(later, l);
        QCOMPARE(d.row("lock_wait"), (std::vector<uint64_t>{1, 0, 0, 0}));
        QCOMPARE(d.row("scrub_ok"), (std::vector<uint64_t>{0, 0, 1, 2}));
        // A reloaded module: fewer than before, so the counts themselves.
        const Latency reloaded = parseLatency("version 1\nbounds_ns 1000 2000 4000\nlock_wait 1 0 0 0\n");
        QCOMPARE(difference(reloaded, l).row("lock_wait"), (std::vector<uint64_t>{1, 0, 0, 0}));
    }

    void alignsBlocksToPhysicalMemory()
    {
        constexpr uint64_t kFrame = 65536;
        // 0, 1.5 and 0.5 MiB past a 2 MiB boundary: the first
        // block has the frames up to the next one.
        for (auto [base, lead] : {std::pair{uint64_t(0x5400000), 0u}, {0x5400000 - 0x80000, 8u},
                                  {uint64_t(0x5380000), 8u}, {0x5200000 + 0x80000, 24u}}) {
            RegionMap m;
            m.region.base = base;
            m.frames.assign(32 * 10 + 5, 0);
            QCOMPARE(leadFrames(m, kFrame, 32), lead);
            const auto b = blocks(m, 32, lead);
            // A lead block, full blocks, the rest at the end.
            const uint64_t full = lead ? (m.frames.size() - lead) / 32 : m.frames.size() / 32;
            const uint64_t tail = (m.frames.size() - lead) % 32;
            QCOMPARE(uint64_t(b.size()), (lead ? 1 : 0) + full + (tail ? 1 : 0));
            if (lead)
                QCOMPARE(b.front().frames, lead);
            QCOMPARE(b.back().frames, uint32_t(tail ? tail : 32));
            uint64_t frames = 0;
            for (size_t i = 0; i < b.size(); ++i) {
                QCOMPARE(blockStart(i, 32, lead), frames);
                QCOMPARE(blockOf(frames, 32, lead), uint64_t(i));
                QCOMPARE(blockOf(frames + b[i].frames - 1, 32, lead), uint64_t(i));
                // Every full block starts on a 2 MiB boundary.
                if (b[i].frames == 32)
                    QCOMPARE((base + frames * kFrame) % 0x200000, uint64_t(0));
                frames += b[i].frames;
            }
            QCOMPARE(frames, uint64_t(m.frames.size()));
            QCOMPARE(blockHeat(m, 32, lead).size(), b.size());
        }

        // Two regions: the free full blocks of the map are the summary's
        // free aligned 2 MiB blocks, the partial ones count for neither.
        RegionMap a, c;
        a.region.base = 0x5380000;
        a.frames.assign(200, 0);
        a.frames[40] = Pinned;          // in the first full block
        c.region.base = 0x20000000 + 0x100000;
        c.frames.assign(100, 0);
        c.frames[99] = Pinned;          // in the partial last block
        const Summary s = summarize({a, c}, kFrame);
        uint64_t freeFull = 0;
        for (const RegionMap *m : {&a, &c}) {
            for (const Block &k : blocks(*m, 32, leadFrames(*m, kFrame, 32)))
                freeFull += k.frames == 32 && !k.used;
        }
        QCOMPARE(freeFull, s.free2mAligned);
        QCOMPARE(leadFrames(c, kFrame, 32), 16u);
    }

    void ratesIslands()
    {
        // Packed against used memory or at the region's edge: no cut.
        QCOMPARE(islandHeat(1, 0, 1600), 0.0);
        // A single frame between two runs of 100 MiB is hot.
        QVERIFY(islandHeat(1, 1600, 3200) > 0.7);
        // A large allocation between the same runs is colder.
        QVERIFY(islandHeat(4096, 1600, 3200) < 0.3);
        // Between small runs it matters little.
        QVERIFY(islandHeat(1, 2, 2) < 0.1);

        // A region of 256 frames: used 0..31, free 32..127, one used
        // frame at 128, free 129..255. The single frame's block is hot,
        // the first one cold (it starts at the edge), free blocks 0.
        RegionMap m;
        m.frames.assign(256, 0);
        for (int i = 0; i < 32; ++i)
            m.frames[size_t(i)] = Pinned;
        m.frames[128] = Pinned;
        const auto heat = blockHeat(m, 32);
        QCOMPARE(heat.size(), size_t(8));
        QCOMPARE(heat[0], 0.0f);
        QCOMPARE(heat[1], 0.0f);
        QVERIFY(heat[4] > 0.4f);
        QCOMPARE(heat[5], 0.0f);
    }

    void walksTheHilbertCurve()
    {
        for (auto [w, h] : {std::pair{1u, 1u}, {4u, 4u}, {32u, 32u}, {128u, 16u}, {128u, 15u}, {7u, 5u}, {5u, 9u}}) {
            const std::vector<uint32_t> curve = hilbertCurve(w, h);
            QCOMPARE(curve.size(), size_t(w) * h);
            std::vector<bool> seen(curve.size());
            int diagonal = 0;
            for (size_t d = 0; d < curve.size(); ++d) {
                QVERIFY(curve[d] < curve.size());
                QVERIFY(!seen[curve[d]]);
                seen[curve[d]] = true;
                if (!d)
                    continue;
                const int dx = std::abs(int(curve[d] % w) - int(curve[d - 1] % w));
                const int dy = std::abs(int(curve[d] / w) - int(curve[d - 1] / w));
                // To a neighbouring cell, at most once diagonally.
                QVERIFY(std::max(dx, dy) == 1);
                diagonal += dx + dy == 2;
            }
            QVERIFY(diagonal <= 1);
            QCOMPARE(curve.front(), 0u);
        }
    }

    void emptyMapIsNotFragmented()
    {
        Summary s;
        QCOMPARE(s.fragmentation(), 0.0);
    }
};

QTEST_GUILESS_MAIN(TestVidmemMap)
#include "test_vidmemmap.moc"
