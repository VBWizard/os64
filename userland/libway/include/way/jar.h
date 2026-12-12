#ifndef WAY_JAR_H
#define WAY_JAR_H

// The cookie jar (YONDER.md § Y3b): RFC 6265 as the browsers ship it, one
// per browser, shared by every fetch the browser makes, on whatever thread.
// It knows no clock and no network: hearing a cookie and choosing the ones
// to send each carry the address, whether the connection is encrypted, and
// the time, in seconds since 1970 (UTC).

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "os64/url.h"

#pragma GCC visibility push(default)

// The browsers' limits: past one, the expired go first and then the
// cookie used longest ago (RFC 6265 §5.3 step 12).
#define WAY_COOKIE_BYTES_MAX   4096   // a cookie's name and value together
#define WAY_COOKIES_PER_DOMAIN 180
#define WAY_COOKIES_MAX        3000

// THE MOST ONE REQUEST'S COOKIE LINE TAKES, "Cookie: " through its CR LF
// and a NUL. RFC 6265 § 6.1 asks a browser to KEEP at least 4096 bytes a
// cookie and 50 a domain, which the limits above do; it sets no figure for
// SENDING them, and fifty such cookies are 200 KB no server reads. The
// servers set the figure: Apache's LimitRequestFieldSize and one of
// nginx's large_client_header_buffers are each 8 KB by default, a field
// longer than that is answered 400 ("Request Header Or Cookie Too Large"),
// so a line past this logs nobody in on them either. 8192 keeps the field
// itself (CR LF and NUL aside) at 8189 bytes, inside Apache's 8190.
#define WAY_COOKIE_LINE_MAX    8192

// The most a hop's Referer line takes, "Referer: " through its CR LF and a
// NUL: Chrome and Firefox send an address of at most 4096 bytes there.
#define WAY_REFERER_LINE_MAX   (4096 + 16)

typedef struct way_jar way_jar_t;

// NULL on no memory.
way_jar_t *way_jar_new(void);
void way_jar_free(way_jar_t *jar);

// One Set-Cookie VALUE (the line after "Set-Cookie:"), heard from `from`
// over a connection that was or was not encrypted, at `now`. A cookie the
// rules refuse is dropped without a word: a server gets no answer about
// its cookies, and a person has nothing to do about one.
void way_jar_hear(way_jar_t *jar, const os64_url_t *from, bool encrypted, const char *value,
                  size_t len, int64_t now);

// The cookies a request to `to` carries, as a Cookie header's value
// ("a=1; b=2"), longest path first and then oldest, whole cookies only, at
// most `cap` bytes with the NUL. When they do not all fit, the HttpOnly
// ones are kept first and then the rest, the newest first within each, as
// many as fit (jar.c's pick_to_send says why), still written in that
// order. Answers the length written; `*left_out` (may be NULL) is how many
// would have gone and did not fit.
size_t way_jar_cookies(way_jar_t *jar, const os64_url_t *to, bool encrypted, int64_t now,
                       char *out, size_t cap, int32_t *left_out);

// The same two for a PAGE'S SCRIPT (document.cookie), RFC 6265's "non-HTTP
// API": it reads the cookies a request to `to` would carry less the
// HttpOnly ones (`left_out` as above), and a cookie it sets may not be
// HttpOnly nor have the name, domain and path of an HttpOnly one, host-only
// or not. way.h's way_script_cookie(s) is the page-level door.
void way_jar_script_hear(way_jar_t *jar, const os64_url_t *from, bool encrypted, const char *value,
                         size_t len, int64_t now);
size_t way_jar_script_cookies(way_jar_t *jar, const os64_url_t *to, bool encrypted, int64_t now,
                              char *out, size_t cap, int32_t *left_out);

// How many cookies the jar holds, expired ones included until the jar is
// next asked or told.
int32_t way_jar_count(way_jar_t *jar);

