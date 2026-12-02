#!/usr/bin/env python3
"""One deliberate break at a time to the controls' seek bar over a span
(VIDEO.md and MSE_DOM.md; MS.5.1): the bar's value over [from, to], a seek
held to the real span, the span read from the view, the live bar drawn
against its shown span (live_span.h) and that span kept or forgotten, and a
sliding live window painted again -- against the scripted host's player
cases (live_span.c's own rules are test_live_span_mutants.py's). A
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
    ('a-seek-is-not-held-to-the-real-span', PLAYER,
     '    return t < lo ? lo : t > hi ? hi : t;',
     '    return t;'),
    ('left-is-held-to-zero', PLAYER,
     "                seek_to(ui, p, seek_held(p, now - SEEK_STEP));",
     "                seek_to(ui, p, now - SEEK_STEP > 0 ? now - SEEK_STEP : 0);"),
    ('a-live-span-is-none', PLAYER,
     '    return v->bar_to > v->bar_from && isfinite(v->bar_from) && isfinite(v->bar_to);',
     '    return v->bar_to > v->bar_from && v->bar_from == 0 && isfinite(v->bar_to);'),
    ('the-bar-draws-the-real-span', PLAYER,
     '        bool span = bar_span(p, &lo, &hi);\n        double have_from, have;',
     '        bool span = seek_span(v, &lo, &hi);\n        double have_from, have;'),
    ('a-live-bar-is-not-followed', PLAYER,
     '    if (seek_span(view, &lo, &hi) && isinf(view->duration) && view->duration > 0) {',
     '    if (false) {'),
    ('a-finite-bar-keeps-the-live-state', PLAYER,
     '    } else {\n        yonder_live_span_reset(&p->live);',
     '    } else {'),
    ('a-seek-asked-walks-the-span', PLAYER,
     '    yonder_live_span_jumped(&p->live, t - p->view.position);\n',
     ''),
    ('a-drag-does-not-hold-the-span', PLAYER,
     '        if (p->drag == YONDER_PLAYER_DRAG_SEEK && bar_span(p, &held_from, &held_to)) {',
     '        if (false && bar_span(p, &held_from, &held_to)) {'),
    ('the-buffered-range-is-not-carried', PLAYER,
     '        yonder_live_span_carry(real_lo, real_hi, lo, hi, from, to);',
     '        (void)lo, (void)hi;'),
    ('a-drag-carries-the-buffered-range', PLAYER,
     '    if (isinf(v->duration) && v->duration > 0 && p->drag != YONDER_PLAYER_DRAG_SEEK &&',
     '    if (((void)p, isinf(v->duration)) && v->duration > 0 &&'),
    ('the-paint-draws-the-real-buffered-range', PLAYER,
     '            bar_paint(s, parts.seek, lo, hi, have_from, have, at, v->seekable, t);',
     '            bar_paint(s, parts.seek, lo, hi, v->arrived_from, v->arrived, at, v->seekable, t);'),
    ('same-drawing-compares-the-real-buffered-range', PLAYER,
     '           (int32_t)((a_to - lo) / length * w) == (int32_t)((b_to - b_lo) / b_length * w) &&',
     '           (int32_t)((a->arrived - lo) / length * w) == (int32_t)((b->arrived - b_lo) / b_length * w) &&'),
    ('a-sliding-window-is-not-repainted', PLAYER,
     '    return (int32_t)((a->position - lo) / length * w) == (int32_t)((b->position - b_lo) / b_length * w) &&',
     '    return (int32_t)((a->position - lo) / length * w) == (int32_t)((b->position - lo) / length * w) &&'),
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
