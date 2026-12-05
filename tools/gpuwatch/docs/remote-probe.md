# Remote probe (design)

Status: design, nothing implemented. Open points are marked as such.

gpuwatch shows another machine's GPU through a small probe that it
starts there over SSH. The probe reads sysfs and procfs on the target and
streams the readings back; gpuwatch draws them as if they were local.

Why: a Steam Deck in gaming mode, a headless box or a second PC has no
place (or no Qt, or no matching libraries) for gpuwatch's window. A
Flatpak cannot see other processes at all (own PID namespace), so it loses
fdinfo, the process lists and the thread statistics. The probe has none of
these limits and needs nothing installed on the target.

It also keeps gpuwatch's own load off the machine being measured:
drawing the charts costs CPU and GPU time on the same GPU that a game
uses, which a remote gpuwatch on another machine does not.

## Overview

```
gpuwatch (GUI, local)                       target
---------------------                       ------
remote host chosen in the dropdown
  ssh -o BatchMode=yes host  ---------->    ~/.cache/gpuwatch/gpuwatch-probe-<arch>-<hash>
  (copies the probe first if missing)         reads /sys, /proc, /dev/shm
  RemoteSource  <------ stdout ----------     streams readings
               ------- stdin ----------->     heartbeat, requests
```

## The probe binary

- Built from `gpuwatch-core`, which has no Qt dependency (only libc and
  POSIX headers), plus a small `main` (`src/probe/`).
- Built with `zig c++ -target x86_64-linux-gnu.2.28`: libc++ is linked
  statically, glibc dynamically with symbols no newer than 2.28, so one
  binary runs on SteamOS, Debian 10+, RHEL 8+ and Gentoo. Dynamic glibc
  keeps `dlopen()` working, which NVML needs on NVIDIA targets.
  Tested: core plus a `findGpus()` main, highest symbol version
  `GLIBC_2.16`, ran on a Gentoo desktop (NVIDIA, Intel) and a Steam Deck.
- Installed to `<libexecdir>/gpuwatch/gpuwatch-probe-<arch>`; gpuwatch
  picks the probe by the target's `uname -m`.

### Other architectures

The target may have another architecture than the machine gpuwatch runs
on (an ARM board, a RISC-V box). zig cross-compiles to every target from
one host without a cross toolchain or a sysroot: it brings its own
glibc stubs for each architecture and version. Tested with the core and
the `findGpus()` main, all from the same x86_64 host, about 450 KB each
when stripped:

| `-target` | `uname -m` on the target | Tested |
|---|---|---|
| `x86_64-linux-gnu.2.28` | `x86_64` | ran on Gentoo (NVIDIA, Intel), Steam Deck (AMD) and a second Gentoo PC (Intel) |
| `x86-linux-gnu.2.28` | `i686` | ran on the x86_64 Gentoo desktop (multilib) |
| `aarch64-linux-gnu.2.28` | `aarch64` | built only |
| `arm-linux-gnueabihf.2.28` | `armv7l` | built only |
| `riscv64-linux-gnu.2.28` | `riscv64` | built only |

This is unlike Gentoo's ABI flags, which on x86 offer only 32 and 64 bit
for the host's own multilib: the probe's targets are independent of the
host.

- meson option `probe_targets`, a list, default `['x86_64']`. Each entry
  builds `gpuwatch-probe-<uname -m>` with the matching `-target`; the
  table above is the mapping.
- A probe for another architecture can be added later without rebuilding
  gpuwatch: a separate build directory with only the probe,

  ```sh
  meson setup -Dapp=false -Dvulkan_layer=disabled -Dprobe=enabled \
      -Dprobe_targets=aarch64 build-probe
  meson compile -C build-probe
  cp build-probe/gpuwatch-probe-aarch64 ~/.local/libexec/gpuwatch/
  ```

  or, without meson, the one `zig c++` line the build uses (to be
  documented with the implementation).
