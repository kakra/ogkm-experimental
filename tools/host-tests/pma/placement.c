/*
 * Where nv_pma_small_best_fit and the reserve of nv_pma_small_reserve_mb
 * place an allocation, and that they change nothing else.
 *
 * "nvidia: optionally place small allocations in the smallest free run"
 * places the allocations below nv_pma_large_threshold_kb in the smallest
 * free run they fit in. "nvidia: keep a reserve at the bottom
 * for small allocations" starts the scan of every allocation above
 * nv_pma_small_max_kb above a reserve at the bottom of each region, and the
 * negative cache remembers the first frame of each failed scan.
 *
 * 1  twins: systems get the same random history, made with the switches of
 *    the case on (best fit, reserve, placement from the top, in one or two
 *    regions of sizes that are no multiple of 64 frames, with and without
 *    eviction and scrub on free). Then one request of random kind goes to
 *    A with the switches on and to R with them off, but with what they
 *    should do spelled out: an address range above the reserve for a
 *    request held above it, PMA_ALLOCATE_REVERSE_ALLOC for one placed from
 *    the top. Checks (one region):
 *     - a request best fit leaves alone gets the same pages as in R and
 *       leaves the same state;
 *     - best fit returns the same status as R;
 *     - a contiguous request placed by best fit starts at the aligned start
 *       of the smallest free run it fits in, the lowest of equal ones, as
 *       computed here from the frames before the request; a discontiguous
 *       one takes its pages from the smallest runs first;
 *     - a request that finds no free run, or too few free pages, is placed
 *       as in R.
 *    With two regions: no page of a request held above the reserve lies in
 *    the reserve of its region, and a contiguous request placed by best fit
 *    starts at the best start of its region.
 * 2  switches: two systems run the same random operations while the
 *    switches change between them (reserve on, off, larger, smaller, the
 *    limit of the small ones, best fit, the placement from the top), one
 *    with the negative cache, one whose cache is emptied before every call.
 *    Results and allocator state must stay the same after every operation:
 *    a failure the cache remembers must not fail a request that looks at
 *    more frames.
 * 3  eviction: a region full of unpinned pages; a small contiguous request
 *    that finds no free run for best fit must still evict, as without it.
 * 4  digest: with every switch off, a hash of the results of a fixed random
 *    history, to compare with a tree without the two commits
 *    (placement digest).
 *
 * usage: placement [seeds [probes]] | placement digest   (exit 0 = pass)
 *
 * SPDX-License-Identifier: MIT
 */
//@ covers "nvidia: optionally place small allocations in the smallest free run"
//@ covers "nvidia: keep a reserve at the bottom for small allocations"
//@ requires src/nvidia/src/kernel/gpu/mem_mgr/phys_mem_allocator/phys_mem_allocator.c "os_pma_small_reserve("
//@ requires src/nvidia/src/kernel/gpu/mem_mgr/phys_mem_allocator/regmap.c "_bestFitLocalizedWord("
//@ unit src/nvidia/src/kernel/gpu/mem_mgr/phys_mem_allocator/phys_mem_allocator.c
//@ unit src/nvidia/src/kernel/gpu/mem_mgr/phys_mem_allocator/phys_mem_allocator_util.c
//@ unit src/nvidia/src/kernel/gpu/mem_mgr/phys_mem_allocator/regmap.c
//@ local pma/env.c
//@ mutant best-fit-is-first-fit src/nvidia/src/kernel/gpu/mem_mgr/phys_mem_allocator/regmap.c "(end - aligned >= numFrames) && (end - start < bestLen))" "(end - aligned >= numFrames) && (best < 0))"
//@ mutant best-fit-ignores-alignment src/nvidia/src/kernel/gpu/mem_mgr/phys_mem_allocator/regmap.c "            best = (NvS64)aligned;" "            best = (NvS64)start;"
//@ mutant best-fit-ties-highest src/nvidia/src/kernel/gpu/mem_mgr/phys_mem_allocator/regmap.c "(end - aligned >= numFrames) && (end - start < bestLen))" "(end - aligned >= numFrames) && (end - start <= bestLen))"
//@ mutant best-fit-no-evict-fallback src/nvidia/src/kernel/gpu/mem_mgr/phys_mem_allocator/regmap.c "        pRegmap->bScanUsedBestFit = (frameFound >= 0);\n" "        pRegmap->bScanUsedBestFit = (frameFound >= 0);\n        if (frameFound < 0) { *numPagesAlloc = 0; return NV_ERR_NO_MEMORY; }\n"
//@ mutant discontig-takes-larger-runs src/nvidia/src/kernel/gpu/mem_mgr/phys_mem_allocator/regmap.c "        if (b > limit)\n            continue;" "        if (0)\n            continue;"
//@ mutant discontig-quota-ignored src/nvidia/src/kernel/gpu/mem_mgr/phys_mem_allocator/regmap.c "                if (quota == 0)\n                    break;" "                if (0)\n                    break;"
//@ mutant reserve-contig-ignored src/nvidia/src/kernel/gpu/mem_mgr/phys_mem_allocator/regmap.c "        localStart = NV_MAX(localStart, pRegmap->scanStartFrame);\n        if (localStart > localEnd)\n        {\n            *numPagesAlloc = 0;\n            return NV_ERR_NO_MEMORY;\n        }\n    }\n\n    pRegmap->bScanUsedBestFit = NV_FALSE;\n\n    if (pRegmap->bScanBestFit" "        (void)0;\n    }\n\n    pRegmap->bScanUsedBestFit = NV_FALSE;\n\n    if (pRegmap->bScanBestFit"
//@ mutant reserve-for-small-too src/nvidia/src/kernel/gpu/mem_mgr/phys_mem_allocator/phys_mem_allocator.c "        else if (!bReserveSmall)\n" "        else if (1)\n"
//@ mutant best-fit-localized-free src/nvidia/src/kernel/gpu/mem_mgr/phys_mem_allocator/regmap.c "    NvU64 used = _bestFitLocalizedWord(pRegmap, w);" "    NvU64 used = 0;"
//@ mutant best-fit-localized-one-late src/nvidia/src/kernel/gpu/mem_mgr/phys_mem_allocator/regmap.c "        bits = NV_U64_MAX << (f - first);" "        bits = NV_U64_MAX << (f - first) << 1;"
//@ mutant best-fit-localized-one-block src/nvidia/src/kernel/gpu/mem_mgr/phys_mem_allocator/regmap.c "        mask |= bits;\n    }" "        mask |= bits;\n        break;\n    }"
//@ mutant best-fit-localized-stops src/nvidia/src/kernel/gpu/mem_mgr/phys_mem_allocator/regmap.c "              LOCALIZATION_STATE_IS_LOCALIZED))\n            continue;" "              LOCALIZATION_STATE_IS_LOCALIZED))\n            break;"
//@ mutant reserve-not-rounded src/nvidia/src/kernel/gpu/mem_mgr/phys_mem_allocator/regmap.c "    if (((up - pRegmap->addrBase) >> PMA_PAGE_SHIFT) <= cap)\n        return (up - pRegmap->addrBase) >> PMA_PAGE_SHIFT;\n    if (down > pRegmap->addrBase)\n        return (down - pRegmap->addrBase) >> PMA_PAGE_SHIFT;\n    return frames;" "    (void)up; (void)down;\n    return frames;"
//@ mutant reserve-rounds-past-cap src/nvidia/src/kernel/gpu/mem_mgr/phys_mem_allocator/regmap.c "    if (((up - pRegmap->addrBase) >> PMA_PAGE_SHIFT) <= cap)" "    if (1)"
//@ mutant reserve-cap-exclusive src/nvidia/src/kernel/gpu/mem_mgr/phys_mem_allocator/regmap.c "    if (((up - pRegmap->addrBase) >> PMA_PAGE_SHIFT) <= cap)" "    if (((up - pRegmap->addrBase) >> PMA_PAGE_SHIFT) < cap)"
//@ mutant reserve-never-down src/nvidia/src/kernel/gpu/mem_mgr/phys_mem_allocator/regmap.c "    if (down > pRegmap->addrBase)\n        return (down - pRegmap->addrBase) >> PMA_PAGE_SHIFT;" "    (void)down;"
//@ mutant reserve-rounds-from-zero src/nvidia/src/kernel/gpu/mem_mgr/phys_mem_allocator/regmap.c "    end  = pRegmap->addrBase + (frames << PMA_PAGE_SHIFT);" "    end  = frames << PMA_PAGE_SHIFT; end += 0 * pRegmap->addrBase;"
//@ mutant neg-cache-ignores-start src/nvidia/src/kernel/gpu/mem_mgr/phys_mem_allocator/phys_mem_allocator.c "        if (pEntry->startFrame > startFrame)\n            continue;" "        if (0)\n            continue;"
/*
 * Not mutated, because the driver cannot tell: a best-fit run that ends past
 * the region (pmaRegmapInit marks the frames after the last one pinned, so
 * the run stops there anyway), best fit for a reverse scan (both
 * _pmaAllocatePages() and the regmap leave it out, each alone is
 * enough) and the start of the
 * scan left set after an allocation (every scan sets it first).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "env.h"

#define MAX_ALLOCS  256
#define MAX_PAGES   128

static unsigned long failures;

static NvU64 rngState;

static NvU32
rnd(NvU32 n)
{
    rngState ^= rngState << 13;
    rngState ^= rngState >> 7;
    rngState ^= rngState << 17;
    return (NvU32)(rngState % n);
}

typedef struct
{
    NvU64    pages[MAX_PAGES];
    NvLength count;
    NvU64    pageSize;
    NvU32    flags;
} Alloc;

typedef struct
{
    PmaSys sys;
    Alloc  allocs[MAX_ALLOCS];
} Sys;

/* The switches, as the module parameters would set them */
typedef struct
{
    NvU64 threshold;      /* nv_pma_large_threshold_kb, in bytes */
    NvBool bestFit;       /* nv_pma_small_best_fit */
    NvBool fromTop;       /* nv_pma_large_from_top */
    NvU64 reserveFrames;  /* nv_pma_small_reserve_mb, in frames (0: off) */
    NvU64 smallMax;       /* nv_pma_small_max_kb, in bytes */
} Switches;

