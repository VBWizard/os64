#!/usr/bin/env python3
"""Fetch the Public Suffix List and its test vectors at one pinned commit.

    tools/import_psl.py --check            the tree's files are the bytes
                                           manifest.json pins (no network)
    tools/import_psl.py --fetch            fetch both files at the manifest's
                                           commit; write them only when each
                                           is the digest the manifest records
    tools/import_psl.py --take <commit>    fetch both files at a NEW commit
                                           and rewrite manifest.json for it

The list is DATA, kept byte for byte as upstream wrote it
(userland/libway/psl/README.md): nothing here edits a line. --fetch
reproduces the pinned files, so it writes nothing unless every byte is
what the manifest's digests say. --take is how a newer list is adopted: it
pins what it fetched, and the diff of the .dat is what a reviewer reads
before it is committed.

The one network peer is GitHub (the list's own repository); nothing about
the machine or its user is sent.
"""
import hashlib
import json
import re
import sys
import urllib.request
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
PSL = ROOT / 'userland/libway/psl'
MANIFEST = PSL / 'manifest.json'
REPOSITORY = 'https://github.com/publicsuffix/list'
RAW = 'https://raw.githubusercontent.com/publicsuffix/list/{commit}/{path}'
API = 'https://api.github.com/repos/publicsuffix/list/commits/{commit}'
# Upstream path -> the name it is kept under, beside manifest.json.
FILES = {
    'public_suffix_list.dat': 'public_suffix_list.dat',
    'tests/test_psl.txt': 'test_psl.txt',
}


def sha256(data):
    return hashlib.sha256(data).hexdigest()


def get(url):
    request = urllib.request.Request(url, headers={'User-Agent': 'psl-import'})
    with urllib.request.urlopen(request, timeout=60) as response:
        return response.read()


def fetch(commit):
    if re.fullmatch(r'[0-9a-f]{40}', commit) is None:
        raise SystemExit(f'{commit}: a commit is named by its full 40-digit hash')
    return {upstream: get(RAW.format(commit=commit, path=upstream)) for upstream in FILES}


def check():
    manifest = json.loads(MANIFEST.read_text())
    bad = [name for name in FILES.values()
           if sha256((PSL / name).read_bytes()) != manifest['files'][name]]
    if bad:
        raise SystemExit(f'not the pinned bytes: {bad}')
    print(f'PASS psl: {len(FILES)} files are commit {manifest["commit"][:12]}')


def fetch_pinned():
    manifest = json.loads(MANIFEST.read_text())
    got = fetch(manifest['commit'])
    for upstream, name in FILES.items():
        if sha256(got[upstream]) != manifest['files'][name]:
            raise SystemExit(f'{upstream} at {manifest["commit"]}: digest is not the pinned one; nothing written')
    for upstream, name in FILES.items():
        (PSL / name).write_bytes(got[upstream])
    print(f'WROTE {len(FILES)} files at the pinned commit {manifest["commit"][:12]}')


def take(commit):
    got = fetch(commit)
    info = json.loads(get(API.format(commit=commit)))
    if info.get('sha') != commit:
        raise SystemExit(f'{commit}: GitHub names it {info.get("sha")}')
    PSL.mkdir(parents=True, exist_ok=True)
    for upstream, name in FILES.items():
        (PSL / name).write_bytes(got[upstream])
    manifest = {
        'repository': REPOSITORY,
        'commit': commit,
        'date': info['commit']['committer']['date'],
        'licence': 'MPL-2.0',
        'vectors_licence': 'CC0-1.0',
        'carried_in': 'license/public-suffix-list-LICENSE',
        'files': {name: sha256(got[upstream]) for upstream, name in FILES.items()},
    }
    MANIFEST.write_text(json.dumps(manifest, indent=2) + '\n')
    print(f'WROTE {len(FILES)} files and manifest.json at {commit[:12]} ({manifest["date"]})')


def main():
    if sys.argv[1:] == ['--check']:
        check()
    elif sys.argv[1:] == ['--fetch']:
        fetch_pinned()
    elif len(sys.argv) == 3 and sys.argv[1] == '--take':
        take(sys.argv[2])
    else:
        raise SystemExit(__doc__)


main()