- A musl target (`x86_64-linux-musl`) would give a fully static probe
  for Alpine and similar, but `dlopen()` of NVML (a glibc library) does not
  work there. Not planned for the first version.

### Optional for packagers

The probe is an optional part of the build. zig is not packaged
everywhere (Debian has none) and pulls in a second toolchain where it is
(Gentoo), so a distribution must be able to build gpuwatch without it.

- meson feature `probe`, default `disabled`: `enabled` builds the probe
  and fails if zig is missing; `auto` builds it when zig is found. A
  check fails the probe's build if `objdump -T` shows a `GLIBC_` symbol
  newer than 2.28. The default is `disabled` rather than `auto` because
  some packaging tools turn every `auto` feature on.
- The GUI's remote code (ssh, protocol, `RemoteGpuSensors`) is always
  built: it needs only Qt and the core. Nothing in it is behind `#ifdef`.
- At run time gpuwatch looks for probes in `<libexecdir>/gpuwatch/` and in
  a directory set on the Settings page (default
  `~/.local/libexec/gpuwatch/`), so a user of a package without the probe
  can drop in a prebuilt one (for example from a release download).
- Without any probe the "Remote" group of the dropdown is not shown; the
  Settings page keeps the host list editable and says that no probe was
  found and where gpuwatch looked.
- A probe for an architecture that is missing (an aarch64 target with only
  the x86_64 probe) gives a clear error on that host, the others still
  work.

## Starting it

1. `ssh -o BatchMode=yes [-p port] [-i key] user@host` with a control
   socket (`-o ControlMaster=auto -o ControlPath=$XDG_RUNTIME_DIR/gpuwatch/ssh-%C
   -o ControlPersist=60`), so the copy and the run share one login.
2. Handshake: one `sh -c` prints the target's `uname -m` and the names of
   the probes already in `~/.cache/gpuwatch/`. Linux has no multi-arch
   ("fat") binaries (FatELF was proposed and not merged), so gpuwatch
   must learn the architecture before it can choose a binary. It maps
   the answer to its probe (`i586`/`i686` to `x86`, `armv7l`/`armv8l`
   to `arm`, `arm64` to `aarch64`) and computes that probe's name,
   `gpuwatch-probe-<arch>-<hash>`. `<hash>` is a hash of the binary: a
   probe from another gpuwatch version never runs by accident, and
   several versions can coexist.
3. If that name is missing: copy the binary via
   `cat > ...tmp && chmod +x && mv` over the same connection. Old probes
   in that directory are removed at the same time, keeping the newest
   few. If gpuwatch has no probe for that architecture, it stops here
   with an error naming the architecture.
4. `exec ~/.cache/gpuwatch/gpuwatch-probe-<arch>-<hash>`.

With the control master, steps 2 to 4 are separate ssh calls on one
login. They could also run in one session: gpuwatch sends a small
script on stdin that prints the architecture, reads the binary from
stdin if gpuwatch answers with one, then execs it. Which of the two is
simpler is decided with the implementation.

The user's login shell on the target need not be POSIX (fish is common;
a `for ... do ... done` fails there). Every command is therefore sent as
one argument to `sh -c '...'`, quoted for that, and never relies on the
login shell's syntax.

### Output before the probe's

What the target prints before the probe starts must not break the
session. Where it comes from:

- sshd's `Banner` and ssh's own warnings go to stderr, not stdout; the
  motd is shown only to interactive logins with a terminal.
- The login shell's startup files run even for a command: sshd starts
  `<login shell> -c '<command>'`, bash then reads `~/.bashrc` (it does so
  when started by sshd), fish its `config.fish`. Whatever they print
  (`echo`, `fortune`, "stty: not a tty", a greeting) lands on stdout
  before our first line. This is the junk older Debian and Ubuntu setups
  are known for, and `sh -c` does not avoid it, as the login shell
  runs first.

So:

- ssh runs with `-T` (no terminal: no motd, no CR/LF translation) and
  `-o LogLevel=ERROR`; stderr is kept apart and only shown as the error
  message when the session fails.
