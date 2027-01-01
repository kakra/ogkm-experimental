/*
 * Unmaps from a VirtualMemory: the resource server's split of its
 * inter-mappings (serverInterUnmapInternal(), serverInterUnmapMapping()
 * and the inter-mapping helpers), the RM side that splits the DMA mapping
 * records and frees the GPU mapping (virtmemUnmapFrom() with the partial
 * unmap alignment) and the record list (mapping_list.c), all cut out of
 * the driver, on the real btree, map and list containers. A model of the
 * GPU page tables stands behind dmaFreeMap().
 *
 * One VirtualMemory with a reserved VA range and four memories, of 4 KiB or
 * 64 KiB pages. A map places a range of a memory at free VA on mapping pages
 * of 4 KiB or 64 KiB, the last one possibly not filled, registers the DMA record and adds the inter-mapping, as the map
 * path leaves them. Random maps, full unmaps of an inter-mapping, partial
 * unmaps of any 4 KiB range, which may cover several inter-mappings or
 * none, with failures of dmaFreeMap() and of every allocation injected.
 * After every step:
 *
 *  - every DMA record starts on a mapping page, its btree key range is the
 *    one intermapPrepareDmaNode() gives it, and the mapping pages it touches
 *    map its own memory at its own offset;
 *  - every mapped page belongs to exactly one record;
 *  - every record lies inside an inter-mapping of its memory, so a later
 *    unmap can reach it, and the whole mapping pages inside an
 *    inter-mapping are mapped by its memory;
 *  - an unmap that failed and reported the mapping retained changed
 *    nothing on either side.
 *
 * At the end everything is unmapped, either by unmaps or by freeing the
 * VirtualMemory with leftover records: no page stays mapped, no record,
 * no inter-mapping, nothing allocated.
 *
 * The paths for an unmap whose start is no longer registered are not
 * reached that way: with the partial unmaps aligned to mapping pages on the
 * server side, the server's inter-mappings and the records stay equal, and
 * no unmap starts in a released page. The directed cases at the end build
 * the states those paths were written for (from before the partial unmap
 * rework) on the client side only, and call virtmemUnmapFrom() directly:
 *
 *  - nothing registered in the range: NV_OK, counted, nothing changed;
 *  - the request starts in a released page and the memory's remainder
 *    starts at the next mapping page: the overlap with it is unmapped, the
 *    rest stays mapped; a remainder that starts elsewhere, or of another
 *    memory, is left alone;
 *  - the start lies in a record of another memory placed in the released
 *    page: that record stays, the memory's own remainder is unmapped.
 *
 * Not reached: the checks of mismatched records and bounds, and the
 * failure paths of the device table insertion, which need a corrupt list.
 *
 * usage: dma-unmap [seeds [steps]]   (exit 0 = all checks pass)
 *
 * SPDX-License-Identifier: MIT
 */
//@ covers "fix(rm): align partial unmaps to mapping pages"
//@ covers "fix(rm): coordinate explicit unmap rollback"
//@ covers "fix(rm): stage DMA splits before unmapping"
//@ covers "fix(rm): prepare detached DMA split nodes"
//@ covers "nvidia: free leftover DMA mappings when a VirtualMemory is destroyed"
//@ covers "nvidia: treat an unmap of an unregistered DMA mapping range as a no-op"
//@ covers "nvidia: unmap the client remainder of a server fragment that starts in a hole"
//@ covers "nvidia: don't unmap another resource's DMA mapping found by VA in virtmemUnmapFrom"
//@ requires src/nvidia/src/kernel/mem_mgr/virtual_mem.c "_virtmemDmaMappingIsForeign"
//@ unit src/nvidia/src/libraries/containers/btree/btree.c
//@ unit src/nvidia/src/libraries/containers/map.c
//@ unit src/nvidia/src/libraries/containers/list.c
//@ extract resource src/nvidia/src/libraries/resserv/src/rs_resource.c refCreateInterMapping refDestroyInterMapping refAddInterMapping refRemoveInterMapping
//@ extract server src/nvidia/src/libraries/resserv/src/rs_server.c serverInterUnmapMapping serverInterUnmapInternal
//@ extract mapping src/nvidia/src/kernel/rmapi/mapping_list.c intermapCreateDmaMapping intermapPrepareDmaNode intermapRegisterDmaMapping intermapFreeDmaMapping intermapDelDmaMapping intermapGetDmaMapping
//@ extract virtmem src/nvidia/src/kernel/mem_mgr/virtual_mem.c _virtmemUsesHostManagedVas _virtmemMappingForbidsPartialUnmap _virtmemAlignPartialUnmap virtmemAlignPartialUnmapRange _virtmemDmaMappingIsForeign virtmemUnmapFrom_IMPL _virtmemFreeLeftoverDmaMappings
//@ mutant server-does-not-align src/nvidia/src/libraries/resserv/src/rs_server.c "                if (bTruePartial && (pMapperRef->pResource != NULL))" "                if (0)"
//@ mutant align-to-descriptor-pages src/nvidia/src/kernel/mem_mgr/virtual_mem.c "    effPageSize = NV_MAX(descPageSize, mapPageSize);" "    effPageSize = descPageSize;"
//@ mutant failed-free-not-retained src/nvidia/src/kernel/mem_mgr/virtual_mem.c "                *pParams->pbRetained = NV_TRUE;\n                status = dmaStatus;" "                status = dmaStatus;"
//@ mutant split-not-staged src/nvidia/src/kernel/mem_mgr/virtual_mem.c "        if (pParams->pbRetained != NULL && !pMemory->bRpcAlloc &&\n            pVirtualMemory->bReserveVaOnAlloc && !bIsIndirectPeer &&\n            !pDmaMappingInfo->bP2P &&\n            FLD_TEST_DRF(OS46, _FLAGS, _P2P_ENABLE, _NONE, pDmaMappingInfo->Flags))\n        {\n            PNODE pOriginal" "        if (0)\n        {\n            PNODE pOriginal"
//@ mutant server-keeps-split-of-retained src/nvidia/src/libraries/resserv/src/rs_server.c "        (pParams->pbRetained && *pParams->pbRetained)))" "        0))"
//@ mutant leftovers-stay-mapped src/nvidia/src/kernel/mem_mgr/virtual_mem.c "                dmaFreeMap(pGpu, GPU_GET_DMA(pGpu), pVas, pVirtualMemory, pDmaMappingInfo, 0);" ""
//@ mutant refused-split-leaks-node src/nvidia/src/kernel/mem_mgr/virtual_mem.c "            if (pLeftNode != NULL)\n                portMemFree(pLeftNode);" ""
//@ mutant unmap-descriptor-leaks src/nvidia/src/kernel/mem_mgr/virtual_mem.c "        memdescFree(pDmaMappingInfoUnmap->pMemDesc);\n        memdescDestroy(pDmaMappingInfoUnmap->pMemDesc);" ""
//@ mutant unregistered-fails src/nvidia/src/kernel/mem_mgr/virtual_mem.c "            os_vram_pressure_event(NV_VRAM_PRESSURE_DMA_UNMAP_UNREGISTERED, pParams->size);\n            return NV_OK;" "            os_vram_pressure_event(NV_VRAM_PRESSURE_DMA_UNMAP_UNREGISTERED, pParams->size);\n            return NV_ERR_INVALID_OBJECT_HANDLE;"
//@ mutant hole-no-search src/nvidia/src/kernel/mem_mgr/virtual_mem.c "                (pCandidate->DmaOffset == RM_ALIGN_UP(dmaOffset, pCandidate->mapPageSize)) &&" "                0 &&"
//@ mutant hole-any-start src/nvidia/src/kernel/mem_mgr/virtual_mem.c "                (pCandidate->DmaOffset == RM_ALIGN_UP(dmaOffset, pCandidate->mapPageSize)) &&" "                1 &&"
//@ mutant hole-takes-foreign src/nvidia/src/kernel/mem_mgr/virtual_mem.c "                !_virtmemDmaMappingIsForeign(pCandidate, pSrcMemoryRef))" "                1)"
//@ mutant hole-unmaps-all src/nvidia/src/kernel/mem_mgr/virtual_mem.c "            unmapSize = NV_MIN(unmapEnd, mappedHi) - dmaOffset;" "            unmapSize = mappedHi - dmaOffset;"
//@ mutant foreign-not-skipped src/nvidia/src/kernel/mem_mgr/virtual_mem.c "        _virtmemDmaMappingIsForeign(pDmaMappingInfo, pSrcMemoryRef))\n    {" "        0)\n    {"
//@ mutant no-right-remainder src/nvidia/src/kernel/mem_mgr/virtual_mem.c "    if (dmaOffset + unmapSize < pDmaMappingInfo->DmaOffset + pDmaMappingInfo->pMemDesc->Size)" "    if (0)"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "nvos.h"
#include "nvmisc.h"
#include "nv-fix-hits.h"
#include "nv-vram-pressure.h"
#include "containers/btree.h"
#include "containers/map.h"
#include "containers/list.h"
#include "utils/nvprintf.h"

