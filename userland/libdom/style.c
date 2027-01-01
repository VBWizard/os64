#include "internal.h"
#include "garb/garb.h"
#include "garb/values.h"

/* Inline declarations stay in the style attribute, and a style rule's in
 * the rule's text (rules.c), so verbs, CSS and script observe the same
 * source. Edits replace the declarations they cover (covered) instead of
 * accumulating a new declaration on each mouse move, and write a shorthand
 * they reach part of as the rest of its longhands (split). */
#define STYLE_MAX ((size_t)65536)
/* A member's magic is the index of the property name it stands for
 * (garb_prop_name_at), or one of these, which sit below D_SET past every
 * name's index. */
enum { S_TEXT = 0xF00, S_GET, S_SET, S_REMOVE, S_PRIORITY, S_LENGTH, S_ITEM, S_PARENT };

static bool space(unsigned char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\f'; }
static bool equal(const char *a, size_t n, const char *b)
{
    if (os64_strlen(b) != n) return false;
    if (b[0] == '-' && b[1] == '-') return os64_memcmp(a,b,n) == 0;
    for (size_t i = 0; i < n; i++) {
        char c = a[i] >= 'A' && a[i] <= 'Z' ? a[i] + ('a'-'A') : a[i];
        if (c != b[i]) return false;
    }
    return true;
}
/* `bytes` of declaration text walked, charged to the work counter (d_work):
 * a call charges what its walks passed (charged, below), and a call's entry
 * charges nothing, which throws only when the count reached the threshold. */
static bool budget(os64_dom_t *dom, JSContext *ctx, size_t bytes)
{
    return d_work(dom,ctx,bytes,"Inline style work exceeded the script budget");
}

/* Find separators outside CSS strings, comments and bracketed component
 * values. The CSS parser, rather than this boundary scan, judges each value. */
static size_t boundary(const char *s, size_t n, size_t at, char wanted)
{
    char quote = 0;
    unsigned depth = 0;
    for (; at < n; at++) {
        char c = s[at];
        if (c == '\\') { if (at + 1 < n) at++; continue; }
        if (quote) { if (c == quote) quote = 0; continue; }
        if (c == '/' && at + 1 < n && s[at+1] == '*') {
            at += 2;
            while (at < n && !(s[at] == '*' && at+1 < n && s[at+1] == '/')) at++;
            if (at < n) at++;
            continue;
        }
        if (c == '\'' || c == '"') quote = c;
        else if (c == '(' || c == '[' || c == '{') depth++;
        else if (c == ')' || c == ']' || c == '}') { if (depth) depth--; }
        else if (!depth && c == wanted) return at;
    }
    return n;
}

/* WHERE THE DECLARATIONS LIVE: an element's style attribute, or a style
 * rule's declarations (rules.c), read again for every question and written
 * back whole, so the text stays the one truth. */
typedef struct {
    os64_dom_t *dom;                    /* the binding the text is read and written through */
    os64_dom_t *work;                   /* the binding the call came in through, charged and checked (§ The work counter) */
    const os64_html_node_t *node;       /* the element, for an attribute's store */
    struct DRule *rule;                 /* the rule, for a rule's store */
    bool quirks;                        /* the reading's mode */
} Store;

static Store store_of_node(os64_dom_t *dom, const os64_html_node_t *node)
{
    os64_dom_t *owner = d_owner(dom,node);
    return (Store){owner, dom, node, NULL, owner->document->quirks == OS64_HTML_QUIRKS};
}

static Store store_of(os64_dom_t *dom, const DValue *entry)
{
    struct DRule *rule = d_more_peek(entry)->rule;
    if (rule == NULL) return store_of_node(dom,entry->target);
    /* A rule's store reads with the mode its sheet's rules were written in,
     * its document's when the sheet was made, because that is the reading
     * its text was made canonical for and the one the cascade reads it with. */
    return (Store){entry->dom, dom, NULL, rule, d_rule_quirks(rule)};
}

/* A walk's end: the `bytes` it passed charged to the call's binding, then
 * `result` returned, or JS_EXCEPTION when the budget's check fails. When
 * `result` is already an exception the bytes are counted and nothing is
 * checked, so the pending exception stands; a count that reached the
 * threshold makes the binding's next call check before it works. */
static JSValue charged(const Store *store, JSContext *ctx, size_t bytes, JSValue result)
{
    if (JS_IsException(result)) { d_work_count(store->work,bytes);return result; }
    if (budget(store->work,ctx,bytes)) return result;
    JS_FreeValue(ctx,result);
    return JS_EXCEPTION;
}

static const char *store_text(const Store *store, size_t *len)
{
    if (store->rule != NULL) {
        const char *text;
        d_rule_declarations(store->rule,&text,len);
        return text;
    }
    const os64_html_attr_t *attr = os64_html_attr(store->node,"style");
    const char *text = attr != NULL ? attr->value : "";
    *len = os64_strlen(text);
    return text;
}

/* The text becomes `text`: JS_UNDEFINED, or JS_EXCEPTION with it pending. */
static JSValue store_set(const Store *store, JSContext *ctx, const char *text, size_t len)
{
    if (store->rule != NULL)
        return d_rule_set_declarations(store->dom,ctx,store->rule,text,len) < 0 ? JS_EXCEPTION : JS_UNDEFINED;
    int64_t status = d_set_attr(store->dom,store->node,"style",text,len,false);
    return status != OS64_HTML_OK ? d_page_error(ctx,status) : JS_UNDEFINED;
}

/* One declaration read: 1 for a valid one, 0 for one the reading refuses,
 * -1 with the quota error thrown. A valid one's longhands are in `sets`,
 * the caller's table for the walk, `*count` of them; `*count` is
 * GARB_DECL_HELD for a value held for var() and 0 for a custom property.
 * Their values point into `out`'s arena. */
static int parse(const Store *store, JSContext *ctx, const char *s, size_t n, garb_parsed_t *out,
                 garb_set_t sets[GARB_SETS_MAX], int32_t *count)
{
    os64_dom_t *dom = store->dom;
    *count = 0;
    garb_status_t result = garb_parse_one_declaration(s,n,out);
    if (result == GARB_NO_MEMORY || result == GARB_TOO_BIG || out->incomplete) {
        d_error(ctx,"QuotaExceededError","Inline style parse quota exceeded");return -1;
    }
    if (result != GARB_OK) return 0;
    if (garb_decl_is_custom(&out->decl)) return 1;
    garb_reading_t how = {.quirks = store->quirks, .modern_off = !dom->options.modern};
    *count = garb_read_declaration(out,&out->decl,how,sets);
    if (out->incomplete) {
        d_error(ctx,"QuotaExceededError","Inline style value quota exceeded");return -1;
    }
    return *count > 0 || *count == GARB_DECL_HELD;
}

/* The index in `sets` of longhand `prop`, -1 for none. */
static int32_t set_of(const garb_set_t *sets, int32_t count, int32_t prop)
{
    for (int32_t k = 0; k < count; k++)
        if ((int32_t)sets[k].prop == prop) return k;
    return -1;
}

static int32_t name_longhand(os64_dom_t *dom, const char *name, size_t length);

/* What a property name stands for in the declarations: a custom property
 * its own name, case kept; any other the longhands it sets (d_longhands),
 * or, when libgarb does not know them, its name ASCII case folded. */
typedef struct {
    const char *name;
    size_t length;
    bool custom;
    int32_t n;
    int32_t props[D_LONGHANDS_MAX];
} Stands;

static bool stands_for(os64_dom_t *dom, JSContext *ctx, const char *name, size_t length, Stands *out)
{
    out->name = name;
    out->length = length;
    out->custom = length >= 2 && name[0] == '-' && name[1] == '-';
    out->n = out->custom ? 0 : d_longhands(dom,name,length,out->props);
    if (out->n < 0) { d_error(ctx,"QuotaExceededError","Inline style name quota exceeded");return false; }
    return true;
}

/* Whether a declaration of `decl` is one that setting or removing `target`
 * takes away: the same custom property; the same name, when libgarb cannot
 * say what either stands for; or longhands every one of which `target`
 * also sets (`margin` covers a `margin-top`; the other way round, split
 * takes the longhand out of the shorthand). */
static bool covered(const Stands *decl, const Stands *target)
{
    if (decl->custom || target->custom)
        return decl->custom && target->custom && decl->length == target->length &&
               os64_memcmp(decl->name,target->name,decl->length) == 0;
    if (decl->n == 0 || target->n == 0) {
        char folded[128];
        if (target->length >= sizeof(folded)) return false;
        os64_memcpy(folded,target->name,target->length);
        folded[target->length] = '\0';
        d_fold(folded);
        return equal(decl->name,decl->length,folded);
    }
    for (int32_t i = 0; i < decl->n; i++) {
        bool in = false;
        for (int32_t k = 0; k < target->n && !in; k++) in = decl->props[i] == target->props[k];
        if (!in) return false;
    }
    return true;
}

/* A read (getPropertyValue, getPropertyPriority, a name's value): the last
 * declaration that answers, an important one over one that is not. A name
 * that stands for one longhand alone (name_longhand: a longhand, an alias
 * or flow-relative name of one) is answered by every declaration that sets
 * that longhand. One whose own name stands for it gives its text as
 * written, except that variation tags are quoted and numbers serialized
 * in specified order. A shorthand gives the longhand's value as libgarb's
 * writer writes it (garb_val_write). A shorthand that cannot answer, because
 * the writer refuses the value, the shorthand does not split
 * (garb_decl_splits) or it is held for var() with no value to write before
 * substitution, answers "": it sets the longhand, so no earlier
 * declaration's value is in force, and its importance is the answer's. Any
 * other name, a shorthand's or a custom property's, is answered by a
 * declaration of that name. */
#define READ_STACK 512
static JSValue read_walk(const Store *store, JSContext *ctx, const char *name, bool priority, size_t *walked)
{
    os64_dom_t *dom = store->dom;
    size_t len, first = 0, last = 0;
    const char *text = store_text(store,&len);
    *walked = len;
    bool found = false, important = false;
    if (len > STYLE_MAX) return d_error(ctx,"QuotaExceededError","Inline style text quota exceeded");
    int32_t longhand = name_longhand(dom,name,os64_strlen(name));
    if (longhand == -2) return d_error(ctx,"QuotaExceededError","Inline style name quota exceeded");
    bool modern_off = !dom->options.modern;
    garb_set_t sets[GARB_SETS_MAX];
    // A serialized answer: written into `stack`, or into
    // `held` when longer. `from_set` says the answer is there, not in `text`.
    char stack[READ_STACK];
    char *held = NULL;
    size_t written = 0;
    bool from_set = false;
    JSValue failed = JS_UNDEFINED;
    for (size_t at = 0; at < len;) {
        size_t end = boundary(text,len,at,';');
        garb_parsed_t parsed = {0};
        int32_t count;
        int valid = parse(store,ctx,text+at,end-at,&parsed,sets,&count);
        if (valid < 0) { failed = JS_EXCEPTION;garb_free(&parsed);break; }
        bool as_written = false;
        if (valid && (!important || parsed.decl.important)) {
            int32_t k = longhand >= 0 && count != 0 ? set_of(sets,count,longhand) : -1;
            int32_t own = longhand >= 0 && (k >= 0 || count == GARB_DECL_HELD) ?
                name_longhand(dom,parsed.decl.name,parsed.decl.len) : -1;
            if (own == -2) { failed = d_error(ctx,"QuotaExceededError","Inline style name quota exceeded");garb_free(&parsed);break; }
            if (longhand < 0) as_written = equal(parsed.decl.name,parsed.decl.len,name);
            else if (own == longhand && (longhand != GARB_FONT_VARIATION_SETTINGS || k < 0)) as_written = true;
            else if (k >= 0 || count == GARB_DECL_HELD) {
                // A held declaration sets the longhand when its name's
                // longhands include it (d_longhands).
                int32_t props[D_LONGHANDS_MAX], n_props = k >= 0 ? 0 : d_longhands(dom,parsed.decl.name,parsed.decl.len,props);
                if (n_props < 0) { failed = d_error(ctx,"QuotaExceededError","Inline style name quota exceeded");garb_free(&parsed);break; }
                bool sets_it = k >= 0;
                for (int32_t i = 0; i < n_props && !sets_it; i++) sets_it = props[i] == longhand;
                size_t n = k >= 0 && (longhand == GARB_FONT_VARIATION_SETTINGS ||
                    garb_decl_splits(&parsed.decl,modern_off,sets,count)) ?
                    garb_val_write((garb_prop_t)longhand,&sets[k].value,NULL,0) : GARB_WRITE_REFUSED;
                if (sets_it && n == GARB_WRITE_REFUSED) {
                    // It cannot answer, and what it sets is in force over
                    // any earlier declaration's value: the answer is empty,
                    // with this declaration's importance.
                    first = last = 0;
                    found = true;
                    from_set = false;
                    important = parsed.decl.important;
                } else if (n != GARB_WRITE_REFUSED) {
                    char *into = n < sizeof(stack) ? stack : d_alloc(dom,n + 1);
                    if (into == NULL) { failed = d_error(ctx,"QuotaExceededError","Inline style value quota exceeded");garb_free(&parsed);break; }
                    garb_val_write((garb_prop_t)longhand,&sets[k].value,into,n + 1);
                    if (held != NULL && held != into) d_free(dom,held);
                    held = into == stack ? NULL : into;
                    written = n;
                    from_set = found = true;
                    important = parsed.decl.important;
                }
            }
        }
        if (as_written) {
            size_t colon = boundary(text,end,at,':');
            first = colon < end ? colon+1 : end;
            last = parsed.decl.important ? boundary(text,end,first,'!') : end;
            while (first < last && space((unsigned char)text[first])) first++;
            while (last > first && space((unsigned char)text[last-1])) last--;
            found = true; important = parsed.decl.important;
            from_set = false;
        }
        garb_free(&parsed);
        at = end < len ? end+1 : len;
    }
    JSValue answer = failed;
    if (!JS_IsException(failed))
        answer = priority ? JS_NewString(ctx,important ? "important" : "") :
                 from_set ? JS_NewStringLen(ctx,held != NULL ? held : stack,written) :
                 JS_NewStringLen(ctx,found ? text+first : "",found ? last-first : 0);
    if (held != NULL) d_free(dom,held);
    return answer;
}

/* THE CHARGE IS MADE WHERE THE WALK ENDS. A walk of the declarations runs
 * inside a function of its own (`_walk`, `_build`), which sets `walked` to
 * the text's length as soon as it has the text (measuring an attribute's
 * passes every byte of it, before a quota is judged or a declaration
 * parsed) and adds what more it parses; its caller checks the call's
 * binding before it and charges `walked` after it, so whatever ended the
 * walk, an answer, a refusal or an exception, no return inside it can skip
 * the charge. */
static JSValue read(const Store *store, JSContext *ctx, const char *name, bool priority)
{
    if (!budget(store->work,ctx,0)) return JS_EXCEPTION;
    size_t walked = 0;
    JSValue answer = read_walk(store,ctx,name,priority,&walked);
    return charged(store,ctx,walked,answer);
}

/* The text a write builds: `cap` bytes at `text`, `used` of them written. */
typedef struct {
    char *text;
    size_t cap, used;
} Text;

/* Room in `out` for `need` more bytes and a NUL after them, the text grown
 * when a split makes it longer than its first size; false with the quota
 * error thrown when that would take it past STYLE_MAX or memory is short. */
static bool text_room(os64_dom_t *dom, JSContext *ctx, Text *out, size_t need)
{
    // The cap first: room already grown may reach past it.
    if (need > STYLE_MAX || out->used + need > STYLE_MAX) {
        d_error(ctx,"QuotaExceededError","Inline style text quota exceeded");
        return false;
    }
    if (out->used + need < out->cap) return true;
    size_t cap = out->cap * 2 > out->used + need + 1 ? out->cap * 2 : out->used + need + 1;
    char *grown = d_alloc(dom,cap);
    if (grown == NULL) { d_error(ctx,"QuotaExceededError","Inline style edit quota exceeded");return false; }
    os64_memcpy(grown,out->text,out->used);
    d_free(dom,out->text);
    out->text = grown;
    out->cap = cap;
    return true;
}

/* One longhand of a split written into `out`: `name:value;`, with
 * `!important` when its shorthand had it. 1 when the writer refuses the
 * value (nothing of it is kept), 2 when written, -1 with the quota error
 * thrown. */
static int split_one(os64_dom_t *dom, JSContext *ctx, Text *out, const garb_set_t *set, bool important)
{
    const char *longhand = garb_prop_name(set->prop);
    size_t length = os64_strlen(longhand), mark = out->used;
    if (!text_room(dom,ctx,out,length + 1)) return -1;
    os64_memcpy(out->text + out->used,longhand,length);
    out->used += length;
    out->text[out->used++] = ':';
    size_t n = garb_val_write(set->prop,&set->value,out->text + out->used,out->cap - out->used);
    if (n == GARB_WRITE_REFUSED) { out->used = mark;return 1; }
    if (out->used + n + 11 >= out->cap) {
        if (!text_room(dom,ctx,out,n + 11)) return -1;
        garb_val_write(set->prop,&set->value,out->text + out->used,out->cap - out->used);
    }
    out->used += n;
    if (important) { os64_memcpy(out->text + out->used,"!important",10);out->used += 10; }
    out->text[out->used++] = ';';
    return 2;
}

/* A declaration split around a write's target: one that sets some of the
 * target's longhands but not all is written into `out`, in its own place,
 * as each longhand it sets that the target does not, keeping its
 * !important; in the order its name lists them (`decl`, d_longhands, the
 * list's order), then any more its reading set. 2 when split. 1 when it is
 * to be copied whole, with nothing of it written: it shares no longhand
 * with the target, it does not split (garb_decl_splits), or the writer
 * refuses one of its values. -1 with the quota error thrown. */
static int split(const Store *store, JSContext *ctx, Text *out, const garb_decl_t *d, const garb_set_t *sets,
                 int32_t count, const Stands *decl, const Stands *target)
{
    bool in_target[GARB_SETS_MAX], taken[GARB_SETS_MAX], shared = false;
    for (int32_t k = 0; k < count; k++) {
        in_target[k] = taken[k] = false;
        for (int32_t i = 0; i < target->n && !in_target[k]; i++) in_target[k] = (int32_t)sets[k].prop == target->props[i];
        shared |= in_target[k];
    }
    if (!shared || !garb_decl_splits(d,!store->dom->options.modern,sets,count)) return 1;
    size_t mark = out->used;
    for (int32_t pass = 0; pass < 2; pass++)
        for (int32_t i = 0; i < (pass == 0 ? decl->n : count); i++) {
            int32_t k = pass == 0 ? set_of(sets,count,decl->props[i]) : i;
            if (k < 0 || taken[k]) continue;
            taken[k] = true;
            if (in_target[k]) continue;
            int written = split_one(store->dom,ctx,out,&sets[k],d->important);
            if (written != 2) { out->used = mark;return written; }
        }
    return 2;
}

/* A write's new text built into `*built` (its `text` NULL when there is
 * nothing to store: a value or priority the reading refuses, a removal
 * that matched nothing, or an exception, which is returned pending). */
static JSValue write_build(const Store *store, JSContext *ctx, const char *name, const char *value,
                           const char *priority, Text *built, size_t *walked)
{
    os64_dom_t *dom = store->dom;
    size_t name_len = os64_strlen(name), value_len = os64_strlen(value);
    if (name_len == 0 || name_len > 128) return JS_UNDEFINED;
    for (size_t i = 0; i < name_len; i++)
        if (!(name[i] == '-' || name[i] == '_' || (name[i]>='a' && name[i]<='z') ||
              (name[i]>='A' && name[i]<='Z') || (i && name[i]>='0' && name[i]<='9'))) return JS_UNDEFINED;
    bool important = equal(priority,os64_strlen(priority),"important");
    if (*priority && !important && value_len != 0) return JS_UNDEFINED;
    size_t old_len;
    const char *old = store_text(store,&old_len);
    *walked = old_len;
    if (old_len > STYLE_MAX || value_len > STYLE_MAX || old_len + value_len + name_len + 16 > STYLE_MAX)
        return d_error(ctx,"QuotaExceededError","Inline style text quota exceeded");
    // The declarations the new one takes the place of (covered): any whose
    // longhands it sets all of, its own name's among them, a shorthand's
    // longhands and narrower shorthands (`border` takes `border-top`), and
    // a name libgarb maps onto the same longhand (`margin-inline-start`
    // and `margin-left`: DEBTS.md). A shorthand that sets some of its
    // longhands but not all is split around it (split).
    Stands target;
    if (!stands_for(dom,ctx,name,name_len,&target)) return JS_EXCEPTION;
    Text out = {d_alloc(dom,old_len + value_len + name_len + 16),old_len + value_len + name_len + 16,0};
    if (out.text == NULL) return d_error(ctx,"QuotaExceededError","Inline style edit quota exceeded");
    garb_set_t sets[GARB_SETS_MAX];
    bool removed = false;   // a declaration taken away or split
    for (size_t at = 0; at < old_len;) {
        size_t end = boundary(old,old_len,at,';');
        garb_parsed_t parsed = {0};
        int32_t count;
        int valid = parse(store,ctx,old+at,end-at,&parsed,sets,&count);
        Stands decl;
        int kept = 1;       // 1 copied whole, 0 taken away, 2 split
        if (valid > 0 && !stands_for(dom,ctx,parsed.decl.name,parsed.decl.len,&decl)) valid = -1;
        else if (valid > 0 && covered(&decl,&target)) kept = 0;
        else if (valid > 0 && count > 0 && !target.custom)
            kept = split(store,ctx,&out,&parsed.decl,sets,count,&decl,&target);
        garb_free(&parsed);
        if (valid < 0 || kept < 0) { d_free(dom,out.text);return JS_EXCEPTION; }
        if (kept != 1) removed = true;
        if (kept == 1 && end > at) {
            if (!text_room(dom,ctx,&out,end - at + 1)) { d_free(dom,out.text);return JS_EXCEPTION; }
            os64_memcpy(out.text+out.used,old+at,end-at);out.used += end-at;out.text[out.used++] = ';';
        }
        at = end < old_len ? end+1 : old_len;
    }
    // A removal that matched nothing changes nothing: the attribute is not
    // rewritten and no mutation record is queued (CSSOM's removeProperty
    // updates the style attribute only when it removed a declaration).
    if (value_len == 0 && !removed) { d_free(dom,out.text);return JS_UNDEFINED; }
    if (value_len != 0 && !text_room(dom,ctx,&out,name_len + value_len + 12)) { d_free(dom,out.text);return JS_EXCEPTION; }
    char *text = out.text;
    size_t used = out.used;
    if (value_len != 0) {
        size_t start = used;
        os64_memcpy(text+used,name,name_len);used += name_len;text[used++] = ':';
        os64_memcpy(text+used,value,value_len);used += value_len;
        *walked += used - start;
        garb_parsed_t parsed = {0};
        int32_t count;
        int valid = parse(store,ctx,text+start,used-start,&parsed,sets,&count);
        bool embedded_priority = parsed.decl.important;
        garb_free(&parsed);
        if (valid <= 0 || embedded_priority) { d_free(dom,text);return valid < 0 ? JS_EXCEPTION : JS_UNDEFINED; }
        if (important) { os64_memcpy(text+used,"!important",10);used += 10; }
        text[used++] = ';';
    }
    text[used] = '\0';
    *built = (Text){text,out.cap,used};
    return JS_UNDEFINED;
}

/* A write: the binding checked, the new text built and the walk charged
 * (THE CHARGE IS MADE WHERE THE WALK ENDS, above), then the text stored and
 * what it cost charged, so a call that fails the check stores nothing. */
static JSValue write(const Store *store, JSContext *ctx, const char *name, const char *value,
                     const char *priority)
{
    if (!budget(store->work,ctx,0)) return JS_EXCEPTION;
    Text built = {0};
    size_t walked = 0;
    JSValue result = write_build(store,ctx,name,value,priority,&built,&walked);
    result = charged(store,ctx,walked + built.used,result);
    if (built.text == NULL || JS_IsException(result)) {
        if (built.text != NULL) d_free(store->dom,built.text);
        return result;
    }
    JSValue status = store_set(store,ctx,built.text,built.used);
    d_free(store->dom,built.text);
    return charged(store,ctx,built.used,status);
}

JSValue d_style_write(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *node, const char *name,
                      const char *value)
{
    Store store = store_of_node(dom,node);
    return write(&store,ctx,name,value,"");
}

/* THE LIST (CSSOM § The CSSStyleDeclaration Interface: the declarations,
 * by index): each valid declaration in order, a custom property by its name
 * as written and any other as the longhands it stands for (`margin: 0` is
 * margin-top, -right, -bottom and -left), each name once, at the place it
 * first appears. A name whose longhands libgarb cannot list is left out.
 * The store is read again for every question, as classList reads its
 * attribute. The entry `want` is put in `*out` as a string (none for
 * UINT32_MAX, or one past the end); the answer is the list's length, or -1
 * with an exception pending. */
static int64_t list_walk(const Store *store, JSContext *ctx, uint32_t want, JSValue *out, size_t *walked)
{
    os64_dom_t *dom = store->dom;
    size_t len;
    const char *text = store_text(store,&len);
    *walked = len;
    if (len > STYLE_MAX) { d_error(ctx,"QuotaExceededError","Inline style text quota exceeded");return -1; }
    // The custom names met so far, end to end in `names`: together no
    // longer than the text they came from.
    char *names = d_alloc(dom,len + 1);
    size_t *ends = d_alloc(dom,(len / 2 + 1) * sizeof(*ends));
    if (names == NULL || ends == NULL) {
        if (names != NULL) d_free(dom,names);
        if (ends != NULL) d_free(dom,ends);
        d_error(ctx,"QuotaExceededError","Inline style list quota exceeded");
        return -1;
    }
    bool seen[GARB_NPROPS];
    os64_memset(seen,0,sizeof(seen));
    garb_set_t sets[GARB_SETS_MAX];
    int64_t count = 0;
    size_t ncustom = 0, used = 0;
    for (size_t at = 0; at < len && count >= 0;) {
        size_t end = boundary(text,len,at,';');
        garb_parsed_t parsed = {0};
        int32_t nsets;
        int valid = parse(store,ctx,text+at,end-at,&parsed,sets,&nsets);
        Stands s;
        if (valid > 0 && !stands_for(dom,ctx,parsed.decl.name,parsed.decl.len,&s)) valid = -1;
        if (valid < 0) {
            count = -1;
        } else if (valid > 0 && s.custom) {
            bool met = false;
            for (size_t i = 0, from = 0; i < ncustom && !met; from = ends[i++])
                met = ends[i] - from == s.length && os64_memcmp(names + from,s.name,s.length) == 0;
            if (!met) {
                if (count == want) *out = JS_NewStringLen(ctx,s.name,s.length);
                os64_memcpy(names + used,s.name,s.length);
                used += s.length;
                ends[ncustom++] = used;
                count++;
            }
        } else if (valid > 0) {
            for (int32_t i = 0; i < s.n; i++) {
                // A longhand the Modern Web arc added is no name at all
                // with its switch off, inside a shorthand as much as alone.
                const char *longhand = garb_prop_name((garb_prop_t)s.props[i]);
                if (seen[s.props[i]] || !garb_prop_known(longhand,os64_strlen(longhand),!dom->options.modern))
                    continue;
                seen[s.props[i]] = true;
                if (count == want) *out = JS_NewString(ctx,longhand);
                count++;
            }
        }
        garb_free(&parsed);
        at = end < len ? end+1 : len;
    }
    d_free(dom,names);
    d_free(dom,ends);
    return count;
}

static int64_t listed(const Store *store, JSContext *ctx, uint32_t want, JSValue *out)
{
    if (!budget(store->work,ctx,0)) return -1;
    size_t walked = 0;
    int64_t count = list_walk(store,ctx,want,out,&walked);
    return JS_IsException(charged(store,ctx,walked,count < 0 ? JS_EXCEPTION : JS_UNDEFINED)) ? -1 : count;
}

/* THE NAMES (MEMBERS.md § The style object): every name a declaration
 * answers to is its own data property, {value, writable, enumerable,
 * configurable}, as Chrome's are, made by the exotic methods below when
 * asked and never stored: a drawn name's value is what getPropertyValue
 * reads, an undrawn name's "". Two tables hold the names: kDrawn, every
 * name garb_prop_name_at enumerates that libgarb knows, learned once
 * (libgarb's own table, not a copy of it), `modern` marking one known only
 * with the Modern Web switch on; and kUndrawn (style_undrawn.h), answered
 * only under a Chrome agent (MEMBERS.md § What is keyed on the Chrome
 * agent). Every spelling of every name (CSSOM § 6.6.1: the camel-cased
 * attribute, the webkit-cased one of a `-webkit-` name, and the dashed
 * one) is a key of one hash table, made with them, so a property key is
 * found by its own bytes, with no conversion and, for most keys that are
 * no name, no comparison.
 *
 * The tables are the process's, learned by the first install and read
 * after it with no lock. That is sound because only a window's binding
 * installs the style object (CSSStyleDeclaration is [Exposed=Window], so
 * a worker's binding, on a thread of its own, never does: WORKERS.md),
 * and a program makes its windows' bindings on the one thread that owns
 * them, so the thread that reads the tables is the one that learned them.
 * A second thread making window bindings would need the learning under a
 * lock, or done before that thread starts. */
#include "style_undrawn.h"
#define DRAWN_MAX 512
#define UNDRAWN_COUNT ((int32_t)(sizeof(kUndrawn) / sizeof(kUndrawn[0])))
typedef struct {
    int16_t at;
    bool modern;
    uint16_t listed;    /* its listed spelling, in kSpellings */
} DDrawn;
static DDrawn kDrawn[DRAWN_MAX];
static int32_t kDrawnCount = -1;
static uint16_t kUndrawnListed[UNDRAWN_COUNT];

/* The spellings, NUL-terminated, one after another, and the hash table of
 * them: an entry is the name's table (drawn or undrawn), its index there,
 * and where its spelling starts; `length` 0 is an empty slot. */
#define SPELLINGS_CAP 49152
#define KEYS_CAP 4096
static char kSpellings[SPELLINGS_CAP];
static uint32_t kSpellingsUsed;
typedef struct {
    uint32_t hash;
    uint16_t spelling;
    uint8_t length;
    bool undrawn;
    int16_t at;         /* kDrawn's index, or kUndrawn's */
} DStyleName;
static DStyleName kKeys[KEYS_CAP];

static uint32_t name_hash(const char *s, size_t n)
{
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < n; i++) h = (h ^ (uint8_t)s[i]) * 16777619u;
    return h;
}

