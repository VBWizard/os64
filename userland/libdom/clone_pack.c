#include "clone.h"
#include "subtle_core.h"

/* THE PACKED CLONE (WINDOW_OPEN.md § 7, WORKERS.md § The packed clone): a
 * record d_clone_write made, as bytes that hold no engine pointer, and those
 * bytes as a record d_clone_read takes, in another runtime. The writer and
 * the reader are clone.c's; a pack is only the record spelled out.
 *
 * THE BYTES COME OFF A PIPE, so the unpacker is a parser of bytes it does
 * not trust: every length is checked against the bytes left, every count
 * against a bound, a reference names only an object already made, and every
 * fact clone.c's reader assumes of a record it was handed is a rule here:
 * the numbers it indexes with, the keys it defines, the kinds it switches
 * on, the children a view and an ImageData are made over. So is each fact
 * a page's own makers guarantee of an object the reader makes without
 * them, where something later relies on it (an ImageData's array, a Blob's
 * type, an ImageBitmap's colours, premultiplied to every painter). A
 * refusal names its rule and the byte it broke at, and frees
 * everything it built.
 *
 * THREE PROPERTIES HOLD THE FORM TOGETHER.
 * - Object numbers are not on the wire. Both ends number objects by the
 *   writer's own rule (the transfer slots first, then each object at its
 *   item, a view and an ImageData once their child is in), so a forged pack
 *   cannot give two objects one number or skip one; the only number on the
 *   wire is a reference's, which must name one already given.
 * - A key's presence is not on the wire either: an item carries one
 *   exactly when its parent is an object or an array.
 * - Every value has one spelling. Pack writes a float64 holding an int32 as
 *   the int32, a BigInt int64 holds in 8 bytes, an array index key as its
 *   number, a pixel's colour no greater than its alpha; unpack refuses
 *   every other spelling. So for each pack it takes, packing the record
 *   again gives the same bytes, which is what the test corpus checks
 *   every accepted mutant against. A record whose picture found no room
 *   for its pixels is not packed again.
 *
 * THE FORM. Little-endian scalars; a v32 is an unsigned LEB128 of at most 5
 * bytes, minimal, at most 2^32-1; a text is a v32 length and the engine's
 * own UTF-8 (JS_ToCStringLen: a surrogate pair as 4 bytes, a lone surrogate
 * as its 3), a ctext a v32 length and bytes with no NUL.
 *   "OCP1", v32 transfer slots, v32 items, the slots, the items.
 *   A slot and a buffer: flags (1 resizable), v32 length, [v32 max], bytes.
 *   A slot may instead be a port: flags 2 and its lane, 4 bytes, never 0,
 *   whose low bit is the sending side's (lanes.inc, A PORT CROSSES A
 *   LINK). Only a pack that crosses a link carries one: the lane is the
 *   link's, and both pack and unpack refuse a port without one. Or a
 *   picture: flags 4, and an ImageBitmap's form below.
 *   An item: [key: 0 v32 index | 1 text], kind, payload, then its children.
 *   Kinds 0x00-0x08 undefined, null, false, true, int32, float64, BigInt in
 *   8 bytes, BigInt as decimal ctext, string text; 0x10 reference (v32 id),
 *   0x11 object (v32 count), 0x12 array (v32 length, v32 count), 0x13
 *   wrapper and 0x14 date (an inner primitive kind and its payload), 0x15
 *   RegExp (flags, source text), 0x16 buffer, 0x17 view (kind, v32 offset,
 *   v32 length; one child: a buffer), 0x18 map (v32 entries; twice that many
 *   children), 0x19 set, 0x1A error (name, flags 1 message 2 stack 4 cause,
 *   the texts; the cause its child), 0x1B blob (flags 1 File, ctext type
 *   of bytes a Blob's type holds (d_blob_type_holdable),
 *   [ctext name, 8-byte lastModified], v32 length, bytes), 0x1C
 *   DOMException (ctext name, ctext message), 0x1D ImageData (v32 width,
 *   v32 height; one child: a Uint8ClampedArray of 4 x width x height
 *   elements over a fixed buffer), 0x1E CryptoKey (algorithm, by its place
 *   in kCryptoAlgorithms; flags: the type in the low two bits, 1 secret 2
 *   public 3 private, 4 extractable; v32 usages, a bit each in KeyUsage's
 *   order; HMAC's hash or an elliptic curve key's curve, by its place in
 *   its table; a secret key's v32 length in bits; the material, whose
 *   length what came before gives), 0x1F ImageBitmap (v32 width, v32
 *   height, neither 0, and 4 bytes a pixel: blue, green, red, alpha, the
 *   colours premultiplied).
 *
 * WHAT A RECEIVER PAYS IS BOUNDED BY THE PACK: at most D_CLONE_PACK_ITEMS
 * items (the record costs it ~150 bytes an item where the wire costs 1 to
 * 4), a CryptoKey counted as D_CLONE_PACK_KEY_ITEMS of them (it costs up to
 * a kilobyte, its record, its algorithm object and its usages, for as few
 * as 5 bytes of wire), D_CLONE_PACK_BIG_DIGITS digits of long BigInts
 * (decimal conversion is quadratic), and the views that reach past a
 * resizable buffer's bytes at most D_CLONE_PACK_MAX bytes of ends between
 * them (clone.c's view_make grows the buffer to each one's end and back).
 * Pack refuses all but the last at the sender, as a DataCloneError, so a
 * legitimate value never meets them as a refusal at the other end. It
 * cannot see the last: a value whose views a getter left past their
 * buffer's bytes, ending past the bound together, is refused at the other
 * end (DEBTS.md).
 *
 * A PICTURE costs its receiver the bytes it came in, held outside the
 * engine and charged to the page's body bound as any bitmap's are
 * (kept.c). One that bound has no room for is a record with a picture of no
 * pixels, whose read throws: the receiver's messageerror, where the fault
 * is not the pack's. One past the pack's bound is refused at the sender
 * (DEBTS.md).
 *
 * MEMORY. A pack is one buffer of libos64's heap, charged to no engine
 * (any thread may free it, with d_clone_pack_free), its first size taken
 * from the record so the common message is one allocation. Pack makes no
 * engine allocation but a temporary for each string the engine does not
 * hold as one piece of ASCII (one with other characters, or a rope) and
 * for each long BigInt's text (DEBTS.md). An unpacked
 * record is the receiving engine's, as clone.c's reader and d_clone_free
 * require. */

#define PACK_MAGIC "OCP1"
/* One BigInt's decimal digits: the engine's parse ceiling, which sizes its
 * result as n * 27 / 8 bits within its 16,384 limbs. */
#define PACK_BIG_TEXT 310688

enum {
    W_UNDEFINED, W_NULL, W_FALSE, W_TRUE, W_INT32, W_FLOAT64, W_BIGINT64, W_BIGINT_TEXT, W_STRING,
    W_REFERENCE = 0x10, W_OBJECT, W_ARRAY, W_WRAPPER, W_DATE, W_REGEXP, W_BUFFER, W_VIEW, W_MAP, W_SET, W_ERROR,
    W_BLOB, W_EXCEPTION, W_IMAGE_DATA, W_CRYPTO_KEY, W_IMAGE_BITMAP,
};
enum { KEY_INDEX, KEY_TEXT };
#define BUFFER_RESIZABLE 1
#define SLOT_PORT 2
#define SLOT_PICTURE 4
#define ERROR_MESSAGE 1
#define ERROR_STACK 2
#define ERROR_CAUSE 4
#define BLOB_FILE 1
#define CRYPTO_TYPE 3
#define CRYPTO_EXTRACTABLE 4

/* A CryptoKey's algorithm, hash and curve on the wire: each its place here,
 * so that the form does not move when subtle_core.h's enumerations do. */
