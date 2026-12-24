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
tripwire gone and admitting a caller with no settings, a kind's object
left out of the walk, and each member that resolves its receiver (History,
the Selection API, crypto.subtle) asking its own window again, or making
what it hands back in the member's realm.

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

mutants = [
    ('receiver-own-window-answered', CORE_C,
     '        d_throw_receiver(ctx, expected);\n        return NULL;\n    }\n    return owner;\n',
     '        d_throw_receiver(ctx, expected);\n        return NULL;\n    }\n    return dom;\n', (DOOR,)),
    ('receiver-tripwire-dropped', CORE_C,
     '    if (!owner->binding_origin) return true;\n    os64_js_realm_t *realm = os64_js_query_settings_realm(&owner->query,',
     '    if (true) return true;\n    os64_js_realm_t *realm = os64_js_query_settings_realm(&owner->query,', (AUTHORITY,)),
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
