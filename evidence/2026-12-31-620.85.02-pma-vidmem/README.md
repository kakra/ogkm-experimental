# Failed contiguous video memory allocations and the PMA map (2026-12-31)

Measurements for [the 620.85.02 recut analysis](../../analysis/2026-12-31-620.85.02-recut.md):
a game session with the new PMA diagnostics and the video memory map of
patch 238, the counters of the review state before the recut for
comparison, and a Vulkan VRAM overcommit test.

## Setup

- System: see [`docs/system.md`](../../docs/system.md) (RTX 3080 Ti 12 GiB,
  31 GiB RAM, single NUMA node).
- Driver: 620.85.02 with the series. `swjs/` and `vramtest/`: the code of
  `ogkm/620.85.02` at `52b4d1e5` (built from the identical tree before the
  commit messages were final). `swjs-review/`: the review state before the
  recut, with maseckt's unmap series but without reserve v3, the PMA trace
  and the video memory map.
- Kernel: 7.3.11; `swjs/` and `vramtest/` 15 to 35 minutes after boot.
- `swjs/`: Star Wars Jedi: Survivor (Steam, Proton, vkd3d-proton with
  `VKD3D_CONFIG=no_descriptor_heap`), two starts in one capture: the first
  about 55 s up to the main menu, the second about 7 min in gameplay, VRAM
  full from about 1.5 min in. `swjs-review/`: the same game, about 12 min,
  counters since module load (nothing else used much video memory).
- `vramtest/`: BadmanMassive's `vramtest.c` from upstream issue
  [#1652][issue-1652] ([comment][badman]; not included here, build it from
  there), built with `gcc -O1 -lvulkan`, run with
  `VK_LOADER_LAYERS_DISABLE='~implicit~'` and 64 MiB blocks, nothing else
  running but the desktop.

## Steps

1. Counters before: `/proc/driver/nvidia/{pma_contig_fail,vram_pressure,sysmem,fix_hits}`,
   `/proc/buddyinfo` (vramtest only), and the video memory map:
   `cat vidmem_layout`, `dd if=vidmem_bitmap bs=28672` under
   `/proc/driver/nvidia/gpus/<bdf>/`.
2. During the run: `vidmem_stats` every second, the bitmap every 5 s
   (`swjs/`) or 2 s (`vramtest/`), `/proc/buddyinfo` every 5 s (vramtest).
3. Counters and bitmap after the run.
4. vramtest runs, one after the other, waiting for the free frames to
   return to idle in between: `vramtest 6144 1 time 64`,
   `vramtest 12288 1 time 64`, `vramtest 14336 1 time 64`,
   `vramtest 14336 0 - 64`.

## Files

| File | Content |
|---|---|
| `swjs/pre-*.txt`, `swjs/post-*.txt` | counters before and after both starts |
| `swjs/vidmem_layout.txt` | the layout of the bitmaps |
| `swjs/vidmem_stats-1s.txt` | `vidmem_stats` every second, each block after a `t <unix time>` line |
| `swjs/bitmap-timeline.csv` | every bitmap snapshot (141 plus before and after) summarized: frames per plane, free frames, largest free run, free runs, runs below 2 MiB, free aligned 2 MiB blocks |
| `swjs/bitmaps/after-boot.bin` | the bitmap about 5 min after boot, before any game |
| `swjs/bitmaps/before.bin`, `full-1798733012.bin`, `after.bin` | before the game, with VRAM full in the second start, after both starts |
| `swjs/kernel-nvrm.txt` | the NVRM lines of the kernel log during the capture |
| `swjs-review/nv-*.txt` | counters of the review state after its session |
| `vramtest/<run>/vramtest.txt` | output of the run |
| `vramtest/<run>/pre-*.txt`, `post-*.txt` | counters, `vidmem_stats` and `/proc/buddyinfo` before and after |
| `vramtest/<run>/stats.txt`, `buddyinfo/` | `vidmem_stats` every second, `/proc/buddyinfo` every 5 s |
| `vramtest/<run>/bitmap-timeline.csv` | the bitmap snapshots of the run, summarized as above |
| `vramtest/kernel-nvrm.txt` | the NVRM lines of the kernel log during runs 2 to 4 |

Summarize a bitmap with
`tools/vidmem-analyze.py swjs/vidmem_layout.txt swjs/bitmaps/after.bin`.
Counter deltas: `join <(sort pre-vram_pressure.txt) <(sort post-vram_pressure.txt)`.

## Result

See the analysis. In short:

- `swjs/`: 5348 failed contiguous allocations (5201 with enough free memory
  in total but no run large enough), none of which called an eviction
  helper; the unpinned plane is 0 in every snapshot. The largest free run
  was 6611 MiB after boot, 4 to 11 MiB with VRAM full, and 920 MiB after
  the game. No Xid, no kernel warning.
- `vramtest/`: with pageable memory, blocks raised to high priority move
  onto the card; without it, priority only decides the placement at
  allocation. The 64 KiB to 4 KiB retries of system memory come with low
  free memory, not with a full pageblock reserve.

## Open questions

- Frame times of the `swjs/` session are missing (the MangoHud log covered
  only the menu of the first start).
- Whether the 16 times more 64 KiB system memory retries in `swjs/` (175)
  than in `swjs-review/` (11) come from the reserve or from the scene: no
  `/proc/buddyinfo` in that capture.

[issue-1652]: https://github.com/NVIDIA/open-gpu-kernel-modules/issues/1652
[badman]: https://github.com/NVIDIA/open-gpu-kernel-modules/issues/1652#issuecomment-8250126733
