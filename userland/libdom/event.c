#include "internal.h"
#include "os64/fmt.h"
#include <math.h>

/* Events: the DOM Standard's EventTarget and Event, HTML's event handlers
 * (the on<type> properties and content attributes), and the dispatch a host
 * starts for a person's input; and the Event interfaces whose state is
 * Event's own record with a field or two more (ProgressEvent, CustomEvent)
 * and createEvent's table. LIBDOM.md § Events is the design record. */

static JSClassID event_slot;

static const char *const kinds[D_EVENT_COUNT] = {
    "click", "mousedown", "mouseup", "mouseover", "mouseout", "mousemove",
    "keydown", "keypress", "keyup", "input", "change", "submit", "reset",
    "focus", "blur", "load", "scroll", "resize", "popstate", "hashchange", "online", "offline",
    "languagechange", "error", "unhandledrejection", "rejectionhandled", "readystatechange",
    "visibilitychange", "prerenderingchange", "DOMContentLoaded", "message", "messageerror", "invalid",
    "pointerdown", "pointerup", "pointermove", "pointerover", "pointerout", "pointerenter", "pointerleave",
    "pointercancel", "gotpointercapture", "lostpointercapture", "mouseenter", "mouseleave", "auxclick", "slotchange",
    "animationstart", "animationend", "animationiteration", "animationcancel",
    "loadstart", "progress", "suspend", "abort", "emptied", "stalled", "loadedmetadata", "loadeddata", "canplay",
    "canplaythrough", "playing", "waiting", "seeking", "seeked", "ended", "durationchange", "timeupdate", "play",
    "pause", "ratechange", "volumechange", "fullscreenchange", "fullscreenerror",
    "transitionrun", "transitionstart", "transitionend", "transitioncancel",
    "webkitAnimationStart", "webkitAnimationEnd", "webkitAnimationIteration", "webkitTransitionEnd",
    "focusin", "focusout", "storage", "pointerrawupdate",
    "pageshow", "pagehide", "unload"
};
/* A page's handler attributes are a bit per kind in an
 * os64_dom_handler_mask_t (os64_dom_handler_attributes, attribute_mask). */
_Static_assert(D_EVENT_COUNT <= 128, "the handler-attribute mask holds a bit per event kind");
#define HANDLER_BIT(kind) ((os64_dom_handler_mask_t)1 << (kind))

/* UNCOUNTED HANDLER TYPES (MEMBERS.md § Handler types beyond the mask).
 * A type with a handler property whose listeners the host never asks
 * about, because it never raises the type or asks by its string (where an
 * unknown type answers yes, os64_dom_listens), has a handler kind past
 * D_EVENT_COUNT: no D_EVENT_* number, no listen_counts entry and no mask
 * bit. Its slot, its content attribute and its dispatch are a counted
 * kind's, keyed by its type string as every slot is. Moving a type to the
 * counted range is a row moved and a bit spent; neither range renumbers
 * the other. T_ATTRIBUTE: an on<type> content attribute is a handler for
 * it, on the elements whose attributes are handlers (attribute_holder).
 * T_WINDOW: it is a WindowEventHandlers name and no GlobalEventHandlers
 * one (window_handler): window's and a body's, whose content attribute is
 * a handler on a body-like element alone. Each flag is Chrome 159's
 * answer, captured in the kit's members/reports/hattr-*.txt and
 * wattr-*.txt beside Firefox 161's. */
enum {
    T_BEFOREINPUT = D_EVENT_COUNT, T_BEFOREMATCH, T_BEFORETOGGLE, T_CANCEL, T_CLOSE, T_COMMAND,
    T_CONTENTVISIBILITYAUTOSTATECHANGE, T_CONTEXTLOST, T_CONTEXTMENU, T_CONTEXTRESTORED, T_CUECHANGE,
    T_DBLCLICK, T_DRAG, T_DRAGEND, T_DRAGENTER, T_DRAGLEAVE, T_DRAGOVER, T_DRAGSTART, T_DROP, T_FORMDATA,
    T_SCROLLEND, T_SECURITYPOLICYVIOLATION, T_SELECT, T_SELECTSTART, T_SELECTIONCHANGE, T_TOGGLE, T_WHEEL,
    T_COPY, T_CUT, T_PASTE,
    T_POINTERLOCKCHANGE, T_POINTERLOCKERROR,
    T_AFTERPRINT, T_BEFOREPRINT, T_BEFOREUNLOAD,
    T_GAMEPADCONNECTED, T_GAMEPADDISCONNECTED,
    T_PAGEREVEAL, T_PAGESWAP, T_DEVICEMOTION, T_DEVICEORIENTATION,
    T_ENCRYPTED, T_WAITINGFORKEY, T_ENTERPICTUREINPICTURE, T_LEAVEPICTUREINPICTURE,
    HANDLER_KINDS
};
enum { T_ATTRIBUTE = 1, T_WINDOW = 2 };
#define U(kind) [(kind) - D_EVENT_COUNT]
static const struct { const char *type; uint8_t flags; } kUncounted[HANDLER_KINDS - D_EVENT_COUNT] = {
    /* GlobalEventHandlers' and DocumentAndElementEventHandlers'. Chrome
     * compiles no onbeforematch attribute (Firefox does). */
    U(T_BEFOREINPUT) = {"beforeinput", T_ATTRIBUTE}, U(T_BEFOREMATCH) = {"beforematch", 0},
    U(T_BEFORETOGGLE) = {"beforetoggle", T_ATTRIBUTE}, U(T_CANCEL) = {"cancel", T_ATTRIBUTE},
    U(T_CLOSE) = {"close", T_ATTRIBUTE}, U(T_COMMAND) = {"command", T_ATTRIBUTE},
    U(T_CONTENTVISIBILITYAUTOSTATECHANGE) = {"contentvisibilityautostatechange", T_ATTRIBUTE},
    U(T_CONTEXTLOST) = {"contextlost", T_ATTRIBUTE}, U(T_CONTEXTMENU) = {"contextmenu", T_ATTRIBUTE},
    U(T_CONTEXTRESTORED) = {"contextrestored", T_ATTRIBUTE}, U(T_CUECHANGE) = {"cuechange", T_ATTRIBUTE},
    U(T_DBLCLICK) = {"dblclick", T_ATTRIBUTE}, U(T_DRAG) = {"drag", T_ATTRIBUTE},
    U(T_DRAGEND) = {"dragend", T_ATTRIBUTE}, U(T_DRAGENTER) = {"dragenter", T_ATTRIBUTE},
    U(T_DRAGLEAVE) = {"dragleave", T_ATTRIBUTE}, U(T_DRAGOVER) = {"dragover", T_ATTRIBUTE},
    U(T_DRAGSTART) = {"dragstart", T_ATTRIBUTE}, U(T_DROP) = {"drop", T_ATTRIBUTE},
    U(T_FORMDATA) = {"formdata", T_ATTRIBUTE}, U(T_SCROLLEND) = {"scrollend", T_ATTRIBUTE},
    U(T_SECURITYPOLICYVIOLATION) = {"securitypolicyviolation", T_ATTRIBUTE},
    U(T_SELECT) = {"select", T_ATTRIBUTE}, U(T_SELECTSTART) = {"selectstart", T_ATTRIBUTE},
    U(T_SELECTIONCHANGE) = {"selectionchange", T_ATTRIBUTE}, U(T_TOGGLE) = {"toggle", T_ATTRIBUTE},
    U(T_WHEEL) = {"wheel", T_ATTRIBUTE}, U(T_COPY) = {"copy", T_ATTRIBUTE}, U(T_CUT) = {"cut", T_ATTRIBUTE},
    U(T_PASTE) = {"paste", T_ATTRIBUTE},
    /* Pointer Lock's, Document's own: no content attribute. */
    U(T_POINTERLOCKCHANGE) = {"pointerlockchange", 0}, U(T_POINTERLOCKERROR) = {"pointerlockerror", 0},
    /* WindowEventHandlers', window's and a body's. Neither browser
     * compiles the gamepad pair's attributes. */
    U(T_AFTERPRINT) = {"afterprint", T_ATTRIBUTE | T_WINDOW},
    U(T_BEFOREPRINT) = {"beforeprint", T_ATTRIBUTE | T_WINDOW},
    U(T_BEFOREUNLOAD) = {"beforeunload", T_ATTRIBUTE | T_WINDOW},
    U(T_GAMEPADCONNECTED) = {"gamepadconnected", T_WINDOW},
    U(T_GAMEPADDISCONNECTED) = {"gamepaddisconnected", T_WINDOW},
    /* Window's alone, in Chrome: no body property and no attribute. */
    U(T_PAGEREVEAL) = {"pagereveal", 0}, U(T_PAGESWAP) = {"pageswap", 0},
    U(T_DEVICEMOTION) = {"devicemotion", 0}, U(T_DEVICEORIENTATION) = {"deviceorientation", 0},
    /* A media element's (Encrypted Media) and a video's (Picture-in-
     * Picture). Chrome compiles none of their attributes (Firefox compiles
     * the first two). */
    U(T_ENCRYPTED) = {"encrypted", 0}, U(T_WAITINGFORKEY) = {"waitingforkey", 0},
    U(T_ENTERPICTUREINPICTURE) = {"enterpictureinpicture", 0},
    U(T_LEAVEPICTUREINPICTURE) = {"leavepictureinpicture", 0},
};
#undef U

/* A handler kind's type: a counted kind's or an uncounted one's. */
static const char *kind_type(int kind)
{
    return kind < D_EVENT_COUNT ? kinds[kind] : kUncounted[kind - D_EVENT_COUNT].type;
}

enum { PHASE_NONE, PHASE_CAPTURING, PHASE_AT_TARGET, PHASE_BUBBLING };

/* Where a UI event keeps its values in the record's detail[]. */
enum { U_VIEW, U_RELATED, U_TEXT, U_TEXT2, U_CAPS };

/* The most values an Event interface keeps in its record (a MessageEvent's
 * five, a StorageEvent's five). */
#define D_EVENT_DETAILS 5

/* An Event's state lives in engine memory and its references are traced by
 * the collector, because a script may keep an event long after its dispatch:
 * nothing native outlives a dispatch, so its finalizer frees only engine
 * storage. */
typedef struct {
    JSValue target, current;
    char *type;
    double time;               /* timeStamp: d_performance_at of its instant, set once at creation */
    uint8_t phase;
    bool bubbles, cancelable, canceled, stop, stop_now, dispatching, initialized, trusted;
    /* The path a dispatch walks, as composedPath reads it (DOM § 2.9): its
     * nodes innermost first, each held, and whether the window ends it.
     * Set and let go by the dispatch, binding memory. No nodes for a target
     * that is no node, whose path is the target alone, nor for the window's
     * own events, whose path is the window (its load's target the
     * document). */
    const os64_html_node_t **path_nodes;
    uint32_t path_count;
    bool path_window;
    /* Shadow trees (SHADOW_DOM.md § 8): whether the path may leave a
     * shadow root for its host (EventInit's composed; for a trusted event,
     * as its standard says, host_event), and, while dispatching, which
     * step of the path is being invoked and, for each of path_nodes, DOM's
     * slot-in-closed-tree (NULL with no nodes), which composedPath reads.
     * The flags are in the path's block, as the nodes are. */
    bool composed;
    uint32_t path_at;
    const bool *path_closed_slots;
    /* A ProgressEvent's (XHR § 4): its three attributes. */
    bool progress, length_computable;
    double loaded, total;
    /* A PageTransitionEvent's (HTML § 7.4.6.2): its one attribute. */
    bool page_transition, persisted;
    /* An AnimationEvent's or a TransitionEvent's (D_CSS_EVENT_*, internal.h):
     * which it is, and its elapsedTime; its animationName or propertyName
     * and its pseudoElement are detail[0] and [1], strings. */
    uint8_t css_event;
    double elapsed;
    /* detail[] holds one interface's values, as each says: an ErrorEvent's,
     * a PromiseRejectionEvent's, a MessageEvent's, a CSS event's (above),
     * or a UI event's (below).
     * An ErrorEvent's (HTML § 8.1.4.6): its error, message and filename as
     * detail[0], [1] and [2] (the two strings, strings), and its lineno and
     * colno; a PromiseRejectionEvent's: its promise and reason as detail[0]
     * and [1]; a MessageEvent's (HTML § 9.3.2): its data, origin,
     * lastEventId, source and ports as detail[0] to [4] (origin and
     * lastEventId strings, ports a frozen array); a StorageEvent's (HTML
     * § 12.2.4): its key, oldValue, newValue, url and storageArea as
     * detail[0] to [4] (the first three a string or null, url a string,
     * storageArea a Storage or null); a WebGLContextEvent's: its
     * statusMessage as detail[0], a string; a GPUUncapturedErrorEvent's: its
     * error as detail[0], a GPUError; a SecurityPolicyViolationEvent's:
     * an object with no prototype holding its D_SPVE_* fields at those
     * indices, as detail[0]. Traced with the event. */
    bool error_event, rejection_event, message_event, storage_event, webgl_context_event, gpu_error_event, spve_event;
    uint32_t lineno, colno;
    JSValue detail[D_EVENT_DETAILS];
    /* A CustomEvent's (DOM § 2.4): its detail, null until set. Traced with
     * the event. */
    bool custom;
    JSValue custom_detail;
    /* A UI event's (UI Events; HTML § 4.10.21.3's SubmitEvent): which
     * interface it is (D_UI_*), and its attributes. Its view, its
     * relatedTarget (a SubmitEvent's submitter, an InputEvent's
     * dataTransfer, null or a DataTransfer) and two strings (a
     * KeyboardEvent's key and code, an InputEvent's data, null or a string,
     * and inputType, a CompositionEvent's data) are detail[0] to [3]
     * (U_VIEW on), and its sourceCapabilities, null or an
     * InputDeviceCapabilities, detail[4] (U_CAPS), all traced with the
     * event; the rest are here. `which` is
     * none of them: ui_member answers it from the button or the keyCode.
     * `modifiers` is a bit each in EventModifierInit's member order
     * (kModifiers). A PointerEvent uses U_TEXT for pointerType.
     * `positionless` marks a click no pointer placed (element.click()'s, a
     * key's from the host), whose offsetX and offsetY read 0
     * (d_mouse_member); it is the event's own and never copied to another. */
    uint8_t ui;
    int32_t ui_detail;
    uint32_t location, char_code, key_code;
    uint16_t modifiers, buttons;
    int16_t button;
    bool repeat, composing, native_activation, positionless;
    double screen_x, screen_y, client_x, client_y, page_x, page_y;
    /* A MouseEvent's movementX and movementY (Pointer Lock § 7.1): its
     * dictionary's, or for a move made from a host sample the sample's
     * screen distance from the last one (DPointer). offsetX, offsetY,
     * layerX and layerY are none of the event's: each is asked of the
     * geometry provider at its read (d_mouse_member). */
    double movement_x, movement_y;
    int32_t pointer_id, tilt_x, tilt_y;
    int32_t twist;
    uint8_t orientation_given;
    double altitude, azimuth;
    bool is_primary;
    double width, height, pressure, tangential_pressure;
    /* A WheelEvent's (UI Events § 3.6): its deltas and their unit
     * (DOM_DELTA_*). */
    double delta_x, delta_y, delta_z;
    uint32_t delta_mode;
    /* A PointerEvent's coalesced and predicted lists (Pointer Events
     * § 4.1.3, 4.1.4): an array of PointerEvents, its dictionary's or, for a
     * move the host made, the samples getCoalescedEvents made, one per
     * target it was asked under (an empty array on a sample itself);
     * undefined for none. Each call answers a new array, and no page holds
     * these. Traced with the event. `coalesce_owed`: the host made this
     * event a move, so getCoalescedEvents answers the sample for the
     * event's target (pointer_coalesced, ui_host_event). */
    JSValue coalesced, predicted;
    bool coalesce_owed;
} DEvent;

int d_event_kind(const char *type)
{
    for (int i = 0; i < D_EVENT_COUNT; i++)
        if (os64_strcmp(kinds[i], type) == 0) return i;
    return -1;
}

/* A type's handler kind: its counted kind, else its uncounted one, else
 * -1. */
static int type_kind(const char *type)
{
    int kind = d_event_kind(type);
    for (int i = D_EVENT_COUNT; kind < 0 && i < HANDLER_KINDS; i++)
        if (os64_strcmp(kUncounted[i - D_EVENT_COUNT].type, type) == 0) kind = i;
    return kind;
}

/* THE LEGACY TYPES (DOM § 2.10, inner invoke). Four standard types have a
 * webkit-prefixed twin, older pages' spelling of them. When a trusted
 * event of one is invoked at an object whose listeners hold nothing of
 * its type, the same event is invoked there again under the twin's name,
 * and its own name is put back after; nothing else has a twin (DOM names
 * no webkitAnimationCancel, and other browsers send none). The kind of
 * the twin, or -1. */
static int legacy_kind(int kind)
{
    switch (kind) {
    case D_EVENT_ANIMATIONSTART: return D_EVENT_WEBKIT_ANIMATIONSTART;
    case D_EVENT_ANIMATIONEND: return D_EVENT_WEBKIT_ANIMATIONEND;
    case D_EVENT_ANIMATIONITERATION: return D_EVENT_WEBKIT_ANIMATIONITERATION;
    case D_EVENT_TRANSITIONEND: return D_EVENT_WEBKIT_TRANSITIONEND;
    default: return -1;
    }
}

/* A kind's handler name: "on" and its type in ASCII lowercase, which is how
 * HTML names every handler, so onwebkitanimationend hears
 * webkitAnimationEnd. The property, the content attribute (an SVG
 * element's too, whose attribute names are not folded) and a compiled
 * attribute handler's function all take their name from here, which has
 * room for "on" and any type in the two tables; a longer one would be cut,
 * and the walk against Chrome's names would show the cut name. */
#define D_HANDLER_NAME 48
static void handler_name(int kind, char name[D_HANDLER_NAME])
{
    name[0] = 'o';
    name[1] = 'n';
    size_t at = 2;
    for (const char *c = kind_type(kind); *c != '\0' && at < D_HANDLER_NAME - 1; c++)
        name[at++] = *c >= 'A' && *c <= 'Z' ? (char)(*c + ('a' - 'A')) : *c;
    name[at] = '\0';
}

static bool has_handler_name(int kind)
{
    return kind >= 0 && kind != D_EVENT_DOM_CONTENT_LOADED;
}

/* Whether an element's on<type> content attribute is a handler for the
 * type: not for the document's own types (internal.h), which HTML gives an
 * IDL property on Document and no content attribute, nor for an uncounted
 * type without T_ATTRIBUTE. */
static bool content_attribute(int kind)
{
    if (kind >= D_EVENT_COUNT) return (kUncounted[kind - D_EVENT_COUNT].flags & T_ATTRIBUTE) != 0;
    return has_handler_name(kind) && kind != D_EVENT_READYSTATECHANGE && kind != D_EVENT_VISIBILITYCHANGE &&
        kind != D_EVENT_PRERENDERINGCHANGE;
}

/* Whether on<type> is a handler on this page: the arc's types (SCROLL on,
 * the uncounted ones among them) only with the Modern Web switch on, so a
 * content attribute for one is an ordinary attribute with it off, as it
 * was before the arc; slotchange only with shadow trees' too; and
 * pointerrawupdate, [SecureContext] in Pointer Events, only on a secure
 * page, where the pointer sends it (pointer.c). */
static bool handler_on(const os64_dom_t *dom, int kind)
{
    return has_handler_name(kind) && (kind < D_EVENT_SCROLL || dom->options.modern) &&
        (kind != D_EVENT_SLOTCHANGE || dom->options.shadow_trees) &&
        (kind != D_EVENT_POINTERRAWUPDATE || d_secure_context(dom));
}

/* Whether an on<type> content attribute compiles into a handler on this
 * page: a document that may not hear unload makes none of its attribute,
 * while a script's property for it still holds a function (Chrome 159). */
static bool attribute_on(const os64_dom_t *dom, int kind)
{
    return handler_on(dom, kind) && content_attribute(kind) &&
        (kind != D_EVENT_UNLOAD || dom->options.unload_refused == NULL);
}

/* The page's coming and going (HTML § 7.4.6): fired at window, whose
 * listeners see the document as the target. */
static bool page_kind(int kind)
{
    return kind == D_EVENT_PAGESHOW || kind == D_EVENT_PAGEHIDE || kind == D_EVENT_UNLOAD;
}

/* A WindowEventHandlers name that is no GlobalEventHandlers one: window's
 * and a body's, and no other element's. HTMLElement, SVGElement and
 * MathMLElement have no property for it, so an on<type> attribute for it
 * is a handler only on a body-like element (attribute_holder), where it
 * is window's: otherwise the attribute would run where the IDL says no
 * handler is. Chrome 159 and Firefox 161 agree (wattr-*.txt). */
static bool window_handler(int kind)
{
    if (kind >= D_EVENT_COUNT) return (kUncounted[kind - D_EVENT_COUNT].flags & T_WINDOW) != 0;
    return kind == D_EVENT_POPSTATE || kind == D_EVENT_HASHCHANGE || kind == D_EVENT_ONLINE ||
        kind == D_EVENT_OFFLINE || kind == D_EVENT_LANGUAGECHANGE || kind == D_EVENT_UNHANDLEDREJECTION ||
        kind == D_EVENT_REJECTIONHANDLED || kind == D_EVENT_MESSAGE || kind == D_EVENT_MESSAGEERROR ||
        kind == D_EVENT_STORAGE || page_kind(kind);
}

/* HTML's "window-reflecting body element event handler set" and the body's
 * WindowEventHandlers: a body's handler for one of these is window's. The
 * first set is GlobalEventHandlers names the body redeclares (onblur,
 * onerror, onfocus, onload, onresize, onscroll), whose attributes are an
 * element's own handlers anywhere else; the second is window_handler's
 * (handlers only with the switch on, handler_on, for the uncounted
 * ones). */
static bool window_reflecting(int kind)
{
    return kind == D_EVENT_LOAD || kind == D_EVENT_FOCUS || kind == D_EVENT_BLUR || kind == D_EVENT_SCROLL ||
        kind == D_EVENT_RESIZE || kind == D_EVENT_ERROR || window_handler(kind);
}

/* Whether an element's on<type> content attributes can be handlers: an
 * HTML, SVG or MathML element's, whose interfaces include
 * GlobalEventHandlers (which of its attributes are is attribute_holder's
 * answer). An element of any other namespace has neither the properties
 * nor the attributes, as in other browsers. One comparison past the kind,
 * since the handler-attribute mask asks it of every element
 * (os64_dom_handler_attributes). */
_Static_assert(OS64_HTML_NS_HTML < OS64_HTML_NS_MATHML && OS64_HTML_NS_SVG < OS64_HTML_NS_MATHML &&
               OS64_HTML_NS_NONE > OS64_HTML_NS_MATHML && OS64_HTML_NS_OTHER > OS64_HTML_NS_MATHML,
               "the namespaces whose elements have handlers are the first three");
static bool handler_element(const os64_html_node_t *node)
{
    return node->kind == OS64_HTML_ELEMENT && node->ns <= OS64_HTML_NS_MATHML;
}

/* WHERE A HANDLER PROPERTY IS, AND WHOSE IT IS (MEMBERS.md § Slice 3's
 * design state). GlobalEventHandlers' names are on HTMLElement's,
 * SVGElement's and MathMLElement's prototypes, Document's and window,
 * DocumentAndElementEventHandlers' on the same but window,
 * WindowEventHandlers' on window and the prototypes of HTMLBodyElement and
 * HTMLFrameSetElement, and each
 * holder's own beside them: an accessor pair on each holder, installed in
 * the order Chrome 159 lists that holder's names (the runs below). A
 * handler accessor's magic carries its kind in the low eight bits and its
 * holder in the bits above (below D_SET), and handler_property refuses a
 * receiver the holder's interface does not cover before anything else, as
 * WebIDL's brand check does: HTMLElement's onclick throws on an svg
 * element and on document. A holder is H_ANY (a plain target's prototype:
 * any event target of the binding), window, ShadowRoot's prototype, or a
 * node prototype of kHolderKinds, whose receivers are the nodes of that
 * kind or of a kind inheriting it. */
enum { H_ANY, H_WINDOW, H_ROOT, H_NODE };
static const struct { int kind; const char *miss; } kHolderKinds[] = {
    {D_PROTO_ELEMENT, "Expected an Element"}, {D_PROTO_HTML_ELEMENT, "Expected an HTMLElement"},
    {D_PROTO_SVG, "Expected an SVGElement"}, {D_PROTO_MATHML, "Expected a MathMLElement"},
    {D_PROTO_DOCUMENT, "Expected a Document"}, {D_PROTO_BODY, "Expected an HTMLBodyElement"},
    {D_PROTO_FRAMESET, "Expected an HTMLFrameSetElement"},
    {D_PROTO_MEDIA, "Expected an HTMLMediaElement"}, {D_PROTO_VIDEO, "Expected an HTMLVideoElement"},
};
#define HANDLER_KIND_MASK 0xff
#define HANDLER_HOLDER_SHIFT 8
_Static_assert(HANDLER_KINDS <= HANDLER_KIND_MASK + 1, "a handler's kind fits its magic's low bits");
_Static_assert((((H_NODE + sizeof(kHolderKinds) / sizeof(kHolderKinds[0]) - 1) << HANDLER_HOLDER_SHIFT) |
                HANDLER_KIND_MASK) < D_SET, "a handler's holder fits its magic below D_SET");

/* THE RUNS. A holder's handler names are runs of kinds laid end to end, in
 * the order Chrome 159 lists that holder's own on<type> names
 * (tools/members/chrome159_handler_order.txt), each kind installed only
 * while handler_on says it is a handler. Holders that share a run list its
 * names in the same order, and a name Chrome lists in a different place on
 * different holders (onpointerrawupdate) is a run of its own. */
typedef struct { const int *kinds; size_t count; } HandlerRun;
#define RUN(table) {table, sizeof(table) / sizeof(table[0])}

/* GlobalEventHandlers' names but the late one, as HTMLElement.prototype
 * lists them. */
static const int kGlobalHandlers[] = {
    D_EVENT_ABORT, T_BEFOREINPUT, T_BEFOREMATCH, T_BEFORETOGGLE, D_EVENT_BLUR, T_CANCEL, D_EVENT_CANPLAY,
    D_EVENT_CANPLAYTHROUGH, D_EVENT_CHANGE, D_EVENT_CLICK, T_CLOSE, T_COMMAND, T_CONTENTVISIBILITYAUTOSTATECHANGE,
    T_CONTEXTLOST, T_CONTEXTMENU, T_CONTEXTRESTORED, T_CUECHANGE, T_DBLCLICK, T_DRAG, T_DRAGEND, T_DRAGENTER,
    T_DRAGLEAVE, T_DRAGOVER, T_DRAGSTART, T_DROP, D_EVENT_DURATIONCHANGE, D_EVENT_EMPTIED, D_EVENT_ENDED,
    D_EVENT_ERROR, D_EVENT_FOCUS, T_FORMDATA, D_EVENT_INPUT, D_EVENT_INVALID, D_EVENT_KEYDOWN, D_EVENT_KEYPRESS,
    D_EVENT_KEYUP, D_EVENT_LOAD, D_EVENT_LOADEDDATA, D_EVENT_LOADEDMETADATA, D_EVENT_LOADSTART, D_EVENT_MOUSEDOWN,
    D_EVENT_MOUSEENTER, D_EVENT_MOUSELEAVE, D_EVENT_MOUSEMOVE, D_EVENT_MOUSEOUT, D_EVENT_MOUSEOVER,
    D_EVENT_MOUSEUP, D_EVENT_PAUSE, D_EVENT_PLAY, D_EVENT_PLAYING, D_EVENT_PROGRESS, D_EVENT_RATECHANGE,
    D_EVENT_RESET, D_EVENT_RESIZE, D_EVENT_SCROLL, T_SCROLLEND, T_SECURITYPOLICYVIOLATION, D_EVENT_SEEKED,
    D_EVENT_SEEKING, T_SELECT, D_EVENT_SLOTCHANGE, D_EVENT_STALLED, D_EVENT_SUBMIT, D_EVENT_SUSPEND,
    D_EVENT_TIMEUPDATE, T_TOGGLE, D_EVENT_VOLUMECHANGE, D_EVENT_WAITING, D_EVENT_WEBKIT_ANIMATIONEND,
    D_EVENT_WEBKIT_ANIMATIONITERATION, D_EVENT_WEBKIT_ANIMATIONSTART, D_EVENT_WEBKIT_TRANSITIONEND, T_WHEEL,
    D_EVENT_AUXCLICK, D_EVENT_GOTPOINTERCAPTURE, D_EVENT_LOSTPOINTERCAPTURE, D_EVENT_POINTERDOWN,
    D_EVENT_POINTERMOVE, D_EVENT_POINTERUP, D_EVENT_POINTERCANCEL, D_EVENT_POINTEROVER, D_EVENT_POINTEROUT,
    D_EVENT_POINTERENTER, D_EVENT_POINTERLEAVE, T_SELECTSTART, T_SELECTIONCHANGE, D_EVENT_ANIMATIONCANCEL,
    D_EVENT_ANIMATIONEND, D_EVENT_ANIMATIONITERATION, D_EVENT_ANIMATIONSTART, D_EVENT_TRANSITIONRUN,
    D_EVENT_TRANSITIONSTART, D_EVENT_TRANSITIONEND, D_EVENT_TRANSITIONCANCEL,
};
/* DocumentAndElementEventHandlers', on the element holders and Document. */
static const int kClipboardHandlers[] = {T_COPY, T_CUT, T_PASTE};
/* The GlobalEventHandlers name each holder lists later than the rest. */
static const int kGlobalLate[] = {D_EVENT_POINTERRAWUPDATE};
/* WindowEventHandlers' names, window's, a body's and a frameset's. */
static const int kWindowHandlers[] = {
    T_AFTERPRINT, T_BEFOREPRINT, T_BEFOREUNLOAD, D_EVENT_HASHCHANGE, D_EVENT_LANGUAGECHANGE, D_EVENT_MESSAGE,
    D_EVENT_MESSAGEERROR, D_EVENT_OFFLINE, D_EVENT_ONLINE, D_EVENT_PAGEHIDE, D_EVENT_PAGESHOW, D_EVENT_POPSTATE,
    D_EVENT_REJECTIONHANDLED, D_EVENT_STORAGE, D_EVENT_UNHANDLEDREJECTION, D_EVENT_UNLOAD,
};
static const int kGamepadHandlers[] = {T_GAMEPADCONNECTED, T_GAMEPADDISCONNECTED};
/* Window's own, in the three places Chrome lists them. */
static const int kWindowFirst[] = {T_PAGEREVEAL};
static const int kWindowDevice[] = {T_DEVICEMOTION, T_DEVICEORIENTATION};
static const int kWindowLate[] = {T_PAGESWAP};
/* HTMLBodyElement's and HTMLFrameSetElement's GlobalEventHandlers names,
 * redeclared as each one's own and window's (window_reflecting). */
static const int kBodyHandlers[] = {
    D_EVENT_BLUR, D_EVENT_ERROR, D_EVENT_FOCUS, D_EVENT_LOAD, D_EVENT_RESIZE, D_EVENT_SCROLL,
};
/* Document's own. */
static const int kDocumentHandlers[] = {
    D_EVENT_READYSTATECHANGE, T_POINTERLOCKCHANGE, T_POINTERLOCKERROR, D_EVENT_PRERENDERINGCHANGE,
    D_EVENT_VISIBILITYCHANGE, D_EVENT_FULLSCREENCHANGE, D_EVENT_FULLSCREENERROR,
};
/* HTMLMediaElement's and HTMLVideoElement's own. */
static const int kMediaHandlers[] = {T_ENCRYPTED, T_WAITINGFORKEY};
static const int kVideoHandlers[] = {T_ENTERPICTUREINPICTURE, T_LEAVEPICTUREINPICTURE};

static const HandlerRun kElementRuns[] = {RUN(kGlobalHandlers), RUN(kClipboardHandlers), RUN(kGlobalLate)};
static const HandlerRun kDocumentRuns[] = {
    RUN(kDocumentHandlers), RUN(kGlobalHandlers), RUN(kClipboardHandlers), RUN(kGlobalLate),
};
static const HandlerRun kWindowRuns[] = {
    RUN(kWindowFirst), RUN(kGlobalHandlers), RUN(kWindowHandlers), RUN(kWindowDevice), RUN(kGlobalLate),
    RUN(kWindowLate), RUN(kGamepadHandlers),
};
static const HandlerRun kBodyRuns[] = {RUN(kBodyHandlers), RUN(kWindowHandlers), RUN(kGamepadHandlers)};
static const HandlerRun kMediaRuns[] = {RUN(kMediaHandlers)};
static const HandlerRun kVideoRuns[] = {RUN(kVideoHandlers)};
#undef RUN

static void event_finalizer(JSRuntime *rt, JSValue value)
{
    DEvent *event = JS_GetOpaque(value, event_slot);
    if (event == NULL) return;
    JS_FreeValueRT(rt, event->target);
    JS_FreeValueRT(rt, event->current);
    for (int i = 0; i < D_EVENT_DETAILS; i++) JS_FreeValueRT(rt, event->detail[i]);
    JS_FreeValueRT(rt, event->custom_detail);
    JS_FreeValueRT(rt, event->coalesced);
    JS_FreeValueRT(rt, event->predicted);
    js_free_rt(rt, event->type);
    js_free_rt(rt, event);
}

static void event_mark(JSRuntime *rt, JSValueConst value, JS_MarkFunc *mark)
{
    DEvent *event = JS_GetOpaque(value, event_slot);
    if (event == NULL) return;
    JS_MarkValue(rt, event->target, mark);
    JS_MarkValue(rt, event->current, mark);
    for (int i = 0; i < D_EVENT_DETAILS; i++) JS_MarkValue(rt, event->detail[i], mark);
    JS_MarkValue(rt, event->custom_detail, mark);
    JS_MarkValue(rt, event->coalesced, mark);
    JS_MarkValue(rt, event->predicted, mark);
}

JSValue d_event_new(os64_dom_t *dom, JSContext *ctx, const char *type, bool bubbles,
                    bool cancelable, bool trusted)
{
    return d_event_new_proto(dom, ctx, JS_UNDEFINED, type, bubbles, cancelable, trusted);
}

JSValue d_event_new_proto(os64_dom_t *dom, JSContext *ctx, JSValueConst prototype, const char *type,
                          bool bubbles, bool cancelable, bool trusted)
{
    return d_event_new_at(dom, ctx, prototype, type, bubbles, cancelable, trusted, 0);
}

JSValue d_event_new_at(os64_dom_t *dom, JSContext *ctx, JSValueConst prototype, const char *type,
                       bool bubbles, bool cancelable, bool trusted, uint64_t at_us)
{
    /* The stamp is read before the object is made, so an event carrying no
     * instant is stamped once, where its making begins. */
    double time = d_performance_at(dom, at_us != 0 ? at_us : d_host_now_us(dom));
    JSValue object = JS_IsObject(prototype) ? JS_NewObjectProtoClass(ctx, prototype, dom->event_class)
                                            : JS_NewObjectClass(ctx, dom->event_class);
    if (JS_IsException(object)) return object;
    DEvent *event = js_mallocz(ctx, sizeof(*event));
    char *copy = event != NULL ? js_strdup(ctx, type) : NULL;
    if (copy == NULL) {
        js_free(ctx, event);
        JS_FreeValue(ctx, object);
        return JS_EXCEPTION;
    }
    *event = (DEvent){.target = JS_NULL, .current = JS_NULL, .type = copy,
                      .time = time, .bubbles = bubbles,
                      .cancelable = cancelable, .initialized = true, .trusted = trusted,
                      .detail = {JS_UNDEFINED, JS_UNDEFINED, JS_UNDEFINED, JS_UNDEFINED, JS_UNDEFINED},
                      .custom_detail = JS_NULL, .coalesced = JS_UNDEFINED, .predicted = JS_UNDEFINED};
    JS_SetOpaque(object, event);
    /* isTrusted is [LegacyUnforgeable] (DOM § 2.2), so Web IDL puts it on
     * the event itself: an own accessor, enumerable and not configurable,
     * its getter the realm's one function. The property is all an event
     * costs over its fields; the shape it makes is the engine's, shared by
     * every event that follows. */
    JSAtom name = JS_NewAtom(ctx, "isTrusted");
    if (name == JS_ATOM_NULL ||
        JS_DefinePropertyGetSet(ctx, object, name, JS_DupValue(ctx, dom->event_trusted_get->value), JS_UNDEFINED,
                                JS_PROP_ENUMERABLE) < 0) {
        JS_FreeAtom(ctx, name);
        JS_FreeValue(ctx, object);
        return JS_EXCEPTION;
    }
    JS_FreeAtom(ctx, name);
    return object;
}

void d_event_set_composed(os64_dom_t *dom, JSValueConst event)
{
    DEvent *state = JS_GetOpaque(event, dom->event_class);
    if (state != NULL) state->composed = true;
}

static DEvent *event_of(os64_dom_t *dom, JSContext *ctx, JSValueConst value)
{
    DEvent *event = JS_GetOpaque(value, dom->event_class);
    if (event == NULL) JS_ThrowTypeError(ctx, "Expected an Event");
    return event;
}

static void cancel(DEvent *event)
{
    if (event->cancelable) event->canceled = true;
}

/* The task's outcome for the first exception the binding caught itself,
 * `source` naming what threw it ("event handler", "inline script"). */
static void first_report(os64_dom_t *dom, JSContext *ctx, JSValueConst error, const char *source)
{
    os64_js_outcome_t *out = &dom->report;
    out->status = OS64_JS_EXCEPTION;
    os64_strcopy(out->message, sizeof(out->message), "JavaScript exception; diagnostic unavailable");
    os64_strcopy(out->source_name, sizeof(out->source_name), source);
    /* Read as an event's message is (report.c's d_error_text), so writing
     * it down runs none of the page's code: no getter, no toString. */
    char text[OS64_JS_MESSAGE_CAP + 1];
    d_error_text(dom, ctx, error, text, sizeof(text));
    out->diagnostic_truncated = os64_strcopy(out->message, sizeof(out->message), text) >= sizeof(out->message);
    out->diagnostic_truncated |= d_error_stack(ctx, error, out->stack_trace, sizeof(out->stack_trace));
}

/* An exception the binding caught itself: the first is kept for the task's
 * outcome (os64_dom_take_report), and each is the global's error event
 * (d_report_error: a worker's, when nothing cancels it, goes on to its
 * owner), the page's (d_report) or `script`'s (d_report_as, and
 * d_report_named when what threw is not an event handler). */
void d_report(os64_dom_t *dom, JSContext *ctx, JSValueConst error)
{
    d_report_as(dom, ctx, error, D_SCRIPT_PAGE);
}

void d_report_as(os64_dom_t *dom, JSContext *ctx, JSValueConst error, uint32_t script)
{
    d_report_named(dom, ctx, error, script, "event handler");
}

void d_report_named(os64_dom_t *dom, JSContext *ctx, JSValueConst error, uint32_t script, const char *source)
{
    if (!d_delivery_active(dom)) return;
    if (dom->report.status == OS64_JS_OK) first_report(dom, ctx, error, source);
    d_report_error(dom, ctx, error, script);
}

/* LISTENER RECORDS. A node wrapper's and a collectable plain target's
 * callbacks are the object's (DListener.engine): its class's mark traces
 * them and they go with it. Any other target's are the registry's values,
 * which listeners_held counts. Drain releases both. A plain target's are
 * also left out of listen_counts (DListener.uncounted), as the host never
 * dispatches to such a target, and so is any record of an uncounted
 * type's, whose kind has no count. */

