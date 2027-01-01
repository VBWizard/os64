#include <float.h>
#include <math.h>

#include "internal.h"
#include "garb/cascade.h"
#include "garb/values.h"
#include "os64/fmt.h"

/* THE WINDOW'S VIEW (CSSOM View § Extensions to the Window interface;
 * MODERN_WEB.md § Slice 1b): the scroll and size members, the document's
 * scrollingElement, an element's own scroll (§ 7), matchMedia and its
 * MediaQueryLists, getComputedStyle, and the events the view owes a page
 * when it moves (os64_dom_view_step).
 * The host answers through the view's and the computed style's providers,
 * and an element's scroll reads its geometry through the geometry
 * provider's (d_geometry_read; dom.h); every name here is a row of the
 * Modern Web table (modern.c). */

static JSClassID media_slot, computed_slot;

/* The work counter (d_work) before a provider call, which throws only when
 * the last check failed, and after it, by what the call made. */
static bool budget(os64_dom_t *dom, JSContext *ctx)
{
    return d_work(dom, ctx, 0, "The view requires a live script budget");
}

static bool budget_after(os64_dom_t *dom, JSContext *ctx, uint64_t layouts)
{
    return d_work_after_layout(dom, ctx, layouts, "The view requires a live script budget");
}

static uint64_t add_count(uint64_t a, uint64_t b)
{
    return b > UINT64_MAX - a ? UINT64_MAX : a + b;
}

static void charge(os64_dom_t *dom, uint64_t layouts, uint64_t elapsed_us)
{
    dom->geometry_stats.layouts = add_count(dom->geometry_stats.layouts, layouts);
    dom->geometry_stats.elapsed_us = add_count(dom->geometry_stats.elapsed_us, elapsed_us);
}

// An interface object (d_interface_new) named on window.
static int expose(JSContext *ctx, JSValueConst global, const char *name, int length, JSCFunction *constructor,
                  JSValueConst prototype, JSValueConst parent)
{
    JSValue f = d_interface_new(ctx, name, length, constructor, prototype, parent);
    if (JS_IsException(f)) return -1;
    return JS_DefinePropertyValueStr(ctx, global, name, f, JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE) < 0 ? -1 : 0;
}

// ── The view ────────────────────────────────────────────────────────────

os64_dom_view_t d_view_now(os64_dom_t *dom)
{
    os64_dom_view_t v;
    os64_memset(&v, 0, sizeof(v));
    if (dom->view.read != NULL && d_provider_enter(dom)) {
        dom->view.read(dom->view.opaque, &v);
        d_provider_leave(dom);
    }
    return v;
}

void os64_dom_set_view(os64_dom_t *dom, const os64_dom_view_provider_t *view)
{
    if (dom == NULL || dom->closed || dom->departure_finishing || dom->departure_finished) return;
    if (view != NULL) dom->view = *view;
    else os64_memset(&dom->view, 0, sizeof(dom->view));
    dom->view_stepped = false;
    // A view told by reads is not asked for here: its size is untold until
    // a script reads it or a step takes it (os64_dom_view_step), so a size
    // it never read owes no resize, and its lists are judged at the first
    // step. Its provider may lay out to answer, which is a read's business,
    // not a binding's.
    if (dom->view.told_by_reads) {
        os64_memset(&dom->view_seen, 0, sizeof(dom->view_seen));
        dom->view_seen.width = dom->view_seen.height = -1;
        dom->media_judged = dom->view_seen;
        return;
    }
    dom->view_seen = d_view_now(dom);
    dom->media_judged = dom->view_seen;
}

/* The members, by magic: each accessor's name, which a page's assignment
 * replaces with a property of its own ([Replaceable]). */
enum {
    V_SCROLL_X, V_PAGE_X_OFFSET, V_SCROLL_Y, V_PAGE_Y_OFFSET, V_INNER_WIDTH, V_INNER_HEIGHT,
    V_SCREEN_X, V_SCREEN_LEFT, V_SCREEN_Y, V_SCREEN_TOP, V_OUTER_WIDTH, V_OUTER_HEIGHT, V_ACCESSORS,
    V_SCROLL_TO = V_ACCESSORS, V_SCROLL_BY, V_SCROLLING_ELEMENT, V_FOCUS
};
static const char *const kViewNames[V_ACCESSORS] = {
    "scrollX", "pageXOffset", "scrollY", "pageYOffset", "innerWidth", "innerHeight",
    "screenX", "screenLeft", "screenY", "screenTop", "outerWidth", "outerHeight"
};
// Each accessor's inert answer (inert_rows.txt).
static const unsigned short kViewInert[V_ACCESSORS] = {
    D_INERT_WINDOW_SCROLLX, D_INERT_WINDOW_PAGEXOFFSET, D_INERT_WINDOW_SCROLLY, D_INERT_WINDOW_PAGEYOFFSET,
    D_INERT_WINDOW_INNERWIDTH, D_INERT_WINDOW_INNERHEIGHT, D_INERT_WINDOW_SCREENX, D_INERT_WINDOW_SCREENLEFT,
    D_INERT_WINDOW_SCREENY, D_INERT_WINDOW_SCREENTOP, D_INERT_WINDOW_OUTERWIDTH, D_INERT_WINDOW_OUTERHEIGHT
};

// An unrestricted double as CSSOM View normalises one: NaN and the
// infinities are 0.
static int finite_number(JSContext *ctx, JSValueConst value, double *out)
{
    if (JS_ToFloat64(ctx, out, value) < 0) return -1;
    if (!(*out == *out) || *out > DBL_MAX || *out < -DBL_MAX) *out = 0;
    return 0;
}

// A ScrollToOptions dictionary (CSSOM View § The ScrollToOptions
// dictionary), its members read in WebIDL's order: `behavior` (one of the
// enum's words, which all scroll at once here), then `left` and `top`.
static int scroll_options(JSContext *ctx, JSValueConst options, bool *has_left, double *left,
                          bool *has_top, double *top)
{
    *has_left = *has_top = false;
    if (JS_IsUndefined(options) || JS_IsNull(options)) return 0;
    if (!JS_IsObject(options)) {
        JS_ThrowTypeError(ctx, "ScrollToOptions must be an object");
        return -1;
    }
    JSValue behavior = d_dictionary_get(ctx, options, "behavior");
    if (JS_IsException(behavior)) return -1;
    if (!JS_IsUndefined(behavior)) {
        const char *word = JS_ToCString(ctx, behavior);
        JS_FreeValue(ctx, behavior);
        if (word == NULL) return -1;
        bool known = os64_strcmp(word, "auto") == 0 || os64_strcmp(word, "instant") == 0 ||
                     os64_strcmp(word, "smooth") == 0;
        JS_FreeCString(ctx, word);
        if (!known) {
            JS_ThrowTypeError(ctx, "behavior must be auto, instant or smooth");
            return -1;
        }
    }
    const char *names[2] = {"left", "top"};
    bool *has[2] = {has_left, has_top};
    double *at[2] = {left, top};
    for (int i = 0; i < 2; i++) {
        JSValue value = d_dictionary_get(ctx, options, names[i]);
        if (JS_IsException(value)) return -1;
        if (!JS_IsUndefined(value)) {
            int read = finite_number(ctx, value, at[i]);
            JS_FreeValue(ctx, value);
            if (read < 0) return -1;
            *has[i] = true;
        }
    }
    return 0;
}

static const d_owner_t kThrown = {D_OWNER_THROWN};

// The view scrolled to (x, y) through the provider, which clamps it; the
// layout it made is charged to the script. With no provider, nothing. The
// owner's door's answer: LIVE once scrolled.
static d_owner_t view_scroll_to(os64_dom_t *dom, JSContext *ctx, double x, double y)
{
    d_owner_t owner = d_owner_live(dom, ctx);
    if (owner.is != D_OWNER_LIVE || dom->view.scroll == NULL) return owner;
    if (!budget(dom, ctx)) return kThrown;
    if ((owner = d_owner_borrow(dom, ctx)).is != D_OWNER_LIVE) return owner;
    os64_dom_geometry_stats_t cost = {0};
    bool ready = dom->view.scroll(dom->view.opaque, x, y, &cost);
    d_provider_leave(dom);
    charge(dom, cost.layouts, cost.elapsed_us);
    if (!budget_after(dom, ctx, cost.layouts)) return kThrown;
    if ((owner = d_owner_live(dom, ctx)).is != D_OWNER_LIVE) return owner;
    if (!ready) {
        d_error(ctx, "InvalidStateError", "A current layout could not be produced");
        return kThrown;
    }
    return owner;
}

// The view for a script that asks where the page is scrolled to: the layout
// the host has put off is made first (scroll_current) and charged to the
// script. False with the exception pending: the layout ended its budget.
static bool view_scrolled(os64_dom_t *dom, JSContext *ctx, os64_dom_view_t *out)
{
    if (dom->view.scroll_current != NULL && d_provider_enter(dom)) {
        os64_dom_geometry_stats_t cost = {0};
        dom->view.scroll_current(dom->view.opaque, &cost);
        d_provider_leave(dom);
        charge(dom, cost.layouts, cost.elapsed_us);
        if (cost.layouts != 0 && !budget_after(dom, ctx, cost.layouts)) return false;
    }
    *out = d_view_now(dom);
    return true;
}

// scroll()/scrollTo() and scrollBy(), with two numbers or one dictionary
// (CSSOM View § The Window's scroll methods). One argument that is not a
// dictionary is a TypeError, as WebIDL's overloads make it. A smooth
// scroll is made at once. `row` is the member's inert answer.
static JSValue scroll_method(os64_dom_t *dom, JSContext *ctx, int argc, JSValueConst *argv, bool by, unsigned row)
{
    os64_dom_view_t now;
    if (!view_scrolled(dom, ctx, &now)) return JS_EXCEPTION;
    double x = by ? 0 : now.scroll_x, y = by ? 0 : now.scroll_y;
    if (argc >= 2) {
        if (finite_number(ctx, argv[0], &x) < 0 || finite_number(ctx, argv[1], &y) < 0)
            return JS_EXCEPTION;
    } else {
        bool has_left, has_top;
        double left = 0, top = 0;
        if (scroll_options(ctx, argc > 0 ? argv[0] : JS_UNDEFINED, &has_left, &left, &has_top, &top) < 0)
            return JS_EXCEPTION;
        if (has_left) x = left;
        if (has_top) y = top;
    }
    if (by) {
        x += now.scroll_x;
        y += now.scroll_y;
    }
    d_owner_t owner = view_scroll_to(dom, ctx, x, y);
    return owner.is == D_OWNER_LIVE ? JS_UNDEFINED : d_owner_refusal(ctx, owner, row);
}

// ── The computed style ──────────────────────────────────────────────────
//
// The provider writes an element's every property into the snapshot, one
// text after another in one buffer the binding keeps and grows; a read
// asks again, so a declaration a script holds answers for the element as
// it is now.

struct os64_dom_computed {
    os64_dom_t *dom;
    char *text;
    size_t used, cap;
    size_t at[GARB_NPROPS];
    size_t length[GARB_NPROPS];
    bool put[GARB_NPROPS];
    bool refused;
    uint64_t layouts, elapsed_us;
};

bool os64_dom_computed_put(os64_dom_computed_t *out, int32_t prop, const char *value, size_t length)
{
    if (out == NULL || out->refused || prop < 0 || prop >= GARB_NPROPS || (value == NULL && length != 0))
        return false;
    if (length > SIZE_MAX - 1 - out->used) {
        out->refused = true;
        return false;
    }
    size_t need = out->used + length + 1;
    if (need > out->cap) {
        size_t cap = out->cap > 0 ? out->cap : 4096;
        while (cap < need) cap = cap <= SIZE_MAX / 2 ? cap * 2 : need;
        char *grown = d_alloc(out->dom, cap);
        if (grown == NULL) {
            out->refused = true;
            return false;
        }
        if (out->used > 0) os64_memcpy(grown, out->text, out->used);
        d_free(out->dom, out->text);
        out->text = grown;
        out->cap = cap;
    }
    if (length > 0) os64_memcpy(out->text + out->used, value, length);
    out->text[out->used + length] = '\0';
    out->at[prop] = out->used;
    out->length[prop] = length;
    out->put[prop] = true;
    out->used += length + 1;
    return true;
}

void os64_dom_computed_cost(os64_dom_computed_t *out, uint64_t layouts, uint64_t elapsed_us)
{
    if (out == NULL) return;
    out->layouts = add_count(out->layouts, layouts);
    out->elapsed_us = add_count(out->elapsed_us, elapsed_us);
}

void os64_dom_set_computed(os64_dom_t *dom, os64_dom_computed_provider_t provider, void *opaque)
{
    if (dom == NULL || dom->closed || dom->departure_finishing || dom->departure_finished) return;
    dom->computed = provider;
    dom->computed_opaque = opaque;
}

void os64_dom_set_text_style(os64_dom_t *dom, os64_dom_text_style_provider_t provider, void *opaque)
{
    if (dom == NULL || dom->closed || dom->departure_finishing || dom->departure_finished) return;
    dom->text_style = provider;
    dom->text_style_opaque = opaque;
}

