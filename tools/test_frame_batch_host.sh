#!/bin/bash
# Release a region's frames a batch at a time on the host, under ASan and
# UBSan.
#
# The core is kernel/src/memory/frame_batch.c (frame_batch.h);
# tools/test_frame_batch_host.c runs it beside a model of the CPUs'
# translations of the task's entries and of the HHDM.
#
# It also holds that free_memory_quiet, a free that leaves the broadcast to
# its caller, is called from the batch's kernel verbs and nowhere else:
# every other caller would owe a broadcast nobody checks it sends.
#
#   tools/test_frame_batch_host.sh [random regions, default 5000]

set -eu
cd "$(git rev-parse --show-toplevel)"

work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

cc -std=c11 -g -O1 -Wall -Wextra -Werror -fsanitize=address,undefined \
   -fno-sanitize-recover=undefined \
   -I kernel/include \
   kernel/src/memory/frame_batch.c tools/test_frame_batch_host.c -o "$work/test_frame_batch"

"$work/test_frame_batch" "${1:-5000}"

# The definition, the declaration and the batch's verb; anything else fails,
# a second caller inside allocator.c included.
callers=$(grep -rn --include='*.c' --include='*.h' --include='*.S' 'free_memory_quiet' kernel |
          grep -v -e '^kernel/src/memory/allocator\.c:[0-9]*:void free_memory_quiet(uint64_t address)$' \
                  -e '^kernel/include/memory/allocator\.h:' \
                  -e '^kernel/src/memory/frame_batch_kernel\.c:' || true)
if [ -n "$callers" ]; then
    echo "frame_batch: free_memory_quiet is called outside the batch's verbs:"
    echo "$callers"
    exit 1
fi
echo "frame_batch: free_memory_quiet has no caller outside frame_batch_kernel.c"