/* ---- Stand-ins for the RM and resource server types ---- */

#define RS_STANDALONE 0
#define NV01_NULL_OBJECT 0
#define RMCFG_CLASS_NV50_P2P 1
#define RMCFG_FEATURE_PLATFORM_MODS 0
#define RM_PAGE_SIZE 0x1000ULL
#define RM_ALIGN_UP(v, a)   NV_ALIGN_UP64((NvU64)(v), (NvU64)(a))
#define RM_ALIGN_DOWN(v, a) NV_ALIGN_DOWN64((NvU64)(v), (NvU64)(a))
#define NV_IS_ALIGNED64(v, a) ((((NvU64)(v)) & ((NvU64)(a) - 1)) == 0)
#define VAS_ADDRESS_TRANSLATION(pVAS) 0
#define IS_VIRTUAL_WITH_SRIOV(pGpu) 0
#define GPU_GET_DMA(pGpu) NULL
#define ADDR_SYSMEM 1
#define ADDR_FBMEM  2
#define LEVEL_INFO 0
#define LEVEL_ERROR 1
#define NV_CHECK_TRUE_OR_GOTO(st, level, c, err, label) \
    do { if (!(c)) { (st) = (err); goto label; } } while (0)

typedef int NV_ADDRESS_SPACE;
typedef int ADDRESS_TRANSLATION;
typedef int GMMU_APERTURE;
typedef struct OBJGPU { struct { NvU32 iovaspaceId; } busInfo; } OBJGPU;
typedef struct OBJVASPACE { int unused; } OBJVASPACE;
typedef struct VirtMemAllocator VirtMemAllocator;

typedef struct MEMORY_DESCRIPTOR
{
    NvU64 Size;
    OBJGPU *pGpu;
    NvU64 pageSize;
    NvU64 offset;                       /* within the root */
    struct MEMORY_DESCRIPTOR *pRoot;    /* NULL for a root */
    int memIndex;
} MEMORY_DESCRIPTOR;

typedef struct RsResourceRef RsResourceRef;
typedef struct RsClient { NvHandle hClient; } RsClient;
typedef struct RsServer { PORT_MEM_ALLOCATOR *pAllocator; } RsServer;

enum { HOST_TYPE_RsResource, HOST_TYPE_RmResource, HOST_TYPE_Memory, HOST_TYPE_VirtualMemory };
typedef struct RsResource { int type; NvHandle handle; RsResourceRef *pRef; } RsResource;
typedef RsResource RmResource;
typedef struct Device { PNODE DevMemoryTable; RsResource res; } Device;
typedef struct Memory
{
    RsResource res;
    OBJGPU *pGpu;
    MEMORY_DESCRIPTOR *pMemDesc;
    NvBool bRpcAlloc;
    Device *pDevice;
} Memory;
typedef struct VirtualMemory
{
    Memory mem;
    NvBool bReserveVaOnAlloc;
    NvBool bAllowUnicastMapping;
    NvHandle hVASpace;
    PNODE pDmaMappingList;
    NODE devMemoryTableNode;
} VirtualMemory;

typedef struct _def_client_dma_mapping_info CLI_DMA_MAPPING_INFO, *PCLI_DMA_MAPPING_INFO;
struct _def_client_dma_mapping_info     /* as in rmapi/mapping_list.h */
{
    NvU64               DmaOffset;
    void               *KernelVAddr;
    void               *KernelPriv;
    NvU64               FbAperture;
    NvU64               FbApertureLen;
    MEMORY_DESCRIPTOR  *pMemDesc;
    NvU32               Flags;
    NvU32               Flags2;
    NvBool              bP2P;
    RsResourceRef      *pMemoryRef;
    NvU64               mapPageSize;
    GMMU_APERTURE       aperture;
    NvBool              bNeedL2InvalidateAtUnmap;
    ADDRESS_TRANSLATION addressTranslation;
};

