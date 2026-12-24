#!/usr/bin/env bash
# Build the standalone /tests/slowcpu control with Yonder's support library.
set -eu
cd "$(git rev-parse --show-toplevel)"
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
u="$PWD/userland"
make -C userland "$u/obj/start/launch.S.o" "$u/bin/libos64.so"
x86_64-elf-gcc -m64 -ffreestanding -fno-pic -fno-pie -mno-red-zone -msse2 \
    -fno-stack-protector -fcf-protection=none -fstack-clash-protection \
    -nostdlib -nostartfiles -nodefaultlibs -masm=intel -Wall -Wextra -Werror -O2 \
    -Iabi/include -Iuserland/libos64/include -Iuserland/apps/yonder \
    -c tools/slow_observer/cpu-probe.c -o "$work/slowcpu.o"
mkdir -p "$u/bin/tests"
x86_64-elf-ld -nostdlib --no-as-needed --hash-style=sysv -rpath-link "$u/bin" \
    -T "$u/link/app.ld" -z max-page-size=0x1000 -z noexecstack -z separate-code \
    -o "$u/bin/tests/slowcpu" "$work/slowcpu.o" "$u/obj/start/launch.S.o" "$u/bin/libos64.so"
