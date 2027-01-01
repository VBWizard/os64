#!/usr/bin/env python3
"""One deliberate break at a time to WHAT THE SCRIPT SINKS DO TO A DOCUMENT
(docs/design/pending/TRUSTED_TYPES.md § 5, the HTML slice): outerHTML's
setter, `runScripts`, a script prepared when it is filled later
(userland/libdom/content.c, window.c, members.c, mixin.c, range.c, node.c,
trusted_types.c), what the page's parser does with an empty script
(userland/apps/yonder/scripts.c, yonder.c) and a script its markup ended
inside of (userland/libhtml/tree.c, fragment.c). Judged by the capture
pages run whole in the scripted-page host (YONDER_TT_HTML_ONLY, frames on),
which hold each to Chrome 159's rows, and by libhtml's made-document host
and the DOM host's script cases where those are the nearer judge. A mutant
is CAUGHT when its cases fail, MISSED when they pass, which means a test is
missing and gets written. A build failure is neither.

The shape is test_yonder_csp_sandbox_mutants.py's: each mutant is applied to
the worktree's copy of its file, its cases are run, and the file is put back
from the bytes read before the change, checked byte for byte, whatever
happens. Run it from a clean tree, through tools/mutants_parallel.py with
`--with kernel` (yonder's hosts compile a file of the kernel's); the
per-mutant logs are in --logs.
"""
import argparse
import pathlib
import re
import subprocess
import sys

parser = argparse.ArgumentParser()
parser.add_argument('--logs', type=pathlib.Path, default=pathlib.Path('/tmp/yonder-tt-html-mutants'))
parser.add_argument('--only', help='run the mutants whose name contains this')
args = parser.parse_args()
root = pathlib.Path(__file__).resolve().parent.parent
args.logs.mkdir(parents=True, exist_ok=True)

CONTENT = 'userland/libdom/content.c'
WINDOW = 'userland/libdom/window.c'
MEMBERS = 'userland/libdom/members.c'
MIXIN = 'userland/libdom/mixin.c'
RANGE = 'userland/libdom/range.c'
NODE = 'userland/libdom/node.c'
MADE_C = 'userland/libdom/implementation.c'
TYPES = 'userland/libdom/trusted_types.c'
SCRIPTS = 'userland/apps/yonder/scripts.c'
YONDER = 'userland/apps/yonder/yonder.c'
TREE = 'userland/libhtml/tree.c'
FRAGMENT = 'userland/libhtml/fragment.c'
PAGES = 'YONDER_TT_HTML_ONLY=1 YONDER_FRAMES=on bash tools/test_yonder_scripts_host.sh'
MADE = 'bash tools/test_html_dom_host.sh'

