/*
 * Large order-0 sysmem allocations from whole pageblocks, the reserve of
 * pageblock pairs and its refill from CMA.
 *
 * nv_alloc_system_pages(), nv_free_system_pages() and everything they reach
 * on the block path are cut out of nv-vm.c and run on a fake memory with a
 * CMA area; the page pools and the arena are left out (no pool, no arena).
 * A random sequence of allocations of every size and caching type, frees,
 * pins of single pages by another holder, fragmentation of the memory,
 * time passing (which runs the refill worker, the retry of pending CMA
 * blocks and the trim work when they are due), shrinker scans and failures
 * of every allocation, store and caching change is checked after each step
 * against the state the reserve must have:
 *
 * - every page handed out is cleared (if asked), has the caching type of
 *   the allocation, belongs to one allocation only, and the pageblocks an
 *   allocation got whole keep their 2 MiB page of the direct map
 * - the reserve lists match their counters and the reclaimable node
 *   counter, hold buddy pairs or CMA pairs as they should, never more buddy
 *   pairs than the base target, and the target stays between the base and
 *   its maximum
 * - the CMA pairs the driver holds (in the reserve, in allocations, pending)
 *   match nv_block_cma_held and never exceed nv_block_cma_max; each one in
 *   an allocation lies there whole
 * - a page of the CMA area only goes back with cma_release(), and only
 *   without other references; a block is only lost when storing it as
 *   pending failed
 * - the page allocator is not asked to reclaim for a pageblock outside the
 *   refill worker
 * - after teardown no page of the fake memory is left allocated
 *
 * usage: block-reserve [seeds] [steps]   (exit 0 = all checks pass)
 *
 * SPDX-License-Identifier: MIT
 */
