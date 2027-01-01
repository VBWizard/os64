#!/usr/bin/env python3
"""One deliberate break at a time to the declarative shadow roots a page's
and a frame's document make in yonder (the document parse's policy,
kPageDeclarative in yonder.c, which asks libdom's os64_dom_disables_shadow,
and libhtml's refusal of a host the parse's document does not own), against
the scripted-page host's declarative cases: a mutant is CAUGHT when they
fail, and MISSED when they pass, which means a test is missing and gets
written. A build failure is neither. Each verdict names the first case
that failed, so a catch says which rule's case saw it.

The shape is test_yonder_frames_input_mutants.py's: each mutant is applied
to the worktree's copy of its file, the cases are run with the frames
switch on (YONDER_FRAMES_ONLY=dsd runs them alone), and the file is put
back from the bytes read before the change, checked byte for byte, whatever
happens. Run it from a clean tree, through tools/mutants_parallel.py; the
per-mutant logs are in --logs.
"""
import argparse
import pathlib
import re
import subprocess
import sys

parser = argparse.ArgumentParser()
parser.add_argument('--logs', type=pathlib.Path, default=pathlib.Path('/tmp/yonder-dsd-document-mutants'))
parser.add_argument('--only', help='run the mutants whose name contains this')
args = parser.parse_args()
root = pathlib.Path(__file__).resolve().parent.parent
args.logs.mkdir(parents=True, exist_ok=True)

YONDER = 'userland/apps/yonder/yonder.c'
TREE = 'userland/libhtml/tree.c'
CUSTOM = 'userland/libdom/custom.c'
CASES = 'YONDER_FRAMES=on YONDER_FRAMES_ONLY=dsd bash tools/test_yonder_scripts_host.sh'

# (name, file, old, new, harness). Each breaks one rule; none supplies a
# replacement expectation.
mutants = [
    # A host the parse's document does not own (adopted elsewhere by a
    # script before its template) gets no root.
    ('declarative-host-unowned', TREE,
     '        !os64_html_owns_node(&p->d->pub, host) ||\n', '', CASES),
    # A page's document parse makes declarative roots while shadow trees
    # are on.
    ('page-declarative-never', YONDER,
     '    opt.declarative = s_shadow_dom ? &kPageDeclarative : NULL;',
     '    opt.declarative = NULL;', CASES),
    # A definition that disables shadow roots refuses the root.
    ('page-policy-refuses-nothing', YONDER,
     '            return true;\n    return false;\n}\n\nstatic Page *page_of_host',
     '            return false;\n    return false;\n}\n\nstatic Page *page_of_host', CASES),
    # A binding answers for hosts in its own document alone: a name one
    # window defined does not refuse a root in another window's document.
    ('disables-shadow-any-document', CUSTOM,
     'os64_html_node_document(host) == dom->document->document &&\n           ', '', CASES),
]

caught, missed, unbuilt = [], [], []
for name, rel, old, new, harness in mutants:
    if args.only and args.only not in name:
        continue
    path = root / rel
    original = path.read_bytes()
    text = original.decode()
    if text.count(old) != 1:
        print(f'{name}: the text to break is not found once in {rel}', file=sys.stderr)
        unbuilt.append(name)
        print(f'{name}: did not build', flush=True)
        continue
    log = args.logs / f'{name}.log'
    try:
        path.write_text(text.replace(old, new))
        with log.open('w') as out:
            try:
                result = subprocess.run(['bash', '-c', harness], cwd=root, stdout=out, stderr=out, timeout=2400)
                code = result.returncode
            except subprocess.TimeoutExpired:
                code = 'timeout'
    finally:
        path.write_bytes(original)
        if path.read_bytes() != original:
            print(f'{name}: {rel} WAS NOT RESTORED', file=sys.stderr)
            sys.exit(2)
    body = log.read_text(errors='replace')
    # A compiler's error, not a sanitizer's "runtime error:", which is a catch.
    built = re.search(r'\.(c|h|inc):\d+:\d+: error:', body) is None and 'undefined reference' not in body
    by = ''
    if not built:
        unbuilt.append(name)
        verdict = 'did not build'
    elif code != 0:
        caught.append(name)
        first = re.search(r'^FAIL: (.*)$', body, re.M)
        sanitizer = re.search(r'^(==\d+==ERROR: .*|.*runtime error: .*)$', body, re.M)
        seen = min((m for m in (first, sanitizer) if m is not None), key=lambda m: m.start(), default=None)
        verdict = 'caught'
        by = '\n    by ' + (seen.group(1) if seen is not None else f'exit {code}')
    else:
        missed.append(name)
        verdict = 'MISSED'
    # The verdict line alone is what tools/mutants_parallel.py reads (its
    # VERDICT pattern); the case that caught it follows on a line of its own.
    print(f'{name}: {verdict}{by}', flush=True)

print(f'\nyonder dsd document mutants: {len(caught)} caught, {len(missed)} missed, {len(unbuilt)} did not build')
if missed:
    print('missed: ' + ', '.join(missed))
if unbuilt:
    print('did not build: ' + ', '.join(unbuilt))
sys.exit(1 if missed or unbuilt else 0)
