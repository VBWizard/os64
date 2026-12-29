#!/usr/bin/env python3
"""One deliberate break at a time to yonder's reading of a changed `style`
sheet (docs/design/pending/SHEET_RULES.md § 6): the door that asks libdom,
the pair the entry keeps, the parse shared by the pair or the text, the
copy of the joined text, `told` carried by the sheet, the imports of a
changed sheet, a NULL text left out, and sheets_stale at arrival and at a
frame's first gathering; to a sheet turned off and a link enabled (§ 8);
to a failed sheet's line on the record; and to sheets that arrive together
or are still out at a rebuild (LOAD_EVENTS.md § 3.2) — against the scripted
host's sheet_rules_cases, sheet_disabled_cases, sheet_failed_cases,
sheets_together_cases and sheets_handed_cases (tools/test_yonder_*.inc by
those names), frames off and on. A mutant is CAUGHT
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
     '(preload->failure_said || !preload_consumer_valid(preload))', '(!preload_consumer_valid(preload))'),
    ('changed-link-said-as-failed', YONDER,
     '(preload->failure_said || !preload_consumer_valid(preload))', '(preload->failure_said)'),
    ('older-request-said-as-failed', YONDER,
     '    if (!link_asked_again(p, link))\n        sheet_failed_note(p, url, why);', '    sheet_failed_note(p, url, why);'),
    ('older-requests-import-said-as-failed', YONDER,
     '    while (link->importer >= 0)\n        link = p->sheets[link->importer];\n', ''),
    ('changed-preload-said-as-failed', PRELOAD,
     'if (!entry->failure_said && preload_event_valid(entry)) {', 'if (!entry->failure_said) {'),
    ('changed-preloads-failure-is-lost', PRELOAD,
     ' : "no memory to fetch it");\n            entry->failure_said = true;\n        }\n',
     ' : "no memory to fetch it");\n        }\n        entry->failure_said = true;\n'),
    ('refused-file-said-as-a-sheet', YONDER,
     '        if (!way_file_refused(&job->hooks.metadata.origin, job->url))\n            sheet_failed_said(',
     '        if (true)\n            sheet_failed_said('),
    ('a-status-is-no-reason', SHEET, '        if (!answered)\n', '        if (false)\n'),
    ('a-preloads-reason-is-lost', PRELOAD,
     '        os64_strcopy(job->input_why, sizeof(job->input_why), response->why);\n', ''),
    ('a-preload-that-came-is-said', PRELOAD,
     '    if (!entry->fetched) {\n        entry->failure_said', '    if (true) {\n        entry->failure_said'),
    # A sheet turned off (§ 8; tools/test_yonder_sheet_disabled.inc).
    ('off-still-applies', YONDER,
     '        if (yonder_scripts_sheet_disabled(scripts, one->node)) {', '        if (false) {'),
    ('off-asks-the-root', YONDER,
     '        if (yonder_scripts_sheet_disabled(scripts, one->node)) {',
     '        if (yonder_scripts_sheet_disabled(page_host(&g.page), one->node)) {'),
    ('off-adoption-still-applies', YONDER, '            if (adopted[i].disabled) {', '            if (false) {'),
    ('off-adoption-turns-off-its-twin', YONDER,
     '                if (input_of[e] < 0)\n                    input_of[e] = INPUT_OFF;\n                continue;\n            }\n            if (input_of[e] < 0)',
     '                if (input_of[e] < 0)\n                    input_of[e] = INPUT_OFF;\n                continue;\n            }\n            if (input_of[e] == INPUT_NONE)'),
    ('off-is-not-recorded', YONDER, '        p->sheets_off = next.sheets_off;\n', ''),
    # A link disabled and enabled is asked for again.
    ('enabled-link-shares-its-old-parse', YONDER,
     '            if (source->node == sh->node && link_asked_again(p, source))\n                continue;\n', ''),
    ('enabled-link-is-not-told', YONDER,
     '    if (was >= 0 && link_asked_again(p, p->reuse_sheets->sheets[was]))\n        was = -1;\n', ''),
    ('arrival-misses-an-enabled-link', YONDER,
     '            if (link_asked_again(p, sh))\n                return true;\n', ''),
    ('enabled-link-is-asked-for-at-every-table', YONDER,
     '    sh->asked_at = os64_html_version(page_doc(p));\n', ''),
    ('older-request-is-told', YONDER,
     '    if (sh->node == NULL || sh->told || p->measuring || link_asked_again(p, sh))',
     '    if (sh->node == NULL || sh->told || p->measuring)'),
    ('stream-keeps-an-enabled-links-entry', YONDER,
     '    sheets_let_go_asked_again(p);\n    int32_t listed', '    int32_t listed'),
    ('arrival-does-not-wait-for-an-enabled-link', YONDER,
     '    sheets_let_go_asked_again(fresh);\n    sheets_start(fresh);', '    sheets_start(fresh);'),
    ('let-go-keeps-the-imports', YONDER,
     '(sh->importer >= 0 ? sheet_gone(p->sheets[sh->importer]) : link_asked_again(p, sh))',
     '(sh->importer >= 0 ? false : link_asked_again(p, sh))'),
    ('let-go-keeps-the-measurement', YONDER,
     '    // same number comes back when the link\'s lands.\n    measured_forget(page_doc(p));\n',
     '    // same number comes back when the link\'s lands.\n'),
    ('let-go-is-counted', YONDER, '        nsheets -= sheet_gone(p->sheets[e]);\n', '        nsheets -= 0;\n'),
    # Sheets that arrive together are laid out once a pass.
    ('a-sheet-is-laid-out-as-it-arrives', YONDER,
     '        g.sheets_owed = true;\n    } else if', '        g.sheets_owed = true;\n        sheets_settle();\n    } else if'),
    ('the-pass-lays-out-with-nothing-owed', YONDER,
     '    if (!g.page.sheets_changed)\n        return;\n    yonder_lt_why_t why_was = lt_why_begin(YONDER_LT_WHY_SHEET);',
     '    yonder_lt_why_t why_was = lt_why_begin(YONDER_LT_WHY_SHEET);'),
    ('a-refused-layout-is-tried-at-every-pass', YONDER,
     '    g.sheets_owed = false;\n    if (!g.page.sheets_changed)', '    if (!g.page.sheets_changed)'),
    ('a-fragment-does-not-settle', YONDER,
     '    // Where the target is once every sheet that has come is laid in.\n    sheets_settle();\n', ''),
    ('a-step-back-does-not-settle', YONDER,
     "    // Both entries' places are on the page with every sheet that has come.\n    sheets_settle();\n", ''),
    ('a-focus-does-not-settle', YONDER, '    if (shown && g.nasks > 0)\n        sheets_settle();\n', ''),
    ('a-reading-does-not-settle', YONDER,
     '    // The reading is of the page with the sheets that have come.\n    sheets_settle();\n', ''),
    ('the-record-does-not-wait-for-the-sheets', YONDER,
     'g.pictures_moved || g.sheets_owed || s_web.moved', 'g.pictures_moved || s_web.moved'),
    ('the-scroll-is-read-as-it-stands', YONDER,
     '!g.sheets_owed || !g.page.sheets_changed)\n        return;', '!g.sheets_owed || g.page.sheets_changed)\n        return;'),
    # A sheet still on its way when its page's table is replaced.
    ('a-sheet-out-is-asked-for-again', YONDER,
     '    if (old == NULL || p->measuring || g.pool == NULL)', '    if (old == NULL || p->measuring || g.pool != NULL)'),
    ('one-job-is-claimed-twice', YONDER, '        was->claimed_by = p->serial;\n', ''),
    ('a-claim-takes-another-links-job', YONDER,
     'was->node != sh->node || asked == NULL || !os64_streq(asked, url) ||', 'asked == NULL || !os64_streq(asked, url) ||'),
    ('a-claim-forgets-the-address', YONDER,
     'was->node != sh->node || asked == NULL || !os64_streq(asked, url) ||', 'was->node != sh->node || asked == NULL ||'),
    ('a-claim-forgets-the-policy', YONDER,
     '            !style_request_same(&was->request, &sh->request) || link_asked_again(p, was))',
     '            link_asked_again(p, was))'),
    ('an-older-request-is-claimed', YONDER,
     '            !style_request_same(&was->request, &sh->request) || link_asked_again(p, was))',
     '            !style_request_same(&was->request, &sh->request))'),
    ('a-claim-waits-anew', YONDER, '        sh->lapsed = was->lapsed;\n', ''),
    ('a-claim-is-not-counted', YONDER,
     '            p->sheets_waiting++;\n        return true;', '            (void)0;\n        return true;'),
    ('a-claimed-job-is-cancelled', YONDER, '        was->id = 0;\n        was->waiting = false;\n', ''),
    ('a-restage-takes-nothing-over', YONDER,
     '    sheets_take_over(p, &next);\n    sheets_leave(p);\n    SheetTable', '    sheets_leave(p);\n    SheetTable'),
    ('a-rebuild-takes-nothing-over', YONDER,
     '        sheets_take_over(p, &next);\n        sheets_leave(p);\n', '        sheets_leave(p);\n'),
    ('any-job-is-the-first-entrys', YONDER,
     'p->sheets[e]->waiting && p->sheets[e]->id == id', 'p->sheets[e]->waiting'),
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