static void listeners_changed(os64_dom_t *dom, DValue *entry);

static void count(os64_dom_t *dom, const DListener *listener, int delta)
{
    dom = listener->owner;
    if (listener->kind >= 0 && listener->kind < D_EVENT_COUNT && !listener->uncounted)
        dom->listen_counts[listener->kind] += (uint32_t)delta;
    /* `engine` is a node's record or a collectable target's, which no page
     * hears its leaving on. */
    if (delta > 0 && listener->kind == D_EVENT_UNLOAD && !listener->engine &&
        dom->options.unload_refused != NULL && d_provider_enter(dom)) {
        dom->options.unload_refused(dom->options.host_opaque);
        d_provider_leave(dom);
    }
}

static void set_callback_record(os64_dom_t *dom, DListener *listener, JSValue value,
                                os64_js_callback_t *captured, os64_js_realm_t *entry)
{
    dom = listener->owner;
    JSValue previous = listener->callback;
    os64_js_callback_t old = listener->captured;
    /* Transfer the old hold out and publish the replacement before releasing
     * it: native finalizers must not observe a stale callback alias. */
    listener->callback = value;
    listener->callback_entry = entry;
    listener->captured = captured ? *captured : (os64_js_callback_t)OS64_JS_CALLBACK_INIT;
    if (captured) *captured = (os64_js_callback_t)OS64_JS_CALLBACK_INIT;
    if (!listener->engine) {
        if (!JS_IsUndefined(previous)) dom->listeners_held--;
        if (!JS_IsUndefined(value)) dom->listeners_held++;
    }
    if (old.runtime) {
        os64_js_outcome_t out;
        os64_js_callback_clear(dom->runtime, OS64_JS_ABI_ID, &old, &out);
    } else JS_FreeValueRT(dom->engine, previous);
}

static void set_callback(os64_dom_t *dom, DListener *listener, JSValue value)
{
    set_callback_record(dom, listener, value, NULL, NULL);
}

static void slot_state(os64_dom_t *dom, DListener *slot, uint8_t state)
{
    if (slot->handler == D_SLOT_FUNCTION && state != D_SLOT_FUNCTION) count(dom, slot, -1);
    if (slot->handler != D_SLOT_FUNCTION && state == D_SLOT_FUNCTION) count(dom, slot, 1);
    slot->handler = state;
    if (state != D_SLOT_FUNCTION) {
        set_callback(dom, slot, JS_UNDEFINED);
        slot->script = D_SCRIPT_PAGE;
        slot->compiled = false;
    }
}

static void unlink_removed(os64_dom_t *dom, DValue *entry)
{
    DListener **link = &entry->listeners;
    entry->last_listener = NULL;
    while (*link != NULL) {
        DListener *listener = *link;
        if (listener->removed) {
            *link = listener->next;
            d_free(dom, listener->type);
            d_free(dom, listener->seen);
            d_free(dom, listener);
        } else {
            entry->last_listener = listener;
            link = &listener->next;
        }
    }
}

/* A dispatch walks listener records by their links, so a listener removed
 * under it is only marked; the last dispatch to leave unlinks the marked
 * listeners of the targets that had one removed, which wait on their
 * bindings' `sweeps` (a binding whose list could not grow sweeps every
 * record on `values`; a collectable target is on neither). */
static size_t dispatch_depth(const os64_dom_t *dom)
{
    return dom->cluster ? dom->cluster->dispatching : dom->dispatching;
}

/* A binding's deferred records unlinked, or with its list given up, every
 * record on `values`. */
static void sweep_member(os64_dom_t *member)
{
    if (member->sweeps_all) {
        member->sweeps_all = false;
        for (DValue *entry = member->values; entry; entry = entry->next) {
            entry->sweep_owed = false;
            unlink_removed(member, entry);
        }
        return;
    }
    for (size_t i = 0; i < member->nsweeps; i++) {
        member->sweeps[i]->sweep_owed = false;
        unlink_removed(member, member->sweeps[i]);
    }
    member->nsweeps = 0;
}

static void sweep(os64_dom_t *dom)
{
    if (dispatch_depth(dom)) return;
    if (dom->cluster) {
        if (!dom->cluster->sweep_pending) return;
        dom->cluster->sweep_pending = false;
        for (size_t i = 0; i < dom->cluster->count; ++i) sweep_member(dom->cluster->members[i]);
    } else {
        if (!dom->sweep_pending) return;
        dom->sweep_pending = false;
        sweep_member(dom);
    }
}

static void remove_listener(os64_dom_t *dom, DValue *entry, DListener *listener)
{
    if (listener->removed) return;
    listener->removed = true;
    if (listener->handler == D_LISTENER) count(dom, listener, -1);
    else slot_state(dom, listener, D_SLOT_EMPTY);
    set_callback(dom, listener, JS_UNDEFINED);
    if (dispatch_depth(dom) == 0) {
        unlink_removed(dom, entry);
        return;
    }
    /* A collectable target's record is in its object, on no `values`, and
     * no sweep reaches it: the dispatch at it unlinks its marked listeners
     * as it leaves (dispatch), and so does any removal from it outside a
     * dispatch. */
    if (!entry->engine_held && !entry->sweep_owed) {
        os64_dom_t *storage = entry->dom;
        entry->sweep_owed = true;
        if (!storage->sweeps_all) {
            if (d_turn_list_room(storage, &storage->sweeps, storage->nsweeps, &storage->sweeps_cap,
                                 storage->nsweeps + 1)) {
                storage->sweeps[storage->nsweeps++] = entry;
            } else {
                storage->sweeps_all = true;
                storage->nsweeps = 0;
            }
        }
    }
    if (dom->cluster) dom->cluster->sweep_pending = true;
    else dom->sweep_pending = true;
}

static DListener *listener_new(os64_dom_t *dom, JSContext *ctx, DValue *entry, const char *type,
                               bool at_head)
{
    DListener *listener = d_alloc_kind(dom, sizeof(*listener), OS64_DOM_MEM_LISTENER);
    size_t length = os64_strlen(type) + 1;
    char *copy = listener != NULL ? d_alloc_kind(dom, length, OS64_DOM_MEM_LISTENER) : NULL;
    if (copy == NULL) {
        d_free(dom, listener);
        d_error(ctx, "QuotaExceededError", "DOM listener quota exceeded");
        return NULL;
    }
    os64_memcpy(copy, type, length);
    listener->owner = dom;
    listener->callback_owner = dom;
    listener->type = copy;
    listener->kind = type_kind(type);
    listener->callback = JS_UNDEFINED;
    listener->captured = (os64_js_callback_t)OS64_JS_CALLBACK_INIT;
    listener->engine = entry->engine_held || d_node_wrapper(entry);
    listener->uncounted = entry->engine_held;
    if (at_head || entry->listeners == NULL) {
        listener->next = entry->listeners;
        entry->listeners = listener;
        if (entry->last_listener == NULL) entry->last_listener = listener;
    } else {
        entry->last_listener->next = listener;
        entry->last_listener = listener;
    }
    return listener;
}

/* HANDLER SLOTS. A target's on<type> handler is one record in its list, in
 * the place it was first set (HTML's "event handler map" order). Content
 * attributes are read when the slot is consulted: a slot remembers the text
 * it last saw, so a set, changed or removed attribute is noticed by
 * whichever route it changed. */

static DListener *slot_find(DValue *entry, const char *type)
{
    for (DListener *listener = entry->listeners; listener != NULL; listener = listener->next)
        if (listener->handler != D_LISTENER && os64_strcmp(listener->type, type) == 0)
            return listener;
    return NULL;
}

static const os64_html_node_t *body_element(const os64_dom_t *dom)
{
    if (dom->document == NULL) return NULL; /* a worker's global */
    const os64_html_node_t *html = dom->document->html;
    if (html == NULL || html->parent != dom->document->document) return NULL;
    for (const os64_html_node_t *at = html->first_child; at != NULL; at = at->next)
        if (at->kind == OS64_HTML_ELEMENT && at->ns == OS64_HTML_NS_HTML &&
            (at->tag == OS64_HTML_TAG_BODY || at->tag == OS64_HTML_TAG_FRAMESET)) return at;
    return NULL;
}

static bool body_like(const os64_html_node_t *node)
{
    return node != NULL && node->kind == OS64_HTML_ELEMENT && node->ns == OS64_HTML_NS_HTML &&
        (node->tag == OS64_HTML_TAG_BODY || node->tag == OS64_HTML_TAG_FRAMESET);
}

/* Whether an element's on<type> content attribute is a handler (for its
 * own target or, reflected, window's): an element whose attributes can be
 * handlers (handler_element), and for a window_handler type a body-like
 * one. */
static bool attribute_holder(const os64_html_node_t *node, int kind)
{
    return handler_element(node) && (!window_handler(kind) || body_like(node));
}

/* The element whose content attribute feeds this target's slot. */
static const os64_html_node_t *attribute_source(os64_dom_t *dom, DValue *entry, int kind)
{
    if (!attribute_on(dom, kind)) return NULL;
    if (entry == dom->window) return window_reflecting(kind) ? body_element(dom) : NULL;
    const os64_html_node_t *node = entry->node;
    if (node == NULL || !attribute_holder(node, kind)) return NULL;
    /* The body's window-reflecting attributes belong to window, not to it. */
    if (body_like(node) && window_reflecting(kind)) return NULL;
    return node;
}

static const char *handler_attribute(const os64_html_node_t *node, int kind)
{
    char name[D_HANDLER_NAME];
    handler_name(kind, name);
    /* An event handler content attribute is the one in no namespace. */
    const os64_html_attr_t *attr = os64_html_attr_ns(node, NULL, name);
    return attr != NULL ? attr->value : NULL;
}

/* Bring a slot up to date with its attribute. -1 with an exception pending
 * when the binding could not keep the text it needs to compare against. */
static int slot_refresh(os64_dom_t *dom, JSContext *ctx, DValue *entry, DListener *slot)
{
    const os64_html_node_t *source = attribute_source(dom, entry, slot->kind);
    const char *text = source != NULL ? handler_attribute(source, slot->kind) : NULL;
    if (text == NULL ? slot->seen == NULL : slot->seen != NULL && os64_strcmp(text, slot->seen) == 0)
        return 0;
    char *copy = NULL;
    if (text != NULL) {
        size_t length = os64_strlen(text) + 1;
        copy = d_alloc_kind(dom, length, OS64_DOM_MEM_LISTENER);
        if (copy == NULL) {
            d_error(ctx, "QuotaExceededError", "DOM handler quota exceeded");
            return -1;
        }
        os64_memcpy(copy, text, length);
    }
    d_free(dom, slot->seen);
    slot->seen = copy;
    slot_state(dom, slot, text != NULL ? D_SLOT_UNCOMPILED : D_SLOT_EMPTY);
    return 0;
}

void d_window_handlers_forget(os64_dom_t *dom)
{
    DValue *window = dom->window;
    if (window == NULL) return;
    bool changed = false;
    for (DListener *slot = window->listeners; slot != NULL; slot = slot->next) {
        if (slot->handler == D_LISTENER || slot->removed) continue;
        if (slot->handler == D_SLOT_UNCOMPILED || slot->handler == D_SLOT_ERROR ||
            (slot->handler == D_SLOT_FUNCTION && slot->compiled)) {
            slot_state(dom, slot, D_SLOT_EMPTY);
            changed = true;
        }
        d_free(dom, slot->seen);
        slot->seen = NULL;
    }
    if (changed) listeners_changed(dom, window);
}

/* A slot for an attribute nobody has looked at yet goes to the head of an
 * ELEMENT's list: the parser and innerHTML give an element its attributes
 * before any script can reach it, and a script's own setAttribute makes its
 * slot then. Window's slots come from the body, which window predates: one
 * found late goes to the tail, and window takes in the body's attributes
 * before every listener added to it (target_method), so each lands where
 * the body was parsed among them. */
static DListener *slot_for(os64_dom_t *dom, JSContext *ctx, DValue *entry, int kind, bool at_head)
{
    DListener *slot = slot_find(entry, kind_type(kind));
    if (slot != NULL) return slot;
    slot = listener_new(dom, ctx, entry, kind_type(kind), at_head);
    if (slot != NULL) slot->handler = D_SLOT_EMPTY;
    return slot;
}

static int slot_attribute_pending(os64_dom_t *dom, JSContext *ctx, DValue *entry, int kind)
{
    const os64_html_node_t *source = attribute_source(dom, entry, kind);
    if (source == NULL || slot_find(entry, kind_type(kind)) != NULL ||
        handler_attribute(source, kind) == NULL) return 0;
    return slot_for(dom, ctx, entry, kind, entry != dom->window) != NULL ? 0 : -1;
}

/* Whether an attribute name is on<type> for a handler type, ignoring ASCII
 * case as HTML's attribute names do. */
static int handler_kind(const char *name)
{
    if ((name[0] | 0x20) != 'o' || (name[1] | 0x20) != 'n') return -1;
    for (int kind = 0; kind < HANDLER_KINDS; kind++) {
        if (!content_attribute(kind)) continue;
        const char *a = name + 2, *b = kind_type(kind);
        while (*a != '\0' && *b != '\0' && (*a | 0x20) == (*b | 0x20)) { a++; b++; }
        if (*a == '\0' && *b == '\0') return kind;
    }
    return -1;
}

/* HTML's "determining the target of an event handler": a body's (or a
 * frameset's) window-reflecting handler is window's when the body is the
 * window's document's, and nobody's when its document has no window
 * (implementation.c). 1 for window's, 0 for the element's own, -1 for
 * nobody's. */
static int reflected(os64_dom_t *dom, const os64_html_node_t *node, int kind)
{
    if (!body_like(node) || !window_reflecting(kind)) return 0;
    return d_window_document(dom, node) ? 1 : -1;
}

int d_handler_attribute_set(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *node,
                            const char *name)
{
    dom = d_owner(dom, node);
    int kind = handler_kind(name);
    if (kind < 0 || !attribute_on(dom, kind) || !attribute_holder(node, kind)) return 0;
    int target = reflected(dom, node, kind);
    if (target < 0) return 0;
    DValue *entry = target > 0 ? dom->window : d_find(dom, node);
    if (entry == NULL) return 0;
    return slot_for(dom, ctx, entry, kind, false) != NULL ? 0 : -1;
}

static const os64_html_node_t *document_node(const os64_dom_t *dom)
{
    return dom->document != NULL ? dom->document->document : NULL;
}

/* Property callbacks capture the assigning caller. Attribute compilation
 * instead supplies the document's settings explicitly through its own scope.
 * A handler that can never run (d_capture_retired) is captured as any other:
 * the attribute reads it back, and run_record's invocation is refused. */
static bool handler_capture(os64_dom_t *dom, JSContext *ctx, JSValueConst value,
                            os64_js_callback_t *captured, os64_js_realm_t **entry)
{
    JSContext *associated = JS_GetObjectRealm(ctx, value);
    *entry = associated ? os64_js_query_realm_from_context(&dom->query, associated) : NULL;
    if (!*entry || os64_js_query_callback_capture(&dom->query, value, captured) != OS64_JS_OK) {
        d_error(ctx, "InvalidStateError", "Handler callback settings are unavailable");
        return false;
    }
    return true;
}

/* Both IDL setter families publish through this path. Capture refusal leaves
 * an existing slot intact; the slot owns the transferred callback reference. */
static JSValue handler_assign(os64_dom_t *dom, JSContext *ctx, DValue *entry,
                               const char *type, int kind, JSValueConst value)
{
    os64_js_callback_t captured = OS64_JS_CALLBACK_INIT;
    os64_js_realm_t *associated = NULL;
    bool tracked = d_settings(dom, handler);
    if (tracked && JS_IsObject(value) && !handler_capture(dom, ctx, value, &captured, &associated))
        return JS_EXCEPTION;
    JSValue result = JS_EXCEPTION;
    if (tracked) {
        /* A retired window's handler could never run: the setter sets
         * nothing, a quiet act for a function given, none for a removal. */
        d_owner_t door = JS_IsObject(value) ? d_owner_live(dom, ctx) : d_owner_look(dom, ctx);
        if (door.is == D_OWNER_INERT) result = JS_UNDEFINED;
        if (door.is != D_OWNER_LIVE) goto done;
    }
    os64_dom_t *owner = JS_IsObject(value) ? d_callback_owner(dom, ctx, value) : dom;
    uint32_t script = !owner ? D_SCRIPT_FAILED : JS_IsObject(value) ? d_callback_script(owner, ctx, value) : D_NO_SCRIPT;
    if (script == D_SCRIPT_FAILED) goto done;
    DListener *slot;
    if (kind >= 0) {
        slot = slot_for(dom, ctx, entry, kind, false);
        if (!slot || slot_refresh(dom, ctx, entry, slot) < 0) goto done;
    } else {
        slot = slot_find(entry, type);
        if (!slot) {
            slot = listener_new(dom, ctx, entry, type, false);
            if (slot) slot->handler = D_SLOT_EMPTY;
        }
        if (!slot) goto done;
    }
    if (JS_IsObject(value)) {
        slot_state(dom, slot, D_SLOT_FUNCTION);
        if (captured.runtime) set_callback_record(dom, slot, captured.value, &captured, associated);
        else set_callback(dom, slot, JS_DupValue(ctx, value));
        slot->script = script;
        slot->callback_owner = owner;
        slot->compiled = false;
    } else slot_state(dom, slot, D_SLOT_EMPTY);
    listeners_changed(dom, entry);
    result = JS_UNDEFINED;
done:
    if (captured.runtime) {
        os64_js_outcome_t out;
        os64_js_callback_clear(dom->runtime, OS64_JS_ABI_ID, &captured, &out);
    }
    return result;
}

/* HTML's "getting the current value of the event handler": the body is
 * compiled as a function of `event` inside three object environments,
 * document, then the form owner, then the element. The body is first given
 * to the intrinsic Function constructor, which refuses most bodies that are
 * not a FunctionBody; QuickJS builds that function by joining strings, so a
 * body written to close the function early in both shapes still compiles.
 * That is the page's own code in its own realm: it can change when that
 * code runs, not what it may do (LIBDOM.md § Events). Anything but a
 * function out of the wrapper is a compile failure. Settings mode also
 * checks the complete returned function source before changing provenance.
 * Window's onerror (the
 * body's, reflected) is a function of five: event, source, lineno, colno
 * and error, which is how an error event's handler is called (run_record). */
static int slot_compile_body(os64_dom_t *dom, JSContext *ctx, DValue *entry, DListener *slot)
{
    const os64_html_node_t *element = attribute_source(dom, entry, slot->kind);
    const char *params = entry == dom->window && slot->kind == D_EVENT_ERROR ? "event,source,lineno,colno,error"
                                                                             : "event";
    size_t params_length = os64_strlen(params);
    JSValue parts[2] = {JS_NewString(ctx, params), JS_NewString(ctx, slot->seen)};
    if (JS_IsException(parts[0]) || JS_IsException(parts[1])) {
        JS_FreeValue(ctx, parts[0]);
        JS_FreeValue(ctx, parts[1]);
        return -1;
    }
    /* The body was a Trusted Types sink's when its attribute was set, and
     * is not judged again (TRUSTED_TYPES.md § 5.9, the rule for row 21).
     * Nothing of the page's runs in this call. */
    dom->trusted_handler = true;
    JSValue check = JS_CallConstructor(ctx, dom->function_ctor->value, 2, parts);
    dom->trusted_handler = false;
    JS_FreeValue(ctx, parts[0]);
    JS_FreeValue(ctx, parts[1]);
    if (JS_IsException(check)) {
        slot_state(dom, slot, D_SLOT_ERROR);
        return -1;
    }
    JS_FreeValue(ctx, check);
    static const char head[] = "(function(){with(arguments[0])with(arguments[1])with(arguments[2])"
                               "return function ";
    char name[D_HANDLER_NAME + 16];
    handler_name(slot->kind, name);
    size_t name_length = os64_strlen(name), body_length = os64_strlen(slot->seen);
    size_t length = sizeof(head) - 1 + name_length + params_length + 4 + body_length + 4;
    char *source = d_alloc(dom, length + 1);
    if (source == NULL) {
        d_error(ctx, "QuotaExceededError", "DOM handler quota exceeded");
        return -1;
    }
    size_t at = 0;
    os64_memcpy(source + at, head, sizeof(head) - 1); at += sizeof(head) - 1;
    os64_memcpy(source + at, name, name_length); at += name_length;
    source[at++] = '(';
    os64_memcpy(source + at, params, params_length); at += params_length;
    os64_memcpy(source + at, "){\n", 3); at += 3;
    os64_memcpy(source + at, slot->seen, body_length); at += body_length;
    os64_memcpy(source + at, "\n}})", 4); at += 4;
    source[at] = '\0';
    os64_strcopy(name + name_length, sizeof(name) - name_length, " attribute");
    JSValue factory = JS_Eval(ctx, source, at, name, JS_EVAL_TYPE_GLOBAL);
    if (JS_IsException(factory)) {
        d_free(dom, source);
        slot_state(dom, slot, D_SLOT_ERROR);
        return -1;
    }
    if (!d_settings(dom, handler)) {
        d_free(dom, source);
        source = NULL;
    }
    const os64_html_node_t *form = element != NULL ? d_form_owner(element) : NULL;
    JSValue scopes[3] = {
        d_wrap(dom, ctx, document_node(dom)),
        form != NULL ? d_wrap(dom, ctx, form) : JS_NewObject(ctx),
        element != NULL ? d_wrap(dom, ctx, element) : JS_NewObject(ctx)
    };
    JSValue function = JS_EXCEPTION;
    if (!JS_IsException(scopes[0]) && !JS_IsException(scopes[1]) && !JS_IsException(scopes[2]))
        function = JS_Call(ctx, factory, JS_UNDEFINED, 3, scopes);
    for (int i = 0; i < 3; i++) JS_FreeValue(ctx, scopes[i]);
    JS_FreeValue(ctx, factory);
    if (!JS_IsException(function) && !JS_IsFunction(ctx, function)) {
        JS_FreeValue(ctx, function);
        function = JS_ThrowSyntaxError(ctx, "%.*s handler is not a function body", (int)name_length, name);
    }
    if (JS_IsException(function)) {
        d_free(dom, source);
        slot_state(dom, slot, D_SLOT_ERROR);
        return -1;
    }
    os64_js_callback_t captured = OS64_JS_CALLBACK_INIT;
    os64_js_realm_t *associated = NULL;
    if (d_settings(dom, handler)) {
        size_t start = sizeof(head) - 1 - (sizeof("function ") - 1);
        if (!JS_ClearFunctionScriptProvenance(function, source + start, at - 2 - start)) {
            d_free(dom, source);
            JS_FreeValue(ctx, function);
            slot_state(dom, slot, D_SLOT_ERROR);
            JS_ThrowSyntaxError(ctx, "Inline handler escaped its function body");
            return -1;
        }
        if (!handler_capture(dom, ctx, function, &captured, &associated)) {
            d_free(dom, source);
            JS_FreeValue(ctx, function);
            return -1;
        }
    }
    d_free(dom, source);
    slot_state(dom, slot, D_SLOT_FUNCTION);
    if (captured.runtime) {
        JS_FreeValue(ctx, function);
        set_callback_record(dom, slot, captured.value, &captured, associated);
    } else set_callback(dom, slot, function);
    slot->script = D_SCRIPT_PAGE;
    slot->compiled = true;
    slot->callback_owner = dom;
    return 0;
}

typedef struct {
    os64_dom_t *dom;
    DValue *entry;
    DListener *slot;
} HandlerCompile;

static JSValue compile_handler(JSContext *ctx, void *opaque)
{
    HandlerCompile *call = opaque;
    return slot_compile_body(call->dom, ctx, call->entry, call->slot) < 0 ? JS_EXCEPTION : JS_UNDEFINED;
}

static int slot_compile(os64_dom_t *dom, JSContext *ctx, DValue *entry, DListener *slot)
{
    if (!d_settings(dom, handler)) return slot_compile_body(dom, ctx, entry, slot);
    HandlerCompile call = {dom, entry, slot};
    JSValue result = JS_UNDEFINED;
    os64_js_outcome_t out;
    /* HTML assigns the document's callback context, independent of who first
     * reads or dispatches the raw attribute. This borrows the existing turn. */
    os64_js_status_t status = os64_js_realm_with_settings(dom->realm, dom->realm, OS64_JS_ABI_ID,
        compile_handler, &call, &result, &out);
    if (status != OS64_JS_OK && status != OS64_JS_EXCEPTION) {
        if (!JS_IsException(result)) {
            JS_FreeValue(ctx, result);
            result = d_error(ctx, "InvalidStateError", "Inline handler settings are unavailable");
        }
        if (status == OS64_JS_LIMIT || status == OS64_JS_CANCELLED ||
            status == OS64_JS_HOST_FAILURE || status == OS64_JS_FAILED_RUNTIME)
            JS_SetUncatchableException(ctx, true);
    }
    bool failed = JS_IsException(result);
    JS_FreeValue(ctx, result);
    return failed ? -1 : 0;
}

/* The slot's function, compiling it if its attribute has not been: a new
 * reference, JS_NULL when there is none, JS_EXCEPTION when compiling threw.
 * An attribute on an element of a document with no window is not compiled
 * (scripting is disabled for it) and reads as none, until the element is
 * the window's; so is one in a document whose sandbox refuses it scripts. */
static JSValue slot_value(os64_dom_t *dom, JSContext *ctx, DValue *entry, DListener *slot)
{
    /* Refresh can replace a callback from another realm with native text.
     * The target's binding selects both the attribute and its compilation
     * context; an existing compiled function keeps its own realm. */
    dom = entry->node ? d_owner(dom, entry->node) : entry->dom;
    ctx = os64_js_query_realm_context(&dom->query, dom->realm);
    if (!ctx) return JS_EXCEPTION;
    if (slot_refresh(dom, ctx, entry, slot) < 0) return JS_EXCEPTION;
    if (slot->handler == D_SLOT_UNCOMPILED && entry != dom->window && entry->node != NULL &&
        !d_window_document(dom, entry->node))
        return JS_NULL;
    /* A sandbox without allow-scripts disables scripting for the document:
     * its handler attributes read as none and are never compiled. A
     * function stored as a handler is someone's code and still runs. */
    if (slot->handler == D_SLOT_UNCOMPILED && d_sandboxed(dom, WAY_SANDBOX_SCRIPTS)) return JS_NULL;
    if (slot->handler == D_SLOT_UNCOMPILED && slot_compile(dom, ctx, entry, slot) < 0)
        return JS_EXCEPTION;
    return slot->handler == D_SLOT_FUNCTION ? JS_DupValue(ctx, slot->callback) : JS_NULL;
}

/* Adoption can change activity ownership between listeners or in a getter. */
static os64_dom_t *listener_activity(os64_dom_t *dom, const DValue *entry)
{
    return entry->node ? d_owner(dom, entry->node) : entry->dom;
}

/* Listener ownership stays on the document's raw Window record. Only the
 * script-facing value follows that document's stable browsing-context identity. */
static JSValueConst event_target_value(const DValue *entry)
{
    return entry == entry->dom->window ? d_window_this(entry->dom) : entry->value;
}

/* A listener is a function, or an object whose handleEvent is one. */
static JSValue call_callback(os64_dom_t *dom, JSContext *ctx, DValue *entry,
                             JSValueConst callback, JSValueConst event, os64_dom_t *counter)
{
    if (JS_IsFunction(ctx, callback)) {
        int eligible = d_delivery_eligible(listener_activity(dom, entry), ctx, callback);
        if (eligible <= 0) return eligible < 0 ? JS_EXCEPTION : JS_UNDEFINED;
        if (counter) counter->listener_calls++;
        return JS_Call(ctx, callback, event_target_value(entry), 1, &event);
    }
    JSValue method = JS_GetPropertyStr(ctx, callback, "handleEvent");
    if (JS_IsException(method)) return method;
    JSValue result;
    /* The getter can depart a document or adopt this target. The object
     * listener's registration realm does not name its callable method. */
    os64_dom_t *activity = listener_activity(dom, entry);
    if (!d_delivery_active(activity)) result = JS_UNDEFINED;
    else if (!JS_IsFunction(ctx, method)) result = JS_ThrowTypeError(ctx, "Listener has no handleEvent method");
    else {
        int eligible = d_delivery_eligible(activity, ctx, method);
        if (eligible > 0 && counter) counter->listener_calls++;
        result = eligible < 0 ? JS_EXCEPTION : eligible == 0 ? JS_UNDEFINED
            : JS_Call(ctx, method, callback, 1, &event);
    }
    JS_FreeValue(ctx, method);
    return result;
}

typedef struct {
    os64_dom_t *dom, *counter;
    DValue *target;
    JSValueConst event;
    const os64_js_callback_t *captured;
    os64_js_realm_t *entry;
} ListenerCall;

static bool listener_settings_live(const os64_js_callback_t *captured, os64_js_realm_t *entry)
{
    return !os64_js_realm_is_retired(captured->incumbent) && !os64_js_realm_is_retired(entry);
}

static JSValue prepared_listener(JSContext *ctx, JSValueConst callback, void *opaque)
{
    ListenerCall *call = opaque;
    if (!d_delivery_active(listener_activity(call->dom, call->target))) return JS_UNDEFINED;
    if (JS_IsFunction(ctx, callback))
        return call_callback(call->dom, ctx, call->target, callback, call->event, call->counter);
    JSValue method = JS_GetPropertyStr(ctx, callback, "handleEvent");
    if (JS_IsException(method)) return method;
    JSValue result = JS_UNDEFINED;
    /* A getter may retire settings or move the target to an inactive owner.
     * Recheck before entering the method it returned. */
    if (listener_settings_live(call->captured, call->entry) &&
        d_delivery_active(listener_activity(call->dom, call->target))) {
        if (!JS_IsFunction(ctx, method)) result = JS_ThrowTypeError(ctx, "Listener has no handleEvent method");
        else {
            int eligible = d_delivery_eligible(listener_activity(call->dom, call->target), ctx, method);
            if (eligible > 0 && call->counter) call->counter->listener_calls++;
            result = eligible < 0 ? JS_EXCEPTION : eligible == 0 ? JS_UNDEFINED
                : JS_Call(ctx, method, callback, 1, &call->event);
        }
    }
    JS_FreeValue(ctx, method);
    return result;
}

/* HTML's special error event handling: window's onerror, given an ErrorEvent
 * named error, is called with the event's message, filename, lineno, colno
 * and error rather than with the event. */
static JSValue call_error_handler(JSContext *ctx, JSValueConst callback, JSValueConst self, const DEvent *state)
{
    JSValueConst args[5] = {
        state->detail[1], state->detail[2], JS_NewInt64(ctx, state->lineno), JS_NewInt64(ctx, state->colno),
        state->detail[0]
    };
    return JS_Call(ctx, callback, self, 5, args);
}

static JSValue prepared_handler(JSContext *ctx, JSValueConst callback, void *opaque)
{
    ListenerCall *call = opaque;
    /* LegacyTreatNonObjectAsNull retains object values but invocation of a
     * non-callable object does nothing. It is not an EventListener interface. */
    if (!JS_IsFunction(ctx, callback)) return JS_UNDEFINED;
    int eligible = d_delivery_eligible(listener_activity(call->dom, call->target), ctx, callback);
    if (eligible <= 0) return eligible < 0 ? JS_EXCEPTION : JS_UNDEFINED;
    if (call->counter) call->counter->listener_calls++;
    DEvent *state = JS_GetOpaque(call->event, call->dom->event_class);
    if (call->target == call->target->dom->window && state && state->error_event &&
        os64_strcmp(state->type, "error") == 0)
        return call_error_handler(ctx, callback, event_target_value(call->target), state);
    return JS_Call(ctx, callback, event_target_value(call->target), 1, &call->event);
}

static bool sticky(os64_js_status_t status)
{
    return status == OS64_JS_LIMIT || status == OS64_JS_CANCELLED ||
        status == OS64_JS_HOST_FAILURE || status == OS64_JS_FAILED_RUNTIME;
}

/* Run one record against an event. The callback is taken before a `once`
 * listener is removed, so the record's own reference may go first. HTML's
 * event handler processing: a handler that returns false cancels, except
 * window's onerror called for an error event, which cancels by returning
 * true. */
static JSValue run_record(os64_dom_t *dom, JSContext *ctx, DValue *entry, DListener *listener,
                          JSValueConst callback, JSValueConst event, bool host,
                          const os64_js_callback_t *captured, os64_js_realm_t *callback_entry)
{
    if (!d_delivery_active(listener_activity(dom, entry))) return JS_UNDEFINED;
    JSValue held = JS_UNDEFINED;
    os64_js_callback_t handler_capture = OS64_JS_CALLBACK_INIT;
    if (JS_IsUndefined(callback)) {
        held = slot_value(dom, ctx, entry, listener);
        if (JS_IsException(held) || JS_IsNull(held)) return held;
        callback = held;
        /* held supplies the temporary owned reference while replacement or
         * removal can clear the slot during this invocation. */
        if (listener->captured.runtime) {
            handler_capture = (os64_js_callback_t){held, listener->captured.runtime, listener->captured.incumbent};
            captured = &handler_capture;
            callback_entry = listener->callback_entry;
        }
    }
    DEvent *state = JS_GetOpaque(event, dom->event_class);
    /* Window onerror semantics belong to the target, not the callback realm. */
    bool special = listener->handler != D_LISTENER && entry == entry->dom->window && state != NULL &&
        state->error_event && os64_strcmp(state->type, "error") == 0 && JS_IsFunction(ctx, callback);
    JSValue result;
    os64_dom_t *counter = host ? listener->callback_owner : NULL;
    if (special && !(captured && captured->runtime)) {
        int eligible = d_delivery_eligible(listener_activity(dom, entry), ctx, callback);
        if (eligible > 0 && counter) counter->listener_calls++;
        result = eligible < 0 ? JS_EXCEPTION : eligible == 0 ? JS_UNDEFINED
            : call_error_handler(ctx, callback, event_target_value(entry), state);
    } else if (captured && captured->runtime) {
        ListenerCall call = {dom, counter, entry, event, captured, callback_entry};
        const char *why = NULL;
        result = JS_UNDEFINED;
        os64_js_status_t status = os64_js_query_callback_with_settings(&dom->query, callback_entry,
            captured, listener->handler == D_LISTENER ? prepared_listener : prepared_handler, &call, &result, &why);
        if (status != OS64_JS_OK && status != OS64_JS_EXCEPTION) {
            /* Budget failure can accompany the body's pending exception.
             * Preserve it; terminal failure must not enter a script catch. */
            if (!JS_IsException(result)) {
                JS_FreeValue(ctx, result);
                result = status == OS64_JS_REALM_RETIRED || status == OS64_JS_REALM_FAILED ? JS_UNDEFINED
                    : JS_ThrowInternalError(ctx, "Listener settings refused: %s", why ? why : "");
            }
            if (sticky(status)) JS_SetUncatchableException(ctx, true);
        }
    } else if (listener->handler != D_LISTENER && !JS_IsFunction(ctx, callback)) {
        /* A handler holding a non-callable object, as prepared_handler
         * answers it: kept, and invoking it does nothing. Only a listener
         * may be an object with handleEvent. */
        result = JS_UNDEFINED;
    } else result = call_callback(dom, ctx, entry, callback, event, counter);
    if (listener->handler != D_LISTENER && state != NULL && JS_VALUE_GET_TAG(result) == JS_TAG_BOOL &&
        JS_VALUE_GET_BOOL(result) == special)
        cancel(state);
    JS_FreeValue(ctx, held);
    return result;
}

/* The host's dispatch enters the engine through os64_js_call on this one
 * function, so every listener runs inside the wrapper's guard and budget.
 * The record is passed in dom->invoking; a listener's own callback rides as
 * the second argument because removing a `once` listener drops the record's
 * reference before the call. */
static JSValue invoke(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv,
                      int magic, JSValue *data)
{
    (void)self; (void)magic;
    os64_dom_t *dom = d_callback(ctx, data, OS64_JS_ABI_ID);
    if (dom == NULL) return JS_EXCEPTION;
    DListener *listener = dom->invoking;
    DValue *entry = dom->invoking_entry;
    const os64_js_callback_t *captured = dom->invoking_capture;
    os64_js_realm_t *callback_entry = dom->invoking_realm;
    dom->invoking = NULL;
    dom->invoking_capture = NULL;
    dom->invoking_realm = NULL;
    if (listener == NULL || entry == NULL || argc < 2) return JS_ThrowTypeError(ctx, "Nothing to invoke");
    JSValue result = run_record(dom, ctx, entry, listener, argv[1], argv[0], true, captured, callback_entry);
    if (JS_IsException(result)) return result;
    JS_FreeValue(ctx, result);
    return JS_UNDEFINED;
}

static void report_pending(os64_dom_t *dom, JSContext *ctx)
{
    JSValue error = JS_GetException(ctx);
    d_report(dom, ctx, error);
    JS_FreeValue(ctx, error);
}

void d_outcome_fold(os64_js_outcome_t *into, const os64_js_outcome_t *from)
{
    if (from->status == OS64_JS_OK || from->status == OS64_JS_MORE_JOBS) return;
    if (into->status == OS64_JS_OK || (sticky(from->status) && !sticky(into->status)))
        *into = *from;
}

void os64_dom_outcome_fold(os64_js_outcome_t *into, const os64_js_outcome_t *from)
{
    d_outcome_fold(into, from);
}

uint64_t os64_dom_listener_calls(const os64_dom_t *dom)
{
    return dom != NULL ? dom->listener_calls : 0;
}

typedef struct {
    os64_dom_t *dom;
    JSContext *ctx;
    JSValue object;
    DEvent *event;
    /* Host dispatch only: each listener is a wrapper call and a checkpoint. */
    os64_js_outcome_t *host;
    /* HTML's load at window reads the document as its target. */
    bool document_target;
    /* A plain target (d_event_target): the path is the target alone. */
    DValue *plain;
    /* A node's path, while it is dispatched (DOM § 2.9's structs): the
     * target each step shows (its shadow-adjusted target, or the nearest
     * one before it), and, for an event with a relatedTarget that is a
     * node, each step's relatedTarget retargeted against it (NULL
     * otherwise); and which of its `depth` node steps have a
     * shadow-adjusted target of their own (`adjusted`, non-NULL there).
     * NULL for a path of one, whose target is the one it began with. */
    JSValue *targets, *related;
    const os64_html_node_t *const *adjusted;
    size_t depth;
    /* The event's handler kind (type_kind) and, for a trusted event, its
     * legacy twin's (else -1), found once by dispatch and read at every
     * step and phase: finding a kind is a scan of every type's name, and
     * the type cannot change while the event dispatches (initEvent does
     * nothing then, and the twin's pass puts the event's own type back). */
    int kind, legacy;
} Dispatch;

/* One invoke of the target under the event's current type, of `kind`: the
 * records whose capture flag fits the phase. The list is cut where it
 * ended when this invoke began, so a listener added during the dispatch
 * waits for the next one. With `found`, it also says whether the records
 * up to the cut hold one of the event's type whatever its capture flag
 * (DOM's "found"): a listener not removed, or a handler slot that is not
 * empty once brought up to date with its attribute, since one holding an
 * object that is no function, or text that will not compile, is still a
 * handler. -1 ends the dispatch: the runtime is finished with (an
 * exception is pending in script mode). */
