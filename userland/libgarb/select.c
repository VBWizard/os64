// select.c — Selectors Level 3, with Level 4's :is(), :where(), :not() with a
// list, and :has(), and CSS Scoping's :host, :host() and ::slotted()
// (garb/select.h).
//
// A selector is parsed from a rule's prelude into COMPLEX selectors — a
// run of COMPOUNDS joined by combinators — each compound a run of SIMPLE
// selectors. Matching goes right to left, from the element being styled,
// the way every engine does it: the rightmost compound is the one most
// elements fail at once.

#include "internal.h"
#include "garb/select.h"
#include "os64/mem.h"
#include "os64/str.h"

// ── The parsed form ─────────────────────────────────────────────────────

typedef enum { S_TYPE, S_UNIVERSAL, S_ID, S_CLASS, S_ATTR, S_PSEUDO } SKind;
typedef enum { A_EXISTS, A_EQ, A_INCLUDES, A_DASH, A_PREFIX, A_SUFFIX, A_SUBSTRING } AOp;
typedef enum {
    P_ROOT, P_FIRST_CHILD, P_LAST_CHILD, P_ONLY_CHILD, P_FIRST_OF_TYPE, P_LAST_OF_TYPE,
    P_ONLY_OF_TYPE, P_NTH_CHILD, P_NTH_LAST_CHILD, P_NTH_OF_TYPE, P_NTH_LAST_OF_TYPE, P_EMPTY,
    P_LINK, P_ANY_LINK, P_NEVER, P_ENABLED, P_DISABLED, P_CHECKED, P_LANG, P_DIR, P_NOT, P_IS,
    P_WHERE, P_HAS, P_REQUIRED, P_OPTIONAL, P_READ_ONLY, P_READ_WRITE, P_DEFINED, P_SCOPE,
    P_HOST, P_SLOTTED, P_FULLSCREEN, P_FOCUS, P_FOCUS_VISIBLE, P_FOCUS_WITHIN, P_HOVER, P_ACTIVE,
} PKind;
typedef enum { C_NONE, C_DESCENDANT, C_CHILD, C_NEXT, C_SUBSEQUENT } Comb;

typedef struct List List;

typedef struct {
    SKind kind;
    const char *name;           // TYPE, ID, CLASS, ATTR: the name
    size_t len;
    bool no_ns;                 // `|E`, `[|a]`: in no namespace
    uint8_t pname;              // PSEUDO: its name, an index into kPseudoClasses
    bool links_alone;           // :hover, :active: matches at a link alone (links_alone)
    AOp op;
    const char *value;          // ATTR
    size_t vlen;
    int8_t ci;                  // ATTR: -1 as HTML says (`ci_html`), 0 `s`, 1 `i`
    bool ci_html;               // ATTR: ci_valued(name), asked once
    PKind pseudo;
    int32_t a, b;               // the nth- pseudo-classes
    // :not, :is, :where, :has, nth-child(… of S); :host()'s and
    // ::slotted()'s compound, as a list of one
    List *list;
    const garb_value_t *args;   // :lang, :dir: their arguments
    int32_t nargs;
} Simple;

typedef struct {
    Simple *s;
    int32_t n, cap;
    Comb left;                  // how this compound meets the one on its left
} Compound;

typedef struct {
    Compound *c;
    int32_t n, cap;
    garb_pseudo_t pseudo;
    uint32_t a, b, c3;          // specificity
    Comb relative;              // :has()'s leading combinator; C_NONE elsewhere
    // How many of the last compound's simple selectors stand before its
    // pseudo-element (the user-action classes may stand after it).
    int32_t pseudo_at;
    // The pseudo-element's name, an index into kPseudoElements: an alias
    // is written back as it was written, as Chrome serializes it.
    uint8_t pseudo_name;
} Complex;

struct List {
    Complex *v;
    int32_t n, cap;
};

struct garb_selectors {
    List list;
    os64_html_quirks_t quirks;
    bool modern_off;
};

// ── Reading the prelude ─────────────────────────────────────────────────

typedef struct {
    const garb_value_t *v;
    int32_t n, i;
    // Shared by every nested reading (an attribute, :is's list), so an
    // allocation that fails anywhere spends it for all of them: a selector
    // is then neither valid nor invalid, and the parse says so.
    Parse *p;
    // Inside a pseudo-class's own list (:not, :is, :where, :has, `of S`),
    // where a pseudo-element names nothing (Selectors 4 §4.2, §4.3); and
    // inside :has(), which may not hold another (§4.5).
    bool nested, in_has;
    bool quirks;                // the document's mode, for links_alone
} Cur;

static bool failed(const Cur *c)
{
    return p_spent(c->p);
}

static const garb_value_t *peek(Cur *c, int32_t ahead)
{
    return c->i + ahead < c->n ? &c->v[c->i + ahead] : NULL;
}

static bool is_delim(const garb_value_t *v, char ch)
{
    return v != NULL && v->kind == GARB_DELIM && v->len == 1 && v->text[0] == ch;
}

static bool is_ws(const garb_value_t *v)
{
    return v != NULL && v->kind == GARB_WHITESPACE;
}

static bool skip_ws(Cur *c)
{
    bool any = false;
    while (is_ws(peek(c, 0))) {
        c->i++;
        any = true;
    }
    return any;
}

static bool ascii_ieq(const char *a, size_t alen, const char *b)
{
    size_t n = os64_strlen(b);
    if (alen != n)
        return false;
    for (size_t i = 0; i < n; i++) {
        char x = a[i];
        if (x >= 'A' && x <= 'Z')
            x = (char)(x - 'A' + 'a');
        if (x != b[i])
            return false;
    }
    return true;
}

static bool ieq2(const char *a, size_t alen, const char *b, size_t blen)
{
    if (alen != blen)
        return false;
    for (size_t i = 0; i < alen; i++) {
        char x = a[i], y = b[i];
        if (x >= 'A' && x <= 'Z')
            x = (char)(x - 'A' + 'a');
        if (y >= 'A' && y <= 'Z')
            y = (char)(y - 'A' + 'a');
        if (x != y)
            return false;
    }
    return true;
}

static bool is_ident(const garb_value_t *v, const char *word)
{
    return v != NULL && v->kind == GARB_IDENT && ascii_ieq(v->text, v->len, word);
}

static void push_simple(Cur *c, Compound *cp, const Simple *s)
{
    (void)p_push(c->p, (void **)&cp->s, &cp->n, &cp->cap, sizeof(*s), s);
}

// ── §6 An+B ─────────────────────────────────────────────────────────────

static bool digits_only(const char *s, size_t n)
{
    if (n == 0)
        return false;
    for (size_t i = 0; i < n; i++)
        if (s[i] < '0' || s[i] > '9')
            return false;
    return true;
}

static int32_t clamp_int(double v)
{
    return v > 2147483647.0 ? 2147483647 : v < -2147483648.0 ? (-2147483647 - 1) : (int32_t)v;
}

// Digits as a number, saturating.
static int32_t parse_digits(const char *s, size_t n)
{
    int64_t v = 0;
    for (size_t i = 0; i < n; i++) {
        v = v * 10 + (s[i] - '0');
        if (v > 2147483647)
            v = 2147483647;
    }
    return (int32_t)v;
}

// What follows `An`: nothing, or a sign and digits (`+ 3`, `-3`, `- 3`).
// `sign` is the sign already consumed with the n (`n-`), or 0.
static bool b_part(const garb_value_t *v, int32_t n, int32_t i, int sign, int32_t *b)
{
    while (i < n && v[i].kind == GARB_WHITESPACE)
        i++;
    if (i == n) {
        *b = 0;
        return sign == 0;
    }
    if (sign == 0 && v[i].kind == GARB_NUMBER && v[i].integer && v[i].len > 0 &&
        (v[i].text[0] == '+' || v[i].text[0] == '-')) {
        *b = clamp_int(v[i].number);
        i++;
    } else {
        if (sign == 0) {
            if (is_delim(&v[i], '+'))
                sign = 1;
            else if (is_delim(&v[i], '-'))
                sign = -1;
            else
                return false;
            i++;
            while (i < n && v[i].kind == GARB_WHITESPACE)
                i++;
        }
        if (i == n || v[i].kind != GARB_NUMBER || !v[i].integer || v[i].text[0] == '+' ||
            v[i].text[0] == '-')
            return false;
        *b = sign * clamp_int(v[i].number);
        i++;
    }
    while (i < n && v[i].kind == GARB_WHITESPACE)
        i++;
    return i == n;
}

bool garb_an_plus_b(const garb_value_t *v, int32_t n, int32_t *a, int32_t *b)
{
    int32_t i = 0;
    while (i < n && v[i].kind == GARB_WHITESPACE)
        i++;
    if (i == n)
        return false;
    const garb_value_t *t = &v[i];
    if (is_ident(t, "odd") || is_ident(t, "even")) {
        *a = 2;
        *b = is_ident(t, "odd") ? 1 : 0;
        i++;
        while (i < n && v[i].kind == GARB_WHITESPACE)
            i++;
        return i == n;
    }
    if (t->kind == GARB_NUMBER && t->integer) {
        *a = 0;
        *b = clamp_int(t->number);
        i++;
        while (i < n && v[i].kind == GARB_WHITESPACE)
            i++;
        return i == n;
    }
    // The n and what is glued to it: a dimension's unit, or an ident with
    // an optional '+' delimiter before it.
    const char *unit;
    size_t ulen;
    int32_t coef;
    if (t->kind == GARB_DIMENSION && t->integer) {
        coef = clamp_int(t->number);
        unit = t->unit;
        ulen = t->unit_len;
        i++;
    } else {
        bool plus = false;
        if (is_delim(t, '+')) {
            plus = true;
            i++;
            if (i == n)
                return false;
            t = &v[i];
        }
        if (t->kind != GARB_IDENT)
            return false;
        unit = t->text;
        ulen = t->len;
        coef = 1;
        if (!plus && ulen > 0 && unit[0] == '-') {
            coef = -1;
            unit++;
            ulen--;
        }
        i++;
    }
    if (ulen == 0 || (unit[0] != 'n' && unit[0] != 'N'))
        return false;
    *a = coef;
    if (ulen == 1)
        return b_part(v, n, i, 0, b);
    if (ulen == 2 && unit[1] == '-')
        return b_part(v, n, i, -1, b);
    if (ulen > 2 && unit[1] == '-' && digits_only(unit + 2, ulen - 2)) {
        *b = -parse_digits(unit + 2, ulen - 2);
        while (i < n && v[i].kind == GARB_WHITESPACE)
            i++;
        return i == n;
    }
    return false;
}

// ── Parsing selectors ───────────────────────────────────────────────────

static List *parse_list(Cur *c, bool forgiving, bool relative);

// A list from a function's arguments. `relative` is :has()'s.
static List *sub_list(Cur *outer, const garb_value_t *v, int32_t n, bool forgiving, bool relative)
{
    Cur c = {v, n, 0, outer->p, true, outer->in_has || relative, outer->quirks};
    return parse_list(&c, forgiving, relative);
}

// :host()'s and ::slotted()'s argument (CSS Scoping 1 § 3.2.1, § 3.2.3): one
// compound selector, so no combinator and no comma; NULL when it is not.
static List *one_compound(Cur *outer, const garb_value_t *v, int32_t n)
{
    List *l = sub_list(outer, v, n, false, false);
    return l != NULL && l->n == 1 && l->v[0].n == 1 ? l : NULL;
}

static const struct {
    const char *name;
    garb_pseudo_t which;
} kPseudoElements[] = {
    {"before", GARB_PSEUDO_BEFORE}, {"after", GARB_PSEUDO_AFTER},
    {"first-line", GARB_PSEUDO_FIRST_LINE}, {"first-letter", GARB_PSEUDO_FIRST_LETTER},
    {"marker", GARB_PSEUDO_MARKER}, {"placeholder", GARB_PSEUDO_PLACEHOLDER},
    {"selection", GARB_PSEUDO_SELECTION}, {"backdrop", GARB_PSEUDO_BACKDROP},
    // The prefixed name Chrome and Safari answer to as the placeholder
    // itself: alone, in a list beside `::placeholder`, or both in one sheet,
    // where the later of two equal rules wins.
    {"-webkit-input-placeholder", GARB_PSEUDO_PLACEHOLDER},
};

// The pseudo-element `s` names, and its name's index in kPseudoElements
// (`name`, when not NULL).
static bool pseudo_element_named(const char *s, size_t n, garb_pseudo_t *out, uint8_t *name)
{
    for (size_t k = 0; k < sizeof(kPseudoElements) / sizeof(kPseudoElements[0]); k++)
        if (ascii_ieq(s, n, kPseudoElements[k].name)) {
            *out = kPseudoElements[k].which;
            if (name != NULL)
                *name = (uint8_t)k;
            return true;
        }
    return false;
}

