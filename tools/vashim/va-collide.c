/*
 * va-collide: explain every refused RM DMA map in a trace written by trace-rm-map.bt.
 *
 * Replays the M (map), U (unmap) and F (free) records of the trace and keeps the set of mappings that RM still
 * holds, keyed by (client, hDma, va). For every map that RM refused (status != 0) it reports:
 *   - the mapping still held in the same hDma (the occupant): memory handle, VA, length, who mapped it and when;
 *   - every unmap sent for that hDma after the occupant was mapped: its VA, status and thread, and whether
 *     that VA belonged to another hDma at the time (the last successful map at that VA);
 *   - a verdict: MISADDRESSED_UNMAP (an unmap for this hDma failed with OBJECT_NOT_FOUND at a VA other than the
 *     occupant's), NO_UNMAP (no unmap for this hDma at all), or OTHER.
 * It also counts every failed unmap by whether the hDma still had a live mapping elsewhere at that moment
 * (which leaves a mapping behind) or had none (harmless).
 *
 * Record layout (comm may contain spaces, so the fixed fields are counted from the end of the line):
 *   M <ns> <pid> <tid> <comm...> c d dma mem off len fl fl2 va_in va_out st   (11 fields after comm)
 *   U <ns> <pid> <tid> <comm...> c d dma mem fl va size st                    (8)
 *   F <ns> <pid> <tid> <comm...> c parent obj st                              (4)
 * The trace does not record which handle is a memory object and which a virtual one, so a free removes every
 * live mapping whose hDma or hMemory equals the freed handle (RM drops those mappings when either is freed),
 * and a free of the client handle removes all of that client's mappings.
 *
 * usage: va-collide TRACE
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Andrew Kapica
 */
#define _POSIX_C_SOURCE 200809L
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "trace-read.h"

#define ST_OBJECT_NOT_FOUND 0x57u

typedef struct {
    uint64_t ns, len, va, off;
    uint32_t client, dma, mem, flags, tid;
    long line, seq; /* line in the file (reports); position in time order (comparisons) */
    char comm[32];
    int live;
    long prev_dma, prev_mem; /* previous map with the same (client, hDma) / (client, hMemory), -1 = none */
} Map;

typedef struct {
    uint64_t ns, va, size;
    uint32_t client, dma, mem, st, tid;
    long line, seq; /* line in the file (reports); position in time order (comparisons) */
    char comm[32];
} Unmap;

static Map *maps;     /* every successful map, in trace order; live = still held */
static size_t nmaps, capmaps;
static Unmap *unmaps; /* every unmap, in trace order */
static size_t nunmaps, capunmaps;

static void *grow(void *p, size_t *cap, size_t need, size_t elem)
{
    if (need <= *cap)
        return p;
    size_t c = *cap ? *cap * 2 : 4096;
    while (c < need)
        c *= 2;
    void *q = realloc(p, c * elem);
    if (!q) {
        fprintf(stderr, "out of memory\n");
        exit(3);
    }
    *cap = c;
    return q;
}

static uint64_t hx(const char *s) { return strtoull(s, NULL, 16); }

/* Open-addressing table: key (client << 32 | handle) -> index of the newest map with that key. */
typedef struct {
    uint64_t *key;
    long *val;
    size_t cap, used;
} Index;

static size_t slot(const Index *ix, uint64_t k)
{
    size_t i = (size_t)((k * 0x9e3779b97f4a7c15ull) >> 20) & (ix->cap - 1);
    while (ix->val[i] != -2 && ix->key[i] != k)
        i = (i + 1) & (ix->cap - 1);
    return i;
}

static long ix_get(const Index *ix, uint64_t k)
{
    if (!ix->cap)
        return -1;
    size_t i = slot(ix, k);
    return ix->val[i] == -2 ? -1 : ix->val[i];
}

static void ix_put(Index *ix, uint64_t k, long v)
{
    if ((ix->used + 1) * 2 > ix->cap) {
        Index n = { 0 };
        n.cap = ix->cap ? ix->cap * 2 : 1 << 16;
        n.key = calloc(n.cap, sizeof *n.key);
        n.val = malloc(n.cap * sizeof *n.val);
        if (!n.key || !n.val) {
            fprintf(stderr, "out of memory\n");
            exit(3);
        }
        for (size_t i = 0; i < n.cap; i++)
            n.val[i] = -2;
        for (size_t i = 0; i < ix->cap; i++)
            if (ix->val[i] != -2) {
                size_t j = slot(&n, ix->key[i]);
                n.key[j] = ix->key[i];
                n.val[j] = ix->val[i];
                n.used++;
            }
        free(ix->key);
        free(ix->val);
        *ix = n;
    }
    size_t i = slot(ix, k);
    if (ix->val[i] == -2)
        ix->used++;
    ix->key[i] = k;
    ix->val[i] = v;
}

