/*
 * A small part of the Linux kernel interface on the host, for functions cut
 * out of kernel-open with //@ extract: lists, bitmaps, spinlocks, an xarray,
 * jiffies, and a page allocator over a fake memory of real host pages.
 *
 * The fake memory checks how pages are used: a page freed to it must be
 * write-back and hold one reference, a freed page is filled with a poison
 * pattern, and every allocation can be made to fail. Spinlocks check that
 * they are not taken twice or released unheld.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef HOST_LINUX_H
#define HOST_LINUX_H

#include <limits.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <nvtypes.h>

void host_fail(const char *file, int line, const char *fmt, ...)
    __attribute__((noreturn, format(printf, 3, 4)));
#define HOST_FAIL(...) host_fail(__FILE__, __LINE__, __VA_ARGS__)

/* Compiler and basic macros */

#define likely(x)       __builtin_expect(!!(x), 1)
#define unlikely(x)     __builtin_expect(!!(x), 0)
#define READ_ONCE(x)    (*(volatile typeof(x) *)&(x))
#define WRITE_ONCE(x, v) (*(volatile typeof(x) *)&(x) = (v))
#define min(a, b)       ((a) < (b) ? (a) : (b))
#define max(a, b)       ((a) > (b) ? (a) : (b))
#define container_of(ptr, type, member) \
    ((type *)((char *)(ptr) - offsetof(type, member)))
#define __FUNCTION__    __func__
#define wmb()           __sync_synchronize()
#define preempt_disable()   do { } while (0)
#define preempt_enable()    do { } while (0)

/* A WARN is a bug of the code under test */
#define WARN_ON(c)      ({ int __c = !!(c); if (__c) HOST_FAIL("WARN_ON(%s)", #c); __c; })
#define WARN_ON_ONCE(c) WARN_ON(c)

/* Lists */

struct list_head { struct list_head *next, *prev; };

#define LIST_HEAD_INIT(name) { &(name), &(name) }
#define LIST_HEAD(name) struct list_head name = LIST_HEAD_INIT(name)

static inline void INIT_LIST_HEAD(struct list_head *l) { l->next = l->prev = l; }
static inline int list_empty(const struct list_head *l) { return l->next == l; }

static inline void __list_add(struct list_head *n, struct list_head *prev, struct list_head *next)
{
    next->prev = n;
    n->next = next;
    n->prev = prev;
    prev->next = n;
}
static inline void list_add(struct list_head *n, struct list_head *h) { __list_add(n, h, h->next); }
static inline void list_add_tail(struct list_head *n, struct list_head *h) { __list_add(n, h->prev, h); }
static inline void list_del(struct list_head *e)
{
    e->next->prev = e->prev;
    e->prev->next = e->next;
    e->next = e->prev = NULL;   /* a second list_del crashes */
}
static inline void list_move(struct list_head *e, struct list_head *h)
{
    list_del(e);
    list_add(e, h);
}

#define list_entry(ptr, type, member) container_of(ptr, type, member)
#define list_first_entry(h, type, member) list_entry((h)->next, type, member)
#define list_first_entry_or_null(h, type, member) \
    (list_empty(h) ? NULL : list_first_entry(h, type, member))
#define list_next_entry(pos, member) list_entry((pos)->member.next, typeof(*(pos)), member)
#define list_for_each_entry(pos, h, member)                                 \
    for (pos = list_first_entry(h, typeof(*pos), member);                   \
         &pos->member != (h); pos = list_next_entry(pos, member))
#define list_for_each_entry_safe(pos, n, h, member)                         \
    for (pos = list_first_entry(h, typeof(*pos), member),                   \
         n = list_next_entry(pos, member);                                  \
         &pos->member != (h); pos = n, n = list_next_entry(n, member))

/* Bitmaps */

#define BITS_PER_LONG       64
#define BITS_TO_LONGS(n)    (((n) + BITS_PER_LONG - 1) / BITS_PER_LONG)
#define BIT_WORD(n)         ((n) / BITS_PER_LONG)
#define BIT_MASK(n)         (1UL << ((n) % BITS_PER_LONG))

static inline void __set_bit(unsigned long n, unsigned long *map) { map[BIT_WORD(n)] |= BIT_MASK(n); }
static inline void __clear_bit(unsigned long n, unsigned long *map) { map[BIT_WORD(n)] &= ~BIT_MASK(n); }
static inline int test_bit(unsigned long n, const unsigned long *map)
{
    return (map[BIT_WORD(n)] & BIT_MASK(n)) != 0;
}
static inline int __test_and_clear_bit(unsigned long n, unsigned long *map)
{
    int old = test_bit(n, map);
    __clear_bit(n, map);
    return old;
}
static inline unsigned long find_next_bit(const unsigned long *map, unsigned long size, unsigned long n)
{
    for (; n < size; n++)
        if (test_bit(n, map))
            return n;
    return size;
}
static inline unsigned long find_next_zero_bit(const unsigned long *map, unsigned long size, unsigned long n)
{
    for (; n < size; n++)
        if (!test_bit(n, map))
            return n;
    return size;
}
#define find_first_bit(map, size) find_next_bit(map, size, 0)
static inline void bitmap_fill(unsigned long *map, unsigned int n)
{
    unsigned int k;
    for (k = 0; k < n; k++)
        __set_bit(k, map);
}
static inline unsigned int bitmap_weight(const unsigned long *map, unsigned int n)
{
    unsigned int k, w = 0;
    for (k = 0; k < n; k++)
        w += test_bit(k, map);
    return w;
}
#define for_each_set_bit(bit, map, size)                                    \
    for ((bit) = find_next_bit(map, size, 0); (bit) < (size);               \
         (bit) = find_next_bit(map, size, (bit) + 1))

