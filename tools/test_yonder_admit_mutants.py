#!/usr/bin/env python3
"""One deliberate break at a time to yonder's doors and question words
(userland/apps/yonder/admit.c: which target an element is aimed at, what
`_blank` and `rel` make of it, and the question bar's words with their
hosts held to a budget), against tools/test_yonder_admit_host.sh: a mutant
is CAUGHT when the suite fails, MISSED when it passes, which means a test
is missing and gets written. A build failure is neither. A mutant that
hangs is caught by the timeout.

Each mutant is applied to the tree's copy of its file, the suite is run, and
the file is put back from the bytes read before the change, checked byte for
byte, whatever happens. Run it through tools/mutants_parallel.py, never
beside another harness that edits the same tree; the per-mutant logs are in
--logs.
"""
import argparse
import pathlib
import re
import subprocess
import sys

CASES = 'bash tools/test_yonder_admit_host.sh'
ADMIT = 'userland/apps/yonder/admit.c'

mutants = [
    # Case and tokens.
    ('case-is-not-ignored', ADMIT,
     "return c >= 'A' && c <= 'Z' ? (char)(c - 'A' + 'a') : c;",
     'return c;'),
    ('a-prefix-is-the-keyword', ADMIT,
     "    return i == n && keyword[i] == '\\0';",
     "    return keyword[i] == '\\0';"),
    ('a-keyword-prefix-is-the-word', ADMIT,
     "    return i == n && keyword[i] == '\\0';",
     '    return i == n;'),
    ('a-tab-splits-no-tokens', ADMIT,
     "return c == ' ' || c == '\\t' ||",
     "return c == ' ' ||"),
    ('rel-is-read-from-its-first-token-only', ADMIT,
     '        if (p > start && same_nocase(start, (size_t)(p - start), keyword))\n            return true;\n    }',
     '        return p > start && same_nocase(start, (size_t)(p - start), keyword);\n    }'),

    # The target.
    ('target-wins-over-formtarget', ADMIT,
     'const char *t = formtarget != NULL ? formtarget : target != NULL ? target : base_target;',
     'const char *t = target != NULL ? target : formtarget != NULL ? formtarget : base_target;'),
    ('an-empty-target-gives-way-to-base', ADMIT,
     'const char *t = formtarget != NULL ? formtarget : target != NULL ? target : base_target;',
     'const char *t = formtarget != NULL ? formtarget : target != NULL && target[0] ? target : base_target;'),
    ('the-base-target-is-not-read', ADMIT,
     'const char *t = formtarget != NULL ? formtarget : target != NULL ? target : base_target;',
     'const char *t = formtarget != NULL ? formtarget : target != NULL ? target : base_target == NULL ? NULL : NULL;'),
    ('noreferrer-is-not-read', ADMIT,
     'admit_t a = {ADMIT_IN_PLACE, rel_has(rel, "noreferrer")};',
     'admit_t a = {ADMIT_IN_PLACE, false};'),
    ('an-empty-target-is-a-name', ADMIT,
     'if (n == 0 || same_nocase(t, n, "_self")',
     'if (same_nocase(t, n, "_self")'),
    ('top-is-a-name', ADMIT,
     '    if (same_nocase(t, n, "_parent") || same_nocase(t, n, "_top")) {',
     '    if (same_nocase(t, n, "_parent")) {'),
    ('top-is-the-parent', ADMIT,
     'a.door = same_nocase(t, n, "_top") ? ADMIT_TOP : ADMIT_PARENT;',
     'a.door = ADMIT_PARENT;'),
    ('a-name-is-blank', ADMIT,
     '        a.door = ADMIT_NAMED;\n        return a;',
     '        a.door = ADMIT_BLANK_UNLINKED;\n        return a;'),
    ('opener-is-not-read', ADMIT,
     'bool linked = rel_has(rel, "opener") && !rel_has(rel, "noopener") && !a.noreferrer;',
     'bool linked = false;'),
    ('noopener-loses-to-opener', ADMIT,
     'bool linked = rel_has(rel, "opener") && !rel_has(rel, "noopener") && !a.noreferrer;',
     'bool linked = rel_has(rel, "opener") && !a.noreferrer;'),
    ('noreferrer-loses-to-opener', ADMIT,
     'bool linked = rel_has(rel, "opener") && !rel_has(rel, "noopener") && !a.noreferrer;',
     'bool linked = rel_has(rel, "opener") && !rel_has(rel, "noopener");'),

    # The words.
    ('a-control-byte-is-shown', ADMIT,
     "*o->at++ = c >= 0x20 && c < 0x7F ? c : '?';",
     '*o->at++ = c;'),
    ('the-buffer-is-overrun', ADMIT,
     '    if (o->at < o->end)\n        *o->at++',
     '    if (o->at <= o->end)\n        *o->at++'),
    ('a-host-at-the-budget-is-cut', ADMIT,
     'if (n <= ADMIT_HOST_SHOWN) {',
     'if (n < ADMIT_HOST_SHOWN) {'),
    ('a-cut-host-keeps-no-room-for-dots', ADMIT,
     'size_t keep = ADMIT_HOST_SHOWN - 3;',
     'size_t keep = ADMIT_HOST_SHOWN;'),
    ('a-tail-at-a-labels-start-skips-it', ADMIT,
     "    if (tail[-1] != '.')\n",
     ''),
    ('a-cut-host-is-not-moved-to-a-label', ADMIT,
     '    if (two) {\n        tail += from;',
     '    if (two && false) {\n        tail += from;'),
    ('one-label-is-enough-to-move', ADMIT,
     '    for (size_t j = from; j < keep && !two; j++)\n        two = tail[j] == \'.\';',
     '    two = true;'),
    ('a-cut-host-has-no-dots', ADMIT,
     '    put_text(o, "...");\n    put(o, tail, keep);',
     '    put(o, tail, keep);'),
    ('a-scheme-with-no-slashes-has-a-host', ADMIT,
     "if (*p != ':' || p == address || p[1] != '/' || p[2] != '/')",
     "if (*p != ':' || p == address)"),
    ('the-user-is-shown', ADMIT,
     "        if (*q == '@')\n            a = q + 1;",
     "        if (*q == '@')\n            a = a;"),
    ('an-ipv6-host-loses-its-bracket', ADMIT,
     '        if (h_end < end)\n            h_end++;',
     ''),
    ('the-port-is-shown', ADMIT,
     "        while (h_end < end && *h_end != ':')",
     '        while (h_end < end)'),
    ('a-query-is-part-of-the-host', ADMIT,
     "while (*end != '\\0' && *end != '/' && *end != '?' && *end != '#' && *end != '\\\\')",
     "while (*end != '\\0' && *end != '/' && *end != '#' && *end != '\\\\')"),
    ('an-opaque-origin-is-shown', ADMIT,
     ' || same_nocase(origin, length(origin), "null")) {',
     ') {'),
    ('the-origins-port-is-dropped', ADMIT,
     '        put_text(&o, host + n);\n',
     ''),
    ('an-address-with-no-host-says-at', ADMIT,
     '    if (address != NULL && (n = host_of(address, &host)) > 0) {\n        put_text(&o, " at ");\n        put_host(&o, host, n);\n    }',
     '    put_text(&o, " at ");\n    if (address != NULL && (n = host_of(address, &host)) > 0)\n        put_host(&o, host, n);'),
    ('the-words-are-not-terminated', ADMIT,
     "    put_text(&o, \". Open it?\");\n    *o.at = '\\0';",
     '    put_text(&o, ". Open it?");'),
]


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--logs', type=pathlib.Path, default=pathlib.Path('/tmp/yonder-admit-mutants'))
    parser.add_argument('--only', help='run the mutants whose name contains this')
    args = parser.parse_args()
    root = pathlib.Path(__file__).resolve().parent.parent
    args.logs.mkdir(parents=True, exist_ok=True)

    caught, missed, unbuilt = [], [], []
    for name, relative, old, new in mutants:
        if args.only and args.only not in name:
            continue
        path = root / relative
        original = path.read_bytes()
        text = original.decode()
        if text.count(old) != 1:
            print(f'{name}: the text to break is not found once in {relative}', file=sys.stderr)
            unbuilt.append(name)
            continue
        log = args.logs / f'{name}.log'
        try:
            path.write_text(text.replace(old, new))
            with log.open('w') as out:
                try:
                    result = subprocess.run(['bash', '-c', CASES], cwd=root, stdout=out, stderr=out, timeout=120)
                    code = result.returncode
                except subprocess.TimeoutExpired:
                    code = 'timeout'
        finally:
            path.write_bytes(original)
            if path.read_bytes() != original:
                print(f'{name}: {relative} WAS NOT RESTORED', file=sys.stderr)
                sys.exit(2)
        body = log.read_text(errors='replace')
        # A compiler's error, not a sanitizer's "runtime error:", which is a catch.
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

    print(f'\nyonder admit mutants: {len(caught)} caught, {len(missed)} missed, {len(unbuilt)} did not build')
    if missed:
        print('missed: ' + ', '.join(missed))
    if unbuilt:
        print('did not build: ' + ', '.join(unbuilt))
    sys.exit(1 if missed or unbuilt else 0)


if __name__ == '__main__':
    main()
