#!/usr/bin/env python3
"""The root snapshot tool's own rules, on copies of the shipped snapshot.

check_tls_public_roots.py judges the snapshot; this proves the judge and the
generator keep the two promises a snapshot depends on. History the source
cannot give back (the roots removed upstream, what they were then) survives
regeneration and is refused when missing. A bundle is read as the loader
reads it, CRLF and an unterminated last line included, and a bundle the
loader takes nothing from is a failure. The removed-root cases mark some of
the installed roots as removed in a copy, because the removed roots' own
certificates left the tree with the snapshot that held them.
"""
import json
from pathlib import Path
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


def main():
    with tempfile.TemporaryDirectory(prefix='os64-public-roots-test-') as scratch:
        work = Path(scratch)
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
        # the rest, so generation refuses it; one that keeps none writes
        # none, and the judge refuses that.
        broken = json.loads(manifest_bytes)
        del broken['removed_upstream']
        (snap / 'manifest.json').write_text(json.dumps(broken, indent=2) + '\n')
        ok, words = refused(lambda: tool.generate(snap, None), 'part of its history', 'added_upstream')
        case('generation refuses a manifest keeping part of its history', ok, words)
        for key in tool.HISTORY:
            broken.pop(key, None)
        (snap / 'manifest.json').write_text(json.dumps(broken, indent=2) + '\n')
        tool.generate(snap, None)
        ok, words = refused(lambda: tool.judge(snap), 'history_since')
        case('a regeneration with no history to carry is refused by the judge', ok, words)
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
