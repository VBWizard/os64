#!/bin/bash
# The verbs that change a finished document (DOM.md, D1), on the host under
# the sanitizers: cases by hand, every allocation failed in turn, pins and
# retirement, and a random walk against a second tree.
set -eu
cd "$(git rev-parse --show-toplevel)"
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
cc -DHTML_RECLAIM_TEST -std=c11 -O2 -g -Wall -Wextra -Werror -fsanitize=address,undefined -pthread \
  -Iuserland/libhtml/include -Iuserland/libos64/include -Iabi/include \
  userland/libhtml/core.c userland/libhtml/encoding.c userland/libhtml/tokenizer.c \
  userland/libhtml/tree.c userland/libhtml/dom.c userland/libhtml/fragment.c userland/libhtml/serialize.c userland/libhtml/shadow.c userland/libhtml/range.c \
  tools/test_html_dom_host.c -o "$work/dom"
"$work/dom" "$@"
# A document of its own, written (test_html_made.inc), an arrival and its
# promote (test_html_arrival.inc), and a reopen (test_html_reopen.inc) run
# beside the default cases, each in a run of its own, so the default count
# says the page's parser is unchanged.
if [ $# -eq 0 ]; then
  "$work/dom" --made
  "$work/dom" --arrival
  "$work/dom" --reopen
fi
