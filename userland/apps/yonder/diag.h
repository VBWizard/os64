#ifndef YONDER_DIAG_H
#define YONDER_DIAG_H

// ONE PAGE LOAD'S RECORD (YONDER_DIAGNOSTICS.md): what the page asked for
// that yonder does not have, what went wrong, and the plain facts of its
// load. The page owns it from the start of its navigation; the counts are
// kept whether or not yonder.conf asks for files, and the badge reads them.
//
// THE FILE IT RENDERS answers one grep. Line one is the address, line two
// the verdict: `verdict: clean`, or the tokens that have records, with
// their counts (`verdict: 7 MISSING, 2 FAILED`, `verdict: 2 FAILED`).
// Then the RECORD LINES, each beginning with its token:
//     MISSING <kind> <name> (<count>)
//     FAILED <what>: <message> (<count>)
// and the plain lines, `key: value`, and last the line `end`
// (YONDER_DIAG_END). A token appears on the verdict line
// only when it has records, and otherwise only at the start of its own
// record lines: DATA that spells one, in any line, has its second letter
// percent-encoded (`M%49SSING`, `F%41ILED`), which an address reads as the
// same address. So `grep -l MISSING` is exactly the files with a MISSING
// record. A `%` of the data's own that a reader would take for part of a
// spelling (one beginning `%25`, or standing where `M%49SSING`'s or
// `F%41ILED`'s does) is written `%25`, so the spelling is injective and a
// reader gets back the data's bytes exactly by decoding `M%49SSING`,
// `F%41ILED` and `%25` in one pass from the left; every other `%` is
// written as it is. A byte that would break a line, and a backslash, are
// written `\xHH` and `\\`.
//
// A DATA: ADDRESS IS SHORTENED as a line is kept, before any of the above
// (ruled 2026-10-29): a data: URL carries its document in itself, so a
// module's or a script's name, a request's address, or a failure's place
// may run to many kilobytes. From the first `data:` that begins a word to
// the end of its field, a run past 200 bytes keeps its first 100 and its
// last 40 with `...(<n> more bytes)...` between, so the bytes a reader
// gets back are the shortened ones. Lines are found by their shortened
// keys, so a writer and a lookup (yonder_diag_fact_value) may give the
// address whole. The page's own `address:` line is not a kept line and is
// written whole: a replay loads the page from it.
//
// THE PAGE KEPT beside its file, when yonder.conf says `keep_pages = on`
// (MODERN_WEB.md rule 3: a kept page can be fed to the headless binding
// again, tools/test_yonder_replay_host.sh): `<name>.html`, the page's bytes
// as its parser was fed them, and a directory `<name>.d/` holding each
// script and sheet the page fetched as the window received it, `<n>.js` and
// `<n>.css` in the order they came, and an `index` naming them. `<name>` is
// the page file's name without its `.txt`. The lane writes them
// (page_keeper.h): the keepers hand it copies, and the record says what of
// them is on the disk.
//
// Pure apart from the writers (the claim, yonder_diag_write and
// yonder_diag_keep_net), yonder_diag_free's removal of a folder nothing was
// kept in, and yonder_diag_next_seq's reading of a directory: no clock, no
// window.

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define YONDER_DIAG_MISSING "MISSING"
#define YONDER_DIAG_FAILED "FAILED"
// The line a record carries when any of its lines was lost (no room, no
// memory, a value with no memory to keep): a replay and the corpus diff
// take such a record as one they cannot judge; the census tally counts the
// lines it kept, since what a page asked for is asked for however much of
// it was written down, and says how many records lost lines.
#define YONDER_DIAG_UNJUDGED "REPLAY unjudged: "
#define YONDER_DIAG_LINES_LOST YONDER_DIAG_UNJUDGED "lines lost"
// A claimed name's file before its record is written: its second line,
// followed by ` ` and the claim's nonce in sixteen hex digits, which every
// record the claim writes after carries too (`claim: <nonce>`), so a write
// replaces only a file that is still its own. A replay and the diff take
// it as a record they cannot judge; the tally takes it as damage (a yonder
// that stopped between claim and write) and names it.
#define YONDER_DIAG_UNWRITTEN "verdict: unwritten"
// The last line of every record yonder_diag_render writes. A reader
// requires it on any record that says `kept:` or `kept lines:` (a kept
// page's, from its claim on) or `REPLAY state:` (a replay's), so a record
// cut short is never read as a page; records written before it (the first
// census) have none of those, and no `end`.
#define YONDER_DIAG_END "end"

