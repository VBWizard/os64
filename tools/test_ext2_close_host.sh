#!/usr/bin/env bash
# Run the last-close/namespace ordering on a private ext2 image.
set -euo pipefail
cd "$(dirname "$0")/.."
scratch=$(mktemp -d)
trap 'rm -rf "$scratch"' EXIT
cat > "$scratch/spinlock.h" <<'HEADER'
#ifndef SPINLOCK_H
#define SPINLOCK_H
#include <stdint.h>
typedef uint32_t spinlock_t;
uint64_t spinlock_acquire_irqsave(spinlock_t *lock);
void spinlock_release_irqrestore(spinlock_t *lock, uint64_t flags);
#endif
HEADER
cat > "$scratch/kernel.h" <<'HEADER'
#include <stdint.h>
#include <stdio.h>
extern volatile uint64_t kSystemCurrentTime, kTicksSinceStart;
HEADER
truncate -s 8M "$scratch/disk"
mke2fs -q -t ext2 -b 1024 -F "$scratch/disk"
cc -std=c11 -g -O1 -Wall -Wextra -Werror -fno-builtin -fsanitize=address,undefined \
    -I "$scratch" -I kernel/src/driver/filesystem/ext2 \
    -I kernel/include -I kernel/include/memory -I kernel/include/strings \
    -I kernel/include/driver/filesystem/vfs -I kernel/include/driver/filesystem/ext2 \
    -I abi/include tools/test_ext2_close_host.c kernel/src/storage_alerts.c kernel/src/driver/filesystem/ext2/{ext2,ext2_write}.c \
    -o "$scratch/test"
"$scratch/test" "$scratch/disk"
e2fsck -fn "$scratch/disk"
