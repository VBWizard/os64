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
FLOW = 'userland/libflow/flow.c'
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
    # A member's tree with no entry is followed by none of the member's later
    # trees, and what its binding held goes when the member is freed.
    ('refused-entry-then-a-later-one', SCRIPTS,
     '    if (k == NULL || m->refused_in != NULL)\n        return NULL;',
     '    if (k == NULL)\n        return NULL;', CASES),
    ('refused-member-never-releases', SCRIPTS,
     '        os64_dom_effects_release(m->refused_dom, UINT64_MAX);\n        k->members_refused--;',
     '        k->members_refused--;', CASES),
    # The settings a frame's layout was made under owe it a layout when one moves.
    ('settings-stamp-without-animations', YONDER,
     '(s_animations ? LS_ANIMATIONS : 0)', '(s_animations ? 0 : 0)', CASES),
    ('settings-stamp-without-positioning', YONDER,
     '(s_env.static_only ? LS_STATIC : 0)', '(s_env.static_only ? 0 : 0)', CASES),
    # A tick's group bounds are worked in storage the tree keeps.
    ('tick-group-bounds-made-each-tick', FLOW,
     '    if (n > tree->tick_bounds_cap) {',
     '    if (n > 0) {', CASES),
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
     '    if (p == NULL || (p != &g.page && p->parent == NULL))\n        return NULL;\n',
     '    if (p == NULL || p != &g.page)\n        return NULL;\n', CASES),
    # A frame is laid out with a timeline of its own, which goes with its
    # document.
    ('frame-laid-out-without-timeline', YONDER,
     '    page_timeline(c);\n    // Its first layout owes the view step too',
     '    // Its first layout owes the view step too', CASES),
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
    # A frame leaving the list owes its animations nothing.
    ('list-left-still-painting', YONDER,
     '        c->motion.layout.painting = c->motion.tick.painting = false;\n',
     '', CASES),
    # The frames' motion runs in the display's frames, and asks for them.
    ('frames-motion-not-run', YONDER,
     '        tick_page(animation_time_ms(), true);\n    frames_motion(now);\n',
     '        tick_page(animation_time_ms(), true);\n', CASES),
    ('frames-motion-not-asked-for', YONDER,
     '    if ((next = frames_motion_next()) < due)\n        due = next;\n',
     '', CASES),
    # A frame that cannot be seen is not ticked and asks for nothing.
    ('hidden-frame-ticked', YONDER,
     '        next = c->moving_next;\n        if (!frame_place(c) || c->place.came_in)\n            continue;\n',
     '        next = c->moving_next;\n', CASES),
    # A frame come into view is not ticked as a frame in the display frame
    # whose paint brought it in.
    ('came-in-ticked-as-a-frame', YONDER,
     '        if (!frame_place(c) || c->place.came_in)\n            continue;\n        bool lay',
     '        if (!frame_place(c))\n            continue;\n        bool lay', CASES),
    ('hidden-frame-asks', YONDER,
     '        if (!frame_place(c))\n            continue;\n        if ((next = motion_next_of(c)) < due)',
     '        if ((next = motion_next_of(c)) < due)', CASES),
    # A moving frame's place is judged again only when the stamp moved, and
    # the stamp moves with the boxes' moves and the scrolls.
    ('place-judged-every-time', YONDER,
     '    if (pl->judged && place_stamp_same(&pl->at, &now))\n        return pl->shown;\n',
     '', CASES),
    ('place-stamp-misses-ticks', YONDER,
     '    return a->trees == b->trees && a->ticks == b->ticks && a->scrolls == b->scrolls',
     '    return a->trees == b->trees && a->scrolls == b->scrolls', CASES),
    ('place-stamp-misses-the-scroll', YONDER,
     ' && a->sx == b->sx &&\n           a->sy == b->sy && ',
     ' && a->sx == b->sx &&\n           ', CASES),
    ('frame-tick-moves-nothing-inside', YONDER,
     '    if (moved && c->first_child != NULL)\n        s_ticks_moved++;\n    c->motion.tick.had = true;',
     '    c->motion.tick.had = true;', CASES),
    # A frame's tick marks where it shows, and nothing else.
    ('frame-tick-marks-the-window', YONDER,
     '        frame_place_mark(c, &meet);\n    s_tick_marking = false;',
     '        mark_whole(WHOLE_FRAME, false);\n    s_tick_marking = false;', CASES),
    # The clock: once before the frames' ticks, once after each but the last.
    ('frames-clock-read-after-the-last', YONDER,
     '        if (next != NULL)\n            at_us = os64_micros();\n',
     '        at_us = os64_micros();\n', CASES),
    # The budget, and its rotation.
    ('frames-budget-ignored', YONDER,
     '        if (began && at_us - from_us >= (int64_t)FRAMES_TICK_BUDGET_MS * 1000) {',
     '        if (false) {', CASES),
    ('frames-budget-no-rotation', YONDER,
     '            frames_motion_rotate(&g.page, c);\n',
     '', CASES),
    # A frame's tick is its frame, its paint added; the paint is charged to
    # the frames that moved.
    ('frame-tick-not-a-frame', YONDER,
     '    c->motion.tick.had = true;\n    c->motion.tick.painting = true;\n',
     '    c->motion.tick.had = true;\n', CASES),
    ('frames-paint-not-charged', YONDER,
     '        motion_frame_painted(&c->motion.layout, ended, now_us);\n'
     '        motion_frame_painted(&c->motion.tick, ended, now_us);\n',
     '', CASES),
    # A frame's pause is said on the root's record.
    ('frames-pause-not-said', YONDER,
     '    frames_pause_said();\n    char why[64]',
     '    char why[64]', CASES),
    # A frame's layout for its animations is the walk's, and their frame.
    ('motion-layout-not-owed', YONDER,
     'c->frame_owed || c->motion_owed || c->frame_laid_at',
     'c->frame_owed || c->frame_laid_at', CASES),
    ('motion-layout-unrecorded', YONDER,
     '    bool for_motion = c->motion_owed;',
     '    bool for_motion = false;', CASES),
    ('motion-owed-still-due', YONDER,
     '|| motion_unpainted(p) ||\n        p->motion_owed)\n        return YONDER_NEVER;\n    // The rule first',
     '|| motion_unpainted(p))\n        return YONDER_NEVER;\n    // The rule first', CASES),
    ('frame-tick-refused-not-laid', YONDER,
     '        frame_motion_owe(c, true, now);\n        return;\n    }\n    if (moved && c->first_child',
     '        return;\n    }\n    if (moved && c->first_child', CASES),
    # A frame come into view is brought to now before the paint.
    ('frames-came-in-not-ticked', YONDER,
     '    frames_ticks_before_paint();\n    const os64_gui_rect_t v = g.view.bounds;',
     '    const os64_gui_rect_t v = g.view.bounds;', CASES),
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
