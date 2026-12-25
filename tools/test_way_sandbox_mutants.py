#!/usr/bin/env python3
"""One deliberate break at a time to libway's sandbox word
(userland/libway/sandbox.c: each token's lifts, the split, case, whole-token
matching, NULL and the length bound, and what a response's
Content-Security-Policy refuses), against tools/test_way_sandbox_host.sh:
a mutant is CAUGHT when the suite fails, MISSED when it passes, which means a
test is missing and gets written. A build failure is neither. A mutant that
loops forever is caught by the timeout.

The shape is test_frame_policy_mutants.py's: each mutant is applied to the
tree's copy of the file, the suite is run, and the file is put back from the
bytes read before the change, checked byte for byte, whatever happens. Run
it from a clean tree, and never beside another harness that edits the same
tree; the per-mutant logs are in --logs.
"""
import argparse
import pathlib
import re
import subprocess
import sys

parser = argparse.ArgumentParser()
parser.add_argument('--logs', type=pathlib.Path, default=pathlib.Path('/tmp/way-sandbox-mutants'))
parser.add_argument('--only', help='run the mutants whose name contains this')
args = parser.parse_args()
root = pathlib.Path(__file__).resolve().parent.parent
args.logs.mkdir(parents=True, exist_ok=True)

SANDBOX = 'userland/libway/sandbox.c'
CASES = 'bash tools/test_way_sandbox_host.sh'

