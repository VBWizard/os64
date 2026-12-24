#!/usr/bin/env bash
# host_tmp_sweep.sh <prefix>: remove this user's stale work folders of one
# host test from the temporary directory.
#
# A host test builds into a folder of its own, `<prefix>.<random>`, and
# removes it when it passes. A run that FAILS keeps its folder, so the
# build can be looked at (its last line names it), and a run that is killed
# cannot remove anything. Each folder is a few hundred megabytes, so the
# test sweeps the old ones of its own kind as it starts: a kept folder is
# there to look at for HOST_TMP_KEEP_HOURS (12 when unset), and a run with
# the test's own KEEP switch set names a folder this sweep takes too once it
# is that old. Copy out what is wanted for longer.
#
# What it may remove is held to names it can recognise, never to a path
# handed in: a directory directly inside ${TMPDIR:-/tmp}, owned by this
# user, named one of the prefixes below followed by a dot and the six or
# eight characters mktemp and Python's mkdtemp add, and unchanged for the
# keep time. Anything else is left, and an unknown prefix is refused.
set -u
case "${1:-}" in
os64-yonder-scripts | os64-yonder-replay | os64-dom-host | os64-dom-host-parallel) prefix=$1 ;;
*)
    echo "host_tmp_sweep: unknown prefix '${1:-}'" >&2
    exit 2
    ;;
esac
root=${TMPDIR:-/tmp}
hours=${HOST_TMP_KEEP_HOURS:-12}
case "$hours" in
'' | *[!0-9]*)
    echo "host_tmp_sweep: HOST_TMP_KEEP_HOURS must be a whole number of hours" >&2
    exit 2
    ;;
esac
# A root that is not a directory of its own (unset to nothing, or the
# filesystem's root) is not swept.
case "$root" in
'' | /) exit 0 ;;
esac
[ -d "$root" ] || exit 0
find "$root" -mindepth 1 -maxdepth 1 -type d -user "$(id -u)" \
    \( -name "$prefix.??????" -o -name "$prefix.????????" \) \
    -mmin "+$((hours * 60))" -exec rm -rf -- {} + 2>/dev/null
exit 0
