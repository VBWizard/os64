#!/usr/bin/env python3
"""One deliberate break at a time to THE RECEIVER'S WINDOW (userland/libdom
internal.h § d_receiver_binding): a member taken from one same-origin
window and called on another's object acts on the object's window and
makes what it hands back in that window's realm; another window than the
member's own is admitted only from its cluster and from a caller of its
origin (core.c receiver_caller_admitted, the tripwire). A mutant is CAUGHT
when its suites fail, MISSED when they pass, which means a test is missing
and gets written. A build failure is neither.

What is broken: the resolver answering the member's own window, the
tripwire gone, admitting a caller with no settings, and refusing a
retired caller of the receiver's origin (asking settings for origin,
judged by the retired caller's own calls and, apart, by a removed
frame's kept members called through its Function.prototype.call),
a kind's object
left out of the walk, each member that resolves its receiver asking its
own window again or making what it hands back in the member's realm,
a maker throwing in the receiver's realm and structuredClone's refusal
in the member's (each the other way from Chrome 159), a Storage member
skipping the tripwire, and a Storage whose window has gone answering.

The shape is test_interfaces_mutants.py's: each mutant names the suites
that judge it, is applied to the tree's copy of its file, the suites are
run, and the file is put back from the bytes read before the change,
checked byte for byte, whatever happens. Run it through
tools/mutants_parallel.py, never beside another harness that edits the same
tree; the per-mutant logs are in --logs.
"""
import argparse
import pathlib
import re
import subprocess
import sys

parser = argparse.ArgumentParser()
parser.add_argument('--logs', type=pathlib.Path, default=pathlib.Path('/tmp/dom-receivers-mutants'))
parser.add_argument('--only', help='run the mutants whose name contains this')
args = parser.parse_args()
root = pathlib.Path(__file__).resolve().parent.parent
args.logs.mkdir(parents=True, exist_ok=True)

DOOR = 'tools/test_dom_host.sh --frames-door'
AUTHORITY = 'tools/test_dom_host.sh --binding-authority'
CORE_C = 'userland/libdom/core.c'
WINDOW_C = 'userland/libdom/window.c'
RANGE_C = 'userland/libdom/range.c'
SUBTLE_C = 'userland/libdom/subtle.c'
PERFORMANCE_C = 'userland/libdom/performance.c'
EVENT_C = 'userland/libdom/event.c'
WALKER_C = 'userland/libdom/walker.c'
VIEW_C = 'userland/libdom/view.c'
CLONE_C = 'userland/libdom/clone.c'
STORAGE_C = 'userland/libdom/storage.c'

