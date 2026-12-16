# gpuwatch

gpuwatch is a live monitor for NVIDIA GPUs running the driver with the ogkm
patch series. It charts the sensors that the series exposes through hwmon,
the diagnostic counters it adds (`vram_pressure`, `fix_hits`), and, where
available, NVML data such as clock event reasons, PCIe traffic and fans. It
is meant for watching what the driver does while a game or a desktop runs,
and for screenshots in bug reports. With its Vulkan layer it also shows the
frame rate and frame times of games next to the sensors. Intel GPUs (i915,
xe) show with what sysfs offers for them, and without a GPU source the CPU
and the RAM still show. What changed is listed in the
[changelog](CHANGELOG.md).

![gpuwatch overview, dark colour scheme](docs/gpuwatch-overview-dark.png)

## Features

- **Logarithmic time axis.** Each chart shows the last 15 minutes. The last
  seconds keep one bucket per sample; older samples are merged into ever
  wider buckets (min, max, mean), so short spikes stay visible. The store
  keeps about an hour.
- **Overview and detail pages.** A sidebar switches between the overview of
  all cards and one detail page per card, in three groups with a little
  room between them: what an application does (Overview, Bottleneck,
  Frames), the GPU (Utilization, Clocks, Power, Temperature, Fans,
  Memory, PCIe, Video, Driver events) and the system (CPU, Audio); Video
  only where the GPU reports its video engines, Audio only where gpuwatch
  is built with PipeWire. The overview's cards go by
  category, each with one quantity on one axis and the GPU and the CPU as
  two lines: Power, Clocks (GHz), Temperature, Utilization, Memory (video
  memory and RAM used, GiB), Driver events, PCIe, Fans and, while it has
  something to show, Video (the video engines, while one works), Audio
  (PipeWire's graph, while a driver cycles) and Frames (while an
  application presents); in as many columns, up to three, as the
  cards fit beside each other, then as few as give the same number of
  rows (four cards 2 + 2, not 3 + 1), and more than three where the rows
  don't fit the height and the width allows it; so a maximized Full HD
  window shows them all and the overview never scrolls sideways. The header names the GPU
  and under it, smaller, the CPU (with P- and E-cores); the product's name in the middle. A detail page shows the card's
  chart in large, a table of min, max and mean over the last 10 s, minute
  and quarter hour (a row turns green while its quantity gets better, red
  while it gets worse: the 10 s and 1 min means on the same side of the
  15 min mean, by more than 10 % and a least change per unit; after a
  trend its colour fades back over 30 s, the other colour comes at once; a figure
  that changes lights up briefly, at most every 5 s), and a reference chart of a related sensor on exactly the
  same time axis (for example GPU clock under Power); chips switch between
  the reference options. The Power page's table also has the energy of
  each source since gpuwatch started (J, Wh, kWh), summed from every
  sample: the GPU's board power and the CPU package from RAPL, only what
  these measure, not the power at the wall. Where the RAPL counter is
  closed, the CPU's cell says "not readable", its tooltip why. Its
  references include the Energy per frame chart of the Frames page, and
  a range's summary on it has the energy of each source in the range with
  its mean power, and the energy per frame as on the Frames page.
- **State strips.** In the main chart's card of a detail page, under its
  time axis as on the Bottleneck page, thin bands show
  the clock event reasons (Power, Clocks; only the thermal ones on
  Temperature) in a row per kind (see below), the performance state (Clocks, Utilization) and the PCIe
  link generation (PCIe). On the Memory page an event strip shows a row
  for `vram_pressure` (VRAM pressure) and one for `fix_hits` (Driver
  fixes), marked where their counters counted, the stronger the more
  events (on a logarithmic scale up to the most in view, so a single one
  stays visible). The colour is that of the most severe counter in the
  time: orange-red for refused allocations and maps, amber for
  fallbacks, retries and failed unmaps, yellow for back-offs; the fixes
  in their teal. The tooltip gives the number per counter. It replaces
  the page's Driver events reference chart, whose place PCIe RX and
  Utilization take. Every detail page and the Bottleneck page end
  their strip with a row of PipeWire's xruns, marked as the event rows
  are, in the time base of every other row, so an audio dropout lines
  up with what else happened: orange-red where a driver had one (the
  device's buffer ran empty or full), amber where only nodes it drives
  were late; the tooltip names the nodes. A strip has a row for each
  state its source supports, empty where it has nothing in view, so a page keeps its
  layout; a state without a source (a reason the GPU does not report, a
  counter file the driver lacks) gets no row.
- **Crosshair.** On a detail page, the mouse over a chart or strip draws a
  vertical line in all of them. Over a chart a tooltip lists the age and
  the values of all series at that time; over a strip it lists the strip's
  states, each with a small LED (a filled circle in its colour where it
  was active at that time, else an empty one) and its share, and follows
  new samples in place while the mouse rests.
- **Range summary.** Dragging over a detail page's chart or strip, or
  over the Bottleneck page's charts and verdict strip, marks a time
  range and opens a window with its summary: min, max and mean of each
  of the page's series in the range, the events of counters, and
  what the state strip held (the share of each state, the range of
  P-states, the events of each counter). The range is a band on the
  page, numbered and coloured like its window, for as long as the window
  is open; several can be open at once, from several pages. It stays at
  the same offsets before now and follows the data; the pin holds its
  times of day instead, and the band moves left with the data. The pencil
  edits the range exactly, as offsets (`−2:00 min` … `−30 s`) or, pinned,
  as times of day, so several windows can cover the same range. The
  tables are those of the detail pages. The windows are ordinary windows,
  not tool windows, which KWin hides while another application has the
  focus. On the Frames page the window also says what a frame cost in
  the range: joules per frame of the GPU (board power), of the CPU
  package (RAPL) and of both, and its inverse in fps per watt. It is the
  energy over the time with frames divided by the frames in it, not a
  mean of momentary values, so a minute at 30 fps weighs as much as its
  frames; where the frames or a power have a gap, that time counts for
  neither. Without the CPU's power (no RAPL zone, or its counter not
  readable) the GPU's row stands alone with a note why; without frames
  in the range there is no table. The same table is in the summary of a
  range on the Power page.
