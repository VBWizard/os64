#!/usr/bin/env python3
"""Name the mutants whose text is no longer in the code they break.

    tools/mutant_anchors.py                           # the whole tree, exit 0
    tools/mutant_anchors.py origin/some-base          # before a push
    tools/mutant_anchors.py [base] --only test_garb_mutants.py,...

A mutant names a file and a piece of its text, and is made by replacing that
text where it is found, once. When the code moves, the text is found nowhere
(or in two places) and the mutant can no longer be made, so the rule it
breaks goes untried until somebody runs that harness and reads why. This says
so at the push that moves the code.

Given a base, the exit status is 1 when a mutant could be made at the merge
base of `base` and HEAD and cannot be made now: those are this change's to
put back on the code that holds their rule, and are printed marked KILLED.
The others were dead before it and are printed without failing. With no base
every dead one is printed and the status is 0.

NOTHING RUNS. A harness does its work as it is loaded, so none is imported:
each is read with `ast`, now from the files on disk and at the merge base
from git. What is read is a tuple of (name, file, text to find, ...), or
(name, file, suite, text to find, ...), whose parts are strings or names
bound to strings at the top of the harness. A harness that spells its
mutants another way is listed as not read, which says nothing about whether
its mutants are alive.
"""
import argparse
import ast
import pathlib
import re
import subprocess
import sys

parser = argparse.ArgumentParser(description='Name the mutants whose text is no longer in the code they break.')
parser.add_argument('base', nargs='?', help='a git revision: fail for mutants alive at its merge base with HEAD')
parser.add_argument('--only', help='comma-separated harness file names')
args = parser.parse_args()
root = pathlib.Path(__file__).resolve().parent.parent
only = set(args.only.split(',')) if args.only else None

SOURCE = re.compile(r'[\w./-]+/[\w.-]+\.(?:c|h|inc|S|js|mjs|py|sh|patch|html)')
SUITE = re.compile(r'\btools/\w+\.(?:sh|py)\b')


def git(*command):
    return subprocess.run(['git', '-C', str(root), *command], capture_output=True, text=True)


def on_disk(path):
    file = root / path
    return file.read_text(errors='replace') if file.is_file() else None


def reader_at(revision):
    kept = {}

    def read(path):
        if path not in kept:
            got = git('show', f'{revision}:{path}')
            kept[path] = got.stdout if got.returncode == 0 else None
        return kept[path]
    return read


def value(node, names):
    """What `node` is when every part of it can be read, with None for a part
    that cannot."""
    if isinstance(node, ast.Constant):
        return node.value
    if isinstance(node, ast.Name):
        return names.get(node.id)
    if isinstance(node, (ast.Tuple, ast.List)):
        return tuple(value(part, names) for part in node.elts)
    if isinstance(node, ast.BinOp) and isinstance(node.op, ast.Add):
        left, right = value(node.left, names), value(node.right, names)
        return left + right if left is not None and type(left) is type(right) else None
    return None


def is_suite(v):
    return SUITE.search(v) is not None if isinstance(v, str) else \
        isinstance(v, tuple) and v != () and all(is_suite(part) for part in v)


def mutants_of(harness, read):
    """{name: the times its text is found, or None when it cannot be read}."""
    text = read(harness)
    if text is None:
        return {}
    tree, names, found = ast.parse(text, harness), {}, {}
    for node in tree.body:
        if isinstance(node, ast.Assign) and isinstance(node.targets[0], ast.Name):
            names[node.targets[0].id] = value(node.value, names)
    for node in ast.walk(tree):
        if not isinstance(node, ast.Tuple) or len(node.elts) < 4:
            continue
        name, path, old, after = value(node, names)[:4]
        if not isinstance(name, str) or not isinstance(path, str) or not SOURCE.fullmatch(path):
            continue
        if is_suite(old):
            old = after
        # One entry may make several replacements, each (old, new).
        olds = [o[0] if isinstance(o, tuple) and o else o for o in old] if isinstance(old, tuple) else [old]
        if olds and all(isinstance(o, str) for o in olds):
            code = read(path)
            counts = [code.count(o) if code is not None else 0 for o in olds]
            times = next((n for n in counts if n != 1), 1)
        else:
            times = None
        # A name entered twice is as alive as its worse entry.
        if found.get(name, 1) == 1:
            found[name] = times
    return found


base = None
if args.base:
    got = git('merge-base', args.base, 'HEAD')
    if got.returncode != 0:
        sys.exit(f'mutant_anchors: no merge base of {args.base} and HEAD')
    base = reader_at(got.stdout.strip())

dead = killed = 0
unread = []
for path in sorted((root / 'tools').glob('test_*_mutants.py')):
    if only is not None and path.name not in only:
        continue
    harness = f'tools/{path.name}'
    now = mutants_of(harness, on_disk)
    if not now:
        unread.append(path.name)
        continue
    parts = [name for name, times in now.items() if times is None]
    if parts:
        unread.append(f'{path.name} ({len(parts)} of {len(now)})')
    gone = {name: times for name, times in now.items() if times not in (None, 1)}
    if not gone:
        continue
    before = mutants_of(harness, base) if base else {}
    print(f'{path.name}: {len(gone)} of {len(now)}')
    for name, times in gone.items():
        mine = before.get(name) == 1
        killed += mine
        print(f'    {name}: its text is found {times} times' + (' KILLED by this change' if mine else ''))
    dead += len(gone)

print(f'mutant_anchors: {dead} dead' + (f', {killed} of them killed since the merge base' if base else ''))
if unread:
    print(f'mutant_anchors: not read: {", ".join(unread)}')
sys.exit(1 if killed else 0)
