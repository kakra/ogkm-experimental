/*
 * Which contiguous allocations nv_pma_large_from_top places from the top,
 * and that the switch changes nothing else.
 *
 * "nvidia: optionally place large contiguous allocations from the top"
 * turns the scan of large pinned contiguous allocations that leave their
 * placement to PMA. PreserveVideoMemoryAllocations sets bForcePersistence
 * for every allocation on systems with suspend notifiers; only the
 * persistence an allocation asks for (PMA_ALLOCATE_PERSISTENT) keeps it at
 * the bottom.
 *
 * Three systems get the same random history (allocations of every kind,
 * pinned and unpinned, persistent or not, frees, pins, scrub work), with
 * and without bForcePersistence, scrub on free and eviction, in one region
 * or, without eviction, in two. Then one contiguous request of random size, alignment and flags
 * goes to each: to A with the switch on, to B with it off, and to C with
 * it off but PMA_ALLOCATE_REVERSE_ALLOC set. Checks:
 *
 *  - A and B return the same status: the switch never turns a success
 *    into a failure or back;
 *  - a request the switch must leave alone gets the same pages in A as in
 *    B and leaves the same state;
 *  - a request the switch must turn gets the same pages in A as in C and
 *    leaves the same state (one region; with two, pmaSelector() orders the
 *    regions by address for REVERSE_ALLOC but not for the switch, so A only
 *    has to land in B's region, at or above B's pages);
 *  - a request that fails leaves the same state in A as in B: when the
 *    search from the top finds nothing, the result is the same as with
 *    the switch off.
 *
 * usage: from-top [seeds [probes]]   (exit 0 = all checks pass)
 *
 * SPDX-License-Identifier: MIT
 */
//@ covers "nvidia: optionally place large contiguous allocations from the top"
//@ requires src/nvidia/src/kernel/gpu/mem_mgr/phys_mem_allocator/phys_mem_allocator.c "os_pma_from_top("
//@ unit src/nvidia/src/kernel/gpu/mem_mgr/phys_mem_allocator/phys_mem_allocator.c
//@ unit src/nvidia/src/kernel/gpu/mem_mgr/phys_mem_allocator/phys_mem_allocator_util.c
//@ unit src/nvidia/src/kernel/gpu/mem_mgr/phys_mem_allocator/regmap.c
//@ local pma/env.c
//@ mutant persistence-forced src/nvidia/src/kernel/gpu/mem_mgr/phys_mem_allocator/phys_mem_allocator.c "        else if (flags & PMA_ALLOCATE_PERSISTENT)" "        else if (persistFlag)"
//@ mutant unpinned-turned src/nvidia/src/kernel/gpu/mem_mgr/phys_mem_allocator/phys_mem_allocator.c "        if (!pinFlag)\n            skip = NV_PMA_FROM_TOP_SKIP_UNPINNED;" "        if (0)\n            skip = NV_PMA_FROM_TOP_SKIP_UNPINNED;"
//@ mutant persistent-turned src/nvidia/src/kernel/gpu/mem_mgr/phys_mem_allocator/phys_mem_allocator.c "        else if (flags & PMA_ALLOCATE_PERSISTENT)" "        else if (0)"
//@ mutant partial-turned src/nvidia/src/kernel/gpu/mem_mgr/phys_mem_allocator/phys_mem_allocator.c "        else if (partialFlag)" "        else if (0)"
//@ mutant blacklist-off-turned src/nvidia/src/kernel/gpu/mem_mgr/phys_mem_allocator/phys_mem_allocator.c "reverseFlag || rangeFlag || localizedFlag || blacklistOffFlag ||" "reverseFlag || rangeFlag || localizedFlag ||"
//@ mutant skip-ignored src/nvidia/src/kernel/gpu/mem_mgr/phys_mem_allocator/phys_mem_allocator.c "        if (skip == NV_PMA_FROM_TOP_SKIP_COUNT)" "        if (1)"
//@ mutant not-turned src/nvidia/src/kernel/gpu/mem_mgr/phys_mem_allocator/phys_mem_allocator.c "            reverseFlag = NV_TRUE;\n            pTrace->from_top = NV_TRUE;" "            pTrace->from_top = NV_TRUE;"
//@ mutant top-scan-misses-bottom src/nvidia/src/kernel/gpu/mem_mgr/phys_mem_allocator/regmap.c "_scanContiguousSearchLoopReverse(pRegmap, numFrames, localStart, localEnd,\n                                                      frameAlignment, frameAlignmentPadding, NV_FALSE);" "_scanContiguousSearchLoopReverse(pRegmap, numFrames, localStart + 1, localEnd,\n                                                      frameAlignment, frameAlignmentPadding, NV_FALSE);"
//@ mutant top-scan-never-evicts src/nvidia/src/kernel/gpu/mem_mgr/phys_mem_allocator/regmap.c "        frameFound = _scanContiguousSearchLoopReverse(pRegmap, numFrames, localStart, localEnd,\n                                                      frameAlignment, frameAlignmentPadding, NV_TRUE);" "        frameFound = -1;"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "env.h"

