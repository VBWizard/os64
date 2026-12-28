// outlive.c — the requests that outlive their page (outlive.h).
//
// THREE LISTS AND ONE LOCK. A job is in `waiting` until a thread takes it,
// with that thread (`running`) until its run returns, then in `finished`
// until the window reaps it. A thread takes jobs until none waits, then
// ends; the window joins it when it next reaps, wants the seat, or
// finishes. The lock covers the lists and the end of a seat's thread, never
// a run, a release, a ring or a join; a seat with no thread is the window
// thread's alone.
//
// A cancelled job stays in the list it is in, its bytes no longer counted:
// its run looks at the flag, and whoever would hand it to the window lets
// it go instead.

#include "outlive.h"

#include "dom/dom.h"
#include "os64/io.h"
#include "os64/lock.h"
#include "os64/mem.h"
#include "os64/proc.h"
#include "os64/thread.h"

typedef struct Out {
    struct Out *next;
    uint64_t id, owner;
    size_t bytes;
    void *job, *product;
    bool cancelled;             // read by the run without the lock
} Out;

typedef enum { SEAT_EMPTY, SEAT_TAKEN, SEAT_ENDED } SeatState;
typedef struct {
    yonder_outlive_t *lane;
    int64_t thread;
    SeatState state;
} Seat;

struct yonder_outlive {
    yonder_outlive_ops_t ops;
    os64_lock_t lock;
    Out *waiting, *running, *finished;
    unsigned held;              // jobs in the three lists
    uint64_t ids;
    Seat seats[YONDER_OUTLIVE_THREADS];
};

static void append(Out **list, Out *o)
{
    while (*list != NULL)
        list = &(*list)->next;
    o->next = NULL;
    *list = o;
}

static void remove_from(Out **list, Out *o)
{
    for (; *list != NULL; list = &(*list)->next)
        if (*list == o) {
            *list = o->next;
            return;
        }
}

static bool is_cancelled(void *ctx)
{
    return __atomic_load_n(&((const Out *)ctx)->cancelled, __ATOMIC_ACQUIRE);
}

static int64_t seat_main(void *arg)
{
    Seat *seat = arg;
    yonder_outlive_t *lane = seat->lane;
    os64_lock_acquire(&lane->lock);
    for (;;) {
        Out *o = lane->waiting;
        if (o == NULL)
            break;
        lane->waiting = o->next;
        append(&lane->running, o);
        os64_lock_release(&lane->lock);
        if (!is_cancelled(o))
            (void)lane->ops.run(o->job, is_cancelled, o, &o->product);
        os64_lock_acquire(&lane->lock);
        remove_from(&lane->running, o);
        append(&lane->finished, o);
        os64_lock_release(&lane->lock);
        if (lane->ops.ring != NULL)
            lane->ops.ring();
        os64_lock_acquire(&lane->lock);
    }
    // Under the hold that saw nothing waiting: a job put there after it is
    // offered this seat again (seat_filled).
    seat->state = SEAT_ENDED;
    os64_lock_release(&lane->lock);
    return 0;
}

yonder_outlive_t *yonder_outlive_new(const yonder_outlive_ops_t *ops)
{
    yonder_outlive_t *lane = os64_calloc(1, sizeof(*lane));
    if (lane == NULL)
        return NULL;
    lane->ops = *ops;
    for (int i = 0; i < YONDER_OUTLIVE_THREADS; i++)
        lane->seats[i].lane = lane;
    return lane;
}

static SeatState seat_state(yonder_outlive_t *lane, const Seat *seat)
{
    os64_lock_acquire(&lane->lock);
    SeatState state = seat->state;
    os64_lock_release(&lane->lock);
    return state;
}

// Waits for a seat's thread to be done with the lane, and empties the seat.
// Only the window thread fills or empties one. A join a signal cut short is
// made again unless the seat has ended, which is the last thing its thread
// says to the lane.
static void seat_empty(yonder_outlive_t *lane, Seat *seat)
{
    while (os64_thread_join((int32_t)seat->thread, NULL) != 0 && seat_state(lane, seat) != SEAT_ENDED)
        os64_yield();
    (void)os64_close((int32_t)seat->thread);        // a join leaves the handle open
    seat->state = SEAT_EMPTY;
}

// The seats whose threads have ended, emptied.
static void seats_joined(yonder_outlive_t *lane)
{
    for (int i = 0; i < YONDER_OUTLIVE_THREADS; i++) {
        Seat *seat = &lane->seats[i];
        if (seat_state(lane, seat) == SEAT_ENDED)
            seat_empty(lane, seat);
    }
}

// Another thread for the lane, when a seat has none working and one can be
// made. Called with the job already waiting: a thread that ends after that
// saw it taken, and one that ended before is joined here for its seat.
static bool seat_filled(yonder_outlive_t *lane)
{
    for (int i = 0; i < YONDER_OUTLIVE_THREADS; i++) {
        Seat *seat = &lane->seats[i];
        SeatState state = seat_state(lane, seat);
        if (state == SEAT_TAKEN)
            continue;
        if (state == SEAT_ENDED)
            seat_empty(lane, seat);
        seat->state = SEAT_TAKEN;
        seat->thread = os64_thread_named(seat_main, seat, "outliving");
        if (seat->thread >= 0)
            return true;
        seat->state = SEAT_EMPTY;
        return false;
    }
    return false;
}

