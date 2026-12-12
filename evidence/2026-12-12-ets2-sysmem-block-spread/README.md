# NVIDIA sysmem spread over Movable pageblocks in three ETS2 runs (2026-12-10 to 2026-12-12)

Follow-up to `evidence/2026-12-08-ets2-sysmem-pageblocks/`. Between these
runs, kernel changes outside this series moved other origins out of the
Movable pageblocks (zswap swap cache, bcache btree buffers). The question
here: how much NVIDIA sysmem lands in Movable blocks, and in how many
blocks, once it is the main remaining origin.

## Setup

- System: see `docs/system.md`
- Driver: 620.85.02, series `ogkm/620.85.02` at `44d310d9`,
  `RmEnableLargePageSizeSysmemDefault=1` in `NVreg_RegistryDwords`
- Kernel: 7.3.8 with `page_owner=on` and local memory management changes
  (not part of this series); run 1 on one boot, runs 2 and 3 on a later
  boot with transparent huge pages set to `always`
- Workload: Euro Truck Simulator 2 (Proton, DXVK) on the usual desktop

| Run | Boot | Dump | What ran before the dump |
|---|---|---|---|
| 1 | 2026-12-10 22:28 | 2026-12-11 00:18 (uptime 1:49) | ETS2 |
| 2 | 2026-12-11 21:40 | 2026-12-12 00:23 (uptime 2:41) | ETS2 |
| 3 | same boot as 2 | 2026-12-12 05:13 (uptime 7:29) | run 2, a second ETS2 session and a nightly backup at the same time |

## Steps

1. After the game: `/proc/pagetypeinfo` and
   `cat /sys/kernel/debug/page_owner` as root.
2. `python3 -I tools/trace/page-owner-mixed.py <dump> --top 30`.

The raw dumps (several GB each) are not in this repository.

## Files

| File | Content |
|---|---|
| `page-owner-mixed-<run>-*.txt` | `page-owner-mixed.py` per run: non-movable pages in Movable pageblocks by origin and by minute since boot |
| `pagetypeinfo-<run>-*.txt` | `/proc/pagetypeinfo` at the dump |

## Result

| Run | NVIDIA sysmem in Movable blocks | Blocks touched | Pages per block | All origins | Mixed / all Movable blocks (zone Normal) |
|---|---|---|---|---|---|
| 1 | 988 MiB | 12,472 | about 20 | 1348 MiB | 12,438 / 13,550 |
| 2 | 147 MiB | 8,453 | about 4.5 | 430 MiB | 8,825 / 13,594 |
| 3 | 270 MiB | 11,226 | about 6 | 697 MiB | 11,671 / 13,252 |

- In every run NVIDIA sysmem is the origin that touches the most
  Movable blocks. The amount varies by a factor of almost 7 with how
  much the game spilled out of VRAM, the number of blocks much less:
  even 147 MiB are enough to mix 8,453 blocks, 62 % of the Movable
  blocks of zone Normal.
- Processes: run 1 dxvk-cs, eurotrucks2.exe and a 280 MiB burst from
  Chrome in one minute; run 2 eurotrucks2.exe, dxvk-submit and the Steam
  client's web helper; run 3 mostly dxvk-cs (173 MiB, 163 MiB of it in
  one minute).
- In the boot of runs 2 and 3, `/proc/driver/nvidia/vram_pressure`
  showed only 9 failed video memory allocations (489 MiB) since boot,
  read on the morning of 2026-12-12; the last failure was at 00:01,
  during run 2. This suggests that the user space driver placed most of
  this sysmem there itself, without a failed VRAM allocation in RM.
- Other origins touch far fewer blocks. In run 3, which includes the
  backup: btrfs 2,057, slab 1,854, bcache 519 blocks.

## Open questions

- The large-page question from
  `evidence/2026-12-09-ets2-sysmem-pagesize/` is still open
  (`tools/trace/nv-sysmem-pageattr.bt` not run yet).
