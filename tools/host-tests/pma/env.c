/*
 * Test environment for PMA, see env.h.
 *
 * The scrubber model keeps the work list of the real one (mem_scrub.c) in
 * the order it was submitted: scrubSubmitPages() appends one item per page,
 * the copy engine finishes items oldest first (env_scrub_finish(), or at
 * once with scrubImmediate), scrubCheck() hands back the finished items at
 * the head, and scrubCheckAndWaitForSize() finishes and hands back items
 * from the head until they cover more than the pages asked for, as the real
 * one does. An item stays in the list, and counts in scrubListSize, until it
 * is handed back.
 *
 * The eviction model stands for UVM: the range callback frees every
 * unpinned frame in the range with pmaFreePages(), as UVM does with the
 * chunks it evicted, and fails if a frame in the range is pinned.
 *
 * SPDX-License-Identifier: MIT
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "env.h"
#include "os/os.h"

static PmaSys *cur;

#define ENTER(sys) PmaSys *env_prev_ = cur; cur = (sys)
#define LEAVE()    cur = env_prev_

static void
env_fail(const char *what)
{
    fprintf(stderr, "FAIL: %s\n", what);
    abort();
}

/* ---- OS layer ---------------------------------------------------------- */

static NvU64 fakeClockNs;

NV_STATUS osGetPerformanceCounter(NvU64 *pNs) { *pNs = (fakeClockNs += 1000); return NV_OK; }
NV_STATUS osSchedule(void) { return NV_OK; }
NvU8 osGetPageShift(void) { return 12; }
NvU32 osGetPageRefcount(NvU64 addr) { (void)addr; env_fail("NUMA path reached (osGetPageRefcount)"); return 0; }
NvU32 osCountTailPages(NvU64 addr) { (void)addr; env_fail("NUMA path reached (osCountTailPages)"); return 0; }
void osAllocReleasePage(NvU64 addr, NvU32 n) { (void)addr; (void)n; env_fail("NUMA path reached (osAllocReleasePage)"); }
NV_STATUS osOfflinePageAtAddress(NvU64 a) { (void)a; env_fail("page offlining reached"); return NV_ERR_NOT_SUPPORTED; }
void osGetNumaMemoryUsage(NvS32 id, NvU64 *f, NvU64 *t) { (void)id; (void)f; (void)t; env_fail("NUMA path reached (osGetNumaMemoryUsage)"); }

NV_STATUS
pmaNumaAllocate(PMA *pPma, NvLength allocationCount, NvU64 pageSize,
                PMA_ALLOCATION_OPTIONS *allocationOptions, NvU64 *pPages)
{
    (void)pPma; (void)allocationCount; (void)pageSize; (void)allocationOptions; (void)pPages;
    env_fail("NUMA allocation reached");
    return NV_ERR_NOT_SUPPORTED;
}

void
pmaNumaFreeInternal(PMA *pPma, NvU64 *pPages, NvU64 pageCount, NvU64 size, NvU32 flag)
{
    (void)pPma; (void)pPages; (void)pageCount; (void)size; (void)flag;
    env_fail("NUMA free reached");
}

/* ---- Counters of the series (nv-vram-pressure.h) ------------------------ */

void NV_API_CALL os_vram_pressure_event(NvU32 event, NvU64 bytes) { (void)event; (void)bytes; }
void NV_API_CALL os_pma_nomem_event(NvU64 ns) { (void)ns; }
void NV_API_CALL os_pma_evict_event(NvU64 ns, NvBool ok) { (void)ns; (void)ok; }
void NV_API_CALL os_pma_evict_helper_event(NvU32 event) { (void)event; }
/* Weak: a test that reads the trace of failures defines its own */
__attribute__((weak)) void NV_API_CALL os_pma_contig_fail_trace(const nv_pma_alloc_trace_t *t) { (void)t; }
void NV_API_CALL os_pma_lock_wait_event(NvU64 ns) { (void)ns; }

NvU32 env_init_flags;
NvU64 env_base_frame;

NvBool
env_localized(PmaSys *sys, NvU64 frame)
{
    frame -= sys->baseFrame;
    return (sys->pPma->pMapInfo->pmaMapReadLocalizationStatus(sys->pPma->pRegions[frame / sys->stride],
                                                              frame % sys->stride) &
            LOCALIZATION_STATE_IS_LOCALIZED) != 0;
}

