// owl.c: the records of a window's link (owl.h). No library calls: the
// host drives it as it is.

#include "owl.h"

static const char *const kRuleNames[] = {
    [OWL_OK] = "owl ok",
    [OWL_BAD_MAGIC] = "owl bad magic",
    [OWL_UNKNOWN_TYPE] = "owl unknown type",
    [OWL_HEADER_FLAGS] = "owl header flags",
    [OWL_RESERVED] = "owl reserved",
    [OWL_TOO_LONG] = "owl too long",
    [OWL_SHORT] = "owl short",
    [OWL_FIELD_LONG] = "owl field long",
    [OWL_EMPTY] = "owl empty",
    [OWL_NUL] = "owl nul",
    [OWL_BAD_BITS] = "owl bad bits",
    [OWL_BAD_VALUE] = "owl bad value",
    [OWL_TRAILING] = "owl trailing",
};

const char *owl_rule_name(owl_rule_t rule)
{
    if ((unsigned)rule >= sizeof(kRuleNames) / sizeof(kRuleNames[0])) return "owl unknown rule";
    return kRuleNames[rule];
}

uint32_t owl_payload_max(uint8_t type)
{
    switch (type) {
    case OWL_HELLO: return OWL_HELLO_MAX;
    case OWL_JAR: return OWL_JAR_MAX;
    case OWL_STATE: return OWL_STATE_MAX;
    case OWL_NAVIGATE: return OWL_NAVIGATE_MAX;
    case OWL_MESSAGE: return OWL_MESSAGE_MAX;
    case OWL_FOCUS: case OWL_CLOSE: case OWL_CLOSING: return 0;
    case OWL_SEVER: return 1;
    case OWL_PORT: return OWL_PORT_MAX;
    case OWL_PORT_CLOSE: return OWL_PORT_CLOSE_MAX;
    default: return 0;
    }
}

static bool owl_type_known(uint8_t type)
{
    return type >= OWL_HELLO && type <= OWL_PORT_CLOSE;
}

// ── Building ─────────────────────────────────────────────────────────────

typedef struct {
    uint8_t *at, *end;
    bool short_of_room;
} Writer;

static void put_bytes(Writer *w, const uint8_t *bytes, size_t n)
{
    if (w->short_of_room || (size_t)(w->end - w->at) < n) {
        w->short_of_room = true;
        return;
    }
    for (size_t i = 0; i < n; i++) w->at[i] = bytes[i];
    w->at += n;
}

static void put_u8(Writer *w, uint8_t v) { put_bytes(w, &v, 1); }

static void put_u16(Writer *w, uint16_t v)
{
    uint8_t b[2] = {(uint8_t)v, (uint8_t)(v >> 8)};
    put_bytes(w, b, 2);
}

static void put_u32(Writer *w, uint32_t v)
{
    uint8_t b[4] = {(uint8_t)v, (uint8_t)(v >> 8), (uint8_t)(v >> 16), (uint8_t)(v >> 24)};
    put_bytes(w, b, 4);
}

static void put_string(Writer *w, owl_span_t s)
{
    put_u32(w, s.length);
    put_bytes(w, s.bytes, s.length);
}

static void put_header(Writer *w, owl_type_t type, uint32_t length)
{
    put_bytes(w, (const uint8_t *)"OWL1", 4);
    put_u8(w, (uint8_t)type);
    put_u8(w, 0);
    put_u16(w, 0);
    put_u32(w, length);
}

static size_t finish(Writer *w, uint8_t *buffer)
{
    return w->short_of_room ? 0 : (size_t)(w->at - buffer);
}

// Whether a string a sender is about to write keeps its rules: the reader
// would refuse it otherwise.
static bool string_fits(owl_span_t s, uint32_t lowest, uint32_t bound)
{
    if (s.length < lowest || s.length > bound || (s.length && !s.bytes)) return false;
    for (uint32_t i = 0; i < s.length; i++)
        if (s.bytes[i] == 0) return false;
    return true;
}

static bool hello_fits(const owl_hello_t *h)
{
    return h->version != 0 && h->role <= OWL_ROLE_OPENED && !(h->bits & ~OWL_HELLO_BITS) &&
           h->cookies < OWL_COOKIE_MODES && h->width >= -1 && h->height >= -1 && string_fits(h->name, 0, OWL_NAME_MAX);
}

size_t owl_size_hello(const owl_hello_t *h)
{
    return hello_fits(h) ? OWL_HEADER_BYTES + 14u + 4u + h->name.length : 0;
}