/* `dashed` spelled camel case into `out` (at least D_STYLE_NAME_CAP), its
 * `-webkit-` prefix as `Webkit`, or with `webkit` as `webkit`. */
static void spelled(const char *dashed, char *out, bool webkit)
{
    size_t at = 0, i = 0;
    if (os64_memcmp(dashed,"-webkit-",8) == 0) { os64_memcpy(out,webkit ? "webkit" : "Webkit",6);at = 6;i = 7; }
    for (; dashed[i] != '\0'; i++) {
        if (dashed[i] == '-' && dashed[i+1] != '\0') out[at++] = (char)(dashed[++i] - ('a'-'A'));
        else out[at++] = dashed[i];
    }
    out[at] = '\0';
}

/* A spelling kept, -1 when the store is full. */
static int32_t spelling_keep(const char *text)
{
    size_t n = os64_strlen(text) + 1;
    if (kSpellingsUsed + n > SPELLINGS_CAP || kSpellingsUsed > UINT16_MAX) return -1;
    os64_memcpy(kSpellings + kSpellingsUsed,text,n);
    kSpellingsUsed += (uint32_t)n;
    return (int32_t)(kSpellingsUsed - n);
}

/* A key added, or found already there; its spelling's start, -1 when the
 * tables are full. */
static int32_t key_add(const char *text, bool undrawn, int32_t at)
{
    size_t n = os64_strlen(text);
    uint32_t hash = name_hash(text,n);
    for (uint32_t probe = 0; probe < KEYS_CAP; probe++) {
        DStyleName *slot = &kKeys[(hash + probe) & (KEYS_CAP - 1)];
        if (slot->length == 0) {
            int32_t spelling = spelling_keep(text);
            if (spelling < 0) return -1;
            *slot = (DStyleName){hash, (uint16_t)spelling, (uint8_t)n, undrawn, (int16_t)at};
            return spelling;
        }
        // One name's camel and dashed spellings are the same word when it
        // has no dash: it is one key.
        if (slot->hash == hash && slot->length == n && os64_memcmp(kSpellings + slot->spelling,text,n) == 0)
            return slot->spelling;
    }
    return -1;
}

