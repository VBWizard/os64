#!/usr/bin/env python3
"""The committed tt_types.inc is what Chrome's type mapping says.

Fails when userland/libdom/tt_types.inc differs from what
tools/gen_tt_types.py writes from tools/tt_captures/chrome_type_mapping.json,
so a regenerated mapping or a hand edit cannot drift silently
(TRUSTED_TYPES.md § 3.2); when the probe's `getTypeMapping` row, which the
probe cut short, does not begin the mapping the table was made from; and
when the srcdoc realm's rows the DOM host does not replay are not the
frame's, which it does.
"""
import json
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import gen_tt_types as gen  # noqa: E402

failures = 0
committed = gen.OUT.read_text() if gen.OUT.exists() else ''
if committed != gen.generate():
    print('FAIL: userland/libdom/tt_types.inc is not what tools/gen_tt_types.py writes; run it')
    failures += 1
capture = gen.ROOT / 'tools/tt_captures/chrome159_tt.txt'
compact = json.dumps(json.loads(gen.MAPPING.read_text()), separators=(',', ':'))
for line in capture.read_text().splitlines():
    parts = line.split('|', 5)
    if len(parts) == 6 and parts[2] == 'api' and parts[3] == 'getTypeMapping':
        shown = parts[5][len('string '):].rstrip('.')
        if not parts[5].startswith('string ') or not compact.startswith(shown):
            print('FAIL: %s\'s getTypeMapping row is not the mapping\'s beginning' % parts[1])
            failures += 1
# The DOM host replays the capture in a window, a frame, a sandboxed frame
# and a worker (tools/test_dom_tt.inc), not in the srcdoc frame: its shape,
# api and types rows are the frame's, row for row, and its sink rows differ
# from the frame's only where the probe met a srcdoc document with no body
# yet (tools/tt_captures/README).
realms = {}
for line in capture.read_text().splitlines():
    parts = line.split('|', 5)
    if len(parts) == 6 and parts[2] in ('shape', 'api', 'types'):
        realms.setdefault(parts[1], {})['|'.join(parts[2:5])] = parts[5]
if realms.get('srcdoc') != realms.get('frame'):
    print('FAIL: the srcdoc realm\'s shape, api or types rows are not the frame\'s')
    failures += 1
print('tt types: %s' % ('PASS' if failures == 0 else '%d failures' % failures))
sys.exit(1 if failures else 0)
