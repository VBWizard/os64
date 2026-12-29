// load_order.h — what a document does next between the end of its parse
// and its `load` (docs/design/pending/LOAD_ORDER.md has the rule, what
// Chrome does, and the table of stages this is).
//
// THE NUMBERS. A queued task has a number (os64_dom_task_number), so "what
// was queued before the parse ended" is a comparison and no clock is asked.
// The document takes a number of its own at the parse's end, at its `async`
// scripts, and after the last of them that ran. Each is taken once and does
// not move, so tasks that queue tasks cannot hold a stage.
//
// One stage machine for the page's own document and for a frame's; the
// caller gathers the facts and does what is answered.
//
// Pure: no os64 headers, so tools/test_load_order_host.sh runs it.

#ifndef YONDER_LOAD_ORDER_H
#define YONDER_LOAD_ORDER_H

#include <stdbool.h>
#include <stdint.h>

typedef enum {
    LOAD_ORDER_NONE,            // parsing, or the load is over: nothing here to do
    LOAD_ORDER_QUEUED,          // what was queued before the parse ended runs
    LOAD_ORDER_INTERACTIVE,     // the readiness moves
    LOAD_ORDER_DEFERRED,        // the deferred scripts, in document order
    LOAD_ORDER_LISTENED,        // DOMContentLoaded was dispatched just now
    LOAD_ORDER_ASYNC,           // the `async` scripts still to run
    LOAD_ORDER_LOAD             // the load, once nothing holds it
} load_order_stage_t;

// Zeroed by a commit, by document.open() and by an abort.
typedef struct {
    uint8_t stage;              // load_order_stage_t
    // The parser waited since the commit, for bytes or for a script, or
    // document.write gave it text. A frame's document for which this is
    // clear passes QUEUED by.
    bool waited;
    uint32_t async_runs;        // load_facts_t.async_runs as DOMContentLoaded was dispatched
    uint64_t number;            // tasks numbered below it run before the stage goes on; 0 for none
} load_order_t;

// The next script of a kind the document waits for.
typedef enum {
    LOAD_SCRIPT_NONE,           // none is left
    LOAD_SCRIPT_OUT,            // its source is still out
    LOAD_SCRIPT_READY,          // it can run now, or be failed
    LOAD_SCRIPT_READY_INLINE    // the same, an inline module (`deferred` alone)
} load_script_t;

typedef struct {
    uint64_t first;             // the number of the document's oldest queued task; UINT64_MAX with none
    load_script_t deferred, async;
    uint32_t async_runs;        // how many `async` scripts of the document have run or failed
} load_facts_t;

typedef enum {
    LOAD_DOES_NOTHING,          // it waits, or has nothing to do: any task of the document's may run
    LOAD_DOES_TASK,             // the oldest queued task, and no other task
    LOAD_DOES_INTERACTIVE,      // the readiness to "interactive", with its event
    LOAD_DOES_DEFERRED,         // the next deferred script
    LOAD_DOES_LISTENERS,        // DOMContentLoaded
    LOAD_DOES_ASYNC,            // the next `async` script in hand
    LOAD_DOES_LOAD              // "complete" and `load`, if nothing else holds them
} load_act_t;

// The parse has ended. `queued`: the document takes the QUEUED stage (the
// page's own does; a frame's when its parser waited).
void load_order_parsed(load_order_t *order, bool queued, uint64_t (*take)(void));

// A document whose DOMContentLoaded was fired by somebody else (libdom,
// inside the call that ended a written document) and whose load is owed.
void load_order_listened(load_order_t *order, uint32_t async_runs);

// What the document does now, the stage moved on past whatever has nothing
// to do. `take` gives the next task number. LOAD_DOES_LOAD is answered
// until the caller zeroes the order.
load_act_t load_order_next(load_order_t *order, const load_facts_t *facts, uint64_t (*take)(void));

// The same question with nothing moved and no number taken.
load_act_t load_order_peek(const load_order_t *order, const load_facts_t *facts);

#endif
