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
int host_xa_fail = -1;
int host_vmap_fail = 0;
unsigned long jiffies = 1000000;
long host_node_stat[HOST_NR_STAT];
static struct workqueue_struct host_wq;
struct workqueue_struct *system_unbound_wq = &host_wq;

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
    if (index >= HOST_XA_MAX)
        HOST_FAIL("xarray index %lu out of range", index);
    if (!take_one(&host_xa_fail))
        return HOST_XA_ERR;
    old = xa->slot[index];
    xa->slot[index] = entry;
    return old;
}

void *
xa_erase(struct xarray *xa, unsigned long index)
{
    void *old = xa_load(xa, index);

    xa->slot[index] = NULL;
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
    if (!take_one(&host_alloc_fail))
        return NULL;

    for (pfn = 0; pfn + n <= host_mem_pages; pfn += n)
    {
        for (k = 0; k < n && !host_mem_map[pfn + k].owned; k++)
            ;
        if (k < n)
            continue;

        for (k = 0; k < n; k++)
        {
            host_mem_map[pfn + k].owned = 1;
            host_mem_map[pfn + k].ref = 0;
        }
        host_mem_map[pfn].ref = 1;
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
    page->owned = 0;
    page->ref = 0;
    memset(host_mem + pfn * PAGE_SIZE, HOST_POISON, PAGE_SIZE);
}

void
__free_pages(struct page *page, unsigned int order)
{
    unsigned long k;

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
        __free_pages(page, 0);
    }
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
