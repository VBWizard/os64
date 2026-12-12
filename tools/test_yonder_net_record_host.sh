#!/bin/bash
# yonder's network record (userland/apps/yonder/net_record.c) on the host,
# under ThreadSanitizer (a job's thread and the window share its lock) and
# under ASan/UBSan. tools/test_yonder_net_record_host.c says what is proved.
set -eu
cd "$(git rev-parse --show-toplevel)"

work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

includes=(-I userland/apps/yonder -I userland/libfetch/include -I userland/libtls/include
          -I userland/libgzip/include -I userland/libos64/include -I abi/include)
sources=(tools/test_yonder_net_record_host.c userland/apps/yonder/net_record.c
         userland/libos64/str.c userland/libos64/fmt.c)
echo "test_yonder_net_record_host: under ThreadSanitizer"
cc -std=gnu17 -g -O1 -Wall -Wextra -Werror -fsanitize=thread -fPIE -pie -pthread -D_GNU_SOURCE \
   "${includes[@]}" "${sources[@]}" -o "$work/net_record_tsan"
env TSAN_OPTIONS=halt_on_error=1 setarch -R "$work/net_record_tsan"
echo "test_yonder_net_record_host: under ASan/UBSan"
cc -std=gnu17 -g -O1 -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all -pthread \
   -D_GNU_SOURCE "${includes[@]}" "${sources[@]}" -o "$work/net_record_asan"
"$work/net_record_asan"