// The pseudo-class names libgarb reads, plain (`:hover`) and functional
// (`:not(…)`). Several names may share a kind, so a pseudo-class keeps its
// name's index (Simple.pname), which is how garb_selectors_write names it.
static const struct {
    const char *name;
    PKind kind;
    bool function;
} kPseudoClasses[] = {
    {"root", P_ROOT, false}, {"first-child", P_FIRST_CHILD, false}, {"last-child", P_LAST_CHILD, false},
    {"only-child", P_ONLY_CHILD, false}, {"first-of-type", P_FIRST_OF_TYPE, false},
    {"last-of-type", P_LAST_OF_TYPE, false}, {"only-of-type", P_ONLY_OF_TYPE, false}, {"empty", P_EMPTY, false},
    {"link", P_LINK, false}, {"any-link", P_ANY_LINK, false}, {"visited", P_NEVER, false},
    // The user action classes read the element's state bits (kUserActions).
    {"hover", P_HOVER, false}, {"active", P_ACTIVE, false}, {"focus", P_FOCUS, false},
    {"focus-within", P_FOCUS_WITHIN, false}, {"focus-visible", P_FOCUS_VISIBLE, false},
    {"target", P_NEVER, false}, {"indeterminate", P_NEVER, false},
    {"enabled", P_ENABLED, false},
    {"disabled", P_DISABLED, false}, {"checked", P_CHECKED, false}, {"required", P_REQUIRED, false},
    {"optional", P_OPTIONAL, false}, {"read-only", P_READ_ONLY, false}, {"read-write", P_READ_WRITE, false},
    {"defined", P_DEFINED, false}, {"scope", P_SCOPE, false}, {"host", P_HOST, false},
    // The Fullscreen API's element, and the prefixed name Chrome and
    // Safari still answer to (pages written for them use it).
    {"fullscreen", P_FULLSCREEN, false}, {"-webkit-full-screen", P_FULLSCREEN, false},
    {"not", P_NOT, true}, {"is", P_IS, true}, {"where", P_WHERE, true}, {"matches", P_IS, true},
    {"any", P_IS, true}, {"host", P_HOST, true}, {"has", P_HAS, true}, {"nth-child", P_NTH_CHILD, true},
    {"nth-last-child", P_NTH_LAST_CHILD, true}, {"nth-of-type", P_NTH_OF_TYPE, true},
    {"nth-last-of-type", P_NTH_LAST_OF_TYPE, true}, {"lang", P_LANG, true}, {"dir", P_DIR, true},
};
_Static_assert(sizeof(kPseudoClasses) / sizeof(kPseudoClasses[0]) <= 256, "Simple.pname is a byte");

// THE USER ACTION CLASSES: the state bit each reads at an element, which
// libdom writes (FOCUS.md § 6, HOVER.md), and the name its key carries. One
// table, so a match, a dependency, a reader's key and a change's key name
// one bit alike.
static const struct {
    uint8_t bit;
    PKind pseudo;
    const char *name;
} kUserActions[] = {
    {OS64_HTML_STATE_FOCUS, P_FOCUS, "focus"},
    {OS64_HTML_STATE_FOCUS_VISIBLE, P_FOCUS_VISIBLE, "focus-visible"},
    {OS64_HTML_STATE_FOCUS_WITHIN, P_FOCUS_WITHIN, "focus-within"},
    {OS64_HTML_STATE_HOVER, P_HOVER, "hover"},
    {OS64_HTML_STATE_ACTIVE, P_ACTIVE, "active"},
};
#define USER_ACTIONS (sizeof(kUserActions) / sizeof(kUserActions[0]))

// The state bit a pseudo-class reads; 0 for one that is no user action.
static uint8_t user_action_bit(PKind pseudo)
{
    for (size_t i = 0; i < USER_ACTIONS; i++)
        if (kUserActions[i].pseudo == pseudo) return kUserActions[i].bit;
    return 0;
}

// The index of a pseudo-class's name among the plain or the functional
// ones; -1 when libgarb does not read it.
static int pseudo_class_index(const char *s, size_t n, bool function)
{
    for (size_t k = 0; k < sizeof(kPseudoClasses) / sizeof(kPseudoClasses[0]); k++)
        if (kPseudoClasses[k].function == function && ascii_ieq(s, n, kPseudoClasses[k].name))
            return (int)k;
    return -1;
}

static bool pseudo_class_named(const char *s, size_t n, Simple *out)
{
    int k = pseudo_class_index(s, n, false);
    if (k < 0)
        return false;
    out->pseudo = kPseudoClasses[k].kind;
    out->pname = (uint8_t)k;
    return true;
}

// HTML's list of attributes whose values a selector compares without
// regard to ASCII case on an HTML element in an HTML document.
static bool ci_valued(const char *name, size_t len)
{
    static const char *const kCi[] = {
        "accept", "accept-charset", "align", "alink", "axis", "bgcolor", "charset", "checked",
        "clear", "codetype", "color", "compact", "declare", "defer", "dir", "direction",
        "disabled", "enctype", "face", "frame", "hreflang", "http-equiv", "lang", "language",
        "link", "media", "method", "multiple", "nohref", "noresize", "noshade", "nowrap",
        "readonly", "rel", "rev", "rules", "scope", "scrolling", "selected", "shape", "target",
        "text", "type", "valign", "valuetype", "vlink",
    };
    for (size_t k = 0; k < sizeof(kCi) / sizeof(kCi[0]); k++)
        if (ascii_ieq(name, len, kCi[k]))
            return true;
    return false;
}

// `[ … ]`, its contents.
static bool parse_attr(Cur *outer, const garb_value_t *v, int32_t n, Simple *s)
{
    Cur c = {v, n, 0, outer->p, outer->nested, outer->in_has, outer->quirks};
    s->kind = S_ATTR;
    s->ci = -1;
    s->no_ns = true;
    skip_ws(&c);
    const garb_value_t *t = peek(&c, 0);
    // A namespace prefix: `*|a` is any namespace, `|a` none; a named prefix
    // needs an @namespace rule, which this engine does not read.
    if (is_delim(t, '|')) {
        s->no_ns = true;
        c.i++;
        t = peek(&c, 0);
    } else if (is_delim(t, '*') && is_delim(peek(&c, 1), '|')) {
        s->no_ns = false;
        c.i += 2;
        t = peek(&c, 0);
    } else if (t != NULL && t->kind == GARB_IDENT && is_delim(peek(&c, 1), '|') &&
               !is_delim(peek(&c, 2), '=')) {
        return false;
    }
    if (t == NULL || t->kind != GARB_IDENT)
        return false;
    s->name = t->text;
    s->len = t->len;
    s->ci_html = ci_valued(s->name, s->len);
    c.i++;
    skip_ws(&c);
    t = peek(&c, 0);
    if (t == NULL) {
        s->op = A_EXISTS;
        return true;
    }
    if (is_delim(t, '=')) {
        s->op = A_EQ;
        c.i++;
    } else if (t->kind == GARB_DELIM && t->len == 1 && is_delim(peek(&c, 1), '=')) {
        switch (t->text[0]) {
        case '~': s->op = A_INCLUDES; break;
        case '|': s->op = A_DASH; break;
        case '^': s->op = A_PREFIX; break;
        case '$': s->op = A_SUFFIX; break;
        case '*': s->op = A_SUBSTRING; break;
        default: return false;
        }
        c.i += 2;
    } else {
        return false;
    }
    skip_ws(&c);
    t = peek(&c, 0);
    if (t == NULL || (t->kind != GARB_IDENT && t->kind != GARB_STRING))
        return false;
    s->value = t->text;
    s->vlen = t->len;
    c.i++;
    skip_ws(&c);
    t = peek(&c, 0);
    if (t != NULL) {
        if (is_ident(t, "i"))
            s->ci = 1;
        else if (is_ident(t, "s"))
            s->ci = 0;
        else
            return false;
        c.i++;
        skip_ws(&c);
    }
    return peek(&c, 0) == NULL;
}

// A functional pseudo-class, `:name(args)`.
static bool parse_pseudo_function(Cur *c, const garb_value_t *f, Simple *s)
{
    s->kind = S_PSEUDO;
    const char *name = f->text;
    size_t len = f->len;
    int k = pseudo_class_index(name, len, true);
    if (k < 0)
        return false;
    s->pname = (uint8_t)k;
    if (ascii_ieq(name, len, "not") || ascii_ieq(name, len, "is") ||
        ascii_ieq(name, len, "where") || ascii_ieq(name, len, "matches") ||
        ascii_ieq(name, len, "any")) {
        bool is_not = ascii_ieq(name, len, "not");
        s->pseudo = is_not ? P_NOT : ascii_ieq(name, len, "where") ? P_WHERE : P_IS;
        s->list = sub_list(c, f->children, f->nchildren, !is_not, false);
        return s->list != NULL && (s->list->n > 0 || !is_not);
    }
    if (ascii_ieq(name, len, "host")) {
        s->pseudo = P_HOST;
        s->list = one_compound(c, f->children, f->nchildren);
        return s->list != NULL;
    }
    if (ascii_ieq(name, len, "has")) {
        if (c->in_has)
            return false;               // §4.5: never inside another :has()
        s->pseudo = P_HAS;
        s->list = sub_list(c, f->children, f->nchildren, false, true);
        return s->list != NULL && s->list->n > 0;
    }
    bool child = ascii_ieq(name, len, "nth-child"), last_child = ascii_ieq(name, len, "nth-last-child");
    bool of_type = ascii_ieq(name, len, "nth-of-type"),
         last_of_type = ascii_ieq(name, len, "nth-last-of-type");
    if (child || last_child || of_type || last_of_type) {
        s->pseudo = child ? P_NTH_CHILD : last_child ? P_NTH_LAST_CHILD
                  : of_type ? P_NTH_OF_TYPE : P_NTH_LAST_OF_TYPE;
        int32_t end = f->nchildren;
        if (child || last_child)
            for (int32_t k = 0; k < f->nchildren; k++)
                if (is_ident(&f->children[k], "of")) {
                    end = k;
                    s->list = sub_list(c, f->children + k + 1, f->nchildren - k - 1, false, false);
                    if (s->list == NULL || s->list->n == 0)
                        return false;
                    break;
                }
        return garb_an_plus_b(f->children, end, &s->a, &s->b);
    }
    if (ascii_ieq(name, len, "lang") || ascii_ieq(name, len, "dir")) {
        s->pseudo = ascii_ieq(name, len, "lang") ? P_LANG : P_DIR;
        s->args = f->children;
        s->nargs = f->nchildren;
        return true;
    }
    return false;
}

// THE :active AND :hover QUIRK (the Quirks Mode Standard § 3.1): in a quirks
// document a compound that says `:hover` or `:active` and nothing to narrow
// it matches links alone, since a page of that age writing `:hover` meant
// its links. A compound is one that says those two classes, with `*` or
// without, no pseudo-element, and not inside a functional pseudo-class. Its
// last class is told, and asks (pseudo_matches), so no other compound pays;
// that class reads `href` too (pseudo_keys).
static void links_alone(const Cur *c, const Compound *cp, garb_pseudo_t pseudo)
{
    if (!c->quirks || c->nested || pseudo != GARB_PSEUDO_NONE) return;
    Simple *last = NULL;
    for (int32_t j = 0; j < cp->n; j++) {
        Simple *s = &cp->s[j];
        if (s->kind == S_UNIVERSAL) continue;
        if (s->kind != S_PSEUDO || (s->pseudo != P_HOVER && s->pseudo != P_ACTIVE)) return;
        last = s;
    }
    if (last != NULL) last->links_alone = true;
}

