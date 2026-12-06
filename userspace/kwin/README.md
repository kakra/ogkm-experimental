# KWin patches

Experimental patches for [KWin](https://invent.kde.org/plasma/kwin), the
Plasma compositor, that came up while investigating memory fragmentation on
the test system. They are not part of the driver series and are not upstream:
no merge request has been opened yet.

| Folder | Applies to | Source branch |
|---|---|---|
| [`6.8.4/`](6.8.4/) | KWin tag `v6.8.4` | `kakra/6.8-backports` (09e0359f6e) |
| [`master/`](master/) | KWin `master` at d4afb5440f | `kakra/shm-lazy-udmabuf` (8afa35d4d0) |

Both folders hold the same change, exported with `git format-patch` from a
local KWin clone; the 6.8.4 version is a cherry-pick of the master one.
`sources.tsv` in each folder names the source of each patch.

## wayland: create the udmabuf of a shm buffer on first use

### What it changes

`ShmClientBuffer` creates a udmabuf for every `wl_shm` buffer in its
constructor. `UDMABUF_CREATE` pins all pages of the buffer with
`memfd_pin_folios()`, and every reference and release of the buffer adds a
`DMA_BUF_IOCTL_SYNC`. The udmabuf is only used by
`EglDisplay::importBufferAsImage()`, which by default does not import
udmabufs on NVIDIA and i915. On those GPUs every shm buffer is pinned and
unpinned without being used.

The patch creates the udmabuf the first time `udmabufAttributes()` is
called, and checks `KWIN_DISABLE_UDMABUF_IMPORT` and the GPU type before
asking for it in `importBufferAsImage()`. On NVIDIA and i915 no udmabuf is
created any more; on other GPUs the behaviour stays the same, only later.

### Why

Pinned shmem pages cannot be migrated. Pages that were allocated as
movable and then pinned in place stay as unmovable pages inside movable
pageblocks, which compaction cannot clean up, so free higher-order blocks
(2 MiB and up) become scarce.

Measured on the test system (see [docs/system.md](../../docs/system.md))
before the patch: with Chrome and Discord open, `kwin_wayland` pinned about
500,000 pages in eight minutes. The raw data of that count is not in this
repository.

### Status

- Built and installed on the test system as KWin 6.8.4 (Gentoo, user patch,
  see below); the build log shows the patch applied, and the running
  `kwin_wayland` is that build, running since 2026-12-03 on NVIDIA.
- Measured on 2026-12-06 with the patched 6.8.4: `kwin_wayland` created
  no udmabuf in about 15 minutes while a video played in Chrome, Google
  Maps was zoomed, and 007 First Light was started until VRAM was full.
  Before the patch, `kwin_wayland` pinned about 500,000 pages in eight
  minutes with a lighter load (Chrome and Discord). The probe attached
  and its counter stayed empty:

  ```sh
  sudo bpftrace -e 'tracepoint:syscalls:sys_enter_ioctl /comm == "kwin_wayland" && args->cmd == 0x40187542/ { @udmabuf_create = count(); }'
  ```

  `0x40187542` is `UDMABUF_CREATE`. bpftrace 0.26 warns about an address
  space mismatch on `args->cmd`; the value is read from the tracepoint
  context and the filter works.
- In the same 15 minutes `/proc/vmstat` counted no direct compaction
  (`compact_stall` and `compact_fail` +0), but `pgmigrate_fail` grew by
  67,535 against 257,770 successful migrations, so about 20 % of page
  migrations still fail, and zone Normal had no free block of 256 KiB or
  more. Something else still holds pages; which allocations that are is
  not measured. Unmovable system memory of the NVIDIA driver under VRAM
  pressure is a suspicion, not verified.
- Not measured: the fragmentation with and without the patch on
  comparable boots. Without a baseline from an unpatched boot, fewer
  compaction stalls cannot be attributed to the patch.
- The `master` version was neither built nor tested.
- Not tested on AMD or i915.

## Applying on Gentoo

Copy the patch for the installed KWin version into the user patch directory
and rebuild:

```sh
sudo mkdir -p /etc/portage/patches/kde-plasma/kwin
sudo cp userspace/kwin/6.8.4/*.patch /etc/portage/patches/kde-plasma/kwin/
sudo emerge --oneshot kde-plasma/kwin
```

The build log names the patch (`Applying 0001-wayland-...patch`). Restart
the Plasma session to run the new `kwin_wayland`. For a live ebuild
(`kwin-9999`) use the `master` folder.

Other distributions: apply with `git am` or `patch -p1` to the matching
KWin source.

## License

The patches modify KWin and are under the licenses of the files they
change (GPL-2.0-or-later and LGPL-2.1-only OR LGPL-3.0-only, see the SPDX
headers in KWin), not under the license of this repository.
