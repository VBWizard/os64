#!/usr/bin/env python3
"""One deliberate break at a time to yonder's live seek bar span
(userland/apps/yonder/live_span.c: each rule of live_span.h), against
tools/test_live_span_host.sh: a mutant is CAUGHT when the suite fails,
MISSED when it passes, which means a test is missing and gets written. A
build failure is neither.

Each mutant is applied to the tree's copy of the file, the suite is run, and
the file is put back from the bytes read before the change, checked byte for
byte, whatever happens. Run it through tools/mutants_parallel.py, never
beside another harness that edits the same tree; the per-mutant logs are in
--logs.
"""
import argparse
import pathlib
import re
import subprocess
import sys

parser = argparse.ArgumentParser()
parser.add_argument('--logs', type=pathlib.Path, default=pathlib.Path('/tmp/live-span-mutants'))
parser.add_argument('--only', help='run the mutants whose name contains this')
args = parser.parse_args()
root = pathlib.Path(__file__).resolve().parent.parent
args.logs.mkdir(parents=True, exist_ok=True)

SPAN = 'userland/apps/yonder/live_span.c'
CASES = 'bash tools/test_live_span_host.sh'

mutants = [
    ('the-cap-is-ignored',
     '        e->step = s < YONDER_LIVE_STEP_CAP ? s : YONDER_LIVE_STEP_CAP;',
     '        e->step = s;'),
    ('an-end-steps-back',
     '    if (shown < e->shown)\n        shown = e->shown;\n',
     ''),
    ('a-real-end-moving-back-is-walked',
     '    if (!e->known || real < e->real) {',
     '    if (!e->known) {'),
    ('the-walk-passes-its-step',
     '    double shown = real + (played < e->step ? played : e->step);',
     '    double shown = real + played;'),
    ('no-walk',
     '    double shown = real + (played < e->step ? played : e->step);',
     '    double shown = real;'),
    ('play-that-is-not-a-number-walks',
     '    if (!(played > 0))\n        played = 0;\n',
     '    if (played < 0)\n        played = 0;\n'),
    ('a-step-keeps-the-old-start-of-play',
     '        e->at = position;\n        e->real = real;',
     '        e->real = real;'),
    ('an-empty-span-is-left',
     '    if (*from >= *to)\n        *from = real_from;\n',
     ''),
    ('a-seek-is-play',
     '    l->from.at += by;\n    l->to.at += by;\n',
     '    (void)l;\n'),
    ('the-scale-is-dropped',
     '    double scale = (shown_to - shown_from) / (real_to - real_from);',
     '    double scale = 1 + 0 * (shown_to - shown_from) / (real_to - real_from);'),
    ('the-map-starts-from-the-real-start',
     '    double f = shown_from + (*from - real_from) * scale, t = shown_from + (*to - real_from) * scale;',
     '    double f = real_from + (*from - real_from) * scale, t = real_from + (*to - real_from) * scale;'),
    ('an-empty-real-span-is-mapped',
     '    if (!(real_to > real_from))\n        return;\n',
     ''),
    ('the-buffered-range-is-not-held',
     '    *to = t < shown_from ? shown_from : t > shown_to ? shown_to : t;',
     '    *to = t;'),
    ('a-reset-forgets-one-end',
     '    l->from.known = l->to.known = false;',
     '    l->from.known = false;'),
]

path = root / SPAN
caught, missed, unbuilt = [], [], []
for name, old, new in mutants:
    if args.only and args.only not in name:
        continue
    original = path.read_bytes()
    text = original.decode()
    if text.count(old) != 1:
        print(f'{name}: the text to break is not found once in {SPAN}', file=sys.stderr)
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
            print(f'{name}: {SPAN} WAS NOT RESTORED', file=sys.stderr)
            sys.exit(2)
    body = log.read_text(errors='replace')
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

print(f'\nlive span mutants: {len(caught)} caught, {len(missed)} missed, {len(unbuilt)} did not build')
if missed:
    print('missed: ' + ', '.join(missed))
if unbuilt:
    print('did not build: ' + ', '.join(unbuilt))
sys.exit(1 if missed or unbuilt else 0)
