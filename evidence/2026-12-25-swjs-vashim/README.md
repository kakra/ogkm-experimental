# Star Wars Jedi: Survivor "can't update VA space" with and without vashim (2026-12-25)

A second game for the stale-VA problem of [issue #1][issue-1] (see
[`analysis/2026-10-28-vaspace-overlap.md`](../../analysis/2026-10-28-vaspace-overlap.md))
and the first test of `tools/vashim/` on the test system and in gameplay.
Eleven game sessions in one boot: three without the shim, eight with it.

## Setup

- System: see [`docs/system.md`](../../docs/system.md).
- Driver: 620.85.02, series `ogkm/620.85.02` at `c548f307` (module built
  2026-12-24, loaded since the boot on 2026-12-25 01:17).
- Kernel: 7.3.10-gentoo; uptime at the sessions 21 h to 27 h (75000 s to
  96000 s, the time stamps below are seconds since boot).
- Workload: Star Wars Jedi: Survivor (Steam), Proton 11.0-100, vkd3d-proton
  (D3D12), DLSS Performance, medium preset, in gameplay (loading into the
  world and walking through the same parts of the map). VRAM was full in all
  sessions (`vidmem_alloc_fail` rose by thousands per session).
- Sessions 1 to 4 with ray tracing and vkd3d's descriptor heap path
  (`VK_EXT_descriptor_heap`); from session 5 on with
  `VKD3D_CONFIG=no_descriptor_heap`, and ray tracing switched off in the game
  during session 5 and left off in all later sessions.

| Session | Start (local) | vashim | Shim log |
|---|---|---|---|
| 1 | 2026-12-25 22:14 | none | – |
| 2 | 22:24 | none (VA trace) | – |
| 3 | 22:44 | none | – |
| 4 | 23:00 | LD_PRELOAD, Andrew Kapica's code as imported | `vashim-2204991.log` |
| 5 | 23:08 | same, `no_descriptor_heap` | `vashim-2209049.log` |
| 6 | 2026-12-26 01:49 | LD_PRELOAD, with the shift rule | `vashim-2254166.log` |
| 7 | 01:58 | LD_PRELOAD, shift rule and per-object gate | `vashim-2259038.log` |
| 8 | 02:37 | Vulkan layer (GOT slots), shift rule and gate | `vashim-2273668.log` |
| 9 | 02:57 | same | `vashim-2280681.log` |
| 10 | 03:09 | same | `vashim-2285647.log` |
| 11 | 03:26 | same | `vashim-2291670.log` |

The builds of sessions 6 to 11 are earlier stands of the commits in
`tools/vashim/`; the review fixes and the merge into one library came after
these sessions.

## Steps

1. Start the game from Steam with `NDX12_VASHIM_LOG` set and the shim as
   `LD_PRELOAD` (sessions 4 to 7) or with `VASHIM_ENABLE=1` and the implicit
   layer installed (sessions 8 to 11).
2. VA traces with `tools/trace/nv-va-trace.bt` in some sessions (not
   included, 30 MB to several hundred MB each; counts for sessions 2, 7 and 8
   below).
3. Kernel log: `journalctl -k -b -o short-monotonic`, lines with
   "can't update VA space" or "NVRM: Xid" between 75000 s and 96500 s.

## Files

| File | Content |
|---|---|
| `kernel-va-xid.txt` | The kernel lines of step 3 (181 lines) |
| `shim-logs/vashim-<pid>.log` | The shim log of the game process of sessions 4 to 11. The other processes of each launch (Steam, explorer, the EA app, `nvngx_update.exe`) logged up to about 1000 maps and no fix; their logs are left out |

Sanitized with `tools/sanitize-log.sh`: host name, and the log directory in
the `START` lines replaced by `<logdir>`.

## Result

Measured, from the kernel log and the shim logs:

