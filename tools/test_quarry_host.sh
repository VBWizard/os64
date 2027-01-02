#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
dir=userland/apps/quarry
up=userland/libsqlite3/upstream
set -- -g -O0 -fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer
cc "$@" -DSQLITE_THREADSAFE=0 -DSQLITE_OMIT_WAL -DSQLITE_OMIT_LOAD_EXTENSION \
   -DSQLITE_DQS=0 -DSQLITE_TEMP_STORE=3 -DSQLITE_DEFAULT_FOREIGN_KEYS=1 \
   -c "$up/sqlite3.c" -o "$tmp/engine.o"
cc "$@" -std=c11 -Wall -Wextra -Werror -I"$dir" -I"$up" \
   tools/test_quarry_host.c "$dir/sqlite.c" "$dir/csv.c" "$dir/workspace.c" "$tmp/engine.o" -o "$tmp/test"
(cd "$tmp" && ./test)
cc "$@" -std=c11 -Wall -Wextra -Werror -ffunction-sections -fdata-sections \
   -Wl,--gc-sections -include tools/test_file_dialog_syscalls.h \
   -I"$dir" -I"$up" -Iuserland/libos64/include -Iabi/include \
   tools/test_quarry_editor_host.c "$dir/layout.c" "$dir/startup.c" "$dir/document.c" "$dir/workspace.c" \
   userland/apps/scribe/scribe_buf.c userland/libos64/{args,str}.c "$tmp/engine.o" -o "$tmp/editor"
(cd "$tmp" && ./editor)
