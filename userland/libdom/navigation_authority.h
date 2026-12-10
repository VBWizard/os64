#ifndef LIBDOM_NAVIGATION_AUTHORITY_H
#define LIBDOM_NAVIGATION_AUTHORITY_H
#include "browsing_context.h"

/* Private host policy, independent of cross-origin member access. These native
 * records hold no JS values. Binding/context backing stays cluster-retained.
 * The records are the exported ones (dom/frames.h § NAVIGATION) under libdom's
 * own names, so the door's two calls are these functions. */
typedef os64_dom_frame_nav_action_t DNavigationAction;
#define D_NAV_HREF OS64_DOM_FRAME_NAV_HREF
#define D_NAV_ASSIGN OS64_DOM_FRAME_NAV_ASSIGN
#define D_NAV_REPLACE OS64_DOM_FRAME_NAV_REPLACE
#define D_NAV_HASH OS64_DOM_FRAME_NAV_HASH
#define D_NAV_RELOAD OS64_DOM_FRAME_NAV_RELOAD
typedef os64_dom_frame_nav_phase_t DNavigationPhase;
#define D_NAV_ENQUEUE OS64_DOM_FRAME_NAV_ENQUEUE
#define D_NAV_DISPATCH OS64_DOM_FRAME_NAV_DISPATCH
typedef os64_dom_frame_nav_snapshot_t DNavigationSnapshot;
typedef os64_dom_frame_nav_request_t DNavigationRequest;
typedef os64_dom_frame_nav_policy_t DNavigationPolicy;
/* Configure/revoke at quiescence. Host storage must remain live until a
 * successful replacement/revocation or root teardown. Changes invalidate asks. */
__attribute__((visibility("hidden")))
os64_js_status_t d_navigation_policy(os64_dom_cluster_t *, const DNavigationPolicy *, os64_js_outcome_t *);
/* One last-successful ask per context. Dispatch consumes it and rechecks the
 * policy and the target's generation, never the source's or the entry's (A
 * REQUEST OUTLIVES ITS SOURCE, dom/frames.h § NAVIGATION), before calling the
 * host under the target's provider loan with source and entry cleared. The
 * request is borrowed for that callback only. Async loaders must carry the
 * target's generation and revalidate before their eventual commit (F.7). */
__attribute__((visibility("hidden")))
bool d_navigation_dispatch(DBrowsingContext *, void (*consume)(void *, const DNavigationRequest *),
    void *, os64_js_outcome_t *);
/* Lets go of the context's request, if one waits (NULL is no context). A
 * newer ask of the same context through another door calls it. */
__attribute__((visibility("hidden")))
void d_navigation_cancel(DBrowsingContext *);
#endif