/* Every spelling of one name, and where its listed one (Chrome lists the
 * camel-cased one, a `-webkit-` name's webkit-cased) starts in `listed`. */
static int name_add(const char *dashed, bool undrawn, int32_t at, uint16_t *listed)
{
    char camel[D_STYLE_NAME_CAP];
    if (os64_strlen(dashed) >= D_STYLE_NAME_CAP - 1) return -1;
    spelled(dashed,camel,false);
    if (key_add(dashed,undrawn,at) < 0 || key_add(camel,undrawn,at) < 0) return -1;
    spelled(dashed,camel,true);
    int32_t kept = key_add(camel,undrawn,at);
    if (kept < 0) return -1;
    *listed = (uint16_t)kept;
    return 0;
}

static const DStyleName *name_find(const char *text, size_t n)
{
    if (n == 0 || n >= D_STYLE_NAME_CAP) return NULL;
    uint32_t hash = name_hash(text,n);
    for (uint32_t probe = 0; probe < KEYS_CAP; probe++) {
        const DStyleName *slot = &kKeys[(hash + probe) & (KEYS_CAP - 1)];
        if (slot->length == 0) return NULL;
        if (slot->hash == hash && slot->length == n && os64_memcmp(kSpellings + slot->spelling,text,n) == 0) return slot;
    }
    return NULL;
}