typedef struct RsInterMapping RsInterMapping;
struct RsInterMapping
{
    RsResourceRef *pMapperRef;
    RsResourceRef *pMappableRef;
    RsResourceRef *pContextRef;
    ListNode       mappableNode;
    ListNode       contextNode;
    MapNode        interMappingNode;
    NvU32 flags;
    NvU32 flags2;
    NvU64 dmaOffset;
    NvU64 size;
    void *pMemDesc;
};
MAKE_INTRUSIVE_MAP(RsInterMappingMap, RsInterMapping, interMappingNode);
MAKE_MAP(RsInterMappingContextMap, RsInterMappingMap);
MAKE_INTRUSIVE_LIST(RsInterMappingBackRefMappableList, RsInterMapping, mappableNode);
MAKE_INTRUSIVE_LIST(RsInterMappingBackRefContextList, RsInterMapping, contextNode);

struct RsResourceRef
{
    NvHandle hResource;
    RsResource *pResource;
    RsInterMappingContextMap interMappingContextMap;
    RsInterMappingBackRefMappableList interBackRefsMappable;
    RsInterMappingBackRefContextList interBackRefsContext;
};

typedef struct RS_INTER_UNMAP_PARAMS
{
    NvU32  flags;
    NvU64  dmaOffset;
    NvU64  size;
    NvHandle hMappable;
    void  *pMemDesc;
    NvBool *pbRetained;
} RS_INTER_UNMAP_PARAMS;

typedef struct RS_RES_UNMAP_FROM_PARAMS
{
    OBJGPU *pGpu;
    NvHandle hMemory;
    NvHandle hBroadcastDevice;
    NvBool bSubdeviceHandleProvided;
    NvU32 flags;
    NvU64 dmaOffset;
    NvU64 size;
    void *pMemDesc;
    NvBool *pbRetained;
} RS_RES_UNMAP_FROM_PARAMS;

static void *
host_dynamic_cast(void *p, int type)
{
    RsResource *r = p;

    if (r == NULL)
        return NULL;
    switch (type)
    {
        case HOST_TYPE_Memory:
            return (r->type == HOST_TYPE_Memory || r->type == HOST_TYPE_VirtualMemory) ? p : NULL;
        case HOST_TYPE_VirtualMemory:
            return r->type == HOST_TYPE_VirtualMemory ? p : NULL;
        default:
            return p;
    }
}
#define dynamicCast(p, T) ((T *)host_dynamic_cast((void *)(p), HOST_TYPE_##T))
#define staticCast(p, T)  ((T *)(void *)(p))
#define RES_GET_CLIENT(p) (&host_client)
#define RES_GET_HANDLE(p) (((RsResource *)(void *)(p))->handle)
#define RES_GET_REF(p)    (((RsResource *)(void *)(p))->pRef)

static RsClient host_client = { 0xc1000001 };

/* ---- The test system ---- */

#define PG          RM_PAGE_SIZE
#define BIG         0x10000ULL
#define VA_PAGES    1024            /* 4 MiB of VA */
#define MEMS        4
#define MEM_PAGES   256             /* 1 MiB per memory */

static unsigned long step_no;

