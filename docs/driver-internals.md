# How the driver works (the parts that matter here)

Notes from reading the source while chasing the problems in `analysis/`.
Written against 615.78.08 and kept current for 620.70.06 where checked.
File and line references are for 615.78.08 unless a 620.70.06 reference is
given, and drift between releases; search for the function names.

## Components

| Part | Where | Notes |
|---|---|---|
| `nvidia.ko` glue | `kernel-open/nvidia/` | Linux interface: page allocation (`nv-vm.c`), `os_alloc_mem()` (`os-interface.c`), mmap, PAT |
| Resource Manager (RM) | `src/nvidia/` | Linked into `nvidia.ko`. Memory descriptors, sysmem/vidmem objects, VA spaces, locks, GSP RPCs |
| `nvidia-modeset.ko` glue + NVKMS | `kernel-open/nvidia-modeset/`, `src/nvidia-modeset/` | Display: heads, surfaces, flips, HDMI/DP link training |
| `nvidia-drm.ko` | `kernel-open/nvidia-drm/` | DRM/KMS interface for the compositor, GEM objects, fences |
| `nvidia-uvm.ko` | `kernel-open/nvidia-uvm/` | Unified memory (CUDA), but also started by every Vulkan process |
| GSP firmware | binary | Most GPU management runs on the GSP; RM sends RPCs to it |
| User-space driver | binary (`libnvidia-glcore`, Vulkan ICD) | Decides memory placement, talks to RM through ioctls |

**Important for patching:** the `kernel-open/` directory shipped in the
`NVIDIA-Linux-*.run` package (and in DKMS packages built from it) contains RM
and NVKMS only as prebuilt objects (`nvidia/nv-kernel.o_binary`,
`nvidia-modeset/nv-modeset-kernel.o_binary`). Patches that touch `src/` can
only be built from the full source: the git repository or the
`NVIDIA-kernel-module-source-<release>.tar.xz` tarball. In the 620.70.06
series, 85 of 140 patches touch `src/`.

## Where VRAM goes when it is full

- There is no TTM/GEM eviction in the kernel modules for graphics memory.
  The user-space driver decides placement and allocates system memory
  ("sysmem") for GPU resources itself when VRAM runs out. Vulkan exposes this
  as `VK_EXT_pageable_device_local_memory`.
- Such allocations go `rm_ioctl` → `RmDeprecatedVidHeapControl` →
  `sysmemConstruct_IMPL` → `nv_alloc_pages` → `nv_alloc_system_pages`. The
  same path is used by every graphics client: games, browsers, the
  compositor, the shell.
- Video memory allocations are charged to the dmem cgroup of the calling
  task; see `analysis/2026-10-23-dmemcg.md`.

## Sysmem allocation

- The GPU page size of a sysmem allocation becomes the CPU allocation order:
  4 KB → order 0, 64 KB → order 4, 2 MB → order 9
  (`memdescGetAdjustedPageSize`).
- `sysmemConstruct()` falls back to smaller page sizes only for
  `NVOS32_ATTR_PAGE_SIZE_DEFAULT` in stock drivers. Explicit BIG/HUGE requests
  fail as soon as no block of that order is free (patch 0074 of the 620.70.06
  series changes this). On GA102, `bSysmemPageSizeDefaultAllowLargePages` is
  false, so only explicit requests use large pages. The registry key
  `RmEnableLargePageSizeSysmemDefault=1` sets it, but in an ETS2 session
  with the key set every client sysmem allocation still used 4 KB pages
  (`analysis/2026-12-08-sysmem-pageblock-mixing.md`).
- Client sysmem in 4 KB pages is order 0 and unmovable. When VRAM
  overflows, the page allocator spreads hundreds of MB of it over the
  Movable pageblocks, which compaction then cannot empty.
- `nv_compute_gfp_mask()` sets `__GFP_RETRY_MAYFAIL` for every order. For
  order > 3 this does not avoid the OOM killer (it is never invoked there), it
  makes the page allocator retry reclaim and compaction before failing.
- Driver page pools per order (`nv_mem_pool_*` in `nv-vm.c`,
  `NVreg_EnableSystemMemoryPools`, default 0x211 = 4K, 64K and 2M) fill only
  when pages are freed, and a shrinker empties them under memory pressure, so
  they are empty exactly when memory is fragmented.
- Sysmem pages are `GFP_KERNEL`: unmovable for the page allocator.
- `NVreg_InitializeSystemMemoryAllocations` (default 1) adds `__GFP_ZERO` to
  sysmem allocations; pool pages are cleared before reuse. With 0, only the
  kernel's `init_on_alloc=1` zeroes them.
- The RM heap (`portMemAllocNonPaged()` → `os_alloc_mem()`, kmalloc or
  vmalloc) is not zeroed by stock drivers; with `init_on_alloc=0` it holds old
  data. Whether any RM code depends on zeroed heap memory is not known; the
  series zeroes it (patch 92) to be safe.

Fallbacks that already exist: UVM asks for 2 MB pages for its pushbuffers
and channels and retries with 4 KB (`uvm_rm_mem_alloc()`); the client shadow
fault buffer asks for huge pages and retries with 4 KB
(`_kgmmuClientShadowFaultBufferPagesAllocate`). Each start of a UVM client
(every game, every Steam Fossilize process) therefore logs three
`NV_ERR_NO_MEMORY` lines on a fragmented system, although nothing failed.

### Limits

The reserve, CMA and the arena are sized for allocation bursts, not for a
game that keeps several GiB of its working set in system memory. Star Wars
Jedi: Survivor at 3840×2160 on a 12 GB RTX 3080 Ti is such a case:

