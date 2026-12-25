#!/usr/bin/env python3
"""Make and judge the pinned public-root snapshot with os64's own anchor loader.

    tools/check_tls_public_roots.py
        judge the snapshot: trust/mozilla/<date>/, the one dated directory
    tools/check_tls_public_roots.py --generate DIR [--previous OLD_DIR | --first]
        write DIR/manifest.json and DIR/install/roots.pem from DIR/cacert.pem
    tools/check_tls_public_roots.py --removed-against BUNDLE.pem
        ask whether BUNDLE.pem trusts any root the snapshot records as
        removed upstream (a rollback's review: TLS_PUBLIC_ROOTS.md)

The tree holds ONE snapshot. Its directory is the definition the makefile,
this tool and the policy suite all read, and the counts are the manifest's,
so an update is a new directory and the deletion of the old one, nothing
else. Generation runs every source root through the production loader and
writes what it decided; judging re-reads the source and the outputs and
compares them, and runs the loader again, so a file edited by hand fails it.

THE MANIFEST HOLDS HISTORY AS WELL AS VERDICTS. accepted, excluded and the
hashes are derived from the source and the loader and are written afresh
each time; history_since, removed_upstream (each entry with the verdict it
had then) and added_upstream record what earlier snapshots held, which no
source can give back once their directory is deleted. So history only
grows: regenerating a directory keeps its manifest's history, a new
directory takes --previous's history and adds what changed since, a
directory with neither is refused unless --first says it is the first
snapshot, and the judge refuses a manifest without it (an empty list is
written out, beside the snapshot it counts from). Everything else the
judge derives again from the source and the loader.

BUNDLES ARE READ BY THE LOADER, NOT BY THIS TOOL. The probe reports every
certificate os64_tls_trust_load_pem decoded, so the installed bundle and a
bundle under review are read exactly as os64 reads them (CRLF, a last line
with no newline), and a bundle the loader takes nothing from is a failure,
never a pass. The source is split here only to hand the loader one root at
a time, because one refused root fails a whole load; each piece must give
the loader exactly the certificate this tool cut from it.
"""
import argparse
import base64
import datetime
import hashlib
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
SNAPSHOTS = ROOT / 'trust/mozilla'
SOURCE_URL = 'https://curl.se/ca/cacert.pem'
POLICY = ['OK', 'DER', 'LIMIT', 'DUPLICATE', 'EXTENSION', 'CRITICAL', 'SAN',
          'EKU', 'CA', 'KEY_USAGE', 'KEY', 'SIGNATURE', 'ANCHOR', 'SEQUENCE']
BEGIN = b'-----BEGIN CERTIFICATE-----'
SOURCE_BLOCK = re.compile(rb'-----BEGIN CERTIFICATE-----\r?\n.*?-----END CERTIFICATE-----(?:\r?\n|\Z)', re.S)
# os64_tls_trust_load_pem's statuses this tool expects (tls.h): a refused
# certificate is OS64_TLS_STORE_CERTIFICATE, and it fails the whole load.
STORE_OK, STORE_CERTIFICATE = 0, 6
HISTORY = ('history_since', 'removed_upstream', 'added_upstream')


class Refused(Exception):
    """A snapshot, a source or a bundle this tool will not pass."""


def snapshot():
    """The snapshot's directory: the one dated directory under trust/mozilla."""
    found = [p for p in SNAPSHOTS.iterdir() if p.is_dir() and re.fullmatch(r'\d{4}-\d{2}-\d{2}', p.name)]
    if len(found) != 1:
        raise Refused(f'{SNAPSHOTS} holds {len(found)} dated snapshots; it holds exactly one '
                      '(the previous one is deleted in the change that installs the next)')
    return found[0]


def check(condition, message):
    if not condition:
        raise Refused(message)


def digest(data):
    return hashlib.sha256(data).hexdigest()


def der_of(block):
    return base64.b64decode(b''.join(block.splitlines()[1:-1]), validate=True)


