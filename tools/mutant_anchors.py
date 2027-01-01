#!/usr/bin/env python3
"""Name the mutants whose text is no longer in the code they break.

    tools/mutant_anchors.py                           # the whole tree, exit 0
    tools/mutant_anchors.py origin/some-base          # before a push
    tools/mutant_anchors.py [base] --only test_garb_mutants.py,...

A mutant is made by replacing a piece of a file's text where it is found,
once. When the code moves, the text is found nowhere (or in two places) and
the mutant can no longer be made, so the rule it breaks goes untried until
somebody runs that harness and reads why. This says so at the push that moves
the code.

Given a base, the exit status is 1 when a mutant's text was found once at the
merge base of `base` and HEAD and is not now. Those are this change's to put
back on the code that holds their rule, and are printed marked KILLED. So is
one whose text was found once in a commit since that wrote its harness, which
is how a mutant younger than the merge base is told. A mutant that young with
its text in none of them is printed NEVER MADE and fails too: a change that
brings a mutant owes one that can be made. The others were dead before and
are printed without failing. With no base every dead one is printed and the
status is 0.

NOTHING RUNS. A harness does its work as it is loaded, so none is imported:
each is read with `ast`, now from the files on disk and at the merge base
from git. A mutant is an entry of the harness's list, its name first:

    (name, old, new)            (name, file, old, new)
    (name, old, new, file)      (name, file, [(old, new), ...])
    (name, [(file, old, new), ...])
    (name, file, suite, old, new)   (name, suite, file, old, new)

and whatever else after them. Its parts are strings, or are put together from
strings bound at the top of the harness. A file is spelled as a path, as a
name in a directory the harness names, or, where the entry has none, once for
the whole list: it is then the file named in the harness in which most of the
list's texts are found, which is worked out here rather than read.

WHAT IS NOT READ IS SAID, by name and why, and on the last line: a text built
as the harness runs, or one looked for in a part of its file. `0 killed` says
nothing of those. For them each string of the harness that a changed file
held once at the base and does not now is printed marked LOOK: it may be the
text a mutant looks for, whose place this change took, or the text one
writes, which is no matter. It does not fail.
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
PLACE = re.compile(r'[\w.-]+')


def git(*command):
    return subprocess.run(['git', '-C', str(root), *command], capture_output=True, text=True, errors='replace')


class Code:
    """The tree's files, on disk or at a revision."""

    def __init__(self, revision=None):
        self.revision = revision
        self.paths = None if revision is None else set(
            git('ls-tree', '-r', '--name-only', revision).stdout.splitlines())
        self.kept = {}

    def has(self, path):
        return (root / path).is_file() if self.paths is None else path in self.paths

    def read(self, path):
        """A file's text, '' for one that is not there."""
        if path not in self.kept:
            self.kept[path] = '' if not self.has(path) else \
                (root / path).read_text(errors='replace') if self.revision is None else \
                git('show', f'{self.revision}:{path}').stdout
        return self.kept[path]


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
    if isinstance(node, ast.JoinedStr):
        parts = [value(p.value if isinstance(p, ast.FormattedValue) else p, names) for p in node.values]
        plain = all(p.conversion == -1 and p.format_spec is None for p in node.values
                    if isinstance(p, ast.FormattedValue))
        return ''.join(parts) if plain and all(isinstance(p, str) for p in parts) else None
    if isinstance(node, ast.Call) and isinstance(node.func, ast.Attribute) and not node.keywords and \
            node.func.attr in ('replace', 'format'):
        text, given = value(node.func.value, names), [value(a, names) for a in node.args]
        if isinstance(text, str) and all(isinstance(g, str) for g in given):
            try:
                return getattr(text, node.func.attr)(*given)
            except (IndexError, KeyError, TypeError, ValueError):
                return None
    # str(pathlib.PurePath('tools', 'x.py')): a path mutants_parallel.py is
    # not to take for a suite.
    if isinstance(node, ast.Call) and not node.keywords and node.args:
        called, given = ast.unparse(node.func), [value(a, names) for a in node.args]
        if called == 'str' and len(given) == 1 and isinstance(given[0], str):
            return given[0]
        if called in ('pathlib.PurePath', 'pathlib.Path') and all(isinstance(g, str) for g in given):
            return '/'.join(given)
    return None


def is_suite(v):
    return SUITE.search(v) is not None if isinstance(v, str) else \
        isinstance(v, tuple) and v != () and all(is_suite(part) for part in v)


def is_file(path):
    return isinstance(path, str) and SOURCE.fullmatch(path) is not None


