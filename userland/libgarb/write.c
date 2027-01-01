// write.c — CSS text from what libgarb parsed: component values (Syntax 3
// § 9, garb_write_values) and a rule as the cascade reads it
// (garb_rule_write). SHEET_RULES.md § 4 is the design.
//
// THE WRITER IS LOSSLESS TO THE CASCADE. A sheet a script changes is read
// from its rules' texts in place of its own, so anything the cascade
// honours that a text dropped or changed would change the page when a
// script touched some other rule. So a number is written as the source
// wrote it, never rounded; a closing bracket that closed nothing in the
// source is written to close nothing; a declaration is left out only
// where the cascade passes it over or a later one in the same rule, read
// and not waiting on var(), overrides it on every longhand; and what a
// cascade does not read is not written. A declaration whose value holds a
// `}` outside every block of it is left out too: no sheet's parse makes
// one (there the `}` closes the block), and in a rule made by hand from
// parsed values it could not be written without closing the block it
// stands in. The one departure: a custom
// property whose value is not a <declaration-value> is left out, as
// Syntax 3 says, where the cascade's reading still keeps it (DEBTS.md).

#include "internal.h"
#include "values_internal.h"
#include "os64/str.h"

#include <float.h>

// ── The buffer ──────────────────────────────────────────────────────────

void garb_out_bytes(garb_out_t *o, const char *s, size_t n)
{
    if (o->cap > 0 && o->len < o->cap - 1) {
        size_t room = o->cap - 1 - o->len;
        os64_memcpy(o->out + o->len, s, n < room ? n : room);
    }
    o->len += n;
}

void garb_out_text(garb_out_t *o, const char *s)
{
    size_t n = 0;
    while (s[n] != '\0')
        n++;
    garb_out_bytes(o, s, n);
}

static void put1(garb_out_t *o, char c)
{
    garb_out_bytes(o, &c, 1);
}

size_t garb_out_finish(garb_out_t *o)
{
    if (o->cap > 0)
        o->out[o->len < o->cap ? o->len : o->cap - 1] = '\0';
    return o->len;
}

void garb_out_int(garb_out_t *o, int64_t v)
{
    char b[24];
    int k = (int)sizeof(b);
    uint64_t u = v < 0 ? (uint64_t)0 - (uint64_t)v : (uint64_t)v;
    do {
        b[--k] = (char)('0' + u % 10);
        u /= 10;
    } while (u != 0);
    if (v < 0)
        b[--k] = '-';
    garb_out_bytes(o, b + k, sizeof(b) - (size_t)k);
}

// `\` and the code point in lowercase hex, and the space that ends the
// escape (CSSOM § 2.1, "escape a character as code point").
static void hex_escape(garb_out_t *o, uint32_t cp)
{
    static const char kHex[] = "0123456789abcdef";
    char b[10];
    int k = (int)sizeof(b);
    b[--k] = ' ';
    do {
        b[--k] = kHex[cp & 15];
        cp >>= 4;
    } while (cp != 0);
    b[--k] = '\\';
    garb_out_bytes(o, b + k, sizeof(b) - (size_t)k);
}

static bool digit(unsigned char c)
{
    return c >= '0' && c <= '9';
}

static bool name_byte(unsigned char c)
{
    return c >= 0x80 || c == '-' || c == '_' || digit(c) || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}

// The first character of UTF-8 text as a code point; `*bytes` its length.
static uint32_t first_char(const char *s, size_t n, size_t *bytes)
{
    unsigned char c = (unsigned char)s[0];
    size_t more = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : c >= 0xC0 ? 1 : 0;
    if (more >= n)
        more = 0;
    uint32_t cp = more == 0 ? c : more == 1 ? c & 0x1Fu : more == 2 ? c & 0x0Fu : c & 0x07u;
    for (size_t k = 1; k <= more; k++)
        cp = cp << 6 | ((unsigned char)s[k] & 0x3Fu);
    *bytes = more + 1;
    return cp;
}

