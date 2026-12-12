#!/bin/bash
# Drive yonder's link records (userland/apps/yonder/owl.c) on the host,
# under ASan and UBSan, beside a model. See tools/test_owl_host.c.

set -eu
cd "$(git rev-parse --show-toplevel)"

work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

cc -std=c11 -g -O1 -Wall -Wextra -Werror -fsanitize=address,undefined \
   -fno-sanitize-recover=undefined \
   userland/apps/yonder/owl.c tools/test_owl_host.c -o "$work/test_owl"

"$work/test_owl"
