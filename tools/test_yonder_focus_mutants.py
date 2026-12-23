#!/usr/bin/env python3
"""One deliberate break at a time to the window's half of the focus
(FOCUS.md F1: yonder's following of each document's focus, the person's
moves it hands to their documents, Tab's reach, reconciling the keyboard
with the document's word, and the commit that judges `change`; scripts.c's
door to os64_dom_focus_at; the focus parts of frames_input.inc and
pointer_input.inc) and its F2b half (FOCUS.md § 4: libdom's autofocus
candidates and their flush, the window's autofocus steps, the target
element page_target judges, the focus a turn asked for, carried before the
update steps, the load-time widget hand-off, and the frame the flush and the
focus step ask for: focus_frame_due, os64_dom_focus_step_owed), against the
scripted-page
host's focus cases and its frames input cases: a mutant is CAUGHT when they
fail, MISSED when they pass, which means a test is missing and gets
written. A build failure is neither. Each verdict names the first case that
failed. The F2b rows run the focus cases alone, in both frames modes, which
is where autofocus, the target and the asks are heard.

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
FOCUS_C = 'userland/libdom/focus.c'
CORE = 'userland/libdom/core.c'
CASES = ('YONDER_FOCUS_ONLY=1 bash tools/test_yonder_scripts_host.sh && '
         'YONDER_FRAMES=on YONDER_FRAMES_ONLY=input bash tools/test_yonder_scripts_host.sh')
# Autofocus, the target and the focus a turn asked for (F2b) are judged by
# the focus cases alone, in both frames modes.
CASES_F2B = 'YONDER_FOCUS_ONLY=1 bash tools/test_yonder_scripts_host.sh'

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
     '    focus_born(s, !s->focus_moving);\n',
     '    focus_born(s, true);\n', CASES),
    ('moving-flag-unset', SCRIPTS,
     '        s->focus_moving = true;\n        bool made',
     '        s->focus_moving = false;\n        bool made', CASES),
    ('frame-member-never-adopts', SCRIPTS,
     '    focus_born(m, true);\n',
     '    focus_born(m, false);\n', CASES),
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
     '        if (g.ninputs > waiting && moved) {\n            g.inputs[g.ninputs - 1].tab = tab;\n',
     '        if (g.ninputs > waiting && moved) {\n            (void)tab;\n', CASES),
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

    # F2b (FOCUS.md § 4): autofocus's candidates, kept by libdom and heard
    # only by the focus cases a window runs, so they are this harness's.
    ('af-insert-not-taken', FOCUS_C,
     '    if (change->nadded != 0) autofocus_inserted(dom, change);\n',
     '    if (change->nadded != 0 && 0) autofocus_inserted(dom, change);\n', CASES_F2B),
    ('af-insert-first-node-only', FOCUS_C,
     '    for (size_t i = 0; i < change->nadded && n != NULL; i++, n = n->next) autofocus_take(dom, n);\n',
     '    if (n != NULL) autofocus_take(dom, n);\n', CASES_F2B),
    ('af-insert-outside-window-tree', FOCUS_C,
     '    if (dom->autofocus_closed || !d_in_window_tree(dom, change->target)) return;\n',
     '    if (dom->autofocus_closed) return;\n', CASES_F2B),
    ('af-insert-after-close', FOCUS_C,
     '    if (dom->autofocus_closed || !d_in_window_tree(dom, change->target)) return;\n',
     '    if (!d_in_window_tree(dom, change->target)) return;\n', CASES_F2B),
    ('af-take-root-only', FOCUS_C,
     '    for (const os64_html_node_t *at = root; at != NULL; at = os64_html_shadow_including_next(root, at)) {\n'
     '        if (at->kind != OS64_HTML_ELEMENT || os64_html_attr_ns(at, NULL, "autofocus") == NULL) continue;\n'
     '        size_t k = 0;',
     '    for (const os64_html_node_t *at = root; at != NULL; at = NULL) {\n'
     '        if (at->kind != OS64_HTML_ELEMENT || os64_html_attr_ns(at, NULL, "autofocus") == NULL) continue;\n'
     '        size_t k = 0;', CASES_F2B),
    ('af-take-no-move-to-end', FOCUS_C,
     '        if (k < dom->nautofocus) {\n            os64_memmove(&dom->autofocus[k]',
     '        if (k < dom->nautofocus && 0) {\n            os64_memmove(&dom->autofocus[k]', CASES_F2B),
    ('af-take-no-cap', FOCUS_C,
     '        } else if (dom->nautofocus < D_AUTOFOCUS) {\n',
     '        } else {\n', CASES_F2B),
    ('af-take-no-hold', FOCUS_C,
     '            os64_html_hold(dom->document, at);\n            dom->autofocus[dom->nautofocus++] = at;\n',
     '            dom->autofocus[dom->nautofocus++] = at;\n', CASES_F2B),
    ('af-empty-no-release', FOCUS_C,
     '    for (uint8_t k = 0; k < dom->nautofocus; k++) os64_html_release(dom->document, dom->autofocus[k]);\n',
     '', CASES_F2B),
    ('af-drop-closes', FOCUS_C,
     '    if (dom != NULL) autofocus_empty(dom);\n',
     '    if (dom != NULL) os64_dom_autofocus_close(dom);\n', CASES_F2B),
    ('af-close-stays-open', FOCUS_C,
     '    autofocus_empty(dom);\n    dom->autofocus_closed = true;\n',
     '    autofocus_empty(dom);\n', CASES_F2B),
    ('af-owed-when-closed', FOCUS_C,
     '    return dom != NULL && !dom->autofocus_closed && dom->nautofocus > 0 && d_delivery_active(dom);\n',
     '    return dom != NULL && dom->nautofocus > 0 && d_delivery_active(dom);\n', CASES_F2B),
    # Owed only where the flush's door is open, so a share that cannot be
    # flushed is not a reason to ask for frame after frame.
    ('af-owed-door-closed', FOCUS_C,
     '    return dom != NULL && !dom->autofocus_closed && dom->nautofocus > 0 && d_delivery_active(dom);\n',
     '    return dom != NULL && !dom->autofocus_closed && dom->nautofocus > 0;\n', CASES_F2B),
    ('af-task-ring-after-press', FOCUS_C,
     '    return steps(dom, ctx, arg, !dom->focus_pointer, outcome);\n',
     '    return steps(dom, ctx, arg, true, outcome);\n', CASES_F2B),
    ('af-flush-gone-candidate', FOCUS_C,
     '        target = d_in_window_tree(dom, at) ? focus_target(dom, at, false) : NULL;\n',
     '        target = focus_target(dom, at, false);\n', CASES_F2B),
    ('af-flush-no-pass-over', FOCUS_C,
     '    while (dom->nautofocus > 0 && target == NULL) {\n',
     '    if (dom->nautofocus > 0 && target == NULL) {\n', CASES_F2B),
    ('af-flush-target-unheld', FOCUS_C,
     '        if (target != NULL) os64_html_hold(dom->document, target);\n',
     '', CASES_F2B),
    ('af-flush-took-unsaid', FOCUS_C,
     '    if (target == NULL) return outcome->status;\n    if (took != NULL) *took = true;\n',
     '    if (target == NULL) return outcome->status;\n', CASES_F2B),
    ('af-flush-share-kept', FOCUS_C,
     '    if (took != NULL) *took = true;\n    autofocus_empty(dom);\n',
     '    if (took != NULL) *took = true;\n', CASES_F2B),
    ('af-drain-share-open', FOCUS_C,
     '    dom->focus_removed = false;\n    os64_dom_autofocus_close(dom);\n',
     '    dom->focus_removed = false;\n', CASES_F2B),
    ('af-binding-no-gather', CORE,
     '        d_mutation_start(dom);\n        d_focus_gather(dom);\n',
     '        d_mutation_start(dom);\n', CASES_F2B),
    # The window's flush (autofocus_steps) and its processed flag.
    ('af-steps-flag-ignored', YONDER,
     '    if (g.page.autofocus_processed || focus_page() != &g.page || g.page.targeted ||\n',
     '    if (focus_page() != &g.page || g.page.targeted ||\n', CASES_F2B),
    ('af-steps-focus-in-frame-ignored', YONDER,
     '    if (g.page.autofocus_processed || focus_page() != &g.page || g.page.targeted ||\n',
     '    if (g.page.autofocus_processed || g.page.targeted ||\n', CASES_F2B),
    ('af-steps-root-target-ignored', YONDER,
     '    if (g.page.autofocus_processed || focus_page() != &g.page || g.page.targeted ||\n',
     '    if (g.page.autofocus_processed || focus_page() != &g.page ||\n', CASES_F2B),
    ('af-steps-root-focus-ignored', YONDER,
     '        (yonder_scripts_focused(root, &focused) && focused != NULL)) {\n        autofocus_done();',
     '        (false && focused != NULL)) {\n        autofocus_done();', CASES_F2B),
    ('af-steps-asked-with-nothing-owed', YONDER,
     '    if (!autofocus_owed())\n        return false;\n    const os64_html_node_t *focused = NULL;',
     '    const os64_html_node_t *focused = NULL;', CASES_F2B),
    ('af-steps-refused-not-dropped', YONDER,
     '        if (autofocus_refused(c)) {\n            yonder_scripts_autofocus_drop(share);',
     '        if (autofocus_refused(c)) {\n            yonder_scripts_autofocus_close(share);', CASES_F2B),
    ('af-steps-refusal-ignored', YONDER,
     '        if (autofocus_refused(c)) {\n',
     '        if (false && autofocus_refused(c)) {\n', CASES_F2B),
    ('af-steps-took-no-flag', YONDER,
     '    if (took && g.page.scripts == root)\n        autofocus_done();',
     '    if (false && took && g.page.scripts == root)\n        autofocus_done();', CASES_F2B),
    ('af-refused-origin-ignored', YONDER,
     '        if (!way_origin_same(&own, &above))\n            return true;\n',
     '        (void)way_origin_same;\n', CASES_F2B),
    ('af-refused-origin-parent-only', YONDER,
     '    for (Page *p = c->parent; p != NULL; p = p->parent) {\n        page_origin(p, &above);',
     '    for (Page *p = c->parent; p != NULL; p = NULL) {\n        page_origin(p, &above);', CASES_F2B),
    ('af-refused-target-ignored', YONDER,
     '        if (p->targeted)\n            return true;\n    return false;',
     '        if (p->targeted && 0)\n            return true;\n    return false;', CASES_F2B),
    ('af-refused-target-own-only', YONDER,
     '    for (const Page *p = c; p->parent != NULL; p = p->parent)\n        if (p->targeted)',
     '    for (const Page *p = c; p != NULL; p = NULL)\n        if (p->targeted)', CASES_F2B),
    ('af-done-no-flag', YONDER,
     '    g.page.autofocus_processed = true;\n    yonder_scripts_autofocus_close(g.page.scripts);',
     '    yonder_scripts_autofocus_close(g.page.scripts);', CASES_F2B),
    ('af-done-root-open', YONDER,
     '    g.page.autofocus_processed = true;\n    yonder_scripts_autofocus_close(g.page.scripts);',
     '    g.page.autofocus_processed = true;', CASES_F2B),
    ('af-done-frames-open', YONDER,
     '        yonder_scripts_autofocus_close(frame_share(c));\n}',
     '        (void)frame_share(c);\n}', CASES_F2B),
    ('af-owed-root-alone', YONDER,
     '        if (yonder_scripts_autofocus_owed(frame_share(c)))\n            return true;\n    return false;',
     '        (void)frame_share(c);\n    return false;', CASES_F2B),
    ('af-share-of-another-root', YONDER,
     '    return f != NULL && yonder_frame_serves(f) && yonder_frame_root(f) == g.page.scripts ? yonder_frame_member(f)\n',
     '    return f != NULL && yonder_frame_serves(f) ? yonder_frame_member(f)\n', CASES_F2B),
    # What asks for the frame autofocus's flush and the focus step run in
    # (focus_frame_due, FOCUS.md § 4's table of askers), heard by the
    # "frame asked for" cases, whose frames open only when the window asks:
    # one asking too little leaves a candidate unfocused or a field focused,
    # one asking too much fails their idle look.
    ('ffd-not-in-plan', YONDER,
     '    uint64_t due = focus_frame_due(), next;\n',
     '    uint64_t due = ((void)focus_frame_due, YONDER_NEVER), next;\n', CASES_F2B),
    ('ffd-asks-with-scripts-off', YONDER,
     '    if (!g.scripts_on || g.covered || g.page.scripts == NULL || g.page.tree == NULL || page_rebuild_owed(&g.page))\n',
     '    if (g.covered || g.page.scripts == NULL || g.page.tree == NULL || page_rebuild_owed(&g.page))\n', CASES_F2B),
    ('ffd-asks-while-covered', YONDER,
     '    if (!g.scripts_on || g.covered || g.page.scripts == NULL || g.page.tree == NULL || page_rebuild_owed(&g.page))\n',
     '    if (!g.scripts_on || g.page.scripts == NULL || g.page.tree == NULL || page_rebuild_owed(&g.page))\n', CASES_F2B),
    ('ffd-asks-with-no-binding', YONDER,
     '    if (!g.scripts_on || g.covered || g.page.scripts == NULL || g.page.tree == NULL || page_rebuild_owed(&g.page))\n',
     '    if (!g.scripts_on || g.covered || g.page.tree == NULL || page_rebuild_owed(&g.page))\n', CASES_F2B),
    ('ffd-asks-with-no-tree', YONDER,
     '    if (!g.scripts_on || g.covered || g.page.scripts == NULL || g.page.tree == NULL || page_rebuild_owed(&g.page))\n',
     '    if (!g.scripts_on || g.covered || g.page.scripts == NULL || page_rebuild_owed(&g.page))\n', CASES_F2B),
    ('ffd-asks-while-rebuild-owed', YONDER,
     '    if (!g.scripts_on || g.covered || g.page.scripts == NULL || g.page.tree == NULL || page_rebuild_owed(&g.page))\n',
     '    if (!g.scripts_on || g.covered || g.page.scripts == NULL || g.page.tree == NULL)\n', CASES_F2B),
    ('ffd-autofocus-after-processed', YONDER,
     '    if (!g.page.autofocus_processed && autofocus_owed())\n        return 0;\n',
     '    if (autofocus_owed())\n        return 0;\n', CASES_F2B),
    ('ffd-autofocus-unasked', YONDER,
     '    if (!g.page.autofocus_processed && autofocus_owed())\n        return 0;\n',
     '', CASES_F2B),
    ('ffd-root-step-unasked', YONDER,
     '    if (yonder_scripts_focus_step_owed(g.page.scripts))\n        return 0;\n',
     '', CASES_F2B),
    ('ffd-frames-step-unasked', YONDER,
     '        if (yonder_scripts_focus_step_owed(frame_share(c)))\n            return 0;\n',
     '        (void)c;\n', CASES_F2B),
    ('ffd-always-due', YONDER,
     '            return 0;\n    return YONDER_NEVER;\n}\n\n// The tree\'s flush is done',
     '            return 0;\n    return 0;\n}\n\n// The tree\'s flush is done', CASES_F2B),
    # The focus step's own tests, asked without judging
    # (os64_dom_focus_step_owed) and through a live host.
    ('fso-door-ignored', FOCUS_C,
     '    if (dom == NULL || !d_delivery_active(dom)) return false;\n    if (dom->focus_removed) return true;\n',
     '    if (dom == NULL) return false;\n    if (dom->focus_removed) return true;\n', CASES_F2B),
    ('fso-removal-unowed', FOCUS_C,
     '    if (dom->focus_removed) return true;\n    if (dom->focused == NULL) return false;\n',
     '    if (dom->focused == NULL) return false;\n', CASES_F2B),
    ('fso-nothing-focused-owed', FOCUS_C,
     '    if (dom->focus_removed) return true;\n    if (dom->focused == NULL) return false;\n',
     '    if (dom->focus_removed) return true;\n', CASES_F2B),
    ('fso-nothing-focused-always', FOCUS_C,
     '    if (dom->focus_removed) return true;\n    if (dom->focused == NULL) return false;\n',
     '    if (dom->focus_removed) return true;\n    if (dom->focused == NULL) return true;\n', CASES_F2B),
    ('fso-version-unowed', FOCUS_C,
     '    if (os64_html_version_beyond_focus(dom->document) != dom->focus_step_version) return true;\n    uint64_t style;\n',
     '    uint64_t style;\n', CASES_F2B),
    ('fso-style-unowed', FOCUS_C,
     '    return style_now(dom, &style) && (!dom->focus_step_judged || style != dom->focus_step_style);\n',
     '    return style_now(dom, &style) && !dom->focus_step_judged;\n', CASES_F2B),
    ('fso-unjudged-unowed', FOCUS_C,
     '    return style_now(dom, &style) && (!dom->focus_step_judged || style != dom->focus_step_style);\n',
     '    return style_now(dom, &style) && style != dom->focus_step_style;\n', CASES_F2B),
    ('sfo-dead-asks', SCRIPTS,
     '    return s != NULL && !s->dead && s->dom != NULL && os64_dom_focus_step_owed(s->dom);\n',
     '    return s != NULL && s->dom != NULL && os64_dom_focus_step_owed(s->dom);\n', CASES_F2B),
    # The binding a page with no script is given for its candidates.
    ('af-bind-not-made', YONDER,
     '    autofocus_bind(g.stream.scripts, doc);\n',
     '    (void)autofocus_bind;\n    (void)doc;\n', CASES_F2B),
    ('af-bind-not-kept', YONDER,
     '    if (host != NULL && yonder_scripts_binding(host) == NULL && yonder_scripts_autofocus_kept(host) &&\n',
     '    if (host != NULL && yonder_scripts_binding(host) == NULL &&\n', CASES_F2B),
    ('af-bind-without-a-candidate', YONDER,
     '    if (host != NULL && yonder_scripts_binding(host) == NULL && yonder_scripts_autofocus_kept(host) &&\n'
     '        doc_has_autofocus(doc))\n',
     '    if (host != NULL && yonder_scripts_binding(host) == NULL && yonder_scripts_autofocus_kept(host) &&\n'
     '        (doc_has_autofocus(doc) || 1))\n',
     CASES_F2B),
    ('af-kept-modern-only', SCRIPTS,
     '    return s != NULL && (s->options.modern || s->options.frames);\n',
     '    return s != NULL && s->options.modern;\n', CASES_F2B),
    ('af-has-autofocus-root-only', YONDER,
     '    for (const os64_html_node_t *at = root; at != NULL; at = os64_html_shadow_including_next(root, at))\n'
     '        if (at->kind == OS64_HTML_ELEMENT && os64_html_attr_ns(at, NULL, "autofocus") != NULL)',
     '    for (const os64_html_node_t *at = root; at != NULL; at = NULL)\n'
     '        if (at->kind == OS64_HTML_ELEMENT && os64_html_attr_ns(at, NULL, "autofocus") != NULL)', CASES_F2B),
    ('af-frame-no-join', YONDER,
     '        !page_root(c)->frames_departed && doc_has_autofocus(page_doc(c)))\n        (void)frame_join(c);',
     '        !page_root(c)->frames_departed && doc_has_autofocus(page_doc(c)))\n        (void)c;', CASES_F2B),
    ('af-stream-finished-unnamed', YONDER,
     '    g.stream.finished = doc;\n',
     '', CASES_F2B),
    ('af-arriving-not-finished', FRAMES,
     '    if (g.stream.active && g.stream.finished != NULL)\n        return g.stream.finished;\n',
     '', CASES_F2B),
    # The target element (page_target) and each way a fragment changes.
    ('target-not-set', YONDER,
     '    p->targeted = *node != NULL;\n    return reason;',
     '    return reason;', CASES_F2B),
    ('target-node-kept-on-failure', YONDER,
     '    if (reason != OS64_PAGE_REASON_OK)\n        *node = NULL;\n    p->targeted',
     '    p->targeted', CASES_F2B),
    ('target-frame-model-unmade', YONDER,
     '    os64_page_reason_t reason = p->parent != NULL && !frame_model(p)\n'
     '                                    ? OS64_PAGE_REASON_NO_MEMORY\n'
     '                                    : os64_page_resolve_fragment(page_model(p), name, node);',
     '    os64_page_reason_t reason = os64_page_resolve_fragment(page_model(p), name, node);', CASES_F2B),
    ('target-frame-unowed-asked', YONDER,
     '    const os64_html_node_t *node;\n    if (c->frame_fragment_owed)\n        (void)page_target(c, c->frame_fragment, &node);',
     '    const os64_html_node_t *node;\n    (void)page_target(c, c->frame_fragment, &node);', CASES_F2B),
    ('target-frame-parse-end', YONDER,
     '    if (c->frame_fragment_owed)\n        frame_targeted(c);\n    if (c->frame_host == NULL',
     '    if (c->frame_host == NULL', CASES_F2B),
    ('target-frame-fragment-go', YONDER,
     '    if (c->frame_fragment_owed)\n        frame_targeted(c);\n    else\n        c->targeted = false;\n',
     '', CASES_F2B),
    ('target-frame-fragment-too-long-kept', YONDER,
     '    if (c->frame_fragment_owed)\n        frame_targeted(c);\n    else\n        c->targeted = false;\n',
     '    if (c->frame_fragment_owed)\n        frame_targeted(c);\n', CASES_F2B),
    ('target-frame-leave-kept', YONDER,
     '    c->frame_fragment_owed = false;\n    c->targeted = false;\n    sheets_free(c);',
     '    c->frame_fragment_owed = false;\n    sheets_free(c);', CASES_F2B),
    ('target-frame-scroll-unjudged', YONDER,
     '    if (page_target(c, c->frame_fragment, &node) == OS64_PAGE_REASON_OK && page_reveal(c, node, c->laid_width, &to))',
     '    if (os64_page_resolve_fragment(page_model(c), c->frame_fragment, &node) == OS64_PAGE_REASON_OK &&\n'
     '        page_reveal(c, node, c->laid_width, &to))', CASES_F2B),
    ('target-arrival-unjudged', YONDER,
     '    os64_page_reason_t reason = page_target(&g.page, name, &node);\n    if (reason != OS64_PAGE_REASON_OK) {',
     '    os64_page_reason_t reason = os64_page_resolve_fragment(page_model(&g.page), name, &node);\n'
     '    if (reason != OS64_PAGE_REASON_OK) {', CASES_F2B),
    ('target-fragment-navigation-unjudged', YONDER,
     '    if (page_target(&g.page, name, &node) == OS64_PAGE_REASON_OK)\n        scroll_to_node(node);',
     '    if (os64_page_resolve_fragment(page_model(&g.page), name, &node) == OS64_PAGE_REASON_OK)\n'
     '        scroll_to_node(node);', CASES_F2B),
    ('target-traversal-unjudged', YONDER,
     '    (void)page_target(&g.page, g.page.way.url + hash + (g.page.way.url[hash] == \'#\'), &named);\n',
     '    (void)named, (void)hash;\n', CASES_F2B),
    ('target-traversal-hash-kept', YONDER,
     '    (void)page_target(&g.page, g.page.way.url + hash + (g.page.way.url[hash] == \'#\'), &named);\n',
     '    (void)page_target(&g.page, g.page.way.url + hash, &named);\n', CASES_F2B),
    # The focus a turn asked for, carried to the window before its update
    # steps (focus_asks_now).
    ('asks-now-not-run', YONDER,
     '    if (focus_asks_now(clock)) {\n',
     '    if ((void)focus_asks_now, false) {\n', CASES_F2B),
    ('asks-now-report-not-waited', YONDER,
     '        if (g.asks[i].what == OS64_DOM_ACTIVATE_REPORT)\n            return false;\n    int32_t kept = 0;',
     '        if (g.asks[i].what == OS64_DOM_ACTIVATE_REPORT && 0)\n            return false;\n    int32_t kept = 0;',
     CASES_F2B),
    ('asks-now-any-kind', YONDER,
     '        bool focus = g.asks[i].what == OS64_DOM_ACTIVATE_FOCUS || g.asks[i].what == OS64_DOM_ACTIVATE_BLUR;\n'
     '        Page *ap = focus ? shown_page_of_doc(g.asks[i].doc) : NULL;',
     '        Page *ap = shown_page_of_doc(g.asks[i].doc);', CASES_F2B),
    ('asks-now-root-page', YONDER,
     '        Page *ap = focus ? shown_page_of_doc(g.asks[i].doc) : NULL;',
     '        Page *ap = focus ? &g.page : NULL;', CASES_F2B),
    ('asks-now-unreleased', YONDER,
     '        focus_to_dom(ap, g.asks[i].what == OS64_DOM_ACTIVATE_FOCUS);\n        os64_html_release(g.asks[i].doc, g.asks[i].node);\n    }\n    g.nasks = kept;',
     '        focus_to_dom(ap, g.asks[i].what == OS64_DOM_ACTIVATE_FOCUS);\n    }\n    g.nasks = kept;', CASES_F2B),
    ('asks-now-inputs-wait', YONDER,
     '    if (g.ninputs == 0)\n        return false;\n    inputs_run();\n    pass_after_task(clock);',
     '    (void)clock;\n    return false;', CASES_F2B),
    ('asks-now-page-taken-unasked', YONDER,
     '        ran = true;\n        if (page_doc(&g.page) != doc || g.page.scripts == NULL)\n            return true;\n    }\n'
     '    if (framing && yonder_scripts_web_animations_next',
     '        ran = true;\n    }\n    if (framing && yonder_scripts_web_animations_next', CASES_F2B),
    # The widget a focus at load waited for takes the keyboard (34fa1999c).
    ('handoff-none', YONDER,
     '        yonder_scripts_focused(page_host(fw->page), &focused) && focused == fw->node)\n        focus_to_dom(fw->page, false);',
     '        yonder_scripts_focused(page_host(fw->page), &focused) && focused == fw->node)\n        (void)0;', CASES_F2B),
    ('handoff-while-hidden', YONDER,
     '    if (!hidden && g.ui.focus != fw->w && scripts_live() && fw->page == focus_page() &&\n',
     '    if (g.ui.focus != fw->w && scripts_live() && fw->page == focus_page() &&\n', CASES_F2B),
    ('handoff-another-page', YONDER,
     '    if (!hidden && g.ui.focus != fw->w && scripts_live() && fw->page == focus_page() &&\n',
     '    if (!hidden && g.ui.focus != fw->w && scripts_live() &&\n', CASES_F2B),
    ('handoff-any-node', YONDER,
     '        yonder_scripts_focused(page_host(fw->page), &focused) && focused == fw->node)\n        focus_to_dom(fw->page, false);',
     '        yonder_scripts_focused(page_host(fw->page), &focused) && focused != NULL)\n        focus_to_dom(fw->page, false);', CASES_F2B),
    ('handoff-already-focused', YONDER,
     '    if (!hidden && g.ui.focus != fw->w && scripts_live() && fw->page == focus_page() &&\n',
     '    if (!hidden && scripts_live() && fw->page == focus_page() &&\n', CASES_F2B),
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