/*
 * The reserve of a region of frames starting at address frame base, in
 * frames from its start (pmaRegmapReserveFrames()): capped to 1/64 of the
 * region; its end rounded up to the next physical 2 MiB boundary if that
 * stays within the cap, else down to the one below if that lies above the
 * start of the region, else left as it is.
 */
#define FRAMES_2MB (_PMA_2MB / FRAME)

/*
 * Whether a region of frames may start at address frame base: pmaRegmapInit()
 * computes the localizable blocks as [alignUp(base), alignDown(end)) in
 * 64 MiB and underflows when the region starts off a boundary and holds no
 * whole block (a huge allocation). Real regions are large; such test regions
 * start at 0.
 */
static NvBool
base_ok(NvU64 base, NvU64 frames)
{
    NvU64 block = PMA_LOCALIZED_MEMORY_RESERVE_FRAMES;

    return (base + frames) / block * block >= (base + block - 1) / block * block;
}

static NvU64
reserve_of(const Switches *w, NvU64 base, NvU64 frames)
{
    NvU64 cap = frames >> 6, n = w->reserveFrames < cap ? w->reserveFrames : cap, up, down;

    if (n == 0)
        return 0;
    up = (base + n + FRAMES_2MB - 1) / FRAMES_2MB * FRAMES_2MB;
    down = (base + n) / FRAMES_2MB * FRAMES_2MB;
    if (up - base <= cap)
        return up - base;
    if (down > base)
        return down - base;
    return n;
}

static void
set_switches(const Switches *w)
{
    env_best_fit_below = w->bestFit ? w->threshold : 0;
    env_from_top_bytes = w->fromTop ? w->threshold : 0;
    env_reserve_bytes = w->reserveFrames * FRAME;
    env_small_max_bytes = w->smallMax;
}

static void
switches_off(void)
{
    env_best_fit_below = env_from_top_bytes = env_reserve_bytes = env_small_max_bytes = 0;
}

typedef struct
{
    unsigned seed;
    NvBool   scrubOnFree, evict;
    NvU32    regions;
    NvU64    frames;
    Switches sw;
    unsigned steps;
    NvU64    baseFrame;   /* address frame of the first region: 0, 0.5, 1 or 1.5 MiB */
    NvU32    localize;    /* blocks of 64 MiB to localize in each region, by bit */
} Config;

static void
report(const Config *c, unsigned probe, const char *what, const char *why)
{
    fprintf(stderr, "FAIL seed %u probe %u (scrub %d, evict %d, regions %u, frames %llu at %llu, "
            "best fit %d, from top %d, threshold %llu KiB, reserve %llu frames, small %llu KiB): "
            "%s%s%s\n", c->seed, probe, c->scrubOnFree, c->evict, c->regions,
            (unsigned long long)c->frames, (unsigned long long)c->baseFrame, c->sw.bestFit, c->sw.fromTop,
            (unsigned long long)(c->sw.threshold >> 10), (unsigned long long)c->sw.reserveFrames,
            (unsigned long long)(c->sw.smallMax >> 10), what, why ? ": " : "", why ? why : "");
    if (++failures > 20 && getenv("PLACEMENT_ALL") == NULL)
        exit(1);
}

/* One random operation of the history; the generator state decides it */
static void
history_step(Sys *s, NvBool evict, NvBool scrubOnFree)
{
    NvU32 r = rnd(100), id = 1 + rnd(MAX_ALLOCS - 1);
    Alloc *a = &s->allocs[id];

    if (r < 55 && a->count == 0)
    {
        NvU32 flags = PMA_ALLOCATE_DONT_EVICT;
        NvLength count = 1 + rnd(rnd(4) ? 3 : 12);
        NvU64 pageSize = rnd(12) == 0 ? _PMA_2MB : FRAME;

        if (pageSize == _PMA_2MB)
            count = 1;
        if (rnd(3))
            flags |= PMA_ALLOCATE_CONTIGUOUS;
        if (rnd(4) || !evict)
            flags |= PMA_ALLOCATE_PINNED;
        if (rnd(5) == 0)
            flags |= PMA_ALLOCATE_PERSISTENT;
        if (env_alloc(&s->sys, id, count, pageSize, flags, 0, a->pages) == NV_OK)
        {
            a->count = count;
            a->pageSize = pageSize;
            a->flags = flags;
        }
    }
    else if (r < 85 && a->count != 0)
    {
        env_free(&s->sys, a->pages, a->count, a->pageSize, 0);
        a->count = 0;
    }
    else if (r < 90 && a->count != 0 && !(a->flags & PMA_ALLOCATE_PINNED))
    {
        if (env_pin(&s->sys, a->pages, a->count, a->pageSize) == NV_OK)
            a->flags |= PMA_ALLOCATE_PINNED;
    }
    else if (scrubOnFree)
    {
        env_scrub_finish(&s->sys, (int)rnd(4));
        env_collect(&s->sys);
    }
}

/* Localize the blocks in mask of every region that has them */
static void
localize(PmaSys *s, NvU32 mask)
{
    NvU64 per = s->frames / s->regions, block = PMA_LOCALIZED_MEMORY_RESERVE_FRAMES, b0;
    NvU32 r, b;

    for (r = 0; r < s->regions; r++)
    {
        NvU64 base = s->baseFrame + r * s->stride;

        /* The first block starts at the first 64 MiB boundary of the region */
        b0 = (base + block - 1) / block * block;
        for (b = 0; b < 32; b++)
            if ((mask & (1u << b)) && b0 + (b + 1) * block <= base + per)
                env_localize(s, b0 + b * block);
    }
}

/* The same history for every system, made with the switches of the case */
static void
build(Sys *s, const char *name, const Config *c, NvU64 hist)
{
    unsigned step;

    memset(s->allocs, 0, sizeof(s->allocs));
    env_base_frame = c->baseFrame;
    env_create_regions(&s->sys, name, c->frames, c->scrubOnFree, c->regions);
    env_base_frame = 0;
    if (c->evict)
        env_register_eviction(&s->sys);
    s->sys.scrubImmediate = NV_FALSE;
    localize(&s->sys, c->localize);
    set_switches(&c->sw);
    rngState = hist;
    for (step = 0; step < c->steps; step++)
        history_step(s, c->evict, c->scrubOnFree);
    switches_off();
}

/* ---- Best fit, computed from the frames -------------------------------- */

typedef struct
{
    NvU64 start, end;     /* free run [start, end), region frames */
    NvU64 aligned;        /* its first page start */
} Run;

static NvU64
align_up_mod(NvU64 frame, NvU64 align, NvU64 mod)
{
    NvU64 y = mod;

    while (y < frame)
        y += align;
    return y;
}

/* Free for a request that is not localized: no bit in any plane, block not localized */
static NvBool
frame_free(PmaSys *s, NvU64 frame)
{
    return env_frame(s, frame) == 0 && !env_localized(s, frame);
}

/*
 * The free runs of region r in [from, end of region): frames with no bit set
 * in any map plane, as the scan of the free pages sees them.
 */
static unsigned
free_runs(PmaSys *s, NvU32 r, NvU64 from, NvU64 fa, NvU64 pad, Run *runs, unsigned max)
{
    NvU64 per = s->frames / s->regions, base = s->baseFrame + r * s->stride, f = from;
    unsigned n = 0;

    while (f < per)
    {
        NvU64 e;

        if (!frame_free(s, base + f))
        {
            f++;
            continue;
        }
        for (e = f; e < per && frame_free(s, base + e); e++)
            ;
        if (n < max)
        {
            runs[n].start = f;
            runs[n].end = e;
            runs[n].aligned = align_up_mod(f, fa, pad);
            n++;
        }
        f = e;
    }
    return n;
}

