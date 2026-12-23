// sandbox.c — an iframe's sandbox attribute as a word (way/sandbox.h).
//
// HTML § 7.1.5 "parse a sandboxing directive": every flag is set, then each
// token found lifts the flags it names. The table is the tokens Chrome 159
// knows (its DOMTokenList.supports answers exactly these):
// HTML lifts the custom-protocols flag for three tokens:
// `allow-top-navigation-to-custom-protocols`, `allow-popups` and
// `allow-top-navigation`. The first is HTML's and not Chrome's, so it is
// unknown here and lifts nothing; the other two lift it.

#include "way/sandbox.h"

typedef struct {
    const char *name;
    uint32_t lifts;
} Token;

static const Token kTokens[] = {
    {"allow-downloads", WAY_SANDBOX_DOWNLOADS},
    {"allow-forms", WAY_SANDBOX_FORMS},
    {"allow-modals", WAY_SANDBOX_MODALS},
    {"allow-orientation-lock", WAY_SANDBOX_ORIENTATION},
    {"allow-pointer-lock", WAY_SANDBOX_POINTER_LOCK},
    {"allow-popups", WAY_SANDBOX_AUXILIARY | WAY_SANDBOX_CUSTOM_PROTOCOLS},
    {"allow-popups-to-escape-sandbox", WAY_SANDBOX_PROPAGATES},
    {"allow-presentation", WAY_SANDBOX_PRESENTATION},
    {"allow-same-origin", WAY_SANDBOX_ORIGIN},
    // HTML: scripts and automatic features are lifted together.
    {"allow-scripts", WAY_SANDBOX_SCRIPTS | WAY_SANDBOX_AUTOMATIC},
    // HTML: the token that allows top navigation without the person's act
    // allows it with one too.
    {"allow-top-navigation", WAY_SANDBOX_TOP | WAY_SANDBOX_TOP_USER | WAY_SANDBOX_CUSTOM_PROTOCOLS},
    {"allow-top-navigation-by-user-activation", WAY_SANDBOX_TOP_USER},
    {"allow-storage-access-by-user-activation", WAY_SANDBOX_STORAGE_ACCESS},
    {"allow-same-site-none-cookies", WAY_SANDBOX_SAME_SITE_NONE},
};

// HTML's ASCII whitespace: tab, line feed, form feed, carriage return and
// space. A vertical tab is not one, nor is U+00A0.
static bool space(char c)
{
    return c == '\t' || c == '\n' || c == '\f' || c == '\r' || c == ' ';
}

static char lower(char c)
{
    return c >= 'A' && c <= 'Z' ? (char)(c - 'A' + 'a') : c;
}

uint32_t way_sandbox_token(const char *token, size_t length)
{
    if (token == 0)
        return 0;
    for (size_t i = 0; i < sizeof(kTokens) / sizeof(kTokens[0]); i++) {
        const char *name = kTokens[i].name;
        size_t n = 0;
        while (n < length && name[n] != '\0' && lower(token[n]) == name[n])
            n++;
        if (n == length && name[n] == '\0')
            return kTokens[i].lifts;
    }
    return 0;
}

uint32_t way_sandbox_parse(const char *value, size_t length)
{
    if (value == 0)
        return 0;
    uint32_t word = WAY_SANDBOX_ALL;
    size_t at = 0;
    while (at < length) {
        while (at < length && space(value[at]))
            at++;
        size_t start = at;
        while (at < length && !space(value[at]))
            at++;
        if (at > start)
            word &= ~way_sandbox_token(value + start, at - start);
    }
    return word;
}
