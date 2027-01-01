# Features

- **Logarithmic time axis.** Each chart shows the last 15 minutes. The last
  seconds keep one bucket per sample; older samples are merged into ever
  wider buckets (min, max, mean), so short spikes stay visible. The store
  keeps about an hour.
- **Overview and detail pages.** A sidebar switches between the overview of
  all cards and one detail page per card, in three groups with a little
  room between them: what an application does (Overview, Bottleneck,
  Frames, Optimize), the GPU (Utilization, Clocks, Power, Temperature, Fans,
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
  sample, with the share of the time it covers when gaps without
  samples left out more than 1 % ("1.23 Wh · 96 %"): the GPU's board power and the CPU package from RAPL, only what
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
  in their teal. The tooltip gives the number per counter. With the
  video memory map of the ogkm series, a row VRAM fragmented shows how
  split the free video memory is (the share of it outside the largest
  free run, the stronger the more), on the Memory, Frames and
  Bottleneck pages, and on the Memory page a row Fragmentation failures
  marks the contiguous allocations the driver refused although enough
  memory was free in total (`frag_fail` of `pma_contig_fail`). It replaces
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
  [Frame data](frame-data.md)). Buttons Linear and Log at the right of
  the chart's header set its axis: on Log, the default, frame time and
  GPU time run on a logarithmic axis from 1 ms up to the next 1, 2, 5
  step above the slowest frame in view (at least 50 ms), with lines at
  8.3, 16.7 and 33.3 ms (120, 60 and 30 fps), 100 ms and 1 s, so a stall
  of a second no longer squeezes the usual frames into the bottom rows;
  shorter times lie on the bottom. A reference chart, Energy per
  frame, follows what a frame costs: joules per frame of the GPU's board
  power, the CPU package (RAPL, where readable) and their sum, each over
  the last 10 s like the other figures of the page, as energy over the
  frames; a gap while no frames come.
- **VRAM map.** With the video memory map of the ogkm series, a page
  VRAM map after Memory shows the GPU's video memory like a
  defragmenter shows a disk: a cell per 2 MiB block, aligned to 2 MiB in
  physical memory as PMA places 2 MiB pages, so a free cell is a free
  2 MiB page and the free cells add up to the figure of free 2 MiB
  blocks; a region that does not start on such a boundary (on the test
  system 1.5 MiB past one) begins with a narrower partial cell of the
  frames up to it, and its last cell may be partial too, filled by
  their own frames and named so in the tooltip. Cells are coloured by the
  state of their 64 KiB frames (pinned, unpinned and evictable, evicting
  or scrubbing, blacklisted). The map takes the page's spare height, and
  its cells are as large as width and height allow, with a power of two
  of them to a row, so the rows' offsets stay round. A partly used block
  is filled from the bottom by its share of used frames, so the gaps
  stand out, and the largest free run is tinted. The tooltip over a cell
  gives the block's addresses, its frames by state and the free run at
  its first free frame. A block whose used frames changed since the
  snapshot before glows for 0.7 s: it shows its new colour, used or
  free, lightened and fading. When the driver refuses a video memory allocation, the largest
  free run of that moment is tinted and framed for 3 s with a dot on its
  first block: a refused request has no address of its own, so the map
  marks the place that was too small.
  The buttons State and Heatmap at the right of the card's header colour
  the used cells by the state of their frames or by how
  badly they split the free memory: an island of used frames is hot
  when it is small against the smaller of the free runs on either side
  and that run is large, on a log scale up to 1 GiB. A single 64 KiB
  page between two free runs of 100 MiB is hot and fills its whole
  cell, a large allocation or one packed against other used memory
  stays grey. The tooltip gives the heat in percent.
  The buttons Linear and Hilbert lay the cells out row by row or along
  generalized Hilbert curves, which fill rectangles of any size: the rows
  are split into bands of about an eighth of the columns in rows (16 of
  128, e.g. 16, 16 and 15), one curve through each band, the bands in
  address order from top to bottom. The map keeps its size, only the
  last row's gap is left at the end, and the labels mark the start of
  each band. Blocks near each other in memory stay near each other on
  screen, so a free run becomes an area instead of a stripe and scattered
  pages stand out as dots; where a block lies is in its tooltip. Both
  button pairs combine.
  The glow is drawn only while something is lit. Above the map, figures give the free memory,
  the largest free run, the free 2 MiB blocks (those aligned to 2 MiB
  in physical memory, as PMA places 2 MiB pages, with the driver's own
  count from each region's start below), the number of free runs
  and how many are under 2 MiB, and the last contiguous allocation the
  driver refused with the largest free run at that time (its tooltip
  has the totals). Beside them, or under them in a narrow window, a flat
  histogram gives the MiB free in runs of each power-of-two size from
  64 KiB to 1 GiB and more, with dashed lines at the last and the
  largest refused request; the tooltip over a bar gives the number of
  runs. With `pma_latency` of the driver, a second histogram beside it
  gives how long PMA's allocations waited in the last minute, from below
  1 µs to 16 ms and more on a log scale: a bar each for the allocations
  that succeeded, those refused, and those that waited for the scrubber
  to clear freed memory. The tooltip over a group gives the counts of
  every phase, the lock, the search and the scrubber. Below the map, a small chart of the free memory and the largest
  free run over time with the page's state strip and table. Besides the
  fragmentation, the strip marks the video memory allocations the driver
  refused for lack of memory (vidmem_alloc_fail) and the GEM buffers
  nvidia-drm put in system memory instead (gem_sysmem_fallback). Where
  the driver in user space takes system memory after a refusal, the
  kernel does not see it, so the strip does not call those refusals
  fallbacks. The map, histogram and
  figures are drawn only while the page is in sight, from the snapshot
  read once a second. Without the driver's files the page is left out.
- **CPU.** The Temperature and Power cards show the CPU package next to
  the GPU, the Fans card the system's fans next to the GPU's. A CPU page
  charts the package temperature with the mean clock, the hottest core,
  the package power and the fans, with a strip of thermal throttling of
  the package and the cores; LEDs light while it throttles for
  temperature (CPU THERM), while it runs at its power limit (CPU PWR), and
  while a fan that turned before stands with the CPU at 70 °C or more
  (FAN).
  Intel only for now (see [Data sources](data-sources.md)).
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
