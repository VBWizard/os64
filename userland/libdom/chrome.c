#include "internal.h"

/* THE CHROME AGENT'S OWN MEMBERS (CHROME_LIKE.md § 4): what Chrome shows a
 * script and other browsers do not. They are there while the agent the
 * host sets is Chrome's (way_chrome_major) and the Modern Web's window
 * objects row has made Navigator an interface, and absent otherwise, as
 * they are from the browsers that have none of them. The host sets its
 * agent after the binding is made (os64_dom_set_user_agent), so they are
 * put in place then, and taken away when an agent that is not Chrome's is
 * set. */

enum { CH_DEVICE_MEMORY, CH_DO_NOT_TRACK, CH_NAVIGATOR };
static const char *const kNavigator[CH_NAVIGATOR] = {"deviceMemory", "doNotTrack"};

/* Device Memory's approximation as Chrome makes it: the machine's memory in
 * whole MiB to the nearer power of two, the lower when it is halfway, in
 * GiB, held between the bounds Chrome keeps on a desktop, 2 and 32. A
 * machine whose memory is not known is told the least. */
static int32_t device_memory(uint64_t bytes)
{
    uint64_t mib = bytes >> 20;
    if (mib == 0) return 2;
    uint64_t lower = 1;
    while (lower <= mib / 2) lower <<= 1;
    uint64_t upper = lower << 1;
    uint64_t nearer = mib - lower <= upper - mib ? lower : upper;
    if (nearer < 2 * 1024) return 2;
    if (nearer > 32 * 1024) return 32;
    return (int32_t)(nearer / 1024);
}

static JSValue chrome_member(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv, int magic,
                             JSValue *data)
{
    (void)argc;
    (void)argv;
    os64_dom_t *dom = d_member_callback(ctx, self, &magic, data, OS64_JS_ABI_ID);
    if (dom == NULL) return JS_EXCEPTION;
    if (!JS_IsObject(self) || JS_VALUE_GET_PTR(self) != JS_VALUE_GET_PTR(dom->navigator->value))
        return JS_ThrowTypeError(ctx, "Navigator member requires navigator");
    switch (magic) {
    case CH_DEVICE_MEMORY: return JS_NewInt32(ctx, device_memory(dom->options.memory));
    /* Do Not Track: null while the person has not asked sites not to
     * track them, which nothing here can ask. */
    default: return JS_NULL;
    }
}

static void take_away(JSContext *ctx, JSValueConst prototype)
{
    for (int i = 0; i < CH_NAVIGATOR; i++) {
        JSAtom atom = JS_NewAtom(ctx, kNavigator[i]);
        if (atom == JS_ATOM_NULL) continue;
        JS_DeleteProperty(ctx, prototype, atom, 0);
        JS_FreeAtom(ctx, atom);
    }
}

static int put_in_place(os64_dom_t *dom, JSContext *ctx, JSValueConst prototype)
{
    for (int i = 0; i < CH_NAVIGATOR; i++)
        if (d_accessor(dom, ctx, prototype, kNavigator[i], chrome_member, i, false) < 0) return -1;
    return d_idl_members(ctx, prototype);
}

void d_chrome_agent(os64_dom_t *dom)
{
    unsigned major = 0;
    if (dom->user_agent != NULL && d_provider_enter(dom)) {
        major = way_chrome_major(dom->user_agent(dom->user_agent_opaque));
        d_provider_leave(dom);
    }
    bool was = dom->chrome_major != 0;
    dom->chrome_major = major;
    if ((major != 0) == was || dom->plugins == NULL) return;
    os64_js_outcome_t outcome;
    JSContext *ctx = os64_js_realm_context(dom->realm, OS64_JS_ABI_ID, &outcome);
    if (ctx == NULL) return;
    JSValue prototype = JS_GetPrototype(ctx, dom->navigator->value);
    if (JS_IsException(prototype)) {
        JS_FreeValue(ctx, JS_GetException(ctx));
        return;
    }
    /* A binding that cannot make them (its memory spent) has none of
     * them, rather than some. */
    if (major == 0 || put_in_place(dom, ctx, prototype) < 0) {
        JS_FreeValue(ctx, JS_GetException(ctx));
        take_away(ctx, prototype);
    }
    JS_FreeValue(ctx, prototype);
}
