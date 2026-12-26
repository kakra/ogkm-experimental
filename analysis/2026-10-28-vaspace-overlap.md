# "can't update VA space": stale VA in the user space driver

- **Status:** cause found in the closed user space driver, nothing to fix in
  the kernel modules
- **Evidence:** `evidence/2026-10-28-gotg-vaspace-overlap/`,
  `evidence/2026-11-01-gotg-vaspace-vram-pressure/` (VRAM full vs. not), earlier
  kernel logs in `evidence/2026-10-26-gotg-explicit-pagesize/`; Cyberpunk 2077
  on an RTX 3090 with stock modules and an RM recovery attempt (contributed):
  `evidence/2026-12-05-cp77-va-space-3090-stock-vs-rm-reconcile/`; its
  public source and a later request-level trace: [issue #1][issue-1] of this
  repository; Star Wars Jedi: Survivor with and without vashim:
  `evidence/2026-12-25-swjs-vashim/`

## Symptom

During D3D12 games (Guardians of the Galaxy via vkd3d-proton) the kernel log
shows blocks like:

```
NVRM: nvCheckFailedNoLog: Check failed: 0 == (pMapNode->gpuMask & gpuMask) @ gpu_vaspace.c:4502
NVRM: nvCheckOkFailedNoLog: Check failed: Invalid argument to call [NV_ERR_INVALID_ARGUMENT] (0x0000001F) returned from _gvaspaceMappingInsert(pGVAS, pGpu, pVASBlock, vaLo, vaHi, flags) @ gpu_vaspace.c:2035
NVRM: nvCheckFailedNoLog: Check failed: NV_OK == status @ virt_mem_allocator_gm107.c:2585
NVRM: dmaAllocMapping_GM107: can't update VA space for mapping @vaddr=0x28720000
```

29 blocks in a 32 h boot, 14 in a 24 minute session and 65 in 3 h after
upstream PR [#1483][pr-1483] was added to the series, 6 in about 1 h on
2026-10-28. No process name is logged.

## Code path

`NV_ESC_RM_MAP_MEMORY_DMA` → `virtmemMapTo_IMPL()` → `dmaAllocMap()` →
`dmaAllocMapping_GM107()`. For a map into an existing virtual object
(`NV50_MEMORY_VIRTUAL`, no new VA allocation) RM only checks for overlaps in
`dmaUpdateVASpace_GF100()` → `gvaspaceMap_IMPL()` →
`_gvaspaceMappingInsert()`: `btreeSearch(vaLo)` finds a mapping node of the
same GPU that covers `vaLo`, and the insert fails. RM then returns
`NV_ERR_INVALID_ARGUMENT` to the client; nothing is changed. With a freshly
allocated VA range an overlap cannot happen, because the mapping tree belongs
to the VA block.

In the sessions with these errors there were no unmap failures in RM
(`gpu_vaspace.c:4586/4594`) and no `intermapRegisterDmaMapping` failures, so
the mapping tree and the client mapping list agreed. The bookkeeping bug that
PR [#1483][pr-1483] fixes (partial unmaps) is not involved.

## Tracing

The RM functions in `nv-kernel.o` cannot be probed (built without fentry:
"trace_kprobe: Could not probe notrace function gvaspaceMap_IMPL"), and
`nvidia_unlocked_ioctl` is not in kallsyms. `tools/trace/nv-vaspace-ioctl.bt`
hooks the ioctl syscall tracepoints instead and logs every map/unmap ioctl
with its handles, VA, length, flags and status;
`tools/trace/nv-vaspace-analyze.py` replays the log per client.

## Cause

The failing calls come from gotg.exe, on the game threads
`DeferedReleaseThread` and `ZRenderManager`, i.e. from the NVIDIA user space
driver below vkd3d-proton. It moves a backing allocation `M` into a virtual
object `A` through a temporary virtual object `T`:

```
map    T <- M  flags 0x208          T at its own VA
unmap  A at VA(A)
unmap  T at VA(T)
map    A <- M  flags 0x0            A at VA(A)
unmap  T at <a VA that is not T's>  -> NV_ERR_OBJECT_NOT_FOUND
```

The next operation on `A` unmaps `A` at the VA that `T` had during the move.
That unmap fails with `NV_ERR_OBJECT_NOT_FOUND`, `A` keeps its mapping, and
the following map into `A` (same memory, flags `0x40000208`:
`ENABLE_FORCE_COMPRESSED_MAP`, `PAGE_KIND_VIRTUAL`, big pages) collides with it
at `gpu_vaspace.c:4502`. Both failures in the trace follow this pattern; one
of them comes 2.7 s after the move, so it is stale state in the driver and
not a race between the two threads. The exact sequences are in the evidence
README.

RM behaves correctly in every step. The kernel modules cannot fix this; it
is a bug in the closed user space driver (presumably `libnvidia-glcore` /
the Vulkan driver; not identified for Guardians of the Galaxy, measured for
Cyberpunk 2077, see below).

## Effect

Not verified: after the failure `A` stays mapped to the right memory, but
with the kind of the plain map instead of the requested forced-compressed
one. No crash in the traced sessions.

The failures need VRAM to be full (measured 2026-11-01, same boot and
driver): a 29 minute session without VRAM pressure had 564 moves and no
failed unmap or map. In an 87 minute session the first failed unmap came
1.2 s after RM started to place allocations in system memory
(`sysmemConstruct_IMPL ... retrying with page size 0x1000`), after 56
minutes without any failure. The 11 "can't update VA space" blocks followed
20 to 27 minutes later, during a burst of moves and frees (3052 frees and 461
failed unmaps in 5 minutes), each with the same sequence as above. The user
saw stutter from the first NVRM message on and higher GPU load afterwards;
that part is reported, not measured.

open-gpu-kernel-modules issue [#1282][issue-1282] reports the same "can't
update VA space" errors together with Xid 109 hangs in Cyberpunk 2077
(`analysis/2026-10-26-xid109-cyberpunk.md`); whether those come from the same
sequence is unknown.

## Why RM has to refuse the map

Andrew Kapica ([GoblinFlash][goblinflash]) reproduced the failures in
Cyberpunk 2077 on an RTX 3090 with the stock 620.73.04 open modules: 63
refusals at `gpu_vaspace.c:4088` in 61 minutes, with video memory filled by a
CUDA ballast, and no Xid. He then tested an RM change that, on an exact-range
collision, drops the existing node in the VA space mapping tree (clearing its
PTEs) and retries the insert
(`evidence/2026-12-05-cp77-va-space-3090-stock-vs-rm-reconcile/`).

On the first collision the retry succeeded, but `intermapRegisterDmaMapping()`
then refused the new mapping, because the same 16 MiB range was still
registered in the `VirtualMemory` object's DMA mapping list. The error path of
`virtmemMapTo_IMPL()` unmapped the new mapping, which left the range without
valid PTEs, and half a second later the game's `GameThread` faulted (Xid 13 on
14 SMs, device removed).

Measured: the old mapping was registered at both levels, so the mapping tree
and the client mapping list agreed, as stated above. Inferred: the refusal at
4088 is the internal check that the comment at `intermapRegisterDmaMapping()`
says "will fail safely", and it is what keeps the old, still valid PTEs in
place. A recovery in RM would have to destroy a mapping the client never
unmapped. This confirms that there is nothing safe to fix in the kernel
modules. Which user space call leaves the old mapping registered in
Cyberpunk 2077 was traced later (next section).

## Follow-up: request-level trace of Cyberpunk 2077 (2026-12-05)

Andrew Kapica traced the map, unmap and free ioctls of Cyberpunk 2077 with
their returned status on the same system (RTX 3090, stock 620.73.04 open
modules without this series, Proton Experimental, built-in benchmark under a
CUDA VRAM ballast), with a bpftrace script on the ioctl syscall tracepoints
like `tools/trace/nv-vaspace-ioctl.bt`, and replayed the records offline. The
results are published in [issue #1][issue-1]; the trace data is not in this
repository.

Measured:

- Every kernel log chain is printed inside an `NV_ESC_RM_MAP_MEMORY_DMA`
  ioctl from a game thread (`redDispatcherN`), with the stack
  `_gvaspaceMappingInsert` ← `gvaspaceMap` ← `dmaUpdateVASpace_GF100` ←
  `dmaAllocMapping_GM107` ← `dmaAllocMap` ← `virtmemMapTo` ←
  `rmclientInterMap`.
- 88 of 88 collisions in the first traced session and 179 of 179 in a
  later control session follow the sequence found in Guardians of the
  Galaxy: the thread first unmaps the real VA object at a stale VA, the VA
  where the same memory handle was mapped in a temporary VA object
  before. RM answers `NV_ERR_OBJECT_NOT_FOUND` (0x57), the real mapping
  stays, and the same thread's remap of the same memory into the same
  object (flags `0x40000208`, all 88 in the first session) fails with
  `NV_ERR_INVALID_ARGUMENT`. The occupant's VA equals the logged `@vaddr`
  for every collision.
- RM returned the real VA for the final map of each move (88 of 88), so the
  stale VA comes from user space. The same remap after a successful unmap
  was accepted 253 times in the first session.
- Stale unmaps are more frequent than collisions: 10804 unmaps failed with
  0x57 in the first session, 1523 of them left a live mapping, 88 led to a
  visible collision.
- All map and unmap requests of the game came from `libnvidia-glcore`
  through its `ioctl()` PLT/GOT entry (call-site tracing in a later
  session).

Workaround test, measured: an LD_PRELOAD library in the game process
watches the process's own map, unmap and free results. When an unmap of a
VA object fails with 0x57 while exactly one mapping of that object is
tracked at another VA, and the same thread's next map into the object is
of the same memory, offset and length, it sends the unmap at the tracked
real VA before the map. In three sessions (55 benchmark runs) it made
370 of 370 such corrections, each confirmed by an independent trace, with
0 collisions and 0 Xid; a session without it at matched VRAM pressure had
179 collisions. Average FPS was lower in the sessions with it, but the
sessions were not alternated and one used extra diagnostics, so the effect
on performance is not isolated. The library and its trace tools are in
`tools/vashim/` (MIT, by Andrew Kapica), built and tested there without a
GPU.

Reviewed in the source, not measured: the library holds no lock across the
ioctl and writes no log line per call (only on a correction and every 8192
tracked calls), so its own cost is not expected to explain the lower FPS. The
FPS fell in session order (35.6 without the library, then 31.6 with it, then
26.1 with the diagnostic build), with the same GPU utilisation and clock in
all three. Alternating sessions would be needed to isolate the effect.

Inferred, not measured: the stale VA is a mixed-up VA record in the user
space driver's mapping lifecycle; its internal mechanism is not visible
from the ioctls. The library is a workaround in the game process, not a
fix: it does not make the corrective unmap and the following map atomic
across threads, and its safety beyond the observed pattern is not
established. It also shows why RM cannot fix this itself: the old mapping
is still registered for the client, and the refusal at
`gpu_vaspace.c:4088` is the fail-safe that keeps its PTEs valid (see the
previous section, where dropping it led to Xid 13 and device removal).
Limits: one GPU in a VM with passthrough, one game, the benchmark only.

## Next steps

- Reported to NVIDIA on 2026-10-28 in the [615 release feedback thread][forum-615]
  (the bug is in the closed user space driver, not in the open kernel
  modules).
- Checked 2026-11-01: the errors only appear with VRAM full.
- 2026-12-05: Cyberpunk 2077 shows the same refusals on a second system
  (RTX 3090, stock modules); an RM recovery attempt faults the GPU (see
  above).
- 2026-12-05: the ioctl trace of Cyberpunk 2077 shows the same sequence as
  Guardians of the Galaxy in every collision (see above).
- 2026-12-05: the LD_PRELOAD workaround is in `tools/vashim/`.
- 2026-12-25: Star Wars Jedi: Survivor shows the same refusals on the test
  system (32 in three sessions); with vashim (LD_PRELOAD and the Vulkan layer)
  none in eight sessions, 63 corrections, all accepted
  (`evidence/2026-12-25-swjs-vashim/`). The game's Xid 13/31 faults also
  happened with vashim and are a separate problem.
- Open: whether intercepting the ioctl of `libnvidia-glcore` from a chain
  loader instead of LD_PRELOAD works; not tested.
- Open: the FPS effect of the workaround, with alternating sessions.
- Open: whether the higher GPU load after the errors comes from system memory
  placement or from the moves themselves.

[pr-1483]: https://github.com/NVIDIA/open-gpu-kernel-modules/pull/1483
[issue-1282]: https://github.com/NVIDIA/open-gpu-kernel-modules/issues/1282
[goblinflash]: https://github.com/GoblinFlash/Native-DX12-Linux
[issue-1]: https://github.com/kakra/ogkm-experimental/issues/1
[forum-615]: https://forums.developer.nvidia.com/t/615-release-feedback-discussion/382815/231
