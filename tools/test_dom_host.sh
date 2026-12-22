#!/usr/bin/env bash
set -euo pipefail
cd "$(git rev-parse --show-toplevel)"
# tools/test_dom_host_parallel.py builds the probes through this script and
# runs them itself: DOM_HOST_WORK names the directory it owns, which is built
# into and left alone, and DOM_HOST_BUILD_ONLY=1 stops before the probes run.
if [ -n "${DOM_HOST_WORK:-}" ]; then
    work=$DOM_HOST_WORK
    mkdir -p "$work"
else
    work=$(mktemp -d -t os64-dom-host.XXXXXX)
    cleanup() {
        result=$?
        if [ "$result" -eq 0 ] && [ "${DOM_HOST_KEEP:-0}" = 0 ]; then rm -rf "$work"; else echo "DOM host artifacts: $work" >&2; fi
    }
    trap cleanup EXIT
fi
# DOM_HOST_BUILD_JOBS=N compiles N objects at once (absent, one at a time); a
# compile that fails leaves its mark, and each link waits for every compile
# before it and stops at a mark. A work directory used again starts without
# the last build's mark.
build_jobs=${DOM_HOST_BUILD_JOBS:-1}
rm -f "$work/compile-failed"
compiling=0
compile() {
    if [ "$build_jobs" -le 1 ]; then "$@"; return; fi
    if [ "$compiling" -ge "$build_jobs" ]; then wait -n || true; compiling=$((compiling - 1)); fi
    { "$@" || touch "$work/compile-failed"; } &
    compiling=$((compiling + 1))
}
compiled() {
    wait
    compiling=0
    if [ -e "$work/compile-failed" ]; then echo "DOM host: a compile failed (above)" >&2; exit 1; fi
}
# libos64's string routines, kept out of the host C library's way.
localized() {
    local object=$1
    shift
    "$@" && objcopy --localize-symbol=memcpy --localize-symbol=memmove --localize-symbol=memset \
        --localize-symbol=memcmp "$object" "$object-local"
}
for name in core node collection content inner_text event timer window geometry classic chrome style mixin modern view \
    storage performance url encoding screen base64 implementation attr all exception abort blob fetch xhr \
    browsing crypto subtle subtle_core report document frames clone clone_pack message idle animation webanimation pointer options selection importmap controls elements members tables \
    forms validity compare custom observer streams \
    sheets rules point rect intersection resize kept css name_only svg_geometry image_data canvas canvas_path canvas_path2d canvas_text canvas_image mutation walker shadow adopted range data_nodes hit audio_buffer audio_context media mse video media_session fullscreen focus blob_url file_reader; do
    test -f "userland/libdom/$name.c" || { echo "libdom implementation pending: $name.c" >&2; exit 1; }
