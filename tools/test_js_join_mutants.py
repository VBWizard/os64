#!/usr/bin/env python3
"""Break the join's cycle check one rule at a time (CHROME_LIKE.md CL.41,
libjs patch 0067): each mutant must fail tools/test_js_join_host.sh; one
that builds no longer is not a catch.

    tools/mutants_parallel.py test_js_join_mutants.py:4
    tools/mutants_parallel.py test_js_join_mutants.py:2 --only name-one,name-two

A mutant edits the patch, so it keeps each hunk's line counts or rewrites
the hunk whole, and it carries the patch's new hash into the manifest, or
the build refuses the patch before any case runs. Direct execution
restores both files' exact bytes after each case, including on
interruption.
"""
import argparse
import hashlib
import pathlib
import re
import subprocess

parser = argparse.ArgumentParser()
parser.add_argument('--only')
parser.add_argument('--logs', type=pathlib.Path, default=pathlib.Path('/tmp/join-mutants'))
args = parser.parse_args()
root = pathlib.Path(__file__).resolve().parent.parent
args.logs.mkdir(parents=True, exist_ok=True)
PATCH = 'userland/libjs/patches/0067-join-cycle-set.patch'
MANIFEST = 'userland/libjs/manifest.json'
SUITE = 'tools/test_js_join_host.sh'
CASE_SECONDS = 900


def lines(*rows):
    return ''.join(row + '\n' for row in rows)


sources = {path: (root / path).read_bytes() for path in (PATCH, MANIFEST)}
patch_text = sources[PATCH].decode()


def starts(first):
    """Where the patch's hunk whose first line is `first` starts, in the
    engine before the patch and after it."""
    found = re.findall(r'^@@ -(\d+),\d+ \+(\d+),\d+ @@\n' + re.escape(first) + '\n', patch_text, re.M)
    if len(found) != 1:
        raise SystemExit(f'expected one hunk starting {first!r} in {PATCH}, got {len(found)}')
    return int(found[0][0]), int(found[0][1])


# A hunk a mutant moves keeps the patch's line numbers, so it applies where
# it is written and never by offset.
ARRAY_AT = starts('     JSValue obj, sep = JS_UNDEFINED, el;')
ASKED_AT = starts('         else')
TYPED_AT = starts('         newlen = p->u.array.count;')
ASK = (
    '+    /* os64: V8 asks after the length and the separator, before any element */',
    '+    if (js_join_enter(ctx, &frame, obj)) {',
    '+        JS_FreeValue(ctx, sep);',
    '+        JS_FreeValue(ctx, obj);',
    '+        return JS_AtomToString(ctx, JS_ATOM_empty_string);',
    '+    }',
)
DECLARED = lines(
    f'@@ -{ARRAY_AT[0]},6 +{ARRAY_AT[1]},7 @@',
    '     JSValue obj, sep = JS_UNDEFINED, el;',
    '     StringBuffer b_s, *b = &b_s;',
    '     JSString *p = NULL;',
    '+    JSJoinFrame frame;',
    '     int64_t i, n;',
    '     int c;',
    ' ',
)
ASKED = lines(
    f'@@ -{ASKED_AT[0]},6 +{ASKED_AT[1]},12 @@',
    '         else',
    '             c = -1;',
    '     }',
    *ASK,
    '     string_buffer_init(ctx, b, 0);',
    ' ',
    '     for(i = 0; i < n; i++) {',
)
# The set's two functions, from the frame's type to the end of the leave.
SET_START, SET_END = '+} JSJoinFrame;\n', '+    ctx->join_frames = frame->outer;\n'
SET = patch_text[patch_text.index(SET_START):patch_text.index(SET_END) + len(SET_END)]
NOT_ENTERED = '(frame.receiver = NULL, frame.outer = ctx->join_frames, ctx->join_frames = &frame, FALSE)'