- Driver sysmem reached 12 GiB in the middle of a 67-minute session
  (page_owner: 11 GiB from `nv_alloc_system_pages`). A reserve of 128 MiB
  and a CMA area of 1 GiB cover only the start of such a burst; the rest
  falls back to single pages. At that point 2.05 GiB of driver pages sat in
  7663 mixed Movable pageblocks.
- After the game exited and the idle pools were trimmed, 82.5 MiB were
  left in mixed Movable pageblocks.
- The cost of an allocation under this load is direct reclaim in the
  fallback, not the driver: 10891 order-0 requests took 21.3 s in total,
  5.2 s of it in direct reclaim and none in compaction. The longest single
  request took 519 ms, 494 ms of it in direct reclaim. Without reclaim a
  request costs about 1.8 µs per page.
- The 64 KiB attempt that RM logs as "Sysmem alloc ... with page size
  0x10000 failed, retrying with page size 0x1000" is cheap: 438 attempts,
  42 of them failed, took 305 ms together.

Under this kind of load the lever is the amount of memory the game places in
system memory, not the allocation path of the driver.

## Caching types and PAT

- Write-combined and uncached sysmem changes the PAT memtype of every page:
  `set_pages_array_uc/wc` on allocation (with a cache flush),
  `set_pages_array_wb` on free. Each call updates the memtype tree per page and
  flushes TLBs; for large allocations this takes milliseconds.
- Pages go back to write-back before they return to the page pool, so the
  pools do not save the PAT changes.
