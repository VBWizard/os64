#!/bin/bash
# The requests that outlive their page (userland/apps/yonder/outlive.c) on
# real threads, under ThreadSanitizer and then ASan/UBSan, against
# tools/test_outlive_host.c, which says what it checks.
set -eu
cd "$(git rev-parse --show-toplevel)"

work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

includes=(-I userland/apps/yonder -I userland/libos64/include -I userland/libhtml/include
          -I userland/libpage/include -I userland/libdom/include -I userland/libjs/include
          -I userland/libway/include -I userland/libfetch/include -I userland/libtls/include -I abi/include)
sources=(tools/test_outlive_host.c userland/apps/yonder/outlive.c)
# ThreadSanitizer wants a position-independent program and the address
# space unrandomized (setarch -R), as tools/test_fetch_pipe_host.sh runs it.
echo "test_outlive_host: under ThreadSanitizer"
cc -std=gnu17 -g -O1 -Wall -Wextra -Werror -fsanitize=thread -fPIE -pie -pthread -D_GNU_SOURCE \
   "${includes[@]}" "${sources[@]}" -o "$work/test_outlive_tsan"
env TSAN_OPTIONS=halt_on_error=1 setarch -R "$work/test_outlive_tsan"
echo "test_outlive_host: under ASan/UBSan"
cc -std=gnu17 -g -O1 -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all -pthread \
   -D_GNU_SOURCE "${includes[@]}" "${sources[@]}" -o "$work/test_outlive_asan"
"$work/test_outlive_asan"
