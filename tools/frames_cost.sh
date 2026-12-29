#!/usr/bin/env bash
# frames_cost.sh: builds tools/frames_cost.c, the host driver that measures
# what yonder.conf's `frames = on` costs a script (IFRAME.md § Risks named),
# and prints a table of parts against modes. A measuring tool, not a suite:
# it passes nothing and fails nothing.
#
#   tools/frames_cost.sh OUT [PART...]
#
# OUT is a directory for the objects (kept between runs, so a second run
# recompiles only what changed) and the program, OUT/frames_cost. With no
# PART it builds and stops. Each PART is a row: the median round of
# ROUNDS (default 7) in each of MODES (default "off on"), and on/off. The
# parts and modes are named in tools/frames_cost.js and tools/frames_cost.c.
# Run it pinned to one CPU (CPU=10 by default, `taskset`), and read every
# number as a ratio on this machine, never as a time on the P5.
#
# The libdom, libjs runtime and libhtml objects are compiled here with the
# host's cc at -O2 without sanitizers; the engine core is the object the
# cross compiler built for os64 (userland/obj/js/core.o, from
# `make -C userland js-runtime-test`), so the engine's code is os64's own.
set -euo pipefail
cd "$(git rev-parse --show-toplevel)"
out=${1:?usage: tools/frames_cost.sh OUT [PART...]}
shift
mkdir -p "$out"
[ -f userland/obj/js/core.o ] || make -C userland js-runtime-test > "$out/js-runtime-test.log" 2>&1 ||
    { cat "$out/js-runtime-test.log"; exit 1; }
flags=(-O2 -g -std=gnu11 -ffreestanding -fno-builtin -fno-omit-frame-pointer
    -fno-tree-loop-distribute-patterns -fno-stack-protector -DOS64_JS_TARGET
    '-DLIBDOM_AUDIO_JS="userland/libdom/audio_context.js"' '-DLIBDOM_STREAMS_JS="userland/libdom/streams.js"' '-DLIBJS_INTL_DIR="userland/libjs/intl/"'
    -Iuserland/libmath/include -Iuserland/libjs/port -Iuserland/libjs/include
    -Iuserland/libsvg/include -Iuserland/libpng/include -Iuserland/libcanvas/include -Iuserland/libdraw2d/include -Iuserland/libdom/include -Iuserland/libhtml/include -Iuserland/libxml/include -Iuserland/libpage/include
    -Iuserland/libgarb/include -Iuserland/libway/include -Iuserland/libway -Iuserland/libpage/upstream/ryu -Iuserland/libos64/include -Iabi/include
    -Iuserland/libtls/upstream/inc -isystem userland/obj/js/upstream
    '-DGARB_MODERN_PROBE="animation-name"' -w)
# libway's public-suffix table, which origin.c reads (tools/host_build.sh's
# host_suffix_table), made again only when the list or its generator is newer.
psl=userland/libway/psl/public_suffix_list.dat
if [ ! -f "$out/suffix_table.c" ] || [ "$psl" -nt "$out/suffix_table.c" ] ||
   [ userland/tools/psl_table.py -nt "$out/suffix_table.c" ]; then
    python3 userland/tools/psl_table.py "$psl" "$out/suffix_table.c"
fi
# The sources tools/test_dom_host.sh compiles, less its own case files.
srcs=(userland/libjs/runtime/runtime.c userland/libjs/runtime/ledger.c userland/libjs/runtime/owner_incarnation.c userland/libjs/runtime/owner_tickets.c userland/libjs/intl/intl.c userland/libos64/str.c userland/libos64/fmt.c
    userland/libos64/text.c userland/libos64/text_cache.c userland/libos64/text_decode.c userland/libos64/text_bitmap.c
    userland/libos64/bidi.c userland/libos64/url.c userland/libos64/arena.c tools/test_js_port_calendar.c
    userland/libhtml/{core,encoding,tokenizer,tree,dom,fragment,serialize,serialize_xml,shadow,range}.c userland/libxml/xml.c
    userland/libpage/{core,state,resolve,value,submit,encode,refresh,activate,number,range}.c
    userland/libpage/upstream/ryu/ryu/d2s.c
    userland/libgarb/{tokenize,parse,decode,dump,select,values,props,media,cascade,timing,write}.c
    userland/libsvg/{core,path,geometry,bounds,hit,measure,stroke,scene,paint,gradient,cache}.c
    userland/libway/origin.c userland/libway/sandbox.c userland/libway/csp.c userland/libway/suffix.c "$out/suffix_table.c" userland/libcanvas/gradient.c userland/libcanvas/core.c userland/libcanvas/path.c userland/libcanvas/shadow.c userland/libdraw2d/gradient.c userland/libdraw2d/paint.c userland/libdraw2d/stroke.c userland/libdraw2d/blur.c userland/libpng/encode.c userland/libos64/crc32.c)