- **State LEDs.** Under their sidebar entries, small LEDs with written-out
  names (Power limit, HW slowdown, Thermal, Fan stopped …) for the NVML
  clock event reasons (Power, Clocks, Temperature), the CPU's thermal and
  power limits (CPU), a stopped fan (Fans), `vram_pressure` and `fix_hits`
  (Driver events) and an application presenting with the layer (Frames).
  An LED glows on for 5 s after its condition ends, and its tooltip gives
  the share of the last minute it was active. Reasons GeForce cards
  practically never report show once they were on, with the next layout,
  when their entry has grown for them. Where the sidebar is
  short, routine LEDs (idle, held clocks, reliability, the layer, the fix
  counter) give way, a minute after they were last active at the
  earliest; critical ones never do, and the sidebar scrolls only then.
  The layout waits while the mouse is over the sidebar and changes at most
  every 3 s. A chip "+N active" above Settings points to lit LEDs out of
  sight; a click scrolls there. The sidebar collapses to its icons in a
  window narrower than 1200 px; the emblem left in the header (in the
  colour of the GPU's vendor) is a toggle that keeps it expanded while
  down, with a glow of that colour around it then (also under Settings →
  Appearance). With
  the sidebar collapsed, each icon
  shows up to three small LEDs of its lit states (critical first) and
  lists all of them in its tooltip.
- **Status bar.** Alarm pills only while something is critical, glowing
  on for 5 s: HOT (the GPU at 90 °C or throttled for temperature, the CPU
  at 95 °C or throttled a fifth of the last minute), FAN, POWER (the
  GPU's hardware slowdown or power brake), PCIe (the link below its
  maximum under load), VRAM (refused allocations) and XID (no source
  yet). With several GPUs, the HOT, POWER and PCIe alarms of a GPU not
  shown get a pill of their own with its name ("GPU 0 HOT", "iGPU
  PCIe"); a click shows that GPU. On the right the data sources and gpuwatch's own CPU use; a
  source that is there but closed to gpuwatch (the CPU power's RAPL
  counter readable by root only) has a red LED, says why in its tooltip
  and opens the Settings page there on a click. Badges in the header
  show the performance state and the PCIe link.
- **Values.** Cards with two series show both values with a small key
  (line swatch and name), the sources per device under the title and
  limits or totals in a small line under a value (power cap, PL1, "of 31 ·
  cache 16 · swap 9.9"). Pointing at a value dims the other series. Each
  series has a 10 s average line (switched on the Settings page), the
  figure is in the value's tooltip. Where a chart has two axes, their
  labels take the colours of their lines. Shown
  numbers are smoothed over about a second; charts and statistics use the
  raw values.
- **Colours.** Each quantity has one colour on every page: in its value
  and key, its line, the state strips and the sidebar. A kind of quantity
  has a family of hues: power yellow, temperatures orange to pink, clocks
  blue to violet, busy green, fans cyan, memory violet to orchid, pressure
  rose, PCIe sand, video teal, frames lime. The GPU takes the family's
  main tone, the CPU a tone of its own within it (CPU power amber, CPU
  temperature pink, CPU clock violet, CPU busy yellow-green), so both
  read apart on one card. The system's fans and board sensors keep a
  colour of their own outside these families. Routine clock reasons
  (idle, ...) are a light grey-blue; yellow and red in tables, tiles
  and status dots are warnings, not quantities.
- **Appearance.** Light, dark or automatic colour scheme; own title bar with
  rounded corners (optional); the redraw rate (1 Hz, 4 Hz, 30 fps, 60 fps)
  is a menu; sampling always runs at 4 Hz. A corner ornament (280 px
  high, scaled from the drawn original) in the
  window's top right and a line under the header in the colour of the
  shown GPU's vendor (green, red or blue; no vendor's marks), behind the
  header and the cards (through which it shines faintly, blurred as
  frosted glass), with a slight cast of that colour over the
  window's background and the cards' frames (not the sidebar and the
  charts); it fades into the next GPU's on a switch; off on the Settings
  page.
- **Screenshot button.** Saves the current page as PNG at full resolution,
  with a footer naming GPU, driver and time, and copies it to the clipboard.
- **Frames.** With the gpuwatch Vulkan layer loaded, a Frames card shows
  the frame rate and frame time of the newest Vulkan application, DXVK and
  vkd3d-proton games included, and a Frames page charts the frame time
  with the GPU time per frame (the frame rate under it as reference) and
  shows the 1 % and 0.1 % low
  (the frame rate of the 99th and 99.9th percentile frame time; the latter
  from 1000 frames in the window on), the slowest frame, the GPU time per
  frame with the frame rate it would allow, and the busiest thread of the
  application (see
  [Frame data](#frame-data-vulkan-layer)). A reference chart, Energy per
  frame, follows what a frame costs: joules per frame of the GPU's board
  power, the CPU package (RAPL, where readable) and their sum, each over
  the last 10 s like the other figures of the page, as energy over the
  frames; a gap while no frames come.
- **CPU.** The Temperature and Power cards show the CPU package next to
  the GPU, the Fans card the system's fans next to the GPU's. A CPU page
  charts the package temperature with the mean clock, the hottest core,
  the package power and the fans, with a strip of thermal throttling of
  the package and the cores; LEDs light while it throttles for
  temperature (CPU THERM), while it runs at its power limit (CPU PWR), and
  while a fan that turned before stands with the CPU at 70 °C or more
  (FAN).
  Intel only for now (see [Data sources](#data-sources)).
- **Keep above.** A pin button keeps the window above others: on X11 and
  XWayland through the window manager hint, on Wayland under KWin through a
  KWin script over D-Bus, which also waits for a window KWin does not have
  yet (at a start under load); elsewhere the button is hidden.
- **Window geometry.** The window comes back with the size, position and
  maximised state it had at the last end. On X11 and XWayland Qt keeps
  them; on Wayland under KWin a KWin script that stays loaded while
  gpuwatch runs moves the window to its kept position and reports the
  position back over D-Bus, since a Wayland client neither learns nor sets
  it. A kept position that is no longer on a screen is left to KWin.
  Elsewhere on Wayland only the size and the maximised state are kept.
- **Settings.** A page at the bottom of the sidebar, a form whose rows
  share one anchor, labels before it and controls after it, as in the
  desktop's settings: Appearance (the header's buttons, both ways in step,
  and the window frame), Sensors (every fan and temperature with its
  current value, a name, and buttons for when it shows and its group;
  entries of sensors not present are marked unknown and can be removed)
  and the Vulkan layer (its manifest, the protocol version, the
  applications presenting, and the programs it leaves out). On top, only
  while it applies, what needs doing: the CPU power's RAPL counter that
  gpuwatch can't read. A change applies and is saved at once;
  one that takes effect later says so next to it until it has. Until the
  page is left, a changed field has a button that takes it back to the
  value it had when the page was opened, and "Revert all" takes back
  everything; a removed entry stays struck out, to be restored.

## Data sources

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
(see [CPU power and the udev rule](#cpu-power-and-the-udev-rule)); the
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
[CPU power and the udev rule](#cpu-power-and-the-udev-rule)), and P- and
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
the tooltip),
compaction stalls and THP fallbacks per second (yellow above 0), refaults
and memory pressure. As the warnings on the Frames page, a tile's colour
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

The system's fans come from all hwmon devices besides the GPU's, such as
the board's Super I/O chip (`nct6798`, `it87`). Their channels have no
fixed meaning, so a fan is named by its label or as "nct6798 fan2", never
as the CPU fan; it shows once it turned during the session and stays,
also when it stops; unconnected channels read 0 and never show. They are
read once a second. `~/.config/ogkm/gpuwatch-sensors.conf` names fans,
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
  in K/W, from the CPU's RAPL package power and the GPU's board power.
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
[docs/board-sensors.md](docs/board-sensors.md) shows where and how.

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

Without a source, the parts that need it are left out and the rest works:

- **No GPU source** (no GPU, a driver gpuwatch cannot read, or NVIDIA
  without the ogkm hwmon device): the cards show the CPU and the RAM
  alone; the header's tooltip says why.
- **No `vram_pressure`/`fix_hits`:** no Driver events card or LEDs.
- **No NVML:** no clock event reason LEDs and strips, no performance state,
  no PCIe, Fans and Video cards; the status bar says "NVML unavailable" and its
  tooltip says why. The PCIe link badge still works. On AMD GPUs the reasons,
  fans and Video come from amdgpu instead.
- **No PipeWire** (not built with libpipewire, not running, or without
  its profiler): no audio graph.

## Clock event reasons

NVML reports why the GPU does not run at the clocks it could, as a bit
mask (`nvmlDeviceGetCurrentClocksEventReasons`). gpuwatch shows each bit as
an LED under the sidebar entries, in the strips on the Power, Clocks and
Temperature pages, and explains it in the LED's tooltip. Several bits can
be set at once; an LED glows on for 5 s after its bit clears.

The strips have a row per kind of reason, with the reasons the GPU
reports: Power (SW power cap, HW power brake, board limit), Thermal (SW
and HW thermal), Hardware (HW slowdown) and Routine (idle, applications
clocks, sync boost, display clocks, reliability). A row shows the
largest share of time one of its reasons was active, in the colour of
the most severe one: Power in the GPU power's yellow, Thermal in the GPU
temperature's orange, HW slowdown rose, Routine grey-blue; the strip's
tooltip names them with their shares.

| LED | Bit | Name | Meaning and when it lights |
|---|---|---|---|
| IDLE | 0x1 | GPU idle | Nothing runs on the GPU and the clocks drop to idle. Normal on the desktop, during loading screens and between bursts of work; with a game running it means the GPU waits for the CPU or a frame limiter. |
| APP | 0x2 | Application clocks | The clocks are held at the application clocks set with `nvidia-smi --applications-clocks`. Not used by current drivers on GeForce cards; seeing it means someone set them. |
| PWR | 0x4 | SW power cap | The driver keeps the clocks below what the load asks for, to stay within the power limit. Normal under heavy load at high resolutions; a lowered power limit makes it light earlier. With PWR lit the card is power-limited, not thermal- or voltage-limited. |
| HWS | 0x8 | HW slowdown | The hardware cut the clocks by half or more: temperature too high, an external power brake signal (e.g. from the power supply) or the fast trigger against overcurrent. NVIDIA notes it may also show briefly during P-state or clock changes, so a single blip means little; frequent or lasting HWS under load points to power delivery or cooling. |
| SYNC | 0x10 | Sync boost | The clocks follow a sync boost group of several GPUs (set with `nvidia-smi`). Not seen on a single desktop GPU. |
| STH | 0x20 | SW thermal | The driver lowers the clocks to keep the GPU and memory below their maximum operating temperature. Points to cooling: fan curve, airflow, dust, the memory temperature in particular. |
| HTH | 0x40 | HW thermal | The hardware cut the clocks by half or more because the temperature was too high. Should not happen with working cooling. |
| BRK | 0x80 | HW power brake | The hardware cut the clocks by half or more because an external power brake was asserted, e.g. by the power supply or the system. Points to the power delivery: supply, cables, connectors. |
| DISP | 0x100 | Display clocks | The clocks are limited by the current display clock setting. |
| BRD | 0x200 | Board limit | A limit of the board rather than the GPU, e.g. of the voltage regulators or the input power. Rare. NVIDIA names this bit without documenting its exact source. |
| REL | 0x400 | Reliability | The reliability voltage limit: the GPU runs at the highest voltage NVIDIA allows for longevity, so the clocks stop at the top of the voltage/frequency curve. Lights only under full, unlimited load, e.g. `vkcube` without vsync or a game without a frame limit that is not power-limited; not with a frame limit, vsync below the GPU's capacity, or while PWR holds the clocks lower. It means the GPU runs as fast as its curve allows. NVIDIA names this bit without further documentation. |

On AMD GPUs the reasons come from the firmware's throttle status in
`gpu_metrics` (`indep_throttle_status`, the kernel's `SMU_THROTTLER_*`
bits), sorted into the LEDs above: the power limits (PPT, SPL, fast and
slow PPT, PPM) as PWR, the regulators' current limits (TDC, EDC) and
APCC as BRD, the temperature limits as STH, VRHOT as HTH, PROCHOT as HWS
and the lifetime limit FIT as REL. Only these LEDs show, with tooltips
on what the firmware's bits mean.

Two further LEDs belong to the ogkm series rather than NVML:

| LED | Source | Meaning |
|---|---|---|
| VRAM | `/proc/driver/nvidia/vram_pressure` | Lights while a counter increases: refused video memory allocations, retries with smaller pages, fallbacks to system memory, failed maps. Frequent activity means video memory is full; the Driver events page shows which counters and how much, the Memory page's event strip when each counted. |
| FIX | `/proc/driver/nvidia/fix_hits` | Lights while a counter increases: one of the series' fixes took its path, i.e. a case happened that the unpatched driver would have handled wrongly. The Driver events page lists each fix, the LED's tooltip the latest. |

## Frame data (Vulkan layer)

The implicit layer `VK_LAYER_OGKM_gpuwatch` (`libVkLayer_ogkm_gpuwatch.so`)
records every `vkQueuePresentKHR` of an application into a ring in
`/dev/shm/gpuwatch-vk-<pid>-<n>`, one file per swapchain; gpuwatch reads
them. Per present it stores:

- when the present was entered; the distance to the previous one is the
  frame time,
- the time since the previous present returned, and how much of that the
  presenting thread was blocked in `vkAcquireNextImageKHR` and in fence,
  semaphore and idle waits,
- how long the present call took,
- which thread presented.

A frame runs from one present's entry to the next, so the time a frame
was blocked (the Bottleneck page's present wait) is the previous
present call and the waits since it returned, never more than the frame
took.

With FIFO (vsync) on NVIDIA nearly the whole frame is spent in
`vkAcquireNextImageKHR`; the Frames page shows that wait per frame. The
time between presents less these waits is no measure of work, though:
DXVK presents from its own thread, which waits for work outside of Vulkan,
and a frame limiter sleeps in the game's threads. So for the CPU side
gpuwatch reads the CPU time of the chosen application's threads from
`/proc/<pid>/task/*/` (`schedstat`, else `stat`) once per sample and shows
the busiest thread in % of a core, with its name, and the CPU use of the
whole application in cores. A thread near 100 % may be what limits the
frame rate; a game whose threads stay low waits for something else, the
GPU, vsync or its own limiter.

**Gaps.** While a game loads or hangs it may present nothing for
seconds. Up to a threshold the frame in flight counts as one (its time so
far is the frame time, the rate at most its inverse); beyond it the
application is in a gap: frame rate, frame time and GPU time have no
values (a hole in the charts, not a frame time that climbs), and the
frame that ends the gap is no frame of the medians, percentiles, lows
and the bottleneck's window, its time belongs to the gap. The threshold
is four times the median of the last 32 frame times, at least 1 s
(`FrameClient::kMinGapNs`), so a hitch shorter than that stays a slow
frame. The state strip of every page has a "No frames" row with the
share of each sample in a gap, in the same time base as the xruns of
PipeWire below it, and the Bottleneck page says "No frames" and since
when instead of a verdict.

**GPU time.** While gpuwatch reads a file (it writes a heartbeat into it),
the layer also measures how long the GPU works on each frame. It adds two
prerecorded command buffers to every submission with command buffers on a
graphics or compute queue: one writes a timestamp at the top of the pipe
first, one at the bottom of the pipe last. The submissions on the device
between two presents form a frame; its GPU time is the union of their
intervals, so work overlapping on several queues counts once. The results
are fetched a few frames later without waiting and written to a second ring
in the file. Submissions with device group masks or protected submissions
are left alone, and a frame with one of them gets no GPU time. Work on copy
queues (no graphics or compute) is not counted: it runs on the copy engines
beside the frame. A frame with more submissions than the query rings have
room for gets no GPU time either. The tooltip of the GPU time card counts
measured and incomplete frames and the submissions by what happened to them,
which tells why GPU time is missing. Without a reader nothing is added. With
one, `vkcube` at about 14 000 fps ran about 4 % slower; at a few hundred fps
the cost is far below that.

The Frames page shows the median GPU time over 10 s, its share of the frame
time ("GPU-limited" from 90 % on) and "GPU max (est.)", 1000 / GPU time.
That is what the GPU could render at the clocks it ran at: with vsync or a
frame limiter the GPU idles and clocks down, each frame takes longer, and
the estimate is low. The tile shows the clock and P-state it was taken at.

The layer costs two clock readings and one record per present, without
locks or system calls; with `vkcube` at about 17 500 fps the difference was
within the noise. A file is only created once a swapchain lived for 2 s and
120 presents, so launchers leave none. It is removed with the swapchain or
when the application exits; files of crashed applications are removed by
gpuwatch. Above about 16 000 fps the ring of 4096 records overflows between
two gpuwatch samples and frames are lost from the statistics.

gpuwatch only reads files of the layer's protocol version it was built
with. A running application keeps the layer it loaded, so after an
update it has to be restarted; until then the Frames and Bottleneck pages
name it and both versions instead of reporting no application. Files of
other versions are left alone, also those of crashed applications.

When an application ends, the Frames and Bottleneck pages stop at its
last frame and keep showing that snapshot (marked "(ended)" in the
application choice) instead of scrolling it out of the charts; the other
pages go on as before. Choosing an application that has already ended
shows its charts and, muted, the threads it had when it ended, but no
verdict; gpuwatch samples threads only of the application it follows,
so the table stays empty for a run it did not follow to its end.
Each run in the application choice keeps its Bottleneck charts while it
is listed: chosen away and back, a run shows what came before, with a
gap for the time it was not followed. An application chosen by hand
stays chosen while it runs; once it has ended, or when an ended one was
chosen to look back, the next application that starts is followed again.

**Trying it from the build directory**, without installing: the build
writes a manifest pointing at the built library into `build/layer/devel/`.

```sh
VK_ADD_IMPLICIT_LAYER_PATH=$PWD/build/layer/devel vkcube
```

For a Steam game, put the absolute path into its launch options:

```
VK_ADD_IMPLICIT_LAYER_PATH=/path/to/gpuwatch/build/layer/devel %command%
```

This works through the Steam Linux Runtime (pressure-vessel, tested with
`vkcube` in sniper): it passes the variable on, shares `/dev/shm` and the
pid namespace with the host, and makes the library path visible.

**Installed**, `meson install` puts the manifest into
`<prefix>/share/vulkan/implicit_layer.d/`, so every Vulkan application
loads the layer.

**Leaving applications out:** `GPUWATCH_LAYER_DISABLE=1` keeps the loader
from loading the layer. The layer itself leaves out launchers and their
browsers, which draw with Vulkan (directly or through DXVK) but are no
game, and gpuwatch:

- Steam: `steamwebhelper`, `steamwebhelper.exe`, `gameoverlayui`
- Stores: `EpicGamesLauncher.exe`, `EpicWebHelper.exe`, `GalaxyClient.exe`,
  `GalaxyClient Helper.exe`, `upc.exe`, `UbisoftConnect.exe`,
  `UplayWebCore.exe`, `EADesktop.exe`, `EALauncher.exe`, `Origin.exe`,
  `Battle.net.exe`, `LauncherPatcher.exe`, `SocialClubHelper.exe`
  (Rockstar), `2KLauncher.exe`, `Paradox Launcher.exe`, `dowser.exe`
  (Paradox)
- Games' own launchers: `EDLaunch.exe` (Elite Dangerous)
- Embedded browsers: `CefSharp.BrowserSubprocess.exe`,
  `msedgewebview2.exe`, `QtWebEngineProcess`, `QtWebEngineProcess.exe`
- Editors that present only on demand: `zed-editor`, `zed`, `lapce`,
  `neovide`
- Lock screens, logout dialogs and login greeters: `kscreenlocker_greet`,
  `ksmserver-logout-greeter`, `plasma-login-greeter`, `sddm-greeter`,
  `sddm-greeter-qt6`, `lightdm-gtk-greeter`, `slick-greeter`
- Desktop shells: `plasmashell`, `krunner`, `gnome-shell`
- `gpuwatch`

More can be listed in `~/.config/ogkm/gpuwatch-layer.conf`, and one of
the list above can be let in again with `allow=`. Names are matched case-insensitively against the process name
(`comm`, at most 15 characters) and the base name of `argv[0]` (the `.exe`
under Wine):

```
blacklist=SomeLauncher.exe
allow=EDLaunch.exe
```

`GPUWATCH_ALLOW=<name>` in the environment lets one program in whatever
the built-in list and the configuration say, e.g. a blacklisted shell
that should be measured after all. It names one program only: children
that inherit it stay left out unless they are that program.

32-bit applications (older games under Proton, 32-bit native games)
need the 32-bit build of the layer, see
[32-bit builds](#32-bit-builds).

## Bottleneck

The Bottleneck page (under Frames, with the same application choice) tells
what limits the frame rate of the chosen application. Every sample it looks
at the last second: the median frame time and its P95, the median wait of
the presenting thread in acquire, present and fences, the median GPU time,
and the busiest thread of the application with its run delay (time it was
ready but waited for a core, from `schedstat`). The rules, in this order:

| Verdict | Rule |
|---|---|
| GPU | The GPU was busy for at least 90 % of the frame time. Checked first: when the GPU works through the frame, the CPU side's waits are waits for it. Not where the GPU's highest clock is known (AMD, Intel), it ran below 80 % of it and its driver did not hold the clocks back (power, current, temperature): then it clocks down to a frame cap and the verdict is VSync / cap. The Steam Deck under a 40 fps cap was 86 % busy at 1040 of 1600 MHz. The threshold is a guess from that one measurement. |
| I/O / memory stalls | The application's tasks stalled on I/O or memory for at least 10 % of the time (pressure stall information of its cgroup, `io.pressure` and `memory.pressure`), and the frames show it: the longest frame at least twice the median, or at least 50 major page faults a second. Before the cap rules, as stalls explain bad frames that a cap does not. Where the application's cgroup is out of sight (gpuwatch in another cgroup namespace, e.g. a container), the system's pressure (`/proc/pressure/`) stands in and the verdict gets a "?". |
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
verdict gets a "?". Threads of overlays and capture layers (MangoHud, obs-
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
noted. A CPU verdict while the CPU throttles gets "· CPU throttled
(thermal)", "(power limit)" or both: the package at its long or short term
power limit (RAPL PL1/PL2, within 3 %) counts as the second reason; the
verdict's tooltip gives the shares and the limits. Threads of the application at 90 % of a core or waiting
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

## Building and installing

Needs Qt 6 (Core, DBus, Gui, Widgets; Test for the tests), meson and ninja;
the Vulkan headers for the layer (`-Dvulkan_layer=disabled` builds without
it); libpipewire 0.3 for the audio graph (`-Dpipewire=disabled` builds
without it). `-Dtests=false` leaves the tests out, e.g. for a package build. The
sidebar's test opens its window on Qt's `offscreen` platform, so the tests
need no display.

```sh
cd tools/gpuwatch
meson setup build
meson compile -C build
meson test -C build
./build/gpuwatch
```

To install for the current user, including the desktop file and the icon
(the compositor finds the window icon through `gpuwatch.desktop`, whose
`Exec=` names the installed binary with its full path, so it starts also
where `~/.local/bin` is not in the session's `PATH`):

```sh
meson setup --prefix ~/.local build-install
meson install -C build-install
```

Without Qt 6 or meson on the host, gpuwatch can be built and run in an
Arch Linux distrobox: see [docs/distrobox.md](docs/distrobox.md), which
also covers the Steam Deck.

### 32-bit builds

The Vulkan layer can be built for 32-bit x86 too, in a second build
directory with the cross file `cross/x86-linux-gnu.ini`, on a multilib
host with a 32-bit compiler runtime and the 32-bit `vulkan.pc` (Gentoo:
`/usr/lib/pkgconfig`). It builds only the layer (`-Dapp=false`) and puts
it into `lib/`. Both builds take `-Dmultilib=true`, which makes the
manifest name `<prefix>/$LIB/libVkLayer_ogkm_gpuwatch.so`: the Vulkan
loader keeps only one layer of a name, whatever the ABI of its library,
and `$LIB`, which dlopen() expands, lets the one manifest serve both.

```sh
meson setup --prefix ~/.local -Dmultilib=true build-install
meson setup --prefix ~/.local --cross-file cross/x86-linux-gnu.ini build-install32
meson install -C build-install
meson install -C build-install32
```

`$LIB` has to be what ld.so expands it to: `lib64` and `lib` on Gentoo
and others with that layout (the defaults here); with Debian-style
multiarch, set `libdir` to `lib/x86_64-linux-gnu` and
`lib/i386-linux-gnu` and adjust `pkg_config_libdir` in the cross file.

### CPU power and the udev rule

The CPU package power comes from the RAPL energy counter
(`/sys/class/powercap/intel-rapl:0/energy_uj`), the power of an
integrated Intel GPU from the zone `uncore` below it. Both need a kernel
with `CONFIG_POWERCAP` and `CONFIG_INTEL_RAPL`. Since CVE-2020-8694
("PLATYPUS") the kernel makes it readable by root only: its fine steps let
a process infer what other code works on, up to keys inside SGX enclaves.
Without access gpuwatch shows the CPU power as disabled: on the Power card,
with a red RAPL LED in the status bar and on the Settings page, each
saying why and what to do.

To let a group read it, build with the optional udev rule, which changes
the group of `energy_uj` and gives it read access when the zone appears:

```sh
meson setup -Dinstall_udev_rules=true -Drapl_group=video build
```

It goes to the udev rules directory (`<udevdir>/rules.d`, usually
`/usr/lib/udev/rules.d`), so this needs an installation as root. Only give
the group to users you trust with the side channel. A
`systemd-tmpfiles` line such as `z /sys/class/powercap/intel-rapl:*/energy_uj 0444`,
as some MangoHud setups use, makes it readable for everyone instead.

## Usage

Command line options:

| Option | Meaning |
|---|---|
| `--page NAME` | start on a page, by its name in the sidebar (e.g. `power`, `frames`, `bottleneck`) |
| `--server-decorations` | use the window manager's title bar and frame |
| `--hwmon DIR` | hwmon directory to read instead of the chosen GPU (an nvidia device of the ogkm series) |
| `--proc DIR` | directory of `vram_pressure` and `fix_hits` (default `/proc/driver/nvidia`) |
| `--sys DIR` | sysfs to read the GPUs, CPU and fans from (default `/sys`): a copy of another machine's files shows its GPU as gpuwatch would there; procfs stays the local one |

Keyboard: **F11** toggles fullscreen, **Esc** leaves it, **Ctrl+S** or
**Print** saves a screenshot (Shift+click on the camera button asks where).
Screenshots go to `<Pictures>/gpuwatch/`.

Settings are kept in `~/.config/ogkm/gpuwatch.conf`:

| Key | Values |
|---|---|
| `redrawRate` | `1`, `4`, `30` or `60` |
| `colorScheme` | `auto`, `light` or `dark` |
| `smooth` | `true` or `false` (wider antialiased lines) |
| `average` | `true` or `false` (10 s average lines) |
| `decorations` | `client` (default) or `server` |
| `keepAbove` | `true` or `false` |
| `gpu` | PCI address of the GPU shown, e.g. `0000:00:02.0` |
| `window/size`, `window/position`, `window/maximized` | the window on Wayland (position only under KWin), kept by gpuwatch |
| `window/geometry` | the window on X11, kept by gpuwatch |

The Settings page edits these files and `gpuwatch-sensors.conf` and
`gpuwatch-layer.conf` (see [Frame data](#frame-data-vulkan-layer)) line by
line, keeping comments and entries it does not know. Edited outside
gpuwatch, they apply live, about 300 ms after saving, and the page follows;
fields changed on the open page keep their value, and the field being typed
in keeps its focus and cursor. Where a sensor's Show or Group is Auto, the
choices Auto does not pick are dimmed. A fan newly hidden keeps its line
until the next start, temperatures are chosen at the start, and the layer
reads its list when an application starts.

## Performance

At the default 4 Hz redraw rate gpuwatch used about 8 to 10 % of one CPU
core in fullscreen on a 3840×2160 display at 125 % scaling, measured on a
busy system. Most of that is per-frame work in Qt itself: on Wayland Qt
clears and copies the repainted area of its buffers, which grows with the
number of pixels, so 4K costs more than a smaller window. In a window of
1920×1080 device pixels 30 fps took about 13 % and 60 fps about 25 %.
The charts' min..max bands are filled column by column by gpuwatch
itself: as polygons, Qt's fill took most of a repaint, and more the
longer a series ran. At 30 fps in a window of 1600×1000 on a Core
i5-9500 that was 42 % of a core after 5 minutes and 43 to 55 % after 16,
against 20 % and 19 to 21 % now.
"Smooth" draws wider antialiased lines and bands and costs several times
the drawing time. Reading the sensors is negligible (below 0.1 % of a
core at 4 Hz).

## Tested configurations

gpuwatch has been tested on one system so far:

- GPU: GeForce RTX 3080 Ti, driver 620.73.04 with the ogkm series.
- Desktop: KDE Plasma with kwin_wayland. The own title bar, resizing
  through the edge grips and the keep-above button (through a KWin script)
  were tested there; X11 sessions and other Wayland compositors were not.
- Built and run on a Gentoo host (Qt 6.11, GCC 16) and in a Debian 13
  distrobox (Qt 6.8, GCC 14).
- Frame data: 64-bit Vulkan applications, natively (`vkcube`) and through
  Proton with DXVK, also inside the Steam Linux Runtime (sniper).

### Other GPUs

What applies to other GPUs, from the code:

| Part | NVIDIA only? |
|---|---|
| Vulkan layer, Frames and Bottleneck pages, GPU time | No: plain Vulkan, timestamp queries as every driver offers them. Untested on other drivers. |
| CPU time of an application's threads | No: `/proc/<pid>/task/*/schedstat` and `stat`. |
| Intel GPUs (i915, xe) | Clock, time out of RC6, the memory of its clients, on i915 the engines' busy time (render, video) and, integrated, power from RAPL; see [Data sources](#data-sources). Tested on an i915 iGPU (UHD Graphics 630); xe only against a fake sysfs. Intel dGPUs' own hwmon device (power, temperature, fans) is not read yet. |
| AMD GPUs (amdgpu) | **Experimental.** Power, temperatures with the hotspot, clocks, busy, memory controller busy, VRAM (on APUs with GTT), the fans' duty, the engines and their processes from fdinfo, and the clock event reasons from `gpu_metrics`; see [Data sources](#data-sources). Written from the sysfs dumps of an RX 9060 XT and a Steam Deck and tested against copies of them with `--sys`; not run on AMD hardware yet. |
| hwmon sensor cards | The nvidia device of the ogkm series; `--hwmon DIR` can point at another device, whose sensors are read by the nvidia device's labels (`gpu`, `mem`). |
| Clock event reasons | NVML; on AMD from `gpu_metrics`. |
| P-state, PCIe throughput, fans, video engines | Yes: NVML (AMD's fans from hwmon, its video engines from fdinfo). |
| GPU name, driver version | Name from `pci.ids` for all GPUs; the NVIDIA name, minor, VBIOS and driver version from `/proc/driver/nvidia`. |
| Driver events (`vram_pressure`, `fix_hits`) | Yes: counters of the ogkm series. |
| Driver sysmem (`/proc/driver/nvidia/sysmem`) | Yes: gauge of the ogkm series. |
| PCIe link badge | No: the PCI device's `current_link_speed` and `current_link_width`; integrated GPUs have no link. |

## Limitations

- GPU sensors for NVIDIA with the hwmon device of the ogkm series, Intel
  and AMD GPUs (experimental, not run on AMD hardware yet); see
  [Other GPUs](#other-gpus). NVML's values (P-state, PCIe traffic,
  NVDEC and NVENC) are NVIDIA only.
- A view for each GPU: every GPU's cards and pages exist side by side.
- No recording or export of the data yet; only screenshots.
- Frame data only from Vulkan applications (which covers DXVK and
  vkd3d-proton), and only 64-bit ones.
- With the own title bar (the default), KWin draws no shadow around the
  window and offers no window menu on the title bar; its keyboard shortcuts
  still work. `--server-decorations` brings the normal frame back.
