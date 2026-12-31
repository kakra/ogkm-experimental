# History

What changed in the series per driver release, and why. Newest first. Patch
numbers refer to `patches/<release>/README.md`.

## 620.85.02

Fork branch `ogkm/620.85.02`, 254 patches on the upstream tag `620.85.02`.

### 2027-01-01: maseckt's unmap series, HDR without a modeset, PMA placement and diagnostics (254)

Head `e7e5cf46`. A recut of the series, not a plain append; patch
numbers from 34 on change. It replaces the recut of 2026-12-31 (head
`52b4d1e5`, 239 patches), which was not published; the analysis of that
recut uses its numbering.

- 34 to 46 (maseckt, based on upstream PRs [#1705][pr-1705],
  [#1706][pr-1706], [#1542][pr-1542], [#1653][pr-1653] and
  [#1532][pr-1532]): maseckt's partial unmap series from
  [maseckt/open-gpu-kernel-modules](https://github.com/maseckt/open-gpu-kernel-modules/tree/patched-620.85.02)
  replaces our own fixes for the same problems: the VA bookkeeping of
  partial unmaps, the DevMemoryTable node on a failed insert and the
  full unmaps the Vulkan driver shifts by a sub-big-page offset. It
  aligns partial unmaps to the pages of the mapping, stages the split of
  a DMA mapping before the page tables change, and rolls an explicit
  unmap back as a whole when a later step fails. 45 and 46 are
  maseckt's fixes for the findings of our review of the series. 182
  counts the shifted full unmaps and the unmaps the series refuses or
  rolls back in `fix_hits` (`dma_unmap_shift_normalized`,
  `dma_unmap_align_refused`, `dma_split_refused`,
  `dma_unmap_free_retained`, `gvas_unmap_refused`).
- 57 (own, fixes Tom Englund's uncached pool, 55): pages that failed to
  turn uncached no longer go into the uncached pool, where a later
  allocation would have mapped write-back pages as uncached. Found by a
  host test; the published series has the same problem. 58 (own,
  reported by maseckt): the page pool accounting no longer shifts a
  negative delta left. 59 (maseckt): the pool scans stop before
  teardown. 221 (maseckt): UVM's eviction honors the inclusive end of
  the PMA range.
- 88 and 89, v2 (reported by maseckt): a fail-fast sysmem allocation
  logs at info level only for `NV_ERR_NO_MEMORY`, other errors at error
  level again; an explicit big page request steps down to smaller pages
  only on that error.
- 199 (Tom Englund): the wait for a core channel notifier only gives up
  when GET stops moving, not after 10 s of a slow but working channel
  (pointed out in upstream issue [#1637][issue-1637]). 200 (own, found
  in a review): the whole wait ends after 30 s, so a GET that keeps
  moving without reaching PUT no longer holds the NVKMS lock for ever.
- 208 to 210: freeing a GPU VA block takes every mapping node out, also
  one outside the block or with a failed unmap, instead of looking up
  the same first node again (upstream issue [#1747][issue-1747]). 209 is
  Tom Englund's bound on the retries of a failed unmap, adapted to 208;
  210 counts the frees that give up in `fix_hits`
  (`gvas_free_stray_node`, `gvas_free_orphan_node`,
  `gvas_free_loop_aborted`).
- 218 and 219 (HypoxanthineOvO, upstream PR [#1723][pr-1723]): the GSP
  RPC timeout count is reset on a successful reply, but not when a
  condition wait completes without one. They replace maseckt's versions
  of the same two changes; the code is the same but for a comment.
- 222 (yhorian, with the DPCD revision part of upstream PR
  [#1737][pr-1737]) and 223 (Prazwal Ratti, upstream PR
  [#1739][pr-1739]), both via gulafaran/patches: a re-detected DP sink
  refreshes stale capabilities, and an active display's ELD is rebuilt
  when its EDID changes.
- 224 to 227 (fazzi, Tom Englund, via gulafaran/patches): DP and HDMI
  colorimetry and HDR metadata change without a modeset; BT.2020 flips
  in YUV420 or below 8 bpc are refused; the HDMI infoframe slot that HDR
  reuses is no longer disabled first. Switching HDR in KWin still blanks
  the monitor for about 3 s on a DP display in our test, although the kernel
  log shows no modeset; whether NVKMS or the monitor causes it is open.
  Not taken: fazzi's later change in gulafaran/patches (PR 16 there)
  that uses a modeset again for colorimetry changes and for entering or
  leaving HDR, with a parameter `hdr_modeset=0` to flip HDR on and off.
  It is meant for monitors whose firmware does not take BT.2020 changes
  in a flip. Switching HDR in KWin also changes the colorimetry, which
  then always needs a modeset, so HDR could no longer be switched by a
  flip on the test system, where it switches that way without problems.
- 236 and 237, v2: after a shrink, the pageblock reserve refills
  5 s after allocations ask for it instead of 60 s (60 s without them);
  while free memory outside CMA is below the high watermarks plus the
  missing blocks, a run adds one buddy block and the next run waits
  5 s, but CMA blocks are still taken. In a Star Wars Jedi: Survivor
  session, 53 % of the block allocations came from the reserve, against
  31 % before.
- 240 to 242: diagnostics for failed contiguous video memory
  allocations in `/proc/driver/nvidia/pma_contig_fail` (size, largest
  free run, timing, eviction helper calls, scrubber wait), the reserve's
  shrinks and refills in `vram_pressure`, and the video memory map of
  PMA in procfs (`vidmem_layout`, `vidmem_bitmap`, `vidmem_stats` per
  GPU); see [docs/driver-internals.md](docs/driver-internals.md).
  233: deferred mm accounting is drained on module exit (port of a
  maseckt fix).
- 243 to 249: a failed contiguous allocation no longer waits for the
  scrubber when the wait cannot change the result, and the same request
  failing again is refused from a small negative cache without a scan.
  A free whose frames are marked as being scrubbed but not yet handed to
  the scrubber counts as scrubber work, so that these skips do not refuse
  a request the unpatched driver would serve (`cheap_scrub_pending`;
  found in a review).
  The time of failed allocations is split into lock wait, scans,
  scrubber waits and diagnostics, and `/proc/driver/nvidia/pma_latency`
  has latency histograms of all PMA allocations. A refusal took 2.3 to
  3.0 ms before and 13 µs after, in Star Wars Jedi: Survivor sessions;
  successful allocations still wait for the scrubber, about 250 times
  per session for 4 to 16 ms each. 244 and 250 fix two bugs of the
  unpatched driver that a review of the series found: the largest free
  run in a map word could be counted up to 63 frames too long (only
  diagnostics use it), and the scan from the top could return a
  misaligned run next to localized memory, which only some GPUs have.
- 251 to 253: contiguous allocations of at least 4 MiB are placed from
  the top of video memory (`nv_pma_large_from_top`, on), and the bottom
  96 MiB (`nv_pma_small_reserve_mb`, at most 1/64 of a region, its end
  rounded up to a physical 2 MiB boundary, 96.5 MiB on the test card) is
  kept for allocations up to 64 KiB (`nv_pma_small_max_kb`). Best fit for
  small allocations (252, `nv_pma_small_best_fit`) is off. For a failure
  held above the reserve, the largest free run and `frag_fail` in
  `pma_contig_fail` only count the memory above the reserve. The reserve
  is hard: a held allocation does not fall back into it. In a replay of
  the two sessions, that cost 3 allocations of 29 to 35 MiB per session,
  against 4.1 to 4.7 GiB sent to system memory;
  `reserve_held_would_fit` counts it from now on.
- 254 (maseckt): `vram_pressure` counts the GEM allocations that
  succeed in system memory after video memory was full
  (`gem_sysmem_alloc_ok`).

Applies to the upstream tag, and every changed patch builds on its own
on 7.3.11. The series up to the reserve, with a PMA trace patch on top,
without the review fixes (200, 244, 250, the pending frees in 246 and
247, `reserve_held_would_fit`), the change to `frag_fail` and the
rounding of the reserve's end, ran in three Star Wars Jedi: Survivor
sessions on a 12 GiB card, two of them with the reserve, without an Xid
or a kernel warning: the reserve held at most 68 MiB, nothing overflowed
it, and the largest free run after the game was 2694 MiB against 897 MiB
without the reserve. The number of failed contiguous allocations did not
go down (3167 and 3004 against 3093); they fail because the memory above
the reserve is full. The exported series, with the review fixes, ran
once more in the same game after a reboot: no Xid or kernel warning, no
system-wide stall, the reserve held at most 80 MiB and did not overflow.
The review fixes are host tested; in that run they were not triggered on
purpose (244 and 250 cannot act on this card). HDR switching and
suspend/resume were not tested with this series. The regular short
stutter once video memory is full is open. The measurements are in
[analysis/2027-01-01-pma-placement.md](analysis/2027-01-01-pma-placement.md),
the reasons for the recut and the picks in
[analysis/2026-12-31-620.85.02-recut.md](analysis/2026-12-31-620.85.02-recut.md).

### 2026-12-29: maseckt's unmap, GSP timeout and gr fixes (217)

Head `12667bd7`. Four new patches from
[maseckt/open-gpu-kernel-modules](https://github.com/maseckt/open-gpu-kernel-modules),
after fazzi's follow-ups:

- 203 (maseckt, upstream PR [#1735][pr-1735]): the resource server
  passed the NVOS46 map flags of a mapping to the unmap it issues when
  it tears down inter-mappings automatically or rolls back a failed
  map. RM reads them as NVOS47 unmap flags, where bit 0 (`READ_ONLY` in
  NVOS46) means `DEFER_TLB_INVALIDATION`, so the unmap of a read-only
  mapping left its TLB entries in place. Those unmaps now keep zero
  flags; explicit unmaps keep theirs. The upstream code already marked
  this as a bug.
- 204 (maseckt, based on upstream PR [#1723][pr-1723]): the GSP RPC
  poll reset the timeout count only after its endless loop, which it
  never left that way, so unrelated RPC timeouts added up towards the
  GPU reset threshold, and only the first one got a full report. The
  count is now reset when a reply arrives.
- 205 (maseckt): follow-up to 204; when a condition callback ends the
  wait without a GSP reply, the count is kept.
- 206 (maseckt): when the parameter allocation of the deferred static
  graphics data fails, the recursion guard is cleared and the internal
  client is released, instead of leaving both behind so that a later
  call returned success without collecting the data.

Our LFC review fix, the ISR patch and the sysmem patches move up by four
(207 to 217).

Builds with `tools/check-series.sh --build` on 7.3.11; not tested yet.

### 2026-12-29: fazzi's LFC and cursor follow-ups (213)

Head `961c961c`. Six new patches of
[gulafaran/patches](https://github.com/gulafaran/open-gpu-kernel-modules/tree/patches)
by fazzi (PRs 9 to 11 there), after Tom's other patches (197 to 202):

- 197: the Gigabyte M27Q is powered on before DisplayPort link training
  (a monitor quirk; nothing changes for other displays).
- 198: an EDID override from `drm.edid_firmware` is no longer replaced
  by the display's own EDID when another NVKMS client queries the
  display, which also changed the VRR range of the next modeset.
- 199: a smaller LFC guard for narrow VRR ranges.
- 200: LFC spreads the repeats of a frame until the next frame takes
  effect, not until it is submitted, with a moving average of that
  delay. Before, the last refresh of every frame was longer when flips
  waited for their acquire fence.
- 201: `nvidia_modeset.vrr_lfc_hw_timer` (off by default) lets the
  display hardware time the LFC repeats. It conflicted with Tom's
  2Heads1OR VRR patches, which the series doesn't carry; resolved by
  keeping our code and only taking the reset of the hardware interval.
- 202: a cursor image change no longer refreshes a VRR monitor the
  cursor isn't on.

Our LFC review fix, the ISR patch and the sysmem patches follow
unchanged, renumbered (203 to 213).

Builds with `tools/check-series.sh --build` on 7.3.11; not tested yet.

### 2026-12-25: tell the two cases of kept FRL caps apart (207)

Head `4d60f3cb`. One own patch after Tom's version of the issue 2 fix:

- 130: a display that is off and keeps the caps of the last link
  training logs whether the assessment trained at no rate or at a lower
  one, the latter with both rates, at info level instead of a warning.
  A TV that is switched on while disabled hit this on every power-on
  with the same warning for both cases. A separate commit, so that
  patch 129 stays the same as Tom's.

All later patches move up by one (131 to 207).

Builds with `tools/check-series.sh --build` on 7.3.10; not tested yet.

### 2026-12-24: the FRL resume fix in Tom's version, unmap fixes (206)

Head `c548f307`. Four new patches of
[gulafaran/patches](https://github.com/gulafaran/open-gpu-kernel-modules/tree/patches),
taken as they are, and one own counter.

- 129: our fix for issue 2 (the HDMI FRL rate of a display that is off
  dropped after resume until a hotplug), in the version Tom Englund
  took into his tree. It replaces our bound of the link assessments of
  a display that is off (patch 129 before), which he folded in, and
  also resets that bound when the EDID changes. See
  [the analysis](analysis/2026-12-23-hdmi-frl-resume-lower-rate.md).
- 192 (Yury Zhelezko, part of upstream PR 1705): a partial unmap that
  splits a mapping keeps its L2 invalidate state, so the unmapped parts
  of GPU-cached system memory are invalidated in L2 again.
- 193 (Yury Zhelezko, upstream PR 1706): a full VirtualMemory unmap that
  the Vulkan driver shifted by a sub-big-page offset is moved back to
  the start of the allocation; before, a part stayed mapped and the
  remap failed with "can't update VA space".
- 194: `fix_hits` counts those as `dma_unmap_shift_normalized`, to tell
  them from the stale unmaps of the CP77 and GotG traces.
- 195 (upstream issue 1713): runtime PM no longer takes the console lock
  once the firmware console is gone, which could deadlock against
  fbcon's modeset on suspend.

The LFC review fix, the ISR event broadcast and the sysmem patches
follow, renumbered (196 to 206).

Builds with `tools/check-series.sh --build` on 7.3.10; not tested yet.

### 2026-12-19: Tom's December fixes and fazzi's LFC timing (202)

Head `76b23cc0`. Eighteen patches from
[gulafaran/patches](https://github.com/gulafaran/open-gpu-kernel-modules/tree/patches)
follow the cursor-move vblank tracking (patch 173), taken as they are.
Our LFC review fix (patch 111 before) moves behind them, because it
conflicts with patch 191 and Tom's patches should stay identical. The
ISR event broadcast and the sysmem patches follow, renumbered.

- 174: a flip that only changes a layer property (LUT, HDR metadata,
  CSC, position) no longer keeps the sync objects of an older flip,
  which made the window wait for a released semaphore slot and froze
  the display until the channel idle timeout.
- 175 to 183: small fixes: error returns of the CE fault method buffer
  size and of `nv_drm_grant_sub_ownership()`, the
  `RMLockingLowPriorityAging` registry key took no effect, override
  EDID modes on disconnected connectors were never freed, reserved
  SADs cut the ELD short, teardown after failed LUT allocation or
  resume, and `nv_in_hardirq()` returned false in hard IRQ context
  (TLS, 1 Hz callbacks and ISR delay limits relied on it).
- 184: a wait for a core channel notifier ends after 10 s, so a core
  channel that stopped after resume no longer hangs the PM notifier and
  every DRM user behind it.
- 185 to 191 (fazzi): LFC repeats are timed with a high resolution
  timer and from when a frame took effect rather than from its submit,
  back off on frequent rather than only consecutive collisions, keep at
  least 1 ms hysteresis, and pass the GPU id to the event hook. Module
  parameter `vrr_lfc_lowest_multiplier` (default off) picks the lowest
  multiplier instead of the one nearest the middle of the VRR range.
- 192: the LFC review fix now clears its pending mark when LFC takes the
  completion notifier event of the last submitted flip, and no longer
  hooks the event separately; stale events don't clear it.

The `fixes patch` and `extends our patch` references in `sources.tsv`
were partly stale from older releases; they now follow the `Fixes:`
trailers of the patches.

Builds with `tools/check-series.sh --build` on 7.3.9. Installed and
booted on the test system on 2026-12-20 01:03 and in daily use since
(about 28 hours by 2026-12-21): no Xid, no nvkms errors and no stuck
core channel in the kernel log; the only NVRM messages are four "can't
update VA space" events of the known pattern (see
`analysis/2026-10-28-vaspace-overlap.md`). `fix_hits` counted only
`hwmon_read_retry` (57). Suspend and resume and LFC on the
TV are not tested yet.

### 2026-12-17: review fixes in the CMA reserve and the arena (184)

Head `1603c3fd`. Three findings of a review, folded into the patches they
belong to; the series still has 184 patches.

- 181: a CMA block whose pages are still referenced elsewhere when it is
  freed is no longer lost to the CMA area for good: it waits with the
  driver's references, and a work item retries the release every 30 s.
  None was lost on the [test system](docs/system.md) so far (no "not
  released" in the log), so this is for systems where a pin outlives
  the allocation.
- 182: the reserve target was limited to half of the CMA area, but the
  blocks it had handed out were not counted, and the driver could hold
  all of it (on the test system about 318 MiB of 1 GiB at the time).
  The CMA blocks the driver holds are now limited to half of the area,
  so that devices using dma-direct (`iommu=pt`) still find coherent
  buffers there. New header fields `cma_held_pages` and
  `cma_pending_pages` in `/proc/driver/nvidia/sysmem`.
- 184: the arena allocates a block's bitmap and its xarray node with
  `GFP_NOWAIT`, as the pageblock itself, instead of `GFP_KERNEL`.

Builds with `tools/check-series.sh --build` on 7.3.9. Installed and
booted on the test system on 2026-12-17: the new header fields show, and
no CMA block was deferred or lost; not yet run through a game.

### 2026-12-15: order-0 sysmem from whole pageblocks, reserve and arena (184)

Head `066a65be`. Patches 1 to 175 are unchanged; nine own patches follow
the ISR event broadcast. They address the mixing of NVIDIA sysmem pages
into Movable pageblocks measured in
[analysis/2026-12-08-sysmem-pageblock-mixing.md](analysis/2026-12-08-sysmem-pageblock-mixing.md):
order-0 sysmem now comes from whole pageblocks the driver takes or
holds, so its unmovable pages stay together and their pageblocks become
free again as a whole. Details, counters and the `sysmem` file are in
[docs/driver-internals.md](docs/driver-internals.md), the module
parameters and `cma=` in [docs/tuning.md](docs/tuning.md).

- 176: an order-0 allocation of a pageblock or more first takes free
  pageblocks (no direct reclaim or compaction) and splits them; the rest
  falls back to single pages. Counters `sysmem_block`,
  `sysmem_block_fallback`.
- 177: the caching type of such pageblocks is set with one range call
  per run, so uncached and write-combined allocations no longer split
  the 2 MiB pages of the direct map for good (before:
  `direct_map_level2_splits` 11806, no collapses, after a game session).
- 178: new `/proc/driver/nvidia/sysmem`, a gauge of the sysmem the
  driver holds by caching type and of its page pools; later patches add
  the reserve and the arena to its header.
- 179: page pools without demand for 60 s give pages back to the buddy
  allocator over time, the pages alone in their pageblock first; before,
  they only shrank under memory pressure. Counter `page_pool_trim`.
- 180: a reserve of free pageblock pairs, refilled by a worker that may
  reclaim and compact outside the allocating thread, serves patch 176
  when the buddy allocator has no free pageblock. Module parameter
  `sysmem_block_reserve_mb` (default 128, 0 disables); counter
  `sysmem_block_reserve`.
- 181: with `CONFIG_CMA`, `CONFIG_DMA_CMA` and a default CMA area
  (`cma=`), the worker also takes blocks from CMA when compaction fails.
  Counter `sysmem_block_cma`.
- 182: with a CMA area, the reserve target grows during allocation
  bursts, up to half of the CMA area, and shrinks again when idle.
- 183: rests of one to two pageblocks take one pageblock of a reserve
  pair; a rest without a pair counts as `sysmem_block_tail`.
- 184: order-0 allocations below a pageblock, and the rest of larger
  ones, come from an arena of whole pageblocks held by the driver;
  empty blocks go back when idle or under memory pressure. Module
  parameter `sysmem_arena_mb` (default 256, 0 disables); counters
  `sysmem_arena`, `sysmem_arena_block`, `sysmem_arena_fallback`.

The patches do not target frame rate or the allocation path itself
(patches 42 and 43 cover that path, 72 to 77 failures and fail-fast);
they aim at compaction and transparent huge pages for the rest of the
system. The scope and the complementary kernel patches are in
[docs/driver-internals.md](docs/driver-internals.md).

The CMA blocks of the reserve and the arena are not charged to a memory
cgroup (a module cannot charge pages it already holds); their size is
capped by `sysmem_arena_mb` and half of the CMA area instead. Reserve
and arena run on single-node systems only.

All five modules build against Linux 7.3.8, also after each single
patch. First reading on the RTX 3080 Ti (a build of the same code),
4 minutes after boot with `cma=1G` and the default parameters: the
arena held 86 MiB of pageblocks, 76 MiB of them uncached, with 80 MiB
handed out; `sysmem_block` had taken 1.07 GiB in 226 allocations, and
neither `sysmem_block_fallback` nor `sysmem_arena_fallback` had
counted.

Test results: Elite Dangerous for 46 minutes after 28 hours of uptime
that included a nightly backup, with almost no free pageblocks at game
start (3 free order-9 blocks in zone Normal). 87 large allocations
(2.78 GiB) were served from whole pageblocks, 2.54 GiB of them from the
reserve and 2.44 GiB of those from CMA; 31 allocations (1.59 GiB) fell
back to single pages after the reserve ran empty. The arena served 247
small allocations (41 MiB) and 213 (65 MiB) fell back. After the run,
driver sysmem occupied 97 MiB in 7555 mixed Movable pageblocks, compared
with 165 MiB in a run without the arena; the largest remaining mixer was
btrfs metadata from the backup (295 MiB). The GPU process of Chrome
allocates sysmem in 16-32 MiB chunks, so its mixed pages come from
fallback under fragmentation rather than from small allocations. A
larger `cma=` area or base reserve would cover more of such a start;
this was not tested.

### 2026-12-08: NVIDIA sysmem pages in Movable pageblocks measured (175)

Head `44d310d9`, no patch changed.
[analysis/2026-12-08-sysmem-pageblock-mixing.md](analysis/2026-12-08-sysmem-pageblock-mixing.md)
measures with `page_owner` where the unmovable pages in Movable pageblocks
come from: after 45 minutes of ETS2, 846 MiB of NVIDIA sysmem in 12,251
blocks, all order 0. Every sysmem allocation of a second session used
4 KB pages although `RmEnableLargePageSizeSysmemDefault=1` was set. The
analysis lists options for bundling these pages; none is implemented.
Three later runs (2026-12-10 to 2026-12-12) show that even 147 MiB of it
mix 62 % of the Movable blocks, which makes an arena for 4 KB sysmem
pages the most promising option. New tools: `tools/trace/page-owner-mixed.py`,
`tools/trace/nv-sysmem-pagesize.bt`, `tools/trace/nv-sysmem-pageattr.bt`.

### 2026-12-08: CVE-2026-65152 checked against the series (175)

Head `44d310d9`, no patch changed. The read-only memory hardening that
620.73.04 added without a comment is CVE-2026-65152 (NVIDIA security
bulletin 5950). [analysis/2026-12-08-cve-2026-65152.md](analysis/2026-12-08-cve-2026-65152.md)
describes the checks and the patches near them; no patch of the series
weakens, bypasses or reroutes them.

### 2026-12-05: hwmon reads served from a snapshot until the next GSP poll (175)

Head `44d310d9`. Patches 1 to 169 are unchanged; the new own patch 170
follows the hwmon patches and the fix-hit counters, the later ones move up
by one.

- 170: every hwmon or sysfs sensor read copied the whole RUSD page, so a
  monitor reading ten files per sample made ten copies, and each could
  land in GSP's write of the page (`hwmon_read_retry` in `fix_hits`: 114
  hits in 39 h with gpuwatch at 4 Hz, often several at once). Reads of
  polled sensors are now served from the latest snapshot until the
  sensor's next poll is due: its RUSD timestamp plus the poll interval
  RM set for GSP (250 ms on GeForce by default, shorter while a RUSD
  client asks for it), which `rm_hwmon_read()` now passes on. The offset
  between GSP's timestamps and `ktime_get_ns()` is estimated from the
  reads; the cache is never older than one interval and not used for
  VRAM usage.

All five modules build against Linux 7.3.7. Installed on the RTX 3080 Ti
since 2026-12-11 (Linux 7.3.8): `hwmon_read_retry` counted 25 hits in
13.6 h of uptime with gpuwatch running at 4 Hz, against 114 in 39 h
before (2.9/h down to 1.8/h). Not checked: gpuwatch samples about as often
as GSP polls (250 ms), so most of its reads may still copy the page, which
would leave the remaining hits.

### 2026-12-03: sync file NULL check, vblank tracking for cursor moves (174)

Head `fe70dfce`. Patches 1 to 171 are unchanged; both new ones come from
[gulafaran/patches](https://github.com/gulafaran/open-gpu-kernel-modules/tree/patches)
and are placed before the ISR event broadcast, which stays the top patch
(174).

- 172: `nv_drm_create_sync_file()` checks `sync_file_create()` for NULL
  instead of `IS_ERR()`. With a full system file table, which an
  unprivileged process can arrange, the next ioctl that turns a fence
  into a file descriptor dereferenced NULL. `nvkms_syncpt_op()` no
  longer leaks the reserved descriptor on that failure (upstream PR
  [#1606][pr-1606]).
- 173: on a fixed-refresh CRTC, a commit that only moves the cursor
  takes a vblank reference around its immediately sent event. Before,
  with `nvidia_drm.vblank=1` the vblank interrupt went off once primary
  flips stopped, and every later cursor move event carried the count and
  timestamp of the last vblank before that (adapted from upstream PR
  [#1617][pr-1617]).

All five modules build against Linux 7.3.7. Built, not tested yet.

### 2026-12-03: no direct compaction for high-order `os_alloc_mem()` (172)

Head `f821d5e3`. Patch 77 (own) now drops `__GFP_DIRECT_RECLAIM` for the
kmalloc attempt above `PAGE_SIZE` instead of only adding
`__GFP_NORETRY`, which still ran one round of direct compaction. Measured
on [the test system](docs/system.md) with bpftrace: MangoHud's NVML
thread went into direct compaction for order-2 blocks 338 times in a
24 minute ETS2 session, through the control call parameter copy-in
(`rmapiParamsAcquire()` → `os_alloc_mem()`). Now the allocation takes a
free block or falls back to vmalloc right away; kswapd and kcompactd are
still woken. All five modules build against Linux 7.3.7 (`tools/check-series.sh --build`). Built, not tested yet.

### 2026-12-02: move to 620.85.02 (172)

Head `0b5d718a`. The changes in the kernel modules are described in
[analysis/2026-12-02-620.85.02-upstream-changes.md](analysis/2026-12-02-620.85.02-upstream-changes.md):
three fixes of the series upstream, runtime PM without the PCI sysfs
config file, larger and non-contiguous GSP-RM log buffers, DP tunneling
and MST message fixes, a dynamic UVM migration threshold for coherent
systems, and nothing in the VA space, mapping, allocation or VRR paths.

Dropped, as 620.85.02 carries the fix itself (numbers of the 174-patch
series):

- 52: the semaphore surface callback record is freed when the waiter is
  already signalled (upstream PR [#1368][pr-1368]).
- 92: `nvHsAllocDevice()` runs before the LUT surfaces are allocated, so
  they get a GPU mapping for DIFR prefetch (Andy Ritger).
- 94: the PMA region is not walked for filtered INFO logs (upstream PR
  [#1428][pr-1428]).

Changed in the rebase:

- 133 (limit the DMA address array writes to the total page count, Tom
  Englund): upstream turned `nv_load_dma_map_scatterlist()` into an
  `NV_STATUS` function, still without a bound on the total page count.
  The bound stays; the function now logs the covered and the expected
  page count and fails with `NV_ERR_INVALID_STATE` when the table covers
  fewer pages. Taken from Tom's rebase of his branch.
- 21 (let kernel clients release references during GPU removal): context
  only.

Added from [gulafaran/patches](https://github.com/gulafaran/open-gpu-kernel-modules/tree/patches):

- 171: a system suspend or resume no longer takes the console lock for a
  GPU whose firmware console is gone. With `nvkms_pm_lock` held for
  writing, that was a lock order inversion against the fbdev emulation,
  which calls into NVKMS with the console lock held; a resume hung while
  fbcon took over the console. From veldenb. Placed before the ISR event
  broadcast, which stays the top patch (172).

Not added: Tom Englund's five 2Heads1OR VRR patches. 2Heads1OR is only
used for DSC modes whose pixel clock exceeds the maximum of one head; not
checked whether a display of the test system runs such a mode.

The series applies cleanly to 620.85.02 (`tools/check-series.sh`). All
five modules build against Linux 7.3.6 on [the test system](docs/system.md). Built, not tested.

## 620.73.04

Fork branch `ogkm/620.73.04`, 174 patches on the upstream tag `620.73.04`.

### 2026-11-26: MSA timing ignore restored after link training, ISR event broadcast (174)

Head `c2fd30ec`. Patches 1 to 172 are unchanged; both new ones come from
[gulafaran/patches](https://github.com/gulafaran/open-gpu-kernel-modules/tree/patches).

- 173: `MSA_TIMING_PAR_IGNORE_EN` is restored after every successful SST
  link training (upstream PR [#1595][pr-1595], JeremyMoeglich). Link
  training rewrites DPCD `DOWNSPREAD_CTRL` and clears the bit; a retrain
  outside a modeset, such as the one after a sink wakes from a low power
  state or after a link loss, left a DisplayPort sink in fixed-timing mode
  while the head scanned out with VRR. The request is forgotten when the
  link is powered down or the SST device is lost, so a later sink on the
  same connector doesn't get the bit before Adaptive-Sync is enabled for
  it.
- 174: the non-stall ISR no longer notifies every event on the engine's
  list. Dataless OS events, one per Vulkan timeline semaphore, share one
  broadcast per engine list that `nvidia_poll()` waits on, and semaphore
  surfaces share one dispatcher event that only visits bindings with
  listeners. Hard-IRQ time per interrupt grew with the number of live
  events before. It is the top patch, so it can be dropped on its own.

Neither patch has a `fix_hits` counter (172). 174 changes how events are
delivered and has no path that the unpatched driver got wrong. A counter
for 173 would have to tell a retrain outside a modeset from the normal
one, and it would run in `nvidia-modeset`, which cannot call
`os_fix_hit_event()` of `nvidia` (not exported).

Built against Linux 7.3.6 and booted on the RTX 3080 Ti of
[the test system](docs/system.md): no Xid, assert or flip timeout in the
kernel log after boot, all `fix_hits` counters 0, hwmon values plausible.
Not tested under load yet.

Under load, a Cyberpunk 2077 session on 2026-11-27
([evidence](evidence/2026-11-27-cp77-va-space-reproduced/)) still had 103
failed VA space maps next to 15594 refused video memory allocations, with
every `fix_hits` counter at 0; the game crashed 2.5 minutes after the
last failure. So the series does not fix the VA space failures (inferred,
not measured).

### 2026-11-24: Tom Englund's fixes, hwmon, VRR ELV release, fix hit counters (172)

Head `b36df213`. Patches 1 to 160 are unchanged; the new ones are
appended. 161 to 171 come from
[gulafaran/patches](https://github.com/gulafaran/open-gpu-kernel-modules/tree/patches).

- 161: `memdescDestroy` no longer recurses over the parent chain, which
  could overflow the kernel stack.
- 162: a failed semsurf waiter registration no longer drops another
  waiter's node.
- 163: the out-of-band Xid RPC is not sent from atomic context or from
  inside another RPC's poll loop (problem found by upstream PR
  [#1578][pr-1578], different fix).
- 164: freeing a NISO surface clears that surface's state instead of
  always the notifier's.
- 165: a failed KAPI device allocation only undoes the steps that were
  done (problem found by upstream PR [#1557][pr-1557], different fix).
- 166 and 167: the ISR bottom half of an inaccessible GPU releases the
  GPU lock, and a GPU that survived a failed non-fatal AER recovery is
  kept.
- 168 to 170: a hwmon device `nvidia` with temperature, power, clocks,
  GPU and memory utilization and VRAM usage; reads that hit a GSP write
  of the sensor page are retried.
- 171: one-shot VRR heads release ELV once per interlocked update instead
  of once per channel, against judder from extra refreshes (upstream PR
  [#1574][pr-1574], Jakub Okoński).
- 172 (own, diagnostic, like 152 and 158): `/proc/driver/nvidia/fix_hits`
  counts how often 155, 156, 157, 162, 163, 166, 167 and 170 take the
  path that the unpatched driver got wrong, so it can be told which fixes
  still do anything on a workload.

Tested on the RTX 3080 Ti of [the test system](docs/system.md) with
Linux 7.3.5 for about 1.5 hours: desktop and Euro Truck Simulator 2
(DXVK) with VRR on, almost all VRAM in use and a video on a second
display. No Xid, no assert, no flip timeout in the kernel log; the hwmon
values are plausible. Whether 171 reduces judder was not assessed. This
test ran at `28ec9f93`; 172 was only built when it was added.

### 2026-11-20: SST EDID regkey default dropped, MST I2C abort (160)

Head `f1ec5d55`. The numbers are one higher than in the section below
from patch 25 on, and two higher from patch 105 on.

- 26: the default that 25 (enable the DisplayPort SST EDID recovery fix,
  Tom Englund) sets for `DP_ENABLE_SST_EDID_RECOVERY_FIX` is removed
  again (fixes 25). 620.70.06 removed the regkey from the DP library and
  always takes the fixed path, so the default is never read;
  `nvdp-evo-interface.cpp` is the same as in 620.73.04 again. Found in
  [the review of the series](analysis/2026-11-19-series-review.md).
- 107: the 5 s poll loop of an MST I2C transfer through the opt-in DDC
  adapters of 106 now stops for a pending signal or the freezer and
  cancels the request (fixes 106). From a check of an external review,
  see [analysis/2026-11-20-external-review-check.md](analysis/2026-11-20-external-review-check.md).
- The commit messages of eleven own patches use the same `Co-Authored-By:`
  trailer as the others; no code change.

Built against Linux 7.3.5, not tested: 26 removes code that is not
reached, and the test system has no MST hardware for 107. The installed
driver stays at cee76fcb.

### 2026-11-19: review fixes and RT vblank threads (158)

Head `cee76fcb`. Patch numbers in this section are those of the new
series; the section below uses the numbers at 380b6ba1, which are lower by
up to seven from patch 4 on.

A read-only review of the series at 380b6ba1 found defects in other
authors' patches; they are described in
[analysis/2026-11-19-series-review.md](analysis/2026-11-19-series-review.md).
Fixes, each directly after the patch it fixes:

- 4: flip events that the 50 ms fallback sends without their vblank are
  logged (fixes 3).
- 66: the content type is passed only for connectors that have the
  property (fixes 65).
- 112: LFC asks RM whether a flip is pending only until the flip's
  completion notifier event arrives, instead of an RM control per repeat
  under `nvkms_lock` (fixes 111).
- 116: the submit time and raster frame of a flip are written only while
  it is still queued (fixes 3 and 115).
- 125: failed FRL link training is forgotten when a modeset doesn't use
  FRL (fixes 124).
- 131: at most three link assessments of a display that is off while its
  FRL caps are restored (fixes 130).
- 151: the GEM allocation back-off ends when a GEM object is freed,
  compares the layout, and logs once per window how many allocations it
  refused (fixes 119 and 120; after 150, whose counters it uses).
- 155: DMA mappings left on a destroyed VirtualMemory are unmapped and
  freed, including the kernel and BAR1 P2P mappings of kernel and P2P
  mappings (fixes 32 and 152).
- 156 (diagnostic, like 150): unmaps of unregistered DMA mapping ranges
  are counted as `dma_unmap_unregistered`; server fragments that a
  partial unmap leaves entirely in released pages are expected and not
  counted.
- 157: the code comment of 152 no longer quotes an assertion that does
  not exist in this release (fixes 152). The description of 152 (145) in
  the section below quotes the same assertion.

The commit message of 119 now says that the back-off masks the symptom on
purpose.

From Tom Englund's branch `patches`, rebased onto 620.73.04:

- 55 (fix color pipeline state handling) and 129 (keep the plane ILUT in
  sync with the CRTC DEGAMMA_LUT): his versions replace the adaptations
  of the rebase below.
- 153 (veldenb): an unmap whose start lies in a mapping page already
  released by an earlier partial unmap unmaps the remainder of the DMA
  mapping it still covers. Replaces a fix of the review for the same
  case.
- 154 (veldenb): an unmap no longer unmaps another resource's DMA mapping
  that was placed in such a released page.

Own:

- 158: the `nvidia-modeset/kthread_q` thread and the nvidia-drm vblank
  worker, which deliver vblank callbacks, run at the lowest `SCHED_FIFO`
  priority, like the compositor threads that wait for them. Before, one
  flip event was sent after 50 ms without a vblank callback during a
  parallel build.

`Fixes:` trailers that named commits of an earlier state of the series or
of Tom Englund's older branches now name the commits of this series.

Built against Linux 7.3.5, installed and booted on 2026-11-19. Four
minutes after boot the kernel log had no Xid, no NVRM error and no
message of the new paths, all `/proc/driver/nvidia/vram_pressure`
counters were 0, and both vblank threads ran as `SCHED_FIFO` priority 1.
A Cyberpunk 2077 session on an intermediate state with 153 to 156
([evidence](evidence/2026-11-19-cp77-unmap-counters/)) had 116 failed VA
space maps with `dma_unmap_unregistered` at 0 and no leftover freed. The
fixes are not tested against the failures they address.

### 2026-11-18: move to 620.73.04 (145)

NVIDIA released 620.73.04 with the release notes "Minor bug fixes and
improvements". The changes in the kernel modules are described in
[analysis/2026-11-18-620.73.04-upstream-changes.md](analysis/2026-11-18-620.73.04-upstream-changes.md):
read-only memory hardening in RM, color pipeline, ILUT and TMO fixes in
nvidia-drm, the HDCP topology blob moved from the connector state to the
connector, the NVKMS PM lock around direct RM calls from KAPI, and
nothing in the VA space, mapping or allocation paths.

All 144 patches of 620.70.06 were carried over; none landed upstream
completely. Changed in the rebase:

- 51 (HDCP topology uevent): uses the connector's HDCP topology blob,
  which 620.73.04 moved out of the connector state.
- 52 (Broadcast RGB), 63 (underscan): context only, same move.
- 54 (fix color pipeline state handling, Tom Englund): the part that
  marked degamma and TMO changed only when there was something to clear
  is upstream now in a different form and was dropped. The FMT_CTM blob
  reference fix and the rejection of a color pipeline together with the
  CRTC DEGAMMA_LUT or CTM remain.
- 94 (free nv_drm_device with the last DRM device reference), 141
  (display events off the NVKMS event thread): context only.
- 124 (keep the plane ILUT in sync with the CRTC DEGAMMA_LUT, ElXreno,
  upstream PR [#1506][pr-1506]): 620.73.04 sends the ILUT whenever it was
  rebuilt, which covers a removed or replaced CRTC DEGAMMA_LUT. The patch
  keeps only the rebuild when a plane moves onto another CRTC.

Added from Tom Englund's branch `patches`:

- 145: an unmap of a DMA mapping range that is no longer registered is a
  no-op instead of failing with `NV_ERR_INVALID_OBJECT_HANDLE`. The failed
  unmap left a server-side inter-mapping node behind, and a later mapping
  at the same offset failed with "Duplicate inter mapping detected" and
  `0 == (pMapNode->gpuMask & gpuMask)`. Related to upstream issues
  [#1364][issue-1364] and [#1453][issue-1453] and to upstream PR
  [#1483][pr-1483]. From veldenb.

Not added: the two ACPI `_DDC` patches from the same branch (upstream PRs
[#1545][pr-1545] and [#1546][pr-1546]). They only affect systems with an
internal panel described by ACPI, which the test system does not have.

Built against Linux 7.3.5 on the test system, installed and booted on
2026-11-19 at 01:36. The kernel log of that boot has no Xid, no "can't
update VA space", no "Duplicate inter mapping", no "Unmap of unregistered
DMA mapping range" and no driver warning or oops; all
`/proc/driver/nvidia/vram_pressure` counters were 0 five minutes after
boot. Built and booted, not tested against the problems it fixes.

## 620.70.06

Fork branch `ogkm/620.70.06`, 144 patches on the upstream tag `620.70.06`.

### 2026-11-15: video memory pressure counters (144)

- 144 (own, diagnostic, not meant for upstream): RM and nvidia-drm count
  the paths that only run when video memory is short, with bytes and the
  time of the last event, in `/proc/driver/nvidia/vram_pressure`: failed
  video memory allocations, sysmem retries with smaller pages, failed
  `NV_ESC_RM_MAP_MEMORY_DMA`/`UNMAP` calls (the "can't update VA space"
  case), and the GEM fallbacks without compression, to sysmem, failures
  and back-off refusals. `tools/vram-pressure.py` samples them (PSI-like
  10/60/300 s averages, CSV recording, burst report). Motivation: Elite
  Dangerous with a mod ran at 91 to 98 % of its DXGI budget with up to
  4.4 GB spilled to sysmem, and the stutter at scene changes was only
  visible with an nv-va-trace.bt round. nvidia-drm.ko now also links
  against nvidia.ko directly. Built against 7.3.4, installed and booted
  on 2026-11-15. In the first Elite Dangerous session `dma_map_fail`
  counted 11 failures, matching the 11 "can't update VA space" lines in
  the kernel log; `vidmem_alloc_fail` reached 610 and `gem_backoff` 102
  within 10 minutes at 11.4 of 12 GB video memory in use.

### 2026-11-13: three patches from Tom Englund's branch (141 to 143)

Added from Tom Englund's branch `patches`:

- 141: nvidia-drm handles display change, content protection, HDCP
  topology and MST connect events in a work item instead of on the NVKMS
  event thread. A topology event during a blocking atomic commit could
  deadlock the commit against its own flip event until the 3 s timeout,
  followed by the WARN in `__nv_drm_handle_flip_event()`. The work reads
  the HDCP topology through a new `NVKMS_IOCTL_GET_HDCP_TOPOLOGY` without
  DRM locks. From VeilSilence.
- 142: upstream PR [#1539][pr-1539], the UVM channel notifier arrays are
  zeroed after allocation. With `NVreg_InitializeSystemMemoryAllocations=0`
  a stale error notifier could latch a UVM fatal error (Xid 154) on the
  first push.
- 143: upstream PR [#1542][pr-1542], a failed DMA mapping list insert no
  longer unlinks a VirtualMemory that still has mappings from
  `DevMemoryTable`. Before, the later unlink could oops in `btreeUnlink()`
  (upstream issue [#1540][issue-1540]) or leave a cycle that hung all
  clients under the RM API lock. Also frees the new mapping node when
  the `DevMemoryTable` insert itself fails.

The series applies cleanly to 620.70.06 (`tools/check-series.sh`). Built
against 7.3.4 (`tools/gentoo-patch.sh` of this revision), installed and
booted on 2026-11-14 01:27. In the first 5 minutes after the boot: no
Xid, VA space, FRL link training, dmem or flip event messages in the
kernel log, no "Failed to insert new mapping node". VRR and EDIDs are
unchanged from 140. None of the three fixes has a visible effect on this
system yet; built and booted, not tested against the problems they fix.

### 2026-11-12: seven patches from Tom Englund's branch (134 to 140)

Added from Tom Englund's branch `patches`:

- 134: nvkms no longer waits for the post-flip IMP update while holding
  `nvkms_lock`. With an IMP change that wait took 10 to 15 ms and stalled
  the flips of all clients.
- 135: nvkms only enables VRR on Adaptive-Sync displays for modes within
  the EDID VRR maximum, ignores invalid HDMI 2.1 VRRmin/VRRmax values, and
  a new HDMI sink without VRR no longer keeps the VRR caps of the previous
  one.
- 136: nvkms doesn't reprogram an unchanged cursor image on flips.
- 137: nvidia-drm puts pitch-layout GEM memory that isn't used for
  scanout in system memory, so other devices that need its pages (an iGPU,
  USB displays) can import it.
- 138: the dmem cgroup region name is passed as an argument instead of as
  the format string, and the uncharge no longer reads the pool after the
  references held by the charge are dropped.
- 139: a TGPU or PPMD limit that the SBIOS doesn't provide with
  PSHARESTATUS no longer triggers the "PshareStatus" assertion on every
  SBIOS status change.
- 140: nvidia-drm publishes the full EDID, including HF-EEODB extension
  blocks.

The series applies cleanly to 620.70.06 (`tools/check-series.sh`). Built
against 7.3.4 (`tools/gentoo-patch.sh` of this revision), installed and
booted on 2026-11-12 01:07. In the first 20 minutes after the boot: no
Xid, VA space, FRL link training or dmem messages in the kernel log. VRR
is still offered on both DisplayPort monitors and the TV; the 2560x2880
HDMI monitor doesn't offer it, as before. All four EDIDs are 256 bytes
and none of the sinks uses HF-EEODB, so 140 has no visible effect on this
system.

### 2026-11-05: the series moves to 620.70.06

Tom Englund's branch `patches`, rebased onto 620.70.06, with the same
patches left out as for 615.78.08. `patches/615.78.08/` and
`ogkm/615.78.08` stay as they are.

Dropped, as 620.70.06 carries the fix itself:

- nvidia: correct Linux rwsem conditional acquisition status (upstream
  PR [#1424][pr-1424]).
- nvidia: unmap exported dma-buf sg tables with the original entry count.

Changed:

- 22: the HDMI FRL DSC hblankMin patch only fixes the lane count now.
  620.70.06 computes the numerator from the 64-bit `pixelClockHz`, so the
  32-bit overflow it also fixed on 615.78.08 is gone.
- 99: head detaches are processed while unplugged or while detection is
  in progress, all of upstream PR [#1406][pr-1406]. 620.70.06 doesn't
  have the half 615.78.08 had already taken.
- 70 to 73: upstream now uses `NVOS32_ATTR2` bit 28 for
  `SKIP_IOMMU_MAPPING`, so the series' `NVOS32_ATTR2_FAIL_FAST` flag moved
  to the free bit 24.

Added:

- 131: nvkms fetches the DRM primary plane's source rectangle with the
  window's `SET_POINT_IN` instead of panning the head viewport, so a
  cropped, offset or scaled primary plane shows the right content
  (upstream issue [#1510][issue-1510]).
- 132: under VRR, tearing flips are reported at the scanout they show up
  in, not at the last vblank interrupt.
- 133: the MemoryMapper worker refcount is `PORT_ATOMIC`, so clang builds
  with C11 atomics (fixes 77, [gulafaran PR #2][gulafaran-pr-2] by
  VeilSilence).

The series applies cleanly to 620.70.06 (`tools/check-series.sh`). Built
against 6.18.60, installed and loaded since the boot of 2026-11-05 19:03.

## 615.78.08

Fork branch `ogkm/615.78.08`, 132 patches on the upstream tag `615.78.08`.

### 2026-11-02: two hardening fixes from a code review (patches 43, 98)

- 43 (fixes 42): the uncached pool checked its limit before adding the
  pages, so frees running at the same time could exceed
  `uncached_pool_max_mb` together. Not reachable in this series, as all
  such frees run from the single deferred free work item (41). The room is
  now reserved in the pool counter first and given back on failure.
- 98 (fixes 97): the chunked I2C-over-AUX fallback restarted its defer
  limit with every 16-byte AUX transaction, so a sink that defers every
  transaction of a long message could hold the API and GPU locks for
  hundreds of milliseconds. A budget of 64 delays per message now caps
  that. The fallback only runs for i2c-dev clients (ddcutil, DDC/CI
  brightness in Plasma) after the I2C transfer control failed.

Both built (object files only) against 6.18 kernel headers, not tested.

### 2026-11-01: the series only carries what matters on the test system

33 patches are left out, because they have no effect on the test system
(`docs/system.md`: desktop, no laptop, no vGPU, no PRIME rendering, no MST,
all displays on the dGPU, OBS encoding on the iGPU). The series keeps
everything for stability, stalls and latency, gaming, KWin, OBS (dma-buf
exports of the dGPU), and CUDA. Hibernation and suspend patches stay, to
test both again. Why: code paths that can't be exercised here would sit
under our own patches untested, and could make them run on other systems
under conditions never seen here. Left out, numbers of the 163-patch series:

- laptop, ACPI and power source: 19, 32, 91, 94, 121, 147 to 155;
- builds for other kernels and compilers: 97, 98, 99, 110, 118;
- hardware or setups not present: 96 (confidential computing), 101 (16K
  pages), 107 (Turing RTD3), 112 and 116 (DP modes wider than 5120 with
  DSC), 113 and 161 (Grace EGM and ATS), 120 (Apple Thunderbolt), 122
  (Blackwell), 158 and 163 (GPU-to-GPU peer mappings), 162 (vGPU hosts),
  88 (vfio on the HDA function), 67 (MST PATH).

The opt-in MST DDC adapters (123, off by default) stay, as the raster
position patch depends on them. The rest applied without conflicts. Built
against 6.18.59, installed and booted on 2026-11-01 08:00: clean boot, no
NVRM messages, no warnings from the nvidia modules. The 146- and
163-patch series were never booted.

The boot of the 129-patch series before it ran 23 h (2026-10-31 08:35 to
2026-11-01 07:59): no NVRM messages at all, 26 failed scanout GEM
allocations of Chrome, spectacle and obsidian (5 more messages suppressed)
and 10 compression retries or sysmem fallbacks of Chrome.

### 2026-11-01: Tom Englund's set of 2026-11-01 (patches 147 to 163)

- 147 to 155: ACPI: power source tracking across all `_PSR` objects and
  GPUs, a dynamic power reference NVPCF events never took, and bounds
  checks on ACPI packages (`_PR3`, battery information, NULL elements,
  `_DDC`, Optimus caps). Mostly laptops.
- 156 to 160: dma-buf and peer mappings: imported buffers of 4 GiB or more
  were truncated, an imported sg table could write past the DMA address
  array, a peer mapping ending at the last page of a BAR was rejected, a
  second GPU got the first GPU's IOVAs of an imported buffer, and static
  importers got page-less exports.
- 161 to 163: ATS support on kernels without SVA, the coherent page
  fallback for multi-page allocations (vGPU hosts), and a double destroy
  of a peer BAR memdesc.

Built against 6.18.59, not installed yet.

### 2026-10-31: Tom Englund's set of 2026-10-31 (patches 127 to 146)

Tom now carries our three GEM allocation patches too, with the same code;
the series keeps our original commits (his copies only add a second
Co-Authored-By line) at his position, 133 to 135. Eleven new patches from
him; left out is the hwmon read retry, which needs the hwmon patches the
series doesn't carry.

- 127, 128: reject overlay planes with a source offset and cropped or
  scaled cursor planes, which were shown wrong before.
- 129: low framerate compensation for VRR.
- 130, 131: fired NVKMS timers were never freed; with vblank callbacks
  active one leaked every 10 s.
- 132: vblank counts and VRR flip times from the raster position register.
- 136: Tom's extension of our back-off (135): it starts over at the
  shortest delay when the last one ended more than 10 s ago, and
  `nvidia_drm.gem_alloc_backoff=0` turns it off. A separate commit, not
  folded into ours, as it extends rather than fixes it.
- 137 to 140: HDMI FRL: a divide by zero (oops) on modes not in the EDID
  that need DSC, bpp limits lost when raising the link rate, a trained
  rate replaced by the EDID rate, and failed link training reported to
  the compositor instead of a silent black screen, with 200 ms between
  retries (the TV, finding 5 of `analysis/2026-10-26-lock-stalls.md`).
- 141 to 143: failed atomic commits: their queued flips no longer stall
  later commits (-EBUSY until a 3 s timeout), their display semaphores
  return to the pool (after 256 failed commits with in-fences every such
  commit failed with -EAGAIN until the driver was reloaded), and later CRTC
  states don't keep an old flip's semaphore.
- 144: the plane ILUT follows the CRTC DEGAMMA_LUT (upstream PR
  [#1506][pr-1506]).
- 145: a display that wakes up but isn't ready for link training keeps its
  HDMI FRL modes (reported in upstream PR [#1505][pr-1505]).
- 146: a sync FD wait during system suspend is retried after resume instead
  of dropped (stalled Plasma taskbar after S3).

Built against 6.18.59, not installed yet.

### 2026-10-30: VRR flip events (patches 125, 126)

Two more patches from Tom's set, before our GEM allocation patches, which
are now 127 to 129 (the numbers in the entries below are the old ones).

- 125: with VRR, flip events carried vblank timestamps that were too early
  by the time the raster waited in the front porch (about 11 ms at 60 fps
  on a 240 Hz panel). Flips are now reported at the kick time plus the rest
  of the blanking interval; `nvidia_drm.vrr_flip_timestamps=0` restores the
  old behaviour at runtime.
- 126: moving the cursor only unstalls the VRR head it is on, not every
  VRR head (found by code reading).

Built against 6.18.59 and installed on 2026-10-30 (all 129 patches, booted
2026-10-31). A session of Elite Dangerous on 2026-10-31 with tools running
next to it: smooth, no hangs or crashes. The kernel log of the whole boot
(about 5 h) has no NVRM messages at all, only seven failed scanout GEM
allocations while VRAM was full: obsidian (48 and 33 MB, 09:35) and
spectacle (30 and 33 MB, five attempts at 11:16:08 to 11:16:16). Their
spacing (0.13 s, 2 s, 5.6 s) and the absence of "callbacks suppressed" fit a
working back-off (patch 129); a smaller request after a larger failed one is
let through by design. The screenshots spectacle took at that time all
worked, presumably with other buffers. The GotG test with a video tab in
Chrome, the case with thousands of retries, is left open for now: the
back-off is not yet confirmed against it.

Euro Truck Simulator 2 on 2026-10-31 from 14:00, same boot: recurring
stutters, cause unknown. The nvidia modules logged nothing from 11:16 to
17:17. From 17:17 to 17:33 Chrome failed 19 scanout allocations (64, 32
and 15 MB) in bursts about a minute apart, with 5 suppressed messages in
total and sysmem fallbacks for the smaller ones; the stutters recurred
during the whole session, not only then. Pressure stall information over the
whole boot (9 h): memory almost none (13 s), IO 2 % some (702 s), so
reclaim and compaction are unlikely; IO bursts from the game are not
excluded, as PSI was not recorded over time.

### 2026-10-30: Tom Englund's set of 2026-10-30 (patches 100 to 124)

25 new patches from `gulafaran/patches`, most of them open upstream pull
requests by other authors (see `patches/615.78.08/README.md`). Left out:
"nvidia-uvm: reserve the least busy channel of a pool" (channel half of
upstream PR [#1375][pr-1375]) together with Tom's revert of it. Tom's
audit found it correct but costly: rotating on ties puts consecutive
pushes on different channels even on an idle pool, so most dependencies
become cross-channel semaphore acquires, block trackers need heap
allocations and `uvm_tracker_add_push()` can fail with `NV_ERR_NO_MEMORY`;
the pull request shows no measured benefit. The TLB batch half of the same
pull request (patch 117) is kept.

Relevant here: static BAR1 updates of noncontiguous allocations coalesced
(upstream PR [#1500][pr-1500], with 16 GiB Resizable BAR), no assert or
reference leak on a failed BAR1 mapping, HDMI DSC max slices at 400 MHz
(the TV), chunked I2C-over-AUX for i2c-dev (ddcutil on DisplayPort), DP
head detaches during detection, and lifetime fixes for the NVKMS revoke
and `nv_drm_device`. The rest is Turing RTD3, Blackwell, hibernation,
Apple Thunderbolt, ACPI AC state, Mellanox, 16K page kernels and
linux-next builds.

Patches 100 to 102 of the entry below are now 125 to 127, after Tom's
patches. Built against 6.18.59.

Installed on 2026-10-30 (all 127 patches, kernel 6.18.59). The boot was
clean: no NVRM messages and no warnings from the nvidia modules. First
impressions, not measured: new desktop windows open faster, without the
lag felt before; games now fill all 12 GB of VRAM (MangoHUD at 100 %),
where frame rate drops or crashes used to start from about 11.5 GB.
Both cover several changes since the 73-patch series, they can't be
attributed to a single patch.

Test on 2026-10-30, Guardians of the Galaxy without workarounds with a
video tab open in Chrome, about 2 h (bpftrace `tools/trace/nv-pat-latency.bt`
from 19:06, kernel log of the boot). The game ran stable.

- Uncached pool (patch 44), compared with finding 3 of
  `analysis/2026-10-26-lock-stalls.md` (`set_pages_array_uc`: 128 calls of
  8 to 16 ms, 17 of 32 to 64 ms; `nv_alloc_system_pages`: 152 of 8 to
  16 ms, 17 of 32 to 64 ms, one of 256 to 512 ms): `set_pages_array_uc`
  822 calls, 40 of 8 to 16 ms, none slower; `nv_alloc_system_pages` 47 of
  8 to 16 ms, none slower. The sessions differ, so this is a comparison
  of the tail, not a measurement of the pool alone. All 3243 write-back
  resets came from kswapd0 or kworkers (pool shrinker and free worker);
  frees took at most 2 to 4 ms, all in kworkers.
- GEM allocation rate limit (patch 125) works: 575 messages and 15014
  suppressed in 88 minutes, at most 5 per 10 s, all "scanout GEM object of
  Chrome_ChildIOT[6039]".
- The back-off (patch 127) does not work in this case: the 15589 failed
  attempts all reached NVKMS (attempts held back by the back-off are not
  logged), up to 26 per second from one thread, while a working back-off
  allows one every 2 s per file. Likely cause, not verified: a
  successful smaller or offscreen allocation between the attempts resets
  the back-off. Fixed in patch 127 on 2026-10-30 (folded in): only a
  success that the back-off would have held back resets it. Built, not
  installed yet.
- 35 known "can't update VA space" blocks (user space driver), five
  explicit 64 KB-page sysmem allocations fell back to 4 KB pages, and one
  20 MB Xwayland GEM allocation fell back to sysmem.

### 2026-10-30: rate limit and back off failed GEM allocations (now patches 125 to 127)

In a 72-minute session of Guardians of the Galaxy without workarounds,
Chrome's GPU process asked for the same 3.2 MB NV12 video scanout buffer on
every frame while VRAM was full: 17336 "Failed to allocate NVKMS memory of
size 3342336 for scanout GEM object" errors in 28 minutes, up to 60 per
second. Frame drops and lag spikes were reported at the same time; that
the failed allocations caused them is not measured yet.

- 125: the three GEM allocation messages are rate limited together (5 per
  10 s) and name the calling process and PID.
- 126: `drm_file::driver_priv` points to a `struct nv_drm_file` instead of
  holding the file id itself.
- 127: per file back-off: after a failed allocation, allocations of that
  file that are not smaller fail with `-ENOMEM` without calling into NVKMS,
  for 100 ms doubling up to 2 s; a success resets it. Failed scanout
  allocations don't hold back offscreen ones.

Built against 6.18.59; installed on 2026-10-30, see above.

### 2026-10-29: the series follows Tom Englund's set (all 99 patches)

Tom's `gulafaran/patches` now carries our own patches too, so the series is
his branch in his order, without the speculation barrier change, the hwmon
device (two patches) and fdinfo usage stats. Our patches moved from the
middle to 71 to 80. Built against 6.18.58.

Installed on 2026-10-29 together with kernel 6.18.59 (two changes at
once). The boot was clean: no NVRM messages, no warnings, KFENCE or
lockdep reports from the nvidia modules, `uncached_pool_max_mb` at its
default of 256, `nvidia_drm.vblank` on. No games tested yet.

- 71: Tom fixed a use-after-free in our patch: it wrote `kick_time` into a
  flip that the flip event handler may already have freed. It is now set
  only under `flip_list_lock` while the flip is still queued. The fix is
  folded into our patch, with a note naming Tom. The 73-patch series of
  2026-10-28 has this bug.
- 72: Tom folded the underscan enum list (patch 66) into our `static const`
  fix.
- 64 to 70: properties for KWin (scaling mode, underscan, MST PATH, content
  type), fewer modesets on max bpc changes, and the full range YUV chroma
  offset fix.
- 81 to 86, 95: use-after-free and locking fixes (MemoryMapper worker,
  semaphore surface fence context, CeUtils event, display ISR callback
  lists against the unlocked low latency path, non-stall event list), and
  a modeset only on the heads that need one.
- 87 to 94, 96 to 99: mostly laptops, hibernation, vfio, confidential
  computing and build fixes for other kernels, each for an upstream issue
  (see `patches/615.78.08/README.md`); upstream PR [#1493][pr-1493].
- 34 and 53 (upstream PRs [#1483][pr-1483] and [#1368][pr-1368]) are now
  Tom's copies: same code, reworded messages.

### 2026-10-28: Tom Englund's set of 2026-10-28 (patches 1 to 63)

Built against 6.18.58 and installed on 2026-10-28. In a short session of
Guardians of the Galaxy without `no_upload_hvv` there was no crash. The
known "can't update VA space" blocks (`gpu_vaspace.c:4502`, cause in the
user space driver, `analysis/2026-10-28-vaspace-overlap.md`) appeared four
times in about 20 minutes, as before. One 20 MB scanout GEM allocation
failed in fragmented VRAM and fell back to system memory through patch 65
and the upstream fallback. Not measured yet: `set_pages_array_uc` latency
with the uncached pool (patch 44).

Further games on 2026-10-28/29, same boot (a few hours of uptime after
several reboots for driver changes):

- Star Wars Outlaws and Avatar: Frontiers of Pandora, both VRAM hungry: no
  NVRM messages.
- No Rest for the Wicked, while a Borg backup ran: loading still takes
  long, but all assets are visible as soon as the world appears; before,
  some showed up 30 to 90 s later. No NVRM messages, no OOM.
- 007 First Light, also during the backup, loaded into the world only:
  no problems.

Open: repeat these games after about 40 h of uptime, when memory is
fragmented the way the earlier failures needed (`docs/system.md`).

- 1 to 32: new versions of Tom's patches. They drop the A/B module
  parameters (`lazy_ctxdma_bind`, `unlocked_surface_rm`, `deadline_boost_stats`
  and others) and keep the former defaults. `deadline_boost=0` remains.
- 33 to 53, 56 to 63: new from Tom: dma-buf and PRIME fixes, BAR1
  bookkeeping fixes, fewer RM API lock waits (UNREGISTER_WAITER, DMA map and
  unmap), cursor framebuffer lifetime, per-flip work, upstream PRs
  [#1286][pr-1286] and [#1498][pr-1498], `nvidia_drm.vblank` on by default,
  and the connector and plane properties Broadcast RGB, max bpc, cursor
  SIZE_HINTS and zpos. Left out: the hwmon device, fdinfo usage stats and the
  speculation barrier change.
- 43, 44: free non-cached sysmem from a worker, and keep it uncached in a
  pool, so neither allocation nor free changes PAT for pooled pages (finding 3
  of `analysis/2026-10-26-lock-stalls.md`). They replace our kthread free
  (old patch 44). The pool's failure path frees partly allocated pages as
  cached, which also covers the PAT memtype flood, so our fix for it (old
  patch 33) is dropped.
- 55: own fix for 54: static enum lists, the stack frame of
  `nv_drm_dev_load()` exceeded 1024 bytes.
- 59 replaces our infoframe newline fix (old patch 41).

### 2026-10-27: fixes next to what they fix

Moved "nvidia-drm: don't report flips a vblank early when NVKMS takes long"
from position 41 to 4, directly after the patch it fixes (patch 3, from Tom
Englund's set). Patches 4 to 40 of the earlier order are now 5 to 41. The
numbers in this file follow the current order.

### 2026-10-27: zero the RM heap (patch 45)

- 45: `os_alloc_mem()` returns zeroed memory, so RM behaves the same on a
  kernel without `init_on_alloc`. GPU system memory was already zeroed by the
  driver with the default `NVreg_InitializeSystemMemoryAllocations=1`. Built
  against 6.18.58, not yet run.

### 2026-10-27: repository created

First export of the series as it ran on the test system since 2026-10-26.

### 2026-10-26: lock stalls and explicit page size fallback (patches 42 to 44)

- 42: retry explicit big-page sysmem allocations with smaller pages. Guardians
  of the Galaxy exited after four failed 64 KB-page requests without a VRAM
  budget workaround; with the patch the same requests fell back to 4 KB pages
  8 times without errors.
- 43: `os_alloc_mem()` no longer retries high-order kmalloc before its
  vmalloc fallback.
- 44: non-cached sysmem is freed from a kthread, so the PAT reset no longer
  runs under the GPU lock and the RW API lock. Verified with bpftrace.
- Analyses: `analysis/2026-10-24-sysmem-fragmentation.md`,
  `analysis/2026-10-26-lock-stalls.md`.

### 2026-10-26: VA space partial unmaps, flip events, log cleanup (patches 4, 40, 41)

- 40: upstream PR [#1483][pr-1483]. Built and installed; the `gpu_vaspace.c`
  asserts it targets still appear on the test system (`analysis/README.md`).
- 41: drop a duplicate newline from the infoframe log message (introduced in
  615.71.09).
- 4: flips whose vblank started during applyModeSetConfig() were reported one
  vblank early with `nvidia_drm.vblank=1` (finding of the 2026-10-23 review of
  patch 3).

### 2026-10-24: fail fast for big-page sysmem attempts with a fallback (patches 36 to 39)

Sysmem allocations that have a fallback use `__GFP_NORETRY` above order 0, so
they do not stall in direct reclaim and compaction; their expected failures are
no longer logged as errors.

### 2026-10-23: first local series (patches 1 to 3, 5 to 35)

- 1 to 3, 5 to 32: Tom Englund's patch set (`gulafaran/patches`), including the
  upstream PRs [#1383][pr-1383], [#1424][pr-1424], [#1430][pr-1430],
  [#1432][pr-1432] and [#1466][pr-1466], without the change that removes
  speculation barriers (negligible gain, removes hardening). Reviewed in
  `docs/reviews/2026-10-23-patchset-review.md`.
- 33: own fix for the x86/PAT memtype flood after failed sysmem allocations,
  preferred over upstream PR [#1278][pr-1278]
  (`analysis/2026-10-18-pat-memtype-flood.md`).
- 34: upstream PR [#1368][pr-1368], semaphore surface callback leak.
- 35: retry scanout GEM allocations without compression when VRAM is
  fragmented, return `-ENOMEM` instead of `-EINVAL`.

[gulafaran-pr-2]: https://github.com/gulafaran/open-gpu-kernel-modules/pull/2
[issue-1364]: https://github.com/NVIDIA/open-gpu-kernel-modules/issues/1364
[issue-1453]: https://github.com/NVIDIA/open-gpu-kernel-modules/issues/1453
[issue-1510]: https://github.com/NVIDIA/open-gpu-kernel-modules/issues/1510
[issue-1540]: https://github.com/NVIDIA/open-gpu-kernel-modules/issues/1540
[issue-1637]: https://github.com/NVIDIA/open-gpu-kernel-modules/issues/1637
[issue-1747]: https://github.com/NVIDIA/open-gpu-kernel-modules/issues/1747
[pr-1278]: https://github.com/NVIDIA/open-gpu-kernel-modules/pull/1278
[pr-1286]: https://github.com/NVIDIA/open-gpu-kernel-modules/pull/1286
[pr-1368]: https://github.com/NVIDIA/open-gpu-kernel-modules/pull/1368
[pr-1375]: https://github.com/NVIDIA/open-gpu-kernel-modules/pull/1375
[pr-1383]: https://github.com/NVIDIA/open-gpu-kernel-modules/pull/1383
[pr-1406]: https://github.com/NVIDIA/open-gpu-kernel-modules/pull/1406
[pr-1424]: https://github.com/NVIDIA/open-gpu-kernel-modules/pull/1424
[pr-1428]: https://github.com/NVIDIA/open-gpu-kernel-modules/pull/1428
[pr-1430]: https://github.com/NVIDIA/open-gpu-kernel-modules/pull/1430
[pr-1432]: https://github.com/NVIDIA/open-gpu-kernel-modules/pull/1432
[pr-1466]: https://github.com/NVIDIA/open-gpu-kernel-modules/pull/1466
[pr-1483]: https://github.com/NVIDIA/open-gpu-kernel-modules/pull/1483
[pr-1493]: https://github.com/NVIDIA/open-gpu-kernel-modules/pull/1493
[pr-1498]: https://github.com/NVIDIA/open-gpu-kernel-modules/pull/1498
[pr-1500]: https://github.com/NVIDIA/open-gpu-kernel-modules/pull/1500
[pr-1505]: https://github.com/NVIDIA/open-gpu-kernel-modules/pull/1505
[pr-1506]: https://github.com/NVIDIA/open-gpu-kernel-modules/pull/1506
[pr-1539]: https://github.com/NVIDIA/open-gpu-kernel-modules/pull/1539
[pr-1542]: https://github.com/NVIDIA/open-gpu-kernel-modules/pull/1542
[pr-1545]: https://github.com/NVIDIA/open-gpu-kernel-modules/pull/1545
[pr-1546]: https://github.com/NVIDIA/open-gpu-kernel-modules/pull/1546
[pr-1557]: https://github.com/NVIDIA/open-gpu-kernel-modules/pull/1557
[pr-1574]: https://github.com/NVIDIA/open-gpu-kernel-modules/pull/1574
[pr-1578]: https://github.com/NVIDIA/open-gpu-kernel-modules/pull/1578
[pr-1595]: https://github.com/NVIDIA/open-gpu-kernel-modules/pull/1595
[pr-1606]: https://github.com/NVIDIA/open-gpu-kernel-modules/pull/1606
[pr-1617]: https://github.com/NVIDIA/open-gpu-kernel-modules/pull/1617
[pr-1723]: https://github.com/NVIDIA/open-gpu-kernel-modules/pull/1723
[pr-1735]: https://github.com/NVIDIA/open-gpu-kernel-modules/pull/1735
[pr-1532]: https://github.com/NVIDIA/open-gpu-kernel-modules/pull/1532
[pr-1653]: https://github.com/NVIDIA/open-gpu-kernel-modules/pull/1653
[pr-1705]: https://github.com/NVIDIA/open-gpu-kernel-modules/pull/1705
[pr-1706]: https://github.com/NVIDIA/open-gpu-kernel-modules/pull/1706
[pr-1737]: https://github.com/NVIDIA/open-gpu-kernel-modules/pull/1737
[pr-1739]: https://github.com/NVIDIA/open-gpu-kernel-modules/pull/1739
