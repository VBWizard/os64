#!/usr/bin/env python3
"""One deliberate break at a time to the packed clone (userland/libdom/
clone_pack.c, and the Blob type rule it shares with blob.c), against
tools/test_dom_host.sh --clone-pack: a mutant is CAUGHT when the suite
fails, MISSED when it passes, which means a test is missing and gets
written. A build failure is neither.

What is broken: each rule the unpacker holds untrusted bytes to (the length
bound, the header, a field cut short, a number's spelling, the counts'
bounds, each kind's tags and flags, text that is not the engine's own, a
Blob's type, a key's spelling and an array's `length` key, a reference
forward, a view its buffer cannot hold, the ends of the views past their
buffers' bytes summed, a view's child, an ImageData's array as its
constructor holds one (its kind, its length and a fixed buffer, written
inside it or named), the value's shape), the order objects are numbered
in, and on the packing side each bound the sender refuses at, a
value's one spelling, and the first size that makes a common message one
allocation. The BigInts' digits bound is broken on each side. A port's
transfer slot: its lane written whole, read only by a pack with a link,
held to the sender's bit, never 0 and never one already live, the lanes
an unpack opened ended when it fails, and the scan without a runtime
giving each lane in order, refusing a lane against the rule, and stepping
over a buffer's slot as unpack does.

The shape is test_dom_frames_door_mutants.py's: each mutant is applied to
the tree's copy of its file, the suite is run, and the file is put back
from the bytes read before the change, checked byte for byte, whatever
happens. Run it through tools/mutants_parallel.py, never beside another
harness that edits the same tree; the per-mutant logs are in --logs.
"""
import argparse
import os
import pathlib
import re
import subprocess
import sys

CASES = 'bash tools/test_dom_host.sh --clone-pack'
PACK = 'userland/libdom/clone_pack.c'
BLOB = 'userland/libdom/blob.c'