// Distinct record lines kept, and plain lines: a page that asks for more
// has the rest counted on a plain line, not kept.
#define YONDER_DIAG_RECORDS_MAX 512
#define YONDER_DIAG_FACTS_MAX 512

typedef struct yonder_diag yonder_diag_t;

/* Optional layout instrumentation, accumulated for this page record.
 * Microsecond totals include repeated attempts; calls/refusals and bad clock
 * reads keep incomplete evidence distinguishable from a fast successful run.
 * Model counts cover rebuilds, not the initial loader's model construction. */
// flow_reuse_reason_t order; the layout wrapper checks the count at compile time.
#define YONDER_LAYOUT_REUSE_REASONS 18
// flow_role_t order (the graft's role counter); checked at compile time too.
#define YONDER_LAYOUT_ROLES 12
// flow_intrinsic_refusal_t order; checked at compile time too.
#define YONDER_LAYOUT_INTRINSIC_REFUSALS 4
// Why a layout's cascade was built fresh rather than updated: yonder's own
// reasons, then libgarb's refusals (garb_update_refusal_t past DONE). The
// names come with the sample (`cascade_reason_names`), from the code that
// knows them; the layout wrapper checks the count at compile time.
#define YONDER_LAYOUT_CASCADE_REASONS 18
// Why a restyle kept in the shown tree was declined (flow_restyle_reason_t
// order); the layout wrapper checks the count at compile time.
#define YONDER_LAYOUT_RESTYLE_REASONS 12
// The reads that met only paint-only writes pending and still made the page
// current (yonder.c, reads_counted): rectangles, scroll members with a
// transform pending, computed styles, hit tests.
#define YONDER_LAYOUT_READ_KINDS 4
// WHAT A LAYOUT NEEDED, from what came out different (flow_profile_t),
// for a layout that finished: no style changed and no box moved, came or
// went (a repaint at most); only paint styles changed and no box moved;
// styles placement reads changed and still no box moved; one node's boxes
// moved, came or went; more than that; not compared (no previous tree of
// the document). Each for the layouts made while the page's own script ran
// (its read forced them), which its ledger tells (with yonder's ledger off,
// every layout counts with the rest), and the rest, with the elements
// whose style came out different across those layouts (`restyled`).
typedef enum {
    YONDER_NEEDED_NOTHING, YONDER_NEEDED_PAINT, YONDER_NEEDED_STILL, YONDER_NEEDED_ONE,
    YONDER_NEEDED_MORE, YONDER_NEEDED_UNCOMPARED, YONDER_NEEDED_KINDS
} yonder_needed_t;
typedef struct {
    uint64_t count[2][YONDER_NEEDED_KINDS], us[2][YONDER_NEEDED_KINDS];
    uint64_t restyled[2];
} yonder_layout_needed_t;
typedef struct {
    uint64_t model_us, cascade_us, style_us, boxes_us, layout_us, public_us;
    uint64_t elements, boxes, measures, reused;
    uint64_t styles_reused, cascade_updates;
    uint64_t model_calls, layouts, refusals, clock_errors;
    uint64_t intrinsic_hits, marker_measures;
    uint64_t metadata_peak; // Maximum new snapshot/match/staging bytes, not a sum.
    // The most anchored :has() compounds a layout's cascade held, and the
    // most of them bare (maxima, not sums); and what the bare ones cost the
    // updates (garb_bare_work_t, sums): asked again, turned, elements newly
    // marked.
    uint64_t anchors_peak, anchors_bare_peak;
    uint64_t bare_tested, bare_turned, bare_marked;
    // What each finished layout needed, its count and its time (style,
    // boxes, placement and the public tree), forced by a read ([1]) or not.
    yonder_layout_needed_t needed;
    // The restyles kept in the shown tree (flow_restyle_in_place): those
    // that found nothing to change, those that wrote paint-only values,
    // those that moved boxes that only moved (and the boxes), and the
    // declined by reason (names with the sample, as the cascade's).
    uint64_t kept_nothing, kept_paint, kept_moved, kept_moved_boxes;
    uint64_t kept_declined[YONDER_LAYOUT_RESTYLE_REASONS];
    const char *const *restyle_reason_names;
    // The geometry reads answered from the shown tree with no work (N2);
    // the reads that met only paint-only writes and still made the page
    // current, by kind (names with the sample); the rendering steps a
    // covered window owed instead of rebuilding; and the rebuilds owed for
    // changes that moved nothing the tree was styled from, made with no
    // layout (flow_pending_advance), by the read that asked, or as another
    // rebuild's (a rendering step, a task's end, the window seen).
    uint64_t reads_kept, reads_laid[YONDER_LAYOUT_READ_KINDS], owed_covered;
    uint64_t reads_unchanged[YONDER_LAYOUT_READ_KINDS], others_unchanged;
    const char *const *read_kind_names;
    uint64_t reuse_refused[YONDER_LAYOUT_REUSE_REASONS];
    uint64_t cascade_refused[YONDER_LAYOUT_CASCADE_REASONS];
    const char *const *cascade_reason_names;
    // The cascades renewed for their bytes (libgarb's `retained` and
    // `attributes`): how many, the updates each had lived (summed, and the
    // most), and the bytes they had retained against their budget (summed).
    uint64_t renewals, renew_updates, renew_updates_most, renew_bytes, renew_budget;
    // The graft's role counter (libflow's flow_reuse_stats_t.role_*): the
    // equal subtrees refused only for their role, by role, the boxes in
    // them, the placement time inside them, and the roots holding each role
    // anywhere; names with the sample.
    uint64_t role_roots[YONDER_LAYOUT_ROLES], role_boxes[YONDER_LAYOUT_ROLES], role_us[YONDER_LAYOUT_ROLES];
    uint64_t role_inside[YONDER_LAYOUT_ROLES];
    uint64_t role_clock_errors;
    const char *const *role_names;
    // The intrinsic widths copied (flow_reuse_stats_t.intrinsic_*): the
    // copies, by their root's own first role (the last for a root with
    // none), and the copies refused, by why; names with the sample.
    uint64_t intrinsic_roots, intrinsic_role_roots[YONDER_LAYOUT_ROLES + 1];
    uint64_t intrinsic_refused[YONDER_LAYOUT_INTRINSIC_REFUSALS];
    const char *const *intrinsic_refusal_names;
} yonder_layout_stats_t;
void yonder_diag_layout_add(yonder_diag_t *d, const yonder_layout_stats_t *sample);
// What layouts needed, as a record's line (`layout needed` and its
// readings): each kind's count and time, the forced ones apart.
void yonder_diag_needed_text(const yonder_layout_needed_t *n, char *out, size_t cap);
/* ONE LAYOUT, whole: its wall time (`total_us`, everything
 * page_lay_out_run did) and what it went on: the cascade and what became
 * of it (its time includes gathering the page's sheets for it), then the
 * layout's phases summed over its attempts (a layout retried for room
 * counts both). The record keeps the slowest (`<key> slowest`) and what
 * layouts cost by what became of their cascade (`<key> by cascade`). */
