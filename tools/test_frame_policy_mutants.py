#!/usr/bin/env python3
"""One deliberate break at a time to libway's framing policy
(userland/libway/frame_policy.c: the bounds, the address, mixed content,
X-Frame-Options' split and set, CSP's parse, every source-matching rule, and
the unreadable lines and blocks), against tools/test_frame_policy_host.sh: a mutant is CAUGHT when the
suite fails, MISSED when it passes, which means a test is missing and gets
written. A build failure is neither. A mutant that loops forever is caught
by the timeout.

Each mutant is applied to the tree's copy of the file, the suite is run, and
the file is put back from the bytes read before the change, checked byte for
byte, whatever happens. Run it from a clean tree, and never beside another
harness that edits the same tree; the per-mutant logs are in --logs.
"""
import argparse
import pathlib
import re
import subprocess
import sys

parser = argparse.ArgumentParser()
parser.add_argument('--logs', type=pathlib.Path, default=pathlib.Path('/tmp/frame-policy-mutants'))
parser.add_argument('--only', help='run the mutants whose name contains this')
args = parser.parse_args()
root = pathlib.Path(__file__).resolve().parent.parent
args.logs.mkdir(parents=True, exist_ok=True)

POLICY = 'userland/libway/frame_policy.c'
CASES = 'bash tools/test_frame_policy_host.sh 3000'

