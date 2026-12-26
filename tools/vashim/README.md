# vashim: LD_PRELOAD workaround for the "can't update VA space" collisions

An LD_PRELOAD library for D3D12 games on the NVIDIA driver, plus offline tools
for its traces. It works around the stale-VA unmap of the closed user space
driver described in
[analysis/2026-10-28-vaspace-overlap.md](../../analysis/2026-10-28-vaspace-overlap.md)
and [issue #1][issue-1].

- **A workaround, not a fix.** The stale VA comes from the closed user space
  driver; the kernel modules cannot fix it (see the analysis).
- **Experimental.** Tested by Andrew Kapica with one game (Cyberpunk 2077 2.5,
  built-in benchmark), one GPU (RTX 3090 in a VM) and one driver version
  (620.73.04, stock open modules). Not tested with this series, on other
  GPUs, other games, gameplay or 32-bit processes.
- **x86-64 only.** It forwards system calls with the `syscall` instruction;
  the build refuses other architectures.

## Origin

Written and provided by Andrew Kapica ([GoblinFlash][goblinflash]) as
`2026-12-05-vashim-mit.tar.gz`, SHA-256
`d4ad2039e1ddc90b7c709e1fc8d1b173fe0f22dc90c2504929481e2c8c652f2c`. MIT
license, copyright (c) 2026 Andrew Kapica, see [LICENSE](LICENSE).
`meson.build` and this README were added here. The sources were imported
unchanged; later changes made here are in the Git history of this directory
(the first: [Kernel fix `dma_unmap_shift_normalized`](#kernel-fix-dma_unmap_shift_normalized)). The archive's prebuilt binaries and its own README
are not included; its results are summarized in the analysis.

| File | Content |
|---|---|
| `vashim.c`, `vashim-core.c`, `vashim-core.h` | The library; `vashim-core.c` holds the decision logic, shared with `vashim-replay` |
| `test-vashim.c` | Test of the library against a model of RM's map, unmap and free rules, no GPU needed |
| `test-core.c` | Test of the decision core's rule for normalized shifted unmaps, at its boundaries |
| `trace-rm-map.bt` | bpftrace script: every RM DMA map, unmap and object free with handles, VA, flags and returned status |
| `va-collide.c` | Explains every refused map in a trace: the mapping that still occupies the VA object and the unmaps sent for it |
| `vashim-replay.c` | Runs the library's decision logic over a trace and reports where it would have acted |
| `vashim-check.c` | Checks a library log against a trace recorded at the same time |
| `trace-read.h` | Trace reader shared by the three tools |

## What it does

The library defines `ioctl()` and `syscall()` and passes every call to the
kernel unchanged. For the RM escapes map (0x57), unmap (0x58) and free (0x29)
it records the results in a table of the process's live mappings (65536
entries, no allocation). It acts in one case only:

1. An unmap of a VA object fails with `NV_ERR_OBJECT_NOT_FOUND` (0x57) while
   exactly one mapping of that object is tracked at another VA, and the
   unmap's size is 0 or that mapping's length.
2. The same thread's next map into the object is of the same memory, offset
   and length.

It then sends the unmap at the tracked VA first, then the original map. If a
map, unmap or free arrives wrapped in `NV_ESC_IOCTL_XFER_CMD`, or the table
fills up, it stops acting for the rest of the process and only passes calls
through.

### Kernel fix `dma_unmap_shift_normalized`

The kernel modules of this series turn a full-length unmap whose VA lies less
than one big page above the start of the VA object's only mapping into an
unmap of that mapping, and report success. The library sent its own copy of
the request to the table, which named no tracked VA, so the entry stayed;
after the remap that follows, the object counted two mappings and the
library never acted on it again. When `/proc/driver/nvidia/fix_hits` has a
`dma_unmap_shift_normalized` line, the library now applies the same rule
(exactly one tracked mapping, same length, VA above its start by less than
128 KiB) and drops that entry. The `START` line says whether the fix was
found (`shift_normalized 1`), `STATS`/`END` count the dropped entries
(`shift_dropped`), and `vashim-replay -s` replays a trace recorded with these
modules.

## Build and test

```sh
meson setup build tools/vashim
ninja -C build
meson test -C build
```

The build gives `libndx12vashim.so`, the diagnostic `libndx12vashim-sites.so`
(also logs which code location sends the NVIDIA ioctls), and `va-collide`,
`vashim-replay` and `vashim-check`. The tests `linked`, `sites-plt` and
`sites-mem` (30, 33 and 33 checks) build the library with `-DVASHIM_TEST`,
which sends the NVIDIA requests to the RM model in `test-vashim.c` instead of
the kernel; `core` (9 checks) runs the decision core's shift rule at its
boundaries. None needs a GPU; the logs go below `build/test-logs/`.

## Use with Steam

Launch options of the game:

```
LD_PRELOAD=$LD_PRELOAD:/path/to/libndx12vashim.so NDX12_VASHIM_LOG=/path/to/logdir %command%
```

- `$LD_PRELOAD` keeps the Steam overlay in the list. The library path must
  not contain spaces or colons.
- The Steam Linux Runtime mounts the library's directory read-only, so the
  log directory has to be elsewhere, in a directory only the own user can
  write to.
- The log is `<logdir>/vashim-<pid>.log`, mode 0600, one per process: `START`,
  one `FIX` line per corrective unmap, `STATS` every 8192 tracked calls and
  `END` at exit. If the log cannot be opened, the error goes to stderr and
  the calls still pass through.

## Threads

Every map and unmap passes a gate of its VA object (4096 buckets hashed by
client and handle). A fix is only sent when no other request of the object
is in the kernel at that moment; otherwise it is skipped, the map goes out
as in stock, and `STATS`/`END` count it as `fixes_skipped_busy`. While a
corrective unmap is in the kernel, new maps and unmaps of the object wait for
it and for the original map that follows. The traces showed the driver
sending these requests one at a time per object, so the counter should stay
at 0; objects sharing a bucket only make a request wait or a fix skip without
need. Test cases 12 and 13 hold requests in the RM model to check both
directions. A thread is not cancelled while the library handles one of its
requests (case 14): it would leave the lock held or a gate counted busy.

## Known limits

From the review of the sources; none of these was seen in Andrew
Kapica's test sessions:

- The core decides under the lock, the requests go to the kernel outside
  it. Since the gate per VA object (see "Threads" above) no other map or
  unmap of the object runs between the decision and the original map; a
  free of the object or of its memory is not gated, but then the corrective
  unmap only fails.
- A partial unmap drops the whole mapping from the table while RM keeps the
  rest; with a second mapping in the same VA object the corrective unmap
  could be sent while the remainder still blocks the map.
- A forked child inherits the table, the lock and the log descriptor.
- An NVIDIA ioctl from a signal handler that interrupted the library while it
  held its lock would deadlock.
- A free of a client handle scans the whole table.
- `syscall()` is replaced for every system call of the process, not only the
  NVIDIA ones.

The library does not hold its lock across the ioctl, and outside of
corrections it writes a log line only every 8192 tracked calls, so it is not
expected to cost frame rate (not measured). The lower average FPS in Andrew
Kapica's sessions with it is not isolated: it follows the session order (see
the analysis).

[issue-1]: https://github.com/kakra/ogkm-experimental/issues/1
[goblinflash]: https://github.com/GoblinFlash/Native-DX12-Linux