static size_t bytes_of(const Out *list, uint64_t owner)
{
    size_t bytes = 0;
    for (; list != NULL; list = list->next)
        if (list->owner == owner && !list->cancelled)
            bytes += list->bytes;
    return bytes;
}

uint64_t yonder_outlive_submit(yonder_outlive_t *lane, void *job, size_t bytes, uint64_t owner)
{
    if (lane == NULL || bytes > OS64_DOM_OUTLIVING_MAX)
        return 0;
    Out *o = os64_calloc(1, sizeof(*o));
    if (o == NULL)
        return 0;
    os64_lock_acquire(&lane->lock);
    size_t out = bytes_of(lane->waiting, owner) + bytes_of(lane->running, owner) + bytes_of(lane->finished, owner);
    if (lane->held >= YONDER_OUTLIVE_MAX || out + bytes > OS64_DOM_OUTLIVING_MAX) {
        os64_lock_release(&lane->lock);
        os64_free(o);
        return 0;
    }
    uint64_t id = ++lane->ids | YONDER_OUTLIVE_ID;
    *o = (Out){.id = id, .owner = owner, .bytes = bytes, .job = job};
    append(&lane->waiting, o);
    lane->held++;
    os64_lock_release(&lane->lock);
    if (seat_filled(lane))
        return id;
    // With no thread of its own the job waits for one that is there. Asked
    // in one hold: a thread that has taken the job, or has yet to look at
    // what waits, serves it.
    os64_lock_acquire(&lane->lock);
    bool served = true;
    for (const Out *at = lane->waiting; at != NULL; at = at->next)
        if (at == o)
            served = false;
    for (int i = 0; i < YONDER_OUTLIVE_THREADS; i++)
        if (lane->seats[i].state == SEAT_TAKEN)
            served = true;
    if (!served) {
        remove_from(&lane->waiting, o);
        lane->held--;
    }
    os64_lock_release(&lane->lock);
    if (served)
        return id;
    os64_free(o);
    return 0;
}

static void cancel_in(Out *list, uint64_t id)
{
    for (; list != NULL; list = list->next)
        if (id == 0 || list->id == id)
            __atomic_store_n(&list->cancelled, true, __ATOMIC_RELEASE);
}

void yonder_outlive_cancel(yonder_outlive_t *lane, uint64_t id)
{
    if (lane == NULL || id == 0)
        return;
    os64_lock_acquire(&lane->lock);
    cancel_in(lane->waiting, id);
    cancel_in(lane->running, id);
    cancel_in(lane->finished, id);
    os64_lock_release(&lane->lock);
}

bool yonder_outlive_reap(yonder_outlive_t *lane, uint64_t *id, void **job, void **product)
{
    if (lane == NULL)
        return false;
    seats_joined(lane);
    for (;;) {
        os64_lock_acquire(&lane->lock);
        Out *o = lane->finished;
        if (o != NULL) {
            lane->finished = o->next;
            lane->held--;
        }
        os64_lock_release(&lane->lock);
        if (o == NULL)
            return false;
        bool given = !o->cancelled;
        if (given) {
            *id = o->id;
            *job = o->job;
            *product = o->product;
        } else {
            lane->ops.release(o->job, o->product);
        }
        os64_free(o);
        if (given)
            return true;
    }
}

static unsigned count_of(const Out *list)
{
    unsigned n = 0;
    for (; list != NULL; list = list->next)
        n += !list->cancelled;
    return n;
}

unsigned yonder_outlive_out(const yonder_outlive_t *lane)
{
    if (lane == NULL)
        return 0;
    os64_lock_t *lock = (os64_lock_t *)&lane->lock;
    os64_lock_acquire(lock);
    unsigned n = count_of(lane->waiting) + count_of(lane->running) + count_of(lane->finished);
    os64_lock_release(lock);
    return n;
}

// Every finished job let go, and whether any is still waiting or running.
static bool finish_step(yonder_outlive_t *lane)
{
    uint64_t id;
    void *job, *product;
    while (yonder_outlive_reap(lane, &id, &job, &product))
        lane->ops.release(job, product);
    os64_lock_acquire(&lane->lock);
    bool out = lane->waiting != NULL || lane->running != NULL;
    os64_lock_release(&lane->lock);
    return out;
}

// How often the finish looks: a leaving program has nothing else to do,
// and this is the most it stays past its last request.
#define FINISH_LOOK_MS 5

void yonder_outlive_finish(yonder_outlive_t *lane, int64_t until_us)
{
    if (lane == NULL)
        return;
    while (finish_step(lane) && os64_micros() < until_us)
        (void)os64_sleep(FINISH_LOOK_MS);
    os64_lock_acquire(&lane->lock);
    cancel_in(lane->waiting, 0);
    cancel_in(lane->running, 0);
    os64_lock_release(&lane->lock);
    // A seat taken is a thread still in the lane, which ends once nothing
    // waits; its join waits for the run it is in, which looks at the flag.
    for (int i = 0; i < YONDER_OUTLIVE_THREADS; i++) {
        Seat *seat = &lane->seats[i];
        if (seat_state(lane, seat) != SEAT_EMPTY)
            seat_empty(lane, seat);
    }
    (void)finish_step(lane);
    os64_free(lane);
}
