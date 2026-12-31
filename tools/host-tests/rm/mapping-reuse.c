/*
 * The mapping reuse database of the RM (mapping_reuse.c), as the dynamic
 * BAR1 mappings use it: the real library on the real map container, with a
 * model of the BAR1 address space behind its map and unmap callbacks.
 *
 * The model follows kbusMapFbAperture_GM107() and its callbacks: the map
 * callback places a physical range in free BAR1 pages, first fit, and halves
 * the piece size when that fails unless one range is required; it undoes
 * only the piece whose registration failed. The unmap callback frees one
 * whole mapping, like dmaFreeMapping(), so a range it gets must be exactly
 * one mapping. kbusUnmapFbAperture_GM107() unmaps the ranges a map returned,
 * one by one.
 *
 * Random maps of four alloc contexts, with and without reuse, single range
 * and discontiguous, with injected failures of every allocation and of BAR1
 * space, and unmaps of earlier results. After every step:
 *
 *  - a BAR1 page is mapped exactly while a result that holds it is live,
 *    and maps the physical page of the context that result asked for;
 *  - every tracked entry is mapped as recorded, holds one reference per live
 *    result that returned it, and the entries of a context do not overlap;
 *  - a context has a physical map only while it has tracked entries;
 *  - a failed map returns an empty area and changes nothing.
 *
 * At the end all results are unmapped: BAR1 is empty, the database holds no
 * entries and no physical maps, and nothing it allocated is left.
 *
 * Not covered: "mapping_reuse: release untracked VA when unmap stops at a
 * foreign entry". Its case needs an unmap range that holds a tracked entry
 * and then more, and the BAR1 code never asks for one: each range it unmaps
 * is one range a map returned, and the unmap callback could free only one
 * mapping anyway. The code before that patch passes this test.
 *
 * usage: mapping-reuse [seeds [steps]]   (exit 0 = all checks pass)
 *
 * SPDX-License-Identifier: MIT
 */
//@ covers "mapping_reuse: drop per-context physical maps once they are empty"
//@ covers "nvidia: don't assert or leak a reference when a BAR1 mapping fails"
//@ requires src/nvidia/src/libraries/mapping_reuse/mapping_reuse.c "_reusemappingdbPutPhysicalMap"
//@ unit src/nvidia/src/libraries/mapping_reuse/mapping_reuse.c
//@ unit src/nvidia/src/libraries/containers/map.c
//@ mutant hit-ref-before-alloc src/nvidia/src/libraries/mapping_reuse/mapping_reuse.c "                        pMemoryArea->pRanges = PORT_ALLOC(pReuseMappingDb->pAllocator, sizeof(MemoryRange));" "                        pEntry->refCount++;\n                        pMemoryArea->pRanges = PORT_ALLOC(pReuseMappingDb->pAllocator, sizeof(MemoryRange));\n                        if (pMemoryArea->pRanges == NULL) return NV_ERR_NO_MEMORY;\n                        pEntry->refCount--;"
//@ mutant area-not-reset src/nvidia/src/libraries/mapping_reuse/mapping_reuse.c "    pMemoryArea->pRanges = NULL;\n    pMemoryArea->numRanges = 0;\n\n    // TODO" "    // TODO"
//@ mutant physical-map-kept src/nvidia/src/libraries/mapping_reuse/mapping_reuse.c "    if ((pPhysicalMap != NULL) && (mapCount(pPhysicalMap) == 0))" "    if (0)"
//@ mutant physical-map-for-untracked src/nvidia/src/libraries/mapping_reuse/mapping_reuse.c "    if (bAddToMap && (pPhysicalMap == NULL))" "    if (pPhysicalMap == NULL)"
//@ mutant failed-map-not-undone src/nvidia/src/libraries/mapping_reuse/mapping_reuse.c "        pReuseMappingDb->pUnmapCb(pReuseMappingDb->pGlobalCtx, pAllocCtx,\n            mrangeMake(token.pList->newMappingNode.virtualOffset, token.pList->size));" ""
//@ mutant unmap-before-last-ref src/nvidia/src/libraries/mapping_reuse/mapping_reuse.c "        if (pEntry->refCount == 0)" "        if (pEntry->refCount <= 1)"
//@ mutant untracked-not-released src/nvidia/src/libraries/mapping_reuse/mapping_reuse.c "    if (unmapLimit > curOffset)" "    if (0)"
//@ mutant inexact-hit src/nvidia/src/libraries/mapping_reuse/mapping_reuse.c "if (physRange.start == range.start && physRange.size == range.size)" "if (physRange.start == range.start)"
//@ mutant intersecting-tracked src/nvidia/src/libraries/mapping_reuse/mapping_reuse.c "                    bAddToMap = NV_FALSE;" ""
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "mapping_reuse/mapping_reuse.h"