- Every command gpuwatch sends starts by printing a marker line with a
  random nonce of this session (`gpuwatch-sync <nonce>`). gpuwatch drops
  everything on stdout up to that line, at most 64 KiB, and treats a
  missing marker as an error that names the first junk line, so a user
  sees what his startup files print.
- The probe's hello repeats the nonce (passed as an argument), and only
  from then on is stdout parsed as protocol. Output after the hello can
  only come from the probe itself.
- The binary is copied with `cat`, which only reads stdin, so the copy
  does not depend on a clean stdout; its size and hash are checked on
  the target before the `mv`.

Passwords are not supported: `BatchMode=yes` makes ssh fail instead of
asking. Deploying keys and accepting the host key (`known_hosts`) are left
to the user; gpuwatch shows ssh's error message (for example "Host key
verification failed") and does not ask itself.

## Never blocking the GUI

A remote host that is off, asleep or unreachable must never stall
gpuwatch, neither at start nor when it is chosen.

- No connection at start (see Lifetime); the start reads only local
  files, as today.
- ssh runs as a `QProcess`, driven only by its signals (`started`,
  `readyReadStandardOutput`, `finished`, `errorOccurred`); no
  `waitFor*()` anywhere in the GUI thread. Name resolution (mDNS for
  `.local` can take seconds) and the TCP connect happen inside ssh.
- Timeouts are ssh's own: `-o ConnectTimeout=5`, and
  `-o ServerAliveInterval=2 -o ServerAliveCountMax=3` for a connection
  that goes silent later. On top, gpuwatch gives up when no hello line
  arrived 10 s after choosing the host.
- While connecting, the view shows "connecting to <host>" with the time
  so far, and the dropdown stays usable: choosing another GPU kills the
  ssh process at once and switches without waiting for it.
- Quitting kills a running ssh and does not wait for it to finish. A
  control master left behind ends by itself after `ControlPersist`.
- Parsing the probe's lines happens in the GUI thread but is cheap
  (bounded line length, bounded counts); a flood of input is cut off and
  ends the session.

## Lifetime

- Only the host chosen in the dropdown is connected. Choosing another GPU,
  closing the window or quitting ends the connection.
- The probe exits when stdin reaches EOF or a write to stdout fails, so it
  dies with the SSH session even if gpuwatch crashes. As a second guard
  it exits after 10 s without a heartbeat from gpuwatch (a hung but open
  connection).
- No automatic connection at start: if a remote host was chosen last
  time, gpuwatch starts on a local GPU and offers the host, so a switched
  off Deck does not stall the start.
- Reconnect after a lost connection only while the host stays chosen,
  with a growing delay (1, 2, 4 ... 30 s).
- The history of a remote host is kept while gpuwatch runs; the time it
  was not connected shows as a gap in the charts.

## Where the cut goes

The view uses its channels in about 190 places (stores, fan lists, NVML
state, clients, links, problems ...). Mirroring the channels would mean
serializing all of that. Instead the cut goes below the channels, at
their sources:

**The probe reads, gpuwatch computes.** The probe sends raw readings
(counter values, file contents already parsed into numbers, the found
devices and sensors); the channels run locally on them, exactly as on
local readings. Derived values (rates, averages, levels, alarms) exist in
one place only.

Sources and what the probe does for each:

| Source | Local today | Remote |
|---|---|---|
| GPU list | `findGpus()` | probe runs it once, sends the list |
| GPU sensors | `GpuSensors` (`AmdGpu`, `IntelGpu`, `HwmonGpu`) | probe opens them, sends `sensors()` once and `read()` values per sample; local `RemoteGpuSensors : GpuSensors` |
| DRM clients | `DrmClients` thread | probe runs it and sends `Totals` (already a plain struct) |
| CPU, memory, fans | read `/proc` and `/sys` in the channels | **open:** give these channels a source interface like `GpuSensors`, or let them read through a file-access interface the probe answers |
| Thread CPU of the chosen game | `threadcpu` over `/proc/<pid>/task` | probe reads it for the pid gpuwatch names (request on stdin) |
| Frames | layer's rings in `/dev/shm`, mmapped | probe reads the rings and forwards new records; needs the layer installed on the target (see below) |
| NVML | `NvmlWorker` (Qt thread) | later; the probe can call `nvml.cpp` (in core) |