void
env_localize(PmaSys *sys, NvU64 frame)
{
    ENTER(sys);
    frame -= sys->baseFrame;
    portSyncSpinlockAcquire(sys->pPma->pPmaLock);
    sys->pPma->pMapInfo->pmaMapChangeLocalizationState(sys->pPma->pRegions[frame / sys->stride],
                                                       frame % sys->stride,
                                                       LOCALIZATION_STATE_IS_LOCALIZED,
                                                       LOCALIZATION_STATE_IS_LOCALIZED);
    portSyncSpinlockRelease(sys->pPma->pPmaLock);
    LEAVE();
}

/* Declared only by trees that have them; unused otherwise */
NvU64 env_from_top_bytes;
void NV_API_CALL os_pma_alloc_latency(const nv_pma_alloc_trace_t *t, NvU64 ns, NvBool ok)
{
    (void)t; (void)ns; (void)ok;
}
NvBool NV_API_CALL os_pma_from_top(NvU64 bytes)
{
    return env_from_top_bytes != 0 && bytes >= env_from_top_bytes;
}
NvU64 env_from_top_events[2];
NvU64 env_from_top_skips[8];
void NV_API_CALL os_pma_from_top_event(NvBool failed) { env_from_top_events[!!failed]++; }
void NV_API_CALL os_pma_from_top_skip_event(NvU32 reason);
void NV_API_CALL os_pma_from_top_skip_event(NvU32 reason) { env_from_top_skips[reason & 7]++; }
/* nv_pma_small_best_fit below env_best_fit_below bytes (0: off) */
NvU64 env_best_fit_below;
NvU64 env_best_fit_events[4];
NvBool NV_API_CALL os_pma_small_best_fit(NvU64 bytes);
NvBool NV_API_CALL os_pma_small_best_fit(NvU64 bytes)
{
    return env_best_fit_below != 0 && bytes < env_best_fit_below;
}
void NV_API_CALL os_pma_best_fit_event(NvU32 event);
void NV_API_CALL os_pma_best_fit_event(NvU32 event) { env_best_fit_events[event & 3]++; }
/* nv_pma_small_reserve_mb and nv_pma_small_max_kb, in bytes */
NvU64 env_reserve_bytes, env_small_max_bytes;
NvU64 env_reserve_events[8];
NvBool NV_API_CALL os_pma_small_reserve(NvU64 bytes, NvU64 *pReserveBytes, NvBool *pSmall);
NvBool NV_API_CALL os_pma_small_reserve(NvU64 bytes, NvU64 *pReserveBytes, NvBool *pSmall)
{
    *pReserveBytes = env_reserve_bytes;
    *pSmall = bytes <= env_small_max_bytes;
    return env_reserve_bytes != 0;
}
void NV_API_CALL os_pma_reserve_event(NvU32 event);
void NV_API_CALL os_pma_reserve_event(NvU32 event) { env_reserve_events[event & 7]++; }
void NV_API_CALL os_pma_reserve_usage(NvU64 bytes);
void NV_API_CALL os_pma_reserve_usage(NvU64 bytes) { (void)bytes; }
#if defined(NV_PMA_TRACE_MAGIC) && NV_PMA_TRACE_MAGIC == 0x3252545f414d504eULL
/* Trace format TR2: the page list */
void NV_API_CALL os_pma_trace_event(NvU32 kind, const NvU64 *pages, NvU64 count,
                                    NvU64 page_size, NvU64 alignment,
                                    NvBool contig, NvU32 flags, NvU32 status)
{
    (void)kind; (void)pages; (void)count; (void)page_size; (void)alignment;
    (void)contig; (void)flags; (void)status;
}
#else
void NV_API_CALL os_pma_trace_event(NvU32 kind, NvU64 addr, NvU64 count, NvU64 page_size,
                                    NvU64 alignment, NvU32 flags, NvU32 status)
{
    (void)kind; (void)addr; (void)count; (void)page_size; (void)alignment;
    (void)flags; (void)status;
}
#endif

/* //@ hook no-run-off */
int
host_hook_norun_off(void)
{
    return cur != NULL && cur->hookNoRunOff;
}

