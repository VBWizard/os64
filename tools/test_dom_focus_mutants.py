#!/usr/bin/env python3
"""One deliberate break at a time to libdom's focus (FOCUS.md F1: focus.c's
steps and what is focusable, the label's activation in window.c, the click
a label forwards and the focus events' handler attributes in event.c,
activeElement in document.c; F2: the state bits, FOCUS_VISIBLE's rule and
focus()'s options, the window's focus, and the removal fixup, whose
outermost-pop call is custom.c's), against the DOM
host's focus cases (--focus): a mutant is CAUGHT when it fails, MISSED when it passes,
which means a test is missing and gets written. A build failure is neither.
Each verdict names the first case that failed.

The shape is test_yonder_frames_input_mutants.py's: each mutant is applied
to the tree's copy of its file, the part is run in both DOM profiles, and
the file is put back from the bytes read before the change, checked byte
for byte, whatever happens. A rule kept in two places of one file is broken
by a tuple of olds and a tuple of news, applied in order. Run it through
tools/mutants_parallel.py, never beside another harness that edits the
same tree; the per-mutant logs are in --logs.
"""
import argparse
import pathlib
import re
import subprocess
import sys

parser = argparse.ArgumentParser()
parser.add_argument('--logs', type=pathlib.Path, default=pathlib.Path('/tmp/dom-focus-mutants'))
parser.add_argument('--only', help='run the mutants whose name contains this')
args = parser.parse_args()
root = pathlib.Path(__file__).resolve().parent.parent
args.logs.mkdir(parents=True, exist_ok=True)

FOCUS = 'userland/libdom/focus.c'
WINDOW = 'userland/libdom/window.c'
EVENT = 'userland/libdom/event.c'
DOCUMENT = 'userland/libdom/document.c'
CUSTOM = 'userland/libdom/custom.c'
MIXIN = 'userland/libdom/mixin.c'
CHAIN = 'userland/libdom/state_chain.c'
CASES = 'bash tools/test_dom_host.sh --focus'

