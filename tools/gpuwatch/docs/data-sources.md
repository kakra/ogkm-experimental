# Data sources

gpuwatch finds the GPUs through their DRM cards (`/sys/class/drm/card*`,
with the PCI device and its driver) and the hwmon devices named `nvidia`
(also without nvidia-drm), and names them from `pci.ids`. It shows the GPU
chosen last time (`gpu` in `gpuwatch.conf`), else the first it can read,
discrete before integrated; with several GPUs a drop-down list in the
header chooses another. gpuwatch records every GPU it can read all the
time, at the same rate, and keeps a view for each, so another GPU shows
at once with its history, on the same page. For an NVIDIA
GPU it reads the hwmon device of the ogkm series, with the labels of its
hwmon patch:

| File | Shown as |
|---|---|
| `power1_input`, `power1_cap` | Power, with the cap as range |
| `freq1_input` (label `gpu`), `freq2_input` (label `mem`) | Clocks |
| `temp1_input` (label `gpu`), a `temp` with label `mem` if present | Temperature |
| `gpu_busy_percent`, `mem_busy_percent` | Utilization |
| `mem_info_vram_used`, `mem_info_vram_total` | Memory (VRAM) |

The ogkm series also adds `/proc/driver/nvidia/vram_pressure` and
`/proc/driver/nvidia/fix_hits`; their counters are summed per file and shown
as Driver events. The Driver events page also lists each counter left of
its table, with its total since the driver was loaded, its events of the
last 10 s, its bytes and the time of its last hit (the counters at 0 in a
line below), and the crosshair's tooltip names the counters behind the
events at that time. The GPU name, device minor, VBIOS and driver version come
from `/proc/driver/nvidia/gpus/<pci-address>/information` and
`/proc/driver/nvidia/version`. The PCIe link badge reads
`current_link_speed` and `current_link_width` of the PCI device in sysfs.

NVML is optional: gpuwatch loads `libnvidia-ml.so.1` at run time with
`dlopen` (no build dependency) and reads it in a thread of its own, every
250 ms: clock event reasons, performance state, the PCIe byte counters
(field values 197/198, falling back to the sampled throughput query), the
utilization of the video engines (NVDEC, NVENC and, where the GPU has
them, NVJPG and the optical flow accelerator: the mean of the driver's
own samples of the last second, `nvmlDeviceGetSamples`, which it takes
every 200 ms on the RTX 3080 Ti; reading only the latest every 250 ms
counted some twice and missed others, and the samples themselves jump
under a steady load, a 4K AV1 video at 25 fps ran 4 5 0 4 0 4 4 0 5 …),
the processes that used the GPU since
(`nvmlDeviceGetProcessesUtilizationInfo`; their shares are whole
percent of that time, so a longer interval rounds a little use to 0),
and once a second the fan speeds and the PCIe replay counter.

The Video card has the decoder and the encoder; it shows while one of
the video engines works and for half a minute after, as for Intel. Its
page has NVJPG and the OFA in the table too, and left of it the processes
the video engines work for, with their share of each engine and of the
SMs (3D/compute), smoothed over a few seconds and in an order that
changes only when a process is clearly ahead for a while, as in the
Bottleneck page's thread list. NVML has a sample of a process only now
and then where it uses the engines little (a video in Chrome: gaps of
up to 8 s), so a process stays listed for 10 s after its last sample
that used a video engine. NVML names processes by PID,
also those whose fdinfo only root may read (KWin); their names come from
`/proc/<pid>/comm`. Processes of other users were not tried.

An Intel GPU (i915 or xe) has no hwmon device when it is integrated; its
values come from the DRM card:

| Source | Shown as |
|---|---|
| i915 `gt_act_freq_mhz`, xe `tile0/gt0/freq0/act_freq` | Clocks (GPU) |
| i915 `power/rc6_residency_ms`, xe `tile0/gt0/gtidle/idle_residency_ms` | Utilization (GPU): the share of time the GT was out of RC6 |
| RAPL zone `uncore` (`/sys/class/powercap/intel-rapl:0:N`), integrated GPUs only | Power (GPU) |
| `drm-resident-*` of the GPU's clients in `/proc/<pid>/fdinfo/<fd>` | Memory (GPU): the memory its clients hold |
| i915 `drm-engine-render` of the clients, same files | Utilization (Render): the render engine's busy time |
| i915 `drm-engine-video`, `drm-engine-video-enhance` | Video: the video engines' busy time, and the processes they work for |

