#!/usr/bin/env python3
"""One deliberate break at a time to libway's opener policy
(userland/libway/opener_policy.c: the header's parse as a structured
field's item, whose grammar is userland/libway/structured.inc, shared with
the permissions policy, the secure-context rule, two lines and an unread
one, the first document's policy, and HTML's two switch checks), against
tools/test_opener_policy_host.sh, and to the head's policy as way_open
hears it (userland/libway/load.c), against tools/test_way_fetch_host.sh:
a mutant is CAUGHT when its suite fails, MISSED when it passes, which
means a test is missing and gets written. A build failure is neither:
every mutant must build under the suites' -Werror. A mutant that loops
forever is caught by the timeout. A name is lowercase letters, digits and
hyphens, the only names mutants_parallel.py's verdict line reads.

Not broken, because no test could tell: the leading space skipped before
an item (way_header_next trims a value already), a key or token's first
character past what the rows try, the `unread` mark of one heard line
(two lines, or one with no value, read as unsafe-none without it), and
the line that empties a leg's heard lines when way_open begins (every
test's leg is new).

Each mutant is applied to the tree's copy of its file, the suite is run,
and the file is put back from the bytes read before the change, checked
byte for byte, whatever happens. Run it from a clean tree, and never
beside another harness that edits the same tree; the per-mutant logs are
in --logs.
"""
import argparse
import pathlib
import re
import subprocess
import sys

parser = argparse.ArgumentParser()
parser.add_argument('--logs', type=pathlib.Path, default=pathlib.Path('/tmp/opener-policy-mutants'))
parser.add_argument('--only', help='run the mutants whose name contains this')
args = parser.parse_args()
root = pathlib.Path(__file__).resolve().parent.parent
args.logs.mkdir(parents=True, exist_ok=True)

POLICY = 'userland/libway/opener_policy.c'
ITEMS = 'userland/libway/structured.inc'
LOAD = 'userland/libway/load.c'
CASES = {
    POLICY: 'bash tools/test_opener_policy_host.sh 3000',
    ITEMS: 'bash tools/test_opener_policy_host.sh 3000',
    LOAD: 'bash tools/test_way_fetch_host.sh',
}

