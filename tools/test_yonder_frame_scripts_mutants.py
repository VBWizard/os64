#!/usr/bin/env python3
"""One deliberate break at a time to a frame's scripts, its load and its
navigations (IFRAME.md F.7.18, the as-built paragraphs for C2b-1 and C2b-2,
F.7.8's for C3a, F.7.22's for C3b and F.7.20's for C2c, a frame's modules,
a frame's document.all read from its parent, the fallback base an
about:blank frame inherits, F.12.3's srcdoc frames, F.12.6's
about:blank a script asks for, F.13's sandbox, the reason a frame's
discard gives, and F.12.9's blob URLs of a page tree: the origin each
door takes as, before, during and after its binding, and the entries
that end with the windows under a frame that goes), against the
scripted-page host's frame script, load event, navigation, module,
document.all, frame load, kept-window, srcdoc, events, asked-blank,
sandbox, blob and worker cases:
a mutant is CAUGHT when they
fail, and MISSED when they pass, which means a test is missing and gets
written. A build failure is neither.

The shape is test_yonder_loop_mutants.py's: each mutant is applied to the
worktree's copy of its file, the cases are run with the frames switch on
(YONDER_FRAMES_ONLY=scripts runs the script and load cases alone, =nav the
navigation cases, =modules the module cases, =all the document.all
cases, =load the frame load cases, =keep the kept-window cases, =srcdoc
the srcdoc cases, =events the frame event cases, =blank the asked
about:blank cases, =sandbox the sandbox cases, =blob the blob URL cases,
=javascript the cases of a frame's javascript: address,
=csp the response sandbox cases; YONDER_WINDOWS_ONLY the windows a
script opens, a sandboxed frame's handle on them among them;
YONDER_WORKERS_ONLY a page's workers),
and the
file is put back from
the bytes read before the change, checked byte for byte, whatever happens.
Run it from a clean tree, through tools/mutants_parallel.py; the
per-mutant logs are in --logs.
"""
import argparse
import pathlib
import re
import subprocess
import sys

parser = argparse.ArgumentParser()
parser.add_argument('--logs', type=pathlib.Path, default=pathlib.Path('/tmp/yonder-frame-scripts-mutants'))
parser.add_argument('--only', help='run the mutants whose name contains this')
args = parser.parse_args()
root = pathlib.Path(__file__).resolve().parent.parent
args.logs.mkdir(parents=True, exist_ok=True)

SCRIPTS = 'userland/apps/yonder/scripts.c'
YONDER = 'userland/apps/yonder/yonder.c'
WORKER = 'userland/apps/yonder/worker.c'
WINDOW = 'userland/libdom/window.c'
NAVAUTH = 'userland/libdom/navigation_authority.inc'
MODULES = 'userland/apps/yonder/modules.c'
CASES = 'YONDER_FRAMES=on YONDER_FRAMES_ONLY=scripts bash tools/test_yonder_scripts_host.sh'
MODS = 'YONDER_FRAMES=on YONDER_FRAMES_ONLY=modules bash tools/test_yonder_scripts_host.sh'
NAV = 'YONDER_FRAMES=on YONDER_FRAMES_ONLY=nav bash tools/test_yonder_scripts_host.sh'
ALL_C = 'userland/libdom/all.c'
ALLF = 'YONDER_FRAMES=on YONDER_FRAMES_ONLY=all bash tools/test_yonder_scripts_host.sh'
LOAD = 'YONDER_FRAMES=on YONDER_FRAMES_ONLY=load bash tools/test_yonder_scripts_host.sh'
KEPT = 'YONDER_FRAMES=on YONDER_FRAMES_ONLY=keep bash tools/test_yonder_scripts_host.sh'
SRCDOC = 'YONDER_FRAMES=on YONDER_FRAMES_ONLY=srcdoc bash tools/test_yonder_scripts_host.sh'
EVENTS = 'YONDER_FRAMES=on YONDER_FRAMES_ONLY=events bash tools/test_yonder_scripts_host.sh'
BLANK = 'YONDER_FRAMES=on YONDER_FRAMES_ONLY=blank bash tools/test_yonder_scripts_host.sh'
SANDBOX = 'YONDER_FRAMES=on YONDER_FRAMES_ONLY=sandbox bash tools/test_yonder_scripts_host.sh'
BLOB = 'YONDER_FRAMES=on YONDER_FRAMES_ONLY=blob bash tools/test_yonder_scripts_host.sh'
JS = 'YONDER_FRAMES=on YONDER_FRAMES_ONLY=javascript bash tools/test_yonder_scripts_host.sh'
CSP = 'YONDER_FRAMES=on YONDER_FRAMES_ONLY=csp bash tools/test_yonder_scripts_host.sh'
WORKERS = 'YONDER_FRAMES=on YONDER_WORKERS_ONLY=1 bash tools/test_yonder_scripts_host.sh'
WINDOWS = 'YONDER_FRAMES=on YONDER_WINDOWS_ONLY=1 bash tools/test_yonder_scripts_host.sh'
# Autofocus is flushed by the rendering update the focus cases run.
FOCUS = 'YONDER_FOCUS_ONLY=1 bash tools/test_yonder_scripts_host.sh'

