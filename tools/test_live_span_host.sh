#!/bin/bash
# Drive yonder's live seek bar span (userland/apps/yonder/live_span.c) on the
# host, under ASan and UBSan. See tools/test_live_span_host.c.

set -eu
cd "$(git rev-parse --show-toplevel)"

work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

cc -std=c11 -g -O1 -Wall -Wextra -Werror -fsanitize=address,undefined \
   -fno-sanitize-recover=undefined \
   userland/apps/yonder/live_span.c tools/test_live_span_host.c -lm -o "$work/test_live_span"

"$work/test_live_span"
