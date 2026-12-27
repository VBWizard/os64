#!/usr/bin/env python3
"""One deliberate break at a time to :hover and :active (HOVER.md): the
record of a state bit's chain (libdom state_chain.c), the two states from the
pointer's samples (pointer.c, and custom.c's fixup at a script call's end),
the documents no binding is told of and a press in a frame (yonder's
hover_input.inc and its hooks), and what a move of a user action's bits
costs (libflow's pending verdict and reuse, libhtml's log, a frame's
gathering), each against the
suites that can see it: a mutant is CAUGHT when they fail, MISSED when they
pass, which means a test is missing and gets written. A build failure is
neither. What a rule reads of the two bits is libgarb's, and broken in
test_garb_mutants.py.

The shape is test_pending_mutants.py's: each mutant is applied to the tree's
copy of its file, its suites are run, and the file is put back from the
bytes read before the change, checked byte for byte, whatever happens. Run
it from a clean tree through tools/mutants_parallel.py, never beside another
harness that edits the same tree; the per-mutant logs are in --logs.
"""
import argparse
import pathlib
import re
import subprocess
import sys

parser = argparse.ArgumentParser()
parser.add_argument('--logs', type=pathlib.Path, default=pathlib.Path('/tmp/hover-mutants'))
parser.add_argument('--only', help='run the mutants whose name contains this')
args = parser.parse_args()
root = pathlib.Path(__file__).resolve().parent.parent
args.logs.mkdir(parents=True, exist_ok=True)

CHAIN = 'userland/libdom/state_chain.c'
POINTER = 'userland/libdom/pointer.c'
CUSTOM = 'userland/libdom/custom.c'
STATES = 'userland/apps/yonder/hover_input.inc'
ROUTES = 'userland/apps/yonder/pointer_input.inc'
YONDER = 'userland/apps/yonder/yonder.c'
PENDING = 'userland/libflow/pending.inc'
REUSE = 'userland/libflow/reuse_snapshot.inc'
LOG = 'userland/libhtml/dom.c'

DOM = 'bash tools/test_dom_host.sh --hover'
WINDOW = 'YONDER_FRAMES=on YONDER_HOVER_ONLY=1 bash tools/test_yonder_scripts_host.sh'
GRAFT = 'bash tools/test_libflow_host.sh --graft'
HTML = 'bash tools/test_html_dom_host.sh'