void os64_dom_set_style_generation(os64_dom_t *dom, os64_dom_style_generation_t generation, void *opaque)
{
    if (dom == NULL || dom->closed || dom->departure_finishing || dom->departure_finished) return;
    dom->style_generation = generation;
    dom->style_generation_opaque = opaque;
}

// The provider's answer for `element` in the snapshot, the owner's door's
// answer: on LIVE, `*made` is true when it made one and false when it could
// not make the style current; THROWN for the budget, or no room for the
// snapshot.
static d_owner_t snapshot_of(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *element, bool *made)
{
    if (dom->snapshot == NULL) {
        dom->snapshot = d_alloc(dom, sizeof(*dom->snapshot));
        if (dom->snapshot == NULL) {
            d_error(ctx, "QuotaExceededError", "No room for a computed style");
            return kThrown;
        }
        dom->snapshot->dom = dom;
    }
    os64_dom_computed_t *s = dom->snapshot;
    s->used = 0;
    s->refused = false;
    s->layouts = s->elapsed_us = 0;
    os64_memset(s->put, 0, sizeof(s->put));
    if (!budget(dom, ctx)) return kThrown;
    d_owner_t owner = d_owner_borrow(dom, ctx);
    if (owner.is != D_OWNER_LIVE) return owner;
    bool ready = dom->computed(dom->computed_opaque, element, s);
    d_provider_leave(dom);
    charge(dom, s->layouts, s->elapsed_us);
    if (!budget_after(dom, ctx, s->layouts)) return kThrown;
    if ((owner = d_owner_live(dom, ctx)).is != D_OWNER_LIVE) return owner;
    if (s->refused) {
        d_error(ctx, "QuotaExceededError", "No room for a computed style");
        return kThrown;
    }
    *made = ready;
    return owner;
}

static const char *snapshot_value(const os64_dom_t *dom, int32_t prop, size_t *length)
{
    const os64_dom_computed_t *s = dom->snapshot;
    if (s == NULL || prop < 0 || prop >= GARB_NPROPS || !s->put[prop]) {
        *length = 0;
        return "";
    }
    *length = s->length[prop];
    return s->text + s->at[prop];
}

/* Resolve Canvas style inputs without a replaceable script getComputedStyle.
 * Detached canvases, hosts without a provider and a retired owner use the
 * specified fallback; the caller goes on with it, so a window retired
 * before the call is no quiet act (d_owner_look). */
JSValue d_computed_property(os64_dom_t *dom,JSContext *ctx,const os64_html_node_t *node,int32_t prop,const char *fallback)
{
    dom=d_owner(dom,node);
    if(!d_in_window_tree(dom,node)||!dom->computed)return JS_NewString(ctx,fallback);
    d_owner_t look=d_owner_look(dom,ctx);
    if(look.is==D_OWNER_INERT)return JS_NewString(ctx,fallback);
    if(look.is!=D_OWNER_LIVE)return JS_EXCEPTION;
    bool made=false;d_owner_t owner=snapshot_of(dom,ctx,node,&made);
    if(owner.is==D_OWNER_INERT)return JS_NewString(ctx,fallback);
    if(owner.is!=D_OWNER_LIVE)return JS_EXCEPTION;
    size_t length=0;const char *text=made?snapshot_value(dom,prop,&length):"";
    return length?JS_NewStringLen(ctx,text,length):JS_NewString(ctx,fallback);
}
JSValue d_computed_color(os64_dom_t *dom,JSContext *ctx,const os64_html_node_t *node)
{ return d_computed_property(dom,ctx,node,GARB_COLOR,"#000000"); }

/* A declaration getComputedStyle made: the binding that made it, the
 * element it reads (its wrapper, which holds the node), and `empty` for a
 * pseudo-element's, which answers nothing until generated content is laid
 * out. Engine memory, traced by the collector, so a page that asks in a
 * loop holds only what it keeps. `dom` holds no count and needs none: a
 * binding's memory is freed only after its engine is destroyed, and with
 * the engine every object a realm of it made (dom.h's order: drain, the
 * engine's destruction, then the free; a cluster frees its members with
 * itself, under the same order), so a declaration never outlives the
 * binding it names. A closed binding is still there to be asked whether
 * it is closed. `shadow` holds its D_STYLE_* bits (d_style_names). */
typedef struct {
    os64_dom_t *dom;
    JSValue element;
    bool empty;
    uint8_t shadow;
} DComputed;

static void computed_finalizer(JSRuntime *rt, JSValue value)
{
    DComputed *c = JS_GetOpaque(value, JS_GetClassID(value));
    if (c == NULL) return;
    JS_FreeValueRT(rt, c->element);
    js_free_rt(rt, c);
}

static void computed_mark(JSRuntime *rt, JSValueConst value, JS_MarkFunc *mark)
{
    DComputed *c = JS_GetOpaque(value, JS_GetClassID(value));
    if (c != NULL) JS_MarkValue(rt, c->element, mark);
}

/* The declaration's properties: libgarb's table, its names sorted as
 * CSSOM lists them (lexicographically, a vendor's prefixed names after the
 * rest), made once at install. */
static int32_t kOrder[GARB_NPROPS];

static int name_order(int32_t a, int32_t b)
{
    const char *x = garb_prop_name((garb_prop_t)a), *y = garb_prop_name((garb_prop_t)b);
    if ((x[0] == '-') != (y[0] == '-')) return x[0] == '-' ? 1 : -1;
    return os64_strcmp(x, y);
}

static void order_properties(void)
{
    for (int32_t i = 0; i < GARB_NPROPS; i++) kOrder[i] = i;
    for (int32_t i = 1; i < GARB_NPROPS; i++)
        for (int32_t k = i; k > 0 && name_order(kOrder[k - 1], kOrder[k]) > 0; k--) {
            int32_t t = kOrder[k];
            kOrder[k] = kOrder[k - 1];
            kOrder[k - 1] = t;
        }
}

// A property's index in libgarb's table by its name, ASCII case folded
// (a custom property's `--` name is not in the table); -1 for none.
static int32_t property_named(const char *name)
{
    for (int32_t i = 0; i < GARB_NPROPS; i++) {
        const char *p = garb_prop_name((garb_prop_t)i), *n = name;
        while (*p != '\0' && *n != '\0' &&
               (*n >= 'A' && *n <= 'Z' ? *n + ('a' - 'A') : *n) == *p) { p++; n++; }
        if (*p == '\0' && *n == '\0') return i;
    }
    return -1;
}

/* The names a declaration answers to that are not longhands (garb_prop_name_at's
 * shorthands, aliases and flow-relative names), each with the longhands it
 * stands for, in the order libgarb sets them when the name is given a
 * CSS-wide keyword: learned once, by reading `<name>:initial`, so the
 * table is libgarb's own and not a second copy of it. A name whose
 * longhands that reading cannot list is kept with none (`n` 0), and
 * answers "". */
#define SHORT_MAX 512
#define SHORT_PROPS D_LONGHANDS_MAX
typedef struct {
    int32_t name_at;
    int32_t n;
    garb_prop_t props[SHORT_PROPS];
} DShort;
static DShort kShort[SHORT_MAX];
static int32_t kShortCount = -1;

static int shorts_learn(os64_dom_t *dom)
{
    if (kShortCount >= 0) return 0;
    garb_set_t *sets = d_alloc(dom, sizeof(*sets) * GARB_NPROPS);
    if (sets == NULL) return -1;
    int32_t count = 0;
    const char *name;
    for (int32_t k = 0; (name = garb_prop_name_at(k)) != NULL && count < SHORT_MAX; k++) {
        if (property_named(name) >= 0) continue;
        DShort *s = &kShort[count++];
        s->name_at = k;
        s->n = 0;
        char text[160];
        int length = os64_snprintf(text, sizeof(text), "%s:initial", name);
        if (length <= 0 || (size_t)length >= sizeof(text)) continue;
        garb_parsed_t parsed = {0};
        garb_status_t status = garb_parse_one_declaration(text, (size_t)length, &parsed);
        /* No memory now is not "no longhands": refused, so a later
         * binding learns the table whole rather than inherit the gap. */
        if (status == GARB_NO_MEMORY || parsed.incomplete) {
            garb_free(&parsed);
            d_free(dom, sets);
            return -1;
        }
        if (status == GARB_OK) {
            garb_reading_t how = {0};
            int32_t n = garb_read_declaration(&parsed, &parsed.decl, how, sets);
            if (n > 0 && n <= SHORT_PROPS) {
                s->n = n;
                for (int32_t i = 0; i < n; i++) s->props[i] = sets[i].prop;
            }
        }
        garb_free(&parsed);
    }
    d_free(dom, sets);
    // A name the table had no room for would read "" here, and d_longhands
    // would give it no longhands, so an inline style's setProperty and
    // removeProperty would no longer reach the longhands it stands for;
    // refuse the table rather than ship that.
    if (name != NULL) return -1;
    kShortCount = count;
    return 0;
}

// A non-longhand's entry by its name, ASCII case folded; NULL for none.
static const DShort *short_named(const char *name)
{
    for (int32_t i = 0; i < kShortCount; i++) {
        const char *p = garb_prop_name_at(kShort[i].name_at), *n = name;
        while (*p != '\0' && *n != '\0' &&
               (*n >= 'A' && *n <= 'Z' ? *n + ('a' - 'A') : *n) == *p) { p++; n++; }
        if (*p == '\0' && *n == '\0') return &kShort[i];
    }
    return NULL;
}

int32_t d_name_longhand(os64_dom_t *dom, int32_t name_at)
{
    if (name_at < 0 || garb_prop_shorthand_at(name_at)) return -1;
    if (name_at < GARB_NPROPS) return name_at;
    if (shorts_learn(dom) < 0) return -2;
    // kShort is learned in garb_prop_name_at's order, so by name_at.
    int32_t lo = 0, hi = kShortCount;
    while (lo < hi) {
        int32_t mid = lo + (hi - lo) / 2;
        if (kShort[mid].name_at < name_at) lo = mid + 1;
        else hi = mid;
    }
    return lo < kShortCount && kShort[lo].name_at == name_at && kShort[lo].n == 1 ? (int32_t)kShort[lo].props[0] : -1;
}

int32_t d_longhands(os64_dom_t *dom, const char *name, size_t length, int32_t *props)
{
    char folded[128];
    if (length == 0 || length >= sizeof(folded)) return 0;
    os64_memcpy(folded, name, length);
    folded[length] = '\0';
    int32_t prop = property_named(folded);
    if (prop >= 0) {
        props[0] = prop;
        return 1;
    }
    if (shorts_learn(dom) < 0) return -1;
    const DShort *s = short_named(folded);
    if (s == NULL) return 0;
    for (int32_t i = 0; i < s->n; i++) props[i] = s->props[i];
    return s->n;
}

/* Whether `s`'s four longhands are a box's sides in CSS's order (top,
 * right, bottom, left), or its corners in theirs (top-left, top-right,
 * bottom-right, bottom-left, whose names hold the same four words in the
 * same order): what the one-to-four value form serializes. */
static bool contains(const char *text, const char *word)
{
    size_t n = os64_strlen(word), length = os64_strlen(text);
    for (size_t at = 0; at + n <= length; at++)
        if (os64_memcmp(text + at, word, n) == 0) return true;
    return false;
}

static bool short_is_box(const DShort *s)
{
    static const char *const kSides[] = {"top", "right", "bottom", "left"};
    if (s->n != 4) return false;
    for (int32_t i = 0; i < 4; i++)
        if (!contains(garb_prop_name(s->props[i]), kSides[i])) return false;
    return true;
}

static bool ends_with(const char *text, const char *suffix)
{
    size_t n = os64_strlen(text), m = os64_strlen(suffix);
    return n >= m && os64_memcmp(text + n - m, suffix, m) == 0;
}

// Whether every longhand of `s` is a grid line (`grid-row-start`...).
static bool short_is_grid_lines(const DShort *s)
{
    for (int32_t i = 0; i < s->n; i++) {
        const char *name = garb_prop_name(s->props[i]);
        if (os64_memcmp(name, "grid-", 5) != 0 || !(ends_with(name, "-start") || ends_with(name, "-end")))
            return false;
    }
    return true;
}

// Whether `s` is a position's x and y (`background-position`), whose
// values are lists, one item a layer.
static bool short_is_position(const DShort *s)
{
    return s->n == 2 && ends_with(garb_prop_name(s->props[0]), "-position-x") &&
           ends_with(garb_prop_name(s->props[1]), "-position-y");
}

// Whether `s` is `transition`'s five longhands, in libgarb's order.
static bool short_is_transition(const DShort *s)
{
    return s->n == 5 && s->props[0] == GARB_TRANSITION_PROPERTY &&
           s->props[1] == GARB_TRANSITION_DURATION &&
           s->props[2] == GARB_TRANSITION_TIMING_FUNCTION &&
           s->props[3] == GARB_TRANSITION_DELAY && s->props[4] == GARB_TRANSITION_BEHAVIOR;
}

#define READ_ONLY "This declaration is a computed style, which a script cannot change"

/* Whether a declaration answers nothing: a pseudo-element's, or an
 * element's that is not in the window's document now (CSSOM: an element
 * whose root has no browsing context, a document made by
 * document.implementation included, has an empty list). */
