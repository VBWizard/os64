// net_record.c — the network record (net_record.h).

#include "net_record.h"

#include <stdarg.h>

#include "os64/fmt.h"
#include "os64/lock.h"
#include "os64/mem.h"
#include "os64/str.h"

// A message's storage: the request's head and body, then the answer's,
// each at its cap, in one allocation.
#define REQ_HEAD 0
#define REQ_BODY (REQ_HEAD + YONDER_NET_HEAD_SHOWN)
#define ANS_HEAD (REQ_BODY + YONDER_NET_BODY_SHOWN)
#define ANS_BODY (ANS_HEAD + YONDER_NET_HEAD_SHOWN)
#define STORE_SIZE (ANS_BODY + YONDER_NET_BODY_SHOWN)

typedef struct {
    // Written under the lock by the tap's thread; read under it by the window.
    uint32_t number;
    const yonder_net_tap_t *tap;        // who asked, and what its bodies are
    bool preflight;
    uint32_t redirect;                  // which redirect of its request this is, 0 for the first ask
    // The message whose redirect led to it (a preflight's: to the request it
    // is for), the one it asks again, and the preflight asked just before
    // it; 0 for none.
    uint32_t from_redirect, from_again, from_preflight;
    const char *url;                    // set before the message is published, never changed
    char method[HTTP_METHOD_NAME_MAX];
    int64_t asked_us, sent_us, headed_us, ended_us;
    uint32_t tries;                     // sends: the retry rule's second is the same message
    bool request_h2, answer_h2, has_body;
    int32_t status;
    char reason[HTTP_REASON_MAX];
    bool ended, redirected, has_why;
    os64_fetch_status_t end_status;
    char why[YONDER_NET_WHY_MAX];
    // Whole lengths; what is stored of each is at most its cap.
    uint64_t req_head, req_body, ans_head, ans_body;
    uint32_t stamp;                     // moved by every change
    uint8_t *store;                     // STORE_SIZE bytes; NULL once its last text is written
    // The window's alone.
    uint32_t written_stamp;
    bool written, final;
    uint64_t written_size;
    // Its index row, made from the same copy as its file at the write that
    // kept it, so the row says what the file says; a write that fails
    // leaves the row of the last that did not.
    char *row;
} Message;

// The numbers the index's last line says.
typedef struct {
    uint32_t asked, past_count, lost, past_bytes, kept;
} IndexCounts;

struct yonder_net_tap {
    yonder_net_t *net;
    os64_fetch_tap_t calls;
    yonder_net_asker_t asker;
    char *note;                         // NULL: the answers' bodies are shown
    // Under the lock.
    yonder_net_tap_t *prev, *next;      // the NET's list
    // The messages published for it, which point at it: a tap outlives its
    // job only while this is not 0, so the taps kept are no more than the
    // messages.
    uint32_t published;
    bool preflight_next;
    Message *current;
    // Numbers of its last request that was not a preflight and of the
    // preflight asked since it; the last kept; the redirects followed.
    uint32_t last_actual, last_preflight, last_kept, redirects;
    bool in_preflight;                  // the hop under way is a preflight
    bool last_redirected;               // last_actual ended as a redirect
};

struct yonder_net {
    os64_lock_t lock;
    uint32_t refs;                      // atomic: the record's hold, and each tap's job
    int64_t began_us;
    int64_t (*now_us)(void);
    // Under the lock.
    bool gone;                          // let go, or its last write begun: nothing more is numbered
    uint32_t asked, past_count, lost;
    uint32_t ended;                     // messages kept that have ended
    Message *messages[YONDER_NET_MESSAGES_MAX];
    yonder_net_tap_t *taps;
    // The window's alone.
    uint32_t ended_flushed;             // `ended` as the last flush began
    uint32_t omitted_flushed;           // `past_count + lost` as the last flush began
    uint32_t kept, past_bytes;
    uint64_t bytes, index_bytes;
    bool index_owed;                    // a row changed since the index was written
    IndexCounts index_counts;           // what the written index's last line says
    Message *seen[YONDER_NET_MESSAGES_MAX]; // each message as a flush found it
    Message copy;
    uint8_t *copy_store;
};

static const char *const kAskers[YONDER_NET_ASKERS] = {
    "document", "frame document", "form", "fetch", "xhr", "module", "script",
    "sheet", "picture", "font", "media", "beacon", "icon",
};

const char *yonder_net_asker_name(yonder_net_asker_t asker)
{
    return (unsigned)asker < YONDER_NET_ASKERS ? kAskers[asker] : "?";
}

static size_t smaller(uint64_t a, size_t b)
{
    return a < b ? (size_t)a : b;
}