static Index by_dma, by_mem;

static uint64_t key(uint32_t client, uint32_t h) { return (uint64_t)client << 32 | h; }

/* Split line into tokens in place; returns the count. */
static int split(char *line, char **tok, int max)
{
    int n = 0;
    for (char *s = strtok(line, " \t\n"); s && n < max; s = strtok(NULL, " \t\n"))
        tok[n++] = s;
    return n;
}

static void join_comm(char *dst, size_t cap, char **tok, int from, int to)
{
    dst[0] = '\0';
    for (int i = from; i < to; i++) {
        if (i > from)
            strncat(dst, " ", cap - strlen(dst) - 1);
        strncat(dst, tok[i], cap - strlen(dst) - 1);
    }
}

/* The live mapping of (client, dma) that covers va, or any live mapping of (client, dma) if va == UINT64_MAX. */
static Map *find_live(uint32_t client, uint32_t dma, uint64_t va)
{
    for (long i = ix_get(&by_dma, key(client, dma)); i >= 0; i = maps[i].prev_dma) {
        Map *m = &maps[i];
        if (!m->live)
            continue;
        if (va == UINT64_MAX || (va >= m->va && va < m->va + m->len))
            return m;
    }
    return NULL;
}

/* The last successful map at exactly va before position `before` in time order (any hDma of the client). */
static Map *last_map_at(uint32_t client, uint64_t va, long before)
{
    for (size_t i = nmaps; i-- > 0;) {
        Map *m = &maps[i];
        if (m->seq < before && m->client == client && m->va == va)
            return m;
    }
    return NULL;
}

