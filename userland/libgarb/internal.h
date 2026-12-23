#ifndef GARB_INTERNAL_H
#define GARB_INTERNAL_H

// libgarb's private seam between the tokenizer, the parser, the decoder and
// the dumps. Section numbers are CSS Syntax Level 3's.

#include "garb/garb.h"
#include "os64/arena.h"


// ── Room for what is open ───────────────────────────────────────────────
//
// THE ARENA ALWAYS HAS ROOM TO KEEP WHAT IS OPEN. parse.c's lists reach the
// arena only when they close (parse.c § The lists a parse builds), so an
// arena filled by anything else would lose every list still open — the
// sheet's own list of rules among them, the day a sheet reached the cap.
// Every allocation but a close — a token's text, a rule, a push onto an
// open list — asks garb_room first: what the arena has reserved, the
// request, and `hold` (the open lists' bytes, plus GARB_CLOSE_SLACK) must
// fit in `max`, what the arena was made to hold (garb_parsed_t.arena_max).
// Filling the arena then refuses a token or a rule, never the lists that
// hold what was finished.
//
// The slack is for how an arena reserves: in chunks (os64/arena.h — they
// grow to 256 KiB), so one small request can reserve a whole chunk, and a
// close bigger than what is left of the current chunk starts one of its
// own and strands that tail. Two chunks' worth covers both; and a chunk
// header and alignment for every list that could be open.
#define GARB_CLOSE_SLACK ((size_t)2 * ((256u << 10) + 64) + (size_t)(GARB_DEPTH_MAX * 4 + 8) * 128)

static inline bool garb_room(const os64_arena_t *arena, size_t max, size_t size, size_t hold)
{
    size_t reserved = os64_arena_stats(arena).reserved_bytes;
    return reserved <= max && size <= max - reserved && hold <= max - reserved - size;
}

// What `owner`'s arena was made to hold.
static inline size_t garb_arena_max(const garb_parsed_t *owner)
{
    return owner->arena_max != 0 ? owner->arena_max : GARB_ARENA_MAX;
}

// ── The tokenizer (§4) ──────────────────────────────────────────────────

// The tokens the parser sees. A finished component value (CV) is what a
// list of component values yields when the parser reads one instead of
// text — §5's "token stream" may be either.
typedef enum {
    T_VALUE,                // `v` holds a token that is also a component value
    T_FUNCTION,             // `v.text` is the name; arguments follow
    T_OPEN,                 // '{', '[' or '(' in `v.open`
    T_CLOSE,                // '}', ']' or ')' in `v.open`
    T_EOF,
} tok_kind_t;

typedef struct {
    tok_kind_t kind;
    garb_value_t v;
} Tok;

typedef struct {
    uint32_t *cp;           // the input, preprocessed (§3.3), as code points
    size_t n, pos;
    os64_arena_t *arena;    // where token text goes
    size_t max;             // what that arena was made to hold
    const size_t *open;     // the parse's open lists, which text must leave room for
    bool short_of_memory;
    bool escaped;           // the token being read resolved an escape
    // A scratch buffer for building UTF-8 before it is copied into the arena.
    char *buf;
    size_t buflen, bufcap;
} Tokenizer;

// Preprocesses UTF-8 text into code points. False on no memory.
bool tz_open(Tokenizer *tz, const char *text, size_t len, os64_arena_t *arena, size_t max);
void tz_close(Tokenizer *tz);
Tok tz_next(Tokenizer *tz);

// ── The parser's input: text, or component values already parsed ───────

// ── A parse's arena and its state ───────────────────────────────────────
//
// THE FIRST ALLOCATION THAT FAILS ENDS THE PARSE, whether it is the arena's
// or the tokenizer's scratch buffer: from then the input reads as its end
// and nothing more is pushed into any list, so whatever was being built —
// a token cut short, a declaration missing a value, the rule round it — is
// never published. What comes back was finished before the failure: real,
// and less of it. (Depth is a different stop: past GARB_DEPTH_MAX contents
// are dropped by design and the parse goes on.)

