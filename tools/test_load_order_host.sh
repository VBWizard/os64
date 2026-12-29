#!/bin/bash
# Run yonder's load order (userland/apps/yonder/load_order.c: what a
# document does next between its parse's end and its `load`) on the host
# under ASan and UBSan, against tools/test_load_order_host.c.

set -eu
cd "$(git rev-parse --show-toplevel)"

work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

cc -std=c17 -g -O1 -Wall -Wextra -Werror \
   -fsanitize=address,undefined -fno-sanitize-recover=undefined \
   -I userland/apps/yonder \
   tools/test_load_order_host.c userland/apps/yonder/load_order.c -o "$work/test_load_order"

"$work/test_load_order"
