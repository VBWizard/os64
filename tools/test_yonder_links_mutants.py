#!/usr/bin/env python3
"""One deliberate break at a time to yonder's window links
(userland/apps/yonder/links.c: tokens and their generations, the limit and
its reap, the open's refusals and its name lookup, the start bytes, the
reader's rules and bounds, the drain, the HELLO and CLOSE deadlines, SEVER,
STATE, leaving, the jar's tells (their pace, their bound, what goes ahead
of what, the cursor, the skip), END and the opened window's hold, the
opener policy's NAVIGATE and sever, what a form's POST carries, the lanes
(their numbers, a follow's bound and order, the PORT and PORT_CLOSE handed
to the page and counted, a lane's broken rule, the end told once, and a
HELLO of another version said and answered), and admission and its question
(the settings, a press, the after-No rule, one question at a time, the
answers and what each counts)), against
tools/test_yonder_links_host.sh: a mutant is CAUGHT
when the suite fails, MISSED when it passes, which means a test is missing
and gets written. A build failure is neither. A mutant that hangs is caught
by the timeout.

Each mutant is applied to the tree's copy of its file, the suite is run, and
the file is put back from the bytes read before the change, checked byte for
byte, whatever happens. Run it through tools/mutants_parallel.py, never
beside another harness that edits the same tree; the per-mutant logs are in
--logs.

Not here, because no test can make them differ from links.c as it is:
kill_if_late's own `exit_owed` (the killed window's end-of-file owes the
exit again, unless a broken record ended the link inside the close's
deadline, a race no test can place), and a CLOSE turning the drain off (an
opened window that took CLOSE ends its link only once its writer is done,
so the drain finds the writer done before it reads, with the rule or
without it). Nor, from the jar: a link left over at an unwatch losing its
`jar_on` (a link that is no longer told is one whose writing has ended),
the unwatch in links_free (the suite frees a table only after its links
ended, which unwatched it already), the unwatch when links_make_opened's
threads do not start (no test reads the jar of a window that failed to
start), and a jar the watch refused still telling (the jar itself then
stamps nothing).
"""
import argparse
import pathlib
import re
import subprocess
import sys

CASES = 'bash tools/test_yonder_links_host.sh'
LINKS = 'userland/apps/yonder/links.c'