// One compound selector. False when none was there or it is invalid. A
// pseudo-element sets `*pseudo`, `*pseudo_at` to where it stands and
// `*pseudo_name` to its name (Complex.pseudo_name).
static bool parse_compound(Cur *c, Compound *cp, garb_pseudo_t *pseudo, int32_t *pseudo_at,
                           uint8_t *pseudo_name)
{
    const garb_value_t *t = peek(c, 0);
    // The type selector, with its namespace prefix if any.
    Simple ty = {0};
    bool have_type = false;
    if (is_delim(t, '|')) {
        ty.no_ns = true;
        c->i++;
        t = peek(c, 0);
        if (t != NULL && t->kind == GARB_IDENT)
            ty.kind = S_TYPE;
        else if (is_delim(t, '*'))
            ty.kind = S_UNIVERSAL;
        else
            return false;
        have_type = true;
    } else if ((t != NULL && t->kind == GARB_IDENT) || is_delim(t, '*')) {
        const garb_value_t *bar = peek(c, 1), *after = peek(c, 2);
        if (is_delim(bar, '|') && after != NULL &&
            (after->kind == GARB_IDENT || is_delim(after, '*'))) {
            if (!is_delim(t, '*'))
                return false;           // a named prefix needs @namespace
            c->i += 2;
            t = after;
        }
        ty.kind = t->kind == GARB_IDENT ? S_TYPE : S_UNIVERSAL;
        have_type = true;
    }
    if (have_type) {
        if (ty.kind == S_TYPE) {
            ty.name = t->text;
            ty.len = t->len;
        }
        c->i++;
        push_simple(c, cp, &ty);
    }
    bool any = have_type;
    for (;;) {
        t = peek(c, 0);
        if (t == NULL)
            break;
        Simple s = {0};
        if (t->kind == GARB_HASH) {
            if (!t->id || *pseudo != GARB_PSEUDO_NONE)
                return false;
            s.kind = S_ID;
            s.name = t->text;
            s.len = t->len;
            c->i++;
        } else if (is_delim(t, '.')) {
            const garb_value_t *id = peek(c, 1);
            if (id == NULL || id->kind != GARB_IDENT || *pseudo != GARB_PSEUDO_NONE)
                return false;
            s.kind = S_CLASS;
            s.name = id->text;
            s.len = id->len;
            c->i += 2;
        } else if (t->kind == GARB_BLOCK && t->open == '[') {
            if (*pseudo != GARB_PSEUDO_NONE || !parse_attr(c, t->children, t->nchildren, &s))
                return false;
            c->i++;
        } else if (t->kind == GARB_COLON) {
            const garb_value_t *u = peek(c, 1);
            if (u != NULL && u->kind == GARB_COLON) {
                const garb_value_t *w = peek(c, 2);
                // ::slotted(<compound>) keeps its argument where the
                // compound it follows keeps its simple selectors, as a
                // P_SLOTTED that the slot always matches: the argument is
                // the slotted element's to match (garb_selector_matches_slotted).
                if (w != NULL && w->kind == GARB_FUNCTION && ascii_ieq(w->text, w->len, "slotted")) {
                    if (*pseudo != GARB_PSEUDO_NONE)
                        return false;
                    Simple sl = {.kind = S_PSEUDO, .pseudo = P_SLOTTED};
                    sl.list = one_compound(c, w->children, w->nchildren);
                    if (sl.list == NULL)
                        return false;
                    *pseudo = GARB_PSEUDO_SLOTTED;
                    c->i += 3;
                    push_simple(c, cp, &sl);
                    any = true;
                    continue;
                }
                if (w == NULL || w->kind != GARB_IDENT || *pseudo != GARB_PSEUDO_NONE ||
                    !pseudo_element_named(w->text, w->len, pseudo, pseudo_name))
                    return false;
                *pseudo_at = cp->n;
                c->i += 3;
                any = true;
                continue;
            }
            if (u == NULL)
                return false;
            if (u->kind == GARB_IDENT) {
                // CSS 2's single-colon spellings of four pseudo-elements.
                garb_pseudo_t legacy;
                uint8_t legacy_name;
                if ((ascii_ieq(u->text, u->len, "before") || ascii_ieq(u->text, u->len, "after") ||
                     ascii_ieq(u->text, u->len, "first-line") ||
                     ascii_ieq(u->text, u->len, "first-letter")) &&
                    pseudo_element_named(u->text, u->len, &legacy, &legacy_name)) {
                    if (*pseudo != GARB_PSEUDO_NONE)
                        return false;
                    *pseudo = legacy;
                    *pseudo_name = legacy_name;
                    *pseudo_at = cp->n;
                    c->i += 2;
                    any = true;
                    continue;
                }
                s.kind = S_PSEUDO;
                if (!pseudo_class_named(u->text, u->len, &s))
                    return false;
                // After a pseudo-element only the user action classes may
                // follow, and they never match here: a pseudo-element has
                // no state of its own, and the class would otherwise read
                // the originating element's.
                if (*pseudo != GARB_PSEUDO_NONE && user_action_bit(s.pseudo) == 0)
                    return false;
                if (*pseudo != GARB_PSEUDO_NONE)
                    s.pseudo = P_NEVER;
            } else if (u->kind == GARB_FUNCTION) {
                if (*pseudo != GARB_PSEUDO_NONE || !parse_pseudo_function(c, u, &s))
                    return false;
            } else {
                return false;
            }
            c->i += 2;
        } else {
            break;
        }
        push_simple(c, cp, &s);
        any = true;
    }
    links_alone(c, cp, *pseudo);
    return any && !failed(c);
}

static bool combinator(const garb_value_t *t, Comb *out)
{
    if (is_delim(t, '>'))
        *out = C_CHILD;
    else if (is_delim(t, '+'))
        *out = C_NEXT;
    else if (is_delim(t, '~'))
        *out = C_SUBSEQUENT;
    else
        return false;
    return true;
}

// Specificity: ids, then classes/attributes/pseudo-classes, then types and
// pseudo-elements. :is(), :not() and :has() weigh as their heaviest
// argument, :where() as nothing, nth-child(… of S) as a class and S,
// :host(S) as a class and S, ::slotted(S) as a pseudo-element and S.
static void weigh_list(const List *l, uint32_t *a, uint32_t *b, uint32_t *c)
{
    *a = *b = *c = 0;
    for (int32_t i = 0; l != NULL && i < l->n; i++) {
        const Complex *x = &l->v[i];
        if (x->a > *a || (x->a == *a && (x->b > *b || (x->b == *b && x->c3 > *c)))) {
            *a = x->a;
            *b = x->b;
            *c = x->c3;
        }
    }
}

static void weigh(Complex *x)
{
    x->a = x->b = x->c3 = 0;
    for (int32_t k = 0; k < x->n; k++)
        for (int32_t j = 0; j < x->c[k].n; j++) {
            const Simple *s = &x->c[k].s[j];
            uint32_t a, b, c;
            switch (s->kind) {
            case S_ID: x->a++; break;
            case S_CLASS:
            case S_ATTR: x->b++; break;
            case S_TYPE: x->c3++; break;
            case S_UNIVERSAL: break;
            case S_PSEUDO:
                if (s->pseudo == P_WHERE)
                    break;
                // ::slotted()'s own weight is the pseudo-element's, below.
                if (s->pseudo == P_IS || s->pseudo == P_NOT || s->pseudo == P_HAS ||
                    s->pseudo == P_SLOTTED) {
                    weigh_list(s->list, &a, &b, &c);
                    x->a += a;
                    x->b += b;
                    x->c3 += c;
                    break;
                }
                x->b++;
                if (s->list != NULL) {
                    weigh_list(s->list, &a, &b, &c);
                    x->a += a;
                    x->b += b;
                    x->c3 += c;
                }
                break;
            }
        }
    if (x->pseudo != GARB_PSEUDO_NONE)
        x->c3++;
}

// One complex selector, up to a comma or the end. False when invalid.
static bool parse_complex(Cur *c, bool relative, Complex *x)
{
    os64_memset(x, 0, sizeof(*x));
    skip_ws(c);
    Comb next = C_NONE;
    if (relative) {
        x->relative = C_DESCENDANT;
        if (combinator(peek(c, 0), &x->relative)) {
            c->i++;
            skip_ws(c);
        }
    }
    for (;;) {
        Compound cp = {0};
        cp.left = next;
        if (!parse_compound(c, &cp, &x->pseudo, &x->pseudo_at, &x->pseudo_name))
            return false;
        if (!p_push(c->p, (void **)&x->c, &x->n, &x->cap, sizeof(cp), &cp))
            return false;
        bool ws = skip_ws(c);
        const garb_value_t *t = peek(c, 0);
        if (t == NULL || t->kind == GARB_COMMA)
            break;
        // A pseudo-element ends its selector: nothing may follow it.
        if (x->pseudo != GARB_PSEUDO_NONE)
            return false;
        if (combinator(t, &next)) {
            c->i++;
            skip_ws(c);
        } else if (ws) {
            next = C_DESCENDANT;
        } else {
            return false;
        }
    }
    // §4.2, §4.3: a pseudo-element inside a pseudo-class's list is not a
    // selector there — invalid in a strict list, dropped from a forgiving
    // one, never a complex that matches.
    if (c->nested && x->pseudo != GARB_PSEUDO_NONE)
        return false;
    weigh(x);
    return true;
}

// A comma-separated list. A FORGIVING list (:is, :where) drops the
// selectors it cannot read and keeps the rest; any other is invalid whole.
static List *parse_list(Cur *c, bool forgiving, bool relative)
{
    List *l = os64_arena_calloc(c->p->arena, 1, sizeof(*l));
    if (l == NULL) {
        c->p->spent = true;
        return NULL;
    }
    for (;;) {
        Complex x;
        if (parse_complex(c, relative, &x) && !failed(c)) {
            if (!p_push(c->p, (void **)&l->v, &l->n, &l->cap, sizeof(x), &x))
                return NULL;
        } else if (!forgiving || failed(c)) {
            return NULL;
        }
        // To the next comma at this level.
        while (peek(c, 0) != NULL && peek(c, 0)->kind != GARB_COMMA)
            c->i++;
        if (peek(c, 0) == NULL)
            return l;
        c->i++;
    }
}

garb_selectors_t *garb_selectors_parse(garb_parsed_t *owner, const garb_value_t *prelude,
                                       int32_t n, os64_html_quirks_t quirks, bool modern_off)
{
    Parse p = {.arena = owner->arena, .max = garb_arena_max(owner)};
    Cur c = {prelude, n, 0, &p, false, false, quirks == OS64_HTML_QUIRKS};
    garb_selectors_t *s = os64_arena_calloc(owner->arena, 1, sizeof(*s));
    if (s == NULL) {
        owner->incomplete = true;
        return NULL;
    }
    List *l = parse_list(&c, false, false);
    if (failed(&c)) {
        owner->incomplete = true;
        return NULL;
    }
    if (l == NULL || l->n == 0)
        return NULL;
    s->list = *l;
    s->quirks = quirks;
    s->modern_off = modern_off;
    return s;
}

int32_t garb_selectors_count(const garb_selectors_t *list)
{
    return list != NULL ? list->list.n : 0;
}

// ── Writing a list back (garb_selectors_write) ──────────────────────────

static void write_list(garb_out_t *o, const List *l);

static const char *combinator_text(Comb comb)
{
    switch (comb) {
    case C_CHILD: return " > ";
    case C_NEXT: return " + ";
    case C_SUBSEQUENT: return " ~ ";
    default: return " ";
    }
}

// An+B as Syntax 3 § 9.1 writes it: `odd` is `2n+1`, `even` `2n`.
static void write_an_plus_b(garb_out_t *o, int32_t a, int32_t b)
{
    if (a == 0) {
        garb_out_int(o, b);
        return;
    }
    if (a == 1)
        garb_out_text(o, "n");
    else if (a == -1)
        garb_out_text(o, "-n");
    else {
        garb_out_int(o, a);
        garb_out_text(o, "n");
    }
    if (b > 0) {
        garb_out_text(o, "+");
        garb_out_int(o, b);
    } else if (b < 0) {
        garb_out_int(o, b);
    }
}

static void write_simple(garb_out_t *o, const Simple *s)
{
    static const char *const kOps[] = {"", "=", "~=", "|=", "^=", "$=", "*="};
    switch (s->kind) {
    case S_TYPE:
    case S_UNIVERSAL:
        // `|E` is in no namespace; `*|E` and `E` are the same selector here
        // (no @namespace is read, so there is no default namespace).
        if (s->no_ns)
            garb_out_text(o, "|");
        if (s->kind == S_TYPE)
            garb_out_ident(o, s->name, s->len);
        else
            garb_out_text(o, "*");
        return;
    case S_ID:
        garb_out_text(o, "#");
        garb_out_ident(o, s->name, s->len);
        return;
    case S_CLASS:
        garb_out_text(o, ".");
        garb_out_ident(o, s->name, s->len);
        return;
    case S_ATTR:
        // `[a]` and `[|a]` both name an attribute in no namespace; `[*|a]`
        // names it in any, which matches what `[a]` does not (xlink:href).
        garb_out_text(o, s->no_ns ? "[" : "[*|");
        garb_out_ident(o, s->name, s->len);
        if (s->op != A_EXISTS) {
            garb_out_text(o, kOps[s->op]);
            garb_out_string(o, s->value, s->vlen);
            if (s->ci >= 0)
                garb_out_text(o, s->ci ? " i" : " s");
        }
        garb_out_text(o, "]");
        return;
    case S_PSEUDO:
        break;
    }
    if (s->pseudo == P_SLOTTED) {
        garb_out_text(o, "::slotted(");
        write_list(o, s->list);
        garb_out_text(o, ")");
        return;
    }
    garb_out_text(o, ":");
    garb_out_text(o, kPseudoClasses[s->pname].name);
    if (!kPseudoClasses[s->pname].function)
        return;
    garb_out_text(o, "(");
    switch (s->pseudo) {
    case P_NTH_CHILD:
    case P_NTH_LAST_CHILD:
    case P_NTH_OF_TYPE:
    case P_NTH_LAST_OF_TYPE:
        write_an_plus_b(o, s->a, s->b);
        if (s->list != NULL) {
            garb_out_text(o, " of ");
            write_list(o, s->list);
        }
        break;
    case P_LANG:
    case P_DIR: {
        int32_t a = 0, b = s->nargs;
        while (a < b && s->args[a].kind == GARB_WHITESPACE)
            a++;
        while (b > a && s->args[b - 1].kind == GARB_WHITESPACE)
            b--;
        // Inside the parentheses written here, as they were in the source:
        // an unmatched closer among them is written as it stood.
        garb_out_values(o, s->args + a, b - a, true);
        break;
    }
    default:
        write_list(o, s->list);
        break;
    }
    garb_out_text(o, ")");
}