def der_element(data, at):
    """(tag, start of contents, end of element) of the DER element at `at`."""
    tag, length = data[at], data[at + 1]
    at += 2
    if length & 0x80:
        count = length & 0x7f
        length = int.from_bytes(data[at:at + count], 'big')
        at += count
    return tag, at, at + length


def spki_of(der):
    """The SubjectPublicKeyInfo's bytes: the key an anchor is made of."""
    _, at, _ = der_element(der, 0)          # Certificate
    _, at, _ = der_element(der, at)         # TBSCertificate
    if der[at] == 0xa0:                     # [0] version
        at = der_element(der, at)[2]
    for _ in range(5):                      # serial, signature, issuer, validity, subject
        at = der_element(der, at)[2]
    _, _, end = der_element(der, at)
    return der[at:end]


def source_date(source):
    match = re.search(rb'^## Certificate data from Mozilla as of: (.+?)\s*$', source, re.M)
    check(match, 'the source names no "Certificate data from Mozilla as of" date')
    stamp = ' '.join(match.group(1).decode('ascii').split())
    return datetime.datetime.strptime(stamp, '%a %b %d %H:%M:%S %Y %Z').date().isoformat()


def source_blocks(source):
    """The source's certificates, one PEM block each, for one-at-a-time loads."""
    blocks = SOURCE_BLOCK.findall(source)
    check(blocks, 'the source holds no certificate')
    check(len(blocks) == source.count(BEGIN),
          f'the source has {source.count(BEGIN)} BEGIN lines but {len(blocks)} whole certificates')
    return blocks


def recorded_sha256(directory):
    return (directory / 'cacert.pem.sha256').read_text().split()[0]


def subject_of(block):
    if block in _subjects:
        return _subjects[block]
    out = subprocess.run(['openssl', 'x509', '-noout', '-subject', '-nameopt', 'oneline'],
                         input=block, capture_output=True, check=True).stdout.decode('ascii').strip()
    _subjects[block] = out.removeprefix('subject=').strip()
    return _subjects[block]


def header(manifest):
    return (f"## os64 compatibility subset of curl Mozilla CA extract {manifest['source_date']}.\n"
            f"## Source: {manifest['source']}\n"
            f"## Source SHA256: {manifest['source_sha256']}\n"
            "## Converted Mozilla certificate data: MPL-2.0, https://mozilla.org/MPL/2.0/\n"
            f"## {len(manifest['accepted'])} included, {len(manifest['excluded'])} excluded "
            "by the current os64 anchor policy.\n").encode('ascii')


class Loaded:
    """What the production loader did with one file."""
    def __init__(self, status, reason, line, count, ders):
        self.status, self.reason, self.line, self.count, self.ders = status, reason, line, count, ders


_probe = {}


def probe_program():
    """Build the probe once per process: the loader and policy from the tree."""
    if 'path' in _probe:
        return _probe['path']
    userland = ROOT / 'userland'
    # Link the production BearSSL object archive into a host probe. The policy
    # and PEM sources are also compiled with sanitizers; only OS allocation
    # and memory operations are substituted, not the certificate decisions.
    subprocess.run(['make', '-C', str(userland), '-j4', str(userland / 'bin/libtls.so')],
                   check=True, stdout=subprocess.DEVNULL)
    _probe['dir'] = tempfile.TemporaryDirectory(prefix='os64-public-roots-')
    program = Path(_probe['dir'].name) / 'probe'
    port = userland / 'libtls/port'
    command = [os.environ.get('HOST_CC', 'cc'), '-std=c11', '-O2', '-g', '-Wall', '-Wextra', '-Werror',
               '-ffunction-sections', '-fdata-sections', '-fsanitize=address,undefined',
               '-fno-sanitize-recover=all', '-fno-pie', '-no-pie', '-include', str(port / 'config.h')]
    command += ['-I' + str(ROOT / p) for p in ('userland/libtls/include', 'userland/libtls/upstream/inc',
                                             'userland/libos64/include', 'abi/include')]
    command += [str(ROOT / 'tools/tls_roots_probe.c')]
    command += [str(port / f) for f in ('certificate_der.c', 'certificate_policy.c', 'trust_pem.c')]
    command += [str(userland / 'obj/tls-shared/core.a'), '-Wl,--gc-sections,-z,noexecstack',
                '-Wl,--wrap=os64_tls_trust_add_der', '-o', str(program)]
    subprocess.run(command, check=True)
    _probe['path'] = program
    return program


