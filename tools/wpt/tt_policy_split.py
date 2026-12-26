#!/usr/bin/env python3
"""A trusted-types run's results, split into the pages that send a Trusted
Types policy and the rest (TRUSTED_TYPES.md § 1.2).

    tools/test_yonder_wpt_host.sh trusted-types > run.txt
    python3 -I tools/wpt/tt_policy_split.py .vendor/wpt run.txt

While nothing is enforced, a page that sends a policy runs without it, so
its passes are no claim; the passes on the other pages are. A page sends a
policy when the file it comes from (WPT's manifest says which, through
tools/wpt/pages.py) has a `.headers` sidecar with a Content-Security-Policy
or Content-Security-Policy-Report-Only header, or a `<meta http-equiv>`
of either, that names `trusted-types` or `require-trusted-types-for`.

Prints, for each kind, its pages, its tests and its passes, counting the
runner's PASS, FAIL, TIMEOUT, NOTRUN and PRECONDITION_FAILED lines (a NEW line
repeats a PASS against the expectations and is not counted again).
"""
import os
import re
import subprocess
import sys

DIRECTORY = 'trusted-types'
RESULTS = ('PASS', 'FAIL', 'TIMEOUT', 'NOTRUN', 'PRECONDITION_FAILED')
NAMES_TT = re.compile(r'(?i)\b(trusted-types|require-trusted-types-for)\b')
CSP = re.compile(r'(?i)content-security-policy')


def sources(checkout):
    here = os.path.dirname(os.path.abspath(__file__))
    out = subprocess.run([sys.executable, '-I', os.path.join(here, 'pages.py'),
                          os.path.join(checkout, 'MANIFEST.json'), DIRECTORY],
                         check=True, capture_output=True, text=True).stdout
    found = {}
    for line in out.splitlines():
        field = line.split('\t')
        if field[0] == 'run':
            found[field[1]] = field[2]
    return found


def sends_policy(checkout, source):
    path = os.path.join(checkout, source)
    sidecar = path + '.headers'
    if os.path.isfile(sidecar):
        with open(sidecar, errors='replace') as f:
            for line in f:
                name, _, value = line.partition(':')
                if CSP.fullmatch(name.strip()) or name.strip().lower() == 'content-security-policy-report-only':
                    if NAMES_TT.search(value):
                        return True
    if source.endswith(('.html', '.htm')) and os.path.isfile(path):
        with open(path, errors='replace') as f:
            text = f.read()
        for meta in re.finditer(r'(?is)<meta\b[^>]*>', text):
            tag = meta.group(0)
            if re.search(r'(?i)http-equiv\s*=\s*["\']?content-security-policy', tag) and NAMES_TT.search(tag):
                return True
    return False


def main():
    if len(sys.argv) != 3:
        sys.exit('usage: tt_policy_split.py <checkout> <run output>')
    checkout, run = sys.argv[1], sys.argv[2]
    source_of = sources(checkout)
    counts = {True: [set(), 0, 0], False: [set(), 0, 0]}
    unknown = set()
    with open(run, errors='replace') as f:
        for line in f:
            field = line.rstrip('\n').split('\t')
            if len(field) < 3 or field[0] not in RESULTS:
                continue
            page = field[1]
            if page not in source_of:
                unknown.add(page)
                continue
            kind = counts[sends_policy(checkout, source_of[page])]
            kind[0].add(page)
            kind[1] += 1
            kind[2] += field[0] == 'PASS'
    for policy, name in ((True, 'pages with a policy'), (False, 'the rest')):
        pages, tests, passes = counts[policy]
        print(f'{name}: {len(pages)} pages, {tests} tests, {passes} pass')
    if unknown:
        sys.exit(f'tt_policy_split.py: {len(unknown)} pages the manifest does not list, '
                 f'first {sorted(unknown)[0]!r}')


if __name__ == '__main__':
    main()
