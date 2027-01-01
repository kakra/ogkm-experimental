# PMA placement and the reserve for small allocations (620.85.02, 2027-01-01)

Measurements behind patches 242 to 250 of the 620.85.02 series (numbering of
the export of 2027-01-01 before the review fixes of that day, head
`f6f6c7e4`; with them these are patches 243 to 253): the skipped scrubber
waits and the negative cache of failed contiguous video memory
allocations, the placement of large allocations from the top and the
reserve at the bottom for small ones. The data is in [evidence/2027-01-01-pma-placement](../evidence/2027-01-01-pma-placement/).

## Setup

- RTX 3080 Ti (12 GiB, one PMA region of 190363 frames of 64 KiB, about
  11.6 GiB), kernel 7.3.11, KDE Plasma on Wayland with several displays,
  a browser and other desktop programs open.
- Workload: Star Wars Jedi: Survivor (Proton, vkd3d-proton), the same
  route in the same place of the game each time, about five minutes. The
  game wants more video memory than the card has; its allocations fail
  within two to three minutes and fall back to system memory.
- Driver: the series up to patch 250 with a PMA trace patch on top (not
  part of the series), without the change of patch 250 to `frag_fail`.
  Runs:

| Run | Reserve (250) | Large from the top (248) |
|---|---|---|
| 2026-12-31, two runs | no | no |
| 2027-01-01 01:44 | no | no |
| 2027-01-01 13:25 | no | yes |
| 2027-01-01 15:18 | 96 MiB for up to 64 KiB | yes |
| 2027-01-01 16:00 | 96 MiB for up to 64 KiB | yes, fewer desktop programs open |
| 2027-01-01 19:17 | 96 MiB for up to 64 KiB (series `e7e5cf46`, no trace patch) | yes |

One run per variant, so run-to-run variation is not known. There was no A/B
comparison of frame times with and without the reserve: MangoHud frame times
exist only for the 16:00 and 19:17 runs, both with the reserve.

## Failed allocations are cheap now

Before patches 242 to 246, a contiguous allocation that failed waited for
the scrubber and scanned again, although neither could change the result. A
refusal took 2.3 to 3.0 ms on average, 12 to 18 s per session. With the
patches it takes 13 µs on average, about 0.03 s per session.

Successful allocations still wait for the scrubber: about 240 to 260 per
session for 4 to 16 ms each, 1.0 to 2.1 s in total. These waits are
candidates for later work; whether they cause the micro stutter seen in
the game was not measured.

## Fragmentation after the game

The largest free run of video memory, from the video memory map (patch 241):

| Run | Reserve | Largest free run at the end of the game | About 10 min later |
|---|---|---|---|
| 2026-12-31 17:09 | no | 920 MiB (7644 MiB free) | – |
| 2026-12-31 19:33 | no | 499 MiB (8248 MiB free) | – |
| 2027-01-01 13:31 | no | 460 MiB (7973 MiB free) | 897 MiB (13:41, value from the evaluation at the time; the snapshot is not kept) |
| 2027-01-01 15:22 | yes | 1428 MiB (8218 MiB free) | 2694 MiB (15:33, 7870 MiB free) |
| 2027-01-01 16:05 | yes | 3686 MiB (7997 MiB free) | – |
| 2027-01-01 16:33, desktop after both games | yes | 5384 MiB (7906 MiB free) | – |

The 16:00 run started with a largest free run of only 3592 MiB of 8008 MiB
free, the state left by the 15:18 run. At 16:33, with the desktop in normal
use for about half an hour, the largest free run had grown to 5384 MiB,
68 % of the free memory.

With the reserve, the small allocations that stay after the game end up in
the reserve instead of in the middle of the free memory. In the 15:18 run,
2.5 MiB of small persistent pages stayed in the middle (5 MiB in the 13:25
run without the reserve). The islands that remain are large and medium
buffers that were allocated while video memory was full: then any gap that
fits is taken, in the middle too, and neither the reserve nor the placement
from the top changes that.

The reserve held at most 67 and 68 MiB of its 96 MiB during the two runs
(74 MiB until 16:33 over the whole boot); nothing overflowed it
(`reserve_overflow` 0) and no eviction reached into it
(`reserve_evict_intrusion` 0).

Everyday observation, not measured: over the days with the video memory map
in gpuwatch, the islands in the middle of video memory did not dissolve
without the reserve, also after long idle periods of the desktop. With the
reserve they did, as in the 16:33 snapshot above. This was not checked with
a control run.

## Failures do not go down

| Run | Failed contiguous allocations | Left to system memory (`sysmem_block_fallback`) |
|---|---|---|
| 13:25 (no reserve) | 3093 | 546 times, 5.43 GB |
| 15:18 (reserve) | 3167 | 512 times, 5.00 GB |
| 16:00 (reserve) | 3004 | 421 times, 4.43 GB |

The requests fail because video memory is full, not because of the reserve.
A replay of the PMA trace of each run shows the memory above the reserve
almost full, with a small, fragmented rest, when the requests fail:

| Run | Failures counted as `frag_fail` (above the reserve) | Free above the reserve (median) | Largest free run above the reserve (median) |
|---|---|---|---|
| 13:25 | 2976 of 3028 | 104 MiB | 6.9 MiB |
| 15:18 | 2954 of 3071 | 139 MiB | 7.9 MiB |
| 16:00 | 2858 of 2939 | 138 MiB | 6.5 MiB |

