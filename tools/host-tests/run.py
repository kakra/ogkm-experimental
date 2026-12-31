#!/usr/bin/env python3
"""Build and run the host tests against a driver source tree.

Each test is a C file in a subdirectory of tools/host-tests whose header
names the driver code it needs, in lines starting with //@:

  //@ covers "<title>"           a patch of the series the test is for, by
                                 its title (subject without [PATCH])
  //@ requires <path> "<text>"   skip the test unless the driver file has text
  //@ unit <path>                compile a whole driver file as its own object
  //@ local <path>               compile a helper of tools/host-tests
  //@ extract <name> <path> <symbol>...
                                 cut functions (or macro:NAME) out of a driver
                                 file into <name>.inc, which the test includes
  //@ cflags <flag>...           extra compiler flags
  //@ args <arg>...              arguments of the test binary
  //@ mutant <name> <path> "<from>" "<to>"
                                 a break of the driver code the test must
                                 catch: <from> occurs exactly once in <path>
                                 and is replaced by <to> (C escapes allowed)
  //@ hook <name> <path> "<from>" "<to>"
                                 a switch the test puts into the driver code,
                                 in every build: <from> is replaced by <to>
                                 if it occurs exactly once, and the test is
                                 built with HOST_HOOK_<NAME>=1, else =0

Paths are relative to the driver tree. With --series DIR (the exported
patches of a release), every title a test covers must be the subject of a
patch there, and a test whose patches are all there must not be skipped:
a missing title or a missing text is a failure then. Every test is built with each
compiler under AddressSanitizer and UndefinedBehaviorSanitizer and must exit
with 0. Then every mutant is built and run, and must make the test fail:
this is the evidence that the test can see the bug it is written for.

usage: run.py [--cc gcc] [--cc clang] [--only NAME] [--no-mutants]
              [--build DIR] [--series DIR] DRIVER_TREE
"""

import argparse
import os
import re
import shlex
import subprocess
import sys
from pathlib import Path

sys.dont_write_bytecode = True
HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))

import extract  # noqa: E402

INCLUDE_DIRS = [
    "src/nvidia/inc/kernel",
    "src/nvidia/inc",
    "src/common/sdk/nvidia/inc",
    "src/common/inc",
    "kernel-open/common/inc",
    "src/nvidia/inc/libraries",
]

CFLAGS = [
    "-std=gnu11", "-g", "-O1", "-fno-omit-frame-pointer",
    "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
    "-Wall", "-Wno-unused-function", "-Wno-unused-variable",
    "-Wno-unused-but-set-variable",
]

RUN_ENV = {
    "ASAN_OPTIONS": "detect_leaks=1:abort_on_error=0:halt_on_error=1",
    "UBSAN_OPTIONS": "halt_on_error=1:print_stacktrace=1",
}

TIMEOUT = 600


class Test:
    def __init__(self, path):
        self.path = path
        self.name = str(path.relative_to(HERE).with_suffix(""))
        self.requires, self.units, self.locals = [], [], []
        self.extracts, self.cflags, self.args, self.mutants = [], [], [], []
        self.hooks, self.covers = [], []
        for line in path.read_text().splitlines():
            if not line.startswith("//@ "):
                continue
            words = shlex.split(line[4:])
            kind, rest = words[0], words[1:]
            if kind == "covers":
                self.covers.append(rest[0])
            elif kind == "requires":
                self.requires.append((rest[0], unescape(rest[1])))
            elif kind == "unit":
                self.units.append(rest[0])
            elif kind == "local":
                self.locals.append(rest[0])
            elif kind == "extract":
                self.extracts.append((rest[0], rest[1], rest[2:]))
            elif kind == "cflags":
                self.cflags.extend(rest)
            elif kind == "args":
                self.args.extend(rest)
            elif kind == "hook":
                self.hooks.append((rest[0], rest[1], unescape(rest[2]), unescape(rest[3])))
            elif kind == "mutant":
                self.mutants.append((rest[0], rest[1], unescape(rest[2]), unescape(rest[3])))
            else:
                raise SystemExit("%s: unknown directive %s" % (path, kind))

    def driver_files(self):
        return set(self.units) | {e[1] for e in self.extracts}


