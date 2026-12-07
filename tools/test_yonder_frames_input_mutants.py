#!/usr/bin/env python3
"""One deliberate break at a time to input reaching a frame (IFRAME.md
F.10.1's as-built paragraph; yonder's frames_input.inc and the frame paths
of pointer_input.inc and yonder.c), against the scripted-page host's frames
input cases: a mutant is CAUGHT when they fail, and MISSED when they pass,
which means a test is missing and gets written. A build failure is neither.
Each verdict names the first case that failed, so a catch says which rule's
case saw it.

The shape is test_yonder_frame_scripts_mutants.py's: each mutant is applied
to the worktree's copy of its file, the cases are run with the frames
switch on (YONDER_FRAMES_ONLY=input runs them alone, in both input modes),
and the file is put back from the bytes read before the change, checked
byte for byte, whatever happens. Run it from a clean tree, through
tools/mutants_parallel.py; the per-mutant logs are in --logs.
"""
import argparse
import pathlib
import re
import subprocess
import sys

parser = argparse.ArgumentParser()
parser.add_argument('--logs', type=pathlib.Path, default=pathlib.Path('/tmp/yonder-frames-input-mutants'))
parser.add_argument('--only', help='run the mutants whose name contains this')
args = parser.parse_args()
root = pathlib.Path(__file__).resolve().parent.parent
args.logs.mkdir(parents=True, exist_ok=True)

FRAMES = 'userland/apps/yonder/frames_input.inc'
POINTER = 'userland/apps/yonder/pointer_input.inc'
YONDER = 'userland/apps/yonder/yonder.c'
CASES = 'YONDER_FRAMES=on YONDER_FRAMES_ONLY=input bash tools/test_yonder_scripts_host.sh'

# (name, file, old, new, harness). Each breaks one rule input in a frame
# keeps; none supplies a replacement expectation.
mutants = [
    # The deep hit goes down into a laid-out frame.
    ('frame-hit-no-descent', FRAMES,
     '    if (g.page.frames_count == 0)\n        return;\n    while (h->n <= FRAME_PAINT_DEPTH) {',
     '    if (g.page.frames_count >= 0)\n        return;\n    while (h->n <= FRAME_PAINT_DEPTH) {', CASES),
    # A gesture's samples stay in its frame, their hit cut at its document:
    # the Modern Web's (s_gesture, element_cut) and the classic release's.
    ('frame-gesture-not-kept', POINTER,
     '    Page *gesture = s_gesture != NULL ? s_gesture : yonder_scripts_pointer_active(g.page.scripts) ? &g.page : NULL;',
     '    Page *gesture = yonder_scripts_pointer_active(g.page.scripts) ? &g.page : NULL;', CASES),
    ('frame-gesture-hit-not-cut', POINTER,
     '        .hit = element_cut(&h, gesture, inner)};',
     '        .hit = inner};', CASES),
    ('frame-release-hit-not-cut', YONDER,
     '    const os64_html_node_t *at = element_cut(&h, target, element);',
     '    const os64_html_node_t *at = element;', CASES),
    # A document above the pointer's hears its frame element entered at its
    # own point, not at the point in the document below.
    ('frame-boundary-at-inner-point', POINTER,
     '            .event = pointer_coordinates_at(p, &h->at[k], x, y, s_pointer_modifiers), .hit = e};',
     '            .event = pointer_coordinates_at(p, &h->at[h->n - 1], x, y, s_pointer_modifiers), .hit = e};', CASES),
    ('frame-boundary-at-inner-point-classic', YONDER,
     '            input_queue_in(p, IN_OVER, now, was, x, y, &h.at[k], 0);',
     '            input_queue_in(p, IN_OVER, now, was, x, y, &h.at[h.n - 1], 0);', CASES),
    # A frame's document going lets go of every input state naming it.
    ('frame-no-scrub', FRAMES,
     'static void input_scrub(Page *c, bool freed)\n{\n',
     'static void input_scrub(Page *c, bool freed)\n{\n    if (c != NULL)\n        return;\n', CASES),
    ('frame-memo-kept', FRAMES,
     '    if (s_hit_memo.frame == c || s_hit_memo.parent == c)\n        s_hit_memo.frame = NULL;\n', '', CASES),
    ('frame-focus-not-handed-up', FRAMES,
     '    if (freed && s_focus_page == c)\n        s_focus_page = c->parent == &g.page ? NULL : c->parent;\n', '', CASES),
    # A link in a frame never navigates the window: the frame's navigation
    # asks are never performed as the root's (the Modern Web's), and the
    # classic click in a frame follows no link.
    ('frame-link-navigates-window', POINTER,
     '    if (script_rebuild()) asks_perform(root, page_doc(&g.page), true);\n}',
     '    if (script_rebuild()) asks_perform(yonder_frame_member(f), page_doc(&g.page), true);\n}', CASES),
    ('frame-link-navigates-window-classic', YONDER,
     '            frame_click_record(in->page, in->node);\n        break;',
     '            follow_link(os64_page_link_for(page_model(in->page), in->node));\n        break;', CASES),
]

caught, missed, unbuilt = [], [], []
for name, rel, old, new, harness in mutants:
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
                result = subprocess.run(['bash', '-c', harness], cwd=root, stdout=out, stderr=out, timeout=2400)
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
    by = ''
    if not built:
        unbuilt.append(name)
        verdict = 'did not build'
    elif code != 0:
        caught.append(name)
        first = re.search(r'^FAIL: (.*)$', body, re.M)
        sanitizer = re.search(r'^(==\d+==ERROR: .*|.*runtime error: .*)$', body, re.M)
        seen = min((m for m in (first, sanitizer) if m is not None), key=lambda m: m.start(), default=None)
        verdict = 'caught'
        by = '\n    by ' + (seen.group(1) if seen is not None else f'exit {code}')
    else:
        missed.append(name)
        verdict = 'MISSED'
    # The verdict line alone is what tools/mutants_parallel.py reads (its
    # VERDICT pattern); the case that caught it follows on a line of its own.
    print(f'{name}: {verdict}{by}', flush=True)

print(f'\nframes input mutants: {len(caught)} caught, {len(missed)} missed, {len(unbuilt)} did not build')
if missed:
    print('missed: ' + ', '.join(missed))
if unbuilt:
    print('did not build: ' + ', '.join(unbuilt))
sys.exit(1 if missed or unbuilt else 0)
