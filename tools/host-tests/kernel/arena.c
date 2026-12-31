/*
 * The arena of pageblocks for small order-0 sysmem allocations ("nvidia:
 * serve small order-0 sysmem from an arena of pageblocks").
 *
 * The arena functions are cut out of nv-vm.c and run on a fake memory. A
 * random sequence of allocations, frees (some with a page still referenced
 * elsewhere), idle trims, shrinker scans and failures of every allocation
 * the arena makes is checked after each step against the state the arena
 * must have:
 *
 * - every page handed out is cleared and has the caching type of the
 *   allocation, and no page is handed out twice
 * - each block's free count matches its free map, dirty pages are free
 * - the block, empty-block, used-page and reserved counters and the
 *   reclaimable node counter match the blocks in the lists
 * - the arena never holds more blocks than its limit
 * - a page given back to the page allocator is write-back, and after the
 *   arena is torn down no page of the fake memory is left allocated
 *
 * usage: arena [seeds] [steps]   (exit 0 = all checks pass)
 *
 * SPDX-License-Identifier: MIT
 */
//@ covers "nvidia: serve small order-0 sysmem from an arena of pageblocks"
//@ requires kernel-open/nvidia/nv-vm.c "nv_arena_alloc"
//@ extract arena kernel-open/nvidia/nv-vm.c macro:NV_SYSMEM_BLOCK_ORDER macro:NV_SYSMEM_BLOCK_PAGES decl:sysmem_arena_mb decl:nv_arena_block_t macro:NV_ARENA_MAP_LONGS macro:NV_ARENA_FREE_MAP macro:NV_ARENA_DIRTY_MAP decl:nv_arena_lock decl:nv_arena_lists decl:nv_arena_blocks decl:nv_arena_reserved decl:nv_arena_used decl:nv_arena_limit decl:nv_arena_empty decl:nv_arena_last_demand decl:nv_arena_shrinker macro:NV_ARENA_IDLE macro:NV_ARENA_KEEP decl:nv_arena_xa nv_arena_block_of nv_arena_block_empty nv_arena_mod_empty nv_arena_pick nv_arena_take nv_arena_clear_pages nv_arena_grow_begin nv_arena_grow_abort nv_arena_add_block nv_arena_usable nv_arena_alloc nv_arena_free_pages nv_arena_release_block nv_arena_release_empty nv_arena_idle_trim nv_arena_shrinker_count nv_arena_shrinker_scan nv_arena_destroy
//@ local kernel/linux.c
//@ cflags -Wno-unused-parameter
//@ mutant no-empty-count-on-take kernel-open/nvidia/nv-vm.c "        if (nv_arena_block_empty(block))\n            nv_arena_mod_empty(block, -1);\n\n        while (n < max" "        while (n < max"
//@ mutant free-not-dirty kernel-open/nvidia/nv-vm.c "            __set_bit(k, NV_ARENA_DIRTY_MAP(block));\n            block->free++;" "            block->free++;"
//@ mutant lost-ignored kernel-open/nvidia/nv-vm.c "NvBool lost = (page_ref_count(page) != 1);" "NvBool lost = NV_FALSE;"
//@ mutant lost-stays-uncached kernel-open/nvidia/nv-vm.c "if (lost && block->uncached)" "if (0)"
//@ mutant limit-off-by-one kernel-open/nvidia/nv-vm.c "ok = nv_arena_reserved < nv_arena_limit;" "ok = nv_arena_reserved <= nv_arena_limit;"
//@ mutant no-grow-abort kernel-open/nvidia/nv-vm.c "            nv_arena_grow_abort();\n            break;" "            break;"
//@ mutant trim-below-keep kernel-open/nvidia/nv-vm.c "if (released == nr || nv_arena_empty[uncached] <= keep)" "if (released == nr)"
//@ mutant uc-failure-not-undone kernel-open/nvidia/nv-vm.c "        nv_set_page_range_memory_type(page, NV_SYSMEM_BLOCK_PAGES, NV_TRUE);\n        xa_erase" "        xa_erase"
//@ mutant vmap-clears-one-page kernel-open/nvidia/nv-vm.c "memset(ptr, 0, (size_t)num_pages * PAGE_SIZE);" "memset(ptr, 0, PAGE_SIZE);"
#include <stdio.h>
#include <stdlib.h>