static bool computed_empty(os64_dom_t *dom, JSContext *ctx, const DComputed *c)
{
    if (c->empty) return true;
    const os64_html_node_t *node = d_node(dom, ctx, c->element);
    return node == NULL || !d_in_window_tree(d_owner(dom, node), node);
}

/* No style provider: a departed window has none and answers `row` as
 * retired; a live one refuses. */
static JSValue no_style(os64_dom_t *dom, JSContext *ctx, unsigned row)
{
    d_owner_t owner = d_owner_live(dom, ctx);
    if (owner.is != D_OWNER_LIVE) return d_owner_refusal(ctx, owner, row);
    return d_error(ctx, "InvalidStateError", "No style provider is installed");
}

/* A longhand's value for the member whose inert answer is `row`. */
static JSValue computed_value(os64_dom_t *dom, JSContext *ctx, const DComputed *c, int32_t prop, unsigned row)
{
    if (computed_empty(dom, ctx, c)) return JS_NewString(ctx, "");
    dom = d_owner(dom, d_node(dom, ctx, c->element));
    if (dom->computed == NULL) return no_style(dom, ctx, row);
    const os64_html_node_t *node = d_node(dom, ctx, c->element);
    if (node == NULL) return JS_EXCEPTION;
    bool made = false;
    d_owner_t owner = snapshot_of(dom, ctx, node, &made);
    if (owner.is != D_OWNER_LIVE) return d_owner_refusal(ctx, owner, row);
    if (!made) return d_error(ctx, "InvalidStateError", "A current style could not be produced");
    size_t length;
    const char *text = snapshot_value(dom, prop, &length);
    return JS_NewStringLen(ctx, text, length);
}

static bool same_text(const char *a, size_t al, const char *b, size_t bl)
{
    return al == bl && os64_memcmp(a, b, al) == 0;
}

/* A position's x and y lists, joined a layer at a time ("x y", a comma
 * between layers); "" when the lists hold different numbers of layers. A
 * layer's value holds no comma (a length, a percentage, a keyword, a
 * calc() of them). */
static JSValue position_value(os64_dom_t *dom, JSContext *ctx, const char *const *text, const size_t *length)
{
    /* Each layer adds a space and each comma gains one: at most twice
     * the two lists, and room for an empty pair's lone space. */
    char *joined = d_alloc(dom, 2 * (length[0] + length[1]) + 2);
    if (joined == NULL) return d_error(ctx, "QuotaExceededError", "No room for a computed style");
    size_t at = 0, x = 0, y = 0;
    bool ok = true;
    for (;;) {
        size_t xs = x, ys = y;
        while (x < length[0] && text[0][x] != ',') x++;
        while (y < length[1] && text[1][y] != ',') y++;
        os64_memcpy(joined + at, text[0] + xs, x - xs);
        at += x - xs;
        joined[at++] = ' ';
        os64_memcpy(joined + at, text[1] + ys, y - ys);
        at += y - ys;
        bool x_more = x < length[0], y_more = y < length[1];
        if (x_more != y_more) { ok = false; break; }
        if (!x_more) break;
        joined[at++] = ',';
        joined[at++] = ' ';
        for (x++; x < length[0] && text[0][x] == ' '; x++) {}
        for (y++; y < length[1] && text[1][y] == ' '; y++) {}
    }
    JSValue value = ok ? JS_NewStringLen(ctx, joined, at) : JS_NewString(ctx, "");
    d_free(dom, joined);
    return value;
}

/* The `index`th item of a computed list, its comma outside any
 * parentheses (an easing's are inside them), without the space after the
 * comma before it; false past the last. */
static bool list_item(const char *text, size_t length, int32_t index, const char **item,
                      size_t *item_length)
{
    size_t start = 0;
    int depth = 0;
    for (size_t i = 0; i <= length; i++) {
        if (i < length && text[i] == '(') depth++;
        else if (i < length && text[i] == ')' && depth > 0) depth--;
        else if (i == length || (text[i] == ',' && depth == 0)) {
            if (index-- == 0) {
                *item = text + start;
                *item_length = i - start;
                return true;
            }
            for (start = i + 1; start < length && text[start] == ' '; start++) {}
        }
    }
    return false;
}

/* `transition` from its longhands, as Chrome writes it (TRANSITIONS.md
 * § 9): one item for each `transition-property` names, the other lists
 * repeated to that length; in an item the property, the duration, the
 * easing, the delay and the behavior, each left out where it is its
 * initial value, but the duration where the delay is written, and the
 * property `all` where it is the only part left. */
static JSValue transition_value(os64_dom_t *dom, JSContext *ctx, const char *const text[5],
                                const size_t length[5])
{
    static const char *const kInitial[5] = {"all", "0s", "ease", "0s", "normal"};
    int32_t counts[5];
    size_t total = 0;
    for (int32_t k = 0; k < 5; k++) {
        const char *item;
        size_t item_length;
        for (counts[k] = 0; list_item(text[k], length[k], counts[k], &item, &item_length);) counts[k]++;
        total += length[k] + 1;
    }
    // An item is no longer than every list whole with a space between,
    // and the comma and space before it.
    total = (total + 2) * (size_t)counts[0];
    char *joined = d_alloc(dom, total);
    if (joined == NULL) return d_error(ctx, "QuotaExceededError", "No room for a computed style");
    size_t at = 0;
    for (int32_t i = 0; i < counts[0]; i++) {
        const char *part[5];
        size_t part_length[5];
        bool initial[5];
        for (int32_t k = 0; k < 5; k++) {
            (void)list_item(text[k], length[k], i % counts[k], &part[k], &part_length[k]);
            initial[k] = same_text(part[k], part_length[k], kInitial[k], os64_strlen(kInitial[k]));
        }
        bool write[5] = {false, !initial[1] || !initial[3], !initial[2], !initial[3], !initial[4]};
        write[0] = !initial[0] || !(write[1] || write[2] || write[3] || write[4]);
        if (i > 0) {
            joined[at++] = ',';
            joined[at++] = ' ';
        }
        bool first = true;
        for (int32_t k = 0; k < 5; k++) {
            if (!write[k]) continue;
            if (!first) joined[at++] = ' ';
            os64_memcpy(joined + at, part[k], part_length[k]);
            at += part_length[k];
            first = false;
        }
    }
    JSValue value = JS_NewStringLen(ctx, joined, at);
    d_free(dom, joined);
    return value;
}

/* A non-longhand, from its longhands' computed values, as a browser
 * serializes the shorthands this knows how to: a position's x and y paired
 * a layer at a time (`background-position: 0% 0%, 50% 100%`); grid lines
 * `auto` when every one is; corners never when one is an ellipse (its two
 * radii take a slashed form, so four equal `10px 5px` corners are not the
 * shorthand `10px 5px`); `font-variant` omits initial parts and writes
 * ligatures before caps; otherwise one value when every longhand agrees
 * (`overflow: visible`, `margin: 0px`); a box's sides or corners in the
 * one-to-four value form; a pair's two values in its order
 * (`overflow: hidden auto`, `gap: 8px 16px`); `transition` an item at a
 * time (transition_value). The rest answer
 * "", which CSSOM allows of a shorthand and which no page can mistake for
 * a value, where a browser writes most of them out (DEBTS.md: `font`,
 * `flex`, `border`, `background`, grid lines, the elliptical corners). */
static JSValue short_value(os64_dom_t *dom, JSContext *ctx, const DComputed *c, const DShort *s, unsigned row)
{
    if (s->n == 0 || computed_empty(dom, ctx, c)) return JS_NewString(ctx, "");
    dom = d_owner(dom, d_node(dom, ctx, c->element));
    if (dom->computed == NULL) return no_style(dom, ctx, row);
    const os64_html_node_t *node = d_node(dom, ctx, c->element);
    if (node == NULL) return JS_EXCEPTION;
    bool made = false;
    d_owner_t owner = snapshot_of(dom, ctx, node, &made);
    if (owner.is != D_OWNER_LIVE) return d_owner_refusal(ctx, owner, row);
    if (!made) return d_error(ctx, "InvalidStateError", "A current style could not be produced");
    const char *text[SHORT_PROPS];
    size_t length[SHORT_PROPS];
    bool same = true, spaced = false;
    for (int32_t i = 0; i < s->n; i++) {
        text[i] = snapshot_value(dom, s->props[i], &length[i]);
        same = same && same_text(text[i], length[i], text[0], length[0]);
        spaced = spaced || os64_memchr(text[i], ' ', length[i]) != NULL;
    }
    if (s->n == 2 && s->props[0] == GARB_FONT_VARIANT_CAPS && s->props[1] == GARB_FONT_VARIANT_LIGATURES) {
        // Both normal and none must stand alone. With noninitial caps,
        // none has no shorthand spelling that preserves both longhands.
        if (!length[0] || !length[1]) return JS_NewString(ctx, "");
        if (same_text(text[0], length[0], "normal", 6)) return JS_NewStringLen(ctx, text[1], length[1]);
        if (same_text(text[1], length[1], "normal", 6)) return JS_NewStringLen(ctx, text[0], length[0]);
        if (same_text(text[1], length[1], "none", 4)) return JS_NewString(ctx, "");
        // The canonical order is the reverse of libgarb's expansion.
        const char *caps = text[0];
        size_t caps_len = length[0];
        text[0] = text[1]; length[0] = length[1];
        text[1] = caps; length[1] = caps_len;
    }
    if (short_is_position(s)) return position_value(dom, ctx, text, length);
    if (short_is_transition(s)) return transition_value(dom, ctx, text, length);
    if (short_is_grid_lines(s))
        return JS_NewString(ctx, same && same_text(text[0], length[0], "auto", 4) ? "auto" : "");
    if (spaced && short_is_box(s) && contains(garb_prop_name(s->props[0]), "radius"))
        return JS_NewString(ctx, "");
    if (same) return JS_NewStringLen(ctx, text[0], length[0]);
    int32_t used;
    if (short_is_box(s)) {
        // top right bottom left: left goes when it is right, bottom when it
        // is top, right when it is top (all four the same answered above).
        used = !same_text(text[1], length[1], text[3], length[3]) ? 4
             : !same_text(text[0], length[0], text[2], length[2]) ? 3 : 2;
    } else if (s->n == 2) {
        used = 2;
    } else {
        return JS_NewString(ctx, "");
    }
    size_t total = 0;
    for (int32_t i = 0; i < used; i++) total += length[i] + 1;
    char *joined = d_alloc(dom, total);
    if (joined == NULL) return d_error(ctx, "QuotaExceededError", "No room for a computed style");
    size_t at = 0;
    for (int32_t i = 0; i < used; i++) {
        if (i != 0) joined[at++] = ' ';
        os64_memcpy(joined + at, text[i], length[i]);
        at += length[i];
    }
    JSValue value = JS_NewStringLen(ctx, joined, at);
    d_free(dom, joined);
    return value;
}

/* A non-longhand's entry in kShort by its garb_prop_name_at index, which
 * shorts_learn stores in rising order. */
static const DShort *short_at(int32_t at)
{
    int32_t low = 0, high = kShortCount;
    while (low < high) {
        int32_t mid = low + (high - low) / 2;
        if (kShort[mid].name_at == at) return &kShort[mid];
        if (kShort[mid].name_at < at) low = mid + 1;
        else high = mid;
    }
    return NULL;
}

/* The value a name libgarb reads has here, by its garb_prop_name_at index.
 * Every name answers as `color` does for a retired owner. */
static JSValue computed_name(os64_dom_t *dom, JSContext *ctx, const DComputed *c, int32_t at)
{
    if (at < GARB_NPROPS) return computed_value(dom, ctx, c, at, D_INERT_CSSSTYLEDECLARATION_COLOR);
    const DShort *s = short_at(at);
    return s != NULL ? short_value(dom, ctx, c, s, D_INERT_CSSSTYLEDECLARATION_COLOR) : JS_NewString(ctx, "");
}

/* A computed declaration's answer to CSSStyleDeclaration's members, which
 * it shares with an element's style (style.c's prototype asks): every read
 * from the element's current style, every change refused. */
