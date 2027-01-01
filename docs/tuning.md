# Kernel and driver settings

Settings that made a measurable difference on the test system
(`docs/system.md`), or that follow from the driver internals
(`docs/driver-internals.md`). Each entry says how well it is backed. None of
them replaces the patches: they reduce how often a big sysmem allocation
fails, they cannot guarantee free order-4 or order-9 blocks after days of
uptime.

## Memory management

| Setting | Value | Why | Backed by |
|---|---|---|---|
| `vm.watermark_scale_factor` | keep the default (10) | 200 made kswapd start earlier, but it also scales the watermark boost: with `watermark_boost_factor` 15000 the boosted watermarks reached about 2.1 GB, allocations without reclaim (BPF arena pages of scx_lavd) failed with 2.8 GB free, and most reclaim ran as direct reclaim. With 10 the boost is capped at about 450 MB | measured 2026-11-13: after going back to 10, direct reclaim dropped from about 208k to 1.9k pages in the same interval and `allocstall_movable` stayed flat. An earlier test on 2026-10-18 with 200 showed no failed sysmem allocations in one game session, but did not compare against 10 |
| THP `shmem_enabled` | `advise` (not `within_size`/`always`) | Wine backs anonymous sections with memfd (shmem). With `within_size`, 354301 `thp_file_fallback` vs. 36753 `thp_file_alloc`, each fallback waking kswapd/kcompactd | measured 2026-10-18 |
| THP `enabled` / `defrag` | `madvise` / `defer+madvise` | no synchronous compaction for applications that did not ask for it | in use, not compared |
| `vm.compaction_proactiveness` | 40 to 80 | kcompactd keeps the order-9 fragmentation score lower in the background; only helps for movable pages | in use (60), effect not measured |
| `vm.watermark_boost_factor` | keep the default (15000) | reacts to pageblock stealing by unmovable allocations | reasoning only |
| `vm.min_free_kbytes` | moderate (262144 here) | raising it further does not help: free pages are not the problem, contiguous ones are | observed |
| `vm.defrag_mode` | 0 | 1 caused a compaction storm on the [test system](system.md) | observed 2026-10-05 |
| `cma=` (e.g. `cma=1G`) | optional, with the series (patches 236, 237) | the pageblock reserve of the series refills from the default CMA area when compaction cannot keep up, and grows during allocation bursts; the driver holds at most half of it, the rest stays for other users such as dma-direct devices with `iommu=pt`. Needs a kernel with `CONFIG_CMA` and `CONFIG_DMA_CMA`. Outside the driver's use the area serves movable pages (page cache, anonymous memory), so it is not lost, but unmovable allocations cannot use it; blocks handed out from it are not charged to a memory cgroup | in use (1G); one game load, and a 46-minute session started on a fragmented system where CMA supplied 2.44 of 2.78 GiB of block allocations (see HISTORY 2026-12-15) |
| `movablecore=` | do not use | the driver's sysmem is unmovable and cannot live in ZONE_MOVABLE; a movable zone shrinks the space it can use | reasoning only |
| `init_on_alloc` | 0 is possible with the series | The driver zeroes its GPU system memory itself as long as `NVreg_InitializeSystemMemoryAllocations` stays at its default of 1, and the series zeroes the RM heap (`os_alloc_mem()`, patch 92). The nvidia-uvm and nvidia-modeset heaps are not covered; no bug from that is known | code reading, not yet run with 0 | code reading |

`echo 1 > /proc/sys/vm/compact_memory` before starting a game does not reach
order 9 once Unmovable pageblocks are spread over the zone
(`evidence/2026-10-26-gotg-explicit-pagesize/`). A reboot does.

## Driver module options

