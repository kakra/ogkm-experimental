# Building gpuwatch in an Arch Linux distrobox

Where the host lacks Qt 6, meson or a recent compiler, or should stay
untouched, gpuwatch can be built and run in an Arch Linux
[distrobox](https://distrobox.it/). The box shares the home directory,
`/sys`, `/proc`, `/dev` and the process list with the host, so gpuwatch
inside it sees the GPUs, their clients and the games as it would on the
host.

Tested with an `archlinux:latest` box (glibc 2.44, Qt 6.12.1, GCC 16.2,
meson 1.12.1): the build and all 39 tests pass, and gpuwatch starts.

## 1. Create the box

```sh
distrobox create --name arch --image docker.io/library/archlinux:latest
distrobox enter arch
sudo pacman -Syu --needed base-devel meson ninja qt6-base vulkan-headers \
    vulkan-icd-loader which git
```

## 2. Build and test

Inside the box:

```sh
cd /path/to/ogkm-experimental/tools/gpuwatch
meson setup build
meson compile -C build
QT_QPA_PLATFORM=offscreen meson test -C build
./build/gpuwatch
```

`QT_QPA_PLATFORM=offscreen` lets the tests that create widgets run
without opening windows.

## 3. Install and start from the host

Install inside the box, then export the desktop entry, so gpuwatch
appears in the host's application menu and starts in the box (this step
is not tested yet):

```sh
meson setup --prefix ~/.local/share/gpuwatch-arch build-install
meson install -C build-install
distrobox-export --app ~/.local/share/gpuwatch-arch/share/applications/gpuwatch.desktop
```

A separate prefix keeps the box's binary out of the host's `~/.local/bin`:
the home is shared, but a binary built in the box needs the box's
libraries and does not start on the host (see below). From a host shell,
`distrobox enter arch -- ~/.local/share/gpuwatch-arch/bin/gpuwatch` starts
it too.

The Vulkan layer is different: it is loaded into the games, which run on
the host with the host's libraries. Build and install it on the host (or
in a box with the host's distribution), not in the Arch box.

## Copying the binary to another system

A binary from the box runs elsewhere only where glibc and Qt are at least
as new as in the box. Arch is a rolling release, so that is rarely the
case: a build from the box above needs `Qt_6.12` and `GLIBC_2.38`, and
fails on a Steam Deck with SteamOS 3.9.5 (Qt 6.11, glibc 2.43) with
``version `Qt_6.12' not found``. To see what a build needs:

```sh
objdump -T build/gpuwatch | grep -oE '(GLIBC|GLIBCXX|Qt)_[0-9.]+' | sort -Vu | tail
```

To build for an older Arch-based system, the box can be pinned to the
[Arch Linux Archive](https://wiki.archlinux.org/title/Arch_Linux_Archive)
at a date before that system's packages (not tested):

```sh
echo 'Server=https://archive.archlinux.org/repos/2026/10/23/$repo/os/$arch' \
    | sudo tee /etc/pacman.d/mirrorlist
sudo pacman -Syyuu
```

## Steam Deck

For the Steam Deck, and other machines where gpuwatch's window has no
place (gaming mode, headless), the planned way is the
[remote probe](remote-probe.md): gpuwatch runs on the desktop and reads
the Deck over SSH, with nothing to build or install on the Deck.

What gpuwatch can read on a Deck (SteamOS 3.9.5, measured as the user
`deck`):

- The GPU's busy share, clocks, temperature and power (slow PPT) from
  amdgpu's sysfs and hwmon files, and `gpu_metrics` (format 2.4) with the
  power of CPU, SoC, GPU and each core.
- VRAM and GTT. The VRAM is a fixed 1 GiB carveout that games always
  fill; the rest of their memory is in the GTT.
- Per process, from `/proc/<pid>/fdinfo`: memory and engine time of the
  user's processes, except gamescope and KWin, which the kernel hides
  because of their capabilities.

Root only, and lost at the next reboot when granted by hand: the RAPL
energy counters (`chmod o+r /sys/class/powercap/intel-rapl:*/energy_uj`;
the zone `core` in sysfs is only the first core) and perf
(`sysctl kernel.perf_event_paranoid=0`; `power_core/energy-core` per
core).