Time out of RC6 is time awake, not the engines' busy time: a GT that keeps
the display fed or waits briefly counts as awake. The engines' busy time
for the whole system is in the i915 PMU, which perf opens only for root or
with `kernel.perf_event_paranoid` at 0 or below. gpuwatch takes what i915
accounts per client in the fdinfo instead, which needs no privilege: the
time each engine class worked for a client, summed over the user's
processes once a second, as a share of that second (of all engines of
the class where there are several). The Utilization card has the render
engine (3D, compute, compositing) as its third value. The Video card and
page have the video engine (decoding and encoding; i915 does not tell
them apart) and the video enhancement engine (deinterlacing, denoising,
colour conversion and scaling), the page also the render and the copy
engine (the blitter) in its table and, left of it, the processes the video
engines worked for in the last second: a player or browser listed there
decodes or encodes in hardware. The card shows while a video engine
works and for half a minute after. A client of another user is not
seen, nor one the kernel keeps to root (the compositor, see above), so
their work is missing from the shares; xe counts cycles under
other keys and has no engine values yet.
The uncore zone needs a kernel with `CONFIG_POWERCAP` and
`CONFIG_INTEL_RAPL`, and is readable by root only like the package zone
(see [CPU power and the udev rule](building.md#cpu-power-and-the-udev-rule)); the
header's tooltip says why the GPU power is missing. An integrated GPU has
no temperature and no memory of its own; what the Memory card shows for
it is the memory of its clients, the resident pages of their buffers
summed over the clients (each counted once by `drm-client-id`). It is
part of the RAM, and of what the card shows as RAM used, and has no
total. A buffer shared between clients (a window's, held by the
application and the compositor) counts for each, so the sum is an upper
bound, and pages swapped out are not in it. Only the user's own
processes are seen, as the fdinfo of other users' is not readable, and
of those not the ones the kernel keeps to root: a program with file
capabilities or one that made itself undumpable. KWin is one
(`cap_sys_nice` on `kwin_wayland`), so on a Plasma desktop the
compositor is missing from the memory and from the engines' busy time,
and it is a large part of both: on the test system `intel_gpu_top`,
as root, had KWin as the client with the most memory, and the render
engine at 65 % where gpuwatch had 30 to 44 %. The cards say "without
kwin_wayland" under such a value, and the Video page lists every
process of the user it could not read. Reading them takes root or
`CAP_SYS_PTRACE`; gpuwatch does not ask for either. Further,
the kernel has to write the memory keys (i915 on recent kernels); else
the card shows the RAM alone. gpuwatch itself, not its Vulkan layer,
looks through the processes' file descriptors for DRM devices every 2 s
(15 to 45 ms for 640 processes on the test system) and reads the ones
it found again in between, once a second, in a thread of its own. NVML, the PCIe throughput and the
P-state are NVIDIA only.

An AMD GPU (amdgpu) is **experimental**: its support is written from
sysfs dumps, an RX 9060 XT's (a user's, idle and under load) and a
Steam Deck's (Van Gogh APU, idle and in a game), and tested against
copies of them (`--sys`), but gpuwatch has not run on AMD hardware yet,
neither on a Radeon nor on the Deck. Its values come from the GPU's
hwmon device, its PCI device directory, the binary table `gpu_metrics`
and the clients' fdinfo:

| Source | Shown as |
|---|---|
| hwmon `power1_average` (or `power1_input`), the PPT, and `power1_cap` | Power, with the cap as range (discrete GPUs) |
| `gpu_metrics` (format 2) GFX and socket power, hwmon `power1_cap` | Power (APUs): the GFX block as the GPU, the whole chip as APU, the cap as the APU's |
| hwmon `temp*` labels `edge`, `junction`, `mem` | Temperature: edge as the GPU's, the hotspot in its tooltip, memory |
| hwmon `freq*` labels `sclk`, `mclk`; on APUs `gpu_metrics`' uclk; `pp_dpm_sclk` | Clocks; the highest GPU clock for the bottleneck rules |
| `gpu_busy_percent`, averaged over a second; `mem_busy_percent` | Utilization |
| `mem_info_vram_*`; on APUs plus `mem_info_gtt_*` | Memory (VRAM; on APUs the carveout and GTT together) |
| `drm-engine-gfx`, `-compute`, `-dec`, `-enc`, `-jpeg`, `-dma` of the clients' fdinfo; `vcn_busy_percent` | Utilization (Render), Video and its processes, the copy engine |
| `gpu_metrics` `indep_throttle_status` (format 1.3 and from 2.2 on) | Clock event reasons |
| hwmon `pwm*` | Fans, as % of `pwm*_max` |

`gpu_metrics` is a struct of the kernel's `kgd_pp_interface.h`; gpuwatch
knows the layouts consumer GPUs write, 1.0 to 1.3 (discrete, Vega to
RDNA4) and 2.0 to 2.4 (APUs, Raven to Van Gogh). Format 2 marks a GPU as
integrated: an APU is not on the root bus (the Deck's is at 04:00.0
behind 00:08.1), so the bus does not tell. Its busy shares are not used,
as their unit depends on the firmware (% on the Deck, 0.01 % on Renoir).
`gpu_busy_percent` is the firmware's share of the moment on the Deck,
jumping between 34 and 100 % under a steady load, hence the average.
On an APU `power1` of hwmon is the whole chip's PPT, CPU included (9.3 W
on the Deck in a game, of which the GFX block drew 4.9 W), so the GPU's
own power comes from `gpu_metrics`. An APU's VRAM is a carveout of the
RAM (1 GiB on the Deck) that games fill and then go on in GTT, RAM the
GPU maps: shown alone, a full carveout would look like full video
memory. amdgpu writes `drm-engine-dec`, `-enc` and `-jpeg` into a
client's fdinfo only once it used them, and has no
`drm-engine-capacity`: 100 % is one ring's time. `vcn_busy_percent`,
where the kernel has it, counts the codec for all processes and takes
the Video card's value; the processes still come from fdinfo, with the
same limits as for Intel (only the user's own, not KWin or gamescope).

The CPU comes from sysfs: on Intel the package and core temperatures
from the `coretemp` hwmon device, on AMD `Tdie` (else `Tctl`) and the
hottest `TccdN` from `k10temp` or `zenpower`; thermal throttling (Intel
only, AMD has no counters there) from
`/sys/devices/system/cpu/cpu*/thermal_throttle` (the share of time the
package and the most throttled core were held back), the clocks from
cpufreq (`scaling_cur_freq`), the package power from the RAPL energy
counter (root only by default, see
[CPU power and the udev rule](building.md#cpu-power-and-the-udev-rule)), and P- and
E-cores of hybrid CPUs from `/sys/devices/cpu_core/cpus` and
`cpu_atom/cpus`.

The system's memory comes from procfs: used is MemTotal less
MemAvailable (without the caches the kernel can drop), the page cache is
Cached + Buffers less Shmem; the Memory card's cache note turns yellow
while evicted cache pages come back at 1000 a second or more
(`workingset_refault_file` of `/proc/vmstat`: the cache is too small),
its swap note while swap grew over the last 10 s. The Memory page charts
used, page cache, dirty and writeback, free, swap, refaults, memory
pressure and major faults, one quantity per chart, with health tiles:
fragmentation (the share of free memory in blocks smaller than 32 KiB,
the kernel's costly order 3, in the Normal zone of `/proc/buddyinfo`;
yellow while the zone's free memory is below its low watermark in
`/proc/zoneinfo`, red below min or without any free block of 32 KiB or
more, when allocations reclaim or compact themselves; a note when no
2 MiB block is left for huge pages; the block sizes and watermarks in
the tooltip; with several NUMA nodes all of it for the node worst off,
which the tooltip names, as a sum would hide a node without free blocks
behind one with plenty; it is how free memory is split, not the chance
of a given allocation),
compaction stalls and THP fallbacks per second (yellow above 0), refaults
and memory pressure. Beside the tiles, as on the VRAM map page, a flat
histogram gives the MiB free in blocks of each size of the same zone and
node, from 4 KiB to 4 MiB with 4 KiB pages; the tooltip over a bar gives
the number of blocks. The buddy allocator counts no larger block, so
free memory in larger pieces counts as several blocks of the largest
size, which the histogram says. As the warnings on the Frames page, a tile's colour
stays at half strength for 5 s after the condition ended and then fades
back over 2 s; red fades into yellow while that still holds. Below the
charts, one table lists the memory's use in three groups, System, GPU
and NVIDIA driver, with their figures in the same columns, and a second
one beside it how the memory holds up ("Pressure & health"). The NVIDIA
driver's group folds away with a click on its heading; gpuwatch keeps
that for the next start. The totals of RAM and video memory are in the
Memory card's header, not in the table.

With the ogkm series, `/proc/driver/nvidia/sysmem` adds the NVIDIA
driver's own system memory to the Memory page's NVIDIA driver group: in use by
caching type, in its page pools, in its reserve of free pageblocks and in
its arena for small allocations (held and used). A "Driver sysmem" tile
shows the total in use with the pools and the uncached cap; its details
give the reserve against its target and its part from CMA, and the
arena against its limit. The counters of `vram_pressure` that record a
success of these paths (`sysmem_block`, `sysmem_arena` and their
relatives, `page_pool_trim`) are listed on the Driver events page, but
do not mark the VRAM pressure strip or light the VRAM LED.

With the ogkm series, the video memory map of each GPU in
`/proc/driver/nvidia/gpus/<pci-address>/` (`vidmem_layout`,
`vidmem_bitmap`, `vidmem_stats`) is read once a second, the whole
bitmap in one read, whether a page shows it or not, so that its series
are complete: the free memory from `vidmem_stats`, the largest free run
of 64 KiB frames from the bitmap, and the fragmentation, the share of
the free memory outside that run. On a 12 GiB card a read holds the
driver's PMA spinlock for about 12 µs in all; reading and decoding take
about 1 ms. `/proc/driver/nvidia/pma_contig_fail` is read with every
sample for the contiguous allocations that fragmentation refused
(`frag_fail`). `/proc/driver/nvidia/pma_latency` (version 1, all GPUs
together) is read once a second: per phase of a PMA allocation (lock
wait, search, scrub wait of allocations that succeeded or were refused,
the whole allocation succeeded or refused) the counts per time bucket
since the module was loaded, the buckets' bounds in `bounds_ns`. Rows
are read by name, unknown ones and those of another length are left
out; gpuwatch keeps ten minutes of reads and shows the differences over
the last minute, starting again after a module reload. Only layout
version 1 is read.

The system's fans come from all hwmon devices besides the GPU's, such as
the board's Super I/O chip (`nct6798`, `it87`). Their channels have no
fixed meaning, so a fan is named by its label or as "nct6798 fan2", never
as the CPU fan; it shows once it turned during the session and stays,
also when it stops; unconnected channels read 0 and never show. They are
read once a second, with the board's and the drives' temperatures, in a
thread of their own: a drive's temperature is a command to the drive
(NVMe, SMART through `drivetemp`) and takes milliseconds, which would
stall the window. `~/.config/ogkm/gpuwatch-sensors.conf` names fans,
and shows them from the start or hides them (the Settings page writes
it, keeping comments and entries of sensors not present):

```
fan.nct6798.fan2 = CPU
fan.nct6798.fan3 = Front
fan.nct6798.fan3.show = always
fan.nct6798.fan7.show = hide
```

Where several hwmon devices have the same name (two NVMe drives, one
drivetemp device per disk), their chip in these keys carries the device:
`nvme@nvme0`, `drivetemp@sda`; drives show their model as name.

The Fans page's temperature reference has a chip per group: Chips (GPU,
CPU package, the CPU's PECI reading), Board (the Super I/O's inputs
whose first reading lies between 10 and 120 °C; unconnected ones read
such as -1 or 6 °C) and Drives (NVMe, drivetemp). The same file names,
hides or regroups sensors:

```
temp.nct6798.temp2 = CPUTIN
temp.nct6798.temp6.show = hide
temp.nct6798.temp7.group = chips
```

The cooling figures (experimental, see the Temperature page) measure the
temperature rise of CPU and GPU over the air their coolers draw in. Which
board input sits in that air depends on the board and the case, so
gpuwatch never guesses it: the Settings page's Cooling section names it in
the same file, and without it the figures are off.

```
cooling.intake = nct6798.temp4
```

With it the Temperature page has two more reference charts, ΔT and
Thermal resistance, each with a line for the GPU and the CPU package, and
a Cooling table of their statistics; an amber "*" after a chart's title
marks it as experimental, its tooltip explains it:

- **ΔT** is the temperature over the intake air, T − T_intake, in K. It
  needs no load. Its axis starts at 0 K and reaches below only where a
  value does, with a line at zero: a negative ΔT points to a wrong
  intake sensor.
- **Thermal resistance** is R = mean(ΔT) / mean(P) over the last 60 s,
  both weighted by the time each sample stands for, in K/W, from the CPU's RAPL package power and the GPU's board power.
  It shows once the minute's mean power reaches 20 % of its limit (the
  CPU's PL1, the GPU's power cap) and stays until that mean falls below
  15 %, else the line has a gap; a short drop, as a game's CPU power has
  now and then, does not interrupt it, nor does a load that hovers near
  the threshold. Without a known limit there is none. Fan curves and
  the heat capacity of cooler and loop shift it, so it compares a setup
  with itself under similar load, not one cooler with another.

Detail pages remember their chosen reference in `gpuwatch.conf`.

A board sensor that reads wrong is corrected in its chip, not in
gpuwatch, so that every program sees the same value:
[docs/board-sensors.md](board-sensors.md) shows where and how.

PipeWire's audio graph comes from its profiler, the source pw-top reads
too (`module-profiler`, loaded by PipeWire by default). gpuwatch connects
as an ordinary client in a thread of its own and takes, for each cycle
of each driver (the device that clocks a graph), its quantum and rate,
its delay and its xrun counter, and for each node the driver drives the
times it was signalled, woke up and finished, from which come its wait
and busy time, as in pw-top. The graph's time is from the driver's
signal to the last finish of the driver and the followers that run in
step with it; over the quantum it is the share of the buffer's reserve
the cycle used, at 100 % the graph was late. Xruns are counted apart:
a driver's (the device's buffer ran empty or full) and a follower's (it
had not finished when the next cycle began). Between two samples
gpuwatch keeps the busiest cycle and every xrun, not just the last
values. Names come from the registry and the nodes' properties
(`node.name`, `node.description`, `application.name`,
`application.process.id`, `media.class`). The counters a node has when
gpuwatch first sees it are not counted.

