# Cyberpunk 2077 "can't update VA space" on an RTX 3090, stock vs. an RM recovery attempt (2026-12-05)

Contributed by Andrew Kapica ([GoblinFlash/Native-DX12-Linux][goblinflash]),
"Bober" in the [NVIDIA forum thread][forum-dx12]. Captured on his system, not
on the one in `docs/system.md`. His own write-up is kept unchanged in
[`README-original.md`](README-original.md); this file summarizes it in the
layout of `evidence/TEMPLATE.md`. Public source: [issue #1][issue-1] of this
repository, with the archive attached there; a later comment in the same
issue adds a request-level trace of the collisions (see
[`analysis/2026-10-28-vaspace-overlap.md`](../../analysis/2026-10-28-vaspace-overlap.md)).

## Setup

- System: RTX 3090 (GA102, 24 GiB) by PCI passthrough in a rented cloud VM,
  Ryzen 9 3900X (23 vCPUs), 49 GiB RAM, Ubuntu 22.04.5, KDE Plasma on X11.
- Driver: 620.73.04. User space from the `.run`; open kernel modules built
  from the upstream tag 620.73.04 (`a4b95f6a`) **without this series**, so
  there are no `vram_pressure` or `fix_hits` counters.
- Kernel: 6.8.0-149-generic.
- Workload: Cyberpunk 2077 2.5 (the build of
  [2026-11-27](../2026-11-27-cp77-va-space-reproduced/)), Proton Experimental
  `experimental-11.0-20261203b`, the built-in benchmark run back to back.
  1920x1080, DLAA, ray tracing on, path tracing off, identical settings in
  both sessions.
- Video memory pressure: a helper process held 17408 MiB through the CUDA
  driver API from before the game start to the end of each session. The card
  peaked at 24145 of 24576 MiB.

## Steps

1. Session A (23:45:55Z to 00:47:04Z): stock modules, 13 benchmark runs.
2. Session B (00:50:40Z to 01:00:31Z): the same, with `nvidia.ko` built with
   an experimental GVAS-only recovery: when `_gvaspaceMappingInsert()` fails
   and an existing node covers exactly the same `[vaLo, vaHi]`, it calls
   `gvaspaceUnmap()` on that range and retries the insert once. The change
   moves `gpu_vaspace.c:4088` to `:4136` in the log of B. The contributor
   withdrew it as unsafe; it is not included here.
3. Nothing was traced. The NVIDIA kernel log lines were collected afterwards
   with `journalctl -k`, and `nvidia-smi` was sampled every second.

## Files

| File | Content |
|---|---|
| `README-original.md` | the contributor's README, unchanged |
| `kernel-nvidia-A-stock.log` | all NVRM, nvidia and drm kernel lines of session A |
| `kernel-nvidia-B-reconcile.log` | the same for session B, microsecond timestamps |
| `per-run-A-stock.txt`, `per-run-B-reconcile.txt` | events per benchmark run |
| `nvidia-smi-1s-A-stock.csv`, `nvidia-smi-1s-B-reconcile.csv` | `nvidia-smi` every second: memory used/total, utilization, P-state, graphics clock |
| `cp77-B-stacktrace.txt`, `cp77-B-gpucrash-excerpt.txt` | the game's crash report header and device-removed reason from B |
| `MANIFEST.sha256` | the contributor's checksums; `README.md` there is now `README-original.md`, and git stores the two `cp77-B-*` files with LF instead of CRLF line ends |

The contributor replaced the host name and GPU UUID; `tools/sanitize-log.sh`
found nothing else to replace.

The files come from the archive attached to [issue #1][issue-1],
`2026-12-05-cp77-va-space-3090-stock-vs-rm-reconcile.tar.gz`, SHA-256
`18c6f24cdd075e9a1446a985f42f0c5c363198b7bd4caa406411eb0a58482ad0`, checked
against the contributor's `MANIFEST.sha256`.

The issue text names a reviewed archive
(`2026-12-05-cp77-va-space-3090-stock-vs-rm-reconcile-reviewed.tar.gz`,
SHA-256 `0ff4fce6761f1ea5acda301546a83b8b34836ce358b096767fb1616981adb0b9`)
that was not attached; the files here do not come from it.

## Result

Measured, session A (stock):

- 63 `can't update VA space` failures in 61 minutes with the chain known from
  this series (only the allocator line differs, 2459 in stock):

  ```
  NVRM: nvCheckFailedNoLog: Check failed: status != NV_OK @ gpu_vaspace.c:4088
  NVRM: nvCheckOkFailedNoLog: Check failed: Invalid argument to call [NV_ERR_INVALID_ARGUMENT] (0x0000001F) returned from _gvaspaceMappingInsert(pGVAS, pGpu, pVASBlock, vaLo, vaHi, flags) @ gpu_vaspace.c:1804
  NVRM: nvCheckFailedNoLog: Check failed: NV_OK == status @ virt_mem_allocator_gm107.c:2459
  NVRM: dmaAllocMapping_GM107: can't update VA space for mapping @vaddr=...
  ```

- The first came 16 s into the first run; 2 to 8 per run. 47 distinct VAs,
  some repeated (0x1caa00000 5 times).
- No Xid, no other NVRM message, no game crash in 13 runs.

Measured, session B (recovery attempt), one event:

```
00:53:53.570941 Check failed: status != NV_OK @ gpu_vaspace.c:4136
00:53:53.571089 NDX12: reconciled stale VA mapping @vaddr=0x228560000-0x22955ffff (count=1)
00:53:53.572324 intermapRegisterDmaMapping: Failed to insert new mapping node for range 0x228560000-0x22955FFFF!
00:53:54.094943 Xid 13, name=GameThread, Graphics SM Warp Exception ...: MMU Fault   (14 SMs, 29 lines)
00:54:01.437941 Assertion failed: NV_OK == status @ gpu_vaspace.c:4203, then @ :1894
```

The game reported `Device Removed Reason: 0x887a0005`.

Inferred, not measured:

- The node in the VA space mapping tree was not an orphan. The same 16 MiB
  range was still registered in the `VirtualMemory` object's DMA mapping list,
  so `intermapRegisterDmaMapping()` refused the new mapping one layer up. The
  error path of `virtmemMapTo_IMPL()` (`bDmaMapProgrammed`, `dmaFreeMap()`)
  then unmapped the new mapping and left the range without valid PTEs. The
  teardown asserts at 4203/1894 (stock 4155/1846) are the old mapping's unmap
  no longer finding its node.
- The Xid 13 fault is tied to this range by timing and process only; Xid 13
  carries no fault address. In A the refusals left the old PTEs in place and
  nothing faulted.
- The refusal at `gpu_vaspace.c:4088` is the check that the comment at
  `intermapRegisterDmaMapping()` calls the internal mapping check "that will
  fail safely". A recovery in RM at that level only defeats it. This supports
  [`analysis/2026-10-28-vaspace-overlap.md`](../../analysis/2026-10-28-vaspace-overlap.md):
  RM holds a fully registered mapping, and the user space driver maps over it.

Limits: one event in B, not repeated; a VM with passthrough; the benchmark,
not gameplay.

## Open questions

- Which user space call leaves the old mapping registered in Cyberpunk 2077?
  An ioctl trace through a collision (`tools/trace/nv-vaspace-ioctl.bt`)
  would show whether an unmap of the same object went to a foreign VA, as in
  Guardians of the Galaxy, and whether old and new mapping are the same
  memory. Answered by the contributor's later request-level trace in
  [issue #1][issue-1]: each collision follows an unmap of the same VA
  object at a stale VA (summary in
  [`analysis/2026-10-28-vaspace-overlap.md`](../../analysis/2026-10-28-vaspace-overlap.md)).

[goblinflash]: https://github.com/GoblinFlash/Native-DX12-Linux
[forum-dx12]: https://forums.developer.nvidia.com/t/native-directx-12-on-linux/386938
[issue-1]: https://github.com/kakra/ogkm-experimental/issues/1
