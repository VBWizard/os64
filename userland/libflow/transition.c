// transition.c — Transitions 1 § 3's rules at a style change event, for one
// element (TRANSITIONS.md § 5): which longhands its after-change lists
// name, what becomes of each of its records, and what starts. Pure: the
// records, their values and the styles are motion.c's and style.c's, and
// this file asks them only what § 5 asks (f_value_same, f_interpolates).

#include "internal.h"
#include "html/html.h"

// The `transition-*` item the after-change lists give longhand `p`, by
// index, or -1 when no item names it: the last item naming it wins, `all`
// names every animatable longhand, a shorthand its longhands, an alias its
// standard longhand; an unknown name names nothing, and so does a custom
// property's, which nothing in yonder registers (TRANSITIONS.md § 5).
static void named_items(const flow_transitions_t *tr, bool modern_off, int32_t item[GARB_NPROPS])
{
    for (int p = 0; p < GARB_NPROPS; p++)
        item[p] = -1;
    int32_t items = tr->nproperty > 0 ? tr->nproperty : 1;
    for (int32_t i = 0; i < items; i++) {
        // No list of names is the initial one, `all` alone.
        flow_name_t name = tr->nproperty > 0 ? tr->property[i] : (flow_name_t){"all", 3};
        if (name.text == NULL)
            continue;
        if (name.len == 3 && os64_memcmp(name.text, "all", 3) == 0) {
            for (int p = 0; p < GARB_NPROPS; p++)
                if (f_animatable((garb_prop_t)p))
                    item[p] = i;
            continue;
        }
        garb_prop_t props[GARB_SETS_MAX];
        int32_t n = garb_prop_longhands(name.text, name.len, modern_off, props);
        for (int32_t k = 0; k < n; k++)
            if (f_animatable(props[k]))
                item[props[k]] = i;
    }
}

// Item `i`'s timing, each list repeated to the names' length (Values 4's
// coordinated lists): its duration, its delay and its easing — `ease`, the
// initial one, for no list.
static void item_timing(const flow_transitions_t *tr, int32_t i, double *duration, double *delay,
                        garb_easing_t *easing)
{
    *duration = tr->nduration > 0 ? tr->duration[i % tr->nduration] : 0;
    *delay = tr->ndelay > 0 ? tr->delay[i % tr->ndelay] : 0;
    *easing = tr->neasing > 0 ? tr->easing[i % tr->neasing]
                              : (garb_easing_t){GARB_EASE_CUBIC, {0.25, 0.1, 0.25, 1}, 0, 0, true};
}

static bool live(FTrState s)
{
    return s == F_TR_PENDING || s == F_TR_RUNNING;
}

void f_transitions_change(FTrChange *c)
{
    const flow_transitions_t *tr = &c->after->transitions;
    int32_t item[GARB_NPROPS];
    named_items(tr, c->modern_off, item);
    // The longhands rule 4 answered: rule 1 starts none of them again.
    FProps handled;
    os64_memset(&handled, 0, sizeof(handled));
    c->nstarts = 0;
    for (int32_t j = 0; j < c->nold; j++) {
        const FTrOld *o = &c->old[j];
        garb_prop_t p = o->prop;
        c->fate[j] = F_TR_KEEP;
        if (o->state == F_TR_CANCELLED)
            continue;               // kept until a frame's update sees it
        if (o->state == F_TR_FINISHED) {
            // Rule 2, which removes it from the element's completed
            // transitions; the record itself stays, superseded, until a
            // frame's update lists it, since its end is owed (none the
            // rules see has been listed so).
            if (!f_value_same(p, o->end, c->after))
                c->fate[j] = F_TR_OUTDATE;
            continue;
        }
        if (item[p] < 0) {
            c->fate[j] = F_TR_CANCEL;   // rule 3
            continue;
        }
        if (f_props_has(c->skip, p) || f_props_has(c->held, p) || f_value_same(p, o->end, c->after))
            continue;                   // rule 5, not compared, or held by motion above
        // Rule 4: `before` holds the record's value now.
        f_props_add(&handled, p);
        c->fate[j] = F_TR_CANCEL;
        double duration, delay;
        garb_easing_t easing;
        item_timing(tr, item[p], &duration, &delay, &easing);
        if (f_value_same(p, c->before, c->after) || (duration > 0 ? duration : 0) + delay <= 0 ||
            !f_interpolates(p, c->before, c->after, c->alloc, c->ctx))
            continue;                   // 4a
        FTrStart *s = &c->starts[c->nstarts++];
        *s = (FTrStart){.prop = p, .reverses = -1, .factor = 1, .duration_ms = duration, .delay_ms = delay,
                        .easing = easing};
        if (f_value_same(p, o->reverse_start, c->after)) {
            // 4b: reversed, shortened by how far the old one had come.
            double f = o->progress * o->factor + 1 - o->factor;
            f = f < 0 ? -f : f;
            f = f > 1 ? 1 : f;
            s->reverses = j;
            s->factor = f;
            s->duration_ms = duration * f;
            if (delay < 0)
                s->delay_ms = delay * f;
        }
    }
    // Rule 1, for each named longhand no live record of which goes on.
    FProps carried;
    os64_memset(&carried, 0, sizeof(carried));
    for (int32_t j = 0; j < c->nold; j++)
        if (live(c->old[j].state) && c->fate[j] == F_TR_KEEP)
            f_props_add(&carried, c->old[j].prop);
    for (int p = 0; p < GARB_NPROPS; p++) {
        if (item[p] < 0 || f_props_has(&handled, (garb_prop_t)p) || f_props_has(&carried, (garb_prop_t)p) ||
            f_props_has(c->skip, (garb_prop_t)p) || f_props_has(c->stale, (garb_prop_t)p) ||
            f_value_same((garb_prop_t)p, c->before, c->after))
            continue;
        double duration, delay;
        garb_easing_t easing;
        item_timing(tr, item[p], &duration, &delay, &easing);
        // A finished record whose end is the new value lays that end into
        // `before` (f_transitions_before), so `before` already equals
        // `after` for it; an outdated one lays nothing, and a change from
        // the value its element took since starts one.
        if ((duration > 0 ? duration : 0) + delay <= 0 ||
            !f_interpolates((garb_prop_t)p, c->before, c->after, c->alloc, c->ctx))
            continue;
        c->starts[c->nstarts++] = (FTrStart){.prop = (garb_prop_t)p, .reverses = -1, .factor = 1,
                                             .duration_ms = duration, .delay_ms = delay, .easing = easing};
    }
}
