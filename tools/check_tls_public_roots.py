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
BLOCK = re.compile(rb'-----BEGIN CERTIFICATE-----.*?-----END CERTIFICATE-----\n', re.S)
# os64_tls_trust_load_pem's statuses this tool expects (tls.h): a refused
# certificate is OS64_TLS_STORE_CERTIFICATE, and it fails the whole load.
STORE_OK, STORE_CERTIFICATE = 0, 6


def snapshot():
    """The snapshot's directory: the one dated directory under trust/mozilla."""
    found = [p for p in SNAPSHOTS.iterdir() if p.is_dir() and re.fullmatch(r'\d{4}-\d{2}-\d{2}', p.name)]
    if len(found) != 1:
        sys.exit(f'FAIL {SNAPSHOTS} holds {len(found)} dated snapshots; it holds exactly one '
                 '(the previous one is deleted in the change that installs the next)')
    return found[0]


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
    if not match:
        sys.exit('FAIL the source names no "Certificate data from Mozilla as of" date')
    stamp = ' '.join(match.group(1).decode('ascii').split())
    return datetime.datetime.strptime(stamp, '%a %b %d %H:%M:%S %Y %Z').date().isoformat()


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


def probe(blocks, bundles):
    """Load each block, then each bundle, through the production PEM loader.

    Returns (status, reason, certificates) per file, blocks first."""
    userland = ROOT / 'userland'
    # Link the production BearSSL object archive into a host probe. The policy
    # and PEM sources are also compiled with sanitizers; only OS allocation
    # and memory operations are substituted, not the certificate decisions.
    subprocess.run(['make', '-C', str(userland), '-j4', str(userland / 'bin/libtls.so')],
                   check=True, stdout=subprocess.DEVNULL)
    with tempfile.TemporaryDirectory(prefix='os64-public-roots-') as directory:
        work = Path(directory)
        paths = []
        for i, block in enumerate(blocks):
            path = work / f'root-{i:03d}.pem'
            path.write_bytes(block)
            paths.append(path)
        program = work / 'probe'
        port = userland / 'libtls/port'
        command = [os.environ.get('HOST_CC', 'cc'), '-std=c11', '-O2', '-g', '-Wall', '-Wextra', '-Werror',
                   '-ffunction-sections', '-fdata-sections', '-fsanitize=address,undefined',
                   '-fno-sanitize-recover=all', '-fno-pie', '-no-pie', '-include', str(port / 'config.h')]
        command += ['-I' + str(ROOT / p) for p in ('userland/libtls/include', 'userland/libtls/upstream/inc',
                                                 'userland/libos64/include', 'abi/include')]
        command += [str(ROOT / 'tools/tls_roots_probe.c')]
        command += [str(port / f) for f in ('certificate_der.c', 'certificate_policy.c', 'trust_pem.c')]
        command += [str(userland / 'obj/tls-shared/core.a'), '-Wl,--gc-sections,-z,noexecstack', '-o', str(program)]
        subprocess.run(command, check=True)
        env = os.environ.copy()
        env.setdefault("ASAN_OPTIONS", "detect_leaks=1")
        output = subprocess.check_output([str(program), *map(str, paths), *map(str, bundles)], env=env, text=True)
    lines = [line.rsplit(' ', 4) for line in output.splitlines()]
    assert len(lines) == len(blocks) + len(bundles), output
    return [(int(status), int(reason), int(count)) for _, status, reason, _, count in lines]


def generate(directory, previous):
    source = (directory / 'cacert.pem').read_bytes()
    sha = digest(source)
    if recorded_sha256(directory) != sha:
        sys.exit(f'FAIL {directory}/cacert.pem does not match its cacert.pem.sha256')
    date = source_date(source)
    if directory.name != date:
        sys.exit(f'FAIL the source is dated {date}; its directory must be named that, not {directory.name}')
    blocks = BLOCK.findall(source)
    verdicts = probe(blocks, [])
    manifest = {'source': SOURCE_URL, 'source_date': date, 'source_sha256': sha, 'accepted': [], 'excluded': []}
    accepted = []
    for block, (status, reason, count) in zip(blocks, verdicts, strict=True):
        entry = {'subject': subject_of(block), 'der_sha256': digest(der_of(block)), 'policy': POLICY[reason]}
        if status == STORE_OK and reason == 0 and count == 1:
            manifest['accepted'].append(entry)
            accepted.append(block)
        elif status == STORE_CERTIFICATE and reason != 0:
            manifest['excluded'].append(entry)
        else:
            sys.exit(f'FAIL the loader answered status {status} reason {reason} for {entry["subject"]}')
    if previous:
        # What changed upstream since the last snapshot, so the record of a
        # removal outlives the directory that held the removed root.
        old = json.loads((previous / 'manifest.json').read_text())
        old_source = (previous / 'cacert.pem').read_bytes()
        assert digest(old_source) == old['source_sha256']
        now = {digest(der_of(b)) for b in blocks}
        then = {digest(der_of(b)): b for b in BLOCK.findall(old_source)}
        verdict = {e['der_sha256']: e['policy'] for g in ('accepted', 'excluded') for e in old[g]}
        manifest['removed_upstream'] = [
            {'subject': subject_of(b), 'der_sha256': h, 'spki_sha256': digest(spki_of(der_of(b))),
             'last_snapshot': old['source_date'], 'policy_then': verdict[h]}
            for h, b in then.items() if h not in now]
        manifest['added_upstream'] = [
            e for g in ('accepted', 'excluded') for e in manifest[g] if e['der_sha256'] not in then]
    bundle = header(manifest) + b''.join(accepted)
    manifest['bundle_sha256'] = digest(bundle)
    (directory / 'install').mkdir(exist_ok=True)
    (directory / 'install/roots.pem').write_bytes(bundle)
    (directory / 'manifest.json').write_text(json.dumps(manifest, indent=2) + '\n')
    print(f'wrote {directory}/manifest.json and install/roots.pem: {len(accepted)} accepted, '
          f'{len(blocks) - len(accepted)} excluded'
          + (f", {len(manifest['removed_upstream'])} removed and {len(manifest['added_upstream'])} added upstream"
             if previous else ''))