static const uint8_t kCryptoAlgorithms[] = {
    SUBTLE_ALG_AES_CTR, SUBTLE_ALG_AES_CBC, SUBTLE_ALG_AES_GCM, SUBTLE_ALG_AES_KW, SUBTLE_ALG_HMAC,
    SUBTLE_ALG_HKDF, SUBTLE_ALG_PBKDF2, SUBTLE_ALG_ECDSA, SUBTLE_ALG_ECDH,
};
static const uint8_t kCryptoHashes[] = {SUBTLE_ALG_SHA_1, SUBTLE_ALG_SHA_256, SUBTLE_ALG_SHA_384, SUBTLE_ALG_SHA_512};
static const uint8_t kCryptoCurves[] = {SUBTLE_CURVE_P256, SUBTLE_CURVE_P384, SUBTLE_CURVE_P521};

/* An algorithm whose keys are on a curve. */
static bool crypto_on_curve(uint8_t alg)
{
    return alg == SUBTLE_ALG_ECDSA || alg == SUBTLE_ALG_ECDH;
}

/* Canonical decimal text `text` (an optional '-' and digits) as an int64,
 * when one holds it. */
static bool decimal_int64(const uint8_t *text, size_t length, int64_t *value)
{
    bool negative = length != 0 && text[0] == '-';
    size_t digits = length - negative;
    if (digits == 0 || digits > 19) return false;
    uint64_t magnitude = 0;
    for (size_t i = negative; i < length; i++) magnitude = magnitude * 10 + (uint64_t)(text[i] - '0');
    if (magnitude > (negative ? (uint64_t)1 << 63 : (uint64_t)INT64_MAX)) return false;
    *value = !negative ? (int64_t)magnitude : magnitude == (uint64_t)1 << 63 ? INT64_MIN : -(int64_t)magnitude;
    return true;
}

/* ── Packing ──────────────────────────────────────────────────────────── */

typedef struct {
    JSContext *ctx;
    uint8_t *bytes;
    size_t length, cap;
    uint64_t digits;           /* the long BigInts' digits so far */
    uint64_t weight;           /* the items, the keys so far at their weight */
} DPacker;

static int pack_refuse(DPacker *p, const char *message)
{
    d_error(p->ctx, "DataCloneError", message);
    return -1;
}

/* Room for `more` bytes: the buffer grown, doubling, never past the bound.
 * -1 with an exception pending. */
static int room(DPacker *p, size_t more)
{
    if (more <= p->cap - p->length) return 0;
    if (more > D_CLONE_PACK_MAX - p->length) return pack_refuse(p, "The message is too large to send");
    size_t cap = p->cap * 2;
    if (cap < p->length + more) cap = p->length + more;
    if (cap > D_CLONE_PACK_MAX) cap = D_CLONE_PACK_MAX;
    uint8_t *grown = os64_realloc(p->bytes, cap);
    if (grown == NULL) {
        d_error(p->ctx, "QuotaExceededError", "DOM message quota exceeded");
        return -1;
    }
    p->bytes = grown;
    p->cap = cap;
    return 0;
}

static int pack_bytes(DPacker *p, const void *bytes, size_t length)
{
    if (room(p, length) < 0) return -1;
    if (length != 0) os64_memcpy(p->bytes + p->length, bytes, length);
    p->length += length;
    return 0;
}

static int pack_byte(DPacker *p, uint8_t byte)
{
    return pack_bytes(p, &byte, 1);
}

static int pack_v32(DPacker *p, uint64_t value)
{
    if (value > UINT32_MAX) return pack_refuse(p, "The message is too large to send");
    uint8_t field[5];
    size_t n = 0;
    for (; value >= 0x80; value >>= 7) field[n++] = (uint8_t)(value | 0x80);
    field[n++] = (uint8_t)value;
    return pack_bytes(p, field, n);
}

static int pack_le(DPacker *p, uint64_t value, size_t length)
{
    uint8_t field[8];
    for (size_t i = 0; i < length; i++) field[i] = (uint8_t)(value >> (8 * i));
    return pack_bytes(p, field, length);
}

/* A string as a text: the engine's own UTF-8, made without a copy for a
 * string it holds as one piece of ASCII. */
static int pack_text(DPacker *p, JSValueConst string)
{
    size_t length;
    const char *text = JS_ToCStringLen2(p->ctx, &length, string, 0);
    if (text == NULL) return -1;
    int result = pack_v32(p, length) < 0 || pack_bytes(p, text, length) < 0 ? -1 : 0;
    JS_FreeCString(p->ctx, text);
    return result;
}

static int pack_ctext(DPacker *p, const char *text)
{
    size_t length = os64_strlen(text);
    return pack_v32(p, length) < 0 || pack_bytes(p, text, length) < 0 ? -1 : 0;
}

static int pack_int32(DPacker *p, int32_t value)
{
    return pack_byte(p, W_INT32) < 0 ? -1 : pack_le(p, (uint32_t)value, 4);
}

static int pack_bigint64(DPacker *p, int64_t value)
{
    return pack_byte(p, W_BIGINT64) < 0 ? -1 : pack_le(p, (uint64_t)value, 8);
}

/* A BigInt beyond 64 bits, as its decimal text, which the engine's own
 * conversion of the primitive makes (no page code runs). */
static int pack_bigint_text(DPacker *p, JSValueConst value)
{
    JSValue string = JS_ToString(p->ctx, value);
    if (JS_IsException(string)) return -1;
    size_t length;
    const char *text = JS_ToCStringLen2(p->ctx, &length, string, 0);
    JS_FreeValue(p->ctx, string);
    if (text == NULL) return -1;
    size_t digits = length - (text[0] == '-');
    int64_t fits;
    int result;
    if (decimal_int64((const uint8_t *)text, length, &fits)) result = pack_bigint64(p, fits);
    else if (digits > PACK_BIG_TEXT) result = pack_refuse(p, "A BigInt is too long to send");
    else if ((p->digits += digits) > D_CLONE_PACK_BIG_DIGITS)
        result = pack_refuse(p, "The message's BigInts are too long to send");
    else result = pack_byte(p, W_BIGINT_TEXT) < 0 || pack_v32(p, length) < 0 || pack_bytes(p, text, length) < 0
                      ? -1 : 0;
    JS_FreeCString(p->ctx, text);
    return result;
}

static int pack_primitive(DPacker *p, JSValueConst value)
{
    switch (JS_VALUE_GET_TAG(value)) {
    case JS_TAG_UNDEFINED: return pack_byte(p, W_UNDEFINED);
    case JS_TAG_NULL: return pack_byte(p, W_NULL);
    case JS_TAG_BOOL: return pack_byte(p, JS_VALUE_GET_BOOL(value) ? W_TRUE : W_FALSE);
    case JS_TAG_INT: return pack_int32(p, JS_VALUE_GET_INT(value));
    case JS_TAG_FLOAT64: {
        double number = JS_VALUE_GET_FLOAT64(value);
        /* The engine's own test of a double that is an int32 (-0 is not):
         * the receiver's JS_NewFloat64 would make it one. */
        JSValue normal = JS_NewFloat64(p->ctx, number);
        if (JS_VALUE_GET_TAG(normal) == JS_TAG_INT) return pack_int32(p, JS_VALUE_GET_INT(normal));
        uint64_t bits;
        os64_memcpy(&bits, &number, sizeof(bits));
        return pack_byte(p, W_FLOAT64) < 0 ? -1 : pack_le(p, bits, 8);
    }
    case JS_TAG_SHORT_BIG_INT: return pack_bigint64(p, (int64_t)JS_VALUE_GET_SHORT_BIG_INT(value));
    case JS_TAG_BIG_INT: return pack_bigint_text(p, value);
    default:
        if (JS_IsString(value)) return pack_byte(p, W_STRING) < 0 ? -1 : pack_text(p, value);
        return pack_refuse(p, "That value cannot be cloned");
    }
}