/* The longhand a name stands for alone under this binding (d_name_longhand),
 * its `length` bytes compared ASCII case folded: -1 for any other name, a
 * custom property's and one this binding does not answer to among them; -2
 * on no memory. A read asks it of its name and of each declaration that
 * may answer, so it costs a fold and one probe of the spellings. */
static int32_t name_longhand(os64_dom_t *dom, const char *name, size_t length)
{
    char folded[D_STYLE_NAME_CAP];
    if (kDrawnCount < 0 || length == 0 || length >= sizeof(folded)) return -1;
    for (size_t i = 0; i < length; i++)
        folded[i] = name[i] >= 'A' && name[i] <= 'Z' ? (char)(name[i] + ('a' - 'A')) : name[i];
    const DStyleName *found = name_find(folded,length);
    if (found == NULL || found->undrawn || (!dom->options.modern && kDrawn[found->at].modern)) return -1;
    return d_name_longhand(dom,kDrawn[found->at].at);
}

/* The listing's order (Chrome's): by listed spelling, as strcmp orders
 * them; kDrawnOrder and kUndrawnOrder index the two tables so. */
static int16_t kDrawnOrder[DRAWN_MAX];
static int16_t kUndrawnOrder[UNDRAWN_COUNT];

static const char *drawn_listed(int32_t k) { return kSpellings + kDrawn[k].listed; }
static const char *undrawn_listed(int32_t k) { return kSpellings + kUndrawnListed[k]; }