enum { YONDER_LAYOUT_CASCADE_KEPT = -2, YONDER_LAYOUT_CASCADE_UPDATED = -1 };
typedef struct {
    uint64_t total_us, cascade_us, style_us, boxes_us, layout_us, public_us;
    uint64_t elements, boxes, reused, attempts;
    uint64_t at_us;             // when it ended (os64_micros), placed against the record's start
    // YONDER_LAYOUT_CASCADE_KEPT (nothing to update), _UPDATED, or why it
    // was built fresh: an index into `cascade_reason_names`; `cascaded`
    // says the layout reached its cascade at all, and so whether the rest
    // says anything.
    int32_t cascade_why;
    bool cascaded;
    const char *const *cascade_reason_names;
    uint64_t reuse_refused[YONDER_LAYOUT_REUSE_REASONS];
} yonder_layout_one_t;
void yonder_diag_layout_one(yonder_diag_t *d, const yonder_layout_one_t *one);
void yonder_diag_layout_stream_one(yonder_diag_t *d, const yonder_layout_one_t *one);
/* Geometry reads while the parser is active, kept separately from layouts
 * after parsing. These do not imply that a stream chunk was painted. */
void yonder_diag_layout_stream_add(yonder_diag_t *d, const yonder_layout_stats_t *sample);

