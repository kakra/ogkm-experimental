# Frame data (Vulkan layer)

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

With the file, the layer reports the swapchain: its image size, present
mode (FIFO is vsync), image format and colour space, which tells HDR
output (HDR10, HLG, scRGB) from SDR. The application choice of the
Frames page names size, mode and a colour space other than sRGB
("2560×1440 · FIFO · HDR10"), its tooltip all four. A game that
recreates its swapchain (a new window size, vsync switched) presents on
a new one; the layer gives it a file at once, without the wait for 2 s
and 120 presents below.

An application that presents on several swapchains at once (a
launcher's or an overlay's beside the game's) has one main swapchain:
the one with the most presents in the last second, of equals the
larger. Only its frames count, and its size, present mode and colour
space drive the statistics, the bottleneck verdict, the output the
application is matched to and the Optimize page; the tooltip of the
application choice lists the others with their frame rates as not
counted.

With the file, the layer also reports the GPU the swapchain's device runs on:
the vendor and device ID of its physical device and, where the driver has
`VK_EXT_pci_bus_info`, its PCI address. gpuwatch uses it to take the
driver's figures of that GPU for the [Bottleneck](bottleneck.md) verdict.

The layer locks the pages it writes on every present and submit in RAM
(`mlock`): the file of each swapchain (some 260 KiB) and the GPU timing
of each device (some 180 KiB). Each record of a ring is written only
about once a minute at 60 fps, so under memory pressure its page could
be swapped out meanwhile and fault back in on the game's presenting
thread, and the measuring would stall the game it measures. Locking
needs no privileges up to `RLIMIT_MEMLOCK` (usually 8 MiB); beyond it
the layer works on unlocked, and the tooltip of the application choice
says that its memory is not locked. Nothing else of the game is locked.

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
[32-bit builds](building.md#32-bit-builds).
