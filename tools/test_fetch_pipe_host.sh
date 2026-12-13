#!/bin/bash
# The fetch pipe's ring with its two sides on two threads
# (userland/apps/yonder/fetch_pipe.c over fetch_ring.c), under
# ThreadSanitizer and then ASan/UBSan, against tools/test_fetch_pipe_host.c,
# which says what it checks. The ring's arithmetic alone:
# tools/test_fetch_ring_host.sh.
set -eu
cd "$(git rev-parse --show-toplevel)"

work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

includes=(-I userland/apps/yonder -I userland/libway/include -I userland/libway -I userland/libfetch/include
          -I userland/libtls/include -I userland/libgzip/include -I userland/libos64/include
          -I userland/libhtml/include -I userland/libpage/include -I userland/libdom/include
          -I userland/libjs/include -I abi/include)
sources=(tools/test_fetch_pipe_host.c userland/apps/yonder/fetch_pipe.c userland/apps/yonder/fetch_ring.c
         userland/libos64/str.c)
# ThreadSanitizer wants a position-independent program and the address
# space unrandomized (setarch -R), as tools/test_media_fed_host.sh runs it.
echo "test_fetch_pipe_host: under ThreadSanitizer"
cc -std=gnu17 -g -O1 -Wall -Wextra -Werror -fsanitize=thread -fPIE -pie -pthread -D_GNU_SOURCE \
   "${includes[@]}" "${sources[@]}" -o "$work/test_fetch_pipe_tsan"
env TSAN_OPTIONS=halt_on_error=1 setarch -R "$work/test_fetch_pipe_tsan"
echo "test_fetch_pipe_host: under ASan/UBSan"
cc -std=gnu17 -g -O1 -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all -pthread \
   -D_GNU_SOURCE "${includes[@]}" "${sources[@]}" -o "$work/test_fetch_pipe_asan"
"$work/test_fetch_pipe_asan"