| Session | "can't update VA space" | Xid | vashim fixes (failed) | `shift_dropped` | `fixes_skipped_busy` | Minutes logged |
|---|---|---|---|---|---|---|
| 1 | 7 (75399 s) | Xid 13 from 75423 s, Xid 31 at 75426 s | – | – | – | – |
| 2 | 7 (75977 s) | Xid 13 at 76051 s | – | – | – | – |
| 3 | 18 (77168 s to 77841 s) | Xid 13 from 77306 s, Xid 31 at 77307 s | – | – | – | – |
| 4 | 0 | Xid 13 at 78260.8 s, Xid 31 at 78260.98 s | 2 (0) | – | – | 1+ |
| 5 | 0 | 0 | 29 (0) | – | – | 25 |
| 6 | 0 | 0 | 5 (0) | 176 | – | 4 |
| 7 | 0 | 0 | 4 (0) | 117 | 0 | 26 |
| 8 | 0 | 0 | 2 (0) | 26 | 0 | 5 |
| 9 | 0 | 0 | 2 (0) | 62 | 0 | 6 |
| 10 | 0 | 0 | 5 (0) | 46 | 0 | 10 |
| 11 | 0 | 0 | 14 (0) | 281 | 0 | 30 |

"Minutes logged" runs to the last `STATS` line: Wine exits without running
ELF destructors, so no log has an `END` line, also after a regular exit from
the menu.

- Without the shim, 32 refusals in three sessions; with it, none in eight
  sessions (about 110 minutes logged), and 63 corrective unmaps, all with
  `unmap_status 0` and the following map accepted (`map_status 0`).
- The layer patched the `ioctl` and `syscall` slots of
  `libnvidia-glcore.so.620.85.02` at `vkCreateInstance` and those of
  `libcuda.so.1` after it (`GOT_DONE ... patched 2`).
- Session 8 against its VA trace (game process, up to the shim's last
  `STATS`): maps 11150 in the trace vs. 11152 counted by the shim, successful
  unmaps 9754 vs. 9752 + 2 corrective unmaps, unmaps refused with 0x57 3211
  vs. 3216, frees 16845 vs. 16840. The layer sees the RM requests of the game
  process; the small differences are where the trace and the last `STATS`
  line cut off.
- Session 7 against its VA trace: maps 37611 vs. 37615, successful unmaps
  35724 vs. 35729 (incl. 4 corrective unmaps), refused unmaps 14992 vs.
  15003, frees 59103 vs. 59113.
- `dma_unmap_shift_normalized` of the series counted 12 normalizations in
  session 2, all a full-length unmap at base + a sub-64 KiB offset followed
  about 20 µs later by a map of the same object at the base (a rebind to
  other memory). Sessions 6 to 11 dropped such entries with the shift rule
  (`shift_dropped`).

Inferred:

- The shim stops the refusals in this game as in Cyberpunk 2077, with the
  LD_PRELOAD and the layer build alike.
- The Xid 13/31 faults are a separate problem: session 4 had the shim, no
  refusal, and still faulted. The Xid 31 address of session 4 lay in a VA
  range that short-lived VA objects occupied and released, an unmap of the
  game 1.9 ms before the fault. No session without vkd3d's descriptor heap
  path faulted, but ray tracing went off during the first session without
  it, so this is no proof that the heap path is the cause.

Observed by the user, not measured: with ray tracing and the descriptor heap
off the game ran at about 60 FPS; each NVRM kernel line during gameplay
(`sysmemConstruct` page-size retries under VRAM pressure, not VA refusals)
came with a large frame time spike.

## Open questions

- Whether the Xid 13/31 faults come from vkd3d's descriptor heap path, from
  the driver's handling of it, or from VRAM pressure alone: repeat with the
  heap on and ray tracing off, and the reverse.
- Whether the frame time spikes come from the system memory fallback itself;
  a frame time capture next to the kernel log would show it.

[issue-1]: https://github.com/kakra/ogkm-experimental/issues/1
