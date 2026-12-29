#!/bin/bash
set -eu
cd "$(git rev-parse --show-toplevel)"
js_runtime_work=$(mktemp -d)
js_runtime_cleanup() {
    result=$?
    if [ "$result" -ne 0 ] || [ "${JS_RUNTIME_KEEP:-0}" = 1 ]; then
        printf 'Runtime test artifacts: %s\n' "$js_runtime_work"
    else
        rm -rf "$js_runtime_work"
    fi
}
trap js_runtime_cleanup EXIT
make -C userland -j8 js-runtime-test > "$js_runtime_work/build.log" 2>&1 || { cat "$js_runtime_work/build.log"; exit 1; }
flags=(-O2 -g -std=gnu11 -Wall -Wextra -Werror -ffreestanding -fno-builtin
    -fno-tree-loop-distribute-patterns -fno-stack-protector -DOS64_JS_TARGET
    -I userland/libmath/include -I userland/libjs/port -I userland/libjs/include
    -I userland/libos64/include -I abi/include -isystem userland/obj/js/upstream
    -fsanitize=address,undefined -fno-sanitize-recover=all -DLIBJS_INTL_DIR='"userland/libjs/intl/"')
# A runtime torn down with engine blocks still counted given out stops the
# suite (libjs patch 0068's report, runtime.c teardown_checked).
flags+=(-DOS64_JS_TEARDOWN_CHECK)
for source in userland/libjs/runtime/runtime.c userland/libjs/runtime/ledger.c userland/libjs/runtime/owner_incarnation.c userland/libjs/runtime/owner_tickets.c userland/libjs/intl/intl.c userland/libos64/str.c userland/libos64/fmt.c \
    tools/test_js_port_calendar.c tools/test_js_runtime_host.c; do
    observe_call=()
    if [ "$source" = userland/libjs/runtime/runtime.c ]; then
        observe_call=(-DJS_Call=js_realm_observed_call -Djs_owner_incarnation_next=js_owner_observed_incarnation_next -Djs_owner_loan_begin=js_owner_observed_loan_begin -Djs_owner_callback_serial_next=js_owner_observed_callback_serial_next -Dos64_malloc=js_owner_observed_malloc -Dos64_free=js_owner_observed_free -DJS_FreeContext=js_owner_observed_context_free)
    fi
    cc "${flags[@]}" "${observe_call[@]}" -c "$source" -o "$js_runtime_work/$(basename "$source" .c).o"
done
objcopy --localize-symbol=memcpy --localize-symbol=memmove --localize-symbol=memset \
    --localize-symbol=memcmp "$js_runtime_work/str.o" "$js_runtime_work/str-local.o"
