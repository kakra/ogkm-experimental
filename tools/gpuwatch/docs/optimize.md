# Optimize (experimental)

The Optimize page turns what gpuwatch measures into suggestions for the
settings of a game. It works in two steps: **findings**, measured, with
the figures that triggered them, and **options**, from experience over
many games, several to choose from, as gpuwatch cannot know how a game
implements a setting. The rules and the catalog are guesses from a few
measurements and will be tuned with more; the page marks itself as
experimental.

## The page

The page sits after Frames in the sidebar, marked with an asterisk as
experimental, and follows the same application choice. Its first line
says how the run goes: *not smooth* (a high problem), *tight* (a medium
problem, or the target frame rate missed) or *smooth*, with the time
with frames, the median frame rate, the rate held 95 % of the time and
the target and where it comes from: "the frame cap" for a cap below
the refresh rate, "vsync at 60 Hz" where the main swapchain's present
mode waits for the vertical blank (FIFO, FIFO relaxed), else "the
refresh rate"; a smooth run with the GPU busy for at least 85 % of the
frame time adds "GPU at its limit". Under it the output the game
presents on and, once, a hint
to read the options as typical rather than measured.

Then, as plain text for now: the problems in the groups High, Medium
and Low, each with its share of the time and of the spikes, the
figures that triggered it and its options, each with what it takes load
from and two three-dot scales for gain and visual cost; *Headroom*
with what may go higher, or "No headroom" with the figures where the
GPU is busy for at least 85 % of the frame time (median) or VRAM was
at least 90 % full; *Notes* for what no game setting changes. A
run that is not smooth starts with "lower the preset one step, then
the targeted options"; a smooth run shows the headroom first. For
`vram-full` the other programs holding VRAM are named, where the driver
reports memory per client in fdinfo (amdgpu, i915, xe; not the NVIDIA
driver).