#define PAGE        0x10000ULL
#define VA_PAGES    48          /* BAR1 pages */
#define PHYS_PAGES  32          /* pages of each context's memory */
#define CTXS        4
#define MAX_LIVE    64

static unsigned long step_no;

#define CHECK(c, ...)                                                       \
    do {                                                                    \
        if (!(c)) {                                                         \
            fprintf(stderr, "FAIL step %lu: %s: ", step_no, #c);            \
            fprintf(stderr, __VA_ARGS__);                                   \
            fputc('\n', stderr);                                            \
            exit(1);                                                        \
        }                                                                   \
    } while (0)

static unsigned long
rnd(unsigned long n)
{
    return (unsigned long)random() % n;
}

/* BAR1 model: one record per page; a mapping is a run of pages with one id */
static struct
{
    unsigned int id;        /* 0 = free */
    void        *ctx;
    NvU64        phys;      /* physical page of the context */
} bar1[VA_PAGES];
static unsigned int next_id = 1;

static int ctx_obj[CTXS];   /* the alloc contexts, like Bar1MappingType */
static unsigned int bar1_fail_rate;     /* one in this many placements fails */

/* A result of a successful map, held until it is unmapped */
static struct
{
    void       *ctx;
    MemoryRange phys;
    MemoryArea  area;
} live[MAX_LIVE];
static unsigned int nlive;

static PORT_MEM_ALLOCATOR allocator;
static unsigned int alloc_fail_rate;    /* while set: one in this many allocations fails */

static int
fail_alloc(PORT_MEM_ALLOCATOR *pAlloc, NvLength length)
{
    (void)pAlloc;
    (void)length;
    return alloc_fail_rate != 0 && rnd(alloc_fail_rate) == 0;
}

static NvBool
place(NvU64 pages, NvU64 *pFirst)
{
    NvU64 i, run = 0;

    if (bar1_fail_rate != 0 && rnd(bar1_fail_rate) == 0)
        return NV_FALSE;
    for (i = 0; i < VA_PAGES; i++)
    {
        run = bar1[i].id ? 0 : run + 1;
        if (run == pages)
        {
            *pFirst = i + 1 - pages;
            return NV_TRUE;
        }
    }
    return NV_FALSE;
}

/* Model of _kbusInternalBar1Map() */
static NV_STATUS
model_map(void *pGlobalCtx, void *pAllocCtx, MemoryRange physRange, NvU64 cachingFlags,
          void *pToken, ReuseMappingDbAddMappingCallback fn)
{
    NvU64 cur = physRange.size;

    (void)pGlobalCtx;
    while (physRange.size != 0)
    {
        NvU64 first, i;
        unsigned int id;
        NV_STATUS status;

        cur = cur < physRange.size ? cur : physRange.size;
        if (!place(cur / PAGE, &first))
        {
            if (cur == PAGE || (cachingFlags & REUSE_MAPPING_DB_MAP_FLAGS_SINGLE_RANGE))
                return NV_ERR_NO_MEMORY;
            cur = ((cur / PAGE + 1) / 2) * PAGE;
            continue;
        }
        id = next_id++;
        for (i = 0; i < cur / PAGE; i++)
        {
            bar1[first + i].id = id;
            bar1[first + i].ctx = pAllocCtx;
            bar1[first + i].phys = physRange.start / PAGE + i;
        }
        status = fn(pToken, physRange.start, first * PAGE, cur);
        if (status != NV_OK)
        {
            // Only the newest piece; the library unmaps the others
            for (i = 0; i < cur / PAGE; i++)
                bar1[first + i].id = 0;
            return status;
        }
        physRange.start += cur;
        physRange.size -= cur;
    }
    return NV_OK;
}

/* Model of _kbusInternalBar1Unmap(): frees the mapping at the start */
static void
model_unmap(void *pGlobalCtx, void *pAllocCtx, MemoryRange virtRange)
{
    NvU64 first = virtRange.start / PAGE, pages = virtRange.size / PAGE, i;
    unsigned int id;

    (void)pGlobalCtx;
    CHECK(virtRange.start % PAGE == 0 && virtRange.size % PAGE == 0 && pages != 0 &&
          first + pages <= VA_PAGES, "unmap of [0x%llx, +0x%llx)",
          (unsigned long long)virtRange.start, (unsigned long long)virtRange.size);
    id = bar1[first].id;
    CHECK(id != 0, "unmap of BAR1 page %llu, which is not mapped", (unsigned long long)first);
    CHECK(first == 0 || bar1[first - 1].id != id,
          "unmap from BAR1 page %llu, inside a mapping", (unsigned long long)first);
    for (i = 0; i < pages; i++)
        CHECK(bar1[first + i].id == id, "unmap of BAR1 pages %llu+%llu covers more than one mapping",
              (unsigned long long)first, (unsigned long long)pages);
    CHECK(first + pages == VA_PAGES || bar1[first + pages].id != id,
          "unmap of BAR1 pages %llu+%llu leaves the rest of the mapping",
          (unsigned long long)first, (unsigned long long)pages);
    CHECK(bar1[first].ctx == pAllocCtx, "unmap of BAR1 page %llu for another context",
          (unsigned long long)first);
    for (i = 0; i < pages; i++)
        bar1[first + i].id = 0;
}

static ReuseMappingDb db;

static void
check_state(void)
{
    static unsigned int held[VA_PAGES];
    unsigned int k, c, ctxs_with_entries = 0;
    NvU64 i, entries = 0;
    ReuseMappingDbEntry *e;

    memset(held, 0, sizeof(held));
    for (k = 0; k < nlive; k++)
    {
        NvU64 phys = live[k].phys.start / PAGE, r;

        for (r = 0; r < live[k].area.numRanges; r++)
        {
            MemoryRange vr = live[k].area.pRanges[r];

            for (i = vr.start / PAGE; i < mrangeLimit(vr) / PAGE; i++, phys++)
            {
                held[i]++;
                CHECK(bar1[i].id != 0 && bar1[i].ctx == live[k].ctx && bar1[i].phys == phys,
                      "result %u: BAR1 page %llu does not map page %llu of its context",
                      k, (unsigned long long)i, (unsigned long long)phys);
            }
        }
        CHECK(phys == mrangeLimit(live[k].phys) / PAGE, "result %u covers %llu pages, asked %llu",
              k, (unsigned long long)(phys - live[k].phys.start / PAGE),
              (unsigned long long)(live[k].phys.size / PAGE));
    }
    for (i = 0; i < VA_PAGES; i++)
        CHECK((bar1[i].id != 0) == (held[i] != 0), "BAR1 page %llu mapped %d, held by %u results",
              (unsigned long long)i, bar1[i].id != 0, held[i]);

    // Tracked entries
    for (e = mapFindGEQ(&db.virtualMap, 0); e != NULL; e = mapNext(&db.virtualMap, e))
    {
        NvU64 va = mapKey(&db.virtualMap, e);
        ReuseMappingDbPhysicalMap *pm = mapFind(&db.allocCtxPhysicalMap,
                                                (NvU64)e->trackingInfo.pAllocCtx);
        unsigned int refs = 0;

        entries++;
        CHECK(pm != NULL, "entry at BAR1 0x%llx has no physical map", (unsigned long long)va);
        for (i = 0; i < e->size / PAGE; i++)
            CHECK(bar1[va / PAGE + i].id != 0 &&
                  bar1[va / PAGE + i].ctx == e->trackingInfo.pAllocCtx &&
                  bar1[va / PAGE + i].phys == mapKey(pm, e) / PAGE + i,
                  "entry at BAR1 0x%llx does not match the mapping", (unsigned long long)va);
        for (k = 0; k < nlive; k++)
        {
            if (live[k].area.numRanges == 1 && live[k].area.pRanges[0].start == va)
            {
                CHECK(live[k].area.pRanges[0].size == e->size,
                      "result %u at BAR1 0x%llx has another size than its entry", k,
                      (unsigned long long)va);
                refs++;
            }
        }
        CHECK(e->refCount == refs, "entry at BAR1 0x%llx: %llu references, %u results hold it",
              (unsigned long long)va, (unsigned long long)e->refCount, refs);
    }
    CHECK(mapCount(&db.virtualMap) == entries, "virtual map counts %llu, %llu entries",
          (unsigned long long)mapCount(&db.virtualMap), (unsigned long long)entries);

    for (c = 0; c < CTXS; c++)
    {
        ReuseMappingDbPhysicalMap *pm = mapFind(&db.allocCtxPhysicalMap, (NvU64)&ctx_obj[c]);
        NvU64 end = 0, n = 0;

        if (pm == NULL)
            continue;
        ctxs_with_entries++;
        for (e = mapFindGEQ(pm, 0); e != NULL; e = mapNext(pm, e))
        {
            CHECK(e->trackingInfo.pAllocCtx == &ctx_obj[c], "context %u lists an entry of another", c);
            CHECK(mapKey(pm, e) >= end, "context %u: entries overlap at 0x%llx", c,
                  (unsigned long long)mapKey(pm, e));
            end = mapKey(pm, e) + e->size;
            n++;
        }
        CHECK(n != 0, "context %u keeps an empty physical map", c);
        entries -= n;
    }
    CHECK(entries == 0, "%llu entries are in no physical map", (unsigned long long)entries);
    CHECK(mapCount(&db.allocCtxPhysicalMap) == ctxs_with_entries,
          "%llu physical maps, %u of known contexts", (unsigned long long)mapCount(&db.allocCtxPhysicalMap),
          ctxs_with_entries);
}

static void
do_unmap(unsigned int k)
{
    NvU64 r;

    for (r = 0; r < live[k].area.numRanges; r++)
        reusemappingdbUnmap(&db, live[k].ctx, live[k].area.pRanges[r]);
    PORT_FREE(&allocator, live[k].area.pRanges);
    live[k] = live[--nlive];
}

static void
do_map(void)
{
    void *ctx;
    MemoryRange phys;
    MemoryArea area;
    NvU64 flags;
    NV_STATUS status;
    unsigned int k;
    unsigned long kind = rnd(8);

    if (nlive != 0 && rnd(2) == 0)
    {
        // The same range again, which a reused mapping serves
        k = (unsigned int)rnd(nlive);
        ctx = live[k].ctx;
        phys = live[k].phys;
    }
    else
    {
        NvU64 start = rnd(PHYS_PAGES), pages = 1 + rnd(8);

        if (start + pages > PHYS_PAGES)
            pages = PHYS_PAGES - start;
        ctx = &ctx_obj[rnd(CTXS)];
        phys = mrangeMake(start * PAGE, pages * PAGE);
    }
    // As kbusMapFbAperture_GM107() asks: reuse unless discontiguous
    flags = kind < 5 ? REUSE_MAPPING_DB_MAP_FLAGS_SINGLE_RANGE :
            kind < 6 ? REUSE_MAPPING_DB_MAP_FLAGS_SINGLE_RANGE | REUSE_MAPPING_DB_MAP_FLAGS_NO_REUSE :
                       REUSE_MAPPING_DB_MAP_FLAGS_NO_REUSE;

    memset(&area, 0xa5, sizeof(area));
    alloc_fail_rate = rnd(6) == 0 ? 1 + (unsigned int)rnd(4) : 0;
    bar1_fail_rate = rnd(8) == 0 ? 1 + (unsigned int)rnd(6) : 0;
    host_assert_expected = alloc_fail_rate != 0;
    status = reusemappingdbMap(&db, ctx, phys, &area, flags);
    host_assert_expected = 0;
    alloc_fail_rate = 0;
    bar1_fail_rate = 0;

    if (status != NV_OK)
    {
        CHECK(area.pRanges == NULL && area.numRanges == 0,
              "failed map (0x%x) returned an area of %llu ranges", status,
              (unsigned long long)area.numRanges);
        return;
    }
    CHECK(area.pRanges != NULL && area.numRanges != 0, "map returned no ranges");
    CHECK(nlive < MAX_LIVE, "too many results");
    live[nlive].ctx = ctx;
    live[nlive].phys = phys;
    live[nlive].area = area;
    nlive++;
}

static void
run_seed(unsigned int seed, unsigned long steps)
{
    unsigned int c;

    srandom(seed);
    memset(bar1, 0, sizeof(bar1));
    nlive = 0;
    host_port_alloc_fail = fail_alloc;
    reusemappingdbInit(&db, &allocator, NULL, model_map, model_unmap, NULL);
    for (step_no = 1; step_no <= steps; step_no++)
    {
        if (nlive != 0 && (nlive >= MAX_LIVE - 1 || rnd(5) < 2))
            do_unmap((unsigned int)rnd(nlive));
        else
            do_map();
        check_state();
    }
    while (nlive != 0)
    {
        do_unmap(nlive - 1);
        check_state();
    }
    for (c = 0; c < VA_PAGES; c++)
        CHECK(bar1[c].id == 0, "BAR1 page %u still mapped", c);
    CHECK(mapCount(&db.virtualMap) == 0 && mapCount(&db.allocCtxPhysicalMap) == 0,
          "%llu entries and %llu physical maps left", (unsigned long long)mapCount(&db.virtualMap),
          (unsigned long long)mapCount(&db.allocCtxPhysicalMap));
    reusemappingdbDestruct(&db);
    CHECK(allocator.live == 0, "%lu allocations left", allocator.live);
}

int
main(int argc, char **argv)
{
    unsigned int seeds = argc > 1 ? (unsigned int)atoi(argv[1]) : 300;
    unsigned long steps = argc > 2 ? strtoul(argv[2], NULL, 0) : 400;
    unsigned int seed;

    for (seed = 1; seed <= seeds; seed++)
        run_seed(seed, steps);
    printf("ok %u seeds of %lu steps, %lu expected assertions\n", seeds, steps,
           host_asserts_expected);
    return 0;
}
