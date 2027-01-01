#!/usr/bin/env python3
"""The root snapshot tool's own rules, on copies of the shipped snapshot.

check_tls_public_roots.py judges the snapshot; this proves the judge and the
generator keep the promises a snapshot depends on, by the tables in
TLS_PUBLIC_ROOTS.md § How the snapshot is judged. Every claim the judge
derives again is tampered with and must be refused by name. History the
source cannot give back (the roots removed upstream, what they were then)
only grows on every generation path, chained snapshots included, and is
refused when missing. A bundle is read as the loader
reads it, CRLF and an unterminated last line included, and a bundle the
loader takes nothing from is a failure. The removed-root cases mark some of
the installed roots as removed in a copy, because the removed roots' own
certificates left the tree with the snapshot that held them.
"""
import datetime
import json
from pathlib import Path
import re
import shutil
import sys
import tempfile

sys.dont_write_bytecode = True
import check_tls_public_roots as tool

FAILED = []


def case(name, ok, detail=''):
    print(('PASS ' if ok else 'FAIL ') + name + (f': {detail}' if detail and not ok else ''))
    if not ok:
        FAILED.append(name)


def refused(call, *words):
    """(was it refused, the refusal's words include every one of `words`)"""
    try:
        call()
    except tool.Refused as refusal:
        return all(w in str(refusal) for w in words), str(refusal)
    return False, 'not refused'


def copy_snapshot(work, name='copy'):
    source = tool.snapshot()
    target = work / name / source.name
    shutil.copytree(source, target)
    return source, target


def write_manifest(directory, manifest):
    (directory / 'manifest.json').write_text(json.dumps(manifest, indent=2) + '\n')


def make_snapshot(parent, date, drop=()):
    """A snapshot directory dated DATE whose source is the shipped one less the
    roots at the indices in DROP: a source as an update would bring it."""
    text = (tool.snapshot() / 'cacert.pem').read_bytes()
    stamp = datetime.date.fromisoformat(date).strftime('%a %b %d 04:12:02 %Y GMT').encode('ascii')
    text = re.sub(rb'^(## Certificate data from Mozilla as of: ).*$', lambda m: m.group(1) + stamp, text,
                  count=1, flags=re.M)
    for block in [tool.source_blocks(text)[i] for i in drop]:
        text = text.replace(block, b'', 1)
    directory = parent / date
    directory.mkdir(parents=True)
    (directory / 'cacert.pem').write_bytes(text)
    (directory / 'cacert.pem.sha256').write_text(f'{tool.digest(text)}  cacert.pem\n')
    return directory


def removed_ids(manifest):
    return [e['der_sha256'] for e in manifest['removed_upstream']]