void NV_API_CALL
os_pma_contig_fail_event(NvU64 bytes, NvU64 page_size, NvU32 flags, NvU64 largest_free,
                         NvU64 free_bytes, NvBool evict_cb, NvU64 fail_ns)
{
    (void)page_size; (void)flags; (void)evict_cb; (void)fail_ns;
    if (cur == NULL)
        return;
    cur->cfCount++;
    cur->cfBytes = bytes;
    cur->cfLargestFree = largest_free;
    cur->cfFreeBytes = free_bytes;
    /* As pma_contig_fail in os-interface.c counts them */
    if (free_bytes >= bytes && largest_free < bytes)
        cur->cfFragFail++;
}

void NV_API_CALL
os_pma_cheap_event(NvU32 event)
{
    if (cur == NULL || event >= NV_PMA_CHEAP_EVENT_COUNT)
        env_fail("cheap event outside a system call");
    cur->cheap[event]++;
#if HOST_HOOK_NO_RUN_OFF
    /*
     * The twins compare a skipped wait with the wait: a free injected after
     * the skip has no counterpart in the system that waits. Hold it back to
     * after the call.
     */
    if (event == NV_PMA_CHEAP_SCRUB1_SKIPPED_NORUN && cur->injectFn != NULL)
        cur->injectAt = ~0u;
#endif
}

/* ---- Scrubber model ---------------------------------------------------- */

static void
scrub_remove_head(OBJMEMSCRUB *s, NvLength n)
{
    memmove(&s->items[0], &s->items[n], (s->scrubListSize - n) * sizeof(s->items[0]));
    memmove(&s->done[0], &s->done[n], (s->scrubListSize - n) * sizeof(s->done[0]));
    s->scrubListSize -= n;
}

static PSCRUB_NODE
scrub_take_head(OBJMEMSCRUB *s, NvLength n)
{
    PSCRUB_NODE pList = malloc(sizeof(SCRUB_NODE) * (n ? n : 1));

    memcpy(pList, s->items, n * sizeof(SCRUB_NODE));
    scrub_remove_head(s, n);
    return pList;
}

NV_STATUS
scrubSubmitPages(OBJMEMSCRUB *s, NvU64 chunkSize, NvU64 *pages, NvU64 pageCount,
                 PSCRUB_NODE *ppList, NvU64 *pSize, NvU32 flags)
{
    NvU64 i;

    (void)flags;
    *ppList = NULL;
    *pSize = 0;
    if (cur != NULL && cur->submitFails)
        return NV_ERR_GENERIC;
    for (i = 0; i < pageCount; i++)
    {
        if (s->scrubListSize >= MAX_SCRUB_ITEMS)
            env_fail("scrubber model list full");
        s->items[s->scrubListSize].id = ++s->nextId;
        s->items[s->scrubListSize].base = pages[i];
        s->items[s->scrubListSize].size = chunkSize;
        s->done[s->scrubListSize] = (cur != NULL) && cur->scrubImmediate;
        s->scrubListSize++;
    }
    *ppList = NULL;
    *pSize = 0;
    return NV_OK;
}

NV_STATUS
scrubCheck(OBJMEMSCRUB *s, PSCRUB_NODE *ppList, NvU64 *pSize)
{
    NvLength n = 0;

    while (n < s->scrubListSize && s->done[n])
        n++;
    *ppList = n ? scrub_take_head(s, n) : NULL;
    *pSize = n;
    return NV_OK;
}

NV_STATUS
scrubWaitPages(OBJMEMSCRUB *s, NvU64 chunkSize, NvU64 *pages, NvU32 pageCount)
{
    NvLength i, last = 0;
    NvBool found = NV_FALSE;
    NvU32 p;

    for (i = 0; i < s->scrubListSize; i++)
    {
        for (p = 0; p < pageCount; p++)
        {
            if (s->items[i].base < pages[p] + chunkSize &&
                pages[p] < s->items[i].base + s->items[i].size)
            {
                last = i;
                found = NV_TRUE;
            }
        }
    }
    if (found)
    {
        for (i = 0; i <= last; i++)
            s->done[i] = NV_TRUE;
    }
    return NV_OK;
}

NV_STATUS
scrubWaitForAll(OBJMEMSCRUB *s)
{
    NvLength i;

    for (i = 0; i < s->scrubListSize; i++)
        s->done[i] = NV_TRUE;
    return NV_OK;
}