static int invoke_typed(Dispatch *d, DValue *entry, int kind, uint8_t phase, bool capture, bool *found)
{
    os64_dom_t *dom = d->dom;
    DEvent *event = d->event;
    if (slot_attribute_pending(dom, d->ctx, entry, kind) < 0) report_pending(dom, d->ctx);
    DListener *last = entry->last_listener;
    if (last == NULL) return 0;
    JS_FreeValue(d->ctx, event->current);
    event->current = JS_DupValue(d->ctx, event_target_value(entry));
    event->phase = phase;
    int result = 0;
    for (DListener *listener = entry->listeners; listener != NULL; listener = listener->next) {
        bool final = listener == last;
        bool slot = listener->handler != D_LISTENER;
        bool fits = slot ? !capture : listener->capture == capture;
        bool typed = !listener->removed && (fits || found != NULL) && os64_strcmp(listener->type, event->type) == 0;
        bool runs = typed && fits && d_delivery_active(listener_activity(dom, entry));
        /* A slot is brought up to date here, where no script runs, so an
         * empty one costs no engine entry; compiling happens in the call. */
        if (typed && slot && (runs || found != NULL) && slot_refresh(dom, d->ctx, entry, listener) < 0)
            report_pending(dom, d->ctx);
        if (typed && found != NULL && (!slot || listener->handler != D_SLOT_EMPTY)) *found = true;
        if (runs && slot) runs = listener->handler == D_SLOT_FUNCTION || listener->handler == D_SLOT_UNCOMPILED;
        if (runs) {
            JSValue callback = slot ? JS_UNDEFINED : JS_DupValue(d->ctx, listener->callback);
            os64_js_callback_t captured = OS64_JS_CALLBACK_INIT;
            os64_js_realm_t *callback_entry = listener->callback_entry;
            if (!slot && listener->captured.runtime)
                captured = (os64_js_callback_t){callback, listener->captured.runtime, listener->captured.incumbent};
            if (listener->once) {
                remove_listener(dom, entry, listener);
                listeners_changed(dom, entry);
            }
            /* What the listener throws is its script's (report.c's MUTED
             * ERRORS), whichever call it is reported from. */
            os64_dom_t *callback_dom = listener->callback_owner;
            if (slot && listener->handler == D_SLOT_UNCOMPILED)
                callback_dom = entry->node ? d_owner(dom, entry->node) : entry->dom;
            os64_js_outcome_t context_out;
            JSContext *callback_ctx = os64_js_realm_context(callback_dom->realm, OS64_JS_ABI_ID, &context_out);
            if (!callback_ctx) {
                JS_FreeValue(d->ctx, callback);
                /* A sealed callback cannot run, but later listeners in the
                 * healthy activity document still have their own delivery. */
                if (context_out.status == OS64_JS_REALM_FAILED) {
                    if (final) break;
                    continue;
                }
                /* The runtime has failed: a listener before this one spent
                 * the script's time and caught the throw that said so. */
                if (d->host == NULL) d_error(d->ctx, "InvalidStateError", "Dispatching the event exceeded the script budget");
                result = -1;
                break;
            }
            DActiveEvent callback_active = {callback_dom->current_event, d->object};
            callback_dom->current_event = &callback_active;
            DScripts before = d_script_enter(callback_dom, listener->script);
            if (d->host != NULL) {
                JSValue args[2] = {d->object, callback};
                os64_js_outcome_t call, point;
                /* Legacy object listeners can yield a live method after
                 * their registration realm retires. The active target can
                 * drive that call; captured settings additionally gate
                 * entry/incumbent before looking up the method. */
                os64_dom_t *driver = d_delivery_active(callback_dom) ? callback_dom : listener_activity(dom, entry);
                driver->invoking = listener;
                driver->invoking_entry = entry;
                driver->invoking_capture = &captured;
                driver->invoking_realm = callback_entry;
                os64_js_realm_call(driver->realm, OS64_JS_ABI_ID, driver->invoke->value, event_target_value(entry), 2, args,
                             NULL, &call);
                driver->invoking = NULL;
                driver->invoking_entry = NULL;
                driver->invoking_capture = NULL;
                driver->invoking_realm = NULL;
                d_script_leave(callback_dom, &before, true);
                callback_dom->current_event = callback_active.previous;
                JS_FreeValueRT(dom->engine, callback);
                d_outcome_fold(d->host, &call);
                /* A listener that threw is reported before the checkpoint
                 * that cleans up after it, as HTML's callback steps do. */
                if (call.status == OS64_JS_EXCEPTION) d_errors_fire(driver, d->host);
                if (!sticky(call.status)) {
                    os64_js_checkpoint(dom->runtime, OS64_JS_ABI_ID, &point);
                    d_outcome_fold(d->host, &point);
                    if (sticky(point.status)) { result = -1; break; }
                } else { result = -1; break; }
            } else {
                uint32_t script = listener->script;
                JSValue value = run_record(callback_dom, callback_ctx, entry, listener, callback, d->object, false, &captured, callback_entry);
                d_script_leave(callback_dom, &before, false);
                callback_dom->current_event = callback_active.previous;
                JS_FreeValue(d->ctx, callback);
                if (JS_IsException(value)) {
                    /* A runtime that must stop keeps its exception as the
                     * engine made it, uncatchable. */
                    if (!d_exception_catchable(d->ctx)) {
                        result = -1;
                        break;
                    }
                    JSValue error = JS_GetException(d->ctx);
                    d_report_as(callback_dom, callback_ctx, error, script);
                    JS_FreeValue(d->ctx, error);
                } else JS_FreeValue(d->ctx, value);
            }
            if (event->stop_now) break;
        }
        if (final) break;
    }
    return result;
}

/* One step of the path: DOM's "invoke" at the target, the event under its
 * own type, then, for a trusted event whose type has a legacy twin and
 * found nothing here, under the twin's name (THE LEGACY TYPES). The
 * twin's pass is the same invoke: the same phase, and its own cut, which
 * holds the first's records (nothing ran in between) and the slot for the
 * twin's content attribute if that pass makes one. No writer of the
 * event's type runs while it is dispatching (initEvent and its kind do
 * nothing then), so the type is swapped for the twin's static name and
 * the event's own string put back however the pass ends. */
static int invoke_target(Dispatch *d, DValue *entry, uint8_t phase, bool capture)
{
    DEvent *event = d->event;
    if (entry == NULL || event->stop) return 0;
    int legacy = d->legacy;
    bool found = false;
    int result = invoke_typed(d, entry, d->kind, phase, capture, legacy >= 0 ? &found : NULL);
    if (result < 0 || legacy < 0 || found || event->stop) return result;
    char *own = event->type;
    event->type = (char *)kinds[legacy];
    result = invoke_typed(d, entry, legacy, phase, capture, NULL);
    event->type = own;
    return result;
}

static bool element_has_handler(const os64_dom_t *dom, const os64_html_node_t *node, int kind)
{
    return attribute_on(dom, kind) && attribute_holder(node, kind) &&
        !(body_like(node) && window_reflecting(kind)) && handler_attribute(node, kind) != NULL;
}

/* The wrapper a path node's listeners are on: its own, or a new one when it
 * has the event's handler attribute or, with a `legacy` kind (the twin of
 * a trusted event's type, else -1), the twin's, which the wrapper
 * compiles; NULL for a node with neither, on which nothing can be
 * invoked. -1 with an exception pending when a wrapper could not be
 * made. */
static int path_entry(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *at, int kind, int legacy,
                      DValue **out)
{
    DValue *entry = d_find(dom, at);
    if (entry == NULL &&
        (element_has_handler(dom, at, kind) || (legacy >= 0 && element_has_handler(dom, at, legacy)))) {
        /* The record outlives `held`: the registry owns the wrapper. */
        JSValue held;
        entry = d_wrap_record(dom, ctx, at, &held);
        if (entry == NULL) return -1;
        JS_FreeValue(ctx, held);
    }
    *out = entry;
    return 0;
}

/* The erase's first step: each element's handler content attributes get
 * their slots, brought up to date, so that the second can empty a slot
 * that would otherwise be made, and compiled, from the attribute later. A
 * body's window-reflecting attribute is nobody's in a document with no
 * window (reflected), so it has none. */
int d_handlers_erase_ready(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *document)
{
    dom = d_owner(dom, document);
    for (const os64_html_node_t *at = document; at != NULL; at = os64_html_shadow_including_next(document, at)) {
        if (!handler_element(at)) continue;
        DValue *entry = NULL;
        for (const os64_html_attr_t *attr = at->attrs; attr != NULL; attr = attr->next) {
            int kind = attr->ns == NULL ? handler_kind(attr->name) : -1;
            if (kind < 0 || !element_has_handler(dom, at, kind)) continue;
            if (entry == NULL && path_entry(dom, ctx, at, kind, -1, &entry) < 0) return -1;
            DListener *slot = slot_for(dom, ctx, entry, kind, true);
            if (slot == NULL || slot_refresh(dom, ctx, entry, slot) < 0) return -1;
        }
    }
    return 0;
}

/* The second: no allocation and no script. A slot keeps the attribute
 * text it has seen, so it reads null until the attribute changes. A
 * removal may unlink the records it marked, so each starts again from the
 * head of the list. */
static void erase_entry(os64_dom_t *dom, DValue *entry)
{
    if (entry == NULL || entry->listeners == NULL) return;
    for (;;) {
        DListener *listener = entry->listeners;
        while (listener != NULL && (listener->removed || listener->handler != D_LISTENER))
            listener = listener->next;
        if (listener == NULL) break;
        remove_listener(dom, entry, listener);
    }
    for (DListener *slot = entry->listeners; slot != NULL; slot = slot->next)
        if (!slot->removed && slot->handler != D_LISTENER && slot->handler != D_SLOT_EMPTY)
            slot_state(dom, slot, D_SLOT_EMPTY);
    listeners_changed(dom, entry);
}

void d_handlers_erase(os64_dom_t *dom, const os64_html_node_t *document)
{
    dom = d_owner(dom, document);
    for (const os64_html_node_t *at = document; at != NULL; at = os64_html_shadow_including_next(document, at))
        erase_entry(dom, d_find(dom, at));
}

/* Window's slots forget the text they saw as well: it was the body's, and
 * the erase comes with the emptying of the document that held that body,
 * so a body the written document brings feeds them anew, whatever its
 * text (the same `onload` written again runs again, as in other
 * browsers). */
void d_window_handlers_erase(os64_dom_t *dom)
{
    erase_entry(dom, dom->window);
    if (dom->window == NULL) return;
    for (DListener *slot = dom->window->listeners; slot != NULL; slot = slot->next) {
        if (slot->handler == D_LISTENER || slot->removed) continue;
        d_free(dom, slot->seen);
        slot->seen = NULL;
    }
}

/* invoke_target at path[i], DOM's "invoke": first the event's target
 * becomes the one the step shows and its relatedTarget the step's,
 * whether or not propagation has stopped. A node that had no wrapper when the path was built is looked at
 * again as the dispatch reaches it: a listener before it may have reached
 * it (composedPath, parentNode) and given it a listener, which DOM runs. A
 * wrapper that cannot be made then is reported and the node passed, as a
 * handler attribute that will not compile is. */
static int invoke_at(Dispatch *d, DValue **path, const os64_html_node_t *const *nodes, size_t depth, size_t i,
                     uint8_t phase, bool capture)
{
    DEvent *event = d->event;
    event->path_at = (uint32_t)i;
    if (d->targets != NULL) {
        JS_FreeValue(d->ctx, event->target);
        event->target = JS_DupValue(d->ctx, d->targets[i]);
    }
    if (d->related != NULL) {
        JS_FreeValue(d->ctx, event->detail[U_RELATED]);
        event->detail[U_RELATED] = JS_DupValue(d->ctx, d->related[i]);
    }
    if (path[i] == NULL && i < depth) {
        if (path_entry(d->dom, d->ctx, nodes[i], d->kind, d->legacy, &path[i]) < 0) {
            report_pending(d->dom, d->ctx);
            return 0;
        }
    }
    return invoke_target(d, path[i], phase, capture);
}

/* Whether a UI kind is MouseEvent or an interface that inherits it. The
 * questions MouseEvent's heirs answer as MouseEvent does ask this, so a new
 * heir is one line here and not a hunt for `== D_UI_POINTER`. */
static bool ui_is_mouse(int kind)
{
    return kind == D_UI_MOUSE || kind == D_UI_POINTER || kind == D_UI_WHEEL;
}

/* MouseEvent clicks (and its heirs') run DOM activation, at a step of the
 * path path_walk chooses. Native pointer packets opt in here; legacy host
 * clicks still perform their defaults in the browser. */
static bool activates(const Dispatch *d)
{
    return !(d->host != NULL && !d->event->native_activation) &&
        ui_is_mouse(d->event->ui) && os64_strcmp(d->event->type, "click") == 0;
}

/* The events whose detail[U_RELATED] is a relatedTarget, which retargets:
 * a mouse or focus event's. Another kind's value there never does. */
static bool has_related(const DEvent *event)
{
    return ui_is_mouse(event->ui) || event->ui == D_UI_FOCUS;
}

static const os64_html_node_t *tree_root(const os64_html_node_t *node)
{
    while (node != NULL && node->parent != NULL) node = node->parent;
    return node;
}

static bool in_shadow_tree(const os64_html_node_t *node)
{
    return os64_html_shadow_host(tree_root(node)) != NULL;
}


const os64_html_node_t *d_event_parent(const os64_dom_t *dom, const os64_html_node_t *node, bool composed,
                                       const os64_html_node_t *first)
{
    if (node->parent != NULL && node->parent->shadow_root != NULL) {
        const os64_html_node_t *slot = os64_html_assigned_slot(dom->document, node);
        if (slot != NULL) return slot;
    }
    const os64_html_node_t *host = os64_html_shadow_host(node);
    if (host != NULL) return composed || node != first ? host : NULL;
    return node->parent;
}

/* The nodes of the path DOM's dispatch builds (§ 2.9) from the node an
 * event is dispatched at, walked once to count them and once, with arrays
 * of `count` to hold them, to fill them: each step's node, its
 * shadow-adjusted target (NULL where it has none), the event's
 * relatedTarget retargeted against it, and DOM's slot-in-closed-tree: the
 * step is the slot an assigned node on the path climbed to, in a closed
 * tree, which composedPath hides by. A step whose node the retargeted
 * relatedTarget is ends the path before it, and an event whose
 * relatedTarget retargets to its target, being some other node, has no
 * path at all. The walk also finds the click's activation target, and
 * DOM's clearTargets: whether the last adjusted target or its
 * relatedTarget is in a shadow tree, when the dispatch leaves neither
 * showing. */
typedef struct {
    const os64_html_node_t **nodes, **adjusted, **related;
    bool *closed_slots;
    size_t count, last_adjusted;
    const os64_html_node_t *top, *activation;
    bool clear;
} DPath;

static void path_step(DPath *p, const os64_html_node_t *node, const os64_html_node_t *adjusted,
                      const os64_html_node_t *related, bool closed_slot)
{
    p->top = node;
    if (p->nodes != NULL) {
        p->nodes[p->count] = node;
        p->adjusted[p->count] = adjusted;
        p->related[p->count] = related;
        p->closed_slots[p->count] = closed_slot;
    }
    if (adjusted != NULL) {
        p->last_adjusted = p->count;
        p->clear = in_shadow_tree(adjusted) || (related != NULL && in_shadow_tree(related));
    }
    p->count++;
}

static bool assigned(const os64_dom_t *dom, const os64_html_node_t *node)
{
    return node->parent != NULL && node->parent->shadow_root != NULL &&
        os64_html_assigned_slot(dom->document, node) != NULL;
}

static void path_walk(const Dispatch *d, const os64_html_node_t *node, const os64_html_node_t *related, DPath *p)
{
    const os64_dom_t *dom = d->dom;
    bool composed = d->event->composed, activation = activates(d);
    /* `home` is the target's root. Every step is in its shadow-including
     * subtree (a slot it detours through included) until the path leaves
     * it for its host, which is the one step DOM's test (target's root a
     * shadow-including inclusive ancestor of parent) fails, so the walk
     * asks that and climbs to a root only when the target moves. A
     * relatedTarget in no shadow tree retargets to itself against
     * anything. So a page with no shadow trees walks its path once. */
    const os64_html_node_t *target = node, *first = tree_root(node), *home = first, *previous = node;
    bool plain = related == NULL || !in_shadow_tree(related);
    const os64_html_node_t *now = plain ? related : os64_html_retarget(related, target);
    p->count = p->last_adjusted = 0;
    p->activation = NULL;
    p->clear = false;
    if (now == target && related != target) return;
    path_step(p, target, target, now, false);
    if (activation && d_activation_for(target, node)) p->activation = target;
    /* DOM's slottable: the assigned node the path last climbed from, whose
     * parent on the path is its slot. */
    const os64_html_node_t *slottable = assigned(dom, target) ? target : NULL;
    for (const os64_html_node_t *parent = d_event_parent(dom, target, composed, first); parent != NULL;
         parent = d_event_parent(dom, parent, composed, first)) {
        bool closed_slot = false;
        if (slottable != NULL) {
            const os64_html_node_t *root = tree_root(parent);
            closed_slot = os64_html_shadow_host(root) != NULL && (root->shadow & OS64_HTML_SHADOW_CLOSED) != 0;
            slottable = NULL;
        }
        if (assigned(dom, parent)) slottable = parent;
        now = plain ? related : os64_html_retarget(related, parent);
        bool inside = !(previous == home && os64_html_shadow_host(home) == parent);
        if (inside) {
            if (activation && d->event->bubbles && p->activation == NULL && d_activation_for(parent, node))
                p->activation = parent;
            path_step(p, parent, NULL, now, closed_slot);
        } else if (parent == now) {
            break;
        } else {
            target = parent;
            home = tree_root(target);
            if (activation && p->activation == NULL && d_activation_for(target, node)) p->activation = target;
            path_step(p, parent, parent, now, closed_slot);
        }
        previous = parent;
    }
}

/* A step of a node's path is at its target when it has a shadow-adjusted
 * target (a host, for the listeners outside its tree); the first step of
 * any path is. */
static bool at_target(const Dispatch *d, size_t i)
{
    return i == 0 || (d->adjusted != NULL && i < d->depth && d->adjusted[i] != NULL);
}

static void steps_free(Dispatch *d, JSValue *steps, size_t values)
{
    for (size_t i = 0; i < values; i++) JS_FreeValue(d->ctx, steps[i]);
    d->targets = d->related = NULL;
    d->adjusted = NULL;
}

/* The DOM Standard's dispatch, for one event at one target. A node's path
 * is path_walk's: its ancestors, through the slot a slotted node is
 * assigned to and out of a shadow root to its host (always, unless the
 * event is not composed and the root is its target's own), then, past the
 * document, window (except for load). Capture runs
 * from the outside in, then each step's own listeners from the inside out,
 * a step at its target (at_target) for both and the rest capturing, then
 * bubbling when the event bubbles. A plain target, and the window's own
 * events, are a path of one. Once it is over the event shows the target
 * and relatedTarget of the last step invoked (the window's for a bubbling
 * event, else the last at its target), or neither when they are in a
 * shadow tree. A click's activation runs its first half before the listeners and
 * its second once the dispatch is over, the event's phase, current target
 * and flags already reset, as DOM's steps order them. */
static int dispatch(Dispatch *d, const os64_html_node_t *node)
{
    os64_dom_t *dom = d->dom;
    JSContext *ctx = d->ctx;
    DEvent *event = d->event;
    int kind = d->kind = type_kind(event->type);
    int legacy = d->legacy = event->trusted ? legacy_kind(kind) : -1;
    if (d->plain != NULL) node = NULL;
    const os64_html_node_t *related = NULL;
    if (node != NULL && has_related(event)) {
        DValue *entry = JS_GetOpaque(event->detail[U_RELATED], dom->node_class);
        if (entry != NULL && entry->node != NULL && os64_html_owns_node(dom->document, entry->node))
            related = entry->node;
    }
    DPath walk = {0};
    if (node != NULL) {
        path_walk(d, node, related, &walk);
        /* No path: no listener runs, and the dispatch ends as one does. */
        if (walk.count == 0) {
            event->stop = event->stop_now = false;
            return event->canceled ? 0 : 1;
        }
    }
    size_t depth = walk.count, length = d->plain != NULL ? 1 : depth;
    bool to_window = d->plain == NULL && (node == NULL || (walk.top == document_node(dom) && kind != D_EVENT_LOAD));
    if (to_window) length++;
    /* One block: for a node's path, each step's target and relatedTarget as
     * wrapped, and the path's wrappers held for the dispatch (HOLDERS: a
     * listener may split the path's tree); the wrappers the listeners are
     * invoked on; then the path's nodes for composedPath, which a node with
     * no wrapper is in too, each step's target and relatedTarget as walked,
     * and its slot-in-closed-tree. */
    size_t values = node != NULL ? length * (related != NULL ? 2 : 1) : 0;
    JSValue *steps = d_alloc(dom, (values + length) * sizeof(JSValue) + length * sizeof(DValue *) +
                                  depth * 3 * sizeof(const os64_html_node_t *) + depth * sizeof(bool));
    if (steps == NULL) {
        d_error(ctx, "QuotaExceededError", "DOM event path quota exceeded");
        return -1;
    }
    JSValue *kept = steps + values;
    for (size_t i = 0; i < length; i++) kept[i] = JS_UNDEFINED;
    DValue **path = (DValue **)(kept + length);
    const os64_html_node_t **nodes = (const os64_html_node_t **)(path + length);
    bool failed = false;
    if (node != NULL) {
        walk.nodes = nodes;
        walk.adjusted = nodes + depth;
        walk.related = nodes + 2 * depth;
        walk.closed_slots = (bool *)(nodes + 3 * depth);
        path_walk(d, node, related, &walk);
        for (size_t i = 0; i < values; i++) steps[i] = JS_UNDEFINED;
        d->targets = steps;
        d->related = related != NULL ? steps + length : NULL;
        d->adjusted = walk.adjusted;
        d->depth = depth;
        for (size_t i = 0; !failed && i < length; i++) {
            bool window = i == depth;
            if (!window && walk.adjusted[i] != NULL) {
                steps[i] = d_wrap(dom, ctx, walk.adjusted[i]);
                failed = JS_IsException(steps[i]);
            } else steps[i] = JS_DupValue(ctx, steps[i - 1]);
            if (!failed && d->related != NULL) {
                d->related[i] = d_wrap(dom, ctx, window ? os64_html_retarget(related, NULL) : walk.related[i]);
                failed = JS_IsException(d->related[i]);
            }
        }
    }
    JSValue target;
    if (failed) target = JS_EXCEPTION;
    else if (d->plain != NULL) target = JS_DupValue(ctx, d->plain->value);
    else if (node == NULL)
        target = d->document_target ? d_wrap(dom, ctx, document_node(dom)) : d_window_identity(dom, ctx);
    else target = JS_DupValue(ctx, steps[0]);
    if (JS_IsException(target)) { steps_free(d, steps, values); d_free(dom, steps); return -1; }
    size_t count = 0;
    if (d->plain != NULL) path[count++] = d->plain;
    for (size_t i = 0; i < depth; i++) {
        DValue *entry;
        if (path_entry(dom, ctx, nodes[i], kind, legacy, &entry) < 0) {
            JS_FreeValue(ctx, target);
            steps_free(d, steps, values);
            d_free(dom, steps);
            return -1;
        }
        path[count++] = entry;
    }
    if (to_window) path[count++] = dom->window;
    for (size_t i = 0; i < count; i++)
        if (path[i] != NULL) kept[i] = JS_DupValue(ctx, path[i]->value);
    /* Held for as long as the path is: a listener may take a subtree out of
     * the tree, and an ancestor with no wrapper would go with it. */
    for (size_t i = 0; i < depth; i++) os64_html_hold(dom->document, nodes[i]);
    event->path_nodes = nodes;
    event->path_count = (uint32_t)depth;
    event->path_window = to_window;
    event->path_at = 0;
    event->path_closed_slots = walk.closed_slots;
    JS_FreeValue(ctx, event->target);
    event->target = target;
    DActiveEvent active = {dom->current_event, JS_DupValue(ctx,d->object)};
    dom->current_event = &active;
    event->dispatching = true;
    dom->dispatching++;
    if (dom->cluster) dom->cluster->dispatching++;
    /* Held until its second half: an ancestor has no wrapper to hold it,
     * and a listener may take its subtree out of the tree. */
    const os64_html_node_t *activation = walk.activation;
    if (activation != NULL) os64_html_hold(dom->document, activation);
    DActivation saved = {0};
    int result = activation != NULL && d_activation_before(dom, ctx, activation, &saved) < 0 ? -1 : 0;
    saved.native = event->native_activation && event->trusted && d->host != NULL;
    saved.origin = d->object;
    saved.host = d->host;
    for (size_t i = count; result == 0 && i > 0; i--)
        result = invoke_at(d, path, nodes, depth, i - 1, at_target(d, i - 1) ? PHASE_AT_TARGET : PHASE_CAPTURING,
                           true);
    for (size_t i = 0; result == 0 && i < count; i++)
        if (at_target(d, i) || event->bubbles)
            result = invoke_at(d, path, nodes, depth, i, at_target(d, i) ? PHASE_AT_TARGET : PHASE_BUBBLING, false);
    if (d->targets != NULL) {
        size_t last = event->bubbles ? count - 1 : walk.last_adjusted;
        JS_FreeValue(ctx, event->target);
        event->target = walk.clear ? JS_NULL : JS_DupValue(ctx, steps[last]);
        if (has_related(event) && (walk.clear || d->related != NULL)) {
            JS_FreeValue(ctx, event->detail[U_RELATED]);
            event->detail[U_RELATED] = walk.clear ? JS_NULL : JS_DupValue(ctx, d->related[last]);
        }
    }
    steps_free(d, steps, values);
    dom->current_event = active.previous;
    JS_FreeValue(ctx,active.value);
    dom->dispatching--;
    if (dom->cluster) dom->cluster->dispatching--;
    event->dispatching = false;
    event->phase = PHASE_NONE;
    event->stop = event->stop_now = false;
    JS_FreeValue(ctx, event->current);
    event->current = JS_NULL;
    for (size_t i = 0; i < depth; i++) os64_html_release(dom->document, nodes[i]);
    event->path_nodes = NULL;
    event->path_count = 0;
    event->path_window = false;
    event->path_closed_slots = NULL;
    for (size_t i = 0; i < count; i++) JS_FreeValue(ctx, kept[i]);
    d_free(dom, steps);
    sweep(dom);
    /* sweep unlinks the marked listeners of records on the registry; a collectable target is not on it. */
    if (d->plain != NULL && d->plain->engine_held && dispatch_depth(dom) == 0) unlink_removed(dom, d->plain);
    if (activation != NULL && result == 0 &&
        d_activation_after(dom, ctx, activation, event->canceled, &saved) < 0)
        result = -1;
    if (activation != NULL) os64_html_release(dom->document, activation);
    return result < 0 ? -1 : event->canceled ? 0 : 1;
}

int d_dispatch(os64_dom_t *dom, JSContext *ctx, JSValueConst object, const os64_html_node_t *node)
{
    if (node) dom = d_owner(dom, node);
    Dispatch d = {dom, ctx, (JSValue)object, JS_GetOpaque(object, dom->event_class), NULL, false, NULL, NULL, NULL, NULL, 0, -1, -1};
    if (d.event == NULL) { JS_ThrowTypeError(ctx, "Expected an Event"); return -1; }
    return dispatch(&d, node);
}

int d_dispatch_plain(os64_dom_t *dom, JSContext *ctx, JSValueConst object, DValue *target)
{
    Dispatch d = {dom, ctx, (JSValue)object, JS_GetOpaque(object, dom->event_class), NULL, false, target, NULL, NULL, NULL, 0, -1, -1};
    if (d.event == NULL) { JS_ThrowTypeError(ctx, "Expected an Event"); return -1; }
    return dispatch(&d, NULL);
}

int d_dispatch_plain_task(os64_dom_t *dom, JSContext *ctx, JSValueConst object, DValue *target,
                          os64_js_outcome_t *outcome)
{
    Dispatch d = {dom, ctx, (JSValue)object, JS_GetOpaque(object, dom->event_class), outcome, false, target, NULL, NULL, NULL, 0, -1, -1};
    if (d.event == NULL) { JS_ThrowTypeError(ctx, "Expected an Event"); return -1; }
    return dispatch(&d, NULL);
}

int d_dispatch_window_task(os64_dom_t *dom, JSContext *ctx, JSValueConst object, os64_js_outcome_t *outcome)
{
    Dispatch d = {dom, ctx, (JSValue)object, JS_GetOpaque(object, dom->event_class), outcome, false, NULL, NULL, NULL, NULL, 0, -1, -1};
    if (d.event == NULL) { JS_ThrowTypeError(ctx, "Expected an Event"); return -1; }
    return dispatch(&d, NULL);
}

int d_dispatch_node_task(os64_dom_t *dom, JSContext *ctx, JSValueConst object, const os64_html_node_t *node,
                         os64_js_outcome_t *outcome)
{
    if (node) dom = d_owner(dom, node);
    Dispatch d = {dom, ctx, (JSValue)object, JS_GetOpaque(object, dom->event_class), outcome, false, NULL, NULL, NULL, NULL, 0, -1, -1};
    if (d.event == NULL) { JS_ThrowTypeError(ctx, "Expected an Event"); return -1; }
    return dispatch(&d, node);
}

static bool define_number(JSContext *ctx, JSValueConst object, const char *name, double value)
{
    return JS_DefinePropertyValueStr(ctx, object, name, JS_NewFloat64(ctx, value),
                                     JS_PROP_ENUMERABLE | JS_PROP_CONFIGURABLE) >= 0;
}

static bool define_bool(JSContext *ctx, JSValueConst object, const char *name, bool value)
{
    return JS_DefinePropertyValueStr(ctx, object, name, JS_NewBool(ctx, value),
                                     JS_PROP_ENUMERABLE | JS_PROP_CONFIGURABLE) >= 0;
}

/* The fields a mouse or key event carries, as plain data, with the Modern
 * Web switch off (with it on they are a MouseEvent's and a KeyboardEvent's,
 * ui_host_event). The old web reads keyCode and which; key is the modern
 * spelling of the same key. */
static bool event_fields(os64_dom_t *dom, JSContext *ctx, JSValueConst object, const os64_dom_event_t *ev)
{
    if (ev->kind != OS64_DOM_EVENT_MOUSE && ev->kind != OS64_DOM_EVENT_KEY) return true;
    bool ok = define_bool(ctx, object, "shiftKey", ev->shift) && define_bool(ctx, object, "ctrlKey", ev->ctrl) &&
        define_bool(ctx, object, "altKey", ev->alt) && define_bool(ctx, object, "metaKey", ev->meta);
    if (ok && ev->kind == OS64_DOM_EVENT_MOUSE) {
        ok = define_number(ctx, object, "clientX", ev->client_x) && define_number(ctx, object, "clientY", ev->client_y) &&
            define_number(ctx, object, "pageX", ev->page_coordinates ? ev->page_x : ev->client_x) &&
            define_number(ctx, object, "pageY", ev->page_coordinates ? ev->page_y : ev->client_y) &&
            define_number(ctx, object, "x", ev->client_x) && define_number(ctx, object, "y", ev->client_y) &&
            define_number(ctx, object, "screenX", ev->screen_x) && define_number(ctx, object, "screenY", ev->screen_y) &&
            define_number(ctx, object, "button", ev->button) && define_number(ctx, object, "which", ev->button + 1);
        if (ok) {
            JSValue related = ev->related != NULL ? d_wrap(dom, ctx, ev->related) : JS_NULL;
            ok = !JS_IsException(related) && JS_DefinePropertyValueStr(ctx, object, "relatedTarget", related,
                    JS_PROP_ENUMERABLE | JS_PROP_CONFIGURABLE) >= 0;
        }
    }
    if (ok && ev->kind == OS64_DOM_EVENT_KEY) {
        JSValue key = JS_NewString(ctx, ev->key != NULL ? ev->key : "");
        ok = !JS_IsException(key) && JS_DefinePropertyValueStr(ctx, object, "key", key,
                JS_PROP_ENUMERABLE | JS_PROP_CONFIGURABLE) >= 0 &&
            define_number(ctx, object, "keyCode", ev->key_code) &&
            define_number(ctx, object, "charCode", ev->char_code) &&
            define_number(ctx, object, "which", ev->key_code);
    }
    return ok;
}

static void discard(JSContext *ctx)
{
    JSValue error = JS_GetException(ctx);
    JS_FreeValue(ctx, error);
}

/* What the shared task left owed is settled inside it (d_task_settle), so
 * report events run under its deadline. Close consumes member report debt
 * and tells counted rejections through each binding's host (d_task_close). */
os64_js_status_t d_task_finish(os64_dom_t *dom, os64_js_outcome_t *outcome)
{
    d_task_settle(dom, outcome);
    os64_js_outcome_t end;
    os64_js_task_end(dom->runtime, OS64_JS_ABI_ID, &end);
    d_outcome_fold(outcome, &end);
    d_task_close(dom, end.source_name, outcome);
    return outcome->status;
}

os64_js_status_t d_host_dispatch(os64_dom_t *dom, const os64_html_node_t *node, DValue *plain,
                                 const char *type, JSValue (*make)(os64_dom_t *, JSContext *, void *),
                                 void *arg, bool *prevented, os64_js_outcome_t *outcome)
{
    char name[OS64_JS_SOURCE_NAME_CAP];
    os64_snprintf(name, sizeof(name), "%s event", type);
    os64_js_outcome_t begin;
    if (os64_js_realm_task_begin(dom->realm, OS64_JS_ABI_ID, name, &begin) != OS64_JS_OK) {
        *outcome = begin;
        return outcome->status;
    }
    os64_js_outcome_t access;
    JSContext *ctx = os64_js_realm_context(dom->realm, OS64_JS_ABI_ID, &access);
    if (ctx == NULL) return d_task_finish(dom, outcome);
    JSValue object = make(dom, ctx, arg);
    if (JS_IsException(object)) { discard(ctx); return d_task_finish(dom, outcome); }
    int kind = d_event_kind(type);
    Dispatch d = {dom, ctx, object, JS_GetOpaque(object, dom->event_class), outcome,
                  plain == NULL && node == NULL && (kind == D_EVENT_LOAD || page_kind(kind)), plain, NULL, NULL, NULL, 0, -1, -1};
    /* Engine refusals between the wrapper's calls are latched by libjs and
     * reported by task_end; the binding's own refusal is reported here. */
    if (dispatch(&d, node) < 0 && JS_HasException(ctx)) {
        /* A runtime that must stop is the task's failure, which task_end
         * reports; nothing is told to the page. */
        JSValue error = JS_GetException(ctx);
        if (d_exception_catchable(ctx)) d_report(dom, ctx, error);
        JS_FreeValue(ctx, error);
    }
    if (prevented != NULL) *prevented = d.event->canceled;
    JS_FreeValue(ctx, object);
    return d_task_finish(dom, outcome);
}

static int ui_kind_of(os64_dom_event_kind_t kind);
static JSValue ui_host_event(os64_dom_t *dom, JSContext *ctx, const os64_dom_event_t *ev, int kind);

/* Whether a host event is composed, as its standard says: a UI event is
 * (UI Events, Pointer Events), so it reaches the page through shadow
 * roots, except the boundary events that go to each element entered or
 * left on their own (mouseenter, mouseleave, pointerenter, pointerleave);
 * a form's submit is composed exactly when the event it made has a
 * submitter (d_submit_event_new says whose rule that is). */
static bool host_composed(int kind, const char *type, const DEvent *event)
{
    static const char *const kUncomposed[] = {"mouseenter", "mouseleave", "pointerenter", "pointerleave"};
    if (kind == D_UI_NONE) return false;
    if (kind == D_UI_SUBMIT) return JS_IsObject(event->detail[U_RELATED]);
    for (size_t i = 0; i < sizeof(kUncomposed) / sizeof(kUncomposed[0]); i++)
        if (os64_streq(type, kUncomposed[i])) return false;
    return true;
}

/* A host event as os64_dom_event_t describes it: the UI event its kind
 * names, with the switch on, or the PageTransitionEvent; else an Event with
 * its mouse or key fields;
 * composed as host_composed says. */
static JSValue host_event(os64_dom_t *dom, JSContext *ctx, void *arg)
{
    const os64_dom_event_t *ev = arg;
    int kind = ui_kind_of(ev->kind);
    JSValue object;
    if (kind != D_UI_NONE && dom->ui_prototypes[kind] != NULL) object = ui_host_event(dom, ctx, ev, kind);
    else {
        bool page = ev->kind == OS64_DOM_EVENT_PAGE && dom->page_transition_prototype != NULL;
        object = d_event_new_at(dom, ctx, page ? dom->page_transition_prototype->value : JS_UNDEFINED, ev->type,
                                ev->bubbles, ev->cancelable, true, ev->at_us);
        if (page && !JS_IsException(object))
            ((DEvent *)JS_GetOpaque(object, dom->event_class))->page_transition = true;
        if (!JS_IsException(object) && !event_fields(dom, ctx, object, ev)) {
            JS_FreeValue(ctx, object);
            return JS_EXCEPTION;
        }
    }
    DEvent *event = JS_IsException(object) ? NULL : JS_GetOpaque(object, dom->event_class);
    if (event != NULL) event->composed = host_composed(kind, ev->type, event);
    return object;
}

/* A generated input event inside an already-open native packet task. */
int d_event_in_task(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *node,
                    const os64_dom_event_t *ev, bool *prevented, os64_js_outcome_t *out)
{
    *prevented = false;
    bool activate = ev->kind == OS64_DOM_EVENT_POINTER && os64_streq(ev->type, "click");
    if (!activate && !os64_dom_listens(dom, ev->type)) return 0;
    JSValue object = host_event(dom, ctx, (void *)ev);
    if (JS_IsException(object)) return -1;
    Dispatch d = {dom, ctx, object, JS_GetOpaque(object, dom->event_class), out, false, NULL, NULL, NULL, NULL, 0, -1, -1};
    d.event->native_activation = activate;
    int result = dispatch(&d, node);
    *prevented = d.event->canceled;
    JS_FreeValue(ctx, object);
    return result;
}

os64_js_status_t os64_dom_dispatch(os64_dom_t *dom, const os64_html_node_t *node,
                                   const os64_dom_event_t *ev, bool *prevented,
                                   os64_js_outcome_t *outcome)
{
    if (prevented != NULL) *prevented = false;
    if (outcome == NULL) return OS64_JS_BAD_ARGUMENT;
    os64_memset(outcome, 0, sizeof(*outcome));
    if (dom == NULL || ev == NULL || ev->type == NULL ||
        (node != NULL && !os64_html_owns_node(dom->document, node)) ||
        (ev->related != NULL && !os64_html_owns_node(dom->document, ev->related))) {
        outcome->status = OS64_JS_BAD_ARGUMENT;
        return outcome->status;
    }
    if (dom->closed) {
        outcome->status = OS64_JS_FAILED_RUNTIME;
        return outcome->status;
    }
    /* The readiness this dispatch makes comes first, and readystatechange
     * just before the event itself (document.c). */
    os64_js_outcome_t changed;
    os64_memset(&changed, 0, sizeof(changed));
    if (d_readiness_moved(dom, node, ev->type, &changed) && sticky(changed.status)) {
        *outcome = changed;
        return outcome->status;
    }
    /* A person's submit at a form: the form is being submitted (window.c's
     * submit's flag), so a submission its listener asks of it does nothing,
     * rather than send it a second time beside the person's. */
    bool submitting = node != NULL && node->kind == OS64_HTML_ELEMENT && node->ns == OS64_HTML_NS_HTML &&
        node->tag == OS64_HTML_TAG_FORM && os64_strcmp(ev->type, "submit") == 0;
    os64_dom_t *guard = submitting ? d_creation_owner(dom, node) : dom;
    struct DClicking self = {node, guard->submitting};
    if (submitting) guard->submitting = &self;
    /* While the window's load is dispatched, a document reopened and ended
     * inside it fires no load of its own (window.c, written_end). */
    bool window_load = node == NULL && os64_strcmp(ev->type, "load") == 0;
    bool loading = dom->window_loading;
    dom->window_loading = loading || window_load;
    /* The window's own focus and blur are plain Events, uncomposed, neither
     * bubbling nor cancelable, whatever kind the host named: Chrome 159's
     * answer in the top window and in frames (kit frames-f3/click, the c1
     * capture's T15 rows). An element's pair stays FocusEvent. */
    os64_dom_event_t window_focus;
    if (node == NULL && ev->kind == OS64_DOM_EVENT_FOCUS) {
        window_focus = *ev;
        window_focus.kind = OS64_DOM_EVENT_PLAIN;
        window_focus.bubbles = false;
        window_focus.cancelable = false;
        window_focus.related = NULL;
        ev = &window_focus;
    }
    if (os64_dom_listens(dom, ev->type))
        d_host_dispatch(dom, node, NULL, ev->type, host_event, (void *)ev, prevented, outcome);
    dom->window_loading = loading;
    if (submitting) guard->submitting = self.next;
    /* The window's load has run: the navigation timing entry is queued
     * (performance.c), unless the dispatch left the runtime stopping. */
    if (window_load && !sticky(outcome->status)) {
        os64_js_outcome_t queued;
        os64_memset(&queued, 0, sizeof(queued));
        d_performance_loaded(dom, &queued);
        d_outcome_fold(outcome, &queued);
    }
    if (changed.status != OS64_JS_OK) {
        d_outcome_fold(&changed, outcome);
        *outcome = changed;
    }
    return outcome->status;
}

