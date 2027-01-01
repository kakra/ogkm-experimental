# Changelog

All notable changes to gpuwatch are documented in this file.

The format is based on [Keep a Changelog](https://keepachangelog.com/en/1.1.0/).
gpuwatch has no releases yet: the changes are grouped by the day they
were pushed to the repository, the newest first, and those not pushed
yet under Unreleased. The day of the first section, when this file was
written, also covers everything gpuwatch had before.

## Unreleased

### Added

- With the video memory map of the ogkm series, the state strips of
  the Memory, Frames and Bottleneck pages show how split the free VRAM
  is, and the Memory page's strip marks the allocations that
  fragmentation refused. gpuwatch reads the map once a second.
- A VRAM map page shows the video memory of the ogkm series in 2 MiB
  blocks coloured by the state of their frames, the largest free run,
  a histogram of the free runs by size with the sizes the driver
  refused, and the free memory and largest free run over time.
- On the VRAM map page, blocks that changed since the last snapshot
  glow briefly, the largest free run is marked when the driver refuses
  a video memory allocation, and the state strip marks the refused
  allocations and the GEM buffers nvidia-drm put in system memory.
- The VRAM map page counts the free 2 MiB blocks aligned to 2 MiB in
  physical memory, where PMA can place a 2 MiB page, with the driver's
  own count below it: the driver counts from each region's start, which
  need not lie on a 2 MiB boundary.
- The Memory page shows the free memory by block size of the buddy
  allocator beside its tiles, the same histogram as the VRAM map's.
- The VRAM map can colour used cells by how badly their island of used
  frames splits the free memory around it, so single pages between
  large free runs stand out.
- The VRAM map can lay its cells out along Hilbert curves, so that
  memory near each other stays near each other and free runs become
  areas.
- The VRAM map's cells lie on 2 MiB boundaries in physical memory, so
  a free cell is a free 2 MiB page; a region's partial first and last
  cells are drawn narrower.
- The Frames page's chart can show frame time and GPU time on a
  logarithmic axis from 1 ms, the default, with lines at 120, 60 and
  30 fps, 100 ms and 1 s; buttons Linear and Log switch it.
- With `pma_latency` of the ogkm series, the VRAM map page shows how
  long video memory allocations waited in the last minute, allocated,
  refused and waiting for the scrubber, as a histogram by time.

### Changed

- The Hilbert curve of the VRAM map, derived from gilbert2d, now carries
  its BSD-2-Clause copyright and license text; the README names it.

## 2026-12-23

### Changed

- The Vulkan layer locks the pages it writes on every frame in RAM (its
  rings and its GPU timing), so that under memory pressure a page
  swapped out cannot fault back in on the game's presenting thread.
  Where `RLIMIT_MEMLOCK` does not allow it, the layer works on unlocked
  and the tooltip of the application choice says so.

### Fixed

- The screenshot button in the header showed a filled block instead of
  the camera at a display scale above 1 on Plasma: it now takes the
  icon theme's symbolic camera, which is monochrome at every size.

## 2026-12-21

### Added

- An Optimize page (experimental) after Frames: findings of the chosen
  application grouped by impact (High, Medium, Low) with the share of
  time and of the spikes they explain and the figures behind them,
  options for the game's settings from a built-in catalog (gain and
  visual cost on three-dot scales, upscaler by GPU vendor, computed
  frame caps), what may go higher where there is room, and notes for
  hardware, cooling and background load. Live over the last minute, or
  as a summary of the recorded time (up to 15 min with frames). For a
  full VRAM it names other programs holding VRAM where the driver
  reports that per client (fdinfo). Time in which the frames held the
  target counts toward no problem, and where the GPU or VRAM is near
  its end the page says there is no headroom. Each option shows once,
  under the first finding it helps, at most four per finding. A note
  says when the kernel's clock source is not the TSC, which makes the
  timers of Wine and Proton coarse, and when a game with FIFO runs at
  the ceiling of VRR, with a frame cap 3 fps below the refresh rate.
