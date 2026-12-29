// createImageBitmap(blob)'s pictures (dom/canvas.h, os64_dom_bitmap_decode_t).
//
// A window's are decoded on two threads of their own so a page's picture
// never waits for them. A job belongs to the window and the pool together,
// and whichever is last to let it go frees what it holds.
//
// A web worker's are decoded on the worker's own thread, which no picture
// waits for, when it asks how one is getting on: the pool above is one
// thread's to call. The worker's next task waits for the decode.
#include "bitmap_decode.h"
#include <image/image.h>
#include <os64/fmt.h>
#include <os64/os64.h>
#include <os64/work.h>

enum {
    WORKERS = 2,
    BUDGET = 256u << 20,        // the most a window's decodes under way hold together, or a worker's one
    MAX_JOBS = 32,              // over every page of the window
};
// A job is charged what it holds at its peak: its bytes, the picture and all
// the decoder's working memory (os64_image_decode_memory, from the file's own
// header). The decode is run within that charge, so a header that lies about
// the picture costs the picture and not the budget. The pool admits a job
// when its charge fits beside those it has admitted; one over BUDGET by
// itself is no picture.
//
// A CHARGE ENDS WHERE ITS BYTES ARE FREED, never where a job is cancelled or
// forgotten: a cancelled job keeps its file until a worker comes to it, and
// a page that has left must not lend the next one memory it still holds.
// The pool's charge therefore stands while a finished picture waits to be
// taken and while the window reads it. No job is reaped, since that would
// end the charge with the picture still held; the window cancels each job it
// is done with, and the pool ends the charge after `discard`.
//
// The files of jobs that wait are outside the pool's budget. s_decoder.inputs
// counts them, with the running ones', and holds them under BUDGET too.
//
// A web worker's binding hands over one at a time, each held to BUDGET, and
// is in none of these counts: they are the window's.

typedef struct {
    // Two for the pool's, the window until it releases the job and the pool
    // until it has disposed of it, so the window can read a picture whatever
    // a pool that failed has done with the job. A web worker's own has one.
    int holders;
    bool pooled;            // in s_decoder's counts
    bool finished;          // the pool's last word: the rest is the window's to read
    uint8_t *input;         // NULL once decoded, and for a file refused by its header
    os64_image_t image;
    bool ok;
    // Set before the pool has it.
    size_t length, memory;
    os64_work_id_t id;      // the window's alone
} Decode;

static struct {
    os64_work_pool_t *pool;
    int64_t window;
    uint32_t bit;
    uint64_t last_owner;
    // Raised by the window before the memory is allocated, lowered by
    // whichever thread has just freed it; both atomically.
    unsigned jobs;
    size_t inputs;          // the bytes of their files together
} s_decoder;

static void free_input(Decode *d)
{
    if (d->input == NULL) return;
    os64_free(d->input);
    d->input = NULL;
    if (d->pooled) __atomic_sub_fetch(&s_decoder.inputs, d->length, __ATOMIC_RELEASE);
}

// A picture damaged past its first rows is shown in an img and is no bitmap:
// `why` is what was missing.
static void decode(Decode *d)
{
    os64_image_told_t told;
    os64_image_status_t status = os64_image_decode_within(d->input, d->length, d->memory, &d->image, &told);
    free_input(d);
    d->ok = status == OS64_IMAGE_OK && told.why == NULL;
}

static int decoded(const Decode *d, draw2d_surface_t *pixels)
{
    if (!d->ok) return -1;
    const os64_image_t *image = &d->image;
    *pixels = (draw2d_surface_t){image->pixels, image->width, image->height, (size_t)image->width * 4,
                                 (size_t)image->width * image->height * 4, DRAW2D_ARGB8_STRAIGHT};
    return 1;
}

static int64_t run(void *opaque, bool (*cancelled)(void *), void *ctx, void **out)
{
    (void)out;
    Decode *d = opaque;
    if (d->input != NULL && !cancelled(ctx)) decode(d);
    __atomic_store_n(&d->finished, true, __ATOMIC_RELEASE);
    return 0;
}

static void let_go(Decode *d)
{
    if (__atomic_sub_fetch(&d->holders, 1, __ATOMIC_ACQ_REL) != 0) return;
    os64_image_free(&d->image);
    free_input(d);
    bool pooled = d->pooled;
    os64_free(d);
    if (pooled) __atomic_sub_fetch(&s_decoder.jobs, 1, __ATOMIC_RELEASE);
}

static void discard(void *opaque, void *product)
{
    (void)product;
    let_go(opaque);
}

