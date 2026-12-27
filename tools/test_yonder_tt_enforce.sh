#!/bin/bash
# The Trusted Types enforcement captures (tools/tt_captures) held against
# yonder: each page is visited by yonder's own window, headless, under the
# headers its mode names, and the rows it reports are compared with Chrome
# 159's, line for line. A difference is allowed only where
# tools/tt_captures/yonder_enforce.txt names it with its reason, and one
# named there that is not seen fails too (tools/test_yonder_tt_enforce.py).
#
#   tools/test_yonder_tt_enforce.sh [page[/mode]...]     all of them by default
#
# --differences prints the differences found in that file's form, unjudged.
set -eu
cd "$(git rev-parse --show-toplevel)"
work=$(mktemp -d -t os64-yonder-tt-enforce.XXXXXX)
trap 'rm -rf "$work"' EXIT
. tools/yonder_host_build.sh
yonder_host_build "$work" tools/test_yonder_tt_enforce_host.c "$work/yonder-tt-enforce" -Wno-unused-function
python3 -I tools/test_yonder_tt_enforce.py "$work/yonder-tt-enforce" "$@"