The first step of the implementation is to confirm this table against
the code: which channel reads what, and whether CPU, memory and fans are
better served by a source interface or by a file-access interface.

## Protocol

Two phases, like an HTTP protocol switch: a short text handshake, then
binary frames on the same stream.

**Text handshake.** It has to coexist with whatever the login shell
prints first (see above) and stays readable when the probe is run by
hand:

```
probe:    gpuwatch-sync <nonce>
probe:    gpuwatch-probe <protocol> <os> <arch> <nonce>
gpuwatch: switch <protocol>
probe:    switched
```

`<protocol>` is the protocol version. If gpuwatch does not speak the
probe's version it answers `bye <reason>` instead of `switch`, and the
probe exits; with the hash in the probe's name this only happens with
hand-copied probes. `<os>` is `linux` now, and leaves room for other
probes later (see Windows below).

**Binary frames.** After `switched` both directions carry frames:

```
u32 length   (of type and payload, little-endian)
u16 type
u8  payload[length - 2]
```

- Little-endian, fixed-width integers, IEEE 754 `double` for values
  (NaN for unreadable), strings as `u16 length` plus UTF-8 bytes.
- Frame types: device and sensor descriptions (once, and again when they
  change), a sample (the target's `CLOCK_MONOTONIC` time in ns and one
  value per described sensor, in description order), DRM client totals,
  frame records, errors; from gpuwatch: heartbeat, `watch-pid`, bye.
- Unknown frame types are skipped by their length, so a newer probe can
  add types without breaking an older gpuwatch of the same version.
- Hard limits on the reader side: frame length (1 MiB), string length,
  counts. A violation ends the session with an error; it never allocates
  what the peer asks for unchecked.
- Times: gpuwatch uses only differences of the target's clock and maps
  the first sample to its own.
- Size: a sample of about 100 values is about 800 bytes, at 4 samples
  per second a few kB/s; frame records add about 50 bytes per frame.
- Debugging: the probe has `--text`, which prints the same records as
  readable lines instead of frames, and the test suite has a decoder for
  captured streams.
- **Open:** whether samples carry all values or only changed ones;
  measured on the Deck first, likely not worth it at this size.

## Data layouts across architectures

Two layouts cross a boundary and must stay compatible:

- **The shm ring** between the layer and its reader (gpuwatch, or the
  probe) on the same machine. A 32-bit game's layer writes what a 64-bit
  gpuwatch or probe reads, so the layout must not depend on the word
  size. It never crosses machines, so it is in the machine's own byte
  order.
- **The wire protocol** between probe and gpuwatch on different
  machines: always little-endian, whatever the probe's or gpuwatch's
  architecture; a big-endian probe converts.

Rules for the shm layout (`layer/gpuwatch_shm.h`), as it already is:
fixed-width integers only (no `long`, `size_t`, pointers, `bool` or
enums), every `uint64_t` at an offset that is a multiple of 8 also
without the alignment rules of x86_64 (on i386 a `uint64_t` in a struct
is aligned to 4 only), explicit reserved fields instead of implicit
padding, and the 64-bit indexes that are read and written atomically on
their own cache lines (`alignas(64)`), which also gives 32-bit
architectures the 8-byte alignment their 64-bit atomics need.

Checked: `offsetof` of every field of the header and both record types,
and the header's size (576 bytes), taken from x86_64 and compiled as
`static_assert`s for x86, aarch64, armv7, riscv64, ppc64 (big-endian)
and s390x (big-endian) with zig: identical everywhere; a deliberately
wrong value fails as it should.

`gpuwatch_shm.h` carries these asserts for every field, in C and C++,
so a field added in the wrong place fails the build of the layer, the
32-bit one included. A test could additionally compile the header for
the other zig targets when zig is present.