// A record for the load of `url`, numbered `seq`, begun at `began_us` on
// the caller's clock (kept for the caller: this file reads no clock).
// NULL on no memory.
yonder_diag_t *yonder_diag_new(const char *url, uint32_t seq, int64_t began_us);
// Lets the record go. A page's bytes still being gathered (keep_bytes
// without keep_bytes_end) go with it, since a page that never had all its
// bytes cannot be fed again as it was; what was handed to the lane is still
// written. A folder nothing was kept in is removed here, on the caller's
// thread.
void yonder_diag_free(yonder_diag_t *d);
uint32_t yonder_diag_seq(const yonder_diag_t *d);
int64_t yonder_diag_began(const yonder_diag_t *d);
// Numbers the caller read when the load began, kept for it as `began_us`
// is, for the facts that are what happened since (zero until set).
#define YONDER_DIAG_MARKS 11
void yonder_diag_marks_set(yonder_diag_t *d, const uint64_t marks[YONDER_DIAG_MARKS]);
void yonder_diag_marks(const yonder_diag_t *d, uint64_t marks[YONDER_DIAG_MARKS]);

// A MISSING line per kind and name: `times` more asks for it.
void yonder_diag_missing(yonder_diag_t *d, const char *kind, const char *name, uint32_t times);
// The same line, for a tally taken whole each time it is looked at (the
// elements in a tree, what one cascade passed over): it holds the most
// any look has seen, so looking twice does not count twice.
void yonder_diag_missing_seen(yonder_diag_t *d, const char *kind, const char *name, uint32_t count);
// Whether the census writes a member line for `name`, whatever its object
// and whichever realm heard it, a window's or a worker's. Two rules:
// - the name is one the platform could have: a camelCase name (a member,
//   `connection`) or an UPPER_CASE one (a constant, `DOM_DELTA_LINE`), of
//   letters and digits, 64 characters at most, well past the platform's
//   longest. What a page makes up for itself is the rest (`_cache`,
//   `$data`, `my_flag`, `__zone_symbol__x`);
// - it is not `then`, which the language asks of every value a promise is
//   resolved with, so a platform object handed to a promise would make a
//   line no page asked for.
static inline bool yonder_diag_member_counted(const char *name)
{
    bool upper = name[0] >= 'A' && name[0] <= 'Z', lower = name[0] >= 'a' && name[0] <= 'z';
    if (!upper && !lower)
        return false;
    size_t n = 0;
    bool lower_seen = false, underscore = false;
    for (; name[n] != '\0'; n++) {
        char c = name[n];
        bool letter = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
        if (c >= 'a' && c <= 'z')
            lower_seen = true;
        if (c == '_')
            underscore = true;
        if (!letter && !(c >= '0' && c <= '9') && !(c == '_' && upper))
            return false;
    }
    bool then = n == 4 && name[0] == 't' && name[1] == 'h' && name[2] == 'e' && name[3] == 'n';
    return n <= 64 && !(upper && lower_seen && underscore) && !then;
}
// A FAILED line per `what` and `message`, counted.
void yonder_diag_failed(yonder_diag_t *d, const char *what, const char *message);
// The same line for a condition that holds rather than an event that
// happened: once, however often it is looked at.
void yonder_diag_failed_seen(yonder_diag_t *d, const char *what, const char *message);
// The same line for a shortfall measured each time it happens (the
// cookies one request left out): its count is the most any one has been,
// so the line says how bad it got, not how often.
void yonder_diag_failed_most(yonder_diag_t *d, const char *what, const char *message, uint32_t count);
// A plain line, `key: value`, kept where its key was first set and
// replaced by a later setting of the same key.
void yonder_diag_fact(yonder_diag_t *d, const char *key, const char *value);
// A page's script listed the own names of `object`, window or a platform
// object the member census watches, named as that census names it
// (`Navigator`, `Notification::` for a constructor itself): one plain line,
// `listed: Window 3, Navigator 1`, the objects in the order first listed,
// each with how often, written after the other plain lines and grown in
// place (YONDER_DIAGNOSTICS.md). A fact, so neither token and no part of
// the verdict. The record keeps the tally in a table of its own, so a
// listing of an object listed before allocates nothing; a listing of a
// further object past YONDER_DIAG_LISTED_MAX, or of one whose name is
// YONDER_DIAG_LISTED_NAME or more bytes long, is counted at the line's end,
// `, others 4`.
#define YONDER_DIAG_LISTED_MAX 32
#define YONDER_DIAG_LISTED_NAME 64
void yonder_diag_listed(yonder_diag_t *d, const char *object);
// The same line, for a fact a replay rebuilds the page from (the head, the
// window it was read in, whether it was kept whole, how many lines its
// index holds): it has room of its own, YONDER_DIAG_HEAD_FACTS, counted
// apart from the ordinary facts' YONDER_DIAG_FACTS_MAX, so a page with
// more plain lines than that never loses one of these, and neither room
// takes a place in the other.
#define YONDER_DIAG_HEAD_FACTS 28
void yonder_diag_head_fact(yonder_diag_t *d, const char *key, const char *value);
// The same line, for a reading the reading chord keeps (its paint, its
// script ledger, where the thread went, what its layouts needed): a reading
// comes after the page has set its other lines, so a page whose scripts and
// faces fill the ordinary room would lose every one. They have a room of
// their own, YONDER_DIAG_READING_FACTS, room for about a dozen readings
// with every line the layout profile adds to each.
#define YONDER_DIAG_READING_FACTS 256
void yonder_diag_reading_fact(yonder_diag_t *d, const char *key, const char *value);
// The same line, for the load's timeline (load_timeline.h), written whole
// at each write of the record, and for --cascade-check's count of kept
// reads checked: they come after a busy page has filled the ordinary room,
// so they have a room of their own, YONDER_DIAG_TIMELINE_FACTS, room for
// every line they write (yonder.c checks the sum at compile time).
#define YONDER_DIAG_TIMELINE_FACTS 80
void yonder_diag_timeline_fact(yonder_diag_t *d, const char *key, const char *value);
// The same line, for a measuring switch's summary (`--layout-profile`'s
// layout lines, `--geometry-check`'s verdicts): written as the page runs,
// so on a page whose scripts and faces fill the ordinary room first they
// would be lost, and they are what such a run is for. A room of their own,
// YONDER_DIAG_SUMMARY_FACTS.
#define YONDER_DIAG_SUMMARY_FACTS 32
void yonder_diag_summary_fact(yonder_diag_t *d, const char *key, const char *value);
// What one streamed request's body cost inside its pipe (yonder.c, at the
// request's end). The record keeps a page's streamed requests as one small
// block whatever their number: the totals over all of them, and the
// YONDER_DIAG_STREAMED_NOTABLE largest and slowest by name. Its keys are
// fixed ("streamed requests", "streamed split" (the allocations, grows
// and bytes copied of the bodies with a length and of those without, and
// how many requests grew at all), "streamed largest <n>", "streamed
// slowest <n>") and its room is its own, YONDER_DIAG_STREAMED_FACTS, so a page
// that fetches a segment a request for an hour neither grows the record
// nor takes an ordinary fact's place.
typedef struct {
    const char *what;           // the request: "<method> <url>"
    uint64_t bytes;             // handed to the page
    uint32_t pieces;
    uint32_t allocations;       // the ring's birth and its grows
    uint32_t grows;             // its grows alone
    uint64_t copied;            // the bytes its grows copied
    uint32_t big;               // pieces of 128 KiB or more
    uint64_t us;                // from its submission to its end
    bool length;                // its body came with a length the ring could use
} yonder_streamed_one_t;
#define YONDER_DIAG_STREAMED_NOTABLE 8
#define YONDER_DIAG_STREAMED_FACTS (2 + 2 * YONDER_DIAG_STREAMED_NOTABLE)
void yonder_diag_streamed_one(yonder_diag_t *d, const yonder_streamed_one_t *one);
// The same line, for the page's Media Source Extensions block (yonder.c's
// diag_mse: what a player called and was told, and the fed buffers' quota
// and evictions), rewritten whole at each write of the record: a long watch
// fills the ordinary room long before it ends, so the block has a room of
// its own, YONDER_DIAG_MSE_FACTS, room for every line it writes.
#define YONDER_DIAG_MSE_FACTS 4
void yonder_diag_mse_fact(yonder_diag_t *d, const char *key, const char *value);
// The same, for the window's windows block (yonder.c's diag_windows: the
// windows its pages opened, or the one that opened it, by origin and
// count), rewritten whole at each write of the record in a room of its own,
// YONDER_DIAG_WINDOWS_FACTS: two lines for the window and one for each
// link slot, the opener's among them.
#define YONDER_DIAG_WINDOWS_FACTS 11
void yonder_diag_windows_fact(yonder_diag_t *d, const char *key, const char *value);
// The plain lines whose keys begin `prefix` let go, the rest kept in
// order — and so are those of them that met no room, so a set of lines
// rewritten whole, when there may be fewer now, is counted once.
void yonder_diag_forget(yonder_diag_t *d, const char *prefix);
// The plain line whose key is exactly `key` let go, as forget does, and no
// line whose key merely begins with it.
void yonder_diag_forget_key(yonder_diag_t *d, const char *key);

