#!/usr/bin/env bash
set -euo pipefail
cd "$(git rev-parse --show-toplevel)"
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
cc -std=c11 -O2 -g -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all \
    -Iuserland/libmedia/include -Iuserland/tests/mediatest tools/test_media_buffer_source_host.c \
    userland/libmedia/media_buffer_source.c userland/libmedia/media_channels.c -lm -o "$work/test"
"$work/test"