The Audio card shows the used reserve of the busiest driver, its peak of
the last 10 s as the value and the xruns of the last minute under it; it
shows while a driver cycles and for half a minute after. Its page has
the reserve as a band of the cycles per sample, and in its table the
xruns of drivers and followers, so a dragged range says the peak reserve
and the xruns in it. Left of the table the drivers are listed with the
nodes they drive under them, as in pw-top: quantum, rate, wait, busy,
B/Q, the graph's share of the quantum and the xruns since gpuwatch
started, red for 10 s after an xrun. Long node names are shortened in
the middle.

The display outputs come from the kernel's DRM drivers, not from the
compositor: every 2 s a thread of their own opens each `/dev/dri/card*`
read-only and asks libdrm for the CRTCs and connectors (the connectors'
current state, without probing the monitors). An output is a connected
connector with an active CRTC; its refresh rate is computed from the
mode's pixel clock and totals as the kernel does it, so 59.94 Hz is not
rounded to 60. The connector property `vrr_capable` says whether the
monitor can do VRR, the CRTC property `VRR_ENABLED` whether VRR is on
now; KWin switches it on with its policy "automatic" only for a
fullscreen game. gpuwatch does not become DRM master: where it would,
on a card no compositor drives, it drops that at once. The cards belong
to the group `video` on most systems, or the session's ACL gives access.