#include "kernel/linux.h"
#include <nv-vram-pressure.h>

/* What the arena needs from nv-linux.h and the rest of nv-vm.c */

typedef struct
{
    unsigned long virt_addr;
    unsigned long phys_addr;
} nvidia_pte_t;

enum { NV_MEMORY_CACHED = 1, NV_MEMORY_UNCACHED = 2, NV_MEMORY_WRITECOMBINED = 3 };

typedef struct
{
    struct
    {
        NvBool aliased : 1;
        NvBool node    : 1;
        NvBool arena   : 1;
    } flags;
    unsigned int num_pages;
    unsigned int order;
    unsigned int cache_type;
    int node_id;
    nvidia_pte_t *page_table;
    unsigned int arena_first;
    unsigned int arena_pages;
} nv_alloc_t;

#define NV_MAY_SLEEP()                          1
#define NV_SET_BLOCK_MEMORY_TYPE_SUPPORTED      1
#define NV_NR_KERNEL_MISC_RECLAIMABLE_PRESENT   1
#define NV_GET_PAGE_STRUCT(phys)                pfn_to_page((phys) >> PAGE_SHIFT)

#define NV_MEM_POOL_TRIM_PERIOD (30 * HZ)
static struct delayed_work nv_mem_pool_trim_work;
static NvBool nv_mem_pool_trim_enabled = NV_TRUE;

static unsigned long events[NV_VRAM_PRESSURE_EVENT_COUNT];
static NvU64 event_bytes[NV_VRAM_PRESSURE_EVENT_COUNT];

void
os_vram_pressure_event(NvU32 event, NvU64 bytes)
{
    if (event >= NV_VRAM_PRESSURE_EVENT_COUNT)
        HOST_FAIL("event %u", event);
    events[event]++;
    event_bytes[event] += bytes;
}

static void
nv_alloc_set_page(nv_alloc_t *at, unsigned int page_idx, unsigned long virt_addr)
{
    unsigned long pfn = (virt_addr - (unsigned long)host_mem) >> PAGE_SHIFT;

    if (at->order != 0 || page_idx >= at->num_pages)
        HOST_FAIL("page %u of an allocation of %u", page_idx, at->num_pages);
    at->page_table[page_idx].virt_addr = virt_addr;
    at->page_table[page_idx].phys_addr = pfn << PAGE_SHIFT;
}

static int uc_fail;     /* changes to uncached that fail, from the next one on */

static int
nv_set_page_range_memory_type(struct page *page, NvU32 num_pages, NvBool bCached)
{
    if (!bCached && uc_fail)
    {
        // Like set_memory_uc() failing half-way: the first page changed
        host_set_pages_uc(page, 1, 1);
        return -12;
    }
    return host_set_pages_uc(page, num_pages, !bCached);
}

static int tail_enabled;    /* the pageblock reserve has a buddy pair to swap */

static struct page *
nv_block_reserve_take_tail(int nid, gfp_t gfp)
{
    if (!tail_enabled)
        return NULL;
    return alloc_pages_node(nid, gfp, pageblock_order);
}

#include "arena.inc"

/* The test */

#define BLOCKS      24                      /* fake memory in pageblocks */
#define MAX_ALLOCS  64
#define MAX_HELD    256

typedef struct
{
    nv_alloc_t at;
    int live;
} alloc_slot_t;

static alloc_slot_t allocs[MAX_ALLOCS];
static struct page *held[MAX_HELD];         /* pages referenced by another holder */
static unsigned int num_held;
static unsigned char *owner;                /* per pfn: allocation slot + 1, 0 if none */
static unsigned long step_no;
static int trace;