- gpuwatch reads the display outputs from DRM (libdrm, `/dev/dri/card*`
  read-only, without becoming DRM master): each active output's mode,
  its exact refresh rate, whether its monitor can do VRR and whether VRR
  is on. It tells the output an application presents on (VRR on, else
  the swapchain's size, outputs that run alike as one, else the output
  KWin shows the application's window on, else the only output) and
  names it in the
  tooltip of the Frames page's application choice. Without libdrm or
  read access the values stay unknown and the tooltip says why.
- The Vulkan layer reports the colour space of a swapchain beside its
  size, present mode and format (frame data protocol version 2). The
  application choice of the Frames page names a colour space other than
  sRGB ("HDR10"), its tooltip the whole swapchain. A recreated swapchain
  (resize, vsync switched) gets its file at once, so the frames and
  these values go on without a gap. Applications that run with the
  layer of version 1 have to be restarted.

### Changed

- Of an application that presents on several swapchains, the main one
  is the one with the most presents in the last second (of equals the
  larger), not the one with the most frames in each sample: a second,
  small swapchain no longer takes over for a sample. The tooltip of
  the application choice lists the others as not counted.
- The Vulkan layer's manifest declares API version 1.4: the loader no
  longer warns that the layer is older than an application that asks
  for Vulkan 1.4. The layer hooks only entry points that exist before
  1.4 and passes everything else through.

## 2026-12-17

### Added

- The bottleneck verdict notes "· VRAM full" while the video memory of
  the GPU the application renders on is full: with the ogkm series when
  the driver refused a VRAM allocation in the last 2 s, with other
  drivers at 97 % used. A game whose data overflows into system memory
  and swaps shows "I/O / memory stalls · VRAM full".
- The Bottleneck page's thread table has a Busiest column: the share of
  the last 30 s with frames in which a thread was the busiest of the
  application at 90 % of a core or more, so what limited the frames.
  Threads within 5 points of it share the time, overlays get none, and
  the rest to 100 % is the time no thread held a core. It shows whether
  one thread limits throughout or the limit moves between threads.
- The energy column of the detail tables says how much of the time since
  the first sample its sum covers, once that is below 99 %
  ("1.23 Wh · 96 %"), with a tooltip: the energy of gaps without samples
  is not in it.
- The Vulkan layer reports which GPU an application renders on: the
  vendor and device ID of its physical device, and its PCI address where
  the driver has `VK_EXT_pci_bus_info`. The file layout stays compatible
  in both directions; a flag tells whether the fields are written.

### Changed

- The README is short now: what gpuwatch is, a quick start and a
  paragraph per topic with a link to its page under `docs/` (features,
  data sources, clock event reasons, frame data, bottleneck, building,
  usage, performance, compatibility and limitations). A new page states
  gpuwatch's goals and scope, among them the systems it targets (one or
  two GPUs, one NUMA node) and how it handles others.
- The Memory page's Usage table is split into the groups System, GPU and
  NVIDIA driver, stacked in one table with their figures in the same
  columns, each under its heading. The NVIDIA driver's group folds away
  with a click on its heading, and stays folded at the next start. The
  rows VRAM total and RAM total are gone: they never change, and the
  Memory card's header shows both.

### Fixed

- A GPU busy for 75 to 90 % of the frame time while its driver holds the
  clocks at the power limit or a thermal one is now the GPU verdict, not
  Unclear: Horizon Zero Dawn at 4K under a power cap had no verdict for
  minutes. A GPU verdict also names such a limit ("GPU · power limit",
  "· thermal limit", "· power and thermal limit").
- The I/O / memory stalls verdict also takes a median frame time of
  100 ms or more as a sign that the stalls hit the frames. At a few
  frames a second every frame is slow, so none was twice the median.
- The I/O / memory stalls verdict counts the major page faults of all
  threads of the application, not only of the 16 busiest: a thread that
  waits for pages from disk uses little CPU time and was rarely among
  them, so a game thrashing its memory (100 000 faults a second
  system-wide) showed 0 to 9 a second and got "Unclear".
- The screenshot button keeps its camera icon: after a while it could
  show a filled frame instead. The header's theme icons were tinted once
  into pixmaps at the device pixel ratio of that moment, at 16 to 32 px;
  Breeze's camera-photo is a monochrome outline up to 22 px and a
  full-colour camera from 24 px on, which the tint turned into a filled
  block. They were tinted again on every palette change, at the ratio
  the window had then; tinted at a ratio of 1, the 20 px icon at a scale
  of 1.25 (25 px) took the 32 px pixmap, which was that block. The icons
  are now tinted when they are drawn, at their size and ratio, from the
  same artwork the untinted icon has there. This applies to every tinted
  icon of the header and the settings page.