/* Attributes are counted once per tree version: a walk of the connected
 * tree, shadow trees included, for on<type> names that are handlers on the
 * element holding them (attribute_holder). Listener and property counts
 * are kept as they change. */
os64_dom_handler_mask_t os64_dom_handler_attributes(const os64_html_document_t *doc)
{
    os64_dom_handler_mask_t mask = 0;
    const os64_html_node_t *root = doc != NULL ? doc->document : NULL;
    for (const os64_html_node_t *at = root; at != NULL; at = os64_html_shadow_including_next(root, at))
        if (handler_element(at))
            for (const os64_html_attr_t *attr = at->attrs; attr != NULL; attr = attr->next) {
                int kind = handler_kind(attr->name);
                if (kind >= 0 && kind < D_EVENT_COUNT && attribute_holder(at, kind)) mask |= HANDLER_BIT(kind);
            }
    return mask;
}

static os64_dom_handler_mask_t attribute_mask(os64_dom_t *dom)
{
    /* A worker's global has no content attributes to name a handler. */
    if (dom->document == NULL) return 0;
    uint64_t version = os64_html_version(dom->document);
    if (dom->attribute_scanned && dom->attribute_version == version) return dom->attribute_mask;
    os64_dom_handler_mask_t mask = os64_dom_handler_attributes(dom->document);
    // With the switch off the arc's types' attributes are no handlers.
    if (!dom->options.modern)
        for (int kind = D_EVENT_SCROLL; kind < D_EVENT_COUNT; kind++) mask &= ~HANDLER_BIT(kind);
    if (!attribute_on(dom, D_EVENT_UNLOAD)) mask &= ~HANDLER_BIT(D_EVENT_UNLOAD);
    dom->attribute_mask = mask;
    dom->attribute_version = version;
    dom->attribute_scanned = true;
    return mask;
}

os64_dom_handler_mask_t os64_dom_handler_bit(const char *type)
{
    int kind = type != NULL ? d_event_kind(type) : -1;
    return content_attribute(kind) ? HANDLER_BIT(kind) : 0;
}

static bool listens_kind(os64_dom_t *dom, int kind)
{
    if (dom->cluster)
        for (size_t i = 0; i < dom->cluster->count; ++i)
            if (dom->cluster->members[i]->listen_counts[kind]) return true;
    return dom->listen_counts[kind] != 0 || (attribute_mask(dom) & HANDLER_BIT(kind)) != 0;
}

/* A caller asks whether an event is worth making, and a legacy twin's
 * listener makes a trusted one worth making: it hears the event by that
 * name where nothing hears it by its own (THE LEGACY TYPES). So the answer
 * for a type with a twin is the twin's too, and no caller asks twice. */
bool d_event_listens(os64_dom_t *dom, int kind)
{
    if (dom == NULL || dom->closed) return false;
    int legacy = legacy_kind(kind);
    return listens_kind(dom, kind) || (legacy >= 0 && listens_kind(dom, legacy));
}

bool d_window_listens(os64_dom_t *dom, int kind)
{
    if (dom == NULL || dom->closed || kind < 0 || kind >= D_EVENT_COUNT) return false;
    if (dom->window != NULL)
        for (const DListener *l = dom->window->listeners; l != NULL; l = l->next)
            if (!l->removed && l->kind == kind &&
                (l->handler == D_LISTENER || l->handler == D_SLOT_FUNCTION || l->handler == D_SLOT_UNCOMPILED))
                return true;
    return (attribute_mask(dom) & HANDLER_BIT(kind)) != 0;
}

bool os64_dom_listens(os64_dom_t *dom, const char *type)
{
    if (dom == NULL || dom->closed || type == NULL) return false;
    int kind = d_event_kind(type);
    return kind < 0 || d_event_listens(dom, kind);
}

/* SCRIPT SURFACE. */

/* A plain target's entry, for an object of a class d_event_target
 * registered: its opaque, or what the class's resolver makes of it (only
 * when `make`). 1 with the entry, which is NULL for a resolver's target
 * that has none and was not to make one; 0 for any other value; -1 with an
 * exception pending. */
static int plain_entry(os64_dom_t *dom, JSContext *ctx, JSValueConst self, bool make, DValue **entry)
{
    if (!JS_IsObject(self)) return 0;
    JSClassID id = JS_GetClassID(self);
    for (unsigned i = 0; i < dom->target_class_count; i++) {
        if (dom->target_classes[i] != id) continue;
        if (dom->target_resolvers[i] != NULL) return dom->target_resolvers[i](dom, ctx, self, make, entry);
        *entry = JS_GetOpaque(self, id);
        return *entry != NULL ? 1 : 0;
    }
    return 0;
}

/* Window's listener record when `self` is a window of the binding's
 * cluster, by itself or its proxy, or is no object at all (a bare call);
 * else NULL. */
static DValue *window_entry(os64_dom_t *dom, JSValueConst self)
{
    if (JS_IsUndefined(self) || JS_IsNull(self) ||
        (JS_IsObject(self) && JS_VALUE_GET_PTR(self) == JS_VALUE_GET_PTR(dom->window->value)))
        return dom->window;
    if (dom->cluster && JS_IsObject(self))
        for (size_t i = 0; i < dom->cluster->count; ++i) {
            DValue *window = dom->cluster->members[i]->window;
            if (window && JS_VALUE_GET_PTR(self) == JS_VALUE_GET_PTR(window->value)) return window;
        }
    os64_dom_t *window = d_window_proxy_target(self);
    return d_same_cluster(dom, window) ? window->window : NULL;
}

/* Whether `self` is a receiver a handler of `holder` (H_*, the accessor's
 * magic) answers for: a window for window's, a shadow root for
 * ShadowRoot's, a node of the holder's kind or one inheriting it for a
 * node prototype's, anything for H_ANY (target_entry judges it). */
static bool holder_admits(os64_dom_t *dom, JSValueConst self, int holder)
{
    if (holder == H_ANY) return true;
    if (holder == H_WINDOW) return window_entry(dom, self) != NULL;
    DValue *entry = JS_GetOpaque(self, dom->node_class);
    const os64_html_node_t *node = entry != NULL ? entry->node : NULL;
    if (node == NULL) return false;
    if (holder == H_ROOT) return node->kind == OS64_HTML_FRAGMENT && os64_html_shadow_host(node) != NULL;
    for (int kind = d_node_kind(node); kind >= 0; kind = d_proto_parent(kind))
        if (kind == kHolderKinds[holder - H_NODE].kind) return true;
    return false;
}

/* The listener record of the target `self`: window's, a node's, or a plain
 * target's. A plain target whose entry is made on demand gets one only
 * when `make` (something is added to it, or it is dispatched at); else
 * *out is NULL when it has none, and there is nothing to read or remove.
 * 0, or -1 with an exception pending. */
static int target_entry(os64_dom_t *dom, JSContext *ctx, JSValueConst self, bool make, DValue **out)
{
    *out = window_entry(dom, self);
    if (*out != NULL) return 0;
    int found = plain_entry(dom, ctx, self, make, out);
    if (found != 0) return found > 0 ? 0 : -1;
    const os64_html_node_t *node = d_node(dom, ctx, self);
    if (node == NULL) return -1;
    *out = d_find(dom, node);
    if (*out != NULL) return 0;
    JS_ThrowTypeError(ctx, "Missing node wrapper");
    return -1;
}

static int listener_options(JSContext *ctx, int argc, JSValueConst *argv, bool *capture, bool *once)
{
    *capture = *once = false;
    if (argc < 3 || JS_IsUndefined(argv[2])) return 0;
    if (!JS_IsObject(argv[2])) {
        int flag = JS_ToBool(ctx, argv[2]);
        if (flag < 0) return -1;
        *capture = flag != 0;
        return 0;
    }
    const char *names[] = {"capture", "once"};
    bool *flags[] = {capture, once};
    for (int i = 0; i < 2; i++) {
        JSValue value = d_dictionary_get(ctx, argv[2], names[i]);
        if (JS_IsException(value)) return -1;
        int flag = JS_ToBool(ctx, value);
        JS_FreeValue(ctx, value);
        if (flag < 0) return -1;
        *flags[i] = flag != 0;
    }
    return 0;
}

enum { M_ADD, M_REMOVE, M_DISPATCH };

/* A plain target's listener-change hook (DValue.listeners_changed), after
 * a listener was added or removed or a handler set. */
static void listeners_changed(os64_dom_t *dom, DValue *entry)
{
    if (entry != NULL && entry->engine_held && entry->listeners_changed != NULL)
        entry->listeners_changed(dom->engine, entry);
}

/* Callable identity, not the inherited method or mutable prototype, names
 * a function callback's realm. Object listeners keep their registration binding. */
os64_dom_t *d_callback_owner(os64_dom_t *dom, JSContext *ctx, JSValueConst callback)
{
    if (!dom->cluster || !JS_IsFunction(ctx, callback)) return dom;
    JSContext *realm_ctx = JS_GetFunctionRealm(ctx, callback);
    if (realm_ctx == NULL) return NULL;
    os64_js_realm_t *realm = os64_js_query_realm_from_context(&dom->query, realm_ctx);
    for (size_t i = 0; i < dom->cluster->count; ++i)
        if (dom->cluster->members[i]->realm == realm) return dom->cluster->members[i];
    return dom;
}

static JSValue target_method_on(os64_dom_t *dom, JSContext *ctx, JSValueConst self, int argc,
                                JSValueConst *argv, int magic)
{
    os64_dom_t *registration = dom;
    DValue *entry;
    if (target_entry(dom, ctx, self, magic != M_REMOVE, &entry) < 0) return JS_EXCEPTION;
    if (entry != NULL) dom = entry->node ? d_owner(dom, entry->node) : entry->dom;
    if (entry == dom->window && !d_member_access(dom, ctx, false)) return JS_EXCEPTION;
    if (magic == M_DISPATCH) {
        if (argc < 1) return JS_ThrowTypeError(ctx, "dispatchEvent needs an event");
        DEvent *event = event_of(dom, ctx, argv[0]);
        if (event == NULL) return JS_EXCEPTION;
        if (event->dispatching || !event->initialized)
            return d_error(ctx, "InvalidStateError", "The event is already being dispatched or is not initialized");
        // A redispatched event stays cancelled: initEvent is the reset, and
        // a vetoed default action must not come back on the second try.
        event->trusted = false;
        int result = entry != dom->window && entry->node == NULL
            ? d_dispatch_plain(dom, ctx, argv[0], entry)
            : d_dispatch(dom, ctx, argv[0], entry == dom->window ? NULL : entry->node);
        return result < 0 ? JS_EXCEPTION : JS_NewBool(ctx, result != 0);
    }
    if (argc < 2) return JS_ThrowTypeError(ctx, "Listener methods need a type and a callback");
    bool tracked = d_settings(registration, listener);
    bool capture, once;
    DString type = {0};
    os64_js_callback_t captured = OS64_JS_CALLBACK_INIT;
    os64_js_realm_t *callback_entry = NULL;
    JSValue result = JS_UNDEFINED;
    if (tracked) {
        /* WebIDL argument order: type, nullable callback, then options. The
         * captured incumbent precedes getters on the options dictionary. */
        if (!d_string(dom, ctx, argv[0], &type)) return JS_EXCEPTION;
        bool present = !JS_IsNull(argv[1]) && !JS_IsUndefined(argv[1]);
        if (present && !JS_IsObject(argv[1])) {
            result = JS_ThrowTypeError(ctx, "A listener must be an object");
            goto done;
        }
        if (present && magic == M_ADD) {
            JSContext *associated = JS_GetObjectRealm(ctx, argv[1]);
            callback_entry = associated ? os64_js_query_realm_from_context(&dom->query, associated) : NULL;
            if (!callback_entry || os64_js_query_callback_capture(&dom->query, argv[1], &captured) != OS64_JS_OK) {
                result = d_error(ctx, "InvalidStateError", "Listener callback settings are unavailable");
                goto done;
            }
        }
        if (listener_options(ctx, argc, argv, &capture, &once) < 0) { result = JS_EXCEPTION; goto done; }
        if (!present) goto done;
        /* A listener that can never run is not added (d_capture_retired), so
         * a later remove finds nothing either; it is counted as a quiet act. */
        if (d_capture_retired(callback_entry, &captured)) {
            d_quiet_act(dom);
            goto done;
        }
    } else {
        if (JS_IsNull(argv[1]) || JS_IsUndefined(argv[1])) return JS_UNDEFINED;
        if (!JS_IsObject(argv[1])) return JS_ThrowTypeError(ctx, "A listener must be an object");
        if (listener_options(ctx, argc, argv, &capture, &once) < 0) return JS_EXCEPTION;
        if (!d_string(dom, ctx, argv[0], &type)) return JS_EXCEPTION;
    }
    /* Listener option getters and type conversion can adopt the target. */
    if (entry != NULL) dom = entry->node ? d_owner(dom, entry->node) : entry->dom;
    DListener *found = NULL;
    for (DListener *listener = entry != NULL ? entry->listeners : NULL; listener != NULL; listener = listener->next)
        if (listener->handler == D_LISTENER && !listener->removed && listener->capture == capture &&
            JS_VALUE_GET_PTR(listener->callback) == JS_VALUE_GET_PTR(argv[1]) &&
            os64_strcmp(listener->type, type.data) == 0) found = listener;
    if (magic == M_REMOVE) {
        if (found != NULL) remove_listener(dom, entry, found);
    } else if (found == NULL) {
        for (int kind = 0; entry == dom->window && kind < HANDLER_KINDS; kind++)
            if (window_reflecting(kind) && slot_attribute_pending(dom, ctx, entry, kind) < 0) {
                result = JS_EXCEPTION;
                goto done;
            }
        os64_dom_t *owner = d_callback_owner(registration, ctx, argv[1]);
        uint32_t script = owner ? d_callback_script(owner, ctx, argv[1]) : D_SCRIPT_FAILED;
        DListener *listener = script == D_SCRIPT_FAILED ? NULL : listener_new(dom, ctx, entry, type.data, false);
        if (listener == NULL) result = JS_EXCEPTION;
        else {
            listener->capture = capture;
            listener->once = once;
            if (captured.runtime) {
                set_callback_record(dom, listener, captured.value, &captured, callback_entry);
            } else set_callback(dom, listener, JS_DupValue(ctx, argv[1]));
            listener->script = script;
            listener->callback_owner = owner;
            count(dom, listener, 1);
        }
    }
    listeners_changed(dom, entry);
done:
    if (captured.runtime) {
        os64_js_outcome_t out;
        os64_js_callback_clear(dom->runtime, OS64_JS_ABI_ID, &captured, &out);
    }
    d_string_free(dom, &type);
    return result;
}

static JSValue target_method(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv,
                             int magic, JSValue *data)
{
    os64_dom_t *dom = d_callback(ctx, data, OS64_JS_ABI_ID);
    if (dom == NULL) return JS_EXCEPTION;
    return target_method_on(dom, ctx, self, argc, argv, magic);
}

/* on<type> for an element, the document, window or a plain target (a
 * MediaQueryList's or screen.orientation's onchange), refusing a receiver
 * its holder does not answer for (holder_admits). The body's
 * window-reflecting handlers are window's, whichever object is asked; a
 * body of a document with no window has none, reads null and ignores an
 * assignment. */
static JSValue handler_property(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv,
                                int magic, JSValue *data)
{
    os64_dom_t *dom = d_member_callback(ctx, self, &magic, data, OS64_JS_ABI_ID);
    if (dom == NULL) return JS_EXCEPTION;
    bool set = (magic & D_SET) != 0;
    int kind = magic & HANDLER_KIND_MASK;
    int holder = (magic & ~D_SET) >> HANDLER_HOLDER_SHIFT;
    if (!holder_admits(dom, self, holder))
        return d_throw_receiver(ctx, holder == H_WINDOW ? "Expected a Window"
                                     : holder == H_ROOT ? "Expected a ShadowRoot"
                                                        : kHolderKinds[holder - H_NODE].miss);
    // A plain target made on demand gets its entry for a handler set, and
    // reads null, or is set to nothing, without one.
    DValue *entry;
    if (target_entry(dom, ctx, self, set && argc > 0 && JS_IsObject(argv[0]), &entry) < 0) return JS_EXCEPTION;
    if (entry == NULL) return set ? JS_UNDEFINED : JS_NULL;
    dom = entry->node != NULL ? d_owner(dom, entry->node) : entry->dom;
    int target = entry != dom->window ? reflected(dom, entry->node, kind) : 0;
    if (target < 0) return set ? JS_UNDEFINED : JS_NULL;
    if (target > 0) entry = dom->window;
    if (entry == dom->window && !d_member_access(dom, ctx, false)) return JS_EXCEPTION;
    if (!set) {
        DListener *slot = slot_find(entry, kind_type(kind));
        if (slot == NULL) {
            if (slot_attribute_pending(dom, ctx, entry, kind) < 0) return JS_EXCEPTION;
            slot = slot_find(entry, kind_type(kind));
            if (slot == NULL) return JS_NULL;
        }
        JSValue value = slot_value(dom, ctx, entry, slot);
        if (JS_IsException(value)) {
            /* HTML reports a handler that fails to compile and answers null;
             * a runtime that must stop keeps its exception uncatchable. */
            if (!d_exception_catchable(ctx)) return JS_EXCEPTION;
            JSValue error = JS_GetException(ctx);
            d_report(dom, ctx, error);
            JS_FreeValue(ctx, error);
            return JS_NULL;
        }
        return value;
    }
    return handler_assign(dom, ctx, entry, kind_type(kind), kind, argc > 0 ? argv[0] : JS_UNDEFINED);
}

enum {
    E_TYPE, E_TARGET, E_CURRENT, E_PHASE, E_BUBBLES, E_CANCELABLE, E_PREVENTED,
    E_RETURN_VALUE, E_CANCEL_BUBBLE, E_TIME, E_TRUSTED, E_COMPOSED,
    E_PREVENT, E_STOP, E_STOP_NOW, E_INIT,
    /* CustomEvent's own. */
    E_DETAIL, E_INIT_CUSTOM
};

/* DOM's "initialize" an event, initEvent's and initCustomEvent's steps
 * after the dispatch check: its type (converted first, as WebIDL converts
 * the arguments in order), bubbles and cancelable, the stop-propagation,
 * stop-immediate and canceled flags cleared, isTrusted false (a host
 * event a page keeps and re-initializes is its own from then on), and no
 * target. -1 with an exception pending. Its two halves, the arguments
 * converted (event_init_read: the type, engine memory, the caller's to
 * free or hand to event_init_set) and the event changed, are for an init
 * with arguments of its own to convert between them, so a conversion that
 * throws leaves the event untouched. */
typedef struct { char *type; bool bubbles, cancelable; } DInit;

static int event_init_read(JSContext *ctx, int argc, JSValueConst *argv, const char *who, DInit *out)
{
    out->type = NULL;
    if (argc < 1) {
        JS_ThrowTypeError(ctx, "%s needs a type", who);
        return -1;
    }
    const char *type = JS_ToCString(ctx, argv[0]);
    if (type == NULL) return -1;
    char *copy = js_strdup(ctx, type);
    JS_FreeCString(ctx, type);
    if (copy == NULL) return -1;
    int bubbles = argc > 1 ? JS_ToBool(ctx, argv[1]) : 0;
    int cancelable = argc > 2 ? JS_ToBool(ctx, argv[2]) : 0;
    if (bubbles < 0 || cancelable < 0) { js_free(ctx, copy); return -1; }
    *out = (DInit){copy, bubbles != 0, cancelable != 0};
    return 0;
}

static void event_init_set(JSContext *ctx, DEvent *event, DInit *init)
{
    js_free(ctx, event->type);
    event->type = init->type;
    init->type = NULL;
    event->bubbles = init->bubbles;
    event->cancelable = init->cancelable;
    event->initialized = true;
    event->canceled = event->stop = event->stop_now = false;
    event->trusted = false;
    JS_FreeValue(ctx, event->target);
    event->target = JS_NULL;
}

static int event_init(JSContext *ctx, DEvent *event, int argc, JSValueConst *argv, const char *who)
{
    DInit init;
    if (event_init_read(ctx, argc, argv, who, &init) < 0) return -1;
    event_init_set(ctx, event, &init);
    return 0;
}

static JSValue event_member(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv,
                            int magic, JSValue *data)
{
    os64_dom_t *dom = d_callback(ctx, data, OS64_JS_ABI_ID);
    if (dom == NULL) return JS_EXCEPTION;
    DEvent *event = event_of(dom, ctx, self);
    if (event == NULL) return JS_EXCEPTION;
    bool set = (magic & D_SET) != 0;
    magic &= ~D_SET;
    if (set) {
        int flag = JS_ToBool(ctx, argc > 0 ? argv[0] : JS_UNDEFINED);
        if (flag < 0) return JS_EXCEPTION;
        if (magic == E_RETURN_VALUE && !flag) cancel(event);
        if (magic == E_CANCEL_BUBBLE && flag) event->stop = true;
        return JS_UNDEFINED;
    }
    switch (magic) {
    case E_TYPE: return JS_NewString(ctx, event->type);
    case E_TARGET: return JS_DupValue(ctx, event->target);
    case E_CURRENT: return JS_DupValue(ctx, event->current);
    case E_PHASE: return JS_NewInt32(ctx, event->phase);
    case E_BUBBLES: return JS_NewBool(ctx, event->bubbles);
    case E_CANCELABLE: return JS_NewBool(ctx, event->cancelable);
    case E_PREVENTED: return JS_NewBool(ctx, event->canceled);
    case E_RETURN_VALUE: return JS_NewBool(ctx, !event->canceled);
    case E_CANCEL_BUBBLE: return JS_NewBool(ctx, event->stop);
    case E_TIME: return JS_NewFloat64(ctx, event->time);
    case E_TRUSTED: return JS_NewBool(ctx, event->trusted);
    case E_COMPOSED: return JS_NewBool(ctx, event->composed);
    case E_PREVENT: cancel(event); return JS_UNDEFINED;
    case E_STOP: event->stop = true; return JS_UNDEFINED;
    case E_STOP_NOW: event->stop = event->stop_now = true; return JS_UNDEFINED;
    case E_INIT:
        if (event->dispatching) return JS_UNDEFINED;
        return event_init(ctx, event, argc, argv, "initEvent") < 0 ? JS_EXCEPTION : JS_UNDEFINED;
    case E_DETAIL: case E_INIT_CUSTOM:
        if (!event->custom) return JS_ThrowTypeError(ctx, "Expected a CustomEvent");
        if (magic == E_DETAIL) return JS_DupValue(ctx, event->custom_detail);
        /* DOM § 2.4: during a dispatch it does nothing, its arguments
         * converted all the same; detail's default is null. */
        if (event->dispatching) {
            if (argc < 1) return JS_ThrowTypeError(ctx, "initCustomEvent needs a type");
            const char *type = JS_ToCString(ctx, argv[0]);
            if (type == NULL) return JS_EXCEPTION;
            JS_FreeCString(ctx, type);
            return JS_UNDEFINED;
        }
        if (event_init(ctx, event, argc, argv, "initCustomEvent") < 0) return JS_EXCEPTION;
        JS_FreeValue(ctx, event->custom_detail);
        event->custom_detail = argc > 3 && !JS_IsUndefined(argv[3]) ? JS_DupValue(ctx, argv[3]) : JS_NULL;
        return JS_UNDEFINED;
    default: return JS_ThrowTypeError(ctx, "Unknown Event member");
    }
}

JSValue d_event_construct(os64_dom_t *dom, JSContext *ctx, int argc, JSValueConst *argv,
                          JSValueConst prototype)
{
    if (argc < 1) return JS_ThrowTypeError(ctx, "Event needs a type");
    /* The arguments convert in order: the type, then the init dictionary
     * (WebIDL § 3.2.17), whose primitive other than undefined and null is
     * a TypeError here for every Event interface; one with members of its
     * own reads them after. */
    const char *type = JS_ToCString(ctx, argv[0]);
    if (type == NULL) return JS_EXCEPTION;
    bool flags[3] = {false, false, false};
    int init = d_dictionary(ctx, argc, argv, 1);
    /* `composed` is read only where shadow trees are, which are what it
     * means anything to (SHADOW_DOM.md § 8). */
    int members = dom->options.shadow_trees ? 3 : 2;
    for (int i = 0; init > 0 && i < members; i++) {
        static const char *const names[] = {"bubbles", "cancelable", "composed"};
        JSValue value = d_dictionary_get(ctx, argv[1], names[i]);
        int flag = JS_IsException(value) ? -1 : JS_ToBool(ctx, value);
        JS_FreeValue(ctx, value);
        if (flag < 0) init = -1;
        else flags[i] = flag != 0;
    }
    if (init < 0) {
        JS_FreeCString(ctx, type);
        return JS_EXCEPTION;
    }
    JSValue object = d_event_new_proto(dom, ctx, prototype, type, flags[0], flags[1], false);
    JS_FreeCString(ctx, type);
    DEvent *event = JS_IsException(object) ? NULL : JS_GetOpaque(object, dom->event_class);
    if (event != NULL) event->composed = flags[2];
    return object;
}

/* DOCUMENT.CREATEEVENT (DOM § 4.5): the interface its argument names,
 * matched against DOM's table without regard to ASCII case, makes an event
 * that initEvent (or its interface's own init) must set up first. A name
 * not on the table is a NotSupportedError. A name on it is made as the
 * interface it names where this binding has that interface: Event,
 * CustomEvent, HashChangeEvent, MessageEvent, StorageEvent (where Web
 * storage's install made it), TransitionEvent (where Web Animations'
 * install made it), and the UI events (UIEvent, MouseEvent,
 * KeyboardEvent, FocusEvent, CompositionEvent). Every other name on the
 * table names an interface this browser has not built
 * (BeforeUnloadEvent, DragEvent, TextEvent and the device events), and
 * makes a plain Event, which is what every name made before
 * the table was read: createEvent followed by initEvent is how pages have
 * long made their events, and refusing a name would break them where today
 * they work (MODERN_WEB.md § P1-Da, as built, says how many). TouchEvent is the exception: DOM puts
 * it on the table only where the legacy touch APIs are exposed, which a
 * desktop browser does not do (WINDOW_DOCUMENT.md, `ontouchstart` (e)),
 * and a page that makes one has asked "is this a phone?". TransitionEvent
 * is on the table as other browsers have it, though DOM's does not list
 * it (AnimationEvent is on neither). With the Modern
 * Web switch off the argument is not read and every call makes a plain
 * Event, as before the arc. */
/* C_UI is a UI event, the table's `ui` naming which. */
enum { C_REFUSED, C_EVENT, C_CUSTOM, C_HASHCHANGE, C_MESSAGE, C_UNBUILT, C_UI, C_TRANSITION, C_STORAGE };

static int message_defaults(os64_dom_t *dom, JSContext *ctx, DEvent *event);
static void storage_defaults(JSContext *ctx, DEvent *event);
static int ui_defaults(os64_dom_t *dom, JSContext *ctx, DEvent *event, int kind);

static int creatable(const char *name, int *ui)
{
    static const struct { const char *name; int as, ui; } kTable[] = {
        {"beforeunloadevent", C_UNBUILT, 0}, {"compositionevent", C_UI, D_UI_COMPOSITION},
        {"customevent", C_CUSTOM, 0}, {"devicemotionevent", C_UNBUILT, 0},
        {"deviceorientationevent", C_UNBUILT, 0}, {"dragevent", C_UNBUILT, 0}, {"event", C_EVENT, 0},
        {"events", C_EVENT, 0}, {"focusevent", C_UI, D_UI_FOCUS}, {"hashchangeevent", C_HASHCHANGE, 0},
        {"htmlevents", C_EVENT, 0}, {"keyboardevent", C_UI, D_UI_KEYBOARD}, {"messageevent", C_MESSAGE, 0},
        {"mouseevent", C_UI, D_UI_MOUSE}, {"mouseevents", C_UI, D_UI_MOUSE}, {"storageevent", C_STORAGE, 0},
        {"svgevents", C_EVENT, 0}, {"textevent", C_UNBUILT, 0}, {"touchevent", C_REFUSED, 0},
        {"transitionevent", C_TRANSITION, 0}, {"uievent", C_UI, D_UI_EVENT}, {"uievents", C_UI, D_UI_EVENT},
    };
    for (size_t i = 0; i < sizeof(kTable) / sizeof(kTable[0]); i++) {
        const char *a = name, *b = kTable[i].name;
        while (*a != '\0' && *b != '\0' && (*a >= 'A' && *a <= 'Z' ? *a + ('a' - 'A') : *a) == *b) { a++; b++; }
        if (*a == '\0' && *b == '\0') {
            *ui = kTable[i].ui;
            return kTable[i].as;
        }
    }
    return C_REFUSED;
}

/* `ctx` is the realm the event is made in, `own` the member's own, where
 * what the name's checks throw is made (as Chrome 159 makes them). */
static JSValue create_event(os64_dom_t *dom, JSContext *own, JSContext *ctx, int argc, JSValueConst *argv)
{
    int as = C_EVENT, ui = D_UI_NONE;
    if (dom->options.modern) {
        if (argc < 1) return JS_ThrowTypeError(own, "createEvent needs an interface's name");
        DString name = {0};
        if (!d_string(dom, own, argv[0], &name)) return JS_EXCEPTION;
        /* d_string makes a NUL U+FFFD, which no name on the table holds. */
        as = creatable(name.data, &ui);
        d_string_free(dom, &name);
        if (as == C_REFUSED) return d_error(own, "NotSupportedError", "createEvent does not know that interface");
    }
    if (as == C_UI && dom->ui_prototypes[ui] != NULL) {
        JSValue object = d_event_new_proto(dom, ctx, dom->ui_prototypes[ui]->value, "", false, false, false);
        if (JS_IsException(object)) return object;
        DEvent *event = JS_GetOpaque(object, dom->event_class);
        event->initialized = false;
        if (ui_defaults(dom, ctx, event, ui) < 0) {
            JS_FreeValue(ctx, object);
            return JS_EXCEPTION;
        }
        return object;
    }
    JSValueConst prototype = as == C_CUSTOM && dom->custom_prototype != NULL ? dom->custom_prototype->value
                           : as == C_HASHCHANGE && dom->hashchange_prototype != NULL ? dom->hashchange_prototype->value
                           : as == C_MESSAGE && dom->message_prototype != NULL ? dom->message_prototype->value
                           : as == C_STORAGE && dom->storage_event_prototype != NULL
                               ? dom->storage_event_prototype->value
                           : as == C_TRANSITION && dom->wa_transition_event_prototype != NULL
                               ? dom->wa_transition_event_prototype->value
                           : JS_UNDEFINED;
    JSValue object = d_event_new_proto(dom, ctx, prototype, "", false, false, false);
    if (JS_IsException(object)) return object;
    DEvent *event = JS_GetOpaque(object, dom->event_class);
    event->initialized = false;
    event->custom = as == C_CUSTOM;
    if (as == C_TRANSITION && dom->wa_transition_event_prototype != NULL &&
        d_css_event_set(dom, ctx, object, D_CSS_EVENT_TRANSITION, "", 0, 0, "", 0) < 0) {
        JS_FreeValue(ctx, object);
        return JS_EXCEPTION;
    }
    if (as == C_MESSAGE && dom->message_prototype != NULL && message_defaults(dom, ctx, event) < 0) {
        JS_FreeValue(ctx, object);
        return JS_EXCEPTION;
    }
    if (as == C_STORAGE && dom->storage_event_prototype != NULL) storage_defaults(ctx, event);
    /* HashChangeEvent's members are its own data properties, as its
     * constructor makes them (window.c), here their defaults. */
    if (as == C_HASHCHANGE) {
        static const char *const kURLs[] = {"newURL", "oldURL"};
        for (int i = 0; i < 2; i++)
            if (JS_DefinePropertyValueStr(ctx, object, kURLs[i], JS_NewString(ctx, ""),
                                          JS_PROP_ENUMERABLE | JS_PROP_CONFIGURABLE) < 0) {
                JS_FreeValue(ctx, object);
                return JS_EXCEPTION;
            }
    }
    return object;
}

static JSValue event_construct(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv,
                               int magic, JSValue *data)
{
    os64_dom_t *dom = d_callback(ctx, data, OS64_JS_ABI_ID);
    if (dom == NULL) return JS_EXCEPTION;
    if (magic == 1) {
        /* createEvent makes the event in its document's realm (DOM's "this's
         * relevant realm"), whichever window's Document.prototype the
         * member was taken from: the binding the document was made in
         * (d_creation_owner, as d_wrap reads it). What it throws is made in
         * the member's own realm. */
        const os64_html_node_t *document = d_node(dom, ctx, self);
        if (document == NULL) return JS_EXCEPTION;
        if (document->kind != OS64_HTML_DOCUMENT) return d_throw_receiver(ctx, "Expected a document");
        if (dom->cluster != NULL && os64_html_node_creation_realm(document) >= dom->cluster->count)
            return d_error(ctx, "InvalidStateError", "Node creation realm is unavailable");
        os64_dom_t *owner = d_creation_owner(dom, document);
        return create_event(owner, ctx, d_receiver_realm(owner, ctx), argc, argv);
    }
    return d_event_construct(dom, ctx, argc, argv, JS_UNDEFINED);
}

static int define_constants(JSContext *ctx, JSValueConst target)
{
    const char *names[] = {"NONE", "CAPTURING_PHASE", "AT_TARGET", "BUBBLING_PHASE"};
    for (int i = 0; i < 4; i++)
        if (JS_DefinePropertyValueStr(ctx, target, names[i], JS_NewInt32(ctx, i), 0) < 0) return -1;
    return 0;
}

/* isTrusted's getter, made by d_accessor on an object of its own so it is
 * named and called as every attribute's is, then taken off it: events hold
 * it themselves (d_event_new_at), and Event.prototype does not. */
static int trusted_getter(os64_dom_t *dom, JSContext *ctx)
{
    JSValue holder = JS_NewObject(ctx);
    if (JS_IsException(holder)) return -1;
    JSValue get = JS_UNDEFINED;
    if (d_accessor(dom, ctx, holder, "isTrusted", event_member, E_TRUSTED, false) >= 0) {
        JSPropertyDescriptor descriptor;
        JSAtom name = JS_NewAtom(ctx, "isTrusted");
        if (name != JS_ATOM_NULL && JS_GetOwnProperty(ctx, &descriptor, holder, name) == 1) {
            get = descriptor.getter;
            JS_FreeValue(ctx, descriptor.setter);
            JS_FreeValue(ctx, descriptor.value);
        }
        JS_FreeAtom(ctx, name);
    }
    JS_FreeValue(ctx, holder);
    if (!JS_IsFunction(ctx, get)) {
        JS_FreeValue(ctx, get);
        return -1;
    }
    dom->event_trusted_get = d_retain(dom, ctx, get);
    return dom->event_trusted_get == NULL ? -1 : 0;
}

/* The handlers of `runs` (THE RUNS) on each of `holders`, run by run and
 * kind by kind, so every holder lists them in that order; a kind only
 * while handler_on says it is a handler. */
static int handler_set(os64_dom_t *dom, JSContext *ctx, const HandlerRun *runs, size_t run_count,
                       const JSValueConst *holders, size_t count)
{
    for (size_t r = 0; r < run_count; r++)
        for (size_t k = 0; k < runs[r].count; k++) {
            int kind = runs[r].kinds[k];
            if (!handler_on(dom, kind)) continue;
            for (size_t i = 0; i < count; i++)
                if (d_event_handler(dom, ctx, holders[i], kind) < 0) return -1;
        }
    return 0;
}

int d_event_document_install(os64_dom_t *dom, JSContext *ctx)
{
    JSValueConst document = dom->prototypes[D_PROTO_DOCUMENT]->value;
    return handler_set(dom, ctx, kDocumentRuns, sizeof(kDocumentRuns) / sizeof(kDocumentRuns[0]), &document, 1);
}