size_t owl_put_hello(uint8_t *buffer, size_t capacity, const owl_hello_t *h)
{
    size_t size = owl_size_hello(h);
    if (size == 0) return 0;
    Writer w = {buffer, buffer + capacity, false};
    put_header(&w, OWL_HELLO, (uint32_t)(size - OWL_HEADER_BYTES));
    put_u16(&w, h->version);
    put_u8(&w, h->role);
    put_u8(&w, h->bits);
    put_u8(&w, h->cookies);
    put_u8(&w, 0);
    put_u32(&w, (uint32_t)h->width);
    put_u32(&w, (uint32_t)h->height);
    put_string(&w, h->name);
    return finish(&w, buffer);
}

size_t owl_size_state(const owl_state_t *s)
{
    if (!string_fits(s->address, 1, OWL_ADDRESS_MAX) || !string_fits(s->origin, 1, OWL_ORIGIN_MAX)) return 0;
    return OWL_HEADER_BYTES + 8u + s->address.length + s->origin.length;
}

size_t owl_put_state(uint8_t *buffer, size_t capacity, const owl_state_t *s)
{
    size_t size = owl_size_state(s);
    if (size == 0) return 0;
    Writer w = {buffer, buffer + capacity, false};
    put_header(&w, OWL_STATE, (uint32_t)(size - OWL_HEADER_BYTES));
    put_string(&w, s->address);
    put_string(&w, s->origin);
    return finish(&w, buffer);
}

// The bits a NAVIGATE may carry together: a downgrade is a POST's to have.
static bool navigate_bits_hold(uint8_t bits)
{
    return !(bits & ~OWL_NAVIGATE_BITS) && (!(bits & OWL_NAVIGATE_DOWNGRADE) || (bits & OWL_NAVIGATE_POST));
}

// Whether what a NAVIGATE carries is its method's: a GET sends no type and
// no body.
static bool navigate_carries_its_own(const owl_navigate_t *n)
{
    return (n->bits & OWL_NAVIGATE_POST) || (n->type.length == 0 && n->body.length == 0);
}

size_t owl_size_navigate(const owl_navigate_t *n)
{
    if (!navigate_bits_hold(n->bits) || n->opener_policy > OWL_OPENER_POLICIES ||
        n->referrer_policy >= OWL_REFERRER_POLICIES || !string_fits(n->address, 1, OWL_ADDRESS_MAX) ||
        !string_fits(n->from, 0, OWL_ADDRESS_MAX) || !string_fits(n->initiator, 1, OWL_ORIGIN_MAX) ||
        !string_fits(n->type, 0, OWL_CONTENT_TYPE_MAX) || n->body.length > OWL_BODY_MAX ||
        (n->body.length && !n->body.bytes) || !navigate_carries_its_own(n))
        return 0;
    return OWL_HEADER_BYTES + 3u + 20u + n->address.length + n->from.length + n->initiator.length +
           n->type.length + n->body.length;
}

size_t owl_put_navigate(uint8_t *buffer, size_t capacity, const owl_navigate_t *n)
{
    size_t size = owl_size_navigate(n);
    if (size == 0) return 0;
    Writer w = {buffer, buffer + capacity, false};
    put_header(&w, OWL_NAVIGATE, (uint32_t)(size - OWL_HEADER_BYTES));
    put_u8(&w, n->bits);
    put_u8(&w, n->opener_policy);
    put_u8(&w, n->referrer_policy);
    put_string(&w, n->address);
    put_string(&w, n->from);
    put_string(&w, n->initiator);
    put_string(&w, n->type);
    put_string(&w, n->body);
    return finish(&w, buffer);
}

size_t owl_size_message_head(const owl_message_t *m)
{
    if (!string_fits(m->origin, 1, OWL_ORIGIN_MAX) || !string_fits(m->target, 1, OWL_ORIGIN_MAX) ||
        m->pack.length == 0 || m->pack.length > OWL_PACK_MAX)
        return 0;
    return OWL_HEADER_BYTES + 12u + m->origin.length + m->target.length;
}

size_t owl_put_message_head(uint8_t *buffer, size_t capacity, const owl_message_t *m)
{
    size_t size = owl_size_message_head(m);
    if (size == 0) return 0;
    Writer w = {buffer, buffer + capacity, false};
    put_header(&w, OWL_MESSAGE, (uint32_t)(size - OWL_HEADER_BYTES) + m->pack.length);
    put_string(&w, m->origin);
    put_string(&w, m->target);
    put_u32(&w, m->pack.length);
    return finish(&w, buffer);
}

