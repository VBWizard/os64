// opener_policy.c — the opener policy (way/opener_policy.h).
//
// HTML § 7.1.3's steps are cited where they are applied, and the
// structured field's parse is RFC 9651's (§ 4.2), which RFC 8941 began.
// Every value is read in place, as a span of the response's block.

#include "way/opener_policy.h"
#include "os64/str.h"

static const char *const kNames[WAY_COOPS] = {
    "unsafe-none", "same-origin-allow-popups", "same-origin", "noopener-allow-popups",
};

const char *way_coop_name(way_coop_t coop)
{
    return (unsigned)coop < WAY_COOPS ? kNames[coop] : "?";
}

// ── Text ────────────────────────────────────────────────────────────────

static char lower(char c)
{
    return c >= 'A' && c <= 'Z' ? (char)(c - 'A' + 'a') : c;
}

static bool is_alpha(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}

static bool is_digit(char c)
{
    return c >= '0' && c <= '9';
}

static bool is_lcalpha(char c)
{
    return c >= 'a' && c <= 'z';
}

// RFC 9110's tchar.
static bool is_tchar(char c)
{
    return is_alpha(c) || is_digit(c) || (c != '\0' && os64_strchr("!#$%&'*+-.^_`|~", c) != NULL);
}

// A span equal to `word` without regard to ASCII case. `word` is lowercase.
static bool span_is_nocase(const char *s, size_t len, const char *word)
{
    size_t n = os64_strlen(word);
    if (len != n)
        return false;
    for (size_t i = 0; i < n; i++)
        if (lower(s[i]) != word[i])
            return false;
    return true;
}

// ── A structured field's item (RFC 9651 § 4.2) ──────────────────────────
//
// Each parser takes the span from `*at` and moves `*at` past what it read,
// answering false where the RFC says "fail parsing".

typedef struct {
    const char *s;
    size_t len, at;
} Input;

static bool more(const Input *in)
{
    return in->at < in->len;
}

static char peek(const Input *in)
{
    return in->s[in->at];
}

static void skip_sp(Input *in)
{
    while (more(in) && peek(in) == ' ')
        in->at++;
}

// § 4.2.4: an Integer or a Decimal.
static bool parse_number(Input *in)
{
    if (peek(in) == '-')
        in->at++;
    if (!more(in) || !is_digit(peek(in)))
        return false;
    size_t digits = 0, point = 0;
    bool decimal = false;
    while (more(in)) {
        char c = peek(in);
        if (is_digit(c)) {
            digits++;
        } else if (c == '.' && !decimal) {
            if (digits > 12)
                return false;
            decimal = true;
            point = digits;
        } else {
            break;
        }
        in->at++;
        if ((!decimal && digits > 15) || (decimal && digits + 1 > 16))
            return false;
    }
    if (!decimal)
        return true;
    size_t fraction = digits - point;
    return fraction >= 1 && fraction <= 3;
}

// § 4.2.5: a String.
static bool parse_string(Input *in)
{
    in->at++;                                   // the opening quote
    while (more(in)) {
        char c = in->s[in->at++];
        if (c == '\\') {
            if (!more(in))
                return false;
            char next = in->s[in->at++];
            if (next != '"' && next != '\\')
                return false;
        } else if (c == '"') {
            return true;
        } else if ((unsigned char)c < 0x20 || (unsigned char)c > 0x7e) {
            return false;
        }
    }
    return false;                               // no closing quote
}

// § 4.2.6: a Token, as a span.
static bool parse_token(Input *in, const char **token, size_t *len)
{
    size_t start = in->at;
    if (!is_alpha(peek(in)) && peek(in) != '*')
        return false;
    in->at++;
    while (more(in) && (is_tchar(peek(in)) || peek(in) == ':' || peek(in) == '/'))
        in->at++;
    *token = in->s + start;
    *len = in->at - start;
    return true;
}

// § 4.2.7: a Byte Sequence.
static bool parse_bytes(Input *in)
{
    in->at++;                                   // the opening colon
    while (more(in)) {
        char c = in->s[in->at++];
        if (c == ':')
            return true;
        if (!is_alpha(c) && !is_digit(c) && c != '+' && c != '/' && c != '=')
            return false;
    }
    return false;
}

