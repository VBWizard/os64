#include "internal.h"
#include <os64/fmt.h>

/* ARGUMENTS CONVERTED IN CHROME'S WORDS (WebIDL § 3.2.17, dictionaries and
 * enumerations). A member names what it converts for in a DAsked, and every
 * refusal here leads with that: "Failed to construct 'Notification': Failed
 * to read the 'dir' property from 'NotificationOptions': ...". Under the
 * other dialects a refusal is its reason alone (d_failed_to). */

JSValue d_failed_construct(JSContext *ctx, const char *interface, const char *reason)
{
    if (JS_GetErrorDialect(ctx) != JS_ERROR_DIALECT_V8) return JS_ThrowTypeError(ctx, "%s", reason);
    return JS_ThrowTypeError(ctx, "Failed to construct '%s': %s", interface, reason);
}

static const char *within(const DAsked *asked)
{
    return asked->within != NULL ? asked->within : "";
}

JSValue d_asked_refused(JSContext *ctx, const DAsked *asked, const char *reason)
{
    char whole[256];
    os64_snprintf(whole, sizeof(whole), "%s%s", within(asked), reason);
    return asked->op == NULL ? d_failed_construct(ctx, asked->interface, whole)
                             : d_failed_to(ctx, asked->op, asked->interface, whole);
}

JSValue d_asked_member_refused(JSContext *ctx, const DAsked *asked, const char *member, const char *why)
{
    char reason[192];
    os64_snprintf(reason, sizeof(reason), "Failed to read the '%s' property from '%s': %s", member, asked->dictionary,
                  why);
    return d_asked_refused(ctx, asked, reason);
}

JSValue d_asked_not_of_type(JSContext *ctx, const DAsked *asked)
{
    char reason[96];
    os64_snprintf(reason, sizeof(reason), "The provided value is not of type '%s'.", asked->dictionary);
    return d_asked_refused(ctx, asked, reason);
}

JSValue d_asked_too_few(JSContext *ctx, const DAsked *asked, int needed, int argc)
{
    char reason[96];
    os64_snprintf(reason, sizeof(reason), "%d argument%s required, but only %d present.", needed,
                  needed == 1 ? "" : "s", argc);
    return d_asked_refused(ctx, asked, reason);
}

int d_asked_enum(JSContext *ctx, const DAsked *asked, const char *member, const char *type,
                 const char *const *words, JSValue value)
{
    size_t length = 0;
    const char *text = JS_ToCStringLen(ctx, &length, value);
    JS_FreeValue(ctx, value);
    if (text == NULL) return -1;
    int found = -1;
    for (int i = 0; words[i] != NULL && found < 0; i++)
        if (os64_strlen(words[i]) == length && os64_memcmp(words[i], text, length) == 0) found = i;
    if (found < 0) {
        char failed[192];
        if (JS_GetErrorDialect(ctx) != JS_ERROR_DIALECT_V8)
            os64_snprintf(failed, sizeof(failed), "%s", within(asked));
        else if (asked->op == NULL)
            os64_snprintf(failed, sizeof(failed), "Failed to construct '%s': %s", asked->interface, within(asked));
        else
            os64_snprintf(failed, sizeof(failed), "Failed to execute '%s' on '%s': %s", asked->op, asked->interface,
                          within(asked));
        d_throw_enum(ctx, failed, member, asked->dictionary, type, text, length);
    }
    JS_FreeCString(ctx, text);
    return found;
}

int d_asked_read(JSContext *ctx, const DAsked *asked, JSValueConst dictionary, const char *member,
                 const char *type, const char *const *words)
{
    JSValue value = d_dictionary_get(ctx, dictionary, member);
    if (JS_IsException(value)) return -1;
    if (JS_IsUndefined(value)) return 0;
    if (type != NULL) return d_asked_enum(ctx, asked, member, type, words, value) < 0 ? -1 : 0;
    int boolean = JS_ToBool(ctx, value);
    JS_FreeValue(ctx, value);
    return boolean < 0 ? -1 : 0;
}