The output an application presents on is, in this order: the one
output with VRR on, the one whose mode has the swapchain's size, the
only output there is; else it is unknown. Where several outputs have
the swapchain's size (or, with none of its size and none with VRR on,
all of them) and they share the refresh rate (within 0.5 %) and the VRR
state, it does not matter which one it is: the target is the same, and
gpuwatch names them together ("DP-2 or DP-3, 3840×2160 at 60.00 Hz, VRR
off"). Where they differ, gpuwatch asks KWin, at most every 5 s while
the Optimize page or the tooltip needs it: a script loaded over D-Bus
reports the output the application's window is on (a fullscreen window
of the process, else its largest), by connector name. Without KWin the
output stays unknown. The tooltip of the Frames
page's application choice names the output with its refresh rate and
VRR state and why it is that one, or why none could be told.

The kernel's clock source is read once, when the Optimize page is first
drawn, from `/sys/devices/system/clocksource/clocksource0`
(`current_clocksource`, `available_clocksource`). On x86 the page notes
a source other than `tsc`: Wine and Proton answer `QueryPerformanceCounter` through
`clock_gettime`, which is fast and fine-grained only with the TSC.

Without a source, the parts that need it are left out and the rest works:

- **No GPU source** (no GPU, a driver gpuwatch cannot read, or NVIDIA
  without the ogkm hwmon device): the cards show the CPU and the RAM
  alone; the header's tooltip says why.
- **No `vram_pressure`/`fix_hits`:** no Driver events card or LEDs.
- **No video memory map** (a driver without the files, another layout
  version, or a GPU other than NVIDIA): no VRAM fragmented and
  Fragmentation failures rows in the strips.
- **No NVML:** no clock event reason LEDs and strips, no performance state,
  no PCIe, Fans and Video cards; the status bar says "NVML unavailable" and its
  tooltip says why. The PCIe link badge still works. On AMD GPUs the reasons,
  fans and Video come from amdgpu instead.
- **No PipeWire** (not built with libpipewire, not running, or without
  its profiler): no audio graph.
- **No display outputs** (not built with libdrm, no read access to
  `/dev/dri/card*`, or a driver without the VRR properties): refresh
  rate and VRR stay unknown, never guessed; the tooltip says why.