// § 4.2.8: a Boolean.
static bool parse_boolean(Input *in)
{
    in->at++;                                   // the question mark
    if (!more(in) || (peek(in) != '0' && peek(in) != '1'))
        return false;
    in->at++;
    return true;
}

// § 4.2.9: a Date, an Integer after "@".
static bool parse_date(Input *in)
{
    in->at++;
    if (!more(in))
        return false;
    size_t start = in->at;
    if (!parse_number(in))
        return false;
    for (size_t i = start; i < in->at; i++)
        if (in->s[i] == '.')
            return false;                       // a Decimal is no Date
    return true;
}

static bool is_lchex(char c)
{
    return is_digit(c) || (c >= 'a' && c <= 'f');
}

// § 4.2.10: a Display String, "%" and a quoted string whose bytes past
// printable ASCII are percent-encoded in lowercase. Whether the bytes it
// decodes to are UTF-8 does not change what the header's item is here, and
// it is not read.
static bool parse_display(Input *in)
{
    in->at++;                                   // the percent
    if (!more(in) || peek(in) != '"')
        return false;
    in->at++;
    while (more(in)) {
        char c = in->s[in->at++];
        if ((unsigned char)c < 0x20 || (unsigned char)c > 0x7e)
            return false;
        if (c == '%') {
            if (in->len - in->at < 2 || !is_lchex(in->s[in->at]) || !is_lchex(in->s[in->at + 1]))
                return false;
            in->at += 2;
        } else if (c == '"') {
            return true;
        }
    }
    return false;
}

// § 4.2.3.1: a Bare Item. A token is handed back; every other kind is read
// to its end and not kept.
static bool parse_bare(Input *in, const char **token, size_t *len)
{
    *token = NULL;
    *len = 0;
    if (!more(in))
        return false;
    char c = peek(in);
    if (c == '-' || is_digit(c))
        return parse_number(in);
    if (c == '"')
        return parse_string(in);
    if (is_alpha(c) || c == '*')
        return parse_token(in, token, len);
    if (c == ':')
        return parse_bytes(in);
    if (c == '?')
        return parse_boolean(in);
    if (c == '@')
        return parse_date(in);
    if (c == '%')
        return parse_display(in);
    return false;
}

// § 4.2.3.3: a Key.
static bool parse_key(Input *in)
{
    if (!more(in) || (!is_lcalpha(peek(in)) && peek(in) != '*'))
        return false;
    in->at++;
    while (more(in)) {
        char c = peek(in);
        if (!is_lcalpha(c) && !is_digit(c) && c != '_' && c != '-' && c != '.' && c != '*')
            break;
        in->at++;
    }
    return true;
}

// § 4.2.3.2: Parameters, read and not kept.
static bool parse_parameters(Input *in)
{
    while (more(in) && peek(in) == ';') {
        in->at++;
        skip_sp(in);
        if (!parse_key(in))
            return false;
        if (more(in) && peek(in) == '=') {
            in->at++;
            const char *token;
            size_t len;
            if (!parse_bare(in, &token, &len))
                return false;
        }
    }
    return true;
}

// § 4.2 with an Item as the field's type: the item's token when the whole
// value is one token item, parameters and all. False for anything else.
static bool item_token(const char *value, size_t len, const char **token, size_t *tlen)
{
    Input in = {value, len, 0};
    skip_sp(&in);
    if (!parse_bare(&in, token, tlen) || *token == NULL)
        return false;
    if (!parse_parameters(&in))
        return false;
    skip_sp(&in);
    return !more(&in);
}

// ── The response's policy ───────────────────────────────────────────────

// Whether `resp->omitted` (one "name\r\n" line each) names the header.
static bool omitted_coop(const way_response_t *resp)
{
    const char *s = resp->omitted;
    size_t len = s != NULL ? resp->omitted_len : 0, at = 0;
    while (at < len) {
        size_t start = at;
        while (at < len && s[at] != '\r' && s[at] != '\n')
            at++;
        if (span_is_nocase(s + start, at - start, "cross-origin-opener-policy"))
            return true;
        while (at < len && (s[at] == '\r' || s[at] == '\n'))
            at++;
    }
    return false;
}

