# <Symptom in a few words> (<YYYY-MM-DD>)

## Setup

- System: see `docs/system.md` (note any difference here)
- Driver: <release>, stock / series `ogkm/<release>` at `<commit>`
- Kernel: <version>, uptime at capture: <time>
- Workload: <game or application, launch options, relevant env variables>

## Steps

1. <exact steps to reproduce, including what ran in the background>
2. <capture commands, e.g. `sudo tools/trace/nv-sysmem-fail-trace.sh out.txt`>
3. <for a series build: `/proc/driver/nvidia/vram_pressure` and `fix_hits`
   before and after, or `tools/vram-pressure.py record` during the run>

## Files

| File | Content |
|---|---|
| `<file>` | <what it is, how it was captured> |

## Result

<What the data shows, with quoted log lines and timestamps. Separate what is
measured from what is inferred.>

## Open questions

- <what is still unknown, and how to find out>
