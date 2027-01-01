// page_keeper.c — the lane that writes a kept page (page_keeper.h).
//
// ONE LOCK AND ONE SEAT. A job is in `waiting` until the thread takes it
// with everything else that waits (a batch). The thread takes batches until
// none waits, then ends; the window joins it when it next needs the seat,
// reaps, or waits. The lock covers the waiting jobs, the counts, the end of
// the seat's thread and the pages' shared half, never a write, a ring or a
// join. A page's index text is the lane's thread's alone: one thread at a
// time fills the seat, and a join stands between two.
//
// A page is held by its record and by each of its jobs, and goes with
// whichever lets go last, on that one's thread.

#include "page_keeper.h"

#include "os64/fmt.h"
#include "os64/io.h"
#include "os64/lock.h"
#include "os64/mem.h"
#include "os64/proc.h"
#include "os64/str.h"
#include "os64/thread.h"

typedef enum { SEAT_EMPTY, SEAT_TAKEN, SEAT_ENDED } SeatState;

struct yonder_page_keeper {
    yonder_page_keeper_ops_t ops;
    os64_lock_t lock;
    yonder_kept_job_t *waiting, *last;
    size_t held;                // bytes of the jobs handed over and not let go
    unsigned out;
    unsigned waits;             // the window thread's
    int64_t thread;             // the window thread's
    SeatState state;
};

struct yonder_kept_page {
    yonder_page_keeper_t *lane;
    char *folder, *html;
    const char *header;
    // The lane's thread's: the index as it will next be written, and its
    // lines.
    char *text;
    size_t text_len, text_cap;
    uint32_t lines;
    // Under the lock.
    yonder_kept_state_t state;
    bool dropped;
};

struct yonder_kept_job {
    yonder_kept_job_t *next;
    yonder_kept_page_t *page;
    size_t held;                // what it counts for in the budget
    bool is_page;               // the page's own bytes, which are an allocation of their own
    char *file, *line;
    void *bytes;                // NULL for a resource that did not come
    size_t n;
};

static char *copy(const char *s)
{
    size_t n = os64_strlen(s) + 1;
    char *c = os64_malloc(n);
    if (c != NULL)
        os64_memcpy(c, s, n);
    return c;
}

static void job_free(yonder_kept_job_t *job)
{
    if (job->is_page)
        os64_free(job->bytes);
    os64_free(job);
}

static void page_free(yonder_kept_page_t *page)
{
    os64_free(page->folder);
    os64_free(page->html);
    os64_free(page->text);
    os64_free(page);
}

// ── The lane's thread ───────────────────────────────────────────────────

// `s` put at the end of the page's index. False on no memory.
static bool index_add(yonder_kept_page_t *page, const char *s)
{
    size_t n = os64_strlen(s);
    if (page->text_cap - page->text_len < n) {
        size_t cap = page->text_cap != 0 ? page->text_cap * 2 : 4096;
        while (cap - page->text_len < n)
            cap *= 2;
        char *more = os64_realloc(page->text, cap);
        if (more == NULL)
            return false;
        page->text = more;
        page->text_cap = cap;
    }
    os64_memcpy(page->text + page->text_len, s, n);
    page->text_len += n;
    return true;
}

static bool write_in(yonder_kept_page_t *page, const char *file, const void *bytes, size_t n)
{
    char path[OS64_PATH_MAX];
    int at = os64_snprintf(path, sizeof(path), "%s/%s", page->folder, file);
    return at > 0 && (size_t)at < sizeof(path) && page->lane->ops.write(path, bytes, n, false);
}

// The job's file written, and its line in the index's text. Answers why
// not, NULL when done.
static const char *job_write(const yonder_kept_job_t *job)
{
    yonder_kept_page_t *page = job->page;
    if (job->is_page)
        return page->lane->ops.write(page->html, job->bytes != NULL ? job->bytes : "", job->n, true)
                   ? NULL : YONDER_KEPT_FAILED_STEP;
    if (job->bytes != NULL && !write_in(page, job->file, job->bytes, job->n))
        return YONDER_KEPT_FAILED_STEP;
    if ((page->text_len == 0 && !index_add(page, page->header)) || !index_add(page, job->line))
        return YONDER_KEPT_NO_MEMORY;
    page->lines++;
    return NULL;
}

static bool page_failed(const yonder_kept_page_t *page)
{
    yonder_kept_state_t now;
    yonder_kept_page_state(page, &now);
    return now.failed != NULL;
}