size_t owl_put_port_head(uint8_t *buffer, size_t capacity, uint32_t lane, uint32_t pack_length)
{
    if (lane == 0 || pack_length == 0 || pack_length > OWL_PACK_MAX) return 0;
    Writer w = {buffer, buffer + capacity, false};
    put_header(&w, OWL_PORT, 4u + pack_length);
    put_u32(&w, lane);
    return finish(&w, buffer);
}

size_t owl_put_port_close(uint8_t *buffer, size_t capacity, uint32_t lane)
{
    if (lane == 0) return 0;
    Writer w = {buffer, buffer + capacity, false};
    put_header(&w, OWL_PORT_CLOSE, 4u);
    put_u32(&w, lane);
    return finish(&w, buffer);
}

size_t owl_put_jar_head(uint8_t *buffer, size_t capacity, uint8_t bits, uint32_t changes_length)
{
    if ((bits & ~OWL_JAR_BITS) || changes_length > OWL_JAR_CHANGES_MAX) return 0;
    Writer w = {buffer, buffer + capacity, false};
    put_header(&w, OWL_JAR, 1u + changes_length);
    put_u8(&w, bits);
    return finish(&w, buffer);
}

size_t owl_put_empty(uint8_t *buffer, size_t capacity, owl_type_t type)
{
    if (type != OWL_FOCUS && type != OWL_CLOSE && type != OWL_CLOSING) return 0;
    Writer w = {buffer, buffer + capacity, false};
    put_header(&w, type, 0);
    return finish(&w, buffer);
}

size_t owl_put_sever(uint8_t *buffer, size_t capacity, uint8_t why)
{
    if (why >= OWL_SEVER_WHYS) return 0;
    Writer w = {buffer, buffer + capacity, false};
    put_header(&w, OWL_SEVER, 1);
    put_u8(&w, why);
    return finish(&w, buffer);
}

// ── Taking ───────────────────────────────────────────────────────────────

void owl_reader_init(owl_reader_t *r)
{
    *r = (owl_reader_t){.broken = OWL_OK};
}

static uint32_t get_u32(const uint8_t *b)
{
    return (uint32_t)b[0] | (uint32_t)b[1] << 8 | (uint32_t)b[2] << 16 | (uint32_t)b[3] << 24;
}

// The header's rules, in the order a reader meets them.
static owl_rule_t header_rule(const uint8_t *h, uint8_t *type, uint32_t *length)
{
    if (h[0] != 'O' || h[1] != 'W' || h[2] != 'L' || h[3] != '1') return OWL_BAD_MAGIC;
    *type = h[4];
    if (!owl_type_known(*type)) return OWL_UNKNOWN_TYPE;
    if (h[5] != 0) return OWL_HEADER_FLAGS;
    if (h[6] != 0 || h[7] != 0) return OWL_RESERVED;
    *length = get_u32(h + 8);
    if (*length > owl_payload_max(*type)) return OWL_TOO_LONG;
    return OWL_OK;
}

static owl_event_kind_t record_done(owl_reader_t *r, owl_event_t *event)
{
    *event = (owl_event_t){.kind = OWL_RECORD, .type = r->type, .length = r->length, .payload = r->payload};
    r->header_have = 0;
    r->payload = NULL;
    r->payload_have = 0;
    return OWL_RECORD;
}

owl_event_kind_t owl_take(owl_reader_t *r, const uint8_t *bytes, size_t n, size_t *used, owl_event_t *event)
{
    *used = 0;
    *event = (owl_event_t){.kind = OWL_MORE};
    if (r->broken != OWL_OK) {
        *event = (owl_event_t){.kind = OWL_BROKEN, .rule = r->broken};
        return OWL_BROKEN;
    }
    if (r->needing) {
        *event = (owl_event_t){.kind = OWL_NEED, .type = r->type, .length = r->length};
        return OWL_NEED;
    }
    size_t at = 0;
    // No payload buffer: a header is being taken.
    if (r->payload == NULL) {
        while (r->header_have < OWL_HEADER_BYTES && at < n) r->header[r->header_have++] = bytes[at++];
        *used = at;
        if (r->header_have < OWL_HEADER_BYTES) return OWL_MORE;
        owl_rule_t rule = header_rule(r->header, &r->type, &r->length);
        if (rule != OWL_OK) {
            r->broken = rule;
            *event = (owl_event_t){.kind = OWL_BROKEN, .rule = rule};
            return OWL_BROKEN;
        }
        if (r->length == 0) return record_done(r, event);
        r->needing = true;
        *event = (owl_event_t){.kind = OWL_NEED, .type = r->type, .length = r->length};
        return OWL_NEED;
    }
    while (r->payload_have < r->length && at < n) r->payload[r->payload_have++] = bytes[at++];
    *used = at;
    if (r->payload_have < r->length) return OWL_MORE;
    return record_done(r, event);
}

