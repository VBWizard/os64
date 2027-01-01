#!/usr/bin/env python3
"""One deliberate break at a time to the page files and the badge
(docs/design/pending/YONDER_DIAGNOSTICS.md), against the scripted-page
harness, the workers' host for a worker's census lines, and the DOM host
for libdom's half of where a script failed: a
mutant is CAUGHT when its harness fails, MISSED when it passes,
which means a test is missing and gets written. A build failure is neither.

The shape is test_yonder_loop_mutants.py's: each mutant is applied to the
worktree's copy of its file, the harness is run, and the file is put back
from the bytes read before the change, checked byte for byte, whatever
happens. Run it through tools/mutants_parallel.py with `--with kernel`:
the scripted-page harness builds the kernel's plane blend, which the
runner's copies do not carry without it. The DOM host runs one probe
alone, the one that holds a mutant's case (`--report`, where libdom's half
of a script's failure is checked; `--name-only` and `--frames-door`,
where the census's rules within a window and across windows are), since
its whole suite outlasts a case's time; and before its first mutant a
worker runs every suite named here inside one case's time, which is why a
case has an hour: those suites in turn outlast twenty minutes. The
per-mutant logs are in --logs. A case past its time loses its shell, and
what the shell started is ended with the call, in the namespace the runner
gives each one; run directly, the harness leaves it running.
"""
import argparse
import pathlib
import re
import subprocess
import sys

parser = argparse.ArgumentParser()
parser.add_argument('--logs', type=pathlib.Path, default=pathlib.Path('/tmp/yonder-diag-mutants'))
parser.add_argument('--only', help='run the mutants whose name contains this')
args = parser.parse_args()
root = pathlib.Path(__file__).resolve().parent.parent
args.logs.mkdir(parents=True, exist_ok=True)

DIAG = 'userland/apps/yonder/diag.c'
DIAG_H = 'userland/apps/yonder/diag.h'
PICTURE = 'userland/apps/yonder/picture.c'
SCRIPTS = 'userland/apps/yonder/scripts.c'
WORKER = 'userland/apps/yonder/worker.c'
WORKERS = 'tools/test_yonder_workers_host.sh'
YONDER = 'userland/apps/yonder/yonder.c'
WINDOW = 'tools/test_yonder_scripts_host.sh'
REPORT = 'userland/libdom/report.c'
EVENT = 'userland/libdom/event.c'
DOM = 'tools/test_dom_host.sh --report'
MODULES = 'userland/apps/yonder/modules.c'
CASCADE = 'userland/libgarb/cascade.c'
GARB = 'tools/test_garb_host.sh'
CLASSIC = 'userland/libdom/classic.c'
PROXY = 'userland/libdom/window_proxy.inc'
LOCATION = 'userland/libdom/location_exotic.inc'
NAMES = 'tools/test_dom_host.sh --name-only'
FRAMES = 'tools/test_dom_host.sh --frames-door'

