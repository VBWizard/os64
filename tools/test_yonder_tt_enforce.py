#!/usr/bin/env python3
"""test_yonder_tt_enforce.py <host> [page[/mode]...]

Runs the enforcement pages of tools/tt_captures through <host>
(test_yonder_tt_enforce_host.c) and compares each report with Chrome 159's
capture. A row is a match, equal but for Blink's prefix, the answer of a
member yonder does not have, or excused by its own name in
yonder_enforce.txt; anything else fails. tools/test_yonder_tt_enforce.sh
builds the host."""
import ast, collections, concurrent.futures, os, re, subprocess, sys

HERE = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'tt_captures')
NAMED = os.path.join(HERE, 'yonder_enforce.txt')
# page: its capture, and the modes captured
PAGES = {
    'enforce': ('none', 'req', 'req_ro'),
    'enforce_opt': ('none', 'req', 'req_ro'),
    'policies': ('none',),
    'inherit': ('none',),
    'during': ('req',),
    'jsstring': ('none', 'req'),
    'jsurl': ('none', 'req'),
    'reuse': ('none', 'req'),
    'nodes': ('none', 'req'),
    'realms': ('none', 'req'),
    'births': ('none',),
    'documents': ('req',),
    'slots': ('none', 'req'),
    'several': ('none', 'req'),
    'moves': ('req',),
    'where': ('req',),
    'converted': ('none',),
    'queued': ('none',),
    'said': ('none',),
    'status': ('req',),
    'order': ('req',),
}
# A page whose rows need more windows than yonder gives one page (DEBTS.md,
# "A frame that was touched keeps its window's slot"), visited a part at a
# time: each part's query, and the rows that are its own.
def third(word):
    return lambda row: row.split('|')[2] == word


PARTS = {'reuse': {w: lambda row, w=w: row.split('|')[3].startswith('the %s document' % w)
                   for w in ('first', 'second')},
         'policies': {w: third(w) for w in ('header', 'meta', 'report')},
         'births': {w: third(w) for w in ('births', 'window')},
         'moves': {w: third(w) for w in ('sinks', 'attributes', 'scripts', 'addresses')},
         'converted': {w: third(w) for w in ('markup', 'write', 'text', 'attribute', 'code', 'moved')},
         'queued': {w: third(w) for w in ('src', 'location', 'own', 'string', 'followed', 'aimed', 'named', 'reload')},
         'said': {w: third(w) for w in ('said', 'names', 'kept', 'gone', 'first', 'range')},
         'status': {**{w: third(w) for w in ('frame', 'after', 'inside', 'worker')},
                    **{q: lambda row, q=q: row.split('|')[2:4] == ['top', q.split('&')[0]]
                       for q in ('itself', 'itself404&status=404')}},
         'order': {w: third(w) for w in ('queue', 'beside', 'timers', 'endless', 'frame-queue', 'frame-beside',
                                         'frame-timers', 'worker-queue', 'worker-beside', 'worker-timers',
                                         'worker-endless', 'parsed')}}
# The words Blink puts before a DOM error's message, taken once from the front
# of the message of a value that is an error (DEBTS.md, "A DOM error's message
# lacks the words other browsers put first").
PREFIX = re.compile(r"^((?:throws |innerHTML )\w+Error: )(?:Failed to construct '[^']*': |"
                    r"Failed to (?:execute '[^']*' on|set the '[^']*' property on|"
                    r"read the '[^']*' property from) '[^']*': )")
# THE ABSENT MEMBERS (DEBTS.md, "The members that parse markup through a
# Sanitizer or a stream are absent" and "setHTMLUnsafe and its family take no
# Sanitizer"): a member's steps by name, and yonder's one answer to each. A
# step that gives another answer, or does anything beside it, is not excused.
GONE = 'ok string absent'
ABSENT = [(re.compile(r'(?:%s)$' % names), answer) for names, answer in (
    (r'setHTML', "throws TypeError: 'setHTML' is not a function"),
    (r'streamHTMLUnsafe (?:none|elements u|runScripts true|trusted)',
     "throws TypeError: cannot read property 'apply' of undefined"),
    (r'div\.(?:set|append|prepend|before|after|replaceWith)HTML', GONE))]
