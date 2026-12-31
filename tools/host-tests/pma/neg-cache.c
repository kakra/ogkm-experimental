/*
 * The negative cache of failed contiguous PMA allocations ("nvidia: fail
 * repeated contiguous PMA allocations without a scan"): a request that the
 * cache fails must also fail without the cache, at the same point.
 *
 * 1  basic: a repeated failure comes from the cache; a free of a frame next
 *    to the failed run lets the repeat succeed.
 * 2  retry-without-eviction: the scan after the scrubber wait runs without
 *    eviction; an entry it leaves must not fail a later request that may
 *    evict.
 * 3  prediction-alignment: a failure from the prediction of 2 MiB aligned
 *    requests (no wholly free 2 MiB block) must not fail a request with a
 *    larger alignment, which the prediction does not cover.
 * 4  twins: two systems run the same random operations, one with the cache,
 *    one whose cache is emptied before every call. Results and allocator
 *    state must stay the same after every operation. Frees and finished
 *    scrub work are injected at the points where an allocation drops the
 *    PMA lock, as another thread could, and placed alike in both systems.
 *
 * usage: neg-cache [seeds]   (exit 0 = all checks pass)
 *
 * SPDX-License-Identifier: MIT
 */
//@ covers "nvidia: fail repeated contiguous PMA allocations without a scan"
//@ covers "nvidia: skip the scrubber wait that cannot complete a run"
//@ covers "nvidia: optionally place large contiguous allocations from the top"
//@ requires src/nvidia/src/kernel/gpu/mem_mgr/phys_mem_allocator/phys_mem_allocator.c "_pmaNegCacheLookup"
//@ unit src/nvidia/src/kernel/gpu/mem_mgr/phys_mem_allocator/phys_mem_allocator.c
//@ unit src/nvidia/src/kernel/gpu/mem_mgr/phys_mem_allocator/phys_mem_allocator_util.c
//@ unit src/nvidia/src/kernel/gpu/mem_mgr/phys_mem_allocator/regmap.c
//@ local pma/env.c
//@ hook no-run-off src/nvidia/src/kernel/gpu/mem_mgr/phys_mem_allocator/phys_mem_allocator.c "else if (contigFlag && !partialFlag && bScrubNoRun" "else if (contigFlag && !partialFlag && bScrubNoRun && !({ extern int host_hook_norun_off(void); host_hook_norun_off(); })"
//@ mutant precheck-without-mask src/nvidia/src/kernel/gpu/mem_mgr/phys_mem_allocator/phys_mem_allocator.c "pmaRegmapSetScanIgnoreMask(pMap, ATTRIB_SCRUBBING);" "pmaRegmapSetScanIgnoreMask(pMap, 0);"
//@ mutant precheck-first-region-only src/nvidia/src/kernel/gpu/mem_mgr/phys_mem_allocator/phys_mem_allocator.c "if ((status == NV_ERR_NO_MEMORY) && bScrubNoRun)" "if ((status == NV_ERR_NO_MEMORY) && bScrubNoRun && (regionIdx == 0))"
//@ mutant no-free-bump src/nvidia/src/kernel/gpu/mem_mgr/phys_mem_allocator/regmap.c "(*pRegmap->pFreeGeneration)++;" ";"
//@ mutant lookup-while-scrubbing src/nvidia/src/kernel/gpu/mem_mgr/phys_mem_allocator/phys_mem_allocator.c "if (bNegCache && _pmaScrubberIdle(pPma))" "if (bNegCache)"
//@ mutant noevict-entry-for-evict src/nvidia/src/kernel/gpu/mem_mgr/phys_mem_allocator/phys_mem_allocator.c "if ((pEntry->key & PMA_ALLOCATE_DONT_EVICT) && !(key & PMA_ALLOCATE_DONT_EVICT))" "if (0)"
//@ mutant smaller-request-hits src/nvidia/src/kernel/gpu/mem_mgr/phys_mem_allocator/phys_mem_allocator.c "if ((frames >= pEntry->frames) && (alignment >= pEntry->alignment))" "if ((frames <= pEntry->frames) && (alignment >= pEntry->alignment))"
//@ mutant less-aligned-request-hits src/nvidia/src/kernel/gpu/mem_mgr/phys_mem_allocator/phys_mem_allocator.c "if ((frames >= pEntry->frames) && (alignment >= pEntry->alignment))" "if ((frames >= pEntry->frames) && (alignment <= pEntry->alignment))"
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

