# Usage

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
`gpuwatch-layer.conf` (see [Frame data](frame-data.md)) line by
line, keeping comments and entries it does not know. Edited outside
gpuwatch, they apply live, about 300 ms after saving, and the page follows;
fields changed on the open page keep their value, and the field being typed
in keeps its focus and cursor. Where a sensor's Show or Group is Auto, the
choices Auto does not pick are dimmed. A fan newly hidden keeps its line
until the next start, temperatures are chosen at the start, and the layer
reads its list when an application starts.
