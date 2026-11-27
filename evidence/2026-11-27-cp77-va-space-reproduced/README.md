# Cyberpunk 2077 still hits "can't update VA space" on the series at c2fd30ec (2026-11-27)

## Setup

- System: see `docs/system.md` (RTX 3080 Ti, 12 GiB video memory).
- Driver: 620.73.04, series `ogkm/620.73.04` at `c2fd30ec` (174 patches),
  module built 2026-11-25 22:19.
- Kernel: 7.3.6-gentoo, booted 2026-11-26 00:03, uptime about 25 hours at
  the game start.
- Workload: Cyberpunk 2077 (Steam app 1091500), Proton Experimental
  `experimental-11.0-20261112`, launch options
  `gamemode %command% --launcher-skip`. In the background: Chrome (its GPU
  process allocated scanout GEM objects on the NVIDIA GPU), Discord, OBS
  Vulkan capture layer loaded.
- Earlier in the same boot: Euro Truck Simulator 2, Hogwarts Legacy and
  Avatar: Frontiers of Pandora (1 h 13 min) ran with every counter in
  `vram_pressure` and `fix_hits` at 0, although the user saw up to about
  11.7 GB of video memory in use. At 00:16 two oversized CUDA allocations
  (free + 512 MiB, both refused) raised `vidmem_alloc_fail` to 4 to check
  that the counter is live; nothing else was logged or counted.

## Steps

1. Started the game at 00:37:14 and played until it crashed at 01:30:50
   (scope ended 01:31:15, 54 minutes of wall clock time).
2. Afterwards read `/proc/driver/nvidia/vram_pressure` and `fix_hits`
   (01:33) and the kernel log of the session. Nothing was traced or sampled
   during the session; no frame times were recorded.

## Files

| File | Content |
|---|---|
| `kernel-nvidia-0037-0132.log` | `journalctl -k -o short-iso`, all NVRM, nvidia and drm lines from 00:37 to 01:32 (625 lines) |
| `vram_pressure-after.txt` | `/proc/driver/nvidia/vram_pressure` after the session (cumulative since module load, includes the 4 CUDA probe failures) |
| `fix_hits-after.txt` | `/proc/driver/nvidia/fix_hits` after the session |
| `cp77-stacktrace.txt` | the game's crash report header (REDEngine `stacktrace.txt`, no frames) |
| `cp77-crashinfo-excerpt.txt` | crash, GPU and version lines of the game's crash info log |

The minidump of the crash was not added (it holds process memory).

## Result

Measured:

- 103 `can't update VA space` failures, each with the chain known from
  earlier sessions:

  ```
  NVRM: nvCheckFailedNoLog: Check failed: status != NV_OK @ gpu_vaspace.c:4088
  NVRM: nvCheckOkFailedNoLog: Check failed: Invalid argument to call [NV_ERR_INVALID_ARGUMENT] (0x0000001F) returned from _gvaspaceMappingInsert(pGVAS, pGpu, pVASBlock, vaLo, vaHi, flags) @ gpu_vaspace.c:1804
  NVRM: nvCheckFailedNoLog: Check failed: NV_OK == status @ virt_mem_allocator_gm107.c:2481
  NVRM: dmaAllocMapping_GM107: can't update VA space for mapping @vaddr=...
  ```

  - First at 00:43:33 (6 minutes into the session), last at 01:28:11.
  - Spread over the session, with peaks of 10 (01:09), 13 (01:15), 8
    (01:21), 9 (01:23) per minute.
  - 59 distinct VAs; some failed repeatedly (0x2b2c0000 7 times,
    0x96620000, 0x63800000 and 0x27fbb0000 4 times each).
- 2 sysmem retries from 64 KiB to 4 KiB pages (01:09:36, 01:09:41).
- Chrome's GPU process (`Chrome_ChildIOT`) failed scanout GEM allocations of
  3342336 bytes from 00:39:23 on; the GEM back-off refused them and logged
  rate limited summaries (87 "Refused ... GEM allocations" lines). No kwin
  GEM failures.
- No Xid, no "Unmap of unregistered DMA mapping range", no "Freeing leftover
  DMA mapping", no `gpuMask` check failures.
- `vram_pressure` after the session (the 4 `vidmem_alloc_fail` of the CUDA
  probe included):

  | Counter | Count | Bytes |
  |---|---|---|
  | `vidmem_alloc_fail` | 15594 | 225952846848 |
  | `sysmem_page_retry` | 2 | 28246016 |
  | `dma_map_fail` | 103 | 1535639552 |
  | `dma_unmap_fail` | 16847 | 0 |
  | `gem_alloc_fail` | 3359 | 11226906624 |
  | `gem_backoff` | 3359 | 11226906624 |
  | `gem_no_compression`, `gem_sysmem_fallback`, `dma_unmap_unregistered` | 0 | 0 |

  `dma_map_fail` and `sysmem_page_retry` match the kernel log one to one.
- `fix_hits`: every counter 0.
- The game crashed at 01:30:50, 2.5 minutes after the last VA failure:
  `EXCEPTION_ACCESS_VIOLATION (0xC0000005)`, "The thread attempted to read
  inaccessible data at 0xFFFFFFFFFFFFFFFF", no stack frames in the report.
  The crash info log records 8875 MB of 12256 MB in use (when that value
  was taken is not known).

Inferred, not measured:

- The VA failures are not fixed by the series. The quiet sessions before
  (the same boot, and earlier boots since 2026-11-19) had no refused video
  memory allocations at all; the failures only come with
  `vidmem_alloc_fail` > 0, as in
  [the session of 2026-11-19](../2026-11-19-cp77-unmap-counters/).
- None of the unmap and leftover fixes took its path (`fix_hits` 0), so the
  occupied VAs still don't come from the cases those patches handle.
- The crash may follow from a failed mapping that the game or vkd3d-proton
  kept using; without stack frames this is a guess.

## Open questions

- What makes the 16847 unmaps fail (nearly three times the 6036 of
  2026-11-19), and whether they leave the VAs that the later maps collide
  with: trace the map and unmap ioctls with their status during a burst
  (`tools/trace/nv-vaspace-ioctl.bt`, `tools/trace/nv-va-trace.bt`).
- Whether the crash is tied to the VA failures: a run with
  `tools/vram-pressure.py record -i 1` and a vkd3d-proton log
  (`VKD3D_DEBUG=warn`) up to the crash.