def generation_paths(work):
    """TLS_PUBLIC_ROOTS.md § How the snapshot is judged, the generation
    paths: one case a row, and three snapshots chained."""
    shipped = tool.snapshot()
    december = json.loads((shipped / 'manifest.json').read_text())
    blocks = tool.source_blocks((shipped / 'cacert.pem').read_bytes())
    ids = [tool.digest(tool.der_of(b)) for b in blocks]
    accepted = [i for i, h in enumerate(ids) if h in {e['der_sha256'] for e in december['accepted']}]

    # A new directory with --previous whose manifest has history, nothing
    # changed upstream: the history is the previous one's, whole (the case
    # round 2 found losing August's eight removals).
    _, previous = copy_snapshot(work, 'paths-history')
    same = make_snapshot(work / 'paths-history', '2027-01-07')
    tool.generate(same, previous)
    got = json.loads((same / 'manifest.json').read_text())
    case('new directory, --previous with history, nothing changed: the history carried whole',
         {k: got[k] for k in tool.HISTORY} == {k: december[k] for k in tool.HISTORY}, got['history_since'])
    tool.judge(same)
    case('new directory, --previous with history: the judge passes it', True)
    # ... and one root removed: the previous history plus that root.
    one = make_snapshot(work / 'paths-history-one', '2027-01-07', drop=[accepted[5]])
    tool.generate(one, previous)
    got = json.loads((one / 'manifest.json').read_text())
    case('new directory, --previous with history, a root removed: the history plus the delta',
         removed_ids(got) == removed_ids(december) + [ids[accepted[5]]] and got['history_since'] == '2026-08-13',
         (len(got['removed_upstream']), got['history_since']))

    # A new directory with --previous whose manifest predates the history
    # fields (August's shape): the history counts from that snapshot.
    _, august = copy_snapshot(work, 'paths-august')
    bare = dict(december)
    for key in tool.HISTORY:
        del bare[key]
    write_manifest(august, bare)
    after = make_snapshot(work / 'paths-august-next', '2027-01-07', drop=[accepted[5]])
    tool.generate(after, august)
    got = json.loads((after / 'manifest.json').read_text())
    case('new directory, --previous without history: it counts from that snapshot, the delta recorded',
         got['history_since'] == december['source_date'] and removed_ids(got) == [ids[accepted[5]]]
         and got['added_upstream'] == [], (got['history_since'], len(got['removed_upstream'])))

    # --previous keeping part of its history is refused, as DIR's own is.
    partial = dict(december)
    del partial['added_upstream']
    write_manifest(august, partial)
    lone = make_snapshot(work / 'paths-partial', '2027-01-07')
    ok, words = refused(lambda: tool.generate(lone, august), 'part of its history', 'removed_upstream')
    case('new directory, --previous keeping part of its history: refused', ok, words)

    # A new directory with no --previous is refused unless it is the first.
    orphan = make_snapshot(work / 'paths-orphan', '2027-01-07')
    ok, words = refused(lambda: tool.generate(orphan, None), '--previous', '--first')
    case('new directory, no --previous: refused, naming --previous and --first', ok, words)
    tool.generate(orphan, None, first=True)
    got = json.loads((orphan / 'manifest.json').read_text())
    case('new directory, --first: an empty history counting from itself',
         got['history_since'] == '2027-01-07' and got['removed_upstream'] == got['added_upstream'] == [])
    ok, words = refused(lambda: tool.generate(orphan, None, first=True), 'already has a history', '--first')
    case('--first over a directory with a history: refused', ok, words)

    # Three snapshots chained, a root removed at each step and one added at
    # the second: C holds all of it, counted from A.
    x, y, z = accepted[3], accepted[40], accepted[80]
    a = make_snapshot(work / 'chain', '2026-10-01', drop=[z])
    b = make_snapshot(work / 'chain', '2026-11-01', drop=[x])
    c = make_snapshot(work / 'chain', '2026-12-01', drop=[x, y])
    tool.generate(a, None, first=True)
    tool.generate(b, a)
    tool.generate(c, b)
    got = json.loads((c / 'manifest.json').read_text())
    case('chain A -> B -> C: removed_upstream names both, in order',
         removed_ids(got) == [ids[x], ids[y]], [e['subject'] for e in got['removed_upstream']])
    case('chain A -> B -> C: each removal says the snapshot that last held it',
         [e['last_snapshot'] for e in got['removed_upstream']] == ['2026-10-01', '2026-11-01'])
    case("chain A -> B -> C: history_since is A's", got['history_since'] == '2026-10-01', got['history_since'])
    case('chain A -> B -> C: the root added at B is recorded, first held by B',
         [(e['der_sha256'], e['first_snapshot']) for e in got['added_upstream']] == [(ids[z], '2026-11-01')])
    tool.judge(c)
    case('chain A -> B -> C: the judge passes C', True)
    _, held = tool.removed_against(c, a / 'install/roots.pem')
    names = {e['der_sha256']: e['subject'] for e in got['removed_upstream']}
    case("chain A -> B -> C: --removed-against A's bundle names both",
         sorted(s for s, _ in held) == sorted(names.values()), held)
    # Regenerating C in place after the chain changes nothing.
    before = (c / 'manifest.json').read_bytes()
    tool.generate(c, None)
    case('chain A -> B -> C: C regenerated in place is byte-identical', (c / 'manifest.json').read_bytes() == before)


