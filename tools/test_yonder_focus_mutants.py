#!/usr/bin/env python3
"""One deliberate break at a time to the window's half of the focus
(FOCUS.md F1: yonder's following of each document's focus, the person's
moves it hands to their documents, Tab's reach, reconciling the keyboard
with the document's word, and the commit that judges `change`; scripts.c's
door to os64_dom_focus_at; the focus parts of frames_input.inc and
pointer_input.inc), against the scripted-page host's focus cases and its
frames input cases: a mutant is CAUGHT when they fail, MISSED when they
pass, which means a test is missing and gets written. A build failure is
neither. Each verdict names the first case that failed.

The shape is test_yonder_frames_input_mutants.py's: each mutant is applied
to the tree's copy of its file, the focus cases are run in both frames
modes and then the frames input cases, and the file is put back from the
bytes read before the change, checked byte for byte, whatever happens. Run
it through tools/mutants_parallel.py; the per-mutant logs are in --logs.

One rule has no mutant: Tab's carrying on stopping where it began
(tab_carry_on's s_tab_first). With the stop gone a Tab over controls that
all refuse goes round for ever, which the harness would count as caught
only at its timeout, a worker's forty minutes.

Two breaks have no mutant because nothing could tell them from the code:
carrying a Tab on past a control that accepted (tab_carry_on runs only
when no task ran, so the control the Tab reached is never the focused
one), and a commit taken by a node other than the frame's field (a frame
joins the focus at page_focus_in by its control types, `change` among
them, so a document with a change listener has a binding whose steps take
the commit, and one with none has nothing to hear a change).
"""
import argparse
import pathlib
import re
import subprocess
import sys

parser = argparse.ArgumentParser()
parser.add_argument('--logs', type=pathlib.Path, default=pathlib.Path('/tmp/yonder-focus-mutants'))
parser.add_argument('--only', help='run the mutants whose name contains this')
args = parser.parse_args()
root = pathlib.Path(__file__).resolve().parent.parent
args.logs.mkdir(parents=True, exist_ok=True)

YONDER = 'userland/apps/yonder/yonder.c'
SCRIPTS = 'userland/apps/yonder/scripts.c'
FRAMES = 'userland/apps/yonder/frames_input.inc'
POINTER = 'userland/apps/yonder/pointer_input.inc'
CASES = ('YONDER_FOCUS_ONLY=1 bash tools/test_yonder_scripts_host.sh && '
         'YONDER_FRAMES=on YONDER_FRAMES_ONLY=input bash tools/test_yonder_scripts_host.sh')

