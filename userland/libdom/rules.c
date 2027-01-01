#include "internal.h"
#include "garb/garb.h"
#include "garb/cascade.h"
#include "garb/select.h"
#include "garb/values.h"

/* A STYLE SHEET'S RULES (CSSOM § 6.4; SHEET_RULES.md § 5): CSSStyleSheet's
 * cssRules (and its old name `rules`), insertRule and deleteRule; the live
 * CSSRuleList; a rule as a CSSRule of its kind; a style rule's selectorText
 * and style.
 *
 * A sheet's rules are made from its text the first time a script asks for
 * them: the text is parsed, every top-level rule the cascade reads is kept
 * as its canonical text (garb_rule_write, whose text a cascade reads as it
 * reads the rule, garb/cascade.h), and the parse is freed. libdom keeps no
 * parsed CSS. Once a script has inserted, deleted or edited a rule, the
 * sheet is CHANGED: the host reads it from its rules' texts joined
 * (os64_dom_sheet_text, os64_dom_adopted) in place of the element's text,
 * or reads no text when they cannot be joined, never the text from before
 * the change; and every change touches the sheet's tree when it is one a
 * host reads, the window's document or a shadow tree connected to it,
 * since the host restyles when the document's version moves. A made
 * document's sheet touches nothing (sheet_touch).
 *
 * A `style` or `link` element's sheet object stands for its element's sheet
 * until that sheet is made again, which CSSOM does at every update of the
 * element's style block: a `style`'s children or text change or its type is
 * set or removed; a `link`'s disabled is put on, its href or type takes
 * another value or it stops naming a sheet; or either, or a
 * shadow-including ancestor of it, is taken out of its tree. A media or
 * title is a reference to the attribute (HTML § 4.2.6), so writing one
 * makes no new sheet. Then the object is DETACHED: the element no longer
 * names it, its ownerNode reads null, it keeps the rules it had, and the
 * element's next `sheet` is a new object. The document's listener does that
 * (sheet_watch), and it only moves pointers.
 *
 * A sheet's DISABLED FLAG (CSSOM § 6.1) lives here too, for an element's
 * sheet and a constructed one alike: the host leaves a sheet with it set
 * out of the cascade. It goes with the object, so a sheet made again starts
 * enabled, and a rule changed or a text replaced leaves it as it was.
 *
 * Rules and lists are views (VIEWS, internal.h): a rule's wrapper holds its
 * sheet while it is listed (it IS parentStyleSheet), the list holds its
 * sheet, a rule's style holds the rule; each stays in the registry until
 * teardown, as every wrapper here does. DEBTS.md books what grows with
 * that.
 *
 * One row of the Modern Web table, naming CSSRule, CSSRuleList and the
 * eight rule interfaces on window, after the sheets row, whose
 * CSSStyleSheet.prototype it adds to. */

struct DRule {
    struct DRule *prev, *next;          /* on its binding's `rules`, from birth to free */
    garb_rule_kind_t kind;              /* never NONE, CHARSET or SHORT */
    garb_reading_t how;                 /* the reading its text was written for */
    char *text;                         /* NUL-terminated */
    size_t len;
    size_t selector_len;                /* STYLE: text[0, selector_len) is the selector list */
    size_t decl_at, decl_len;           /* STYLE: the declarations, trimmed */
    DValue *sheet;                      /* the sheet's entry while listed; NULL once out */
    DValue *wrapper, *style;            /* registry entries, made when first asked for */
    JSValue css_text, selector_text;    /* made at the first read, dropped at a change and at drain */
};

/* A sheet's rules, on its entry (DValueMore.rules): an element's sheet's
 * made with the sheet, a constructed sheet's when a rule call or its
 * disabled flag first needs them. */
struct DSheetRules {
    struct DRule **rule;
    size_t n, cap;
    bool read;                          /* false: no records from the text yet (Unread) */
    bool changed;                       /* a script inserted, deleted or edited a rule */
    bool detached;                      /* its element's sheet was made again */
    bool disabled;                      /* CSSOM's disabled flag */
    garb_reading_t how;                 /* its document's reading, taken when it was made */
    uint64_t key, generation;           /* an element's sheet's; a constructed one's are its DSheetText's */
    char *joined;                       /* the host's text, made when it asks */
    size_t joined_len;
    uint64_t joined_generation;
    bool joined_made;
    DValue *list;                       /* the CSSRuleList, made when first asked for */
    os64_dom_t *owned_by;               /* the binding whose owned list holds it, or NULL */
    size_t owned_at;
};

/* The interfaces a listed rule is one of, by kind, with CSSRule.type's
 * value for each (the layer rules have no constant: 0). */
static const struct {
    garb_rule_kind_t kind;
    const char *name;
    int type;
} kKinds[D_RULE_INTERFACES] = {
    {GARB_RULE_STYLE, "CSSStyleRule", 1}, {GARB_RULE_IMPORT, "CSSImportRule", 3},
    {GARB_RULE_MEDIA, "CSSMediaRule", 4}, {GARB_RULE_FONT_FACE, "CSSFontFaceRule", 5},
    {GARB_RULE_KEYFRAMES, "CSSKeyframesRule", 7}, {GARB_RULE_SUPPORTS, "CSSSupportsRule", 12},
    {GARB_RULE_LAYER_BLOCK, "CSSLayerBlockRule", 0}, {GARB_RULE_LAYER_STATEMENT, "CSSLayerStatementRule", 0},
};

static JSClassID rule_slot, list_slot;

enum { R_CSS_RULES, R_INSERT, R_DELETE, R_LENGTH, R_ITEM, R_CSS_TEXT, R_TYPE, R_PARENT_SHEET, R_PARENT_RULE,
       R_SELECTOR, R_STYLE };

static int kind_slot(garb_rule_kind_t kind)
{
    for (int i = 0; i < D_RULE_INTERFACES; i++)
        if (kKinds[i].kind == kind) return i;
    return -1;
}