- The bottleneck verdict takes the driver's utilization and clock from
  the GPU the application renders on, as its layer reports, instead of
  the busiest GPU. Where that is not known (an older layer, or two GPUs
  of the same model without a PCI address) it still uses the busiest
  GPU, but a verdict that rests on those figures counts as a guess and
  its tooltip says why.
- On a system with more than one NUMA node, the Fragmentation tile and
  its warning colours are those of the node worst off instead of the sum
  of all nodes, which hid a node without free blocks behind another with
  plenty; its details name the node. Single-node systems are unchanged.
- The thermal resistance R weights each sample by the time it stands
  for, so a stretch sampled more densely no longer counts more.
- The window no longer stalls once a second while the fans and board
  temperatures are read: drive temperatures (NVMe, drivetemp) take 3 to
  15 ms each, up to 80 ms per second on a system with a few drives.
  They are now read in a thread of their own.
- A failed read of `/proc/vmstat` no longer shows a huge rate of
  compaction stalls or THP fallbacks for the next 10 s; the figures show
  "–" for that sample and continue from the last good reading.

## 2026-12-16

### Added

- With a driver that has `/proc/driver/nvidia/sysmem` (ogkm series), the
  Memory page shows the NVIDIA driver's system memory as rows of the
  Usage table after the VRAM figures, with their history: in use by
  caching type (cached, write-combined, uncached), in its page pools
  (cached, uncached), in its reserve of free pageblocks ("NVIDIA block
  reserve") and in its arena for small allocations ("NVIDIA small-page
  arena", held and used). A "Driver sysmem" tile shows the total in use
  with the uncached pools against their cap; its details give the
  reserve against its target, the reserve's part from CMA while there is
  one, and the arena's used pages against what it holds and its limit.
  Without the file nothing changes; a driver without the reserve or the
  arena leaves those figures at 0.

### Changed

- The `vram_pressure` counters of the ogkm series that record a success
  or housekeeping of the driver's system memory paths (`sysmem_block`,
  `sysmem_block_reserve`, `sysmem_block_cma`, `sysmem_block_tail`,
  `page_pool_trim`, `sysmem_arena`, `sysmem_arena_block`) no longer mark
  the VRAM pressure strip or light the VRAM LED, and the file's event
  figures leave them out; the Driver events table still lists them.
  `sysmem_block_fallback` and `sysmem_arena_fallback` stay fallbacks.

### Fixed

- The "Last hit" times of the Driver events tables (`fix_hits`,
  `vram_pressure`) and of the LED tooltips no longer jump a second
  forward and back between refreshes. They were converted to the time of
  day with the monotonic time taken at the start of the refresh and the
  wall clock read after the sampling, so the varying time of the
  sampling shifted every hit; a hit near a second boundary showed the
  next second on some refreshes. The offset between the clocks now comes
  from a pair of readings taken back to back and is kept while it moves
  by less than 100 ms; a clock change or a suspend is taken over at once.

## 2026-12-12

### Added

- An ended run keeps the threads it had at its end: chosen again in the
  application choice, also while another application runs, the
  Bottleneck page's thread table shows them muted, marked "as the run
  ended". The table turns muted as well when the followed application
  ends. Runs gpuwatch did not follow to their end have no threads to
  show.

### Changed

- A system fan and a board or drive temperature keep their colour by
  their index: the colours went by the order the fans showed in, so a
  fan that started spinning could take another's colour.
- Each quantity has one colour on every page, in its value, its line, the
  state strips and the sidebar, from one table of colours by quantity:
  the CPU's temperature, power, clock and busy share had a different
  colour on the overview (mostly blue) than on the CPU page, RAM was blue
  beside the VRAM, and unrelated quantities shared a colour (cyan for
  the second GPU fan, the memory temperature, the hottest core and the
  frame time). The kinds of quantities have families of hues, the CPU
  a tone of its own beside the GPU's. The Frames page's frame time key
  was lime over a cyan line. Routine clock reasons (idle) are grey-blue
  instead of blue, so the strip under the Power chart no longer looks
  like a clock; HW slowdown is rose. In the sidebar Fans, CPU, Video and
  Audio no longer share the dot of another page.

