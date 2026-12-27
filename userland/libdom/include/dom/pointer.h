#ifndef OS64_DOM_POINTER_H
#define OS64_DOM_POINTER_H
#include <dom/dom.h>
#pragma GCC visibility push(default)

typedef enum {
    OS64_DOM_POINTER_MOVE, OS64_DOM_POINTER_DOWN, OS64_DOM_POINTER_UP,
    OS64_DOM_POINTER_BOUNDARY, OS64_DOM_POINTER_CANCEL
} os64_dom_pointer_action_t;
/* One normalized native sample. Coordinates and modifiers are captured before
 * callbacks; buttons uses the DOM bit order. event.at_us is the instant the
 * host took the input, which every event the sample makes carries as its
 * timeStamp (one input, one stamp, as other browsers give it); 0 stamps each
 * event as it is made. hit is borrowed for the call and may be NULL outside
 * the document. Boundary updates do not synthesize motion. */
typedef struct {
    os64_dom_pointer_action_t action;
    os64_dom_event_t event;
    const os64_html_node_t *hit;
} os64_dom_pointer_sample_t;
/* A native default follows mouse/activation listeners, or runs directly for
 * quiet hover. It may update native widgets; it must not start a nested script
 * task. The callback holds a provider
 * loan through its borrowed node/event; retirement stops later defaults in the
 * packet. False abandons the packet. */
typedef bool (*os64_dom_pointer_default_t)(void *opaque, const os64_html_node_t *node,
                                          const os64_dom_event_t *event, bool prevented);
/* ran reports whether a script task was opened; quiet hover still updates
 * native state and its default without creating a script task. Inactive input
 * is discarded with ran=false; provider-reentrant input is refused. */
os64_js_status_t os64_dom_pointer_dispatch(os64_dom_t *, const os64_dom_pointer_sample_t *,
                                            os64_dom_pointer_default_t, void *, bool *ran, os64_js_outcome_t *);
/* A host interruption is recorded without allocating or calling script. The
 * next dispatch services it before considering a later sample. */
void os64_dom_pointer_cancel(os64_dom_t *);
bool os64_dom_pointer_active(const os64_dom_t *);
/* Whether a press at `node` is a disabled form control's, or inside one,
 * as the document stands now: the press dispatch sends no mousedown,
 * mouseup, click or auxclick for. False for a node of another document
 * and for a closed binding. */
bool os64_dom_pointer_press_disabled(const os64_dom_t *, const os64_html_node_t *node);

/* ── :hover AND :active (HOVER.md) ──────────────────────────────────────
 *
 * Dispatch writes both from its samples: OS64_HTML_STATE_HOVER along the
 * flat-tree chain of the element the pointer events go to, ACTIVE along the
 * chain of what a button pressed until the last button is up, each before
 * the first event of the sample that moved it. */
/* A press in the document inside `frame`, an <iframe> of this binding's
 * document, which this document hears no event of: `:active` stands at the
 * iframe element and its ancestors from `down` until the call with it
 * false, which the host owes when the gesture ends however it ends (the
 * frame may be gone or navigated by then; `frame` is not read). */
void os64_dom_pointer_frame_press(os64_dom_t *, const os64_html_node_t *frame, bool down);
/* The two states for a document whose pointer no binding is told: none was
 * made, or it takes the classic input. The record names what it wrote, so
 * the host keeps one per document and frees it before the document ends,
 * or once a binding's dispatch takes the pointer over, which clears every
 * bit it set. NULL when memory is refused, and every call takes NULL.
 * `node` is the element the pointer is over, or pressed; NULL for none. */
typedef struct os64_dom_pointer_bare os64_dom_pointer_bare_t;
os64_dom_pointer_bare_t *os64_dom_pointer_bare_new(const os64_html_document_t *doc);
void os64_dom_pointer_bare_hover(os64_dom_pointer_bare_t *, const os64_html_node_t *node);
void os64_dom_pointer_bare_press(os64_dom_pointer_bare_t *, const os64_html_node_t *node);
void os64_dom_pointer_bare_free(os64_dom_pointer_bare_t *);
#pragma GCC visibility pop
#endif