// A file whose header says there is no picture here, or one over BUDGET by
// itself, is still a job, of no bytes, so its answer comes as every other's
// does; NULL is for one that may be taken later.
static void charge(const uint8_t *bytes, size_t *length, size_t *memory)
{
    if (os64_image_decode_memory(bytes, *length, memory) != OS64_IMAGE_OK ||
        *length > BUDGET - sizeof(Decode) || *memory > BUDGET - sizeof(Decode) - *length)
        *length = *memory = 0;
}

static Decode *create(bool pooled, const uint8_t *bytes, size_t length, size_t memory)
{
    if (pooled) __atomic_add_fetch(&s_decoder.jobs, 1, __ATOMIC_ACQ_REL);
    Decode *d = os64_calloc(1, sizeof(*d));
    if (d == NULL) {
        if (pooled) __atomic_sub_fetch(&s_decoder.jobs, 1, __ATOMIC_RELEASE);
        return NULL;
    }
    *d = (Decode){.holders = 1, .pooled = pooled, .length = length, .memory = memory};
    if (length == 0) return d;
    if (pooled) __atomic_add_fetch(&s_decoder.inputs, length, __ATOMIC_ACQ_REL);
    d->input = os64_malloc(length);
    if (d->input != NULL) {
        os64_memcpy(d->input, bytes, length);
        return d;
    }
    if (pooled) __atomic_sub_fetch(&s_decoder.inputs, length, __ATOMIC_RELEASE);
    let_go(d);
    return NULL;
}

static void *submit(uint64_t *owner, const uint8_t *bytes, size_t length)
{
    size_t memory;
    charge(bytes, &length, &memory);
    if (__atomic_load_n(&s_decoder.jobs, __ATOMIC_ACQUIRE) == MAX_JOBS ||
        length > BUDGET - __atomic_load_n(&s_decoder.inputs, __ATOMIC_ACQUIRE)) return NULL;
    if (s_decoder.pool == NULL)
        s_decoder.pool = os64_work_pool_create_named(WORKERS, BUDGET, s_decoder.window, s_decoder.bit, "bitmap-decode");
    if (s_decoder.pool == NULL || os64_work_pool_error(s_decoder.pool)) return NULL;
    if (*owner == 0) *owner = ++s_decoder.last_owner;
    Decode *d = create(true, bytes, length, memory);
    if (d == NULL) return NULL;
    d->holders = 2;
    os64_work_t work = {.run = run, .release = discard, .job = d, .reserve = sizeof(*d) + length + memory};
    os64_work_id_t id = os64_work_submit(s_decoder.pool, &work);
    if (id != 0) {
        d->id = id;
        return d;
    }
    d->holders = 1;         // the pool never had it
    let_go(d);
    return NULL;
}

static int poll(void *handle, draw2d_surface_t *pixels)
{
    const Decode *d = handle;
    if (!__atomic_load_n(&d->finished, __ATOMIC_ACQUIRE)) return os64_work_pool_error(s_decoder.pool) ? -1 : 0;
    return decoded(d, pixels);
}

static void release(void *handle)
{
    // The window lets go first, so that the pool's hold is the last and its
    // charge outlives the bytes. A pool that failed may have let go already;
    // it admits nothing more.
    Decode *d = handle;
    os64_work_id_t id = d->id;
    let_go(d);
    os64_work_cancel(s_decoder.pool, id);
}

void yonder_bitmap_decode_init(int64_t window, uint32_t bit)
{
    s_decoder.window = window;
    s_decoder.bit = bit;
}

void yonder_bitmap_decode_shutdown(void)
{
    os64_work_pool_destroy(s_decoder.pool);
    s_decoder.pool = NULL;
}

const os64_dom_bitmap_decode_t yonder_bitmap_decode_ops = {submit, poll, release};

void yonder_bitmap_refusal(char *out, size_t cap, uint32_t width, uint32_t height, const char *why)
{
    if (width || height) os64_snprintf(out, cap, "%ux%u: %s", width, height, why);
    else os64_snprintf(out, cap, "%s", why);
}

static void *here_submit(uint64_t *owner, const uint8_t *bytes, size_t length)
{
    (void)owner;
    size_t memory;
    charge(bytes, &length, &memory);
    return create(false, bytes, length, memory);
}

static int here_poll(void *handle, draw2d_surface_t *pixels)
{
    Decode *d = handle;
    if (d->input != NULL) decode(d);
    return decoded(d, pixels);
}

static void here_release(void *handle)
{
    let_go(handle);
}

const os64_dom_bitmap_decode_t yonder_bitmap_decode_here_ops = {here_submit, here_poll, here_release};