#define NFRAMES     256
#define MAX_ALLOCS  96
#define MAX_PAGES   64

static unsigned long failures;
static unsigned long probes, eligible, turned, fellBack, left;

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
    NvU64   pages[MAX_PAGES];
    NvLength count;
    NvU64   pageSize;
    NvU32   flags;
} Alloc;

typedef struct
{
    PmaSys  sys;
    Alloc   allocs[MAX_ALLOCS];
} Sys;

typedef struct
{
    unsigned seed;
    NvBool   force, scrubOnFree, evict;
    NvU32    regions;
    unsigned steps;
} Config;

/* The same history for every system: the generator restarts from the seed */
static void
build(Sys *s, const char *name, const Config *c, NvU64 hist)
{
    unsigned step;

    memset(s->allocs, 0, sizeof(s->allocs));
    env_init_flags = c->force ? PMA_INIT_FORCE_PERSISTENCE : 0;
    env_create_regions(&s->sys, name, NFRAMES, c->scrubOnFree, c->regions);
    env_init_flags = 0;
    if (c->evict)
        env_register_eviction(&s->sys);
    s->sys.scrubImmediate = NV_FALSE;
    rngState = hist;
    for (step = 0; step < c->steps; step++)
    {
        NvU32 r = rnd(100), id = 1 + rnd(MAX_ALLOCS - 1);
        Alloc *a = &s->allocs[id];

        if (r < 55 && a->count == 0)
        {
            NvU32 flags = PMA_ALLOCATE_DONT_EVICT;
            NvLength count = 1 + rnd(rnd(4) ? 4 : 12);

            if (rnd(3))
                flags |= PMA_ALLOCATE_CONTIGUOUS;
            if (rnd(4) || !c->evict)
                flags |= PMA_ALLOCATE_PINNED;
            if (rnd(5) == 0)
                flags |= PMA_ALLOCATE_PERSISTENT;
            if (env_alloc(&s->sys, id, count, FRAME, flags, 0, a->pages) == NV_OK)
            {
                a->count = count;
                a->pageSize = FRAME;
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
        else if (c->scrubOnFree)
        {
            env_scrub_finish(&s->sys, (int)rnd(4));
            env_collect(&s->sys);
        }
    }
}

static void
report(const Config *c, unsigned probe, const char *what, const char *why)
{
    fprintf(stderr, "FAIL seed %u probe %u (force %d, scrub %d, evict %d, regions %u): %s%s%s\n",
            c->seed, probe, c->force, c->scrubOnFree, c->evict, c->regions, what,
            why ? ": " : "", why ? why : "");
    if (++failures > 20)
        exit(1);
}

static void
probe(const Config *c, unsigned n, NvU64 hist, NvU64 pr)
{
    static Sys A, B, C;
    static const NvU64 thresholds[] = { FRAME, 4 * FRAME, _PMA_2MB };
    NvU64 pa[MAX_PAGES], pb[MAX_PAGES], pc[MAX_PAGES], pageSize, align = 0, bytes, top;
    NvLength count;
    NvU32 flags = PMA_ALLOCATE_CONTIGUOUS;
    NV_STATUS sa, sb, sc = NV_OK;
    NvBool turns;
    char why[256];

    build(&A, "on", c, hist);
    build(&B, "off", c, hist);
    if (c->regions == 1)
        build(&C, "reverse", c, hist);

    rngState = pr;
    pageSize = rnd(5) == 0 ? _PMA_2MB : FRAME;
    count = pageSize == _PMA_2MB ? 1 + rnd(3) : 1 + rnd(rnd(3) ? 16 : 48);
    if (rnd(4) == 0)
        align = pageSize << rnd(3);
    if (rnd(5))
        flags |= PMA_ALLOCATE_PINNED;
    if (rnd(4) == 0)
        flags |= PMA_ALLOCATE_PERSISTENT;
    if (rnd(8) == 0)
        flags |= PMA_ALLOCATE_ALLOW_PARTIAL;
    if (rnd(8) == 0)
        flags |= PMA_ALLOCATE_REVERSE_ALLOC;
    if (rnd(8) == 0)
        flags |= PMA_ALLOCATE_TURN_BLACKLIST_OFF;
    if (rnd(3) == 0 || !c->evict)
        flags |= PMA_ALLOCATE_DONT_EVICT;
    if (c->evict && rnd(4) == 0)
    {
        A.sys.evictFails = B.sys.evictFails = C.sys.evictFails = NV_TRUE;
    }
    top = thresholds[rnd(3)];
    bytes = (NvU64)count * pageSize;
    turns = bytes >= top && (flags & PMA_ALLOCATE_PINNED) &&
            !(flags & (PMA_ALLOCATE_PERSISTENT | PMA_ALLOCATE_ALLOW_PARTIAL |
                       PMA_ALLOCATE_REVERSE_ALLOC | PMA_ALLOCATE_TURN_BLACKLIST_OFF));

    if (getenv("FROM_TOP_TRACE") != NULL)
        fprintf(stderr, "seed %u v force %d scrub %d evict %d regions %u probe %u: built\n",
                c->seed, c->force, c->scrubOnFree, c->evict, c->regions, n);
    env_from_top_bytes = top;
    sa = env_alloc(&A.sys, 1000, count, pageSize, flags, align, pa);
    env_from_top_bytes = 0;
    sb = env_alloc(&B.sys, 1000, count, pageSize, flags, align, pb);
    if (c->regions == 1)
        sc = env_alloc(&C.sys, 1000, count, pageSize, flags | PMA_ALLOCATE_REVERSE_ALLOC, align, pc);

    probes++;
    if (turns)
        eligible++;
    if (sa != sb)
        report(c, n, "the switch changed the status", NULL);
    else if (sa != NV_OK)
    {
        if (turns)
            fellBack++;
        if (!env_same_state(&A.sys, &B.sys, why, sizeof(why)))
            report(c, n, "a failed request left a different state with the switch on", why);
    }
    else if (!turns)
    {
        left++;
        if (pa[0] != pb[0] || A.sys.lastAllocated != B.sys.lastAllocated)
            report(c, n, "the switch moved a request it must leave alone", NULL);
        else if (!env_same_state(&A.sys, &B.sys, why, sizeof(why)))
            report(c, n, "the switch changed the state of a request it must leave alone", why);
    }
    else if (c->regions == 1)
    {
        turned++;
        if (sc != NV_OK || pa[0] != pc[0])
            report(c, n, "a request the switch must turn was not placed from the top",
                   sc != NV_OK ? "reverse request failed" : NULL);
        else if (!env_same_state(&A.sys, &C.sys, why, sizeof(why)))
            report(c, n, "a turned request left another state than a reverse one", why);
    }
    else
    {
        NvU64 per = (NFRAMES / c->regions), stride = A.sys.stride;

        turned++;
        (void)per;
        if (pa[0] / FRAME / stride != pb[0] / FRAME / stride || pa[0] < pb[0])
            report(c, n, "a turned request left the region of the normal placement or went lower",
                   NULL);
    }

    if (getenv("FROM_TOP_TRACE") != NULL)
        fprintf(stderr, "seed %u probe %u: %llu x 0x%llx flags 0x%x top 0x%llx turns %d: "
                "%x/%x/%x at 0x%llx/0x%llx/0x%llx\n", c->seed, n, (unsigned long long)count,
                (unsigned long long)pageSize, flags, (unsigned long long)top, turns, sa, sb, sc,
                (unsigned long long)pa[0], (unsigned long long)pb[0], (unsigned long long)pc[0]);

    env_destroy(&A.sys);
    env_destroy(&B.sys);
    if (c->regions == 1)
        env_destroy(&C.sys);
}

int
main(int argc, char **argv)
{
    unsigned seeds = argc > 1 ? (unsigned)atoi(argv[1]) : 24;
    unsigned nprobes = argc > 2 ? (unsigned)atoi(argv[2]) : 12;
    unsigned seed, n, v;

    for (seed = 1; seed <= seeds; seed++)
    {
        for (v = 0; v < 16; v++)
        {
            Config c;

            c.seed = seed;
            c.force = v & 1;
            c.scrubOnFree = !!(v & 2);
            c.evict = !!(v & 4);
            c.regions = (v & 8) ? 2 : 1;
            /*
             * After a contiguous eviction succeeded in one region, PMA goes
             * on with the next one and asserts (upstream, not the series):
             * two regions only without eviction.
             */
            if (c.regions == 2 && c.evict)
                continue;
            for (n = 0; n < nprobes; n++)
            {
                NvU64 base = 0x9e3779b97f4a7c15ull * (seed * 64 + v * 4 + 1) + n * 0x100000001b3ull;

                rngState = base;
                c.steps = 20 + rnd(160);
                probe(&c, n, base ^ 0x5555, base ^ 0xaaaa0000);
            }
        }
    }
    printf("%lu probes: %lu to turn (%lu placed from the top, %lu failed), %lu left alone; "
           "from top %llu ok %llu failed, skipped unpinned %llu persist %llu partial %llu "
           "placement %llu\n", probes, eligible, turned, fellBack, left,
           (unsigned long long)env_from_top_events[0], (unsigned long long)env_from_top_events[1],
           (unsigned long long)env_from_top_skips[0], (unsigned long long)env_from_top_skips[1],
           (unsigned long long)env_from_top_skips[2], (unsigned long long)env_from_top_skips[3]);
    if (failures)
    {
        fprintf(stderr, "%lu failure(s)\n", failures);
        return 1;
    }
    return 0;
}