NV_STATUS
scrubCheckAndWaitForSize(OBJMEMSCRUB *s, NvU64 numPages, NvU64 pageSize,
                         PSCRUB_NODE *ppList, NvU64 *pSize)
{
    NvLength n = 0, i;
    NvU64 pagesSeen = 0;

    *ppList = NULL;
    *pSize = 0;
    if (cur != NULL)
    {
        cur->waitCalls++;
        cur->waitPages = numPages;
        cur->waitPageSize = pageSize;
    }
    for (; n < s->scrubListSize && pagesSeen <= numPages; n++)
        pagesSeen += s->items[n].size / pageSize;
    if (n == 0)
        return NV_ERR_NO_MEMORY;
    for (i = 0; i < n; i++)
        s->done[i] = NV_TRUE;
    *ppList = scrub_take_head(s, n);
    *pSize = n;
    return NV_OK;
}

void
env_scrub_finish(PmaSys *sys, int n)
{
    NvLength i;

    for (i = 0; i < sys->pScrub->scrubListSize && (n < 0 || n > 0); i++)
    {
        if (!sys->pScrub->done[i])
        {
            sys->pScrub->done[i] = NV_TRUE;
            if (n > 0)
                n--;
        }
    }
}

void
env_wait_like(PmaSys *sys, NvU64 pages, NvU64 pageSize)
{
    PSCRUB_NODE pList = NULL;
    NvU64 count = 0;
    ENTER(sys);

    if (scrubCheckAndWaitForSize(sys->pScrub, pages, pageSize, &pList, &count) == NV_OK &&
        count > 0)
        pmaClearScrubbedPages(sys->pPma, pList, count);
    free(pList);
    LEAVE();
}

void
env_collect(PmaSys *sys)
{
    PSCRUB_NODE pList = NULL;
    NvU64 count = 0;
    ENTER(sys);

    if (sys->pScrub != NULL && scrubCheck(sys->pScrub, &pList, &count) == NV_OK && count > 0)
        pmaClearScrubbedPages(sys->pPma, pList, count);
    free(pList);
    LEAVE();
}

/* ---- Eviction model ---------------------------------------------------- */

static NV_STATUS
env_evict_pages_cb(void *ctx, NvU64 pageSize, NvU64 *pPages, NvU32 count,
                   NvU64 physBegin, NvU64 physEnd, MEMORY_PROTECTION prot)
{
    PmaSys *sys = ctx;

    (void)prot;
    /*
     * Discontiguous eviction is not modelled: fail it. UVM evicts root
     * chunks of its own choice within [physBegin, physEnd], not the pages
     * PMA lists, so note the range the pages may come from.
     */
    sys->evictPagesCalls++;
    sys->evictPagesBegin = physBegin;
    sys->evictPagesEnd = physEnd;
    if (sys->evictFails || !sys->evictPagesModel)
        return NV_ERR_NO_MEMORY;
    /*
     * As UVM: take whole 2 MiB root chunks, the lowest within the range
     * whose frames are all unpinned, and hand out their pages. Only for
     * requests that fill whole chunks, and the test must forget the
     * allocations the chunks belonged to.
     */
    {
        NvU64 chunk = _PMA_2MB / FRAME, fpp = pageSize / FRAME, done = 0, c, f;

        if ((NvU64)count * fpp % chunk != 0)
            return NV_ERR_NO_MEMORY;
        for (c = (physBegin / FRAME + chunk - 1) / chunk * chunk;
             done < count && (c + chunk) * FRAME - 1 <= physEnd; c += chunk)
        {
            for (f = c; f < c + chunk; f++)
                if ((env_frame(sys, f) & STATE_MASK) != STATE_UNPIN)
                    break;
            if (f != c + chunk)
                continue;
            for (f = c; f < c + chunk; f++)
                sys->owner[f] = 0;
            for (f = c; f < c + chunk && done < count; f += fpp)
                pPages[done++] = f * FRAME;
        }
        return done == count ? NV_OK : NV_ERR_NO_MEMORY;
    }
}

static NV_STATUS
env_evict_range_cb(void *ctx, NvU64 physBegin, NvU64 physEnd, MEMORY_PROTECTION prot)
{
    PmaSys *sys = ctx;
    NvU64 f;

    (void)prot;
    sys->evictCalls++;
    if (sys->evictFails)
        return NV_ERR_NO_MEMORY;

    for (f = physBegin / FRAME; f <= physEnd / FRAME; f++)
    {
        if ((env_frame(sys, f) & STATE_MASK) == STATE_PIN)
            return NV_ERR_BUSY_RETRY;
    }
    for (f = physBegin / FRAME; f <= physEnd / FRAME; f++)
    {
        if ((env_frame(sys, f) & STATE_MASK) == STATE_UNPIN)
        {
            NvU64 addr = f * FRAME;

            pmaFreePages(sys->pPma, &addr, 1, FRAME, 0);
            sys->owner[f] = 0;
        }
    }
    return NV_OK;
}