static int pack_buffer(DPacker *p, const DData *data)
{
    bool resizable = data->max >= 0;
    if (pack_byte(p, resizable ? BUFFER_RESIZABLE : 0) < 0 || pack_v32(p, data->length) < 0 ||
        (resizable && pack_v32(p, (uint64_t)data->max) < 0))
        return -1;
    return pack_bytes(p, data->bytes, data->length);
}

/* A premultiplied pixel with each colour no greater than its alpha: `pixel`,
 * but for one whose maker rounded a colour up past it. */
static uint32_t pixel_held(uint32_t pixel)
{
    uint32_t alpha = pixel >> 24, held = pixel & 0xFF000000u;
    for (int shift = 0; shift < 24; shift += 8) {
        uint32_t colour = (pixel >> shift) & 0xFF;
        held |= (colour > alpha ? alpha : colour) << shift;
    }
    return held;
}

static int pack_picture(DPacker *p, const DPicture *picture)
{
    size_t length = (size_t)picture->width * picture->height * 4;
    if (picture->pixels == NULL) return pack_refuse(p, "That value cannot be cloned");
    if (pack_v32(p, picture->width) < 0 || pack_v32(p, picture->height) < 0 || room(p, length) < 0) return -1;
    const uint8_t *from = d_kept_bytes(picture->pixels);
    uint8_t *to = p->bytes + p->length;
    for (size_t at = 0; at < length; at += 4) {
        uint32_t pixel;
        os64_memcpy(&pixel, from + at, 4);
        pixel = pixel_held(pixel);
        os64_memcpy(to + at, &pixel, 4);
    }
    p->length += length;
    return 0;
}

/* A transfer slot: a port's lane, a picture, or a buffer. */
static int pack_slot(DPacker *p, const DData *data, uint32_t lane)
{
    if (!JS_IsUndefined(data->port)) return pack_byte(p, SLOT_PORT) < 0 ? -1 : pack_le(p, lane, 4);
    if (data->picture.width != 0) return pack_byte(p, SLOT_PICTURE) < 0 ? -1 : pack_picture(p, &data->picture);
    return pack_buffer(p, data);
}

/* A key: an array index as its number (read off the atom, no string made),
 * any other name as its text. */
static int pack_key(DPacker *p, JSAtom key)
{
    uint32_t index;
    if (JS_AtomGetArrayIndex(p->ctx, key, &index)) return pack_byte(p, KEY_INDEX) < 0 ? -1 : pack_v32(p, index);
    size_t length;
    const char *text = JS_AtomToCStringLen(p->ctx, &length, key);
    if (text == NULL) return -1;
    int result = pack_byte(p, KEY_TEXT) < 0 || pack_v32(p, length) < 0 || pack_bytes(p, text, length) < 0 ? -1 : 0;
    JS_FreeCString(p->ctx, text);
    return result;
}

/* The byte that names `value`: its place in `table`. A value the table does
 * not hold is refused, for an algorithm that gains keys before it gains a
 * place here. */
static int pack_place(DPacker *p, const uint8_t *table, size_t count, uint8_t value)
{
    for (size_t i = 0; i < count; i++)
        if (table[i] == value) return pack_byte(p, (uint8_t)i);
    return pack_refuse(p, "That CryptoKey cannot be sent");
}

static int pack_crypto_key(DPacker *p, const DData *data)
{
    const DKeyShape *key = &data->crypto;
    p->weight += D_CLONE_PACK_KEY_ITEMS - 1;
    if (p->weight > D_CLONE_PACK_ITEMS) return pack_refuse(p, "The message holds too many keys to send");
    if (pack_byte(p, W_CRYPTO_KEY) < 0 || pack_place(p, kCryptoAlgorithms, sizeof(kCryptoAlgorithms), key->alg) < 0 ||
        pack_byte(p, (uint8_t)(key->type | (key->extractable ? CRYPTO_EXTRACTABLE : 0))) < 0 ||
        pack_v32(p, key->usages) < 0)
        return -1;
    if (key->alg == SUBTLE_ALG_HMAC && pack_place(p, kCryptoHashes, sizeof(kCryptoHashes), key->hash) < 0) return -1;
    if (crypto_on_curve(key->alg) ? pack_place(p, kCryptoCurves, sizeof(kCryptoCurves), key->curve) < 0
                                  : pack_v32(p, key->bits) < 0)
        return -1;
    return pack_bytes(p, data->bytes, data->length);
}

static int pack_item(DPacker *p, const DItem *item)
{
    const DData *data = item->data;
    switch (item->kind) {
    case K_PRIMITIVE: return pack_primitive(p, item->value);
    case K_REFERENCE: return pack_byte(p, W_REFERENCE) < 0 ? -1 : pack_v32(p, item->id);
    case K_OBJECT: return pack_byte(p, W_OBJECT) < 0 ? -1 : pack_v32(p, item->count);
    case K_ARRAY:
        return pack_byte(p, W_ARRAY) < 0 || pack_v32(p, item->size) < 0 ? -1 : pack_v32(p, item->count);
    case K_WRAPPER: return pack_byte(p, W_WRAPPER) < 0 ? -1 : pack_primitive(p, item->value);
    case K_DATE: return pack_byte(p, W_DATE) < 0 ? -1 : pack_primitive(p, item->value);
    case K_REGEXP:
        return pack_byte(p, W_REGEXP) < 0 || pack_byte(p, item->sub) < 0 ? -1 : pack_text(p, item->value);
    case K_BUFFER: return pack_byte(p, W_BUFFER) < 0 ? -1 : pack_buffer(p, data);
    case K_VIEW:
        return pack_byte(p, W_VIEW) < 0 || pack_byte(p, item->sub) < 0 || pack_v32(p, item->count) < 0
            ? -1 : pack_v32(p, item->size);
    case K_MAP: case K_SET:
        return pack_byte(p, item->kind == K_MAP ? W_MAP : W_SET) < 0 ? -1 : pack_v32(p, item->count);
    case K_ERROR: {
        bool message = !JS_IsUndefined(item->value), stack = !JS_IsUndefined(data->stack);
        uint8_t flags = (message ? ERROR_MESSAGE : 0) | (stack ? ERROR_STACK : 0) | (item->count ? ERROR_CAUSE : 0);
        if (pack_byte(p, W_ERROR) < 0 || pack_byte(p, item->sub) < 0 || pack_byte(p, flags) < 0) return -1;
        if (message && pack_text(p, item->value) < 0) return -1;
        return stack ? pack_text(p, data->stack) : 0;
    }
    case K_BLOB:
        if (pack_byte(p, W_BLOB) < 0 || pack_byte(p, data->file ? BLOB_FILE : 0) < 0 || pack_ctext(p, data->type) < 0)
            return -1;
        if (data->file && (pack_ctext(p, data->name) < 0 || pack_le(p, (uint64_t)data->modified, 8) < 0)) return -1;
        return pack_v32(p, data->length) < 0 ? -1 : pack_bytes(p, data->bytes, data->length);
    case K_EXCEPTION:
        return pack_byte(p, W_EXCEPTION) < 0 || pack_ctext(p, data->name) < 0 ? -1 : pack_ctext(p, data->message);
    case K_IMAGE_DATA:
        return pack_byte(p, W_IMAGE_DATA) < 0 || pack_v32(p, item->count) < 0 ? -1 : pack_v32(p, item->size);
    case K_CRYPTO_KEY: return pack_crypto_key(p, data);
    case K_IMAGE_BITMAP: return pack_byte(p, W_IMAGE_BITMAP) < 0 ? -1 : pack_picture(p, &data->picture);
    default: return pack_refuse(p, "That value cannot be cloned");
    }
}

