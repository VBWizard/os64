#!/usr/bin/env python3
"""One deliberate break at a time to a member running in its own realm
(IFRAME.md F.7.21): patch 0051's JS_NewCFunctionDataOwnRealm, which hands a
data function's body the context it was made in, and libdom's makers that
use it. A mutant is CAUGHT when its suite fails, MISSED when it passes,
which means a case is missing and gets written. A build failure is neither.

An engine mutant edits the patch, and the manifest's digest of the patch is
rewritten to match, as js_prepare.py refuses a patch whose bytes are not
the ones the manifest names; both files are put back byte for byte,
whatever happens. Run it from a clean tree, never beside another harness
that edits the same tree, or through tools/mutants_parallel.py
test_own_realm_mutants.py:4 for isolated workers.

Four of the sites the table moves have no mutant, because breaking them
changes nothing a page or the host can see: libdom's form validator is
called only by libdom, through os64_js_realm_call in its own realm, so the
caller's context and its own are one; MessagePort's onmessage setter only
calls the setter it wraps, an own-realm accessor, so what it throws is
that setter's; and the getters of `window` and `top` make nothing in the
context they are handed, answer any receiver, a cross-origin one
included, and throw only for a closed binding, which these suites do not
stage across realms.
"""
import argparse
import hashlib
import json
import pathlib
import re
import subprocess

parser = argparse.ArgumentParser()
parser.add_argument('--logs', type=pathlib.Path, default=pathlib.Path('/tmp/own-realm-mutants'))
parser.add_argument('--only', help='run the mutants whose name contains this, or any of these, comma-separated')
args = parser.parse_args()
root = pathlib.Path(__file__).resolve().parent.parent
args.logs.mkdir(parents=True, exist_ok=True)

PATCH = 'userland/libjs/patches/0051-own-realm-data-functions.patch'
MANIFEST = 'userland/libjs/manifest.json'
CORE = 'userland/libdom/core.c'
CLASSIC = 'userland/libdom/classic.c'
CSS = 'userland/libdom/css.c'
EVENT = 'userland/libdom/event.c'
FETCH = 'userland/libdom/fetch.c'
VIEW = 'userland/libdom/view.c'
CUSTOM = 'userland/libdom/custom.c'
WINDOW_PROXY = 'userland/libdom/window_proxy.inc'
LOCATION_EXOTIC = 'userland/libdom/location_exotic.inc'
JS = 'bash tools/test_js_runtime_host.sh'
DOM = 'bash tools/test_dom_host.sh --own-realm'
PROXY = 'bash tools/test_dom_host.sh --window-proxy'
AUTHORITY = 'bash tools/test_dom_host.sh --window-authority'
GEOMETRY = 'YONDER_FRAMES=on YONDER_FRAMES_ONLY=geometry bash tools/test_yonder_scripts_host.sh'

OWN = 'JS_NewCFunctionDataOwnRealm('
PLAIN = 'JS_NewCFunctionData('
# d_method_named's maker, told from d_method's by the name it defines next.
NAMED = ('magic = d_window_member_magic(dom, ctx, target, name, magic, 0);\n    JSValue function = {}ctx, fn, argc, '
         'magic, 1, &dom->anchor->value);\n    if (JS_IsException(function)) return -1;\n'
         '    name_host_function((const void *)fn, magic, "", name);\n    JSValue text')
NAMED_OWN = NAMED.format(OWN)
NAMED_PLAIN = NAMED.format(PLAIN)
# window_cross_descriptor's maker, and the read of the target's own property
# a mutant puts back in front of it, keeping what it read when {} holds.
CROSS_MAKER = ('                value = ' + OWN + 'realm, window_cross_call,\n'
               '                    key == 12 || i == 2 ? 1 : 0, (int)key | (i == 2 ? D_SET : 0), 1, &target->anchor->value);')
CROSS_STORED = ('                JSValue held = method ? JS_GetProperty(ctx, target->window->value, proxy->keys[key]) : JS_UNDEFINED;\n'
                '                value = {} ? held : (JS_FreeValue(ctx, held), ' + OWN + 'realm, window_cross_call,\n'
                '                    key == 12 || i == 2 ? 1 : 0, (int)key | (i == 2 ? D_SET : 0), 1, &target->anchor->value));')

