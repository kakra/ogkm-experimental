/*
 * The skipped scrubber waits and retries of a failed PMA allocation ("nvidia:
 * skip the scrubber wait of a PMA allocation that cannot gain", "nvidia: skip
 * the last scrubber wait of a failed PMA allocation" and the retry skip of
 * "nvidia: fail repeated contiguous PMA allocations without a scan"). A skip
 * must not change the result of the allocation.
 *
 * 1  partial: a discontiguous allocation with PMA_ALLOCATE_ALLOW_PARTIAL and
 *    scrub on free gets its pages from the retry after the scrubber wait,
 *    even with nothing to scrub; skipping that retry failed it.
 * 2  retry-after-scrub: a contiguous run that needs frames still being
 *    scrubbed is found by the retry after the wait.
 * 3  free-before-wait: a run freed by another thread after the failed scan,
 *    while the allocation drops the PMA lock to wait, and handed to the
 *    scrubber, is found after the wait. The check before the wait ("nvidia:
 *    skip the scrubber wait that cannot complete a run") saw it allocated.
 *
 * usage: scrub-wait   (exit 0 = all checks pass)
 *
 * SPDX-License-Identifier: MIT
 */
//@ covers "nvidia: skip the last scrubber wait of a failed PMA allocation"
//@ covers "nvidia: skip the scrubber wait of a PMA allocation that cannot gain"
//@ covers "nvidia: skip the scrubber wait that cannot complete a run"
//@ requires src/nvidia/src/kernel/gpu/mem_mgr/phys_mem_allocator/phys_mem_allocator.c "NV_PMA_CHEAP_SCRUB1_SKIPPED_IDLE"
//@ unit src/nvidia/src/kernel/gpu/mem_mgr/phys_mem_allocator/phys_mem_allocator.c
//@ unit src/nvidia/src/kernel/gpu/mem_mgr/phys_mem_allocator/phys_mem_allocator_util.c
//@ unit src/nvidia/src/kernel/gpu/mem_mgr/phys_mem_allocator/regmap.c
//@ local pma/env.c
//@ mutant wait-skipped-with-work src/nvidia/src/kernel/gpu/mem_mgr/phys_mem_allocator/phys_mem_allocator.c "else if (_pmaScrubberIdle(pPma))\n                skipEvent" "else if (1)\n                skipEvent"
//@ mutant no-wait-at-all src/nvidia/src/kernel/gpu/mem_mgr/phys_mem_allocator/phys_mem_allocator.c "status = scrubCheckAndWaitForSize(pPma->pScrubObj, numPagesLeftToAllocate," "status = NV_ERR_NO_MEMORY; count = 0; if (0) scrubCheckAndWaitForSize(pPma->pScrubObj, numPagesLeftToAllocate,"
#include <stdio.h>
#include <stdlib.h>

#include <string.h>

#include "host_case.h"
#include "pma/env.h"