int d_event_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global)
{
    dom->event_class = os64_js_class_id(&event_slot);
    const JSClassDef definition = {.class_name = "Event", .finalizer = event_finalizer, .gc_mark = event_mark};
    if (!JS_IsRegisteredClass(dom->engine, dom->event_class) && JS_NewClass(dom->engine, dom->event_class, &definition) < 0) return -1;
    JSValue prototype = JS_NewObject(ctx);
    if (JS_IsException(prototype)) return -1;
    static const struct { const char *name; int magic; bool writable; } members[] = {
        {"type", E_TYPE, false}, {"target", E_TARGET, false}, {"srcElement", E_TARGET, false},
        {"currentTarget", E_CURRENT, false}, {"eventPhase", E_PHASE, false},
        {"bubbles", E_BUBBLES, false}, {"cancelable", E_CANCELABLE, false},
        {"defaultPrevented", E_PREVENTED, false}, {"returnValue", E_RETURN_VALUE, true},
        {"cancelBubble", E_CANCEL_BUBBLE, true}, {"timeStamp", E_TIME, false}
    };
    static const struct { const char *name; int magic, argc; } methods[] = {
        {"preventDefault", E_PREVENT, 0}, {"stopPropagation", E_STOP, 0},
        {"stopImmediatePropagation", E_STOP_NOW, 0}, {"initEvent", E_INIT, 1}
    };
    int result = define_constants(ctx, prototype);
    for (size_t i = 0; result >= 0 && i < sizeof(members) / sizeof(members[0]); i++)
        result = d_accessor(dom, ctx, prototype, members[i].name, event_member, members[i].magic, members[i].writable);
    for (size_t i = 0; result >= 0 && i < sizeof(methods) / sizeof(methods[0]); i++)
        result = d_method(dom, ctx, prototype, methods[i].name, event_member, methods[i].argc, methods[i].magic);
    if (result >= 0) result = trusted_getter(dom, ctx);
    JSValue constructor = result >= 0 ? JS_NewCFunctionDataOwnRealm(ctx, event_construct, 1, 0, 1, &dom->anchor->value)
                                      : JS_EXCEPTION;
    if (!JS_IsException(constructor) && d_function_name(ctx, constructor, "", "Event") < 0) {
        JS_FreeValue(ctx, constructor);
        constructor = JS_EXCEPTION;
    }
    if (JS_IsException(constructor)) {
        JS_FreeValue(ctx, prototype);
        return -1;
    }
    JS_SetConstructorBit(ctx, constructor, true);
    bool linked = define_constants(ctx, constructor) >= 0 &&
        JS_DefinePropertyValueStr(ctx, constructor, "prototype", JS_DupValue(ctx, prototype), 0) >= 0 &&
        JS_DefinePropertyValueStr(ctx, prototype, "constructor", JS_DupValue(ctx, constructor),
                                  JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE) >= 0;
    /* The global's definition takes the constructor's reference either way. */
    if (!linked) JS_FreeValue(ctx, constructor);
    else linked = JS_DefinePropertyValueStr(ctx, global, "Event", constructor,
                                            JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE) >= 0;
    if (!linked) {
        JS_FreeValue(ctx, prototype);
        return -1;
    }
    JS_SetClassProto(ctx, dom->event_class, prototype);
    /* The intrinsic Function constructor, taken before any page script can
     * replace the global, is what checks a handler body on its own. */
    JSValue function = JS_GetPropertyStr(ctx, global, "Function");
    dom->function_ctor = d_retain(dom, ctx, function);
    if (dom->function_ctor == NULL) return -1;
    dom->window = d_retain(dom, ctx, JS_DupValue(ctx, global));
    if (dom->window == NULL) return -1;
    dom->own_context = ctx;
    JSValue invoker = JS_NewCFunctionData(ctx, invoke, 2, 0, 1, &dom->anchor->value);
    dom->invoke = d_retain(dom, ctx, invoker);
    if (dom->invoke == NULL) return -1;
    /* EVENTTARGET.PROTOTYPE (DOM § 2.7) holds the listener methods once,
     * and every target inherits them: Node.prototype, each plain target's
     * prototype (d_event_target), and the global through Window.prototype
     * (HTML § 7.2), with WindowProperties between them (window_names.inc).
     * Private Windows also use immutable prototype links along that chain
     * (d_global_prototype). The methods tell the target by
     * `this`, the global's included when a bare call gives none. */
    dom->event_target_prototype = d_retain(dom, ctx, d_global_prototype(dom, ctx, JS_UNDEFINED));
    if (dom->event_target_prototype == NULL) return -1;
    JSValueConst target = dom->event_target_prototype->value;
    static const struct { const char *name; int magic, argc; } targets[] = {
        {"addEventListener", M_ADD, 2}, {"removeEventListener", M_REMOVE, 2}, {"dispatchEvent", M_DISPATCH, 1}
    };
    for (size_t i = 0; i < sizeof(targets) / sizeof(targets[0]); i++)
        if (d_method(dom, ctx, target, targets[i].name, target_method, targets[i].argc, targets[i].magic) < 0)
            return -1;
    /* A worker's global has no WindowProperties, no nodes and no
     * GlobalEventHandlers: it inherits EventTarget.prototype, with
     * WorkerGlobalScope's levels between them (worker.c). */
    if (d_is_worker(dom)) return JS_SetPrototype(ctx, global, target) < 0 ? -1 : 0;
    dom->window_prototype = d_retain(dom, ctx, d_window_named_prototype(dom, ctx, target));
    if (dom->window_prototype == NULL ||
        JS_SetPrototype(ctx, dom->prototypes[D_PROTO_NODE]->value, target) < 0 ||
        JS_SetPrototype(ctx, global, dom->window_prototype->value) < 0)
        return -1;
    /* Each holder's runs (THE RUNS); Document's are
     * d_event_document_install's. */
    JSValueConst elements[] = {dom->prototypes[D_PROTO_HTML_ELEMENT]->value, dom->prototypes[D_PROTO_SVG]->value,
                               dom->prototypes[D_PROTO_MATHML]->value};
    JSValueConst bodies[] = {dom->prototypes[D_PROTO_BODY]->value, dom->prototypes[D_PROTO_FRAMESET]->value};
    JSValueConst media = dom->prototypes[D_PROTO_MEDIA]->value, video = dom->prototypes[D_PROTO_VIDEO]->value;
    if (handler_set(dom, ctx, kElementRuns, sizeof(kElementRuns) / sizeof(kElementRuns[0]), elements,
                    sizeof(elements) / sizeof(elements[0])) < 0 ||
        handler_set(dom, ctx, kWindowRuns, sizeof(kWindowRuns) / sizeof(kWindowRuns[0]), &global, 1) < 0 ||
        handler_set(dom, ctx, kBodyRuns, sizeof(kBodyRuns) / sizeof(kBodyRuns[0]), bodies,
                    sizeof(bodies) / sizeof(bodies[0])) < 0 ||
        handler_set(dom, ctx, kMediaRuns, sizeof(kMediaRuns) / sizeof(kMediaRuns[0]), &media, 1) < 0 ||
        handler_set(dom, ctx, kVideoRuns, sizeof(kVideoRuns) / sizeof(kVideoRuns[0]), &video, 1) < 0)
        return -1;
    return d_method(dom, ctx, dom->prototypes[D_PROTO_DOCUMENT]->value, "createEvent", event_construct, 1, 1);
}

/* CUSTOMEVENT (DOM § 2.4): an Event that carries a detail, null by
 * default. Its state is the Event's own record, so dispatch needs nothing
 * new. `new CustomEvent(type, {detail})` reads EventInit's members, then
 * detail; the detail is whatever value the page gave, held by the event
 * and traced with it. A Modern Web row. */
static JSValue custom_constructor(JSContext *ctx, JSValueConst new_target, int argc, JSValueConst *argv)
{
    os64_dom_t *dom = d_binding(ctx);
    if (dom == NULL) return JS_EXCEPTION;
    JSValue prototype = JS_GetPropertyStr(ctx, new_target, "prototype");
    if (JS_IsException(prototype)) return prototype;
    JSValue object = d_event_construct(dom, ctx, argc, argv,
                                       JS_IsObject(prototype) ? (JSValueConst)prototype : dom->custom_prototype->value);
    JS_FreeValue(ctx, prototype);
    if (JS_IsException(object)) return object;
    JSValue detail = argc > 1 && JS_IsObject(argv[1]) ? d_dictionary_get(ctx, argv[1], "detail") : JS_UNDEFINED;
    if (JS_IsException(detail)) {
        JS_FreeValue(ctx, object);
        return detail;
    }
    DEvent *event = JS_GetOpaque(object, dom->event_class);
    event->custom = true;
    event->custom_detail = JS_IsUndefined(detail) ? JS_NULL : detail;
    return object;
}

int d_custom_event_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global)
{
    JSValue event_prototype = JS_GetClassProto(ctx, dom->event_class);
    dom->custom_prototype = d_retain(dom, ctx, JS_NewObjectProto(ctx, event_prototype));
    JS_FreeValue(ctx, event_prototype);
    if (dom->custom_prototype == NULL) return -1;
    JSValueConst prototype = dom->custom_prototype->value;
    if (d_accessor(dom, ctx, prototype, "detail", event_member, E_DETAIL, false) < 0 ||
        d_method(dom, ctx, prototype, "initCustomEvent", event_member, 1, E_INIT_CUSTOM) < 0)
        return -1;
    JSValue event_interface = JS_GetPropertyStr(ctx, global, "Event");
    if (JS_IsException(event_interface)) return -1;
    JSValue interface = d_interface_new(ctx, "CustomEvent", 1, custom_constructor, prototype, event_interface);
    JS_FreeValue(ctx, event_interface);
    if (JS_IsException(interface)) return -1;
    return JS_DefinePropertyValueStr(ctx, global, "CustomEvent", interface, JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE);
}

/* Whether step i of the event's path is a closed shadow root, DOM's
 * root-of-closed-tree. */
static bool closed_root_step(const DEvent *event, uint32_t i)
{
    const os64_html_node_t *node = i < event->path_count ? event->path_nodes[i] : NULL;
    return os64_html_shadow_host(node) != NULL && (node->shadow & OS64_HTML_SHADOW_CLOSED) != 0;
}

/* Whether step i is DOM's slot-in-closed-tree (path_walk). */
static bool closed_slot_step(const DEvent *event, uint32_t i)
{
    return i < event->path_count && event->path_closed_slots != NULL && event->path_closed_slots[i];
}

/* composedPath() (DOM § 2.9): the path the dispatch walks, innermost first,
 * the window last when the path ends there; a new empty array outside a
 * dispatch. The path's nodes are as the dispatch found them, whatever its
 * listeners have moved since. A closed shadow tree's nodes are left out
 * for a listener outside it, as § 2.9 counts it: a level for each closed
 * root between a step and the current one, less one for each slot in a
 * closed tree that an assigned node on the path climbed to, a step kept
 * only at the current one's level or shallower. */
static JSValue composed_path(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv, int magic,
                             JSValue *data)
{
    (void)argc; (void)argv; (void)magic;
    os64_dom_t *dom = d_callback(ctx, data, OS64_JS_ABI_ID);
    if (dom == NULL) return JS_EXCEPTION;
    DEvent *event = event_of(dom, ctx, self);
    if (event == NULL) return JS_EXCEPTION;
    JSValue array = JS_NewArray(ctx);
    if (JS_IsException(array) || !event->dispatching) return array;
    uint32_t at = 0;
    int status = 0;
    /* A target that is no node is its path alone. */
    if (event->path_count == 0 && !event->path_window)
        return JS_DefinePropertyValueUint32(ctx, array, at, JS_DupValue(ctx, event->target), JS_PROP_C_W_E) < 0
            ? JS_EXCEPTION : array;
    uint32_t steps = event->path_count + (event->path_window ? 1 : 0), current = event->path_at;
    int64_t level = 0;
    for (uint32_t i = steps; i > current; i--) {
        if (closed_root_step(event, i - 1)) level++;
        if (closed_slot_step(event, i - 1)) level--;
    }
    if (closed_root_step(event, current)) level++;
    bool *keep = d_alloc(dom, steps * sizeof(bool));
    if (keep == NULL) {
        JS_FreeValue(ctx, array);
        return d_error(ctx, "QuotaExceededError", "DOM event path quota exceeded");
    }
    keep[current] = true;
    int64_t now = level, most = level;
    for (uint32_t i = current; i > 0; i--) {
        if (closed_root_step(event, i - 1)) now++;
        keep[i - 1] = now <= most;
        if (closed_slot_step(event, i - 1)) {
            now--;
            if (now < most) most = now;
        }
    }
    now = most = level;
    for (uint32_t i = current + 1; i < steps; i++) {
        if (closed_slot_step(event, i)) now++;
        keep[i] = now <= most;
        if (closed_root_step(event, i)) {
            now--;
            if (now < most) most = now;
        }
    }
    for (uint32_t i = 0; status >= 0 && i < steps; i++) {
        if (!keep[i]) continue;
        JSValue value = i < event->path_count ? d_wrap(dom, ctx, event->path_nodes[i])
                                              : d_window_identity(dom, ctx);
        status = JS_IsException(value) ? -1 : JS_DefinePropertyValueUint32(ctx, array, at++, value, JS_PROP_C_W_E);
    }
    d_free(dom, keep);
    if (status < 0) {
        JS_FreeValue(ctx, array);
        return JS_EXCEPTION;
    }
    return array;
}

/* The Modern Web table's row for Event's own members (modern.c); a member
 * of Event's prototype and none of window's. */
int d_event_composed_install(os64_dom_t *dom, JSContext *ctx)
{
    JSValue prototype = JS_GetClassProto(ctx, dom->event_class);
    int status = d_accessor(dom, ctx, prototype, "composed", event_member, E_COMPOSED, false);
    JS_FreeValue(ctx, prototype);
    return status;
}

int d_event_path_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global)
{
    (void)global;
    JSValue prototype = JS_GetClassProto(ctx, dom->event_class);
    int status = d_method(dom, ctx, prototype, "composedPath", composed_path, 0, 0);
    JS_FreeValue(ctx, prototype);
    return status;
}

int d_event_target(os64_dom_t *dom, JSContext *ctx, JSValueConst prototype, JSClassID class_id,
                   int (*resolve)(os64_dom_t *dom, JSContext *ctx, JSValueConst self, bool make,
                                  DValue **entry))
{
    bool known = false;
    for (unsigned i = 0; i < dom->target_class_count; i++) known = known || dom->target_classes[i] == class_id;
    if (!known) {
        if (dom->target_class_count == sizeof(dom->target_classes) / sizeof(dom->target_classes[0])) {
            JS_ThrowInternalError(ctx, "Too many kinds of plain event target");
            return -1;
        }
        dom->target_resolvers[dom->target_class_count] = resolve;
        dom->target_classes[dom->target_class_count++] = class_id;
    }
    /* The methods are EventTarget.prototype's: a prototype whose chain
     * reaches it already (Attr's, through Node's) is left as it is, and one
     * that inherits Object.prototype directly inherits EventTarget.prototype
     * instead, as every plain target's interface does. */
    if (dom->event_target_prototype == NULL) {
        JS_ThrowInternalError(ctx, "A plain event target installed before EventTarget.prototype");
        return -1;
    }
    JSValueConst target = dom->event_target_prototype->value;
    /* `new EventTarget()`'s own class: its prototype is EventTarget's. */
    if (JS_VALUE_GET_PTR(prototype) == JS_VALUE_GET_PTR(target)) return 0;
    JSValue object = JS_GetPrototype(ctx, target);      /* Object.prototype */
    if (JS_IsException(object)) return -1;
    JSValue at = JS_DupValue(ctx, prototype);
    bool reached = false, plain = false;
    for (int depth = 0; !reached && JS_IsObject(at) && depth < 32; depth++) {
        JSValue next = JS_GetPrototype(ctx, at);
        if (JS_IsException(next)) {
            JS_FreeValue(ctx, at);
            JS_FreeValue(ctx, object);
            return -1;
        }
        reached = JS_IsObject(next) && JS_VALUE_GET_PTR(next) == JS_VALUE_GET_PTR(target);
        if (depth == 0) plain = JS_IsObject(next) && JS_VALUE_GET_PTR(next) == JS_VALUE_GET_PTR(object);
        JS_FreeValue(ctx, at);
        at = next;
    }
    JS_FreeValue(ctx, at);
    JS_FreeValue(ctx, object);
    if (reached) return 0;
    if (!plain) {
        JS_ThrowInternalError(ctx, "A plain event target's prototype inherits neither Object nor EventTarget");
        return -1;
    }
    return JS_SetPrototype(ctx, prototype, target) < 0 ? -1 : 0;
}

JSValue d_listener_change(os64_dom_t *dom, JSContext *ctx, JSValueConst self, JSValueConst callback,
                          bool add)
{
    /* The legacy addListener(callback): addEventListener("change", callback),
     * a null callback doing nothing (CSSOM View § MediaQueryList). */
    if (JS_IsNull(callback) || JS_IsUndefined(callback)) return JS_UNDEFINED;
    JSValue type = JS_NewString(ctx, "change");
    if (JS_IsException(type)) return type;
    JSValueConst args[2] = {type, callback};
    JSValue result = target_method_on(dom, ctx, self, 2, args, add ? M_ADD : M_REMOVE);
    JS_FreeValue(ctx, type);
    return result;
}

/* The holder (H_*) a handler on `prototype` answers for. */
static int holder_of(os64_dom_t *dom, JSContext *ctx, JSValueConst prototype)
{
    const void *at = JS_VALUE_GET_PTR(prototype);
    JSValue global = JS_GetGlobalObject(ctx);
    bool window = JS_VALUE_GET_PTR(global) == at;
    JS_FreeValue(ctx, global);
    if (window) return H_WINDOW;
    if (dom->shadow_root_proto != NULL && JS_VALUE_GET_PTR(dom->shadow_root_proto->value) == at) return H_ROOT;
    for (size_t i = 0; i < sizeof(kHolderKinds) / sizeof(kHolderKinds[0]); i++)
        if (JS_VALUE_GET_PTR(dom->prototypes[kHolderKinds[i].kind]->value) == at) return H_NODE + (int)i;
    return H_ANY;
}

int d_event_handler(os64_dom_t *dom, JSContext *ctx, JSValueConst prototype, int kind)
{
    char name[D_HANDLER_NAME];
    handler_name(kind, name);
    int holder = holder_of(dom, ctx, prototype);
    return d_accessor(dom, ctx, prototype, name, handler_property, kind | holder << HANDLER_HOLDER_SHIFT, true);
}

/* A PLAIN TARGET'S ENTRY IN THE OBJECT (internal.h, A PLAIN EVENT TARGET).
 * A plain target a page makes as often as it
 * likes (an AbortSignal, an XMLHttpRequest) cannot be a registry entry,
 * which holds its object until drain: its record lives in the object's own
 * state instead, and its listeners' callbacks go with the object. The
 * dispatch, the listener records and the methods are the same ones. */

void d_event_target_init(os64_dom_t *dom, DValue *entry, JSValueConst object)
{
    os64_memset(entry, 0, sizeof(*entry));
    entry->value = (JSValue)object;
    entry->dom = dom;
    entry->engine_held = true;
}

void d_event_target_mark(JSRuntime *rt, const DValue *entry, JS_MarkFunc *mark)
{
    for (const DListener *listener = entry->listeners; listener != NULL; listener = listener->next)
        JS_MarkValue(rt, listener->callback, mark);
}

void d_event_target_finalize(JSRuntime *rt, DValue *entry)
{
    if (entry->dom == NULL) return;
    for (DListener *listener = entry->listeners; listener != NULL; listener = listener->next) {
        if (listener->captured.runtime) {
            os64_js_outcome_t out;
            os64_js_callback_clear(entry->dom->runtime, OS64_JS_ABI_ID, &listener->captured, &out);
        } else JS_FreeValueRT(rt, listener->callback);
        listener->callback = JS_UNDEFINED;
    }
    d_event_free(entry->dom, entry);
    d_more_free(entry->dom, entry);
    entry->dom = NULL;
}

/* on<type> for a plain target, for any type: data[1] is the type. */
static JSValue named_handler_property(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv,
                                      int magic, JSValue *data)
{
    os64_dom_t *dom = d_callback(ctx, data, OS64_JS_ABI_ID);
    if (dom == NULL) return JS_EXCEPTION;
    bool set = (magic & D_SET) != 0;
    /* As handler_property: an entry made on demand is made for a handler
     * set, and its absence reads null. */
    DValue *entry = NULL;
    int found = plain_entry(dom, ctx, self, set && argc > 0 && JS_IsObject(argv[0]), &entry);
    if (found < 0) return JS_EXCEPTION;
    if (found == 0) return JS_ThrowTypeError(ctx, "Expected an event target");
    if (entry == NULL) return set ? JS_UNDEFINED : JS_NULL;
    const char *type = JS_ToCString(ctx, data[1]);
    if (type == NULL) return JS_EXCEPTION;
    JSValue result = JS_UNDEFINED;
    DListener *slot = slot_find(entry, type);
    if ((magic & D_SET) == 0) {
        result = slot != NULL && slot->handler == D_SLOT_FUNCTION ? JS_DupValue(ctx, slot->callback) : JS_NULL;
    } else result = handler_assign(entry->dom, ctx, entry, type, -1, argc > 0 ? argv[0] : JS_UNDEFINED);
    JS_FreeCString(ctx, type);
    return result;
}

int d_event_handler_named(os64_dom_t *dom, JSContext *ctx, JSValueConst prototype, const char *type)
{
    char name[48] = "on";
    os64_strcopy(name + 2, sizeof(name) - 2, type);
    JSValue data[2] = {JS_DupValue(ctx, dom->anchor->value), JS_NewString(ctx, type)};
    JSAtom atom = JS_IsException(data[1]) ? JS_ATOM_NULL : JS_NewAtom(ctx, name);
    JSValue get = atom == JS_ATOM_NULL ? JS_EXCEPTION
                                       : JS_NewCFunctionDataOwnRealm(ctx, named_handler_property, 0, 0, 2, data);
    JSValue set = JS_IsException(get) ? JS_EXCEPTION
                                      : JS_NewCFunctionDataOwnRealm(ctx, named_handler_property, 1, D_SET, 2, data);
    JS_FreeValue(ctx, data[0]);
    JS_FreeValue(ctx, data[1]);
    if (!JS_IsException(set) &&
        (d_function_name(ctx, get, "get ", name) < 0 || d_function_name(ctx, set, "set ", name) < 0)) {
        JS_FreeValue(ctx, set);
        set = JS_EXCEPTION;
    }
    if (JS_IsException(set)) {
        JS_FreeValue(ctx, get);
        if (atom != JS_ATOM_NULL) JS_FreeAtom(ctx, atom);
        return -1;
    }
    int result = JS_DefinePropertyGetSet(ctx, prototype, atom, get, set, JS_PROP_CONFIGURABLE | JS_PROP_ENUMERABLE);
    JS_FreeAtom(ctx, atom);
    return result;
}


/* Drain: every listener's callback goes with the registry. Records stay, as
 * native storage, until os64_dom_free. */
void d_event_drain(os64_dom_t *dom)
{
    for (DValue *entry = dom->values; entry != NULL; entry = entry->next)
        for (DListener *listener = entry->listeners; listener != NULL; listener = listener->next) {
            set_callback(dom, listener, JS_UNDEFINED);
        }
    os64_memset(dom->listen_counts, 0, sizeof(dom->listen_counts));
}

void d_event_free(os64_dom_t *dom, DValue *entry)
{
    for (DListener *listener = entry->listeners; listener != NULL;) {
        DListener *next = listener->next;
        d_free(dom, listener->type);
        d_free(dom, listener->seen);
        d_free(dom, listener);
        listener = next;
    }
    entry->listeners = entry->last_listener = NULL;
}

/* PROGRESS EVENTS (XHR § 4): an Event with three more attributes, which an
 * XMLHttpRequest fires and a page may construct. Its state is the Event's
 * own record, so dispatch needs nothing new. */

enum { P_COMPUTABLE, P_LOADED, P_TOTAL };

static JSValue progress_member(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv, int magic,
                               JSValue *data)
{
    (void)argc; (void)argv;
    os64_dom_t *dom = d_callback(ctx, data, OS64_JS_ABI_ID);
    if (dom == NULL) return JS_EXCEPTION;
    DEvent *event = JS_GetOpaque(self, dom->event_class);
    if (event == NULL || !event->progress) return JS_ThrowTypeError(ctx, "Expected a ProgressEvent");
    if (magic == P_COMPUTABLE) return JS_NewBool(ctx, event->length_computable);
    return JS_NewFloat64(ctx, magic == P_LOADED ? event->loaded : event->total);
}

JSValue d_progress_event_new(os64_dom_t *dom, JSContext *ctx, const char *type, bool computable, double loaded,
                             double total, bool trusted)
{
    JSValue object = d_event_new_proto(dom, ctx, dom->progress_prototype != NULL ? dom->progress_prototype->value
                                                                                 : JS_UNDEFINED,
                                       type, false, false, trusted);
    if (JS_IsException(object)) return object;
    DEvent *event = JS_GetOpaque(object, dom->event_class);
    event->progress = true;
    event->length_computable = computable;
    event->loaded = loaded;
    event->total = total;
    return object;
}

/* new ProgressEvent(type, init): the dictionary read as WebIDL reads an
 * inherited one, EventInit's members first, then its own in name order;
 * loaded and total are WebIDL doubles: finite, or a TypeError. */
static JSValue progress_constructor(JSContext *ctx, JSValueConst new_target, int argc, JSValueConst *argv)
{
    os64_dom_t *dom = d_binding(ctx);
    if (dom == NULL) return JS_EXCEPTION;
    if (argc < 1) return JS_ThrowTypeError(ctx, "ProgressEvent needs a type");
    const char *type = JS_ToCString(ctx, argv[0]);
    if (type == NULL) return JS_EXCEPTION;
    bool flags[4] = {false, false, false, false};     /* bubbles, cancelable, composed, lengthComputable */
    double numbers[2] = {0, 0};
    JSValueConst init = argc > 1 ? argv[1] : JS_UNDEFINED;
    if (!JS_IsUndefined(init) && !JS_IsNull(init) && !JS_IsObject(init)) {
        JS_FreeCString(ctx, type);
        return JS_ThrowTypeError(ctx, "ProgressEventInit must be a dictionary");
    }
    if (JS_IsObject(init)) {
        static const char *const names[] = {"bubbles", "cancelable", "composed", "lengthComputable", "loaded", "total"};
        for (int i = 0; i < 6; i++) {
            JSValue value = d_dictionary_get(ctx, init, names[i]);
            double n = 0;
            int got = JS_IsException(value) ? -1
                    : i < 4 ? JS_ToBool(ctx, value)
                    : JS_IsUndefined(value) ? 0 : JS_ToFloat64(ctx, &n, value);
            JS_FreeValue(ctx, value);
            if (got < 0) {
                JS_FreeCString(ctx, type);
                return JS_EXCEPTION;
            }
            if (i < 4) flags[i] = got != 0;
            else if (n != n || n - n != 0) {
                JS_FreeCString(ctx, type);
                return JS_ThrowTypeError(ctx, "loaded and total are finite numbers");
            } else numbers[i - 4] = n;
        }
    }
    JSValue prototype = JS_GetPropertyStr(ctx, new_target, "prototype");
    if (JS_IsException(prototype)) {
        JS_FreeCString(ctx, type);
        return prototype;
    }
    JSValue object = d_event_new_proto(dom, ctx, JS_IsObject(prototype) ? (JSValueConst)prototype
                                                 : dom->progress_prototype->value,
                                       type, flags[0], flags[1], false);
    JS_FreeValue(ctx, prototype);
    JS_FreeCString(ctx, type);
    if (JS_IsException(object)) return object;
    DEvent *event = JS_GetOpaque(object, dom->event_class);
    event->progress = true;
    event->composed = flags[2];
    event->length_computable = flags[3];
    event->loaded = numbers[0];
    event->total = numbers[1];
    return object;
}

int d_progress_event_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global)
{
    JSValue event_prototype = JS_GetClassProto(ctx, dom->event_class);
    JSValue event_interface = JS_GetPropertyStr(ctx, global, "Event");
    dom->progress_prototype = d_retain(dom, ctx, JS_NewObjectProto(ctx, event_prototype));
    JS_FreeValue(ctx, event_prototype);
    if (dom->progress_prototype == NULL || JS_IsException(event_interface)) {
        JS_FreeValue(ctx, event_interface);
        return -1;
    }
    JSValueConst prototype = dom->progress_prototype->value;
    static const char *const names[] = {"lengthComputable", "loaded", "total"};
    for (int i = 0; i < 3; i++)
        if (d_accessor(dom, ctx, prototype, names[i], progress_member, i, false) < 0) {
            JS_FreeValue(ctx, event_interface);
            return -1;
        }
    JSValue interface = d_interface_new(ctx, "ProgressEvent", 1, progress_constructor, prototype, event_interface);
    JS_FreeValue(ctx, event_interface);
    if (JS_IsException(interface)) return -1;
    return JS_DefinePropertyValueStr(ctx, global, "ProgressEvent", interface, JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE);
}

/* PAGETRANSITIONEVENT (HTML § 7.4.6.2): an Event with `persisted`, whether
 * the browser kept the page to show it again. Yonder keeps none, so the
 * events it makes say false; a page's own say what they were given. */
static JSValue page_transition_member(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv, int magic,
                                      JSValue *data)
{
    (void)argc; (void)argv; (void)magic;
    os64_dom_t *dom = d_callback(ctx, data, OS64_JS_ABI_ID);
    if (dom == NULL) return JS_EXCEPTION;
    DEvent *event = JS_GetOpaque(self, dom->event_class);
    if (event == NULL || !event->page_transition) return JS_ThrowTypeError(ctx, "Expected a PageTransitionEvent");
    return JS_NewBool(ctx, event->persisted);
}

static JSValue page_transition_constructor(JSContext *ctx, JSValueConst new_target, int argc, JSValueConst *argv)
{
    os64_dom_t *dom = d_binding(ctx);
    if (dom == NULL) return JS_EXCEPTION;
    JSValue prototype = JS_GetPropertyStr(ctx, new_target, "prototype");
    if (JS_IsException(prototype)) return prototype;
    JSValue object = d_event_construct(dom, ctx, argc, argv, JS_IsObject(prototype)
                                       ? (JSValueConst)prototype : dom->page_transition_prototype->value);
    JS_FreeValue(ctx, prototype);
    if (JS_IsException(object)) return object;
    /* EventInit's members are read first, then the interface's own. */
    JSValue value = argc > 1 && JS_IsObject(argv[1]) ? d_dictionary_get(ctx, argv[1], "persisted") : JS_UNDEFINED;
    int persisted = JS_IsException(value) ? -1 : JS_ToBool(ctx, value);
    JS_FreeValue(ctx, value);
    if (persisted < 0) {
        JS_FreeValue(ctx, object);
        return JS_EXCEPTION;
    }
    DEvent *event = JS_GetOpaque(object, dom->event_class);
    event->page_transition = true;
    event->persisted = persisted != 0;
    return object;
}

int d_page_transition_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global)
{
    JSValue event_prototype = JS_GetClassProto(ctx, dom->event_class);
    dom->page_transition_prototype = d_retain(dom, ctx, JS_NewObjectProto(ctx, event_prototype));
    JS_FreeValue(ctx, event_prototype);
    if (dom->page_transition_prototype == NULL) return -1;
    JSValueConst prototype = dom->page_transition_prototype->value;
    if (d_accessor(dom, ctx, prototype, "persisted", page_transition_member, 0, false) < 0) return -1;
    JSValue event_interface = JS_GetPropertyStr(ctx, global, "Event");
    if (JS_IsException(event_interface)) return -1;
    JSValue interface = d_interface_new(ctx, "PageTransitionEvent", 1, page_transition_constructor, prototype,
                                        event_interface);
    JS_FreeValue(ctx, event_interface);
    if (JS_IsException(interface)) return -1;
    return JS_DefinePropertyValueStr(ctx, global, "PageTransitionEvent", interface,
                                     JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE);
}

/* CSS EVENTS (internal.h, D_CSS_EVENT_*): AnimationEvent's and
 * TransitionEvent's members, the event's own record read by getters on
 * the interface's prototype, as ProgressEvent's are. A getter asked of an
 * event of another interface is a TypeError, as WebIDL's receiver check
 * makes it. The magic is the member, and the interface in the bits above. */

enum { S_NAME, S_ELAPSED, S_PSEUDO };
#define S_INTERFACE_SHIFT 4

static JSValue css_event_member(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv, int magic,
                                JSValue *data)
{
    (void)argc; (void)argv;
    os64_dom_t *dom = d_callback(ctx, data, OS64_JS_ABI_ID);
    if (dom == NULL) return JS_EXCEPTION;
    int interface = magic >> S_INTERFACE_SHIFT, member = magic & ((1 << S_INTERFACE_SHIFT) - 1);
    DEvent *event = JS_GetOpaque(self, dom->event_class);
    if (event == NULL || event->css_event != interface)
        return JS_ThrowTypeError(ctx, interface == D_CSS_EVENT_TRANSITION ? "Expected a TransitionEvent"
                                                                          : "Expected an AnimationEvent");
    if (member == S_ELAPSED) return JS_NewFloat64(ctx, event->elapsed);
    return JS_DupValue(ctx, event->detail[member == S_NAME ? 0 : 1]);
}

int d_css_event_set(os64_dom_t *dom, JSContext *ctx, JSValueConst event, int interface, const char *name,
                    size_t name_len, double elapsed, const char *pseudo, size_t pseudo_len)
{
    DEvent *state = JS_GetOpaque(event, dom->event_class);
    if (state == NULL) {
        JS_ThrowTypeError(ctx, "Expected an Event");
        return -1;
    }
    JSValue strings[2] = {JS_NewStringLen(ctx, name, name_len), JS_NewStringLen(ctx, pseudo, pseudo_len)};
    if (JS_IsException(strings[0]) || JS_IsException(strings[1])) {
        JS_FreeValue(ctx, strings[0]);
        JS_FreeValue(ctx, strings[1]);
        return -1;
    }
    for (int i = 0; i < 2; i++) {
        JS_FreeValue(ctx, state->detail[i]);
        state->detail[i] = strings[i];
    }
    state->css_event = (uint8_t)interface;
    state->elapsed = elapsed;
    return 0;
}

int d_css_event_members(os64_dom_t *dom, JSContext *ctx, JSValueConst prototype, int interface)
{
    const char *const names[] = {interface == D_CSS_EVENT_TRANSITION ? "propertyName" : "animationName",
                                 "elapsedTime", "pseudoElement"};
    for (int member = S_NAME; member <= S_PSEUDO; member++)
        if (d_accessor(dom, ctx, prototype, names[member], css_event_member,
                       interface << S_INTERFACE_SHIFT | member, false) < 0) return -1;
    return 0;
}

/* ERROR EVENTS (HTML § 8.1.4.6 and § 8.1.4.7.2): ErrorEvent, which the
 * window's error event is, and PromiseRejectionEvent, which its
 * unhandledrejection and rejectionhandled are. Their attributes are the
 * Event's own record, as a ProgressEvent's are (report.c fires them). */

enum { X_MESSAGE, X_FILENAME, X_LINENO, X_COLNO, X_ERROR, X_PROMISE, X_REASON };

static JSValue error_event_member(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv, int magic,
                                  JSValue *data)
{
    (void)argc; (void)argv;
    os64_dom_t *dom = d_callback(ctx, data, OS64_JS_ABI_ID);
    if (dom == NULL) return JS_EXCEPTION;
    DEvent *event = JS_GetOpaque(self, dom->event_class);
    bool rejection = magic >= X_PROMISE;
    if (event == NULL || !(rejection ? event->rejection_event : event->error_event))
        return JS_ThrowTypeError(ctx, rejection ? "Expected a PromiseRejectionEvent" : "Expected an ErrorEvent");
    switch (magic) {
    case X_MESSAGE: return JS_DupValue(ctx, event->detail[1]);
    case X_FILENAME: return JS_DupValue(ctx, event->detail[2]);
    case X_LINENO: return JS_NewInt64(ctx, event->lineno);
    case X_COLNO: return JS_NewInt64(ctx, event->colno);
    case X_REASON: return JS_DupValue(ctx, event->detail[1]);
    default: return JS_DupValue(ctx, event->detail[0]);
    }
}

JSValue d_error_event_new(os64_dom_t *dom, JSContext *ctx, const char *message, const char *filename,
                          uint32_t lineno, uint32_t colno, JSValueConst error)
{
    JSValue object = d_event_new_proto(dom, ctx, dom->error_event_prototype->value, "error", false, true, true);
    if (JS_IsException(object)) return object;
    JSValue text[2] = {JS_NewString(ctx, message), JS_NewString(ctx, filename)};
    if (JS_IsException(text[0]) || JS_IsException(text[1])) {
        JS_FreeValue(ctx, text[0]);
        JS_FreeValue(ctx, text[1]);
        JS_FreeValue(ctx, object);
        return JS_EXCEPTION;
    }
    DEvent *event = JS_GetOpaque(object, dom->event_class);
    event->error_event = true;
    event->detail[0] = JS_DupValue(ctx, error);
    event->detail[1] = text[0];
    event->detail[2] = text[1];
    event->lineno = lineno;
    event->colno = colno;
    return object;
}

JSValue d_rejection_event_new(os64_dom_t *dom, JSContext *ctx, const char *type, JSValueConst promise,
                              JSValueConst reason, bool cancelable)
{
    JSValue object = d_event_new_proto(dom, ctx, dom->rejection_event_prototype->value, type, false, cancelable,
                                       true);
    if (JS_IsException(object)) return object;
    DEvent *event = JS_GetOpaque(object, dom->event_class);
    event->rejection_event = true;
    event->detail[0] = JS_DupValue(ctx, promise);
    event->detail[1] = JS_DupValue(ctx, reason);
    return object;
}

/* An Event interface's own constructor: the Event made (EventInit's
 * members read), with new.target's prototype or `own`. */
static JSValue constructed_event(os64_dom_t *dom, JSContext *ctx, JSValueConst new_target, int argc,
                                 JSValueConst *argv, JSValueConst own)
{
    JSValue prototype = JS_GetPropertyStr(ctx, new_target, "prototype");
    if (JS_IsException(prototype)) return prototype;
    JSValue object = d_event_construct(dom, ctx, argc, argv, JS_IsObject(prototype) ? (JSValueConst)prototype : own);
    JS_FreeValue(ctx, prototype);
    return object;
}

/* new ErrorEvent(type, init): ErrorEventInit's members after EventInit's,
 * in name order as WebIDL reads them: colno and lineno unsigned longs,
 * error any value, filename a USVString, message a DOMString. */
static JSValue error_event_constructor(JSContext *ctx, JSValueConst new_target, int argc, JSValueConst *argv)
{
    os64_dom_t *dom = d_binding(ctx);
    if (dom == NULL) return JS_EXCEPTION;
    JSValue object = constructed_event(dom, ctx, new_target, argc, argv, dom->error_event_prototype->value);
    if (JS_IsException(object)) return object;
    DEvent *event = JS_GetOpaque(object, dom->event_class);
    event->error_event = true;
    event->detail[1] = JS_NewString(ctx, "");
    event->detail[2] = JS_NewString(ctx, "");
    bool failed = JS_IsException(event->detail[1]) || JS_IsException(event->detail[2]);
    static const char *const names[] = {"colno", "error", "filename", "lineno", "message"};
    for (int i = 0; !failed && argc > 1 && JS_IsObject(argv[1]) && i < 5; i++) {
        JSValue value = d_dictionary_get(ctx, argv[1], names[i]);
        if (JS_IsException(value)) { failed = true; break; }
        if (JS_IsUndefined(value)) continue;
        if (i == 0 || i == 3) {
            int32_t n = 0;
            failed = JS_ToInt32(ctx, &n, value) < 0;
            JS_FreeValue(ctx, value);
            if (i == 0) event->colno = (uint32_t)n;
            else event->lineno = (uint32_t)n;
        } else if (i == 1) {
            JS_FreeValue(ctx, event->detail[0]);
            event->detail[0] = value;
        } else if (i == 2) {
            DString text;
            failed = !d_string_text(dom, ctx, value, &text, true);
            JS_FreeValue(ctx, value);
            JSValue string = failed ? JS_EXCEPTION : JS_NewStringLen(ctx, text.data, text.length);
            if (!failed) d_string_free(dom, &text);
            failed = JS_IsException(string);
            if (!failed) {
                JS_FreeValue(ctx, event->detail[2]);
                event->detail[2] = string;
            }
        } else {
            JSValue string = JS_ToString(ctx, value);
            JS_FreeValue(ctx, value);
            failed = JS_IsException(string);
            if (!failed) {
                JS_FreeValue(ctx, event->detail[1]);
                event->detail[1] = string;
            }
        }
    }
    if (failed) {
        JS_FreeValue(ctx, object);
        return JS_EXCEPTION;
    }
    return object;
}

/* new PromiseRejectionEvent(type, init): the init is required, and so is
 * its promise, an object; its reason is any value. */
static JSValue rejection_event_constructor(JSContext *ctx, JSValueConst new_target, int argc, JSValueConst *argv)
{
    os64_dom_t *dom = d_binding(ctx);
    if (dom == NULL) return JS_EXCEPTION;
    if (argc < 2) return JS_ThrowTypeError(ctx, "PromiseRejectionEvent needs a type and a dictionary");
    JSValue object = constructed_event(dom, ctx, new_target, argc, argv, dom->rejection_event_prototype->value);
    if (JS_IsException(object)) return object;
    JSValue promise = JS_IsObject(argv[1]) ? d_dictionary_get(ctx, argv[1], "promise") : JS_UNDEFINED;
    if (!JS_IsException(promise) && !JS_IsObject(promise)) {
        JS_FreeValue(ctx, promise);
        promise = JS_ThrowTypeError(ctx, "PromiseRejectionEventInit's promise is a required object");
    }
    JSValue reason = JS_IsException(promise) ? JS_EXCEPTION : d_dictionary_get(ctx, argv[1], "reason");
    if (JS_IsException(reason)) {
        JS_FreeValue(ctx, promise);
        JS_FreeValue(ctx, object);
        return JS_EXCEPTION;
    }
    DEvent *event = JS_GetOpaque(object, dom->event_class);
    event->rejection_event = true;
    event->detail[0] = promise;
    event->detail[1] = reason;
    return object;
}

