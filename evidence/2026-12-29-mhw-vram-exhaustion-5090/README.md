# ctxBufPoolReserve swapchain failure under VRAM exhaustion on Blackwell/RTX 5090 (2026-12-29)

A datapoint for the VRAM-pressure / allocation-stall work. On a Blackwell
(RTX 5090) desktop, a background VRAM consumer pushed the card to ~98.6% and a
game's channel/TSG creation began failing inside RM's context-buffer pool
(`ctxBufPoolReserve` -> `rmMemPoolReserve` -> `pmaAllocatePages`) with
`NV_ERR_NO_MEMORY`. The game degraded to a black window (swapchain recreation
failed) but did **not** crash, and the VA-space-collision bug family (PR #1542)
was entirely absent -- a VAshim `LD_PRELOAD` shim kept VA-space clean throughout.
This is VRAM exhaustion, cleanly isolated from the VA-remap bug.

## Setup

- System: RTX 5090 (GB202, 32 GB / 32,607 MiB), ASUS PRIME B550-PLUS, 30 GB RAM,
  zram + swapfile. Ubuntu 26.04.1 LTS (resolute). Hostname and user paths redacted.
- Driver: 620.73.04 open kernel module, patched with NVIDIA PR #1542 only
  (`mapping_list.c`, the `bDevMemoryTableNodeInserted` gate). **No ogkm series
  applied**, so `/proc/driver/nvidia/vram_pressure` and `fix_hits` do not exist
  on this build -- every figure below comes from the kernel log and a VAshim
  shim, not from series counters. Module:
  `/lib/modules/7.0.0-56-generic/updates/nvidia-patched/nvidia.ko`, built 2026-12-28.
- Kernel: 7.0.0-56-generic. Uptime at capture: not recorded.
- Workload: Monster Hunter Wilds (Steam app 2246340), Proton Experimental
  (11.0-20261221-x86_64), game library on NTFS. Launch options included a VAshim
  `LD_PRELOAD` shim (`NDX12_VASHIM_LOG` set), `VKD3D_CONFIG=breadcrumbs`,
  `VKD3D_DISABLE_EXTENSIONS=VK_KHR_present_wait`, and `PROTON_LOG=1`; other
  VKD3D/Proton options were unrelated to this failure mode. Background: a
  VRAM-consuming process holding ~28 GB of the 32 GB card.

## Steps

1. Start the background VRAM process; confirm ~28 GB VRAM occupancy.
2. Launch the game via Steam with the options above.
3. Capture `journalctl -k`, the VAshim log, and the Proton log during play.
4. Observe: a kernel `ctxBufPoolReserve` OOM storm; the game degrades to a black
   window. No crash, no device-lost, no Xid.
5. A/B: stop the background process, relaunch. The game is playable -- zero
   swapchain failures and zero kernel OOM after the run starts.

## Files

| File | Content |
|---|---|
| `kernel-oom-excerpt.log` | Scrubbed excerpt (first 100 NVRM lines) of the OOM storm, showing the full assert chain. Full storm: 24,099 NVRM lines, 18:51:59-19:01:26. |
| `counts.txt` | Verified per-signal counts (re-grepped from the source log, not transcribed). |
| `vashim-oom-run.log` | VAshim shim stats, OOM run (pid 466232): `maps_failed 0`, `fixes 4`, `unmaps_not_found 486`. |
| `vashim-clean-run.log` | VAshim shim stats, clean run (pid 485033): `maps_failed 0`, `fixes 0`, `unmaps_not_found 0`. |

Not captured: `nvidia-smi` 1 s CSVs (would need a fresh run; the example
stock-vs-reconcile package has them). Point observation during the OOM run:
32,163 / 32,607 MiB used (98.6%).

## Result

**Measured** (kernel log + shim + Proton log):

- 1,363 failed `ctxBufPoolReserve` calls, each returning `NV_ERR_NO_MEMORY`
  (0x51) from `pmaAllocatePages(...) @ pool_alloc.c:270`, propagating through
  `rmMemPoolReserve(...) @ ctx_buf_pool.c:300` and
  `ctxBufPoolReserve(...) @ kernel_channel_group_api.c:588`, each followed by
  `ctxBufPoolReserve: Failed to reserve memory. trimming all pools` (1,363x).
- Trigger: `AllocWithSecInfo(..., KEPLER_CHANNEL_GROUP_A, ...) @ kernel_channel.c:404`
  (1,362x) -- channel/TSG construction, not a one-off allocation.
- Storm window 18:51:59-19:01:26; 6,814 `NO_MEMORY` lines, 6,641 `GspRmAlloc`,
  4,001 `kchangrpapiConstruct`.
- **VA-collision family absent:** `Xid` 0, `intermapRegisterDmaMapping` 0,
  `can't update VA space` 0, `DEVICE_LOST` 0.
- VAshim (OOM run): `maps_failed 0`, `fixes 4` (stale-unmap re-maps; each `FIX`
  line shows `driver_unmap_was_at` shifted `+0x8000000` = 128 MiB from `unmap_at`),
  `unmaps_not_found` 486, zero intermap/VA/Xid errors. Clean run: `fixes 0`,
  `unmaps_not_found 0`.
- Userspace: 1,999x `dxgi_vk_swap_chain_recreate_swapchain_in_present_task:
  Failed to create swapchain, vr -3` (vkd3d-proton). The game degrades to a black
  window; it does not crash.
- Clean A/B (background stopped): 0 swapchain failures, 0 kernel OOM after the
  run starts. (The clean-run kernel log still contains the earlier OOM storm
  before 19:11:48; split by timestamp to isolate the clean run.)

**Inferred:**

- The failure is pure VRAM exhaustion in RM's context-buffer pool, triggered by
  channel/TSG creation under memory pressure -- **not** a VA-space bug. VAshim
  kept VA-space clean (`maps_failed 0`, zero intermap) while VRAM was exhausted,
  which decouples the two failure modes.
- Per-request PMA page counts/sizes are **not** recoverable from the kernel log:
  RM asserts emit source expressions, not resolved values. The only hard size
  constant is `PMA_CHUNK_SIZE_64K = 65,536` bytes. That is consistent with the
  64 x 65,536 B (4 MiB) granularity reported on NVIDIA #1652, but per-request
  values would need RM debug logging or the series `vram_pressure` counters.
- The `+0x8000000` (128 MiB) unmap shift in the VAshim `FIX` lines is the
  stale-temporary-VA mechanism (the CP77 finding on ogkm-experimental #1)
  surfacing as a fixed shift; VAshim corrects it, so no collision follows.

## Open questions

- Per-request PMA sizes/page counts: only obtainable via the series counters
  (`vram_pressure`) or RM debug logging. Directly relevant to the #1652 question
  about failing-request sizes and to the context-pool work.
- Would the series' sysmem-fallback / non-fragmented-pool / pageblock-reserve
  patches (620.85.02 #0199-#0207) change this failure mode? `ctxBufPoolReserve`
  OOM is exactly the "allocation requests fail under pressure" territory those
  patches target.
- Is the pool failing because VRAM is genuinely full, or because of fragmentation
  (no contiguous block large enough)? The series counters would distinguish the
  two; this build cannot.