static void write_complex(garb_out_t *o, const Complex *x)
{
    if (x->relative != C_NONE && x->relative != C_DESCENDANT) {
        garb_out_text(o, combinator_text(x->relative) + 1);
    }
    for (int32_t k = 0; k < x->n; k++) {
        const Compound *cp = &x->c[k];
        if (k > 0)
            garb_out_text(o, combinator_text(cp->left));
        bool element = k == x->n - 1 && x->pseudo != GARB_PSEUDO_NONE && x->pseudo != GARB_PSEUDO_SLOTTED;
        for (int32_t j = 0; j <= cp->n; j++) {
            if (element && j == x->pseudo_at) {
                garb_out_text(o, "::");
                garb_out_text(o, kPseudoElements[x->pseudo_name].name);
            }
            if (j < cp->n)
                write_simple(o, &cp->s[j]);
        }
    }
}

static void write_list(garb_out_t *o, const List *l)
{
    for (int32_t i = 0; l != NULL && i < l->n; i++) {
        if (i > 0)
            garb_out_text(o, ", ");
        write_complex(o, &l->v[i]);
    }
}

void garb_out_selectors(garb_out_t *o, const garb_selectors_t *list)
{
    if (list != NULL)
        write_list(o, &list->list);
}

size_t garb_selectors_write(const garb_selectors_t *list, char *out, size_t cap)
{
    garb_out_t o = {out, cap, 0};
    garb_out_selectors(&o, list);
    return garb_out_finish(&o);
}

static uint32_t cap1023(uint32_t v)
{
    return v > 1023 ? 1023 : v;
}

uint32_t garb_selector_specificity(const garb_selectors_t *list, int32_t i)
{
    const Complex *x = &list->list.v[i];
    return cap1023(x->a) << 20 | cap1023(x->b) << 10 | cap1023(x->c3);
}

garb_pseudo_t garb_selector_pseudo(const garb_selectors_t *list, int32_t i)
{
    return list->list.v[i].pseudo;
}

garb_selector_key_t garb_selector_key(const garb_selectors_t *list, int32_t i)
{
    garb_selector_key_t key = {0};
    const Complex *x = &list->list.v[i];
    const Compound *last = &x->c[x->n - 1];
    for (int32_t j = 0; j < last->n; j++) {
        const Simple *s = &last->s[j];
        if (s->kind == S_ID && key.id == NULL) {
            key.id = s->name;
            key.id_len = s->len;
        } else if (s->kind == S_CLASS && key.class_name == NULL) {
            key.class_name = s->name;
            key.class_len = s->len;
        } else if (s->kind == S_TYPE && !s->no_ns && key.type == NULL) {
            key.type = s->name;
            key.type_len = s->len;
        }
    }
    return key;
}

// ── The tree ────────────────────────────────────────────────────────────

static bool is_el(const os64_html_node_t *n)
{
    return n != NULL && n->kind == OS64_HTML_ELEMENT;
}

static const os64_html_node_t *parent_el(const os64_html_node_t *n)
{
    return is_el(n->parent) ? n->parent : NULL;
}

static const os64_html_node_t *prev_el(const os64_html_node_t *n)
{
    for (n = n->prev; n != NULL; n = n->prev)
        if (is_el(n))
            return n;
    return NULL;
}

static const os64_html_node_t *next_el(const os64_html_node_t *n)
{
    for (n = n->next; n != NULL; n = n->next)
        if (is_el(n))
            return n;
    return NULL;
}

static bool html(const os64_html_node_t *n)
{
    return n->ns == OS64_HTML_NS_HTML;
}

static bool named(const os64_html_node_t *n, const char *name)
{
    return html(n) && n->name != NULL && os64_streq(n->name, name);
}

static const char *attr(const os64_html_node_t *n, const char *name)
{
    const os64_html_attr_t *a = os64_html_attr(n, name);
    return a != NULL ? (a->value != NULL ? a->value : "") : NULL;
}

bool garb_element_same_type(const os64_html_node_t *a, const os64_html_node_t *b)
{
    const char *au = os64_html_namespace_uri(a), *bu = os64_html_namespace_uri(b);
    bool namespace_equal = au && bu ? os64_streq(au, bu) : au == bu;
    return namespace_equal && a->name != NULL && b->name != NULL && os64_streq(a->name, b->name);
}

// ── Matching ────────────────────────────────────────────────────────────

typedef enum { MATCHED, NOT_SIBLING, NOT_DESCENDANT, NOT_GLOBALLY } Result;

static bool match_complex(const garb_selectors_t *sel, const Complex *x,
                          const os64_html_node_t *el, const os64_html_node_t *scope);

static bool match_list(const garb_selectors_t *sel, const List *l, const os64_html_node_t *el,
                       const os64_html_node_t *scope)
{
    for (int32_t i = 0; l != NULL && i < l->n; i++)
        if (match_complex(sel, &l->v[i], el, scope))
            return true;
    return false;
}

static bool same_bytes(const char *p, const char *q, size_t len, bool ci)
{
    return ci ? ieq2(p, len, q, len) : os64_memcmp(p, q, len) == 0;
}

static bool value_matches(const Simple *s, const os64_html_node_t *el, const char *v)
{
    if (s->op == A_EXISTS)
        return true;
    bool ci =
        s->ci == 1 || (s->ci == -1 && s->ci_html && html(el) && !el->xml_document);
    size_t n = os64_strlen(v), m = s->vlen;
    const char *w = s->value;
    #define SAME(p, q, len) same_bytes((p), (q), (len), ci)
    switch (s->op) {
    case A_EQ:
        return n == m && (m == 0 || SAME(v, w, m));
    case A_INCLUDES:
        if (m == 0)
            return false;
        for (size_t i = 0; i < n;) {
            while (i < n && (v[i] == ' ' || v[i] == '\t' || v[i] == '\n' || v[i] == '\f' || v[i] == '\r'))
                i++;
            size_t start = i;
            while (i < n && !(v[i] == ' ' || v[i] == '\t' || v[i] == '\n' || v[i] == '\f' || v[i] == '\r'))
                i++;
            if (i - start == m && SAME(v + start, w, m))
                return true;
        }
        return false;
    case A_DASH:
        return (n == m && (m == 0 || SAME(v, w, m))) ||
               (n > m && v[m] == '-' && (m == 0 || SAME(v, w, m)));
    case A_PREFIX:
        return m > 0 && n >= m && SAME(v, w, m);
    case A_SUFFIX:
        return m > 0 && n >= m && SAME(v + n - m, w, m);
    case A_SUBSTRING:
        if (m == 0 || n < m)
            return false;
        for (size_t i = 0; i + m <= n; i++)
            if (SAME(v + i, w, m))
                return true;
        return false;
    default:
        return false;
    }
    #undef SAME
}

static bool attr_matches(const Simple *s, const os64_html_node_t *el)
{
    for (const os64_html_attr_t *a = el->attrs; a != NULL; a = a->next) {
        if (s->no_ns && a->ns != NULL)
            continue;
        const char *local = a->name;
        if (a->ns)
            for (const char *p = a->name; *p; ++p)
                if (*p == ':') {
                    local = p + 1;
                    break;
                }
        size_t alen = os64_strlen(local);
        bool same = html(el) && !el->xml_document && !a->ns
                        ? ieq2(local, alen, s->name, s->len)
                        : (alen == s->len && os64_memcmp(local, s->name, alen) == 0);
        if (same && value_matches(s, el, a->value != NULL ? a->value : ""))
            return true;
    }
    return false;
}

// The space-separated class list holds `name`.
static bool has_class(const os64_html_node_t *el, const char *name, size_t len, bool ci)
{
    const char *v = attr(el, "class");
    if (v == NULL)
        return false;
    for (size_t i = 0, n = os64_strlen(v); i < n;) {
        while (i < n && (v[i] == ' ' || v[i] == '\t' || v[i] == '\n' || v[i] == '\f' || v[i] == '\r'))
            i++;
        size_t start = i;
        while (i < n && !(v[i] == ' ' || v[i] == '\t' || v[i] == '\n' || v[i] == '\f' || v[i] == '\r'))
            i++;
        if (i > start && (ci ? ieq2(v + start, i - start, name, len)
                             : (i - start == len && os64_memcmp(v + start, name, len) == 0)))
            return true;
    }
    return false;
}

// The position among the siblings `nth` counts: 1-based, from the start
// or the end, of any type or of this one, those matching `of` only.
static int32_t position(const garb_selectors_t *sel, const os64_html_node_t *el, bool from_end,
                        bool of_type, const List *of)
{
    int32_t pos = 1;
    for (const os64_html_node_t *s = from_end ? next_el(el) : prev_el(el); s != NULL;
         s = from_end ? next_el(s) : prev_el(s)) {
        if (of_type && !garb_element_same_type(s, el))
            continue;
        if (of != NULL && !match_list(sel, of, s, NULL))
            continue;
        pos++;
    }
    return pos;
}

// Whether 1-based `pos` is An+B for some n >= 0.
static bool nth(int32_t a, int32_t b, int32_t pos)
{
    int64_t d = (int64_t)pos - b;
    if (a == 0)
        return d == 0;
    return d % a == 0 && d / a >= 0;
}

// HTML's disabled: the attribute on a form control, an option in a disabled
// optgroup, or a control inside a disabled fieldset but not inside its first
// legend.
static bool disabled(const os64_html_node_t *el)
{
    bool control = named(el, "button") || named(el, "input") || named(el, "select") ||
                   named(el, "textarea") || named(el, "optgroup") || named(el, "option") ||
                   named(el, "fieldset");
    if (!control)
        return false;
    if (attr(el, "disabled") != NULL)
        return true;
    if (named(el, "option") && el->parent != NULL && is_el(el->parent) &&
        named(el->parent, "optgroup") && attr(el->parent, "disabled") != NULL)
        return true;
    if (named(el, "optgroup") || named(el, "option"))
        return false;
    for (const os64_html_node_t *up = parent_el(el), *below = el; up != NULL;
         below = up, up = parent_el(up)) {
        if (!named(up, "fieldset") || attr(up, "disabled") == NULL)
            continue;
        const os64_html_node_t *legend = NULL;
        for (const os64_html_node_t *k = up->first_child; k != NULL; k = k->next)
            if (is_el(k) && named(k, "legend")) {
                legend = k;
                break;
            }
        if (below != legend)
            return true;
    }
    return false;
}

bool garb_element_disabled(const os64_html_node_t *el)
{
    return el != NULL && is_el(el) && disabled(el);
}

static bool is_link(const os64_html_node_t *el)
{
    return (named(el, "a") || named(el, "area")) && attr(el, "href") != NULL;
}

static bool is_input_type(const os64_html_node_t *el, const char *type)
{
    const char *t = attr(el, "type");
    return named(el, "input") && t != NULL && ascii_ieq(t, os64_strlen(t), type);
}

// An input whose type a person types text into, and so may be read-write.
static bool text_input(const os64_html_node_t *el)
{
    if (!named(el, "input"))
        return false;
    const char *t = attr(el, "type");
    if (t == NULL)
        return true;
    static const char *const kText[] = {"text", "search", "url", "tel", "email", "password",
                                        "date", "month", "week", "time", "datetime-local",
                                        "number", ""};
    for (size_t k = 0; k < sizeof(kText) / sizeof(kText[0]); k++)
        if (ascii_ieq(t, os64_strlen(t), kText[k]))
            return true;
    return false;
}

// The element a language or a direction is inherited from: the parent
// element, or for a shadow tree's top element its host. HTML hands a shadow
// root its host's language and directionality; a combinator does not cross
// (parent_el).
static const os64_html_node_t *inheriting_parent_el(const os64_html_node_t *n)
{
    const os64_html_node_t *up = n->parent ? os64_html_shadow_host(n->parent) : NULL;
    return up != NULL ? up : parent_el(n);
}

