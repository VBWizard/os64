#!/usr/bin/env python3
"""One deliberate break at a time to the POLICIES Trusted Types asks about
(userland/libway/csp.c, way/csp.h) and to the engine's question before it
compiles a string (libjs patch 0072): docs/design/pending/TRUSTED_TYPES.md
§§ 5.2 and 5.9. The judges are tools/test_way_csp_host.sh and the JS runtime
host. A mutant is CAUGHT when its judge fails, MISSED when it passes, which
means a test is missing and gets written. A build failure is neither.

The shape is test_trusted_types_mutants.py's: a mutant is applied to the
tree's copy of its file, its judge is run, and the file is put back from the
bytes read before the change, checked byte for byte, whatever happens. A
libjs patch is pinned by its hash in libjs/manifest.json, so a mutant of
0072 writes the manifest's hash for it, and both files are put back. Run it
through tools/mutants_parallel.py, never beside another harness that edits
the same tree; the per-mutant logs are in --logs.
"""
import argparse
import hashlib
import json
import pathlib
import re
import subprocess
import sys

parser = argparse.ArgumentParser()
parser.add_argument('--logs', type=pathlib.Path, default=pathlib.Path('/tmp/way-csp-mutants'))
parser.add_argument('--only', help='run the mutants whose name contains this')
args = parser.parse_args()
root = pathlib.Path(__file__).resolve().parent.parent
args.logs.mkdir(parents=True, exist_ok=True)

CSP = 'tools/test_way_csp_host.sh'
JS = 'tools/test_js_runtime_host.sh'
CSP_C = 'userland/libway/csp.c'
COMPILE_PATCH = 'userland/libjs/patches/0072-host-can-compile.patch'
MANIFEST = 'userland/libjs/manifest.json'

mutants = [
    ('words-keep-case', CSP_C,
     'word[n] != \'\\0\' && lower(s.at[n]) == word[n]',
     'word[n] != \'\\0\' && s.at[n] == word[n]', (CSP,)),
    ('word-by-prefix', CSP_C,
     "    return n == s.length && word[n] == '\\0';",
     '    return n == s.length;', (CSP,)),
    ('form-feed-no-space', CSP_C, "c == '\\n' || c == '\\f' ||", "c == '\\n' ||", (CSP,)),
    ('directive-past-ascii-read', CSP_C,
     'if (!ascii(directive) || !token(&directive, &name)) continue;',
     'if ((ascii(directive) && false) || !token(&directive, &name)) continue;', (CSP,)),
    ('ascii-only-first-byte', CSP_C,
     '    for (size_t i = 0; i < s.length; i++)\n        if ((unsigned char)s.at[i] > 0x7F) return false;',
     '    for (size_t i = 0; i < s.length && i < 1; i++)\n        if ((unsigned char)s.at[i] > 0x7F) return false;',
     (CSP,)),
    ('grammar-any-byte', CSP_C, '        return false;\n    }\n    return true;\n}\n\n// Reads one policy',
     '        break;\n    }\n    return true;\n}\n\n// Reads one policy', (CSP,)),
    ('grammar-no-percent', CSP_C, " || c == '.' || c == '%')", " || c == '.')", (CSP,)),
    ('second-requires-read', CSP_C, '!requires_seen && is(name, "require', 'is(name, "require', (CSP,)),
    ('script-any-case', CSP_C,
     'word.length == 8 && os64_memcmp(word.at, "\'script\'", 8) == 0',
     'is(word, "\'script\'")', (CSP,)),
    ('requires-whatever-it-names', CSP_C,
     '            requires_seen = true;\n',
     '            requires_seen = out->requires = true;\n', (CSP,)),
    ('second-names-read', CSP_C, '!out->limits && is(name, "trusted-types")', 'is(name, "trusted-types")', (CSP,)),
    ('requires-nothing-not-kept', CSP_C,
     '    return requires_seen || out->limits;', '    return out->requires || out->limits;', (CSP,)),
    ('every-policy-kept', CSP_C, '    return requires_seen || out->limits;', '    return true;', (CSP,)),
    ('commas-not-split', CSP_C, "part(rest, ',', policy)", "part(rest, '\\0', policy)", (CSP,)),
    ('policy-not-trimmed', CSP_C, '        *policy = trim(*policy);\n', '', (CSP,)),
    ('grown-forgets-closed', CSP_C, '        next->closed = list->closed;\n', '', (CSP,)),
    ('grown-forgets-meta-length', CSP_C, '        next->meta_len = list->meta_len;\n', '', (CSP,)),
    ('closed-list-added-to', CSP_C,
     '    if (list != NULL && list->closed) return list;\n    Span rest = value, policy;',
     '    Span rest = value, policy;', (CSP,)),
    ('meta-no-cap', CSP_C, 'bool full = meta && text >', 'bool full = false && text >', (CSP,)),
    ('meta-cap-off-by-one', CSP_C, 'bool full = meta && text >', 'bool full = meta && text >=', (CSP,)),
    ('header-capped-too', CSP_C, 'bool full = meta && text >', 'bool full = text >', (CSP,)),
    ('no-memory-keeps-the-list', CSP_C,
     '    if (next == NULL) {\n        way_csp_release(list);\n        return closed();\n    }',
     '    if (next == NULL) return list;', (CSP,)),
    ('full-stays-open', CSP_C, '    if (full) {\n        next->closed = true;', '    if (full) {\n', (CSP,)),
    ('names-at-the-first-policy', CSP_C, '            entry.names += at;\n', '', (CSP,)),
    ('header-lines-as-sent', CSP_C, '        if (enforce && !meta) {', '        if (enforce && !meta && had > count + had) {', (CSP,)),
    ('meta-before-the-report-only', CSP_C, '        if (enforce && !meta) {', '        if (enforce) {', (CSP,)),
    ('report-only-enforced', CSP_C, '            entry.enforce = enforce;', '            entry.enforce = enforce || true;', (CSP,)),
    ('unread-line-ignored', CSP_C, '    if (next != NULL) next->closed = true;\n', '', (CSP,)),
    ('unread-report-line-closes', CSP_C,
     '    if (!enforce || (list != NULL && list->closed)) return list;',
     '    if (list != NULL && list->closed) return list;', (CSP,)),
    ('meta-is-report-only', CSP_C,
     'add(list, (Span){content, length}, true, true)', 'add(list, (Span){content, length}, false, true)', (CSP,)),
    ('hold-counts-nothing', CSP_C, '    if (!fixed(list)) list->holds++;\n', '', (CSP,)),
    ('copy-shares', CSP_C, '    if (fixed(list)) return true;\n', '    return true;\n', (CSP,)),
    ('closed-policy-not-listed', CSP_C, 'index >= list->count + (list->closed ? 1 : 0)', 'index >= list->count', (CSP,)),
    ('closed-policy-names-freely', CSP_C,
     '.requires = true, .limits = true, .names = ""}', '.requires = true, .names = ""}', (CSP,)),
    ('closed-requires-nothing', CSP_C, '    if (list->closed) return true;\n', '', (CSP,)),
    ('requires-by-the-first', CSP_C,
     '        if (list->entries[i].requires) return true;',
     '        return list->entries[i].requires;', (CSP,)),
    ('wildcard-any-name', CSP_C, "admitted = admitted || good;", 'admitted = true;', (CSP,)),
    ('name-outside-the-grammar', CSP_C, 'else if (good && word.length == length', 'else if (word.length == length',
     (CSP,)),
    ('name-by-prefix', CSP_C, 'else if (good && word.length == length', 'else if (good && word.length >= length',
     (CSP,)),
    ('duplicates-always', CSP_C, 'return admitted && (again || !taken);', 'return admitted && (again || !taken || true);', (CSP,)),
    ('duplicates-never', CSP_C, 'return admitted && (again || !taken);', 'return admitted && (!taken || (again && false));', (CSP,)),
    ('duplicates-admit-every-name', CSP_C, 'return admitted && (again || !taken);',
     'return (admitted && !taken) || again;', (CSP,)),
    ('eval-not-asked', COMPILE_PATCH,
     '+    if (rt->host_can_compile &&\n', '+    if (0 && rt->host_can_compile &&\n', (JS,)),
    ('eval-trusted-unsaid', COMPILE_PATCH, '+        trusted = TRUE;\n', '+        trusted = FALSE;\n', (JS,)),
    ('function-not-asked', COMPILE_PATCH,
     '+    if (ctx->rt->host_can_compile &&\n', '+    if (0 && ctx->rt->host_can_compile &&\n', (JS,)),
    ('function-asked-as-eval', COMPILE_PATCH,
     'host_can_compile(ctx, s, JS_HOST_COMPILE_FUNCTION,', 'host_can_compile(ctx, s, JS_HOST_COMPILE_EVAL,', (JS,)),
]