// CSSOM § 2.1's serialize an identifier; with `start` false, without its
// rules for the first two characters, which is how a name that need not
// start an identifier (an unrestricted hash's) is written. A byte of
// 0x80 or above is part of a UTF-8 character and stands as it is.
//
// Whether it wrote an escape. `first`: escape the first character whatever
// it is.
static bool ident_chars(garb_out_t *o, const char *s, size_t n, bool start, bool first)
{
    size_t i = 0;
    bool wrote = false;
    if (first && n > 0) {
        hex_escape(o, first_char(s, n, &i));
        start = false;
        wrote = true;
    }
    for (; i < n; i++) {
        unsigned char c = (unsigned char)s[i];
        if (c == 0) {
            garb_out_bytes(o, "\xEF\xBF\xBD", 3);
            continue;
        }
        if (name_byte(c) && !(start && digit(c) && (i == 0 || (i == 1 && s[0] == '-'))) &&
            !(start && i == 0 && c == '-' && n == 1)) {
            put1(o, (char)c);
            continue;
        }
        if (c < 0x20 || c == 0x7F || digit(c))
            hex_escape(o, c);
        else {
            put1(o, '\\');
            put1(o, (char)c);
        }
        wrote = true;
    }
    return wrote;
}

// `escaped`: the source resolved an escape in it, so the text holds one
// too. A reader of the source's own characters asks
// (garb_value_t.escaped: unicode-range refuses `\55 +0-7F`), and a text
// with no escape in it would make that reader take what it refused. A
// name written with none is written again, its first character escaped.
static void ident(garb_out_t *o, const char *s, size_t n, bool start, bool escaped)
{
    size_t at = o->len;
    if (!ident_chars(o, s, n, start, false) && escaped) {
        o->len = at;
        ident_chars(o, s, n, start, true);
    }
}

void garb_out_ident(garb_out_t *o, const char *s, size_t n)
{
    ident(o, s, n, true, false);
}

void garb_out_string(garb_out_t *o, const char *s, size_t n)
{
    put1(o, '"');
    for (size_t i = 0; i < n; i++) {
        unsigned char c = (unsigned char)s[i];
        if (c == 0)
            garb_out_bytes(o, "\xEF\xBF\xBD", 3);
        else if (c < 0x20 || c == 0x7F)
            hex_escape(o, c);
        else {
            if (c == '"' || c == '\\')
                put1(o, '\\');
            put1(o, (char)c);
        }
    }
    put1(o, '"');
}

// ── Component values (Syntax 3 § 9) ─────────────────────────────────────

// What a written value starts and ends with, as far as § 9's table cares:
// two values whose texts would run together into other tokens are kept
// apart by an empty comment.
typedef enum {
    K_OTHER,
    K_IDENT,
    K_FUNCTION,
    K_URL,          // a URL or a bad URL: written `url(…`, read as the table's url
    K_AT,
    K_HASH,
    K_NUMBER,
    K_PERCENT,
    K_DIMENSION,
    K_CDC,
    K_PAREN,        // `(`
    K_D_HASH,       // the delimiters the table names
    K_D_MINUS,
    K_D_AT,
    K_D_DOT,
    K_D_PLUS,
    K_D_SLASH,
    K_D_STAR,
    K_D_PERCENT,
    K_D_LESS,       // `<` before `!`: not in the table, but `<` `!` `-->`
    K_D_BANG,       //   would read as `<!--`
    K_DASHES,       // the identifier `--` (an identifier's ending kind): with
    K_D_GREATER,    //   `>` after it, not in the table, the two would read as
                    //   `-->`, which the tokenizer tests for before an identifier
} Kind;

#define B(k) (1u << (k))