// ── The NET's life ──────────────────────────────────────────────────────

yonder_net_t *yonder_net_new(int64_t began_us, int64_t (*now_us)(void))
{
    yonder_net_t *net = os64_calloc(1, sizeof(*net));
    if (net == NULL)
        return NULL;
    net->refs = 1;
    net->began_us = began_us;
    net->now_us = now_us;
    return net;
}

static void net_free(yonder_net_t *net)
{
    for (uint32_t i = 0; i < YONDER_NET_MESSAGES_MAX; i++) {
        Message *m = net->messages[i];
        if (m != NULL) {
            os64_free(m->store);
            os64_free((void *)m->url);
            os64_free(m->row);
            os64_free(m);
        }
    }
    for (yonder_net_tap_t *t = net->taps, *next; t != NULL; t = next) {
        next = t->next;
        os64_free(t->note);
        os64_free(t);
    }
    os64_free(net->copy_store);
    os64_free(net);
}

static void net_unref(yonder_net_t *net)
{
    if (__atomic_sub_fetch(&net->refs, 1, __ATOMIC_ACQ_REL) == 0)
        net_free(net);
}

void yonder_net_drop(yonder_net_t *net)
{
    if (net == NULL)
        return;
    os64_lock_acquire(&net->lock);
    net->gone = true;
    os64_lock_release(&net->lock);
    net_unref(net);
}

// ── A tap's calls, on the job's thread ──────────────────────────────────

// A request numbered, and its place among its tap's: which message it
// follows, if any. Under the lock.
typedef struct {
    uint32_t number, redirect, from_redirect, from_again, from_preflight;
    bool preflight;
} Numbered;

static Numbered number_it(yonder_net_t *net, yonder_net_tap_t *tap, uint32_t hop)
{
    // A request follows its tap's last one's redirect when libfetch says so
    // (`hop`) or when that one ended as a redirect: a job that follows its
    // own opens each hop as a first one. Any other request after the first
    // is the same one asked again (a validation answered for another
    // resource, say).
    Numbered n = {.number = ++net->asked, .preflight = tap->preflight_next};
    bool followed = tap->last_actual != 0 && (hop > 0 || tap->last_redirected);
    n.from_redirect = followed ? tap->last_actual : 0;
    n.from_again = !followed && !n.preflight ? tap->last_actual : 0;
    n.redirect = tap->redirects + (followed ? 1 : 0);
    tap->in_preflight = n.preflight;
    if (n.preflight) {
        tap->last_preflight = n.number;
    } else {
        n.from_preflight = tap->last_preflight;
        tap->last_preflight = 0;
        tap->last_actual = n.number;
        tap->last_redirected = false;
        tap->redirects = n.redirect;
    }
    tap->last_kept = 0;
    return n;
}

// A NUMBERED MESSAGE IS PUBLISHED IN THE SAME HOLD: the number is taken
// where the message is published or counted not kept (past the count, or
// for want of memory), so a flush that reads `asked` finds each number up
// to it published or counted, and a record that is gone numbers nothing.
static void tap_begin(void *ctx, const char *url, const char *method, uint32_t hop)
{
    yonder_net_tap_t *tap = ctx;
    yonder_net_t *net = tap->net;
    os64_lock_acquire(&net->lock);
    tap->current = NULL;
    // Whatever this request comes to, the tap's last message is not kept
    // until one is published for it.
    tap->last_kept = 0;
    if (net->gone) {
        os64_lock_release(&net->lock);
        return;
    }
    if (net->asked >= YONDER_NET_MESSAGES_MAX) {
        number_it(net, tap, hop);
        net->past_count++;
        os64_lock_release(&net->lock);
        return;
    }
    os64_lock_release(&net->lock);

    // Its storage, made now and never grown, outside the lock.
    size_t ulen = os64_strlen(url);
    Message *m = os64_calloc(1, sizeof(*m));
    uint8_t *store = os64_malloc(STORE_SIZE);
    char *copy = os64_malloc(ulen + 1);
    bool made = m != NULL && store != NULL && copy != NULL;
    if (made) {
        os64_memcpy(copy, url, ulen + 1);
        m->url = copy;
        os64_strcopy(m->method, sizeof(m->method), method);
        m->tap = tap;
        m->asked_us = net->now_us();
        m->sent_us = m->headed_us = m->ended_us = -1;
        m->store = store;
    }

    os64_lock_acquire(&net->lock);
    bool kept = false;
    if (!net->gone) {
        Numbered n = number_it(net, tap, hop);
        if (n.number > YONDER_NET_MESSAGES_MAX) {
            net->past_count++;
        } else if (!made) {
            net->lost++;
        } else {
            m->number = n.number;
            m->preflight = n.preflight;
            m->redirect = n.redirect;
            m->from_redirect = n.from_redirect;
            m->from_again = n.from_again;
            m->from_preflight = n.from_preflight;
            net->messages[n.number - 1] = m;
            tap->current = m;
            tap->last_kept = n.number;
            tap->published++;
            m->stamp++;
            kept = true;
        }
    }
    os64_lock_release(&net->lock);
    if (!kept) {
        os64_free(m);
        os64_free(store);
        os64_free(copy);
    }
}

