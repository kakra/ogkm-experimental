# vashim: LD_PRELOAD workaround for the "can't update VA space" collisions

An LD_PRELOAD library for D3D12 games on the NVIDIA driver, plus offline tools
for its traces. It works around the stale-VA unmap of the closed user space
driver described in
[analysis/2026-10-28-vaspace-overlap.md](../../analysis/2026-10-28-vaspace-overlap.md)
and [issue #1][issue-1].

- **A workaround, not a fix.** The stale VA comes from the closed user space
  driver; the kernel modules cannot fix it (see the analysis).
- **Experimental.** Tested by Andrew Kapica with Cyberpunk 2077 2.5 (built-in
  benchmark) on an RTX 3090 in a VM with 620.73.04 and stock open modules,
  and on the [test system](../../docs/system.md) with Star Wars Jedi:
  Survivor in gameplay on an RTX 3080 Ti with 620.85.02 and this series
  ([evidence](../../evidence/2026-12-25-swjs-vashim/), earlier stands of
  this code, LD_PRELOAD and layer). Not tested on other GPUs, with other
  games or with 32-bit processes.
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
| `vashim-layer.c`, `VkLayer_vashim.json.in` | The library's second role, an implicit Vulkan layer that patches the NVIDIA libraries' GOT slots instead of `LD_PRELOAD` |
| `test-vashim.c` | Test of the library against a model of RM's map, unmap and free rules, no GPU needed |
| `test-got.c`, `test-got-target.c` | Test of the layer build's GOT patching, no GPU needed |
| `test-instance.c`, `test-instance-pair.c` | Test of the one-shim-per-process rule |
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
128 KiB) and drops that entry. It reads the file before the first tracked
request; the `START` line says whether the fix was found
(`shift_normalized 1`), or, when the log was opened before that (the layer
opens it in `vkCreateInstance`), says `-1` and a `SHIFT` line follows with
the value. `STATS`/`END` count the dropped entries
(`shift_dropped`), and `vashim-replay -s` replays a trace recorded with these
modules.

## Build and test

```sh
meson setup build tools/vashim
ninja -C build
meson test -C build
```

The build gives `libvashim.so`, the diagnostic `libvashim-sites.so` (also
logs which code location sends the NVIDIA ioctls, `LD_PRELOAD` only),
`va-collide`, `vashim-replay` and `vashim-check`. `libvashim.so` works both
with `LD_PRELOAD` and, if the Vulkan headers are found (option
`vulkan_layer`), as a Vulkan layer; the build then also writes the layer's
manifest.
The tests `linked`, `sites-plt` and `sites-mem` (30, 33 and 33 checks)
build the library with `-DVASHIM_TEST`, which sends the NVIDIA requests to
the RM model in `test-vashim.c` instead of the kernel; `got-lazy`, `got-now`
and `got-noplt` (8, 9 and 9 checks) patch the GOT of a small library that is
lazily bound and still unresolved, under RELRO, and built with `-fno-plt`
(`GLOB_DAT` slots), for `ioctl()` and `syscall()`; `instance` (7 checks)
loads several builds of the library; `core` (9 checks) runs the decision
core's shift rule at its boundaries. None needs a GPU; the logs go below
`build/test-logs/`.

## One shim per process

The dynamic loader maps a library file only once: `dlopen()` of a file that is
already loaded, also under another path or a hard link, returns the loaded
object (glibc compares device and inode). So `libvashim.so` preloaded and
then loaded again by the Vulkan loader as the layer is one instance, with one
table, one gate and one log; the layer's GOT patches find the slots already
pointing at the preloaded `ioctl()` and change nothing.