/* The bytes `data` carries: its own, and its picture's. */
static uint64_t data_bytes(const DData *data)
{
    return data->length + (data->picture.pixels != NULL ? d_kept_length(data->picture.pixels) : 0);
}

uint8_t *d_clone_pack(JSContext *ctx, const DClone *clone, const uint32_t *lanes, size_t *length)
{
    DPacker p = {.ctx = ctx, .weight = clone->count};
    *length = 0;
    /* A port with no lane is refused before anything is written: the
     * caller has shipped none yet, so the record's free releases it
     * untouched. */
    if (clone->ports != 0 && lanes == NULL) {
        pack_refuse(&p, "A MessagePort cannot be sent across this link");
        return NULL;
    }
    if (clone->count > D_CLONE_PACK_ITEMS) {
        pack_refuse(&p, "The message holds too many values to send");
        return NULL;
    }
    /* The first size from the record: a header, 16 bytes an item and a slot,
     * and the bytes of every buffer, blob, key and picture. What strings
     * add is grown into. */
    uint64_t first = 64 + 16 * ((uint64_t)clone->count + clone->transfer_count);
    for (size_t i = 0; i < clone->transfer_count; i++) first += data_bytes(&clone->transfers[i]);
    for (size_t i = 0; i < clone->count; i++)
        if (clone->items[i].data != NULL) first += data_bytes(clone->items[i].data);
    p.cap = first < D_CLONE_PACK_MAX ? (size_t)first : D_CLONE_PACK_MAX;
    p.bytes = os64_malloc(p.cap);
    if (p.bytes == NULL) {
        d_error(ctx, "QuotaExceededError", "DOM message quota exceeded");
        return NULL;
    }
    int result = pack_bytes(&p, PACK_MAGIC, 4) < 0 || pack_v32(&p, clone->transfer_count) < 0 ||
                 pack_v32(&p, clone->count) < 0 ? -1 : 0;
    for (size_t i = 0; result == 0 && i < clone->transfer_count; i++)
        result = pack_slot(&p, &clone->transfers[i], lanes != NULL ? lanes[i] : 0);
    for (size_t i = 0; result == 0 && i < clone->count; i++) {
        const DItem *item = &clone->items[i];
        if (item->key != JS_ATOM_NULL) result = pack_key(&p, item->key);
        if (result == 0) result = pack_item(&p, item);
    }
    if (result < 0) {
        os64_free(p.bytes);
        return NULL;
    }
    *length = p.length;
    return p.bytes;
}

void d_clone_pack_free(uint8_t *bytes)
{
    os64_free(bytes);
}

/* ── Unpacking ────────────────────────────────────────────────────────── */

/* A container whose children are still to come. */
typedef struct {
    uint8_t kind;
    size_t header;             /* its item */
    uint64_t left;
    uint64_t end;              /* a view's end: its byte offset plus its span */
} DOpen;

typedef struct {
    os64_dom_t *dom;
    JSContext *ctx;
    const uint8_t *start, *at, *end;
    DUnpackRefusal *refusal;
    DClone *out;
    /* Each object number past the transfer slots, the item it was given at. */
    uint32_t *where;
    uint32_t objects;
    DOpen *open;
    size_t open_count, open_cap;
    uint64_t digits;           /* the long BigInts' digits so far */
    uint64_t weight;           /* the items, the keys so far at their weight */
    uint64_t grown;            /* the ends of the views past their buffers' bytes so far */
    const DLaneSource *source; /* the link the pack came by; NULL for none */
    size_t opened;             /* the port slots whose lanes this unpack opened */
} DUnpacker;

static int refuse(DUnpacker *u, DUnpackRule rule, const uint8_t *at)
{
    u->refusal->rule = rule;
    u->refusal->at = (size_t)(at - u->start);
    return -1;
}

static int take(DUnpacker *u, size_t length, const uint8_t **field)
{
    if (length > (size_t)(u->end - u->at)) return refuse(u, D_UNPACK_SHORT, u->at);
    *field = u->at;
    u->at += length;
    return 0;
}

static int take_byte(DUnpacker *u, uint8_t *byte)
{
    const uint8_t *field;
    if (take(u, 1, &field) < 0) return -1;
    *byte = *field;
    return 0;
}

static int take_le(DUnpacker *u, size_t length, uint64_t *value)
{
    const uint8_t *field;
    if (take(u, length, &field) < 0) return -1;
    *value = 0;
    for (size_t i = 0; i < length; i++) *value |= (uint64_t)field[i] << (8 * i);
    return 0;
}

/* A v32: minimal, at most 5 bytes, at most 2^32-1. */
static int take_v32(DUnpacker *u, uint32_t *value)
{
    const uint8_t *field = u->at;
    uint64_t sum = 0;
    for (int i = 0;; i++) {
        uint8_t byte;
        if (take_byte(u, &byte) < 0) return -1;
        /* The fifth byte holds bits 28 to 31 and ends the number. */
        if (i == 4 && byte > 0x0F) return refuse(u, D_UNPACK_VARINT, field);
        sum |= (uint64_t)(byte & 0x7F) << (7 * i);
        if ((byte & 0x80) == 0) {
            if (byte == 0 && i > 0) return refuse(u, D_UNPACK_VARINT, field);
            *value = (uint32_t)sum;
            return 0;
        }
    }
}

/* The engine's own UTF-8 (JS_ToCStringLen's, which JS_NewStringLen reads
 * back): each sequence the shortest for its code point, none past
 * U+10FFFF, none cut short, and no 3-byte high surrogate followed by a
 * 3-byte low one (a pair is written as one 4-byte sequence). Without this
 * the engine would turn a bad byte into U+FFFD, a second spelling. */
static bool engine_utf8(const uint8_t *text, size_t length)
{
    bool high = false;
    for (size_t i = 0; i < length;) {
        uint8_t lead = text[i];
        if (lead < 0x80) {
            high = false;
            i++;
            continue;
        }
        size_t n;
        uint32_t code, least;
        if (lead >= 0xC2 && lead <= 0xDF) { n = 2; code = lead & 0x1F; least = 0x80; }
        else if (lead >= 0xE0 && lead <= 0xEF) { n = 3; code = lead & 0x0F; least = 0x800; }
        else if (lead >= 0xF0 && lead <= 0xF4) { n = 4; code = lead & 0x07; least = 0x10000; }
        else return false;
        if (n > length - i) return false;
        for (size_t k = 1; k < n; k++) {
            if ((text[i + k] & 0xC0) != 0x80) return false;
            code = code << 6 | (text[i + k] & 0x3F);
        }
        if (code < least || code > 0x10FFFF) return false;
        if (high && code >= 0xDC00 && code <= 0xDFFF) return false;
        high = code >= 0xD800 && code <= 0xDBFF;
        i += n;
    }
    return true;
}

/* A text: its bytes, checked. */
static int take_text(DUnpacker *u, const uint8_t **text, uint32_t *length)
{
    const uint8_t *field = u->at;
    if (take_v32(u, length) < 0 || take(u, *length, text) < 0) return -1;
    return engine_utf8(*text, *length) ? 0 : refuse(u, D_UNPACK_TEXT, field);
}

static int take_string(DUnpacker *u, JSValue *value)
{
    const uint8_t *text;
    uint32_t length;
    if (take_text(u, &text, &length) < 0) return -1;
    *value = JS_NewStringLen(u->ctx, (const char *)text, length);
    return JS_IsException(*value) ? -1 : 0;
}

