# Changelog

All notable changes to gpuwatch are documented in this file.

The format is based on [Keep a Changelog](https://keepachangelog.com/en/1.1.0/).
gpuwatch has no releases yet; everything so far is listed under
Unreleased.

## [Unreleased]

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
- Vulkan layer `VK_LAYER_OGKM_gpuwatch` (implicit, 64-bit) that records
  every present without locks or system calls on the present path: frame
  time, waits of the presenting thread in acquire, present and fences,
  and the presenting thread. Shared with gpuwatch through one file per
  swapchain in `/dev/shm` (frame data protocol version 1). Programs can
  be left out by a blacklist or `GPUWATCH_LAYER_DISABLE=1`.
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
  pressure and the bottleneck rules.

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