def tampering(work):
    """TLS_PUBLIC_ROOTS.md § How the snapshot is judged, the claims: each
    hand edit the judge must refuse, and the words it must refuse it by."""
    _, snap = copy_snapshot(work, 'tamper')
    pristine = (snap / 'manifest.json').read_bytes()
    bundle = (snap / 'install/roots.pem').read_bytes()
    base = json.loads(pristine)
    blocks = {tool.digest(tool.der_of(b)): b for b in tool.source_blocks((snap / 'cacert.pem').read_bytes())}

    def matching_bundle(manifest):
        """Rewrite the bundle and its hash to agree with MANIFEST's own word,
        as a careful hand edit would."""
        data = tool.header(manifest) + b''.join(blocks[e['der_sha256']] for e in manifest['accepted'])
        (snap / 'install/roots.pem').write_bytes(data)
        manifest['bundle_sha256'] = tool.digest(data)

    def attempt(name, edit, *words, rebundle=False):
        manifest = json.loads(pristine)
        edit(manifest)
        if rebundle:
            matching_bundle(manifest)
        write_manifest(snap, manifest)
        ok, detail = refused(lambda: tool.judge(snap), *words)
        case(f'the judge refuses {name}', ok, detail)
        (snap / 'manifest.json').write_bytes(pristine)
        (snap / 'install/roots.pem').write_bytes(bundle)

    first, second = base['accepted'][0], base['accepted'][1]
    excluded = base['excluded'][0]

    def accepted_to_excluded(m):
        m['excluded'].insert(0, m['accepted'].pop(0))
    attempt('a root moved from accepted to excluded, policy OK, the bundle matched', accepted_to_excluded,
            'does not list', first['subject'], 'as accepted', rebundle=True)

    def excluded_to_accepted(m):
        m['accepted'].insert(0, m['excluded'].pop(0))
    attempt('a root moved from excluded to accepted, the bundle matched', excluded_to_accepted,
            'lists', excluded['subject'], 'as accepted', 'the loader decides otherwise', rebundle=True)

    def verdict(m):
        m['excluded'][0]['policy'] = 'SAN' if m['excluded'][0]['policy'] != 'SAN' else 'ANCHOR'
    attempt('a changed verdict', verdict, excluded['subject'], 'the loader says', excluded['policy'])

    def dropped(m):
        m['accepted'].pop(1)
    attempt('a root dropped from both groups, the bundle matched', dropped,
            'does not list', second['subject'], rebundle=True)

    def twice(m):
        m['accepted'].insert(2, dict(m['accepted'][1]))
    attempt('a root listed twice', twice, second['subject'], 'twice')

    def swapped(m):
        m['accepted'][0], m['accepted'][1] = m['accepted'][1], m['accepted'][0]
    attempt('two roots swapped in order, the bundle matched', swapped, 'accepted roots out of source order',
            rebundle=True)

    def der_sha(m):
        m['accepted'][0]['der_sha256'] = '0' * 64
    attempt("an altered root's der_sha256", der_sha, first['subject'], 'is no source root')

    def subject(m):
        m['accepted'][0]['subject'] = 'CN = Someone Else'
    attempt("an altered root's subject", subject, 'Someone Else', 'its subject is')

    def extra_field(m):
        m['accepted'][0]['note'] = 'trusted'
    attempt('an entry with a field nothing judges', extra_field, 'unexpected fields')

    def count(m):
        data = bundle.replace(b'110 included', b'111 included', 1)
        (snap / 'install/roots.pem').write_bytes(data)
        m['bundle_sha256'] = tool.digest(data)
    attempt("an altered count in the bundle's header, the hash matched", count, 'install/roots.pem is not the header')

    def missing_root(m):
        data = bundle.replace(blocks[second['der_sha256']], b'', 1)
        (snap / 'install/roots.pem').write_bytes(data)
        m['bundle_sha256'] = tool.digest(data)
    attempt('the bundle with one accepted root missing, the hash matched', missing_root,
            'install/roots.pem is not the header')

    def bundle_sha(m):
        m['bundle_sha256'] = '0' * 64
    attempt('an altered bundle_sha256', bundle_sha, 'bundle_sha256')

    def source_sha(m):
        m['source_sha256'] = '0' * 64
    attempt('an altered source_sha256', source_sha, 'source_sha256')

    def source_date(m):
        m['source_date'] = '2026-12-04'
    attempt('an altered source_date', source_date, 'source_date')

    def unknown(m):
        m['reviewed_by'] = 'nobody'
    attempt('a manifest field nothing judges', unknown, 'fields nothing judges', 'reviewed_by')

    # The history is a record taken on the manifest's word; these are the
    # consistency rules the judge holds it to.
    def history_key(m):
        del m['added_upstream']
    attempt('a history key missing', history_key, 'added_upstream')

    def back_in_source(m):
        m['removed_upstream'][0]['der_sha256'] = first['der_sha256']
    attempt('a removed root that is in the source', back_in_source, 'recorded removed but is in the source')

    def since_late(m):
        m['history_since'] = '2026-12-31'
    attempt('history_since after the source', since_late, 'history_since', 'after')

    def last_early(m):
        m['removed_upstream'][0]['last_snapshot'] = '2026-01-01'
    attempt("a removal's last_snapshot before history_since", last_early, 'last_snapshot', 'outside the history')

    def added_nowhere(m):
        m['added_upstream'].append({'subject': 'CN = Nowhere', 'der_sha256': '1' * 64, 'first_snapshot': '2026-12-03'})
    attempt('an added entry in neither the source nor the removals', added_nowhere, 'Nowhere', 'recorded added')

    def removed_twice(m):
        m['removed_upstream'].append(dict(m['removed_upstream'][0]))
    attempt('a removed root recorded twice', removed_twice, 'twice')

    def removed_malformed(m):
        m['removed_upstream'][0]['spki_sha256'] = 'not a hash'
    attempt('a removed entry whose spki_sha256 is no sha256', removed_malformed, 'spki_sha256', 'no sha256')

    def removed_key_installed(m):
        m['removed_upstream'][0]['spki_sha256'] = tool.digest(tool.spki_of(tool.der_of(blocks[first['der_sha256']])))
    attempt("a removed root's key carried by an installed root", removed_key_installed,
            'trusts roots removed upstream', 'its key, in another certificate')