//@ covers "nvidia: allocate large order-0 sysmem from whole pageblocks"
//@ covers "nvidia: set the caching type of block-backed sysmem per pageblock"
//@ covers "nvidia: keep a reserve of free pageblocks for large sysmem allocations"
//@ covers "nvidia: refill the pageblock reserve from CMA when available"
//@ covers "nvidia: grow the pageblock reserve from CMA during allocation bursts"
//@ covers "nvidia: serve 2-4 MiB block tails from the pageblock reserve"
//@ requires kernel-open/nvidia/nv-vm.c "nv_block_reserve_take_tail"
//@ extract blocks kernel-open/nvidia/nv-vm.c macro:NV_SYSMEM_BLOCK_ORDER macro:NV_SYSMEM_BLOCK_PAGES nv_set_page_range_memory_type nv_set_contig_memory_type nv_set_memory_type_pages nv_block_run_pages nv_set_block_memory_type nv_set_memory_type nv_alloc_set_page decl:nv_sysmem_kind_t decl:nv_sysmem_used_pages macro:NV_BLOCK_RESERVE_ORDER macro:NV_BLOCK_RESERVE_PAGES decl:sysmem_block_reserve_mb decl:nv_block_reserve_lock decl:nv_block_reserve_list decl:nv_block_reserve_cma_list decl:nv_block_reserve_blocks decl:nv_block_reserve_cma_blocks decl:nv_block_reserve_target decl:nv_block_reserve_base decl:nv_block_reserve_max decl:nv_block_reserve_last_use decl:nv_block_reserve_shrinker macro:NV_BLOCK_RESERVE_RETRY_MIN_MS macro:NV_BLOCK_RESERVE_RETRY_MAX_MS macro:NV_BLOCK_RESERVE_SHRUNK_MS macro:NV_BLOCK_RESERVE_SHRUNK_IDLE_MS macro:NV_BLOCK_RESERVE_IDLE decl:nv_block_reserve_retry_ms decl:nv_block_reserve_shrunk_until decl:nv_block_reserve_retry_not_before decl:nv_block_reserve_work nv_block_reserve_mod_reclaimable decl:nv_block_cma decl:nv_block_cma_xa decl:nv_block_cma_held decl:nv_block_cma_max decl:nv_block_cma_pending_xa decl:nv_block_cma_pending_blocks macro:NV_BLOCK_CMA_PENDING_PERIOD decl:nv_block_cma_pending_work first:nv_block_cma_alloc first:nv_block_cma_owns nv_block_cma_try_release nv_block_cma_lose first:nv_block_cma_free nv_block_cma_pending_flush nv_block_cma_pending_retry first:nv_block_cma_destroy first:nv_block_cma_free_pages first:nv_block_cma_init first:nv_block_cma_pages nv_block_reserve_kick nv_block_reserve_mem_low nv_block_reserve_refill nv_block_reserve_pop nv_block_reserve_take nv_block_reserve_take_tail nv_block_reserve_release nv_block_reserve_used nv_block_reserve_idle_shrink nv_block_reserve_shrinker_count nv_block_reserve_shrinker_scan nv_block_reserve_init nv_block_reserve_destroy nv_sysmem_blocks_usable nv_alloc_sysmem_blocks nv_set_memory_type_except_arena nv_free_system_pages nv_alloc_system_pages
//@ local kernel/linux.c
//@ cflags -Wno-unused-parameter
//@ mutant cma-freed-as-pages kernel-open/nvidia/nv-vm.c "if (at->flags.cma && nv_block_cma_owns(NV_GET_PAGE_STRUCT(page_ptr->phys_addr)))" "if (0)"
//@ mutant cma-release-with-refs kernel-open/nvidia/nv-vm.c "if (page_ref_count(block + i) != 1)" "if (0)"
//@ mutant pop-keeps-reclaimable kernel-open/nvidia/nv-vm.c "    if (block != NULL)\n        nv_block_reserve_mod_reclaimable(block, -1);\n\n    return block;" "    return block;"
//@ mutant pop-keeps-cma-count kernel-open/nvidia/nv-vm.c "            if (*cma)\n                nv_block_reserve_cma_blocks--;" "            (void)0;"
//@ mutant buddy-refill-above-base kernel-open/nvidia/nv-vm.c "if (!buddy_failed && blocks < nv_block_reserve_base)" "if (!buddy_failed)"
//@ mutant cma-limit-off-by-one kernel-open/nvidia/nv-vm.c "atomic_long_read(&nv_block_cma_held) >= nv_block_cma_max)" "atomic_long_read(&nv_block_cma_held) > nv_block_cma_max)"
//@ mutant grow-past-max kernel-open/nvidia/nv-vm.c "min(nv_block_reserve_target * 2, nv_block_reserve_max)" "nv_block_reserve_target * 2"
//@ mutant shrink-below-base kernel-open/nvidia/nv-vm.c "target = max(target / 2, nv_block_reserve_base);" "target = target / 2;"
//@ mutant block-with-direct-reclaim kernel-open/nvidia/nv-vm.c "gfp_t block_gfp = (gfp_mask & ~(__GFP_DIRECT_RECLAIM | __GFP_RETRY_MAYFAIL))" "gfp_t block_gfp = (gfp_mask & ~(__GFP_RETRY_MAYFAIL))"
//@ mutant blocks-page-by-page kernel-open/nvidia/nv-vm.c "    if (at->flags.blocks)\n    {\n        nv_set_block_memory_type" "    if (0)\n    {\n        nv_set_block_memory_type"
//@ mutant cma-not-cleared kernel-open/nvidia/nv-vm.c "clear_highpage(block + i);" "(void)0;"
//@ mutant pending-not-retried kernel-open/nvidia/nv-vm.c "    if (left)\n" "    if (0)\n"
//@ mutant cma-free-keeps-known kernel-open/nvidia/nv-vm.c "    __xa_erase(&nv_block_cma_xa, index);\n" "    (void)0;\n"
//@ mutant cma-pages-split kernel-open/nvidia/nv-vm.c "        if (cma)\n        {\n            at->flags.cma = NV_TRUE;" "        if (0)\n        {\n            at->flags.cma = NV_TRUE;"
//@ mutant cma-lost-on-defer kernel-open/nvidia/nv-vm.c "    if (nv_block_cma_try_release(block))\n        return;\n" "    if (nv_block_cma_try_release(block))\n        return;\n    nv_block_cma_lose(block);\n    return;\n"
#include <stdio.h>
#include <stdlib.h>
#include <sys/wait.h>
#include <unistd.h>

#include "kernel/linux.h"
#include <nvstatus.h>
#include <nv-vram-pressure.h>

/* What the block path needs from nv-linux.h and the rest of nv-vm.c */

typedef struct
{
    unsigned long virt_addr;
    unsigned long phys_addr;
} nvidia_pte_t;

enum { NV_MEMORY_CACHED = 1, NV_MEMORY_UNCACHED = 2, NV_MEMORY_WRITECOMBINED = 3 };

typedef struct { int unused; } nv_linux_mm_free_work_t;
typedef struct { int unused; } nv_state_t;
typedef struct { int unused; } nv_page_pool_t;