mutants = [
    # The engine: the flag reaches the body on both of the dispatcher's
    # paths, is set by its maker alone, and is clear for every other.
    ('engine-hooked-body-gets-the-caller', PATCH,
     '+        result = s->func(s->own_realm ? s->realm : ctx, this_val, argc, arg_buf, s->magic, s->data);\n'
     '         hooks->native_leave(opaque);',
     '+        result = s->func(ctx, this_val, argc, arg_buf, s->magic, s->data);\n'
     '         hooks->native_leave(opaque);', JS),
    ('engine-plain-body-gets-the-caller', PATCH,
     '+           incoming ctx, NATIVE_CALLER the realm current before the call. */\n'
     '+        result = s->func(s->own_realm ? s->realm : ctx, this_val, argc, arg_buf, s->magic, s->data);',
     '+           incoming ctx, NATIVE_CALLER the realm current before the call. */\n'
     '+        result = s->func(ctx, this_val, argc, arg_buf, s->magic, s->data);', JS),
    ('engine-maker-sets-nothing', PATCH,
     '+        s->own_realm = TRUE;', '+        s->own_realm = FALSE;', JS),
    ('engine-every-data-function-is-own-realm', PATCH,
     '+    s->own_realm = FALSE;', '+    s->own_realm = TRUE;', JS),
    # libdom: each maker the table moves, put back to the caller's context.
    ('dom-method-runs-in-the-caller', CORE,
     'magic = d_window_member_magic(dom, ctx, target, name, magic, 0);\n    JSValue function = ' + OWN + 'ctx, fn, argc, magic, 1, &dom->anchor->value);\n    if (JS_IsException(function)) return -1;\n    name_host_function((const void *)fn, magic, "", name);\n    return',
     'magic = d_window_member_magic(dom, ctx, target, name, magic, 0);\n    JSValue function = ' + PLAIN + 'ctx, fn, argc, magic, 1, &dom->anchor->value);\n    if (JS_IsException(function)) return -1;\n    name_host_function((const void *)fn, magic, "", name);\n    return', DOM),
    ('dom-named-method-runs-in-the-caller', CORE, NAMED_OWN, NAMED_PLAIN, DOM),
    ('dom-getter-runs-in-the-caller', CORE,
     'JSValue get = ' + OWN + 'ctx, fn, 0, get_magic, 1, &dom->anchor->value);',
     'JSValue get = ' + PLAIN + 'ctx, fn, 0, get_magic, 1, &dom->anchor->value);', DOM),
    ('dom-setter-runs-in-the-caller', CORE,
     'set = ' + OWN + 'ctx, fn, 1, set_magic, 1, &dom->anchor->value);',
     'set = ' + PLAIN + 'ctx, fn, 1, set_magic, 1, &dom->anchor->value);', DOM),
    ('authority-kept-getter-runs-in-the-caller', CORE,
     OWN + 'ctx, held_get,', PLAIN + 'ctx, held_get,', AUTHORITY),
    ('dom-image-runs-in-the-caller', CLASSIC,
     OWN + 'ctx,classic,2,C_IMAGE,', PLAIN + 'ctx,classic,2,C_IMAGE,', DOM),
    ('dom-legacy-arguments-runs-in-the-caller', CLASSIC,
     OWN + 'ctx,classic,0,C_LEGACY_ARGUMENTS,', PLAIN + 'ctx,classic,0,C_LEGACY_ARGUMENTS,', DOM),
    ('dom-css-runs-in-the-caller', CSS,
     OWN + 'ctx, css_member,', PLAIN + 'ctx, css_member,', DOM),
    ('dom-event-runs-in-the-caller', EVENT,
     OWN + 'ctx, event_construct,', PLAIN + 'ctx, event_construct,', DOM),
    ('dom-handler-getter-runs-in-the-caller', EVENT,
     OWN + 'ctx, named_handler_property, 0, 0,', PLAIN + 'ctx, named_handler_property, 0, 0,', DOM),
    ('dom-handler-setter-runs-in-the-caller', EVENT,
     OWN + 'ctx, named_handler_property, 1, D_SET,', PLAIN + 'ctx, named_handler_property, 1, D_SET,', DOM),
    ('dom-iterator-next-runs-in-the-caller', FETCH,
     'JSValue function = ' + OWN + 'ctx, fn, 0, magic, 1,', 'JSValue function = ' + PLAIN + 'ctx, fn, 0, magic, 1,', DOM),
    ('dom-scroll-setter-runs-in-the-caller', VIEW,
     OWN + 'ctx, element_scroll_member,', PLAIN + 'ctx, element_scroll_member,', DOM),
    ('dom-reactions-trampoline-runs-in-the-caller', CUSTOM,
     OWN + 'ctx, trampoline,', PLAIN + 'ctx, trampoline,', DOM),
    # The cross-origin descriptors' copies, made for the reader: a sibling
    # calling another reader's copy gets that reader's error.
    ('proxy-cross-method-runs-in-the-caller', WINDOW_PROXY,
     OWN + 'realm, window_cross_call,', PLAIN + 'realm, window_cross_call,', PROXY),
    ('proxy-cross-location-runs-in-the-caller', LOCATION_EXOTIC,
     OWN + 'realm, location_cross_call,', PLAIN + 'realm, location_cross_call,', PROXY),
    # What a cross-origin reader obtains is a primitive, a proxy or its own
    # realm's (IFRAME.md F.7.21, the table): never what the target stored
    # under a method's name, an object or a replacement function; a method
    # named for its operation; every copy made in the reader's realm.
    ('proxy-cross-method-gives-the-stored-object', WINDOW_PROXY, CROSS_MAKER,
     CROSS_STORED.format('JS_IsObject(held) && !JS_IsFunction(ctx, held)'), PROXY),
    ('proxy-cross-method-gives-the-stored-function', WINDOW_PROXY, CROSS_MAKER,
     CROSS_STORED.format('JS_IsFunction(ctx, held)'), PROXY),
    ('proxy-cross-method-unnamed', WINDOW_PROXY,
     'if (method && !JS_IsException(value)) {', 'if (false && method && !JS_IsException(value)) {', PROXY),
    ('proxy-cross-copy-made-in-the-target', WINDOW_PROXY,
     OWN + 'realm, window_cross_call,', OWN + 'target->own_context, window_cross_call,', PROXY),
    ('proxy-cross-location-made-in-the-target', LOCATION_EXOTIC,
     'os64_js_realm_context(source->realm, OS64_JS_ABI_ID, &out);',
     'os64_js_realm_context(e->dom->realm, OS64_JS_ABI_ID, &out);', PROXY),
    # The two the other suites hold: the refusal of a cross-origin receiver
    # and the parent's matchMedia through a frame's window.
    ('authority-refusal-runs-in-the-caller', CORE,
     'magic = d_window_member_magic(dom, ctx, target, name, magic, 0);\n    JSValue function = ' + OWN + 'ctx, fn, argc, magic, 1, &dom->anchor->value);\n    if (JS_IsException(function)) return -1;\n    name_host_function((const void *)fn, magic, "", name);\n    return',
     'magic = d_window_member_magic(dom, ctx, target, name, magic, 0);\n    JSValue function = ' + PLAIN + 'ctx, fn, argc, magic, 1, &dom->anchor->value);\n    if (JS_IsException(function)) return -1;\n    name_host_function((const void *)fn, magic, "", name);\n    return', AUTHORITY),
    ('geometry-match-media-runs-in-the-caller', CORE, NAMED_OWN, NAMED_PLAIN, GEOMETRY),
]