// :lang(): the nearest `lang` wins, matched as a prefix ending at a hyphen.
static bool lang_matches(const Simple *s, const os64_html_node_t *el)
{
    const char *lang = NULL;
    for (const os64_html_node_t *up = el; up != NULL; up = inheriting_parent_el(up)) {
        lang = attr(up, "lang");
        if (lang == NULL)
            lang = attr(up, "xml:lang");
        if (lang != NULL)
            break;
    }
    if (lang == NULL)
        return false;
    size_t n = os64_strlen(lang);
    for (int32_t k = 0; k < s->nargs; k++) {
        const garb_value_t *v = &s->args[k];
        if (v->kind != GARB_IDENT && v->kind != GARB_STRING)
            continue;
        if (v->len == 1 && v->text[0] == '*')
            return n > 0;
        if (n >= v->len && ieq2(lang, v->len, v->text, v->len) && (n == v->len || lang[v->len] == '-'))
            return true;
    }
    return false;
}

static bool dir_matches(const Simple *s, const os64_html_node_t *el)
{
    bool rtl = false;
    for (const os64_html_node_t *up = el; up != NULL; up = inheriting_parent_el(up)) {
        const char *d = attr(up, "dir");
        if (d != NULL && (ascii_ieq(d, os64_strlen(d), "rtl") || ascii_ieq(d, os64_strlen(d), "ltr"))) {
            rtl = ascii_ieq(d, os64_strlen(d), "rtl");
            break;
        }
    }
    for (int32_t k = 0; k < s->nargs; k++)
        if (s->args[k].kind == GARB_IDENT)
            return ascii_ieq(s->args[k].text, s->args[k].len, rtl ? "rtl" : "ltr");
    return false;
}

bool garb_element_empty(const os64_html_node_t *el)
{
    for (const os64_html_node_t *k = el->first_child; k != NULL; k = k->next)
        if (k->kind == OS64_HTML_ELEMENT || (k->kind == OS64_HTML_TEXT && k->text_len > 0))
            return false;
    return true;
}

static bool has_matches(const garb_selectors_t *sel, const List *l, const os64_html_node_t *el);

static bool pseudo_matches(const garb_selectors_t *sel, const Simple *s,
                           const os64_html_node_t *el, const os64_html_node_t *scope)
{
    switch (s->pseudo) {
    case P_ROOT: return el->parent == NULL || el->parent->kind == OS64_HTML_DOCUMENT;
    case P_SCOPE: return scope != NULL ? el == scope
                                       : (el->parent == NULL || el->parent->kind == OS64_HTML_DOCUMENT);
    case P_FIRST_CHILD: return prev_el(el) == NULL;
    case P_LAST_CHILD: return next_el(el) == NULL;
    case P_ONLY_CHILD: return prev_el(el) == NULL && next_el(el) == NULL;
    case P_FIRST_OF_TYPE: return position(sel, el, false, true, NULL) == 1;
    case P_LAST_OF_TYPE: return position(sel, el, true, true, NULL) == 1;
    case P_ONLY_OF_TYPE:
        return position(sel, el, false, true, NULL) == 1 && position(sel, el, true, true, NULL) == 1;
    case P_NTH_CHILD:
    case P_NTH_LAST_CHILD:
        if (s->list != NULL && !match_list(sel, s->list, el, NULL))
            return false;
        return nth(s->a, s->b, position(sel, el, s->pseudo == P_NTH_LAST_CHILD, false, s->list));
    case P_NTH_OF_TYPE:
    case P_NTH_LAST_OF_TYPE:
        return nth(s->a, s->b, position(sel, el, s->pseudo == P_NTH_LAST_OF_TYPE, true, NULL));
    case P_EMPTY: return garb_element_empty(el);
    case P_LINK:
    case P_ANY_LINK: return is_link(el);
    case P_NEVER: return false;
    case P_ENABLED:
        return (named(el, "button") || named(el, "input") || named(el, "select") ||
                named(el, "textarea") || named(el, "optgroup") || named(el, "option") ||
                named(el, "fieldset")) && !disabled(el);
    case P_DISABLED: return disabled(el);
    case P_CHECKED:
        return ((is_input_type(el, "checkbox") || is_input_type(el, "radio")) &&
                attr(el, "checked") != NULL) ||
               (named(el, "option") && attr(el, "selected") != NULL);
    case P_REQUIRED:
    case P_OPTIONAL: {
        bool field = named(el, "input") || named(el, "select") || named(el, "textarea");
        bool req = field && attr(el, "required") != NULL;
        return field && (s->pseudo == P_REQUIRED ? req : !req);
    }
    case P_READ_WRITE:
    case P_READ_ONLY: {
        bool rw = ((text_input(el) || named(el, "textarea")) && attr(el, "readonly") == NULL &&
                   !disabled(el));
        return s->pseudo == P_READ_WRITE ? rw : !rw;
    }
    // An HTML element with a custom name is defined once its definition has
    // constructed it, and not while it waits or after its constructor failed
    // (a failed one has such a name too, or nothing would have tried). With
    // the switch off, what yonder answered before the arc: an engine with
    // no custom elements must not hide what nothing can ever define
    // (CUSTOM_ELEMENTS.md).
    case P_DEFINED:
        return sel->modern_off || el->ce == OS64_HTML_CE_CUSTOM ||
               !(html(el) && os64_html_custom_name(el->name));
    // The element the Fullscreen API put in the top layer (libdom sets the
    // state bit; libhtml logs the change, so the cascade restyles it).
    case P_FULLSCREEN:
        return (el->state & OS64_HTML_STATE_FULLSCREEN) != 0;
    // The user action bits, likewise libdom's (FOCUS.md § 6): FOCUS on the
    // focused element and each shadow host it is inside while the window
    // has the focus, FOCUS_VISIBLE on the element alone when the focus is
    // to be shown, FOCUS_WITHIN on it and its flat-tree ancestors; HOVER on
    // what the pointer is over and ACTIVE on what it pressed, each with
    // their flat-tree ancestors (HOVER.md).
    case P_FOCUS: return (el->state & OS64_HTML_STATE_FOCUS) != 0;
    case P_FOCUS_VISIBLE: return (el->state & OS64_HTML_STATE_FOCUS_VISIBLE) != 0;
    case P_FOCUS_WITHIN: return (el->state & OS64_HTML_STATE_FOCUS_WITHIN) != 0;
    case P_HOVER: return (el->state & OS64_HTML_STATE_HOVER) != 0 && (!s->links_alone || is_link(el));
    case P_ACTIVE: return (el->state & OS64_HTML_STATE_ACTIVE) != 0 && (!s->links_alone || is_link(el));
    case P_LANG: return lang_matches(s, el);
    case P_DIR: return dir_matches(s, el);
    case P_NOT: return !match_list(sel, s->list, el, scope);
    case P_IS:
    case P_WHERE: return match_list(sel, s->list, el, scope);
    case P_HAS: return has_matches(sel, s->list, el);
    // Only a featureless host matches :host (featureless_matches), and
    // every element reaching here has features.
    case P_HOST: return false;
    // The slot ::slotted() follows; its argument is matched against the
    // slotted element, by garb_selector_matches_slotted alone.
    case P_SLOTTED: return true;
    }
    return false;
}

// A shadow host as the selectors of its own shadow tree see it (CSS
// Scoping 1 § 3.1): FEATURELESS, so a compound matches it only when every
// simple selector in it is :host or :host(S), S matched against the host
// as an ordinary element of its own tree.
static bool featureless_matches(const garb_selectors_t *sel, const Compound *cp,
                                const os64_html_node_t *host, const os64_html_node_t *scope)
{
    if (cp->n == 0)
        return false;
    for (int32_t j = 0; j < cp->n; j++) {
        const Simple *s = &cp->s[j];
        if (s->kind != S_PSEUDO || s->pseudo != P_HOST)
            return false;
        if (s->list != NULL && !match_list(sel, s->list, host, scope))
            return false;
    }
    return true;
}

static bool simple_matches(const garb_selectors_t *sel, const Simple *s,
                           const os64_html_node_t *el, const os64_html_node_t *scope)
{
    bool quirky = sel->quirks == OS64_HTML_QUIRKS;
    switch (s->kind) {
    case S_UNIVERSAL:
        return !(s->no_ns && el->ns != OS64_HTML_NS_NONE);
    case S_TYPE: {
        if ((s->no_ns && el->ns != OS64_HTML_NS_NONE) || el->name == NULL)
            return false;
        size_t n = os64_strlen(el->name);
        return html(el) && !el->xml_document
                   ? ieq2(el->name, n, s->name, s->len)
                   : (n == s->len && os64_memcmp(el->name, s->name, n) == 0);
    }
    case S_ID: {
        const char *id = attr(el, "id");
        if (id == NULL)
            return false;
        size_t n = os64_strlen(id);
        return quirky ? ieq2(id, n, s->name, s->len)
                      : (n == s->len && os64_memcmp(id, s->name, n) == 0);
    }
    case S_CLASS:
        return has_class(el, s->name, s->len, quirky);
    case S_ATTR:
        return attr_matches(s, el);
    case S_PSEUDO:
        return pseudo_matches(sel, s, el, scope);
    }
    return false;
}

static bool compound_matches(const garb_selectors_t *sel, const Compound *cp,
                             const os64_html_node_t *el, const os64_html_node_t *scope)
{
    for (int32_t j = 0; j < cp->n; j++)
        if (!simple_matches(sel, &cp->s[j], el, scope))
            return false;
    return true;
}

// Compound k and every compound left of it, from `el`: the matching
// algorithm browsers use, whose answers say how far a failure reaches — no
// later sibling can succeed, or no ancestor can — so a search does not try
// again what has already failed.
//
// `featureless` says `el` is a shadow host seen from inside its shadow tree.
// A shadow root's child climbs to it, and nothing climbs past it or reaches
// its siblings: in the tree whose selectors are matching, the host stands
// where the root's parent would, with nothing around it.
static Result match_from(const garb_selectors_t *sel, const Complex *x, int32_t k,
                         const os64_html_node_t *el, const os64_html_node_t *scope,
                         bool featureless)
{
    if (featureless ? !featureless_matches(sel, &x->c[k], el, scope)
                    : !compound_matches(sel, &x->c[k], el, scope))
        return NOT_SIBLING;
    Comb comb = k > 0 ? x->c[k].left : x->relative;
    if (k == 0 && comb == C_NONE)
        return MATCHED;
    Result none = comb == C_NEXT || comb == C_SUBSEQUENT ? NOT_DESCENDANT : NOT_GLOBALLY;
    const os64_html_node_t *at = el;
    bool at_host = featureless;
    for (;;) {
        if (at_host) {
            at = NULL;
        } else if (comb == C_CHILD || comb == C_DESCENDANT) {
            const os64_html_node_t *host = at->parent ? os64_html_shadow_host(at->parent) : NULL;
            at = host != NULL ? host : parent_el(at);
            at_host = host != NULL;
        } else {
            at = prev_el(at);
        }
        if (at == NULL)
            return none;
        Result r;
        if (k == 0)
            r = at == scope ? MATCHED : NOT_SIBLING;    // :has()'s anchor
        else
            r = match_from(sel, x, k - 1, at, scope, at_host);
        if (r == MATCHED || r == NOT_GLOBALLY || comb == C_NEXT)
            return r;
        if (comb == C_CHILD)
            return NOT_DESCENDANT;
        if (comb == C_SUBSEQUENT && r == NOT_DESCENDANT)
            return r;
    }
}

static bool match_complex(const garb_selectors_t *sel, const Complex *x,
                          const os64_html_node_t *el, const os64_html_node_t *scope)
{
    return match_from(sel, x, x->n - 1, el, scope, false) == MATCHED;
}

// :has(): some element the relative selector reaches from `el` — its
// subtree for a descendant or child, its following siblings and their
// subtrees for a sibling — matches with `el` as the anchor. A walk of every
// element under `root` (has_matches narrows where it starts when it can),
// which is what makes :has() costly and why GARB.md watches it.
static bool subtree_has(const garb_selectors_t *sel, const Complex *x, const os64_html_node_t *root,
                        const os64_html_node_t *scope, bool include_root)
{
    if (include_root && match_complex(sel, x, root, scope))
        return true;
    for (const os64_html_node_t *n = root->first_child; n != NULL;) {
        if (is_el(n) && match_complex(sel, x, n, scope))
            return true;
        if (n->first_child != NULL) {
            n = n->first_child;
            continue;
        }
        while (n != root && n->next == NULL)
            n = n->parent;
        if (n == root)
            break;
        n = n->next;
    }
    return false;
}

