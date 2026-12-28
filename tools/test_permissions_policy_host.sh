#!/bin/bash
# libway's reading of Permissions-Policy (way/permissions_policy.h) on the host,
# under ASan and UBSan: one browser's captured answers as data, the grammar's
# corners, the older header, and cut and garbled values never read past their
# length. tools/test_permissions_policy_host.c says what is proved.
#
#   tools/test_permissions_policy_host.sh [fuzz rounds, default 20000]
set -eu
cd "$(git rev-parse --show-toplevel)"

work=$(mktemp -d)
cleanup() {
    status=$?
    if [ "$status" -eq 0 ]; then rm -rf "$work"; else echo "permissions policy test artifacts: $work" >&2; fi
}
trap cleanup EXIT

. tools/host_build.sh
host_flags=(-std=c11 -g -O1 -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all
            -I userland/libway/include -I userland/libway -I userland/libos64/include -I abi/include)
host_suffix_table "$work"
host_sources=(tools/test_permissions_policy_host.c userland/libway/permissions_policy.c userland/libway/origin.c
              "${host_suffix_sources[@]}"
              userland/libos64/url.c userland/libos64/str.c userland/libos64/fmt.c)
host_objects "$work"
cc -fsanitize=address,undefined "${host_objs[@]}" -o "$work/permissions_policy_driver"

"$work/permissions_policy_driver" "${1:-20000}"
