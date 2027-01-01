#!/usr/bin/env python3
"""One deliberate break at a time to keep-alive, the presets' asking and
naming a preset
(docs/design/pending/WIRE.md § 2), against the harnesses that hold each
rule: a mutant is CAUGHT when its harness fails, MISSED when it passes,
which means a test is missing and gets written. A build failure is neither.

Each mutant is applied to the worktree's copy of its file, the harness is
run, and the file is put back from the bytes read before the change —
checked byte for byte — whatever happens. Nothing else is touched. Run it
from a clean tree, one run at a time, or through tools/mutants_parallel.py.
"""
import argparse
import pathlib
import re
import subprocess
import sys

parser = argparse.ArgumentParser()
parser.add_argument('--logs', type=pathlib.Path, default=pathlib.Path('/tmp/fetch-keepalive-mutants'))
parser.add_argument('--only', help='run the mutants whose name contains this')
args = parser.parse_args()
root = pathlib.Path(__file__).resolve().parent.parent
args.logs.mkdir(parents=True, exist_ok=True)

FETCH_C = 'userland/libfetch/fetch.c'
HTTP_C = 'userland/libfetch/http.c'
POOL_C = 'userland/libfetch/pool.c'
TRANSPORT_C = 'userland/libfetch/transport.c'
ORIGIN_C = 'userland/libway/origin.c'
LOAD_C = 'userland/libway/load.c'
JOB_C = 'userland/apps/yonder/fetch_job.c'
AGENT_C = 'userland/apps/yonder/agent.c'
SETTINGS_C = 'userland/apps/yonder/settings.c'
FETCH = 'tools/test_fetch_host.sh'
POOL = 'tools/test_fetch_pool_host.sh'
WAYO = 'tools/test_way_origin_host.sh'
WAYF = 'tools/test_way_fetch_host.sh'
JOB = 'tools/test_yonder_fetch_job_host.sh'
YONDER = 'tools/test_yonder_host.sh'
SCRIPTS = 'tools/test_yonder_scripts_host.sh'