- `NVreg_UsePageAttributeTable` no longer exists ("unknown parameter ...
  ignored").

## Locks

- **RM API lock:** an rwsem. Which APIs may take it for reading is set by a
  mask; without the `RmRoApiLock` registry key it only allows flagged
  controls (`RMCTRL_FLAGS_API_LOCK_READONLY`). Everything else takes it for
  writing, including allocations of classes flagged
  `RS_FLAGS_ACQUIRE_RO_API_LOCK_ON_ALLOC` such as SystemMemory: that flag only
  counts with the ALLOC bit of the key. SystemMemory takes the GPU lock only
  after the kernel allocation, but the API lock is held for the whole ioctl.
  Details and bit layout: `analysis/2026-11-07-rm-ro-api-lock.md`.
- **RM GPU lock:** also needed by the display interrupt bottom half. A long
  GPU lock holder delays vblank and flip events on all heads.
- **`nvkms_lock`:** one semaphore for nearly all of NVKMS: every KAPI ioctl
  (including ApplyModeSetConfig), all NVKMS timers and RM callbacks on the
  single `nvkms_kthread_q`, and with `nvidia_drm.vblank=1` the RG vblank
  callbacks. HDMI FRL link training (up to 7 attempts with GSP RPCs) runs under
  it during a modeset.

## Scanout memory

- Scanout GEM objects are physically contiguous VRAM
  (`nvKmsKapiAllocateVideoMemory`); compressed ones are also aligned to the
  compression page size. They have no sysmem fallback, because the display
  engine of a dGPU cannot scan out from system memory. Fragmented VRAM makes
  them fail even with enough free VRAM.

## Reading the kernel log

- Release builds print only LEVEL_ERROR (`_nvDbgPrintMsg()`); LEVEL_INFO and
  LEVEL_WARNING lines never appear.
- "Out of memory [NV_ERR_NO_MEMORY] ... @ system_mem.c:NNN" without an
  `nv_gpu_ops.c` line comes from a user-space client; with `nv_gpu_ops.c`
  it comes from UVM. The exact line numbers identify the case; see
  `evidence/2026-10-26-gotg-explicit-pagesize/README.md` for a mapping.
- "x86/PAT: ... freeing invalid memtype [mem 0x00000000-0x00000fff]" floods
  come from the error path of a failed sysmem allocation in stock drivers
  (`analysis/2026-10-18-pat-memtype-flood.md`).
- UVM hides its own fallback messages unless
  `echo 1 > /sys/module/nvidia_uvm/parameters/uvm_debug_prints`.
- `dmaAllocMapping_GM107: can't update VA space` with `gpu_vaspace.c`
  asserts: user space mapped an already mapped GPU VA range or unmapped part
  of one. RM rejects it; no process name is logged. The GotG case at
  `gpu_vaspace.c:4502` (`:4088` in 620.70.06, in the same function
  `_gvaspaceMappingInsert()`) is a stale VA in the user space driver
  (`analysis/2026-10-28-vaspace-overlap.md`); `tools/trace/nv-vaspace-ioctl.bt`
  shows the caller.
  Another cause, in the Vulkan driver of 620.85.02: under VRAM pressure it
  unmaps a whole VirtualMemory range at an address shifted by the memory
  offset of the binding, below the big page size, with the full size, so a
  part stays mapped and the remap collides. Patch 35 (maseckt's version of
  upstream PR [#1706][pr-1706]) moves such unmaps back, and `fix_hits` counts them as
  `dma_unmap_shift_normalized`; a message while that counter stays still
  has the other cause.

## Counters and sensors of the series

Several patches of the series add files that need no root and no
tracing.
The counters (`vram_pressure`, `fix_hits`) only grow; read them twice
and take the difference. Each line is name, count, bytes (0 where there
are none) and the
CLOCK_MONOTONIC time of the last event in ns, like the kernel log
(`journalctl -k -o short-monotonic`); the header carries the read time.
`tools/vram-pressure.py` samples, records and reports both files
(`--file` selects the file).

`/proc/driver/nvidia/vram_pressure` (patches 162 and 168) counts paths
that only run when video memory is short:

| Counter | Path |
|---|---|
| `vidmem_alloc_fail` | a video memory allocation failed for lack of memory or the dmem limit |
| `sysmem_page_retry` | a system memory allocation was retried with smaller pages |
| `dma_map_fail`, `dma_unmap_fail` | `NV_ESC_RM_MAP_MEMORY_DMA` / `_UNMAP_` returned an error (the "can't update VA space" case for maps) |
| `gem_no_compression`, `gem_sysmem_fallback`, `gem_alloc_fail`, `gem_backoff` | nvidia-drm GEM allocation fallbacks, failures and the allocation back-off |
| `dma_unmap_unregistered` | an unmap found no DMA mapping in its range and was ignored (168) |
| `sysmem_block` | a large order-0 system memory allocation took whole pageblocks and split them into single pages; the success case, not pressure |
| `sysmem_block_fallback` | the rest of such an allocation, two pageblocks or more, was left to single pages for lack of free pageblocks and reserve blocks |
| `sysmem_block_tail` | a rest of one to two pageblocks was left to single pages: no free pageblock, and no buddy pair in the reserve to take one from |
| `sysmem_block_reserve` | such an allocation took pairs of pageblocks from the driver's reserve because the buddy allocator had no free pageblock; a part of `sysmem_block` |
| `sysmem_block_cma` | such an allocation took reserve blocks that the reserve had taken from the default CMA area; a part of `sysmem_block_reserve` |
| `page_pool_trim` | a page pool without demand for 60 s gave pages back to the kernel; one per pool and round, the bytes given back; housekeeping, not pressure |
| `sysmem_arena` | an order-0 allocation of less than a pageblock, or the rest of a larger one, took its pages from the driver's arena of pageblocks; the success case, not pressure |
| `sysmem_arena_block` | the arena added a pageblock (bytes of the block) |
| `sysmem_arena_fallback` | such pages were left to single pages: the arena was at its limit or got no free pageblock |
| `pma_alloc_fail` | a PMA allocation of video memory returned `NV_ERR_NO_MEMORY` (240) |
| `pma_contig_fail` | such an allocation was contiguous; details in `pma_contig_fail` below (240) |
| `sysmem_block_reserve_shrink` | the shrinker gave reserve blocks back (bytes given back) (241) |
| `sysmem_block_reserve_refill` | the worker added a block to the reserve (bytes) (241) |
| `sysmem_block_reserve_refill_fail` | a refill got no block and waits for a retry (241) |
| `sysmem_block_reserve_refill_low` | a refill held a buddy block back for low free memory and found none in CMA (241) |
| `gem_sysmem_alloc_ok` | an offscreen GEM allocation that did not fit in video memory succeeded in system memory; the successful part of `gem_sysmem_fallback`, once per allocation (254, built, not tested) |

The system memory counters come from patches 230 to 239 (patch 232 adds
the `sysmem` file described below):

- 230, "nvidia: allocate large order-0 sysmem from whole pageblocks":
  `sysmem_block` and `sysmem_block_fallback`. An order-0 allocation of a
  pageblock or more takes free pageblocks without direct reclaim and
  splits them, so its pages stay together instead of pinning single
  unmovable pages into many Movable pageblocks.
- 231 sets the caching type of such pageblocks with one range call per
  run, so the 2 MiB pages of the direct map are no longer split for
  uncached and write-combined allocations.
- 234, "nvidia: trim idle page pools back to the buddy allocator":
  `page_pool_trim`. Every 30 s while a page pool holds more than 32 MiB,
  a pool that saw no take and no put for 60 s gives back a quarter of
  what it holds above 32 MiB, at least 2 MiB, the pages alone or nearly
  alone in their pageblock first; without it, the pools only shrink under
  memory pressure.
- 235, "nvidia: keep a reserve of free pageblocks for large sysmem
  allocations": `sysmem_block_reserve`. The reserve (module parameter
  `sysmem_block_reserve_mb`, default 128, 0 disables, single-node systems
  only) is refilled by a worker that may reclaim and compact, outside the
  allocating thread, and given back by a shrinker under memory pressure.
  A taken block is freed and allocated again with the caller's flags, so
  it is charged to the caller's memory cgroup. After a shrink, the
  worker refills 5 s after an allocation asks for a block, or after
  60 s without one. While the free memory of the node outside CMA is
  below its high watermarks plus the blocks missing from the target, a
  run adds one buddy block only and the next run waits 5 s; patch 236
  keeps taking CMA blocks meanwhile, since `cma_alloc()` takes no free
  pageblock away. `sysmem_block_reserve_refill_low` counts the runs that
  held back and found nothing in CMA.
- 236, "nvidia: refill the pageblock reserve from CMA when available":
  `sysmem_block_cma`. With `CONFIG_CMA`, `CONFIG_DMA_CMA` and a default
  CMA area (`cma=` on the kernel command line, or `CONFIG_CMA_SIZE_MBYTES`),
  the worker takes blocks from that area with `cma_alloc()` when the buddy
  allocator has none. Such blocks are handed out uncharged: they are not
  counted in any memory cgroup. Without CMA the counter stays 0. A block
  whose pages are still referenced elsewhere when it is freed (a pin or a
  mapping that outlives the allocation) waits with the driver's
  references, and a work item retries `cma_release()` every 30 s;
  before, such a block was lost to the CMA area for good. Such a block
  logs "release deferred" at the info level, only one whose entry could
  not be stored logs "still in use, not released".
- 237, "nvidia: grow the pageblock reserve from CMA during allocation
  bursts": with a CMA area, an allocation that asked the reserve and got
  nothing, or that leaves it empty, doubles the reserve target, up to half
  of the CMA pages on the node (`reserve_max_pages`). Above the base
  target the worker refills from CMA only; the trim work halves a grown
  target again after 60 s without demand. All CMA blocks the driver
  holds, in the reserve, handed out or waiting for release
  (`cma_held_pages`), are limited to the same half of the CMA pages:
  devices that use dma-direct (no IOMMU, or `iommu=pt`) take coherent
  DMA buffers from the default CMA area first, and the driver should not
  push them back into fragmented memory.
- 238, "nvidia: serve 2-4 MiB block tails from the pageblock reserve":
  `sysmem_block_tail`. The reserve holds pairs of pageblocks, and a rest
  of one to two pageblocks now takes one pageblock out of a buddy pair,
  counted in `sysmem_block_reserve`. A CMA pair cannot be split, so a tail
  with only CMA blocks or none in the reserve falls back to single pages
  and counts here instead of in `sysmem_block_fallback`, which so only
  shows rests the reserve could not serve. Such a tail does not grow the
  reserve target.
- 239, "nvidia: serve small order-0 sysmem from an arena of pageblocks":
  `sysmem_arena`, `sysmem_arena_block`, `sysmem_arena_fallback`.
  Allocations below a pageblock used to scatter single unmovable pages
  over many Movable pageblocks. The arena takes whole pageblocks (from the
  buddy allocator without direct reclaim, else one pageblock of a buddy
  pair of the reserve), splits them into single pages and hands them out
  from the fullest block first; freed pages go back to their block.
  Blocks are write-back or uncached (UC-, also for write-combined
  allocations), set once per block, so the 2 MiB pages of the direct map
  stay intact. The module parameter `sysmem_arena_mb` (default 256, 0
  disables, single-node systems only) caps it. Empty blocks go back after
  60 s without demand (one per caching type stays) and through a shrinker
  under memory pressure; empty blocks count as reclaimable.

What patches 230 to 239 are for: they do not aim at frame rate or at the
speed of the driver's allocation path. That path is covered by earlier
patches of the series: 54 and 55 ("nvidia: free uncached and
write-combined sysmem from a worker", "nvidia: keep uncached and
write-combined sysmem pages uncached in a pool") take the page attribute
changes of uncached and write-combined sysmem out of the RM API lock and
avoid most of them, and 86 to 91 ("nvidia: let sysmem allocations with a
fallback fail fast at high order" to "nvidia: don't reclaim or compact
for high-order kmalloc in os_alloc_mem()") handle failed allocations,
retries and failing fast. The goal here is to keep the driver's sysmem
from mixing into Movable pageblocks, so that compaction and transparent
huge pages keep working for the rest of the system:

- fewer 4 KiB splits of the kernel direct map, because the caching type
  is set per 2 MiB pageblock instead of per page;
- fewer direct reclaim and compaction stalls in other processes caused
  by single unmovable driver pages scattered over Movable pageblocks;
- free memory that recovers into high orders after a game exits.

The cost of that mixing is external fragmentation that builds up over a
long uptime or after allocation bursts, and it is paid mostly by the
system rather than by the game: compaction, direct reclaim and a
fragmented direct map slow down other processes, and they reach a game
only indirectly, for example when its file I/O has to compete with
reclaim.

As a side effect, an uncached or write-combined allocation that is not
served from the uncached pool of patch 55 and takes whole pageblocks
needs far fewer page attribute changes (`set_memory_*`/`set_pages_*`):
one per pageblock or run of pageblocks instead of one per page. This was
not measured.

The kernel side of the same problem is covered by the patch series in
[kakra/linux-patches](https://github.com/kakra/linux-patches): in the
platform series, "mm: zswap: allocate writeback swapcache folios
movable" (zswap writeback allocated its swap cache folio with
`GFP_KERNEL`, unmovable, although the folio is migratable), and in the
bcache series, "bcache: allocate btree node buffers as reclaimable"
(btree node buffers and the sort buffer that `__btree_sort()` swaps into
a node).

Neither the CMA blocks of the reserve nor the arena are charged to a
memory cgroup: a module cannot charge pages it already holds, and the
pages of one arena block go to many processes. Their size is capped
instead, by `sysmem_arena_mb` and by half of the CMA area. A memory
cgroup limit (`memory.max`) of a game therefore does not see up to that
much of its sysmem.

This is a choice, not an oversight. Charging pages that the driver
already holds when it hands them out needs a memcg function for pages
that are not on an LRU and change owner; the kernel exports none to
modules (`__memcg_kmem_charge_page()` and its kin are internal, and
`__GFP_ACCOUNT` charges only at allocation, to the allocating task). The
pageblock path keeps charging where it can: a buddy block of the reserve
is freed and allocated again with the caller's flags. Work on GPU memory
accounting in memcg is under way upstream: Dave Airlie's series "drm/ttm/
memcg/lru: enable memcg tracking for ttm and amdgpu driver" (2025, v4 in
October 2025) converts the TTM page pools to `list_lru` and adds a
memcg-aware pool and shrinker, with GPU page counters in memcg; the
`list_lru` port and the counters are in mainline, the memcg charge part
was still under review in the last postings seen (2026). Once the kernel
offers a way to charge pool pages to a cgroup when they are handed out,
the arena and the CMA blocks can use it; until then they stay bounded
instead. For an upstream submission they must be opt-in and off by
default, see [upstream-checklist.md](upstream-checklist.md).

gpuwatch shows `sysmem_block`, `sysmem_block_reserve`, `sysmem_block_cma`,
`sysmem_block_tail`, `page_pool_trim`, `sysmem_arena` and
`sysmem_arena_block` only on their own (the Driver events table and the
counter's line in the card's details): they do not mark the VRAM pressure
strip, light the VRAM LED or count in the file's sum.
`sysmem_block_fallback` and `sysmem_arena_fallback` count as fallbacks
like the other retries.

`/proc/driver/nvidia/fix_hits` (patch 181) counts how often a fix took
the path that the unpatched driver got wrong, i.e. whether the fix still
does anything on a workload. A hit shows that the situation occurred, not
how bad the outcome without the fix would have been. A reproducer for a
fix works when its counter grows, without booting a driver without the
patch.

| Counter | Fix |
|---|---|
| `dma_unmap_hole_remainder` | 165: an unmap starting in a page released by a sub-page partial unmap unmapped the client remainder |
| `dma_unmap_foreign_skipped` | 166: an unmap found another resource's DMA mapping by VA and skipped it |
| `dma_leftover_freed` | 167: a destroyed VirtualMemory still had a DMA mapping (also logged) |
| `semsurf_waiter_kept` | 171: a failed semsurf waiter registration left another waiter's state alone |
| `oob_xid_rpc_skipped` | 172: the OOB Xid RPC was skipped in atomic context or inside another RPC's poll |
| `isr_bh_inaccessible` | 175: the ISR bottom half ran for an inaccessible GPU only to release the GPU lock |
| `aer_recovery_survived` | 176: a GPU survived a failed non-fatal AER recovery and was kept (also logged) |
| `hwmon_read_retry` | 179: a hwmon read hit a GSP write of the sensor page and was retried |
| `dma_unmap_shift_normalized` | 182: a full VirtualMemory unmap that the Vulkan driver shifted by a sub-big-page offset was moved back to the start of the allocation by patch 35; the bytes are the part it would have left mapped |
| `dma_unmap_align_refused` | 182: RM would have aligned a partial unmap differently than the resource server did (bytes: request size) |
| `dma_split_refused` | 182: staging the split nodes of a DMA mapping failed, before the page tables changed (unmap size) |
| `dma_unmap_free_retained` | 182: `dmaFreeMap` failed and the mapping record was kept for the rollback (unmap size) |
| `gvas_unmap_refused` | 182: the VA space had no mapping registered for the unmap and refused it before the page table walk (range size) |
| `gvas_free_stray_node` | 208: freeing a GPU VA block found a mapping node whose unmap failed and dropped it, so the free loop ends (range size) |
| `gvas_free_orphan_node` | 208: freeing a GPU VA block found a mapping node outside the block and dropped it without unmapping it (also logged; range size). How a node gets there is not known (upstream issue [#1747][issue-1747]) |
| `gvas_free_loop_aborted` | 210: the workaround of patch 209 ended the free of a GPU VA block that failed to take a mapping node out; the remaining nodes leak (also logged; size of the block) |

`/proc/driver/nvidia/sysmem` (patch 232, "nvidia: show sysmem use and
page pools in /proc/driver/nvidia/sysmem") is a gauge, not a counter:
the values go down as well. The header carries the OS pages the driver
has allocated through `nv_alloc_system_pages()` right now, by caching
type, the cap of the uncached pools (`uncached_pool_max_mb` in
pages, 0 without uncached pools) and the OS pages in the pageblock
reserve with its target (0 if the reserve is off) and the part of them
taken from CMA (`reserve_cma_pages`, 0 without CMA) and the most the
target can grow to (`reserve_max_pages`, 0 without the reserve), the OS
pages of all CMA blocks the driver holds, in the reserve, handed out or
waiting for release (`cma_held_pages`), and of those freed but still
referenced elsewhere (`cma_pending_pages`), and
the OS pages the small-page arena holds, of them handed out, and its limit
(`arena_pages`, `arena_used_pages`, `arena_limit_pages`, 0 if the arena
is off); then one line per page pool with the freed OS pages it keeps
for reuse, and, while the arena is on, one line per caching type of the
arena with the order of its blocks and the OS pages it holds:

```
# pool node order pages uncached_limit_pages=65536 used_cached_pages=A used_wc_pages=B used_uc_pages=C reserve_pages=R reserve_target_pages=32768 reserve_cma_pages=M reserve_max_pages=131072 cma_held_pages=H cma_pending_pages=0 arena_pages=P arena_used_pages=U arena_limit_pages=65536
cached 0 0 1024
uncached 0 0 512
arena_cached 0 9 2048
arena_uncached 0 9 512
```

Pages in a pool are not in use and not in the `used_*` figures.
Contiguous allocations count, coherent DMA memory does not. Per process
the driver's pages are accounted as `RssShmem` (`MM_SHMEMPAGES`). The
file shows how the order-0 pageblock path, which bypasses the pools,
drains them. The reserve pages are free memory held by the driver, in
neither the `used_*` figures nor the pools, and count as reclaimable
(`MemAvailable`). gpuwatch shows the file on the Memory page: the rows
"Driver sysmem" (cached, write-combined, uncached), "NVIDIA page pools"
(cached, uncached), "NVIDIA block reserve" and "NVIDIA small-page
arena" (held, and used) in the Usage table with history, and a "Driver
sysmem" tile with the uncached pools against their cap and, in its
details, the reserve against its target and, while it holds CMA blocks,
their part, and the arena's used pages against what it holds and its
limit. The arena's pages are in the `used_*` figures while handed out;
its free pages are held by the driver like the reserve.

The hwmon device `nvidia` (patches 177 to 179 and 183) shows the GPU in
`sensors`: temperature, power (current, average, limit) and the graphics
and memory clocks. GPU and memory utilization and VRAM usage are only in
sysfs (`gpu_busy_percent`, `mem_busy_percent`, `mem_info_vram_used`,
`mem_info_vram_total` under `/sys/class/hwmon/hwmon*/` with
`name` = `nvidia`), named like the device attributes of amdgpu. The
values come from the user shared data (RUSD) that GSP updates
periodically.

### Failed contiguous video memory allocations

`/proc/driver/nvidia/pma_contig_fail` (patch 240, extended by patches
243 to 253) keeps the last and the summed details of the contiguous PMA
allocations that failed with `NV_ERR_NO_MEMORY`. `pma_contig_fail` of
`vram_pressure` counts all of them; `count` in this file and the fields
after it only those that scanned, not the failures from the negative
cache (`cheap_neg_cache_hit`, below). The first five failures per load
are also logged.

- `last_bytes`, `max_bytes`, `last_page_size`, `last_flags`: the request.
- `last_largest_free`, `min_largest_free`, `last_free_bytes`: the
  largest free run and the free memory over the PMA regions the request
  could use (those of its protection; since patch 253, before over all
  regions), sampled after the lock was dropped. Up to patch 243, a
  largest free run below 4 MiB could be reported up to 63 frames too
  long: `maxZerosGet()` of the unpatched driver lengthened the lowest run
  of zeros in a map word by the leading ones (patch 244 fixes it). Runs
  of 4 MiB and more were right, so this only touches nearly full video
  memory. `largest_fits` counts failures where that
  run would have held the request (the request's range, alignment or
  region refused it), `total_fits` those with enough free memory in
  total, and `frag_fail` those of them without a free run large enough:
  fragmentation refused the request. Since patch 253, for an allocation
  held above the small-allocation reserve (`reserve_held`, below) all of
  these only count the frames above the reserve, since the reserve was
  not open to it (`_pmaGetFreeForRequest()`); before, a free but
  unusable reserve could make a full and scattered rest look like a large
  enough run, and `frag_fail` stayed at 0. This change is built, not
  tested.
- `fail_ns_total`, `fail_ns_max`, `last_fail_ns`, `nomem_ns_total`,
  `nomem_ns_max`: time from entering `pmaAllocatePages()` to the failed
  return, including the wait for the allocation mutex and the scrubber,
  from the raw monotonic clock.
- `evict_cb`: failures where nvidia-uvm had registered its eviction
  callbacks. `evict_attempts`, `evict_success`, `evict_ns_*`: eviction
  attempts inside the allocator. `contig_entries`, `contig_cb_calls`,
  `pages_entries`, `pages_cb_calls`: entries into the eviction helpers
  and the UVM callbacks they made.
- `fail_no_helper`, `fail_helper_failed`, `fail_scrub_retired`: failures
  that called no helper, whose last helper call failed, and that waited
  for the scrubber and retried with eviction turned off; the `last_*`
  fields give the same for the last failure, with the free frames before
  and after the scrubber wait.
- Patch 243 splits the time of a failure: `lock_wait_*` (the allocation
  mutex and the scrubber valid lock), `scan1_*` and `scan2_*` (the pass
  before and after the first scrubber wait, eviction helpers included),
  `scrub1_*` and `scrub2_*` (the scrubber waits after them, `*_items`
  counting the waits that collected finished scrub work), `diag_*`
  (reading the free memory and the largest free run for this file) and
  `precheck_*` (the check of patch 248, part of `scan1`); `last_*` the
  same for the last failure. `in_flight_*`: the other allocations inside
  `pmaAllocatePages()` when the failed one entered. `alloc_lock_*`: the
  mutex wait of every allocation that took it, failed or not, to see
  what the failures cost the others.
- `vidmem_*`: the failed contiguous video memory allocations by what the
  client asked for: physicality (`vidmem_phys_*`), format
  (`vidmem_format_*`), ISO flag (`vidmem_iso`) and type
  (`vidmem_type_<n>`, only the types seen), with the attributes, owner,
  type and size of the last one. `vidmem_plain` counts those with default
  physicality that are neither swizzled, nor ISO, nor a primary surface
  or a cursor: on a system without NUMA, RM allocates these contiguously
  and never retries them noncontiguously.
- `cheap_*`: steps of failed allocations skipped because they could not
  change the result (patches 245 to 248, below).
- `from_top*`, `small_best_fit*`, `reserve_*`: the placement of patches
  251 to 253 (below). These count every allocation they apply to, not
  only the failed ones.

PMA only evicts frames in its unpinned plane, and only through
nvidia-uvm. The allocations of a graphics workload showed up as pinned
in every snapshot we took, so such a failure calls no helper even with
the callbacks registered. In a Star Wars Jedi: Survivor session on a
12 GiB card, all 5348 failures had `evict_cb` set, `fail_no_helper` at
5348, `frag_fail` at 97 %, and the unpinned plane of the video memory
map below was empty in every snapshot.

### Skipped steps of failed allocations

A PMA allocation with scrub on free scans, waits for the scrubber, scans
again with eviction turned off, and used to wait for the scrubber once
more before it failed, all while holding the allocation mutex that every
other allocation of the GPU queues behind. Patches 245 to 248 skip the
steps that cannot change the result:

- 245: the second scrubber wait after the failed retry, which has no
  attempt after it, is always skipped (`cheap_scrub2_skipped`). The next
  allocation collects the scrubbed pages.
- 246: after a first pass that called no eviction helper, the first
  scrubber wait is skipped when the free memory, which already includes
  the pages being scrubbed, is short of the request
  (`cheap_scrub1_skipped_short`; not for a discontiguous allocation that
  allows partial results, nor for pages below 2 MiB with a forced 2 MiB
  alignment), or when the scrubber holds no work PMA has not collected
  (`cheap_scrub1_skipped_idle`). The retry still runs. A free marks
  its frames as being scrubbed under the PMA lock but hands them to the
  scrubber only after releasing it; until then it counts as work for
  the scrubber (`scrubSubmitsPending`), so that the check does not call
  the scrubber idle while a scan already found those frames taken.
  `cheap_scrub_pending` counts the checks this kept from calling the
  scrubber idle; it also applies to the negative cache and the check of
  patch 248.
- 248: while the scrubber holds work, a contiguous allocation without
  partial results scans the regions it failed in again with the pages
  being scrubbed counted as free; if no run fits even then, the wait is
  skipped (`cheap_scrub1_skipped_norun`, time in `precheck_*`). A free
  since the scan keeps the wait.
- 247: PMA keeps a free generation that changes whenever frames may become
  available (a free, an unpin, a cleared scrubbing, evicting or blacklist
  attribute, a new region or eviction callback). If the first pass called
  no eviction helper and the generation did not change, the retry after
  the scrubber wait would fail the same way and is skipped
  (`cheap_scan2_skipped`), unless a free has frames marked as being
  scrubbed that it has not handed to the scrubber yet. A contiguous
  failure without an eviction helper is also stored in a negative cache of
  four entries per GPU (`cheap_neg_cache_store`): a later request with the
  same flags and page size, the same or a larger size and alignment, and a
  scan that starts at the same frame or above, fails at once, before it
  takes the allocation mutex, while the generation stands and the scrubber
  is idle (`cheap_neg_cache_hit`). Requests that name an address range, a
  region, a speed or localized memory, or turn the blacklist off, are not
  cached.

### Placement of contiguous allocations

PMA places every allocation at the first run that fits, scanning each
region from the bottom. With video memory full, the small allocations
cut up the holes at the bottom and the large contiguous ones find no
run, although enough memory is free in total. Patches 251 to 253 change
the placement within a region; the order of the regions stays as
`pmaSelector()` chose it. All module parameters can be changed at run
time and apply to the next allocations (`docs/tuning.md`).

- 251, "nvidia: place large contiguous allocations from the top": pinned
  contiguous allocations of at least `nv_pma_large_threshold_kb` (4096)
  are placed from the top of the region with the reverse scan PMA has,
  while `nv_pma_large_from_top` is 1 (the default; 0 keeps the placement
  of the unpatched driver). Patch 250 fixes the alignment of that scan
  next to localized memory, which only some GPUs have. `from_top` counts
  them, `from_top_fail` those that failed. Large contiguous allocations
  left at the bottom are counted by reason: `from_top_skip_unpinned`
  (UVM's unpinned allocations), `from_top_skip_persist` (asked for
  `PMA_ALLOCATE_PERSISTENT`; the persistence that
  `PreserveVideoMemoryAllocations` forces on all allocations does not
  count), `from_top_skip_partial` (partial results allowed) and
  `from_top_skip_placement` (a placement of their own: a direction, an
  address range, a region, a minimum speed, localized or protected memory,
  or the blacklist off). The NUMA path keeps its placement too.
- 252, "nvidia: optionally place small allocations in the smallest free
  run": with `nv_pma_small_best_fit=1` (default 0), an allocation below
  `nv_pma_large_threshold_kb` goes to the smallest free run it fits in,
  the lowest of equal ones; a discontiguous one takes its pages from the
  smallest runs first. Only free pages are placed so; otherwise the first
  fit runs as before. It costs one more pass over the region's map under
  the PMA lock (two for a discontiguous allocation). `small_best_fit`
  counts the allocations placed by best fit, `small_best_fit_fallback`
  those left to the first fit or failed, `small_best_fit_skip` those with
  a placement of their own. Experimental and off; built, not tested.
- 253, "nvidia: keep a reserve at the bottom for small allocations": the
  bottom `nv_pma_small_reserve_mb` (96 MiB, at most 1/64 of the region, 0
  turns it off) of each region, its end rounded up to the next physical 2
  MiB boundary so that the memory above starts on one, as the 2 MiB pages
  do (down instead if rounding up passes the cap; 96.5 MiB on a 12 GiB
  card whose region starts 1.5 MiB above a boundary), is kept for
  allocations up to `nv_pma_small_max_kb` (64 KiB). These are placed from
  the bottom and fill it first (`reserve_small`); one that finds it full
  goes above it (`reserve_overflow`, which with best fit on also counts
  small ones placed in a smaller run above the reserve). All other
  allocations start their scan above it (`reserve_held` counts the placed
  ones): medium ones upwards from there, large ones from the top. The
  reserve is hard: a held allocation does not try the reserve before it
  fails. `reserve_held_fail` counts every failure of a held allocation,
  for any reason (no run above the reserve, a hit of the negative cache,
  too little memory at all). `reserve_held_would_fit` and
  `reserve_held_would_fit_bytes` count the failed contiguous ones that
  scanned and would have found a run in the whole region, reserve included
  (alignment not checked): what the hard reserve costs. Allocations with a
  placement of their own may use the reserve (`reserve_skip`). Eviction
  does not keep out of the reserve: UVM picks the chunks to evict for a
  discontiguous allocation in the whole region, and a held allocation that
  got pages in the reserve that way counts as `reserve_evict_intrusion`.
  `reserve_used_bytes` and `reserve_peak_bytes` are samples of the use of
  the reserve and the most seen, taken after the scan of an allocation and
  before its pages are marked, in the region it scanned last; frames with
  only an attribute set (being scrubbed, evicted) count as used. The
  negative cache remembers the first frame of each failed scan, so a
  failure held above the reserve does not stand for a request that may use
  it.

Measured on a 12 GiB card in three Star Wars Jedi: Survivor sessions on
2027-01-01 with the series up to the reserve, before the review fixes
of that day (patches 200, 244 and 250, the pending frees of 246 and
`reserve_held_would_fit`), two with the reserve and one without:
the reserve use peaked at 67 and 68 MiB of 96 MiB, with
`reserve_overflow` and `reserve_evict_intrusion` at 0. The largest free
run after the game was 2694 MiB, against 897 MiB without the reserve.
The failed large allocations once video memory was full were 3167 and
3004, against 3093 without the reserve: the reserve kept the free space
together after the game, but did not lower the number of failures.
Whether the reserve stays on by default is open.

Why the reserve is hard: a last try within the reserve before a failure
would only serve the few medium allocations that fit into its free
part once video memory is full, and fill it with them; the small ones
that live long would then be scattered over the rest again. A replay of
the two sessions with the reserve (`pma_trace`) shows it: 3071 and 2935
failed contiguous allocations held above the reserve would each have
fit into its free part, but they were retries of few requests. Placed
there, the first 3 of each session (34.7 and 29.1 MiB, 5 to 12 MiB each)
would have filled it, and the rest failed anyway. The sessions sent
4.7 and 4.1 GiB of large allocations to system memory
(`sysmem_block_fallback`), so the hard reserve cost about 30 MiB of them
per session.

### PMA allocation latency

`/proc/driver/nvidia/pma_latency` (patch 249) holds log2 histograms of
every PMA allocation that succeeded or failed for lack of memory, for
all GPUs since the module was loaded:

```
version 1
bounds_ns 1000 2000 4000 ... 16384000
lock_wait <16 counts>
scan <16 counts>
scrub_ok <16 counts>
scrub_fail <16 counts>
total_ok <16 counts>
total_fail <16 counts>
```

Bucket k has the upper bound 1000 ns << k (`bounds_ns` lists the 15
bounds): bucket 0 holds times below 1 µs, the last bucket 16.384 ms and
more. The rows:

- `lock_wait`: the wait for the allocation mutex and the scrubber valid
  lock, of the allocations that took the mutex;
- `scan`: both scan passes of an allocation together, eviction helpers
  included, of the allocations that scanned;
- `scrub_ok`, `scrub_fail`: the scrubber waits of an allocation
  together, of the allocations that waited, split by success and
  failure;
- `total_ok`, `total_fail`: the whole `pmaAllocatePages()` call; the
  failures from the negative cache count here only.

Each allocation adds at most four atomic increments, without a lock.

### The video memory map

Patch 242 exports PMA's frame bitmap per GPU under
`/proc/driver/nvidia/gpus/<bdf>/`. A frame is 64 KiB.

- `vidmem_layout` (text): `version 1`, `clock monotonic`, `now_ns`,
  `frame_size`, `chunk_frames 32768`, `chunk_bytes`, the planes in
  order (`unpinned pinned evicting scrubbing persistent numa_reuse
  blacklist`; a frame with neither of the first two set is free), the
  number of regions, one line per region (`region <i> base <addr> size
  <bytes> frames <n> first_frame <n> offset <bytes> bytes <bytes>`) and
  `bitmap_bytes`.
- `vidmem_bitmap` (binary): the regions one after the other, at the
  offsets of `vidmem_layout`. A region is split into chunks of
  `chunk_frames` frames from its frame 0, the last one possibly
  shorter. A chunk holds the 7 planes one after the other, each
  ceil(frames / 64) little-endian 64-bit words, bit i of word w for
  frame 64 * w + i of the chunk. Read offsets and lengths must be
  multiples of 8.
- `vidmem_stats` (text): `total_frames`, `free_frames`,
  `total_2m_pages` and `free_2m_pages` from the PMA statistics, without
  a scan.

The files fail with `ENODEV` while the GPU is not initialized or lost,
`EAGAIN` during a reset, `EINVAL` for unaligned reads and `EIO` on other
errors. `tools/vidmem-analyze.py` summarizes a snapshot: frames per
plane, free frames, the largest free run, free aligned 2 MiB blocks and
a histogram of the free runs.

Cost: nothing without a reader. Each chunk of a read is copied under the
PMA spinlock, during which PMA allocations and frees wait. Measured on a
12 GiB card (6 chunks): a `pread()` of one chunk took 2 µs (median),
which bounds the time under the lock, the whole bitmap 12 µs, and
`vidmem_stats` about 1 µs. Single reads took up to about 2 ms on a busy
desktop; how much of that was under the lock was not measured. Read
whole chunks, and not more often than a few times a second.

Security: the files are world-readable (0444) for ease of use. Every
local user can see the video memory use of all processes, the pattern
of allocations but not their contents, which may serve as a side channel
on the allocation behavior of others, and a user reading in a tight
loop can slow down allocations a little through the spinlock. To
restrict them, chmod the files after the module has loaded; procfs
keeps the mode until the entries are removed:

```
chmod 0400 /proc/driver/nvidia/gpus/*/vidmem_bitmap /proc/driver/nvidia/gpus/*/vidmem_layout
```

## Useful tracing points

Function names that kprobes can attach to in `nvidia.ko` (not inlined in
615.78.08 and 620.70.06): `nv_alloc_system_pages`, `nv_free_system_pages`.
Struct offsets for `nv_alloc_t` change between releases; check with
`pahole -C nv_alloc_s /sys/kernel/btf/nvidia` before using
`tools/trace/nv-sysmem-fail-trace.sh` on a new release. The RM core
(`nv-kernel.o`, e.g. `gvaspaceMap_IMPL`, `dmaAllocMapping_GM107`) cannot be
probed: it is built without fentry, and kprobe_events refuses it as notrace.
For RM API calls, use the ioctl syscall tracepoints and decode the escape
parameters (`tools/trace/nv-vaspace-ioctl.bt`).

[pr-1706]: https://github.com/NVIDIA/open-gpu-kernel-modules/pull/1706
[issue-1747]: https://github.com/NVIDIA/open-gpu-kernel-modules/issues/1747
