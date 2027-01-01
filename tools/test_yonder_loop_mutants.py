#!/usr/bin/env python3
"""One deliberate break at a time to the loop (docs/design/pending/DOM_D7.md
§ The loop, in yonder), against the finished harnesses: a mutant is CAUGHT
when the harness that holds its rule fails, and MISSED when it passes, which
means a test is missing and gets written. A build failure is neither.

The shape is test_yonder_stream_mutants.py's: each mutant is applied to the
worktree's copy of its file, the harness is run, and the file is put back
from the bytes read before the change — checked byte for byte — whatever
happens. Run it from a clean tree; the per-mutant logs are in --logs. A
case past its time loses its shell, and what the shell started is ended
with the call, in the namespace tools/mutants_parallel.py gives each one;
run directly, the harness leaves it running.
"""
import argparse
import pathlib
import re
import subprocess
import sys

parser = argparse.ArgumentParser()
parser.add_argument('--logs', type=pathlib.Path, default=pathlib.Path('/tmp/yonder-loop-mutants'))
parser.add_argument('--only', help='run the mutants whose name contains this')
args = parser.parse_args()
root = pathlib.Path(__file__).resolve().parent.parent
args.logs.mkdir(parents=True, exist_ok=True)

SCRIPTS = 'userland/apps/yonder/scripts.c'
YONDER = 'userland/apps/yonder/yonder.c'
UI = 'userland/libos64/ui_text.c'
ACTIVATE = 'userland/libpage/activate.c'
WINDOW = 'tools/test_yonder_scripts_host.sh'
# The loop's own cases alone, which end well inside a case's time.
LOOP = 'YONDER_FRAMES=off YONDER_LOOP_ONLY=1 bash tools/test_yonder_scripts_host.sh'
# What a script asks for, and scripts at a data: address, alone.
ASKS = 'YONDER_ASKS_ONLY=1 bash tools/test_yonder_scripts_host.sh'
FOCUS = 'userland/libdom/focus.c'
LIBUI = 'tools/test_ui_text_host.py --real'
PAGE = 'tools/test_libpage_host.sh'

