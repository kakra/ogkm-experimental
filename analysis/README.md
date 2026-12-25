# Analyses

Summaries and evaluations: symptom, code path, cause, fix, measured effect,
open questions. Raw data is in `evidence/`.

| Analysis | Topic | Status |
|---|---|---|
| [2026-10-18-pat-memtype-flood](2026-10-18-pat-memtype-flood.md) | x86/PAT "freeing invalid memtype" flood after failed sysmem allocations | fixed, verified |
| [2026-10-23-dmemcg](2026-10-23-dmemcg.md) | dmem cgroup accounting, `dmem.low` ignored, events 200/201 | analysis, live test open |
| [2026-10-24-sysmem-fragmentation](2026-10-24-sysmem-fragmentation.md) | Big-page sysmem allocations under memory fragmentation | partly fixed, fallback verified |
| [2026-10-26-lock-stalls](2026-10-26-lock-stalls.md) | Lock stalls in the sysmem free/alloc and display paths | free path fixed and verified, alloc path open |
| [2026-10-26-xid109-cyberpunk](2026-10-26-xid109-cyberpunk.md) | Xid 109 in Cyberpunk 2077 | known upstream issue, not a regression |
| [2026-10-28-vaspace-overlap](2026-10-28-vaspace-overlap.md) | "can't update VA space" at `gpu_vaspace.c:4502` | cause in the user space driver, no kernel fix |
| [2026-11-07-rm-ro-api-lock](2026-11-07-rm-ro-api-lock.md) | Read-only RM API lock (`RmRoApiLock`), overlap with the series | registry key in use, no regressions so far |
| [2026-11-18-620.73.04-upstream-changes](2026-11-18-620.73.04-upstream-changes.md) | Upstream changes in 620.73.04 and their effect on the series | upstream review, series rebased, not tested |
| [2026-11-19-series-review](2026-11-19-series-review.md) | Code review of the 620.73.04 series, its fixes and later changes | built, installed and booted; fixes not tested against their failures |
| [2026-11-20-external-review-check](2026-11-20-external-review-check.md) | Check of an external diff-only review of the 620.73.04 series against the source | verified at cee76fcb; one known limitation, one hardening (patch 107 at f1ec5d55) |
| [2026-12-08-sysmem-pageblock-mixing](2026-12-08-sysmem-pageblock-mixing.md) | NVIDIA sysmem as single 4 KB pages in Movable pageblocks after VRAM overflow | measured at 44d310d9 in five ETS2 runs, no patch; cause of the 4 KB requests open |
| [2026-12-08-cve-2026-65152](2026-12-08-cve-2026-65152.md) | CVE-2026-65152, the read-only hardening of 620.73.04, checked against the 620.85.02 series | source review at 44d310d9, no patch weakens the checks |
| [2026-12-23-hdmi-frl-resume-lower-rate](2026-12-23-hdmi-frl-resume-lower-rate.md) | HDMI FRL rate drops after resume until the sink is hotplugged (issue 2) | fix in the series (patch 129, Tom's version); seen on a TV waking up, resume not tested |

## Open findings without an analysis yet

- Failed scanout GEM allocations of 3.2 MB at up to 300 per minute while VRAM
  is full (2026-10-27); the requesting process is not known yet.
