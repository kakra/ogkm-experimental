# Agent instructions

This repository collects an experimental patch series for the NVIDIA open GPU
kernel modules, plus the evidence and analyses behind it. Read `README.md`
for the overview.

## Rules

- Everything in this repository is English: docs, scripts, commit messages.
- Small, atomic commits. One topic per commit (one script, one evidence
  directory, one analysis). Commit messages follow the scheme below.
- Never push, never open issues or pull requests, never force-update a branch
  without asking the maintainer. `main` of this repository is never
  force-pushed; only the fork branches `ogkm/<release>` are rewritten when a
  patch in the series changes.
- Only the current driver release is maintained (see below). Do not touch
  `patches/<older release>/`, do not backport.
- The patch code lives in the fork (`driver/`), not here. Change a patch in
  the fork branch, then re-export; never edit the generated files in
  `patches/` by hand. Only `patches/<release>/sources.tsv` is maintained by
  hand.
- `userspace/<component>/<version>/` holds experimental patches for user
  space components (such as KWin), exported with `git format-patch` from a
  clone of that component and never edited by hand; `sources.tsv` and the
  component's `README.md` are maintained by hand. `<version>` is the
  upstream tag the patches apply to, or `master`. The README states what
  each patch does, why, its upstream status and what was tested.
- Before adding logs or traces, run `tools/sanitize-log.sh` and show the
  maintainer what was replaced. No host names, home paths, user names, mail
  addresses, serial numbers, MAC addresses or file system UUIDs.
- Upstream pull requests and issues: in Markdown files, link them with
  reference-style links (`upstream PR [#1483][pr-1483]`, the URL at the end
  of the file). In commit messages, write them as plain text without URL or
  `#`, in a list at the end (`- NVIDIA/open-gpu-kernel-modules PR 1483`).
  GitHub adds a timeline entry to the upstream PR or issue for every pushed
  commit that links it, and the branches here are force-pushed often. A
  bare `#1234` would link to this repository. Commits are referenced by hash
  only.
- Issues of this repository (kakra/ogkm-experimental) are linked in commit
  messages with a trailer, `Link: https://github.com/kakra/ogkm-experimental/issues/<n>`,
  or `Closes:`/`Fixes:` with that URL when the commit resolves the issue.
  Only `main` gets these, and `main` is never force-pushed.
- A fix for another author's patch stays a separate commit, placed directly
  after the patch it fixes, with a `Fixes: <12-char hash> ("subject")`
  trailer naming the original commit in its source repository. No `fixup!`
  commits and no folding into other authors' commits. Fixes for own commits
  are folded in. Exception: when a part of another author's patch lands
  upstream, the rebase onto the new release drops that part from the patch
  and notes it in the commit message; the separate `Fixes:` commit is for
  actual bugs in the patch.
- Trace a bug back to where the wrong state is created and fix it there. The
  earlier in the flow a fix acts, the likelier it is the correct one: align a
  partial unmap before the split instead of cleaning up after it. A change
  early in a path can move the failure to a later caller, so check every
  caller of what you change.
- Workarounds and safeguards (stopping a loop, dropping leftover state) come
  only in addition to the fix, in a commit after it, and always with a
  counter in `/proc/driver/nvidia/fix_hits` or a similar file, so that it
  shows when they act and when they have become useless. When the cause is
  unknown or out of reach (GSP firmware, closed user space), say so in the
  commit message and the docs, and call it a workaround, not a fix.
- Report results as measured. Mark hypotheses and unverified effects as such;
  a patch that was only built is "built, not tested".

## Commit messages

```
<area>: <summary>

<What changed and why, wrapped at 72 columns.>

References:
- NVIDIA/open-gpu-kernel-modules PR 1483

Co-Authored-By: ...
```

- `<area>` is one of `repo` (top-level files such as README, LICENSE,
  HISTORY.md, AGENTS.md), `driver` (the submodule outside an export), `tools`,
  `patches`, `userspace`, `docs`, `evidence`, `analysis`, `github`.
- The summary is imperative and lower case, without a final period, and the
  whole subject line has at most 72 characters.
- The `References:` list is optional and plain text (see the rule above).
- Exports use the message written by `tools/export-series.sh --summary`.

## Current release

The current release is defined in exactly one place, the submodule branch:

```sh
git config -f .gitmodules submodule.driver.branch   # ogkm/<release>
```

The fork branch `ogkm/<release>` is based on the upstream tag `<release>` and
is linear (no merges). The upstream tag has the same name as the release, so
always use the `ogkm/` prefix for branches.

## Workflow

- Export after changing the fork branch: `tools/export-series.sh --summary`,
  review `git diff --stat patches/`, and commit together with the submodule
  pin using the generated `build/export-message.txt` (adjust the subject).
- Check that a series applies to a clean upstream tag and builds:
  `tools/check-series.sh [--build]`.
- New driver release: see `docs/workflow.md`.
- Helping someone install a series on their system: follow
  `docs/installing.md`. It starts with getting the user's explicit
  acceptance of the disclaimer in `README.md`; no other step before that.
- Diagnosing a driver problem or preparing a report for NVIDIA: follow
  `skills/nvidia-bug-report/SKILL.md`; it has the archive collected
  (`nvidia-bug-report.log.gz`) in the same boot, before any analysis.
  A series from this repository is installed when
  `/proc/driver/nvidia/fix_hits` exists (the unpatched driver has no
  such file). With a series, also add its counters (`fix_hits`,
  `vram_pressure`, `sysmem` in the same directory) and reproduce on the
  unpatched driver before reporting to NVIDIA. Look up Xids in
  `docs/xid-errors.md`; results of an investigation go to `evidence/`
  and `analysis/` (below).
  Issues in this repository use the forms in `.github/ISSUE_TEMPLATE/`:
  `bug.yml` (with the series applied, including the memory state and the
  module options it asks for), `regression.yml` (one patch narrowed
  down), `evidence.yml` (measurements for an analysis) and
  `test-report.yml` (the series runs, what was tested and how it went).
  The skill is generic and has no rules of this repository; keep it so.
- Background on the driver: `docs/driver-internals.md`; general settings:
  `docs/tuning.md`. Update both when a new finding generalizes.
- An agent may run inside a container (distrobox) that shares the home
  with the host but not its libraries. Build and install what the user
  runs on the host there (`distrobox-host-exec`); a binary, desktop file
  or Vulkan layer installed from the box into the shared home does not
  work on the host. Test runs of gpuwatch get their own
  `XDG_CONFIG_HOME`, so they do not write the user's settings.

## Evidence and analysis

- `evidence/<date>-<topic>/README.md` follows `evidence/TEMPLATE.md`:
  system, driver and series revision, exact steps, capture commands, raw
  files, result. Compress large logs with `xz`.
- `analysis/<date>-<topic>.md` summarizes and evaluates: symptom, code path,
  cause, fix (patch), measured effect, open questions. Link the evidence and
  the patches it refers to.
