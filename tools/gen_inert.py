#!/usr/bin/env python3
"""THE INERT TABLE (F36B's design state, PR (2)): what a retired window's
member answers, generated from captured rows and never written by hand.

userland/libdom/inert_rows.txt holds the rows, one a member, each a row of
the frames-f3 W probe (f36w_probe.js) as Chrome 159 answered it on a
removed frame:

    <Interface> <key> = <answer>

<key> is the probe's row with its "R " taken off, in one of four forms:

    <object> <member>               a member read or called
    set <object> <member>           a setter
    ctor <Constructor> [<member>]   a constructor kept from the frame,
                                    called, and a member of what it made
    static <Constructor>.<member>() a static operation of one

<object> is the probe's name for where the member was reached (win, doc,
sel, ...), <member> ends "()" for an operation, and <answer> is the
probe's: a primitive's kind ("0", "null", '""', "undefined", "false"),
"ok" for a setter that throws nothing, "[object X]" for an object the
member makes, or "throws <Name> frame".
A row whose answer yonder cannot give, because Chrome's member returns a
type yonder's does not, says so after the answer, between brackets, with
the answer it gives instead first:

    Window win scrollTo() = undefined [Chrome 159: [object Promise]]

Run with no argument, it writes, from the rows:
  userland/libdom/inert.h            the rows' names (D_INERT_<IFACE>_<MEMBER>)
  userland/libdom/inert.inc          each row's answer kind, for d_inert
  tools/test_dom_frames_door_inert.inc
                                     the frames door's rows: every row's
                                     member is called on a retired owner by
                                     door_inert_cases, its answer compared
                                     with the row
and fails when a row cannot be called from that case (an object it does not
take) or names an answer kind it does not know. With --check it writes
nothing and fails when any of the three files differs from what it would
write: the frames door runs it, which is what holds the table, the code and
the case together (the build compiles the checked-in files).

With --select CAPTURE it rewrites inert_rows.txt's answers from a capture of
f36w_probe.js (its "R ..." rows), keeping the rows' list and bracketed
notes, and fails on a row the capture lacks.
"""
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ROWS = os.path.join(ROOT, 'userland/libdom/inert_rows.txt')
OUT_H = os.path.join(ROOT, 'userland/libdom/inert.h')
OUT_INC = os.path.join(ROOT, 'userland/libdom/inert.inc')
OUT_CASE = os.path.join(ROOT, 'tools/test_dom_frames_door_inert.inc')

# The objects door_inert_cases takes from its frame before removing it, by
# the probe's names. The case is handed this list and fails on a name in it
# that it did not take.
OBJECTS = ('win', 'doc', 'body', 'nav', 'screen', 'perf', 'local', 'session', 'sel', 'mql', 'hist',
           'crypto', 'range', 'xhr', 'style', 'mo', 'ro', 'io', 'anim', 'walker', 'vv', 'ce', 'ms',
           'impl', 'canvas', 'ctx2d', 'img', 'uad')
# The constructors it keeps from the frame. One the frame lacks is kept as
# null without failing the take; a row naming it fails at its call.
CTORS = ('MutationObserver', 'ResizeObserver', 'IntersectionObserver', 'PerformanceObserver', 'MessageChannel',
         'Worker', 'XMLHttpRequest', 'Image', 'Audio', 'MediaSource', 'BroadcastChannel', 'AbortController',
         'AbortSignal', 'Request', 'Response', 'Blob', 'KeyframeEffect', 'Animation', 'DOMParser', 'URL', 'Event',
         'CSSStyleSheet', 'FontFace', 'TextEncoder', 'OffscreenCanvas', 'Path2D', 'DOMMatrix', 'Range', 'Text',
         'DocumentFragment')