// The kinds that may not follow `prev` without a comment between.
static uint32_t apart(Kind prev)
{
    const uint32_t common = B(K_IDENT) | B(K_FUNCTION) | B(K_URL) | B(K_D_MINUS) | B(K_NUMBER) |
                            B(K_PERCENT) | B(K_DIMENSION) | B(K_CDC);
    switch (prev) {
    case K_IDENT: return common | B(K_PAREN);
    case K_DASHES: return common | B(K_PAREN) | B(K_D_GREATER);
    case K_AT:
    case K_HASH:
    case K_DIMENSION:
    case K_D_HASH:
    case K_D_MINUS: return common;
    case K_NUMBER:
        return B(K_IDENT) | B(K_FUNCTION) | B(K_URL) | B(K_NUMBER) | B(K_PERCENT) | B(K_DIMENSION) |
               B(K_CDC) | B(K_D_PERCENT);
    case K_D_AT: return B(K_IDENT) | B(K_FUNCTION) | B(K_URL) | B(K_D_MINUS) | B(K_CDC);
    case K_D_DOT:
    case K_D_PLUS: return B(K_NUMBER) | B(K_PERCENT) | B(K_DIMENSION);
    case K_D_SLASH: return B(K_D_STAR);
    case K_D_LESS: return B(K_D_BANG);
    default: return 0;
    }
}

static Kind delim_kind(const garb_value_t *v)
{
    if (v->len != 1)
        return K_OTHER;
    switch (v->text[0]) {
    case '#': return K_D_HASH;
    case '-': return K_D_MINUS;
    case '@': return K_D_AT;
    case '.': return K_D_DOT;
    case '+': return K_D_PLUS;
    case '/': return K_D_SLASH;
    case '*': return K_D_STAR;
    case '%': return K_D_PERCENT;
    case '<': return K_D_LESS;
    case '!': return K_D_BANG;
    case '>': return K_D_GREATER;
    default: return K_OTHER;
    }
}

// The kind a value's text begins with, and the kind it ends with. `word`:
// an unmatched closer is written as an identifier (value's).
static Kind first_kind(const garb_value_t *v, bool word)
{
    switch (v->kind) {
    case GARB_IDENT: return K_IDENT;
    case GARB_FUNCTION: return K_FUNCTION;
    case GARB_URL:
    case GARB_BAD_URL: return K_URL;
    case GARB_AT_KEYWORD: return K_AT;
    case GARB_HASH: return K_HASH;
    case GARB_NUMBER: return K_NUMBER;
    case GARB_PERCENTAGE: return K_PERCENT;
    case GARB_DIMENSION: return K_DIMENSION;
    case GARB_CDC: return K_CDC;
    case GARB_BLOCK: return v->open == '(' ? K_PAREN : K_OTHER;
    case GARB_DELIM: return delim_kind(v);
    case GARB_UNMATCHED: return word ? K_IDENT : K_OTHER;
    default: return K_OTHER;
    }
}

static Kind last_kind(const garb_value_t *v, bool word)
{
    switch (v->kind) {
    case GARB_IDENT: return v->len == 2 && v->text[0] == '-' && v->text[1] == '-' ? K_DASHES : K_IDENT;
    case GARB_AT_KEYWORD: return K_AT;
    case GARB_HASH: return K_HASH;
    case GARB_NUMBER: return K_NUMBER;
    case GARB_DIMENSION: return K_DIMENSION;
    case GARB_DELIM: return v->len == 1 && v->text[0] == '\\' ? K_OTHER : delim_kind(v);
    case GARB_UNMATCHED: return word ? K_IDENT : K_OTHER;
    default: return K_OTHER;
    }
}

typedef struct {
    garb_out_t *o;
    Kind prev;      // what the text written so far ends with
    bool space;     // it ends with a space this writer wrote
    bool as_stood;  // garb_out_values's: unmatched closers written as they stood
} W;

static void values(W *w, const garb_value_t *v, int32_t n, int depth);

#define NUMBER_ROOM (DBL_MAX_10_EXP + 24)   // garb_css_number's longest, and its NUL

// The text a number is written as: as written; a value made by something
// other than the tokenizer has no text, and is written as CSSOM writes a
// number, into `b`.
static const char *number_text(const garb_value_t *v, char b[NUMBER_ROOM], size_t *len)
{
    if (v->text != NULL && v->len > 0) {
        *len = v->len;
        return v->text;
    }
    size_t n = garb_css_number(v->number, b, NUMBER_ROOM);
    *len = n < NUMBER_ROOM ? n : NUMBER_ROOM - 1;
    return b;
}

static void number(garb_out_t *o, const garb_value_t *v)
{
    char b[NUMBER_ROOM];
    size_t len;
    const char *t = number_text(v, b, &len);
    garb_out_bytes(o, t, len);
}

