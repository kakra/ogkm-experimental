/*
 * vashim: decision core (see vashim-core.h). Fixed-size tables, no allocation, so it can run inside any ioctl call
 * of the host process.
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Andrew Kapica
 */
#include "vashim-core.h"

#include <string.h>

#define CAP (1u << 16) /* live mappings held at once */
#define NB (1u << 16)  /* hash buckets per index */
/* Upper bound of the shift the kernel normalizes: it requires shift < the VA space's big page size (64 KiB or
 * 128 KiB on the GPUs it applies to); the shim takes the larger bound and relies on the OK status for the rest. */
#define SHIFT_MAX 0x20000ull

typedef struct {
    uint64_t offset, length, va;
    uint64_t arm_va, arm_size;
    uint32_t client, dma, mem;
    uint32_t arm_tid, arm_device, arm_mem, arm_flags;
    int32_t next_dma, next_mem; /* bucket chains; next_dma also links the free list */
    uint8_t used, armed;
} ent;

static ent e[CAP];
static int32_t head_dma[NB], head_mem[NB], free_head = -1;
static int ready, off, shift_norm;
static vs_stats st;

static uint32_t hash(uint32_t client, uint32_t h)
{
    uint64_t k = (uint64_t)client << 32 | h;
    return (uint32_t)((k * 0x9e3779b97f4a7c15ull) >> 48) & (NB - 1);
}

static void init(void)
{
    if (ready)
        return;
    for (uint32_t i = 0; i < NB; i++)
        head_dma[i] = head_mem[i] = -1;
    for (uint32_t i = 0; i < CAP; i++)
        e[i].next_dma = i + 1 < CAP ? (int32_t)(i + 1) : -1;
    free_head = 0;
    ready = 1;
}

static void unlink_from(int32_t *head, int32_t i, int by_dma)
{
    int32_t *p = head;
    while (*p >= 0 && *p != i)
        p = by_dma ? &e[*p].next_dma : &e[*p].next_mem;
    if (*p == i)
        *p = by_dma ? e[i].next_dma : e[i].next_mem;
}

static void drop(int32_t i)
{
    unlink_from(&head_dma[hash(e[i].client, e[i].dma)], i, 1);
    unlink_from(&head_mem[hash(e[i].client, e[i].mem)], i, 0);
    e[i].used = 0;
    e[i].armed = 0;
    e[i].next_dma = free_head;
    free_head = i;
    st.live--;
}

/* Number of live mappings in (client, dma); *one = one of them. */
static int in_dma(uint32_t client, uint32_t dma, int32_t *one)
{
    int n = 0;
    for (int32_t i = head_dma[hash(client, dma)]; i >= 0; i = e[i].next_dma)
        if (e[i].client == client && e[i].dma == dma) {
            n++;
            *one = i;
        }
    return n;
}

static int32_t find_at(uint32_t client, uint32_t dma, uint64_t va)
{
    for (int32_t i = head_dma[hash(client, dma)]; i >= 0; i = e[i].next_dma)
        if (e[i].client == client && e[i].dma == dma && e[i].va == va)
            return i;
    return -1;
}

static void disarm(uint32_t client, uint32_t dma)
{
    for (int32_t i = head_dma[hash(client, dma)]; i >= 0; i = e[i].next_dma)
        if (e[i].client == client && e[i].dma == dma)
            e[i].armed = 0;
}

void vs_after_map(const vs_map_req *r, uint64_t va, uint32_t status)
{
    init();
    if (status != VS_ST_OK) {
        st.maps_failed++;
        return;
    }
    st.maps++;
    disarm(r->client, r->dma);
    if (free_head < 0) { /* untracked mapping from now on: the state is incomplete, so never fix again */
        st.full = 1;
        off = 1;
        return;
    }
    int32_t i = free_head;
    free_head = e[i].next_dma;
    ent *x = &e[i];
    memset(x, 0, sizeof *x);
    x->client = r->client;
    x->dma = r->dma;
    x->mem = r->mem;
    x->offset = r->offset;
    x->length = r->length;
    x->va = va;
    x->used = 1;
    uint32_t hd = hash(r->client, r->dma), hm = hash(r->client, r->mem);
    x->next_dma = head_dma[hd];
    head_dma[hd] = i;
    x->next_mem = head_mem[hm];
    head_mem[hm] = i;
    if (++st.live > st.live_max)
        st.live_max = st.live;
}