/* Region frame of the best contiguous start in region r, or -1 */
static long long
best_contig(PmaSys *s, NvU32 r, NvU64 from, NvU64 frames, NvU64 alignment)
{
    static Run runs[ENV_MAX_FRAMES];
    NvU64 addrBase = (s->baseFrame + r * s->stride) * FRAME;
    NvU64 pad = ((addrBase + alignment - 1) / alignment * alignment - addrBase) / FRAME;
    NvU64 fa = alignment / FRAME, bestLen = ~0ull;
    unsigned n = free_runs(s, r, from, fa, pad, runs, ENV_MAX_FRAMES), i;
    long long best = -1;

    for (i = 0; i < n; i++)
    {
        if (runs[i].aligned + frames <= runs[i].end && runs[i].end - runs[i].start < bestLen)
        {
            bestLen = runs[i].end - runs[i].start;
            best = (long long)runs[i].aligned;
        }
    }
    return best;
}

/*
 * The pages a discontiguous request of count pages takes by best fit in
 * region r, as address frames into out (sorted), or 0 with too few free
 * pages. The runs are ranked by the pages they hold, those of 64 pages and
 * more alike; all pages of the runs below the rank that completes the
 * count, and of that rank as many as still needed, lowest first, but of
 * the runs of 64 pages and more the shortest first.
 */
#define BUCKETS 64

static int
cmp_u64(const void *a, const void *b)
{
    NvU64 x = *(const NvU64 *)a, y = *(const NvU64 *)b;
    return x < y ? -1 : x > y;
}

static unsigned
best_discontig(PmaSys *s, NvU32 r, NvU64 from, NvU64 count, NvU64 fpp, NvU64 *out)
{
    static Run runs[ENV_MAX_FRAMES];
    NvU64 base = s->baseFrame + r * s->stride;
    unsigned n, i, limit, found = 0;
    NvU64 hist[BUCKETS + 1] = { 0 }, sum = 0, quota, p, fa = fpp;
    NvU64 pad = ((base * FRAME + fa * FRAME - 1) / (fa * FRAME) * (fa * FRAME) - base * FRAME) / FRAME;
    int big = -1;

    n = free_runs(s, r, from, fa, pad, runs, ENV_MAX_FRAMES);
    for (i = 0; i < n; i++)
    {
        NvU64 pages = runs[i].aligned < runs[i].end ?
                      (runs[i].end - runs[i].aligned) / fpp : 0;
        NvU64 b = pages < BUCKETS ? pages : BUCKETS;

        if (pages == 0)
            continue;
        hist[b] += pages;
        if (b == BUCKETS && (big < 0 ||
            runs[i].end - runs[i].start < runs[big].end - runs[big].start))
            big = (int)i;
    }
    for (limit = 1; limit <= BUCKETS; limit++)
    {
        if (sum + hist[limit] >= count)
            break;
        sum += hist[limit];
    }
    if (limit > BUCKETS)
        return 0;
    quota = count - sum;
    if (limit == BUCKETS)
        for (p = runs[big].aligned; quota && p + fpp <= runs[big].end; p += fpp, quota--)
            out[found++] = base + p;
    for (i = 0; i < n && found < count; i++)
    {
        NvU64 pages = runs[i].aligned < runs[i].end ?
                      (runs[i].end - runs[i].aligned) / fpp : 0;
        NvU64 b = pages < BUCKETS ? pages : BUCKETS;

        if (pages == 0 || b > limit || (int)i == big)
            continue;
        for (p = runs[i].aligned; p + fpp <= runs[i].end && found < count; p += fpp)
        {
            if (b == limit)
            {
                if (quota == 0)
                    break;
                quota--;
            }
            out[found++] = base + p;
        }
    }
    if (found != count)
        return 0;
    qsort(out, found, sizeof(*out), cmp_u64);
    return found;
}

/* ---- 1: twins -------------------------------------------------------------- */

static unsigned long probes, exact, bfContig, bfDiscontig, bfFallback, bfLate, heldChecked;