The request was 10.7 MiB in all three runs (median). Counted over the
whole region, reserve included, the same failures were almost never
`frag_fail` (0 and 4 of them in the runs with the reserve): the free frames
inside the reserve made the request look as if it fit in total. Patch 250
therefore counts a failure held above the reserve against the memory above
it only (`frag_fail` built and checked in a host test against a brute force
count, not run on the card yet).

A larger reserve would not lower the failures: it takes memory from the
game, which already wants more than there is.

The reserve is hard: a held request does not fall back into it. What that
costs comes from replaying the allocations and frees of the two runs with
the reserve (`pma_trace`, which matched the map after the game to one
frame), with a reserve of 1544 frames:

| Run | Failed held contiguous requests | Each alone would fit into the free part of the reserve | Placed there one after the other until it is full |
|---|---|---|---|
| 15:18 | 3071 | 3071 | 3 (34.7 MiB: 12, 12 and 10.7 MiB) |
| 16:00 | 3440 | 2935 | 3 (29.1 MiB: 12, 12 and 5.1 MiB) |

The failures are retries of few requests (10.7, 11 and 8 MiB most of
them), so a reserve that gave way would have served three of them and
been full after that, with the small pages that live long going above it
again. Against that, the runs sent 4.7 and 4.1 GiB of large allocations
to system memory (`sysmem_block_fallback`). The replay ignores the
alignment within the reserve and places from its top.
`reserve_held_would_fit` counts the failures that would have fit, from
the review fixes on.

## System memory overhang and stalls

In the 16:00 run, the driver's system memory in use (`used_*_pages` in
`/proc/driver/nvidia/sysmem`, now recorded every second) peaked at
5.77 GiB, 6.02 GiB with its page pools, about 5.3 GiB above the state
before the game. Estimates from the counters of the 13:25 and 15:18 runs
give about 5.0 and 4.1 GiB.

In all three runs of 2027-01-01, a system-wide stall came 20 to 30 s after
video memory was full, during the steepest rise of the fallback to system
memory. In the 16:00 run it lasted 13.9 s (PSI memory full 8.9 s, io full
8.9 s, 258 MiB swapped out); the kernel log shows no Xid, hung task or OOM,
and no PMA operation was blocked. The stall is in system memory, not in
the video memory allocator; the reserve was not involved.

The frame times of the 16:00 run (MangoHud, median 16.7 ms at a 60 fps cap):

| Phase | p99 | Frames over 100 ms |
|---|---|---|
| until video memory was full (69 s) | 19.3 ms | 12 per minute |
| until the end of the stall (47 s) | 38.5 ms | 0, plus the stall of 17.7 s |
| after the stall (96 s) | 72.4 ms | 18 per minute |

With strict thresholds for swap, PSI and the growth of the driver's system
memory, 48 % of the frames over 50 ms fall into seconds with such a signal,
against 36 % of all seconds. The short stutter (20 to 50 ms) comes in
bursts without a fixed period.

## A run with the review fixes

One more run of the same scene at 19:17, with the exported series of
head `e7e5cf46` (review fixes included, reserve on, no trace patch),
right after a reboot: swap was empty before the game and the largest free
run was 7940 MiB (3592 MiB before the 16:00 run), so the runs differ in
more than the driver.

| | 16:00 run | 19:17 run |
|---|---|---|
| Refused contiguous allocations | 3004 | 3878 |
| `sysmem_block_fallback` | 4.43 GB | 3.81 GB |
| Driver system memory in use, peak | 5.77 GiB | 6.87 GiB |
| Swapped out during the run | 3.9 GiB | 7.1 GiB |
| System-wide stall | 13.9 s | none |
| Longest frame | 17.7 s | 1.9 s |
| Reserve peak, overflow | 68 MiB, 0 | 80 MiB, 0 |

`reserve_held_would_fit` counted 2960 failed requests held above the
reserve that would have fit into the whole region, in line with the
replay above. `cheap_scrub_pending` stayed at 0. Until the first refusal
the frame times were flat (p99 16.7 ms); after it, short stutter of 130
to 360 ms came about twice a minute, and the four frames over 500 ms fell
into the last 25 s, when the game's menu was opened and the game was
closed, together with the peak of the driver's system memory and PSI
memory and io stalls. One run without a stall does not show that the
review fixes prevent it.

After the game, 53 islands of taken memory were left between 1 and
7.8 GiB, against 14 before. The ones above 1.5 GiB were single 2 MiB
blocks (two of 4 MiB), all pinned and persistent: medium allocations,
above the 64 KiB limit of the reserve, so not its case. They went away
in part: 22 islands above 1.5 GiB right after the game, 7 two minutes
later and 6 after 17 minutes, and the largest free run went from 2098
to 3336 MiB. At 19:59, 37 minutes after the game ended, only one island
of 64 KiB was left above 1.5 GiB, and the largest free run was 6516 MiB
of 8135 MiB free. It did not grow steadily: it went up in steps, when
single allocations in the middle were freed; gpuwatch showed the last
step at about 19:55.

## Limits

- One run per variant; the differences between the runs are of the same
  order as the differences a desktop with other programs open can make.
- No frame time comparison with and without the reserve.
- The three runs before 19:17 used the series with a trace patch and
  without the `frag_fail` change of patch 250 (253 in the export with the
  review fixes); the exported series ran once, in the 19:17 run, without
  a trace, so the owners of the islands after it are not known.

## Open

- The regular short stutter once video memory is full (130 to 360 ms,
  about twice a minute in the 19:17 run). Only part of it coincides with
  swap or PSI stalls; the overhang into system memory is the likely
  cause, not shown. Whether the driver has a lever there is left for a
  later round.
- HDR switching and suspend/resume were not tested with the series of
  head `e7e5cf46`.