def probe(paths):
    """Load each file through the production PEM loader: a Loaded per file."""
    env = os.environ.copy()
    env.setdefault("ASAN_OPTIONS", "detect_leaks=1")
    output = subprocess.check_output([str(probe_program()), *map(str, paths)], env=env, text=True)
    results, ders = [], []
    for line in output.splitlines():
        if line.startswith('der '):
            ders.append(bytes.fromhex(line[4:]))
            continue
        _, status, reason, at, count = line.rsplit(' ', 4)
        results.append(Loaded(int(status), int(reason), int(at), int(count), ders))
        ders = []
    assert len(results) == len(paths) and not ders, output
    return results


def probe_blocks(blocks):
    """Load each source block alone; each must give the loader exactly its certificate."""
    with tempfile.TemporaryDirectory(prefix='os64-public-roots-') as directory:
        paths = []
        for i, block in enumerate(blocks):
            path = Path(directory) / f'root-{i:03d}.pem'
            path.write_bytes(block)
            paths.append(path)
        loaded = probe(paths)
    for block, result in zip(blocks, loaded, strict=True):
        check(result.ders == [der_of(block)],
              f'the loader took {len(result.ders)} certificates from one source block, '
              f'not the one cut from it (block {blocks.index(block)})')
    return loaded


def load_bundle(path):
    """The certificates the loader takes from a bundle, in order; refused
    when the loader refuses it or takes nothing from it."""
    result = probe([path])[0]
    check(result.status == STORE_OK,
          f'the loader refuses {path}: status {result.status}, reason {POLICY[result.reason]}, line {result.line}; '
          'it would trust nothing')
    check(result.count > 0, f'the loader takes no certificate from {path}')
    check(len(result.ders) == result.count,
          f'the loader reports {result.count} anchors from {path} but offered {len(result.ders)} certificates')
    return result.ders


# One process asks again about a source it has already put to the loader
# (the host suite judges many copies of one), and the answers cannot change
# within a process, so each source is probed once.
_derived = {}
_subjects = {}


def derive(blocks):
    """What the loader decides about each source root, taken alone: the
    manifest's verdicts as they must be. Each is (der_sha256, block, policy),
    policy 'OK' for a root the loader takes and its refusal reason otherwise."""
    key = digest(b''.join(blocks))
    if key in _derived:
        return _derived[key]
    verdicts = []
    for block, result in zip(blocks, probe_blocks(blocks), strict=True):
        h = digest(der_of(block))
        if result.status == STORE_OK and result.reason == 0 and result.count == 1:
            verdicts.append((h, block, 'OK'))
        elif result.status == STORE_CERTIFICATE and result.reason != 0:
            verdicts.append((h, block, POLICY[result.reason]))
        else:
            raise Refused(f'the loader answered status {result.status} reason {result.reason} '
                          f'line {result.line} for the source root {h}')
    _derived[key] = verdicts
    return verdicts


def derived_manifest(source, verdicts):
    """The derived half of a manifest: everything but the history."""
    manifest = {'source': SOURCE_URL, 'source_date': source_date(source), 'source_sha256': digest(source),
                'accepted': [], 'excluded': []}
    for h, block, policy in verdicts:
        manifest['accepted' if policy == 'OK' else 'excluded'].append(
            {'subject': subject_of(block), 'der_sha256': h, 'policy': policy})
    return manifest


def bundle_of(manifest, verdicts):
    return header(manifest) + b''.join(block for _, block, policy in verdicts if policy == 'OK')


