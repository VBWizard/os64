#!/bin/bash
# Drive yonder's choice of a page's icon (userland/apps/yonder/icon.c) on the
# host, under ASan and UBSan. See tools/test_icon_host.c.
#
#   tools/test_icon_host.sh

set -eu
cd "$(git rev-parse --show-toplevel)"

work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

cc -std=c11 -g -O1 -Wall -Wextra -Werror -fsanitize=address,undefined \
   -fno-sanitize-recover=undefined -fno-builtin -Iuserland/libos64/include -Iabi/include \
   userland/apps/yonder/icon.c userland/libos64/str.c tools/test_icon_host.c -o "$work/test_icon"

"$work/test_icon"