class Harness:
    """What a harness says of its mutants, read from its text alone. The code
    they break is another matter, and may be another revision's (`counts`);
    `exists` says whether a word is one of its files."""

    def __init__(self, text, exists):
        self.tree = ast.parse(text)
        self.exists = exists
        self.names = {}
        for node in self.tree.body:
            if isinstance(node, ast.Assign) and isinstance(node.targets[0], ast.Name):
                self.names[node.targets[0].id] = value(node.value, self.names)
        self.strings = {n.value for n in ast.walk(self.tree)
                        if isinstance(n, ast.Constant) and isinstance(n.value, str)}
        spelled = self.strings | {v for v in self.names.values() if isinstance(v, str)}
        self.files = sorted(s for s in spelled if is_file(s) and not is_suite(s) and exists(s))
        self.places = sorted(s for s in spelled if re.fullmatch(r'\w[\w./-]*', s))
        if not self.files:
            self.files = sorted({f for s in spelled if s.endswith(('.c', '.h', '.inc')) for f in self.found_at(s)})
        # A harness that asks for its text and does not count it replaces it
        # wherever it is found.
        self.counts_its_text = '.count(' in text
        self.cuts_its_file = self.cuts()
        # [name, [(files it may be in, text)], why it is not read or None]
        self.mutants = []
        listed = set()
        for node in self.lists():
            for entry in node.elts:
                if isinstance(entry, ast.Tuple) and len(entry.elts) >= 2:
                    listed.add(entry)
                    self.entry(entry, True)
                elif not isinstance(entry, ast.Constant):
                    self.mutants.append([f'line {entry.lineno}', [], 'made as the harness runs'])
        for node in ast.walk(self.tree):
            if isinstance(node, ast.Tuple) and len(node.elts) >= 4 and node not in listed:
                self.entry(node, False)

    def lists(self):
        """The lists bound, or added, to a name that says mutants."""
        for node in ast.walk(self.tree):
            target = None
            if isinstance(node, ast.Assign):
                target, given = node.targets[0], node.value
            elif isinstance(node, ast.AugAssign):
                target, given = node.target, node.value
            elif isinstance(node, ast.Call) and isinstance(node.func, ast.Attribute) and \
                    node.func.attr == 'extend' and node.args:
                target, given = node.func.value, node.args[0]
            if not isinstance(target, ast.Name) or 'mutants' not in target.id.lower():
                continue
            parts = [given]
            while parts:
                part = parts.pop(0)
                if isinstance(part, ast.BinOp):
                    parts[:0] = [part.left, part.right]
                elif isinstance(part, ast.List):
                    yield part

    def cuts(self):
        """Whether it counts a text in a slice of its file."""
        slices = {t.id for n in ast.walk(self.tree) if isinstance(n, ast.Assign) and
                  isinstance(n.value, ast.Subscript) and isinstance(n.value.slice, ast.Slice)
                  for t in n.targets if isinstance(t, ast.Name)}
        return any(isinstance(n, ast.Attribute) and n.attr == 'count' and isinstance(n.value, ast.Name) and
                   n.value.id in slices for n in ast.walk(self.tree))

    def found_at(self, spelled):
        """The files a word that is no path may name: one of a directory the
        harness spells, whole or under userland/, with or without `.c`."""
        if not isinstance(spelled, str) or not PLACE.fullmatch(spelled):
            return []
        names = [spelled] if '.' in spelled else [spelled + '.c']
        # `page-x`: test_dom_mutants.py's spelling of libpage's x.c.
        directories = self.places
        if spelled.startswith('page-'):
            names, directories = [spelled.removeprefix('page-') + '.c'], ['libpage']
        return sorted({f'{under}{d}/{n}' for d in directories for under in ('', 'userland/') for n in names
                       if self.exists(f'{under}{d}/{n}')})

    def entry(self, node, listed):
        parts = value(node, self.names)
        name = parts[0]
        if not isinstance(name, str) or is_file(name):
            if listed and len(parts) >= 3:
                self.mutants.append([f'line {node.lineno}', [], 'its name is made as the harness runs'])
            return
        rest = parts[1:]
        if len(rest) >= 2 and is_file(rest[0]):
            old = rest[2] if len(rest) > 2 and is_suite(rest[1]) else rest[1]
            # One entry may make several replacements, each (old, new).
            olds = [o[0] if isinstance(o, tuple) and o else o for o in old] if isinstance(old, tuple) else [old]
            edits = [([rest[0]], o) for o in olds]
        elif not listed:
            return
        elif len(rest) == 1 and isinstance(rest[0], tuple):
            edits = [([e[0]] if is_file(e[0]) else self.found_at(e[0]), e[1])
                     for e in rest[0] if isinstance(e, tuple) and len(e) == 3]
            if len(edits) != len(rest[0]):
                edits = []
        else:
            edits = [([rest[2]], rest[0])] if len(rest) >= 3 and is_file(rest[2]) else []
            for at in (1, 0):
                if not edits and len(rest) >= at + 3:
                    files = [rest[at]] if is_file(rest[at]) else self.found_at(rest[at])
                    if files:
                        edits = [(files, rest[at + 1])]
            if not edits and len(rest) in (2, 3):
                edits = [(self.files, rest[0])]
        why = None
        if not edits or not all(files for files, _ in edits):
            why = 'no file could be told for it'
        elif not all(isinstance(old, str) for _, old in edits):
            why = 'its text is made as the harness runs'
        self.mutants.append([name, edits, why])

    def counts(self, code):
        """{name: (the times its text is found in its file, that file, why it
        is not read or None)} against `code`."""
        homes, out = {}, {}

        def times(path, old):
            return code.read(path).count(old)
        for _, edits, why in self.mutants:
            for files, old in edits if why is None else []:
                votes = homes.setdefault(tuple(files), dict.fromkeys(files, 0))
                for path in files if len(files) > 1 else []:
                    votes[path] += times(path, old) == 1
        for name, edits, why in self.mutants:
            worst = (1, None)
            for files, old in edits if why is None else []:
                votes = homes[tuple(files)]
                home = max(files, key=votes.get)
                # One of the list may be another file's.
                if times(home, old) == 0:
                    home = next((f for f in files if times(f, old) == 1), home)
                n = times(home, old)
                if n > 1 and not self.counts_its_text:
                    n = 1
                if n > 1 and self.cuts_its_file:
                    why = 'its text is looked for in a part of its file'
                if worst[0] == 1:
                    worst = (n, home)
            # A name entered twice is as alive as its worse entry.
            if name not in out or (out[name][2] is None and out[name][0] == 1):
                out[name] = (*worst, why)
        return out