def generate(directory, previous, first=False):
    source = (directory / 'cacert.pem').read_bytes()
    check(recorded_sha256(directory) == digest(source), f'{directory}/cacert.pem does not match its cacert.pem.sha256')
    date = source_date(source)
    check(directory.name == date, f'the source is dated {date}; its directory must be named that, not {directory.name}')
    blocks = source_blocks(source)
    verdicts = derive(blocks)
    manifest = derived_manifest(source, verdicts)
    manifest.update(history_for(directory, previous, first, blocks))
    bundle = bundle_of(manifest, verdicts)
    manifest['bundle_sha256'] = digest(bundle)
    (directory / 'install').mkdir(exist_ok=True)
    (directory / 'install/roots.pem').write_bytes(bundle)
    (directory / 'manifest.json').write_text(json.dumps(manifest, indent=2) + '\n')
    print(f"wrote {directory}/manifest.json and install/roots.pem: {len(manifest['accepted'])} accepted, "
          f"{len(manifest['excluded'])} excluded, {len(manifest['removed_upstream'])} removed and "
          f"{len(manifest['added_upstream'])} added upstream since {manifest['history_since']}")


def history_of(path):
    """A manifest's history, or None when it predates the history fields;
    refused when it keeps only part of it."""
    manifest = json.loads(path.read_text())
    kept = [key for key in HISTORY if key in manifest]
    check(len(kept) in (0, len(HISTORY)),
          f'{path} keeps only part of its history ({", ".join(kept)}): mend it by hand from git history, '
          'since regenerating would lose the rest')
    return {key: manifest[key] for key in HISTORY} if kept else None


def history_for(directory, previous, first, blocks):
    """The history the manifest written into DIR holds (TLS_PUBLIC_ROOTS.md
    § How the snapshot is judged has the table of paths). It only grows:
    DIR's own manifest's history and --previous's are both kept, and
    --previous adds what changed upstream since that snapshot. A directory
    with neither starts a history only when the caller says it is the
    first snapshot."""
    records = []
    existing = directory / 'manifest.json'
    if existing.exists():
        own = history_of(existing)
        if own:
            records.append(own)
    check(not (first and previous), 'a snapshot with a --previous is not the --first')
    check(not (first and records), f'{existing} already has a history; --first would discard it')
    before = None
    if previous:
        before = json.loads((previous / 'manifest.json').read_text())
        check(digest((previous / 'cacert.pem').read_bytes()) == before['source_sha256'],
              f'{previous}/cacert.pem does not match its manifest')
        theirs = history_of(previous / 'manifest.json')
        if theirs:
            records.append(theirs)
    if not records and not before:
        check(first, f'{directory} has no history to carry and no --previous: name the snapshot this one '
                     'follows with --previous, or say --first for the first snapshot')
        return {'history_since': directory.name, 'removed_upstream': [], 'added_upstream': []}
    since = [r['history_since'] for r in records] + ([before['source_date']] if before else [])
    history = {'history_since': min(since), 'removed_upstream': [], 'added_upstream': []}
    for key in ('removed_upstream', 'added_upstream'):
        seen = set()
        for record in records:
            for entry in record[key]:
                if entry['der_sha256'] not in seen:
                    seen.add(entry['der_sha256'])
                    history[key].append(entry)
    if before:
        old_source = (previous / 'cacert.pem').read_bytes()
        now = {digest(der_of(b)) for b in blocks}
        then = {digest(der_of(b)): b for b in source_blocks(old_source)}
        verdict = {e['der_sha256']: e['policy'] for g in ('accepted', 'excluded') for e in before[g]}
        recorded = {e['der_sha256'] for e in history['removed_upstream']}
        for h, b in then.items():
            if h not in now and h not in recorded:
                history['removed_upstream'].append(
                    {'subject': subject_of(b), 'der_sha256': h, 'spki_sha256': digest(spki_of(der_of(b))),
                     'last_snapshot': before['source_date'], 'policy_then': verdict[h]})
        noted = {e['der_sha256'] for e in history['added_upstream']}
        for b in blocks:
            h = digest(der_of(b))
            if h not in then and h not in noted:
                history['added_upstream'].append({'subject': subject_of(b), 'der_sha256': h,
                                                  'first_snapshot': directory.name})
    now = {digest(der_of(b)) for b in blocks}
    for entry in history['removed_upstream']:
        check(entry['der_sha256'] not in now,
              f"{entry['subject']} is recorded as removed upstream but the source carries it again: "
              'decide its history by hand')
    return history