// Whether every combinator in a relative selector after its first compound
// goes down (descendant or child): then all it reaches lies in the subtree
// of the element its first compound matched.
static bool goes_down(const Complex *x)
{
    for (int32_t j = 1; j < x->n; j++)
        if (x->c[j].left != C_DESCENDANT && x->c[j].left != C_CHILD)
            return false;
    return true;
}
// Whether the relative selector reaches a match from `start`, an element
// its leading `>`, `+` or `~` puts its first compound on, when it goes down
// from there: that compound first, then (with more compounds) start's
// subtree.
static bool reached_from(const garb_selectors_t *sel, const Complex *x, const os64_html_node_t *start,
                         const os64_html_node_t *el)
{
    if (!compound_matches(sel, &x->c[0], start, el))
        return false;
    return x->n == 1 || subtree_has(sel, x, start, el, false);
}
// A leading `>`, `+` or `~` whose selector goes down is walked from the
// children, the next sibling or the following siblings its first compound
// matches, and under those alone; any other walks every element it could
// reach.
static bool has_matches(const garb_selectors_t *sel, const List *l, const os64_html_node_t *el)
{
    for (int32_t i = 0; l != NULL && i < l->n; i++) {
        const Complex *x = &l->v[i];
        bool down = goes_down(x);
        if (x->relative == C_NEXT || x->relative == C_SUBSEQUENT) {
            for (const os64_html_node_t *s = next_el(el); s != NULL; s = next_el(s)) {
                if (down ? reached_from(sel, x, s, el) : subtree_has(sel, x, s, el, true))
                    return true;
                if (down && x->relative == C_NEXT)
                    break;
            }
        } else if (x->relative == C_CHILD && down) {
            const os64_html_node_t *k = el->first_child;
            if (k != NULL && !is_el(k)) k = next_el(k);
            for (; k != NULL; k = next_el(k))
                if (reached_from(sel, x, k, el))
                    return true;
        } else if (subtree_has(sel, x, el, el, false)) {
            return true;
        }
    }
    return false;
}

bool garb_selector_matches(const garb_selectors_t *list, int32_t i,
                           const os64_html_node_t *element)
{
    return garb_selector_matches_in(list, i, element, NULL);
}

bool garb_selector_matches_in(const garb_selectors_t *list, int32_t i,
                              const os64_html_node_t *element, const os64_html_node_t *scope)
{
    if (list == NULL || i < 0 || i >= list->list.n || !is_el(element))
        return false;
    return match_complex(list, &list->list.v[i], element, scope);
}

bool garb_selector_matches_host(const garb_selectors_t *list, int32_t i,
                                const os64_html_node_t *host)
{
    if (list == NULL || i < 0 || i >= list->list.n || !is_el(host))
        return false;
    const Complex *x = &list->list.v[i];
    return match_from(list, x, x->n - 1, host, NULL, true) == MATCHED;
}

// The ::slotted() argument of the i-th selector, NULL when it has none.
static const List *slotted_argument(const garb_selectors_t *list, int32_t i)
{
    const Complex *x = &list->list.v[i];
    if (x->pseudo != GARB_PSEUDO_SLOTTED)
        return NULL;
    const Compound *last = &x->c[x->n - 1];
    for (int32_t j = 0; j < last->n; j++)
        if (last->s[j].kind == S_PSEUDO && last->s[j].pseudo == P_SLOTTED)
            return last->s[j].list;
    return NULL;
}

bool garb_selector_matches_slotted(const garb_selectors_t *list, int32_t i,
                                   const os64_html_node_t *slot, const os64_html_node_t *element)
{
    if (list == NULL || i < 0 || i >= list->list.n || !is_el(slot) || !is_el(element))
        return false;
    const List *argument = slotted_argument(list, i);
    return argument != NULL && match_list(list, argument, element, NULL) &&
           match_complex(list, &list->list.v[i], slot, NULL);
}

bool garb_selector_names_host(const garb_selectors_t *list, int32_t i)
{
    if (list == NULL || i < 0 || i >= list->list.n)
        return false;
    const Complex *x = &list->list.v[i];
    const Compound *last = &x->c[x->n - 1];
    for (int32_t j = 0; j < last->n; j++)
        if (last->s[j].kind == S_PSEUDO && last->s[j].pseudo == P_HOST)
            return true;
    return false;
}

// The number past which a position form's An+B answers alike (select.h
// § THE POSITION FORMS): B for A <= 0 (it matches B, B + A, ... down to
// 1, none past B), B - 1 for A = 1 (every index from B on), and none for
// A > 1, which never settles; nothing when no index or every index
// matches. `bounded` and `unbounded` are what a reader reads for each.
static uint8_t position_reads(int32_t a, int32_t b, uint8_t bounded, uint8_t unbounded, int32_t *need)
{
    // In 64 bits: a B parsed as INT32_MIN has no B - 1 in 32.
    int64_t n = a > 1 ? GARB_INDEX_MAX + 1 : a == 1 ? (int64_t)b - 1 : b;
    *need = n > GARB_INDEX_MAX || n < 0 ? 0 : (int32_t)n;
    return n > GARB_INDEX_MAX ? unbounded : n >= 1 ? bounded : 0;
}
static void index_need(uint8_t *need, bool *unbounded, int32_t a, int32_t b)
{
    int32_t n;
    if (position_reads(a, b, 1, 2, &n) == 2) *unbounded = true;
    else if (n > *need) *need = (uint8_t)n;
}

// Walk the parsed form, including :is/:not/:where and nth-child's filter.
// `anchored`: the list sits in a compound left of a combinator, so a
// :has() anywhere in it is an anchor (garb_selectors_anchors) rather than
// an ancestor dependency. `counted`: the list is an nth-child's `of S`, or
// inside one. `in_has`: the list is a :has() argument, or inside one.
// `slotted`: the list sits in the subject compound of a `::slotted()`
// rule, which matches at a slot and styles what is assigned to it
// (select.h's `state_slotted`); the `::slotted()` argument itself is
// matched at the assigned element, so it is not.
static void dependencies(const List *list, bool anchored, bool counted, bool in_has, bool slotted,
                         garb_selector_dependencies_t *out)
{
    for (int32_t i = 0; i < list->n; ++i) {
        const Complex *x = &list->v[i];
        for (int32_t j = 0; j < x->n; ++j) {
            const Compound *c = &x->c[j];
            bool left = anchored || j < x->n - 1;
            bool at_slot = slotted;
            for (int32_t k = 0; !left && !at_slot && k < c->n; ++k)
                at_slot = c->s[k].kind == S_PSEUDO && c->s[k].pseudo == P_SLOTTED;
            out->following |= c->left == C_NEXT || c->left == C_SUBSEQUENT;
            for (int32_t k = 0; k < c->n; ++k) {
                const Simple *s = &c->s[k];
                if (s->kind == S_ATTR && ascii_ieq(s->name, s->len, "style"))
                    out->style_attribute = true;
                if (s->kind != S_PSEUDO) continue;
                bool *fu = &out->front_unbounded, *bu = &out->back_unbounded;
                switch (in_has ? P_NEVER : s->pseudo) {
                case P_FIRST_CHILD: index_need(&out->front_child, fu, 0, 1); break;
                case P_FIRST_OF_TYPE: index_need(&out->front_type, fu, 0, 1); break;
                case P_NTH_CHILD: if (!s->list) index_need(&out->front_child, fu, s->a, s->b); break;
                case P_NTH_OF_TYPE: index_need(&out->front_type, fu, s->a, s->b); break;
                case P_ONLY_CHILD:
                    index_need(&out->front_child, fu, 0, 1);
                    index_need(&out->back_child, bu, 0, 1);
                    break;
                case P_LAST_CHILD: index_need(&out->back_child, bu, 0, 1); break;
                case P_ONLY_OF_TYPE:
                    index_need(&out->front_type, fu, 0, 1);
                    index_need(&out->back_type, bu, 0, 1);
                    break;
                case P_LAST_OF_TYPE: index_need(&out->back_type, bu, 0, 1); break;
                case P_NTH_LAST_CHILD: if (!s->list) index_need(&out->back_child, bu, s->a, s->b); break;
                case P_NTH_LAST_OF_TYPE: index_need(&out->back_type, bu, s->a, s->b); break;
                default: break;
                }
                switch (s->pseudo) {
                case P_EMPTY: out->parent_state = true; break;
                case P_LANG: out->up_lang = true; break;
                case P_DIR: out->up_dir = true; break;
                case P_ENABLED: case P_DISABLED: case P_READ_ONLY: case P_READ_WRITE: out->up_disabled = true; break;
                case P_FOCUS: case P_FOCUS_VISIBLE: case P_FOCUS_WITHIN: case P_HOVER: case P_ACTIVE: {
                    uint8_t bit = user_action_bit(s->pseudo);
                    if (in_has) out->state_has |= bit;
                    else if (counted) out->state_counted |= bit;
                    else if (left) out->state_left |= bit;
                    else if (at_slot) out->state_slotted |= bit;
                    else out->state_subject |= bit;
                    break;
                }
                case P_HAS:
                    out->ancestors |= !left;
                    out->slotted_has |= !left && at_slot;
                    out->has_filtered |= counted;
                    for (int32_t a = 0; s->list && a < s->list->n; a++)
                        out->ancestors_preceding |= s->list->v[a].relative == C_NEXT ||
                                                    s->list->v[a].relative == C_SUBSEQUENT;
                    break;
                // :dir() reads the `dir` attribute of the element and of
                // the ancestors it inherits from (dir_matches), so what a
                // change of `dir` can turn is in the changed element's
                // subtree, which its change marks for a key read at an
                // ancestor too (up_dir). (dir=auto,
                // which would read descendants' text, is not implemented:
                // DEBTS.md.)
                default: break;
                }
                bool of = (s->pseudo == P_NTH_CHILD || s->pseudo == P_NTH_LAST_CHILD) && s->list;
                out->filtered |= of;
                if (s->list)
                    dependencies(s->list, left, counted || of, in_has || s->pseudo == P_HAS,
                                 at_slot && s->pseudo != P_SLOTTED, out);
            }
        }
    }
}
garb_selector_dependencies_t garb_selectors_dependencies(const garb_selectors_t *list)
{
    garb_selector_dependencies_t out = {0};
    if (list) dependencies(&list->list, false, false, false, false, &out);
    return out;
}

// What a compound's match reaches when it turns: `reach` gathers the
// combinators right of it, in its own selector and in those around the
// pseudo-class it is nested in.
enum { REACH_DOWN = 1, REACH_SIBLINGS = 2 };
static int reach_of(Comb comb)
{
    return comb == C_DESCENDANT || comb == C_CHILD ? REACH_DOWN
           : comb == C_NEXT || comb == C_SUBSEQUENT ? REACH_SIBLINGS : 0;
}
// The simples that turn most elements away for the price of a compare: a
// type, an id, a class, an attribute (select.h § AN ANCHORED :has()).
static bool filters(const Simple *s)
{
    return s->kind == S_TYPE || s->kind == S_ID || s->kind == S_CLASS || s->kind == S_ATTR;
}
static bool has_filter(const Compound *c)
{
    for (int32_t k = 0; k < c->n; ++k)
        if (filters(&c->s[k])) return true;
    return false;
}
// `outer[0..nouter)`: the enclosing compounds whose filters the SUBJECT
// compound of each complex in `list` must pass too, gathered on the way in
// through :not(), :is() and :where(), whose argument must match the very
// element their compound does. A compound left of a combinator in its
// complex names another element (an ancestor or a sibling of the subject),
// so the enclosing filters are not its; nor are they for nth-child's `of S`,
// :host()'s or ::slotted()'s argument, which name other elements too.
// `subjects`: gather instead the compounds holding a :has() that is its
// selector's subject, nothing to its right (select.h § A SUBJECT :has()).
static void anchors(const garb_selectors_t *sel, const List *list, int around, const Compound *const *outer,
                    int32_t nouter, garb_anchor_t *out, int32_t cap, int32_t *n, bool subjects)
{
    for (int32_t i = 0; i < list->n; ++i) {
        const Complex *x = &list->v[i];
        for (int32_t j = 0; j < x->n; ++j) {
            const Compound *c = &x->c[j];
            int reach = around;
            for (int32_t r = j + 1; r < x->n; r++) reach |= reach_of(x->c[r].left);
            int32_t nmine = j == x->n - 1 ? nouter : 0;
            bool filtered = has_filter(c);
            // What a :not(), :is() or :where() in this compound passes in.
            const Compound *inner[GARB_ANCHOR_FILTERS];
            int32_t ninner = 0;
            for (int32_t o = 0; o < nmine; o++) inner[ninner++] = outer[o];
            if (filtered && ninner < GARB_ANCHOR_FILTERS) inner[ninner++] = c;
            bool has = false;
            for (int32_t k = 0; k < c->n; ++k) {
                const Simple *s = &c->s[k];
                has |= s->kind == S_PSEUDO && s->pseudo == P_HAS;
                // A :has() inside a :has() argument is refused when parsed.
                if (s->list == NULL || (s->kind == S_PSEUDO && s->pseudo == P_HAS)) continue;
                bool same = s->kind == S_PSEUDO && (s->pseudo == P_NOT || s->pseudo == P_IS || s->pseudo == P_WHERE);
                anchors(sel, s->list, reach, inner, same ? ninner : 0, out, cap, n, subjects);
            }
            if (has && (subjects ? reach == 0 : reach != 0)) {
                if (*n < cap) {
                    garb_anchor_t *a = &out[*n];
                    *a = (garb_anchor_t){sel, c, .down = (reach & REACH_DOWN) != 0,
                                         .siblings = (reach & REACH_SIBLINGS) != 0};
                    for (int32_t o = 0; o < nmine; o++) a->outer[a->nouter++] = outer[o];
                    a->bare = !filtered && a->nouter == 0;
                }
                ++*n;
            }
        }
    }
}
int32_t garb_selectors_anchors(const garb_selectors_t *list, garb_anchor_t *out, int32_t cap)
{
    int32_t n = 0;
    if (list) anchors(list, &list->list, 0, NULL, 0, out, cap, &n, false);
    return n;
}
int32_t garb_selectors_has_subjects(const garb_selectors_t *list, garb_anchor_t *out, int32_t cap)
{
    int32_t n = 0;
    if (list) anchors(list, &list->list, 0, NULL, 0, out, cap, &n, true);
    return n;
}
bool garb_anchor_filters_pass(const garb_anchor_t *anchor, const os64_html_node_t *element)
{
    const Compound *c = anchor->compound;
    if (!is_el(element)) return false;
    for (int32_t o = 0; o < anchor->nouter; o++) {
        const Compound *around = anchor->outer[o];
        for (int32_t k = 0; k < around->n; ++k)
            if (filters(&around->s[k]) && !simple_matches(anchor->list, &around->s[k], element, NULL))
                return false;
    }
    for (int32_t k = 0; k < c->n; ++k)
        if (filters(&c->s[k]) && !simple_matches(anchor->list, &c->s[k], element, NULL))
            return false;
    return true;
}
// Whether `element` passes every filter of compound `c` (filters()).
static bool filters_pass(const garb_selectors_t *sel, const Compound *c, const os64_html_node_t *element)
{
    for (int32_t k = 0; k < c->n; ++k)
        if (filters(&c->s[k]) && !simple_matches(sel, &c->s[k], element, NULL))
            return false;
    return true;
}

