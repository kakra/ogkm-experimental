/*
 * The contiguous scan of a region map, from the bottom and from the top.
 *
 * "nvidia: optionally place large contiguous allocations from the top"
 * turns the scan of large allocations, at run time, and relies on both
 * directions finding a run in the same cases: the cache of failed requests
 * and the check before the scrubber wait ("nvidia: skip the scrubber wait
 * that cannot complete a run") do not know the direction. The check counts
 * the frames being scrubbed as free (scanIgnoreMask).
 *
 * For random maps (every state and attribute a frame can have), region
 * bases, ranges, sizes and alignments, both directions are compared with
 * a plain search over the frames: a run exists in the same cases, the
 * scan from the bottom returns the lowest one and the scan from the top
 * the highest one, with and without evictable frames and with the
 * scrubbing frames counted as free or not.
 *
 * usage: scan-direction [maps]   (exit 0 = all checks pass)
 *
 * SPDX-License-Identifier: MIT
 */
//@ covers "nvidia: skip the scrubber wait that cannot complete a run"
//@ covers "nvidia: optionally place large contiguous allocations from the top"
//@ requires src/nvidia/src/kernel/gpu/mem_mgr/phys_mem_allocator/regmap.c "pmaRegmapSetScanIgnoreMask"
//@ unit src/nvidia/src/kernel/gpu/mem_mgr/phys_mem_allocator/regmap.c
//@ mutant bottom-ignores-mask src/nvidia/src/kernel/gpu/mem_mgr/phys_mem_allocator/regmap.c "(pRegmap->scanIgnoreMask & NVBIT(i)))\n        {\n            continue;\n        }\n\n        while (latestFree[i] < (frameBaseIdx + numFrames))" "(0))\n        {\n            continue;\n        }\n\n        while (latestFree[i] < (frameBaseIdx + numFrames))"
//@ mutant top-ignores-mask src/nvidia/src/kernel/gpu/mem_mgr/phys_mem_allocator/regmap.c "(pRegmap->scanIgnoreMask & NVBIT(i)))\n        {\n            continue;\n        }\n\n        while (latestFree[i] > (frameBaseIdx - numFrames))" "(0))\n        {\n            continue;\n        }\n\n        while (latestFree[i] > (frameBaseIdx - numFrames))"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gpu/mem_mgr/phys_mem_allocator/phys_mem_allocator.h"
#include "gpu/mem_mgr/phys_mem_allocator/regmap.h"

#define FRAME       _PMA_64KB
#define MAX_FRAMES  320

static NvU64 rngState = 0x2545f4914f6cdd1dull;

static NvU32
rnd(NvU32 n)
{
    rngState ^= rngState << 13;
    rngState ^= rngState >> 7;
    rngState ^= rngState << 17;
    return (NvU32)(rngState % n);
}

static const PMA_PAGESTATUS states[] =
{
    STATE_FREE, STATE_FREE, STATE_FREE, STATE_FREE,
    STATE_PIN, STATE_UNPIN, STATE_UNPIN,
    STATE_UNPIN | ATTRIB_EVICTING,
    STATE_PIN | ATTRIB_PERSISTENT,
    STATE_UNPIN | ATTRIB_PERSISTENT,
    STATE_FREE | ATTRIB_SCRUBBING, STATE_FREE | ATTRIB_SCRUBBING,
    STATE_PIN | ATTRIB_BLACKLIST,
    STATE_FREE | ATTRIB_NUMA_REUSE,
};

/* Whether the frame blocks a run: any plane set that the scan does not skip */
static NvBool
blocks(PMA_PAGESTATUS s, NvBool evictable, NvU32 ignore)
{
    NvU32 i;

    for (i = 0; i < PMA_BITS_PER_PAGE; i++)
    {
        if (!(s & NVBIT(i)))
            continue;
        if (evictable && (i == MAP_IDX_ALLOC_UNPIN || i == MAP_IDX_PERSISTENT))
            continue;
        if (ignore & NVBIT(i))
            continue;
        return NV_TRUE;
    }
    return NV_FALSE;
}

/*
 * The lowest and highest start of a run, -1 if none. With evictable, a run
 * that needs no eviction counts first: the scan returns it if there is one.
 */
static void
search(const PMA_PAGESTATUS *map, NvU64 lo, NvU64 hi, NvU64 frames, NvU64 addrBase,
       NvU64 alignment, NvBool evictable, NvU32 ignore, long long *first, long long *last)
{
    NvU64 s, k;

    *first = *last = -1;
    for (s = lo; s + frames - 1 <= hi && s + frames - 1 >= s; s++)
    {
        if ((addrBase + s * FRAME) % alignment != 0)
            continue;
        for (k = 0; k < frames && !blocks(map[s + k], evictable, ignore); k++)
            ;
        if (k < frames)
            continue;
        if (*first < 0)
            *first = (long long)s;
        *last = (long long)s;
    }
}

static void
fail(unsigned n, const char *what, const PMA_PAGESTATUS *map, NvU64 frames)
{
    NvU64 f;

    fprintf(stderr, "FAIL map %u: %s\n  ", n, what);
    for (f = 0; f < frames; f++)
    {
        PMA_PAGESTATUS s = map[f];
        char c = (s & STATE_PIN) ? 'P' : (s & STATE_UNPIN) ? 'u' : '.';

        if (s & ATTRIB_SCRUBBING) c = 's';
        if (s & ATTRIB_EVICTING) c = 'E';
        if (s & ATTRIB_PERSISTENT) c = (c == 'P') ? 'Q' : 'q';
        if (s & ATTRIB_BLACKLIST) c = 'B';
        if (s & ATTRIB_NUMA_REUSE) c = 'n';
        fputc(c, stderr);
    }
    fputc('\n', stderr);
    exit(1);
}

