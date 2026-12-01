#!/usr/bin/env python3
"""One deliberate break at a time to the controls' seek bar over a span
(VIDEO.md and MSE_DOM.md; MS.5.1): the bar's value over [from, to], the
arrows held to the span's ends, the span read from the view, and a sliding
live window painted again -- against the scripted host's player cases. A
mutant is CAUGHT when they fail, MISSED when they pass, which means a test is
missing and gets written. A build failure is neither.

The shape is test_yonder_player_full_mutants.py's: each mutant is applied to
the worktree's copy of its file, the cases are run, and the file is put back
from the bytes read before the change, checked byte for byte, whatever
happens. Run it through tools/mutants_parallel.py (with --with kernel), never
beside another harness that edits the same tree; the per-mutant logs are in
--logs.
"""One deliberate break at a time to the controls' full-screen button
(docs/design/pending/VIDEO.md § 9, As built (V8 slice 3)): where the strip
puts it and when, the keyboard's two stops, a press on it, and the
double-click on the picture -- against the scripted host's player cases.
A mutant is CAUGHT when they fail, MISSED when they pass, which means a
test is missing and gets written. A build failure is neither.

The shape is test_yonder_corners_mutants.py's: each mutant is applied to the
worktree's copy of its file, the cases are run, and the file is put back
from the bytes read before the change, checked byte for byte, whatever
happens. Run it through tools/mutants_parallel.py, never beside another
harness that edits the same tree; the per-mutant logs are in --logs.

Left out, because no case can see it: the icon's drawing (corners out or
in is a picture), and whether the button's press rings the bell.
"""One deliberate break at a time to the controls' seek bar over a span
(VIDEO.md and MSE_DOM.md; MS.5.1): the bar's value over [from, to], the
arrows held to the span's ends, the span read from the view, and a sliding
live window painted again -- against the scripted host's player cases. A
mutant is CAUGHT when they fail, MISSED when they pass, which means a test is
missing and gets written. A build failure is neither.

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
parser.add_argument('--logs', type=pathlib.Path, default=pathlib.Path('/tmp/live-bar-mutants'))
parser.add_argument('--only', help='run the mutants whose name contains this')
args = parser.parse_args()
root = pathlib.Path(__file__).resolve().parent.parent
args.logs.mkdir(parents=True, exist_ok=True)

PLAYER = 'userland/apps/yonder/player.c'
YONDER = 'userland/apps/yonder/yonder.c'
CASES = 'bash tools/test_yonder_scripts_host.sh'
TIMEOUT = 2400

# (name, file, old, new). Each breaks one rule the design states.
mutants = [
    ('the-value-ignores-the-start', PLAYER,
     '    return from + f * (to - from);',
     '    return f * (to - from);'),
    ('left-stops-at-zero', PLAYER,
     '                seek_to(ui, p, now - SEEK_STEP > lo ? now - SEEK_STEP : lo);',
     '                seek_to(ui, p, now - SEEK_STEP > 0 ? now - SEEK_STEP : 0);'),
    ('right-runs-past-the-end', PLAYER,
     '                seek_to(ui, p, now + SEEK_STEP < hi ? now + SEEK_STEP : hi);',
     '                seek_to(ui, p, now + SEEK_STEP);'),
    ('a-live-span-is-none', PLAYER,
     '    return v->bar_to > v->bar_from && isfinite(v->bar_from) && isfinite(v->bar_to);',
     '    return v->bar_to > v->bar_from && v->bar_from == 0 && isfinite(v->bar_to);'),
    ('a-sliding-window-is-not-repainted', PLAYER,
     '    if (span != b_span || (span && (lo != b_lo || hi != b_hi)))',
     '    if (span != b_span)'),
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

print(f'\nlive bar mutants: {len(caught)} caught, {len(missed)} missed, {len(unbuilt)} did not build')
if missed:
    print('missed: ' + ', '.join(missed))
if unbuilt:
    print('did not build: ' + ', '.join(unbuilt))
sys.exit(1 if missed or unbuilt else 0)
