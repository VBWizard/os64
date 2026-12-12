#!/usr/bin/env python3
"""One deliberate break at a time to yonder's window links
(userland/apps/yonder/links.c: tokens and their generations, the limit and
its reap, the open's refusals and its name lookup, the start bytes, the
reader's rules and bounds, the drain, the HELLO and CLOSE deadlines, SEVER,
STATE, leaving), against tools/test_yonder_links_host.sh: a mutant is CAUGHT
when the suite fails, MISSED when it passes, which means a test is missing
and gets written. A build failure is neither. A mutant that hangs is caught
by the timeout.

Each mutant is applied to the tree's copy of its file, the suite is run, and
the file is put back from the bytes read before the change, checked byte for
byte, whatever happens. Run it through tools/mutants_parallel.py, never
beside another harness that edits the same tree; the per-mutant logs are in
--logs.

Not here, because no test can make them differ from links.c as it is:
kill_if_owed's own `exit_owed` (the killed window's end-of-file owes the
exit again, unless a broken record ended the link inside the close's
deadline, a race no test can place), and a CLOSE turning the drain off (an
opened window that took CLOSE ends its link only once its writer is done,
so the drain finds the writer done before it reads, with the rule or
without it).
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

    # The open's refusals and its name lookup.
    ('javascript-is-matched-by-case', LINKS,
     "if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');",
     "if (c >= 'A' && c <= 'A') c = (char)(c - 'A' + 'a');"),
    ('a-long-name-is-not-refused-by-name', LINKS,
     'if (ask->name_length > OWL_NAME_MAX) {',
     'if (ask->name_length > OWL_NAME_MAX + 1) {'),
    ('a-name-is-found-in-another-context', LINKS,
     'if (!s || !live(s) || s->context != ask->context || s->name_length != ask->name_length) continue;',
     'if (!s || !live(s) || s->name_length != ask->name_length) continue;'),
    ('a-name-is-found-for-another-origin', LINKS,
     'if (!os64_streq(s->asked_origin, or_null(ask->document_origin))) continue;',
     'if (!os64_streq(s->asked_origin, or_null(ask->document_origin)) && s->name_length > OWL_NAME_MAX) continue;'),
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
    ('an-unlinked-start-carries-state', LINKS,
     '    if (!ask->noopener) {\n        owl_state_t state',
     '    if (ask->noopener || !ask->noopener) {\n        owl_state_t state'),
    ('a-navigate-in-asking-is-appended', LINKS,
     's->start_length = s->navigate_at + n;',
     's->start_length += n;'),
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
     'bool over = s->p_eof || s->p_stopped || s->p_timed_out || s->p_read_failed || s->p_write_failed;',
     'bool over = s->p_eof || s->p_timed_out || s->p_read_failed || s->p_write_failed;'),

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

    # CLOSE and its deadline.
    ('close-never-kills', LINKS,
     '    s->kill_owed = true;\n    os64_lock_release(&s->lock);\n    page_ring(s);\n}',
     '    s->kill_owed = false;\n    os64_lock_release(&s->lock);\n    page_ring(s);\n}'),
    ('close-waits-out-a-retired-link', LINKS,
     'bool over = s->eof || s->retired;',
     'bool over = s->eof;'),
    ('the-writer-waits-after-focus-not-close', LINKS,
     'if (type == OWL_CLOSE) writer_close_wait(s);',
     'if (type == OWL_FOCUS) writer_close_wait(s);'),
    ('a-closed-link-takes-verbs', LINKS,
     '    s->closing = true;\n    return LINKS_OK;',
     '    s->closing = false;\n    return LINKS_OK;'),
    ('a-closed-window-ends-at-the-end-of-file', LINKS,
     'if (s->close_taken && !s->p_writer_done) return;',
     'if (s->close_taken && !s->p_writer_done && s->child) return;'),
    ('a-close-taken-is-not-marked', LINKS,
     '            s->close_taken = true;',
     '            s->close_taken = s->child;'),
    ('an-opened-window-closes-its-opener', LINKS,
     'if (!s || !live(s) || !s->child) return LINKS_IS_CLOSED;',
     'if (!s || !live(s) || s->state == LINKS_FREE) return LINKS_IS_CLOSED;'),

    # Sending.
    ('the-send-bound-doubled', LINKS,
     'bool over = s->sq_bytes + head + pack_length > LINKS_SEND_BYTES;',
     'bool over = s->sq_bytes + head + pack_length > 2 * LINKS_SEND_BYTES;'),
    ('a-pack-past-owls-bound-is-sent', LINKS,
     'if (pack_length > OWL_PACK_MAX) {',
     'if (pack_length > OWL_PACK_MAX + 1) {'),

    # SEVER.
    ('sever-sends-nothing', LINKS,
     'if (send_sever(s, why) != LINKS_OK) s->closing = true;',
     'if (why == 0xff && send_sever(s, why) != LINKS_OK) s->closing = true;'),
    ('a-severed-link-stays-open', LINKS,
     '    s->state = LINKS_SEVERED;\n    s->end = LINKS_END_SEVERED;',
     '    s->end = LINKS_END_SEVERED;'),
    ('sever-is-not-the-last-record', LINKS,
     '    n->type = OWL_SEVER;\n    n->length = (uint32_t)owl_put_sever(n->bytes, SEND_INLINE, why);\n    n->last = true;',
     '    n->type = OWL_SEVER;\n    n->length = (uint32_t)owl_put_sever(n->bytes, SEND_INLINE, why);\n    n->last = false;'),

    # STATE.
    ('the-mirror-serial-stands-still', LINKS,
     '            s->serial++;',
     '            s->serial += 0;'),
    ('a-state-takes-a-node', LINKS,
     '    LinkNode *n = &s->state_node;\n    *n = (LinkNode){.type = OWL_STATE',
     '    LinkNode *n = send_node(s) ? &s->state_node : &s->state_node;\n    *n = (LinkNode){.type = OWL_STATE'),

    # Leaving.
    ('leaving-says-no-closing', LINKS,
     'if (!s->child && s->state == LINKS_OPEN) send_empty(s, OWL_CLOSING, false);',
     'if (s->child && s->state == LINKS_OPEN) send_empty(s, OWL_CLOSING, false);'),
    ('leaving-never-closes-a-writer', LINKS,
     'if (send_empty(s, (owl_type_t)0, true) != LINKS_OK) {',
     'if (send_empty(s, (owl_type_t)0, false) != LINKS_OK) {'),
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