## Windows (later)

Windows ships an OpenSSH server, so the same transport can reach a
Windows machine once there is a Windows probe (a separate program: no
sysfs or procfs there; D3DKMT statistics, PDH counters, NVML). The
handshake is what has to stay OS-neutral: the default shell there is
`cmd.exe` or PowerShell, so `sh -c` and `uname -m` do not exist. The
first command must work in both worlds (or gpuwatch tries the POSIX
form and falls back when it fails), and reports the OS and architecture
before anything else is copied or run.

## Settings

A list of remote hosts in `gpuwatch.conf`, edited on the Settings page:

| Field | Example |
|---|---|
| name | `steamdeck` |
| target | `deck@steamdeck.local` |
| port | empty (22) |
| identity file | empty (ssh's default and agent) |

Everything else (proxies, jump hosts, options) belongs in the user's
`~/.ssh/config`; gpuwatch passes the target as is, so a host alias works.

## Dropdown

The GPU dropdown gets a separate group "Remote" below the local GPUs, one
entry per host ("steamdeck (deck@steamdeck.local)"). After connecting, a
host with several GPUs shows them as sub-entries; with one GPU the host
entry stands for it. While connecting or after an error the view shows
the state and ssh's message.

## Security

- The probe runs as the SSH user, needs no root and changes nothing on the
  target except its own file in `~/.cache/gpuwatch/`.
- It reads only what that user may read; RAPL and fdinfo of other users'
  or capability-holding processes (gamescope, KWin) stay hidden, as
  locally.
- gpuwatch parses the probe's output strictly (numbers, bounded strings,
  bounded counts); a broken or hostile target can end the session but not
  more.

## The Vulkan layer on the target

The probe does not replace the layer. The layer is a library loaded into
each game on the target; without it there are no frame times to forward,
and the probe can only read rings that a layer on the target writes.

- The layer must match the target: its architecture, and both 64 and 32
  bit where 32-bit games run (Wine/Proton). Like the probe it can be
  built with zig against glibc 2.28, for both from one host:
  `zig c++ -target x86_64-linux-gnu.2.28` (and `x86-linux-gnu.2.28`)
  `-shared -fPIC -fvisibility=hidden` over the three layer sources gives
  a library that needs `GLIBC_2.18` at most and exports only the three
  layer entry points; libc++ is linked in and hidden, so it cannot clash
  with a game's own C++ runtime. Tested: the 64-bit build loads as
  instance and device layer in `vulkaninfo` (NVIDIA and Intel); presents
  with a window and the 32-bit build are not tested yet.
- Installing it is a change on the target that affects every Vulkan
  application there, so gpuwatch never does it on its own, and never
  from the sampling session. It is an explicit action on the Settings
  page, per host, or the user installs it by hand.

### Layer setup on the Settings page

