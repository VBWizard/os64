#ifndef YONDER_NET_RECORD_H
#define YONDER_NET_RECORD_H

// THE NETWORK RECORD (yonder.conf's `diagnostics_network`, REPLAY.md § 1):
// what a page's requests sent and what came back, kept beside its page
// record as `<name>.net/`, one file a message and an index. A MESSAGE is one
// request on the wire and its answer: a redirect's each hop is one, and so
// is a preflight. It holds session keys and whatever a form sent, which is
// why it has a setting of its own.
//
// TWO THREADS AND ONE LOCK. The record's NET is the window's; each request's
// job holds a TAP of it, which libfetch calls on the job's thread
// (os64_fetch_tap_t) as the request goes and its answer comes. The NET has
// one lock, a leaf: a tap's call takes it to number a message and publish
// it in the same hold, and to copy what it was handed into the message's
// storage; the window takes it to copy a message out, then lets it go
// before it renders or writes anything. Nothing but copying runs under it.
// So the window can write a message that is still under way, which is what
// a record taken while an answer hangs needs.
//
// What the NET holds is bounded by its caps: a message stays until the NET
// goes, and a tap outlives its job only while a message points at it.
//
// A message's storage is ONE allocation made when its request begins,
// sized by the caps below, and freed once the window has written its end:
// nothing a long body sends makes it grow, and a piece costs a copy.
//
// Pure: no clock of its own (the NET is handed one), no files (the window's
// writer is handed the text).

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "fetch/fetch.h"

// What is shown of each body, and of each head; what a record's folder may
// hold, in messages and in bytes. Past one, a message is counted and not
// kept.
#define YONDER_NET_BODY_SHOWN ((size_t)16 * 1024)
#define YONDER_NET_HEAD_SHOWN ((size_t)32 * 1024)
#define YONDER_NET_MESSAGES_MAX 2000u
#define YONDER_NET_BYTES_MAX ((uint64_t)16 * 1024 * 1024)
// Of those bytes, the index's: the messages' files take the rest, and an
// index past it lists the messages that fit and says how many it does not.
#define YONDER_NET_INDEX_ROOM ((size_t)1024 * 1024)
// What is kept of a failure's sentence.
#define YONDER_NET_WHY_MAX 512

// Who asked for a request: the words a message's file and the index use.
typedef enum {
    YONDER_NET_DOCUMENT,        // the page's own
    YONDER_NET_FRAME_DOCUMENT,  // a frame's
    YONDER_NET_FORM,            // a form sent: the page the answer is
    YONDER_NET_FETCH,
    YONDER_NET_XHR,
    YONDER_NET_MODULE,          // a module script's
    YONDER_NET_SCRIPT,          // a classic script's `src`
    YONDER_NET_SHEET,
    YONDER_NET_PICTURE,
    YONDER_NET_FONT,
    YONDER_NET_MEDIA,
    YONDER_NET_BEACON,          // navigator.sendBeacon's
    YONDER_NET_ICON,            // the page's own icon
    YONDER_NET_ASKERS
} yonder_net_asker_t;
const char *yonder_net_asker_name(yonder_net_asker_t asker);

typedef struct yonder_net yonder_net_t;
typedef struct yonder_net_tap yonder_net_tap_t;

// A record's NET, its navigation begun at `began_us` on `now_us`'s clock,
// which each message's times are read from. NULL on no memory.
yonder_net_t *yonder_net_new(int64_t began_us, int64_t (*now_us)(void));
// The record's hold let go: nothing more is kept (as after its last write
// began), and the NET goes when the last tap's job has let go of its own.
// Any thread may be the last.
void yonder_net_drop(yonder_net_t *net);

// A request's tap, made with its job: `asker`, and what its answers'
// bodies are, `body_note` NULL to show them to the cap, or the sentence
// said instead (where the bytes are kept, or that they are not). NULL for
// no NET, on no memory, or once the record has let go or its last write
// has begun: the request then goes unrecorded. The job holds it until
// yonder_net_tap_done, and touches it not at all after. Any thread.
yonder_net_tap_t *yonder_net_tap(yonder_net_t *net, yonder_net_asker_t asker, const char *body_note);
// A new tap of the same NET, asker and words, for another request of the
// same holder's (a media element's each Range request), from a tap still
// held. NULL for NULL, on no memory, and once the record has let go or its
// last write has begun. Any thread.
yonder_net_tap_t *yonder_net_tap_like(const yonder_net_tap_t *tap);
// The calls to hand libfetch (os64_fetch_options_t.tap), for this tap's life.
const os64_fetch_tap_t *yonder_net_tap_calls(yonder_net_tap_t *tap);
// The next request this tap hears is a preflight (`on`), or not: said by
// the job's thread before the fetch it is about.
void yonder_net_tap_preflight(yonder_net_tap_t *tap, bool on);
// The number of the last message the tap began, 0 for none (not kept, or
// nothing asked). Any thread.
uint32_t yonder_net_tap_last(yonder_net_tap_t *tap);
// The job lets go: a tap no message points at is freed here. Any thread.
void yonder_net_tap_done(yonder_net_tap_t *tap);

// The window writing what moved: each message whose state changed since its
// last write, as its file's whole text, and the index whole when a
// message's file was written or a number on its last line moved, once a
// message is kept. A message's index row is made with its file, from the
// same copy, so the two agree. `leaving` is the record's last write:
// nothing is numbered once it begins, a message not ended is written as
// "the page left first", and none is written again. A writer answering nonzero has failed: the message is
// counted not kept, or the index is tried again at the next flush. Window
// thread.
typedef struct {
    int64_t (*message)(void *ctx, uint32_t number, const char *text, size_t len);
    int64_t (*index)(void *ctx, const char *text, size_t len);
    void *ctx;
} yonder_net_writer_t;
void yonder_net_flush(yonder_net_t *net, const yonder_net_writer_t *writer, bool leaving);
// Whether a message has ended since the last flush began, or one more was
// not kept (past the count, or for want of memory or a write): an ended
// message's storage is freed at the flush that writes it, and the index
// counts the ones not kept, so the window flushes when this says so and
// not only when the record is written. A request merely asked is not
// owed. False for NULL. Window thread.
bool yonder_net_owed(yonder_net_t *net);

// What the record says of its folder: messages numbered, kept (written
// at least once), and not kept past the count, past the bytes, or for want
// of memory or a write.
typedef struct {
    uint32_t asked, kept, past_count, past_bytes, lost;
} yonder_net_counts_t;
void yonder_net_counts(yonder_net_t *net, yonder_net_counts_t *out);

#endif