def pin(manifest_text, rel, patch_bytes):
    """The manifest with the patch's hash made the given bytes', as written."""
    manifest = json.loads(manifest_text)
    for entry in manifest['patches']:
        if rel.endswith(entry['path']):
            entry['sha256'] = hashlib.sha256(patch_bytes).hexdigest()
    return json.dumps(manifest, indent=2, ensure_ascii=False) + ('\n' if manifest_text.endswith('\n') else '')


caught, missed, unbuilt = [], [], []
manifest_path = root / MANIFEST
manifest_original = manifest_path.read_bytes()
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
        broken = text.replace(old, new)
        path.write_text(broken)
        if rel.endswith('.patch'):
            manifest_path.write_text(pin(manifest_original.decode(), rel, broken.encode()))
        with log.open('w') as out:
            for suite in suites:
                try:
                    result = subprocess.run(['bash', str(root / suite)], cwd=root, stdout=out, stderr=out, timeout=2400)
                    codes.append(result.returncode)
                except subprocess.TimeoutExpired:
                    codes.append('timeout')
                if codes[-1] != 0:
                    break
    finally:
        path.write_bytes(original)
        manifest_path.write_bytes(manifest_original)
        if path.read_bytes() != original or manifest_path.read_bytes() != manifest_original:
            print(f'{name}: {rel} or the manifest WAS NOT RESTORED', file=sys.stderr)
            sys.exit(2)
    body = log.read_text(errors='replace')
    # A compiler's error, not a sanitizer's "runtime error:", which is a catch.
    built = (re.search(r'\.(c|h|inc):\d+:\d+: error:', body) is None and 'undefined reference' not in body
             and 'QuickJS patch failed' not in body and 'QuickJS source hash mismatch' not in body)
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

print(f'\nway csp mutants: {len(caught)} caught, {len(missed)} missed, {len(unbuilt)} did not build')
if missed:
    print('missed: ' + ', '.join(missed))
if unbuilt:
    print('did not build: ' + ', '.join(unbuilt))
sys.exit(1 if missed or unbuilt else 0)