// `n` bytes onto a part of the store at `*len`, as much as its cap holds
// (none once the window is done with it); the whole length counted. Under
// the lock.
static void put(Message *m, size_t at, size_t cap, uint64_t *len, const void *bytes, size_t n)
{
    if (m->store != NULL && *len < cap)
        os64_memcpy(m->store + at + *len, bytes, smaller(n, cap - (size_t)*len));
    *len += n;
}

static void tap_sent(void *ctx, const os64_fetch_sent_t *sent)
{
    yonder_net_tap_t *tap = ctx;
    int64_t now = tap->net->now_us();
    os64_lock_acquire(&tap->net->lock);
    Message *m = tap->current;
    if (m != NULL && m->tries++ == 0) {
        m->sent_us = now;
        m->request_h2 = sent->http2;
        if (sent->http2) {
            for (size_t i = 0; i < sent->count; i++) {
                const http_field_t *f = &sent->fields[i];
                put(m, REQ_HEAD, YONDER_NET_HEAD_SHOWN, &m->req_head, f->name, f->name_len);
                put(m, REQ_HEAD, YONDER_NET_HEAD_SHOWN, &m->req_head, ": ", 2);
                put(m, REQ_HEAD, YONDER_NET_HEAD_SHOWN, &m->req_head, f->value, f->value_len);
                put(m, REQ_HEAD, YONDER_NET_HEAD_SHOWN, &m->req_head, "\r\n", 2);
            }
        } else {
            put(m, REQ_HEAD, YONDER_NET_HEAD_SHOWN, &m->req_head, sent->text, sent->text_len);
        }
        m->has_body = sent->body != NULL;
        if (sent->body != NULL)
            put(m, REQ_BODY, YONDER_NET_BODY_SHOWN, &m->req_body, sent->body, sent->body_len);
    }
    if (m != NULL)
        m->stamp++;
    os64_lock_release(&tap->net->lock);
}

// A field too long to read is kept as its name alone on a line with no
// colon, which no field that was read can be.
static void tap_field(void *ctx, const char *name, size_t name_len, const char *value, size_t value_len)
{
    yonder_net_tap_t *tap = ctx;
    os64_lock_acquire(&tap->net->lock);
    Message *m = tap->current;
    if (m != NULL) {
        put(m, ANS_HEAD, YONDER_NET_HEAD_SHOWN, &m->ans_head, name, name_len);
        if (value != NULL) {
            put(m, ANS_HEAD, YONDER_NET_HEAD_SHOWN, &m->ans_head, ": ", 2);
            put(m, ANS_HEAD, YONDER_NET_HEAD_SHOWN, &m->ans_head, value, value_len);
        }
        put(m, ANS_HEAD, YONDER_NET_HEAD_SHOWN, &m->ans_head, "\r\n", 2);
        m->stamp++;
    }
    os64_lock_release(&tap->net->lock);
}

static void tap_headed(void *ctx, int32_t status, const char *reason, bool http2)
{
    yonder_net_tap_t *tap = ctx;
    int64_t now = tap->net->now_us();
    size_t rlen = reason != NULL ? smaller(os64_strlen(reason), HTTP_REASON_MAX - 1) : 0;
    os64_lock_acquire(&tap->net->lock);
    Message *m = tap->current;
    if (m != NULL) {
        m->headed_us = now;
        m->status = status;
        m->answer_h2 = http2;
        os64_memcpy(m->reason, reason != NULL ? reason : "", rlen);
        m->reason[rlen] = '\0';
        m->stamp++;
    }
    os64_lock_release(&tap->net->lock);
}

// A body that is not shown is counted and not copied.
static void tap_piece(void *ctx, const void *bytes, size_t n)
{
    yonder_net_tap_t *tap = ctx;
    os64_lock_acquire(&tap->net->lock);
    Message *m = tap->current;
    if (m != NULL) {
        if (tap->note == NULL)
            put(m, ANS_BODY, YONDER_NET_BODY_SHOWN, &m->ans_body, bytes, n);
        else
            m->ans_body += n;
        m->stamp++;
    }
    os64_lock_release(&tap->net->lock);
}

