// load_order.c — load_order.h's machine. Pure.

#include "load_order.h"

void load_order_parsed(load_order_t *o, bool queued, uint64_t (*take)(void))
{
    o->number = take();
    o->stage = queued ? LOAD_ORDER_QUEUED : LOAD_ORDER_INTERACTIVE;
}

void load_order_listened(load_order_t *o, uint32_t async_runs)
{
    o->stage = LOAD_ORDER_LISTENED;
    o->async_runs = async_runs;
}

load_act_t load_order_next(load_order_t *o, const load_facts_t *f, uint64_t (*take)(void))
{
    bool earlier;
    switch ((load_order_stage_t)o->stage) {
    case LOAD_ORDER_NONE:
        return LOAD_DOES_NOTHING;
    case LOAD_ORDER_QUEUED:
        if (f->first < o->number)
            return LOAD_DOES_TASK;
        o->stage = LOAD_ORDER_INTERACTIVE;
        // fall through
    case LOAD_ORDER_INTERACTIVE:
        o->stage = LOAD_ORDER_DEFERRED;
        return LOAD_DOES_INTERACTIVE;
    case LOAD_ORDER_DEFERRED:
        // An inline module has the parse's end for its number, so what was
        // queued before that runs first. A deferred script with a `src`
        // was in hand before anything a script of the page queued.
        if (f->deferred == LOAD_SCRIPT_READY_INLINE && f->first < o->number)
            return LOAD_DOES_TASK;
        if (f->deferred == LOAD_SCRIPT_OUT)
            return LOAD_DOES_NOTHING;
        if (f->deferred != LOAD_SCRIPT_NONE)
            return LOAD_DOES_DEFERRED;
        load_order_listened(o, f->async_runs);
        return LOAD_DOES_LISTENERS;
    case LOAD_ORDER_LISTENED:
        // The number is for the scripts in hand now. One that lands later
        // runs as it lands.
        o->number = f->async == LOAD_SCRIPT_READY ? take() : 0;
        o->stage = LOAD_ORDER_ASYNC;
        // fall through
    case LOAD_ORDER_ASYNC:
        earlier = f->first < o->number;
        if (f->async != LOAD_SCRIPT_NONE)
            return earlier ? LOAD_DOES_TASK : f->async == LOAD_SCRIPT_READY ? LOAD_DOES_ASYNC : LOAD_DOES_NOTHING;
        // What the scripts queued runs before the load; what anything else
        // queued since the parse ended waits for it.
        o->number = f->async_runs != o->async_runs ? take() : 0;
        o->async_runs = f->async_runs;
        o->stage = LOAD_ORDER_LOAD;
        // fall through
    case LOAD_ORDER_LOAD:
        // A script connected while the load was held holds it too.
        if (f->async != LOAD_SCRIPT_NONE) {
            o->number = 0;
            o->stage = LOAD_ORDER_ASYNC;
            return load_order_next(o, f, take);
        }
        return f->first < o->number ? LOAD_DOES_TASK : LOAD_DOES_LOAD;
    }
    return LOAD_DOES_NOTHING;
}

// A number above every task's: what a stage that has yet to take one would
// find below it.
static uint64_t last(void)
{
    return UINT64_MAX;
}

load_act_t load_order_peek(const load_order_t *order, const load_facts_t *facts)
{
    load_order_t copy = *order;
    return load_order_next(&copy, facts, last);
}
