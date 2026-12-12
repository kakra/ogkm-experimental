# NVIDIA sysmem pages in Movable pageblocks

- **Status:** analysis, no patch; measured on 620.85.02 with the series at
  `44d310d9`. The question why the user space driver gets 4 KB pages even
  with `RmEnableLargePageSizeSysmemDefault=1` is open.
- **Evidence:** `evidence/2026-12-08-ets2-sysmem-pageblocks/`,
  `evidence/2026-12-09-ets2-sysmem-pagesize/`,
  `evidence/2026-12-12-ets2-sysmem-block-spread/`
- **Tools:** `tools/trace/page-owner-mixed.py`,
  `tools/trace/nv-sysmem-pagesize.bt`, `tools/trace/nv-sysmem-pageattr.bt`
- **Related:** `analysis/2026-10-24-sysmem-fragmentation.md` (high-order
  attempts and their fallback), `userspace/kwin/` (pinned shm buffers)

## Summary

After some uptime, the test system has almost no free blocks of order 8
or higher, and compaction cannot make new ones because most Movable
pageblocks hold a few pages that cannot be moved. The series already
handles the high-order attempts of the driver (fail fast, fallback to
smaller pages). The larger effect is the opposite case: on GA102, client
sysmem is allocated as single 4 KB pages, unmovable, and when VRAM
overflows, the user space driver allocates hundreds of MB of it within a
minute. With the Unmovable free lists empty, the page allocator spreads
these pages over the Movable pageblocks.

Measured after 45 minutes of ETS2: 846 MiB of NVIDIA sysmem lay in
12,251 Movable pageblocks, about 18 pages per block, 70 % of all
non-movable pages in Movable blocks. In a second session, every
`nv_alloc_pages()` call used 4 KB pages, although
`RmEnableLargePageSizeSysmemDefault=1` was set: the pages are not a
fallback from failed large allocations. Three later runs, after kernel
changes outside the series had removed other origins, show NVIDIA
sysmem as the origin that touches the most Movable blocks every time:
even 147 MiB of it mixed 62 % of them.

## Code path

- `memmgrGetSysmemPageSize()` (`mem_mgr.c`) returns the OS page size
  unless `bSysmemPageSizeDefaultAllowLargePages` is set and the
  allocation comes from a client. The HAL sets that flag only on some
  integrated GPUs; on GA102 it is false. The registry key
  `RmEnableLargePageSizeSysmemDefault=1` sets it.
- `sysmemConstruct()` retries with smaller pages only for
  `NVOS32_ATTR_PAGE_SIZE_DEFAULT` when that flag is set, and, with patch
  76 of the series, for explicit BIG/HUGE requests. An explicit
  `NVOS32_ATTR_PAGE_SIZE_4KB` stays 4 KB in every case.
- The page size becomes the CPU allocation order
  (see `docs/driver-internals.md`). For 4 KB pages,
  `nv_alloc_system_pages()` allocates order 0 with
  `GFP_KERNEL_ACCOUNT | __GFP_ZERO | __GFP_NOWARN | __GFP_RETRY_MAYFAIL`:
  unmovable, without `__GFP_MOVABLE` or `__GFP_RECLAIMABLE`.
- Write-combined and uncached pages are switched with
  `_set_pages_array()`, which splits the kernel direct map. The page
  tables for that split are order-0 unmovable pages as well (8,976 of
  them in the first measurement).
- RM has no way to migrate a page the GPU has mapped, so the pages have
  to stay unmovable. What can change is where they come from.

For comparison, i915 (Linux 7.3,
`drivers/gpu/drm/i915/gem/i915_gem_shmem.c`) allocates GEM pages from
shmem with `GFP_HIGHUSER | __GFP_RECLAIMABLE`, first without reclaim and
with `__GFP_NORETRY`. Its pages land in Reclaimable pageblocks, and an
integrated GPU has no VRAM overflow that moves GBs into system memory.

## Measurements

### Two page_owner dumps around ETS2 (2026-12-08)

`evidence/2026-12-08-ets2-sysmem-pageblocks/`, kernel 7.3.7 with
`page_owner=on`, KWin with the lazy udmabuf patch.

| Non-movable pages in Movable blocks | 21 min, no game | 84 min, after ETS2 |
|---|---|---|
| all origins | 364 MiB | 1218 MiB |
| NVIDIA sysmem | 7 MiB in 23 blocks | 846 MiB in 12,251 blocks |

Almost all NVIDIA pages share one stack: `sysmemConstruct_IMPL` →
`memdescAlloc` → `osAllocPagesInternal` → `nv_alloc_pages` →
`nv_alloc_system_pages`, order 0. They came from dxvk-cs, the game and
fossilize_replay, in bursts of up to 74,217 pages (290 MiB) in one
minute. Those bursts are VRAM overflow: `vidmem_alloc_fail` counted
7,080 failed video memory allocations (29.6 GiB) in that boot.

### Page size of every sysmem allocation (2026-12-09)

`evidence/2026-12-09-ets2-sysmem-pagesize/`, kernel 7.3.8, same driver
and registry key, `nv-sysmem-pagesize.bt` over a whole ETS2 session:

- 381 calls, 4,746 MiB, all with a page size of 4096, all successful.
  No 64 KB or 2 MB attempt.
