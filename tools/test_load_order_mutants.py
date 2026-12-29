#!/usr/bin/env python3
"""One deliberate break at a time to yonder's load order
(userland/apps/yonder/load_order.c: what a document does next between its
parse's end and its `load`), against tools/test_load_order_host.sh: a mutant
is CAUGHT when the suite fails, MISSED when it passes, which means a test is
missing and gets written. A build failure is neither.

The shape is test_task_order_mutants.py's: each mutant is applied to the
tree's copy of the file, the suite is run, and the file is put back from the
bytes read before the change, checked byte for byte, whatever happens. Run
it from a clean tree, and never beside another harness that edits the same
tree; the per-mutant logs are in --logs.
"""
import argparse
import pathlib
import re
import subprocess
import sys

parser = argparse.ArgumentParser()
parser.add_argument('--logs', type=pathlib.Path, default=pathlib.Path('/tmp/load-order-mutants'))
parser.add_argument('--only', help='run the mutants whose name contains this')
args = parser.parse_args()
root = pathlib.Path(__file__).resolve().parent.parent
args.logs.mkdir(parents=True, exist_ok=True)

ORDER = 'userland/apps/yonder/load_order.c'
CASES = 'bash tools/test_load_order_host.sh'

QUEUED = """        if (f->first < o->number)
            return LOAD_DOES_TASK;
        o->stage = LOAD_ORDER_INTERACTIVE;"""
INLINE = 'f->deferred == LOAD_SCRIPT_READY_INLINE && f->first < o->number'
ASYNC_NUMBER = 'o->number = f->async == LOAD_SCRIPT_READY ? take() : 0;'
LOAD_NUMBER = 'o->number = f->async_runs != o->async_runs ? take() : 0;'
AGAIN = """        if (f->async != LOAD_SCRIPT_NONE) {
            o->number = 0;"""

mutants = [
    # QUEUED.
    ('a-frame-always-waits', 'o->stage = queued ? LOAD_ORDER_QUEUED : LOAD_ORDER_INTERACTIVE;',
     '(void)queued; o->stage = LOAD_ORDER_QUEUED;'),
    ('nothing-queued-is-waited-for', 'o->stage = queued ? LOAD_ORDER_QUEUED : LOAD_ORDER_INTERACTIVE;',
     '(void)queued; o->stage = LOAD_ORDER_INTERACTIVE;'),
    ('queued-holds-for-any-task', QUEUED, QUEUED.replace('f->first < o->number', 'f->first != UINT64_MAX')),
    # DEFERRED.
    ('a-module-does-not-wait', INLINE, 'false && ' + INLINE),
    ('every-deferred-script-waits', INLINE, 'f->deferred != LOAD_SCRIPT_NONE && f->first < o->number'),
    ('a-module-waits-for-any-task', INLINE, INLINE.replace('f->first < o->number', 'f->first != UINT64_MAX')),
    ('a-script-out-is-passed-by', 'f->deferred == LOAD_SCRIPT_OUT', 'false'),
    # ASYNC.
    ('no-second-number', ASYNC_NUMBER, 'o->number = 0;'),
    ('a-second-number-for-one-out', ASYNC_NUMBER, 'o->number = take();'),
    ('the-first-number-kept', ASYNC_NUMBER, ''),
    ('one-out-does-not-hold-the-load', """        if (f->async != LOAD_SCRIPT_NONE)
            return earlier""", """        if (f->async == LOAD_SCRIPT_READY)
            return earlier"""),
    ('an-async-script-goes-first', 'return earlier ? LOAD_DOES_TASK : f->async', 'return earlier && false ? LOAD_DOES_TASK : f->async'),
    # LOAD.
    ('no-third-number', LOAD_NUMBER, 'o->number = 0;'),
    ('a-third-number-for-every-page', LOAD_NUMBER, 'o->number = take();'),
    ('the-runs-before-are-counted', '    o->async_runs = async_runs;', '    (void)async_runs;'),
    ('the-load-does-not-wait-for-its-number', 'return f->first < o->number ? LOAD_DOES_TASK : LOAD_DOES_LOAD;',
     'return LOAD_DOES_LOAD;'),
    ('a-late-script-does-not-hold-the-load', AGAIN, AGAIN.replace('f->async != LOAD_SCRIPT_NONE', 'false')),
    # peek.
    ('peek-moves-the-order', """    load_order_t copy = *order;
    return load_order_next(&copy, facts, last);""", """    return load_order_next((load_order_t *)order, facts, last);"""),
    ('peek-finds-no-task-for-a-number-to-come', '    return UINT64_MAX;\n}', '    return 0;\n}'),
]

caught, missed, unbuilt = [], [], []
for name, old, new in mutants:
    if args.only and args.only not in name:
        continue
    path = root / ORDER
    original = path.read_bytes()
    text = original.decode()
    if text.count(old) != 1:
        print(f'{name}: the text to break is not found once in {ORDER}', file=sys.stderr)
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
            print(f'{name}: {ORDER} WAS NOT RESTORED', file=sys.stderr)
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

print(f'\nload_order mutants: {len(caught)} caught, {len(missed)} missed, {len(unbuilt)} did not build')
if missed:
    print('missed: ' + ', '.join(missed))
if unbuilt:
    print('did not build: ' + ', '.join(unbuilt))
sys.exit(1 if missed or unbuilt else 0)
