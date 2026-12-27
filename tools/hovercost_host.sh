#!/bin/bash
# /tests/hovercost on the host: this tree's program against libgarb and
# libhtml as they are in TREE, optimized and unsanitized, for times.
#
#   tools/hovercost_host.sh [-t TREE] [-o PROGRAM] [ROUNDS]
#
# TREE is another checkout's top (this one's by default), so one program
# times two versions of the library. -o keeps the built program and does not
# run it: to compare two, build both and run them in turns, pinned to one
# CPU of a quiet machine (`taskset -c 2 PROGRAM 3`).
set -eu
cd "$(git rev-parse --show-toplevel)"
top=$PWD tree=$PWD keep=
while getopts t:o: option; do
    case $option in
    t) tree=$(realpath "$OPTARG") ;;
    o) keep=$(realpath -m "$OPTARG") ;;
    *) exit 2 ;;
    esac
done
shift $((OPTIND - 1))

work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
cd "$tree"
cc -std=c11 -O2 -fno-builtin -fno-tree-loop-distribute-patterns \
   -I userland/libgarb/include -I userland/libgarb -I userland/libhtml/include \
   -I userland/libos64/include -I userland -I abi/include \
   "$top/userland/tests/hovercost/hovercost.c" "$top/tools/hovercost_host.c" \
   userland/libgarb/{tokenize,parse,decode,dump,select,values,props,media,cascade,timing,write}.c \
   userland/libhtml/{core,encoding,tokenizer,tree,dom,fragment,serialize,shadow,range}.c \
   userland/libos64/{str,fmt,arena}.c -lm -o "$work/hovercost"
if [ -n "$keep" ]; then mv "$work/hovercost" "$keep"; else "$work/hovercost" "$@"; fi