// ── A subject :has() and a change of children (select.h) ───────────────

// Whether a simple selector, or one inside its argument, reads what a
// change of children can turn at an element it neither brings nor takes:
// a position, :empty, a fieldset's children (:enabled, :disabled and the
// two that read them), a negation, or a sibling combinator in a nested
// selector.
static bool reads_around(const Simple *s)
{
    if (s->kind != S_PSEUDO) return false;
    switch (s->pseudo) {
    case P_FIRST_CHILD: case P_LAST_CHILD: case P_ONLY_CHILD: case P_FIRST_OF_TYPE: case P_LAST_OF_TYPE:
    case P_ONLY_OF_TYPE: case P_NTH_CHILD: case P_NTH_LAST_CHILD: case P_NTH_OF_TYPE: case P_NTH_LAST_OF_TYPE:
    case P_EMPTY: case P_ENABLED: case P_DISABLED: case P_READ_ONLY: case P_READ_WRITE: case P_NOT: case P_HAS:
        return true;
    default: break;
    }
    for (int32_t i = 0; s->list && i < s->list->n; i++) {
        const Complex *x = &s->list->v[i];
        for (int32_t j = 0; j < x->n; j++) {
            if (j > 0 && (x->c[j].left == C_NEXT || x->c[j].left == C_SUBSEQUENT)) return true;
            for (int32_t k = 0; k < x->c[j].n; k++)
                if (reads_around(&x->c[j].s[k])) return true;
        }
    }
    return false;
}
enum { ASK_ALWAYS, ASK_ROOTS, ASK_SUBTREES };
// How a change of children is asked of one complex of a :has() argument.
static int children_ask(const Complex *x)
{
    for (int32_t j = 0; j < x->n; j++) {
        const Compound *c = &x->c[j];
        if ((j > 0 && (c->left == C_NEXT || c->left == C_SUBSEQUENT)) || !has_filter(c)) return ASK_ALWAYS;
        for (int32_t k = 0; k < c->n; k++)
            if (reads_around(&c->s[k])) return ASK_ALWAYS;
    }
    bool beside = x->relative == C_CHILD || x->relative == C_NEXT || x->relative == C_SUBSEQUENT;
    return x->n == 1 && beside ? ASK_ROOTS : ASK_SUBTREES;
}
static const os64_html_node_t *next_under(const os64_html_node_t *x, const os64_html_node_t *root)
{
    if (x->first_child) return x->first_child;
    while (x != root && !x->next) x = x->parent;
    return x == root ? NULL : x->next;
}
bool garb_has_subject_children_may_turn(const garb_anchor_t *anchor, const os64_html_node_t *const *roots,
                                        size_t n, bool (*stale)(void *, const os64_html_node_t *), void *ctx)
{
    const Compound *c = anchor->compound;
    for (int32_t k = 0; k < c->n; ++k) {
        const Simple *s = &c->s[k];
        if (s->kind != S_PSEUDO || s->pseudo != P_HAS || s->list == NULL) continue;
        for (int32_t i = 0; i < s->list->n; i++) {
            const Complex *x = &s->list->v[i];
            int ask = children_ask(x);
            if (ask == ASK_ALWAYS) return true;
            // An element brought between two parts them, and one taken from
            // between two makes them neighbours: either way the next element
            // of the one before changed, matching or not.
            for (size_t r = 0; x->relative == C_NEXT && r < n; r++)
                if (is_el(roots[r])) return true;
            for (size_t r = 0; r < n; r++)
                for (const os64_html_node_t *e = roots[r]; e; e = ask == ASK_ROOTS ? NULL : next_under(e, roots[r])) {
                    if (!is_el(e)) continue;
                    if (stale != NULL && stale(ctx, e)) return true;
                    for (int32_t j = 0; j < x->n; j++)
                        if (filters_pass(anchor->list, &x->c[j], e)) return true;
                }
        }
    }
    return false;
}

// ── The readers (select.h § A READER) ──────────────────────────────────

typedef struct {
    uint8_t reach;
    bool down;
} Reach;
// What compound j of `x` reaches when its match turns: from the
// combinators right of it, then, where its own run of sibling combinators
// reaches the end of its complex, from `around`, the reach of the compound
// its list is nested in.
static Reach reach_right(const Complex *x, int32_t j, Reach around)
{
    int32_t sib = 0;
    Comb first = C_NONE;
    bool down = false;
    for (int32_t r = j + 1; r < x->n && !down; r++) {
        Comb comb = x->c[r].left;
        if (comb == C_NEXT || comb == C_SUBSEQUENT) { if (sib++ == 0) first = comb; }
        else down = true;
    }
    bool continues = !down && around.reach != GARB_REACH_SELF;
    Reach out = {GARB_REACH_SELF, down || around.down};
    if (sib == 0) out.reach = down ? GARB_REACH_SELF : around.reach;
    else if (first == C_SUBSEQUENT) out.reach = GARB_REACH_FOLLOWING;
    else out.reach = sib == 1 && !continues ? GARB_REACH_NEXT : GARB_REACH_CHAIN;
    return out;
}
// What a simple selector itself reads (GARB_READS_*): a position form, by
// whether it settles (position_reads), or :empty.
static uint16_t simple_reads(const Simple *s)
{
    int32_t need;
    if (s->kind != S_PSEUDO) return 0;
    switch (s->pseudo) {
    case P_FIRST_CHILD: return GARB_READS_FRONT;
    case P_FIRST_OF_TYPE: return GARB_READS_FRONT_TYPE;
    case P_LAST_CHILD: return GARB_READS_BACK;
    case P_LAST_OF_TYPE: return GARB_READS_BACK_TYPE;
    case P_ONLY_CHILD: return GARB_READS_FRONT | GARB_READS_BACK;
    case P_ONLY_OF_TYPE: return GARB_READS_FRONT_TYPE | GARB_READS_BACK_TYPE;
    case P_NTH_CHILD:
        return s->list ? 0 : position_reads(s->a, s->b, GARB_READS_FRONT, GARB_READS_FRONT_ANY, &need);
    case P_NTH_OF_TYPE: return position_reads(s->a, s->b, GARB_READS_FRONT_TYPE, GARB_READS_FRONT_ANY, &need);
    case P_NTH_LAST_CHILD:
        return s->list ? 0 : position_reads(s->a, s->b, GARB_READS_BACK, GARB_READS_BACK_ANY, &need);
    case P_NTH_LAST_OF_TYPE: return position_reads(s->a, s->b, GARB_READS_BACK_TYPE, GARB_READS_BACK_ANY, &need);
    case P_EMPTY: return GARB_READS_EMPTY;
    default: return 0;
    }
}
// THE KEYS a compound reads (select.h § A READER's keys): its classes, its
// ids, the attributes it tests (by local name), and those its
// pseudo-classes read; with `deep`, those of the subject compounds of the
// :is(), :where() and :not() it holds too, whose match is its own. `up`:
// read at an ancestor as well (:lang(), :dir(), :disabled and its kin).
static int32_t key_add(garb_key_t *out, int32_t cap, int32_t n, uint8_t kind, const char *name, size_t len, bool up)
{
    if (n < cap) out[n] = (garb_key_t){kind, up, name, len};
    return n + 1;
}
int32_t garb_state_keys(uint8_t bits, garb_key_t *out, int32_t cap)
{
    int32_t n = 0;
    for (size_t i = 0; i < USER_ACTIONS; i++)
        if (bits & kUserActions[i].bit)
            n = key_add(out, cap, n, GARB_KEY_STATE, kUserActions[i].name, os64_strlen(kUserActions[i].name), false);
    return n;
}
static int32_t pseudo_keys(const Simple *s, garb_key_t *out, int32_t cap, int32_t n)
{
    if (s->links_alone) n = key_add(out, cap, n, GARB_KEY_ATTR, "href", 4, false);
    for (size_t i = 0; i < USER_ACTIONS; i++)
        if (s->pseudo == kUserActions[i].pseudo)
            return key_add(out, cap, n, GARB_KEY_STATE, kUserActions[i].name, os64_strlen(kUserActions[i].name),
                           false);
    switch (s->pseudo) {
    case P_LINK: case P_ANY_LINK: return key_add(out, cap, n, GARB_KEY_ATTR, "href", 4, false);
    case P_CHECKED:
        n = key_add(out, cap, n, GARB_KEY_ATTR, "checked", 7, false);
        n = key_add(out, cap, n, GARB_KEY_ATTR, "selected", 8, false);
        return key_add(out, cap, n, GARB_KEY_ATTR, "type", 4, false);
    case P_REQUIRED: case P_OPTIONAL: return key_add(out, cap, n, GARB_KEY_ATTR, "required", 8, false);
    case P_READ_ONLY: case P_READ_WRITE:
        n = key_add(out, cap, n, GARB_KEY_ATTR, "readonly", 8, false);
        n = key_add(out, cap, n, GARB_KEY_ATTR, "type", 4, false);
        return key_add(out, cap, n, GARB_KEY_ATTR, "disabled", 8, true);
    case P_ENABLED: case P_DISABLED: return key_add(out, cap, n, GARB_KEY_ATTR, "disabled", 8, true);
    case P_LANG:
        n = key_add(out, cap, n, GARB_KEY_ATTR, "lang", 4, true);
        return key_add(out, cap, n, GARB_KEY_ATTR, "xml:lang", 8, true);
    case P_DIR: return key_add(out, cap, n, GARB_KEY_ATTR, "dir", 3, true);
    default: return n;
    }
}
static int32_t compound_keys(const Compound *c, bool deep, garb_key_t *out, int32_t cap, int32_t n)
{
    for (int32_t k = 0; k < c->n; ++k) {
        const Simple *s = &c->s[k];
        if (s->kind == S_CLASS) n = key_add(out, cap, n, GARB_KEY_CLASS, s->name, s->len, false);
        else if (s->kind == S_ID) n = key_add(out, cap, n, GARB_KEY_ID, s->name, s->len, false);
        else if (s->kind == S_ATTR) n = key_add(out, cap, n, GARB_KEY_ATTR, s->name, s->len, false);
        else if (s->kind == S_PSEUDO) n = pseudo_keys(s, out, cap, n);
        bool same = s->kind == S_PSEUDO && (s->pseudo == P_NOT || s->pseudo == P_IS || s->pseudo == P_WHERE);
        for (int32_t i = 0; deep && same && s->list && i < s->list->n; i++)
            if (s->list->v[i].n > 0)
                n = compound_keys(&s->list->v[i].c[s->list->v[i].n - 1], true, out, cap, n);
    }
    return n;
}
int32_t garb_reader_keys(const garb_reader_t *reader, garb_key_t *out, int32_t cap)
{
    int32_t n = 0;
    for (int32_t h = 0; h < reader->nkeys_from; h++)
        n = compound_keys(reader->keys_from[h], true, out, cap, n);
    return n;
}
// The compounds read are the ones garb_reader_filters_pass tests, and no
// others: a filter it does not ask is no filter an element must pass.
garb_token_t garb_reader_token(const garb_reader_t *reader, const char **name, size_t *len)
{
    garb_token_t best = reader->host ? GARB_TOKEN_HOST : GARB_TOKEN_NONE;
    *name = "";
    *len = 0;
    for (int32_t o = 0; o < reader->nouter + reader->own; o++) {
        const Compound *c = o < reader->nouter ? reader->outer[o] : reader->compound;
        for (int32_t k = 0; k < c->n; ++k) {
            const Simple *s = &c->s[k];
            garb_token_t t = s->kind == S_ID ? GARB_TOKEN_ID
                           : s->kind == S_CLASS ? GARB_TOKEN_CLASS
                           : s->kind == S_TYPE ? GARB_TOKEN_TYPE
                           : GARB_TOKEN_NONE;
            if (t >= best) continue;
            best = t;
            *name = s->name;
            *len = s->len;
        }
    }
    return best;
}