| Option | Recommendation | Why |
|---|---|---|
| `NVreg_InitializeSystemMemoryAllocations=0` | remove | GPU system memory is then not zeroed by the driver. UVM's channel error notifier comes from such memory, and `uvm_channel.c` treats any non-zero status as an error: a possible cause of the spurious "uvm encountered global fatal error" plus Xid 154 seen shortly after boot with driver 580, which went away with `init_on_alloc` (code reading; that this option was set at the time is an unverified assumption, see [xid-errors](xid-errors.md)) |
| `NVreg_UsePageAttributeTable=1` | remove | does not exist any more, only logs "unknown parameter" |
| `nvidia-drm.modeset=1`, `nvidia-drm.fbdev=1` | keep | required for Wayland compositors |
| `nvidia_drm.vblank` | default | on by default with the series, off upstream; `1` enables the RG vblank callbacks under `nvkms_lock` (see `docs/driver-internals.md`), `0` turns them off |
| `nvidia_drm.deadline_boost` | default | only exists with the series (patch 2); `0` turns the deadline boost off |
| `nvidia_modeset.vrr_lfc`, `nvidia_modeset.vrr_lfc_lowest_multiplier` | default (`Y`, `N`) | only exist with the series (patches 124 and 201); low framerate compensation repeats frames below the display's minimum refresh rate. `vrr_lfc_lowest_multiplier=Y` repeats each frame as few times as possible and keeps the refresh rate low and steady, which some panels flicker less with; by default the multiplier nearest the middle of the VRR range is used. Both can be changed at runtime in `/sys/module/nvidia_modeset/parameters/` | default not changed so far |
| `nvidia_modeset.vrr_lfc_hw_timer` | default (`N`) | only exists with the series (patch 216): LFC repeats are timed by the display hardware (its minimum refresh interval) instead of a timer on the nvkms thread, which runs about 0.7 ms late; experimental, only for a display on one head, can be changed at runtime | default not changed so far |
| `nvidia.sysmem_block_reserve_mb` | default (128) | only exists with the series (patch 235): free pageblocks kept in reserve for large order-0 sysmem allocations, refilled in the background; charged to the caller's memory cgroup when taken, except blocks from CMA. `0` turns the reserve off. Single-node systems only. See `docs/driver-internals.md` |
| `nvidia.sysmem_arena_mb` | default (256) | only exists with the series (patch 239): cap of the arena of pageblocks for order-0 sysmem allocations below a pageblock. The arena is not charged to a memory cgroup; this cap bounds it. `0` turns it off. Single-node systems only |
| `nvidia.uncached_pool_max_mb` | default (256) | only exists with the series (patch 55): MiB of uncached and write-combined system memory kept uncached for reuse after free, so that reuse skips the page attribute changes; `0` turns the pools off. Can be changed at runtime in `/sys/module/nvidia/parameters/` |
| `nvidia.nv_pma_large_from_top` | default (`1`) | only exists with the series (patch 251): contiguous video memory allocations of at least `nv_pma_large_threshold_kb` are placed from the top of the region, the small ones stay at the bottom, so that they do not cut up the runs the large ones need. On by default so that it covers the allocations of boot and desktop; `0` keeps the placement of the unpatched driver. All `nv_pma_*` options can be changed at runtime in `/sys/module/nvidia/parameters/` and apply to the next allocations. See `docs/driver-internals.md` |
| `nvidia.nv_pma_large_threshold_kb` | default (4096) | only exists with the series (patch 251): the smallest contiguous allocation in KiB placed from the top; 4 MiB was the smallest of the failed requests in the game session it was chosen for |
| `nvidia.nv_pma_small_best_fit` | default (`0`) | only exists with the series (patch 252): `1` places allocations below `nv_pma_large_threshold_kb` in the smallest free run they fit in. Experimental and off by default; built, not tested |
| `nvidia.nv_pma_small_reserve_mb` | default (96) | only exists with the series (patch 253): MiB at the bottom of each video memory region, at most 1/64 of the region, its end rounded up to a physical 2 MiB boundary, kept for allocations up to `nv_pma_small_max_kb`; all other allocations start their scan above it and do not use it, also when the rest is full (a hard reserve: in two game sessions, it cost about 30 MiB of large allocations that went to system memory; `reserve_held_would_fit` counts it). `0` turns it off. Whether it stays on by default is open: in two game sessions with it against one without, it raised the largest free run after the game, but did not lower the number of failed large allocations (see `docs/driver-internals.md`) |
| `nvidia.nv_pma_small_max_kb` | default (64) | only exists with the series (patch 253): the largest allocation in KiB placed in the reserve of `nv_pma_small_reserve_mb` |
| `NVreg_RegistryDwords="RmRoApiLock=0x27a"` | in use, no regressions so far | recommended by NVIDIA in egl-wayland issue 164: read API lock for alloc, CPU and DMA map/unmap, controls stay as by default. Allocations of sysmem then no longer block every other RM client. NVIDIA mentions known, unlikely alloc races. Append with `;` to an existing `RegistryDwords` value; check with `grep -i registry /proc/driver/nvidia/params`. See `analysis/2026-11-07-rm-ro-api-lock.md` |

