# Optimize (experimental)

The Optimize page turns what gpuwatch measures into suggestions for the
settings of a game. It works in two steps: **findings**, measured, with
the figures that triggered them, and **options**, from experience over
many games, several to choose from, as gpuwatch cannot know how a game
implements a setting. The rules and the catalog are guesses from a few
measurements and will be tuned with more; the page marks itself as
experimental.

## Findings

The findings come from the bottleneck verdicts of the chosen
application's samples (see [Bottleneck](bottleneck.md)). Only time with
frames counts: gaps and loading screens are left out. Each finding has
a stable ID, the share of the time with frames it held, and the share
of the spikes (frames at least twice the median of their 1 s window)
that fell into that time.

| ID | Holds in a sample when |
|---|---|
| `vram-full` | the verdict notes "VRAM full" (refused allocations, or 97 % used) |
| `vram-tight` | VRAM is at least 90 % used without being full |
| `gpu-bound` | the verdict is GPU |
| `gpu-power`, `gpu-thermal` | a GPU verdict at its power or a thermal limit |
| `cpu-thread` | the verdict is CPU · *thread*; the figures name the thread most often the limit and its share: below 60 % the limit moves between threads |
| `cpu-all` | the verdict is CPU · all cores (often shader compilation) |
| `cpu-other` | the verdict is CPU · other load |
| `cpu-throttled` | a CPU verdict while the CPU was throttled or at its power limit |
| `ram-stalls` | the verdict is I/O / memory stalls and the memory stall is at least as long as the I/O stall |
| `io-stalls` | the verdict is I/O / memory stalls and the I/O stall is the longer |
| `unsteady-cap` | the verdict is Unclear, the frames unsteady (P95 over 1.25 × median) and their median within 5 % of the frame time of the capped samples in the same window: a limiter that does not hold its value. The cap verdict itself needs steady frames. |

Over a window only:

| ID | Holds when |
|---|---|
| `stutter` | at least one spike a minute (and 5 in the window); its figures put each spike down to the finding that held in its sample |
| `headroom-gpu` | for at least 80 % of the time the frames were capped or CPU-bound with the GPU below 60 % of the frame time and below 70 % busy by its driver, and GPU-bound for less than 5 % |
| `headroom-vram` | VRAM never above 80 % and no refusal in the window |

Headroom needs at least 60 s with frames, so a quiet scene does not
invite raising settings.

**Impact.** A problem is *high* from 40 % of the time or 50 % of the
spikes, *medium* from 15 % or 20 %, *low* from 5 % or 10 %; below that
it is left out. Spike shares count from 5 spikes in the window on.
Stutter goes by its rate: high from 12 spikes a minute, medium from 4,
low from 1. Headroom (`headroom-*`) and notes (`vram-tight`,
`gpu-power`, `gpu-thermal`, `cpu-throttled`, `cpu-other`: hardware,
cooling, background, early warnings) are sections of their own and are
never high.

**Target.** The frames should reach the refresh rate of the output the
application presents on (see [Data sources](data-sources.md)); with an
active frame cap (capped samples for at least 30 % of the time, more
than 3 % below the refresh rate) the cap. The target counts as held
while the median frame rate reaches 95 % of it.

**Status.** "Not smooth" with a high problem, "tight" with a medium one
or a target missed, else "smooth".

**Live.** The live view looks at the last 60 s. A finding turns on once
it held for half of the last 10 s and off once it held for less than
20 % of the last 30 s; then it stays dimmed for 60 s. Stutter and
headroom are on while the 60 s window has them.

The thresholds are constants in `src/optimize.h`.
