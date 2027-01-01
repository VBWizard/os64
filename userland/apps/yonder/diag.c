// diag.c — one page load's record, and the file it renders (diag.h).

#include "diag.h"
#include "page_keeper.h"
#include "os64/fmt.h"
#include "os64/io.h"
#include "os64/mem.h"
#include "os64/proc.h"
#include "os64/str.h"

typedef struct {
    char *a, *b;            // MISSING: kind, name; FAILED: what, message; fact: key, value
    uint32_t count;         // a fact's: 1 when its latest value had no memory to keep
    uint8_t room;           // a fact's: which room it took its place in, or asked for and was refused (FactRoom)
} Line;
// The rooms a fact takes its place in, each with its own quota: the
// ordinary facts', the head's (yonder_diag_head_fact), the readings'
// (yonder_diag_reading_fact), the load timeline's
// (yonder_diag_timeline_fact), the measuring switches' summaries
// (yonder_diag_summary_fact), the streamed requests' block
// (yonder_diag_streamed_one), the MSE block (yonder_diag_mse_fact) and the
// windows block (yonder_diag_windows_fact).
typedef enum { ROOM_FACTS, ROOM_HEAD, ROOM_READINGS, ROOM_TIMELINE, ROOM_SUMMARY, ROOM_STREAMED, ROOM_MSE,
               ROOM_WINDOWS, ROOMS } FactRoom;

// The lines that met no room are counted as distinct lines, as the file
// says them: each is kept by its key (`gone`) so a line asked for again —
// a condition looked at once a layout, a section written again whole —
// is not counted again. Past GONE_MAX of them, or with no memory to keep
// one, a line cannot be told from one counted already, so the count
// stands and the file says there are more (`more`).
#define GONE_MAX 4096u
// Each list is found by its key through an index of its own: open
// addressing over the key's hash, each slot a position in the list plus
// one (0 is empty), at most half full, a removal shifting the slots after
// it back. A page decides how many lines a table holds (a FAILED line per
// failure it makes), so finding one must not cost what it holds.
typedef struct {
    uint32_t *slots;
    uint32_t cap;           // a power of two, or 0
} Index;
typedef struct {
    Line *lines;
    uint32_t n, cap;
    Line *gone;
    uint32_t ngone, cap_gone;
    bool more;
    // Lines are keyed by `a` and `b` (MISSING, FAILED) or by `a` alone
    // (facts), the same for a table every time it is asked.
    Index by_line, by_gone;
} Table;

// The index's probes so far, for the host's bound (yonder_diag_steps).
static uint64_t s_steps;

// THE CLAIM (diag.h): the directory this record's name was claimed in, and
// the record it is the proof for. Only yonder_diag_claim sets `dir`.
struct yonder_diag_claim {
    yonder_diag_t *record;
    char *dir;
};

// What a record keeps of its layouts one by one (yonder_layout_one_t): the
// slowest, and the time and count of layouts by what became of their
// cascade (kept, updated, built fresh).
typedef struct {
    yonder_layout_one_t slowest;
    uint64_t us[3], n[3];
} LayoutOnes;

// What the record keeps of its streamed requests (yonder_diag_streamed_one):
// the totals, and the largest and the slowest, each list in order, largest
// or slowest first, its names cut to STREAMED_WHAT_MAX so keeping one
// allocates nothing.
#define STREAMED_WHAT_MAX 160
typedef struct {
    char what[STREAMED_WHAT_MAX];
    uint64_t bytes, copied, us;
    uint32_t pieces, allocations;
} StreamedOne;
typedef struct {
    uint64_t requests, bytes, copied, grows, longest_us;
    uint64_t pieces, allocations, big;
    // The split by whether a body had a length ([1]) or not ([0]), and the
    // requests whose ring grew at all.
    uint64_t split_allocations[2], split_grows[2], split_copied[2], grew;
    StreamedOne largest[YONDER_DIAG_STREAMED_NOTABLE], slowest[YONDER_DIAG_STREAMED_NOTABLE];
    uint32_t nlargest, nslowest;
} StreamedOnes;

// What the record keeps of a page's listings (yonder_diag_listed): each
// object in the order first listed, its name in place, and the listings of
// objects past the table or whose names it cannot hold.
typedef struct {
    struct {
        char name[YONDER_DIAG_LISTED_NAME];
        uint32_t count;
    } objects[YONDER_DIAG_LISTED_MAX];
    uint32_t n, others;
} Listed;

struct yonder_diag {
    yonder_layout_stats_t layout, layout_stream;
    LayoutOnes ones, ones_stream;
    StreamedOnes streamed;
    Listed listed;
    char *url;
    uint32_t seq;
    struct yonder_diag_claim claim;
    // The claim's own mark, written in its placeholder and in every record
    // it writes after (`claim: <nonce>`), so a write proves the file at its
    // name is still this record's and not one another yonder claimed after
    // it went (claim_ours). 0 before the claim.
    uint64_t nonce;
    int64_t began_us;
    uint64_t marks[YONDER_DIAG_MARKS];
    Table missing, failed, facts;
    // The facts in each room (Line.room): each room's quota is its own,
    // so neither the head's nor the readings' facts take an ordinary place.
    uint32_t room_facts[ROOMS];
    // A line went with no memory even to name it (yonder_diag_short).
    bool short_of_memory;
    // Why the record says it cannot be judged, besides lost lines (a
    // setting changed during the load: yonder_diag_unjudged); NULL for none.
    const char *unjudged;
    // THE PAGE KEPT (diag.h): the folder its name claimed and the page the
    // lane writes into it (page_keeper.h), both NULL when none is kept; the
    // page's bytes gathered while its parser is fed them, handed to the
    // lane whole (`ended`); how many sub-resources the lane was given; and
    // whether the record's last write came before the lane was done with
    // them all (`owed`).
    struct {
        char *folder;
        yonder_kept_page_t *page;
        char *bytes;
        size_t n, cap;
        bool ended, owed;
        uint32_t resources;
    } keep;
    // THE NETWORK RECORD'S FOLDER (yonder_diag_keep_net): made, or a step
    // that failed, which ends it; and the messages it is for, the setter's
    // (yonder_diag_net_set).
    bool net_made, net_failed;
    struct yonder_net *net;
    yonder_diag_t *link;        // the holder's (yonder_diag_link)
};

static char *copy(const char *s)
{
    size_t n = os64_strlen(s) + 1;
    char *c = os64_malloc(n);
    if (c != NULL)
        os64_memcpy(c, s, n);
    return c;
}

// A DATA: ADDRESS IS SHORTENED (diag.h): from the first `data:` that
// begins a word to the field's end, a run longer than DATA_RUN_MAX keeps
// its first DATA_HEAD bytes and its last DATA_TAIL, which hold the
// address's media type and the field's end (a failure's line and column,
// when the field ends in one), and says how many bytes went between. A shortened run is shorter than DATA_RUN_MAX, so a
// field shortened again is unchanged, and a key looked up finds the line it
// was stored as.
#define DATA_RUN_MAX YONDER_DIAG_DATA_RUN
#define DATA_HEAD 100
#define DATA_TAIL 40

// `s` as the record holds it: `*made` (the caller frees it) when it was
// shortened, else `s` itself, as it is also on no memory.
static const char *shown(const char *s, char **made)
{
    *made = NULL;
    for (const char *at = s; (at = os64_strchr(at, 'd')) != NULL; at++) {
        bool word = at == s || !((at[-1] >= 'a' && at[-1] <= 'z') || (at[-1] >= 'A' && at[-1] <= 'Z') ||
                                 (at[-1] >= '0' && at[-1] <= '9'));
        if (!word || at[1] != 'a' || at[2] != 't' || at[3] != 'a' || at[4] != ':')
            continue;
        size_t before = (size_t)(at - s), run = os64_strlen(at);
        if (run <= DATA_RUN_MAX)
            return s;
        char *out = os64_malloc(before + DATA_HEAD + DATA_TAIL + 48);
        if (out == NULL)
            return s;
        os64_snprintf(out, before + DATA_HEAD + DATA_TAIL + 48, "%.*s%.*s...(%lu more bytes)...%s", (int)before, s,
                      DATA_HEAD, at, (unsigned long)(run - DATA_HEAD - DATA_TAIL), at + run - DATA_TAIL);
        *made = out;
        return out;
    }
    return s;
}

static void table_free(Table *t)
{
    for (uint32_t i = 0; i < t->n; i++) {
        os64_free(t->lines[i].a);
        os64_free(t->lines[i].b);
    }
    os64_free(t->lines);
    for (uint32_t i = 0; i < t->ngone; i++) {
        os64_free(t->gone[i].a);
        os64_free(t->gone[i].b);
    }
    os64_free(t->gone);
    os64_free(t->by_line.slots);
    os64_free(t->by_gone.slots);
}

static bool same_key(const Line *l, const char *a, const char *b, bool both)
{
    return os64_streq(l->a, a) && (!both || os64_streq(l->b, b));
}

static uint32_t key_hash(const char *a, const char *b, bool both)
{
    uint64_t h = 0xcbf29ce484222325ull;
    for (const char *p = a; *p != '\0'; p++)
        h = (h ^ (uint8_t)*p) * 0x100000001b3ull;
    if (both) {
        h = (h ^ 0x1f) * 0x100000001b3ull;
        for (const char *p = b; *p != '\0'; p++)
            h = (h ^ (uint8_t)*p) * 0x100000001b3ull;
    }
    return (uint32_t)(h ^ (h >> 32));
}

// The slot holding the line keyed `a` (and `b`), or the empty one where it
// would go; NULL when the list has no index (its memory was refused).
static uint32_t *index_slot(const Index *x, const Line *list, const char *a, const char *b, bool both)
{
    if (x->cap == 0)
        return NULL;
    uint32_t mask = x->cap - 1;
    for (uint32_t i = key_hash(a, b, both) & mask;; i = (i + 1) & mask) {
        s_steps++;
        uint32_t s = x->slots[i];
        if (s == 0 || same_key(&list[s - 1], a, b, both))
            return &x->slots[i];
    }
}

// The index made again for the list's first `n` lines, with room for one
// more at most half full. False, the old one kept, when memory ran out.
static bool index_build(Index *x, const Line *list, uint32_t n, bool both)
{
    uint32_t cap = 16;
    while (cap < (n + 1) * 4)
        cap *= 2;
    uint32_t *slots = os64_calloc(cap, sizeof(*slots));
    if (slots == NULL)
        return false;
    os64_free(x->slots);
    x->slots = slots;
    x->cap = cap;
    for (uint32_t i = 0; i < n; i++)
        *index_slot(x, list, list[i].a, list[i].b, both) = i + 1;
    return true;
}

// Room to index one more line beside the `n` the list holds.
static bool index_room(Index *x, const Line *list, uint32_t n, bool both)
{
    return (n + 1) * 2 <= x->cap || index_build(x, list, n, both);
}

// The line at *slot leaves the index: the slots after it in its run shift
// back as far as their own keys allow, so no lookup stops short.
static void index_remove(Index *x, const Line *list, uint32_t *slot, bool both)
{
    uint32_t mask = x->cap - 1, i = (uint32_t)(slot - x->slots);
    x->slots[i] = 0;
    for (uint32_t j = (i + 1) & mask; x->slots[j] != 0; j = (j + 1) & mask) {
        s_steps++;
        const Line *l = &list[x->slots[j] - 1];
        uint32_t home = key_hash(l->a, l->b, both) & mask;
        bool stays = i <= j ? (home > i && home <= j) : (home > i || home <= j);
        if (!stays) {
            x->slots[i] = x->slots[j];
            x->slots[j] = 0;
            i = j;
        }
    }
}

// The position of the line keyed `a` (and `b`) in `list`, or -1: through
// the index, or by walking the list when the index's memory was refused.
static int64_t list_find(const Index *x, const Line *list, uint32_t n, const char *a, const char *b, bool both)
{
    uint32_t *slot = index_slot(x, list, a, b, both);
    if (slot != NULL)
        return *slot != 0 ? (int64_t)*slot - 1 : -1;
    for (uint32_t i = 0; i < n; i++) {
        s_steps++;
        if (same_key(&list[i], a, b, both))
            return i;
    }
    return -1;
}

