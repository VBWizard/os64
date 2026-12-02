#!/usr/bin/env bash
# os64_slurp against files it is told about (tools/test_slurp_host.c), under
# ASan and UBSan.
set -euo pipefail
cd "$(git rev-parse --show-toplevel)"
work=$(mktemp -d -t os64-slurp-host.XXXXXX)
trap 'rm -rf "$work"' EXIT
cc -std=c11 -O1 -g -Wall -Wextra -Werror -fno-builtin -fsanitize=address,undefined -fno-sanitize-recover=all \
    -I userland/libos64/include -I abi/include \
    tools/test_slurp_host.c userland/libos64/slurp.c -o "$work/slurp"
"$work/slurp"
