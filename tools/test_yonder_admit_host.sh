#!/bin/bash
# Drive yonder's door and question words (userland/apps/yonder/admit.c) on
# the host, under ASan and UBSan. See tools/test_yonder_admit_host.c.

set -eu
cd "$(git rev-parse --show-toplevel)"

work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

cc -std=c11 -g -O1 -Wall -Wextra -Werror -fsanitize=address,undefined \
   -fno-sanitize-recover=undefined \
   userland/apps/yonder/admit.c tools/test_yonder_admit_host.c -o "$work/test_admit"

"$work/test_admit"
