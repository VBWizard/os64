#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
work=$(mktemp -d -t os64-wpa2.XXXXXX)
trap 'rm -rf "$work"' EXIT
bearssl=userland/libtls/upstream
sources=(
    "$bearssl"/src/hash/sha1.c
    "$bearssl"/src/mac/hmac.c
    "$bearssl"/src/codec/{dec32be,enc32be,dec32le,enc32le,enc64be}.c
    "$bearssl"/src/symcipher/{aes_common,aes_ct64,aes_ct64_dec,aes_ct64_cbcdec}.c
)
for test in test_wpa2_host test_wifid_host; do
    cc -ffunction-sections -fdata-sections -Wl,--gc-sections -O1 -g -std=gnu11 -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all \
    -include userland/libtls/port/config.h -I"$bearssl/inc" -I"$bearssl/src" \
    -Iabi/include -Iuserland/libos64/include \
    -Dos64_memcpy=memcpy -Dos64_memset=memset -Dos64_memcmp=memcmp \
    "tools/$test.c" userland/common/wpa2.c "${sources[@]}" -o "$work/$test"
    "$work/$test"
done
