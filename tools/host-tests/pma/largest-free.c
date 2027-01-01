/*
 * The largest free run of a region, as PMA reports it: pmaGetLargestFree()
 * (pmaRegmapGetLargestFree(), upstream) for largest_free of the failed
 * contiguous allocations and procfs, and pmaRegmapGetFreeFrom() for the
 * requests held above the reserve. Both take the longest run of zeros of a
 * map word from maxZerosGet().
 *
 * Regions of 128 frames (two map words) with a set of pinned frames: every
 * single frame, every pair of frames, and random sets. After each, the
 * largest free run from pmaGetLargestFree() and, for a held request that
 * cannot fit, largest_free and free_bytes of os_pma_contig_fail_event(), are
 * compared with a count over the frames.
 *
 * usage: largest-free [random sets]   (exit 0 = all checks pass)
 *
 * SPDX-License-Identifier: MIT
 */
//@ covers "nvidia: keep a reserve at the bottom for small allocations"
//@ requires src/nvidia/src/kernel/gpu/mem_mgr/phys_mem_allocator/regmap.c "pmaRegmapGetFreeFrom"
//@ covers "nvidia: count the runs of free frames in a map word correctly"
//@ unit src/nvidia/src/kernel/gpu/mem_mgr/phys_mem_allocator/phys_mem_allocator.c
//@ unit src/nvidia/src/kernel/gpu/mem_mgr/phys_mem_allocator/phys_mem_allocator_util.c
//@ unit src/nvidia/src/kernel/gpu/mem_mgr/phys_mem_allocator/regmap.c
//@ local pma/env.c
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gpu/mem_mgr/phys_mem_allocator/phys_mem_allocator.h"
#include "gpu/mem_mgr/phys_mem_allocator/regmap.h"
#include "env.h"

#define FRAME  _PMA_64KB
#define FRAMES 128


static unsigned long failures, sets;
static unsigned long long rngState = 0x2545f4914f6cdd1dull;

static unsigned long
rnd(unsigned long n)
{
    rngState ^= rngState << 13;
    rngState ^= rngState >> 7;
    rngState ^= rngState << 17;
    return (unsigned long)(rngState % n);
}

/* The longest run of free frames in [from, FRAMES) and their number */
static void
naive(const unsigned char *used, unsigned from, unsigned *pLargest, unsigned *pFree)
{
    unsigned f, run = 0, largest = 0, free = 0;

    for (f = from; f < FRAMES; f++)
    {
        if (used[f])
        {
            run = 0;
            continue;
        }
        free++;
        if (++run > largest)
            largest = run;
    }
    *pLargest = largest;
    *pFree = free;
}

static void
check(const unsigned char *used, const char *what)
{
    static PmaSys S;
    NvU64 largest, regionBase, offset, pages[FRAMES];
    unsigned f, want, wantFree, resv;
    PMA_ALLOCATION_OPTIONS opts;
    NV_STATUS st;
    char desc[FRAMES + 1];

    for (f = 0; f < FRAMES; f++)
        desc[f] = used[f] ? '1' : '0';
    desc[FRAMES] = '\0';

    env_create(&S, "largest-free", FRAMES, NV_FALSE);
    for (f = 0; f < FRAMES; f++)
    {
        if (!used[f])
            continue;
        memset(&opts, 0, sizeof(opts));
        opts.flags = PMA_ALLOCATE_CONTIGUOUS | PMA_ALLOCATE_PINNED | PMA_ALLOCATE_DONT_EVICT |
                     PMA_ALLOCATE_SPECIFY_ADDRESS_RANGE;
        opts.physBegin = f * FRAME;
        opts.physEnd = (f + 1) * FRAME - 1;
        if (env_alloc_opts(&S, 100 + f, 1, FRAME, &opts, pages) != NV_OK)
        {
            fprintf(stderr, "FAIL %s: could not take frame %u\n", what, f);
            failures++;
        }
    }
    sets++;

    naive(used, 0, &want, &wantFree);
    pmaGetLargestFree(S.pPma, &largest, &regionBase, &offset);
    if (largest != want * FRAME)
    {
        fprintf(stderr, "FAIL %s: pmaGetLargestFree %llu frames, %u free in a row\n  %s\n", what,
                (unsigned long long)(largest / FRAME), want, desc);
        failures++;
    }

    /*
     * A held request of all frames cannot fit. Reserve of 2 frames (cap 2 of
     * 128, no 2 MiB boundary in reach): largest_free and free_bytes count
     * from frame 2.
     */
    resv = 2;
    naive(used, resv, &want, &wantFree);
    env_reserve_bytes = 96ull << 20;
    env_small_max_bytes = FRAME;
    st = env_alloc(&S, 9000, FRAMES, FRAME,
                   PMA_ALLOCATE_CONTIGUOUS | PMA_ALLOCATE_PINNED | PMA_ALLOCATE_DONT_EVICT, 0,
                   pages);
    env_reserve_bytes = 0;
    env_small_max_bytes = 0;
    if (st == NV_OK || S.cfCount == 0)
    {
        fprintf(stderr, "FAIL %s: held request of all frames 0x%x, %lu failure events\n", what,
                st, S.cfCount);
        failures++;
    }
    else if (S.cfLargestFree != want * FRAME || S.cfFreeBytes != wantFree * FRAME)
    {
        fprintf(stderr, "FAIL %s: held request: largest_free %llu frames, free %llu; from frame "
                "%u %u in a row, %u free\n  %s\n", what,
                (unsigned long long)(S.cfLargestFree / FRAME),
                (unsigned long long)(S.cfFreeBytes / FRAME), resv, want, wantFree, desc);
        failures++;
    }
    env_destroy(&S);
    if (failures > 20)
        exit(1);
}

int
main(int argc, char **argv)
{
    unsigned long n = argc > 1 ? strtoul(argv[1], NULL, 0) : 2000, k;
    unsigned char used[FRAMES];
    unsigned a, b;
    char what[64];

    /* One frame used */
    for (a = 0; a < FRAMES; a++)
    {
        memset(used, 0, sizeof(used));
        used[a] = 1;
        snprintf(what, sizeof(what), "frame %u", a);
        check(used, what);
    }
    /* Two frames used */
    for (a = 0; a < FRAMES; a++)
        for (b = a + 1; b < FRAMES; b += 1 + (b - a) / 8)
        {
            memset(used, 0, sizeof(used));
            used[a] = used[b] = 1;
            snprintf(what, sizeof(what), "frames %u and %u", a, b);
            check(used, what);
        }
    /* Random sets, sparse to dense */
    for (k = 0; k < n; k++)
    {
        unsigned density = 1 + (unsigned)rnd(40), f;

        for (f = 0; f < FRAMES; f++)
            used[f] = rnd(100) < density;
        snprintf(what, sizeof(what), "random set %lu", k);
        check(used, what);
    }

    printf("largest free: %lu sets checked\n", sets);
    if (failures)
    {
        fprintf(stderr, "%lu failure(s)\n", failures);
        return 1;
    }
    return 0;
}