mutants = [
    # Each token's lifts.
    ('scripts-keep-automatic', '{"allow-scripts", WAY_SANDBOX_SCRIPTS | WAY_SANDBOX_AUTOMATIC},',
     '{"allow-scripts", WAY_SANDBOX_SCRIPTS},'),
    ('top-keeps-top-user', '{"allow-top-navigation", WAY_SANDBOX_TOP | WAY_SANDBOX_TOP_USER | WAY_SANDBOX_CUSTOM_PROTOCOLS},',
     '{"allow-top-navigation", WAY_SANDBOX_TOP | WAY_SANDBOX_CUSTOM_PROTOCOLS},'),
    ('top-user-lifts-top', '{"allow-top-navigation-by-user-activation", WAY_SANDBOX_TOP_USER},',
     '{"allow-top-navigation-by-user-activation", WAY_SANDBOX_TOP | WAY_SANDBOX_TOP_USER},'),
    ('top-user-lifts-custom-protocols', '{"allow-top-navigation-by-user-activation", WAY_SANDBOX_TOP_USER},',
     '{"allow-top-navigation-by-user-activation", WAY_SANDBOX_TOP_USER | WAY_SANDBOX_CUSTOM_PROTOCOLS},'),
    ('top-keeps-custom-protocols', '{"allow-top-navigation", WAY_SANDBOX_TOP | WAY_SANDBOX_TOP_USER | WAY_SANDBOX_CUSTOM_PROTOCOLS},',
     '{"allow-top-navigation", WAY_SANDBOX_TOP | WAY_SANDBOX_TOP_USER},'),
    ('popups-keep-custom-protocols', '{"allow-popups", WAY_SANDBOX_AUXILIARY | WAY_SANDBOX_CUSTOM_PROTOCOLS},',
     '{"allow-popups", WAY_SANDBOX_AUXILIARY},'),
    ('popups-escape', '{"allow-popups", WAY_SANDBOX_AUXILIARY | WAY_SANDBOX_CUSTOM_PROTOCOLS},',
     '{"allow-popups", WAY_SANDBOX_AUXILIARY | WAY_SANDBOX_CUSTOM_PROTOCOLS | WAY_SANDBOX_PROPAGATES},'),
    ('same-origin-lifts-domain', '{"allow-same-origin", WAY_SANDBOX_ORIGIN},',
     '{"allow-same-origin", WAY_SANDBOX_ORIGIN | WAY_SANDBOX_DOMAIN},'),
    ('forms-unknown', '    {"allow-forms", WAY_SANDBOX_FORMS},\n', ''),
    ('chrome-tokens-unknown', '    {"allow-same-site-none-cookies", WAY_SANDBOX_SAME_SITE_NONE},\n', ''),
    ('custom-protocols-token-known', '    {"allow-same-site-none-cookies", WAY_SANDBOX_SAME_SITE_NONE},\n',
     '    {"allow-same-site-none-cookies", WAY_SANDBOX_SAME_SITE_NONE},\n'
     '    {"allow-top-navigation-to-custom-protocols", WAY_SANDBOX_CUSTOM_PROTOCOLS},\n'),
    # Matching.
    ('case-sensitive', 'lower(span[n]) == name[n]', 'span[n] == lower(name[n])'),
    ('prefix-matches', 'return n == length && name[n] == \'\\0\';', 'return n == length;'),
    ('suffix-matches', 'return n == length && name[n] == \'\\0\';', "return name[n] == '\\0';"),
    # The split.
    ('vertical-tab-splits', "return c == '\\t' || c == '\\n' || c == '\\f' || c == '\\r' || c == ' ';",
     "return c == '\\t' || c == '\\n' || c == '\\f' || c == '\\r' || c == ' ' || c == '\\v';"),
    ('form-feed-joins', "return c == '\\t' || c == '\\n' || c == '\\f' || c == '\\r' || c == ' ';",
     "return c == '\\t' || c == '\\n' || c == '\\r' || c == ' ';"),
    ('carriage-return-joins', "return c == '\\t' || c == '\\n' || c == '\\f' || c == '\\r' || c == ' ';",
     "return c == '\\t' || c == '\\n' || c == '\\f' || c == ' ';"),
    ('comma-splits', "return c == '\\t' || c == '\\n' || c == '\\f' || c == '\\r' || c == ' ';",
     "return c == '\\t' || c == '\\n' || c == '\\f' || c == '\\r' || c == ' ' || c == ',';"),
    # The value.
    ('null-refuses-everything', '    if (value == 0)\n        return 0;\n    uint32_t word = WAY_SANDBOX_ALL;',
     '    if (value == 0)\n        return WAY_SANDBOX_ALL;\n    uint32_t word = WAY_SANDBOX_ALL;'),
    ('empty-refuses-nothing', '    uint32_t word = WAY_SANDBOX_ALL;', '    uint32_t word = length == 0 ? 0 : WAY_SANDBOX_ALL;'),
    ('first-token-only', '        if (at > start)\n            word &= ~way_sandbox_token(value + start, at - start);\n',
     '        if (at > start) {\n            word &= ~way_sandbox_token(value + start, at - start);\n            break;\n        }\n'),
    # A response's Content-Security-Policy (way_csp_sandbox_hear).
    ('csp-report-only-counts', '!span_is(name, name_len, "content-security-policy")',
     '!span_is(name, name_len < 23 ? name_len : 23, "content-security-policy")'),
    ('csp-null-value-open', '    if (value == 0)\n        return WAY_SANDBOX_ALL;', '    if (value == 0)\n        return word;'),
    ('csp-every-directive-read', 'if (!read && span_is(value + start, stop - start, "sandbox"))',
     'if ((read || !read) && span_is(value + start, stop - start, "sandbox"))'),
    ('csp-no-comma-split', "while (end < value_len && value[end] != ';' && value[end] != ',')",
     "while (end < value_len && value[end] != ';')"),
    ('csp-comma-keeps-first', "if (end < value_len && value[end] == ',')\n            read = false;",
     "if (end < value_len && value[end] == ',')\n            (void)read;"),
    ('csp-directive-prefix', 'span_is(value + start, stop - start, "sandbox")',
     'span_is(value + start, stop - start < 7 ? stop - start : 7, "sandbox")'),
    ('csp-tab-not-space', 'while (start < end && space(value[start]))', "while (start < end && value[start] == ' ')"),
    ('csp-policies-replace', '            word |= way_sandbox_parse(value + stop, end - stop);',
     '            word = way_sandbox_parse(value + stop, end - stop);'),
]

path = root / SANDBOX
caught, missed, unbuilt = [], [], []
for name, old, new in mutants:
    if args.only and args.only not in name:
        continue
    original = path.read_bytes()
    text = original.decode()
    if text.count(old) != 1:
        print(f'{name}: the text to break is not found once in {SANDBOX}', file=sys.stderr)
        unbuilt.append(name)
        continue
    log = args.logs / f'{name}.log'
    try:
        path.write_text(text.replace(old, new))
        with log.open('w') as out:
            try:
                result = subprocess.run(['bash', '-c', CASES], cwd=root, stdout=out, stderr=out, timeout=180)
                code = result.returncode
            except subprocess.TimeoutExpired:
                code = 'timeout'
    finally:
        path.write_bytes(original)
        if path.read_bytes() != original:
            print(f'{name}: {SANDBOX} WAS NOT RESTORED', file=sys.stderr)
            sys.exit(2)
    body = log.read_text(errors='replace')
    built = re.search(r'\.(c|h):\d+:\d+: error:', body) is None and 'undefined reference' not in body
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

print(f'\nway sandbox mutants: {len(caught)} caught, {len(missed)} missed, {len(unbuilt)} did not build')
if missed:
    print('missed: ' + ', '.join(missed))
if unbuilt:
    print('did not build: ' + ', '.join(unbuilt))
sys.exit(1 if missed or unbuilt else 0)