### Fixed

- The pin keeps the window above others again after a start under load,
  as at the login: on Wayland under KWin gpuwatch set it half a second
  after the start with a one-off KWin script, which found no window when
  KWin had none yet (in one start under load the window came 4.6 s
  after the start); it took toggling the pin. The script now waits for
  the window.
- The value beside a reference chart takes the colour of the series it
  shows: the Fans page's Chips reference showed the CPU package's
  temperature in the GPU temperature's colour, that of the chart's first
  line.
- The Bottleneck page follows the choice of application also to one that
  has already ended: it showed the verdict, the cards and the thread
  table of the application chosen before (e.g. the threads of Euro Truck
  Simulator 2 under the name of an ended Elite Dangerous) until another
  application presented frames.
- An application chosen by hand no longer keeps the choice after it
  ended: gpuwatch followed no application started later until it was
  restarted, and after a look back at an ended run the Frames and
  Bottleneck pages stayed on it. A choice now holds while the chosen
  application runs; an ended one chosen to look back holds until the
  next application starts.
- A change of the application choice no longer wipes the Bottleneck
  page's charts: each run keeps its series (GPU share, busiest thread,
  waits, stalls, verdicts) while it is in the choice, also the running
  game when another run is looked at; back on it, the charts show what
  came before, with a gap for the time it was not followed.

## 2026-12-08

### Changed

- The thermal resistance shows once the minute's mean power reaches
  20 % of the limit and stays until it falls below 15 %, instead of on
  and off at 25 %: a CPU or GPU working near the threshold no longer cuts
  its line into pieces.

## 2026-12-07

### Added

- Dragging over a detail page's chart or strip, or over the Bottleneck
  page, marks a time range and opens a window with its summary: min,
  max and mean of each series, the events of counters and what the
  state strip held in the range. The band stays on the page while the
  window is open, numbered and coloured like it; several windows can be
  open, from several pages. The range follows now by default, a pin
  holds its times of day, and a pencil edits it exactly.
- The summary of a range on the Frames page says what a frame cost:
  joules per frame of the GPU, the CPU package (RAPL, where readable)
  and both, from the energy over the frames, and fps per watt.
- The Power page's table has the energy of the GPU and the CPU package
  since gpuwatch started; the Energy per frame chart is one of its
  references, and a range's summary there has the energy of each source
  in the range, its mean power and the energy per frame.
- The Frames page has a reference chart of the energy per frame over the
  last 10 s: GPU, CPU package and both, with a gap while no frames come.
- gpuwatch records PipeWire's audio graph from its profiler, as pw-top
  sees it: per driver cycle the quantum, rate and delay and how much of
  the cycle the graph took, per node its wait and busy time, and the
  xruns of the drivers and of the nodes they drive, the busiest cycle
  and every xrun between two samples. Built where libpipewire 0.3 is
  found (`-Dpipewire`).
- An Audio card and page: the used reserve of the busiest PipeWire
  driver (peak of 10 s, xruns per minute), shown while a driver cycles;
  the page charts it with crosshair and ranges, has the xruns of drivers
  and followers in its table and lists the drivers and their nodes as
  pw-top does, with units in the heads.
- The state strips of every detail page and of the Bottleneck page end
  with a row of PipeWire's xruns, the drivers' (device) more severe
  than their followers' (late node), the tooltip and a range's summary
  naming the nodes.
- The Bottleneck page notes PipeWire's xruns of the last 10 s beside
  the verdict, with their count and nodes, without changing the verdict.
- An application that presents no frame for longer than four times its
  median frame time, at least 1 s, as while a game loads, is in a gap:
  its frame series have a hole instead of a frame time that climbs, the
  frame that ends the gap is left out of the statistics and the
  bottleneck's window, every page's state strip marks the gap in a "No
  frames" row, and the Bottleneck page says "No frames" and for how long
  instead of a verdict.

### Changed

- The Media card and page are called Video, as they show the video engines;
  a reference chosen on the Media page stays chosen.
- The sidebar lists the pages in three groups, with a little room
  between them: Overview, Bottleneck and Frames; the GPU's Utilization,
  Clocks, Power, Temperature, Fans, Memory, PCIe, Video and Driver
  events; and the system's CPU and Audio.