/* A ctext as a C string of the engine's heap. */
static int take_ctext(DUnpacker *u, char **out)
{
    const uint8_t *field = u->at, *text;
    uint32_t length;
    if (take_v32(u, &length) < 0 || take(u, length, &text) < 0) return -1;
    if (os64_memchr(text, 0, length) != NULL) return refuse(u, D_UNPACK_TEXT, field);
    *out = js_malloc(u->ctx, (size_t)length + 1);
    if (*out == NULL) return -1;
    if (length != 0) os64_memcpy(*out, text, length);
    (*out)[length] = 0;
    return 0;
}

/* Whether a text spells an array index (0 to 2^32-2, no leading zero):
 * that key's spelling is its number. */
static bool spells_index(const uint8_t *text, size_t length)
{
    if (length == 0 || length > 10 || text[0] < '0' || text[0] > '9' || (text[0] == '0' && length > 1))
        return false;
    uint64_t value = 0;
    for (size_t i = 0; i < length; i++) {
        if (text[i] < '0' || text[i] > '9') return false;
        value = value * 10 + (uint64_t)(text[i] - '0');
    }
    return value < UINT32_MAX;
}

/* A key, for a child of an object (`array` false) or an array. The reader
 * defines each on a container it has just made: an object with no own
 * property, or an array whose one own property is `length`. The engine's
 * define treats that one specially (JS_PROP_LENGTH), coercing the value
 * first, so an object child would run the receiving page's valueOf, and the
 * writer never writes it: it is not enumerable. Every other key defines a
 * property of its own. */
static int take_key(DUnpacker *u, DItem *item, bool array)
{
    const uint8_t *field = u->at;
    uint8_t form;
    if (take_byte(u, &form) < 0) return -1;
    if (form == KEY_INDEX) {
        uint32_t index;
        if (take_v32(u, &index) < 0) return -1;
        if (index == UINT32_MAX) return refuse(u, D_UNPACK_KEY, field);
        item->key = JS_NewAtomUInt32(u->ctx, index);
    } else if (form == KEY_TEXT) {
        const uint8_t *text;
        uint32_t length;
        if (take_text(u, &text, &length) < 0) return -1;
        if (spells_index(text, length) || (array && length == 6 && os64_memcmp(text, "length", 6) == 0))
            return refuse(u, D_UNPACK_KEY, field);
        item->key = JS_NewAtomLen(u->ctx, (const char *)text, length);
    } else {
        return refuse(u, D_UNPACK_KEY, field);
    }
    return item->key == JS_ATOM_NULL ? -1 : 0;
}

/* A BigInt's decimal text: canonical (no leading zero, no "-0"), beyond
 * int64 (which has its own spelling), within the parse ceiling and the
 * pack's digits; made by BigInt itself, held since setup. Text so checked
 * parses, so what BigInt throws is the engine's own failure (memory, the
 * deadline), never a refusal: outside a budgeted call no test here could
 * tell an out-of-memory error from a catchable one. */
static int take_bigint_text(DUnpacker *u, JSValue *value)
{
    const uint8_t *field = u->at, *text;
    uint32_t length;
    if (take_v32(u, &length) < 0 || take(u, length, &text) < 0) return -1;
    bool negative = length != 0 && text[0] == '-';
    size_t digits = length - negative;
    if (digits == 0 || digits > PACK_BIG_TEXT || text[negative] == '0') return refuse(u, D_UNPACK_TEXT, field);
    for (size_t i = negative; i < length; i++)
        if (text[i] < '0' || text[i] > '9') return refuse(u, D_UNPACK_TEXT, field);
    int64_t fits;
    if (decimal_int64(text, length, &fits)) return refuse(u, D_UNPACK_TEXT, field);
    if ((u->digits += digits) > D_CLONE_PACK_BIG_DIGITS) return refuse(u, D_UNPACK_BOUND, field);
    JSValue string = JS_NewStringLen(u->ctx, (const char *)text, length);
    if (JS_IsException(string)) return -1;
    *value = JS_Call(u->ctx, u->dom->clone_held[H_BIGINT]->value, JS_UNDEFINED, 1, (JSValueConst *)&string);
    JS_FreeValue(u->ctx, string);
    if (!JS_IsException(*value)) return 0;
    *value = JS_UNDEFINED;
    return -1;
}

/* A primitive of wire kind `kind` (0x00 to 0x08), its payload read. */
static int take_primitive(DUnpacker *u, uint8_t kind, const uint8_t *field, JSValue *value)
{
    uint64_t bits;
    switch (kind) {
    case W_UNDEFINED: *value = JS_UNDEFINED; return 0;
    case W_NULL: *value = JS_NULL; return 0;
    case W_FALSE: case W_TRUE: *value = JS_NewBool(u->ctx, kind == W_TRUE); return 0;
    case W_INT32:
        if (take_le(u, 4, &bits) < 0) return -1;
        *value = JS_NewInt32(u->ctx, (int32_t)(uint32_t)bits);
        return 0;
    case W_FLOAT64: {
        if (take_le(u, 8, &bits) < 0) return -1;
        double number;
        os64_memcpy(&number, &bits, sizeof(number));
        *value = JS_NewFloat64(u->ctx, number);
        /* A double an int32 holds is spelled as the int32. */
        return JS_VALUE_GET_TAG(*value) == JS_TAG_INT ? refuse(u, D_UNPACK_TAG, field) : 0;
    }
    case W_BIGINT64:
        if (take_le(u, 8, &bits) < 0) return -1;
        *value = JS_NewBigInt64(u->ctx, (int64_t)bits);
        return JS_IsException(*value) ? -1 : 0;
    case W_BIGINT_TEXT: return take_bigint_text(u, value);
    case W_STRING: return take_string(u, value);
    default: return refuse(u, D_UNPACK_TAG, field);
    }
}

/* A buffer's form into `data`, whose bytes it copies. */
static int take_buffer(DUnpacker *u, DData *data)
{
    const uint8_t *field = u->at, *bytes;
    uint8_t flags;
    uint32_t length, max;
    if (take_byte(u, &flags) < 0) return -1;
    if (flags & ~BUFFER_RESIZABLE) return refuse(u, D_UNPACK_TAG, field);
    if (take_v32(u, &length) < 0) return -1;
    if (flags & BUFFER_RESIZABLE) {
        const uint8_t *at = u->at;
        if (take_v32(u, &max) < 0) return -1;
        /* The engine's ArrayBuffer is at most INT32_MAX bytes. */
        if (max < length || max > INT32_MAX) return refuse(u, D_UNPACK_BOUND, at);
        data->max = max;
    }
    if (take(u, length, &bytes) < 0) return -1;
    if (length != 0) {
        data->bytes = js_malloc(u->ctx, length);
        if (data->bytes == NULL) return -1;
        os64_memcpy(data->bytes, bytes, length);
    }
    data->length = length;
    return 0;
}

/* A picture's form: its sides, and its pixels, borrowed. The product of two
 * v32s holds in 64 bits, so it is held against the bytes left before
 * anything is made of it. */
static int take_picture_form(DUnpacker *u, DPicture *picture, const uint8_t **pixels)
{
    const uint8_t *field = u->at;
    if (take_v32(u, &picture->width) < 0 || take_v32(u, &picture->height) < 0) return -1;
    if (picture->width == 0 || picture->height == 0) return refuse(u, D_UNPACK_BOUND, field);
    uint64_t count = (uint64_t)picture->width * picture->height;
    if (count > (size_t)(u->end - u->at) / 4) return refuse(u, D_UNPACK_SHORT, u->at);
    return take(u, (size_t)count * 4, pixels);
}

/* A picture into `picture`, its pixels a copy the page's body bound pays
 * for, and none where that has no room. */