def main():
    with tempfile.TemporaryDirectory(prefix='os64-public-roots-test-') as scratch:
        work = Path(scratch)
        generation_paths(work)
        tampering(work)
        source, snap = copy_snapshot(work)
        manifest_bytes = (source / 'manifest.json').read_bytes()
        roots_bytes = (source / 'install/roots.pem').read_bytes()
        manifest = json.loads(manifest_bytes)

        # Regenerating in place, the verdicts unchanged, changes no byte.
        tool.generate(snap, None)
        case('regenerate in place: manifest byte-identical', (snap / 'manifest.json').read_bytes() == manifest_bytes)
        case('regenerate in place: bundle byte-identical', (snap / 'install/roots.pem').read_bytes() == roots_bytes)

        # The loader's verdicts change and the source does not (b476f99af's
        # case): regenerating keeps the history and restores the verdicts.
        changed = json.loads(manifest_bytes)
        moved = changed['accepted'].pop(0)
        changed['excluded'].insert(0, dict(moved, policy='EXTENSION'))
        (snap / 'manifest.json').write_text(json.dumps(changed, indent=2) + '\n')
        tool.generate(snap, None)
        again = json.loads((snap / 'manifest.json').read_text())
        case('regenerate after a verdict change: removed_upstream intact',
             again['removed_upstream'] == manifest['removed_upstream'] and again['history_since'] == manifest['history_since'])
        case('regenerate after a verdict change: manifest byte-identical',
             (snap / 'manifest.json').read_bytes() == manifest_bytes)

        # --previous adds to the history and never replaces it: a previous
        # snapshot identical to this one removes and adds nothing.
        _, twin = copy_snapshot(work, 'twin')
        tool.generate(snap, twin)
        case('--previous with nothing changed: manifest byte-identical', (snap / 'manifest.json').read_bytes() == manifest_bytes)

        tool.judge(snap)
        case('the judge passes the regenerated copy', True)
        for key in tool.HISTORY:
            broken = json.loads(manifest_bytes)
            del broken[key]
            (snap / 'manifest.json').write_text(json.dumps(broken, indent=2) + '\n')
            ok, words = refused(lambda: tool.judge(snap), key)
            case(f'the judge refuses a manifest with no {key}, by name', ok, words)
        # Regenerating a manifest that keeps part of its history would lose
        # the rest, so generation refuses it; one that keeps none is a
        # directory with no history, refused without --previous or --first.
        broken = json.loads(manifest_bytes)
        del broken['removed_upstream']
        (snap / 'manifest.json').write_text(json.dumps(broken, indent=2) + '\n')
        ok, words = refused(lambda: tool.generate(snap, None), 'part of its history', 'added_upstream')
        case('generation refuses a manifest keeping part of its history', ok, words)
        for key in tool.HISTORY:
            broken.pop(key, None)
        (snap / 'manifest.json').write_text(json.dumps(broken, indent=2) + '\n')
        ok, words = refused(lambda: tool.generate(snap, None), 'no history to carry', '--first')
        case('a regeneration with no history to carry is refused', ok, words)
        (snap / 'manifest.json').write_bytes(manifest_bytes)

        # Bundles as the loader reads them. Three installed roots are marked
        # removed, by certificate, so every form of the bundle must name them.
        marked = json.loads(manifest_bytes)
        installed = tool.load_bundle(source / 'install/roots.pem')
        picks = [installed[0], installed[len(installed) // 2], installed[-1]]
        marked['removed_upstream'] = [
            {'subject': f'marked {i}', 'der_sha256': tool.digest(d), 'spki_sha256': tool.digest(tool.spki_of(d)),
             'last_snapshot': marked['history_since'], 'policy_then': 'OK'} for i, d in enumerate(picks)]
        (snap / 'manifest.json').write_text(json.dumps(marked, indent=2) + '\n')
        forms = {
            'LF': roots_bytes,
            'CRLF': roots_bytes.replace(b'\n', b'\r\n'),
            'no final newline': roots_bytes.rstrip(b'\n'),
            'CRLF, no final newline': roots_bytes.replace(b'\n', b'\r\n').rstrip(b'\r\n'),
        }
        for label, data in forms.items():
            path = work / f'bundle-{label.replace(" ", "-").replace(",", "")}.pem'
            path.write_bytes(data)
            _, held = tool.removed_against(snap, path)
            case(f'--removed-against, {label}: names all three marked roots',
                 sorted(s for s, _ in held) == ['marked 0', 'marked 1', 'marked 2'], held)
        # A root removed upstream is still trusted when another certificate
        # carries its key: the record names a key the bundle holds under a
        # certificate it does not.
        marked['removed_upstream'][0]['der_sha256'] = '0' * 64
        (snap / 'manifest.json').write_text(json.dumps(marked, indent=2) + '\n')
        _, held = tool.removed_against(snap, work / 'bundle-LF.pem')
        case('--removed-against: the same key in another certificate is named',
             ('marked 0', 'its key, in another certificate') in held, held)
        # The loader refuses a bundle with no certificate in it (a format
        # error), and the tool passes that refusal on rather than reading
        # "nothing trusted" as a pass.
        for label, data in [('an empty file', b''), ('text with no armor', b'## a comment\nnot a certificate\n')]:
            path = work / 'nothing.pem'
            path.write_bytes(data)
            ok, detail = refused(lambda: tool.removed_against(snap, path), 'the loader refuses', 'trust nothing')
            case(f'--removed-against, {label}: refused, never a pass', ok, detail)
        (snap / 'manifest.json').write_bytes(manifest_bytes)

        # The source is split only to feed the loader one root at a time, and
        # a piece the splitter cut wrongly is caught by the loader's answer.
        text = (snap / 'cacert.pem').read_bytes()
        cut = text.replace(b'-----END CERTIFICATE-----', b'-----END CERTIFICATE----', 1)
        ok, detail = refused(lambda: tool.source_blocks(cut), 'BEGIN lines')
        case('a source certificate with a broken END line is refused', ok, detail)
        ok, detail = refused(lambda: tool.source_blocks(b'no certificates here\n'), 'no certificate')
        case('a source with no certificate is refused', ok, detail)
    print(f'TLS public roots: {"FAIL " + ", ".join(FAILED) if FAILED else "PASS"}')
    return 1 if FAILED else 0


if __name__ == '__main__':
    sys.exit(main())