# (name, file, old, new, suites).
mutants = [
    # The record.
    ('chain-no-label', CHAIN,
     '        const os64_html_node_t *control = c->labels ? d_label_control(at) : NULL;\n',
     '        const os64_html_node_t *control = c->labels && false ? d_label_control(at) : NULL;\n', [DOM]),
    ('chain-label-for-the-focus', CHAIN,
     '        const os64_html_node_t *control = c->labels ? d_label_control(at) : NULL;\n',
     '        const os64_html_node_t *control = d_label_control(at);\n', [DOM]),
    ('chain-half-written', CHAIN,
     '    if (to != NULL && !build(dom, doc, c, to, &n, &controls)) n = controls = 0;\n',
     '    if (to != NULL) (void)build(dom, doc, c, to, &n, &controls);\n', [DOM]),
    ('chain-flat-tree-moved-unseen', CHAIN,
     'd_state_chain_foot(c) == to && c->version == version : to == NULL) return;\n',
     'd_state_chain_foot(c) == to : to == NULL) return;\n', [DOM]),
    ('chain-kept-node-cleared', CHAIN,
     '        if (!kept) d_state_write(old[k], 0, c->bit);\n',
     '        d_state_write(old[k], 0, c->bit);\n', [DOM]),
    ('chain-old-nodes-keep-it', CHAIN,
     '        if (!kept) d_state_write(old[k], 0, c->bit);\n', '', [DOM]),
    ('chain-cleared-with-its-bits', CHAIN,
     '    for (size_t k = 0; k < c->n; k++) d_state_write(c->nodes[k], 0, c->bit);\n', '', [DOM]),
    # The two states from the samples.
    ('hover-after-its-boundary', POINTER,
     '    if (pointer) hover_to(q->dom, target);\n', '', [DOM]),
    ('hover-not-at-what-the-walk-kept', POINTER,
     '    if (pointer) hover_to(q->dom, kept);\n', '', [DOM]),
    ('hover-unheard-unwritten', POINTER,
     '            hover_to(dom, hit);\n', '', [DOM]),
    ('hover-at-the-capture-in-its-click', POINTER,
     '            if (captured && d_delivery_active(dom)) hover_to(dom, p->physical);\n', '', [DOM]),
    ('active-never', POINTER,
     '    if (down && !previous) active_to(dom,', '    if (false) active_to(dom,', [DOM]),
    ('active-at-every-button', POINTER,
     '    if (down && !previous) active_to(dom,', '    if (down) active_to(dom,', [DOM]),
    ('active-until-the-first-release', POINTER,
     '    else if (!p->buttons) active_to(dom, NULL);\n',
     '    else if (up || !p->buttons) active_to(dom, NULL);\n', [DOM]),
    ('active-on-a-removed-target', POINTER,
     '    if (down && !previous) active_to(dom, connected(dom, target) ? target : p->effective);\n',
     '    if (down && !previous) active_to(dom, target);\n', [DOM]),
    ('active-past-a-cancel', POINTER,
     '    active_to(q->dom, NULL);\n    emit(q, "pointercancel"', '    emit(q, "pointercancel"', [DOM]),
    ('removal-unseen-by-hover', POINTER,
     '            hold(dom, &p->hover_at, parent); p->state_owed = true;\n', '            (void)0;\n', [DOM]),
    ('removal-unseen-by-active', POINTER,
     '            hold(dom, &p->active_at, parent); p->state_owed = true;\n', '            (void)0;\n', [DOM]),
    ('removed-control-unseen', POINTER,
     '        if (p->hover.controls || p->active.controls) p->state_owed = true;\n', '', [DOM]),
    ('host-removal-unseen', POINTER,
     '    d_pointer_fixup(dom);\n    /* Every sample', '    /* Every sample', [DOM]),
    ('drained-with-its-hover', POINTER,
     '    d_state_chain_clear(dom->document, &p->hover);\n', '', [DOM]),
    ('drained-with-its-active', POINTER,
     '    d_state_chain_clear(dom->document, &p->active);\n', '', [DOM]),
    ('frame-press-unheard', POINTER,
     '        active_to(dom, frame);\n', '        (void)0;\n', [DOM]),
    ('frame-release-unheard', POINTER,
     '    if (!down) active_to(dom, NULL);\n', '    if (!down) (void)0;\n', [DOM]),
    ('removal-not-answered-at-the-call', CUSTOM,
     '        d_pointer_fixup(dom);\n        d_focus_fixup(dom, ctx);\n', '        d_focus_fixup(dom, ctx);\n', [DOM]),
    # The window.
    ('record-while-the-frame-is-bound', ROUTES,
     '    const os64_html_document_t *doc = page_doc(p);\n    pointer_bare_drop(p);\n',
     '    const os64_html_document_t *doc = page_doc(p);\n', [WINDOW]),
    ('native-gesture-bound', STATES,
     ' && !(p == s_gesture && s_gesture_native));\n', ');\n', [WINDOW]),
    ('press-untold-round-the-frame', STATES,
     '            yonder_scripts_frame_press(page_host(p), node, true);\n', '            (void)0;\n', [WINDOW]),
    ('release-untold-round-the-frame', STATES,
     '            yonder_scripts_frame_press(page_host(p), NULL, false);\n', '            (void)0;\n', [WINDOW]),
    ('release-leaves-the-records', STATES,
     '        os64_dom_pointer_bare_press(p->pointer_bare, NULL);\n', '', [WINDOW]),
    ('held-press-enters-others', STATES,
     '        if (s_pressed_in != NULL) {\n            if (p != s_pressed_in && page_in(s_pressed_in, p))\n',
     '        if (s_pressed_in != NULL && false) {\n            if (p != s_pressed_in && page_in(s_pressed_in, p))\n',
     [WINDOW]),
    ('held-press-moves-those-round-it', STATES,
     '            if (p != s_pressed_in && page_in(s_pressed_in, p))\n                continue;\n', '', [WINDOW]),
    ('lost-release-keeps-active', STATES,
     '    if (ev->type != OS64_GUI_EVENT_POINTER_STATE && (ev->mouse.buttons & 7) == 0)\n        press_states_end();\n',
     '', [WINDOW]),
    ('chromes-drag-is-the-pages', STATES,
     '    if (!bare || pointer_grabbed_off_page())\n', '    if (!bare)\n', [WINDOW]),
    ('states-not-shown', STATES,
     '        (void)script_rebuild();\n', '        (void)0;\n', [WINDOW]),
    ('pointer-gone-keeps-hover', STATES,
     'element_deep(&h, NULL), !pointer_in_view(x, y));\n', 'element_deep(&h, NULL), false);\n', [WINDOW]),
    ('reading-with-the-profile-off', STATES,
     '    if (!s_layout_profile ||\n        (ev->type', '    if ((ev->type', [WINDOW]),
    ('reading-counts-every-event-moved', STATES,
     '    s_moves.moved += changes != 0;\n', '    s_moves.moved++;\n', [WINDOW]),
    ('frames-bits-owe-it-nothing', YONDER,
     '    if (p != &g.page)\n        s_frames_owed = true;\n    return p == &g.page;\n', '    return p == &g.page;\n', [WINDOW]),
    ('link-shown-past-its-model', YONDER,
     '    if (g.hover_link >= 0)\n        g.hover_link = LINK_FORGOTTEN;\n', '    g.hover_link = -1;\n', [WINDOW]),
    ('page-left-forgets-the-pointer', YONDER,
     '    if (page_doc(&g.page) != NULL)\n        hover_states();\n', '', [WINDOW]),
    # What a move costs.
    ('frame-gathered-for-its-bits', YONDER,
     '    if (c->frame_gathered_at != 0 && beyond == c->frame_gathered_beyond) {\n', '    if (false) {\n', [WINDOW]),
    ('frame-laid-out-unread', YONDER,
     '    if (c->tree == NULL || flow_incomplete(c->tree) || c->cascade == NULL || c->sheets_changed || c->frame_owed ||\n',
     '    if (true || c->tree == NULL || flow_incomplete(c->tree) || c->cascade == NULL || c->sheets_changed || c->frame_owed ||\n',
     [WINDOW]),
    ('frame-never-laid-out-for-its-bits', YONDER,
     ' || !flow_pending_advance(c->tree, page_doc(c), c->cascade, NULL))\n        return false;\n', ')\n        return false;\n',
     [WINDOW]),
    ('unread-move-laid-out', PENDING,
     '            if (!garb_cascade_state_may_read(cascade, e))\n                continue;', '            if (0)\n                continue;',
     [GRAFT, WINDOW]),
    ('reuse-dirtied-by-the-pointer', REUSE,
     '        if (os64_html_change_user_action(entry)) continue;\n', '', [GRAFT]),
    ('log-grows-with-every-move', LOG,
     ' || kind == OS64_HTML_CHANGE_STATE;\n', ';\n', [HTML]),
    ('log-merges-other-bits', LOG,
     '    if (c->kind == OS64_HTML_CHANGE_STATE) return e->state_moved == c->state_moved;\n',
     '    if (c->kind == OS64_HTML_CHANGE_STATE) return true;\n', [HTML]),
]

