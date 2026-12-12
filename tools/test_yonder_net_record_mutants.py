#!/usr/bin/env python3
"""One deliberate break at a time to yonder's network record
(userland/apps/yonder/net_record.c: a message's numbers and its place in its
request, what is stored of it and under which lock, the caps, the counts,
what is written when, and the text), against
tools/test_yonder_net_record_host.sh and tools/test_yonder_fetch_job_host.sh:
a mutant is CAUGHT when a suite fails, MISSED when both pass, which means a
test is missing and gets written. A build failure is neither. A mutant that
loops forever is caught by the timeout.

EACH ENTRY STANDS ALONE: its text is found once in the file as the tree
holds it, and it is the only change made, so no entry depends on another
having been applied, and any one may be run by itself (--only).

Each mutant is applied to the tree's copy of the file, the suites are run,
and the file is put back from the bytes read before the change, checked
byte for byte, whatever happens. Run it from a clean tree, and never beside
another harness that edits the same tree; the per-mutant logs are in --logs.
"""
import argparse
import pathlib
import re
import subprocess
import sys

parser = argparse.ArgumentParser()
parser.add_argument('--logs', type=pathlib.Path, default=pathlib.Path('/tmp/net-record-mutants'))
parser.add_argument('--only', help='run the mutants whose name contains this')
args = parser.parse_args()
root = pathlib.Path(__file__).resolve().parent.parent
args.logs.mkdir(parents=True, exist_ok=True)

NET = 'userland/apps/yonder/net_record.c'
CASES = 'bash tools/test_yonder_net_record_host.sh && bash tools/test_yonder_fetch_job_host.sh'

