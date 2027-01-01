#!/bin/bash
# Build a driver source tree for the host tests: the upstream release
# archive with the exported series of the current release applied.
#
# Usage: tools/host-tests/source-tree.sh <out-dir> <archive.tar.gz>
#
# <archive.tar.gz> is NVIDIA's archive of the release tag, for example
# https://github.com/NVIDIA/open-gpu-kernel-modules/archive/refs/tags/<release>.tar.gz
# or `git archive --format=tar.gz <release>` of a clone. The release comes
# from the submodule branch in .gitmodules, like for the other tools.

source "$(dirname "$0")/../lib.sh"

[[ $# -eq 2 ]] || die "usage: ${0##*/} <out-dir> <archive.tar.gz>"
OUT=$1
ARCHIVE=$2
SERIES="$TOP/patches/$RELEASE/series"

[[ -f $SERIES ]] || die "no series for $RELEASE in patches/$RELEASE"
[[ ! -e $OUT ]] || die "$OUT exists"

mkdir -p "$OUT"
# GitHub's archive has one top directory, git archive without --prefix none.
# Keep the whole listing: a reader that stops early (head, grep -q) makes
# tar die of SIGPIPE, and pipefail then takes the wrong branch.
listing=$(tar -tzf "$ARCHIVE")
if ! grep -q '^src/nvidia/' <<<"$listing"; then
	tar -xzf "$ARCHIVE" -C "$OUT" --strip-components=1
else
	tar -xzf "$ARCHIVE" -C "$OUT"
fi
[[ -d $OUT/src/nvidia ]] || die "$ARCHIVE does not hold the open kernel modules"

while read -r patch; do
	[[ -z $patch || $patch == \#* ]] && continue
	git -C "$OUT" apply --whitespace=nowarn "$TOP/patches/$RELEASE/$patch" ||
		die "$patch does not apply"
done < "$SERIES"
echo "$OUT: $RELEASE with $(grep -cv '^\(#\|$\)' "$SERIES") patches"