static unsigned long
rnd(unsigned long n)
{
    return (unsigned long)random() % n;
}

static void
fail(const char *what)
{
    fprintf(stderr, "FAIL step %lu: %s\n", step_no, what);
    exit(1);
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

static unsigned long
count_list(struct list_head *list, unsigned long *empty, long *reclaimable, unsigned long *out,
           int uncached)
{
    nv_arena_block_t *block;
    unsigned long n = 0;

    list_for_each_entry(block, list, list_node)
    {
        unsigned long pfn0 = page_to_pfn(block->page);
        unsigned int k, free = 0;

        CHECK(block->uncached == uncached, "block at %lu in the wrong list", pfn0);
        CHECK(pfn0 % NV_SYSMEM_BLOCK_PAGES == 0, "block at %lu not aligned", pfn0);
        CHECK(xa_load(&nv_arena_xa, pfn0 >> NV_SYSMEM_BLOCK_ORDER) == block,
              "block at %lu not in the xarray", pfn0);

        for (k = 0; k < NV_SYSMEM_BLOCK_PAGES; k++)
        {
            struct page *page = block->page + k;
            int is_free = test_bit(k, NV_ARENA_FREE_MAP(block));

            if (test_bit(k, NV_ARENA_DIRTY_MAP(block)))
                CHECK(is_free, "page %lu dirty but not free", pfn0 + k);
            if (is_free)
            {
                free++;
                CHECK(page->owned && page->ref == 1, "free page %lu has ref %d",
                      pfn0 + k, page->ref);
                CHECK(owner[pfn0 + k] == 0, "free page %lu held by allocation %d",
                      pfn0 + k, owner[pfn0 + k] - 1);
                CHECK(page->uc == uncached, "free page %lu has the wrong caching type", pfn0 + k);
            }
        }
        CHECK(free == block->free, "block at %lu: free %u, map has %u", pfn0, block->free, free);
        CHECK(block->free + block->lost <= NV_SYSMEM_BLOCK_PAGES, "block at %lu: free %u lost %u",
              pfn0, block->free, block->lost);
        *out += NV_SYSMEM_BLOCK_PAGES - block->free - block->lost;
        if (nv_arena_block_empty(block))
        {
            (*empty)++;
            *reclaimable += block->free;
        }
        n++;
    }
    return n;
}

static void
check_state(void)
{
    unsigned long empty[2] = { 0, 0 }, out = 0, blocks = 0, used = 0;
    long reclaimable = 0;
    unsigned int u, s, i;

    CHECK(!nv_arena_lock.held, "nv_arena_lock still held");
    for (u = 0; u < 2; u++)
    {
        unsigned long n = count_list(&nv_arena_lists[u], &empty[u], &reclaimable, &out, u);

        CHECK(n == nv_arena_blocks[u], "type %u: %lu blocks in the list, counter %lu",
              u, n, nv_arena_blocks[u]);
        CHECK(empty[u] == nv_arena_empty[u], "type %u: %lu empty blocks, counter %lu",
              u, empty[u], nv_arena_empty[u]);
        blocks += n;
    }
    CHECK(blocks == nv_arena_reserved, "%lu blocks, reserved %lu", blocks, nv_arena_reserved);
    CHECK(blocks <= nv_arena_limit || nv_arena_limit == 0, "%lu blocks over the limit %lu",
          blocks, nv_arena_limit);
    CHECK(reclaimable == host_node_stat[NR_KERNEL_MISC_RECLAIMABLE],
          "reclaimable %ld, counter %ld", reclaimable, host_node_stat[NR_KERNEL_MISC_RECLAIMABLE]);

    for (s = 0; s < MAX_ALLOCS; s++)
    {
        nv_alloc_t *at = &allocs[s].at;

        if (!allocs[s].live || !at->flags.arena)
            continue;
        for (i = at->arena_first; i < at->arena_first + at->arena_pages; i++)
        {
            struct page *page = NV_GET_PAGE_STRUCT(at->page_table[i].phys_addr);

            CHECK(nv_arena_block_of(page) != NULL, "page %lu of allocation %u not in a block",
                  page_to_pfn(page), s);
            used++;
        }
    }
    CHECK(used == nv_arena_used, "%lu arena pages out, nv_arena_used %lu", used, nv_arena_used);
    CHECK(used == out, "%lu arena pages out, the blocks miss %lu", used, out);
}

static void
do_alloc(void)
{
    unsigned int s, i, n;
    nv_alloc_t *at;
    gfp_t gfp = GFP_KERNEL | __GFP_NOWARN;

    for (s = 0; s < MAX_ALLOCS && allocs[s].live; s++)
        ;
    if (s == MAX_ALLOCS)
        return;

    at = &allocs[s].at;
    memset(at, 0, sizeof(*at));
    n = 1 + (rnd(4) == 0 ? rnd(NV_SYSMEM_BLOCK_PAGES - 1) : rnd(48));
    at->num_pages = n;
    at->cache_type = rnd(3) == 0 ? (rnd(2) ? NV_MEMORY_UNCACHED : NV_MEMORY_WRITECOMBINED)
                                 : NV_MEMORY_CACHED;
    at->page_table = calloc(n, sizeof(*at->page_table));

    if (nv_arena_usable(at))
    {
        unsigned int got = nv_arena_alloc(at, gfp, 0);

        if (got != 0)
        {
            at->flags.arena = NV_TRUE;
            at->arena_first = 0;
            at->arena_pages = got;
        }
        i = got;
    }
    else
        i = 0;

    // The rest as single pages, as nv_alloc_system_pages() does
    for (; i < n; i++)
    {
        struct page *page;
        int saved = host_alloc_fail;

        host_alloc_fail = -1;
        page = alloc_pages_node(0, gfp | __GFP_ZERO, 0);
        host_alloc_fail = saved;
        if (page == NULL)
            fail("fake memory exhausted");
        nv_alloc_set_page(at, i, (unsigned long)page_address(page));
    }

    for (i = 0; i < n; i++)
    {
        struct page *page = NV_GET_PAGE_STRUCT(at->page_table[i].phys_addr);
        unsigned long pfn = page_to_pfn(page);
        unsigned char *data = page_address(page);
        int arena = at->flags.arena && i < at->arena_pages;
        unsigned int k;

        CHECK(owner[pfn] == 0, "page %lu handed out to allocation %u, held by %d",
              pfn, s, owner[pfn] - 1);
        owner[pfn] = s + 1;
        for (k = 0; k < PAGE_SIZE; k++)
            CHECK(data[k] == 0, "page %lu handed out with byte %u = 0x%02x", pfn, k, data[k]);
        if (arena)
            CHECK(page->uc == (at->cache_type != NV_MEMORY_CACHED),
                  "page %lu has the wrong caching type", pfn);
        // The user writes to it
        memset(data, 0x5a, PAGE_SIZE);
    }
    allocs[s].live = 1;
    if (trace)
        fprintf(stderr, "step %lu: alloc %u: %u pages, type %u, %u from the arena\n",
                step_no, s, n, at->cache_type, at->flags.arena ? at->arena_pages : 0);
}

static void
do_free(void)
{
    unsigned int s = rnd(MAX_ALLOCS), i;
    nv_alloc_t *at = &allocs[s].at;

    if (!allocs[s].live)
        return;

    for (i = 0; i < at->num_pages; i++)
    {
        struct page *page = NV_GET_PAGE_STRUCT(at->page_table[i].phys_addr);

        owner[page_to_pfn(page)] = 0;
        // Another holder, such as a user mapping pinned by get_user_pages()
        if (rnd(16) == 0 && num_held < MAX_HELD)
        {
            get_page(page);
            held[num_held++] = page;
        }
        if (!(at->flags.arena && i >= at->arena_first && i < at->arena_first + at->arena_pages))
            put_page(page);
    }
    if (at->flags.arena)
        nv_arena_free_pages(at);
    CHECK(!at->flags.arena, "flags.arena still set after the free");
    if (trace)
        fprintf(stderr, "step %lu: free %u\n", step_no, s);
    free(at->page_table);
    allocs[s].live = 0;
}

static void
drop_held(unsigned int n)
{
    while (n-- > 0 && num_held > 0)
    {
        unsigned int k = rnd(num_held);
        struct page *page = held[k];

        held[k] = held[--num_held];
        put_page(page);
    }
}

static void
run_seed(unsigned int seed, unsigned long steps)
{
    unsigned long released;
    unsigned int s;

    srandom(seed);
    host_mem_init((unsigned long)BLOCKS << pageblock_order);
    owner = calloc(host_mem_pages, 1);
    memset(allocs, 0, sizeof(allocs));
    memset(events, 0, sizeof(events));
    host_node_stat[NR_KERNEL_MISC_RECLAIMABLE] = 0;
    num_held = 0;
    nv_arena_limit = 2 + rnd(8);
    tail_enabled = rnd(2);

    for (step_no = 0; step_no < steps; step_no++)
    {
        unsigned long r = rnd(100);

        // Failures of the next allocation steps of the arena
        host_alloc_fail = rnd(10) == 0 ? (int)rnd(3) : -1;
        host_xa_fail = rnd(20) == 0 ? 0 : -1;
        uc_fail = rnd(20) == 0;
        host_vmap_fail = rnd(2);

        if (r < 45)
            do_alloc();
        else if (r < 80)
            do_free();
        else if (r < 85)
            drop_held(1 + rnd(4));
        else if (r < 92)
        {
            jiffies += rnd(2) ? NV_ARENA_IDLE + 1 : rnd(HZ);
            if (trace)
                fprintf(stderr, "step %lu: idle trim at +%lu\n", step_no, jiffies);
            {
                unsigned long before[2] = { nv_arena_empty[0], nv_arena_empty[1] };
                unsigned int u;

                nv_arena_idle_trim();
                for (u = 0; u < 2; u++)
                    CHECK(nv_arena_empty[u] >= min(before[u], (unsigned long)NV_ARENA_KEEP),
                          "type %u: idle trim left %lu of %lu empty blocks", u,
                          nv_arena_empty[u], before[u]);
            }
        }
        else
        {
            struct shrink_control sc = { .nr_to_scan = 1 + rnd(4) };
            unsigned long count = nv_arena_shrinker_count(NULL, &sc);

            CHECK(count == SHRINK_EMPTY || count == nv_arena_empty[0] + nv_arena_empty[1],
                  "shrinker counts %lu", count);
            released = nv_arena_shrinker_scan(NULL, &sc);
            CHECK(released == SHRINK_STOP || released <= sc.nr_to_scan,
                  "shrinker released %lu of %lu", released, sc.nr_to_scan);
            if (trace)
                fprintf(stderr, "step %lu: shrink %lu -> %lu\n", step_no, sc.nr_to_scan, released);
        }
        host_alloc_fail = -1;
        host_xa_fail = -1;
        uc_fail = 0;
        check_state();
    }

    // Tear down: everything back, the fake memory must be empty
    for (s = 0; s < MAX_ALLOCS; s++)
    {
        if (allocs[s].live)
        {
            nv_alloc_t *at = &allocs[s].at;
            unsigned int i;

            for (i = 0; i < at->num_pages; i++)
            {
                struct page *page = NV_GET_PAGE_STRUCT(at->page_table[i].phys_addr);

                owner[page_to_pfn(page)] = 0;
                if (!(at->flags.arena && i < at->arena_pages))
                    put_page(page);
            }
            if (at->flags.arena)
                nv_arena_free_pages(at);
            free(at->page_table);
            allocs[s].live = 0;
        }
    }
    check_state();
    drop_held(MAX_HELD);
    nv_arena_destroy();
    CHECK(host_node_stat[NR_KERNEL_MISC_RECLAIMABLE] == 0, "reclaimable %ld after teardown",
          host_node_stat[NR_KERNEL_MISC_RECLAIMABLE]);
    host_mem_check_empty();
    free(owner);
    host_mem_destroy();
}

/*
 * Three blocks of one type run empty: the idle trim keeps NV_ARENA_KEEP of
 * them, but only once the type saw no demand for NV_ARENA_IDLE, and the
 * shrinker takes the rest.
 */
static void
run_idle_trim(void)
{
    unsigned int s, u;

    step_no = 0;
    host_mem_init((unsigned long)BLOCKS << pageblock_order);
    owner = calloc(host_mem_pages, 1);
    memset(allocs, 0, sizeof(allocs));
    host_node_stat[NR_KERNEL_MISC_RECLAIMABLE] = 0;
    num_held = 0;
    nv_arena_limit = 8;
    tail_enabled = 0;

    for (u = 0; u < 2; u++)
    {
        for (s = 0; s < 3; s++)
        {
            nv_alloc_t *at = &allocs[s].at;

            memset(at, 0, sizeof(*at));
            at->num_pages = NV_SYSMEM_BLOCK_PAGES - 1;
            at->cache_type = u ? NV_MEMORY_UNCACHED : NV_MEMORY_CACHED;
            at->page_table = calloc(at->num_pages, sizeof(*at->page_table));
            at->arena_pages = nv_arena_alloc(at, GFP_KERNEL, 0);
            CHECK(at->arena_pages == at->num_pages, "allocation %u got %u pages from the arena",
                  s, at->arena_pages);
            at->flags.arena = NV_TRUE;
            allocs[s].live = 1;
        }
        check_state();
        for (s = 0; s < 3; s++)
        {
            nv_arena_free_pages(&allocs[s].at);
            free(allocs[s].at.page_table);
            allocs[s].live = 0;
        }
        check_state();
        CHECK(nv_arena_empty[u] == 3, "type %u: %lu empty blocks after the frees", u,
              nv_arena_empty[u]);

        jiffies += NV_ARENA_IDLE / 2;
        CHECK(nv_arena_idle_trim(), "idle trim with 3 empty blocks reports nothing pending");
        CHECK(nv_arena_empty[u] == 3, "type %u: trimmed while in demand", u);

        jiffies += NV_ARENA_IDLE;
        CHECK(!nv_arena_idle_trim(), "idle trim reports work pending after the trim");
        check_state();
        CHECK(nv_arena_empty[u] == NV_ARENA_KEEP, "type %u: %lu empty blocks after the idle trim",
              u, nv_arena_empty[u]);
    }

    {
        struct shrink_control sc = { .nr_to_scan = 8 };

        CHECK(nv_arena_shrinker_count(NULL, &sc) == 2, "shrinker counts %lu",
              nv_arena_shrinker_count(NULL, &sc));
        CHECK(nv_arena_shrinker_scan(NULL, &sc) == 2, "shrinker released other than 2");
        check_state();
        CHECK(nv_arena_shrinker_count(NULL, &sc) == SHRINK_EMPTY, "shrinker not empty");
    }
    nv_arena_destroy();
    host_mem_check_empty();
    free(owner);
    host_mem_destroy();
    printf("ok idle trim\n");
}

int
main(int argc, char **argv)
{
    unsigned int seeds = argc > 1 ? (unsigned int)atoi(argv[1]) : 300;
    unsigned long steps = argc > 2 ? strtoul(argv[2], NULL, 0) : 400;
    const char *one = getenv("ARENA_SEED");
    unsigned int seed;

    trace = getenv("ARENA_TRACE") != NULL;
    run_idle_trim();
    if (one != NULL)
    {
        run_seed((unsigned int)atoi(one), steps);
        printf("ok seed %s\n", one);
        return 0;
    }
    for (seed = 1; seed <= seeds; seed++)
    {
        step_no = 0;
        run_seed(seed, steps);
    }
    printf("ok %u seeds x %lu steps\n", seeds, steps);
    return 0;
}