def unescape(s):
    return s.encode("latin-1", "backslashreplace").decode("unicode_escape")


def series_titles(sdir):
    """The subjects of the patches in sdir, without the [PATCH ...] tag."""
    titles = set()
    for path in sorted(sdir.glob("*.patch")):
        subject = None
        for line in path.read_text(errors="replace").splitlines():
            if subject is not None:
                if line.startswith((" ", "\t")):
                    subject += " " + line.strip()
                    continue
                break
            if line.startswith("Subject: "):
                subject = line[len("Subject: "):].strip()
            elif line == "":
                break
        if subject is not None:
            titles.add(re.sub(r"^\[PATCH[^]]*\]\s*", "", subject))
    if not titles:
        raise SystemExit("%s: no patches found" % sdir)
    return titles


def find_tests(only):
    tests = []
    for path in sorted(HERE.glob("*/*.c")):
        text = path.read_text()
        if not re.search(r"^//@ (unit|extract) ", text, re.M):
            continue
        t = Test(path)
        if only and not any(o in t.name for o in only):
            continue
        tests.append(t)
    return tests


def build(test, cc, src, bdir, mutant=None):
    """Build the test binary in bdir; return its path or raise with the log."""
    bdir.mkdir(parents=True, exist_ok=True)
    texts = {}
    for rel in test.driver_files():
        texts[rel] = (src / rel).read_text(encoding="utf-8", errors="surrogateescape")
    sources = {rel: src / rel for rel in test.units}
    changed = set()
    defines = []

    for hname, hrel, hfrom, hto in test.hooks:
        if hrel not in texts:
            raise RuntimeError("hook %s: %s is not a unit or extract of the test" % (hname, hrel))
        found = texts[hrel].count(hfrom) == 1
        if found:
            texts[hrel] = texts[hrel].replace(hfrom, hto)
            changed.add(hrel)
        defines.append("-DHOST_HOOK_%s=%d" % (re.sub(r"\W", "_", hname).upper(), found))

    if mutant is not None:
        mname, mrel, mfrom, mto = mutant
        if mrel not in texts:
            raise RuntimeError("mutant %s: %s is not a unit or extract of the test" % (mname, mrel))
        count = texts[mrel].count(mfrom)
        if count != 1:
            raise RuntimeError("mutant %s: the text occurs %d times in %s, expected once"
                               % (mname, count, mrel))
        texts[mrel] = texts[mrel].replace(mfrom, mto)
        changed.add(mrel)

    for rel in changed & set(sources):
        copy = bdir / "changed" / rel
        copy.parent.mkdir(parents=True, exist_ok=True)
        copy.write_text(texts[rel], encoding="utf-8", errors="surrogateescape")
        sources[rel] = copy

    gen = bdir / "gen"
    gen.mkdir(exist_ok=True)
    for name, rel, symbols in test.extracts:
        out = extract.extract(src / rel, symbols, text=texts[rel])
        (gen / (name + ".inc")).write_text(out, encoding="utf-8", errors="surrogateescape")

    incs = ["-I" + str(HERE / "shim" / "include"), "-I" + str(HERE), "-I" + str(gen)]
    incs += ["-I" + str(src / d) for d in INCLUDE_DIRS]
    flags = CFLAGS + test.cflags + defines
    if "clang" in Path(cc).name:
        flags = flags + ["-Wno-unknown-warning-option"]

    objs = []
    all_sources = [(HERE / "shim" / "shim.c", None), (test.path, None)]
    all_sources += [(HERE / rel, None) for rel in test.locals]
    all_sources += [(path, src / rel) for rel, path in sorted(sources.items())]
    for path, orig in all_sources:
        obj = bdir / (re.sub(r"[^A-Za-z0-9_.-]", "_", str(path)) + ".o")
        extra = ["-iquote", str(orig.parent)] if orig is not None else []
        cmd = [cc] + flags + incs + extra + ["-c", str(path), "-o", str(obj)]
        run_or_raise(cmd, "compile %s" % path)
        objs.append(str(obj))
    exe = bdir / "test"
    run_or_raise([cc] + flags + objs + ["-o", str(exe)], "link")
    return exe