typedef struct
{
    struct
    {
        NvBool contig      : 1;
        NvBool zeroed      : 1;
        NvBool node        : 1;
        NvBool unencrypted : 1;
        NvBool pool        : 1;
        NvBool fail_fast   : 1;
        NvBool blocks      : 1;
        NvBool cma         : 1;
        NvBool arena       : 1;
    } flags;
    unsigned int cache_type;
    NvU8 sysmem_kind;
    unsigned int arena_first;
    unsigned int arena_pages;
    unsigned int num_pages;
    unsigned int order;
    nvidia_pte_t *page_table;
    NvS32 node_id;
    nv_linux_mm_free_work_t *accounting_mm_work;
} nv_alloc_t;

#define NV_SET_MEMORY_UC_PRESENT                1
#define NV_SET_MEMORY_ARRAY_UC_PRESENT          1
#define NV_SET_BLOCK_MEMORY_TYPE_SUPPORTED      1
#define NV_BLOCK_RESERVE_CMA_SUPPORTED          1
#define NV_NR_KERNEL_MISC_RECLAIMABLE_PRESENT   1
#define NV_ZONE_CMA_PAGES_PRESENT               1
#define NV_MAX_PAGE_ORDER                       10
#define NV_GFP_DMA32                            0
#define NV_GET_PAGE_STRUCT(phys)                pfn_to_page((phys) >> PAGE_SHIFT)
#define NV_CEIL(a, b)                           (((a) + (b) - 1) / (b))
#define NV_MIN(a, b)                            min(a, b)
#define NV_DBG_ERRORS                           4
#define NV_DBG_INFO                             1
#define NV_DBG_MEMINFO                          0
#define NV_DBG_SETUP                            2
#define nv_printf(level, ...)                   ((void)(level))
#define NV_FREE_PAGES(ptr, order)               free_pages(ptr, order)
#define NV_GET_FREE_PAGES(ptr, order, gfp)      ((ptr) = __get_free_pages(gfp, order))
#define NV_ALLOC_PAGES_NODE(ptr, nid, order, gfp) \
    ((ptr) = (unsigned long)alloc_pages_node(nid, gfp, order))

#define NV_MEM_POOL_TRIM_PERIOD (30 * HZ)
static NvBool nv_mem_pool_trim_enabled = NV_TRUE;
static void trim_work_fn(struct work_struct *work);
static DECLARE_DELAYED_WORK(nv_mem_pool_trim_work, trim_work_fn);

static unsigned long events[NV_VRAM_PRESSURE_EVENT_COUNT];

void
os_vram_pressure_event(NvU32 event, NvU64 bytes)
{
    if (event >= NV_VRAM_PRESSURE_EVENT_COUNT)
        HOST_FAIL("event %u", event);
    events[event]++;
}

static NV_STATUS
os_alloc_mem(void **p, NvU64 size)
{
    *p = malloc(size);
    return *p ? NV_OK : NV_ERR_NO_MEMORY;
}

static void os_free_mem(void *p) { free(p); }

static unsigned long
nv_get_kern_phys_address(unsigned long virt_addr)
{
    return (virt_addr - (unsigned long)host_mem);
}

static unsigned int
nv_compute_gfp_mask(nv_state_t *nv, nv_alloc_t *at)
{
    unsigned int gfp = GFP_KERNEL | __GFP_RETRY_MAYFAIL | __GFP_ACCOUNT;

    (void)nv;
    if (at->flags.zeroed)
        gfp |= __GFP_ZERO;
    return gfp;
}

static void nv_set_memory_decrypted_zeroed(NvBool u, unsigned long v, NvU32 n, NvU64 s) { }
static void nv_set_memory_encrypted(NvBool u, unsigned long v, NvU32 n) { }

/* No page pools and no arena here */
static nv_page_pool_t *nv_mem_pool_get(int node, unsigned int order) { return NULL; }
static nv_page_pool_t *nv_mem_pool_get_uncached(int node, unsigned int order) { return NULL; }
static NvBool nv_uncached_pool_usable(nv_alloc_t *at) { return NV_FALSE; }
static NvBool nv_arena_usable(nv_alloc_t *at) { return NV_FALSE; }

static unsigned int
nv_mem_pool_alloc_pages(nv_page_pool_t *p, nv_alloc_t *at, unsigned int first, unsigned int n)
{
    HOST_FAIL("page pool used");
}

static NV_STATUS
nv_mem_pool_free_pages(nv_page_pool_t *p, nv_alloc_t *at)
{
    HOST_FAIL("page pool used");
}

static NV_STATUS
nv_mem_pool_free_uncached_pages(nv_page_pool_t *p, nv_alloc_t *at)
{
    HOST_FAIL("uncached pool used");
}

