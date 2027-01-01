# PMA placement and the reserve for small allocations (2027-01-01)

Evaluated in
[analysis/2027-01-01-pma-placement.md](../../analysis/2027-01-01-pma-placement.md).

## Setup

- System: see `docs/system.md` (RTX 3080 Ti, 12 GiB)
- Driver: 620.85.02, series `ogkm/620.85.02` up to patch 250 of the export
  of 2027-01-01 plus a PMA trace patch (not part of the series), without
  the change of patch 250 to `frag_fail`. The runs of 2026-12-31 used the
  series without patches 242 to 250. Patch numbers are those of the export
  before the review fixes of 2027-01-01 (head `f6f6c7e4`); with them, 248
  and 250 are 251 and 253. The 19:17 run used the exported series with
  the review fixes (head `e7e5cf46`), without a trace patch, right after
  a reboot.
- Kernel: 7.3.11
- Workload: Star Wars Jedi: Survivor (Proton, vkd3d-proton), the same route
  in the same place of the game, about five minutes per run, on a KDE
  Plasma Wayland desktop with a browser and other programs open (fewer in
  the 16:00 run and the 19:17 run).

| Prefix | Run | Reserve (250) | Large from the top (248) |
|---|---|---|---|
| `1231a`, `1231b` | 2026-12-31 16:57 and 19:19 | no | no |
| `0144` | 2027-01-01 01:44 | no | no |
| `1325` | 2027-01-01 13:25 | no | yes |
| `1518` | 2027-01-01 15:18 | 96 MiB for up to 64 KiB | yes |
| `1600` | 2027-01-01 16:00 | 96 MiB for up to 64 KiB | yes |
| `1633` | 2027-01-01 16:33, desktop about 30 min after the 16:00 run, same boot as `1518` and `1600` | yes | yes |
| `1917` | 2027-01-01 19:17, series `e7e5cf46`, after a reboot | 96 MiB for up to 64 KiB | yes |
| `1939` | 2027-01-01 19:39, desktop 17 min after the 19:17 run | yes | yes |
| `1959` | 2027-01-01 19:59, desktop 37 min after the 19:17 run | yes | yes |

## Steps

1. Start the capture, start the game, play the route, quit the game, stop
   the capture.
2. The capture script read, with `G=/proc/driver/nvidia/gpus/<bdf>`:
   `$G/vidmem_layout` once, `$G/vidmem_stats` every second,
   `$G/vidmem_bitmap` every 5 s, `/proc/driver/nvidia/vram_pressure` and
   (from the 16:00 run) `/proc/driver/nvidia/sysmem` every second,
   `/proc/vmstat`, `/proc/meminfo` and `/proc/pressure/*` every second,
   and `pma_contig_fail`, `pma_latency`, `vram_pressure`, `sysmem` and
   `fix_hits` before and after.
3. The `*-largest-run.tsv` files were computed from the saved bitmaps:
   free frames (neither unpinned nor pinned) and the largest run of free
   frames, as `tools/vidmem-analyze.py` does for one snapshot.

## Files

| File | Content |
|---|---|
| `<run>-largest-run.tsv` | per saved bitmap (every 5 s): time, free MiB, largest free run in MiB |
| `<run>-pre-pma_contig_fail.txt`, `<run>-post-*.txt` | the counters of the series before and after the run |
| `1600-sys.tsv`, `1917-sys.tsv.xz` | one line per second of the run: vmstat reclaim and swap counters, PSI totals in µs, meminfo in kB (counters are cumulative) |
| `1600-mangohud.csv.xz`, `1917-mangohud.csv.xz` | MangoHud logs of the runs (frame times; the time of a frame is the time in the file name plus `elapsed`) |
| `1917-layout.txt`, `1917-post-bitmap.bin.xz`, `1939-*`, `1959-*` | the video memory map right after the 19:17 run, 17 min and 37 min later |
| `1633-*.txt`, `1633-bitmap.bin.xz` | one snapshot of the video memory map and the counters on the desktop at 16:33 |

The bitmaps of the runs and the PMA traces are not included (about 50 MB
per run).

## Result

- Largest free run at the end of the game: 920 and 499 MiB (2026-12-31),
  460 MiB (13:25) without the reserve; 1428 MiB (15:18) and 3686 MiB
  (16:00) with it. At 16:33 on the desktop: 5384 MiB of 7906 MiB free.
- Failed contiguous allocations (`count` in `post-pma_contig_fail`): 3093
  without the reserve, 3167 and 3004 with it.
- The reserve peaked at 67 and 68 MiB during the runs
  (`reserve_peak_bytes` in `post-pma_contig_fail`, cumulative over the
  boot, so the 16:00 value includes 15:18), 74 MiB at 16:33;
  `reserve_overflow` and `reserve_evict_intrusion` stayed 0.
- 16:00 run: a system-wide stall of 13.9 s at 16:02:50, with PSI memory full
  and io full of 8.9 s each and 258 MiB swapped out (`1600-sys.tsv`).
- 19:17 run (review fixes, after a reboot, swap empty before the game):
  largest free run 7940 MiB before the game, 2098 MiB at its end, 3336
  MiB 17 min later and 6516 MiB of 8135 MiB free 37 min later (in steps,
  when single allocations in the middle were freed); 3878 refused
  contiguous allocations, 367 block fallbacks with 3.81 GB; reserve peak
  80 MiB, no overflow; `reserve_held_would_fit` 2960; no system-wide
  stall, longest frame 1.9 s, when the game's menu was opened and the game
  was closed.

## Open questions

- Run-to-run variation: one run per variant.
- Frame times with and without the reserve.
- The regular short stutter (130 to 360 ms, about twice a minute) once
  video memory is full, in both runs with frame times.
- HDR switching and suspend/resume were not tested with the series of
  head `e7e5cf46`.