static void
check_map(unsigned n)
{
    static PMA_PAGESTATUS map[MAX_FRAMES];
    PMA_STATS stats;
    NvU64 gen = 0;
    NvU64 frames = 64 + rnd(MAX_FRAMES - 64);
    /*
     * The region ends at or after a multiple of the localized reserve size:
     * pmaRegmapInit() assumes regions that span one. The base still takes
     * any 64 KiB offset to the alignments below.
     */
    NvU64 addrBase = PMA_LOCALIZED_MEMORY_RESERVE_SIZE - (NvU64)rnd(64) * FRAME;
    void *pMap;
    NvU64 f, q;
    char what[400];

    memset(&stats, 0, sizeof(stats));
    pMap = pmaRegmapInit(frames, addrBase, &stats, NV_FALSE);
    if (pMap == NULL)
        fail(n, "pmaRegmapInit", map, 0);
    pmaRegmapSetFreeGeneration(pMap, &gen);

    /* Runs of one state, so that long free runs exist too */
    for (f = 0; f < frames; )
    {
        NvU64 len = 1 + rnd(rnd(4) == 0 ? 24 : 4);
        PMA_PAGESTATUS s = states[rnd(sizeof(states) / sizeof(states[0]))];

        for (q = 0; q < len && f < frames; q++, f++)
        {
            map[f] = s;
            pmaRegmapChangeBlockStateAttrib(pMap, f, 1, s, MAP_MASK);
        }
    }
    for (f = 0; f < frames; f++)
    {
        if (pmaRegmapRead(pMap, f, NV_TRUE) != map[f])
            fail(n, "map does not read back", map, frames);
    }

    for (q = 0; q < 40; q++)
    {
        static const NvU64 aligns[] = { _PMA_64KB, 128 << 10, 256 << 10, 512 << 10,
                                        _PMA_2MB, 4 << 20 };
        NvU64 pageSize = rnd(8) == 0 ? _PMA_2MB : _PMA_64KB;
        NvU64 numPages = (pageSize == _PMA_2MB) ? 1 + rnd(2) : 1 + rnd(rnd(3) == 0 ? 40 : 8);
        NvU64 numFrames = numPages * (pageSize / FRAME);
        NvU64 alignment = aligns[rnd(6)];
        NvU64 rangeStart = 0, rangeEnd = 0, lo = 0, hi = frames - 1;
        NvBool skipEvict = rnd(2);
        NvU32 ignore = rnd(2) ? ATTRIB_SCRUBBING : 0;
        long long first, last, efirst, elast;
        int dir;

        if (alignment < pageSize)
            alignment = pageSize;
        if (rnd(4) == 0)
        {
            lo = rnd((NvU32)frames);
            hi = lo + rnd((NvU32)(frames - lo));
            rangeStart = lo * FRAME;
            rangeEnd = hi * FRAME + FRAME - 1;
            if (rangeStart == 0 && rangeEnd == 0)
                continue;
        }

        search(map, lo, hi, numFrames, addrBase, alignment, NV_FALSE, ignore, &first, &last);
        search(map, lo, hi, numFrames, addrBase, alignment, NV_TRUE, ignore, &efirst, &elast);

        pmaRegmapSetScanIgnoreMask(pMap, ignore);
        for (dir = 0; dir < 2; dir++)
        {
            NvU64 base = ~0ull, got = 0;
            NV_STATUS st = pmaRegmapScanContiguous(pMap, addrBase, rangeStart, rangeEnd,
                                                   numPages, &base, pageSize, alignment,
                                                   NV_FALSE, 0, &got, skipEvict, dir == 1);
            long long want = dir ? last : first;
            long long found = (st == NV_OK || st == NV_ERR_IN_USE) ?
                              (long long)((base - addrBase) / FRAME) : -1;

            snprintf(what, sizeof(what),
                     "%s scan of %llu x 0x%llx align 0x%llx frames %llu..%llu base 0x%llx "
                     "skipEvict %d ignore 0x%x: status 0x%x at %lld, expected a free run at %lld "
                     "(evictable run %lld..%lld)",
                     dir ? "top" : "bottom", (unsigned long long)numPages,
                     (unsigned long long)pageSize, (unsigned long long)alignment,
                     (unsigned long long)lo, (unsigned long long)hi,
                     (unsigned long long)addrBase, skipEvict, ignore, st, found, want,
                     efirst, elast);

            if (want >= 0)
            {
                if (st != NV_OK || found != want)
                    fail(n, what, map, frames);
            }
            else if (skipEvict || efirst < 0)
            {
                if (st != NV_ERR_NO_MEMORY)
                    fail(n, what, map, frames);
            }
            else
            {
                /* An evictable run: the scan names it for eviction */
                if (st != NV_ERR_IN_USE || found != (dir ? elast : efirst))
                    fail(n, what, map, frames);
            }
        }
        pmaRegmapSetScanIgnoreMask(pMap, 0);
    }
    pmaRegmapDestroy(pMap);
}

int
main(int argc, char **argv)
{
    unsigned maps = argc > 1 ? (unsigned)strtoul(argv[1], NULL, 0) : 3000;
    unsigned n;

    for (n = 0; n < maps; n++)
        check_map(n);
    printf("ok %u maps\n", maps);
    return 0;
}
