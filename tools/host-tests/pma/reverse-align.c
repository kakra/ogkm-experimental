/*
 * Reverse contiguous scans next to localized blocks. The reverse scan
 * (_scanContiguousSearchLoopReverse(), upstream) starts at the highest end
 * aligned so that the start of the run is aligned; when a localized block
 * lies below that end, it moves the end down to the block's start. The
 * allocation must still start on its alignment, lie outside localized
 * blocks, and be the highest such run.
 *
 * Regions of 3072 frames (three blocks of 64 MiB) starting at 0, with the
 * top block, the middle one or both localized, and some frames taken.
 * Reverse requests of 1 to 80 frames of 64 KiB, aligned to 64 KiB to 1 MiB,
 * against the highest aligned free run outside the localized blocks.
 *
 * usage: reverse-align   (exit 0 = all checks pass)
 *
 * SPDX-License-Identifier: MIT
 */
//@ covers "nvidia: keep the alignment when a reverse scan skips localized memory"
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
#define BLOCK  (PMA_LOCALIZED_MEMORY_RESERVE_SIZE / FRAME)
#define FRAMES (3 * BLOCK)

static unsigned long failures, checked;

/* The highest start of count free frames aligned to align frames, or -1 */
static long long
highest(PmaSys *s, NvU64 count, NvU64 align)
{
    long long start;
    NvU64 f;

    for (start = (long long)((FRAMES - count) / align * align); start >= 0; start -= align)
    {
        for (f = 0; f < count; f++)
            if (env_frame(s, start + f) != 0 || env_localized(s, start + f))
                break;
        if (f == count)
            return start;
    }
    return -1;
}

static void
one(NvU32 localized, NvU64 taken, NvU64 count, NvU64 align)
{
    static PmaSys S;
    NvU64 pages[128];
    NvU32 b;
    long long want;
    NV_STATUS st;

    env_create(&S, "reverse-align", FRAMES, NV_FALSE);
    for (b = 0; b < 3; b++)
        if (localized & (1u << b))
            env_localize(&S, b * BLOCK);
    /* Take a few frames right below the top of the first block that is not localized */
    if (taken != 0)
    {
        PMA_ALLOCATION_OPTIONS opts = { 0 };
        NvU64 top = 0;

        for (b = 3; b-- > 0;)
            if (!(localized & (1u << b)))
            {
                top = (b + 1) * BLOCK;
                break;
            }
        opts.flags = PMA_ALLOCATE_CONTIGUOUS | PMA_ALLOCATE_PINNED | PMA_ALLOCATE_DONT_EVICT |
                     PMA_ALLOCATE_SPECIFY_ADDRESS_RANGE;
        opts.physBegin = (top - taken) * FRAME;
        opts.physEnd = top * FRAME - 1;
        if (env_alloc_opts(&S, 1, taken, FRAME, &opts, pages) != NV_OK)
        {
            fprintf(stderr, "FAIL: could not take %llu frames below %llu\n",
                    (unsigned long long)taken, (unsigned long long)top);
            failures++;
        }
    }

    want = highest(&S, count, align);
    st = env_alloc(&S, 2, count, FRAME,
                   PMA_ALLOCATE_CONTIGUOUS | PMA_ALLOCATE_PINNED | PMA_ALLOCATE_DONT_EVICT |
                   PMA_ALLOCATE_REVERSE_ALLOC | PMA_ALLOCATE_FORCE_ALIGNMENT,
                   align * FRAME, pages);
    checked++;
    if (st != NV_OK ? want >= 0 : (long long)(pages[0] / FRAME) != want)
    {
        fprintf(stderr, "FAIL localized 0x%x, %llu taken: %llu frames aligned to %llu: 0x%x at "
                "frame %lld, expected %lld%s\n", localized, (unsigned long long)taken,
                (unsigned long long)count, (unsigned long long)align, st,
                st == NV_OK ? (long long)(pages[0] / FRAME) : -1ll, want,
                (st == NV_OK && (pages[0] / FRAME) % align) ? " (misaligned)" : "");
        failures++;
    }
    env_destroy(&S);
    if (failures > 20)
        exit(1);
}

int
main(void)
{
    static const NvU32 localized[] = { 4, 2, 6, 1 };
    static const NvU64 taken[] = { 0, 1, 3, 64 };
    unsigned l, t;
    NvU64 count, align;

    for (l = 0; l < 4; l++)
        for (t = 0; t < 4; t++)
            for (count = 1; count <= 80; count += 1 + count / 16)
                for (align = 1; align <= 16; align *= 2)
                    one(localized[l], taken[t], count, align);

    printf("reverse align: %lu requests checked\n", checked);
    if (failures)
    {
        fprintf(stderr, "%lu failure(s)\n", failures);
        return 1;
    }
    return 0;
}