// A dimension's unit, an identifier, written after `num`, the text its
// number was written as. The tokenizer reads a number's digits, then its
// fraction, then its exponent, and stops, so the unit runs on into the
// number only when `num` has no exponent of its own and the unit starts
// as one does: `e` and a digit, or `e`, `-` and a digit (a `+` in an
// identifier is escaped whatever it follows). Written plainly then, `1`
// and `e3` read back as the number `1e3` (§ 9). That is the whole
// condition, and the `e` is escaped then whatever else in the unit is.
// `escaped` as ident's: a dimension's escape can only have been in its
// unit.
static void unit(garb_out_t *o, const char *num, size_t nlen, const char *s, size_t n, bool escaped)
{
    bool exponent = false;
    for (size_t i = 0; i < nlen; i++)
        exponent = exponent || num[i] == 'e' || num[i] == 'E';
    bool runs_on = !exponent && n >= 2 && (s[0] == 'e' || s[0] == 'E') &&
                   (digit((unsigned char)s[1]) || (n >= 3 && s[1] == '-' && digit((unsigned char)s[2])));
    if (runs_on)
        (void)ident_chars(o, s, n, true, true);
    else
        ident(o, s, n, true, escaped);
}

static char closing(char open)
{
    return open == '{' ? '}' : open == '[' ? ']' : ')';
}

// `depth` counts the blocks and functions this writer opened around `v`.
static void value(W *w, const garb_value_t *v, int depth)
{
    garb_out_t *o = w->o;
    if (v->kind == GARB_WHITESPACE) {
        if (!w->space)
            put1(o, ' ');
        w->space = true;
        w->prev = K_OTHER;
        return;
    }
    bool word = v->kind == GARB_UNMATCHED && depth == 0 && !w->as_stood;
    if (apart(w->prev) & B(first_kind(v, word)))
        garb_out_bytes(o, "/**/", 4);
    w->space = false;
    switch (v->kind) {
    case GARB_IDENT: ident(o, v->text, v->len, true, v->escaped); break;
    case GARB_FUNCTION:
        ident(o, v->text, v->len, true, false);
        put1(o, '(');
        w->prev = K_OTHER;
        values(w, v->children, v->nchildren, depth + 1);
        put1(o, ')');
        break;
    case GARB_AT_KEYWORD:
        put1(o, '@');
        ident(o, v->text, v->len, true, false);
        break;
    case GARB_HASH:
        // An id hash keeps the rules that make it start an identifier, and
        // an unrestricted one leaves them out, so each reads back as it was.
        put1(o, '#');
        ident(o, v->text, v->len, v->id, false);
        break;
    case GARB_STRING: garb_out_string(o, v->text, v->len); break;
    case GARB_BAD_STRING: garb_out_bytes(o, "\"\n", 2); break;
    case GARB_URL:
        garb_out_bytes(o, "url(", 4);
        garb_out_string(o, v->text, v->len);
        put1(o, ')');
        break;
    case GARB_BAD_URL: garb_out_bytes(o, "url(x x)", 8); break;
    case GARB_DELIM:
        // A `\` delimiter is a `\` before a newline: anything else after it
        // would read as an escape.
        if (v->len == 1 && v->text[0] == '\\')
            garb_out_bytes(o, "\\\n", 2);
        else
            garb_out_bytes(o, v->text, v->len);
        break;
    case GARB_NUMBER: number(o, v); break;
    case GARB_PERCENTAGE:
        number(o, v);
        put1(o, '%');
        break;
    case GARB_DIMENSION: {
        char b[NUMBER_ROOM];
        size_t len;
        const char *t = number_text(v, b, &len);
        garb_out_bytes(o, t, len);
        unit(o, t, len, v->unit, v->unit_len, v->escaped);
        break;
    }
    case GARB_CDO: garb_out_bytes(o, "<!--", 4); break;
    case GARB_CDC: garb_out_bytes(o, "-->", 3); break;
    case GARB_COLON: put1(o, ':'); break;
    case GARB_SEMICOLON: put1(o, ';'); break;
    case GARB_COMMA: put1(o, ','); break;
    case GARB_BLOCK:
        put1(o, v->open);
        w->prev = K_OTHER;
        values(w, v->children, v->nchildren, depth + 1);
        put1(o, closing(v->open));
        break;
    case GARB_UNMATCHED:
        // Written as it stood, it reads back as the same unmatched bracket
        // wherever the text sets it at the nesting the source had it at:
        // inside a block or function written here, and everywhere a caller
        // asks for that (`as_stood`). Outside every block of a text a
        // caller may put anywhere, it could close what the text is put in,
        // so there it is written as an identifier.
        if (word)
            put1(o, '\\');
        put1(o, v->open);
        break;
    case GARB_WHITESPACE: break;
    }
    // A `\` delimiter and a bad string end in the newline that ends them,
    // which reads back as the white space after them: white space there
    // is not written again.
    w->space = v->kind == GARB_BAD_STRING || (v->kind == GARB_DELIM && v->len == 1 && v->text[0] == '\\');
    w->prev = last_kind(v, word);
}