static void order_learn(int16_t *order, int32_t count, const char *(*listed)(int32_t))
{
    for (int32_t k = 0; k < count; k++) {
        int32_t at = k;
        while (at > 0 && os64_strcmp(listed(order[at-1]),listed(k)) > 0) { order[at] = order[at-1];at--; }
        order[at] = (int16_t)k;
    }
}

static int drawn_learn(void)
{
    if (kDrawnCount >= 0) return 0;
    int32_t count = 0;
    const char *name;
    for (int32_t k = 0; (name = garb_prop_name_at(k)) != NULL; k++) {
        size_t length = os64_strlen(name);
        if (count == DRAWN_MAX || k > INT16_MAX) return -1;
        if (!garb_prop_known(name,length,false)) continue;
        kDrawn[count] = (DDrawn){(int16_t)k, !garb_prop_known(name,length,true), 0};
        if (name_add(name,false,count,&kDrawn[count].listed) < 0) return -1;
        count++;
    }
    for (int32_t k = 0; k < UNDRAWN_COUNT; k++)
        if (name_add(kUndrawn[k],true,k,&kUndrawnListed[k]) < 0) return -1;
    order_learn(kDrawnOrder,count,drawn_listed);
    order_learn(kUndrawnOrder,UNDRAWN_COUNT,undrawn_listed);
    kDrawnCount = count;
    return 0;
}

int d_style_key(os64_dom_t *dom, JSContext *ctx, JSAtom atom, DStyleKey *key)
{
    key->kind = D_STYLE_NONE;
    key->index = 0;
    key->at = -1;
    key->spelled = false;
    JSValue text = JS_AtomToValue(ctx,atom);
    if (JS_IsException(text)) return -1;
    if (JS_IsSymbol(text)) { JS_FreeValue(ctx,text);return 0; }
    size_t length;
    const char *name = JS_ToCStringLen(ctx,&length,text);
    JS_FreeValue(ctx,text);
    if (name == NULL) return -1;
    // WebIDL's array index: digits, no leading zero, below 2^32 - 1.
    uint64_t index = 0;
    bool numeric = length != 0 && !(name[0] == '0' && length != 1);
    for (size_t i = 0; numeric && i < length; i++) {
        if (name[i] < '0' || name[i] > '9' || index > (UINT32_MAX - 1u) / 10u) numeric = false;
        else if ((index = index * 10 + (unsigned)(name[i] - '0')) >= UINT32_MAX) numeric = false;
    }
    const DStyleName *found = numeric || kDrawnCount < 0 ? NULL : name_find(name,length);
    key->spelled = found != NULL;
    if (numeric) {
        key->kind = D_STYLE_INDEX;
        key->index = (uint32_t)index;
    } else if (found != NULL && !found->undrawn && (dom->options.modern || !kDrawn[found->at].modern)) {
        key->kind = D_STYLE_DRAWN;
        key->at = kDrawn[found->at].at;
    } else if (found != NULL && found->undrawn && dom->chrome_major != 0) {
        key->kind = D_STYLE_UNDRAWN;
        key->at = found->at;
    }
    JS_FreeCString(ctx,name);
    return 0;
}

/* `object`'s ordinary keys that spell a name, under this agent or another
 * (DStyleKey.spelled), in place at the front of the
 * table the engine hands back (*ordinary, which the caller frees with
 * JS_FreePropertyEnum, all *total of it); how many, or -1 with an exception
 * pending. The own-names hook answers nothing while D_STYLE_LISTING is set,
 * so the engine lists the shape's keys alone. */
static int64_t ordinary_names(os64_dom_t *dom, JSContext *ctx, JSValueConst object, uint8_t *shadow,
                              JSPropertyEnum **ordinary, uint32_t *total)
{
    *shadow |= D_STYLE_LISTING;
    int got = JS_GetOwnPropertyNames(ctx,ordinary,total,object,JS_GPN_STRING_MASK);
    *shadow &= (uint8_t)~D_STYLE_LISTING;
    if (got < 0) return -1;
    uint32_t names = 0;
    for (uint32_t i = 0; i < *total; i++) {
        DStyleKey key;
        if (d_style_key(dom,ctx,(*ordinary)[i].atom,&key) < 0) return -1;
        if (!key.spelled) continue;
        JSPropertyEnum held = (*ordinary)[names];
        (*ordinary)[names++] = (*ordinary)[i];
        (*ordinary)[i] = held;
    }
    return names;
}