# Not run, because no host case can tell: pointer_packet letting go of the
# root's record. The root is bound from its first sample whenever scripts
# run, and a page whose scripts have ended is not dispatched to, so the
# record is NULL there; the line keeps the two ways apart if that changes.

caught, missed, unbuilt = [], [], []
for name, path_rel, old, new, suites in mutants:
    if args.only and args.only not in name:
        continue
    path = root / path_rel
    original = path.read_bytes()
    text = original.decode()
    if text.count(old) != 1:
        print(f'{name}: the text to break is not found once in {path_rel}', file=sys.stderr)
        unbuilt.append(name)
        continue
    log = args.logs / f'{name}.log'
    try:
        path.write_text(text.replace(old, new))
        with log.open('w') as out:
            code = 0
            for suite in suites:
                try:
                    result = subprocess.run(['bash', '-c', suite], cwd=root, stdout=out, stderr=out, timeout=1800)
                    code = result.returncode
                except subprocess.TimeoutExpired:
                    code = 'timeout'
                if code != 0:
                    break
    finally:
        path.write_bytes(original)
        if path.read_bytes() != original:
            print(f'{name}: {path_rel} WAS NOT RESTORED', file=sys.stderr)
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

print(f'\nhover mutants: {len(caught)} caught, {len(missed)} missed, {len(unbuilt)} did not build')
if missed:
    print('missed: ' + ', '.join(missed))
if unbuilt:
    print('did not build: ' + ', '.join(unbuilt))
sys.exit(1 if missed or unbuilt else 0)
