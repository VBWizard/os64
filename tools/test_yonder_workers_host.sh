#!/bin/bash
# Drive yonder's dedicated workers (userland/apps/yonder/worker.c) on the
# host over real threads: under ASan and UBSan, then under ThreadSanitizer.
# See tools/test_yonder_workers_host.c.

set -eu
cd "$(git rev-parse --show-toplevel)"

work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

sources="userland/apps/yonder/worker.c userland/apps/yonder/fetch_pipe.c userland/apps/yonder/fetch_ring.c userland/libway/csp.c userland/libdom/task_number.c tools/host_bell.c tools/host_thread.c tools/test_yonder_workers_host.c"
includes="-I tools -I userland/apps/yonder -I abi/include"
for lib in libos64 libdom libjs libtls libway libfetch libhtml libpage libgzip libflow libgarb libdraw2d \
           libimage libcanvas libsvg libxml libmedia; do
    includes="$includes -I userland/$lib/include"
done
flags="-std=gnu11 -g -O1 -Wall -Wextra -Werror -fno-builtin $includes -pthread"

cc $flags -fsanitize=address,undefined -fno-sanitize-recover=undefined $sources -o "$work/workers_asan"
"$work/workers_asan"

# Under `setarch -R`: with the kernel's address randomisation a
# ThreadSanitizer program refuses to start ("unexpected memory mapping").
cc $flags -fsanitize=thread $sources -o "$work/workers_tsan"
TSAN_OPTIONS="halt_on_error=1 second_deadlock_stack=1" setarch -R "$work/workers_tsan"
