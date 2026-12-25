#!/bin/bash
# Run nvidia-bug-report.sh on a system where gzip is pigz, and check the
# resulting archive.
#
# Usage: sudo bash nvidia-bug-report-pigz.sh [nvidia-bug-report.sh options]
#
# nvidia-bug-report.sh appends one gzip member per block with
# "( ... ) | gzip -c >> log.gz", and its error and skip helpers append their
# own member from inside such a block. GNU gzip writes nothing before its
# input ends, so the inner member lands before the outer one. pigz writes the
# gzip header at once, so the inner member ends up inside the outer one and
# the report is corrupt ("invalid compressed data--format violated").
#
# The script prepends /sbin to PATH, so a gzip shim earlier in PATH is not
# found. Instead, gzip is overridden by an exported bash function that
# buffers the compressed output until its input ends. The report script is
# run with bash explicitly, so the function is imported even where /bin/sh
# is not bash. The script itself is not changed or copied.
#
# The report is written to the current directory (or to --output-file) and
# tested afterwards. It contains private data; review it before uploading.

set -u

if command -v pigz >/dev/null; then
	GZIP_BIN=pigz
else
	GZIP_BIN=$(type -P gzip) || {
		echo "${0##*/}: neither pigz nor gzip found" >&2
		exit 1
	}
fi
export GZIP_BIN

gzip() {
	local t rc
	t=$(mktemp) || return 1
	"$GZIP_BIN" "$@" >"$t"
	rc=$?
	cat "$t"
	rm -f "$t"
	return $rc
}
export -f gzip

report=$(type -P nvidia-bug-report.sh) || {
	echo "${0##*/}: nvidia-bug-report.sh not found" >&2
	exit 1
}

# Find the output name the same way nvidia-bug-report.sh does.
out=nvidia-bug-report.log
args=("$@")
for ((i = 0; i < ${#args[@]}; i++)); do
	case ${args[i]} in
	--output-file) out=${args[i + 1]-$out} ;;
	--output-file=*) out=${args[i]#*=} ;;
	esac
done
out=${out%.gz}.gz

bash "$report" "$@"
rc=$?

if [[ -e $out ]]; then
	if "$GZIP_BIN" -t "$out"; then
		echo "$out: gzip stream OK"
	else
		echo "$out: gzip stream CORRUPT" >&2
		rc=1
	fi
else
	echo "$out: not found" >&2
	rc=1
fi
exit $rc
