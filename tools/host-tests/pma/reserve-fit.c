/*
 * reserve_held_would_fit and reserve_held_would_fit_bytes: a contiguous
 * request held above the reserve at the bottom that fails counts there when
 * it found no free run above the reserve but one in the whole region, so it
 * would have been placed without the reserve. Not counted when the region
 * has no such run either, when the request was not held, when it succeeded,
 * or when the negative cache answered (a repeat of a failure already
 * counted).
 *
 * Regions of 2048 frames with a reserve of 32 frames (2 MiB), all taken but
 * a few frames.
 *
 * usage: reserve-fit   (exit 0 = all checks pass)
 *
 * SPDX-License-Identifier: MIT
 */
//@ covers "nvidia: keep a reserve at the bottom for small allocations"
//@ requires src/nvidia/src/kernel/gpu/mem_mgr/phys_mem_allocator/phys_mem_allocator.c "reserve_would_fit_bytes"
//@ mutant counted-always src/nvidia/src/kernel/gpu/mem_mgr/phys_mem_allocator/phys_mem_allocator.c "if (trace.reserve_held && (largestFree < bytes) && (largestFreeAll >= bytes))" "if (trace.reserve_held)"
//@ mutant region-not-checked src/nvidia/src/kernel/gpu/mem_mgr/phys_mem_allocator/phys_mem_allocator.c "if (trace.reserve_held && (largestFree < bytes) && (largestFreeAll >= bytes))" "if (trace.reserve_held && (largestFree < bytes))"
//@ mutant above-not-checked src/nvidia/src/kernel/gpu/mem_mgr/phys_mem_allocator/phys_mem_allocator.c "if (trace.reserve_held && (largestFree < bytes) && (largestFreeAll >= bytes))" "if (trace.reserve_held && (largestFreeAll >= bytes))"
//@ mutant counted-on-neg-cache src/nvidia/src/kernel/gpu/mem_mgr/phys_mem_allocator/phys_mem_allocator.c "    if (trace.neg_cache_hit)\n        return status;\n\n    diagStartNs" "    if (0)\n        return status;\n\n    diagStartNs"
//@ unit src/nvidia/src/kernel/gpu/mem_mgr/phys_mem_allocator/phys_mem_allocator.c
//@ unit src/nvidia/src/kernel/gpu/mem_mgr/phys_mem_allocator/phys_mem_allocator_util.c
//@ unit src/nvidia/src/kernel/gpu/mem_mgr/phys_mem_allocator/regmap.c
//@ local pma/env.c
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gpu/mem_mgr/phys_mem_allocator/phys_mem_allocator.h"
#include "env.h"

#define FRAME  _PMA_64KB
#define FRAMES 2048
#define RESERVE 32

static unsigned long failures;
static NvU64 fitCount, fitBytes;

/* The module adds reserve_would_fit_bytes to the counters when non zero */
void NV_API_CALL
os_pma_contig_fail_trace(const nv_pma_alloc_trace_t *t)
{
    if (t->reserve_would_fit_bytes != 0)
    {
        fitCount++;
        fitBytes += t->reserve_would_fit_bytes;
    }
}

static void
take(PmaSys *s, NvU32 id, NvU64 first, NvU64 n)
{
    PMA_ALLOCATION_OPTIONS opts = { 0 };
    static NvU64 pages[FRAMES];

    if (n == 0)
        return;
    opts.flags = PMA_ALLOCATE_CONTIGUOUS | PMA_ALLOCATE_PINNED | PMA_ALLOCATE_DONT_EVICT |
                 PMA_ALLOCATE_SPECIFY_ADDRESS_RANGE;
    opts.physBegin = first * FRAME;
    opts.physEnd = (first + n) * FRAME - 1;
    if (env_alloc_opts(s, id, n, FRAME, &opts, pages) != NV_OK)
    {
        fprintf(stderr, "FAIL: could not take frames %llu..%llu\n", (unsigned long long)first,
                (unsigned long long)(first + n - 1));
        exit(1);
    }
}

