#!/bin/bash
# The Trusted Types enforcement captures (tools/tt_captures) held against
# yonder: each page is visited by yonder's own window, headless, under the
# headers its mode names, and the rows it reports are compared with Chrome
# 159's, line for line. What is allowed to differ, and how it is counted, is
# tools/test_yonder_tt_enforce.py's; the rows excused by name are in
# tools/tt_captures/yonder_enforce.txt, each with the DEBTS.md row that books
# it.
#
#   tools/test_yonder_tt_enforce.sh [page[/mode]...]     all of them by default
set -eu
cd "$(git rev-parse --show-toplevel)"
work=$(mktemp -d -t os64-yonder-tt-enforce.XXXXXX)
trap 'rm -rf "$work"' EXIT
. tools/yonder_host_build.sh
yonder_host_build "$work" tools/test_yonder_tt_enforce_host.c "$work/yonder-tt-enforce" -Wno-unused-function -Wno-unused-variable
python3 -I tools/test_yonder_tt_enforce.py "$work/yonder-tt-enforce" "$@"