mutants = [
    # When it asks: after the length and the separator, before any element.
    ('check-before-the-length', DECLARED + ASKED, lines(
        f'@@ -{ARRAY_AT[0]},10 +{ARRAY_AT[1]},17 @@',
        '     JSValue obj, sep = JS_UNDEFINED, el;',
        '     StringBuffer b_s, *b = &b_s;',
        '     JSString *p = NULL;',
        '+    JSJoinFrame frame;',
        '     int64_t i, n;',
        '     int c;',
        ' ',
        '     obj = JS_ToObject(ctx, this_val);',
        *ASK,
        '     if (js_get_length64(ctx, &n, obj))',
        '         goto exception;',
        ' ',
    )),
    ('check-before-the-separator', ASKED, lines(
        f'@@ -{ARRAY_AT[0] + 7},6 +{ARRAY_AT[1] + 8},12 @@',
        '     if (js_get_length64(ctx, &n, obj))',
        '         goto exception;',
        ' ',
        *ASK,
        "     c = ',';    /* default separator */",
        '     if (!toLocaleString && argc > 0 && !JS_IsUndefined(argv[0])) {',
        '         sep = JS_ToString(ctx, argv[0]);',
    )),
    ('typed-check-before-the-separator',
     lines(
        f'@@ -{TYPED_AT[0]},6 +{TYPED_AT[1]},11 @@',
        '         newlen = p->u.array.count;',
        '         len = min_int(len, newlen);',
        '     }',
        '+    /* os64: in the realm\'s set with the Arrays, as V8 keeps a typed array */',
        '+    if (js_join_enter(ctx, &frame, this_val)) {',
        '+        JS_FreeValue(ctx, sep);',
        '+        return JS_AtomToString(ctx, JS_ATOM_empty_string);',
        '+    }',
        '     string_buffer_init(ctx, b, 0);',
        ' ',
        '     /* XXX: optimize with direct access */',
     ),
     lines(
        f'@@ -{TYPED_AT[0] - 15},6 +{TYPED_AT[1] - 15},11 @@',
        '     if (typed_array_is_oob(p))',
        '         return JS_ThrowTypeErrorArrayBufferOOB(ctx);',
        '     len = oldlen = newlen = p->u.array.count;',
        '+    /* os64: in the realm\'s set with the Arrays, as V8 keeps a typed array */',
        '+    if (js_join_enter(ctx, &frame, this_val)) {',
        '+        JS_FreeValue(ctx, sep);',
        '+        return JS_AtomToString(ctx, JS_ATOM_empty_string);',
        '+    }',
        ' ',
        "     c = ',';    /* default separator */",
        '     if (!toLocaleString && argc > 0 && !JS_IsUndefined(argv[0])) {',
     )),
    # What it asks: whether this realm is joining this very object.
    ('no-check', '+        if (at->receiver == p)\n', '+        if (0 && at->receiver == p)\n'),
    ('only-arrays-checked', '+        if (at->receiver == p)\n',
     '+        if (at->receiver == p && p->class_id == JS_CLASS_ARRAY)\n'),
    ('proxy-target-compared', '+    JSObject *p = JS_VALUE_GET_OBJ(receiver);\n',
     '+    JSObject *p = JS_VALUE_GET_OBJ(receiver); if (p->class_id == JS_CLASS_PROXY) '
     'p = JS_VALUE_GET_OBJ(p->u.proxy_data->target);\n'),
    ('one-list-for-every-realm', SET, SET.replace('ctx->join_frames', 'js_join_one_list')
     .replace(SET_START, '+} JSJoinFrame; static JSJoinFrame *js_join_one_list;\n')
     .replace('+    JSJoinFrame *at;\n', '+    JSJoinFrame *at; (void)ctx;\n')
     .replace('+    js_join_one_list = frame->outer;\n', '+    (void)ctx; js_join_one_list = frame->outer;\n')),
    # What it answers: "", reading no element.
    ('found-reads-an-element', '+        JS_FreeValue(ctx, obj);\n+        return JS_AtomToString(',
     '+        el = JS_GetPropertyUint32(ctx, obj, 0); JS_FreeValue(ctx, el); JS_FreeValue(ctx, obj);\n'
     '+        return JS_AtomToString('),
    # Who is in the set: toLocaleString and the typed arrays with the Arrays.
    ('to-locale-string-not-in-the-set', '+    if (js_join_enter(ctx, &frame, obj)) {\n',
     f'+    if (toLocaleString ? {NOT_ENTERED} : js_join_enter(ctx, &frame, obj)) {{\n'),
    ('typed-not-in-the-set', '+    if (js_join_enter(ctx, &frame, this_val)) {\n',
     f'+    if ({NOT_ENTERED}) {{\n'),
    # Every way out takes the frame out. A frame left behind still names its
    # receiver on the dead stack, so the join of the same object that follows
    # at once from the same call depth reads "": the runtime host's
    # kJoinWaysOut cases, one runtime each, run before anything else joins
    # ("join: an Array's join that returns takes its frame out" and its three
    # siblings). A later join in that realm would walk whatever the dead
    # stack holds by then, which is why those cases come first.
    ('array-success-keeps-the-frame',
     '+    js_join_leave(ctx, &frame);\n     JS_FreeValue(ctx, sep);\n     JS_FreeValue(ctx, obj);\n',
     '+    (void)frame;\n     JS_FreeValue(ctx, sep);\n     JS_FreeValue(ctx, obj);\n'),
    ('typed-success-keeps-the-frame',
     '+    js_join_leave(ctx, &frame);\n     JS_FreeValue(ctx, sep);\n     return string_buffer_end(b);\n',
     '+    (void)frame;\n     JS_FreeValue(ctx, sep);\n     return string_buffer_end(b);\n'),
    ('array-fail-keeps-the-frame',
     '     JS_FreeValue(ctx, obj);\n     return string_buffer_end(b);\n \n fail:\n+    js_join_leave(ctx, &frame);\n',
     '     JS_FreeValue(ctx, obj);\n     return string_buffer_end(b);\n \n fail:\n+    (void)frame;\n'),
    ('typed-fail-keeps-the-frame',
     '     JS_FreeValue(ctx, sep);\n     return string_buffer_end(b);\n \n fail:\n+    js_join_leave(ctx, &frame);\n',
     '     JS_FreeValue(ctx, sep);\n     return string_buffer_end(b);\n \n fail:\n+    (void)frame;\n'),
]
failed = False
for name, old, new in mutants:
    if args.only and not any(part in name for part in args.only.split(',')):
        continue
    text = sources[PATCH].decode()
    if text.count(old) != 1:
        raise SystemExit(f'{name}: expected one mutation site in {PATCH}, got {text.count(old)}')
    try:
        (root / PATCH).write_text(text.replace(old, new))
        was = hashlib.sha256(sources[PATCH]).hexdigest()
        now = hashlib.sha256((root / PATCH).read_bytes()).hexdigest()
        (root / MANIFEST).write_text(sources[MANIFEST].decode().replace(was, now))
        with (args.logs / f'{name}.log').open('w') as log:
            try:
                result = subprocess.run(['bash', SUITE], cwd=root, stdout=log, stderr=subprocess.STDOUT,
                                        timeout=CASE_SECONDS)
            except subprocess.TimeoutExpired:
                print(f'{name}: timed out', flush=True)
                failed = True
                continue
        output = (args.logs / f'{name}.log').read_text()
        if re.search(r'(?<!runtime )error:|undefined reference|not found|No such file|patch.*(FAILED|failed)',
                     output):
            verdict = 'did not build'
        elif result.returncode == 0:
            verdict = 'MISSED'
        elif re.search(r'FAIL:|ERROR: AddressSanitizer|runtime error:|libjs: engine invariant failure', output):
            verdict = 'caught'
        else:
            verdict = 'unclassified failure'
        print(f'{name}: {verdict}', flush=True)
        failed |= verdict != 'caught'
    finally:
        for touched in (PATCH, MANIFEST):
            (root / touched).write_bytes(sources[touched])
            if (root / touched).read_bytes() != sources[touched]:
                raise SystemExit(f'{touched}: restoration failed')
raise SystemExit(failed)