// A line the caller could not even name for want of memory: the file
// says some lines are not on it, as it counts those that met no room.
void yonder_diag_short(yonder_diag_t *d);
// The record cannot be judged, for `why` (a static string: a setting
// changed during the load): it says so on a line YONDER_DIAG_UNJUDGED
// begins, which no replay or diff judges. The first reason stands.
void yonder_diag_unjudged(yonder_diag_t *d, const char *why);
// A plain line's value as it stands; NULL when there is none, or its
// value had no memory to keep.
const char *yonder_diag_fact_value(const yonder_diag_t *d, const char *key);

// Distinct record lines of each token: the verdict's numbers, the badge's.
uint32_t yonder_diag_missing_lines(const yonder_diag_t *d);
uint32_t yonder_diag_failed_lines(const yonder_diag_t *d);
// How many index probes finding lines has cost so far, every record's: the
// host suites' bound that a line is found by its key, not by walking.
uint64_t yonder_diag_steps(void);

// The file's text, as snprintf: the length it needs, writing what fits.
size_t yonder_diag_render(const yonder_diag_t *d, char *out, size_t cap);

// The longest `data:` run a line keeps whole (above), for a writer that
// would rather shorten the address itself and keep what it says after it.
#define YONDER_DIAG_DATA_RUN 200

