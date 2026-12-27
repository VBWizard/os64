#!/usr/bin/env python3
"""test_yonder_tt_enforce.py <host> [--differences] [page[/mode]...]

Runs the enforcement pages of tools/tt_captures through <host>
(test_yonder_tt_enforce_host.c) and compares each report with Chrome 159's
capture. See tools/test_yonder_tt_enforce.sh, which builds the host."""
import ast, collections, concurrent.futures, os, subprocess, sys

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
}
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
    out = subprocess.run([host, '--captures', HERE, '--page', 'tt_hand_%s.html' % page, '--mode', mode] + headers,
                         capture_output=True, timeout=1500)
    rows = [l for l in out.stdout.decode('utf-8', 'replace').split('\n') if l and l != 'DONE']
    return out.returncode, rows, out.stderr.decode('utf-8', 'replace')


def differences(theirs, ours):
    """Both sides' unmatched rows as (Chrome's or '', ours or ''), a row
    paired with the first left on the other side that has its key."""
    left, right = collections.Counter(theirs), collections.Counter(ours)
    a = list((left - right).elements())
    b = list((right - left).elements())
    out = []
    for row in a:
        key = row.rsplit('|', 1)[0]
        mate = next((r for r in b if r.rsplit('|', 1)[0] == key), '')
        if mate:
            b.remove(mate)
        out.append((row, mate))
    return out + [('', r) for r in b]


def named():
    """yonder_enforce.txt: `# why`, then `page` with pairs of `-` and `+`."""
    found, page, last, why = collections.defaultdict(collections.Counter), None, None, ''
    with open(NAMED, encoding='utf-8') as f:
        lines = f.read().split('\n')
    pairs = []
    for line in lines:
        if line.startswith('#'):
            why = line
        elif line.startswith('@ '):
            page = line[2:]
        elif line.startswith('-'):
            pairs.append([page, line[1:], '', why])
            last = pairs[-1]
        elif line.startswith('+'):
            if last is not None and not last[2]:
                last[2] = line[1:]
            else:
                pairs.append([page, '', line[1:], why])
            last = None
        elif not line:
            last = None
    for page, theirs, ours, why in pairs:
        if not why:
            sys.exit('yonder_enforce.txt: a difference with no reason: ' + (theirs or ours))
        found[page][(theirs, ours)] += 1
    return found


def main():
    host, wanted = sys.argv[1], sys.argv[2:]
    show = '--differences' in wanted
    wanted = [w for w in wanted if w != '--differences']
    table, meta = modes()
    headers = []
    for mode, lines in table.items():
        for name, value in lines:
            headers += ['--header', '%s=%s: %s' % (mode, 'meta' if name == meta else name, value)]
    runs = [(p, m) for p in PAGES for m in PAGES[p]
            if not wanted or p in wanted or '%s/%s' % (p, m) in wanted]
    if not runs:
        sys.exit('no such page')
    allowed = named() if os.path.exists(NAMED) else collections.defaultdict(collections.Counter)
    failed = total = 0
    with concurrent.futures.ThreadPoolExecutor(4) as pool:
        done = pool.map(lambda r: visit(host, headers, *r), runs)
        for (page, mode), (code, ours, err) in zip(runs, done):
            name = '%s/%s' % (page, mode)
            theirs = captured(page, mode)
            diff = collections.Counter(differences(theirs, ours))
            total += len(theirs)
            if code != 0 or err:
                failed += 1
                print('FAILED %s: exit %d\n%s' % (name, code, err[-6000:]))
            if show:
                print('@ ' + name)
                for a, b in diff.elements():
                    print(('-%s\n' % a if a else '') + ('+%s\n' % b if b else ''))
                continue
            new, gone = diff - allowed[name], allowed[name] - diff
            for word, pairs in (('NEW', new), ('NOT SEEN', gone)):
                for a, b in pairs.elements():
                    failed += 1
                    print('%s %s\n  Chrome: %s\n  yonder: %s' % (word, name, a, b))
            print('%s: %d rows of Chrome\'s, %d named differences' % (name, len(theirs), sum(allowed[name].values())))
    print('tt enforce: %d rows, %d failed' % (total, failed))
    sys.exit(1 if failed else 0)


main()