UNFILTERED = 'throws NotSupportedError: This browser has no Sanitizer to filter the markup with'
# The steps that name one: by their own options, or by a default policy whose
# options do (tt_hand_enforce_opt.html's kinds).
SANITIZER = re.compile(r'\w+HTMLUnsafe (?:default|elements u|sanitizer \{\}|new Sanitizer\(\{\}\)|trusted u)$')
SANITIZING = 'options_only', 'both'
# What Chrome sent a server for report-uri and report-to: yonder sends none
# (DEBTS.md), and the host answers for no server to take them.
SENT = 'application/csp-report', 'application/reports+json'


def modes():
    """tt_serve.py's MODES, read, not run: importing it starts a server."""
    with open(os.path.join(HERE, 'tt_serve.py'), encoding='utf-8') as f:
        tree = ast.parse(f.read())
    keep = [n for n in tree.body if isinstance(n, ast.Assign)
            and ast.unparse(n.targets[0]) in ('REQ', '(CSP, RO, META)', 'CSP, RO, META', 'MODES')]
    names = {}
    exec(compile(ast.Module(keep, []), 'tt_serve.py', 'exec'), {'__builtins__': {}}, names)
    return names['MODES'], names['META']


def captured(page, mode):
    with open(os.path.join(HERE, 'chrome_hand_%s.txt' % page), encoding='utf-8') as f:
        rows = [l for l in f.read().split('\n') if l]
    rows = [r for r in rows if r.split('|')[1] not in SENT]
    return [r for r in rows if len(PAGES[page]) == 1 or r.split('|')[0] == mode]


def visit(host, headers, page, mode):
    code, rows, err = 0, [], ''
    parts = PARTS.get(page, {'': lambda row: True})
    for part, mine in parts.items():
        query = '?which=' + part if part else ''
        out = subprocess.run([host, '--captures', HERE, '--page', 'tt_hand_%s.html%s' % (page, query), '--mode', mode] +
                             headers, capture_output=True, timeout=1500)
        code = code or out.returncode
        came = [l for l in out.stdout.decode('utf-8', 'replace').split('\n') if l and l != 'DONE']
        err += out.stderr.decode('utf-8', 'replace')
        err += ''.join('a row of another part than %s: %s\n' % (part, r) for r in came if not mine(r))
        rows += came
    for row in captured(page, mode):
        n = sum(mine(row) for mine in parts.values())
        if n != 1:
            err += 'a captured row in %d parts: %s\n' % (n, row)
    return code, rows, err


def split(row):
    """A row's first five fields, and its value."""
    f = row.split('|', 5)
    return '|'.join(f[:5]), f[5] if len(f) > 5 else ''


def differences(theirs, ours):
    """Both sides' unmatched rows as (Chrome's or '', ours or ''), a row
    paired with the first left on the other side that has its key."""
    left, right = collections.Counter(theirs), collections.Counter(ours)
    a = list((left - right).elements())
    b = list((right - left).elements())
    out = []
    for row in a:
        mate = next((r for r in b if split(r)[0] == split(row)[0]), '')
        if mate:
            b.remove(mate)
        out.append((row, mate))
    return out + [('', r) for r in b]


def absent(ours, theirs):
    """The steps (first four fields) that ended because yonder has no such
    member, having done nothing before that Chrome's did not."""
    steps = collections.defaultdict(list)
    for row in ours:
        steps['|'.join(row.split('|', 4)[:4])].append(row)
    found = set()
    for step, rows in steps.items():
        fields = step.split('|')
        ends = [r for r in rows if split(r)[0].endswith('|result')]
        if len(fields) < 4 or len(ends) != 1 or not all(r in theirs for r in rows if r != ends[0]):
            continue
        name = re.sub(r' \((?:string|trusted|default)\)$', '', fields[3])
        answer = split(ends[0])[1]
        if any(names.match(name) and answer == said for names, said in ABSENT) or \
                (answer == UNFILTERED and (SANITIZER.match(name) or fields[2] in SANITIZING)):
            found.add(step)
    return found