// ── Kept across restarts (YONDER_HONEY_DO.md § 4) ───────────────────────
//
// A FILE OF THE JAR is Netscape's cookies.txt, as curl and wget write it
// (jar.c § Kept across restarts has the format). The jar does no I/O: a
// face reads the file and hands the text in, and asks for the text to
// write. Two windows share one file by READ-MERGE-WRITE: each change to a
// cookie a file keeps (one with an expiry, or one set in such a cookie's
// place, or one let go) is numbered, and a face writing the file reads it
// into a jar of its own, lays this jar's changes over it
// (way_jar_overlay), writes that, tells this jar which changes the file has
// now heard (way_jar_saved), and has this jar follow the file
// (way_jar_follow). What another window wrote stands except where this one
// changed the same cookie (its name, domain, path and host-only flag)
// since, because its change is the newer; what another window let go,
// this one lets go when it next follows the file.

// The longest line a file's reader takes: a cookie's name and value, its
// path and domain at their longest, and the rest of the line.
#define WAY_JAR_LINE_MAX (WAY_COOKIE_BYTES_MAX + OS64_URL_PATH_MAX + OS64_URL_HOST_MAX + 64)

// The longest text way_jar_text writes: its comment lines and
// WAY_COOKIES_MAX lines, each shorter than WAY_JAR_LINE_MAX. Tens of
// megabytes, reached only by a site that sets every cookie the limits
// allow at its longest; a reader that takes less refuses a file a jar
// wrote.
#define WAY_JAR_TEXT_MAX ((size_t)WAY_COOKIES_MAX * WAY_JAR_LINE_MAX + 1024)

// The jar's cookies a file keeps — every one with an expiry not yet passed
// at `now` whose line the reader takes back as the same cookie (so not one
// with a byte in a field that would break its line, nor a domain cookie on
// a single label) — as the file's text, oldest first, under three comment
// lines that say what the file is. os64_malloc'd, `*len` its length; NULL
// on no memory.
char *way_jar_text(way_jar_t *jar, int64_t now, size_t *len);

// What way_jar_read made of a file: lines read as cookies, lines refused
// (malformed, longer than WAY_JAR_LINE_MAX, or refused by the rules a
// Set-Cookie is held to), and whether memory ran out on the way. A
// comment, a blank line, a session line and an expired one are none of
// these.
typedef struct {
    int32_t read, refused;
    bool short_of_memory;
} way_jar_read_t;

// A file's text into the jar, each line held to the rules a Set-Cookie
// is (prefixes, domains, sizes), a malformed line skipped, and the jar
// held to its limits once every line is in. A cookie the jar has a change
// to of its own that no file has heard is left as the jar has it. A cookie
// read replaces its namesake and keeps its age; one new to the jar is its
// newest, and its least recently used. What is read is no change a file
// has still to hear; a kept cookie the limits let go is one (the file is
// told it is gone). `report` may be NULL.
void way_jar_read(way_jar_t *jar, const char *text, size_t len, int64_t now, way_jar_read_t *report);

// The same, with the text as the whole of what a file keeps: after it, a
// cookie a file keeps (way_jar_text's) that the jar has no change to of
// its own and no line named is let go (another window let it go, or
// cleared the file), and only then are the limits held, so a line that
// takes a stale cookie's place is not let go for it. Nothing is let go for
// want of a line when memory ran out on the way, nor while the jar refuses
// cookies.
// Session cookies, and those no line can hold, are the jar's alone and
// stay.
void way_jar_follow(way_jar_t *jar, const char *text, size_t len, int64_t now, way_jar_read_t *report);

// The number of the jar's latest change a file has to hear, 0 for none
// since it was made. A face compares it with the number it last saved.
uint64_t way_jar_changes(way_jar_t *jar);

// `from`'s changes numbered `through` and below, laid over `to` (a face's
// own jar, read from the file), oldest first: each cookie set in `from`
// replaces its namesake in `to`, keeping the namesake's age (one new to
// `to` is its newest, so the new ones keep their order of age), or removes
// it when it is a session cookie now (or is expired at `now`), and each
// one `from` let go is removed; then `to` is held to the limits. False
// when memory ran out with `to` laid over only in part, which is no text
// to write, and when `to` is `from` or either is NULL.
bool way_jar_overlay(way_jar_t *to, way_jar_t *from, uint64_t through, int64_t now);

// A file has heard the jar's changes numbered `through` and below.
void way_jar_saved(way_jar_t *jar, uint64_t through);

// Every cookie, and every change a file had still to hear, let go. A
// face empties the file itself. A watched jar tells its links each cookie
// let go (§ Linked windows below), so the windows linked to this one clear
// theirs too, by the cookie.
void way_jar_clear(way_jar_t *jar);