A second copy of the library (another file: another build, a copy in a
container) would be mapped again, track the same requests in tables of its
own, and its GOT patches would take the NVIDIA libraries' requests away from
the first copy. Every copy therefore exports the marker `vashim_instance`
with an active flag. A copy sets the flag in its constructor unless another
loaded copy has set it already; then it stays passive: it passes every call
through untracked, patches nothing, writes no `END` line, closes its log when
it is unloaded, and logs one `SKIP` line that names itself and the active
copy. Constructors run one at a time, so of copies loaded together (two
preloaded, say) exactly the first constructor wins. Copies from before the
active flag carry another marker and are not recognised.

## Use as a Vulkan layer

The layer puts the library into the processes that create a Vulkan
instance, through the Vulkan loader instead of `LD_PRELOAD`, and changes only
the NVIDIA libraries: it stores its `ioctl()` and `syscall()` in the GOT slots
of `libnvidia-glcore` and `libcuda` (the call sites the diagnostic build
found), so every other library of the process keeps calling libc and
processes without Vulkan are not touched. It patches when the first layer's
`vkCreateInstance` is called (the loader has opened the driver's libraries by
then, the driver has sent no request of the instance yet), and again after
every instance and device was created, for libraries loaded meanwhile; it
changes no Vulkan call. Each patched slot gets a `GOT` line in the log, each
pass that changed or failed a slot a `GOT_DONE` line. A slot under RELRO is
made writable for the store (by the same page rounding glibc uses) and
read-only again; a failed `mprotect` gives a `GOT_FAIL` line. A call that was
already in the lazy resolver when its slot was patched writes libc's address
back when it finishes; a later pass then patches the slot again and marks it
`was_reset 1`. The active library pins itself in memory when it is loaded,
since the loader unloads a layer when its last instance is destroyed. A
library loaded after the last instance or device was created (e.g. `libcuda`
opened late) stays unpatched.

The manifest enables the layer only when `VASHIM_ENABLE=1` is set
(`VASHIM_DISABLE=1` overrides it). Install it for the own user:

```sh
meson setup --prefix ~/.local -Dlibdir=lib64 build tools/vashim
meson install -C build
```

This installs `~/.local/lib64/libvashim.so` and
`~/.local/share/vulkan/implicit_layer.d/VkLayer_vashim.json`; the Steam Linux
Runtime takes both into the container. Launch options of the game:

```
VASHIM_ENABLE=1 NDX12_VASHIM_LOG=/path/to/logdir %command%
```

For a try from the build directory, without installing, write a manifest
whose `library_path` names `build/libvashim.so` into a directory of
its own and pass that directory in `VK_ADD_IMPLICIT_LAYER_PATH`.

## Use with Steam (LD_PRELOAD)

Launch options of the game:

```
LD_PRELOAD=$LD_PRELOAD:/path/to/libvashim.so NDX12_VASHIM_LOG=/path/to/logdir %command%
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
  unmap only fails. Since a free is not gated, its table update can also
  come after a map that follows it in the kernel; if RM reused the freed
  handle for that map, the update would drop the new entry (not seen, and
  not checked whether RM reuses handles that fast).
- A partial unmap drops the whole mapping from the table while RM keeps the
  rest; with a second mapping in the same VA object the corrective unmap
  could be sent while the remainder still blocks the map.
- A forked child inherits the table, the lock and the log descriptor; a
  fork while another thread held the lock or a gate leaves the child's
  tracked requests blocked (no `pthread_atfork` handlers).
- An NVIDIA ioctl from a signal handler that interrupted the library while it
  held its lock would deadlock.
- A free of a client handle scans the whole table.
- With `LD_PRELOAD`, `syscall()` is replaced for every system call of the
  process, not only the NVIDIA ones; the layer build replaces it only for
  `libnvidia-glcore` and `libcuda`.

The library does not hold its lock across the ioctl, and outside of
corrections it writes a log line only every 8192 tracked calls, so it is not
expected to cost frame rate (not measured). The lower average FPS in Andrew
Kapica's sessions with it is not isolated: it follows the session order (see
the analysis).

[issue-1]: https://github.com/kakra/ogkm-experimental/issues/1
[goblinflash]: https://github.com/GoblinFlash/Native-DX12-Linux
