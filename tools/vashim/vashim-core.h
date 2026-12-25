/*
 * vashim: decision core, shared by the LD_PRELOAD shim (vashim.c) and the trace replay (vashim-replay.c), so the
 * replay checks the same code that runs in the game.
 *
 * It keeps the RM DMA mappings the process holds (from the results of its own map, unmap and free requests) and
 * recognises one pattern, measured on all 88 collisions of the first traced game session:
 *   1. an unmap of VA object hDma fails with NV_ERR_OBJECT_NOT_FOUND at VA V, while hDma holds exactly one
 *      mapping L, at a different VA ("armed", remembering the thread and the unmap's fields);
 *   2. the same thread then maps the same memory range (hMemory, offset, length) into the same hDma again.
 * In that case the caller first sends the unmap the driver meant, at L's real VA, then the original map.
 * Not thread-safe: the caller serialises every call.
 *
 * With vs_set_shift_normalized(1) (the kernel module carries the ogkm fix dma_unmap_shift_normalized) a successful
 * unmap that names no tracked VA is matched against the kernel's rule: when the VA object holds exactly one mapping,
 * the unmap has that mapping's length, and its VA lies above the mapping's start by less than SHIFT_MAX, the kernel
 * unmapped that whole mapping at its start, so its entry is dropped too. Without it the entry stayed, and the remap
 * that follows made the object count two mappings, which turned fixes off for that object for good.
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Andrew Kapica
 */
#ifndef VASHIM_CORE_H
#define VASHIM_CORE_H
#include <stdint.h>

#define VS_ST_OK 0x00u
#define VS_ST_OBJECT_NOT_FOUND 0x57u /* NV_ERR_OBJECT_NOT_FOUND */

typedef struct {
    uint32_t client, device, dma, mem, flags;
    uint64_t offset, length;
} vs_map_req;

typedef struct {
    uint32_t client, device, dma, mem, flags;
    uint64_t va, size;
} vs_unmap_req;

typedef struct {
    vs_unmap_req unmap;  /* the driver's failed unmap with its VA replaced by the live mapping's VA */
    uint64_t stale_va;   /* the VA the driver's unmap used */
} vs_fix;

typedef struct {
    uint64_t maps, maps_failed, unmaps, unmaps_not_found, unmaps_other_fail, frees;
    uint64_t stale_dropped; /* RM said "not found" at a VA the shim held: entry dropped */
    uint64_t shift_dropped; /* a shifted full unmap the kernel normalized: the mapping's entry dropped */
    uint64_t armed, fixes, fixes_failed;
    uint64_t live, live_max;
    int full;     /* the mapping table overflowed once: fixes are off for good */
    int disabled; /* fixes are off for good (full, or vs_disable) */
} vs_stats;

void vs_after_map(const vs_map_req *r, uint64_t va, uint32_t status);
void vs_after_unmap(uint32_t tid, const vs_unmap_req *r, uint32_t status);
void vs_after_free(uint32_t client, uint32_t obj, uint32_t status);
/* 1: send fix->unmap before this map, then report its status with vs_fix_done. 0: forward the map unchanged. */
int vs_before_map(uint32_t tid, const vs_map_req *r, vs_fix *fix);
void vs_fix_done(const vs_fix *fix, uint32_t status);
void vs_set_shift_normalized(int on); /* the kernel normalizes shifted full unmaps (see above) */
void vs_disable(void); /* the caller saw a request it cannot track: stop fixing for good */
void vs_get_stats(vs_stats *s);

#endif
