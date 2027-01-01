#ifndef YONDER_OWL_H
#define YONDER_OWL_H

// owl.h: the records two yonder windows trade over a link's pipes
// (WINDOW_OPEN.md § 5, "WO.3a, as built" and "WO.6, as built"). Pure: no library call and no
// yonder header, so the host drives it beside a model at every split point
// (tools/test_owl_host.sh) and its mutants break each rule
// (tools/test_owl_mutants.py).
//
// A RECORD is a 12-byte header and a payload:
//   magic "OWL1" | type u8 | flags u8 (0) | reserved u16 (0) | length u32
// Integers are little-endian. A string is a u32 length and its bytes, with
// no terminator and no NUL inside, under a bound of its own. An origin is
// its serialization, or "null" for an opaque one.
//
// A record that breaks a rule breaks the link: owl names the rule and
// takes nothing more from that stream. End-of-file inside a record is not
// a rule: the peer died while writing (owl_take_ended).

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define OWL_HEADER_BYTES 12u
// HELLO's version. Two windows of different versions do not link: a
// build that adds a record a peer would refuse as unknown moves it.
#define OWL_VERSION 5u
// An address is a document's URL: libdom's OS64_DOM_URL_MAX less its NUL.
#define OWL_ADDRESS_MAX 8191u
// A scheme, a host at the URL parser's bound and a port, serialized.
#define OWL_ORIGIN_MAX 512u
// A browsing context's name: os64_dom_context_create's bound.
#define OWL_NAME_MAX 255u
// libdom's pack bound (D_CLONE_PACK_MAX): owl carries a pack and never
// reads inside it.
#define OWL_PACK_MAX ((16u << 20) - (64u << 10))
// yonder's cookie modes (cookies.h: on, session, off), carried in HELLO
// for the opened window to share the opener's.
#define OWL_COOKIE_MODES 3u

typedef enum {
    OWL_HELLO = 1,
    OWL_JAR = 2,
    OWL_STATE = 3,
    OWL_NAVIGATE = 4,
    OWL_MESSAGE = 5,
    OWL_FOCUS = 6,
    OWL_CLOSE = 7,
    OWL_CLOSING = 8,
    OWL_SEVER = 9,
    OWL_PORT = 10,
    OWL_PORT_CLOSE = 11,
} owl_type_t;

typedef enum {
    OWL_OK = 0,
    OWL_BAD_MAGIC,     // the magic is not "OWL1"
    OWL_UNKNOWN_TYPE,  // a type this build does not know
    OWL_HEADER_FLAGS,  // a header flag is set
    OWL_RESERVED,      // the reserved bytes are not 0
    OWL_TOO_LONG,      // the length is over the type's maximum
    OWL_SHORT,         // a field runs past the payload
    OWL_FIELD_LONG,    // a string is over its bound
    OWL_EMPTY,         // a field that must not be empty is
    OWL_NUL,           // a string holds a 0 byte
    OWL_BAD_BITS,      // a bit this version does not define is set
    OWL_BAD_VALUE,     // a number out of its range
    OWL_TRAILING,      // bytes left after the last field
} owl_rule_t;

// The rule's name for a record: "owl bad magic", and so on.
const char *owl_rule_name(owl_rule_t rule);

typedef struct {
    const uint8_t *bytes;
    uint32_t length;
} owl_span_t;

// HELLO: the first record each way.
#define OWL_ROLE_OPENER 0u
#define OWL_ROLE_OPENED 1u
#define OWL_HELLO_POPUP 0x01u
#define OWL_HELLO_NOOPENER 0x02u
#define OWL_HELLO_NOREFERRER 0x04u
// The opener's first JAR follows the start: the opened window holds its
// first load until a JAR marked OWL_JAR_END is applied, or another
// navigation replaces that load (links.h links_hold).
#define OWL_HELLO_JAR 0x08u
#define OWL_HELLO_BITS 0x0Fu
typedef struct {
    uint16_t version;      // OWL_VERSION; owl refuses 0, the link any other
    uint8_t role;          // OWL_ROLE_*
    uint8_t bits;          // OWL_HELLO_*
    uint8_t cookies;       // below OWL_COOKIE_MODES
    int32_t width, height; // the size asked, -1 for none
    owl_span_t name;       // 0 to OWL_NAME_MAX
} owl_hello_t;