### Fixed

- The Bottleneck page's present wait no longer exceeds 100 % of the
  frame time (up to 127.8 % in Euro Truck Simulator 2 with DXVK): the
  time spent in a present call counted for the frame it ended instead of
  the next one, in whose time it lies.
- The state strips count the board limit to the Power row, as its LED,
  its colour and its place under Power in the sidebar do, instead of to
  Routine.
- The Frames page's tiles (1 % low, slowest frame, GPU time, busiest
  thread and the others) show their values again; since the pages were
  put in groups they stayed at "–", as they were updated only while the
  page at the Frames page's former place was shown.

## 2026-12-06

### Added

- The window keeps its size, position and maximised state from one start
  to the next: on X11 through Qt, on Wayland under KWin through a KWin
  script that places the window and reports its position back over
  D-Bus; elsewhere on Wayland the size and maximised state.
- [docs/board-sensors.md](docs/board-sensors.md): how to tell a board
  sensor's offset from a wrong sensor type or an unconnected input, and
  where to correct it so that every program reads the corrected value.
- A Cooling section on the Settings page, tagged experimental, chooses
  an intake air sensor (`cooling.intake` in `gpuwatch-sensors.conf`) as
  the reference for the cooling figures; its choices list the board's
  plausible sensors first, with their current readings. None is chosen
  by default.
- With an intake air sensor chosen, the Temperature page charts the
  temperature rise of GPU and CPU package over the intake air (ΔT, K)
  and their thermal resistance (mean ΔT over mean power of the last
  60 s, K/W, only where that mean power is at least a quarter of the
  power limit), with a Cooling table of their statistics. An amber "*"
  after a chart's title marks it as experimental.
- A chart whose range reaches below zero draws a line at zero.

### Changed

- The Memory page shows the counters of `vram_pressure` in an event
  strip under the video memory, a row per counter that counted in view,
  instead of the Driver events chart among its references: when video
  memory fills, it shows which kind of event sets in. PCIe RX and
  Utilization take that chart's place; `fix_hits` stay on the Driver
  events page.
- The state strips of Power, Clocks, Temperature and Frames have a row
  per kind of clock event reason (Power, Thermal, Hardware, Routine)
  instead of one per reason, coloured by the most severe reason that
  was active; the tooltip names the reasons with their shares.
- State strips keep every row whose source exists, empty where it has
  nothing in view, instead of only the rows with something in view: the
  clock event reasons, the event strip and the bottleneck strip no
  longer change a page's layout as states come into view and go out of
  it.
- The Memory page's event strip has a row per counter file instead of
  one per counter: VRAM pressure, and the Driver fixes beside it, each
  coloured by its most severe counter in the time (orange-red for
  refused allocations and maps, amber for fallbacks, retries and failed
  unmaps, yellow for back-offs); the tooltip lists the counters.
- The Settings page shows what Auto picks for a sensor's Show and
  Group: while Auto is set, the choices it does not pick are dimmed,
  until the mouse is over them.
- A detail page's state strip lies in the main chart's card, under its
  time axis, as on the Bottleneck page, instead of in a card of its own
  under it: the page gains the room of that card's margins.
- The Bottleneck page's thread table looks like the other tables: on
  the page instead of a card, with the spacing of the statistics and
  the units in parentheses in its heads; the first head's tooltip says
  what the table lists.

### Fixed

- The board's temperatures are read also on a system without fan
  channels in hwmon; before, their charts stayed empty there.
- The crosshair's tooltip lists a reference chart's series once, not a
  second time where the page's table has it too (Memory page).
- Saving a sensor's name on the Settings page no longer scrolls the
  page down, and the field keeps its cursor and selection.
- State strips have their height from the start: a detail page's strip
  no longer appears with the first update and pushes the reference
  chart and the tables down, and the Bottleneck page's chart no longer
  shrinks once.

## 2026-12-05

### Added

