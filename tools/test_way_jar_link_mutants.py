#!/usr/bin/env python3
"""One deliberate break at a time to a jar's changes told over a window's
links (userland/libway/jar.c § Linked windows, and the stamps where the
jar changes), against tools/test_way_host.sh: a mutant is CAUGHT when the
suite fails, MISSED when it passes, which means a test is missing and gets
written. A build failure is neither: every mutant must build under the
suite's -Werror. A mutant that loops forever is caught by the timeout. A
name is lowercase letters, digits and hyphens, the only names
mutants_parallel.py's verdict line reads.

What is broken: what is stamped (a set, a site's removal, a limit's
eviction stamped ahead of its set, Clear, the expiry of a version a link
may not have heard and not of one every link has; not a line of the file,
which outranks a removal not yet told), the ring (once a tell, never for
the watch's own stamps), the telling (stamp order, the room, the cursor
through changes gone before their tell, `skip`, a jar not watched or
refusing), the applying (the expired purged first, `from` carried on,
numbered for the file, a set that changes nothing, a replacement's age, a
set expired on the way as a removal told on, the limits, a removal noted
for the file), the record's format (each bound, read whole before
anything changes), the watch's start, and forgetting what every link has
heard.

Not broken, because no test could tell: an empty path refused (its first
byte is then the flags', never '/'); a replacement there was no memory to
store told as a removal (the cookie is gone either way); an unheard
expiry's removal told back to the link the cookie came from (that link's
own copy has expired too, so it lets the removal go by); `heard` reset at
an unwatch (stamps given after it are past any `heard` from before); and
an applied record's purge skipped by a jar refusing cookies (it sends
none, and the expired go at its next hear).

Each mutant is applied to the tree's copy of the file, the suite is run,
and the file is put back from the bytes read before the change, checked
byte for byte, whatever happens. Run it from a clean tree, and never
beside another harness that edits the same tree; the per-mutant logs are
in --logs.
"""
import argparse
import pathlib
import re
import subprocess
import sys

parser = argparse.ArgumentParser()
parser.add_argument('--logs', type=pathlib.Path, default=pathlib.Path('/tmp/way-jar-link-mutants'))
parser.add_argument('--only', help='run the mutants whose name contains this')
args = parser.parse_args()
root = pathlib.Path(__file__).resolve().parent.parent
args.logs.mkdir(parents=True, exist_ok=True)

JAR = 'userland/libway/jar.c'
CASES = 'bash tools/test_way_host.sh'