# (name, file, old, new, harness). Each breaks one rule a frame's scripts
# keep; none supplies a replacement expectation.
mutants = [
    # The parse stops at a script the frame runs, and waits for it.
    ('frame-parse-stops-at-a-script', YONDER,
     '        if (frame_stop(c, os64_html_parser_script(l->parser)) != YONDER_STOP_RESUME) {',
     '        if (frame_stop(c, os64_html_parser_script(l->parser)) == 99) {', CASES),
    ('frame-stopped-load-takes-no-step', YONDER,
     '        if (c->load->stopped || (c->load->mail != NULL && !frame_left(c->load)))',
     '        if ((c->load->mail != NULL && !frame_left(c->load)))', CASES),
    # A parse stopped for a member that serves no more goes on scriptless
    # at the loads' turn, and owes the loop's tasks nothing.
    ('frame-orphaned-stop-goes-on', YONDER,
     '        if (frame_stop_orphaned(c)) {',
     '        if (frame_stop_orphaned(c) && c == NULL) {', CASES),
    ('frame-orphaned-stop-owes-no-task', YONDER,
     '    return yonder_scripts_alive(m) && (!yonder_scripts_blocked(m)',
     '    return (!yonder_scripts_blocked(m)', CASES),
    ('frame-stop-due-needs-a-stop', YONDER,
     '    if (c->load == NULL || !c->load->stopped)',
     '    if (c->load == NULL)', CASES),
    ('frame-connected-script-first', YONDER,
     '    if (yonder_scripts_alive(m) && yonder_scripts_connected_pending(m))\n'
     '        return yonder_frame_connected_fire(c->frame_host, out);\n    bool ran = false;',
     '    bool ran = false;', CASES),
    # The join at the first script, and its refusal said once.
    ('frame-join-refusal-said', YONDER,
     '    c->frame_refused = a.frame == NULL;\n    if (a.frame == NULL)\n        frame_refusal_said(c->parent, a.why);\n',
     '    c->frame_refused = a.frame == NULL;\n', CASES),
    # A frame's classic script runs in the frame's realm.
    ('frame-script-in-its-realm', SCRIPTS,
     '        } else if (s->realm != NULL) {',
     '        } else if (s->realm == (os64_js_realm_t *)1) {', CASES),
    # A member gives back every item it holds.
    ('frame-member-releases-its-items', SCRIPTS,
     '        kept_settle(k);\n    }\n    for (uint32_t i = 0; i < m->count; i++) {\n        release_item(m, &m->items[i]);\n',
     '        kept_settle(k);\n    }\n    for (uint32_t i = 0; i < m->count; i++) {\n', CASES),
    # A navigation's old member outlives an old binding it could not finish.
    ('frame-navigate-unfinished-orphaned', SCRIPTS,
     '        if (os64_dom_depart_finish(old, &out) == OS64_JS_OK) {',
     '        if (os64_dom_depart_finish(old, &out) == OS64_JS_OK || gone != NULL) {', CASES),
    # A root retired at a frame's first script says so.
    ('frame-bind-failure-said', YONDER,
     '    if (out.status != OS64_JS_OK)\n        frame_bind_failed(host, c, &out);\n',
     '    if (out.status == (os64_js_status_t)-99)\n        frame_bind_failed(host, c, &out);\n', CASES),
    # A member's document facts are its own, not its root's.
    ('frame-own-last-modified', SCRIPTS,
     '    m->options.last_modified = document != NULL ? document->last_modified : 0;\n'
     '    m->readiness = document == NULL',
     '    m->readiness = document == NULL', CASES),
    # A frame's document asks as its frame's origin as bound, and an
    # about:blank one's cookies are of the address it inherits from.
    ('frame-asks-as-its-member', SCRIPTS,
     '    if (s == NULL || (s->frame == NULL && !(s->options.sandbox & WAY_SANDBOX_ORIGIN)))\n'
     '        return false;\n',
     '    if (s == NULL || s != NULL)\n        return false;\n', CASES),
    ('frame-blank-cookies-inherited', SCRIPTS,
     '    m->origin = *bound;\n    if (!holders)\n        return true;',
     '    m->origin = *bound;\n    if (holders || !holders)\n        return true;', CASES),
    # A page's arrival keeps whether it came encrypted, which an
    # about:blank frame made after it inherits.
    ('frame-blank-inherits-encryption-after-parse', YONDER,
     '    fresh.encrypted = found->encrypted;\n', '', CASES),
    # A member's pending storage commit is the loop's, through its root.
    ('frame-storage-touched-listed', SCRIPTS,
     '    yonder_scripts_t *s = opaque;\n    storage_list(s);\n    return yonder_storage_identity(s->options.storage, OS64_DOM_STORAGE_LOCAL',
     '    yonder_scripts_t *s = opaque;\n    return yonder_storage_identity(s->options.storage, OS64_DOM_STORAGE_LOCAL', CASES),
    ('frame-storage-listed-settled-at-task-end', SCRIPTS,
     '    settled(root);\n    storage_listed_settle(root);\n',
     '    settled(root);\n', CASES),
    ('frame-storage-pending-settled', SCRIPTS,
     '        next = m->storage_next;\n        os64_dom_storage_settle(m->dom);\n',
     '        next = m->storage_next;\n', CASES),
    # A frame's map (F.7.20): made at member_bound, in the member's realm,
    # ended at member_end, dropped at DONE, at the root's retire and at the
    # member's free; the page's totals are the root's; a frame keeps no
    # module source on the record.
    # Four of those lines have no mutant, since no case can tell them
    # removed. member_end's yonder_modules_end: the map's drop, which ends
    # it first, follows every member_end in the same call or the same
    # frames' turn, with no script run and no answer handed in between
    # (frame_step, frames_drop and a frame's navigation run with the engine
    # idle, where a finish never answers BUSY). The drop at DONE: the
    # frame's free (member_free, which drops) follows it in the same
    # frames' turn. The run_module realm (os64_js_realm_task_begin's
    # instead of the primary's): libjs reads a task's realm only to refuse
    # a retired or installing one, which os64_js_realm_module_run refuses
    # again for the module's own, and runs the module with its own realm
    # as entry and incumbent. The orphans' drop at the root's retire: an
    # orphan holds a map only when a navigated frame's old binding did not
    # finish, which takes a failed runtime no case makes.
    ('mod-member-map-at-bound', SCRIPTS,
     '    if (m->options.modern)\n        m->modules = module_map_new(m);\n', '', MODS),
    ('mod-retire-drops-member-map', SCRIPTS,
     '        member_end(f->own);\n        yonder_modules_drop(f->own->modules);\n',
     '        member_end(f->own);\n', MODS),
    ('mod-member-free-drops-map', SCRIPTS,
     '    member_end(m);\n    yonder_modules_drop(m->modules);\n    yonder_modules_free(m->modules);\n',
     '    member_end(m);\n    yonder_modules_free(m->modules);\n', MODS),
    ('mod-frame-keeps-no-source', SCRIPTS,
     's->options.kept_module != NULL && s->frame == NULL ? module_kept : NULL',
     's->options.kept_module != NULL ? module_kept : NULL', MODS),
    ('mod-totals-are-the-roots', SCRIPTS,
     '&top(s)->modules_page, s->frame != NULL', '&s->modules_page, s->frame != NULL', MODS),
    ('mod-frame-said-a-frame', SCRIPTS,
     '&top(s)->modules_page, s->frame != NULL', '&top(s)->modules_page, false', MODS),
    # The page's caps: counted on the page's totals, refused before
    # anything is stored, on one counted FAILED line, and given back when a
    # map is dropped.
    ('mod-cap-is-the-pages', MODULES,
     '    if (m->page->count >= YONDER_MODULES_MAX) {', '    if (m->count >= YONDER_MODULES_MAX) {', MODS),
    ('mod-slot-counted-on-page', MODULES,
     '    m->page->count++;\n    return (int32_t)m->count++;', '    return (int32_t)m->count++;', MODS),
    ('mod-refused-said', MODULES,
     '    if (m->page->count >= YONDER_MODULES_MAX) {\n        refused(m);\n',
     '    if (m->page->count >= YONDER_MODULES_MAX) {\n', MODS),
    ('mod-drop-gives-count-back', MODULES,
     '    m->page->count -= m->count;\n', '', MODS),
    ('mod-drop-gives-bytes-back', MODULES,
     '    m->page->bytes -= m->bytes;\n', '', MODS),
    ('mod-compile-bytes-on-page', MODULES,
     '    m->bytes += length;\n    m->page->bytes += length;\n', '    m->bytes += length;\n', MODS),
    ('mod-loaded-bytes-on-page', MODULES,
     '    m->bytes += got;\n    m->page->bytes += got;\n', '    m->bytes += got;\n', MODS),
    ('mod-source-cap-before-text', MODULES,
     '    if (response->has_body && response->body_length > room) {',
     '    if (response->has_body && response->body_length > room && room == 0) {', MODS),
    # yonder_modules_entry_inline's own cap check has no removal mutant:
    # compile judges the same length against the same room, and refuses
    # the same way. The check spares the copy of a text that cannot be
    # kept; its line is mod-inline-cap-says-nothing's.
    # A module the caps refuse writes no line of its own from the map, at
    # each place a cap is judged; an element's keeps its element's line,
    # counted once.
    ('mod-refuse-says-nothing', MODULES,
     '    refused(m);\n    (void)fail_unsaid(m, i, k_over);\n', '    refused(m);\n    fail(m, i, k_over);\n', MODS),
    ('mod-compile-cap-says-nothing', MODULES,
     '        os64_free(source);\n        refuse(m, i);\n        return;\n',
     '        os64_free(source);\n        refused(m);\n        fail(m, i, k_over);\n        return;\n', MODS),
    ('mod-loaded-cap-says-nothing', MODULES,
     '        if (why == k_over)\n            refuse(m, i);\n        else if (!ok && better)\n',
     '        if (why == k_over)\n            refused(m);\n        if (!ok && better)\n', MODS),
    ('mod-answered-cap-says-nothing', MODULES,
     '        if (why == k_over)\n            refuse(m, (int32_t)slot);\n        else if (better)\n',
     '        if (why == k_over)\n            refused(m);\n        if (better)\n', MODS),
    ('mod-inline-cap-says-nothing', MODULES,
     '    if (length > room(m)) {\n        refuse(m, i);\n        return i;\n',
     '    if (length > room(m)) {\n        refused(m);\n        fail(m, i, k_over);\n        return i;\n', MODS),
    ('mod-importer-past-count-says-nothing', MODULES,
     '                (void)fail_unsaid(m, from, "the page has more modules than yonder keeps");\n',
     '                fail(m, from, "the page has more modules than yonder keeps");\n', MODS),
    # The PENDING count, kept at every state write a module leaves or
    # enters PENDING by, so `owed` reads it and walks nothing (the host
    # build traps when it and a walk disagree).
    ('mod-pending-raised', MODULES,
     '        state_set(m, i, MOD_PENDING);\n        return;\n',
     '        m->mods[i].state = MOD_PENDING;\n        return;\n', MODS),
    ('mod-pending-lowered-at-compiled', MODULES,
     '    state_set(m, i, MOD_COMPILED);\n', '    m->mods[i].state = MOD_COMPILED;\n', MODS),
    ('mod-pending-lowered-at-broken', MODULES,
     '        state_set(m, i, MOD_BROKEN);\n', '        m->mods[i].state = MOD_BROKEN;\n', MODS),
    ('mod-state-set-lowers', MODULES,
     '    if (mod->state == MOD_PENDING)\n        m->pending--;\n', '', MODS),
    ('mod-owed-reads-pending', MODULES,
     '    return !m->ended && (m->taken || m->pending != 0);', '    return !m->ended && m->taken;', MODS),
    ('mod-settle-compiles-pending', MODULES,
     '    for (uint32_t i = 0; m->pending != 0 && i < m->count; i++)',
     '    for (uint32_t i = 0; m->pending == 0 && i < m->count; i++)', MODS),
    ('mod-compiles-in-frames-counted', MODULES,
     '        p->in_frames += m->frame;\n', '', MODS),
    # A map ended cancels what it has out. Three lines have no mutant, since
    # no case can tell them removed: engine_resolve's and engine_source's
    # refusal once ended, because libjs asks no retired realm's loader
    # (module_normalize, module_load) and a member's map ends only after
    # its realm is retired, by the context's discard or replacement; and the
    # drop's letting go of the realm's loader, because a frame's finish
    # (os64_dom_depart_finish) has let go of it already, and the root's
    # drop is at its retire, after which no script runs before the engine
    # goes.
    ('mod-end-cancels', MODULES,
     '            m->net.cancel(m->net.opaque, mod->job);\n', '', MODS),
    # A frame's document.write during its parse writes into its own parser,
    # and into no other parser that is live: the page's while it arrives,
    # or another frame's.
    ('frame-write-into-its-parser', YONDER,
     '        if (c != NULL && c->load->parser != NULL && os64_html_parser_document(c->load->parser) == doc)',
     '        if (c != NULL && c->load->parser != NULL && os64_html_parser_document(c->load->parser) != doc)', CASES),
    ('frame-write-not-into-another-frame', YONDER,
     '        if (c != NULL && c->load->parser != NULL && os64_html_parser_document(c->load->parser) == doc)',
     '        if (c != NULL && c->load->parser != NULL && (os64_html_parser_document(c->load->parser) == doc || doc != NULL))',
     CASES),
    ('frame-write-not-into-the-arriving-page', YONDER,
     '    os64_html_parser_t *parser = g.stream.parser != NULL && os64_html_parser_document(g.stream.parser) == opaque',
     '    os64_html_parser_t *parser = g.stream.parser != NULL', CASES),
    # A frame's parse end owes its DOMContentLoaded, which waits for its
    # deferred scripts; a member made after the parse reads interactive.
    ('frame-parse-end-owes-loaded', YONDER,
     '        yonder_scripts_parse_ended(m);\n        c->frame_events_owed |= FRAME_OWES_DOM_LOADED;',
     '        yonder_scripts_parse_ended(m);', CASES),
    ('frame-loaded-waits-for-defer', YONDER,
     '    if (yonder_scripts_deferring(m) || yonder_scripts_pending(m) || yonder_frame_timer_next(f) <= c->frame_ended_ms)',
     '    if (yonder_scripts_pending(m) || yonder_frame_timer_next(f) <= c->frame_ended_ms)', CASES),
    ('frame-loaded-after-ready-scripts', YONDER,
     '    if (yonder_scripts_deferring(m) || yonder_scripts_pending(m) || yonder_frame_timer_next(f) <= c->frame_ended_ms)',
     '    if (yonder_scripts_deferring(m) || yonder_frame_timer_next(f) <= c->frame_ended_ms)', CASES),
    ('frame-loaded-after-due-timers', YONDER,
     '    if (yonder_scripts_deferring(m) || yonder_scripts_pending(m) || yonder_frame_timer_next(f) <= c->frame_ended_ms)',
     '    if (yonder_scripts_deferring(m) || yonder_scripts_pending(m))', CASES),
    # (The unheard turn's stop at a step that changes nothing has no
    # mutant: it bounds the turn's work, and the mark that stays up while
    # something is owed is what a case can see.)
    # What a document is owed goes with it when a navigation aborts it.
    # (The commit's own drop of FRAME_OWES_DOCUMENT has no mutant: a
    # navigation's start has dropped it already, so the commit finds none.)
    ('frame-navigation-drops-loaded-owed', YONDER,
     '        frame_owe(c, FRAME_OWES_ABORTED);\n    }\n'
     '    c->frame_events_owed &= (uint8_t)~FRAME_OWES_DOCUMENT;',
     '        frame_owe(c, FRAME_OWES_ABORTED);\n    }', CASES),
    # A javascript: address gives a frame that has had its load no other; at
    # the birth it holds that load, and owes it once the code has run.
    ('frame-javascript-loads-twice', YONDER,
     '        frame_js_ask(c, url, ask, birth && !heard);',
     '        frame_js_ask(c, url, ask, birth);', JS),
    ('frame-javascript-at-birth-hears-nothing', YONDER,
     '    if (held)\n        frame_js_birth_settled(c, true);',
     '    if (held)\n        frame_js_birth_settled(c, false);', JS),
    # A window made while a load awaits its head or a text body's first
    # bytes reads the shown document as parsed.
    ('frame-parsed-while-no-parser', YONDER,
     '    document->parsed = c->load == NULL || c->load->parser == NULL;',
     '    document->parsed = c->load == NULL || c->load->has_head == false;', CASES),
    ('frame-made-after-parse-interactive', SCRIPTS,
     '                 : document->parsed  ? OS64_DOM_INTERACTIVE',
     '                 : document->parsed  ? OS64_DOM_LOADING', CASES),
    # (What a frame's navigation does to its document's scripts is the
    # abort's: tools/test_frame_abort_mutants.py.)
    # A member's requests ask as its frame's origin (the origin table).
    ('frame-request-origin-table', YONDER,
     '    (void)script_requester(host, serial != 0 ? serial : 1, &origin);\n    // The document\'s own address, which',
     '    way_origin_of(yonder_scripts_url(host), serial != 0 ? serial : 1, &origin);\n    // The document\'s own address, which',
     CASES),
    # ... and not as its root: its requests and its cookies; its storage,
    # keyed by its binding's address.
    ('frame-asks-not-as-its-root', SCRIPTS,
     '        *origin = s->origin;\n    *address = requester_address(s);\n    return true;',
     '        way_origin_of(s->root->url, 0, origin);\n    *address = s->root->url;\n    return true;',
     CASES),
    ('frame-storage-not-its-roots', SCRIPTS,
     '    options->url = s->url;',
     '    options->url = s->frame != NULL ? s->root->url : s->url;', CASES),
    # C3a: A FRAME'S LOAD. Its parse's end owes its load step, which waits
    # for its DOMContentLoaded, its sheets and its own frames.
    ('frame-parse-end-owes-window-load', YONDER,
     '        frame_mark_at(c, OS64_DOM_TIMING_DOM_CONTENT_LOADED_END, interactive);\n    }\n    frame_owe(c, FRAME_OWES_LOAD);',
     '        frame_mark_at(c, OS64_DOM_TIMING_DOM_CONTENT_LOADED_END, interactive);\n    }', CASES),
    # THE COUNT IS TRUE BEFORE IT IS JUDGED: the iframes a frame's
    # document holds are born before its load step can be judged.
    ('frame-parse-over-judged-before-births', YONDER,
     '    frames_follow(c);\n    if (!c->frame_going && !page_root(c)->frames_departed)\n        frame_gather(c);',
     '    if (!c->frame_going && !page_root(c)->frames_departed)\n        frame_gather(c);', CASES),
    # EVERYTHING A FRAME'S LOAD WAITS FOR IS KNOWN BEFORE IT IS JUDGED: the
    # sheets a frame's document names are gathered at the end of its parse.
    ('frame-sheets-gathered-after-judgment', YONDER,
     '    frames_follow(c);\n    if (!c->frame_going && !page_root(c)->frames_departed)\n        frame_gather(c);\n',
     '    frames_follow(c);\n', CASES),
    # A HOLDER WITH A DEADLINE OFFERS IT WHILE IT HOLDS, and not after.
    ('frame-load-sheets-wake-missing', YONDER,
     '        if (frame_load_waits_on_sheets(p))\n'
     '            deadline_offer(&d, p->frame_sheets_due, PAST_TIMERS);\n',
     '        (void)frame_load_waits_on_sheets;\n', CASES),
    ('frame-load-sheets-wake-outlives-its-hold', YONDER,
     '        if (frame_load_waits_on_sheets(p))\n',
     '        if (p->frame_sheets_due != 0 || frame_load_waits_on_sheets(p))\n', CASES),
    # The schedule asks no time: whether the sheets' wait is over is the
    # judge's alone, and a deadline passed since the judge is still offered.
    ('frame-load-sheets-wake-asks-the-time', YONDER,
     '        if (frame_load_waits_on_sheets(p))\n',
     '        if (frame_load_waits_on_sheets(p) && planned < p->frame_sheets_due)\n', CASES),
    # While another holder holds the load, nothing is offered for the
    # sheets, so a past deadline is not offered pass after pass.
    ('frame-load-sheets-wake-beside-its-frames', YONDER,
     '           c->frames_loading == 0 && frame_sheets_out(c);',
     '           frame_sheets_out(c);', CASES),
    ('frame-load-waits-for-its-frames', YONDER,
     '    return c->frames_loading == 0 && !frame_sheets_coming(c, now);',
     '    return !frame_sheets_coming(c, now);', CASES),
    ('frame-load-waits-for-sheets', YONDER,
     '    return now < c->frame_sheets_due && frame_sheets_out(c);',
     '    return now < c->frame_sheets_due && frame_sheets_out(c) && false;', CASES),
    # A judge at or after the sheets' deadline never answers "held".
    ('frame-sheets-wait-bounded', YONDER,
     '    return now < c->frame_sheets_due && frame_sheets_out(c);',
     '    return (void)now, frame_sheets_out(c);', CASES),
    # Its load step owes its iframe's load; a refusal or a failure owes it
    # too, and the starting blank of an iframe whose src is javascript:
    # (a born blank's is libdom's: test_frame_birth_mutants.py).
    ('frame-load-owes-element-load', YONDER,
     '        return false;\n    }\n    frame_owe(c, FRAME_OWES_ELEMENT_LOAD);\n    if (c->frame_host == NULL',
     '        return false;\n    }\n    if (c->frame_host == NULL', CASES),
    ('frame-fails-owes-element-load', YONDER,
     '    c->frame_failed = true;\n    if (heard)\n        frame_count_leave(c, FRAME_LEAVES_LOADED);\n    else\n'
     '        frame_owe(c, FRAME_OWES_ELEMENT_LOAD);',
     '    c->frame_failed = true;\n    if (heard)\n        frame_count_leave(c, FRAME_LEAVES_LOADED);', CASES),
    ('frame-starting-blank-owes-element-load', YONDER,
     '            else\n                frame_owe(c, FRAME_OWES_ELEMENT_LOAD);\n        } else if (frame_blank(c, NULL, NULL, policies, word)) {',
     '        } else if (frame_blank(c, NULL, NULL, policies, word)) {', CASES),
    ('frame-blank-commit-owes-load', YONDER,
     '        } else if (frame_blank(c, NULL, NULL, policies, word)) {\n            frame_owe(c, FRAME_OWES_LOAD);',
     '        } else if (frame_blank(c, NULL, NULL, policies, word)) {\n            frame_owe(c, 0);', CASES),
    # WHAT IS OWED IS OWED ONCE PER EVENT: two element loads owed before
    # the first is heard are heard twice.
    ('frame-element-loads-one-bit', YONDER,
     '{\n    if (c->frame_element_loads <= 1) {',
     '{\n    if (true) {', CASES),
    # The iframe's load is the parent's. (Its guard for a frame no longer
    # in the document has no mutant: a pass runs one task and then the
    # frames' turn, which marks such a frame going and frees it, so no
    # loop of today's reaches the guard; it stays for a turn that might.)
    ('frame-element-load-in-the-frame', YONDER,
     '    if (p->parent == NULL) {\n        // A root',
     '    if (p->parent == (void *)1) {\n        // A root', CASES),
    # THE COUNT: a frame joins before its parent's load, leaves by its
    # iframe's load unless loading again, by its departure and by the wait.
    ('frame-count-no-join', YONDER,
     '    frame_abort(c);\n    frame_count_join(c);\n    timing_start_at(&c->frame_next, NAV_GO, at_us);',
     '    frame_abort(c);\n    (void)frame_count_join;\n    timing_start_at(&c->frame_next, NAV_GO, at_us);', CASES),
    ('frame-count-joins-after-load', YONDER,
     '    if (c->frame_counted || p->load_begun)\n        return;\n    c->frame_counted = true;',
     '    if (c->frame_counted)\n        return;\n    c->frame_counted = true;', CASES),
    # The count is the tree's: a frame born before any host is counted.
    ('frame-count-needs-a-host', YONDER,
     '    if (c->frame_counted || p->load_begun)\n        return;\n    c->frame_counted = true;',
     '    if (c->frame_counted || p->load_begun || page_scripts(page_root(p)) == NULL)\n        return;\n'
     '    c->frame_counted = true;', CASES),
    ('frame-count-owed-load-holds-births', YONDER,
     'static void page_load_owe(Page *p)\n{\n    p->load_begun = true;',
     'static void page_load_owe(Page *p)\n{', CASES),
    ('frame-count-leaves-while-loading-again', YONDER,
     '    if (c->load == NULL && (c->frame_events_owed & FRAME_OWES_DOCUMENT) == 0 && !frame_js_holds(c))\n'
     '        frame_count_leave(c, FRAME_LEAVES_LOADED);\n    // A frame whose iframe',
     '    if (true)\n        frame_count_leave(c, FRAME_LEAVES_LOADED);\n    // A frame whose iframe', CASES),
    # The count goes with the frames when a page moves (the stream's page
    # becomes the shown one).
    ('frame-count-stays-on-the-stream', YONDER,
     '    to->frames_loading = from->frames_loading;\n', '', CASES),
    # The wait's deadline wakes the loop.
    ('frame-wait-deadline-wakes-nobody', YONDER,
     '        deadline_offer(&d, p->frames_wait_due != 0 ? p->frames_wait_due : YONDER_NEVER, PAST_TIMERS);\n',
     '', CASES),
    # A departure leaves when the frame is marked going. (page_child_free's
    # own leave has no mutant: a frame it frees whose parent lives on was
    # marked going first, and a parent freed with it is zeroed, so no case
    # can see the count it keeps.)
    ('frame-count-departure-keeps', YONDER,
     'static void frames_going(Page *c, bool removed)\n{\n    frame_count_leave(c, FRAME_LEAVES_DEPARTED);',
     'static void frames_going(Page *c, bool removed)\n{', CASES),
    ('frame-count-last-owes-root-load', YONDER,
     '        p->frames_wait_set = 0;\n        page_load_owe(p);',
     '        p->frames_wait_set = 0;\n        (void)page_load_owe;', CASES),
    # A DEADLINE EXISTS ONLY WHILE ITS WAIT IS ON: the count reaching zero
    # ends it, and so does the page departing.
    ('frame-wait-outlives-its-count', YONDER,
     '    if (p->frames_loading != 0)\n        return;\n    p->frames_wait_due = 0;\n',
     '    if (p->frames_loading != 0)\n        return;\n', CASES),
    ('frame-wait-outlives-departure', YONDER,
     '    frames_wait_end(&g.page);\n', '    (void)frames_wait_end;\n', CASES),
    # A COUNT REACHING ZERO MAKES SOMEBODY LOOK AGAIN, in a heard tree and
    # in one nobody hears.
    ('frame-count-zero-rings-nobody', YONDER,
     '    if (frames_heard(page_root(p)))\n        s_frames_look = true;',
     '    if (frames_heard(page_root(p)))\n        (void)s_frames_look;', CASES),
    # THE STEPS NOBODY HEARS (Codex 1): done in the frames' turn while the
    # root's mark is up, the mark taken down when nothing is left, and put
    # up when a host goes.
    ('frame-unheard-steps-never-run', YONDER,
     '        if (root->frames_owed)\n            frames_unheard_turn(root);',
     '        if (false)\n            frames_unheard_turn(root);', CASES),
    ('frame-unheard-mark-stays-up', YONDER,
     '    root->frames_owed = left;', '    root->frames_owed = true;', CASES),
    ('frame-host-gone-marks-nothing', YONDER,
     '        if (s_frames_hosts_moved && root->first_child != NULL && !frames_heard(root))',
     '        if (false && root->first_child != NULL && !frames_heard(root))', CASES),
    ('frame-element-load-survives-navigation', YONDER,
     '#define FRAME_OWES_DOCUMENT     (FRAME_OWES_DOM_LOADED | FRAME_OWES_LOAD | FRAME_OWES_RELEASE)',
     '#define FRAME_OWES_DOCUMENT     (FRAME_OWES_DOM_LOADED | FRAME_OWES_LOAD | FRAME_OWES_RELEASE | FRAME_OWES_ELEMENT_LOAD)', CASES),
    # THE ROOT: inline with nothing loading; else it waits, bounded.
    ('root-load-waits-for-no-frame', YONDER,
     '    if (g.page.frames_loading > 0)\n        frames_wait_begin(',
     '    if (g.page.frames_loading >= 0)\n        frames_wait_begin(', CASES),
    ('root-load-never-waits', YONDER,
     '    if (g.page.frames_loading > 0)\n        frames_wait_begin(',
     '    if (g.page.frames_loading > 999)\n        frames_wait_begin(', CASES),
    ('root-wait-unbounded', YONDER,
     '    if ((c->frame_events_owed & FRAME_HOLDS_WAIT) && frame_wait_over(c, now))\n        frames_wait_run_out(',
     '    if (false)\n        frames_wait_run_out(', CASES),
    ('root-wait-a-millisecond-early', YONDER,
     '    return c->parent->frames_wait_due != 0 && c->parent->frames_wait_due <= now;',
     '    return c->parent->frames_wait_due != 0 && c->parent->frames_wait_due <= now + 1;', CASES),
    ('root-wait-forgets-late-joiners', YONDER,
     '    if (p->frames_wait_due != 0) {\n        c->frame_events_owed |= FRAME_HOLDS_WAIT;',
     '    if (p->frames_wait_due != 0) {', CASES),
    # THE RECORD: the frames line, and which frames held the wait.
    ('record-no-frames-line', YONDER,
     '    diag_referrer_policy(p);\n    diag_frames(p);',
     '    diag_referrer_policy(p);', CASES),
    ('record-departure-after-frames-go', YONDER,
     '        yonder_scripts_depart(p->scripts);\n        diag_frames(p);',
     '        yonder_scripts_depart(p->scripts);', CASES),
    ('record-zeroed-with-no-frame', YONDER,
     '    if (p->diag == NULL || p->first_child == NULL)\n        return;\n    uint32_t loaded',
     '    if (p->diag == NULL)\n        return;\n    uint32_t loaded', CASES),
    ('record-forgets-the-held', YONDER,
     '    c->frame_held = why == FRAME_LEAVES_WAIT_RAN_OUT;',
     '    c->frame_held = why == (frame_leaves_t)99;', CASES),
    # A member made after the load has begun reads complete.
    ('frame-made-after-load-complete', SCRIPTS,
     '                 : document->loaded  ? OS64_DOM_COMPLETE\n',
     '', CASES),
    # An iframe's load the root cannot hear runs no task.
    ('element-load-unheard-takes-a-turn', YONDER,
     '        if (yonder_scripts_alive(host) && yonder_scripts_listens(host, "load")) {',
     '        if (yonder_scripts_alive(host)) {', CASES),

    # A FRAME'S NAVIGATIONS (F.7.22's as-built paragraph). The policy: a
    # target of the source's origin, or under a document of it, is allowed.
    ('nav-familiar-by-origin', SCRIPTS,
     '        familiar = source != NULL && h != NULL && way_origin_same(&h->origin, &source->origin);',
     '        familiar = source != NULL && h != NULL && h == source;', NAV),
    ('nav-familiar-climbs-ancestors', SCRIPTS,
     'c != NULL && !familiar; c = os64_dom_context_parent(c)) {',
     'c != NULL && !familiar; c = NULL) {', NAV),
    # The top page, of another origin, only with the source's activation.
    ('nav-top-needs-activation', SCRIPTS,
     '        return activated || (word != 0 && !(word & WAY_SANDBOX_TOP)) ? YONDER_NAV_ALLOWED',
     '        return true ? YONDER_NAV_ALLOWED', NAV),
    ('nav-top-allowed-with-activation', SCRIPTS,
     '        return activated || (word != 0 && !(word & WAY_SANDBOX_TOP)) ? YONDER_NAV_ALLOWED',
     '        return false ? YONDER_NAV_ALLOWED', NAV),
    ('nav-unfamiliar-refused', SCRIPTS,
     '    return YONDER_NAV_NOT_FAMILIAR;',
     '    return YONDER_NAV_ALLOWED;', NAV),
    # A refusal is one counted line on the record.
    ('nav-refusal-said', SCRIPTS,
     '    yonder_diag_failed(s->options.diag, "navigation", yonder_nav_refusal(verdict));',
     '    (void)yonder_nav_refusal(verdict);', NAV),
    # The snapshot: the source's activation, the target's loaded.
    ('nav-snapshot-activation', SCRIPTS,
     '    out->transient_activation = yonder_scripts_activation_transient(from);',
     '    out->transient_activation = false;', NAV),
    ('nav-snapshot-target-loaded', SCRIPTS,
     '    out->target_loaded = s->options.navigation_loaded == NULL ||',
     '    out->target_loaded = true ||', NAV),
    ('nav-take-keeps-replace', SCRIPTS,
     '    out->replace = r->kind == OS64_DOM_NAVIGATE_REPLACE;',
     '    out->replace = false;', NAV),
    # An accepted ask marks the root; the frames' turn walks only then, and
    # clears the mark.
    ('nav-accepted-marks-root', SCRIPTS,
     '        s->navs_owed = true;\n', '', NAV),
    ('nav-turn-walks-only-when-marked', YONDER,
     '        if (s_pages_followed > 0 || yonder_scripts_navigations_owed(page_scripts(root)))',
     '        if (root != NULL)', NAV),
    ('nav-walk-clears-the-mark', YONDER,
     '    yonder_scripts_navigations_clear(host);\n', '', NAV),
    # The door: a fragment in a frame is no load, and owes a hashchange.
    ('nav-frame-fragment-no-load', YONDER,
     '        if (!posts && page_place(p, url))',
     '        if (!posts && page_place(p, url) && false)', NAV),
    ('nav-frame-hashchange-owed', YONDER,
     '        frame_hashchange_owe(c, old);\n', '        (void)frame_hashchange_owe;\n', NAV),
    # A frame's reload is a load, whatever fragment its address has.
    ('nav-frame-reload-is-a-load', YONDER,
     '        frame_navigate_to(p, again, &ask, ask.at_us, ask.policies, frame_ask_pressed(&ask));',
     '        page_navigate(p, again, &ask);', NAV),
    # javascript: in a frame runs for its own origin alone.
    ('nav-frame-javascript-any-origin', YONDER,
     '        if (!way_origin_same(&asker, &own)) {\n            yonder_diag_failed(',
     '        if (false && !way_origin_same(&asker, &own)) {\n            yonder_diag_failed(', JS),
    # The request is from the source: its Referer and initiator, kept at
    # the commit for document.referrer.
    ('nav-request-from-source', YONDER,
     '    Referrer referrer = ask != NULL && ask->from != NULL ? (Referrer){ask->from, ask->policy}\n',
     '    Referrer referrer = ask != NULL && ask->from != NULL ? page_referrer(c->parent)\n', NAV),
    ('nav-commit-keeps-asker', YONDER,
     '    if (asked != NULL || load != NULL) {\n        char referrer[OS64_FETCH_URL_MAX];\n',
     '    if (asked != NULL) {\n        char referrer[OS64_FETCH_URL_MAX];\n', NAV),
    ('nav-referrer-from-asker', YONDER,
     '    if (c->frame_referrer != NULL) {\n        os64_strcopy(out, cap, c->frame_referrer);\n',
     '    if (c->frame_referrer != NULL) {\n        os64_strcopy(out, cap, page_referrer_address(c->parent));\n', NAV),
    # Activation spares a page not yet loaded its entry.
    ('nav-activation-pushes', YONDER,
     '    return p != NULL && !p->loaded && !activated;',
     '    (void)activated;\n    return p != NULL && !p->loaded;', NAV),
    ('nav-root-asks-activation', YONDER,
     'page_navigation_replaces(p, yonder_scripts_activation_transient(host))',
     'page_navigation_replaces(p, false)', NAV),
    # A REQUEST OUTLIVES ITS SOURCE (#867's third review): the take checks
    # the target alone, the source's address and origin are recorded at
    # the ask and travel with the request to its perform.
    ('nav-request-outlives-source', NAVAUTH,
     '    request->source = request->entry = NULL;\n',
     '    if (!navigation_current(request)) { outcome->status=OS64_JS_BAD_ARGUMENT;return false; }\n'
     '    request->source = request->entry = NULL;\n', NAV),
    ('nav-source-address-travels', SCRIPTS,
     '    os64_strcopy(out->from, sizeof(out->from), r->snapshot.source_url);',
     '    os64_strcopy(out->from, sizeof(out->from), r->url);', NAV),
    ('nav-source-origin-travels', SCRIPTS,
     '    out->origin = r->snapshot.source_origin;',
     '    out->origin = (way_origin_t){.opaque = true};', NAV),
    ('nav-source-recorded-at-ask', YONDER,
     '    return os64_strcopy(out->source_url, sizeof(out->source_url), page_referrer_address(p)) < sizeof(out->source_url);',
     '    return os64_strcopy(out->source_url, sizeof(out->source_url), page_referrer_address(page_root(p))) <\n'
     '           sizeof(out->source_url);',
     NAV),
    ('nav-source-origin-recorded-at-ask', YONDER,
     '    (void)yonder_scripts_origin(source, &out->source_origin);\n',
     '    page_origin(page_root(p), &out->source_origin);\n', NAV),
    # A frame's replace() of the page's fragment pushes no entry.
    ('nav-fragment-replace-asked', YONDER,
     'nav->replace, .replace_asked = nav->action == OS64_DOM_FRAME_NAV_REPLACE,\n',
     'nav->replace, .replace_asked = false,\n', NAV),
    # The initiator is the asker's origin, handed down.
    ('nav-initiator-handed-down', YONDER,
     '    if (initiator != NULL)\n        from = *initiator;\n    else\n        way_origin_of(referrer.page, 0, &from);',
     '    (void)initiator;\n    way_origin_of(referrer.page, 0, &from);', NAV),
    # An empty fragment is the top, owed like any other.
    ('nav-empty-fragment-owed', YONDER,
     '                  url + before_fragment(url) + 1);\n    if (c->frame_fragment_owed)\n        frame_targeted(c);',
     '                  url + before_fragment(url) + 1);\n'
     "    c->frame_fragment_owed = c->frame_fragment_owed && url[before_fragment(url) + 1] != '\\0';\n"
     '    if (c->frame_fragment_owed)\n        frame_targeted(c);', NAV),
    # The cold read. Activation is a document's: a commit ends a touch.
    ('nav-commit-ends-touch', YONDER,
     '    c->touched = false;\n    c->touched_us = -1;\n', '', NAV),
    # The asks of one task: frames walked until none is left.
    ('nav-walk-until-none', YONDER,
     '    while (frames_navigation_in(root, host, root, &nav)) {\n    }\n    if (top_owed)',
     '    for (int32_t rounds = 0; rounds <= root->frames_count; rounds++)\n'
     '        if (!frames_navigation_in(root, host, root, &nav))\n'
     '            break;\n    if (top_owed)', NAV),
    # The activation's window and owner.
    ('nav-activation-window', SCRIPTS,
     '    return s != NULL && s->activated_us >= 0 && yonder_now_us() - s->activated_us <= YONDER_ACTIVATION_US;',
     '    return s != NULL && s->activated_us >= 0;', NAV),
    ('nav-activation-is-the-sources', SCRIPTS,
     '    out->transient_activation = yonder_scripts_activation_transient(from);',
     '    out->transient_activation = yonder_scripts_activation_transient(from) || yonder_scripts_activation_transient(s);',
     NAV),
    # The climb goes past the target's parent.
    ('nav-familiar-climbs-past-one', SCRIPTS,
     'c != NULL && !familiar; c = os64_dom_context_parent(c)) {',
     'c != NULL && !familiar && (c == r->target_context || c == os64_dom_context_parent(r->target_context));\n'
     '         c = os64_dom_context_parent(c)) {', NAV),
    # A commit lets an owed hashchange go: the mark, and the events.
    ('nav-commit-drops-hashchange', YONDER,
     '    c->frame_events_owed &= (uint8_t)~(FRAME_OWES_DOCUMENT | FRAME_OWES_HASHCHANGE | FRAME_OWES_ABORTED);\n'
     '    c->frame_load_muted = c->frame_load_unheard = false;\n    page_session_free(c);',
     '    c->frame_events_owed &= (uint8_t)~(FRAME_OWES_DOCUMENT | FRAME_OWES_ABORTED);\n'
     '    c->frame_load_muted = c->frame_load_unheard = false;\n    page_session_free(c);', NAV),
    ('nav-commit-drops-the-events', YONDER,
     '    c->frame_events_owed &= (uint8_t)~(FRAME_OWES_DOCUMENT | FRAME_OWES_HASHCHANGE | FRAME_OWES_ABORTED);\n'
     '    c->frame_load_muted = c->frame_load_unheard = false;\n    page_session_free(c);',
     '    c->frame_events_owed &= (uint8_t)~(FRAME_OWES_DOCUMENT | FRAME_OWES_ABORTED);\n'
     '    c->frame_load_muted = c->frame_load_unheard = false;', NAV),
    # For one context one navigation waits, the last asked, whichever door
    # (#867's second review): a root's own ask lets the context's request
    # go; an accepted request lets the root's own ask and a frame's src
    # mark go; following a src mark lets the frame's request go.
    ('nav-own-ask-keeps-the-request', WINDOW,
     '    if (kind != OS64_DOM_NAVIGATE_NONE) d_navigation_cancel(dom->browsing_context);',
     '', NAV),
    ('nav-request-keeps-the-own-ask', NAVAUTH,
     '    else if (context->active) d_navigate(context->active, OS64_DOM_NAVIGATE_NONE, NULL, 0);\n',
     '', NAV),
    ('nav-request-keeps-the-src-mark', NAVAUTH, '    if (context->parent) d_frame_unmark(context);\n',
     '    if (context->parent) (void)0;\n', NAV),
    ('nav-src-keeps-the-request', YONDER,
     '                    os64_dom_context_navigation_cancel(yonder_frame_context(c->frame_host));\n',
     '', NAV),
    # A frame's document.all is made in the frame's realm whichever side
    # reads it first, and so is the collection a shared name answers.
    ('all-made-in-the-frame-realm', ALL_C,
     '    ctx = os64_js_query_realm_context(&dom->query, dom->realm);\n    if (ctx == NULL) {',
     '    ctx = caller;\n    if (ctx == NULL) {', ALLF),
    ('all-name-answered-in-the-frame-realm', ALL_C,
     '    ctx = own;\n', '    (void)own;\n', ALLF),
    # An inheriting document's fallback base is its creator's base, handed
    # at admission and at each commit, which its binding and its scripts'
    # addresses resolve against; a document at an address of its own
    # resolves against that address once its member is renewed.
    ('base-not-handed', YONDER,
     '    document->base = based && page_base_address(c, text->base, sizeof(text->base)) ? text->base : NULL;\n',
     '    document->base = based ? NULL : NULL;\n', MODS),
    ('base-member-fallback-is-address', SCRIPTS,
     '    return s->base != NULL ? s->base : s->url;\n', '    return s->url;\n', MODS),
    ('base-binding-not-handed', SCRIPTS, '    options->base_url = s->base;\n', '', LOAD),
    ('base-script-src-by-address', SCRIPTS,
     '        !os64_dom_resolve(s->doc, fallback_base(s), src->value, url, sizeof(url)))',
     '        !os64_dom_resolve(s->doc, s->url, src->value, url, sizeof(url)))', MODS),
    ('base-module-base-by-address', SCRIPTS,
     '    return os64_page_base_in(s->doc, fallback_base(s), out, cap);\n',
     '    return os64_page_base_in(s->doc, s->url, out, cap);\n', MODS),
    ('base-module-src-by-address', SCRIPTS,
     "os64_page_resolve_in_alloc(s->doc, fallback_base(s), src->value) : NULL;",
     "os64_page_resolve_in_alloc(s->doc, s->url, src->value) : NULL;", MODS),
    ('base-import-map-by-address', SCRIPTS,
     '    else if (!os64_page_base_in(s->doc, fallback_base(s), base, sizeof(base)) || (it->base = keep(base)) == NULL)',
     '    else if (!os64_page_base_in(s->doc, s->url, base, sizeof(base)) || (it->base = keep(base)) == NULL)', MODS),
    ('base-renewal-keeps-the-old', SCRIPTS,
     '    os64_free(m->base);\n    m->base = base;\n', '    os64_free(base);\n', KEPT),
    # A srcdoc frame (F.12.3): born as any frame, its attribute winning
    # over src, copied when asked, loaded with no trip, parsed as an iframe
    # srcdoc document, committed inheriting its parent's origin, base,
    # cookie address and (judged against about:srcdoc) referrer, kept as
    # one that inherits, and reloaded from its attribute.
    ('srcdoc-refused-a-page', YONDER,
     '    return n->kind == OS64_HTML_ELEMENT && n->ns == OS64_HTML_NS_HTML && n->tag == OS64_HTML_TAG_IFRAME;',
     '    return n->kind == OS64_HTML_ELEMENT && n->ns == OS64_HTML_NS_HTML && n->tag == OS64_HTML_TAG_IFRAME &&\n'
     '           os64_html_attr(n, "srcdoc") == NULL;', SRCDOC),
    ('srcdoc-loses-to-src', YONDER,
     '    const os64_html_attr_t *srcdoc = address == NULL ? os64_html_attr_ns(c->frame, NULL, "srcdoc") : NULL;',
     '    const os64_html_attr_t *srcdoc = address == NULL && os64_html_attr(c->frame, "src") == NULL\n'
     '                                         ? os64_html_attr_ns(c->frame, NULL, "srcdoc") : NULL;', SRCDOC),
    ('srcdoc-bytes-not-copied', YONDER,
     '    l->bytes = bytes;\n    l->bytes_len = srcdoc_len;',
     '    os64_free(bytes);\n    l->bytes = srcdoc != NULL ? (uint8_t *)srcdoc->value : NULL;\n    l->bytes_len = srcdoc_len;',
     SRCDOC),
    ('srcdoc-empty-copy-fails', YONDER,
     '    if (l == NULL || (srcdoc_len != 0 && bytes == NULL)) {',
     '    if (l == NULL || (verdict == WAY_FRAME_SRCDOC && bytes == NULL)) {', SRCDOC),
    ('srcdoc-load-takes-a-trip', YONDER,
     '    if (l->srcdoc || l->local || l->memory) {', '    if (l->local || l->memory) {', SRCDOC),
    ('srcdoc-quirks-not-asked', YONDER, '    opt.srcdoc = l->srcdoc;', '    opt.srcdoc = false;', SRCDOC),
    ('srcdoc-commit-not-inheriting', YONDER,
     "l->head.url, l->srcdoc ? NULL : &origin, &l->head, NULL, kNoPolicies,",
     "l->head.url, &origin, &l->head, NULL, kNoPolicies,", SRCDOC),
    ('srcdoc-commit-facts-forget', YONDER,
     '    c->frame_srcdoc = load != NULL && load->srcdoc;', '    c->frame_srcdoc = false;',
     SRCDOC),
    ('srcdoc-referrer-whole', YONDER,
     '(Referrer){l->referrer, l->policy}, l->srcdoc ? "about:srcdoc" : l->url,',
     '(Referrer){l->referrer, l->srcdoc ? WAY_POLICY_UNSAFE_URL : l->policy}, l->srcdoc ? "about:srcdoc" : l->url,',
     SRCDOC),
    ('srcdoc-reload-by-address', YONDER,
     '        if (p->frame_srcdoc && os64_html_attr_ns(p->frame, NULL, "srcdoc") != NULL) {',
     '        if (false && os64_html_attr_ns(p->frame, NULL, "srcdoc") != NULL) {', SRCDOC),
    ('srcdoc-kept-own-origin', YONDER,
     'os64_html_parser_t *parser = frame_keep(c, &opt, l->srcdoc ? NULL : &origin, &why);',
     'os64_html_parser_t *parser = frame_keep(c, &opt, &origin, &why);', SRCDOC),
    ('srcdoc-keep-arrival-origin-unbound', SCRIPTS,
     '    own.origin = keep_origin(f, arrival->origin);\n',
     '    own.origin = arrival->origin;\n', SRCDOC),
    ('srcdoc-kept-base-not-inherited', YONDER,
     '    bool based = l->srcdoc && parent_doc != NULL',
     '    bool based = false && parent_doc != NULL', SRCDOC),
    ('srcdoc-kept-renew-drops-requester', SCRIPTS,
     '    if (!inherits) {\n        os64_free(m->requester);',
     '    if (inherits || !inherits) {\n        os64_free(m->requester);', SRCDOC),
    # A srcdoc load's step spends no turn of the frames' loads, and the
    # born about:blank reads "complete" whatever load is queued behind it.
    ('srcdoc-step-spends-the-turn', YONDER,
     '        spent = !in_memory;\n',
     '        spent = in_memory || true;\n', EVENTS),
    ('born-blank-reads-interactive', YONDER,
     '    document->loaded = c->load_begun || !c->frame_navigated || c->frame_aborted;\n',
     '    document->loaded = c->load_begun || c->frame_aborted;\n', EVENTS),
    # An about:blank a script asks a frame for is the asker's document, in
    # a new window: its origin, its encryption, its base at the ask, its
    # referrer the asker's origin, its cookies its parent's address's and
    # none while its origin is not that address's.
    ('blank-asked-keeps-the-born', YONDER,
     '        if (address != NULL && ask != NULL && ask->from != NULL) {\n',
     '        if (false && address != NULL && ask != NULL && ask->from != NULL) {\n', BLANK),
    ('blank-asked-of-parents-origin', YONDER,
     '    if (asked != NULL)\n        origin = asked->origin->opaque && asked->origin->file ? &fresh : asked->origin;\n',
     '    if (false)\n        origin = asked->origin->opaque && asked->origin->file ? &fresh : asked->origin;\n', BLANK),
    ('blank-asked-base-dropped', YONDER,
     '    if (asked != NULL && asked->base != NULL)\n        c->frame_base = text_copy(asked->base);\n',
     '    if (false)\n        c->frame_base = text_copy(asked->base);\n', BLANK),
    ('blank-asked-not-based', YONDER,
     '    bool based = c->frame_inherits || c->frame_asked || c->frame_base != NULL;\n',
     '    bool based = c->frame_inherits;\n', BLANK),
    ('blank-referrer-whole-address', YONDER,
     '(Referrer){asked->from, asked->policy}, "about:blank",',
     '(Referrer){asked->from, WAY_POLICY_UNSAFE_URL}, "about:blank",', BLANK),
    ('blank-cookies-of-own-address', YONDER,
     '    document->cookies_of_holder = c->frame_asked || c->frame_holders_cookies;\n',
     '    document->cookies_of_holder = false;\n', BLANK),
    ('blank-cookies-across-origins', YONDER,
     '    return way_origin_same(&origin, &own) ? address : NULL;\n',
     '    return address;\n', BLANK),
    ('blank-encryption-of-head', YONDER,
     '    c->encrypted = asked != NULL ? asked->encrypted : head != NULL && head->encrypted;\n',
     '    c->encrypted = head != NULL && head->encrypted;\n', BLANK),
    ('blank-source-encryption-unread', YONDER,
     '    out->source_encrypted = page_encrypted(p);\n',
     '    out->source_encrypted = false;\n', BLANK),
    ('blank-snapshot-base-dropped', SCRIPTS,
     '    os64_strcopy(out->base, sizeof(out->base), r->snapshot.source_base);\n',
     '    out->base[0] = \'\\0\';\n', BLANK),
    ('blank-snapshot-encryption-dropped', SCRIPTS,
     '    out->encrypted = r->snapshot.source_encrypted;\n',
     '    out->encrypted = false;\n', BLANK),
    ('blank-base-read-live', YONDER,
     '    const char *own = top->frame_base != NULL ? top->frame_base : page_address(top, &have);\n',
     '    const char *own = page_address(top, &have);\n', BLANK),
    # An opaque asker's blank is its origin as bound: the snapshot records
    # the binding's token, and the commit binds a tokened origin as it is.
    ('blank-asker-origin-untokened', YONDER,
     '    (void)yonder_scripts_origin(source, &out->source_origin);\n',
     '    page_origin(p, &out->source_origin);\n', BLANK),
    ('blank-opaque-reminted', SCRIPTS,
     '    return !out->opaque || out->id != 0 || os64_dom_cluster_opaque_origin_for(',
     '    return !out->opaque || os64_dom_cluster_opaque_origin_for(', BLANK),
    ('blank-file-ask-keeps-asker', YONDER,
     '        origin = asked->origin->opaque && asked->origin->file ? &fresh : asked->origin;\n',
     '        origin = asked->origin != NULL ? asked->origin : &fresh;\n', BLANK),
    # An iframe's sandbox (F3.3b): the word is the attribute when the
    # navigation is performed ORed with the parent's, taken once; the origin bit makes every commit and
    # the binding opaque, keeps no born window and names no Referer; the
    # scripts bit runs none of the document's own; the verdict, window.open
    # and autofocus read it.
    ('sandbox-snapshot-drops-parent', YONDER,
     '    return way_sandbox_document(parent->sandbox,',
     '    return way_sandbox_document(((void)parent, 0),', SANDBOX),
    ('sandbox-reread-at-commit', YONDER,
     '    c->sandbox = word;\n    way_csp_list_t *csp = way_csp_hold(',
     '    c->sandbox = frame_sandbox_snapshot(c);\n    way_csp_list_t *csp = way_csp_hold(', SANDBOX),
    ('sandbox-commit-keeps-tuple', YONDER,
     '    if (word & WAY_SANDBOX_ORIGIN)\n        c->frame_origin = (way_origin_t){.opaque = true};\n    else if',
     '    if (word & 0)\n        c->frame_origin = (way_origin_t){.opaque = true};\n    else if', SANDBOX),
    ('sandbox-birth-keeps-tuple', YONDER,
     '    if (child->sandbox & WAY_SANDBOX_ORIGIN)\n        child->frame_origin',
     '    if (child->sandbox & 0)\n        child->frame_origin', SANDBOX),
    ('sandbox-bound-origin-inherits', YONDER,
     '    return c->frame_inherits && !(c->sandbox & WAY_SANDBOX_ORIGIN) ? NULL : &c->frame_origin;',
     '    return c->frame_inherits ? NULL : &c->frame_origin;', SANDBOX),
    ('sandbox-keep-asked-opaque', YONDER,
     '    if (!c->frame_keepable || !c->frame_doc_cluster || l->javascript || (l->sandbox & WAY_SANDBOX_ORIGIN) ||',
     '    if (!c->frame_keepable || !c->frame_doc_cluster || l->javascript ||', SANDBOX),
    ('sandbox-parse-runs-scripts', YONDER,
     '    return c->scripting && !(word & WAY_SANDBOX_SCRIPTS);',
     '    return (void)word, c->scripting;', SANDBOX),
    # frame_stop's first test, frame_runs_own_scripts(c, c->sandbox), has
    # no mutant: frame_stop is asked only of a parser that stopped at a
    # script, libhtml's script_done records none for a parser made with
    # scripting off, and every frame parser is made with
    # frame_runs_own_scripts for the word its commit makes c->sandbox
    # (frame_open, frame_blank, frame_reopen_prepare), so the test is never
    # false where it is asked. Nor has scripts.c's sandbox_refuses_script:
    # a parser stop reaches it only through frame_stop or the root's
    # stream_stop (a top-level document has no sandbox word), and libdom's
    # d_script_connected marks a script connected in a document whose word
    # refuses scripts and never offers it to options.script_connected,
    # reading the word the member hands it (options->sandbox), so the
    # guard never decides. The rule's cases are the sandbox suite's.
    ('sandbox-member-word-dropped', SCRIPTS,
     '    m->options.sandbox = document != NULL ? document->sandbox : 0;\n'
     '    m->options.policies = document != NULL ? way_csp_hold(document->policies) : NULL;\n'
     '    m->options.referrer_policy = document != NULL ? document->referrer_policy : WAY_POLICY_UNSAID;\n'
     '    m->options.policies_asked = document != NULL && document->policies_asked;\n'
     '    m->options.response_status = document != NULL ? document->response_status : 0;\n'
     '    m->options.last_modified = document != NULL ? document->last_modified : 0;\n'
     '    m->readiness = document == NULL',
     '    m->options.sandbox = 0;\n'
     '    m->options.policies = document != NULL ? way_csp_hold(document->policies) : NULL;\n'
     '    m->options.referrer_policy = document != NULL ? document->referrer_policy : WAY_POLICY_UNSAID;\n'
     '    m->options.policies_asked = document != NULL && document->policies_asked;\n'
     '    m->options.response_status = document != NULL ? document->response_status : 0;\n'
     '    m->options.last_modified = document != NULL ? document->last_modified : 0;\n'
     '    m->readiness = document == NULL', SANDBOX),
    ('sandbox-verdict-ignores-gate', SCRIPTS,
     '    if (!yonder_sandbox_lets_navigate(word, to, activated))\n        return YONDER_NAV_SANDBOXED;',
     '    if (!yonder_sandbox_lets_navigate(word, to, activated) && false)\n        return YONDER_NAV_SANDBOXED;', SANDBOX),
    ('sandbox-gate-lets-siblings', SCRIPTS,
     '    yonder_nav_to_t to = YONDER_NAV_OTHER;\n    if (r->target_context == r->source_context)',
     '    yonder_nav_to_t to = YONDER_NAV_DESCENDANT;\n    if (r->target_context == r->source_context)', SANDBOX),
    ('sandbox-top-token-ignored', SCRIPTS,
     '(word != 0 && !(word & WAY_SANDBOX_TOP)) ? YONDER_NAV_ALLOWED',
     '(word != 0 && !(word & WAY_SANDBOX_TOP) && false) ? YONDER_NAV_ALLOWED', SANDBOX),
    ('sandbox-popups-not-read', YONDER,
     '    if (p->sandbox & (WAY_SANDBOX_AUXILIARY | WAY_SANDBOX_PROPAGATES)) {',
     '    if (p->sandbox & WAY_SANDBOX_PROPAGATES) {', SANDBOX),
    ('sandbox-popups-alone-open', YONDER,
     '    if (p->sandbox & (WAY_SANDBOX_AUXILIARY | WAY_SANDBOX_PROPAGATES)) {',
     '    if (p->sandbox & WAY_SANDBOX_AUXILIARY) {', SANDBOX),
    ('sandbox-referrer-kept', SCRIPTS,
     '    return s != NULL && !s->url_cut && !(s->options.sandbox & WAY_SANDBOX_ORIGIN) ? s->url : NULL;',
     '    return s != NULL && !s->url_cut ? s->url : NULL;', SANDBOX),
    ('sandbox-autofocus-not-read', YONDER,
     '    if (c->sandbox != 0)\n        return true;\n    way_origin_t own, above;',
     '    way_origin_t own, above;', FOCUS),
    # A scripts-off document lays out out of scripting mode: its noscript
    # is shown.
    ('sandbox-layout-scripting', YONDER,
     '    return p->scripting && !(p->sandbox & WAY_SANDBOX_SCRIPTS) &&',
     '    return p->scripting &&', SANDBOX),
    # An opaque frame's requests carry its https ancestor's prohibition of
    # mixed content.
    ('sandbox-mixed-ancestors-ignored', YONDER,
     '            if (way_origin_prohibits_mixed(&o))\n                return true;',
     '            if (way_origin_prohibits_mixed(&o) && o.opaque)\n                return true;', SANDBOX),
    # THE SANDBOX'S NAVIGATION RULE (F3.3b's review): one rule, asked by
    # the frames' gate, a handle's navigate and close, and a frame's close
    # of its top; an origin-sandboxed document names no Referer for its
    # loads and navigations, nor as its frames' document.referrer.
    ('sandbox-rule-lets-other', SCRIPTS,
     '    case YONDER_NAV_OTHER:\n        break;\n    }\n    return false;',
     '    case YONDER_NAV_OTHER:\n        break;\n    }\n    return true;', SANDBOX),
    ('sandbox-rule-refuses-opened', SCRIPTS,
     '    case YONDER_NAV_DESCENDANT:\n    case YONDER_NAV_OPENED:\n        return true;',
     '    case YONDER_NAV_DESCENDANT:\n        return true;\n    case YONDER_NAV_OPENED:\n        return false;', WINDOWS),
    ('windows-gate-navigate-skipped', YONDER,
     '    if ((ask->verb == OS64_DOM_LINK_NAVIGATE || ask->verb == OS64_DOM_LINK_CLOSE) &&\n'
     '        !windows_sandbox_lets(',
     '    if ((ask->verb == OS64_DOM_LINK_CLOSE) &&\n'
     '        !windows_sandbox_lets(', WINDOWS),
    ('windows-gate-close-skipped', YONDER,
     '    if ((ask->verb == OS64_DOM_LINK_NAVIGATE || ask->verb == OS64_DOM_LINK_CLOSE) &&\n'
     '        !windows_sandbox_lets(',
     '    if ((ask->verb == OS64_DOM_LINK_NAVIGATE) &&\n'
     '        !windows_sandbox_lets(', WINDOWS),
    ('windows-opened-by-anyone', YONDER,
     '        if (info.token == link && info.context == windows_filed(p))',
     '        if (info.token == link)', WINDOWS),
    ('windows-opened-by-none', YONDER,
     '        if (info.token == link && info.context == windows_filed(p))',
     '        if (info.token == link && info.context == NULL)', WINDOWS),
    ('close-self-ignores-sandbox', YONDER,
     '    if (p != NULL && p->parent != NULL &&\n        !yonder_sandbox_lets_navigate(p->sandbox, YONDER_NAV_TOP,',
     '    if (p != NULL && p->parent != NULL && false &&\n        !yonder_sandbox_lets_navigate(p->sandbox, YONDER_NAV_TOP,',
     SANDBOX),
    ('close-self-ignores-activation', YONDER,
     '        !yonder_sandbox_lets_navigate(p->sandbox, YONDER_NAV_TOP, yonder_scripts_activation_transient(page_host(p)))) {',
     '        !yonder_sandbox_lets_navigate(p->sandbox, YONDER_NAV_TOP, true)) {', SANDBOX),
    ('sandbox-referer-kept', YONDER,
     '    return p->sandbox & WAY_SANDBOX_ORIGIN ? "" : page_address(p, &cap);',
     '    return page_address(p, &cap);', SANDBOX),
    # A frame's discard says why it goes (os64_dom_context_discard's
    # `removed`): every discard told as a removal, and a refused
    # navigation's in particular, so the old document's reaction runs.
    ('frame-every-discard-removal', SCRIPTS,
     '        os64_js_status_t status = os64_dom_context_discard(f->context, f->generation, removed, &out);',
     '        os64_js_status_t status = os64_dom_context_discard(f->context, f->generation, removed || true, &out);', LOAD),
    ('frame-refused-navigation-removal', SCRIPTS,
     '    (void)frame_step(f, false, &busy);', '    (void)frame_step(f, true, &busy);', LOAD),
    # A page tree's blob URLs (BLOB_URLS.md § 6): the windows under a frame
    # that navigates end with their entries, all the way down.
    ('frame-windows-kept-blobs', YONDER,
     '        frames_windows_end(k);\n        frames_going(k, false);',
     '        (void)frames_windows_end;\n        frames_going(k, false);', BLOB),
    ('frame-windows-end-shallow', YONDER,
     '    os64_dom_blob_revoke_own(yonder_frame_binding(c->frame_host));\n'
     '    for (Page *k = c->first_child; k != NULL; k = k->next_sibling)\n        frames_windows_end(k);\n',
     '    os64_dom_blob_revoke_own(yonder_frame_binding(c->frame_host));\n', BLOB),
    # The door's origin: the binding's while it lives, the one it kept once
    # retired, and before any binding the requester's.
    ('blob-door-binding-ignored', SCRIPTS,
     '    if (s->dom != NULL) {\n        if (!os64_dom_blob_origin(s->dom, &as))\n            return NULL;\n    } else if',
     '    if (false) {\n    } else if', BLOB),
    ('blob-door-kept-ignored', SCRIPTS,
     '    } else if (s->blob_as_kept) {\n        as = s->blob_as;\n', '    } else if (false) {\n', BLOB),
    ('blob-as-unkept-at-retire', SCRIPTS,
     '    children_end(s);\n    blob_as_keep(s);\n', '    children_end(s);\n', BLOB),
    # No mutant takes the keep out of member_end: a member's door without
    # it falls to the requester's origin, the one the member's binding was
    # bound with (frame_origin gives an opaque one an identity), which is
    # the origin that binding names its URLs as, so no case can tell the
    # two apart (a file: page's srcdoc frame and its file: frame were
    # tried).
    # A sandboxed root's one identity: minted with its word, and the one its
    # binding is given.
    ('root-sandbox-identity-unminted', YONDER,
     '        (void)os64_dom_host_opaque_origin(&g.stream.page.sandbox_origin);\n', '', CSP),
    ('binding-sandbox-identity-ignored', SCRIPTS,
     '        if (s->options.sandbox_origin.opaque && s->options.sandbox_origin.id != 0)\n'
     '            *origin = s->options.sandbox_origin;\n        else if',
     '        if (false)\n            *origin = s->options.sandbox_origin;\n        else if', CSP),
    # A worker names its URLs as its own origin and ends them with its
    # global; its imports take as that origin.
    ('worker-blob-origin-untaken', WORKER,
     '    (void)os64_dom_blob_origin(dom, &r->blob_origin);\n', '', WORKERS),
    ('worker-end-keeps-blobs', WORKER,
     '        os64_dom_drain(s->dom);\n        os64_dom_blob_revoke_own(s->dom);\n',
     '        os64_dom_drain(s->dom);\n', WORKERS),
    ('worker-import-any-origin', YONDER,
     'os64_dom_blob_url_take(yonder_scripts_blobs(host), url, blob_as, NULL)',
     'os64_dom_blob_url_take(yonder_scripts_blobs(host), url, blob_as != NULL ? &(way_origin_t){.opaque = true} : NULL, NULL)',
     WORKERS),
    # An import says a worker asks, so no client hints go with it.
    ('worker-import-as-the-pages', YONDER,
     '    job->hooks.metadata.from_worker = true;\n', '', WORKERS),
]
# Nor has windows_ask's creator compared as bound (page_bound_origin, not
# page_origin): the two differ only for a file: page, which no COOP header
# reaches, and for a sandbox-opaque frame both are opaque, so no case can
# tell them apart.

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
                result = subprocess.run(['bash', '-c', harness], cwd=root, stdout=out, stderr=out, timeout=2400)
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

print(f'\nframe script mutants: {len(caught)} caught, {len(missed)} missed, {len(unbuilt)} did not build')
if missed:
    print('missed: ' + ', '.join(missed))
if unbuilt:
    print('did not build: ' + ', '.join(unbuilt))
sys.exit(1 if missed or unbuilt else 0)