static unsigned int
nv_arena_alloc(nv_alloc_t *at, unsigned int gfp, unsigned int first)
{
    HOST_FAIL("arena used");
}

static void nv_arena_free_pages(nv_alloc_t *at) { HOST_FAIL("arena used"); }

static nv_linux_mm_free_work_t *nv_account_mm_alloc(NvU64 n) { return NULL; }
static void nv_account_mm_free(nv_linux_mm_free_work_t *w) { }

static struct shrinker host_shrinkers[2];
static unsigned int host_num_shrinkers;

static struct shrinker *
shrinker_alloc(unsigned int flags, const char *name)
{
    if (host_num_shrinkers == 2)
        return NULL;
    return &host_shrinkers[host_num_shrinkers++];
}

static void shrinker_register(struct shrinker *s) { }

static void nv_block_reserve_refill(struct work_struct *work);
static void nv_block_cma_pending_retry(struct work_struct *work);

#include "blocks.inc"

/*
 * Stands in for the trim work of the page pools, which with no pools only
 * shrinks a grown reserve, and arms itself again while it is grown.
 */
static void
trim_work_fn(struct work_struct *work)
{
    if (nv_block_reserve_idle_shrink() && READ_ONCE(nv_mem_pool_trim_enabled))
        queue_delayed_work(system_unbound_wq, &nv_mem_pool_trim_work, NV_MEM_POOL_TRIM_PERIOD);
}

/* The test */

#define NORMAL_BLOCKS   96      /* pageblocks outside CMA */
#define CMA_BLOCKS      32      /* pageblocks of the CMA area, if any */
#define MAX_ALLOCS      24
#define MAX_HELD        256
#define MAX_OTHER       4096

typedef struct
{
    nv_alloc_t at;
    int live;
    int uc_failed;      /* a caching change failed: the type is not checked */
} alloc_slot_t;

static alloc_slot_t allocs[MAX_ALLOCS];
static struct page *held[MAX_HELD];         /* pages referenced by another holder */
static unsigned int num_held;
static struct page *other[MAX_OTHER];       /* pages of others, fragmenting memory */
static unsigned int num_other;
static unsigned char *owner;                /* per pfn: allocation slot + 1 */
static unsigned long step_no;
static int trace;
static unsigned long deferred;      /* CMA blocks a free left pending */

static unsigned long
rnd(unsigned long n)
{
    return (unsigned long)random() % n;
}

