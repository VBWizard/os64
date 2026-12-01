#!/bin/bash
# The fetch pipe's byte ring (userland/apps/yonder/fetch_ring.c) on the host
# under ASan and UBSan, against tools/test_fetch_ring_host.c. Its mutants:
# tools/test_fetch_ring_mutants.py.

set -eu
cd "$(git rev-parse --show-toplevel)"

work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

cc -std=c17 -g -O1 -Wall -Wextra -Werror \
   -fsanitize=address,undefined -fno-sanitize-recover=undefined \
   -I userland/apps/yonder \
   tools/test_fetch_ring_host.c userland/apps/yonder/fetch_ring.c -o "$work/test_fetch_ring"

"$work/test_fetch_ring"