#define CONTIG_PINNED (PMA_ALLOCATE_CONTIGUOUS | PMA_ALLOCATE_PINNED)

static NvU64
hits(PmaSys *s)
{
    return s->cheap[NV_PMA_CHEAP_NEG_CACHE_HIT];
}

/* Allocate frames one by one from the bottom: pinned, or unpinned for 'u'. */
static void
fill(PmaSys *s, const char *layout, NvU64 *pages)
{
    NvU64 f;

    for (f = 0; layout[f] != '\0'; f++)
    {
        NvU32 flags = PMA_ALLOCATE_CONTIGUOUS | PMA_ALLOCATE_DONT_EVICT |
                      (layout[f] == 'u' ? 0 : PMA_ALLOCATE_PINNED);

        CHECK(env_alloc(s, (NvU32)f + 1, 1, FRAME, flags, 0, &pages[f]) == NV_OK,
              "fill frame %llu", (unsigned long long)f);
        CHECK(pages[f] == f * FRAME, "fill placed frame %llu at 0x%llx",
              (unsigned long long)f, (unsigned long long)pages[f]);
    }
}

static void
test_basic(NvBool scrubOnFree)
{
    PmaSys s;
    NvU64 pages[16], run[4];
    NvU64 h;

    env_create(&s, "basic", 16, scrubOnFree);
    s.scrubImmediate = NV_TRUE;
    fill(&s, "PPPPPPPPPPPPPPPP", pages);
    /* Free frames 4, 5 and 7: no run of three. */
    env_free(&s, &pages[4], 2, FRAME, 0);
    env_free(&s, &pages[7], 1, FRAME, 0);

    CHECK(env_alloc(&s, 100, 3, FRAME, CONTIG_PINNED, 0, run) == NV_ERR_NO_MEMORY, "first");
    h = hits(&s);
    CHECK(env_alloc(&s, 100, 3, FRAME, CONTIG_PINNED, 0, run) == NV_ERR_NO_MEMORY, "repeat");
    CHECK(hits(&s) == h + 1, "repeat did not come from the cache");
    CHECK(env_alloc(&s, 100, 4, FRAME, CONTIG_PINNED, 0, run) == NV_ERR_NO_MEMORY, "larger");
    CHECK(hits(&s) == h + 2, "larger request did not come from the cache");

    env_free(&s, &pages[6], 1, FRAME, 0);
    h = hits(&s);
    CHECK(env_alloc(&s, 100, 3, FRAME, CONTIG_PINNED, 0, run) == NV_OK,
          "repeat after a free next to the run");
    CHECK(hits(&s) == h, "cache answered after a free");
    CHECK(run[0] == 4 * FRAME, "run at 0x%llx", (unsigned long long)run[0]);
    env_destroy(&s);
    printf("ok basic (scrub on free %d)\n", scrubOnFree);
}

static void
test_retry_without_eviction(void)
{
    PmaSys s;
    NvU64 pages[32], run[4];

    /*
     * Frames 8-9 and 20-21 freed and still being scrubbed, 10-11 unpinned
     * (evictable). The first pass cannot use 8-9 (scrubbing) and finds no
     * run, without calling an eviction helper. The free memory (8, 9, 20,
     * 21) covers the request, so it waits for the scrubber, which clears
     * the scrubbing frames, and retries without eviction: 10-11 do not
     * count there, it fails again.
     */
    env_create(&s, "retry", 32, NV_TRUE);
    env_register_eviction(&s);
    fill(&s, "PPPPPPPPPPuuPPPPPPPPPPPPPPPPPPPP", pages);
    env_free(&s, &pages[8], 2, FRAME, 0);
    env_free(&s, &pages[20], 2, FRAME, 0);

    CHECK(env_alloc(&s, 100, 4, FRAME, CONTIG_PINNED, 0, run) == NV_ERR_NO_MEMORY,
          "first request");
    CHECK(s.pScrub->scrubListSize == 0, "scrubber still holds work");

    /*
     * The same request, eviction allowed: 8-11 is a run once 10-11 are
     * evicted, as an uncached scan finds.
     */
    CHECK(env_alloc(&s, 101, 4, FRAME, CONTIG_PINNED, 0, run) == NV_OK,
          "repeat with eviction allowed failed (cache hits %llu): an entry of "
          "the retry without eviction stood for a request that may evict",
          (unsigned long long)hits(&s));
    CHECK(run[0] == 8 * FRAME, "run at 0x%llx", (unsigned long long)run[0]);
    env_destroy(&s);
    printf("ok retry-without-eviction\n");
}