def removed_held(manifest, ders):
    """Each root the manifest records as removed upstream that a bundle of
    these certificates still trusts, with why: its certificate, or another
    carrying its key.

    The loader makes an anchor of exactly a certificate's subject and key
    (os64_tls_trust_add_der), so a bundle whose certificates all load
    trusts a removed root's key exactly when one of them carries it."""
    held = []
    ids = {digest(d) for d in ders}
    keys = {digest(spki_of(d)) for d in ders}
    for entry in manifest['removed_upstream']:
        if entry['der_sha256'] in ids:
            held.append((entry['subject'], 'its certificate'))
        elif entry['spki_sha256'] in keys:
            held.append((entry['subject'], 'its key, in another certificate'))
    return held


def removed_against(directory, bundle):
    """The removed roots BUNDLE still trusts, read as the loader reads it."""
    manifest = json.loads((directory / 'manifest.json').read_text())
    check_history(manifest)
    return manifest, removed_held(manifest, load_bundle(bundle))


def check_history(manifest):
    for key in HISTORY:
        check(key in manifest, f'manifest.json has no {key}: its history is written out, even when empty')
    check(manifest['history_since'], 'manifest.json names no snapshot its history counts from (history_since)')


def judge_group(name, listed, expected, source_ids):
    """Compare one verdict list of the manifest with what the loader decided,
    saying which claim is false."""
    want = {e['der_sha256']: e for e in expected}
    for entry in listed:
        h = entry.get('der_sha256')
        check(h in want, f"the manifest lists {entry.get('subject')} as {name}, but "
                         + ('the loader decides otherwise' if h in source_ids else
                            f'its der_sha256 {h} is no source root\'s'))
    ids = [e['der_sha256'] for e in listed]
    for h in ids:
        check(ids.count(h) == 1, f"the manifest lists {want[h]['subject']} as {name} twice")
    for h, e in want.items():
        check(h in ids, f"the manifest does not list {e['subject']} as {name}, and the loader decides it is")
    check(ids == [e['der_sha256'] for e in expected], f'the manifest lists its {name} roots out of source order')
    for entry in listed:
        e = want[entry['der_sha256']]
        check(entry.get('policy') == e['policy'],
              f"{e['subject']}: the loader says {e['policy']}, the manifest {entry.get('policy')}")
        check(entry.get('subject') == e['subject'],
              f"the manifest names {e['der_sha256']} {entry.get('subject')!r}; its subject is {e['subject']!r}")
        check(set(entry) == {'subject', 'der_sha256', 'policy'}, f"{e['subject']}: unexpected fields {sorted(entry)}")


