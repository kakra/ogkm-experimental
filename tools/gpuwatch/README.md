# gpuwatch

gpuwatch is a live monitor for the GPU, the CPU and the memory of a Linux
gaming desktop. It is made for NVIDIA GPUs with the driver of the ogkm
patch series: next to the GPU's sensors it charts the counters the series
adds to the driver, and with its Vulkan layer the frame times of a game,
all on one time axis. A drop in frame rate, a stutter or a full VRAM can
so be traced to what the driver, the CPU or the memory did at that
moment. Intel and AMD GPUs show what their drivers offer; without a GPU
source the CPU and the RAM still show. What changed is in the
[changelog](CHANGELOG.md), what gpuwatch is for and which systems it
targets in [Goals and scope](docs/goals.md).

![gpuwatch overview, dark colour scheme](docs/gpuwatch-overview-dark.png)

## Quick start

Needs Qt 6, meson and ninja; the Vulkan headers for the layer,
libpipewire 0.3 for the audio page and libdrm for the display outputs
are optional.

```sh
cd tools/gpuwatch
meson setup --prefix ~/.local build
meson compile -C build
meson install -C build
gpuwatch
```

This installs the binary, the desktop file and the Vulkan layer for the
current user. Games started afterwards load the layer and appear on the
Frames and Bottleneck pages. [Building and installing](docs/building.md)
has the options, the 32-bit layer for 32-bit games and the udev rule for
the CPU's power; [Building in a distrobox](docs/distrobox.md) covers
hosts without Qt 6 and the Steam Deck.

## What it shows

- **Charts and pages.** An overview of all cards and a detail page per
  card, each with a logarithmic time axis over the last 15 minutes,
  tables of the 10 s, 1 min and 15 min means, state strips, a crosshair
  and range summaries. See [Features](docs/features.md).
- **Sensors.** Power, clocks, temperatures, utilization, memory, PCIe,
  fans and the video engines of the GPU, the CPU package and its
  threads, the RAM with its fragmentation, and the board's fans and
  temperatures. Where each value comes from is in
  [Data sources](docs/data-sources.md); [Board sensors](docs/board-sensors.md)
  explains naming and grouping the board's sensors.
- **Why the GPU clocks down.** The clock event reasons NVML reports, as
  LEDs and strips: [Clock event reasons](docs/clock-event-reasons.md).
- **Frames.** The implicit Vulkan layer records every present of a game,
  with its waits and, measured with timestamp queries, its GPU time:
  [Frame data](docs/frame-data.md).
- **What limits the frame rate.** The Bottleneck page judges from frame,
  GPU and CPU times, pressure stall information and the driver's figures
  whether the GPU, a thread, the whole CPU, other load, I/O or a frame
  cap holds the game back: [Bottleneck](docs/bottleneck.md).
- **What to change.** The Optimize page (experimental) turns the verdicts
  of a run into findings grouped by impact, with options for the game's
  settings: what to lower, and where there is room what may go higher:
  [Optimize](docs/optimize.md).

## Using it

Command line options, keyboard shortcuts, the settings files and the
Settings page are described in [Usage](docs/usage.md). Measurements of
gpuwatch's own CPU use are in [Performance](docs/performance.md); the
tested systems, what works on other GPUs and the known limitations in
[Compatibility and limitations](docs/compatibility.md).

## Plans

[Remote probe](docs/remote-probe.md) is a design for showing another
machine's GPU, such as a Steam Deck in gaming mode, through a small
probe started over SSH. Nothing of it is implemented yet.

## License

MIT, like the rest of the repository. `gilbert()` in
`src/vidmemmap.cpp`, the generalized Hilbert curve of the VRAM map, is
derived from Jakub Červený's
[gilbert2d](https://github.com/jakubcerveny/gilbert) and is under its
BSD-2-Clause license; the copyright and license text are in that file.