# (name, file, old, new, harness). Each breaks one rule; none supplies a
# replacement expectation.
mutants = [
    # outerHTML's setter: where it may write, its context, its scripts, the
    # text joined at each edge, and whose document it changes.
    ('outer-null-is-a-word', CONTENT,
     'D_SINK_OF("Element", "outerHTML", D_SINK_SET, D_EMPTY_NULL)',
     'D_SINK_OF("Element", "outerHTML", D_SINK_SET, D_EMPTY_NONE)', PAGES),
    ('outer-under-a-document', CONTENT,
     '    if (parent == NULL || parent->kind == OS64_HTML_DOCUMENT) {\n        d_string_free(converted_by, &markup);\n        return parent == NULL',
     '    if (parent == NULL) {\n        d_string_free(converted_by, &markup);\n        return parent == NULL', PAGES),
    ('outer-context-always-body', CONTENT,
     '    const os64_html_node_t *context = parent->kind == OS64_HTML_ELEMENT ? d_fragment_context(dom, parent, &status)',
     '    const os64_html_node_t *context = false ? d_fragment_context(dom, parent, &status)', PAGES),
    ('outer-scripts-run', CONTENT,
     '    int placed = !options.run && d_script_mark_tree(dom, fragment, true) < 0\n        ? (d_error',
     '    int placed = false\n        ? (d_error', PAGES),
    ('outer-text-before-not-joined', CONTENT,
     'result = merge_next_text(dom, ctx, previous);', 'result = 0;', PAGES),
    ('outer-text-after-not-joined', CONTENT,
     'result = merge_next_text(dom, ctx, next->prev);', 'result = 0;', PAGES),
    # runScripts: read, read first, given to the verb, and through a policy's
    # options; and what setHTMLUnsafe's own verb does.
    ('run-scripts-not-read', CONTENT,
     '        *run = truth != 0;', '        *run = false;', PAGES),
    ('run-scripts-member-ignored', CONTENT,
     '    if (options.run) d_members_made(fragment);\n    if (!options.run && d_script_mark_tree',
     '    if (options.run) d_members_made(fragment);\n    if (d_script_mark_tree', PAGES),
    ('run-scripts-not-async', CONTENT,
     '    if (options.run) d_members_made(fragment);\n    if (!options.run && ', '    if (!options.run && ', PAGES),
    ('run-scripts-always', CONTENT,
     '    if (!d_trusted_markup(dom, node, ctx, &sink, argc, argv, &options, &markup)) return JS_EXCEPTION;',
     '    if (!d_trusted_markup(dom, node, ctx, &sink, argc, argv, &options, &markup)) return JS_EXCEPTION;\n    options.run = true;', PAGES),
    ('policy-options-lose-run-scripts', TYPES,
     'run ? &options_run_mark : &options_mark', 'false ? &options_run_mark : &options_mark', PAGES),
    ('policy-callback-not-told-run-scripts', TYPES,
     'JS_NewBool(ctx, run), JS_PROP_C_W_E', 'JS_NewBool(ctx, run && false), JS_PROP_C_W_E', PAGES),
    ('policy-answer-not-read', TYPES,
     '    int converted = parser_options_value(ctx, answer, &run);',
     '    bool answered;\n    int converted = parser_options_value(ctx, answer, &answered);', PAGES),
    # A script filled later: each door, and what holds a script back.
    ('fill-by-a-child-not-heard', NODE,
     '            d_script_waiting(parent);\n', '            false;\n', PAGES),
    ('fill-by-an-empty-fragment', NODE,
     'scripts && (child->kind != OS64_HTML_FRAGMENT || child->first_child != NULL) &&', 'scripts &&', PAGES),
    ('fill-after-the-children', NODE,
     '        if (own) connects[0] = parent;',
     '        if (own) { os64_memmove(connects, connects + own, (found - own) * sizeof(*connects)); connects[found - 1] = parent; }', PAGES),
    ('fill-by-text-not-heard', CONTENT,
     '    return node->first_child != NULL && d_script_filled(dom, node) < 0 ? JS_EXCEPTION : JS_UNDEFINED;',
     '    return JS_UNDEFINED;', PAGES),
    ('fill-by-split-not-heard', MIXIN,
     '    if (tail->parent != NULL && d_script_filled(dom, tail->parent) < 0) {', '    if (false) {', PAGES),
    ('fill-by-src-not-heard', MEMBERS,
     "        if (src != NULL && src->value[0] != '\\0') (void)d_script_filled(dom, node);\n", '        (void)src; (void)dom;\n', PAGES),
    ('fill-by-empty-src', MEMBERS,
     "        if (src != NULL && src->value[0] != '\\0') (void)", '        if (src != NULL) (void)', PAGES),
    # d_script_waiting's "not started" and "connected" have no mutant here:
    # d_script_connected asks both again, so without them the answer is the
    # same and only the walk to it is longer.
    ('fill-a-script-being-read', WINDOW,
     '    return (script->binding & OS64_HTML_BINDING_CUT) != 0 || os64_html_text_unfinished(script) ||',
     '    return (script->binding & OS64_HTML_BINDING_CUT) != 0 ||', PAGES),
    ('cut-script-prepared', WINDOW,
     '    return (script->binding & OS64_HTML_BINDING_CUT) != 0 || os64_html_text_unfinished(script) ||',
     '    return os64_html_text_unfinished(script) ||', PAGES),
    ('held-script-connected', WINDOW,
     '        if (!html_element(script, OS64_HTML_TAG_SCRIPT) || script_marked(script) || script_held(script)) continue;',
     '        if (!html_element(script, OS64_HTML_TAG_SCRIPT) || script_marked(script)) continue;', PAGES),
    # What a parse made: every script in it, templates' too, and which of a
    # made document's are left alone.
    ('made-scripts-in-templates-missed', WINDOW,
     'at = subtree_next(root, at, templates ? WALK_ALL : WALK_CONNECTS))', 'at = subtree_next(root, at, WALK_CONNECTS))', PAGES),
    ('made-document-marks-templates', MADE_C,
     'd_script_mark_tree(dom, html, false)', 'd_script_mark_tree(dom, html, true)', PAGES),
    ('made-cut-script-started', WINDOW,
     '(templates || (at->binding & OS64_HTML_BINDING_CUT) == 0) &&', 'true &&', PAGES),
    ('made-cut-clone-runs', MEMBERS,
     '(at->binding & OS64_HTML_BINDING_CUT ? D_BINDING_STARTED : 0)', '0', PAGES),
    ('contextual-scripts-not-async', RANGE,
     '    if (run) d_members_made(fragment);\n    else if (d_script_mark_tree', '    if (!run && d_script_mark_tree', PAGES),
    # The page's parser: an empty script passed by, async read, and the mark
    # made with no binding.
    ('parsed-script-async-false', WINDOW,
     '    if (os64_html_attr_ns(node, NULL, "async") == NULL)\n        os64_html_set_binding', '    if (false)\n        os64_html_set_binding', PAGES),
    ('parsed-empty-script-taken', WINDOW,
     '    return os64_dom_script_kind(script) != OS64_DOM_SCRIPT_NONE &&\n        !script_empty(script, os64_html_attr_ns(script, NULL, "src") != NULL);',
     '    return os64_dom_script_kind(script) != OS64_DOM_SCRIPT_NONE;', PAGES),
    ('start-needs-a-binding', WINDOW,
     '    if (dom == NULL) return html_element(node, OS64_HTML_TAG_SCRIPT) ? d_script_mark(NULL, node) : -1;',
     '    if (dom == NULL) return -1;', PAGES),
    ('frame-empty-script-taken', YONDER,
     '    if (!os64_dom_script_parsed(script) || l->scriptless ||\n',
     '    (void)os64_dom_script_parsed(script);\n    if (kind == OS64_DOM_SCRIPT_NONE || l->scriptless ||\n', PAGES),
    # libhtml: the script its input ends inside of.
    ('cut-not-marked', TREE,
     "            if (named(cut, \"script\")) cut->binding = (uint8_t)((cut->binding & ~p->created_binding) | OS64_HTML_BINDING_CUT);",
     '            (void)cut;', MADE),
    ('cut-keeps-the-hosts-bits', TREE,
     '((cut->binding & ~p->created_binding) | OS64_HTML_BINDING_CUT)', '(cut->binding | OS64_HTML_BINDING_CUT)', MADE),
    ('created-bits-in-templates', TREE,
     'p->created_binding != 0 && !contents_open(p))', 'p->created_binding != 0)', MADE),
    ('cut-lost-by-a-fragment', FRAGMENT,
     '    n->binding = from->binding; /* what the parse set: OS64_HTML_BINDING_CUT */\n', '', PAGES),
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

print(f'\nyonder tt html mutants: {len(caught)} caught, {len(missed)} missed, {len(unbuilt)} did not build')
if missed:
    print('missed: ' + ', '.join(missed))
if unbuilt:
    print('did not build: ' + ', '.join(unbuilt))
sys.exit(1 if missed or unbuilt else 0)