// The run of one page's jobs that begins at `job`: each written and let go
// in order, then the index that names them, then the page's state told.
// Answers the first job past the run.
static yonder_kept_job_t *run_write(yonder_page_keeper_t *lane, yonder_kept_job_t *job)
{
    yonder_kept_page_t *page = job->page;
    unsigned run = 0;
    uint32_t was = page->lines;
    bool bytes = false;
    while (job != NULL && job->page == page) {
        if (!page_failed(page)) {
            const char *why = job_write(job);
            if (why != NULL)
                yonder_kept_page_fail(page, why);
            else if (job->is_page)
                bytes = true;
        }
        yonder_kept_job_t *next = job->next;
        os64_lock_acquire(&lane->lock);
        lane->held -= job->held;
        os64_lock_release(&lane->lock);
        job_free(job);
        job = next;
        run++;
    }
    bool indexed = false;
    if (page->lines != was && !page_failed(page)) {
        indexed = write_in(page, "index", page->text, page->text_len);
        if (!indexed)
            yonder_kept_page_fail(page, YONDER_KEPT_FAILED_STEP);
    }
    // Told as it is on the disk, whatever was said of the page meanwhile.
    os64_lock_acquire(&lane->lock);
    if (indexed)
        page->state.lines = page->lines;
    if (bytes)
        page->state.bytes = true;
    page->state.out -= run;
    lane->out -= run;
    bool last = page->dropped && page->state.out == 0;
    os64_lock_release(&lane->lock);
    if (last)
        page_free(page);
    return job;
}

static int64_t keeper_main(void *arg)
{
    yonder_page_keeper_t *lane = arg;
    os64_lock_acquire(&lane->lock);
    while (lane->waiting != NULL) {
        yonder_kept_job_t *batch = lane->waiting;
        lane->waiting = lane->last = NULL;
        os64_lock_release(&lane->lock);
        while (batch != NULL)
            batch = run_write(lane, batch);
        if (lane->ops.ring != NULL)
            lane->ops.ring();
        os64_lock_acquire(&lane->lock);
    }
    // Under the hold that saw nothing waiting: a job put there after it
    // finds the seat ended and fills it again (hand_over).
    lane->state = SEAT_ENDED;
    os64_lock_release(&lane->lock);
    return 0;
}

// ── The window's ────────────────────────────────────────────────────────

yonder_page_keeper_t *yonder_page_keeper_new(const yonder_page_keeper_ops_t *ops)
{
    yonder_page_keeper_t *lane = os64_calloc(1, sizeof(*lane));
    if (lane != NULL)
        lane->ops = *ops;
    return lane;
}

unsigned yonder_page_keeper_out(const yonder_page_keeper_t *lane)
{
    if (lane == NULL)
        return 0;
    os64_lock_t *lock = (os64_lock_t *)&lane->lock;
    os64_lock_acquire(lock);
    unsigned out = lane->out;
    os64_lock_release(lock);
    return out;
}

unsigned yonder_page_keeper_waits(const yonder_page_keeper_t *lane)
{
    return lane != NULL ? lane->waits : 0;
}

static SeatState seat_state(yonder_page_keeper_t *lane)
{
    os64_lock_acquire(&lane->lock);
    SeatState state = lane->state;
    os64_lock_release(&lane->lock);
    return state;
}

// Nothing is handed over while the window waits here, so the thread ends
// with nothing left. A join a signal cut short is made again unless the
// seat has ended, which is the last thing its thread says to the lane.
void yonder_page_keeper_wait(yonder_page_keeper_t *lane)
{
    if (lane == NULL || seat_state(lane) == SEAT_EMPTY)
        return;
    while (os64_thread_join((int32_t)lane->thread, NULL) != 0 && seat_state(lane) != SEAT_ENDED)
        os64_yield();
    (void)os64_close((int32_t)lane->thread);        // a join leaves the handle open
    lane->state = SEAT_EMPTY;
}

void yonder_page_keeper_reap(yonder_page_keeper_t *lane)
{
    if (lane != NULL && seat_state(lane) == SEAT_ENDED)
        yonder_page_keeper_wait(lane);
}

void yonder_page_keeper_free(yonder_page_keeper_t *lane)
{
    yonder_page_keeper_wait(lane);
    os64_free(lane);
}

// Room in the budget for `n` bytes more, waited for when there is none.
static void room_made(yonder_page_keeper_t *lane, size_t n)
{
    os64_lock_acquire(&lane->lock);
    bool over = lane->held != 0 && (n > YONDER_PAGE_KEEPER_BYTES || lane->held > YONDER_PAGE_KEEPER_BYTES - n);
    os64_lock_release(&lane->lock);
    if (over) {
        lane->waits++;
        yonder_page_keeper_wait(lane);
    }
}

