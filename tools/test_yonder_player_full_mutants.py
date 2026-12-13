#!/usr/bin/env python3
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
"""
import argparse
import pathlib
import re
import subprocess
import sys

parser = argparse.ArgumentParser()
parser.add_argument('--logs', type=pathlib.Path, default=pathlib.Path('/tmp/player-full-mutants'))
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
    # Where the strip puts the button, and when.
    ('the-button-is-never-placed', PLAYER,
     '    if (full && end - x >= button) {',
     '    if (false && full && end - x >= button) {'),
    ('the-button-takes-no-room', PLAYER,
     '        out->full = (os64_gui_rect_t){(int32_t)(end - button), y, button, button};\n        end -= button + pad;',
     '        out->full = (os64_gui_rect_t){(int32_t)(end - button), y, button, button};'),
    ('the-button-ignores-the-width', PLAYER,
     '    if (full && end - x >= button) {',
     '    if (full) {'),
    ('a-video-that-may-not-has-one', PLAYER,
     'p->over_picture && p->can_full && p->full != NULL, out);',
     'p->over_picture && p->full != NULL, out);'),
    ('a-player-off-the-picture-has-one', PLAYER,
     'p->over_picture && p->can_full && p->full != NULL, out);',
     'p->can_full && p->full != NULL, out);'),
    # The keyboard's two stops.
    ('tab-never-reaches-the-button', PLAYER,
     '        if (!back && !p->on_full && parts.full.w > 0) {',
     '        if (false) {'),
    ('tab-stays-on-the-button', PLAYER,
     '        if (!back && !p->on_full && parts.full.w > 0) {',
     '        if (!back && parts.full.w > 0) {'),
    ('shift-tab-leaves-the-player', PLAYER,
     '        } else if (back && p->on_full) {',
     '        } else if (false) {'),
    ('space-on-the-button-plays', PLAYER,
     '        if (p->on_full && parts.full.w > 0)\n            full_flip(ui, p);',
     '        if (false)\n            full_flip(ui, p);'),
    ('space-on-the-strip-goes-full', PLAYER,
     '        if (p->on_full && parts.full.w > 0)\n            full_flip(ui, p);',
     '        if (parts.full.w > 0)\n            full_flip(ui, p);'),
    ('a-cancel-forgets-the-stop', PLAYER,
     '    p->seq = 0;\n}',
     '    p->seq = 0;\n    p->on_full = false;\n}'),
    # A press on it.
    ('a-press-on-the-button-is-ignored', PLAYER,
     '        } else if (in(parts.full, x, y)) {\n            full_flip(ui, p);',
     '        } else if (false) {\n            full_flip(ui, p);'),
    # yonder: the offer, the double-click, the request.
    ('an-audio-takes-tab', YONDER,
     '        pl->p.w.accepts_tab = can;',
     '        pl->p.w.accepts_tab = true;'),
    ('the-offer-is-never-made', YONDER,
     '        bool can = pl->video && yonder_scripts_fullscreen_allowed(g.page.scripts, pl->node);',
     '        bool can = false;'),
    ('the-double-click-is-any-two-clicks', YONDER,
     'tick - first <= window)',
     'tick - first <= 100 * window)'),
    ('a-video-that-may-not-takes-the-double-click', YONDER,
     'if (pl->p.can_full && first != 0 &&',
     'if (first != 0 &&'),
    ('a-double-click-starts-another', YONDER,
     '            player_full(&pl->p, pl);\n        else\n            pl->picture_click_tick = tick;',
     '            player_full(&pl->p, pl);\n        pl->picture_click_tick = tick;'),
    ('the-click-is-timed-when-reached', YONDER,
     '    if (tick == 0)\n        tick = clock.ticks;',
     '    tick = clock.ticks;'),
    ('a-strip-click-keeps-the-picture-click', YONDER,
     '            for (int32_t k = 0; k < g.nplayers; k++)\n                g.players[k]->picture_click_tick = 0;\n            return true;',
     '            return true;'),
    ('another-video-keeps-the-click', YONDER,
     '        uint64_t first = pl->picture_click_tick;\n        for (int32_t k = 0; k < g.nplayers; k++)\n            g.players[k]->picture_click_tick = 0;',
     '        uint64_t first = pl->picture_click_tick;\n        pl->picture_click_tick = 0;'),
    # The button's keyboard stop, kept by the window.
    ('shift-tab-arrives-on-the-strip', YONDER,
     '        bool on_full = !pl->p.by_press && s_tab_back && parts.full.w > 0;',
     '        bool on_full = false;'),
    ('tab-arrives-on-the-button', YONDER,
     '        bool on_full = !pl->p.by_press && s_tab_back && parts.full.w > 0;',
     '        bool on_full = !pl->p.by_press && parts.full.w > 0;'),
    ('the-stop-waits-for-the-turn', YONDER,
     "    if (event->type == OS64_GUI_EVENT_KEY_DOWN && event->key.ascii == '\\t')\n        for (int32_t i = 0; i < g.nplayers; i++)",
     "    if (false)\n        for (int32_t i = 0; i < g.nplayers; i++)"),
    ('the-stop-outlives-the-focus', YONDER,
     '    if (pl->p.on_full && (!w->focused || parts.full.w == 0)) {',
     '    if (pl->p.on_full && parts.full.w == 0) {'),
    ('the-stop-outlives-the-button', YONDER,
     '    if (pl->p.on_full && (!w->focused || parts.full.w == 0)) {',
     '    if (pl->p.on_full && !w->focused) {'),
    ('the-ask-is-never-made', YONDER,
     '                (void)yonder_scripts_fullscreen_request(host, pl->node, &out);',
     '                out = (os64_js_outcome_t){0};'),
    ('the-ask-is-kept', YONDER,
     '        }\n        pl->full_asked = false;',
     '        }'),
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

print(f'\nplayer full-screen mutants: {len(caught)} caught, {len(missed)} missed, {len(unbuilt)} did not build')
if missed:
    print('missed: ' + ', '.join(missed))
if unbuilt:
    print('did not build: ' + ', '.join(unbuilt))
sys.exit(1 if missed or unbuilt else 0)