# Execute the actual target engine, adapters, compiler helpers and M1 maths.
# Only heap and syscall behavior are host fixtures; this does not prove a guest.
mapfile -t maths < <(make -s -C userland math-host-flags | python3 -c '
import shlex, sys
for line in sys.stdin:
    if line.startswith("MATH_OBJS="):
        print("\n".join(shlex.split(line.split("=", 1)[1])[0].split()))
')
cc -fsanitize=address,undefined -pthread -Wl,-z,noexecstack userland/obj/js/core.o \
    "${maths[@]}" "$js_runtime_work/runtime.o" "$js_runtime_work/ledger.o" "$js_runtime_work/owner_incarnation.o" "$js_runtime_work/owner_tickets.o" "$js_runtime_work/intl.o" "$js_runtime_work/str-local.o" \
    "$js_runtime_work/fmt.o" "$js_runtime_work/test_js_port_calendar.o" \
    "$js_runtime_work/test_js_runtime_host.o" -o "$js_runtime_work/probe"
if [ "${JS_RUNTIME_REALMS_ONLY:-0}" = 1 ]; then
    "$js_runtime_work/probe" --realms-only
    exit
fi
# Also instrument the engine: ASan bypasses its small-object arenas, giving
# the constructor sweep independent coverage of individual allocations.
engine_flags=("${flags[@]}" -U__linux__ -I userland/libjs/port/compat
    '-DCONFIG_VERSION="2026-06-04"' -Wno-unused-parameter -Wno-sign-compare
    -Wno-missing-field-initializers -Wno-implicit-fallthrough)
for name in quickjs dtoa libregexp libunicode cutils; do
    cc "${engine_flags[@]}" -fno-sanitize=undefined \
        -c "userland/obj/js/upstream/$name.c" -o "$js_runtime_work/$name.o"
done
for name in allocator platform format; do
    cc "${flags[@]}" -c "userland/libjs/port/$name.c" -o "$js_runtime_work/$name.o"
done
cc -fsanitize=address,undefined -pthread -Wl,-z,noexecstack \
    "$js_runtime_work/quickjs.o" "$js_runtime_work/dtoa.o" "$js_runtime_work/libregexp.o" \
    "$js_runtime_work/libunicode.o" "$js_runtime_work/cutils.o" \
    "$js_runtime_work/allocator.o" "$js_runtime_work/platform.o" "$js_runtime_work/format.o" \
    "${maths[@]}" "$js_runtime_work/runtime.o" "$js_runtime_work/ledger.o" "$js_runtime_work/owner_incarnation.o" "$js_runtime_work/owner_tickets.o" "$js_runtime_work/intl.o" "$js_runtime_work/str-local.o" \
    "$js_runtime_work/fmt.o" "$js_runtime_work/test_js_port_calendar.o" \
    "$js_runtime_work/test_js_runtime_host.o" -o "$js_runtime_work/sanitized-probe"
if [ "${JS_RUNTIME_FOCUSED_SELECTOR:-}" = --host-promise-capabilities ] ||
   [ "${JS_RUNTIME_FOCUSED_SELECTOR:-}" = --host-implementation ] ||
   [ "${JS_RUNTIME_FOCUSED_SELECTOR:-}" = --neutral-native-jobs ]; then
    for probe in probe sanitized-probe; do
        "$js_runtime_work/$probe" "$JS_RUNTIME_FOCUSED_SELECTOR"
    done
    exit
fi
if [ "${JS_RUNTIME_FOCUSED_SELECTOR:-}" != "" ]; then
    case "$JS_RUNTIME_FOCUSED_SELECTOR" in
        --browser-jobs|--owner-callbacks|--owner-invocations|--owner-settings|--owner-providers|--owner-tasks|--owner-rejections|--owner-setup|--owner-failures|--owner-scopes|--owner-realms|--owner-admission|--owner-runtime|--retention|--failed-code-only|--failure-records|--recovery-barrier|--child-recovery|--execution-scopes-only|--native-call-contexts|--settings-scopes|--settings-bridge|--callback-settings|--job-payloads|--current-settings|--promise-settings|--active-script|--finalization-tasks|--finalization-settings|--import-settings|--neutral-promise-settings|--global-receiver|--global-this|--realms-only|--quiescence|--console|--join|--overflow|--string-results) ;;

        *) printf 'Unsupported focused runtime selector\n' >&2; exit 2 ;;
    esac
    for probe in probe sanitized-probe; do
        "$js_runtime_work/$probe" "$JS_RUNTIME_FOCUSED_SELECTOR"
    done
    exit
fi
for probe in probe sanitized-probe; do
    "$js_runtime_work/$probe"
    # This arena-allocation index is a separate regression for the actual
    # target core; the sanitized sweep measures its own larger inventory.
    if [ "$probe" = probe ]; then "$js_runtime_work/$probe" --raw-construction; fi
    # Patches 0010 and 0011a's compile sweeps, on both allocation
    # granularities: the target core's arenas and the instrumented
    # engine's single allocations, which reach the parser's own paths.
    "$js_runtime_work/$probe" --compile-failure
    for mode in --leak --active-destroy --reclaim-raw-leak --reclaim-active-destroy --reclaim-fatal; do
        set +e
        "$js_runtime_work/$probe" "$mode" > "$js_runtime_work/fatal.out" 2> "$js_runtime_work/fatal.err"
        result=$?
        set -e
        test "$result" -eq 99 || { cat "$js_runtime_work/fatal.err"; exit 1; }
        grep -q 'libjs: engine invariant failure:' "$js_runtime_work/fatal.err"
        grep -q 'target exit badge: 4a534641' "$js_runtime_work/fatal.err"
    done
done
printf 'Runtime invariant paths: PASS (host hook verified full os64 badge)\n'