uint64_t yonder_diag_steps(void)
{
    return s_steps;
}

// The line keyed `a` (and `b`) met no room: counted once, however often it
// is asked for.
static void table_lose(Table *t, const char *a, const char *b, bool both)
{
    if (list_find(&t->by_gone, t->gone, t->ngone, a, b, both) >= 0)
        return;
    if (t->ngone == t->cap_gone && t->ngone < GONE_MAX) {
        uint32_t bigger = t->cap_gone != 0 ? t->cap_gone * 2 : 16;
        Line *next = os64_malloc((size_t)bigger * sizeof(Line));
        if (next != NULL) {
            if (t->ngone != 0)
                os64_memcpy(next, t->gone, (size_t)t->ngone * sizeof(Line));
            os64_free(t->gone);
            t->gone = next;
            t->cap_gone = bigger;
        }
    }
    bool room = t->ngone < t->cap_gone && index_room(&t->by_gone, t->gone, t->ngone, both);
    Line one = {room ? copy(a) : NULL, room ? copy(b) : NULL, 0, false};
    if (one.a == NULL || one.b == NULL) {
        os64_free(one.a);
        os64_free(one.b);
        t->more = true;
        return;
    }
    t->gone[t->ngone] = one;
    *index_slot(&t->by_gone, t->gone, a, b, both) = ++t->ngone;
}

// A key given room after all is no longer lost. The last lost line takes
// its place in the list, and its slot in the index says so.
static void table_found(Table *t, const char *a, const char *b, bool both)
{
    int64_t at = list_find(&t->by_gone, t->gone, t->ngone, a, b, both);
    if (at < 0)
        return;
    uint32_t i = (uint32_t)at, last = t->ngone - 1;
    if (t->by_gone.cap != 0)
        index_remove(&t->by_gone, t->gone, index_slot(&t->by_gone, t->gone, a, b, both), both);
    os64_free(t->gone[i].a);
    os64_free(t->gone[i].b);
    if (i != last) {
        t->gone[i] = t->gone[last];
        uint32_t *slot = t->by_gone.cap != 0
            ? index_slot(&t->by_gone, t->gone, t->gone[i].a, t->gone[i].b, both) : NULL;
        if (slot != NULL)
            *slot = i + 1;
    }
    t->ngone = last;
}

// The line keyed `a` (and `b`, when `both`), found or added. NULL when the
// table holds `max` lines already (the facts' rooms are decided by
// fact_set, which passes no room as 0) or memory ran out: the line is then
// counted as lost, once. `a` and `b` are as the record holds them (shown).
static Line *table_line_shown(Table *t, const char *a, const char *b, bool both, uint32_t max)
{
    int64_t at = list_find(&t->by_line, t->lines, t->n, a, b, both);
    if (at >= 0)
        return &t->lines[at];
    if (t->n >= max || !index_room(&t->by_line, t->lines, t->n, both)) {
        table_lose(t, a, b, both);
        return NULL;
    }
    if (t->n == t->cap) {
        uint32_t bigger = t->cap != 0 ? t->cap * 2 : 16;
        Line *next = os64_malloc((size_t)bigger * sizeof(Line));
        if (next == NULL) {
            table_lose(t, a, b, both);
            return NULL;
        }
        if (t->n != 0)
            os64_memcpy(next, t->lines, (size_t)t->n * sizeof(Line));
        os64_free(t->lines);
        t->lines = next;
        t->cap = bigger;
    }
    Line one = {copy(a), copy(b), 0, ROOM_FACTS};
    if (one.a == NULL || one.b == NULL) {
        os64_free(one.a);
        os64_free(one.b);
        table_lose(t, a, b, both);
        return NULL;
    }
    table_found(t, a, b, both);
    t->lines[t->n] = one;
    *index_slot(&t->by_line, t->lines, a, b, both) = t->n + 1;
    return &t->lines[t->n++];
}

// table_line_shown, for `a` and `b` as their writer gave them.
static Line *table_line(Table *t, const char *a, const char *b, bool both, uint32_t max)
{
    char *made_a, *made_b;
    Line *l = table_line_shown(t, shown(a, &made_a), shown(b, &made_b), both, max);
    os64_free(made_a);
    os64_free(made_b);
    return l;
}

yonder_diag_t *yonder_diag_new(const char *url, uint32_t seq, int64_t began_us)
{
    yonder_diag_t *d = os64_calloc(1, sizeof(*d));
    if (d == NULL)
        return NULL;
    d->url = copy(url != NULL ? url : "");
    if (d->url == NULL) {
        os64_free(d);
        return NULL;
    }
    d->seq = seq;
    d->began_us = began_us;
    return d;
}

void yonder_diag_free(yonder_diag_t *d)
{
    if (d == NULL)
        return;
    os64_free(d->keep.bytes);
    // A folder nothing was kept in goes, unless the lane may still write in
    // it; its name stays the record's, whose file holds it.
    if (d->keep.page != NULL) {
        yonder_kept_state_t kept;
        yonder_kept_page_state(d->keep.page, &kept);
        if (kept.lines == 0 && kept.out == 0)
            (void)os64_unlink(d->keep.folder);
        yonder_kept_page_drop(d->keep.page);
    }
    os64_free(d->keep.folder);
    os64_free(d->claim.dir);
    table_free(&d->missing);
    table_free(&d->failed);
    table_free(&d->facts);
    os64_free(d->url);
    os64_free(d);
}

uint32_t yonder_diag_seq(const yonder_diag_t *d)
{
    return d != NULL ? d->seq : 0;
}

int64_t yonder_diag_began(const yonder_diag_t *d)
{
    return d != NULL ? d->began_us : 0;
}

void yonder_diag_marks_set(yonder_diag_t *d, const uint64_t marks[YONDER_DIAG_MARKS])
{
    if (d != NULL)
        os64_memcpy(d->marks, marks, sizeof(d->marks));
}

void yonder_diag_marks(const yonder_diag_t *d, uint64_t marks[YONDER_DIAG_MARKS])
{
    if (d != NULL)
        os64_memcpy(marks, d->marks, sizeof(d->marks));
    else
        os64_memset(marks, 0, sizeof(uint64_t) * YONDER_DIAG_MARKS);
}

static uint32_t saturating(uint32_t a, uint32_t b)
{
    return a > UINT32_MAX - b ? UINT32_MAX : a + b;
}

void yonder_diag_missing(yonder_diag_t *d, const char *kind, const char *name, uint32_t times)
{
    Line *l = d != NULL ? table_line(&d->missing, kind, name, true, YONDER_DIAG_RECORDS_MAX) : NULL;
    if (l != NULL)
        l->count = saturating(l->count, times);
}

void yonder_diag_missing_seen(yonder_diag_t *d, const char *kind, const char *name, uint32_t count)
{
    Line *l = d != NULL ? table_line(&d->missing, kind, name, true, YONDER_DIAG_RECORDS_MAX) : NULL;
    if (l != NULL && count > l->count)
        l->count = count;
}

// An address longer than this is cut on the console (console_short).
#define CONSOLE_ADDRESS_MAX 96
// The longest line os64_complain writes whole (its buffer in libos64's
// io.c, the terminating NUL included).
#define CONSOLE_LINE_MAX 1024
// What a failure's `what` may take of it, the message the rest.
#define CONSOLE_WHAT_MAX 256
// And how much of its last part is kept.
#define CONSOLE_LAST_MAX 40

static bool starts(const char *s, const char *word);

// `n` bytes of `text` onto the console line `out` at `*o`, escaped as a
// terminal must be given them: a control byte, a byte past ASCII and a
// backslash as `\xNN` (a control byte would end, bend or clear the line).
static void console_put(char *out, size_t *o, size_t cap, const char *text, size_t n)
{
    for (size_t i = 0; i < n && *o + 1 < cap; i++) {
        unsigned char c = (unsigned char)text[i];
        if (c < 0x20 || c >= 0x7f || c == '\\') {
            if (*o + 5 >= cap)
                break;
            os64_snprintf(out + *o, cap - *o, "\\x%02x", c);
            *o += 4;
        } else {
            out[(*o)++] = (char)c;
        }
    }
}

// `text` for the console, into `out`, escaped (console_put): each address
// in it longer than CONSOLE_ADDRESS_MAX cut to its scheme and host,
// "/.../", and the start of its last part, its query dropped and the line
// and column after it kept. An address runs to a space; punctuation that
// ends it (the comma before a stack overflow's callers) is not its own.
static void console_short(const char *text, char *out, size_t cap)
{
    size_t o = 0;
    for (const char *at = text; *at != '\0' && o + 1 < cap;) {
        if (!starts(at, "http://") && !starts(at, "https://")) {
            console_put(out, &o, cap, at, 1);
            at++;
            continue;
        }
        const char *end = at;
        while (*end != '\0' && *end != ' ')
            end++;
        while (end > at && (end[-1] == ',' || end[-1] == ';'))
            end--;
        // A place after it, ":line:col", is kept whole.
        const char *core_end = end, *p = end;
        for (int part = 0; part < 2; part++) {
            const char *digits = p;
            while (digits > at && digits[-1] >= '0' && digits[-1] <= '9')
                digits--;
            if (digits == p || digits == at || digits[-1] != ':')
                break;
            p = digits - 1;
            if (part == 1)
                core_end = p;
        }
        if ((size_t)(core_end - at) <= CONSOLE_ADDRESS_MAX) {
            console_put(out, &o, cap, at, (size_t)(end - at));
        } else {
            const char *host_end = at + (at[4] == 's' ? 8 : 7);
            while (host_end < core_end && *host_end != '/')
                host_end++;
            // The query first: a slash in it is no part of the path.
            const char *last_end = host_end;
            while (last_end < core_end && *last_end != '?' && *last_end != '#')
                last_end++;
            const char *last = last_end;
            while (last > host_end && last[-1] != '/')
                last--;
            size_t kept = (size_t)(last_end - last);
            bool cut = kept > CONSOLE_LAST_MAX;
            console_put(out, &o, cap, at, (size_t)(host_end - at));
            console_put(out, &o, cap, "/.../", 5);
            console_put(out, &o, cap, last, cut ? CONSOLE_LAST_MAX : kept);
            if (cut)
                console_put(out, &o, cap, "...", 3);
            console_put(out, &o, cap, core_end, (size_t)(end - core_end));
        }
        at = end;
    }
    out[o < cap ? o : cap - 1] = '\0';
}

// A failure the page's record has not held before is said on the console
// as well (os64_complain: the terminal yonder was started from, and the
// kernel log), once a page, as "yonder: FAILED <what>: <message>". The
// prefix says it is the browser talking, not the page's own console.log,
// which goes to standard output as the page wrote it. The record keeps the
// line whole; the console's is cut to be read (console_short).
static void said_on_console(const Line *l, const char *what, const char *message)
{
    if (l == NULL || l->count != 0)
        return;
    // The whole line, its newline included, fits os64_complain's buffer, so
    // a long failure is cut in its message and never loses its line's end.
    static const char kHead[] = "yonder: FAILED ";
    char w[CONSOLE_WHAT_MAX], m[CONSOLE_LINE_MAX];
    console_short(what, w, sizeof(w));
    size_t used = sizeof(kHead) - 1 + os64_strlen(w) + 2 + 1;       // ": " and the newline
    console_short(message, m, CONSOLE_LINE_MAX - used);
    os64_complain("%s%s: %s\n", kHead, w, m);
}

void yonder_diag_failed(yonder_diag_t *d, const char *what, const char *message)
{
    Line *l = d != NULL ? table_line(&d->failed, what, message, true, YONDER_DIAG_RECORDS_MAX) : NULL;
    said_on_console(l, what, message);
    if (l != NULL)
        l->count = saturating(l->count, 1);
}

