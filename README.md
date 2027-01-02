# ogkm-experimental

Experimental patches for the
[NVIDIA open GPU kernel modules](https://github.com/NVIDIA/open-gpu-kernel-modules),
together with the measurements, traces and analyses that motivated them.

The patches are tested on one desktop system in daily use (gaming, a Wayland
compositor, several 4K displays). Every change is meant to be understandable
and reproducible on its own: each patch has a commit message explaining cause,
effect and fix, and the evidence for a problem lives next to the patch series.

**Status:** experimental. Use at your own risk. Only the series for the
current driver release is maintained; older series stay in the repository as
history and are not updated. The fork branches are force-pushed whenever the
series changes; the exported patches in this repository are the durable
history (see [docs/workflow.md](docs/workflow.md)).

The main patch source,
[gulafaran/open-gpu-kernel-modules](https://github.com/gulafaran/open-gpu-kernel-modules),
is a community branch maintained by Tom Englund. The patches collected here
are not meant to be merged upstream as they are.

## Disclaimer

These patches change a kernel driver. Only use them if you know what you are
doing and how to recover your system: if it no longer boots or the display
stays black, you need to be able to fix that yourself, e.g. by booting another
kernel or reinstalling the stock driver from a rescue system. There is no
support for this, neither for installing the patches nor for recovering from
them.

The patches are provided as is, without warranty of any kind (see
[LICENSE](LICENSE)). The author is not responsible for any damage, including
the unlikely cases of data corruption or damage to hardware. Use at your own
risk. No backup, no mercy. ;-)

## Current release

| Driver release | Series | Fork branch |
|---|---|---|
| 620.85.02 | [`patches/620.85.02/`](patches/620.85.02/) | [`ogkm/620.85.02`](https://github.com/kakra/open-gpu-kernel-modules/tree/ogkm/620.85.02) |

## Using a series

The series is built, tested and recommended as a whole, applied in the
order of its numbering (`patches/<release>/series`). Later patches build
on earlier ones. The table in `patches/<release>/README.md` documents
where each patch comes from; taking single patches or groups out of the
series is possible, e.g. with the help of an AI coding agent, but that is
untested and not maintained here.

The series changes `src/` as well as `kernel-open/`, so it needs the full
module source of the matching release. There are three ways to get it
onto a system, all described in [docs/installing.md](docs/installing.md),
which is written so that an AI coding agent can follow it as well:

- **Patch the distribution package** that builds the open modules from
  the full source (e.g. Gentoo user patches, an Arch `PKGBUILD`). The
  package manager then rebuilds the modules for new kernels and can roll
  back.
- **Build the fork branch by hand** and install the modules over those of
  the packaged driver of the same release, which keeps providing the
  user-space driver and the GSP firmware.
- The `kernel-open/` tree of the `.run` installer and of most DKMS
  packages ships parts of the driver only as prebuilt objects; the series
  cannot be applied there.

On a clone of the upstream repository:

```sh
git checkout -b ogkm 620.85.02
git am /path/to/ogkm-experimental/patches/620.85.02/*.patch
make modules -j$(nproc)
```

Or check out the fork branch directly (`git submodule update --init driver`).
The modules must be used with the GSP firmware and user-space components of
the same driver release, see the upstream README.

## What the series changes

The series aims at flat frame pacing and fewer stalls under memory
pressure:

- less fragmentation of system memory by the driver's allocations, which
  otherwise mixes page types and causes compaction stalls in the kernel,
  e.g. when games stream world data from the file system; an optional
  CMA pool keeps the driver's allocations together;
- fewer allocation stalls through pre-allocated memory pools;
- VRAM and the system memory fallback ("shared memory") used as the
  driver intends, instead of allocation requests failing because of
  driver bugs;
- fewer missed page flips (stutter and skipped frames) and shorter lock
  hold times in the display path.

Because allocations that used to fail now succeed, a game may use more
VRAM and system memory than with the stock driver. Games that kept
textures at lower resolution or loaded them late may now overflow VRAM
with settings that seemed to fit before; lowering texture settings a
little helps where an engine handles the VRAM budget poorly.
[HISTORY.md](HISTORY.md) and `analysis/` describe each change and how
it was measured.

## gpuwatch

![gpuwatch overview, dark colour scheme](tools/gpuwatch/docs/gpuwatch-overview-dark.png)

[gpuwatch](tools/gpuwatch/README.md) is a live monitor that comes with the
series: it charts the sensors the patched driver exposes through hwmon, the
diagnostic counters `vram_pressure` and `fix_hits`, the driver's own
system memory (`/proc/driver/nvidia/sysmem`), and NVML data such as
clock event reasons and PCIe traffic. See
[tools/gpuwatch/README.md](tools/gpuwatch/README.md) for features, building
and usage.

## Layout

| Path | Content |
|---|---|
| `driver/` | Submodule: [fork](https://github.com/kakra/open-gpu-kernel-modules) of the upstream repository, one branch `ogkm/<release>` per driver release |
| `patches/<release>/` | The series exported from the fork branch, applicable with `git am` to the upstream tag `<release>` |
| `userspace/` | Experimental patches for user space components outside the driver, such as [KWin](userspace/kwin/README.md); not upstream, under the licenses of the components they change |
| `evidence/` | Raw data per investigation: logs, traces, memory statistics, with the exact steps to capture them |
| `analysis/` | Summaries and evaluations that tie evidence, code paths and patches together |
| `docs/` | Workflow, building, test system, patch reviews |
| `tools/` | Export, check and log sanitizing scripts, `vram-pressure.py` for the counters of the series and `vidmem-analyze.py` for snapshots of the video memory map (see [docs/driver-internals.md](docs/driver-internals.md)); `tools/trace/` holds the tracing scripts used for the evidence; [`tools/gpuwatch/`](tools/gpuwatch/README.md) is a live monitor of the GPU sensors and the counters of the series; [`tools/vashim/`](tools/vashim/README.md) is an LD_PRELOAD workaround for the "can't update VA space" collisions (third-party); [`tools/host-tests/`](tools/host-tests/README.md) runs code paths of the series on the build host, without a GPU |
| `skills/` | [Agent skills](skills/README.md) that work outside this repository, such as diagnosing NVIDIA driver problems and preparing bug reports |
| `HISTORY.md` | What changed in the series per driver release, and why |

## Background

- [docs/driver-internals.md](docs/driver-internals.md): how the parts of the
  driver involved here work (sysmem allocation, PAT, locks, scanout memory,
  reading the kernel log, the counters and sensors of the series)
- [docs/tuning.md](docs/tuning.md): kernel and driver settings that helped,
  and how well each is backed by measurements
- [docs/xid-errors.md](docs/xid-errors.md): every Xid seen on the test
  system, what NVIDIA documents about it, and whether the series helps

## Patch sources

The series combines patches from several sources: open upstream pull
requests, the patch set maintained by Tom Englund
([gulafaran/open-gpu-kernel-modules](https://github.com/gulafaran/open-gpu-kernel-modules),
branch `patches`), and own fixes. Authorship is preserved in every patch;
`patches/<release>/README.md` lists the source of each one.

## How this was made

Analysis, tracing and most of the patches were done with the help of an AI
coding assistant (Claude by Anthropic), as the `Co-Authored-By` trailers in the
commits show. Every change was reviewed, built and run on real hardware by a
human before it went into a series, and results are reported as measured,
including what is still unverified.

## Reporting problems

Please use the issue templates; the test report form also takes reports
of systems where the series works. For problems that also occur with the
unpatched driver of the same release, report them to
[NVIDIA/open-gpu-kernel-modules](https://github.com/NVIDIA/open-gpu-kernel-modules/issues)
instead.

## License

Patches are derived from the NVIDIA open GPU kernel modules and are under the
same terms (MIT, dual MIT/GPLv2 when linked into a Linux kernel module).
Everything else in this repository is under the same terms, see
[LICENSE](LICENSE), except the patches in `userspace/`, which are under the
licenses of the components they change (see the README in each folder).
