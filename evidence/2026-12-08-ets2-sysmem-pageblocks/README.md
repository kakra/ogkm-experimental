# NVIDIA sysmem pages in Movable pageblocks after ETS2 (2026-12-08)

## Setup

- System: see `docs/system.md`
- Driver: 620.85.02, series `ogkm/620.85.02` at `44d310d9`, module option
  `NVreg_RegistryDwords="RmRoApiLock=0x27a,RmEnableLargePageSizeSysmemDefault=1"`,
  `NVreg_EnableSystemMemoryPools` at its default (529 = 4K, 64K, 2M pools)
- Kernel: 7.3.7, kernel parameter `page_owner=on`, boot 2026-12-08 22:40:52 CET
- KWin 6.8.4 with the lazy udmabuf patch from `userspace/kwin/`
- Workload: Euro Truck Simulator 2 (Proton, DXVK) for about 45 minutes on
  the usual desktop

## Steps

1. Boot with `page_owner=on`, desktop only.
2. 23:02 (21 min uptime): `cat /sys/kernel/debug/page_owner > po-before.txt`
   as root.
3. Play ETS2 for about 45 minutes, quit.
4. 00:04 (84 min uptime): the same dump again (`po-after.txt`).
5. `python3 -I tools/trace/page-owner-mixed.py po-<phase>.txt`, and the
   same with `--all`.

The raw dumps (each several hundred MB, every page of every process) are
not in this repository.

## Files

| File | Content |
|---|---|
| `page-owner-mixed-before.txt` | `page-owner-mixed.py` at 21 min: non-movable pages in Movable pageblocks by origin and by minute since boot |
| `page-owner-mixed-after.txt` | The same at 84 min, after ETS2 |
| `page-owner-mixed-all-before.txt`, `page-owner-mixed-all-after.txt` | With `--all`: every page whose migratetype differs from its block's |
| `page-owner-top-stacks-after.txt` | The most frequent allocation stacks of the "nvidia sysmem" and "other" origins in the 84 min dump, one example record each (one-off grouping script, not in `tools/`); memcg instance names replaced by `<instance>` |

## Result

Non-movable pages in Movable pageblocks (`page-owner-mixed-*.txt`):

| | 21 min, no game | 84 min, after ETS2 |
|---|---|---|
| all origins | 93,184 pages (364 MiB) | 311,798 pages (1218 MiB) |
| NVIDIA sysmem | 1,804 pages (7 MiB) in 23 blocks | 216,665 pages (846 MiB) in 12,251 blocks |
| btrfs | 82.7 MiB in 360 blocks | 97.7 MiB in 674 blocks |
| slab | 157.4 MiB in 2,503 blocks | 71.2 MiB in 2,033 blocks |

- After the game, NVIDIA sysmem is 70 % of the mixed pages. Per process:
  dxvk-cs 146,347 pages, eurotrucks2.exe 38,824, fossilize_replay 16,932.
- The pages come in bursts: minute 22 (19,261 pages), 42 (40,473) and 48
  (74,217 pages, 290 MiB) since boot.
- 196,308 of the 216,438 NVIDIA sysmem records share one stack (#1 in
  `page-owner-top-stacks-after.txt`): `sysmemConstruct_IMPL` →
  `memdescAlloc` → `osAllocPagesInternal` → `nv_alloc_pages` →
  `nv_alloc_system_pages`, order 0, mask
  `GFP_KERNEL_ACCOUNT|__GFP_ZERO|__GFP_NOWARN|__GFP_RETRY_MAYFAIL`.
  The second stack (8,976 pages) is the direct map split of
  `_set_pages_array()` when `nv_alloc_system_pages()` makes pages
  write-combined: page tables of the kernel direct map, also order 0 and
  unmovable.
- On average about 18 NVIDIA pages sit in each block they mix into, so a
  few hundred MB are enough to keep most 2 MB blocks from being compacted.
- `swap_cache_alloc_folio` from zswap writeback (29,247 pages) is the
  second origin. Those are LRU pages allocated without `__GFP_MOVABLE`;
  that is a kernel matter and not part of this series.

Noted during the run, the files were not kept:
`/proc/pagetypeinfo` at 00:00 had 12,280 of 13,497 Movable pageblocks of
zone Normal mixed, and 19 / 1 free Movable blocks of order 4 / 5 (10,508 /
893 at 23:17). `/proc/driver/nvidia/vram_pressure` counted 7,080
`vidmem_alloc_fail` (29.6 GiB), so the sysmem bursts are VRAM overflow
that the user space driver placed in system memory.

## Open questions

- Why every one of these allocations is order 0 although
  `RmEnableLargePageSizeSysmemDefault=1` was set: an explicit 4KB request
  from the user space driver, or failed 64K/2M attempts that RM retried
  with 4K. `page_owner` cannot tell; see
  `evidence/2026-12-09-ets2-sysmem-pagesize/`.
