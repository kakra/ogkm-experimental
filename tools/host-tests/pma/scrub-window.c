/*
 * An allocation in the window of a free: pmaFreePages() marks the frames
 * free and scrubbing under the PMA lock and hands them to the scrubber only
 * after releasing it. An allocation that runs in between sees the frames
 * scrubbing and an empty scrubber list.
 *
 * Upstream, its scrubber wait (scrubCheckAndWaitForSize()) finds nothing to
 * wait for and returns NV_ERR_NO_MEMORY, and the scan after it sees the same
 * frames: the allocation fails. With the skips of the scrubber wait it must
 * fail the same way (here the wait is skipped as the scrubber is idle), and
 * its failure must not stick: once the free has handed the frames over, the
 * next allocation waits for them and gets them, from the negative cache or
 * not. Only a real race differs: upstream, a wait that blocks on the
 * scrubber mutex while the free holds it to submit sees the work once it
 * gets the mutex; the idle check reads the list without it.
 *
 * Systems of 64 frames with scrubbing on free, all taken by one allocation
 * that is freed; the allocation of 1 to 64 frames runs at each release of
 * the PMA lock during that free, contiguous or not, with eviction allowed
 * or not. Then the same request again.
 *
 * usage: scrub-window   (exit 0 = all checks pass)
 *
 * SPDX-License-Identifier: MIT
 */
//@ covers "nvidia: skip the scrubber wait of a PMA allocation that cannot gain"
//@ covers "nvidia: fail repeated contiguous PMA allocations without a scan"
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
#define FRAMES 64

static unsigned long failures, inWindow, afterWindow;

typedef struct
{
    NvLength count;
    NvU32 flags;
    NvBool ran, scrubbing, listEmpty;
    NV_STATUS status;
} Probe;

static void
in_window(PmaSys *s, void *arg)
{
    Probe *p = arg;
    NvU64 pages[FRAMES];
    NvU64 f;

    p->ran = NV_TRUE;
    p->scrubbing = NV_TRUE;
    for (f = 0; f < FRAMES; f++)
        if (!(env_frame(s, f) & ATTRIB_SCRUBBING))
            p->scrubbing = NV_FALSE;
    p->listEmpty = s->pScrub->scrubListSize == 0;
    p->status = env_alloc(s, 2, p->count, FRAME, p->flags, 0, pages);
    if (p->status == NV_OK)
        env_free(s, pages, s->lastAllocated, FRAME, 0);
}

static void
one(unsigned at, NvLength count, NvU32 flags)
{
    static PmaSys S;
    NvU64 pages[FRAMES];
    Probe p = { count, flags, NV_FALSE, NV_FALSE, NV_FALSE, NV_OK };
    NV_STATUS st;

    env_create(&S, "scrub-window", FRAMES, NV_TRUE);
    S.scrubImmediate = NV_FALSE;
    if (env_alloc(&S, 1, FRAMES, FRAME, PMA_ALLOCATE_CONTIGUOUS | PMA_ALLOCATE_PINNED, 0,
                  pages) != NV_OK)
    {
        fprintf(stderr, "FAIL: could not take all frames\n");
        exit(1);
    }
    env_inject(&S, at, in_window, &p);
    env_free(&S, pages, FRAMES, FRAME, 0);
    if (!p.ran)
    {
        env_inject_flush(&S);
        env_destroy(&S);
        return;
    }
    if (p.scrubbing && p.listEmpty)
    {
        /* The window: upstream fails here too */
        inWindow++;
        if (p.status == NV_OK)
        {
            fprintf(stderr, "FAIL release %u, %llu frames, flags 0x%x: placed in the window\n",
                    at, (unsigned long long)count, flags);
            failures++;
        }
    }

    /* After the free: the work is submitted, the request waits for it */
    st = env_alloc(&S, 3, count, FRAME, flags, 0, pages);
    afterWindow++;
    if (st != NV_OK)
    {
        fprintf(stderr, "FAIL release %u, %llu frames, flags 0x%x: 0x%x after the free "
                "(in the window 0x%x, scrubbing %d, list empty %d)\n", at,
                (unsigned long long)count, flags, st, p.status, p.scrubbing, p.listEmpty);
        failures++;
    }
    env_destroy(&S);
    if (failures > 20)
        exit(1);
}

int
main(void)
{
    static const NvU32 flagSets[] = {
        PMA_ALLOCATE_CONTIGUOUS | PMA_ALLOCATE_PINNED,
        PMA_ALLOCATE_CONTIGUOUS | PMA_ALLOCATE_PINNED | PMA_ALLOCATE_DONT_EVICT,
        PMA_ALLOCATE_PINNED,
        PMA_ALLOCATE_PINNED | PMA_ALLOCATE_DONT_EVICT,
    };
    unsigned at, k;
    NvLength count;

    for (at = 1; at <= 4; at++)
        for (k = 0; k < 4; k++)
            for (count = 1; count <= FRAMES; count += 1 + count / 4)
                one(at, count, flagSets[k]);

    printf("scrub window: %lu allocations in the window, %lu after it\n", inWindow, afterWindow);
    if (inWindow == 0)
    {
        fprintf(stderr, "FAIL: no allocation ran in the window\n");
        failures++;
    }
    if (failures)
    {
        fprintf(stderr, "%lu failure(s)\n", failures);
        return 1;
    }
    return 0;
}