static void
probe(const Config *c, unsigned n, NvU64 hist, NvU64 pr)
{
    static Sys A, R;
    NvU64 pa[MAX_PAGES], pb[MAX_PAGES], pageSize, align = 0, alignment, bytes, fpp;
    NvU64 per = c->frames / c->regions;
    /* The regions lie 64 MiB apart: the same offset to 2 MiB, the same reserve */
    NvU64 resv = reserve_of(&c->sw, c->baseFrame, per);
    NvU64 ev0[8];
    NvU64 oracle[MAX_PAGES];
    long long bestStart[2] = { -1, -1 };
    NvLength count;
    NvU32 flags, rflags, r;
    NvBool contig, own, held, turned, bf;
    NV_STATUS sa, sr;
    PMA_ALLOCATION_OPTIONS dummy;
    unsigned nOracle = 0;
    NvU64 bfPlacedBefore;
    NvBool bfPlaced;
    char why[256];

    (void)dummy;
    build(&A, "on", c, hist);
    build(&R, "ref", c, hist);

    rngState = pr;
    contig = rnd(3) != 0;
    pageSize = rnd(6) == 0 ? _PMA_2MB : FRAME;
    /*
     * The reference range of a held request starts at a page boundary of the
     * region, pages at physical ones: off a 2 MiB start they differ for big
     * pages. The 12 GiB case covers big pages there with its own oracle.
     */
    if (c->baseFrame % FRAMES_2MB != 0)
        pageSize = FRAME;
    fpp = pageSize / FRAME;
    flags = contig ? PMA_ALLOCATE_CONTIGUOUS : 0;
    count = pageSize == _PMA_2MB ? 1 + rnd(2) : 1 + rnd(rnd(3) ? 6 : 40);
    if (contig && rnd(4) == 0)
        align = pageSize << rnd(3);
    if (rnd(5))
        flags |= PMA_ALLOCATE_PINNED;
    if (rnd(5) == 0)
        flags |= PMA_ALLOCATE_PERSISTENT;
    if (rnd(8) == 0)
        flags |= PMA_ALLOCATE_ALLOW_PARTIAL;
    if (rnd(8) == 0)
        flags |= PMA_ALLOCATE_REVERSE_ALLOC;
    if (rnd(10) == 0)
        flags |= PMA_ALLOCATE_TURN_BLACKLIST_OFF;
    if (rnd(3) == 0 || !c->evict)
        flags |= PMA_ALLOCATE_DONT_EVICT;
    if (c->evict && rnd(4) == 0)
        A.sys.evictFails = R.sys.evictFails = NV_TRUE;
    alignment = align > pageSize ? align : pageSize;
    bytes = (NvU64)count * pageSize;

    own = !!(flags & PMA_ALLOCATE_TURN_BLACKLIST_OFF);
    held = c->sw.reserveFrames != 0 && !own && bytes > c->sw.smallMax;
    turned = c->sw.fromTop && contig && bytes >= c->sw.threshold &&
             (flags & PMA_ALLOCATE_PINNED) &&
             !(flags & (PMA_ALLOCATE_PERSISTENT | PMA_ALLOCATE_ALLOW_PARTIAL |
                        PMA_ALLOCATE_REVERSE_ALLOC | PMA_ALLOCATE_TURN_BLACKLIST_OFF));
    bf = c->sw.bestFit && bytes < c->sw.threshold && !own && !turned &&
         !(flags & PMA_ALLOCATE_REVERSE_ALLOC);

    /* Best fit from the frames before the request */
    if (bf && contig)
        for (r = 0; r < c->regions; r++)
            bestStart[r] = best_contig(&R.sys, r, held ? resv : 0,
                                       count * fpp, alignment);
    if (bf && !contig && c->regions == 1)
        nOracle = best_discontig(&R.sys, 0, held ? resv : 0, count, fpp, oracle);

    bfPlacedBefore = env_best_fit_events[0];
    memcpy(ev0, env_reserve_events, sizeof(ev0));
    set_switches(&c->sw);
    sa = env_alloc(&A.sys, 1000, count, pageSize, flags, align, pa);
    switches_off();
    bfPlaced = env_best_fit_events[0] != bfPlacedBefore;

    rflags = flags | (turned ? PMA_ALLOCATE_REVERSE_ALLOC : 0);
    if (held && c->regions == 1)
    {
        /* The same scan as A's, spelled out: an address range above the reserve */
        PMA_ALLOCATION_OPTIONS opts = { 0 };
        NvLength i;
        NvU64 f;

        opts.flags = rflags | PMA_ALLOCATE_SPECIFY_ADDRESS_RANGE;
        if (align != 0)
        {
            opts.flags |= PMA_ALLOCATE_FORCE_ALIGNMENT;
            opts.alignment = align;
        }
        /*
         * A range starts and ends at page boundaries; pages start at them
         * anyway, so this looks at the same pages.
         */
        opts.physBegin = ((c->baseFrame + resv) * FRAME + pageSize - 1) / pageSize * pageSize;
        opts.physEnd = (c->baseFrame + per) * FRAME / pageSize * pageSize - 1;
        sr = env_alloc_opts(&R.sys, 1000, count, pageSize, &opts, pb);
        (void)i; (void)f;
    }
    else
    {
        sr = env_alloc(&R.sys, 1000, count, pageSize, rflags, align, pb);
    }

    probes++;
    if (held)
    {
        NvLength i;

        heldChecked++;
        for (i = 0; sa == NV_OK && i < A.sys.lastAllocated; i++)
            if ((pa[i] / FRAME - A.sys.baseFrame) % A.sys.stride < resv)
            {
                report(c, n, "a request held above the reserve got a page in it", NULL);
                break;
            }
    }

    /* pma_contig_fail counts each allocation once, in its class */
    if (c->sw.reserveFrames != 0)
    {
        NvU64 d[8];
        unsigned k;

        for (k = 0; k < 8; k++)
            d[k] = env_reserve_events[k] - ev0[k];
        if (own ? (d[4] != 1 || d[0] + d[1] + d[2] + d[3] != 0) :
            held ? (d[2] + d[3] != 1 || d[2] != (sa == NV_OK) || d[0] + d[1] != 0) :
                   (d[0] + d[1] != (sa == NV_OK) || d[2] + d[3] + d[4] != 0))
        {
            snprintf(why, sizeof(why), "small %llu overflow %llu held %llu held_fail %llu skip "
                     "%llu (held %d, own %d, status 0x%x)", (unsigned long long)d[0],
                     (unsigned long long)d[1], (unsigned long long)d[2], (unsigned long long)d[3],
                     (unsigned long long)d[4], held, own, sa);
            report(c, n, "the reserve counters do not match the request", why);
        }
    }

    if (c->regions == 1 || (!held && !turned))
    {
        if (sa != sr)
        {
            snprintf(why, sizeof(why), "0x%x, reference 0x%x (held %d, turned %d, best fit %d)",
                     sa, sr, held, turned, bf);
            report(c, n, "another status than the reference", why);
            goto out;
        }
    }
    if (sa != NV_OK)
    {
        if (c->regions == 1 && !env_same_state(&A.sys, &R.sys, why, sizeof(why)))
            report(c, n, "a failed request left another state than the reference", why);
        goto out;
    }

    if (bf && contig)
    {
        NvU32 ra = (NvU32)((pa[0] / FRAME - A.sys.baseFrame) / A.sys.stride);
        NvU64 fa = pa[0] / FRAME - A.sys.baseFrame - ra * A.sys.stride;

        if (bestStart[ra] >= 0)
        {
            bfContig++;
            if ((long long)fa != bestStart[ra])
            {
                snprintf(why, sizeof(why), "region %u frame %llu, best start %lld (%llu x %llu KiB, "
                         "alignment %llu KiB)", ra, (unsigned long long)fa, bestStart[ra],
                         (unsigned long long)count, (unsigned long long)(pageSize >> 10),
                         (unsigned long long)(alignment >> 10));
                report(c, n, "best fit did not take the smallest free run", why);
                if (getenv("PLACEMENT_TRACE") != NULL)
                {
                    NvU64 f;

                    for (f = (fa > 40 ? fa - 40 : 0); f < fa + 60 && f < per; f++)
                        fprintf(stderr, "%s%llu:%x", f % 16 ? " " : "\n  ", (unsigned long long)f,
                                env_frame(&R.sys, R.sys.baseFrame + ra * A.sys.stride + f));
                    fputc('\n', stderr);
                }
            }
            goto out;
        }
        /*
         * No free run before the request: placed over evictable pages as
         * the first fit, or by best fit after the wait for the scrubber
         * freed a run (then the frames seen here are out of date)
         */
        if (bfPlaced)
        {
            bfLate++;
            goto out;
        }
        bfFallback++;
    }
    else if (bf && !contig && c->regions == 1 && nOracle != 0)
    {
        NvU64 got[MAX_PAGES];
        NvLength i;

        bfDiscontig++;
        for (i = 0; i < A.sys.lastAllocated; i++)
            got[i] = pa[i] / FRAME;
        qsort(got, A.sys.lastAllocated, sizeof(*got), cmp_u64);
        if (A.sys.lastAllocated != nOracle)
            report(c, n, "best fit took another number of pages", NULL);
        else
            for (i = 0; i < nOracle; i++)
                if (got[i] != oracle[i])
                {
                    snprintf(why, sizeof(why), "page %llu at frame %llu, expected %llu",
                             (unsigned long long)i, (unsigned long long)got[i],
                             (unsigned long long)oracle[i]);
                    report(c, n, "best fit did not take the pages of the smallest runs", why);
                    break;
                }
        goto out;
    }
    else if (bf && bfPlaced)
    {
        /* Too few free pages before, enough after the wait for the scrubber */
        bfLate++;
        goto out;
    }
    else if (bf)
    {
        bfFallback++;
        if (c->regions != 1)
            goto out;
    }
    else if (c->regions != 1)
    {
        goto out;
    }

    exact++;
    if (pa[0] != pb[0] || A.sys.lastAllocated != R.sys.lastAllocated ||
        memcmp(pa, pb, A.sys.lastAllocated * sizeof(pa[0])) != 0)
    {
        snprintf(why, sizeof(why), "0x%llx, reference 0x%llx (held %d, turned %d, best fit %d)",
                 (unsigned long long)pa[0], (unsigned long long)pb[0], held, turned, bf);
        report(c, n, "other pages than the reference", why);
        if (getenv("PLACEMENT_TRACE") != NULL)
        {
            NvLength i;

            fprintf(stderr, "  %llu x %llu KiB flags 0x%x, got %llu/%llu:", (unsigned long long)count,
                    (unsigned long long)(pageSize >> 10), flags,
                    (unsigned long long)A.sys.lastAllocated, (unsigned long long)R.sys.lastAllocated);
            for (i = 0; i < A.sys.lastAllocated || i < R.sys.lastAllocated; i++)
                fprintf(stderr, " %llu/%llu", (unsigned long long)(pa[i] / FRAME),
                        (unsigned long long)(pb[i] / FRAME));
            fputc('\n', stderr);
            env_dump(&A.sys);
            env_dump(&R.sys);
        }
    }
    else if (!env_same_state(&A.sys, &R.sys, why, sizeof(why)))
        report(c, n, "another state than the reference", why);

out:
    if (getenv("PLACEMENT_TRACE") != NULL)
        fprintf(stderr, "seed %u probe %u: %llu x 0x%llx flags 0x%x held %d turned %d bf %d: "
                "%x/%x at 0x%llx/0x%llx\n", c->seed, n, (unsigned long long)count,
                (unsigned long long)pageSize, flags, held, turned, bf, sa, sr,
                (unsigned long long)pa[0], (unsigned long long)pb[0]);
    env_destroy(&A.sys);
    env_destroy(&R.sys);
}

static void
twins(unsigned seeds, unsigned nprobes)
{
    static const NvU64 thresholds[] = { 4 * FRAME, 8 * FRAME, _PMA_2MB };
    unsigned seed, v, n;

    for (seed = 1; seed <= seeds; seed++)
    {
        for (v = 0; v < 64; v++)
        {
            Config c;

            memset(&c, 0, sizeof(c));
            c.seed = seed;
            c.scrubOnFree = !!(v & 1);
            c.evict = !!(v & 2);
            c.regions = (v & 4) ? 2 : 1;
            c.frames = 1024;

            /* Eviction in two regions asserts upstream (see from-top) */
            if (c.regions == 2 && c.evict)
                continue;
            for (n = 0; n < nprobes; n++)
            {
                NvU64 base = 0x9e3779b97f4a7c15ull * (seed * 128 + v * 4 + 1) + n * 0x100000001b3ull;

                rngState = base;
                c.steps = 80 + rnd(640);
                /* Below one block of 64 MiB, one, two with some localized */
                c.frames = (v & 8) ? 1000 : (rnd(2) ? 1024 : 2048);
                c.localize = (c.frames == 2048 && rnd(2)) ? 1 + rnd(3) : 0;
                c.sw.threshold = thresholds[rnd(3)];
                c.sw.bestFit = (v & 16) || rnd(2);
                c.sw.fromTop = rnd(2);
                /* Below and above the cap, and the default of 96 MiB */
                c.sw.reserveFrames = (v & 32) ? (rnd(3) ? 4 + rnd(40) : (96 << 20) / FRAME) : 0;
                c.sw.smallMax = FRAME * (1 + rnd(2));
                c.baseFrame = 8 * rnd(4);
                if (!base_ok(c.baseFrame, c.frames / c.regions))
                    c.baseFrame = 0;
                probe(&c, n, base ^ 0x5555, base ^ 0xaaaa0000);
            }
        }
    }
    printf("twins: %lu probes, %lu compared with the reference, best fit %lu contiguous and "
           "%lu discontiguous checked, %lu fell back, %lu placed after the scrubber wait, "
           "%lu held above the reserve\n",
           probes, exact, bfContig, bfDiscontig, bfFallback, bfLate, heldChecked);
}

/* ---- 2: switches changed between operations --------------------------------- */

static unsigned long swOps, swFails, swChanges;