**Live** shows the last minute with at most three problems and two
options each; a finding that went stays dimmed for a minute ("gone
40 s ago"). **Summary** looks at the recorded time of the application,
up to 15 min, only the time with frames. The page is live while the
application presents and switches to the summary when it ends, unless
one of them was chosen. Both start anew when another application is
chosen.

## Findings

The findings come from the bottleneck verdicts of the chosen
application's samples (see [Bottleneck](bottleneck.md)). Only time with
frames counts: gaps and loading screens are left out. Each finding has
a stable ID, the share of the time with frames it held, and the share
of the spikes (frames at least twice the median of their 1 s window)
it explains.

Each spike counts for one finding only, the most specific one that held
in its sample, in this order: `vram-full`, `ram-stalls`, `io-stalls`,
`cpu-all`, `cpu-other`, `cpu-thread`, `unsteady-cap`, `vram-tight`,
`gpu-bound`. Nearly full VRAM comes before the GPU on the guess that a
spike while the GPU is busy and its memory nearly full is an upload or
an eviction rather than the load. Spikes in a sample where none of
these held are unclear. So the spike shares of all findings add up to
at most 100 %.

| ID | Holds in a sample when |
|---|---|
| `vram-full` | the verdict notes "VRAM full" (refused allocations, or 97 % used) |
| `vram-tight` | VRAM is at least 90 % used without being full |
| `gpu-bound` | the verdict is GPU; the figures say for which share of it the GPU was at its power limit or at a thermal limit, and from 5 % on the page lists the options for that (`gpu-power`, `gpu-thermal` in the catalog) with the GPU finding's |
| `cpu-thread` | the verdict is CPU · *thread*; the figures name the thread most often the limit and its share: below 60 % the limit moves between threads |
| `cpu-all` | the verdict is CPU · all cores (often shader compilation) |
| `cpu-other` | the verdict is CPU · other load |
| `cpu-throttled` | a CPU verdict while the CPU was throttled or at its power limit |
| `ram-stalls` | the verdict is I/O / memory stalls with at least 256 pages a second (1 MiB/s) read back from swap; where that rate is unknown, with the memory stall at least as long as the I/O stall |
| `io-stalls` | the verdict is I/O / memory stalls otherwise: files read from a slow disk |
| `unsteady-cap` | the verdict is Unclear, the frames unsteady (P95 over 1.25 × median) and their median within 5 % of the frame time of the capped samples in the same window: a limiter that does not hold its value. The cap verdict itself needs steady frames. |

The swap-in rate is that of the application's cgroup where gpuwatch
sees it (`memory.stat`: `workingset_refault_anon` and `zswpin`), else
the system's (`/proc/vmstat`: `pswpin` and `zswpin`), read each sample.

Over a window only:

| ID | Holds when |
|---|---|
| `stutter` | at least one spike a minute (and 5 in the window); its figures list the spikes by the finding they count for |
| `headroom-gpu` | for at least 80 % of the time the frames were capped or CPU-bound with the GPU below 60 % of the frame time and below 70 % busy by its driver, and GPU-bound for less than 5 % |
| `headroom-vram` | VRAM never above 80 % and no refusal in the window |
| `vrr-ceiling` | VRR is on for the output, the main swapchain presents with FIFO, and the frame rate is within 1 fps of the refresh rate for at least half of the time. There the frames switch between VRR and vsync, the queue depth changes, and the game's time step stops matching the moment its frames appear: motion can look uneven while the frame times stay smooth. That is how FIFO and VRR work, not a measurement. Its option is a frame cap 3 fps below the refresh rate (57 at 60 Hz), marked untried. A note. |

Headroom needs at least 60 s with frames, so a quiet scene does not
invite raising settings.

Of the system:

| ID | Holds when |
|---|---|
| `clock-source` | on x86 the kernel's clock source is not `tsc` (see [Data sources](data-sources.md)): Wine's and Proton's timers get coarse and slow, which can make motion uneven while the frame times look smooth. Where `tsc` is not even available, the kernel marked it unstable (`dmesg` as root shows "tsc unstable"); else the kernel parameter `clocksource=tsc` selects it. A note, shown only when it holds. |

**Impact.** A problem is *high* from 40 % of the time or 50 % of the
spikes, *medium* from 15 % or 20 %, *low* from 5 % or 10 %; below that
it is left out. Spike shares count from 5 spikes in the window on.
Stutter goes by its rate: high from 12 spikes a minute, medium from 4,
low from 1. Headroom (`headroom-*`) and notes (`vram-tight`,
`cpu-throttled`, `cpu-other`, `vrr-ceiling`, `clock-source`: hardware,
cooling, background, the display's pacing, early warnings) are sections
of their own and do not decide the status.

**Target.** The frames should reach the refresh rate of the output the
application presents on (see [Data sources](data-sources.md)); with an
active frame cap (capped samples for at least 30 % of the time, more
than 3 % below the refresh rate) the cap. The target counts as held
while the median frame rate reaches 95 % of it.

**Held target, no problem.** A sample holds the target while its
median frame time is within 5 % of the target's frame interval and its
frames are steady (P95 at most 1.25 × the median). What limited the
frames then cost none: a GPU-bound sample at 60 fps on a 60 Hz output
is the GPU working at its limit, not a problem. A problem's share of
the time therefore counts only the time it held while the frames
missed the target ("15 % of the time below the target"); its spikes
count wherever they came, and its figures and its time (`ns`) cover
all of its samples. Notes and headroom are not affected. In the live
view the same samples do not turn a problem on.

**Status.** "Not smooth" with a high problem, "tight" with a medium one
or a target missed, else "smooth".

**Live.** The live view looks at the last 60 s. A finding turns on once
it held for half of the last 10 s and off once it held for less than
20 % of the last 30 s; then it stays dimmed for 60 s. Stutter and
headroom are on while the 60 s window has them.

The thresholds are constants in `src/optimize.h`.

## Options

The options come from a catalog, `data/optimize-catalog.json`, built
into gpuwatch as a resource. Each option has an ID, a text to lower the
setting and one to raise it (either may be missing: anisotropic
filtering is never lowered), what it takes load from (GPU, VRAM, CPU),
its typical gain and visual cost in three steps each, whether it was
tried on the test system, its source and the findings it helps.
For a finding short of one resource (`vram-*`: VRAM, `gpu-bound`: GPU,
CPU findings: CPU), the options that take load from that resource alone
come first (textures for a full VRAM), then those that take it among
others (an upscaler), then the rest. Within each, options are sorted by
gain against visual cost, so "much gain, hardly visible" comes first;
untried ones come after the others and are marked. Hints (shader
pre-caching, closing programs, cooling) follow the settings of their
finding; hints without one are notes.

On the page each option shows once: one that helps several of the
findings shown goes to the first of them (the highest impact) and
names the others ("also helps: GPU-bound"), and they show their next
options instead. A finding shows at most four settings (live two), the
rest behind a link ("3 more") that shows them all.

Conditions (`when`) narrow an option down: the GPU's vendor and name,
the swapchain's height, the frame rates of the window, findings that
must or must not hold, no active frame cap. That is how the upscaler
follows the GPU (DLSS on NVIDIA RTX, FSR or XeSS on older NVIDIA cards,
FSR on AMD, XeSS on Intel Arc, from 1440p on, before lowering the
render resolution), how frame generation is only suggested where the
frames are GPU-bound, the base frame rate is nearly always 60 or more
and the VRAM has room (and advised against while it is full), and how
Reflex 2 only appears as a note on RTX cards from 70 fps without a cap.
Frame generation and Reflex 2 could not be tried on the test system.

**Raising.** Where there is room, the same catalog is read the other
way: only options that take load from the resources with room alone,
the most visible at the least cost first. With room in the VRAM only
that is texture quality.

**Frame cap.** The value is computed: a little below the frame rate the
game holds nearly always (its 5th percentile), or one step below a cap
that does not hold. Without VRR only a whole divisor of the refresh
rate (144 Hz: 72, 48, 36), as other values come at uneven distances;
with VRR a multiple of 5 at least 3 fps below the refresh rate, so VRR
stays on. Never below 30; below 60 the page says that this is few for
fast games. Without a known refresh rate as for 60 Hz.

**Format and overlays.** The file has a format version (`format`);
another version is not read. A second catalog of the same format can
overlay the built-in one: options with the same ID replace it, new
ones are added. That is meant for catalogs per game later, downloaded
only on request.
