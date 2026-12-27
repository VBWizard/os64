#!/usr/bin/env python3
"""The committed gpu_tables.inc is what the capture says.

Fails when userland/libdom/gpu_tables.inc differs from what
tools/gen_gpu_tables.py writes from the capture, so a regenerated capture or a
hand edit cannot drift silently; and when a frame, a sandboxed frame or a
worker in the capture has a family's interface other than the top window has
it, since one table serves every realm.
"""
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import gen_gpu_tables as gen  # noqa: E402

failures = 0
committed = gen.OUT.read_text() if gen.OUT.exists() else ''
if committed != gen.generate():
    print('FAIL: userland/libdom/gpu_tables.inc is not what tools/gen_gpu_tables.py writes; run it')
    failures += 1
top = gen.rows('top')
for realm in ('frame', 'sandbox', 'worker'):
    table = gen.rows(realm)
    for names in gen.FAMILIES.values():
        for name in names:
            if gen.interface(table, name) != gen.interface(top, name):
                print('FAIL: %s has %s other than the top window has it' % (realm, name))
                failures += 1
print('gpu tables: %s' % ('PASS' if failures == 0 else '%d failures' % failures))
sys.exit(1 if failures else 0)
