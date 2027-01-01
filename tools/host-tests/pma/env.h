/*
 * Test environment for the physical memory allocator (PMA) of the RM: the
 * real phys_mem_allocator.c, phys_mem_allocator_util.c and regmap.c of the
 * driver tree under test, linked against a model of the scrubber, a model of
 * UVM's eviction callback and the stand-ins in shim/.
 *
 * A PmaSys is one GPU's PMA with one region of video memory starting at
 * address 0. Several can exist at once; every call goes through env_*, which
 * makes the system current, so that the event counters land in the right one.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef HOST_TESTS_PMA_ENV_H
#define HOST_TESTS_PMA_ENV_H

#include "gpu/mem_mgr/phys_mem_allocator/phys_mem_allocator.h"
#include "gpu/mem_mgr/phys_mem_allocator/phys_mem_allocator_private.h"
#include "gpu/mem_mgr/phys_mem_allocator/phys_mem_allocator_util.h"
#include "gpu/mem_mgr/phys_mem_allocator/regmap.h"
#include "gpu/mem_mgr/mem_scrub.h"
#include "nv-vram-pressure.h"

#define FRAME   _PMA_64KB
#define ENV_MAX_FRAMES (12ull << 30 >> 16)   /* a 12 GiB card */
#define ENV_ADDR_FRAMES (ENV_MAX_FRAMES + 4096) /* frames of the address space the regions lie in */

typedef struct PmaSys PmaSys;

/* An operation run at a point where the PMA lock was just released. */
typedef void (*EnvInjectFn)(PmaSys *sys, void *arg);

struct PmaSys
{
    const char  *name;
    PMA         *pPma;
    OBJMEMSCRUB *pScrub;
    NvU64        frames;
    NvBool       scrubOnFree;
    /*
     * Regions of equal size, registered in order from env_base_frame, each at a
     * multiple of stride frames: PMA aligns the localizable part of a
     * region to PMA_LOCALIZED_MEMORY_RESERVE_SIZE and assumes regions of at
     * least that size. stride is 64 MiB, or the next multiple of it above
     * the size of a region.
     */
    NvU32        regions;
    NvU64        stride;
    /* os_pma_contig_fail_event: calls, frag_fail as the module counts it, last arguments */
    unsigned long cfCount, cfFragFail;
    NvU64        cfBytes, cfLargestFree, cfFreeBytes;
    /* Address frame of the first region (env_base_frame at creation) */
    NvU64        baseFrame;

    /* Scrubber model: finish submitted work at once (else on request) */
    NvBool       scrubImmediate;
    /* Eviction model: the callback fails instead of evicting */
    NvBool       evictFails;
    /* Scrubber model: submissions fail (scrubSubmitPages() returns an error) */
    NvBool       submitFails;

    /* Allocation id that owns each frame by address, 0 when free */
    NvU32        owner[ENV_ADDR_FRAMES];

    /* Pages the last successful env_alloc() got (less with ALLOW_PARTIAL) */
    NvLength     lastAllocated;

    /* PMA events counted by the os_pma_* hooks */
    NvU64        cheap[NV_PMA_CHEAP_EVENT_COUNT];
    NvU64        evictCalls;
    /* Calls of the discontiguous eviction and the range of the last one */
    NvU64        evictPagesCalls;
    NvU64        evictPagesBegin, evictPagesEnd;
    /* Model UVM's discontiguous eviction (whole unpinned root chunks) */
    NvBool       evictPagesModel;

    /* Injection: run fn after the inject_at-th release of the PMA lock */
    EnvInjectFn  injectFn;
    void        *injectArg;
    unsigned     injectAt;
    unsigned     releases;
    NvBool       injected;

    /* The last wait for the scrubber: calls, and what it asked for */
    unsigned     waitCalls;
    NvU64        waitPages;
    NvU64        waitPageSize;

    /* Hooks the test can put into the driver (//@ hook), off by default */
    NvBool       hookNoRunOff;  /* never skip the wait for want of a run */
};

/* os_pma_from_top(): requests of at least this many bytes go to the top (0: none) */
extern NvU64 env_from_top_bytes;

/* Address frame of the first region of the systems created from now on */
extern NvU64 env_base_frame;
/* Whether the block of the address frame is localized; localize it */
NvBool env_localized(PmaSys *sys, NvU64 frame);
void env_localize(PmaSys *sys, NvU64 frame);

/* Further PMA_INIT_* flags of the systems created from now on */
extern NvU32 env_init_flags;
/* os_pma_from_top_event() by failed, os_pma_from_top_skip_event() by reason */
extern NvU64 env_from_top_events[2];
extern NvU64 env_from_top_skips[8];

/* os_pma_small_best_fit(): requests below this many bytes go by best fit (0: none) */
extern NvU64 env_best_fit_below;
extern NvU64 env_best_fit_events[4];
/* os_pma_small_reserve(): the reserve and the largest request placed in it, in bytes */
extern NvU64 env_reserve_bytes, env_small_max_bytes;
extern NvU64 env_reserve_events[8];

/* Create a system with frames 64 KiB frames, optionally scrubbing on free. */
void env_create(PmaSys *sys, const char *name, NvU64 frames, NvBool scrubOnFree);
void env_create_regions(PmaSys *sys, const char *name, NvU64 frames, NvBool scrubOnFree,
                        NvU32 regions);
void env_destroy(PmaSys *sys);

/* Register the eviction callbacks (UVM model). */
void env_register_eviction(PmaSys *sys);

/*
 * Allocate count pages of pageSize. align is 0 for the default alignment.
 * id names the allocation in owner[] (non zero).
 */
NV_STATUS env_alloc(PmaSys *sys, NvU32 id, NvLength count, NvU64 pageSize,
                    NvU32 flags, NvU64 align, NvU64 *pPages);

/* The same with all options given (address range, alignment, ...). */
NV_STATUS env_alloc_opts(PmaSys *sys, NvU32 id, NvLength count, NvU64 pageSize,
                         PMA_ALLOCATION_OPTIONS *pOpts, NvU64 *pPages);

/* Free the pages of an allocation, as its owner would. */
void env_free(PmaSys *sys, NvU64 *pPages, NvLength count, NvU64 pageSize, NvU32 flag);

NV_STATUS env_pin(PmaSys *sys, NvU64 *pPages, NvLength count, NvU64 pageSize);

/* Finish the oldest n items of submitted scrub work (all with n < 0). */
void env_scrub_finish(PmaSys *sys, int n);

/* Do what the last wait of another system did, then collect finished work */
void env_wait_like(PmaSys *sys, NvU64 pages, NvU64 pageSize);
void env_collect(PmaSys *sys);

/* State of one frame as the regmap stores it (STATE_* | ATTRIB_*). */
/* The state of the frame at address frame * FRAME */
PMA_PAGESTATUS env_frame(PmaSys *sys, NvU64 frame);
/* The address frame of the n-th frame of all regions */
NvU64 env_nth_frame(PmaSys *sys, NvU64 n);

/* Arm an injection for the next PMA call of this system. */
void env_inject(PmaSys *sys, unsigned at, EnvInjectFn fn, void *arg);
/* Run an armed injection that did not fire, as if right after the call. */
NvBool env_inject_flush(PmaSys *sys);

/* Whether the allocator state (regmaps, scrub work) of two systems matches. */
NvBool env_same_state(PmaSys *a, PmaSys *b, char *why, size_t whyLen);

/* Print the frames of a system, one character each, for failure reports. */
void env_dump(PmaSys *sys);

#endif
