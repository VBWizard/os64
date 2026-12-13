#!/usr/bin/env python3
"""One deliberate break at a time to os64_slurp (userland/libos64/slurp.c),
against tools/test_slurp_host.sh: a mutant is CAUGHT when the suite fails,
MISSED when it passes, which means a test is missing and gets written. A
build failure is neither.

The shape is test_fetch_ring_mutants.py's: each is applied to the tree's
copy of the file, the suite is run, and the file is put back from the bytes
read before the change, checked byte for byte, whatever happens. Run it
through tools/mutants_parallel.py, never beside another harness editing the
same tree; the per-mutant logs are in --logs.
"""
import argparse
import pathlib
import re
import subprocess
import sys

parser = argparse.ArgumentParser()
parser.add_argument('--logs', type=pathlib.Path, default=pathlib.Path('/tmp/slurp-mutants'))
parser.add_argument('--only', help='run the mutants whose name contains this')
args = parser.parse_args()
root = pathlib.Path(__file__).resolve().parent.parent
args.logs.mkdir(parents=True, exist_ok=True)

S = 'userland/libos64/slurp.c'
CASES = 'bash tools/test_slurp_host.sh'

mutants = [
    ('slurp-buffer-is-the-cap', S, '        if ((uint64_t)size < cap)\n            room = (size_t)size;\n', ''),
    ('slurp-reads-from-the-end', S, '        if (os64_seek(h, 0, OS64_SEEK_SET) != 0) {', '        if (false) {'),
    ('slurp-a-failed-seek-back-reads-on', S,
     '        if (os64_seek(h, 0, OS64_SEEK_SET) != 0) {\n            os64_close(h);\n            return OS64_SLURP_IO_ERROR;\n        }',
     '        (void)os64_seek(h, 0, OS64_SEEK_SET);'),
    ('slurp-a-grown-file-is-too-big', S, '            if (room >= cap) {', '            if (true) {'),
    ('slurp-grows-past-the-cap', S, '            size_t grown = room > cap / 2 ? cap : room * 2;', '            size_t grown = room * 2 + 1;'),
    ('slurp-the-floor-passes-the-cap', S, '                grown = cap < 4096 ? cap : 4096;', '                grown = 4096;'),
    ('slurp-the-probe-is-lost', S, '            buf[len++] = probe;\n', ''),
    ('slurp-a-failed-grow-leaks', S, '            if (bigger == NULL) {\n                status = OS64_SLURP_NO_MEMORY;\n                break;',
     '            if (bigger == NULL) {\n                buf = NULL;\n                status = OS64_SLURP_NO_MEMORY;\n                break;'),
    ('slurp-a-failed-probe-is-the-end', S, '            if (pr == 0)\n                break;', '            if (pr <= 0)\n                break;'),
    ('slurp-no-room-for-the-terminator', S, 'os64_malloc_from(room + 1, caller)', 'os64_malloc_from(room ? room : 1, caller)'),
]

caught, missed, unbuilt = [], [], []
for name, target, old, new in mutants:
    if args.only and args.only not in name:
        continue
    path = root / target
    original = path.read_bytes()
    text = original.decode()
    if text.count(old) != 1:
        print(f'{name}: the text to break is not found once in {target}', file=sys.stderr)
        unbuilt.append(name)
        continue
    log = args.logs / f'{name}.log'
    try:
        path.write_text(text.replace(old, new))
        with log.open('w') as out:
            try:
                result = subprocess.run(['bash', '-c', CASES], cwd=root, stdout=out, stderr=out, timeout=120)
                code = result.returncode
            except subprocess.TimeoutExpired:
                code = 'timeout'
    finally:
        path.write_bytes(original)
        if path.read_bytes() != original:
            print(f'{name}: {target} WAS NOT RESTORED', file=sys.stderr)
            sys.exit(2)
    body = log.read_text(errors='replace')
    # A compiler's error, not a sanitizer's "runtime error:", which is a catch.
    built = re.search(r'\.(c|h):\d+:\d+: error:', body) is None and 'undefined reference' not in body
    if not built:
        unbuilt.append(name)
        verdict = 'did not build'
    elif code != 0:
        caught.append(name)
        verdict = 'caught'
    else:
        missed.append(name)
        verdict = 'MISSED'
    print(f'{name}: {verdict}', flush=True)

print(f'\nslurp mutants: {len(caught)} caught, {len(missed)} missed, {len(unbuilt)} did not build')
if missed:
    print('missed: ' + ', '.join(missed))
if unbuilt:
    print('did not build: ' + ', '.join(unbuilt))
sys.exit(1 if missed or unbuilt else 0)
