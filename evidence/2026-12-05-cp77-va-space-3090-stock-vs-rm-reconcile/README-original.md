# Cyberpunk 2077 "can't update VA space" on an RTX 3090 (vanilla 620.73.04), and why a GVAS-level recovery in RM is unsafe (2026-12-05)

Two sessions on the same machine, the same settings and the same workload. Session A used the unmodified 620.73.04
open modules. Session B used the same tree with one experimental change in `gpu_vaspace.c`. That change recovered
from the collision by dropping the existing mapping node and retrying. A reproduces your chain line for line. B
shows that the dropped node was still registered at the client level, and the GPU faulted half a second later.

## Setup

- GPU: RTX 3090 (GA102, 24 GiB), PCI passthrough into a rented cloud VM. CPU: Ryzen 9 3900X (23 vCPUs). RAM:
  49 GiB.
- OS: Ubuntu 22.04.5, kernel 6.8.0-149-generic, KDE Plasma on X11 (Xorg 21.1.4), 1920x1080.
- Driver: 620.73.04. The user space comes from the .run. The open kernel modules were built from tag 620.73.04
  (commit a4b95f6a) **without your series**, so the `vram_pressure` and `fix_hits` counters do not exist here.
  Session B differs from A only in `nvidia.ko`: both sets came from one clean tree, and the other four modules
  are byte-identical.
- Game: Cyberpunk 2077 2.5 (`3.0.5813403 P4CL: 13555055`, the same build as in your 2026-11-27 log). Proton
  Experimental `experimental-11.0-20261203b`, started with `steam -applaunch 1091500 --launcher-skip`.
- Graphics: 1920x1080 borderless, DLSS Super Resolution "NVIDIA DLAA" (transformer model), ray tracing on
  (reflections, sun shadows, local shadows, lighting Ultra), path tracing off, textures High, frame generation off.
  These were identical in A and B; the settings file was compared byte for byte before B.
- VRAM pressure: a 24 GiB card does not run short on its own. Without pressure, a calibration run peaked at
  9193 MiB used on the card; about 966 MiB of that was in use before the game, so the game took about 8227 MiB.
  For both sessions, a helper process allocated **17408 MiB** of device memory through the CUDA driver API before
  the game started. The memory was written once and held until the end of the session. `cuMemGetInfo` reported
  5538 MiB (A) and 5857 MiB (B) free right after the allocation. The difference is the NVENC stream mentioned
  below. No refused-allocation counter is available without your series. During the runs the card peaked at
  24145 of 24576 MiB used (`nvidia-smi`).
- Workload: the built-in benchmark (Settings → Graphics → Run Benchmark), run back to back by a script through
  xdotool. Under the ballast it ran at about 6 FPS, 3.3 to 3.5 minutes per run.

## Steps

- **A, stock modules**
  - Period: 2026-12-04 23:45:55Z to 2026-12-05 00:47:04Z.
  - 13 benchmark runs finished. After the first run the script stopped at the results screen, so the game sat in
    the menus with the ballast for about 12 minutes. A second loop then ran from 00:01 to 00:46Z.
  - The script closed the game at the end.
- **B, experiment**
  - Period: 00:50:40Z to 01:00:31Z.
  - Same ballast, settings and loop.
  - The change in `gvaspaceMap`: when `_gvaspaceMappingInsert()` fails, and an existing node covers exactly the
    same `[vaLo, vaHi]`, call `gvaspaceUnmap()` on that range (drop the node, clear its PTEs), then retry the
    insert once. A partial overlap stays an error. Each event logs `reconciled stale VA mapping`.
  - The change adds 48 lines above the check, so `gpu_vaspace.c:4088` appears as `:4136` in B.
  - The patch is not included: it is withdrawn as unsafe. It can be sent on request as a documented negative
    result.
- Nothing was traced during either session. The NVIDIA lines were taken from the kernel log afterwards.
- The VM's NVENC remote-desktop stream ran during the first 6 minutes of A and was off for the rest of A and for
  all of B.

## Files

| File | Content |
|---|---|
| `kernel-nvidia-A-stock.log` | `journalctl -k -o short-iso`, all NVRM, nvidia and drm lines of session A (252 lines = 63 × 4), plus scope markers |
| `kernel-nvidia-B-reconcile.log` | the same for session B with microsecond timestamps (`-o short-iso-precise`) |
| `per-run-A-stock.txt`, `per-run-B-reconcile.txt` | events per benchmark run (from run start to the results file), plus those between runs |
| `nvidia-smi-1s-A-stock.csv`, `nvidia-smi-1s-B-reconcile.csv` | `nvidia-smi` every 1 s: timestamp, memory used/total, utilization, P-state, graphics clock |
| `cp77-B-stacktrace.txt` | the game's crash report header from B (REDEngine `stacktrace.txt`, no frames) |
| `cp77-B-gpucrash-excerpt.txt` | the device-removed reason and the command list in progress, from the game's `gpucrash-*.log` |