static void values(W *w, const garb_value_t *v, int32_t n, int depth)
{
    for (int32_t i = 0; i < n; i++)
        value(w, &v[i], depth);
}

void garb_out_values(garb_out_t *o, const garb_value_t *v, int32_t n, bool as_stood)
{
    W w = {o, K_OTHER, false, as_stood};
    values(&w, v, n, 0);
}

size_t garb_write_values(const garb_value_t *v, int32_t n, char *out, size_t cap)
{
    garb_out_t o = {out, cap, 0};
    garb_out_values(&o, v, n, false);
    return garb_out_finish(&o);
}

// ── Rules (garb_rule_write) ─────────────────────────────────────────────

typedef struct {
    garb_parsed_t *owner;
    garb_reading_t how;
    garb_out_t *o;
} Writer;

// Room in `owner`'s arena, kept to the size it was made to hold
// (internal.h's garb_room); a refusal marks it incomplete.
static void *take(Writer *w, size_t size)
{
    void *p = garb_room(w->owner->arena, garb_arena_max(w->owner), size, 0)
                  ? os64_arena_alloc(w->owner->arena, size)
                  : NULL;
    if (p == NULL)
        w->owner->incomplete = true;
    return p;
}

// Component values with white space trimmed from both ends. A rule's text
// writes every value at the nesting the source had it at, so an unmatched
// closer is written as it stood: a `)` or `]` that closed nothing in the
// source closes nothing in the text, and a `}` can be in a prelude only
// where the source's parse kept one (a rule outside every block).
static void trimmed(garb_out_t *o, const garb_value_t *v, int32_t n)
{
    int32_t a = 0, b = n;
    while (a < b && v[a].kind == GARB_WHITESPACE)
        a++;
    while (b > a && v[b - 1].kind == GARB_WHITESPACE)
        b--;
    garb_out_values(o, v + a, b - a, true);
}

static bool has_text(const garb_value_t *v, int32_t n)
{
    for (int32_t i = 0; i < n; i++)
        if (v[i].kind != GARB_WHITESPACE)
            return true;
    return false;
}

// A name in ASCII lowercase, as an identifier: an at-rule's, or a
// property's or descriptor's the cascade reads (every one of them short).
static void lower(garb_out_t *o, const char *s, size_t n)
{
    char b[64];
    if (n > sizeof(b)) {
        garb_out_ident(o, s, n);
        return;
    }
    for (size_t i = 0; i < n; i++)
        b[i] = s[i] >= 'A' && s[i] <= 'Z' ? (char)(s[i] - 'A' + 'a') : s[i];
    garb_out_ident(o, b, n);
}

static bool same_name(const garb_decl_t *a, const garb_decl_t *b)
{
    if (a->len != b->len)
        return false;
    bool custom = garb_decl_is_custom(a);
    for (size_t i = 0; i < a->len; i++) {
        char x = a->name[i], y = b->name[i];
        if (!custom) {
            x = x >= 'A' && x <= 'Z' ? (char)(x - 'A' + 'a') : x;
            y = y >= 'A' && y <= 'Z' ? (char)(y - 'A' + 'a') : y;
        }
        if (x != y)
            return false;
    }
    return true;
}