mutants = [
    # The response's policy.
    ('not-secure-read', POLICY,
     '    if (resp == NULL || url == NULL || !way_url_trustworthy(url) || omitted_coop(resp))',
     '    if (resp == NULL || url == NULL || omitted_coop(resp))'),
    ('unread-line-ignored', POLICY,
     '    if (resp == NULL || url == NULL || !way_url_trustworthy(url) || omitted_coop(resp))',
     '    if (resp == NULL || url == NULL || !way_url_trustworthy(url) || (false && omitted_coop(resp)))'),
    ('two-lines-read-as-the-last', POLICY, '    if (at < resp->headers_len || lines != 1)',
     '    if (at < resp->headers_len || lines == 0)'),
    ('unwalkable-block-read', POLICY, '    if (at < resp->headers_len || lines != 1)', '    if (lines != 1)'),
    ('header-name-case-significant', POLICY,
     '        if (!span_is_nocase(h.name, h.name_len, "cross-origin-opener-policy"))\n            continue;\n        lines++;',
     '        if (h.name_len != 26 || os64_memcmp(h.name, "cross-origin-opener-policy", 26) != 0)\n            continue;\n        lines++;'),
    ('value-case-folded', POLICY,
     '        if (os64_strlen(kNames[i]) == tlen && os64_memcmp(kNames[i], token, tlen) == 0)',
     '        if (span_is_nocase(token, tlen, kNames[i]))'),
    ('value-prefix-matches', POLICY,
     '        if (os64_strlen(kNames[i]) == tlen && os64_memcmp(kNames[i], token, tlen) == 0)',
     '        if (tlen <= os64_strlen(kNames[i]) && os64_memcmp(kNames[i], token, tlen) == 0)'),
    ('noopener-allow-popups-not-known', POLICY,
     '    for (int i = WAY_COOP_SAME_ORIGIN_ALLOW_POPUPS; i < WAY_COOPS; i++)',
     '    for (int i = WAY_COOP_SAME_ORIGIN_ALLOW_POPUPS; i < WAY_COOP_NOOPENER_ALLOW_POPUPS; i++)'),
    # The item (RFC 9651 § 4.2).
    ('parameters-refused', POLICY, '    if (!parse_parameters(&in))\n        return false;\n    skip_sp(&in);',
     '    if ((more(&in) && peek(&in) == \';\') || !parse_parameters(&in))\n        return false;\n    skip_sp(&in);'),
    ('trailing-space-refused', POLICY, '    skip_sp(&in);\n    return !more(&in);', '    return !more(&in);'),
    ('item-a-list', POLICY, '    skip_sp(&in);\n    return !more(&in);', '    skip_sp(&in);\n    return true;'),
    ('space-after-semicolon-refused', ITEMS, '        in->at++;\n        skip_sp(in);\n        if (!parse_key(in))',
     '        in->at++;\n        if (!parse_key(in))'),
    ('tab-is-a-space', ITEMS, "    while (more(in) && peek(in) == ' ')",
     "    while (more(in) && (peek(in) == ' ' || peek(in) == '\\t'))"),
    ('key-uppercase-taken', ITEMS,
     "    if (!more(in) || (!is_lcalpha(peek(in)) && peek(in) != '*'))\n        return false;\n    in->at++;",
     "    if (!more(in) || (!is_alpha(peek(in)) && peek(in) != '*'))\n        return false;\n    in->at++;"),
    ('key-from-a-digit', ITEMS,
     "    if (!more(in) || (!is_lcalpha(peek(in)) && peek(in) != '*'))\n        return false;\n    in->at++;",
     "    if (!more(in) || (!is_lcalpha(peek(in)) && !is_digit(peek(in)) && peek(in) != '*'))\n        return false;\n    in->at++;"),
    ('key-empty-taken', ITEMS,
     "    if (!more(in) || (!is_lcalpha(peek(in)) && peek(in) != '*'))\n        return false;\n    in->at++;",
     "    if (!more(in))\n        return true;\n    if (!is_lcalpha(peek(in)) && peek(in) != '*')\n        return false;\n    in->at++;"),
    ('key-characters-cut', ITEMS,
     "        if (!is_lcalpha(c) && !is_digit(c) && c != '_' && c != '-' && c != '.' && c != '*')",
     "        if (!is_lcalpha(c) && !is_digit(c))"),
    ('token-colon-slash-end-it', ITEMS,
     "    while (more(in) && (is_tchar(peek(in)) || peek(in) == ':' || peek(in) == '/'))",
     "    while (more(in) && is_tchar(peek(in)))"),
    # Bare items.
    ('string-not-read', ITEMS, "    if (c == '\"')\n        return parse_string(in);", "    if (c == '\"')\n        return false && parse_string(in);"),
    ('string-bad-escape-taken', ITEMS, "            if (next != '\"' && next != '\\\\')\n                return false;\n", '            (void)next;\n'),
    ('string-open-taken', ITEMS, '    return false;                               // no closing quote',
     '    return true;                                // no closing quote'),
    ('string-takes-high-bytes', ITEMS, '        } else if ((unsigned char)c < 0x20 || (unsigned char)c > 0x7e) {',
     '        } else if ((unsigned char)c < 0x20) {'),
    ('bytes-not-read', ITEMS, "    if (c == ':')\n        return parse_bytes(in);", "    if (c == ':')\n        return false && parse_bytes(in);"),
    ('bytes-take-any', ITEMS,
     "        if (!is_alpha(c) && !is_digit(c) && c != '+' && c != '/' && c != '=')\n            return false;\n", ''),
    ('bytes-open-taken', ITEMS, '    return false;\n}\n\n// § 4.2.8: a Boolean.', '    return true;\n}\n\n// § 4.2.8: a Boolean.'),
    ('boolean-takes-any-digit', ITEMS, "    if (!more(in) || (peek(in) != '0' && peek(in) != '1'))",
     "    if (!more(in) || !is_digit(peek(in)))"),
    ('date-not-read', ITEMS, "    if (c == '@')\n        return parse_date(in);", "    if (c == '@')\n        return false && parse_date(in);"),
    ('date-takes-a-decimal', ITEMS,
     "    for (size_t i = start; i < in->at; i++)\n        if (in->s[i] == '.')\n            return false;                       // a Decimal is no Date\n", '    (void)start;\n'),
    ('display-not-read', ITEMS, "    if (c == '%')\n        return parse_display(in);", "    if (c == '%')\n        return false && parse_display(in);"),
    ('display-takes-uppercase-hex', ITEMS, "    return is_digit(c) || (c >= 'a' && c <= 'f');",
     "    return is_digit(c) || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');"),
    ('display-escapes-unchecked', ITEMS,
     '            if (in->len - in->at < 2 || !is_lchex(in->s[in->at]) || !is_lchex(in->s[in->at + 1]))\n                return false;\n            in->at += 2;',
     '            if (in->len - in->at < 2 || (false && is_lchex(in->s[in->at])))\n                return false;\n            in->at += 2;'),
    ('integer-sixteen-digits', ITEMS, '        if ((!decimal && digits > 15) || (decimal && digits + 1 > 16))',
     '        if ((!decimal && digits > 16) || (decimal && digits + 1 > 16))'),
    ('decimal-four-places', ITEMS, '    return fraction >= 1 && fraction <= 3;', '    return fraction >= 1 && fraction <= 4;'),
    ('decimal-no-places', ITEMS, '    return fraction >= 1 && fraction <= 3;', '    return fraction <= 3;'),
    ('decimal-thirteen-digits', ITEMS, '            if (digits > 12)\n                return false;', '            if (digits > 13)\n                return false;'),
    ('lone-minus-taken', ITEMS, '    if (!more(in) || !is_digit(peek(in)))\n        return false;\n    size_t digits',
     '    if (!more(in) || !is_digit(peek(in)))\n        return true;\n    size_t digits'),
    # The first document's policy.
    ('initial-ignores-the-origins', POLICY, '    return way_origin_same(creator, top_origin) ? top : WAY_COOP_UNSAFE_NONE;',
     '    return top;'),
    ('initial-never-inherits', POLICY, '    return way_origin_same(creator, top_origin) ? top : WAY_COOP_UNSAFE_NONE;',
     '    return WAY_COOP_UNSAFE_NONE;'),
    ('initial-takes-a-value-past-the-four', POLICY,
     '    if (creator == NULL || top_origin == NULL || (unsigned)top >= WAY_COOPS)',
     '    if (creator == NULL || top_origin == NULL)'),
    # Matching, and the checks (HTML § 7.1.3).
    ('match-ignores-the-origin', POLICY, '    return a == b && way_origin_same(a_origin, b_origin);',
     '    return a == b && (way_origin_same(a_origin, b_origin) || true);'),
    ('match-ignores-the-value', POLICY, '    return a == b && way_origin_same(a_origin, b_origin);',
     '    return way_origin_same(a_origin, b_origin);'),
    ('unsafe-none-pair-unmatched', POLICY,
     '    if (a == WAY_COOP_UNSAFE_NONE && b == WAY_COOP_UNSAFE_NONE)\n        return true;\n', ''),
    ('popup-nap-not-switching', POLICY,
     '        if (response == WAY_COOP_NOOPENER_ALLOW_POPUPS)\n            return true;\n', ''),
    ('popup-allow-popups-not-kept', POLICY,
     '            response == WAY_COOP_UNSAFE_NONE)\n            return false;', '            response == WAY_COOP_UNSAFE_NONE)\n            return true;'),
    ('popup-same-origin-kept', POLICY,
     '        if ((doc->coop == WAY_COOP_SAME_ORIGIN_ALLOW_POPUPS || doc->coop == WAY_COOP_NOOPENER_ALLOW_POPUPS) &&',
     '        if ((doc->coop == WAY_COOP_SAME_ORIGIN_ALLOW_POPUPS || doc->coop == WAY_COOP_NOOPENER_ALLOW_POPUPS ||\n             doc->coop == WAY_COOP_SAME_ORIGIN) &&'),
    ('popup-nap-opener-not-kept', POLICY,
     '        if ((doc->coop == WAY_COOP_SAME_ORIGIN_ALLOW_POPUPS || doc->coop == WAY_COOP_NOOPENER_ALLOW_POPUPS) &&',
     '        if ((doc->coop == WAY_COOP_SAME_ORIGIN_ALLOW_POPUPS) &&'),
    ('popup-rules-for-every-document', POLICY, '    if (doc->initial_blank) {', '    if (true) {'),
    ('popup-rules-never', POLICY, '    if (doc->initial_blank) {', '    if (false) {'),
    # Lines heard one at a time.
    ('heard-takes-every-name', POLICY,
     '    if (heard == NULL || name == NULL || !span_is_nocase(name, name_len, "cross-origin-opener-policy"))',
     '    if (heard == NULL || name == NULL || (false && name_len == 0))'),
    ('heard-keeps-a-long-value', POLICY, '    if (value == NULL || value_len > sizeof(heard->value)) {',
     '    if (value == NULL) {'),
    ('heard-a-value-that-fits-is-unread', POLICY, '    if (value == NULL || value_len > sizeof(heard->value)) {',
     '    if (value == NULL || value_len >= sizeof(heard->value)) {'),
    ('heard-lines-read-as-the-last', POLICY, '    if (heard == NULL || heard->unread || heard->lines != 1)',
     '    if (heard == NULL || heard->unread || heard->lines == 0)'),
    # way_open's head.
    ('load-lines-not-heard', LOAD, '    way_coop_hear(&s->coop, name, name_len, value, value_len);\n', ''),
    ('load-redirect-lines-kept', LOAD, '    s->coop_hop = s->coop;\n    os64_memset(&s->coop, 0, sizeof(s->coop));',
     '    s->coop_hop = s->coop;'),
    ('load-hop-lines-not-set-aside', LOAD, '    s->coop_hop = s->coop;\n    os64_memset(&s->coop, 0, sizeof(s->coop));',
     '    os64_memset(&s->coop, 0, sizeof(s->coop));'),
    ('load-stopped-reads-the-last-heard', LOAD, 'way_coop_of_heard(stopped ? &s->coop_hop : &s->coop, head->url_text)',
     'way_coop_of_heard(((void)stopped, &s->coop), head->url_text)'),
    ('load-every-load-reads-the-hop', LOAD, 'way_coop_of_heard(stopped ? &s->coop_hop : &s->coop, head->url_text)',
     'way_coop_of_heard(((void)stopped, &s->coop_hop), head->url_text)'),
    ('load-reads-the-address-asked', LOAD, 'way_coop_of_heard(stopped ? &s->coop_hop : &s->coop, head->url_text)',
     'way_coop_of_heard(stopped ? &s->coop_hop : &s->coop, "http://coop.test/")'),
]

caught, missed, unbuilt = [], [], []
for name, file, old, new in mutants:
    if args.only and args.only not in name:
        continue
    path = root / file
    original = path.read_bytes()
    text = original.decode()
    if text.count(old) != 1:
        print(f'{name}: the text to break is not found once in {file}', file=sys.stderr)
        unbuilt.append(name)
        continue
    log = args.logs / f'{name}.log'
    try:
        path.write_text(text.replace(old, new))
        with log.open('w') as out:
            try:
                result = subprocess.run(['bash', '-c', CASES[file]], cwd=root, stdout=out, stderr=out, timeout=600)
                code = result.returncode
            except subprocess.TimeoutExpired:
                code = 'timeout'
    finally:
        path.write_bytes(original)
        if path.read_bytes() != original:
            print(f'{name}: {file} WAS NOT RESTORED', file=sys.stderr)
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

print(f'\nopener policy mutants: {len(caught)} caught, {len(missed)} missed, {len(unbuilt)} did not build')
if missed:
    print('missed: ' + ', '.join(missed))
if unbuilt:
    print('did not build: ' + ', '.join(unbuilt))
sys.exit(1 if missed or unbuilt else 0)
