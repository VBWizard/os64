#ifndef YONDER_MEDIA_H
#define YONDER_MEDIA_H

// media.h — the sound behind a page's media elements (AUDIO_YONDER.md
// § The pipeline, § The audio thread and the mixer). libdom keeps HTML's
// half of each element and asks this for the rest through its media
// provider (dom/media.h), which yonder.c builds over these calls.
//
// A SESSION is one element's resource: the window opens it, plays,
// pauses, seeks and closes it, and reads its facts; everything slow
// happens on threads of its own. Every session is libmedia's player
// (os64/media_player.h) over the session's bytes, which the window drives:
// for an <audio> the sound alone, for a <video> the sound and the picture,
// which the window asks for at each frame of the display. For any address
// but a file: one, a LOADER thread runs the fetch job, its body streamed
// down a pipe to the player's decoding thread. Its sound is a voice of
// yonder's one output (os64/media_output.h): libmedia's audio thread owns
// /dev/audio and mixes every session that plays.

#include <stdbool.h>
#include <stdint.h>

#include "dom/media.h"
#include "dom/web_audio.h"

extern const os64_dom_audio_decode_t yonder_audio_decode_ops;
void yonder_audio_decode_init(int64_t window, uint32_t bit);
void yonder_audio_decode_shutdown(void);
#include "slow_task.h"
void yonder_audio_graph_trace(yonder_audio_trace_t trace);
void yonder_audio_graph_selected(void *handle, int status);
extern const os64_dom_audio_graph_t yonder_audio_graph_ops;
void yonder_audio_graph_init(void (*notify)(void));
struct os64_media_output *yonder_media_shared_output(void);
#include "os64/media_player.h"
#include "way/cache.h"
#include "way/jar.h"
#include "way/origin.h"

typedef struct yonder_media yonder_media_t;

// What every media request is made with, all of it yonder's, borrowed
// until yonder_media_stop: the browser's cookies, preflight cache and HTTP
// cache, and how a thread tells the window it has news (rings the window's
// media bell; any thread may call it). The agent is each request's own
// (yonder_media_request_t). `fed_quota_picture` and `fed_quota_sound`: the
// quotas of every fed media's buffers (os64_media_fed_quota; 0 for the
// default), from --mse-quota.
typedef struct {
    way_jar_t *jar;
    way_preflight_t *preflight;
    way_cache_t *cache;
    void (*ring)(void);
    uint64_t fed_quota_picture, fed_quota_sound;
} yonder_media_env_t;

// The resource: its absolute address (http, https, data:, blob: or file:),
// the document that asks (the origin its requests ask as, an opaque one
// when its sandbox refuses it an origin; whether mixed content is
// prohibited to them whatever that origin says, way_request_t's
// `prohibits_mixed`; the address its Referer is made from, NULL for none,
// and the document's referrer policy; and its serial), and the element's
// crossorigin; the browser's agent and preset lines as they are chosen
// when it opens (Settings can change them), borrowed for the session's
// life as a script's request borrows them; and a blob: address's entry,
// taken by the caller (BLOB_URLS.md) and borrowed for the call: the
// session holds its own, and NULL is none. `picture`: the element is a
// <video>, whose player decodes the picture too. `element` ("video 2") and
// `named` (the address as the page's record shows it) are what a failure
// is recorded by (yonder_media_failure_take), copied; NULL takes the
// element's kind and the address. `fed`: the session plays a fed media
// (os64/media_fed.h, a page's MediaSource) that it makes and holds the
// page's hold of, so there is nothing to fetch and `url` is never opened.
// `tap`: what hears its requests for the record's messages (net_record.h),
// borrowed for the call: the session takes one of its own like it, and each
// request it makes another. NULL for nothing.
typedef struct {
    const char *url;
    way_origin_t origin;
    bool prohibits_mixed;
    const char *referrer;
    way_policy_t policy;
    uint64_t page;
    os64_dom_media_cors_t cors;
    const char *agent;
    const way_identity_t *identity;
    struct os64_dom_blob *blob;
    bool picture;
    const char *element;
    const char *named;
    bool fed;
    struct yonder_net_tap *tap;
} yonder_media_request_t;

// Once, before the first open; and once as yonder leaves, after the pages
// are gone and before anything in the environment is freed: every session
// is stopped, and it returns once every thread has let go of the sessions
// and the environment.
void yonder_media_start(const yonder_media_env_t *env);
void yonder_media_stop(void);
// Leaving's first half, which yonder_media_stop begins with: every session
// stopped and every player closed, waiting for nothing. Each player's show
// thread then destroys its plane and ends, once its plane is not placed.
void yonder_media_close_players(void);

// The types of sound yonder plays, as a list libway sorts a reply by
// (way_leg_t.sounds), made at yonder_media_start and unchanged after, so
// any thread may read it.
const char *yonder_media_sounds(void);