## Games

| Setting | Effect |
|---|---|
| `DXVK_CONFIG="dxgi.maxDeviceMemory = <MB>"` (D3D12 via vkd3d-proton reads it too) | lowers the VRAM budget the game sees, so it fills VRAM later and needs sysmem less often. It does not limit what the driver really allocates (11.9 of 12.3 GB were in use with 7000) |
| `VKD3D_CONFIG=no_upload_hvv` | moves upload heaps out of ReBAR VRAM; a game ran 24 min instead of 1.5 min before the same failure |
| Hardware acceleration off in background browsers/chat clients | frees VRAM (about 4 GB were in use by the desktop before a game started) |

With the patches of the 615.78.08 series, the tested game ran a 3 hour
session without the budget workaround; the explicit page size fallback
triggered 8 times (`evidence/2026-10-27-lock-stall-remeasure/`). One session
is not proof that the workaround is no longer needed.

## dmem cgroups

If a tool protects the foreground game with dmem cgroups, it has to use
`dmem.min` for the NVIDIA driver; `dmem.low` is ignored. Do not set a small
`dmem.max` on the compositor's slice: a full Plasma session uses about
1000 MiB of VRAM. See `analysis/2026-10-23-dmemcg.md`.

## Diagnosis

- `/proc/buddyinfo`: free blocks per order. Zone Normal with zeros from
  order 8 or 9 on means big sysmem allocations will fail or stall.
- `/proc/pagetypeinfo` (root): Unmovable vs. Movable pageblocks.
- `grep -E 'compact_(stall|fail|success)|allocstall' /proc/vmstat`
- `journalctl -k | grep -E 'NVRM|x86/PAT|Xid'`
- `tools/trace/nv-pat-latency.bt` for PAT and sysmem latency,
  `tools/trace/nv-sysmem-fail-trace.sh` for failing allocations with their
  order.
- `tools/trace/nv-sysmem-pagesize.bt`: page size, contiguity and result of
  every `nv_alloc_pages()` call by process. Shows whether sysmem comes as
  4 KB pages directly or after failed 64 KB / 2 MB attempts.
- `tools/trace/nv-sysmem-pageattr.bt`: the page size attribute that the
  user space driver requests in its sysmem and vidmem allocation ioctls
  (default, 4KB, big, huge). Not run yet.
- `/proc/driver/nvidia/sysmem` (series, no root): the driver's sysmem in
  use by caching type, its page pools, the pageblock reserve and the
  small-page arena. The `sysmem_*` counters in
  `/proc/driver/nvidia/vram_pressure` show how often allocations took
  whole pageblocks and how often they still fell back to single pages
  (`sysmem_block_fallback`, `sysmem_block_tail`, `sysmem_arena_fallback`).
- `tools/trace/page-owner-mixed.py` on a saved `page_owner` dump (kernel
  parameter `page_owner=on`): which allocations put non-movable pages into
  Movable pageblocks, by origin and minute since boot.