static void
switches_case(unsigned seed, NvBool scrubOnFree, NvBool evict)
{
    static Sys A, B;
    Switches sw = { 4 * FRAME, NV_FALSE, NV_FALSE, 0, FRAME };
    unsigned op, nops = 1200;
    char why[256];

    memset(A.allocs, 0, sizeof(A.allocs));
    memset(B.allocs, 0, sizeof(B.allocs));
    env_create_regions(&A.sys, "cache", 2048, scrubOnFree, 1);
    env_create_regions(&B.sys, "nocache", 2048, scrubOnFree, 1);
    if (evict)
    {
        env_register_eviction(&A.sys);
        env_register_eviction(&B.sys);
    }
    A.sys.scrubImmediate = B.sys.scrubImmediate = NV_FALSE;

    for (op = 0; op < nops; op++)
    {
        NvU64 st = 0x2545f4914f6cdd1dull * (seed * 1000 + op + 1) ^ (scrubOnFree * 7 + evict);
        NvU32 r;

        rngState = st;
        r = rnd(100);
        if (r < 12)
        {
            /* Change a switch, as writing the module parameter would */
            switch (rnd(6))
            {
            /* The cap of the region is 32 frames: changes below and above it */
            case 0: sw.reserveFrames = sw.reserveFrames ? 0 : 2 + rnd(60); break;
            case 1: sw.reserveFrames = sw.reserveFrames ? sw.reserveFrames / 2 : 0; break;
            case 2: sw.reserveFrames = rnd(4) ? 2 + rnd(60) : (96 << 20) / FRAME; break;
            case 3: sw.smallMax = FRAME * (1 + rnd(4)); break;
            case 4: sw.bestFit = !sw.bestFit; break;
            default:
                sw.fromTop = !sw.fromTop;
                sw.threshold = (NvU64)FRAME << (1 + rnd(5));
                break;
            }
            swChanges++;
            continue;
        }
        if (r < 45)
        {
            /* A contiguous request that may fail: the ones the cache remembers */
            NvU32 id = 1 + rnd(MAX_ALLOCS - 1);
            NvU64 pa[MAX_PAGES], pb[MAX_PAGES];
            NvLength count = 1 + rnd(rnd(2) ? 8 : 120);
            NvU32 flags = PMA_ALLOCATE_CONTIGUOUS | PMA_ALLOCATE_PINNED;
            NvU64 align = rnd(4) == 0 ? FRAME << rnd(4) : 0;
            NV_STATUS sa, sb;

            if (A.allocs[id].count != 0)
                continue;
            if (rnd(2) || !evict)
                flags |= PMA_ALLOCATE_DONT_EVICT;
            set_switches(&sw);
            sa = env_alloc(&A.sys, id, count, FRAME, flags, align, pa);
            B.sys.pPma->negCacheGen = B.sys.pPma->freeGeneration - 1;
            sb = env_alloc(&B.sys, id, count, FRAME, flags, align, pb);
            switches_off();
            swOps++;
            if (sa != sb || (sa == NV_OK && pa[0] != pb[0]))
            {
                fprintf(stderr, "FAIL switches seed %u op %u (scrub %d, evict %d): %llu frames "
                        "align %llu flags 0x%x: cache 0x%x at 0x%llx, no cache 0x%x at 0x%llx; "
                        "reserve %llu, small %llu KiB, best fit %d, from top %d, threshold "
                        "%llu KiB\n", seed, op, scrubOnFree, evict, (unsigned long long)count,
                        (unsigned long long)align, flags, sa, (unsigned long long)pa[0], sb,
                        (unsigned long long)pb[0], (unsigned long long)sw.reserveFrames,
                        (unsigned long long)(sw.smallMax >> 10), sw.bestFit, sw.fromTop,
                        (unsigned long long)(sw.threshold >> 10));
                if (++failures > 20)
                    exit(1);
                break;
            }
            if (sa == NV_OK)
            {
                A.allocs[id].count = B.allocs[id].count = count;
                A.allocs[id].pageSize = B.allocs[id].pageSize = FRAME;
                A.allocs[id].flags = B.allocs[id].flags = flags;
                memcpy(A.allocs[id].pages, pa, sizeof(pa));
                memcpy(B.allocs[id].pages, pb, sizeof(pb));
            }
            else
                swFails++;
        }
        else
        {
            /* The same history step in both systems */
            set_switches(&sw);
            rngState = st;
            history_step(&A, evict, scrubOnFree);
            rngState = st;
            B.sys.pPma->negCacheGen = B.sys.pPma->freeGeneration - 1;
            history_step(&B, evict, scrubOnFree);
            switches_off();
        }
        if (!env_same_state(&A.sys, &B.sys, why, sizeof(why)))
        {
            fprintf(stderr, "FAIL switches seed %u op %u: state differs: %s\n", seed, op, why);
            if (++failures > 20)
                exit(1);
            break;
        }
    }
    env_destroy(&A.sys);
    env_destroy(&B.sys);
}

/* ---- 3: best fit finds no free run and evicts --------------------------------- */

static void
evict_case(void)
{
    static Sys A, B;
    NvU64 pages[8], pa[4], pb[4];
    NvU32 i;
    NV_STATUS sa, sb;
    char why[256];

    env_create(&A.sys, "bestfit", 256, NV_FALSE);
    env_create(&B.sys, "firstfit", 256, NV_FALSE);
    env_register_eviction(&A.sys);
    env_register_eviction(&B.sys);
    for (i = 0; i < 32; i++)
    {
        if (env_alloc(&A.sys, 1 + i, 8, FRAME, PMA_ALLOCATE_CONTIGUOUS | PMA_ALLOCATE_DONT_EVICT,
                      0, pages) != NV_OK ||
            env_alloc(&B.sys, 1 + i, 8, FRAME, PMA_ALLOCATE_CONTIGUOUS | PMA_ALLOCATE_DONT_EVICT,
                      0, pages) != NV_OK)
        {
            fprintf(stderr, "FAIL eviction: could not fill the region\n");
            failures++;
            return;
        }
    }
    env_best_fit_below = 8 * FRAME;
    sa = env_alloc(&A.sys, 100, 2, FRAME, PMA_ALLOCATE_CONTIGUOUS | PMA_ALLOCATE_PINNED, 0, pa);
    env_best_fit_below = 0;
    sb = env_alloc(&B.sys, 100, 2, FRAME, PMA_ALLOCATE_CONTIGUOUS | PMA_ALLOCATE_PINNED, 0, pb);
    if (sb != NV_OK)
    {
        fprintf(stderr, "FAIL eviction: the first fit did not evict (0x%x)\n", sb);
        failures++;
    }
    else if (sa != NV_OK || pa[0] != pb[0])
    {
        fprintf(stderr, "FAIL eviction: best fit with no free run did not evict as the first "
                "fit (0x%x at 0x%llx, first fit at 0x%llx)\n", sa, (unsigned long long)pa[0],
                (unsigned long long)pb[0]);
        failures++;
    }
    else if (!env_same_state(&A.sys, &B.sys, why, sizeof(why)))
    {
        fprintf(stderr, "FAIL eviction: another state than the first fit: %s\n", why);
        failures++;
    }
    env_destroy(&A.sys);
    env_destroy(&B.sys);
}

/* ---- 4: regions too small for a reserve ---------------------------------------- */

/*
 * Below 64 frames the cap leaves no reserve: every request is placed as
 * with the reserve off, whatever it is set to, also in two regions.
 */
static void
tiny_case(unsigned seed, NvU32 regions)
{
    static Sys A, B;
    Switches on = { 4 * FRAME, NV_FALSE, NV_FALSE, (96 << 20) / FRAME, FRAME };
    unsigned op;
    char why[256];

    memset(A.allocs, 0, sizeof(A.allocs));
    memset(B.allocs, 0, sizeof(B.allocs));
    env_create_regions(&A.sys, "reserve", regions * 60, NV_FALSE, regions);
    env_create_regions(&B.sys, "off", regions * 60, NV_FALSE, regions);
    for (op = 0; op < 300; op++)
    {
        NvU64 st = 0x2545f4914f6cdd1dull * (seed * 1000 + op + 7) ^ regions;

        set_switches(&on);
        rngState = st;
        history_step(&A, NV_FALSE, NV_FALSE);
        switches_off();
        rngState = st;
        history_step(&B, NV_FALSE, NV_FALSE);
        if (!env_same_state(&A.sys, &B.sys, why, sizeof(why)))
        {
            fprintf(stderr, "FAIL tiny regions seed %u op %u (%u regions of 60 frames): a reserve "
                    "in a region without room for one: %s\n", seed, op, regions, why);
            failures++;
            break;
        }
    }
    env_destroy(&A.sys);
    env_destroy(&B.sys);
}

/* ---- 5: eviction into the reserve is counted ------------------------------------ */

/*
 * A discontiguous request held above the reserve that needs eviction: UVM
 * (modelled) evicts the lowest whole unpinned root chunk in the range PMA
 * names. With chunk 0 unpinned, it lies in the reserve: the pages land
 * there and reserve_evict_intrusion counts it once; with chunk 0 pinned
 * the pages come from above and nothing is counted.
 */
static unsigned long intrusions;