static void
test_prediction_alignment(void)
{
    PmaSys s;
    NvU64 pages[64], run[8];
    NvU64 f;
    const NvU32 flags = CONTIG_PINNED | PMA_ALLOCATE_DONT_EVICT;

    /*
     * Frames 0-7 free, the rest pinned: no 2 MiB block is wholly free.
     * _pmaPredictOutOfMemory() fails a request of 64 KiB pages aligned to
     * exactly 2 MiB without a scan when no 2 MiB block is free; at 4 MiB it
     * does not look at 2 MiB blocks, the scan finds frame 0.
     */
    env_create(&s, "prediction", 64, NV_FALSE);
    fill(&s, "PPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPP", pages);
    for (f = 0; f < 8; f++)
        env_free(&s, &pages[f], 1, FRAME, 0);

    CHECK(env_alloc(&s, 100, 7, FRAME, flags, _PMA_2MB, run) == NV_ERR_NO_MEMORY,
          "2 MiB aligned request passed the prediction");
    CHECK(env_alloc(&s, 101, 7, FRAME, flags, 2 * _PMA_2MB, run) == NV_OK,
          "4 MiB aligned request failed (cache hits %llu): an entry of a failure "
          "from the 2 MiB prediction stood for a larger alignment",
          (unsigned long long)hits(&s));
    CHECK(run[0] == 0, "run at 0x%llx", (unsigned long long)run[0]);
    env_destroy(&s);
    printf("ok prediction-alignment\n");
}

/* ---- Twins ------------------------------------------------------------- */

#define NFRAMES 64
#define NALLOC  512

typedef struct
{
    NvLength count;
    NvU64    pageSize;
    NvU32    flags;
    NvU64    pages[8];
    NvBool   live;
} Alloc;

typedef struct
{
    PmaSys sys;
    Alloc  allocs[NALLOC];
} Twin;

typedef struct
{
    Twin  *twin;
    int    kind;        /* 0 free, 1 finish scrub work */
    NvU32  id;
    NvU32  flag;
    int    n;
} Inject;

static NvU64 rngState;

/* Waits for the scrubber skipped because no run could complete */
static NvU64
noruns(PmaSys *s)
{
#if HOST_HOOK_NO_RUN_OFF
    return s->cheap[NV_PMA_CHEAP_SCRUB1_SKIPPED_NORUN];
#else
    (void)s;
    return 0;
#endif
}

static NvU32
rnd(NvU32 n)
{
    rngState ^= rngState << 13;
    rngState ^= rngState >> 7;
    rngState ^= rngState << 17;
    return (NvU32)(rngState % n);
}

static NvBool
alloc_live(Twin *t, NvU32 id)
{
    Alloc *a = &t->allocs[id];

    /* The eviction model frees unpinned allocations behind our back. */
    if (a->live && t->sys.owner[a->pages[0] / FRAME] != id)
        a->live = NV_FALSE;
    return a->live;
}

static void
twin_free(Twin *t, NvU32 id, NvU32 flag)
{
    Alloc *a = &t->allocs[id];

    if (!alloc_live(t, id))
        return;
    env_free(&t->sys, a->pages, a->count, a->pageSize, flag);
    a->live = NV_FALSE;
}

static void
inject_fn(PmaSys *sys, void *arg)
{
    Inject *in = arg;

    (void)sys;
    if (in->kind == 0)
        twin_free(in->twin, in->id, in->flag);
    else if (sys->pScrub != NULL)
        env_scrub_finish(sys, in->n);
}

static int twinEvictMode;