// ── Linked windows (WINDOW_OPEN.md § 8) ─────────────────────────────────
//
// A WINDOW AND THE WINDOWS IT OPENED, OR THAT OPENED IT, tell each other
// every change to a cookie over their link, beside the file: a session
// cookie never reaches the file, and a kept one reaches it a second later
// at most. The link's numbering is the jar's own, apart from the file's,
// which skips session cookies and is reset by every save. Each change the
// jar makes, or applies from a link, takes the next STAMP; a face keeps,
// for each link, the stamp it has told that link through (its cursor), and
// asks for what is newer (way_jar_tell), which the other window's jar
// applies (way_jar_apply). A change applied from a link carries that
// link's number, `from`, and is told to every other link and never back to
// its own: links form a tree, so nothing comes round again.
//
// What is told: a cookie stored (a replacement by the same value too, which
// the other jar lets go by), a site's removal, a cookie let go past a
// limit (the other jar, counting its own uses, would let go of another),
// stamped ahead of the set that caused it, each cookie Clear lets go, and
// a cookie past its expiry whose latest change a link may not have heard
// (that link holds the version before, which its clock does not let go).
// What is not: the expiry of a cookie every link has heard (each jar
// purges it by the same clock), and what a jar learns from the file
// (every window follows the file itself).
//
// AN APPLIED CHANGE IS NUMBERED FOR THE FILE as the jar's own change is,
// when the file keeps it, so the receiver's next following of a file the
// sender has not yet written does not put the older value back.
//
// THE ORDER AROUND A SAVE: a face tells every live link what it has not
// heard before it writes the file, and applies what its links have told
// it before it writes. Then a window's save never writes a value older
// than one a linked window has saved, but for one case: a change still on
// its way when the other window saves. That window writes the older value,
// the sender takes it back at its next following, and the next save of the
// window that wrote it puts the newer value back, a second later at most
// (DEBTS.md, a cookie changed twice within a second). A tell that cannot be
// queued does not hold the save back: a file held behind a stalled window
// loses more on a crash than that second does.

// The most one change takes on a link: a `cap` of this much lets
// way_jar_tell tell every change.
#define WAY_JAR_CHANGE_MAX (27 + WAY_COOKIE_BYTES_MAX + (OS64_URL_HOST_MAX - 1) + (OS64_URL_PATH_MAX - 1))

// Start stamping changes, for a window whose first link exists. Each cookie
// the file does not hold at `now` (a session cookie, one whose line the
// file's reader would not take back, a change no file has heard; with
// `whole`, every cookie, for a window whose file holds none) is stamped
// now, and so is each removal no file has heard, so a link told from stamp
// 0 hears what the file would not tell the other window. `ring(ctx)` is
// called with no lock held, by whichever thread made the change, at the
// first change after each tell: a thread choosing a request's cookies, or
// following the file, makes one when it lets a cookie go (an expiry no
// link has heard, a limit held). One more call may come after
// way_jar_unwatch, from a thread that changed the jar just before, so
// `ctx` must outlive the jar. Watching a watched jar changes only the
// ring. False on no memory, the jar not watched.
bool way_jar_watch(way_jar_t *jar, bool whole, int64_t now, void (*ring)(void *), void *ctx);
// The last link has ended: the stamps, and the removals kept to be told,
// go.
void way_jar_unwatch(way_jar_t *jar);
// The latest stamp, read without the lock: a link whose cursor is here
// has heard everything.
uint64_t way_jar_tells(const way_jar_t *jar);
// How many removals the jar let go without telling them, since it was
// made: past WAY_COOKIES_MAX waiting to be told, the one stamped longest
// ago, or one there was no memory to keep. A linked window keeps each such
// cookie until its own rules or the file let it go.
uint64_t way_jar_forgotten(way_jar_t *jar);

// The changes stamped after `after`, as bytes into `out`, at most `cap`,
// those from link `skip` left out (0 leaves none out), in stamp order: a
// cookie a limit let go for a set is stamped ahead of the set, so however
// the changes are cut into tells its removal arrives first and the other
// jar lets go of the same one. `*through` is the stamp they cover through:
// what was stamped after `after` up to it is in the bytes, was `skip`'s,
// or waits no longer (a later change took its place). A change that does
// not fit ends the bytes before it, `*through` short of way_jar_tells; one
// may not fit in a `cap` under WAY_JAR_CHANGE_MAX. A jar not watched tells
// nothing, `*through` at `after`; one refusing cookies tells nothing,
// `*through` its latest stamp. Answers the length.
size_t way_jar_tell(way_jar_t *jar, uint64_t after, uint8_t skip, uint8_t *out, size_t cap,
                    uint64_t *through);

