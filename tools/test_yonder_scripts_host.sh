#!/usr/bin/env bash
set -euo pipefail
cd "$(git rev-parse --show-toplevel)"
work=$(mktemp -d -t os64-yonder-scripts.XXXXXX)
cleanup() {
    result=$?
    if [ "$result" -eq 0 ] && [ "${YONDER_SCRIPTS_KEEP:-0}" = 0 ]; then
        rm -rf "$work"
    else
        echo "Yonder script artifacts: $work" >&2
    fi
}
trap cleanup EXIT
. tools/yonder_host_build.sh
yonder_host_build "$work" tools/test_yonder_scripts_host.c "$work/yonder-scripts"
# Every case with yonder.conf's frames switch off, then on (IFRAME.md F.7.1),
# from one build; YONDER_FRAMES=off or =on runs that way alone.
if [ -n "${YONDER_FRAMES:-}" ]; then
    "$work/yonder-scripts" "$@"
else
    status=0
    YONDER_FRAMES=off "$work/yonder-scripts" "$@" || status=1
    YONDER_FRAMES=on "$work/yonder-scripts" "$@" || status=1
    exit "$status"
fi