JSValue d_computed_member(os64_dom_t *dom, JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv,
                          DDeclMember what, int32_t name_at, bool set)
{
    DComputed *c = JS_GetOpaque(self, dom->computed_class);
    if (c == NULL) return JS_ThrowTypeError(ctx, "Expected a computed CSSStyleDeclaration");
    if (set || what == D_DECL_SET || what == D_DECL_REMOVE)
        return d_error(ctx, "NoModificationAllowedError", READ_ONLY);
    switch (what) {
    case D_DECL_NAME: return computed_name(dom, ctx, c, name_at);
    case D_DECL_TEXT: return JS_NewString(ctx, "");
    case D_DECL_LENGTH: return JS_NewInt32(ctx, computed_empty(dom, ctx, c) ? 0 : GARB_NPROPS);
    case D_DECL_PARENT: return JS_NULL;
    case D_DECL_PRIORITY: return JS_NewString(ctx, "");
    case D_DECL_ITEM: {
        uint32_t index = 0;
        if (argc < 1) return JS_ThrowTypeError(ctx, "item needs an index");
        if (JS_ToUint32(ctx, &index, argv[0]) < 0) return JS_EXCEPTION;
        if (index >= GARB_NPROPS || computed_empty(dom, ctx, c)) return JS_NewString(ctx, "");
        return JS_NewString(ctx, garb_prop_name((garb_prop_t)kOrder[index]));
    }
    case D_DECL_GET: {
        if (argc < 1) return JS_ThrowTypeError(ctx, "getPropertyValue needs a property name");
        DString name = {0};
        if (!d_string(dom, ctx, argv[0], &name)) return JS_EXCEPTION;
        int32_t prop = property_named(name.data);
        const DShort *s = prop < 0 && garb_prop_known(name.data, name.length, !dom->options.modern)
                        ? short_named(name.data) : NULL;
        d_string_free(dom, &name);
        unsigned row = D_INERT_CSSSTYLEDECLARATION_GETPROPERTYVALUE;
        return prop >= 0 ? computed_value(dom, ctx, c, prop, row)
             : s != NULL ? short_value(dom, ctx, c, s, row) : JS_NewString(ctx, "");
    }
    default: return JS_ThrowTypeError(ctx, "Unknown CSSStyleDeclaration member");
    }
}

/* THE NAMES AND INDICES, Chrome's shape (MEMBERS.md § The computed
 * declaration): every name the binding answers to is an own data property,
 * writable as CSSOM's attributes are and refusing every change with
 * NoModificationAllowedError; each index an own, read-only one naming a
 * longhand in kOrder's order while the declaration is not empty. A name
 * yonder does not draw reads "" under a Chrome agent, as an element's
 * style's does.
 *
 * Each hook classifies the key first, which asks only the binding's
 * switches, and wants the binding open only for an index or a name, so a
 * declaration whose binding has closed (a removed frame's) still answers
 * for everything its prototype and its ordinary keys hold: `constructor`,
 * String(), an await's `then` probe, an expando. */
static DComputed *computed_of(JSValueConst object)
{
    JSClassID id;
    return JS_GetAnyOpaque(object, &id);
}

/* What `atom` is to the declaration; D_STYLE_NONE for an object with no
 * record yet. -1 with an exception pending. */
static int computed_key(JSContext *ctx, const DComputed *c, JSAtom atom, DStyleKey *key)
{
    *key = (DStyleKey){.kind = D_STYLE_NONE, .at = -1};
    return c != NULL ? d_style_key(c->dom, ctx, atom, key) : 0;
}

static bool computed_open(JSContext *ctx, const DComputed *c)
{
    if (c == NULL) { d_error(ctx, "InvalidStateError", "Computed style object is closed"); return false; }
    return d_context(c->dom, ctx, OS64_JS_ABI_ID);
}

static int computed_own_property(JSContext *ctx, JSPropertyDescriptor *desc, JSValueConst object, JSAtom atom)
{
    DComputed *c = computed_of(object);
    DStyleKey key;
    if (computed_key(ctx, c, atom, &key) < 0) return -1;
    if (key.kind == D_STYLE_NONE) return 0;
    if (!computed_open(ctx, c)) return -1;
    if (key.kind == D_STYLE_INDEX && (key.index >= GARB_NPROPS || computed_empty(c->dom, ctx, c))) return 0;
    if (desc == NULL) return 1;
    JSValue value = key.kind == D_STYLE_INDEX ? JS_NewString(ctx, garb_prop_name((garb_prop_t)kOrder[key.index]))
                  : key.kind == D_STYLE_DRAWN ? computed_name(c->dom, ctx, c, key.at) : JS_NewString(ctx, "");
    if (JS_IsException(value)) return -1;
    desc->flags = JS_PROP_ENUMERABLE | JS_PROP_CONFIGURABLE | (key.kind == D_STYLE_INDEX ? 0 : JS_PROP_WRITABLE);
    desc->value = value;
    desc->getter = JS_UNDEFINED;
    desc->setter = JS_UNDEFINED;
    return 1;
}

static int computed_own_names(JSContext *ctx, JSPropertyEnum **table, uint32_t *length, JSValueConst object)
{
    DComputed *c = computed_of(object);
    if (c != NULL && (c->shadow & D_STYLE_LISTING)) {
        *table = NULL;
        *length = 0;
        return 0;
    }
    if (!computed_open(ctx, c)) return -1;
    return d_style_names(c->dom, ctx, object, &c->shadow, computed_empty(c->dom, ctx, c) ? 0 : GARB_NPROPS,
                         table, length);
}

static int computed_set(JSContext *ctx, JSValueConst object, JSAtom atom, JSValueConst value,
                        JSValueConst receiver, int flags)
{
    DComputed *c = computed_of(object);
    DStyleKey key;
    if (computed_key(ctx, c, atom, &key) < 0) return -1;
    bool own = JS_IsObject(receiver) && JS_VALUE_GET_PTR(receiver) == JS_VALUE_GET_PTR(object);
    if (own && key.kind != D_STYLE_NONE && !computed_open(ctx, c)) return -1;
    if (own && (key.kind == D_STYLE_DRAWN || key.kind == D_STYLE_UNDRAWN)) {
        d_error(ctx, "NoModificationAllowedError", READ_ONLY);
        return -1;
    }
    if (own && key.kind == D_STYLE_INDEX)
        return JS_DefineProperty(ctx, c->dom->index_guard->value, atom, value, JS_UNDEFINED, JS_UNDEFINED,
                                 JS_PROP_HAS_VALUE | (flags & (JS_PROP_THROW | JS_PROP_THROW_STRICT)));
    // Through another receiver, and with no prototype, as an element's
    // style answers (style_set).
    if (key.kind == D_STYLE_INDEX) {
        int present = computed_own_property(ctx, NULL, object, atom);
        if (present < 0) return -1;
        if (present) return d_style_set_on_receiver(ctx, c->dom->index_guard->value, atom, value, receiver, flags);
    }
    JSValue prototype = JS_GetPrototype(ctx, object);
    if (JS_IsException(prototype)) return -1;
    if (JS_IsNull(prototype))
        return d_style_set_on_receiver(ctx, c != NULL ? c->dom->index_guard->value : JS_UNDEFINED, atom, value,
                                       receiver, flags);
    int result = JS_SetPropertyInternal(ctx, prototype, atom, JS_DupValue(ctx, value), receiver, flags);
    JS_FreeValue(ctx, prototype);
    return result;
}

static int computed_define(JSContext *ctx, JSValueConst object, JSAtom atom, JSValueConst value,
                           JSValueConst getter, JSValueConst setter, int flags)
{
    DComputed *c = computed_of(object);
    DStyleKey key;
    if (computed_key(ctx, c, atom, &key) < 0) return -1;
    bool accessor = (flags & (JS_PROP_HAS_GET | JS_PROP_HAS_SET)) != 0;
    if (key.kind == D_STYLE_INDEX || (key.kind != D_STYLE_NONE && !accessor)) {
        if (!computed_open(ctx, c)) return -1;
        if (key.kind == D_STYLE_INDEX)
            return JS_DefineProperty(ctx, c->dom->index_guard->value, atom, value, getter, setter, flags);
        // As Chrome answers (the kit's cold-read capture): a define that
        // asks nothing succeeds; one that gives a value or asks for any
        // attribute is a change, refused.
        if (!(flags & (JS_PROP_HAS_VALUE | JS_PROP_HAS_WRITABLE | JS_PROP_HAS_ENUMERABLE |
                       JS_PROP_HAS_CONFIGURABLE)))
            return 1;
        d_error(ctx, "NoModificationAllowedError", READ_ONLY);
        return -1;
    }
    // An accessor over a name is an ordinary property until it is deleted,
    // as on an element's style (MEMBERS.md § One shape, Chrome's), and the
    // listing leaves the name to the engine's ordinary keys.
    int result = JS_DefineProperty(ctx, object, atom, value, getter, setter, d_style_over_name(&key, flags));
    if (result > 0 && key.spelled) c->shadow |= D_STYLE_SHADOWED;
    return result;
}

static int computed_delete(JSContext *ctx, JSValueConst object, JSAtom atom)
{
    DComputed *c = computed_of(object);
    DStyleKey key;
    if (computed_key(ctx, c, atom, &key) < 0) return -1;
    if (key.kind != D_STYLE_INDEX) return 1;
    int present = computed_own_property(ctx, NULL, object, atom);
    return present < 0 ? -1 : !present;
}

JSClassExoticMethods d_computed_exotic = {
    .get_own_property = computed_own_property, .get_own_property_names = computed_own_names,
    .define_own_property = computed_define, .delete_property = computed_delete, .set_property = computed_set,
    .prevent_extensions = d_style_prevent_extensions,
};

static JSValue get_computed_style(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv,
                                  int magic, JSValue *data)
{
    (void)self; (void)magic;
    os64_dom_t *dom = d_member_callback(ctx, self, &magic, data, OS64_JS_ABI_ID);
    if (dom == NULL) return JS_EXCEPTION;
    if (argc < 1) return JS_ThrowTypeError(ctx, "getComputedStyle needs an element");
    const os64_html_node_t *node = d_node(dom, ctx, argv[0]);
    if (node == NULL) return JS_EXCEPTION;
    if (node->kind != OS64_HTML_ELEMENT) return JS_ThrowTypeError(ctx, "getComputedStyle needs an element");
    // A pseudo-element, which starts with a colon, has no box here until
    // generated content does (MODERN_WEB.md, slice 8): its declaration is
    // empty. Anything else is the element's own.
    bool empty = false;
    if (argc > 1 && !JS_IsUndefined(argv[1]) && !JS_IsNull(argv[1])) {
        DString pseudo = {0};
        if (!d_string(dom, ctx, argv[1], &pseudo)) return JS_EXCEPTION;
        empty = pseudo.length > 0 && pseudo.data[0] == ':';
        d_string_free(dom, &pseudo);
    }
    /* Made in the receiver window's realm (d_receiver_realm), the window
     * d_member_callback answered. */
    JSValue object = JS_NewObjectClass(d_receiver_realm(dom, ctx), dom->computed_class);
    if (JS_IsException(object)) return object;
    DComputed *c = js_mallocz(ctx, sizeof(*c));
    if (c == NULL) {
        JS_FreeValue(ctx, object);
        return JS_EXCEPTION;
    }
    c->dom = dom;
    c->element = JS_DupValue(ctx, argv[0]);
    c->empty = empty;
    JS_SetOpaque(object, c);
    return object;
}

// document.defaultView: the window, which is where a page that reaches
// getComputedStyle through its document finds it; null for a document with
// no window (HTML: one made by document.implementation), and for a document
// that is no longer its browsing context's active one: its frame removed
// (from the removing task on) or navigated away from, as Chrome answers
// (kit chrome_f36.txt and chrome_f36_nav.txt).
static JSValue default_view(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv,
                            int magic, JSValue *data)
{
    (void)argc; (void)argv; (void)magic;
    os64_dom_t *dom = d_callback(ctx, data, OS64_JS_ABI_ID);
    if (dom == NULL) return JS_EXCEPTION;
    const os64_html_node_t *node = d_node(dom, ctx, self);
    if (node == NULL) return JS_EXCEPTION;
    if (node->kind != OS64_HTML_DOCUMENT) return JS_ThrowTypeError(ctx, "Expected a document");
    os64_dom_t *owner = d_owner(dom, node);
    if (!owner || node != owner->document->document) return JS_NULL;
    const DBrowsingContext *browsing = owner->browsing_context;
    if (browsing && (browsing->discarded || browsing->frame_removed || browsing->active != owner)) return JS_NULL;
    return d_window_identity(owner, ctx);
}

int d_computed_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global)
{
    dom->computed_class = os64_js_class_id(&computed_slot);
    const JSClassDef definition = {.class_name = "CSSStyleDeclaration", .finalizer = computed_finalizer,
                                   .gc_mark = computed_mark, .exotic = &d_computed_exotic};
    if (!JS_IsRegisteredClass(dom->engine, dom->computed_class) && JS_NewClass(dom->engine, dom->computed_class, &definition) < 0) return -1;
    /* A computed declaration and an element's style are one interface,
     * CSSStyleDeclaration (CSSOM), with one prototype, whose members ask
     * d_computed_member of a computed receiver; its names and indices are
     * its own (the exotic methods above), so `instanceof` answers truly for
     * both and no read reaches what only an element's style can answer. */
    JS_SetClassProto(ctx, dom->computed_class, JS_DupValue(ctx, dom->style_prototype->value));
    order_properties();
    if (shorts_learn(dom) < 0) return -1;
    if (d_accessor(dom, ctx, dom->prototypes[D_PROTO_DOCUMENT]->value, "defaultView", default_view, 0, false) < 0 ||
        expose(ctx, global, "CSSStyleDeclaration", 0, NULL, dom->style_prototype->value, JS_UNDEFINED) < 0)
        return -1;
    return d_method(dom, ctx, global, "getComputedStyle", get_computed_style, 1, 0);
}

// ── scrollingElement ────────────────────────────────────────────────────

static bool html_tag(const os64_html_node_t *n, os64_html_tag_t tag)
{
    return n != NULL && n->kind == OS64_HTML_ELEMENT && n->ns == OS64_HTML_NS_HTML && n->tag == tag;
}

