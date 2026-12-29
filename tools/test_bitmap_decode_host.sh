#!/usr/bin/env bash
# createImageBitmap(blob)'s decoder over the real work pool, whose host
# threads and pipes are test_work_host.c's, built apart with its own gui.h.
set -eu
cd "$(git rev-parse --show-toplevel)"
bitmap_test_dir=$(mktemp -d)
trap 'rm -rf "$bitmap_test_dir"' EXIT
mkdir -p "$bitmap_test_dir/os64"
cat > "$bitmap_test_dir/os64/gui.h" <<'HEADER'
#include <stdint.h>
typedef struct { int unused; } os64_gui_window_state_t;
int64_t os64_gui_window_get_state(int64_t, os64_gui_window_state_t *);
int64_t os64_gui_event_ring(int64_t, uint32_t);
HEADER
flags=(-D_DEFAULT_SOURCE -std=c11 -pthread -g -O1 -Wall -Wextra -Werror
    -fsanitize=address,undefined -fno-sanitize-recover=all)
cc "${flags[@]}" -Dmain=work_host_main -I "$bitmap_test_dir" \
    -I userland/libos64/include -I abi/include -c tools/test_work_host.c -o "$bitmap_test_dir/work.o"
includes=(-I abi/include)
for directory in userland/lib*/include; do includes+=(-I "$directory"); done
cc "${flags[@]}" -fno-builtin "${includes[@]}" \
    tools/test_bitmap_decode_host.c "$bitmap_test_dir/work.o" -o "$bitmap_test_dir/test"
"$bitmap_test_dir/test"
