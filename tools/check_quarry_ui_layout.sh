#!/usr/bin/env bash
# Compare the debug builds that will supply the packaged client and library.
# Quarry allocates these objects and libos64 accesses their fields directly.
# Successful linking alone cannot catch a struct layout mismatch.
set -euo pipefail
if [[ $# != 2 ]]; then
    echo "usage: $0 path/to/unstripped/quarry path/to/unstripped/libos64.so" >&2
    exit 2
fi
export LC_ALL=C
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
for type in file_dialog textfield browser dispatcher textview dataview listbox widget; do
    echo "ptype /o os64_ui_${type}_t"
done > "$tmp/types"
echo 'ptype /o os64_ui_t' >> "$tmp/types"

# A command file aborts on a missing type, including stripped input.
quarry_layout() {
    gdb -nx -batch -iex 'set auto-load off' -x "$tmp/types" --se="$1"
}
quarry_layout "$1" > "$tmp/client"
quarry_layout "$2" > "$tmp/library"
if ! diff -u --label Quarry --label libos64 "$tmp/client" "$tmp/library"; then
    echo "Quarry UI layouts differ. Rebuild with the headers used by the target libos64." >&2
    exit 1
fi
echo 'Quarry UI layout checks passed'