way_coop_t way_coop_of(const way_response_t *resp, const char *url)
{
    // HTML's "obtain a cross-origin opener policy", step 2: a response for
    // an environment that is not a secure context keeps the default.
    if (resp == NULL || url == NULL || !way_url_trustworthy(url) || omitted_coop(resp))
        return WAY_COOP_UNSAFE_NONE;
    const char *value = NULL;
    size_t vlen = 0, lines = 0, at = 0;
    way_header_t h;
    while (way_header_next(resp->headers, resp->headers_len, &at, &h)) {
        if (!span_is_nocase(h.name, h.name_len, "cross-origin-opener-policy"))
            continue;
        lines++;
        value = h.value;
        vlen = h.value_len;
    }
    // A block not walkable to its end may hold a line nobody read; two
    // lines are one value joined by a comma, which is no item.
    if (at < resp->headers_len || lines != 1)
        return WAY_COOP_UNSAFE_NONE;
    const char *token;
    size_t tlen;
    if (!item_token(value, vlen, &token, &tlen))
        return WAY_COOP_UNSAFE_NONE;
    for (int i = WAY_COOP_SAME_ORIGIN_ALLOW_POPUPS; i < WAY_COOPS; i++)
        if (os64_strlen(kNames[i]) == tlen && os64_memcmp(kNames[i], token, tlen) == 0)
            return (way_coop_t)i;
    return WAY_COOP_UNSAFE_NONE;
}

void way_coop_hear(way_coop_heard_t *heard, const char *name, size_t name_len, const char *value,
                   size_t value_len)
{
    if (heard == NULL || name == NULL || !span_is_nocase(name, name_len, "cross-origin-opener-policy"))
        return;
    heard->lines++;
    if (value == NULL || value_len > sizeof(heard->value)) {
        heard->unread = true;
        return;
    }
    os64_memcpy(heard->value, value, value_len);
    heard->len = value_len;
}

way_coop_t way_coop_of_heard(const way_coop_heard_t *heard, const char *url)
{
    // way_coop_of reads the lines as a block of their own, so the two
    // cannot judge one value differently.
    static const char kName[] = "Cross-Origin-Opener-Policy: ";
    char block[sizeof(kName) - 1 + WAY_COOP_VALUE_MAX + 2];
    if (heard == NULL || heard->unread || heard->lines != 1)
        return WAY_COOP_UNSAFE_NONE;
    size_t n = sizeof(kName) - 1;
    os64_memcpy(block, kName, n);
    os64_memcpy(block + n, heard->value, heard->len);
    os64_memcpy(block + n + heard->len, "\r\n", 2);
    way_response_t resp = {0, block, n + heard->len + 2, NULL, 0};
    return way_coop_of(&resp, url);
}

// ── A new window's first document ───────────────────────────────────────

way_coop_t way_coop_initial(way_coop_t top, const way_origin_t *creator, const way_origin_t *top_origin)
{
    if (creator == NULL || top_origin == NULL || (unsigned)top >= WAY_COOPS)
        return WAY_COOP_UNSAFE_NONE;
    return way_origin_same(creator, top_origin) ? top : WAY_COOP_UNSAFE_NONE;
}

// ── The check ───────────────────────────────────────────────────────────

// HTML § 7.1.3: "matching COOP values".
static bool coop_match(way_coop_t a, const way_origin_t *a_origin, way_coop_t b, const way_origin_t *b_origin)
{
    if (a == WAY_COOP_UNSAFE_NONE && b == WAY_COOP_UNSAFE_NONE)
        return true;
    if (a == WAY_COOP_UNSAFE_NONE || b == WAY_COOP_UNSAFE_NONE)
        return false;
    return a == b && way_origin_same(a_origin, b_origin);
}

bool way_coop_switch(const way_coop_doc_t *doc, way_coop_t response, const way_origin_t *response_origin)
{
    if (doc == NULL || response_origin == NULL)
        return false;
    if (doc->initial_blank) {
        // "Check if popup COOP values require a browsing context group
        // switch".
        if (response == WAY_COOP_NOOPENER_ALLOW_POPUPS)
            return true;
        if ((doc->coop == WAY_COOP_SAME_ORIGIN_ALLOW_POPUPS || doc->coop == WAY_COOP_NOOPENER_ALLOW_POPUPS) &&
            response == WAY_COOP_UNSAFE_NONE)
            return false;
    }
    return !coop_match(doc->coop, &doc->origin, response, response_origin);
}