// The longhands a kept declaration sets: what it reads as, or, holding
// var(), every longhand of its property (the cascade's reading of it).
static int32_t sets_of(Writer *w, const garb_decl_t *d, garb_prop_t props[GARB_SETS_MAX])
{
    garb_set_t sets[GARB_SETS_MAX];
    int32_t n = garb_read_declaration(w->owner, d, w->how, sets);
    if (n == GARB_DECL_HELD)
        return prop_longhands(d->name, d->len, w->how.modern_off, props);
    for (int32_t k = 0; k < n; k++)
        props[k] = sets[k].prop;
    return n > 0 ? n : 0;
}

// Whether `later` sets every longhand `earlier` sets.
static bool covers(Writer *w, const garb_decl_t *later, const garb_decl_t *earlier)
{
    garb_prop_t a[GARB_SETS_MAX], b[GARB_SETS_MAX];
    int32_t na = sets_of(w, later, a), nb = sets_of(w, earlier, b);
    for (int32_t i = 0; i < nb; i++) {
        bool found = false;
        for (int32_t k = 0; k < na && !found; k++)
            found = a[k] == b[i];
        if (!found)
            return false;
    }
    return true;
}

typedef enum { FOR_STYLE, FOR_FACE, FOR_KEYFRAME } DeclsFor;

// What the writer makes of a declaration: left out; kept and HELD, its
// value waiting on var(), so what it sets is known only where it is
// replaced, and a reader may fall back from it to an earlier one; or kept
// and READ, setting what it reads as wherever it stands.
typedef enum { LEFT_OUT, KEPT_HELD, KEPT_READ } Kept;

// Whether the cascade keeps a declaration where `what` holds it: a style
// rule's when it reads (add_style_rule's read_decl), a custom property's
// when its value is a <declaration-value> (Syntax 3's rule, stricter than
// the cascade's reading: DEBTS.md); a keyframe's when it is also
// neither important, custom nor an animation longhand (add_keyframes); a
// face's when add_face reads its descriptor. A custom property is HELD
// when it holds var(), as a property is. In every block, one whose value
// holds a `}` outside every block of the value is left out (the header
// says why); a `)` or `]` there is written as it stood, since it closes
// nothing a `{` opened.
static bool closes_block(const garb_decl_t *d)
{
    for (int32_t i = 0; i < d->nvalue; i++)
        if (d->value[i].kind == GARB_UNMATCHED && d->value[i].open == '}')
            return true;
    return false;
}

static Kept kept(Writer *w, const garb_decl_t *d, DeclsFor what)
{
    if (closes_block(d))
        return LEFT_OUT;
    if (what == FOR_FACE)
        return garb_face_descriptor(d->name, d->len) ? KEPT_READ : LEFT_OUT;
    bool easing;
    if (what == FOR_KEYFRAME &&
        (d->important || garb_decl_is_custom(d) || garb_key_dropped(d, w->how.modern_off, &easing)))
        return LEFT_OUT;
    if (garb_decl_is_custom(d))
        return !garb_declaration_value(d) ? LEFT_OUT : garb_decl_has_var(d) ? KEPT_HELD : KEPT_READ;
    garb_set_t sets[GARB_SETS_MAX];
    int32_t n = garb_read_declaration(w->owner, d, w->how, sets);
    return n > 0 ? KEPT_READ : n == GARB_DECL_HELD ? KEPT_HELD : LEFT_OUT;
}

static void declaration(Writer *w, const garb_decl_t *d)
{
    garb_out_t *o = w->o;
    if (garb_decl_is_custom(d))
        garb_out_ident(o, d->name, d->len);
    else
        lower(o, d->name, d->len);
    garb_out_bytes(o, ": ", 2);
    garb_out_values(o, d->value, d->nvalue, true);  // as trimmed's
    if (d->important)
        garb_out_text(o, " !important");
    put1(o, ';');
}