/* ---- Lock discipline --------------------------------------------------- */

/*
 * Every write to a regmap must hold the PMA lock: the scans read the maps
 * under it, and the free generation of the series relies on it.
 */
static void (*origChangeStateAttrib)(void *, NvU64, PMA_PAGESTATUS, PMA_PAGESTATUS);
static void (*origChangePageStateAttrib)(void *, NvU64, NvU64, PMA_PAGESTATUS, PMA_PAGESTATUS);
static void (*origChangeBlockStateAttrib)(void *, NvU64, NvU64, PMA_PAGESTATUS, PMA_PAGESTATUS);

static void
check_locked(void)
{
    if (cur == NULL || !cur->pPma->pPmaLock->held)
        env_fail("regmap written without the PMA lock");
}

static void
wrapChangeStateAttrib(void *m, NvU64 f, PMA_PAGESTATUS s, PMA_PAGESTATUS w)
{
    check_locked();
    origChangeStateAttrib(m, f, s, w);
}

static void
wrapChangePageStateAttrib(void *m, NvU64 f, NvU64 ps, PMA_PAGESTATUS s, PMA_PAGESTATUS w)
{
    check_locked();
    origChangePageStateAttrib(m, f, ps, s, w);
}

static void
wrapChangeBlockStateAttrib(void *m, NvU64 f, NvU64 n, PMA_PAGESTATUS s, PMA_PAGESTATUS w)
{
    check_locked();
    origChangeBlockStateAttrib(m, f, n, s, w);
}

static void
env_release_hook(PORT_SPINLOCK *l)
{
    PmaSys *sys = cur;
    EnvInjectFn fn;

    if (sys == NULL || sys->injectFn == NULL || l != sys->pPma->pPmaLock)
        return;
    if (++sys->releases != sys->injectAt)
        return;

    fn = sys->injectFn;
    sys->injectFn = NULL;
    fn(sys, sys->injectArg);
    /* After fn: the env_* calls it makes start their own count. */
    sys->injected = NV_TRUE;
    sys->releases = sys->injectAt;
    cur = sys;
}

/* ---- Systems ----------------------------------------------------------- */

void
env_create(PmaSys *sys, const char *name, NvU64 frames, NvBool scrubOnFree)
{
    env_create_regions(sys, name, frames, scrubOnFree, 1);
}

void
env_create_regions(PmaSys *sys, const char *name, NvU64 frames, NvBool scrubOnFree,
                   NvU32 regions)
{
    PMA_REGION_DESCRIPTOR desc = { 0 };
    NvU32 r;
    ENTER(sys);

    memset(sys, 0, sizeof(*sys));
    cur = sys;
    sys->name = name;
    sys->frames = frames;
    sys->baseFrame = env_base_frame;
    sys->scrubOnFree = scrubOnFree;
    sys->regions = regions;
    /* Regions start 64 MiB apart, or at the next 64 MiB boundary after a larger one */
    sys->stride = (regions > 1) ?
        (frames / regions + PMA_LOCALIZED_MEMORY_RESERVE_FRAMES - 1) /
        PMA_LOCALIZED_MEMORY_RESERVE_FRAMES * PMA_LOCALIZED_MEMORY_RESERVE_FRAMES : frames;
    if (frames > ENV_MAX_FRAMES || regions == 0 || frames % regions != 0 ||
        sys->stride < frames / regions ||
        sys->baseFrame + sys->stride * (regions - 1) + frames / regions > ENV_ADDR_FRAMES)
        env_fail("too many frames");

    host_spinlock_release_hook = env_release_hook;

    if (pmaInitialize(&sys->pPma, (scrubOnFree ? PMA_INIT_SCRUB_ON_FREE : PMA_INIT_NONE) |
                                  env_init_flags) != NV_OK)
        env_fail("pmaInitialize");

    origChangeStateAttrib = sys->pPma->pMapInfo->pmaMapChangeStateAttrib;
    origChangePageStateAttrib = sys->pPma->pMapInfo->pmaMapChangePageStateAttrib;
    origChangeBlockStateAttrib = sys->pPma->pMapInfo->pmaMapChangeBlockStateAttrib;
    sys->pPma->pMapInfo->pmaMapChangeStateAttrib = wrapChangeStateAttrib;
    sys->pPma->pMapInfo->pmaMapChangePageStateAttrib = wrapChangePageStateAttrib;
    sys->pPma->pMapInfo->pmaMapChangeBlockStateAttrib = wrapChangeBlockStateAttrib;

    for (r = 0; r < regions; r++)
    {
        desc.base = (sys->baseFrame + r * sys->stride) * FRAME;
        desc.limit = desc.base + (frames / regions) * FRAME - 1;
        desc.performance = 1;
        desc.bSupportCompressed = NV_TRUE;
        desc.bSupportISO = NV_TRUE;
        desc.bProtected = NV_FALSE;
        if (pmaRegisterRegion(sys->pPma, r, NV_FALSE, &desc, 0, NULL) != NV_OK)
            env_fail("pmaRegisterRegion");
    }

    if (scrubOnFree)
    {
        sys->pScrub = calloc(1, sizeof(*sys->pScrub));
        if (pmaRegMemScrub(sys->pPma, sys->pScrub) != NV_OK)
            env_fail("pmaRegMemScrub");
    }
    LEAVE();
}