// A plain line set. A new one takes a place in its own room (FactRoom),
// each with its own quota (kQuota), counted apart so none eats another's.
static void fact_set(yonder_diag_t *d, const char *key, const char *value, FactRoom where)
{
    static const uint32_t kQuota[ROOMS] = {YONDER_DIAG_FACTS_MAX, YONDER_DIAG_HEAD_FACTS,
                                           YONDER_DIAG_READING_FACTS, YONDER_DIAG_TIMELINE_FACTS,
                                           YONDER_DIAG_SUMMARY_FACTS, YONDER_DIAG_STREAMED_FACTS,
                                           YONDER_DIAG_MSE_FACTS, YONDER_DIAG_WINDOWS_FACTS};
    if (d == NULL)
        return;
    Table *t = &d->facts;
    char *made_key, *made_value;
    key = shown(key, &made_key);
    value = shown(value, &made_value);
    int64_t at = list_find(&t->by_line, t->lines, t->n, key, "", false);
    Line *l = at >= 0 ? &t->lines[at] : NULL;
    if (l == NULL) {
        bool room = d->room_facts[where] < kQuota[where];
        l = table_line_shown(t, key, "", false, room ? UINT32_MAX : 0);
        if (l != NULL) {
            l->room = (uint8_t)where;
            d->room_facts[where]++;
        } else {
            // A line refused keeps the room it asked for, so the record
            // says which kind of line went (yonder_diag_render).
            int64_t gone = list_find(&t->by_gone, t->gone, t->ngone, key, "", false);
            if (gone >= 0) t->gone[gone].room = (uint8_t)where;
        }
    }
    // A value with no memory to keep is not left empty, nor the one before
    // it standing as if it were this one: the line says it went.
    char *v = l != NULL ? copy(value) : NULL;
    if (l != NULL)
        l->count = v == NULL;
    if (v != NULL) {
        os64_free(l->b);
        l->b = v;
    }
    os64_free(made_key);
    os64_free(made_value);
}

void yonder_diag_fact(yonder_diag_t *d, const char *key, const char *value)
{
    fact_set(d, key, value, ROOM_FACTS);
}

void yonder_diag_listed(yonder_diag_t *d, const char *object)
{
    if (d == NULL)
        return;
    Listed *l = &d->listed;
    size_t len = os64_strlen(object);
    for (uint32_t i = 0; i < l->n; i++)
        if (os64_strcmp(l->objects[i].name, object) == 0) {
            l->objects[i].count = saturating(l->objects[i].count, 1);
            return;
        }
    if (l->n == YONDER_DIAG_LISTED_MAX || len >= YONDER_DIAG_LISTED_NAME) {
        l->others = saturating(l->others, 1);
        return;
    }
    os64_memcpy(l->objects[l->n].name, object, len + 1);
    l->objects[l->n++].count = 1;
}

void yonder_diag_head_fact(yonder_diag_t *d, const char *key, const char *value)
{
    fact_set(d, key, value, ROOM_HEAD);
}

void yonder_diag_reading_fact(yonder_diag_t *d, const char *key, const char *value)
{
    fact_set(d, key, value, ROOM_READINGS);
}

void yonder_diag_timeline_fact(yonder_diag_t *d, const char *key, const char *value)
{
    fact_set(d, key, value, ROOM_TIMELINE);
}

void yonder_diag_summary_fact(yonder_diag_t *d, const char *key, const char *value)
{
    fact_set(d, key, value, ROOM_SUMMARY);
}

void yonder_diag_mse_fact(yonder_diag_t *d, const char *key, const char *value)
{
    fact_set(d, key, value, ROOM_MSE);
}

void yonder_diag_windows_fact(yonder_diag_t *d, const char *key, const char *value)
{
    fact_set(d, key, value, ROOM_WINDOWS);
}

// The plain lines whose keys begin `prefix` (or, when `whole`, are exactly
// it) let go.
static void forget_lines(yonder_diag_t *d, const char *prefix, bool whole)
{
    if (d == NULL)
        return;
    size_t len = os64_strlen(prefix);
    // The lines, and the lines that met no room: the set is asked for
    // again whole.
    Line *lists[2] = {d->facts.lines, d->facts.gone};
    uint32_t *counts[2] = {&d->facts.n, &d->facts.ngone};
    for (int k = 0; k < 2; k++) {
        uint32_t kept = 0;
        for (uint32_t i = 0; i < *counts[k]; i++) {
            Line *l = &lists[k][i];
            size_t have = os64_strlen(l->a);
            if ((whole ? have == len : have >= len) && os64_memcmp(l->a, prefix, len) == 0) {
                if (k == 0)
                    d->room_facts[l->room]--;
                os64_free(l->a);
                os64_free(l->b);
            } else {
                lists[k][kept++] = *l;
            }
        }
        *counts[k] = kept;
    }
    // The lists closed up, so their indexes are made again; one that
    // cannot be is dropped, and its list walked until it can.
    Index *indexes[2] = {&d->facts.by_line, &d->facts.by_gone};
    for (int k = 0; k < 2; k++)
        if (!index_build(indexes[k], lists[k], *counts[k], false)) {
            os64_free(indexes[k]->slots);
            indexes[k]->slots = NULL;
            indexes[k]->cap = 0;
        }
}

void yonder_diag_forget(yonder_diag_t *d, const char *prefix)
{
    forget_lines(d, prefix, false);
}

void yonder_diag_forget_key(yonder_diag_t *d, const char *key)
{
    forget_lines(d, key, true);
}

void yonder_diag_short(yonder_diag_t *d)
{
    if (d != NULL)
        d->short_of_memory = true;
}

void yonder_diag_unjudged(yonder_diag_t *d, const char *why)
{
    if (d != NULL && d->unjudged == NULL)
        d->unjudged = why;
}

const char *yonder_diag_fact_value(const yonder_diag_t *d, const char *key)
{
    char *made;
    key = shown(key, &made);
    int64_t at = d != NULL ? list_find(&d->facts.by_line, d->facts.lines, d->facts.n, key, "", false) : -1;
    os64_free(made);
    return at >= 0 && d->facts.lines[at].count == 0 ? d->facts.lines[at].b : NULL;
}

void yonder_diag_failed_seen(yonder_diag_t *d, const char *what, const char *message)
{
    Line *l = d != NULL ? table_line(&d->failed, what, message, true, YONDER_DIAG_RECORDS_MAX) : NULL;
    said_on_console(l, what, message);
    if (l != NULL && l->count == 0)
        l->count = 1;
}

void yonder_diag_failed_most(yonder_diag_t *d, const char *what, const char *message, uint32_t count)
{
    Line *l = d != NULL ? table_line(&d->failed, what, message, true, YONDER_DIAG_RECORDS_MAX) : NULL;
    if (count > 0)
        said_on_console(l, what, message);
    if (l != NULL && count > l->count)
        l->count = count;
}

uint32_t yonder_diag_missing_lines(const yonder_diag_t *d)
{
    return d != NULL ? d->missing.n : 0;
}

uint32_t yonder_diag_failed_lines(const yonder_diag_t *d)
{
    return d != NULL ? d->failed.n : 0;
}

// ── The text ────────────────────────────────────────────────────────────

typedef struct {
    char *out;
    size_t cap, at;
} Out;

static void put(Out *o, const char *s, size_t n)
{
    for (size_t i = 0; i < n; i++, o->at++)
        if (o->at + 1 < o->cap)
            o->out[o->at] = s[i];
}

static void puts_(Out *o, const char *s)
{
    put(o, s, os64_strlen(s));
}

static bool starts(const char *s, const char *word)
{
    size_t n = os64_strlen(word);
    return os64_memcmp(s, word, n) == 0;
}

// `s` as one line holds it: a byte that would end or bend a line, and a
// backslash, spelled as an escape, and, with `tokens`, a token spelled with
// its second letter percent-encoded wherever it appears in data, record
// lines' data included, so a grep for a token finds only the records it
// begins. With `tokens`, a `%` of the data's own that a reader would take
// for part of a spelling is written `%25`: one that begins `%25` itself, or
// that stands where a token's spelled letter does (`M%49SSING`,
// `F%41ILED`). That makes the spelling injective, so a literal `M%49SSING`
// in an address reads back as itself (`M%2549SSING`), never as MISSING,
// while every other `%` (`75%`, `%20`) is written as it is. A reader
// decodes `M%49SSING`, `F%41ILED` and `%25` in one pass from the left. A
// kept page's index spells no token: its addresses are matched byte for
// byte, and nothing greps it for records.
static void put_field(Out *o, const char *s, bool tokens)
{
    static const char hex[] = "0123456789ABCDEF";
    const char *first = s;
    for (; *s != '\0'; s++) {
        unsigned char c = (unsigned char)*s;
        if (tokens && (starts(s, YONDER_DIAG_MISSING) || starts(s, YONDER_DIAG_FAILED))) {
            char spelled[4] = {s[0], '%', hex[(unsigned char)s[1] >> 4], hex[(unsigned char)s[1] & 15]};
            put(o, spelled, 4);
            s++;
        } else if (tokens && c == '%' &&
                   (starts(s + 1, "25") || (s > first && s[-1] == 'M' && starts(s + 1, "49SSING")) ||
                    (s > first && s[-1] == 'F' && starts(s + 1, "41ILED")))) {
            puts_(o, "%25");
        } else if (c == '\\') {
            puts_(o, "\\\\");
        } else if (c < 0x20 || c == 0x7F) {
            char esc[4] = {'\\', 'x', hex[c >> 4], hex[c & 15]};
            put(o, esc, 4);
        } else {
            put(o, s, 1);
        }
    }
}

static void put_text(Out *o, const char *s)
{
    put_field(o, s, true);
}

static void put_count(Out *o, uint32_t n)
{
    char num[24];
    os64_snprintf(num, sizeof(num), " (%lu)\n", (unsigned long)n);
    puts_(o, num);
}

static void put_lost(Out *o, const char *what, const Table *t)
{
    if (t->ngone == 0 && !t->more)
        return;
    char line[96];
    os64_snprintf(line, sizeof(line), "%s not kept: %lu%s\n", what, (unsigned long)t->ngone,
                  t->more ? ", and more not counted" : "");
    puts_(o, line);
}