def named():
    """yonder_enforce.txt's rows: {page/mode: Counter of (key, value)}, a
    value `*` being any (free)."""
    with open(os.path.join(os.path.dirname(HERE), '..', 'DEBTS.md'), encoding='utf-8') as f:
        open_rows = [l for l in f if l.startswith('| **')]
    with open(NAMED, encoding='utf-8') as f:
        lines = [l for l in f.read().split('\n') if l and not l.startswith('#')]
    found, booked, i = collections.defaultdict(collections.Counter), None, 0
    while i < len(lines):
        if lines[i].startswith('= '):
            booked = lines[i][2:]
            if sum(l.startswith('| ' + booked) for l in open_rows) != 1:
                sys.exit('yonder_enforce.txt: no open row of DEBTS.md begins: ' + booked)
            i += 1
            continue
        run, key = lines[i].split(' ', 1)
        if booked is None or not lines[i + 1].startswith('  '):
            sys.exit('yonder_enforce.txt: a row with no DEBTS.md row or no value: ' + lines[i])
        found[run][(key, lines[i + 1][2:])] += 1
        i += 2
    return found


def free(theirs, ours, left):
    """Both sides without the rows excused whatever their value, and how many
    those were. Each is still to be in both."""
    keys = [key for key, value in left if value == '*']
    freed = [k for k in keys if all(k in [split(r)[0] for r in side] for side in (theirs, ours))]
    for k in freed:
        del left[(k, '*')]
    return [[r for r in side if split(r)[0] not in freed] for side in (theirs, ours)] + [len(freed)]


def main():
    host, wanted = sys.argv[1], sys.argv[2:]
    table, meta = modes()
    headers = []
    for mode, lines in table.items():
        for name, value in lines:
            headers += ['--header', '%s=%s: %s' % (mode, 'meta' if name == meta else name, value)]
    runs = [(p, m) for p in PAGES for m in PAGES[p]
            if not wanted or p in wanted or '%s/%s' % (p, m) in wanted]
    if not runs:
        sys.exit('no such page')
    allowed = named()
    count = collections.Counter()
    with concurrent.futures.ThreadPoolExecutor(4) as pool:
        done = pool.map(lambda r: visit(host, headers, *r), runs)
        for (page, mode), (code, ours, err) in zip(runs, done):
            name, theirs = '%s/%s' % (page, mode), captured(page, mode)
            whole, gone, left = len(theirs), absent(ours, theirs), allowed[name]
            theirs, ours, freed = free(theirs, ours, left)
            here = collections.Counter(match=sum((collections.Counter(theirs) & collections.Counter(ours)).values()),
                                       named=freed)
            if code != 0 or err:
                count['broken'] += 1
                print('FAILED %s: exit %d\n%s' % (name, code, err[-6000:]))
            for a, b in differences(theirs, ours):
                key, value = split(a or b)[0], split(b)[1] if b else '-'
                if a and b and PREFIX.sub(r'\1', split(a)[1]) == split(b)[1]:
                    here['prefix'] += 1
                elif '|'.join((a or b).split('|', 4)[:4]) in gone:
                    here['absent'] += 1
                elif left[(key, value)] > 0:
                    left[(key, value)] -= 1
                    here['named'] += 1
                else:
                    here['differ'] += 1
                    print('DIFFER %s\n  Chrome: %s\n  yonder: %s' % (name, a, b))
            for (key, value), n in left.items():
                if n > 0:
                    here['unseen'] += n
                    print('NOT SEEN %s\n  %s\n  %s' % (name, key, value))
            print('%s: %d captured, %d match' % (name, whole, here['match']))
            count += here
            count['captured'] += whole
    print('tt enforce: %d captured rows' % count['captured'])
    for word, what in (('match', 'match'), ('prefix', 'equal but for the prefix'), ('absent', 'absent member'),
                       ('named', 'excused by name'), ('differ', 'DIFFER'), ('unseen', 'named and NOT SEEN')):
        print('  %5d %s' % (count[word], what))
    sys.exit(1 if count['differ'] or count['unseen'] or count['broken'] else 0)


main()
