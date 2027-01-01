#ifndef DOM_INTERNAL_H
#define DOM_INTERNAL_H

#include "dom/dom.h"
#include "inner_text.h"
#include "browsing_context.h"
#include "lifetime.h"
#include "navigation_authority.h"
#include "inert.h"
#include "os64/js_engine.h"
#include "os64/js_callbacks.h"
#include "way/csp.h"
#include "way/frame_policy.h"
#include "way/origin.h"
#include "way/sandbox.h"
#include "os64/mem.h"
#include "os64/str.h"
#include "quickjs.h"

#define D_BUCKETS 256
/* The autofocus candidates a binding keeps (focus.c § AUTOFOCUS): HTML's
 * list has no bound, but the flush takes the first that can be focused,
 * and a page inserting more before the first rendering update loses only
 * the later ones. */
#define D_AUTOFOCUS 16
/* HTML's PDF viewer plugins, and the MIME types each has (chrome.c). */
#define D_PDF_PLUGINS 5
#define D_PDF_TYPES 2
#define D_SET 0x1000
/* Function-data magic is signed 16-bit; member policy occupies positive bits. */
#define D_WINDOW_MEMBER 0x4000
#define D_WINDOW_CROSS 0x2000
/* The intrinsics the structured clone holds (clone.h's H_COUNT). */
#define D_CLONE_HELD 35
#include <canvas/canvas.h>
#include <dom/canvas.h>
#include <dom/media.h>
#include <dom/pointer.h>
#include <dom/windows.h>
#include <dom/workers.h>

/* The handles for windows a script opened that one holder keeps
 * (window_open.inc): a browsing context's, or a binding's that has none.
 * Weak: a handle unlists itself when it is collected, and a drain unlists
 * them all before the holder is freed. */
typedef struct DHandle DHandle;
typedef struct {
    DHandle *first;
    struct os64_dom_context *context;
    struct os64_dom *dom;
} DHandleList;

/* The lanes a runtime's ports hold on its links (message.c § A PORT CROSSES
 * A LINK): the cluster's, or a binding's own without one (d_lanes). `owed`
 * counts the entries whose PORT_CLOSE the host has not yet been asked for. */
typedef struct DLane DLane;
typedef struct {
    DLane *first;
    size_t owed;
} DLanes;

/* Embedded consumers of libdom's document listener. Registration happens
 * during binding construction, or later from outside any callback (the
 * sheets' consumer registers with its binding's first owned sheet);
 * callbacks borrow records and never enter JS. */
typedef struct DMutationConsumer {
    struct DMutationConsumer *next;
    void (*changed)(os64_dom_t *, const os64_html_change_t *);
} DMutationConsumer;
void d_mutation_register(os64_dom_t *, DMutationConsumer *,
                         void (*)(os64_dom_t *, const os64_html_change_t *));
void d_mutation_start(os64_dom_t *);
void d_mutation_stop(os64_dom_t *);

/* A row of a binding's held frame blob entries (os64_dom_t.frame_blobs):
 * the iframe, borrowed (browsing_context.inc says why that is sound), and
 * the entry its src named, held. A frame past the tree's bound is never
 * loaded, so the tree's bound is the table's. */
typedef struct {
    const os64_html_node_t *element;
    os64_dom_blob_t *blob;
} DFrameBlob;
#define D_FRAME_BLOBS_MAX WAY_FRAME_TREE_MAX

/* An iframe whose document's policies have changed since they mattered to
 * it (os64_dom_t.frame_policies), the element borrowed as a blob row's is:
 * the policies as they were when it was inserted, for its born document,
 * and as they were when its address was last asked for, each until the
 * host takes it. The document's referrer policy is one of them. */
typedef struct {
    const os64_html_node_t *element;
    way_csp_list_t *born, *asked;
    way_policy_t born_referrer, asked_referrer;
    bool born_taken;
} DFramePolicies;
int64_t d_non_negative(const char *);
JSValue d_computed_property(os64_dom_t *,JSContext *,const os64_html_node_t *,int32_t,const char *);
JSValue d_computed_color(os64_dom_t *, JSContext *, const os64_html_node_t *);
int d_canvas_install(os64_dom_t *, JSContext *, JSValueConst);

typedef struct DValue DValue;
/* performance.memory's last sample of its runtime's heap (performance.c
 * memory_sample): the three taken together, `taken` when a clock timed
 * them at `at_us`, and repeated by a read within 50 ms of it. Kept by the
 * runtime's cluster, or by a binding with none. */
typedef struct DMemorySample {
    uint64_t at_us;
    size_t used, total, limit;
    bool taken;
} DMemorySample;
void d_canvas_free(DValue *);
void d_canvas_sync(DValue *);
canvas_status_t d_canvas_prepare(DValue *);
os64_geometry_status_t d_canvas_allocate(void *,size_t,void **);
void d_canvas_release(void *,void *,size_t);
void d_image_changed(os64_dom_t *,const os64_html_change_t *);
/* An img wrapper's source changed: its decode() promises are rejected
 * (canvas_image.c). */
void d_image_decodes_changed(DValue *e);
/* `root`'s tree, `from`'s, has moved to another document, where HTML updates
 * each img's image data again: each is owed its load or error there, and the
 * decode() promises it keeps are rejected, as a change of source rejects
 * them. */
void d_images_adopted(os64_dom_t *from, const os64_html_node_t *root);
JSValue d_image_dimension(os64_dom_t *, JSContext *, const os64_html_node_t *, bool height);
int d_canvas_images_install(os64_dom_t *,JSContext *,JSValueConst);
JSValue d_canvas_result(JSContext *,canvas_status_t);
int d_canvas_text_install(os64_dom_t *,JSContext *,JSValueConst,JSValueConst);
int d_path2d_install(os64_dom_t *,JSContext *,JSValueConst global);
void d_path2d_free(DValue *);
JSValue d_path2d_draw(JSContext *,DValue *context,DValue *path,canvas_path_operation_t,bool);
int d_canvas_paths_install(os64_dom_t *,JSContext *,JSValueConst);
int d_double_sequence(os64_dom_t *,JSContext *,JSValueConst,size_t,JSValue **,size_t *);
typedef struct DQuery DQuery;
typedef struct DListener DListener;
typedef struct DTimer DTimer;
typedef struct DTimerSites DTimerSites;
#define D_TIMER_SITE_PAST UINT16_MAX
/* A link in a chain of nodes on the C stack: the elements being clicked
 * (window.c's click) and the forms being submitted (window.c's submit,
 * validity.c's os64_dom_form_validate, and a host's submit event at a form
 * in os64_dom_dispatch). */
struct DClicking {
    const os64_html_node_t *node;
    const struct DClicking *next;
};
typedef struct DRequest DRequest;
typedef struct DClone DClone;
typedef struct DMessage DMessage;
typedef struct DIdle DIdle;
typedef struct DAnimation DAnimation;
typedef struct DActiveEvent { struct DActiveEvent *previous; JSValue value; } DActiveEvent;
/* The wrappers' prototypes, one per kind of node the binding tells apart
 * (node.c's d_node_install builds the chain). An HTML element is an
 * HTML_ELEMENT, or one of the HTML kinds when it has one of its own; an
 * element in the SVG namespace is an SVG, its wrapper's prototype refined
 * to its tag's interface by svg_geometry.c from the name-only table's
 * (name_only.c); an element in the MathML namespace is a MATHML, whatever
 * its name; an element of another namespace is an ELEMENT. A text
 * node is a TEXT and a comment a COMMENT, each under CHARACTER_DATA,
 * which no node is itself. ATTR is Attr's, which is a Node
 * and no tree node: no Node member is installed on it, and it shadows
 * every one with its own answer (attr.c). A kind comes after the kind it
 * inherits, which is the order the prototypes are made in. */
enum {
    D_PROTO_NODE, D_PROTO_DOCUMENT, D_PROTO_ELEMENT, D_PROTO_CHARACTER_DATA,
    D_PROTO_FRAGMENT, D_PROTO_DOCTYPE, D_PROTO_ATTR, D_PROTO_HTML_ELEMENT, D_PROTO_INPUT, D_PROTO_TEXTAREA, D_PROTO_SELECT,
    D_PROTO_BUTTON, D_PROTO_FORM, D_PROTO_IMAGE, D_PROTO_SCRIPT, D_PROTO_ANCHOR,
    D_PROTO_LINK, D_PROTO_IFRAME, D_PROTO_OPTION, D_PROTO_OPTGROUP,
    D_PROTO_TEXT, D_PROTO_COMMENT, D_PROTO_SVG, D_PROTO_TEMPLATE,
    D_PROTO_LABEL, D_PROTO_FIELDSET, D_PROTO_LEGEND, D_PROTO_OUTPUT, D_PROTO_STYLE,
    /* The element kinds whose members are reflections (0f's P6). */
    D_PROTO_META, D_PROTO_CANVAS, D_PROTO_UNKNOWN, D_PROTO_TIME, D_PROTO_DIV, D_PROTO_BODY, D_PROTO_OLIST,
    D_PROTO_HEAD, D_PROTO_DATA, D_PROTO_LI, D_PROTO_AREA, D_PROTO_BASE, D_PROTO_MAP, D_PROTO_MOD, D_PROTO_QUOTE,
    D_PROTO_TABLE_CELL, D_PROTO_TABLE_COL, D_PROTO_TABLE, D_PROTO_TABLE_ROW, D_PROTO_TABLE_SECTION, D_PROTO_ULIST,
    D_PROTO_BR, D_PROTO_DLIST, D_PROTO_DIRECTORY, D_PROTO_FONT, D_PROTO_HR, D_PROTO_HEADING, D_PROTO_HTML,
    D_PROTO_MENU, D_PROTO_PARAGRAPH, D_PROTO_PRE, D_PROTO_SPAN, D_PROTO_TABLE_CAPTION, D_PROTO_TITLE,
    D_PROTO_SOURCE,
    /* HTMLMediaElement's and HTMLAudioElement's (media.c), and
     * HTMLVideoElement's (video.c), the media row's. */
    D_PROTO_MEDIA, D_PROTO_AUDIO, D_PROTO_VIDEO,
    /* HTMLObjectElement's and HTMLEmbedElement's, the embedded content
     * row's (frames.c). */
    D_PROTO_OBJECT, D_PROTO_EMBED,
    /* HTMLFrameElement's and HTMLFrameSetElement's, the frameset row's
     * (frames.c). */
    D_PROTO_FRAME, D_PROTO_FRAMESET,
    /* MathMLElement's, under Element as SVGElement's is. */
    D_PROTO_MATHML, D_PROTO_COUNT
};
/* A set of kinds is a d_kinds_t, bit `kind` for each (D_KIND): the tables
 * that put a member on some kinds' prototypes. GCC's 128-bit integer, so a
 * set is still one value that `|`, `&` and `==` work on; more kinds than
 * its bits need another representation. */
__extension__ typedef unsigned __int128 d_kinds_t;
_Static_assert(D_PROTO_COUNT <= 128, "a set of prototype kinds is one d_kinds_t");
#define D_KIND(kind) ((d_kinds_t)1 << (kind))
/* The rows of the table of interfaces that are a name and no more
 * (name_only.c), and the SVG tag names with an interface of their own
 * (svg_geometry.c); each file asserts its table's length. A row index fits
 * a uint8_t. */
#define D_NAME_ONLY_ROWS 96
#define D_SVG_TAGS 63
_Static_assert(D_NAME_ONLY_ROWS <= 256, "a name-only row is a uint8_t");
/* The wrapper's base family; an SVG element's prototype is refined
 * separately (d_svg_prototype). */
int d_node_kind(const os64_html_node_t *node);
/* Its nodeType (node.c): libhtml's kind, a CDATA section's 4. */
int d_node_type(const os64_html_node_t *node);
/* A content attribute reflected as an IDL attribute (HTML § 2.6.1), by
 * one of HTML's rules: a string (null as "null", or as "" for WebIDL's
 * LegacyNullToEmptyString); a URL, read resolved, and base's href, read
 * against the document's own URL; a form's action; a boolean; an
 * enumerated one; and the integers, each with its own default and its own
 * answer to a value out of range — a non-negative long, a long, the
 * unsigned kinds, and a span's and a row span's clamps. A row is a member
 * on the kinds `on` names; d_reflection_get and d_reflection_set
 * (controls.c) read every rule. K_STRING_NULLABLE is WebIDL's DOMString?:
 * null while the attribute is absent, and a set of null or undefined
 * removes it; a
 * K_ENUM whose `missing` is NULL is nullable the same way. K_STEPS is a
 * member with HTML's own steps over its attribute, which members.c runs
 * itself (`number` names the steps); d_reflection_get never sees one. */
enum { K_STRING, K_STRING_NULL_EMPTY, K_URL, K_BASE_URL, K_FORM_ACTION, K_BOOLEAN, K_ENUM, K_LIMITED_LONG,
       K_LONG, K_UNSIGNED, K_LIMITED_UNSIGNED, K_UNSIGNED_FALLBACK, K_SPAN, K_ROW_SPAN, K_STRING_NULLABLE,
       K_STEPS };
typedef struct {
    const char *property, *attribute;
    uint8_t kind;
    d_kinds_t on;
    /* An enumerated attribute's keywords, and what it reads as missing and
     * as a value that is none of them. */
    const char *const *keywords;
    const char *missing, *invalid;
    /* An integer's default (a long's as an int32_t). */
    uint32_t number;
} DReflection;
JSValue d_reflection_get(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *node, const DReflection *row);
/* HTML § 2.3.4.1, the rules for parsing integers: ASCII whitespace, a
 * sign, digits. False when there is no integer or it is past a long's
 * range (mixin.c). */
bool d_parse_integer(const char *text, int32_t *out);
/* Each setter converts its value before it reads anything of the tree. */
JSValue d_reflection_set(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *node, const DReflection *row,
                         JSValueConst value);
/* The kind a kind's prototype inherits, as its interface inherits: Node's
 * for the node kinds, CharacterData's for TEXT and COMMENT, Element's for
 * HTMLElement and SVG, HTMLElement's for the HTML kinds; -1 for Node, which
 * inherits Object's. */
int d_proto_parent(int kind);
/* The counted event types, the ones os64_dom_listens counts and the
 * handler-attribute mask has a bit for (event.c names the uncounted
 * handler types, kUncounted, past D_EVENT_COUNT): the ones the host
 * dispatches; the three the
 * binding fires at window for a script's failures (report.c);
 * readystatechange, which the binding fires itself (document.c); message
 * and messageerror, which a posted message's task fires at window
 * (message.c); invalid, which constraint validation fires at a control
 * (validity.c); storage, which a storage write's task queues at the
 * page's other same-origin windows that listen for it (storage.c, so a
 * write with no listener queues nothing); and online, offline,
 * languagechange and prerenderingchange, whose handlers exist though
 * nothing here ever fires them (browsing.c and document.c say why). A
 * script may listen for any other type. The handler properties of the ones
 * from SCROLL on are the Modern Web arc's, there only with its switch on.
 * GlobalEventHandlers', WindowEventHandlers', the body's, Document's own
 * and the media elements' are installed together by event.c on all their
 * holders, in Chrome's order (§ THE RUNS), SLOTCHANGE's only with shadow
 * trees' switch too (observer.c fires it). A handler defined by a standard
 * that has an install of its own here, on an interface of its own or in a
 * partial one, is installed by that install with the rest of its members,
 * so it exists exactly when they do; one whose standard has none is
 * event.c's.
 * Fullscreen's view-step turn fires its two events (fullscreen.c).
 * Web Animations' update step fires the CSS animation events
 * (webanimation.c), and a media element's turn fires its media events
 * (media.c); whether anything makes a transition event is DEBTS.md's CSS
 * transitions row's to say.
 * A legacy webkit type is never made: a trusted event of its standard
 * twin is offered by that name where nothing heard it by its own
 * (event.c § THE LEGACY TYPES).
 * FOCUSIN and FOCUSOUT, which the focus's steps fire (focus.c), have a
 * content attribute and no IDL property: HTML names no on<type> for
 * either, and Chrome runs an element's onfocusin and onfocusout
 * attributes all the same; no accessor is made for either.
 * READYSTATECHANGE, VISIBILITYCHANGE and PRERENDERINGCHANGE are the
 * document's alone: HTML gives them an IDL property on Document and no
 * content attribute, so no element's on<type> attribute is a handler for
 * them. */
enum {
    D_EVENT_CLICK, D_EVENT_MOUSEDOWN, D_EVENT_MOUSEUP, D_EVENT_MOUSEOVER,
    D_EVENT_MOUSEOUT, D_EVENT_MOUSEMOVE, D_EVENT_KEYDOWN, D_EVENT_KEYPRESS,
    D_EVENT_KEYUP, D_EVENT_INPUT, D_EVENT_CHANGE, D_EVENT_SUBMIT, D_EVENT_RESET,
    D_EVENT_FOCUS, D_EVENT_BLUR, D_EVENT_LOAD, D_EVENT_SCROLL, D_EVENT_RESIZE,
    D_EVENT_POPSTATE, D_EVENT_HASHCHANGE, D_EVENT_ONLINE, D_EVENT_OFFLINE,
    D_EVENT_LANGUAGECHANGE, D_EVENT_ERROR, D_EVENT_UNHANDLEDREJECTION,
    D_EVENT_REJECTIONHANDLED, D_EVENT_READYSTATECHANGE, D_EVENT_VISIBILITYCHANGE,
    D_EVENT_PRERENDERINGCHANGE, D_EVENT_DOM_CONTENT_LOADED, D_EVENT_MESSAGE, D_EVENT_MESSAGEERROR,
    D_EVENT_INVALID, D_EVENT_POINTERDOWN, D_EVENT_POINTERUP, D_EVENT_POINTERMOVE,
    D_EVENT_POINTEROVER, D_EVENT_POINTEROUT, D_EVENT_POINTERENTER, D_EVENT_POINTERLEAVE,
    D_EVENT_POINTERCANCEL, D_EVENT_GOTPOINTERCAPTURE, D_EVENT_LOSTPOINTERCAPTURE,
    D_EVENT_MOUSEENTER, D_EVENT_MOUSELEAVE, D_EVENT_AUXCLICK, D_EVENT_SLOTCHANGE,
    D_EVENT_ANIMATIONSTART, D_EVENT_ANIMATIONEND, D_EVENT_ANIMATIONITERATION, D_EVENT_ANIMATIONCANCEL,
    D_EVENT_LOADSTART, D_EVENT_PROGRESS, D_EVENT_SUSPEND, D_EVENT_ABORT, D_EVENT_EMPTIED, D_EVENT_STALLED,
    D_EVENT_LOADEDMETADATA, D_EVENT_LOADEDDATA, D_EVENT_CANPLAY, D_EVENT_CANPLAYTHROUGH, D_EVENT_PLAYING,
    D_EVENT_WAITING, D_EVENT_SEEKING, D_EVENT_SEEKED, D_EVENT_ENDED, D_EVENT_DURATIONCHANGE, D_EVENT_TIMEUPDATE,
    D_EVENT_PLAY, D_EVENT_PAUSE, D_EVENT_RATECHANGE, D_EVENT_VOLUMECHANGE,
    D_EVENT_FULLSCREENCHANGE, D_EVENT_FULLSCREENERROR,
    D_EVENT_TRANSITIONRUN, D_EVENT_TRANSITIONSTART, D_EVENT_TRANSITIONEND, D_EVENT_TRANSITIONCANCEL,
    D_EVENT_WEBKIT_ANIMATIONSTART, D_EVENT_WEBKIT_ANIMATIONEND, D_EVENT_WEBKIT_ANIMATIONITERATION,
    D_EVENT_WEBKIT_TRANSITIONEND, D_EVENT_FOCUSIN, D_EVENT_FOCUSOUT, D_EVENT_STORAGE, D_EVENT_POINTERRAWUPDATE,
    D_EVENT_PAGESHOW, D_EVENT_PAGEHIDE, D_EVENT_UNLOAD,
    D_EVENT_COUNT
};
/* The UI event interfaces (event.c, 0f's P8): UI Events' UIEvent and the
 * interfaces that inherit it, HTML's SubmitEvent, which inherits Event,
 * and the two that inherit MouseEvent, PointerEvent and WheelEvent. An
 * event's record says which one it is (D_UI_NONE: none of them), and each
 * has a prototype on the binding with the Modern Web switch on. */
enum {
    D_UI_NONE, D_UI_EVENT, D_UI_MOUSE, D_UI_KEYBOARD, D_UI_FOCUS, D_UI_INPUT, D_UI_COMPOSITION,
    D_UI_SUBMIT, D_UI_POINTER, D_UI_WHEEL, D_UI_KINDS
};
/* What a DValue carries that most never need: an element's views, a
 * document's collections, canvas state and the rest of what one kind of
 * node or object asks for. A wrapper is made by the thousand and most hold
 * nothing here, so this record is made the first time something needs one
 * of its members (d_more) and read through d_more_peek, which answers an
 * empty record for an entry that has none. */
typedef struct DValueMore {
    DValue *style, *class_list, *rel_list, *for_list, *sandbox_list, *dataset, *attributes;
    /* Canvas bitmap and stable context identity belong to the element entry. */
    canvas_context_t *canvas;
    DValue *canvas_object;
    /* The canvas's GPUCanvasContext (webgpu.c). A canvas has one context's
     * kind for good, so this and canvas_object are never both set; nothing
     * can draw through it, so making one makes no bitmap: `canvas` is what
     * it is for a canvas with no context, a blank store once something
     * reads the canvas's pixels. */
    DValue *canvas_gpu;
    /* What getContext was asked for willReadFrequently (canvas.c). */
    bool canvas_read_frequently;
    canvas_gradient_t *canvas_gradient;
    struct DPath2D *canvas_path2d;
    bool canvas_reset_pending;
    /* On its binding's `canvases` (d_canvas_touch). */
    bool canvas_listed;
    /* Taken off `canvases` by a visit that found it out of the window's
     * tree; an insertion that brings it back touches it (canvas.c). */
    bool canvas_away;
    DQuery *children, *images, *forms, *links, *scripts, *elements;
    /* A select's options and selectedOptions, each made once ([SameObject]). */
    DQuery *options, *selected_options;
    /* A labelable element's labels, made once ([SameObject]). */
    DQuery *labels;
    /* A table's rows (`members`) and tBodies, a section's rows, a row's
     * cells and a map's areas, each made once ([SameObject], tables.c). */
    DQuery *members, *bodies;
    /* A document's styleSheets, made once ([SameObject]), and a `style` or
     * `link`'s CSSStyleSheet: made when first asked for, and made again
     * once that one Detaches (sheets.c, rules.c). */
    DQuery *style_sheets;
    /* A document's `all`, made at its first read ([SameObject], all.c). */
    DQuery *all;
    DValue *sheet;
    /* A constructed CSSStyleSheet's own entry: its text (adopted.c). */
    struct DSheetText *constructed;
    /* A CSSStyleSheet's own entry: its rules and state (rules.c). A rule
     * wrapper's own entry, and its style's: the rule it stands for. */
    struct DSheetRules *rules;
    struct DRule *rule;
    /* A document node's or shadow root's adoptedStyleSheets (adopted.c). */
    struct DAdopted *adopted;
    /* A control's, fieldset's or output's ValidityState, made once
     * ([SameObject], validity.c). */
    DValue *validity;
    /* An SVGGeometryElement's pathLength, its SVGAnimatedNumber, made once
     * ([SameObject], svg_geometry.c). */
    DValue *path_length;
    /* A file input's FileList (controls.c): made at the first read of
     * `files`, or the one a script set, and every read until it is set
     * again answers it. */
    DValue *files;
    /* A form's RadioNodeLists, one a name, each made once
     * (d_radio_list), as browsers answer `form.r === form.r`. */
    DQuery *radio_lists;
    /* An output's default value override (HTML § 4.10.12): its text when
     * `output_default_set`, d_alloc'd; else it has none. */
    char *output_default;
    size_t output_default_len;
    bool output_default_set;
    /* A document's DOMImplementation, made when first asked for. */
    DValue *implementation;
    /* Stable definition, even after adoption into another registry. */
    struct DDefinition *custom_definition;
    /* An iframe's: when a script last connected it or set or removed its
     * src while connected, on the host's clock, until the host takes it
     * (d_frame_act, os64_dom_frame_act_take); 0 for none. */
    uint64_t frame_act_us;
    /* An HTML or SVG element's [[CryptographicNonce]] (members.c): its
     * text when `nonce_set`, d_alloc'd, `nonce_length` bytes that may hold
     * a NUL; else the slot follows the nonce attribute, which every change
     * of it through libdom's door restores. */
    char *nonce;
    size_t nonce_length;
    bool nonce_set;
    /* An element's `part` DOMTokenList, made once ([SameObject], mixin.c). */
    DValue *part_list;
    /* An element's aria element reflections (members.c): an object with
     * no prototype, made at the first read or set of one, holding by
     * index the explicitly set elements' weak references and the cached
     * frozen arrays. A bit of
     * `aria_cleared` per slot says what was set there is cleared: its
     * attribute changed, or the reflection was set to null, since an
     * element was set there. */
    DValue *aria;
    uint8_t aria_cleared;
    /* An img's decode() promises waiting on its request (canvas_image.c):
     * an engine array of resolve and reject functions in pairs, made at the
     * first such call; `decodes_owed` is how many pairs. `image_changes`
     * counts the changes to its source, which a decode of an image already
     * complete compares at its microtask. `decodes_doomed`: a change came
     * with no script running to reject them, so the next report does.
     * `report_changes` is `image_changes` when the request's load or error
     * was taken for dispatch, and `report_armed` says decodes were kept
     * then: the settle that follows the event settles only those, so a
     * handler that changes the source and decodes again leaves its new
     * promise for its own request's report. */
    DValue *decodes;
    uint32_t decodes_owed, image_changes, report_changes;
    bool decodes_doomed, report_armed;
    /* A document Document.parseHTMLUnsafe made: it allows declarative
     * shadow roots, its parse's and a later open()'s (implementation.c).
     * Here and not in the DValue, which every node's wrapper pays for. */
    bool declarative_roots;
} DValueMore;
/* A wrapper, or another engine value the binding holds strongly: the
 * members an entry of any kind is likely to use, among them a node's
 * listener list, in the order listeners and handler slots were first
 * added, and its childNodes, which scripts ask of nodes of every kind; the
 * rest of what an entry can carry is in its DValueMore. A view's own entry holds the element it stands for as
 * `target`; so does an Attr's while it is attached (attr.c). */
struct DValue {
    JSValue value;
    DValue *next, *hash_next;
    const os64_html_node_t *node, *target;
    os64_dom_t *dom;
    DListener *listeners, *last_listener;
    DQuery *child_nodes;
    /* An Attr's own entry: its record (attr.c). Here and not in the
     * DValueMore because every Attr's entry has one. */
    struct DAttr *attr;
    /* Made by d_more, freed with the entry; NULL until then. */
    DValueMore *more;
    /* What kind of document a document's entry is (D_DOCUMENT_*). */
    uint8_t document_type;
    /* A DOMTokenList's own entry: the attribute it is over (D_TOKENS_*). */
    uint8_t tokens;
    bool image_reported;
    /* On its binding's `sweeps`: a listener of its was removed under a
     * dispatch and waits to be unlinked (event.c). */
    bool sweep_owed;
    /* A node wrapper's record whose object is gone, waiting to be swept: the
     * door (d_find) answers as if the node had no wrapper. */
    bool dead;
    /* An element's record that some Attr has been attached to (attr.c), so
     * its mark looks for them; never cleared. */
    bool attrs_attached;
    /* A style object's own entry: its D_STYLE_SHADOWED and
     * D_STYLE_LISTING bits (d_style_names). */
    uint8_t style_shadow;
    /* A plain target's entry IN THE OBJECT (d_event_target_init): this
     * record is the first member of the object's own state, outside the
     * registry; `value` is the object itself, not a reference; its
     * listeners' callbacks are traced by the object's gc_mark and freed
     * with it. `listeners_changed`, when the class sets it, is called after
     * a listener is added or removed or a handler set on it (an
     * AbortSignal's GC clause, abort.c); nothing else reads it. */
    bool engine_held;
    /* Plain engine-held targets use the listener hook; node wrappers use the
     * image generation; a view (a record with no node, kept by an element's
     * record: d_view_keep) and an attached Attr use `holder`, one count on
     * that element's wrapper object, which the view's class mark reports.
     * Sharing the slot keeps completion polling allocation free without
     * growing every node's wrapper. */
    union {
        void (*listeners_changed)(JSRuntime *rt, DValue *entry);
        uint64_t image_generation;
        void *holder;
    };
};
/* DValue.document_type: the window's document and createHTMLDocument's are
 * HTML documents; createDocument and `new Document()` make XML documents
 * (the latter as if made for no namespace), whose createElement
 * makes HTML elements when it was made for the HTML namespace
 * (application/xhtml+xml) and elements in no namespace otherwise. An SVG
 * one is an XML document made for the SVG namespace, which differs from
 * the rest only in its content type (image/svg+xml). */
enum { D_DOCUMENT_HTML = 0, D_DOCUMENT_XHTML, D_DOCUMENT_XML, D_DOCUMENT_SVG };
/* A live collection's record. A collection is held one of two ways:
 * - KEPT: a node's record keeps it ([SameObject]: childNodes, children, a
 *   form's elements), a view of that node (VIEWS): its registry value
 *   (`entry`) is the record's count, which d_node_mark reports, and it
 *   holds the keeper's wrapper (`holder`).
 * - SCRIPT'S: made fresh for each call (getElementsByTagName and its
 *   kin), so the object alone holds it. It holds its root's wrapper
 *   (`holder`), since the nodes it hands back are of that tree. Its
 *   finalizer marks it `dead`, and d_queries_sweep frees it outside any
 *   collection, because releasing its nodes may free them (libhtml
 *   collects at a release).
 * The class's mark reports `holder` and its finalizer releases it. Both
 * kinds are on dom->queries until freed. */
struct DQuery {
    os64_dom_t *dom;
    const os64_html_node_t *root, *owner;
    DQuery *next;
    DValue *entry;
    JSValue holder;
    bool dead;
    char *name, *folded, *named;
    /* The root's node document was an HTML document when the query was
     * made: an HTML element's name is then matched against `folded`. */
    bool html_document;
    unsigned kind;
    const os64_html_node_t **nodes;
    size_t count;
    uint64_t version;
    os64_html_document_t *observed_document;
    uint64_t state_version;     /* SELECTED_OPTIONS: the control state it was read at */
    bool descendants, elements;
    /* A NodeList (as_node_list): its entries are reached by index alone,
     * with no named properties, whatever its kind. */
    bool node_list;
    /* Set while a caller asks the engine for the object's ordinary own
     * properties alone: the exotic answers none of its own
     * (d_all_names). */
    bool ordinary_only;
    /* The next of its form's RadioNodeLists (DValue.radio_lists). */
    DQuery *radio_next;
};
/* One addEventListener registration, or a target's on<type> handler slot.
 * Its callback is the target object's (`engine`) or the registry's; drain
 * releases both kinds. A removed record keeps its place until no dispatch
 * can be walking it. */
struct DListener {
    DListener *next;
    os64_dom_t *owner, *callback_owner;
    JSValue callback;
    /* A captured record owns callback in listener-settings mode. */
    os64_js_callback_t captured;
    os64_js_realm_t *callback_entry;
    char *type;
    /* Handler slots only: the content attribute's text when last looked at
     * (NULL: absent), so a changed or removed attribute is noticed. */
    char *seen;
    /* Its type's handler kind (event.c's type_kind): a counted D_EVENT_*,
     * an uncounted type's past D_EVENT_COUNT, or -1. */
    int kind;
    uint8_t handler;
    bool capture, once, removed;
    /* `engine`: the callback is the target object's, traced by its class's
     * mark (a node wrapper's, a plain target's) and freed with it, and not
     * one of the registry's values.
     * `uncounted`: on a plain target the host never dispatches to, so it
     * is left out of listen_counts. */
    bool engine, uncounted;
    /* Handler slots only: the FUNCTION was compiled from the content
     * attribute, not assigned (d_window_handlers_forget tells them apart). */
    bool compiled;
    /* The script the callback is (d_callback_script); a handler compiled
     * from its attribute is the page's. */
    uint32_t script;
};
/* DListener.handler: zero for a listener, else the state of a handler slot.
 * An ERROR slot failed to compile its attribute and stays absent until the
 * attribute changes, or a keep gives the window another document. */
enum { D_LISTENER = 0, D_SLOT_EMPTY, D_SLOT_FUNCTION, D_SLOT_UNCOMPILED, D_SLOT_ERROR };
struct DTimer {
    DTimer *next;
    /* Callable reporting provenance; the timer queue still owns activity. */
    os64_dom_t *report_owner;
    uint64_t due, delay;
    /* Its place among the queued tasks (os64_dom_task_number), had once it
     * waits for no time: 0 before that. */
    uint64_t number;
    uint32_t id, nesting;
    /* The callback's script (d_callback_script); a string's is the page's. */
    uint32_t script;
    /* Where it was set (os64_dom_timer_sites): 1 + its row in the table,
     * D_TIMER_SITE_PAST past it, 0 for none. */
    uint16_t site;
    bool interval;
    /* One the binding set, for itself (d_timer_add) or for a page's
     * function (d_timer_page), which clearTimeout and clearInterval cannot
     * reach: its id is drawn from the page's count, so a page could name
     * it. */
    bool binding;
    JSValue callback;
    /* In settings mode callback aliases captured.value; captured owns it. */
    os64_js_callback_t captured;
    os64_js_realm_t *callback_entry;
    char *source;
    size_t source_length;
    int argc;
    JSValue *argv;
};
/* The binding's bits on a node (os64_html_node_t.binding). STARTED: a
 * script's ALREADY STARTED, which belongs to the node's identity, so it
 * lives on the node and goes with it. FRAME_REFUSED: an iframe the host's
 * hook was asked for and made no context for (d_frame_ask), so no reader
 * asks again; its holder counts these (frame_refusals), and a removal that
 * takes the iframe out of the document clears the bit (browsing_context.inc,
 * frame_watch). FRAME_RUN: a node of the removed run the removal watch is
 * reading, set and cleared within that one call. SHEET: a `style` or
 * `link` whose sheet object is on a binding's owned list (rules.c), so the
 * sheets' listener tells a record about it by one load; cleared when the
 * object Detaches. SHEET_RUN: SHEET's FRAME_RUN, a node of a removed run
 * the sheets' listener is reading. FORCE_ASYNC: a script's FORCE ASYNC
 * (HTML § 4.12.1), set on a script libdom makes for a script and cleared
 * when its async attribute is set or removed through libdom's door (a
 * removal that finds no attribute changes nothing), and set on a parser's
 * script with no `async` when its parser is done with it
 * (os64_dom_script_parsed). SCRIPT_TEXT: a script's child text is not known
 * to be what a sink or a parser gave it (trusted_check.c, A SCRIPT'S
 * TEXT). OS64_HTML_BINDING_CUT is libhtml's, on a script
 * its parse ended inside of: such a script is prepared by nothing
 * (window.c, script_held), and a clone of it is an ordinary script. One a
 * fragment parse cut is STARTED too, so its clones are (d_members_made,
 * d_script_mark_tree). */
enum { D_BINDING_STARTED = 1, D_BINDING_FRAME_REFUSED = 2, D_BINDING_FRAME_RUN = 4, D_BINDING_SHEET = 8,
       D_BINDING_SHEET_RUN = 16, D_BINDING_FORCE_ASYNC = 32, D_BINDING_SCRIPT_TEXT = 64 };
_Static_assert(OS64_HTML_BINDING_CUT > D_BINDING_SCRIPT_TEXT * 2 - 1, "libhtml's binding bit is none of libdom's");
/* The rule interfaces a listed rule can be (rules.c's kKinds). */
#define D_RULE_INTERFACES 8
/* A document of its own's WRITER (implementation.c, THE WRITER): the
 * parser its open() made, on the `writers` list of the binding whose arena
 * holds the document, from that open until close() has fired its events,
 * or the binding goes. Another open() reuses the record with a new parser.
 * During close()'s events the record outlives its parser (NULL then), for
 * `readiness`. `generation` is new at every open, drawn from the binding's
 * count so that a record freed and another made never share one: a caller
 * whose events or reactions let a script reopen or close the document, or
 * the binding go, finds the record again by document and generation.
 * `writing` is a write or close under way, its parse and the reactions
 * pop after it, which refuses another open, write or close of this
 * document; `refused` is a parse its limits ended, whose later writes are
 * ignored until open() or close(). */
typedef struct DMadeWriter DMadeWriter;
struct DMadeWriter {
    DMadeWriter *next;
    const os64_html_node_t *document;
    os64_html_parser_t *parser;
    uint32_t generation;
    uint8_t readiness;
    bool writing;
    bool refused;
};
typedef struct {
    os64_dom_navigation_kind_t kind;
    const os64_html_node_t *node;   /* os64_dom_navigation_t.node, held */
    int32_t delta;
    bool user_activated;
    char url[OS64_DOM_URL_MAX];
    os64_page_link_ask_t *link;     /* os64_dom_navigation_t.link and .form, owned */
    os64_page_form_ask_t *form;
    os64_dom_blob_t *blob;          /* os64_dom_navigation_t.blob, held */
    char from[OS64_DOM_URL_MAX];    /* os64_dom_navigation_t's, as the policy is */
    way_policy_t referrer_policy;
} DNavigation;
/* THE RECORD OF A STATE BIT'S CHAIN (state_chain.c): every node `bit` was
 * written on, foot first, each held, so a move or a loss clears the chain
 * it set even where the flat tree has since changed under it (a slot
 * removed, an ancestor given a shadow root, fallback content replaced), a
 * removal took part of it out or an adoption took it to another document:
 * climbing the tree as it is now would miss those. No bit stands that the
 * record does not name.
 *
 * d_state_chain_move writes the bit on `to` and its flat-tree ancestors as
 * the tree stands, and clears it on the recorded nodes the new chain does
 * not hold, the new ones first; a node on both is not written, so a tail
 * the two chains share keeps its bit untouched. The same foot in a tree
 * that has not moved beyond its state bits (`version`) costs the compare.
 * A chain is as long as the tree is deep (libhtml's depth limit) and one
 * that cannot be recorded for want of memory is not written: the old one
 * is cleared and nothing stands. `labels`: a <label> on the chain brings
 * its labelled control, without that control's ancestors (Chrome 159, kit
 * frames-f3/click reports/chrome-h1m2-20261225-160549, phase label);
 * `controls` is how many the record holds. `spare` is the second buffer a
 * move builds the new chain in.
 *
 * d_state_chain_clear clears the recorded nodes' bits and forgets them;
 * d_state_chain_free forgets them with their bits left (a document that
 * ends) and gives the buffers back. `dom` is the binding whose storage the
 * record is, NULL for a host's (dom/pointer.h's bare pointer). */
typedef struct {
    const os64_html_node_t **nodes, **spare;
    size_t n, cap, controls;
    uint64_t version;
    uint8_t bit;
    bool labels;
} DStateChain;
#define D_FOCUS_CHAIN  {.bit = OS64_HTML_STATE_FOCUS_WITHIN}
#define D_HOVER_CHAIN  {.bit = OS64_HTML_STATE_HOVER, .labels = true}
#define D_ACTIVE_CHAIN {.bit = OS64_HTML_STATE_ACTIVE, .labels = true}
static inline const os64_html_node_t *d_state_chain_foot(const DStateChain *c)
{
    return c->n != 0 ? c->nodes[0] : NULL;
}
void d_state_chain_move(os64_dom_t *dom, const os64_html_document_t *doc, DStateChain *c,
                        const os64_html_node_t *to);
void d_state_chain_clear(const os64_html_document_t *doc, DStateChain *c);
void d_state_chain_free(os64_dom_t *dom, const os64_html_document_t *doc, DStateChain *c);
/* Turns `on` on and `off` off at an element, through the door that logs the
 * change for the cascade; one whose bits stand already writes nothing. */
void d_state_write(const os64_html_node_t *node, uint8_t on, uint8_t off);
/* Native mouse state is held by the document, not by synthetic Event objects. */
typedef struct {
    const os64_html_node_t *physical, *effective, *legacy, *pending, *capture, *down[3];
    /* What :hover and :active match (HOVER.md): their records, and the node
     * each is asked to stand at (held, or NULL), which a removal moves to
     * the nearest ancestor left. `state_owed`: a removal the records do not
     * show yet (d_pointer_fixup). */
    DStateChain hover, active;
    const os64_html_node_t *hover_at, *active_at;
    bool state_owed;
    os64_dom_event_t last;
    /* The screen position of the last sample this binding was given and
     * whether there was one (`seen`, from the binding's birth on), and the
     * current sample's distance from it: a move's movementX and movementY,
     * 0 for the first sample. */
    double seen_x, seen_y, movement_x, movement_y;
    bool seen;
    uint16_t buttons;
    bool available, running, cancel_owed, canceling, draining, suppress, over_owed, mouse_over_owed;
    DMutationConsumer mutations;
} DPointer;
int d_pointer_install(os64_dom_t *, JSContext *, JSValueConst);
void d_pointer_drain(os64_dom_t *);
/* What a noted removal owes the records of :hover and :active: both moved
 * to the node left. It writes state bits, so it runs where the document may
 * change, never inside the mutation's own listener (which is what notes
 * it): beside the focus's fixup. No events, and no script. */
void d_pointer_fixup(os64_dom_t *);
int d_event_in_task(os64_dom_t *, JSContext *, const os64_html_node_t *, const os64_dom_event_t *,
                    bool *, os64_js_outcome_t *);

/* Installation in an explicit realm; the caller keeps the document/state.
 * Runtime class registration refuses duplicate binding installation. */
os64_dom_t *d_create_in_realm(os64_js_runtime_t *, os64_js_realm_t *,
    os64_html_document_t *, os64_page_state_t *, const os64_dom_options_t *, os64_js_outcome_t *);

#define D_REALMS 65
/* Birth loads dispatched inside one another, at most: Chrome 159's depth,
 * measured with each load's listener inserting the next iframe (the kit's
 * chrome_f35_bound.txt; the same with 200 frames of script between). */
#define D_BIRTH_DEPTH_MAX 43
/* How many of a member's refusals in a row an intersection or resize step
 * waits for, whole, before it passes that member's targets over and
 * commits the rest (intersection.c, resize.c). The count is each member's
 * own, kept by the observing binding, and the binding's own document's
 * refusals are in none: they always hold the step. So a frame that owes a
 * layout, answering by the next step, is always waited for, and N frames
 * that begin to refuse for good hold the step at most this many steps
 * each. */
#define D_OBSERVER_PATIENCE 2
/* Stable native identity; descendant links describe the published tree.
 * Discard keeps ancestry and the copied name, but removes the live child link. */
struct os64_dom_context {
    os64_dom_cluster_t *cluster;
    DBrowsingContext *registry_next, *parent, *first_child, *last_child;
    DBrowsingContext *previous_sibling, *next_sibling;
    /* The Window shown: both name it until a discard, which clears `active`
     * and leaves `window` naming the last one shown. */
    os64_dom_t *active, *window;
    DValue *proxy;
    uint64_t generation;
    size_t charged_bytes;
    bool discarded;
    /* The host made it showing a frame's born about:blank, whose first
     * same-origin document may keep its window (dom/frames.h § A FRAME'S
     * FIRST DOCUMENT); any commit through it and its discard clear it. */
    bool initial;
    /* A child made through the door: its iframe and the binding whose
     * document held it at creation, with a counted node hold on the element
     * so a removed iframe stays readable until the link is let go. Both NULL
     * at a root and once released (context_release_frame), which discard,
     * the holder's departure finish and cluster teardown do. */
    const os64_html_node_t *frame_element;
    os64_dom_t *frame_holder;
    /* The frame element, or the element of a frame above this one, was
     * removed or moved while the cluster had a hook, or was out of its
     * holder's document when a hook was set (browsing_context.inc,
     * frame_watch and os64_dom_frames_wanted):
     * the link reads dead from then on, put back or not, and the element
     * holds no live context, so its next touch makes a new one. The hold
     * and both fields stay until the discard. */
    bool frame_removed;
    DNavigationRequest *navigation;
    /* The handles of the links filed under this context (window_open.inc). */
    DHandleList handles;
    /* A document in this frame context asked for a window, by window.open
     * or by a link or a form its host opens one for
     * (os64_dom_context_asked_window), whatever the host answered;
     * `ended_owed` marks one whose
     * context_ended a context change owes once it has committed
     * (browsing_context.inc). */
    bool asked_window, ended_owed;
    /* The context's target name (window.name): name_length bytes on the
     * heap, NUL-terminated after them, charged to the cluster with the
     * record (charged_bytes). The length keeps the embedded NULs a script's
     * DOMString may hold. No cap of libdom's own: the cluster's budget is
     * the limit (d_browsing_context_rename). */
    size_t name_length;
    char *name;
};

struct os64_dom_cluster {
    os64_js_runtime_t *runtime;
    os64_html_group_t *html;
    os64_page_state_group_t *page;
    os64_dom_cluster_limits_t limits;
    /* performance.memory's sample of the runtime every member shares. */
    DMemorySample memory_sample;
    /* Every member's canvases' touches (d_canvas_touch,
     * os64_dom_canvas_touches). */
    uint64_t canvas_touches;
    size_t bytes, kept_bytes, canvas_bytes, count;
    os64_dom_t *members[D_REALMS];
    DBrowsingContext *contexts;
    /* Every member's lanes: a port may move between them. */
    DLanes lanes;
    struct DLifetimeAdapter *lifetime;
    size_t context_count;
    struct DNavigationAuthority *navigation_authority;
    DValue *buckets[D_BUCKETS];
    struct DObservers *observers;
    struct DCustomAgent *custom_agent;
    size_t dispatching;
    size_t provider_borrows;
    uint64_t effect_generation, animation_serial;
    uint64_t opaque_origin_serial;
    /* Moves when an image element's answer may have changed in a way no
     * image provider sees (d_images_moved). */
    uint64_t image_serial;
    /* Moves at each safe point, in any member (d_tasks). */
    uint64_t tasks;
    /* Canvases with DValueMore.canvas_away set, in every member. */
    size_t canvases_away;
    bool sweep_pending;
    bool poisoned, drained;
    bool timer_settings, listener_settings, scheduled_settings, handler_settings, observer_settings, custom_settings, synchronous_settings;
    bool stream_callback_settings;
    /* The host's hook (os64_dom_frames_wanted): asked by contentWindow and
     * contentDocument for an iframe that holds no context. */
    os64_dom_frame_wanted_fn frame_wanted;
    void *frame_wanted_opaque;
    /* The iframes whose birth loads are being dispatched, outermost first
     * (birth_load.inc): the depth bound, and what d_birth_hearing asks. */
    const os64_html_node_t *births[D_BIRTH_DEPTH_MAX];
    size_t births_firing;
    /* How many lists of connected nodes are being turned (birth_load.inc):
     * while one is, an iframe still owed its birth load has not had its
     * turn, and is given no window (d_frame_ask). */
    size_t connects_turning;
    bool recovery_enabled, recovering, recovery_running, recovery_completed;
    bool streams_used; /* Self-hosted stream records require a separate unwind proof. */
    uint64_t recovery_generation;
    /* Targets observed by the intersection and resize observers of the
     * members that are frames (os64_dom_frames_observing): a host steps
     * the frames' observers only while it is not 0. */
    size_t frames_observing;
    /* Contexts marked frame_removed, ever (os64_dom_cluster_frames_removed):
     * rises by one for each, so a host that saw the same number last time
     * knows no context of the cluster has been removed since. */
    uint64_t frames_removed;
    /* Acts answered quietly because a window had retired (d_quiet_act):
     * every INERT answer of the owner's door but d_owner_look's, and every
     * registration that refused a retired realm's callback without a word,
     * a listener's add included; not a removal, not a read that asks no
     * door
     * (os64_dom_cluster_quiet_acts). */
    uint64_t quiet_acts;
    /* Web storage's areas, one per origin and kind for every member
     * (storage.c); the task's writes' records for their `storage` events,
     * in the order written, every area's; and the storage events lost:
     * `dropped`, a write's past the cap on what one task's writes may hold
     * for their events; `unqueued`, a listener's whose task could not be
     * made at the task's close (no memory). */
    struct DStorageArea *storage_areas;
    struct DStorageRecord *storage_records, *storage_records_last;
    uint64_t storage_events_dropped, storage_events_unqueued;
};

/* Whose global a binding is (WORKERS.md § The binding). A window's has a
 * document. A dedicated worker's has none (`document` and `state` are
 * NULL): its global is built from the worker floor and the modern rows
 * exposed to workers, and a row installed in both kinds never reads the
 * document. */
enum { D_KIND_WINDOW, D_KIND_WORKER };

/* A family (families.c): interfaces made together on the first touch of
 * any of their names. `host` is first, because each name's autoinit holds
 * a pointer to it and the init casts it back; `made` holds the family's
 * interface objects and prototypes once made, NULL until then. */
typedef enum {
    D_FAMILY_WEBGL, D_FAMILY_TRUSTED_TYPES, D_FAMILY_WEBGPU, D_FAMILY_NOTIFICATION, D_FAMILY_COUNT
} DFamilyId;
typedef struct {
    JSAutoInitHost host;
    struct os64_dom *dom;
    DFamilyId id;
    DValue *made;
} DFamily;

struct os64_dom {
    os64_js_runtime_t *runtime;
    os64_js_realm_t *realm;
    /* The binding's pass for libjs's fast queries (js_engine.h § THE FAST
     * QUERIES): opened on `runtime` when the binding is allocated, closed
     * when it is freed. Every per-access and per-callback question about
     * realms, settings and the budget goes through it; a refused pass
     * answers as the runtime refusing. */
    os64_js_query_t query;
    os64_dom_cluster_t *cluster;
    JSRuntime *engine;
    os64_html_document_t *document;
    os64_page_state_t *state;
    os64_dom_options_t options;
    /* The document's policies now (os64_dom_policies): a hold, moved to a
     * new list by each policy a `<meta>` adds, NULL for none. */
    way_csp_list_t *policies;
    /* The document's referrer policy now (os64_dom_referrer_policy), never
     * WAY_POLICY_UNSAID. */
    way_policy_t referrer_policy;
    /* While open() navigates this window for a caller that said
     * `noreferrer` (open_navigate): the ask made then names nobody. */
    bool asked_noreferrer;
    /* The window's: some document it showed had a policy that required, so
     * its sinks ask its default policy (TRUSTED_TYPES.md § 5.3, the kept
     * window). And which of its documents a violation is of. */
    bool trusted_asks;
    bool trusted_handler;   /* a handler attribute's body is being parsed: exempt */
    uint32_t trusted_epoch;
    /* The scripts whose slot is a text of its own, and the set a script's
     * own member is making (trusted_check.c, A SCRIPT'S TEXT). */
    struct DKeptScript *kept_scripts;
    uint32_t kept_script_count;
    const struct DScriptGiven *script_given;
    /* The text a default policy gave for the script being prepared
     * (os64_dom_script_text). */
    const struct DScriptPrepared *script_prepared;
    size_t bytes, retained;
    /* `bytes` by kind; the kinds sum to it. */
    os64_dom_mem_t memory[OS64_DOM_MEM_KINDS];
    DBrowsingContext *browsing_context; /* Retained across document departure. */
    /* The window's name (window.name) of a binding in no cluster, which no
     * context can hold: `frameless_name_length` bytes of the binding's
     * memory, NULL for "" (browsing_context.inc § THE WINDOW'S NAME). Any
     * other binding's name is its context's, and this stays NULL. */
    char *frameless_name;
    size_t frameless_name_length;
    way_origin_t *binding_origin; /* Private immutable authority, separate from mutable URL/base. */
    /* The sandbox doors that have told the host of a refusal already
     * (d_sandbox_refused), by the word's bit for the door; cleared with the
     * word at a keep's commit, since the arrival is another document. */
    uint32_t sandbox_told;
    /* The document's own two facts of its being left: its listeners are
     * hearing that it is (os64_dom_leaving, dom.h, which says what no
     * longer opens), and what visibilityState answers. */
    bool leaving, hidden;
    /* The origin of the address the binding was made at (url.c
     * d_address_origin), worked out once at creation and never again. It is
     * the document's origin when `binding_origin` is NULL (d_document_origin):
     * a document's origin is fixed when it is made, and what moves its
     * address afterwards (pushState and replaceState, a fragment, a host's
     * os64_dom_history_moved) keeps it within that document, while a keep,
     * the one change of document a binding outlives, needs a
     * `binding_origin`. */
    way_origin_t address_origin;
    /* THE BLOB URLS' OWNER AND IDENTITY (blob_url.c): `blob_owner` names
     * the window's entries in the store, issued at its first
     * createObjectURL (0: it named none, and its end walks nothing);
     * `blob_token` is the host token an opaque document origin with no
     * identity names and takes as (os64_dom_blob_origin), issued at its
     * first need (id 0: none yet). Neither changes once issued, and a keep
     * keeps both: the window is the owner. */
    uint64_t blob_owner;
    way_origin_t blob_token;
    bool browser_jobs; /* Standalone opt-in to the composed callback settings. */
    uint8_t kind;      /* D_KIND_WINDOW or D_KIND_WORKER, fixed at creation. */
    /* A worker's binding (worker.c): its name, `worker_name_length` bytes
     * of the binding's memory (NULL for ""); its WorkerLocation;
     * WorkerGlobalScope.prototype (NULL until the modern rows make it);
     * whether its script called close(); and whether it is a secure
     * context, its owner's answer, fixed at creation (d_secure_context). */
    char *worker_name;
    size_t worker_name_length;
    DValue *worker_location, *worker_scope;
    bool worker_closing;
    bool worker_secure;
    /* The workers' provider (dom/workers.h), copied; in a worker, its own
     * link to its owner. The Worker objects whose workers live, each held
     * until its end is taken (worker.c). */
    os64_dom_workers_t workers;
    os64_dom_link_t worker_link;
    struct DWorkerObject *workers_live;
    bool closed;
    bool departure_finishing, departure_finished;
    bool installing;
    size_t provider_borrows;
    DPointer pointer;
    DMutationConsumer *mutation_consumers, canvas_mutations;
    bool mutation_installed;
    size_t canvas_bytes;
    struct DCanvasColors *canvas_colors;
    size_t audio_sample_bytes;
    os64_dom_web_audio_provider_t web_audio;
    const os64_dom_audio_live_t *audio_live;
    const os64_dom_audio_graph_t *audio_graph;
    void (*audio_render_observer)(void *handle, int status);
    os64_dom_audio_source_duration_fn audio_source_duration;
    const os64_dom_audio_decode_t *audio_decode;
    struct DAudioDecode *audio_jobs;
    uint64_t audio_decode_owner;
    const os64_dom_bitmap_decode_t *bitmap_decode;
    struct DBitmapJob *bitmap_jobs;     /* Blobs' bitmaps still owed, in the order asked */
    uint64_t bitmap_decode_owner;
    struct DAudioContext *audio_contexts;
    uint32_t audio_handle_id;
    uint64_t audio_collect_after;
    os64_dom_image_provider_t image_provider;
    os64_dom_draw_image_fn draw_image_observer;
    void *draw_image_opaque;
    /* The image check's quiet key: what image_quiet_key (canvas_image.c) answered before
     * the last pass that found nothing owed, which leaves the next pass
     * nothing to find while the key stays the same; 0, none. */
    uint64_t image_quiet;
    /* The standalone binding's image_serial, tasks and canvases_away (a
     * cluster keeps its own). */
    uint64_t image_serial, tasks;
    size_t canvases_away;
    /* Records the loop's every-turn checks visited (os64_dom_checks_visited). */
    uint64_t checks_visited;
    os64_dom_media_provider_t media_provider;
    os64_dom_fed_provider_t fed_provider;
    JSClassID canvas_class, gradient_class, metrics_class, path2d_class;
    os64_dom_text_provider_t canvas_text;
    os64_dom_geometry_provider_t geometry;
    void *geometry_opaque;
    os64_dom_svg_hit_provider_t svg_hit;
    void *svg_hit_opaque;
    /* The measuring members' provider (svg_geometry.c, `measured`). */
    os64_dom_svg_measure_provider_t svg_measure;
    void *svg_measure_opaque;
    /* Number.prototype.toPrecision, taken before any page ran: the text an
     * SVGAnimatedNumber's baseVal is written as (svg_geometry.c). */
    DValue *number_to_precision;
    /* elementFromPoint's hit provider (hit.c). */
    os64_dom_hit_provider_t hit;
    void *hit_opaque;
    /* A range's text rects (range.c). */
    os64_dom_text_rects_provider_t text_rects;
    void *text_rects_opaque;
    /* The name-only interfaces' prototypes, by row (name_only.c), and the
     * row each SVG tag with an interface of its own is made as, by the
     * tag's place in svg_geometry.c's table. */
    DValue *name_only[D_NAME_ONLY_ROWS];
    uint8_t svg_tag_rows[D_SVG_TAGS];
    /* ShadowRoot's and HTMLSlotElement's prototypes, refining a shadow
     * root's DocumentFragment kind and a slot's HTMLElement kind (shadow.c);
     * NULL with the surface off. */
    DValue *shadow_root_proto, *slot_proto;
    /* CDATASection's and ProcessingInstruction's prototypes, refining a
     * CDATA section's Text kind and a PI's (data_nodes.c). */
    DValue *cdata_proto, *pi_proto;
    /* HTMLDocument's and XMLDocument's prototypes, refining a document's
     * Document kind (implementation.c). */
    DValue *html_document_proto, *xml_document_proto;
    os64_dom_geometry_stats_t geometry_stats;
    /* Native work charged since the script budget was last checked, in the
     * units § The work counter names (d_work). */
    uint32_t work;
    JSClassID anchor_class, node_class, collection_class, event_class, style_class, token_class, map_class;
    /* Attr and NamedNodeMap (attr.c), and the map's prototype. The
     * attached Attrs, found by element and name (a table of chains that
     * doubles as it fills), and the last element walked as an array of
     * its attributes, good only while its list is as it was. */
    JSClassID attr_class, named_map_class;
    DValue *named_map_prototype;
    /* HTMLOptionsCollection's prototype (options.c), over a collection's;
     * NULL with the modern switch off. */
    DValue *options_prototype;
    /* The Streams standard's door (streams.c, STREAMS.md): the internal
     * object streams.js hands back, through which a body's stream is made,
     * read, teed and errored; NULL with the modern switch off. */
    DValue *streams_door;
    /* HTMLFormControlsCollection's prototype, over a collection's, and
     * RadioNodeList's, over a NodeList's (collection.c, 0f's P3b); NULL
     * with the modern switch off. */
    DValue *controls_prototype, *radio_prototype;
    /* A form's names are being listed for its ordinary keys alone
     * (classic.c's node_names asking the engine). */
    bool listing_names;
    /* StyleSheetList's prototype (collection.c) and CSSStyleSheet's
     * (sheets.c); NULL with the modern switch off. */
    DValue *sheet_list_prototype, *sheet_prototype;
    /* Adoption (adopted.c): every root that has an adoptedStyleSheets
     * array, the factory that makes one, and the next constructed sheet's
     * key. */
    struct DAdopted *adoptions;
    DValue *adopt_factory;
    uint64_t sheet_keys;
    /* A sheet's rules (rules.c): every rule record of this binding's
     * sheets, listed or not, freed at teardown; CSSRuleList's, CSSRule's
     * and each rule interface's prototype (NULL with the modern switch
     * off); and the sheet objects of elements in this binding's documents
     * that still stand for their element's sheet, which the listener
     * Detaches (sheet_watch, registered at the first). */
    struct DRule *rules;
    DValue *rule_list_prototype, *rule_prototype, *rule_prototypes[D_RULE_INTERFACES];
    DValue **owned_sheets;
    size_t nowned, owned_cap;
    DMutationConsumer sheet_watch;
    bool sheet_watching;
    /* The links whose `disabled` was taken off, each with the document's
     * version when it last was (rules.c, d_link_changed). */
    struct DLinkEnabled { const os64_html_node_t *node; uint64_t version; } *links_enabled;
    size_t nlinks_enabled, links_enabled_cap;
    /* Constraint validation (validity.c): ValidityState's prototype; the
     * RegExp constructor and RegExp.prototype.exec, taken before any page
     * ran, which judge a control's pattern; the native function a person's
     * submission's validation is called through (os64_dom_form_validate);
     * and the control last reported to the person, with its message, which
     * the host reads after the task (os64_dom_report_message). NULL with
     * the modern switch off. */
    DValue *validity_prototype, *regexp, *regexp_exec, *validate;
    const os64_html_node_t *reported;
    char reported_message[256];
    /* Date.prototype.getTime, taken before any page ran: valueAsDate's
     * setter reads a Date's time value with it, and anything that is no
     * Date throws its TypeError (controls.c). NULL with the modern switch
     * off. */
    DValue *date_get_time;
    /* The window's Selection (selection.c), the one getSelection answers;
     * NULL with the modern switch off. */
    DValue *selection;
    struct DAttr **attr_table;
    size_t attr_capacity, attr_attached;
    struct DAttrCursor {
        os64_html_document_t *document;
        const os64_html_node_t *element;
        const os64_html_attr_t *head;
        const os64_html_attr_t **list;
        size_t capacity;
        uint64_t version;
        uint32_t count, found;
        /* Whether any listed attribute is in a namespace: only then can
         * two share a qualified name (attr.c's first-of-a-name rule). */
        bool namespaced;
    } attr_cursor;
    /* Set while the map's own ordinary property is asked of the engine,
     * which the map's named properties then do not answer (attr.c). */
    bool attr_ordinary;
    /* `values`: every record the binding keeps, the list any walk over all
     * wrappers takes; drain releases their values and free frees them. */
    DValue *values, *anchor, *index_guard, *window, *location, *history, *function_ctor, *eval_error_ctor;
    struct DLocationExotic *location_exotic;
    struct DWindowProxy *window_proxy_state;
    /* Borrowed cluster root; also identifies a prepared replacement candidate. */
    DValue *window_identity;
    /* The engine context of the binding's own realm, taken with `window`
     * from the realm it installs into. Only compared (d_own_realm), never
     * called through. The comparison is sound for the binding's life: the
     * native functions the binding retains each hold this context, so its
     * address names no other context while the binding lives, whatever its
     * realm's state (a binding can stay active with its realm retired or
     * failed). NULL until installed. */
    JSContext *own_context;
    DValue *invoke, *navigator, *style_prototype, *static_list;
    /* navigator.languages, plugins and mimeTypes, each [SameObject]; made by
     * the Modern Web's window objects row (window.c), NULL without it. */
    DValue *languages, *plugins, *mime_types;
    const char *(*user_agent)(void *opaque);
    void *user_agent_opaque;
    /* navigator.userActivation (window.c): the host's provider, asked at
     * each read, and the window's one UserActivation object, NULL in a
     * worker and before the row installs it. */
    os64_dom_user_activation_t user_activation;
    DValue *user_activation_object;
    /* The binding's agent (CHROME_LIKE.md § 4): the text the provider gave
     * when the host last set it (d_agent_changed), copied, which every
     * member that says the agent reads; NULL for yonder's own. */
    char *agent;
    /* The Chrome major whose members are installed now (chrome.c), 0 while
     * none are: set once all of them are in place, cleared once they are
     * taken away. Taking them away cannot delete a property a page made
     * non-configurable: that name stays, with the page's own value or with
     * a getter of Chrome's, which refuses as one a page kept does. */
    unsigned chrome_major;
    /* HTML's PDF viewer plugins and their MIME types (chrome.c), made the
     * first time they are shown, NULL before; pdf_shown is
     * whether navigator.plugins and mimeTypes hold them now, which is
     * HTML's "PDF viewer supported" (pdfViewerEnabled). */
    DValue *pdf_plugins[D_PDF_PLUGINS], *pdf_types[D_PDF_PLUGINS][D_PDF_TYPES];
    bool pdf_shown;
    /* navigator.userAgentData under the Chrome agent (chrome.c): the
     * NavigatorUAData interface object, the one instance and its frozen
     * brands, made the first time they are shown, NULL before; the brands
     * are remade when they are shown for another major (ua_brands_major). */
    DValue *ua_interface, *ua_data, *ua_brands;
    unsigned ua_brands_major;
    /* Function.prototype.toString under the Chrome agent (chrome.c):
     * Function.prototype, the engine's toString, bind and Proxy, taken at
     * the binding's install (d_chrome_install, a worker's
     * d_chrome_worker_install), before any page ran, and
     * Chrome's own toString, made the first time it is put in place; NULL
     * without the Modern Web's switch. A bound function's class and a
     * proxy's are learned at Chrome's toString's first call (fn_classes),
     * with that bind and Proxy, from a function no page can reach. */
    DValue *fn_prototype, *to_string_engine, *to_string_chrome, *fn_bind, *fn_proxy;
    JSClassID bound_class, proxy_class;
    bool fn_classes;
    os64_dom_cookies_t cookies;
    DValue *prototypes[D_PROTO_COUNT];
    DValue *buckets[D_BUCKETS];
    DQuery *queries;
    /* Some script's collection on `queries` is dead (d_queries_sweep). */
    bool queries_dead;
    /* The listener callbacks the registry holds (not a node wrapper's or a
     * plain target's, whose objects own theirs: DListener.engine) and the
     * timer callbacks: the registry's other two lists. */
    size_t listeners_held, timers_held;
    uint32_t listen_counts[D_EVENT_COUNT];
    os64_dom_handler_mask_t attribute_mask;
    uint64_t attribute_version;
    bool attribute_scanned;
    unsigned dispatching;
    DActiveEvent *current_event;
    /* The classes of plain event targets (d_event_target), and each one's
     * resolver, NULL for a class whose opaque is its entry. */
    JSClassID target_classes[20];
    int (*target_resolvers[20])(os64_dom_t *, JSContext *, JSValueConst, bool, DValue **);
    unsigned target_class_count;
    /* EventTarget.prototype, which holds the listener methods every target
     * inherits, and Window.prototype, between the global and it (event.c,
     * d_event_install): levels of the chain with the Modern Web surface on
     * or off; its row names them. */
    DValue *event_target_prototype, *window_prototype;
    /* isTrusted's getter, "get isTrusted", made once at d_event_install and
     * shared by every event of this realm: isTrusted is [LegacyUnforgeable],
     * so each event holds it as an own accessor (d_event_new_at). */
    DValue *event_trusted_get;
    bool sweep_pending;
    DListener *invoking;
    /* THE TURN'S OWN LISTS, so a check the loop makes every turn, or after
     * every dispatch, walks what it may find and not every record on
     * `values`:
     * - `images`: the records of image elements' wrappers, in the order
     *   they were attached (wrapper_attach), which is their order on
     *   `values` reversed. Room is made as the record is (wrapper_prepare),
     *   so attaching never fails;
     * - `canvases`: the records of canvas elements with a 2D context that
     *   may have damage or a reset to tell (d_canvas_touch), each once
     *   (DValueMore.canvas_listed), until a visit finds one with neither
     *   or out of the window's tree (canvas_away, until an insertion
     *   brings it back). Room for every context, `contexts`, is made as
     *   each is (get_context), so a touch never fails;
     * - `sweeps`: records with a listener removed under a dispatch
     *   (DValue.sweep_owed), each once. A list that could not grow is given
     *   up (`sweeps_all`) and the sweep takes `values`, as it did before.
     * Each holds records on this binding's `values` and nothing else, and
     * is freed with them. */
    DValue **images, **canvases, **sweeps;
    size_t nimages, images_cap, ncanvases, canvases_cap, contexts, nsweeps, sweeps_cap;
    bool sweeps_all;
    /* This binding's canvases' touches, outside a cluster (inside one the
     * cluster counts them: os64_dom_canvas_touches). */
    uint64_t canvas_touches;
    /* Listeners a host's dispatch has called, ever (os64_dom_listener_calls). */
    uint64_t listener_calls;
    /* The import map os64_dom_import_map is parsing, while it does
     * (importmap.c). */
    struct DImportParse *import_parse;
    DValue *invoking_entry;
    const os64_js_callback_t *invoking_capture;
    os64_js_realm_t *invoking_realm;
    /* The numbered timers first, in their order, `timers_queued` the last of
     * them (NULL for none); then those still waiting for their time, by it
     * (timer.c). */
    DTimer *timers, *timers_queued;
    size_t timer_count;
    uint32_t timer_id, timer_nesting;
    /* The timers' sites (os64_dom_timer_sites): NULL while off; and the
     * site of the timer the last fire ran, 0 for none. */
    DTimerSites *timer_sites;
    uint16_t timer_site_ran;
    /* Timers armed (set, or an interval re-armed) while the sites are on,
     * and the entries of the due-ordered list those arms walked past
     * (os64_dom_timer_counts). */
    uint64_t timer_arms, timer_walked;
    /* HTML's click-in-progress flags, one link per element.click() on the
     * C stack (window.c); and a form's firing-submission-events flags, one
     * link per form whose validation or submit event is running. These
     * chains belong to the nodes' creation binding so adoption cannot
     * bypass an active flag. */
    const struct DClicking *clicking, *submitting;
    /* The document's address, and its fallback base when that is not the
     * address (options.base_url): the binding's own copies, NULL for none. */
    char *url, *base_url;
    DNavigation navigation;
    os64_js_outcome_t report;
    /* THE VIEW (view.c): the host's provider, and the view as the last
     * os64_dom_view_step saw it, what its events are owed against: with
     * the provider's told_by_reads, its size as a script last read it
     * before the first step ran (`view_stepped`), an axis -1 until it is
     * read or a step takes it. Once a step has run, a read records
     * nothing: HTML's resize steps compare with their own last run. */
    os64_dom_view_provider_t view;
    os64_dom_view_t view_seen;
    bool view_stepped;
    /* The resolving functions of the scrollIntoView promises the next view
     * step settles, each promise's resolve then reject, in call order: an
     * engine array, made at the first call and held by the registry, so a
     * binding's close lets them go unsettled with its other held values
     * (view.c). `reveals_owed` is how many promises it holds; a step takes
     * the array and leaves the entry holding undefined until the next
     * call. */
    DValue *reveals;
    uint32_t reveals_owed;
    /* The view the MediaQueryLists were last judged against. */
    os64_dom_view_t media_judged;
    /* getComputedStyle's provider, and the snapshot it writes into, made
     * at the first read and reused. */
    os64_dom_computed_provider_t computed;
    void *computed_opaque;
    /* innerText's provider (os64_dom_set_text_style), and its opaque. */
    os64_dom_text_style_provider_t text_style;
    void *text_style_opaque;
    /* The generation of the style it answers from
     * (os64_dom_set_style_generation), and its opaque. */
    os64_dom_style_generation_t style_generation;
    void *style_generation_opaque;
    struct os64_dom_computed *snapshot;
    JSClassID computed_class, media_class;
    DValue *media_prototype, *media_event_prototype;
    /* The page's MediaQueryLists, in the order they were made (view.c's
     * DMedia): a list is the binding's while its object lives, and while a
     * listener holds it. */
    struct DMedia *media, *media_last;
    /* HISTORY (window.c): the host's provider; the current entry's state as
     * JSON, NULL for null; its value, parsed at the first read of
     * history.state and the same object every read after (`entry_state_read`);
     * the entry's name (os64_dom_history_entry), a new one at every change
     * of the entry or its state; and whether the page asked to keep its own
     * scroll. */
    os64_dom_history_t history_host;
    char *entry_state;
    size_t entry_state_length;
    DValue *entry_state_value;
    uint64_t entry_name;
    bool entry_state_read, scroll_manual;
    DValue *popstate_prototype, *hashchange_prototype, *page_transition_prototype;
    /* JS_GetClassID of a plain object and of an array: the only objects
     * a state's JSON carries. */
    JSClassID plain_class, array_class;
    /* DataView's constructor and its buffer, byteOffset and byteLength
     * getters as the engine made them, for reading a buffer source
     * (encoding.c), and whether this binding has learned DataView's class
     * through that constructor (data_view_learn). */
    DValue *data_view[4];
    bool data_view_known;
    /* Web storage (storage.c): this window's view of the area of each
     * os64_dom_storage_area_t, made at its getter's first read, and the
     * provider this binding reaches the store through. The areas are the
     * cluster's (storage_areas there); a binding in no cluster holds its
     * own here. StorageEvent's prototype (event.c). */
    struct DStorageView *storage[OS64_DOM_STORAGE_AREAS];
    os64_dom_storage_t storage_providers[OS64_DOM_STORAGE_AREAS];
    struct DStorageArea *storage_areas;
    DValue *storage_event_prototype;
    /* The families (families.c), and what they are made from that a page
     * could change once it runs, taken at their install: the interfaces
     * outside them that theirs inherit (DOMException only in a secure
     * context, whose families need it) and
     * Symbol.toStringTag's atom (released at drain). */
    DFamily families[D_FAMILY_COUNT];
    DValue *family_event_interface, *family_target_interface, *family_exception_interface;
    JSAtom family_tag;
    /* Whether the realm had the [SecureContext] families at their install. */
    bool family_secure;
    /* WebGPU's (webgpu.c), each NULL until a page first asks for it:
     * navigator.gpu, its wgslLanguageFeatures, and the prototype of that
     * set's iterators. */
    DValue *gpu_object, *gpu_features, *gpu_iterator;
    /* trustedTypes' factory (trusted_types.c), made by the getter's first
     * call in this realm; NULL until then. */
    DValue *trusted_factory;
    /* performance (performance.c): its object (a plain event target), the
     * marks and measures it buffers (an engine object with no prototype,
     * never handed to a page, in the order made, and how many it holds),
     * its timing and navigation objects, the navigation entry, the
     * entries' prototypes, and MemoryInfo's (a window's alone), with the
     * heap sample of a binding that has no cluster. The time origin is
     * read as the binding is made, and again when a kept window takes an
     * arrival begun after it (d_performance_reorigin). */
    DValue *performance, *performance_entries, *performance_timing, *performance_navigation,
        *navigation_entry;
    uint32_t performance_count;
    DValue *entry_prototypes[5];
    DValue *memory_prototype;
    DMemorySample memory_sample;
    uint64_t time_origin_us;
    int64_t time_origin_epoch_us;
    /* Last host samples remain binding-owned after service detachment. */
    uint64_t clock_seen_ms, clock_seen_us;
    os64_dom_timing_t timing_seen;
    /* PerformanceObserver (performance.c): the registered observers, each
     * held, in the order registered (d_alloc'd); whether the task that
     * delivers to them is queued; whether the navigation entry has been
     * queued, which the window's load does; and supportedEntryTypes, made
     * once. */
    JSValue *performance_observers;
    uint32_t performance_observer_count, performance_observer_cap;
    bool performance_task_queued, navigation_queued;
    DValue *supported_entry_types;
    /* screen and screen.orientation (screen.c), each made once. */
    DValue *screen, *orientation;
    /* window.status's string as a script last set it, a classic member
     * (window.c); P1-W's six BarProps, `external` and `crypto`, each made
     * once (browsing.c, crypto.c). */
    DValue *status, *bars[6], *external, *crypto;
    /* The engine's typed-array `buffer` getter and ArrayBuffer's
     * `resizable` getter, taken before any page ran (crypto.c). */
    DValue *crypto_getters[2];
    DValue *subtle; /* crypto.subtle's one SubtleCrypto (subtle.c) */
    /* crypto.subtle's answers waiting for the task that settles them
     * (subtle.c's THE SETTLE QUEUE): an array of [settle, value] entries,
     * the waiting ones at [subtle_head, subtle_tail), and whether that task
     * is queued. */
    DValue *subtle_queue;
    uint32_t subtle_head, subtle_tail;
    bool subtle_drain_queued;
    /* Symbol.iterator as the engine made it, for reading an iterable a
     * page hands over (url.c). */
    DValue *iterator_symbol;
    /* DOMImplementation (implementation.c): its prototype, and how many
     * documents of their own it has made, none of which has a window; the
     * writers of those in its arena that open() opened (THE WRITER), and
     * the generation the next open gives one. */
    DValue *implementation_prototype;
    size_t documents;
    DMadeWriter *writers;
    uint32_t writer_generation;
    /* A script's requests (slice 2): DOMException's prototype, the host's
     * network, the requests out with the next token, and how many engine
     * values they hold (the registry's fourth list). */
    DValue *exception_prototype, *file_prototype, *form_prototype, *progress_prototype, *file_list_prototype;
    os64_dom_network_t network;
    DRequest *requests;
    uint32_t request_token;
    size_t requests_held;
    /* The last AbortSignal's number (abort.c's DSignal.serial). */
    uint64_t signal_serial;
    /* A SCRIPT'S FAILURES (report.c, MODERN_WEB.md § P2a): ErrorEvent's
     * and PromiseRejectionEvent's prototypes; the function a failure's
     * event is fired through; the intrinsic Error constructor, taken before
     * any page ran, which says where a running script is (an Error it makes
     * has the caller's place in its stack); the exceptions the wrapper caught, waiting
     * for their error event, and the reported promises a handler reached,
     * waiting for their rejectionhandled, each oldest first, with how many
     * values the two hold (the registry's fifth list); the promise whose
     * unhandledrejection is being fired and whether a handler reached it
     * meanwhile; and whether an error event is being fired, when a second
     * error is dispatched at no global (HTML's error reporting mode): a
     * window's goes no further, and a worker's is held in the firing
     * frame's slot (`nested_error`, report.c's DNested) for its Worker. */
    DValue *error_event_prototype, *rejection_event_prototype, *report_fire, *error_constructor;
    struct DPending *errors, *errors_last, *handled, *handled_last;
    size_t pending_held;
    const void *rejection_firing;
    bool rejection_handled, reporting_error;
    struct DNested *nested_error;
    /* The rejections past the task's first failure told to the host one by
     * one so far, and those only counted (report.c's D_REJECTIONS_TOLD). */
    uint32_t rejections_told;
    uint64_t rejections_untold;
    /* THE SCRIPTS' NAMES (report.c, MUTED ERRORS): every script the host
     * runs is compiled under a name the binding gives it, `os64-script:<n>`,
     * and `n` is its place here: its address (NULL: the page's own) and
     * whether it is another site's. 0 is the page's, 1 another site's
     * whose record could not be made. The script being run
     * (os64_dom_script_name to os64_dom_script_ended); the one whose
     * callback the binding is calling (a listener's, a timer's); the last
     * such of the task; and the one whose queueMicrotask callback threw,
     * until the exception is heard: D_NO_SCRIPT for none (report.c's
     * current_script). Function.prototype's own fileName getter, and
     * WeakSet with WeakSet.prototype's add and delete, taken before any
     * page ran; the switch's row installs them, and with it off they are
     * NULL and nothing is muted, as no event fires. The set made with them
     * at the first muted rejection, which holds the muted promises taken
     * so a handler added to one later is no event, and whether one could
     * not be kept, after which no rejectionhandled fires (report.c's
     * remember_muted). */
    struct DScriptName *script_names;
    uint32_t script_name_count, script_name_cap;
    /* The binding's place in its cluster, which its scripts' names carry
     * (report.c's THE SCRIPTS' NAMES); 0 for the first, and out of one. */
    uint32_t script_window;
    uint32_t running_script, calling_script, task_script, thrown_script;
    /* An error that left an imported script (a worker's importScripts) and
     * that script, held until the error is heard or the task closes: told
     * uncaught, it is the import's, as Chrome names its file (report.c's
     * d_script_import_escaped). `escape_held` says whether one is. */
    JSValue escape_error;
    uint32_t escape_script;
    bool escape_held;
    DValue *filename_getter, *weak_set[3], *muted_promises;
    bool muted_forgotten;
    /* The engine's WeakRef and WeakRef.prototype.deref, taken before any
     * page ran: an aria element reflection's weak references (members.c). */
    DValue *weak_ref[2];
    /* How many times a script filled the empty nonce slot of a wrapper
     * this binding made; never lowered, so zero in every binding of a
     * cluster says no slot holds a script's text and a clone has none to
     * carry (members.c). */
    uint32_t nonce_slots;
    /* P1-Da, the document's state (document.c): its readiness, moved by
     * the host (os64_dom_interactive, load's dispatch); the referrer the
     * host gave, the binding's own copy (NULL for none); the script
     * element the host says is running, held; and CustomEvent's
     * prototype (event.c). `reopened` counts the document open steps run
     * on the window's document (window.c, THE WINDOW'S DOCUMENT REOPENED),
     * so a step that dispatched can tell that a listener reopened it;
     * `written_muted` is set while the frame element hears the load such
     * an end fires (written_end), HTML's iframe load in progress, which
     * an open() meanwhile tells the host's commit (open_steps).
     * `window_loading` is set while the window's `load` is dispatched,
     * by the host (os64_dom_dispatch) or by such an end: a document
     * reopened and ended inside it fires no load of its own (Chrome's
     * load event in progress; written_end). */
    os64_dom_readiness_t readiness;
    uint32_t reopened;
    bool written_muted, window_loading;
    /* The window's document's placement stamp at its last whole walk for
     * birth loads (d_births_nested), which a stamp unmoved since skips. */
    uint64_t births_placed;
    char *referrer;
    const os64_html_node_t *current_script;
    DValue *custom_prototype;
    /* P2b, clone, message, idle. The intrinsics the structured clone calls,
     * taken before any page ran (clone.c's d_clone_setup), and whether this
     * binding has learned the engine's classes it tells values by (at its
     * first clone, clone.c's learn_classes). The window's
     * posted messages, oldest first, and how many values they hold (the
     * registry's sixth list), and MessageEvent's prototype (message.c,
     * event.c). The idle callbacks (idle.c): every entry in request order,
     * holes included (`idle_count` of `idle_cap`), the next to run
     * (`idle_head`), where the runnable ones end and the ones waiting for
     * the next period begin (`idle_split`), how many hold a callback (the
     * registry's seventh list) and how many of those are runnable; the last
     * handle; the open period, when it began on both clocks, whether a
     * request was made outside a period's callback since it began, and when
     * the next may begin for one made inside; and whether a period's
     * callback is running. */
    DValue *clone_held[D_CLONE_HELD];
    bool clone_classes;
    DMessage *messages, *messages_last;
    const char *message_ran;    /* the source of the task the last fire ran (os64_dom_message_kind) */
    size_t messages_held;
    DValue *message_prototype;
    DAnimation *animations, *animation_last;
    size_t animation_count;
    uint32_t animation_handle;
    uint64_t animation_due;
    bool animation_running;
    /* Web Animations (webanimation.c): the animations in the order they
     * were made, the pending playback events, the timeline's time as the
     * last update step sampled it (and the face's clock less it), the
     * buried keyframe data trees may still read, and the index of effects
     * by target libflow reads (os64_dom_script_effects). */
    struct DWaAnimation *wa_first, *wa_last;
    size_t wa_count;
    struct DWaEffect *wa_fx_first;      /* every KeyframeEffect, for the drain */
    struct DWaEffect *wa_fx_dead;       /* those whose objects are gone (d_web_animations_sweep) */
    uint64_t wa_serial, wa_generation, wa_last_step;
    uint64_t wa_borrowed_floor; /* oldest cluster epoch still borrowed by this host */
    double wa_time, wa_face;
    bool wa_sampled, wa_wanted, wa_stepped, wa_running, wa_index_stale;
    bool wa_replace_check;              /* one finished or an effect moved: the next step looks for replaced ones */
    struct DWaEvent *wa_events, *wa_events_last;
    struct DWaData *wa_dead;
    const os64_html_node_t **wa_index_nodes;
    const struct garb_effect **wa_index_fx;
    size_t wa_index_n;
    DValue *wa_timeline, *wa_event_prototype, *wa_promise_then;
    /* CSS animations and transitions (CSSAnimation and the CSS animation
     * and transition events): the host's (count NULL for none); the
     * animations and the transitions the last step saw, for their events;
     * CSSAnimation's prototype, AnimationEvent's and TransitionEvent's. */
    os64_dom_css_animations_t wa_css;
    struct DWaSeen *wa_seen;
    size_t wa_nseen, wa_seen_cap;
    struct DWaTrSeen *wa_tr_seen;
    size_t wa_tr_nseen, wa_tr_seen_cap;
    uint32_t wa_css_pass;
    uint64_t wa_css_version;            /* the host's version as the last step read it */
    bool wa_css_listening;              /* whether the last step heard a CSS animation event's listener */
    bool wa_tr_listening;               /* and a transition event's */
    bool wa_tr_pending;                 /* the last step listed a transition with no start yet */
    uint64_t wa_tr_unlisted;            /* os64_dom_transitions_unlisted */
    uint64_t wa_tr_listed;              /* the highest transition id a step has listed (tr_step) */
    DValue *wa_css_prototype, *wa_tr_prototype, *wa_css_event_prototype, *wa_transition_event_prototype;
    DIdle *idle;
    size_t idle_count, idle_cap, idle_head, idle_split, idle_live, idle_runnable;
    uint32_t idle_handle;
    bool idle_open, idle_fresh, idle_running;
    uint64_t idle_start_ms, idle_start_us, idle_rested_ms;
    uint64_t idle_render_due; /* host rendering deadline, UINT64_MAX when unbounded */
    uint64_t idle_next_frame; /* the host's next frame, UINT64_MAX when it does not say */
    /* 0f's P8: each UI event interface's prototype (event.c), indexed by
     * D_UI_*; all NULL with the switch off. */
    DValue *ui_prototypes[D_UI_KINDS];
    /* The window's InputDeviceCapabilities (event.c), the one object a
     * person's input events carry as sourceCapabilities; made at its first
     * use, NULL before. */
    DValue *input_caps;
    /* Custom elements (custom.c): the registry, its definitions, the
     * reactions waiting and their queues; NULL with the switch off. */
    struct DCustomState *custom;
    /* MutationObserver (observer.c): its registrations, observers and their
     * record queues, NULL with the switch off; and how many observer objects
     * registrations hold. */
    struct DObservers *observers;
    size_t observers_held;
    /* IntersectionObserver (intersection.c): its observers, targets and
     * entries, NULL with the switch off; how many observer objects it
     * holds; and the host's geometry for its step. */
    struct DIntersections *intersections;
    size_t intersections_held;
    os64_dom_intersections_provider_t intersections_provider;
    void *intersections_opaque;
    /* The media elements' records, their queued tasks and the host
     * (media.c); NULL until the media row's install. */
    struct DMediaElements *media_elements;
    /* Media Source Extensions' state (mse.c): its classes and the object
     * URLs that name a MediaSource; NULL until the media row's install. */
    struct DMseState *mse;
    /* The Fullscreen API's state (fullscreen.c), made by its row; NULL with
     * the Modern Web off. */
    struct DFullscreen *fullscreen;
    /* The window document's focused element (focus.c), held in the
     * document, or NULL. */
    const os64_html_node_t *focused;
    /* The focus's facts its state bits are written from (focus.c § THE
     * STATE BITS): whether the window lacks the system's focus (the host's
     * word, os64_dom_window_focus; zero, the default, has it), whether the
     * focused element shows its focus (FOCUS_VISIBLE's rule), whether a
     * person's press made this document's last focus with no key since
     * (each document its own, as in Chrome: m8's frame field focused by
     * script after a press on the parent's button shows its ring), and
     * whether a change took the focused element, or the
     * FOCUS_WITHIN chain's foot, out of the tree, owing the fixup. */
    bool focus_window_away, focus_visible, focus_pointer, focus_removed;
    /* Whether the focus steps running now are a person's move (a press or
     * a key): their focus events carry the window's InputDeviceCapabilities,
     * a script's focus() and a label's activation none. Clear outside a
     * person's move; focus.c sets it around one, and clears it around any
     * steps nested inside one that no person made (a listener's focus()
     * or blur()), each time putting back what it found. */
    bool focus_person;
    /* The focused element let go while the fixup was owed, whose blur that
     * fixup sends (held, or NULL); and the focused element the owed fixup's
     * removal took (held, or NULL), which the fixup lets go only while it
     * is still the focus, so a focus made in between is never taken for
     * it. */
    const os64_html_node_t *focus_gone, *focus_taken;
    /* FOCUS_WITHIN's record: the focused element's flat-tree inclusive
     * ancestors, moved by focus.c within_move. */
    DStateChain focus_chain;
    /* The document version beyond its state bits
     * (os64_html_version_beyond_state) and the host's style generation the
     * focus step last judged the focused element and recorded its chain
     * at; `focus_step_judged` false until a step has, or after a step that
     * had no generation to key on. */
    uint64_t focus_step_version, focus_step_style;
    bool focus_step_judged;
    DMutationConsumer focus_mutations;
    /* The window document's autofocus candidates (focus.c § AUTOFOCUS),
     * its share of its top-level document's list: elements inserted with
     * `autofocus`, in insertion order, each held; and whether the host has
     * closed the share because its tree's flush is done (the top-level
     * document's processed flag, which the host keeps), after which none
     * is taken. A share the host drops is emptied and stays open. */
    const os64_html_node_t *autofocus[D_AUTOFOCUS];
    uint8_t nautofocus;
    bool autofocus_closed;
    struct DMediaSession *media_session;   /* media_session.c */
    /* The traversal row's walkers and iterators (walker.c). */
    struct DWalks *walks;
    /* DOM Range's records (range.c). */
    struct DRanges *ranges;
    /* d_body_context's element, made on first use; held. */
    const os64_html_node_t *body_context;
    /* ResizeObserver (resize.c), the same three. */
    struct DResizes *resizes;
    size_t resizes_held;
    os64_dom_resizes_provider_t resizes_provider;
    void *resizes_opaque;
    /* The targets this binding's intersection and resize observers observe
     * that its cluster's frames_observing counts (d_observing_add), and
     * whether its count is let go (d_observing_release), after which it
     * counts nothing more. */
    size_t frame_observing;
    bool frame_observing_released;
    /* Bytes the page keeps outside the engine (kept.c): every response
     * body and Blob's, what they hold against options.max_body_bytes, and
     * how many responses failed because their bytes could not be kept. */
    struct DKept *kept;
    size_t body_bytes;
    uint64_t bodies_refused;
    /* Ports remain reachable after their activity stops; this weak list lets
     * cleanup release messages waiting on ports that have not started. A
     * port shipped in a transfer list leaves it (message.c). */
    struct DPort *ports;
    /* WINDOWS A SCRIPT OPENS (window_open.inc, dom/windows.h): the host's
     * provider; the handles this binding keeps when it has no browsing
     * context; and, for a top document in a window a script opened, the
     * link to its opener and what os64_dom_window_opened said of it.
     * `disowned` is also set by `opener = null`; `closing` by the first
     * window.close() the provider was told of. */
    os64_dom_windows_t windows;
    DHandleList handles;
    /* The binding's lanes when it has no cluster (d_lanes). */
    DLanes lanes;
    os64_dom_link_t parent_link;
    uint32_t opened_flags;
    bool disowned, closing;
    /* toStringTag, hasInstance and isConcatSpreadable, taken at install by
     * a binding with no Location exotic to borrow them from. */
    JSAtom handle_symbols[3];
    void (*global_miss)(void *opaque, const char *name);
    void *global_miss_opaque;
    /* The member census (os64_dom_set_member_miss): its hook, and the
     * objects it watches with the interface each is heard as, sorted by
     * address (DCensus, classic.c). */
    void (*member_miss)(void *opaque, const char *interface, const char *name, bool statics);
    void *member_miss_opaque;
    /* The listing census's hook (os64_dom_set_member_listed), which names
     * what it hears from the same table. */
    void (*member_listed)(void *opaque, const char *interface, bool statics);
    void *member_listed_opaque;
    /* The question census's hooks (os64_dom_set_global_asked,
     * os64_dom_set_member_asked): what a page asked and found missing, apart
     * from what its lookups missed; the member one names what it hears from
     * the same table. */
    void (*global_asked)(void *opaque, const char *name);
    void *global_asked_opaque;
    void (*member_asked)(void *opaque, const char *interface, const char *name, bool statics);
    void *member_asked_opaque;
    struct DCensus *census;
    uint32_t census_count;
    /* The Window's name index (window_index.inc), NULL until a named lookup
     * made once the binding is installed (window_index_open, set by
     * install_binding as it finishes). */
    struct DWindowIndex *window_index;
    bool window_index_open;
    /* THE FRAME LIST (browsing_context.inc, d_frame_list): the document
     * tree's iframes in tree order, as the document stood at its placement
     * stamp `placed`, which the window's readers count while the cluster
     * has a hook. Made at the first read after the stamp moved (`made`
     * false: never made); the elements are borrowed, read only while the
     * stamp holds. */
    struct {
        const os64_html_node_t **at;
        size_t count, capacity;
        uint64_t placed;
        bool made;
    } frames;
    /* THE REMOVAL WATCH (browsing_context.inc, frame_watch): registered on
     * a holder at its first child context made while the cluster has a
     * hook, when a hook is set while it has children, or at its first
     * refused frame; kept. */
    DMutationConsumer frame_watch;
    bool frame_watching;
    size_t frame_refusals;
    /* THE ACT (d_frame_act): the placement stamp it last saw. */
    uint64_t frame_act_placed;
    /* THE FRAMES' HELD BLOB ENTRIES (browsing_context.inc § A frame's blob
     * address; dom/frames.h § A FRAME'S BLOB ADDRESS): a row an iframe of
     * this binding's document connected with, or given while connected, a
     * src naming a blob: entry the take found, the element borrowed and the
     * entry held, until the host takes it (os64_dom_frame_blob_take), its
     * src or srcdoc changes, the element leaves the document, the hook
     * refuses it, the src is unmarked (d_frame_unmark), or the rows are let
     * go (d_frame_blobs_release). `few` in
     * place, then one block grown by doubling up to D_FRAME_BLOBS_MAX rows;
     * `at` is NULL before the first row and again once the rows are let go,
     * `few` or that block between. */
    struct {
        DFrameBlob few[4];
        DFrameBlob *at;
        size_t count, capacity;
    } frame_blobs;
    /* THE FRAMES' POLICIES (browsing_context.inc § A frame's policies): a
     * row an iframe that was connected when this document's policies last
     * changed; NULL before the first. */
    struct {
        DFramePolicies *at;
        size_t count, capacity;
    } frame_policies;
};
#define D_NO_SCRIPT UINT32_MAX
/* Native walks not wholly described by the engine's task state. */
bool d_custom_busy(const os64_dom_t *);
bool d_observers_busy(const os64_dom_t *);
bool d_intersections_busy(const os64_dom_t *);
bool d_resizes_busy(const os64_dom_t *);
/* A binding whose departure finished, or that was drained: a target in its
 * document has no box any more, which an observer elsewhere reports once.
 * One only out of service (its realm retired) is not gone. */
bool d_binding_gone(const os64_dom_t *);
/* `gone` just became gone: every other live member's intersection
 * observers owe an update for the final reports of targets in its document
 * (d_intersections_final_owed). A resize observer needs no telling: its
 * `_owed` reads a gone target's last report. */
void d_observers_member_gone(os64_dom_t *gone);
void d_intersections_final_owed(os64_dom_t *);
void d_custom_cancel(os64_dom_t *);
void d_observers_cancel(os64_dom_t *);
void d_intersections_cancel(os64_dom_t *);
void d_performance_cancel(os64_dom_t *);
/* d_callback_script's answer when the runtime must stop: the exception is
 * pending, uncatchable, and the caller fails before it records anything. */
#define D_SCRIPT_FAILED (UINT32_MAX - 1)
#define D_SCRIPT_PAGE 0u
struct DScriptName {
    char *address;
    os64_dom_script_options_t options;
    bool muted;
};
typedef struct { char *data; size_t length; } DString;

/* The caller passes its own compiled ABI identity, including callback units.
 * Native state is carried by private function data, never opaque host slots. */
os64_dom_t *d_callback(JSContext *ctx, JSValueConst *data, const char *abi);
/* Guard an annotated Window member and resolve its actual receiver binding. */
os64_dom_t *d_member_callback(JSContext *, JSValueConst, int *, JSValueConst *, const char *);
bool d_member_access(os64_dom_t *, JSContext *, bool);
bool d_location_access(os64_dom_t *, JSContext *, bool);
/* The window a member answered from the BROWSING CONTEXT answers for, from
 * the window d_member_callback resolved: the window the context shows now
 * when the resolved one was navigated away from, its caller held to it by
 * d_member_access with the member's `cross`; otherwise the window itself.
 * NULL with the exception thrown. */
os64_dom_t *d_context_window(os64_dom_t *, JSContext *, bool cross);
/* The origin-bearing, delivery-active member of `any`'s cluster whose realm
 * holds the settings role asked (the engine's entry, incumbent or current
 * realm), or NULL: outside a checked settings scope, for a realm no such
 * member owns, and for a binding in no cluster. */
os64_dom_t *d_settings_binding(os64_dom_t *any, os64_js_settings_role_t role);
/* WHOSE code holds the role, for a question of origin alone (may this code
 * read that window?): d_settings_binding's search, but a binding whose realm
 * retired (its frame removed or navigated away from) still answers, since
 * its functions still run; a closed one does not. Never an act's entry,
 * incumbent or source: what may ACT is d_settings_binding's answer. */
os64_dom_t *d_origin_binding(os64_dom_t *any, os64_js_settings_role_t role);
/* window.postMessage's steps with the target already chosen (message.c), for
 * the cross-origin proxy's postMessage as for the Window's own member. */
JSValue d_window_post_message(os64_dom_t *target, JSContext *ctx, int argc, JSValueConst *argv);
/* WINDOWS A SCRIPT OPENS (window_open.inc; message.c posts through a handle).
 * d_handle: the handle `holder` files for `link` (an existing one while
 * script holds it), made in `ctx`; `parent` names the opened window's
 * handle for its opener. d_handle_live: whether its link is live now.
 * d_handle_tell: a verb asked of the host for its link (CLOSED for a
 * drained handle). d_handle_link: its link's token (OS64_DOM_NO_LINK once
 * drained). d_link_post: postMessage through a handle, `reader` the
 * method's binding. d_windows_quiescent: the quiescence a host's call into
 * dom/windows.h asks. */
JSValue d_handle(os64_dom_t *holder, JSContext *ctx, os64_dom_link_t link, bool parent);
void d_handles_drain(DHandleList *list);
bool d_handle_live(DHandle *h);
os64_dom_link_answer_t d_handle_tell(DHandle *h, const os64_dom_link_ask_t *ask);
os64_dom_link_t d_handle_link(const DHandle *h);
JSValue d_link_post(os64_dom_t *reader, JSContext *ctx, DHandle *h, int argc, JSValueConst *argv);
os64_js_status_t d_windows_quiescent(os64_dom_t *dom, os64_js_outcome_t *outcome);
/* window.open, the method's binding `dom`; and an opened window's own
 * opener, `opener = null`, close() and whether its BarProps read hidden. */
JSValue d_window_open(os64_dom_t *dom, JSContext *ctx, int argc, JSValueConst *argv);
JSValue d_window_opener(os64_dom_t *dom, JSContext *ctx);
void d_window_disown(os64_dom_t *dom);
void d_window_close(os64_dom_t *dom);
bool d_window_popup(const os64_dom_t *dom);
int d_window_open_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global);
void d_windows_drain(os64_dom_t *dom);
int d_location_exotic_install(os64_dom_t *, JSContext *, JSValueConst);
void d_location_exotic_drain(os64_dom_t *);
void d_exposure_counts(const os64_dom_t *, DExposureCounts *);
/* Private host seams. Prepare identity before author execution/publication. */
JSValue d_window_proxy(JSContext *, DBrowsingContext *);
/* A name the page reached for on its global and did not find, told to the
 * host's global-miss hook as the engine tells a lookup on the global
 * object itself (os64_dom_set_global_miss). The atom becomes text only
 * when a hook is listening and the name is a string; -1 with an exception
 * pending when the text cannot be made. */
int d_global_miss_heard(os64_dom_t *, JSContext *, JSAtom name);
/* The same for the member census (os64_dom_set_member_miss): a name a
 * lookup on `object` did not find, told as the engine tells a miss on a
 * marked object, for an object whose lookups the engine cannot hear end
 * (one that forwards them to another). Nothing while either census is
 * off, for an object the census does not watch, or for a symbol or an
 * index; -1 with an exception pending when the text cannot be made. */
int d_member_miss_heard(os64_dom_t *, JSContext *, JSValueConst object, JSAtom name);
/* Whether the script reading has its census on, for a forward that tells
 * the census its own miss: the binding of `any`'s cluster whose realm is
 * the nearest script's on the stack (JS_GetNearestScriptContext) has its
 * global-miss hook set. `ctx` is the context the read runs in, a builtin's
 * when another window's builtin read, so it names no reader. True with no
 * script on the stack, a host's own read; false for a script of no binding
 * of the cluster. No allocation, no engine entry. */
bool d_census_script_listens(const os64_dom_t *any, JSContext *);
/* The member census's table, given back (binding_free; no engine call). */
void d_member_census_free(os64_dom_t *);
/* A kept window's mark for its new document (classic.c says how). */
int d_census_room(os64_dom_t *dom, struct DCensus **room, char **name, uint32_t *room_count);
void d_census_room_free(os64_dom_t *dom, struct DCensus *room, char *name);
void d_census_mark_document(os64_dom_t *dom, JSContext *ctx, struct DCensus *room, char *name, uint32_t room_count);
/* Every census hook of a departing binding cleared and its table given
 * back, with no engine call: libdom's handlers stay on its context, where
 * each finds its hook NULL, and a window proxy this realm made is still
 * answered for the window it names now (classic.c § THE MEMBER CENSUS). */
void d_member_census_detach(os64_dom_t *);
void d_window_proxy_drain(os64_dom_t *);
os64_dom_t *d_window_proxy_target(JSValueConst);
JSValue d_window_identity(os64_dom_t *, JSContext *);
JSValueConst d_window_this(os64_dom_t *);
int d_window_identity_prepare(JSContext *, os64_dom_t *, DBrowsingContext *);
bool d_window_identity_fit(os64_dom_t *);
os64_js_status_t d_browsing_context_rename(DBrowsingContext *, uint64_t, os64_dom_t *, const char *, size_t);
/* The window's name in a binding in no cluster (browsing_context.inc § THE
 * WINDOW'S NAME): stored, or ADMISSION_REFUSED with the old one kept; and
 * given back at the binding's free. */
os64_js_status_t d_frameless_name_store(os64_dom_t *, const char *, size_t);
void d_window_name_free(os64_dom_t *);
/* The global's bootstrap prototypes: the immutable-prototype object a private
 * origin-bearing Window's chain uses (an ordinary one without an origin;
 * undefined selects Object.prototype for the EventTarget prototype's
 * parent), and WindowProperties, the object between Window.prototype and
 * `parent`, which every Window has. */
JSValue d_global_prototype(os64_dom_t *, JSContext *, JSValueConst);
JSValue d_window_named_prototype(os64_dom_t *, JSContext *, JSValueConst);
JSValue d_binding_global(os64_dom_t *, JSContext *);
JSValue d_custom_registry(os64_dom_t *, JSContext *);
int d_window_member_magic(os64_dom_t *, JSContext *, JSValueConst, const char *, int, int);

os64_js_status_t d_browsing_quiescent(os64_dom_cluster_t *, os64_js_outcome_t *);
/* What a CHILD context's creation needs, which script on the stack does not
 * fail (browsing_context.inc says why each part is kept or dropped). */
os64_js_status_t d_context_creatable(os64_dom_cluster_t *, os64_js_outcome_t *);
/* Lets go of the frame-element links whose holder is `holder`, or of every
 * link with NULL. Allocation-free; releasing a hold may reclaim a detached
 * subtree, so call it where no walk is under way. */
void d_context_release_frames(os64_dom_cluster_t *, const os64_dom_t *holder);
/* THE READ GATE script's answers about a frame element pass (contentWindow,
 * contentDocument, frameElement): the context is undiscarded and still
 * linked, its holder can take work (false from the holder's departure mark
 * on, before the link is released at its finish), the context is not marked
 * removed (frame_removed: its element or a frame above it was removed or
 * moved while the cluster had a hook, or was out of its document when a
 * hook was set; with no hook nothing marks it), and the element is
 * connected (shadow-including)
 * in the holder's document now. Allocation-free. */
bool d_frame_link_live(const DBrowsingContext *);
/* THE WINDOW'S FRAMES WITH A HOOK (browsing_context.inc § The frames the
 * window counts). While the cluster has a hook, a context's window counts
 * the iframes of its active document's tree, not its child contexts:
 * d_frames_counted says whether that holds for `context`, d_frame_list
 * gives them (-1 with an exception pending when the list cannot be made),
 * d_frame_count how many frames a window has either way (none for a context
 * discarded or marked removed, which only a cluster with a hook does),
 * d_frame_child the live
 * child holding one, and d_frame_ask offers one to the hook (-1 with an
 * exception pending when the task failed meanwhile; a refusal is remembered
 * on the element, D_BINDING_FRAME_REFUSED). */
bool d_frames_counted(const DBrowsingContext *context);
int d_frame_list(os64_dom_t *holder, JSContext *ctx, const os64_html_node_t *const **at, size_t *count);
int d_frame_count(const DBrowsingContext *context, JSContext *ctx, size_t *count);
DBrowsingContext *d_frame_child(const DBrowsingContext *parent, const os64_html_node_t *element);
int d_frame_ask(os64_dom_t *holder, JSContext *ctx, const os64_html_node_t *element);
void d_frame_list_free(os64_dom_t *dom);
/* THE ACT (dom/frames.h, os64_dom_frame_act_take): each change to `dom`'s
 * document, heard by its listener (mutation.c), stamps the iframes a
 * script's verb connected or whose src it set or removed. */
void d_frame_act(os64_dom_t *dom, const os64_html_change_t *change);
/* Lets go of every row of the binding's held frame blob entries
 * (os64_dom_t.frame_blobs) and the block that held them. */
void d_frame_blobs_release(os64_dom_t *dom);
/* `dom`'s document's policies, or its referrer policy, are no longer `was`,
 * borrowed, and `referrer`: each connected iframe with no row gets one that
 * remembers them. Where the change is a meta put in the tree, `put` is the
 * meta, and `end` the first node after all that came with it, NULL for
 * none: an iframe between the two was inserted after the meta, under the
 * policies of now, and gets no row. `put` is NULL for any other change. */
void d_frame_policies_note(os64_dom_t *dom, way_csp_list_t *was, way_policy_t referrer,
                           const os64_html_node_t *put, const os64_html_node_t *end);
void d_frame_policies_release(os64_dom_t *dom);
/* A frame's `src` or `srcdoc` set and not yet followed is unmarked: libhtml's
 * navigate mark cleared, and the blob entry its holder kept for that `src`
 * let go, since the host will not follow it. */
void d_frame_unmark(DBrowsingContext *context);
void d_navigation_authority_free(os64_dom_cluster_t *);
/* Whether the binding is closed, or its cluster poisoned or drained: what
 * d_context refuses first, for a member that answers without it. */
bool d_closed(const os64_dom_t *dom);
bool d_context(os64_dom_t *dom, JSContext *ctx, const char *abi);
/* d_context's answer for libdom's own ABI, with nothing thrown: for a hook
 * whose refusal is an answer of its own rather than an error. */
bool d_context_usable(os64_dom_t *dom, JSContext *ctx);
/* Scheduling eligibility is separate from retained-object usability. */
bool d_activity_eligible(const os64_dom_t *dom);
bool d_delivery_active(const os64_dom_t *dom);
/* A target added to one of `dom`'s intersection or resize observers:
 * true when the cluster's frames_observing counts it (`dom` is a frame,
 * its context has a parent, and its count is not let go), which the
 * target keeps and hands back to d_observing_remove. */
bool d_observing_add(os64_dom_t *dom);
void d_observing_remove(os64_dom_t *dom, bool counted);
/* `dom`'s counted targets taken off its cluster's count at once: a binding
 * whose departure finished, or that was drained, steps no observer again. */
void d_observing_release(os64_dom_t *dom);
/* THE OWN-REALM RULE, on which every fast path that skips a search rests:
 * the realm the full path would resolve IS the target's own realm, and
 * that realm's document is its browsing context's ACTIVE one. Same realm
 * is same origin by identity; the active test is what keeps a departed
 * document's script, whose realm is still its own, from reaching the new
 * document through the old proxy. Two compares (a binding with no browsing
 * context never passes); `asking` is the context the full path would
 * resolve for the same operation, so a caller passes exactly what its full
 * path reads: the proxy's CURRENT realm and member_access's NATIVE_CALLER
 * are the caller's, while d_context's is the ctx the native was handed,
 * which for a libdom function is its own realm (patch 0051), not the
 * caller's. Anything else takes the full path unchanged.
 *
 * What the rule answers is the full path's search for the source binding
 * and its comparison of origins, and nothing else: a fast path still asks
 * libjs the admission checks its full path's query makes before resolving
 * (os64_js_query_lendable, os64_js_query_settings_open), so whatever
 * refuses that query (a failed or cancelled runtime; for the settings query
 * also callback cleanup, a private setup, or no settings scope open) sends
 * it down the full path to raise its own error. */
static inline bool d_own_realm(const os64_dom_t *target, const JSContext *asking)
{
    return asking == target->own_context && target->browsing_context &&
        target->browsing_context->active == target;
}
/* THE WORK COUNTER. Native work cannot be preempted, so a call checks the
 * script budget after it (os64_js_check_budget), and the check reads the
 * clock: a system call on os64, and a millisecond of page time on the WPT
 * runner's clock, which is more than a short style read costs. So a call
 * charges `dom->work` for what it did (d_work), and the budget is checked
 * when the count reaches D_WORK_CHECK, the count then starting over.
 * - A call checks before it works (an entry charge of nothing, which
 *   checks when the count is at the threshold) and charges its work when
 *   it is done, by whatever path it ends, refused or failed included: the
 *   charge sits where the walk ends, not on the path that succeeds.
 * - The charge and the check are on ONE binding, so the count a call
 *   raises is the count its own next check reads: a style call's is the
 *   binding it came in through (the member's own, or the style object's
 *   for its exotic methods), a geometry or view call's the binding whose
 *   provider it asks (an element's owner). Each is one of the running
 *   script's cluster, and every binding of a cluster checks the same
 *   budget: they share the cluster's runtime, which os64_js_check_budget
 *   reads.
 * - A failed check throws at the call that made it and leaves the count at
 *   the threshold, so every later call on that binding checks before it
 *   works. A call ending with an exception already pending counts its work
 *   without a check (d_work_count), the exception standing, and the next
 *   call checks.
 * - So work done past the budget's end is at most a threshold and one
 *   call's own work for each binding the script calls through; a style
 *   call's own work is bounded by its text, STYLE_MAX (style.c).
 * - The unit is a byte of declaration text a style walk passes: the walk
 *   parses every declaration it passes, which is most of a style call's
 *   cost.
 * - D_WORK_CHECK is 16384 bytes: about 500 reads of a three-declaration
 *   style, under 3 ms of host time at frames_cost's styleRead (5.4 us a
 *   read of 33 bytes). The clock is read once in hundreds of such calls,
 *   and a loop of short style calls overruns the budget by milliseconds.
 * - D_WORK_ANSWERED is what a geometry, view or computed-style call
 *   answered from a layout already made charges: about a short
 *   declaration's walk. It is not measured; it only has to be small next
 *   to the threshold and more than nothing, so a loop of such calls still
 *   reaches a check.
 * - A call that made a layout or a restyle, or that waited on a host's
 *   answer (a frame made, a window found, a navigation judged), checks at
 *   once (d_work_check): its work has no bound worth counting. */
#define D_WORK_CHECK ((uint32_t)16384)
#define D_WORK_ANSWERED ((uint32_t)64)
/* `units` charged to `dom`, then the budget checked if the count reached
 * D_WORK_CHECK; false with InvalidStateError (`message`) thrown when the
 * check fails, the count left at the threshold so the next call checks
 * too. */
bool d_work(os64_dom_t *dom, JSContext *ctx, size_t units, const char *message);
/* `units` counted and nothing checked, the count stopping at D_WORK_CHECK:
 * for a call that ends with an exception already pending, which a failed
 * check must not replace. A count at the threshold makes the binding's
 * next d_work check, so that call throws the budget's error. */
void d_work_count(os64_dom_t *dom, size_t units);
/* The budget checked now, the count starting over: false with
 * InvalidStateError (`message`) thrown when it fails. */
bool d_work_check(os64_dom_t *dom, JSContext *ctx, const char *message);
/* After a provider call that reported `layouts`: the budget checked now
 * when it made a layout or a restyle, D_WORK_ANSWERED charged when it
 * answered from one already made. */
bool d_work_after_layout(os64_dom_t *dom, JSContext *ctx, uint64_t layouts, const char *message);

static inline bool d_is_worker(const os64_dom_t *dom) { return dom->kind == D_KIND_WORKER; }
/* THE OWNER'S DOOR (core.c): what a member that needs its owner's
 * document services may do, asked after argument conversion unless the
 * member says why it asks sooner, and asked again after any call that can
 * retire the owner (a provider read, the page's code) and before what the
 * member leaves behind it: an entry, a registration, a request. LIVE: go on.
 * INERT: the owner's realm has retired and nothing else is wrong with the
 * binding; nothing is thrown, one quiet act is counted, and the member
 * answers its inert answer (inert.inc), as Chrome 159 answers a removed
 * window's member (a member that goes on instead asks d_owner_look).
 * THROWN: an exception is pending (InvalidStateError for an owner closed,
 * installing, poisoned, drained or recovering, or what a helper threw). A
 * struct, so an answer cannot be read as a truth value: every caller says
 * what its member answers when INERT. A helper that
 * meets the door hands back the same type, what it made going through an
 * out-parameter that its caller reads only on LIVE unless the helper says
 * what it writes there otherwise. */
typedef enum { D_OWNER_LIVE = 1, D_OWNER_INERT, D_OWNER_THROWN } d_owner_is;
typedef struct {
    d_owner_is is;
} d_owner_t;
d_owner_t d_owner_live(os64_dom_t *dom, JSContext *ctx);
/* The door for a member that goes on as a live window's when INERT (an
 * object made as a live one's is, a walk over the retired document's
 * tree, randomness from a live member's host): the same three answers,
 * but its INERT is no quiet answer and is not counted. */
d_owner_t d_owner_look(os64_dom_t *dom, JSContext *ctx);
/* Owner-thread provider loans include consuming and releasing borrowed output.
 * The cluster count makes a sibling's outstanding loan visible to cleanup.
 * Coverage is inventoried in IFRAME_F3_PROVIDERS.md. d_owner_borrow is
 * the door with the loan taken on LIVE alone. */
bool d_provider_enter(os64_dom_t *dom);
d_owner_t d_owner_borrow(os64_dom_t *dom, JSContext *ctx);
/* One act answered quietly for a retired window, counted on its cluster
 * (none without one). */
void d_quiet_act(os64_dom_t *dom);
/* A member's inert answer of a primitive kind (inert.inc's rows): the
 * value, or the row's throw made in `ctx` with JS_EXCEPTION. */
JSValue d_inert(JSContext *ctx, unsigned row);
/* What a member answers for a door that did not say LIVE: its row's
 * inert answer for INERT, JS_EXCEPTION (pending already) for THROWN. */
static inline JSValue d_owner_refusal(JSContext *ctx, d_owner_t owner, unsigned row)
{
    return owner.is == D_OWNER_INERT ? d_inert(ctx, row) : JS_EXCEPTION;
}
/* Native cleanup may borrow an inactive provider after checking its own
 * safe-point barriers. This does not admit new page activity. */
void d_provider_hold(os64_dom_t *dom);
void d_provider_leave(os64_dom_t *dom);
bool d_provider_busy(const os64_dom_t *dom);
/* The stop a host's synchronous run asks between its waits (a synchronous
 * XMLHttpRequest, importScripts), `ctx` the binding: true once the binding
 * is inactive or the script task is out of budget. libjs's check answers
 * no once the task's deadline has passed or the runtime was cancelled, and
 * latches it, so a run that outlives the task ends the task the way any
 * script out of time ends: one mechanism, not two. */
bool d_task_stop(void *ctx);
/* Read-only host queries borrow mutable provider state. Inactive documents
 * return their saved samples without calling the host. Service creators
 * must recheck activity after a clock callback before publishing work. */
uint64_t d_host_now_ms(const os64_dom_t *dom);
uint64_t d_host_now_us(const os64_dom_t *dom);
/* 1 permits a host callback, 0 suppresses it, -1 leaves a lookup exception.
 * activity is the operation's current document, not the callback's creator. */
int d_delivery_eligible(os64_dom_t *activity, JSContext *ctx, JSValueConst callback);
/* Function-only eligibility for document-neutral data iteration. `owner`
 * identifies the runtime, not an activity document. Scheduled work must use
 * d_delivery_eligible instead. A required inactive callback throws. */
int d_callback_eligible(os64_dom_t *owner, JSContext *ctx, JSValueConst callback);
bool d_require_callback(os64_dom_t *owner, JSContext *ctx, JSValueConst callback);
/* A block of the binding's own, charged to max_bytes and counted under
 * `kind` (MEMORY_CENSUS.md § 4); d_alloc is d_alloc_kind's OTHER. Zeroed.
 * d_free reads the kind back from the block, so nothing else is passed. */
void *d_alloc_kind(os64_dom_t *dom, size_t size, os64_dom_mem_kind_t kind);
/* The same, for a libdom helper between its caller and d_alloc_kind: a
 * region the heap takes is booked to `caller` (os64/mem.h, the `_from`
 * doors), the helper's own return address. */
void *d_alloc_kind_from(os64_dom_t *dom, size_t size, os64_dom_mem_kind_t kind, const void *caller);
void *d_alloc(os64_dom_t *dom, size_t size);
void d_free(os64_dom_t *dom, void *ptr);
JSValue d_error(JSContext *ctx, const char *name, const char *message);
/* A dictionary argument (WebIDL § 3.2.17): argv[at] undefined, null or
 * missing is an empty one, any other value that is not an object a
 * TypeError. 1 an object, 0 empty, -1 with the exception pending. */
int d_dictionary(JSContext *ctx, int argc, JSValueConst *argv, int at);
/* A member of a dictionary a caller handed (WebIDL's [[Get]] of each
 * member): the page's object read for what it holds, which is no page
 * reaching for a member, so this lookup's own miss is told to no census
 * (libjs patch 0069): an SVGPoint handed as a DOMPointInit is not heard
 * lacking `w`. A getter (the page's or the platform's) or a proxy's trap
 * it runs makes lookups of its own, heard as any are; so does an exotic
 * object's get_property, which is told nothing of the flag (another
 * window's proxy or location handed as a dictionary is heard by that
 * window as their forwards hear any read; DEBTS.md books it). */
static inline JSValue d_dictionary_get(JSContext *ctx, JSValueConst dict, const char *name)
{
    return JS_GetPropertyStrUnheard(ctx, dict, name);
}
static inline JSValue d_dictionary_get_atom(JSContext *ctx, JSValueConst dict, JSAtom name)
{
    return JS_GetPropertyUnheard(ctx, dict, name);
}
/* How markup is to be parsed: whether its scripts run, and where that was
 * said. NONE is a member that takes no options; one that takes them says on
 * the way in whether it reads `runScripts` (READ) or not (UNREAD), and TRUSTED
 * is a policy's own object. */
typedef enum { D_OPTIONS_NONE, D_OPTIONS_READ, D_OPTIONS_UNREAD, D_OPTIONS_TRUSTED } DOptionsFrom;
typedef struct { bool run; DOptionsFrom from; } DHtmlOptions;
/* argv[1] as (SetHTMLUnsafeOptions or TrustedHTMLParserOptions), for
 * member `op` of `interface` (content.c), into `*options`: 0, or -1
 * thrown. */
int d_html_options(JSContext *ctx, const char *op, const char *interface, int argc, JSValueConst *argv,
                   DHtmlOptions *options);
/* The dictionary alone, `options` an object, undefined or null. */
int d_html_options_value(JSContext *ctx, JSValueConst options, bool *run);
JSValue d_html_error(JSContext *ctx, int64_t status);
JSValue d_page_error(JSContext *ctx, int64_t status);
DValue *d_retain(os64_dom_t *dom, JSContext *ctx, JSValue value);
/* Undoes the latest d_retain, for a caller whose next step failed: `entry`
 * must still be the registry's head, nothing retained since, and its value
 * is freed with it. */
void d_unretain(os64_dom_t *dom, JSContext *ctx, DValue *entry);
/* The same for a plain retained value anywhere in the registry (a walk,
 * for a rare caller): one no wrapper, listener or node record hangs on,
 * which nothing else names. Absent, nothing is done. */
void d_unretain_found(os64_dom_t *dom, JSContext *ctx, DValue *entry);
/* An entry's DValueMore to read: its own, or an empty one when it has
 * none. Never written through. */
extern const DValueMore d_no_more;
static inline const DValueMore *d_more_peek(const DValue *entry)
{
    return entry != NULL && entry->more != NULL ? entry->more : &d_no_more;
}
/* An entry's DValueMore to write, made zeroed the first time; NULL when the
 * budget refuses it, with a QuotaExceededError pending on `ctx` when one is
 * given. */
DValueMore *d_more(os64_dom_t *dom, JSContext *ctx, DValue *entry);
/* Frees the entry's DValueMore, after its members have been released. */
void d_more_free(os64_dom_t *dom, DValue *entry);
/* The function `name` of `from`, taken at install, before any page ran,
 * and kept for the binding's life (the registry owns the reference
 * d_retain is given): the engine's own, whatever a page later puts there.
 * NULL, with a TypeError pending, when it is no function. */
DValue *d_intrinsic(os64_dom_t *dom, JSContext *ctx, JSValueConst from, const char *name);
/* Whether `value` is the very object `held` holds (false for NULL): the
 * brand check of a member of an object the binding makes one of. */
bool d_same_object(JSValueConst value, const DValue *held);
/* THE RECEIVER'S BINDING: A MEMBER ACTS ON THE WINDOW ITS RECEIVER
 * BELONGS TO. A page can take a member from one window's interface (a
 * frame's `History.prototype.pushState`) and call it on another window's
 * object (the page's `history`); other browsers answer for, and act on,
 * the window of the object it is called on, and make what it makes in
 * that window's realm. The member's own binding (`dom`, d_callback's) is
 * the default receiver of a Window member called with no `this`
 * (d_member_callback) and nothing else. So a member of an object each
 * window has one of checks the receiver's brand, then finds the
 * receiver's binding once, and acts on it:
 *   - d_receiver_binding, for an object the binding holds by identity
 *     (`kind`): `dom` when `self` is its own object of the kind, one
 *     compare; else the binding of its cluster whose object it is and
 *     that was made with the Modern Web's objects or without them as
 *     `dom` was, a walk of the cluster (at most its count of bindings,
 *     pointer compares, no allocation, no engine entry).
 *   - d_receiver_admit, for an object whose record names its binding
 *     (`owner`, read from the record by the caller in one load).
 * (A node is the other case: its members, a document's makers among them,
 * take the binding the node was made in, d_owner or d_creation_owner, as
 * d_wrap does, and keep the node rules' own checks: the node is of the
 * member's cluster, and no tripwire is asked.)
 * Through either function, another binding than `dom` is admitted only
 * when it is of `dom`'s cluster and the caller's code is of its origin, a
 * retired caller's included (core.c
 * says why WebIDL asks no such question and this tripwire does), so every
 * member that finds its binding from its receiver, by identity or by
 * record, takes the tripwire. NULL,
 * with a TypeError pending, when there is no such binding
 * (d_throw_receiver's words, `expected` for d_receiver_admit: Blink's
 * under the Chrome agent). The security question of a Window or a
 * Location stays with d_member_access and d_location_access. The
 * binding found is not asked at d_context's door: a cluster's members
 * close together, and one whose install failed holds no object to be
 * found by. A receiver whose window has gone, its departure finished
 * or not, is still found (its objects stay where the walk and the
 * records look) and is answered as that window's own member answers
 * it: History's inactive document refuses with a SecurityError, a
 * Storage refuses with one (storage.c receiver), and what reads only
 * the object itself answers (a Selection's count, a Range's clone, a
 * Performance's clock), as in Chrome 159; what asks the document's host
 * service passes the owner's door (d_owner_live), which answers a retired
 * window's member with its inert row (inert_rows.txt: Navigator's agent,
 * Screen's lengths, a Range's rects, a MediaQueryList's match), as
 * Chrome 159 answers there.
 * d_receiver_realm is where a member makes what it hands back: the
 * receiver's binding's realm, retired or not, as Chrome 159 makes a
 * removed frame's objects in that frame's realm; `ctx` only when the
 * engine has no context for it. What a member throws is made in its own
 * realm, `ctx`. Where Chrome 159 does otherwise the member says so where
 * it makes it (a WebIDL default toJSON's object is the member's;
 * structuredClone's DataCloneError is the receiver's), and a promise
 * its steps make is the receiver's, rejection and all (d_object_realm). */
typedef enum {
    D_RECEIVER_NAVIGATOR, D_RECEIVER_SCREEN, D_RECEIVER_PLUGINS, D_RECEIVER_MIME_TYPES,
    D_RECEIVER_HISTORY, D_RECEIVER_SELECTION, D_RECEIVER_CRYPTO, D_RECEIVER_SUBTLE,
    D_RECEIVER_USER_ACTIVATION
} DReceiver;
os64_dom_t *d_receiver_binding(os64_dom_t *dom, JSContext *ctx, JSValueConst self, DReceiver kind);
os64_dom_t *d_receiver_admit(os64_dom_t *dom, JSContext *ctx, os64_dom_t *owner, const char *expected);
JSContext *d_receiver_realm(os64_dom_t *owner, JSContext *ctx);
/* A PROMISE A MEMBER'S STEPS MAKE is made in the realm of the object it
 * was called on (WebIDL's "relevant realm of this"), and so are its value
 * and the exception a step rejects it with. Which realm that is, is the
 * member's to say: a window's member's d_receiver_realm; a body's, a
 * blob's, a style sheet's and img.decode's d_object_realm, the wrapper's
 * own creation realm (`ctx` when the engine no longer knows it); media
 * play's and requestFullscreen's d_receiver_realm of the element's owner
 * window (d_owner), which a node adopted into another document changes.
 * A refusal BEFORE the steps make their promise (an argument that does
 * not convert, an algorithm that does not normalize, a body already read,
 * exitFullscreen's document with no fullscreen element) is the member's:
 * WebIDL returns a promise rejected with what the operation threw, both
 * made in `ctx`. Fetch's network error, the host's refusal at the start
 * and an answer that is one alike, is the member's too, made in the realm
 * of the Request the member made, while the promise is the receiver's.
 * Every half is Chrome 159's, for a live frame's member, a removed one's
 * and a navigated one's alike (frames-f3 kit chrome_f36b_d.txt and
 * chrome_f36b_e.txt). So a member kept from a retired frame and called
 * on a live object settles: a promise of the retired realm's that waits
 * could never be (libjs realm_call refuses its resolving functions),
 * while one rejected at once needs no call. */
JSContext *d_object_realm(JSContext *ctx, JSValueConst object);
/* A member's function is made with JS_NewCFunctionDataOwnRealm (patch
 * 0051): its body is handed the context it was made in, whoever calls it,
 * the realm WebIDL's operations and attributes run in, where what it
 * throws is made. What it acts on, and what it makes and hands back, are
 * its receiver's window's (d_receiver_binding). NATIVE_CALLER is still
 * the realm current before the call, for the checks that ask
 * (member_access). Each is named as WebIDL names
 * it: an operation `name`, an attribute's functions "get name" and "set
 * name"; `argc` is an operation's `length`, its count of required
 * arguments. The engine pads a call's arguments with undefined up to the
 * length and hands the body the caller's own count, so a body reads an
 * argument at or past the length only after checking that count. An
 * operation's property is writable, enumerable and configurable, as WebIDL
 * defines a regular, static or namespace operation's, and Chrome 159 has
 * each kind (frames-f3 kit missing_probe/chrome_kinds_secure.txt);
 * d_accessor's is enumerable and configurable. */
int d_method(os64_dom_t *dom, JSContext *ctx, JSValueConst target,
             const char *name, JSCFunctionData *fn, int argc, int magic);
/* d_method whose function also holds `held`, its data[1]. */
int d_method_held(os64_dom_t *dom, JSContext *ctx, JSValueConst target, const char *name, JSCFunctionData *fn,
                  int argc, int magic, JSValueConst held);
/* d_method_held for a function that stands in for one of the language's
 * own built-ins (Function.prototype.toString under the Chrome agent): its
 * property is writable and configurable, NOT enumerable, as ECMAScript
 * defines every built-in method's, so a for-in over an object that
 * inherits it still does not list it. */
int d_language_method_held(os64_dom_t *dom, JSContext *ctx, JSValueConst target, const char *name,
                           JSCFunctionData *fn, int argc, int magic, JSValueConst held);
/* `function`'s name made `prefix` and `name` together, as WebIDL names a
 * member's function (§ 3.7): "" and an operation's or an interface's
 * identifier, "get " or "set " and an attribute's. A function the engine
 * makes has the empty name until it is given one. 0, or -1 with an
 * exception pending. */
int d_function_name(JSContext *ctx, JSValueConst function, const char *prefix, const char *name);
int d_accessor(os64_dom_t *dom, JSContext *ctx, JSValueConst target,
               const char *name, JSCFunctionData *fn, int magic, bool writable);
/* A getter-only accessor `name` on `target`, with `flags`, answering
 * `held` (which its function holds) while the binding is open: the
 * cheapest member there is, for a read a page makes on nearly every line
 * (core.c). */
int d_held_getter(os64_dom_t *dom, JSContext *ctx, JSValueConst target, const char *name, JSValueConst held,
                  int flags);
JSValue d_wrap(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *node);
/* d_wrap for an interface's constructor: a node with no wrapper yet gets
 * one whose prototype is `prototype` when that is an object (new.target's,
 * WebIDL's "get prototype from constructor"), else its kind's; identity,
 * holds and the registry are d_wrap's. */
JSValue d_wrap_constructed(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *node,
                           JSValueConst prototype);
/* The tree node a value wraps, or NULL with a TypeError thrown: one that
 * names an Attr when the value is one, which is a Node with no place in the
 * tree. */
const os64_html_node_t *d_node(os64_dom_t *dom, JSContext *ctx, JSValueConst value);
/* Current document services, distinct from wrapper allocation/creation owner.
 * The node must already have passed a brand and cluster-membership check. */
os64_dom_t *d_owner(os64_dom_t *, const os64_html_node_t *);
os64_dom_t *d_creation_owner(os64_dom_t *, const os64_html_node_t *);
bool d_same_cluster(const os64_dom_t *, const os64_dom_t *);
/* The record of the node's wrapper, or NULL when it has none (a dead
 * record counts as none). */
DValue *d_find(os64_dom_t *dom, const os64_html_node_t *node);
/* Room for `need` records on one of a binding's turn lists (os64_dom's
 * `images`, `canvases`, `sweeps`), growing it; false, the list as it was,
 * when it cannot grow. */
bool d_turn_list_room(os64_dom_t *dom, DValue ***list, size_t n, size_t *cap, size_t need);
/* A canvas element's record whose context a method has used, whose size
 * changed, or which came back into the window's tree: on its binding's
 * `canvases` until a damage visit finds nothing to tell or finds it out of
 * the tree (canvas.c). Nothing for a canvas with no context. */
void d_canvas_touch(DValue *e);
/* A 2D context method: the receiver checked, then `body`, then the canvas
 * touched. The touch comes after the body because converting an argument
 * runs page code, which can force a layout whose damage visit takes a
 * canvas with nothing yet to tell off the list before the drawing. */
typedef JSValue (*d_canvas_body)(JSContext *ctx, os64_dom_t *dom, DValue *e, int argc, JSValueConst *argv,
                                 int magic);
JSValue d_canvas_method(JSContext *ctx, JSValueConst self, JSValue *data, d_canvas_body body, int argc,
                        JSValueConst *argv, int magic);
/* An image element's answer may have changed where no image provider can
 * see it: a wrapper made for one, its source changed, or a node moved from
 * one document to another (by adoptNode, or by an insertion under a parent
 * in another document), which the provider's view of either document need
 * not show. The image check's next pass walks its images whatever the
 * provider says. */
void d_images_moved(os64_dom_t *dom);
/* `root`'s tree has moved from document `from` to `to` (dom, a binding of
 * the cluster that holds `to`): d_images_moved for the binding it left and
 * the one it entered, the decodes its old binding kept rejected, and an
 * adoptedCallback queued for each custom element. Called for adoptNode and
 * for each node an insertion's change says it adopted (adopted_from). */
void d_documents_adopted(os64_dom_t *dom, const os64_html_node_t *root, const os64_html_node_t *from,
                         const os64_html_node_t *to);
/* The record of the node's wrapper, the wrapper made when it has none, and
 * the wrapper itself in *held, which the caller frees when it is done with
 * the record. NULL with an exception pending when it could not be made. */
DValue *d_wrap_record(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *node, JSValue *held);
/* HOLDERS: a holder that can hand a node back to script holds the node's
 * wrapper as well as the node, so the node's tree keeps what the page hung
 * on it while the holder lives. d_holder_take answers the wrapper (made if
 * the node has none) as a count the holder owns, freed when the holder is;
 * JS_UNDEFINED, with no exception left pending, for a NULL node, a closed
 * binding, or when it could not be made. A holder whose record is a JS
 * object's own state (a Range, a walker, a KeyframeEffect) reports the
 * count in its class's mark; a record the binding keeps for itself (a
 * queue's entry, an observer's registration or root) keeps it as a root
 * while it lasts. Drain releases what holders keep, as their records are
 * freed after the engine is. */
JSValue d_holder_take(os64_dom_t *dom, const os64_html_node_t *node);
/* Whether the record is a node wrapper's (wrapper_attach gave it its node). */
static inline bool d_node_wrapper(const DValue *entry) { return entry->node != NULL; }
/* The Node class's mark: every count a wrapper's record owns. */
void d_node_mark(JSRuntime *rt, JSValueConst value, JS_MarkFunc *mark);
/* VIEWS: an object an element's record keeps for it ([SameObject]: style,
 * classList, attributes, a kept collection (DQuery)...). The record owns
 * the view's count (its registry value, which d_node_mark reports) and the
 * view owns one count on the element's wrapper, so a view held alone keeps
 * its element. d_view_keep takes that count for a view's record (`holder`);
 * d_view_mark reports it and d_view_release lets it go, from the view
 * class's mark and finalizer, and at drain. */
void d_view_keep(const DValue *owner, DValue *view);
void d_view_mark(JSRuntime *rt, const DValue *view, JS_MarkFunc *mark);
void d_view_release(JSRuntime *rt, DValue *view);
/* A view class's mark and finalizer, when its object's opaque is its own
 * record. */
void d_view_class_mark(JSRuntime *rt, JSValueConst value, JS_MarkFunc *mark);
void d_view_class_finalize(JSRuntime *rt, JSValue value);
/* The element's attached Attrs' counts (attr.c), and a root's
 * adoptedStyleSheets array and its assigner (adopted.c), for d_node_mark. */
void d_attrs_mark(JSRuntime *rt, const DValue *element, JS_MarkFunc *mark);
void d_adopted_mark(JSRuntime *rt, const DValueMore *more, JS_MarkFunc *mark);
int d_point_install(os64_dom_t *, JSContext *, JSValueConst);
int d_point_dictionary(JSContext *, JSValueConst, double out[4]);
bool d_svg_geometry_node(const os64_html_node_t *);
/* The prototype an SVG element's wrapper takes: its tag's interface's,
 * exact in case, or SVGElement's for any other name; any other node's
 * kind's (d_node_kind). */
JSValueConst d_svg_prototype(os64_dom_t *, const os64_html_node_t *);
/* Shadow trees' surface (shadow.c, SHADOW_DOM.md § 7): the two prototypes,
 * made at creation when the surface is on (NULL otherwise); the prototype
 * a node's wrapper takes, refined for a CDATA section and a processing
 * instruction (data_nodes.c), a document (HTMLDocument's: implementation.c
 * passes XMLDocument's for an XML one), then a shadow root and a slot,
 * before SVG's;
 * the members and interfaces, which
 * d_modern_install puts on with options.shadow_trees; the names it puts on
 * window, by index, NULL past the last. */
int d_shadow_prototypes(os64_dom_t *dom, JSContext *ctx);
JSValueConst d_node_prototype(os64_dom_t *dom, const os64_html_node_t *n);
int d_shadow_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global);
/* CDATASection and ProcessingInstruction (data_nodes.c): their prototypes,
 * made with the binding's own; and the Modern Web row that names them and
 * puts createCDATASection and createProcessingInstruction on Document. */
int d_data_prototypes(os64_dom_t *dom, JSContext *ctx);
int d_data_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global);
/* new Document() (implementation.c): Document's constructor. */
JSValue d_document_constructor(JSContext *ctx, JSValueConst new_target, int argc, JSValueConst *argv);
/* HTMLDocument and XMLDocument (implementation.c): their prototypes, made
 * with the binding's own, and the Modern Web row that names them. */
int d_document_prototypes(os64_dom_t *dom, JSContext *ctx);
int d_document_kinds_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global);
const char *d_shadow_name(size_t index);
/* Whether a custom element definition lists "shadow" in disabledFeatures
 * (custom.c). */
bool d_custom_disables_shadow(os64_dom_t *dom, const os64_html_node_t *element);
/* The same question for an element no binding has seen, in a parse's own
 * document (content.c's declarative templates): its definition by name in
 * `dom`'s registry. */
bool d_custom_name_disables_shadow(os64_dom_t *dom, const os64_html_node_t *element);
/* The interfaces that are a name and no more (name_only.c, LIBDOM.md
 * § The name-only interfaces): every row's prototype, made with the
 * binding's node prototypes, switch on or off, so a wrapper's chain is
 * the same either way; the Modern Web's row, which makes their interface
 * objects and window properties; a row by name (-1 for none); and a row's
 * prototype by name, undefined for none. */
int d_name_only_prototypes(os64_dom_t *, JSContext *);
int d_name_only_install(os64_dom_t *, JSContext *, JSValueConst);
int d_name_only_row(const char *name);
JSValueConst d_name_only_prototype(const os64_dom_t *, const char *name);
/* Whether row `row` is the row named `ancestor` or inherits it through the
 * table's parents (false for -1). */
bool d_name_only_inherits(int row, const char *ancestor);
/* Each SVG tag's row (svg_geometry.c), after d_name_only_prototypes; and
 * the Modern Web's row that puts SVG's geometry members on their rows'
 * prototypes. */
int d_svg_prototypes(os64_dom_t *, JSContext *);
int d_svg_geometry_install(os64_dom_t *, JSContext *, JSValueConst);
int d_geometry_install(os64_dom_t *dom, JSContext *ctx);
/* An HTML element's geometry snapshot through the provider, the work
 * charged and the budget checked either side; a foreign element's is all
 * zeros without asking. `need` says which members the caller will read
 * (os64_dom_geometry_need_t). The owner's door's answer: on INERT `*out`
 * is the empty snapshot, a foreign element's, which is what Chrome's
 * members answer for a retired window (every number 0, no box), so a
 * caller answers from it as it would on LIVE and refuses only THROWN. */
d_owner_t d_geometry_read(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *element,
                          os64_dom_geometry_need_t need, os64_dom_geometry_t *out);
/* The element scroll row (view.c). */
int d_element_scroll_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global);
int d_node_install(os64_dom_t *dom, JSContext *ctx);
int d_event_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global);
/* Document.prototype's handlers, its own, then GlobalEventHandlers' and
 * DocumentAndElementEventHandlers', as Chrome lists them, after every row
 * has given it its other members (event.c). */
int d_event_document_install(os64_dom_t *dom, JSContext *ctx);
int d_timer_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global);
int d_window_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global);
void d_event_drain(os64_dom_t *dom);
void d_event_free(os64_dom_t *dom, DValue *entry);
void d_timer_drain(os64_dom_t *dom);
void d_timer_free(os64_dom_t *dom);
/* A timer the binding sets for itself (AbortSignal.timeout, an
 * XMLHttpRequest's timeout, an idle callback's timeout): `callback` (taken)
 * is called with no arguments once, `delay` ms from now on the host's
 * clock, as one of the page's timers, though clearTimeout and
 * clearInterval cannot cancel it; only d_timer_cancel can. The owner's
 * door's answer (`callback` freed unless LIVE), its id in `*id` on LIVE.
 * Cancelling an id that has fired, or 0, does nothing. */
d_owner_t d_timer_add(os64_dom_t *dom, JSContext *ctx, JSValue callback, uint64_t delay, uint32_t *id);
void d_timer_cancel(os64_dom_t *dom, uint32_t id);
/* The numbers (os64_dom_task_number) of the first queued timer and the first
 * queued message, UINT64_MAX for none. */
uint64_t d_timer_number(const os64_dom_t *dom);
uint64_t d_message_number(const os64_dom_t *dom);
/* A page's function called once with `argument`, in a task of its own: a
 * timeout of no delay made by setTimeout's own steps, so what those do
 * for a handler the page set they do for this one (its settings captured,
 * its script recorded, the window its `this`, no call once the settings
 * it was captured under have retired). The page cannot clear it. The
 * owner's door's answer. */
d_owner_t d_timer_page(os64_dom_t *dom, JSContext *ctx, JSValueConst function, JSValueConst argument);
void d_window_free(os64_dom_t *dom);
/* What the window's document resolves a relative reference against before
 * its own `<base href>`: HTML's fallback base URL, `base_url` when the host
 * gave one (an inheriting document's), else its address, else NULL. The
 * address is still what location, the document's URL and an origin read. */
const char *d_fallback_base(const os64_dom_t *dom);
int d_event_kind(const char *type);
/* os64_dom_listens for a kind (dom.h), read by index: a listener or a
 * handler for it anywhere in the cluster, since its count stays with the
 * binding that owned its target when it was set and an adoption can carry
 * the target into another member's document, or a content attribute for
 * it in this binding's document, read from the tree where it sits; or the
 * same for its legacy twin when it has one. */
bool d_event_listens(os64_dom_t *dom, int kind);
/* Whether `dom`'s own window waits for a counted `kind`: a listener or a
 * handler slot holding a handler on the window object, or a content
 * attribute for it in this binding's document that may compile into one
 * (a body's, or any element's, which over-answers and never under-answers).
 * For an event fired at that window alone, where d_event_listens would
 * answer for every window of the cluster. */
bool d_window_listens(os64_dom_t *dom, int kind);
/* A handler slot noticed in a content attribute must keep its place among
 * the listeners a script added before the attribute was set. */
int d_handler_attribute_set(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *node,
                            const char *name);
/* HTML's "erase all event listeners and handlers" over `document` and its
 * shadow-including descendants, in two steps so that a refusal changes
 * nothing: d_handlers_erase_ready makes every record the erase needs (a
 * handler content attribute nobody has looked at yet gets its slot), 0 or
 * -1 with QuotaExceededError thrown; d_handlers_erase then removes every
 * listener, with immediate effect, and empties every handler, leaving a
 * content attribute deactivated until it is set again. Nothing else, the
 * window included, is touched. d_window_handlers_erase is the same second
 * step for the binding's window (its listeners and handler slots), for
 * the document open steps, which empty the document after it: no first
 * step is needed, since an attribute that reflects onto the window is its
 * body's, which the emptying removes. */
int d_handlers_erase_ready(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *document);
void d_handlers_erase(os64_dom_t *dom, const os64_html_node_t *document);
void d_window_handlers_erase(os64_dom_t *dom);
/* A keep's commit gave the window another document, whose body's and
 * frameset's attributes are not the old one's: each window handler slot
 * forgets the text it saw, and one that came from an attribute (not yet
 * compiled, failed, or compiled from it) is emptied, so the new document's
 * attribute, if it has one, is taken as a new set and compiled, or not,
 * under the new document's sandbox. A function assigned to a window handler
 * stays, as the kept window's own properties do. Allocates nothing. */
void d_window_handlers_forget(os64_dom_t *dom);
/* Script-mode dispatch from inside a script: listeners run as nested calls,
 * their exceptions are reported and the next one runs. Answers 1 when the
 * default was not prevented, 0 when it was, -1 with an exception pending
 * when the binding refused its own storage or the runtime failed under it. */
int d_dispatch(os64_dom_t *dom, JSContext *ctx, JSValueConst event, const os64_html_node_t *node);
/* DOM's "get the parent" for a node on an event's path (§ 2.9, § 4.8): a
 * node assigned to a slot goes to the slot; a shadow root to its host,
 * unless the event is not composed and the root is `first`, the root of
 * the node the event was dispatched at; anything else to its parent. A
 * node can be assigned only when its parent is a host, so a page with no
 * shadow trees pays one test a step. */
const os64_html_node_t *d_event_parent(const os64_dom_t *dom, const os64_html_node_t *node, bool composed,
                                       const os64_html_node_t *first);
/* The focused element (focus.c's d_focus_now) or, with none, the element
 * the host says has focus (options.focus: the frame element the focus is
 * inside), when it is one in the window's tree (a shadow tree's
 * included); else NULL (document.c). */
const os64_html_node_t *d_focused(os64_dom_t *dom);
/* Event's `composed` (SHADOW_DOM.md § 8), which d_shadow_install puts on
 * Event's prototype with the rest of the surface. */
int d_event_composed_install(os64_dom_t *dom, JSContext *ctx);
/* A PLAIN EVENT TARGET: an object that is neither a node nor window and
 * is an EventTarget all the same (performance, screen.orientation, a
 * MediaQueryList, an AbortSignal, an XMLHttpRequest and its upload, a
 * `new EventTarget()`), whose entry holds its listeners. A row registers
 * the object's class with d_event_target, which makes its prototype
 * inherit EventTarget.prototype, and so the three methods, when it does not
 * already. The row gives the prototype its on<type> properties with
 * d_event_handler (one of the binding's event types) or
 * d_event_handler_named (any type). Where the entry lives is the class's
 * choice, and everything else (the methods, the listener records, the
 * dispatch) is the same for all three:
 *   - the object's opaque, `resolve` NULL, a registry entry the object
 *     keeps for the page's life (performance, screen.orientation);
 *   - made on demand by a resolver, for a class whose objects come and go
 *     (a MediaQueryList): it makes the entry only when `make` (a listener
 *     added, a handler set, a dispatch), and answers a NULL entry otherwise
 *     when there is none, which a read, a removal or a null handler acts on
 *     as nothing; the class releases an entry once nothing listens on it
 *     (view.c's media_sweep);
 *   - IN THE OBJECT, `resolve` NULL, for a class a page makes one of per
 *     request (an AbortSignal, an XMLHttpRequest, a `new EventTarget()`),
 *     which would otherwise keep every one alive on the registry: the
 *     object's state BEGINS with
 *     its entry (so the opaque finds it), made with d_event_target_init;
 *     the entry is on no registry, its listeners' callbacks are the
 *     object's to trace (d_event_target_mark from its gc_mark) and free
 *     (d_event_target_finalize from its finalizer), and it goes with the
 *     garbage whatever listens on it.
 * A resolver answers 1 with the entry, 0 when `self` is not its kind, -1
 * with an exception pending. d_dispatch_plain is d_dispatch at one: the
 * path is the target alone; d_dispatch_plain_task is the same from inside
 * a host task, each listener a call and a checkpoint as the host's own
 * dispatch runs them, the outcome folded into `outcome`. */
int d_event_target(os64_dom_t *dom, JSContext *ctx, JSValueConst prototype, JSClassID class_id,
                   int (*resolve)(os64_dom_t *dom, JSContext *ctx, JSValueConst self, bool make,
                                  DValue **entry));
/* on<kind> on `prototype`, an accessor pair of its own. Its getter and
 * setter answer only for a receiver of the holder's interface when the
 * holder is window, Document's, Element's, an element interface's that
 * holds handlers (event.c's kHolderKinds) or ShadowRoot's; on any other
 * prototype, for any event target of the binding. */
int d_event_handler(os64_dom_t *dom, JSContext *ctx, JSValueConst prototype, int kind);
int d_dispatch_plain(os64_dom_t *dom, JSContext *ctx, JSValueConst event, DValue *target);
JSValue d_event_new(os64_dom_t *dom, JSContext *ctx, const char *type, bool bubbles,
                    bool cancelable, bool trusted);
/* Mark an event the binding made composed, for an event its standard
 * fires so (a checkbox's input). */
void d_event_set_composed(os64_dom_t *dom, JSValueConst event);
/* d_event_new with the event's prototype `prototype` when it is an object
 * (an Event interface's own, PopStateEvent's and the rest), else Event's,
 * stamped now. Every event libdom makes, the host's and a script's, is
 * made by d_event_new_at below, which gives it its timeStamp and its own
 * isTrusted. */
JSValue d_event_new_proto(os64_dom_t *dom, JSContext *ctx, JSValueConst prototype, const char *type,
                          bool bubbles, bool cancelable, bool trusted);
/* d_event_new_proto for the occurrence at `at_us` on the host's microsecond
 * clock (0: now). DOM § 2.5 stamps an event with the time of the occurrence
 * it signals, on the origin of the realm that makes it: a person's input,
 * a posted message and a load milestone each carry the instant the host or
 * the poster already read, and its timeStamp is d_performance_at of that. */
JSValue d_event_new_at(os64_dom_t *dom, JSContext *ctx, JSValueConst prototype, const char *type,
                       bool bubbles, bool cancelable, bool trusted, uint64_t at_us);
/* `new Event(type, {bubbles, cancelable})`'s steps, the event's prototype
 * `prototype` (d_event_new_proto): what an Event interface's constructor
 * does before it reads the members of its own. */
JSValue d_event_construct(os64_dom_t *dom, JSContext *ctx, int argc, JSValueConst *argv,
                          JSValueConst prototype);
/* CSS's two event interfaces, AnimationEvent (CSS Animations 1 § 4.1)
 * and TransitionEvent (CSS Transitions 1 § 6.1): three members each, kept
 * in the event's own record and read by getters on the interface's
 * prototype, as other browsers keep them. */
enum { D_CSS_EVENT_NONE, D_CSS_EVENT_ANIMATION, D_CSS_EVENT_TRANSITION };
/* Make `event` one of `interface`'s (D_CSS_EVENT_ANIMATION or
 * D_CSS_EVENT_TRANSITION) with its animationName or propertyName `name`,
 * its elapsedTime and its pseudoElement. 0, or -1 with an exception
 * pending. */
int d_css_event_set(os64_dom_t *dom, JSContext *ctx, JSValueConst event, int interface, const char *name,
                    size_t name_len, double elapsed, const char *pseudo, size_t pseudo_len);
/* `interface`'s three getters on `prototype`. 0, or -1 with an exception
 * pending. */
int d_css_event_members(os64_dom_t *dom, JSContext *ctx, JSValueConst prototype, int interface);
/* One event the host dispatches as one task, as os64_dom_dispatch does: at
 * `node`, at window (both NULL), or at `plain`, a plain event target's
 * entry. `make` builds the Event inside the task (its own prototype and
 * fields); the caller has already asked whether anything listens. */
os64_js_status_t d_host_dispatch(os64_dom_t *dom, const os64_html_node_t *node, DValue *plain,
                                 const char *type, JSValue (*make)(os64_dom_t *, JSContext *, void *),
                                 void *arg, bool *prevented, os64_js_outcome_t *outcome);
/* MediaQueryList's legacy addListener and removeListener: the `change`
 * listener `callback` added to or removed from `self`. */
JSValue d_listener_change(os64_dom_t *dom, JSContext *ctx, JSValueConst self, JSValueConst callback,
                          bool add);
/* A plain target's entry in the object, d_event_handler_named and
 * d_dispatch_plain_task: A PLAIN EVENT TARGET, above. */
void d_event_target_init(os64_dom_t *dom, DValue *entry, JSValueConst object);
void d_event_target_mark(JSRuntime *rt, const DValue *entry, JS_MarkFunc *mark);
void d_event_target_finalize(JSRuntime *rt, DValue *entry);
int d_event_handler_named(os64_dom_t *dom, JSContext *ctx, JSValueConst prototype, const char *type);
int d_dispatch_plain_task(os64_dom_t *dom, JSContext *ctx, JSValueConst event, DValue *target,
                          os64_js_outcome_t *outcome);
/* `event` dispatched at window from inside a host task the binding opened
 * itself (os64_js_task_begin): each listener a budgeted call and a
 * checkpoint, the outcome folded into `outcome`, as d_dispatch_plain_task
 * runs them. d_dispatch at window assumes a script's call is already
 * running, which a task the binding opened has not. */
int d_dispatch_window_task(os64_dom_t *dom, JSContext *ctx, JSValueConst event, os64_js_outcome_t *outcome);
/* The same at `node`, its path the node's ancestors as d_dispatch's. */
int d_dispatch_node_task(os64_dom_t *dom, JSContext *ctx, JSValueConst event, const os64_html_node_t *node,
                         os64_js_outcome_t *outcome);
/* 0f's P1b row (event.c): EventTarget, its constructor, and Window. */
int d_targets_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global);
/* A host task's bookkeeping (event.c): an entry's outcome folded into the
 * task's (the first failure kept, a sticky one over one that is not), and
 * the task ended with the binding's own report folded in. */
void d_outcome_fold(os64_js_outcome_t *into, const os64_js_outcome_t *from);
os64_js_status_t d_task_finish(os64_dom_t *dom, os64_js_outcome_t *outcome);
void d_report(os64_dom_t *dom, JSContext *ctx, JSValueConst error);
int d_script_mark(os64_dom_t *dom, const os64_html_node_t *node);
/* Whether a script `dom`'s parser handed over is still one to run there
 * now that its text has been judged, `text` (or NULL for its own) being
 * what would run: of a script type, connected, in `dom`'s document, and
 * with a `src` or a text. */
bool d_script_to_run(const os64_dom_t *dom, const os64_html_node_t *script, const char *text, size_t length);
/* The scripts a parse made under `root` marked started, those in its shadow
 * roots and, with `templates`, in its templates' contents too: a fragment's
 * parse takes both (innerHTML's scripts never run), and DOMParser's leaves
 * the contents, as Chrome does (tools/tt_captures, the runscripts page),
 * and a script its markup ended inside of, which its parser holds and a
 * clone of which runs. */
int d_script_mark_tree(os64_dom_t *dom, const os64_html_node_t *root, bool templates);
/* The node after `at` among everything a parse or a clone made under
 * `root`: tree order, a shadow root's or a template's contents before the
 * owner's children. */
const os64_html_node_t *d_made_walk_next(const os64_html_node_t *root, const os64_html_node_t *at);
int d_script_copy_marks(os64_dom_t *dom, const os64_html_node_t *from, const os64_html_node_t *to);
/* The node after `at` among everything a deep clone of `root` copies: tree
 * order, entering a clonable shadow root or a template's contents before
 * the owner's children; NULL past the last (window.c). */
const os64_html_node_t *d_clone_walk_next(const os64_html_node_t *root, const os64_html_node_t *at);
/* -1 with an exception pending when a script run inside the verb was
 * stopped for good (a sticky failure); the scripts after it are neither
 * marked nor run. 0 otherwise. */
int d_script_connected(os64_dom_t *dom, const os64_html_node_t *const *scripts, size_t count);
/* HTML prepares a script again while it waits: connected, not started, and
 * not its parser's (script_held: one being read, or that the parse is
 * stopped at, is prepared when the parser hands it over; one the input
 * ended inside of never).
 * What prepares it is a child put into it or a `src` given it, never a
 * removal or a change of a child's data, which is Chrome's rule
 * (SCRIPT_INSIDE.md § A connected script filled later). d_script_filled is
 * that, for a door that put the child in without d_tree_change, or set the
 * `src`: nothing for a node that is no such script, -1 as
 * d_script_connected. */
bool d_script_waiting(const os64_html_node_t *node);
int d_script_filled(os64_dom_t *dom, const os64_html_node_t *node);
size_t d_connect_collect(const os64_dom_t *dom, const os64_html_node_t *node, bool scripts, bool iframes,
                         const os64_html_node_t **out, size_t cap);
/* THE BIRTH LOAD (birth_load.inc; html.h § THE BIRTH LOAD has the debt). An
 * HTML iframe that is owed its load and connected in the active document
 * of a context of a cluster with frames (os64_dom_frames_wanted) hears it
 * at its insertion: a verb's, after the move (d_tree_change, through
 * d_connected_run; innerHTML's, which replaces the children without it,
 * through d_births_under); a written parse's, inside
 * write() and close() (d_births_nested); the document's own parser's, at
 * the host's next stop (os64_dom_births). The debt is taken first,
 * whatever happens next, and a door that stops early takes the rest it
 * holds; the load is dispatched only when the take answers that it is the
 * iframe's (its attributes at the turn still keep the born document) and
 * something could hear it (a `load` listener
 * or handler property in any member of the cluster, or the iframe's own
 * `onload` attribute) and fewer than D_BIRTH_DEPTH_MAX birth loads are
 * being dispatched in the cluster, which is Chrome 159's depth (the kit's
 * chrome_f35_bound.txt): a 44th inserted by the 43rd's listener is
 * connected and hears nothing, and nothing is thrown. No window is made
 * for the dispatch; a listener's touch of contentWindow makes it. */
bool d_birth_iframe(const os64_html_node_t *node);
/* What a verb collected, after the move, in tree order: each script through
 * d_script_connected, each iframe through its birth load. -1 with an
 * exception pending when the runtime's turn was stopped for good, every
 * iframe after the stop's debt taken unheard. */
int d_connected_run(os64_dom_t *dom, const os64_html_node_t *const *nodes, size_t count);
/* The birth loads owed the iframes under `root` (its descendants) in
 * `dom`'s document, or in the whole of `window`'s, inside the script now
 * running, with frames on. -1 as d_connected_run. The whole document is
 * walked only when its placement stamp has moved since the window's last
 * such walk (os64_dom_t.births_placed), so a write that placed no iframe
 * pays one compare. */
int d_births_under(os64_dom_t *dom, const os64_html_node_t *root);
int d_births_nested(os64_dom_t *window);
/* Whether `window`'s frame element is hearing its birth load: an open()
 * of the window's document inside that load mutes the reopened document's
 * loads, as one inside the written end's element load does. */
bool d_birth_hearing(const os64_dom_t *window);
/* TWO KINDS OF CONNECTED. d_connected is DOM's: the node's tree hangs from
 * a document, any document, a document of its own (implementation.c)
 * included; isConnected and a `form` attribute's lookup ask it.
 * d_in_window_tree is narrower: the tree hangs from the window's document,
 * which is what a script must be in to run. */
bool d_connected(const os64_html_node_t *node);
bool d_in_window_tree(const os64_dom_t *dom, const os64_html_node_t *node);
const os64_html_node_t *d_form_owner(const os64_html_node_t *node);
/* An element's action (window.c), by A_*: a click, focus and blur, and a
 * form's submit, requestSubmit with no submitter, and reset. */
enum { A_CLICK, A_FOCUS, A_BLUR, A_SUBMIT, A_REQUEST_SUBMIT, A_RESET };
JSValue d_element_action(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *node, int action);
/* focus(options) as a script calls it, its FocusOptions read (window.c),
 * whichever prototype the method is installed on. */
JSValue d_element_focus(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *node, int argc,
                        JSValueConst *argv);
/* The binding's own queue (window.c): an ask to navigate kept for
 * os64_dom_take_navigation, or NONE to let go of the one waiting. */
void d_navigate(os64_dom_t *dom, os64_dom_navigation_kind_t kind, const char *url, int32_t delta);
/* A link followed (`submitter` NULL), or a form sent, by `node`'s document
 * `dom`: read, and handed to the host or kept (os64_dom_follow_t). */
void d_follow(os64_dom_t *dom, os64_dom_navigation_kind_t kind, const os64_html_node_t *node,
              const os64_html_node_t *submitter, bool native);
int d_collection_install(os64_dom_t *dom, JSContext *ctx, JSValueConst prototype);
void d_query_free(os64_dom_t *dom, DQuery *query);
int d_static_list_install(os64_dom_t *dom, JSContext *ctx);
int d_mixin_install(os64_dom_t *dom, JSContext *ctx);
/* A URL-valued reflection `name` on `prototype`, as script.src is: read
 * resolved against the document's base, set as written (mixin.c). The
 * attribute is `src` on a script or an iframe, else `href`. */
int d_url_reflection(os64_dom_t *dom, JSContext *ctx, JSValueConst prototype, const char *name);
extern JSClassExoticMethods d_token_exotic, d_map_exotic;
/* A live list's index keys: 1 and *index for a canonical array index, 0
 * for any other key, -1 on an exception. */
int d_index_key(JSContext *ctx, JSAtom atom, uint32_t *index);
int d_index_names(JSContext *ctx, size_t count, JSPropertyEnum **table, uint32_t *length);
/* WebIDL's iteration from Array.prototype (and a NodeList's forEach,
 * entries, keys and values with `node_list`). */
int d_iterable(JSContext *ctx, JSValueConst prototype, bool node_list);
int d_tree_change(os64_dom_t *dom, JSContext *ctx, int op, const os64_html_node_t *parent,
            const os64_html_node_t *child, const os64_html_node_t *other);
/* DOM § 4.4's "clone a node": `node`, and with `deep` its descendants,
 * copied into a new wrapper whose node document is `document`, its
 * elements with a definition upgraded when that is the window's. */
JSValue d_node_clone(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *node, bool deep,
                     const os64_html_node_t *document);
JSValue d_select(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *root,
                 JSValueConst text, bool all);
JSValue d_selector_test(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *element,
                        JSValueConst text, bool closest);
JSValue d_attribute_collection(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *root,
                               JSValueConst text, bool by_name);
/* Whether a whitespace-separated list holds the token (ASCII case folded
 * when `fold`). */
bool d_has_token(const char *list, const char *token, size_t length, bool fold);
extern JSClassExoticMethods d_collection_exotic;
/* A live collection over `root`. `keeper`: the node record that will keep
 * it (DQuery's KEPT); NULL, it is the script's alone. */
JSValue d_collection(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *root,
                     bool descendants, bool elements, const char *name, const DValue *keeper);
/* The collection class's finalizer and mark (core.c defines the class). */
void d_query_finalize(JSRuntime *rt, JSValue value);
void d_query_mark(JSRuntime *rt, JSValueConst value, JS_MarkFunc *mark);
/* Frees the script's collections whose objects are gone. Not inside an
 * engine collection: freeing one releases its nodes. */
void d_queries_sweep(os64_dom_t *dom);
JSValue d_children(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *root,
                   bool elements);
bool d_string(os64_dom_t *dom, JSContext *ctx, JSValueConst value, DString *out);
void d_string_free(os64_dom_t *dom, DString *string);
void d_fold(char *text);
bool d_element_name_valid(const char *text);
bool d_attribute_name_valid(const char *text);
int64_t d_insert(os64_dom_t *dom, os64_html_node_t *parent, os64_html_node_t *node,
                  os64_html_node_t *before);
int64_t d_remove(os64_dom_t *dom, os64_html_node_t *node);
/* The node after `node` in tree order among `root`'s descendants, NULL
 * past the last (node.c). */
const os64_html_node_t *d_walk_next(const os64_html_node_t *root, const os64_html_node_t *node);
int64_t d_replace(os64_dom_t *dom, os64_html_node_t *parent, os64_html_node_t *node,
                   os64_html_node_t *old);
int64_t d_replace_content(os64_dom_t *dom, os64_html_node_t *parent,
                           os64_html_node_t *replacement);
JSValue d_content_get(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *node,
                      int property);
JSValue d_content_set(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *node,
                      int property, JSValueConst value);
/* innerText, a script's own innerText and outerText, read or set
 * (content.c). */
typedef enum { D_RENDERED_INNER, D_RENDERED_OUTER, D_RENDERED_SCRIPT } DRenderedMember;
JSValue d_rendered_text_member(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *node, DRenderedMember member,
                               bool set, JSValueConst value);

enum {
    D_PARENT, D_FIRST, D_LAST, D_PREV, D_NEXT, D_OWNER, D_CHILD_NODES, D_CHILDREN,
    D_FIRST_ELEMENT, D_LAST_ELEMENT, D_PREV_ELEMENT, D_NEXT_ELEMENT,
    D_CHILD_ELEMENT_COUNT, D_PARENT_ELEMENT, D_TYPE, D_NAME, D_TAG, D_DOCUMENT_ELEMENT, D_HEAD, D_BODY,
    D_TEXT_CONTENT, D_NODE_VALUE, D_DATA, D_INNER_HTML, D_OUTER_HTML,
    D_ID, D_CLASS, D_VALUE, D_CHECKED, D_SELECTED_INDEX, D_CONTROL_TYPE,
    /* d_content_set's alone: D_TEXT_CONTENT by a script's own member, whose
     * text the script then counts as given (TRUSTED_TYPES.md § 5.10). */
    D_SCRIPT_CONTENT
};
enum {
    D_APPEND, D_INSERT, D_REMOVE, D_REPLACE, D_CLONE, D_GET_ID, D_GET_TAG,
    D_QUERY_ONE, D_QUERY_ALL,
    D_CREATE_ELEMENT, D_CREATE_TEXT, D_CREATE_COMMENT, D_CREATE_FRAGMENT,
    D_GET_ATTR, D_SET_ATTR, D_REMOVE_ATTR, D_HAS_ATTR, D_HAS_CHILDREN,
    /* The mixins (mixin.c): ParentNode, ChildNode, and the rest of Element. */
    D_APPEND_NODES, D_PREPEND, D_REPLACE_CHILDREN, D_BEFORE, D_AFTER, D_REPLACE_WITH, D_REMOVE_SELF,
    D_CONTAINS, D_MATCHES, D_CLOSEST, D_BY_CLASS, D_BY_NAME,
    D_ADJACENT_HTML, D_ADJACENT_ELEMENT, D_ADJACENT_TEXT,
    D_ATTRIBUTE_NAMES, D_TOGGLE_ATTR, D_HAS_ATTRS,
    /* The node row's (mixin.c d_nodes_install, behind the modern switch). */
    D_ROOT_NODE, D_NORMALIZE
};
/* LINKS is a document's `a` and `area` elements that have an href, and
 * SCRIPTS its HTML `script` elements (HTML § 3.1.4, document.links and
 * document.scripts). OPTIONS and SELECTED_OPTIONS are a
 * select's list of options (libpage's
 * walk, os64_page_option_next) and the ones of it that are selected; the
 * second also changes with control state, not only with the tree. LABELS
 * are the labels whose labeled control is the query's owner, walked from
 * the root of the owner's tree, that root included (d_labels). FIELDSET is
 * a fieldset's listed elements (d_listed) among its descendants. SHEETS is
 * a document's style sheets, by libpage's rule (os64_page_names_sheet),
 * whose entries are each node's CSSStyleSheet (d_sheet), not the node.
 * DOCUMENT_ALL is every element of a document, in tree order, and
 * ALL_NAMED those of them that supply `named` to it (all.c,
 * d_all_named_match): document.all and the collection a lookup of a name
 * two or more elements supply answers.
 * The table kinds (0f's P6b, d_table_query): TBODIES a table's tbody
 * children; TABLE_ROWS a table's rows, its tr children and its sections'
 * (thead, tbody, tfoot children of it), the thead's first and the tfoot's
 * last, each group in tree order (HTML § 4.9.1); SECTION_ROWS a section's
 * tr children; CELLS a row's td and th children; AREAS a map's area
 * descendants. TAG_NS is getElementsByTagNameNS's: elements whose local
 * name is the query's `name` and whose namespace is its `named`; either
 * may be "*" for any, and a NULL `named` is no namespace (d_collection_ns). */
enum { D_QUERY_GENERIC, D_QUERY_IMAGES, D_QUERY_FORMS, D_QUERY_LINKS, D_QUERY_SCRIPTS, D_QUERY_CONTROLS,
       D_QUERY_DOCUMENT_NAMES,
       D_QUERY_CLASSES, D_QUERY_NAME, D_QUERY_OPTIONS, D_QUERY_SELECTED_OPTIONS, D_QUERY_LABELS,
       D_QUERY_FIELDSET, D_QUERY_SHEETS, D_QUERY_WINDOW_NAMES, D_QUERY_TAG_NS, D_QUERY_DOCUMENT_ALL,
       D_QUERY_ALL_NAMED, D_QUERY_TBODIES, D_QUERY_TABLE_ROWS, D_QUERY_SECTION_ROWS,
       D_QUERY_CELLS, D_QUERY_AREAS };
/* The live HTMLCollection of a table kind (above) that `owner` has,
 * made once ([SameObject]) and kept on its entry; NULL with an exception
 * pending. Its object is the query's entry's value. */
DQuery *d_table_query(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *owner, unsigned kind);
/* A query's nodes as they are now, refreshed: borrowed until the query's
 * next refresh. False with an exception pending. */
bool d_query_items(DQuery *query, JSContext *ctx, const os64_html_node_t *const **nodes, size_t *count);
bool d_named_match(const os64_html_node_t *node, const char *name);
/* THE WINDOW'S NAME INDEX (window_index.inc). Whether `node` supplies
 * `name` to the Window's named properties: the one predicate the index and
 * every walk ask. The index is a binding's (os64_dom.window_index), made at
 * the first named lookup after installation; its table goes when the
 * listener stops (d_mutation_stop), its storage at the free. A test build
 * with OS64_DOM_NAME_INDEX_CHECK checks every answer it gives, and the whole
 * table once the document has changed, against a walk. */
typedef struct {
    JSAtom atom;                    /* JS_ATOM_NULL: a slot never used */
    bool known;                     /* count, frames and first are the tree's; false: walk for the name */
    uint8_t count;                  /* connected elements supplying the name: 0, 1, or 2 for more */
    uint8_t frames;                 /* the document tree's iframes whose name attribute it is: 0, 1, 2+
                                     * (always 0 in a table that does not count the frame kind) */
    const os64_html_node_t *first;  /* the first of them in tree order, NULL with none */
#ifdef OS64_DOM_NAME_INDEX_CHECK
    uint32_t tally, tally_frames;   /* the whole-table check's own counts and first */
    const os64_html_node_t *tally_first;
#endif
} DWindowNameSlot;
struct DWindowIndex {
    DMutationConsumer consumer;     /* registered at the first build, kept */
    DWindowNameSlot *slots;         /* NULL: no table */
    uint32_t capacity, held;        /* held: slots holding an atom */
    uint32_t unknown;               /* slots holding an atom whose count is not known */
    uint32_t shift;                 /* 32 - log2(capacity) */
    bool listening;
    bool frames;                    /* the table counts the frame kind: built while the cluster had a hook */
    uint32_t builds, drops, walks;  /* tables built; tables dropped for want of an atom or memory,
                                     * or mostly unknown; unknown slots a lookup walked for */
#ifdef OS64_DOM_NAME_INDEX_CHECK
    uint64_t checked_version;       /* the document version the whole table was last checked at */
#endif
};
bool d_window_named_match(const os64_html_node_t *node, const char *name);
void d_window_index_drain(os64_dom_t *dom);
void d_window_index_free(os64_dom_t *dom);
bool d_classic_match(const os64_html_node_t *root, const os64_html_node_t *node, unsigned kind);
/* One of HTML § 4.10.2's listed elements, which a fieldset's `elements`
 * lists, and a form's all but an image button: button, fieldset, input,
 * object, output, select, textarea. */
bool d_listed(const os64_html_node_t *node);
/* A form's controls as its `elements` lists them, where it looks for them
 * (classic.c): the `index`th, NULL past the last; *count, when not NULL,
 * how many there are. */
const os64_html_node_t *d_form_control(const os64_html_node_t *form, uint32_t index, uint32_t *count);
/* `keeper` as d_collection's. */
JSValue d_special_collection(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *root, unsigned kind,
                             const char *named, const DValue *keeper);
/* getElementsByTagNameNS (DOM § 4.2.6): a new live collection of `root`'s
 * descendant elements named `local` in namespace `ns` (NULL for none, "*"
 * for any; `local` "*" for any). */
JSValue d_collection_ns(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *root, const char *ns,
                        const char *local);
/* DOM § 4.4's namespace lookups from `start`, the element the node's
 * steps begin at (an element itself, a document's document element, an
 * Attr's element, another node's parent element; NULL for none):
 * lookupPrefix, lookupNamespaceURI and isDefaultNamespace by `magic`, a
 * D_NS_* below, argv[0] their argument. node.c's. */
JSValue d_namespace_lookup(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *start, int magic, int argc,
                           JSValueConst *argv);
/* The element a node's namespace lookups begin at (d_namespace_lookup). */
const os64_html_node_t *d_namespace_start(const os64_html_node_t *node);
enum { D_NS_LOOKUP_PREFIX, D_NS_LOOKUP_URI, D_NS_IS_DEFAULT };
JSValue d_classic_collection(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *node, unsigned kind);
int d_classic_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global);
/* document.all (all.c, HTML § 2.6.2.1): the HTMLAllCollection class, its
 * prototype and Document.prototype's `all`, in both profiles. */
int d_all_install(os64_dom_t *dom, JSContext *ctx);
/* The class of document.all's objects, registered by d_all_install. */
JSClassID d_all_class(void);
/* Whether `node` supplies `name` to a document's `all`: an element whose
 * id is `name`, or an "all"-named HTML element whose name attribute is. */
bool d_all_named_match(const os64_html_node_t *node, const char *name);
/* Whether an element of document.all supplies `name` (a supported property
 * name), found by a scan that stops at the first. The caller has refreshed
 * the query. */
bool d_all_supplied(const DQuery *query, const char *name);
/* What document.all answers for a name (its named getter's value): null
 * for none or the empty name, the element when one supplies it, else a new
 * live HTMLCollection of all of them, made in the document's realm. The
 * caller has refreshed the query. */
JSValue d_all_named(DQuery *query, JSContext *ctx, const char *name);
/* document.all's own keys: its indices, then its visible names in tree
 * order, unenumerable, leaving out a name the object holds as an ordinary
 * own property, which the engine lists itself. The caller has refreshed
 * the query. */
int d_all_names(DQuery *query, JSContext *ctx, JSValueConst object, JSPropertyEnum **table, uint32_t *length);
/* d_collection whose object is of class `id` (d_collection's is
 * HTMLCollection's). */
JSValue d_collection_of_class(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *root, bool descendants,
                              bool elements, const char *name, const DValue *keeper, JSClassID id);
/* NEVER SWALLOW A RUNTIME'S FAILURE. Whether the exception pending may be
 * taken (JS_GetException) and replaced, discarded or handed to a page: false
 * once the runtime has failed or its budget says stop (an interrupt at its
 * deadline, a cancel, a memory limit). The engine made that exception
 * uncatchable, and taking it makes it an ordinary value a page can catch,
 * so a page that loops on a binding call that converts it would never be
 * stopped; leave it pending and fail the call instead. Asked BEFORE taking
 * the exception, whenever what threw could have entered the engine's
 * interpreter (any JS_Call, a conversion that may run a page's code). */
bool d_exception_catchable(JSContext *ctx);
/* A STEP THAT LEAVES AN EXCEPTION PENDING HAS FAILED, whatever it answered.
 * The engine's function constructors define `length` and `name` without
 * saying when that ran out of memory: they return the function and leave
 * the exception pending. A sequence of such steps takes `entry`,
 * JS_HasException before its first step, and asks after each step whether
 * it failed: its answer was a failure, or nothing was pending at entry and
 * something is now. An exception pending at entry is the caller's, so a
 * step is then judged by its answer alone, and a step that failed silently
 * cannot be told from a step that worked. The engine judges a host
 * autoinit's init the same way (libjs patch 0070), so a family's make and
 * the engine give one answer to one touch. */
static inline bool d_step_failed(JSContext *ctx, bool entry, int result)
{
    return result < 0 || (!entry && JS_HasException(ctx));
}
static inline bool d_value_failed(JSContext *ctx, bool entry, JSValueConst value)
{
    return d_step_failed(ctx, entry, JS_IsException(value) ? -1 : 0);
}
/* The binding of the context a function made without data runs in (its
 * anchor is the anchor class's prototype there); NULL, with the error
 * d_context throws, when it is closed or unavailable. */
os64_dom_t *d_binding(JSContext *ctx);
/* The same, whatever has become of its window, and nothing thrown: the
 * binding whose realm `ctx` is, or NULL. */
os64_dom_t *d_binding_any(JSContext *ctx);
/* d_binding with nothing thrown: NULL alone answers a closed or unavailable
 * one, for a caller that falls back to a binding of its own. */
os64_dom_t *d_realm_binding(JSContext *ctx);
/* The Modern Web arc's surface (modern.c): the table's rows for the
 * binding's kind installed when options.modern is set, and each name a row
 * declares for window (d_modern_name) or for a worker's global
 * (d_modern_worker_name), by index across the table, NULL past the last,
 * for the harness that holds the rows to it. */
int d_modern_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global);
const char *d_modern_name(size_t index);
const char *d_modern_worker_name(size_t index);
/* The table's rows' installers, each in the file its slice owns. */
int d_interfaces_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global);
int d_view_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global);
int d_media_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global);
int d_computed_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global);
int d_history_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global);
/* Location, History and Navigator as interfaces, over the objects the
 * classic install made (window.c, 0f's P7). */
int d_window_objects_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global);
/* The UserActivation row (window.c): the interface in every realm, and in
 * a window navigator.userActivation on Navigator.prototype, which the row
 * above makes. */
int d_user_activation_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global);
/* The view's records freed, after the engine (os64_dom_free). */
void d_view_free(os64_dom_t *dom);
void d_snapshot_forget(os64_dom_t *dom);
int d_storage_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global);
int d_performance_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global);
/* PerformanceObserver (performance.c): the row, after performance's; the
 * navigation entry queued once the window's load event has been dispatched
 * (a host task of its own, `outcome` its outcome); and the teardown halves
 * of the registered list. */
int d_performance_observers_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global);
void d_performance_loaded(os64_dom_t *dom, os64_js_outcome_t *outcome);
DValue *d_performance_entry_fresh(os64_dom_t *dom, JSContext *ctx, const char *url);
DValue *d_performance_entry_swap(os64_dom_t *dom, DValue *fresh);
/* The window's Performance objects, in this order: performance (a plain
 * event target), the buffer of its marks and measures, timing and
 * navigation, each held by the registry with its opaque its entry (an
 * event target's listener record is that entry). d_performance_fresh
 * makes a set into `made`, -1 with an exception pending and what it made
 * held there; d_performance_reorigin (allocation-free) makes a set the
 * window's, its marks and measures none, on the time origin given, and
 * answers the set it had in `made`, which stays held: a script may keep
 * any of them, and an event target's entry must outlive its object. */
#define D_PERFORMANCE_OBJECTS 4
int d_performance_fresh(os64_dom_t *dom, JSContext *ctx, DValue *made[D_PERFORMANCE_OBJECTS]);
void d_performance_reorigin(os64_dom_t *dom, DValue *made[D_PERFORMANCE_OBJECTS], uint64_t origin_us,
                            int64_t origin_epoch_us);
void d_performance_drain(os64_dom_t *dom);
void d_performance_free(os64_dom_t *dom);
int d_url_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global);
int d_encoding_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global);
int d_screen_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global);
/* The screen's width and height as `screen` reports them, in CSS pixels at
 * the page's zoom, and devicePixelRatio: what the device-* media features
 * and `resolution` answer (view.c). */
bool d_screen_media(os64_dom_t *dom, double *width, double *height, double *ratio);
int d_base64_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global);
/* `length` bytes as base64 (RFC 4648's alphabet, `=` padded) into `out`,
 * which holds 4 for each 3 bytes begun; answers how many it wrote, no NUL. */
size_t d_base64_write(const uint8_t *in, size_t length, char *out);
int d_implementation_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global);
/* P1-W, window's low-hanging fruit (WINDOW_DOCUMENT.md § P1-W): the
 * window's members as a browsing context (browsing.c), its BarProps and
 * `external` (the same file), and `crypto` (crypto.c). */
int d_browsing_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global);
/* top, parent and length, every page's (browsing.c), asked of the window's
 * browsing context as P1-W's members are; and whether a binding, a
 * window's or a worker's, is a secure context, the answer isSecureContext
 * and every [SecureContext] member read. */
int d_browsing_classic(os64_dom_t *dom, JSContext *ctx, JSValueConst global);
bool d_secure_context(const os64_dom_t *context);
int d_bars_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global);
int d_external_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global);
int d_crypto_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global);
/* The binding's agent changed (classic.c, CHROME_LIKE.md § 4): the
 * provider is read once and its text copied (dom->agent), and everything
 * that follows the agent is brought to it here. */
void d_agent_changed(os64_dom_t *dom);
/* The Chrome agent's own members (chrome.c): put in place, taken away, or
 * taken away and put back for another major, to match dom->agent. */
void d_chrome_agent(os64_dom_t *dom);
/* What the Modern Web's window objects row installs for the Chrome agent
 * whatever the agent (chrome.c): HTML's Plugin and MimeType interfaces,
 * and the intrinsics Chrome's toString uses, taken before any page runs. */
int d_chrome_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global);
/* d_chrome_install's for a dedicated worker's global (chrome.c): the
 * intrinsics alone. */
int d_chrome_worker_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global);
/* A member's receiver refused (chrome.c): Blink's "Illegal invocation"
 * while the realm's error dialect is V8's, `own` otherwise. Throws and
 * returns JS_EXCEPTION. */
JSValue d_throw_receiver(JSContext *ctx, const char *own);
/* A construction of an interface that has no constructor (chrome.c):
 * Blink's "Failed to construct 'name': Illegal constructor" while the
 * realm's error dialect is V8's, "Illegal constructor" otherwise. Throws
 * and returns JS_EXCEPTION. */
JSValue d_throw_illegal_constructor(JSContext *ctx, const char *name);
/* What navigator.plugins (`plugins`) or navigator.mimeTypes holds while
 * the PDF viewer is shown: its length, its entry at `index` and the one
 * named `name` (a new reference, or null). */
uint32_t d_pdf_list_length(const os64_dom_t *dom, bool plugins);
JSValue d_pdf_list_item(os64_dom_t *dom, JSContext *ctx, bool plugins, uint32_t index);
JSValue d_pdf_list_named(os64_dom_t *dom, JSContext *ctx, bool plugins, const char *name);
void d_audio_contexts_reap(os64_dom_t *dom);
void d_audio_sweep(os64_dom_t *dom);
bool d_audio_jobs_poll(const os64_dom_t *);
bool d_audio_jobs_fire(os64_dom_t *, os64_js_outcome_t *);
bool d_is_array_buffer(JSValueConst value);
void d_audio_contexts_close(os64_dom_t *dom);
int d_audio_context_install(os64_dom_t *, JSContext *, JSValueConst global);
int d_audio_buffer_install(os64_dom_t *, JSContext *, JSValueConst);
int d_image_data_install(os64_dom_t *, JSContext *, JSValueConst);
int d_image_data_settings(JSContext *, JSValueConst);
/* Clone reads internal fields, not page-replaceable getters. The returned
 * array is borrowed; the constructor below takes its own reference. */
bool d_image_data_parts(JSValueConst, JSValue *array, uint32_t *width, uint32_t *height);
JSValue d_image_data_from_array(JSContext *, JSValueConst, uint32_t width, uint32_t height);
JSValue d_image_data_new(JSContext *, uint32_t width, uint32_t height);
/* Borrowed bytes expire on the next call into page code. */
int d_image_data_view(os64_dom_t *, JSContext *, JSValueConst, canvas_rgba8_t *);
/* A loan of an img's picture, with its pixels when `pixels`, from `dom`,
 * which shows the img: the picture as it is, or, with a width and a height,
 * an SVG drawn at that size (os64_dom_image_provider_t.acquire_sized), which
 * lends the pixels too. A video's is the one it shows, its pixels with it
 * (d_media_still). d_image_return takes every answer back, and one already
 * taken back. */
typedef struct {
    os64_dom_t *owner;
    os64_dom_image_provider_t provider;
} DImageLoan;
os64_dom_image_status_t d_image_borrow(os64_dom_t *dom, const os64_html_node_t *node, bool pixels, uint32_t width,
                                       uint32_t height, os64_dom_image_view_t *view, DImageLoan *loan);
void d_image_return(DImageLoan *loan, os64_dom_image_view_t *view);
/* IMAGE BITMAPS (image_bitmap.c). Whether `value` is an ImageBitmap, with
 * its pixels lent until script next runs (none once closed) and whether
 * they may be read back. */
bool d_image_bitmap_view(JSValueConst value, draw2d_surface_t *surface, bool *origin_clean);
/* A bitmap as a clone's record holds one (clone.c): what it is made of, the
 * pixels lent and not referenced (none once closed); a new one, origin
 * clean, that takes a reference of its own; and one closed, as close()
 * does. False from the first and the last for a value that is no
 * ImageBitmap; JS_EXCEPTION from the second with the exception pending. */
typedef struct {
    struct DKept *pixels;       /* 4 bytes a pixel, premultiplied ARGB, no row padding */
    uint32_t width, height;
} DPicture;
bool d_image_bitmap_parts(JSValueConst value, DPicture *picture, bool *origin_clean);
JSValue d_image_bitmap_of(os64_dom_t *dom, JSContext *ctx, const DPicture *picture);
bool d_image_bitmap_close(JSValueConst value);
/* A Blob's bitmap ready to settle; settled, as a task; and every one still
 * owed dropped, its promise never settled. */
bool d_bitmap_jobs_poll(const os64_dom_t *);
bool d_bitmap_jobs_fire(os64_dom_t *, os64_js_outcome_t *);
void d_bitmap_jobs_close(os64_dom_t *);
/* The Modern Web's row: the class and createImageBitmap. */
int d_image_bitmap_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global);
/* The frames row (frames.c; IFRAME.md § The cluster and the window proxy):
 * the HTMLIFrameElement interface over D_PROTO_IFRAME, and its members. */
int d_frames_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global);
/* The embedded content row (frames.c): HTMLObjectElement and
 * HTMLEmbedElement over D_PROTO_OBJECT and D_PROTO_EMBED, and their
 * members. */
int d_embedded_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global);
/* The frameset row (frames.c): HTMLFrameElement and HTMLFrameSetElement
 * over D_PROTO_FRAME and D_PROTO_FRAMESET, and their members. */
int d_frameset_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global);
/* The media row (media.c): HTMLMediaElement, HTMLAudioElement, MediaError,
 * TimeRanges, Audio, and the media events' handlers, then, with the
 * media_source switch, Media Source Extensions (d_mse_install), then
 * HTMLVideoElement (d_video_install). Its departure step closes the host's
 * sessions (detaching any MediaSource) and forgets queued tasks; drain lets
 * go of the engine values the records and MSE's registry hold; free frees
 * the records. */
int d_media_elements_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global);
/* HTMLVideoElement (video.c), over the HTMLMediaElement on window, and
 * with the media_source switch its getVideoPlaybackQuality and
 * VideoPlaybackQuality. */
int d_video_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global);
void d_media_elements_cancel(os64_dom_t *dom);
void d_media_elements_leave(os64_dom_t *dom, const os64_html_node_t *document);
void d_media_elements_drain(os64_dom_t *dom);
/* The Fullscreen API (fullscreen.c; dom/fullscreen.h is the host's side):
 * its row, its turn in the view step (one queued event or promise a call;
 * true when it ran one), its share of the drain (the values, and the
 * element's state bit), and the record's free with the binding's. */
int d_fullscreen_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global);
bool d_fullscreen_step(os64_dom_t *dom, os64_js_outcome_t *outcome);
void d_fullscreen_drain(os64_dom_t *dom);
/* Whether that turn has work, a task queued or a removal to look at, which
 * owes the binding a view step (os64_dom_view_owed). */
bool d_fullscreen_owed(const os64_dom_t *dom);
/* Whether an element is fullscreen, is asked to be, or a fullscreen task
 * is queued. */
bool d_fullscreen_held(const os64_dom_t *dom);
void d_fullscreen_free(os64_dom_t *dom);
/* THE FOCUS (focus.c; dom.h's os64_dom_focused and os64_dom_focus_at are the
 * host's side). d_focusable: HTML's focusable area test for an element;
 * `person` says the host's hit or a key named this very element, which is
 * therefore rendered and visible, so that is not asked of it (focus.c's
 * d_focusable says what reaches it). d_focus_now: the focused element, or
 * NULL, letting go of one that left the window's tree. d_focus_element
 * and d_blur_element: a script's focus() and blur(), the steps run in the
 * call; -1 with an exception pending when the binding refused its own
 * storage. focus()'s `visible` is a D_FOCUS_* (below). d_focus_drain lets
 * the element and the autofocus candidates go with the binding.
 * d_focus_gather takes the candidates a document held before its binding
 * was made. d_focus_changed is the binding's mutation consumer: it takes
 * an insertion's autofocus candidates and notes a removal (FOCUS.md § 5);
 * d_focus_fixup is what
 * it owes, run at the outermost reactions pop for every member of the
 * cluster (custom.c d_reactions_pop) and at the focus step: a focused
 * element a change took out is let go, the bits cleared and its blur
 * sent, inside the task the caller has open. */
enum {
    D_FOCUS_SCRIPT = -1, /* FOCUS_VISIBLE by the script rule: unless a press made the last focus */
    D_FOCUS_HIDDEN = 0,  /* focusVisible: false */
    D_FOCUS_SHOWN = 1,   /* focusVisible: true */
    D_FOCUS_LABEL = 2    /* a label's activation: shown on a control that takes typing, else the script rule */
};
bool d_focusable(os64_dom_t *dom, const os64_html_node_t *node, bool person);
const os64_html_node_t *d_focus_now(os64_dom_t *dom);
int d_focus_element(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *node, int visible);
int d_blur_element(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *node);
void d_focus_drain(os64_dom_t *dom);
void d_focus_gather(os64_dom_t *dom);
void d_focus_changed(os64_dom_t *dom, const os64_html_change_t *change);
void d_focus_fixup(os64_dom_t *dom, JSContext *ctx);
/* A form control that is disabled (HTML § 4.10.18.5): its own attribute,
 * or a disabled fieldset's outside that fieldset's first legend (window.c). */
bool d_control_disabled(const os64_html_node_t *node);
void d_media_elements_free(os64_dom_t *dom);
/* For the media session (media_session.c): the page's AUDIBLE elements
 * (not muted, a volume, no error) as the window's state reads them (one not
 * paused; a paused one that has played; one that has played at all), and
 * the browser's own answer to a press of play (`play`) or pause, inside an
 * open task, which acts on audible elements alone. */
void d_media_session_facts(os64_dom_t *dom, bool *playing, bool *paused_after_play, bool *played);
/* A video element's picture size as shown (videoWidth, videoHeight): 0
 * before HAVE_METADATA, with no picture, or with no record yet. */
void d_media_video_size(os64_dom_t *dom, const os64_html_node_t *node, uint32_t *width, uint32_t *height);
/* The picture a video shows now, in `view` until the next call that may run
 * script, with nothing to give back; d_image_borrow's answers. */
os64_dom_image_status_t d_media_still(os64_dom_t *dom, const os64_html_node_t *node, os64_dom_image_view_t *view);
/* A video element's playback quality counters (getVideoPlaybackQuality):
 * pictures shown and dropped since its load, 0 with no session. */
void d_media_quality(os64_dom_t *dom, const os64_html_node_t *node, uint64_t *shown, uint64_t *dropped);
/* MEDIA SOURCE EXTENSIONS (mse.c) and the media element's side of them
 * (media.c). Every MSE event and every append's or removal's work is a
 * task on the media elements' one queue (DMediaTask), so they run in the
 * order queued among the element's own: the task holds `object` (a
 * MediaSource, SourceBuffer or SourceBufferList) until it has run or been
 * cancelled, whatever script dropped. A work task's `left` hears it leave
 * the queue, run, cancelled or dropped. */
typedef struct DMediaTask DMediaTask;
DMediaTask *d_media_queue_plain(os64_dom_t *dom, JSValueConst object, DValue *target, const char *type);
DMediaTask *d_media_queue_work(os64_dom_t *dom, JSValueConst object, void (*run)(os64_dom_t *dom, void *work),
                               void (*left)(void *work, DMediaTask *task), void *work);
void d_media_task_cancel(DMediaTask *task);
/* The element `media` (a DMediaElement, opaque to mse.c) of an attached
 * MediaSource: its duration set and durationchange queued (and a position
 * past it sought back); the end of stream's error steps (a decode error,
 * else a network one), which at HAVE_NOTHING detach the MediaSource (so a
 * caller holds it across the call) and may select the next <source>
 * before returning; HAVE_METADATA
 * reached (every SourceBuffer's first initialization segment); readyState
 * back to HAVE_METADATA when above HAVE_CURRENT_DATA (a SourceBuffer's
 * first initialization segment arriving while playing); the coded frame removal's drop when the
 * position is inside [start, end); whether it has a MediaError (prepare
 * append's "recent element error"). */
void d_media_fed_duration(os64_dom_t *dom, void *media, double duration);
void d_media_fed_failed(os64_dom_t *dom, void *media, bool decode);
void d_media_fed_metadata(os64_dom_t *dom, void *media);
void d_media_fed_reinit(os64_dom_t *dom, void *media);
void d_media_fed_removed(os64_dom_t *dom, void *media, double start, double end);
bool d_media_fed_has_error(const void *media);
/* mse.c's side: the row (from the media row's install); the drain and
 * the free with the media row's; whether `value` is a MediaSource; the
 * MediaSource a `blob:` URL names (borrowed, JS_UNDEFINED for none), and
 * the URL made with the UUID its caller drew and revoked (blob_url.c's
 * createObjectURL and revokeObjectURL); the attach (true with the fed session in *session) and
 * the detach; whether every SourceBuffer has had its first initialization
 * segment (HAVE_METADATA); the element's buffered and seekable over its
 * MediaSource (ranges in `out`, their count); a decode error the element's
 * session reported, ending the source. */
int d_mse_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global);
void d_mse_drain(os64_dom_t *dom);
void d_mse_free(os64_dom_t *dom);
bool d_mse_is(os64_dom_t *dom, JSValueConst value);
JSValue d_mse_lookup(os64_dom_t *dom, const char *url);
JSValue d_mse_url_create(os64_dom_t *dom, JSContext *ctx, JSValueConst source, const char *uuid);
void d_mse_url_revoke(os64_dom_t *dom, const char *url);
bool d_mse_attach(os64_dom_t *dom, JSValueConst source, void *media, const os64_html_node_t *node, void **session);
void d_mse_detach(os64_dom_t *dom, JSValueConst source);
bool d_mse_probed(os64_dom_t *dom, JSValueConst source);
uint32_t d_mse_buffered(os64_dom_t *dom, JSValueConst source, os64_dom_fed_range_t *out, uint32_t cap);
uint32_t d_mse_seekable(os64_dom_t *dom, JSValueConst source, os64_dom_fed_range_t *out);
void d_mse_decode_error(os64_dom_t *dom, JSValueConst source);
bool d_mse_turn(os64_dom_t *dom);
/* A TimeRanges (media.c) holding `count` normalized ranges, at most
 * D_RANGES_MAX of which a member ever composes. */
#define D_RANGES_MAX 64
JSValue d_media_ranges(os64_dom_t *dom, JSContext *ctx, const os64_dom_fed_range_t *ranges, uint32_t count);
void d_media_session_default(os64_dom_t *dom, JSContext *ctx, bool play);
/* The MediaSession row (modern.c), after the one that makes
 * Navigator.prototype, which navigator.mediaSession joins. */
int d_media_session_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global);
void d_media_session_drain(os64_dom_t *dom);
void d_media_session_free(os64_dom_t *dom);
/* P2a, a script's failures (report.c; WINDOW_DOCUMENT.md § P2a). The row:
 * window's onerror, onunhandledrejection, onrejectionhandled and
 * reportError, document's onerror, ErrorEvent and PromiseRejectionEvent.
 * The row is the switch's; being the runtime's script host is every
 * page's (d_report_host, from os64_dom_create), so the record can say a
 * rejection went unhandled with the switch off too, though no event is
 * fired then. d_report_drain lets go of the host and the values waiting;
 * d_report_free, after the engine, the scripts' names. */
int d_report_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global);
bool d_report_host(os64_dom_t *dom);
void d_report_drain(os64_dom_t *dom);
void d_report_free(os64_dom_t *dom);
/* An exception the binding caught itself (d_report's): its error event is
 * fired now when a script is running, which is HTML's timing, or else left
 * for the task's next turn between calls. `script` is the script whose
 * failure it is, which decides whether it is muted. Nothing with the switch off, while an
 * error event is being fired, or after a sticky failure. In a worker, an
 * error nothing cancelled (nothing listening included) goes to the
 * provider's `report` (dom/workers.h). */
void d_report_error(os64_dom_t *dom, JSContext *ctx, JSValueConst error, uint32_t script);
/* d_report for `script`'s failure (event.c): a nested dispatch's listener's,
 * or reportError's, whose script is the one that called it. d_report
 * itself is for failures that are the page's: a handler attribute that did
 * not compile, the binding's own refusal. */
void d_report_as(os64_dom_t *dom, JSContext *ctx, JSValueConst error, uint32_t script);
/* d_report_as with the task's outcome naming `source` as what threw (static
 * text): d_report_as names an event handler, the inner run (window.c) an
 * inline script. */
void d_report_named(os64_dom_t *dom, JSContext *ctx, JSValueConst error, uint32_t script, const char *source);
/* The number and, in `out`, the name of an inline classic script the binding
 * runs itself, as os64_dom_script_name_as names one, without making it the
 * running script. */
uint32_t d_script_inline(os64_dom_t *dom, const os64_html_node_t *script, char *out, size_t cap);
/* The name a string timer's source runs under: the page's, made the running
 * script, but one whose import() names no referrer (HTML's timer steps give
 * the string's script no fetch options of its own). */
void d_script_timer_name(os64_dom_t *dom, char *out, size_t cap);
/* A worker's imported script's name, written to `out` as
 * os64_dom_script_name writes one, for its own address: muted as the host
 * judged its response, not by the address. It does not make it the running
 * script. Its number, which is the page's or the foreign placeholder's
 * when the binding's budget refused a record. */
uint32_t d_script_import(os64_dom_t *dom, const char *address, bool muted, char *out, size_t cap);
/* `error` left the imported script `script` uncaught there: held, so that
 * if it is heard uncaught it is that script's. An error already held is
 * kept, the innermost import's, as it passes out through the scripts that
 * imported it. */
void d_script_import_escaped(os64_dom_t *dom, JSContext *ctx, JSValueConst error, uint32_t script);
/* Where the running script is: its line and column, and the address its
 * script is reported under, "" with no script's frame on the stack. Good
 * until the binding's scripts next change. */
const char *d_running_place(os64_dom_t *dom, JSContext *ctx, uint32_t *line, uint32_t *col);
/* The script a callback handed to the binding belongs to, asked as it is
 * handed over: the name it was compiled under when that is one of the
 * binding's (read through Function.prototype's own fileName getter), else
 * the running script's, the one handing it over (a bound function, one
 * made by eval). D_SCRIPT_FAILED, with the exception pending, when the
 * getter's call found the runtime must stop: asked before the callback is
 * recorded, so the caller can fail with nothing done. */
uint32_t d_callback_script(os64_dom_t *dom, JSContext *ctx, JSValueConst function);
/* Callable realm's binding within this cluster, or the supplied fallback for
 * non-functions/unbound realms. NULL leaves a realm-lookup exception pending. */
os64_dom_t *d_callback_owner(os64_dom_t *dom, JSContext *ctx, JSValueConst function);
/* A synchronous callback owns captured.value in both modes. In legacy mode
 * its runtime/entry are null. Engine-held records trace that value once. */
typedef struct {
    os64_js_callback_t captured;
    os64_js_realm_t *entry;
} DSynchronousCallback;
#define D_SYNCHRONOUS_CALLBACK_INIT {OS64_JS_CALLBACK_INIT, NULL}
/* Whether a captured callback can never run: its own realm (`entry`) or
 * the incumbent that registered it has retired. Chrome runs a callback
 * only while both live (Blink's IsCallbackFunctionRunnable, asked at
 * invoke), but for a stream's callbacks, which it always runs (DEBTS.md),
 * and takes a registration of one that cannot run with its ordinary
 * answer. So a registration that finds this gives that answer
 * and keeps nothing when nothing it answers later depends on the record (a
 * timer, a frame, an idle callback, a microtask, a listener), and keeps the
 * record when something does (a handler attribute reads it back, an
 * observer observes, a media session's handler stands in the action's
 * place, a call that needs its answer now refuses: d_synchronous_capture);
 * a kept record is refused where it would be invoked (libjs
 * realm_call, "callback realm is no longer executable"; an observer's
 * d_captured_eligible), the refusal that also meets a callback stored
 * while both lived whose realm retires later. A page sees the same either
 * way: the answer, and nothing run. False for a record kept without
 * settings. */
bool d_capture_retired(const os64_js_realm_t *entry, const os64_js_callback_t *captured);
bool d_synchronous_capture(os64_dom_t *, JSContext *, JSValueConst, DSynchronousCallback *);
void d_synchronous_clear(JSRuntime *, DSynchronousCallback *);
/* d_capture_retired as the throw of a call that needs the callback's
 * answer now (a NodeFilter, a forEach): Chrome's plain Error, "The
 * provided callback is no longer runnable.", which d_synchronous_invoke
 * throws too, whether a realm retired before the capture or after it. */
bool d_synchronous_live(JSContext *, const DSynchronousCallback *);
/* The binding is any of the runtime's: its pass is what the call needs. */
JSValue d_synchronous_invoke(os64_dom_t *, JSContext *, const DSynchronousCallback *, os64_js_callback_body_t *, void *);
JSValue d_synchronous_call(os64_dom_t *, JSContext *, const DSynchronousCallback *, JSValueConst,
                           int, JSValueConst *);
/* Owning holders keep one callback value; captured.value aliases it in
 * settings mode. Engine-held records trace value once. A borrowed invocation
 * view may alias an existing registry root and must not be cleared. */
typedef struct {
    JSValue value;
    os64_js_callback_t captured;
    os64_js_realm_t *entry;
} DScheduledCallback;
#define D_SCHEDULED_CALLBACK_INIT {JS_UNDEFINED, OS64_JS_CALLBACK_INIT, NULL}
bool d_scheduled_capture(os64_dom_t *, JSContext *, JSValueConst, DScheduledCallback *);
bool d_observer_capture(os64_dom_t *, JSContext *, JSValueConst, DScheduledCallback *);
bool d_custom_capture(os64_dom_t *, JSContext *, JSValueConst, DScheduledCallback *);
int d_captured_eligible(os64_dom_t *, JSContext *, const DScheduledCallback *);
/* d_capture_retired as a refusal, InvalidStateError, where Chrome answers
 * otherwise (DEBTS.md, "customElements.define refuses a retired realm's
 * constructor"). */
bool d_scheduled_live(JSContext *, const DScheduledCallback *);
void d_scheduled_clear(os64_dom_t *, DScheduledCallback *);
void d_scheduled_call(os64_dom_t *, const DScheduledCallback *, JSValueConst,
                      int, JSValueConst *, os64_js_outcome_t *);
JSValue d_scheduled_invoke(os64_dom_t *, JSContext *, const DScheduledCallback *,
                           JSValueConst, int, JSValueConst *);
JSValue d_scheduled_construct(os64_dom_t *, JSContext *, const DScheduledCallback *);

/* Record reporting provenance without moving a revoked-proxy error from
 * invocation to registration. A catchable lookup failure uses the registering
 * binding; a sticky failure returns D_SCRIPT_FAILED. */
uint32_t d_callback_record(os64_dom_t *dom, JSContext *ctx, JSValueConst function,
                           os64_dom_t **report_owner);
/* Around every call the binding makes into a callback of the page's: the
 * muting state (report.c's current_script reads it) as it stood, kept by
 * the caller, and the callback's script made the one being called, which
 * an exception the call ends in is muted by. Leaving puts all of it back,
 * so a script that dispatched and goes on is again the one whose failures
 * they are, at any depth; `top`, a task's own call with no script under
 * it, keeps the task's last-called script, which the checkpoint after the
 * call reads for a rejection no frame names. */
typedef struct { uint32_t running, calling, task, thrown; } DScripts;
DScripts d_script_enter(os64_dom_t *dom, uint32_t script);
void d_script_leave(os64_dom_t *dom, const DScripts *before, bool top);
/* Inside an open task, between its calls: the error events the exceptions
 * the wrapper caught are owed, fired at window, each named for its script. */
void d_errors_fire(os64_dom_t *dom, os64_js_outcome_t *outcome);
/* Inside an open task, before it ends: checkpoints and what each leaves
 * owed, the error events, an unhandledrejection for each rejection the
 * runtime hands over and a rejectionhandled for each reported promise a
 * handler reached, until a checkpoint leaves nothing. A rejection no
 * handler cancelled is the task's failure. */
void d_task_settle(os64_dom_t *dom, os64_js_outcome_t *outcome);
/* As a task named `task` closes, visit the cluster's bindings (or this one
 * standalone binding). Each first report is folded into an OK outcome or
 * told to its own host, then cleared; counted rejections get one summary.
 * It ends at the safe point. */
void d_task_close(os64_dom_t *dom, const char *task, os64_js_outcome_t *outcome);
void d_safe_point(os64_dom_t *dom);
/* A number that stays the same through one task of the page's agent and
 * moves at its safe point: what is to read the same all through a task is
 * kept beside it. */
uint64_t *d_tasks(os64_dom_t *dom);
/* After a script the host ran with os64_js_run (and a string timer the
 * binding did): what it left owed, settled in a task of its own named
 * `name`, folded into `outcome`. No engine entry when nothing is owed. */
void d_script_settle(os64_dom_t *dom, const char *name, os64_js_outcome_t *outcome);
/* ErrorEvent and PromiseRejectionEvent (event.c): the interfaces, and one
 * of each made for a dispatch, trusted. */
int d_error_events_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global);
JSValue d_error_event_new(os64_dom_t *dom, JSContext *ctx, const char *message, const char *filename,
                          uint32_t lineno, uint32_t colno, JSValueConst error);
JSValue d_rejection_event_new(os64_dom_t *dom, JSContext *ctx, const char *type, JSValueConst promise,
                              JSValueConst reason, bool cancelable);
/* A thrown value as a line of text, read without running any of the page's
 * code (no toString, no getter): an Error's or a DOMException's name and
 * message, a primitive's own spelling, and for any other object a fixed
 * phrase. */
void d_error_text(os64_dom_t *dom, JSContext *ctx, JSValueConst value, char *out, size_t cap);
/* The frames the engine captured when the Error was made, written into
 * `out` (an outcome's stack_trace) under the scripts' compiled names
 * (os64_js_error_stack), "" for a value that holds none; true when it was
 * cut short. The page's `stack` is never read. */
bool d_error_stack(JSContext *ctx, JSValueConst error, char *out, size_t cap);
/* Name each script by its address in the stacks the binding's realm lays
 * out (JS_SetScriptAddressHandler), once the binding is installed. */
void d_report_addresses(os64_dom_t *dom, JSContext *ctx);
/* The DOMException's own name and message (exception.c), borrowed; false
 * for a value that is not one. */
bool d_dom_exception_fields(JSValueConst value, const char **name, const char **message);
/* A DOMException of an interface that inherits it, over `prototype`: its
 * name, message (by length) and `reason`, a static string (a
 * GPUPipelineError's). d_dom_exception_reason answers that reason, NULL for
 * any other DOMException and for a value that is none. */
JSValue d_dom_exception_derived(JSContext *ctx, JSValueConst prototype, const char *message, size_t message_length,
                                const char *name, const char *reason);
const char *d_dom_exception_reason(JSValueConst value);
/* An interface whose objects the binding makes (WebIDL § 3.7): its class
 * registered in this runtime, its prototype made and held for the page's
 * life, and its interface object, an Illegal constructor, named on
 * window. `*out` borrows the prototype from the entry that holds it. */
int d_interface_class(os64_dom_t *dom, JSContext *ctx, JSValueConst global, JSClassID id,
                      const JSClassDef *definition, JSValue *out);
/* The same interface made and not named: its interface object, for a
 * caller that names it on window itself, or an exception. */
JSValue d_interface_made(os64_dom_t *dom, JSContext *ctx, JSClassID id, const JSClassDef *definition, JSValue *out);
/* WebIDL's ArrayBufferView (encoding.c): the kind of typed array `value`
 * is (a JSTypedArrayEnum), D_VIEW_DATA_VIEW for a DataView, -1 for
 * anything else, and -2 with an exception pending when the engine's
 * classes could not be learned. Nothing of the value is read. */
#define D_VIEW_DATA_VIEW 12
int d_view_kind(os64_dom_t *dom, JSContext *ctx, JSValueConst value);
/* Whether a BufferSource's buffer is resizable (crypto.c), which WebIDL
 * refuses for an argument without [AllowResizable]: 1, 0, or -1 with an
 * exception pending. Read through the engine's own getters. */
int d_resizable_buffer_source(os64_dom_t *dom, JSContext *ctx, JSValueConst value);
/* `length` bytes of the host's entropy into `out` (crypto.c; the hook is
 * options.entropy), through a scratch zeroed before it is freed; a retired
 * window's from a live member of its cluster. False with an OperationError
 * pending when the host refuses or has no hook, or the window has retired
 * and no member is live (a QuotaExceededError when the scratch cannot be
 * had), and `out` untouched.
 * The one source getRandomValues, randomUUID and crypto.subtle's keys
 * draw from. */
bool d_crypto_entropy(os64_dom_t *dom, JSContext *ctx, uint8_t *out, size_t length);
/* A version 4 UUID's 36 characters and its NUL into `out`, from
 * d_crypto_entropy (false with its exception pending). */
bool d_uuid_text(os64_dom_t *dom, JSContext *ctx, char out[37]);
/* URL.createObjectURL and URL.revokeObjectURL (blob_url.c, BLOB_URLS.md),
 * installed on URL by url.c with these magics; and the take libdom makes
 * where the standard parses a URL it was given (fetch(), xhr.open(), a
 * followed link): the entry for `url` taken as the binding's own blob
 * origin (os64_dom_blob_origin), a reference the caller releases, or NULL
 * for an address that names none or an entry of another origin, and for a
 * binding with no store. */
enum { D_BLOB_URL_CREATE, D_BLOB_URL_REVOKE };
JSValue d_blob_url_member(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv, int magic,
                          JSValue *data);
os64_dom_blob_t *d_blob_url_take(os64_dom_t *dom, const char *url);
/* Whether `blob` is the entry `url` names, fragment apart. */
bool d_blob_names(const os64_dom_blob_t *blob, const char *url);
/* WebIDL's shape for an interface's members, in place on its prototype
 * (window.c): each own operation enumerable and each attribute's
 * functions named "get x" and "set x", which a member made some other way
 * than d_method and d_accessor may not be. `constructor` and
 * symbol-keyed properties keep theirs. */
int d_idl_members(JSContext *ctx, JSValueConst prototype);
/* crypto.subtle, SubtleCrypto and CryptoKey on `crypto_prototype`
 * (subtle.c); crypto.c calls it in a secure context only. */
int d_subtle_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global, JSValueConst crypto_prototype);
/* What a CryptoKey is besides its material, as the structured clone carries
 * it (clone.c, clone_pack.c). `alg`, `hash` and `curve` are subtle_core.h's
 * numbers, `usages` a bit for each KeyUsage in the IDL's order. A field its
 * algorithm does not have is 0 when read, and not looked at when a key is
 * made or judged. */
typedef enum { D_KEY_NONE, D_KEY_SECRET, D_KEY_PUBLIC, D_KEY_PRIVATE } DKeyType;
typedef struct {
    uint8_t type;                  /* a DKeyType; D_KEY_NONE for no key */
    uint8_t alg, hash, curve;      /* hash: HMAC's; curve: an elliptic curve key's */
    bool extractable;
    uint32_t bits;                 /* a secret key's length */
    uint32_t usages;
} DKeyShape;
/* Whether `value` is a CryptoKey: its shape and its material, borrowed for
 * as long as the key lives. Read off the key's own slots: no page code
 * runs. The material is the key itself, exportable or not, so it goes
 * nowhere a page can see it. */
bool d_crypto_key_get(JSValueConst value, DKeyShape *shape, const uint8_t **material, size_t *length);
/* A new CryptoKey of `ctx`'s realm, whose context must be secure. It takes
 * `material` (js_malloc'd), whatever happens. The shape and the material
 * are a key's: d_crypto_key_get's, or judged by the two below. */
JSValue d_crypto_key_new(JSContext *ctx, const DKeyShape *shape, uint8_t *material, size_t length);
/* Whether a key of this shape is one this browser makes, and then how many
 * bytes its material is. `alg`, `hash` and `curve` are numbers of the
 * enumerations; everything else is judged. */
bool d_crypto_key_shape_ok(const DKeyShape *shape, size_t *length);
/* Whether bytes of that length are the material of a key of that shape. An
 * elliptic curve key's point is NOT checked to be on its curve. */
bool d_crypto_key_material_ok(const DKeyShape *shape, const uint8_t *material);
/* Key material (engine memory, NULL for none) overwritten and freed. */
void d_crypto_key_wipe(JSRuntime *rt, uint8_t *material, size_t length);
/* DOCUMENTS OF THEIR OWN (implementation.c). document.implementation and
 * DOMImplementation's prototype, which every page has (classic), and the
 * DocumentType members. */
int d_implementation_classic(os64_dom_t *dom, JSContext *ctx);
/* Native current Document, including unwrapped and detached nodes. */
const os64_html_node_t *d_node_document(os64_dom_t *dom, const os64_html_node_t *node);
/* Whether a node's node document is the window's: a node of a document
 * with no window navigates, submits and takes focus nowhere, compiles no
 * handler, and as a document reads no cookies. */
bool d_window_document(os64_dom_t *dom, const os64_html_node_t *node);
/* Whether scripting is enabled for a node (HTML § 8.1.3.2): the page's
 * scripting, for a node of the window's document whose sandbox does not
 * refuse it scripts. What a fragment parse and a serialization read
 * `noscript` by. */
bool d_scripting(os64_dom_t *dom, const os64_html_node_t *node);
/* Initialize a new detached node's native Document before exposure. */
int64_t d_made_in(os64_dom_t *dom, const os64_html_node_t *node, const os64_html_node_t *document);
JSValue d_wrap_in(os64_dom_t *, JSContext *, const os64_html_node_t *, const os64_html_node_t *);
int d_document_templates(os64_dom_t *, JSContext *, const os64_html_node_t *);
/* The kind of document `node` is (D_DOCUMENT_*); a node that is no
 * document is the window's kind. */
int d_document_type(os64_dom_t *dom, const os64_html_node_t *node);
/* THE WRITER (implementation.c): open(), write() and writeln(), and close()
 * on a document of its own, whose writer the binding of its arena keeps,
 * whichever binding's method was called; each answers what the member
 * answers, or JS_EXCEPTION with the exception thrown. A document of its
 * own's readiness and mode, as they read while it is written and after.
 * d_writers_abandon frees a binding's writers, their trees left as they
 * stand; a second call finds none. */
JSValue d_made_open(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *document);
JSValue d_made_write(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *document, int argc,
                     JSValueConst *argv, bool line);
JSValue d_made_close(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *document);
os64_dom_readiness_t d_made_readiness(os64_dom_t *dom, const os64_html_node_t *document);
os64_html_quirks_t d_made_quirks(os64_dom_t *dom, const os64_html_node_t *document);
void d_writers_abandon(os64_dom_t *dom);
/* An interface object for a prototype a row made (WebIDL § 3.7): its
 * `prototype` and the prototype's `constructor` and Symbol.toStringTag
 * (`name`). `constructor` makes an instance, given new.target, and refuses
 * a call without `new` (JS_CFUNC_constructor); NULL makes an Illegal
 * constructor. `parent`, when an object, is the parent interface's object,
 * which this one inherits. JS_EXCEPTION when it could not be made.
 * d_interface_tagged is the same with Symbol.toStringTag's key given
 * (d_string_tag_key's), for a caller making many: the key is read off the
 * global's Symbol before any page has run, JS_ATOM_NULL when it cannot be
 * read, and the caller frees it. */
JSValue d_interface_new(JSContext *ctx, const char *name, int length, JSCFunction *constructor,
                        JSValueConst prototype, JSValueConst parent);
JSValue d_interface_tagged(JSContext *ctx, JSAtom tag, const char *name, int length, JSCFunction *constructor,
                           JSValueConst prototype, JSValueConst parent);
JSAtom d_string_tag_key(JSContext *ctx);
/* A string's text exactly as the engine holds it, as UTF-8 with a NUL a
 * byte like any other and, unless `scalar`, a lone surrogate as the
 * three bytes the engine writes for it (WTF-8): what JS_NewStringLen
 * reads back as the same string. `scalar` makes each lone surrogate
 * U+FFFD, WebIDL's USVString. Charged to the binding's budget like
 * d_string; false with an exception pending. */
bool d_string_text(os64_dom_t *dom, JSContext *ctx, JSValueConst value, DString *out, bool scalar);
/* The origin an address has (HTML § Origins), serialized by libway
 * (way_origin_serialize): `scheme://host` and `:port` when it is not the
 * scheme's default, for an address whose scheme gives it a tuple origin
 * (http, https, ws, wss, ftp; a blob: address its inner http(s) address's),
 * else "null", an opaque origin. False when it does not fit in cap. */
bool d_origin(const char *url, char *out, size_t cap);
/* The origin of `url` as a document made at it has one: read without its
 * query and fragment, which name no part of an origin and which the
 * address parser may refuse (a space a host left unescaped); opaque
 * without a token. NULL is about:blank's. It parses, and allocates for the
 * parse, so a binding asks it once, at creation (address_origin); false
 * when there was no memory for the parse, which refuses the binding, since
 * the opaque origin it would otherwise keep is a wrong answer forever. */
bool d_address_origin(const char *url, way_origin_t *out);
/* Whether `dom`'s document is refused what `flag` (way/sandbox.h) names. */
static inline bool d_sandboxed(const os64_dom_t *dom, uint32_t flag)
{
    return (dom->options.sandbox & flag) != 0;
}
/* The sandbox refused `dom`'s document the door `flag` names: the host's
 * sandbox_refused hook hears `sentence` the first time for that door and
 * document, and never again (dom.h). */
void d_sandbox_refused(os64_dom_t *dom, uint32_t flag, const char *sentence);
/* The origin a binding's document HAS (HTML § origin is a document's, not
 * its address's): the origin it was bound with, which an about:blank
 * document inherits from its creator and which a host may make opaque
 * whatever the address says; for a binding made without one (a standalone
 * binding), the origin of the address it was made at (address_origin).
 * Either way a struct copy, with nothing parsed or allocated, so a getter
 * a page may call in a loop can ask it every time. location.origin and a
 * URL's origin are an ADDRESS's and do not ask here. */
void d_document_origin(const os64_dom_t *dom, way_origin_t *out);
/* The same origin where the binding keeps it, for a compare that needs no
 * copy: valid while the binding is. */
const way_origin_t *d_document_origin_at(const os64_dom_t *dom);
/* d_document_origin serialized as d_origin serializes. */
bool d_document_origin_text(const os64_dom_t *dom, char *out, size_t cap);
/* Whether the document's origin refuses it storage and cookies: an opaque
 * origin that is not a file document's (way_origin_t's `file`). Other
 * browsers throw SecurityError there and give a file document both. */
bool d_document_storage_refused(const os64_dom_t *dom);
/* An address's components (the URL Standard § 6.1), read and set as a URL
 * object's members read and set them (url.c), for URL and for the links'
 * HTMLHyperlinkElementUtils (mixin.c), so the two cannot differ. */
enum {
    D_URL_HREF, D_URL_ORIGIN, D_URL_PROTOCOL, D_URL_USERNAME, D_URL_PASSWORD, D_URL_HOST, D_URL_HOSTNAME, D_URL_PORT, D_URL_PATHNAME,
    D_URL_SEARCH, D_URL_SEARCH_PARAMS, D_URL_HASH, D_URL_TO_STRING, D_URL_CAN_PARSE, D_URL_PARSE
};
/* Component `which` of `href` (a parsed address, `length` bytes), as its
 * getter answers it. */
JSValue d_url_component(JSContext *ctx, const char *href, size_t length, int which);
/* A setter's argument converted for component `which` into `text`, which
 * the caller frees; false thrown. It runs the page's toString, so a caller
 * converts FIRST and reads the address it sets after: the conversion may
 * change, or free, that address. */
bool d_url_setter_value(os64_dom_t *dom, JSContext *ctx, JSValueConst value, int which, DString *text);
/* `href` with component `which` set to `text` (d_url_setter_value's) as its
 * setter sets it: 1 with the new address, parsed, in `out`
 * (OS64_DOM_URL_MAX); 0 when the setter leaves the address as it is (a
 * value it refuses, or one that does not parse); -1 thrown. It runs no
 * page code. */
int d_url_rebuilt(os64_dom_t *dom, JSContext *ctx, const char *href, size_t length, int which,
                  const DString *text, char *out);
/* Final storage settlement (storage.c), then native map release. Drain
 * returns the first provider error, -3 for serialization OOM or -4 for a
 * borrower. Ordinary teardown still completes native cleanup; recovery
 * requires zero before admitting independent sibling work. */
int64_t d_storage_drain(os64_dom_t *dom);
void d_storage_free(os64_dom_t *dom);
/* Whether `dom`'s window has gone: closed, its context discarded, its frame
 * removed, or its document no longer the one its context shows. What
 * `closed` answers (browsing.c), and the test a Storage refuses by from
 * the moment its window goes, in the same task (storage.c receiver). */
bool d_window_gone(const os64_dom_t *dom);
/* The `storage` events the task that just ran owes (storage.c § THE
 * STORAGE EVENT): each of its writes' records offered to the windows that
 * hear it, as tasks of theirs. Called as a task closes (d_task_close). */
void d_storage_events_flush(os64_dom_t *dom);
/* Whether `value` is a Storage of this runtime, any window's: the brand
 * check StorageEvent's storageArea takes. */
bool d_storage_is(JSValueConst value);
/* The storage maps' steps so far (storage.c's s_steps), and the storage
 * events' records made so far (s_records), for the DOM host. */
uint64_t d_storage_steps(void);
uint64_t d_storage_records(void);
/* URLSearchParams' record conversion's probes so far (url.c), for the DOM
 * host. */
uint64_t d_url_record_probes(void);
/* ── Slice 2: a script's requests (fetch.c, xhr.c, blob.c, abort.c,
 * exception.c). LIBDOM.md § Slice 2's rows is the record. ── */
int d_exception_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global);
int d_abort_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global);
int d_blob_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global);
int d_fetch_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global);
int d_xhr_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global);
/* FileReader (file_reader.c; BLOB_URLS.md decision 10). */
int d_file_reader_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global);
/* A dedicated worker's global (worker.c; WORKERS.md § The worker's own
 * members): the scopes, WorkerLocation, WorkerNavigator and the global's
 * own members, a row of workers alone; the name and nothing else of the
 * worker's freed with its binding. */
int d_worker_scope_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global);
/* After every row: WorkerGlobalScope's members moved from the global to
 * its prototype (worker.c). */
int d_worker_scope_settle(os64_dom_t *dom, JSContext *ctx, JSValueConst global);
void d_worker_free(os64_dom_t *dom);
/* The Worker interface (worker.c), a row of windows and workers both; and
 * the Worker objects a binding holds, let go, each worker's host told its
 * owner is gone, at the binding's departure or its drain, whichever is
 * first. */
int d_worker_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global);
void d_workers_drain(os64_dom_t *dom);
/* WorkerNavigator.prototype's members (classic.c), answered as the
 * window's Navigator answers each, and navigator.languages (window.c). */
int d_worker_navigator_install(os64_dom_t *dom, JSContext *ctx, JSValueConst prototype);
int d_languages_install(os64_dom_t *dom, JSContext *ctx);
/* PageTransitionEvent (event.c): the interface. */
int d_page_transition_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global);
/* ProgressEvent (event.c): the interface, and one made for a dispatch. */
int d_progress_event_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global);
JSValue d_progress_event_new(os64_dom_t *dom, JSContext *ctx, const char *type, bool computable, double loaded,
                             double total, bool trusted);
/* A DOMException named `name`: made (d_dom_exception_new) or thrown
 * (d_dom_exception, which answers JS_EXCEPTION). */
JSValue d_dom_exception_new(os64_dom_t *dom, JSContext *ctx, const char *name, const char *message);
JSValue d_dom_exception(os64_dom_t *dom, JSContext *ctx, const char *name, const char *message);
/* WebIDL's sequence<any>: `value`'s iterator walked to its end, at most
 * `max` elements (one more is a TypeError, and the iterator is closed),
 * each kept in a js_malloc'd array the caller frees with d_sequence_free.
 * The page's iterator runs here; the array is C's and no page sees it.
 * -1 with an exception pending. */
#define D_SEQUENCE_MAX 65536
int d_sequence(os64_dom_t *dom, JSContext *ctx, JSValueConst value, size_t max, JSValue **out, size_t *count);
/* WebIDL's sequence<Element>: the same, each value checked as it is
 * yielded, so a value that is no Element of this binding cluster is a
 * TypeError before the iterator is asked again; the iterator is not
 * closed, as WebIDL's conversion does not close it (blob.c). */
int d_element_sequence(os64_dom_t *dom, JSContext *ctx, JSValueConst value, size_t max, JSValue **out,
                       size_t *count);
void d_sequence_free(JSContext *ctx, JSValue *items, size_t count);
/* encoding.c's buffer sources for the other rows: 1 with the bytes a
 * BufferSource holds now (borrowed), 0 for a value that is not one, -1
 * with an exception pending; and a new Uint8Array holding a copy. */
int d_buffer_source(os64_dom_t *dom, JSContext *ctx, JSValueConst value, const uint8_t **bytes, size_t *length);
JSValue d_uint8_array(JSContext *ctx, const uint8_t *bytes, size_t length);
/* url.c's URLSearchParams, for a request body: its
 * application/x-www-form-urlencoded serialization (js_malloc'd) when
 * `value` is one; NULL and no exception when it is not one; NULL with an
 * exception pending when there was no memory. */
char *d_params_text(JSContext *ctx, JSValueConst value, size_t *length);
/* Whether `value` is a URLSearchParams (XHR's send() treats one as it
 * treats a string when it rewrites a charset). */
bool d_params_is(JSValueConst value);
/* AbortSignal (abort.c): native fetch/Streams algorithms and weak dependent
 * signal links are separate from author event listeners. */
JSValue d_signal_new(os64_dom_t *dom, JSContext *ctx, JSValueConst prototype);
bool d_signal_is(JSValueConst value);
bool d_signal_aborted(JSValueConst signal, JSValue *reason, JSContext *ctx);
int d_signal_abort(os64_dom_t *dom, JSContext *ctx, JSValueConst signal, JSValueConst reason);
int d_signal_follow(os64_dom_t *dom, JSContext *ctx, JSValueConst dependent, JSValueConst source);
int d_signal_add_fetch(JSContext *ctx, JSValueConst signal, uint32_t token);
/* Private self-hosted algorithms, never author event callbacks. The signal
 * traces their holds; removal or abort releases them before further delivery. */
int d_signal_add_internal(JSContext *ctx, JSValueConst signal, JSValueConst callback);
void d_signal_remove_internal(JSContext *ctx, JSValueConst signal, JSValueConst callback);
/* A fetch answered: its algorithm now aborts the Response whose state is
 * `answered` (NULL: there is no body to error, and the algorithm goes),
 * and the Response keeps this signal's state at *back, which this side
 * clears when it goes; d_signal_fetch_settled drops it when the body
 * settles or the Response goes, from either side's finalizer too. */
void d_signal_fetch_answered(JSContext *ctx, JSValueConst signal, uint32_t token, void *answered, void **back);
void d_signal_fetch_settled(JSRuntime *rt, void *signal, void **back);
void d_signal_remove_fetch(JSContext *ctx, JSValueConst signal, uint32_t token);
void d_signal_remove_fetch_rt(JSRuntime *rt, JSValueConst signal, uint32_t token);
/* How many dependents a signal's weak set links (the DOM host's bound). */
size_t d_signal_dependents(JSValueConst signal);
/* The steps a signal's links took (abort.c): each source followed, each
 * link made or found a duplicate, each link a hold update walked. Not
 * synchronized: a count for
 * the DOM host to hold the work a page can size to its bound, as
 * d_request_steps is. */
extern uint64_t d_signal_steps;
/* fetch.c: a fetch's abort, the algorithm its signal runs. `answered` is
 * the Response's state once the fetch answered, else NULL. */
void d_fetch_abort(os64_dom_t *dom, JSContext *ctx, uint32_t token, void *answered, JSValueConst reason);
/* Bytes and their type (blob.c, fetch.c): `bytes` js_malloc'd, or, with
 * `kept`, borrowed from bytes the page keeps (a reference held, which
 * d_bytes_free gives back); `type` js_malloc'd, NULL or "" for none. */
typedef struct {
    uint8_t *bytes;
    size_t length;
    char *type;
    struct DKept *kept;
} DBytes;
void d_bytes_free(JSContext *ctx, DBytes *b);
/* `b`'s bytes made its own engine memory (a copy, when they were kept), for
 * a holder that frees them with js_free. False with nothing changed when
 * the engine has no memory. */
bool d_bytes_own(JSContext *ctx, DBytes *b);
/* A Blob's (or File's) bytes and type, borrowed; false for anything else. */
bool d_blob_get(JSValueConst value, const uint8_t **bytes, size_t *length, const char **type);
/* The kept bytes a Blob's refer to, borrowed; NULL for a Blob whose bytes
 * are the engine's, and for anything else. */
struct DKept *d_blob_kept(JSValueConst value);
/* A new Blob of `bytes` and their type, both taken. */
JSValue d_blob_new(os64_dom_t *dom, JSContext *ctx, DBytes *bytes);
/* Whether `length` bytes are a type a Blob can hold: each one a MIME
 * type's (way_mime_quoted_byte). A Blob's type is either one normalized to
 * printable ASCII (the constructors', slice()'s), or a MIME type a response or
 * overrideMimeType() gave, whose parameter values keep their case and may
 * hold a tab and bytes past 0x7E. What the rule leaves out, the other
 * controls among them CR and LF, is what keeps a type that is written into
 * a request's header lines (XHR's Content-Type, a FormData part's) on its
 * one line. */
bool d_blob_type_holdable(const char *type, size_t length);
/* BYTES A PAGE KEEPS OUTSIDE THE ENGINE (kept.c; XHR_BYTES.md): a
 * response's body, a Blob the page made, or an ImageBitmap's pixels;
 * process memory charged to the page's body bound, refcounted. d_kept_new
 * answers NULL when the process
 * has no memory for the record (which is not charged); append and join
 * answer false when the bound or the process refuses. `declared`, when not
 * 0, is the length a response announced: one block from the start when the
 * bound has room, else none and the pieces decide. d_kept_new_whole is a
 * Blob's: its record charged too, and NULL when the bound or the process
 * refuses the record or the whole block; d_kept_room makes a new one's
 * whole block its bytes and lends it to be written, before anything else
 * holds a reference.
 * The bytes are read only once joined (d_kept_join; bytes that only ever
 * filled their block are joined already). An ArrayBuffer made over joined
 * bytes takes a reference and writes them, so their maker reads them no
 * more; a Blob over them (d_blob_new_kept, and every Blob the page makes)
 * takes a reference and only reads. */
typedef struct DKept DKept;
DKept *d_kept_new(os64_dom_t *dom, size_t declared);
DKept *d_kept_new_whole(os64_dom_t *dom, size_t length);
uint8_t *d_kept_room(DKept *body);
bool d_kept_append(DKept *body, const uint8_t *bytes, size_t length);
bool d_kept_join(DKept *body);
const uint8_t *d_kept_bytes(const DKept *body);
size_t d_kept_length(const DKept *body);
DKept *d_kept_ref(DKept *body);
void d_kept_unref(DKept *body);
JSValue d_kept_array_buffer(JSContext *ctx, DKept *body);
/* Every kept body still held, freed: os64_dom_free's, after the engine, for
 * the holders whose finalizers a reclaiming teardown never ran. */
void d_kept_free_all(os64_dom_t *dom);
/* A new Blob over a joined `body`'s bytes (a reference taken, not the
 * caller's) with `type` (taken). */
JSValue d_blob_new_kept(JSContext *ctx, DKept *body, char *type);
bool d_form_data_is(JSValueConst value);
/* A FileList (blob.c): a new, empty one; a new one listing the File items
 * of the DataTransfer `owner` (held), live; and whether a value is one. A
 * document with no FileList interface throws TypeError. */
JSValue d_file_list_new(os64_dom_t *dom, JSContext *ctx);
JSValue d_file_list_of(os64_dom_t *dom, JSContext *ctx, JSValueConst owner);
bool d_file_list_is(JSValueConst value);
/* DataTransfer (data_transfer.c): the Modern Web's row; whether a value is
 * one; how many File items `owner` holds and the index'th of them (a new
 * reference, or null past the end). */
int d_data_transfer_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global);
bool d_data_transfer_is(JSValueConst value);
/* The families (families.c): the Modern Web's row, which names each
 * family's interfaces on the global, made at a first touch; a made
 * family's prototype of `name` (a new reference, or JS_EXCEPTION when it
 * is no made family's); drain's part. */
int d_families_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global);
JSValue d_family_prototype(os64_dom_t *dom, JSContext *ctx, const char *name);
/* The prototype an object constructed as `new_target` has: new.target's, or
 * that of `interface`, a made family's, where a page made that no object. A
 * new reference, or JS_EXCEPTION. */
JSValue d_family_constructed(os64_dom_t *dom, JSContext *ctx, JSValueConst new_target, const char *interface);
/* Makes `id` in `dom`'s realm, `ctx` being that realm's context, unless it
 * is made: 0, or -1 with an exception pending. */
int d_family_make(os64_dom_t *dom, JSContext *ctx, DFamilyId id);
void d_families_drain(os64_dom_t *dom);
/* Families made, by every binding of the process. Not synchronized: a
 * count for the DOM host, as d_request_steps is. */
extern uint64_t d_families_made;
/* WebGLContextEvent's constructor and its statusMessage (event.c), for the
 * WebGL family. */
JSValue d_webgl_context_event_construct(JSContext *ctx, JSValueConst new_target, int argc, JSValueConst *argv);
JSValue d_webgl_context_event_member(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv, int magic,
                                     JSValue *data);
/* SecurityPolicyViolationEvent's constructor and its members (event.c),
 * for the Trusted Types family: a member's magic is its D_SPVE_* field. */
enum {
    D_SPVE_DOCUMENT_URI, D_SPVE_REFERRER, D_SPVE_BLOCKED_URI, D_SPVE_VIOLATED_DIRECTIVE, D_SPVE_EFFECTIVE_DIRECTIVE,
    D_SPVE_ORIGINAL_POLICY, D_SPVE_DISPOSITION, D_SPVE_SOURCE_FILE, D_SPVE_STATUS_CODE, D_SPVE_LINE_NUMBER,
    D_SPVE_COLUMN_NUMBER, D_SPVE_SAMPLE, D_SPVE_FIELDS
};
JSValue d_spve_construct(JSContext *ctx, JSValueConst new_target, int argc, JSValueConst *argv);
/* A violation's event, trusted, its D_SPVE_* fields `fields`, each taken
 * (one that is JS_EXCEPTION fails it). */
JSValue d_spve_event_new(os64_dom_t *dom, JSContext *ctx, JSValue fields[D_SPVE_FIELDS]);
JSValue d_spve_member(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv, int magic, JSValue *data);
/* The TypeError of a dictionary member whose value is no value of its enum
 * `type`, in Chrome's words, the value whole in them, a NUL included. */
JSValue d_throw_enum(JSContext *ctx, const char *failed, const char *member, const char *dictionary, const char *type,
                     const char *word, size_t length);
/* WEBGPU WITH NO ADAPTER (webgpu.c). The family's bodies, by magic, and its
 * constructors; the GPUUncapturedErrorEvent's own (event.c). */
enum {
    D_GPU_REQUEST_ADAPTER, D_GPU_FORMAT, D_GPU_FEATURES,
    D_GPU_SET_SIZE, D_GPU_SET_HAS, D_GPU_SET_FOR_EACH, D_GPU_SET_KEYS, D_GPU_SET_VALUES, D_GPU_SET_ENTRIES,
    D_GPU_ERROR_MESSAGE, D_GPU_PIPELINE_REASON,
    D_GPU_CONTEXT_CANVAS, D_GPU_CONTEXT_CONFIGURE, D_GPU_CONTEXT_UNCONFIGURE, D_GPU_CONTEXT_CONFIGURATION,
    D_GPU_CONTEXT_TEXTURE
};
JSValue d_gpu_member(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv, int magic, JSValue *data);
JSValue d_gpu_set_member(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv, int magic, JSValue *data);
JSValue d_gpu_error_member(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv, int magic, JSValue *data);
JSValue d_gpu_context_member(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv, int magic,
                             JSValue *data);
JSValue d_gpu_validation_error(JSContext *ctx, JSValueConst new_target, int argc, JSValueConst *argv);
JSValue d_gpu_memory_error(JSContext *ctx, JSValueConst new_target, int argc, JSValueConst *argv);
JSValue d_gpu_internal_error(JSContext *ctx, JSValueConst new_target, int argc, JSValueConst *argv);
JSValue d_gpu_pipeline_error(JSContext *ctx, JSValueConst new_target, int argc, JSValueConst *argv);
JSValue d_gpu_error_event_construct(JSContext *ctx, JSValueConst new_target, int argc, JSValueConst *argv);
JSValue d_gpu_error_event_member(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv, int magic,
                                 JSValue *data);
/* Whether `value` is a GPUError of any realm. */
bool d_gpu_error_is(JSValueConst value);
/* NOTIFICATIONS, WHERE THE ANSWER IS NO (notification.c). The interface's
 * bodies, by magic: what each attribute reads, by its index in the object's
 * record, then close(); and the statics. */
enum {
    D_NOTE_TITLE, D_NOTE_DIR, D_NOTE_LANG, D_NOTE_BODY, D_NOTE_TAG, D_NOTE_ICON, D_NOTE_BADGE, D_NOTE_IMAGE,
    D_NOTE_VIBRATE, D_NOTE_TIMESTAMP, D_NOTE_RENOTIFY, D_NOTE_SILENT, D_NOTE_INTERACTION, D_NOTE_DATA,
    D_NOTE_ACTIONS, D_NOTE_VALUES,
    D_NOTE_CLOSE = D_NOTE_VALUES
};
enum { D_NOTE_PERMISSION, D_NOTE_MAX_ACTIONS, D_NOTE_REQUEST };
JSValue d_notification_construct(JSContext *ctx, JSValueConst new_target, int argc, JSValueConst *argv);
JSValue d_notification_member(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv, int magic,
                              JSValue *data);
JSValue d_notification_static(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv, int magic,
                              JSValue *data);
/* The Modern Web's row: the class; the name is the family's. */
int d_notification_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global);
/* ARGUMENTS CONVERTED IN CHROME'S WORDS (dictionary.c).
 * A constructor's TypeError: under the V8 dialect with Blink's prefix,
 * otherwise the reason alone. */
JSValue d_failed_construct(JSContext *ctx, const char *interface, const char *reason);
/* What a value is converted for, as the start of a refusal: the operation
 * `op` of `interface`, or its constructor with no `op`; `dictionary`, the
 * type whose members are read; and, for a dictionary inside another's
 * member, `within`, the words that name that member (NULL for none). */
typedef struct {
    const char *op, *interface, *dictionary, *within;
} DAsked;
/* Each refusal throws a TypeError and answers JS_EXCEPTION: the reason
 * alone; the reason one member gives; a value that is no dictionary; too
 * few arguments. */
JSValue d_asked_refused(JSContext *ctx, const DAsked *asked, const char *reason);
JSValue d_asked_member_refused(JSContext *ctx, const DAsked *asked, const char *member, const char *why);
JSValue d_asked_not_of_type(JSContext *ctx, const DAsked *asked);
JSValue d_asked_too_few(JSContext *ctx, const DAsked *asked, int needed, int argc);
/* A dictionary member of an enum type, `value` taken: which of `words`
 * (ending in NULL) it is, or -1 with the refusal pending. */
int d_asked_enum(JSContext *ctx, const DAsked *asked, const char *member, const char *type,
                 const char *const *words, JSValue value);
/* A member no answer depends on, read and converted as its type is, because
 * a page can see both: a boolean (`type` NULL), or an enum's word. -1 with
 * an exception pending. */
int d_asked_read(JSContext *ctx, const DAsked *asked, JSValueConst dictionary, const char *member,
                 const char *type, const char *const *words);
/* getContext('webgpu') on the canvas `e` records: its options read, then
 * the canvas's GPUCanvasContext, made at the first ask, or null for a
 * canvas with a 2D context (a new reference). */
JSValue d_gpu_canvas_context(os64_dom_t *dom, JSContext *ctx, DValue *e, JSValueConst options);
/* The Modern Web's row: the classes, and navigator.gpu where the realm is
 * a secure context. */
int d_webgpu_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global);
/* TRUSTED TYPES (trusted_types.c, TRUSTED_TYPES.md). A trusted value's
 * kind; a member's magic, its D_TRUSTED_M_* with, for a value's members,
 * its kind shifted by D_TRUSTED_KIND_SHIFT. */
typedef enum { D_TRUSTED_HTML, D_TRUSTED_SCRIPT, D_TRUSTED_SCRIPT_URL } DTrustedKind;
#define D_TRUSTED_KIND_SHIFT 8
enum {
    D_TRUSTED_M_TO_JSON, D_TRUSTED_M_TO_STRING, D_TRUSTED_M_NAME, D_TRUSTED_M_CREATE_HTML, D_TRUSTED_M_CREATE_SCRIPT,
    D_TRUSTED_M_CREATE_SCRIPT_URL, D_TRUSTED_M_CREATE_PARSER_OPTIONS, D_TRUSTED_M_EMPTY_HTML,
    D_TRUSTED_M_EMPTY_SCRIPT, D_TRUSTED_M_DEFAULT_POLICY, D_TRUSTED_M_CREATE_POLICY, D_TRUSTED_M_GET_ATTRIBUTE_TYPE,
    D_TRUSTED_M_GET_PROPERTY_TYPE, D_TRUSTED_M_GET_TYPE_MAPPING, D_TRUSTED_M_IS_HTML, D_TRUSTED_M_IS_SCRIPT,
    D_TRUSTED_M_IS_SCRIPT_URL
};
JSValue d_trusted_member(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv, int magic, JSValue *data);
/* The Modern Web's row: the `trustedTypes` getter and the engine's eval
 * hook. */
int d_trusted_types_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global);
/* A SINK: Chrome's name for it, which the default policy is called with and
 * a violation's sample leads with; the member a refusal's TypeError names,
 * and how it was used; and the values it takes as "" (WebIDL's
 * LegacyNullToEmptyString, and a nullable string's undefined). */
typedef enum { D_SINK_SET, D_SINK_CALL, D_SINK_CONSTRUCT } DSinkVerb;
typedef enum { D_EMPTY_NONE, D_EMPTY_NULL, D_EMPTY_NULLISH } DSinkEmpty;
typedef struct {
    const char *name, *interface, *member;
    DSinkVerb verb;
    DSinkEmpty empty;
} DTrustedSink;
#define D_SINK_OF(interface, member, verb, empty) \
    (&(const DTrustedSink){interface " " member, interface, member, verb, empty})
/* Whether a sink of the document `judge` shows asks anything: a policy of
 * its list requires, or its window once had one that did
 * (os64_dom_t's trusted_asks). A binding with no Trusted Types interface,
 * one Modern Web is off for, asks nothing. */
static inline bool d_trusted_asks(const os64_dom_t *judge)
{
    return judge->trusted_asks && judge->eval_error_ctor != NULL;
}
/* `list`, a hold, is the list of the document `dom` shows from here: what
 * was there is the caller's. */
static inline void d_policies_take(os64_dom_t *dom, way_csp_list_t *list)
{
    dom->policies = list;
    dom->trusted_asks = dom->trusted_asks || way_csp_requires(list);
}
/* A sink's value (TRUSTED_TYPES.md §§ 3.1, 5.5), a new reference. A trusted
 * value of `kind` gives its kept text, never through its toString. Anything
 * else is converted here, null and undefined by the sink's own words, and
 * then judged: what is answered is the string to use, or JS_EXCEPTION. The
 * document that decides (§ 5.6) is `node`'s, or `dom`'s window's with no
 * node, read after the conversion, which runs the page's code. `sink` NULL
 * is a member whose type takes a trusted value and which is no sink: nothing
 * is converted or asked, and `node` is not read. */
JSValue d_trusted_text(os64_dom_t *dom, const os64_html_node_t *node, JSContext *ctx, JSValueConst value,
                       DTrustedKind kind, const DTrustedSink *sink);
/* The same, then converted by d_string, the string `dom`'s: false with an
 * exception pending. */
bool d_trusted_string(os64_dom_t *dom, const os64_html_node_t *node, JSContext *ctx, JSValueConst value,
                      DTrustedKind kind, const DTrustedSink *sink, DString *out);
/* The conversion alone, for a member that converts another argument before
 * the check (d_trusted_check): the string, a new reference, or JS_EXCEPTION,
 * and whether it was a trusted value of `kind`, which is not judged. `sink`
 * NULL has no word for null or undefined. */
JSValue d_trusted_input(JSContext *ctx, JSValueConst value, DTrustedKind kind, const DTrustedSink *sink, bool *trusted);
/* The check alone (trusted_check.c), for a string already converted, which
 * it takes: the string to use, or JS_EXCEPTION. JS_EXCEPTION passes. */
JSValue d_trusted_check(os64_dom_t *judge, JSContext *ctx, JSValue text, DTrustedKind kind, const DTrustedSink *sink);
/* The markup of an HTML fragment sink, argv[0], and its parser options
 * (TRUSTED_TYPES.md § 5.7): converted in WebIDL's order, the options judged,
 * then the markup, by the document d_trusted_text says. `*options` goes in
 * as the member has them and comes out as the parse is to have them. False
 * with an exception pending. */
bool d_trusted_markup(os64_dom_t *dom, const os64_html_node_t *node, JSContext *ctx, const DTrustedSink *sink,
                      int argc, JSValueConst *argv, DHtmlOptions *options, DString *out);
/* The same for `value`, given to a member that parses it as `node`'s
 * markup and reads no options: in a document that is no HTML document the
 * default policy is asked about the markup and never for options, as in
 * Chrome (`chrome_hand_documents.txt`), and `*options` is left alone. */
bool d_trusted_fragment(os64_dom_t *dom, const os64_html_node_t *node, JSContext *ctx, const DTrustedSink *sink,
                        JSValueConst value, DHtmlOptions *options, DString *out);
/* Its two checks (trusted_check.c), where the document asks: `text` is taken. */
JSValue d_trusted_markup_check(os64_dom_t *judge, JSContext *ctx, JSValue text, bool trusted,
                               const DTrustedSink *sink, DHtmlOptions *options);
/* document.write's arguments as one string judged, or JS_UNDEFINED when they
 * are to be written as they are; JS_EXCEPTION. */
JSValue d_trusted_written(os64_dom_t *judge, JSContext *ctx, int argc, JSValueConst *argv, bool line);
/* What the default policy of `dom`'s window said of `text` for a sink
 * called `sink` (trusted_types.c): ANSWERED with the string in `*answer`,
 * THREW with the exception pending. */
typedef enum {
    D_DEFAULT_ANSWERED, D_DEFAULT_THREW, D_DEFAULT_NULL, D_DEFAULT_NO_CALLBACK, D_DEFAULT_NO_POLICY
} DTrustedDefault;
DTrustedDefault d_trusted_default(os64_dom_t *dom, JSContext *ctx, DTrustedKind kind, JSValueConst text,
                                  const char *sink, JSValue *answer);
/* The same of an HTML sink's parser options, given `run` as runScripts:
 * ANSWERED with what it answered in `*answer`, not yet read. */
DTrustedDefault d_trusted_default_options(os64_dom_t *dom, JSContext *ctx, bool run, const char *sink,
                                          JSValue *answer);
/* The check's steps 4 and 5 for a document that asks: TAKEN with the string
 * to use in `*answer`, REFUSED with its events queued and nothing thrown,
 * FAILED with an exception pending (the policy's, or the engine's). */
typedef enum { D_TRUSTED_TAKEN, D_TRUSTED_REFUSED, D_TRUSTED_FAILED } DTrustedVerdict;
DTrustedVerdict d_trusted_judge(os64_dom_t *judge, JSContext *ctx, JSValueConst text, DTrustedKind kind,
                                const char *sink, JSValue *answer, DTrustedDefault *how);
/* What `dom`'s policies say of a Trusted Types policy called `name`, taken
 * already or not; each that refuses it has raised its event. */
typedef enum { D_NAME_ADMITTED, D_NAME_TAKEN, D_NAME_REFUSED } DTrustedName;
DTrustedName d_trusted_name(os64_dom_t *dom, JSContext *ctx, const char *name, size_t length, bool taken);
const char *d_trusted_kind_name(DTrustedKind kind);
/* A change to the document, heard by its one listener (mutation.c): the
 * scripts whose text changed. */
void d_trusted_changed(os64_dom_t *dom, const os64_html_change_t *change);
/* The policies `meta`, in the document, adds if it is under the head and one
 * of Content-Security-Policy. `put` and `end` are d_frame_policies_note's. */
void d_csp_meta_heard(os64_dom_t *dom, const os64_html_node_t *meta, const os64_html_node_t *put,
                      const os64_html_node_t *end);
/* What the document's metas say of its policies (meta_policies.c): those it
 * had before its binding listened, and what a change says. */
void d_metas_first(os64_dom_t *dom);
void d_metas_changed(os64_dom_t *dom, const os64_html_change_t *change);
/* The scripts of a tree a script made or cloned: d_members_made's mark, and
 * no text any sink gave them. */
void d_script_made(os64_dom_t *dom, const os64_html_node_t *made);
/* A script's own `text`, `textContent` or `innerText` being set to `text`,
 * borrowed until the end; nothing for a node that is no script. */
typedef struct DScriptGiven {
    const struct DScriptGiven *before;
    const os64_html_node_t *script;
    const char *text;
    size_t length;
} DScriptGiven;
void d_script_give(os64_dom_t *dom, DScriptGiven *given, const os64_html_node_t *node, const DString *text);
void d_script_given_end(os64_dom_t *dom, const DScriptGiven *given);
/* Whether `script`, about to be prepared in `dom`'s document, may run: 1,
 * and `*text` NULL for its child text or an os64_malloc'd one a default
 * policy answered; 0, refused and heard; -1 with an exception nothing may
 * catch pending. */
int d_script_judged(os64_dom_t *dom, const os64_html_node_t *script, char **text, size_t *length);
typedef struct DScriptPrepared {
    const struct DScriptPrepared *before;
    const os64_html_node_t *script;
    const char *text;
    size_t length;
} DScriptPrepared;
void d_script_text_started(os64_dom_t *dom, const os64_html_node_t *script);
void d_script_text_drain(os64_dom_t *dom);
/* The engine's question before a string is compiled (libjs patch 0072), for
 * every binding of a runtime. */
int d_trusted_compile(JSContext *ctx, JSValueConst source, int kind, JS_BOOL trusted, void *opaque);
/* Whether `value` is a trusted value of `kind`. */
bool d_trusted_is(JSValueConst value, DTrustedKind kind);
/* Whether `value` is a TrustedHTMLParserOptions of any realm, and in `*run`
 * (NULL: not wanted) the `runScripts` it holds. No property of it is read:
 * its dictionary was, when a policy made it (trusted_types.c,
 * createParserOptions). */
bool d_trusted_parser_options(JSValueConst value, bool *run);
/* A TypeError from member `op` of `interface`: under the V8 dialect with
 * Blink's prefix, otherwise the reason alone. */
JSValue d_failed_to(JSContext *ctx, const char *op, const char *interface, const char *reason);
/* An attribute's value from setAttribute or setAttributeNS (or an Attr's
 * string, for the verbs that set one): a trusted value of any kind gives
 * its kept text, anything else is converted. Where the element's document,
 * read after that, asks, the type table says whether the attribute is a sink
 * and of what, and the answer is d_trusted_text's. `by` names the member;
 * its own `name` is not read, since the attribute says the sink's. */
JSValue d_trusted_attribute_text(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *element,
                                 const char *attr_ns, const char *name, JSValueConst value, const DTrustedSink *by);
uint32_t d_data_transfer_file_count(JSValueConst owner);
JSValue d_data_transfer_file(JSContext *ctx, JSValueConst owner, uint32_t index);
/* The index'th item of `owner`'s store as the store holds it, for the DOM
 * host: its kind, its type as kept (`type_length` bytes, the store's own)
 * and a new reference to its string or File, or undefined past the end.
 * No script getter reads an item's string as it is kept: getData
 * normalizes the format it is given, and getAsString answers in a task. */
JSValue d_data_transfer_entry(JSContext *ctx, JSValueConst owner, uint32_t index, bool *file, const char **type,
                              size_t *type_length);
/* A FormData as multipart/form-data (HTML § 4.10.21.8), its type naming
 * the boundary. -1 with an exception pending. */
int d_form_data_encode(os64_dom_t *dom, JSContext *ctx, JSValueConst form, DBytes *out);
/* A body read back as FormData (Fetch § 5.3 "formData"): multipart or
 * urlencoded by `type`; a TypeError for anything else. */
JSValue d_form_data_parse(os64_dom_t *dom, JSContext *ctx, const uint8_t *bytes, size_t length, const char *type);
/* Fetch § 5.2 "extract a body": a string, a BufferSource, a Blob, a
 * FormData or a URLSearchParams, as bytes and a type (NULL for a
 * BufferSource's none): a Blob's kept bytes referred to (out->kept), the
 * rest copied into the engine. 1 extracted, 0 not one of those, -1 with an
 * exception pending. */
int d_body_extract(os64_dom_t *dom, JSContext *ctx, JSValueConst value, DBytes *out, bool *has_type);
/* The requests out (fetch.c, xhr.c): each a token the host's answer names,
 * the host's id for cancel, and what waits on it. `answer` takes a whole
 * answer, or a streamed one's head (`headed` is set before it is called);
 * a request whose head came stays out for its body, which `part` takes a
 * piece at a time (`bytes`), then at its end (`bytes` NULL, `ok` false for
 * a network error part way). Either may end the request, and may run page
 * code that ends it, so a caller looks it up again by its token. */
typedef void (*DAnswer)(os64_dom_t *dom, JSContext *ctx, DRequest *request, const os64_dom_response_t *response,
                        os64_js_outcome_t *outcome);
typedef void (*DPart)(os64_dom_t *dom, JSContext *ctx, DRequest *request, const uint8_t *bytes, size_t length,
                      bool ok, os64_js_outcome_t *outcome);
struct DRequest {
    DRequest *next;
    uint32_t token;
    uint64_t id;
    DAnswer answer;
    DPart part;
    os64_dom_network_t network; /* original producer, valid until this request ends */
    void (*depart)(os64_dom_t *, DRequest *); /* native bookkeeping, no author callbacks */
    bool headed;                /* its head came: the body is under way */
    bool asked;                 /* the host has been asked for more and has not answered */
    bool cut;                   /* given up by a keep, its failure queued (d_requests_cut) */
    bool outlives;              /* its page's end leaves it with its producer and does not cancel it */
    JSValue held[3];            /* C-held: the registry's fourth list, drain releases them */
};
/* A request given to the host, which answers through `answer`: the owner's
 * door's answer, the request in `*started` on LIVE (on THROWN the host's
 * refusal or the quota is the exception pending). */
d_owner_t d_request_start(os64_dom_t *dom, JSContext *ctx, const os64_dom_request_t *request, DAnswer answer,
                          DRequest **started);
DRequest *d_request_find(os64_dom_t *dom, uint32_t token);
/* Forgets a request: cancels it with the host when it is still out
 * (`cancel`; one that outlives its page is left there instead when the
 * page is what ended), releases what it held and frees it. */
void d_request_end(os64_dom_t *dom, DRequest *request, bool cancel);
/* A KEPT WINDOW'S REQUESTS (window_keep.inc): each request out is cancelled
 * with its producer (one that outlives its document is left with it),
 * whose answers for it are discarded from then on, and
 * its failure is queued on `reserved[i]` (d_message_reserve), in the order
 * the requests were made, to come in a task of its own through the door a
 * producer's network error comes through. *used says how many of `count`
 * were taken; false, with nothing done, when the requests outnumber them. */
bool d_requests_cut(os64_dom_t *dom, DMessage **reserved, size_t count, size_t *used);
/* Asks the host for the next bytes of a headed request's body, unless it
 * has been asked already (the network's `more`). */
void d_request_more(os64_dom_t *dom, DRequest *request);
void d_fetch_drain(os64_dom_t *dom);
void d_fetch_free(os64_dom_t *dom);
/* WebIDL's ByteString (fetch.c): a string whose every code unit is a byte,
 * as those bytes (js_malloc'd, NUL-terminated); false with a TypeError for
 * any other. d_byte_text is the way back (isomorphic decode). */
bool d_byte_string(JSContext *ctx, JSValueConst value, char **out, size_t *length);
JSValue d_byte_text(JSContext *ctx, const char *bytes, size_t length);
bool d_same_nocase(const char *a, size_t alen, const char *b, size_t blen);
/* The steps a header list's work took (fetch.c, xhr.c): each line read
 * from a server's block, each entry placed by a sort's pass, each value
 * joined. Not synchronized: a count for the DOM host to hold the work a
 * page or a server can size to its bound, as d_storage_steps is. */
extern uint64_t d_request_steps;
/* An iterator prototype's `next` (fetch.c), writable, enumerable and
 * configurable, as WebIDL's iterator prototype object defines it. */
int d_iterator_next(os64_dom_t *dom, JSContext *ctx, JSValueConst prototype, JSCFunctionData *fn, int magic);
/* What a `next` answers, `value` taken, an exception among them passed on
 * (blob.c). */
JSValue d_iterator_result(JSContext *ctx, JSValue value, bool done);
/* A header block (way/origin.h's shape) as a Headers object with `guard`. */
JSValue d_headers_from_block(os64_dom_t *dom, JSContext *ctx, const char *block, size_t length, int guard);
/* THE STREAMS STANDARD (streams.c over streams.js; STREAMS.md).
 * d_streams_install makes the realm's door; every d_stream_* verb asks it.
 * A realm without one (the modern switch off) has no streams: each verb
 * throws a TypeError, where d_stream_is answers 0. */
int d_streams_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global);
/* The length of the compiled streams.js the process keeps for its realms,
 * 0 until a realm kept it, and 0 for good when it outgrew the cache (each
 * realm then compiles it). */
size_t d_streams_bytecode_kept(void);
/* A ReadableStream over a copy of `bytes`: one Uint8Array chunk, handed
 * over at the first read, and closed behind it; closed from its creation
 * when `length` is 0. */
JSValue d_stream_new(os64_dom_t *dom, JSContext *ctx, const uint8_t *bytes, size_t length);
/* Whether `value` is a genuine ReadableStream in this cluster: 1, 0, or -1 with the
 * exception pending. */
int d_stream_is(os64_dom_t *dom, JSContext *ctx, JSValueConst value);
/* A stream's state, as a body asks it: 1 yes, 0 no, -1 an exception.
 * Readable is what d_stream_error errors. */
int d_stream_locked(os64_dom_t *dom, JSContext *ctx, JSValueConst stream);
int d_stream_disturbed(os64_dom_t *dom, JSContext *ctx, JSValueConst stream);
int d_stream_readable(os64_dom_t *dom, JSContext *ctx, JSValueConst stream);
/* The stream of a body read whole before its stream was made: closed and
 * disturbed, and locked when `locked` (the read kept its reader). */
JSValue d_stream_spent(os64_dom_t *dom, JSContext *ctx, bool locked);
/* The stream locked and disturbed for good: a body taken whole by a
 * Request made from its own, or one a body method read after an abort had
 * errored it. 0, or -1. */
int d_stream_take(os64_dom_t *dom, JSContext *ctx, JSValueConst stream);
/* Fetch's "fully read", then `convert` called with one Uint8Array of every
 * chunk: a promise of what it returns. The stream stays locked for good; a
 * chunk that is no Uint8Array rejects it with a TypeError. */
JSValue d_stream_read_all_then(os64_dom_t *dom, JSContext *ctx, JSValueConst stream, JSValueConst convert);
/* Fetch's "tee": out[0] and out[1] (taken by the caller), the second's
 * chunks copies. 0, or -1 with the exception pending. */
int d_stream_tee(os64_dom_t *dom, JSContext *ctx, JSValueConst stream, JSValue out[2]);
/* A readable stream errored with `reason` (the Response's abort steps); a
 * stream already closed or errored is left alone. 0, or -1. */
int d_stream_error(os64_dom_t *dom, JSContext *ctx, JSValueConst stream, JSValueConst reason);
/* A body the host delivers as it arrives (a streamed answer): a byte
 * stream whose pull calls `want` and whose cancel calls `cancel`, each with
 * no arguments; d_stream_enqueue gives it its bytes, d_stream_close or
 * d_stream_error its end. */
JSValue d_stream_from_host(os64_dom_t *dom, JSContext *ctx, JSValueConst want, JSValueConst cancel);
/* A copy of `bytes` (length not 0) queued on such a stream: 1, 0 when the
 * stream takes no more (cancelled, errored or closed), -1 with the
 * exception pending. */
int d_stream_enqueue(os64_dom_t *dom, JSContext *ctx, JSValueConst stream, const uint8_t *bytes, size_t length);
/* Such a stream closed, its queue still readable; a pending BYOB read
 * holding part of an element errors it instead (streams.js doorClose).
 * 0, or -1. */
int d_stream_close(os64_dom_t *dom, JSContext *ctx, JSValueConst stream);
/* A promise settled with `value` (taken), or rejected with the pending
 * exception when `value` is JS_EXCEPTION (blob.c). */
JSValue d_promise_settled(JSContext *ctx, JSValue value);
/* The Encoding Standard's decode of a whole body (encoding.c, TextDecoder's
 * decoders): `label` as TextDecoder reads one, UTF-8 when it is NULL or
 * names nothing this browser decodes; a BOM of the encoding taken off, an
 * invalid sequence U+FFFD. Engine memory. d_utf8_decode is UTF-8 decode. */
JSValue d_text_decode(JSContext *ctx, const char *label, const uint8_t *bytes, size_t length);
/* Whether `label` names an encoding d_text_decode decodes (else it decodes
 * UTF-8). */
bool d_text_decodes(const char *label);
JSValue d_utf8_decode(JSContext *ctx, const uint8_t *bytes, size_t length);
/* "UTF-8 decode without BOM": a leading U+FEFF is text, not a mark (what
 * the urlencoded parser decodes names and values with). */
JSValue d_utf8_decode_without_bom(JSContext *ctx, const uint8_t *bytes, size_t length);
/* url.c: `input` parsed as a URL against the document's base URL (its
 * <base href> as the tree stands), by the API's parser: a query is UTF-8
 * whatever the document's encoding. 1 with the address (d_alloc'd, the
 * caller frees it), 0 for one that does not parse, -1 with an exception
 * pending. */
int d_url_parse(os64_dom_t *dom, JSContext *ctx, JSValueConst input, char **out);
/* ── P1-Da: the document's state reads (document.c), CustomEvent
 * (event.c). LIBDOM.md § P1-Da's rows is the record. ── */
int d_document_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global);
int d_custom_event_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global);
/* Event.prototype.composedPath (event.c). */
int d_event_path_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global);
/* ── The node row (0f's P1a and after; INTERFACES_FORMS.md): Node's
 * getRootNode, baseURI and normalize, Text's own members and Element's
 * names (mixin.c), and Attr's answers to Node's three beside them, and to
 * the members table's namespace lookups on Node (attr.c), whose shadow
 * covers Node.prototype whole. ── */
int d_nodes_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global);
int d_attr_nodes_install(os64_dom_t *dom, JSContext *ctx);
/* Node's `baseURI` for a node of a document (mixin.c): that document's base
 * URL, about:blank for one with no window. */
JSValue d_base_uri(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *node);
/* The select's, option's and optgroup's members, HTMLOptionsCollection's
 * prototype and the Option factory (options.c). */
int d_options_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global);
/* The text controls' selection members and the window's Selection
 * (selection.c, 0f's P2 core). */
int d_selection_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global);
DValue *d_selection_fresh(os64_dom_t *dom, JSContext *ctx);
/* `len` bytes of UTF-8 in UTF-16 code units, the unit a script counts a
 * string's length in (selection.c). */
uint32_t d_utf16_length(const char *text, size_t len);
/* The controls' reflections and state: input's, textarea's, select's and
 * button's (controls.c, 0f's P3a). */
int d_controls_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global);
/* An element's child text content (DOM § 4.4): its Text children's data,
 * in order (controls.c). */
JSValue d_child_text(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *node);
/* The element kinds whose members are reflections, and a title's text and
 * a body's window-reflecting handlers (elements.c, 0f's P6a). */
int d_elements_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global);
/* THE MEMBERS OTHER BROWSERS HAVE (members.c, MEMBERS.md § One table):
 * the Modern Web row that puts the table's members on their interfaces'
 * prototypes. The hooks its slots need: d_members_attr_changed, from
 * libdom's one door for attributes (attr.c) after an attribute in no
 * namespace, `name`, is set or removed, which returns a nonce, an async
 * attribute or an aria element reflection to following its attribute, and
 * prepares a waiting script given a `src` (d_script_filled: the host is
 * told, and no script runs inside); d_members_made, for an element
 * or subtree libdom makes at a script's asking, since HTML gives every
 * script so made FORCE ASYNC, where the parser makes its own without, and
 * a script a fragment's markup ended inside of ALREADY STARTED;
 * d_members_cloned, after a clone, which carries each nonce slot a script
 * set from `from`'s tree to `to`'s (the two have one shape, what
 * d_clone_walk_next visits). */
int d_members_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global);
/* A row's place that is no node kind's prototype: MouseEvent's (with the
 * UI event row) and ShadowRoot's (with shadow trees). */
enum { D_PLACE_MOUSE_EVENT = D_PROTO_COUNT, D_PLACE_SHADOW_ROOT };
/* The behaviour of a members.c row of the state or method form, a family
 * file's: called after the row's brand check, with the receiver's own
 * binding, `node` the receiver (NULL at a place no node is), `magic` the
 * row's own with D_SET for a set, and the call's arguments. */
typedef JSValue DMemberFamily(os64_dom_t *dom, JSContext *ctx, JSValueConst self, const os64_html_node_t *node,
                              int magic, int argc, JSValueConst *argv);
/* Element's scrollIntoView, view.c's (members.c's F_VIEW rows), by magic. */
enum { D_VIEW_SCROLL_INTO_VIEW };
DMemberFamily d_view_member;
/* Element's checkVisibility, content.c's (members.c's F_VISIBILITY row). */
DMemberFamily d_visibility_member;
/* HTMLImageElement's decode, canvas_image.c's (members.c's F_IMAGE row). */
DMemberFamily d_image_decode_member;
/* setHTMLUnsafe, getHTML and the HTMLUnsafe partials, content.c's
 * (members.c's F_HTML rows), by magic. */
enum { D_HTML_SET, D_HTML_GET, D_HTML_APPEND, D_HTML_PREPEND, D_HTML_BEFORE, D_HTML_AFTER, D_HTML_REPLACE_WITH };
DMemberFamily d_html_member;
void d_members_attr_changed(os64_dom_t *dom, const os64_html_node_t *node, const char *name);
void d_members_made(const os64_html_node_t *made);
int d_members_cloned(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *from, const os64_html_node_t *to);
/* The tables' tree verbs and collections, and a map's areas (tables.c,
 * 0f's P6b). */
int d_tables_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global);
/* Node's comparisons, isSameNode, isEqualNode and compareDocumentPosition,
 * on Node's prototype and Attr's (compare.c). */
int d_compare_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global);
/* elementFromPoint and elementsFromPoint (hit.c), on Document's prototype
 * and, with shadow trees, ShadowRoot's. */
int d_hit_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global);
/* The plain tree (compare.c): a node's root by ->parent; whether `ancestor`
 * is a proper ancestor of `node`; whether `a` comes before `b`, two
 * different nodes of one tree, in tree order. */
const os64_html_node_t *d_tree_root(const os64_html_node_t *node);
bool d_tree_ancestor(const os64_html_node_t *ancestor, const os64_html_node_t *node);
bool d_tree_precedes(const os64_html_node_t *a, const os64_html_node_t *b);
/* DOM Range (RANGE.md § 5-§ 6, range.c): AbstractRange, Range, StaticRange
 * and Document's createRange, which d_modern_install puts on with
 * options.ranges; the names it puts on window, by index, NULL past the
 * last. Dead records are swept at the top of the binding's tree changes
 * (d_insert, d_remove, d_replace) and at the next creation; d_ranges_free
 * releases the rest, before the document goes. */
int d_ranges_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global);
/* A kept window's new Selection's range holder (window_keep.inc): made
 * beforehand, retained (*out NULL with no ranges or no Selection; -1 on no
 * memory, with an exception pending), then swapped in, which starts the
 * direction over and answers the old holder for the caller to let go. */
int d_ranges_holder_fresh(os64_dom_t *dom, JSContext *ctx, DValue **out);
DValue *d_ranges_holder_swap(os64_dom_t *dom, DValue *fresh);
const char *d_ranges_name(size_t index);
/* The context a fragment parse takes when it has no element of its own to
 * take (insertAdjacentHTML, createContextualFragment; mixin.c). NULL with
 * `*status` saying why. */
const os64_html_node_t *d_body_context(os64_dom_t *dom, int64_t *status);
/* The context a fragment parse takes for `element` (mixin.c): the element,
 * or d_body_context's body for one in no namespace or another one. */
const os64_html_node_t *d_fragment_context(os64_dom_t *dom, const os64_html_node_t *element, int64_t *status);
void d_ranges_sweep(os64_dom_t *dom);
/* The live ranges' boundary wrappers re-taken where libhtml moved a point
 * (after each tree change), and every range's let go (drain). */
void d_ranges_follow(os64_dom_t *dom);
void d_ranges_drain(os64_dom_t *dom);
void d_ranges_free(os64_dom_t *dom);
/* A label's labeled control (HTML § 4.10.4): the labelable element its
 * `for` names, when the first element of its tree with that ID is one;
 * without `for`, its first labelable descendant. NULL for none, or for a
 * node that is not an HTML label. */
const os64_html_node_t *d_label_control(const os64_html_node_t *label);
/* A labelable element's labels (controls.c's `labels`): a live NodeList,
 * made once, of the labels in its tree whose labeled control it is
 * (collection.c). */
JSValue d_labels(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *control);
/* A form's controls named `name` (collection.c): with the modern switch
 * on, its live RadioNodeList of that name, made once; with it off, a new
 * collection of them. */
JSValue d_radio_list(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *form, const char *name);
/* HTMLFormControlsCollection and RadioNodeList (collection.c, 0f's P3b). */
int d_form_collections_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global);
/* A document's styleSheets (collection.c): its live StyleSheetList, made
 * once. */
JSValue d_style_sheets(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *document);
/* StyleSheetList's prototype and interface (collection.c). */
int d_sheet_list_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global);
/* A `style` or `link`'s CSSStyleSheet (sheets.c): the one its record keeps,
 * or a new one made in the record's binding and realm when it keeps none
 * (never yet, or the last Detached, rules.c). The caller has seen that the
 * node names a sheet now. */
JSValue d_sheet(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *node);
/* document.styleSheets, StyleSheet, CSSStyleSheet and LinkStyle's `sheet`
 * (sheets.c): one row of the Modern Web table. */
int d_sheets_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global);
/* Constructed sheets and adoption (adopted.c, SHADOW_DOM.md § 12 D4b):
 * CSSStyleSheet's constructor, replace and replaceSync, and both
 * adoptedStyleSheets, installed with the shadow surface. `d_sheet_constructed`
 * answers a constructed sheet's members sheets.c asks about, true when
 * `entry` is one. `d_adopted_free` lets go of an entry's records at
 * teardown. */
int d_adopted_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global, JSValueConst sheet_prototype,
                      JSValueConst root_prototype);
JSValue d_sheet_constructor(JSContext *ctx, JSValueConst new_target, int argc, JSValueConst *argv);
/* CSSStyleSheet's class (sheets.c), whose opaque is the sheet's entry. */
JSClassID d_sheet_class(void);
bool d_sheet_constructed(const DValue *entry);
void d_adopted_free(os64_dom_t *dom, DValue *entry);
/* A constructed sheet's text as replace last gave it (its length, key and
 * generation through any pointer that is not NULL), and its generation
 * moved for a change of its rules (adopted.c). */
const char *d_sheet_text(const DValue *entry, size_t *length, uint64_t *key, uint64_t *generation);
void d_sheet_text_changed(DValue *entry);
/* A constructed sheet's constructor document (CSSOM): the window's
 * document when the sheet was made, held for the sheet's life. */
const os64_html_node_t *d_sheet_document(const DValue *entry);
/* Every root adopting the constructed sheet `entry` touched, in every
 * member of the cluster (adopted.c), as d_sheet_root_touch touches. */
void d_adopters_touch(os64_dom_t *dom, const DValue *entry);
/* `root` touched (os64_html_touch) when it is a root a host reads: its
 * owning binding's document node, or a shadow root its host connects to it
 * (d_in_window_tree). A made document's roots are not touched. */
void d_sheet_root_touch(os64_dom_t *dom, const os64_html_node_t *root);
/* A STYLE SHEET'S RULES (rules.c, SHEET_RULES.md § 5): cssRules,
 * insertRule, deleteRule, CSSRuleList and the rule interfaces, one row of
 * the Modern Web table after the sheets row.
 * - d_sheet_rules_make: a new element sheet's records, keyed for the host,
 *   read with its document's reading; NULL when they cannot be made.
 * - d_sheet_owned_room / d_sheet_own: room on `owner`'s owned list, then
 *   the sheet put there and its element marked; `owner` is the binding
 *   whose listener hears the element.
 * - d_sheet_detached: whether the sheet's element's sheet was made again.
 * - d_sheet_disabled / d_sheet_set_disabled: the sheet's disabled flag,
 *   and setting it: 0, or -1 with an exception pending and the flag as it
 *   was; the trees the sheet styles are touched when it moved.
 * - d_sheet_rules_reset: replace and replaceSync's: every rule out.
 * - d_sheet_rules_joined: false when no script changed the sheet's rules;
 *   true when one did, with their texts joined for the host, or NULL and
 *   0 when they cannot be joined (never the text it had before).
 * - d_link_changed: the listener's, for os64_dom_link_enabled.
 * - d_sheet_class_mark: CSSStyleSheet's class mark.
 * - d_rule_*: a style rule's declarations as rule.style's store (style.c)
 *   reads and writes them, the reading it is read with, and the rule's
 *   wrapper (parentRule).
 * - d_rules_drain, d_sheet_rules_free, d_rules_free_all: teardown, at
 *   drain, for each entry, and after every entry. */
int d_rules_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global);
struct DSheetRules *d_sheet_rules_make(os64_dom_t *dom, const os64_html_node_t *node);
bool d_sheet_owned_room(os64_dom_t *owner);
void d_sheet_own(os64_dom_t *owner, DValue *sheet, const os64_html_node_t *node);
bool d_sheet_detached(const DValue *sheet);
bool d_sheet_disabled(const DValue *sheet);
int d_sheet_set_disabled(JSContext *ctx, DValue *sheet, bool disabled);
void d_sheet_rules_reset(os64_dom_t *dom, DValue *sheet);
bool d_sheet_rules_joined(DValue *sheet, const char **text, size_t *len);
void d_link_changed(os64_dom_t *dom, const os64_html_change_t *change);
void d_sheet_class_mark(JSRuntime *rt, JSValueConst value, JS_MarkFunc *mark);
void d_rule_declarations(const struct DRule *rule, const char **text, size_t *len);
bool d_rule_quirks(const struct DRule *rule);
int d_rule_set_declarations(os64_dom_t *dom, JSContext *ctx, struct DRule *rule, const char *text, size_t len);
JSValue d_rule_parent(JSContext *ctx, const struct DRule *rule);
void d_rules_drain(os64_dom_t *dom);
void d_sheet_rules_free(os64_dom_t *dom, DValue *entry);
void d_rules_free_all(os64_dom_t *dom);
/* The CSS namespace (css.c): CSS.escape and CSS.supports; one row of the
 * Modern Web table. */
int d_css_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global);
/* A form's constraint validation (HTML § 4.10.20.2, validity.c): every
 * invalid control it owns gets an `invalid` event, and when `report` the
 * first whose event nobody cancelled is reported to the person. 1 valid,
 * 0 invalid, -1 with an exception pending. With the modern switch off a
 * form is valid here, and the model's own judge (libpage) is the only one. */
int d_form_validate(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *form, bool report);
/* ValidityState, the controls' constraint validation members and the
 * form's, and oninvalid (validity.c): one row of the Modern Web table. */
int d_validity_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global);
/* The form's, label's, fieldset's, legend's and output's own members
 * (forms.c, 0f's P3b). */
int d_forms_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global);
/* What a DOMTokenList is over: `class` (a classList), `rel` (a relList),
 * `for` (an output's htmlFor), `sandbox` (an iframe's sandbox), `part`
 * (an element's part). */
enum { D_TOKENS_CLASS, D_TOKENS_REL, D_TOKENS_FOR, D_TOKENS_SANDBOX, D_TOKENS_PART };
/* An element's part (mixin.c): a DOMTokenList over `part`, made once, with
 * no supported tokens. */
JSValue d_part_list(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *node);
/* An output's htmlFor (mixin.c): a DOMTokenList over `for`, made once. */
JSValue d_for_list(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *node);
/* An iframe's sandbox (mixin.c): a DOMTokenList over `sandbox`, made once,
 * whose supports() answers HTML's sandboxing keywords. */
JSValue d_sandbox_list(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *node);
/* The referrer policy keywords a referrerPolicy reflection is limited to,
 * "" first, NULL-terminated (elements.c). */
extern const char *const d_referrer_policies[];
/* A form's relList and rel (mixin.c): installed on its prototype as a
 * link's are. */
int d_form_rel_install(os64_dom_t *dom, JSContext *ctx);
/* HTMLScriptElement.supports (importmap.c). */
int d_import_map_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global);
/* HTMLOptionsCollection's indexed setter (HTML § 2.6.2.2), for the
 * collection's exotic: null or undefined removes the option at `index`, an
 * option past the end is appended after empty options fill the gap, and
 * one within it replaces the option there. 0, or -1 with an exception. */
int d_options_set_index(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *select, uint32_t index,
                        JSValueConst value);
/* getRootNode's GetRootNodeOptions converted as WebIDL converts a
 * dictionary (a page's `composed` getter runs; anything but an object,
 * undefined or null is a TypeError), for both of its receivers: 1 when
 * `composed` is true, 0 when not, -1 with an exception. */
int d_root_options(JSContext *ctx, int argc, JSValueConst *argv);
/* The referrer copied out of the options at creation (core.c), and what
 * os64_dom_free lets go: the copy and the held running script. */
int d_document_setup(os64_dom_t *dom);
void d_document_free(os64_dom_t *dom);
/* document.body's setter (HTML § 3.1.4), every page's: `document` is the
 * receiver. */
JSValue d_body_set(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *document, JSValueConst value);
/* The document's readiness moves for a dispatch the host makes (the rule
 * is os64_dom_readiness_after's): moved, with readystatechange fired at
 * the document as one task when the Modern Web switch is on and anything
 * listens, its outcome in `outcome`. False when it did not move. */
bool d_readiness_moved(os64_dom_t *dom, const os64_html_node_t *node, const char *type,
                       os64_js_outcome_t *outcome);
/* ── P2b: clone, message, idle (clone.c, message.c, idle.c, and
 * MessageEvent in event.c). LIBDOM.md § P2b's rows is the record. ── */
/* HTML's StructuredSerializeWithTransfer, written by `dom`, the binding of
 * the realm serializing (a window's postMessage passes its method's, the
 * current realm's), through the intrinsics it took at setup, while `ctx` is
 * the context the call runs in, which may be another realm's: what throws
 * is thrown there and the writer's scratch is ctx's. An object is known by
 * its engine class, which every realm of a runtime shares, so a value of
 * another realm is written as what it is; the platform objects refused by
 * identity are `dom`'s own (DEBTS.md). The record, or NULL with the
 * exception pending (a DataCloneError, or what a getter or a conversion
 * threw). `transfer` is
 * the transfer list, each an object (d_clone_objects): its ArrayBuffers,
 * whose bytes the record copies, its ImageBitmaps, whose pixels it takes a
 * reference to, and its MessagePorts, which it holds. The caller detaches
 * the buffers, closes the bitmaps and ships the ports with d_clone_detach,
 * passing the same list, once the clone has succeeded whole
 * (structuredClone: once the copy is made; postMessage: once the message is
 * committed), so a refusal detaches, closes and ships none; d_clone_detach
 * cannot fail, and the record remembers which ports it shipped. */
DClone *d_clone_write(os64_dom_t *dom, JSContext *ctx, JSValueConst value, const JSValue *transfer,
                      size_t transfer_count);
void d_clone_detach(JSContext *ctx, DClone *clone, const JSValue *transfer, size_t transfer_count);
/* StructuredDeserializeWithTransfer into the realm of `ctx`, whose binding
 * is `dom`: the copy, or JS_EXCEPTION with the exception pending. The
 * record's bytes move into the buffers and blobs it makes, so a record is
 * read once. Each port the record holds has a new MessagePort made for it
 * in that realm, which the copy names, but entangled only by d_clone_land:
 * a caller that refuses after the read frees the record instead, and the
 * ports are given up (d_clone_free). */
JSValue d_clone_read(os64_dom_t *dom, JSContext *ctx, DClone *clone);
/* After a read: the ports made, in transfer-list order, as a new frozen
 * array (MessageEvent.ports), or JS_UNDEFINED for a record that holds no
 * port (the event then makes its empty one, as it always has);
 * JS_EXCEPTION with the exception pending. */
JSValue d_clone_ports(JSContext *ctx, DClone *clone);
/* After a read the caller will not refuse: each port's state (its partner
 * and its waiting messages) moves to the port made for it. Cannot fail. */
void d_clone_land(JSContext *ctx, DClone *clone);
/* The engine values a record holds that a collection must see when the
 * record is an object's: its ports, marked by the port whose pending list
 * holds the record. */
void d_clone_mark(JSRuntime *rt, const DClone *clone, JS_MarkFunc *mark);
/* A record's transfer slots, 0 when it holds no port, and the port a slot
 * owes: one this record shipped and has not landed (JS_UNDEFINED for a slot
 * that is no port's, for a port the post refused before shipping it, and
 * for one this record has landed). */
size_t d_clone_port_slots(const DClone *clone);
JSValueConst d_clone_port(const DClone *clone, size_t slot);
/* A port this record shipped has been handed on by its sender (to a lane,
 * lanes.inc, A PORT CROSSES A LINK): the record no longer gives it up. */
void d_clone_unsend(DClone *clone, size_t slot);
/* The record freed. A port this record shipped and never landed is given
 * up (d_port_give_up); one it did not ship (the post refused before it
 * committed) is released untouched. */
void d_clone_free(JSRuntime *rt, DClone *clone);
/* THE PACKED CLONE (clone_pack.c): a record as bytes another runtime can
 * read. A pack is at most D_CLONE_PACK_MAX bytes (a link's message is at
 * most 16 MiB and carries two origins beside it, WINDOW_OPEN.md § 5), holds
 * at most D_CLONE_PACK_ITEMS values, a CryptoKey counted as
 * D_CLONE_PACK_KEY_ITEMS of them, and D_CLONE_PACK_BIG_DIGITS digits of
 * BigInts beyond 64 bits, and its views past their buffers' bytes end at
 * most D_CLONE_PACK_MAX bytes in all: the receiver's cost is the record's
 * and the copy's, and these bound what a small pack can make it pay. */
#define D_CLONE_PACK_MAX (16u * 1024 * 1024 - 64 * 1024)
#define D_CLONE_PACK_ITEMS (1u << 20)
#define D_CLONE_PACK_KEY_ITEMS 8u
#define D_CLONE_PACK_BIG_DIGITS (1u << 20)
/* Which rule a pack broke (D_UNPACK_NONE: none, the receiving engine
 * threw), and the offset of the field that broke it. */
typedef enum {
    D_UNPACK_NONE,
    D_UNPACK_TOO_LONG,         /* past D_CLONE_PACK_MAX */
    D_UNPACK_HEADER,           /* not a pack */
    D_UNPACK_SHORT,            /* a field cut by the end */
    D_UNPACK_VARINT,           /* a number not spelled minimally in 32 bits */
    D_UNPACK_BOUND,            /* a count, a length or a size past its bound, or the
                                * views past their buffers' bytes ending past
                                * D_CLONE_PACK_MAX together */
    D_UNPACK_TAG,              /* a kind, a flag or a number spelled otherwise */
    D_UNPACK_TEXT,             /* text that is not the engine's own, a BigInt's that is not
                                * canonical, or a type no Blob holds */
    D_UNPACK_KEY,              /* a key spelled otherwise, or an array's `length` */
    D_UNPACK_REFERENCE,        /* a reference to an object not yet made */
    D_UNPACK_VIEW,             /* a view past 2^31-1, off its element, or past a fixed
                                * buffer's length or a resizable one's max */
    D_UNPACK_CHILD,            /* a view's child not a buffer, an ImageData's not an array its
                                * constructor would hold (kind, length, a fixed buffer) */
    D_UNPACK_SHAPE,            /* the value incomplete, ended early, or followed by bytes */
    D_UNPACK_LANE,             /* a port's lane 0, not of the sender's giving (its low bit), already
                                * live on the link, or a port in a pack that came by no link */
    D_UNPACK_CRYPTO_KEY,       /* a CryptoKey no import or generation here makes */
    D_UNPACK_PICTURE,          /* an ImageBitmap's pixel with a colour past its alpha */
} DUnpackRule;
typedef struct {
    DUnpackRule rule;
    size_t at;
} DUnpackRefusal;
/* The record as bytes, `*length` of them, in one buffer of libos64's heap,
 * charged to no engine and freed with d_clone_pack_free from any thread; or
 * NULL with an exception pending in `ctx`: a DataCloneError for a record
 * past a bound, or holding a MessagePort with `lanes` NULL, a
 * QuotaExceededError when the heap refuses, or what the engine threw
 * reading a string. `lanes` holds a lane for each transfer slot that is a
 * port (indexed by slot; any other's is not read): the lane the caller
 * reserved for that port on the link the pack crosses. Pack detaches and
 * ships nothing: a caller sending across a link writes, packs, queues the
 * pack, and only then calls d_clone_detach, so a refusal anywhere before
 * leaves the transfer list as it was. */
uint8_t *d_clone_pack(JSContext *ctx, const DClone *clone, const uint32_t *lanes, size_t *length);
void d_clone_pack_free(uint8_t *bytes);
/* Where a pack came from, for the ports it carries: the link, the low bit
 * of every lane the sender gives (dom/windows.h), and whether the link is a
 * worker's (its lanes told through the workers provider). */
typedef struct {
    os64_dom_link_t link;
    uint8_t introducer;
    bool worker;
} DLaneSource;
/* Bytes a pack, as a record of `dom`'s engine that d_clone_read takes; or
 * NULL with `refusal` naming the rule the bytes broke and no exception
 * pending, or NULL with D_UNPACK_NONE and the engine's exception pending
 * (memory, the deadline). The bytes are not trusted: any of them may be
 * anything. A record unpacked can still make d_clone_read throw a
 * catchable error (a RegExp's source its constructor refuses, a picture
 * past the page's memory), which a receiver treats as it treats a refusal.
 * Each port slot opens its lane in `dom`'s runtime (d_lane_arrive) as a
 * port the record has shipped, which the read's port takes over at
 * d_clone_land; `source` NULL refuses a port slot (D_UNPACK_LANE). */
DClone *d_clone_unpack(os64_dom_t *dom, JSContext *ctx, const uint8_t *bytes, size_t length,
                       const DLaneSource *source, DUnpackRefusal *refusal);
/* A message that crossed to `dom` as a pack (window_open.inc): from
 * another window, or between a worker and its owner. */
typedef struct {
    const uint8_t *pack;
    size_t pack_length;
    const char *origin;            /* event.origin */
    const DLaneSource *lanes;      /* where its ports came from; NULL refuses a port */
    os64_dom_arrival_refusal_t *refusal;
    bool refused;                  /* it became a messageerror */
    bool unpacked;                 /* the pack became a record: the lanes it names opened here */
} DArrival;
/* The event a message's task fires, made in the task: `source` its source
 * (held by the event), its data the pack read in the target's realm and
 * its ports those the pack carried (each lane opened by the unpack, and
 * landed once the event exists), or messageerror with the rule broken
 * when the bytes are no pack (or, rule 0, when the read threw something a
 * page may catch). A pack that breaks a lane's rule sets the refusal's
 * `lane`. JS_EXCEPTION when the engine failed. */
JSValue d_arrival_event(os64_dom_t *dom, JSContext *ctx, DArrival *a, JSValueConst source);
/* The lanes a pack's transfer slots name, from its bytes alone, each given
 * to `each` in slot order (os64_dom_pack_lanes is the host's face of it). */
os64_dom_pack_lanes_t d_clone_pack_lanes(const uint8_t *bytes, size_t length, uint8_t introducer,
                                         void (*each)(void *opaque, uint32_t lane), void *opaque);
/* The port side of the clone (message.c), HTML § 9.4.4: whether a value is
 * a MessagePort (0 not one, 1 one, -1 one that is detached: closed or
 * shipped); its transfer steps, given a port that is not detached, which
 * take its queued messages off its binding's queue onto its own list, in
 * order, and it off its binding's list of ports, and cannot fail; a new port in
 * `dom`'s realm for one arriving (JS_EXCEPTION, a DataCloneError where the
 * realm has no MessagePort); its transfer-receiving steps, which move the
 * sent port's partner and waiting messages to the arrived one and cannot
 * fail; and the giving up of a shipped port no reader will receive:
 * disentangled, its waiting messages freed. */
int d_port_state(JSValueConst value);
void d_port_ship(JSContext *ctx, JSValueConst port);
JSValue d_port_arrive(os64_dom_t *dom, JSContext *ctx);
void d_port_land(JSContext *ctx, JSValueConst sent, JSValueConst arrived);
void d_port_give_up(JSRuntime *rt, JSValueConst port);
/* A port arriving on a link (lanes.inc, A PORT CROSSES A LINK): `lane`
 * opened in `dom`'s runtime, and `*stand_in` the port the record holds for
 * it, shipped, whose partner is the lane's far end. 0, or 1 when the lane
 * is live already (the link is to be broken), or -1 with an exception
 * pending. A lane past OS64_DOM_LANES_MAX is closed at once, its stand-in
 * entangled with nothing. */
int d_lane_arrive(os64_dom_t *dom, JSContext *ctx, const DLaneSource *source, uint32_t lane, JSValue *stand_in);
/* The lanes of the runtime `dom` is in. */
DLanes *d_lanes(os64_dom_t *dom);
/* Every lane ended before the runtime goes, each told PORT_CLOSE through
 * `provider`'s host while there is one. */
void d_lanes_drain(DLanes *lanes, os64_dom_t *provider);
/* The table's entries freed after the engine, with no engine call. */
void d_lanes_free(DLanes *lanes);
/* A lane an unpack opened, ended without a word: its pack made no record,
 * and the host closes every lane such a pack names. */
void d_lane_forget(os64_dom_t *dom, os64_dom_link_t link, uint32_t lane);
/* Every lane of `link` in `dom`'s runtime ended without a word: the link
 * delivers nothing more (os64_dom_link_ended), or its worker is going. */
void d_lanes_link_end(os64_dom_t *dom, os64_dom_link_t link);
/* A message to the worker at the other end of `link` (worker.c's post,
 * from a Worker object or a worker's global): each port in the transfer
 * list given a lane of that link, as a post to another window's are. 1
 * when posted, 0 for a post that answers nothing (the link is gone), -1
 * with the exception pending. */
int d_worker_post(os64_dom_t *dom, JSContext *ctx, os64_dom_link_t link, DClone *clone, const JSValue *transfer,
                  size_t count);
/* A new frozen array of `count` values, each duplicated (event.c): what
 * WebIDL's FrozenArray is. */
JSValue d_frozen_array(JSContext *ctx, const JSValue *values, size_t count);
/* The intrinsics the pair calls, taken from `global` before any page ran:
 * once per binding, by each row that clones. */
int d_clone_setup(os64_dom_t *dom, JSContext *ctx, JSValueConst global);
/* StructuredSerializeOptions at argv[at]: its transfer list (empty when
 * absent), each an object, as a sequence the caller frees with
 * d_sequence_free. -1 with an exception pending. d_clone_objects is the
 * object check alone, for a list converted otherwise. */
int d_clone_transfer(os64_dom_t *dom, JSContext *ctx, int argc, JSValueConst *argv, int at, JSValue **list,
                     size_t *count);
int d_clone_objects(JSContext *ctx, const JSValue *list, size_t count);
/* postMessage(message, transfer) and postMessage(message, {transfer})
 * (message.c): argv[1] told apart as WebIDL's overload resolution tells a
 * sequence from a dictionary, the list each an object, freed by the
 * caller with d_sequence_free whatever this answers. 0, or -1 with an
 * exception pending. */
int d_post_transfer(os64_dom_t *dom, JSContext *ctx, int argc, JSValueConst *argv, JSValue **transfer,
                    size_t *count);
int d_clone_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global);
int d_message_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global);
double d_performance_now(const os64_dom_t *dom);
/* THE PAGE'S TIME (HR-Time § 4): instant `at_us` on the host's microsecond
 * clock as a relative coarse time, milliseconds after the time origin
 * floored to 100 microseconds, and 0 for an instant before the origin.
 * Every DOMHighResTimeStamp libdom hands a script takes its value here, so
 * all of them share one timeline and one floor (CLOCKS.md § 3). */
double d_performance_at(const os64_dom_t *dom, uint64_t at_us);
/* The navigation's timing as performance has it: timeOrigin, each
 * milestone in milliseconds after it (-1 for one that has not happened,
 * since one reached at the origin is 0), performance.now(), and how the
 * navigation came about. */
void d_performance_milestones(os64_dom_t *dom, double *origin, double at[OS64_DOM_TIMING_COUNT], double *now,
                              os64_dom_navigation_type_t *type);
/* The navigation entry's nextHopProtocol, which chrome.loadTimes()'s
 * connection fields follow (performance.c). */
const char *d_next_hop_protocol(const os64_dom_t *dom);
/* The instant a frame the host names is sampled at: `frame_us` on the
 * host's microsecond clock, or the clock now if that is earlier
 * (OS64_DOM_FRAME_NOW is always later), so a frame's time never passes
 * what performance.now() reads inside it; and never before the document's
 * time origin, which a frame begun before a navigation's start precedes. */
uint64_t d_frame_instant(const os64_dom_t *dom, uint64_t frame_us);
int d_animation_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global);
void d_animation_drain(os64_dom_t *dom);
/* Web Animations (webanimation.c): the row; the drain, which lets go of
 * every animation and buries its data; and the free, which frees what is
 * buried (no layout reads an effect once the binding is freed). */
int d_web_animations_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global);
/* The dead KeyframeEffects freed, outside any collection (their targets
 * released). */
void d_web_animations_sweep(os64_dom_t *dom);
void d_web_animations_drain(os64_dom_t *dom);
void d_web_animations_cancel(os64_dom_t *dom);
void d_web_animations_free(os64_dom_t *dom);
/* The document timeline sampled at `at_us` (a d_frame_instant), and its
 * time, which never goes back (a time held that is later stands): a
 * frame-callback batch's timestamp is that time, the timeline's in its
 * callbacks (animation.c). */
double d_web_animations_sample(os64_dom_t *dom, uint64_t at_us);
int d_idle_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global);
/* What os64_dom_drain releases (the messages' values and clones, the idle
 * callbacks), and what os64_dom_free frees (the idle entries). */
void d_message_drain(os64_dom_t *dom);
void d_message_cancel(os64_dom_t *dom);
/* A departing document's ports paired across a link disentangled, their
 * lanes' closes owed (lanes.inc). */
void d_message_far_end(os64_dom_t *dom);
/* A task of the binding's own on the posted-message queue, its source
 * `kind` (a string that outlives it) for the host's record: `run` is
 * called as the queue reaches it, between tasks, with `held` (held until
 * then) and `token`, and opens its own task. A queue cleared at departure
 * drops it unrun. 0, or -1 with a QuotaExceededError pending. */
typedef void (*DMessageTask)(os64_dom_t *dom, JSValueConst held, uint32_t token, os64_js_outcome_t *outcome);
int d_message_task(os64_dom_t *dom, JSContext *ctx, const char *kind, DMessageTask run, JSValueConst held,
                   uint32_t token);
/* The same task in two steps, for a caller that may not allocate when it
 * posts: a queue node made beforehand (NULL on no memory), then posted,
 * holding nothing, or freed unposted (NULL is ignored). */
DMessage *d_message_reserve(os64_dom_t *dom);
void d_message_reserved_post(os64_dom_t *dom, DMessage *message, const char *kind, DMessageTask run,
                             uint32_t token);
void d_message_reserved_free(os64_dom_t *dom, DMessage *message);
/* A task of the binding's own that holds native state, not an engine
 * value: `run` is called with `native` when the task comes up, and
 * `release` (may be NULL) when the node is freed, run or not. False on no
 * memory, with nothing queued and `native` still the caller's. */
typedef void (*DMessageNative)(os64_dom_t *dom, void *native, os64_js_outcome_t *outcome);
bool d_message_native(os64_dom_t *dom, const char *kind, DMessageNative run, void *native,
                      void (*release)(void *native));
void d_idle_drain(os64_dom_t *dom);
void d_idle_free(os64_dom_t *dom);
/* MessageEvent (event.c): the interface, and one made for a dispatch:
 * trusted, not bubbling or cancelable, `data` taken, `origin` copied,
 * `source` held, lastEventId "", `ports` taken: a frozen array
 * (d_clone_ports), or JS_UNDEFINED for an empty one, and stamped at
 * `posted_us`, the post's instant (0: now). */
int d_message_event_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global);
JSValue d_message_event_new(os64_dom_t *dom, JSContext *ctx, const char *type, JSValue data, const char *origin,
                            JSValueConst source, JSValue ports, uint64_t posted_us);
/* StorageEvent (event.c): the interface, installed with Storage's row, and
 * the `storage` event a write's task makes for a window: trusted, not
 * bubbling or cancelable, its key, oldValue, newValue and url taken from
 * `fields` (each a string or JS_NULL; consumed, also on failure) and
 * `area` held. JS_EXCEPTION with an exception pending. */
int d_storage_event_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global);
JSValue d_storage_event_new(os64_dom_t *dom, JSContext *ctx, JSValue fields[4], JSValueConst area);
/* ── 0f's P8: the UI event interfaces (event.c; INTERFACES_FORMS.md § P8,
 * LIBDOM.md § Events). ── */
int d_ui_events_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global);
/* Whether `value` is a MouseEvent, or one of its heirs', of this runtime:
 * the brand check of members.c's rows at MouseEvent's place. */
bool d_mouse_event_is(os64_dom_t *dom, JSValueConst value);
/* MouseEvent's numbers members.c's rows carry (event.c), by magic. */
enum { D_MOUSE_OFFSET_X, D_MOUSE_OFFSET_Y, D_MOUSE_LAYER_X, D_MOUSE_LAYER_Y, D_MOUSE_MOVEMENT_X, D_MOUSE_MOVEMENT_Y };
DMemberFamily d_mouse_member;
/* The window's view as its host's provider tells it now (THE VIEW,
 * view.c): zeros with no provider, or while a provider call is already
 * running. */
os64_dom_view_t d_view_now(os64_dom_t *dom);
/* The host told that a view step is owed whatever its view does (dom.h's
 * step_owed): for what waits on the step without the view having moved.
 * Nothing with no such callback, or in a binding that delivers nothing. */
void d_view_step_owe(os64_dom_t *dom);
/* The events an element's action fires (window.c), as HTML makes them:
 * a click at `node`, a PointerEvent whose view is the window when `node`
 * is in the window's document, untrusted (element.click()'s) unless it
 * stands for the click `origin` (a label's forwarded to its control): then
 * it carries that click's trust, its native activation and its pointer's
 * attributes, as Chrome's simulated click does; JS_UNDEFINED for none.
 * One with no origin is positionless: client and screen 0, page the
 * window's scroll, offset 0. And a submission's SubmitEvent, its submitter
 * `submitter` (NULL: none). A plain Event of the type with the switch
 * off. */
JSValue d_click_event_new(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *node, JSValueConst origin);
JSValue d_submit_event_new(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *submitter);
/* A click's activation (window.c, which says what each half does): whether
 * an element has activation behaviour (d_activation_for: for a click whose
 * target is `target`, which a label's asks), and the halves before and
 * after the click's listeners, the second told whether the click was
 * cancelled and given what the first kept. Each -1 with an exception
 * pending. `origin` and `host` are the click being dispatched and its
 * dispatch's host outcome (NULL for a script's), borrowed for the
 * dispatch's length, which a label hands on to its control's click. */
typedef struct {
    bool checkable, checkbox, was, was_indeterminate, native;
    JSValue origin;
    os64_js_outcome_t *host;
} DActivation;
bool d_activation_has(const os64_html_node_t *node);
bool d_activation_for(const os64_html_node_t *node, const os64_html_node_t *target);
int d_activation_before(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *node, DActivation *saved);
int d_activation_after(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *node, bool canceled,
                       const DActivation *saved);
/* A File's name and lastModified (borrowed); false for a Blob that is no
 * File, and for anything else. d_file_new is d_blob_new's File: `name`
 * (engine memory) taken with the bytes. */
bool d_blob_file(JSValueConst value, const char **name, int64_t *last_modified);
/* The wall clock in milliseconds since 1970, 0 when it cannot be read: a
 * File's or a Notification's time where the page gives none. */
int64_t d_now_epoch_ms(void);
JSValue d_file_new(os64_dom_t *dom, JSContext *ctx, DBytes *bytes, char *name, int64_t last_modified);
/* The URL parser with no base, as postMessage's targetOrigin is parsed:
 * `text` made ready for it as d_url_parse makes its input (the caller still
 * frees it), then 1 with the address in `out` (OS64_DOM_URL_MAX bytes), 0
 * for one that is no absolute URL, -1 with an exception pending. */
int d_url_parse_absolute(os64_dom_t *dom, JSContext *ctx, DString *text, char *out);
/* `object`'s own accessor `name`'s getter, held in *out; -1 with an
 * exception pending (crypto.c). */
int d_take_getter(os64_dom_t *dom, JSContext *ctx, JSValueConst object, const char *name, DValue **out);
/* An element's dir attribute as its IDL attribute reads it (mixin.c): one
 * of its keywords, lowercased, or "". */
JSValue d_dir_value(JSContext *ctx, const os64_html_node_t *element);
/* A document's element, its first element child; and its head (`body`
 * false) or body, the first such child of that element when it is an HTML
 * `html`, a frameset being a body (node.c, HTML § 3.1). NULL for none. */
const os64_html_node_t *d_document_element(const os64_html_node_t *document);
const os64_html_node_t *d_document_part(const os64_html_node_t *document, bool body);
/* An object's own [Symbol.toStringTag] (classic.c), as an interface's. */
int d_string_tag(JSContext *ctx, JSValueConst object, const char *name);
/* ATTRIBUTES (attr.c). THE ONE DOOR, under two names: every attribute the
 * binding sets or removes goes through d_set_attr (by qualified name, the
 * first of that name, a new one in no namespace) or d_set_attr_ns (by
 * namespace, NULL for none, and the local part of `name`; a new one takes
 * `name` and `ns`) to libpage's verbs, so that a removal detaches the Attr
 * that stood for the attribute, with its last value. libhtml's status; on a
 * refusal the attribute and its Attr are as they were. */
int64_t d_set_attr(os64_dom_t *dom, const os64_html_node_t *node, const char *name,
                   const char *value, size_t length, bool remove);
int64_t d_set_attr_ns(os64_dom_t *dom, const os64_html_node_t *node, const char *ns, const char *name,
                      const char *value, size_t length, bool remove);
/* Whether a value is an Attr of this binding. */
bool d_is_attr(os64_dom_t *dom, JSValueConst value);
/* importNode's and adoptNode's Attr halves (DOM § 4.5): a detached copy
 * whose node document is `document`, or the Attr itself, detached and
 * moved there; -1 (or JS_EXCEPTION) with the exception thrown. */
JSValue d_attr_import(os64_dom_t *dom, JSContext *ctx, JSValueConst value, const os64_html_node_t *document);
int d_attr_adopt(os64_dom_t *dom, JSContext *ctx, JSValueConst value, const os64_html_node_t *document);
/* An Attr as Node's comparisons read it: the entry that is its identity,
 * its element (NULL while detached), its qualified name, namespace (NULL:
 * none) and local name, and its value, `length` bytes. Read at the call,
 * so good until page code runs. */
typedef struct {
    const DValue *entry;
    const os64_html_node_t *element;
    const char *name, *ns, *local, *value;
    size_t length;
} DAttrView;
/* 1 with *view filled when `value` is an Attr, 0 when it is not, -1 with
 * the exception thrown. */
int d_attr_view(os64_dom_t *dom, JSContext *ctx, JSValueConst value, DAttrView *view);
/* A name's local part (DOM § 4.9.2): after the first colon of a name in a
 * namespace; the whole name of one in none, colons and all. */
const char *d_attr_local(const char *name, const char *ns);
/* Element.attributes, the Attr members and the attribute-node methods of
 * Document and Element: the classic surface, on every page. */
int d_attr_classic(os64_dom_t *dom, JSContext *ctx);
/* The NamedNodeMap interface object (the interfaces row's). */
JSValue d_attr_map_interface(os64_dom_t *dom, JSContext *ctx);
/* An Attr entry's record freed, after the engine (os64_dom_free), and the
 * table of attached ones with the walk's cursor. */
void d_attr_free(os64_dom_t *dom, DValue *entry);
void d_attr_table_free(os64_dom_t *dom);
/* The attribute walks' steps so far (attr.c's s_steps), for the DOM host. */
uint64_t d_attr_steps(void);
/* DOM's "valid namespace prefix" (implementation.c). */
bool d_prefix_valid(const char *text, size_t length);
JSValue d_style(os64_dom_t *dom, JSContext *ctx, JSValueConst self);
int d_style_install(os64_dom_t *dom, JSContext *ctx);
/* Sets `name: value` in the element's style attribute, as
 * style.setProperty(name, value) does; an empty value removes it. The work
 * is charged to and checked on `dom`, the calling binding (§ The work
 * counter). */
JSValue d_style_write(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *node, const char *name,
                      const char *value);
extern JSClassExoticMethods d_node_exotic, d_style_exotic;
/* What a property key is to a CSSStyleDeclaration (style.c; MEMBERS.md
 * § The style object): one of its indices, a name libgarb reads (`at` is
 * its garb_prop_name_at index), a name yonder does not draw, which only a
 * binding under a Chrome agent answers to (`at` indexes style.c's undrawn
 * table), or nothing of the declaration's, which its prototype answers. A
 * key is read without allocating for an ASCII name; no spelling of a name
 * is D_STYLE_NAME_CAP bytes long. `spelled` says the key spells a name of
 * either table whatever this binding answers to (an agent's or switch's
 * change can make it one). */
typedef enum { D_STYLE_NONE, D_STYLE_INDEX, D_STYLE_DRAWN, D_STYLE_UNDRAWN } DStyleKind;
#define D_STYLE_NAME_CAP 64
typedef struct {
    DStyleKind kind;
    uint32_t index;
    int32_t at;
    bool spelled;
} DStyleKey;
/* -1 with an exception pending, else 0 with *key filled. */
int d_style_key(os64_dom_t *dom, JSContext *ctx, JSAtom atom, DStyleKey *key);
/* A declaration's shadow bits (DValue.style_shadow, a computed
 * declaration's own): D_STYLE_SHADOWED from a define that let an ordinary
 * property over a name (a page's accessor) until a listing finds none
 * there; D_STYLE_LISTING while d_style_names reads the object's ordinary
 * keys, when the object's own-names hook answers none. */
enum { D_STYLE_SHADOWED = 1, D_STYLE_LISTING = 2 };
/* A declaration's own keys: `indices` indices, then every name `dom`
 * answers to in its listed spelling (camel case, `webkitFoo` for a
 * `-webkit-` name), less a name an ordinary property of `object` stands
 * over: the engine lists that one with the object's ordinary keys, and a
 * key is listed once. Only a declaration with D_STYLE_SHADOWED in
 * `*shadow` reads its ordinary keys to learn which. */
int d_style_names(os64_dom_t *dom, JSContext *ctx, JSValueConst object, uint8_t *shadow, uint32_t indices,
                  JSPropertyEnum **table, uint32_t *length);
/* The flags a define over `key` takes to the object's ordinary property,
 * the exotic methods passed by: over a name, which is enumerable and
 * configurable, an attribute the define leaves out stays true, as
 * ECMAScript keeps an existing property's when a define turns its data
 * into an accessor (Chrome: an accessor defined over `color` with only
 * `configurable` lists). */
int d_style_over_name(const DStyleKey *key, int flags);
/* A declaration's set that ends in assignment onto `receiver`, as Chrome
 * 159 answers it (the kit's setrecv and nullproto captures): a present
 * index through another receiver, which stands as a writable data property
 * would, so the prototype chain is not asked; and any key on a declaration
 * a page gave a null prototype. The value is defined on `receiver` by
 * ECMAScript's OrdinarySetWithOwnDescriptor: refused (`guard`'s refusal,
 * or one of its own when `guard` is no object; a TypeError when `flags`
 * throw) for a primitive receiver or one whose own property of the key is
 * an accessor or read-only, the value replaced on one whose own is
 * writable data, its other attributes kept, else a new enumerable,
 * configurable, writable data property. Another declaration as the
 * receiver answers through its own hooks: an index refuses, a name is
 * written or, computed, throws. */
int d_style_set_on_receiver(JSContext *ctx, JSValueConst guard, JSAtom atom, JSValueConst value,
                            JSValueConst receiver, int flags);
/* The exotic prevent_extensions of both declarations: 0, a refusal. */
int d_style_prevent_extensions(JSContext *ctx, JSValueConst object);
/* The CSSStyleDeclaration members a computed declaration answers (view.c),
 * asked by the prototype the two share (style.c): `name_at` for D_DECL_NAME,
 * the garb_prop_name_at index of the name asked. */
typedef enum {
    D_DECL_TEXT, D_DECL_LENGTH, D_DECL_ITEM, D_DECL_GET, D_DECL_PRIORITY, D_DECL_SET, D_DECL_REMOVE,
    D_DECL_PARENT, D_DECL_NAME
} DDeclMember;
JSValue d_computed_member(os64_dom_t *dom, JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv,
                          DDeclMember what, int32_t name_at, bool set);
extern JSClassExoticMethods d_computed_exotic;
/* The longhands (libgarb's garb_prop_t indices) the property `name` stands
 * for, its `length` bytes compared ASCII case folded, into `props` (at
 * least D_LONGHANDS_MAX): a longhand stands for itself, a shorthand, alias
 * or flow-relative name for what libgarb sets when it is given a CSS-wide
 * keyword (view.c's table, learned once). 0 for a name libgarb does not
 * read, or one that sets more than D_LONGHANDS_MAX; -1 on no memory. */
#define D_LONGHANDS_MAX 16
int32_t d_longhands(os64_dom_t *dom, const char *name, size_t length, int32_t *props);
/* The longhand the name at `name_at` (garb_prop_name_at's index) stands for
 * alone: a longhand itself, or an alias or flow-relative name of one, from
 * the same table. -1 for a shorthand, even one that sets a single longhand
 * (garb_prop_shorthand_at), and for a name that stands for several
 * longhands or none; -2 on no memory. */
int32_t d_name_longhand(os64_dom_t *dom, int32_t name_at);
/* ── Custom elements (custom.c; docs/design/pending/CUSTOM_ELEMENTS.md) ──
 * The row: CustomElementRegistry, window.customElements and the document's
 * listener. HTMLElement's constructor, which the interfaces row makes and
 * which answers Illegal constructor until a definition names its
 * new.target. */
int d_custom_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global);
JSValue d_html_element_constructor(JSContext *ctx, JSValueConst new_target, int argc, JSValueConst *argv);
/* [CEReactions] for a member written in C: push an element queue before
 * it acts, pop it after, which runs what it queued, before it returns and
 * though it threw. Both do nothing with the switch off; -1 with an
 * exception pending. */
int d_reactions_push(os64_dom_t *dom, JSContext *ctx);
int d_reactions_pop(os64_dom_t *dom, JSContext *ctx);
/* createElement's synchronous construction: 0 when `name` has no
 * definition in `document`'s registry, else 1 with *out the element (an
 * HTMLUnknownElement in the failed state when the constructor failed,
 * which is reported) or JS_EXCEPTION. */
int d_custom_create(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *document, const char *name,
                    JSValue *out);
/* A new detached subtree's elements with a definition, upgraded before it
 * is handed back: a clone's (cloneNode, a range's contents) and a parsed
 * fragment's (createContextualFragment). 0, or -1 with an exception
 * pending. */
int d_custom_upgrade_new(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *root);
/* A native verb under way, on the caller's stack: while one is, the
 * changes it publishes queue reactions and enter no JS (d_custom_busy). */
typedef struct DNativeVerb {
    struct DNativeVerb *previous;
} DNativeVerb;
void d_verb_begin(os64_dom_t *, DNativeVerb *);
void d_verb_end(os64_dom_t *, DNativeVerb *);
/* The listener's custom-element half: reactions owed for an attribute or
 * children change, and the adopting steps of each node a children change
 * adopted. */
void d_custom_changed(os64_dom_t *, const os64_html_change_t *);
/* `root`'s tree moved from document `from` to `to`: each custom element in
 * it is owed an adoptedCallback. */
void d_custom_adopted(os64_dom_t *dom, const os64_html_node_t *root, const os64_html_node_t *from,
                      const os64_html_node_t *to);
/* Teardown: the listener taken away with the engine's values; the
 * records and definitions' memory after the engine. */
void d_custom_drain(os64_dom_t *dom);
void d_custom_free(os64_dom_t *dom);
/* THE [CEReactions] TABLE (ce_reactions.inc, written by
 * tools/ce_reactions.py from the standard's IDL): a row's interface, its
 * member, and its kind (METHOD, SETTER, EXOTIC for a special operation no
 * prototype member is, ALL_SETTERS for every setter of the interface's
 * prototype). What install made of each row is its state: WRAPPED,
 * SHARED (one member another row wrapped, reached through a mixin),
 * ABSENT (libdom has no such member), UNWRAPPABLE (an exotic path). For
 * the DOM host, which holds the members it expects to be wrapped to it, and
 * reads each row as "Interface.member" and its state as a word ("wrapped",
 * "shared", "absent", "unwrappable") so it needs none of these types. */
enum { D_CE_METHOD, D_CE_SETTER, D_CE_EXOTIC, D_CE_ALL_SETTERS };
enum { D_CE_ABSENT, D_CE_WRAPPED, D_CE_SHARED, D_CE_UNWRAPPABLE };
typedef struct {
    const char *interface, *member;
    uint8_t kind;
} DReactionRow;
/* WebIDL's sequence<DOMString> (custom.c): each string copied, the array
 * and the strings d_alloc'd, freed with d_strings_free. -1 with an exception
 * pending. */
int d_string_sequence(os64_dom_t *dom, JSContext *ctx, JSValueConst value, char ***out, size_t *count);
void d_strings_free(os64_dom_t *dom, char **strings, size_t count);
/* ── MutationObserver (observer.c; CUSTOM_ELEMENTS.md, the third cut) ──
 * The row; the shared mutation dispatcher's first reader;
 * whether a notify is owed between tasks, and
 * running it (os64_dom_reactions_run); teardown, as custom elements'. */
int d_observers_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global);
void d_observers_changed(os64_dom_t *dom, const os64_html_change_t *change);
/* With shadow trees on: queue the notify that fires slotchange when
 * libhtml has a slot change waiting to report. Asked at every change the
 * dispatcher sees, and after a clone, whose copy's slots no change made. */
void d_slots_changed(os64_dom_t *dom);
bool d_observers_owed(const os64_dom_t *dom);
int d_observers_notify_owed(os64_dom_t *dom, JSContext *ctx);
void d_observers_drain(os64_dom_t *dom);
void d_observers_free(os64_dom_t *dom);
/* ── IntersectionObserver (intersection.c; INTERSECTION_OBSERVER.md) ──
 * The row's installer, the drain that lets go of the objects observations
 * hold, and the teardown of the rest after the engine. */
int d_intersections_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global);
void d_intersections_drain(os64_dom_t *dom);
void d_intersections_free(os64_dom_t *dom);
/* ResizeObserver (resize.c), the same three. */
int d_resizes_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global);
void d_resizes_drain(os64_dom_t *dom);
void d_resizes_free(os64_dom_t *dom);
/* DOM § 6's traversal (walker.c): its row, and the teardown halves. */
int d_walkers_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global);
void d_walkers_drain(os64_dom_t *dom);
void d_walkers_free(os64_dom_t *dom);
/* DOMRectReadOnly and DOMRect (rect.c): the row's installer, and a new
 * rect of either for the binding's own answers (the switch on). */
int d_rect_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global);
JSValue d_rect_new(os64_dom_t *dom, JSContext *ctx, bool readonly, double x, double y, double width,
                   double height);
/* A DOMRectList of `count` DOMRects, x, y, width, height four by four in
 * `rects` (a range's getClientRects, range.c). */
JSValue d_rect_list_new(os64_dom_t *dom, JSContext *ctx, const double *rects, size_t count);
/* WebIDL's iteration of an iterable (§ 3.2.20, "create a sequence from an
 * iterable"): `each` handed every value in turn, borrowed for the call, 0
 * to go on and -1, with an exception pending, to stop. `method` is the
 * iterator method a union's conversion already took from the value, or
 * JS_UNDEFINED to take it here: WebIDL reads @@iterator once. A value that
 * is no object, or has no iterator, is a TypeError. -1 with the exception
 * pending. */
int d_sequence_each(os64_dom_t *dom, JSContext *ctx, JSValueConst value, JSValueConst method,
                    int (*each)(void *opaque, JSContext *ctx, JSValueConst item), void *opaque);
size_t d_reactions_rows(void);
bool d_reactions_row_name(size_t i, char *out, size_t cap);
const char *d_reactions_row_state(const os64_dom_t *dom, size_t i);
size_t d_reactions_wrapped(const os64_dom_t *dom);

/* Callback policy is shared by explicit clusters and standalone browser hosts. */
#define d_settings(dom, family) ((dom)->browser_jobs || ((dom)->cluster && (dom)->cluster->family##_settings))

#endif