void
env_destroy(PmaSys *sys)
{
    ENTER(sys);
    if (sys->pScrub != NULL)
        pmaUnregMemScrub(sys->pPma);
    pmaDestroy(sys->pPma);
    free(sys->pScrub);
    sys->pPma = NULL;
    sys->pScrub = NULL;
    LEAVE();
}

void
env_register_eviction(PmaSys *sys)
{
    ENTER(sys);
    if (pmaRegisterEvictionCb(sys->pPma, env_evict_pages_cb, env_evict_range_cb, sys) != NV_OK)
        env_fail("pmaRegisterEvictionCb");
    LEAVE();
}

static void
env_call_begin(PmaSys *sys)
{
    sys->releases = 0;
    sys->injected = NV_FALSE;
}

NV_STATUS
env_alloc(PmaSys *sys, NvU32 id, NvLength count, NvU64 pageSize, NvU32 flags,
          NvU64 align, NvU64 *pPages)
{
    PMA_ALLOCATION_OPTIONS opts = { 0 };

    opts.flags = flags;
    if (align != 0)
    {
        opts.flags |= PMA_ALLOCATE_FORCE_ALIGNMENT;
        opts.alignment = align;
    }
    return env_alloc_opts(sys, id, count, pageSize, &opts, pPages);
}

NV_STATUS
env_alloc_opts(PmaSys *sys, NvU32 id, NvLength count, NvU64 pageSize,
               PMA_ALLOCATION_OPTIONS *pOpts, NvU64 *pPages)
{
    PMA_ALLOCATION_OPTIONS opts = *pOpts;
    NvU32 flags = opts.flags;
    NV_STATUS status;
    NvLength i;
    NvU64 f;
    ENTER(sys);

    env_call_begin(sys);
    status = pmaAllocatePages(sys->pPma, count, pageSize, &opts, pPages);
    sys->lastAllocated = 0;
    if (status == NV_OK)
    {
        if (flags & PMA_ALLOCATE_ALLOW_PARTIAL)
            count = opts.numPagesAllocated;
        /* PMA returns only the base of a contiguous run: list every page. */
        if (flags & PMA_ALLOCATE_CONTIGUOUS)
            for (i = 1; i < count; i++)
                pPages[i] = pPages[0] + i * pageSize;
        sys->lastAllocated = count;
        for (i = 0; i < count; i++)
        {
            for (f = pPages[i] / FRAME; f < (pPages[i] + pageSize) / FRAME; f++)
            {
                if (sys->owner[f] != 0)
                {
                    fprintf(stderr, "%s: frame %llu of allocation %u is owned by %u\n", sys->name,
                            (unsigned long long)f, id, sys->owner[f]);
                    env_fail("allocator handed out a frame that is in use");
                }
                sys->owner[f] = id;
            }
        }
    }
    LEAVE();
    return status;
}