int d_error_events_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global)
{
    JSValue event_prototype = JS_GetClassProto(ctx, dom->event_class);
    dom->error_event_prototype = d_retain(dom, ctx, JS_NewObjectProto(ctx, event_prototype));
    dom->rejection_event_prototype = dom->error_event_prototype != NULL
        ? d_retain(dom, ctx, JS_NewObjectProto(ctx, event_prototype)) : NULL;
    JS_FreeValue(ctx, event_prototype);
    if (dom->rejection_event_prototype == NULL) return -1;
    static const struct { const char *name; int magic; } members[] = {
        {"message", X_MESSAGE}, {"filename", X_FILENAME}, {"lineno", X_LINENO}, {"colno", X_COLNO},
        {"error", X_ERROR}, {"promise", X_PROMISE}, {"reason", X_REASON}
    };
    for (size_t i = 0; i < sizeof(members) / sizeof(members[0]); i++) {
        DValue *holder = members[i].magic >= X_PROMISE ? dom->rejection_event_prototype : dom->error_event_prototype;
        if (d_accessor(dom, ctx, holder->value, members[i].name, error_event_member, members[i].magic, false) < 0)
            return -1;
    }
    JSValue event_interface = JS_GetPropertyStr(ctx, global, "Event");
    if (JS_IsException(event_interface)) return -1;
    static const char *const names[] = {"ErrorEvent", "PromiseRejectionEvent"};
    JSCFunction *const constructors[] = {error_event_constructor, rejection_event_constructor};
    int result = 0;
    for (int i = 0; result == 0 && i < 2; i++) {
        JSValueConst own = i == 0 ? dom->error_event_prototype->value : dom->rejection_event_prototype->value;
        JSValue f = d_interface_new(ctx, names[i], i + 1, constructors[i], own, event_interface);
        if (JS_IsException(f) ||
            JS_DefinePropertyValueStr(ctx, global, names[i], f, JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE) < 0)
            result = -1;
    }
    JS_FreeValue(ctx, event_interface);
    return result;
}

/* MESSAGE EVENTS (HTML § 9.3.2): MessageEvent, which a posted message's
 * message and messageerror are (message.c fires them). Its attributes are
 * the Event's own record. A MessageEvent's ports are a frozen array of
 * MessagePorts, those a message carried or those its constructor or
 * initMessageEvent was given; its source is a window, a MessagePort or
 * null. */

enum { G_DATA, G_ORIGIN, G_LAST_EVENT_ID, G_SOURCE, G_PORTS, G_INIT };

JSValue d_frozen_array(JSContext *ctx, const JSValue *values, size_t count)
{
    JSValue array = JS_NewArray(ctx);
    if (JS_IsException(array)) return array;
    /* What Object.freeze leaves: each element neither writable nor
     * configurable, the length not writable, the array not extensible. */
    for (size_t i = 0; i < count; i++)
        if (JS_DefinePropertyValueUint32(ctx, array, (uint32_t)i, JS_DupValue(ctx, values[i]),
                                         JS_PROP_ENUMERABLE) < 0) {
            JS_FreeValue(ctx, array);
            return JS_EXCEPTION;
        }
    if (JS_DefinePropertyValueStr(ctx, array, "length", JS_NewInt64(ctx, (int64_t)count), 0) < 0 ||
        JS_PreventExtensions(ctx, array) < 0) {
        JS_FreeValue(ctx, array);
        return JS_EXCEPTION;
    }
    return array;
}

static JSValue frozen_empty(JSContext *ctx)
{
    return d_frozen_array(ctx, NULL, 0);
}

/* A MessageEvent's record set: the values taken. */
static void message_fields(JSContext *ctx, DEvent *event, JSValue data, JSValue origin, JSValue last_event_id,
                           JSValue source, JSValue ports)
{
    JSValue fields[D_EVENT_DETAILS] = {data, origin, last_event_id, source, ports};
    event->message_event = true;
    for (int i = 0; i < D_EVENT_DETAILS; i++) {
        JS_FreeValue(ctx, event->detail[i]);
        event->detail[i] = fields[i];
    }
}

/* A MessageEvent's members as WebIDL converts them, JS_UNDEFINED being
 * each one's default; JS_EXCEPTION with an exception pending. origin is a
 * USVString and lastEventId a DOMString, "" by default. */
static JSValue message_text(os64_dom_t *dom, JSContext *ctx, JSValueConst value, bool scalar)
{
    if (JS_IsUndefined(value)) return JS_NewString(ctx, "");
    if (!scalar) return JS_ToString(ctx, value);
    DString text = {0};
    if (!d_string_text(dom, ctx, value, &text, true)) return JS_EXCEPTION;
    JSValue string = JS_NewStringLen(ctx, text.data, text.length);
    d_string_free(dom, &text);
    return string;
}

/* Web IDL Window conversion checks native identity without invoking getters
 * or applying an origin check; a foreign Window is a valid view too. */
static os64_dom_t *ui_window(os64_dom_t *dom, JSValueConst value)
{
    os64_dom_t *window = d_window_proxy_target(value);
    if (d_same_cluster(dom, window)) return window;
    if (!JS_IsObject(value)) return NULL;
    if (JS_VALUE_GET_PTR(value) == JS_VALUE_GET_PTR(dom->window->value)) return dom;
    if (dom->cluster)
        for (size_t i = 0; i < dom->cluster->count; ++i) {
            window = dom->cluster->members[i];
            if (window->window && JS_VALUE_GET_PTR(value) == JS_VALUE_GET_PTR(window->window->value))
                return window;
        }
    return NULL;
}

/* MessageEventSource accepts a native Window identity or a MessagePort,
 * either kept as it is. This browser has no ServiceWorker. */
static JSValue message_source(os64_dom_t *dom, JSContext *ctx, JSValueConst value)
{
    if (JS_IsUndefined(value) || JS_IsNull(value)) return JS_NULL;
    if (d_port_state(value) != 0) return JS_DupValue(ctx, value);
    os64_dom_t *window = ui_window(dom, value);
    if (!window) return JS_ThrowTypeError(ctx, "A MessageEvent's source is a Window, a MessagePort or null");
    return d_window_identity(window, ctx);
}

/* ports: a sequence of MessagePorts, as a new frozen array. */
static JSValue message_ports(os64_dom_t *dom, JSContext *ctx, JSValueConst value)
{
    if (JS_IsUndefined(value)) return frozen_empty(ctx);
    JSValue *items;
    size_t count;
    if (d_sequence(dom, ctx, value, D_SEQUENCE_MAX, &items, &count) < 0) return JS_EXCEPTION;
    for (size_t i = 0; i < count; i++)
        if (d_port_state(items[i]) == 0) {
            d_sequence_free(ctx, items, count);
            return JS_ThrowTypeError(ctx, "A MessageEvent's ports are MessagePorts");
        }
    JSValue array = d_frozen_array(ctx, items, count);
    d_sequence_free(ctx, items, count);
    return array;
}

/* initMessageEvent's members past data, converted in its arguments' order:
 * origin, lastEventId, source, ports, into out[] as the record orders them
 * from detail[1]. -1 with an exception pending and nothing to free. */
static int message_members(os64_dom_t *dom, JSContext *ctx, JSValueConst origin, JSValueConst last_event_id,
                           JSValueConst source, JSValueConst ports, JSValue out[4])
{
    out[0] = message_text(dom, ctx, origin, true);
    out[1] = JS_IsException(out[0]) ? JS_EXCEPTION : message_text(dom, ctx, last_event_id, false);
    out[2] = JS_IsException(out[1]) ? JS_EXCEPTION : message_source(dom, ctx, source);
    out[3] = JS_IsException(out[2]) ? JS_EXCEPTION : message_ports(dom, ctx, ports);
    if (!JS_IsException(out[3])) return 0;
    for (int i = 0; i < 4; i++) JS_FreeValue(ctx, out[i]);
    return -1;
}

static JSValue message_event_member(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv, int magic,
                                    JSValue *data)
{
    os64_dom_t *dom = d_callback(ctx, data, OS64_JS_ABI_ID);
    if (dom == NULL) return JS_EXCEPTION;
    DEvent *event = JS_GetOpaque(self, dom->event_class);
    if (event == NULL || !event->message_event) return JS_ThrowTypeError(ctx, "Expected a MessageEvent");
    if (magic != G_INIT) return JS_DupValue(ctx, event->detail[magic]);
    /* initMessageEvent(type, bubbles, cancelable, data, origin,
     * lastEventId, source, ports): every argument converted, in order,
     * before the event changes, so one that throws leaves it as it was;
     * during a dispatch it then does nothing. */
    JSValueConst at[8];
    for (int i = 0; i < 8; i++) at[i] = i < argc ? argv[i] : JS_UNDEFINED;
    DInit init;
    if (event_init_read(ctx, argc, argv, "initMessageEvent", &init) < 0) return JS_EXCEPTION;
    JSValue members[4];
    if (message_members(dom, ctx, at[4], at[5], at[6], at[7], members) < 0) {
        js_free(ctx, init.type);
        return JS_EXCEPTION;
    }
    if (event->dispatching) {
        js_free(ctx, init.type);
        for (int i = 0; i < 4; i++) JS_FreeValue(ctx, members[i]);
        return JS_UNDEFINED;
    }
    event_init_set(ctx, event, &init);
    message_fields(ctx, event, JS_IsUndefined(at[3]) ? JS_NULL : JS_DupValue(ctx, at[3]), members[0], members[1],
                   members[2], members[3]);
    return JS_UNDEFINED;
}

JSValue d_message_event_new(os64_dom_t *dom, JSContext *ctx, const char *type, JSValue data, const char *origin,
                            JSValueConst source, JSValue ports, uint64_t posted_us)
{
    JSValue object = d_event_new_at(dom, ctx, dom->message_prototype->value, type, false, false, true, posted_us);
    JSValue text = JS_IsException(object) ? JS_EXCEPTION : JS_NewString(ctx, origin);
    JSValue empty = JS_IsException(text) ? JS_EXCEPTION : JS_NewString(ctx, "");
    if (JS_IsException(empty)) {
        JS_FreeValue(ctx, ports);
        ports = JS_EXCEPTION;
    } else if (JS_IsUndefined(ports)) ports = frozen_empty(ctx);
    if (JS_IsException(ports)) {
        JS_FreeValue(ctx, data);
        JS_FreeValue(ctx, text);
        JS_FreeValue(ctx, empty);
        JS_FreeValue(ctx, object);
        return JS_EXCEPTION;
    }
    message_fields(ctx, JS_GetOpaque(object, dom->event_class), data, text, empty, JS_DupValue(ctx, source), ports);
    return object;
}

/* An event createEvent('MessageEvent') makes: the record's defaults. */
static int message_defaults(os64_dom_t *dom, JSContext *ctx, DEvent *event)
{
    JSValue members[4];
    if (message_members(dom, ctx, JS_UNDEFINED, JS_UNDEFINED, JS_UNDEFINED, JS_UNDEFINED, members) < 0) return -1;
    message_fields(ctx, event, JS_NULL, members[0], members[1], members[2], members[3]);
    return 0;
}

/* new MessageEvent(type, init): MessageEventInit's members after
 * EventInit's, in name order as WebIDL reads them: data, lastEventId,
 * origin, ports, source. */
static JSValue message_event_constructor(JSContext *ctx, JSValueConst new_target, int argc, JSValueConst *argv)
{
    os64_dom_t *dom = d_binding(ctx);
    if (dom == NULL) return JS_EXCEPTION;
    JSValue object = constructed_event(dom, ctx, new_target, argc, argv, dom->message_prototype->value);
    if (JS_IsException(object)) return object;
    /* Each member is read and converted before the next is read. */
    static const char *const names[] = {"data", "lastEventId", "origin", "ports", "source"};
    JSValue got[5] = {JS_UNDEFINED, JS_UNDEFINED, JS_UNDEFINED, JS_UNDEFINED, JS_UNDEFINED};
    bool failed = false;
    for (int i = 0; !failed && i < 5; i++) {
        JSValue value = argc > 1 && JS_IsObject(argv[1]) ? d_dictionary_get(ctx, argv[1], names[i]) : JS_UNDEFINED;
        if (JS_IsException(value)) { failed = true; break; }
        got[i] = i == 0 ? (JS_IsUndefined(value) ? JS_NULL : JS_DupValue(ctx, value))
               : i == 1 ? message_text(dom, ctx, value, false)
               : i == 2 ? message_text(dom, ctx, value, true)
               : i == 3 ? message_ports(dom, ctx, value) : message_source(dom, ctx, value);
        JS_FreeValue(ctx, value);
        failed = JS_IsException(got[i]);
    }
    if (failed) {
        for (int i = 0; i < 5; i++) JS_FreeValue(ctx, got[i]);
        JS_FreeValue(ctx, object);
        return JS_EXCEPTION;
    }
    message_fields(ctx, JS_GetOpaque(object, dom->event_class), got[0], got[2], got[1], got[4], got[3]);
    return object;
}

int d_message_event_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global)
{
    JSValue event_prototype = JS_GetClassProto(ctx, dom->event_class);
    dom->message_prototype = d_retain(dom, ctx, JS_NewObjectProto(ctx, event_prototype));
    JS_FreeValue(ctx, event_prototype);
    if (dom->message_prototype == NULL) return -1;
    JSValueConst prototype = dom->message_prototype->value;
    static const char *const names[] = {"data", "origin", "lastEventId", "source", "ports"};
    for (int i = 0; i < 5; i++)
        if (d_accessor(dom, ctx, prototype, names[i], message_event_member, i, false) < 0) return -1;
    if (d_method(dom, ctx, prototype, "initMessageEvent", message_event_member, 1, G_INIT) < 0) return -1;
    JSValue event_interface = JS_GetPropertyStr(ctx, global, "Event");
    if (JS_IsException(event_interface)) return -1;
    JSValue interface = d_interface_new(ctx, "MessageEvent", 1, message_event_constructor, prototype,
                                        event_interface);
    JS_FreeValue(ctx, event_interface);
    if (JS_IsException(interface)) return -1;
    return JS_DefinePropertyValueStr(ctx, global, "MessageEvent", interface, JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE);
}

/* STORAGEEVENT (HTML § 12.2.4): what a `storage` event says of a write to
 * a Storage the window shares with the writer, the event a write's task
 * fires (storage.c § THE STORAGE EVENT) and one a page makes itself. Its
 * record is the event's detail[] (DEvent). Installed with Storage's row,
 * so with the Modern Web switch off neither exists. */

enum { SE_KEY, SE_OLD, SE_NEW, SE_URL, SE_AREA, SE_INIT };

/* A StorageEvent's record set: the values taken. */
static void storage_fields(JSContext *ctx, DEvent *event, JSValue fields[D_EVENT_DETAILS])
{
    event->storage_event = true;
    for (int i = 0; i < D_EVENT_DETAILS; i++) {
        JS_FreeValue(ctx, event->detail[i]);
        event->detail[i] = fields[i];
    }
}

/* A member as WebIDL converts it, JS_UNDEFINED being its default: key,
 * oldValue and newValue are DOMString? (null by default), url a USVString
 * ("" by default), storageArea a Storage? (null by default; anything else
 * a TypeError). JS_EXCEPTION with an exception pending. */
static JSValue storage_member_value(os64_dom_t *dom, JSContext *ctx, int member, JSValueConst value)
{
    if (member == SE_AREA) {
        if (JS_IsUndefined(value) || JS_IsNull(value)) return JS_NULL;
        if (!d_storage_is(value)) return JS_ThrowTypeError(ctx, "A StorageEvent's storageArea is a Storage or null");
        return JS_DupValue(ctx, value);
    }
    if (member == SE_URL) return message_text(dom, ctx, value, true);
    if (JS_IsUndefined(value) || JS_IsNull(value)) return JS_NULL;
    return JS_ToString(ctx, value);
}

static JSValue storage_event_member(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv, int magic,
                                    JSValue *data)
{
    os64_dom_t *dom = d_callback(ctx, data, OS64_JS_ABI_ID);
    if (dom == NULL) return JS_EXCEPTION;
    DEvent *event = JS_GetOpaque(self, dom->event_class);
    if (event == NULL || !event->storage_event) return JS_ThrowTypeError(ctx, "Expected a StorageEvent");
    if (magic != SE_INIT) return JS_DupValue(ctx, event->detail[magic]);
    /* initStorageEvent(type, bubbles, cancelable, key, oldValue, newValue,
     * url, storageArea): every argument converted, in order, before the
     * event changes, so one that throws leaves it as it was; during a
     * dispatch it then does nothing. */
    DInit init;
    if (event_init_read(ctx, argc, argv, "initStorageEvent", &init) < 0) return JS_EXCEPTION;
    JSValue fields[D_EVENT_DETAILS] = {JS_UNDEFINED, JS_UNDEFINED, JS_UNDEFINED, JS_UNDEFINED, JS_UNDEFINED};
    for (int i = 0; i < D_EVENT_DETAILS; i++) {
        fields[i] = storage_member_value(dom, ctx, i, 3 + i < argc ? argv[3 + i] : JS_UNDEFINED);
        if (!JS_IsException(fields[i])) continue;
        for (int j = 0; j < i; j++) JS_FreeValue(ctx, fields[j]);
        js_free(ctx, init.type);
        return JS_EXCEPTION;
    }
    if (event->dispatching) {
        js_free(ctx, init.type);
        for (int i = 0; i < D_EVENT_DETAILS; i++) JS_FreeValue(ctx, fields[i]);
        return JS_UNDEFINED;
    }
    event_init_set(ctx, event, &init);
    storage_fields(ctx, event, fields);
    return JS_UNDEFINED;
}

JSValue d_storage_event_new(os64_dom_t *dom, JSContext *ctx, JSValue fields[4], JSValueConst area)
{
    JSValue object = d_event_new_proto(dom, ctx, dom->storage_event_prototype->value, "storage", false, false, true);
    bool failed = JS_IsException(object);
    for (int i = 0; i < 4; i++) failed = failed || JS_IsException(fields[i]);
    if (failed) {
        for (int i = 0; i < 4; i++) JS_FreeValue(ctx, fields[i]);
        JS_FreeValue(ctx, object);
        return JS_EXCEPTION;
    }
    JSValue all[D_EVENT_DETAILS] = {fields[0], fields[1], fields[2], fields[3], JS_DupValue(ctx, area)};
    storage_fields(ctx, JS_GetOpaque(object, dom->event_class), all);
    return object;
}

/* An event createEvent('StorageEvent') makes: the record's defaults (an
 * empty string is the engine's atom, which allocates nothing). */
static void storage_defaults(JSContext *ctx, DEvent *event)
{
    JSValue fields[D_EVENT_DETAILS] = {JS_NULL, JS_NULL, JS_NULL, JS_NewString(ctx, ""), JS_NULL};
    storage_fields(ctx, event, fields);
}

/* new StorageEvent(type, init): StorageEventInit's members after
 * EventInit's, in name order as WebIDL reads them: key, newValue,
 * oldValue, storageArea, url. */
static JSValue storage_event_constructor(JSContext *ctx, JSValueConst new_target, int argc, JSValueConst *argv)
{
    os64_dom_t *dom = d_binding(ctx);
    if (dom == NULL) return JS_EXCEPTION;
    JSValue object = constructed_event(dom, ctx, new_target, argc, argv, dom->storage_event_prototype->value);
    if (JS_IsException(object)) return object;
    static const char *const names[] = {"key", "newValue", "oldValue", "storageArea", "url"};
    static const int members[] = {SE_KEY, SE_NEW, SE_OLD, SE_AREA, SE_URL};
    JSValue fields[D_EVENT_DETAILS] = {JS_UNDEFINED, JS_UNDEFINED, JS_UNDEFINED, JS_UNDEFINED, JS_UNDEFINED};
    /* Each member is read and converted before the next is read. */
    for (int i = 0; i < D_EVENT_DETAILS; i++) {
        JSValue value = argc > 1 && JS_IsObject(argv[1]) ? d_dictionary_get(ctx, argv[1], names[i]) : JS_UNDEFINED;
        JSValue got = JS_IsException(value) ? JS_EXCEPTION : storage_member_value(dom, ctx, members[i], value);
        JS_FreeValue(ctx, value);
        if (JS_IsException(got)) {
            for (int j = 0; j < D_EVENT_DETAILS; j++) JS_FreeValue(ctx, fields[j]);
            JS_FreeValue(ctx, object);
            return JS_EXCEPTION;
        }
        fields[members[i]] = got;
    }
    storage_fields(ctx, JS_GetOpaque(object, dom->event_class), fields);
    return object;
}

int d_storage_event_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global)
{
    JSValue event_prototype = JS_GetClassProto(ctx, dom->event_class);
    dom->storage_event_prototype = d_retain(dom, ctx, JS_NewObjectProto(ctx, event_prototype));
    JS_FreeValue(ctx, event_prototype);
    if (dom->storage_event_prototype == NULL) return -1;
    JSValueConst prototype = dom->storage_event_prototype->value;
    static const char *const names[] = {"key", "oldValue", "newValue", "url", "storageArea"};
    for (int i = 0; i < D_EVENT_DETAILS; i++)
        if (d_accessor(dom, ctx, prototype, names[i], storage_event_member, i, false) < 0) return -1;
    if (d_method(dom, ctx, prototype, "initStorageEvent", storage_event_member, 1, SE_INIT) < 0) return -1;
    JSValue event_interface = JS_GetPropertyStr(ctx, global, "Event");
    if (JS_IsException(event_interface)) return -1;
    JSValue interface = d_interface_new(ctx, "StorageEvent", 1, storage_event_constructor, prototype,
                                        event_interface);
    JS_FreeValue(ctx, event_interface);
    if (JS_IsException(interface)) return -1;
    return JS_DefinePropertyValueStr(ctx, global, "StorageEvent", interface, JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE);
}

/* WEBGLCONTEXTEVENT (WebGL 1.0 § 5.15): an Event with a statusMessage, a
 * family's interface (families.c), which makes its prototype and calls
 * these for its constructor and its member. Nothing of yonder's fires one,
 * as there is no WebGL context; a page may make one. */

JSValue d_webgl_context_event_member(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv, int magic,
                                     JSValue *data)
{
    (void)argc; (void)argv; (void)magic;
    os64_dom_t *dom = d_callback(ctx, data, OS64_JS_ABI_ID);
    if (dom == NULL) return JS_EXCEPTION;
    DEvent *event = JS_GetOpaque(self, dom->event_class);
    if (event == NULL || !event->webgl_context_event) return d_throw_receiver(ctx, "Expected a WebGLContextEvent");
    return JS_DupValue(ctx, event->detail[0]);
}

/* new WebGLContextEvent(type, init): WebGLContextEventInit's statusMessage
 * after EventInit's members, a DOMString, "" by default. */
JSValue d_webgl_context_event_construct(JSContext *ctx, JSValueConst new_target, int argc, JSValueConst *argv)
{
    os64_dom_t *dom = d_binding(ctx);
    if (dom == NULL) return JS_EXCEPTION;
    JSValue own = d_family_prototype(dom, ctx, "WebGLContextEvent");
    if (JS_IsException(own)) return own;
    JSValue object = constructed_event(dom, ctx, new_target, argc, argv, own);
    JS_FreeValue(ctx, own);
    if (JS_IsException(object)) return object;
    JSValue value = argc > 1 && JS_IsObject(argv[1]) ? d_dictionary_get(ctx, argv[1], "statusMessage") : JS_UNDEFINED;
    JSValue message = JS_IsException(value) ? JS_EXCEPTION
                    : JS_IsUndefined(value) ? JS_NewString(ctx, "")
                                            : JS_ToString(ctx, value);
    JS_FreeValue(ctx, value);
    if (JS_IsException(message)) {
        JS_FreeValue(ctx, object);
        return JS_EXCEPTION;
    }
    DEvent *event = JS_GetOpaque(object, dom->event_class);
    event->webgl_context_event = true;
    JS_FreeValue(ctx, event->detail[0]);
    event->detail[0] = message;
    return object;
}

/* GPUUNCAPTUREDERROREVENT (WebGPU § 22.4), a family's interface as
 * WebGLContextEvent is one. Only a device fires one, and there is none; a
 * page may make one. */

JSValue d_gpu_error_event_member(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv, int magic,
                                 JSValue *data)
{
    (void)argc; (void)argv; (void)magic;
    os64_dom_t *dom = d_callback(ctx, data, OS64_JS_ABI_ID);
    if (dom == NULL) return JS_EXCEPTION;
    DEvent *event = JS_GetOpaque(self, dom->event_class);
    if (event == NULL || !event->gpu_error_event) return d_throw_receiver(ctx, "Illegal invocation");
    return JS_DupValue(ctx, event->detail[0]);
}

/* new GPUUncapturedErrorEvent(type, init): both arguments required, and
 * the init's error, a GPUError, after EventInit's members. */
JSValue d_gpu_error_event_construct(JSContext *ctx, JSValueConst new_target, int argc, JSValueConst *argv)
{
    static const char kName[] = "GPUUncapturedErrorEvent";
    os64_dom_t *dom = d_binding(ctx);
    if (dom == NULL) return JS_EXCEPTION;
    if (argc < 2)
        return d_failed_construct(ctx, kName, argc == 0 ? "2 arguments required, but only 0 present."
                                                        : "2 arguments required, but only 1 present.");
    if (!JS_IsObject(argv[1]))
        return d_failed_construct(ctx, kName, "The provided value is not of type 'GPUUncapturedErrorEventInit'.");
    JSValue own = d_family_prototype(dom, ctx, kName);
    if (JS_IsException(own)) return own;
    JSValue object = constructed_event(dom, ctx, new_target, argc, argv, own);
    JS_FreeValue(ctx, own);
    if (JS_IsException(object)) return object;
    JSValue error = d_dictionary_get(ctx, argv[1], "error");
    if (!d_gpu_error_is(error)) {
        if (!JS_IsException(error))
            d_failed_construct(ctx, kName, JS_IsUndefined(error)
                ? "Failed to read the 'error' property from 'GPUUncapturedErrorEventInit': Required member is undefined."
                : "Failed to read the 'error' property from 'GPUUncapturedErrorEventInit': Failed to convert value to "
                  "'GPUError'.");
        JS_FreeValue(ctx, error);
        JS_FreeValue(ctx, object);
        return JS_EXCEPTION;
    }
    DEvent *event = JS_GetOpaque(object, dom->event_class);
    event->gpu_error_event = true;
    JS_FreeValue(ctx, event->detail[0]);
    event->detail[0] = error;
    return object;
}

/* The word is a string of the page's, so a format would stop at a NUL in
 * it: the message is made by length and set on the error thrown. */
JSValue d_throw_enum(JSContext *ctx, const char *failed, const char *member, const char *dictionary, const char *type,
                     const char *word, size_t length)
{
    char before[256], after[96];
    os64_snprintf(before, sizeof(before), "%sFailed to read the '%s' property from '%s': The provided value '", failed,
                  member, dictionary);
    os64_snprintf(after, sizeof(after), "' is not a valid enum value of type %s.", type);
    size_t head = os64_strlen(before), tail = os64_strlen(after);
    char *text = js_malloc(ctx, head + length + tail);
    if (text == NULL) return JS_EXCEPTION;
    os64_memcpy(text, before, head);
    os64_memcpy(text + head, word, length);
    os64_memcpy(text + head + length, after, tail);
    JSValue message = JS_NewStringLen(ctx, text, head + length + tail);
    js_free(ctx, text);
    if (JS_IsException(message)) return message;
    JS_ThrowTypeError(ctx, "%s", type);
    JSValue error = JS_GetException(ctx);
    if (JS_DefinePropertyValueStr(ctx, error, "message", message, JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE) < 0) {
        JS_FreeValue(ctx, error);
        return JS_EXCEPTION;
    }
    return JS_Throw(ctx, error);
}

/* SECURITYPOLICYVIOLATIONEVENT (CSP Level 3 § 5.1): a family's interface
 * (families.c), made with the Trusted Types family, which makes its
 * prototype and calls these for its constructor and its members. The
 * Trusted Types check fires one for each violation (trusted_check.c); a
 * page may make one too. Chrome 159 gives a constructed one bubbles true, cancelable false and composed true whatever its init says
 * (TRUSTED_TYPES.md § 1.3, D6), and requires none of its init's members:
 * each absent one is "" or 0, and disposition "enforce". */

/* SecurityPolicyViolationEventInit's members in the order WebIDL reads
 * them, its members' names sorted, with each one's field and type. */
static const struct {
    const char *name;
    uint8_t field;
    enum { SPVE_DOM, SPVE_USV, SPVE_COUNT, SPVE_DISPOSITION } type;
} kSpveInit[] = {
    {"blockedURI", D_SPVE_BLOCKED_URI, SPVE_USV},
    {"columnNumber", D_SPVE_COLUMN_NUMBER, SPVE_COUNT},
    {"disposition", D_SPVE_DISPOSITION, SPVE_DISPOSITION},
    {"documentURI", D_SPVE_DOCUMENT_URI, SPVE_USV},
    {"effectiveDirective", D_SPVE_EFFECTIVE_DIRECTIVE, SPVE_DOM},
    {"lineNumber", D_SPVE_LINE_NUMBER, SPVE_COUNT},
    {"originalPolicy", D_SPVE_ORIGINAL_POLICY, SPVE_DOM},
    {"referrer", D_SPVE_REFERRER, SPVE_USV},
    {"sample", D_SPVE_SAMPLE, SPVE_DOM},
    {"sourceFile", D_SPVE_SOURCE_FILE, SPVE_USV},
    {"statusCode", D_SPVE_STATUS_CODE, SPVE_COUNT},
    {"violatedDirective", D_SPVE_VIOLATED_DIRECTIVE, SPVE_DOM},
};
_Static_assert(sizeof(kSpveInit) / sizeof(kSpveInit[0]) == D_SPVE_FIELDS, "every field is an init member");

/* One member of the init, converted: a new reference, or JS_EXCEPTION. An
 * absent member is its default. statusCode is an unsigned short, and the
 * two positions are signed longs as Chrome has them (CSP3 writes unsigned
 * long; the capture's `spve` rows). Each wraps. */
static JSValue spve_init_member(os64_dom_t *dom, JSContext *ctx, JSValueConst init, int i)
{
    JSValue value = JS_IsObject(init) ? d_dictionary_get(ctx, init, kSpveInit[i].name) : JS_UNDEFINED;
    if (JS_IsException(value)) return value;
    if (JS_IsUndefined(value)) {
        if (kSpveInit[i].type == SPVE_COUNT) return JS_NewInt32(ctx, 0);
        return JS_NewString(ctx, kSpveInit[i].type == SPVE_DISPOSITION ? "enforce" : "");
    }
    JSValue answer;
    if (kSpveInit[i].type == SPVE_COUNT) {
        int32_t n = 0;
        answer = JS_ToInt32(ctx, &n, value) < 0 ? JS_EXCEPTION
            : JS_NewInt32(ctx, kSpveInit[i].field == D_SPVE_STATUS_CODE ? (uint16_t)n : n);
    } else if (kSpveInit[i].type == SPVE_USV) {
        DString text;
        bool converted = d_string_text(dom, ctx, value, &text, true);
        answer = converted ? JS_NewStringLen(ctx, text.data, text.length) : JS_EXCEPTION;
        if (converted) d_string_free(dom, &text);
    } else {
        answer = JS_ToString(ctx, value);
    }
    JS_FreeValue(ctx, value);
    if (kSpveInit[i].type == SPVE_DISPOSITION && JS_IsString(answer)) {
        /* The whole string is the enum value: a NUL and more after a word
         * is no value. */
        size_t length = 0;
        const char *word = JS_ToCStringLen(ctx, &length, answer);
        bool known = word != NULL && length == os64_strlen(word) &&
                     (os64_streq(word, "enforce") || os64_streq(word, "report"));
        if (word == NULL) {
            JS_FreeValue(ctx, answer);
            return JS_EXCEPTION;
        }
        if (!known) {
            /* Chrome's words: tools/tt_captures, the strings page. */
            d_throw_enum(ctx, "Failed to construct 'SecurityPolicyViolationEvent': ", "disposition",
                         "SecurityPolicyViolationEventInit", "SecurityPolicyViolationEventDisposition", word, length);
            JS_FreeCString(ctx, word);
            JS_FreeValue(ctx, answer);
            return JS_EXCEPTION;
        }
        JS_FreeCString(ctx, word);
    }
    return answer;
}

/* new SecurityPolicyViolationEvent(type, init): EventInit's members, then
 * its own in kSpveInit's order, into a field record the event holds. */
JSValue d_spve_construct(JSContext *ctx, JSValueConst new_target, int argc, JSValueConst *argv)
{
    os64_dom_t *dom = d_binding(ctx);
    if (dom == NULL) return JS_EXCEPTION;
    /* The type is required, refused in Chrome's words under its dialect
     * (the capture's `new` row). */
    if (argc < 1)
        return JS_ThrowTypeError(ctx, JS_GetErrorDialect(ctx) == JS_ERROR_DIALECT_V8
            ? "Failed to construct 'SecurityPolicyViolationEvent': 1 argument required, but only 0 present."
            : "SecurityPolicyViolationEvent needs a type");
    JSValue own = d_family_prototype(dom, ctx, "SecurityPolicyViolationEvent");
    if (JS_IsException(own)) return own;
    JSValue object = constructed_event(dom, ctx, new_target, argc, argv, own);
    JS_FreeValue(ctx, own);
    if (JS_IsException(object)) return object;
    JSValue fields = JS_NewObjectProto(ctx, JS_NULL);
    JSValueConst init = argc > 1 ? argv[1] : JS_UNDEFINED;
    bool failed = JS_IsException(fields);
    for (int i = 0; !failed && i < D_SPVE_FIELDS; i++) {
        JSValue value = spve_init_member(dom, ctx, init, i);
        failed = JS_IsException(value) ||
                 JS_DefinePropertyValueUint32(ctx, fields, kSpveInit[i].field, value, JS_PROP_C_W_E) < 0;
    }
    if (failed) {
        JS_FreeValue(ctx, fields);
        JS_FreeValue(ctx, object);
        return JS_EXCEPTION;
    }
    DEvent *event = JS_GetOpaque(object, dom->event_class);
    event->spve_event = true;
    event->bubbles = true;
    event->cancelable = false;
    event->composed = true;
    JS_FreeValue(ctx, event->detail[0]);
    event->detail[0] = fields;
    return object;
}

JSValue d_spve_event_new(os64_dom_t *dom, JSContext *ctx, JSValue fields[D_SPVE_FIELDS])
{
    JSValue prototype = d_family_make(dom, ctx, D_FAMILY_TRUSTED_TYPES) < 0 ? JS_EXCEPTION
        : d_family_prototype(dom, ctx, "SecurityPolicyViolationEvent");
    JSValue object = JS_IsException(prototype) ? JS_EXCEPTION
        : d_event_new_proto(dom, ctx, prototype, "securitypolicyviolation", true, false, true);
    JS_FreeValue(ctx, prototype);
    JSValue record = JS_IsException(object) ? JS_EXCEPTION : JS_NewObjectProto(ctx, JS_NULL);
    bool failed = JS_IsException(record);
    for (int i = 0; i < D_SPVE_FIELDS; i++) {
        JSValue value = fields[i];
        if (failed) JS_FreeValue(ctx, value);
        else failed = JS_IsException(value) ||
                      JS_DefinePropertyValueUint32(ctx, record, (uint32_t)i, value, JS_PROP_C_W_E) < 0;
    }
    if (failed) {
        JS_FreeValue(ctx, record);
        JS_FreeValue(ctx, object);
        return JS_EXCEPTION;
    }
    DEvent *event = JS_GetOpaque(object, dom->event_class);
    event->spve_event = true;
    event->composed = true;
    JS_FreeValue(ctx, event->detail[0]);
    event->detail[0] = record;
    return object;
}

JSValue d_spve_member(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv, int magic, JSValue *data)
{
    (void)argc; (void)argv;
    os64_dom_t *dom = d_callback(ctx, data, OS64_JS_ABI_ID);
    if (dom == NULL) return JS_EXCEPTION;
    DEvent *event = JS_GetOpaque(self, dom->event_class);
    if (event == NULL || !event->spve_event) return d_throw_receiver(ctx, "Illegal invocation");
    return JS_GetPropertyUint32(ctx, event->detail[0], (uint32_t)magic);
}

/* UI EVENTS (UI Events § 3 to 5 and its legacy § 8; HTML § 4.10.21.3's
 * SubmitEvent; CSSOM View § 12's MouseEvent, whose coordinates are doubles
 * and which has pageX and pageY): UIEvent and its derived interfaces, and
 * SubmitEvent, which inherits Event. Their attributes are the Event's own
 * record, so dispatch needs nothing new. A Modern Web row: with the switch
 * off none of them exists, and a host's mouse and key events carry their
 * fields as data (event_fields). PointerEvent and WheelEvent inherit
 * MouseEvent and share its coordinate/modifier record. Native pointer
 * dispatch and capture are provided by pointer.c. No host event is a
 * WheelEvent: yonder scrolls a page itself and dispatches no `wheel`
 * (DEBTS.md), so a page has the interface to name, construct and dispatch.
 * DragEvent and TextEvent remain absent. */

static const char *const kUINames[D_UI_KINDS] = {
    "", "UIEvent", "MouseEvent", "KeyboardEvent", "FocusEvent", "InputEvent", "CompositionEvent", "SubmitEvent",
    "PointerEvent", "WheelEvent"
};

/* EventModifierInit's members in its order, which is the order WebIDL reads
 * them in, each with the key getModifierState names it by. Bit i of
 * DEvent.modifiers is the table's row i. */
static const struct { const char *init, *key; } kModifiers[] = {
    {"altKey", "Alt"}, {"ctrlKey", "Control"}, {"metaKey", "Meta"}, {"modifierAltGraph", "AltGraph"},
    {"modifierCapsLock", "CapsLock"}, {"modifierFn", "Fn"}, {"modifierFnLock", "FnLock"},
    {"modifierHyper", "Hyper"}, {"modifierNumLock", "NumLock"}, {"modifierScrollLock", "ScrollLock"},
    {"modifierSuper", "Super"}, {"modifierSymbol", "Symbol"}, {"modifierSymbolLock", "SymbolLock"},
    {"shiftKey", "Shift"}
};
_Static_assert(sizeof(kModifiers) / sizeof(kModifiers[0]) <= 16, "the modifiers are a uint16_t's bits");
/* The four the old spellings (ctrlKey and the rest) read: their rows. */
enum { MOD_ALT = 0, MOD_CTRL = 1, MOD_META = 2, MOD_SHIFT = 13 };

/* The members, each on its interface's prototype; a getter or method's
 * magic is its interface (D_UI_*) times 256 plus the member. */