static void
intrusion_case(NvBool chunk0Pinned)
{
    static Sys S;
    Switches sw = { 4 * FRAME, NV_FALSE, NV_FALSE, 16, FRAME };
    NvU64 pages[MAX_PAGES], ev0[8];
    NvU32 id = 1;
    NvU64 f, c;
    NvLength i;
    NvBool inReserve = NV_FALSE;
    NV_STATUS st;

    env_create(&S.sys, "intrusion", 1024, NV_FALSE);
    env_register_eviction(&S.sys);
    S.sys.evictPagesModel = NV_TRUE;
    /* Root chunks 0, 1 and 2 unpinned (chunk 0 pinned if asked), the rest pinned */
    for (c = 0; c < 1024 / 32; c++)
    {
        NvU32 flags = PMA_ALLOCATE_CONTIGUOUS | PMA_ALLOCATE_DONT_EVICT;

        if (c > 2 || (c == 0 && chunk0Pinned))
            flags |= PMA_ALLOCATE_PINNED;
        if (env_alloc(&S.sys, id++, 32, FRAME, flags, 0, pages) != NV_OK || pages[0] != c * _PMA_2MB)
        {
            fprintf(stderr, "FAIL intrusion: could not lay out the chunks\n");
            failures++;
            env_destroy(&S.sys);
            return;
        }
    }
    memcpy(ev0, env_reserve_events, sizeof(ev0));
    set_switches(&sw);
    st = env_alloc(&S.sys, 500, 32, FRAME, PMA_ALLOCATE_PINNED, 0, pages);
    switches_off();
    if (st != NV_OK)
    {
        fprintf(stderr, "FAIL intrusion (chunk 0 %s): the eviction failed (0x%x)\n",
                chunk0Pinned ? "pinned" : "unpinned", st);
        failures++;
        env_destroy(&S.sys);
        return;
    }
    for (i = 0; i < S.sys.lastAllocated; i++)
        if (pages[i] / FRAME < 16)
            inReserve = NV_TRUE;
    f = env_reserve_events[5] - ev0[5];
    intrusions += f;
    if (inReserve != !chunk0Pinned || f != (NvU64)inReserve || env_reserve_events[2] - ev0[2] != 1)
    {
        fprintf(stderr, "FAIL intrusion (chunk 0 %s): pages in the reserve %d, "
                "reserve_evict_intrusion +%llu, reserve_held +%llu\n",
                chunk0Pinned ? "pinned" : "unpinned", inReserve, (unsigned long long)f,
                (unsigned long long)(env_reserve_events[2] - ev0[2]));
        failures++;
    }
    env_destroy(&S.sys);
}

/* ---- 6: a card of 12 GiB with localized blocks ----------------------------------- */

/*
 * One region the size of a 12 GiB card, starting 24 frames after a 64 MiB
 * boundary, so that the localizable blocks start in the middle of a word of
 * the map. Some blocks are localized, among them the first one and two
 * neighbours. After a history of allocations and frees, small requests by
 * best fit, with the reserve of 96 MiB and without, are checked against
 * the smallest free run outside the localized blocks and are freed again.
 */
#define BIG_FRAMES ENV_MAX_FRAMES
#define BIG_ALLOCS 4000

static unsigned long bigContig, bigDiscontig, bigLocalized;

/* Allocate frames [first, first + n) of S, pinned, or fail the test */
static NvBool
take_frames(PmaSys *s, NvU32 id, NvU64 first, NvU64 n)
{
    PMA_ALLOCATION_OPTIONS opts = { 0 };
    static NvU64 pages[ENV_MAX_FRAMES];

    opts.flags = PMA_ALLOCATE_CONTIGUOUS | PMA_ALLOCATE_PINNED | PMA_ALLOCATE_DONT_EVICT |
                 PMA_ALLOCATE_SPECIFY_ADDRESS_RANGE;
    opts.physBegin = first * FRAME;
    opts.physEnd = (first + n) * FRAME - 1;
    if (env_alloc_opts(s, id, n, FRAME, &opts, pages) != NV_OK || pages[0] != first * FRAME)
    {
        fprintf(stderr, "FAIL: could not take frames %llu..%llu\n",
                (unsigned long long)first, (unsigned long long)(first + n - 1));
        failures++;
        return NV_FALSE;
    }
    return NV_TRUE;
}

static void
big_case(void)
{
    static Sys S;
    static NvU64 base[BIG_ALLOCS], oracle[MAX_PAGES];
    static NvLength cnt[BIG_ALLOCS];
    static const NvU32 blocks[] = { 0, 3, 4, 17, 150, 190 };
    Switches sw = { _PMA_2MB, NV_TRUE, NV_FALSE, 0, FRAME };
    NvU64 pages[MAX_PAGES], block = PMA_LOCALIZED_MEMORY_RESERVE_FRAMES, b0;
    unsigned i, probe;
    char why[256];

    env_base_frame = 24;
    env_create(&S.sys, "12gib", BIG_FRAMES, NV_FALSE);
    env_base_frame = 0;
    b0 = (S.sys.baseFrame + block - 1) / block * block;
    for (i = 0; i < sizeof(blocks) / sizeof(blocks[0]); i++)
        env_localize(&S.sys, b0 + blocks[i] * block);
    /*
     * Around each localized block: 59 frames taken, then a hole of 5 frames
     * right at the block (held by allocation 20000 + 2 i until the history
     * is done), and the same after it. A best fit that counts the block as
     * free sees the hole as part of a long run and skips it.
     */
    for (i = 0; i < sizeof(blocks) / sizeof(blocks[0]); i++)
    {
        NvU64 B = b0 + blocks[i] * block, E = B + block;

        if (i > 0 && blocks[i - 1] + 1 == blocks[i])
            continue;
        take_frames(&S.sys, 30000 + 2 * i, B - 64, 59);
        take_frames(&S.sys, 20000 + 2 * i, B - 5, 5);
        if (i + 1 < sizeof(blocks) / sizeof(blocks[0]) && blocks[i] + 1 == blocks[i + 1])
            E += block;
        if (E + 64 <= S.sys.baseFrame + BIG_FRAMES)
        {
            take_frames(&S.sys, 20001 + 2 * i, E, 5);
            take_frames(&S.sys, 30001 + 2 * i, E + 5, 59);
        }
    }

    rngState = 0x1234567887654321ull;
    for (i = 0; i < BIG_ALLOCS; i++)
    {
        cnt[i] = 1 + rnd(rnd(4) ? 16 : 96);
        if (env_alloc(&S.sys, 1 + i, cnt[i], FRAME, PMA_ALLOCATE_CONTIGUOUS | PMA_ALLOCATE_PINNED |
                      PMA_ALLOCATE_DONT_EVICT, rnd(4) ? 0 : FRAME << rnd(5), pages) != NV_OK)
            cnt[i] = 0;
        else
            base[i] = pages[0];
    }
    for (i = 0; i < BIG_ALLOCS; i++)
    {
        if (cnt[i] != 0 && rnd(5) < 3)
        {
            NvLength k;

            for (k = 0; k < cnt[i]; k++)
                pages[k] = base[i] + k * FRAME;
            env_free(&S.sys, pages, cnt[i], FRAME, 0);
            cnt[i] = 0;
        }
    }

    /* Open the holes at the blocks */
    for (i = 0; i < 2 * sizeof(blocks) / sizeof(blocks[0]); i++)
    {
        NvU64 B = b0 + blocks[i / 2] * block, first = (i & 1) ? B + block : B - 5;
        NvU64 p[5];
        NvLength k;

        if (first >= S.sys.baseFrame + BIG_FRAMES || S.sys.owner[first] != 20000 + i)
            continue;
        for (k = 0; k < 5; k++)
            p[k] = (first + k) * FRAME;
        env_free(&S.sys, p, 5, FRAME, 0);
    }

    for (probe = 0; probe < 160; probe++)
    {
        NvBool contig = rnd(3) != 0, held;
        NvU64 pageSize = rnd(6) == 0 ? _PMA_2MB : FRAME, fpp = pageSize / FRAME;
        NvLength count = pageSize == _PMA_2MB ? 1 : (contig && rnd(2)) ? 5 : 1 + rnd(contig ? 24 : 30);
        NvU64 align = (contig && rnd(3) == 0) ? pageSize << rnd(4) : 0;
        NvU64 alignment = align > pageSize ? align : pageSize, from;
        long long best = -1;
        unsigned nOracle = 0;
        NvLength k;
        NV_STATUS st;

        sw.reserveFrames = (probe & 1) ? (96 << 20) / FRAME : 0;
        held = sw.reserveFrames != 0 && count * pageSize > sw.smallMax;
        from = held ? reserve_of(&sw, S.sys.baseFrame, BIG_FRAMES) : 0;
        if (count * pageSize >= sw.threshold)
            continue;
        if (contig)
            best = best_contig(&S.sys, 0, from, count * fpp, alignment);
        else
            nOracle = best_discontig(&S.sys, 0, from, count, fpp, oracle);

        set_switches(&sw);
        st = env_alloc(&S.sys, 9000, count, pageSize,
                       (contig ? PMA_ALLOCATE_CONTIGUOUS : 0) | PMA_ALLOCATE_PINNED |
                       PMA_ALLOCATE_DONT_EVICT, align, pages);
        switches_off();

        if (st != NV_OK)
        {
            if (contig ? best >= 0 : nOracle != 0)
            {
                fprintf(stderr, "FAIL 12 GiB probe %u: failed (0x%x) with a free run outside the "
                        "localized blocks\n", probe, st);
                failures++;
            }
            continue;
        }
        for (k = 0; k < S.sys.lastAllocated; k++)
            if (env_localized(&S.sys, pages[k] / FRAME) ||
                env_localized(&S.sys, pages[k] / FRAME + fpp - 1))
            {
                fprintf(stderr, "FAIL 12 GiB probe %u: page at frame %llu in a localized block\n",
                        probe, (unsigned long long)(pages[k] / FRAME));
                failures++;
                break;
            }
        if (contig)
        {
            bigContig++;
            if ((long long)(pages[0] / FRAME - S.sys.baseFrame) != best)
            {
                fprintf(stderr, "FAIL 12 GiB probe %u: %llu x %llu KiB alignment %llu KiB at "
                        "region frame %llu, best start %lld\n", probe, (unsigned long long)count,
                        (unsigned long long)(pageSize >> 10), (unsigned long long)(alignment >> 10),
                        (unsigned long long)(pages[0] / FRAME - S.sys.baseFrame), best);
                failures++;
            }
            for (k = 0; k < S.sys.lastAllocated; k++)
                if (env_localized(&S.sys, pages[k] / FRAME - 1) ||
                    env_localized(&S.sys, pages[k] / FRAME + fpp))
                    bigLocalized++;
        }
        else if (nOracle != 0)
        {
            NvU64 got[MAX_PAGES];

            bigDiscontig++;
            for (k = 0; k < S.sys.lastAllocated; k++)
                got[k] = pages[k] / FRAME;
            qsort(got, S.sys.lastAllocated, sizeof(*got), cmp_u64);
            for (k = 0; k < nOracle; k++)
                if (got[k] != oracle[k])
                {
                    fprintf(stderr, "FAIL 12 GiB probe %u: page %llu at frame %llu, expected "
                            "%llu\n", probe, (unsigned long long)k, (unsigned long long)got[k],
                            (unsigned long long)oracle[k]);
                    failures++;
                    break;
                }
        }
        env_free(&S.sys, pages, S.sys.lastAllocated, pageSize, 0);
    }
    (void)why;
    env_destroy(&S.sys);
}