# (name, file, old, new, harness). Each breaks one rule the design states;
# none supplies a replacement expectation.
mutants = [
    # connection_reusable, clause by clause (RFC 9112 § 9.3)
    ('rule-length-framed', POOL_C,
     'return (f->framing == HTTP_FRAMING_LENGTH || f->framing == HTTP_FRAMING_CHUNKED) && f->consumed;',
     'return (f->framing == HTTP_FRAMING_CHUNKED) && f->consumed;', FETCH),
    ('rule-chunked', POOL_C,
     'return (f->framing == HTTP_FRAMING_LENGTH || f->framing == HTTP_FRAMING_CHUNKED) && f->consumed;',
     'return (f->framing == HTTP_FRAMING_LENGTH) && f->consumed;', FETCH),
    ('rule-read-to-close-kept', POOL_C,
     'return (f->framing == HTTP_FRAMING_LENGTH || f->framing == HTTP_FRAMING_CHUNKED) && f->consumed;',
     'return f->consumed;', FETCH),
    ('rule-bodiless', POOL_C, '    if (f->bodiless)\n        return true;', '    if (false)\n        return true;', FETCH),
    ('rule-response-close', POOL_C,
     'if (f->request_close || f->response_close || !f->request_whole)',
     'if (f->request_close || !f->request_whole)', FETCH),
    ('rule-request-close', POOL_C,
     'if (f->request_close || f->response_close || !f->request_whole)',
     'if (f->response_close || !f->request_whole)', FETCH),
    ('rule-request-whole', POOL_C,
     'if (f->request_close || f->response_close || !f->request_whole)',
     'if (f->request_close || f->response_close)', FETCH),
    ('rule-response-http11', POOL_C,
     'if (!f->request_http11 || !f->response_http11)', 'if (!f->request_http11)', FETCH),
    ('rule-transport', POOL_C,
     'if (!f->transport_ok || f->leftover)', 'if (f->leftover)', FETCH),
    ('rule-leftover', POOL_C,
     'if (!f->transport_ok || f->leftover)', 'if (!f->transport_ok)', FETCH),
    # The facts the rule is handed
    # (`bodiless` itself has no mutant here: body_prepare already frames a
    # HEAD's answer, a 204 and a 304 as empty, so `consumed` holds for them
    # with or without it; rule-bodiless proves the clause in the rule.)
    ('facts-abandoned-body', FETCH_C,
     '        x->consumed = !f->wire_unread &&',
     '        x->consumed = true || !f->wire_unread ||', FETCH),
    ('facts-205-unread', FETCH_C,
     '        f->wire_unread = f->reply.status == 205 &&', '        f->wire_unread = false &&', FETCH),
    ('facts-leftover', FETCH_C,
     '    x->leftover = f->stream.next < f->stream.have;', '    x->leftover = false;', FETCH),
    ('facts-cancelled', FETCH_C,
     "                      !(f->over && f->status != OS64_FETCH_OK) && !cancelled(f) &&",
     "                      !(f->over && f->status != OS64_FETCH_OK) &&", FETCH),
    ('facts-tls-transport', FETCH_C,
     "!cancelled(f) &&\n                      fetch_transport_reusable(&f->io);",
     "!cancelled(f);", FETCH),
    ('facts-sent-whole', FETCH_C,
     '    f->sent_whole = head_sent == os64_strlen(request) &&',
     '    f->sent_whole = true || head_sent == os64_strlen(request) ||', FETCH),
    ('redirect-closes-instead', FETCH_C,
     '        release_connection(f, false);\n        f->have_head = false;',
     '        fetch_transport_close(&f->io, false);\n        f->connected = false;\n        f->have_head = false;', FETCH),
    # What a reply says
    ('reply-http10-is-11', HTTP_C,
     "line[7] >= '1' && line[7] <= '9'", "line[7] >= '0' && line[7] <= '9'", FETCH),
    ('reply-connection-close', HTTP_C,
     "                to_lower(value[from + 4]) == 'e')\n                out->connectionClose = true;",
     "                to_lower(value[from + 4]) == 'e')\n                (void)out;", FETCH),
    ('reply-connection-unreadable', HTTP_C,
     '    if (os64_streq_nocase(name, "Connection"))\n        out->connectionClose = true;', '    (void)out;', FETCH),
    # The probe at the take, and adoption
    ('probe-plain-trusts', TRANSPORT_C,
     'return os64_read_for(io->handle, &probe, 1, 0) == OS64_ERR_TIMEOUT;',
     '(void)probe;\n        return true;', FETCH),
    ('adopt-received-kept', TRANSPORT_C, '    io->received = 0;\n', '', FETCH),
    # The pool
    ('pool-never-expires', POOL_C,
     'return idle_past(c, now, FETCH_POOL_IDLE_MS);', 'return false && idle_past(c, now, FETCH_POOL_IDLE_MS);', FETCH),
    ('pool-per-key-cap', POOL_C, 'bool may = of_key < FETCH_POOL_PER_KEY;', 'bool may = of_key <= FETCH_POOL_PER_KEY;', FETCH),
    ('pool-evicts-newest', POOL_C,
     'if (*oldest == FETCH_POOL_TOTAL || c->kept_at < s_conns[*oldest]->kept_at)',
     'if (*oldest == FETCH_POOL_TOTAL || c->kept_at > s_conns[*oldest]->kept_at)', FETCH),
    ('pool-takes-oldest', POOL_C,
     '(best == NULL || c->kept_at > best->kept_at))', '(best == NULL || c->kept_at < best->kept_at))', FETCH),
    ('key-trust', POOL_C, '           a->trust == b->trust && os64_streq(a->host, b->host);',
     '           os64_streq(a->host, b->host);', FETCH),
    # (`tls` in the key has no mutant: every TLS key carries the store it
    # was verified under and every plain key none, so `trust` alone already
    # tells them apart.)
    ('key-proxy-is-origin', FETCH_C,
     'os64_strcopy(k->host, sizeof(k->host), f->proxy.inUse ? f->proxy.host : f->current.host);',
     'os64_strcopy(k->host, sizeof(k->host), f->current.host);', FETCH),
    ('dial-no-eviction', FETCH_C,
     'if (conn == OS64_NET_ERR_NO_RESOURCES && !cancelled(f) && fetch_pool_evict_one())',
     'if (false && conn == OS64_NET_ERR_NO_RESOURCES && !cancelled(f) && fetch_pool_evict_one())', FETCH),
    ('evict-one-newest', POOL_C,
     '(oldest == FETCH_POOL_TOTAL || s_conns[i]->kept_at < s_conns[oldest]->kept_at))',
     '(oldest == FETCH_POOL_TOTAL || s_conns[i]->kept_at > s_conns[oldest]->kept_at))', POOL),
    ('clock-before-lock', POOL_C,
     '        os64_lock_acquire(&s_lock);\n        bool timed = clock_now(&now);',
     '        bool timed = clock_now(&now);\n        os64_lock_acquire(&s_lock);', POOL),
    ('clock-contradiction-trusted', POOL_C,
     '    if (now->ticks < c->kept_at)\n        return true;', '    if (now->ticks < c->kept_at)\n        return false;', FETCH),
    # The cold read's survivors (its mut.py), each now with a case
    ('retry-head-path', FETCH_C,
     '        *again = retry_on_fresh(f);\n        if (hrc == HTTP_HEAD_SOURCE && f->io.silent) {',
     '        *again = retry_on_fresh(f) && hrc == HTTP_HEAD_STATUS;\n        if (hrc == HTTP_HEAD_SOURCE && f->io.silent) {',
     FETCH),
    ('retry-body-dropped', FETCH_C,
     'bool head_done = false, body_done = !sends_body(f) || !f->opt.body_len;',
     'bool head_done = false, body_done = fresh || !sends_body(f) || !f->opt.body_len;', FETCH),
    ('probe-tls-trusts', TRANSPORT_C,
     '    os64_tls_status_t stepped = os64_tls_transport_step(io->tls, 0);\n    return live(stepped) && fetch_transport_reusable(io);',
     '    return true;', FETCH),
    ('probe-refused-not-closed', FETCH_C,
     '            fetch_transport_close(&io, false);\n            fetch_pool_gone(conn);\n            continue;',
     '            fetch_pool_gone(conn);\n            continue;', FETCH),
    ('redirect-courtesy-kept', FETCH_C,
     'x->consumed = x->framing == HTTP_FRAMING_LENGTH && f->reply.length == 0;', 'x->consumed = true;', FETCH),
    ('sent-whole-head-only', FETCH_C,
     '    f->sent_whole = head_sent == os64_strlen(request) &&\n                    (!sends_body(f) || body_sent == f->opt.body_len);',
     '    f->sent_whole = (!sends_body(f) || body_sent == f->opt.body_len);', FETCH),
    # (wire_unread's HEAD clause has no mutant: a HEAD's answer is bodiless,
    # which the rule keeps whatever `consumed` says.)
    ('transport-ok-over', FETCH_C,
     '!(f->over && f->status != OS64_FETCH_OK) && !cancelled(f) &&', '!cancelled(f) &&', FETCH),
    ('pool-drain-skips', POOL_C,
     '    for (size_t i = 0; i < FETCH_POOL_TOTAL; i++)\n        if (s_conns[i] != NULL && idle(s_conns[i]))\n            leave(&out, i);\n    if (out.n != 0)',
     '    for (size_t i = 1; i < FETCH_POOL_TOTAL; i++)\n        if (s_conns[i] != NULL && idle(s_conns[i]))\n            leave(&out, i);\n    if (out.n != 0)', POOL),
    ('pool-take-unlocked', POOL_C,
     '        os64_lock_acquire(&s_lock);\n        bool timed = clock_now(&now);', '        bool timed = clock_now(&now);', POOL),
    ('pool-evicted-not-closed', POOL_C,
     '        fetch_transport_close(&out->conn[i]->io, false);\n', '', POOL),
    ('pool-keeps-cancellation', POOL_C,
     '    conn->io.cancelled = NULL;\n    conn->io.cancel_ctx = NULL;\n', '', POOL),
    # The cap and the wait (HTTP2.md § 2.2)
    ('cap-counts-what-is-in-use-only', POOL_C, 'of_key += mine;', 'of_key += mine && !idle(c);', POOL),
    ('cap-a-dialling-slot-looks-kept', POOL_C, 'return c->refs == 0 && !c->dialling;', 'return c->refs == 0;', POOL),
    ('cap-table-full-waits-behind-an-idle-one', POOL_C,
     'while (!behind && !admitted) {', 'while (false) {', POOL),
    ('cap-key-full-waits-behind-its-own-idle-one', POOL_C,
     'if (!may && oldest_idle_of_key != FETCH_POOL_TOTAL) {', 'if (false) {', POOL),
    ('cap-a-retry-takes-a-kept-one', POOL_C, '&& !fresh && !idle_past(c, &now, idle_most_ms)', '&& (fresh || !fresh) && !idle_past(c, &now, idle_most_ms)', POOL),
    ('wait-node-left-in-the-list', POOL_C, '            *link = w->node.next;\n            break;', '            break;', POOL),
    ('wait-a-put-rings-nobody', POOL_C,
     '    // Kept or gone, it is a connection a waiter can use or a slot one can.\n    ring_waiters();', '', POOL),
    ('wait-a-departure-rings-nobody', POOL_C, '            s_conns[i] = NULL;\n    ring_waiters();', '            s_conns[i] = NULL;', POOL),
    ('wait-one-waiter-rung', POOL_C,
     '    for (fetch_pool_wait_t *w = s_waiters; w != NULL; w = w->node.next)\n        os64_bell_ring(w->bell);',
     '    if (s_waiters != NULL)\n        os64_bell_ring(s_waiters->bell);', POOL),
    ('wait-parks-though-cancelled', POOL_C,
     '        else if (wait->cancelled != NULL && wait->cancelled(wait->cancel_ctx))\n            ended = FETCH_POOL_INTERRUPTED;', '', POOL),
    ('wait-a-cancelled-fetch-asks-again', POOL_C,
     '        if (wait->cancelled != NULL && wait->cancelled(wait->cancel_ctx)) {\n            again = false;',
     '        if (false) {\n            again = false;', POOL),
    ('wait-never-looks-up', POOL_C, 'bool look = left > FETCH_POOL_LOOK_MS;', 'bool look = false;', POOL),
    ('wait-a-look-is-the-patience-run-out', POOL_C,
     'if (rung == 1 || rung == OS64_INTERRUPTED || (rung == OS64_ERR_TIMEOUT && look))',
     'if (rung == 1 || rung == OS64_INTERRUPTED)', POOL),
    ('wait-cancelled-and-timed-out-is-a-refusal', POOL_C,
     '        if (wait->cancelled != NULL && wait->cancelled(wait->cancel_ctx)) {\n            again = false;',
     '        if (again && wait->cancelled != NULL && wait->cancelled(wait->cancel_ctx)) {\n            again = false;', POOL),
    ('wait-never-for-the-table', POOL_C, 'wait->for_the_table = may;', 'wait->for_the_table = false;', POOL),
    ('fetch-table-wait-blames-the-host', FETCH_C, 'if (wait.for_the_table)', 'if (false)', FETCH),
    ('wait-patience-not-counted-by-the-clock', POOL_C,
     '        else if (so_far >= wait->patience_ms)\n            ended = FETCH_POOL_TIMED_OUT;', '', POOL),
    ('dialled-stays-nobodys', POOL_C, '    conn->dialling = false;\n    conn->refs = 1;', '    conn->dialling = false;', POOL),
    ('put-stays-in-use', POOL_C, '    conn->refs = 0;\n    if (clock_now(&now))', '    if (clock_now(&now))', POOL),
    ('fetch-never-says-dialled', FETCH_C, '            fetch_pool_dialled(conn);\n', '', FETCH),
    ('fetch-failed-dial-keeps-its-slot', FETCH_C,
     '                fetch_pool_gone(conn);      // dial closed what it opened\n', '', FETCH),
    ('fetch-dropped-connection-keeps-its-slot', FETCH_C,
     '        f->connected = false;\n        fetch_pool_gone(f->conn);', '        f->connected = false;', FETCH),
    ('fetch-closed-connection-keeps-its-slot', FETCH_C,
     '    fetch_transport_close(&f->io, normal);\n    fetch_pool_gone(conn);', '    fetch_transport_close(&f->io, normal);\n    (void)conn;', FETCH),
    ('fetch-refused-probe-keeps-its-slot', FETCH_C,
     '            fetch_transport_close(&io, false);\n            fetch_pool_gone(conn);\n            continue;',
     '            fetch_transport_close(&io, false);\n            continue;', FETCH),
    ('fetch-bell-never-closed', FETCH_C, '    os64_bell_close(&f->bell);', '', FETCH),
    ('fetch-wait-sentence-lost', FETCH_C,
     "d->why[0] != '\\0' ? d->why : os64_dial_reason(d->dial));", 'os64_dial_reason(d->dial));', FETCH),
    # The retry rule
    ('retry-never', FETCH_C,
     'return f->reused && f->io.received == 0 && !f->io.silent && !cancelled(f) && idempotent(f);',
     'return false && idempotent(f);', FETCH),
    ('retry-any-method', FETCH_C,
     'return f->reused && f->io.received == 0 && !f->io.silent && !cancelled(f) && idempotent(f);',
     'return f->reused && f->io.received == 0 && !f->io.silent && !cancelled(f) && (idempotent(f) || true);',
     FETCH),
    ('retry-fresh-too', FETCH_C,
     'return f->reused && f->io.received == 0 && !f->io.silent && !cancelled(f) && idempotent(f);',
     'return f->io.received == 0 && !f->io.silent && !cancelled(f) && idempotent(f);', FETCH),
    ('retry-after-bytes', FETCH_C,
     'return f->reused && f->io.received == 0 && !f->io.silent && !cancelled(f) && idempotent(f);',
     'return f->reused && !f->io.silent && !cancelled(f) && idempotent(f);', FETCH),
    ('retry-silence', FETCH_C,
     'return f->reused && f->io.received == 0 && !f->io.silent && !cancelled(f) && idempotent(f);',
     'return f->reused && f->io.received == 0 && !cancelled(f) && idempotent(f);', FETCH),
    ('retry-post-listed', FETCH_C,
     'static const char *const kOnce[] = {"GET", "HEAD", "OPTIONS", "PUT", "DELETE"};',
     'static const char *const kOnce[] = {"GET", "HEAD", "OPTIONS", "PUT", "DELETE", "POST"};', FETCH),
    ('retry-unsaid', FETCH_C,
     'os64_snprintf(out + have, cap - have, " (retried once%s)", where);',
     'os64_snprintf(out + have, cap - have, "%s", "");', FETCH),
    # The request writer
    ('408-not-retried', FETCH_C, '        *again = !cancelled(f);\n', '        *again = false;\n', FETCH),
    ('408-heard', FETCH_C,
     '    if (f->h2 == NULL && timed_out_while_kept(f))\n        return;\n    if (f->opt.on_header != NULL)',
     '    if (f->opt.on_header != NULL)', FETCH),
    ('408-fresh-retried', FETCH_C,
     'return f->reply.status == 408 && f->reused && idempotent(f);', 'return f->reply.status == 408 && idempotent(f);',
     FETCH),
    ('store-read-every-fetch', POOL_C, '    if (s_trust == NULL) {', '    if (true) {', FETCH),
    ('store-read-unlocked', POOL_C,
     '    os64_tls_store_status_t status = OS64_TLS_STORE_OK;\n    os64_lock_acquire(&s_trust_lock);',
     '    os64_tls_store_status_t status = OS64_TLS_STORE_OK;', POOL),
    ('store-failure-kept', POOL_C,
     '        if (status == OS64_TLS_STORE_OK)\n            s_trust = read;',
     '        s_trust = read ? read : (os64_tls_trust *)&s_trust;', FETCH),
    ('retry-count-flat', FETCH_C, '            f->retried++;', '            f->retried = 1;', FETCH),
    ('connect-allowed', HTTP_C, '    if (name_in(name, len, tunnel, 1))\n        return false;',
     '    (void)tunnel;', FETCH),
    ('writer-no-keep-alive', HTTP_C,
     'case 3: if (!x->keep_alive) continue;', 'case 3: if (true) continue;', FETCH),
    ('writer-order-ignored', HTTP_C,
     '    const char *order = extras->order != NULL ? extras->order : "";',
     '    const char *order = "";', FETCH),
    ('writer-order-repeats', HTTP_C,
     'if (len == 0 || name_listed(order, name, name, len) ||',
     'if (len == 0 ||', FETCH),
    ('writer-tail-repeats', HTTP_C,
     'if (!name_listed(order, NULL, line.name, line.name_len) && !put(ctx, &line))',
     'if (!put(ctx, &line))', FETCH),
    ('writer-order-unjudged', HTTP_C,
     '    if (!order_clean(extras->order))\n        return false;', '    (void)order_clean;', FETCH),
    # libway and the fetch job
    ('way-order-no-cors-as-cors', ORIGIN_C,
     'return m->mode == WAY_MODE_NO_CORS ? WAY_ORDER_NO_CORS : WAY_ORDER_CORS;', 'return WAY_ORDER_CORS;', WAYO),
    ('way-order-preflight-as-request', ORIGIN_C,
     '    if (m->preflight)\n        return WAY_ORDER_PREFLIGHT;\n', '', WAYO),
    ('way-order-reload-as-a-pages', ORIGIN_C, 'return m->reload || m->unopened ?', 'return m->unopened ?', YONDER),
    ('way-order-window-alone-as-a-pages', ORIGIN_C, 'return m->reload || m->unopened ?', 'return m->reload ?', YONDER),
    ('way-order-no-browser-row', ORIGIN_C,
     '    if (order == WAY_ORDER_BROWSER && id->order[order] == NULL)\n        order = WAY_ORDER_NAVIGATE;\n', '', YONDER),
    ('agent-browser-order-is-the-pages', AGENT_C,
     '[WAY_ORDER_BROWSER] = kChromeBrowser', '[WAY_ORDER_BROWSER] = 0 ? kChromeBrowser : kChromeNavigate', YONDER),
    ('way-keep-alive-ignored', ORIGIN_C,'    return id != NULL && id->keep_alive;', '    return false && id;', WAYO),
    ('way-hooks-accept', LOAD_C, '    if (accept != NULL)\n        opt->accept = accept;', '    (void)accept;', WAYF),
    ('way-hooks-order', LOAD_C,
     '    opt->order = way_identity_order(hooks->identity, &hooks->metadata);', '', WAYF),
    ('way-navigation-accept', LOAD_C,
     '    if (preset != NULL) {\n        opt.accept = preset;', '    if (false) {\n        opt.accept = preset;', WAYF),
    ('way-navigation-order', LOAD_C,
     '    opt.order = way_identity_order(s->identity, &s->metadata);', '', WAYF),
    ('job-preflight-order', JOB_C,
     '    way_metadata_t m = h->preflight ? way_metadata_preflight(&h->metadata) : h->metadata;\n    opt->order',
     '    way_metadata_t m = h->metadata;\n    opt->order', JOB),
    ('job-fetch-accept', JOB_C,
     '        if (fields->accepts == 0 && preset != NULL)', '        if (false && preset != NULL)', JOB),
    # Whose client hints go (WORKERS.md § Fetch)
    ('hints-from-a-worker', ORIGIN_C, '!m->from_worker && ', '', WAYO),
    ('hints-by-the-destination', ORIGIN_C, '!m->from_worker && ', 'm->dest != WAY_DEST_EMPTY && ', WAYO),
    ('hints-with-a-workers-script', ORIGIN_C, ' && m->dest != WAY_DEST_WORKER;', ';', WAYO),
    ('hints-with-a-preflight', ORIGIN_C,
     'trustworthy && !m->preflight && ', 'trustworthy && ', WAYO),
    ('hints-the-job-forgets-the-worker', JOB_C, '    h.metadata.from_worker = job->worker != 0;\n', '', JOB),
    ('hints-every-job-is-a-workers', JOB_C,
     'h.metadata.from_worker = job->worker != 0;', 'h.metadata.from_worker = true;', JOB),
    # The table
    ('table-chrome-webp', AGENT_C,
     '[WAY_DEST_IMAGE] = "image/*,*/*;q=0.8"', '[WAY_DEST_IMAGE] = "image/webp,image/*,*/*;q=0.8"', YONDER),
    ('table-chrome-order', AGENT_C,
     '"Connection, Content-Length, sec-ch-ua-platform, User-Agent, sec-ch-ua, sec-ch-ua-mobile, Accept, "',
     '"Connection, Content-Length, User-Agent, sec-ch-ua-platform, sec-ch-ua, sec-ch-ua-mobile, Accept, "', YONDER),
    ('table-firefox-cors-connection', AGENT_C,
     '"User-Agent, Accept, Accept-Language, Accept-Encoding, Referer, Origin, Connection, Sec-Fetch-Dest, "',
     '"User-Agent, Accept, Accept-Language, Accept-Encoding, Connection, Referer, Origin, Sec-Fetch-Dest, "',
     YONDER),
    ('table-chrome-silent', AGENT_C,
     '.fresh_cache_control = "max-age=0", .keep_alive = true,', '.fresh_cache_control = "max-age=0",', YONDER),
    # A preset named in yonder.conf or typed in the Settings window
    ('agent-name-is-literal', AGENT_C,
     '        if (os64_streq(text, kPresets[i].name))\n            return kPresets[i].agent;', '        ;', YONDER),
    ('agent-name-any-is-the-first', AGENT_C,
     '        if (os64_streq(text, kPresets[i].name))\n', '        if (os64_streq(text, kPresets[i].name) || text[0] != 0)\n', YONDER),
    ('agent-name-not-in-the-file', AGENT_C, '    return yonder_agent_named(agent);', '    return agent;', YONDER),
    ('agent-retired-is-its-name', AGENT_C, '            return yonder_agent_named(kRetired[i].now);',
     '            return kRetired[i].now;', YONDER),
    ('agent-name-typed-is-literal', SETTINGS_C, 'yonder_agent_keep(yonder_agent_named(typed))',
     'yonder_agent_keep(typed)', SCRIPTS),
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
                result = subprocess.run(['bash', str(root / harness)], cwd=root, stdout=out, stderr=out, timeout=900)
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

print(f'\nkeep-alive mutants: {len(caught)} caught, {len(missed)} missed, {len(unbuilt)} did not build')
if missed:
    print('missed: ' + ', '.join(missed))
if unbuilt:
    print('did not build: ' + ', '.join(unbuilt))
sys.exit(1 if missed or unbuilt else 0)