static void tap_end(void *ctx, os64_fetch_status_t status, bool redirected, const char *why)
{
    yonder_net_tap_t *tap = ctx;
    int64_t now = tap->net->now_us();
    size_t wlen = why != NULL ? smaller(os64_strlen(why), YONDER_NET_WHY_MAX - 1) : 0;
    os64_lock_acquire(&tap->net->lock);
    Message *m = tap->current;
    if (m != NULL) {
        tap->net->ended++;
        m->ended = true;
        m->ended_us = now;
        m->end_status = status;
        m->redirected = redirected;
        m->has_why = why != NULL;
        os64_memcpy(m->why, why != NULL ? why : "", wlen);
        m->why[wlen] = '\0';
        m->stamp++;
    }
    if (!tap->in_preflight)
        tap->last_redirected = redirected || status == OS64_FETCH_REDIRECT_STOPPED;
    tap->current = NULL;
    os64_lock_release(&tap->net->lock);
}

// ── A tap's life ────────────────────────────────────────────────────────

yonder_net_tap_t *yonder_net_tap(yonder_net_t *net, yonder_net_asker_t asker, const char *body_note)
{
    if (net == NULL)
        return NULL;
    yonder_net_tap_t *tap = os64_calloc(1, sizeof(*tap));
    char *note = NULL;
    if (tap == NULL || (body_note != NULL && (note = os64_malloc(os64_strlen(body_note) + 1)) == NULL)) {
        os64_free(tap);
        return NULL;
    }
    if (note != NULL)
        os64_memcpy(note, body_note, os64_strlen(body_note) + 1);
    tap->net = net;
    tap->asker = asker;
    tap->note = note;
    tap->calls = (os64_fetch_tap_t){tap_begin, tap_sent, tap_field, tap_headed, tap_piece, tap_end, tap};
    os64_lock_acquire(&net->lock);
    bool gone = net->gone;
    if (!gone) {
        tap->next = net->taps;
        if (net->taps != NULL)
            net->taps->prev = tap;
        net->taps = tap;
        __atomic_add_fetch(&net->refs, 1, __ATOMIC_RELAXED);
    }
    os64_lock_release(&net->lock);
    if (gone) {
        os64_free(note);
        os64_free(tap);
        return NULL;
    }
    return tap;
}

yonder_net_tap_t *yonder_net_tap_like(const yonder_net_tap_t *tap)
{
    return tap != NULL ? yonder_net_tap(tap->net, tap->asker, tap->note) : NULL;
}

const os64_fetch_tap_t *yonder_net_tap_calls(yonder_net_tap_t *tap)
{
    return tap != NULL ? &tap->calls : NULL;
}

void yonder_net_tap_preflight(yonder_net_tap_t *tap, bool on)
{
    if (tap == NULL)
        return;
    os64_lock_acquire(&tap->net->lock);
    tap->preflight_next = on;
    os64_lock_release(&tap->net->lock);
}

uint32_t yonder_net_tap_last(yonder_net_tap_t *tap)
{
    if (tap == NULL)
        return 0;
    os64_lock_acquire(&tap->net->lock);
    uint32_t last = tap->last_kept;
    os64_lock_release(&tap->net->lock);
    return last;
}

// A tap no message points at goes now; one that a message points at stays
// on the NET's list for the NET's life.
void yonder_net_tap_done(yonder_net_tap_t *tap)
{
    if (tap == NULL)
        return;
    yonder_net_t *net = tap->net;
    os64_lock_acquire(&net->lock);
    bool unused = tap->published == 0;
    if (unused) {
        if (tap->prev != NULL)
            tap->prev->next = tap->next;
        else
            net->taps = tap->next;
        if (tap->next != NULL)
            tap->next->prev = tap->prev;
    }
    os64_lock_release(&net->lock);
    if (unused) {
        os64_free(tap->note);
        os64_free(tap);
    }
    net_unref(net);
}

// ── The text (window thread) ────────────────────────────────────────────

typedef struct {
    char *p;
    size_t at, cap;
    bool short_of_memory;
} Text;

static void grow(Text *t, size_t more)
{
    if (t->short_of_memory || t->at + more + 1 <= t->cap)
        return;
    size_t cap = t->cap != 0 ? t->cap : 4096;
    while (cap < t->at + more + 1)
        cap *= 2;
    char *p = os64_realloc(t->p, cap);
    if (p == NULL) {
        t->short_of_memory = true;
        return;
    }
    t->p = p;
    t->cap = cap;
}

