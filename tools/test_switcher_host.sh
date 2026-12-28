#!/bin/bash
set -eu
cd "$(git rev-parse --show-toplevel)"
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
cc -std=c11 -O2 -g -Wall -Wextra -Werror -ffunction-sections -fdata-sections \
    -Wl,--gc-sections -fsanitize=address,undefined -fno-omit-frame-pointer \
    -fno-sanitize-recover=all -Iabi/include -Ikernel/include -Ikernel/include/memory \
    tools/test_switcher_host.c kernel/src/gui/surface.c kernel/src/gui/plane_compose.c \
    shared/decoration.c -o "$work/switcher"
"$work/switcher"