/*
 * Localized blocks at word boundaries of the map: one region of 320 MiB
 * starting 24 frames after a 64 MiB boundary has four whole blocks, whose
 * boundaries lie in the middle of a word. Blocks 0 and 1 (neighbours) and 3
 * (after block 2, which is not localized) are localized, everything outside
 * them is taken. Every request that is not localized must fail then, with
 * best fit as without; a best fit that sees any frame of those blocks as
 * free places pages there.
 */
static void
localized_edges_case(void)
{
    static Sys S;
    Switches sw = { _PMA_2MB, NV_TRUE, NV_FALSE, 0, FRAME };
    NvU64 block = PMA_LOCALIZED_MEMORY_RESERVE_FRAMES, pages[MAX_PAGES];
    unsigned i;

    env_base_frame = 24;
    env_create(&S.sys, "edges", 5 * block, NV_FALSE);
    env_base_frame = 0;
    env_localize(&S.sys, block);
    env_localize(&S.sys, 2 * block);
    env_localize(&S.sys, 4 * block);
    take_frames(&S.sys, 40000, 24, block - 24);
    take_frames(&S.sys, 40001, 3 * block, block);
    take_frames(&S.sys, 40002, 5 * block, 24);

    for (i = 0; i < 64; i++)
    {
        NvBool contig = i & 1;
        NvLength count = 1 + (i >> 1) % 24;
        NV_STATUS st;

        set_switches(&sw);
        st = env_alloc(&S.sys, 9000, count, FRAME,
                       (contig ? PMA_ALLOCATE_CONTIGUOUS : 0) | PMA_ALLOCATE_PINNED |
                       PMA_ALLOCATE_DONT_EVICT, 0, pages);
        switches_off();
        if (st == NV_OK)
        {
            fprintf(stderr, "FAIL edges: %llu frames (contiguous %d) placed at frame %llu in a "
                    "localized block\n", (unsigned long long)count, contig,
                    (unsigned long long)(pages[0] / FRAME));
            failures++;
            env_free(&S.sys, pages, S.sys.lastAllocated, FRAME, 0);
        }
    }
    env_destroy(&S.sys);
}

/*
 * The reserve is hard: 2048 frames (reserve 32), all taken but frames 10
 * and 11 in the reserve. A held request of 128 KiB (two frames, above the
 * small limit of 64 KiB) is refused, though the two frames would fit it;
 * a small request of 64 KiB takes frame 10.
 */
static void
hard_reserve_case(void)
{
    static Sys S;
    Switches sw = { _PMA_2MB, NV_FALSE, NV_FALSE, 32, FRAME };
    NvU64 pages[MAX_PAGES];
    NvU32 flags = PMA_ALLOCATE_CONTIGUOUS | PMA_ALLOCATE_PINNED | PMA_ALLOCATE_DONT_EVICT;
    NV_STATUS st;
    int pass;

    env_create(&S.sys, "hard", 2048, NV_FALSE);
    take_frames(&S.sys, 44000, 0, 10);
    take_frames(&S.sys, 44001, 12, 2048 - 12);
    /* Twice: the second time the negative cache may answer, with the same result */
    for (pass = 0; pass < 2; pass++)
    {
        set_switches(&sw);
        st = env_alloc(&S.sys, 9000, 2, FRAME, flags, 0, pages);
        switches_off();
        if (st == NV_OK)
        {
            fprintf(stderr, "FAIL hard reserve (pass %d): held request of 128 KiB placed at frame "
                    "%llu\n", pass, (unsigned long long)(pages[0] / FRAME));
            failures++;
            env_free(&S.sys, pages, 2, FRAME, 0);
        }
    }
    set_switches(&sw);
    st = env_alloc(&S.sys, 9001, 1, FRAME, flags, 0, pages);
    switches_off();
    if (st != NV_OK || pages[0] != 10 * FRAME)
    {
        fprintf(stderr, "FAIL hard reserve: small request 0x%x at frame %llu, expected 10\n", st,
                st == NV_OK ? (unsigned long long)(pages[0] / FRAME) : 0ull);
        failures++;
    }
    env_destroy(&S.sys);
}

/*
 * Where the reserve ends: on an empty system, a held request of two frames
 * lands at the first frame above the reserve, in each region. Regions of
 * 4096, 2048, 256 (cap 4, no boundary within reach) and 60 frames (cap 0),
 * one or two, starting at 0, 0.5, 1 or 1.5 MiB, reserves of 0 to 40 frames
 * and the default of 96 MiB: rounded up, down and not at all.
 */
static unsigned long roundChecked;

static void
reserve_end_case(void)
{
    /* cap 64 (up to 2 MiB from any start), 32 (down at some starts), 24 (up
     * to exactly the cap from 0.5 MiB), 4, 0 */
    static const NvU64 sizes[] = { 4096, 2048, 1536, 256, 60 };
    static const NvU64 reserves[] = { 0, 1, 4, 7, 8, 9, 24, 31, 32, 33, 40, (96 << 20) / FRAME };
    static Sys S;
    NvU64 pages[MAX_PAGES];
    NvU32 flags = PMA_ALLOCATE_CONTIGUOUS | PMA_ALLOCATE_PINNED | PMA_ALLOCATE_DONT_EVICT;
    unsigned z, b, k, regions;

    for (z = 0; z < sizeof(sizes) / sizeof(sizes[0]); z++)
        for (regions = 1; regions <= 2; regions++)
            for (b = 0; b < 4; b++)
                for (k = 0; k < sizeof(reserves) / sizeof(reserves[0]); k++)
                {
                    Switches sw = { _PMA_2MB, NV_FALSE, NV_FALSE, reserves[k], FRAME };
                    NvU64 resv = reserve_of(&sw, 8 * b, sizes[z]);
                    NvU32 r;

                    if (!base_ok(8 * b, sizes[z]))
                        continue;
                    env_base_frame = 8 * b;
                    env_create_regions(&S.sys, "reserve-end", sizes[z] * regions, NV_FALSE, regions);
                    env_base_frame = 0;
                    for (r = 0; r < regions; r++)
                    {
                        NvU64 want = S.sys.baseFrame + r * S.sys.stride + resv;
                        NV_STATUS st;

                        /* The first region is full by now: the second one takes it */
                        set_switches(&sw);
                        st = env_alloc(&S.sys, 9000 + r, 2, FRAME, flags, 0, pages);
                        switches_off();
                        roundChecked++;
                        if (st != NV_OK || pages[0] != want * FRAME)
                        {
                            fprintf(stderr, "FAIL reserve end: region %u of %u x %llu frames at "
                                    "frame %llu, reserve %llu: 0x%x at region frame %lld, "
                                    "expected %llu\n", r, regions, (unsigned long long)sizes[z],
                                    (unsigned long long)(8 * b), (unsigned long long)reserves[k],
                                    st, st == NV_OK ? (long long)(pages[0] / FRAME - S.sys.baseFrame -
                                                                  r * S.sys.stride) : -1ll,
                                    (unsigned long long)resv);
                            failures++;
                            break;
                        }
                        /* Fill the region so that the next request goes to the next one */
                        if (r + 1 < regions)
                        {
                            NvU64 base = S.sys.baseFrame + r * S.sys.stride;

                            if (resv > 0)
                                take_frames(&S.sys, 43000, base, resv);
                            if (resv + 2 < sizes[z])
                                take_frames(&S.sys, 43001, want + 2, sizes[z] - resv - 2);
                        }
                    }
                    env_destroy(&S.sys);
                }
}