static void
twin_report(Twin *a, Twin *b, unsigned seed, unsigned step, const char *op, const char *why)
{
    fprintf(stderr, "FAIL twins seed %u scrub %d evict mode %d step %u (%s): %s\n",
            seed, a->sys.scrubOnFree, twinEvictMode, step, op, why);
    for (int e = 0; e < PMA_NEG_CACHE_SIZE; e++)
    {
        PMA_NEG_CACHE_ENTRY *n = &a->sys.pPma->negCache[e];

        fprintf(stderr, "  entry %d: valid %d frames %llu align 0x%llx page 0x%llx key 0x%x (gen %llu, now %llu)\n",
                e, n->bValid, (unsigned long long)n->frames, (unsigned long long)n->alignment,
                (unsigned long long)n->pageSize, n->key,
                (unsigned long long)a->sys.pPma->negCacheGen,
                (unsigned long long)a->sys.pPma->freeGeneration);
    }
    env_dump(&a->sys);
    env_dump(&b->sys);
    exit(1);
}

static NvU32
pick_live(Twin *t, NvU32 next, NvBool unpinnedOnly)
{
    NvU32 tries, id;

    if (next <= 1)
        return 0;
    for (tries = 0; tries < 16; tries++)
    {
        id = 1 + rnd(next - 1);
        if (alloc_live(t, id) &&
            (!unpinnedOnly || !(t->allocs[id].flags & PMA_ALLOCATE_PINNED)))
            return id;
    }
    return 0;
}