// STATE: the sender's document now, for the other side's mirror.
typedef struct {
    owl_span_t address;    // 1 to OWL_ADDRESS_MAX
    owl_span_t origin;     // 1 to OWL_ORIGIN_MAX
} owl_state_t;

// NAVIGATE: a navigation the other side performs as its initiator asked.
#define OWL_NAVIGATE_REPLACE 0x01u
#define OWL_NAVIGATE_ACTIVATION 0x02u
// The navigation is a POST: `type` and `body` are its request's. Without
// this bit it is a GET, and a record carrying either breaks a rule.
#define OWL_NAVIGATE_POST 0x04u
// On a POST alone: the form's document came encrypted and `address` is not.
// Only the asker knows it for certain, since `from` is empty for a
// rel=noreferrer form and for a document with no address to name.
#define OWL_NAVIGATE_DOWNGRADE 0x08u
#define OWL_NAVIGATE_BITS 0x0Fu
#define OWL_CONTENT_TYPE_MAX 255u
// A POST's body: with it the start still fits an empty pipe (OWL_START_MAX).
#define OWL_BODY_MAX (32u << 10)
// `opener_policy` is the policy an opened window's first, blank document
// starts from, plus one (1 to OWL_OPENER_POLICIES), on the start's
// NAVIGATE; 0 on every later one, which a link refuses otherwise. owl reads
// the number and not its meaning: the policies are libway's.
#define OWL_OPENER_POLICIES 4u
// `referrer_policy` says how much of `from` the load's Referer may give,
// a number below OWL_REFERRER_POLICIES, libway's too: the asking element's
// own word, else its document's policy at the ask.
#define OWL_REFERRER_POLICIES 8u
typedef struct {
    uint8_t bits;          // OWL_NAVIGATE_*
    uint8_t opener_policy; // 0, or 1 to OWL_OPENER_POLICIES
    uint8_t referrer_policy; // below OWL_REFERRER_POLICIES
    owl_span_t address;    // 1 to OWL_ADDRESS_MAX
    owl_span_t from;       // 0 to OWL_ADDRESS_MAX: the asking document's address, empty for none
    owl_span_t initiator;  // 1 to OWL_ORIGIN_MAX: the asking document's origin
    owl_span_t type;       // a POST's Content-Type, 0 to OWL_CONTENT_TYPE_MAX
    owl_span_t body;       // a POST's body, 0 to OWL_BODY_MAX bytes, NULs and all
} owl_navigate_t;

// MESSAGE: a postMessage. The pack follows the head as its own piece.
typedef struct {
    owl_span_t origin;     // 1 to OWL_ORIGIN_MAX: the poster's
    owl_span_t target;     // 1 to OWL_ORIGIN_MAX: "*", an origin or "null"
    owl_span_t pack;       // 1 to OWL_PACK_MAX
} owl_message_t;

// PORT: a message on a MessagePort whose other end is across the link
// (WINDOW_OPEN.md § 9): the lane, then the pack as its own piece, which
// runs to the end of the payload. PORT_CLOSE: that lane ended at the
// sender's end. A lane is never 0; which lanes are live, and whose bit a
// lane carries, are the page thread's to check (libdom's lane table).
typedef struct {
    uint32_t lane;         // not 0
    owl_span_t pack;       // 1 to OWL_PACK_MAX
} owl_port_t;

