#!/usr/bin/env python3
"""One deliberate break at a time to the record's MSE block (yonder.c's
diag_mse, MSE_TRACKER.csv MS.5 L3): its room of its own, its absence on a
page that never touched MSE, and its lines' sources -- against the scripted
host's mse block cases. A mutant is CAUGHT when they fail, MISSED when they
pass, which means a test is missing and gets written. A build failure is
neither.

The shape is test_yonder_player_full_mutants.py's: each mutant is applied to
the worktree's copy of its file, the cases are run, and the file is put back
from the bytes read before the change, checked byte for byte, whatever
happens. Run it through tools/mutants_parallel.py (with --with kernel), never
beside another harness that edits the same tree; the per-mutant logs are in
--logs.
"""
import argparse
import pathlib
import re
import subprocess
import sys

parser = argparse.ArgumentParser()
parser.add_argument('--logs', type=pathlib.Path, default=pathlib.Path('/tmp/mse-block-mutants'))
parser.add_argument('--only', help='run the mutants whose name contains this')
args = parser.parse_args()
root = pathlib.Path(__file__).resolve().parent.parent
args.logs.mkdir(parents=True, exist_ok=True)

YONDER = 'userland/apps/yonder/yonder.c'
DIAG = 'userland/apps/yonder/diag.c'
CASES = 'bash tools/test_yonder_scripts_host.sh'
TIMEOUT = 2400

# (name, file, old, new). Each breaks one rule.
mutants = [
    ('the-block-shares-the-ordinary-room', DIAG,
     '    fact_set(d, key, value, ROOM_MSE);',
     '    fact_set(d, key, value, ROOM_FACTS);'),
    ('every-page-has-a-block', YONDER,
     '(c.sources == 0 && c.type_asked == 0 && c.type_count == 0))',
     '(false && c.sources == 0))'),
    ('the-refusals-are-not-said', YONDER,
     '"%u with no memory for the bytes", (unsigned)c.quota_full, (unsigned)c.quota_memory);',
     '"%u with no memory for the bytes", 0u, (unsigned)c.quota_memory);'),
    ('the-answer-is-not-said', YONDER,
     'c.types[i].yes ? "yes" : "no"',
     '"no"'),
    ('the-host-totals-are-not-read', YONDER,
     '    yonder_media_fed_totals(&t);',
     '    os64_memset(&t, 0, sizeof(t));'),
]


caught, missed, unbuilt = [], [], []
for name, rel, old, new in mutants:
    if args.only and args.only not in name:
        continue
    path = root / rel
    original = path.read_bytes()
    text = original.decode()
    if text.count(old) != 1:
        print(f'{name}: the text to break is not found once in {rel}', file=sys.stderr)
        unbuilt.append(name)
        continue
    log = args.logs / f'{name}.log'
    try:
        path.write_text(text.replace(old, new))
        with log.open('w') as out:
            try:
                result = subprocess.run(['bash', '-c', CASES], cwd=root, stdout=out, stderr=out,
                                        timeout=TIMEOUT)
                code = result.returncode
            except subprocess.TimeoutExpired:
                code = 'timeout'
    finally:
        path.write_bytes(original)
        if path.read_bytes() != original:
            print(f'{name}: {rel} WAS NOT RESTORED', file=sys.stderr)
            sys.exit(2)
    body = log.read_text(errors='replace')
    # A compiler's error, not a sanitizer's "runtime error:", which is a catch.
    built = re.search(r'\.(c|h|inc):\d+:\d+: error:', body) is None and 'undefined reference' not in body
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

print(f'\nmse block mutants: {len(caught)} caught, {len(missed)} missed, {len(unbuilt)} did not build')
if missed:
    print('missed: ' + ', '.join(missed))
if unbuilt:
    print('did not build: ' + ', '.join(unbuilt))
sys.exit(1 if missed or unbuilt else 0)