mutants = [
    ('receiver-own-window-answered', CORE_C,
     '        d_throw_receiver(ctx, expected);\n        return NULL;\n    }\n    return owner;\n',
     '        d_throw_receiver(ctx, expected);\n        return NULL;\n    }\n    return dom;\n', (DOOR,)),
    ('receiver-tripwire-dropped', CORE_C,
     '    if (!owner->binding_origin) return true;\n    os64_js_realm_t *realm = os64_js_query_origin_realm(&owner->query,',
     '    if (true) return true;\n    os64_js_realm_t *realm = os64_js_query_origin_realm(&owner->query,', (AUTHORITY,)),
    ('receiver-retired-caller-refused', CORE_C,
     '    os64_js_realm_t *realm = os64_js_query_origin_realm(&owner->query, OS64_JS_SETTINGS_NATIVE_CALLER);',
     '    os64_js_realm_t *realm = os64_js_query_settings_realm(&owner->query, OS64_JS_SETTINGS_NATIVE_CALLER);',
     (AUTHORITY,)),
    # The same break, judged by the door's kept members alone: a removed
    # frame's member called through its own realm's Function.prototype.call.
    ('kept-call-retired-caller-refused', CORE_C,
     '    os64_js_realm_t *realm = os64_js_query_origin_realm(&owner->query, OS64_JS_SETTINGS_NATIVE_CALLER);',
     '    os64_js_realm_t *realm = os64_js_query_settings_realm(&owner->query, OS64_JS_SETTINGS_NATIVE_CALLER);',
     (DOOR,)),
    ('receiver-no-settings-admitted', CORE_C,
     '            return caller->binding_origin && way_origin_same(caller->binding_origin, owner->binding_origin);\n'
     '    }\n    return false;\n',
     '            return caller->binding_origin && way_origin_same(caller->binding_origin, owner->binding_origin);\n'
     '    }\n    return true;\n', (AUTHORITY,)),
    ('receiver-history-not-walked', CORE_C, '    case D_RECEIVER_HISTORY: return dom->history;\n', '', (DOOR,)),
    ('receiver-selection-not-walked', CORE_C, '    case D_RECEIVER_SELECTION: return dom->selection;\n', '', (DOOR,)),
    ('receiver-crypto-not-walked', CORE_C, '    case D_RECEIVER_CRYPTO: return dom->crypto;\n', '', (DOOR,)),
    ('history-state-set-in-member-realm', WINDOW_C,
     '            ? JS_ParseJSON(d_receiver_realm(dom, ctx), json.text, json.used, "<history state>") : JS_EXCEPTION;',
     '            ? JS_ParseJSON(ctx, json.text, json.used, "<history state>") : JS_EXCEPTION;', (DOOR,)),
    ('history-member-own-window', WINDOW_C,
     '    dom = d_receiver_binding(dom, ctx, self, D_RECEIVER_HISTORY);\n    if (dom == NULL) return JS_EXCEPTION;',
     '    if (!d_same_object(self, dom->history)) return JS_ThrowTypeError(ctx, "Illegal invocation");', (DOOR,)),
    ('history-length-own-window', WINDOW_C,
     '    if (magic >= H_BACK && magic <= H_LENGTH && (dom = d_receiver_binding(dom, ctx, self, D_RECEIVER_HISTORY)) == NULL)\n'
     '        return JS_EXCEPTION;',
     '    if (magic >= H_BACK && magic <= H_LENGTH && !d_same_object(self, dom->history))\n'
     '        return JS_ThrowTypeError(ctx, "Illegal invocation");', (DOOR,)),
    ('selection-member-own-window', RANGE_C,
     '    if ((dom = d_receiver_binding(dom, ctx, self, D_RECEIVER_SELECTION)) == NULL) return JS_EXCEPTION;',
     '    if (!d_same_object(self, dom->selection)) return JS_ThrowTypeError(ctx, "Expected a Selection");', (DOOR,)),
    ('selection-range-in-member-realm', RANGE_C,
     '    JSValue object = range_new(dom, d_receiver_realm(dom, ctx), JS_UNDEFINED, dom->document->document);',
     '    JSValue object = range_new(dom, ctx, JS_UNDEFINED, dom->document->document);', (DOOR,)),
    ('subtle-getter-own-window', SUBTLE_C,
     '        if ((dom = d_receiver_binding(dom, ctx, self, D_RECEIVER_CRYPTO)) == NULL) return JS_EXCEPTION;',
     '        if (!d_same_object(self, dom->crypto)) return JS_ThrowTypeError(ctx, "Expected a Crypto");', (DOOR,)),
    ('receiver-subtle-not-walked', CORE_C, '    case D_RECEIVER_SUBTLE: return dom->subtle;\n', '', (DOOR,)),
    ('subtle-method-member-realm', SUBTLE_C,
     '        dom = owner;\n        ctx = d_receiver_realm(owner, ctx);\n', '        dom = owner;\n', (DOOR,)),
    ('performance-own-window', PERFORMANCE_C,
     '    return d_receiver_admit(dom, ctx, held != NULL ? held->dom : NULL, expected);',
     '    return held != NULL ? dom : d_receiver_admit(dom, ctx, NULL, expected);', (DOOR,)),
    ('create-event-member-window', EVENT_C,
     '        os64_dom_t *owner = d_creation_owner(dom, document);',
     '        os64_dom_t *owner = dom;', (DOOR,)),
    ('create-event-member-realm', EVENT_C,
     '        return create_event(owner, ctx, d_receiver_realm(owner, ctx), argc, argv);',
     '        return create_event(owner, ctx, ctx, argc, argv);', (DOOR,)),
    ('create-event-throws-in-receiver-realm', EVENT_C,
     '        return create_event(owner, ctx, d_receiver_realm(owner, ctx), argc, argv);',
     '        return create_event(owner, d_receiver_realm(owner, ctx), d_receiver_realm(owner, ctx), argc, argv);',
     (DOOR,)),
    ('create-range-member-window', RANGE_C,
     '    os64_dom_t *owner = d_creation_owner(dom, document);',
     '    os64_dom_t *owner = dom;', (DOOR,)),
    ('create-range-member-realm', RANGE_C,
     '    return range_new(owner, d_receiver_realm(owner, ctx), JS_UNDEFINED, document);',
     '    return range_new(owner, ctx, JS_UNDEFINED, document);', (DOOR,)),
    ('range-member-own-window', RANGE_C,
     '    if (r == NULL || (dom = d_receiver_admit(dom, ctx, r->dom, "Expected a Range")) == NULL) return JS_EXCEPTION;',
     '    if (r == NULL) return JS_EXCEPTION;', (DOOR,)),
    ('clone-range-member-realm', RANGE_C,
     '        JSValue copy = range_new(dom, d_receiver_realm(dom, ctx), JS_UNDEFINED, dom->document->document);',
     '        JSValue copy = range_new(dom, ctx, JS_UNDEFINED, dom->document->document);', (DOOR,)),
    ('walker-member-window', WALKER_C, '    dom = d_creation_owner(dom, document);\n', '', (DOOR,)),
    ('walker-member-realm', WALKER_C,
     '    JSValue object = JS_NewObjectClass(d_receiver_realm(dom, ctx),\n',
     '    JSValue object = JS_NewObjectClass(ctx,\n', (DOOR,)),
    ('media-list-member-realm', VIEW_C,
     'JS_NewObjectClass(d_receiver_realm(dom, ctx), dom->media_class)', 'JS_NewObjectClass(ctx, dom->media_class)',
     (DOOR,)),
    ('media-member-own-window', VIEW_C,
     '    if (m == NULL || (dom = d_receiver_admit(dom, ctx, m->dom, "Expected a MediaQueryList")) == NULL)\n',
     '    if (m == NULL)\n', (DOOR,)),
    ('clone-copy-member-realm', CLONE_C,
     '    JSValue copy = clone != NULL ? d_clone_read(dom, made, clone) : JS_EXCEPTION;',
     '    JSValue copy = clone != NULL ? d_clone_read(dom, ctx, clone) : JS_EXCEPTION;', (DOOR,)),
    ('clone-refusal-in-member-realm', CLONE_C,
     '    DClone *clone = d_clone_write(dom, made, argv[0], transfer, count);',
     '    DClone *clone = d_clone_write(dom, ctx, argv[0], transfer, count);', (DOOR,)),
    ('performance-entries-member-realm', PERFORMANCE_C,
     '    result = JS_NewArray(d_receiver_realm(dom, ctx));', '    result = JS_NewArray(ctx);', (DOOR,)),
    ('performance-detail-member-realm', PERFORMANCE_C,
     '    JSValue copy = d_clone_read(dom, d_receiver_realm(dom, ctx), clone);',
     '    JSValue copy = d_clone_read(dom, ctx, clone);', (DOOR,)),
    ('range-rects-member-realm', RANGE_C,
     '        JSContext *made = d_receiver_realm(dom, ctx);', '        JSContext *made = ctx;', (DOOR,)),
    ('computed-style-member-realm', VIEW_C,
     'JS_NewObjectClass(d_receiver_realm(dom, ctx), dom->computed_class)',
     'JS_NewObjectClass(ctx, dom->computed_class)', (DOOR,)),
    ('storage-tripwire-skipped', STORAGE_C,
     '    DStorageView *view = receiver(ctx, self, dom);', '    DStorageView *view = receiver(ctx, self, NULL);',
     (AUTHORITY,)),
    ('scrolling-element-own-window', VIEW_C,
     '        os64_dom_t *owner = d_owner(dom, node);\n', '        os64_dom_t *owner = dom;\n', (DOOR,)),
    ('storage-gone-admitted', STORAGE_C,
     '    if (!d_activity_eligible(view->dom) || d_window_gone(view->dom)) {\n', '    if (false) {\n', (DOOR,)),
]

caught, missed, unbuilt = [], [], []
for name, rel, old, new, suites in mutants:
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
    codes = []
    try:
        path.write_text(text.replace(old, new))
        with log.open('w') as out:
            for suite in suites:
                script, *flags = suite.split()
                try:
                    result = subprocess.run(['bash', str(root / script), *flags], cwd=root, stdout=out, stderr=out,
                                            timeout=2400)
                    codes.append(result.returncode)
                except subprocess.TimeoutExpired:
                    codes.append('timeout')
                if codes[-1] != 0:
                    break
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
    elif any(code != 0 for code in codes):
        caught.append(name)
        verdict = 'caught'
    else:
        missed.append(name)
        verdict = 'MISSED'
    print(f'{name}: {verdict}', flush=True)

print(f'\ndom receivers mutants: {len(caught)} caught, {len(missed)} missed, {len(unbuilt)} did not build')
if missed:
    print('missed: ' + ', '.join(missed))
if unbuilt:
    print('did not build: ' + ', '.join(unbuilt))
sys.exit(1 if missed or unbuilt else 0)