/*
 * All frames taken but the free ones listed (ascending, ended by -1), then
 * requests of count frames aligned to align frames (0: default): the first with a small limit of smallMax frames,
 * the second the same again. want: the count and bytes expected after both.
 */
static void
one(const char *what, const long *free, NvU64 smallMax, NvU64 count, NvU64 align,
    NV_STATUS wantStatus, NvU64 wantCount)
{
    static PmaSys S;
    NvU64 pages[8], next = 0;
    NvU32 id = 100;
    NV_STATUS st[2];
    int i;

    env_create(&S, "reserve-fit", FRAMES, NV_FALSE);
    for (i = 0; free[i] >= 0; i++)
    {
        take(&S, id++, next, (NvU64)free[i] - next);
        next = (NvU64)free[i] + 1;
    }
    take(&S, id++, next, FRAMES - next);

    fitCount = fitBytes = 0;
    env_reserve_bytes = RESERVE * FRAME;
    env_small_max_bytes = smallMax * FRAME;
    for (i = 0; i < 2; i++)
    {
        st[i] = env_alloc(&S, 9000 + i, count, FRAME,
                          PMA_ALLOCATE_CONTIGUOUS | PMA_ALLOCATE_PINNED | PMA_ALLOCATE_DONT_EVICT |
                          (align ? PMA_ALLOCATE_FORCE_ALIGNMENT : 0), align * FRAME, pages);
        if (st[i] == NV_OK)
            env_free(&S, pages, count, FRAME, 0);
    }
    env_reserve_bytes = env_small_max_bytes = 0;

    if (st[0] != wantStatus || st[1] != wantStatus || fitCount != wantCount ||
        fitBytes != wantCount * count * FRAME)
    {
        fprintf(stderr, "FAIL %s: status 0x%x, 0x%x (expected 0x%x), counted %llu times, "
                "%llu bytes (expected %llu times, %llu bytes)\n", what, st[0], st[1],
                wantStatus, (unsigned long long)fitCount, (unsigned long long)fitBytes,
                (unsigned long long)wantCount, (unsigned long long)(wantCount * count * FRAME));
        failures++;
    }
    env_destroy(&S);
}

int
main(void)
{
    static const long inReserve[] = { 10, 11, -1 };
    static const long scattered[] = { 10, 40, 42, 44, -1 };
    static const long splitReserve[] = { 10, 11, 40, 42, -1 };
    static const long above[] = { 10, 11, 40, 41, -1 };
    static const long misaligned[] = { 10, 11, 41, 42, -1 };

    /* Two frames only in the reserve: refused, counted once (the repeat hits the cache) */
    one("run only in the reserve", inReserve, 1, 2, 0, NV_ERR_NO_MEMORY, 1);
    /* Four of the same: no run of four anywhere */
    one("no run anywhere", inReserve, 1, 4, 0, NV_ERR_NO_MEMORY, 0);
    /* Free frames scattered, no run of two in the region */
    one("scattered", scattered, 1, 2, 0, NV_ERR_NO_MEMORY, 0);
    /* Free frames above the reserve, but only single ones: the run is in the reserve */
    one("run in the reserve, singles above", splitReserve, 1, 2, 0, NV_ERR_NO_MEMORY, 1);
    /* A run above the reserve: placed there, nothing counted */
    one("run above the reserve", above, 1, 2, 0, NV_OK, 0);
    /* Small enough for the reserve: not held, placed, nothing counted */
    one("small request", inReserve, 2, 2, 0, NV_OK, 0);

    /*
     * A run above the reserve that the alignment does not allow: the request
     * fails, but the largest free run above the reserve is long enough, so
     * the reserve is not what refused it
     */
    one("misaligned run above", misaligned, 1, 2, 2, NV_ERR_NO_MEMORY, 0);

    printf("reserve fit: 7 cases checked\n");
    if (failures)
    {
        fprintf(stderr, "%lu failure(s)\n", failures);
        return 1;
    }
    return 0;
}
