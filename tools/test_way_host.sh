#!/bin/bash
# libway's pure half on the host, under the sanitizers: real pages through
# libhtml and libpage, then every judgement a face acts on
# (docs/completed/06-navigator.md). The I/O half needs a network; the guest
# proves it.
set -eu
cd "$(git rev-parse --show-toplevel)"

work=$(mktemp -d)
cleanup() {
    status=$?
    if [ "$status" -eq 0 ]; then rm -rf "$work"; else echo "libway test artifacts: $work" >&2; fi
}
trap cleanup EXIT

. tools/host_build.sh
host_suffix_table "$work"

# The jar's public-suffix cases (test_way_jar.inc's cookie_suffixes) take
# their rules from the pinned list rather than naming them here, where a
# name could go stale: one plain rule of the PRIVATE section under which a
# label more is not itself a suffix, and one wildcard rule with an
# exception beneath it.
python3 -I - userland/libway/psl/public_suffix_list.dat "$work/jar_suffixes.inc" <<'PY'
import re
import sys

list_path, out_path = sys.argv[1:]
rules, private, section = [], [], None
for line in open(list_path, encoding='utf-8'):
    line = line.strip()
    m = re.fullmatch(r'// ===BEGIN (\w+) DOMAINS===', line)
    if m is not None:
        section = m.group(1)
    if not line or line.startswith('//'):
        continue
    rule = line.split()[0]
    rules.append(rule)
    if section == 'PRIVATE':
        private.append(rule)
names = set(rules)
chosen = next(r for r in private
              if r.isascii() and r[0] not in '*!' and r.count('.') >= 1
              and f'*.{r}' not in names and not any(n.endswith('.' + r) for n in names))
wild, exception = next((r[2:], e[1:]) for r in rules if r.startswith('*.') and r.isascii()
                       for e in rules if e.startswith('!') and e.isascii() and e.endswith('.' + r[2:])
                       and e[1:].count('.') == r.count('.'))
with open(out_path, 'w', encoding='ascii') as out:
    out.write(f'#define JAR_PRIVATE_SUFFIX "{chosen}"\n')
    out.write(f'#define JAR_WILDCARD_BASE "{wild}"\n')
    out.write(f'#define JAR_EXCEPTION "{exception}"\n')
PY

cc -std=c11 -g -O1 -Wall -Wextra -Werror -fsanitize=address,undefined \
   -fno-sanitize-recover=all \
   -I userland/libway/include -I userland/libway -I userland/libfetch/include \
   -I userland/libgzip/include -I userland/libtls/include \
   -I userland/libhtml/include -I userland/libos64/include -I userland \
   -I userland/libpage/include -I userland/libpage/upstream/ryu -I abi/include -I "$work" \
   tools/test_way_host.c userland/libway/session.c userland/libway/jar.c userland/libway/cache.c \
   userland/libway/origin.c "${host_suffix_sources[@]}" \
   userland/libpage/core.c userland/libpage/state.c userland/libpage/resolve.c userland/libpage/value.c \
   userland/libpage/number.c userland/libpage/range.c userland/libpage/upstream/ryu/ryu/d2s.c \
   userland/libpage/submit.c userland/libpage/encode.c userland/libpage/refresh.c \
   userland/libpage/activate.c \
   userland/libhtml/core.c userland/libhtml/encoding.c \
   userland/libhtml/tokenizer.c userland/libhtml/tree.c userland/libhtml/dom.c \
   userland/libhtml/fragment.c userland/libhtml/serialize.c userland/libhtml/shadow.c userland/libhtml/range.c \
   userland/libos64/str.c userland/libos64/bidi.c userland/libos64/url.c userland/libos64/fmt.c \
   -o "$work/way_driver"

"$work/way_driver"
