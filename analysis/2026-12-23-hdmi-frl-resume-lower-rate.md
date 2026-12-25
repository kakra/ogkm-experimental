# HDMI FRL rate drops after resume until the sink is hotplugged

- **Status:** fix in the series as patch 129 (`548043ed8`), in the
  version of `gulafaran/patches` (`f363de77`). Runs on the maintainer's
  system, where a TV that wakes up goes through the same code; the resume
  case is not tested, a test on the reporter's system is pending.
- **Evidence:** none in this repository yet. The kernel log excerpts below
  are from the report ([issue 2][issue-2]); full logs with the fix are
  pending.
- **Related:** the series patch "nvkms: keep the HDMI FRL caps of a sink
  that isn't ready for link training" (`017948920`) and "nvkms: bound the
  link assessments of a display that is off" (`1e6429a20`, now folded
  into the fix); upstream PR
  [#1505][pr-1505], which that patch is based on, and PR [#1616][pr-1616]
  (see below).

## Summary

After resume from hibernation, an HDMI 2.1 monitor at 3840x2160@144 with
DSC (RTX 4070 Ti Super, KWin, one display) falls back to 2560x1440@144.
The 4K mode stays unavailable until the HDMI cable is replugged. It happens
on every resume cycle, with the series and, according to the reporter,
also with the unpatched driver.

The probe after resume assesses the HDMI FRL link of the display while it
is off, which is a real link training. Right after resume, the link trains
only at the lowest FRL rate; a few hundred milliseconds later, it trains
at the full rate again. The driver keeps the first, lower result as the
link capability until the next hotplug, so the modes that need the higher
rate drop out of the mode list.

## Observation

Debug logging added by the reporter (values are `HDMI_FRL_DATA_RATE`:
1 = 3 lanes at 3 Gbps, 2 = 3 lanes at 6 Gbps, 3 = 4 lanes at 6 Gbps):

```
[    7.767118] nvidia-modeset: GPU:0: FRL assessment: apiHead=-1, frlCapsRestored=0
[    7.767120] nvidia-modeset: GPU:0:   Inactive
[    7.793611] nvidia-modeset: GPU:0: SaveFRL: rate=3, dsc=3
[   66.448297] nvidia-modeset: GPU:0: FRL assessment: apiHead=-1, frlCapsRestored=0
[   66.448301] nvidia-modeset: GPU:0:   Inactive
[   66.702698] nvidia-modeset: GPU:0: SaveFRL: rate=1, dsc=1
```

The first assessment is at boot, the second after resume. With a local
patch of the reporter that forces another probe after resume, the
assessments at 66.70 s, 67.12 s and 67.58 s found rates 2, 3 and 3,
without replugging.

The report attributes the lower rate to an assessment without link
training. The code does not support that, see below.

## Code path

- `nvHdmiFrlAssessLink()` (`nvkms-hdmi.c`) sets
  `bPerformLinkTrainingToAssess` to true for a display without a head
  (`apiHead == NV_INVALID_HEAD`). Only a display in use that drives TMDS
  is assessed without link training.
- `hdmiAssessLinkCapabilitiesC671()` calls
  `performLinkTraningToAssessFRLLink()`, which starts at the maximum FRL
  rate of the EDID and steps down until a rate trains. A result of rate 1
  therefore means that rates 3 and 2 failed to train at that moment.
- `SaveTrainedFrlCaps()` runs only after such a training, which matches
  the `SaveFRL` lines above.
- The series patch `017948920` restores the caps of the last successful
  link training only when the assessment fails, or when training failed
  at every rate (`linkMaxFRLRate == HDMI_FRL_DATA_RATE_NONE`). A training
  that succeeds at a lower rate is a valid result: it replaces
  `lastTrainedFrl`, `frlCapsRestored` stays false, and
  `ReadAndApplyEdidEvo()` (`nvkms-dpy.c`) assesses the link again only on
  a hotplug of the sink, a retrain request, or while the caps are
  restored.

The unpatched driver does the same link training on probe and has no
saved caps at all, which fits the report that it fails there as well. The
log does not show whether the sink or the GPU side is not ready right
after resume.

## Fix

`de2152c1` ("nvkms: keep the HDMI FRL caps when a display that is off
trains lower"), a fix for `017948920` with a `Fixes:` trailer. Tom
Englund took it into `gulafaran/patches` as `f363de77` and folded our
bound of the assessments (`1e6429a20`) into it, because his tree did not
have that patch; the series takes his version in place of `1e6429a20`
(see below). When a
display that is off trains at a lower `linkMaxFRLRate` than
`lastTrainedFrl` and the EDID is unchanged, `nvHdmiFrlAssessLink()`
restores the saved caps through `nvHdmiFrlRestoreTrainedCaps()` instead of
saving the lower result. The existing handling of restored caps does the
rest:

- while the display is off, the next probes assess the link again, at
  most `MAX_RESTORED_FRL_ASSESSMENTS` (3) times; the count starts over
  when the caps are restored anew, when the sink is hotplugged and, new
  in `f363de77`, when its EDID changes;
- the link training of the next modeset decides, and a successful one
  clears `frlCapsRestored`;
- if that fails, the display is assessed while it is in use, where a
  lower rate is accepted, so a link that really got worse still falls
  back.

A display in use is not affected: its assessment follows a retrain
request, where a lower rate is a real result. The warning of
`nvHdmiFrlRestoreTrainedCaps()` now reads "HDMI FRL link assessment
didn't reach the rate of the last link training, keeping its caps." and
covers both cases.

The fix is not specific to suspend: it also applies to a sink that comes
out of standby slowly.

In the series, `f363de77` replaces `1e6429a20` directly after
`017948920`: its change to `nvkms-hdmi.c` is the same as in `de2152c1`,
and its bound is the one of `1e6429a20` with the extra reset on an EDID
change; `MAX_RESTORED_FRL_ASSESSMENTS` moved from `nvkms-hdmi.h` to
`nvkms-dpy.c`. The branch `fix-frl-resume-lower-rate` is superseded.

## Patches proposed in the report

The report includes three patches; none of them is taken:

- Setting `apiHead = NV_INVALID_HEAD` for all dpys in
  `nvShutDownApiHeads()` is most likely a no-op: the modeset that disables
  the heads already resets `apiHead` (`nvkms-modeset.c`), and
  `nvAssertAllDpysAreInactive()` checks it right before.
- Restoring `lastTrainedFrl` right after the hotplug probe restores the
  caps that this probe has just saved. Its effect is setting
  `frlCapsRestored`, which makes the next probe assess the link again.
- Setting `hotplugged = TRUE` for all dpys in `nvShutDownApiHeads()` also
  forces another probe. That function also runs on console restore, when
  the last client closes, on head revocation and in the DP library, and
  each call would add a link training under `nvkms_lock`.

## Other patches checked

- All suspend, hibernate and HDMI FRL patches of `gulafaran/patches`
  (as of 2026-12-18) are in the series. Of the patches not taken, the
  only ones about power are ACPI power source patches for laptops.
- Upstream PR [#1616][pr-1616] retries the FRL link training of a modeset
  with a backoff of up to 6.35 s. It does not help here: the rate drops
  at the assessment on probe, so the 4K mode is not offered for a modeset
  at all. It also sleeps under `nvkms_lock`, while the series reports a
  failed link training to the compositor, which retries.

## Observation on the maintainer's system

2026-12-25, with `c548f307` (before patch 130): a TV (HDMI 2.1, up to 3840x2160@119.88)
on an active optical HDMI cable, disabled in KWin. Switching the TV on
sends a hotplug, and about a second later the log shows the warning once:

```
nvidia-modeset: WARNING: GPU:0: HDMI FRL link assessment didn't reach the rate of the last link training, keeping its caps.
```

A second hotplug followed two seconds after the first. The 119.88 Hz
modes stayed in the mode list, and enabling the TV at 3840x2160@119.88
afterwards trained without any FRL message.

What this shows and what it doesn't:

- The warning is the same for a link that trains at a lower rate and one
  that trains at no rate. The second case was already handled by patch
  128, so this doesn't show that the new part of patch 129 kicked in.
- A successful assessment isn't logged, so whether the second hotplug
  trained at the full rate is unknown.
- It's a sink waking up from standby, not resume of the host. It fits the
  cause of the report (the link isn't ready right after the sink wakes
  up), but it isn't the reporter's case. An active cable adds converters
  on both ends that have to come up as well; that it delays the first
  training is a guess.
- The warning now shows on every power-on of such a sink without anything
  being wrong. Patch 130 (`4d60f3cb` and later) logs the two
  cases with their own text at info level, the lower rate with both
  rates, so the next power-on shows which case it is. It is a separate
  commit, so that patch 129 stays the same as Tom's.

## Open questions

- Does the fix keep 3840x2160@144 over several resume cycles on the
  reporter's system?
- Does suspend to RAM show the same drop as hibernation?
- How long after resume does the link train at the full rate, and is it
  the sink or the GPU side that is not ready?

[issue-2]: https://github.com/kakra/ogkm-experimental/issues/2
[pr-1505]: https://github.com/NVIDIA/open-gpu-kernel-modules/pull/1505
[pr-1616]: https://github.com/NVIDIA/open-gpu-kernel-modules/pull/1616