// The file's name, `<host>-<seq>.txt`: the host as an address names it,
// in the characters a file name keeps (`file` for a file's, `page` for
// none), the sequence zero-padded to four digits so `ls` lists in browse
// order. False when it does not fit `cap`.
bool yonder_diag_file_name(const yonder_diag_t *d, char *out, size_t cap);

// What a picture's bytes are, by the first of them, whether or not yonder
// decodes it: "png", "jpeg", "gif", "webp", "bmp", "ppm", "ico", "cur",
// "tiff", "avif", "heif" or "jxl"; "svg", "html" or another "markup" for
// text that opens with a tag; "unknown" for anything else. It is the name
// in a `MISSING image` line and in what a failed picture's line says came.
const char *yonder_diag_image_format(const uint8_t *bytes, size_t len);

// The sequence a run starts from in `dir`: one past the highest a file
// there already carries, so a run never writes over the census an earlier
// one kept. 1 for an empty or unreadable directory.
uint32_t yonder_diag_next_seq(const char *dir);

// THE CLAIM: the proof that a name in a directory is this record's own.
// Only a successful exclusive claim makes one, and the record's file, its
// page's bytes and its folder are written only through it, so nothing is
// ever written under a name the record did not claim.
typedef struct yonder_diag_claim yonder_diag_claim_t;