mutants = [
    # A message's place in its request.
    ('a-hop-is-no-redirect',
     '(hop > 0 || tap->last_redirected)',
     '((void)hop, tap->last_redirected)'),
    ('a-redirect-handed-back-is-no-redirect',
     'tap->last_redirected = redirected || status == OS64_FETCH_REDIRECT_STOPPED;',
     'tap->last_redirected = redirected;'),
    ('a-preflight-forgets-the-redirect',
     '    if (!tap->in_preflight)\n        tap->last_redirected = ',
     '    tap->last_redirected = '),
    ('a-preflight-is-the-request',
     '    if (n.preflight) {\n        tap->last_preflight = n.number;\n    } else {',
     '    if (false) {\n        tap->last_preflight = n.number;\n    } else {'),
    ('the-redirects-are-not-counted',
     '        tap->redirects = n.redirect;\n',
     ''),
    ('a-preflight-is-not-said',
     '"asked by: preflight, for a %s\\n"',
     '"asked by: %s\\n"'),
    # The count cap and the counts.
    ('the-count-cap-is-one-short',
     'if (n.number > YONDER_NET_MESSAGES_MAX) {',
     'if (n.number >= YONDER_NET_MESSAGES_MAX) {'),
    ('past-the-count-is-not-counted',
     '        number_it(net, tap, hop);\n        net->past_count++;\n',
     '        number_it(net, tap, hop);\n'),
    ('no-memory-at-begin-is-not-counted',
     '            net->lost++;\n        } else {\n            m->number',
     '        } else {\n            m->number'),
    # What is stored.
    ('a-retry-is-a-second-message-text',
     'if (m != NULL && m->tries++ == 0) {',
     'if (m != NULL && (m->tries++, true)) {'),
    ('a-retry-is-not-said',
     'm->tries > 1 ? ", twice',
     'm->tries > 2 ? ", twice'),
    ('a-store-past-its-cap',
     'os64_memcpy(m->store + at + *len, bytes, smaller(n, cap - (size_t)*len));',
     'os64_memcpy(m->store + at + *len, bytes, n);'),
    ('the-whole-length-is-the-shown-length',
     '    *len += n;\n}',
     '    *len += smaller(n, cap - smaller(*len, cap));\n}'),
    ('a-body-not-shown-is-not-counted',
     '        else\n            m->ans_body += n;\n',
     '\n'),
    ('a-request-always-has-a-body',
     'm->has_body = sent->body != NULL;',
     'm->has_body = true;'),
    ('a-field-unread-gets-a-colon',
     '        if (value != NULL) {\n            put(m, ANS_HEAD, YONDER_NET_HEAD_SHOWN, &m->ans_head, ": ", 2);',
     '        put(m, ANS_HEAD, YONDER_NET_HEAD_SHOWN, &m->ans_head, ": ", 2);\n        if (value != NULL) {'),
    # The end.
    ('the-end-forgets-why',
     'm->has_why = why != NULL;',
     'm->has_why = false;'),
    ('the-end-forgets-its-status',
     'm->end_status = status;',
     'm->end_status = OS64_FETCH_OK;'),
    ('the-end-forgets-the-redirect',
     'm->redirected = redirected;',
     'm->redirected = false;'),
    # The NET's life, and its lock.
    ('a-gone-record-still-numbers',
     '    if (!net->gone) {\n        Numbered n = number_it(net, tap, hop);',
     '    if (true) {\n        Numbered n = number_it(net, tap, hop);'),
    ('the-departure-is-not-terminal',
     '    if (leaving)\n        net->gone = true;\n',
     ''),
    ('a-tap-no-message-points-at-stays',
     '    bool unused = tap->published == 0;',
     '    bool unused = false;'),
    ('a-published-message-is-not-counted',
     '            tap->published++;\n',
     ''),
    ('a-tap-made-after-the-record-let-go',
     '    bool gone = net->gone;',
     '    bool gone = false;'),
    ('the-last-hold-is-one-early',
     'if (__atomic_sub_fetch(&net->refs, 1, __ATOMIC_ACQ_REL) == 0)',
     'if (__atomic_sub_fetch(&net->refs, 1, __ATOMIC_ACQ_REL) == 1)'),
    ('a-tap-holds-nothing',
     '        __atomic_add_fetch(&net->refs, 1, __ATOMIC_RELAXED);\n',
     ''),
    ('a-piece-without-the-lock',
     '    yonder_net_tap_t *tap = ctx;\n    os64_lock_acquire(&tap->net->lock);\n    Message *m = tap->current;\n'
     '    if (m != NULL) {\n        if (tap->note == NULL)\n            put(m, ANS_BODY, YONDER_NET_BODY_SHOWN, &m->ans_body, bytes, n);\n'
     '        else\n            m->ans_body += n;\n        m->stamp++;\n    }\n    os64_lock_release(&tap->net->lock);\n',
     '    yonder_net_tap_t *tap = ctx;\n    Message *m = tap->current;\n'
     '    if (m != NULL) {\n        if (tap->note == NULL)\n            put(m, ANS_BODY, YONDER_NET_BODY_SHOWN, &m->ans_body, bytes, n);\n'
     '        else\n            m->ans_body += n;\n        m->stamp++;\n    }\n'),
    ('the-window-copies-without-the-lock',
     '        os64_lock_acquire(&net->lock);\n        Message *m = net->messages[i];\n        net->seen[i] = m;\n',
     '        Message *m = net->messages[i];\n        os64_lock_acquire(&net->lock);\n        net->seen[i] = m;\n'),
    # What is written when.
    ('a-message-is-written-unchanged',
     '(!m->written || m->written_stamp != m->stamp || leaving)',
     '(!m->written || leaving || m->stamp != 0)'),
    ('leaving-writes-nothing-more',
     '(!m->written || m->written_stamp != m->stamp || leaving)',
     '(!m->written || m->written_stamp != m->stamp)'),
    ('a-final-message-is-written-again',
     'bool due = m != NULL && !m->final &&',
     'bool due = m != NULL &&'),
    ('the-byte-cap-leaves-the-index-no-room',
     'YONDER_NET_BYTES_MAX - YONDER_NET_INDEX_ROOM) {',
     'YONDER_NET_BYTES_MAX) {'),
    ('a-moved-count-is-not-owed',
     '    bool moved = n.asked != net->index_counts.asked || n.past_count != net->index_counts.past_count ||\n'
     '                 n.lost != net->index_counts.lost || n.past_bytes != net->index_counts.past_bytes ||\n'
     '                 n.kept != net->index_counts.kept;\n',
     '    bool moved = n.kept != net->index_counts.kept;\n'),
    ('a-count-past-the-messages-is-not-owed',
     ' || net->past_count + net->lost != net->omitted_flushed;',
     ';'),
    ('an-end-is-not-owed',
     '        tap->net->ended++;\n',
     ''),
    ('a-flush-keeps-what-it-owed',
     '    net->ended_flushed = net->ended;\n',
     ''),
    ('past-the-bytes-is-not-counted',
     '                net->past_bytes++;\n',
     ''),
    ('a-failed-write-is-tried-again',
     '                os64_lock_release(&net->lock);\n            }\n            m->final = true;\n        }\n',
     '                os64_lock_release(&net->lock);\n            }\n        }\n'),
    ('a-failed-write-is-not-counted',
     '            if (!m->written) {\n                os64_lock_acquire(&net->lock);\n                net->lost++;',
     '            if (false) {\n                os64_lock_acquire(&net->lock);\n                net->lost++;'),
    ('the-store-outlives-its-last-text',
     '            m->store = NULL;\n',
     ''),
    ('the-index-is-not-owed',
     '            net->index_owed = true;\n',
     ''),
    ('a-written-file-keeps-its-old-row',
     '            os64_free(m->row);\n            m->row = kept_row;\n            kept_row = NULL;\n',
     ''),
    ('a-failed-write-takes-the-row',
     '        os64_free(kept_row);\n        text.short_of_memory = row.short_of_memory = false;\n',
     '        if (kept_row != NULL) {\n            os64_free(m->row);\n            m->row = kept_row;\n        }\n'
     '        text.short_of_memory = row.short_of_memory = false;\n'),
    # The text.
    ('a-backslash-is-plain',
     "p[i] < 0x7F && p[i] != '\\\\') ||",
     "p[i] < 0x7F) ||"),
    ('a-tab-is-plain-in-the-index',
     "(p[i] == '\\t' && tab_ok)",
     "(p[i] == '\\t' && (tab_ok || true))"),
    ('a-head-splits-at-lf',
     "!(p[end] == '\\r' && end + 1 < n && p[end + 1] == '\\n')",
     "p[end] != '\\n'"),
    ('a-head-shows-its-blank-line',
     '        if (end > at) {\n            adds(t, prefix);',
     '        if (true) {\n            adds(t, prefix);'),
    ('answered-from-the-navigation',
     'ms_from(m->sent_us, m->headed_us)',
     'ms_from(net->began_us, m->headed_us)'),
    ('a-handed-back-redirect-is-a-failure',
     '    if (m->end_status == OS64_FETCH_REDIRECT_STOPPED) {\n',
     '    if (false) {\n'),
]

path = root / NET
caught, missed, unbuilt = [], [], []
for name, old, new in mutants:
    if args.only and args.only not in name:
        continue
    original = path.read_bytes()
    text = original.decode()
    if text.count(old) != 1:
        print(f'{name}: the text to break is not found once in {NET}', file=sys.stderr)
        unbuilt.append(name)
        continue
    log = args.logs / f'{name}.log'
    try:
        path.write_text(text.replace(old, new))
        with log.open('w') as out:
            try:
                result = subprocess.run(['bash', '-c', CASES], cwd=root, stdout=out, stderr=out, timeout=600)
                code = result.returncode
            except subprocess.TimeoutExpired:
                code = 'timeout'
    finally:
        path.write_bytes(original)
        if path.read_bytes() != original:
            print(f'{name}: {NET} WAS NOT RESTORED', file=sys.stderr)
            sys.exit(2)
    body = log.read_text(errors='replace')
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

print(f'\nnet record mutants: {len(caught)} caught, {len(missed)} missed, {len(unbuilt)} did not build')
if missed:
    print('missed: ' + ', '.join(missed))
if unbuilt:
    print('did not build: ' + ', '.join(unbuilt))
sys.exit(1 if missed or unbuilt else 0)
