#!/usr/bin/env bash
set -euo pipefail
cd "$(git rev-parse --show-toplevel)"
work=$(mktemp -d -t os64-slow-observer.XXXXXX)
trap 'rm -rf "$work"' EXIT

build_observer() {
    local flags=(-std=c17 -g -O1 -Wall -Wextra -Werror -Iuserland/libos64/include -Iabi/include
                 -fsanitize="$1" -fno-sanitize-recover=all)
    cc "${flags[@]}" -ffreestanding -fno-builtin -c userland/libos64/str.c -o "$work/str.o"
    objcopy --localize-symbol=memcpy --localize-symbol=memmove --localize-symbol=memset \
            --localize-symbol=memcmp "$work/str.o"
    cc "${flags[@]}" -pthread -Iuserland/libjs/include tools/test_slow_observer_host.c \
       userland/apps/yonder/slow_task.c "$work/str.o" -o "$work/observer"
}

build_observer address,undefined
"$work/observer"
build_observer thread
TSAN_OPTIONS="halt_on_error=1" setarch -R "$work/observer"