Host name, GPU UUID and machine paths are replaced. Nothing else in the lines is changed.

## Result

Measured, session A (stock):

- 63 `can't update VA space` failures, each with your chain. Only the allocator line differs (2459 here, 2481
  with your series):

  ```
  NVRM: nvCheckFailedNoLog: Check failed: status != NV_OK @ gpu_vaspace.c:4088
  NVRM: nvCheckOkFailedNoLog: Check failed: Invalid argument to call [NV_ERR_INVALID_ARGUMENT] (0x0000001F) returned from _gvaspaceMappingInsert(pGVAS, pGpu, pVASBlock, vaLo, vaHi, flags) @ gpu_vaspace.c:1804
  NVRM: nvCheckFailedNoLog: Check failed: NV_OK == status @ virt_mem_allocator_gm107.c:2459
  NVRM: dmaAllocMapping_GM107: can't update VA space for mapping @vaddr=...
  ```

- First at 23:48:49Z, 16 s into the first benchmark run; last at 00:46:18Z. Between 2 and 8 per run (median
  4), and 1 between runs.
- 47 distinct VAs. Some failed repeatedly: 0x1caa00000 5 times; 0x5a200000 and 0x1eeb30000 4 times each.
- No Xid and no other NVRM message type. The game did not crash in 13 runs.

Measured, session B (experiment):

| Time (Z) | Event |
|---|---|
| 00:53:53.570941 | collision, `gpu_vaspace.c:4136` (= 4088 in stock), 41 s into the first run |
| 00:53:53.571089 | the existing node `0x228560000-0x22955ffff` is dropped and its PTEs cleared; the retry insert succeeds |
| 00:53:53.572324 | `intermapRegisterDmaMapping: Failed to insert new mapping node for range 0x228560000-0x22955FFFF!` |
| 00:53:54.094943 onward | 29 Xid lines: Xid 13 `Graphics SM Warp Exception: MMU Fault` on 14 SMs in 6 GPCs, each with its `Graphics Exception: ESR` line, then a channel exception (class c7c0), all from the game's `GameThread` |
| 00:53:54 (game) | `Device Removed Reason: 0x887a0005`, command list `Lighting` in progress |
| 00:53:59, 00:54:01 | `nvidia-modeset: Idling display engine timed out` |
| 00:54:01.4 | `Assertion failed @ gpu_vaspace.c:4203` (the node lookup in `_gvaspaceMappingRemove`) and `@ :1894` (`gvaspaceUnmap`) |

After the fault, `nvidia-smi` still worked and reported P8 and GPU Recovery Action None. The machine went back to
the stock modules without a reboot.

Inferred, not measured:

- The colliding GVAS node was not an orphan.
  - RM also tracks every mapping at the client level, in the `VirtualMemory` object's DMA mapping list
    (`intermapRegisterDmaMapping`). A record covering the same range was still registered there, so the new
    mapping was refused one layer up.
  - `dmaAllocMapping`'s error path then unmapped the new mapping. That left the range with no valid PTEs, while
    the old mapping was still registered.
- Something on the GPU used that range within about 0.5 s and faulted.
  - In stock the old PTEs stay valid. No fault appeared in 63 events.
  - Xid 13 carries no fault address, so tying the fault to this range rests on timing, the same process, and the
    absence of faults in A.
- NVIDIA's comment at `intermapRegisterDmaMapping` explains the order. That check runs after the mapping is
  already made ("the state is already corrupted"), so checks were added "in the internal mapping code that will
  fail safely". The refusal at `gpu_vaspace.c:4088` is that fail-safe check. A recovery at the GVAS level only
  defeats it.
- This supports your conclusion that there is nothing safe to fix in the kernel modules. The closed user-space
  driver maps at a VA for which RM still holds a fully registered mapping, at both levels. Neither session shows
  which user-space step leaves that mapping registered.

Limits: one event in B; B was not repeated; a VM with passthrough, not bare metal; the benchmark, not gameplay;
no series counters.

## Open questions

- Which user-space call leaves the old mapping registered? A run on stock with the map and unmap ioctls and their
  status traced through a collision would answer it (`tools/trace/nv-vaspace-ioctl.bt`). It would show whether an
  unmap for that memory object went to a different VA, and whether the old mapping at the colliding VA belongs to
  the same memory object as the new map.
- Does the game's use of the range after a refused map explain your crash at 01:30:50? In our A the refusals left
  the old PTEs in place, and the game survived 63 of them.