# (name, file, old, new, harness). Each breaks one rule the design states.
mutants = [
    # The brief's three.
    ('departure-rewrite-skipped', YONDER,
     '    diag_observe(p, "when the page was left");\n    diag_net(p->diag, true);\n    diag_write(p->diag);',
     '    diag_observe(p, "when the page was left");\n    diag_net(p->diag, true);', WINDOW),
    ('miss-counted-twice', SCRIPTS,
     '    yonder_diag_missing(s->options.diag, "global", name, 1);',
     '    yonder_diag_missing(s->options.diag, "global", name, 2);', WINDOW),
    ('tokens-leak-into-a-plain-line', DIAG,
     '        put_text(&o, d->facts.lines[i].b);',
     '        puts_(&o, d->facts.lines[i].b);', WINDOW),
    ('tokens-leak-into-record-data', DIAG,
     '        puts_(&o, ": ");\n        put_text(&o, l->b);',
     '        puts_(&o, ": ");\n        puts_(&o, l->b);', WINDOW),
    ('the-verdict-names-an-empty-token', DIAG,
     '        if (d->missing.n != 0 && d->failed.n != 0)',
     '        if (true)', WINDOW),
    # And the rules around them.
    ('a-look-counts-again', YONDER,
     '            yonder_diag_missing_seen(d, "element", kNothing[k], nothing[k]);',
     '            yonder_diag_missing(d, "element", kNothing[k], nothing[k]);', WINDOW),
    ('arrival-write-skipped', YONDER,
     '    diag_observe(p, "when the page arrived");\n    diag_write(p->diag);',
     '    diag_observe(p, "when the page arrived");', WINDOW),
    ('a-failure-is-not-recorded', YONDER,
     '    yonder_diag_failed(diag, key, placed);',
     '    (void)placed;', WINDOW),
    # Where a script failed (YONDER_DIAGNOSTICS.md, a FAILED line's place).
    ('a-frame-names-eval', REPORT,
     "        bool anonymous = length >= 2 && text[0] == '<' && text[length - 1] == '>';",
     '        bool anonymous = false;', DOM),
    ('a-frame-file-keeps-its-function', REPORT, '            if (last != end)\n                for (',
     '            if (false)\n                for (', DOM),
    ('a-listener-error-has-no-stack', EVENT,
     '    out->diagnostic_truncated |= d_error_stack(ctx, error, out->stack_trace, sizeof(out->stack_trace));',
     '', DOM),
    ('a-rejection-has-no-stack', REPORT,
     '        failure.diagnostic_truncated |= d_error_stack(ctx, reason, failure.stack_trace, sizeof(failure.stack_trace));',
     '', WINDOW),
    ('a-told-rejection-loses-its-stack', REPORT, 'failure.message, failure.stack_trace);',
     'failure.message, "");', WINDOW),
    ('the-page-is-not-inline', REPORT, '    *page = its != NULL && script_of_page(its, script);', '    *page = its != NULL && false;', WINDOW),
    ('the-own-script-is-named', SCRIPTS,
     '    if (address != NULL && own != NULL && os64_streq(address, own)) {',
     '    if (address != NULL && own != NULL && false) {', WINDOW),
    ('another-script-is-unnamed', SCRIPTS, '    } else if (address != NULL) {', '    } else if (false) {', WINDOW),
    ('the-outcome-place-is-dropped', YONDER,
     '    yonder_scripts_failure(realm, address, failure, out->stack_trace, placed, sizeof(placed));',
     '    yonder_scripts_failure(realm, address, failure, "", placed, sizeof(placed));', WINDOW),
    ('a-told-place-is-dropped', SCRIPTS,
     '    yonder_scripts_failure(s, s->task_address, message, stack, failure, sizeof(failure));',
     '    yonder_scripts_failure(s, s->task_address, message, stack + os64_strlen(stack), failure, sizeof(failure));',
     WINDOW),
    ('json-text-is-a-place', REPORT,
     "            if (!(last == end && frame->file_length >= 2 && frame->file[0] == '<' &&",
     "            if (true || !(last == end && frame->file_length >= 2 && frame->file[0] == '<' &&", WINDOW),
    ('eval-code-is-no-place', REPORT,
     "            if (!(last == end && frame->file_length >= 2 && frame->file[0] == '<' &&",
     "            if (!(frame->file_length >= 2 && frame->file[0] == '<' &&", DOM),
    ('a-cut-line-is-a-frame', REPORT, "        if (*end != '\\n') break;",
     "        if (*end != '\\n' && !(end > start && end[-1] >= '0' && end[-1] <= '9')) break;", DOM),
    ('a-module-is-not-its-own', SCRIPTS,
     '    if (address == NULL && !page && own != NULL && os64_strlen(own) == frame->file_length &&',
     '    if (false && address == NULL && !page && own != NULL && os64_strlen(own) == frame->file_length &&', WINDOW),
    ('a-module-compile-is-unplaced', MODULES,
     '    yonder_scripts_failure(NULL, m->mods[i].name, why, stack, placed, sizeof(placed));',
     '    yonder_scripts_failure(NULL, m->mods[i].name, why, stack + os64_strlen(stack), placed, sizeof(placed));',
     WINDOW),
    ('a-lost-load-writes-nothing', YONDER,
     'static void stream_failed(const char *line)\n{\n    yonder_diag_failed(g.stream.diag, "page", line);',
     'static void stream_failed(const char *line)\n{\n    (void)line;', WINDOW),
    ('the-badge-stays-blank', YONDER,
     '    g.badge_missing = missing;\n    g.badge_failed = failed;',
     '    g.badge_missing = missing;\n    g.badge_failed = failed;\n    return;', WINDOW),
    ('the-hook-is-not-installed', SCRIPTS,
     '        os64_dom_set_global_miss(s->dom, global_missed, s);\n',
     '        (void)global_missed;\n', WINDOW),
    ('module-not-recorded', YONDER,
     '        yonder_diag_missing(g.stream.diag, "script", "module", 1);',
     '        (void)0;', WINDOW),
    ('cascade-not-looked-at', YONDER,
     '    if (p->cascade != NULL)\n        diag_cascade(d, p->cascade);',
     '    (void)diag_cascade;', WINDOW),
    ('a-dropped-value-is-not-counted', CASCADE,
     '        else if (only_words(d->value, d->nvalue))',
     '        else if (only_words(d->value, d->nvalue) && false)', GARB),
    ('an-approximation-is-not-counted', CASCADE,
     '            skipped_value(c, prop, os64_strlen(prop), &one, 1);',
     '            (void)one;\n            (void)prop;', WINDOW),
    # Batch 1.
    ('an-error-page-is-clean', YONDER,
     '            if (g.stream.head.status >= 400) {',
     '            if (g.stream.head.status >= 4000) {', WINDOW),
    ('an-undecoded-format-is-not-missing', YONDER,
     '        yonder_diag_missing(diag, "image", product->format, 1);',
     '        (void)product;', WINDOW),
    ('svg-is-not-sniffed', DIAG,
     '            if (tag_word(bytes, len, name, "svg"))',
     '            if (tag_word(bytes, len, name, "svh"))', WINDOW),
    ('the-whole-address-is-not-used', SCRIPTS,
     '    if (address != NULL)\n        os64_snprintf(out, cap, "script %s", address);\n    else if (frame_url',
     '    if (false)\n        os64_snprintf(out, cap, "script %s", address);\n    else if (frame_url', WINDOW),
    ('an-ie-hack-is-counted', CASCADE,
     '            if ((unsigned char)v[i].text[k] < 0x20)\n                return;',
     '            if ((unsigned char)v[i].text[k] < 0x01)\n                return;', GARB),
    ('sequence-restarts', DIAG,
     '    return high < UINT32_MAX ? high + 1 : high;',
     '    return 1;', WINDOW),
    ('a-line-breaker-is-written-raw', DIAG,
     '        } else if (c < 0x20 || c == 0x7F) {',
     '        } else if (c == 0x7F) {', WINDOW),
    ('the-missing-parent-is-not-said', YONDER,
     '        why = os64_mkdir(dir) == 0 ? NULL : "cannot be made (does its parent exist?)";',
     '        why = ((void)os64_mkdir(dir), NULL);', WINDOW),
    # The pictures that were not shown.
    ('a-failed-picture-is-only-counted', YONDER,
     '        yonder_diag_failed(diag, asked != NULL ? "picture" : "picture-fetch", line);', '        (void)line;', WINDOW),
    # What came in a picture's place.
    ('what-came-is-left-off', YONDER, '*then = seen[0] != \'\\0\' ? ": " : "";', '*then = (seen = "");', WINDOW),
    ('a-web-page-is-a-malformed-svg', PICTURE,
     '            if ((st == SVG_MALFORMED || st == SVG_UNSUPPORTED || st == SVG_LIMIT) && !svg_type(type) &&',
     '            if (false && !svg_type(type) &&', WINDOW),
    ('a-web-page-too-long-for-an-svg-is-one', PICTURE,
     'st == SVG_UNSUPPORTED || st == SVG_LIMIT) &&', 'st == SVG_UNSUPPORTED) &&', WINDOW),
    ('a-typed-svg-is-no-picture', PICTURE, 'st == SVG_LIMIT) && !svg_type(type) &&', 'st == SVG_LIMIT) &&',
     WINDOW),
    ('a-web-page-is-a-format-yonder-lacks', PICTURE,
     '    if (os64_strcmp(name, "html") == 0 || os64_strcmp(name, "markup") == 0)', '    if (false)', WINDOW),
    ('unknown-bytes-are-not-a-picture', PICTURE,
     '    if (os64_strcmp(name, "html") == 0 || os64_strcmp(name, "markup") == 0)', '    if (os64_strcmp(name, "svg") != 0)',
     WINDOW),
    ('a-failed-pictures-long-name-loses-its-reason', YONDER,
     'const size_t room = picture_name_room(os64_strlen(why) + 2);', 'const size_t room = picture_name_room(0);', WINDOW),
    ('a-prefix-is-the-name', DIAG, "    if (colon < len && bytes[colon] == ':')\n        at = colon + 1;",
     '    (void)colon;', WINDOW),
    ('the-other-order-of-utf-16', DIAG, 'bytes[little ? i : i + 1], high = bytes[little ? i + 1 : i];',
     'bytes[i], high = bytes[i + 1];', WINDOW),
    ('a-letter-past-a-byte-is-its-low-one', DIAG, 'high == 0 ? low : 0xFF;', 'high == 0 ? low : low;', WINDOW),
    ('a-comment-is-looked-through-whole', DIAG, '    if (len > MARKUP_LOOK)\n        len = MARKUP_LOOK;\n', '', WINDOW),
    ('every-brand-of-a-long-box-is-read', DIAG, '    if (end > FTYP_LOOK)\n        end = FTYP_LOOK;\n', '', WINDOW),
    ('an-svg-by-its-element-is-no-picture', PICTURE,
     '                os64_strcmp(name, "svg") != 0)\n', '                true)\n', WINDOW),
    ('a-type-is-never-cut', PICTURE, '"..." : "", (unsigned long)len,', '"" : "", (unsigned long)len,', WINDOW),
    ('a-types-control-byte-is-written', PICTURE, "type[n] == 0x7F ? '?' : type[n];", "type[n] == 0x7F ? type[n] : type[n];",
     WINDOW),
    ('a-malformed-body-is-not-described', PICTURE,
     'status == OS64_IMAGE_UNKNOWN_FORMAT || status == OS64_IMAGE_MALFORMED ||', 'status == OS64_IMAGE_UNKNOWN_FORMAT ||',
     WINDOW),
    ('a-shared-major-brand-ends-the-look-for-avif', DIAG,
     '            heif = heif || begins(bytes, end, at, kHeif[k]);',
     '            if (begins(bytes, end, at, kHeif[k]))\n                return "heif";', WINDOW),
    ('a-version-is-a-brand', DIAG, 'at += at == 8 ? 8 : 4)', 'at += 4)', WINDOW),
    ('a-brand-past-its-box-counts', DIAG, '    size_t end = box < len ? box : len;', '    size_t end = box > len ? len : len;',
     WINDOW),
    ('a-comments-tag-is-the-first', DIAG, '        if (begins(bytes, len, at, "<!--")) {', '        if (false) {', WINDOW),
    ('a-doctype-names-nothing', DIAG, '                for (name += 8; name < len', '                for (name += 0; name < len',
     WINDOW),
    ('a-longer-tags-name-is-the-word', DIAG,
     "    return at >= len || bytes[at] <= ' ' || bytes[at] == '>' || bytes[at] == '/' || bytes[at] == '[';",
     '    return true;', WINDOW),
    ('an-undecoded-picture-is-not-named', YONDER,
     '        yonder_diag_fact(diag, key, why);',
     '        (void)key;', WINDOW),
    ('the-last-picture-writes-nothing', YONDER,
     '        if (waiting > 0 && p->waiting == 0 && (p != &g.page || s_web.waiting == 0))\n            diag_pictures_in(p);',
     '        if (waiting > 0 && p->waiting == 0 && (p != &g.page || s_web.waiting == 0))\n            (void)diag_pictures_in;', WINDOW),
    ('a-picture-past-the-memory-kept-is-unnamed', YONDER,
     '        picture_fact(p, pic, "past the memory kept for the page\'s pictures");',
     '        (void)0;', WINDOW),
    ('a-picture-never-asked-for-is-unnamed', YONDER,
     '            picture_failed(p, pic->url, NULL, why);\n            refused = true;',
     '            (void)why;\n            refused = true;', WINDOW),
    ('a-refused-last-picture-writes-nothing', YONDER,
     '    if (refused && p->waiting == 0)\n        diag_pictures_in(p);',
     '    (void)refused;', WINDOW),
    ('the-rewrite-leaves-the-badge', YONDER,
     '    // What the observation found since arrival is the badge\'s too.\n    if (p == &g.page)\n        badge_follow();',
     '', WINDOW),
    ('workerless-pictures-are-never-fed', YONDER,
     '            p->pics[p->bg_of[i]].cover_whole = true;\n    }\n    pictures_feed(p);',
     '            p->pics[p->bg_of[i]].cover_whole = true;\n    }\n    if (g.pool != NULL)\n        pictures_feed(p);', WINDOW),
    ('stopped-workers-leave-pictures-unnamed', YONDER,
     '        picture_failed(p, p->pics[i].url, NULL, "the workers stopped");',
     '        (void)0;', WINDOW),
    ('stopped-workers-leave-the-queue-unnamed', YONDER,
     '    p->in_flight = 0;\n    pictures_feed(p);\n    if (any)',
     '    p->in_flight = 0;\n    if (any)', WINDOW),
    ('a-picture-refused-before-the-table-is-unnamed', YONDER,
     '        if (k < 0 && !unread)\n            fresh |= picture_unasked(p, img->src.url, written_attr(img->node, "src"), img->src.refused);',
     '        (void)unread;', WINDOW),
    ('an-unfetched-scheme-is-not-counted', YONDER,
     '        yonder_diag_missing(diag, "picture-scheme", scheme, 1);',
     '            (void)scheme;', WINDOW),
    ('pictures-still-coming-are-not-counted', YONDER,
     '        coming += p->pics[i].state == PIC_WAITING || p->pics[i].state == PIC_QUEUED;',
     '        coming += 0;', WINDOW),
    ('a-standing-failure-counts-each-look', DIAG,
     '    if (l != NULL && l->count == 0)\n        l->count = 1;',
     '    if (l != NULL)\n        l->count++;', WINDOW),
    ('a-refusal-met-again-counts-again', YONDER,
     '        if (p->unasked_seen[i] == h)\n            return false;',
     '        if (p->unasked_seen[i] == h + 1)\n            return false;', WINDOW),
    ('a-css-picture-refused-is-unnamed', YONDER,
     '            fresh |= picture_unasked(p, NULL, url, OS64_PAGE_REASON_OK);',
     '            (void)0;', WINDOW),
    ('a-late-refusal-writes-nothing', YONDER,
     '    pictures_feed(p);\n    // A refusal met with nothing out to write the record when it comes in\n    // is written now, as one met with the pictures in would be.\n    if (fresh && p->waiting == 0)\n        diag_pictures_in(p);',
     '    pictures_feed(p);\n    (void)fresh;', WINDOW),
    ('a-moving-last-picture-writes-before-its-layout', YONDER,
     '    if (p->waiting > 0 ||\n        (p == &g.page && (g.pictures_moved || g.sheets_owed || s_web.moved || s_web.waiting > 0))) {\n        p->record_owed = true;\n        return;\n    }',
     '', WINDOW),
    ('an-owed-record-is-never-written', YONDER,
     '    if (g.page.record_owed && !g.pictures_moved && !s_web.moved)\n        diag_pictures_in(&g.page);',
     '    (void)0;', WINDOW),
    ('a-one-letter-scheme-is-no-scheme', YONDER,
     '    bool named = os64_url_scheme_of(addr, scheme, sizeof(scheme));',
     '    bool named = os64_url_scheme_of(addr, scheme, sizeof(scheme)) && scheme[1] != 0;', WINDOW),
    ('every-picture-writes', YONDER,
     '        if (waiting > 0 && p->waiting == 0 && (p != &g.page || s_web.waiting == 0))',
     '        if ((void)waiting, p->waiting == 0 && (p != &g.page || s_web.waiting == 0))', WINDOW),
    # #280 round 4: a line that met no room is counted once.
    ('lost-lines-recount', DIAG,
     '    if (list_find(&t->by_gone, t->gone, t->ngone, a, b, both) >= 0)\n        return;\n',
     '    (void)both;\n', WINDOW),
    # P2a's cold read: a line is found by its key, never by walking the record.
    ('lookup-walks', DIAG,
     '    if (slot != NULL)\n        return *slot != 0 ? (int64_t)*slot - 1 : -1;\n',
     '    (void)slot;\n', WINDOW),
    ('forget-keeps-the-lost', DIAG,
     '    for (int k = 0; k < 2; k++) {',
     '    for (int k = 0; k < 1; k++) {', WINDOW),
    ('found-stays-lost', DIAG,
     '    table_found(t, a, b, both);\n',
     '    (void)table_found;\n', WINDOW),
    # #280 round 5: past what it can tell apart, it says there are more.
    ('more-is-unsaid', DIAG,
     '                  t->more ? ", and more not counted" : "");',
     '                  "");', WINDOW),
    ('more-recounts', DIAG,
     '        t->more = true;\n        return;',
     '        t->more = true;\n        if (t->ngone > 0)\n            t->ngone++;\n        return;', WINDOW),
    ('memory-short-is-unsaid', DIAG,
     '    if (d->short_of_memory)\n        puts_(&o, "some lines',
     '    if (false)\n        puts_(&o, "some lines', WINDOW),
    # #280 round 6: a value with no memory to keep says so.
    ('a-short-value-reads-empty', DIAG,
     '    l->count = v == NULL;',
     '    (void)0;', WINDOW),
    ('a-short-value-is-unsaid', DIAG,
     '        if (d->facts.lines[i].count != 0)',
     '        if (false)', WINDOW),
    # #326 round 7: a placeholder that is not whole is no claim.
    ('claim-placeholder-without-memory-taken', DIAG,
     '    bool whole = text != NULL;\n    if (whole) {',
     '    bool whole = true;\n    if (text != NULL) {', WINDOW),
    ('claim-placeholder-write-failure-taken', DIAG,
     '        whole = write_all((int32_t)h, text, m.at);',
     '        (void)write_all((int32_t)h, text, m.at);', WINDOW),
    ('claim-placeholder-close-failure-taken', DIAG,
     '    whole = os64_close((int32_t)h) == 0 && whole;',
     '    (void)os64_close((int32_t)h);', WINDOW),
    ('claim-placeholder-left-behind', DIAG,
     '    if (!whole)\n        (void)os64_unlink(path);',
     '', WINDOW),
    # A data: address is shortened as a line is kept (diag.h), in a line's
    # fields and a fact's value, at a word's start, and a lookup by the
    # whole key finds it.
    ('data-kept-whole', DIAG, '        if (run <= DATA_RUN_MAX)\n            return s;',
     '        if (run <= DATA_RUN_MAX || true)\n            return s;', WINDOW),
    ('data-inside-a-word', DIAG, "        if (!word || at[1] != 'a'", "        if ((void)word, at[1] != 'a'", WINDOW),
    ('data-value-whole', DIAG, '    value = shown(value, &made_value);\n', '    made_value = NULL;\n', WINDOW),
    ('data-lookup-whole', DIAG, '    char *made;\n    key = shown(key, &made);',
     '    char *made = NULL;', WINDOW),
    # A failure on the console, and a stack overflow's callers (2026-10-31).
    ('an-overflow-names-no-callers', SCRIPTS, '    if (!overflow_words(message))\n        return;\n',
     '    if (true || !overflow_words(message))\n        return;\n', WINDOW),
    ('an-overflow-in-v8s-words-names-no-callers', SCRIPTS, '{"stack overflow", "Maximum call stack size exceeded"}',
     '{"stack overflow", "stack overflow"}', WINDOW),
    ('an-overflow-in-quickjss-words-names-no-callers', SCRIPTS, '{"stack overflow", "Maximum call stack size exceeded"}',
     '{"Maximum call stack size exceeded", "Maximum call stack size exceeded"}', WINDOW),
    ('the-console-hears-it-every-time', DIAG,
     '    if (l == NULL || l->count != 0)\n        return;\n    // The whole line, its newline included',
     '    if (l == NULL)\n        return;\n    // The whole line, its newline included', WINDOW),
    ('the-console-hears-nothing', DIAG,
     '    said_on_console(l, what, message);\n    if (l != NULL)\n        l->count = saturating(l->count, 1);',
     '    if (l != NULL)\n        l->count = saturating(l->count, 1);', WINDOW),
    ('a-long-address-is-not-cut', DIAG, '        if ((size_t)(core_end - at) <= CONSOLE_ADDRESS_MAX) {',
     '        if (core_end >= at) {', WINDOW),
    ('a-trailing-comma-is-the-address', DIAG, "        while (end > at && (end[-1] == ',' || end[-1] == ';'))\n            end--;\n", '', WINDOW),
    ('the-console-is-not-escaped', DIAG, "        if (c < 0x20 || c >= 0x7f || c == '\\\\') {", '        if (false) {', WINDOW),
    ('a-caller-keeps-the-engines-name', SCRIPTS, '            break;\n        frame_file(s, own, &frame, &file, &file_length);',
     '            break;\n        file = frame.file;\n        file_length = frame.file_length;', WINDOW),
    ('a-query-slash-names-the-file', DIAG, '            const char *last = last_end;', '            const char *last = core_end;', WINDOW),
    ('the-line-outgrows-the-complaint', DIAG, '    console_short(message, m, CONSOLE_LINE_MAX - used);', '    console_short(message, m, sizeof(m) + 0 * used);', WINDOW),
    # What a page lists (yonder_diag_listed): each object counted, in the
    # order first listed; a full table and a name too long are `others`.
    ('a-listing-again-is-not-counted', DIAG,
     '            l->objects[i].count = saturating(l->objects[i].count, 1);', '            (void)0;', WINDOW),
    ('others-are-not-counted', DIAG, '        l->others = saturating(l->others, 1);', '        (void)0;', WINDOW),
    ('a-name-too-long-is-kept', DIAG,
     '    if (l->n == YONDER_DIAG_LISTED_MAX || len >= YONDER_DIAG_LISTED_NAME) {',
     '    if (l->n == YONDER_DIAG_LISTED_MAX) {', WINDOW),
    ('a-full-table-takes-one-more', DIAG,
     '    if (l->n == YONDER_DIAG_LISTED_MAX || len >= YONDER_DIAG_LISTED_NAME) {',
     '    if (len >= YONDER_DIAG_LISTED_NAME) {', WINDOW),
    ('the-listed-line-is-not-written', DIAG,
     '    if (d->listed.n != 0 || d->listed.others != 0) {', '    if (false) {', WINDOW),
    ('others-alone-write-no-line', DIAG,
     '    if (d->listed.n != 0 || d->listed.others != 0) {', '    if (d->listed.n != 0) {', WINDOW),
    ('others-are-not-told', DIAG, '        if (d->listed.others != 0) {', '        if (false) {', WINDOW),
    ('a-constructor-is-listed-as-its-prototype', SCRIPTS,
     '"%s%s", interface, statics ? "::" : "")', '"%s%s", interface, statics ? "" : "")', WINDOW),
    ('listings-reach-no-record', SCRIPTS,
     '        os64_dom_set_member_listed(s->dom, member_listed, s);\n',
     '        (void)member_listed;\n', WINDOW),
    # libdom's half: the window is heard as Window, a watched object as the
    # table names it, a constructor apart from its prototype.
    ('libdom-lists-every-object-as-the-window', CLASSIC,
     '            if (entry == NULL) return;\n            name = entry->name;',
     '            if (entry == NULL) return;', WINDOW),
    ('libdom-lists-a-constructor-as-its-prototype', CLASSIC,
     '            statics = entry->statics;', '            statics = false;', WINDOW),
    # What a page asks is a kind of its own (asked-global, asked-member),
    # never a read's line, a constructor's apart from its prototype's.
    ('a-global-question-is-written-as-a-read', SCRIPTS,
     '    yonder_diag_missing(s->options.diag, "asked-global", name, 1);',
     '    yonder_diag_missing(s->options.diag, "global", name, 1);', WINDOW),
    ('a-member-question-is-written-as-a-read', SCRIPTS,
     '        yonder_diag_missing(s->options.diag, "asked-member", line, 1);',
     '        yonder_diag_missing(s->options.diag, "member", line, 1);', WINDOW),
    ('a-constructors-question-is-its-prototypes', SCRIPTS,
     '"%s%s%s", interface, statics ? "::" : ".", name);\n    if (n > 0 && (size_t)n < sizeof(line))\n'
     '        yonder_diag_missing(s->options.diag, "asked-member", line, 1);',
     '"%s%s%s", interface, statics ? "." : ".", name);\n    if (n > 0 && (size_t)n < sizeof(line))\n'
     '        yonder_diag_missing(s->options.diag, "asked-member", line, 1);', WINDOW),
    ('the-ask-hooks-are-not-installed', SCRIPTS,
     '        os64_dom_set_global_asked(s->dom, global_asked, s);\n'
     '        os64_dom_set_member_asked(s->dom, member_asked, s);\n',
     '        (void)global_asked;\n        (void)member_asked;\n', WINDOW),
    # libdom's half: a question goes to the ask hooks, never the miss hooks.
    ('libdom-tells-a-global-question-on-the-miss-hook', CLASSIC,
     '        dom->global_asked(dom->global_asked_opaque, name);',
     '        dom->global_miss(dom->global_miss_opaque, name);', WINDOW),
    ('libdom-tells-a-member-question-on-the-miss-hook', CLASSIC,
     '        dom->member_asked(dom->member_asked_opaque, entry->name, name, entry->statics);',
     '        dom->member_miss(dom->member_miss_opaque, entry->name, name, entry->statics);', WINDOW),
    # What a page asks or reads of a member the language asks of every
    # resolved value is no line.
    ('a-left-out-member-is-a-line', DIAG_H,
     '    return n <= 64 && !(upper && lower_seen && underscore) && !then;',
     '    return n <= 64 && !(upper && lower_seen && underscore) && (then || true);', WINDOW),
    # A worker's census: its lines carry its realm in their kind, and its
    # member lines pass the window's filter.
    ('a-workers-global-line-is-the-windows-kind', WORKER,
     '    serving_miss(opaque, "worker-global", name);', '    serving_miss(opaque, "global", name);', WORKERS),
    ('a-workers-member-line-is-the-windows-kind', WORKER,
     '        serving_miss(opaque, "worker-member", line);', '        serving_miss(opaque, "member", line);', WORKERS),
    ('a-workers-member-line-is-unfiltered', WORKER,
     '    if (!yonder_diag_member_counted(name))\n        return;\n    char line[WORKER_MISS_NAME];',
     '    char line[WORKER_MISS_NAME];', WORKERS),
    # An instance of a platform interface is heard as its interface, save
    # the families whose missing names are a page's data or another
    # engine's gap, each a rule of its own.
    ('an-instance-is-heard-as-nothing', CLASSIC,
     'JS_SetMemberInstancesHeard(proto.value, census_instances_heard(ctx, proto.value, &roots));',
     'JS_SetMemberInstancesHeard(proto.value, false && census_instances_heard(ctx, proto.value, &roots));', WINDOW),
    ('the-languages-instances-are-heard', CLASSIC,
     '    if (JS_IsLanguagePrototype(ctx, prototype)) return false;\n', '', NAMES),
    ('a-node-or-an-event-is-heard', CLASSIC,
     'roots->node_or_event, CENSUS_COUNT(roots->node_or_event))) return false;',
     'roots->node_or_event, CENSUS_COUNT(roots->node_or_event))) (void)0;', NAMES),
    ('a-style-declaration-is-heard', CLASSIC,
     'roots->style, CENSUS_COUNT(roots->style))) return false;',
     'roots->style, CENSUS_COUNT(roots->style))) (void)0;', WINDOW),
    ('named-properties-are-heard', CLASSIC,
     'roots->named, CENSUS_COUNT(roots->named))) return false;',
     'roots->named, CENSUS_COUNT(roots->named))) (void)0;', NAMES),
    # A window's census holds only what its own realm made, and hears a
    # question or a listing only for an asker of its origin.
    ('a-table-holds-another-realms-object', CLASSIC,
     '    if (JS_GetObjectRealm(ctx, object) != ctx) return true;\n', '    (void)ctx;\n', FRAMES),
    ('any-origin-is-a-heard-asker', CLASSIC,
     '    return dom->binding_origin == NULL || dom->cluster == NULL || census_asker_of_origin(dom);',
     '    (void)dom;\n    return true;', FRAMES),
    # A window proxy is marked from birth and heard for the window it names
    # now, only when that window's census is on and the asker is of its
    # origin, whichever realm's handler it reached.
    ('a-proxy-is-born-unmarked', PROXY,
     '    JS_SetMemberMissHeard(object, true);\n', '', WINDOW),
    ('a-proxy-question-is-the-makers', CLASSIC,
     '        if (target != NULL) global_asked(target, name);',
     '        if (target != NULL) global_asked(dom, name);', FRAMES),
    ('a-proxy-listing-is-the-makers', CLASSIC,
     '        dom = census_proxy_window(target);\n        if (dom == NULL) return;',
     '        if (census_proxy_window(target) == NULL) return;', FRAMES),
    ('a-proxy-is-heard-for-any-origin', CLASSIC,
     '    return target != NULL && target->global_miss != NULL && census_asker_of_origin(target) ? target : NULL;',
     '    return target != NULL && target->global_miss != NULL ? target : NULL;', FRAMES),
    # A forward that tells its own miss asks whether the reading script's
    # census is on, not only the builtin's realm.
    ('the-reading-scripts-census-is-not-asked', CLASSIC,
     '        if (member->own_context == script) return member->global_miss != NULL;',
     '        if (member->own_context == script) return true;', FRAMES),
    # A read of another same-origin window through its proxy, or of its
    # location, is that window's census's line, and a chain a page's Proxy
    # answers for runs no trap.
    ('another-windows-read-is-not-heard', PROXY,
     '        if (source != NULL && source->global_miss != NULL && d_census_script_listens(target, ctx))',
     '        if (source == target && source->global_miss != NULL && d_census_script_listens(target, ctx))',
     WINDOW),
    ('a-location-read-is-the-askers', LOCATION,
     '        if (has == 0 && d_member_miss_heard(e->dom, ctx, object, key) < 0) has = -1;',
     '        if (has == 0 && d_member_miss_heard(source, ctx, object, key) < 0) has = -1;', FRAMES),
    ('a-locations-chain-runs-a-trap', LOCATION,
     '            has = JS_CensusChainLacks(ctx, e->backing->value, key) ? 0 : 1;',
     '            has = JS_HasProperty(ctx, e->backing->value, key);', FRAMES),
    ('a-location-read-is-heard-with-the-readers-census-off', LOCATION,
     'source->global_miss != NULL && d_census_script_listens(e->dom, ctx) &&',
     'source->global_miss != NULL &&', FRAMES),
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
        continue
    log = args.logs / f'{name}.log'
    try:
        path.write_text(text.replace(old, new))
        with log.open('w') as out:
            try:
                command = harness if harness.split()[0].endswith('.sh') else f'python3 {harness}'
                result = subprocess.run(['bash', '-c', command], cwd=root, stdout=out, stderr=out, timeout=3600)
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

print(f'\ndiagnostics mutants: {len(caught)} caught, {len(missed)} missed, {len(unbuilt)} did not build')
if missed:
    print('missed: ' + ', '.join(missed))
if unbuilt:
    print('did not build: ' + ', '.join(unbuilt))
sys.exit(1 if missed or unbuilt else 0)
