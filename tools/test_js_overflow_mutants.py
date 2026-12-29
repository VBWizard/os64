#!/usr/bin/env python3
"""Break what libjs patch 0075 says of a stack that ran out, one rule at a
time: each mutant must fail tools/test_js_overflow_host.sh; one that builds
no longer is not a catch.

    tools/mutants_parallel.py test_js_overflow_mutants.py:4
    tools/mutants_parallel.py test_js_overflow_mutants.py:2 --only name-one,name-two

A mutant edits the patch, so it keeps each hunk's line counts, and it
carries the patch's new hash into the manifest, or the build refuses the
patch before any case runs. Direct execution restores both files' exact
bytes after each case, including on interruption.
"""
import argparse
import hashlib
import pathlib
import re
import subprocess

parser = argparse.ArgumentParser()
parser.add_argument('--only')
parser.add_argument('--logs', type=pathlib.Path, default=pathlib.Path('/tmp/overflow-mutants'))
args = parser.parse_args()
root = pathlib.Path(__file__).resolve().parent.parent
args.logs.mkdir(parents=True, exist_ok=True)
PATCH = 'userland/libjs/patches/0075-stack-overflow-range-error.patch'
MANIFEST = 'userland/libjs/manifest.json'
SUITE = 'tools/test_js_overflow_host.sh'
CASE_SECONDS = 900
CHECK = '+    if (s->stack_overflow || js_check_stack_overflow(s->ctx->rt, 0)) {\n'
THROW = '+        return js_parse_stack_overflow(s);\n'

sources = {path: (root / path).read_bytes() for path in (PATCH, MANIFEST)}
patch_text = sources[PATCH].decode()
# The parser's check stands before JSON's.
parser_at = patch_text.index(CHECK)
json_at = patch_text.index(CHECK, parser_at + 1)
PARSER_HUNK = patch_text[patch_text.rindex('@@ -', 0, parser_at):patch_text.rindex('@@ -', 0, json_at)]
JSON_HUNK = patch_text[patch_text.rindex('@@ -', 0, json_at):patch_text.index(THROW, json_at) + len(THROW)]

mutants = [
    ('kind-an-internal-error', '+    return JS_ThrowRangeError(ctx, js_v8(ctx) ?', '+    return JS_ThrowInternalError(ctx, js_v8(ctx) ?'),
    ('words-quickjss-under-v8', 'js_v8(ctx) ? JS_V8_STACK_OVERFLOW : "stack overflow"',
     '(0 && js_v8(ctx)) ? JS_V8_STACK_OVERFLOW : "stack overflow"'),
    ('words-v8s-in-the-default', 'js_v8(ctx) ? JS_V8_STACK_OVERFLOW : "stack overflow"',
     '(1 || js_v8(ctx)) ? JS_V8_STACK_OVERFLOW : "stack overflow"'),
    ('parser-a-syntax-error', PARSER_HUNK, PARSER_HUNK.replace(THROW, '+        return js_parse_error(s, "stack overflow");\n')),
    ('json-a-syntax-error', JSON_HUNK, JSON_HUNK.replace(THROW, '+        return js_parse_error(s, "stack overflow");\n')),
    ('parse-goes-on-in-words', '+    if (s->stack_overflow)\n', '+    if (0 && s->stack_overflow)\n'),
    ('literal-a-syntax-error', '+                if (s->ctx->rt->regexp_stack_overflow)\n',
     '+                if (0 && s->ctx->rt->regexp_stack_overflow)\n'),
    ('literal-reads-an-old-mark', '+            s->ctx->rt->regexp_stack_overflow = FALSE;\n',
     '+            (void)s->ctx->rt->regexp_stack_overflow;\n'),
    ('mark-never-left', '+    ctx->rt->regexp_stack_overflow = TRUE;\n', '+    ctx->rt->regexp_stack_overflow = FALSE;\n'),
    ('many-arguments-in-quickjss-words', '+        if (js_v8(ctx))\n', '+        if (0 && js_v8(ctx))\n'),
    ('many-arguments-in-v8s-words-by-default', '+        if (js_v8(ctx))\n', '+        if (1 || js_v8(ctx))\n'),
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