# The answer kinds d_inert makes, and the one the member makes itself.
KINDS = {
    'undefined': 'D_INERT_IS_UNDEFINED',
    'ok': 'D_INERT_IS_UNDEFINED',
    'null': 'D_INERT_IS_NULL',
    '0': 'D_INERT_IS_ZERO',
    'false': 'D_INERT_IS_FALSE',
    'true': 'D_INERT_IS_TRUE',
    '""': 'D_INERT_IS_EMPTY_STRING',
    'array:0': 'D_INERT_IS_EMPTY_ARRAY',
    'throws SecurityError frame': 'D_INERT_IS_THROW_SECURITY',
    'throws InvalidStateError frame': 'D_INERT_IS_THROW_INVALID_STATE',
    'throws NetworkError frame': 'D_INERT_IS_THROW_NETWORK',
}
OBJECT_KIND = 'D_INERT_IS_OBJECT'
ROW = re.compile(r'^(\w+) ([\w$. ()]+?) = (.+?)(?: \[(.+)\])?$')
MEMBER = r'[\w$]+(?:\.[\w$]+)*(?:\(\))?'
# Tried in order: "ctor X" would also read as a member X of an object "ctor".
FORMS = (
    ('ctor', re.compile(r'^ctor (\w+)(?: (%s))?$' % MEMBER)),
    ('set', re.compile(r'^set (\w+) ([\w$]+)$')),
    ('static', re.compile(r'^static (\w+)\.([\w$]+\(\))$')),
    ('member', re.compile(r'^(\w+) (%s)$' % MEMBER)),
)


def parse_key(key):
    """(form, holder, member) for a row's key, or None."""
    for form, pattern in FORMS:
        m = pattern.match(key)
        if m:
            return form, m.group(1), m.group(2)
    return None


def row_name(iface, form, member):
    tail = {'member': '', 'set': 'SET_', 'ctor': 'NEW', 'static': ''}[form]
    if member:
        last = re.sub(r'\W', '', member.split('.')[-1]).upper()
        tail = (tail + last) if form != 'ctor' else last
    return 'D_INERT_%s_%s' % (iface.upper(), tail)


def fail(message):
    sys.stderr.write('gen_inert: ' + message + '\n')
    sys.exit(1)


def read_rows():
    rows = []
    seen = set()
    with open(ROWS, encoding='utf-8') as f:
        for n, line in enumerate(f, 1):
            line = line.rstrip('\n')
            if not line or line.startswith('#'):
                continue
            m = ROW.match(line)
            if not m:
                fail('%s:%d: not a row: %s' % (ROWS, n, line))
            iface, key, answer, note = m.groups()
            parsed = parse_key(key)
            if parsed is None:
                fail('%s:%d: not a key the case can call: %s' % (ROWS, n, key))
            form, holder, member = parsed
            if form in ('member', 'set') and holder not in OBJECTS:
                fail('%s:%d: no case holds "%s" (OBJECTS)' % (ROWS, n, holder))
            if form in ('ctor', 'static') and holder not in CTORS:
                fail('%s:%d: no case keeps the constructor "%s" (CTORS)' % (ROWS, n, holder))
            if answer not in KINDS and not re.fullmatch(r'\[object \w+\]', answer):
                fail('%s:%d: no answer kind for "%s"' % (ROWS, n, answer))
            if (answer == 'ok') != (form == 'set'):
                fail('%s:%d: "ok" is a setter\'s answer and only a setter\'s' % (ROWS, n))
            name = row_name(iface, form, member)
            if name in seen:
                fail('%s:%d: %s twice' % (ROWS, n, name))
            seen.add(name)
            rows.append({'iface': iface, 'key': key, 'answer': answer, 'note': note, 'name': name, 'line': line})
    return rows


def c_string(s):
    return '"' + s.replace('\\', '\\\\').replace('"', '\\"') + '"'