mutants = [
    # Tokens.
    ('a-token-of-another-generation-names-the-slot', LINKS,
     'if (!s || s->generation != token >> 4) return NULL;',
     'if (!s) return NULL;'),
    ('a-freed-slot-keeps-its-generation', LINKS,
     't->generations[s->index]++;',
     't->generations[s->index] += 0;'),

    # The limit, and the reap that makes room.
    ('the-limit-admits-a-ninth', LINKS,
     'if (processes(t) >= LINKS_PROCESSES) {',
     'if (processes(t) > LINKS_PROCESSES) {'),
    ('the-limit-reaps-nothing', LINKS,
     'if (processes(t) >= LINKS_PROCESSES) reap_now(t);',
     'if (processes(t) > LINKS_PROCESSES) reap_now(t);'),
    ('an-asking-link-is-no-process', LINKS,
     'n += t->slots[i] && t->slots[i]->state == LINKS_ASKING;',
     'n += t->slots[i] && t->slots[i]->state == LINKS_FREE;'),
    ('a-strangers-pid-is-not-handed-on', LINKS,
     'if (!links_reaped(t, pid)) t->env.reaped_other(t->env.opaque, pid);',
     'if (!links_reaped(t, pid) && pid < 0) t->env.reaped_other(t->env.opaque, pid);'),
    ('an-unlinked-window-takes-no-row', LINKS,
     '    row_take(t, pid);\n    t->counts.unlinked++;',
     '    t->counts.unlinked++;'),
    ('a-reaped-row-stays-named', LINKS,
     'if (t->slots[j] && t->slots[j]->row == (int32_t)i) t->slots[j]->row = -1;',
     'if (t->slots[j] && t->slots[j]->row == (int32_t)i && t->slots[j]->row < 0) t->slots[j]->row = -1;'),

    # The open's refusals and its name lookup.
    ('javascript-is-matched-by-case', LINKS,
     "if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');",
     "if (c >= 'A' && c <= 'A') c = (char)(c - 'A' + 'a');"),
    ('a-javascript-open-looks-up-the-name', LINKS,
     '    if (scheme_is_javascript(ask->address)) {\n        t->counts.refused_javascript++;',
     '    if (scheme_is_javascript(ask->address) && !find_named(t, ask)) {\n        t->counts.refused_javascript++;'),
    ('a-javascript-navigate-is-sent', LINKS,
     'if (address && scheme_is_javascript(address)) return LINKS_IS_JAVASCRIPT;',
     'if (address && scheme_is_javascript(address) && !address[0]) return LINKS_IS_JAVASCRIPT;'),
    ('a-full-window-found-is-not-said', LINKS,
     '            t->counts.refused_full++;\n', ''),
    ('a-long-name-is-not-refused-by-name', LINKS,
     'if (ask->name_length > OWL_NAME_MAX) {',
     'if (ask->name_length > OWL_NAME_MAX + 1) {'),
    ('a-name-is-found-by-its-own-context-alone', LINKS,
     'if (own_only && s->context != ask->context) continue;',
     'if ((own_only || !own_only) && s->context != ask->context) continue;'),
    ('an-asker-kept-to-its-own-finds-anothers', LINKS,
     'const bool own_only = ask->own_only || os64_streq(origin, "null");',
     'const bool own_only = os64_streq(origin, "null");'),
    ('one-opaque-origin-finds-anothers', LINKS,
     'const bool own_only = ask->own_only || os64_streq(origin, "null");',
     'const bool own_only = ask->own_only;'),
    ('no-name-finds-the-nameless', LINKS,
     'if (ask->name_length == 0 || ask->name_length > OWL_NAME_MAX) return NULL;',
     'if (ask->name_length > OWL_NAME_MAX) return NULL;'),
    ('a-name-finds-an-unlinked-question', LINKS,
     'if (!s || !live(s) || s->unlinked || s->name_length != ask->name_length) continue;',
     'if (!s || !live(s) || s->name_length != ask->name_length) continue;'),
    ('a-closed-window-is-found', LINKS,
     'if (!s || !live(s) || s->unlinked || s->name_length != ask->name_length) continue;',
     'if (!s || s->unlinked || s->name_length != ask->name_length) continue;'),
    ('a-name-is-found-for-another-origin', LINKS,
     'if (!os64_streq(s->asked_origin, origin)) continue;',
     'if (!os64_streq(s->asked_origin, origin) && s->name_length > OWL_NAME_MAX) continue;'),
    ('a-found-window-is-not-navigated', LINKS,
     'if (ask->address[0] &&\n',
     'if (!ask->address[0] &&\n'),
    ('a-window-link-carries-a-cluster', LINKS,
     's->cluster = ask->context ? ask->cluster : NULL;',
     's->cluster = ask->cluster;'),

    # The start bytes.
    ('noreferrer-keeps-the-referrer', LINKS,
     'owl_navigate_t navigate = navigate_fields(ask->address, false, ask->noreferrer ? "" : ask->from,',
     'owl_navigate_t navigate = navigate_fields(ask->address, false, ask->from,'),
    ('a-navigation-forgets-its-referrer-policy', LINKS,
     '        .referrer_policy = from_policy,\n',
     '        .referrer_policy = (uint8_t)(from_policy & 0),\n'),
    ('a-found-window-is-sent-the-default-policy', LINKS,
     'ask->from_policy, ask->document_origin, ask->activation, ask->sent) != LINKS_OK) {',
     '0, ask->document_origin, ask->activation, ask->sent) != LINKS_OK) {'),
    ('an-unlinked-start-carries-state', LINKS,
     '    if (!ask->noopener) {\n        owl_state_t state',
     '    if (ask->noopener || !ask->noopener) {\n        owl_state_t state'),
    ('a-navigate-in-asking-is-appended', LINKS,
     's->start_length = s->navigate_at + n;',
     's->start_length += n;'),
    # A form's POST.
    ('the-start-forgets-its-post', LINKS,
     'ask->document_origin, ask->activation, ask->sent);\n', 'ask->document_origin, ask->activation, NULL);\n'),
    ('a-found-window-is-sent-no-post', LINKS,
     'ask->document_origin, ask->activation, ask->sent) != LINKS_OK',
     'ask->document_origin, ask->activation, NULL) != LINKS_OK'),
    ('a-posts-downgrade-is-dropped', LINKS, '(sent->downgrade ? OWL_NAVIGATE_DOWNGRADE : 0)', '0'),
    ('a-body-length-is-cut-to-32-bits', LINKS,
     'sent->body_length > OWL_BODY_MAX ? OWL_BODY_MAX + 1\n', '!sent->body ? OWL_BODY_MAX + 1\n'),
    ('the-opener-keeps-the-childs-write-end', LINKS,
     '    os64_close(up[1]);\n    if (pid <= 0) {',
     '    if (pid <= 0) {'),

    # The opened window's start.
    ('a-linked-start-skips-state', LINKS,
     'want = start->hello.bits & OWL_HELLO_NOOPENER ? WANT_NAVIGATE : WANT_STATE;',
     'want = start->hello.bits & OWL_HELLO_NOOPENER ? WANT_NAVIGATE : WANT_NAVIGATE;'),
    ('a-javascript-start-is-taken', LINKS,
     'if (span_scheme_is_javascript(start->navigate.address)) return "a javascript: start";',
     'if (span_scheme_is_javascript(start->navigate.address) && start->has_state && !start->has_state) return "a javascript: start";'),
    ('the-bytes-past-the-start-are-dropped', LINKS,
     'start->rest_length = (size_t)n - at;',
     'start->rest_length = 0 * ((size_t)n - at);'),
    ('the-hello-back-forgets-the-cookies', LINKS,
     'owl_hello_t back = {.version = OWL_VERSION, .role = OWL_ROLE_OPENED, .cookies = start->hello.cookies,',
     'owl_hello_t back = {.version = OWL_VERSION, .role = OWL_ROLE_OPENED, .cookies = 0,'),

    # The reader's rules.
    ('a-second-hello-is-taken', LINKS,
     'if (r->hello_seen) return LINKS_RULE_HELLO_AGAIN;',
     'if (r->hello_seen && r->s == NULL) return LINKS_RULE_HELLO_AGAIN;'),
    ('another-version-is-spoken', LINKS,
     'if (hello.version != OWL_VERSION) return LINKS_RULE_VERSION;',
     'if (hello.version > OWL_VERSION + 1) return LINKS_RULE_VERSION;'),
    ('an-openers-hello-is-taken-from-a-child', LINKS,
     'if (hello.role != OWL_ROLE_OPENED) return LINKS_RULE_ROLE;',
     'if (hello.role > OWL_ROLE_OPENED) return LINKS_RULE_ROLE;'),
    ('a-record-before-hello-is-taken', LINKS,
     'if (!r->hello_seen) return LINKS_RULE_HELLO_NOT_FIRST;',
     'if (!r->hello_seen && n->type == OWL_STATE) return LINKS_RULE_HELLO_NOT_FIRST;'),
    ('a-javascript-navigate-is-taken', LINKS,
     'return span_scheme_is_javascript(navigate.address) ? LINKS_RULE_JAVASCRIPT : LINKS_RULE_NONE;',
     'return span_scheme_is_javascript(navigate.address) ? LINKS_RULE_NONE : LINKS_RULE_NONE;'),
    ('close-is-taken-by-an-opener', LINKS,
     'case OWL_CLOSE: return s->child ? LINKS_RULE_DIRECTION : LINKS_RULE_NONE;',
     'case OWL_CLOSE: return s->child ? LINKS_RULE_NONE : LINKS_RULE_NONE;'),
    ('closing-is-taken-by-an-opened-window', LINKS,
     'case OWL_CLOSING: return s->child ? LINKS_RULE_NONE : LINKS_RULE_DIRECTION;',
     'case OWL_CLOSING: return s->child ? LINKS_RULE_NONE : LINKS_RULE_NONE;'),
    ('an-arrival-with-no-memory-is-asked-again', LINKS,
     'LinkNode *node = os64_malloc(sizeof(*node) + e.length);\n            if (!node) return LINKS_RULE_NO_MEMORY;',
     'LinkNode *node = os64_malloc(sizeof(*node) + e.length);\n            if (!node) continue;'),
    ('a-broken-link-never-ends', LINKS,
     'return s->p_eof || s->p_stopped || s->p_timed_out || s->p_read_failed || s->p_write_failed;',
     'return s->p_eof || s->p_timed_out || s->p_read_failed || s->p_write_failed;'),

    # The reader's bounds, and the room that frees it.
    ('the-record-bound-counts-only-the-readers-list', LINKS,
     'uint64_t records = s->rq_records + __atomic_load_n(&s->page_records_seen, __ATOMIC_ACQUIRE);',
     'uint64_t records = s->rq_records + 0 * __atomic_load_n(&s->page_records_seen, __ATOMIC_ACQUIRE);'),
    ('the-byte-bound-counts-only-the-readers-list', LINKS,
     'uint64_t bytes = s->rq_bytes + __atomic_load_n(&s->page_bytes_seen, __ATOMIC_ACQUIRE);',
     'uint64_t bytes = s->rq_bytes + 0 * __atomic_load_n(&s->page_bytes_seen, __ATOMIC_ACQUIRE);'),
    ('the-reader-holds-one-past-its-bounds', LINKS,
     'bool hold = !s->retired && (records >= LINKS_RECEIVE_RECORDS || bytes >= LINKS_RECEIVE_BYTES);',
     'bool hold = !s->retired && (records > LINKS_RECEIVE_RECORDS || bytes > LINKS_RECEIVE_BYTES);'),
    ('room-never-rings-the-reader', LINKS,
     'if (was_half && !is_half) ring(&s->rbell);',
     'if (was_half && !is_half && s->page_records > LINKS_RECEIVE_RECORDS) ring(&s->rbell);'),

    # The drain.
    ('the-drain-made-a-blocking-read', LINKS,
     'int64_t n = os64_read_for(s->copy, buffer, capacity, 0);',
     'int64_t n = os64_read_for(s->copy, buffer, capacity, LINKS_DRAIN_MS);'),
    ('the-drain-is-skipped', LINKS,
     '    if (s->copy < 0) return;\n    bool wait = true;',
     '    if (s->copy >= -1) return;\n    bool wait = true;'),
    ('the-drain-reads-before-it-waits', LINKS,
     '    bool wait = true;\n    for (;;) {',
     '    bool wait = false;\n    for (;;) {'),
    ('the-drain-ignores-a-finished-writer', LINKS,
     '        if (done) return true;',
     '        if (done && ms == 0) return true;'),
    ('the-drain-waits-between-polls-that-find-bytes', LINKS,
     'wait = n == OS64_ERR_TIMEOUT;',
     'wait = n != 0;'),
    ('the-drain-runs-after-a-close-or-a-sever', LINKS,
     'if (!r.peer_finishing) reader_drain(s, buffer, sizeof(buffer));',
     'if (r.s != NULL) reader_drain(s, buffer, sizeof(buffer));'),
    ('a-sever-leaves-the-drain-on', LINKS,
     'if (node->type == OWL_CLOSE || node->type == OWL_SEVER) r->peer_finishing = true;',
     'if (node->type == OWL_CLOSE) r->peer_finishing = true;'),

    # HELLO's deadline.
    ('hellos-deadline-restarted-at-each-read', LINKS,
     'os64_read_for(s->in, buffer, sizeof(buffer), (uint64_t)(left_us + 999) / 1000)',
     'os64_read_for(s->in, buffer, sizeof(buffer), deadline_ms(s->t->env.hello_ms, LINKS_HELLO_MS))'),
    ('hello-is-never-timed', LINKS,
     'if (!r.hello_seen && !timed_out) {',
     'if (!r.hello_seen && timed_out) {'),
    ('a-hello-timeout-kills-nothing', LINKS,
     'if (s->p_timed_out && row->used && !s->killed) {',
     'if (s->p_timed_out && row->used && s->killed) {'),
    ('a-hello-timeout-owes-no-exit', LINKS,
     'if (row->used && (s->p_eof || s->p_timed_out)) row->exit_owed = true;',
     'if (row->used && s->p_eof) row->exit_owed = true;'),
    ('an-end-of-file-owes-no-exit', LINKS,
     'if (row->used && (s->p_eof || s->p_timed_out)) row->exit_owed = true;',
     'if (row->used && s->p_timed_out) row->exit_owed = true;'),

    # CLOSE and its deadline, the page's.
    ('close-never-kills', LINKS,
     'if (!close_owed(s) || now_us < s->close_by_us) return;',
     'if (!close_owed(s) || now_us < s->close_by_us || s->close_by_us) return;'),
    ('close-kills-a-microsecond-early', LINKS,
     'if (!close_owed(s) || now_us < s->close_by_us) return;',
     'if (!close_owed(s) || now_us + 1 < s->close_by_us) return;'),
    ('close-kills-after-the-end-of-file', LINKS,
     'return s->close_by_us != 0 && !s->killed && !s->p_eof && s->row >= 0;',
     'return s->close_by_us != 0 && !s->killed && s->row >= 0;'),
    ('the-close-deadline-ignores-close-ms', LINKS,
     '(uint64_t)deadline_ms(t->env.close_ms, LINKS_CLOSE_MS) * 1000',
     '(uint64_t)LINKS_CLOSE_MS * 1000'),
    ('the-wake-forgets-a-closing-child', LINKS,
     'if (close_owed(s) && s->close_by_us < wake) wake = s->close_by_us;',
     'if (close_owed(s) && s->close_by_us < wake && !s->closing) wake = s->close_by_us;'),
    ('a-closed-link-takes-verbs', LINKS,
     '    send_terminal(s, OWL_CLOSE, 0);\n    s->closing = true;',
     '    send_terminal(s, OWL_CLOSE, 0);\n    s->closing = false;'),
    ('a-closed-window-ends-at-the-end-of-file', LINKS,
     'if (s->close_taken && !s->p_writer_done) return;',
     'if (s->close_taken && !s->p_writer_done && s->child) return;'),
    ('a-close-taken-is-not-marked', LINKS,
     '            s->close_taken = true;',
     '            s->close_taken = s->child;'),
    ('an-opened-window-closes-its-opener', LINKS,
     'if (!s || !live(s) || !s->child) return LINKS_IS_CLOSED;',
     'if (!s || !live(s) || s->state == LINKS_FREE) return LINKS_IS_CLOSED;'),

    # Sending: every record but the last is held to the bound.
    ('the-send-bound-doubled', LINKS,
     'bool room = s->sq_bytes + bytes <= LINKS_SEND_BYTES;',
     'bool room = s->sq_bytes + bytes <= 2 * LINKS_SEND_BYTES;'),
    ('a-navigate-is-not-held-to-the-bound', LINKS,
     'LinkNode *n = size && send_room(s, size) ? send_node(s) : NULL;',
     'LinkNode *n = size ? send_node(s) : NULL;'),
    ('a-focus-is-not-held-to-the-bound', LINKS,
     'LinkNode *n = send_room(s, OWL_HEADER_BYTES) ? send_node(s) : NULL;',
     'LinkNode *n = send_node(s);'),
    ('a-pack-past-owls-bound-is-sent', LINKS,
     'if (pack_length > OWL_PACK_MAX || behind == UINT64_MAX) {\n        s->full++;\n        return LINKS_IS_FULL;\n    }\n    size_t head',
     'if (pack_length > OWL_PACK_MAX + 1 || behind == UINT64_MAX) {\n        s->full++;\n        return LINKS_IS_FULL;\n    }\n    size_t head'),

    # The record that ends a side's writing, in the slot's own node.
    ('the-last-record-is-held-to-the-bound', LINKS,
     '    jar_tell(s, TELL_EXEMPT);\n    s->term_queued = true;',
     '    jar_tell(s, TELL_EXEMPT);\n    if (!send_room(s, OWL_HEADER_BYTES + 1)) return;\n    s->term_queued = true;'),
    ('the-last-record-needs-memory', LINKS,
     '    jar_tell(s, TELL_EXEMPT);\n    s->term_queued = true;',
     '    jar_tell(s, TELL_EXEMPT);\n    void *probe = os64_malloc(1);\n    if (!probe) return;\n    os64_free(probe);\n'
     '    s->term_queued = true;'),
    ('a-second-last-record-is-queued', LINKS,
     '    if (s->term_queued) return;\n    jar_tell(s, TELL_EXEMPT);',
     '    if (s->term_queued && type == 0xff) return;\n    jar_tell(s, TELL_EXEMPT);'),
    ('the-last-record-is-not-last', LINKS,
     '*n = (LinkNode){.type = (uint8_t)type, .bytes = s->term_bytes, .last = true};',
     '*n = (LinkNode){.type = (uint8_t)type, .bytes = s->term_bytes, .last = type == 0};'),

    # SEVER.
    ('sever-sends-nothing', LINKS,
     '    send_terminal(s, OWL_SEVER, why);',
     '    if (why == 0xff) send_terminal(s, OWL_SEVER, why);'),
    ('a-severed-link-stays-open', LINKS,
     '    s->state = LINKS_SEVERED;\n    s->end = LINKS_END_SEVERED;',
     '    s->end = LINKS_END_SEVERED;'),
    ('a-closing-link-outlives-its-context', LINKS,
     'if (s && delivering(s) && s->context == context) sever(s, OWL_SEVER_CONTEXT_ENDED);',
     'if (s && delivering(s) && !s->closing && s->context == context) sever(s, OWL_SEVER_CONTEXT_ENDED);'),
    ('a-closing-link-outlives-its-cluster', LINKS,
     'if (s && delivering(s) && s->cluster == cluster) sever(s, OWL_SEVER_CLUSTER_RETIRED);',
     'if (s && delivering(s) && !s->closing && s->cluster == cluster) sever(s, OWL_SEVER_CLUSTER_RETIRED);'),

    # STATE.
    ('the-mirror-serial-stands-still', LINKS,
     '            s->serial++;',
     '            s->serial += 0;'),
    ('a-state-takes-a-node', LINKS,
     '    LinkNode *n = &s->state_node;\n    *n = (LinkNode){.type = OWL_STATE',
     '    LinkNode *n = send_node(s) ? &s->state_node : &s->state_node;\n    *n = (LinkNode){.type = OWL_STATE'),
    ('a-freed-state-node-rings-nothing', LINKS,
     'if (state_free) page_ring(s);',
     'if (state_free && type == 0) page_ring(s);'),

    # What the page is rung for.
    ('a-taken-message-rings-not-for-what-is-behind', LINKS,
     'if (s->page_head || (!s->ended && stream_over(s))) t->env.ring(t->env.opaque);',
     'if ((s->page_head && s->ended) || (!s->ended && stream_over(s))) t->env.ring(t->env.opaque);'),
    ('a-taken-message-rings-not-for-the-end', LINKS,
     'if (s->page_head || (!s->ended && stream_over(s))) t->env.ring(t->env.opaque);',
     'if (s->page_head || (!s->ended && stream_over(s) && s->page_head)) t->env.ring(t->env.opaque);'),

    # A joined thread's handle.
    ('a-joined-reader-keeps-its-handle', LINKS,
     '        os64_close((int32_t)s->reader);',
     '        (void)s->reader;'),
    ('a-joined-writer-keeps-its-handle', LINKS,
     '        os64_close((int32_t)s->writer);',
     '        (void)s->writer;'),

    # Leaving.
    ('leaving-says-no-closing', LINKS,
     'send_terminal(s, !s->child && s->state == LINKS_OPEN ? OWL_CLOSING : (owl_type_t)0, 0);',
     'send_terminal(s, s->child && s->state == LINKS_OPEN ? OWL_CLOSING : (owl_type_t)0, 0);'),
    ('leaving-never-closes-a-writer', LINKS,
     'send_terminal(s, !s->child && s->state == LINKS_OPEN ? OWL_CLOSING : (owl_type_t)0, 0);',
     'if (s->state == LINKS_FREE) send_terminal(s, OWL_CLOSING, 0);'),

    # The jar: what is told, when, and what is heard.
    ('the-turn-tells-nothing', LINKS,
     '        jar_pace(s, now_us);\n',
     '        (void)jar_pace;\n'),
    ('a-tell-ignores-the-pace', LINKS,
     'if (s->told_us != 0 && now_us - s->told_us < (uint64_t)LINKS_TELL_MS * 1000) return;',
     'if (now_us == 0) return;'),
    ('a-post-goes-ahead-of-its-cookies', LINKS,
     '    // The cookies set before the post reach the peer before it does.\n    if (!jar_tell(s, TELL_HELD)) return LINKS_IS_FULL;\n',
     '    // The cookies set before the post reach the peer before it does.\n'),
    ('a-full-tell-lets-the-post-through', LINKS,
     '    // The cookies set before the post reach the peer before it does.\n    if (!jar_tell(s, TELL_HELD)) return LINKS_IS_FULL;\n',
     '    // The cookies set before the post reach the peer before it does.\n    (void)jar_tell(s, TELL_HELD);\n'),
    ('a-navigate-goes-ahead-of-its-cookies', LINKS,
     '    if (!jar_tell(s, TELL_HELD)) return LINKS_IS_FULL;\n    LinkNode *n = size && send_room',
     '    LinkNode *n = size && send_room'),
    ('the-terminal-tells-nothing', LINKS,
     '    jar_tell(s, TELL_EXEMPT);\n    s->term_queued = true;',
     '    s->term_queued = true;'),
    ('the-terminal-tell-is-held-to-the-bound', LINKS,
     '    jar_tell(s, TELL_EXEMPT);\n    s->term_queued = true;',
     '    jar_tell(s, TELL_HELD);\n    s->term_queued = true;'),
    ('a-jar-past-the-bound-is-queued', LINKS,
     'room == TELL_EXEMPT || send_room(s, size) ? send_node(s) : NULL;',
     'room == TELL_EXEMPT || send_room(s, 0) ? send_node(s) : NULL;'),
    ('a-full-jar-moves-the-cursor', LINKS,
     '                if (node) os64_free(node);\n                s->full++;\n                return false;',
     '                if (node) os64_free(node);\n                s->full++;\n                s->told_through = through;\n                return false;'),
    ('a-full-jar-is-not-counted', LINKS,
     '                if (node) os64_free(node);\n                s->full++;\n                return false;',
     '                if (node) os64_free(node);\n                return false;'),
    ('a-tell-short-of-memory-answers-nothing', LINKS,
     '            if (through == s->told_through) {\n                s->full++;\n                return false;\n            }',
     '            if (through == s->told_through) {\n                s->full++;\n                return true;\n            }'),
    ('a-tell-skips-nothing', LINKS,
     'uint8_t skip = s->jar_end_owed ? 0 : (uint8_t)(s->index + 1);',
     'uint8_t skip = 0;'),
    ('a-jar-is-heard-from-another-link', LINKS,
     'jar->apply(t->env.opaque, heard->changes.bytes, heard->changes.length, (uint8_t)(s->index + 1), &counts)',
     'jar->apply(t->env.opaque, heard->changes.bytes, heard->changes.length, (uint8_t)(s->index + 2), &counts)'),
    ('the-start-tell-goes-behind-the-asked-post', LINKS,
     '    os64_lock_release(&s->lock);\n    jar_tell(s, TELL_HELD);\n    os64_lock_acquire(&s->lock);\n    if (asked) {\n'
     '        if (s->sq_tail) s->sq_tail->next = asked;\n        else s->sq_head = asked;\n'
     '        s->sq_tail = asked_tail;\n        s->sq_bytes += asked_bytes;\n    }\n    os64_lock_release(&s->lock);\n',
     '    os64_lock_release(&s->lock);\n    os64_lock_acquire(&s->lock);\n    if (asked) {\n'
     '        if (s->sq_tail) s->sq_tail->next = asked;\n        else s->sq_head = asked;\n'
     '        s->sq_tail = asked_tail;\n        s->sq_bytes += asked_bytes;\n    }\n    os64_lock_release(&s->lock);\n'
     '    jar_tell(s, TELL_HELD);\n'),
    ('the-jar-never-hears-what-links-heard', LINKS,
     '        t->env.jar->told(t->env.opaque, oldest);\n',
     '        (void)oldest;\n'),
    ('the-last-link-leaves-the-jar-watched', LINKS,
     '    if (!any) {\n        jar_end(t);\n        return;',
     '    if (!any) {\n        return;'),
    ('every-link-watches-again', LINKS,
     '    if (t->watching) return true;\n    if (!t->env.jar) return false;',
     '    if (!t->env.jar) return false;'),
    ('tell-all-tells-nothing', LINKS,
     '        if (s && jar_live(s)) {\n            jar_tell(s, TELL_HELD);',
     '        if (s && !jar_live(s)) {\n            jar_tell(s, TELL_HELD);'),
    ('tell-all-counts-nothing', LINKS,
     '            jar_tell(s, TELL_HELD);\n            told++;',
     '            jar_tell(s, TELL_HELD);'),
    ('the-next-tell-is-no-wake', LINKS,
     '        if (jar_owed(s) && tell_us < wake) wake = tell_us;\n',
     '        (void)tell_us;\n'),
    ('told-changes-not-counted', LINKS,
     's->jar_told_changes += changes > 0 ? (uint64_t)changes : 0;',
     's->jar_told_changes += changes > 0 ? 0 : 0;'),
    ('a-same-change-not-counted', LINKS,
     '    s->jar_same += counts.same;\n',
     ''),

    # The start's tell, END, and the opened window's hold.
    ('hello-never-says-a-tell-follows', LINKS,
     '        s->hello.bits |= OWL_HELLO_JAR;\n',
     ''),
    ('hello-is-not-put-again-with-the-jar', LINKS,
     'if (owl_put_hello(s->start, s->hello_length, &s->hello) != s->hello_length) {',
     'if (false) {'),
    ('hello-loses-its-name-when-put-again', LINKS,
     's->hello.name = (owl_span_t){s->name, (uint32_t)ask->name_length};',
     's->hello.name = (owl_span_t){s->name, 0};'),
    ('an-empty-jar-owes-no-end', LINKS,
     '    s->jar_end_owed = s->jar_on;\n',
     '    s->jar_end_owed = s->jar_on && t->env.jar->tells(t->env.opaque) > 0;\n'),
    ('the-end-is-never-marked', LINKS,
     'owl_put_jar_head(bytes, size, end ? OWL_JAR_END : 0, (uint32_t)n);',
     'owl_put_jar_head(bytes, size, 0, (uint32_t)n);'),
    ('every-jar-is-marked-end', LINKS,
     'owl_put_jar_head(bytes, size, end ? OWL_JAR_END : 0, (uint32_t)n);',
     'owl_put_jar_head(bytes, size, OWL_JAR_END, (uint32_t)n);'),
    # The tell leaves its loop once END is queued: one that went round again
    # would queue END after END until memory ran out.
    ('the-end-owed-is-never-paid', LINKS,
     '        if (end) s->jar_end_owed = false;\n',
     '        if (end) break;\n'),
    ('a-jar-without-end-ends-the-hold', LINKS,
     'if (!s->child && (heard->bits & OWL_JAR_END)) t->hold_end_seen = true;',
     'if (!s->child) t->hold_end_seen = true;'),
    ('the-hold-never-ends-at-end', LINKS,
     '} else if (t->hold_end_seen) {\n        end = LINKS_HOLD_END;',
     '} else if (false) {\n        end = LINKS_HOLD_END;'),
    ('the-hold-outlives-its-link', LINKS,
     '} else if (!s || s->ended || !delivering(s)) {',
     '} else if (!s) {'),
    ('the-hold-has-no-deadline', LINKS,
     '} else if (now_us >= t->hold_by_us) {',
     '} else if (now_us == 0) {'),
    ('the-hold-is-answered-again', LINKS,
     '    t->holding = false;\n    return end;',
     '    return end;'),
    ('the-first-tell-skips-the-slots-last-occupant', LINKS,
     'uint8_t skip = s->jar_end_owed ? 0 : (uint8_t)(s->index + 1);',
     'uint8_t skip = (uint8_t)(s->index + 1);'),
    ('a-closing-link-outlives-the-switch', LINKS,
     '        if (!s || !delivering(s)) continue;\n        sever(s, OWL_SEVER_POLICY);',
     '        if (!s || !delivering(s) || s->term_queued) continue;\n        sever(s, OWL_SEVER_POLICY);'),
    ('the-windows-own-navigation-supersedes-nothing', LINKS,
     '    if (t && t->holding) t->hold_superseded = true;\n',
     '    (void)t;\n'),
    ('a-navigate-never-supersedes-the-hold', LINKS,
     '            if (!s->child && t->holding) t->hold_superseded = true;\n',
     ''),
    ('the-end-wins-over-a-navigate', LINKS,
     '    if (t->hold_superseded) {\n',
     '    if (t->hold_superseded && !t->hold_end_seen) {\n'),
    ('a-superseded-hold-is-not-counted', LINKS,
     '        t->counts.hold_superseded++;\n',
     ''),
    ('the-hold-is-no-wake', LINKS,
     '    if (t->holding && t->hold_by_us < wake) wake = t->hold_by_us;\n',
     ''),

    # The opener policy: the start's NAVIGATE, a later one, the sever.
    ('the-start-forgets-its-policy', LINKS,
     '    navigate.opener_policy = ask->opener_policy;\n',
     ''),
    ('a-navigate-while-asking-forgets-the-policy', LINKS,
     '        navigate.opener_policy = s->start_policy;\n',
     ''),
    ('a-later-navigate-may-carry-a-policy', LINKS,
     '        if (navigate.opener_policy != 0) return LINKS_RULE_POLICY;\n',
     ''),
    ('a-policy-sever-spares-the-parent', LINKS,
     '    uint32_t severed = 0;\n    for (uint32_t i = 0; i < LINKS_SLOTS; i++) {',
     '    uint32_t severed = 0;\n    for (uint32_t i = 1; i < LINKS_SLOTS; i++) {'),
    ('a-policy-sever-gives-another-why', LINKS,
     '        sever(s, OWL_SEVER_POLICY);\n',
     '        sever(s, OWL_SEVER_CONTEXT_ENDED);\n'),
    ('a-policy-sever-is-not-counted', LINKS,
     '    t->counts.severed_by_policy += severed;\n',
     ''),

    # A JAR the jar's format refuses.
    ('a-jar-breaking-the-format-is-taken', LINKS,
     'return env && env->changes(jar.changes.bytes, jar.changes.length) < 0 ? LINKS_RULE_JAR : LINKS_RULE_NONE;',
     'return env && env->changes(jar.changes.bytes, jar.changes.length) < -1 ? LINKS_RULE_JAR : LINKS_RULE_NONE;'),
    ('a-refused-jar-is-not-counted', LINKS,
     '    if (s->p_rule == LINKS_RULE_JAR) s->jar_refused++;\n',
     ''),

    # The lanes (WINDOW_OPEN.md § WO.6): their numbers, the follow's bound,
    # the PORT and PORT_CLOSE handed to the page in order, a lane's broken
    # rule, the link's end told once, and another version said.
    ('a-lane-carries-the-other-sides-bit', LINKS,
     '*lane = s->lanes_given << 1 | (s->child ? OWL_ROLE_OPENER : OWL_ROLE_OPENED);',
     '*lane = s->lanes_given << 1 | (s->child ? OWL_ROLE_OPENED : OWL_ROLE_OPENER);'),
    ('a-lane-given-twice', LINKS,
     '    s->lanes_given++;\n    *lane = s->lanes_given << 1',
     '    if (s->lanes_given == 0) s->lanes_given++;\n    *lane = s->lanes_given << 1'),
    ('a-window-not-started-gives-a-lane', LINKS,
     'if (!s || !live(s) || s->state == LINKS_ASKING) return LINKS_IS_CLOSED;\n    if (s->lanes_given',
     'if (!s || !live(s)) return LINKS_IS_CLOSED;\n    if (s->lanes_given'),
    ('a-follow-is-held-to-no-bound', LINKS,
     '        bytes += OWL_PORT_HEAD_BYTES + follow[i].pack_length;\n', ''),
    ('a-follow-with-lane-zero-is-sent', LINKS,
     'if (follow[i].lane == 0 || follow[i].pack_length == 0 || follow[i].pack_length > OWL_PACK_MAX)',
     'if (follow[i].pack_length == 0 || follow[i].pack_length > OWL_PACK_MAX)'),
    ('a-follows-ports-are-not-counted', LINKS,
     '    s->port_out += count;\n    return LINKS_OK;', '    return LINKS_OK;'),
    ('a-follow-goes-ahead-of-its-record', LINKS,
     '    send_append(s, head);\n    while (nodes) {\n        LinkNode *next = nodes->next;\n        nodes->next = NULL;\n'
     '        send_append(s, nodes);\n        nodes = next;\n    }',
     '    while (nodes) {\n        LinkNode *next = nodes->next;\n        nodes->next = NULL;\n'
     '        send_append(s, nodes);\n        nodes = next;\n    }\n    send_append(s, head);'),
    ('a-port-on-lane-zero-is-sent', LINKS,
     'if (!s || !live(s) || lane == 0) return LINKS_IS_CLOSED;\n    uint64_t behind',
     'if (!s || !live(s)) return LINKS_IS_CLOSED;\n    uint64_t behind'),
    ('a-port-is-held-to-no-bound', LINKS,
     'LinkNode *n = send_room(s, OWL_PORT_HEAD_BYTES + pack_length + behind) ? send_node(s) : NULL;',
     'LinkNode *n = send_node(s);'),
    ('a-ports-post-is-not-counted', LINKS,
     '    if (answer == LINKS_OK) s->port_out++;\n', ''),
    ('a-port-close-is-held-to-the-bound', LINKS,
     '    if (!s || !live(s) || lane == 0) return LINKS_IS_CLOSED;\n    LinkNode *n = send_node(s);',
     '    if (!s || !live(s) || lane == 0) return LINKS_IS_CLOSED;\n'
     '    LinkNode *n = send_room(s, OWL_HEADER_BYTES + 4) ? send_node(s) : NULL;'),
    ('a-port-close-is-not-counted', LINKS,
     '    send_append(s, n);\n    s->lanes_closed++;\n', '    send_append(s, n);\n'),
    ('a-port-asked-later-is-dropped', LINKS,
     '                s->port_later_us = t->now_us + (uint64_t)LINKS_LATER_MS * 1000;\n                return;\n',
     '                s->port_later_us = t->now_us + (uint64_t)LINKS_LATER_MS * 1000;\n                break;\n'),
    ('a-port-asked-later-rings', LINKS,
     '                s->port_later++;\n',
     '                s->port_later++;\n                t->env.ring(t->env.opaque);\n'),
    ('a-port-asked-later-at-every-turn', LINKS,
     '            if (s->port_later_us != 0 && t->now_us < s->port_later_us) return;\n', ''),
    ('a-port-asked-later-wakes-nobody', LINKS,
     '        if (s->port_later_us != 0 && s->port_later_us < wake) wake = s->port_later_us;\n', ''),
    ('a-port-asked-later-is-not-counted', LINKS,
     '                s->port_later++;\n', ''),
    ('a-port-taken-keeps-its-deadline', LINKS,
     '    s->port_later_us = 0;\n    s->page_head = n->next;\n', '    s->page_head = n->next;\n'),
    ('a-port-for-no-lane-is-not-counted', LINKS,
     '            if (how == LINKS_PORT_NO_LANE) s->port_no_lane++;\n            else ',
     '            '),
    ('a-relay-dropped-full-is-not-counted', LINKS,
     '            else if (how == LINKS_PORT_FULL) s->port_full++;\n', ''),
    ('a-lost-close-does-not-break-the-link', LINKS,
     '            if (how == LINKS_PORT_BROKEN || how == LINKS_PORT_LOST) {\n',
     '            if (how == LINKS_PORT_BROKEN) {\n'),
    ('a-lost-close-breaks-as-a-lane-rule', LINKS,
     'how == LINKS_PORT_BROKEN ? LINKS_RULE_LANE : LINKS_RULE_NO_MEMORY',
     'LINKS_RULE_LANE'),
    ('a-broken-lane-does-not-break-the-link', LINKS,
     '                links_break(t, token_of(s), how == LINKS_PORT_BROKEN ? LINKS_RULE_LANE : LINKS_RULE_NO_MEMORY);\n', ''),
    ('a-port-close-heard-is-not-counted', LINKS,
     '            s->lanes_closed++;\n            if (!t->env.port_closed', '            if (!t->env.port_closed'),
    ('a-port-close-for-no-lane-is-not-counted', LINKS,
     'if (!t->env.port_closed || !t->env.port_closed(t->env.opaque, token_of(s), lane)) s->port_no_lane++;',
     'if (t->env.port_closed) t->env.port_closed(t->env.opaque, token_of(s), lane);'),
    ('the-end-is-told-at-every-turn', LINKS,
     '        if (!s->ended_told && !delivering(s)) {', '        if (!delivering(s)) {'),
    ('the-end-is-never-told', LINKS,
     '            if (t->env.ended) t->env.ended(t->env.opaque, token_of(s));\n', ''),
    ('another-version-is-not-said', LINKS,
     '                    start->other_version = true;\n', ''),
    ('another-version-gets-no-hello-back', LINKS,
     'if (length) (void)write_all(out, hello, length);', '(void)length;'),
    ('another-version-is-not-counted', LINKS,
     '    if (s->p_rule == LINKS_RULE_VERSION) t->counts.other_version++;\n', ''),

    # Admission and the question (WINDOW_OPEN.md § 4, § WO.5, as built).
    ('off-opens', LINKS,
     'if (ask->popups == LINKS_POPUPS_OFF) {',
     'if (ask->popups == LINKS_POPUPS_ALLOW && false) {'),
    ('a-press-is-asked-about', LINKS,
     '    if (!ask->pressed) {\n        // After a No',
     '    if (!ask->pressed || ask->popups == LINKS_POPUPS_ASK) {\n        // After a No'),
    ('after-no-a-transient-activation-is-refused', LINKS,
     'if (ask->said_no && !ask->activation) {',
     'if (ask->said_no) {'),
    ('after-no-nothing-is-refused', LINKS,
     'if (ask->said_no && !ask->activation) {',
     'if (ask->said_no && !ask->activation && ask->popups == LINKS_POPUPS_OFF) {'),
    ('allow-never-asks', LINKS,
     'asked = ask->popups == LINKS_POPUPS_ASK || !ask->touched;',
     'asked = ask->popups == LINKS_POPUPS_ASK;'),
    ('ask-asks-only-an-untouched-page', LINKS,
     'asked = ask->popups == LINKS_POPUPS_ASK || !ask->touched;',
     'asked = !ask->touched;'),
    ('allow-asks-a-touched-page', LINKS,
     'asked = ask->popups == LINKS_POPUPS_ASK || !ask->touched;',
     'asked = ask->popups == LINKS_POPUPS_ASK || ask->touched;'),
    ('a-question-up-refuses-nothing', LINKS,
     'if (asked && ask->question_up) {',
     'if (asked && ask->question_up && ask->noopener) {'),
    ('a-question-up-refuses-an-open-not-asked', LINKS,
     'if (asked && ask->question_up) {',
     'if (ask->question_up) {'),
    ('an-asked-noopener-starts-at-once', LINKS,
     'if (ask->noopener && !asked) return open_unlinked(t, ask);',
     'if (ask->noopener) return open_unlinked(t, ask);'),
    ('the-question-is-not-held', LINKS,
     's->question = asked;',
     's->question = false;'),
    ('an-asked-noopener-is-held-linked', LINKS,
     's->unlinked = ask->noopener;',
     's->unlinked = false;'),
    ('asks-are-not-counted', LINKS,
     't->counts.asked++;',
     't->counts.asked += 0;'),
    ('an-asked-noopener-answers-linked', LINKS,
     'return s->unlinked ? LINKS_ASKED_UNLINKED : LINKS_ASKED;',
     'return LINKS_ASKED;'),
    ('a-question-runs-at-the-turn', LINKS,
     'if (s->question) continue;',
     'if (s->question && s->unlinked) continue;'),
    ('a-freed-question-is-not-withdrawn', LINKS,
     'if (s->question) t->counts.withdrawn++;',
     'if (!s->question) t->counts.withdrawn++;'),
    ('an-answer-is-taken-for-a-link-not-asked', LINKS,
     'if (!s || s->state != LINKS_ASKING || !s->question) return LINKS_ANSWER_NONE;',
     'if (!s || s->state != LINKS_ASKING) return LINKS_ANSWER_NONE;'),
    ('a-withdrawal-is-a-no', LINKS,
     '        if (say == LINKS_SAY_NO) {',
     '        if (say != LINKS_SAY_YES) {'),
    ('a-no-is-counted-withdrawn', LINKS,
     '            t->counts.answered_no++;\n            s->question = false;',
     '            t->counts.answered_no++;'),
    ('a-no-is-not-counted', LINKS,
     '            t->counts.answered_no++;',
     '            t->counts.answered_no += 0;'),
    ('a-yes-is-not-counted', LINKS,
     '    t->counts.answered_yes++;',
     '    t->counts.answered_yes += 0;'),
    ('a-yes-keeps-the-question', LINKS,
     '    t->counts.answered_yes++;\n    s->question = false;',
     '    t->counts.answered_yes++;'),
    ('a-yes-rings-nobody', LINKS,
     '    if (!s->unlinked) {\n        t->env.ring(t->env.opaque);',
     '    if (!s->unlinked) {'),
    ('a-yes-to-an-unlinked-question-starts-nothing', LINKS,
     'bool started = spawn_unlinked(t, s->start, s->start_length);',
     'bool started = false;'),
    ('a-yes-to-an-unlinked-question-keeps-its-slot', LINKS,
     '    bool started = spawn_unlinked(t, s->start, s->start_length);\n    s->state = LINKS_CLOSED;\n    slot_free(s);',
     '    bool started = spawn_unlinked(t, s->start, s->start_length);'),
    ('asking-is-any-asking-link', LINKS,
     'return s && s->state == LINKS_ASKING && s->question;',
     'return s && s->state == LINKS_ASKING;'),

]


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--logs', type=pathlib.Path, default=pathlib.Path('/tmp/yonder-links-mutants'))
    parser.add_argument('--only', help='run the mutants whose name contains this')
    args = parser.parse_args()
    root = pathlib.Path(__file__).resolve().parent.parent
    args.logs.mkdir(parents=True, exist_ok=True)

    caught, missed, unbuilt = [], [], []
    for name, relative, old, new in mutants:
        if args.only and args.only not in name:
            continue
        path = root / relative
        original = path.read_bytes()
        text = original.decode()
        if text.count(old) != 1:
            print(f'{name}: the text to break is not found once in {relative}', file=sys.stderr)
            unbuilt.append(name)
            continue
        log = args.logs / f'{name}.log'
        try:
            path.write_text(text.replace(old, new))
            with log.open('w') as out:
                try:
                    result = subprocess.run(['bash', '-c', CASES], cwd=root, stdout=out, stderr=out, timeout=300)
                    code = result.returncode
                except subprocess.TimeoutExpired:
                    code = 'timeout'
        finally:
            path.write_bytes(original)
            if path.read_bytes() != original:
                print(f'{name}: {relative} WAS NOT RESTORED', file=sys.stderr)
                sys.exit(2)
        body = log.read_text(errors='replace')
        # A compiler's error, not a sanitizer's "runtime error:", which is a catch.
        built = re.search(r'\.(c|h):\d+:\d+: error:', body) is None and 'undefined reference' not in body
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

    print(f'\nyonder links mutants: {len(caught)} caught, {len(missed)} missed, {len(unbuilt)} did not build')
    if missed:
        print('missed: ' + ', '.join(missed))
    if unbuilt:
        print('did not build: ' + ', '.join(unbuilt))
    sys.exit(1 if missed or unbuilt else 0)


if __name__ == '__main__':
    main()
