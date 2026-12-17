# Bottleneck

The Bottleneck page (under Frames, with the same application choice) tells
what limits the frame rate of the chosen application. Every sample it looks
at the last second: the median frame time and its P95, the median wait of
the presenting thread in acquire, present and fences, the median GPU time,
and the busiest thread of the application with its run delay (time it was
ready but waited for a core, from `schedstat`). The rules, in this order:

| Verdict | Rule |
|---|---|
| GPU | The GPU was busy for at least 90 % of the frame time. Checked first: when the GPU works through the frame, the CPU side's waits are waits for it. Not where the GPU's highest clock is known (AMD, Intel), it ran below 80 % of it and its driver did not hold the clocks back (power, current, temperature): then it clocks down to a frame cap and the verdict is VSync / cap. The Steam Deck under a 40 fps cap was 86 % busy at 1040 of 1600 MHz. The threshold is a guess from that one measurement. Also from 75 % on, after the stall, cap and saturated-CPU rules, where the driver holds the clocks at the power limit (or the board's, or the power brake) or a thermal one: the GPU works slower than it could, and the gaps between its submissions make the rest of the frame (Horizon Zero Dawn at 4K under a power cap, 75 to 90 % busy, was Unclear before). A GPU verdict names such a limit: "GPU · power limit", "· thermal limit" or "· power and thermal limit". |
| I/O / memory stalls | The application's tasks stalled on I/O or memory for at least 10 % of the time (pressure stall information of its cgroup, `io.pressure` and `memory.pressure`), and the frames show it: the longest frame at least twice the median, a median frame time of 100 ms or more (where every frame is slow, none stands out), or at least 50 major page faults a second over all threads of the application (not only the busiest: a thread that waits for pages from disk uses little CPU time). Before the cap rules, as stalls explain bad frames that a cap does not. Where the application's cgroup is out of sight (gpuwatch in another cgroup namespace, e.g. a container), the system's pressure (`/proc/pressure/`) stands in and the verdict gets a "?". |
| VSync / cap | With vsync (FIFO), the presenting thread waits for at least 30 % of the frame time and the frames are steady (P95 at most 1.25 × median, no frame twice the median). Load beside it does not hold such frames back; when at least 4 threads of the application are busy (75 % of a core) or its tasks wait for cores, the verdict says "· CPU busy in background", e.g. during shader compilation that the game keeps up with. Also: steady frame times (P95 at most 1.1 × median) while the GPU stays below 75 % and no thread above 75 % of a core, e.g. a frame limiter in the game or in DXVK. |
| CPU · all cores | The frames suffer (unsteady, or not at the cap), the application's tasks wait for a core for at least 20 % of the time (`cpu.pressure` of its cgroup), and the application itself used at least 60 % of the busy core time of the system (`/proc/stat`): it saturates all cores, e.g. shader compilation. With fewer cores the same load hits this sooner. |
| CPU · *thread* | A thread of the application at 90 % of a core or more while the GPU stays below 75 %: one thread limits, the cores beside it have room. |
| CPU · other load | As for all cores, but the busy core time is mostly other processes' (a build, a browser, a backup); without pressure information: the busiest thread waits for a core for at least 20 % of the time. Next to the verdict, the busiest other processes with the cores they used, grouped by name ("cc1plus ×12 5.2 cores"; kernel threads without their instance, "kworker"); the application and its child processes are left out. For that, gpuwatch reads the `stat` of every process once a second, only while this verdict holds. |
| Unclear | None of these: sync stalls, shader compilation, I/O, a limiter that does not keep the frames steady, or a driver-bound application. |

Where PipeWire had xruns in the last 10 s, a note beside the verdict
says how many and of which nodes, orange-red if a driver's (the device
ran dry), amber if only nodes it drives were late. It is not part of
the verdict: an audio dropout while a game loads often comes with the
frames' stall, but which caused which the rules cannot tell.

Without GPU time (no measurement) the GPU rule cannot be checked and the
verdict gets a "?".

Besides the GPU time the layer measures, which is the application's own,
the rules use the driver's utilization and clock of a GPU: a GPU at
least 95 % utilised by its driver is the bottleneck even where the
layer measured less of the frame time (work outside the measured
submissions), and a busy GPU far below its highest clock is a cap. These
figures are those of the GPU the application renders on, which its
layer reports (see [Frame data](frame-data.md)). Where that is not
known (an older layer, two GPUs of the same model without a PCI
address, a GPU gpuwatch does not watch) the busiest GPU's figures stand
in, and a verdict that rests on them gets a "?" and says so in its
tooltip; with a single GPU they are the application's anyway. Threads of overlays and capture layers (MangoHud, obs-
vkcapture, the Steam overlay, gpuwatch) are listed but never the busiest
thread. The verdict shown is the most frequent of the last 2 s; one card
charts the GPU share of the frame time and the busiest thread, with a thin
bar of the verdicts over time under it (one colour each, older merged
stretches stacked by their shares, the shares in its tooltip), a second card
the waits (present wait and run delay), and a table lists the busiest
threads, smoothed over 3 s and sorted lazily so rows only move when a thread
stays ahead for 2 s; the thread that presents the frames has a light blue
tint. The Core column names the CPU a thread last ran on, as P- or E-core
on hybrid CPUs; a thread whose core was throttled for temperature is
noted. The Busiest column gives the share of the last 30 s with frames
(exponentially weighted, each sample the same weight) in which the thread
was the busiest of the application at 90 % of a core or more, the rule of
the verdict "CPU · *thread*"; threads within 5 points of it share such a
sample, overlays get none, and samples in a gap without frames do not
count. The column adds up to at most 100 %, the rest is the time no thread
held a core. One thread with most of it is where the frames wait; a share
spread over several threads means the limit moves between them, and
speeding up one of them helps little. A CPU verdict while the CPU throttles gets "· CPU throttled
(thermal)", "(power limit)" or both: the package at its long or short term
power limit (RAPL PL1/PL2, within 3 %) counts as the second reason; the
verdict's tooltip gives the shares and the limits. Any verdict gets
"· VRAM full" while the video memory of the GPU the application renders
on is full: with the ogkm series, when its driver refused a VRAM
allocation in the last 2 s (`vidmem_alloc_fail` in
`/proc/driver/nvidia/vram_pressure`); with other drivers, at 97 % used.
The application's data then overflows into system memory, the GPU reads
it over PCIe, and the system memory it takes may push the rest into
swap: a game thrashing like that shows "I/O / memory stalls · VRAM
full". The tooltip gives the use and the refusals. Threads of the application at 90 % of a core or waiting
20 % of the time for one show red, with their thread id; as all warnings on
the Frames and Bottleneck pages, the colour stays at half strength for 5 s
after the condition ended and then fades back over 2 s. A badge next to the
application choice on the Frames page and on the Frames card of the overview
shows the verdict; a click opens the page.

The Waiting card also shows, in purple, the share of time the
application's tasks stalled on I/O or memory, taken from the increase of
the pressure totals per sample rather than the kernel's 10 s averages; its
tooltip and the verdict's tooltip give the cgroup's and the system's values
side by side. The thread table shows major page faults per second (reads
from disk, e.g. of memory that was swapped out or of mapped files) and,
where the kernel counts it (`sysctl kernel.task_delayacct=1`), the time
each thread waited for block I/O.

Limits: a thread that spins while it waits (some engines and drivers do)
looks busy; with SMT two busy threads may share a core and both look below
100 %; a GPU running at low clocks looks less busy than it would at full
clocks, so with a limiter the GPU share is not what it would be without.
The thresholds are constants in `src/bottleneck.h`.