// SEVER: the link ends without either window closing.
#define OWL_SEVER_CONTEXT_ENDED 0u
#define OWL_SEVER_CLUSTER_RETIRED 1u
#define OWL_SEVER_POLICY 2u        // the sender's document's opener policy switched
#define OWL_SEVER_WHYS 3u

// JAR: changes to the sender's cookie jar, as libway's way_jar_tell writes
// them, after a bits byte. owl carries the changes and never reads inside
// them; the receiving face checks them whole. OWL_JAR_END marks the record
// that completes an opener's first tell, which an opened window waits for.
#define OWL_JAR_END 0x01u
#define OWL_JAR_BITS 0x01u
#define OWL_JAR_MAX (1u << 20)
#define OWL_JAR_CHANGES_MAX (OWL_JAR_MAX - 1u)
typedef struct {
    uint8_t bits;          // OWL_JAR_*
    owl_span_t changes;    // 0 to OWL_JAR_CHANGES_MAX bytes
} owl_jar_t;

// The largest payload of each type, and of the three records an opener
// writes before its child runs.
#define OWL_STRING_MAX(bound) (4u + (bound))
#define OWL_HELLO_MAX (2u + 1u + 1u + 1u + 1u + 4u + 4u + OWL_STRING_MAX(OWL_NAME_MAX))
#define OWL_STATE_MAX (OWL_STRING_MAX(OWL_ADDRESS_MAX) + OWL_STRING_MAX(OWL_ORIGIN_MAX))
#define OWL_NAVIGATE_MAX (1u + 1u + 1u + 2u * OWL_STRING_MAX(OWL_ADDRESS_MAX) + OWL_STRING_MAX(OWL_ORIGIN_MAX) + \
                          OWL_STRING_MAX(OWL_CONTENT_TYPE_MAX) + OWL_STRING_MAX(OWL_BODY_MAX))
#define OWL_MESSAGE_HEAD_MAX (2u * OWL_STRING_MAX(OWL_ORIGIN_MAX) + 4u)
#define OWL_MESSAGE_MAX (OWL_MESSAGE_HEAD_MAX + OWL_PACK_MAX)
#define OWL_PORT_HEAD_BYTES (OWL_HEADER_BYTES + 4u)
#define OWL_PORT_MAX (4u + OWL_PACK_MAX)
#define OWL_PORT_CLOSE_MAX 4u
#define OWL_START_MAX (3u * OWL_HEADER_BYTES + OWL_HELLO_MAX + OWL_STATE_MAX + OWL_NAVIGATE_MAX)

// The opener writes HELLO, STATE and NAVIGATE into an empty pipe from the
// page's thread before its child runs, which is safe only while they fit
// the pipe whole: the write then never waits. The number to stay under is
// the kernel's PIPE_CAPACITY (kernel/include/pipe.h, 64 KiB), a kernel
// header ring 3 cannot include.
_Static_assert(OWL_START_MAX < 65536u, "the start records must fit an empty pipe");

// The largest payload a type may carry: 0 for FOCUS, CLOSE and CLOSING,
// and for a type this build does not know.
uint32_t owl_payload_max(uint8_t type);