# (name, file, old, new, harness). Each breaks one rule F1 or F2 keeps;
# none supplies a replacement expectation.
mutants = [
    # What is focusable (FOCUS.md § 2).
    ('focusable-hidden-input', FOCUS,
     '        return type == NULL || !os64_streq_nocase(type->value, "hidden");\n',
     '        return (void)type, true;\n', CASES),
    ('focusable-link-without-href', FOCUS,
     '    case OS64_HTML_TAG_A: case OS64_HTML_TAG_AREA: return os64_html_attr_ns(node, NULL, "href") != NULL;\n',
     '    case OS64_HTML_TAG_A: case OS64_HTML_TAG_AREA: return true;\n', CASES),
    ('focusable-any-summary', FOCUS,
     '    case OS64_HTML_TAG_SUMMARY: return details_summary(node);\n',
     '    case OS64_HTML_TAG_SUMMARY: return true;\n', CASES),
    ('focusable-media-without-controls', FOCUS,
     '    case OS64_HTML_TAG_AUDIO: case OS64_HTML_TAG_VIDEO: return os64_html_attr_ns(node, NULL, "controls") != NULL;\n',
     '    case OS64_HTML_TAG_AUDIO: case OS64_HTML_TAG_VIDEO: return true;\n', CASES),
    ('focusable-tabindex-ignored', FOCUS,
     '    if (tabindex != NULL && d_parse_integer(tabindex->value, &index)) return true;\n',
     '    if (tabindex != NULL && d_parse_integer(tabindex->value, &index) && 0) return true;\n', CASES),
    ('focusable-editable-child', FOCUS,
     '    return editable_state(node) == 1 && !editable(node->parent);\n',
     '    return editable_state(node) == 1 && (editable(node->parent) || true);\n', CASES),
    ('focusable-plaintext-only-ignored', FOCUS,
     ' || os64_streq_nocase(a->value, "plaintext-only"))\n',
     ')\n', CASES),
    # Editability is inherited up the node tree (Chrome's f16 E1 to E11).
    ('editable-reads-the-parent-alone', FOCUS,
     '        if (state >= 0) return state == 1;\n',
     '        return state == 1;\n', CASES),
    ('editable-false-inherits', FOCUS,
     '    return os64_streq_nocase(a->value, "false") ? 0 : -1;\n',
     '    return -1;\n', CASES),
    ('editable-unknown-is-false', FOCUS,
     '    return os64_streq_nocase(a->value, "false") ? 0 : -1;\n',
     '    return 0;\n', CASES),
    ('editable-empty-is-not-true', FOCUS,
     "    if (a->value[0] == '\\0' || os64_streq_nocase(a->value, \"true\")",
     '    if (os64_streq_nocase(a->value, "true")', CASES),
    ('editable-svg-counts', FOCUS,
     '    if (node->ns != OS64_HTML_NS_HTML) return -1;\n',
     '', CASES),
    ('editable-climbs-into-the-host', FOCUS,
     '    for (; node != NULL && node->kind == OS64_HTML_ELEMENT; node = node->parent) {\n',
     '    for (; node != NULL; node = node->kind == OS64_HTML_ELEMENT ? node->parent : os64_html_shadow_including_parent(node)) {\n'
     '        if (node->kind != OS64_HTML_ELEMENT) continue;\n', CASES),
    ('focusable-svg-link-refused', FOCUS,
     '        return node->name != NULL && os64_streq(node->name, "a") &&\n',
     '        return false && node->name != NULL && os64_streq(node->name, "a") &&\n', CASES),
    ('focusable-inert-ignored', FOCUS,
     '        if (up->ns == OS64_HTML_NS_HTML && os64_html_attr_ns(up, NULL, "inert") != NULL) return true;\n',
     '', CASES),
    ('focusable-closed-details-ignored', FOCUS,
     '        if (up != node && html_named(up, OS64_HTML_TAG_DETAILS) && below->parent == up &&\n',
     '        if (0 && up != node && html_named(up, OS64_HTML_TAG_DETAILS) && below->parent == up &&\n', CASES),
    ('focusable-closed-details-hides-summary', FOCUS,
     '            !(html_named(below, OS64_HTML_TAG_SUMMARY) && details_summary(below)))\n',
     '            true)\n', CASES),
    ('focusable-script-ignores-style', FOCUS,
     '           !shut_away(dom->document, node) && (person || shown_area(dom, node));\n',
     '           !shut_away(dom->document, node) && (person || true || shown_area(dom, node));\n', CASES),
    ('focusable-disabled', FOCUS,
     '           focusable_kind(node) && (html_named(node, OS64_HTML_TAG_FIELDSET) || !d_control_disabled(node)) &&\n',
     '           focusable_kind(node) &&\n', CASES),
    ('focusable-disabled-fieldset-refused', FOCUS,
     '           focusable_kind(node) && (html_named(node, OS64_HTML_TAG_FIELDSET) || !d_control_disabled(node)) &&\n',
     '           focusable_kind(node) && !d_control_disabled(node) &&\n', CASES),
    # An area is its picture's (Chrome's f16 A1 to A15).
    ('area-asks-its-own-box', FOCUS,
     '    if (html_named(node, OS64_HTML_TAG_AREA)) {\n',
     '    if (0 && html_named(node, OS64_HTML_TAG_AREA)) {\n', CASES),
    ('area-picture-hidden-ignored', FOCUS,
     '        return image != NULL && !shut_away(dom->document, image) && shown(dom, image);\n',
     '        return image != NULL && !shut_away(dom->document, image);\n', CASES),
    ('area-picture-inert-ignored', FOCUS,
     '        return image != NULL && !shut_away(dom->document, image) && shown(dom, image);\n',
     '        return image != NULL && shown(dom, image);\n', CASES),
    ('area-map-name-folds-case', FOCUS,
     '        if ((name != NULL && os64_streq(use->value + 1, name->value)) ||\n',
     '        if ((name != NULL && os64_streq_nocase(use->value + 1, name->value)) ||\n', CASES),
    ('area-map-id-ignored', FOCUS,
     '            (id != NULL && os64_streq(use->value + 1, id->value)))\n',
     '            (id != NULL && false))\n', CASES),
    ('area-object-carries-a-map', FOCUS,
     '        if (!html_named(at, OS64_HTML_TAG_IMG)) continue;\n',
     '        if (!html_named(at, OS64_HTML_TAG_IMG) && !html_named(at, OS64_HTML_TAG_OBJECT)) continue;\n', CASES),
    ('area-last-picture-decides', FOCUS,
     ('    const os64_html_node_t *root = doc->document;\n',
      '            return at;\n    }\n    return NULL;\n}\n'),
     ('    const os64_html_node_t *root = doc->document, *found = NULL;\n',
      '            found = at;\n    }\n    return found;\n}\n'), CASES),
    # Canvas fallback is its canvas's (f16 F1).
    ('canvas-fallback-refused', FOCUS,
     '        if (html_named(up, OS64_HTML_TAG_CANVAS)) return shown(dom, up);\n',
     '        if (0 && html_named(up, OS64_HTML_TAG_CANVAS)) return shown(dom, up);\n', CASES),
    ('canvas-fallback-ignores-the-canvas', FOCUS,
     '        if (html_named(up, OS64_HTML_TAG_CANVAS)) return shown(dom, up);\n',
     '        if (html_named(up, OS64_HTML_TAG_CANVAS)) return true;\n', CASES),
    # Inertness is the flat tree's (Chrome's f12).
    ('inert-climbs-the-light-tree', FOCUS,
     '    return flat != NULL ? flat : os64_html_shadow_including_parent(node);\n',
     '    return (void)flat, os64_html_shadow_including_parent(node);\n', CASES),
    ('inert-climb-stops-off-the-flat-tree', FOCUS,
     '    return flat != NULL ? flat : os64_html_shadow_including_parent(node);\n',
     '    return flat;\n', CASES),
    ('focusable-outside-window-tree', FOCUS,
     '    return node != NULL && node->kind == OS64_HTML_ELEMENT && d_in_window_tree(dom, node) &&\n',
     '    return node != NULL && node->kind == OS64_HTML_ELEMENT &&\n', CASES),
    # delegate()'s own test of the flag repeats its callers', so breaking it
    # changes nothing; the callers' are the rule.
    ('plain-root-delegates', FOCUS,
     '    if (node->shadow_root != NULL && (node->shadow_root->shadow & OS64_HTML_SHADOW_DELEGATES_FOCUS) != 0) {\n',
     '    if (node->shadow_root != NULL) {\n', CASES),
    # HTML's focus delegate (Chrome's f13 and f14).
    ('delegate-walks-into-shadow-roots', FOCUS,
     '    if (n->first_child != NULL) return n->first_child;\n',
     '    if (n->shadow_root != NULL) return n->shadow_root;\n'
     '    if (n->first_child != NULL) return n->first_child;\n', CASES),
    ('delegate-plain-host-not-itself', FOCUS,
     '    if (node->shadow_root != NULL && (node->shadow_root->shadow & OS64_HTML_SHADOW_DELEGATES_FOCUS) != 0)\n'
     '        return delegate(dom, node);\n    return d_focusable',
     '    if (node->shadow_root != NULL)\n'
     '        return delegate(dom, node);\n    return d_focusable', CASES),
    ('delegate-no-autofocus-step', FOCUS,
     '        if (at->kind != OS64_HTML_ELEMENT || os64_html_attr_ns(at, NULL, "autofocus") == NULL) continue;\n'
     '        const os64_html_node_t *area = focusable_area(dom, at);\n',
     '        if (at->kind != OS64_HTML_ELEMENT || os64_html_attr_ns(at, NULL, "autofocus") == NULL || 1) continue;\n'
     '        const os64_html_node_t *area = focusable_area(dom, at);\n',
     CASES),
    ('delegate-nested-delegate-ignored', FOCUS,
     '    if (node->kind != OS64_HTML_ELEMENT) return NULL;\n'
     '    if (node->shadow_root != NULL && (node->shadow_root->shadow & OS64_HTML_SHADOW_DELEGATES_FOCUS) != 0)\n'
     '        return delegate(dom, node);\n    return d_focusable',
     '    if (node->kind != OS64_HTML_ELEMENT) return NULL;\n    return d_focusable', CASES),
    # A person's press skips the rendered test for the element it hit alone
    # (Chrome's f15).
    ('delegate-takes-the-press-skip', FOCUS,
     '    return d_focusable(dom, node, false) ? node : NULL;\n}\n\n/* HTML\'s focus delegate',
     '    return d_focusable(dom, node, true) ? node : NULL;\n}\n\n/* HTML\'s focus delegate', CASES),
    ('contents-box-focusable', FOCUS,
     '(facts.rendered && facts.visible && facts.display != OS64_DOM_TEXT_CONTENTS);',
     '(facts.rendered && facts.visible);', CASES),
    ('press-climb-skips-for-ancestors', FOCUS,
     '            target = focus_target(dom, at, at == node);\n',
     '            target = focus_target(dom, at, true);\n', CASES),
    ('press-hit-asked', FOCUS,
     '            target = focus_target(dom, at, at == node);\n',
     '            target = focus_target(dom, at, false);\n', CASES),
    ('delegating-host-moves-a-focus-inside', FOCUS,
     '        if (now != NULL && os64_html_retarget(now, node) == node && now != node) return now;\n',
     '        (void)now;\n', CASES),
    # The focused element and the steps (FOCUS.md §§ 1 and 5).
    ('focus-now-keeps-the-removed', FOCUS,
     '    if (dom->focused != NULL && !d_in_window_tree(dom, dom->focused)) {\n',
     '    if (0 && dom->focused != NULL && !d_in_window_tree(dom, dom->focused)) {\n', CASES),
    ('steps-run-for-the-focused', FOCUS,
     '    if (target == old) return 0;\n',
     '', CASES),
    ('steps-hold-nothing', FOCUS,
     ('    if (old != NULL) os64_html_hold(dom->document, old);\n'
      '    if (target != NULL) os64_html_hold(dom->document, target);\n',
      '    if (target != NULL) os64_html_release(dom->document, target);\n'
      '    if (old != NULL) os64_html_release(dom->document, old);\n'),
     ('', ''), CASES),
    ('steps-active-element-old-in-blur', FOCUS,
     '        focus_set(dom, NULL);\n        focus_bits(dom, old, false);\n',
     '        focus_bits(dom, old, false);\n', CASES),
    ('steps-no-change', FOCUS,
     '        if (commit(dom, old, true))\n',
     '        if (((void)commit(dom, old, true), 0))\n', CASES),
    ('steps-blur-names-nothing', FOCUS,
     'old, "blur", false, target, outcome);\n',
     'old, "blur", false, NULL, outcome);\n', CASES),
    ('steps-blur-bubbles', FOCUS,
     'old, "blur", false, target,',
     'old, "blur", true, target,', CASES),
    ('steps-focusout-names-the-abandoned', FOCUS,
     'moved ? NULL : target, outcome);\n',
     'target, outcome);\n', CASES),
    ('steps-focusout-does-not-bubble', FOCUS,
     'old, "focusout", true,',
     'old, "focusout", false,', CASES),
    ('steps-abandon-ignored', FOCUS,
     '    if (result == 0 && !moved && target != NULL) result = steps_to(dom, ctx, old, target, visible, outcome);\n',
     '    if (result == 0 && target != NULL) result = steps_to(dom, ctx, old, target, visible, outcome);\n', CASES),
    ('steps-no-blur-ask', FOCUS,
     '        if (!moved && target == NULL) ask(dom, old, OS64_DOM_ACTIVATE_BLUR);\n',
     '', CASES),
    ('steps-to-a-removed-target', FOCUS,
     '    if (!d_in_window_tree(dom, target)) {\n        within_move(dom, NULL);\n',
     '    if (0) {\n        within_move(dom, NULL);\n', CASES),
    ('steps-focus-names-nothing', FOCUS,
     'target, "focus", false, old, outcome);\n',
     'target, "focus", false, NULL, outcome);\n', CASES),
    ('steps-focusin-after-a-move', FOCUS,
     '    if (result == 0 && d_focus_now(dom) == target)\n        result = fire_focus(dom, ctx, target, "focusin"',
     '    if (result == 0)\n        result = fire_focus(dom, ctx, target, "focusin"', CASES),
    ('steps-focusin-does-not-bubble', FOCUS,
     'target, "focusin", true,',
     'target, "focusin", false,', CASES),
    # The state bits (FOCUS.md § 6) and FOCUS_VISIBLE's rule.
    ('bits-never-focus', FOCUS,
     '    bool lit = on && !away && !html_named(node, OS64_HTML_TAG_IFRAME);\n',
     '    bool lit = false && on && !away;\n', CASES),
    ('bits-visible-always', FOCUS,
     '(visible ? OS64_HTML_STATE_FOCUS_VISIBLE : 0)',
     '((void)visible, OS64_HTML_STATE_FOCUS_VISIBLE)', CASES),
    ('bits-iframe-lit', FOCUS,
     '    bool lit = on && !away && !html_named(node, OS64_HTML_TAG_IFRAME);\n',
     '    bool lit = on && !away;\n', CASES),
    ('bits-window-ignored', FOCUS,
     '    bool lit = on && !away && !html_named(node, OS64_HTML_TAG_IFRAME);\n',
     '    bool lit = on && !html_named(node, OS64_HTML_TAG_IFRAME);\n    (void)away;\n', CASES),
    ('bits-no-host-focus', FOCUS,
     '        d_state_write(h, lit ? OS64_HTML_STATE_FOCUS : 0, lit ? 0 : OS64_HTML_STATE_FOCUS);\n',
     '        d_state_write(h, 0, OS64_HTML_STATE_FOCUS);\n', CASES),
    ('within-common-cleared', CHAIN,
     '    for (size_t k = 0; k < i; k++) {\n        bool kept = false;\n',
     '    for (size_t k = 0; k < c->n; k++) {\n        bool kept = false;\n', CASES),
    ('within-never-set', CHAIN,
     '    for (size_t k = 0; k < j; k++) {\n        d_state_write(now[k], c->bit, 0);\n',
     '    for (size_t k = 0; k < j; k++) {\n', CASES),
    ('step3-old-keeps-its-bits', FOCUS,
     '        focus_set(dom, NULL);\n        focus_bits(dom, old, false);\n',
     '        focus_set(dom, NULL);\n', CASES),
    ('step3-chain-cleared-to-the-root', FOCUS,
     '        within_move(dom, target != NULL ? flat_common(dom->document, old, target) : NULL);\n',
     '        within_move(dom, NULL);\n        (void)flat_common;\n', CASES),
    ('step5-no-bits', FOCUS,
     '    focus_bits(dom, target, true);\n    within_move(dom, target);\n',
     '', CASES),
    ('press-flag-never-set', FOCUS,
     '    if (how == OS64_DOM_FOCUS_POINTER && target != NULL) dom->focus_pointer = true;\n',
     '    if (false) dom->focus_pointer = true;\n', CASES),
    ('press-on-nothing-clears-the-flag', FOCUS,
     '    if (how == OS64_DOM_FOCUS_POINTER && target != NULL) dom->focus_pointer = true;\n',
     '    if (how == OS64_DOM_FOCUS_POINTER) dom->focus_pointer = target != NULL;\n', CASES),
    ('key-move-keeps-the-flag', FOCUS,
     '    else if (how == OS64_DOM_FOCUS_KEY) dom->focus_pointer = false;\n',
     '', CASES),
    ('key-seen-keeps-the-flag', FOCUS,
     '    dom->focus_pointer = false;\n    if (dom->focus_visible) return;\n',
     '    if (dom->focus_visible) return;\n', CASES),
    ('press-always-visible', FOCUS,
     '    PersonMove move = {target, how == OS64_DOM_FOCUS_KEY || takes_typing(target)};\n',
     '    PersonMove move = {target, true};\n', CASES),
    ('key-visible-only-on-typing', FOCUS,
     '    PersonMove move = {target, how == OS64_DOM_FOCUS_KEY || takes_typing(target)};\n',
     '    PersonMove move = {target, takes_typing(target)};\n', CASES),
    ('typing-every-input', FOCUS,
     '            if (os64_streq_nocase(type->value, kNotText[i])) return false;\n',
     '            (void)kNotText[i];\n', CASES),
    ('typing-no-textarea', FOCUS,
     '    if (html_named(node, OS64_HTML_TAG_TEXTAREA)) return true;\n',
     '', CASES),
    ('script-option-true-ignored', FOCUS,
     '    bool shown = visible == D_FOCUS_SHOWN || ',
     '    bool shown = ', CASES),
    ('script-option-false-ignored', FOCUS,
     '                 ((visible == D_FOCUS_SCRIPT || visible == D_FOCUS_LABEL) && !dom->focus_pointer);\n',
     '                 (visible != D_FOCUS_SHOWN && !dom->focus_pointer);\n', CASES),
    ('label-as-script', FOCUS,
     '(visible == D_FOCUS_LABEL && takes_typing(target)) ||',
     '0 ||', CASES),
    ('script-ignores-the-press', FOCUS,
     '                 ((visible == D_FOCUS_SCRIPT || visible == D_FOCUS_LABEL) && !dom->focus_pointer);\n',
     '                 (visible == D_FOCUS_SCRIPT || visible == D_FOCUS_LABEL);\n', CASES),
    ('focus-options-unread', WINDOW,
     '    if (argc > 0 && !JS_IsUndefined(argv[0]) && !JS_IsNull(argv[0])) {\n'
     '        if (!JS_IsObject(argv[0])) return JS_ThrowTypeError(ctx, "FocusOptions must be an object");\n',
     '    if (argc < 0) {\n        if (!JS_IsObject(argv[0])) return JS_ThrowTypeError(ctx, "FocusOptions must be an object");\n',
     CASES),
    ('focus-options-any-value', WINDOW,
     '        if (!JS_IsObject(argv[0])) return JS_ThrowTypeError(ctx, "FocusOptions must be an object");\n',
     '', CASES),
    # The window's focus (os64_dom_window_focus).
    ('window-away-sends-events', FOCUS,
     '    if (dom->focus_window_away) return 0;\n',
     '', CASES),
    ('window-change-sends-nothing', FOCUS,
     '    os64_js_status_t status = in_task(dom, has ? "focus" : "blur", (FocusTask){window_events, node}, ran, outcome);\n',
     '    os64_js_status_t status = outcome->status;\n    (void)window_events;\n', CASES),
    ('window-bits-not-rewritten', FOCUS,
     '    dom->focus_window_away = !has;\n    focus_bits(dom, node, true);\n',
     '    dom->focus_window_away = !has;\n', CASES),
    # The fixup (FOCUS.md § 5) and the focus step.
    ('fixup-move-missed', FOCUS,
     '            if (at == run) return true;\n',
     '            (void)run;\n', CASES),
    ('fixup-sends-nothing', FOCUS,
     '        int result = fire_focus(dom, ctx, gone, "blur", false, NULL, NULL);\n'
     '        if (result == 0) (void)fire_focus(dom, ctx, gone, "focusout", true, NULL, NULL);\n',
     '', CASES),
    ('fixup-not-at-the-pop', CUSTOM,
     '    if (dom->custom->agent->depth != 0 || status < 0) return status;\n',
     '    return status;\n', CASES),
    ('clear-all-no-climb', FOCUS,
     '        if (at->kind == OS64_HTML_ELEMENT && (at->state & FOCUS_BITS) == 0) break;\n',
     '        break;\n', CASES),
    ('clear-all-no-descent', FOCUS,
     '    const os64_html_node_t *root = doc->document, *at = root;\n    while (at != NULL) {\n',
     '    const os64_html_node_t *root = doc->document, *at = root;\n    while (at != NULL && 0) {\n', CASES),
    ('step-never-judges', FOCUS,
     '    bool keep = now == NULL || d_focusable(dom, now, false);\n',
     '    bool keep = true;\n', CASES),
    ('step-judges-as-a-person', FOCUS,
     '    bool keep = now == NULL || d_focusable(dom, now, false);\n',
     '    bool keep = now == NULL || d_focusable(dom, now, true);\n', CASES),
    ('step-skips-the-fixup', FOCUS,
     '    if (dom->focus_removed) return in_task(dom, "blur", (FocusTask){fixup_task, NULL}, ran, outcome);\n',
     '    (void)fixup_task;\n', CASES),
    ('steps-no-focus-ask', FOCUS,
     '    if (d_focus_now(dom) == target) ask(dom, target, OS64_DOM_ACTIVATE_FOCUS);\n',
     '', CASES),
    ('blur-only-the-focused-itself', FOCUS,
     '    if (!d_delivery_active(dom) || now == NULL || os64_html_retarget(now, node) != node) return 0;\n',
     '    if (!d_delivery_active(dom) || now == NULL || now != node) return 0;\n', CASES),
    # A person's moves (os64_dom_focus_at, os64_dom_focus_adopt).
    ('press-no-climb', FOCUS,
     '             at = os64_html_flat_parent(dom->document, at))\n',
     '             at = NULL)\n', CASES),
    ('press-off-anything-keeps', FOCUS,
     '        blur = target == NULL;\n',
     '        blur = false;\n', CASES),
    ('nothing-to-change-takes-a-task', FOCUS,
     '    if (how == OS64_DOM_FOCUS_LET_GO ? now != node : blur ? now == NULL : target == NULL || target == now)\n',
     '    if (how == OS64_DOM_FOCUS_LET_GO ? now != node : blur ? now == NULL : target == NULL)\n', CASES),
    ('adopt-the-unfocusable', FOCUS,
     '    if (node == NULL || !d_delivery_active(dom) || !os64_html_owns_node(dom->document, node) ||\n'
     '        !d_focusable(dom, node, true))\n',
     '    if (node == NULL || !d_delivery_active(dom) || !os64_html_owns_node(dom->document, node))\n', CASES),
    ('adopt-keeps-bare-bits', FOCUS,
     '    if (dom->focused == NULL && within(dom) == NULL) bits_clear_all(dom, NULL);\n',
     '', CASES),
    ('bare-never-visible', FOCUS,
     '    bool visible = !pointer || takes_typing(node);\n',
     '    bool visible = false;\n    (void)pointer;\n', CASES),
    ('bare-press-shows-the-ring', FOCUS,
     '    bool visible = !pointer || takes_typing(node);\n',
     '    bool visible = true;\n    (void)pointer;\n', CASES),
    ('bare-no-within', FOCUS,
     '            d_state_write(at, OS64_HTML_STATE_FOCUS_WITHIN, 0);\n        own_bits(node, true, !window, visible);\n',
     '        own_bits(node, true, !window, visible);\n', CASES),
    ('bare-window-ignored', FOCUS,
     '        own_bits(node, true, !window, visible);\n',
     '        own_bits(node, true, false, visible);\n        (void)window;\n', CASES),
    ('bare-sweep-keeps-nothing', FOCUS,
     '    if (x == node) want |= own;\n',
     '', CASES),
    ('bare-old-bits-stay', FOCUS,
     '    bits_sweep(doc, node, own);\n}',
     '    (void)own;\n}', CASES),
    # focus() and blur() (window.c) and activeElement (document.c).
    ('focus-method-does-nothing', WINDOW,
     '    return d_focus_element(dom, ctx, node, visible) < 0 ? JS_EXCEPTION : JS_UNDEFINED;\n}\n\ntypedef struct { const char *name;',
     '    (void)dom;\n    (void)node;\n    (void)visible;\n    return JS_UNDEFINED;\n}\n\ntypedef struct { const char *name;',
     CASES),
    ('blur-method-does-nothing', WINDOW,
     '    case A_BLUR: result = d_blur_element(dom, ctx, node) < 0 ? -1 : 1; break;\n',
     '    case A_BLUR: break;\n', CASES),
    ('active-element-asks-the-host-alone', DOCUMENT,
     '    const os64_html_node_t *focused = d_delivery_active(dom) ? d_focus_now(dom) : NULL;\n',
     '    const os64_html_node_t *focused = NULL;\n', CASES),
    # A label's activation (window.c) and the click it forwards (event.c).
    ('label-inside-interactive-activates', WINDOW,
     '        if (interactive(at)) return false;\n',
     '        if (interactive(at) && 0) return false;\n', CASES),
    ('label-without-a-control-activates', WINDOW,
     '    if (d_label_control(node) == NULL) return false;\n',
     '', CASES),
    ('interactive-hidden-input', WINDOW,
     '    if (html_element(node, OS64_HTML_TAG_INPUT)) return !type_is(node, "hidden", false);\n',
     '    if (html_element(node, OS64_HTML_TAG_INPUT)) return true;\n', CASES),
    ('interactive-media-without-controls', WINDOW,
     '        return os64_html_attr_ns(node, NULL, "controls") != NULL;\n'
     '    if (html_element(node, OS64_HTML_TAG_IMG))',
     '        return true;\n'
     '    if (html_element(node, OS64_HTML_TAG_IMG))', CASES),
    ('interactive-img-without-usemap', WINDOW,
     '    if (html_element(node, OS64_HTML_TAG_IMG)) return os64_html_attr_ns(node, NULL, "usemap") != NULL;\n',
     '    if (html_element(node, OS64_HTML_TAG_IMG)) return true;\n', CASES),
    ('interactive-details-ignored', WINDOW,
     '        html_element(node, OS64_HTML_TAG_IFRAME) || html_element(node, OS64_HTML_TAG_LABEL) ||\n'
     '        html_element(node, OS64_HTML_TAG_DETAILS);\n',
     '        html_element(node, OS64_HTML_TAG_IFRAME) || html_element(node, OS64_HTML_TAG_LABEL);\n', CASES),
    ('label-does-not-focus', WINDOW,
     '        int result = d_focus_element(dom, ctx, control, D_FOCUS_LABEL) < 0 ? -1 : click(dom, ctx, control, saved);\n',
     '        int result = click(dom, ctx, control, saved);\n', CASES),
    ('label-does-not-click', WINDOW,
     '        int result = d_focus_element(dom, ctx, control, D_FOCUS_LABEL) < 0 ? -1 : click(dom, ctx, control, saved);\n',
     '        int result = d_focus_element(dom, ctx, control, D_FOCUS_LABEL) < 0 ? -1 : 1;\n', CASES),
    ('label-click-in-the-script-task', WINDOW,
     '        int result = from != NULL && from->host != NULL ? d_dispatch_node_task(dom, ctx, event, node, from->host)\n',
     '        int result = 0 && from != NULL && from->host != NULL ? d_dispatch_node_task(dom, ctx, event, node, from->host)\n',
     CASES),
    ('label-path-ignores-the-label', EVENT,
     '    if (activation && d_activation_for(target, node)) p->activation = target;\n',
     '    if (activation && d_activation_has(target)) p->activation = target;\n', CASES),
    ('label-click-untrusted', EVENT,
     '                                       from != NULL && from->trusted);\n',
     '                                       false);\n', CASES),
    ('label-click-not-activating', EVENT,
     '        event->native_activation = from->native_activation;\n',
     '', CASES),
    ('label-click-no-detail', EVENT,
     '        event->ui_detail = from->ui_detail;\n',
     '', CASES),
    ('label-click-no-place', EVENT,
     '        event->client_x = from->client_x;\n',
     '', CASES),
    ('label-click-no-pointer-type', EVENT,
     '            ui_set(ctx, event, U_TEXT, JS_DupValue(ctx, from->detail[U_TEXT]));\n',
     '', CASES),
    ('focusin-attribute-refused', EVENT,
     '    return kind >= 0 && kind != D_EVENT_DOM_CONTENT_LOADED;\n',
     '    return kind >= 0 && kind != D_EVENT_DOM_CONTENT_LOADED && kind != D_EVENT_FOCUSIN;\n', CASES),
    # The classic DOM's autofocus reflection (the Modern Web's is members.c's).
    ('autofocus-unreflected', MIXIN,
     '        {"autofocus", R_AUTOFOCUS, true, HTML_OR_SVG_OR_MATHML},\n',
     '', CASES),
    ('autofocus-read-as-text', MIXIN,
     '        case R_HIDDEN: case R_DEFER: case R_NO_MODULE: case R_AUTOFOCUS: return JS_NewBool(ctx, attr != NULL);\n',
     '        case R_HIDDEN: case R_DEFER: case R_NO_MODULE: return JS_NewBool(ctx, attr != NULL);\n', CASES),
    ('autofocus-written-as-text', MIXIN,
     '    if (magic == R_HIDDEN || magic == R_DEFER || magic == R_NO_MODULE || magic == R_AUTOFOCUS) {\n',
     '    if (magic == R_HIDDEN || magic == R_DEFER || magic == R_NO_MODULE) {\n', CASES),
    ('autofocus-names-another', MIXIN,
     ' : magic == R_AUTOFOCUS ? "autofocus" :\n',
     ' : magic == R_AUTOFOCUS ? "autofocused" :\n', CASES),
]

caught, missed, unbuilt = [], [], []
for name, rel, old, new, harness in mutants:
    if args.only and args.only not in name:
        continue
    path = root / rel
    original = path.read_bytes()
    text = original.decode()
    olds, news = (old, new) if isinstance(old, tuple) else ((old,), (new,))
    broken = text
    for o, n in zip(olds, news):
        if broken.count(o) != 1:
            break
        broken = broken.replace(o, n)
    else:
        o = None
    if o is not None:
        print(f'{name}: the text to break is not found once in {rel}', file=sys.stderr)
        unbuilt.append(name)
        continue
    log = args.logs / f'{name}.log'
    try:
        path.write_text(broken)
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

print(f'\ndom focus mutants: {len(caught)} caught, {len(missed)} missed, {len(unbuilt)} did not build')
if missed:
    print('missed: ' + ', '.join(missed))
if unbuilt:
    print('did not build: ' + ', '.join(unbuilt))
sys.exit(1 if missed or unbuilt else 0)
