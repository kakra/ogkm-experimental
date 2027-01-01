/*
 * Host stand-in for the RM OS interface: only the calls that the driver files
 * compiled by the host tests use. The test environment defines them.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef HOST_TESTS_OS_H
#define HOST_TESTS_OS_H

#include "nvtypes.h"
#include "nvstatus.h"
#include "gpu/mem_mgr/rm_page_size.h"
#include "nvport/nvport.h"

#ifdef __cplusplus
extern "C" {
#endif

NV_STATUS osGetPerformanceCounter(NvU64 *pNs);
NV_STATUS osSchedule(void);
NvU8 osGetPageShift(void);
NvU32 osGetPageRefcount(NvU64 addr);
NvU32 osCountTailPages(NvU64 addr);
void osAllocReleasePage(NvU64 addr, NvU32 pageCount);
NV_STATUS osOfflinePageAtAddress(NvU64 address);
void osGetNumaMemoryUsage(NvS32 numaId, NvU64 *pFree, NvU64 *pTotal);

#ifdef __cplusplus
}
#endif

#endif
