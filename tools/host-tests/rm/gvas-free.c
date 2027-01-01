/*
 * Mappings that stay in a GPU VA block, and the loop that unmaps them when
 * the block is freed: the VA heap (eheap_old.c) and the mapping tree of
 * gpu_vaspace.c (gvaspaceMap(), gvaspaceUnmap(), the mapping insert and
 * remove with the split of a partial unmap, _gvaspaceInternalFree(),
 * gvaspaceFree()), cut out of the driver, on the real btree. The MMU walker
 * is a model of the page table entries of the VA space.
 *
 * _gvaspaceInternalFree() takes the first mapping of the block until there
 * is none and unmaps it; gvaspaceUnmap() returns nothing. An unmap that
 * leaves the mapping in the tree makes the loop take the same one forever,
 * with the RM locks held (upstream issue 1747: "NULL != pMemBlock" at
 * 70000 per second). The test stops a free after 64 more unmaps than the
 * block had mappings and reports it.
 *
 * Random VA reservations (at any or a fixed address), maps of any range of
 * a block, unmaps of a whole mapping, of a part of one or of any range,
 * extra references and frees, with failures where the driver can fail:
 * allocations (portMemAllocNonPaged()), the MMU walks of a map, an unmap and
 * a sparsify (page tables need video memory) and, where
 * SCENARIO asks for it, the walk context that every unmap takes. After
 * every step:
 *
 *  - every mapping lies in the block whose tree holds it, and that block is
 *    allocated, so gvaspaceUnmap() finds it by address;
 *  - the tree of every free block is empty, and a new block starts with an
 *    empty tree (no mapping is inherited from a block freed before);
 *  - a free ends.
 *
 * SCENARIO (environment): 0 (default) fails no walk context, 1 makes it fail
 * for good in one of four frees, 2 fails it now and then in every unmap.
 *
 * Before the random runs, fixed sequences: a free whose walk context fails
 * for good; and three blocks A|B|C with a mapping in B whose free fails,
 * then a block allocated exactly over B, or A freed into B's free range
 * and blocks allocated over the merged range, each mapped and freed again;
 * and a map and an unmap through the device of another GPU, as a client with
 * two GPUs can ask for when it names the VA space by its handle: the map
 * must add no node.
 *
 * usage: gvas-free [seeds [steps]]   (exit 0 = all checks pass)
 *
 * SPDX-License-Identifier: MIT
 */
//@ covers "fix(vas): propagate pre-walk errors to DMA"
//@ covers "nvidia: take every mapping node out when freeing a GPU VA block"
//@ requires src/nvidia/src/kernel/mem_mgr/gpu_vaspace.c "_gvaspaceMapNodeDrop"
//@ mutant stray-node-kept src/nvidia/src/kernel/mem_mgr/gpu_vaspace.c "            os_fix_hit_event(NV_FIX_HIT_GVAS_FREE_STRAY_NODE, mapHi - mapLo + 1);\n            _gvaspaceMapNodeDrop(pVASBlock, mapLo);" "            os_fix_hit_event(NV_FIX_HIT_GVAS_FREE_STRAY_NODE, mapHi - mapLo + 1);"
//@ mutant unmap-not-checked src/nvidia/src/kernel/mem_mgr/gpu_vaspace.c "        else if (gvaspaceUnmapChecked(pGVAS, pGpu, mapLo, mapHi) != NV_OK)" "        else if ((gvaspaceUnmap(pGVAS, pGpu, mapLo, mapHi), 0))"
//@ unit src/nvidia/src/libraries/containers/btree/btree.c
//@ unit src/nvidia/src/libraries/containers/eheap/eheap_old.c
//@ extract gvas src/nvidia/src/kernel/mem_mgr/gpu_vaspace.c _gvaspaceMappingInsert _gvaspaceMappingRemove gvaspaceMap_IMPL opt:gvaspaceUnmapChecked gvaspaceUnmap_IMPL opt:_gvaspaceMapNodeDrop _gvaspaceInternalFree gvaspaceFree_IMPL
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "nvos.h"
#include "nvmisc.h"
#if __has_include("nv-fix-hits.h")
#include "nv-fix-hits.h"
#endif
#include "containers/btree.h"
#include "containers/eheap_old.h"
#include "utils/nvprintf.h"
#include "utils/nvassert.h"
#include "nvport/nvport.h"