def removed_held(manifest, bundle_blocks):
    """Each root the manifest records as removed upstream that the bundle
    still trusts, with why: its certificate, or another carrying its key.

    The loader makes an anchor of exactly a certificate's subject and key
    (os64_tls_trust_add_der), so a bundle whose certificates all load
    trusts a removed root's key exactly when one of them carries it."""
    held = []
    ders = {digest(der_of(b)): der_of(b) for b in bundle_blocks}
    keys = {digest(spki_of(d)) for d in ders.values()}
    for entry in manifest.get('removed_upstream', []):
        if entry['der_sha256'] in ders:
            held.append((entry['subject'], 'its certificate'))
        elif entry['spki_sha256'] in keys:
            held.append((entry['subject'], 'its key, in another certificate'))
    return held


def judge(directory):
    manifest = json.loads((directory / 'manifest.json').read_text())
    source = (directory / 'cacert.pem').read_bytes()
    assert digest(source) == manifest['source_sha256'] == recorded_sha256(directory), 'source sha256'
    assert manifest['source'] == SOURCE_URL
    assert source_date(source) == manifest['source_date'] == directory.name, 'source date'
    blocks = BLOCK.findall(source)
    order = [digest(der_of(b)) for b in blocks]
    assert len(set(order)) == len(order), 'a root appears twice in the source'
    accepted_ids = [e['der_sha256'] for e in manifest['accepted']]
    excluded_ids = [e['der_sha256'] for e in manifest['excluded']]
    # Every source root has exactly one verdict, and the lists keep source order.
    assert sorted(accepted_ids + excluded_ids) == sorted(order), 'a source root without exactly one verdict'
    assert accepted_ids == [h for h in order if h in set(accepted_ids)], 'accepted roots out of source order'
    assert excluded_ids == [h for h in order if h in set(excluded_ids)], 'excluded roots out of source order'
    roots = (directory / 'install/roots.pem').read_bytes()
    assert digest(roots) == manifest['bundle_sha256'], 'bundle sha256'
    by_id = dict(zip(order, blocks))
    # The bundle is the header and the accepted roots' source bytes, nothing else.
    assert roots == header(manifest) + b''.join(by_id[h] for h in accepted_ids), 'bundle bytes'
    removed = manifest.get('removed_upstream', [])
    for entry in removed:
        assert entry['der_sha256'] not in by_id, f"{entry['subject']} is recorded removed but is in the source"
    for entry in manifest.get('added_upstream', []):
        assert entry['der_sha256'] in by_id, f"{entry['subject']} is recorded added but is not in the source"
    verdicts = probe(blocks, [directory / 'install/roots.pem'])
    expected = {e['der_sha256']: e for g in ('accepted', 'excluded') for e in manifest[g]}
    for h, (status, reason, count) in zip(order, verdicts[:-1], strict=True):
        entry = expected[h]
        assert POLICY[reason] == entry['policy'], entry
        assert status == (STORE_OK if entry['policy'] == 'OK' else STORE_CERTIFICATE), entry
        assert entry['policy'] != 'OK' or count == 1, entry
    assert verdicts[-1] == (STORE_OK, 0, len(accepted_ids)), f'bundle load {verdicts[-1]}'
    held = removed_held(manifest, BLOCK.findall(roots))
    assert not held, f'the bundle trusts roots removed upstream: {held}'
    print(f'PASS pinned source and output hashes; {len(accepted_ids)} accepted, '
          f'{len(excluded_ids)} documented exclusions')
    print('PASS unchanged certificate bytes, per-root policy decisions and complete production bundle load')
    print(f'PASS none of the {len(removed)} roots removed upstream since '
          f"{removed[0]['last_snapshot'] if removed else 'the last snapshot'} is trusted by the bundle, "
          'by certificate or by key')


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--generate', type=Path, metavar='DIR')
    parser.add_argument('--previous', type=Path, metavar='OLD_DIR')
    parser.add_argument('--removed-against', type=Path, metavar='BUNDLE')
    args = parser.parse_args()
    if args.previous and not args.generate:
        parser.error('--previous goes with --generate')
    if args.generate:
        generate(args.generate.resolve(), args.previous and args.previous.resolve())
    elif args.removed_against:
        directory = snapshot()
        manifest = json.loads((directory / 'manifest.json').read_text())
        held = removed_held(manifest, BLOCK.findall(args.removed_against.read_bytes()))
        for subject, why in held:
            print(f'FAIL {args.removed_against} trusts {subject}, removed upstream after '
                  f"{manifest['removed_upstream'][0]['last_snapshot']}: {why}")
        if held:
            sys.exit(1)
        print(f"PASS {args.removed_against} trusts none of the {len(manifest.get('removed_upstream', []))} "
              'roots removed upstream')
    else:
        judge(snapshot())


if __name__ == '__main__':
    main()