enum {
    UM_VIEW, UM_DETAIL, UM_WHICH, UM_INIT_UI,
    UM_SCREEN_X, UM_SCREEN_Y, UM_CLIENT_X, UM_CLIENT_Y, UM_PAGE_X, UM_PAGE_Y, UM_BUTTON, UM_BUTTONS,
    UM_RELATED, UM_ALT, UM_CTRL, UM_META, UM_SHIFT, UM_MODIFIER_STATE, UM_INIT_MOUSE,
    UM_KEY, UM_CODE, UM_LOCATION, UM_REPEAT, UM_COMPOSING, UM_CHAR_CODE, UM_KEY_CODE, UM_INIT_KEYBOARD,
    UM_DATA, UM_INPUT_TYPE, UM_DATA_TRANSFER, UM_TARGET_RANGES, UM_INIT_COMPOSITION,
    UM_POINTER_ID, UM_POINTER_TYPE, UM_PRIMARY, UM_WIDTH, UM_HEIGHT, UM_PRESSURE,
    UM_TANGENTIAL_PRESSURE, UM_TILT_X, UM_TILT_Y, UM_TWIST, UM_ALTITUDE, UM_AZIMUTH,
    UM_DELTA_X, UM_DELTA_Y, UM_DELTA_Z, UM_DELTA_MODE, UM_SOURCE_CAPS, UM_COALESCED, UM_PREDICTED
};

/* What a dictionary member or an init method's argument sets, each
 * converted as its IDL type says. The _LONG coordinates are
 * initMouseEvent's, longs where the dictionary's are doubles. */
enum {
    F_DETAIL, F_VIEW, F_MODIFIER, F_BUTTON, F_BUTTONS, F_CLIENT_X, F_CLIENT_Y, F_MOVEMENT_X,
    F_MOVEMENT_Y, F_RELATED, F_SCREEN_X, F_SCREEN_Y, F_SCREEN_X_LONG, F_SCREEN_Y_LONG, F_CLIENT_X_LONG, F_CLIENT_Y_LONG,
    F_CHAR_CODE, F_CODE, F_COMPOSING, F_KEY, F_KEY_CODE, F_LOCATION, F_REPEAT,
    F_INPUT_DATA, F_DATA_TRANSFER, F_INPUT_TYPE, F_TARGET_RANGES, F_DATA, F_SUBMITTER,
    F_POINTER_ID, F_POINTER_TYPE, F_PRIMARY, F_WIDTH, F_HEIGHT, F_PRESSURE,
    F_TANGENTIAL_PRESSURE, F_TILT_X, F_TILT_Y, F_TWIST, F_ALTITUDE, F_AZIMUTH,
    F_DELTA_X, F_DELTA_Y, F_DELTA_Z, F_DELTA_MODE, F_SOURCE_CAPS, F_COALESCED, F_PREDICTED
};
typedef struct { const char *name; uint8_t field, bit; } DUIMember;

/* Each init dictionary's own members, in WebIDL's reading order (by name;
 * a legacy partial dictionary's members join theirs). UIEventInit's come
 * before an inheriting one's, and EventModifierInit's (kModifiers) between
 * them for a MouseEventInit or a KeyboardEventInit. UIEventInit's legacy
 * `which` is not read: Chrome 159 never reads it, and a constructed
 * event's which is its button's or keyCode's or 0 whatever the dictionary
 * says (kit frames-f3/click T5_STATE.md § 1d). */
static const DUIMember kUIInit[] = {
    {"detail", F_DETAIL, 0}, {"sourceCapabilities", F_SOURCE_CAPS, 0}, {"view", F_VIEW, 0}
};
static const DUIMember kMouseInit[] = {
    {"button", F_BUTTON, 0}, {"buttons", F_BUTTONS, 0}, {"clientX", F_CLIENT_X, 0}, {"clientY", F_CLIENT_Y, 0},
    {"movementX", F_MOVEMENT_X, 0}, {"movementY", F_MOVEMENT_Y, 0},
    {"relatedTarget", F_RELATED, 0}, {"screenX", F_SCREEN_X, 0}, {"screenY", F_SCREEN_Y, 0}
};
static const DUIMember kPointerInit[] = {
    {"altitudeAngle", F_ALTITUDE, 0}, {"azimuthAngle", F_AZIMUTH, 0}, {"coalescedEvents", F_COALESCED, 0},
    {"height", F_HEIGHT, 0}, {"isPrimary", F_PRIMARY, 0}, {"pointerId", F_POINTER_ID, 0},
    {"pointerType", F_POINTER_TYPE, 0}, {"predictedEvents", F_PREDICTED, 0}, {"pressure", F_PRESSURE, 0},
    {"tangentialPressure", F_TANGENTIAL_PRESSURE, 0}, {"tiltX", F_TILT_X, 0},
    {"tiltY", F_TILT_Y, 0}, {"twist", F_TWIST, 0}, {"width", F_WIDTH, 0}
};
static const DUIMember kWheelInit[] = {
    {"deltaMode", F_DELTA_MODE, 0}, {"deltaX", F_DELTA_X, 0}, {"deltaY", F_DELTA_Y, 0}, {"deltaZ", F_DELTA_Z, 0}
};
static const DUIMember kKeyboardInit[] = {
    {"charCode", F_CHAR_CODE, 0}, {"code", F_CODE, 0}, {"isComposing", F_COMPOSING, 0}, {"key", F_KEY, 0},
    {"keyCode", F_KEY_CODE, 0}, {"location", F_LOCATION, 0}, {"repeat", F_REPEAT, 0}
};
static const DUIMember kFocusInit[] = {{"relatedTarget", F_RELATED, 0}};
static const DUIMember kInputInit[] = {
    {"data", F_INPUT_DATA, 0}, {"dataTransfer", F_DATA_TRANSFER, 0}, {"inputType", F_INPUT_TYPE, 0},
    {"isComposing", F_COMPOSING, 0}, {"targetRanges", F_TARGET_RANGES, 0}
};
static const DUIMember kCompositionInit[] = {{"data", F_DATA, 0}};
static const DUIMember kSubmitInit[] = {{"submitter", F_SUBMITTER, 0}};

/* The legacy init methods' arguments after cancelableArg, in order. */
static const DUIMember kUIArgs[] = {{NULL, F_VIEW, 0}, {NULL, F_DETAIL, 0}};
static const DUIMember kMouseArgs[] = {
    {NULL, F_VIEW, 0}, {NULL, F_DETAIL, 0}, {NULL, F_SCREEN_X_LONG, 0}, {NULL, F_SCREEN_Y_LONG, 0},
    {NULL, F_CLIENT_X_LONG, 0}, {NULL, F_CLIENT_Y_LONG, 0}, {NULL, F_MODIFIER, MOD_CTRL},
    {NULL, F_MODIFIER, MOD_ALT}, {NULL, F_MODIFIER, MOD_SHIFT}, {NULL, F_MODIFIER, MOD_META},
    {NULL, F_BUTTON, 0}, {NULL, F_RELATED, 0}
};
static const DUIMember kKeyboardArgs[] = {
    {NULL, F_VIEW, 0}, {NULL, F_KEY, 0}, {NULL, F_LOCATION, 0}, {NULL, F_MODIFIER, MOD_CTRL},
    {NULL, F_MODIFIER, MOD_ALT}, {NULL, F_MODIFIER, MOD_SHIFT}, {NULL, F_MODIFIER, MOD_META}
};
static const DUIMember kCompositionArgs[] = {{NULL, F_VIEW, 0}, {NULL, F_DATA, 0}};

/* Interface membership follows inheritance, MouseEvent's heirs through
 * MouseEvent: every UI kind but SubmitEvent is a UIEvent. */
static bool ui_implements(const DEvent *event, int kind)
{
    if (kind == D_UI_EVENT) return event->ui != D_UI_NONE && event->ui != D_UI_SUBMIT;
    if (kind == D_UI_MOUSE) return ui_is_mouse(event->ui);
    return event->ui == kind;
}

/* The UI kind whose prototype and interface `kind`'s inherit; D_UI_NONE
 * for Event's (UIEvent's and SubmitEvent's). */
static int ui_parent(int kind)
{
    if (kind == D_UI_EVENT || kind == D_UI_SUBMIT) return D_UI_NONE;
    return kind != D_UI_MOUSE && ui_is_mouse(kind) ? D_UI_MOUSE : D_UI_EVENT;
}

static void ui_set(JSContext *ctx, DEvent *event, int slot, JSValue value)
{
    JS_FreeValue(ctx, event->detail[slot]);
    event->detail[slot] = value;
}

/* A UI event's record as `kind`'s defaults leave it: its view,
 * relatedTarget and sourceCapabilities null, its strings "" (an
 * InputEvent's data null). -1 with an exception pending. */
static int ui_defaults(os64_dom_t *dom, JSContext *ctx, DEvent *event, int kind)
{
    (void)dom;
    bool texts = kind == D_UI_KEYBOARD || kind == D_UI_INPUT || kind == D_UI_COMPOSITION || kind == D_UI_POINTER;
    JSValue first = !texts ? JS_UNDEFINED : kind == D_UI_INPUT ? JS_NULL : JS_NewString(ctx, "");
    JSValue second = kind == D_UI_KEYBOARD || kind == D_UI_INPUT ? JS_NewString(ctx, "") : JS_UNDEFINED;
    if (JS_IsException(first) || JS_IsException(second)) {
        JS_FreeValue(ctx, first);
        JS_FreeValue(ctx, second);
        return -1;
    }
    event->ui = (uint8_t)kind;
    if (kind == D_UI_POINTER) { event->width = event->height = 1; event->altitude = 1.5707963267948966; }
    ui_set(ctx, event, U_VIEW, JS_NULL);
    ui_set(ctx, event, U_RELATED, JS_NULL);
    ui_set(ctx, event, U_TEXT, first);
    ui_set(ctx, event, U_TEXT2, second);
    ui_set(ctx, event, U_CAPS, JS_NULL);
    return 0;
}

/* ── InputDeviceCapabilities (the WICG's Input Device Capabilities) ──────
 * One instance a window: Chrome 159 gives every event of a person's
 * mouse and keyboard in a window the same object, and a frame's events
 * another, of its own realm (kit frames-f3/click ITEM8_STATE.md, S8). The
 * instance's one fact, firesTouchEvents, is its opaque word: 1 for false,
 * 2 for true, so no instance owns storage. */
static JSClassID caps_slot;

static const JSClassDef kCapsClass = {.class_name = "InputDeviceCapabilities"};

/* `value`'s firesTouchEvents word (1 or 2), or 0 when it is no
 * InputDeviceCapabilities. */
static uintptr_t caps_word(JSValueConst value)
{
    return (uintptr_t)JS_GetOpaque(value, os64_js_class_id(&caps_slot));
}

static JSValue caps_new(JSContext *ctx, JSValueConst prototype, bool touch)
{
    JSClassID id = os64_js_class_id(&caps_slot);
    JSValue object = JS_IsObject(prototype) ? JS_NewObjectProtoClass(ctx, prototype, id)
                                            : JS_NewObjectClass(ctx, (int)id);
    if (!JS_IsException(object)) JS_SetOpaque(object, (void *)(uintptr_t)(touch ? 2 : 1));
    return object;
}

/* The window's own instance, made at its first use (firesTouchEvents
 * false: yonder's pointer is a mouse). JS_NULL while no realm of the
 * runtime has registered the class; JS_EXCEPTION when making it failed.
 * Its prototype is the one this realm installed for the class, so it is
 * asked for only in a realm whose UI interfaces are installed. */
static JSValue caps_window(os64_dom_t *dom, JSContext *ctx)
{
    if (dom->input_caps == NULL) {
        if (!JS_IsRegisteredClass(dom->engine, os64_js_class_id(&caps_slot))) return JS_NULL;
        dom->input_caps = d_retain(dom, ctx, caps_new(ctx, JS_UNDEFINED, false));
        if (dom->input_caps == NULL) return JS_EXCEPTION;
    }
    return JS_DupValue(ctx, dom->input_caps->value);
}

/* new InputDeviceCapabilities(init): an InputDeviceCapabilitiesInit, whose
 * one member is read as a boolean; undefined and null are an empty
 * dictionary, anything else that is no object a TypeError. */
static JSValue caps_constructor(JSContext *ctx, JSValueConst new_target, int argc, JSValueConst *argv)
{
    bool touch = false;
    if (argc > 0 && !JS_IsUndefined(argv[0]) && !JS_IsNull(argv[0])) {
        if (!JS_IsObject(argv[0])) return JS_ThrowTypeError(ctx, "An InputDeviceCapabilitiesInit is a dictionary");
        JSValue member = d_dictionary_get(ctx, argv[0], "firesTouchEvents");
        if (JS_IsException(member)) return member;
        int flag = JS_IsUndefined(member) ? 0 : JS_ToBool(ctx, member);
        JS_FreeValue(ctx, member);
        if (flag < 0) return JS_EXCEPTION;
        touch = flag != 0;
    }
    JSValue prototype = JS_GetPropertyStr(ctx, new_target, "prototype");
    if (JS_IsException(prototype)) return prototype;
    JSValue object = caps_new(ctx, prototype, touch);
    JS_FreeValue(ctx, prototype);
    return object;
}

static JSValue caps_member(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv, int magic, JSValue *data)
{
    (void)argc, (void)argv, (void)magic;
    if (d_callback(ctx, data, OS64_JS_ABI_ID) == NULL) return JS_EXCEPTION;
    uintptr_t word = caps_word(self);
    if (word == 0) return JS_ThrowTypeError(ctx, "Expected an InputDeviceCapabilities");
    return JS_NewBool(ctx, word == 2);
}

/* The interface and its prototype on `global`: called with the UI event
 * interfaces, which are what carry an instance. */
static int caps_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global)
{
    JSClassID id = os64_js_class_id(&caps_slot);
    if (!JS_IsRegisteredClass(dom->engine, id) && JS_NewClass(dom->engine, id, &kCapsClass) < 0) return -1;
    DValue *prototype = d_retain(dom, ctx, JS_NewObject(ctx));
    if (prototype == NULL) return -1;
    JS_SetClassProto(ctx, id, JS_DupValue(ctx, prototype->value));
    if (d_accessor(dom, ctx, prototype->value, "firesTouchEvents", caps_member, 0, false) < 0) return -1;
    JSValue interface = d_interface_new(ctx, "InputDeviceCapabilities", 0, caps_constructor, prototype->value,
                                        JS_UNDEFINED);
    if (JS_IsException(interface)) return -1;
    return JS_DefinePropertyValueStr(ctx, global, "InputDeviceCapabilities", interface,
                                     JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE) < 0 ? -1 : 0;
}

/* Window? (a view): a Window identity, or null for undefined and null. */
static JSValue ui_view(os64_dom_t *dom, JSContext *ctx, JSValueConst value)
{
    if (JS_IsUndefined(value) || JS_IsNull(value)) return JS_NULL;
    os64_dom_t *window = ui_window(dom, value);
    if (window) return d_window_identity(window, ctx);
    return JS_ThrowTypeError(ctx, "A view is a Window or null");
}

/* EventTarget? (a relatedTarget): the window, a node or an Attr, a plain
 * target, or null. */
static JSValue ui_target(os64_dom_t *dom, JSContext *ctx, JSValueConst value)
{
    if (JS_IsUndefined(value) || JS_IsNull(value)) return JS_NULL;
    os64_dom_t *window = ui_window(dom, value);
    if (window) return d_window_identity(window, ctx);
    DValue *entry = NULL;
    int plain = plain_entry(dom, ctx, value, false, &entry);
    if (plain < 0) return JS_EXCEPTION;
    bool target = plain > 0 ||
        (JS_IsObject(value) && (JS_GetOpaque(value, dom->node_class) != NULL || d_is_attr(dom, value)));
    if (!target) return JS_ThrowTypeError(ctx, "A relatedTarget is an EventTarget or null");
    return JS_DupValue(ctx, value);
}

/* HTMLElement? (a submitter): an element in HTML's namespace, or null. */
static JSValue ui_submitter(os64_dom_t *dom, JSContext *ctx, JSValueConst value)
{
    if (JS_IsUndefined(value) || JS_IsNull(value)) return JS_NULL;
    DValue *entry = JS_IsObject(value) ? JS_GetOpaque(value, dom->node_class) : NULL;
    const os64_html_node_t *node = entry != NULL ? entry->node : NULL;
    if (node == NULL || node->kind != OS64_HTML_ELEMENT || node->ns != OS64_HTML_NS_HTML)
        return JS_ThrowTypeError(ctx, "A submitter is an HTML element or null");
    return JS_DupValue(ctx, value);
}

/* A restricted double: finite, or a TypeError. */
static int ui_double(JSContext *ctx, JSValueConst value, double *out)
{
    if (JS_ToFloat64(ctx, out, value) < 0) return -1;
    if (*out != *out || *out - *out != 0) {
        JS_ThrowTypeError(ctx, "A coordinate is a finite number");
        return -1;
    }
    return 0;
}

/* A sequence<PointerEvent> being made: WebIDL converts each value as the
 * iterator yields it, so the first that is no PointerEvent throws before
 * the next is asked for. Elements are defined on the array, never [[Set]],
 * so no setter a page put on Array.prototype runs. */
typedef struct { os64_dom_t *dom; JSValue list; uint32_t count; } PointerList;
static int pointer_list_add(void *opaque, JSContext *ctx, JSValueConst item)
{
    PointerList *adding = opaque;
    const DEvent *event = JS_GetOpaque(item, adding->dom->event_class);
    if (event == NULL || event->ui != D_UI_POINTER) {
        JS_ThrowTypeError(ctx, "A coalesced or predicted event is a PointerEvent");
        return -1;
    }
    if (adding->count == D_SEQUENCE_MAX) {
        JS_ThrowTypeError(ctx, "The sequence is longer than this browser takes");
        return -1;
    }
    return JS_DefinePropertyValueUint32(ctx, adding->list, adding->count++, JS_DupValue(ctx, item),
                                        JS_PROP_C_W_E) < 0 ? -1 : 0;
}

/* One member or argument, `value`, converted as `field`'s IDL type says
 * and set on `event` (`bit`: F_MODIFIER's row). -1 with an exception
 * pending, the member perhaps half-written (a number's conversion writes
 * before it fails): every caller converts into a record it then discards,
 * a constructor's new event or an init's scratch. */
static int ui_field(os64_dom_t *dom, JSContext *ctx, DEvent *event, int field, int bit, JSValueConst value)
{
    int32_t n = 0;
    int slot = U_TEXT;
    JSValue string;
    switch (field) {
    case F_POINTER_ID: return JS_ToInt32(ctx, &event->pointer_id, value);
    case F_TILT_X: event->orientation_given |= 1; return JS_ToInt32(ctx, &event->tilt_x, value);
    case F_TILT_Y: event->orientation_given |= 1; return JS_ToInt32(ctx, &event->tilt_y, value);
    case F_TWIST: return JS_ToInt32(ctx, &event->twist, value);
    case F_ALTITUDE: event->orientation_given |= 2; return ui_double(ctx, value, &event->altitude);
    case F_AZIMUTH: event->orientation_given |= 2; return ui_double(ctx, value, &event->azimuth);
    case F_DELTA_X: return ui_double(ctx, value, &event->delta_x);
    case F_DELTA_Y: return ui_double(ctx, value, &event->delta_y);
    case F_DELTA_Z: return ui_double(ctx, value, &event->delta_z);
    case F_DELTA_MODE: return JS_ToUint32(ctx, &event->delta_mode, value);
    case F_WIDTH: return ui_double(ctx, value, &event->width);
    case F_HEIGHT: return ui_double(ctx, value, &event->height);
    case F_PRESSURE: case F_TANGENTIAL_PRESSURE: {
        double v;
        if (ui_double(ctx, value, &v) < 0) return -1;
        float f = (float)v;
        if (f - f != 0) { JS_ThrowTypeError(ctx, "A pressure is a finite float"); return -1; }
        if (field == F_PRESSURE) event->pressure = f;
        else event->tangential_pressure = f;
        return 0;
    }
    case F_PRIMARY: event->is_primary = JS_ToBool(ctx, value) != 0; return 0;
    case F_DETAIL: return JS_ToInt32(ctx, &event->ui_detail, value);
    case F_CHAR_CODE: return JS_ToUint32(ctx, &event->char_code, value);
    case F_KEY_CODE: return JS_ToUint32(ctx, &event->key_code, value);
    case F_LOCATION: return JS_ToUint32(ctx, &event->location, value);
    case F_BUTTON: case F_BUTTONS:
    case F_SCREEN_X_LONG: case F_SCREEN_Y_LONG: case F_CLIENT_X_LONG: case F_CLIENT_Y_LONG:
        if (JS_ToInt32(ctx, &n, value) < 0) return -1;
        if (field == F_BUTTON) event->button = (int16_t)n;
        else if (field == F_BUTTONS) event->buttons = (uint16_t)n;
        else if (field == F_SCREEN_X_LONG) event->screen_x = n;
        else if (field == F_SCREEN_Y_LONG) event->screen_y = n;
        else if (field == F_CLIENT_X_LONG) event->client_x = n;
        else event->client_y = n;
        return 0;
    case F_SCREEN_X: return ui_double(ctx, value, &event->screen_x);
    case F_SCREEN_Y: return ui_double(ctx, value, &event->screen_y);
    case F_CLIENT_X: return ui_double(ctx, value, &event->client_x);
    case F_CLIENT_Y: return ui_double(ctx, value, &event->client_y);
    case F_MOVEMENT_X: return ui_double(ctx, value, &event->movement_x);
    case F_MOVEMENT_Y: return ui_double(ctx, value, &event->movement_y);
    case F_MODIFIER: case F_COMPOSING: case F_REPEAT: {
        int flag = JS_ToBool(ctx, value);
        if (flag < 0) return -1;
        if (field == F_COMPOSING) event->composing = flag != 0;
        else if (field == F_REPEAT) event->repeat = flag != 0;
        else event->modifiers = (uint16_t)(flag ? event->modifiers | 1u << bit : event->modifiers & ~(1u << bit));
        return 0;
    }
    case F_DATA_TRANSFER:
        if (!JS_IsNull(value) && !d_data_transfer_is(value)) {
            JS_ThrowTypeError(ctx, "An InputEvent's dataTransfer is a DataTransfer or null");
            return -1;
        }
        ui_set(ctx, event, U_RELATED, JS_DupValue(ctx, value));
        return 0;
    case F_TARGET_RANGES: {
        JSValue *items;
        size_t count;
        if (d_sequence(dom, ctx, value, D_SEQUENCE_MAX, &items, &count) < 0) return -1;
        d_sequence_free(ctx, items, count);
        if (count == 0) return 0;
        JS_ThrowTypeError(ctx, "An InputEvent's targetRanges are not kept by this browser");
        return -1;
    }
    case F_COALESCED: case F_PREDICTED: {
        /* sequence<PointerEvent>: kept as an array of the elements given,
         * each converted as the iterator yields it (pointer_list_add). */
        PointerList adding = {dom, JS_NewArray(ctx), 0};
        if (JS_IsException(adding.list)) return -1;
        if (d_sequence_each(dom, ctx, value, JS_UNDEFINED, pointer_list_add, &adding) < 0) {
            JS_FreeValue(ctx, adding.list);
            return -1;
        }
        JSValue list = adding.list;
        JSValue *keep = field == F_COALESCED ? &event->coalesced : &event->predicted;
        JS_FreeValue(ctx, *keep);
        *keep = list;
        return 0;
    }
    case F_SOURCE_CAPS:
        if (!JS_IsNull(value) && caps_word(value) == 0) {
            JS_ThrowTypeError(ctx, "A sourceCapabilities is an InputDeviceCapabilities or null");
            return -1;
        }
        string = JS_DupValue(ctx, value);
        slot = U_CAPS;
        break;
    case F_VIEW: string = ui_view(dom, ctx, value); slot = U_VIEW; break;
    case F_RELATED: string = ui_target(dom, ctx, value); slot = U_RELATED; break;
    case F_SUBMITTER: string = ui_submitter(dom, ctx, value); slot = U_RELATED; break;
    case F_INPUT_DATA: string = JS_IsNull(value) ? JS_NULL : JS_ToString(ctx, value); break;
    case F_CODE: case F_INPUT_TYPE: string = JS_ToString(ctx, value); slot = U_TEXT2; break;
    default: string = JS_ToString(ctx, value); break;     /* F_KEY, F_DATA */
    }
    if (JS_IsException(string)) return -1;
    ui_set(ctx, event, slot, string);
    return 0;
}

/* `init`'s members in `members`, each read and converted before the next
 * is read; one undefined keeps its default. */
static int ui_read(os64_dom_t *dom, JSContext *ctx, DEvent *event, JSValueConst init, const DUIMember *members,
                   size_t count)
{
    for (size_t i = 0; i < count; i++) {
        JSValue value = d_dictionary_get(ctx, init, members[i].name);
        if (JS_IsException(value)) return -1;
        int result = JS_IsUndefined(value) ? 0 : ui_field(dom, ctx, event, members[i].field, members[i].bit, value);
        JS_FreeValue(ctx, value);
        if (result < 0) return -1;
    }
    return 0;
}

/* A UI event's init dictionary past EventInit, as WebIDL reads an inherited
 * one: UIEventInit's members, then EventModifierInit's for a mouse or key
 * event, then its own. */
static int ui_read_init(os64_dom_t *dom, JSContext *ctx, DEvent *event, JSValueConst init, int kind)
{
    if (kind != D_UI_SUBMIT && ui_read(dom, ctx, event, init, kUIInit, sizeof(kUIInit) / sizeof(kUIInit[0])) < 0)
        return -1;
    for (size_t i = 0; (ui_is_mouse(kind) || kind == D_UI_KEYBOARD) && i < sizeof(kModifiers) / sizeof(kModifiers[0]);
         i++) {
        const DUIMember modifier = {kModifiers[i].init, F_MODIFIER, (uint8_t)i};
        if (ui_read(dom, ctx, event, init, &modifier, 1) < 0) return -1;
    }
    switch (kind) {
    case D_UI_POINTER:
        if (ui_read(dom, ctx, event, init, kMouseInit, sizeof(kMouseInit) / sizeof(kMouseInit[0])) < 0) return -1;
        return ui_read(dom, ctx, event, init, kPointerInit, sizeof(kPointerInit) / sizeof(kPointerInit[0]));
    case D_UI_WHEEL:
        if (ui_read(dom, ctx, event, init, kMouseInit, sizeof(kMouseInit) / sizeof(kMouseInit[0])) < 0) return -1;
        return ui_read(dom, ctx, event, init, kWheelInit, sizeof(kWheelInit) / sizeof(kWheelInit[0]));
    case D_UI_MOUSE: return ui_read(dom, ctx, event, init, kMouseInit, sizeof(kMouseInit) / sizeof(kMouseInit[0]));
    case D_UI_KEYBOARD:
        return ui_read(dom, ctx, event, init, kKeyboardInit, sizeof(kKeyboardInit) / sizeof(kKeyboardInit[0]));
    case D_UI_FOCUS: return ui_read(dom, ctx, event, init, kFocusInit, 1);
    case D_UI_INPUT: return ui_read(dom, ctx, event, init, kInputInit, sizeof(kInputInit) / sizeof(kInputInit[0]));
    case D_UI_COMPOSITION: return ui_read(dom, ctx, event, init, kCompositionInit, 1);
    case D_UI_SUBMIT: return ui_read(dom, ctx, event, init, kSubmitInit, 1);
    default: return 0;
    }
}

/* PE3 orientation conversion. A supplied member in each family leaves both
 * families independent; within a family an omitted member keeps its default. */
static void pointer_orientation(DEvent *e)
{
    const double pi = 3.14159265358979323846, half = pi/2, degree = pi/180;
    if (e->orientation_given == 1) {
        double x = e->tilt_x * degree, y = e->tilt_y * degree;
        bool edge = e->tilt_x == 90 || e->tilt_x == -90 || e->tilt_y == 90 || e->tilt_y == -90;
        if (!e->tilt_x) e->azimuth = e->tilt_y > 0 ? half : e->tilt_y < 0 ? 3*half : 0;
        else if (!e->tilt_y) e->azimuth = e->tilt_x < 0 ? pi : 0;
        else if (edge) e->azimuth = 0;
        else { e->azimuth = atan2(tan(y), tan(x)); if (e->azimuth < 0) e->azimuth += 2*pi; }
        if (edge) e->altitude = 0;
        else if (!e->tilt_x) e->altitude = half - fabs(y);
        else if (!e->tilt_y) e->altitude = half - fabs(x);
        else { double tx = tan(x), ty = tan(y); e->altitude = atan(1/sqrt(tx*tx+ty*ty)); }
    } else if (e->orientation_given == 2) {
        double x = 0, y = 0, a = e->azimuth;
        if (e->altitude == 0) {
            if (a == 0 || a == 2*pi) x = 90;
            else if (a == half) y = 90;
            else if (a == pi) x = -90;
            else if (a == 3*half) y = -90;
            else if (a > 0 && a < 2*pi) {
                x = a < half || a > 3*half ? 90 : -90;
                y = a < pi ? 90 : -90;
            }
        } else {
            double t = tan(e->altitude);
            x = atan(cos(a)/t)/degree; y = atan(sin(a)/t)/degree;
        }
        e->tilt_x = (int32_t)floor(x+0.5); e->tilt_y = (int32_t)floor(y+0.5);
    }
}

/* new UIEvent(type, init) and the rest: the Event made (EventInit's
 * members read), then the record's defaults, then the rest of the
 * dictionary. pageX and pageY are clientX and clientY: CSSOM View adds the
 * view's scroll offset outside a dispatch, which this binding leaves out
 * (DEBTS.md). */
static JSValue ui_construct(JSContext *ctx, JSValueConst new_target, int argc, JSValueConst *argv, int kind)
{
    os64_dom_t *dom = d_binding(ctx);
    if (dom == NULL) return JS_EXCEPTION;
    JSValue object = constructed_event(dom, ctx, new_target, argc, argv, dom->ui_prototypes[kind]->value);
    if (JS_IsException(object)) return object;
    DEvent *event = JS_GetOpaque(object, dom->event_class);
    int result = ui_defaults(dom, ctx, event, kind);
    if (result == 0 && argc > 1 && JS_IsObject(argv[1])) result = ui_read_init(dom, ctx, event, argv[1], kind);
    if (result < 0) {
        JS_FreeValue(ctx, object);
        return JS_EXCEPTION;
    }
    event->page_x = event->client_x;
    event->page_y = event->client_y;
    if (kind == D_UI_POINTER) pointer_orientation(event);
    return object;
}

static JSValue ui_event_constructor(JSContext *ctx, JSValueConst new_target, int argc, JSValueConst *argv)
{
    return ui_construct(ctx, new_target, argc, argv, D_UI_EVENT);
}
static JSValue mouse_event_constructor(JSContext *ctx, JSValueConst new_target, int argc, JSValueConst *argv)
{
    return ui_construct(ctx, new_target, argc, argv, D_UI_MOUSE);
}
static JSValue pointer_event_constructor(JSContext *ctx, JSValueConst new_target, int argc, JSValueConst *argv)
{
    return ui_construct(ctx, new_target, argc, argv, D_UI_POINTER);
}
static JSValue wheel_event_constructor(JSContext *ctx, JSValueConst new_target, int argc, JSValueConst *argv)
{
    return ui_construct(ctx, new_target, argc, argv, D_UI_WHEEL);
}
static JSValue keyboard_event_constructor(JSContext *ctx, JSValueConst new_target, int argc, JSValueConst *argv)
{
    return ui_construct(ctx, new_target, argc, argv, D_UI_KEYBOARD);
}
static JSValue focus_event_constructor(JSContext *ctx, JSValueConst new_target, int argc, JSValueConst *argv)
{
    return ui_construct(ctx, new_target, argc, argv, D_UI_FOCUS);
}
static JSValue input_event_constructor(JSContext *ctx, JSValueConst new_target, int argc, JSValueConst *argv)
{
    return ui_construct(ctx, new_target, argc, argv, D_UI_INPUT);
}
static JSValue composition_event_constructor(JSContext *ctx, JSValueConst new_target, int argc, JSValueConst *argv)
{
    return ui_construct(ctx, new_target, argc, argv, D_UI_COMPOSITION);
}
static JSValue submit_event_constructor(JSContext *ctx, JSValueConst new_target, int argc, JSValueConst *argv)
{
    return ui_construct(ctx, new_target, argc, argv, D_UI_SUBMIT);
}

/* One of an init method's arguments, converted into `from`, moved onto
 * `to`. */
static void ui_take(JSContext *ctx, DEvent *to, DEvent *from, int field, int bit)
{
    int slot = -1;
    switch (field) {
    case F_VIEW: slot = U_VIEW; break;
    case F_RELATED: slot = U_RELATED; break;
    case F_KEY: case F_DATA: slot = U_TEXT; break;
    case F_DETAIL: to->ui_detail = from->ui_detail; break;
    case F_SCREEN_X_LONG: to->screen_x = from->screen_x; break;
    case F_SCREEN_Y_LONG: to->screen_y = from->screen_y; break;
    case F_CLIENT_X_LONG: to->client_x = from->client_x; break;
    case F_CLIENT_Y_LONG: to->client_y = from->client_y; break;
    case F_BUTTON: to->button = from->button; break;
    case F_LOCATION: to->location = from->location; break;
    case F_MODIFIER:
        to->modifiers = (uint16_t)((to->modifiers & ~(1u << bit)) | (from->modifiers & 1u << bit));
        break;
    default: break;
    }
    if (slot < 0) return;
    ui_set(ctx, to, slot, from->detail[slot]);
    from->detail[slot] = JS_UNDEFINED;
}

/* initUIEvent, initMouseEvent, initKeyboardEvent, initCompositionEvent
 * (UI Events § 8): every argument converted, in order, an argument left
 * out taking its default (a view and relatedTarget null, a string "",
 * zero, false), before the event changes, so one that throws leaves it as
 * it was; during a dispatch it then does nothing. Each sets what its
 * arguments name, initMouseEvent's pageX and pageY being its clientX and
 * clientY, and puts sourceCapabilities back to null, as Chrome 159's do
 * (kit frames-f3/click ITEM8_STATE.md, S17); nothing else changes. */
static JSValue ui_init(os64_dom_t *dom, JSContext *ctx, DEvent *event, int argc, JSValueConst *argv, int member)
{
    const DUIMember *args = member == UM_INIT_MOUSE ? kMouseArgs
                          : member == UM_INIT_KEYBOARD ? kKeyboardArgs
                          : member == UM_INIT_COMPOSITION ? kCompositionArgs : kUIArgs;
    size_t count = member == UM_INIT_MOUSE ? sizeof(kMouseArgs) / sizeof(kMouseArgs[0])
                 : member == UM_INIT_KEYBOARD ? sizeof(kKeyboardArgs) / sizeof(kKeyboardArgs[0])
                 : member == UM_INIT_COMPOSITION ? sizeof(kCompositionArgs) / sizeof(kCompositionArgs[0])
                 : sizeof(kUIArgs) / sizeof(kUIArgs[0]);
    const char *who = member == UM_INIT_MOUSE ? "initMouseEvent" : member == UM_INIT_KEYBOARD ? "initKeyboardEvent"
                    : member == UM_INIT_COMPOSITION ? "initCompositionEvent" : "initUIEvent";
    DInit init;
    if (event_init_read(ctx, argc, argv, who, &init) < 0) return JS_EXCEPTION;
    DEvent next;
    os64_memset(&next, 0, sizeof(next));
    for (int i = 0; i < D_EVENT_DETAILS; i++) next.detail[i] = JS_NULL;
    next.detail[U_TEXT] = JS_NewString(ctx, "");
    bool failed = JS_IsException(next.detail[U_TEXT]);
    for (size_t i = 0; !failed && i < count; i++) {
        int at = 3 + (int)i;
        if (at < argc && !JS_IsUndefined(argv[at]))
            failed = ui_field(dom, ctx, &next, args[i].field, args[i].bit, argv[at]) < 0;
    }
    if (!failed && !event->dispatching) {
        event_init_set(ctx, event, &init);
        for (size_t i = 0; i < count; i++) ui_take(ctx, event, &next, args[i].field, args[i].bit);
        ui_set(ctx, event, U_CAPS, JS_NULL);
        if (member == UM_INIT_MOUSE) {
            event->page_x = event->client_x;
            event->page_y = event->client_y;
        }
    }
    js_free(ctx, init.type);
    for (int i = 0; i < D_EVENT_DETAILS; i++) JS_FreeValue(ctx, next.detail[i]);
    return failed ? JS_EXCEPTION : JS_UNDEFINED;
}

static JSValue ui_modifier_state(JSContext *ctx, const DEvent *event, int argc, JSValueConst *argv)
{
    if (argc < 1) return JS_ThrowTypeError(ctx, "getModifierState needs a key");
    size_t length;
    const char *key = JS_ToCStringLen(ctx, &length, argv[0]);
    if (key == NULL) return JS_EXCEPTION;
    bool on = false;
    for (size_t i = 0; i < sizeof(kModifiers) / sizeof(kModifiers[0]); i++)
        if (os64_strlen(kModifiers[i].key) == length && os64_strcmp(key, kModifiers[i].key) == 0)
            on = (event->modifiers & 1u << i) != 0;
    JS_FreeCString(ctx, key);
    return JS_NewBool(ctx, on);
}

bool d_mouse_event_is(os64_dom_t *dom, JSValueConst value)
{
    const DEvent *event = JS_GetOpaque(value, dom->event_class);
    return event != NULL && ui_implements(event, D_UI_MOUSE);
}

/* offsetX and the rest (CSSOM View § 11.1; MEMBERS.md § The numbers a
 * mouse event carries): asked at each read, of the target's box as it is
 * then, so an event nobody reads costs no geometry at all. An event whose
 * target is an element of this binding cluster with a box measures offset
 * from that box's padding edge (its client rectangle's corner plus its own
 * border: one geometry read) and layer from the layer origin the provider
 * finds (one read whatever the depth); any other, never dispatched, or
 * read with no provider, answers its page position, as Chrome does. A
 * target outside the HTML namespace, an svg element or one inside it,
 * answers its page position too, as the geometry answer gives it no box:
 * there Chrome measures from the outer svg element's box (a DEBTS.md row).
 * A positionless event (DEvent) answers offset 0 wherever its target is,
 * and measures layer as any other. */
JSValue d_mouse_member(os64_dom_t *dom, JSContext *ctx, JSValueConst self, const os64_html_node_t *node, int magic,
                       int argc, JSValueConst *argv)
{
    (void)node, (void)argc, (void)argv;
    const DEvent *event = JS_GetOpaque(self, dom->event_class);
    if (magic == D_MOUSE_MOVEMENT_X || magic == D_MOUSE_MOVEMENT_Y)
        return JS_NewFloat64(ctx, magic == D_MOUSE_MOVEMENT_X ? event->movement_x : event->movement_y);
    bool x = magic == D_MOUSE_OFFSET_X || magic == D_MOUSE_LAYER_X;
    bool layer = magic == D_MOUSE_LAYER_X || magic == D_MOUSE_LAYER_Y;
    double page = x ? event->page_x : event->page_y;
    // A click no pointer placed has no point to measure: Blink answers its
    // offset 0 wherever its target is, and asks for no box to do it.
    if (!layer && event->positionless) return JS_NewFloat64(ctx, 0);
    DValue *entry = JS_GetOpaque(event->target, dom->node_class);
    const os64_html_node_t *target = entry != NULL ? entry->node : NULL;
    bool ours = target != NULL && (entry->dom == dom || (dom->cluster != NULL && entry->dom->cluster == dom->cluster));
    if (!ours || target->kind != OS64_HTML_ELEMENT || d_owner(dom, target)->geometry == NULL)
        return JS_NewFloat64(ctx, page);
    os64_dom_geometry_t box;
    if (d_geometry_read(dom, ctx, target, layer ? OS64_DOM_NEED_LAYER : OS64_DOM_NEED_ALL, &box).is == D_OWNER_THROWN)
        return JS_EXCEPTION;
    if (!box.boxed) return JS_NewFloat64(ctx, page);
    double client = x ? event->client_x : event->client_y;
    // Chrome 159's layer position: the client point less the layer's page
    // origin, so the view's scroll counts against it.
    if (layer) return JS_NewFloat64(ctx, client - (x ? box.layer_x : box.layer_y));
    return JS_NewFloat64(ctx, client - (x ? box.x + box.border_left : box.y + box.border_top));
}

