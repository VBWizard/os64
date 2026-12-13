#!/usr/bin/env bash
# THE FRONT DOOR'S EXPORTS (dom/frames.h): every function the header declares
# is in the built libdom.so's dynamic symbol table, and none of the hidden
# names it wraps is. libdom is built -fvisibility=hidden, so a declaration
# that slipped outside the header's visibility push, or a hidden call made
# public by mistake, shows here and nowhere else. libdom.so is a cross-build
# product, so this runs after the userland build: a missing library fails,
# it never passes.
set -euo pipefail
cd "$(git rev-parse --show-toplevel)"
lib=userland/bin/libdom.so
header=userland/libdom/include/dom/frames.h
if [ ! -f "$lib" ]; then
    echo "test_dom_frames_exports: $lib is missing; build userland first" >&2
    exit 1
fi
exports=$(nm -D --defined-only "$lib" | awk 'NF == 3 && $2 ~ /^[TtWi]$/ {print $3}' | sort -u)
# The header's function declarations, comments stripped first so a name a
# comment mentions is not taken for one.
declared=$(python3 -I -c '
import re, sys
text = re.sub(r"/\*.*?\*/", " ", open(sys.argv[1]).read(), flags=re.S)
names = sorted(set(re.findall(r"\b(os64_dom_\w+)\s*\(", text)))
print("\n".join(names))
' "$header")
if [ -z "$declared" ]; then
    echo "test_dom_frames_exports: no function found in $header" >&2
    exit 1
fi
status=0
count=0
for name in $declared; do
    count=$((count + 1))
    if ! grep -qx "$name" <<< "$exports"; then
        echo "test_dom_frames_exports: $name is declared in $header but not exported by $lib" >&2
        status=1
    fi
done
hidden=$(grep -E '^(d_browsing_context_|d_create_in_realm_with_origin$|d_create_child_with_origin$|d_cluster_opaque_origin$|d_next_opaque_origin$|d_window_|d_context_|d_frame_|d_navigation_)' <<< "$exports" || true)
if [ -n "$hidden" ]; then
    echo "test_dom_frames_exports: hidden names exported by $lib:" >&2
    echo "$hidden" >&2
    status=1
fi
[ "$status" = 0 ] && echo "test_dom_frames_exports: $count names of $header exported; no hidden name is"
exit "$status"