// A block's declarations, each after a space, those the cascade keeps
// and does not override. Keeping both of two is always lossless, and
// leaving one out only ever tidies, so declaration i is left out only
// when a later one of the same name (case folded but for a custom
// property's) is READ, is important or i is not, and sets every longhand
// i sets: the cascade would never apply i, and the one that stays keeps
// its place among the rest. A later one HELD never leaves i out, whatever
// i is, since a reader that cannot replace its var() may fall back to i
// (a keyframe's does); a HELD i under a later READ one is left out. The
// rule is the same for every block, whichever reader falls back. Tidying
// looks from each declaration at every later one, so a block of more than
// TIDY_MAX declarations is not tidied: every one kept is written, and its
// text may hold one a later one overrides, which is lossless.
// @font-face's are all written: its reader keeps the last one it can
// READ, so an earlier one stands in for a later one written wrong.
#define TIDY_MAX 1024

static void declarations(Writer *w, const garb_rule_t *r, DeclsFor what)
{
    garb_item_t *items;
    int32_t n;
    (void)garb_items_of(w->owner, r->block, r->nblock, &items, &n);
    if (n <= 0)
        return;
    Kept *keep = take(w, (size_t)n * sizeof(Kept));
    if (keep == NULL)
        return;
    int32_t ndecls = 0;
    for (int32_t i = 0; i < n; i++) {
        keep[i] = items[i].kind == GARB_ITEM_DECL ? kept(w, &items[i].decl, what) : LEFT_OUT;
        ndecls += items[i].kind == GARB_ITEM_DECL;
    }
    bool tidy = what != FOR_FACE && ndecls <= TIDY_MAX;
    for (int32_t i = 0; i < n && tidy; i++) {
        const garb_decl_t *d = &items[i].decl;
        for (int32_t j = i + 1; keep[i] != LEFT_OUT && j < n; j++) {
            const garb_decl_t *e = &items[j].decl;
            if (keep[j] == KEPT_READ && same_name(d, e) && (e->important || !d->important) && covers(w, e, d))
                keep[i] = LEFT_OUT;
        }
    }
    for (int32_t i = 0; i < n; i++)
        if (keep[i] != LEFT_OUT) {
            put1(w->o, ' ');
            declaration(w, &items[i].decl);
        }
}

static void at_name(Writer *w, const garb_rule_t *r)
{
    put1(w->o, '@');
    lower(w->o, r->name, r->len);
}

static garb_status_t write_kind(Writer *w, const garb_rule_t *r, garb_rule_kind_t kind, garb_selectors_t *sel,
                                int depth);

// A grouping rule's block: each rule a cascade reads there, on a line of
// its own, indented two spaces (CSSOM's layout; a child's own lines are
// not indented again, as CSSOM does not, which is not from the capture).
// An empty one is `{` and `}` on two lines: CSSOM's, not captured.
static garb_status_t children(Writer *w, const garb_rule_t *r, const char *indent, int depth)
{
    garb_item_t *items;
    int32_t n;
    (void)garb_rules_of(w->owner, r->block, r->nblock, &items, &n);
    garb_out_bytes(w->o, " {", 2);
    for (int32_t i = 0; i < n; i++) {
        if (items[i].kind != GARB_ITEM_RULE)
            continue;
        garb_selectors_t *sel;
        garb_rule_kind_t kind = garb_rule_kind_sel(w->owner, items[i].rule, w->how, &sel);
        if (kind == GARB_RULE_NONE || kind == GARB_RULE_SHORT || kind == GARB_RULE_IMPORT ||
            kind == GARB_RULE_CHARSET)
            continue;
        put1(w->o, '\n');
        garb_out_text(w->o, indent);
        garb_status_t st = write_kind(w, items[i].rule, kind, sel, depth + 1);
        if (st != GARB_OK)
            return st;
    }
    garb_out_bytes(w->o, "\n}", 2);
    return GARB_OK;
}

