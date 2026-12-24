#!/usr/bin/env python3
"""Break the console's rules one at a time (CHROME_LIKE.md CL.37 to CL.40):
each mutant must fail tools/test_js_console_host.sh; one that builds no
longer is not a catch.

    tools/mutants_parallel.py test_console_mutants.py:4
    tools/mutants_parallel.py test_console_mutants.py:2 --only name-one,name-two

Direct execution restores each source's exact bytes after each case,
including on interruption.
"""
import argparse
import hashlib
import pathlib
import re
import subprocess

parser = argparse.ArgumentParser()
parser.add_argument('--only')
parser.add_argument('--logs', type=pathlib.Path, default=pathlib.Path('/tmp/console-mutants'))
args = parser.parse_args()
root = pathlib.Path(__file__).resolve().parent.parent
args.logs.mkdir(parents=True, exist_ok=True)
CONSOLE = 'userland/libjs/runtime/console.inc'
RUNTIME = 'userland/libjs/runtime/runtime.c'
# A mutant of the engine patch carries its own hash into the manifest, or
# the build refuses the patch before any case runs.
PATCH = 'userland/libjs/patches/0066-console-value-kinds.patch'
MANIFEST = 'userland/libjs/manifest.json'
SUITE = 'tools/test_js_console_host.sh'
CASE_SECONDS = 900
mutants = [
    # What a script cannot catch leaves the call; the rest is the page's.
    ('clears-everything', CONSOLE,
     '    if (JS_IsUncatchableException(s->context) || observe(s->runtime)) return CONSOLE_FAILED;\n',
     '    if (false) return CONSOLE_FAILED;\n'),
    ('clears-the-uncatchable', CONSOLE,
     'if (JS_IsUncatchableException(s->context) || observe(s->runtime))',
     'if (observe(s->runtime))'),
    ('text-throw-propagated', CONSOLE,
     '    discard_exception(s->context);\n    s->caught = true;\n    return CONSOLE_STOPPED;',
     '    return CONSOLE_FAILED;'),
    ('formatter-throw-swallowed', CONSOLE,
     '                values[next] = JS_UNDEFINED;\n                result = CONSOLE_FAILED;',
     '                values[next] = JS_UNDEFINED;\n                discard_exception(context);'),
    ('tag-uncatchable-swallowed', CONSOLE,
     '    if (console_threw(s) == CONSOLE_FAILED) return CONSOLE_FAILED;\n    return console_text_value(s, JS_ToString(',
     '    (void)console_threw(s);\n    return console_text_value(s, JS_ToString('),
    ('read-uncatchable-skipped', CONSOLE,
     '            if (console_threw(s) == CONSOLE_FAILED) result = CONSOLE_FAILED;',
     '            (void)console_threw(s);'),
    # Each argument by itself: a failed one leaves no text, the next is
    # described; inside one, a read that throws is skipped to the next text.
    ('failure-kept', CONSOLE,
     '        s->used = used;\n        s->over = over;\n',
     '        (void)used;\n        s->over = over;\n'),
    ('failure-ends-the-line', CONSOLE,
     '        s->caught = false;\n    }\n    return CONSOLE_DESCRIBED;',
     '        s->caught = false;\n        return CONSOLE_STOPPED;\n    }\n    return CONSOLE_DESCRIBED;'),
    ('read-throw-stops-the-walk', CONSOLE,
     '            if (console_threw(s) == CONSOLE_FAILED) result = CONSOLE_FAILED;\n            continue;',
     '            result = console_threw(s);\n            continue;'),
    ('failed-walk-goes-on', CONSOLE,
     '    if (s->caught) {\n        JS_FreeValue(s->context, string);\n        return CONSOLE_STOPPED;\n    }\n',
     ''),
    ('v8-stack-after-a-failure', CONSOLE,
     '    if (JS_IsException(text) || s->caught) return console_text_value(s, text);',
     '    if (JS_IsException(text)) return console_text_value(s, text);'),
    ('empty-line-written', CONSOLE,
     '    if (result == CONSOLE_DESCRIBED && (s.used != s.indent || s.over != 0 || s.out_of_memory)) {',
     '    if (result == CONSOLE_DESCRIBED) {'),
    # One write a line, made whole first.
    ('line-in-pieces', CONSOLE,
     'written = write_output(realm, s.text, s.used);',
     'written = write_output(realm, s.text, s.used / 2) &&\n'
     '                  write_output(realm, s.text + s.used / 2, s.used - s.used / 2);'),
    # Each kind's text.
    ('proxy-as-object', CONSOLE,
     '    case JS_VALUE_KIND_PROXY:\n        console_text_put(s, "[object Proxy]", 14);\n        return CONSOLE_DESCRIBED;\n',
     ''),
    ('wrapper-by-tostring', CONSOLE,
     '        JSValue primitive = JS_GetWrappedPrimitive(s->context, value);',
     '        JSValue primitive = JS_ToString(s->context, value);'),
    ('symbol-object-plain', PATCH,
     '+    case JS_CLASS_SYMBOL:\n', '+    case JS_CLASS_SYMBOL + 1000:\n'),
    ('bigint-object-plain', PATCH,
     '+    case JS_CLASS_BIG_INT:\n', '+    case JS_CLASS_BIG_INT + 1000:\n'),
    ('error-without-tostring', CONSOLE,
     '    JSValue text = JS_ToString(s->context, error), stack = JS_UNDEFINED;',
     '    JSValue text = JS_NewString(s->context, "Error"), stack = JS_UNDEFINED;'),
    ('error-stack-by-get', CONSOLE,
     '    if (error_field(s->context, error, "stack", &stack) < 0) {',
     '    stack = JS_GetPropertyStr(s->context, error, "stack");\n    if (JS_IsException(stack)) {'),
    ('object-by-tostring', CONSOLE,
     '    JSValue text = JS_ObjectProtoToString(s->context, object);',
     '    JSValue text = JS_ToString(s->context, object);'),
    ('tag-throw-no-tostring', CONSOLE,
     '    return console_text_value(s, JS_ToString(s->context, object));\n}',
     '    return CONSOLE_STOPPED;\n}'),
    ('element-null-printed', CONSOLE,
     '    if (element && (JS_IsNull(value) || JS_IsUndefined(value))) return CONSOLE_DESCRIBED;',
     '    if (false && element) return CONSOLE_DESCRIBED;'),
    # The walk's limits.
    ('budget-10001', CONSOLE, '#define CONSOLE_ARRAY_BUDGET 10000u', '#define CONSOLE_ARRAY_BUDGET 10001u'),
    ('budget-per-array', CONSOLE,
     '    if (length < 0 || (uint64_t)length > s->budget) return CONSOLE_STOPPED;\n    s->budget -= (uint32_t)length;',
     '    if (length < 0 || (uint64_t)length > CONSOLE_ARRAY_BUDGET) return CONSOLE_STOPPED;'),
    ('depth-34', CONSOLE, '#define CONSOLE_ARRAY_DEPTH 33u', '#define CONSOLE_ARRAY_DEPTH 34u'),
    ('cycle-not-detected', CONSOLE,
     '        if (s->path[i] == self) return CONSOLE_DESCRIBED;',
     '        if (false && s->path[i] == self) return CONSOLE_DESCRIBED;'),
    ('text-cap-16383', CONSOLE, '#define CONSOLE_TEXT_CAP 16384u', '#define CONSOLE_TEXT_CAP 16383u'),
    ('cap-cuts-a-character', CONSOLE,
     '    if (take < size)\n        while (take != 0 && ((unsigned char)bytes[take] & 0xC0) == 0x80) take--;\n', ''),
    ('cap-backs-off-one-byte', CONSOLE,
     '        while (take != 0 && ((unsigned char)bytes[take] & 0xC0) == 0x80) take--;\n',
     '        if (take != 0 && ((unsigned char)bytes[take] & 0xC0) == 0x80) take--;\n'),
    # The Formatter.
    ('formatter-on-dir', RUNTIME,
     'return console_line(realm, context, NULL, 0, kind == CONSOLE_LOG, argc, args);',
     'return console_line(realm, context, NULL, 0, true, argc, args);'),
    ('d-as-string', CONSOLE,
     "    return directive == 'f' ? JS_ParseFloat(context, value) : JS_ParseIntDecimal(context, value);",
     "    return directive == 'f' ? JS_ParseFloat(context, value) : JS_StringFunction(context, value);"),
    ('c-shown', CONSOLE, "    return directive == 'c' || directive == '_';", "    return directive == '_';"),
    ('underscore-shown', CONSOLE, "    return directive == 'c' || directive == '_';", "    return directive == 'c';"),
    ('underscore-is-text', CONSOLE,
     "directive == 'o' || directive == 'O' || directive == 'c' || directive == '_';",
     "directive == 'o' || directive == 'O' || directive == 'c';"),
    ('o-converts', CONSOLE,
     "    return directive == 's' || directive == 'd' || directive == 'i' || directive == 'f';\n}",
     "    return directive == 's' || directive == 'd' || directive == 'i' || directive == 'f' || directive == 'o';\n}"),
    # Labels are DOMStrings.
    ('symbol-label-accepted', CONSOLE,
     '    if (JS_IsSymbol(args[0])) {\n        JS_ThrowTypeError(context, "Cannot convert a Symbol value to a string");\n'
     '        return JS_ATOM_NULL;\n    }',
     '    if (JS_IsSymbol(args[0])) return JS_ValueToAtom(context, args[0]);'),
    # The namespace.
    ('global-console-enumerable', RUNTIME,
     '        properties[count++].flags = JS_PROP_CONFIGURABLE | JS_PROP_WRITABLE;',
     '        properties[count++].flags = JS_PROP_C_W_E;'),
    # The uncaught report.
    ('uncaught-error-tostring', RUNTIME,
     '    if (kind == JS_VALUE_KIND_ERROR) {\n        diagnostic_error(context, value, out);',
     '    if (false) {\n        diagnostic_error(context, value, out);'),
    ('uncaught-proxy-tostring', RUNTIME,
     '    } else if (kind == JS_VALUE_KIND_PROXY) {',
     '    } else if (false) {'),
    # The name and the message: the first on the whole chain, as data.
    ('walker-eight-levels', RUNTIME,
     '    while (JS_IsObject(at) && JS_GetValueKind(context, at) != JS_VALUE_KIND_PROXY) {',
     '    for (int level = 0; level < 8 && JS_IsObject(at) && JS_GetValueKind(context, at) != JS_VALUE_KIND_PROXY;'
     ' level++) {'),
    ('walker-asks-a-proxy', RUNTIME,
     '    while (JS_IsObject(at) && JS_GetValueKind(context, at) != JS_VALUE_KIND_PROXY) {',
     '    while (JS_IsObject(at)) {'),
    ('walker-takes-non-string', RUNTIME,
     '            if (!(desc.flags & JS_PROP_GETSET) && JS_IsString(desc.value)) *out = desc.value;',
     '            if (!(desc.flags & JS_PROP_GETSET)) *out = desc.value;'),
    ('no-name-is-error', RUNTIME,
     '    if (name_length == 0 || message_length == 0) {',
     '    if (name_length == 0) name = "Error", name_length = 5;\n'
     '    if (name_length == 0 || message_length == 0) {'),
]
sources = {path: (root / path).read_bytes() for path in (CONSOLE, RUNTIME, PATCH, MANIFEST)}
failed = False
for name, path, old, new in mutants:
    if args.only and args.only not in name:
        continue
    text = sources[path].decode()
    if text.count(old) != 1:
        raise SystemExit(f'{name}: expected one mutation site in {path}, got {text.count(old)}')
    try:
        (root / path).write_text(text.replace(old, new))
        if path == PATCH:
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
        if re.search(r'(?<!runtime )error:|undefined reference|not found|No such file', output):
            verdict = 'did not build'
        elif result.returncode == 0:
            verdict = 'MISSED'
        elif re.search(r'FAIL:|ERROR: AddressSanitizer|runtime error:|libjs: engine invariant failure:', output):
            verdict = 'caught'
        else:
            verdict = 'unclassified failure'
        print(f'{name}: {verdict}', flush=True)
        failed |= verdict != 'caught'
    finally:
        for touched in (path, MANIFEST) if path == PATCH else (path,):
            (root / touched).write_bytes(sources[touched])
            if (root / touched).read_bytes() != sources[touched]:
                raise SystemExit(f'{touched}: restoration failed')
raise SystemExit(failed)