size_t yonder_diag_render(const yonder_diag_t *d, char *out, size_t cap)
{
    Out o = {out, cap, 0};
    puts_(&o, "address: ");
    put_text(&o, d->url);
    puts_(&o, "\n");
    if (d->missing.n == 0 && d->failed.n == 0) {
        puts_(&o, "verdict: clean\n");
    } else {
        // Only a token with records is named, so the verdict never answers
        // a grep for the other one.
        char line[96];
        if (d->missing.n != 0 && d->failed.n != 0)
            os64_snprintf(line, sizeof(line), "verdict: %lu " YONDER_DIAG_MISSING ", %lu " YONDER_DIAG_FAILED "\n",
                          (unsigned long)d->missing.n, (unsigned long)d->failed.n);
        else
            os64_snprintf(line, sizeof(line), "verdict: %lu %s\n",
                          (unsigned long)(d->missing.n != 0 ? d->missing.n : d->failed.n),
                          d->missing.n != 0 ? YONDER_DIAG_MISSING : YONDER_DIAG_FAILED);
        puts_(&o, line);
    }
    for (uint32_t i = 0; i < d->missing.n; i++) {
        const Line *l = &d->missing.lines[i];
        puts_(&o, YONDER_DIAG_MISSING " ");
        put_text(&o, l->a);
        puts_(&o, " ");
        put_text(&o, l->b);
        put_count(&o, l->count);
    }
    for (uint32_t i = 0; i < d->failed.n; i++) {
        const Line *l = &d->failed.lines[i];
        puts_(&o, YONDER_DIAG_FAILED " ");
        put_text(&o, l->a);
        puts_(&o, ": ");
        put_text(&o, l->b);
        put_count(&o, l->count);
    }
    for (uint32_t i = 0; i < d->facts.n; i++) {
        put_text(&o, d->facts.lines[i].a);
        puts_(&o, ": ");
        if (d->facts.lines[i].count != 0)
            puts_(&o, "no memory to write this line");
        else
            put_text(&o, d->facts.lines[i].b);
        puts_(&o, "\n");
    }
    if (d->listed.n != 0 || d->listed.others != 0) {
        puts_(&o, "listed:");
        for (uint32_t i = 0; i < d->listed.n; i++) {
            char count[24];
            os64_snprintf(count, sizeof(count), " %lu", (unsigned long)d->listed.objects[i].count);
            puts_(&o, i ? ", " : " ");
            put_text(&o, d->listed.objects[i].name);
            puts_(&o, count);
        }
        if (d->listed.others != 0) {
            char others[40];
            os64_snprintf(others, sizeof(others), "%sothers %lu", d->listed.n ? ", " : " ",
                          (unsigned long)d->listed.others);
            puts_(&o, others);
        }
        puts_(&o, "\n");
    }
    if (d->nonce != 0) {
        char mark[48];
        os64_snprintf(mark, sizeof(mark), "claim: %016llx\n", (unsigned long long)d->nonce);
        puts_(&o, mark);
    }
    // What met no room is said, in words that are neither token: the
    // verdict already counts every line that was kept.
    put_lost(&o, "missing names", &d->missing);
    put_lost(&o, "failures", &d->failed);
    put_lost(&o, "facts", &d->facts);
    // Which kind of line the rooms refused or had no memory to keep, so a
    // line missing from the record is named by its room; past the lines the
    // record can tell apart (`and more not counted`) none is.
    static const char *const kRooms[ROOMS] = {"plain lines", "head lines", "readings", "timeline lines",
                                              "summaries", "streamed lines", "MSE lines", "windows lines"};
    uint32_t lost_in[ROOMS] = {0};
    for (uint32_t i = 0; i < d->facts.ngone; i++)
        if (d->facts.gone[i].room < ROOMS) lost_in[d->facts.gone[i].room]++;
    char by[160];
    size_t at = 0;
    for (int r = 0; r < ROOMS && at < sizeof(by); r++)
        if (lost_in[r] != 0) {
            int w = os64_snprintf(by + at, sizeof(by) - at, "%s%s %lu", at ? ", " : "facts not kept by kind: ",
                                  kRooms[r], (unsigned long)lost_in[r]);
            if (w > 0) at += (size_t)w;
        }
    if (at != 0) {
        puts_(&o, by);
        puts_(&o, "\n");
    }
    if (d->short_of_memory)
        puts_(&o, "some lines not kept: no memory to name them\n");
    // ONE MARKER for every way a line was lost, which the readers key on:
    // a replay or a diff of a record missing a line, whatever the cause,
    // cannot judge it, since the line it lost may be the one a change made
    // or mended; the census tally counts the lines it kept.
    bool lost = d->short_of_memory;
    const Table *tables[3] = {&d->missing, &d->failed, &d->facts};
    for (int i = 0; i < 3; i++)
        lost |= tables[i]->ngone != 0 || tables[i]->more;
    for (uint32_t i = 0; i < d->facts.n; i++)
        lost |= d->facts.lines[i].count != 0;
    if (lost)
        puts_(&o, YONDER_DIAG_LINES_LOST "\n");
    if (d->unjudged != NULL) {
        puts_(&o, YONDER_DIAG_UNJUDGED);
        put_text(&o, d->unjudged);
        puts_(&o, "\n");
    }
    // The last line, which a reader of a kept page's record requires, so a
    // record cut short anywhere is never read as a page.
    puts_(&o, YONDER_DIAG_END "\n");
    if (cap != 0)
        out[o.at < cap ? o.at : cap - 1] = '\0';
    return o.at;
}

static bool begins(const uint8_t *bytes, size_t len, size_t at, const char *magic)
{
    size_t n = os64_strlen(magic);
    return len >= at + n && os64_memcmp(bytes + at, magic, n) == 0;
}

// The place just after the next `end` at or after `at`, or `len` with none.
static size_t past(const uint8_t *bytes, size_t len, size_t at, const char *end)
{
    size_t n = os64_strlen(end);
    for (; at + n <= len; at++)
        if (os64_memcmp(bytes + at, end, n) == 0)
            return at + n;
    return len;
}

// Whether the letters at `at` are `word` (lower case) in any case, ended by
// something a tag's name does not hold, past a namespace prefix (`<s:svg`).
static bool tag_word(const uint8_t *bytes, size_t len, size_t at, const char *word)
{
    size_t colon = at;
    while (colon < len && bytes[colon] > ' ' && bytes[colon] != '>' && bytes[colon] != '/' && bytes[colon] != ':')
        colon++;
    if (colon < len && bytes[colon] == ':')
        at = colon + 1;
    for (; *word != '\0'; word++, at++)
        if (at >= len || (bytes[at] | 32) != (uint8_t)*word)
            return false;
    return at >= len || bytes[at] <= ' ' || bytes[at] == '>' || bytes[at] == '/' || bytes[at] == '[';
}

// Text that opens with a tag, by its first element: past a byte order mark,
// white space, an XML declaration, comments and a doctype, which names the
// element too. NULL for bytes that open with no tag. The first MARKUP_LOOK
// bytes are looked at, so a comment that never ends costs no more; UTF-16
// text, known by its mark, is read from as many as WIDE_LOOK characters.
#define MARKUP_LOOK 65536
#define WIDE_LOOK 1024
static const char *markup_format(const uint8_t *bytes, size_t len)
{
    uint8_t narrow[WIDE_LOOK];
    bool little = begins(bytes, len, 0, "\xFF\xFE");
    if (little || begins(bytes, len, 0, "\xFE\xFF")) {
        size_t n = 0;
        for (size_t i = 2; i + 1 < len && n < sizeof(narrow); i += 2) {
            uint8_t low = bytes[little ? i : i + 1], high = bytes[little ? i + 1 : i];
            narrow[n++] = high == 0 ? low : 0xFF;   // no letter of a tag's name
        }
        bytes = narrow;
        len = n;
    }
    if (len > MARKUP_LOOK)
        len = MARKUP_LOOK;
    size_t at = begins(bytes, len, 0, "\xEF\xBB\xBF") ? 3 : 0;
    bool tag = false;
    while (at < len) {
        if (bytes[at] == ' ' || (bytes[at] >= '\t' && bytes[at] <= '\r')) {
            at++;
            continue;
        }
        if (bytes[at] != '<')
            break;
        tag = true;
        if (begins(bytes, len, at, "<!--")) {
            at = past(bytes, len, at + 4, "-->");
        } else if (begins(bytes, len, at, "<?")) {
            at = past(bytes, len, at + 2, "?>");
        } else {
            size_t name = at + 1;
            if (name < len && bytes[name] == '!' && tag_word(bytes, len, name + 1, "doctype"))
                for (name += 8; name < len && bytes[name] <= ' ';)
                    name++;
            if (tag_word(bytes, len, name, "svg"))
                return "svg";
            if (tag_word(bytes, len, name, "html") || tag_word(bytes, len, name, "head") ||
                tag_word(bytes, len, name, "body"))
                return "html";
            break;
        }
    }
    return tag ? "markup" : NULL;
}

// An ISO media file (AVIF, HEIF) names its brand in its first box, `ftyp`:
// the major one, a version, then the compatible ones to the box's end (the
// first FTYP_LOOK bytes of it, room for some 250 of them). A
// still of either kind may have a major brand the two share (`mif1`), so
// AVIF is looked for among all of them first.
#define FTYP_LOOK 1024
static const char *ftyp_format(const uint8_t *bytes, size_t len)
{
    static const char *const kHeif[] = {"heic", "heix", "heim", "heis", "hevc", "hevx", "mif1", "msf1"};
    if (!begins(bytes, len, 4, "ftyp"))
        return NULL;
    size_t box = (size_t)bytes[0] << 24 | (size_t)bytes[1] << 16 | (size_t)bytes[2] << 8 | bytes[3];
    size_t end = box < len ? box : len;
    if (end > FTYP_LOOK)
        end = FTYP_LOOK;
    bool heif = false;
    for (size_t at = 8; at + 4 <= end; at += at == 8 ? 8 : 4) {
        if (begins(bytes, end, at, "avif") || begins(bytes, end, at, "avis"))
            return "avif";
        for (size_t k = 0; k < sizeof(kHeif) / sizeof(kHeif[0]); k++)
            heif = heif || begins(bytes, end, at, kHeif[k]);
    }
    return heif ? "heif" : NULL;
}