// A @keyframes rule's keyframes: those the cascade keeps (a selector
// garb_key_offsets reads), each on a line of its own and not indented
// (the capture), `from` and `to` written `0%` and `100%` as CSSOM
// writes them and a percentage as written.
static void keyframes(Writer *w, const garb_rule_t *r)
{
    garb_item_t *items;
    int32_t n;
    (void)garb_rules_of(w->owner, r->block, r->nblock, &items, &n);
    garb_out_bytes(w->o, " {", 2);
    for (int32_t i = 0; i < n; i++) {
        const garb_rule_t *k = items[i].rule;
        if (items[i].kind != GARB_ITEM_RULE || k->at || !k->has_block ||
            garb_key_offsets(k->prelude, k->nprelude, NULL, 0) == 0)
            continue;
        put1(w->o, '\n');
        bool first = true;
        for (int32_t j = 0; j < k->nprelude; j++) {
            const garb_value_t *t = &k->prelude[j];
            if (t->kind == GARB_WHITESPACE || t->kind == GARB_COMMA)
                continue;
            if (!first)
                garb_out_bytes(w->o, ", ", 2);
            first = false;
            if (t->kind == GARB_PERCENTAGE)
                garb_out_values(w->o, t, 1, true);
            else
                garb_out_text(w->o, (t->text[0] | 0x20) == 'f' ? "0%" : "100%");
        }
        garb_out_bytes(w->o, " {", 2);
        declarations(w, k, FOR_KEYFRAME);
        garb_out_bytes(w->o, " }", 2);
    }
    garb_out_bytes(w->o, "\n}", 2);
}

static garb_status_t write_kind(Writer *w, const garb_rule_t *r, garb_rule_kind_t kind, garb_selectors_t *sel,
                                int depth)
{
    garb_out_t *o = w->o;
    if (depth > GARB_NEST_MAX)
        return GARB_TOO_BIG;
    switch (kind) {
    case GARB_RULE_NONE: return GARB_INVALID;
    case GARB_RULE_SHORT: return GARB_NO_MEMORY;
    case GARB_RULE_STYLE:
        // Its declarations alone: the cascade reads no rule a style rule
        // holds (GARB.md § Booked, CSS Nesting).
        garb_out_selectors(o, sel);
        garb_out_bytes(o, " {", 2);
        declarations(w, r, FOR_STYLE);
        garb_out_bytes(o, " }", 2);
        return GARB_OK;
    case GARB_RULE_MEDIA:
    case GARB_RULE_SUPPORTS:
    case GARB_RULE_LAYER_BLOCK:
        at_name(w, r);
        if (has_text(r->prelude, r->nprelude)) {
            put1(o, ' ');
            trimmed(o, r->prelude, r->nprelude);
        }
        return children(w, r, "  ", depth);
    case GARB_RULE_LAYER_STATEMENT:
    case GARB_RULE_IMPORT:
    case GARB_RULE_CHARSET:
        at_name(w, r);
        if (has_text(r->prelude, r->nprelude)) {
            put1(o, ' ');
            trimmed(o, r->prelude, r->nprelude);
        }
        put1(o, ';');
        return GARB_OK;
    case GARB_RULE_FONT_FACE:
        at_name(w, r);
        garb_out_bytes(o, " {", 2);
        declarations(w, r, FOR_FACE);
        garb_out_bytes(o, " }", 2);
        return GARB_OK;
    case GARB_RULE_KEYFRAMES:
        // The name as written, @-webkit-keyframes as written too (lowered,
        // as every at-rule's name is): neither is from the capture.
        at_name(w, r);
        put1(o, ' ');
        trimmed(o, r->prelude, r->nprelude);
        keyframes(w, r);
        return GARB_OK;
    }
    return GARB_INVALID;
}

garb_status_t garb_rule_write(garb_parsed_t *owner, const garb_rule_t *rule, garb_reading_t how, char *out,
                              size_t cap, size_t *len)
{
    bool was = owner->incomplete;
    owner->incomplete = false;
    garb_out_t o = {out, cap, 0};
    Writer w = {owner, how, &o};
    garb_selectors_t *sel;
    garb_rule_kind_t kind = garb_rule_kind_sel(owner, rule, how, &sel);
    garb_status_t st = write_kind(&w, rule, kind, sel, 0);
    bool short_ = owner->incomplete;
    owner->incomplete = was || short_;
    if (st == GARB_OK && short_)
        st = GARB_NO_MEMORY;
    if (st != GARB_OK)
        o.len = 0;
    *len = garb_out_finish(&o);
    return st;
}
