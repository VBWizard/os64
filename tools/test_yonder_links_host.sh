#!/bin/bash
# Drive yonder's window links (userland/apps/yonder/links.c) on the host over
# POSIX pipes and threads: under ASan and UBSan, then under ThreadSanitizer.
# See tools/test_yonder_links_host.c.

set -eu
cd "$(git rev-parse --show-toplevel)"

work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

sources="userland/apps/yonder/links.c userland/apps/yonder/owl.c tools/test_yonder_links_host.c"
flags="-std=gnu11 -g -O1 -Wall -Wextra -Werror -fno-builtin -I abi/include -I userland/libos64/include -pthread"

cc $flags -fsanitize=address,undefined -fno-sanitize-recover=undefined $sources -o "$work/links_asan"
"$work/links_asan"

# Under `setarch -R`: with the kernel's address randomisation a
# ThreadSanitizer program refuses to start ("unexpected memory mapping").
cc $flags -fsanitize=thread $sources -o "$work/links_tsan"
TSAN_OPTIONS="halt_on_error=1 second_deadlock_stack=1" setarch -R "$work/links_tsan"