def render(rows):
    head = '/* GENERATED by tools/gen_inert.py from inert_rows.txt: run it, never edit this. */\n'
    h = [head, '#ifndef DOM_INERT_H\n#define DOM_INERT_H\n\n',
         '/* What a retired window\'s member answers (d_inert, inert.inc): a row each. */\n',
         'enum {\n']
    h += ['    %s,\n' % r['name'] for r in rows]
    h += ['    D_INERT_ROWS\n};\n\n',
          'enum {\n',
          '    D_INERT_IS_UNDEFINED, D_INERT_IS_NULL, D_INERT_IS_ZERO, D_INERT_IS_FALSE, D_INERT_IS_TRUE,\n',
          '    D_INERT_IS_EMPTY_STRING, D_INERT_IS_EMPTY_ARRAY, D_INERT_IS_THROW_SECURITY,\n',
          '    D_INERT_IS_THROW_INVALID_STATE, D_INERT_IS_THROW_NETWORK,\n',
          '    /* An object of the row\'s interface, which the member makes. */\n',
          '    D_INERT_IS_OBJECT\n};\n\n#endif\n']
    inc = [head, 'static const unsigned char kInertAnswer[D_INERT_ROWS] = {\n']
    inc += ['    [%s] = %s,\n' % (r['name'], KINDS.get(r['answer'], OBJECT_KIND)) for r in rows]
    inc += ['};\n']
    case = [head, '/* Each row: the object and member the probe called, and the answer the case expects. */\n',
            'static const char *const door_inert_rows[] = {\n']
    case += ['    %s,\n' % c_string('%s = %s' % (r['key'], r['answer'])) for r in rows]
    case += ['};\n',
             '/* The objects the case must take from its frame, and the constructors it keeps (OBJECTS, CTORS). */\n',
             'static const char door_inert_objects[] = %s;\n' % c_string(' '.join(OBJECTS)),
             'static const char door_inert_ctors[] = %s;\n' % c_string(' '.join(CTORS))]
    return {OUT_H: ''.join(h), OUT_INC: ''.join(inc), OUT_CASE: ''.join(case)}


# A row whose key the capture spells otherwise: f36w_probe.js writes a made
# object's member that throws as "<key> (member)".
CAPTURE_KEY = {'ctor MediaSource addSourceBuffer()': 'ctor MediaSource (member)'}


def select(capture):
    answers = {}
    with open(capture, encoding='utf-8') as f:
        for line in f:
            if line.startswith('R '):
                key, _, value = line[2:].rstrip('\n').partition(' = ')
                answers[key] = value
    out = []
    with open(ROWS, encoding='utf-8') as f:
        for line in f:
            line = line.rstrip('\n')
            m = ROW.match(line) if line and not line.startswith('#') else None
            if not m:
                out.append(line)
                continue
            iface, key, answer, note = m.groups()
            said = CAPTURE_KEY.get(key, key)
            if said not in answers:
                fail('the capture has no row "R %s"' % said)
            if note:
                # The answer is yonder's; the note keeps Chrome's.
                note = re.sub(r'Chrome 159: .*', 'Chrome 159: ' + answers[said], note)
                out.append('%s %s = %s [%s]' % (iface, key, answer, note))
            else:
                out.append('%s %s = %s' % (iface, key, answers[said]))
    with open(ROWS, 'w', encoding='utf-8') as f:
        f.write('\n'.join(out) + '\n')


def main():
    args = sys.argv[1:]
    if args[:1] == ['--select']:
        if len(args) != 2:
            fail('--select CAPTURE')
        select(args[1])
        args = []
    check = args == ['--check']
    if args and not check:
        fail('usage: gen_inert.py [--check | --select CAPTURE]')
    files = render(read_rows())
    stale = []
    for path, text in files.items():
        old = open(path, encoding='utf-8').read() if os.path.exists(path) else None
        if old != text:
            if check:
                stale.append(os.path.relpath(path, ROOT))
            else:
                with open(path, 'w', encoding='utf-8') as f:
                    f.write(text)
    if stale:
        fail('out of date, run tools/gen_inert.py: ' + ', '.join(stale))


if __name__ == '__main__':
    main()
