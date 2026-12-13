#!/usr/bin/env python3
"""One deliberate break at a time to the public-suffix lookup
(userland/libway/suffix.c), the generator of its table
(userland/tools/psl_table.py), the origins that ask it
(userland/libway/origin.c) and the cookie jar's Domain
(userland/libway/jar.c), against tools/test_way_suffix_host.sh and
tools/test_way_origin_host.sh, and a jar mutant against
tools/test_way_host.sh instead: a mutant is CAUGHT when a suite fails,
MISSED when they pass, which means a test is missing and gets written. A build failure is neither: every
mutant must build under the suite's -Werror. A mutant that loops forever
is caught by the timeout. A name is lowercase letters, digits and hyphens,
the only names mutants_parallel.py's verdict line reads.

What is broken: the comparison (its order, the end of a name), the search
(its bounds), a label's start, the walk (each rule kind ignored or misapplied, the longest
match, the default rule, the exception's label), what has no answer (NULL,
empty, IP literals, each empty label, the root's trailing dot), the site
(none for a suffix, one label more), the generator (A-labels, kinds,
sorting), and the origins (a site by its host or its suffix, the scheme
left out, nothing cross-site, the partition by host, Fetch Metadata quiet
again for a same-site request), and the jar (no Domain a suffix, every
Domain one, a suffix that is the setting host kept for its domain or
refused, a __Host- cookie judged by the host-only flag instead of the
Domain given, a file's domain line on a suffix read).

Not broken, because no test could tell: the comparison's bytes read signed
(every name and host is ASCII); the generator reading a line past its
first whitespace (the pinned list writes nothing there).

Each mutant is applied to the tree's copy of the file, the suite is run,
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
parser.add_argument('--logs', type=pathlib.Path, default=pathlib.Path('/tmp/way-suffix-mutants'))
parser.add_argument('--only', help='run the mutants whose name contains this')
args = parser.parse_args()
root = pathlib.Path(__file__).resolve().parent.parent
args.logs.mkdir(parents=True, exist_ok=True)

SUFFIX = 'userland/libway/suffix.c'
TABLE = 'userland/tools/psl_table.py'
ORIGIN = 'userland/libway/origin.c'
JAR = 'userland/libway/jar.c'
CASES = 'bash tools/test_way_suffix_host.sh && bash tools/test_way_origin_host.sh'
JAR_CASES = 'bash tools/test_way_host.sh'

mutants = [
    # The comparison.
    ('compare-takes-a-prefix', SUFFIX, "    return name[length] == '\\0' ? 0 : -1;", '    return 0;'),
    ('compare-reversed', SUFFIX, '            return a < b ? -1 : 1;', '            return a < b ? 1 : -1;'),
    # The search.
    ('search-misses-the-last-row', SUFFIX, '    uint32_t lo = 0, hi = way_suffix_row_count;',
     '    uint32_t lo = 0, hi = way_suffix_row_count - 1;'),
    ('search-misses-the-first-row', SUFFIX, '    uint32_t lo = 0, hi = way_suffix_row_count;',
     '    uint32_t lo = 1, hi = way_suffix_row_count;'),
    ('search-stalls', SUFFIX, '            lo = mid + 1;', '            lo = mid;'),
    ('search-goes-the-wrong-way', SUFFIX, '        if (order < 0)\n            hi = mid;', '        if (order > 0)\n            hi = mid;'),
    # The labels.
    ('label-start-off-by-one', SUFFIX, "    while (at > 0 && host[at - 1] != '.')", "    while (at > 0 && host[at] != '.')"),
    # The walk.
    ('exception-ignored', SUFFIX, '        if (kinds & WAY_SUFFIX_EXCEPTION)\n', '        if ((kinds & WAY_SUFFIX_EXCEPTION) && false)\n'),
    ('exception-keeps-its-label', SUFFIX, '            return shorter;', '            return (void)shorter, at;'),
    ('exception-not-remembered', SUFFIX, '    for (size_t at = last;; shorter = at, at = label_start(host, at - 2)) {',
     '    for (size_t at = last;; at = label_start(host, at - 2)) {'),
    ('plain-ignored', SUFFIX, '        if (kinds & WAY_SUFFIX_PLAIN)\n            best = at;\n', ''),
    ('first-plain-wins', SUFFIX, '        if (kinds & WAY_SUFFIX_PLAIN)\n            best = at;',
     '        if ((kinds & WAY_SUFFIX_PLAIN) && best == last)\n            best = at;'),
    ('wildcard-ignored', SUFFIX, '        if ((kinds & WAY_SUFFIX_WILDCARD) && at > 0)\n            best = label_start(host, at - 2);\n', ''),
    ('wildcard-takes-no-label', SUFFIX, '            best = label_start(host, at - 2);', '            best = at;'),
    ('wildcard-on-its-own-name', SUFFIX, '        if ((kinds & WAY_SUFFIX_WILDCARD) && at > 0)', '        if (kinds & WAY_SUFFIX_WILDCARD)'),
    ('no-default-rule', SUFFIX, '    size_t best = last;', '    size_t best = end;'),
    ('walk-stops-at-the-last-label', SUFFIX, '        if (at == 0)\n            return best;', '        if (true)\n            return best;'),
    # What has no answer.
    ('null-host-taken', SUFFIX, '    if (host == NULL || host[0]', '    if (host[0]'),
    ('empty-host-taken', SUFFIX, "host == NULL || host[0] == '\\0' || way_host_is_ip", 'host == NULL || way_host_is_ip'),
    ('ip-has-a-suffix', SUFFIX, " || way_host_is_ip(host))", ')'),
    ('trailing-dot-refused', SUFFIX, "    size_t end = host[length - 1] == '.' ? length - 1 : length;", '    size_t end = length;'),
    ('leading-dot-taken', SUFFIX, "(i == 0 || host[i - 1] == '.')", "(i != 0 && host[i - 1] == '.')"),
    ('double-dot-taken', SUFFIX, "(i == 0 || host[i - 1] == '.')", '(i == 0)'),
    ('two-trailing-dots-taken', SUFFIX, "    if (end == 0 || host[end - 1] == '.')", '    if (end == 0)'),
    ('suffix-of-unchecked', SUFFIX, '    return end == 0 ? NULL : host + suffix_start(host, end);', '    return host + suffix_start(host, end);'),
    # The site.
    ('a-suffix-has-a-site', SUFFIX, '    return suffix == 0 ? NULL :', '    return suffix == 0 ? host :'),
    ('site-is-the-suffix', SUFFIX, 'host + label_start(host, suffix - 2);', 'host + suffix;'),
    ('site-unchecked', SUFFIX, '    size_t end = labels_end(host);\n    if (end == 0)\n        return NULL;\n', '    size_t end = labels_end(host);\n'),
    # The generator.
    ('generator-no-a-labels', TABLE, "    return label if label.isascii() else 'xn--' + label.encode('punycode').decode('ascii')",
     '    return label'),
    ('generator-wildcard-as-plain', TABLE, '        kind, name = WILDCARD, rule[2:]', '        kind, name = PLAIN, rule[2:]'),
    ('generator-exception-as-plain', TABLE, '        kind, name = EXCEPTION, rule[1:]', '        kind, name = PLAIN, rule[1:]'),
    ('generator-unsorted', TABLE, "    return sorted(rows.items(), key=lambda row: row[0].encode('ascii'))", '    return list(rows.items())'),
    ('generator-sorted-backwards', TABLE, "key=lambda row: row[0].encode('ascii'))", "key=lambda row: row[0].encode('ascii'), reverse=True)"),
    ('generator-drops-a-kind', TABLE, "        flags = ' | '.join(k for k in (PLAIN, WILDCARD, EXCEPTION) if k in kinds)",
     "        flags = ' | '.join(k for k in (PLAIN, WILDCARD) if k in kinds) or PLAIN"),
    # The origins that ask the list (PS.2).
    ('same-site-by-host', ORIGIN, '    return site != NULL ? site : host;', '    return (void)site, host;'),
    ('same-site-by-suffix', ORIGIN, '    const char *site = way_suffix_site(host);', '    const char *site = way_suffix_of(host);'),
    ('same-site-ignores-scheme', ORIGIN,
     '    return os64_streq(a->scheme, b->scheme) && os64_streq(host_site(a->host), host_site(b->host));',
     '    return os64_streq(host_site(a->host), host_site(b->host));'),
    ('site-never-cross', ORIGIN, '    return way_origin_same_site(a, b) ? WAY_SITE_SAME_SITE : WAY_SITE_CROSS_SITE;',
     '    return WAY_SITE_SAME_SITE;'),
    ('partition-by-host', ORIGIN, '"%s %s", page->scheme, host_site(page->host));', '"%s %s", page->scheme, page->host);'),
    ('metadata-quiet-when-same-site', ORIGIN, '    if (ok && trustworthy) {',
     '    if (ok && trustworthy && m->site != WAY_SITE_SAME_SITE) {'),
    # The jar's Domain (PS.3), against the jar's own suite.
    ('jar-suffix-never', JAR, '    return way_suffix_of(domain) == domain;', '    return (void)domain, false;', JAR_CASES),
    ('jar-suffix-any-ending', JAR, '    return way_suffix_of(domain) == domain;',
     '    return way_suffix_of(domain) != NULL;', JAR_CASES),
    ('jar-suffix-host-keeps-domain', JAR, '        h->have_domain = false;\n', '', JAR_CASES),
    ('jar-suffix-host-refused', JAR, '        if (!os64_streq(from_host, h->domain))\n            return false;',
     '        return false;', JAR_CASES),
    ('jar-host-prefix-by-flag', JAR, '!(h->secure && encrypted && !domain_given && os64_streq(h->path, "/"))',
     '!(h->secure && encrypted && ((void)domain_given, !h->have_domain) && os64_streq(h->path, "/"))', JAR_CASES),
    ('jar-file-suffix-line-kept', JAR, '    if (!judged(h, h->domain, h->path, secure) || h->have_domain != sub)',
     '    if (!judged(h, h->domain, h->path, secure))', JAR_CASES),
]

caught, missed, unbuilt = [], [], []
for name, rel, old, new, *own_cases in mutants:
    cases = own_cases[0] if own_cases else CASES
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
    try:
        path.write_text(text.replace(old, new))
        with log.open('w') as out:
            try:
                result = subprocess.run(['bash', '-c', cases], cwd=root, stdout=out, stderr=out, timeout=300)
                code = result.returncode
            except subprocess.TimeoutExpired:
                code = 'timeout'
    finally:
        path.write_bytes(original)
        if path.read_bytes() != original:
            print(f'{name}: {rel} WAS NOT RESTORED', file=sys.stderr)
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

print(f'\nway suffix mutants: {len(caught)} caught, {len(missed)} missed, {len(unbuilt)} did not build')
if missed:
    print('missed: ' + ', '.join(missed))
if unbuilt:
    print('did not build: ' + ', '.join(unbuilt))
sys.exit(1 if missed or unbuilt else 0)
