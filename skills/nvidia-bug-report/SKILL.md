---
name: nvidia-bug-report
description: Use when diagnosing an NVIDIA GPU driver problem on Linux (Xid errors, flip or page-flip timeouts, hangs, crashes, black screens, failed resume, stutter) or when preparing a report for the NVIDIA developer forum, linux-bugs@nvidia.com or NVIDIA/open-gpu-kernel-modules, including collecting nvidia-bug-report.log.gz.
---

# NVIDIA diagnostics and bug reports

## Overview

Distinct NVIDIA driver problems often look the same (black screen, frozen
compositor, flip timeout). A report is only useful when it describes one
problem precisely, carries the driver's own bug report archive, and keeps
what was measured apart from what is assumed. Agents tend to start
analysing and forget the archive; collect it first, in the same boot.

NVIDIA's own instructions are the driver README (chapter "NVIDIA Contact
Info and Additional Resources") and the forum post "If you have a problem,
PLEASE read this first" ([forum-howto]). The forum post dates from 2012
and still asks for `startx -- -logverbose 6` and MPlayer/VDPAU traces; its
core (description, reproduction steps, `nvidia-bug-report.log.gz`,
descriptive title) still applies, the X and VDPAU specifics only to such
setups.

The README of the installed version is where the distribution puts it
(`find /usr/share/doc -ipath '*nvidia*' -name 'README.txt*'`; the `.run`
installer uses `/usr/share/doc/NVIDIA_GLX-1.0/`) and online at
`https://download.nvidia.com/XFree86/Linux-x86_64/<version>/README/`.
Chapter numbers below are those of the 620 series and may shift.

The scripts this skill refers to are in `scripts/` next to this file. Run
them with `bash`, by their full path.

If the project being worked on has its own rules for logs and evidence
(`AGENTS.md`, `CLAUDE.md`, contribution guides), they apply in addition.

## Order of work

1. **Symptom and reproduction first.** Write down what is seen, when it
   started (driver, kernel, compositor or game update), how often, and the
   exact steps that trigger it. Note the time of the event, so the logs
   can be matched.
2. **Collect the archive in the same boot** (see below), before rebooting
   and before testing fixes.
3. **Check the known causes** (see "Checks") before suspecting the driver.
4. **Analyse.** Keep raw files and the evaluation apart: what was run and
   captured, then what it means.
5. **Report** (see "Writing the report"), after the privacy review.

## Collecting nvidia-bug-report.log.gz

The script ships with the driver (`nvidia-bug-report.sh`, usually in
`/usr/bin`). It must run as root; without root it refuses to run. It
writes `nvidia-bug-report.log.gz` to the current directory, owned by
root; run it outside of any git checkout, or make sure the archive is
not committed.

| Situation | Command |
|---|---|
| Normal | `sudo nvidia-bug-report.sh` |
| `gzip` is `pigz` (check `readlink -f "$(command -v gzip)"`, also in `/sbin` and `/usr/sbin`) | `sudo bash <skill dir>/scripts/nvidia-bug-report-pigz.sh` |
| The script hangs or the system is unstable | add `--safe-mode` |
| Hard hangs, need CPU backtraces | add `--extra-system-data` |
| Machine frozen, but reachable | run it over ssh |
| Machine was not reachable | reboot, run it, and add the previous boot's kernel log yourself (`journalctl -k -b -1`) |

- **Same boot.** The script takes the kernel log of the current boot only
  (`journalctl --boot 0 --dmesg`); compositor logs (kwin_wayland,
  plasmashell, gnome-shell, mutter, sway, Xorg, ...) and NVIDIA core
  dumps it takes from the last three boots. A reboot before collecting
  loses the Xids and NVRM messages unless they are added by hand. Without
  a persistent journal, nothing of earlier boots is left.
- **pigz.** Where `gzip` is pigz, the script's nested
  `... | gzip -c >> file` writes produce a corrupt archive
  ("invalid compressed data"). The wrapper runs the unchanged script with
  a buffering `gzip` function and tests the result. Always check the
  archive: `gzip -t nvidia-bug-report.log.gz`.
- **Missing tools.** The script ends with a "Summary of Skipped
  Sections" and a "Summary of Errors"; the archive has `Skipping` lines
  for them. Most skipped parts (InfiniBand, Mellanox, NVLink switch
  tools) only matter on servers. The README
  (RTD3 chapter, "Reporting Issues") asks for `acpidump` for ACPI and
  power management problems (package `acpica-tools`, `acpica` or similar).
- **Not collected by the script:** the application's own logs (Proton:
  `PROTON_LOG=1`; Vulkan loader: `VK_LOADER_DEBUG=all`), game, Wine and
  Proton versions, and the compositor's own diagnostics (KDE:
  `qdbus6 org.kde.KWin /KWin supportInformation`; GNOME: the user
  journal of `gnome-shell`). A driver with extra patches may have its own
  counters or debug files; add them too. Attach all of these as separate
  files.

## Checks

From the driver README and from experience:

- **Versions match.** Kernel module and user space must be the same driver
  version (`cat /proc/driver/nvidia/version` against `nvidia-smi`). After
  a kernel update the module must be rebuilt (DKMS, akmods or the
  distribution's equivalent).
- **Flavor and firmware.** Open or proprietary modules:
  `modinfo nvidia | grep license` ("Dual MIT/GPL" is open). GSP firmware
  version: `nvidia-smi -q | grep -i gsp` or
  `/proc/driver/nvidia/gpus/<bus id>/information` (README, "GSP
  Firmware").
- **Xid.** Look up every Xid in NVIDIA's Xid catalog ([xid-guide]); the
  README itself only explains Xid 79 and 81.
- **Known issues.** Search the README's "Known Issues" chapter, its
  "Wayland Known Issues" appendix and `NVIDIA_Changelog` for the
  symptom, the game or the compositor. A listed limitation is not a bug
  report.
- **Separating GSP problems (optional A/B).** Only the proprietary flavor
  can run without GSP firmware (`NVreg_EnableGpuFirmware=0`); Blackwell
  and later need the open modules. A problem that disappears without GSP
  points at the firmware path. This changes the installed driver, so ask
  the user first.
- **Unmodified driver.** For any report to NVIDIA, reproduce with the
  driver as NVIDIA ships it (same release, or the newest one): no local
  kernel module patches, no third-party patch series. A problem that only
  happens with the patches belongs to whoever maintains them, not to
  NVIDIA.
- **Other layers.** Input glitches, a game's own crash or a compositor
  bug can look like a driver problem. Check whether the problem follows
  the driver (another driver version) or the component (another
  compositor, game version or Proton version).

## Privacy review before uploading

The archive contains the host name, the full kernel and compositor
journals, `lspci` and `dmidecode` output with serial numbers, GPU UUIDs,
user and home paths and possibly mail addresses. NVIDIA's script itself
warns that personal information may be included.

```sh
cp nvidia-bug-report.log.gz nbr-sanitized.log.gz
bash <skill dir>/scripts/sanitize-log.sh -n nbr-sanitized.log.gz   # report only
bash <skill dir>/scripts/sanitize-log.sh nbr-sanitized.log.gz      # replace
```

The script replaces host name, user name, home directory, mail and MAC
addresses, UUIDs, serial numbers, the machine id and Steam ids; run it as
the user whose data it should find, or set `SANITIZE_HOST`,
`SANITIZE_USER` and `SANITIZE_HOME`. It is a best effort: also search
the result for anything else private (other user names, network names,
paths).

Show the user what would be replaced and let them decide what to upload;
never upload or attach the archive yourself. Sanitizing may remove data
NVIDIA needs (for example GPU UUIDs), so the user may prefer to send the
unsanitized archive privately (by mail) and post only a sanitized one.

## Writing the report

- **One problem per thread.** Reply to an existing thread only with the
  same symptom *and* the same evidence (Xid number, log lines); "me too"
  without the archive makes the thread harder to track.
- **Descriptive title:** component, symptom, trigger, GPU. Good: "Flip
  event timeout on KWin Wayland after DPMS wake, RTX 4070, driver 590.xx".
  Bad: "Black screen".
- **Content:** GPU, driver version and flavor, kernel, distribution,
  compositor or X server, display setup (connector, resolution, refresh,
  VRR, HDR); exact reproduction steps and how often it happens; time of
  the event; the attached `nvidia-bug-report.log.gz`; extra files even if
  their relevance is unclear.
- **Measured vs. assumed.** State what was observed and how; mark every
  explanation that is not proven as a hypothesis.
- **Where:** the Linux section of the NVIDIA developer forum first;
  `linux-bugs@nvidia.com` with the archive only after the README's FAQ
  and "Common Problems" chapters and the forum did not help;
  NVIDIA/open-gpu-kernel-modules issues for problems in the open kernel
  module source; security problems only to NVIDIA PSIRT (README,
  "Security Issues"), never in public. A problem that only happens with
  third-party patches goes to the project that maintains them, in the
  form its issue templates ask for (often `.github/ISSUE_TEMPLATE/`);
  fill those fields from the collected data instead of the layout above.
- Sending, posting or uploading is the user's decision; prepare the text
  and files, then ask.

## Common mistakes

| Mistake | Instead |
|---|---|
| Analysing for an hour, then rebooting | Collect the archive first, in the same boot |
| Uploading a corrupt `.gz` from a pigz system | Use the wrapper, run `gzip -t` |
| Reporting with a patched driver | Reproduce on the unmodified release |
| Uploading the raw archive | Privacy review, the user decides |
| Following the forum post's `startx` advice on Wayland | Only applies to X sessions started by hand |
| Calling a cause "found" after one correlation | Mark it as a hypothesis until measured |

[forum-howto]: https://forums.developer.nvidia.com/t/if-you-have-a-problem-please-read-this-first/27131
[xid-guide]: https://docs.nvidia.com/deploy/xid-errors/index.html
