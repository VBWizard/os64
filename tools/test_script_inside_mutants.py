#!/usr/bin/env python3
"""One deliberate break at a time to a script run inside the verb that
connected it (docs/design/pending/SCRIPT_INSIDE.md), against the harness
that holds the rule: libdom's in tools/test_dom_script_inside.inc (the
--script-inside probe, both profiles), yonder's in
tools/test_yonder_scripts_host.c (frames off, then on). A mutant is CAUGHT
when that harness fails, and MISSED when it passes, which means a test is
missing and gets written. A build failure is neither.

The shape is test_yonder_loop_mutants.py's: each mutant is applied to the
worktree's copy of its file, the harness is run, and the file is put back
from the bytes read before the change, checked byte for byte, whatever
happens. Run it from a clean tree, through tools/mutants_parallel.py, and
only once a review round is clean; the per-mutant logs are in --logs.
"""
import argparse
import pathlib
import re
import subprocess
import sys

WINDOW = 'userland/libdom/window.c'
NODE = 'userland/libdom/node.c'
SCRIPTS = 'userland/apps/yonder/scripts.c'
DOM = 'tools/test_dom_host.sh --script-inside'
YONDER = 'tools/test_yonder_scripts_host.sh'

# (name, file, old, new, harness). Each breaks one rule the design states;
# none supplies a replacement expectation.
mutants = [
    # HTML's step 5: an empty script with no src is neither marked nor told.
    ('empty-is-marked', WINDOW,
     '    if (src) return false;\n    for (const os64_html_node_t *n = script->first_child;',
     '    (void)src;\n    return false;\n    for (const os64_html_node_t *n = script->first_child;', DOM),
    # The turn guard: with no turn open nothing runs, and the host hears so.
    ('no-turn-runs', WINDOW,
     '    if (!os64_js_turn_open(owner->runtime)) {',
     '    if (false) {', DOM),
    # The owner's realm, not the connecting one's.
    ('runs-in-the-connecting-realm', WINDOW,
     '        status = os64_js_realm_with_settings(owner->realm, NULL, OS64_JS_ABI_ID, inside_body,',
     '        os64_js_realm_t *connecting = os64_js_query_settings_realm(&owner->query, OS64_JS_SETTINGS_INCUMBENT);\n'
     '        status = os64_js_realm_with_settings(connecting != NULL ? connecting : owner->realm, NULL, OS64_JS_ABI_ID, inside_body,', DOM),
    # RUN is honoured for a classic script with no src alone.
    ('runs-what-is-not-classic', WINDOW,
     '        if (kind != OS64_DOM_SCRIPT_CLASSIC || src)\n',
     '        if (src && false)\n', DOM),
    # currentScript is the script while it runs, and what it was after.
    ('current-script-not-set', WINDOW,
     '    os64_dom_set_current_script(owner, script);\n\n    InsideRun call',
     '    (void)script;\n\n    InsideRun call', DOM),
    ('current-script-nulled', WINDOW,
     '    else\n        os64_dom_set_current_script(owner, previous);',
     '    else\n        os64_dom_set_current_script(owner, NULL);', DOM),
    # What it throws is reported as an inline script's.
    ('reported-as-a-handler', WINDOW,
     'd_report_named(owner, ctx, error, number, "inline script");',
     'd_report_named(owner, ctx, error, number, "event handler");', DOM),
    ('exception-not-reported', WINDOW,
     '            d_report_named(owner, ctx, error, number, "inline script");\n',
     '', DOM),
    # A sticky failure is left uncatchable, ends the verb's later scripts
    # and ends the verb.
    ('sticky-catchable', WINDOW,
     '            JS_SetUncatchableException(ctx, true);\n',
     '', DOM),
    ('sticky-goes-on-to-the-next', WINDOW,
     'script_prepare(owner, script) < 0) {\n            return -1;',
     'script_prepare(owner, script) < 0) {\n            continue;', DOM),
    ('sticky-verb-returns', NODE,
     '    return ran < 0 ? -1 : 0;',
     '    (void)ran;\n    return 0;', DOM),
    # yonder: the items open for scripts running inside are a stack.
    ('host-closes-out-of-order', SCRIPTS,
     '    if (at < 0 || s->items[at].node != script || s->items[at].mode != MODE_INSIDE) {',
     '    (void)script;\n    if (at < 0) {', YONDER),
    ('host-stack-not-popped', SCRIPTS,
     '    s->inside_top = it->inside_below;\n    if (it->written)',
     '    if (it->written)', YONDER),
    ('host-says-ran-for-a-failure', SCRIPTS,
     '    else if (ran->status == OS64_JS_EXCEPTION || sticky(ran->status))',
     '    else if (false)', YONDER),
    # No mutant stands on `fits ? MODE_INSIDE : MODE_INLINE`: a script too
    # long to run is refused either way and never runs, the mode decides only
    # in whose turn the refusal is reported, and no case holds a script past
    # SCRIPT_SOURCE_MAX (DEBTS.md, booked with SCRIPT_INSIDE.md).
    ('host-answers-taken', SCRIPTS,
     '        s->writing = true;\n    }\n    return OS64_DOM_SCRIPT_RUN;',
     '        s->writing = true;\n    }\n    return OS64_DOM_SCRIPT_TAKEN;', YONDER),
]


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--logs', type=pathlib.Path, default=pathlib.Path('/tmp/script-inside-mutants'))
    parser.add_argument('--only', help='run the mutants whose name contains this')
    args = parser.parse_args()
    root = pathlib.Path(__file__).resolve().parent.parent
    args.logs.mkdir(parents=True, exist_ok=True)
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
            continue
        log = args.logs / f'{name}.log'
        try:
            path.write_text(text.replace(old, new))
            with log.open('w') as out:
                try:
                    result = subprocess.run(['bash', '-c', harness], cwd=root, stdout=out, stderr=out, timeout=1800)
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
    print(f'\nscript-inside mutants: {len(caught)} caught, {len(missed)} missed, {len(unbuilt)} did not build')
    if missed:
        print('missed: ' + ', '.join(missed))
    if unbuilt:
        print('did not build: ' + ', '.join(unbuilt))
    sys.exit(1 if missed or unbuilt else 0)


if __name__ == '__main__':
    main()