- More of amdgpu, experimental and not run on AMD hardware yet (written
  from the sysfs dumps of an RX 9060 XT and a Steam Deck): the
  `gpu_metrics` table (formats 1.0 to 1.3 and 2.0 to 2.4); APUs told by
  it rather than by the bus; on APUs the GFX block's power as the GPU's
  with the whole chip's beside it and the carveout and GTT together as
  the GPU's memory; the hotspot in the temperature's tooltip; the clock
  event reasons from the firmware's throttle status; the engines and the
  Media card and page from the clients' fdinfo and `vcn_busy_percent`;
  the highest clock from `pp_dpm_sclk`.
- `--sys DIR` reads the GPUs, CPU and fans from a copy of another
  machine's sysfs.
- The Driver events page lists each counter of `fix_hits` and
  `vram_pressure` left of its table: its total, its events of the last
  10 s, its bytes and its last hit. The crosshair's tooltip names the
  counters behind the events, and the tooltip of the FIX and VRAM LEDs
  the three latest hits. Before, only the sum per file was shown.

### Changed

- The bottleneck rules call a GPU that is busy below 80 % of its highest
  clock, not held back by its driver, a frame cap instead of the limit,
  where the highest clock is known (AMD, Intel): an APU or a Radeon
  clocks down to keep a cap. amdgpu's busy share is averaged over a
  second. A GPU name that already starts with its vendor ("AMD Custom
  GPU 0405") keeps it once.
- The CPU line of the Clocks card shows the clock of the CPU the
  application's busiest thread runs on, without one the highest, in a
  band over the CPUs busy for 20 % of the time or more; the mean is
  weighted by each CPU's load and has a chart of its own on the CPU
  page.
- The Memory page's tiles no longer turn yellow or red and back at once:
  as the Frames page's, the colour stays at half strength for 5 s after
  the condition ended and then fades back; red fades into yellow while
  that still holds. The fade of all tiles runs smoothly instead of in the
  steps of the samples and eases out.

### Fixed

- The bottleneck is the GPU, not "VSync / cap", when its driver counts
  it 95 % busy or more while the layer measured less of the frame time
  (Euro Truck Simulator 2 without vsync: 68 % measured, 97 to 99 %
  busy); steady frames count as a cap only below 90 %. The Bottleneck
  tooltip shows the utilisation.
- A sidebar LED of a rare reason (Board limit under Power) no longer
  reaches into the next entry the first time it is on: it shows with
  the next layout, together with the room for it. Before, it was drawn
  at once in a row that grew only when another LED gave way or came
  back, if at all.

## 2026-12-04

### Added

- 32-bit build of the Vulkan layer with `cross/x86-linux-gnu.ini`
  (`-Dapp=false`), and `-Dmultilib=true`, which points the manifest at
  `<prefix>/$LIB/` so that one manifest serves both ABIs.
- The memory of an Intel GPU's clients on the Memory card and page,
  from the DRM fdinfo of the user's processes (`drm-resident-*`, each
  client once): an upper bound, as shared buffers count for each client.
- The busy time of i915's engines from the same fdinfo: the render
  engine as the Utilization card's third value, and a Media card and
  page for the video and the video enhancement engine, with the
  processes they work for; the card shows while one of them works.
- The Media card and page for NVIDIA GPUs from NVML: NVDEC and NVENC
  on the card, NVJPG and the optical flow accelerator in the page's
  table, and the processes that use the video engines, with their
  share of each and of the SMs.
- Where a compositor is among the user's processes whose fdinfo only
  root may read (KWin, with its file capability), the GPU memory and
  the render engine's value say "without kwin_wayland"; the Media page
  lists all such processes.

### Changed

- The charts' min..max bands are filled column by column by gpuwatch
  itself instead of as polygons by Qt, whose time grew with the length
  and the unrest of the series; "Smooth" keeps Qt's antialiased bands.
  At 30 fps this halves gpuwatch's CPU time and more (42 to 20 % of a
  core after 5 minutes, 43 to 55 % against 19 to 21 % after 16, in a
  window of 1600×1000 on a Core i5-9500), and it no longer grows with
  the time gpuwatch runs.
  A column reaches every point in it, so a peak narrower than a pixel
  keeps its height instead of rising and falling as it moves. The bands
  lie under all lines now.

## 2026-12-02

### Fixed

- The Frames page's busiest thread no longer shows more than 100 % of a
  core (up to 221.7 % in Euro Truck Simulator 2), nor the application
  more cores than its threads could use.

