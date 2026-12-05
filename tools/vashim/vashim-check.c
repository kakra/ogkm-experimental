/*
 * vashim-check: check a shim session against the independent tracer (trace-rm-map.bt).
 *   1. Every FIX line of the shim's log must appear in the trace as the shim claims: after the driver's failed
 *      unmap at the stale VA (status 0x57), an unmap by the same thread of the same VA object at the real VA with
 *      status 0, then that thread's next map of the VA object with status 0 at the real VA. A VA object is its
 *      client and its handle: RM numbers handles per client.
 *   2. The shim saw every request: its last STATS/END counters equal the tracer's records for that process up to
 *      the counters' time (maps+maps_failed = M; unmaps+unmaps_not_found+unmaps_other_fail+fixes+fixes_failed = U;
 *      frees = F with status 0).
 * Record layout as in va-collide.c (comm may contain spaces; fixed fields are counted from the end). Trace times
 * and shim times are both CLOCK_MONOTONIC ns.
 * usage: vashim-check TRACE SHIMLOG PID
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

typedef struct {
    char k;
    uint64_t ns, va;
    uint32_t tid, cl, dma, st;
} rec;

static rec *r;
static size_t nr, cap;

static uint64_t hx(const char *s) { return strtoull(s, NULL, 16); }

int main(int argc, char **argv)
{
    if (argc != 4) {
        fprintf(stderr, "usage: %s TRACE SHIMLOG PID\n", argv[0]);
        return 2;
    }
    long pid = strtol(argv[3], NULL, 10);
    trace_file tf;
    if (trace_read(argv[1], &tf) != 0) {
        perror(argv[1]);
        return 2;
    }
    char *line = NULL, copy[1024], *tok[64];
    size_t lcap = 0;
    for (size_t ri = 0; ri < tf.n; ri++) { /* time order, so the searches below see the requests as they completed */
        char k = tf.r[ri].text[0];
        snprintf(copy, sizeof copy, "%s", tf.r[ri].text);
        int n = 0;
        for (char *s = strtok(copy, " \t\n"); s && n < 64; s = strtok(NULL, " \t\n"))
            tok[n++] = s;
        int tail = k == 'M' ? 11 : k == 'U' ? 8 : 4;
        if (n < 5 + tail || strtol(tok[2], NULL, 10) != pid)
            continue;
        char **t = tok + n - tail;
        if (nr == cap) {
            cap = cap ? cap * 2 : 1 << 16;
            r = realloc(r, cap * sizeof *r);
            if (!r)
                return 3;
        }
        rec *x = &r[nr++];
        x->k = k;
        x->ns = strtoull(tok[1], NULL, 10);
        x->tid = (uint32_t)strtoul(tok[3], NULL, 10);
        x->cl = (uint32_t)hx(t[0]);
        x->dma = (uint32_t)hx(t[2]);
        x->va = k == 'M' ? hx(t[9]) : k == 'U' ? hx(t[5]) : 0;
        x->st = (uint32_t)hx(t[tail - 1]);
    }
    trace_free(&tf);

    FILE *f = fopen(argv[2], "r");
    if (!f) {
        perror(argv[2]);
        return 2;
    }
    long fixes = 0, verified = 0, stale_seen = 0;
    unsigned long long c_ns = 0, c_maps = 0, c_mapsf = 0, c_un = 0, c_unnf = 0, c_unof = 0, c_frees = 0, c_fix = 0,
                       c_fixf = 0;
    int have_counters = 0;
    while (getline(&line, &lcap, f) > 0) {
        unsigned long long ns, len, at, was, mva;
        unsigned tid, cl, dev, dma, mem, fl, ust, mst;
        long urc, mrc;
        int p, er;
        if (sscanf(line,
                   "FIX pid %d tid %u mono_ns %llu client %x device %x hDma %x hMemory %x length %llx map_flags %x "
                   "unmap_at %llx driver_unmap_was_at %llx unmap_rc %ld errno %d unmap_status %x map_rc %ld "
                   "map_status %x map_va %llx",
                   &p, &tid, &ns, &cl, &dev, &dma, &mem, &len, &fl, &at, &was, &urc, &er, &ust, &mrc, &mst,
                   &mva) == 17) {
            fixes++;
            int ok_stale = 0, ok_unmap = 0, ok_map = 0;
            size_t i;
            for (i = 0; i < nr && r[i].ns <= ns; i++)
                if (r[i].k == 'U' && r[i].tid == tid && r[i].cl == cl && r[i].dma == dma)
                    ok_stale = r[i].va == was && r[i].st == 0x57; /* the last unmap of this VA object before */
            for (; i < nr; i++)
                if (r[i].tid == tid && r[i].cl == cl && r[i].dma == dma && r[i].k != 'F') {
                    if (!ok_unmap) {
                        ok_unmap = r[i].k == 'U' && r[i].va == at && r[i].st == 0;
                        if (!ok_unmap)
                            break;
                    } else {
                        ok_map = r[i].k == 'M' && r[i].va == at && r[i].st == 0;
                        break;
                    }
                }
            stale_seen += ok_stale;
            verified += ok_stale && ok_unmap && ok_map;
            printf("FIX tid %u hDma %x at %llx (driver used %llx): stale_unmap_0x57=%s fix_unmap_ok=%s remap_ok=%s "
                   "(shim: unmap_status %x map_status %x map_va %llx)\n",
                   tid, dma, at, was, ok_stale ? "yes" : "NO", ok_unmap ? "yes" : "NO", ok_map ? "yes" : "NO", ust,
                   mst, mva);
            continue;
        }
        char tag[8];
        if (sscanf(line,
                   "%7s pid %d mono_ns %llu maps %llu maps_failed %llu unmaps %llu unmaps_not_found %llu "
                   "unmaps_other_fail %llu frees %llu stale_dropped %*u armed %*u fixes %llu fixes_failed %llu",
                   tag, &p, &ns, &c_maps, &c_mapsf, &c_un, &c_unnf, &c_unof, &c_frees, &c_fix, &c_fixf) == 11 &&
            (strcmp(tag, "STATS") == 0 || strcmp(tag, "END") == 0)) {
            c_ns = ns;
            have_counters = 1;
        }
    }
    if (!feof(f)) { /* getline() failed before the end: a read error, or memory ran out (see trace-read.h) */
        perror(argv[2]);
        fclose(f);
        free(line);
        return 2;
    }
    fclose(f);
    free(line);
    printf("SUMMARY trace_records_for_pid=%zu fixes=%ld verified=%ld stale_unmap_before=%ld\n", nr, fixes, verified,
           stale_seen);
    if (have_counters) {
        unsigned long long m = 0, u = 0, fo = 0;
        for (size_t i = 0; i < nr && r[i].ns <= c_ns; i++) {
            m += r[i].k == 'M';
            u += r[i].k == 'U';
            fo += r[i].k == 'F' && r[i].st == 0;
        }
        printf("COUNTS at shim mono_ns %llu: trace M=%llu shim maps+maps_failed=%llu | trace U=%llu shim "
               "unmaps+not_found+other_fail+fixes+fixes_failed=%llu | trace F(status 0)=%llu shim frees=%llu\n",
               c_ns, m, c_maps + c_mapsf, u, c_un + c_unnf + c_unof + c_fix + c_fixf, fo, c_frees);
    } else
        printf("COUNTS none: no STATS/END line in the shim log\n");
    return 0;
}