// ── Building ─────────────────────────────────────────────────────────────
// Each writes the header and the payload into `buffer` and answers the
// bytes written, or 0 when `capacity` is short or a field breaks its rule
// (a sender's bug: owl never writes a record its reader would refuse).
size_t owl_size_hello(const owl_hello_t *h);
size_t owl_put_hello(uint8_t *buffer, size_t capacity, const owl_hello_t *h);
size_t owl_size_state(const owl_state_t *s);
size_t owl_put_state(uint8_t *buffer, size_t capacity, const owl_state_t *s);
size_t owl_size_navigate(const owl_navigate_t *n);
size_t owl_put_navigate(uint8_t *buffer, size_t capacity, const owl_navigate_t *n);
// A MESSAGE is written in two pieces: this head (the header, both origins
// and the pack's length), then the pack's own bytes as they are.
size_t owl_size_message_head(const owl_message_t *m);
size_t owl_put_message_head(uint8_t *buffer, size_t capacity, const owl_message_t *m);
// A PORT is written in two pieces too: this head (the header and the
// lane), then the pack's bytes. 0 for lane 0 or a pack out of bounds.
size_t owl_put_port_head(uint8_t *buffer, size_t capacity, uint32_t lane, uint32_t pack_length);
size_t owl_put_port_close(uint8_t *buffer, size_t capacity, uint32_t lane);
// A JAR's head (the header and the bits), which the caller lays the
// changes after: `changes_length` of them, at most OWL_JAR_CHANGES_MAX.
#define OWL_JAR_HEAD_BYTES (OWL_HEADER_BYTES + 1u)
size_t owl_put_jar_head(uint8_t *buffer, size_t capacity, uint8_t bits, uint32_t changes_length);
// FOCUS, CLOSE, CLOSING: a header alone.
size_t owl_put_empty(uint8_t *buffer, size_t capacity, owl_type_t type);
size_t owl_put_sever(uint8_t *buffer, size_t capacity, uint8_t why);

// ── Taking ───────────────────────────────────────────────────────────────
// A reader walks a stream that arrives in pieces of any size. It keeps the
// header itself; a payload goes where the caller puts it.
typedef enum {
    OWL_MORE,      // every byte given was taken; give more
    OWL_NEED,      // a header was taken: give a buffer of `length` bytes (owl_give)
    OWL_RECORD,    // a whole record: `type`, `payload`, `length`
    OWL_BROKEN,    // `rule` broken; the reader takes nothing more
} owl_event_kind_t;

typedef struct {
    owl_event_kind_t kind;
    uint8_t type;
    uint32_t length;
    uint8_t *payload;
    owl_rule_t rule;
} owl_event_t;

typedef struct {
    uint8_t header[OWL_HEADER_BYTES];
    uint32_t header_have;
    uint8_t type;
    uint32_t length;
    uint8_t *payload;      // the caller's buffer, once given
    uint32_t payload_have;
    bool needing;          // a header waits for owl_give
    owl_rule_t broken;
} owl_reader_t;

void owl_reader_init(owl_reader_t *r);
// Takes from `bytes` up to the next event and answers it; `*used` is how
// many bytes were taken. Called again with the rest after a RECORD; after a
// NEED, owl_give comes first. A BROKEN reader answers BROKEN and takes
// nothing.
owl_event_kind_t owl_take(owl_reader_t *r, const uint8_t *bytes, size_t n, size_t *used, owl_event_t *event);
// The payload buffer a NEED asked for: at least the length it named.
void owl_give(owl_reader_t *r, uint8_t *buffer);
// At end-of-file: whether a record was under way (part of a header, or a
// header and less than its payload).
bool owl_take_ended(const owl_reader_t *r);

// ── Reading ──────────────────────────────────────────────────────────────
// Each answers OWL_OK with the fields as spans into `payload`, or the rule
// the payload breaks. Nothing is copied.
owl_rule_t owl_parse_hello(const uint8_t *payload, uint32_t length, owl_hello_t *out);
owl_rule_t owl_parse_state(const uint8_t *payload, uint32_t length, owl_state_t *out);
owl_rule_t owl_parse_navigate(const uint8_t *payload, uint32_t length, owl_navigate_t *out);
owl_rule_t owl_parse_message(const uint8_t *payload, uint32_t length, owl_message_t *out);
owl_rule_t owl_parse_sever(const uint8_t *payload, uint32_t length, uint8_t *why);
owl_rule_t owl_parse_jar(const uint8_t *payload, uint32_t length, owl_jar_t *out);
owl_rule_t owl_parse_port(const uint8_t *payload, uint32_t length, owl_port_t *out);
owl_rule_t owl_parse_port_close(const uint8_t *payload, uint32_t length, uint32_t *lane);

#endif