- 17,403 of the NVIDIA pages allocated during the session ended up in
  Movable pageblocks, most of them while the game was loading.
- Over the whole boot, including a nightly backup, fossilize_replay put
  11,010 pages into Movable blocks at about 3 pages per block: little
  memory, but it mixes thousands of blocks.

So the registry key alone does not change this path. Either the user
space driver asks for 4 KB pages explicitly, or its allocations do not
reach `memmgrGetSysmemPageSize()` with the default attribute.
`nv-sysmem-pageattr.bt` reads the requested attribute from the
allocation ioctls to tell the two apart; it has not been run yet.

### Spread over the blocks (2026-12-10 to 2026-12-12)

`evidence/2026-12-12-ets2-sysmem-block-spread/`, three ETS2 runs after
kernel changes outside this series had moved the zswap swap cache and
bcache btree buffers out of the Movable pageblocks:

| Run | NVIDIA sysmem in Movable blocks | Blocks | Pages per block |
|---|---|---|---|
| 1 | 988 MiB | 12,472 | about 20 |
| 2 | 147 MiB | 8,453 | about 4.5 |
| 3 (with a backup) | 270 MiB | 11,226 | about 6 |

The amount follows how much the game spilled out of VRAM; the number of
blocks hardly does. Large pages for big buffers alone would not fix
this, since a few pages per block are enough. What matters is that the
pages of one burst land in as few blocks as possible, which is what the
arena below would do.

In the boot of runs 2 and 3, RM counted only 9 failed video memory
allocations, yet hundreds of MB of client sysmem were allocated. The
user space driver likely places memory in sysmem by itself when its
VRAM budget is used up, without a failed allocation in RM. Counters in
RM see only part of the overflow.

### Other origins

- KWin pinned every `wl_shm` buffer through a udmabuf that NVIDIA never
  imports. In an earlier extfrag trace of ETS2 (not in this repository)
  that was about as many mixed pages as NVIDIA sysmem. The patch in
  `userspace/kwin/` removes it on NVIDIA.
- zswap writeback allocated swap cache folios without `__GFP_MOVABLE`
  (29,247 pages in the first dump). That is a kernel change outside this
  series; with it, those pages no longer show up in the second dump.
- Slab of btrfs, xfs and the dentry cache mixes blocks mainly during
  file system scans and backups.

## Options

None of these is implemented. The order follows what the measurements
show so far; with the later runs, the arena is the option that covers
the most blocks.

| Option | Where | Expected effect | Size |
|---|---|---|---|
| Find out why client sysmem is 4 KB (`nv-sysmem-pageattr.bt`); if RM ignores the default for a reason that can be fixed, large pages would bundle big buffers | measurement, maybe RM | high for buffers of 64 KB and more | small |
| Allocate 4 KB sysmem pages from order-9 chunks the driver holds (an arena), refilled in the background, falling back to order 0 | `nv-vm.c` | high, also for small allocations | large, about 400 to 600 lines |
| Take the arena chunks from a CMA area if the kernel has one, before order 9 from the buddy allocator | `nv-vm.c` | keeps the chunks out of the Movable blocks | medium, on top of the arena |
| Keep a floor of order-9 pages in the existing pools; give back order 0 first under pressure | `nv-vm.c` | low to medium, only with large pages in use | small |
| Large attempts without direct reclaim at all | `nv-vm.c` | latency, matters once large pages are used | small |
| Allocate short-lived or pooled pages with `__GFP_RECLAIMABLE`, as i915 does | `nv-vm.c` | unknown | small |
| `nv_drm_lock_user_pages()` with `FOLL_LONGTERM` | nvidia-drm | medium for pinned user pages | small |
| Less VRAM overflow (smaller VRAM budget of other applications, `dxgi.maxDeviceMemory`) | configuration | every allocation that stays in VRAM is not in system memory | none |

Notes on the arena with a CMA source:

- `cma_alloc()` migrates the pages in the area synchronously, under a
  mutex per area. It must not run in the allocation path of the game:
  fill the arena from a worker between a low and a high mark, and fall
  back to the next source at once when it is empty.
- A `cma=` area by itself has no effect: the driver allocates with
  `alloc_pages()` and maps with the DMA API, not with
  `dma_alloc_coherent()`. The arena has to sit in
  `nv_alloc_system_pages()`.
- A long-term pin from user space migrates pages out of a CMA area first,
  which makes a large area more expensive. Keep it small.
- One counter per source (CMA, order 9, order 0) under
  `/proc/driver/nvidia/` shows whether the stall disappears or only moves
  into `cma_alloc()`; `compact_stall` and `cma_alloc_success` /
  `cma_alloc_fail` in `/proc/vmstat` and the `cma:cma_alloc_start` /
  `cma:cma_alloc_finish` tracepoints show the rest.
- A single overflow burst was up to 290 MiB, 846 MiB in one session. A
  fixed reserve of 256 MB would not cover that.

## Open questions

- What page size attribute does the user space driver request for its
  sysmem allocations (`nv-sysmem-pageattr.bt`)?
- Do the NVIDIA pages that remain after the game sit in the driver's page
  pools or are they still allocated by a client?
- How much memory may an arena or CMA area bind permanently on a desktop
  with 31 GiB of RAM?
