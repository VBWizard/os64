#!/usr/bin/env bash
# libdom on two threads under ThreadSanitizer (tools/test_dom_threads_host.c
# says what each case proves): the library, the engine and everything they
# link built from the DOM host's own lists (tools/dom_host_sources.sh), with
# -fsanitize=thread in place of the DOM host's ASan and UBSan.
#
# DOM_HOST_BUILD_JOBS=N compiles N objects at once (absent, every CPU).
set -euo pipefail
cd "$(git rev-parse --show-toplevel)"
work=$(mktemp -d -t os64-dom-threads.XXXXXX)
cleanup() {
    result=$?
    if [ "$result" -eq 0 ]; then rm -rf "$work"; else echo "DOM threads artifacts: $work" >&2; fi
}
trap cleanup EXIT
build_jobs=${DOM_HOST_BUILD_JOBS:-$(nproc)}
compiling=0
compile() {
    if [ "$compiling" -ge "$build_jobs" ]; then wait -n || true; compiling=$((compiling - 1)); fi
    { "$@" || touch "$work/compile-failed"; } &
    compiling=$((compiling + 1))
}
compiled() {
    wait
    compiling=0
    if [ -e "$work/compile-failed" ]; then echo "DOM threads: a compile failed (above)" >&2; exit 1; fi
}
make -C userland -j8 js-runtime-test > "$work/build.log" 2>&1 || { cat "$work/build.log"; exit 1; }
sanitize=(-fsanitize=thread)
flags=(-O1 -g -std=gnu11 -Wall -Wextra -Werror -ffreestanding -fno-builtin
    -fno-tree-loop-distribute-patterns -fno-stack-protector -DOS64_JS_TARGET
    '-DLIBDOM_AUDIO_JS="userland/libdom/audio_context.js"' '-DLIBDOM_STREAMS_JS="userland/libdom/streams.js"' '-DLIBJS_INTL_DIR="userland/libjs/intl/"'
    -Iuserland/libmath/include -Iuserland/libmedia/include -Iuserland/libjs/port -Iuserland/libjs/include
    -Iuserland/libsvg/include -Iuserland/libpng/include -Iuserland/libcanvas/include -Iuserland/libdraw2d/include -Iuserland/libdom/include -Iuserland/libhtml/include -Iuserland/libxml/include -Iuserland/libpage/include
    -Iuserland/libgarb/include -Iuserland/libway/include -Iuserland/libway -Iuserland/libpage/upstream/ryu -Iuserland/libos64/include -Iabi/include
    -Iuserland/libtls/upstream/inc -isystem userland/obj/js/upstream "${sanitize[@]}"
    '-DGARB_MODERN_PROBE="animation-name"')
engine_flags=("${flags[@]}" -U__linux__ -Iuserland/libjs/port/compat
    '-DCONFIG_VERSION="2026-06-04"' -Wno-unused-parameter -Wno-sign-compare
    -Wno-missing-field-initializers -Wno-implicit-fallthrough)
objects=()
for name in quickjs dtoa libregexp libunicode cutils; do
    object="$work/engine-$name.o"
    compile cc "${engine_flags[@]}" -c "userland/obj/js/upstream/$name.c" -o "$object"
    objects+=("$object")
done
for name in allocator platform format; do
    object="$work/port-$name.o"
    compile cc "${flags[@]}" -c "userland/libjs/port/$name.c" -o "$object"
    objects+=("$object")
done
. tools/host_build.sh
host_suffix_table "$work"
. tools/dom_host_sources.sh
for source in "${host_suffix_sources[@]}" "${dom_host_support[@]}"; do
    object="$work/${source//\//_}.o"
    compile cc "${flags[@]}" -c "$source" -o "$object"
    objects+=("$object")
done
# libdom and libhtml each have a private d_alloc, kept apart in the system
# by being two libraries; linked into one program, libdom's is renamed.
for name in "${dom_host_libdom[@]}"; do
    object="$work/dom-$name.o"
    compile cc "${flags[@]}" -Dd_alloc=dom_threads_private_alloc -c "userland/libdom/$name.c" -o "$object"
    objects+=("$object")
done
. tools/subtle_bearssl.sh
for source in "${SUBTLE_BEARSSL_SOURCES[@]}"; do
    object="$work/bearssl-$(basename "$source" .c).o"
    compile cc -O1 -g -std=gnu11 "${sanitize[@]}" "${SUBTLE_BEARSSL_FLAGS[@]}" -c "$source" -o "$object"
    objects+=("$object")
done
# The driver is a host program: the C library's headers, not freestanding.
compile cc -O1 -g -std=gnu11 -Wall -Wextra -Werror "${sanitize[@]}" -pthread -DOS64_JS_TARGET \
    -Iuserland/libjs/include -Iuserland/libdom/include -Iuserland/libhtml/include -Iuserland/libpage/include \
    -Iuserland/libway/include -Iuserland/libos64/include -Iabi/include \
    -c tools/test_dom_threads_host.c -o "$work/driver.o"
objects+=("$work/driver.o")
mapfile -t maths < <(make -s -C userland math-host-flags | python3 -c '
import shlex,sys
for line in sys.stdin:
    if line.startswith("MATH_OBJS="):
        print("\n".join(shlex.split(line.split("=",1)[1])[0].split()))
')
compiled
cc "${sanitize[@]}" -pthread -Wl,-z,noexecstack "${maths[@]}" "${objects[@]}" -o "$work/dom-threads"
# halt_on_error: a report is a failure, and the run stops at the first.
# Under `setarch -R`, as tools/test_yonder_workers_host.sh runs its own: the
# kernel's address randomisation can place a mapping where ThreadSanitizer
# keeps its shadow, and it refuses to start.
# A case named on the command line runs alone. With none, `made-together`
# runs first in fresh processes, DOM_THREADS_FIRST_RUNS times (absent, 4):
# a static written once is written by the first case in a process, so only
# there are two threads seen making that first write together, and one
# installation is a narrow window. Then every case, in order.
run() {
    TSAN_OPTIONS="halt_on_error=1 second_deadlock_stack=1 ${TSAN_OPTIONS:-}" setarch -R "$work/dom-threads" "$@"
}
if [ $# -gt 0 ]; then
    run "$@"
    exit
fi
for _ in $(seq "${DOM_THREADS_FIRST_RUNS:-4}"); do
    run made-together
done
run
