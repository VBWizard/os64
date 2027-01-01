#!/usr/bin/env python3
"""One deliberate break at a time to the window's name (IFRAME.md § The
window's name): libdom's two stores, its accessor and its charges against
the DOM host (`--window-name`, `--browsing-context`), and yonder's
carry and clear against the scripted-page host's window-name cases
(YONDER_WINDOW_NAME_ONLY, run with frames off and on) and its windows
cases (YONDER_WINDOWS_ONLY, whose policy case holds the clear's moment). A
mutant is CAUGHT when its cases fail, and MISSED when they pass, which
means a test is missing and gets written. A build failure is neither.

The shape is test_frame_birth_mutants.py's: each mutant is applied to the
worktree's copy of its file, its cases are run, and the file is put back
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
parser.add_argument('--logs', type=pathlib.Path, default=pathlib.Path('/tmp/window-name-mutants'))
parser.add_argument('--only', help='run the mutants whose name contains this')
args = parser.parse_args()
root = pathlib.Path(__file__).resolve().parent.parent
args.logs.mkdir(parents=True, exist_ok=True)

CONTEXT = 'userland/libdom/browsing_context.inc'
BROWSING = 'userland/libdom/browsing.c'
SCRIPTS = 'userland/apps/yonder/scripts.c'
YONDER = 'userland/apps/yonder/yonder.c'
DOM_NAME = 'bash tools/test_dom_host.sh --window-name'
DOM_CONTEXT = 'bash tools/test_dom_host.sh --browsing-context'
NAME = 'YONDER_WINDOW_NAME_ONLY=1 bash tools/test_yonder_scripts_host.sh'
WINDOWS = 'YONDER_WINDOWS_ONLY=1 bash tools/test_yonder_scripts_host.sh'

# (name, file, old, new, harness). Each breaks one rule; none supplies a
# replacement expectation.
mutants = [
    # libdom: one store at a time, the context's while there is one.
    ('set-writes-binding-pair-beside-context', CONTEXT,
     "    if (context) return d_browsing_context_rename(context, context->generation, dom, name, length);",
     "    if (context) return d_frameless_name_store(dom, name, length);", DOM_NAME),
    ('script-set-writes-binding-pair-beside-context', BROWSING,
     "        else if (context)\n            status = d_browsing_context_rename(context, generation, shown, name, length);",
     "        else if (context)\n            status = ((void)generation, d_frameless_name_store(dom, name, length));", DOM_NAME),
    ('read-takes-binding-pair-beside-context', CONTEXT,
     "        *length = context->name_length;\n        return context->name;",
     "        *length = dom->frameless_name_length;\n        return dom->frameless_name ? dom->frameless_name : \"\";",
     DOM_NAME),
    ('frameless-read-ignores-its-store', CONTEXT,
     "    *length = dom->frameless_name_length;\n    return dom->frameless_name ? dom->frameless_name : \"\";",
     "    return \"\";", DOM_NAME),
    ('frameless-binding-has-no-accessor', BROWSING,
     "    if (d_accessor(dom, ctx, global, \"name\", browsing_member, B_NAME, true) < 0)",
     "    if (dom->binding_origin && d_accessor(dom, ctx, global, \"name\", browsing_member, B_NAME, true) < 0)",
     DOM_NAME),
    # libdom: no cap of its own, the charge follows the length.
    ('setter-cap-restored', BROWSING,
     "        else if (context)\n            status = d_browsing_context_rename(",
     "        else if (context && length > 255)\n            status = OS64_JS_ADMISSION_REFUSED;\n"
     "        else if (context)\n            status = d_browsing_context_rename(", DOM_NAME),
    ('rename-charges-nothing', CONTEXT,
     "    cluster->bytes = cluster->bytes - context->name_length + length;",
     "    (void)cluster;", DOM_NAME),
    ('rename-ignores-budget', CONTEXT,
     "    if (length > spare + context->name_length) return OS64_JS_ADMISSION_REFUSED;",
     "    (void)spare;", DOM_NAME),
    ('create-charges-record-alone', CONTEXT,
     "    bytes += length + 1;\n", "", DOM_CONTEXT),
    ('origin-change-clears-root-name', CONTEXT,
     "        context->window = candidate;\n        candidate->browsing_context = context;",
     "        if (!context->parent && !way_origin_same(context->window->binding_origin, candidate->binding_origin)) {\n"
     "            context->name_length = 0;\n            context->name[0] = 0;\n        }\n"
     "        context->window = candidate;\n        candidate->browsing_context = context;", DOM_NAME),
    # libdom: a retired window's name (IFRAME.md § A retired realm).
    ('navigated-window-reads-its-own', BROWSING,
     "        os64_dom_t *shown = context && !gone ? context->active : dom;",
     "        int again = D_WINDOW_MEMBER;\n"
     "        os64_dom_t *shown = d_member_callback(ctx, self, &again, data, OS64_JS_ABI_ID);", DOM_NAME),
    ('removed-window-set-refused', BROWSING,
     "        else if (gone) {}\n", "", 'bash tools/test_dom_host.sh --window-identity'),
    # yonder: the carry.
    ('retire-gives-nothing-back', YONDER,
     "    if (name != NULL)\n        window_name_keep(name, length);\n    if (s_links != NULL)",
     "    if (name != NULL && length == SIZE_MAX)\n        window_name_keep(name, length);\n    if (s_links != NULL)", NAME),
    ('copy-out-length-zero', YONDER,
     "    if (name != NULL)\n        window_name_keep(name, length);\n    if (s_links != NULL)",
     "    if (name != NULL)\n        window_name_keep(name, 0);\n    if (s_links != NULL)", NAME),
    ('take-leaves-window-its-copy', YONDER,
     "    *length = s_window_name_length;\n    s_window_name = NULL;",
     "    *length = s_window_name_length;\n    return name;", NAME),
    ('copy-in-stops-at-nul', SCRIPTS,
     "os64_dom_window_name_set(s->dom, name, length) != OS64_JS_OK)",
     "os64_dom_window_name_set(s->dom, name, os64_strlen(name)) != OS64_JS_OK)", NAME),
    ('refused-copy-in-fails-the-page', SCRIPTS,
     "            os64_debug_log(\"yonder: the window's name did not fit; the page reads it empty\");",
     "            { os64_free(name); out->status = OS64_JS_HOST_FAILURE; return false; }", NAME),
    # yonder: the clear, once, at the document a switch commits.
    ('switch-clears-nothing', YONDER,
     "    if (g.stream.coop_switched)\n        window_name_keep(NULL, 0);",
     "    if (g.stream.coop_switched && g.stream.coop_owed == false)\n        window_name_keep(NULL, 0);", NAME),
    ('every-departure-clears', YONDER,
     "    if (g.stream.coop_switched)\n        window_name_keep(NULL, 0);",
     "    window_name_keep(NULL, 0);", NAME),
    ('every-decided-head-switches', YONDER,
     "    g.stream.coop_switched = switched;", "    g.stream.coop_switched = decides;", NAME),
    ('switch-clears-at-the-head', YONDER,
     "    bool switched = decides && way_coop_switch(&s_coop, coop, &origin);\n    if (switched) {",
     "    bool switched = decides && way_coop_switch(&s_coop, coop, &origin);\n"
     "    if (switched && g.page.scripts != NULL) {\n        size_t held;\n"
     "        if (yonder_scripts_window_name(g.page.scripts, &held) != NULL)\n"
     "            (void)os64_dom_window_name_set(yonder_scripts_binding(g.page.scripts), \"\", 0);\n    }\n"
     "    if (switched) {", WINDOWS),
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

print(f'\nwindow name mutants: {len(caught)} caught, {len(missed)} missed, {len(unbuilt)} did not build')
if missed:
    print('missed: ' + ', '.join(missed))
if unbuilt:
    print('did not build: ' + ', '.join(unbuilt))
sys.exit(1 if missed or unbuilt else 0)
