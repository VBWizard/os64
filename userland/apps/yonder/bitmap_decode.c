// createImageBitmap(blob)'s pictures (dom/canvas.h, os64_dom_bitmap_decode_t).
//
// A window's are decoded on two threads of their own so a page's picture
// never waits for them. The thread owns the bytes and the pixels until the
// window reaps its result; cancellation hands their disposal to the pool.
//
// A web worker's are decoded on the worker's own thread, which no picture
// waits for, when it asks how one is getting on: the pool above is one
// thread's to reap. The worker's next task waits for the decode.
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
// when its charge fits beside those already running, from a worker's taking
// it to its reaping; one over BUDGET by itself is no picture.
//
// Outside the budget are the bytes of jobs that wait, which s_decoder.inputs
// counts with the running ones' and holds under BUDGET as well, and the
// pixels of those reaped and not yet released. A finished job is left with
// the pool, its charge standing, until the window asks for one that is
// finished too, so what is reaped together was all inside the budget.
//
// A web worker's binding hands over one at a time, and each is held to BUDGET.

typedef struct {
    // Two, the window until it releases the job and the pool until it is
    // reaped or disposed of, so that `finished` can be read whatever a pool
    // that failed has done with the rest. A web worker's own has one.
    int holders;
    bool finished;          // the decoding thread's last word, read by the window
    // The pool's until reaped, and then the window's.
    uint8_t *input;         // NULL once decoded, and for a file refused by its header
    os64_image_t image;
    bool ok;
    // Set before the pool has it.
    size_t length, memory;
    // The window's alone.
    os64_work_id_t id;
    bool reaped;
} Decode;

static struct {
    os64_work_pool_t *pool;
    int64_t window;
    uint32_t bit;
    uint64_t last_owner;
    unsigned jobs;          // not yet released
    size_t inputs;          // their files' bytes together
} s_decoder;

// A picture damaged past its first rows is shown in an img and is no bitmap:
// `why` is what was missing.
static void decode(Decode *d)
{
    os64_image_told_t told;
    os64_image_status_t status = os64_image_decode_within(d->input, d->length, d->memory, &d->image, &told);
    os64_free(d->input);
    d->input = NULL;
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
    if (__atomic_sub_fetch(&d->holders, 1, __ATOMIC_ACQ_REL) == 0) os64_free(d);
}

// The pool's hold, ended by the pool or, for a job reaped, by the window.
static void discard(void *opaque, void *product)
{
    (void)product;
    Decode *d = opaque;
    os64_image_free(&d->image);
    os64_free(d->input);
    let_go(d);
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

static Decode *create(int holders, const uint8_t *bytes, size_t length, size_t memory)
{
    Decode *d = os64_calloc(1, sizeof(*d));
    uint8_t *input = d != NULL && length != 0 ? os64_malloc(length) : NULL;
    if (d == NULL || (input == NULL && length != 0)) {
        os64_free(d);
        return NULL;
    }
    if (length != 0) os64_memcpy(input, bytes, length);
    *d = (Decode){.holders = holders, .input = input, .length = length, .memory = memory};
    return d;
}

static void *submit(uint64_t *owner, const uint8_t *bytes, size_t length)
{
    size_t memory;
    charge(bytes, &length, &memory);
    if (s_decoder.jobs == MAX_JOBS || length > BUDGET - s_decoder.inputs) return NULL;
    if (s_decoder.pool == NULL)
        s_decoder.pool = os64_work_pool_create_named(WORKERS, BUDGET, s_decoder.window, s_decoder.bit, "bitmap-decode");
    if (s_decoder.pool == NULL || os64_work_pool_error(s_decoder.pool)) return NULL;
    if (*owner == 0) *owner = ++s_decoder.last_owner;
    Decode *d = create(2, bytes, length, memory);
    if (d == NULL) return NULL;
    os64_work_t work = {.run = run, .release = discard, .job = d, .reserve = sizeof(*d) + length + memory};
    d->id = os64_work_submit(s_decoder.pool, &work);
    if (d->id == 0) {
        os64_free(d->input);
        os64_free(d);
        return NULL;
    }
    s_decoder.jobs++;
    s_decoder.inputs += length;
    return d;
}

static int poll(void *handle, draw2d_surface_t *pixels)
{
    Decode *asked = handle;
    os64_work_id_t id;
    int64_t verdict;
    void *job, *product;
    if (!asked->reaped && __atomic_load_n(&asked->finished, __ATOMIC_ACQUIRE)) {
        while (os64_work_reap(s_decoder.pool, &id, &verdict, &job, &product)) {
            Decode *d = job;
            d->reaped = true;
        }
    }
    // One finished and not yet to be reaped: the pool rings when it is.
    if (!asked->reaped) return os64_work_pool_error(s_decoder.pool) ? -1 : 0;
    return decoded(asked, pixels);
}

static void release(void *handle)
{
    Decode *d = handle;
    s_decoder.jobs--;
    s_decoder.inputs -= d->length;
    if (d->reaped) discard(d, NULL);
    else os64_work_cancel(s_decoder.pool, d->id);
    let_go(d);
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
    return create(1, bytes, length, memory);
}

static int here_poll(void *handle, draw2d_surface_t *pixels)
{
    Decode *d = handle;
    if (d->input != NULL) decode(d);
    return decoded(d, pixels);
}

static void here_release(void *handle)
{
    discard(handle, NULL);
}

const os64_dom_bitmap_decode_t yonder_bitmap_decode_here_ops = {here_submit, here_poll, here_release};