// THE RECORD'S NAME, CLAIMED in `dir` before anything is written under it,
// so two yonders writing one directory, or one whose sequence was counted
// before a file went, never write over each other's records or pair one
// record with another's kept files. The record's number moves up from
// where it began until `<name>.txt` can be made where nothing is
// (os64_open's "x", holding YONDER_DIAG_UNWRITTEN and the claim's nonce
// until the record is written; one whose write or close failed, or that
// had no memory, is not known to be whole on disk, so its name is not
// known to be this claim's: it is removed, or left as a file no reader
// takes for a page when it cannot be, and its number passed over) and
// no `<name>.html`, `<name>.d` or `<name>.net` is there, kept or not; with
// `keep`, `<name>.d/` is then made, here and not by the lane, since making
// it is part of proving the name fresh, and the page is kept through
// `lane`. The number it ends on is
// yonder_diag_seq's. A fresh name whose folder cannot be made, or with no
// memory or no lane (NULL) to keep through, is claimed
// and nothing of its page is kept. A record that finds no fresh name in
// YONDER_DIAG_CLAIM_TRIES tries has NO CLAIM, keeps the number it began
// with, and nothing of it is written. A record claims once: a second call
// answers 0 and changes nothing.
// Answers 0; -1 when `keep` asked for kept files and the name holds none
// (the keepers answer as for a failed step); YONDER_DIAG_UNCLAIMED with
// no claim.
#define YONDER_DIAG_CLAIM_TRIES 64
#define YONDER_DIAG_UNCLAIMED (-2)
struct yonder_page_keeper;
int64_t yonder_diag_claim(yonder_diag_t *d, const char *dir, bool keep, struct yonder_page_keeper *lane);
// The record's claim; NULL when it has none, which every writer below
// takes as nothing to write.
const yonder_diag_claim_t *yonder_diag_claimed(const yonder_diag_t *d);

// The claim's record written under its name whole: rendered, put in a
// temporary file beside the real one and renamed over it, so a reader
// never meets half a file. The claimed file must still be this claim's
// own, carrying its nonce. 0, or negative with no claim, with the claimed
// file gone or another's, or when any step failed (the temporary is then
// removed).
//
// What it says of the page kept is what the lane has put on the disk by
// now: `kept lines: <n>`, the lines its index holds; `kept: whole` once the
// page's own bytes are there and no step failed, the fact a replay
// requires; `kept: not whole: <why>` once one did. A record written while
// the lane still has some of its page to do is OWED one more write, however
// many such writes there were: its keeper makes it once the lane is done
// with that page (yonder_diag_keep_due), and that write is owed nothing.
int64_t yonder_diag_write(const yonder_diag_claim_t *c);
// The file write everything kept goes through: `n` bytes whole as `path`,
// into a temporary file beside it, renamed over it, so a reader never meets
// half a file. The temporary is removed when a step fails. `fresh`: never
// over something at `path` already, which fails.
bool yonder_diag_write_whole(const char *path, const void *bytes, size_t n, bool fresh);

// ── Keeping the page (keep_pages) ──
//
// Each hands the lane a copy and answers 0, or negative when nothing more
// of this page will be kept: once a step has failed, the lane's or the
// call's own, since a kept page missing a piece would replay as a different
// page. So a lane's failure is met at the page's next call, or at
// yonder_diag_keep_state. No claim keeps
// nothing and answers 0, and a claim made without `keep` has no folder,
// so its keepers answer as for a failed step.

// The next `n` bytes the page's parser was fed, gathered in memory: the
// whole of a page's bytes is one thing to keep, of at most
// YONDER_PAGE_KEEPER_BYTES.
int64_t yonder_diag_keep_bytes(const yonder_diag_claim_t *c, const void *bytes, size_t n);
// The parser has had all the bytes it will be fed: they go to the lane
// without another copy, which writes them as `<name>.html` (an empty one
// for a page of no bytes), never over one there already, which is a failed
// step.
int64_t yonder_diag_keep_bytes_end(const yonder_diag_claim_t *c);
// Whether the record is owed a write (yonder_diag_write), and whether it
// can be made now, the lane having done with the page.
bool yonder_diag_keep_owed(const yonder_diag_t *d);
bool yonder_diag_keep_due(const yonder_diag_t *d);
// A place in the record for its holder to list it by; NULL until set.
yonder_diag_t **yonder_diag_link(yonder_diag_t *d);
// The keepers' answer with nothing to keep: negative once the lane or a
// keeper failed on this page.
int64_t yonder_diag_keep_state(const yonder_diag_t *d);

