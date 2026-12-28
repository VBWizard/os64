#!/usr/bin/env python3
"""tt_table.py <capture> [realm]: the Trusted Types capture (tt_cap.sh's
rows) condensed. Per mode: the createPolicy outcomes
that differ from mode none, then one line per sink: for a string, each
trusted kind (H, S, U) and a string with a default policy made (d), `ok`,
`T` (TypeError), `E` (EvalError) or `x` (another throw), `+` when the
default policy was called, `r` when the script it carried ran; and the
violation count. realm defaults to window."""
import re, sys, collections

rows = [l.rstrip('\n').split('|', 5) for l in open(sys.argv[1], encoding='utf-8') if l.count('|') >= 5]
want = sys.argv[2] if len(sys.argv) > 2 else 'window'
by = collections.defaultdict(list)
for r in rows:
    if r[1] == want:
        by[r[0]].append(r[2:])

def code(v):
    if v.startswith('ok'): return 'ok'
    if 'TypeError' in v: return 'T'
    if 'EvalError' in v: return 'E'
    return 'x'

base_api = {(n): v for s, n, k, v in by.get('none', []) if s == 'api'}
for mode, rs in by.items():
    ran = ''.join(v for s, n, k, v in rs if s == 'ran')
    ran = set(ran.split(','))
    api = [(n, v) for s, n, k, v in rs if s == 'api' and (n.startswith('createPolicy') or n.startswith('defaultPolicy'))]
    viol = [v for s, n, k, v in rs if s == 'violation' and n == 'count']
    print('== %s (%s) violations=%s' % (mode, want, viol[0] if viol else '?'))
    for n, v in api:
        if base_api.get(n) != v:
            print('   api %-34s %s' % (n, v[:150]))
    sinks = collections.OrderedDict()
    for s, n, k, v in rs:
        if s != 'sink': continue
        m = re.match(r'(plain|default) (string|TrustedHTML|TrustedScript|TrustedScriptURL)(?: ([pd]\d+))?( policy calls)?$', k)
        if not m: continue
        col = {'string': 's', 'TrustedHTML': 'H', 'TrustedScript': 'S', 'TrustedScriptURL': 'U'}[m.group(2)]
        if m.group(1) == 'default': col = 'd'
        cell = sinks.setdefault(n, collections.OrderedDict()).setdefault(col, '')
        if m.group(4):
            if 'default.' in v: sinks[n][col] = cell + '+'
        else:
            c = code(v)
            if m.group(3) and m.group(3) in ran: c += 'r'
            sinks[n][col] = c + cell
    for n, cols in sinks.items():
        print('   %-38s %s' % (n, ' '.join('%s:%-4s' % (c, cols.get(c, '-')) for c in 'sHSUd')))
