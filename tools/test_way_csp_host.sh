#!/bin/bash
# libway's Trusted Types policies (way/csp.h) on the host, under ASan and
# UBSan: Chrome 159's rows for each header, the grammar, the bounds and
# every allocation refused. tools/test_way_csp_host.c says what is proved.
#
#   tools/test_way_csp_host.sh
set -eu
cd "$(git rev-parse --show-toplevel)"

work=$(mktemp -d)
cleanup() {
    status=$?
    if [ "$status" -eq 0 ]; then rm -rf "$work"; else echo "csp test artifacts: $work" >&2; fi
}
trap cleanup EXIT

cc -std=gnu11 -g -O1 -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all \
   -I userland/libway/include -I userland/libos64/include -I abi/include \
   tools/test_way_csp_host.c userland/libway/csp.c -o "$work/csp_driver"
"$work/csp_driver" tools/tt_captures/chrome_hand_policies.txt