// `around`: the reach of the compound `list` is nested in. `foreign`: the
// list is :host()'s or ::slotted()'s, naming the host or the slotted
// element. `negated`: inside a :not(). `outer[0..nouter)`: the enclosing
// compounds whose filters a subject of `list` must pass too, and `inherit`
// / `inherit_untested` what they read, which an :is() or :where()
// alternative carries as its own. `holders[0..nholders)`: the enclosing
// compounds, filters or none, whose keys a subject of `list` reads too
// (keys_from). `hosted`: a subject of `list` is matched at a shadow host
// alone (the list is :host()'s argument, or an :is(), :where() or :not()
// held by a compound that is matched there alone: select.h's `host`).
static void readers(const garb_selectors_t *sel, const List *list, Reach around, bool foreign, bool hosted,
                    bool negated, const Compound *const *outer, int32_t nouter, const Compound *const *holders, int32_t nholders,
                    uint16_t inherit, uint16_t inherit_untested, garb_reader_t *out, int32_t cap, int32_t *n)
{
    for (int32_t i = 0; i < list->n; ++i) {
        const Complex *x = &list->v[i];
        bool slotted = false;
        for (int32_t k = 0; x->n > 0 && k < x->c[x->n - 1].n; ++k)
            slotted |= x->c[x->n - 1].s[k].kind == S_PSEUDO && x->c[x->n - 1].s[k].pseudo == P_SLOTTED;
        for (int32_t j = 0; j < x->n; ++j) {
            const Compound *c = &x->c[j];
            bool subject = j == x->n - 1;
            bool own = !(negated && subject);
            Reach reach = reach_right(x, j, around);
            // What :host() and ::slotted() test is the host or the slotted
            // element itself: its subtree mark carries the shadow tree or
            // what is slotted, and a sibling combinator inside reaches it.
            reach.down |= foreign;
            // A selector ending in ::slotted() styles what is assigned to the
            // slot its subject names: the slot's subtree mark carries those,
            // so whatever reaches the slot reaches its subtree.
            reach.down |= slotted;
            uint16_t reads = 0;
            bool at_host = hosted && subject;
            for (int32_t k = 0; k < c->n; ++k) {
                reads |= simple_reads(&c->s[k]);
                at_host |= c->s[k].kind == S_PSEUDO && c->s[k].pseudo == P_HOST;
            }
            uint16_t untested = own ? 0 : reads;
            if (subject) { reads |= inherit; untested |= inherit_untested; }
            // What the lists this compound holds are given: its filters and
            // its outer ones, for the subjects of an :is(), :where() or
            // :not(); and what it reads, for an :is()'s or :where()'s.
            const Compound *inner[GARB_ANCHOR_FILTERS], *held[GARB_ANCHOR_FILTERS + 1];
            int32_t ninner = 0, nheld = 0;
            for (int32_t o = 0; subject && o < nouter; o++) inner[ninner++] = outer[o];
            if (own && has_filter(c) && ninner < GARB_ANCHOR_FILTERS) inner[ninner++] = c;
            // The compounds whose keys it reads: its own, and for a subject
            // the holders around it, filters or none (one more than the
            // filters kept, past which it reads every key).
            held[nheld++] = c;
            for (int32_t o = 0; subject && o < nholders && nheld <= GARB_ANCHOR_FILTERS; o++) held[nheld++] = holders[o];
            bool keys_any = subject && nholders >= GARB_ANCHOR_FILTERS + 1;
            bool alternatives = false;
            for (int32_t k = 0; k < c->n; ++k) {
                const Simple *s = &c->s[k];
                if (s->list == NULL || s->kind != S_PSEUDO) continue;
                bool of = (s->pseudo == P_NTH_CHILD || s->pseudo == P_NTH_LAST_CHILD);
                if (s->pseudo == P_HAS || of) continue;
                bool alt = s->pseudo == P_IS || s->pseudo == P_WHERE, negate = s->pseudo == P_NOT;
                bool host = s->pseudo == P_HOST || s->pseudo == P_SLOTTED;
                alternatives |= alt;
                readers(sel, s->list, reach, foreign || host, s->pseudo == P_HOST || ((alt || negate) && at_host),
                        negated || negate, inner, alt || negate ? ninner : 0,
                        held, alt || negate ? (nheld < GARB_ANCHOR_FILTERS + 1 ? nheld : GARB_ANCHOR_FILTERS + 1) : 0,
                        alt ? reads : 0, alt ? untested : 0, out, cap, n);
            }
            if (reach.reach != GARB_REACH_SELF) reads |= GARB_READS_NEIGHBOURS;
            // Its keys matter where its reach goes past its own element,
            // which a change of one of them marks anyway.
            bool keyed = keys_any;
            for (int32_t h = 0; h < nheld && !keyed; h++) keyed = compound_keys(held[h], true, NULL, 0, 0) > 0;
            if (keyed && (reach.reach != GARB_REACH_SELF || reach.down)) reads |= GARB_READS_KEYS;
            if (alternatives || reads == 0) continue;
            if (*n < cap) {
                garb_reader_t *r = &out[*n];
                *r = (garb_reader_t){sel, c, .reads = reads, .untested = untested, .reach = reach.reach,
                                     .own = own, .down = reach.down, .keys_any = keys_any, .host = at_host};
                for (int32_t o = 0; subject && o < nouter; o++) r->outer[r->nouter++] = outer[o];
                for (int32_t h = 0; h < nheld && h < GARB_ANCHOR_FILTERS + 1; h++) r->keys_from[r->nkeys_from++] = held[h];
                r->bare = !(own && has_filter(c)) && r->nouter == 0 && !at_host;
            }
            ++*n;
        }
    }
}
int32_t garb_selectors_readers(const garb_selectors_t *list, garb_reader_t *out, int32_t cap)
{
    int32_t n = 0;
    if (list)
        readers(list, &list->list, (Reach){GARB_REACH_SELF, false}, false, false, false, NULL, 0, NULL, 0, 0, 0, out,
                cap, &n);
    return n;
}
// Whether simple `s` tests one of the keys `changed[0..n)` names: a class
// among them, any id where an id changed, an attribute by its local name.
static bool tests_changed(const Simple *s, const garb_key_t *changed, int32_t n)
{
    for (int32_t i = 0; i < n; i++) {
        const garb_key_t *k = &changed[i];
        if ((s->kind == S_CLASS && k->kind == GARB_KEY_CLASS && ieq2(s->name, s->len, k->name, k->len)) ||
            (s->kind == S_ID && k->kind == GARB_KEY_ID) ||
            (s->kind == S_ATTR && k->kind == GARB_KEY_ATTR && ieq2(s->name, s->len, k->name, k->len)))
            return true;
    }
    return false;
}
static bool filters_pass_except(const garb_selectors_t *sel, const Compound *c, const os64_html_node_t *element,
                                const garb_key_t *changed, int32_t n)
{
    for (int32_t k = 0; k < c->n; ++k)
        if (filters(&c->s[k]) && !tests_changed(&c->s[k], changed, n) &&
            !simple_matches(sel, &c->s[k], element, NULL))
            return false;
    return true;
}
bool garb_reader_filters_pass_except(const garb_reader_t *reader, const os64_html_node_t *element,
                                     const garb_key_t *changed, int32_t n)
{
    if (reader->bare) return true;
    if (!is_el(element) || (reader->host && element->shadow_root == NULL)) return false;
    for (int32_t o = 0; o < reader->nouter; o++)
        if (!filters_pass_except(reader->list, reader->outer[o], element, changed, n)) return false;
    return !reader->own || filters_pass_except(reader->list, reader->compound, element, changed, n);
}
// Whether a key of `keys[0..n)` is read anywhere in `list`, nested lists
// included.
static bool list_reads_key(const List *list, const garb_key_t *keys, int32_t n)
{
    garb_key_t found[16];
    for (int32_t i = 0; list && i < list->n; i++)
        for (int32_t j = 0; j < list->v[i].n; j++) {
            const Compound *c = &list->v[i].c[j];
            int32_t m = compound_keys(c, false, found, 16, 0);
            if (m > 16) return true;
            for (int32_t a = 0; a < m; a++)
                for (int32_t b = 0; b < n; b++)
                    if (found[a].kind == keys[b].kind && ieq2(found[a].name, found[a].len, keys[b].name, keys[b].len))
                        return true;
            for (int32_t k = 0; k < c->n; k++)
                if (c->s[k].list && list_reads_key(c->s[k].list, keys, n)) return true;
        }
    return false;
}
bool garb_has_subject_reads_key(const garb_anchor_t *anchor, const garb_key_t *keys, int32_t n)
{
    const Compound *c = anchor->compound;
    for (int32_t k = 0; k < c->n; ++k) {
        const Simple *s = &c->s[k];
        if (s->kind == S_PSEUDO && s->pseudo == P_HAS && list_reads_key(s->list, keys, n)) return true;
    }
    return false;
}

bool garb_reader_filters_pass(const garb_reader_t *reader, const os64_html_node_t *element)
{
    if (reader->bare) return true;
    if (!is_el(element) || (reader->host && element->shadow_root == NULL)) return false;
    for (int32_t o = 0; o < reader->nouter; o++)
        if (!filters_pass(reader->list, reader->outer[o], element)) return false;
    return !reader->own || filters_pass(reader->list, reader->compound, element);
}

// A simple selector a style reader narrows by (select.h § A STYLE READER):
// exact, and a function of the element's own unmoved state.
static bool narrows(const Simple *s)
{
    return s->kind == S_TYPE || s->kind == S_ID || s->kind == S_CLASS ||
           (s->kind == S_ATTR && !ascii_ieq(s->name, s->len, "style"));
}
// Every compound in `list` that tests `style` itself, with `unknown` when
// it sits inside :host()'s or ::slotted()'s argument, which name a shadow
// host or a slotted element featureless or from another tree.
static void style_readers(const garb_selectors_t *sel, const List *list, bool unknown, garb_style_reader_t *out,
                          int32_t cap, int32_t *n)
{
    for (int32_t i = 0; i < list->n; ++i) {
        const Complex *x = &list->v[i];
        for (int32_t j = 0; j < x->n; ++j) {
            const Compound *c = &x->c[j];
            bool reads = false, narrowed = false, odd = unknown;
            for (int32_t k = 0; k < c->n; ++k) {
                const Simple *s = &c->s[k];
                reads |= s->kind == S_ATTR && ascii_ieq(s->name, s->len, "style");
                narrowed |= narrows(s);
                bool host = s->kind == S_PSEUDO && (s->pseudo == P_HOST || s->pseudo == P_SLOTTED);
                odd |= host;
                if (s->list)
                    style_readers(sel, s->list, unknown || host, out, cap, n);
            }
            if (!reads)
                continue;
            if (*n < cap)
                out[*n] = (garb_style_reader_t){sel, c, odd || !narrowed};
            ++*n;
        }
    }
}
int32_t garb_selectors_style_readers(const garb_selectors_t *list, garb_style_reader_t *out, int32_t cap)
{
    int32_t n = 0;
    if (list) style_readers(list, &list->list, false, out, cap, &n);
    return n;
}
bool garb_style_reader_may_match(const garb_style_reader_t *reader, const os64_html_node_t *element)
{
    if (reader->bare)
        return true;
    if (!is_el(element))
        return false;
    const Compound *c = reader->compound;
    for (int32_t k = 0; k < c->n; ++k)
        if (narrows(&c->s[k]) && !simple_matches(reader->list, &c->s[k], element, NULL))
            return false;
    return true;
}

bool garb_anchor_matches(const garb_anchor_t *anchor, const os64_html_node_t *element)
{
    const Compound *c = anchor->compound;
    if (!garb_anchor_filters_pass(anchor, element)) return false;
    for (int32_t pass = 0; pass < 2; pass++)
        for (int32_t k = 0; k < c->n; ++k)
            if ((c->s[k].kind == S_PSEUDO) == (pass == 1) &&
                !simple_matches(anchor->list, &c->s[k], element, NULL))
                return false;
    return true;
}
