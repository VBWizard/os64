#!/usr/bin/env python3
"""One deliberate break at a time to the release batch (kernel/src/memory/
frame_batch.c: when the broadcast goes, what a batch holds, when it is
released, and the books), against tools/test_frame_batch_host.sh: a mutant
is CAUGHT when the suite fails, MISSED when it passes, which means a test is
missing and gets written. A build failure is neither.

Each mutant is applied to the tree's copy of the file, the suite is run,
and the file is put back from the bytes read before the change, checked
byte for byte, whatever happens. Run it through tools/mutants_parallel.py;
the per-mutant logs are in --logs.
"""
import argparse
import pathlib
import re
import subprocess
import sys

parser = argparse.ArgumentParser()
parser.add_argument('--logs', type=pathlib.Path, default=pathlib.Path('/tmp/frame-batch-mutants'))
parser.add_argument('--only', help='run the mutants whose name contains this')
args = parser.parse_args()
root = pathlib.Path(__file__).resolve().parent.parent
args.logs.mkdir(parents=True, exist_ok=True)

CORE = 'kernel/src/memory/frame_batch.c'
CASES = 'bash tools/test_frame_batch_host.sh 2000'

mutants = [
    # The opening broadcast: every held frame was cleared before it and is
    # released after it.
    ('no-opening-broadcast', '\tuint32_t n = b->n;\n\tbroadcast(b);\n', '\tuint32_t n = b->n;\n'),
    ('release-before-broadcast',
     '\tbroadcast(b);\n\tfor (uint32_t i = 0; i < n; i++)\n\t\tb->ops->free_quiet(b->ops->ctx, b->phys[i]);\n',
     '\tfor (uint32_t i = 0; i < n; i++)\n\t\tb->ops->free_quiet(b->ops->ctx, b->phys[i]);\n\tbroadcast(b);\n'),
    # The closing broadcast: owed after a release, and only then.
    ('no-closing-broadcast', '\tif (b->broadcast_owed)\n\t\tbroadcast(b);\n', ''),
    ('closing-broadcast-always', '\tif (b->broadcast_owed)\n\t\tbroadcast(b);\n', '\tbroadcast(b);\n'),
    ('owed-not-set', '\tb->n = 0;\n\tb->broadcast_owed = true;\n', '\tb->n = 0;\n'),
    ('owed-not-cleared', '\tb->ops->broadcast(b->ops->ctx);\n\tb->broadcast_owed = false;\n', '\tb->ops->broadcast(b->ops->ctx);\n'),
    ('begin-owes', '\tb->n = 0;\n\tb->broadcast_owed = false;\n}', '\tb->n = 0;\n\tb->broadcast_owed = true;\n}'),
    # What a batch holds.
    ('overflow', '\tif (b->n == FRAME_BATCH_MOST)\n\t\trelease(b);\n\tb->phys[b->n++] = phys;',
     '\tif (b->n == FRAME_BATCH_MOST + 1)\n\t\trelease(b);\n\tb->phys[b->n++] = phys;'),
    ('last-partial-lost', '\tif (b->n != 0)\n\t\trelease(b);\n\tif (b->broadcast_owed)', '\tif (b->n == FRAME_BATCH_MOST)\n\t\trelease(b);\n\tif (b->broadcast_owed)'),
    ('n-not-reset', '\t\tb->ops->free_quiet(b->ops->ctx, b->phys[i]);\n\tb->n = 0;\n', '\t\tb->ops->free_quiet(b->ops->ctx, b->phys[i]);\n'),
    ('one-frame-skipped', 'for (uint32_t i = 0; i < n; i++)', 'for (uint32_t i = 1; i < n; i++)'),
    ('make-room-never', 'void frame_batch_make_room(frame_batch_t *b)\n{\n\tif (b->n == FRAME_BATCH_MOST)',
     'void frame_batch_make_room(frame_batch_t *b)\n{\n\tif (false)'),
    ('make-room-early', 'void frame_batch_make_room(frame_batch_t *b)\n{\n\tif (b->n == FRAME_BATCH_MOST)',
     'void frame_batch_make_room(frame_batch_t *b)\n{\n\tif (b->n + 1 == FRAME_BATCH_MOST)'),
    # The books.
    ('broadcasts-uncounted', '\t\tcount(&b->ops->books->broadcasts, &b->ops->books->window_broadcasts, 1);', '\t\t(void)0;'),
    ('window-broadcasts-uncounted', '&b->ops->books->broadcasts, &b->ops->books->window_broadcasts, 1', '&b->ops->books->broadcasts, &b->ops->books->broadcasts, 0'),
    ('frames-uncounted', '\t\tcount(&books->frames, &books->window_frames, n);', '\t\tcount(&books->frames, &books->window_frames, 0);'),
    ('batches-uncounted', '\t\tcount(&books->batches, &books->window_batches, 1);', '\t\t(void)0;'),
    ('most-not-raised', '\t\traise_to(&books->most, n);', '\t\t(void)0;'),
    ('window-most-not-raised', '\t\traise_to(&books->window_most, n);', '\t\t(void)0;'),
    ('raise-lowers', '\twhile (value > now)\n', '\twhile (value != now)\n'),
    ('count-window-only', '\t__atomic_add_fetch(total, by, __ATOMIC_RELAXED);\n', '\t(void)total;\n'),
    ('read-window-kept', 'out->window_frames = __atomic_exchange_n(&books->window_frames, 0, __ATOMIC_RELAXED);',
     'out->window_frames = __atomic_load_n(&books->window_frames, __ATOMIC_RELAXED);'),
    ('read-most-from-window', 'out->most = __atomic_load_n(&books->most,', 'out->most = __atomic_load_n(&books->window_most,'),
]

caught, missed, unbuilt = [], [], []
for name, old, new in mutants:
    if args.only and args.only not in name:
        continue
    path = root / CORE
    original = path.read_bytes()
    text = original.decode()
    if text.count(old) != 1:
        print(f'{name}: the text to break is not found once in {CORE}', file=sys.stderr)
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
            print(f'{name}: {CORE} WAS NOT RESTORED', file=sys.stderr)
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

print(f'\nframe_batch mutants: {len(caught)} caught, {len(missed)} missed, {len(unbuilt)} did not build')
if missed:
    print('missed: ' + ', '.join(missed))
if unbuilt:
    print('did not build: ' + ', '.join(unbuilt))
sys.exit(1 if missed or unbuilt else 0)