int d_style_names(os64_dom_t *dom, JSContext *ctx, JSValueConst object, uint8_t *shadow, uint32_t indices,
                  JSPropertyEnum **table, uint32_t *length)
{
    bool undrawn = dom->chrome_major != 0;
    JSPropertyEnum *ordinary = NULL;
    uint32_t total = 0;
    int64_t over = 0;
    if (*shadow & D_STYLE_SHADOWED) {
        over = ordinary_names(dom,ctx,object,shadow,&ordinary,&total);
        if (over < 0) { JS_FreePropertyEnum(ctx,ordinary,total);return -1; }
        // None left over a name: the next listing reads no ordinary keys.
        if (over == 0) *shadow &= (uint8_t)~D_STYLE_SHADOWED;
    }
    size_t count = indices + (size_t)(kDrawnCount > 0 ? kDrawnCount : 0) + (undrawn ? UNDRAWN_COUNT : 0);
    JSPropertyEnum *entries = js_malloc(ctx,(count ? count : 1) * sizeof(*entries));
    if (entries == NULL) { JS_FreePropertyEnum(ctx,ordinary,total);return -1; }
    uint32_t used = 0;
    for (; used < indices; used++) {
        entries[used].is_enumerable = true;
        if ((entries[used].atom = JS_NewAtomUInt32(ctx,used)) == JS_ATOM_NULL) goto fail;
    }
    /* The names in the listing's order: the two tables' orders merged. */
    int32_t d = 0, u = 0;
    for (;;) {
        while (d < kDrawnCount && !dom->options.modern && kDrawn[kDrawnOrder[d]].modern) d++;
        const char *a = d < kDrawnCount ? drawn_listed(kDrawnOrder[d]) : NULL;
        const char *b = undrawn && u < UNDRAWN_COUNT ? undrawn_listed(kUndrawnOrder[u]) : NULL;
        if (a == NULL && b == NULL) break;
        const char *take = a != NULL && (b == NULL || os64_strcmp(a,b) < 0) ? a : b;
        if (take == a) d++;
        else u++;
        entries[used].is_enumerable = true;
        if ((entries[used].atom = JS_NewAtom(ctx,take)) == JS_ATOM_NULL) goto fail;
        bool listed = true;
        for (int64_t i = 0; listed && i < over; i++) listed = ordinary[i].atom != entries[used].atom;
        if (listed) used++;
        else JS_FreeAtom(ctx,entries[used].atom);
    }
    JS_FreePropertyEnum(ctx,ordinary,total);
    *table = entries;
    *length = used;
    return 0;
fail:
    while (used != 0) JS_FreeAtom(ctx,entries[--used].atom);
    js_free(ctx,entries);
    JS_FreePropertyEnum(ctx,ordinary,total);
    return -1;
}

/* A style object's entry, NULL for one whose binding has let it go: what
 * a key is to it needs only the binding's switches, and only a key that is
 * the declaration's needs the binding open (style_receiver). */
static DValue *style_entry(JSValueConst object)
{
    JSClassID id;
    return JS_GetAnyOpaque(object,&id);
}

static DValue *style_receiver(JSContext *ctx, JSValueConst object)
{
    DValue *entry = style_entry(object);
    if (entry == NULL) { d_error(ctx,"InvalidStateError","Inline style object is closed");return NULL; }
    return d_context(entry->dom,ctx,OS64_JS_ABI_ID) ? entry : NULL;
}

/* A name's value: what getPropertyValue reads for a drawn one, "" for an
 * undrawn one. */
static JSValue name_read(DValue *entry, JSContext *ctx, const DStyleKey *key)
{
    if (key->kind == D_STYLE_UNDRAWN) return JS_NewString(ctx,"");
    Store store = store_of(entry->dom,entry);
    return read(&store,ctx,garb_prop_name_at(key->at),false);
}

/* A name set, as CSSOM's attribute setter: the value converted to a
 * string, null to the empty string ([LegacyNullToEmptyString]), and
 * written as setProperty writes it; an undrawn name keeps nothing. */
static int name_write(DValue *entry, JSContext *ctx, const DStyleKey *key, JSValueConst value)
{
    os64_dom_t *dom = entry->dom;
    if (!budget(dom,ctx,0)) return -1;
    DString text = {0};
    if (!JS_IsNull(value) && !d_string(dom,ctx,value,&text)) return -1;
    JSValue result = JS_UNDEFINED;
    // CSSOM makes the attributes [CEReactions]: what the write queues on
    // the element runs before the set returns, as a wrapped setter's does.
    if (key->kind == D_STYLE_DRAWN && d_reactions_push(dom,ctx) == 0) {
        Store store = store_of(dom,entry);
        result = write(&store,ctx,garb_prop_name_at(key->at),text.data != NULL ? text.data : "","");
        if (d_reactions_pop(dom,ctx) < 0 && !JS_IsException(result)) {
            JS_FreeValue(ctx,result);
            result = JS_EXCEPTION;
        }
    } else if (key->kind == D_STYLE_DRAWN) {
        result = JS_EXCEPTION;
    }
    d_string_free(dom,&text);
    if (JS_IsException(result)) return -1;
    JS_FreeValue(ctx,result);
    return 1;
}

/* The list's indices (WebIDL's indexed getter), read-only and live, as
 * classList's are, and the names. */
static int style_own_property(JSContext *ctx, JSPropertyDescriptor *desc, JSValueConst object, JSAtom atom)
{
    DValue *entry = style_entry(object);
    DStyleKey key;
    if (entry == NULL) return 0;
    if (d_style_key(entry->dom,ctx,atom,&key) < 0) return -1;
    if (key.kind == D_STYLE_NONE) return 0;
    if ((entry = style_receiver(ctx,object)) == NULL) return -1;
    JSValue value = JS_UNDEFINED;
    if (key.kind == D_STYLE_INDEX) {
        Store store = store_of(entry->dom,entry);
        int64_t count = listed(&store,ctx,key.index,&value);
        if (count < 0 || JS_IsException(value)) { JS_FreeValue(ctx,value);return -1; }
        if (key.index >= count) return 0;
        if (desc == NULL) { JS_FreeValue(ctx,value);return 1; }
        desc->flags = JS_PROP_ENUMERABLE | JS_PROP_CONFIGURABLE;
    } else {
        if (desc == NULL) return 1;
        value = name_read(entry,ctx,&key);
        if (JS_IsException(value)) return -1;
        desc->flags = JS_PROP_ENUMERABLE | JS_PROP_CONFIGURABLE | JS_PROP_WRITABLE;
    }
    desc->value = value;
    desc->getter = JS_UNDEFINED;
    desc->setter = JS_UNDEFINED;
    return 1;
}

static int style_own_names(JSContext *ctx, JSPropertyEnum **table, uint32_t *length, JSValueConst object)
{
    DValue *entry = style_entry(object);
    if (entry != NULL && (entry->style_shadow & D_STYLE_LISTING)) {
        *table = NULL;
        *length = 0;
        return 0;
    }
    if ((entry = style_receiver(ctx,object)) == NULL) return -1;
    JSValue none = JS_UNDEFINED;
    Store store = store_of(entry->dom,entry);
    int64_t count = listed(&store,ctx,UINT32_MAX,&none);
    if (count < 0) return -1;
    if (count > UINT32_MAX - 2 * DRAWN_MAX - UNDRAWN_COUNT) {
        d_error(ctx,"QuotaExceededError","Too many declarations");
        return -1;
    }
    return d_style_names(entry->dom,ctx,object,&entry->style_shadow,(uint32_t)count,table,length);
}

/* ECMAScript's refusal of a set: a define on an object that takes no key,
 * with the engine's own reading of whether this set throws. A closed
 * declaration has no document's guard, so it refuses on one of its own. */