void
env_free(PmaSys *sys, NvU64 *pPages, NvLength count, NvU64 pageSize, NvU32 flag)
{
    NvLength i;
    NvU64 f;
    ENTER(sys);

    env_call_begin(sys);
    for (i = 0; i < count; i++)
        for (f = pPages[i] / FRAME; f < (pPages[i] + pageSize) / FRAME; f++)
            sys->owner[f] = 0;
    pmaFreePages(sys->pPma, pPages, count, pageSize, flag);
    LEAVE();
}

NV_STATUS
env_pin(PmaSys *sys, NvU64 *pPages, NvLength count, NvU64 pageSize)
{
    NV_STATUS status;
    ENTER(sys);

    env_call_begin(sys);
    status = pmaPinPages(sys->pPma, pPages, count, pageSize);
    LEAVE();
    return status;
}

PMA_PAGESTATUS
env_frame(PmaSys *sys, NvU64 frame)
{
    frame -= sys->baseFrame;
    return pmaRegmapRead(sys->pPma->pRegions[frame / sys->stride], frame % sys->stride, NV_TRUE);
}

NvU64
env_nth_frame(PmaSys *sys, NvU64 n)
{
    NvU64 per = sys->frames / sys->regions;

    return sys->baseFrame + (n / per) * sys->stride + n % per;
}

void
env_inject(PmaSys *sys, unsigned at, EnvInjectFn fn, void *arg)
{
    sys->injectAt = at;
    sys->injectFn = fn;
    sys->injectArg = arg;
}

NvBool
env_inject_flush(PmaSys *sys)
{
    EnvInjectFn fn = sys->injectFn;

    if (fn == NULL)
        return NV_FALSE;
    sys->injectFn = NULL;
    fn(sys, sys->injectArg);
    return NV_TRUE;
}

NvBool
env_same_state(PmaSys *a, PmaSys *b, char *why, size_t whyLen)
{
    NvU64 f;
    NvLength i;

    if (a->frames != b->frames)
    {
        snprintf(why, whyLen, "different sizes");
        return NV_FALSE;
    }
    for (f = 0; f < a->frames; f++)
    {
        PMA_PAGESTATUS sa = env_frame(a, env_nth_frame(a, f));
        PMA_PAGESTATUS sb = env_frame(b, env_nth_frame(b, f));

        if (sa != sb)
        {
            snprintf(why, whyLen, "frame %llu: %s 0x%x, %s 0x%x",
                     (unsigned long long)f, a->name, sa, b->name, sb);
            return NV_FALSE;
        }
    }
    if ((a->pScrub == NULL) != (b->pScrub == NULL))
    {
        snprintf(why, whyLen, "scrubber present in one system only");
        return NV_FALSE;
    }
    if (a->pScrub != NULL)
    {
        if (a->pScrub->scrubListSize != b->pScrub->scrubListSize)
        {
            snprintf(why, whyLen, "scrub work: %s %lu items, %s %lu",
                     a->name, (unsigned long)a->pScrub->scrubListSize,
                     b->name, (unsigned long)b->pScrub->scrubListSize);
            return NV_FALSE;
        }
        for (i = 0; i < a->pScrub->scrubListSize; i++)
        {
            if (a->pScrub->items[i].base != b->pScrub->items[i].base ||
                a->pScrub->items[i].size != b->pScrub->items[i].size ||
                a->pScrub->done[i] != b->pScrub->done[i])
            {
                snprintf(why, whyLen, "scrub work item %lu differs", (unsigned long)i);
                return NV_FALSE;
            }
        }
    }
    return NV_TRUE;
}

void
env_dump(PmaSys *sys)
{
    NvU64 f;

    fprintf(stderr, "%s: ", sys->name);
    for (f = 0; f < sys->frames; f++)
    {
        PMA_PAGESTATUS s = env_frame(sys, env_nth_frame(sys, f));

        if (f != 0 && f % (sys->frames / sys->regions) == 0)
            fputc('|', stderr);
        char c = ((s & STATE_MASK) == STATE_PIN) ? 'P' :
                 ((s & STATE_MASK) == STATE_UNPIN) ? 'u' : '.';

        if (s & ATTRIB_SCRUBBING)
            c = (c == '.') ? 's' : 'S';
        if (s & ATTRIB_EVICTING)
            c = 'E';
        fputc(c, stderr);
    }
    fprintf(stderr, "  (P pinned, u unpinned, . free, s scrubbing, E evicting)\n");
}
