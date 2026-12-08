#!/usr/bin/env python3
"""One deliberate break at a time to a frame's motion (IFRAME.md F.8, its
as-built paragraph), against the scripted-page host's frames motion cases:
a mutant is CAUGHT when they fail, and MISSED when they pass, which means a
test is missing and gets written. A build failure is neither.

The shape is test_yonder_frame_scripts_mutants.py's: each mutant is applied
to the worktree's copy of its file, the cases are run with the frames switch
on (YONDER_FRAMES_ONLY=motion runs them alone), and the file is put back
from the bytes read before the change, checked byte for byte, whatever
happens. Run it from a clean tree, through tools/mutants_parallel.py; the
per-mutant logs are in --logs.
"""
import argparse
import pathlib
import re
import subprocess
import sys

parser = argparse.ArgumentParser()
parser.add_argument('--logs', type=pathlib.Path, default=pathlib.Path('/tmp/yonder-frames-motion-mutants'))
parser.add_argument('--only', help='run the mutants whose name contains this')
args = parser.parse_args()
root = pathlib.Path(__file__).resolve().parent.parent
args.logs.mkdir(parents=True, exist_ok=True)

SCRIPTS = 'userland/apps/yonder/scripts.c'
YONDER = 'userland/apps/yonder/yonder.c'
CASES = 'YONDER_FRAMES=on YONDER_FRAMES_ONLY=motion bash tools/test_yonder_scripts_host.sh'

# (name, file, old, new, harness). Each breaks one rule a frame's motion
# keeps; none supplies a replacement expectation.
mutants = [
    # A frame's layout reads its member's script effects.
    ('frame-effects-read-the-root', YONDER,
     '    return yonder_scripts_effects(p != NULL ? page_host(p) : NULL, node, out);',
     '    return yonder_scripts_effects(p != NULL ? page_scripts(p) : NULL, node, out);', CASES),
    # A frame's tree is followed by its member.
    ('frame-tree-told-to-the-root', YONDER,
     '    yonder_scripts_tree_made(page_host(p), tree);',
     '    yonder_scripts_tree_made(page_scripts(p), tree);', CASES),
    ('member-trees-not-followed', SCRIPTS,
     '    TreeMarks *m = s->frame != NULL ? member_marks(s) : &s->marks;',
     '    TreeMarks *m = s->frame != NULL ? ((void)member_marks, (TreeMarks *)NULL) : &s->marks;', CASES),
    # A binding whose trees have all gone holds back nothing in its cluster.
    ('empty-marks-hold-the-cluster', SCRIPTS,
     '        os64_dom_effects_release(dom, oldest);',
     '        os64_dom_effects_release(dom, oldest == UINT64_MAX ? os64_dom_effects_mark(dom) : oldest);', CASES),
    # A frame's Web Animations update step runs in the root's display frames.
    ('frames-web-animations-skipped', YONDER,
     '    if (framing && frames_web_animations(clock, frame_us))',
     '    if (framing && false && frames_web_animations(clock, frame_us))', CASES),
    ('member-web-animations-refused', SCRIPTS,
     '    os64_memset(out, 0, sizeof(*out));\n    if (s != NULL) {\n        s->written = 0;\n'
     '        s->task_address = NULL;\n        s->task_us = -1;\n    }\n'
     '    if (s == NULL || s->dead || !os64_dom_web_animations_update(',
     '    os64_memset(out, 0, sizeof(*out));\n    if (member_refused(s))\n        return false;\n'
     '    if (s != NULL) {\n        s->written = 0;\n'
     '        s->task_address = NULL;\n        s->task_us = -1;\n    }\n'
     '    if (s == NULL || s->dead || !os64_dom_web_animations_update(', CASES),
    # A frame's running animations keep the display's frames coming.
    ('frames-step-not-asked-for', YONDER,
     '        uint64_t stepped = yonder_frame_web_animations_next(c->frame_host);',
     '        uint64_t stepped = UINT64_MAX;', CASES),
    # A frame's document reads its own CSS animations.
    ('member-css-animations-root-only', SCRIPTS,
     '    if (s->options.css_animations.count != NULL)',
     '    if (root && s->options.css_animations.count != NULL)', CASES),
    ('member-css-animations-the-roots', SCRIPTS,
     '    if (m->options.css_animations.opaque == page)\n        m->options.css_animations.opaque = doc;\n',
     '', CASES),
    ('frame-css-animations-none', YONDER,
     '    if (p != NULL && p != &g.page && p->parent != NULL)\n        return p->timeline;\n',
     '', CASES),
    # A frame is laid out with a timeline of its own, which goes with its
    # document.
    ('frame-laid-out-without-timeline', YONDER,
     '    page_timeline(c);\n    bool laid = page_lay_out(c, box.w, box.h, zoom, c);',
     '    bool laid = page_lay_out(c, box.w, box.h, zoom, c);', CASES),
    ('frame-timeline-kept-across-documents', YONDER,
     '    frame_tree_drop(c);\n    flow_timeline_free(c->timeline);\n    c->timeline = NULL;\n',
     '    frame_tree_drop(c);\n', CASES),
    # A root's list holds its frames with motion to show, and no others.
    ('list-joined-whatever-the-layout', YONDER,
     '    frame_moving_set(c, flow_motion_pending(c->tree));',
     '    frame_moving_set(c, true);', CASES),
    ('list-kept-past-the-tree', YONDER,
     '    c->tree = NULL;\n    frame_moving_set(c, false);\n',
     '    c->tree = NULL;\n', CASES),
    ('list-leave-unlinks-nothing', YONDER,
     '        if (*at == c)\n            *at = c->moving_next;\n',
     '', CASES),
    ('list-left-behind-in-a-move', YONDER,
     '    to->frames_moving = from->frames_moving;\n',
     '', CASES),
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

print(f'\nframes motion mutants: {len(caught)} caught, {len(missed)} missed, {len(unbuilt)} did not build')
if missed:
    print('missed: ' + ', '.join(missed))
if unbuilt:
    print('did not build: ' + ', '.join(unbuilt))
sys.exit(1 if missed or unbuilt else 0)