static void add(Text *t, const char *s, size_t n)
{
    grow(t, n);
    if (t->short_of_memory)
        return;
    os64_memcpy(t->p + t->at, s, n);
    t->at += n;
    t->p[t->at] = '\0';
}

static void adds(Text *t, const char *s)
{
    add(t, s, os64_strlen(s));
}

static void addf(Text *t, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void addf(Text *t, const char *fmt, ...)
{
    char line[256];
    va_list ap;
    va_start(ap, fmt);
    int32_t n = os64_vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    if (n > 0)
        add(t, line, smaller((uint64_t)n, sizeof(line) - 1));
}

// The length of the well-formed UTF-8 character at `p`, 0 for none.
static size_t utf8_at(const uint8_t *p, size_t n)
{
    uint8_t c = p[0];
    size_t len = c < 0x80 ? 1 : (c & 0xE0) == 0xC0 ? 2 : (c & 0xF0) == 0xE0 ? 3 : (c & 0xF8) == 0xF0 ? 4 : 0;
    if (len == 0 || len > n || (len == 2 && c < 0xC2) || (len == 4 && c > 0xF4))
        return 0;
    for (size_t i = 1; i < len; i++)
        if ((p[i] & 0xC0) != 0x80)
            return 0;
    if (len == 3 && ((c == 0xE0 && p[1] < 0xA0) || (c == 0xED && p[1] >= 0xA0)))
        return 0;
    if (len == 4 && ((c == 0xF0 && p[1] < 0x90) || (c == 0xF4 && p[1] >= 0x90)))
        return 0;
    return len;
}

// Bytes as text, the record's way: text as it is, and a byte that is not
// text (a control byte, 0x7F, one that is no part of a UTF-8 character)
// as `\xHH`, a backslash as `\\`. A tab stays in a message's file and is
// escaped in the index, whose fields it separates.
static void escaped(Text *t, const uint8_t *p, size_t n, bool tab_ok)
{
    static const char kHex[] = "0123456789abcdef";
    size_t run = 0;
    for (size_t i = 0; i < n;) {
        size_t len = utf8_at(p + i, n - i);
        bool plain = len > 1 || (len == 1 && ((p[i] >= 0x20 && p[i] < 0x7F && p[i] != '\\') ||
                                               (p[i] == '\t' && tab_ok)));
        if (plain) {
            i += len;
            run += len;
            continue;
        }
        add(t, (const char *)p + i - run, run);
        run = 0;
        if (p[i] == '\\') {
            add(t, "\\\\", 2);
        } else {
            char hex[4] = {'\\', 'x', kHex[p[i] >> 4], kHex[p[i] & 15]};
            add(t, hex, 4);
        }
        i++;
    }
    add(t, (const char *)p + n - run, run);
}

// Lines of a head, each behind `prefix`: split at CRLF (an HTTP/1.1 head's
// and the stored fields' line end); the blank line that ends a head is not
// a line of it. A field read by its name alone (no colon) says why.
static void head_lines(Text *t, const char *prefix, const uint8_t *p, size_t n, bool answer)
{
    size_t at = 0;
    while (at < n) {
        size_t end = at;
        while (end < n && !(p[end] == '\r' && end + 1 < n && p[end + 1] == '\n'))
            end++;
        if (end > at) {
            adds(t, prefix);
            escaped(t, p + at, end - at, true);
            if (answer && end < n && os64_memchr(p + at, ':', end - at) == NULL)
                adds(t, " (a line too long to read)");
            adds(t, "\n");
        }
        at = end < n ? end + 2 : n;
    }
}

// A body's lines, each behind `prefix`, split at LF, which a line of the
// file's own ends with; a CR before it is a byte of the body, `\x0d`.
static void body_lines(Text *t, const char *prefix, const uint8_t *p, size_t n)
{
    size_t at = 0;
    while (at < n) {
        size_t end = at;
        while (end < n && p[end] != '\n')
            end++;
        adds(t, prefix);
        escaped(t, p + at, end - at, true);
        adds(t, "\n");
        at = end + 1;
    }
}

static long ms_from(int64_t began, int64_t at)
{
    return (long)((at - began) / 1000);
}

// What a message's end was, in a file's words and in the index's.
static void outcome(Text *t, const Message *m, bool leaving, bool index)
{
    if (!m->ended) {
        adds(t, leaving ? (index ? "page left" : "the page left first")
                        : (index ? "under way" : "still under way when the record was written"));
        return;
    }
    if (m->redirected) {
        addf(t, index ? "%d redirected" : "redirected; its body was not read", (int)m->status);
        return;
    }
    if (m->end_status == OS64_FETCH_INTERRUPTED) {
        adds(t, "cancelled");
        return;
    }
    // Handed back unfollowed: the job judges it, and a request it follows
    // is the next message, after this one.
    if (m->end_status == OS64_FETCH_REDIRECT_STOPPED) {
        addf(t, index ? "%d redirect" : "a redirect, handed back to its asker to follow or refuse", (int)m->status);
        return;
    }
    bool headed = m->headed_us >= 0;
    if (m->end_status == OS64_FETCH_OK && !m->has_why) {
        if (index)
            addf(t, "%d", (int)m->status);
        else
            adds(t, "answered whole");
        return;
    }
    if (index && headed)
        addf(t, "%d ", (int)m->status);
    adds(t, m->end_status == OS64_FETCH_OK ? "ended early: " : "failed: ");
    escaped(t, (const uint8_t *)m->why, os64_strlen(m->why), !index);
}

// A body's length, and how much of it the file shows.
static void body_size(Text *t, const char *prefix, uint64_t len, bool ended)
{
    addf(t, "%sbody: %lu byte%s", prefix, (unsigned long)len, len == 1 ? "" : "s");
    if (!ended)
        addf(t, " so far, the first %lu shown\n", (unsigned long)smaller(len, YONDER_NET_BODY_SHOWN));
    else if (len <= YONDER_NET_BODY_SHOWN)
        adds(t, ", shown whole\n");
    else
        addf(t, ", the first %lu shown\n", (unsigned long)YONDER_NET_BODY_SHOWN);
}

static void render(Text *t, const yonder_net_t *net, const Message *m, const uint8_t *store, bool leaving)
{
    const yonder_net_tap_t *tap = m->tap;
    t->at = 0;
    addf(t, "message: %u\n", (unsigned)m->number);
    if (m->preflight)
        addf(t, "asked by: preflight, for a %s\n", yonder_net_asker_name(tap->asker));
    else
        addf(t, "asked by: %s\n", yonder_net_asker_name(tap->asker));
    if (m->from_redirect != 0 && m->preflight)
        addf(t, "after: message %u, which redirected the request it is for\n", (unsigned)m->from_redirect);
    else if (m->from_redirect != 0)
        addf(t, "after: message %u, which redirected it (redirect %u)\n", (unsigned)m->from_redirect,
             (unsigned)m->redirect);
    else if (m->from_again != 0)
        addf(t, "after: message %u, the same request asked again\n", (unsigned)m->from_again);
    if (m->from_preflight != 0)
        addf(t, "after: the preflight in message %u\n", (unsigned)m->from_preflight);
    addf(t, "asked: %ld ms after the navigation began\n", ms_from(net->began_us, m->asked_us));
    adds(t, "method: ");
    escaped(t, (const uint8_t *)m->method, os64_strlen(m->method), true);
    adds(t, "\naddress: ");
    escaped(t, (const uint8_t *)m->url, os64_strlen(m->url), true);
    adds(t, "\n");
    if (m->sent_us >= 0)
        addf(t, "sent: %ld ms, %s%s\n", ms_from(net->began_us, m->sent_us), m->request_h2 ? "HTTP/2" : "HTTP/1.1",
             m->tries > 1 ? ", twice (sent again on a fresh connection)" : "");
    else
        adds(t, "sent: no\n");
    if (m->headed_us >= 0 && m->sent_us >= 0)
        addf(t, "answered: %ld ms, %ld ms after it was sent\n", ms_from(net->began_us, m->headed_us),
             ms_from(m->sent_us, m->headed_us));
    else if (m->headed_us >= 0)
        addf(t, "answered: %ld ms\n", ms_from(net->began_us, m->headed_us));
    else
        adds(t, "answered: no\n");
    if (m->ended)
        addf(t, "ended: %ld ms, ", ms_from(net->began_us, m->ended_us));
    else
        adds(t, "ended: ");
    outcome(t, m, leaving, false);
    adds(t, "\n");

    if (m->sent_us >= 0) {
        head_lines(t, "> ", store + REQ_HEAD, smaller(m->req_head, YONDER_NET_HEAD_SHOWN), false);
        if (m->req_head > YONDER_NET_HEAD_SHOWN)
            addf(t, "> head: %lu bytes, the first %lu shown\n", (unsigned long)m->req_head,
                 (unsigned long)YONDER_NET_HEAD_SHOWN);
        if (!m->has_body)
            adds(t, "> body: none\n");
        else
            body_size(t, "> ", m->req_body, true);
        body_lines(t, ">| ", store + REQ_BODY, smaller(m->req_body, YONDER_NET_BODY_SHOWN));
    }
    if (m->headed_us >= 0) {
        addf(t, "< status: %d", (int)m->status);
        if (m->reason[0] != '\0') {
            adds(t, " ");
            escaped(t, (const uint8_t *)m->reason, os64_strlen(m->reason), true);
        }
        adds(t, m->answer_h2 ? " (HTTP/2)\n" : "\n");
        head_lines(t, "< ", store + ANS_HEAD, smaller(m->ans_head, YONDER_NET_HEAD_SHOWN), true);
        if (m->ans_head > YONDER_NET_HEAD_SHOWN)
            addf(t, "< head: %lu bytes, the first %lu shown\n", (unsigned long)m->ans_head,
                 (unsigned long)YONDER_NET_HEAD_SHOWN);
        if (tap->note != NULL) {
            addf(t, "< body: %lu byte%s%s, not shown: ", (unsigned long)m->ans_body, m->ans_body == 1 ? "" : "s",
                 m->ended ? "" : " so far");
            adds(t, tap->note);
            adds(t, "\n");
        } else {
            body_size(t, "< ", m->ans_body, m->ended);
            body_lines(t, "<| ", store + ANS_BODY, smaller(m->ans_body, YONDER_NET_BODY_SHOWN));
        }
    }
    adds(t, "end\n");
}

// A message's index row, from the copy its file is rendered from.
static void render_row(Text *t, const Message *c, bool leaving)
{
    t->at = 0;
    addf(t, "%u\t%s%s\t", (unsigned)c->number, c->preflight ? "preflight " : "", yonder_net_asker_name(c->tap->asker));
    escaped(t, (const uint8_t *)c->method, os64_strlen(c->method), false);
    adds(t, "\t");
    escaped(t, (const uint8_t *)c->url, os64_strlen(c->url), false);
    adds(t, "\t");
    outcome(t, c, leaving, true);
    addf(t, "\t%lu\t%lu\n", (unsigned long)c->req_body, (unsigned long)c->ans_body);
}

// The index: the rows of the messages kept, in number order, and a last
// line that counts what was not, as `n` says.
static void render_index(Text *t, yonder_net_t *net, const IndexCounts *n)
{
    t->at = 0;
    adds(t, "# yonder network record 1\n"
            "# number, asked by, method, address, outcome, bytes sent, bytes answered (tab-separated)\n");
    uint32_t unlisted = 0;
    for (uint32_t i = 0; i < YONDER_NET_MESSAGES_MAX; i++) {
        const Message *m = net->seen[i];
        if (m == NULL || m->row == NULL)
            continue;
        if (unlisted != 0) {
            unlisted++;
            continue;
        }
        size_t at = t->at;
        adds(t, m->row);
        if (t->at + 256 > YONDER_NET_INDEX_ROOM && !t->short_of_memory) {
            t->at = at;
            t->p[at] = '\0';
            unlisted = 1;
        }
    }
    if (unlisted != 0)
        addf(t, "# %u messages kept and not listed: the index is past its %lu KiB\n", (unsigned)unlisted,
             (unsigned long)(YONDER_NET_INDEX_ROOM >> 10));
    addf(t, "# kept %u of %u; not kept: %u past %u messages, %u past %lu MiB, %u for want of memory or a write\n",
         (unsigned)n->kept, (unsigned)n->asked, (unsigned)n->past_count, (unsigned)YONDER_NET_MESSAGES_MAX,
         (unsigned)n->past_bytes, (unsigned long)(YONDER_NET_BYTES_MAX >> 20), (unsigned)n->lost);
}

// ── Writing (window thread) ─────────────────────────────────────────────

void yonder_net_flush(yonder_net_t *net, const yonder_net_writer_t *writer, bool leaving)
{
    if (net == NULL)
        return;
    if (net->copy_store == NULL && (net->copy_store = os64_malloc(STORE_SIZE)) == NULL)
        return;
    Text text = {0}, row = {0};
    os64_lock_acquire(&net->lock);
    uint32_t asked = net->asked;
    // THE DEPARTURE FLUSH IS TERMINAL: nothing is numbered after it begins,
    // so every message is in its range and written a last time (one not
    // ended as left), and a later flush finds each of them final.
    if (leaving)
        net->gone = true;
    net->ended_flushed = net->ended;
    net->omitted_flushed = net->past_count + net->lost;
    os64_lock_release(&net->lock);
    for (uint32_t i = 0; i < asked && i < YONDER_NET_MESSAGES_MAX; i++) {
        // Copied out under the lock; rendered and written after it.
        os64_lock_acquire(&net->lock);
        Message *m = net->messages[i];
        net->seen[i] = m;
        bool due = m != NULL && !m->final && (!m->written || m->written_stamp != m->stamp || leaving);
        if (due) {
            net->copy = *m;
            os64_memcpy(net->copy_store + REQ_HEAD, m->store + REQ_HEAD, smaller(m->req_head, YONDER_NET_HEAD_SHOWN));
            os64_memcpy(net->copy_store + REQ_BODY, m->store + REQ_BODY, smaller(m->req_body, YONDER_NET_BODY_SHOWN));
            os64_memcpy(net->copy_store + ANS_HEAD, m->store + ANS_HEAD, smaller(m->ans_head, YONDER_NET_HEAD_SHOWN));
            os64_memcpy(net->copy_store + ANS_BODY, m->store + ANS_BODY, smaller(m->ans_body, YONDER_NET_BODY_SHOWN));
        }
        os64_lock_release(&net->lock);
        if (!due)
            continue;
        const Message *c = &net->copy;
        bool last = c->ended || leaving;
        render(&text, net, c, net->copy_store, leaving);
        render_row(&row, c, leaving);
        char *kept_row = NULL;
        if (!row.short_of_memory && (kept_row = os64_malloc(row.at + 1)) != NULL)
            os64_memcpy(kept_row, row.p, row.at + 1);
        bool written = false;
        if (text.short_of_memory || kept_row == NULL) {
            // Not written; counted below as lost when it never was.
        } else if (net->bytes - net->index_bytes - m->written_size + text.at >
                   YONDER_NET_BYTES_MAX - YONDER_NET_INDEX_ROOM) {
            if (!m->written)
                net->past_bytes++;
            m->final = true;
        } else if (writer->message(writer->ctx, c->number, text.p, text.at) == 0) {
            written = true;
        }
        if (written) {
            if (!m->written)
                net->kept++;
            net->bytes = net->bytes - m->written_size + text.at;
            m->written = true;
            m->written_size = text.at;
            m->written_stamp = c->stamp;
            os64_free(m->row);
            m->row = kept_row;
            kept_row = NULL;
            net->index_owed = true;
        } else if (!m->final) {
            // A write that failed is not tried again: the folder is not
            // what this record can say it is.
            if (!m->written) {
                os64_lock_acquire(&net->lock);
                net->lost++;
                os64_lock_release(&net->lock);
            }
            m->final = true;
        }
        os64_free(kept_row);
        text.short_of_memory = row.short_of_memory = false;
        if (last)
            m->final = true;
        if (m->final) {
            // Its last text written, or never to be: its storage goes, and
            // a tap still hearing it counts what it hears and keeps none.
            os64_lock_acquire(&net->lock);
            uint8_t *store = m->store;
            m->store = NULL;
            os64_lock_release(&net->lock);
            os64_free(store);
        }
    }
    // The index is owed when a row changed or a number on its last line
    // moved, and written once a message is kept.
    IndexCounts n = {.past_bytes = net->past_bytes, .kept = net->kept};
    os64_lock_acquire(&net->lock);
    n.asked = net->asked;
    n.past_count = net->past_count;
    n.lost = net->lost;
    os64_lock_release(&net->lock);
    bool moved = n.asked != net->index_counts.asked || n.past_count != net->index_counts.past_count ||
                 n.lost != net->index_counts.lost || n.past_bytes != net->index_counts.past_bytes ||
                 n.kept != net->index_counts.kept;
    if (n.kept != 0 && (net->index_owed || moved)) {
        render_index(&text, net, &n);
        if (!text.short_of_memory && writer->index(writer->ctx, text.p, text.at) == 0) {
            net->bytes = net->bytes - net->index_bytes + text.at;
            net->index_bytes = text.at;
            net->index_owed = false;
            net->index_counts = n;
        }
    }
    os64_free(text.p);
    os64_free(row.p);
}

bool yonder_net_owed(yonder_net_t *net)
{
    if (net == NULL)
        return false;
    os64_lock_acquire(&net->lock);
    bool owed = net->ended != net->ended_flushed || net->past_count + net->lost != net->omitted_flushed;
    os64_lock_release(&net->lock);
    return owed;
}

void yonder_net_counts(yonder_net_t *net, yonder_net_counts_t *out)
{
    *out = (yonder_net_counts_t){0};
    if (net == NULL)
        return;
    os64_lock_acquire(&net->lock);
    out->asked = net->asked;
    out->past_count = net->past_count;
    out->lost = net->lost;
    os64_lock_release(&net->lock);
    out->kept = net->kept;
    out->past_bytes = net->past_bytes;
}