static const os64_html_node_t *root_element(const os64_dom_t *dom)
{
    for (const os64_html_node_t *n = dom->document->document->first_child; n != NULL; n = n->next)
        if (n->kind == OS64_HTML_ELEMENT) return n;
    return NULL;
}

// HTML's "the body element": the root html element's first child that is
// a body or a frameset.
static const os64_html_node_t *body_element(const os64_dom_t *dom)
{
    const os64_html_node_t *root = root_element(dom);
    if (!html_tag(root, OS64_HTML_TAG_HTML)) return NULL;
    for (const os64_html_node_t *n = root->first_child; n != NULL; n = n->next)
        if (html_tag(n, OS64_HTML_TAG_BODY) || html_tag(n, OS64_HTML_TAG_FRAMESET)) return n;
    return NULL;
}

// Whether a snapshot's overflow-x or overflow-y is one that scrolls:
// neither visible, nor (unless `clip_scrolls`) clip.
static bool overflows(const os64_dom_t *dom, bool clip_scrolls)
{
    const int32_t props[2] = {GARB_OVERFLOW_X, GARB_OVERFLOW_Y};
    for (int i = 0; i < 2; i++) {
        size_t length;
        const char *v = snapshot_value(dom, props[i], &length);
        if (length > 0 && os64_strcmp(v, "visible") != 0 && (clip_scrolls || os64_strcmp(v, "clip") != 0))
            return true;
    }
    return false;
}

// Whether the snapshot's element generates no box of its own: `display`
// none or contents (or no style at all).
static bool boxless(const os64_dom_t *dom)
{
    size_t length;
    const char *display = snapshot_value(dom, GARB_DISPLAY, &length);
    return length == 0 || os64_strcmp(display, "none") == 0 || os64_strcmp(display, "contents") == 0;
}

// CSSOM View's "potentially scrollable" for the body (as its
// scrollingElement steps): the body has an associated box, and its parent's
// and its own overflow-x or overflow-y are each neither visible nor clip —
// the parent's `clip` counting as `hidden`, as the WPT holds it. The body
// has no box when it is display none or contents, or when its parent (the
// root, whose own computed display is not the body's) generates none, as
// `html { display: none }` does. The owner's door's answer; `*scrolls` is
// false from the start and made true only on LIVE. With no style provider
// nothing is known to scroll.
static d_owner_t body_scrolls(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *body, bool *scrolls)
{
    *scrolls = false;
    if (dom->computed == NULL || body->parent == NULL) return (d_owner_t){D_OWNER_LIVE};
    bool made = false;
    d_owner_t owner = snapshot_of(dom, ctx, body, &made);
    if (owner.is != D_OWNER_LIVE || !made) return owner;
    if (boxless(dom) || !overflows(dom, false)) return owner;
    if ((owner = snapshot_of(dom, ctx, body->parent, &made)).is != D_OWNER_LIVE || !made) return owner;
    size_t length;
    const char *display = snapshot_value(dom, GARB_DISPLAY, &length);
    if (length == 0 || os64_strcmp(display, "none") == 0) return owner;
    *scrolls = overflows(dom, true);
    return owner;
}

static JSValue scrolling_element(os64_dom_t *dom, JSContext *ctx)
{
    if (dom->document->quirks != OS64_HTML_QUIRKS) {
        const os64_html_node_t *root = root_element(dom);
        return root != NULL ? d_wrap(dom, ctx, root) : JS_NULL;
    }
    const os64_html_node_t *body = body_element(dom);
    if (body == NULL) return JS_NULL;
    bool scrolls = false;
    // A retired window's body has no layout, so it is not potentially
    // scrollable: the body (scrolls stays false).
    if (body_scrolls(dom, ctx, body, &scrolls).is == D_OWNER_THROWN) return JS_EXCEPTION;
    return scrolls ? JS_NULL : d_wrap(dom, ctx, body);
}

// ── An element's scroll (CSSOM View § 7, Extensions to the Element
// interface) ──────────────────────────────────────────────────────────

enum { SCROLLS_NOTHING, SCROLLS_VIEW, SCROLLS_OWN };

// What scrolling `element` scrolls, as the setters' and scroll()'s steps
// decide it: nothing for an element of a document that is not the
// window's or the root in quirks mode; the view for the root, whatever its
// namespace, and for the body in quirks mode when it is not potentially
// scrollable; nothing for another foreign element (outside the geometry
// contract); else its own scroll container. yonder's geometry snapshot
// reads by the same rule. The owner's door's answer; `*scrolled` is
// SCROLLS_NOTHING from the start and chosen only on LIVE.
static d_owner_t scroll_owner(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *element, int *scrolled)
{
    d_owner_t owner = {D_OWNER_LIVE};
    *scrolled = SCROLLS_NOTHING;
    if (!d_window_document(dom, element)) return owner;
    bool quirks = dom->document->quirks == OS64_HTML_QUIRKS;
    if (element == root_element(dom)) {
        *scrolled = quirks ? SCROLLS_NOTHING : SCROLLS_VIEW;
        return owner;
    }
    if (element->ns != OS64_HTML_NS_HTML) return owner;
    if (quirks && element == body_element(dom)) {
        bool scrolls = false;
        if ((owner = body_scrolls(dom, ctx, element, &scrolls)).is != D_OWNER_LIVE) return owner;
        if (!scrolls) {
            *scrolled = SCROLLS_VIEW;
            return owner;
        }
    }
    *scrolled = SCROLLS_OWN;
    return owner;
}

// `element` scrolled to (x, y), or by it when `by`: the view, or its own
// container through the provider, which clamps it. The view's scroll is
// always given as a place. The owner's door's answer: LIVE once scrolled.
static d_owner_t element_scroll_to(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *element, int scrolled,
                                   double x, double y, bool by)
{
    d_owner_t owner = d_owner_live(dom, ctx);
    if (owner.is != D_OWNER_LIVE) return owner;
    if (scrolled == SCROLLS_VIEW) return view_scroll_to(dom, ctx, x, y);
    if (scrolled != SCROLLS_OWN || dom->view.scroll_element == NULL) return owner;
    if (!budget(dom, ctx)) return kThrown;
    if ((owner = d_owner_borrow(dom, ctx)).is != D_OWNER_LIVE) return owner;
    os64_dom_geometry_stats_t cost = {0};
    bool ready = dom->view.scroll_element(dom->view.opaque, element, x, y, by, &cost);
    d_provider_leave(dom);
    charge(dom, cost.layouts, cost.elapsed_us);
    if (!budget_after(dom, ctx, cost.layouts)) return kThrown;
    if ((owner = d_owner_live(dom, ctx)).is != D_OWNER_LIVE) return owner;
    if (!ready) {
        d_error(ctx, "InvalidStateError", "A current layout could not be produced");
        return kThrown;
    }
    return owner;
}

enum { E_LEFT, E_TOP, E_WIDTH, E_HEIGHT, E_SCROLL, E_SCROLL_BY };

static JSValue element_scroll_member(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv, int magic,
                                     JSValue *data)
{
    os64_dom_t *dom = d_callback(ctx, data, OS64_JS_ABI_ID);
    if (dom == NULL) return JS_EXCEPTION;
    const os64_html_node_t *element = d_node(dom, ctx, self);
    if (element == NULL) return JS_EXCEPTION;
    if (element->kind != OS64_HTML_ELEMENT) return JS_ThrowTypeError(ctx, "Scrolling requires an element");
    bool set = (magic & D_SET) != 0;
    magic &= ~D_SET;
    if (magic == E_WIDTH || magic == E_HEIGHT) {
        os64_dom_geometry_t g;
        if (d_geometry_read(dom, ctx, element, OS64_DOM_NEED_REACH, &g).is == D_OWNER_THROWN) return JS_EXCEPTION;
        return JS_NewInt32(ctx, magic == E_WIDTH ? g.scroll_width : g.scroll_height);
    }
    // The setters and the methods read their arguments before anything
    // else, as WebIDL converts them.
    double x = 0, y = 0;
    bool has_x = false, has_y = false;
    if (set) {
        double v;
        if (finite_number(ctx, argc > 0 ? argv[0] : JS_UNDEFINED, &v) < 0) return JS_EXCEPTION;
        if (magic == E_LEFT) x = v, has_x = true;
        else y = v, has_y = true;
    } else if (argc >= 2) {
        if (finite_number(ctx, argv[0], &x) < 0 || finite_number(ctx, argv[1], &y) < 0) return JS_EXCEPTION;
        has_x = has_y = true;
    } else if (scroll_options(ctx, argc > 0 ? argv[0] : JS_UNDEFINED, &has_x, &x, &has_y, &y) < 0) {
        return JS_EXCEPTION;
    }
    dom = d_owner(dom, element);
    // A retired owner's: the setters do nothing, the methods their rows.
    unsigned row = set ? (magic == E_LEFT ? D_INERT_ELEMENT_SET_SCROLLLEFT : D_INERT_ELEMENT_SET_SCROLLTOP)
                 : magic == E_SCROLL_BY ? D_INERT_ELEMENT_SCROLLBY : D_INERT_ELEMENT_SCROLL;
    int owner = SCROLLS_NOTHING;
    d_owner_t door = scroll_owner(dom, ctx, element, &owner);
    if (door.is != D_OWNER_LIVE) return d_owner_refusal(ctx, door, row);
    if (owner == SCROLLS_NOTHING) return JS_UNDEFINED;
    // An element's door is never handed a place read back through the
    // integer getter, which could move it by a rounding: an axis the call
    // leaves alone goes as NaN, kept where it is, and scrollBy goes as the
    // delta for the host to add. The view's door takes both numbers, made
    // from the view's own place.
    bool by = magic == E_SCROLL_BY;
    if (owner == SCROLLS_OWN) {
        if (!has_x) x = NAN;
        if (!has_y) y = NAN;
        door = element_scroll_to(dom, ctx, element, owner, x, y, by);
    } else {
        os64_dom_view_t now;
        if (!view_scrolled(dom, ctx, &now)) return JS_EXCEPTION;
        x = !has_x ? now.scroll_x : by ? x + now.scroll_x : x;
        y = !has_y ? now.scroll_y : by ? y + now.scroll_y : y;
        door = element_scroll_to(dom, ctx, element, owner, x, y, false);
    }
    return door.is == D_OWNER_LIVE ? JS_UNDEFINED : d_owner_refusal(ctx, door, row);
}

/* The element scroll row (modern.c): scrollLeft and scrollTop given their
 * setters beside the geometry's getters, scrollWidth and scrollHeight, and
 * scroll, scrollTo and scrollBy; members of Element's prototype and none of
 * window's. */
int d_element_scroll_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global)
{
    (void)global;
    JSValueConst element = dom->prototypes[D_PROTO_ELEMENT]->value;
    static const struct { const char *name; int magic; } kSetters[] = {{"scrollLeft", E_LEFT}, {"scrollTop", E_TOP}};
    for (int i = 0; i < 2; i++) {
        JSAtom atom = JS_NewAtom(ctx, kSetters[i].name);
        if (atom == JS_ATOM_NULL) return -1;
        JSPropertyDescriptor desc;
        int found = JS_GetOwnProperty(ctx, &desc, element, atom);
        if (found <= 0) {
            JS_FreeAtom(ctx, atom);
            if (found == 0) JS_ThrowTypeError(ctx, "Element has no %s getter", kSetters[i].name);
            return -1;
        }
        JS_FreeValue(ctx, desc.value);
        JS_FreeValue(ctx, desc.setter);
        JSValue setter = JS_NewCFunctionDataOwnRealm(ctx, element_scroll_member, 1, kSetters[i].magic | D_SET, 1,
                                                     &dom->anchor->value);
        if (!JS_IsException(setter) && d_function_name(ctx, setter, "set ", kSetters[i].name) < 0) {
            JS_FreeValue(ctx, setter);
            setter = JS_EXCEPTION;
        }
        int status = JS_IsException(setter) ? -1
            : JS_DefinePropertyGetSet(ctx, element, atom, desc.getter, setter,
                                      JS_PROP_CONFIGURABLE | JS_PROP_ENUMERABLE);
        if (JS_IsException(setter)) JS_FreeValue(ctx, desc.getter);
        JS_FreeAtom(ctx, atom);
        if (status < 0) return -1;
    }
    if (d_accessor(dom, ctx, element, "scrollWidth", element_scroll_member, E_WIDTH, false) < 0 ||
        d_accessor(dom, ctx, element, "scrollHeight", element_scroll_member, E_HEIGHT, false) < 0 ||
        d_method(dom, ctx, element, "scroll", element_scroll_member, 0, E_SCROLL) < 0 ||
        d_method(dom, ctx, element, "scrollTo", element_scroll_member, 0, E_SCROLL) < 0 ||
        d_method(dom, ctx, element, "scrollBy", element_scroll_member, 0, E_SCROLL_BY) < 0)
        return -1;
    return 0;
}

/* ── scrollIntoView (CSSOM View § 7.1; MEMBERS.md § scrollIntoView) ───── */

