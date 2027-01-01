#!/usr/bin/env python3
"""What tools/mutants_parallel.py's --only baseline reads from a harness:
entry_suites() names, for each mutant, the suites its own entry names, so a
worker's baseline is those suites alone, and answers None for a mutant with
a part it cannot follow, whose worker then keeps every suite the harness
names. A baseline may run more than a mutant runs; it must never run less.

    python3 tools/test_mutants_parallel_baseline.py

entry_suites(), suites_in() and the patterns they use are taken out of the
runner's source by its syntax tree, so the runner itself never runs here, and
every harness is made up here and only parsed, never run.
"""
import ast
import pathlib
import re
import sys

SOURCE = pathlib.Path(__file__).resolve().parent / 'mutants_parallel.py'
WANTED = {'entry_suites', 'suites_in', 'SUITE', 'BARE'}


def load():
    tree = ast.parse(SOURCE.read_text())
    keep = [n for n in tree.body
            if (isinstance(n, ast.FunctionDef) and n.name in WANTED)
            or (isinstance(n, ast.Assign) and any(getattr(t, 'id', None) in WANTED for t in n.targets))]
    if len(keep) != len(WANTED):
        sys.exit('test_mutants_parallel_baseline: cannot find ' + ', '.join(sorted(WANTED)) +
                 ' in mutants_parallel.py')
    ns = {'ast': ast, 're': re}
    exec(compile(ast.Module(body=keep, type_ignores=[]), str(SOURCE), 'exec'), ns)
    return ns['entry_suites']


DOM = 'bash tools/test_dom_host.sh'
PART = 'bash tools/test_dom_host.sh --part events,focus'
WINDOW = 'bash tools/test_yonder_scripts_host.sh'
PAGE = 'bash tools/test_libpage_host.sh'

# A made-up harness: constants as the harnesses spell them, then one entry
# for each case. Upper-case words in the text a mutant breaks are C, never
# names to follow.
HARNESS = '''
FILE = 'userland/libdom/event.c'
DOM = 'tools/test_dom_host.sh'
PART = 'tools/test_dom_host.sh --part events,focus'
WINDOW = 'bash tools/test_yonder_scripts_host.sh'
PAGE = 'tools/test_libpage_host.sh'
BOTH = (PART, WINDOW)
EVERY = [BOTH, PAGE]
DEEPER = (EVERY,)
JOINED = 'bash tools/' + 'test_libpage_host.sh'
COMPUTED = ' '.join(['bash', 'tools/test_libpage_host.sh'])
FORMATTED = f'{DOM} --modern'
TWICE = DOM
TWICE = PAGE
LOOPED = DOM
for LOOPED in (PAGE,):
    pass
LOOP_A = LOOP_B
LOOP_B = LOOP_A
mutants = [
    ('direct', FILE, 'D_PROTO_TEXT', 'D_PROTO_NODE', ('bash tools/test_dom_host.sh',)),
    ('constant', FILE, 'OS64_HTML_TEXT', 'OS64_HTML_NODE', (DOM,)),
    ('constant-of-constants', FILE, 'a', 'b', BOTH),
    ('three-deep', FILE, 'a', 'b', DEEPER),
    ('joined-strings', FILE, 'a', 'b', (JOINED,)),
    ('no-suite', FILE, 'a', 'b'),
    ('computed', FILE, 'a', 'b', (COMPUTED,)),
    ('formatted', FILE, 'a', 'b', (FORMATTED,)),
    ('bound-twice', FILE, 'a', 'b', (TWICE,)),
    ('rebound-by-a-loop', FILE, 'a', 'b', (LOOPED,)),
    ('bound-nowhere', FILE, 'a', 'b', (NOWHERE,)),
    ('a-cycle', FILE, 'a', 'b', (LOOP_A,)),
    ('mixed', FILE, 'a', 'b', (DOM, COMPUTED)),
    ('mixed-nested', FILE, 'a', 'b', (BOTH, (PAGE, NOWHERE))),
    ('entered-twice', FILE, 'a', 'b', (DOM,)),
    ('entered-twice', FILE, 'a', 'b', (PAGE,)),
]
mutants += [
    ('added-later', FILE, 'a', 'b', EVERY),
]
'''

EXPECT = {
    'direct': {DOM},
    'constant': {DOM},
    'constant-of-constants': {PART, WINDOW},
    'three-deep': {PART, WINDOW, PAGE},
    'joined-strings': {PAGE},
    'no-suite': set(),
    'computed': None,
    'formatted': None,
    'bound-twice': None,
    'rebound-by-a-loop': None,
    'bound-nowhere': None,
    'a-cycle': None,
    'mixed': None,
    'mixed-nested': None,
    'entered-twice': {DOM, PAGE},
    'added-later': {PART, WINDOW, PAGE},
}

WHY = {
    'direct': 'a suite spelled in the entry is named',
    'constant': 'a constant the entry names is followed',
    'constant-of-constants': 'a constant whose value is constants is followed to their suites',
    'three-deep': 'names bound to names are followed to any depth',
    'joined-strings': 'a sum of strings is the string it always is',
    'no-suite': 'an entry naming no suite names none (its worker keeps the whole set)',
    'computed': 'a value a call computes cannot be followed',
    'formatted': 'a formatted string cannot be followed',
    'bound-twice': 'a name bound twice cannot be followed',
    'rebound-by-a-loop': 'a name a loop rebinds cannot be followed',
    'bound-nowhere': 'a name bound nowhere cannot be followed',
    'a-cycle': 'names bound to each other cannot be followed',
    'mixed': 'one part that cannot be followed makes the whole entry None',
    'mixed-nested': 'one such part however deep makes the whole entry None',
    'entered-twice': "a name entered twice keeps both entries' suites",
    'added-later': 'an entry added to the list later is read too',
}


def main():
    entry_suites = load()
    named = entry_suites(HARNESS, 'made-up_mutants.py')
    failed = 0
    for name, want in EXPECT.items():
        got = named.get(name, 'absent')
        ok = got == want
        print(('ok   ' if ok else 'FAIL ') + f'{name}: {WHY[name]}' + ('' if ok else f' (got {got}, want {want})'))
        failed += not ok
    extra = set(named) - set(EXPECT)
    if extra:
        print(f'FAIL entries read that the harness does not have: {sorted(extra)}')
        failed += 1
    print(f'mutants_parallel baseline: {len(EXPECT) + 1} checks, {failed} failures')
    return 1 if failed else 0


if __name__ == '__main__':
    sys.exit(main())