/* ---- Stand-ins for the RM types ---- */

#define RM_PAGE_SIZE 0x1000ULL
#define LEVEL_INFO   0
#define LEVEL_ERROR  1
#define VASPACE_FLAGS_BAR        NVBIT(0)
#define VASPACE_FLAGS_SPARSIFIED NVBIT(12)
#define VAS_EHEAP_OWNER_NVRM NvU32_BUILD('n','v','r','m')
#define BUS_FLUSH_VIDEO_MEMORY  1
#define BUS_FLUSH_SYSTEM_MEMORY 2
#define PTE_DOWNGRADE 0
#define DBG_BREAKPOINT() do { } while (0)
#define FOR_EACH_INDEX_IN_MASK(w, i, m) \
    { NvU64 host_m_ = (m); for ((i) = 0; (i) < (w); (i)++) { if (!(host_m_ & NVBIT64(i))) continue;
#define FOR_EACH_INDEX_IN_MASK_END } }

typedef struct OBJGPU { int unused; } OBJGPU;
typedef struct KernelBus KernelBus;
#define GPU_GET_KERNEL_BUS(pGpu) NULL
static void kbusFlush_HAL(OBJGPU *g, KernelBus *b, NvU32 f) { (void)g; (void)b; (void)f; }

typedef struct { NvU32 pageShift; } MMU_FMT_LEVEL;
typedef struct { const MMU_FMT_LEVEL *pLevelFmt; } MMU_MAP_TARGET;
typedef struct { MMU_FMT_LEVEL *pRoot; } GMMU_FMT;
typedef struct MMU_WALK { void *pUserCtx; } MMU_WALK;
typedef struct { MMU_WALK *pWalk; GMMU_FMT *pFmt; } GVAS_GPU_STATE;
typedef enum { VA_MANAGEMENT_FULL, VA_MANAGEMENT_PDES_ONLY } VA_MANAGEMENT;

typedef struct
{
    NvBool bReverse : 1;
    NvBool bPreferSysmemPageTables : 1;
    NvBool bExternallyManaged : 1;
    NvBool bLazy : 1;
    NvBool bSparse : 1;
    NvBool bClientAllocation : 1;
    NvBool bFixedAddressRange : 1;
    NvBool bFixedAddressAllocate : 1;
    NvBool bSkipTlbInvalidateOnFree : 1;
} VAS_ALLOC_FLAGS;
typedef struct { NvBool bRemap : 1; } VAS_MAP_FLAGS;

typedef struct                          /* as in g_gpu_vaspace_nvoc.h */
{
    NODE *pMapTree;
    NvU64 pageSizeLockMask;
    VAS_ALLOC_FLAGS flags;
    VA_MANAGEMENT management;
} GVAS_BLOCK, *PGVAS_BLOCK;

typedef struct OBJVASPACE { OBJGPU *pGpu; } OBJVASPACE;
typedef struct OBJGVASPACE
{
    OBJVASPACE vas;
    OBJEHEAP *pHeap;
    NvU32 flags;
} OBJGVASPACE;
#define staticCast(p, T) (&(p)->vas)

typedef struct MMU_WALK_USER_CTX
{
    OBJGVASPACE *pGVAS;
    OBJGPU *pGpu;
    GVAS_GPU_STATE *pGpuState;
    const GVAS_BLOCK *pBlock;
} MMU_WALK_USER_CTX;

/* ---- The test system ---- */

#define PG          RM_PAGE_SIZE
#define VA_PAGES    2048                /* 8 MiB of VA */
#define MAX_BLOCKS  48

static unsigned long step_no;
static unsigned int seed_no;
static int scenario;
static jmp_buf free_escape;
static NvBool in_free;
static unsigned long unmaps_in_free, unmaps_allowed;
static unsigned long findings;

#define CHECK(c, ...)                                                       \
    do {                                                                    \
        if (!(c)) {                                                         \
            fprintf(stderr, "FAIL seed %u step %lu: %s: ", seed_no, step_no, #c); \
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

static OBJGPU gpu, other_gpu;
static MMU_FMT_LEVEL level4k = { 12 };
static GMMU_FMT fmt = { &level4k };
static MMU_WALK walk;
static GVAS_GPU_STATE gpu_state = { &walk, &fmt };
static OBJGVASPACE gvas;
static OBJEHEAP heap;

/* Page table model: whether a 4 KiB page of the VA space is mapped */
static unsigned char pte[VA_PAGES];

static unsigned int alloc_fail_rate;    /* portMemAllocNonPaged() fails one in this many */
static unsigned int walk_fail_rate;     /* mmuWalkMap() fails one in this many */
static unsigned int ctx_fail_rate;      /* gvaspaceWalkUserCtxAcquire() fails one in this many */
static unsigned long ctx_failures, lost_ptes;

static unsigned long n_alloc_failed, n_maps, n_partial, n_free_with_maps;

static int
nonpaged_fail(NvLength length)
{
    (void)length;
    if (alloc_fail_rate != 0 && rnd(alloc_fail_rate) == 0)
    {
        n_alloc_failed++;
        return 1;
    }
    return 0;
}

void os_fix_hit_event(NvU32 event, NvU64 bytes) { (void)event; (void)bytes; }

/* As gvaspaceGetGpuState_IMPL(): the state only for the GPU of the VA space */
static GVAS_GPU_STATE *
gvaspaceGetGpuState(OBJGVASPACE *p, OBJGPU *g)
{
    return p->vas.pGpu == g ? &gpu_state : NULL;
}
static NvU64 mmuFmtLevelPageSize(const MMU_FMT_LEVEL *l) { return NVBIT64(l->pageShift); }
static const MMU_FMT_LEVEL *mmuFmtFindLevelWithPageShift(const MMU_FMT_LEVEL *r, NvU32 s) { (void)s; return r; }
static NV_STATUS _gvaspaceReleaseUnreservedPTEs(OBJGVASPACE *p, OBJGPU *g, NvU64 lo, NvU64 hi,
                                                const MMU_FMT_LEVEL *l)
{ (void)p; (void)g; (void)lo; (void)hi; (void)l; return NV_OK; }
static NV_STATUS gvaspaceInvalidateTlb(OBJGVASPACE *p, OBJGPU *g, int t) { (void)p; (void)g; (void)t; return NV_OK; }

static NV_STATUS
gvaspaceWalkUserCtxAcquire(OBJGVASPACE *pGVAS, OBJGPU *pGpu, const GVAS_BLOCK *pBlock,
                           MMU_WALK_USER_CTX *pCtx)
{
    if (gvaspaceGetGpuState(pGVAS, pGpu) == NULL)
        return NV_ERR_INVALID_STATE;
    if (ctx_fail_rate != 0 && rnd(ctx_fail_rate) == 0)
    {
        // pGpuState or its walker gone, or a context left set
        ctx_failures++;
        return NV_ERR_INVALID_STATE;
    }
    CHECK(walk.pUserCtx == NULL, "nested walk context");
    pCtx->pGVAS = pGVAS;
    pCtx->pGpu = pGpu;
    pCtx->pGpuState = &gpu_state;
    pCtx->pBlock = pBlock;
    walk.pUserCtx = pCtx;
    return NV_OK;
}

static void
gvaspaceWalkUserCtxRelease(OBJGVASPACE *pGVAS, MMU_WALK_USER_CTX *pCtx)
{
    (void)pGVAS;
    CHECK(walk.pUserCtx == pCtx, "release of a walk context not held");
    walk.pUserCtx = NULL;
}

static void
set_ptes(NvU64 lo, NvU64 hi, unsigned char v)
{
    NvU64 p;

    CHECK(walk.pUserCtx != NULL, "walk without a context");
    CHECK(hi < VA_PAGES * PG && lo <= hi, "walk of [0x%llx, 0x%llx]", (unsigned long long)lo,
          (unsigned long long)hi);
    for (p = lo / PG; p <= hi / PG; p++)
        pte[p] = v;
}

static NV_STATUS
mmuWalkMap(MMU_WALK *w, NvU64 lo, NvU64 hi, const MMU_MAP_TARGET *t)
{
    (void)w; (void)t;
    if (walk_fail_rate != 0 && rnd(walk_fail_rate) == 0)
        return NV_ERR_NO_MEMORY;
    set_ptes(lo, hi, 1);
    return NV_OK;
}

/* Unmap and sparsify need page tables too: they fail one in this many */
static unsigned int unmap_fail_rate;

static NV_STATUS
mmuWalkUnmap(MMU_WALK *w, NvU64 lo, NvU64 hi)
{
    (void)w;
    if (unmap_fail_rate != 0 && rnd(unmap_fail_rate) == 0)
        return NV_ERR_NO_MEMORY;
    set_ptes(lo, hi, 0);
    return NV_OK;
}

static NV_STATUS
mmuWalkSparsify(MMU_WALK *w, NvU64 lo, NvU64 hi, NvBool b)
{
    (void)w; (void)b;
    if (unmap_fail_rate != 0 && rnd(unmap_fail_rate) == 0)
        return NV_ERR_NO_MEMORY;
    set_ptes(lo, hi, 0);
    return NV_OK;
}

/* The loop in _gvaspaceInternalFree() calls this; bounded here */
static void _gvaspaceMapNodeDrop(GVAS_BLOCK *pVASBlock, NvU64 vaLo);
static void gvaspaceUnmap(OBJGVASPACE *pGVAS, OBJGPU *pGpu, const NvU64 vaLo, const NvU64 vaHi);
static NV_STATUS gvaspaceMap(OBJGVASPACE *, OBJGPU *, const NvU64, const NvU64,
                             const MMU_MAP_TARGET *, const VAS_MAP_FLAGS);

/* Every pass of the loop in _gvaspaceInternalFree() starts an enumeration: bound it */
static void
host_enum_start(NvU64 key, PNODE *pNode, PNODE root)
{
    if (in_free && ++unmaps_in_free > unmaps_allowed)
        longjmp(free_escape, 1);
    btreeEnumStart(key, pNode, root);
}
#define btreeEnumStart(k, n, r) host_enum_start(k, n, r)
#include "gvas.inc"
#undef btreeEnumStart

static NV_STATUS
gvaspaceMap(OBJGVASPACE *p, OBJGPU *g, const NvU64 lo, const NvU64 hi, const MMU_MAP_TARGET *t,
            const VAS_MAP_FLAGS f)
{
    return gvaspaceMap_IMPL(p, g, lo, hi, t, f);
}

static void
gvaspaceUnmap(OBJGVASPACE *pGVAS, OBJGPU *pGpu, const NvU64 vaLo, const NvU64 vaHi)
{
    gvaspaceUnmap_IMPL(pGVAS, pGpu, vaLo, vaHi);
}

/* ---- Checks ---- */

static unsigned long
count_nodes(NODE *root)
{
    PNODE n = NULL;
    unsigned long k = 0;

    for (btreeEnumStart(0, &n, root); n != NULL; btreeEnumNext(&n, root))
        k++;
    return k;
}

static void
check_state(const char *what)
{
    EMEMBLOCK *b = heap.pBlockList;

    if (b == NULL)
        return;
    do
    {
        GVAS_BLOCK *v = (GVAS_BLOCK *)(b + 1);

        if (b->owner == NVOS32_BLOCK_TYPE_FREE)
        {
            CHECK(v->pMapTree == NULL, "%s: free block [0x%llx, 0x%llx] has %lu mappings", what,
                  (unsigned long long)b->begin, (unsigned long long)b->end, count_nodes(v->pMapTree));
        }
        else
        {
            PNODE n = NULL;

            CHECK(b->pData == v, "%s: block [0x%llx, 0x%llx] has the data of another block", what,
                  (unsigned long long)b->begin, (unsigned long long)b->end);
            for (btreeEnumStart(0, &n, v->pMapTree); n != NULL; btreeEnumNext(&n, v->pMapTree))
                CHECK(n->keyStart >= b->begin && n->keyEnd <= b->end,
                      "%s: mapping [0x%llx, 0x%llx] outside its block [0x%llx, 0x%llx]", what,
                      (unsigned long long)n->keyStart, (unsigned long long)n->keyEnd,
                      (unsigned long long)b->begin, (unsigned long long)b->end);
        }
        b = b->next;
    } while (b != heap.pBlockList);
}

/* Pages of a block that stay mapped after its free, when the block is gone */
static unsigned long freed_left_ptes;

static void
count_left_ptes(NvU64 begin, NvU64 end)
{
    EMEMBLOCK *b = heap.eheapGetBlock(&heap, begin, 0);
    NvU64 p;

    if (b != NULL && b->begin == begin)
        return;                 // still referenced
    for (p = begin / PG; p <= end / PG; p++)
        if (pte[p])
            freed_left_ptes++;
}

/* ---- Operations ---- */

static EMEMBLOCK *
pick_block(void)
{
    EMEMBLOCK *b = heap.pBlockList, *pick = NULL;
    unsigned long k = 0;

    if (b == NULL)
        return NULL;
    do
    {
        if (b->owner != NVOS32_BLOCK_TYPE_FREE && rnd(++k) == 0)
            pick = b;
        b = b->next;
    } while (b != heap.pBlockList);
    return pick;
}

static void
do_alloc(void)
{
    NvU32 flags = 0;
    NvU64 addr = 0, size = (1 + rnd(rnd(3) ? 16 : 96)) * PG;
    EMEMBLOCK *b = NULL;
    GVAS_BLOCK *v;

    if (rnd(2))
    {
        flags |= NVOS32_ALLOC_FLAGS_FIXED_ADDRESS_ALLOCATE;
        addr = rnd(VA_PAGES - size / PG) * PG;
    }
    if (rnd(4) == 0)
        flags |= NVOS32_ALLOC_FLAGS_FORCE_MEM_GROWS_DOWN;
    // The allocation part of gvaspaceAlloc()
    if (heap.eheapAlloc(&heap, VAS_EHEAP_OWNER_NVRM, &flags, &addr, &size, PG, 1, &b, NULL, NULL) != NV_OK)
        return;
    v = (GVAS_BLOCK *)b->pData;
    CHECK(v->pMapTree == NULL, "new block [0x%llx, 0x%llx] inherits %lu mappings, the first at 0x%llx",
          (unsigned long long)b->begin, (unsigned long long)b->end, count_nodes(v->pMapTree),
          (unsigned long long)v->pMapTree->keyStart);
    memset(&v->flags, 0, sizeof(v->flags));
    v->flags.bSparse = rnd(4) == 0;
    v->pageSizeLockMask = 0;
}

static void
do_map(void)
{
    EMEMBLOCK *b = pick_block();
    MMU_MAP_TARGET target = { &level4k };
    VAS_MAP_FLAGS flags = { 0 };
    NvU64 pages, lo, n;

    if (b == NULL)
        return;
    pages = (b->end - b->begin + 1) / PG;
    lo = b->begin + rnd(pages) * PG;
    n = 1 + rnd((b->end + 1 - lo) / PG);
    if (gvaspaceMap(&gvas, &gpu, lo, lo + n * PG - 1, &target, flags) == NV_OK)
        n_maps++;
}

static void
do_unmap(void)
{
    EMEMBLOCK *b = pick_block();
    GVAS_BLOCK *v;
    PNODE node = NULL;
    NvU64 lo, hi, k;

    if (b == NULL)
        return;
    v = b->pData;
    k = count_nodes(v->pMapTree);
    if (k == 0)
        return;
    k = rnd(k);
    for (btreeEnumStart(0, &node, v->pMapTree); k-- > 0; btreeEnumNext(&node, v->pMapTree))
        ;
    switch (rnd(4))
    {
        case 0: case 1:         // the whole mapping
            lo = node->keyStart;
            hi = node->keyEnd;
            break;
        case 2:                 // a part of it
            lo = node->keyStart + rnd((node->keyEnd + 1 - node->keyStart) / PG) * PG;
            hi = lo + (1 + rnd((node->keyEnd + 1 - lo) / PG)) * PG - 1;
            break;
        default:                // from it, over any range of the block
            lo = node->keyStart;
            hi = lo + (1 + rnd((b->end + 1 - lo) / PG)) * PG - 1;
            break;
    }
    if (lo != node->keyStart || hi != node->keyEnd)
        n_partial++;
    gvaspaceUnmap(&gvas, &gpu, lo, hi);
}

static void
do_free(void)
{
    EMEMBLOCK *b = pick_block();
    NvU64 begin, end;
    unsigned long nodes;

    if (b == NULL)
        return;
    if (rnd(8) == 0)
    {
        b->refCount++;          // gvaspaceIncAllocRefCnt()
        return;
    }
    begin = b->begin;
    end = b->end;
    nodes = count_nodes(((GVAS_BLOCK *)b->pData)->pMapTree);
    if (nodes != 0 && b->refCount == 1)
        n_free_with_maps++;
    unmaps_in_free = 0;
    unmaps_allowed = nodes + 64;
    in_free = NV_TRUE;
    // The walk context is gone for good (no GPU state, no walker, a context left set)
    if (scenario == 1 && rnd(4) == 0)
        ctx_fail_rate = 1;
    if (setjmp(free_escape) != 0)
    {
        in_free = NV_FALSE;
        fprintf(stderr, "FAIL seed %u step %lu: the free of block [0x%llx, 0x%llx] with %lu mappings "
                "does not end: %lu unmaps, %lu walk contexts failed\n", seed_no, step_no,
                (unsigned long long)begin, (unsigned long long)end, nodes, unmaps_in_free - 1,
                ctx_failures);
        exit(1);
    }
    gvaspaceFree_IMPL(&gvas, begin + rnd((end + 1 - begin) / PG) * PG);
    in_free = NV_FALSE;
    count_left_ptes(begin, end);
}

static void
teardown(void)
{
    EMEMBLOCK *b;
    unsigned long p;

    alloc_fail_rate = walk_fail_rate = ctx_fail_rate = unmap_fail_rate = 0;
    host_nonpaged_alloc_fail = NULL;
    // Free every block, as gvaspaceDestruct() does
    while ((b = pick_block()) != NULL)
    {
        b->refCount = 1;
        in_free = NV_TRUE;
        unmaps_in_free = 0;
        unmaps_allowed = count_nodes(((GVAS_BLOCK *)b->pData)->pMapTree) + 64;
        if (setjmp(free_escape) != 0)
        {
            fprintf(stderr, "FAIL seed %u teardown: the free of block [0x%llx, 0x%llx] does not end\n",
                    seed_no, (unsigned long long)b->begin, (unsigned long long)b->end);
            exit(1);
        }
        gvaspaceFree_IMPL(&gvas, b->begin);
        in_free = NV_FALSE;
        check_state("teardown");
    }
    for (p = 0; p < VA_PAGES; p++)
        if (pte[p])
            lost_ptes++;
    heap.eheapDestruct(&heap);
}

static EMEMBLOCK *
alloc_at(NvU64 addr, NvU64 size)
{
    NvU32 flags = NVOS32_ALLOC_FLAGS_FIXED_ADDRESS_ALLOCATE;
    EMEMBLOCK *b = NULL;
    GVAS_BLOCK *v;

    CHECK(heap.eheapAlloc(&heap, VAS_EHEAP_OWNER_NVRM, &flags, &addr, &size, PG, 1, &b, NULL, NULL)
          == NV_OK, "fixed allocation at 0x%llx", (unsigned long long)addr);
    v = b->pData;
    CHECK(v->pMapTree == NULL, "block [0x%llx, 0x%llx] allocated over a freed one inherits %lu "
          "mappings, the first [0x%llx, 0x%llx]", (unsigned long long)b->begin,
          (unsigned long long)b->end, count_nodes(v->pMapTree),
          (unsigned long long)v->pMapTree->keyStart, (unsigned long long)v->pMapTree->keyEnd);
    memset(&v->flags, 0, sizeof(v->flags));
    v->pageSizeLockMask = 0;
    return b;
}

static void
map_at(NvU64 lo, NvU64 hi)
{
    MMU_MAP_TARGET target = { &level4k };
    VAS_MAP_FLAGS flags = { 0 };

    CHECK(gvaspaceMap(&gvas, &gpu, lo, hi, &target, flags) == NV_OK,
          "map of [0x%llx, 0x%llx]", (unsigned long long)lo, (unsigned long long)hi);
}

/* Free the block at addr, the walk context failing for good if asked to */
static void
free_at(NvU64 addr, NvBool bCtxGone, const char *what)
{
    EMEMBLOCK *b = heap.eheapGetBlock(&heap, addr, 0);

    CHECK(b != NULL, "%s: no block at 0x%llx", what, (unsigned long long)addr);
    ctx_fail_rate = bCtxGone ? 1 : 0;
    in_free = NV_TRUE;
    unmaps_in_free = 0;
    unmaps_allowed = count_nodes(((GVAS_BLOCK *)b->pData)->pMapTree) + 64;
    if (setjmp(free_escape) != 0)
    {
        in_free = NV_FALSE;
        fprintf(stderr, "FAIL %s: the free of the block at 0x%llx does not end\n", what,
                (unsigned long long)addr);
        exit(1);
    }
    host_assert_expected = 1;
    {
        EMEMBLOCK *f = heap.eheapGetBlock(&heap, addr, 0);
        NvU64 fb = f->begin, fe = f->end;

        gvaspaceFree_IMPL(&gvas, addr);
        count_left_ptes(fb, fe);
    }
    host_assert_expected = 0;
    in_free = NV_FALSE;
    ctx_fail_rate = 0;
    check_state(what);
}

static void
setup(void)
{
    memset(pte, 0, sizeof(pte));
    memset(&heap, 0, sizeof(heap));
    walk.pUserCtx = NULL;
    gvas.vas.pGpu = &gpu;
    gvas.pHeap = &heap;
    gvas.flags = 0;
    constructObjEHeap(&heap, 0, VA_PAGES * PG, sizeof(GVAS_BLOCK), 0);
}

static unsigned long foreign_unmap_nodes, foreign_unmap_ptes;

static void
fixed_sequences(void)
{
    const NvU64 A = 0x100000, B = 0x110000, C = 0x120000, S = 0x10000;

    seed_no = 0;
    step_no = 0;

    // 1: a free whose walk context is gone
    setup();
    alloc_at(A, S);
    map_at(A + 0x2000, A + 0x5fff);
    free_at(A, NV_TRUE, "free with the walk context gone");
    teardown();

    // 4: a map and an unmap through another GPU's device (two GPUs, the
    // VA space found by its handle): the map must not add a node
    setup();
    alloc_at(A, S);
    {
        MMU_MAP_TARGET target = { &level4k };
        VAS_MAP_FLAGS flags = { 0 };
        EMEMBLOCK *b = heap.eheapGetBlock(&heap, A, 0);
        unsigned long before;

        host_assert_expected = 1;
        CHECK(gvaspaceMap(&gvas, &other_gpu, A, A + 0x3fff, &target, flags) != NV_OK,
              "map through another GPU succeeded");
        host_assert_expected = 0;
        CHECK(count_nodes(((GVAS_BLOCK *)b->pData)->pMapTree) == 0,
              "map through another GPU left a node");
        map_at(A, A + 0x3fff);
        before = count_nodes(((GVAS_BLOCK *)b->pData)->pMapTree);
        host_assert_expected = 1;
        gvaspaceUnmap_IMPL(&gvas, &other_gpu, A, A + 0x3fff);
        host_assert_expected = 0;
        foreign_unmap_nodes = before - count_nodes(((GVAS_BLOCK *)b->pData)->pMapTree);
        foreign_unmap_ptes = pte[A / PG];
        check_state("unmap through another GPU");
    }
    free_at(A, NV_FALSE, "free after the foreign unmap");
    teardown();

    // 2: A|B|C, B freed with a mapping left, then a block exactly over B
    setup();
    alloc_at(A, S);
    alloc_at(B, S);
    alloc_at(C, S);
    map_at(B + 0x3000, B + 0x6fff);
    free_at(B, NV_TRUE, "free of B with the walk context gone");
    alloc_at(B, S);
    map_at(B + 0x3000, B + 0x6fff);
    free_at(B, NV_FALSE, "free of the block over B");
    teardown();

    // 3: as 2, then A freed into B's range, a block at the end of the
    // merged range and one over its front, freed back to front
    setup();
    alloc_at(A, S);
    alloc_at(B, S);
    alloc_at(C, S);
    map_at(B + 0x3000, B + 0x6fff);
    free_at(B, NV_TRUE, "free of B with the walk context gone");
    free_at(A, NV_FALSE, "free of A");
    alloc_at(B + 0x8000, 0x8000);
    alloc_at(A, B + 0x8000 - A);
    map_at(A + 0x1000, A + 0x1fff);
    free_at(B + 0x8000, NV_FALSE, "free of the back block");
    free_at(A, NV_FALSE, "free of the front block");
    teardown();
}

static void
run_seed(unsigned int seed, unsigned long steps)
{
    seed_no = seed;
    srandom(seed);
    setup();
    host_nonpaged_alloc_fail = nonpaged_fail;
    for (step_no = 1; step_no <= steps; step_no++)
    {
        unsigned long r = rnd(100);

        alloc_fail_rate = rnd(5) == 0 ? 1 + (unsigned int)rnd(4) : 0;
        walk_fail_rate = rnd(6) == 0 ? 1 + (unsigned int)rnd(3) : 0;
        unmap_fail_rate = rnd(6) == 0 ? 1 + (unsigned int)rnd(3) : 0;
        ctx_fail_rate = scenario == 2 && rnd(4) == 0 ? 1 + (unsigned int)rnd(3) : 0;
        host_assert_expected = 1;
        if (r < 20)
            do_alloc();
        else if (r < 55)
            do_map();
        else if (r < 85)
            do_unmap();
        else
            do_free();
        host_assert_expected = 0;
        alloc_fail_rate = walk_fail_rate = ctx_fail_rate = unmap_fail_rate = 0;
        check_state("step");
    }
    host_assert_expected = 1;
    teardown();
    host_assert_expected = 0;
}

int
main(int argc, char **argv)
{
    unsigned int seeds = argc > 1 ? (unsigned int)atoi(argv[1]) : 300;
    unsigned long steps = argc > 2 ? strtoul(argv[2], NULL, 0) : 400;
    unsigned int seed;

    scenario = getenv("SCENARIO") ? atoi(getenv("SCENARIO")) : 0;
    if (getenv("NO_FIXED") == NULL)
        fixed_sequences();
    for (seed = 1; seed <= seeds; seed++)
        run_seed(seed, steps);
    printf("unmap through another GPU: %lu node(s) removed, first page %s\n", foreign_unmap_nodes,
           foreign_unmap_ptes ? "still mapped" : "unmapped");
    printf("ok %u seeds of %lu steps, scenario %d: %lu maps, %lu partial unmaps, %lu frees with "
           "mappings left, %lu allocations failed, %lu walk contexts failed, %lu pages of freed blocks "
           "left mapped\n", seeds, steps, scenario, n_maps, n_partial, n_free_with_maps,
           n_alloc_failed, ctx_failures, freed_left_ptes);
    (void)findings;
    return 0;
}