static int take_picture(DUnpacker *u, DPicture *picture)
{
    const uint8_t *pixels;
    if (take_picture_form(u, picture, &pixels) < 0) return -1;
    size_t length = (size_t)(u->at - pixels);
    for (size_t at = 0; at < length; at += 4) {
        uint32_t pixel;
        os64_memcpy(&pixel, pixels + at, 4);
        if (pixel_held(pixel) != pixel) return refuse(u, D_UNPACK_PICTURE, pixels + at);
    }
    picture->pixels = d_kept_new_whole(u->dom, length);
    if (picture->pixels != NULL) os64_memcpy(d_kept_room(picture->pixels), pixels, length);
    return 0;
}

/* A port slot's lane: never 0, and of the sender's giving. */
static bool lane_given(uint32_t lane, uint8_t introducer)
{
    return lane != 0 && (lane & 1u) == introducer;
}

/* A transfer slot's form into `slot`: a buffer's, a picture's, or a port's,
 * whose lane opens in the receiving runtime with the stand-in the record
 * ships. */
static int take_slot(DUnpacker *u, DData *slot)
{
    const uint8_t *field = u->at;
    if (u->at == u->end || (*u->at != SLOT_PORT && *u->at != SLOT_PICTURE)) return take_buffer(u, slot);
    u->at++;
    if (*field == SLOT_PICTURE) return take_picture(u, &slot->picture);
    uint64_t lane;
    if (take_le(u, 4, &lane) < 0) return -1;
    if (u->source == NULL || !lane_given((uint32_t)lane, u->source->introducer))
        return refuse(u, D_UNPACK_LANE, field);
    int arrived = d_lane_arrive(u->dom, u->ctx, u->source, (uint32_t)lane, &slot->port);
    if (arrived > 0) return refuse(u, D_UNPACK_LANE, field);
    if (arrived < 0) return -1;
    slot->sent = true;
    u->out->ports++;
    u->opened++;
    return 0;
}

static DData *data_make(DUnpacker *u, DItem *item)
{
    item->data = js_mallocz(u->ctx, sizeof(*item->data));
    if (item->data != NULL) {
        item->data->max = -1;
        item->data->stack = item->data->port = item->data->arrived = JS_UNDEFINED;
    }
    return item->data;
}

/* The next object number, given to the item at `index`. */
static void number(DUnpacker *u, size_t index)
{
    uint32_t id = u->objects++;
    u->out->items[index].id = id;
    u->where[id - u->out->transfer_count] = (uint32_t)index;
}

/* The buffer an object number names, or NULL when it names something else. */
static const DData *buffer_named(const DUnpacker *u, uint32_t id)
{
    if (id < u->out->transfer_count) {
        const DData *slot = &u->out->transfers[id];
        return JS_IsUndefined(slot->port) && slot->picture.width == 0 ? slot : NULL;
    }
    const DItem *item = &u->out->items[u->where[id - u->out->transfer_count]];
    return item->kind == K_BUFFER ? item->data : NULL;
}

/* The buffer an item is or names, or NULL when it is or names something
 * else. */
static const DData *buffer_of(const DUnpacker *u, const DItem *item)
{
    return item->kind == K_BUFFER ? item->data : item->kind == K_REFERENCE ? buffer_named(u, item->id) : NULL;
}

/* Whether `array` is one `image`'s constructor would have held
 * (image_data.c): a Uint8ClampedArray of four elements a pixel, exactly
 * width by height pixels. The constructor takes a Float16Array only to
 * refuse it, its pixel format being rgba-unorm8. Width, height and the
 * view's length are each a v32, so the product holds in 64 bits and the
 * comparison is exact. The array's buffer is fixed too, which is checked
 * where the buffer is known. */
static bool image_array(const DItem *image, const DItem *array)
{
    return array->kind == K_VIEW && array->sub == JS_TYPED_ARRAY_UINT8C && array->size % 4 == 0 &&
           image->count * image->size == array->size / 4;
}

/* The one child a view or an ImageData takes, checked: a view's is a
 * buffer, which its bytes must reach; an ImageData's an array it can hold
 * (image_array), over a buffer that is not resizable, as the constructor
 * refuses one (it refuses a shared one too, and a pack's buffers arrive as
 * ArrayBuffers). A
 * view written inside its ImageData has its buffer checked when that
 * arrives; an array named by a reference is complete, its buffer the item
 * after it. */
static int child_check(DUnpacker *u, const DOpen *parent, const DItem *child, const uint8_t *at)
{
    if (parent->kind == K_VIEW) {
        const DData *buffer = buffer_of(u, child);
        bool imaged = u->open_count > 1 && u->open[u->open_count - 2].kind == K_IMAGE_DATA;
        if (buffer == NULL || (imaged && buffer->max >= 0)) return refuse(u, D_UNPACK_CHILD, at);
        /* A fixed buffer's length is what it was when the view was written.
         * A resizable one may have shrunk under a getter since, and the
         * reader grows it to the view's end and back, once for each view
         * past its bytes: the ends of all of them together are held to the
         * pack's own bound, so a pack of many such views cannot make the
         * receiver grow a buffer over and over. The sum cannot overflow:
         * each end is at most INT32_MAX and the views at most the items. */
        if (buffer->max < 0 ? parent->end > buffer->length : parent->end > (uint64_t)buffer->max)
            return refuse(u, D_UNPACK_VIEW, at);
        if (parent->end > buffer->length && (u->grown += parent->end) > D_CLONE_PACK_MAX)
            return refuse(u, D_UNPACK_BOUND, at);
        return 0;
    }
    if (parent->kind == K_IMAGE_DATA) {
        const DItem *image = &u->out->items[parent->header];
        if (child->kind == K_VIEW) return image_array(image, child) ? 0 : refuse(u, D_UNPACK_CHILD, at);
        if (child->kind != K_REFERENCE || child->id < u->out->transfer_count) return refuse(u, D_UNPACK_CHILD, at);
        const DItem *array = &u->out->items[u->where[child->id - u->out->transfer_count]];
        const DData *buffer = array->kind == K_VIEW ? buffer_of(u, array + 1) : NULL;
        return image_array(image, array) && buffer != NULL && buffer->max < 0 ? 0 : refuse(u, D_UNPACK_CHILD, at);
    }
    return 0;
}

static int open_push(DUnpacker *u, DOpen open)
{
    if (u->open_count == u->open_cap) {
        size_t cap = u->open_cap < 16 ? 16 : u->open_cap * 2;
        DOpen *grown = js_realloc(u->ctx, u->open, cap * sizeof(*grown));
        if (grown == NULL) return -1;
        u->open = grown;
        u->open_cap = cap;
    }
    u->open[u->open_count++] = open;
    return 0;
}

/* An item is complete: each container it completes is closed, and a view
 * or an ImageData takes its number once its child is in, as the writer
 * gave it. */
static void complete(DUnpacker *u)
{
    while (u->open_count > 0) {
        DOpen *top = &u->open[u->open_count - 1];
        if (--top->left != 0) return;
        u->open_count--;
        if (top->kind == K_VIEW || top->kind == K_IMAGE_DATA) number(u, top->header);
    }
}

/* A byte that is a place in `table`, as what is there. */
static int take_place(DUnpacker *u, const uint8_t *table, size_t count, uint8_t *value)
{
    const uint8_t *field = u->at;
    uint8_t place;
    if (take_byte(u, &place) < 0) return -1;
    if (place >= count) return refuse(u, D_UNPACK_TAG, field);
    *value = table[place];
    return 0;
}

/* A CryptoKey's form into `data`. Every method of crypto.subtle trusts the
 * key it is handed, so a pack may hold only a key an import or a generation
 * here makes (d_crypto_key_shape_ok), its material checked but for whether
 * a point is on its curve (d_crypto_key_material_ok says why, and what
 * checks it when it is used). */
