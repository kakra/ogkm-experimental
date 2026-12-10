# Page size of every NVIDIA sysmem allocation during ETS2 (2026-12-09)

Follow-up to `evidence/2026-12-08-ets2-sysmem-pageblocks/`: are the
order-0 sysmem pages requested as 4 KB, or are they retries after failed
64 KB / 2 MB attempts?

## Setup

- System: see `docs/system.md`
- Driver: 620.85.02, series `ogkm/620.85.02` at `44d310d9`, module option
  `NVreg_RegistryDwords="RmRoApiLock=0x27a,RmEnableLargePageSizeSysmemDefault=1"`
- Kernel: 7.3.8 with `page_owner=on`, boot 2026-12-09 01:49:11 CET, so
  `page_owner` minute m is 01:49 + m. The boot also covers a nightly
  backup (minutes 71 to 203).
- Workload: Euro Truck Simulator 2 (Proton, DXVK), 22:58:18 to 23:31:01
  CET (minutes 1269 to 1301), loading until about 23:03

## Steps

1. 22:55:21: `/proc/vmstat` saved as the "before" state.
2. During the whole game session, as root:
   `bpftrace -o nv-sysmem-pagesize.log tools/trace/nv-sysmem-pagesize.bt`,
   stopped with Ctrl+C after the game.
3. 23:31:33: `/proc/vmstat` again. Later `/proc/pagetypeinfo` and a
   `page_owner` dump (written 23:41, newest allocation 23:35), evaluated
   with
   `python3 -I tools/trace/page-owner-mixed.py <dump> --top 25`.

## Files

| File | Content |
|---|---|
| `nv-sysmem-pagesize.log` | Output of `nv-sysmem-pagesize.bt`: calls and pages of `nv_alloc_pages()` by process, contiguity, page size and result. The warnings at the top come from the earlier version of the script without `$d = delete(...)`; the counts are the same |
| `vmstat-delta.txt` | Selected `/proc/vmstat` counters before and after, with delta and MiB |
| `pagetypeinfo-after.txt` | `/proc/pagetypeinfo` after the game |
| `page-owner-mixed-after.txt` | `page-owner-mixed.py` on the dump: non-movable pages in Movable pageblocks by origin and minute since boot (whole boot, including the backup) |

## Result

`nv-sysmem-pagesize.log`: 381 calls of `nv_alloc_pages()` with
1,215,078 pages (4,746 MiB). Every call had a page size of 4096 and
succeeded. There was no 64 KB or 2 MB attempt and no failure.

| Process | Calls (noncontig + contig) | Pages |
|---|---|---|
| eurotrucks2.exe | 237 + 66 | 849,899 + 330 |
| dxvk-cs | 30 | 346,240 |
| dxvk-submit | 14 | 14,656 |
| dxvk-shader-n | 2 | 2,048 |
| plasmashell | 1 | 1,024 |
| explorer.exe | 20 + 8 | 838 + 40 |
| xalia.exe | 3 | 3 |

So with `RmEnableLargePageSizeSysmemDefault=1` set, RM did not even try
a large page size for these allocations: the order-0 pages are not a
fallback.

`page-owner-mixed-after.txt`, minutes 1269 to 1301: 17,403 NVIDIA sysmem
pages ended up in Movable pageblocks, 6,124 in minute 1269 and 11,060 in
minute 1273 (loading), from dxvk-cs and eurotrucks2.exe. Over the whole
boot, NVIDIA sysmem is 31,373 pages (123 MiB) spread over 10,065 blocks,
about 3 pages per block; fossilize_replay contributes 11,010 of them.

`pagetypeinfo-after.txt`: 12,487 of 13,777 Movable pageblocks of zone
Normal are mixed. Normal has no free block of order 8 or higher, and the
Movable free lists hold only 4, 1 and 1 blocks of order 4, 5 and 6.

`vmstat-delta.txt` (36 min): `pgsteal_direct` +3,515,945 pages (13.7 GiB)
against `pgsteal_kswapd` +1,324,266, `allocstall_movable` +46,796,
`compact_stall` +2, `direct_map_level2_splits` +366. No kernel message in
the window (no Xid, NVRM or OOM).

## Open questions

- Whether the user space driver asks for `NVOS32_ATTR_PAGE_SIZE_4KB`
  explicitly, or the large-page default does not apply on this path:
  `tools/trace/nv-sysmem-pageattr.bt` reads the requested attribute from
  the allocation ioctls. Not run yet.
- The script skips non-contiguous calls with page size 0; it is not
  known whether there were any.