// The job put last, and a thread there to take it: the one there is, which
// looks again before it ends, or another.
static bool hand_over(yonder_kept_job_t *job)
{
    yonder_kept_page_t *page = job->page;
    yonder_page_keeper_t *lane = page->lane;
    os64_lock_acquire(&lane->lock);
    if (lane->last != NULL)
        lane->last->next = job;
    else
        lane->waiting = job;
    lane->last = job;
    lane->held += job->held;
    lane->out++;
    page->state.out++;
    bool served = lane->state == SEAT_TAKEN;
    os64_lock_release(&lane->lock);
    if (served)
        return true;
    yonder_page_keeper_reap(lane);
    lane->state = SEAT_TAKEN;
    lane->thread = os64_thread_named(keeper_main, lane, "page keeper");
    if (lane->thread >= 0)
        return true;
    // No thread is there, so none but this job waits.
    lane->state = SEAT_EMPTY;
    lane->waiting = lane->last = NULL;
    lane->held -= job->held;
    lane->out--;
    page->state.out--;
    yonder_kept_page_fail(page, YONDER_KEPT_NO_THREAD);
    job_free(job);
    return false;
}

yonder_kept_page_t *yonder_kept_page_new(yonder_page_keeper_t *lane, const char *folder, const char *html,
                                         const char *header)
{
    yonder_kept_page_t *page = lane != NULL ? os64_calloc(1, sizeof(*page)) : NULL;
    if (page == NULL)
        return NULL;
    page->lane = lane;
    page->header = header;
    page->folder = copy(folder);
    page->html = copy(html);
    if (page->folder == NULL || page->html == NULL) {
        page_free(page);
        return NULL;
    }
    return page;
}

void yonder_kept_page_drop(yonder_kept_page_t *page)
{
    if (page == NULL)
        return;
    yonder_page_keeper_t *lane = page->lane;
    os64_lock_acquire(&lane->lock);
    page->dropped = true;
    bool last = page->state.out == 0;
    os64_lock_release(&lane->lock);
    if (last)
        page_free(page);
}

void yonder_kept_page_state(const yonder_kept_page_t *page, yonder_kept_state_t *out)
{
    os64_lock_acquire(&page->lane->lock);
    *out = page->state;
    os64_lock_release(&page->lane->lock);
}

void yonder_kept_page_fail(yonder_kept_page_t *page, const char *why)
{
    os64_lock_acquire(&page->lane->lock);
    if (page->state.failed == NULL)
        page->state.failed = why;
    os64_lock_release(&page->lane->lock);
}

bool yonder_kept_page_bytes(yonder_kept_page_t *page, char *bytes, size_t n)
{
    yonder_kept_job_t *job = NULL;
    if (!page_failed(page)) {
        room_made(page->lane, sizeof(*job) + n);
        job = os64_calloc(1, sizeof(*job));
        if (job == NULL)
            yonder_kept_page_fail(page, YONDER_KEPT_NO_MEMORY);
    }
    if (job == NULL) {
        os64_free(bytes);
        return false;
    }
    *job = (yonder_kept_job_t){.page = page, .held = sizeof(*job) + n, .is_page = true, .bytes = bytes, .n = n};
    return hand_over(job);
}

yonder_kept_job_t *yonder_kept_job_new(yonder_kept_page_t *page, const char *file, size_t line, const void *bytes,
                                       size_t n)
{
    if (page_failed(page))
        return NULL;
    if (bytes == NULL)
        n = 0;
    size_t name = os64_strlen(file) + 1, whole = sizeof(yonder_kept_job_t) + name + line + 1 + n;
    room_made(page->lane, whole);
    yonder_kept_job_t *job = os64_malloc(whole);
    if (job == NULL) {
        yonder_kept_page_fail(page, YONDER_KEPT_NO_MEMORY);
        return NULL;
    }
    char *at = (char *)(job + 1);
    *job = (yonder_kept_job_t){.page = page, .held = whole, .file = at, .line = at + name, .n = n};
    os64_memcpy(job->file, file, name);
    job->line[0] = '\0';
    if (bytes != NULL) {
        job->bytes = at + name + line + 1;
        os64_memcpy(job->bytes, bytes, n);
    }
    return job;
}

char *yonder_kept_job_line(yonder_kept_job_t *job)
{
    return job->line;
}

bool yonder_kept_job_submit(yonder_kept_job_t *job)
{
    return hand_over(job);
}