def run_or_raise(cmd, what):
    p = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    if p.returncode != 0:
        raise RuntimeError("%s failed:\n%s\n%s" % (what, " ".join(shlex.quote(c) for c in cmd),
                                                    p.stdout))


def execute(exe, args):
    env = dict(os.environ)
    env.update(RUN_ENV)
    try:
        p = subprocess.run([str(exe)] + args, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                           text=True, env=env, timeout=TIMEOUT, cwd=str(exe.parent))
        return p.returncode, p.stdout
    except subprocess.TimeoutExpired as e:
        return -1, (e.stdout or "") + "\ntimeout after %d s" % TIMEOUT


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("tree", type=Path, help="driver source tree (with src/ and kernel-open/)")
    ap.add_argument("--cc", action="append", help="compiler, may repeat (default: gcc and clang)")
    ap.add_argument("--only", action="append", help="run only tests whose name contains this")
    ap.add_argument("--no-mutants", action="store_true", help="skip the mutant runs")
    ap.add_argument("--build", type=Path, default=None,
                    help="build directory (default: <repo>/build/host-tests)")
    ap.add_argument("--series", type=Path, default=None,
                    help="exported patches of the release: check the titles the tests cover")
    ap.add_argument("-v", "--verbose", action="store_true", help="print the output of passing runs")
    opts = ap.parse_args()

    src = opts.tree.resolve()
    if not (src / "src" / "nvidia").is_dir():
        raise SystemExit("%s does not look like a driver tree (no src/nvidia)" % src)
    ccs = opts.cc or ["gcc", "clang"]
    broot = opts.build or (HERE.parent.parent / "build" / "host-tests")

    titles = series_titles(opts.series) if opts.series else None

    failed = []
    for test in find_tests(opts.only):
        if titles is not None:
            gone = [c for c in test.covers if c not in titles]
            if gone:
                print("FAIL  %s covers patches not in the series: %s"
                      % (test.name, "; ".join(gone)))
                failed.append(test.name)
                continue
        missing = [r for r, t in test.requires if t not in (src / r).read_text(errors="replace")]
        if missing:
            if titles is not None and test.covers:
                print("FAIL  %s: its patches are in the series, but the driver lacks what it "
                      "tests: %s" % (test.name, ", ".join(missing)))
                failed.append(test.name)
            else:
                print("skip  %s (driver lacks what it tests: %s)" % (test.name, ", ".join(missing)))
            continue
        for cc in ccs:
            label = "%s [%s]" % (test.name, cc)
            bdir = broot / cc / test.name
            try:
                exe = build(test, cc, src, bdir / "base")
            except RuntimeError as e:
                print("FAIL  %s: build\n%s" % (label, e))
                failed.append(label)
                continue
            rc, out = execute(exe, test.args)
            if rc != 0:
                print("FAIL  %s (exit %d)\n%s" % (label, rc, out))
                failed.append(label)
            else:
                print("pass  %s" % label)
                if opts.verbose:
                    print(out)
            if opts.no_mutants:
                continue
            for mutant in test.mutants:
                mlabel = "%s mutant %s" % (label, mutant[0])
                try:
                    exe = build(test, cc, src, bdir / ("mutant-" + mutant[0]), mutant)
                except RuntimeError as e:
                    print("FAIL  %s: build\n%s" % (mlabel, e))
                    failed.append(mlabel)
                    continue
                rc, out = execute(exe, test.args)
                if rc == 0:
                    print("FAIL  %s survived: the test does not see this break" % mlabel)
                    failed.append(mlabel)
                else:
                    lines = out.strip().splitlines()
                    last = [l for l in lines if l.startswith("FAIL")][-1:] or lines[-1:] or [""]
                    print("pass  %s caught (%s)" % (mlabel, last[0][:100]))

    if failed:
        print("\n%d failure(s):\n  %s" % (len(failed), "\n  ".join(failed)))
        return 1
    print("\nall passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
