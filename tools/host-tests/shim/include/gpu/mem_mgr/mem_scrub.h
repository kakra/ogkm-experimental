/*
 * Host stand-in for the memory scrubber interface that PMA calls. The real
 * scrubber drives a copy engine; the test environment models its work list
 * (see pma/env.c). Only scrubListSize is read by PMA directly.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef HOST_TESTS_MEM_SCRUB_H
#define HOST_TESTS_MEM_SCRUB_H

#include "nvport/nvport.h"
#include "nvtypes.h"
#include "nvstatus.h"
#include "nvmisc.h"

#ifdef __cplusplus
extern "C" {
#endif

#define MAX_SCRUB_ITEMS 4096
#define SCRUBBER_SUBMIT_FLAGS_LOCALIZED_SCRUB NVBIT(0)

typedef struct SCRUB_NODE
{
    NvU64 id;
    NvU64 base;
    NvU64 size;
} SCRUB_NODE, *PSCRUB_NODE;

typedef struct OBJMEMSCRUB
{
    /* Work submitted and not yet handed back to PMA, done or not */
    NvLength    scrubListSize;
    /* Model state, see pma/env.c */
    SCRUB_NODE  items[MAX_SCRUB_ITEMS];
    NvBool      done[MAX_SCRUB_ITEMS];
    NvU64       nextId;
} OBJMEMSCRUB;

NV_STATUS scrubCheck(OBJMEMSCRUB *pScrubber, PSCRUB_NODE *ppList, NvU64 *size);
NV_STATUS scrubSubmitPages(OBJMEMSCRUB *pScrubber, NvU64 chunkSize, NvU64 *pages,
                           NvU64 pageCount, PSCRUB_NODE *ppList, NvU64 *size, NvU32 flags);
NV_STATUS scrubWaitPages(OBJMEMSCRUB *pScrubber, NvU64 chunkSize, NvU64 *pages, NvU32 pageCount);
NV_STATUS scrubWaitForAll(OBJMEMSCRUB *pScrubber);
NV_STATUS scrubCheckAndWaitForSize(OBJMEMSCRUB *pScrubber, NvU64 numPages, NvU64 pageSize,
                                   PSCRUB_NODE *ppList, NvU64 *pSize);

#ifdef __cplusplus
}
#endif

#endif