void owl_give(owl_reader_t *r, uint8_t *buffer)
{
    r->payload = buffer;
    r->payload_have = 0;
    r->needing = false;
}

bool owl_take_ended(const owl_reader_t *r)
{
    // A header's bytes are kept until its record is whole.
    return r->broken == OWL_OK && r->header_have != 0;
}

// ── Reading ──────────────────────────────────────────────────────────────

typedef struct {
    const uint8_t *at, *end;
    owl_rule_t rule;
} Parser;

static bool take_fixed(Parser *p, uint32_t n, const uint8_t **out)
{
    if (p->rule != OWL_OK) return false;
    if ((size_t)(p->end - p->at) < n) {
        p->rule = OWL_SHORT;
        return false;
    }
    *out = p->at;
    p->at += n;
    return true;
}

static uint8_t take_u8(Parser *p)
{
    const uint8_t *b;
    return take_fixed(p, 1, &b) ? b[0] : 0;
}

static uint32_t take_u32(Parser *p)
{
    const uint8_t *b;
    return take_fixed(p, 4, &b) ? get_u32(b) : 0;
}

static owl_span_t take_string(Parser *p, uint32_t lowest, uint32_t bound)
{
    owl_span_t s = {0, 0};
    uint32_t length = take_u32(p);
    if (p->rule != OWL_OK) return s;
    if (length > bound) {
        p->rule = OWL_FIELD_LONG;
        return s;
    }
    const uint8_t *bytes;
    if (!take_fixed(p, length, &bytes)) return s;
    if (length < lowest) {
        p->rule = OWL_EMPTY;
        return s;
    }
    for (uint32_t i = 0; i < length; i++)
        if (bytes[i] == 0) {
            p->rule = OWL_NUL;
            return s;
        }
    return (owl_span_t){bytes, length};
}

static void fail(Parser *p, bool broken, owl_rule_t rule)
{
    if (p->rule == OWL_OK && broken) p->rule = rule;
}

static owl_rule_t finished(Parser *p)
{
    if (p->rule == OWL_OK && p->at != p->end) p->rule = OWL_TRAILING;
    return p->rule;
}

owl_rule_t owl_parse_hello(const uint8_t *payload, uint32_t length, owl_hello_t *out)
{
    Parser p = {payload, payload + length, OWL_OK};
    *out = (owl_hello_t){0};
    const uint8_t *b;
    if (take_fixed(&p, 2, &b)) out->version = (uint16_t)(b[0] | b[1] << 8);
    fail(&p, out->version == 0, OWL_BAD_VALUE);
    out->role = take_u8(&p);
    fail(&p, out->role > OWL_ROLE_OPENED, OWL_BAD_VALUE);
    out->bits = take_u8(&p);
    fail(&p, (out->bits & ~OWL_HELLO_BITS) != 0, OWL_BAD_BITS);
    out->cookies = take_u8(&p);
    fail(&p, out->cookies >= OWL_COOKIE_MODES, OWL_BAD_VALUE);
    uint8_t zero = take_u8(&p);
    fail(&p, zero != 0, OWL_BAD_VALUE);
    out->width = (int32_t)take_u32(&p);
    fail(&p, out->width < -1, OWL_BAD_VALUE);
    out->height = (int32_t)take_u32(&p);
    fail(&p, out->height < -1, OWL_BAD_VALUE);
    out->name = take_string(&p, 0, OWL_NAME_MAX);
    return finished(&p);
}

owl_rule_t owl_parse_state(const uint8_t *payload, uint32_t length, owl_state_t *out)
{
    Parser p = {payload, payload + length, OWL_OK};
    *out = (owl_state_t){{0, 0}, {0, 0}};
    out->address = take_string(&p, 1, OWL_ADDRESS_MAX);
    out->origin = take_string(&p, 1, OWL_ORIGIN_MAX);
    return finished(&p);
}