int main(int argc, char **argv)
{
    if (argc != 2) {
        fprintf(stderr, "usage: %s TRACE\n", argv[0]);
        return 2;
    }
    trace_file tf;
    if (trace_read(argv[1], &tf) != 0) {
        perror(argv[1]);
        return 2;
    }
    char copy[1024];
    long bad = 0, nM = 0, nU = 0, nF = 0, nRefused = 0;
    long u_fail = 0, u_fail_leaves = 0, u_fail_harmless = 0;
    long v_mis = 0, v_mis_temp = 0, v_nounmap = 0, v_other = 0;
    char *tok[64];

    for (size_t ri = 0; ri < tf.n; ri++) {
        const char *line = tf.r[ri].text;
        long ln = tf.r[ri].line;
        strncpy(copy, line, sizeof copy - 1);
        copy[sizeof copy - 1] = '\0';
        int n = split(copy, tok, 64);
        int tail = line[0] == 'M' ? 11 : line[0] == 'U' ? 8 : 4;
        if (n < 4 + 1 + tail) {
            bad++;
            continue;
        }
        char **t = tok + n - tail;
        uint64_t ns = strtoull(tok[1], NULL, 10);
        uint32_t tid = (uint32_t)strtoul(tok[3], NULL, 10);
        char comm[32];
        join_comm(comm, sizeof comm, tok, 4, n - tail);

        if (line[0] == 'M') {
            nM++;
            uint32_t client = (uint32_t)hx(t[0]), dma = (uint32_t)hx(t[2]), mem = (uint32_t)hx(t[3]);
            uint64_t off = hx(t[4]), len = hx(t[5]), va_in = hx(t[8]), va_out = hx(t[9]);
            uint32_t fl = (uint32_t)hx(t[6]), st = (uint32_t)hx(t[10]);
            if (st == 0) {
                maps = grow(maps, &capmaps, nmaps + 1, sizeof *maps);
                Map *m = &maps[nmaps++];
                memset(m, 0, sizeof *m);
                *m = (Map){ .ns = ns, .len = len, .va = va_out, .off = off, .client = client, .dma = dma,
                            .mem = mem, .flags = fl, .tid = tid, .line = ln, .seq = (long)ri, .live = 1,
                            .prev_dma = ix_get(&by_dma, key(client, dma)),
                            .prev_mem = ix_get(&by_mem, key(client, mem)) };
                snprintf(m->comm, sizeof m->comm, "%s", comm);
                ix_put(&by_dma, key(client, dma), (long)(nmaps - 1));
                ix_put(&by_mem, key(client, mem), (long)(nmaps - 1));
                continue;
            }
            nRefused++;
            printf("REFUSED line %ld ns %llu tid %u %s: client %x hDma %x hMemory %x off %llx len %llx flags %x "
                   "va_in %llx status %x\n", ln, (unsigned long long)ns, tid, comm, client, dma, mem,
                   (unsigned long long)off, (unsigned long long)len, fl, (unsigned long long)va_in, st);
            Map *occ = find_live(client, dma, UINT64_MAX);
            if (!occ) {
                printf("  occupant: none live in this hDma (refusal not explained by this trace)\n");
                v_other++;
                continue;
            }
            printf("  occupant: hMemory %x at va %llx len %llx flags %x, mapped line %ld (%.3f s earlier) by tid %u %s\n",
                   occ->mem, (unsigned long long)occ->va, (unsigned long long)occ->len, occ->flags, occ->line,
                   (double)(ns - occ->ns) / 1e9, occ->tid, occ->comm);
            int seen = 0, mis = 0, same_mem_temp = 0;
            for (size_t i = 0; i < nunmaps; i++) {
                Unmap *u = &unmaps[i];
                if (u->seq < occ->seq || u->client != client || u->dma != dma)
                    continue;
                seen++;
                Map *prev = last_map_at(client, u->va, u->seq);
                printf("  unmap line %ld tid %u %s: va %llx status %x%s", u->line, u->tid, u->comm,
                       (unsigned long long)u->va, u->st, u->va == occ->va ? " (occupant's VA)" : " (NOT the occupant's VA)");
                if (prev && prev->dma != dma)
                    printf("; that VA was last mapped in hDma %x (hMemory %x, line %ld)", prev->dma, prev->mem,
                           prev->line);
                /* Did the occupant's own memory sit at that VA in another (temporary) hDma before this unmap? */
                Map *tmp = NULL;
                for (long j = ix_get(&by_mem, key(client, occ->mem)); j >= 0; j = maps[j].prev_mem)
                    if (maps[j].seq < u->seq && maps[j].va == u->va && maps[j].dma != dma) {
                        tmp = &maps[j];
                        break;
                    }
                if (tmp)
                    printf("; hMemory %x itself was mapped there in hDma %x (line %ld)", occ->mem, tmp->dma,
                           tmp->line);
                printf("\n");
                if (u->st == ST_OBJECT_NOT_FOUND && u->va != occ->va) {
                    mis = 1;
                    if (tmp)
                        same_mem_temp = 1;
                }
            }
            if (mis) {
                printf("  verdict: MISADDRESSED_UNMAP%s\n",
                       same_mem_temp ? " (at a VA where the same memory had been mapped in another hDma)" : "");
                v_mis++;
                v_mis_temp += same_mem_temp;
            } else if (!seen) {
                printf("  verdict: NO_UNMAP\n");
                v_nounmap++;
            } else {
                printf("  verdict: OTHER\n");
                v_other++;
            }
        } else if (line[0] == 'U') {
            nU++;
            uint32_t client = (uint32_t)hx(t[0]), dma = (uint32_t)hx(t[2]), mem = (uint32_t)hx(t[3]);
            uint64_t va = hx(t[5]), size = hx(t[6]);
            uint32_t st = (uint32_t)hx(t[7]);
            unmaps = grow(unmaps, &capunmaps, nunmaps + 1, sizeof *unmaps);
            Unmap *u = &unmaps[nunmaps++];
            memset(u, 0, sizeof *u);
            *u = (Unmap){ .ns = ns, .va = va, .size = size, .client = client, .dma = dma, .mem = mem, .st = st,
                          .tid = tid, .line = ln, .seq = (long)ri };
            snprintf(u->comm, sizeof u->comm, "%s", comm);
            if (st == 0) {
                Map *m = find_live(client, dma, va);
                if (m && m->va == va)
                    m->live = 0;
            } else {
                u_fail++;
                if (find_live(client, dma, UINT64_MAX))
                    u_fail_leaves++;
                else
                    u_fail_harmless++;
            }
        } else {
            nF++;
            uint32_t client = (uint32_t)hx(t[0]), obj = (uint32_t)hx(t[2]);
            uint32_t st = (uint32_t)hx(t[3]);
            if (st != 0)
                continue;
            if (obj == client) {
                for (size_t i = 0; i < nmaps; i++)
                    if (maps[i].client == client)
                        maps[i].live = 0;
                continue;
            }
            for (long i = ix_get(&by_dma, key(client, obj)); i >= 0; i = maps[i].prev_dma)
                maps[i].live = 0;
            for (long i = ix_get(&by_mem, key(client, obj)); i >= 0; i = maps[i].prev_mem)
                maps[i].live = 0;
        }
    }
    trace_free(&tf);
    printf("SUMMARY records M=%ld U=%ld F=%ld unparsed=%ld\n", nM, nU, nF, bad);
    printf("SUMMARY refused_maps=%ld misaddressed_unmap=%ld (of them at a VA the same memory held elsewhere: %ld) "
           "no_unmap=%ld other=%ld\n", nRefused, v_mis, v_mis_temp, v_nounmap, v_other);
    printf("SUMMARY failed_unmaps=%ld leaving_a_live_mapping_in_that_hDma=%ld with_no_live_mapping=%ld\n", u_fail,
           u_fail_leaves, u_fail_harmless);
    return 0;
}
