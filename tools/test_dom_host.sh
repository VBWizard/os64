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
    # A failed run keeps its folder to be looked at, so each run first clears
    # this test's old ones (tools/host_tmp_sweep.sh says which and when).
    bash tools/host_tmp_sweep.sh os64-dom-host
    work=$(mktemp -d -t os64-dom-host.XXXXXX)
    cleanup() {
        result=$?
        if [ "$result" -eq 0 ] && [ "${DOM_HOST_KEEP:-0}" = 0 ]; then
            # Removed by the name mktemp gave it, never by the variable alone.
            case "$work" in
            */os64-dom-host.??????) rm -rf -- "$work" ;;
            esac
        else
            echo "DOM host artifacts: $work (swept once stale: tools/host_tmp_sweep.sh)" >&2
        fi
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
. tools/dom_host_sources.sh
for name in "${dom_host_libdom[@]}"; do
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
# A runtime torn down with engine blocks still counted given out stops the
# suite (libjs patch 0068's report, runtime.c teardown_checked).
flags+=(-DOS64_JS_TEARDOWN_CHECK)
# DOM_GC_STRESS=1: a whole engine collection at each of libdom's safe points
# (report.c d_safe_point), so every mark is checked by the engine's
# assertions many times over.
if [ "${DOM_GC_STRESS:-0}" = 1 ]; then flags+=(-DOS64_DOM_GC_STRESS); fi
# The engine under the sanitizers, for the second profile; quickjs.c is the
# largest unit, so it is compiled first. It is the strict engine: a native
# returning JS_EXCEPTION with nothing pending stops the probe and names the
# native (libjs port/strict_native.h, patch 0065).
engine_flags=("${flags[@]}" -DOS64_JS_STRICT_NATIVE -U__linux__ -Iuserland/libjs/port/compat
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
for source in "${host_suffix_sources[@]}" "${dom_host_support[@]}" tools/test_dom_host.c; do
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
# a header by a quoted path (a private header is one quote away). The one
# quoted name it may include is the inert table's rows, generated beside it;
# gen_inert.py --check holds those rows, libdom's table and its names to the
# same inert_rows.txt.
if grep -n '^[[:space:]]*#[[:space:]]*include[[:space:]]*"' tools/test_dom_frames_door.c |
    grep -v '#include "test_dom_frames_door_inert.inc"$'; then
    echo "test_dom_frames_door.c: a quoted #include (above); the door's case takes public headers alone" >&2
    exit 1
fi
python3 tools/gen_inert.py --check || exit 1
compile cc -O2 -g -std=gnu11 -Wall -Wextra -Werror -ffreestanding -fno-builtin -fno-stack-protector \
    -Iuserland/libdom/include -Iuserland/libhtml/include -Iuserland/libpage/include -Iuserland/libway/include \
    -Iuserland/libjs/include -Iuserland/libos64/include -Iuserland/libcanvas/include \
    -Iuserland/libdraw2d/include -Iabi/include -fsanitize=address,undefined \
    -fno-sanitize-recover=all -c tools/test_dom_frames_door.c -o "$work/frames-door.o"
objects+=("$work/frames-door.o")
# Source-local interception counts binding allocations without attributing
# engine or tree allocations to the binding's own failure sweep. The private
# allocator name is distinct because these DSOs share one host executable.
for name in "${dom_host_libdom[@]}"; do
    object="$work/dom-$name.o"
    compile cc "${flags[@]}" -Dd_alloc=dom_host_private_alloc -Dos64_malloc=dom_host_malloc -Dos64_calloc=dom_host_calloc \
        -Dgarb_parse_values_limited=dom_host_parse_values_limited \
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
compile cc -fsanitize=address,undefined -pthread -Wl,-z,noexecstack -Wl,--wrap=d_location_exotic_install -Wl,--wrap=d_window_named_prototype -Wl,--wrap=os64_html_iframe_birth_owed userland/obj/js/core.o \
    "${maths[@]}" "${objects[@]}" "$work/profile-target.o" -o "$work/target-core-probe"
compile cc -fsanitize=address,undefined -pthread -Wl,-z,noexecstack -Wl,--wrap=d_location_exotic_install -Wl,--wrap=d_window_named_prototype -Wl,--wrap=os64_html_iframe_birth_owed "${engine[@]}" \
    "${maths[@]}" "${objects[@]}" "$work/profile-sanitized.o" -o "$work/sanitized-core-probe"
compiled
if [ "${DOM_HOST_BUILD_ONLY:-0}" = 1 ]; then exit 0; fi
for probe in target-core-probe sanitized-core-probe; do
    echo "DOM profile: $probe"
    "$work/$probe" "$@"
done
