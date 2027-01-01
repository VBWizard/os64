#!/bin/bash
# libgarb's parser on the host, under the sanitizers (GARB.md § Slices, G1):
# the cascade's updates, by hand and against a fresh cascade on a seeded
# random walk (`--oracle [seed steps]`, test_garb_oracle.inc), then
# css-parsing-tests through the driver, then every allocation failed in turn
# over a real 2026 sheet and through every entry point, then a million
# nested ( on a small stack, numbers past int64_t's reach, and what a parse
# and a cascade cost (GARB.md § The cost): a 4 MiB sheet whole and cascaded
# whole, one at the cap kept, a 1 MiB sheet cascaded 16 times and left as
# it was, a cascade's sheets held to one read budget, a cascade's parse
# scratch started once however many rules it reads, and @keyframes at
# scale held to a sort's cost; then the Modern Web arc's mark,
# on the names GARB_MODERN_PROBE marks for the purpose, `:defined` with
# the switch on and off, the CSS writers (test_garb_writers.inc;
# test_garb_suite.py runs them over the suite's inputs and the corpus), and
# the value writer's walk (test_garb_val_write.inc): every longhand value a
# style split writes reads back as the same value.
set -eu
cd "$(git rev-parse --show-toplevel)"

work=$(mktemp -d)
cleanup() {
    status=$?
    if [ "$status" -eq 0 ]; then rm -rf "$work"; else echo "libgarb test artifacts: $work" >&2; fi
}
trap cleanup EXIT

# libos64's str.c defines memset itself, as the freestanding build needs:
# without -fno-builtin and -fno-tree-loop-distribute-patterns an optimizing
# host compiler may turn os64_memset's loop into a call to memset — that
# memset — and recurse until the stack or the machine runs out.
# float-cast-overflow is not in GCC's `undefined`: a double cast to an
# integer it does not fit is the undefined behaviour a number parser invites.
. tools/host_build.sh
# trace-pc is the long run's measure of work (test_garb_updates.inc).
host_flags=(-std=c11 -g -O1 -Wall -Wextra -Werror -fsanitize=address,undefined,float-cast-overflow
   -fsanitize-coverage=trace-pc
   -fno-sanitize-recover=all -fno-builtin -fno-tree-loop-distribute-patterns -DGARB_MEDIA_COUNT
   -I userland/libgarb/include -I userland/libgarb -I userland/libhtml/include
   -I userland/libos64/include -I userland -I abi/include
   '-DGARB_MODERN_PROBE="animation-name","grid-gap","-webkit-transform","font-weight","text-decoration-line","list-style-image","flex-shrink","flex-wrap","justify-items","overflow-y","grid-row-end","margin-left","border-bottom-left-radius","border-top-color","background-clip","background-size"')
host_sources=(tools/test_garb_host.c
   userland/libgarb/tokenize.c userland/libgarb/parse.c userland/libgarb/decode.c
   userland/libgarb/dump.c userland/libgarb/select.c
   userland/libgarb/values.c userland/libgarb/props.c
   userland/libgarb/media.c userland/libgarb/cascade.c userland/libgarb/timing.c userland/libgarb/write.c
   userland/libhtml/core.c userland/libhtml/encoding.c
   userland/libhtml/tokenizer.c userland/libhtml/tree.c userland/libhtml/dom.c
   userland/libhtml/fragment.c userland/libhtml/serialize.c userland/libhtml/shadow.c userland/libhtml/range.c
   userland/libos64/str.c userland/libos64/fmt.c userland/libos64/arena.c)
host_objects "$work"
cc -fsanitize=address,undefined,float-cast-overflow "${host_objs[@]}" -lm -o "$work/garb_driver"

if [ -n "${GARB_DRIVER:-}" ]; then cp "$work/garb_driver" "$GARB_DRIVER"; fi
if [ "$#" -gt 0 ]; then "$work/garb_driver" "$@"; exit; fi
"$work/garb_driver" --updates
"$work/garb_driver" --oracle
"$work/garb_driver" --shadow
python3 tools/test_garb_suite.py "$work/garb_driver"
"$work/garb_driver" --media-depth
"$work/garb_driver" --sweep tools/garb_corpus/sweep.css
"$work/garb_driver" --deep
"$work/garb_driver" --numbers
"$work/garb_driver" --timing
"$work/garb_driver" --supports
"$work/garb_driver" --cost 4194304
"$work/garb_driver" --full
"$work/garb_driver" --cascades 16
"$work/garb_driver" --read-budget
"$work/garb_driver" --scratch
"$work/garb_driver" --keyframes-scale
"$work/garb_driver" --faces-cap
"$work/garb_driver" --modern
"$work/garb_driver" --defined
"$work/garb_driver" --placeholder
"$work/garb_driver" --writers
"$work/garb_driver" --val-write