# A build that failed, read from the suite's log: the suites exit 1 for a
# failed build and for a failed case alike, so the log is all there is.
# WHEN IN DOUBT IT READS AS "did not build", NEVER AS CAUGHT: a mutant that
# never built has proved nothing, and counting it caught hides that. So it
# takes every form a compiler, the linker or make gives a failure: a
# diagnostic with a file and a line, with or without a column (not a
# sanitizer's "runtime error:"), the compiler driver's and the linker's
# own, make's "***" (the suites run make only to build), an unresolved
# symbol, a refused patch, a missing file. A case's message may say
# "error:" too ("its own realm's error: status=2"); its line starts with
# words, never with a file and a line number.
BUILD_FAILED = re.compile(
    r'^\S+:\d+(?::\d+)?: (?:fatal )?error:|collect2: error:|cc1: (?:fatal )?error:|\bld: |'
    r'make(?:\[\d+\])?: \*\*\*|undefined reference|QuickJS patch failed|No such file', re.M)


def manifest_with_digest(text, data):
    manifest = json.loads(text)
    old = next(e['sha256'] for e in manifest['patches'] if e['path'] == PATCH.split('libjs/', 1)[1])
    if text.count(old) != 1:
        raise SystemExit('manifest: expected one digest of patch 0051')
    return text.replace(old, hashlib.sha256(data).hexdigest())


wanted = None if not args.only else [w for w in args.only.split(',') if w]
failed = False
for name, path, old, new, suite in mutants:
    if wanted is not None and not any(w in name for w in wanted):
        continue
    source = root / path
    original = source.read_bytes()
    manifest = root / MANIFEST
    manifest_original = manifest.read_bytes()
    text = original.decode()
    if text.count(old) != 1:
        raise SystemExit(f'{name}: expected one mutation site in {path}, got {text.count(old)}')
    try:
        mutated = text.replace(old, new).encode()
        source.write_bytes(mutated)
        if path == PATCH:
            manifest.write_text(manifest_with_digest(manifest_original.decode(), mutated))
        with (args.logs / f'{name}.log').open('w') as log:
            try:
                result = subprocess.run(suite, shell=True, cwd=root, stdout=log, stderr=subprocess.STDOUT,
                                        timeout=2400)
            except subprocess.TimeoutExpired:
                print(f'{name}: timed out', flush=True)
                failed = True
                continue
        output = (args.logs / f'{name}.log').read_text(errors='replace')
        if BUILD_FAILED.search(output):
            verdict = 'did not build'
        elif result.returncode == 0:
            verdict = 'MISSED'
        elif re.search(r'FAIL|realm script|ERROR: AddressSanitizer|runtime error:', output):
            verdict = 'caught'
        else:
            verdict = 'unclassified failure'
        print(f'{name}: {verdict}', flush=True)
        failed |= verdict != 'caught'
    finally:
        source.write_bytes(original)
        manifest.write_bytes(manifest_original)
        if source.read_bytes() != original or manifest.read_bytes() != manifest_original:
            raise SystemExit('restoration failed')
raise SystemExit(failed)