Each remote host on the Settings page has a row "Frame layer" with its
state and the actions that fit it. Every check and action is a separate,
short ssh session (same handshake, marker and `sh -c` rules as the
probe's start), started only when the page is open or a button is
pressed; the sampling probe is not involved.

| State | How it is detected | Actions |
|---|---|---|
| not installed | no manifest of the layer in the user's or the system's layer directories | Install |
| installed, current | a manifest whose `library_path` points into `~/.cache/gpuwatch/layer/`, at libraries with the hash of the ones gpuwatch carries | Remove |
| installed, outdated | gpuwatch's manifest, other hash (an older gpuwatch, or a ring format the probe no longer reads) | Update, Remove |
| installed by someone else | a manifest of the same layer name whose `library_path` points elsewhere (a distribution package in `/usr`, a build installed by hand) | none; shows the path. The loader keeps only one layer of a name, so gpuwatch does not install a second one beside it. |

- Everything gpuwatch puts on the target lives in `~/.cache/gpuwatch/`,
  the layer's libraries in `~/.cache/gpuwatch/layer/<arch>-<hash>/`,
  beside the probes. Nothing needs to be remembered on either side to
  clean up: Remove deletes that directory's layer part, and deleting
  `~/.cache/gpuwatch/` by hand removes everything but the manifest. A
  list kept on the machine gpuwatch runs on would be lost when that
  machine is reinstalled.
- Only the manifest has to be elsewhere, in
  `~/.local/share/vulkan/implicit_layer.d/VkLayer_ogkm_gpuwatch.json`.
  It is gpuwatch's if and only if its `library_path` points into
  `~/.cache/gpuwatch/layer/`; that is how the states above are told
  apart, and gpuwatch never changes or deletes a manifest that points
  elsewhere.
- If the cache was cleaned and the manifest points at a missing library,
  the loader skips the layer with a warning and the applications run as
  without it; the Settings page shows "installed, library missing" with
  Reinstall and Remove.
- Open: whether the Steam Linux Runtime sees `~/.cache` of the user
  (it shares the home unless Steam's per-game home isolation is on, and
  then a `~/.gpuwatch` would be hidden too). pressure-vessel is believed
  to import host Vulkan layers itself from their manifests, rewriting the
  library paths (unverified). To test on the Deck with and without home
  isolation; if `~/.cache` turns out to be a problem, use `~/.gpuwatch`.
- Open: how one manifest serves both ABIs in the user's home. The
  host build uses ld.so's `$LIB`, which differs between distributions
  (`lib64`/`lib` on Gentoo, `lib`/`lib32` on Arch, multiarch paths on
  Debian). Alternatives: write the manifest for the target's `$LIB`
  (asked from its ld.so), or two layer names, one per ABI, where the
  loader skips the one whose library does not load in that process.
  To be decided with tests on the Deck and a Debian machine.
- The ring format between layer and probe carries a version; the probe
  reports a layer too old or too new for it instead of misreading it,
  and the Settings page shows that as "outdated".
- Open: whether games in the Steam Linux Runtime (pressure-vessel) load an
  implicit layer from `~/.local/share/vulkan/`, and whether they share
  `/dev/shm` with the host so the probe sees the rings.
- On the Steam Deck in gaming mode, gamescope's own overlay already shows
  frame times on the Deck itself; the layer is only needed to see them in
  gpuwatch.

## Later: remote layer settings

The layer reads its list of applications to leave out from
`~/.config/ogkm/gpuwatch-layer.conf` on the target. The Settings page
could edit that file per host over the same short ssh sessions as the
layer setup, so a Deck's layer is configured from the desktop. Not part
of the first version.

## Later: a local probe with root rights

The same transport works without SSH: gpuwatch could start the probe
locally through `pkexec` (or `sudo -n`) and read what only root may
read, RAPL, perf without lowering `perf_event_paranoid`, and the fdinfo
of KWin and gamescope (capabilities) or of other users' processes.
Conditions, if this is ever done:

- Only the installed, root-owned probe in `<libexecdir>`, never a copy
  in the user's home: a binary the user can write would give everything
  running as that user root on the next start.
- `pkexec` with a polkit action limited to that path (the password
  dialog is asynchronous, so the GUI does not block); `sudo -n` only
  where the admin set up a NOPASSWD rule for it, never a password prompt
  in gpuwatch.
- The probe as root accepts no input that names files; `watch-pid`
  only selects among processes it already reads.
- `setcap` on the probe instead (`cap_perfmon`, `cap_dac_read_search`,
  `cap_sys_ptrace`) needs no password, and hands those reads, including
  RAPL's side channel, to every local user who can run the probe. That
  is the user's or admin's choice to make: the docs explain the
  trade-off (as for the RAPL udev rule), and no default installation
  sets capabilities or installs a polkit action or sudo rule.

## First version

1. GPU list and GPU sensors (`RemoteGpuSensors`), CPU, memory.
2. DRM clients.
3. Fans, thread CPU, frames.
4. NVML on NVIDIA targets, aarch64.

Each step is usable on its own; step 1 already covers the Steam Deck's
main cards.
