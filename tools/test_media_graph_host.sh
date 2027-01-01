#!/usr/bin/env bash
set -euo pipefail
cd "$(git rev-parse --show-toplevel)"
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
cc -std=c11 -O2 -g -Wall -Wextra -Wno-missing-field-initializers -Werror -ffp-contract=off \
    -fsanitize=address,undefined -fno-sanitize-recover=all -Iuserland/libmedia/include \
    tools/test_media_graph_host.c userland/libmedia/media_param.c userland/libmedia/media_graph.c userland/libmedia/media_wave.c userland/libmedia/media_compressor.c \
    userland/libmedia/media_buffer_source.c userland/libmedia/media_channels.c -lm -o "$work/test"
"$work/test"
