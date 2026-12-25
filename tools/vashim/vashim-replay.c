/*
 * vashim-replay: run the shim's decision core (vashim-core.c) over a trace written by trace-rm-map.bt, in trace
 * order, and report where the shim would have sent its corrective unmap.
 * The recorded results are applied as they happened (no fix was made in the recorded run), so every later decision
 * sees the same RM state as the real session.
 *   WOULD_FIX  the map this line records would have been preceded by an unmap at the live mapping's VA
 *   MISSED     the map was refused by RM and the shim would not have acted
 * Record layout as in va-collide.c (comm may contain spaces; fixed fields are counted from the end).
 * -s: the traced kernel module carried the ogkm fix dma_unmap_shift_normalized (vs_set_shift_normalized).
 * usage: vashim-replay [-s] TRACE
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
#include "vashim-core.h"

static uint64_t hx(const char *s) { return strtoull(s, NULL, 16); }

int main(int argc, char **argv)
{
    int sn = argc == 3 && strcmp(argv[1], "-s") == 0;
    if (argc != 2 + sn) {
        fprintf(stderr, "usage: %s [-s] TRACE\n", argv[0]);
        return 2;
    }
    vs_set_shift_normalized(sn);
    argv += sn;
    trace_file tf;
    if (trace_read(argv[1], &tf) != 0) {
        perror(argv[1]);
        return 2;
    }
    char copy[1024], *tok[64];
    long bad = 0, would = 0, would_refused = 0, would_ok = 0, missed = 0, refused = 0;
    for (size_t ri = 0; ri < tf.n; ri++) {
        const char *line = tf.r[ri].text;
        long ln = tf.r[ri].line;
        char k = line[0];
        snprintf(copy, sizeof copy, "%s", line);
        int n = 0;
        for (char *s = strtok(copy, " \t\n"); s && n < 64; s = strtok(NULL, " \t\n"))
            tok[n++] = s;
        int tail = k == 'M' ? 11 : k == 'U' ? 8 : 4;
        if (n < 5 + tail) {
            bad++;
            continue;
        }
        char **t = tok + n - tail;
        uint32_t tid = (uint32_t)strtoul(tok[3], NULL, 10);
        if (k == 'M') {
            vs_map_req r = { .client = (uint32_t)hx(t[0]), .device = (uint32_t)hx(t[1]), .dma = (uint32_t)hx(t[2]),
                             .mem = (uint32_t)hx(t[3]), .offset = hx(t[4]), .length = hx(t[5]),
                             .flags = (uint32_t)hx(t[6]) };
            uint64_t va_out = hx(t[9]);
            uint32_t st = (uint32_t)hx(t[10]);
            vs_fix fx;
            int w = vs_before_map(tid, &r, &fx);
            if (st != 0)
                refused++;
            if (w) {
                would++;
                if (st != 0)
                    would_refused++;
                else
                    would_ok++;
                printf("WOULD_FIX line %ld tid %u hDma %x hMemory %x: unmap at %llx (driver used %llx, flags %x size %llx); "
                       "recorded map status %x\n", ln, tid, r.dma, r.mem, (unsigned long long)fx.unmap.va,
                       (unsigned long long)fx.stale_va, fx.unmap.flags, (unsigned long long)fx.unmap.size, st);
            } else if (st != 0) {
                missed++;
                printf("MISSED line %ld tid %u hDma %x hMemory %x flags %x status %x\n", ln, tid, r.dma, r.mem, r.flags,
                       st);
            }
            vs_after_map(&r, va_out, st);
        } else if (k == 'U') {
            vs_unmap_req r = { .client = (uint32_t)hx(t[0]), .device = (uint32_t)hx(t[1]), .dma = (uint32_t)hx(t[2]),
                               .mem = (uint32_t)hx(t[3]), .flags = (uint32_t)hx(t[4]), .va = hx(t[5]),
                               .size = hx(t[6]) };
            vs_after_unmap(tid, &r, (uint32_t)hx(t[7]));
        } else {
            vs_after_free((uint32_t)hx(t[0]), (uint32_t)hx(t[2]), (uint32_t)hx(t[3]));
        }
    }
    vs_stats s;
    vs_get_stats(&s);
    printf("SUMMARY lines=%ld unparsed=%ld refused_maps=%ld would_fix=%ld (at refused maps %ld, at maps RM accepted %ld) "
           "missed=%ld\n", tf.lines, bad, refused, would, would_refused, would_ok, missed);
    trace_free(&tf);
    printf("CORE maps=%llu maps_failed=%llu unmaps=%llu unmaps_not_found=%llu unmaps_other_fail=%llu frees=%llu "
           "stale_dropped=%llu shift_dropped=%llu armed=%llu live_end=%llu live_max=%llu full=%d disabled=%d\n",
           (unsigned long long)s.maps, (unsigned long long)s.maps_failed, (unsigned long long)s.unmaps,
           (unsigned long long)s.unmaps_not_found, (unsigned long long)s.unmaps_other_fail,
           (unsigned long long)s.frees, (unsigned long long)s.stale_dropped, (unsigned long long)s.shift_dropped,
           (unsigned long long)s.armed,
           (unsigned long long)s.live, (unsigned long long)s.live_max, s.full, s.disabled);
    return 0;
}