// NULL when it cannot begin (no memory, no thread, or the program's sound
// output could not be made): the element's network error. Window thread,
// as are all of these.
yonder_media_t *yonder_media_open(const yonder_media_request_t *request);
// The session ends: its threads are told to stop and the window frees it
// once they have (yonder_media_reap). A fed session's fed media is let go
// too (the page's hold; the player lets go of its own at its finish, and
// neither waits on the other). The pointer is dead on return.
void yonder_media_close(yonder_media_t *m);
// A fed session's fed media, for the calls of os64/media_fed.h, until
// yonder_media_close; NULL for any other session.
os64_media_fed_t *yonder_media_fed(yonder_media_t *m);
// Where its player's clock stands, seconds; NaN before the player has
// probed its media, or with no player.
double yonder_media_position(yonder_media_t *m);
void yonder_media_play(yonder_media_t *m);
void yonder_media_pause(yonder_media_t *m);
void yonder_media_seek(yonder_media_t *m, double seconds, uint64_t generation);
void yonder_media_settings(yonder_media_t *m, double gain, bool muted, bool loop);
void yonder_media_facts(yonder_media_t *m, os64_dom_media_facts_t *out);
// Once a session has failed (its facts' `error`), its FAILED media line
// once, into `out`: its address, then media_bytes.h's words for what it
// failed with — `code` the MediaError the page was handed, which libdom
// decides (dom/media.h's `failed`), 0 for the session's own — and what was
// heard of the fetch and from libmedia. False before it has failed, and
// after the line was taken.
bool yonder_media_failure_take(yonder_media_t *m, int code, char *out, size_t cap);
// A <video>'s picture to show at `blank` (wall microseconds, the blank a
// publish now is seen at), `period` the display's: its player's
// (os64_media_player_frame, whose rule the pixels keep). False with `out`
// empty for an <audio>, or with no picture yet.
bool yonder_media_frame(yonder_media_t *m, int64_t blank, int64_t period, os64_media_player_frame_t *out);
// The size a <video>'s pictures are converted to (the fitted rectangle,
// device pixels). Nothing for an <audio>.
void yonder_media_size(yonder_media_t *m, uint32_t width, uint32_t height);
// A session's player's own facts (its pace, clock and counts), for the
// record's reading; false for one with no player yet.
bool yonder_media_player_facts(yonder_media_t *m, os64_media_player_facts_t *out);
// The `i`th open session's line for the record's reading, on how its length
// travelled: its source (file, network or blob, the size, whether ranges
// were answered, the fetches begun), the player's length and when it was set, whether a
// `look` followed, the duration told to libdom and when, and when libdom
// last read it. False past the last session. Window.
bool yonder_media_report(uint32_t i, char *out, size_t cap);
// The `i`th open session's holdings for the record's reading: a video's
// pictures (the decoded and ready queues against their depths, and the
// converted pictures' storage), and a fed session's media (the parser's
// storage, mostly slabs, against the coded frames they hold; the slabs
// kept spare for the next segment, and how many were made and reused; its
// other blocks; and per buffer what
// is buffered, the frames' bytes against the quota, the evictions and the
// append input's storage). False past the last session. Window.
bool yonder_media_holdings(uint32_t i, char *out, size_t cap);
// What the open sessions hold that is counted (the converted pictures'
// storage, and a fed media's slabs, spare slabs and blocks), and how many
// sessions there are: the census's "media". Beside it, in `decoded` and
// `pictures` (either may be NULL), the decoded pictures their players hold
// and those pictures' decoder buffers (os64_media_player_facts_t's
// pictures_bytes), which are FFmpeg's storage and not in the first number.
// Window.
uint64_t yonder_media_bytes(uint32_t *sessions, uint64_t *decoded, uint32_t *pictures);
// The open fed sessions' buffers summed, for the record's MSE block: how
// many, the coded frames they keep against their quotas, and the evictions
// made before appends and the frames' bytes those took. A closed session's
// are gone with it. Window.
typedef struct {
    uint32_t sessions, buffers;
    uint64_t frame_bytes, quota;
    uint64_t evictions, evicted_bytes;
} yonder_media_fed_totals_t;
void yonder_media_fed_totals(yonder_media_fed_totals_t *out);
// A time for the record: seconds to the millisecond, "unknown" for NaN,
// "no end" for infinity (libos64's printf has no floating point).
size_t yonder_media_seconds(double s, char *out, size_t cap);
// A <video>'s player given a plane of `win` (os64/media_player.h § A
// plane), from a thread of its own: the ask waits for the plane to be made,
// the window does not. Asked once, or again once the last ask's thread is
// done (for a plane that ended; the player refuses any other). The verdict
// is the player's facts' `plane_state`, read at the window's next turn.
// False when not asked (an <audio>, no player yet, an ask still running,
// closed) or when its thread could not be started.
bool yonder_media_plane_ask(yonder_media_t *m, int64_t win);
// os64_media_player_plane_want, for a <video> with a player.
void yonder_media_plane_want(yonder_media_t *m, bool want);
// os64_media_player_plane_gap_take, for a <video> with a player; 0 without.
int64_t yonder_media_plane_gap_take(yonder_media_t *m);
// The picture its player's pace last picked, pinned until
// yonder_media_shown_done (os64_media_player_shown). False, `out` empty,
// with none. Every view goes back before the session's close.
bool yonder_media_shown(yonder_media_t *m, os64_media_player_view_t *out);
void yonder_media_shown_done(yonder_media_t *m, os64_media_player_view_t *view);
// That picture for a canvas (dom/media.h's `still`), converted here and now
// at the size asked (os64_media_player_still, whose one wait this thread
// may make). It picks nothing: the caller has asked for the frame first.
// An opaque response among the session's taints its pictures for as long as
// it lives, since a later range may come from elsewhere than the first; a
// file's are the page's to read only where its images are (picture.c).
os64_dom_media_still_answer_t yonder_media_still(yonder_media_t *m, os64_dom_media_still_t *still);
// The converter the stills keep between asks, let go; the next makes one.
void yonder_media_still_rest(yonder_media_t *m);
// canPlayType's answer (0, 1 or 2; dom/media.h), libmedia's.
int yonder_media_can_play(const char *type);
// The window's turn: frees the closed sessions whose threads have ended.
void yonder_media_reap(void);

#endif
