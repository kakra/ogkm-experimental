/*
 * The host side of kernel/linux.h: the fake memory, the xarray and the
 * checks of spinlocks.
 *
 * SPDX-License-Identifier: MIT
 */
#include <stdarg.h>
#include <sys/mman.h>

#include "kernel/linux.h"

struct page *host_mem_map;
unsigned char *host_mem;
unsigned long host_mem_pages;
int host_alloc_fail = -1;
int host_strict_block_gfp;
static unsigned long free_count, free_cma_count, cursor;
int host_xa_fail = -1;
int host_vmap_fail = 0;
unsigned long jiffies = 1000000;
long host_node_stat[HOST_NR_STAT];
static struct workqueue_struct host_wq;
struct workqueue_struct *system_unbound_wq = &host_wq;
int host_uc_fail;
struct cma host_cma;
struct cma *host_cma_default;
unsigned long host_cma_first, host_cma_pages, host_cma_lost;
int host_cma_fail = -1;
pg_data_t host_pgdat;
unsigned long host_high_wmark;

void
host_fail(const char *file, int line, const char *fmt, ...)
{
    va_list ap;

    fprintf(stderr, "FAIL %s:%d: ", file, line);
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fputc('\n', stderr);
    exit(1);
}

void
host_spin_lock(spinlock_t *l)
{
    if (l->held)
        HOST_FAIL("%s taken twice", l->name);
    l->held = 1;
}

void
host_spin_unlock(spinlock_t *l)
{
    if (!l->held)
        HOST_FAIL("%s released but not held", l->name);
    l->held = 0;
}

static int
take_one(int *budget)
{
    if (*budget == 0)
        return 0;
    if (*budget > 0)
        (*budget)--;
    return 1;
}

static void *
store(struct xarray *xa, unsigned long index, void *entry)
{
    void *old;

    if (index >= HOST_XA_MAX)
        HOST_FAIL("xarray index %lu out of range", index);
    if (!take_one(&host_xa_fail))
    {
        xa->fails++;
        return HOST_XA_ERR;
    }
    old = xa->slot[index];
    xa->slot[index] = entry;
    return old;
}

void *
__xa_store(struct xarray *xa, unsigned long index, void *entry, unsigned int gfp)
{
    (void)gfp;
    lockdep_assert_held(&xa->lock);
    return store(xa, index, entry);
}

void *
__xa_erase(struct xarray *xa, unsigned long index)
{
    void *old;

    lockdep_assert_held(&xa->lock);
    old = xa_load(xa, index);
    xa->slot[index] = NULL;
    return old;
}

unsigned long
host_xa_next(struct xarray *xa, unsigned long index)
{
    while (index < HOST_XA_MAX && xa->slot[index] == NULL)
        index++;
    return index;
}

void *
xa_load(struct xarray *xa, unsigned long index)
{
    if (index >= HOST_XA_MAX)
        HOST_FAIL("xarray index %lu out of range", index);
    return xa->slot[index];
}

void *
xa_store(struct xarray *xa, unsigned long index, void *entry, unsigned int gfp)
{
    void *old;

    (void)gfp;
    spin_lock(&xa->lock);
    old = store(xa, index, entry);
    spin_unlock(&xa->lock);
    return old;
}

void *
xa_erase(struct xarray *xa, unsigned long index)
{
    void *old;

    spin_lock(&xa->lock);
    old = __xa_erase(xa, index);
    spin_unlock(&xa->lock);
    return old;
}

/* The fake memory */

#define HOST_MAX_ORDER 10

