#!/bin/bash
# libway's sandbox word (way/sandbox.h) on the host, under ASan and UBSan:
# every token and rule of HTML § 7.1.5's parse, as Chrome 159 answers it.
# tools/test_way_sandbox_host.c says what is proved.
#
#   tools/test_way_sandbox_host.sh
set -eu
cd "$(git rev-parse --show-toplevel)"

work=$(mktemp -d)
cleanup() {
    status=$?
    if [ "$status" -eq 0 ]; then rm -rf "$work"; else echo "sandbox test artifacts: $work" >&2; fi
}
trap cleanup EXIT

cc -std=c11 -g -O1 -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all \
   -I userland/libway/include \
   tools/test_way_sandbox_host.c userland/libway/sandbox.c -o "$work/sandbox_driver"
"$work/sandbox_driver"
