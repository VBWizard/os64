#!/usr/bin/env python3
"""The committed family_tables.inc is what the captures say.

Fails when userland/libdom/family_tables.inc differs from what
tools/gen_family_tables.py writes from the captures, so a regenerated
capture or a hand edit cannot drift silently; and when a realm of a capture
has a family's interface other than the realm the table is read from has
it, since one table serves every window: the WebGL capture's frame,
sandboxed frame and worker against its top window, and the Trusted Types
capture's same-origin, sandboxed and srcdoc frames against its window (its
worker's difference is the table's `workers` column, as is that of the
Notification capture's worker, its one other realm).
"""
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import gen_family_tables as gen  # noqa: E402

failures = 0
committed = gen.OUT.read_text() if gen.OUT.exists() else ''
if committed != gen.generate():
    print('FAIL: userland/libdom/family_tables.inc is not what tools/gen_family_tables.py writes; run it')
    failures += 1
sources = {
    'gpu': (gen.gpu_rows(), {realm: gen.gpu_rows(realm) for realm in ('frame', 'sandbox', 'worker')}),
    'tt': (gen.tt_rows('window'), {realm: gen.tt_rows(realm) for realm in ('frame', 'sandboxed', 'srcdoc')}),
    'note': (gen.note_rows('window'), {}),
}
for source, names in gen.FAMILIES.values():
    base, realms = sources[source]
    for realm, table in realms.items():
        for name in names:
            if gen.interface(table, name, realm) != gen.interface(base, name, source):
                print('FAIL: %s has %s other than the table\'s realm has it' % (realm, name))
                failures += 1
print('family tables: %s' % ('PASS' if failures == 0 else '%d failures' % failures))
sys.exit(1 if failures else 0)