static int set_refused(JSContext *ctx, JSValueConst guard, JSAtom atom, JSValueConst value, int throws)
{
    if (JS_IsObject(guard))
        return JS_DefineProperty(ctx,guard,atom,value,JS_UNDEFINED,JS_UNDEFINED,JS_PROP_HAS_VALUE | throws);
    JSValue own = JS_NewObject(ctx);
    if (JS_IsException(own) || JS_PreventExtensions(ctx,own) < 0) { JS_FreeValue(ctx,own); return -1; }
    int result = JS_DefineProperty(ctx,own,atom,value,JS_UNDEFINED,JS_UNDEFINED,JS_PROP_HAS_VALUE | throws);
    JS_FreeValue(ctx,own);
    return result;
}

int d_style_set_on_receiver(JSContext *ctx, JSValueConst guard, JSAtom atom, JSValueConst value,
                            JSValueConst receiver, int flags)
{
    int throws = flags & (JS_PROP_THROW | JS_PROP_THROW_STRICT);
    if (!JS_IsObject(receiver)) return set_refused(ctx,guard,atom,value,throws);
    JSPropertyDescriptor desc;
    int has = JS_GetOwnProperty(ctx,&desc,receiver,atom);
    if (has < 0) return -1;
    if (has) {
        bool refused = (desc.flags & JS_PROP_GETSET) || !(desc.flags & JS_PROP_WRITABLE);
        JS_FreeValue(ctx,desc.value);
        JS_FreeValue(ctx,desc.getter);
        JS_FreeValue(ctx,desc.setter);
        if (refused) return set_refused(ctx,guard,atom,value,throws);
        return JS_DefineProperty(ctx,receiver,atom,value,JS_UNDEFINED,JS_UNDEFINED,JS_PROP_HAS_VALUE | throws);
    }
    return JS_DefineProperty(ctx,receiver,atom,value,JS_UNDEFINED,JS_UNDEFINED,
                             JS_PROP_C_W_E | JS_PROP_HAS_VALUE | JS_PROP_HAS_WRITABLE | JS_PROP_HAS_ENUMERABLE |
                             JS_PROP_HAS_CONFIGURABLE | throws);
}

/* A set writes a name through the declaration, once (without this hook the
 * engine would read the name's value to learn it is writable, then
 * define it), and refuses an index. Through another receiver a present
 * index is assigned onto the receiver (d_style_set_on_receiver); a name,
 * an absent index and anything else are the prototype's, as storage.c's
 * set is, which for a name the prototype chain does not hold ends on the
 * receiver as Chrome's does. With no prototype, the receiver takes it by
 * the same assignment, as Chrome's does. */
static int style_set(JSContext *ctx, JSValueConst object, JSAtom atom, JSValueConst value,
                     JSValueConst receiver, int flags)
{
    DValue *entry = style_entry(object);
    DStyleKey key = {.kind = D_STYLE_NONE};
    if (entry != NULL && d_style_key(entry->dom,ctx,atom,&key) < 0) return -1;
    bool own = JS_IsObject(receiver) && JS_VALUE_GET_PTR(receiver) == JS_VALUE_GET_PTR(object);
    if (own && key.kind != D_STYLE_NONE) {
        if ((entry = style_receiver(ctx,object)) == NULL) return -1;
        if (key.kind == D_STYLE_INDEX)
            return JS_DefineProperty(ctx,entry->dom->index_guard->value,atom,value,JS_UNDEFINED,JS_UNDEFINED,
                                     JS_PROP_HAS_VALUE | (flags & (JS_PROP_THROW | JS_PROP_THROW_STRICT)));
        return name_write(entry,ctx,&key,value);
    }
    if (key.kind == D_STYLE_INDEX) {
        int present = style_own_property(ctx,NULL,object,atom);
        if (present < 0) return -1;
        if (present) return d_style_set_on_receiver(ctx,entry->dom->index_guard->value,atom,value,receiver,flags);
    }
    JSValue prototype = JS_GetPrototype(ctx,object);
    if (JS_IsException(prototype)) return -1;
    if (JS_IsNull(prototype))
        return d_style_set_on_receiver(ctx,entry != NULL ? entry->dom->index_guard->value : JS_UNDEFINED,atom,
                                       value,receiver,flags);
    int result = JS_SetPropertyInternal(ctx,prototype,atom,JS_DupValue(ctx,value),receiver,flags);
    JS_FreeValue(ctx,prototype);
    return result;
}

/* defineProperty, as Chrome answers it (the kit's cold-read capture): an
 * index is refused (the guard). A name given an accessor becomes an
 * ordinary property over it until that is deleted, enumerable and
 * configurable unless the define says otherwise (d_style_over_name), and
 * the listing leaves the name to the engine's ordinary keys
 * (D_STYLE_SHADOWED). A name given
 * anything else is set when a value is given, and the define succeeds with
 * the name's attributes as they were: configurable, enumerable and
 * writable stay true whatever was asked. Any other key is ordinary. */
static int style_define(JSContext *ctx, JSValueConst object, JSAtom atom, JSValueConst value,
                        JSValueConst getter, JSValueConst setter, int flags)
{
    DValue *entry = style_entry(object);
    DStyleKey key = {.kind = D_STYLE_NONE};
    if (entry != NULL && d_style_key(entry->dom,ctx,atom,&key) < 0) return -1;
    bool accessor = (flags & (JS_PROP_HAS_GET | JS_PROP_HAS_SET)) != 0;
    if (key.kind == D_STYLE_INDEX || (key.kind != D_STYLE_NONE && !accessor)) {
        if ((entry = style_receiver(ctx,object)) == NULL) return -1;
        if (key.kind == D_STYLE_INDEX)
            return JS_DefineProperty(ctx,entry->dom->index_guard->value,atom,value,getter,setter,
                                     flags | JS_PROP_NO_EXOTIC);
        return flags & JS_PROP_HAS_VALUE ? name_write(entry,ctx,&key,value) : 1;
    }
    int result = JS_DefineProperty(ctx,object,atom,value,getter,setter,d_style_over_name(&key,flags));
    if (result > 0 && key.spelled) entry->style_shadow |= D_STYLE_SHADOWED;
    return result;
}

int d_style_over_name(const DStyleKey *key, int flags)
{
    flags |= JS_PROP_NO_EXOTIC;
    if (key->kind != D_STYLE_DRAWN && key->kind != D_STYLE_UNDRAWN) return flags;
    if (!(flags & JS_PROP_HAS_ENUMERABLE)) flags |= JS_PROP_HAS_ENUMERABLE | JS_PROP_ENUMERABLE;
    if (!(flags & JS_PROP_HAS_CONFIGURABLE)) flags |= JS_PROP_HAS_CONFIGURABLE | JS_PROP_CONFIGURABLE;
    return flags;
}

/* Object.preventExtensions, seal and freeze are refused (TypeError; false
 * to Reflect), as Chrome refuses them, on a style object and a computed
 * declaration alike: the names and indices are the declaration's to
 * change, and an object that says it can take no new key while the
 * declaration it stands for may gain an index would be telling a lie. */
int d_style_prevent_extensions(JSContext *ctx, JSValueConst object)
{
    (void)ctx; (void)object;
    return 0;
}

/* delete: a name answers true and stays; an index that is there refuses. */
static int style_delete(JSContext *ctx, JSValueConst object, JSAtom atom)
{
    DValue *entry = style_entry(object);
    DStyleKey key;
    if (entry == NULL) return 1;
    if (d_style_key(entry->dom,ctx,atom,&key) < 0) return -1;
    if (key.kind != D_STYLE_INDEX) return 1;
    int present = style_own_property(ctx,NULL,object,atom);
    return present < 0 ? -1 : !present;
}

JSClassExoticMethods d_style_exotic = {
    .get_own_property = style_own_property, .get_own_property_names = style_own_names,
    .define_own_property = style_define, .delete_property = style_delete, .set_property = style_set,
    .prevent_extensions = d_style_prevent_extensions,
};