static const char *const kAligns[] = {"start", "center", "end", "nearest"};
static const char *const kContainers[] = {"all", "nearest"};
static const char *const kBehaviors[] = {"auto", "instant", "smooth"};

// `options`' member `name` as one of the enum's `n` `words`: its index, the
// default `fallback` when the member is undefined, or -1 with a TypeError
// pending.
static int enum_member(JSContext *ctx, JSValueConst options, const char *name, const char *const *words, int n,
                       int fallback)
{
    JSValue value = d_dictionary_get(ctx, options, name);
    if (JS_IsException(value)) return -1;
    if (JS_IsUndefined(value)) return fallback;
    const char *word = JS_ToCString(ctx, value);
    JS_FreeValue(ctx, value);
    if (word == NULL) return -1;
    int found = -1;
    for (int i = 0; i < n && found < 0; i++)
        if (os64_strcmp(word, words[i]) == 0) found = i;
    JS_FreeCString(ctx, word);
    if (found < 0) JS_ThrowTypeError(ctx, "The provided value is not a valid enum value of %s", name);
    return found;
}

// The argument, (boolean or ScrollIntoViewOptions), as WebIDL converts the
// union: undefined, null and any object are the dictionary, its members
// read in its order (behavior, then block, container, inline); anything
// else a boolean, true the dictionary's defaults and false `block: end`.
// 0, or -1 with the exception pending.
static int reveal_options(JSContext *ctx, JSValueConst arg, os64_dom_reveal_t *how)
{
    *how = (os64_dom_reveal_t){OS64_DOM_ALIGN_START, OS64_DOM_ALIGN_NEAREST, false};
    if (!JS_IsUndefined(arg) && !JS_IsNull(arg) && !JS_IsObject(arg)) {
        if (!JS_ToBool(ctx, arg)) how->block = OS64_DOM_ALIGN_END;
        return 0;
    }
    if (!JS_IsObject(arg)) return 0;
    int behavior = enum_member(ctx, arg, "behavior", kBehaviors, 3, 0);
    int block = behavior < 0 ? -1 : enum_member(ctx, arg, "block", kAligns, 4, OS64_DOM_ALIGN_START);
    int container = block < 0 ? -1 : enum_member(ctx, arg, "container", kContainers, 2, 0);
    int inline_axis = container < 0 ? -1 : enum_member(ctx, arg, "inline", kAligns, 4, OS64_DOM_ALIGN_NEAREST);
    if (inline_axis < 0) return -1;
    *how = (os64_dom_reveal_t){(uint8_t)block, (uint8_t)inline_axis, container == 1};
    return 0;
}

// Where along one axis a view [at, at + view) must start to show [b0, b1)
// as `how` aligns it: the host's rule (libflow's flow_reveal_axis), for a
// provider with no `reveal`, which can move the view alone.
static double align_axis(double at, double view, double b0, double b1, int how)
{
    if (how == OS64_DOM_ALIGN_START) return b0;
    if (how == OS64_DOM_ALIGN_END) return b1 - view;
    if (how == OS64_DOM_ALIGN_CENTER) return b0 + (b1 - b0 - view) / 2;
    bool before = b0 < at, after = b1 > at + view;
    if (before == after) return at;
    return before == (b1 - b0 <= view) ? b0 : b1 - view;
}

// The scroll itself: the provider's `reveal`, or with none the view moved
// to show the element's rectangle. The owner's door's answer: LIVE once
// made.
static d_owner_t reveal(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *element,
                        const os64_dom_reveal_t *how)
{
    d_owner_t owner;
    if (dom->view.reveal == NULL) {
        os64_dom_geometry_t g;
        if ((owner = d_geometry_read(dom, ctx, element, OS64_DOM_NEED_ALL, &g)).is != D_OWNER_LIVE) return owner;
        if (!g.boxed) return owner;
        os64_dom_view_t now = d_view_now(dom);
        double x = align_axis(now.scroll_x, now.width, now.scroll_x + g.x, now.scroll_x + g.x + g.width,
                              how->inline_axis);
        double y = align_axis(now.scroll_y, now.height, now.scroll_y + g.y, now.scroll_y + g.y + g.height,
                              how->block);
        return view_scroll_to(dom, ctx, x, y);
    }
    if ((owner = d_owner_live(dom, ctx)).is != D_OWNER_LIVE) return owner;
    if (!budget(dom, ctx)) return kThrown;
    if ((owner = d_owner_borrow(dom, ctx)).is != D_OWNER_LIVE) return owner;
    os64_dom_geometry_stats_t cost = {0};
    bool ready = dom->view.reveal(dom->view.opaque, element, how, &cost);
    d_provider_leave(dom);
    charge(dom, cost.layouts, cost.elapsed_us);
    if (!budget_after(dom, ctx, cost.layouts)) return kThrown;
    if ((owner = d_owner_live(dom, ctx)).is != D_OWNER_LIVE) return owner;
    if (!ready) {
        d_error(ctx, "InvalidStateError", "A current layout could not be produced");
        return kThrown;
    }
    return owner;
}

void d_view_step_owe(os64_dom_t *dom)
{
    if (dom->view.step_owed != NULL && d_provider_enter(dom)) {
        dom->view.step_owed(dom->view.opaque);
        d_provider_leave(dom);
    }
}

// The promise's resolving functions kept for the next view step, which the
// host is told it owes (step_owed). The caller keeps its own references.
// 0, or -1 with the exception pending.
static int reveal_keep(os64_dom_t *dom, JSContext *ctx, const JSValue resolving[2])
{
    if (dom->reveals == NULL || JS_IsUndefined(dom->reveals->value)) {
        JSValue list = JS_NewArray(ctx);
        if (JS_IsException(list)) return -1;
        if (dom->reveals == NULL) {
            if ((dom->reveals = d_retain(dom, ctx, list)) == NULL) return -1;
        } else {
            dom->reveals->value = list;
        }
    }
    // Defined, not set: a set would ask a setter a page put on
    // Array.prototype. A pair half written is past reveals_owed, so the
    // step never reads it and the next call writes over it.
    uint32_t at = 2 * dom->reveals_owed;
    if (JS_DefinePropertyValueUint32(ctx, dom->reveals->value, at, JS_DupValue(ctx, resolving[0]), JS_PROP_C_W_E) < 0 ||
        JS_DefinePropertyValueUint32(ctx, dom->reveals->value, at + 1, JS_DupValue(ctx, resolving[1]),
                                     JS_PROP_C_W_E) < 0)
        return -1;
    dom->reveals_owed++;
    d_view_step_owe(dom);
    return 0;
}

// A fresh ScrollResult, its `interrupted` an own data property as WebIDL
// makes a dictionary's members, so nothing on Object.prototype is asked.
// JS_EXCEPTION, with the exception pending, only when memory ran out.
static JSValue scroll_result(JSContext *ctx)
{
    JSValue result = JS_NewObject(ctx);
    if (!JS_IsException(result) &&
        JS_DefinePropertyValueStr(ctx, result, "interrupted", JS_FALSE, JS_PROP_C_W_E) < 0) {
        JS_FreeValue(ctx, result);
        return JS_EXCEPTION;
    }
    return result;
}

/* Element.scrollIntoView: the scroll made at once, the promise settled at
 * the binding's next view step, after its resize and scroll events, which
 * is where Chrome settles it (after the scroll's end); a step is owed for
 * it whether or not anything moved, which the host is told (step_owed) and
 * may ask (os64_dom_view_owed). A binding with no
 * view settles at once. A target outside the window's tree (detached, or
 * in a document of its own) makes no scroll and settles at the step;
 * a connected element with no box is asked about, since knowing it has
 * none takes the layout. A retired window's call makes no scroll and its
 * promise is never settled, as Chrome's is not. A failure, in converting the argument, in
 * making the scroll (the host's service inactive, no layout to be had)
 * or in making the result or keeping the promise, rejects the promise
 * (WebIDL: an operation returning a promise turns its exceptions into
 * one), unless the runtime made it uncatchable (the
 * budget spent, a cancel, a memory limit): that one stays pending and the
 * call throws, so it reaches the script's runner. */
JSValue d_view_member(os64_dom_t *dom, JSContext *ctx, JSValueConst self, const os64_html_node_t *node, int magic,
                      int argc, JSValueConst *argv)
{
    (void)magic;
    os64_dom_reveal_t how;
    bool failed = reveal_options(ctx, argc > 0 ? argv[0] : JS_UNDEFINED, &how) < 0;
    if (failed && !d_exception_catchable(ctx)) return JS_EXCEPTION;
    JSValue refusal = failed ? JS_GetException(ctx) : JS_UNDEFINED;
    JSValue resolving[2];
    /* The element's promise, or the member's for options that do not
     * convert, a refusal before the steps (d_object_realm says why). */
    JSValue promise = JS_NewPromiseCapability(failed ? ctx : d_object_realm(ctx, self), resolving);
    if (JS_IsException(promise)) {
        JS_FreeValue(ctx, refusal);
        return promise;
    }
    JSValue settled = JS_UNDEFINED;
    if (!failed && dom->view.read == NULL) {
        JSValue result = scroll_result(ctx);
        if (!JS_IsException(result)) settled = JS_Call(ctx, resolving[0], JS_UNDEFINED, 1, &result);
        else if (d_exception_catchable(ctx)) {
            failed = true;
            refusal = JS_GetException(ctx);
        } else settled = JS_EXCEPTION;
        JS_FreeValue(ctx, result);
    } else if (!failed) {
        d_owner_t owner = {D_OWNER_LIVE};
        if (d_in_window_tree(dom, node)) owner = reveal(dom, ctx, node, &how);
        if (owner.is == D_OWNER_THROWN) settled = JS_EXCEPTION;
        // A retired window's view takes no step: its promise is never settled.
        else if (owner.is == D_OWNER_LIVE && reveal_keep(dom, ctx, resolving) < 0) settled = JS_EXCEPTION;
        if (JS_IsException(settled) && d_exception_catchable(ctx)) {
            failed = true;
            refusal = JS_GetException(ctx);
        }
    }
    if (failed) settled = JS_Call(ctx, resolving[1], JS_UNDEFINED, 1, &refusal);
    JS_FreeValue(ctx, refusal);
    JS_FreeValue(ctx, resolving[0]);
    JS_FreeValue(ctx, resolving[1]);
    if (JS_IsException(settled)) {
        JS_FreeValue(ctx, promise);
        return JS_EXCEPTION;
    }
    JS_FreeValue(ctx, settled);
    return promise;
}

// The view step's scrollIntoView task: every promise kept since the last
// step resolved, in call order, with a fresh ScrollResult each (rejected
// when memory runs out making one). The array
// is taken first, so a call a resolution runs (a page's `then` getter on
// Object.prototype) waits for the next step.
static bool reveals_step(os64_dom_t *dom, os64_js_outcome_t *outcome)
{
    if (dom->reveals_owed == 0 || dom->reveals == NULL) return false;
    JSValue list = dom->reveals->value;
    uint32_t n = dom->reveals_owed;
    dom->reveals->value = JS_UNDEFINED;
    dom->reveals_owed = 0;
    char name[OS64_JS_SOURCE_NAME_CAP];
    os64_snprintf(name, sizeof(name), "%.*s#scroll-into-view", (int)(sizeof(name) - 40),
                  dom->url != NULL ? dom->url : "about:blank");
    // Between tasks on a live realm the begin fails only once the runtime
    // has failed for good, when no promise can be settled again, so the
    // list taken above is dropped with it.
    if (os64_js_realm_task_begin(dom->realm, OS64_JS_ABI_ID, name, outcome) == OS64_JS_OK) {
        os64_js_outcome_t access;
        JSContext *ctx = os64_js_realm_context(dom->realm, OS64_JS_ABI_ID, &access);
        if (ctx == NULL) d_outcome_fold(outcome, &access);
        for (uint32_t i = 0; ctx != NULL && i < n && d_delivery_active(dom); i++) {
            JSValue resolving[2] = {JS_GetPropertyUint32(ctx, list, 2 * i), JS_GetPropertyUint32(ctx, list, 2 * i + 1)};
            JSValue result = scroll_result(ctx);
            bool resolved = !JS_IsException(result), stop = false;
            // A result memory could not make rejects with the engine's
            // error, unless the runtime made it uncatchable: then nothing
            // more is settled, and the task's end reports why.
            if (!resolved) {
                stop = !d_exception_catchable(ctx);
                result = JS_GetException(ctx);
            }
            JSValue settle = resolving[resolved ? 0 : 1];
            // Through the realm's own call, so the budget and guard apply to
            // whatever page code a resolution runs.
            if (!stop && !JS_IsException(settle)) {
                os64_js_outcome_t call;
                os64_js_realm_call(dom->realm, OS64_JS_ABI_ID, settle, JS_UNDEFINED, 1, &result, NULL, &call);
                d_outcome_fold(outcome, &call);
            }
            JS_FreeValue(ctx, result);
            JS_FreeValue(ctx, resolving[0]);
            JS_FreeValue(ctx, resolving[1]);
            if (stop) break;
        }
        d_task_finish(dom, outcome);
    }
    d_task_close(dom, name, outcome);
    JS_FreeValueRT(dom->engine, list);
    return true;
}

