/* ledger.h — where a runtime's script time goes, by kind, for the JS speed
 * ledger (os64_js_ledger_*, os64/js_engine.h). Pure: no engine, no system header.
 * Times are the caller's clock ticks (the TSC, in libjs); a ledger only
 * subtracts and adds them.
 *
 * The ledger is a stack of open frames. A frame is pushed when work of one
 * kind begins and popped when it ends; popping charges the frame's OWN time
 * (its elapsed less its children's elapsed) to its kind, and its elapsed to
 * its parent's children. So the kinds' totals add up to the outermost
 * frames' elapsed exactly, however the frames nest:
 *   ENGINE     the runtime's own time: the interpreter, the engine's C
 *              builtins (sort, regular expressions, JSON, string work) and
 *              whatever else passes no door of its own;
 *   COMPILE    a script, module or bytecode the runtime compiles or reads;
 *   COLLECTOR  a cycle collection;
 *   NATIVE     a call into a host function, by callee;
 *   LAYOUT     style and layout a host forced while answering script.
 * A NATIVE frame's own time is also charged to its callee's row; a LAYOUT
 * frame's elapsed is charged to the nearest open NATIVE frame's row as what
 * that callee forced, which is how "which read forces layout" is answered.
 *
 * The profile's samples are charged interpreter time only: what ENGINE
 * frames gained since the previous sample, never time inside another kind.
 */
#ifndef OS64_JS_LEDGER_H
#define OS64_JS_LEDGER_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum {
    LEDGER_ENGINE,
    LEDGER_COMPILE,
    LEDGER_COLLECTOR,
    LEDGER_NATIVE,
    LEDGER_LAYOUT,
    LEDGER_KINDS
} ledger_kind_t;

/* Frames deeper than this are counted as lost and not timed: their time
 * stays in the frame below them. */
#define LEDGER_DEPTH 128u
/* Callee rows, open-addressed by (function, magic); a callee past a full
 * table is counted in `callees_lost` and its time stays in NATIVE. */
#define LEDGER_CALLEES 1024u
/* Keep the lookup index at most half full. Even when new pairs no
 * longer fit, misses can stop at an empty slot. */
#define LEDGER_SAMPLES 4096u
#define LEDGER_SLOTS (2u * LEDGER_SAMPLES)
#define LEDGER_NAME 64u
#define LEDGER_FILE 128u

typedef struct {
    const void *function;
    int magic;
    bool used;
    uint64_t calls;
    uint64_t self;            /* own time, nested script and layout excluded */
    uint64_t forced;          /* layouts forced inside it */
    uint64_t forced_ticks;    /* their elapsed */
} ledger_callee_t;

/* Where a sample found the interpreter: the running function and its
 * caller, each as a pointer (compared, never followed) and its definition's
 * place. A profile row is both, since a freed function's address can be reused. */
typedef struct {
    const void *function;
    char name[LEDGER_NAME];
    char file[LEDGER_FILE];
    int line, column;
} ledger_place_t;

typedef struct {
    ledger_place_t at, caller;
    uint64_t samples;
    uint64_t ticks;           /* interpreter time charged to it */
    uint64_t dispatch, hits;  /* lazily reset per host dispatch */
} ledger_sample_t;

/* Owned by the runtime once profiling is requested. The index maps
 * (function, caller) to a one-based row number, with zero for empty. */
typedef struct {
    uint16_t index[LEDGER_SLOTS];
    unsigned count;
    ledger_sample_t rows[LEDGER_SAMPLES];
} ledger_profile_t;
_Static_assert(LEDGER_SAMPLES <= UINT16_MAX, "profile row numbers must fit the index");

void ledger_profile_clear(ledger_profile_t *profile);

typedef struct {
    ledger_kind_t kind;
    uint64_t start;
    uint64_t children;
    int callee;               /* row index for NATIVE, -1 otherwise */
    const void *function;     /* NATIVE's key, kept so a reset finds its row again */
    int magic;
} ledger_frame_t;

typedef struct {
    uint64_t self[LEDGER_KINDS];
    uint64_t count[LEDGER_KINDS];
    uint64_t frames_lost;     /* pushed past LEDGER_DEPTH */
    uint64_t callees_lost;    /* native calls past a full callee table */
    uint64_t samples_lost;    /* samples past a full profile table */
    uint64_t samples;         /* samples taken */
    uint64_t resets;          /* ledger_reset calls since it was made */
    unsigned depth;           /* open frames, lost ones included */
    ledger_frame_t stack[LEDGER_DEPTH];
    ledger_callee_t callees[LEDGER_CALLEES];
    ledger_profile_t *profile;
    uint64_t engine_marked;   /* interpreter time at the previous sample */
} ledger_t;

/* Zero every total; open frames stay open, their clocks restarted at now,
 * so a reading begun inside a task counts only what follows. */
void ledger_reset(ledger_t *l, uint64_t now);
void ledger_push(ledger_t *l, ledger_kind_t kind, uint64_t now, const void *function, int magic);
void ledger_pop(ledger_t *l, uint64_t now);
/* Interpreter time so far, the open ENGINE frames' share included. */
uint64_t ledger_engine_live(const ledger_t *l, uint64_t now);
/* One profile sample at `now`: charged the interpreter time since the
 * previous one. Return its row, or NULL when the table is full (counted). */
ledger_sample_t *ledger_sample(ledger_t *l, uint64_t now, const ledger_place_t *at, const ledger_place_t *caller);

#endif