// What one way_jar_apply did: cookies set or replaced, removed, the ones
// that changed nothing (a set equal to the jar's cookie in every field,
// a removal of one the jar does not hold), the ones dropped (by a jar
// refusing cookies, a set past its expiry with no namesake here, or for
// want of memory, which `short_of_memory` says), and cookies of this jar's
// own let go past a limit after.
typedef struct {
    int32_t set, removed, same, dropped, evicted;
    bool short_of_memory;
} way_jar_applied_t;

// Bytes way_jar_tell wrote, from link `from` (1 or more), laid over this
// jar at `now`: each set in place of its namesake, keeping the namesake's
// age, or new with the age it was told; each removal of the cookie it
// names; a set already past its expiry, a removal of its namesake. The
// jar's expired cookies go first, as before a hear. What changes is
// stamped for the jar's other links; what changes nothing is stamped for
// none and rings nothing. The jar's limits hold after each set, what they
// let go stamped ahead of it. False, with nothing changed, for bytes that
// break the format (jar.c § Linked windows: a peer that writes them is a
// broken build), or `from` 0. `counts` may be NULL.
bool way_jar_apply(way_jar_t *jar, const uint8_t *bytes, size_t length, uint8_t from, int64_t now,
                   way_jar_applied_t *counts);
// How many changes bytes way_jar_tell wrote hold, or -1 when they break the
// format way_jar_apply refuses. It reads only its arguments, so any thread
// may ask.
int32_t way_jar_tell_changes(const uint8_t *bytes, size_t length);

// Every live link has heard through `oldest`: the removals stamped at or
// before it are forgotten, and a cookie stamped at or before it expires
// untold. Until it is first given, and after an unwatch, no stamp counts
// as heard, so every stamped cookie's expiry is told.
void way_jar_told(way_jar_t *jar, uint64_t oldest);

// `cookies = off`: while `refuse` is true the jar hears no cookie and
// sends none. What it holds stays until it is cleared.
void way_jar_refuse(way_jar_t *jar, bool refuse);
// Whether it refuses now; a NULL jar, which keeps nothing, does.
bool way_jar_refusing(way_jar_t *jar);

// RFC 6265 §5.1.1: a cookie date, read the forgiving way. False when it is
// not one.
bool way_cookie_date(const char *text, size_t len, int64_t *epoch);

// The Referer a request to `to` carries from the page at `from`, by the
// browsers' default policy, strict-origin-when-cross-origin: the page's
// whole address (no fragment, no user) to the same scheme, host and port;
// its origin to anywhere else; nothing when an https page's request goes
// to http, or when `from` is not an http or https page. False for nothing.
bool way_referrer(const char *from, const os64_url_t *to, char *out, size_t cap);

// A hop's Cookie and Referer lines, as libfetch's headers_for wants them
// ("Name: value\r\n", NUL-terminated, within `cap`). The cookies come
// first — a login depends on them, not on a Referer — in at most
// WAY_COOKIE_LINE_MAX of `cap`, and the Referer goes only if it fits after
// them. `referrer` may be NULL or "". Answers how many cookies were left
// off for want of room, which a face puts on the page's record: a site
// that sees fewer cookies than it set may see a stranger.
int32_t way_hop_headers(way_jar_t *jar, const char *referrer, const os64_url_t *to,
                        bool encrypted, int64_t now, char *out, size_t cap);

// THE COOKIES A LOAD LEFT OUT, for the page's record: the most any one of
// its requests left out for want of room, and the host that request went
// to. Zeroed, it holds none.
typedef struct {
    int32_t left;
    char host[OS64_URL_HOST_MAX];
} way_cookies_short_t;

// A request to `to` left `left` cookies out (way_hop_headers' answer): kept
// when it is more than `s` holds. Nothing for 0.
void way_cookies_short_note(way_cookies_short_t *s, const os64_url_t *to, int32_t left);

#pragma GCC visibility pop

#endif
