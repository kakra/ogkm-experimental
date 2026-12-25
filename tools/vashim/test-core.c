/*
 * Test of the decision core's rule for shifted full unmaps the kernel normalized (vs_set_shift_normalized,
 * vashim-core.c). VA object D holds one mapping of LEN bytes at BASE; a successful unmap that names no tracked VA
 * drops that entry only when the kernel fix is announced, the unmap has the mapping's length (not 0), D holds exactly
 * that one mapping, and the unmap's VA lies above BASE by less than 128 KiB (SHIFT_MAX):
 *   1  shifts of 0x1000, 0x10000 (64 KiB) and 0x1ffff drop the entry
 *   2  a shift of 0x20000 (128 KiB), a VA below BASE, size 0, another length, a second mapping in D, or the fix not
 *      announced leave it
 * usage: test-core   (exit 0 = all checks pass)
 *
 * SPDX-License-Identifier: MIT
 */
#include <stdio.h>

#include "vashim-core.h"

#define C 0xc1d00001u
#define D 0x5c000001u
#define BASE 0x200000000ull
#define LEN 0x200000ull

static int fails;
static void check(int ok, const char *what)
{
    printf("%s %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok)
        fails++;
}

static uint32_t next_mem = 0x5d000001u;

static void map_at(uint64_t va, uint64_t len)
{
    vs_map_req r = { .client = C, .device = 0xbeef0003u, .dma = D, .mem = next_mem++, .length = len };
    vs_after_map(&r, va, VS_ST_OK);
}

/* 1 if a successful unmap at VA with SIZE dropped an entry by the shift rule. D is emptied afterwards. */
static int dropped(uint64_t va, uint64_t size)
{
    vs_stats a, b;
    vs_get_stats(&a);
    vs_unmap_req u = { .client = C, .device = 0xbeef0003u, .dma = D, .va = va, .size = size };
    vs_after_unmap(1, &u, VS_ST_OK);
    vs_get_stats(&b);
    vs_after_free(C, D, VS_ST_OK);
    return b.shift_dropped == a.shift_dropped + 1 && b.live == a.live - 1;
}

int main(void)
{
    vs_set_shift_normalized(1);
    map_at(BASE, LEN);
    check(dropped(BASE + 0x1000, LEN), "1: a shift of 0x1000 drops the entry");
    map_at(BASE, LEN);
    check(dropped(BASE + 0x10000, LEN), "1: a shift of 64 KiB drops the entry");
    map_at(BASE, LEN);
    check(dropped(BASE + 0x1ffff, LEN), "1: a shift of 0x1ffff drops the entry");

    map_at(BASE, LEN);
    check(!dropped(BASE + 0x20000, LEN), "2: a shift of 128 KiB leaves it");
    map_at(BASE, LEN);
    check(!dropped(BASE - 0x1000, LEN), "2: a VA below the mapping leaves it");
    map_at(BASE, LEN);
    check(!dropped(BASE + 0x1000, 0), "2: size 0 leaves it");
    map_at(BASE, LEN);
    check(!dropped(BASE + 0x1000, LEN / 2), "2: another length leaves it");
    map_at(BASE, LEN);
    map_at(BASE + 2 * LEN, LEN);
    check(!dropped(BASE + 0x1000, LEN), "2: a second mapping in the VA object leaves it");
    vs_set_shift_normalized(0);
    map_at(BASE, LEN);
    check(!dropped(BASE + 0x1000, LEN), "2: without the kernel fix it stays");

    printf("%s %d failed\n", fails ? "TEST_FAIL" : "TEST_PASS", fails);
    return fails ? 1 : 0;
}
