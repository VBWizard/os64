#!/usr/bin/env python3
"""One deliberate break at a time to yonder's link records
(userland/apps/yonder/owl.c and owl.h: the header's rules and their order,
each type's bound, the reader's pieces, end-of-file inside a record, the
writer's layout and its refusals, and each payload's fields), against
tools/test_owl_host.sh: a mutant is CAUGHT when the suite fails, MISSED when
it passes, which means a test is missing and gets written. A build failure
is neither. A mutant that loops forever is caught by the timeout.

Each mutant is applied to the tree's copy of its file, the suite is run, and
the file is put back from the bytes read before the change, checked byte for
byte, whatever happens. Run it through tools/mutants_parallel.py, never
beside another harness that edits the same tree; the per-mutant logs are in
--logs.

Not here, because no input can tell them apart from owl as it is: dropping
owl_take's guard for a broken reader (a broken reader's header is whole, so
it meets the same rule again and takes nothing), and dropping its guard for
a NEED not yet answered (the whole header with no buffer asks again).
"""
import argparse
import pathlib
import re
import subprocess
import sys

CASES = 'bash tools/test_owl_host.sh'
OWL = 'userland/apps/yonder/owl.c'
OWL_H = 'userland/apps/yonder/owl.h'

mutants = [
    # The header's rules.
    ('the-magic-skips-its-last-byte', OWL,
     "if (h[0] != 'O' || h[1] != 'W' || h[2] != 'L' || h[3] != '1') return OWL_BAD_MAGIC;",
     "if (h[0] != 'O' || h[1] != 'W' || h[2] != 'L') return OWL_BAD_MAGIC;"),
    ('an-unknown-type-let-through', OWL,
     'if (!owl_type_known(*type)) return OWL_UNKNOWN_TYPE;',
     'if (!owl_type_known(*type) && *type == 0xff) return OWL_UNKNOWN_TYPE;'),
    ('jar-is-unknown', OWL,
     'return type >= OWL_HELLO && type <= OWL_PORT_CLOSE;',
     'return type == OWL_HELLO || (type >= OWL_STATE && type <= OWL_PORT_CLOSE);'),
    ('type-twelve-is-known', OWL,
     'return type >= OWL_HELLO && type <= OWL_PORT_CLOSE;',
     'return type >= OWL_HELLO && type <= OWL_PORT_CLOSE + 1;'),
    ('a-header-flag-let-through', OWL,
     '    if (h[5] != 0) return OWL_HEADER_FLAGS;\n', ''),
    ('the-reserved-high-byte-unread', OWL,
     'if (h[6] != 0 || h[7] != 0) return OWL_RESERVED;',
     'if (h[6] != 0) return OWL_RESERVED;'),
    ('the-length-at-the-maximum-refused', OWL,
     'if (*length > owl_payload_max(*type)) return OWL_TOO_LONG;',
     'if (*length >= owl_payload_max(*type) && *length != 0) return OWL_TOO_LONG;'),
    ('the-length-unchecked', OWL,
     '    if (*length > owl_payload_max(*type)) return OWL_TOO_LONG;\n', ''),
    ('the-length-read-big-endian', OWL,
     'return (uint32_t)b[0] | (uint32_t)b[1] << 8 | (uint32_t)b[2] << 16 | (uint32_t)b[3] << 24;',
     'return (uint32_t)b[3] | (uint32_t)b[2] << 8 | (uint32_t)b[1] << 16 | (uint32_t)b[0] << 24;'),
    ('the-flags-before-the-type', OWL,
     '    if (!owl_type_known(*type)) return OWL_UNKNOWN_TYPE;\n    if (h[5] != 0) return OWL_HEADER_FLAGS;\n',
     '    if (h[5] != 0) return OWL_HEADER_FLAGS;\n    if (!owl_type_known(*type)) return OWL_UNKNOWN_TYPE;\n'),
    # Each type's bound.
    ('hello-one-short', OWL, 'case OWL_HELLO: return OWL_HELLO_MAX;', 'case OWL_HELLO: return OWL_HELLO_MAX - 1;'),
    ('sever-carries-nothing', OWL, 'case OWL_SEVER: return 1;', 'case OWL_SEVER: return 0;'),
    ('jar-one-short', OWL, 'case OWL_JAR: return OWL_JAR_MAX;', 'case OWL_JAR: return OWL_JAR_MAX - 1;'),
    ('jar-bounded-by-a-message', OWL, 'case OWL_JAR: return OWL_JAR_MAX;', 'case OWL_JAR: return OWL_MESSAGE_MAX;'),
    ('a-message-bounded-by-its-pack', OWL, 'case OWL_MESSAGE: return OWL_MESSAGE_MAX;', 'case OWL_MESSAGE: return OWL_PACK_MAX;'),
    ('navigate-bounded-for-one-address', OWL_H,
     '(1u + 1u + 1u + 2u * OWL_STRING_MAX(OWL_ADDRESS_MAX) + OWL_STRING_MAX(OWL_ORIGIN_MAX) + \\\n',
     '(1u + 1u + 1u + OWL_STRING_MAX(OWL_ADDRESS_MAX) + OWL_STRING_MAX(OWL_ORIGIN_MAX) + \\\n'),
    ('navigate-bounded-without-a-type', OWL_H,
     'OWL_STRING_MAX(OWL_CONTENT_TYPE_MAX) + OWL_STRING_MAX(OWL_BODY_MAX))', 'OWL_STRING_MAX(OWL_BODY_MAX))'),
    ('a-type-of-256', OWL_H, '#define OWL_CONTENT_TYPE_MAX 255u', '#define OWL_CONTENT_TYPE_MAX 256u'),
    ('a-body-one-over', OWL_H, '#define OWL_BODY_MAX (32u << 10)', '#define OWL_BODY_MAX ((32u << 10) + 1u)'),
    ('a-name-of-256', OWL_H, '#define OWL_NAME_MAX 255u', '#define OWL_NAME_MAX 256u'),
    ('an-origin-of-511', OWL_H, '#define OWL_ORIGIN_MAX 512u', '#define OWL_ORIGIN_MAX 511u'),
    ('an-address-of-8192', OWL_H, '#define OWL_ADDRESS_MAX 8191u', '#define OWL_ADDRESS_MAX 8192u'),
    # The reader's pieces.
    ('a-broken-reader-forgets-its-rule', OWL, '            r->broken = rule;\n', ''),
    ('an-empty-record-needs-a-buffer', OWL, '        if (r->length == 0) return record_done(r, event);\n', ''),
    ('the-payload-taken-one-short', OWL,
     'while (r->payload_have < r->length && at < n)', 'while (r->payload_have + 1 < r->length && at < n)'),
    ('the-header-taken-one-short', OWL,
     'while (r->header_have < OWL_HEADER_BYTES && at < n)', 'while (r->header_have < OWL_HEADER_BYTES - 1 && at < n)'),
    ('a-record-keeps-its-header', OWL,
     '    r->header_have = 0;\n    r->payload = NULL;\n', '    r->payload = NULL;\n'),
    ('a-record-keeps-its-buffer', OWL,
     '    r->payload = NULL;\n    r->payload_have = 0;\n    return OWL_RECORD;',
     '    r->payload_have = 0;\n    return OWL_RECORD;'),
    ('the-payload-bytes-not-counted-used', OWL,
     '    *used = at;\n    if (r->payload_have < r->length) return OWL_MORE;',
     '    *used = 0;\n    if (r->payload_have < r->length) return OWL_MORE;'),
    ('a-give-leaves-it-needing', OWL, '    r->needing = false;\n}', '}'),
    ('a-broken-reader-is-under-way', OWL,
     'return r->broken == OWL_OK && r->header_have != 0;', 'return r->header_have != 0;'),
    ('a-header-part-is-not-under-way', OWL,
     'return r->broken == OWL_OK && r->header_have != 0;', 'return r->broken == OWL_OK && r->header_have == OWL_HEADER_BYTES;'),
    # The writer's layout and its refusals.
    ('u16-written-big-endian', OWL,
     'uint8_t b[2] = {(uint8_t)v, (uint8_t)(v >> 8)};', 'uint8_t b[2] = {(uint8_t)(v >> 8), (uint8_t)v};'),
    ('u32-loses-its-top-byte', OWL, '(uint8_t)(v >> 16), (uint8_t)(v >> 24)};', '(uint8_t)(v >> 16), 0};'),
    ('exact-room-refused', OWL,
     'if (w->short_of_room || (size_t)(w->end - w->at) < n) {', 'if (w->short_of_room || (size_t)(w->end - w->at) <= n) {'),
    ('room-unchecked', OWL,
     'if (w->short_of_room || (size_t)(w->end - w->at) < n) {', 'if (w->short_of_room) {'),
    ('short-of-room-answers-a-size', OWL,
     'return w->short_of_room ? 0 : (size_t)(w->at - buffer);', 'return (size_t)(w->at - buffer);'),
    ('a-nul-written', OWL,
     '        if (s.bytes[i] == 0) return false;', '        if (s.bytes[i] == 0 && i > s.length) return false;'),
    ('an-empty-field-written', OWL,
     'if (s.length < lowest || s.length > bound || (s.length && !s.bytes)) return false;',
     'if ((s.length < lowest && lowest > 1) || s.length > bound || (s.length && !s.bytes)) return false;'),
    ('a-field-at-its-bound-refused', OWL,
     'if (s.length < lowest || s.length > bound || (s.length && !s.bytes)) return false;',
     'if (s.length < lowest || s.length >= bound || (s.length && !s.bytes)) return false;'),
    ('cookie-mode-three-written', OWL, 'h->cookies < OWL_COOKIE_MODES &&', 'h->cookies <= OWL_COOKIE_MODES &&'),
    ('a-width-below-minus-one-written', OWL,
     'h->width >= -1 && h->height >= -1', 'h->height >= -1'),
    ('hello-sized-without-the-names-length', OWL,
     'OWL_HEADER_BYTES + 14u + 4u + h->name.length', 'OWL_HEADER_BYTES + 14u + h->name.length'),
    ('hello-writes-cookies-twice', OWL,
     '    put_u8(&w, h->cookies);\n    put_u8(&w, 0);', '    put_u8(&w, h->cookies);\n    put_u8(&w, h->cookies);'),
    ('navigate-sized-without-from', OWL,
     'n->address.length + n->from.length + n->initiator.length', 'n->address.length + n->initiator.length'),
    ('a-navigate-body-past-its-bound-written', OWL, ' || n->body.length > OWL_BODY_MAX ||\n', ' ||\n'),
    ('a-navigate-type-unjudged-by-its-writer', OWL,
     '        !string_fits(n->type, 0, OWL_CONTENT_TYPE_MAX) || ', '        '),
    ('a-body-that-is-not-there-written', OWL, '        (n->body.length && !n->body.bytes) || ', '        '),
    ('a-get-writes-a-body', OWL, ' || !navigate_carries_its_own(n))\n', ')\n'),
    ('a-downgrade-needs-no-post', OWL,
     ' && (!(bits & OWL_NAVIGATE_DOWNGRADE) || (bits & OWL_NAVIGATE_POST));', ';'),
    ('a-get-may-carry-a-type', OWL,
     '(n->type.length == 0 && n->body.length == 0)', '(n->body.length == 0)'),
    ('a-get-may-carry-a-body', OWL,
     '(n->type.length == 0 && n->body.length == 0)', '(n->type.length == 0)'),
    ('a-fifth-policy-written', OWL, 'n->opener_policy > OWL_OPENER_POLICIES ||', ''),
    ('the-fourth-policy-not-written', OWL,
     'n->opener_policy > OWL_OPENER_POLICIES ||', 'n->opener_policy >= OWL_OPENER_POLICIES ||'),
    ('a-ninth-referrer-policy-written', OWL, 'n->referrer_policy >= OWL_REFERRER_POLICIES || ', ''),
    ('a-ninth-referrer-policy-taken', OWL,
     '    fail(&p, out->referrer_policy >= OWL_REFERRER_POLICIES, OWL_BAD_VALUE);\n', ''),
    ('the-eighth-referrer-policy-refused', OWL,
     'fail(&p, out->referrer_policy >= OWL_REFERRER_POLICIES, OWL_BAD_VALUE);',
     'fail(&p, out->referrer_policy >= OWL_REFERRER_POLICIES - 1, OWL_BAD_VALUE);'),
    ('a-pack-past-its-bound-written', OWL, 'm->pack.length > OWL_PACK_MAX)', 'm->pack.length > OWL_PACK_MAX + 1)'),
    ('a-message-length-without-its-pack', OWL,
     '(uint32_t)(size - OWL_HEADER_BYTES) + m->pack.length', '(uint32_t)(size - OWL_HEADER_BYTES)'),
    ('sever-written-empty', OWL,
     'if (type != OWL_FOCUS && type != OWL_CLOSE && type != OWL_CLOSING) return 0;',
     'if (type != OWL_FOCUS && type != OWL_CLOSE && type != OWL_CLOSING && type != OWL_SEVER) return 0;'),
    ('sever-why-three-written', OWL, 'if (why >= OWL_SEVER_WHYS) return 0;', 'if (why > OWL_SEVER_WHYS) return 0;'),
    ('sever-why-two-unknown', OWL_H, '#define OWL_SEVER_WHYS 3u', '#define OWL_SEVER_WHYS 2u'),
    # A JAR's head.
    ('jar-head-written-without-its-bits', OWL,
     '    put_header(&w, OWL_JAR, 1u + changes_length);\n    put_u8(&w, bits);\n',
     '    put_header(&w, OWL_JAR, changes_length);\n'),
    ('jar-length-without-its-bits', OWL,
     'put_header(&w, OWL_JAR, 1u + changes_length);', 'put_header(&w, OWL_JAR, changes_length);'),
    ('jar-changes-past-their-bound-written', OWL,
     'changes_length > OWL_JAR_CHANGES_MAX) return 0;', 'changes_length > OWL_JAR_MAX) return 0;'),
    ('jar-undefined-bit-written', OWL, "if ((bits & ~OWL_JAR_BITS) || changes_length", "if (changes_length"),
    # Each payload's fields.
    ('a-field-reads-one-past', OWL,
     'if ((size_t)(p->end - p->at) < n) {', 'if ((size_t)(p->end - p->at) + 1 < n) {'),
    ('a-string-one-past-its-bound', OWL, '    if (length > bound) {', '    if (length > bound + 1) {'),
    ('an-empty-string-taken', OWL, '    if (length < lowest) {', '    if (length + 1 < lowest) {'),
    ('a-nul-past-the-first-byte-taken', OWL, '        if (bytes[i] == 0) {', '        if (bytes[i] == 0 && i == 0) {'),
    ('a-later-rule-overwrites-the-first', OWL,
     'if (p->rule == OWL_OK && broken) p->rule = rule;', 'if (broken) p->rule = rule;'),
    ('trailing-bytes-taken', OWL,
     '    if (p->rule == OWL_OK && p->at != p->end) p->rule = OWL_TRAILING;\n', ''),
    ('version-zero-taken', OWL, '    fail(&p, out->version == 0, OWL_BAD_VALUE);\n', ''),
    ('role-two-taken', OWL,
     'fail(&p, out->role > OWL_ROLE_OPENED, OWL_BAD_VALUE);', 'fail(&p, out->role > OWL_ROLE_OPENED + 1, OWL_BAD_VALUE);'),
    ('hello-bit-four-taken', OWL,
     'fail(&p, (out->bits & ~OWL_HELLO_BITS) != 0, OWL_BAD_BITS);', 'fail(&p, (out->bits & ~0x1fu) != 0, OWL_BAD_BITS);'),
    ('hello-jar-bit-refused', OWL_H, '#define OWL_HELLO_BITS 0x0Fu', '#define OWL_HELLO_BITS 0x07u'),
    ('the-zero-byte-unread', OWL, 'fail(&p, zero != 0, OWL_BAD_VALUE);', '(void)zero;'),
    ('a-height-below-minus-one-taken', OWL, '    fail(&p, out->height < -1, OWL_BAD_VALUE);\n', ''),
    ('cookie-mode-three-taken', OWL,
     'fail(&p, out->cookies >= OWL_COOKIE_MODES, OWL_BAD_VALUE);', 'fail(&p, out->cookies > OWL_COOKIE_MODES, OWL_BAD_VALUE);'),
    ('version-read-big-endian', OWL,
     'out->version = (uint16_t)(b[0] | b[1] << 8);', 'out->version = (uint16_t)(b[1] | b[0] << 8);'),
    ('a-state-with-no-origin-taken', OWL,
     '    out->address = take_string(&p, 1, OWL_ADDRESS_MAX);\n    out->origin = take_string(&p, 1, OWL_ORIGIN_MAX);',
     '    out->address = take_string(&p, 1, OWL_ADDRESS_MAX);\n    out->origin = take_string(&p, 0, OWL_ORIGIN_MAX);'),
    ('navigate-wants-a-from', OWL,
     'out->from = take_string(&p, 0, OWL_ADDRESS_MAX);', 'out->from = take_string(&p, 1, OWL_ADDRESS_MAX);'),
    ('navigate-bit-five-taken', OWL, 'return !(bits & ~OWL_NAVIGATE_BITS) && ', 'return !(bits & ~0x3Fu) && '),
    ('navigate-bits-unread', OWL, '    fail(&p, !navigate_bits_hold(out->bits), OWL_BAD_BITS);\n', ''),
    ('a-navigate-type-past-its-bound-taken', OWL,
     'out->type = take_string(&p, 0, OWL_CONTENT_TYPE_MAX);', 'out->type = take_string(&p, 0, OWL_BODY_MAX);'),
    ('a-navigate-wants-a-type', OWL,
     'out->type = take_string(&p, 0, OWL_CONTENT_TYPE_MAX);', 'out->type = take_string(&p, 1, OWL_CONTENT_TYPE_MAX);'),
    ('a-navigate-body-past-its-bound-taken', OWL, '    fail(&p, body > OWL_BODY_MAX, OWL_FIELD_LONG);\n', ''),
    ('a-get-with-a-body-taken', OWL, '    fail(&p, !navigate_carries_its_own(out), OWL_BAD_VALUE);\n', ''),
    ('a-fifth-policy-taken', OWL, '    fail(&p, out->opener_policy > OWL_OPENER_POLICIES, OWL_BAD_VALUE);\n', ''),
    ('the-fourth-policy-refused', OWL,
     'fail(&p, out->opener_policy > OWL_OPENER_POLICIES, OWL_BAD_VALUE);',
     'fail(&p, out->opener_policy >= OWL_OPENER_POLICIES, OWL_BAD_VALUE);'),
    ('navigate-with-no-initiator-taken', OWL,
     'out->initiator = take_string(&p, 1, OWL_ORIGIN_MAX);', 'out->initiator = take_string(&p, 0, OWL_ORIGIN_MAX);'),
    ('a-message-with-no-target-taken', OWL,
     'out->target = take_string(&p, 1, OWL_ORIGIN_MAX);', 'out->target = take_string(&p, 0, OWL_ORIGIN_MAX);'),
    ('a-long-pack-read-as-short', OWL, '    fail(&p, pack > OWL_PACK_MAX, OWL_FIELD_LONG);\n', ''),
    ('an-empty-pack-taken', OWL, '        fail(&p, pack == 0, OWL_EMPTY);\n', ''),
    ('sever-why-three-taken', OWL,
     'fail(&p, *why >= OWL_SEVER_WHYS, OWL_BAD_VALUE);', 'fail(&p, *why > OWL_SEVER_WHYS, OWL_BAD_VALUE);'),
    ('jar-undefined-bit-taken', OWL, '    fail(&p, (out->bits & ~OWL_JAR_BITS) != 0, OWL_BAD_BITS);\n', ''),
    ('jar-changes-lose-their-last-byte', OWL,
     'out->changes = (owl_span_t){p.at, (uint32_t)(p.end - p.at)};',
     'out->changes = (owl_span_t){p.at, (uint32_t)(p.end - p.at) - (p.end != p.at)};'),
    ('jar-changes-include-the-bits', OWL,
     'out->changes = (owl_span_t){p.at, (uint32_t)(p.end - p.at)};',
     'out->changes = (owl_span_t){p.at - 1, (uint32_t)(p.end - p.at) + 1};'),
    ('a-rule-past-the-names-read', OWL,
     'if ((unsigned)rule >= sizeof(kRuleNames) / sizeof(kRuleNames[0])) return "owl unknown rule";',
     'if ((unsigned)rule > sizeof(kRuleNames) / sizeof(kRuleNames[0]) + 100) return "owl unknown rule";'),

    # A port's records (WINDOW_OPEN.md § WO.6): their bounds, the writer's
    # refusals and layout, the reader's fields.
    ('port-bound-one-short', OWL,
     'case OWL_PORT: return OWL_PORT_MAX;', 'case OWL_PORT: return OWL_PORT_MAX - 1;'),
    ('port-close-bound-one-long', OWL,
     'case OWL_PORT_CLOSE: return OWL_PORT_CLOSE_MAX;', 'case OWL_PORT_CLOSE: return OWL_PORT_CLOSE_MAX + 1;'),
    ('port-head-writes-lane-zero', OWL,
     'if (lane == 0 || pack_length == 0 || pack_length > OWL_PACK_MAX) return 0;',
     'if (pack_length == 0 || pack_length > OWL_PACK_MAX) return 0;'),
    ('port-head-writes-no-pack', OWL,
     'if (lane == 0 || pack_length == 0 || pack_length > OWL_PACK_MAX) return 0;',
     'if (lane == 0 || pack_length > OWL_PACK_MAX) return 0;'),
    ('port-head-writes-past-the-bound', OWL,
     'if (lane == 0 || pack_length == 0 || pack_length > OWL_PACK_MAX) return 0;',
     'if (lane == 0 || pack_length == 0 || pack_length > OWL_PACK_MAX + 1) return 0;'),
    ('port-head-lane-dropped', OWL,
     '    put_header(&w, OWL_PORT, 4u + pack_length);\n    put_u32(&w, lane);\n',
     '    put_header(&w, OWL_PORT, 4u + pack_length);\n    put_u32(&w, lane & 0xffff);\n'),
    ('port-close-writes-lane-zero', OWL,
     '    if (lane == 0) return 0;\n    Writer w = {buffer, buffer + capacity, false};\n    put_header(&w, OWL_PORT_CLOSE, 4u);',
     '    Writer w = {buffer, buffer + capacity, false};\n    put_header(&w, OWL_PORT_CLOSE, 4u);'),
    ('port-lane-zero-taken', OWL,
     '    out->lane = take_u32(&p);\n    fail(&p, out->lane == 0, OWL_BAD_VALUE);\n',
     '    out->lane = take_u32(&p);\n'),
    ('port-no-pack-taken', OWL,
     '        fail(&p, p.at == p.end, OWL_EMPTY);\n', ''),
    ('port-pack-loses-its-last-byte', OWL,
     'if (p.rule == OWL_OK) out->pack = (owl_span_t){p.at, (uint32_t)(p.end - p.at)};',
     'if (p.rule == OWL_OK) out->pack = (owl_span_t){p.at, (uint32_t)(p.end - p.at) - 1};'),
    ('port-close-lane-zero-taken', OWL,
     '    *lane = take_u32(&p);\n    fail(&p, *lane == 0, OWL_BAD_VALUE);\n', '    *lane = take_u32(&p);\n'),
    ('port-close-trailing-taken', OWL,
     '    fail(&p, *lane == 0, OWL_BAD_VALUE);\n    return finished(&p);',
     '    fail(&p, *lane == 0, OWL_BAD_VALUE);\n    p.at = p.end;\n    return finished(&p);'),
]


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--logs', type=pathlib.Path, default=pathlib.Path('/tmp/owl-mutants'))
    parser.add_argument('--only', help='run the mutants whose name contains this')
    args = parser.parse_args()
    root = pathlib.Path(__file__).resolve().parent.parent
    args.logs.mkdir(parents=True, exist_ok=True)

    caught, missed, unbuilt = [], [], []
    for name, relative, old, new in mutants:
        if args.only and args.only not in name:
            continue
        path = root / relative
        original = path.read_bytes()
        text = original.decode()
        if text.count(old) != 1:
            print(f'{name}: the text to break is not found once in {relative}', file=sys.stderr)
            unbuilt.append(name)
            continue
        log = args.logs / f'{name}.log'
        try:
            path.write_text(text.replace(old, new))
            with log.open('w') as out:
                try:
                    result = subprocess.run(['bash', '-c', CASES], cwd=root, stdout=out, stderr=out, timeout=120)
                    code = result.returncode
                except subprocess.TimeoutExpired:
                    code = 'timeout'
        finally:
            path.write_bytes(original)
            if path.read_bytes() != original:
                print(f'{name}: {relative} WAS NOT RESTORED', file=sys.stderr)
                sys.exit(2)
        body = log.read_text(errors='replace')
        # A compiler's error, not a sanitizer's "runtime error:", which is a catch.
        built = re.search(r'\.(c|h):\d+:\d+: error:', body) is None and 'undefined reference' not in body
        if not built:
            unbuilt.append(name)
            verdict = 'did not build'
        elif code != 0:
            caught.append(name)
            verdict = 'caught'
        else:
            missed.append(name)
            verdict = 'MISSED'
        print(f'{name}: {verdict}', flush=True)

    print(f'\nowl mutants: {len(caught)} caught, {len(missed)} missed, {len(unbuilt)} did not build')
    if missed:
        print('missed: ' + ', '.join(missed))
    if unbuilt:
        print('did not build: ' + ', '.join(unbuilt))
    sys.exit(1 if missed or unbuilt else 0)


if __name__ == '__main__':
    main()