static JSValue member(JSContext *ctx, JSValueConst self, int argc,
                       JSValueConst *argv, int magic, JSValue *data)
{
    os64_dom_t *dom = d_callback(ctx,data,OS64_JS_ABI_ID);
    if (dom == NULL) return JS_EXCEPTION;
    DValue *entry = JS_GetOpaque(self,dom->style_class);
    bool set = (magic & D_SET) != 0; magic &= ~D_SET;
    // A computed declaration shares this prototype and answers for itself.
    if (entry == NULL && JS_GetOpaque(self,dom->computed_class) != NULL) {
        static const DDeclMember kComputed[] = {
            [S_TEXT - S_TEXT] = D_DECL_TEXT, [S_GET - S_TEXT] = D_DECL_GET, [S_SET - S_TEXT] = D_DECL_SET,
            [S_REMOVE - S_TEXT] = D_DECL_REMOVE, [S_PRIORITY - S_TEXT] = D_DECL_PRIORITY,
            [S_LENGTH - S_TEXT] = D_DECL_LENGTH, [S_ITEM - S_TEXT] = D_DECL_ITEM, [S_PARENT - S_TEXT] = D_DECL_PARENT,
        };
        return d_computed_member(dom,ctx,self,argc,argv,magic < S_TEXT ? D_DECL_NAME : kComputed[magic - S_TEXT],
                                 magic,set);
    }
    if (entry == NULL) return JS_ThrowTypeError(ctx,"Expected an inline style object");
    if (!budget(dom,ctx,0)) return JS_EXCEPTION;
    Store store = store_of(dom,entry);
    dom = store.dom;
    // An inline style belongs to no rule; a rule's style to its rule.
    if (magic == S_PARENT) return store.rule != NULL ? d_rule_parent(ctx,store.rule) : JS_NULL;
    if (magic == S_LENGTH || magic == S_ITEM) {
        // item(index) is WebIDL's unsigned long: wrapped, as ToUint32
        // wraps, and the empty string past the end (CSSOM).
        uint32_t index = UINT32_MAX;
        if (magic == S_ITEM) {
            int32_t given;
            if (argc < 1) return JS_ThrowTypeError(ctx,"item needs an index");
            if (JS_ToInt32(ctx,&given,argv[0]) < 0) return JS_EXCEPTION;
            index = (uint32_t)given;
        }
        JSValue value = JS_UNDEFINED;
        int64_t count = listed(&store,ctx,index,&value);
        if (count < 0) { JS_FreeValue(ctx,value);return JS_EXCEPTION; }
        if (magic == S_LENGTH) return JS_NewInt64(ctx,count);
        return JS_IsUndefined(value) ? JS_NewString(ctx,"") : value;
    }
    if (magic == S_TEXT) {
        if (!set) {
            size_t length;
            const char *text = store_text(&store,&length);
            if (length > STYLE_MAX)
                return charged(&store,ctx,length,d_error(ctx,"QuotaExceededError","Inline style text quota exceeded"));
            return charged(&store,ctx,length,JS_NewStringLen(ctx,text,length));
        }
        DString value = {0};
        if (!d_string(dom,ctx,argc > 0 ? argv[0] : JS_UNDEFINED,&value)) return JS_EXCEPTION;
        JSValue status = value.length > STYLE_MAX ? d_page_error(ctx,-OS64_PAGE_REASON_TOO_LONG) :
            store_set(&store,ctx,value.data,value.length);
        size_t stored = value.length;
        d_string_free(dom,&value);
        return charged(&store,ctx,stored,status);
    }
    DString name = {0}, value = {0}, priority = {0};
    const char *property = magic < S_TEXT ? garb_prop_name_at(magic) : NULL;
    if (property == NULL) {
        if (argc < 1) return JS_ThrowTypeError(ctx,"Missing CSS property name");
        if (!d_string(dom,ctx,argv[0],&name)) return JS_EXCEPTION;
        if (!(name.data[0] == '-' && name.data[1] == '-')) d_fold(name.data);
        property = name.data;
    }
    JSValue result;
    if (magic == S_REMOVE) {
        result = read(&store,ctx,property,false);
        if (!JS_IsException(result)) {
            JSValue changed = write(&store,ctx,property,"","");
            if (JS_IsException(changed)) { JS_FreeValue(ctx,result);result = changed; }
        }
    } else if (!set && magic != S_SET) result = read(&store,ctx,property,magic == S_PRIORITY);
    else {
        int value_at = magic == S_SET ? 1 : 0;
        if (argc <= value_at) result = JS_ThrowTypeError(ctx,"Missing CSS property value");
        // A name's attribute takes null as the empty string (CSSOM's
        // [LegacyNullToEmptyString]), which removes the declaration.
        else if (set && JS_IsNull(argv[value_at])) result = write(&store,ctx,property,"","");
        else if (!d_string(dom,ctx,argv[value_at],&value)) result = JS_EXCEPTION;
        else if (magic == S_SET && argc > 2 && !d_string(dom,ctx,argv[2],&priority)) result = JS_EXCEPTION;
        else result = write(&store,ctx,property,value.data,priority.data != NULL ? priority.data : "");
    }
    d_string_free(dom,&name);d_string_free(dom,&value);d_string_free(dom,&priority);
    return result;
}

JSValue d_style(os64_dom_t *dom, JSContext *ctx, JSValueConst self)
{
    const os64_html_node_t *node = d_node(dom,ctx,self);
    if (node == NULL) return JS_EXCEPTION;
    DValue *owner = d_find(dom,node);
    dom = owner->dom;
    os64_js_outcome_t outcome;
    ctx = os64_js_realm_context(dom->realm, OS64_JS_ABI_ID, &outcome);
    if (ctx == NULL) return JS_EXCEPTION;
    if (d_more_peek(owner)->style != NULL) return JS_DupValue(ctx,d_more_peek(owner)->style->value);
    DValueMore *more = d_more(dom,ctx,owner);
    if (more == NULL) return JS_EXCEPTION;
    JSValue object = JS_NewObjectClass(ctx,dom->style_class);
    DValue *entry = d_retain(dom,ctx,object);
    if (entry == NULL) return JS_EXCEPTION;
    entry->target = node;
    os64_html_hold(dom->document,node);
    d_view_keep(owner,entry);
    JS_SetOpaque(object,entry);
    more->style = entry;
    return JS_DupValue(ctx,object);
}

int d_style_install(os64_dom_t *dom, JSContext *ctx)
{
    JSValue prototype = JS_NewObject(ctx);
    dom->style_prototype = d_retain(dom,ctx,prototype);
    if (dom->style_prototype == NULL) return -1;
    JS_SetClassProto(ctx,dom->style_class,JS_DupValue(ctx,prototype));
    /* Every name is the declaration's own (THE NAMES, above), so the
     * prototype holds CSSStyleDeclaration's members alone, cssFloat among
     * them: `float` is a word JavaScript once reserved, so CSSOM names its
     * attribute cssFloat as well, and Chrome keeps it on the prototype. */
    if (drawn_learn() < 0) return -1;
    if (d_accessor(dom,ctx,prototype,"cssFloat",member,GARB_FLOAT,true) < 0) return -1;
    // The list (listed): its length, item() and an iterator over it; and
    // parentRule, which an inline style has none of.
    if (d_accessor(dom,ctx,prototype,"length",member,S_LENGTH,false) < 0 ||
        d_method(dom,ctx,prototype,"item",member,1,S_ITEM) < 0 ||
        d_accessor(dom,ctx,prototype,"parentRule",member,S_PARENT,false) < 0 ||
        d_iterable(ctx,prototype,false) < 0) return -1;
    if (d_accessor(dom,ctx,prototype,"cssText",member,S_TEXT,true) < 0 ||
        d_method(dom,ctx,prototype,"getPropertyValue",member,1,S_GET) < 0 ||
        d_method(dom,ctx,prototype,"getPropertyPriority",member,1,S_PRIORITY) < 0 ||
        d_method(dom,ctx,prototype,"setProperty",member,2,S_SET) < 0) return -1;
    return d_method(dom,ctx,prototype,"removeProperty",member,1,S_REMOVE);
}
