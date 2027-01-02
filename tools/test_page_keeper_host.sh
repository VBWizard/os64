#!/bin/bash
# The lane that writes a kept page (userland/apps/yonder/page_keeper.c) on
# real threads, under ThreadSanitizer and then ASan/UBSan, against
# tools/test_page_keeper_host.c, which says what it checks. `--cost` builds
# it plain instead and prints what handing a resource over costs the
# window's thread.
set -eu
cd "$(git rev-parse --show-toplevel)"

work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

includes=(-I userland/apps/yonder -I userland/libos64/include -I abi/include)
sources=(tools/test_page_keeper_host.c userland/apps/yonder/page_keeper.c)
if [ "${1:-}" = --cost ]; then
    cc -std=gnu17 -O2 -Wall -Wextra -Werror -pthread -D_GNU_SOURCE \
       "${includes[@]}" "${sources[@]}" -o "$work/test_page_keeper_cost"
    "$work/test_page_keeper_cost" --cost
    exit
fi
# ThreadSanitizer wants a position-independent program and the address
# space unrandomized (setarch -R), as tools/test_fetch_pipe_host.sh runs it.
echo "test_page_keeper_host: under ThreadSanitizer"
cc -std=gnu17 -g -O1 -Wall -Wextra -Werror -fsanitize=thread -fPIE -pie -pthread -D_GNU_SOURCE \
   "${includes[@]}" "${sources[@]}" -o "$work/test_page_keeper_tsan"
env TSAN_OPTIONS=halt_on_error=1 setarch -R "$work/test_page_keeper_tsan"
echo "test_page_keeper_host: under ASan/UBSan"
cc -std=gnu17 -g -O1 -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all -pthread \
   -D_GNU_SOURCE "${includes[@]}" "${sources[@]}" -o "$work/test_page_keeper_asan"
"$work/test_page_keeper_asan"