/* Spinlocks: only one thread, so a lock records whether it is held */

typedef struct { int held; const char *name; } spinlock_t;
#define DEFINE_SPINLOCK(x) spinlock_t x = { 0, #x }

void host_spin_lock(spinlock_t *l);
void host_spin_unlock(spinlock_t *l);
#define spin_lock(l)        host_spin_lock(l)
#define spin_unlock(l)      host_spin_unlock(l)
#define spin_lock_irqsave(l, f)         do { (f) = 0; host_spin_lock(l); } while (0)
#define spin_unlock_irqrestore(l, f)    do { (void)(f); host_spin_unlock(l); } while (0)
#define lockdep_assert_held(l) \
    do { if (!(l)->held) HOST_FAIL("%s not held", (l)->name); } while (0)

/* xarray: a map from small indices to pointers */

#define HOST_XA_MAX 4096
struct xarray { void *slot[HOST_XA_MAX]; };
#define DEFINE_XARRAY(x) struct xarray x
extern int host_xa_fail;    /* stores left that succeed, < 0 for all */
void *xa_load(struct xarray *xa, unsigned long index);
void *xa_store(struct xarray *xa, unsigned long index, void *entry, unsigned int gfp);
void *xa_erase(struct xarray *xa, unsigned long index);
#define HOST_XA_ERR ((void *)(intptr_t)-12)
#define xa_err(p) ((p) == HOST_XA_ERR ? -12 : 0)

/* Time */

#define HZ 1000
extern unsigned long jiffies;
#define time_after(a, b)    ((long)((b) - (a)) < 0)
#define time_before(a, b)   time_after(b, a)

/* Pages */

#define PAGE_SHIFT      12
#define PAGE_SIZE       (1UL << PAGE_SHIFT)
#ifndef pageblock_order
#define pageblock_order 9
#endif

typedef unsigned int gfp_t;
#define __GFP_DIRECT_RECLAIM    0x0001u
#define __GFP_RETRY_MAYFAIL     0x0002u
#define __GFP_ACCOUNT           0x0004u
#define __GFP_NORETRY           0x0008u
#define __GFP_NOWARN            0x0010u
#define __GFP_ZERO              0x0020u
#define __GFP_COMP              0x0040u
#define __GFP_KSWAPD_RECLAIM    0x0080u
#define GFP_NOWAIT              __GFP_KSWAPD_RECLAIM
#define GFP_KERNEL              (__GFP_DIRECT_RECLAIM | __GFP_KSWAPD_RECLAIM)

struct page
{
    int ref;                /* 0: free in the fake memory */
    int owned;              /* allocated: as a head, a tail or a split page */
    int uc;                 /* caching type is uncached */
    struct list_head lru;
};

/* The fake memory: host_mem_pages pages, aligned to its largest order */
extern struct page *host_mem_map;
extern unsigned char *host_mem;
extern unsigned long host_mem_pages;
extern int host_alloc_fail;     /* allocations left that succeed, < 0 for all */

void host_mem_init(unsigned long pages);
void host_mem_destroy(void);
unsigned long host_mem_free_pages(void);
void host_mem_check_empty(void);

#define page_to_pfn(p)      ((unsigned long)((p) - host_mem_map))
#define pfn_to_page(pfn)    (&host_mem_map[(pfn)])
#define page_address(p)     ((void *)(host_mem + page_to_pfn(p) * PAGE_SIZE))
#define page_ref_count(p)   ((p)->ref)
#define numa_mem_id()       0
#define page_pgdat(p)       ((void *)0)

struct page *alloc_pages_node(int nid, gfp_t gfp, unsigned int order);
void split_page(struct page *page, unsigned int order);
void __free_pages(struct page *page, unsigned int order);
#define __free_page(p) __free_pages(p, 0)
void get_page(struct page *page);
void put_page(struct page *page);
void clear_page(void *addr);
#define HOST_POISON 0xa5

/* Pages of the caching type set by set_memory_uc() and friends */
int host_set_pages_uc(struct page *page, unsigned long n, int uc);

#define VM_MAP 0
typedef int pgprot_t;
#define PAGE_KERNEL 0
#define pgprot_writecombine(p) (p)
extern int host_vmap_fail;
void *vmap(struct page **pages, unsigned int count, unsigned long flags, pgprot_t prot);
void vunmap(const void *addr);

/* Slab */

void *kzalloc(size_t size, gfp_t gfp);
void kfree(const void *p);

/* Node counters */

enum node_stat_item { NR_KERNEL_MISC_RECLAIMABLE, HOST_NR_STAT };
extern long host_node_stat[HOST_NR_STAT];
#define mod_node_page_state(pgdat, item, delta) (host_node_stat[item] += (delta))

/* Shrinkers */

struct shrink_control { unsigned long nr_to_scan; };
struct shrinker
{
    unsigned long (*count_objects)(struct shrinker *, struct shrink_control *);
    unsigned long (*scan_objects)(struct shrinker *, struct shrink_control *);
    int seeks;
};
#define SHRINK_STOP     (~0UL)
#define SHRINK_EMPTY    (~0UL - 1)
#define DEFAULT_SEEKS   2
#define NV_SHRINKER_ALLOC_PRESENT
static inline void shrinker_free(struct shrinker *s) { (void)s; }

/* Work */

struct workqueue_struct { int unused; };
struct delayed_work { int queued; };
extern struct workqueue_struct *system_unbound_wq;
static inline int queue_delayed_work(struct workqueue_struct *wq, struct delayed_work *w,
                                     unsigned long delay)
{
    (void)wq;
    (void)delay;
    w->queued++;
    return 1;
}

#endif