# (name, file, old, new, harness). Each breaks one rule the window's focus
# keeps; none supplies a replacement expectation.
mutants = [
    # A binding made late adopts where the person left the keyboard, but not
    # while the window admits a frame for a move it is about to hand it.
    ('keyboard-at-while-admitting', YONDER,
     '    return !s_focus_admitting && g.focus_node != NULL && g.focus_doc == opaque ? g.focus_node : NULL;',
     '    return g.focus_node != NULL && g.focus_doc == opaque ? g.focus_node : NULL;', CASES),
    ('page-focus-frame-not-admitting', YONDER,
     '        s_focus_admitting = true;\n        f = frame_door',
     '        s_focus_admitting = false;\n        f = frame_door', CASES),
    ('adopt-while-moving', SCRIPTS,
     '    if (!s->focus_moving && s->options.keyboard_at != NULL)',
     '    if (s->options.keyboard_at != NULL)', CASES),
    ('moving-flag-unset', SCRIPTS,
     '        s->focus_moving = true;\n        bool made',
     '        s->focus_moving = false;\n        bool made', CASES),
    ('frame-member-never-adopts', SCRIPTS,
     '    if (m->options.keyboard_at != NULL)\n        (void)os64_dom_focus_adopt(m->dom',
     '    if (false)\n        (void)os64_dom_focus_adopt(m->dom', CASES),
    # A move reaches a binding only when the page listens for what it sends.
    ('move-makes-a-runtime-unasked', SCRIPTS,
     '        if ((handler_types(s) & fired) == 0)\n            return false;',
     '        (void)fired;', CASES),
    ('move-misses-focusin-attributes', SCRIPTS,
     '        if (s->options.modern)\n'
     '            fired |= os64_dom_handler_bit("focusin") | os64_dom_handler_bit("focusout");\n',
     '', CASES),
    ('move-takes-focusin-in-classic', SCRIPTS,
     '        if (s->options.modern)\n'
     '            fired |= os64_dom_handler_bit("focusin")',
     '        if (true)\n'
     '            fired |= os64_dom_handler_bit("focusin")', CASES),
    # EQUIVALENT, expected MISSED: member_end and retire set a binding's dom
    # to NULL in the same call that marks it dead, so the dom test answers
    # for a dead one too; the dead test stays so the answer never depends
    # on that.
    ('focused-of-a-dead-binding', SCRIPTS,
     '    *focused = NULL;\n    if (s == NULL || s->dead || s->dom == NULL)\n        return false;',
     '    *focused = NULL;\n    if (s == NULL || s->dom == NULL)\n        return false;', CASES),
    ('commit-not-offered', SCRIPTS,
     '    options->commit = s->options.commit != NULL ? commit : NULL;',
     '    options->commit = ((void)commit, NULL);', CASES),
    # The document's ask after a task: the window follows its focus.
    ('focus-ask-ignored', YONDER,
     '                focus_to_dom(ap, g.asks[i].what == OS64_DOM_ACTIVATE_FOCUS);',
     '                (void)ap;', CASES),
    ('reconcile-not-after-inputs', YONDER,
     '    g.ninputs = 0;\n    if (scripts_live())\n        focus_to_dom(focus_page(), false);',
     '    g.ninputs = 0;', CASES),
    # A move no binding heard is the window's alone, and judges `change`
    # from the value the field holds then.
    ('window-takes-without-commit', YONDER,
     '        commit_take(page_doc(p), node);',
     '        (void)node;', CASES),
    ('refused-move-not-taken', YONDER,
     '    } else {\n        focus_window_takes(p, node, how);\n    }',
     '    } else {\n    }', CASES),
    ('focus-task-without-the-forms', YONDER,
     '    forms_flush();\n    os64_js_outcome_t out;\n    int64_t began = task_begin(root);',
     '    os64_js_outcome_t out;\n    int64_t began = task_begin(root);', CASES),
    ('focus-task-asks-not-performed', YONDER,
     '    if (script_rebuild())\n        asks_perform(root, page_doc(&g.page), true);\n    return ran;',
     '    (void)script_rebuild();\n    return ran;', CASES),
    ('commit-take-keeps-the-old-value', YONDER,
     '    os64_memcpy(g.focus_value, text, g.focus_len);\n}',
     '}', CASES),
    ('commit-leaving-never-owed', YONDER,
     '    if (leaving)\n        return commit_edited(node);\n    commit_take(opaque, node);',
     '    if (leaving)\n        return false;\n    commit_take(opaque, node);', CASES),
    # focus_follow: a widget's move, in the document's order.
    ('follow-lets-the-press-target-go', YONDER,
     '    if (leave && lp != NULL && !(reached == NULL && lp == press && to == press))',
     '    (void)press;\n    if (leave && lp != NULL)', CASES),
    ('follow-no-blur', YONDER,
     '        input_queue_in(lp, IN_BLUR, g.focus_node, NULL, 0, 0, NULL, 0);\n    if (leave)',
     '    if (leave)', CASES),
    ('follow-leaves-in-its-document', YONDER,
     '    bool leave = moved ? reached == NULL || rp != from : to != from;',
     '    bool leave = moved ? reached == NULL : to != from;', CASES),
    ('follow-tab-forgotten', YONDER,
     '        if (g.ninputs > waiting && moved)\n            g.inputs[g.ninputs - 1].tab = tab;',
     '        (void)waiting;\n        (void)tab;', CASES),
    # Tab passes over what the document refuses.
    ('tab-not-carried-on', YONDER,
     '    os64_ui_focus_next(&g.ui, back, true);',
     '', CASES),
    ('tab-mark-ignores-shift', YONDER,
     '        s_tab_moved = (ev.key.modifiers & OS64_GUI_MOD_SHIFT) != 0 ? -1 : 1;',
     '        s_tab_moved = 1;', CASES),
    ('quiet-keeps-the-tab', YONDER,
     'static void focus_quiet(void)\n{\n    s_tab_moved = 0;',
     'static void focus_quiet(void)\n{', CASES),
    # A press off every widget moves the focus by the document's steps.
    ('press-on-a-widget-moves-again', YONDER,
     '    if (page_widget_node(g.ui.focus) != NULL || doc == NULL)',
     '    if (doc == NULL)', CASES),
    ('press-unmarked', YONDER,
     '    if (g.ninputs > waiting)\n        s_focus_press = p;',
     '    (void)waiting;', CASES),
    ('frame-press-unmarked', YONDER,
     '    if (at != NULL)\n        s_focus_press = inner;',
     '', CASES),
    # MODERN-ONLY, expected MISSED: the root's press is marked here on the
    # classic input alone, where a FocusEvent carries no relatedTarget and
    # the window's blur lands in the order the document's steps would give
    # it, so nothing the classic surface shows changes.
    ('root-press-unmarked', YONDER,
     '            if (at != NULL)\n                s_focus_press = &g.page;',
     '', CASES),
    ('pointer-frame-press-no-focus', POINTER,
     '    s_focus_want = p->page;\n    focus_press(p->page, node);',
     '    s_focus_want = p->page;', CASES),
    ('pointer-root-press-no-focus', POINTER,
     '        !press_on_bar(p->native.mouse.x, p->native.mouse.y))\n        focus_press(&g.page, node);',
     '        !press_on_bar(p->native.mouse.x, p->native.mouse.y))\n        (void)node;', CASES),
    # Reconciling: the keyboard put where the document says.
    ('widget-hidden-taken', YONDER,
     '    return w != NULL && !w->hidden ? w : NULL;',
     '    return w;', CASES),
    ('widget-no-player', YONDER,
     '        if (g.players[k]->node == node)\n            w = &g.players[k]->p.w;',
     '        continue;', CASES),
    ('window-controls-are-the-page', YONDER,
     '    return g.ui.focus == NULL || g.ui.focus == &g.view || page_widget_node(g.ui.focus) != NULL;',
     '    return true;', CASES),
    # EQUIVALENT, expected MISSED: a reconcile without `take` follows a
    # BLUR ask, which leaves its document focused on nothing unless a later
    # step of the same task focused an element there, and that step's
    # FOCUS ask moves the page itself.
    ('to-dom-takes-without-a-script', YONDER,
     '        if (!take || focused == NULL)\n            return;',
     '        if ((void)take, focused == NULL)\n            return;', CASES),
    ('to-dom-no-blur-left', YONDER,
     '        if (lp != NULL)\n            input_queue_in(lp, IN_BLUR, g.focus_node, NULL, 0, 0, NULL, 0);\n        focus_page_move(p);',
     '        (void)lp;\n        focus_page_move(p);', CASES),
    ('to-dom-moves-from-window-controls', YONDER,
     '    if (!focus_is_page()) {',
     '    if ((void)focus_is_page, false) {', CASES),
    ('to-dom-no-view', YONDER,
     '    os64_ui_widget_t *want = w != NULL ? w : &g.view;',
     '    os64_ui_widget_t *want = w != NULL ? w : g.ui.focus;', CASES),
    ('to-dom-move-unseen', YONDER,
     '    g.focus_seen = g.ui.focus;\n    if (focused != g.focus_node)',
     '    if (focused != g.focus_node)', CASES),
    # A frame going lets its document's commit go.
    ('frame-going-keeps-the-commit', FRAMES,
     '    if (g.commit_node != NULL && g.commit_doc == page_doc(c)) {',
     '    if (false) {', CASES),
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

print(f'\nyonder focus mutants: {len(caught)} caught, {len(missed)} missed, {len(unbuilt)} did not build')
if missed:
    print('missed: ' + ', '.join(missed))
if unbuilt:
    print('did not build: ' + ', '.join(unbuilt))
sys.exit(1 if missed or unbuilt else 0)