void
host_mem_init(unsigned long pages)
{
    host_mem_pages = pages;
    host_mem_map = calloc(pages, sizeof(*host_mem_map));
    host_mem = mmap(NULL, pages * PAGE_SIZE, PROT_READ | PROT_WRITE,
                    MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (host_mem_map == NULL || host_mem == MAP_FAILED)
        HOST_FAIL("no memory for %lu fake pages", pages);
    memset(host_mem, HOST_POISON, pages * PAGE_SIZE);
    free_count = pages;
    free_cma_count = 0;
    cursor = 0;
}

static void
own(unsigned long pfn, int ref)
{
    if (host_mem_map[pfn].owned)
        HOST_FAIL("page %lu taken twice", pfn);
    host_mem_map[pfn].owned = 1;
    host_mem_map[pfn].ref = ref;
    free_count--;
    if (host_in_cma(pfn))
        free_cma_count--;
}

void
host_take_page(struct page *page)
{
    own(page_to_pfn(page), 1);
}

void
host_mem_destroy(void)
{
    munmap(host_mem, host_mem_pages * PAGE_SIZE);
    free(host_mem_map);
    host_mem_map = NULL;
    host_mem = NULL;
    host_mem_pages = 0;
}

unsigned long
host_mem_free_pages(void)
{
    unsigned long pfn, n = 0;

    for (pfn = 0; pfn < host_mem_pages; pfn++)
        n += !host_mem_map[pfn].owned;
    return n;
}

void
host_mem_check_empty(void)
{
    unsigned long pfn;

    for (pfn = 0; pfn < host_mem_pages; pfn++)
    {
        if (host_mem_map[pfn].owned)
            HOST_FAIL("page %lu still allocated (ref %d)", pfn, host_mem_map[pfn].ref);
    }
}

struct page *
alloc_pages_node(int nid, gfp_t gfp, unsigned int order)
{
    unsigned long n = 1UL << order;
    unsigned long pfn, k;

    (void)nid;
    if (order > HOST_MAX_ORDER)
        HOST_FAIL("order %u", order);
    if (host_strict_block_gfp && order >= pageblock_order && (gfp & __GFP_DIRECT_RECLAIM))
        HOST_FAIL("order %u allocation with direct reclaim", order);
    if (!take_one(&host_alloc_fail))
        return NULL;

    // Single pages from a cursor that goes round, larger ones from the bottom
    if (order == 0)
    {
        for (k = 0; k < host_mem_pages; k++)
        {
            pfn = (cursor + k) % host_mem_pages;
            if (!host_mem_map[pfn].owned && !host_in_cma(pfn))
                break;
        }
        if (k == host_mem_pages)
            return NULL;
        cursor = pfn + 1;
        own(pfn, 1);
        if (gfp & __GFP_ZERO)
            memset(host_mem + pfn * PAGE_SIZE, 0, PAGE_SIZE);
        return &host_mem_map[pfn];
    }

    for (pfn = 0; pfn + n <= host_mem_pages; pfn += n)
    {
        for (k = 0; k < n && !host_mem_map[pfn + k].owned && !host_in_cma(pfn + k); k++)
            ;
        if (k < n)
            continue;

        for (k = 0; k < n; k++)
            own(pfn + k, k == 0);
        if (gfp & __GFP_ZERO)
            memset(host_mem + pfn * PAGE_SIZE, 0, n * PAGE_SIZE);
        return &host_mem_map[pfn];
    }
    return NULL;
}

void
split_page(struct page *page, unsigned int order)
{
    unsigned long k;

    if (page->ref != 1)
        HOST_FAIL("split of page %lu with ref %d", page_to_pfn(page), page->ref);
    for (k = 1; k < (1UL << order); k++)
    {
        if (!page[k].owned || page[k].ref != 0)
            HOST_FAIL("split of page %lu: tail %lu not part of it", page_to_pfn(page), k);
        page[k].ref = 1;
    }
}

static void
free_one(struct page *page)
{
    unsigned long pfn = page_to_pfn(page);

    if (page->uc)
        HOST_FAIL("page %lu freed while uncached", pfn);
    if (!page->owned)
        HOST_FAIL("page %lu freed twice", pfn);
    page->owned = 0;
    page->ref = 0;
    free_count++;
    if (host_in_cma(pfn))
        free_cma_count++;
    memset(host_mem + pfn * PAGE_SIZE, HOST_POISON, PAGE_SIZE);
}

void
__free_pages(struct page *page, unsigned int order)
{
    unsigned long k;

    if (host_in_cma(page_to_pfn(page)))
        HOST_FAIL("page %lu of the CMA area given to the page allocator", page_to_pfn(page));
    // Like the kernel: another reference keeps a single page
    if (order == 0 && page->owned && page->ref > 1)
    {
        page->ref--;
        return;
    }
    if (!page->owned || page->ref != 1)
        HOST_FAIL("free of page %lu with ref %d", page_to_pfn(page), page->ref);
    for (k = 1; k < (1UL << order); k++)
    {
        if (!page[k].owned || page[k].ref != 0)
            HOST_FAIL("free of order %u at page %lu: page %lu is split off",
                      order, page_to_pfn(page), page_to_pfn(page) + k);
    }
    for (k = 0; k < (1UL << order); k++)
        free_one(page + k);
}

void
get_page(struct page *page)
{
    if (page->ref <= 0)
        HOST_FAIL("get_page of free page %lu", page_to_pfn(page));
    page->ref++;
}

void
put_page(struct page *page)
{
    if (page->ref <= 0)
        HOST_FAIL("put_page of free page %lu", page_to_pfn(page));
    if (--page->ref == 0)
    {
        page->ref = 1;
        if (host_in_cma(page_to_pfn(page)))
        {
            host_cma_lost++;
            free_one(page);
        }
        else
        {
            __free_pages(page, 0);
        }
    }
}

unsigned long
__get_free_pages(gfp_t gfp, unsigned int order)
{
    struct page *page = alloc_pages_node(0, gfp, order);

    return page ? (unsigned long)page_address(page) : 0;
}

static struct page *
virt_to_page_checked(unsigned long addr)
{
    unsigned long off = addr - (unsigned long)host_mem;

    if (addr < (unsigned long)host_mem || off >= host_mem_pages * PAGE_SIZE || (off & (PAGE_SIZE - 1)))
        HOST_FAIL("address %#lx is no page of the fake memory", addr);
    return &host_mem_map[off >> PAGE_SHIFT];
}

void
free_pages(unsigned long addr, unsigned int order)
{
    if (addr != 0)
        __free_pages(virt_to_page_checked(addr), order);
}

/* The direct map */

static void
set_type(struct page *page, unsigned long n, int uc)
{
    unsigned long pfn = page_to_pfn(page);
    unsigned long k;
    unsigned long big = 1UL << pageblock_order;

    host_set_pages_uc(page, n, uc);
    for (k = 0; k < n; k++)
    {
        unsigned long p = pfn + k;
        unsigned long start = p & ~(big - 1);

        // The range must cover the whole 2 MiB page that holds p
        if (start < pfn || start + big > pfn + n)
            host_mem_map[p].split = 1;
    }
}

static int
set_range(unsigned long addr, int numpages, int uc)
{
    struct page *page = virt_to_page_checked(addr);

    if (uc && host_uc_fail)
    {
        // Fails half-way: the first page of a longer range changed
        if (numpages > 1)
            set_type(page, 1, 1);
        return -12;
    }
    set_type(page, numpages, uc);
    return 0;
}

int set_memory_uc(unsigned long addr, int numpages) { return set_range(addr, numpages, 1); }
int set_memory_wb(unsigned long addr, int numpages) { return set_range(addr, numpages, 0); }

static int
set_array(unsigned long *addr, int numpages, int uc)
{
    int k;

    for (k = 0; k < numpages; k++)
    {
        if (uc && host_uc_fail)
            return -12;
        set_type(virt_to_page_checked(addr[k]), 1, uc);
    }
    return 0;
}

int set_memory_array_uc(unsigned long *addr, int numpages) { return set_array(addr, numpages, 1); }

static int
set_page_array(struct page **pages, int numpages, int uc)
{
    int k;

    for (k = 0; k < numpages; k++)
    {
        if (uc && host_uc_fail)
            return -12;
        set_type(pages[k], 1, uc);
    }
    return 0;
}

int set_pages_array_uc(struct page **pages, int numpages) { return set_page_array(pages, numpages, 1); }
int set_pages_array_wb(struct page **pages, int numpages) { return set_page_array(pages, numpages, 0); }
int set_memory_array_wb(unsigned long *addr, int numpages) { return set_array(addr, numpages, 0); }

/* CMA */

void
host_cma_init(unsigned long first, unsigned long pages)
{
    unsigned long k;

    host_cma_first = first;
    host_cma_pages = pages;
    host_cma_lost = 0;
    host_cma_default = pages ? &host_cma : NULL;
    free_cma_count = 0;
    for (k = first; k < first + pages; k++)
        free_cma_count += !host_mem_map[k].owned;
}

struct page *
cma_alloc(struct cma *cma, unsigned long count, unsigned int align, bool no_warn)
{
    unsigned long step = 1UL << align;
    unsigned long pfn, k;

    (void)no_warn;
    if (cma != &host_cma)
        HOST_FAIL("cma_alloc of an unknown area");
    if (!take_one(&host_cma_fail))
        return NULL;
    for (pfn = (host_cma_first + step - 1) & ~(step - 1);
         pfn + count <= host_cma_first + host_cma_pages; pfn += step)
    {
        for (k = 0; k < count && !host_mem_map[pfn + k].owned; k++)
            ;
        if (k < count)
            continue;
        for (k = 0; k < count; k++)
            own(pfn + k, 1);
        return &host_mem_map[pfn];
    }
    return NULL;
}

bool
cma_release(struct cma *cma, const struct page *pages, unsigned long count)
{
    unsigned long pfn = page_to_pfn(pages);
    unsigned long k;

    if (cma != &host_cma)
        HOST_FAIL("cma_release to an unknown area");
    if (!host_in_cma(pfn) || !host_in_cma(pfn + count - 1))
        HOST_FAIL("cma_release of pages %lu+%lu outside the area", pfn, count);
    for (k = 0; k < count; k++)
    {
        if (!pages[k].owned || pages[k].ref != 1)
            HOST_FAIL("cma_release of page %lu with ref %d", pfn + k, pages[k].ref);
    }
    for (k = 0; k < count; k++)
        free_one(&host_mem_map[pfn + k]);
    return true;
}

unsigned long
zone_page_state(struct zone *zone, enum zone_stat_item item)
{
    (void)zone;
    return item == NR_FREE_PAGES ? free_count : free_cma_count;
}

/* Work */

int
queue_delayed_work(struct workqueue_struct *wq, struct delayed_work *w, unsigned long delay)
{
    (void)wq;
    if (w->queued)
        return 0;
    w->queued = 1;
    w->when = jiffies + delay;
    return 1;
}

int
mod_delayed_work(struct workqueue_struct *wq, struct delayed_work *w, unsigned long delay)
{
    int was = w->queued;

    (void)wq;
    w->queued = 1;
    w->when = jiffies + delay;
    return was;
}

int
cancel_delayed_work_sync(struct delayed_work *w)
{
    int was = w->queued;

    if (w->running)
        HOST_FAIL("work cancelled from itself");
    w->queued = 0;
    return was;
}

int
host_run_work(struct delayed_work *w)
{
    if (!w->queued || time_before(jiffies, w->when))
        return 0;
    if (w->fn == NULL)
        HOST_FAIL("work without a function");
    w->queued = 0;
    w->running = 1;
    w->fn(&w->work);
    w->running = 0;
    return 1;
}

void
clear_page(void *addr)
{
    memset(addr, 0, PAGE_SIZE);
}

int
host_set_pages_uc(struct page *page, unsigned long n, int uc)
{
    unsigned long k;

    for (k = 0; k < n; k++)
    {
        if (!page[k].owned)
            HOST_FAIL("caching type of free page %lu changed", page_to_pfn(page + k));
        page[k].uc = uc;
    }
    return 0;
}

/* vmap: a buffer that is copied to the pages on vunmap */

static struct
{
    void *buf;
    struct page **pages;
    unsigned int count;
} host_vmapping;

void *
vmap(struct page **pages, unsigned int count, unsigned long flags, pgprot_t prot)
{
    unsigned int k;

    (void)flags;
    (void)prot;
    if (host_vmap_fail || host_vmapping.buf != NULL)
        return NULL;
    host_vmapping.buf = malloc((size_t)count * PAGE_SIZE);
    host_vmapping.pages = malloc(count * sizeof(*pages));
    for (k = 0; k < count; k++)
    {
        host_vmapping.pages[k] = pages[k];
        memcpy((char *)host_vmapping.buf + (size_t)k * PAGE_SIZE, page_address(pages[k]), PAGE_SIZE);
    }
    host_vmapping.count = count;
    return host_vmapping.buf;
}

void
vunmap(const void *addr)
{
    unsigned int k;

    if (addr != host_vmapping.buf || addr == NULL)
        HOST_FAIL("vunmap of an unknown address");
    for (k = 0; k < host_vmapping.count; k++)
        memcpy(page_address(host_vmapping.pages[k]),
               (char *)host_vmapping.buf + (size_t)k * PAGE_SIZE, PAGE_SIZE);
    free(host_vmapping.buf);
    free(host_vmapping.pages);
    host_vmapping.buf = NULL;
}

void *
kzalloc(size_t size, gfp_t gfp)
{
    (void)gfp;
    if (!take_one(&host_alloc_fail))
        return NULL;
    return calloc(1, size);
}

void
kfree(const void *p)
{
    free((void *)p);
}

void *
kcalloc(size_t n, size_t size, gfp_t gfp)
{
    (void)gfp;
    if (!take_one(&host_alloc_fail))
        return NULL;
    return calloc(n ? n : 1, size);
}

int
nv_kthread_q_init_on_node(nv_kthread_q_t *q, const char *name, int node)
{
    (void)name;
    (void)node;
    q->stopped = 0;
    q->item = NULL;
    return 0;
}

void
nv_kthread_q_item_init(nv_kthread_q_item_t *item, void (*fn)(void *), void *arg)
{
    item->fn = fn;
    item->arg = arg;
    item->queued = 0;
    item->q = NULL;
}

int
nv_kthread_q_schedule_q_item(nv_kthread_q_t *q, nv_kthread_q_item_t *item)
{
    if (q->stopped)
        HOST_FAIL("item scheduled on a stopped queue");
    if (item->queued)
        return 0;
    item->queued = 1;
    item->q = q;
    q->item = item;
    return 1;
}

int
host_run_q_item(nv_kthread_q_item_t *item)
{
    if (!item->queued)
        return 0;
    item->queued = 0;
    item->fn(item->arg);
    return 1;
}

void
nv_kthread_q_stop(nv_kthread_q_t *q)
{
    if (q->item != NULL)
        host_run_q_item(q->item);
    q->stopped = 1;
}