static int take_crypto_key(DUnpacker *u, DData *data)
{
    const uint8_t *field = u->at, *flags_at, *material;
    DKeyShape key = {0};
    uint8_t flags;
    size_t length;
    u->weight += D_CLONE_PACK_KEY_ITEMS - 1;
    if (u->weight > D_CLONE_PACK_ITEMS) return refuse(u, D_UNPACK_BOUND, field);
    if (take_place(u, kCryptoAlgorithms, sizeof(kCryptoAlgorithms), &key.alg) < 0) return -1;
    flags_at = u->at;
    if (take_byte(u, &flags) < 0) return -1;
    if (flags & ~(CRYPTO_TYPE | CRYPTO_EXTRACTABLE)) return refuse(u, D_UNPACK_TAG, flags_at);
    key.type = flags & CRYPTO_TYPE;
    key.extractable = (flags & CRYPTO_EXTRACTABLE) != 0;
    if (take_v32(u, &key.usages) < 0) return -1;
    if (key.alg == SUBTLE_ALG_HMAC && take_place(u, kCryptoHashes, sizeof(kCryptoHashes), &key.hash) < 0) return -1;
    if (crypto_on_curve(key.alg) ? take_place(u, kCryptoCurves, sizeof(kCryptoCurves), &key.curve) < 0
                                 : take_v32(u, &key.bits) < 0)
        return -1;
    if (!d_crypto_key_shape_ok(&key, &length)) return refuse(u, D_UNPACK_CRYPTO_KEY, field);
    if (take(u, length, &material) < 0) return -1;
    if (!d_crypto_key_material_ok(&key, material)) return refuse(u, D_UNPACK_CRYPTO_KEY, field);
    data->crypto = key;
    data->bytes = js_malloc(u->ctx, length != 0 ? length : 1);
    if (data->bytes == NULL) return -1;
    if (length != 0) os64_memcpy(data->bytes, material, length);
    data->length = length;
    return 0;
}

/* One item's kind and payload, into `item`; `children` it waits for. */
static int take_item(DUnpacker *u, DItem *item, uint64_t *children, uint64_t *end)
{
    const uint8_t *field = u->at;
    uint8_t kind;
    if (take_byte(u, &kind) < 0) return -1;
    if (kind <= W_STRING) {
        item->kind = K_PRIMITIVE;
        return take_primitive(u, kind, field, &item->value);
    }
    const uint8_t *at = u->at;
    uint32_t a, b;
    uint8_t sub;
    switch (kind) {
    case W_REFERENCE:
        item->kind = K_REFERENCE;
        if (take_v32(u, &a) < 0) return -1;
        if (a >= u->objects) return refuse(u, D_UNPACK_REFERENCE, at);
        item->id = a;
        return 0;
    case W_OBJECT: case W_MAP: case W_SET:
        item->kind = kind == W_OBJECT ? K_OBJECT : kind == W_MAP ? K_MAP : K_SET;
        if (take_v32(u, &a) < 0) return -1;
        item->count = a;
        *children = kind == W_MAP ? 2 * (uint64_t)a : a;
        return 0;
    case W_ARRAY:
        item->kind = K_ARRAY;
        if (take_v32(u, &a) < 0 || take_v32(u, &b) < 0) return -1;
        item->size = a;
        item->count = *children = b;
        return 0;
    case W_WRAPPER: case W_DATE:
        item->kind = kind == W_WRAPPER ? K_WRAPPER : K_DATE;
        if (take_byte(u, &sub) < 0) return -1;
        /* A wrapper holds a boolean, a number, a BigInt or a string; a
         * date a number. */
        if (kind == W_WRAPPER ? sub < W_FALSE || sub > W_STRING : sub != W_INT32 && sub != W_FLOAT64)
            return refuse(u, D_UNPACK_TAG, at);
        return take_primitive(u, sub, at, &item->value);
    case W_REGEXP:
        item->kind = K_REGEXP;
        if (take_byte(u, &item->sub) < 0) return -1;
        return take_string(u, &item->value);
    case W_BUFFER:
        item->kind = K_BUFFER;
        return data_make(u, item) == NULL ? -1 : take_buffer(u, item->data);
    case W_VIEW: {
        item->kind = K_VIEW;
        if (take_byte(u, &sub) < 0) return -1;
        if (sub > D_VIEW_DATA_VIEW) return refuse(u, D_UNPACK_TAG, at);
        item->sub = sub;
        const uint8_t *offset_at = u->at;
        if (take_v32(u, &a) < 0 || take_v32(u, &b) < 0) return -1;
        uint64_t per = sub == D_VIEW_DATA_VIEW ? 1 : kElementBytes[sub];
        uint64_t span = (uint64_t)b * per;
        /* A view lies within an ArrayBuffer's greatest length, and a typed
         * array's offset is a multiple of its element. Neither term can
         * overflow: each is a v32, the span at most eight times one. */
        if (a + span > INT32_MAX || a % per != 0)
            return refuse(u, D_UNPACK_VIEW, offset_at);
        item->count = a;
        item->size = b;
        *end = a + span;
        *children = 1;
        return 0;
    }
    case W_ERROR: {
        item->kind = K_ERROR;
        uint8_t flags;
        if (take_byte(u, &sub) < 0 || take_byte(u, &flags) < 0) return -1;
        if (sub >= D_CLONE_ERROR_NAMES || (flags & ~(ERROR_MESSAGE | ERROR_STACK | ERROR_CAUSE)))
            return refuse(u, D_UNPACK_TAG, at);
        item->sub = sub;
        if (data_make(u, item) == NULL) return -1;
        if ((flags & ERROR_MESSAGE) && take_string(u, &item->value) < 0) return -1;
        if ((flags & ERROR_STACK) && take_string(u, &item->data->stack) < 0) return -1;
        item->count = *children = (flags & ERROR_CAUSE) != 0;
        return 0;
    }
    case W_BLOB: {
        item->kind = K_BLOB;
        uint8_t flags;
        uint64_t modified;
        const uint8_t *bytes;
        if (take_byte(u, &flags) < 0) return -1;
        if (flags & ~BLOB_FILE) return refuse(u, D_UNPACK_TAG, at);
        DData *data = data_make(u, item);
        const uint8_t *type_at = u->at;
        if (data == NULL || take_ctext(u, &data->type) < 0) return -1;
        /* The type a request's header lines may carry: one a Blob can hold. */
        if (!d_blob_type_holdable(data->type, os64_strlen(data->type))) return refuse(u, D_UNPACK_TEXT, type_at);
        data->file = flags & BLOB_FILE;
        if (data->file) {
            if (take_ctext(u, &data->name) < 0 || take_le(u, 8, &modified) < 0) return -1;
            data->modified = (int64_t)modified;
        }
        if (take_v32(u, &a) < 0 || take(u, a, &bytes) < 0) return -1;
        if (a != 0) {
            data->bytes = js_malloc(u->ctx, a);
            if (data->bytes == NULL) return -1;
            os64_memcpy(data->bytes, bytes, a);
        }
        data->length = a;
        return 0;
    }
    case W_EXCEPTION: {
        item->kind = K_EXCEPTION;
        DData *data = data_make(u, item);
        return data == NULL || take_ctext(u, &data->name) < 0 ? -1 : take_ctext(u, &data->message);
    }
    case W_IMAGE_DATA:
        item->kind = K_IMAGE_DATA;
        if (take_v32(u, &a) < 0 || take_v32(u, &b) < 0) return -1;
        if (a == 0 || b == 0) return refuse(u, D_UNPACK_BOUND, at);
        item->count = a;
        item->size = b;
        *children = 1;
        return 0;
    case W_CRYPTO_KEY:
        item->kind = K_CRYPTO_KEY;
        return data_make(u, item) == NULL ? -1 : take_crypto_key(u, item->data);
    case W_IMAGE_BITMAP:
        item->kind = K_IMAGE_BITMAP;
        return data_make(u, item) == NULL ? -1 : take_picture(u, &item->data->picture);
    default:
        return refuse(u, D_UNPACK_TAG, field);
    }
}