typedef struct {
    os64_arena_t *arena;
    size_t max;             // what the arena was made to hold (garb_room)
    bool incomplete;
    bool spent;             // an allocation failed: nothing more is read or kept
    Tokenizer *tz;          // the text's tokenizer, whose buffer can fail too
    int32_t depth;
    // Where parse.c's lists are built before they are kept (parse.c § Lists):
    // a stack on the heap, the open lists nested in it, `top` its end. A
    // block read borrows its owner's (garb_parsed_t.scratch).
    char *scratch;
    size_t top, scratch_cap;
} Parse;

static inline bool p_spent(const Parse *p)
{
    return p->spent || (p->tz != NULL && p->tz->short_of_memory);
}

typedef struct {
    Tokenizer *tz;          // or:
    const garb_value_t *values;
    int32_t n, at;
    Tok peeked;
    bool have_peek;
    const Parse *owner;     // spent: the input has ended
} Input;

// A double as text, safe for any value (dump.c): NaN, the infinities and
// numbers past int64_t's reach included. `cap` of 48 always suffices.
void garb_format_double(char *b, size_t cap, double v);

// The value the tokenizer gives a number's text (tokenize.c), for a text
// that is one number and nothing else, and the power of ten it works it
// with.
double garb_number_value(const char *s, size_t n);
double garb_pow10(int32_t e);

// Appending to a list held in the arena: the list doubles, and the arena
// never takes the old half back, so this is for lists that stay small (a
// selector's); parse.c builds its own on the scratch stack instead. Once
// the parse is spent nothing is appended, and a list that cannot grow
// spends it.
bool p_push(Parse *p, void **list, int32_t *n, int32_t *cap, size_t size, const void *item);

// ── Writing CSS text (write.c) ──────────────────────────────────────────
//
// Text goes into a caller's buffer with snprintf's contract: `len` counts
// every byte asked for, the bytes that fit in `cap` less one are stored,
// and garb_out_finish stores the NUL and answers `len`.
typedef struct {
    char *out;
    size_t cap, len;
} garb_out_t;

void garb_out_bytes(garb_out_t *o, const char *s, size_t n);
void garb_out_text(garb_out_t *o, const char *s);
// CSSOM's serialize an identifier.
void garb_out_ident(garb_out_t *o, const char *s, size_t n);
// CSSOM's serialize a string: in double quotes.
void garb_out_string(garb_out_t *o, const char *s, size_t n);
void garb_out_int(garb_out_t *o, int64_t v);
// Component values, as garb_write_values writes them, starting fresh: no
// comment is owed to what `o` held before. `as_stood`: the caller's text
// sets each value at the nesting the source had it at, so an unmatched
// closer outside every block is written as it stood, not escaped as
// garb_write_values escapes it for a text that may be put anywhere.
void garb_out_values(garb_out_t *o, const garb_value_t *v, int32_t n, bool as_stood);
size_t garb_out_finish(garb_out_t *o);

// ── What the cascade reads, shared with the writer (cascade.c) ──────────

#include "garb/cascade.h"

// How deep grouping rules nest before the cascade reads no further (and
// says it is incomplete); garb_rule_write refuses a rule nested deeper.
#define GARB_NEST_MAX 16

// garb_selectors_write, into `o`.
void garb_out_selectors(garb_out_t *o, const garb_selectors_t *list);

// garb_rule_kind, handing back a style rule's selector list in `*sel`
// (NULL for any other kind) for a reader that keeps it.
garb_rule_kind_t garb_rule_kind_sel(garb_parsed_t *owner, const garb_rule_t *r, garb_reading_t how,
                                    garb_selectors_t **sel);
// Whether a custom property's value is a <declaration-value> (Syntax 3
// § 8.2).
bool garb_declaration_value(const garb_decl_t *d);
// A keyframe's selector: how many offsets it names, `from`, `to` or a
// percentage in [0%, 100%] comma-separated; 0 when it is anything else.
// The first `cap` are stored in `at` as fractions when `at` is not NULL.
int32_t garb_key_offsets(const garb_value_t *v, int32_t n, double *at, int32_t cap);
// Whether a keyframe drops a declaration: an Animations 1 longhand but its
// timing function, which is the keyframe's easing (`*easing`).
bool garb_key_dropped(const garb_decl_t *d, bool modern_off, bool *easing);
// Whether @font-face's reader reads a descriptor of this name.
bool garb_face_descriptor(const char *name, size_t len);

#endif