owl_rule_t owl_parse_navigate(const uint8_t *payload, uint32_t length, owl_navigate_t *out)
{
    Parser p = {payload, payload + length, OWL_OK};
    *out = (owl_navigate_t){0};
    out->bits = take_u8(&p);
    fail(&p, !navigate_bits_hold(out->bits), OWL_BAD_BITS);
    out->opener_policy = take_u8(&p);
    fail(&p, out->opener_policy > OWL_OPENER_POLICIES, OWL_BAD_VALUE);
    out->referrer_policy = take_u8(&p);
    fail(&p, out->referrer_policy >= OWL_REFERRER_POLICIES, OWL_BAD_VALUE);
    out->address = take_string(&p, 1, OWL_ADDRESS_MAX);
    out->from = take_string(&p, 0, OWL_ADDRESS_MAX);
    out->initiator = take_string(&p, 1, OWL_ORIGIN_MAX);
    out->type = take_string(&p, 0, OWL_CONTENT_TYPE_MAX);
    // The body is bytes, NULs and all: its length and bound only.
    uint32_t body = take_u32(&p);
    fail(&p, body > OWL_BODY_MAX, OWL_FIELD_LONG);
    const uint8_t *bytes;
    if (p.rule == OWL_OK && take_fixed(&p, body, &bytes)) out->body = (owl_span_t){bytes, body};
    fail(&p, !navigate_carries_its_own(out), OWL_BAD_VALUE);
    return finished(&p);
}

owl_rule_t owl_parse_message(const uint8_t *payload, uint32_t length, owl_message_t *out)
{
    Parser p = {payload, payload + length, OWL_OK};
    *out = (owl_message_t){{0, 0}, {0, 0}, {0, 0}};
    out->origin = take_string(&p, 1, OWL_ORIGIN_MAX);
    out->target = take_string(&p, 1, OWL_ORIGIN_MAX);
    // The pack is bytes, NULs and all: its length and bound only.
    uint32_t pack = take_u32(&p);
    fail(&p, pack > OWL_PACK_MAX, OWL_FIELD_LONG);
    const uint8_t *bytes;
    if (p.rule == OWL_OK && take_fixed(&p, pack, &bytes)) {
        fail(&p, pack == 0, OWL_EMPTY);
        if (p.rule == OWL_OK) out->pack = (owl_span_t){bytes, pack};
    }
    return finished(&p);
}

owl_rule_t owl_parse_sever(const uint8_t *payload, uint32_t length, uint8_t *why)
{
    Parser p = {payload, payload + length, OWL_OK};
    *why = take_u8(&p);
    fail(&p, *why >= OWL_SEVER_WHYS, OWL_BAD_VALUE);
    return finished(&p);
}

owl_rule_t owl_parse_jar(const uint8_t *payload, uint32_t length, owl_jar_t *out)
{
    Parser p = {payload, payload + length, OWL_OK};
    *out = (owl_jar_t){0, {0, 0}};
    out->bits = take_u8(&p);
    fail(&p, (out->bits & ~OWL_JAR_BITS) != 0, OWL_BAD_BITS);
    // The changes are the rest, as bytes: the header's bound holds them.
    if (p.rule == OWL_OK) {
        out->changes = (owl_span_t){p.at, (uint32_t)(p.end - p.at)};
        p.at = p.end;
    }
    return finished(&p);
}

owl_rule_t owl_parse_port(const uint8_t *payload, uint32_t length, owl_port_t *out)
{
    Parser p = {payload, payload + length, OWL_OK};
    *out = (owl_port_t){0, {0, 0}};
    out->lane = take_u32(&p);
    fail(&p, out->lane == 0, OWL_BAD_VALUE);
    // The pack is the rest, as bytes: the header's bound holds it.
    if (p.rule == OWL_OK) {
        fail(&p, p.at == p.end, OWL_EMPTY);
        if (p.rule == OWL_OK) out->pack = (owl_span_t){p.at, (uint32_t)(p.end - p.at)};
        p.at = p.end;
    }
    return finished(&p);
}

owl_rule_t owl_parse_port_close(const uint8_t *payload, uint32_t length, uint32_t *lane)
{
    Parser p = {payload, payload + length, OWL_OK};
    *lane = take_u32(&p);
    fail(&p, *lane == 0, OWL_BAD_VALUE);
    return finished(&p);
}
