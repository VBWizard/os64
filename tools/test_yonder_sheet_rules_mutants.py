#!/usr/bin/env python3
"""One deliberate break at a time to yonder's reading of a changed `style`
sheet (docs/design/pending/SHEET_RULES.md § 6): the door that asks libdom,
the pair the entry keeps, the parse shared by the pair or the text, the
copy of the joined text, `told` carried by the sheet, the imports of a
changed sheet, a NULL text left out, and sheets_stale at arrival and at a
frame's first gathering; and to a failed sheet's line on the record —
against the scripted host's sheet_rules_cases and sheet_failed_cases
(tools/test_yonder_sheet_rules.inc, tools/test_yonder_sheet_failed.inc),
frames off and on. A mutant is CAUGHT
when they fail, MISSED when they pass, which means a test is missing and
gets written. A build failure is neither.

The shape is test_yonder_data_pictures_mutants.py's: each mutant is applied
to the worktree's copy of its file, the cases are run, and the file is put
back from the bytes read before the change, checked byte for byte, whatever
happens. Run it from a clean tree, and never beside another harness that
edits the same tree; the per-mutant logs are in --logs. mutants_parallel.py
reads the list below without running this file.
"""
import argparse
import pathlib
import re
import subprocess
import sys

YONDER = 'userland/apps/yonder/yonder.c'
SCRIPTS = 'userland/apps/yonder/scripts.c'
SHEET = 'userland/apps/yonder/sheet.c'
PRELOAD = 'userland/apps/yonder/style_preload.inc'
CASES = 'bash tools/test_yonder_scripts_host.sh'
TIMEOUT = 1800

