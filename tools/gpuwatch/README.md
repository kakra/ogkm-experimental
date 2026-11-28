# gpuwatch

gpuwatch is a live monitor for NVIDIA GPUs running the driver with the ogkm
patch series. It charts the sensors that the series exposes through hwmon,
the diagnostic counters it adds (`vram_pressure`, `fix_hits`), and, where
available, NVML data such as clock event reasons, PCIe traffic and fans. It
is meant for watching what the driver does while a game or a desktop runs,
and for screenshots in bug reports.

![gpuwatch overview, dark colour scheme](docs/gpuwatch-overview-dark.png)

## Features

- **Logarithmic time axis.** Each chart shows the last 15 minutes. The last
  seconds keep one bucket per sample; older samples are merged into ever
  wider buckets (min, max, mean), so short spikes stay visible. The store
  keeps about an hour.
- **Overview and detail pages.** A sidebar switches between the overview of
  all cards and one detail page per card. A detail page shows the card's
  chart in large, a table of min, max and mean over the last 10 s, minute
  and quarter hour, and a reference chart of a related sensor on exactly the
  same time axis (for example GPU clock under Power); chips switch between
  the reference options.
- **State strips.** Under the main chart of a detail page, thin bands show
  the clock event reasons (Power, Clocks; only the thermal ones on
  Temperature), the performance state (Clocks, Utilization) and the PCIe
  link generation (PCIe).
- **Crosshair.** On a detail page, the mouse over a chart or strip draws a
  vertical line in all of them, with a tooltip listing the age and the
  values of all series at that time.
- **Status bar.** LEDs for the NVML clock event reasons and for activity of
  `vram_pressure` and `fix_hits`; an LED glows on for 5 s after its
  condition ends, and its tooltip gives the share of the last minute it was
  active. Clicking an LED opens the matching detail page. Badges show the
  performance state and the current PCIe link (maximum in the tooltip). The
  labels shorten or disappear in narrow windows.
- **Values.** Cards with two series show both values with a small key
  (line swatch and name). Pointing at a value dims the other series. Each
  series has a 10 s average line (the "Avg" button switches them). Shown
  numbers are smoothed over about a second; charts and statistics use the
  raw values.
- **Appearance.** Light, dark or automatic colour scheme; own title bar with
  rounded corners (optional); the redraw rate (1 Hz, 4 Hz, 30 fps, 60 fps)
  is a menu; sampling always runs at 4 Hz.
- **Screenshot button.** Saves the current page as PNG at full resolution,
  with a footer naming GPU, driver and time, and copies it to the clipboard.
- **Keep above.** A pin button keeps the window above others: on X11 and
  XWayland through the window manager hint, on Wayland under KWin through a
  short KWin script over D-Bus; elsewhere the button is hidden.

## Data sources

gpuwatch finds the first hwmon device named `nvidia`
(`/sys/class/hwmon/hwmon*/name`) and reads, with the labels of the ogkm hwmon
patch:

| File | Shown as |
|---|---|
| `power1_input`, `power1_cap` | Power, with the cap as range |
| `freq1_input` (label `gpu`), `freq2_input` (label `mem`) | Clocks |
| `temp1_input` (label `gpu`), a `temp` with label `mem` if present | Temperature |
| `gpu_busy_percent`, `mem_busy_percent` | Utilization |
| `mem_info_vram_used`, `mem_info_vram_total` | Video memory |

The ogkm series also adds `/proc/driver/nvidia/vram_pressure` and
`/proc/driver/nvidia/fix_hits`; their counters are summed per file and shown
as Driver events. The GPU name, device minor, VBIOS and driver version come
from `/proc/driver/nvidia/gpus/<pci-address>/information` and
`/proc/driver/nvidia/version`. The PCIe link badge reads
`current_link_speed` and `current_link_width` of the PCI device in sysfs.

NVML is optional: gpuwatch loads `libnvidia-ml.so.1` at run time with
`dlopen` (no build dependency) and reads it in a thread of its own, every
250 ms: clock event reasons, performance state, the PCIe byte counters
(field values 197/198, falling back to the sampled throughput query), and
once a second the fan speeds and the PCIe replay counter.

Without a source, the parts that need it are left out and the rest works:

- **No ogkm hwmon device:** no sensor cards; the header says so.
- **No `vram_pressure`/`fix_hits`:** no Driver events card or LEDs.
- **No NVML:** no clock event reason LEDs and strips, no performance state,
  no PCIe and Fans cards; the status bar says "NVML unavailable" and its
  tooltip says why. The PCIe link badge still works.

## Building and installing

Needs Qt 6 (Core, DBus, Gui, Widgets; Test for the tests), meson and ninja.

```sh
cd tools/gpuwatch
meson setup build
meson compile -C build
meson test -C build
./build/gpuwatch
```

To install for the current user, including the desktop file and the icon
(the compositor finds the window icon through `gpuwatch.desktop`):

```sh
meson setup --prefix ~/.local build-install
meson install -C build-install
```

Inside a distrobox the installed binary runs only in the box, while the
desktop file in the shared home is read by the host. Either change its
`Exec=` line to `distrobox enter <box> -- gpuwatch`, or create a host entry
with `distrobox-export --app gpuwatch` from inside the box (and remove the
one installed by meson to avoid a duplicate).

## Usage

Command line options:

| Option | Meaning |
|---|---|
| `--page NAME` | start on a page, by its name in the sidebar (e.g. `power`) |
| `--server-decorations` | use the window manager's title bar and frame |
| `--hwmon DIR` | hwmon directory to read (default: the first named `nvidia`) |
| `--proc DIR` | directory of `vram_pressure` and `fix_hits` (default `/proc/driver/nvidia`) |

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

## Performance

At the default 4 Hz redraw rate gpuwatch used about 8 to 10 % of one CPU
core in fullscreen on a 3840×2160 display at 125 % scaling, measured on a
busy system. Most of that is per-frame work in Qt itself: on Wayland Qt
clears and copies the repainted area of its buffers, which grows with the
number of pixels, so 4K costs more than a smaller window. In a window of
1920×1080 device pixels 30 fps took about 13 % and 60 fps about 25 %.
"Smooth" draws wider antialiased lines and bands and costs several times
the drawing time. Reading the sensors is negligible (below 0.1 % of a
core at 4 Hz).

## Limitations

- NVIDIA only, and the sensor cards need the hwmon device of the ogkm
  series.
- No recording or export of the data yet; only screenshots.
- With the own title bar (the default), KWin draws no shadow around the
  window and offers no window menu on the title bar; its keyboard shortcuts
  still work. `--server-decorations` brings the normal frame back.
