#include "internal.h"

/* A document has one listener. Feature rows add C consumers here so their
 * installation cannot replace one another's reset/reaction notifications. */
static void changed(void *opaque, const os64_html_change_t *record)
{
    os64_dom_t *dom = opaque;
    if (dom->closed) return;
    /* Queue observer records before consumers can run custom reactions. */
    d_observers_changed(dom, record);
    d_frame_act(dom, record);
    d_custom_changed(dom, record);
    d_trusted_changed(dom, record);
    d_metas_changed(dom, record);
    d_link_changed(dom, record);
    for (DMutationConsumer *c = dom->mutation_consumers; c; c = c->next)
        c->changed(dom, record);
    d_ranges_follow(dom);
}
void d_mutation_register(os64_dom_t *dom, DMutationConsumer *consumer,
                         void (*callback)(os64_dom_t *, const os64_html_change_t *))
{
    consumer->changed = callback;
    consumer->next = dom->mutation_consumers;
    dom->mutation_consumers = consumer;
}
void d_mutation_start(os64_dom_t *dom)
{
    os64_html_observe(dom->document, changed, dom);
    dom->mutation_installed = true;
}
/* The Window's name index and the frames' held rows are kept only
 * by what the listener hears, so both go with it: a change made while it is
 * stopped is one they would never learn of, whether or not a lookup comes
 * before the restart. */
void d_mutation_stop(os64_dom_t *dom)
{
    if (dom->mutation_installed) os64_html_observe(dom->document, NULL, NULL);
    dom->mutation_installed = false;
    d_window_index_drain(dom);
    d_frame_blobs_release(dom);
    d_frame_policies_release(dom);
}
