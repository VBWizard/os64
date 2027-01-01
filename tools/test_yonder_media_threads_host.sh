#!/bin/bash
# Exercise Yonder's media thread-start and live renderer disconnect paths
# on the host under ASan and UBSan.
#
#   tools/test_yonder_media_threads_host.sh

set -eu
cd "$(git rev-parse --show-toplevel)"

work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

cc -std=gnu11 -g -O1 -Wall -Wextra -Werror -fsanitize=address,undefined \
   -fno-sanitize-recover=undefined -fno-builtin \
   -I abi/include -I userland/libos64/include -I userland/libmedia/include \
   -I userland/libdom/include -I userland/libhtml/include -I userland/libpage/include \
   -I userland/libflow/include -I userland/libgarb/include -I userland/libway/include \
   -I userland/libfetch/include -I userland/libimage/include -I userland/libtls/include \
   -I userland/libtls/upstream/inc -I userland/libjs/include -I userland/libjs/port \
   -I userland/libcanvas/include -I userland/libdraw2d/include -I userland/libpng/include \
   -I userland/libxml/include -I userland/libsvg/include -I userland/libmath/include \
   -I userland/libwebp/include -I userland/libgzip/include -I userland/apps/yonder \
   -isystem userland/obj/js/upstream \
   tools/test_yonder_media_threads_host.c userland/apps/yonder/media_bytes.c \
   userland/libmedia/media_graph.c userland/libmedia/media_wave.c userland/libmedia/media_compressor.c userland/libmedia/media_param.c userland/libmedia/media_buffer_source.c userland/libmedia/media_channels.c userland/libmedia/media_queue.c userland/libmedia/media_pcm.c \
   -lm -o "$work/test_yonder_media_threads"

"$work/test_yonder_media_threads"
