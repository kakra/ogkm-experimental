# Before offering the sysmem patches upstream

The order-0 sysmem patches (176 to 184 in the 620.85.02 series: whole
pageblocks, their caching type, the `sysmem` gauge, pool trimming, the
pageblock reserve with CMA, block tails and the arena) are tested on one
machine. This list has to be worked through before they are offered to
NVIDIA, as a pull request or as an issue with the analysis. Tick an item
with a link to its evidence (a file under `analysis/` or `evidence/`).

## Measurements

- [ ] A/B per patch, not only for the whole series: the same workload
      (a game load and a session of an hour) on the upstream tag and with
      each patch added, measuring `direct_map_level2_splits`, the
      unmovable pageblocks among the Movable ones
      (`/proc/pagetypeinfo`, page_owner), `compact_stall`, THP
      fallbacks and the driver's fallbacks.
- [ ] Allocation latency: `nv_alloc_system_pages()` with and without the
      patches (bpftrace histogram), including the first allocation after
      the reserve ran empty.
- [ ] Frame times of a game during loading and in a session, with and
      without the patches, so that no stutter comes from the worker or
      the trim work.
- [ ] Memory held by the driver over a day of desktop use: reserve,
      arena and page pools at idle, and that they shrink under pressure
      (a `stress-ng --vm` run) and before an OOM.

## Configurations

- [ ] Without CMA (`cma=0`), with a small (64 MiB) and a large (2 GiB)
      CMA area, and with `CONFIG_CMA` off.
- [ ] With an IOMMU in translated mode and with `iommu=pt`, and a check
      that dma-direct devices still get their coherent buffers from CMA
      while the driver holds its half.
- [ ] A NUMA system (two nodes): the reserve and the arena stay off, the
      pools work per node as before.
- [ ] Another GPU generation (Turing or Ada) and a laptop with an
      integrated GPU beside the NVIDIA one.
- [ ] The oldest kernel the driver supports and the newest one, so that
      every conftest takes both branches; an aarch64 build.
- [ ] Module unload and reload while allocations are out, with CMA
      blocks pending release.

## Kernel debugging

- [ ] A session with lockdep, KASAN, kmemleak and `DEBUG_VM` on; no
      report from the driver.
- [ ] `CONFIG_DEBUG_PAGEALLOC` or page_owner: no page used after it went
      back to the buddy allocator or the CMA area.

## Design for upstream

- [ ] Memory not charged to a memory cgroup (the arena, the CMA blocks)
      opt-in and off by default, see the memcg section of
      [driver-internals.md](driver-internals.md); or charged, if the
      kernel offers a way by then.
- [ ] Module parameter defaults that suit a system that never saw this
      series: what does the reserve cost on an 8 GiB laptop?
- [ ] The counters in `vram_pressure` and `fix_hits` and the `sysmem`
      file are this series' own interfaces; upstream would want them
      behind a debug option or not at all.
- [ ] Each patch builds and works on its own (`tools/check-series.sh
      --build` builds only the whole series).
- [ ] NVIDIA's contribution rules for open-gpu-kernel-modules (CLA or
      sign-off, whether pull requests are merged or reimplemented) and
      their policy on AI-assisted contributions checked; the patches were
      written with an AI assistant.