## 2026-12-01

### Added

- A corner ornament in the window's top right and a line under the
  header in the colour of the shown GPU's vendor, behind the header and
  the cards (through which it shines faintly, blurred as frosted glass), with a slight cast of it over the background and the cards'
  frames; it fades into the next GPU's on a switch and can be turned off.
- AMD GPUs on the amdgpu driver: power, temperatures, clocks, busy,
  memory controller busy, VRAM and the fans' duty, from the hwmon device
  and the PCI device directory; AMD CPUs' temperatures from k10temp or
  zenpower.
- An emblem in the header in the colour of the GPU's vendor, a toggle
  that keeps the sidebar expanded while down (with a glow of that colour
  around it then), also on the Settings page; `-Dtests=false` builds without
  the tests.

### Changed

- The 10 s average lines are switched on the Settings page only; the
  header's Avg button is gone.
- The Fragmentation tile measures the free memory below 32 KiB (the
  kernel's costly order) instead of below 2 MiB, turns yellow while the
  Normal zone is below its low watermark and red below min or without a
  free block of 32 KiB; a missing 2 MiB block is a note, not a colour.
- The detail pages' tables colour a row green while its quantity gets
  better and red while it gets worse (lower temperatures, frame times,
  pressure and throttling, higher frame rates and available memory) and
  fade it back over 30 s once the trend ended, and
  a figure that changes lights up and fades back, at most every 5 s.

## 2026-11-30

### Added

- CPU diagnostics, Intel first: the CPU package temperature and power on
  the Temperature and Power cards, a CPU page with temperatures, clocks,
  power, fans and a strip of thermal throttling, CPU THERM, CPU PWR and
  FAN LEDs, and on the Bottleneck page the CPU's throttling (thermal,
  power limit) after a CPU verdict and the core (P or E) each thread ran
  on.
- The system's fans from hwmon on the Fans card, shown once they turned,
  with optional names in `~/.config/ogkm/gpuwatch-sensors.conf`; devices
  of the same name are told apart there (`nvme@nvme0`, `drivetemp@sda`),
  drives show their model.
- An optional udev rule (`-Dinstall_udev_rules=true`) that lets a group
  read the RAPL energy counter for the CPU power.
- A Memory card and page: video memory and RAM used, the page cache,
  dirty and writeback, free, swap, cache refaults, memory pressure, major
  faults and health tiles for fragmentation (from `/proc/buddyinfo`),
  compaction stalls and THP fallbacks.
- Alarm pills in the status bar that show only while something is
  critical (HOT, FAN, POWER, PCIe, VRAM; XID without a source yet).
- A Settings page at the bottom of the sidebar: appearance (coupled with
  the header's buttons), the system's sensors (names, when they show,
  groups, unknown entries to remove), the Vulkan layer (state and the
  programs it leaves out) and the CPU power. Changes apply and are saved
  at once, keeping comments in the files; a setting that applies later
  says so; until the page is left, each change can be reverted. The files
  apply live when edited outside gpuwatch.
- A red "disabled" state for sources that are there but closed to
  gpuwatch: the RAPL LED in the status bar (a click opens its settings),
  the Power card and the Settings page say why.
- Intel GPUs on the i915 and xe drivers: the GPU clock, the share of
  time out of RC6 and, for integrated GPUs, the power of RAPL's uncore
  zone. The GPUs are found through their DRM cards and named from
  pci.ids.
- With several GPUs, a drop-down list in the header chooses the one
  shown. Every GPU is recorded all the time (NVML for all NVIDIA GPUs
  in one thread), each has its view, so the switch is immediate and
  keeps the history; the alarms of the GPUs not shown appear in the
  status bar with the GPU's name and switch to it on a click.

### Changed

- The overview's cards go by category, one quantity per chart with the
  GPU and the CPU side by side (Clocks in GHz, Utilization with the CPU,
  Memory instead of Video memory), with sources per device, limits in a
  small line under the values and the 10 s averages in the tooltips; three
  columns on a wide window.
- The state LEDs moved from the status bar under their sidebar entries;
  routine ones give way in a short sidebar, the layout changes calmly,
  and a chip points to lit LEDs out of sight.
- The CPU page charts one quantity at a time.

### Fixed

- gpuwatch no longer crashes at start on systems without the ogkm hwmon
  device.
- Without a GPU source the overview shows the CPU's and the RAM's cards
  and the Memory page, instead of nothing.
- With the colour scheme set to Light or Dark, gpuwatch no longer follows
  the desktop's scheme when Plasma reloads its colours (e.g. when the
  accent follows a daily wallpaper); the accent colour still follows the
  desktop.

