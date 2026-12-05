/*
 * trace-read: the M (map), U (unmap) and F (free) records of a trace written by trace-rm-map.bt, in time order.
 *
 * bpftrace prints from one buffer per CPU, so records from different CPUs can appear in the file out of time order
 * (measured in four game sessions: 1 to 173 records, up to 74 ms back). The tools replay RM state, which needs the
 * order in which the requests completed, so the records are sorted by their ns field. The sort is stable: records
 * with equal times keep their file order. Each record keeps its line number in the file, for the reports.
 * Used by va-collide.c, vashim-replay.c and vashim-check.c.
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Andrew Kapica
 */
#ifndef TRACE_READ_H
#define TRACE_READ_H

#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    uint64_t ns;
    long line; /* line number in the file, from 1 */
    char *text;
} trace_rec;

typedef struct {
    trace_rec *r;
    size_t n;
    long lines; /* all lines of the file */
} trace_file;

static int trace_rec_cmp(const void *a, const void *b)
{
    const trace_rec *x = a, *y = b;
    if (x->ns != y->ns)
        return x->ns < y->ns ? -1 : 1;
    return (x->line > y->line) - (x->line < y->line);
}

static void trace_free(trace_file *t)
{
    for (size_t i = 0; i < t->n; i++)
        free(t->r[i].text);
    free(t->r);
    memset(t, 0, sizeof *t);
}

/* Returns 0, or -1 with errno set (the file cannot be opened or read, or memory runs out). */
static int trace_read(const char *path, trace_file *t)
{
    memset(t, 0, sizeof *t);
    FILE *f = fopen(path, "r");
    if (!f)
        return -1;
    char *line = NULL;
    size_t cap = 0, have = 0;
    int err = 0;
    while (getline(&line, &cap, f) > 0) {
        t->lines++;
        char k = line[0];
        if ((k != 'M' && k != 'U' && k != 'F') || line[1] != ' ')
            continue;
        if (t->n == have) {
            size_t want = have ? have * 2 : 1u << 16;
            trace_rec *r = realloc(t->r, want * sizeof *r);
            if (!r) {
                err = ENOMEM;
                break;
            }
            t->r = r;
            have = want;
        }
        char *text = strdup(line);
        if (!text) {
            err = ENOMEM;
            break;
        }
        t->r[t->n].ns = strtoull(line + 2, NULL, 10);
        t->r[t->n].line = t->lines;
        t->r[t->n].text = text;
        t->n++;
    }
    /* getline() returned -1: the end of the file, or an error. A failed allocation inside it does not always set the
     * stream's error flag (glibc 2.35), so anything but the end of the file is an error. */
    if (!err && !feof(f))
        err = errno ? errno : EIO;
    free(line);
    fclose(f);
    if (err) {
        trace_free(t);
        errno = err;
        return -1;
    }
    qsort(t->r, t->n, sizeof *t->r, trace_rec_cmp);
    return 0;
}

#endif
