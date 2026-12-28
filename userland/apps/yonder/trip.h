#ifndef YONDER_TRIP_H
#define YONDER_TRIP_H

// A navigation's job on the work pool (YONDER.md § Y3, DOM_D4.md): the
// FETCH, on a worker, with a face that reaches the window only through the
// mailbox. The page's head, its body in chunks and the fetch's verdict go
// down the same mailbox; the window parses them on its own thread, because
// the thread that parses a page is the thread that will run its scripts
// (DOM.md ruling 5). The job has no product: everything it has to say
// travels before it returns.

#include "jobs.h"
#include "mail.h"
#include "way/way.h"

// The job's input. Owned by the pool from submit until release.
typedef struct {
    uint32_t kind;                  // YONDER_JOB_TRIP, or YONDER_JOB_FRAME for a frame's
    yonder_mail_t *mail;            // one reference, the job's
    const way_session_t *session;   // the browser's identity, read-only
    // The agent to send and its preset's lines, read on the window's thread
    // when the job was made: Settings may change the session's while the
    // job runs.
    const char *agent;
    const way_identity_t *identity;
    // Who started the navigation, and from which page's origin
    // (way_metadata_navigation): every hop's Fetch Metadata, and the
    // `Origin` of one that is a POST.
    way_metadata_t metadata;
    int64_t window;                 // rung when there is mail
    uint32_t mail_bell;
    char url[OS64_FETCH_URL_MAX];
    // A form being sent: the job's own copy, so a POST's body lives exactly
    // as long as the job that sends it. (The window keeps its own copy for
    // the page that arrives, whose arrival no longer coincides with this
    // job's end.)
    os64_page_request_t request;
    bool has_request;
    // The page it was asked for from, or "", and the referrer policy it was
    // asked under, which say each hop's Referer (way_leg_t).
    char referrer[OS64_FETCH_URL_MAX];
    way_policy_t policy;
    // The page that arrives can play a sound (scripts and Modern Web on, as
    // its stream captures them), so a sound asked for by itself is a page
    // (way_leg_t.sounds); otherwise it is a file to save, as before.
    bool sounds;
    // A FRAME'S LOAD (YONDER_JOB_FRAME), NULL for a page's: the chain the
    // window filled and what way_open found against it (way_leg_t.frame),
    // the job's own, freed by its release. The verdict carries the finding
    // to the window. A frame's load asks nobody: its face confirms nothing
    // (a downgrade is declined without a question) and says no progress.
    way_frame_load_t *frame;
    // What hears its requests and their answers for the record's messages
    // (net_record.h), NULL for nothing: the job's own hold, let go by its
    // release.
    struct yonder_net_tap *tap;
} yonder_trip_t;

// 1 when a page's bytes all went down the mailbox, 0 when there was no page
// (the verdict says why), -1 when cancelled part way.
int64_t yonder_trip_run(void *job, bool (*cancelled)(void *ctx), void *ctx, void **out);
// Frees the job: the pool calls it for a job it cancelled, the window for
// one it reaped. There is no product.
void yonder_trip_release(void *job, void *product);
// How many times a frame's load was asked to confirm something, since the
// program started: libway asks a frame's load nothing, so it stays 0, and
// a question that did come is answered no.
uint64_t yonder_trip_frame_questions(void);

#endif
