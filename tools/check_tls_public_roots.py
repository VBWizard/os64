#!/usr/bin/env python3
"""Make and judge the pinned public-root snapshot with os64's own anchor loader.

    tools/check_tls_public_roots.py
        judge the snapshot: trust/mozilla/<date>/, the one dated directory
    tools/check_tls_public_roots.py --generate DIR [--previous OLD_DIR]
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
source can give back once their directory is deleted. So regenerating a
directory that already has a manifest carries its history forward,
--previous adds to it and never replaces it, and the judge refuses a
manifest without it: an empty list is written out, beside the snapshot it
counts from.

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
    out = subprocess.run(['openssl', 'x509', '-noout', '-subject', '-nameopt', 'oneline'],
                         input=block, capture_output=True, check=True).stdout.decode('ascii').strip()
    return out.removeprefix('subject=').strip()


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


def generate(directory, previous):
    source = (directory / 'cacert.pem').read_bytes()
    sha = digest(source)
    check(recorded_sha256(directory) == sha, f'{directory}/cacert.pem does not match its cacert.pem.sha256')
    date = source_date(source)
    check(directory.name == date, f'the source is dated {date}; its directory must be named that, not {directory.name}')
    blocks = source_blocks(source)
    verdicts = probe_blocks(blocks)
    manifest = {'source': SOURCE_URL, 'source_date': date, 'source_sha256': sha, 'accepted': [], 'excluded': []}
    accepted = []
    for block, result in zip(blocks, verdicts, strict=True):
        entry = {'subject': subject_of(block), 'der_sha256': digest(der_of(block)), 'policy': POLICY[result.reason]}
        if result.status == STORE_OK and result.reason == 0 and result.count == 1:
            manifest['accepted'].append(entry)
            accepted.append(block)
        elif result.status == STORE_CERTIFICATE and result.reason != 0:
            manifest['excluded'].append(entry)
        else:
            raise Refused(f'the loader answered status {result.status} reason {result.reason} for {entry["subject"]}')
    history = carried_history(directory, previous, blocks)
    if history:
        manifest.update(history)
    bundle = header(manifest) + b''.join(accepted)
    manifest['bundle_sha256'] = digest(bundle)
    (directory / 'install').mkdir(exist_ok=True)
    (directory / 'install/roots.pem').write_bytes(bundle)
    (directory / 'manifest.json').write_text(json.dumps(manifest, indent=2) + '\n')
    print(f'wrote {directory}/manifest.json and install/roots.pem: {len(accepted)} accepted, '
          f'{len(blocks) - len(accepted)} excluded'
          + (f", {len(manifest['removed_upstream'])} removed and {len(manifest['added_upstream'])} added "
             f"upstream since {manifest['history_since']}" if history else ', no history'))


def carried_history(directory, previous, blocks):
    """The manifest's history: what DIR's manifest already records, plus
    what changed upstream since --previous. Empty only when there is
    neither, which the judge refuses."""
    history = {}
    existing = directory / 'manifest.json'
    if existing.exists():
        old = json.loads(existing.read_text())
        kept = [key for key in HISTORY if key in old]
        check(len(kept) in (0, len(HISTORY)),
              f'{existing} keeps only part of its history ({", ".join(kept)}): mend it by hand from git history, '
              'since regenerating would lose the rest')
        history = {key: old[key] for key in kept}
    if previous:
        before = json.loads((previous / 'manifest.json').read_text())
        old_source = (previous / 'cacert.pem').read_bytes()
        check(digest(old_source) == before['source_sha256'], f'{previous}/cacert.pem does not match its manifest')
        history.setdefault('removed_upstream', [])
        history.setdefault('added_upstream', [])
        if not history.get('history_since'):
            history['history_since'] = before['source_date']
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
    for entry in history.get('removed_upstream', []):
        check(entry['der_sha256'] not in {digest(der_of(b)) for b in blocks},
              f"{entry['subject']} is recorded as removed upstream but the source carries it again: "
              'decide its history by hand')
    return {key: history[key] for key in HISTORY} if history else {}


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


def judge(directory):
    manifest = json.loads((directory / 'manifest.json').read_text())
    check_history(manifest)
    source = (directory / 'cacert.pem').read_bytes()
    check(digest(source) == manifest['source_sha256'] == recorded_sha256(directory), 'source sha256')
    check(manifest['source'] == SOURCE_URL, 'source address')
    check(source_date(source) == manifest['source_date'] == directory.name, 'source date')
    blocks = source_blocks(source)
    order = [digest(der_of(b)) for b in blocks]
    check(len(set(order)) == len(order), 'a root appears twice in the source')
    accepted_ids = [e['der_sha256'] for e in manifest['accepted']]
    excluded_ids = [e['der_sha256'] for e in manifest['excluded']]
    # Every source root has exactly one verdict, and the lists keep source order.
    check(sorted(accepted_ids + excluded_ids) == sorted(order), 'a source root without exactly one verdict')
    check(accepted_ids == [h for h in order if h in set(accepted_ids)], 'accepted roots out of source order')
    check(excluded_ids == [h for h in order if h in set(excluded_ids)], 'excluded roots out of source order')
    roots_path = directory / 'install/roots.pem'
    roots = roots_path.read_bytes()
    check(digest(roots) == manifest['bundle_sha256'], 'bundle sha256')
    by_id = dict(zip(order, blocks))
    # The bundle is the header and the accepted roots' source bytes, nothing else.
    check(roots == header(manifest) + b''.join(by_id[h] for h in accepted_ids), 'bundle bytes')
    for entry in manifest['removed_upstream']:
        check(entry['der_sha256'] not in by_id, f"{entry['subject']} is recorded removed but is in the source")
    expected = {e['der_sha256']: e for g in ('accepted', 'excluded') for e in manifest[g]}
    for h, result in zip(order, probe_blocks(blocks), strict=True):
        entry = expected[h]
        check(POLICY[result.reason] == entry['policy'],
              f"{entry['subject']}: the loader says {POLICY[result.reason]}, the manifest {entry['policy']}")
        check(result.status == (STORE_OK if entry['policy'] == 'OK' else STORE_CERTIFICATE), f'status for {entry}')
        check(entry['policy'] != 'OK' or result.count == 1, f'count for {entry}')
    installed = load_bundle(roots_path)
    check([digest(d) for d in installed] == accepted_ids,
          'the loader took other certificates from the bundle than the accepted roots')
    held = removed_held(manifest, installed)
    check(not held, f'the bundle trusts roots removed upstream: {held}')
    removed = manifest['removed_upstream']
    print(f'PASS pinned source and output hashes; {len(accepted_ids)} accepted, '
          f'{len(excluded_ids)} documented exclusions')
    print('PASS unchanged certificate bytes, per-root policy decisions and complete production bundle load')
    print(f"PASS none of the {len(removed)} roots removed upstream since {manifest['history_since']} "
          'is trusted by the bundle, by certificate or by key')


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--generate', type=Path, metavar='DIR')
    parser.add_argument('--previous', type=Path, metavar='OLD_DIR')
    parser.add_argument('--removed-against', type=Path, metavar='BUNDLE')
    args = parser.parse_args()
    if args.previous and not args.generate:
        parser.error('--previous goes with --generate')
    try:
        if args.generate:
            generate(args.generate.resolve(), args.previous and args.previous.resolve())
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