static void
test_twins_seed(unsigned seed, NvBool scrubOnFree, int evictMode)
{
    static Twin A, B;
    Twin *tw[2] = { &A, &B };
    NvU32 next = 1;
    unsigned step;
    char why[256], op[160];
    /* The last failed contiguous request, repeated often to reach the cache. */
    NvLength lastCount = 0;
    NvU64 lastPageSize = 0, lastAlign = 0;
    NvU32 lastFlags = 0;
    int i;
    NvU32 regions;

    twinEvictMode = evictMode;
    memset(&A, 0, sizeof(A));
    memset(&B, 0, sizeof(B));
    rngState = 0x9e3779b97f4a7c15ull ^ ((NvU64)seed * 0x100000001b3ull) ^ (NvU64)evictMode;
    /*
     * Odd seeds split the memory into two regions, without eviction: after
     * a contiguous eviction succeeded in one region, PMA goes on with the
     * next one (upstream, not the series).
     */
    regions = (evictMode == 0) ? 1 + (seed & 1) : 1;
    env_create_regions(&A.sys, "cached", NFRAMES, scrubOnFree, regions);
    env_create_regions(&B.sys, "uncached", NFRAMES, scrubOnFree, regions);
    env_from_top_bytes = 0;
    if (evictMode == 1)
    {
        env_register_eviction(&A.sys);
        env_register_eviction(&B.sys);
    }

    for (step = 0; step < 400; step++)
    {
        NvU32 r = rnd(100);

        /* Every entry of the uncached system is stale before each call. */
        B.sys.pPma->negCacheGen = B.sys.pPma->freeGeneration - 1;

        if (r < 50 && next < NALLOC)
        {
            NvU32 id = next++;
            NvLength count;
            NvU64 pageSize = FRAME, align = 0;
            NvU32 flags;
            NV_STATUS st[2];
            NvU64 h0;
            Inject in[2];
            unsigned at = 0;
            NvU32 injId = 0;
            int injKind = 0;
            NvBool injected, hit, norun, injectB;
            NvU64 n0;
            unsigned w0;

            if (lastCount != 0 && rnd(100) < 40)
            {
                /* Repeat the last failure, or a larger or more aligned one. */
                count = lastCount + (rnd(4) == 0 ? 1 : 0);
                pageSize = lastPageSize;
                align = lastAlign;
                if (rnd(4) == 0)
                    align = (align ? align : pageSize) * 2;
                flags = lastFlags ^ (rnd(3) == 0 ? PMA_ALLOCATE_DONT_EVICT : 0);
                if (count > 8)
                    count = 8;
                /* The eviction model evicts single unpinned frames. */
                if (!(flags & PMA_ALLOCATE_PINNED))
                    count = 1;
            }
            else if (rnd(100) < 15 && A.sys.pPma->evictRangeCb != NULL)
            {
                /* Unpinned (evictable) memory exists only with UVM's callbacks. */
                count = 1;
                flags = PMA_ALLOCATE_CONTIGUOUS | (rnd(2) ? PMA_ALLOCATE_DONT_EVICT : 0);
            }
            else
            {
                static const NvLength counts[] = { 1, 2, 3, 4, 5, 6, 8 };
                static const NvU64 aligns[] = { 0, 0, 0, 128 << 10, 256 << 10, 1 << 20 };

                if (rnd(10) == 0)
                {
                    count = 1;
                    pageSize = _PMA_2MB;
                }
                else
                {
                    count = counts[rnd(7)];
                    align = aligns[rnd(6)];
                }
                flags = CONTIG_PINNED | (rnd(2) ? PMA_ALLOCATE_DONT_EVICT : 0);
            }

            if (rnd(100) < 35)
            {
                at = 1 + rnd(8);
                injKind = rnd(3) == 0 ? 1 : 0;
                injId = pick_live(&A, next - 1, NV_FALSE);
                if (injKind == 0 && injId == 0)
                    at = 0;
            }
            snprintf(op, sizeof(op), "alloc %lu x 0x%llx align 0x%llx flags 0x%x, inject %s %u at %u",
                     (unsigned long)count, (unsigned long long)pageSize,
                     (unsigned long long)align, flags, injKind ? "scrub" : "free", injId, at);

            for (i = 0; i < 2; i++)
            {
                in[i].twin = tw[i];
                in[i].kind = injKind;
                in[i].id = injId;
                in[i].flag = 0;
                in[i].n = 2;
                tw[i]->allocs[id].count = count;
                tw[i]->allocs[id].pageSize = pageSize;
                tw[i]->allocs[id].flags = flags;
            }

            /*
             * The cached system first. If the cache answered, the request
             * took effect before anything injected later: the uncached one
             * gets the injection after its call too.
             */
            /*
             * The uncached system also never skips the wait for the
             * scrubber for want of a run: where the cached one skipped it,
             * the wait must not have helped. Its scrub work then differs,
             * and the cached system does what the wait did afterwards.
             */
            h0 = hits(&A.sys);
            n0 = noruns(&A.sys);
            if (at)
                env_inject(&A.sys, at, inject_fn, &in[0]);
            st[0] = env_alloc(&A.sys, id, count, pageSize, flags, align, A.allocs[id].pages);
            injected = A.sys.injected;
            hit = hits(&A.sys) != h0;
            norun = noruns(&A.sys) != n0;
            if (!norun)
                env_inject_flush(&A.sys);

            B.sys.hookNoRunOff = NV_TRUE;
            injectB = at && !hit && (!norun || injected);
            if (injectB)
                env_inject(&B.sys, at, inject_fn, &in[1]);
            w0 = B.sys.waitCalls;
            st[1] = env_alloc(&B.sys, id, count, pageSize, flags, align, B.allocs[id].pages);
            if (injectB && B.sys.injected != injected)
                twin_report(&A, &B, seed, step, op, "injection placed differently");

            if (st[0] != st[1])
            {
                snprintf(why, sizeof(why), "status cached 0x%x, uncached 0x%x (cache hits %llu%s)",
                         st[0], st[1], (unsigned long long)(hits(&A.sys) - h0),
                         norun ? ", the cached one skipped the wait for want of a run" : "");
                twin_report(&A, &B, seed, step, op, why);
            }

            if (norun)
            {
                if (B.sys.waitCalls != w0)
                    env_wait_like(&A.sys, B.sys.waitPages, B.sys.waitPageSize);
                env_collect(&A.sys);
                env_collect(&B.sys);
                if (at && !injected)
                {
                    env_inject_flush(&A.sys);
                    inject_fn(&B.sys, &in[1]);
                }
            }
            else if (at && hit)
                inject_fn(&B.sys, &in[1]);
            else if (at)
                env_inject_flush(&B.sys);
            for (i = 0; i < 2; i++)
                tw[i]->allocs[id].live = (st[i] == NV_OK);
            if (st[0] == NV_OK &&
                memcmp(A.allocs[id].pages, B.allocs[id].pages, count * sizeof(NvU64)) != 0)
                twin_report(&A, &B, seed, step, op, "different pages");
            if (st[0] != NV_OK)
            {
                lastCount = count;
                lastPageSize = pageSize;
                lastAlign = align;
                lastFlags = flags;
            }
        }
        else if (r < 75)
        {
            NvU32 id = pick_live(&A, next, NV_FALSE);
            NvU32 flag = rnd(3) == 0 ? PMA_FREE_SKIP_SCRUB : 0;

            snprintf(op, sizeof(op), "free %u flag 0x%x", id, flag);
            if (id != 0)
                for (i = 0; i < 2; i++)
                    twin_free(tw[i], id, flag);
        }
        else if (r < 85)
        {
            int n = 1 + (int)rnd(4);

            snprintf(op, sizeof(op), "scrub finish %d", n);
            if (scrubOnFree)
                for (i = 0; i < 2; i++)
                    env_scrub_finish(&tw[i]->sys, n);
        }
        else if (r < 90)
        {
            NvU32 id = pick_live(&A, next, NV_TRUE);
            NV_STATUS st[2];

            snprintf(op, sizeof(op), "pin %u", id);
            if (id != 0)
            {
                for (i = 0; i < 2; i++)
                {
                    Alloc *a = &tw[i]->allocs[id];

                    st[i] = env_pin(&tw[i]->sys, a->pages, a->count, a->pageSize);
                    if (st[i] == NV_OK)
                        a->flags |= PMA_ALLOCATE_PINNED;
                }
                if (st[0] != st[1])
                    twin_report(&A, &B, seed, step, op, "pin status differs");
            }
        }
        else if (r < 92)
        {
            /* Placement of large requests from the top, switched at run time */
            static const NvU64 tops[] = { 0, 2 * FRAME, 4 * FRAME, _PMA_2MB };

            env_from_top_bytes = tops[rnd(4)];
            snprintf(op, sizeof(op), "from top at %llu bytes", (unsigned long long)env_from_top_bytes);
        }
        else if (r < 95)
        {
            snprintf(op, sizeof(op), "eviction fails toggled");
            for (i = 0; i < 2; i++)
                tw[i]->sys.evictFails = !tw[i]->sys.evictFails;
        }
        else
        {
            snprintf(op, sizeof(op), "register eviction");
            if (evictMode == 2 && A.sys.pPma->evictRangeCb == NULL)
                for (i = 0; i < 2; i++)
                    env_register_eviction(&tw[i]->sys);
        }

        if (getenv("TWIN_TRACE") != NULL)
        {
            fprintf(stderr, "%u: %s  gen %llu/%llu\n", step, op,
                    (unsigned long long)A.sys.pPma->freeGeneration,
                    (unsigned long long)A.sys.pPma->negCacheGen);
            env_dump(&A.sys);
        }
        if (!env_same_state(&A.sys, &B.sys, why, sizeof(why)))
            twin_report(&A, &B, seed, step, op, why);
    }

    env_destroy(&A.sys);
    env_destroy(&B.sys);
    env_from_top_bytes = 0;
}

