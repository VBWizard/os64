// structured.inc: a structured field's items (RFC 9651 § 4.2, which RFC
// 8941 began), for the headers libway reads that are one: the opener
// policy's and the permissions policy's. Included by each file that parses
// one, after "os64/str.h", so a header's own rules stay beside the parse
// that uses them.

// ── Text ────────────────────────────────────────────────────────────────

static char lower(char c)
{
    return c >= 'A' && c <= 'Z' ? (char)(c - 'A' + 'a') : c;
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