mutants = [
    # The unpacker's rules.
    ('a-pack-past-the-length-bound', PACK,
     '    if (length > D_CLONE_PACK_MAX) {\n',
     '    if (length > D_CLONE_PACK_MAX + 1u) {\n'),
    ('another-magic', PACK,
     '    if (os64_memcmp(magic, PACK_MAGIC, 4) != 0) {\n',
     '    if (os64_memcmp(magic, PACK_MAGIC, 3) != 0) {\n'),
    ('a-field-past-the-end', PACK,
     '    if (length > (size_t)(u->end - u->at)) return refuse(u, D_UNPACK_SHORT, u->at);\n',
     '    if (length > (size_t)(u->end - u->at) + 1) return refuse(u, D_UNPACK_SHORT, u->at);\n'),
    ('a-number-spelled-long', PACK,
     '            if (byte == 0 && i > 0) return refuse(u, D_UNPACK_VARINT, field);\n',
     '            if (byte == 0 && i > 1) return refuse(u, D_UNPACK_VARINT, field);\n'),
    ('a-number-past-32-bits', PACK,
     '        if (i == 4 && byte > 0x0F) return refuse(u, D_UNPACK_VARINT, field);\n',
     '        if (i == 4 && byte > 0x1F) return refuse(u, D_UNPACK_VARINT, field);\n'),
    ('transfer-slots-past-the-sequence-bound', PACK,
     '    if (transfers > D_SEQUENCE_MAX || transfers > (size_t)(u.end - u.at)) {\n',
     '    if (transfers > D_SEQUENCE_MAX + 1 || transfers > (size_t)(u.end - u.at)) {\n'),
    ('items-past-the-item-bound', PACK,
     '    if (count > D_CLONE_PACK_ITEMS) {\n        refuse(&u, D_UNPACK_BOUND, at);\n',
     '    if (count > D_CLONE_PACK_ITEMS + 1) {\n        refuse(&u, D_UNPACK_BOUND, at);\n'),
    ('items-past-the-bytes', PACK,
     '    if (count == 0 || count > (size_t)(u.end - u.at)) {\n',
     '    if (count == 0) {\n'),
    ('no-items', PACK,
     '    if (count == 0 || count > (size_t)(u.end - u.at)) {\n',
     '    if (count > (size_t)(u.end - u.at)) {\n'),
    ('children-past-the-items', PACK,
     '        if (children > (uint64_t)(count - i - 1)) return refuse(u, D_UNPACK_BOUND, kind_at);\n',
     '        (void)kind_at;\n'),
    ('a-map-of-single-children', PACK,
     '        *children = kind == W_MAP ? 2 * (uint64_t)a : a;\n',
     '        *children = a;\n'),
    ('an-array-without-keys', PACK,
     '(parent->kind == K_OBJECT || parent->kind == K_ARRAY) &&\n',
     'parent->kind == K_OBJECT &&\n'),
    ('an-index-key-of-uint32-max', PACK,
     '        if (index == UINT32_MAX) return refuse(u, D_UNPACK_KEY, field);\n',
     ''),
    ('an-index-key-as-text', PACK,
     '        if (spells_index(text, length) || (array &&',
     '        if ((spells_index(text, length) && length > D_CLONE_PACK_MAX) || (array &&'),
    ('an-arrays-length-key', PACK,
     '(array && length == 6 && os64_memcmp(text, "length", 6) == 0)',
     '(!array && length == 6 && os64_memcmp(text, "length", 6) == 0)'),
    ('a-leading-zero-spells-an-index', PACK,
     " || (text[0] == '0' && length > 1))\n",
     ')\n'),
    ('a-key-of-another-form', PACK,
     '    } else if (form == KEY_TEXT) {\n',
     '    } else if (form != KEY_INDEX) {\n'),
    ('a-reference-forward', PACK,
     '        if (a >= u->objects) return refuse(u, D_UNPACK_REFERENCE, at);\n',
     '        if (a > u->objects) return refuse(u, D_UNPACK_REFERENCE, at);\n'),
    ('a-double-an-int32-holds', PACK,
     '        return JS_VALUE_GET_TAG(*value) == JS_TAG_INT ? refuse(u, D_UNPACK_TAG, field) : 0;\n',
     '        return 0;\n'),
    ('a-bigint-int64-holds-as-text', PACK,
     '    int64_t fits;\n    if (decimal_int64(text, length, &fits)) return refuse(u, D_UNPACK_TEXT, field);\n',
     ''),
    ('a-bigint-with-a-leading-zero', PACK,
     "    if (digits == 0 || digits > PACK_BIG_TEXT || text[negative] == '0') return refuse(u, D_UNPACK_TEXT, field);\n",
     '    if (digits == 0 || digits > PACK_BIG_TEXT) return refuse(u, D_UNPACK_TEXT, field);\n'),
    ('a-bigint-past-the-parse-unpacked', PACK,
     "    if (digits == 0 || digits > PACK_BIG_TEXT || text[negative] == '0') return refuse(u, D_UNPACK_TEXT, field);\n",
     "    if (digits == 0 || text[negative] == '0') return refuse(u, D_UNPACK_TEXT, field);\n"),
    ('bigint-digits-past-the-bound-unpacked', PACK,
     '    if ((u->digits += digits) > D_CLONE_PACK_BIG_DIGITS) return refuse(u, D_UNPACK_BOUND, field);\n',
     '    if ((u->digits += digits) > D_CLONE_PACK_BIG_DIGITS + 1) return refuse(u, D_UNPACK_BOUND, field);\n'),
    ('an-overlong-sequence', PACK,
     '        if (code < least || code > 0x10FFFF) return false;\n',
     '        if (least == 0 || code > 0x10FFFF) return false;\n'),
    ('a-code-point-past-the-last', PACK,
     '        if (code < least || code > 0x10FFFF) return false;\n',
     '        if (code < least) return false;\n'),
    ('a-pair-as-two-surrogates', PACK,
     '        if (high && code >= 0xDC00 && code <= 0xDFFF) return false;\n',
     '        (void)high;\n'),
    ('a-ctext-holding-a-nul', PACK,
     '    if (os64_memchr(text, 0, length) != NULL) return refuse(u, D_UNPACK_TEXT, field);\n',
     '    (void)field;\n'),
    ('a-blob-type-unchecked', PACK,
     '        if (!d_blob_type_holdable(data->type, os64_strlen(data->type))) return refuse(u, D_UNPACK_TEXT, type_at);\n',
     '        (void)type_at;\n'),
    ('a-blob-type-of-any-byte', BLOB,
     '        if (!way_mime_quoted_byte((unsigned char)type[i])) return false;\n',
     '        if (type[i] == 0) return false;\n'),
    ('a-wrapper-of-undefined', PACK,
     '        if (kind == W_WRAPPER ? sub < W_FALSE || sub > W_STRING : sub != W_INT32 && sub != W_FLOAT64)\n',
     '        if (kind == W_WRAPPER ? sub > W_STRING : sub != W_INT32 && sub != W_FLOAT64)\n'),
    ('a-date-of-a-string', PACK,
     '        if (kind == W_WRAPPER ? sub < W_FALSE || sub > W_STRING : sub != W_INT32 && sub != W_FLOAT64)\n',
     '        if (kind == W_WRAPPER ? sub < W_FALSE || sub > W_STRING : sub != W_INT32 && sub != W_FLOAT64 &&\n'
     '                                                                  sub != W_STRING)\n'),
    ('a-buffer-of-unknown-flags', PACK,
     '    if (flags & ~BUFFER_RESIZABLE) return refuse(u, D_UNPACK_TAG, field);\n',
     '    (void)field;\n'),
    ('a-buffer-max-below-its-length', PACK,
     '        if (max < length || max > INT32_MAX) return refuse(u, D_UNPACK_BOUND, at);\n',
     '        if (max > INT32_MAX) return refuse(u, D_UNPACK_BOUND, at);\n'),
    ('a-buffer-max-past-the-engine', PACK,
     '        if (max < length || max > INT32_MAX) return refuse(u, D_UNPACK_BOUND, at);\n',
     '        if (max < length) return refuse(u, D_UNPACK_BOUND, at);\n'),
    ('a-view-of-kind-13', PACK,
     '        if (sub > D_VIEW_DATA_VIEW) return refuse(u, D_UNPACK_TAG, at);\n',
     '        if (sub > D_VIEW_DATA_VIEW + 1) return refuse(u, D_UNPACK_TAG, at);\n'),
    ('a-view-past-int32-max', PACK,
     '        if (a + span > INT32_MAX || a % per != 0)\n',
     '        if (a + span > (uint64_t)INT32_MAX + 1 || a % per != 0)\n'),
    ('a-view-off-its-element', PACK,
     '        if (a + span > INT32_MAX || a % per != 0)\n',
     '        if (a + span > INT32_MAX)\n'),
    ('a-view-over-a-blob', PACK,
     '    return item->kind == K_BUFFER ? item->data : item->kind == K_REFERENCE ?',
     '    return item->kind != K_REFERENCE ? item->data : item->kind == K_REFERENCE ?'),
    ('a-view-past-a-fixed-buffer', PACK,
     '        if (buffer->max < 0 ? parent->end > buffer->length : parent->end > (uint64_t)buffer->max)\n',
     '        if (buffer->max < 0 ? false : parent->end > (uint64_t)buffer->max)\n'),
    ('a-view-past-a-resizable-max', PACK,
     '        if (buffer->max < 0 ? parent->end > buffer->length : parent->end > (uint64_t)buffer->max)\n',
     '        if (buffer->max < 0 ? parent->end > buffer->length : false)\n'),
    ('grown-views-ending-past-the-bound', PACK,
     '        if (parent->end > buffer->length && (u->grown += parent->end) > D_CLONE_PACK_MAX)\n',
     '        if (parent->end > buffer->length && (u->grown += parent->end) > D_CLONE_PACK_MAX + 1)\n'),
    ('grown-views-each-alone', PACK,
     '        if (parent->end > buffer->length && (u->grown += parent->end) > D_CLONE_PACK_MAX)\n',
     '        if (parent->end > buffer->length && parent->end > D_CLONE_PACK_MAX)\n'),
    ('a-view-within-its-bytes-counted-as-grown', PACK,
     '        if (parent->end > buffer->length && (u->grown += parent->end) > D_CLONE_PACK_MAX)\n',
     '        if ((u->grown += parent->end) > D_CLONE_PACK_MAX)\n'),
    ('an-image-data-over-any-view', PACK,
     '        if (child->kind == K_VIEW) return image_array(image, child) ? 0 : refuse(u, D_UNPACK_CHILD, at);\n',
     '        if (child->kind == K_VIEW) return 0;\n'),
    ('an-image-data-over-a-float16-array', PACK,
     '    return array->kind == K_VIEW && array->sub == JS_TYPED_ARRAY_UINT8C && array->size % 4 == 0 &&\n',
     '    return array->kind == K_VIEW &&\n'
     '           (array->sub == JS_TYPED_ARRAY_UINT8C || array->sub == JS_TYPED_ARRAY_FLOAT16) &&\n'
     '           array->size % 4 == 0 &&\n'),
    ('an-image-data-over-a-part-pixel', PACK,
     ' && array->size % 4 == 0 &&\n',
     ' &&\n'),
    ('an-image-data-over-too-few-elements', PACK,
     '           image->count * image->size == array->size / 4;\n',
     '           image->count * image->size >= array->size / 4;\n'),
    ('an-image-data-over-too-many-elements', PACK,
     '           image->count * image->size == array->size / 4;\n',
     '           image->count * image->size <= array->size / 4;\n'),
    ('an-image-datas-pixels-in-32-bits', PACK,
     '           image->count * image->size == array->size / 4;\n',
     '           (uint32_t)(image->count * image->size) == array->size / 4;\n'),
    ('an-image-data-over-a-resizable-buffer', PACK,
     '        if (buffer == NULL || (imaged && buffer->max >= 0)) return refuse(u, D_UNPACK_CHILD, at);\n',
     '        if (buffer == NULL || (imaged && buffer->max < -1)) return refuse(u, D_UNPACK_CHILD, at);\n'),
    ('an-image-data-over-a-named-array-unchecked', PACK,
     '        return image_array(image, array) && buffer != NULL',
     '        return array->kind == K_VIEW && buffer != NULL'),
    ('an-image-data-over-a-named-array-on-a-resizable-buffer', PACK,
     ' && buffer != NULL && buffer->max < 0 ? 0 : refuse(u, D_UNPACK_CHILD, at);\n',
     ' && buffer != NULL ? 0 : refuse(u, D_UNPACK_CHILD, at);\n'),
    ('an-image-data-of-height-0', PACK,
     '        if (a == 0 || b == 0) return refuse(u, D_UNPACK_BOUND, at);\n',
     '        if (a == 0) return refuse(u, D_UNPACK_BOUND, at);\n'),
    ('an-error-of-name-7', PACK,
     '        if (sub >= D_CLONE_ERROR_NAMES || (flags & ~(ERROR_MESSAGE | ERROR_STACK | ERROR_CAUSE)))\n',
     '        if (sub > D_CLONE_ERROR_NAMES || (flags & ~(ERROR_MESSAGE | ERROR_STACK | ERROR_CAUSE)))\n'),
    ('an-error-of-unknown-flags', PACK,
     '        if (sub >= D_CLONE_ERROR_NAMES || (flags & ~(ERROR_MESSAGE | ERROR_STACK | ERROR_CAUSE)))\n',
     '        if (sub >= D_CLONE_ERROR_NAMES || (flags & ~(ERROR_MESSAGE | ERROR_STACK | ERROR_CAUSE | 8)))\n'),
    ('a-blob-of-unknown-flags', PACK,
     '        if (flags & ~BLOB_FILE) return refuse(u, D_UNPACK_TAG, at);\n',
     ''),
    ('an-item-after-the-value', PACK,
     '        if (i > 0 && u->open_count == 0) return refuse(u, D_UNPACK_SHAPE, at);\n',
     ''),
    ('a-value-left-incomplete', PACK,
     '    return u->open_count == 0 && u->at == u->end ? 0 : refuse(u, D_UNPACK_SHAPE, u->at);\n',
     '    return u->at == u->end ? 0 : refuse(u, D_UNPACK_SHAPE, u->at);\n'),
    ('bytes-after-the-value', PACK,
     '    return u->open_count == 0 && u->at == u->end ? 0 : refuse(u, D_UNPACK_SHAPE, u->at);\n',
     '    return u->open_count == 0 ? 0 : refuse(u, D_UNPACK_SHAPE, u->at);\n'),
    ('a-view-left-unnumbered', PACK,
     '        if (top->kind == K_VIEW || top->kind == K_IMAGE_DATA) number(u, top->header);\n',
     '        if (top->kind == K_IMAGE_DATA) number(u, top->header);\n'),
    # The packer's bounds and spellings.
    ('a-pack-sent-past-the-length-bound', PACK,
     '    if (more > D_CLONE_PACK_MAX - p->length) return pack_refuse(p, "The message is too large to send");\n'
     '    size_t cap = p->cap * 2;\n'
     '    if (cap < p->length + more) cap = p->length + more;\n'
     '    if (cap > D_CLONE_PACK_MAX) cap = D_CLONE_PACK_MAX;\n',
     '    if (more > D_CLONE_PACK_MAX + 1 - p->length) return pack_refuse(p, "The message is too large to send");\n'
     '    size_t cap = p->cap * 2;\n'
     '    if (cap < p->length + more) cap = p->length + more;\n'
     '    if (cap > D_CLONE_PACK_MAX + 1) cap = D_CLONE_PACK_MAX + 1;\n'),
    ('items-sent-past-the-item-bound', PACK,
     '    if (clone->count > D_CLONE_PACK_ITEMS) {\n',
     '    if (clone->count > D_CLONE_PACK_ITEMS + 1) {\n'),
    ('a-bigint-past-the-parse-sent', PACK,
     '    else if (digits > PACK_BIG_TEXT) result = pack_refuse(p, "A BigInt is too long to send");\n',
     '    else if (digits > PACK_BIG_TEXT + 1) result = pack_refuse(p, "A BigInt is too long to send");\n'),
    ('bigint-digits-past-the-bound-sent', PACK,
     '    else if ((p->digits += digits) > D_CLONE_PACK_BIG_DIGITS)\n',
     '    else if ((p->digits += digits) > D_CLONE_PACK_BIG_DIGITS + 1)\n'),
    ('a-port-sent-with-no-lane', PACK,
     '    if (clone->ports != 0 && lanes == NULL) {\n',
     '    if (0 && clone->ports != 0 && lanes == NULL) {\n'),
    # A port's slot (WINDOW_OPEN.md § WO.6): its lane written, read under
    # the lane's rules, and scanned without a runtime as unpack reads it.
    ('a-port-slot-loses-its-lane', PACK,
     'return pack_byte(p, SLOT_PORT) < 0 ? -1 : pack_le(p, lane, 4);',
     'return pack_byte(p, SLOT_PORT) < 0 ? -1 : pack_le(p, lane & ~1u, 4);'),
    ('a-lane-of-either-side-taken', PACK,
     '    return lane != 0 && (lane & 1u) == introducer;\n', '    return lane != 0 && introducer < 2;\n'),
    ('lane-zero-taken', PACK,
     '    return lane != 0 && (lane & 1u) == introducer;\n', '    return (lane & 1u) == introducer;\n'),
    ('a-port-slot-read-with-no-link', PACK,
     '    if (u->source == NULL || !lane_given((uint32_t)lane, u->source->introducer))\n',
     '    if (u->source != NULL && !lane_given((uint32_t)lane, u->source->introducer))\n'),
    ('a-lane-already-live-taken', PACK,
     '    if (arrived > 0) return refuse(u, D_UNPACK_LANE, field);\n', ''),
    ('a-port-id-reads-a-buffer', PACK,
     'return JS_IsUndefined(u->out->transfers[id].port) ? &u->out->transfers[id] : NULL;',
     'return &u->out->transfers[id];'),
    ('an-unpack-that-fails-leaves-its-lanes', PACK,
     '        if (u.opened != 0) {\n', '        if (0 && u.opened != 0) {\n'),
    ('the-scan-gives-no-lane', PACK,
     '            each(opaque, (uint32_t)lane);\n            continue;\n',
     '            (void)each, (void)opaque;\n            continue;\n'),
    ('the-scan-takes-any-lane', PACK,
     'if (!lane_given((uint32_t)lane, introducer)) return OS64_DOM_PACK_LANES_RULE;',
     'if (lane == 0 && introducer < 2) return OS64_DOM_PACK_LANES_RULE;'),
    ('the-scan-misreads-a-resizable-buffer', PACK,
     '((flags & BUFFER_RESIZABLE) && take_v32(&u, &max) < 0) || take(&u, span, &skipped) < 0)',
     '((flags & BUFFER_RESIZABLE) && 0 && take_v32(&u, &max) < 0) || take(&u, span, &skipped) < 0)'),
    ('an-int32-sent-as-a-double', PACK,
     '        if (JS_VALUE_GET_TAG(normal) == JS_TAG_INT) return pack_int32(p, JS_VALUE_GET_INT(normal));\n',
     '        (void)normal;\n'),
    ('an-index-key-sent-as-text', PACK,
     '    if (JS_AtomGetArrayIndex(p->ctx, key, &index)) return',
     '    if (0 && JS_AtomGetArrayIndex(p->ctx, key, &index)) return'),
    ('a-first-size-of-the-header-alone', PACK,
     '    uint64_t first = 64 + 16 * (uint64_t)clone->count;\n',
     '    uint64_t first = 64;\n'),
]


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--logs', type=pathlib.Path, default=pathlib.Path('/tmp/clone-pack-mutants'))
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
                    result = subprocess.run(['bash', '-c', CASES], cwd=root, stdout=out, stderr=out,
                                            env=dict(os.environ), timeout=2400)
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
        built = re.search(r'\.(c|h|inc):\d+:\d+: error:', body) is None and 'undefined reference' not in body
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

    print(f'\nclone pack mutants: {len(caught)} caught, {len(missed)} missed, {len(unbuilt)} did not build')
    if missed:
        print('missed: ' + ', '.join(missed))
    if unbuilt:
        print('did not build: ' + ', '.join(unbuilt))
    sys.exit(1 if missed or unbuilt else 0)


if __name__ == '__main__':
    main()