def judge(directory):
    """Establish every claim the manifest and the bundle make from the source
    and the loader, never from the manifest's own word, except the history,
    which is a record (TLS_PUBLIC_ROOTS.md § How the snapshot is judged)."""
    manifest = json.loads((directory / 'manifest.json').read_text())
    check_history(manifest)
    for key in ('source', 'source_date', 'source_sha256', 'accepted', 'excluded', 'bundle_sha256'):
        check(key in manifest, f'manifest.json has no {key}')
    source = (directory / 'cacert.pem').read_bytes()
    check(digest(source) == recorded_sha256(directory), 'cacert.pem does not match its cacert.pem.sha256')
    check(manifest['source_sha256'] == digest(source), "the manifest's source_sha256 is not the source's")
    check(manifest['source'] == SOURCE_URL, "the manifest's source address is not curl's extract")
    date = source_date(source)
    check(date == directory.name, f'the source is dated {date}, its directory {directory.name}')
    check(manifest['source_date'] == date, f"the manifest's source_date is not the source's {date}")
    blocks = source_blocks(source)
    order = [digest(der_of(b)) for b in blocks]
    check(len(set(order)) == len(order), 'a root appears twice in the source')
    verdicts = derive(blocks)
    derived = derived_manifest(source, verdicts)
    judge_group('accepted', manifest['accepted'], derived['accepted'], set(order))
    judge_group('excluded', manifest['excluded'], derived['excluded'], set(order))
    roots_path = directory / 'install/roots.pem'
    roots = roots_path.read_bytes()
    # The bundle is the header for the loader's counts and the source bytes of
    # the roots the loader takes, in source order, nothing else.
    check(roots == bundle_of(derived, verdicts),
          'install/roots.pem is not the header and the source bytes of the roots the loader takes')
    check(manifest['bundle_sha256'] == digest(roots), "the manifest's bundle_sha256 is not the bundle's")
    installed = load_bundle(roots_path)
    check([digest(d) for d in installed] == [e['der_sha256'] for e in derived['accepted']],
          'the loader took other certificates from the bundle than the roots it takes alone')
    extra = set(manifest) - set(derived) - set(HISTORY) - {'bundle_sha256'}
    check(not extra, f'the manifest carries fields nothing judges: {sorted(extra)}')
    # The history is a RECORD of snapshots that are gone, taken on the
    # manifest's word; what can be checked against this one is checked, and
    # generation only ever grows it.
    check(manifest['history_since'] <= date, f"history_since {manifest['history_since']} is after the source's {date}")
    for field in ('der_sha256', 'spki_sha256'):
        values = [e.get(field) for e in manifest['removed_upstream']]
        for value in values:
            check(isinstance(value, str) and re.fullmatch(r'[0-9a-f]{64}', value),
                  f'removed_upstream holds a {field} that is no sha256: {value!r}')
            check(values.count(value) == 1, f'removed_upstream names the {field} {value} twice')
    for entry in manifest['removed_upstream']:
        check(entry['der_sha256'] not in set(order), f"{entry['subject']} is recorded removed but is in the source")
        check(manifest['history_since'] <= entry['last_snapshot'] < date,
              f"{entry['subject']}: last_snapshot {entry['last_snapshot']} is outside the history")
    for entry in manifest['added_upstream']:
        check(entry['der_sha256'] in set(order) or
              entry['der_sha256'] in {e['der_sha256'] for e in manifest['removed_upstream']},
              f"{entry['subject']} is recorded added but is neither in the source nor recorded removed")
    held = removed_held(manifest, installed)
    check(not held, f'the bundle trusts roots removed upstream: {held}')
    removed = manifest['removed_upstream']
    print(f"PASS pinned source and output hashes; {len(derived['accepted'])} accepted, "
          f"{len(derived['excluded'])} documented exclusions")
    print('PASS every verdict, the bundle and its header derived again from the source and the production loader')
    print(f"PASS none of the {len(removed)} roots removed upstream since {manifest['history_since']} "
          'is trusted by the bundle, by certificate or by key')


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--generate', type=Path, metavar='DIR')
    parser.add_argument('--previous', type=Path, metavar='OLD_DIR')
    parser.add_argument('--first', action='store_true',
                        help='with --generate: DIR is the first snapshot, so its history starts empty')
    parser.add_argument('--removed-against', type=Path, metavar='BUNDLE')
    args = parser.parse_args()
    if (args.previous or args.first) and not args.generate:
        parser.error('--previous and --first go with --generate')
    if args.previous and args.first:
        parser.error('a snapshot with a --previous is not the --first')
    try:
        if args.generate:
            generate(args.generate.resolve(), args.previous and args.previous.resolve(), args.first)
        elif args.removed_against:
            manifest, held = removed_against(snapshot(), args.removed_against)
            for subject, why in held:
                print(f'FAIL {args.removed_against} trusts {subject}, removed upstream since '
                      f"{manifest['history_since']}: {why}")
            if held:
                sys.exit(1)
            print(f"PASS {args.removed_against} trusts none of the {len(manifest['removed_upstream'])} "
                  'roots removed upstream')
        else:
            judge(snapshot())
    except Refused as refusal:
        sys.exit(f'FAIL {refusal}')


if __name__ == '__main__':
    main()