static void
test_twins(unsigned seeds)
{
    unsigned seed;
    int evictMode, scrub;

    const char *one = getenv("TWIN_SEED");

    if (one != NULL)
    {
        /* TWIN_SEED=seed,scrub,evictmode replays one run */
        unsigned s1 = 0, s2 = 0, s3 = 0;

        sscanf(one, "%u,%u,%u", &s1, &s2, &s3);
        test_twins_seed(s1, s2, (int)s3);
        printf("ok twins seed %s\n", one);
        return;
    }
    for (scrub = 0; scrub < 2; scrub++)
        for (evictMode = 0; evictMode < 3; evictMode++)
            for (seed = 0; seed < seeds; seed++)
                test_twins_seed(seed, scrub, evictMode);
    printf("ok twins (%u seeds x 6 configurations)\n", seeds);
}

static void case_basic(void *arg) { (void)arg; test_basic(NV_FALSE); test_basic(NV_TRUE); }
static void case_retry(void *arg) { (void)arg; test_retry_without_eviction(); }
static void case_prediction(void *arg) { (void)arg; test_prediction_alignment(); }
static void case_twins(void *arg) { test_twins(*(unsigned *)arg); }

int
main(int argc, char **argv)
{
    static unsigned seeds;
    int failed = 0;

    seeds = argc > 1 ? (unsigned)strtoul(argv[1], NULL, 0) : 200;
    failed |= host_case("basic", case_basic, NULL);
    failed |= host_case("retry-without-eviction", case_retry, NULL);
    failed |= host_case("prediction-alignment", case_prediction, NULL);
    failed |= host_case("twins", case_twins, &seeds);
    return failed;
}