#define CHECK(c, ...)                                                       \
    do {                                                                    \
        if (!(c)) {                                                         \
            fprintf(stderr, "FAIL %s:%d: %s: ", __FILE__, __LINE__, #c);    \
            fprintf(stderr, __VA_ARGS__);                                   \
            fputc('\n', stderr);                                            \
            exit(1);                                                        \
        }                                                                   \
    } while (0)

/* Allocate frames one by one from the bottom, all pinned. */
static void
fill(PmaSys *s, NvU64 frames, NvU64 *pages)
{
    NvU64 f;

    for (f = 0; f < frames; f++)
    {
        CHECK(env_alloc(s, (NvU32)f + 1, 1, FRAME,
                        PMA_ALLOCATE_CONTIGUOUS | PMA_ALLOCATE_PINNED | PMA_ALLOCATE_DONT_EVICT,
                        0, &pages[f]) == NV_OK, "fill frame %llu", (unsigned long long)f);
        CHECK(pages[f] == f * FRAME, "fill placed frame %llu at 0x%llx",
              (unsigned long long)f, (unsigned long long)pages[f]);
    }
}

static void
case_partial(void *arg)
{
    PmaSys s;
    NvU64 pages[16], got[4];

    (void)arg;
    /*
     * Frames 3 and 9 free, freed without scrubbing: the scrubber holds no
     * work. A request for 4 pages that takes what it finds must get 2.
     */
    env_create(&s, "partial", 16, NV_TRUE);
    fill(&s, 16, pages);
    env_free(&s, &pages[3], 1, FRAME, PMA_FREE_SKIP_SCRUB);
    env_free(&s, &pages[9], 1, FRAME, PMA_FREE_SKIP_SCRUB);

    CHECK(env_alloc(&s, 100, 4, FRAME,
                    PMA_ALLOCATE_PINNED | PMA_ALLOCATE_DONT_EVICT | PMA_ALLOCATE_ALLOW_PARTIAL,
                    0, got) == NV_OK,
          "partial allocation failed (retry skipped %llu, wait skipped idle %llu): "
          "the retry after the scrubber wait returns the pages found",
          (unsigned long long)s.cheap[NV_PMA_CHEAP_SCAN2_SKIPPED],
          (unsigned long long)s.cheap[NV_PMA_CHEAP_SCRUB1_SKIPPED_IDLE]);
    CHECK(s.lastAllocated == 2, "got %lu pages, expected 2", (unsigned long)s.lastAllocated);
    env_destroy(&s);
    printf("ok partial\n");
}

static void
case_retry_after_scrub(void *arg)
{
    PmaSys s;
    NvU64 pages[16], run[4];

    (void)arg;
    /*
     * Frames 4-5 free, 6-7 freed and still being scrubbed. The first pass
     * cannot use 6-7; the free memory covers the request and the scrubber
     * holds work, so the allocation waits for it and the retry finds 4-7.
     */
    env_create(&s, "retry", 16, NV_TRUE);
    fill(&s, 16, pages);
    env_free(&s, &pages[4], 2, FRAME, PMA_FREE_SKIP_SCRUB);
    env_free(&s, &pages[6], 2, FRAME, 0);
    CHECK(s.pScrub->scrubListSize == 2, "scrub work %lu items", (unsigned long)s.pScrub->scrubListSize);

    CHECK(env_alloc(&s, 100, 4, FRAME, PMA_ALLOCATE_CONTIGUOUS | PMA_ALLOCATE_PINNED,
                    0, run) == NV_OK, "run of free and scrubbed frames not found");
    CHECK(run[0] == 4 * FRAME, "run at 0x%llx", (unsigned long long)run[0]);
    env_destroy(&s);
    printf("ok retry-after-scrub\n");
}

static NvU64 freePages[4];

static void
free_run(PmaSys *s, void *arg)
{
    (void)arg;
    env_free(s, freePages, 4, FRAME, 0);
}

static void
case_free_before_wait(void *arg)
{
    PmaSys s;
    NvU64 pages[16], run[4];

    (void)arg;
    /*
     * All frames allocated, frame 12 being scrubbed: no run of 4 even with
     * it. After the scan fails, at the first release of the PMA lock,
     * frames 4-7 are freed and handed to the scrubber.
     */
    env_create(&s, "free-before-wait", 16, NV_TRUE);
    fill(&s, 16, pages);
    env_free(&s, &pages[12], 1, FRAME, 0);
    memcpy(freePages, &pages[4], sizeof(freePages));
    env_inject(&s, 1, free_run, NULL);

    CHECK(env_alloc(&s, 100, 4, FRAME, PMA_ALLOCATE_CONTIGUOUS | PMA_ALLOCATE_PINNED,
                    0, run) == NV_OK,
          "run freed before the wait not found (free injected: %d)", s.injected);
    CHECK(s.injected, "the free was not injected during the allocation");
    CHECK(run[0] == 4 * FRAME, "run at 0x%llx", (unsigned long long)run[0]);
    env_destroy(&s);
    printf("ok free-before-wait\n");
}

int
main(void)
{
    int failed = 0;

    failed |= host_case("partial", case_partial, NULL);
    failed |= host_case("retry-after-scrub", case_retry_after_scrub, NULL);
    failed |= host_case("free-before-wait", case_free_before_wait, NULL);
    return failed;
}