# (name, file, old, new). Each breaks one rule the design states.
mutants = [
    # The door.
    ('the-door-is-never-asked', YONDER,
     '    bool changed = !one->linked && yonder_scripts_sheet_text(page_host(p), one->node, &rules);',
     '    bool changed = false && yonder_scripts_sheet_text(page_host(p), one->node, &rules);'),
    ('the-door-asks-the-root', YONDER,
     '    bool changed = !one->linked && yonder_scripts_sheet_text(page_host(p), one->node, &rules);',
     '    bool changed = !one->linked && yonder_scripts_sheet_text(page_host(&g.page), one->node, &rules);'),
    ('the-door-without-scripts-answers', SCRIPTS,
     '    return s != NULL && s->dom != NULL && os64_dom_sheet_text(s->dom, node, out);',
     '    return os64_dom_sheet_text(s->dom, node, out);'),
    # The parse shared: by the pair, then by the joined text.
    ('the-pair-drops-the-generation', YONDER,
     '                           : (old->rules_key == rules->key && old->rules_generation == rules->generation) ||',
     '                           : (old->rules_key == rules->key) ||'),
    ('the-pair-drops-the-key', YONDER,
     '                           : (old->rules_key == rules->key && old->rules_generation == rules->generation) ||',
     '                           : (old->rules_generation == rules->generation) ||'),
    ('no-text-fallback', YONDER,
     '                           : (old->rules_key == rules->key && old->rules_generation == rules->generation) ||\n'
     '                             (old->source->inline_text != NULL && old->source->inline_len == rules->length &&\n'
     '                              os64_memcmp(old->source->inline_text, rules->text, rules->length) == 0))) {',
     '                           : (old->rules_key == rules->key && old->rules_generation == rules->generation))) {'),
    # The copy is the joined text.
    ('the-copy-is-not-the-joined-text', YONDER,
     '    if (rules != NULL)\n        len = rules->length;\n    else\n',
     '    if (false)\n        len = rules->length;\n    else\n'),
    ('a-null-text-is-parsed', YONDER,
     '    if (rules != NULL && rules->text == NULL)\n        return;',
     '    if (false)\n        return;'),
    # `told`, carried by the sheet.
    ('told-by-text-alone', YONDER,
     '                                                   (old->rules_key != 0 ? old->rules_key == sh->rules_key\n'
     '                                                    : old->source == NULL ||',
     '                                                   (old->source == NULL ||'),
    ('told-always-carried', YONDER,
     '        sh->told = old->told && (one->linked ?',
     '        sh->told = old->told || (one->linked ?'),
    ('told-ignores-the-key', YONDER,
     '(old->rules_key != 0 ? old->rules_key == sh->rules_key',
     '(old->rules_key != 0 ? sh->rules_key != 0'),
    # A changed sheet's imports are the table's to fetch.
    ('rules-source-skips-imports', YONDER,
     '    if (n == 0 || sh->constructed)\n        return;',
     '    if (n == 0 || sh->constructed || sh->rules_key != 0)\n        return;'),
    # sheets_stale, and where it is asked.
    ('arrival-never-restages', YONDER,
     '    if (laid && (fresh->model_version != built || sheets_stale(fresh)))',
     '    if (laid && fresh->model_version != built)'),
    ('stale-ignores-the-pair', YONDER,
     '                ? sh->rules_key != rules.key || sh->rules_generation != rules.generation',
     '                ? sh->rules_key == 0'),
    ('stale-ignores-the-children', YONDER,
     '                : sh->rules_key != 0 || (sh->source != NULL && sh->source->inline_text != NULL &&\n'
     '                                         !sheet_inline_matches(sh->source, sh->node)))',
     '                : sh->rules_key != 0)'),
    ('frame-first-gather-never-restages', YONDER,
     '        bool stale = sheets_stale(c);',
     '        bool stale = false;'),
    # A failed sheet's line.
    ('failed-sheet-keeps-its-query', YONDER,
     "(shown == name || (shown[n] != '?' && shown[n] != '#'))",
     "(shown == name || shown[n] != '#')"),
    ('failed-sheet-owes-every-time', YONDER,
     '    if (diag == g.page.diag && yonder_diag_failed_lines(diag) != lines)\n        g.page.record_owed = true;',
     '    if (diag == g.page.diag && lines != UINT32_MAX)\n        g.page.record_owed = true;'),
    ('failed-sheet-owes-on-the-stage', YONDER,
     '    if (diag == g.page.diag && yonder_diag_failed_lines(diag) != lines)\n        g.page.record_owed = true;',
     '    if (diag == g.page.diag && yonder_diag_failed_lines(diag) != lines)\n        page_root(p)->record_owed = true;'),
    ('failed-preload-said-twice', YONDER,
     'if (!(job->input_present && !job->input_fetched) && ', 'if ('),
    ('refused-file-said-as-a-sheet', YONDER,
     ' && !way_file_refused(&job->hooks.metadata.origin, job->url))\n            sheet_failed_note(',
     ')\n            sheet_failed_note('),
    ('a-status-is-no-reason', SHEET, '        if (!answered)\n', '        if (false)\n'),
    ('a-preloads-reason-is-lost', PRELOAD,
     '        os64_strcopy(job->input_why, sizeof(job->input_why), response->why);\n', ''),
    ('a-preload-that-came-is-said', PRELOAD, '    if (!entry->fetched && !way_file_refused(', '    if (!way_file_refused('),
]


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--logs', type=pathlib.Path, default=pathlib.Path('/tmp/sheet-rules-mutants'))
    parser.add_argument('--only', help='run the mutants whose name contains this')
    args = parser.parse_args()
    root = pathlib.Path(__file__).resolve().parent.parent
    args.logs.mkdir(parents=True, exist_ok=True)
    caught, missed, unbuilt = [], [], []
    for name, rel, old, new in mutants:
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
                    result = subprocess.run(['bash', '-c', CASES], cwd=root, stdout=out, stderr=out,
                                            timeout=TIMEOUT)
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

    print(f'\nsheet rules mutants: {len(caught)} caught, {len(missed)} missed, {len(unbuilt)} did not build')
    if missed:
        print('missed: ' + ', '.join(missed))
    if unbuilt:
        print('did not build: ' + ', '.join(unbuilt))
    sys.exit(1 if missed or unbuilt else 0)


if __name__ == '__main__':
    main()
