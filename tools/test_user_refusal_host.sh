#!/bin/bash
# The user-copy check's refusal ring and its line (kernel/src/user_refusal.c)
# on the host, under ThreadSanitizer (set up as tools/test_media_fed_host.sh
# runs it) and then ASan/UBSan, against tools/test_user_refusal_host.c, which
# says what it checks.
set -eu
cd "$(git rev-parse --show-toplevel)"

work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

src=(tools/test_user_refusal_host.c kernel/src/user_refusal.c)
echo "test_user_refusal_host: under ThreadSanitizer"
cc -std=gnu17 -g -O1 -Wall -Wextra -Werror -fsanitize=thread -fPIE -pie -pthread -I kernel/include "${src[@]}" \
   -o "$work/t_tsan"
env TSAN_OPTIONS=halt_on_error=1 setarch -R "$work/t_tsan"
echo "test_user_refusal_host: under ASan/UBSan"
cc -std=gnu17 -g -O1 -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all -pthread \
   -I kernel/include "${src[@]}" -o "$work/t_asan"
"$work/t_asan"