static bool space(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f'; }

static bool linked(const DValue *sheet)
{
    const os64_html_node_t *n = sheet->target;
    return n != NULL && n->ns == OS64_HTML_NS_HTML && n->tag == OS64_HTML_TAG_LINK;
}

/* The reading a cascade of `node`'s document makes (its mode and the
 * Modern Web switch); a constructed sheet's is its constructor
 * document's (d_sheet_document), and NULL reads as the window's. */
static garb_reading_t reading_of(os64_dom_t *dom, const os64_html_node_t *node)
{
    os64_html_quirks_t quirks = node == NULL || d_window_document(dom, node)
        ? (os64_html_quirks_t)dom->document->quirks : d_made_quirks(dom, d_node_document(dom, node));
    return (garb_reading_t){.quirks = quirks == OS64_HTML_QUIRKS, .modern_off = !dom->options.modern};
}

/* ── Rules' records ──────────────────────────────────────────────────── */

typedef struct {
    char *text;
    size_t len, selector_len, decl_at, decl_len;
} DRuleText;

/* A scratch buffer the writer is called into, grown to the longest rule. */
typedef struct {
    char *buf;
    size_t cap;
} DScratch;

/* `source`, of kind `kind`, written as its canonical text into an exact
 * copy in `out`. A style rule's text is its selectors, " {", its
 * declarations and " }" (garb_rule_write's layout), so its selector list
 * is found by writing the list alone, never by scanning the text for a
 * brace a string may hold. GARB_OK, or the writer's refusal, or
 * GARB_NO_MEMORY when this binding could not hold the text. */
static garb_status_t rule_text(os64_dom_t *dom, garb_parsed_t *owner, const garb_rule_t *source,
                               garb_rule_kind_t kind, garb_reading_t how, DScratch *scratch, DRuleText *out)
{
    size_t len = 0;
    garb_status_t status = garb_rule_write(owner, source, how, scratch->buf, scratch->cap, &len);
    if (status == GARB_OK && len >= scratch->cap) {
        size_t grown = scratch->cap * 2 > len ? scratch->cap * 2 : len + 1;
        char *bigger = d_alloc_kind(dom, grown, OS64_DOM_MEM_TEXT);
        if (bigger == NULL) return GARB_NO_MEMORY;
        d_free(dom, scratch->buf);
        scratch->buf = bigger;
        scratch->cap = grown;
        status = garb_rule_write(owner, source, how, scratch->buf, scratch->cap, &len);
    }
    if (status != GARB_OK) return status;
    *out = (DRuleText){0};
    if (kind == GARB_RULE_STYLE) {
        garb_selectors_t *list = garb_selectors_parse(owner, source->prelude, source->nprelude,
                                                      how.quirks ? OS64_HTML_QUIRKS : OS64_HTML_NO_QUIRKS,
                                                      how.modern_off);
        if (list == NULL) return owner->incomplete ? GARB_NO_MEMORY : GARB_INVALID;
        size_t at = garb_selectors_write(list, NULL, 0);
        if (at + 4 > len || os64_memcmp(scratch->buf + at, " {", 2) != 0 ||
            os64_memcmp(scratch->buf + len - 2, " }", 2) != 0)
            return GARB_INVALID;
        size_t first = at + 2, last = len - 2;
        while (first < last && space(scratch->buf[first])) first++;
        while (last > first && space(scratch->buf[last - 1])) last--;
        out->selector_len = at;
        out->decl_at = first;
        out->decl_len = last - first;
    }
    out->text = d_alloc_kind(dom, len + 1, OS64_DOM_MEM_TEXT);
    if (out->text == NULL) return GARB_NO_MEMORY;
    os64_memcpy(out->text, scratch->buf, len);
    out->text[len] = '\0';
    out->len = len;
    return GARB_OK;
}

static struct DRule *rule_new(os64_dom_t *dom, garb_rule_kind_t kind, garb_reading_t how, const DRuleText *text)
{
    struct DRule *rule = d_alloc(dom, sizeof(*rule));
    if (rule == NULL) return NULL;
    os64_memset(rule, 0, sizeof(*rule));
    rule->kind = kind;
    rule->how = how;
    rule->text = text->text;
    rule->len = text->len;
    rule->selector_len = text->selector_len;
    rule->decl_at = text->decl_at;
    rule->decl_len = text->decl_len;
    rule->css_text = JS_UNDEFINED;
    rule->selector_text = JS_UNDEFINED;
    rule->next = dom->rules;
    if (dom->rules != NULL) dom->rules->prev = rule;
    dom->rules = rule;
    return rule;
}

static void rule_strings_drop(os64_dom_t *dom, struct DRule *rule)
{
    JS_FreeValueRT(dom->engine, rule->css_text);
    JS_FreeValueRT(dom->engine, rule->selector_text);
    rule->css_text = JS_UNDEFINED;
    rule->selector_text = JS_UNDEFINED;
}

/* A rule nothing can reach any more: never wrapped, and out of its list. */
static void rule_free(os64_dom_t *dom, struct DRule *rule)
{
    rule_strings_drop(dom, rule);
    if (rule->prev != NULL) rule->prev->next = rule->next;
    else dom->rules = rule->next;
    if (rule->next != NULL) rule->next->prev = rule->prev;
    d_free(dom, rule->text);
    d_free(dom, rule);
}

/* A rule taken out of its list: its parentStyleSheet reads null from now
 * on, so its wrapper lets go of the sheet; one never wrapped is freed. */
static void rule_unlist(os64_dom_t *dom, struct DRule *rule)
{
    rule->sheet = NULL;
    if (rule->wrapper != NULL) d_view_release(dom->engine, rule->wrapper);
    else rule_free(dom, rule);
}

static bool list_room(os64_dom_t *dom, struct DSheetRules *r)
{
    if (r->n < r->cap) return true;
    size_t grown = r->cap ? r->cap * 2 : 8;
    if (grown > SIZE_MAX / sizeof(*r->rule)) return false;
    struct DRule **bigger = d_alloc(dom, grown * sizeof(*bigger));
    if (bigger == NULL) return false;
    if (r->n != 0) os64_memcpy(bigger, r->rule, r->n * sizeof(*bigger));
    d_free(dom, r->rule);
    r->rule = bigger;
    r->cap = grown;
    return true;
}

/* Room is the caller's (list_room). */
static void list_put(struct DSheetRules *r, struct DRule *rule, size_t at)
{
    for (size_t i = r->n; i > at; i--) r->rule[i] = r->rule[i - 1];
    r->rule[at] = rule;
    r->n++;
}

static void list_take(struct DSheetRules *r, size_t at)
{
    for (size_t i = at; i + 1 < r->n; i++) r->rule[i] = r->rule[i + 1];
    r->n--;
}

/* ── A sheet's state ─────────────────────────────────────────────────── */

static struct DSheetRules *sheet_rules_new(os64_dom_t *dom, garb_reading_t how)
{
    struct DSheetRules *r = d_alloc(dom, sizeof(*r));
    if (r == NULL) return NULL;
    os64_memset(r, 0, sizeof(*r));
    r->how = how;
    return r;
}

struct DSheetRules *d_sheet_rules_make(os64_dom_t *dom, const os64_html_node_t *node)
{
    struct DSheetRules *r = sheet_rules_new(dom, reading_of(dom, node));
    if (r != NULL) r->key = ++dom->sheet_keys;
    return r;
}

/* The sheet's records, a constructed sheet's made now when it has none;
 * NULL with an exception pending. */
static struct DSheetRules *rules_of(JSContext *ctx, DValue *sheet)
{
    struct DSheetRules *r = d_more_peek(sheet)->rules;
    if (r != NULL) return r;
    os64_dom_t *dom = sheet->dom;
    DValueMore *more = d_more(dom, ctx, sheet);
    if (more == NULL) return NULL;
    r = sheet_rules_new(dom, reading_of(dom, d_sheet_document(sheet)));
    if (r == NULL) {
        d_error(ctx, "QuotaExceededError", "DOM sheet quota exceeded");
        return NULL;
    }
    more->rules = r;
    return r;
}

bool d_sheet_detached(const DValue *sheet)
{
    const struct DSheetRules *r = d_more_peek(sheet)->rules;
    return r != NULL && r->detached;
}

static uint64_t sheet_generation(const DValue *sheet, const struct DSheetRules *r)
{
    uint64_t generation = r->generation;
    if (d_sheet_constructed(sheet)) (void)d_sheet_text(sheet, NULL, NULL, &generation);
    return generation;
}

/* The sheet's tree learns that what its sheets say, or which of them
 * apply, changed: the root of
 * the element's tree (the document or a shadow root), or every root
 * adopting a constructed sheet, each only when it is a root a host reads:
 * the window's document, or a shadow root its host connects to it. A sheet
 * in a made document touches nothing (d_sheet_root_touch), since no host
 * reads one and its nodes share the window's version. A Detached sheet is
 * no tree's. A touch tells no listener (html.h), so no change here comes
 * back to sheet_watch. */
static void sheet_touch(DValue *sheet, const struct DSheetRules *r)
{
    if (r->detached) return;
    if (d_sheet_constructed(sheet)) {
        d_adopters_touch(sheet->dom, sheet);
        return;
    }
    const os64_html_node_t *root = sheet->target;
    while (root->parent != NULL) root = root->parent;
    d_sheet_root_touch(sheet->dom, root);
}

static void sheet_changed(DValue *sheet, struct DSheetRules *r)
{
    r->changed = true;
    if (d_sheet_constructed(sheet)) d_sheet_text_changed(sheet);
    else r->generation++;
    sheet_touch(sheet, r);
}

bool d_sheet_disabled(const DValue *sheet)
{
    const struct DSheetRules *r = d_more_peek(sheet)->rules;
    return r != NULL && r->disabled;
}

/* Setting the value the flag has moves no version, so the host rebuilds
 * nothing for it. The rules' generation stays: the sheet's text is what it
 * was, and the host keeps its parse. */
int d_sheet_set_disabled(JSContext *ctx, DValue *sheet, bool disabled)
{
    if (d_sheet_disabled(sheet) == disabled) return 0;
    struct DSheetRules *r = rules_of(ctx, sheet);
    if (r == NULL) return -1;
    r->disabled = disabled;
    sheet_touch(sheet, r);
    return 0;
}

/* Every listed rule out, the records as if never read: what replace and
 * replaceSync do to a constructed sheet's rules. Its disabled flag stays. */
void d_sheet_rules_reset(os64_dom_t *dom, DValue *sheet)
{
    struct DSheetRules *r = d_more_peek(sheet)->rules;
    if (r == NULL) return;
    for (size_t i = 0; i < r->n; i++) rule_unlist(dom, r->rule[i]);
    r->n = 0;
    r->read = false;
    r->changed = false;
}

/* UNREAD TO READ: the sheet's text is parsed and each rule the cascade
 * reads listed, an @import only among those the cascade counts
 * (garb_sheet_imports: those before any rule but @charset, a @layer
 * statement or another @import, which are exactly a prefix of the IMPORT
 * kind's rules) and never in a constructed sheet, whose replace ignores
 * @import (CSSOM). A style element's text is its Text children's data in
 * order, as the host reads it; a Detached sheet never read has no text of
 * its own any more, and reads empty. 0, or -1 with a QuotaExceededError
 * pending and no records kept. */
static int sheet_read(JSContext *ctx, DValue *sheet, struct DSheetRules *r)
{
    if (r->read) return 0;
    os64_dom_t *dom = sheet->dom;
    bool constructed = d_sheet_constructed(sheet);
    const char *text = "";
    size_t len = 0;
    char *joined = NULL;
    if (constructed) {
        text = d_sheet_text(sheet, &len, NULL, NULL);
    } else if (!r->detached) {
        const os64_html_node_t *only = NULL;
        size_t pieces = 0;
        for (const os64_html_node_t *x = sheet->target->first_child; x != NULL; x = x->next)
            if (x->kind == OS64_HTML_TEXT) { only = x; pieces++; len += x->text_len; }
        if (pieces == 1) text = only->text;
        else if (pieces > 1) {
            joined = d_alloc_kind(dom, len + 1, OS64_DOM_MEM_TEXT);
            if (joined == NULL) goto quota;
            size_t at = 0;
            for (const os64_html_node_t *x = sheet->target->first_child; x != NULL; x = x->next)
                if (x->kind == OS64_HTML_TEXT) { os64_memcpy(joined + at, x->text, x->text_len); at += x->text_len; }
            joined[len] = '\0';
            text = joined;
        }
    }
    if (len == 0) {
        r->read = true;
        return 0;
    }
    garb_parsed_t parse = {0};
    DScratch scratch = {d_alloc_kind(dom, 256, OS64_DOM_MEM_TEXT), 256};
    if (scratch.buf == NULL || garb_parse_sheet_text(text, len, &parse) != GARB_OK || parse.incomplete) goto failed;
    int32_t imports = constructed ? 0 : garb_sheet_imports(&parse, NULL, 0), taken = 0;
    for (int32_t i = 0; i < parse.nitems; i++) {
        if (parse.items[i].kind != GARB_ITEM_RULE) continue;
        const garb_rule_t *source = parse.items[i].rule;
        garb_rule_kind_t kind = garb_rule_kind(&parse, source, r->how);
        if (kind == GARB_RULE_SHORT) goto failed;
        if (kind == GARB_RULE_NONE || kind == GARB_RULE_CHARSET) continue;
        if (kind == GARB_RULE_IMPORT && taken++ >= imports) continue;
        DRuleText one;
        if (rule_text(dom, &parse, source, kind, r->how, &scratch, &one) != GARB_OK) goto failed;
        struct DRule *rule = list_room(dom, r) ? rule_new(dom, kind, r->how, &one) : NULL;
        if (rule == NULL) {
            d_free(dom, one.text);
            goto failed;
        }
        list_put(r, rule, r->n);
        rule->sheet = sheet;
    }
    garb_free(&parse);
    d_free(dom, scratch.buf);
    d_free(dom, joined);
    r->read = true;
    return 0;
failed:
    for (size_t i = 0; i < r->n; i++) rule_free(dom, r->rule[i]);
    r->n = 0;
    garb_free(&parse);
    d_free(dom, scratch.buf);
    d_free(dom, joined);
quota:
    d_error(ctx, "QuotaExceededError", "DOM sheet rules quota exceeded");
    return -1;
}

/* ── A rule made again ───────────────────────────────────────────────── */

/* A style rule's text made from a selector list and declarations, each
 * parsed as component values and put together as a rule by hand (a
 * prelude and a block), never spliced as text: a `}` in either is a value
 * inside the part it was given for, as CSSOM parses each. The TEXT is the
 * writer's, which keeps it from closing anything: a selector list holding
 * one is no selector list (0), and a declaration whose value holds one
 * outside its own blocks is left out (garb_rule_write, garb/cascade.h).
 * 1 made (in *out), 0 the selector list is no selector list, -1 with a
 * QuotaExceededError pending. */
static int style_text(os64_dom_t *dom, JSContext *ctx, garb_reading_t how, const char *selectors,
                      size_t selectors_len, const char *declarations, size_t declarations_len, DRuleText *out)
{
    garb_parsed_t prelude = {0}, block = {0};
    DScratch scratch = {NULL, 0};
    int result = -1;
    if (garb_parse_values(selectors, selectors_len, &prelude) != GARB_OK || prelude.incomplete ||
        garb_parse_values(declarations, declarations_len, &block) != GARB_OK || block.incomplete)
        goto done;
    garb_rule_t rule = {.prelude = prelude.values, .nprelude = prelude.nvalues, .has_block = true,
                        .block = block.values, .nblock = block.nvalues};
    garb_rule_kind_t kind = garb_rule_kind(&block, &rule, how);
    if (kind == GARB_RULE_SHORT) goto done;
    if (kind != GARB_RULE_STYLE) {
        result = 0;
        goto done;
    }
    scratch.cap = selectors_len + declarations_len + 64;
    scratch.buf = d_alloc_kind(dom, scratch.cap, OS64_DOM_MEM_TEXT);
    if (scratch.buf != NULL && rule_text(dom, &block, &rule, kind, how, &scratch, out) == GARB_OK) result = 1;
done:
    garb_free(&prelude);
    garb_free(&block);
    d_free(dom, scratch.buf);
    if (result < 0) d_error(ctx, "QuotaExceededError", "DOM rule quota exceeded");
    return result;
}

/* The rule's text becomes `text`; a listed rule's sheet changes with it. */
static void rule_retext(os64_dom_t *dom, struct DRule *rule, const DRuleText *text)
{
    d_free(dom, rule->text);
    rule->text = text->text;
    rule->len = text->len;
    rule->selector_len = text->selector_len;
    rule->decl_at = text->decl_at;
    rule->decl_len = text->decl_len;
    rule_strings_drop(dom, rule);
    if (rule->sheet != NULL) sheet_changed(rule->sheet, rule->sheet->more->rules);
}

void d_rule_declarations(const struct DRule *rule, const char **text, size_t *len)
{
    *text = rule->text + rule->decl_at;
    *len = rule->decl_len;
}

bool d_rule_quirks(const struct DRule *rule)
{
    return rule->how.quirks;
}

int d_rule_set_declarations(os64_dom_t *dom, JSContext *ctx, struct DRule *rule, const char *text, size_t len)
{
    DRuleText made;
    int status = style_text(dom, ctx, rule->how, rule->text, rule->selector_len, text, len, &made);
    if (status < 0) return -1;
    /* The selector list was this rule's own, which reads back as one. */
    if (status > 0) rule_retext(dom, rule, &made);
    return 0;
}

JSValue d_rule_parent(JSContext *ctx, const struct DRule *rule)
{
    return rule->wrapper != NULL ? JS_DupValue(ctx, rule->wrapper->value) : JS_NULL;
}

/* ── Wrappers ────────────────────────────────────────────────────────── */

/* The rule's wrapper, made the first time, a view held by its sheet. */
static JSValue rule_wrapper(JSContext *ctx, DValue *sheet, struct DRule *rule)
{
    if (rule->wrapper != NULL) return JS_DupValue(ctx, rule->wrapper->value);
    os64_dom_t *dom = sheet->dom;
    int slot = kind_slot(rule->kind);
    if (slot < 0 || dom->rule_prototypes[slot] == NULL) return JS_ThrowTypeError(ctx, "Unknown rule kind");
    JSValue object = JS_NewObjectProtoClass(ctx, dom->rule_prototypes[slot]->value, os64_js_class_id(&rule_slot));
    DValue *entry = d_retain(dom, ctx, object);
    if (entry == NULL) return JS_EXCEPTION;
    DValueMore *more = d_more(dom, ctx, entry);
    if (more == NULL) {
        d_unretain(dom, ctx, entry);
        return JS_EXCEPTION;
    }
    more->rule = rule;
    d_view_keep(sheet, entry);
    JS_SetOpaque(object, entry);
    rule->wrapper = entry;
    return JS_DupValue(ctx, object);
}

/* A style rule's `style`: a CSSStyleDeclaration over its declarations
 * (style.c's rule store), made once, a view held by the rule. */
static JSValue rule_style(JSContext *ctx, DValue *wrapper, struct DRule *rule)
{
    if (rule->style != NULL) return JS_DupValue(ctx, rule->style->value);
    os64_dom_t *dom = wrapper->dom;
    JSValue object = JS_NewObjectProtoClass(ctx, dom->style_prototype->value, dom->style_class);
    DValue *entry = d_retain(dom, ctx, object);
    if (entry == NULL) return JS_EXCEPTION;
    DValueMore *more = d_more(dom, ctx, entry);
    if (more == NULL) {
        d_unretain(dom, ctx, entry);
        return JS_EXCEPTION;
    }
    more->rule = rule;
    d_view_keep(wrapper, entry);
    JS_SetOpaque(object, entry);
    rule->style = entry;
    return JS_DupValue(ctx, object);
}

static JSValue rule_list(JSContext *ctx, DValue *sheet, struct DSheetRules *r)
{
    if (r->list != NULL) return JS_DupValue(ctx, r->list->value);
    os64_dom_t *dom = sheet->dom;
    JSValue object = JS_NewObjectProtoClass(ctx, dom->rule_list_prototype->value, os64_js_class_id(&list_slot));
    DValue *entry = d_retain(dom, ctx, object);
    if (entry == NULL) return JS_EXCEPTION;
    d_view_keep(sheet, entry);
    JS_SetOpaque(object, entry);
    r->list = entry;
    return JS_DupValue(ctx, object);
}

/* A CSSRuleList's sheet: the object it holds (its view holder). */
static DValue *list_sheet(const DValue *list)
{
    return list != NULL && list->holder != NULL
        ? JS_GetOpaque(JS_MKPTR(JS_TAG_OBJECT, list->holder), d_sheet_class()) : NULL;
}

/* The sheet's mark: the count it holds on its element's wrapper, and the
 * registry values it owns, its list's and its listed rules' wrappers'. A
 * rule taken out is no longer its sheet's to report. */
static void sheet_mark(JSRuntime *rt, JSValueConst value, JS_MarkFunc *mark)
{
    const DValue *entry = JS_GetOpaque(value, JS_GetClassID(value));
    if (entry == NULL) return;
    d_view_mark(rt, entry, mark);
    const struct DSheetRules *r = d_more_peek(entry)->rules;
    if (r == NULL) return;
    if (r->list != NULL) JS_MarkValue(rt, r->list->value, mark);
    for (size_t i = 0; i < r->n; i++)
        if (r->rule[i]->wrapper != NULL) JS_MarkValue(rt, r->rule[i]->wrapper->value, mark);
}

/* A rule wrapper's mark: its sheet while listed, and its style's value. */
static void rule_mark(JSRuntime *rt, JSValueConst value, JS_MarkFunc *mark)
{
    const DValue *entry = JS_GetOpaque(value, JS_GetClassID(value));
    if (entry == NULL) return;
    d_view_mark(rt, entry, mark);
    const struct DRule *rule = d_more_peek(entry)->rule;
    if (rule != NULL && rule->style != NULL) JS_MarkValue(rt, rule->style->value, mark);
}

void d_sheet_class_mark(JSRuntime *rt, JSValueConst value, JS_MarkFunc *mark)
{
    sheet_mark(rt, value, mark);
}

/* ── The list's indices ──────────────────────────────────────────────── */

static DValue *list_receiver(JSContext *ctx, JSValueConst object)
{
    DValue *entry = JS_GetOpaque(object, os64_js_class_id(&list_slot));
    if (entry == NULL || !d_context(entry->dom, ctx, OS64_JS_ABI_ID)) {
        if (entry == NULL) JS_ThrowTypeError(ctx, "Expected a CSSRuleList");
        return NULL;
    }
    return entry;
}

static int sheet_read(JSContext *ctx, DValue *sheet, struct DSheetRules *r);

/* The list's sheet's records, read from its text when a replace has
 * returned them to Unread since the list was made; NULL with an exception
 * pending when that read is refused. */
static struct DSheetRules *list_rules(JSContext *ctx, DValue *list, DValue **sheet)
{
    *sheet = list_sheet(list);
    struct DSheetRules *r = *sheet != NULL ? d_more_peek(*sheet)->rules : NULL;
    if (r == NULL) {
        JS_ThrowTypeError(ctx, "The list has no sheet");
        return NULL;
    }
    return sheet_read(ctx, *sheet, r) < 0 ? NULL : r;
}

/* The list's own index properties, read-only and live (WebIDL's indexed
 * getter). An index key is read through d_index_key, which makes engine
 * strings of the key at each read (DEBTS.md books every live list's). */
static int list_own_property(JSContext *ctx, JSPropertyDescriptor *desc, JSValueConst object, JSAtom atom)
{
    uint32_t index;
    int numeric = d_index_key(ctx, atom, &index);
    if (numeric <= 0) return numeric;
    DValue *entry = list_receiver(ctx, object);
    if (entry == NULL) return -1;
    DValue *sheet;
    const struct DSheetRules *r = list_rules(ctx, entry, &sheet);
    if (r == NULL) return -1;
    if (index >= r->n) return 0;
    if (desc == NULL) return 1;
    JSValue value = rule_wrapper(ctx, sheet, r->rule[index]);
    if (JS_IsException(value)) return -1;
    desc->flags = JS_PROP_ENUMERABLE | JS_PROP_CONFIGURABLE;
    desc->value = value;
    desc->getter = JS_UNDEFINED;
    desc->setter = JS_UNDEFINED;
    return 1;
}

static int list_own_names(JSContext *ctx, JSPropertyEnum **table, uint32_t *length, JSValueConst object)
{
    DValue *entry = list_receiver(ctx, object);
    if (entry == NULL) return -1;
    DValue *sheet;
    const struct DSheetRules *r = list_rules(ctx, entry, &sheet);
    return r == NULL ? -1 : d_index_names(ctx, r->n, table, length);
}

static int list_define(JSContext *ctx, JSValueConst object, JSAtom atom, JSValueConst value, JSValueConst getter,
                       JSValueConst setter, int flags)
{
    DValue *entry = list_receiver(ctx, object);
    if (entry == NULL) return -1;
    uint32_t index;
    int numeric = d_index_key(ctx, atom, &index);
    if (numeric < 0) return -1;
    return JS_DefineProperty(ctx, numeric ? entry->dom->index_guard->value : object, atom, value, getter, setter,
                             flags | JS_PROP_NO_EXOTIC);
}

static int list_delete(JSContext *ctx, JSValueConst object, JSAtom atom)
{
    uint32_t index;
    int numeric = d_index_key(ctx, atom, &index);
    if (numeric <= 0) return numeric < 0 ? -1 : 1;
    int present = list_own_property(ctx, NULL, object, atom);
    return present < 0 ? -1 : !present;
}

static JSClassExoticMethods list_exotic = {
    .get_own_property = list_own_property, .get_own_property_names = list_own_names,
    .define_own_property = list_define, .delete_property = list_delete,
};

/* ── insertRule and deleteRule ───────────────────────────────────────── */

/* The leading run of @import and @layer statement rules, which holds
 * every listed @import (sheet_read lists the counted ones alone, and
 * insertRule keeps them there): its length, and one past its last
 * @import in *import_end. Its cost is the run's, never the sheet's. */
static size_t lead_run(const struct DSheetRules *r, size_t *import_end)
{
    size_t at = 0;
    *import_end = 0;
    for (; at < r->n && (r->rule[at]->kind == GARB_RULE_IMPORT || r->rule[at]->kind == GARB_RULE_LAYER_STATEMENT);
         at++)
        if (r->rule[at]->kind == GARB_RULE_IMPORT) *import_end = at + 1;
    return at;
}

/* insertRule(rule, index): CSSOM's "insert a CSS rule". The arguments are
 * converted first, since converting runs script, which may Detach the
 * sheet: the rule then goes into the Detached sheet's rules. Nothing
 * changes when it throws. */
static JSValue insert_rule(os64_dom_t *dom, JSContext *ctx, DValue *sheet, int argc, JSValueConst *argv)
{
    if (argc < 1) return JS_ThrowTypeError(ctx, "insertRule needs a rule");
    DString text = {0};
    uint32_t index = 0;
    if (!d_string(dom, ctx, argv[0], &text)) return JS_EXCEPTION;
    if (argc > 1 && JS_ToUint32(ctx, &index, argv[1]) < 0) {
        d_string_free(dom, &text);
        return JS_EXCEPTION;
    }
    struct DSheetRules *r = rules_of(ctx, sheet);
    if (r == NULL || sheet_read(ctx, sheet, r) < 0) {
        d_string_free(dom, &text);
        return JS_EXCEPTION;
    }
    JSValue failed = JS_UNDEFINED;
    garb_parsed_t parse = {0};
    if (index > r->n) {
        failed = d_error(ctx, "IndexSizeError", "The index is past the end of the sheet's rules");
        goto done;
    }
    garb_status_t status = garb_parse_one_rule(text.data, text.length, &parse);
    if (status == GARB_NO_MEMORY || status == GARB_TOO_BIG || (status == GARB_OK && parse.incomplete)) {
        failed = d_error(ctx, "QuotaExceededError", "DOM rule quota exceeded");
        goto done;
    }
    if (status != GARB_OK) {
        failed = d_error(ctx, "SyntaxError", "The text is not one rule");
        goto done;
    }
    garb_rule_kind_t kind = garb_rule_kind(&parse, parse.rule, r->how);
    size_t import_end, lead = lead_run(r, &import_end);
    if (kind == GARB_RULE_SHORT) failed = d_error(ctx, "QuotaExceededError", "DOM rule quota exceeded");
    else if (kind == GARB_RULE_NONE) failed = d_error(ctx, "SyntaxError", "The rule is not one this sheet reads");
    else if (kind == GARB_RULE_CHARSET) failed = d_error(ctx, "HierarchyRequestError", "@charset is no rule here");
    else if (kind == GARB_RULE_IMPORT && d_sheet_constructed(sheet))
        failed = d_error(ctx, "SyntaxError", "A constructed sheet takes no @import");
    else if (kind == GARB_RULE_IMPORT && index > lead)
        failed = d_error(ctx, "HierarchyRequestError", "An @import goes before every other rule");
    else if (kind != GARB_RULE_IMPORT && kind != GARB_RULE_LAYER_STATEMENT && index < import_end)
        failed = d_error(ctx, "HierarchyRequestError", "A rule goes after every @import");
    if (JS_IsException(failed)) goto done;
    DScratch scratch = {d_alloc_kind(dom, text.length + 64, OS64_DOM_MEM_TEXT), text.length + 64};
    DRuleText one = {0};
    status = scratch.buf != NULL ? rule_text(dom, &parse, parse.rule, kind, r->how, &scratch, &one) : GARB_NO_MEMORY;
    d_free(dom, scratch.buf);
    struct DRule *rule = status == GARB_OK && list_room(dom, r) ? rule_new(dom, kind, r->how, &one) : NULL;
    if (rule == NULL) {
        if (status == GARB_OK) d_free(dom, one.text);
        failed = d_error(ctx, status == GARB_INVALID ? "SyntaxError" : "QuotaExceededError",
                         status == GARB_INVALID ? "The rule is not one this sheet reads" : "DOM rule quota exceeded");
        goto done;
    }
    list_put(r, rule, index);
    rule->sheet = sheet;
    sheet_changed(sheet, r);
done:
    garb_free(&parse);
    d_string_free(dom, &text);
    return JS_IsException(failed) ? failed : JS_NewUint32(ctx, index);
}

static JSValue delete_rule(JSContext *ctx, DValue *sheet, int argc, JSValueConst *argv)
{
    if (argc < 1) return JS_ThrowTypeError(ctx, "deleteRule needs an index");
    uint32_t index;
    if (JS_ToUint32(ctx, &index, argv[0]) < 0) return JS_EXCEPTION;
    struct DSheetRules *r = rules_of(ctx, sheet);
    if (r == NULL || sheet_read(ctx, sheet, r) < 0) return JS_EXCEPTION;
    if (index >= r->n) return d_error(ctx, "IndexSizeError", "The index is past the end of the sheet's rules");
    struct DRule *rule = r->rule[index];
    list_take(r, index);
    rule_unlist(sheet->dom, rule);
    sheet_changed(sheet, r);
    return JS_UNDEFINED;
}

/* ── Members ─────────────────────────────────────────────────────────── */

/* cssRules, rules, insertRule and deleteRule, on CSSStyleSheet.prototype.
 * A linked sheet's rules are refused, as a cross-origin sheet's are
 * (DEBTS.md: a same-origin one's rules are not read here). */
static JSValue sheet_member(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv, int magic,
                            JSValue *data)
{
    os64_dom_t *dom = d_callback(ctx, data, OS64_JS_ABI_ID);
    if (dom == NULL) return JS_EXCEPTION;
    DValue *sheet = JS_GetOpaque(self, d_sheet_class());
    if (sheet == NULL || (sheet->target == NULL && !d_sheet_constructed(sheet)))
        return JS_ThrowTypeError(ctx, "Expected a CSSStyleSheet");
    if (!d_context(sheet->dom, ctx, OS64_JS_ABI_ID)) return JS_EXCEPTION;
    if (sheet->dom->rule_list_prototype == NULL) return JS_ThrowTypeError(ctx, "Illegal invocation");
    if (linked(sheet)) return d_error(ctx, "SecurityError", "A linked sheet's rules are not readable");
    if (magic == R_INSERT) return insert_rule(sheet->dom, ctx, sheet, argc, argv);
    if (magic == R_DELETE) return delete_rule(ctx, sheet, argc, argv);
    struct DSheetRules *r = rules_of(ctx, sheet);
    if (r == NULL || sheet_read(ctx, sheet, r) < 0) return JS_EXCEPTION;
    return rule_list(ctx, sheet, r);
}

static JSValue list_member(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv, int magic,
                           JSValue *data)
{
    if (d_callback(ctx, data, OS64_JS_ABI_ID) == NULL) return JS_EXCEPTION;
    DValue *entry = list_receiver(ctx, self);
    if (entry == NULL) return JS_EXCEPTION;
    DValue *sheet;
    uint32_t index = 0;
    if (magic == R_ITEM) {
        if (argc < 1) return JS_ThrowTypeError(ctx, "item needs an index");
        if (JS_ToUint32(ctx, &index, argv[0]) < 0) return JS_EXCEPTION;
    }
    /* Read after the conversion, which ran script that may have changed it. */
    const struct DSheetRules *r = list_rules(ctx, entry, &sheet);
    if (r == NULL) return JS_EXCEPTION;
    if (magic == R_LENGTH) return JS_NewUint32(ctx, (uint32_t)r->n);
    return index < r->n ? rule_wrapper(ctx, sheet, r->rule[index]) : JS_NULL;
}

/* A cached string of the rule's text, made at the first read. */
static JSValue rule_string(JSContext *ctx, JSValue *cache, const char *text, size_t len)
{
    if (JS_IsUndefined(*cache)) {
        JSValue made = JS_NewStringLen(ctx, text, len);
        if (JS_IsException(made)) return made;
        *cache = made;
    }
    return JS_DupValue(ctx, *cache);
}

static JSValue rule_member(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv, int magic,
                           JSValue *data)
{
    if (d_callback(ctx, data, OS64_JS_ABI_ID) == NULL) return JS_EXCEPTION;
    bool set = (magic & D_SET) != 0;
    magic &= ~D_SET;
    DValue *entry = JS_GetOpaque(self, os64_js_class_id(&rule_slot));
    struct DRule *rule = d_more_peek(entry)->rule;
    if (entry == NULL || rule == NULL) return JS_ThrowTypeError(ctx, "Expected a CSSRule");
    os64_dom_t *dom = entry->dom;
    if (!d_context(dom, ctx, OS64_JS_ABI_ID)) return JS_EXCEPTION;
    if (magic == R_SELECTOR || magic == R_STYLE) {
        if (rule->kind != GARB_RULE_STYLE) return JS_ThrowTypeError(ctx, "Expected a CSSStyleRule");
        if (magic == R_SELECTOR && !set) return rule_string(ctx, &rule->selector_text, rule->text, rule->selector_len);
        if (magic == R_STYLE && !set) return rule_style(ctx, entry, rule);
        DString text = {0};
        if (!d_string(dom, ctx, argc > 0 ? argv[0] : JS_UNDEFINED, &text)) return JS_EXCEPTION;
        int status;
        if (magic == R_STYLE) {
            /* [PutForwards=cssText]: the declarations become the text. */
            status = d_rule_set_declarations(dom, ctx, rule, text.data, text.length);
        } else {
            /* A selector list that does not parse changes nothing (CSSOM). */
            DRuleText made;
            status = style_text(dom, ctx, rule->how, text.data, text.length, rule->text + rule->decl_at,
                                rule->decl_len, &made);
            if (status > 0) rule_retext(dom, rule, &made);
        }
        d_string_free(dom, &text);
        return status < 0 ? JS_EXCEPTION : JS_UNDEFINED;
    }
    switch (magic) {
    case R_CSS_TEXT:
        /* CSSOM: setting a rule's cssText does nothing. */
        return set ? JS_UNDEFINED : rule_string(ctx, &rule->css_text, rule->text, rule->len);
    case R_TYPE: return JS_NewInt32(ctx, kKinds[kind_slot(rule->kind)].type);
    case R_PARENT_SHEET: return rule->sheet != NULL ? JS_DupValue(ctx, rule->sheet->value) : JS_NULL;
    default: return JS_NULL;    /* R_PARENT_RULE: every listed rule is a sheet's own */
    }
}

/* ── The document's listener ─────────────────────────────────────────── */

static void owned_take(DValue *sheet, struct DSheetRules *r)
{
    os64_dom_t *owner = r->owned_by;
    if (owner == NULL) return;
    DValue *last = owner->owned_sheets[--owner->nowned];
    owner->owned_sheets[r->owned_at] = last;
    d_more_peek(last)->rules->owned_at = r->owned_at;
    r->owned_by = NULL;
    (void)sheet;
}

/* The node's sheet object stops being its sheet. Pointers only: this runs
 * inside the listener with the removed run marked, so it does not allocate,
 * call the engine or let go of a hold (a release may free a node). */
static void sheet_detach(os64_dom_t *dom, const os64_html_node_t *node)
{
    os64_html_set_binding(node, (uint8_t)(node->binding & ~D_BINDING_SHEET));
    DValue *record = d_find(dom, node);
    DValue *sheet = record != NULL && record->more != NULL ? record->more->sheet : NULL;
    if (sheet == NULL) return;
    record->more->sheet = NULL;
    struct DSheetRules *r = sheet->more->rules;
    r->detached = true;
    owned_take(sheet, r);
}

static bool link_element(const os64_html_node_t *node)
{
    return node->ns == OS64_HTML_NS_HTML && node->tag == OS64_HTML_TAG_LINK;
}

static void run_mark(const os64_html_node_t *run, size_t length, bool set)
{
    for (size_t i = 0; i < length && run != NULL; i++, run = run->next)
        os64_html_set_binding(run, (uint8_t)(set ? run->binding | D_BINDING_SHEET_RUN
                                                 : run->binding & ~D_BINDING_SHEET_RUN));
}

static bool in_run(const os64_html_node_t *node)
{
    for (; node != NULL; node = os64_html_shadow_including_parent(node))
        if (node->binding & D_BINDING_SHEET_RUN) return true;
    return false;
}

/* Whether an ATTR record gives its element another sheet. A `style`'s
 * `type`, whatever it is set to. A `link`'s `disabled`, which while it is
 * there leaves the link with no sheet; a `href` or `type` with another
 * value than it had (one written as it was is the same sheet, as other
 * browsers have it); and any attribute whose change left the link naming no
 * sheet, `rel` among them. */
static bool attribute_makes_again(const os64_html_change_t *change)
{
    const char *name = change->attr_local != NULL ? change->attr_local : change->attr_name;
    if (change->attr_ns != NULL || name == NULL) return false;
    const os64_html_node_t *node = change->target;
    if (!link_element(node)) return os64_streq(name, "type");
    if (os64_streq(name, "disabled") || !os64_page_names_sheet(node)) return true;
    if (!os64_streq(name, "href") && !os64_streq(name, "type")) return false;
    const os64_html_attr_t *now = os64_html_attr_ns(node, NULL, name);
    if (now == NULL || change->attr_old == NULL) return true;
    return os64_strlen(now->value) != change->attr_old_len ||
           os64_memcmp(now->value, change->attr_old, change->attr_old_len) != 0;
}

/* What makes an owned sheet's element's sheet again. A record names one
 * only through a node with D_BINDING_SHEET, the element whose sheet this
 * binding owns: the target of a CHILDREN or ATTR record, or a TEXT
 * record's target's parent. That bit is read before anything else, so a
 * record about any other node costs a load.
 *
 * A removal walks: the removed run is marked (D_BINDING_SHEET_RUN), each
 * owned sheet's element climbs its shadow-including ancestors until it
 * meets a marked node or its root, and the marks are cleared before the
 * walk returns, with nothing between that can run script, allocate or
 * fail. That costs the run plus the owned sheets times their elements'
 * depth, for every removal from a tree while this binding owns a sheet.
 * Climbing is enough because an owned sheet's element is connected until
 * it Detaches: an element under a node of the removed run when the record
 * is read was under it before the verb, or is the node a move put back,
 * whose removal is told after it is placed (html.h). A run taken from a
 * plain fragment held nothing connected. */
static void sheet_watch(os64_dom_t *dom, const os64_html_change_t *change)
{
    if (dom->nowned == 0) return;
    const os64_html_node_t *target = change->target;
    if (change->kind == OS64_HTML_CHANGE_TEXT) {
        const os64_html_node_t *parent = target->parent;
        if (parent != NULL && (parent->binding & D_BINDING_SHEET) && !link_element(parent))
            sheet_detach(dom, parent);
        return;
    }
    if (change->kind == OS64_HTML_CHANGE_ATTR) {
        if ((target->binding & D_BINDING_SHEET) && attribute_makes_again(change)) sheet_detach(dom, target);
        return;
    }
    if (change->kind != OS64_HTML_CHANGE_CHILDREN) return;
    if (change->nremoved != 0 && !(target->kind == OS64_HTML_FRAGMENT && os64_html_shadow_host(target) == NULL)) {
        run_mark(change->removed, change->nremoved, true);
        for (size_t i = 0; i < dom->nowned;) {
            const os64_html_node_t *node = dom->owned_sheets[i]->target;
            if (in_run(node)) sheet_detach(dom, node);  /* swaps the last owned sheet into i */
            else i++;
        }
        run_mark(change->removed, change->nremoved, false);
    }
    if ((target->binding & D_BINDING_SHEET) && !link_element(target)) sheet_detach(dom, target);
}

bool d_sheet_owned_room(os64_dom_t *owner)
{
    return d_turn_list_room(owner, &owner->owned_sheets, owner->nowned, &owner->owned_cap, owner->nowned + 1);
}

/* `sheet`, just made for `node`, goes on `owner`'s owned list (its room
 * taken by d_sheet_owned_room); the binding whose listener hears the node
 * watches from its first owned sheet on, so a page that never reads a
 * sheet object pays nothing in its listener. */
void d_sheet_own(os64_dom_t *owner, DValue *sheet, const os64_html_node_t *node)
{
    struct DSheetRules *r = d_more_peek(sheet)->rules;
    r->owned_by = owner;
    r->owned_at = owner->nowned;
    owner->owned_sheets[owner->nowned++] = sheet;
    os64_html_set_binding(node, (uint8_t)(node->binding | D_BINDING_SHEET));
    if (!owner->sheet_watching) {
        d_mutation_register(owner, &owner->sheet_watch, sheet_watch);
        owner->sheet_watching = true;
    }
}

/* ── The host's text ─────────────────────────────────────────────────── */

/* The rules' texts joined by newlines, made again when the sheet has
 * changed since it was last made. False when it cannot be made. */
static bool joined_text(DValue *sheet, struct DSheetRules *r)
{
    uint64_t generation = sheet_generation(sheet, r);
    if (r->joined_made && r->joined_generation == generation) return true;
    size_t total = r->n != 0 ? r->n - 1 : 0;
    for (size_t i = 0; i < r->n; i++) total += r->rule[i]->len;
    char *text = d_alloc_kind(sheet->dom, total + 1, OS64_DOM_MEM_TEXT);
    if (text == NULL) return false;
    size_t at = 0;
    for (size_t i = 0; i < r->n; i++) {
        if (i != 0) text[at++] = '\n';
        os64_memcpy(text + at, r->rule[i]->text, r->rule[i]->len);
        at += r->rule[i]->len;
    }
    text[at] = '\0';
    d_free(sheet->dom, r->joined);
    r->joined = text;
    r->joined_len = total;
    r->joined_generation = generation;
    r->joined_made = true;
    return true;
}

/* One load for an element whose sheet object no binding owns: the host
 * asks for every `style` at every rebuild, and D_BINDING_SHEET is on the
 * node exactly while a binding owns its sheet object (d_sheet_own sets it,
 * sheet_detach and d_rules_drain clear it), whichever binding of a cluster
 * asks. An element's sheet object is an owned one for as long as it is the
 * element's, so the bit clear answers as the find would; the early out is
 * a cost rule, and no answer tells whether it was taken. */
bool os64_dom_sheet_text(const os64_dom_t *dom, const os64_html_node_t *node, os64_dom_adopted_sheet_t *out)
{
    if (node == NULL || !(node->binding & D_BINDING_SHEET)) return false;
    DValue *record = dom != NULL ? d_find((os64_dom_t *)dom, node) : NULL;
    DValue *sheet = record != NULL ? d_more_peek(record)->sheet : NULL;
    struct DSheetRules *r = sheet != NULL ? sheet->more->rules : NULL;
    if (r == NULL || !r->changed) return false;
    *out = (os64_dom_adopted_sheet_t){r->key, r->generation, NULL, 0, r->disabled};
    (void)d_sheet_rules_joined(sheet, &out->text, &out->length);
    return true;
}

/* The same early out as os64_dom_sheet_text's, for the same reason: the
 * host asks for every sheet at every layout. */
bool os64_dom_sheet_disabled(const os64_dom_t *dom, const os64_html_node_t *node)
{
    if (node == NULL || !(node->binding & D_BINDING_SHEET)) return false;
    DValue *record = dom != NULL ? d_find((os64_dom_t *)dom, node) : NULL;
    DValue *sheet = record != NULL ? d_more_peek(record)->sheet : NULL;
    return sheet != NULL && d_sheet_disabled(sheet);
}

/* ── Links enabled ───────────────────────────────────────────────────── */

/* A link whose `disabled` goes has its sheet fetched again (HTML's `stylesheet`
 * link type), and one that had it put on and taken off in one task looks, once the
 * task is over, as it did before. So the version of each link's last
 * enabling is kept, and the host tells by it a sheet it asked for since
 * from one it asked for before. A row names its link by address alone: a
 * link made where a freed one was finds a version older than itself. With
 * no memory for a row the link keeps the sheet it had. */
void d_link_changed(os64_dom_t *dom, const os64_html_change_t *change)
{
    if (change->kind != OS64_HTML_CHANGE_ATTR || !link_element(change->target) || change->attr_ns != NULL ||
        change->attr_old == NULL || !os64_streq(change->attr_name, "disabled") ||
        os64_html_attr_ns(change->target, NULL, "disabled") != NULL)
        return;
    size_t i = 0;
    while (i < dom->nlinks_enabled && dom->links_enabled[i].node != change->target) i++;
    if (i == dom->links_enabled_cap) {
        size_t cap = i != 0 ? i * 2 : 4;
        struct DLinkEnabled *rows = d_alloc_kind(dom, cap * sizeof(*rows), OS64_DOM_MEM_OTHER);
        if (rows == NULL) return;
        if (i != 0) os64_memcpy(rows, dom->links_enabled, i * sizeof(*rows));
        d_free(dom, dom->links_enabled);
        dom->links_enabled = rows;
        dom->links_enabled_cap = cap;
    }
    if (i == dom->nlinks_enabled) dom->nlinks_enabled++;
    dom->links_enabled[i] = (struct DLinkEnabled){change->target, change->version};
}

uint64_t os64_dom_link_enabled(const os64_dom_t *dom, const os64_html_node_t *link)
{
    for (size_t i = 0; dom != NULL && i < dom->nlinks_enabled; i++)
        if (dom->links_enabled[i].node == link) return dom->links_enabled[i].version;
    return 0;
}

/* A Changed sheet's text is its rules' joined or none, never the text it
 * had before a script changed them: the host leaves a sheet with no text
 * out, as one it has no memory for, and a refused join leaves joined_text's
 * generation test failing, so the next ask joins again. */
bool d_sheet_rules_joined(DValue *sheet, const char **text, size_t *len)
{
    struct DSheetRules *r = d_more_peek(sheet)->rules;
    if (r == NULL || !r->changed) return false;
    bool made = joined_text(sheet, r);
    *text = made ? r->joined : NULL;
    *len = made ? r->joined_len : 0;
    return true;
}

/* ── Teardown ────────────────────────────────────────────────────────── */

/* The rules' cached strings are engine values, so they go at drain; the
 * owned sheets' elements lose their bits while their holds still keep
 * them. */
void d_rules_drain(os64_dom_t *dom)
{
    for (struct DRule *rule = dom->rules; rule != NULL; rule = rule->next) rule_strings_drop(dom, rule);
    for (size_t i = 0; i < dom->nowned; i++) {
        const os64_html_node_t *node = dom->owned_sheets[i]->target;
        os64_html_set_binding(node, (uint8_t)(node->binding & ~D_BINDING_SHEET));
    }
}

void d_sheet_rules_free(os64_dom_t *dom, DValue *entry)
{
    struct DSheetRules *r = entry->more != NULL ? entry->more->rules : NULL;
    if (r == NULL) return;
    d_free(dom, r->rule);
    d_free(dom, r->joined);
    d_free(dom, r);
    entry->more->rules = NULL;
}

/* After every entry's records: each rule, listed or not, is freed here and
 * nowhere else at teardown. */
void d_rules_free_all(os64_dom_t *dom)
{
    for (struct DRule *rule = dom->rules; rule != NULL;) {
        struct DRule *next = rule->next;
        d_free(dom, rule->text);
        d_free(dom, rule);
        rule = next;
    }
    dom->rules = NULL;
    d_free(dom, dom->owned_sheets);
    dom->owned_sheets = NULL;
    d_free(dom, dom->links_enabled);
    dom->links_enabled = NULL;
    dom->nlinks_enabled = dom->links_enabled_cap = 0;
}

/* ── Installation ────────────────────────────────────────────────────── */

static int rule_constants(JSContext *ctx, JSValueConst target)
{
    static const struct { const char *name; int value; } kConstants[] = {
        {"STYLE_RULE", 1}, {"CHARSET_RULE", 2}, {"IMPORT_RULE", 3}, {"MEDIA_RULE", 4}, {"FONT_FACE_RULE", 5},
        {"PAGE_RULE", 6}, {"KEYFRAMES_RULE", 7}, {"KEYFRAME_RULE", 8}, {"NAMESPACE_RULE", 10},
        {"SUPPORTS_RULE", 12},
    };
    for (size_t i = 0; i < sizeof(kConstants) / sizeof(kConstants[0]); i++)
        if (JS_DefinePropertyValueStr(ctx, target, kConstants[i].name, JS_NewInt32(ctx, kConstants[i].value),
                                      JS_PROP_ENUMERABLE) < 0)
            return -1;
    return 0;
}

static int define_interface(JSContext *ctx, JSValueConst global, const char *name, JSValue interface)
{
    if (JS_IsException(interface)) return -1;
    return JS_DefinePropertyValueStr(ctx, global, name, interface, JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE) < 0
        ? -1 : 0;
}

int d_rules_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global)
{
    static const JSClassDef rule_definition = {.class_name = "CSSRule", .finalizer = d_view_class_finalize,
                                               .gc_mark = rule_mark};
    static const JSClassDef list_definition = {.class_name = "CSSRuleList", .finalizer = d_view_class_finalize,
                                               .gc_mark = d_view_class_mark, .exotic = &list_exotic};
    JSClassID rule_id = os64_js_class_id(&rule_slot), list_id = os64_js_class_id(&list_slot);
    if ((!JS_IsRegisteredClass(dom->engine, rule_id) && JS_NewClass(dom->engine, rule_id, &rule_definition) < 0) ||
        (!JS_IsRegisteredClass(dom->engine, list_id) && JS_NewClass(dom->engine, list_id, &list_definition) < 0))
        return -1;
    /* CSSStyleSheet.prototype's rules (the sheets row made it). */
    JSValueConst sheet = dom->sheet_prototype->value;
    if (d_accessor(dom, ctx, sheet, "cssRules", sheet_member, R_CSS_RULES, false) < 0 ||
        d_accessor(dom, ctx, sheet, "rules", sheet_member, R_CSS_RULES, false) < 0 ||
        d_method(dom, ctx, sheet, "insertRule", sheet_member, 1, R_INSERT) < 0 ||
        d_method(dom, ctx, sheet, "deleteRule", sheet_member, 1, R_DELETE) < 0)
        return -1;
    /* CSSRuleList.prototype: `length`, item() and iteration by index. */
    JSValue list = JS_NewObject(ctx);
    dom->rule_list_prototype = d_retain(dom, ctx, list);
    if (dom->rule_list_prototype == NULL || d_accessor(dom, ctx, list, "length", list_member, R_LENGTH, false) < 0 ||
        d_method(dom, ctx, list, "item", list_member, 1, R_ITEM) < 0 || d_iterable(ctx, list, false) < 0 ||
        define_interface(ctx, global, "CSSRuleList", d_interface_new(ctx, "CSSRuleList", 0, NULL, list, JS_UNDEFINED)) < 0)
        return -1;
    JS_SetClassProto(ctx, list_id, JS_DupValue(ctx, list));
    /* CSSRule.prototype, with what every rule has, and the constants. */
    JSValue base = JS_NewObject(ctx);
    dom->rule_prototype = d_retain(dom, ctx, base);
    if (dom->rule_prototype == NULL) return -1;
    static const struct { const char *name; int magic; bool writable; } kMembers[] = {
        {"cssText", R_CSS_TEXT, true}, {"type", R_TYPE, false}, {"parentStyleSheet", R_PARENT_SHEET, false},
        {"parentRule", R_PARENT_RULE, false},
    };
    for (size_t i = 0; i < sizeof(kMembers) / sizeof(kMembers[0]); i++)
        if (d_accessor(dom, ctx, base, kMembers[i].name, rule_member, kMembers[i].magic, kMembers[i].writable) < 0)
            return -1;
    JS_SetClassProto(ctx, rule_id, JS_DupValue(ctx, base));
    JSValue parent = d_interface_new(ctx, "CSSRule", 0, NULL, base, JS_UNDEFINED);
    if (JS_IsException(parent)) return -1;
    if (rule_constants(ctx, base) < 0 || rule_constants(ctx, parent) < 0 ||
        define_interface(ctx, global, "CSSRule", JS_DupValue(ctx, parent)) < 0) {
        JS_FreeValue(ctx, parent);
        return -1;
    }
    /* One interface a kind, each over CSSRule (no CSSGroupingRule: a
     * grouping rule's insides are not read, DEBTS.md). */
    int status = 0;
    for (int i = 0; i < D_RULE_INTERFACES && status == 0; i++) {
        JSValue prototype = JS_NewObjectProto(ctx, base);
        dom->rule_prototypes[i] = d_retain(dom, ctx, prototype);
        if (dom->rule_prototypes[i] == NULL) status = -1;
        else if (kKinds[i].kind == GARB_RULE_STYLE &&
                 (d_accessor(dom, ctx, prototype, "selectorText", rule_member, R_SELECTOR, true) < 0 ||
                  d_accessor(dom, ctx, prototype, "style", rule_member, R_STYLE, true) < 0))
            status = -1;
        else
            status = define_interface(ctx, global, kKinds[i].name,
                                      d_interface_new(ctx, kKinds[i].name, 0, NULL, prototype, parent));
    }
    JS_FreeValue(ctx, parent);
    return status;
}