void vs_after_unmap(uint32_t tid, const vs_unmap_req *r, uint32_t status)
{
    init();
    if (status == VS_ST_OK) {
        st.unmaps++;
        int32_t i = find_at(r->client, r->dma, r->va);
        if (i >= 0)
            drop(i);
        else if (shift_norm && r->size != 0) {
            int32_t one = -1;
            if (in_dma(r->client, r->dma, &one) == 1 && r->va > e[one].va && r->va - e[one].va < SHIFT_MAX &&
                r->size == e[one].length) {
                drop(one);
                st.shift_dropped++;
            }
        }
        disarm(r->client, r->dma);
        return;
    }
    if (status != VS_ST_OBJECT_NOT_FOUND) {
        st.unmaps_other_fail++;
        return;
    }
    st.unmaps_not_found++;
    int32_t i = find_at(r->client, r->dma, r->va);
    if (i >= 0) { /* RM holds nothing at a VA the shim thought live: the shim missed a removal */
        drop(i);
        st.stale_dropped++;
    }
    int32_t one = -1;
    if (in_dma(r->client, r->dma, &one) != 1)
        return;
    ent *x = &e[one];
    if (x->va == r->va || (r->size != 0 && r->size != x->length))
        return;
    x->armed = 1;
    x->arm_tid = tid;
    x->arm_device = r->device;
    x->arm_mem = r->mem;
    x->arm_flags = r->flags;
    x->arm_va = r->va;
    x->arm_size = r->size;
    st.armed++;
}

void vs_after_free(uint32_t client, uint32_t obj, uint32_t status)
{
    init();
    if (status != VS_ST_OK)
        return;
    st.frees++;
    if (obj == client) {
        for (uint32_t i = 0; i < CAP; i++)
            if (e[i].used && e[i].client == client)
                drop((int32_t)i);
        return;
    }
    /* RM drops a mapping when its VA object or its memory object is freed. */
    for (int32_t i = head_dma[hash(client, obj)], nx; i >= 0; i = nx) {
        nx = e[i].next_dma;
        if (e[i].client == client && e[i].dma == obj)
            drop(i);
    }
    for (int32_t i = head_mem[hash(client, obj)], nx; i >= 0; i = nx) {
        nx = e[i].next_mem;
        if (e[i].client == client && e[i].mem == obj)
            drop(i);
    }
}

int vs_before_map(uint32_t tid, const vs_map_req *r, vs_fix *fix)
{
    init();
    int32_t one = -1;
    int n = in_dma(r->client, r->dma, &one);
    if (n == 0)
        return 0;
    const ent *x = &e[one];
    int ok = !off && n == 1 && x->armed && x->arm_tid == tid && x->mem == r->mem && x->offset == r->offset &&
             x->length == r->length;
    if (ok) {
        memset(fix, 0, sizeof *fix);
        fix->unmap.client = r->client;
        fix->unmap.device = x->arm_device;
        fix->unmap.dma = r->dma;
        fix->unmap.mem = x->arm_mem;
        fix->unmap.flags = x->arm_flags;
        fix->unmap.va = x->va;
        fix->unmap.size = x->arm_size;
        fix->stale_va = x->arm_va;
    }
    disarm(r->client, r->dma); /* an arm is used by the next map into its VA object, whatever it is */
    return ok;
}

void vs_fix_done(const vs_fix *fix, uint32_t status)
{
    init();
    int32_t i = find_at(fix->unmap.client, fix->unmap.dma, fix->unmap.va);
    if (status == VS_ST_OK)
        st.fixes++;
    else {
        st.fixes_failed++;
        if (status != VS_ST_OBJECT_NOT_FOUND)
            return;
        st.stale_dropped++;
    }
    if (i >= 0)
        drop(i);
}

void vs_set_shift_normalized(int on) { shift_norm = on != 0; }

void vs_disable(void) { off = 1; }

void vs_get_stats(vs_stats *s)
{
    *s = st;
    s->disabled = off;
}