# (name, file, old, new, harness). Each breaks one rule the design states;
# none supplies a replacement expectation.
mutants = [
    # The page's script host
    ('host-drains-after-an-exception', SCRIPTS,
     '        if (out->status == OS64_JS_EXCEPTION && out->jobs_pending)\n            drain_after_exception(s, out);',
     '        (void)drain_after_exception;', WINDOW),
    ('dom-string-timer-drains', 'userland/libdom/timer.c',
     '        while (outcome->status == OS64_JS_EXCEPTION && jobs.jobs_pending) {',
     '        while (false && jobs.jobs_pending) {', WINDOW),
    ('host-blocking-src-blocks', SCRIPTS,
     '    s->blocking = (int32_t)(it - s->items);\n    return YONDER_STOP_BLOCK;\n}',
     '    s->blocking = (int32_t)(it - s->items);\n    return YONDER_STOP_RESUME;\n}', WINDOW),
    # A data: script's source is in hand as it is prepared.
    ('data-script-fetched', SCRIPTS, '    if (os64_strlen(url) > 5 && os64_memcmp(url, "data:", 5) == 0) {',
     '    if (false && os64_memcmp(url, "data:", 5) == 0) {', ASKS),
    ('data-script-unread-runs', SCRIPTS,
     '        if (!data_source(it, fallback != NULL ? fallback : ""))\n            return false;',
     '        (void)data_source(it, fallback != NULL ? fallback : "");', ASKS),
    ('data-script-never-ready', SCRIPTS, '        make_ready(s, it);\n        return true;\n    }\n    it->state = STATE_FETCHING;',
     '        return true;\n    }\n    it->state = STATE_FETCHING;', ASKS),
    ('data-script-charset-unread', SCRIPTS, 'yonder_script_decode_typed(bytes, length, type, fallback, &it->length)',
     'yonder_script_decode_typed(bytes, length, "", fallback, &it->length)', ASKS),
    ('data-script-element-charset-unread', SCRIPTS, 'yonder_script_decode_typed(bytes, length, type, fallback, &it->length)',
     'yonder_script_decode_typed(bytes, length, type, fallback != NULL ? "" : fallback, &it->length)', ASKS),
    # An opaque address's query is UTF-8, whatever the document's encoding.
    ('data-script-query-in-1252', 'userland/libpage/resolve.c', 'part == QUERY && query_1252 && !opaque && c', 'part == QUERY && query_1252 && c', PAGE),
    ('host-sticky-retires', SCRIPTS,
     '    if (sticky(out->status))\n        retire(root);',
     '    if (sticky(out->status) && false)\n        retire(root);', LOOP),
    ('host-dead-runs-nothing', SCRIPTS,
     'bool yonder_scripts_pending(const yonder_scripts_t *s)\n{\n    if (s == NULL || s->dead)',
     'bool yonder_scripts_pending(const yonder_scripts_t *s)\n{\n    if (s == NULL)', WINDOW),
    ('host-failure-is-said', SCRIPTS,
     '        out->status = OS64_JS_EXCEPTION;\n        os64_strcopy(out->message, sizeof(out->message), it->why);',
     '        os64_strcopy(out->message, sizeof(out->message), it->why);', WINDOW),
    ('host-handlers-make-a-runtime', SCRIPTS,
     '        if ((handler_types(s) & os64_dom_handler_bit(event->type)) == 0)\n            return false;',
     '        return false;', LOOP),
    ('host-note-kept', SCRIPTS,
     '    if (s != NULL)\n        os64_strcopy(s->note, sizeof(s->note), line);',
     '    (void)s;\n    (void)line;', WINDOW),
    ('host-limit-reaches-the-runtime', SCRIPTS,
     '    s->options.execution_ms = ms;\n    os64_js_outcome_t out;',
     '    os64_js_outcome_t out;', WINDOW),
    ('host-source-at-prepare', SCRIPTS,
     '    if (!inline_source(s, it)) {\n        fail_item(s, it, "the inline script is longer than a script may be");\n        return;\n    }\n    make_ready(s, it);',
     '    make_ready(s, it);', WINDOW),
    # The stream's turn
    ('stream-stops-at-a-script', YONDER,
     '        if (stream_stop(os64_html_parser_script(g.stream.parser)) != YONDER_STOP_RESUME) {',
     '        if (stream_stop(os64_html_parser_script(g.stream.parser)) == 99) {', WINDOW),
    ('stream-ready-while-the-src-is-out', YONDER,
     '            if (yonder_scripts_alive(host) && !yonder_scripts_blocking_ready(host))\n'
     '                return scripts_owed(host) ? stream_task() : false;',
     '            if (yonder_scripts_alive(host) && !yonder_scripts_blocking_ready(host))\n                return false;',
     WINDOW),
    ('stream-domcontentloaded', YONDER,
     '        yonder_scripts_dispatch(fresh.scripts, doc->document, &loaded, NULL, &out);',
     '        (void)loaded;\n        os64_memset(&out, 0, sizeof(out));', WINDOW),
    ('stream-model-adopts-the-state', YONDER,
     '    os64_page_t *model = os64_page_build(doc, g.stream.head.url, NULL, fresh.state);',
     '    os64_page_t *model = os64_page_build(doc, g.stream.head.url, NULL, NULL);', WINDOW),
    ('stream-abandon', YONDER,
     '    os64_html_document_t *doc = g.stream.parser != NULL ? os64_html_parser_abandon(g.stream.parser) : NULL;',
     '    os64_html_document_t *doc = NULL;\n    if (g.stream.parser != NULL)\n        os64_html_parser_destroy(g.stream.parser);', WINDOW),
    ('stream-file-takes-the-stream', YONDER,
     '    g.stream.local = bytes;\n    g.stream.local_len = len;',
     '    os64_free(bytes);\n    g.stream.local = NULL;\n    g.stream.local_len = 0;', WINDOW),
    # The shown page
    ('page-load', YONDER,
     '        yonder_scripts_dispatch(host, NULL, &loaded, NULL, &out);',
     '        (void)loaded;\n        os64_memset(&out, 0, sizeof(out));', LOOP),
    ('page-timer-fires', YONDER,
     ': yonder_scripts_timer_fire(host, now, out));\n',
     ': false);\n', LOOP),
    ('page-navigation-after-the-task', YONDER,
     '    if (yonder_scripts_take_navigation(host, &ask)) {\n',
     '    if (yonder_scripts_take_navigation(host, &ask) && false) {\n', LOOP),
    ('page-navigation-judged-go', YONDER,
     '                     followed != NULL ? way : WAY_ASK_GO, from, initiator, by, record);',
     '                     followed != NULL ? way : WAY_ASK_NEVER, from, initiator, by, record);', LOOP),
    ('page-old-page-stays-live', YONDER,
     'static void stop_trip(void)\n{\n    if (g.traversing)',
     'static void stop_trip(void)\n{\n    yonder_scripts_free(g.page.scripts);\n    g.page.scripts = NULL;\n    if (g.traversing)',
     LOOP),
    # Input events
    ('input-click-cancels-the-link', YONDER,
     '            if (page_event(&ev, in.node))\n                break;\n            // A click on a <video controls>',
     '            (void)page_event(&ev, in.node);\n            // A click on a <video controls>', LOOP),
    ('input-checkbox-put-back', YONDER,
     '                if (os64_page_set_checked(page_model(&g.page), control, (in.was & WAS_CHECKED) != 0) >= 0)',
     '                if (false)', LOOP),
    ('input-keydown-cancels-the-key', YONDER,
     '    if (page_event_in(p, &key, target, key_types())) {\n        g.cancelled_arrow_bursts',
     '    if (page_event_in(p, &key, target, key_types()) && false) {\n        g.cancelled_arrow_bursts', LOOP),
    ('input-submit-cancels', YONDER,
     '    return page_event_in(p, &ev, control_form_in(p, control), p == &g.page ? 0 : control_types());',
     '    (void)page_event_in(p, &ev, control_form_in(p, control), p == &g.page ? 0 : control_types());\n    return false;',
     LOOP),
    ('input-focus', YONDER,
     '        input_queue_in(rp, IN_FOCUS, reached, NULL, 0, 0, NULL, 0);\n', '', LOOP),
    ('input-change-at-blur', FOCUS,
     '        if (commit(dom, old, true))\n            result = fire(',
     '        if (commit(dom, old, true) && false)\n            result = fire(', LOOP),
    ('input-mouseout', YONDER,
     '                input_queue(IN_OUT, g.hover_node, over, x, y, false);',
     '', WINDOW),
    ('input-text-edit-is-input', YONDER,
     '        fw->u.field.on_change = field_changed;',
     '', WINDOW),
    # libui's change callback
    ('libui-change-only-on-edits', UI,
     '\t\tif (changed && tf->on_change)\n\t\t\ttf->on_change(tf, tf->edit_user);',
     '\t\tif (tf->on_change)\n\t\t\ttf->on_change(tf, tf->edit_user);', LIBUI),
    # libpage's form.submit()
    ('libpage-script-submit-not-validated', ACTIVATE,
     '    if (what.how == OS64_PAGE_ACTIVATE_FORM || validated)\n        novalidate = true;',
     '    if (validated)\n        novalidate = true;', PAGE),
    # Fable rd on D7b: the parse first, a fragment kept, a runtime at its event
    ('stream-task-before-the-parse', YONDER,
     '    if (g.stream.page.nevents > 0 && yonder_scripts_alive(host))\n        return stream_task();\n    if (g.stream.stopped) {',
     '    if (host != NULL && scripts_owed(host))\n        return stream_task();\n    if (g.stream.stopped) {', LOOP),
    # The order of a load, as the stream and a frame carry it out
    # (load_order.c's own rules are test_load_order_mutants.py's).
    ('load-parse-takes-no-number', YONDER, '    load_order_parsed(&g.stream.page.load_order, true, os64_dom_task_number);',
     '    load_order_parsed(&g.stream.page.load_order, false, os64_dom_task_number);', ASKS),
    ('load-interactive-unheard', YONDER, '            if (!yonder_scripts_interactive(host, &out)) {', '            if (true) {', ASKS),
    ('load-deferred-unseen', YONDER, '                          .deferred = yonder_scripts_deferred(own),', '', ASKS),
    ('load-async-unseen', YONDER, '                          .async = yonder_scripts_async(own),', '', ASKS),
    ('load-async-ran-unseen', YONDER, '                          .async_runs = yonder_scripts_async_runs(own)};', '                          .async_runs = 0};', ASKS),
    ('load-does-not-look', YONDER, '        (void)yonder_scripts_task_due(host, now, &number);\n        load_facts_t', '        (void)number;\n        load_facts_t', ASKS),
    ('load-of-a-frame-does-not-look', YONDER, '    (void)yonder_frame_task_due(f, now, &number);\n    load_facts_t', '    (void)number;\n    load_facts_t', ASKS),
    ('load-order-left-behind', YONDER, '    fresh.load_order = found->load_order;\n', '', ASKS),
    ('load-owed-unheard', YONDER, ' || (p != NULL && yonder_scripts_alive(host) && page_load_due(p)) ||', ' ||', ASKS),
    ('load-of-a-shown-page-unrung', YONDER, '        frames_wait_begin(&g.page, yonder_now_ms() + FRAMES_WAIT_MS);\n        work_left();',
     '        frames_wait_begin(&g.page, yonder_now_ms() + FRAMES_WAIT_MS);', ASKS),
    ('load-of-a-late-host-loading', YONDER, '            (void)yonder_scripts_interactive(g.stream.scripts, &none);', '            (void)none;', WINDOW),
    # The page's load is judged in its turn, after its last frame's load.
    ('load-begun-with-the-last-frame', YONDER, '    p->frames_wait_due = 0;\n    if (p->parent == NULL && p->frames_wait_set != 0',
     '    p->frames_wait_due = 0;\n    p->load_begun = true;\n    if (p->parent == NULL && p->frames_wait_set != 0', ASKS),
    ('load-quiet-frame-leaves-its-timer', YONDER, '        if (quiet && frame_task_due(frame, pass_ms(clock)))\n            work_left();',
     '        if (quiet && frame_owed_due(frame, pass_ms(clock)))\n            work_left();', ASKS),
    ('load-quiet-frame-runs-its-timer', YONDER, '        if (step > 0 && !owed)\n            break;\n', '', ASKS),
    ('load-of-a-frame-listened-late', YONDER, '        if (c->load_order.stage == LOAD_ORDER_LISTENED ||\n            (act', '        if ((act', ASKS),
    ('load-interactive-marked-again', YONDER, "            if (!c->frame_written)\n                frame_mark(c, OS64_DOM_TIMING_DOM_INTERACTIVE);",
     "            frame_mark(c, OS64_DOM_TIMING_DOM_INTERACTIVE);", ASKS),
    # What says that a frame's parser waited, and what does not.
    ('waited-frames-always', YONDER, 'load_order_parsed(&c->load_order, c->load_order.waited, os64_dom_task_number);\n        c->frame_events_owed |= FRAME_OWES_DOM_LOADED;\n    } else {',
     'load_order_parsed(&c->load_order, true, os64_dom_task_number);\n        c->frame_events_owed |= FRAME_OWES_DOM_LOADED;\n    } else {', ASKS),
    ('waited-for-bytes', YONDER, '            if (c->load->parser != NULL)\n                c->load_order.waited = true;\n', '', ASKS),
    ('waited-for-a-script', YONDER, '    if (stop != YONDER_STOP_RESUME && !yonder_scripts_blocking_ready(m))\n        c->load_order.waited = true;\n', '', ASKS),
    ('waited-for-a-script-in-hand', YONDER, '    if (stop != YONDER_STOP_RESUME && !yonder_scripts_blocking_ready(m))\n', '    if (stop != YONDER_STOP_RESUME)\n', ASKS),
    ('waited-a-write', YONDER, '        frame->load_order.waited = true;\n', '        (void)frame;\n', ASKS),
    ('waited-an-empty-write', YONDER, 'parser != g.stream.parser && length != 0 ? frame_of_doc(opaque)', 'parser != g.stream.parser ? frame_of_doc(opaque)', ASKS),
    ('waited-past-a-reopen', YONDER, '    c->frames_wait_set = c->frames_wait_due = 0;\n    c->load_order = (load_order_t){0};\n    frame_count_join(c);',
     '    c->frames_wait_set = c->frames_wait_due = 0;\n    frame_count_join(c);', ASKS),
    # A document navigated to is still to be parsed as its window is made.
    ('load-of-a-second-document-parsed', YONDER, '        document.parsed = head == NULL;\n', '', ASKS),
    ('load-of-a-written-async-unheld', YONDER, '    if (yonder_scripts_async(m) != LOAD_SCRIPT_NONE || !frame_load_ready', '    if (!frame_load_ready', ASKS),
    ('stream-connected-before-the-parse', YONDER,
     "    if (yonder_scripts_connected_pending(host))\n        return stream_connected();\n    // The history's",
     "    if (false && yonder_scripts_connected_pending(host))\n        return stream_connected();\n    // The history's",
     LOOP),
    ('unshown-fragment-kept', YONDER,
     '    else if (!unshown_place(host, &here, &fragment, &cap, &has_fragment))\n        here = NULL;',
     '    else if (true || !unshown_place(host, &here, &fragment, &cap, &has_fragment))\n        here = NULL;', WINDOW),
    ('handler-runtime-at-its-event', SCRIPTS,
     '        if ((handler_types(s) & os64_dom_handler_bit(event->type)) == 0)\n            return false;',
     '        if (handler_types(s) == 0)\n            return false;', LOOP),
    # document.write (DOM_D9.md): only the script the parse is stopped at
    # writes, and what it writes reaches the stream's parser and the audit.
    ('write-while-blocking', SCRIPTS,
     '    s->writing = true;\n    bool ran', '    bool ran', WINDOW),
    ('write-only-while-blocking', SCRIPTS,
     '    if (!s->writing || s->options.write == NULL)', '    if (s->options.write == NULL)', WINDOW),
    ('write-counted-for-the-audit', SCRIPTS,
     '    s->written += length;\n', '', WINDOW),
    # The join with D8 and D10 (DOM_D7.md § The cut, D7c). Teardown: the
    # page's runtime reclaims and reports a leak, and the window counts it.
    ('join-teardown-reclaims', SCRIPTS,
     'os64_js_create_with_teardown(&config, OS64_JS_TEARDOWN_RECLAIM,',
     'os64_js_create_with_teardown(&config, OS64_JS_TEARDOWN_FATAL,', WINDOW),
    ('join-teardown-leak-counted', SCRIPTS,
     '        if (teardown_leaks != SIZE_MAX) teardown_leaks++;\n', '', WINDOW),
    # Geometry: every host gets its page's provider, and each page not on
    # screen is measured beside itself, never published.
    ('join-provider-installed', SCRIPTS,
     'os64_dom_set_geometry(s->dom, s->options.geometry, s->options.opaque);',
     'os64_dom_set_geometry(s->dom, NULL, s->options.opaque);', WINDOW),
    ('join-stream-measured', YONDER,
     '    if (g.stream.parser == NULL || os64_html_parser_document(g.stream.parser) != doc)\n        return false;',
     '    if (true)\n        return false;', WINDOW),
    ('join-finishing-measured', YONDER,
     '    if (g.finishing.page != NULL && page_doc(g.finishing.page) == doc)',
     '    if (false && g.finishing.page != NULL && page_doc(g.finishing.page) == doc)', WINDOW),
    ('join-coming-measured', YONDER,
     '    if (g.coming.active && page_doc(&g.coming.page) == doc)\n        return measured_layout(',
     '    if (false && g.coming.active && page_doc(&g.coming.page) == doc)\n        return measured_layout(', WINDOW),
    ('join-coming-not-published', YONDER,
     '        return measured_layout(&g.coming.page, g.coming.page.state,',
     '        return lay_out_page(&g.coming.page, width, height) && measured_layout(&g.coming.page, g.coming.page.state,', WINDOW),
    # One measured layout at a time: a full cascade lets the standing one go
    # (measured_fallback) and so does the new one's arrival (measured_layout).
    # Each covers the other, so this takes from both what they find it by.
    ('join-one-measured-layout', YONDER,
     '    s_measuring.measuring = true;\n',
     '    s_measuring.measuring = true;\n    s_measured.doc = NULL;\n', LOOP),
    # The sheets before a script (DOM_D7.md § The cut, D7d).
    ('sheets-found-at-a-stop', YONDER,
     '            g.stream.stopped = true;\n            stream_sheets();\n',
     '            g.stream.stopped = true;\n', WINDOW),
    ('sheets-found-after-a-slice', YONDER,
     '    if (fed != 0 && !g.stream.stopped)\n        stream_sheets();',
     '    if (false && fed != 0 && !g.stream.stopped)\n        stream_sheets();', WINDOW),
    ('sheets-import-against-the-base', YONDER,
     '                     : os64_page_base_in(page_doc(p), p->way.url, tree_base, sizeof(tree_base)) ? tree_base',
     '                     : ((void)tree_base, p->way.url[0] != 0) ? p->way.url', WINDOW),
    ('sheets-open-style-left', YONDER,
     '    if (one->node == os64_html_parser_open_text(g.stream.parser))\n        return true;\n',
     '', WINDOW),
    ('sheets-lapse-at-expiry', YONDER,
     '    for (int32_t e = 0; e < p->nsheets; e++)\n        if (p->sheets[e]->waiting) {\n            p->sheets[e]->lapsed = true;\n            p->sheets[e]->holds = false;\n        }\n    p->sheets_waiting = 0;\n',
     '', WINDOW),
    ('sheets-found-at-the-end', YONDER,
     'true, os64_dom_task_number);\n    stream_sheets();\n', 'true, os64_dom_task_number);\n', LOOP),
    ('sheets-hold-the-script', YONDER,
     '        if (yonder_scripts_alive(host) && stream_sheets_hold())',
     '        if (false && yonder_scripts_alive(host) && stream_sheets_hold())', WINDOW),
    ('sheets-wait-is-bounded', YONDER,
     '    if (now < g.stream.sheets_due)\n        return true;',
     '    if (now < g.stream.sheets_due || true)\n        return true;', WINDOW),
    ('sheets-wait-per-stop', YONDER,
     '            g.stream.sheets_due = 0;\n            os64_js_outcome_t out;',
     '            os64_js_outcome_t out;', WINDOW),
    ('sheets-only-holding-media-wait', YONDER,
     '    sh->waiting = true;\n    if (sh->holds)\n        p->sheets_waiting++;',
     '    sh->waiting = true;\n    p->sheets_waiting++;', WINDOW),
    ('sheets-failure-holds-nothing', YONDER,
     '    if (sh->holds)\n        p->sheets_waiting--;\n    if (got == NULL || !got->ok) {',
     '    if (sh->holds && came)\n        p->sheets_waiting--;\n    if (got == NULL || !got->ok) {', LOOP),
    ('sheets-stream-is-a-home', YONDER,
     '            if (p->sheets[e]->waiting && p->sheets[e]->id == id) {',
     '            if (p != &g.stream.page && p->sheets[e]->waiting && p->sheets[e]->id == id) {', WINDOW),
    ('sheets-table-moves-to-the-page', YONDER,
     '    fresh.sheets = found->sheets;\n',
     '    (void)found;\n', WINDOW),
    ('sheets-added-once', YONDER,
     '    if ((one->linked && one->href.url == NULL) || sheet_of(p, one->node) >= 0)',
     '    if (one->linked && one->href.url == NULL)', WINDOW),
    ('sheets-past-a-block', YONDER,
     '    if (p->nsheets % SHEETS_BLOCK == 0) {\n        Sheet **list',
     '    if (p->nsheets == SHEETS_BLOCK) {\n        os64_free(request.integrity);\n        return NULL;\n    }\n'
     '    if (p->nsheets % SHEETS_BLOCK == 0) {\n        Sheet **list', WINDOW),
    ('sheets-inputs-kept-with-the-table', YONDER,
     '        p->sheets[at]->input_entry = entry[at];',
     '        p->sheets[at]->input_entry = 0;', WINDOW),
    ('sheets-in-document-order', YONDER,
     '        int32_t e = sheet_of(p, one->node);\n        int32_t emitted',
     '        int32_t e = i < p->nsheets && p->sheets[i]->importer < 0 ? i : -1;\n        int32_t emitted', WINDOW),
    ('sheets-left-at-teardown', YONDER,
     '    sheets_leave(&g.stream.page);\n    sheets_free(&g.stream.page);',
     '    sheets_free(&g.stream.page);', WINDOW),
    ('join-measured-follows-the-tree', YONDER,
     '    if (mine && s_measured.version == version && s_measured.width == width &&',
     '    if (mine && s_measured.width == width &&', WINDOW),
    ('join-measured-let-go-at-arrival', YONDER,
     '    measured_forget(page_doc(&g.page));\n    g.page_serial++;',
     '    g.page_serial++;', WINDOW),
    # The count and the sentence, for every task kind.
    ('join-count-from-zero-each-task', YONDER,
     '    (void)yonder_scripts_geometry_stats(host, true);\n    s_task_phases',
     '    (void)host;\n    s_task_phases', LOOP),
    ('join-count-in-the-audit', YONDER,
     '                      (unsigned long)yonder_scripts_written(realm), (unsigned long)forced.layouts,',
     '                      (unsigned long)yonder_scripts_written(realm), (unsigned long)0,', LOOP),
    ('join-count-said-when-ok', YONDER,
     '        if (at != 0)\n            status_rest(line);\n        tr_inside(',
     '        tr_inside(', LOOP),
    ('join-count-said-with-the-failure', YONDER,
     '        os64_strcopy(line + at, sizeof(line) - at, "; ");\n        at += 2;',
     '        at = 0;', WINDOW),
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
                result = subprocess.run(['bash', '-c', harness if harness.endswith('.sh') else f'python3 {harness}'],
                                        cwd=root, stdout=out, stderr=out, timeout=900)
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

print(f'\nloop mutants: {len(caught)} caught, {len(missed)} missed, {len(unbuilt)} did not build')
if missed:
    print('missed: ' + ', '.join(missed))
if unbuilt:
    print('did not build: ' + ', '.join(unbuilt))
sys.exit(1 if missed or unbuilt else 0)