#define CHECK(c, ...)                                                       \
    do {                                                                    \
        if (!(c)) {                                                         \
            fprintf(stderr, "FAIL step %lu: %s: ", step_no, #c);            \
            fprintf(stderr, __VA_ARGS__);                                   \
            fputc('\n', stderr);                                            \
            exit(1);                                                        \
        }                                                                   \
    } while (0)

static unsigned long
rnd(unsigned long n)
{
    return (unsigned long)random() % n;
}

static OBJGPU gpu;
static OBJVASPACE vas;
static Device device;
static VirtualMemory vm;
static Memory mems[MEMS];
static MEMORY_DESCRIPTOR mem_desc[MEMS];
static RsResourceRef vm_ref, dev_ref, mem_ref[MEMS];
static RsServer server;
static PORT_MEM_ALLOCATOR server_alloc;

/* GPU page table model, 4 KiB pages */
static struct { int mem; NvU32 page; } pt[VA_PAGES];

static unsigned int free_fail_rate;     /* dmaFreeMap() fails one in this many */
static unsigned int alloc_fail_rate;    /* every allocation fails one in this many */
static unsigned long live_memdescs;
static int leftovers_allowed;           /* teardown dropped inter-mappings on purpose */

static int
inject_alloc_failure(void)
{
    return alloc_fail_rate != 0 && rnd(alloc_fail_rate) == 0;
}

static int
port_alloc_fail(PORT_MEM_ALLOCATOR *pAlloc, NvLength length)
{
    (void)pAlloc;
    (void)length;
    return inject_alloc_failure();
}

static int
nonpaged_fail(NvLength length)
{
    (void)length;
    return inject_alloc_failure();
}

/* ---- Stubs of the RM functions the cut out code calls ---- */

static unsigned long fix_hits[64], unregistered_unmaps, retained_unmaps;

void os_fix_hit_event(NvU32 event, NvU64 bytes) { (void)bytes; fix_hits[event % 64]++; }
void os_vram_pressure_event(NvU32 event, NvU64 bytes)
{
    (void)bytes;
    if (event == NV_VRAM_PRESSURE_DMA_UNMAP_UNREGISTERED)
        unregistered_unmaps++;
}

static NvBool gpuIsSplitVasManagementServerClientRmEnabled(OBJGPU *pGpu) { (void)pGpu; return NV_FALSE; }
static NvBool gpumgrCheckIndirectPeer(OBJGPU *a, OBJGPU *b) { (void)a; (void)b; return NV_FALSE; }
static NV_STATUS rmresCheckMemInterUnmap(RmResource *p, NvBool b) { (void)p; (void)b; return NV_OK; }
static NvBool resIsPartialUnmapSupported(RsResource *p) { (void)p; return NV_TRUE; }
static NvU32 resGetRefCount(RsResource *p) { (void)p; return 1; }
static NvBool refHasAncestor(RsResourceRef *a, RsResourceRef *b) { (void)a; (void)b; return NV_TRUE; }
#define NV_RM_RPC_UNMAP_MEMORY_DMA(pGpu, pParams, status) ((void)(pParams))

static NV_STATUS
clientGetResourceRef(RsClient *pClient, NvHandle h, RsResourceRef **ppRef)
{
    unsigned int m;

    (void)pClient;
    for (m = 0; m < MEMS; m++)
    {
        if (mem_ref[m].hResource == h)
        {
            *ppRef = &mem_ref[m];
            return NV_OK;
        }
    }
    return NV_ERR_OBJECT_NOT_FOUND;
}

static NV_STATUS
vaspaceGetByHandleOrDeviceDefault(RsClient *pClient, NvHandle hDevice, NvHandle hVASpace,
                                  OBJVASPACE **ppVas)
{
    (void)pClient;
    (void)hDevice;
    (void)hVASpace;
    *ppVas = &vas;
    return NV_OK;
}

static MEMORY_DESCRIPTOR *
memdescGetRootMemDesc(MEMORY_DESCRIPTOR *p, NvU64 *pOffset)
{
    if (pOffset != NULL)
        *pOffset = p->offset;
    return p->pRoot != NULL ? p->pRoot : p;
}

static NvU64 memdescGetPageSize(MEMORY_DESCRIPTOR *p, int at) { (void)at; return p->pageSize; }
static NV_ADDRESS_SPACE memdescGetAddressSpace(MEMORY_DESCRIPTOR *p) { (void)p; return ADDR_FBMEM; }

static NV_STATUS
memdescCreateSubMem(MEMORY_DESCRIPTOR **ppNew, MEMORY_DESCRIPTOR *pParent, OBJGPU *pGpu,
                    NvU64 offset, NvU64 size)
{
    MEMORY_DESCRIPTOR *p;

    (void)pGpu;
    CHECK(size != 0 && offset + size <= pParent->Size,
          "sub memory [0x%llx, +0x%llx) outside its parent of 0x%llx", (unsigned long long)offset,
          (unsigned long long)size, (unsigned long long)pParent->Size);
    if (inject_alloc_failure())
        return NV_ERR_NO_MEMORY;
    p = calloc(1, sizeof(*p));
    p->Size = size;
    p->pGpu = pParent->pGpu;
    p->pageSize = pParent->pageSize;
    p->offset = pParent->offset + offset;
    p->pRoot = pParent->pRoot != NULL ? pParent->pRoot : pParent;
    p->memIndex = pParent->memIndex;
    live_memdescs++;
    *ppNew = p;
    return NV_OK;
}

static void memdescFree(MEMORY_DESCRIPTOR *p) { (void)p; }

static void
memdescDestroy(MEMORY_DESCRIPTOR *p)
{
    if (p == NULL)
        return;
    CHECK(p->pRoot != NULL, "destroy of a root memory descriptor");
    CHECK(live_memdescs != 0, "more memory descriptors destroyed than created");
    live_memdescs--;
    free(p);
}

static void memdescUnmapOld(MEMORY_DESCRIPTOR *p, NvBool k, void *a, void *b) { (void)p; (void)k; (void)a; (void)b; }
static void memdescUnmapIommu(MEMORY_DESCRIPTOR *p, NvU32 id) { (void)p; (void)id; }
static void _virtmemFreeKernelMapping(OBJGPU *g, CLI_DMA_MAPPING_INFO *i) { (void)g; (void)i; }
static void dmaFreeBar1P2PMapping_HAL(VirtMemAllocator *d, CLI_DMA_MAPPING_INFO *i) { (void)d; (void)i; }

/*
 * Model of dmaFreeMap() on gpu_vaspace: frees the mapping pages the record
 * covers, rounded out to its mapping page size, as dmaFreeMapping_GM107()
 * does. Every page must be mapped by the record's memory.
 */
static NV_STATUS
dmaFreeMap(OBJGPU *pGpu, VirtMemAllocator *pDma, OBJVASPACE *pVas, VirtualMemory *pVm,
           CLI_DMA_MAPPING_INFO *pInfo, NvU32 flags)
{
    NvU64 g = pInfo->mapPageSize, lo, hi, p;
    int m = pInfo->pMemDesc->memIndex;

    (void)pGpu; (void)pDma; (void)pVas; (void)pVm; (void)flags;
    if (free_fail_rate != 0 && rnd(free_fail_rate) == 0)
        return NV_ERR_GENERIC;
    lo = RM_ALIGN_DOWN(pInfo->DmaOffset, g);
    hi = RM_ALIGN_UP(pInfo->DmaOffset + pInfo->pMemDesc->Size, g);
    for (p = lo / PG; p < hi / PG; p++)
    {
        CHECK(p < VA_PAGES && pt[p].mem == m,
              "dmaFreeMap of [0x%llx, 0x%llx) for memory %d frees page 0x%llx of memory %d",
              (unsigned long long)lo, (unsigned long long)hi, m, (unsigned long long)(p * PG),
              p < VA_PAGES ? pt[p].mem : -2);
    }
    for (p = lo / PG; p < hi / PG; p++)
        pt[p].mem = -1;
    return NV_OK;
}

/* The cut out driver code */
static NvBool _virtmemAlignPartialUnmap(VirtualMemory *, RsResource *, CLI_DMA_MAPPING_INFO *,
                                        NvU64, NvU64, NvU64 *, NvU64 *);
static NV_STATUS clientInterUnmap(RsClient *pClient, RsResourceRef *pMapperRef,
                                  RS_INTER_UNMAP_PARAMS *pParams);
NV_STATUS virtmemUnmapFrom_IMPL(VirtualMemory *pVirtualMemory, RS_RES_UNMAP_FROM_PARAMS *pParams);

#include "resource.inc"
#include "mapping.inc"
#include "virtmem.inc"
#include "server.inc"

/* rmclientInterUnmap(): the resource server's call into the RM */
static NV_STATUS
clientInterUnmap(RsClient *pClient, RsResourceRef *pMapperRef, RS_INTER_UNMAP_PARAMS *pParams)
{
    RS_RES_UNMAP_FROM_PARAMS p;

    (void)pClient;
    memset(&p, 0, sizeof(p));
    p.pGpu = &gpu;
    p.hMemory = pParams->hMappable;
    p.hBroadcastDevice = device.res.handle;
    p.flags = pParams->flags;
    p.dmaOffset = pParams->dmaOffset;
    p.size = pParams->size;
    p.pMemDesc = pParams->pMemDesc;
    p.pbRetained = pParams->pbRetained;
    return virtmemUnmapFrom_IMPL(dynamicCast(pMapperRef->pResource, VirtualMemory), &p);
}

/* ---- State checks ---- */

static RsInterMappingMap *
inter_mappings(void)
{
    return mapFind(&vm_ref.interMappingContextMap, dev_ref.hResource);
}

static int
mem_of_ref(RsResourceRef *ref)
{
    return ref != NULL ? (int)(ref - mem_ref) : -1;
}

/* A state of both sides, to compare around a retained unmap */
#define MAX_REC 512
typedef struct
{
    unsigned int nrec, nint;
    struct { NvU64 lo, hi, off, ks, ke; int mem; } rec[MAX_REC];
    struct { NvU64 lo, size; int mem; } in[MAX_REC];
    int pt_mem[VA_PAGES];
} Snapshot;

static void
snapshot(Snapshot *s)
{
    PNODE n = NULL;
    RsInterMappingMap *im = inter_mappings();
    unsigned int p;

    memset(s, 0, sizeof(*s));
    for (btreeEnumStart(0, &n, vm.pDmaMappingList); n != NULL; btreeEnumNext(&n, vm.pDmaMappingList))
    {
        CLI_DMA_MAPPING_INFO *i = n->Data;

        CHECK(s->nrec < MAX_REC, "too many records");
        s->rec[s->nrec].lo = i->DmaOffset;
        s->rec[s->nrec].hi = i->DmaOffset + i->pMemDesc->Size;
        s->rec[s->nrec].off = i->pMemDesc->offset;
        s->rec[s->nrec].ks = n->keyStart;
        s->rec[s->nrec].ke = n->keyEnd;
        s->rec[s->nrec].mem = mem_of_ref(i->pMemoryRef);
        s->nrec++;
    }
    if (im != NULL)
    {
        RsInterMapping *m;

        for (m = mapFindGEQ(im, 0); m != NULL; m = mapNext(im, m))
        {
            CHECK(s->nint < MAX_REC, "too many inter-mappings");
            s->in[s->nint].lo = m->dmaOffset;
            s->in[s->nint].size = m->size;
            s->in[s->nint].mem = mem_of_ref(m->pMappableRef);
            s->nint++;
        }
    }
    for (p = 0; p < VA_PAGES; p++)
        s->pt_mem[p] = pt[p].mem;
}

static void
check_state(void)
{
    static unsigned int covered[VA_PAGES];
    PNODE n = NULL;
    RsInterMappingMap *im = inter_mappings();
    NvU64 p;

    memset(covered, 0, sizeof(covered));
    for (btreeEnumStart(0, &n, vm.pDmaMappingList); n != NULL; btreeEnumNext(&n, vm.pDmaMappingList))
    {
        CLI_DMA_MAPPING_INFO *i = n->Data;
        NvU64 lo, hi, a, g;
        int m;
        NvBool reachable = NV_FALSE;

        CHECK(i != NULL && i->pMemDesc != NULL, "record without memory descriptor");
        lo = i->DmaOffset;
        hi = lo + i->pMemDesc->Size;
        g = i->mapPageSize;
        a = i->pMemDesc->pageSize;
        m = mem_of_ref(i->pMemoryRef);
        CHECK(m == i->pMemDesc->memIndex, "record [0x%llx, 0x%llx) of memory %d describes memory %d",
              (unsigned long long)lo, (unsigned long long)hi, m, i->pMemDesc->memIndex);
        CHECK(NV_IS_ALIGNED64(lo, g) && hi > lo,
              "record [0x%llx, 0x%llx) does not start on a mapping page of 0x%llx", (unsigned long long)lo,
              (unsigned long long)hi, (unsigned long long)g);
        CHECK(n->keyStart == RM_ALIGN_DOWN(lo, a) && n->keyEnd == RM_ALIGN_UP(hi, a) - 1,
              "record [0x%llx, 0x%llx) has the key range [0x%llx, 0x%llx]", (unsigned long long)lo,
              (unsigned long long)hi, (unsigned long long)n->keyStart, (unsigned long long)n->keyEnd);
        // The GPU maps whole mapping pages
        for (p = lo / PG; p < RM_ALIGN_UP(hi, g) / PG; p++)
        {
            covered[p]++;
            CHECK(pt[p].mem == m && pt[p].page == (i->pMemDesc->offset + p * PG - lo) / PG,
                  "record [0x%llx, 0x%llx) of memory %d: page 0x%llx maps page %u of memory %d",
                  (unsigned long long)lo, (unsigned long long)hi, m, (unsigned long long)(p * PG),
                  pt[p].page, pt[p].mem);
        }
        if (im != NULL)
        {
            RsInterMapping *f;

            for (f = mapFindGEQ(im, 0); f != NULL; f = mapNext(im, f))
                if (mem_of_ref(f->pMappableRef) == m && f->dmaOffset <= lo &&
                    hi <= f->dmaOffset + f->size)
                    reachable = NV_TRUE;
        }
        CHECK(reachable || leftovers_allowed, "record [0x%llx, 0x%llx) of memory %d lies in no inter-mapping of it",
              (unsigned long long)lo, (unsigned long long)hi, m);
    }
    for (p = 0; p < VA_PAGES; p++)
        CHECK((pt[p].mem >= 0) == (covered[p] == 1), "page 0x%llx mapped by memory %d, in %u records",
              (unsigned long long)(p * PG), pt[p].mem, covered[p]);

    CHECK((vm.pDmaMappingList != NULL) == (device.DevMemoryTable != NULL),
          "device memory table %s while the VirtualMemory has %s records",
          device.DevMemoryTable ? "linked" : "empty", vm.pDmaMappingList ? "" : "no");

    if (im != NULL)
    {
        RsInterMapping *f;

        for (f = mapFindGEQ(im, 0); f != NULL; f = mapNext(im, f))
        {
            int m = mem_of_ref(f->pMappableRef);
            NvU64 g = f->flags2;    /* the test keeps the mapping page size here */
            NvU64 lo = RM_ALIGN_UP(f->dmaOffset, g), hi = RM_ALIGN_DOWN(f->dmaOffset + f->size, g);

            CHECK(f->size != 0, "empty inter-mapping at 0x%llx", (unsigned long long)f->dmaOffset);
            for (p = lo / PG; p < hi / PG; p++)
                CHECK(pt[p].mem == m, "inter-mapping [0x%llx, +0x%llx) of memory %d: page 0x%llx "
                      "mapped by %d", (unsigned long long)f->dmaOffset, (unsigned long long)f->size, m,
                      (unsigned long long)(p * PG), pt[p].mem);
        }
    }
}

/* ---- Operations ---- */

static void
do_map(void)
{
    int m = (int)rnd(MEMS);
    NvU64 g = mem_desc[m].pageSize == BIG || rnd(4) == 0 ? BIG : PG;
    NvU64 pages = 1 + rnd(g == BIG ? 6 : 40);
    // A mapping of big pages may end inside its last one: the GPU maps all of it
    NvU64 size = (g == BIG && rnd(2)) ? pages * g - rnd(BIG / PG) * PG : pages * g;
    NvU64 span = RM_ALIGN_UP(size, g);
    NvU64 off = RM_ALIGN_DOWN(rnd(MEM_PAGES * PG - span + 1), g);
    NvU64 va, p, tries;
    CLI_DMA_MAPPING_INFO *info = NULL;
    RsInterMapping *f = NULL;
    NV_STATUS status;

    // Free VA, outside every record's key range, at no inter-mapping's start
    for (tries = 0; tries < 20; tries++)
    {
        PNODE n = NULL;
        NvBool ok = NV_TRUE;

        va = RM_ALIGN_DOWN(rnd(VA_PAGES * PG - span + 1), g);
        for (p = va / PG; p < (va + span) / PG && ok; p++)
            ok = pt[p].mem < 0;
        for (btreeEnumStart(0, &n, vm.pDmaMappingList); n != NULL && ok;
             btreeEnumNext(&n, vm.pDmaMappingList))
            ok = n->keyEnd < va || n->keyStart >= va + span;
        if (ok && inter_mappings() != NULL && mapFind(inter_mappings(), va) != NULL)
            ok = NV_FALSE;
        if (ok)
            break;
    }
    if (tries == 20)
        return;

    status = intermapCreateDmaMapping(&host_client, &vm, &info, 0, 0);
    CHECK(status == NV_OK, "create of a record failed");
    info->DmaOffset = va;
    info->pMemoryRef = &mem_ref[m];
    info->mapPageSize = g;
    CHECK(memdescCreateSubMem(&info->pMemDesc, &mem_desc[m], &gpu, off, size) == NV_OK, "sub memory");
    status = intermapRegisterDmaMapping(&host_client, &vm, info, va);
    CHECK(status == NV_OK, "registration at 0x%llx failed", (unsigned long long)va);
    CHECK(refCreateInterMapping(&server, &vm_ref, &f) == NV_OK, "inter-mapping");
    f->size = size;
    f->flags2 = (NvU32)g;
    CHECK(refAddInterMapping(&vm_ref, &mem_ref[m], va, &dev_ref, f) == NV_OK,
          "inter-mapping at 0x%llx", (unsigned long long)va);
    for (p = 0; p < span / PG; p++)
    {
        pt[va / PG + p].mem = m;
        pt[va / PG + p].page = (NvU32)(off / PG + p);
    }
}

static int
same_snapshot(const Snapshot *a, const Snapshot *b)
{
    return a->nrec == b->nrec && a->nint == b->nint &&
           memcmp(a->rec, b->rec, sizeof(a->rec[0]) * a->nrec) == 0 &&
           memcmp(a->in, b->in, sizeof(a->in[0]) * a->nint) == 0 &&
           memcmp(a->pt_mem, b->pt_mem, sizeof(a->pt_mem)) == 0;
}

static void
do_unmap(NvU64 offset, NvU64 size, NvBool bTeardown)
{
    static Snapshot before, after;
    RS_INTER_UNMAP_PARAMS params;
    NvBool bRetained = NV_FALSE;
    unsigned int hits = 0;
    NV_STATUS status;
    RsInterMappingMap *im = inter_mappings();
    RsInterMapping *f;

    if (im == NULL)
        return;
    for (f = mapFindGEQ(im, 0); f != NULL; f = mapNext(im, f))
        if (size == 0 ? f->dmaOffset == offset :
                        (f->dmaOffset < offset + size && offset < f->dmaOffset + f->size))
            hits++;
    snapshot(&before);

    memset(&params, 0, sizeof(params));
    params.dmaOffset = offset;
    params.size = size;
    params.pbRetained = bTeardown ? NULL : &bRetained;
    host_assert_expected = alloc_fail_rate != 0 || free_fail_rate != 0;
    status = serverInterUnmapInternal(&server, &host_client, &vm_ref, &dev_ref, &params);
    host_assert_expected = 0;

    if (bRetained)
        retained_unmaps++;
    if (status != NV_OK && bRetained && hits == 1)
    {
        snapshot(&after);
        CHECK(same_snapshot(&before, &after),
              "unmap [0x%llx, +0x%llx) failed (0x%x) and reported the mapping retained, "
              "but changed the state", (unsigned long long)offset, (unsigned long long)size, status);
    }
}

static void
do_partial_unmap(void)
{
    NvU64 lo = rnd(VA_PAGES) * PG, len = (1 + rnd(rnd(4) ? 20 : 200)) * PG;

    if (lo + len > VA_PAGES * PG)
        len = VA_PAGES * PG - lo;
    do_unmap(lo, len, NV_FALSE);
}

static void
do_full_unmap(NvBool bTeardown)
{
    RsInterMappingMap *im = inter_mappings();
    RsInterMapping *f;
    unsigned long k;

    if (im == NULL || mapCount(im) == 0)
        return;
    k = rnd(mapCount(im));
    for (f = mapFindGEQ(im, 0); k-- > 0; f = mapNext(im, f))
        ;
    do_unmap(f->dmaOffset, 0, bTeardown);
}

/* ---- Directed cases: unmaps whose start is not registered ---- */

static void setup(void);
static void teardown(NvBool bLeftovers);

/* A record of memory m at va, client side only, as a map leaves it */
static void
client_map(int m, NvU64 va, NvU64 off, NvU64 size, NvU64 g)
{
    CLI_DMA_MAPPING_INFO *info = NULL;
    NvU64 p;

    CHECK(intermapCreateDmaMapping(&host_client, &vm, &info, 0, 0) == NV_OK, "create of a record");
    info->DmaOffset = va;
    info->pMemoryRef = &mem_ref[m];
    info->mapPageSize = g;
    CHECK(memdescCreateSubMem(&info->pMemDesc, &mem_desc[m], &gpu, off, size) == NV_OK, "sub memory");
    CHECK(intermapRegisterDmaMapping(&host_client, &vm, info, va) == NV_OK,
          "registration at 0x%llx", (unsigned long long)va);
    for (p = 0; p < RM_ALIGN_UP(size, g) / PG; p++)
    {
        pt[va / PG + p].mem = m;
        pt[va / PG + p].page = (NvU32)(off / PG + p);
    }
}

/* virtmemUnmapFrom() of [offset, +size) for memory m, as the server calls it */
static NV_STATUS
client_unmap(int m, NvU64 offset, NvU64 size)
{
    RS_RES_UNMAP_FROM_PARAMS p;
    NvBool bRetained = NV_FALSE;

    memset(&p, 0, sizeof(p));
    p.pGpu = &gpu;
    p.hMemory = mems[m].res.handle;
    p.hBroadcastDevice = device.res.handle;
    p.dmaOffset = offset;
    p.size = size;
    p.pbRetained = &bRetained;
    return virtmemUnmapFrom_IMPL(&vm, &p);
}

/* Pages [lo, hi) of the VA mapped by memory m (-1: unmapped) */
static void
expect_pages(const char *what, NvU64 lo, NvU64 hi, int m)
{
    NvU64 p;

    for (p = lo / PG; p < hi / PG; p++)
        CHECK(pt[p].mem == m, "%s: page 0x%llx mapped by %d, expected %d", what,
              (unsigned long long)(p * PG), pt[p].mem, m);
}

static void
directed_cases(void)
{
    unsigned long u0, h0, f0;
    NV_STATUS st;

    step_no = 0;
    leftovers_allowed = 1;   /* the records have no inter-mappings */

    /* Nothing registered: a no-op */
    setup();
    client_map(1, 0x80000, 0, 0x10000, BIG);
    u0 = unregistered_unmaps;
    host_assert_expected = 1;
    st = client_unmap(1, 0x20000, 0x8000);
    host_assert_expected = 0;
    CHECK(st == NV_OK && unregistered_unmaps == u0 + 1,
          "unregistered: status 0x%x, counted %lu", st, unregistered_unmaps - u0);
    expect_pages("unregistered", 0x80000, 0x90000, 1);
    check_state();
    teardown(NV_FALSE);

    /*
     * A hole [.., 0x1c000) before the remainder [0x20000, 0x40000) of memory
     * 1 on 64 KiB pages: the request [0x1c000, 0x30000) unmaps the overlap
     * [0x20000, 0x30000), [0x30000, 0x40000) stays.
     */
    setup();
    client_map(1, 0x20000, 0x20000, 0x20000, BIG);
    h0 = fix_hits[NV_FIX_HIT_DMA_UNMAP_HOLE_REMAINDER];
    st = client_unmap(1, 0x1c000, 0x14000);
    CHECK(st == NV_OK && fix_hits[NV_FIX_HIT_DMA_UNMAP_HOLE_REMAINDER] == h0 + 1,
          "hole, partial: status 0x%x, counted %lu", st,
          fix_hits[NV_FIX_HIT_DMA_UNMAP_HOLE_REMAINDER] - h0);
    expect_pages("hole, partial", 0x20000, 0x30000, -1);
    expect_pages("hole, partial", 0x30000, 0x40000, 1);
    check_state();
    /* The rest, requested from inside the released page */
    st = client_unmap(1, 0x2c000, 0x14000);
    CHECK(st == NV_OK && vm.pDmaMappingList == NULL, "hole, rest: status 0x%x", st);
    expect_pages("hole, rest", 0x30000, 0x40000, -1);
    teardown(NV_FALSE);

    /*
     * Remainders that do not belong to the request: one that starts a page
     * later than the next mapping page, and one of another memory at it.
     */
    setup();
    client_map(1, 0x30000, 0x30000, 0x10000, BIG);
    client_map(3, 0x60000, 0x60000, 0x10000, BIG);
    u0 = unregistered_unmaps;
    host_assert_expected = 1;
    st = client_unmap(1, 0x1c000, 0x24000);
    CHECK(st == NV_OK, "hole, later remainder: status 0x%x", st);
    st = client_unmap(1, 0x5c000, 0x14000);
    host_assert_expected = 0;
    CHECK(st == NV_OK && unregistered_unmaps == u0 + 2,
          "hole, other memory: status 0x%x, %lu no-ops", st, unregistered_unmaps - u0);
    expect_pages("hole, later remainder", 0x30000, 0x40000, 1);
    expect_pages("hole, other memory", 0x60000, 0x70000, 3);
    check_state();
    teardown(NV_FALSE);

    /*
     * Memory 2 placed at [0x40000, 0x50000) in the page released around the
     * start of memory 0's fragment [0x48000, 0x60000), whose remainder is
     * [0x50000, 0x60000): memory 2 stays, the remainder goes.
     */
    setup();
    client_map(2, 0x40000, 0x10000, 0x10000, BIG);
    client_map(0, 0x50000, 0x50000, 0x10000, BIG);
    f0 = fix_hits[NV_FIX_HIT_DMA_UNMAP_FOREIGN_SKIPPED];
    h0 = fix_hits[NV_FIX_HIT_DMA_UNMAP_HOLE_REMAINDER];
    st = client_unmap(0, 0x48000, 0x18000);
    CHECK(st == NV_OK && fix_hits[NV_FIX_HIT_DMA_UNMAP_FOREIGN_SKIPPED] == f0 + 1 &&
          fix_hits[NV_FIX_HIT_DMA_UNMAP_HOLE_REMAINDER] == h0 + 1,
          "foreign: status 0x%x, skipped %lu, remainder %lu", st,
          fix_hits[NV_FIX_HIT_DMA_UNMAP_FOREIGN_SKIPPED] - f0,
          fix_hits[NV_FIX_HIT_DMA_UNMAP_HOLE_REMAINDER] - h0);
    expect_pages("foreign", 0x40000, 0x50000, 2);
    expect_pages("foreign", 0x50000, 0x60000, -1);
    check_state();
    /* Only the other memory there: a no-op */
    u0 = unregistered_unmaps;
    host_assert_expected = 1;
    st = client_unmap(0, 0x44000, 0x4000);
    host_assert_expected = 0;
    CHECK(st == NV_OK && unregistered_unmaps == u0 + 1, "foreign only: status 0x%x", st);
    expect_pages("foreign only", 0x40000, 0x50000, 2);
    teardown(NV_FALSE);

    leftovers_allowed = 0;
}

static void
setup(void)
{
    unsigned int m;

    memset(pt, 0xff, sizeof(pt));
    memset(&vm, 0, sizeof(vm));
    memset(&device, 0, sizeof(device));
    device.res.handle = 0xd0000001;
    vm.mem.res.type = HOST_TYPE_VirtualMemory;
    vm.mem.res.handle = 0xa0000001;
    vm.mem.res.pRef = &vm_ref;
    vm.mem.pGpu = &gpu;
    vm.mem.pDevice = &device;
    vm.bReserveVaOnAlloc = NV_TRUE;
    vm.hVASpace = 0xb0000001;
    // The VirtualMemory's own descriptor: its reserved VA range
    vm.mem.pMemDesc = &mem_desc[0];
    memset(&vm_ref, 0, sizeof(vm_ref));
    vm_ref.hResource = vm.mem.res.handle;
    vm_ref.pResource = &vm.mem.res;
    mapInit(&vm_ref.interMappingContextMap, &server_alloc);
    memset(&dev_ref, 0, sizeof(dev_ref));
    dev_ref.hResource = device.res.handle;
    listInitIntrusive(&dev_ref.interBackRefsContext);
    for (m = 0; m < MEMS; m++)
    {
        memset(&mems[m], 0, sizeof(mems[m]));
        mem_desc[m].Size = MEM_PAGES * PG;
        mem_desc[m].pGpu = &gpu;
        mem_desc[m].pageSize = (m & 1) ? BIG : PG;
        mem_desc[m].offset = 0;
        mem_desc[m].pRoot = NULL;
        mem_desc[m].memIndex = (int)m;
        mems[m].res.type = HOST_TYPE_Memory;
        mems[m].res.handle = 0xe0000001 + m;
        mems[m].res.pRef = &mem_ref[m];
        mems[m].pGpu = &gpu;
        mems[m].pMemDesc = &mem_desc[m];
        mems[m].pDevice = &device;
        memset(&mem_ref[m], 0, sizeof(mem_ref[m]));
        mem_ref[m].hResource = mems[m].res.handle;
        mem_ref[m].pResource = &mems[m].res;
        listInitIntrusive(&mem_ref[m].interBackRefsMappable);
    }
    server.pAllocator = &server_alloc;
    host_port_alloc_fail = port_alloc_fail;
    host_nonpaged_alloc_fail = nonpaged_fail;
}

static void
teardown(NvBool bLeftovers)
{
    RsInterMappingMap *im;
    unsigned int p, guard = 0;

    // Unmap what the server knows; frees fail no more
    while ((im = inter_mappings()) != NULL && mapCount(im) != 0)
    {
        CHECK(guard++ < 10000, "teardown does not finish");
        if (bLeftovers && rnd(3) == 0)
        {
            // Lose an inter-mapping, as a failed unmap of size 0 does
            RsInterMapping *f = mapFindGEQ(im, 0);

            refRemoveInterMapping(&vm_ref, f, NV_TRUE);
            refDestroyInterMapping(&server, &vm_ref, f);
            leftovers_allowed = 1;
            continue;
        }
        do_full_unmap(rnd(2));
        check_state();
    }
    if (im != NULL)
    {
        mapDestroy(im);
        mapRemove(&vm_ref.interMappingContextMap, im);
    }
    // Freeing the VirtualMemory frees what is left
    _virtmemFreeLeftoverDmaMappings(&vm);
    for (p = 0; p < VA_PAGES; p++)
        CHECK(pt[p].mem < 0, "page 0x%llx still mapped after teardown", (unsigned long long)p * PG);
    CHECK(vm.pDmaMappingList == NULL && device.DevMemoryTable == NULL, "records left after teardown");
    CHECK(live_memdescs == 0, "%lu memory descriptors left", live_memdescs);
    mapDestroy(&vm_ref.interMappingContextMap);
    CHECK(server_alloc.live == 0, "%lu server allocations left", server_alloc.live);
}

static void
run_seed(unsigned int seed, unsigned long steps)
{
    srandom(seed);
    leftovers_allowed = 0;
    setup();
    for (step_no = 1; step_no <= steps; step_no++)
    {
        unsigned long r = rnd(100);

        free_fail_rate = rnd(6) == 0 ? 1 + (unsigned int)rnd(3) : 0;
        alloc_fail_rate = rnd(6) == 0 ? 1 + (unsigned int)rnd(6) : 0;
        if (r < 40)
        {
            unsigned int keep = alloc_fail_rate;

            alloc_fail_rate = 0;
            do_map();
            alloc_fail_rate = keep;
        }
        else if (r < 75)
            do_partial_unmap();
        else
            do_full_unmap(NV_FALSE);
        free_fail_rate = 0;
        alloc_fail_rate = 0;
        check_state();
    }
    teardown(rnd(2));
}

int
main(int argc, char **argv)
{
    unsigned int seeds = argc > 1 ? (unsigned int)atoi(argv[1]) : 200;
    unsigned long steps = argc > 2 ? strtoul(argv[2], NULL, 0) : 300;
    unsigned int seed;

    for (seed = 1; seed <= seeds; seed++)
        run_seed(seed, steps);
    directed_cases();
    printf("ok %u seeds of %lu steps: %lu retained, %lu unregistered, align refused %lu, "
           "hole remainder %lu, foreign skipped %lu, split refused %lu, free retained %lu, "
           "leftovers freed %lu\n", seeds, steps, retained_unmaps, unregistered_unmaps,
           fix_hits[NV_FIX_HIT_DMA_UNMAP_ALIGN_REFUSED], fix_hits[NV_FIX_HIT_DMA_UNMAP_HOLE_REMAINDER],
           fix_hits[NV_FIX_HIT_DMA_UNMAP_FOREIGN_SKIPPED], fix_hits[NV_FIX_HIT_DMA_SPLIT_REFUSED],
           fix_hits[NV_FIX_HIT_DMA_UNMAP_FREE_RETAINED], fix_hits[NV_FIX_HIT_DMA_LEFTOVER_FREED]);
    return 0;
}