## 2026-11-29

### Added

- Live monitor for NVIDIA GPUs running the ogkm patch series: Qt 6
  application with an overview of cards and a detail page per card.
- Sensors from the ogkm hwmon device (power, clocks, temperatures,
  utilization, video memory), the ogkm diagnostic counters
  `vram_pressure` and `fix_hits`, the PCIe link state from sysfs and the
  GPU model and driver version from procfs.
- NVML data where the library is available, loaded at run time and read
  in a worker thread: clock event reasons, performance state, PCIe
  traffic, PCIe replays and fans.
- Logarithmic time axis over 15 minutes that keeps short spikes visible,
  with min, max and mean per bucket and a 10 s average line.
- Detail pages with a min/max/mean table over 10 s, a minute and a
  quarter hour, a reference chart of a related sensor on the same time
  axis, state strips for clock event reasons, performance state and PCIe
  link, and a crosshair across charts and strips.
- Status bar LEDs for the clock event reasons and counter activity, with
  tooltips that explain each reason; badges for performance state and
  PCIe link; a README section on the clock event reasons.
- Client-side window decorations, light and dark colour schemes, a
  keep-above button, page screenshots with a footer (also copied to the
  clipboard), an icon and a desktop entry.
- Vulkan layer `VK_LAYER_OGKM_gpuwatch` (implicit) that records
  every present without locks or system calls on the present path: frame
  time, waits of the presenting thread in acquire, present and fences,
  and the presenting thread. Shared with gpuwatch through one file per
  swapchain in `/dev/shm` (frame data protocol version 1). Known
  launchers and their embedded browsers are left out (`allow=` lets one
  in), more programs by a blacklist or `GPUWATCH_LAYER_DISABLE=1`.
- GPU time per frame, measured by the layer with timestamp queries while
  gpuwatch reads, with counters that tell why a frame has no GPU time.
- Frames card on the overview (frame rate and frame time) and a Frames
  page with the frame time and GPU time per frame, the frame rate as
  reference, and tiles for 1 % and 0.1 % low, slowest frame, GPU time,
  estimated GPU maximum, busiest thread, application CPU and the wait
  for images.
- Bottleneck page that tells what limits the frame rate of the chosen
  application: GPU, a single CPU thread, all CPU cores, other load on the
  CPU (naming the busiest other processes), I/O or memory stalls, vsync
  or a frame limiter, or unclear. It charts the GPU share, the busiest
  thread, the waits and the I/O and memory stalls with a bar of verdicts
  over time, and lists the busiest threads with their ids in a calm,
  lazily sorted table; the thread that presents the frames is tinted.
- Pressure stall information of the application's cgroup and of the
  system, major page faults and block I/O waits per thread.
- Warnings on the Frames and Bottleneck pages fade back slowly after the
  condition ends.
- When the chosen application ends, its Frames and Bottleneck pages keep
  the last snapshot instead of scrolling it away.
- A note on the Frames and Bottleneck pages when an application runs
  with a layer of another protocol version, naming the application and
  both versions.
- The layer recreates its file if it is removed while the application
  runs, so a gpuwatch started later still finds it.
- Tests for the stores, parsers, frame data, GPU timing, thread CPU time,
  pressure, the bottleneck rules, the CPU sensors, the system's fans,
  the GPU list and the Intel sensors.

### Changed

- Charts of frame rate, frame time and similar values start at zero, so
  steady values do not look like jitter.
- Over a state strip, the tooltip is the strip's own: its states with a
  small LED each (filled in the state's colour when active, empty
  otherwise) and their shares, updated in place while the mouse rests.
  Over a chart, the crosshair tooltip lists the values as before.

### Fixed

- The menu arrow of the sample rate button no longer overlaps its text.
- Warnings from Qt and Vulkan headers no longer show in builds.
- On detail pages, the strip panel's tooltip no longer alternates with
  the crosshair tooltip.
