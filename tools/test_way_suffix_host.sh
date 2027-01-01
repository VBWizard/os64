#!/bin/bash
# libway's public suffixes (way/suffix.h) on the host, under the
# sanitizers: the table generated as the build generates it, every vector
# upstream pins beside the list, then cases of our own (each rule kind, the
# private section, an unlisted ending, IP literals, the dots, the longest
# host the URL type holds) and the table's own order.
# tools/test_way_suffix_host.c says what is proved.
set -eu
cd "$(git rev-parse --show-toplevel)"

work=$(mktemp -d)
cleanup() {
    status=$?
    if [ "$status" -eq 0 ]; then rm -rf "$work"; else echo "suffix test artifacts: $work" >&2; fi
}
trap cleanup EXIT

psl=userland/libway/psl
python3 tools/import_psl.py --check
python3 userland/tools/psl_table.py "$psl/public_suffix_list.dat" "$work/suffix_table.c"

# What the C side cannot read for itself, written as C: the upstream
# vectors, each label in another script turned into its A-label (the
# lookup takes hosts as the URL parser writes them, and the parser takes
# ASCII only; the C side runs each input through the parser for the rest,
# its case folding included); the list's own count of rules of each kind,
# read here apart from the generator; and one plain rule of the PRIVATE
# section, chosen by the list's text rather than named here, under which a
# label more is not itself a suffix.
python3 -I - "$psl/test_psl.txt" "$psl/public_suffix_list.dat" "$work/suffix_cases.inc" <<'PY'
import re
import sys

vectors_path, list_path, out_path = sys.argv[1:]

def a_label(label):
    return label if label.isascii() else 'xn--' + label.encode('punycode').decode('ascii')

def c_string(text):
    if text == 'null':
        return 'NULL'
    text = '.'.join(a_label(label) for label in text[1:-1].split('.'))
    if not all(' ' <= c <= '~' and c not in '"\\' for c in text):
        raise SystemExit(f'vector {text!r} cannot be written as C')
    return f'"{text}"'

vectors = []
pattern = re.compile(r"checkPublicSuffix\((null|'[^']*'), (null|'[^']*')\);")
for line in open(vectors_path, encoding='utf-8'):
    line = line.strip()
    if not line or line.startswith('//'):
        continue
    m = pattern.fullmatch(line)
    if m is None:
        raise SystemExit(f'a vector line this suite cannot read: {line!r}')
    vectors.append((c_string(m.group(1)), c_string(m.group(2))))
if not vectors:
    raise SystemExit('no vectors read')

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
              and f'*.{r}' not in names and f'a.{r}' not in names
              and not any(n.endswith('.' + r) for n in names))

with open(out_path, 'w', encoding='ascii') as out:
    out.write('static const Vector kVectors[] = {\n')
    for host, site in vectors:
        out.write(f'    {{{host}, {site}}},\n')
    out.write('};\n')
    out.write(f'#define LIST_RULES {len(rules)}\n')
    out.write(f'#define LIST_WILDCARDS {sum(r.startswith("*.") for r in rules)}\n')
    out.write(f'#define LIST_EXCEPTIONS {sum(r.startswith("!") for r in rules)}\n')
    out.write(f'#define PRIVATE_SUFFIX "{chosen}"\n')
PY

. tools/host_build.sh
host_flags=(-std=c11 -g -O1 -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all
            -I userland/libway -I userland/libway/include -I userland/libos64/include -I abi/include -I "$work")
host_sources=(tools/test_way_suffix_host.c userland/libway/suffix.c "$work/suffix_table.c"
              userland/libway/origin.c userland/libos64/url.c userland/libos64/str.c userland/libos64/fmt.c)
host_objects "$work"
cc -fsanitize=address,undefined "${host_objs[@]}" -o "$work/suffix_driver"

"$work/suffix_driver"
