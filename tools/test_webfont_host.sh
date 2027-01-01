#!/bin/bash
# yonder's font job (userland/apps/yonder/webfont.c) under the sanitizers,
# against a licensed fixture and a WOFF made from it with Python's struct
# alone (each table stored), plus a transformed WOFF2. The backend suite
# walks the decoder allocations separately.

set -eu
cd "$(git rev-parse --show-toplevel)"

work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

ttf=userland/libfreetype/fixtures/DejaVuSans.ttf
python3 - "$ttf" "$work/a.woff" <<'PY'
import struct, sys
sfnt = open(sys.argv[1], 'rb').read()
n = struct.unpack_from('>H', sfnt, 4)[0]
ts = [struct.unpack_from('>4sIII', sfnt, 12 + 16 * i) for i in range(n)]
first = 44 + 20 * n
entries, data = [], b''
for tag, check, off, length in ts:
    body = sfnt[off:off + length]
    entries.append(struct.pack('>4sIIII', tag, first + len(data), length, length, check))
    data += body + b'\0' * (-len(body) % 4)
total = 12 + 16 * n + sum((t[3] + 3) & ~3 for t in ts)
length = first + len(data)
head = struct.pack('>4sIIHHIHHIIIII', b'wOFF', struct.unpack_from('>I', sfnt, 0)[0], length, n, 0, total,
                   1, 0, 0, 0, 0, 0, 0)
open(sys.argv[2], 'wb').write(head + b''.join(entries) + data)
PY

. tools/host_build.sh
host_suffix_table "$work"
mapfile -t ft_sources < <(python3 -c '
import sys
sys.path.insert(0, "tools")
import test_freetype_host as ft
for p in sum(ft.sources(), []):
    print(p.relative_to(ft.REPO))
')
host_flags=(-std=c11 -g -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all
            -fno-builtin -fno-tree-loop-distribute-patterns)
ft_objects=()
for source in "${ft_sources[@]}"; do
    object="$work/${source//\//_}.o"
    extra=()
    if [[ $source == */upstream/* ]]; then
        extra=(-DFT2_BUILD_LIBRARY -Wno-unused-variable -Wno-unused-but-set-variable)
    elif [[ $source == */port/backend.c ]]; then
        extra=(-Dos64_freetype_backend_v1=os64_freetype_real_backend_v1)
    fi
    host_compile "$source" "$object" "${extra[@]}" -DOS64_FREETYPE_HOSTED -fcf-protection=none \
        -Iuserland/libfreetype/port -Iuserland/libfreetype/upstream/include -Iuserland/libos64/include
    ft_objects+=("$object")
done
host_wait
cc "${host_flags[@]}" "${ft_objects[@]}" \
   -I userland/apps/yonder -I userland/libgzip/include -I userland/libway/include \
   -I userland/libfetch/include -I userland/libtls/include -I userland/libhtml/include \
   -I userland/libpage/include -I userland/libos64/include -I userland/libdom/include \
   -I userland/libjs/include -I userland/libway -I abi/include \
   userland/apps/yonder/webfont.c userland/apps/yonder/local_read.c userland/apps/yonder/font_unwrap.c \
   userland/libgzip/zlib.c userland/libgzip/inflate.c userland/libway/origin.c "${host_suffix_sources[@]}" \
   userland/libos64/url.c userland/libos64/str.c userland/libos64/fmt.c tools/test_webfont_host.c \
   tools/host_blob_stub.c \
   -o "$work/webfont"
"$work/webfont" "$ttf" "$work/a.woff" userland/libfreetype/fixtures/DejaVuSansMono.woff2