mutants = [
    # The bounds.
    ('depth-bound-off-by-one', 'if (depth > WAY_FRAME_DEPTH_MAX)', 'if (depth >= WAY_FRAME_DEPTH_MAX)'),
    ('count-bound-off-by-one', 'if (frames >= WAY_FRAME_TREE_MAX)', 'if (frames > WAY_FRAME_TREE_MAX)'),
    ('count-before-depth', '    if (depth > WAY_FRAME_DEPTH_MAX)\n        return WAY_FRAME_TOO_DEEP;\n    if (frames >= WAY_FRAME_TREE_MAX)\n        return WAY_FRAME_TOO_MANY;',
     '    if (frames >= WAY_FRAME_TREE_MAX)\n        return WAY_FRAME_TOO_MANY;\n    if (depth > WAY_FRAME_DEPTH_MAX)\n        return WAY_FRAME_TOO_DEEP;'),
    # Mixed content.
    ('mixed-asks-the-parent-only', 'for (size_t i = 0; i < n && !prohibited; i++)', 'for (size_t i = 0; i < n && i < 1 && !prohibited; i++)'),
    ('mixed-asks-the-top-only', 'prohibited = way_origin_prohibits_mixed(&ancestors[i]);', 'prohibited = way_origin_prohibits_mixed(&ancestors[n - 1]);'),
    ('mixed-trusts-every-address', '    if (!prohibited || way_url_trustworthy(url))', '    if (!prohibited || url != NULL)'),
    ('mixed-ignores-the-chain', '    if (!prohibited || way_url_trustworthy(url))', '    if (!way_url_trustworthy(url) == false)'),
    # Text.
    ('whitespace-without-form-feed', "c == '\\t' || c == '\\n' || c == '\\f' || c == '\\r' || c == ' '", "c == '\\t' || c == '\\n' || c == '\\r' || c == ' '"),
    ('case-is-significant', '        if (lower(s[i]) != word[i])', '        if (s[i] != word[i])'),
    # Source lists (CSP § 6.7.2.7). 'none' and the empty list have no code to
    # break: frame_policy.c says why.
    ('an-opaque-ancestor-matches', '    if (url->opaque)\n        return false;\n    const char *tok;', '    const char *tok;'),
    # Expressions (§ 6.7.2.8).
    ('star-matches-any-scheme', "    if (len == 1 && tok[0] == '*')\n        return os64_streq(url->scheme, \"http\")", "    if (len == 1 && tok[0] == '*')\n        return true || os64_streq(url->scheme, \"http\")"),
    ('star-ignores-self-scheme', '               (!self->opaque && os64_streq(self->scheme, url->scheme));', '               false;'),
    ('self-is-not-read', '    if (span_is(tok, len, "\'self\'"))\n        return self_matches(self, url);\n', '    if (false && span_is(tok, len, "\'self\'"))\n        return self_matches(self, url);\n'),
    ('self-same-origin-only', '    if (self->opaque || !os64_streq(self->host, url->host) || url_port(self) != url_port(url))\n        return false;',
     '    return false;'),
    ('self-ignores-the-host', 'if (self->opaque || !os64_streq(self->host, url->host) || url_port(self) != url_port(url))', 'if (self->opaque || url_port(self) != url_port(url))'),
    ('self-ignores-the-port', 'if (self->opaque || !os64_streq(self->host, url->host) || url_port(self) != url_port(url))', 'if (self->opaque || !os64_streq(self->host, url->host))'),
    ('self-downgrades', '    return os64_streq(url->scheme, "https") || os64_streq(url->scheme, "wss") ||\n           (os64_streq(self->scheme, "http") &&',
     '    return os64_streq(url->scheme, "https") || os64_streq(url->scheme, "wss") ||\n           (true &&'),
    ('self-no-wss', 'return os64_streq(url->scheme, "https") || os64_streq(url->scheme, "wss") ||', 'return os64_streq(url->scheme, "https") ||'),
    ('scheme-source-not-read', "    if (len >= 2 && tok[len - 1] == ':' && is_scheme(tok, len - 1))\n        return scheme_part_match(tok, len - 1, url->scheme);\n", ''),
    # Scheme-part matching (§ 6.7.2.9).
    ('scheme-case-significant', '        folded[i] = lower(a[i]);', '        folded[i] = a[i];'),
    ('http-does-not-upgrade', '    if (os64_streq(folded, "http"))\n        return os64_streq(b, "https");', '    if (os64_streq(folded, "http"))\n        return false;'),
    ('https-downgrades', '    if (os64_streq(folded, "http"))\n        return os64_streq(b, "https");', '    if (os64_streq(folded, "https"))\n        return os64_streq(b, "http");\n    if (os64_streq(folded, "http"))\n        return os64_streq(b, "https");'),
    ('ws-does-not-match-http', 'return os64_streq(b, "wss") || os64_streq(b, "http") || os64_streq(b, "https");', 'return os64_streq(b, "wss") || os64_streq(b, "https");'),
    ('wss-does-not-match-https', '    if (os64_streq(folded, "wss"))\n        return os64_streq(b, "https");', '    if (os64_streq(folded, "wss"))\n        return false;'),
    ('wss-matches-http', '    if (os64_streq(folded, "wss"))\n        return os64_streq(b, "https");', '    if (os64_streq(folded, "wss"))\n        return os64_streq(b, "https") || os64_streq(b, "http");'),
    ('schemeless-ignores-self', '    if (scheme == NULL &&\n        (self->opaque', '    if (false && scheme == NULL &&\n        (self->opaque'),
    ('scheme-not-checked', '    if (scheme != NULL && !scheme_part_match(scheme, slen, url->scheme))', '    if (false && scheme != NULL && !scheme_part_match(scheme, slen, url->scheme))'),
    # (A scheme that starts with a digit is refused by is_scheme, and
    # accepting one changes nothing: an origin's scheme starts with a letter,
    # so no such scheme could match it.)
    # Host-part (§ 2.3.1 and § 6.7.2.10).
    ('host-grammar-takes-underscore', "    return is_alpha(c) || is_digit(c) || c == '-';", "    return is_alpha(c) || is_digit(c) || c == '-' || c == '_';"),
    ('host-grammar-takes-empty-labels', '            if (label == 0)\n                return false;\n            label = 0;', '            label = 0;'),
    ('host-grammar-not-checked', '    if (!is_host_part(tok + host, hlen))', '    if (false && !is_host_part(tok + host, hlen))'),
    ('trailing-dot-matches', '    return span_is(pattern, plen, url->host);\n}', '    if (plen > 0 && pattern[plen - 1] == \'.\')\n        plen--;\n    return span_is(pattern, plen, url->host);\n}'),
    ('wildcard-matches-the-apex', '        return hlen >= rlen && span_is(pattern + 1, rlen, url->host + hlen - rlen);',
     '        return (hlen >= rlen && span_is(pattern + 1, rlen, url->host + hlen - rlen)) || span_is(pattern + 2, rlen - 1, url->host);'),
    ('wildcard-loses-its-dot', '        size_t rlen = plen - 1, hlen = os64_strlen(url->host);\n        return hlen >= rlen && span_is(pattern + 1, rlen,',
     '        size_t rlen = plen - 2, hlen = os64_strlen(url->host);\n        return hlen >= rlen && span_is(pattern + 2, rlen,'),
    ('star-host-not-read', "    if (plen == 1 && pattern[0] == '*')\n        return true;\n    if (plen >= 2", "    if (plen >= 2"),
    ('ip-refuses-the-whole-host-wildcard', "        return (plen == 1 && pattern[0] == '*') || (pattern[0] != '*' && span_is(pattern, plen, url->host));",
     "        return pattern[0] != '*' && span_is(pattern, plen, url->host);"),
    ('ip-takes-suffix-wildcards', "        return (plen == 1 && pattern[0] == '*') || (pattern[0] != '*' && span_is(pattern, plen, url->host));",
     "        return pattern[0] == '*' || span_is(pattern, plen, url->host);"),
    ('ip-matches-nothing', "        return (plen == 1 && pattern[0] == '*') || (pattern[0] != '*' && span_is(pattern, plen, url->host));", "        return false;"),
    # Port-part (§ 6.7.2.11).
    ('no-port-matches-any', '    if (port == NULL)\n        return url_port(url) == 0;', '    if (port == NULL)\n        return true;'),
    ('port-star-not-read', "    if (len == 1 && port[0] == '*')\n        return true;\n    uint32_t value", "    uint32_t value"),
    ('port-compared-to-the-null', '    return value == url->port;', '    return value == url_port(url);'),
    ('port-overflow-wraps', '        if (value > 65535)\n            return false;                       // equal to no port\n', '        value &= 0xffff;\n'),
    ('port-takes-letters', '        if (!digits && !(plen == 1 && port[0] == \'*\'))\n            return false;\n', ''),
    ('default-port-is-not-null', '    return o->port == way_scheme_default_port(o->scheme) ? 0 : o->port;', '    return o->port;'),
    # Path (§ 6.7.2.12).
    ('paths-match-anything', "    if (at < len && !(len - at == 1 && tok[at] == '/'))\n        return false;\n", ''),
    ('slash-path-refused', "    if (at < len && !(len - at == 1 && tok[at] == '/'))", "    if (at < len)"),
    ('directory-paths-match', "    if (at < len && !(len - at == 1 && tok[at] == '/'))", "    if (at < len && tok[len - 1] != '/')"),
    # Directives (CSP § 2.2.1).
    ('directive-name-case-significant', '        if (!span_is(token, name, "frame-ancestors"))', '        if (name != 15 || os64_memcmp(token, "frame-ancestors", 15) != 0)'),
    ('non-ascii-not-skipped', '        if (!ascii)\n            continue;                               // skipped before the duplicate test\n', '        (void)ascii;\n'),
    ('non-ascii-counts-as-the-first', '        if (!ascii)\n            continue;                               // skipped before the duplicate test\n',
     '        if (!ascii && span_is(token, 15, "frame-ancestors"))\n            return false;\n'),
    ('empty-directives-end-the-policy', '        if (tlen == 0)\n            continue;\n        bool ascii', '        if (tlen == 0)\n            return false;\n        bool ascii'),
    ('directive-not-trimmed', '        trim(&token, &tlen);\n', '        if (false)\n            trim(&token, &tlen);\n'),
    ('a-prefix-is-the-name', '        while (name < tlen && !ascii_whitespace(token[name]))\n            name++;\n        if (!span_is(token, name, "frame-ancestors"))',
     '        name = tlen < 15 ? tlen : 15;\n        if (!span_is(token, name, "frame-ancestors"))'),
    # Policies and the chain (CSP § 2.2.2, § 6.4.2.1).
    ('only-the-first-policy-of-a-line', "        while (next_piece(h.value, h.value_len, ',', &at, &done, &policy, &plen)) {",
     "        for (bool once = next_piece(h.value, h.value_len, ',', &at, &done, &policy, &plen); once; once = false) {"),
    ('a-line-is-one-policy', "        while (next_piece(h.value, h.value_len, ',', &at, &done, &policy, &plen)) {",
     "        (void)at;\n        (void)done;\n        for (bool once = (policy = h.value, plen = h.value_len, true); once; once = false) {"),
    ('report-only-enforces', '        if (!span_is(h.name, h.name_len, "content-security-policy"))\n            continue;',
     '        if (!span_is(h.name, h.name_len, "content-security-policy") &&\n            !span_is(h.name, h.name_len, "content-security-policy-report-only"))\n            continue;'),
    ('only-the-parent-is-matched', '    for (size_t i = 0; i < n; i++)\n        if (!source_list_matches(value, len, frame, &ancestors[i]))', '    for (size_t i = 0; i < n && i < 1; i++)\n        if (!source_list_matches(value, len, frame, &ancestors[i]))'),
    ('only-the-top-is-matched', '        if (!source_list_matches(value, len, frame, &ancestors[i]))', '        if (!source_list_matches(value, len, frame, &ancestors[n - 1]))'),
    ('frame-ancestors-does-not-hide-xfo', '    if (has_frame_ancestors)\n        return WAY_FRAME_ALLOWED;', '    (void)has_frame_ancestors;'),
    ('no-chain-is-judged', '    if (n == 0)\n        return WAY_FRAME_ALLOWED;\n\n    // Every enforced', '    // Every enforced'),
    # X-Frame-Options' split (Fetch § 2.2.2).
    ('lines-joined-without-a-comma', '        if (!joined_load(j))\n            return -1;\n        j->sep = 2;', '        if (!joined_load(j))\n            return -1;\n        j->sep = 1;'),
    ('only-the-first-line-read', '        if (!joined_load(j))\n            return -1;\n        j->sep = 2;', '        return -1;'),
    ('quotes-not-read', "        if (c == '\"') {\n            // \"collecting", "        if (false) {\n            // \"collecting"),
    ('backslash-not-read', "                if (c == '\\\\') {", "                if (false) {"),
    ('a-quote-ends-at-its-line', '                c = joined_peek(&j);\n                if (c < 0)\n                    break;\n                value_add(&v, c);',
     '                c = joined_peek(&j);\n                if (c < 0 || j.sep == 2)\n                    break;\n                value_add(&v, c);'),
    ('values-not-trimmed', "    if (c == ' ' || c == '\\t') {\n        if (v->len > 0)\n            v->pending++;\n        return;\n    }", "    if (c == ' ' || c == '\\t') {\n        v->other = true;\n        return;\n    }"),
    ('inner-space-ignored', '    if (v->pending != 0 || v->len + 1 >= sizeof(v->text))', '    if (v->len + 1 >= sizeof(v->text))'),
    # (Truncating a long value instead of marking it changes nothing: fifteen
    # bytes of it can never spell a keyword of ten.)
    ('a-trailing-comma-adds-nothing', '        if (joined_peek(&j) < 0)\n            return kinds;\n        joined_advance(&j);                     // the comma',
     '        if (joined_peek(&j) < 0)\n            return kinds;\n        joined_advance(&j);                     // the comma\n        if (joined_peek(&j) < 0)\n            return kinds;'),
    ('xfo-name-is-a-prefix', '    return span_is(h->name, h->name_len, "x-frame-options");', '    return h->name_len >= 15 && span_is(h->name, 15, "x-frame-options");'),
    # X-Frame-Options' set (HTML § 7.7).
    ('several-values-never-conflict', '    if ((kinds & (kinds - 1)) != 0)\n        return WAY_FRAME_XFO_CONFLICT;\n', ''),
    ('allowall-is-another-value', '    if (span_is(v->text, v->len, "allowall"))\n        return XFO_ALLOWALL;\n', ''),
    ('invalid-values-are-not-one-kind', '    if (v->other)\n        return XFO_OTHER;', '    if (v->other)\n        return v->len > 1 ? 16 : XFO_OTHER;'),
    ('deny-allows', '    if (kinds == XFO_DENY)\n        return WAY_FRAME_XFO_DENY;\n', ''),
    ('sameorigin-reads-the-parent-only', '        for (size_t i = 0; i < n; i++)\n            if (!way_origin_same(&ancestors[i], frame))', '        for (size_t i = 0; i < n && i < 1; i++)\n            if (!way_origin_same(&ancestors[i], frame))'),
    ('sameorigin-reads-the-top-only', '            if (!way_origin_same(&ancestors[i], frame))', '            if (!way_origin_same(&ancestors[n - 1], frame))'),
    ('sameorigin-allows', '        for (size_t i = 0; i < n; i++)\n            if (!way_origin_same(&ancestors[i], frame))', '        for (size_t i = 0; i < n && false; i++)\n            if (!way_origin_same(&ancestors[i], frame))'),
    ('lone-invalid-refuses', '    return WAY_FRAME_ALLOWED;                   // a lone invalid value', '    return kinds == XFO_OTHER ? WAY_FRAME_XFO_DENY : WAY_FRAME_ALLOWED;   // a lone invalid value'),
    # The unreadable lines (way_response_t.omitted).
    ('unread-policy-ignored', '    if (line_at < resp->headers_len || omitted_names(resp, "content-security-policy"))', '    if (line_at < resp->headers_len)'),
    ('an-unwalkable-block-allows', '    if (line_at < resp->headers_len || omitted_names(resp, "content-security-policy"))', '    if (omitted_names(resp, "content-security-policy"))'),
    ('unread-policy-beats-a-refusal', '            if (!ancestors_match(value, vlen, frame, ancestors, n))\n                return WAY_FRAME_ANCESTORS;',
     '            if (!ancestors_match(value, vlen, frame, ancestors, n) && !omitted_names(resp, "content-security-policy"))\n                return WAY_FRAME_ANCESTORS;'),
    ('unread-xfo-ignored', '    if (xfo == WAY_FRAME_ALLOWED && omitted_names(resp, "x-frame-options"))', '    if (false)'),
    ('unread-xfo-beats-a-refusal', '    if (xfo == WAY_FRAME_ALLOWED && omitted_names(resp, "x-frame-options"))', '    if (omitted_names(resp, "x-frame-options"))'),
    ('unread-xfo-read-under-frame-ancestors', '    if (has_frame_ancestors)\n        return WAY_FRAME_ALLOWED;', '    if (has_frame_ancestors && !omitted_names(resp, "x-frame-options"))\n        return WAY_FRAME_ALLOWED;'),
    ('omitted-names-case-significant', '        if (span_is(s + start, at - start, word))', '        if (at - start == os64_strlen(word) && os64_memcmp(s + start, word, at - start) == 0)'),
    ('omitted-reads-the-first-name-only', '        while (at < len && (s[at] == \'\\r\' || s[at] == \'\\n\'))\n            at++;', '        break;'),
    ('omitted-name-is-a-prefix', '        if (span_is(s + start, at - start, word))', '        if (at - start >= os64_strlen(word) && span_is(s + start, os64_strlen(word), word))'),
    # The address (HTML § 4.8.5's shared attribute processing steps).
    ('empty-is-not-blank', "    if (url == NULL || url[0] == '\\0')\n        return WAY_FRAME_BLANK;", "    if (url == NULL)\n        return WAY_FRAME_BLANK;"),
    ('blank-ignores-its-path', "        if (rest[i] != path[i])\n            return false;\n", "        (void)0;\n"),
    ('blank-takes-a-longer-path', "    return rest[i] == '\\0' || rest[i] == '?' || rest[i] == '#';", "    return true;"),
    ('blank-refuses-a-query', "    return rest[i] == '\\0' || rest[i] == '?' || rest[i] == '#';", "    return rest[i] == '\\0' || rest[i] == '#';"),
    ('blank-not-recognized', '    if (os64_streq(scheme, "about") && about_path(url + os64_strlen(scheme) + 1, "blank"))', '    if (false && about_path(url + os64_strlen(scheme) + 1, "blank"))'),
    ('recursion-before-blank', '    if (os64_streq(scheme, "about") && about_path(url + os64_strlen(scheme) + 1, "blank"))\n        return WAY_FRAME_BLANK;\n',
     '    os64_url_t mine0, theirs0;\n    bool parsed0 = os64_url_parse(url, &mine0) == OS64_URL_OK;\n    for (size_t i = 0; i < n; i++)\n        if (urls != NULL && urls[i] != NULL && same_address(url, &mine0, parsed0, urls[i], &theirs0))\n            return WAY_FRAME_RECURSION;\n    if (os64_streq(scheme, "about") && about_path(url + os64_strlen(scheme) + 1, "blank"))\n        return WAY_FRAME_BLANK;\n'),
    # about:srcdoc (F3.2b): no fetch, before the recursion test.
    ('about-srcdoc-unsupported', '    if (os64_streq(scheme, "about") && about_path(url + os64_strlen(scheme) + 1, "srcdoc"))\n        return WAY_FRAME_SRCDOC;\n', ''),
    ('about-srcdoc-after-recursion', '    if (os64_streq(scheme, "about") && about_path(url + os64_strlen(scheme) + 1, "srcdoc"))\n        return WAY_FRAME_SRCDOC;\n',
     '    os64_url_t mine0, theirs0;\n    bool parsed0 = os64_url_parse(url, &mine0) == OS64_URL_OK;\n    for (size_t i = 0; i < n; i++)\n        if (urls != NULL && urls[i] != NULL && same_address(url, &mine0, parsed0, urls[i], &theirs0))\n            return WAY_FRAME_RECURSION;\n    if (os64_streq(scheme, "about") && about_path(url + os64_strlen(scheme) + 1, "srcdoc"))\n        return WAY_FRAME_SRCDOC;\n'),
    ('about-srcdoc-query-refused', 'about_path(url + os64_strlen(scheme) + 1, "srcdoc")', 'os64_streq(url + os64_strlen(scheme) + 1, "srcdoc")'),
    ('about-srcdoc-name-repeats', '    case WAY_FRAME_SRCDOC:          return "about-srcdoc";', '    case WAY_FRAME_SRCDOC:          return "about-blank";'),
    ('recursion-not-checked', '        if (urls != NULL && urls[i] != NULL && same_address(url, &mine, parsed, urls[i], &theirs))', '        if (false && same_address(url, &mine, parsed, urls[i], &theirs))'),
    ('recursion-asks-the-parent-only', '        if (urls != NULL && urls[i] != NULL && same_address(url, &mine, parsed, urls[i], &theirs))', '        if (i == 0 && urls != NULL && urls[i] != NULL && same_address(url, &mine, parsed, urls[i], &theirs))'),
    ('recursion-as-spelled-only', '    if (!a_parsed || os64_url_parse(b, pb) != OS64_URL_OK)', '    if (a_parsed || !a_parsed || os64_url_parse(b, pb) != OS64_URL_OK)'),
    ('recursion-ignores-the-scheme', 'return os64_streq(pa->scheme, pb->scheme) && os64_streq(pa->host, pb->host) &&', 'return os64_streq(pa->host, pb->host) &&'),
    ('recursion-ignores-the-host', 'return os64_streq(pa->scheme, pb->scheme) && os64_streq(pa->host, pb->host) &&', 'return os64_streq(pa->scheme, pb->scheme) &&'),
    ('recursion-ignores-the-port', 'effective_port(pa) == effective_port(pb) && os64_streq(pa->path, pb->path);', '(effective_port(pa) != 0 || effective_port(pb) != 0) && os64_streq(pa->path, pb->path);'),
    ('recursion-ignores-the-path', 'effective_port(pa) == effective_port(pb) && os64_streq(pa->path, pb->path);', 'effective_port(pa) == effective_port(pb);'),
    ('recursion-port-as-spelled', '    return u->port != 0 ? u->port : way_scheme_default_port(u->scheme);', '    return u->port;'),
    ('recursion-counts-the-fragment', "    while (url[n] != '\\0' && url[n] != '#')", "    while (url[n] != '\\0')"),
    ('recursion-a-prefix-is-enough', '    if (na != nb)\n        return false;\n    for (size_t i = 0; i < na; i++)', '    if (na > nb)\n        return false;\n    for (size_t i = 0; i < na; i++)'),
    ('recursion-compares-lengths-only', '        if (a[i] != b[i])\n            return false;\n    return true;', '        (void)0;\n    return true;'),
    ('javascript-fetched', '    if (os64_streq(scheme, "javascript"))\n        return WAY_FRAME_JAVASCRIPT;\n', ''),
    ('file-always-local', '            if (urls == NULL || !local_address(urls[i]) || web_origin)\n                return WAY_FRAME_LOCAL_REFUSED;', '            (void)web_origin;\n            (void)local_address;'),
    ('file-ignores-the-origin', '            if (urls == NULL || !local_address(urls[i]) || web_origin)', '            if (urls == NULL || !local_address(urls[i]) || (web_origin && false))'),
    ('file-ignores-the-address', '            if (urls == NULL || !local_address(urls[i]) || web_origin)', '            if (urls == NULL || (!local_address(urls[i]) && false) || web_origin)'),
    ('file-local-without-addresses', '            if (urls == NULL || !local_address(urls[i]) || web_origin)', '            if ((urls != NULL && !local_address(urls[i])) || web_origin)'),
    ('file-null-address-is-local', '    return url != NULL && os64_url_scheme_of(url, scheme, sizeof(scheme)) && os64_streq(scheme, "file");', '    return url == NULL || (os64_url_scheme_of(url, scheme, sizeof(scheme)) && os64_streq(scheme, "file"));'),
    ('file-asks-the-parent-only', '        for (size_t i = 0; i < n; i++) {\n            bool web_origin', '        for (size_t i = 0; i < n && i < 1; i++) {\n            bool web_origin'),
    ('file-under-http-is-local', 'return os64_streq(scheme, "http") || os64_streq(scheme, "https");', 'return os64_streq(scheme, "https");'),
    ('every-scheme-fetched', '    if (web_scheme(scheme))\n        return WAY_FRAME_ALLOWED;\n    return WAY_FRAME_UNSUPPORTED;', '    return WAY_FRAME_ALLOWED;'),
    ('no-scheme-fetched', '    if (!os64_url_scheme_of(url, scheme, sizeof(scheme)))\n        return WAY_FRAME_UNSUPPORTED;', '    if (!os64_url_scheme_of(url, scheme, sizeof(scheme)))\n        return WAY_FRAME_ALLOWED;'),
    # The names.
    ('a-name-repeats', '    case WAY_FRAME_XFO_CONFLICT:    return "x-frame-options-conflict";', '    case WAY_FRAME_XFO_CONFLICT:    return "x-frame-options-deny";'),
]

path = root / POLICY
caught, missed, unbuilt = [], [], []
for name, old, new in mutants:
    if args.only and args.only not in name:
        continue
    original = path.read_bytes()
    text = original.decode()
    if text.count(old) != 1:
        print(f'{name}: the text to break is not found once in {POLICY}', file=sys.stderr)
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
            print(f'{name}: {POLICY} WAS NOT RESTORED', file=sys.stderr)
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

print(f'\nframe policy mutants: {len(caught)} caught, {len(missed)} missed, {len(unbuilt)} did not build')
if missed:
    print('missed: ' + ', '.join(missed))
if unbuilt:
    print('did not build: ' + ', '.join(unbuilt))
sys.exit(1 if missed or unbuilt else 0)
