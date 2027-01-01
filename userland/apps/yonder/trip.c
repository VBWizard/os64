// trip.c — a navigation's fetch, run on a worker (trip.h).

#include "trip.h"
#include "image/image.h"
#include "media.h"
#include "net_record.h"
#include "os64/gui.h"
#include "os64/mem.h"
#include "os64/str.h"

// What the leg's face needs, alive for the run: the mailbox, and the pool's
// own cancellation predicate — the only one, so that Stop, a new
// navigation, the close box and the pool's own failures all reach a fetch,
// a question and a post alike.
typedef struct {
    yonder_trip_t *trip;
    bool (*cancelled)(void *ctx);
    void *ctx;
} Run;

static bool run_cancelled(void *ctx)
{
    Run *r = ctx;
    return r->cancelled(r->ctx);
}

static void ring(const yonder_trip_t *trip)
{
    (void)os64_gui_event_ring(trip->window, trip->mail_bell);
}

static void run_progress(void *ctx, const char *sentence)
{
    Run *r = ctx;
    yonder_mail_progress(r->trip->mail, sentence);
    ring(r->trip);
}

// Asked mid-fetch, on this worker, by libfetch's downgrade hop: the window
// asks the person and the answer comes back down the mailbox's pipe.
static bool run_confirm(void *ctx, const char *question, bool security, const char *refused)
{
    (void)security;             // every question here is answered by a person, freshly
    (void)refused;              // the fetch's own reason says why it stopped
    Run *r = ctx;
    uint32_t number = yonder_mail_ask(r->trip->mail, question);
    ring(r->trip);
    return yonder_mail_wait(r->trip->mail, number, r->cancelled, r->ctx);
}

// A frame's load asks nobody (trip.h): any question is answered no, at
// once, and counted.
static uint64_t s_frame_questions;
static bool frame_confirm(void *ctx, const char *question, bool security, const char *refused)
{
    (void)ctx;
    (void)question;
    (void)security;
    (void)refused;
    __atomic_add_fetch(&s_frame_questions, 1, __ATOMIC_RELAXED);
    return false;
}

uint64_t yonder_trip_frame_questions(void)
{
    return __atomic_load_n(&s_frame_questions, __ATOMIC_RELAXED);
}

int64_t yonder_trip_run(void *job, bool (*cancelled)(void *ctx), void *ctx, void **out)
{
    (void)out;                  // no product: the verdict rides the mailbox
    yonder_trip_t *trip = job;
    Run r = {trip, cancelled, ctx};
    // Not way_leg, which reads the session's agent: Settings may be writing
    // it on the window's thread while this runs.
    way_leg_t leg = way_leg_as(trip->session, trip->agent, trip->identity);
    leg.metadata = trip->metadata;
    os64_strcopy(leg.referrer, sizeof(leg.referrer), trip->referrer);
    leg.policy = trip->policy;
    leg.face = trip->frame != NULL ? (way_face_t){&r, frame_confirm, run_cancelled, NULL}
                                   : (way_face_t){&r, run_confirm, run_cancelled, run_progress};
    leg.pictures = OS64_IMAGE_ACCEPT;
    leg.sounds = trip->sounds ? yonder_media_sounds() : NULL;
    leg.frame = trip->frame;
    leg.tap = yonder_net_tap_calls(trip->tap);

    yonder_verdict_t verdict;
    os64_memset(&verdict, 0, sizeof(verdict));
    way_opening_t o;
    if (!way_open(&leg, trip->url, trip->has_request ? &trip->request : NULL, &o, &verdict.fetch)) {
        // No page: libway's sentence says what there was instead, and for
        // a frame which rule refused it, if one did.
        os64_strcopy(verdict.reason, sizeof(verdict.reason), leg.status);
        verdict.cookies_short = leg.cookies_short;
        verdict.offer = leg.offer;
        verdict.no_content = leg.no_content;
        if (trip->frame != NULL) {
            verdict.frame = trip->frame->verdict;
            os64_strcopy(verdict.frame_at, sizeof(verdict.frame_at), trip->frame->at);
        }
        yonder_mail_post_verdict(trip->mail, &verdict);
        ring(trip);
        return 0;
    }
    yonder_mail_post_head(trip->mail, &o.head);
    ring(trip);
    // A picture or a sound asked for by itself: the window writes the page
    // that shows or plays it, and fetches it as it fetches any, so its
    // bytes are not read here.
    if (o.head.body == WAY_BODY_IMAGE || o.head.body == WAY_BODY_MEDIA) {
        verdict.page = true;
        verdict.fetch = OS64_FETCH_OK;
        verdict.cookies_short = leg.cookies_short;
        os64_fetch_close(o.fetch);
        yonder_mail_post_verdict(trip->mail, &verdict);
        ring(trip);
        return 1;
    }
    // The body, a chunk at a time. A post that cannot find room waits, and
    // while it waits nothing is read from the socket: a window that parses
    // slower than the wire delivers slows the wire.
    uint8_t buf[YONDER_STREAM_CHUNK];
    for (;;) {
        int64_t n = way_read(&leg, &o, buf, sizeof(buf));
        if (n <= 0)
            break;
        if (!yonder_mail_post(trip->mail, buf, (size_t)n, cancelled, ctx)) {
            os64_fetch_close(o.fetch);
            return -1;
        }
        ring(trip);
    }
    verdict.page = true;
    verdict.fetch = os64_fetch_status(o.fetch);
    os64_strcopy(verdict.reason, sizeof(verdict.reason), os64_fetch_reason(o.fetch));
    verdict.cookies_short = leg.cookies_short;
    os64_fetch_close(o.fetch);
    yonder_mail_post_verdict(trip->mail, &verdict);
    ring(trip);
    return 1;
}

void yonder_trip_release(void *job, void *product)
{
    (void)product;
    yonder_trip_t *trip = job;
    if (trip != NULL) {
        os64_page_request_free(&trip->request);
        yonder_mail_drop(trip->mail);
        yonder_net_tap_done(trip->tap);
        os64_free(trip->frame);
        os64_free(trip);
    }
}
