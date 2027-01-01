/*
 * The count of frees between marking frames scrubbing and handing them to
 * the scrubber (scrubSubmitsPending): non zero only inside that window of
 * pmaFreePages(), zero again after every free, with a scrubber, without one,
 * and when the submission fails. Inside the window the scrubber is not idle:
 * a failing allocation there counts cheap_scrub_pending and does not take
 * the idle skip of the scrubber wait.
 *
 * usage: scrub-pending   (exit 0 = all checks pass)
 *
 * SPDX-License-Identifier: MIT
 */
//@ covers "nvidia: skip the scrubber wait of a PMA allocation that cannot gain"
//@ requires src/nvidia/src/kernel/gpu/mem_mgr/phys_mem_allocator/phys_mem_allocator.c "scrubSubmitsPending"
//@ mutant no-increment src/nvidia/src/kernel/gpu/mem_mgr/phys_mem_allocator/phys_mem_allocator.c "portAtomicIncrementU32(&pPma->scrubSubmitsPending);" ";"
//@ mutant no-decrement src/nvidia/src/kernel/gpu/mem_mgr/phys_mem_allocator/phys_mem_allocator.c "portAtomicDecrementU32(&pPma->scrubSubmitsPending);" ";"
//@ mutant decrement-only-on-success src/nvidia/src/kernel/gpu/mem_mgr/phys_mem_allocator/phys_mem_allocator.c "        portMemFree(pPmaScrubList);\n\n        portAtomicDecrementU32" "        portMemFree(pPmaScrubList);\n\n        if (pPma->scrubberValid == PMA_SCRUBBER_VALID) portAtomicDecrementU32"
//@ mutant increment-without-scrub src/nvidia/src/kernel/gpu/mem_mgr/phys_mem_allocator/phys_mem_allocator.c "    if (bScrubValid && bNeedScrub)\n        portAtomicIncrementU32" "    if (1)\n        portAtomicIncrementU32"
//@ mutant pending-ignored src/nvidia/src/kernel/gpu/mem_mgr/phys_mem_allocator/phys_mem_allocator.c "    if (*(volatile NvU32 *)&pPma->scrubSubmitsPending != 0)" "    if (0)"
//@ unit src/nvidia/src/kernel/gpu/mem_mgr/phys_mem_allocator/phys_mem_allocator.c
//@ unit src/nvidia/src/kernel/gpu/mem_mgr/phys_mem_allocator/phys_mem_allocator_util.c
//@ unit src/nvidia/src/kernel/gpu/mem_mgr/phys_mem_allocator/regmap.c
//@ local pma/env.c
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gpu/mem_mgr/phys_mem_allocator/phys_mem_allocator.h"
#include "gpu/mem_mgr/phys_mem_allocator/phys_mem_allocator_private.h"
#include "env.h"

#define FRAME  _PMA_64KB
#define FRAMES 64

static unsigned long failures, windows;

typedef struct
{
    NvU32 pending;
    NvU64 pendingEvents, idleSkips;
    NV_STATUS status;
    NvBool ran;
} Seen;

static void
in_window(PmaSys *s, void *arg)
{
    Seen *w = arg;
    NvU64 pages[FRAMES];
    NvU64 ev0 = s->cheap[NV_PMA_CHEAP_SCRUB_PENDING];
    NvU64 idle0 = s->cheap[NV_PMA_CHEAP_SCRUB1_SKIPPED_IDLE];

    w->ran = NV_TRUE;
    w->pending = s->pPma->scrubSubmitsPending;
    w->status = env_alloc(s, 2, FRAMES, FRAME,
                          PMA_ALLOCATE_CONTIGUOUS | PMA_ALLOCATE_PINNED, 0, pages);
    if (w->status == NV_OK)
        env_free(s, pages, s->lastAllocated, FRAME, 0);
    w->pendingEvents = s->cheap[NV_PMA_CHEAP_SCRUB_PENDING] - ev0;
    w->idleSkips = s->cheap[NV_PMA_CHEAP_SCRUB1_SKIPPED_IDLE] - idle0;
}

static void
one(const char *what, NvBool scrub, NvBool submitFails, unsigned at)
{
    static PmaSys S;
    NvU64 pages[FRAMES];
    Seen w;
    int round;

    env_create(&S, "scrub-pending", FRAMES, scrub);
    S.scrubImmediate = NV_FALSE;
    S.submitFails = submitFails;
    for (round = 0; round < 3; round++)
    {
        memset(&w, 0, sizeof(w));
        if (env_alloc(&S, 1, FRAMES, FRAME, PMA_ALLOCATE_CONTIGUOUS | PMA_ALLOCATE_PINNED, 0,
                      pages) != NV_OK)
            break;   /* frames still scrubbing after a failed submission */
        env_inject(&S, at, in_window, &w);
        env_free(&S, pages, FRAMES, FRAME, 0);
        env_inject_flush(&S);
        if (S.pPma->scrubSubmitsPending != 0)
        {
            fprintf(stderr, "FAIL %s, release %u, round %d: %u pending after the free\n", what,
                    at, round, S.pPma->scrubSubmitsPending);
            failures++;
        }
        if (!w.ran || w.pending == 0)
            continue;
        windows++;
        if (!scrub || w.pending != 1 || w.pendingEvents == 0 || w.idleSkips != 0 ||
            w.status == NV_OK)
        {
            fprintf(stderr, "FAIL %s, release %u, round %d: in the window %u pending, "
                    "%llu pending events, %llu idle skips, allocation 0x%x\n", what, at, round,
                    w.pending, (unsigned long long)w.pendingEvents,
                    (unsigned long long)w.idleSkips, w.status);
            failures++;
        }
        env_scrub_finish(&S, -1);
        env_collect(&S);
    }
    env_destroy(&S);
}

int
main(void)
{
    unsigned at;

    for (at = 1; at <= 4; at++)
    {
        one("scrubber", NV_TRUE, NV_FALSE, at);
        one("submission fails", NV_TRUE, NV_TRUE, at);
        one("no scrubber", NV_FALSE, NV_FALSE, at);
    }
    printf("scrub pending: %lu windows seen\n", windows);
    if (windows == 0)
    {
        fprintf(stderr, "FAIL: no window seen\n");
        failures++;
    }
    if (failures)
    {
        fprintf(stderr, "%lu failure(s)\n", failures);
        return 1;
    }
    return 0;
}