disk = Code()
base = changed = None
if args.base:
    got = git('merge-base', args.base, 'HEAD')
    if got.returncode != 0:
        sys.exit(f'mutant_anchors: no merge base of {args.base} and HEAD')
    merge_base = got.stdout.strip()
    base = Code(merge_base)
    # --no-renames: the texts of a file moved away are gone from its old name.
    changed = git('diff', '--name-only', '--no-renames', '--diff-filter=MDT', merge_base).stdout.splitlines()
    changed = [p for p in changed if SOURCE.fullmatch(p) and not p.endswith('_mutants.py')]


def once(counts):
    return {m for m, (times, _, why) in counts.items() if times == 1 and why is None}


def alive_since(harness, name, gone):
    """Which of `gone`, none of them alive at the base, were in the code of a
    commit since that wrote the harness, `name`."""
    alive = set()
    for commit in git('log', '--format=%H', f'{merge_base}..HEAD', '--', name).stdout.split():
        if gone <= alive:
            break
        alive |= once(harness.counts(Code(commit)))
    return alive


def looks(harness):
    """The strings of a harness not wholly read that a changed file held once
    at the base and does not now."""
    for text in sorted(harness.strings):
        if sum(c.isalnum() for c in text) < 6 or text.replace('-', '_').isidentifier():
            continue
        for path in changed:
            n = disk.read(path).count(text)
            if n != 1 and base.read(path).count(text) == 1:
                yield path, n, text


dead = killed = never = 0
harnesses = []
unread = []
for path in sorted((root / 'tools').glob('test_*_mutants.py')):
    if only is not None and path.name not in only:
        continue
    harnesses.append(path.name)
    name = f'tools/{path.name}'
    # A file this change took away is still the file its mutants break.
    harness = Harness(disk.read(name), lambda f: disk.has(f) or (base is not None and base.has(f)))
    now = harness.counts(disk)
    lost = {}
    for mutant, (_, _, why) in now.items():
        if why:
            lost.setdefault(why, []).append(mutant)
    if not now:
        lost = {'its mutants are in no list this reads': ['all']}
    for why, mutants in lost.items():
        count = f'{len(mutants)} of {len(now)}' if now else 'all'
        unread.append(f'{path.name} ({count}: {why})')
    if lost and base:
        for file, times, text in looks(harness):
            print(f'{path.name}: LOOK: {file} held this once and holds it {times} times now: {text[:110]!r}')
    gone = {m: (times, file) for m, (times, file, why) in now.items() if why is None and times != 1}
    if not gone:
        continue
    alive, old = set(), {}
    if base:
        # The harness as it is, against the code as it was, tells of a text
        # this change spells; as it was, of one it spells otherwise now.
        if base.has(name):
            old = Harness(base.read(name), base.has).counts(base)
        alive = once(old) | once(harness.counts(base))
        alive |= alive_since(harness, name, set(gone) - alive)
    print(f'{path.name}: {len(gone)} of {len(now)}')
    for mutant, (times, file) in gone.items():
        mark = ''
        if mutant in alive:
            mark, killed = ' KILLED by this change', killed + 1
        elif base and mutant not in old:
            mark, never = ' NEVER MADE: it came with this change', never + 1
        print(f'    {mutant}: its text is found {times} times in {file}{mark}')
    dead += len(gone)

for line in unread:
    print(f'mutant_anchors: NOT READ: {line}')
said = f'mutant_anchors: {dead} dead'
if base:
    said += f', {killed} of them killed since the merge base'
    if never:
        said += f', {never} never made'
said += (f'; {len(unread)} NOT READ (above), of which this says nothing' if unread else
         f'; every mutant of {len(harnesses)} harnesses read')
print(said)
sys.exit(1 if killed or never else 0)