done
# THE ONE DOOR (attr.c): libdom sets and removes attributes through d_set_attr
# alone, which is what lets a removal detach the Attr standing for it. A call
# to an attribute verb anywhere else in libdom would remove one unseen.
if grep -n 'os64_page_node_set_attr\|os64_html_set_attr\|os64_html_remove_attr' userland/libdom/*.c |
    grep -v '^userland/libdom/attr\.c:'; then
    echo "libdom: an attribute verb outside attr.c's d_set_attr (above)" >&2
    exit 1
fi
# The [CEReactions] table's parser against a sample of every IDL shape it
# reads (the table itself is held to the IDL by --check, which needs WPT).
python3 tools/ce_reactions.py --selftest
# A case family a filter can run is also in the whole run, or exempt by name
# with its reason: one reachable only by its filter fails unseen.
python3 -I tools/test_dom_host_families.py
make -C userland -j8 js-runtime-test > "$work/build.log" 2>&1 || { cat "$work/build.log"; exit 1; }
flags=(-O2 -g -std=gnu11 -Wall -Wextra -Werror -ffreestanding -fno-builtin
    -fno-tree-loop-distribute-patterns -fno-stack-protector -DOS64_JS_TARGET
    '-DLIBDOM_AUDIO_JS="userland/libdom/audio_context.js"' '-DLIBDOM_STREAMS_JS="userland/libdom/streams.js"' '-DLIBJS_INTL_DIR="userland/libjs/intl/"'
    -Iuserland/libmath/include -Iuserland/libmedia/include -Iuserland/libjs/port -Iuserland/libjs/include
    -Iuserland/libsvg/include -Iuserland/libpng/include -Iuserland/libcanvas/include -Iuserland/libdraw2d/include -Iuserland/libdom/include -Iuserland/libhtml/include -Iuserland/libxml/include -Iuserland/libpage/include
    -Iuserland/libgarb/include -Iuserland/libway/include -Iuserland/libway -Iuserland/libpage/upstream/ryu -Iuserland/libos64/include -Iabi/include
    -Iuserland/libtls/upstream/inc -isystem userland/obj/js/upstream -fsanitize=address,undefined -fno-sanitize-recover=all
    '-DGARB_MODERN_PROBE="animation-name"')
# Every answer the Window's name index gives, and the whole table once the
# document has changed, is checked against a walk of the document, and a
# disagreement stops the suite (window_index.inc).
flags+=(-DOS64_DOM_NAME_INDEX_CHECK)
# DOM_GC_STRESS=1: a whole engine collection at each of libdom's safe points
# (report.c d_safe_point), so every mark is checked by the engine's
# assertions many times over.
if [ "${DOM_GC_STRESS:-0}" = 1 ]; then flags+=(-DOS64_DOM_GC_STRESS); fi
# The engine under the sanitizers, for the second profile; quickjs.c is the
# largest unit, so it is compiled first.
engine_flags=("${flags[@]}" -U__linux__ -Iuserland/libjs/port/compat
    '-DCONFIG_VERSION="2026-06-04"' -Wno-unused-parameter -Wno-sign-compare
    -Wno-missing-field-initializers -Wno-implicit-fallthrough)
engine=()
for name in quickjs dtoa libregexp libunicode cutils; do
    object="$work/engine-$name.o"
    compile cc "${engine_flags[@]}" -fno-sanitize=undefined -c "userland/obj/js/upstream/$name.c" -o "$object"
    engine+=("$object")
done
for name in allocator platform format; do
    object="$work/port-$name.o"
    compile cc "${flags[@]}" -c "userland/libjs/port/$name.c" -o "$object"
    engine+=("$object")
done
# The probe marks a property the Modern Web arc did not add, so the binding's
# side of the mark (a style member that goes with the switch) has one to
# hold to (tools/test_dom_modern.inc); libgarb's own suite proves the rest.
objects=()
. tools/host_build.sh
host_suffix_table "$work"
for source in "${host_suffix_sources[@]}" userland/libjs/runtime/runtime.c userland/libjs/runtime/ledger.c userland/libjs/runtime/owner_incarnation.c userland/libjs/runtime/owner_tickets.c userland/libjs/intl/intl.c userland/libos64/str.c userland/libos64/fmt.c \
    userland/libos64/text.c userland/libos64/text_cache.c userland/libos64/text_decode.c userland/libos64/text_bitmap.c \
    userland/libos64/bidi.c userland/libos64/url.c userland/libos64/arena.c tools/test_js_port_calendar.c tools/test_dom_host.c \
    userland/libhtml/{core,encoding,tokenizer,tree,dom,fragment,serialize,serialize_xml,shadow,range}.c userland/libxml/xml.c \
    userland/libpage/{core,state,resolve,value,submit,encode,refresh,activate,number,range}.c \
    userland/libmedia/{media_param,media_graph,media_wave,media_compressor,media_buffer_source,media_channels}.c \
    userland/libpage/upstream/ryu/ryu/d2s.c \
    userland/libgarb/{tokenize,parse,decode,dump,select,values,props,media,cascade,timing,write}.c \
    userland/libsvg/{core,path,geometry,bounds,hit,stroke,scene,paint,gradient,cache}.c \
    userland/libway/origin.c userland/libcanvas/gradient.c userland/libcanvas/core.c userland/libcanvas/path.c userland/libcanvas/shadow.c userland/libdraw2d/gradient.c userland/libdraw2d/paint.c userland/libdraw2d/stroke.c userland/libdraw2d/blur.c userland/libpng/encode.c userland/libos64/crc32.c; do
    object="$work/${source//\//_}.o"
    observer=()
    if [ "$source" = userland/libjs/runtime/runtime.c ]; then
        observer=(-Djs_owner_incarnation_reserve=d_lifetime_observed_context_reserve)
    fi
    if [ "$source" = userland/libos64/str.c ]; then
        compile localized "$object" cc "${flags[@]}" "${observer[@]}" -c "$source" -o "$object"
        object="$object-local"
    else
        compile cc "${flags[@]}" "${observer[@]}" -c "$source" -o "$object"
    fi
    objects+=("$object")
done
# THE FRONT DOOR'S CASE calls libdom's exported names and nothing else, so it
# is compiled with the public include directories alone and may not include
# a header by a quoted path (a private header is one quote away).
if grep -n '^[[:space:]]*#[[:space:]]*include[[:space:]]*"' tools/test_dom_frames_door.c; then
    echo "test_dom_frames_door.c: a quoted #include (above); the door's case takes public headers alone" >&2
    exit 1
fi
compile cc -O2 -g -std=gnu11 -Wall -Wextra -Werror -ffreestanding -fno-builtin -fno-stack-protector \
    -Iuserland/libdom/include -Iuserland/libhtml/include -Iuserland/libpage/include -Iuserland/libway/include \
    -Iuserland/libjs/include -Iuserland/libos64/include -Iuserland/libcanvas/include \
    -Iuserland/libdraw2d/include -Iabi/include -fsanitize=address,undefined \
    -fno-sanitize-recover=all -c tools/test_dom_frames_door.c -o "$work/frames-door.o"
objects+=("$work/frames-door.o")
# Source-local interception counts binding allocations without attributing
# engine or tree allocations to the binding's own failure sweep. The private
# allocator name is distinct because these DSOs share one host executable.
for name in core node collection content inner_text event timer window geometry classic chrome style mixin modern view \
    storage performance url encoding screen base64 implementation attr all exception abort blob fetch xhr \
    browsing crypto subtle subtle_core report document frames clone clone_pack message idle animation webanimation pointer options selection importmap controls elements members tables \
    forms validity compare custom observer streams \
    sheets rules point rect intersection resize kept css name_only svg_geometry image_data canvas canvas_path canvas_path2d canvas_text canvas_image mutation walker shadow adopted range data_nodes hit audio_buffer audio_context media mse video media_session fullscreen focus blob_url file_reader; do
    object="$work/dom-$name.o"
    compile cc "${flags[@]}" -Dd_alloc=dom_host_private_alloc -Dos64_malloc=dom_host_malloc -Dos64_calloc=dom_host_calloc \
        -Dos64_realloc=dom_host_realloc -Dos64_free=dom_host_free \
        -Dos64_malloc_size=dom_host_malloc_size -c "userland/libdom/$name.c" -o "$object"
    objects+=("$object")
done
# The BearSSL sources crypto.subtle calls, as libtls configures them
# (tools/subtle_bearssl.sh): libdom links their objects privately.
. tools/subtle_bearssl.sh
for source in "${SUBTLE_BEARSSL_SOURCES[@]}"; do
    object="$work/bearssl-$(basename "$source" .c).o"
    compile cc -O2 -g -std=gnu11 -fsanitize=address,undefined -fno-sanitize-recover=all "${SUBTLE_BEARSSL_FLAGS[@]}" \
        -c "$source" -o "$object"
    objects+=("$object")
done
mapfile -t ft_sources < <(python3 -c '
import sys
sys.path.insert(0,"tools")
import test_freetype_host as ft
for p in sum(ft.sources(),[]):
    print(p.relative_to(ft.REPO))
')
for source in "${ft_sources[@]}"; do
    object="$work/${source//\//_}.o"
    compile cc "${flags[@]}" -DOS64_FREETYPE_HOSTED -DFT2_BUILD_LIBRARY \
        -Iuserland/libfreetype/port -Iuserland/libfreetype/upstream/include \
        -Wno-unused-variable -Wno-unused-but-set-variable -fcf-protection=none \
        -fno-fast-math -ffp-contract=off -c "$source" -o "$object"
    objects+=("$object")
done
mapfile -t maths < <(make -s -C userland math-host-flags | python3 -c '
import shlex,sys
for line in sys.stdin:
    if line.startswith("MATH_OBJS="):
        print("\n".join(shlex.split(line.split("=",1)[1])[0].split()))
')
# Which profile a probe is, for a case whose check depends on it: under the
# target engine's allocator an engine allocation reaches the count only when
# that allocator's heap grows; under the sanitized engine every one does.
for profile in target:false sanitized:true; do
    echo "#include <stdbool.h>
const bool dom_host_engine_counts_every_allocation = ${profile#*:};" > "$work/profile-${profile%%:*}.c"
    compile cc -c "$work/profile-${profile%%:*}.c" -o "$work/profile-${profile%%:*}.o"
done
compiled
compile cc -fsanitize=address,undefined -pthread -Wl,-z,noexecstack -Wl,--wrap=d_location_exotic_install -Wl,--wrap=d_window_named_prototype userland/obj/js/core.o \
    "${maths[@]}" "${objects[@]}" "$work/profile-target.o" -o "$work/target-core-probe"
compile cc -fsanitize=address,undefined -pthread -Wl,-z,noexecstack -Wl,--wrap=d_location_exotic_install -Wl,--wrap=d_window_named_prototype "${engine[@]}" \
    "${maths[@]}" "${objects[@]}" "$work/profile-sanitized.o" -o "$work/sanitized-core-probe"
compiled
if [ "${DOM_HOST_BUILD_ONLY:-0}" = 1 ]; then exit 0; fi
for probe in target-core-probe sanitized-core-probe; do
    echo "DOM profile: $probe"
    "$work/$probe" "$@"
done