static JSValue view_member(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv,
                           int magic, JSValue *data)
{
    os64_dom_t *dom = d_member_callback(ctx, self, &magic, data, OS64_JS_ABI_ID);
    if (dom == NULL) return JS_EXCEPTION;
    bool set = (magic & D_SET) != 0;
    magic &= ~D_SET;
    if (set) {
        // [Replaceable]: the page's own property takes the name's place.
        JSValue global = d_binding_global(dom, ctx);
        int done = JS_DefinePropertyValueStr(ctx, global, kViewNames[magic],
                                             JS_DupValue(ctx, argc > 0 ? argv[0] : JS_UNDEFINED),
                                             JS_PROP_C_W_E);
        JS_FreeValue(ctx, global);
        return done < 0 ? JS_EXCEPTION : JS_UNDEFINED;
    }
    // scroll() and scrollTo() are one operation, and one answer.
    if (magic == V_SCROLL_TO || magic == V_SCROLL_BY)
        return scroll_method(dom, ctx, argc, argv, magic == V_SCROLL_BY,
                             magic == V_SCROLL_BY ? D_INERT_WINDOW_SCROLLBY : D_INERT_WINDOW_SCROLLTO);
    /* window.focus() and blur(): the window a page is shown in is the
     * person's to raise or leave, so both do nothing here (HTML: blur()'s
     * steps are to do nothing; focus() on a top-level window only
     * encourages the browser to bring it forward). A frame's window does
     * nothing either, where other browsers move the focus into its
     * document: a DEBTS.md row. */
    if (magic == V_FOCUS) return JS_UNDEFINED;
    if (magic == V_SCROLLING_ELEMENT) {
        const os64_html_node_t *node = d_node(dom, ctx, self);
        if (node == NULL) return JS_EXCEPTION;
        if (node->kind != OS64_HTML_DOCUMENT) return JS_ThrowTypeError(ctx, "Expected a document");
        /* A window's document answers by its own window's mode, whichever
         * window's getter is called (d_owner). */
        os64_dom_t *owner = d_owner(dom, node);
        if (owner != NULL && node == owner->document->document) return scrolling_element(owner, ctx);
        /* A document made by document.implementation is in no-quirks mode,
         * so its scrolling element is its root element (CSSOM View). */
        for (const os64_html_node_t *n = node->first_child; n != NULL; n = n->next)
            if (n->kind == OS64_HTML_ELEMENT) return d_wrap(dom, ctx, n);
        return JS_NULL;
    }
    d_owner_t owner = d_owner_live(dom, ctx);
    if (owner.is != D_OWNER_LIVE) return d_owner_refusal(ctx, owner, kViewInert[magic]);
    if (magic >= V_SCREEN_X && magic <= V_SCREEN_TOP) {
        // The window's place, asked of the host at each read: it is not
        // part of the view (d_view_now), which a page may read many times a
        // frame, and it costs the host a question of its own.
        int32_t x = 0, y = 0;
        if (dom->view.position != NULL && d_provider_enter(dom)) {
            dom->view.position(dom->view.opaque, &x, &y);
            d_provider_leave(dom);
        }
        if ((owner = d_owner_live(dom, ctx)).is != D_OWNER_LIVE) return d_owner_refusal(ctx, owner, kViewInert[magic]);
        return JS_NewInt32(ctx, magic <= V_SCREEN_LEFT ? x : y);
    }
    os64_dom_view_t v;
    if (magic <= V_PAGE_Y_OFFSET) {
        if (!view_scrolled(dom, ctx, &v)) return JS_EXCEPTION;
    } else {
        v = d_view_now(dom);
    }
    if ((owner = d_owner_live(dom, ctx)).is != D_OWNER_LIVE) return d_owner_refusal(ctx, owner, kViewInert[magic]);
    switch (magic) {
    case V_SCROLL_X: case V_PAGE_X_OFFSET: return JS_NewFloat64(ctx, v.scroll_x);
    case V_SCROLL_Y: case V_PAGE_Y_OFFSET: return JS_NewFloat64(ctx, v.scroll_y);
    case V_INNER_WIDTH:
        if (dom->view.told_by_reads && !dom->view_stepped) dom->view_seen.width = v.width;
        return JS_NewInt32(ctx, v.width);
    case V_INNER_HEIGHT:
        if (dom->view.told_by_reads && !dom->view_stepped) dom->view_seen.height = v.height;
        return JS_NewInt32(ctx, v.height);
    case V_OUTER_WIDTH: return JS_NewInt32(ctx, v.outer_width);
    case V_OUTER_HEIGHT: return JS_NewInt32(ctx, v.outer_height);
    default: return JS_ThrowTypeError(ctx, "Unknown view member");
    }
}

int d_view_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global)
{
    for (int i = 0; i < V_ACCESSORS; i++)
        if (d_accessor(dom, ctx, global, kViewNames[i], view_member, i, true) < 0) return -1;
    JSValueConst document = dom->prototypes[D_PROTO_DOCUMENT]->value;
    if (d_method(dom, ctx, global, "scroll", view_member, 0, V_SCROLL_TO) < 0 ||
        d_method(dom, ctx, global, "scrollTo", view_member, 0, V_SCROLL_TO) < 0 ||
        d_method(dom, ctx, global, "scrollBy", view_member, 0, V_SCROLL_BY) < 0 ||
        d_method(dom, ctx, global, "focus", view_member, 0, V_FOCUS) < 0 ||
        d_method(dom, ctx, global, "blur", view_member, 0, V_FOCUS) < 0 ||
        d_accessor(dom, ctx, document, "scrollingElement", view_member, V_SCROLLING_ELEMENT, false) < 0)
        return -1;
    return 0;
}

// ── matchMedia ──────────────────────────────────────────────────────────

/* One MediaQueryList the page made, in the binding's ledger: its list as
 * the page wrote it and as CSSOM serialises it, what `matches` last
 * answered to a step (and whether that change is still owed an event),
 * and its target record once a listener or onchange was asked for, which
 * holds the object from then on. Until then the object may be collected,
 * and its finalizer only marks the record, which matchMedia frees. */
typedef struct DMedia {
    struct DMedia *next;
    /* The binding whose list it is, matchMedia's receiver's, which every
     * member acts on whichever window's member is called (internal.h
     * § d_receiver_binding). */
    os64_dom_t *dom;
    char *query, *media;
    DValue *entry;
    bool matches, owed, collected;
    /* libgarb could not read the list whole (it nests past GARB_DEPTH_MAX,
     * or memory ran short reading or writing it): what was read is a
     * different list, so
     * it is `not all`, which never matches, rather than a refusal, since
     * matchMedia answers every string with a list. */
    bool unread;
} DMedia;

static void media_finalizer(JSRuntime *rt, JSValue value)
{
    (void)rt;
    DMedia *m = JS_GetOpaque(value, JS_GetClassID(value));
    if (m != NULL) m->collected = true;
}

// libgarb's grown buffer in the binding's ledger (garb_grow_t).
static void *media_grow(void *ctx, void *old, size_t old_size, size_t new_size)
{
    os64_dom_t *dom = ctx;
    char *grown = new_size > 0 ? d_alloc(dom, new_size) : NULL;
    if (new_size > 0 && grown == NULL) return NULL;
    if (grown != NULL && old != NULL) os64_memcpy(grown, old, old_size < new_size ? old_size : new_size);
    d_free(dom, old);
    return grown;
}

static bool media_matches(os64_dom_t *dom, const DMedia *m, const os64_dom_view_t *v)
{
    garb_env_t env = {.width = v->width, .height = v->height, .dark = v->dark,
                      .reduced_motion = v->reduced_motion,
                      .scripting = dom->options.scripting && !d_sandboxed(dom, WAY_SANDBOX_SCRIPTS)};
    if (!d_screen_media(dom, &env.device_width, &env.device_height, &env.resolution)) return false;
    return !m->unread && garb_media_text_matches(m->query, env);
}

static void media_free(os64_dom_t *dom, DMedia *m)
{
    d_free(dom, m->query);
    d_free(dom, m->media);
    d_free(dom, m);
}

// The records whose objects are gone and that nothing holds.
// Whether anything listens on a list's entry: a listener, or a handler slot
// holding a handler, of any type.
static bool listened(const DValue *entry)
{
    for (const DListener *l = entry->listeners; l != NULL; l = l->next)
        if (!l->removed &&
            (l->handler == D_LISTENER || l->handler == D_SLOT_FUNCTION || l->handler == D_SLOT_UNCOMPILED))
            return true;
    return false;
}

// THE ENTRIES NOTHING LISTENS ON are let go: unlinked from the registry,
// their records freed, and the list they held released, so a list the page
// drops is collected and swept (media_sweep) as one never listened to is.
// They are let go here, in one walk of the registry for all of them, and
// not at the last removal, because the registry is a singly linked list a
// removal would walk alone (a page that adds and removes a listener every
// render would pay that walk every time); and only outside a dispatch,
// which walks the records it would free.
static void media_release(os64_dom_t *dom)
{
    if (dom->dispatching != 0)
        return;
    bool any = false;
    for (DMedia *m = dom->media; m != NULL && !any; m = m->next)
        any = m->entry != NULL && !listened(m->entry);
    if (!any)
        return;
    DValue *gone = NULL;
    for (DValue **link = &dom->values; *link != NULL;) {
        DValue *e = *link;
        DMedia *m = JS_IsObject(e->value) && JS_GetClassID(e->value) == dom->media_class
                        ? JS_GetOpaque(e->value, dom->media_class) : NULL;
        // One waiting on its binding's `sweeps` (a removal deferred under
        // another member's dispatch) waits for a later release.
        if (m != NULL && m->entry == e && !listened(e) && !e->sweep_owed) {
            *link = e->next;
            dom->retained--;
            m->entry = NULL;
            e->next = gone;
            gone = e;
        } else {
            link = &e->next;
        }
    }
    // The values go after the walk: freeing a list runs its finalizer.
    while (gone != NULL) {
        DValue *e = gone;
        gone = e->next;
        d_event_free(dom, e);
        d_more_free(dom, e);
        JS_FreeValueRT(dom->engine, e->value);
        d_free(dom, e);
    }
}

static void media_sweep(os64_dom_t *dom)
{
    media_release(dom);
    DMedia **link = &dom->media;
    dom->media_last = NULL;
    while (*link != NULL) {
        DMedia *m = *link;
        if (m->collected && m->entry == NULL) {
            *link = m->next;
            media_free(dom, m);
        } else {
            dom->media_last = m;
            link = &m->next;
        }
    }
}

// A MediaQueryList's event target entry (d_event_target's resolver): made
// when something is added to the list, its handler is set or an event is
// dispatched at it (`make`), and NULL otherwise while it has none, so
// reading onchange or removing a listener holds nothing. The entry holds
// the list; media_sweep lets it go once nothing listens on it.
static int media_entry(os64_dom_t *dom, JSContext *ctx, JSValueConst self, bool make, DValue **entry)
{
    if (dom->media_class == 0 || !JS_IsObject(self) || JS_GetClassID(self) != dom->media_class) return 0;
    DMedia *m = JS_GetOpaque(self, dom->media_class);
    if (m == NULL) {
        JS_ThrowTypeError(ctx, "This MediaQueryList belongs to no page");
        return -1;
    }
    /* The entry is the list's binding's, whichever window's EventTarget
     * member asked. */
    if (d_receiver_admit(dom, ctx, m->dom, "Expected a MediaQueryList") == NULL) return -1;
    if (m->entry == NULL && make && (m->entry = d_retain(m->dom, ctx, JS_DupValue(ctx, self))) == NULL) return -1;
    *entry = m->entry;
    return 1;
}

static DMedia *media_of(os64_dom_t *dom, JSContext *ctx, JSValueConst self)
{
    DMedia *m = dom->media_class != 0 ? JS_GetOpaque(self, dom->media_class) : NULL;
    if (m == NULL) JS_ThrowTypeError(ctx, "Expected a MediaQueryList");
    return m;
}

enum { M_MEDIA, M_MATCHES, M_ADD_LISTENER, M_REMOVE_LISTENER, M_MATCH_MEDIA };