/*
 * The negative cache when the reserve shrinks: 4096 frames (cap 64) from
 * 1.5 MiB, all taken but region frames 8..27. A held request of 20 frames
 * fails above a reserve of 32 frames (40 once its end is rounded to 2 MiB)
 * and is remembered with that start; with a reserve of 4 frames (8 once
 * rounded) it fits at region frame 8 and must not be refused from the cache.
 */
static void
neg_cache_shrink_case(void)
{
    static Sys S;
    Switches sw = { _PMA_2MB, NV_FALSE, NV_FALSE, 32, FRAME };
    NvU64 pages[MAX_PAGES];
    NvU32 flags = PMA_ALLOCATE_CONTIGUOUS | PMA_ALLOCATE_PINNED | PMA_ALLOCATE_DONT_EVICT;
    NV_STATUS st;

    env_base_frame = 24;
    env_create(&S.sys, "shrink", 4096, NV_FALSE);
    env_base_frame = 0;
    take_frames(&S.sys, 41000, 24, 8);
    take_frames(&S.sys, 41001, 24 + 28, 4096 - 28);

    set_switches(&sw);
    st = env_alloc(&S.sys, 9000, 20, FRAME, flags, 0, pages);
    if (st == NV_OK)
    {
        fprintf(stderr, "FAIL shrink: 20 frames placed at frame %llu above a reserve of 32\n",
                (unsigned long long)(pages[0] / FRAME));
        failures++;
    }
    sw.reserveFrames = 4;
    set_switches(&sw);
    st = env_alloc(&S.sys, 9001, 20, FRAME, flags, 0, pages);
    switches_off();
    if (st != NV_OK || pages[0] != (24 + 8) * FRAME)
    {
        fprintf(stderr, "FAIL shrink: 20 frames above a reserve of 4: 0x%x at frame %llu, "
                "expected region frame 8\n", st,
                st == NV_OK ? (unsigned long long)(pages[0] / FRAME - 24) : 0ull);
        failures++;
    }
    env_destroy(&S.sys);
}

/*
 * frag_fail for held requests with a free reserve: 2048 frames (cap 32).
 * Case A: the reserve free, above it four free runs of 10 frames; a held
 * request of 20 frames fails for fragmentation above the reserve, so
 * frag_fail counts it, although the free reserve holds a run of 32. Case B:
 * only the reserve free; there is not enough free memory above it for the
 * request, so it is no frag_fail. A small request of 20 frames, not held,
 * fits in the reserve in both cases.
 */
static void
frag_fail_case(NvBool scattered)
{
    static Sys S;
    Switches sw = { _PMA_2MB, NV_FALSE, NV_FALSE, 32, FRAME };
    NvU64 pages[MAX_PAGES];
    NvU32 flags = PMA_ALLOCATE_CONTIGUOUS | PMA_ALLOCATE_PINNED | PMA_ALLOCATE_DONT_EVICT;
    unsigned long frag0;
    NV_STATUS st;
    unsigned i;

    env_create(&S.sys, "fragfail", 2048, NV_FALSE);
    if (scattered)
    {
        /* frames 32..2047 taken but 100..109, 200..209, 300..309, 400..409 */
        take_frames(&S.sys, 42000, 32, 68);
        for (i = 1; i < 4; i++)
            take_frames(&S.sys, 42000 + i, i * 100 + 10, 90);
        take_frames(&S.sys, 42004, 410, 2048 - 410);
    }
    else
        take_frames(&S.sys, 42000, 32, 2048 - 32);

    frag0 = S.sys.cfFragFail;
    set_switches(&sw);
    st = env_alloc(&S.sys, 9000, 20, FRAME, flags, 0, pages);
    switches_off();
    if (st == NV_OK)
    {
        fprintf(stderr, "FAIL frag_fail %d: held request placed at frame %llu\n", scattered,
                (unsigned long long)(pages[0] / FRAME));
        failures++;
    }
    else if (S.sys.cfFragFail - frag0 != (unsigned long)scattered)
    {
        fprintf(stderr, "FAIL frag_fail %d: counted %lu for a held request of 20 frames "
                "(largest free %llu frames, free %llu frames reported)\n", scattered,
                S.sys.cfFragFail - frag0, (unsigned long long)(S.sys.cfLargestFree / FRAME),
                (unsigned long long)(S.sys.cfFreeBytes / FRAME));
        failures++;
    }

    /* Not held: fits in the reserve */
    sw.smallMax = 20 * FRAME;
    set_switches(&sw);
    st = env_alloc(&S.sys, 9001, 20, FRAME, flags, 0, pages);
    switches_off();
    if (st != NV_OK || pages[0] != 0)
    {
        fprintf(stderr, "FAIL frag_fail %d: small request 0x%x at frame %llu, expected 0\n",
                scattered, st, st == NV_OK ? (unsigned long long)(pages[0] / FRAME) : 0ull);
        failures++;
    }
    env_destroy(&S.sys);
}

/* ---- 7: digest with every switch off ----------------------------------------- */

static int
digest(void)
{
    static Sys S;
    NvU64 h = 1469598103934665603ull;
    unsigned seed, step, v;

    switches_off();
    for (seed = 1; seed <= 64; seed++)
    {
        for (v = 0; v < 4; v++)
        {
            memset(S.allocs, 0, sizeof(S.allocs));
            env_create_regions(&S.sys, "digest", 250, v & 1, 1);
            if (v & 2)
                env_register_eviction(&S.sys);
            S.sys.scrubImmediate = NV_FALSE;
            for (step = 0; step < 300; step++)
            {
                NvU64 pages[MAX_PAGES];
                NvLength count, i;
                NvU32 flags;
                NV_STATUS st;

                rngState = 0x9e3779b97f4a7c15ull * (seed * 8 + v + 1) + step * 0x100000001b3ull;
                if (rnd(3))
                {
                    history_step(&S, v & 2, v & 1);
                    continue;
                }
                count = 1 + rnd(24);
                flags = (rnd(3) ? PMA_ALLOCATE_CONTIGUOUS : 0) | PMA_ALLOCATE_PINNED |
                        ((v & 2) && rnd(2) ? 0 : PMA_ALLOCATE_DONT_EVICT) |
                        (rnd(6) == 0 ? PMA_ALLOCATE_REVERSE_ALLOC : 0);
                st = env_alloc(&S.sys, 2000, count, FRAME, flags, 0, pages);
                h = (h ^ st) * 1099511628211ull;
                if (st == NV_OK)
                {
                    for (i = 0; i < S.sys.lastAllocated; i++)
                        h = (h ^ pages[i]) * 1099511628211ull;
                    env_free(&S.sys, pages, S.sys.lastAllocated, FRAME, 0);
                }
            }
            for (step = 0; step < S.sys.frames; step++)
                h = (h ^ env_frame(&S.sys, step)) * 1099511628211ull;
            env_destroy(&S.sys);
        }
    }
    printf("digest %016llx\n", (unsigned long long)h);
    return 0;
}

int
main(int argc, char **argv)
{
    unsigned seeds, nprobes, seed;

    if (argc > 1 && strcmp(argv[1], "digest") == 0)
        return digest();
    seeds = argc > 1 ? (unsigned)atoi(argv[1]) : 6;
    nprobes = argc > 2 ? (unsigned)atoi(argv[2]) : 8;

    twins(seeds, nprobes);
    evict_case();
    big_case();
    localized_edges_case();
    reserve_end_case();
    hard_reserve_case();
    printf("reserve end: %lu regions checked\n", roundChecked);
    neg_cache_shrink_case();
    frag_fail_case(NV_FALSE);
    frag_fail_case(NV_TRUE);
    printf("12 GiB: best fit %lu contiguous, %lu discontiguous checked, %lu next to a "
           "localized block\n", bigContig, bigDiscontig, bigLocalized);
    intrusion_case(NV_FALSE);
    intrusion_case(NV_TRUE);
    for (seed = 1; seed <= seeds * 4; seed++)
    {
        tiny_case(seed, 1);
        tiny_case(seed, 2);
    }
    for (seed = 1; seed <= seeds * 8; seed++)
    {
        switches_case(seed, NV_FALSE, NV_FALSE);
        switches_case(seed, NV_TRUE, NV_FALSE);
        switches_case(seed, NV_FALSE, NV_TRUE);
        switches_case(seed, NV_TRUE, NV_TRUE);
    }
    printf("eviction into the reserve counted %lu time(s)\n", intrusions);
    printf("switches: %lu requests, %lu failed, %lu switch changes; best fit placed %llu, "
           "fell back %llu, skipped %llu; reserve events %llu %llu %llu %llu %llu\n",
           swOps, swFails, swChanges,
           (unsigned long long)env_best_fit_events[0], (unsigned long long)env_best_fit_events[1],
           (unsigned long long)env_best_fit_events[2],
           (unsigned long long)env_reserve_events[0], (unsigned long long)env_reserve_events[1],
           (unsigned long long)env_reserve_events[2], (unsigned long long)env_reserve_events[3],
           (unsigned long long)env_reserve_events[4]);
    if (failures)
    {
        fprintf(stderr, "%lu failure(s)\n", failures);
        return 1;
    }
    return 0;
}