static int take_items(DUnpacker *u, uint32_t count)
{
    DClone *out = u->out;
    for (uint32_t i = 0; i < count; i++) {
        const uint8_t *at = u->at;
        /* The value ended at an earlier item. */
        if (i > 0 && u->open_count == 0) return refuse(u, D_UNPACK_SHAPE, at);
        DOpen *parent = u->open_count != 0 ? &u->open[u->open_count - 1] : NULL;
        DItem *item = &out->items[out->count++];
        *item = (DItem){.value = JS_UNDEFINED, .key = JS_ATOM_NULL};
        if (parent != NULL && (parent->kind == K_OBJECT || parent->kind == K_ARRAY) &&
            take_key(u, item, parent->kind == K_ARRAY) < 0)
            return -1;
        uint64_t children = 0, end = 0;
        const uint8_t *kind_at = u->at;
        if (take_item(u, item, &children, &end) < 0) return -1;
        /* A container cannot promise more children than the pack has items. */
        if (children > (uint64_t)(count - i - 1)) return refuse(u, D_UNPACK_BOUND, kind_at);
        if (parent != NULL && child_check(u, parent, item, at) < 0) return -1;
        if (item->kind != K_PRIMITIVE && item->kind != K_REFERENCE && item->kind != K_VIEW &&
            item->kind != K_IMAGE_DATA)
            number(u, i);
        if (children != 0) {
            if (open_push(u, (DOpen){item->kind, i, children, end}) < 0) return -1;
        } else {
            complete(u);
        }
    }
    /* The value cut short at the last item, or bytes after it. */
    return u->open_count == 0 && u->at == u->end ? 0 : refuse(u, D_UNPACK_SHAPE, u->at);
}

/* The first `left` lanes a pack names, which its unpack opened in slot
 * order, ended unsaid. */
typedef struct {
    os64_dom_t *dom;
    os64_dom_link_t link;
    size_t left;
} DForget;

static void forget_lane(void *opaque, uint32_t lane)
{
    DForget *f = opaque;
    if (f->left == 0) return;
    f->left--;
    d_lane_forget(f->dom, f->link, lane);
}

DClone *d_clone_unpack(os64_dom_t *dom, JSContext *ctx, const uint8_t *bytes, size_t length,
                       const DLaneSource *source, DUnpackRefusal *refusal)
{
    *refusal = (DUnpackRefusal){D_UNPACK_NONE, 0};
    DUnpacker u = {.dom = dom, .ctx = ctx, .start = bytes, .at = bytes, .end = bytes + length, .refusal = refusal,
                   .source = source};
    if (length > D_CLONE_PACK_MAX) {
        refuse(&u, D_UNPACK_TOO_LONG, bytes);
        return NULL;
    }
    const uint8_t *magic;
    uint32_t transfers, count;
    if (take(&u, 4, &magic) < 0) return NULL;
    if (os64_memcmp(magic, PACK_MAGIC, 4) != 0) {
        refuse(&u, D_UNPACK_HEADER, magic);
        return NULL;
    }
    const uint8_t *at = u.at;
    if (take_v32(&u, &transfers) < 0) return NULL;
    if (transfers > D_SEQUENCE_MAX || transfers > (size_t)(u.end - u.at)) {
        refuse(&u, D_UNPACK_BOUND, at);
        return NULL;
    }
    at = u.at;
    if (take_v32(&u, &count) < 0) return NULL;
    if (count > D_CLONE_PACK_ITEMS) {
        refuse(&u, D_UNPACK_BOUND, at);
        return NULL;
    }
    u.weight = count;
    /* The items array is made once from the count, which the bytes bound. */
    if (count == 0 || count > (size_t)(u.end - u.at)) {
        refuse(&u, D_UNPACK_SHAPE, at);
        return NULL;
    }
    DClone *out = js_mallocz(ctx, sizeof(*out));
    if (out == NULL) return NULL;
    u.out = out;
    out->items = js_malloc(ctx, (size_t)count * sizeof(*out->items));
    out->cap = count;
    u.where = js_malloc(ctx, (size_t)count * sizeof(*u.where));
    out->transfers = transfers != 0 ? js_mallocz(ctx, transfers * sizeof(*out->transfers)) : NULL;
    int result = out->items == NULL || u.where == NULL || (transfers != 0 && out->transfers == NULL) ? -1 : 0;
    for (uint32_t i = 0; result == 0 && i < transfers; i++) {
        DData *slot = &out->transfers[i];
        slot->max = -1;
        slot->stack = slot->port = slot->arrived = JS_UNDEFINED;
        out->transfer_count = i + 1;
        result = take_slot(&u, slot);
    }
    u.objects = transfers;
    if (result == 0) result = take_items(&u, count);
    out->objects = u.objects;
    js_free(ctx, u.where);
    js_free(ctx, u.open);
    if (result < 0) {
        /* No record: the lanes it opened end unsaid before its ports are
         * given up, since the host closes every lane the pack names. */
        if (u.opened != 0) {
            DForget forget = {.dom = dom, .link = source->link, .left = u.opened};
            d_clone_pack_lanes(bytes, length, source->introducer, forget_lane, &forget);
        }
        d_clone_free(dom->engine, out);
        return NULL;
    }
    return out;
}

/* The transfer slots read as unpack reads them, without a runtime: each
 * port's lane given in slot order, a buffer's or a picture's bytes stepped
 * over. Nothing
 * past the slots is read, so a pack whose items are broken still names its
 * lanes, which the host closes all the same. */
os64_dom_pack_lanes_t d_clone_pack_lanes(const uint8_t *bytes, size_t length, uint8_t introducer,
                                         void (*each)(void *opaque, uint32_t lane), void *opaque)
{
    DUnpackRefusal ignored;
    DUnpacker u = {.start = bytes, .at = bytes, .end = bytes + length, .refusal = &ignored};
    const uint8_t *magic;
    uint32_t transfers, count;
    if (bytes == NULL || length > D_CLONE_PACK_MAX || take(&u, 4, &magic) < 0 ||
        os64_memcmp(magic, PACK_MAGIC, 4) != 0 || take_v32(&u, &transfers) < 0 || transfers > D_SEQUENCE_MAX ||
        take_v32(&u, &count) < 0)
        return OS64_DOM_PACK_LANES_BROKEN;
    for (uint32_t i = 0; i < transfers; i++) {
        uint8_t flags;
        if (take_byte(&u, &flags) < 0) return OS64_DOM_PACK_LANES_BROKEN;
        if (flags == SLOT_PORT) {
            uint64_t lane;
            if (take_le(&u, 4, &lane) < 0) return OS64_DOM_PACK_LANES_BROKEN;
            if (!lane_given((uint32_t)lane, introducer)) return OS64_DOM_PACK_LANES_RULE;
            each(opaque, (uint32_t)lane);
            continue;
        }
        uint32_t span, max;
        const uint8_t *skipped;
        if (flags == SLOT_PICTURE) {
            DPicture picture;
            if (take_picture_form(&u, &picture, &skipped) < 0) return OS64_DOM_PACK_LANES_BROKEN;
            continue;
        }
        if ((flags & ~BUFFER_RESIZABLE) != 0 || take_v32(&u, &span) < 0 ||
            ((flags & BUFFER_RESIZABLE) && take_v32(&u, &max) < 0) || take(&u, span, &skipped) < 0)
            return OS64_DOM_PACK_LANES_BROKEN;
    }
    return OS64_DOM_PACK_LANES_OK;
}