mutants = [
    # What is stamped.
    ('set-not-stamped', '    c->told = next_stamp(jar);\n    c->from = from;\n    told_forget(jar, c);',
     '    (void)from;\n    told_forget(jar, c);'),
    ('set-keeps-a-removal', '    c->from = from;\n    told_forget(jar, c);\n}', '    c->from = from;\n}'),
    ('site-removal-untold', '        if (same >= 0)\n            link_gone(jar, h.name, h.nlen, domain, h.path, !h.have_domain, 0);\n', ''),
    ('eviction-untold', '    if (!expired)\n        link_gone(', '    if (false)\n        link_gone('),
    ('expiry-told', '    if (!expired)\n        link_gone(', '    if (true)\n        link_gone('),
    ('unheard-expiry-untold', '    else if (c->told > jar->heard)', '    else if (false && c->told > jar->heard)'),
    ('heard-expiry-told', '    else if (c->told > jar->heard)', '    else if (c->told > 0)'),
    ('heard-not-kept', '    jar->heard = oldest;\n', ''),
    ('clear-untold', '        link_gone(jar, c->name, os64_strlen(c->name), c->domain, c->path, c->host_only, 0);\n        os64_free(c->name);',
     '        os64_free(c->name);'),
    ('a-line-keeps-a-removal', '        if (read && !mine)\n            told_forget(jar, &c);\n', ''),
    ('unwatched-stamps', '    if (!jar->watching)\n        return;\n    c->told = next_stamp(jar);', '    c->told = next_stamp(jar);'),
    ('stamps-not-counted', '    __atomic_store_n(&jar->tells, stamp, __ATOMIC_RELEASE);\n', ''),
    # The ring.
    ('ring-every-change', '    if (!jar->rung) {\n        jar->rung = true;', '    if (true) {\n        jar->rung = true;'),
    ('ring-never', '        jar->ring_owed = jar->ring != NULL;', '        jar->ring_owed = false;'),
    ('tell-keeps-the-ring-spent', '    jar->rung = false;\n    if (!jar->watching || jar->refusing) {', '    if (!jar->watching || jar->refusing) {'),
    ('watch-stamps-spend-the-ring', '        jar->rung = jar->ring_owed = false;\n    }\n    jar->ring = ring;', '    }\n    jar->ring = ring;'),
    ('a-read-purge-keeps-its-ring', '    jar_unlock(jar);\n    return used;', '    os64_lock_release(&jar->lock);\n    return used;'),
    ('a-refused-hear-keeps-its-ring',
     'path_match(h.path, os64_strlen(h.path), c->path)) {\n            jar_unlock(jar);\n            return;',
     'path_match(h.path, os64_strlen(h.path), c->path)) {\n            os64_lock_release(&jar->lock);\n            return;'),
    ('the-overlay-keeps-its-ring', '    ring_call(ring_to);\n', '    (void)ring_to;\n'),
    ('a-forgotten-removal-is-not-counted', '        told_drop(jar, oldest);\n        jar->forgotten++;\n',
     '        told_drop(jar, oldest);\n'),
    ('a-broken-tell-is-counted', '            return -1;\n    return n;\n}', '            return n;\n    return n;\n}'),
    # Telling.
    ('stamp-order-ignored', '    by_stamp(t, t + n, n);\n', '    (void)by_stamp;\n'),
    ('pieces-overrun-the-room', '        if (used + size > cap)', '        if (used > cap)'),
    ('through-the-last-taken', '    *through = take == n ? jar->tells : upto;', '    *through = upto;'),
    ('skip-ignored', '            if (skip == 0 || c->from != skip)\n                at = write_set(at, c);',
     '            at = write_set(at, c);'),
    ('skip-zero-skips-this-jar', '            if (skip == 0 || c->from != skip)\n                at = write_set(at, c);',
     '            if (c->from != skip)\n                at = write_set(at, c);'),
    ('skip-gone-ignored', '            if (skip == 0 || g->from != skip)\n                at = write_gone(at, g);',
     '            at = write_gone(at, g);'),
    ('refusing-jar-tells', '    if (!jar->watching || jar->refusing) {', '    if (!jar->watching) {'),
    ('refusing-jar-through-nothing', '        if (jar->watching)\n            *through = jar->tells;\n', ''),
    # Applying.
    ('from-not-carried', '    counts->evicted += stored(jar, n, from);', '    counts->evicted += stored(jar, n, (uint8_t)(from & 0));'),
    ('gone-from-not-carried', '    link_gone(jar, c->name, os64_strlen(c->name), c->domain, c->path, c->host_only, from);',
     '    link_gone(jar, c->name, os64_strlen(c->name), c->domain, c->path, c->host_only, (uint8_t)(from & 0));'),
    ('removal-not-told-on', '    link_gone(jar, c->name, os64_strlen(c->name), c->domain, c->path, c->host_only, from);\n', '    (void)from;\n'),
    ('applied-not-numbered', '    if (n->expiry != INT64_MAX || was_kept) {\n        n->changed = ++jar->changes;',
     '    if (false && (n->expiry != INT64_MAX || was_kept)) {\n        n->changed = ++jar->changes;'),
    ('same-replaced', '            counts->same++;\n            return;\n        }\n        created = o->created;',
     '            counts->same++;\n        }\n        created = o->created;'),
    ('same-ignores-the-value', '        if (os64_strlen(o->value) == e->vlen && os64_memcmp(o->value, e->value, e->vlen) == 0 &&\n            o->expiry',
     '        if (o->expiry'),
    ('same-ignores-the-expiry', '            o->expiry == e->expiry && o->secure == secure', '            o->secure == secure'),
    ('same-ignores-the-flags', ' o->secure == secure && o->http_only == http_only &&', ''),
    ('same-ignores-samesite', '            o->same_site == (SameSite)e->same_site) {', '            true) {'),
    ('replacement-takes-the-told-age', '        created = o->created;\n        order = o->order;', '        order = o->order;'),
    ('new-made-now', '    int64_t created = e->created;', '    int64_t created = now;'),
    ('expired-set-kept', '    if (e->expiry <= now) {\n        if (same >= 0)', '    if (false && e->expiry <= now) {\n        if (same >= 0)'),
    ('expired-set-purged-untold', '        if (same >= 0)\n            removed(jar, same, from, counts);\n        else',
     '        if (same >= 0)\n            let_go(jar, same, true);\n        else'),
    ('limits-not-held', '    enforce_limits(jar, c->domain);\n    int32_t evicted', '    int32_t evicted'),
    ('evictions-uncounted', '    counts->evicted += stored(jar, n, from);', '    (void)stored(jar, n, from);'),
    ('eviction-stamped-after-its-set', '    enforce_limits(jar, c->domain);\n    int32_t evicted = before - jar->n;\n    c = cookie_of(jar, block);\n    if (c != NULL)\n        link_set(jar, c, from);',
     '    link_set(jar, c, from);\n    enforce_limits(jar, c->domain);\n    int32_t evicted = before - jar->n;\n    (void)cookie_of(jar, block);'),
    ('stored-cookie-not-found-again', '    c = cookie_of(jar, block);\n', '    (void)cookie_of(jar, block);\n'),
    ('applied-set-no-purge', '    if (!jar->refusing)\n        purge_expired(jar, now);\n    for (size_t at', '    for (size_t at'),
    ('removal-not-noted-for-the-file', '    if (c->expiry != INT64_MAX || c->changed != 0)\n        gone_note(jar, c);\n    link_gone(',
     '    link_gone('),
    ('removal-keeps-the-cookie', '    drop(jar, i);\n    counts->removed++;', '    counts->removed++;'),
    ('refusing-jar-applies', '        if (jar->refusing) {\n            counts->dropped++;', '        if (false) {\n            counts->dropped++;'),
    # The record's format.
    ('format-read-as-applied', '    for (size_t at = 0; at < length;)\n        if (!change_read(bytes, length, &at, &e))\n            return false;\n', ''),
    ('format-from-zero-taken', '    if (jar == NULL || from == 0 || (bytes == NULL && length > 0))', '    if (jar == NULL || (bytes == NULL && length > 0))'),
    ('format-op-unchecked', ' || (e->op != CHANGE_SET && e->op != CHANGE_GONE))', ')'),
    ('format-empty-set-taken', '    if ((e->op == CHANGE_SET && bytes == 0) || bytes > WAY_COOKIE_BYTES_MAX ||', '    if (bytes > WAY_COOKIE_BYTES_MAX ||'),
    ('format-bytes-unbounded', '(e->op == CHANGE_SET && bytes == 0) || bytes > WAY_COOKIE_BYTES_MAX ||', '(e->op == CHANGE_SET && bytes == 0) ||'),
    ('format-bytes-off-by-one', ' || bytes > WAY_COOKIE_BYTES_MAX ||', ' || bytes >= WAY_COOKIE_BYTES_MAX ||'),
    ('format-name-unclean', ' !clean(e->name, e->nlen) ||\n        !clean(e->value, e->vlen))', '\n        !clean(e->value, e->vlen))'),
    ('format-value-unclean', ' !clean(e->name, e->nlen) ||\n        !clean(e->value, e->vlen))', ' !clean(e->name, e->nlen))'),
    ('format-empty-domain', '    if (e->dlen == 0 || e->dlen >= OS64_URL_HOST_MAX', '    if (e->dlen >= OS64_URL_HOST_MAX'),
    ('format-domain-off-by-one', ' || e->dlen >= OS64_URL_HOST_MAX ||', ' || e->dlen >= OS64_URL_HOST_MAX - 1 ||'),
    ('format-domain-control', ' || !domain_ok(e->domain, e->dlen))', ' || (false && !domain_ok(e->domain, e->dlen)))'),
    ('format-path-unrooted', " || e->path[0] != '/' ||", ' ||'),
    ('format-path-off-by-one', ' || e->plen >= OS64_URL_PATH_MAX ||', ' || e->plen >= OS64_URL_PATH_MAX - 1 ||'),
    ('format-path-nul', "        os64_memchr(e->path, '\\0', e->plen) != NULL)", '        false)'),
    ('format-flags-unchecked', '    return (e->flags & ~flags) == 0 && e->same_site <= SAMESITE_STRICT;', '    return ((e->flags & ~flags) == 0 || true) && e->same_site <= SAMESITE_STRICT;'),
    ('format-removal-flags-as-sets', ' : FLAG_HOST_ONLY;\n    return', ' : (FLAG_HOST_ONLY | FLAG_SECURE | FLAG_HTTP_ONLY);\n    return'),
    ('format-samesite-unbounded', '    return (e->flags & ~flags) == 0 && e->same_site <= SAMESITE_STRICT;', '    return (e->flags & ~flags) == 0;'),
    # The watch, and what every link has heard.
    ('watch-stamps-the-file-held', '            if (whole || c->changed != 0 || !round_trips(c, now, line))',
     '            if (true || whole || c->changed != 0 || !round_trips(c, now, line))'),
    ('watch-whole-ignored', '            if (whole || c->changed != 0 || !round_trips(c, now, line))',
     '            if ((false && whole) || c->changed != 0 || !round_trips(c, now, line))'),
    ('watch-skips-unsaved-changes', '            if (whole || c->changed != 0 || !round_trips(c, now, line))',
     '            if (whole || !round_trips(c, now, line))'),
    ('watch-skips-file-removals', '            link_gone(jar, g->name, os64_strlen(g->name), g->domain, g->path, g->host_only, 0);\n', ''),
    ('told-forgets-all', '        if (jar->told_gone[i].told <= oldest)', '        if (true || jar->told_gone[i].told <= oldest)'),
    ('told-forgets-none', '        if (jar->told_gone[i].told <= oldest)', '        if (false && jar->told_gone[i].told <= oldest)'),
]

path = root / JAR
caught, missed, unbuilt = [], [], []
for name, old, new in mutants:
    if args.only and args.only not in name:
        continue
    original = path.read_bytes()
    text = original.decode()
    if text.count(old) != 1:
        print(f'{name}: the text to break is not found once in {JAR}', file=sys.stderr)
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
            print(f'{name}: {JAR} WAS NOT RESTORED', file=sys.stderr)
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

print(f'\njar link mutants: {len(caught)} caught, {len(missed)} missed, {len(unbuilt)} did not build')
if missed:
    print('missed: ' + ', '.join(missed))
if unbuilt:
    print('did not build: ' + ', '.join(unbuilt))
sys.exit(1 if missed or unbuilt else 0)