#define CHECK(c, ...)                                                       \
    do {                                                                    \
        if (!(c)) {                                                         \
            fprintf(stderr, "FAIL step %lu: %s: ", step_no, #c);            \
            fprintf(stderr, __VA_ARGS__);                                   \
            fputc('\n', stderr);                                            \
            exit(1);                                                        \
        }                                                                   \
    } while (0)

static int
is_reserve_block(struct list_head *list, struct page *block)
{
    struct page *p;

    list_for_each_entry(p, list, lru)
    {
        if (p == block)
            return 1;
    }
    return 0;
}

static void
check_state(void)
{
    unsigned long buddy = 0, cma = 0, in_allocs = 0, xa = 0, pending = 0;
    unsigned long index;
    unsigned int s, i;
    void *entry;
    struct page *block;

    CHECK(!nv_block_reserve_lock.held && !nv_block_cma_xa.lock.held &&
          !nv_block_cma_pending_xa.lock.held, "a lock is held between steps");

    list_for_each_entry(block, &nv_block_reserve_list, lru)
    {
        unsigned long pfn0 = page_to_pfn(block);

        buddy++;
        CHECK(!host_in_cma(pfn0), "buddy block at %lu in the CMA area", pfn0);
        CHECK(pfn0 % NV_BLOCK_RESERVE_PAGES == 0, "buddy block at %lu not aligned", pfn0);
        CHECK(block->owned && block->ref == 1, "buddy block at %lu has ref %d", pfn0, block->ref);
        for (i = 1; i < NV_BLOCK_RESERVE_PAGES; i++)
            CHECK(block[i].owned && block[i].ref == 0, "buddy block at %lu: page %u split off",
                  pfn0, i);
        for (i = 0; i < NV_BLOCK_RESERVE_PAGES; i++)
            CHECK(owner[pfn0 + i] == 0 && !block[i].uc, "buddy block at %lu: page %u in use",
                  pfn0, i);
    }
    list_for_each_entry(block, &nv_block_reserve_cma_list, lru)
    {
        unsigned long pfn0 = page_to_pfn(block);

        cma++;
        CHECK(host_in_cma(pfn0), "CMA block at %lu outside the area", pfn0);
        CHECK(pfn0 % NV_BLOCK_RESERVE_PAGES == 0, "CMA block at %lu not aligned", pfn0);
        CHECK(xa_load(&nv_block_cma_xa, pfn0 >> NV_BLOCK_RESERVE_ORDER) != NULL,
              "CMA block at %lu of the reserve not known as one", pfn0);
        for (i = 0; i < NV_BLOCK_RESERVE_PAGES; i++)
            CHECK(block[i].owned && block[i].ref == 1 && owner[pfn0 + i] == 0 && !block[i].uc,
                  "CMA block at %lu: page %u has ref %d", pfn0, i, block[i].ref);
    }
    CHECK(buddy + cma == nv_block_reserve_blocks, "%lu blocks listed, counter %lu",
          buddy + cma, nv_block_reserve_blocks);
    CHECK(cma == nv_block_reserve_cma_blocks, "%lu CMA blocks listed, counter %lu",
          cma, nv_block_reserve_cma_blocks);
    CHECK(host_node_stat[NR_KERNEL_MISC_RECLAIMABLE] ==
          (long)(nv_block_reserve_blocks * NV_BLOCK_RESERVE_PAGES),
          "reclaimable %ld, reserve %lu blocks", host_node_stat[NR_KERNEL_MISC_RECLAIMABLE],
          nv_block_reserve_blocks);
    CHECK(buddy <= nv_block_reserve_base, "%lu buddy blocks above the base target %lu",
          buddy, nv_block_reserve_base);
    CHECK(nv_block_reserve_target == 0 ||
          (nv_block_reserve_target >= nv_block_reserve_base &&
           nv_block_reserve_target <= nv_block_reserve_max),
          "target %lu outside %lu..%lu", nv_block_reserve_target, nv_block_reserve_base,
          nv_block_reserve_max);

    // Pages of the allocations
    for (s = 0; s < MAX_ALLOCS; s++)
    {
        nv_alloc_t *at = &allocs[s].at;

        if (!allocs[s].live)
            continue;
        for (i = 0; i < at->num_pages; i++)
        {
            unsigned long pfn = at->page_table[i].phys_addr >> PAGE_SHIFT;
            struct page *page = pfn_to_page(pfn);

            CHECK(owner[pfn] == s + 1, "page %lu of allocation %u owned by %d", pfn, s,
                  owner[pfn] - 1);
            CHECK(page->owned && page->ref >= 1, "page %lu of allocation %u has ref %d", pfn, s,
                  page->ref);
            if (!allocs[s].uc_failed)
                CHECK(page->uc == (at->cache_type != NV_MEMORY_CACHED),
                      "page %lu of allocation %u (type %u) uncached %d", pfn, s, at->cache_type,
                      page->uc);
            if (host_in_cma(pfn))
            {
                unsigned long b = pfn >> NV_BLOCK_RESERVE_ORDER;
                unsigned long k = pfn & (NV_BLOCK_RESERVE_PAGES - 1);

                CHECK(at->flags.cma, "CMA page %lu in allocation %u not marked", pfn, s);
                CHECK(xa_load(&nv_block_cma_xa, b) != NULL,
                      "CMA page %lu of allocation %u in no known block", pfn, s);
                CHECK(i >= k && i - k + NV_BLOCK_RESERVE_PAGES <= at->num_pages &&
                      at->page_table[i - k].phys_addr ==
                          (b << NV_BLOCK_RESERVE_ORDER) << PAGE_SHIFT,
                      "CMA block %lu not whole in allocation %u", b, s);
                if (k == 0)
                    in_allocs++;
            }
        }
    }

    xa_for_each(&nv_block_cma_xa, index, entry)
    {
        xa++;
        CHECK(xa_load(&nv_block_cma_pending_xa, index) == NULL, "CMA block %lu known and pending",
              index);
    }
    xa_for_each(&nv_block_cma_pending_xa, index, entry)
        pending++;
    CHECK(xa == cma + in_allocs, "%lu known CMA blocks, %lu in the reserve, %lu in allocations",
          xa, cma, in_allocs);
    CHECK(pending == nv_block_cma_pending_blocks, "%lu pending CMA blocks, counter %lu",
          pending, nv_block_cma_pending_blocks);
    CHECK((unsigned long)atomic_long_read(&nv_block_cma_held) == xa + pending,
          "held %ld CMA blocks, %lu known and %lu pending", atomic_long_read(&nv_block_cma_held),
          xa, pending);
    CHECK((unsigned long)atomic_long_read(&nv_block_cma_held) <= nv_block_cma_max,
          "held %ld CMA blocks, limit %lu", atomic_long_read(&nv_block_cma_held),
          nv_block_cma_max);
    CHECK(host_cma_lost <= nv_block_cma_pending_xa.fails * NV_BLOCK_RESERVE_PAGES,
          "%lu CMA pages lost, %lu pending stores failed", host_cma_lost,
          nv_block_cma_pending_xa.fails);
}

static void
clear_split(nv_alloc_t *at)
{
    unsigned int i;

    for (i = 0; i < at->num_pages && at->page_table[i].phys_addr != 0; i++)
        host_mem_map[at->page_table[i].phys_addr >> PAGE_SHIFT].split = 0;
}

// The pageblocks at got whole must not have split their 2 MiB page of the direct map
static void
check_not_split(nv_alloc_t *at, unsigned int s, const char *when)
{
    unsigned int i = 0;

    while (i + NV_SYSMEM_BLOCK_PAGES <= at->num_pages)
    {
        unsigned long pfn0 = at->page_table[i].phys_addr >> PAGE_SHIFT;
        unsigned int k;

        for (k = 1; k < NV_SYSMEM_BLOCK_PAGES; k++)
        {
            if (at->page_table[i + k].phys_addr >> PAGE_SHIFT != pfn0 + k)
                break;
        }
        if (pfn0 % NV_SYSMEM_BLOCK_PAGES != 0 || k < NV_SYSMEM_BLOCK_PAGES)
        {
            i++;
            continue;
        }
        for (k = 0; k < NV_SYSMEM_BLOCK_PAGES; k++)
            CHECK(!host_mem_map[pfn0 + k].split,
                  "%s allocation %u: whole pageblock at %lu split the direct map", when, s, pfn0);
        i += NV_SYSMEM_BLOCK_PAGES;
    }
}

static void
do_alloc(void)
{
    static const unsigned int types[] = { NV_MEMORY_CACHED, NV_MEMORY_UNCACHED,
                                          NV_MEMORY_WRITECOMBINED };
    unsigned int s, i;
    nv_alloc_t *at;
    NV_STATUS status;

    for (s = 0; s < MAX_ALLOCS && allocs[s].live; s++)
        ;
    if (s == MAX_ALLOCS)
        return;

    at = &allocs[s].at;
    memset(&allocs[s], 0, sizeof(allocs[s]));
    switch (rnd(4))
    {
        case 0:  at->num_pages = 1 + rnd(NV_SYSMEM_BLOCK_PAGES); break;
        case 1:  at->num_pages = NV_SYSMEM_BLOCK_PAGES + rnd(NV_BLOCK_RESERVE_PAGES); break;
        default: at->num_pages = NV_BLOCK_RESERVE_PAGES + rnd(3 * NV_BLOCK_RESERVE_PAGES); break;
    }
    at->cache_type = types[rnd(3)];
    at->flags.zeroed = rnd(4) != 0;
    at->flags.node = rnd(4) == 0;
    at->page_table = calloc(at->num_pages, sizeof(*at->page_table));
    allocs[s].uc_failed = host_uc_fail;

    if (trace)
        fprintf(stderr, "step %lu: alloc %u: %u pages type %u\n", step_no, s, at->num_pages,
                at->cache_type);

    // A page split before keeps the flag, check only what this call splits
    for (i = 0; i < host_mem_pages; i++)
        host_mem_map[i].split = 0;
    status = nv_alloc_system_pages(NULL, at);
    if (status != NV_OK)
    {
        CHECK(status == NV_ERR_NO_MEMORY, "status %#x", status);
        CHECK(at->sysmem_kind == 0, "failed allocation still counted");
        free(at->page_table);
        return;
    }

    for (i = 0; i < at->num_pages; i++)
    {
        unsigned long pfn = at->page_table[i].phys_addr >> PAGE_SHIFT;
        unsigned char *data = page_address(pfn_to_page(pfn));

        CHECK(pfn < host_mem_pages, "page %u of allocation %u outside memory", i, s);
        CHECK(at->page_table[i].virt_addr == (unsigned long)data,
              "page %u of allocation %u: virtual and physical address differ", i, s);
        CHECK(owner[pfn] == 0, "page %lu handed out twice (allocation %d and %u)", pfn,
              owner[pfn] - 1, s);
        if (at->flags.zeroed)
            CHECK(data[0] == 0 && data[PAGE_SIZE - 1] == 0,
                  "page %lu handed out with byte 0 = %#x", pfn, data[0]);
        owner[pfn] = s + 1;
        memset(data, 0x5a, PAGE_SIZE);
    }
    if (at->cache_type != NV_MEMORY_CACHED && !allocs[s].uc_failed)
        check_not_split(at, s, "uncached");
    allocs[s].live = 1;
}

static void
do_free(unsigned int s)
{
    nv_alloc_t *at = &allocs[s].at;
    unsigned int i;

    if (trace)
        fprintf(stderr, "step %lu: free %u (%u pages)\n", step_no, s, at->num_pages);

    for (i = 0; i < at->num_pages; i++)
        owner[at->page_table[i].phys_addr >> PAGE_SHIFT] = 0;
    clear_split(at);
    {
        unsigned long before = nv_block_cma_pending_blocks + nv_block_cma_pending_xa.fails;

        nv_free_system_pages(at);
        deferred += nv_block_cma_pending_blocks + nv_block_cma_pending_xa.fails - before;
    }
    if (at->cache_type != NV_MEMORY_CACHED && !allocs[s].uc_failed)
        check_not_split(at, s, "freed");
    for (i = 0; i < at->num_pages; i++)
    {
        unsigned long pfn = at->page_table[i].phys_addr >> PAGE_SHIFT;
        struct page *page = pfn_to_page(pfn);

        CHECK(!page->uc, "page %lu still uncached after the free", pfn);
        // Only another holder, or a pending CMA block, keeps a page
        if (page->owned && !host_in_cma(pfn))
        {
            unsigned int h;

            for (h = 0; h < num_held && held[h] != page; h++)
                ;
            CHECK(h < num_held, "page %lu of allocation %u not freed (ref %d)", pfn, s, page->ref);
        }
    }
    free(at->page_table);
    allocs[s].live = 0;
}

static void
drop_held(unsigned int n)
{
    while (n-- > 0 && num_held > 0)
    {
        unsigned int h = rnd(num_held);

        put_page(held[h]);
        held[h] = held[--num_held];
    }
}

static void
hold_page(void)
{
    unsigned int s = rnd(MAX_ALLOCS);
    nv_alloc_t *at = &allocs[s].at;

    if (!allocs[s].live || num_held == MAX_HELD)
        return;
    held[num_held] = pfn_to_page(at->page_table[rnd(at->num_pages)].phys_addr >> PAGE_SHIFT);
    get_page(held[num_held++]);
}

// Take single pages of the memory outside CMA, as the page cache would
static void
fragment(unsigned int n)
{
    while (n-- > 0 && num_other < MAX_OTHER)
    {
        unsigned long pfn = rnd(host_cma_pages ? host_cma_first : host_mem_pages);
        struct page *page = pfn_to_page(pfn);

        if (page->owned)
            continue;
        host_take_page(page);
        other[num_other++] = page;
    }
}

static void
unfragment(unsigned int n)
{
    while (n-- > 0 && num_other > 0)
    {
        unsigned int k = rnd(num_other);

        __free_pages(other[k], 0);
        other[k] = other[--num_other];
    }
}

static void
run_works(void)
{
    host_strict_block_gfp = 0;
    host_run_work(&nv_block_reserve_work);
    host_run_work(&nv_block_cma_pending_work);
    host_run_work(&nv_mem_pool_trim_work);
    host_strict_block_gfp = 1;
}

static void
run_seed(unsigned int seed, unsigned long steps)
{
    unsigned int s;
    int with_cma = seed % 4 != 0;

    srandom(seed);
    host_mem_init((unsigned long)(NORMAL_BLOCKS + CMA_BLOCKS) << pageblock_order);
    host_cma_init(with_cma ? (unsigned long)NORMAL_BLOCKS << pageblock_order : 0,
                  with_cma ? (unsigned long)CMA_BLOCKS << pageblock_order : 0);
    if (!with_cma)
        fragment(1 + rnd(CMA_BLOCKS << pageblock_order) / 64);  // keep the sizes alike
    owner = calloc(host_mem_pages, 1);
    sysmem_block_reserve_mb = 4 * (1 + rnd(4));
    host_high_wmark = rnd(2) ? 0 : rnd(host_mem_pages / 2);
    host_strict_block_gfp = 1;

    nv_block_reserve_init();
    check_state();

    for (step_no = 1; step_no <= steps; step_no++)
    {
        unsigned long r = rnd(100);

        host_alloc_fail = rnd(10) == 0 ? (int)rnd(4) : -1;
        host_cma_fail = rnd(10) == 0 ? (int)rnd(2) : -1;
        host_xa_fail = rnd(20) == 0 ? 0 : -1;
        host_uc_fail = rnd(40) == 0;

        if (r < 30)
            do_alloc();
        else if (r < 55)
        {
            s = rnd(MAX_ALLOCS);
            if (allocs[s].live)
                do_free(s);
        }
        else if (r < 62)
            hold_page();
        else if (r < 68)
            drop_held(1 + rnd(4));
        else if (r < 74)
            fragment(rnd(2) ? rnd(64) : rnd(2048));
        else if (r < 80)
            unfragment(rnd(2) ? rnd(64) : rnd(2048));
        else if (r < 94)
        {
            jiffies += rnd(4) ? rnd(10 * HZ) : rnd(120 * HZ);
            if (trace)
                fprintf(stderr, "step %lu: time +%lu\n", step_no, jiffies);
            run_works();
        }
        else
        {
            struct shrink_control sc = { .nr_to_scan = 1 + rnd(4) };
            unsigned long count = nv_block_reserve_shrinker_count(NULL, &sc);

            CHECK(count == (nv_block_reserve_blocks ? nv_block_reserve_blocks : SHRINK_EMPTY),
                  "shrinker counts %lu for %lu blocks", count, nv_block_reserve_blocks);
            nv_block_reserve_shrinker_scan(NULL, &sc);
            if (trace)
                fprintf(stderr, "step %lu: shrink %lu\n", step_no, sc.nr_to_scan);
        }
        host_alloc_fail = -1;
        host_cma_fail = -1;
        host_xa_fail = -1;
        host_uc_fail = 0;
        check_state();
    }

    // Tear down: everything back, the fake memory must be empty
    for (s = 0; s < MAX_ALLOCS; s++)
    {
        if (allocs[s].live)
            do_free(s);
    }
    drop_held(MAX_HELD);
    unfragment(MAX_OTHER);
    check_state();

    // Without other references, the pending CMA blocks go back on the next retry
    jiffies += NV_BLOCK_CMA_PENDING_PERIOD;
    run_works();
    check_state();
    CHECK(nv_block_cma_pending_blocks == 0, "%lu CMA blocks still pending without references",
          nv_block_cma_pending_blocks);
    nv_block_reserve_destroy();
    CHECK(host_node_stat[NR_KERNEL_MISC_RECLAIMABLE] == 0, "reclaimable %ld after teardown",
          host_node_stat[NR_KERNEL_MISC_RECLAIMABLE]);
    CHECK(atomic_long_read(&nv_block_cma_held) == 0, "%ld CMA blocks held after teardown",
          atomic_long_read(&nv_block_cma_held));
    CHECK(host_cma_lost == nv_block_cma_pending_xa.fails * NV_BLOCK_RESERVE_PAGES,
          "%lu CMA pages lost, %lu pending stores failed", host_cma_lost,
          nv_block_cma_pending_xa.fails);
    host_mem_check_empty();
    free(owner);
    host_mem_destroy();

    if (getenv("RESERVE_STATS"))
    {
        unsigned int e;

        printf("seed %u cma %d base %lu max %lu deferred %lu lost %lu:", seed, with_cma,
               nv_block_reserve_base, nv_block_reserve_max, deferred,
               nv_block_cma_pending_xa.fails);
        for (e = 0; e < NV_VRAM_PRESSURE_EVENT_COUNT; e++)
            if (events[e])
                printf(" %u=%lu", e, events[e]);
        printf("\n");
    }
}

int
main(int argc, char **argv)
{
    unsigned int seeds = argc > 1 ? (unsigned int)atoi(argv[1]) : 200;
    unsigned long steps = argc > 2 ? strtoul(argv[2], NULL, 0) : 300;
    unsigned int seed;

    trace = getenv("RESERVE_TRACE") != NULL;
    // Each seed in its own process: the reserve keeps its state in statics
    for (seed = 1; seed <= seeds; seed++)
    {
        pid_t pid = fork();
        int status;

        if (pid == 0)
        {
            run_seed(seed, steps);
            exit(0);
        }
        if (pid < 0 || waitpid(pid, &status, 0) != pid || !WIFEXITED(status) ||
            WEXITSTATUS(status) != 0)
        {
            fprintf(stderr, "seed %u failed\n", seed);
            return 1;
        }
    }
    printf("ok %u seeds of %lu steps\n", seeds, steps);
    return 0;
}