// What a kept sub-resource is: its file's extension, and the word the
// index names it by.
typedef enum { YONDER_DIAG_KEPT_SCRIPT, YONDER_DIAG_KEPT_SHEET, YONDER_DIAG_KEPT_MODULE } yonder_diag_kept_t;

// One sub-resource as the window received it: when it came, the next
// `<name>.d/<n>.js` (a script's or a module's) or `.css`; when
// its fetch failed (`bytes` NULL), no file, since a replay must fail it as
// the page saw it fail. Its line follows in the
// index, never before its file is there. `job` is the job's own identity (a
// script's token, a sheet's yonder_diag_sheet_identity, a module's place in
// its page's map), so a replay gives
// two jobs of one kind and address each the outcome its own fetch had;
// `url` is the address its job carried, `final` the one it came from after
// redirects, `label` the charset its response named (a sheet's: a replay
// parses the bytes again under it; "" for none). Lines are numbered from 1
// in the order they are kept, each once.
//
// THE INDEX GROWS with what pages fetch (REPLAY.md § 4):
// its first line is `# yonder kept index <version>`, more lines beginning
// `#` say what the rest hold, and every other line is
//     <n> TAB <kind> TAB what that kind carries
// so a kind a later slice keeps (a `fetch`, a `storage` image) is one more
// line shape and leaves these as they are; the version moves only when a
// shape that exists changes. A replay reads every line as a kind it
// knows, and takes a line it does not as damage, so the slice that keeps
// a new kind teaches the replay it in the same change. A `module` line is
// read and not served: a module's fetch is the page's own request, which a
// replay does not answer (REPLAY.md § 3), so its line is there for whoever
// reads the page's sources and never makes a replay incomplete. A
// script's, a sheet's and a module's line carries
//     <url> TAB came|failed TAB <final> TAB <label> TAB <job>
// with a byte below 0x20, 0x7F and a backslash in a field written `\xHH`
// and `\\`, as a page file writes them. Version 2 added `<job>`; a replay
// reads a kept page of version 1 by REPLAY.md § 3, matching its jobs by
// kind and address in the order kept.
#define YONDER_DIAG_INDEX_VERSION 2

// A `sheet` line's identity. Two tables fetch sheets, a page's stylesheets
// and its style preloads, each numbering its own from 0, and both are kept
// as `sheet` lines; a preload and a stylesheet for one address at the same
// place in their tables would otherwise be one identity, and a replay
// would hand each the other's outcome whenever their responses came back
// in the other order. A stylesheet's identity is its place; a preload's is
// its place with the top bit set (REPLAY.md § 4). The keeper and the
// replay both take it from here.
#define YONDER_DIAG_SHEET_PRELOAD 0x80000000u
static inline uint32_t yonder_diag_sheet_identity(int32_t index, bool preload)
{
    return (uint32_t)index | (preload ? YONDER_DIAG_SHEET_PRELOAD : 0u);
}

int64_t yonder_diag_keep_resource(const yonder_diag_claim_t *c, yonder_diag_kept_t kind, uint32_t job,
                                  const char *url, const char *final, const char *label,
                                  const void *bytes, size_t n);

// ── Keeping the messages (diagnostics_network, net_record.h) ──
//
// `file`, a plain name, written whole in `<name>.net/`, which the first
// call makes. The claim found that name fresh, so a folder there when the
// first call comes is another's: that call fails, and so does every call
// after one that failed. 0, or negative; no claim writes nothing and
// answers 0.
int64_t yonder_diag_keep_net(const yonder_diag_claim_t *c, const char *file, const void *bytes, size_t n);
// The folder's name, `<name>.net`, for the record's own words. False when
// it does not fit `cap`.
bool yonder_diag_net_name(const yonder_diag_t *d, char *out, size_t cap);
// The record's messages (net_record.h), NULL for none: held beside the
// record and never let go by it, so whoever sets it drops it before the
// record is freed.
struct yonder_net;
void yonder_diag_net_set(yonder_diag_t *d, struct yonder_net *net);
struct yonder_net *yonder_diag_net(const yonder_diag_t *d);

#endif