const char *yonder_diag_image_format(const uint8_t *bytes, size_t len)
{
    static const struct { const char *name; uint8_t n, bytes[12]; } kMagic[] = {
        {"png",  8, {0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'}},
        {"jpeg", 2, {0xFF, 0xD8}},
        {"gif",  6, {'G', 'I', 'F', '8', '7', 'a'}},
        {"gif",  6, {'G', 'I', 'F', '8', '9', 'a'}},
        {"bmp",  2, {'B', 'M'}},
        {"ppm",  2, {'P', '6'}},
        {"ico",  4, {0, 0, 1, 0}},
        {"cur",  4, {0, 0, 2, 0}},
        {"tiff", 4, {'I', 'I', '*', 0}},
        {"tiff", 4, {'M', 'M', 0, '*'}},
        // JPEG XL: its bare codestream, and the file that holds one in boxes.
        {"jxl",  2, {0xFF, 0x0A}},
        {"jxl", 12, {0, 0, 0, 12, 'J', 'X', 'L', ' ', '\r', '\n', 0x87, '\n'}},
    };
    for (size_t i = 0; i < sizeof(kMagic) / sizeof(kMagic[0]); i++)
        if (len >= kMagic[i].n && os64_memcmp(bytes, kMagic[i].bytes, kMagic[i].n) == 0)
            return kMagic[i].name;
    if (begins(bytes, len, 0, "RIFF") && begins(bytes, len, 8, "WEBP"))
        return "webp";
    const char *name = ftyp_format(bytes, len);
    if (name == NULL)
        name = markup_format(bytes, len);
    return name != NULL ? name : "unknown";
}

// ── The file ────────────────────────────────────────────────────────────

bool yonder_diag_file_name(const yonder_diag_t *d, char *out, size_t cap)
{
    char host[64];
    size_t n = 0;
    const char *s = d->url;
    const char *scheme_end = s;
    while (*scheme_end != '\0' && *scheme_end != ':')
        scheme_end++;
    bool file = scheme_end - s == 4 && os64_memcmp(s, "file", 4) == 0;
    if (!file && scheme_end[0] == ':' && scheme_end[1] == '/' && scheme_end[2] == '/') {
        const char *h = scheme_end + 3;
        const char *end = h;
        while (*end != '\0' && *end != '/' && *end != '?' && *end != '#')
            end++;
        // Userinfo is not the host, and a port is not either.
        for (const char *at = h; at < end; at++)
            if (*at == '@')
                h = at + 1;
        for (; h < end && *h != ':' && n + 1 < sizeof(host); h++) {
            char c = *h;
            if (c >= 'A' && c <= 'Z')
                c = (char)(c + 32);
            bool keep = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' || c == '-';
            host[n++] = keep ? c : '_';
        }
    }
    host[n] = '\0';
    int w = os64_snprintf(out, cap, "%s-%04lu.txt", file ? "file" : n != 0 ? host : "page",
                          (unsigned long)d->seq);
    return w > 0 && (size_t)w < cap;
}

static bool write_all(int32_t h, const char *p, size_t n)
{
    while (n != 0) {
        int64_t w = os64_write(h, p, n);
        if (w <= 0)
            return false;
        p += w;
        n -= (size_t)w;
    }
    return true;
}

// The temporary file beside `path` a whole write goes through: named for
// this task, so two yonders writing one name never share one.
static bool temp_beside(const char *path, char *out, size_t cap)
{
    int t = os64_snprintf(out, cap, "%s.%lu.new", path, (unsigned long)os64_taskid());
    return t > 0 && (size_t)t < cap;
}

bool yonder_diag_write_whole(const char *path, const void *bytes, size_t n, bool fresh)
{
    char temp[OS64_PATH_MAX];
    os64_dirent_t e;
    if (!temp_beside(path, temp, sizeof(temp)) || (fresh && os64_stat(path, &e) == 0))
        return false;
    int64_t h = os64_open(temp, "w");
    bool ok = h >= 0 && write_all((int32_t)h, bytes, n);
    if (h >= 0)
        ok = os64_close((int32_t)h) == 0 && ok;
    ok = ok && os64_rename(temp, path) == 0;
    if (!ok && h >= 0)
        (void)os64_unlink(temp);
    return ok;
}

static bool kept_path(const yonder_diag_t *d, const char *dir, const char *suffix, char *out, size_t cap);

static bool diag_contains(const char *text, const char *needle);

static bool keep_follow(yonder_diag_t *d);

// Whether the file at `path` is still this record's: its placeholder, or a
// record it wrote, carrying its nonce. A file that is gone, or one that
// carries another nonce or none, means the name is someone else's now.
static bool claim_ours(const yonder_diag_t *d, const char *path)
{
    int64_t h = os64_open(path, "r");
    if (h < 0)
        return false;
    size_t cap = 4096, n = 0;
    char *text = os64_malloc(cap);
    bool ok = text != NULL;
    while (ok) {
        if (n + 1 == cap) {
            char *more = cap < ((size_t)16 << 20) ? os64_realloc(text, cap * 2) : NULL;
            if (more == NULL) {
                ok = false;
                break;
            }
            text = more;
            cap *= 2;
        }
        int64_t got = os64_read((int32_t)h, text + n, cap - 1 - n);
        if (got < 0)
            ok = false;
        if (got <= 0)
            break;
        n += (size_t)got;
    }
    (void)os64_close((int32_t)h);
    bool ours = false;
    if (ok) {
        text[n] = '\0';
        char mark[64];
        os64_snprintf(mark, sizeof(mark), "\n" YONDER_DIAG_UNWRITTEN " %016llx\n", (unsigned long long)d->nonce);
        ours = diag_contains(text, mark);
        os64_snprintf(mark, sizeof(mark), "\nclaim: %016llx\n", (unsigned long long)d->nonce);
        ours = ours || diag_contains(text, mark);
    }
    os64_free(text);
    return ours;
}

int64_t yonder_diag_write(const yonder_diag_claim_t *c)
{
    char path[OS64_PATH_MAX];
    if (c != NULL)
        c->record->keep.owed = keep_follow(c->record);
    // The name is proved again before it is written over: the file there
    // must still be this record's own, by its nonce. One that is gone, or
    // that another yonder claimed after it went, is not written over.
    // (A file changed between this look and the rename is not caught.)
    if (c == NULL || !kept_path(c->record, c->dir, ".txt", path, sizeof(path)) || !claim_ours(c->record, path))
        return -1;
    const yonder_diag_t *d = c->record;
    size_t need = yonder_diag_render(d, NULL, 0);
    char *text = os64_malloc(need + 1);
    if (text == NULL)
        return -1;
    yonder_diag_render(d, text, need + 1);
    bool ok = yonder_diag_write_whole(path, text, need, false);
    os64_free(text);
    return ok ? 0 : -1;
}

// ── The page kept ───────────────────────────────────────────────────────
//
// NOTHING IS WRITTEN UNDER A NAME THIS RECORD DID NOT CLAIM: the record's
// file is written, and its page's bytes and its folder's files are handed
// to the lane (page_keeper.h), only through the yonder_diag_claim_t a
// successful exclusive claim makes, which nothing else can.

const yonder_diag_claim_t *yonder_diag_claimed(const yonder_diag_t *d)
{
    return d != NULL && d->claim.dir != NULL ? &d->claim : NULL;
}

// `<dir>/<name><suffix>`, where `<name>` is the page file's name without
// its `.txt`.
static bool kept_path(const yonder_diag_t *d, const char *dir, const char *suffix, char *out, size_t cap)
{
    char name[96];
    if (dir == NULL || !yonder_diag_file_name(d, name, sizeof(name)))
        return false;
    name[os64_strlen(name) - 4] = '\0';
    int n = os64_snprintf(out, cap, "%s/%s%s", dir, name, suffix);
    return n > 0 && (size_t)n < cap;
}

static int64_t keep_none(yonder_diag_t *d, const char *why);

// What begins a kept page's index.
#define DIAG_STRING(x) #x
#define DIAG_VERSION(x) DIAG_STRING(x)
static const char kIndexHeader[] =
    "# yonder kept index " DIAG_VERSION(YONDER_DIAG_INDEX_VERSION) "\n"
    "# what this page fetched, as yonder received it: <n>\t<kind>\tthen what the kind carries\n"
    "# script, sheet, module: <address asked for>\tcame|failed\t<address after redirects>\t<charset label>\t"
    "<the job's own identity>; the file <n>.js or <n>.css when it came\n"
    "# fonts and pictures are not kept; a replay does not serve modules\n";
#undef DIAG_VERSION
#undef DIAG_STRING

// A claim's nonce: eight bytes of /dev/random, or, where it cannot be
// read, the microsecond clock, the sequence and the record's own address
// mixed, which no two claims share in practice. Never 0, which is "no
// claim".
static uint64_t claim_nonce(const yonder_diag_t *d)
{
    uint64_t n = 0;
    int64_t h = os64_open("/dev/random", "r");
    if (h >= 0) {
        if (os64_read((int32_t)h, &n, sizeof(n)) != (int64_t)sizeof(n))
            n = 0;
        (void)os64_close((int32_t)h);
    }
    if (n == 0)
        n = ((uint64_t)os64_micros() * 0x9E3779B97F4A7C15ULL) ^ ((uint64_t)d->seq << 32) ^ (uint64_t)(uintptr_t)d;
    return n != 0 ? n : 1;
}

// Whether `text` holds `needle`.
static bool diag_contains(const char *text, const char *needle)
{
    size_t n = os64_strlen(needle), t = os64_strlen(text);
    for (size_t i = 0; i + n <= t; i++)
        if (os64_memcmp(text + i, needle, n) == 0)
            return true;
    return false;
}

// The record's file made at `path` only if nothing is there, holding its
// address and `verdict: unwritten <nonce>`, which no reader judges or counts (the
// tally names it as damage), so a name claimed and never written (a yonder
// that died, a write that failed) is never read as a page that met
// nothing. The real record replaces it, and proves the name its own by
// the nonce (claim_ours), so A PLACEHOLDER NOT KNOWN TO BE WHOLE IS NO
// CLAIM: with no memory for its text, or a write or a close that failed,
// it is not known to be whole on disk, so the name is not known to be
// this claim's. The file is removed and the name passed over; one the
// unlink cannot remove is left as a file no reader takes for a page (a
// placeholder, or less than one). False when something is there, or it
// could not be made whole.
static bool claim_file(const yonder_diag_t *d, const char *path)
{
    int64_t h = os64_open(path, "x");
    if (h < 0)
        return false;
    Out m = {NULL, 0, 0};
    char mark[48];
    os64_snprintf(mark, sizeof(mark), "\n" YONDER_DIAG_UNWRITTEN " %016llx\n", (unsigned long long)d->nonce);
    puts_(&m, "address: ");
    put_text(&m, d->url);
    puts_(&m, mark);
    char *text = os64_malloc(m.at + 1);
    bool whole = text != NULL;
    if (whole) {
        Out o = {text, m.at + 1, 0};
        puts_(&o, "address: ");
        put_text(&o, d->url);
        puts_(&o, mark);
        whole = write_all((int32_t)h, text, m.at);
        os64_free(text);
    }
    whole = os64_close((int32_t)h) == 0 && whole;
    if (!whole)
        (void)os64_unlink(path);
    return whole;
}

// The name at `path` taken as this record's: the proof made, which holds
// its own copy of `dir`. False, with the file removed, when there is no
// memory for the copy.
static bool claim_take(yonder_diag_t *d, const char *dir, const char *path)
{
    d->claim.dir = copy(dir);
    if (d->claim.dir == NULL) {
        (void)os64_unlink(path);
        return false;
    }
    d->claim.record = d;
    return true;
}

int64_t yonder_diag_claim(yonder_diag_t *d, const char *dir, bool keep, struct yonder_page_keeper *lane)
{
    if (d == NULL || dir == NULL)
        return YONDER_DIAG_UNCLAIMED;
    if (d->claim.dir != NULL)
        return 0;
    char path[OS64_PATH_MAX], html[OS64_PATH_MAX], folder[OS64_PATH_MAX];
    os64_dirent_t e;
    uint32_t first = d->seq;
    d->nonce = claim_nonce(d);
    for (uint32_t tries = 0; tries < YONDER_DIAG_CLAIM_TRIES; tries++, d->seq++) {
        if (!kept_path(d, dir, ".txt", path, sizeof(path)) || !claim_file(d, path))
            continue;
        // Its kept files' names must be fresh too, whether or not this
        // record keeps its page or its messages: no page's bytes and no
        // folder by those names left from before, which a reader would
        // pair with this record. With `keep`, the page's folder is made
        // here; the messages' is made at the first message kept.
        bool fresh = kept_path(d, dir, ".html", html, sizeof(html)) && os64_stat(html, &e) != 0 &&
                     kept_path(d, dir, ".net", folder, sizeof(folder)) && os64_stat(folder, &e) != 0 &&
                     kept_path(d, dir, ".d", folder, sizeof(folder)) && os64_stat(folder, &e) != 0;
        if (fresh && !keep)
            return claim_take(d, dir, path) ? 0 : YONDER_DIAG_UNCLAIMED;
        if (fresh && os64_mkdir(folder) == 0) {
            if (!claim_take(d, dir, path)) {
                (void)os64_unlink(folder);
                break;
            }
            d->keep.folder = copy(folder);
            if (d->keep.folder != NULL)
                d->keep.page = yonder_kept_page_new(lane, folder, html, kIndexHeader);
            if (d->keep.page != NULL) {
                // Its index holds no line yet, said so a replay need not
                // assume it.
                yonder_diag_head_fact(d, "kept lines", "0");
                return 0;
            }
            os64_free(d->keep.folder);
            d->keep.folder = NULL;
            (void)os64_unlink(folder);
            return keep_none(d, YONDER_KEPT_NO_MEMORY);
        }
        // A fresh name whose folder cannot be made is the record's, and
        // nothing of its page is kept: its record says `kept: not whole`,
        // which no replay judges.
        if (fresh)
            return !claim_take(d, dir, path) ? YONDER_DIAG_UNCLAIMED : keep_none(d, YONDER_KEPT_FAILED_STEP);
        (void)os64_unlink(path);
    }
    // No fresh name has a claim, and nothing of the record is written:
    // a record beside another's kept files would be paired with them.
    d->seq = first;
    return YONDER_DIAG_UNCLAIMED;
}

// The record of a page nothing is kept of says so, so a replay does not
// take what is there for the page.
static int64_t keep_none(yonder_diag_t *d, const char *why)
{
    char line[96];
    os64_snprintf(line, sizeof(line), "not whole: %s", why);
    yonder_diag_head_fact(d, "kept", line);
    return -1;
}

// A keeper's answer for a record with no page to keep, whose record says
// why already when it asked for one.
static int64_t keep_absent(yonder_diag_t *d)
{
    return yonder_diag_fact_value(d, "kept") != NULL ? -1 : keep_none(d, YONDER_KEPT_FAILED_STEP);
}

// The record's facts brought up to what the lane has put on the disk.
// Answers whether the lane has more of the page to do.
static bool keep_follow(yonder_diag_t *d)
{
    if (d->keep.page == NULL)
        return false;
    yonder_kept_state_t now;
    yonder_kept_page_state(d->keep.page, &now);
    // How many lines the index holds, so a replay can tell its own index
    // from one that is not.
    char count[16];
    os64_snprintf(count, sizeof(count), "%lu", (unsigned long)now.lines);
    yonder_diag_head_fact(d, "kept lines", count);
    // Said positively, so a replay replays only a page whose record says
    // it was kept whole; a later step that fails says otherwise.
    if (now.failed != NULL)
        (void)keep_none(d, now.failed);
    else if (now.bytes)
        yonder_diag_head_fact(d, "kept", "whole");
    return now.out != 0;
}

bool yonder_diag_keep_owed(const yonder_diag_t *d)
{
    return d != NULL && d->keep.owed;
}

yonder_diag_t **yonder_diag_link(yonder_diag_t *d)
{
    return &d->link;
}

bool yonder_diag_keep_due(const yonder_diag_t *d)
{
    if (!yonder_diag_keep_owed(d))
        return false;
    yonder_kept_state_t now;
    yonder_kept_page_state(d->keep.page, &now);
    return now.out == 0;
}

int64_t yonder_diag_keep_state(const yonder_diag_t *d)
{
    if (d == NULL || d->keep.page == NULL)
        return 0;
    yonder_kept_state_t now;
    yonder_kept_page_state(d->keep.page, &now);
    return now.failed != NULL ? -1 : 0;
}

int64_t yonder_diag_keep_bytes(const yonder_diag_claim_t *c, const void *bytes, size_t n)
{
    if (c == NULL)
        return 0;
    yonder_diag_t *d = c->record;
    if (d->keep.page == NULL)
        return keep_absent(d);
    if (d->keep.ended)
        return yonder_diag_keep_state(d);
    const char *why = n > YONDER_PAGE_KEEPER_BYTES - d->keep.n ? YONDER_KEPT_TOO_LARGE : NULL;
    if (why == NULL && d->keep.cap - d->keep.n < n) {
        size_t cap = d->keep.cap != 0 ? d->keep.cap : (size_t)64 << 10;
        while (cap - d->keep.n < n)
            cap *= 2;
        char *more = os64_realloc(d->keep.bytes, cap);
        if (more != NULL) {
            d->keep.bytes = more;
            d->keep.cap = cap;
        } else {
            why = YONDER_KEPT_NO_MEMORY;
        }
    }
    if (why != NULL)
        yonder_kept_page_fail(d->keep.page, why);
    if (yonder_diag_keep_state(d) != 0) {
        // Nothing more of the page is kept, so nothing is gathered.
        os64_free(d->keep.bytes);
        d->keep.bytes = NULL;
        d->keep.n = d->keep.cap = 0;
        d->keep.ended = true;
        return -1;
    }
    if (n != 0)
        os64_memcpy(d->keep.bytes + d->keep.n, bytes, n);
    d->keep.n += n;
    return 0;
}

int64_t yonder_diag_keep_bytes_end(const yonder_diag_claim_t *c)
{
    if (c == NULL)
        return 0;
    yonder_diag_t *d = c->record;
    if (d->keep.page == NULL)
        return keep_absent(d);
    if (d->keep.ended)
        return yonder_diag_keep_state(d);
    char *bytes = d->keep.bytes;
    d->keep.bytes = NULL;
    d->keep.ended = true;
    return yonder_kept_page_bytes(d->keep.page, bytes, d->keep.n) ? 0 : -1;
}

int64_t yonder_diag_keep_resource(const yonder_diag_claim_t *c, yonder_diag_kept_t kind, uint32_t job,
                                  const char *url, const char *final, const char *label,
                                  const void *bytes, size_t n)
{
    if (c == NULL)
        return 0;
    yonder_diag_t *d = c->record;
    // The folder is the one the record's name claimed, made then and so
    // this record's alone: nothing in it is anyone else's to replace.
    if (d->keep.page == NULL)
        return keep_absent(d);
    uint32_t number = d->keep.resources + 1;
    const char *word = kind == YONDER_DIAG_KEPT_SCRIPT ? "script" : kind == YONDER_DIAG_KEPT_MODULE ? "module" : "sheet";
    char file[20], lead[32], tail[16];
    os64_snprintf(file, sizeof(file), "%lu.%s", (unsigned long)number, kind == YONDER_DIAG_KEPT_SHEET ? "css" : "js");
    // The index's new line, measured and then written into its job.
    os64_snprintf(lead, sizeof(lead), "%lu\t%s\t", (unsigned long)number, word);
    os64_snprintf(tail, sizeof(tail), "%lu\n", (unsigned long)job);
    const char *fields[4] = {url, bytes != NULL ? "came" : "failed", final, label};
    Out m = {NULL, 0, 0};
    for (int f = 0; f < 4; f++) {
        put_field(&m, fields[f] != NULL ? fields[f] : "", false);
        put(&m, "\t", 1);
    }
    size_t line = os64_strlen(lead) + m.at + os64_strlen(tail);
    yonder_kept_job_t *kept = yonder_kept_job_new(d->keep.page, file, line, bytes, n);
    if (kept == NULL)
        return -1;
    Out o = {yonder_kept_job_line(kept), line + 1, 0};
    puts_(&o, lead);
    for (int f = 0; f < 4; f++) {
        put_field(&o, fields[f] != NULL ? fields[f] : "", false);
        put(&o, "\t", 1);
    }
    puts_(&o, tail);
    yonder_kept_job_line(kept)[line] = '\0';
    if (!yonder_kept_job_submit(kept))
        return -1;
    d->keep.resources = number;
    return 0;
}

void yonder_diag_net_set(yonder_diag_t *d, struct yonder_net *net)
{
    if (d != NULL)
        d->net = net;
}

struct yonder_net *yonder_diag_net(const yonder_diag_t *d)
{
    return d != NULL ? d->net : NULL;
}

bool yonder_diag_net_name(const yonder_diag_t *d, char *out, size_t cap)
{
    char name[96];
    if (!yonder_diag_file_name(d, name, sizeof(name)))
        return false;
    name[os64_strlen(name) - 4] = '\0';
    int n = os64_snprintf(out, cap, "%s.net", name);
    return n > 0 && (size_t)n < cap;
}

int64_t yonder_diag_keep_net(const yonder_diag_claim_t *c, const char *file, const void *bytes, size_t n)
{
    if (c == NULL)
        return 0;
    yonder_diag_t *d = c->record;
    char folder[OS64_PATH_MAX], path[OS64_PATH_MAX];
    if (d->net_failed || file == NULL || file[0] == '\0' || os64_strchr(file, '/') != NULL ||
        !kept_path(d, c->dir, ".net", folder, sizeof(folder)))
        return -1;
    int p = os64_snprintf(path, sizeof(path), "%s/%s", folder, file);
    if (p <= 0 || (size_t)p >= sizeof(path)) {
        d->net_failed = true;
        return -1;
    }
    // Made here, where nothing was at the claim: one there now is
    // another's, which mkdir refuses.
    if (!d->net_made) {
        if (os64_mkdir(folder) != 0) {
            d->net_failed = true;
            return -1;
        }
        d->net_made = true;
    }
    if (!yonder_diag_write_whole(path, bytes, n, false)) {
        d->net_failed = true;
        return -1;
    }
    return 0;
}

// The sequence a name `<anything>-<digits>.txt` carries, 0 for any other.
static uint32_t seq_of(const char *name)
{
    size_t n = os64_strlen(name);
    if (n < 6 || !os64_streq(name + n - 4, ".txt"))
        return 0;
    size_t end = n - 4, at = end;
    while (at > 0 && name[at - 1] >= '0' && name[at - 1] <= '9')
        at--;
    if (at == end || at == 0 || name[at - 1] != '-' || end - at > 9)
        return 0;
    uint32_t v = 0;
    for (size_t i = at; i < end; i++)
        v = v * 10 + (uint32_t)(name[i] - '0');
    return v;
}

uint32_t yonder_diag_next_seq(const char *dir)
{
    int64_t h = os64_opendir(dir);
    if (h < 0)
        return 1;
    uint32_t high = 0;
    os64_dirent_t e;
    while (os64_readdir((int32_t)h, &e) == 1) {
        uint32_t s = seq_of(e.name);
        if (s > high)
            high = s;
    }
    os64_close((int32_t)h);
    return high < UINT32_MAX ? high + 1 : high;
}

// The graft's refusal reasons, in flow_reuse_reason_t's order, which the
// `layout graft` line names in its bracket.
static const char *const kReuseReasons[YONDER_LAYOUT_REUSE_REASONS] = {
    "no source", "incomplete", "inputs", "history", "budget", "memory", "structure", "dirty",
    "style", "motion", "role", "call", "floats", "marker", "translation", "retain", "absolute outside",
    "atom floats"};

/* Saturating totals preserve the meaning of a long-lived page's report. */
static uint64_t layout_sum(uint64_t a, uint64_t b)
{
    return b > UINT64_MAX - a ? UINT64_MAX : a + b;
}
static void layout_add(yonder_diag_t *d, const yonder_layout_stats_t *sample,
                       yonder_layout_stats_t *total, const char *key)
{
    if (!sample) return;
#define ADD(member) total->member = layout_sum(total->member, sample->member)
    ADD(model_us); ADD(cascade_us); ADD(style_us); ADD(boxes_us); ADD(layout_us); ADD(public_us);
    ADD(elements); ADD(boxes); ADD(measures); ADD(reused);
    ADD(styles_reused); ADD(cascade_updates);
    ADD(intrinsic_hits); ADD(marker_measures);
    if (sample->metadata_peak > total->metadata_peak) total->metadata_peak = sample->metadata_peak;
    if (sample->anchors_peak > total->anchors_peak) total->anchors_peak = sample->anchors_peak;
    if (sample->anchors_bare_peak > total->anchors_bare_peak) total->anchors_bare_peak = sample->anchors_bare_peak;
    ADD(bare_tested); ADD(bare_turned); ADD(bare_marked);
    for (int f = 0; f < 2; f++) {
        total->needed.restyled[f] = layout_sum(total->needed.restyled[f], sample->needed.restyled[f]);
        for (int k = 0; k < YONDER_NEEDED_KINDS; k++) {
            total->needed.count[f][k] = layout_sum(total->needed.count[f][k], sample->needed.count[f][k]);
            total->needed.us[f][k] = layout_sum(total->needed.us[f][k], sample->needed.us[f][k]);
        }
    }
    for (size_t i = 0; i < YONDER_LAYOUT_REUSE_REASONS; ++i)
        total->reuse_refused[i] = layout_sum(total->reuse_refused[i], sample->reuse_refused[i]);
    for (size_t i = 0; i < YONDER_LAYOUT_ROLES; ++i) {
        total->role_roots[i] = layout_sum(total->role_roots[i], sample->role_roots[i]);
        total->role_boxes[i] = layout_sum(total->role_boxes[i], sample->role_boxes[i]);
        total->role_us[i] = layout_sum(total->role_us[i], sample->role_us[i]);
        total->role_inside[i] = layout_sum(total->role_inside[i], sample->role_inside[i]);
    }
    total->role_clock_errors = layout_sum(total->role_clock_errors, sample->role_clock_errors);
    if (sample->role_names != NULL) total->role_names = sample->role_names;
    ADD(intrinsic_roots);
    for (size_t i = 0; i <= YONDER_LAYOUT_ROLES; ++i)
        total->intrinsic_role_roots[i] = layout_sum(total->intrinsic_role_roots[i], sample->intrinsic_role_roots[i]);
    for (size_t i = 0; i < YONDER_LAYOUT_INTRINSIC_REFUSALS; ++i)
        total->intrinsic_refused[i] = layout_sum(total->intrinsic_refused[i], sample->intrinsic_refused[i]);
    if (sample->intrinsic_refusal_names != NULL) total->intrinsic_refusal_names = sample->intrinsic_refusal_names;
    bool cascade_sampled = sample->cascade_reason_names != NULL;
    for (size_t i = 0; i < YONDER_LAYOUT_CASCADE_REASONS; ++i)
        total->cascade_refused[i] = layout_sum(total->cascade_refused[i], sample->cascade_refused[i]);
    if (cascade_sampled) total->cascade_reason_names = sample->cascade_reason_names;
    ADD(kept_nothing); ADD(kept_paint); ADD(kept_moved); ADD(kept_moved_boxes);
    for (size_t i = 0; i < YONDER_LAYOUT_RESTYLE_REASONS; ++i)
        total->kept_declined[i] = layout_sum(total->kept_declined[i], sample->kept_declined[i]);
    if (sample->restyle_reason_names != NULL) total->restyle_reason_names = sample->restyle_reason_names;
    ADD(reads_kept); ADD(owed_covered); ADD(others_unchanged);
    for (size_t i = 0; i < YONDER_LAYOUT_READ_KINDS; ++i) {
        total->reads_laid[i] = layout_sum(total->reads_laid[i], sample->reads_laid[i]);
        total->reads_unchanged[i] = layout_sum(total->reads_unchanged[i], sample->reads_unchanged[i]);
    }
    if (sample->read_kind_names != NULL) total->read_kind_names = sample->read_kind_names;
    ADD(model_calls); ADD(layouts); ADD(refusals); ADD(clock_errors);
    ADD(renewals); ADD(renew_updates); ADD(renew_bytes); ADD(renew_budget);
    if (sample->renew_updates_most > total->renew_updates_most) total->renew_updates_most = sample->renew_updates_most;
#undef ADD
    const yonder_layout_stats_t *s = total;
    char line[768];
    os64_snprintf(line, sizeof(line),
        "totals: model rebuild %lu us, cascade %lu us, style %lu us, boxes %lu us, "
        "layout %lu us, public %lu us; elements %lu, boxes %lu, measures %lu, reused %lu; "
        "%lu model rebuilds, %lu layout attempts, %lu refused/partial, %lu clock errors; "
        "styles reused %lu, cascade updates %lu",
        (unsigned long)s->model_us, (unsigned long)s->cascade_us, (unsigned long)s->style_us,
        (unsigned long)s->boxes_us, (unsigned long)s->layout_us, (unsigned long)s->public_us,
        (unsigned long)s->elements, (unsigned long)s->boxes, (unsigned long)s->measures, (unsigned long)s->reused,
        (unsigned long)s->model_calls, (unsigned long)s->layouts, (unsigned long)s->refusals,
        (unsigned long)s->clock_errors, (unsigned long)s->styles_reused, (unsigned long)s->cascade_updates);
    yonder_diag_summary_fact(d, key, line);
    char graft_key[64];
    os64_snprintf(graft_key, sizeof(graft_key), "%s graft", key);
    int g = os64_snprintf(line, sizeof(line), "intrinsic hits %lu, marker measures %lu, peak new metadata %lu bytes; refused [",
        (unsigned long)s->intrinsic_hits, (unsigned long)s->marker_measures, (unsigned long)s->metadata_peak);
    for (int r = 0; r < YONDER_LAYOUT_REUSE_REASONS && g > 0 && (size_t)g < sizeof(line); r++)
        g += os64_snprintf(line + g, sizeof(line) - (size_t)g, "%s%s", r ? ", " : "", kReuseReasons[r]);
    for (int r = 0; r < YONDER_LAYOUT_REUSE_REASONS && g > 0 && (size_t)g < sizeof(line); r++)
        g += os64_snprintf(line + g, sizeof(line) - (size_t)g, "%s%lu", r ? " " : "]: ",
                           (unsigned long)s->reuse_refused[r]);
    yonder_diag_summary_fact(d, graft_key, line);
    // `<key> graft roles`: the equal subtrees refused only for their role,
    // by role (the outermost such subtree), with the boxes under them and
    // the placement time spent inside them; roles never met left out.
    if (s->role_names != NULL) {
        char roles_key[64];
        os64_snprintf(roles_key, sizeof(roles_key), "%s graft roles", key);
        int k = os64_snprintf(line, sizeof(line), "equal subtrees refused only for their role, by role "
                              "(roots, boxes in them, placement ms inside)");
        bool any = false;
        for (int r = 0; r < YONDER_LAYOUT_ROLES && k > 0 && (size_t)k < sizeof(line); r++) {
            if (s->role_roots[r] == 0) continue;
            k += os64_snprintf(line + k, sizeof(line) - (size_t)k, "%s%s %lu, %lu, %lu.%lu", any ? "; " : ": ",
                               s->role_names[r], (unsigned long)s->role_roots[r], (unsigned long)s->role_boxes[r],
                               (unsigned long)(s->role_us[r] / 1000), (unsigned long)(s->role_us[r] % 1000 / 100));
            any = true;
        }
        if (!any && k > 0 && (size_t)k < sizeof(line))
            k += os64_snprintf(line + k, sizeof(line) - (size_t)k, ": none");
        bool inside = false;
        for (int r = 0; r < YONDER_LAYOUT_ROLES && k > 0 && (size_t)k < sizeof(line); r++) {
            if (s->role_inside[r] == 0) continue;
            k += os64_snprintf(line + k, sizeof(line) - (size_t)k, "%s%s %lu", inside ? ", " : "; roots holding ",
                               s->role_names[r], (unsigned long)s->role_inside[r]);
            inside = true;
        }
        if (s->role_clock_errors != 0 && k > 0 && (size_t)k < sizeof(line))
            os64_snprintf(line + k, sizeof(line) - (size_t)k, "; clock errors %lu",
                          (unsigned long)s->role_clock_errors);
        yonder_diag_summary_fact(d, roles_key, line);
    }
    // `<key> graft widths`: the boxes whose intrinsic widths were copied, a
    // measure avoided each, in how many copies, by the root's role (roles
    // never met left out), and the copies refused, by why.
    if (s->role_names != NULL && s->intrinsic_refusal_names != NULL) {
        char widths_key[64];
        os64_snprintf(widths_key, sizeof(widths_key), "%s graft widths", key);
        int k = os64_snprintf(line, sizeof(line), "intrinsic widths copied for %lu boxes in %lu copies; by root role",
                              (unsigned long)s->intrinsic_hits, (unsigned long)s->intrinsic_roots);
        bool any = false;
        for (int r = 0; r <= YONDER_LAYOUT_ROLES && k > 0 && (size_t)k < sizeof(line); r++) {
            if (s->intrinsic_role_roots[r] == 0) continue;
            k += os64_snprintf(line + k, sizeof(line) - (size_t)k, "%s%s %lu", any ? ", " : ": ",
                               r < YONDER_LAYOUT_ROLES ? s->role_names[r] : "none",
                               (unsigned long)s->intrinsic_role_roots[r]);
            any = true;
        }
        if (!any && k > 0 && (size_t)k < sizeof(line))
            k += os64_snprintf(line + k, sizeof(line) - (size_t)k, ": none");
        for (int r = 0; r < YONDER_LAYOUT_INTRINSIC_REFUSALS && k > 0 && (size_t)k < sizeof(line); r++)
            k += os64_snprintf(line + k, sizeof(line) - (size_t)k, "%s%s %lu", r ? ", " : "; refused: ",
                               s->intrinsic_refusal_names[r], (unsigned long)s->intrinsic_refused[r]);
        yonder_diag_summary_fact(d, widths_key, line);
    }
    // `<key> needed`: what each layout needed (yonder_needed_t).
    char needed_key[64];
    os64_snprintf(needed_key, sizeof(needed_key), "%s needed", key);
    yonder_diag_needed_text(&s->needed, line, sizeof(line));
    yonder_diag_summary_fact(d, needed_key, line);
    // `<key> kept`: the restyles kept in the shown tree, and the declined
    // by reason, the reasons that never happened left out.
    if (s->restyle_reason_names != NULL) {
        char kept_key[64];
        os64_snprintf(kept_key, sizeof(kept_key), "%s kept", key);
        int k = os64_snprintf(line, sizeof(line), "nothing changed %lu, paint only %lu, a box that only moved %lu "
                              "(%lu boxes); declined",
                              (unsigned long)s->kept_nothing, (unsigned long)s->kept_paint,
                              (unsigned long)s->kept_moved, (unsigned long)s->kept_moved_boxes);
        size_t at = k > 0 && (size_t)k < sizeof(line) ? (size_t)k : 0;
        const char *sep = ": ";
        for (size_t i = 1; i < YONDER_LAYOUT_RESTYLE_REASONS; ++i) {
            if (s->kept_declined[i] == 0) continue;
            k = os64_snprintf(line + at, sizeof(line) - at, "%s%s %lu", sep, s->restyle_reason_names[i],
                              (unsigned long)s->kept_declined[i]);
            if (k < 0 || (size_t)k >= sizeof(line) - at) break;
            at += (size_t)k;
            sep = ", ";
        }
        if (sep[0] == ':' && at + 5 < sizeof(line)) os64_memcpy(line + at, " none", 6);
        yonder_diag_summary_fact(d, kept_key, line);
    }
    // `<key> reads`: the geometry reads the shown tree answered with no
    // work, those that met only paint-only writes and made the page current
    // all the same, by kind, the rendering steps a covered window owed, and
    // the rebuilds made with no layout for changes that moved nothing, by
    // the read that asked, or as another rebuild's.
    if (s->read_kind_names != NULL) {
        char reads_key[64];
        os64_snprintf(reads_key, sizeof(reads_key), "%s reads", key);
        int k = os64_snprintf(line, sizeof(line), "from the kept tree %lu; paint pending, made current:",
                              (unsigned long)s->reads_kept);
        size_t at = k > 0 && (size_t)k < sizeof(line) ? (size_t)k : 0;
        for (size_t i = 0; i < YONDER_LAYOUT_READ_KINDS; ++i) {
            k = os64_snprintf(line + at, sizeof(line) - at, "%s %s %lu", i ? "," : "", s->read_kind_names[i],
                              (unsigned long)s->reads_laid[i]);
            if (k < 0 || (size_t)k >= sizeof(line) - at) break;
            at += (size_t)k;
        }
        if (at < sizeof(line)) {
            k = os64_snprintf(line + at, sizeof(line) - at, "; steps owed while covered %lu; unchanged, made current "
                              "with no layout:", (unsigned long)s->owed_covered);
            at += k > 0 && (size_t)k < sizeof(line) - at ? (size_t)k : sizeof(line) - at;
        }
        for (size_t i = 0; i < YONDER_LAYOUT_READ_KINDS && at < sizeof(line); ++i) {
            k = os64_snprintf(line + at, sizeof(line) - at, "%s %s %lu", i ? "," : "", s->read_kind_names[i],
                              (unsigned long)s->reads_unchanged[i]);
            if (k < 0 || (size_t)k >= sizeof(line) - at) break;
            at += (size_t)k;
        }
        if (at < sizeof(line))
            os64_snprintf(line + at, sizeof(line) - at, ", other rebuilds %lu",
                          (unsigned long)s->others_unchanged);
        yonder_diag_summary_fact(d, reads_key, line);
    }
    // `<key> cascade`: how many cascades were updated and how many built
    // fresh, by reason, the reasons that never happened left out; the
    // renewals for bytes; then the anchored :has() compounds its cascades
    // held and what bare ones cost.
    if (!cascade_sampled) return;
    char cascade_key[64];
    os64_snprintf(cascade_key, sizeof(cascade_key), "%s cascade", key);
    uint64_t fresh = 0;
    for (size_t i = 0; i < YONDER_LAYOUT_CASCADE_REASONS; ++i) fresh = layout_sum(fresh, s->cascade_refused[i]);
    int n = os64_snprintf(line, sizeof(line), "updated %lu, built fresh %lu", (unsigned long)s->cascade_updates,
                          (unsigned long)fresh);
    size_t at = n > 0 && (size_t)n < sizeof(line) ? (size_t)n : 0;
    for (size_t i = 0, first = 1; i < YONDER_LAYOUT_CASCADE_REASONS; ++i) {
        if (s->cascade_refused[i] == 0) continue;
        char part[96];
        n = os64_snprintf(part, sizeof(part), "%s%s %lu", first ? ": " : ", ", s->cascade_reason_names[i],
                          (unsigned long)s->cascade_refused[i]);
        if (n < 0 || (size_t)n >= sizeof(part) || at + (size_t)n >= sizeof(line)) break;
        os64_memcpy(line + at, part, (size_t)n + 1);
        at += (size_t)n;
        first = 0;
    }
    char part[200];
    // A renewal for bytes: the updates it had lived and what it had
    // retained of its budget, on average.
    if (s->renewals != 0) {
        n = os64_snprintf(part, sizeof(part), "; renewed for its bytes %lu, after %lu updates on average (most "
                          "%lu), %lu KiB retained of %lu KiB on average", (unsigned long)s->renewals,
                          (unsigned long)(s->renew_updates / s->renewals), (unsigned long)s->renew_updates_most,
                          (unsigned long)(s->renew_bytes / s->renewals / 1024),
                          (unsigned long)(s->renew_budget / s->renewals / 1024));
        if (n > 0 && (size_t)n < sizeof(part) && at + (size_t)n < sizeof(line)) {
            os64_memcpy(line + at, part, (size_t)n + 1);
            at += (size_t)n;
        }
    }
    n = os64_snprintf(part, sizeof(part), "; anchors held %lu, bare %lu; bare anchors asked again %lu, turned %lu, "
                      "marked %lu", (unsigned long)s->anchors_peak, (unsigned long)s->anchors_bare_peak,
                      (unsigned long)s->bare_tested, (unsigned long)s->bare_turned, (unsigned long)s->bare_marked);
    if (n > 0 && (size_t)n < sizeof(part) && at + (size_t)n < sizeof(line)) os64_memcpy(line + at, part, (size_t)n + 1);
    yonder_diag_summary_fact(d, cascade_key, line);
}

// Microseconds as milliseconds with one decimal, for a line.
static void ms_text(uint64_t us, char *out, size_t cap)
{
    os64_snprintf(out, cap, "%lu.%lu", (unsigned long)(us / 1000), (unsigned long)(us % 1000 / 100));
}
void yonder_diag_needed_text(const yonder_layout_needed_t *n, char *out, size_t cap)
{
    static const char *const kNames[YONDER_NEEDED_KINDS] = {
        "nothing moved", "paint only", "restyled, nothing moved", "one node's boxes moved", "more moved",
        "not compared"};
    size_t at = 0;
    out[0] = '\0';
    for (int f = 0; f < 2; f++) {
        int w = os64_snprintf(out + at, cap - at, "%s", f ? "; forced by a read: " : "");
        if (w > 0 && (size_t)w < cap - at) at += (size_t)w;
        for (int k = 0; k < YONDER_NEEDED_KINDS && at < cap; k++) {
            char ms[32];
            ms_text(n->us[f][k], ms, sizeof(ms));
            w = os64_snprintf(out + at, cap - at, "%s%s %lu (%s ms)", k ? ", " : "", kNames[k],
                              (unsigned long)n->count[f][k], ms);
            if (w < 0 || (size_t)w >= cap - at) return;
            at += (size_t)w;
        }
        w = os64_snprintf(out + at, cap - at, "; elements restyled different %lu", (unsigned long)n->restyled[f]);
        if (w < 0 || (size_t)w >= cap - at) return;
        at += (size_t)w;
    }
}

static void layout_one(yonder_diag_t *d, const yonder_layout_one_t *one, LayoutOnes *ones, const char *key)
{
    if (!one) return;
    int kind = one->cascade_why == YONDER_LAYOUT_CASCADE_KEPT ? 0
             : one->cascade_why == YONDER_LAYOUT_CASCADE_UPDATED ? 1 : 2;
    ones->us[kind] = layout_sum(ones->us[kind], one->total_us);
    ones->n[kind] = layout_sum(ones->n[kind], 1);
    char line[768], a[24];
    // `<key> by cascade`: each kind's count and average whole layout.
    static const char *const kKinds[3] = {"cascade kept", "cascade updated", "cascade built fresh"};
    size_t at = 0;
    for (int k = 0; k < 3; k++) {
        if (ones->n[k] == 0) continue;
        ms_text(ones->us[k] / ones->n[k], a, sizeof(a));
        int n = os64_snprintf(line + at, sizeof(line) - at, "%s%s %lu, %s ms each", at ? "; " : "", kKinds[k],
                              (unsigned long)ones->n[k], a);
        if (n < 0 || (size_t)n >= sizeof(line) - at) break;
        at += (size_t)n;
    }
    char by_key[64];
    os64_snprintf(by_key, sizeof(by_key), "%s by cascade", key);
    yonder_diag_summary_fact(d, by_key, line);
    if (one->total_us < ones->slowest.total_us) return;
    ones->slowest = *one;
    // `<key> slowest`: the slowest layout, phase by phase; `the rest` is
    // what page_lay_out_run did beside them (gathering the layout's
    // inputs, showing the tree, comparing its parts), and the graft's
    // commonest refusals.
    uint64_t phases = one->cascade_us + one->style_us + one->boxes_us + one->layout_us + one->public_us;
    char why[80];
    if (one->cascade_why == YONDER_LAYOUT_CASCADE_KEPT) os64_snprintf(why, sizeof(why), "kept");
    else if (one->cascade_why == YONDER_LAYOUT_CASCADE_UPDATED) os64_snprintf(why, sizeof(why), "updated");
    else os64_snprintf(why, sizeof(why), "built fresh: %s",
                       one->cascade_reason_names != NULL && one->cascade_why < YONDER_LAYOUT_CASCADE_REASONS
                           ? one->cascade_reason_names[one->cascade_why] : "?");
    char total[24], cas[24], st[24], bx[24], ly[24], pb[24], rest[24];
    ms_text(one->total_us, total, sizeof(total));
    ms_text(one->cascade_us, cas, sizeof(cas));
    ms_text(one->style_us, st, sizeof(st));
    ms_text(one->boxes_us, bx, sizeof(bx));
    ms_text(one->layout_us, ly, sizeof(ly));
    ms_text(one->public_us, pb, sizeof(pb));
    ms_text(one->total_us > phases ? one->total_us - phases : 0, rest, sizeof(rest));
    int64_t since = d->began_us > 0 && (int64_t)one->at_us > d->began_us ? (int64_t)one->at_us - d->began_us : 0;
    int n = os64_snprintf(line, sizeof(line),
        "%s ms at +%lus: cascade %s ms (%s), style %s ms, boxes %s ms, layout %s ms, public %s ms, the rest %s ms; "
        "elements %lu, boxes %lu, reused %lu; %lu attempt%s",
        total, (unsigned long)(since / 1000000), cas, why, st, bx, ly, pb, rest, (unsigned long)one->elements,
        (unsigned long)one->boxes, (unsigned long)one->reused, (unsigned long)one->attempts,
        one->attempts == 1 ? "" : "s");
    at = n > 0 && (size_t)n < sizeof(line) ? (size_t)n : 0;
    // The three commonest graft refusals, most first.
    bool used[YONDER_LAYOUT_REUSE_REASONS] = {false};
    for (int shown = 0; shown < 3; shown++) {
        int best = -1;
        for (int r = 0; r < YONDER_LAYOUT_REUSE_REASONS; r++)
            if (!used[r] && one->reuse_refused[r] > 0 && (best < 0 || one->reuse_refused[r] > one->reuse_refused[best]))
                best = r;
        if (best < 0) break;
        used[best] = true;
        n = os64_snprintf(line + at, sizeof(line) - at, "%s%s %lu", shown ? ", " : "; graft refused most for ",
                          kReuseReasons[best], (unsigned long)one->reuse_refused[best]);
        if (n < 0 || (size_t)n >= sizeof(line) - at) break;
        at += (size_t)n;
    }
    char slow_key[64];
    os64_snprintf(slow_key, sizeof(slow_key), "%s slowest", key);
    yonder_diag_summary_fact(d, slow_key, line);
}
// `one` into a list kept in order of its bytes, or with `by_time` of its
// time, the most first, at most YONDER_DIAG_STREAMED_NOTABLE long (a tie
// goes after those already there): false when it is not among them.
static bool streamed_rank(StreamedOne *list, uint32_t *n, const StreamedOne *one, bool by_time)
{
    uint64_t key = by_time ? one->us : one->bytes;
    uint32_t at = *n;
    while (at > 0 && key > (by_time ? list[at - 1].us : list[at - 1].bytes))
        at--;
    if (at == YONDER_DIAG_STREAMED_NOTABLE)
        return false;
    uint32_t last = *n < YONDER_DIAG_STREAMED_NOTABLE ? *n : YONDER_DIAG_STREAMED_NOTABLE - 1;
    for (uint32_t i = last; i > at; i--)
        list[i] = list[i - 1];
    list[at] = *one;
    if (*n < YONDER_DIAG_STREAMED_NOTABLE)
        (*n)++;
    return true;
}

static void streamed_line(yonder_diag_t *d, const char *list, uint32_t i, const StreamedOne *one)
{
    char key[40], value[STREAMED_WHAT_MAX + 160], ms[24];
    os64_snprintf(key, sizeof(key), "streamed %s %u", list, (unsigned)(i + 1));
    ms_text(one->us, ms, sizeof(ms));
    os64_snprintf(value, sizeof(value), "%s: %lu bytes in %u pieces, %s ms, %u allocations, %lu bytes copied",
                  one->what, (unsigned long)one->bytes, one->pieces, ms, one->allocations,
                  (unsigned long)one->copied);
    fact_set(d, key, value, ROOM_STREAMED);
}

void yonder_diag_streamed_one(yonder_diag_t *d, const yonder_streamed_one_t *one)
{
    if (d == NULL || one == NULL)
        return;
    StreamedOnes *s = &d->streamed;
    s->requests++;
    s->bytes += one->bytes;
    s->pieces += one->pieces;
    s->allocations += one->allocations;
    s->grows += one->grows;
    s->copied += one->copied;
    int k = one->length ? 1 : 0;
    s->split_allocations[k] += one->allocations;
    s->split_grows[k] += one->grows;
    s->split_copied[k] += one->copied;
    s->grew += one->grows > 0;
    s->big += one->big;
    if (one->us > s->longest_us)
        s->longest_us = one->us;
    char line[256], ms[24];
    ms_text(s->longest_us, ms, sizeof(ms));
    os64_snprintf(line, sizeof(line),
                  "%lu requests, %lu bytes in %lu pieces, %lu allocations (%lu grows), %lu bytes copied in the "
                  "pipes, %lu pieces of 128 KiB or more, the longest %s ms",
                  (unsigned long)s->requests, (unsigned long)s->bytes, (unsigned long)s->pieces,
                  (unsigned long)s->allocations, (unsigned long)s->grows, (unsigned long)s->copied,
                  (unsigned long)s->big, ms);
    fact_set(d, "streamed requests", line, ROOM_STREAMED);
    os64_snprintf(line, sizeof(line),
                  "with a length %lu allocations, %lu grows, %lu bytes copied; without one %lu allocations, %lu "
                  "grows, %lu bytes copied; %lu requests grew",
                  (unsigned long)s->split_allocations[1], (unsigned long)s->split_grows[1],
                  (unsigned long)s->split_copied[1], (unsigned long)s->split_allocations[0],
                  (unsigned long)s->split_grows[0], (unsigned long)s->split_copied[0], (unsigned long)s->grew);
    fact_set(d, "streamed split", line, ROOM_STREAMED);
    StreamedOne mine = {.bytes = one->bytes, .copied = one->copied, .us = one->us, .pieces = one->pieces,
                        .allocations = one->allocations};
    os64_snprintf(mine.what, sizeof(mine.what), "%s", one->what != NULL ? one->what : "?");
    // A list's lines are written again whole when one enters it, each at
    // its place.
    if (streamed_rank(s->largest, &s->nlargest, &mine, false))
        for (uint32_t i = 0; i < s->nlargest; i++)
            streamed_line(d, "largest", i, &s->largest[i]);
    if (streamed_rank(s->slowest, &s->nslowest, &mine, true))
        for (uint32_t i = 0; i < s->nslowest; i++)
            streamed_line(d, "slowest", i, &s->slowest[i]);
}

void yonder_diag_layout_one(yonder_diag_t *d, const yonder_layout_one_t *one)
{
    if (d) layout_one(d, one, &d->ones, "layout");
}
void yonder_diag_layout_stream_one(yonder_diag_t *d, const yonder_layout_one_t *one)
{
    if (d) layout_one(d, one, &d->ones_stream, "layout stream");
}
void yonder_diag_layout_add(yonder_diag_t *d, const yonder_layout_stats_t *sample)
{
    if (d) layout_add(d, sample, &d->layout, "layout");
}
void yonder_diag_layout_stream_add(yonder_diag_t *d, const yonder_layout_stats_t *sample)
{
    if (d) layout_add(d, sample, &d->layout_stream, "layout stream");
}