/* A new array of `list`'s elements (an event's coalesced or predicted
 * list, which no page holds), or an empty one for none. Defined, never
 * [[Set]], as pointer_list_add's. */
static JSValue pointer_list(JSContext *ctx, JSValueConst list)
{
    JSValue copy = JS_NewArray(ctx);
    if (JS_IsException(copy) || JS_IsUndefined(list)) return copy;
    uint32_t length = 0;
    JSValue count = JS_GetPropertyStr(ctx, list, "length");
    int read = JS_IsException(count) ? -1 : JS_ToUint32(ctx, &length, count);
    JS_FreeValue(ctx, count);
    if (read < 0) {
        JS_FreeValue(ctx, copy);
        return JS_EXCEPTION;
    }
    for (uint32_t i = 0; i < length; i++)
        if (JS_DefinePropertyValueUint32(ctx, copy, i, JS_GetPropertyUint32(ctx, list, i), JS_PROP_C_W_E) < 0) {
            JS_FreeValue(ctx, copy);
            return JS_EXCEPTION;
        }
    return copy;
}

/* A host pointermove's or pointerrawupdate's coalesced sample for the
 * event's target now, made at the first call under that target and added
 * to event->coalesced: one trusted event copied from it, as Chrome 159
 * answers for a mouse (ITEM8_STATE.md, S10 and S18). The copy has the
 * event's type, time, view, coordinates, movement, buttons, modifiers and
 * pointer fields, and the event's target, which it keeps; it neither
 * bubbles nor can be canceled, is not composed, was never dispatched, its
 * detail is 0, its relatedTarget and sourceCapabilities null, and its own
 * lists empty (so a call on it makes no copy of its own). The sample, or
 * JS_EXCEPTION. */
static JSValue pointer_coalesce(os64_dom_t *dom, JSContext *ctx, DEvent *event)
{
    JSValue list = JS_IsUndefined(event->coalesced) ? JS_NewArray(ctx) : JS_DupValue(ctx, event->coalesced);
    if (JS_IsException(list)) return list;
    JSValue object = d_event_new_proto(dom, ctx, dom->ui_prototypes[D_UI_POINTER]->value, event->type, false, false,
                                       true);
    DEvent *copy = JS_IsException(object) ? NULL : JS_GetOpaque(object, dom->event_class);
    JSValue empty = copy == NULL || ui_defaults(dom, ctx, copy, D_UI_POINTER) < 0 ? JS_EXCEPTION : JS_NewArray(ctx);
    uint32_t at = 0;
    JSValue count = JS_IsException(empty) ? JS_EXCEPTION : JS_GetPropertyStr(ctx, list, "length");
    int read = JS_IsException(count) ? -1 : JS_ToUint32(ctx, &at, count);
    JS_FreeValue(ctx, count);
    if (read < 0 || JS_DefinePropertyValueUint32(ctx, list, at, JS_DupValue(ctx, object), JS_PROP_C_W_E) < 0) {
        JS_FreeValue(ctx, empty);
        JS_FreeValue(ctx, list);
        JS_FreeValue(ctx, object);
        return JS_EXCEPTION;
    }
    JS_FreeValue(ctx, copy->target);
    copy->target = JS_DupValue(ctx, event->target);
    copy->time = event->time;
    ui_set(ctx, copy, U_VIEW, JS_DupValue(ctx, event->detail[U_VIEW]));
    ui_set(ctx, copy, U_TEXT, JS_DupValue(ctx, event->detail[U_TEXT]));
    copy->modifiers = event->modifiers;
    copy->screen_x = event->screen_x;
    copy->screen_y = event->screen_y;
    copy->client_x = event->client_x;
    copy->client_y = event->client_y;
    copy->page_x = event->page_x;
    copy->page_y = event->page_y;
    copy->movement_x = event->movement_x;
    copy->movement_y = event->movement_y;
    copy->button = event->button;
    copy->buttons = event->buttons;
    copy->positionless = event->positionless;
    copy->pointer_id = event->pointer_id;
    copy->is_primary = event->is_primary;
    copy->width = event->width;
    copy->height = event->height;
    copy->pressure = event->pressure;
    copy->tangential_pressure = event->tangential_pressure;
    copy->tilt_x = event->tilt_x;
    copy->tilt_y = event->tilt_y;
    copy->twist = event->twist;
    copy->altitude = event->altitude;
    copy->azimuth = event->azimuth;
    copy->coalesced = empty;
    JS_FreeValue(ctx, event->coalesced);
    event->coalesced = list;
    return object;
}

/* getCoalescedEvents (Pointer Events § 4.1.3): the dictionary's list, or
 * for a host move a list of one sample, or none. A host move keeps one
 * sample per target it is asked under, and a sample's target never
 * changes: inside a shadow tree the call answers a sample targeting the
 * inner node, outside it and after the dispatch the one targeting the
 * host, so a sample a listener kept still names the target it was made
 * for (Chrome 159, kit frames-f3/click c3_r1.html's capture). */
static JSValue pointer_coalesced(os64_dom_t *dom, JSContext *ctx, DEvent *event)
{
    if (!event->coalesce_owed) return pointer_list(ctx, event->coalesced);
    JSValue sample = JS_UNDEFINED;
    uint32_t length = 0;
    if (!JS_IsUndefined(event->coalesced)) {
        JSValue count = JS_GetPropertyStr(ctx, event->coalesced, "length");
        int read = JS_IsException(count) ? -1 : JS_ToUint32(ctx, &length, count);
        JS_FreeValue(ctx, count);
        if (read < 0) return JS_EXCEPTION;
    }
    for (uint32_t i = 0; i < length && JS_IsUndefined(sample); i++) {
        JSValue item = JS_GetPropertyUint32(ctx, event->coalesced, i);
        DEvent *copy = JS_GetOpaque(item, dom->event_class);
        if (copy != NULL && JS_StrictEq(ctx, copy->target, event->target))
            sample = item;
        else
            JS_FreeValue(ctx, item);
    }
    if (JS_IsUndefined(sample)) sample = pointer_coalesce(dom, ctx, event);
    if (JS_IsException(sample)) return sample;
    JSValue list = JS_NewArray(ctx);
    if (JS_IsException(list) || JS_DefinePropertyValueUint32(ctx, list, 0, sample, JS_PROP_C_W_E) < 0) {
        if (JS_IsException(list)) JS_FreeValue(ctx, sample);
        JS_FreeValue(ctx, list);
        return JS_EXCEPTION;
    }
    return list;
}

static JSValue ui_member(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv, int magic, JSValue *data)
{
    os64_dom_t *dom = d_callback(ctx, data, OS64_JS_ABI_ID);
    if (dom == NULL) return JS_EXCEPTION;
    int kind = magic >> 8, member = magic & 0xff;
    DEvent *event = JS_GetOpaque(self, dom->event_class);
    if (event == NULL || !ui_implements(event, kind)) return JS_ThrowTypeError(ctx, "Expected a %s", kUINames[kind]);
    switch (member) {
    case UM_ALTITUDE: return JS_NewFloat64(ctx, event->altitude);
    case UM_AZIMUTH: return JS_NewFloat64(ctx, event->azimuth);
    case UM_POINTER_ID: return JS_NewInt32(ctx, event->pointer_id);
    case UM_POINTER_TYPE: return JS_DupValue(ctx, event->detail[U_TEXT]);
    case UM_PRIMARY: return JS_NewBool(ctx, event->is_primary);
    case UM_WIDTH: return JS_NewFloat64(ctx, event->width);
    case UM_HEIGHT: return JS_NewFloat64(ctx, event->height);
    case UM_PRESSURE: return JS_NewFloat64(ctx, event->pressure);
    case UM_TANGENTIAL_PRESSURE: return JS_NewFloat64(ctx, event->tangential_pressure);
    case UM_TILT_X: return JS_NewInt32(ctx, event->tilt_x);
    case UM_TILT_Y: return JS_NewInt32(ctx, event->tilt_y);
    case UM_TWIST: return JS_NewInt32(ctx, event->twist);
    case UM_DELTA_X: return JS_NewFloat64(ctx, event->delta_x);
    case UM_DELTA_Y: return JS_NewFloat64(ctx, event->delta_y);
    case UM_DELTA_Z: return JS_NewFloat64(ctx, event->delta_z);
    case UM_DELTA_MODE: return JS_NewUint32(ctx, event->delta_mode);
    case UM_VIEW: return JS_DupValue(ctx, event->detail[U_VIEW]);
    case UM_DETAIL: return JS_NewInt32(ctx, event->ui_detail);
    /* Blink's rule (kit frames-f3/click DESIGN_STATE.md § C1.D, T5_STATE.md
     * § 1d): a mouse family event's which is its stored button plus one, a
     * KeyboardEvent's its keyCode, any other's 0, trusted or constructed.
     * MouseEvent's button reads a stored -1 (none) as 0, where
     * PointerEvent's reads it as it is. */
    case UM_WHICH:
        return JS_NewUint32(ctx, ui_is_mouse(event->ui) ? (uint32_t)(event->button + 1)
                                 : ui_implements(event, D_UI_KEYBOARD) ? event->key_code : 0);
    case UM_SCREEN_X: return JS_NewFloat64(ctx, event->screen_x);
    case UM_SCREEN_Y: return JS_NewFloat64(ctx, event->screen_y);
    case UM_CLIENT_X: return JS_NewFloat64(ctx, event->client_x);
    case UM_CLIENT_Y: return JS_NewFloat64(ctx, event->client_y);
    case UM_PAGE_X: return JS_NewFloat64(ctx, event->page_x);
    case UM_PAGE_Y: return JS_NewFloat64(ctx, event->page_y);
    case UM_BUTTON: return JS_NewInt32(ctx, event->ui != D_UI_POINTER && event->button == -1 ? 0 : event->button);
    case UM_BUTTONS: return JS_NewInt32(ctx, event->buttons);
    case UM_RELATED: return JS_DupValue(ctx, event->detail[U_RELATED]);
    case UM_ALT: return JS_NewBool(ctx, (event->modifiers & 1u << MOD_ALT) != 0);
    case UM_CTRL: return JS_NewBool(ctx, (event->modifiers & 1u << MOD_CTRL) != 0);
    case UM_META: return JS_NewBool(ctx, (event->modifiers & 1u << MOD_META) != 0);
    case UM_SHIFT: return JS_NewBool(ctx, (event->modifiers & 1u << MOD_SHIFT) != 0);
    case UM_MODIFIER_STATE: return ui_modifier_state(ctx, event, argc, argv);
    case UM_KEY: case UM_DATA: return JS_DupValue(ctx, event->detail[U_TEXT]);
    case UM_CODE: case UM_INPUT_TYPE: return JS_DupValue(ctx, event->detail[U_TEXT2]);
    case UM_LOCATION: return JS_NewUint32(ctx, event->location);
    case UM_REPEAT: return JS_NewBool(ctx, event->repeat);
    case UM_COMPOSING: return JS_NewBool(ctx, event->composing);
    case UM_CHAR_CODE: return JS_NewUint32(ctx, event->char_code);
    case UM_KEY_CODE: return JS_NewUint32(ctx, event->key_code);
    case UM_SOURCE_CAPS:
        return JS_IsUndefined(event->detail[U_CAPS]) ? JS_NULL : JS_DupValue(ctx, event->detail[U_CAPS]);
    case UM_COALESCED: return pointer_coalesced(dom, ctx, event);
    case UM_PREDICTED: return pointer_list(ctx, event->predicted);
    case UM_DATA_TRANSFER: return JS_DupValue(ctx, event->detail[U_RELATED]);
    case UM_TARGET_RANGES: return JS_NewArray(ctx);
    case UM_INIT_UI: case UM_INIT_MOUSE: case UM_INIT_KEYBOARD: case UM_INIT_COMPOSITION:
        return ui_init(dom, ctx, event, argc, argv, member);
    default: return JS_ThrowTypeError(ctx, "Unknown UI event member");
    }
}

static int ui_kind_of(os64_dom_event_kind_t kind)
{
    switch (kind) {
    case OS64_DOM_EVENT_POINTER: return D_UI_POINTER;
    case OS64_DOM_EVENT_MOUSE: return D_UI_MOUSE;
    case OS64_DOM_EVENT_KEY: return D_UI_KEYBOARD;
    case OS64_DOM_EVENT_FOCUS: return D_UI_FOCUS;
    case OS64_DOM_EVENT_INPUT: return D_UI_INPUT;
    case OS64_DOM_EVENT_SUBMIT: return D_UI_SUBMIT;
    default: return D_UI_NONE;
    }
}

/* Whether a host event of `kind` carries the window's
 * InputDeviceCapabilities as its sourceCapabilities, as Chrome 159's do
 * (kit frames-f3/click ITEM8_STATE.md, S1 to S6 and S14 to S16): a mouse
 * event, a click, auxclick or contextmenu, and a key's events do; the
 * pointer family (the pointer* types and the capture events) does not, nor
 * a click no pointer placed (a key's); the focus events do when a person's
 * press or key moved the focus. The host sends no wheel event (S7). */
static bool ui_host_caps(const os64_dom_t *dom, const os64_dom_event_t *ev, int kind)
{
    static const char *const kCaptureEvents[] = {"gotpointercapture", "lostpointercapture"};
    switch (kind) {
    case D_UI_KEYBOARD: case D_UI_MOUSE: return true;
    case D_UI_FOCUS: return dom->focus_person;
    case D_UI_POINTER:
        if (ev->positionless || ev->type == NULL ||
            (os64_strlen(ev->type) >= 7 && os64_memcmp(ev->type, "pointer", 7) == 0))
            return false;
        for (size_t i = 0; i < sizeof(kCaptureEvents) / sizeof(kCaptureEvents[0]); i++)
            if (os64_strcmp(ev->type, kCaptureEvents[i]) == 0) return false;
        return true;
    default: return false;
    }
}

/* A host event as the UI event its kind names, trusted: its view the
 * window (a SubmitEvent has none), its other node its relatedTarget or
 * submitter (`which` is ui_member's to answer), its sourceCapabilities as
 * ui_host_caps says, and a pointermove or pointerrawupdate owing the samples
 * getCoalescedEvents answers (pointer_coalesced). An InputEvent's inputType
 * is the host's, "" when it names none, its dataTransfer null (that slot is
 * no node's: no drag or paste reaches a page), and its data null: the host does
 * not say what an edit inserted (DEBTS.md), and a KeyboardEvent's code is
 * "" for the same reason. */
static JSValue ui_host_event(os64_dom_t *dom, JSContext *ctx, const os64_dom_event_t *ev, int kind)
{
    JSValue object = d_event_new_at(dom, ctx, dom->ui_prototypes[kind]->value, ev->type, ev->bubbles,
                                    ev->cancelable, true, ev->at_us);
    if (JS_IsException(object)) return object;
    DEvent *event = JS_GetOpaque(object, dom->event_class);
    JSValue related = JS_NULL, key = JS_UNDEFINED, input_type = JS_UNDEFINED;
    bool failed = ui_defaults(dom, ctx, event, kind) < 0;
    if (!failed && ev->related != NULL && kind != D_UI_INPUT) related = d_wrap(dom, ctx, ev->related);
    if (!failed && kind == D_UI_KEYBOARD) key = JS_NewString(ctx, ev->key != NULL ? ev->key : "");
    if (!failed && kind == D_UI_INPUT && ev->input_type != NULL) input_type = JS_NewString(ctx, ev->input_type);
    if (failed || JS_IsException(related) || JS_IsException(key) || JS_IsException(input_type)) {
        JS_FreeValue(ctx, related);
        JS_FreeValue(ctx, key);
        JS_FreeValue(ctx, input_type);
        JS_FreeValue(ctx, object);
        return JS_EXCEPTION;
    }
    if (!JS_IsUndefined(input_type)) ui_set(ctx, event, U_TEXT2, input_type);
    if (ui_host_caps(dom, ev, kind)) {
        JSValue caps = caps_window(dom, ctx);
        if (JS_IsException(caps)) {
            JS_FreeValue(ctx, related);
            JS_FreeValue(ctx, key);
            JS_FreeValue(ctx, object);
            return JS_EXCEPTION;
        }
        ui_set(ctx, event, U_CAPS, caps);
    }
    if (kind != D_UI_SUBMIT) ui_set(ctx, event, U_VIEW, d_window_identity(dom, ctx));
    event->coalesce_owed = kind == D_UI_POINTER && ev->type != NULL &&
        (os64_strcmp(ev->type, "pointermove") == 0 || os64_strcmp(ev->type, "pointerrawupdate") == 0);
    ui_set(ctx, event, U_RELATED, related);
    event->ui_detail = ev->detail;
    if (ui_is_mouse(kind) || kind == D_UI_KEYBOARD)
        event->modifiers = (uint16_t)((ev->alt ? 1u << MOD_ALT : 0) | (ev->ctrl ? 1u << MOD_CTRL : 0) |
                                      (ev->meta ? 1u << MOD_META : 0) | (ev->shift ? 1u << MOD_SHIFT : 0));
    if (ui_is_mouse(kind)) {
        event->screen_x = ev->screen_x;
        event->screen_y = ev->screen_y;
        event->client_x = ev->client_x;
        event->client_y = ev->client_y;
        event->page_x = ev->page_coordinates ? ev->page_x : ev->client_x;
        event->page_y = ev->page_coordinates ? ev->page_y : ev->client_y;
        /* The host's button as it is, -1 for none: which and button are
         * read from it (ui_member's UM_WHICH). */
        event->button = (int16_t)ev->button;
        event->buttons = ev->buttons;
        event->positionless = ev->positionless;
        /* Movement is a move's alone, and the sample's being dispatched
         * (pointer.c): a click or a boundary event at the same sample has
         * none. */
        if (dom->pointer.running && ev->type != NULL &&
            (os64_strcmp(ev->type, "mousemove") == 0 || os64_strcmp(ev->type, "pointermove") == 0)) {
            event->movement_x = dom->pointer.movement_x;
            event->movement_y = dom->pointer.movement_y;
        }
    }
    if (kind == D_UI_POINTER) {
        JSValue type = JS_NewString(ctx, ev->pointer_type ? ev->pointer_type : "");
        if (JS_IsException(type)) { JS_FreeValue(ctx, object); return JS_EXCEPTION; }
        ui_set(ctx, event, U_TEXT, type);
        event->pointer_id = ev->pointer_id;
        event->is_primary = ev->is_primary;
        event->pressure = ev->pressure;
    }
    if (kind == D_UI_KEYBOARD) {
        ui_set(ctx, event, U_TEXT, key);
        event->key_code = ev->key_code;
        event->char_code = ev->char_code;
        event->repeat = ev->repeat;
    }
    return object;
}

JSValue d_click_event_new(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *node, JSValueConst origin)
{
    if (dom->ui_prototypes[D_UI_MOUSE] == NULL) return d_event_new(dom, ctx, "click", true, true, false);
    const DEvent *from = JS_GetOpaque(origin, dom->event_class);
    if (from != NULL && !ui_is_mouse(from->ui)) from = NULL;
    JSValue object = d_event_new_proto(dom, ctx, dom->ui_prototypes[D_UI_POINTER]->value, "click", true, true,
                                       from != NULL && from->trusted);
    if (JS_IsException(object)) return object;
    DEvent *event = JS_GetOpaque(object, dom->event_class);
    if (ui_defaults(dom, ctx, event, D_UI_POINTER) < 0) {
        JS_FreeValue(ctx, object);
        return JS_EXCEPTION;
    }
    event->pointer_id = -1;
    /* HTML's synthetic pointer event is composed. */
    event->composed = true;
    if (d_window_document(dom, node)) ui_set(ctx, event, U_VIEW, d_window_identity(dom, ctx));
    if (from != NULL) {
        /* Chrome 159 (FOCUS.md p10): a label's control hears the click the
         * label heard, its trust, its detail, its pointer's place and its
         * sourceCapabilities (ITEM8_STATE.md, S14). */
        ui_set(ctx, event, U_CAPS, JS_DupValue(ctx, from->detail[U_CAPS]));
        event->native_activation = from->native_activation;
        event->ui_detail = from->ui_detail;
        event->modifiers = from->modifiers;
        event->screen_x = from->screen_x;
        event->screen_y = from->screen_y;
        event->client_x = from->client_x;
        event->client_y = from->client_y;
        event->page_x = from->page_x;
        event->page_y = from->page_y;
        event->button = from->button;
        event->buttons = from->buttons;
        if (from->ui == D_UI_POINTER) {
            ui_set(ctx, event, U_TEXT, JS_DupValue(ctx, from->detail[U_TEXT]));
            event->pointer_id = from->pointer_id;
            event->is_primary = from->is_primary;
            event->pressure = from->pressure;
        }
    } else {
        /* element.click(): no pointer placed it, so Chrome 159 gives it
         * client and screen 0, page the window's scroll and offset 0
         * (kit frames-f3/click T5_STATE.md § 1f). A label's forwarded click
         * above keeps its origin's place and is measured. */
        event->positionless = true;
        if (d_window_document(dom, node)) {
            os64_dom_view_t view = d_view_now(dom);
            event->page_x = view.scroll_x;
            event->page_y = view.scroll_y;
        }
    }
    return object;
}

/* The submit a form's submission fires: trusted whatever started it (a
 * script's requestSubmit() too), as Chrome 159 and Firefox answer. It is
 * composed exactly when it has a submitter, which is Chrome's alone: HTML
 * fires it uncomposed, and so does Firefox (kit frames-f3/click,
 * chrome_c1_submit.txt against firefox_c1_submit.txt: button.click() and
 * requestSubmit(button) composed, requestSubmit() not). With the switch off
 * it is a plain Event with no submitter, uncomposed. */
JSValue d_submit_event_new(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *submitter)
{
    if (dom->ui_prototypes[D_UI_SUBMIT] == NULL) return d_event_new(dom, ctx, "submit", true, true, true);
    JSValue object = d_event_new_proto(dom, ctx, dom->ui_prototypes[D_UI_SUBMIT]->value, "submit", true, true,
                                       true);
    if (JS_IsException(object)) return object;
    DEvent *event = JS_GetOpaque(object, dom->event_class);
    JSValue by = submitter != NULL ? d_wrap(dom, ctx, submitter) : JS_NULL;
    if (JS_IsException(by) || ui_defaults(dom, ctx, event, D_UI_SUBMIT) < 0) {
        JS_FreeValue(ctx, by);
        JS_FreeValue(ctx, object);
        return JS_EXCEPTION;
    }
    ui_set(ctx, event, U_RELATED, by);
    event->composed = submitter != NULL;
    return object;
}

int d_ui_events_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global)
{
    static const struct { uint8_t kind, member; const char *name; int8_t argc; } kMembers[] = {
        /* argc -1: an attribute. */
        {D_UI_EVENT, UM_VIEW, "view", -1}, {D_UI_EVENT, UM_DETAIL, "detail", -1},
        {D_UI_EVENT, UM_SOURCE_CAPS, "sourceCapabilities", -1}, {D_UI_EVENT, UM_WHICH, "which", -1},
        {D_UI_EVENT, UM_INIT_UI, "initUIEvent", 1},
        {D_UI_MOUSE, UM_SCREEN_X, "screenX", -1}, {D_UI_MOUSE, UM_SCREEN_Y, "screenY", -1},
        {D_UI_MOUSE, UM_CLIENT_X, "clientX", -1}, {D_UI_MOUSE, UM_CLIENT_Y, "clientY", -1},
        {D_UI_MOUSE, UM_CLIENT_X, "x", -1}, {D_UI_MOUSE, UM_CLIENT_Y, "y", -1},
        {D_UI_MOUSE, UM_PAGE_X, "pageX", -1}, {D_UI_MOUSE, UM_PAGE_Y, "pageY", -1},
        {D_UI_MOUSE, UM_CTRL, "ctrlKey", -1}, {D_UI_MOUSE, UM_SHIFT, "shiftKey", -1},
        {D_UI_MOUSE, UM_ALT, "altKey", -1}, {D_UI_MOUSE, UM_META, "metaKey", -1},
        {D_UI_MOUSE, UM_BUTTON, "button", -1}, {D_UI_MOUSE, UM_BUTTONS, "buttons", -1},
        {D_UI_MOUSE, UM_RELATED, "relatedTarget", -1}, {D_UI_MOUSE, UM_MODIFIER_STATE, "getModifierState", 1},
        {D_UI_MOUSE, UM_INIT_MOUSE, "initMouseEvent", 1},
        {D_UI_KEYBOARD, UM_KEY, "key", -1}, {D_UI_KEYBOARD, UM_CODE, "code", -1},
        {D_UI_KEYBOARD, UM_LOCATION, "location", -1}, {D_UI_KEYBOARD, UM_CTRL, "ctrlKey", -1},
        {D_UI_KEYBOARD, UM_SHIFT, "shiftKey", -1}, {D_UI_KEYBOARD, UM_ALT, "altKey", -1},
        {D_UI_KEYBOARD, UM_META, "metaKey", -1}, {D_UI_KEYBOARD, UM_REPEAT, "repeat", -1},
        {D_UI_KEYBOARD, UM_COMPOSING, "isComposing", -1}, {D_UI_KEYBOARD, UM_CHAR_CODE, "charCode", -1},
        {D_UI_KEYBOARD, UM_KEY_CODE, "keyCode", -1}, {D_UI_KEYBOARD, UM_MODIFIER_STATE, "getModifierState", 1},
        {D_UI_KEYBOARD, UM_INIT_KEYBOARD, "initKeyboardEvent", 1},
        {D_UI_FOCUS, UM_RELATED, "relatedTarget", -1},
        {D_UI_INPUT, UM_DATA, "data", -1}, {D_UI_INPUT, UM_COMPOSING, "isComposing", -1},
        {D_UI_INPUT, UM_INPUT_TYPE, "inputType", -1}, {D_UI_INPUT, UM_DATA_TRANSFER, "dataTransfer", -1},
        {D_UI_INPUT, UM_TARGET_RANGES, "getTargetRanges", 0},
        {D_UI_COMPOSITION, UM_DATA, "data", -1}, {D_UI_COMPOSITION, UM_INIT_COMPOSITION, "initCompositionEvent", 1},
        {D_UI_SUBMIT, UM_RELATED, "submitter", -1},
        {D_UI_POINTER, UM_ALTITUDE, "altitudeAngle", -1}, {D_UI_POINTER, UM_AZIMUTH, "azimuthAngle", -1},
        {D_UI_POINTER, UM_POINTER_ID, "pointerId", -1}, {D_UI_POINTER, UM_POINTER_TYPE, "pointerType", -1},
        {D_UI_POINTER, UM_PRIMARY, "isPrimary", -1}, {D_UI_POINTER, UM_WIDTH, "width", -1},
        {D_UI_POINTER, UM_HEIGHT, "height", -1}, {D_UI_POINTER, UM_PRESSURE, "pressure", -1},
        {D_UI_POINTER, UM_TANGENTIAL_PRESSURE, "tangentialPressure", -1},
        {D_UI_POINTER, UM_TILT_X, "tiltX", -1}, {D_UI_POINTER, UM_TILT_Y, "tiltY", -1},
        {D_UI_POINTER, UM_TWIST, "twist", -1}, {D_UI_POINTER, UM_COALESCED, "getCoalescedEvents", 0},
        {D_UI_POINTER, UM_PREDICTED, "getPredictedEvents", 0},
        {D_UI_WHEEL, UM_DELTA_X, "deltaX", -1}, {D_UI_WHEEL, UM_DELTA_Y, "deltaY", -1},
        {D_UI_WHEEL, UM_DELTA_Z, "deltaZ", -1}, {D_UI_WHEEL, UM_DELTA_MODE, "deltaMode", -1},
    };
    static JSCFunction *const kConstructors[D_UI_KINDS] = {
        NULL, ui_event_constructor, mouse_event_constructor, keyboard_event_constructor, focus_event_constructor,
        input_event_constructor, composition_event_constructor, submit_event_constructor, pointer_event_constructor,
        wheel_event_constructor
    };
    JSValue event_prototype = JS_GetClassProto(ctx, dom->event_class);
    /* A parent comes before its heirs in D_UI_*'s order, so its prototype
     * is made first. */
    for (int kind = D_UI_EVENT; kind < D_UI_KINDS; kind++) {
        JSValueConst parent = ui_parent(kind) == D_UI_NONE ? (JSValueConst)event_prototype
                                                           : dom->ui_prototypes[ui_parent(kind)]->value;
        dom->ui_prototypes[kind] = d_retain(dom, ctx, JS_NewObjectProto(ctx, parent));
        if (dom->ui_prototypes[kind] == NULL) {
            JS_FreeValue(ctx, event_prototype);
            return -1;
        }
    }
    JS_FreeValue(ctx, event_prototype);
    /* The members marked [SecureContext] in their IDL, absent from an
     * insecure page's prototypes as in Chrome 159 (kit frames-f3/click
     * c3_r1.html's capture: getCoalescedEvents is, getPredictedEvents and
     * sourceCapabilities are not). */
    static const int kSecureOnly[] = {UM_COALESCED};
    bool secure = d_secure_context(dom);
    for (size_t i = 0; i < sizeof(kMembers) / sizeof(kMembers[0]); i++) {
        bool absent = false;
        for (size_t s = 0; !secure && s < sizeof(kSecureOnly) / sizeof(kSecureOnly[0]); s++)
            absent = absent || kMembers[i].member == kSecureOnly[s];
        if (absent) continue;
        JSValueConst prototype = dom->ui_prototypes[kMembers[i].kind]->value;
        int magic = kMembers[i].kind << 8 | kMembers[i].member;
        int result = kMembers[i].argc < 0
            ? d_accessor(dom, ctx, prototype, kMembers[i].name, ui_member, magic, false)
            : d_method(dom, ctx, prototype, kMembers[i].name, ui_member, kMembers[i].argc, magic);
        if (result < 0) return -1;
    }
    /* interfaces[D_UI_NONE] is Event's, which UIEvent and SubmitEvent
     * inherit. */
    JSValue interfaces[D_UI_KINDS];
    for (int kind = 0; kind < D_UI_KINDS; kind++) interfaces[kind] = JS_UNDEFINED;
    interfaces[D_UI_NONE] = JS_GetPropertyStr(ctx, global, "Event");
    int result = JS_IsException(interfaces[D_UI_NONE]) ? -1 : 0;
    for (int kind = D_UI_EVENT; result == 0 && kind < D_UI_KINDS; kind++) {
        JSValueConst parent = interfaces[ui_parent(kind)];
        interfaces[kind] = d_interface_new(ctx, kUINames[kind], 1, kConstructors[kind],
                                           dom->ui_prototypes[kind]->value, parent);
        if (JS_IsException(interfaces[kind]) ||
            JS_DefinePropertyValueStr(ctx, global, kUINames[kind], JS_DupValue(ctx, interfaces[kind]),
                                      JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE) < 0)
            result = -1;
    }
    /* KeyboardEvent's key locations, on its interface and its prototype. */
    static const char *const kLocations[] = {
        "DOM_KEY_LOCATION_STANDARD", "DOM_KEY_LOCATION_LEFT", "DOM_KEY_LOCATION_RIGHT", "DOM_KEY_LOCATION_NUMPAD"
    };
    JSValueConst holders[] = {interfaces[D_UI_KEYBOARD], dom->ui_prototypes[D_UI_KEYBOARD]->value};
    for (int i = 0; result == 0 && i < 4; i++)
        for (int h = 0; result == 0 && h < 2; h++)
            if (JS_DefinePropertyValueStr(ctx, holders[h], kLocations[i], JS_NewInt32(ctx, i), JS_PROP_ENUMERABLE) < 0)
                result = -1;
    /* WheelEvent's delta units, the same way. */
    static const char *const kDeltaModes[] = {"DOM_DELTA_PIXEL", "DOM_DELTA_LINE", "DOM_DELTA_PAGE"};
    JSValueConst wheel_holders[] = {interfaces[D_UI_WHEEL], dom->ui_prototypes[D_UI_WHEEL]->value};
    for (int i = 0; result == 0 && i < 3; i++)
        for (int h = 0; result == 0 && h < 2; h++)
            if (JS_DefinePropertyValueStr(ctx, wheel_holders[h], kDeltaModes[i], JS_NewInt32(ctx, i),
                                          JS_PROP_ENUMERABLE) < 0)
                result = -1;
    for (int kind = 0; kind < D_UI_KINDS; kind++) JS_FreeValue(ctx, interfaces[kind]);
    return result < 0 ? -1 : caps_install(dom, ctx, global);
}

/* ── EventTarget and Window, their names (0f's P1b) ─────────────────────
 * The levels are d_event_install's, there with the Modern Web surface on
 * or off; this row names them. `new EventTarget()` (and a subclass's
 * `super()`) makes a plain target whose entry is in the object, as an
 * AbortSignal's is; Window is an interface a page cannot construct. And an
 * interface object follows its prototype (WebIDL § 3.7.1): every global
 * interface whose prototype inherits EventTarget.prototype directly comes
 * to inherit EventTarget, Node's and the plain targets' alike, so the row
 * runs last, when they are all there. */

static JSClassID target_slot;

typedef struct {
    DValue target;              /* first: the plain target's entry, in the object */
} DTarget;

static void target_finalizer(JSRuntime *rt, JSValue value)
{
    DTarget *t = JS_GetOpaque(value, os64_js_class_id(&target_slot));
    if (t == NULL) return;
    d_event_target_finalize(rt, &t->target);
    js_free_rt(rt, t);
}

static void target_mark(JSRuntime *rt, JSValueConst value, JS_MarkFunc *mark)
{
    DTarget *t = JS_GetOpaque(value, os64_js_class_id(&target_slot));
    if (t != NULL) d_event_target_mark(rt, &t->target, mark);
}

static JSValue target_construct(JSContext *ctx, JSValueConst new_target, int argc, JSValueConst *argv)
{
    (void)argc; (void)argv;
    os64_dom_t *dom = d_binding(ctx);
    if (dom == NULL) return JS_EXCEPTION;
    JSValue prototype = JS_GetPropertyStr(ctx, new_target, "prototype");
    if (JS_IsException(prototype)) return prototype;
    JSValue object = JS_NewObjectProtoClass(ctx, JS_IsObject(prototype) ? (JSValueConst)prototype
                                                                       : dom->event_target_prototype->value,
                                            os64_js_class_id(&target_slot));
    JS_FreeValue(ctx, prototype);
    if (JS_IsException(object)) return object;
    DTarget *t = js_mallocz(ctx, sizeof(*t));
    if (t == NULL) {
        JS_FreeValue(ctx, object);
        return JS_EXCEPTION;
    }
    d_event_target_init(dom, &t->target, object);
    JS_SetOpaque(object, t);
    return object;
}

/* Each global interface whose `prototype` inherits EventTarget.prototype
 * directly, and which itself still inherits Function.prototype, comes to
 * inherit `parent` (EventTarget). Only data properties are read: a getter
 * on the global is a page's to run, not the binding's. */
static int adopt_interfaces(os64_dom_t *dom, JSContext *ctx, JSValueConst global, JSValueConst parent)
{
    JSValue function = JS_GetPrototype(ctx, parent);   /* Function.prototype */
    if (JS_IsException(function)) return -1;
    JSPropertyEnum *names = NULL;
    uint32_t count = 0;
    int result = JS_GetOwnPropertyNames(ctx, &names, &count, global, JS_GPN_STRING_MASK) < 0 ? -1 : 0;
    for (uint32_t i = 0; result == 0 && i < count; i++) {
        JSPropertyDescriptor desc;
        int found = JS_GetOwnProperty(ctx, &desc, global, names[i].atom);
        if (found < 0) { result = -1; break; }
        if (found == 0) continue;
        JSValue value = desc.value;
        JS_FreeValue(ctx, desc.getter);
        JS_FreeValue(ctx, desc.setter);
        if ((desc.flags & JS_PROP_GETSET) == 0 && JS_IsFunction(ctx, value) &&
            JS_VALUE_GET_PTR(value) != JS_VALUE_GET_PTR(parent)) {
            JSValue own = JS_GetPrototype(ctx, value);
            JSValue prototype = JS_IsException(own) ? JS_EXCEPTION : JS_GetPropertyStr(ctx, value, "prototype");
            JSValue above = JS_IsObject(prototype) ? JS_GetPrototype(ctx, prototype) : JS_UNDEFINED;
            if (JS_IsException(own) || JS_IsException(prototype) || JS_IsException(above))
                result = -1;
            else if (JS_IsObject(above) && JS_VALUE_GET_PTR(above) == JS_VALUE_GET_PTR(dom->event_target_prototype->value) &&
                     JS_VALUE_GET_PTR(own) == JS_VALUE_GET_PTR(function) && JS_SetPrototype(ctx, value, parent) < 0)
                result = -1;
            JS_FreeValue(ctx, own);
            JS_FreeValue(ctx, prototype);
            JS_FreeValue(ctx, above);
        }
        JS_FreeValue(ctx, value);
    }
    if (names != NULL) JS_FreePropertyEnum(ctx, names, count);
    JS_FreeValue(ctx, function);
    return result;
}

/* The engine gives its global object an own `[Symbol.toStringTag]` of
 * "global", which would hide Window.prototype's; a window has none of its
 * own, so `String(window)` is "[object Window]". */
static int untag_global(JSContext *ctx, JSValueConst global)
{
    JSValue symbol = JS_GetPropertyStr(ctx, global, "Symbol");
    JSValue tag = JS_IsException(symbol) ? JS_EXCEPTION : JS_GetPropertyStr(ctx, symbol, "toStringTag");
    JS_FreeValue(ctx, symbol);
    if (!JS_IsSymbol(tag)) {
        JS_FreeValue(ctx, tag);
        return -1;
    }
    JSAtom key = JS_ValueToAtom(ctx, tag);
    JS_FreeValue(ctx, tag);
    if (key == JS_ATOM_NULL) return -1;
    int deleted = JS_DeleteProperty(ctx, global, key, 0);
    JS_FreeAtom(ctx, key);
    return deleted < 0 ? -1 : 0;
}

int d_targets_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global)
{
    static const JSClassDef definition = {.class_name = "EventTarget", .finalizer = target_finalizer,
                                          .gc_mark = target_mark};
    JSClassID id = os64_js_class_id(&target_slot);
    if (!JS_IsRegisteredClass(dom->engine, id) && JS_NewClass(dom->engine, id, &definition) < 0) return -1;
    JSValueConst target = dom->event_target_prototype->value;
    JS_SetClassProto(ctx, id, JS_DupValue(ctx, target));
    if (d_event_target(dom, ctx, target, id, NULL) < 0) return -1;
    JSValue event_target = d_interface_new(ctx, "EventTarget", 0, target_construct, target, JS_UNDEFINED);
    if (JS_IsException(event_target)) return -1;
    /* Window is a window's alone; a worker's own interfaces are adopted
     * below like every other. */
    JSValue window = d_is_worker(dom) ? JS_UNDEFINED
        : d_interface_new(ctx, "Window", 0, NULL, dom->window_prototype->value, event_target);
    if (JS_IsException(window) ||
        (!d_is_worker(dom) &&
         JS_DefinePropertyValueStr(ctx, global, "Window", window, JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE) < 0)) {
        JS_FreeValue(ctx, event_target);
        return -1;
    }
    if (JS_DefinePropertyValueStr(ctx, global, "EventTarget", JS_DupValue(ctx, event_target),
                                  JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE) < 0) {
        JS_FreeValue(ctx, event_target);
        return -1;
    }
    int adopted = adopt_interfaces(dom, ctx, global, event_target);
    JS_FreeValue(ctx, event_target);
    return adopted < 0 ? -1 : untag_global(ctx, global);
}