static JSValue media_member(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv,
                            int magic, JSValue *data)
{
    os64_dom_t *dom = d_member_callback(ctx, self, &magic, data, OS64_JS_ABI_ID);
    if (dom == NULL) return JS_EXCEPTION;
    if (magic == M_MATCH_MEDIA) {
        if (argc < 1) return JS_ThrowTypeError(ctx, "matchMedia needs a query");
        DString query = {0};
        if (!d_string(dom, ctx, argv[0], &query)) return JS_EXCEPTION;
        d_owner_t owner = d_owner_live(dom, ctx);
        if (owner.is != D_OWNER_LIVE) {
            d_string_free(dom, &query);
            return d_owner_refusal(ctx, owner, D_INERT_WINDOW_MATCHMEDIA);
        }
        media_sweep(dom);
        // Serialised once, into the binding's own storage (media_grow);
        // NULL is a list libgarb could not read whole.
        size_t length = 0;
        char *media = garb_media_text_serialized(query.data, &length, media_grow, dom);
        bool unread = media == NULL;
        if (unread) {
            length = os64_strlen("not all");
            media = d_alloc(dom, length + 1);
            if (media != NULL) os64_strcopy(media, length + 1, "not all");
        }
        DMedia *m = media != NULL ? d_alloc(dom, sizeof(*m)) : NULL;
        /* Made in the receiver window's realm (d_receiver_realm), the
         * window d_member_callback answered. */
        JSValue object = m != NULL ? JS_NewObjectClass(d_receiver_realm(dom, ctx), dom->media_class) : JS_UNDEFINED;
        if (m == NULL || JS_IsException(object)) {
            d_free(dom, media);
            d_free(dom, m);
            d_string_free(dom, &query);
            return JS_IsException(object) ? object
                                          : d_error(ctx, "QuotaExceededError", "No room for a MediaQueryList");
        }
        m->unread = unread;
        m->dom = dom;
        m->query = query.data;         // the DString's storage is the binding's, and moves here
        m->media = media;
        os64_dom_view_t v = d_view_now(dom);
        m->matches = media_matches(dom, m, &v);
        if ((owner = d_owner_live(dom, ctx)).is != D_OWNER_LIVE) {
            JS_FreeValue(ctx, object);
            media_free(dom, m);
            return d_owner_refusal(ctx, owner, D_INERT_WINDOW_MATCHMEDIA);
        }
        if (dom->media_last != NULL) dom->media_last->next = m;
        else dom->media = m;
        dom->media_last = m;
        JS_SetOpaque(object, m);
        return object;
    }
    DMedia *m = media_of(dom, ctx, self);
    if (m == NULL || (dom = d_receiver_admit(dom, ctx, m->dom, "Expected a MediaQueryList")) == NULL)
        return JS_EXCEPTION;
    switch (magic) {
    case M_MEDIA: return JS_NewString(ctx, m->media);
    case M_MATCHES: {
        d_owner_t owner = d_owner_live(dom, ctx);
        if (owner.is == D_OWNER_LIVE) {
            os64_dom_view_t v = d_view_now(dom);
            if ((owner = d_owner_live(dom, ctx)).is == D_OWNER_LIVE) {
                bool matches = media_matches(dom, m, &v);
                if ((owner = d_owner_live(dom, ctx)).is == D_OWNER_LIVE) return JS_NewBool(ctx, matches);
            }
        }
        return d_owner_refusal(ctx, owner, D_INERT_MEDIAQUERYLIST_MATCHES);
    }
    case M_ADD_LISTENER: case M_REMOVE_LISTENER:
        return d_listener_change(dom, ctx, self, argc > 0 ? argv[0] : JS_UNDEFINED, magic == M_ADD_LISTENER);
    default: return JS_ThrowTypeError(ctx, "Unknown MediaQueryList member");
    }
}

// Defines a read-only own data property, as the binding gives an event's
// fields (event.c's event_fields).
static int define_field(JSContext *ctx, JSValueConst object, const char *name, JSValue value)
{
    if (JS_IsException(value)) return -1;
    return JS_DefinePropertyValueStr(ctx, object, name, value, JS_PROP_ENUMERABLE | JS_PROP_CONFIGURABLE);
}

// `new MediaQueryListEvent(type, {media, matches, bubbles, cancelable})`.
static JSValue media_event_construct(JSContext *ctx, JSValueConst new_target, int argc, JSValueConst *argv)
{
    os64_dom_t *dom = d_binding(ctx);
    if (dom == NULL) return JS_EXCEPTION;
    JSValue prototype = JS_GetPropertyStr(ctx, new_target, "prototype");
    if (JS_IsException(prototype)) return prototype;
    JSValue event = d_event_construct(dom, ctx, argc, argv,
                                      JS_IsObject(prototype) ? prototype : dom->media_event_prototype->value);
    JS_FreeValue(ctx, prototype);
    if (JS_IsException(event)) return event;
    JSValue matches = JS_FALSE, media = JS_UNDEFINED;
    if (argc > 1 && JS_IsObject(argv[1])) {
        JSValue value = d_dictionary_get(ctx, argv[1], "matches");
        int flag = JS_IsException(value) ? -1 : JS_ToBool(ctx, value);
        JS_FreeValue(ctx, value);
        if (flag < 0) goto fail;
        matches = JS_NewBool(ctx, flag != 0);
        value = d_dictionary_get(ctx, argv[1], "media");
        if (JS_IsException(value)) goto fail;
        if (!JS_IsUndefined(value)) {
            media = JS_ToString(ctx, value);
            JS_FreeValue(ctx, value);
            if (JS_IsException(media)) goto fail;
        }
    }
    if (JS_IsUndefined(media)) media = JS_NewString(ctx, "");
    if (define_field(ctx, event, "media", media) < 0 || define_field(ctx, event, "matches", matches) < 0) {
        JS_FreeValue(ctx, event);
        return JS_EXCEPTION;
    }
    return event;
fail:
    JS_FreeValue(ctx, event);
    return JS_EXCEPTION;
}

int d_media_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global)
{
    dom->media_class = os64_js_class_id(&media_slot);
    const JSClassDef definition = {.class_name = "MediaQueryList", .finalizer = media_finalizer};
    if (!JS_IsRegisteredClass(dom->engine, dom->media_class) && JS_NewClass(dom->engine, dom->media_class, &definition) < 0) return -1;
    JSValue prototype = JS_NewObject(ctx);
    dom->media_prototype = d_retain(dom, ctx, prototype);
    if (dom->media_prototype == NULL) return -1;
    JS_SetClassProto(ctx, dom->media_class, JS_DupValue(ctx, prototype));
    if (d_accessor(dom, ctx, prototype, "media", media_member, M_MEDIA, false) < 0 ||
        d_accessor(dom, ctx, prototype, "matches", media_member, M_MATCHES, false) < 0 ||
        d_method(dom, ctx, prototype, "addListener", media_member, 1, M_ADD_LISTENER) < 0 ||
        d_method(dom, ctx, prototype, "removeListener", media_member, 1, M_REMOVE_LISTENER) < 0 ||
        d_event_handler(dom, ctx, prototype, D_EVENT_CHANGE) < 0 ||
        d_event_target(dom, ctx, prototype, dom->media_class, media_entry) < 0 ||
        expose(ctx, global, "MediaQueryList", 0, NULL, prototype, JS_UNDEFINED) < 0)
        return -1;
    JSValue event_prototype = JS_GetClassProto(ctx, dom->event_class);
    JSValue own = JS_NewObjectProto(ctx, event_prototype);
    JS_FreeValue(ctx, event_prototype);
    dom->media_event_prototype = d_retain(dom, ctx, own);
    if (dom->media_event_prototype == NULL) return -1;
    JSValue event = JS_GetPropertyStr(ctx, global, "Event");
    if (JS_IsException(event)) return -1;
    int made = expose(ctx, global, "MediaQueryListEvent", 1, media_event_construct, own, event);
    JS_FreeValue(ctx, event);
    if (made < 0) return -1;
    return d_method(dom, ctx, global, "matchMedia", media_member, 1, M_MATCH_MEDIA);
}

// ── The view's events ───────────────────────────────────────────────────

static JSValue plain_event(os64_dom_t *dom, JSContext *ctx, void *arg)
{
    const char *type = arg;
    return d_event_new(dom, ctx, type, os64_strcmp(type, "scroll") == 0, false, true);
}

static JSValue change_event(os64_dom_t *dom, JSContext *ctx, void *arg)
{
    const DMedia *m = arg;
    JSValue event = d_event_new_proto(dom, ctx, dom->media_event_prototype->value, "change", false, false, true);
    if (JS_IsException(event)) return event;
    if (define_field(ctx, event, "media", JS_NewString(ctx, m->media)) < 0 ||
        define_field(ctx, event, "matches", JS_NewBool(ctx, m->matches)) < 0) {
        JS_FreeValue(ctx, event);
        return JS_EXCEPTION;
    }
    return event;
}

// Whether a list's target record has a `change` listener or handler.
static bool hears_change(const DValue *entry)
{
    for (const DListener *l = entry != NULL ? entry->listeners : NULL; l != NULL; l = l->next)
        if (!l->removed && os64_strcmp(l->type, "change") == 0 &&
            (l->handler == D_LISTENER || l->handler == D_SLOT_FUNCTION || l->handler == D_SLOT_UNCOMPILED))
            return true;
    return false;
}

/* The questions os64_dom_view_step asks, telling nothing: a condition
 * added to one belongs in the other. */
bool os64_dom_view_owed(os64_dom_t *dom)
{
    if (dom == NULL || !d_delivery_active(dom) || !dom->options.modern || dom->view.read == NULL)
        return false;
    if (dom->reveals_owed != 0 || d_fullscreen_owed(dom))
        return true;
    bool resizes = os64_dom_listens(dom, "resize"), scrolls = os64_dom_listens(dom, "scroll");
    if (!resizes && !scrolls && dom->media == NULL)
        return false;
    os64_dom_view_t now = d_view_now(dom);
    if (!d_delivery_active(dom))
        return false;
    const os64_dom_view_t *seen = &dom->view_seen, *judged = &dom->media_judged;
    if (resizes && ((seen->width >= 0 && now.width != seen->width) ||
                    (seen->height >= 0 && now.height != seen->height)))
        return true;
    if (scrolls && (now.scroll_x != seen->scroll_x || now.scroll_y != seen->scroll_y))
        return true;
    if (dom->media != NULL && (now.width != judged->width || now.height != judged->height ||
                               now.dark != judged->dark || now.reduced_motion != judged->reduced_motion))
        return true;
    for (const DMedia *m = dom->media; m != NULL; m = m->next)
        if (m->owed)
            return true;
    return false;
}

bool os64_dom_view_step(os64_dom_t *dom, os64_js_outcome_t *outcome)
{
    if (outcome != NULL) os64_memset(outcome, 0, sizeof(*outcome));
    if (!d_delivery_active(dom) || outcome == NULL || !dom->options.modern || dom->view.read == NULL)
        return false;
    os64_dom_view_t now = d_view_now(dom), *seen = &dom->view_seen;
    if (!d_delivery_active(dom)) return false;
    // From the first step on, what it compares with is its own last run,
    // never a read (told_by_reads).
    dom->view_stepped = true;
    // The resize steps, then the scroll steps (HTML § Update the rendering).
    // An axis never told (os64_dom_set_view) is taken with no event.
    if (now.width != seen->width || now.height != seen->height) {
        bool told = (seen->width >= 0 && now.width != seen->width) || (seen->height >= 0 && now.height != seen->height);
        seen->width = now.width;
        seen->height = now.height;
        if (told && os64_dom_listens(dom, "resize")) {
            d_host_dispatch(dom, NULL, NULL, "resize", plain_event, (void *)"resize", NULL, outcome);
            return true;
        }
    }
    if (now.scroll_x != seen->scroll_x || now.scroll_y != seen->scroll_y) {
        seen->scroll_x = now.scroll_x;
        seen->scroll_y = now.scroll_y;
        if (os64_dom_listens(dom, "scroll")) {
            d_host_dispatch(dom, dom->document->document, NULL, "scroll", plain_event, (void *)"scroll",
                            NULL, outcome);
            return true;
        }
    }
    // The scrollIntoView promises, after the scroll they waited on has been
    // told.
    if (reveals_step(dom, outcome))
        return true;
    // The fullscreen steps: one queued fullscreenchange or fullscreenerror
    // (or a promise settled alone) a call (fullscreen.c).
    if (d_fullscreen_step(dom, outcome))
        return true;
    // Every list is judged again when what a query reads moved since the
    // lists were last judged; each one whose answer moved is owed an event,
    // and they are dispatched one a call, in the order the page made them.
    // The lists nothing holds go first, so a list the page dropped is not
    // judged again.
    media_sweep(dom);
    os64_dom_view_t *judged = &dom->media_judged;
    if (now.width != judged->width || now.height != judged->height || now.dark != judged->dark ||
        now.reduced_motion != judged->reduced_motion) {
        *judged = now;
        for (DMedia *m = dom->media; m != NULL; m = m->next) {
            if (m->collected && m->entry == NULL) continue;
            bool matches = media_matches(dom, m, &now);
            if (!d_delivery_active(dom)) return false;
            if (matches != m->matches) {
                m->matches = matches;
                m->owed = !m->owed;     // a change and its undoing owe nothing
            }
        }
    }
    for (DMedia *m = dom->media; m != NULL; m = m->next) {
        if (!m->owed) continue;
        m->owed = false;
        if (hears_change(m->entry)) {
            d_host_dispatch(dom, NULL, m->entry, "change", change_event, m, NULL, outcome);
            return true;
        }
    }
    return false;
}

void d_view_free(os64_dom_t *dom)
{
    while (dom->media != NULL) {
        DMedia *m = dom->media;
        dom->media = m->next;
        media_free(dom, m);
    }
    dom->media_last = NULL;
    d_snapshot_forget(dom);
}

/* The computed-style snapshot, of the window's document's layout. */
void d_snapshot_forget(os64_dom_t *dom)
{
    if (dom->snapshot != NULL) d_free(dom, dom->snapshot->text);
    d_free(dom, dom->snapshot);
    dom->snapshot = NULL;
}
