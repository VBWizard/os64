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
#pragma GCC visibility pop
#endif