for name in core node collection content inner_text event timer task_number window geometry classic chrome style mixin modern view \
    storage performance url encoding screen base64 implementation attr all exception abort blob fetch xhr \
    browsing crypto subtle subtle_core report document frames data_transfer families trusted_types trusted_check webgpu notification dictionary meta_policies clone clone_pack message idle animation webanimation pointer state_chain options selection importmap controls elements members tables \
    forms validity compare custom observer streams \
    sheets rules point rect intersection resize kept css name_only svg_geometry image_data image_bitmap canvas canvas_path canvas_path2d canvas_text canvas_image mutation walker shadow adopted range data_nodes hit audio_buffer audio_context media mse video media_session fullscreen focus blob_url file_reader worker; do
    srcs+=("userland/libdom/$name.c")
done
. tools/subtle_bearssl.sh
# A source is recompiled when it, or any header or included file it read,
# is newer than its object (the -MD dependency file says which).
stale() {
    local object=$1 source=$2
    [ -f "$object" ] && [ -f "$object.d" ] || return 0
    local dep
    for dep in $(sed -e 's/^[^:]*://' -e 's/\\$//' "$object.d"); do
        [ "$dep" -nt "$object" ] && return 0
    done
    [ "$source" -nt "$object" ]
}
objects=()
pids=()
compile() {
    local object=$1
    shift
    "$@" -MD -MF "$object.d" -o "$object" &
    pids+=($!)
    if [ ${#pids[@]} -ge 4 ]; then wait "${pids[0]}"; pids=("${pids[@]:1}"); fi
}
for source in "${srcs[@]}"; do
    object="$out/${source//\//_}.o"
    objects+=("$object")
    # libhtml and libdom each define a private d_alloc; one program links both.
    extra=()
    [[ "$source" == userland/libdom/* ]] && extra=(-Dd_alloc=dom_priv_alloc)
    stale "$object" "$source" && compile "$object" cc "${flags[@]}" "${extra[@]}" -c "$source"
done
for source in "${SUBTLE_BEARSSL_SOURCES[@]}"; do
    object="$out/bearssl-$(basename "$source" .c).o"
    objects+=("$object")
    stale "$object" "$source" && compile "$object" cc -O2 -std=gnu11 -w "${SUBTLE_BEARSSL_FLAGS[@]}" -c "$source"
done
mapfile -t ft_sources < <(python3 -I -c '
import sys
sys.path.insert(0, "tools")
import test_freetype_host as ft
for p in sum(ft.sources(), []):
    print(p.relative_to(ft.REPO))
')
for source in "${ft_sources[@]}"; do
    object="$out/${source//\//_}.o"
    objects+=("$object")
    stale "$object" "$source" && compile "$object" cc "${flags[@]}" -DOS64_FREETYPE_HOSTED -DFT2_BUILD_LIBRARY \
        -Iuserland/libfreetype/port -Iuserland/libfreetype/upstream/include \
        -fcf-protection=none -fno-fast-math -ffp-contract=off -c "$source"
done
driver="$out/frames_cost.o"
stale "$driver" tools/frames_cost.c && compile "$driver" cc -O2 -g -std=gnu11 -Wall -Wextra -Werror \
    -Iuserland/libdom/include -Iuserland/libhtml/include -Iuserland/libpage/include -Iuserland/libway/include \
    -Iuserland/libjs/include -Iuserland/libos64/include -Iabi/include -c tools/frames_cost.c
for p in "${pids[@]}"; do wait "$p"; done
mapfile -t maths < <(make -s -C userland --no-print-directory math-host-flags 2>/dev/null | python3 -I -c '
import shlex, sys
for line in sys.stdin:
    if line.startswith("MATH_OBJS="):
        print("\n".join(shlex.split(line.split("=", 1)[1])[0].split()))
')
[ "${#maths[@]}" -gt 0 ] || { echo "frames_cost: libmath's objects are not listed" >&2; exit 2; }
# libos64's string functions, kept private so they do not replace the host C
# library's for everything else in the program.
str="$out/userland_libos64_str.c.o"
objcopy --localize-symbol=memcpy --localize-symbol=memmove --localize-symbol=memset --localize-symbol=memcmp \
    "$str" "$out/str-local.o"
linked=()
for o in "${objects[@]}"; do [ "$o" = "$str" ] && linked+=("$out/str-local.o") || linked+=("$o"); done
cc -pthread -Wl,-z,noexecstack userland/obj/js/core.o "${maths[@]}" "${linked[@]}" "$driver" -lm -o "$out/frames_cost"
[ $# -gt 0 ] || { echo "built $out/frames_cost"; exit 0; }
modes=(${MODES:-off on})
printf '%-12s' part
for m in "${modes[@]}"; do printf '%10s' "$m"; done
printf '%10s\n' "on/off"
for part in "$@"; do
    printf '%-12s' "$part"
    declare -A got=()
    for m in "${modes[@]}"; do
        line=$(taskset -c "${CPU:-10}" "$out/frames_cost" "$m" tools/frames_cost.js "$part" "${ROUNDS:-7}" | grep '^RESULT') ||
            { echo " $m: failed" >&2; exit 1; }
        got[$m]=$(sed 's/.*median round \([0-9.]*\).*/\1/' <<< "$line")
        printf '%10s' "${got[$m]}"
    done
    if [ -n "${got[off]:-}" ] && [ -n "${got[on]:-}" ]; then
        awk -v a="${got[on]}" -v b="${got[off]}" 'BEGIN { printf "%10.2f\n", (b > 0 ? a / b : 0) }'
    else
        echo
    fi
    unset got
done
