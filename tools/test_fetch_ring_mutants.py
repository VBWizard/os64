#!/usr/bin/env python3
"""One deliberate break at a time to the fetch pipe's byte ring
(userland/apps/yonder/fetch_ring.c), against tools/test_fetch_ring_host.sh:
a mutant is CAUGHT when the suite fails, MISSED when it passes, which means
a test is missing and gets written. A build failure is neither.

The shape is test_media_cores_mutants.py's: each is applied to the tree's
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
parser.add_argument('--logs', type=pathlib.Path, default=pathlib.Path('/tmp/fetch-ring-mutants'))
parser.add_argument('--only', help='run the mutants whose name contains this')
args = parser.parse_args()
root = pathlib.Path(__file__).resolve().parent.parent
args.logs.mkdir(parents=True, exist_ok=True)

R = 'userland/apps/yonder/fetch_ring.c'
CASES = 'bash tools/test_fetch_ring_host.sh'

mutants = [
    ('ring-free-ignores-the-unread', R, '    size_t free = g->cap - yonder_fetch_ring_unread(g);',
     '    size_t free = g->cap;'),
    ('ring-free-crosses-the-end', R, '    return free < to_end ? free : to_end;', '    (void)to_end;\n    return free;'),
    ('ring-free-from-the-reader', R, '    size_t pos = (size_t)(g->w % g->cap);', '    size_t pos = (size_t)(g->r % g->cap);'),
    ('ring-unread-crosses-the-end', R, '    size_t n = unread < to_end ? unread : to_end;', '    (void)to_end;\n    size_t n = unread;'),
    ('ring-unread-ignores-the-ask', R, '    return n < max ? n : max;', '    (void)max;\n    return n;'),
    ('ring-unread-from-the-writer', R, '    size_t pos = (size_t)(g->r % g->cap);', '    size_t pos = (size_t)(g->w % g->cap);'),
    ('ring-a-put-is-lost', R, '    g->w += n;', '    (void)g;\n    (void)n;'),
    ('ring-a-take-is-lost', R, '    g->r += n;', '    (void)g;\n    (void)n;'),
    ('ring-grow-forgets-the-new-wrap', R, '        if (new_cap - dst < len)\n            len = new_cap - dst;\n', ''),
    ('ring-grow-forgets-the-old-wrap', R, '        size_t len = g->cap - src;', '        size_t len = (size_t)left;'),
    ('ring-grow-keeps-old-places', R, 'dst = (size_t)(i % new_cap);', 'dst = (size_t)(i % g->cap);'),
    ('ring-grow-forgets-the-last-byte', R, '        if (left < len)\n            len = (size_t)left;\n', '        (void)left;\n'),
    # The grow's size (yonder_fetch_ring_grow_size).
    ('ring-grow-ignores-the-length', R,
     '    uint64_t want = length >= 0 && (uint64_t)length >= g->r ? (uint64_t)length - g->r + 1 : 0;',
     '    uint64_t want = 0;\n    (void)length;'),
    ('ring-grow-counts-from-the-writer', R,
     '    uint64_t want = length >= 0 && (uint64_t)length >= g->r ? (uint64_t)length - g->r + 1 : 0;',
     '    uint64_t want = length >= 0 && (uint64_t)length >= g->w ? (uint64_t)length - g->w + 1 : 0;'),
    ('ring-grow-leaves-no-room-for-the-end', R,
     '    uint64_t want = length >= 0 && (uint64_t)length >= g->r ? (uint64_t)length - g->r + 1 : 0;',
     '    uint64_t want = length >= 0 && (uint64_t)length >= g->r ? (uint64_t)length - g->r : 0;'),
    ('ring-grow-no-length-doubles', R, '        want = (uint64_t)g->cap * 4;', '        want = (uint64_t)g->cap * 2;'),
    ('ring-grow-no-length-stays', R, '        want = (uint64_t)g->cap * 4;', '        want = (uint64_t)g->cap + 4096;'),
    ('ring-grow-passes-the-window', R, '    return want > window ? window : (size_t)want;', '    return (size_t)want;'),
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

print(f'\nfetch ring mutants: {len(caught)} caught, {len(missed)} missed, {len(unbuilt)} did not build')
if missed:
    print('missed: ' + ', '.join(missed))
if unbuilt:
    print('did not build: ' + ', '.join(unbuilt))
sys.exit(1 if missed or unbuilt else 0)
