#ifndef OS64_DOM_FULLSCREEN_H
#define OS64_DOM_FULLSCREEN_H
#include <dom/dom.h>

/* THE FULLSCREEN API'S HOST (docs/design/pending/VIDEO.md § 9; the design
 * state's Part B). libdom keeps the API's half: requestFullscreen and
 * exitFullscreen and their promises, the fullscreen element and its
 * `:fullscreen` state bit, and the fullscreenchange and fullscreenerror
 * events. The host keeps the screen: it puts its window over the screen
 * (or not) and says so afterwards. Every call below is made on the window
 * thread, and none enters script but os64_dom_fullscreen_request, which
 * runs a task of its own (and so that task's microtask checkpoint).
 *
 * A document with no provider is not allowed full screen:
 * `document.fullscreenEnabled` is false and every request is refused. A
 * host gives one to the document whose window it owns and none to a
 * frame's, which is how a frame is kept out (allowfullscreen is not
 * honoured; DEBTS). */

typedef struct {
    void *opaque;
    /* True once, when the person's last activating input (a press, a key
     * other than Escape) came recently enough, which it then uses up:
     * HTML's transient activation, which a request needs. */
    bool (*consume_activation)(void *opaque);
    /* Put the window over the screen for `element`, of the document the
     * provider was given; the answer comes later, as
     * os64_dom_fullscreen_settled. */
    void (*enter)(void *opaque, const os64_html_node_t *element);
    /* Bring the window back; the answer comes later, as
     * os64_dom_fullscreen_exit. Also asked when the fullscreen element
     * leaves the document. */
    void (*leave)(void *opaque);
} os64_dom_fullscreen_provider_t;

#pragma GCC visibility push(default)
/* Install or replace (NULL removes) the host, outside callbacks. */
void os64_dom_set_fullscreen(os64_dom_t *dom, const os64_dom_fullscreen_provider_t *provider);
/* The host's answer to `enter`: the window covers the screen (`entered`),
 * or it was refused. The element becomes the fullscreen element, or the
 * request fails, and the events and the promise follow at the next view
 * step. */
void os64_dom_fullscreen_settled(os64_dom_t *dom, bool entered);
/* The window is no longer over the screen: the host's answer to `leave`,
 * or its own decision (Escape, the window manager's chord, a navigation's
 * departure, anything the host asks the person). Fully exits; the events
 * and any exitFullscreen promise follow at the next view step. */
void os64_dom_fullscreen_exit(os64_dom_t *dom);
/* The person asked through the host's own controls (a media element's
 * full-screen button, a double-click on its picture): the request
 * steps run for `element` as requestFullscreen runs them, with no promise
 * and no transient activation needed, since the input was the person's own
 * to a control of the host's. Every other check still applies: a document
 * with no provider (a frame's), an element not in its document or of a
 * kind that cannot be full screen, a change already under way; each
 * refusal fires fullscreenerror at the element, as a script's would. A
 * request for the element already full screen is answered with no change;
 * one that passes is asked of the provider's `enter` at once, and the
 * page sees the change (fullscreenchange, `:fullscreen`) at the view step
 * after the host settles it, the same step as a script's request. Made on
 * the window thread, between tasks; it runs a task of its own to hold the
 * element, whose outcome is `outcome`'s. False when nothing was run (no
 * binding, delivery stopped, not an element, the Modern Web off). */
bool os64_dom_fullscreen_request(os64_dom_t *dom, const os64_html_node_t *element, os64_js_outcome_t *outcome);
/* Whether a request for `element` could pass the checks that do not depend
 * on the moment: its document has a provider (a frame's never does), and
 * the element is in that document and of a kind that may be full screen.
 * For a control that offers full screen only where it can be had. */
bool os64_dom_fullscreen_allowed(const os64_dom_t *dom, const os64_html_node_t *element);
/* The fullscreen element of the provider's document, or NULL: for the
 * host's paint, its hit-testing and its rows. */
const os64_html_node_t *os64_dom_fullscreen_element(const os64_dom_t *dom);
#pragma GCC visibility pop

#endif
