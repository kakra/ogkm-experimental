# Goals and scope

## What gpuwatch is for

gpuwatch shows what the NVIDIA driver does while a game or the desktop
runs, next to the sensors and the frames of the game, so that a stutter,
a drop in frame rate or a full VRAM can be traced to its cause. It was
written alongside the ogkm patch series: the series adds counters to the
driver (`vram_pressure`, `fix_hits`, `/proc/driver/nvidia/sysmem`), and
gpuwatch puts them on the same time axis as power, clocks, memory, CPU
load and frame times. Its screenshots serve as evidence in bug reports
and analyses.

It is useful without the series too: the sensors of Intel and AMD GPUs,
CPU, RAM, fans and the frame data of Vulkan games show on any system,
only the driver's counters are missing then.

## Principles

- **No root.** gpuwatch runs as the user. What needs more (the RAPL
  energy counter, per-task memory stalls through taskstats) is either
  made readable by an optional udev rule or left to a privileged helper
  that does not exist yet, and gpuwatch works without it.
- **The window never waits for a source.** Sources that can block or take
  milliseconds are read in threads of their own: NVML, the fdinfo files
  of all processes, and the fans and board temperatures (an NVMe or SMART
  temperature is a command to the drive). The sampling thread reads only
  what takes microseconds.
- **Honest figures.** A value that could not be read is a gap, not a
  zero or a guess. A verdict that rests on figures that may not be the
  application's is marked as a guess, and its tooltip says why. Sums that
  miss time say how much of the time they cover.
- **Live, not a benchmark.** gpuwatch shows the last quarter hour at a
  glance and keeps about an hour. It does not record runs for later
  comparison yet.
- **Small overhead.** Reading all sources takes well below 1 % of a core
  at the default 4 Hz; drawing costs more and depends on the window size,
  see [Performance](performance.md).

## The systems it is built for

gpuwatch targets desktop and gaming systems: one CPU socket, one memory
node, one or two GPUs (often an integrated one beside a discrete one).

- **Several GPUs.** gpuwatch records every GPU it can read all the time,
  and the header switches between them. The Vulkan layer reports the GPU
  an application renders on (vendor, device and, where the driver has
  `VK_EXT_pci_bus_info`, the PCI address), and the bottleneck verdict
  takes the driver's figures of that GPU. Where it is not known, the
  busiest GPU stands in and a verdict that rests on its figures is
  marked as a guess. An application that renders on several GPUs at
  once is not supported; no current game is known to do that.
- **Several NUMA nodes.** Desktop systems rarely have them, but some do:
  dual-socket workstations, Threadripper and EPYC set to NPS2 or NPS4,
  Xeon with sub-NUMA clustering, CXL memory expanders. There the memory
  health (fragmentation, watermarks, free blocks) is that of the node
  worst off, as an allocation that fails on one node fails even when
  another has plenty; the details name the node. Separate views per node
  are not planned. The driver's block reserve and arena of the ogkm
  series only run on single-node systems.

## Not goals

- An in-game overlay: MangoHud does that well.
- Fan or clock control.
- Other operating systems than Linux.
