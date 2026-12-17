# Building and installing

Needs Qt 6 (Core, DBus, Gui, Widgets; Test for the tests), meson and ninja;
the Vulkan headers for the layer (`-Dvulkan_layer=disabled` builds without
it); libpipewire 0.3 for the audio graph (`-Dpipewire=disabled` builds
without it); libdrm for the display outputs' refresh rate and VRR state
(`-Dlibdrm=disabled` builds without it). `-Dtests=false` leaves the tests out, e.g. for a package build. The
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
Arch Linux distrobox: see [docs/distrobox.md](distrobox.md), which
also covers the Steam Deck.

## 32-bit builds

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

## CPU power and the udev rule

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
