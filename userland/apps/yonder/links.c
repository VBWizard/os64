// links.c: a window's links to the windows it opened and to its opener
// (links.h; WINDOW_OPEN.md § 6 and "WO.3a, as built").

#include "links.h"

#include "os64/bell.h"
#include "os64/fmt.h"
#include "os64/io.h"
#include "os64/lock.h"
#include "os64/mem.h"
#include "os64/proc.h"
#include "os64/str.h"
#include "os64/syscall_numbers.h"
#include "os64/thread.h"

// A record on its way in (the payload follows the node) or out.
typedef struct LinkNode {
    struct LinkNode *next;
    uint8_t type;           // 0: END, the writer's last at leaving, which writes nothing
    bool last;              // the writer closes its end after this one
    uint32_t length;        // in: the payload's; out: the head's
    uint64_t queued_us;     // in: when the reader took it whole
    uint64_t number;        // in: its place then among the page's queued tasks
    uint8_t *bytes;         // in: the payload; out: the head
    uint8_t *pack;          // out: a MESSAGE's or a PORT's pack, the link's to free
    uint32_t pack_length;
    bool own_bytes;         // out: `bytes` is an allocation of its own
} LinkNode;

// A send node carries any head but NAVIGATE's and STATE's inline.
#define SEND_INLINE (OWL_HEADER_BYTES + OWL_MESSAGE_HEAD_MAX)
#define STATE_BYTES (OWL_HEADER_BYTES + OWL_STATE_MAX)

typedef struct LinkSlot {
    struct links *t;
    uint32_t index;
    links_state_t state;
    uint64_t generation;
    bool child;             // a child link: this side is the opener
    bool closing;           // CLOSE asked: verbs answer closed
    const void *context, *cluster;
    uint8_t name[OWL_NAME_MAX];
    uint32_t name_length;
    char asked_origin[OWL_ORIGIN_MAX + 1];  // the asking document's, at its open
    char mirror_address[OWL_ADDRESS_MAX + 1];
    char mirror_origin[OWL_ORIGIN_MAX + 1];
    uint64_t serial;
    uint8_t start[OWL_START_MAX];
    size_t start_length, navigate_at;
    int32_t in, out, copy;
    int32_t row;            // the process row, -1 for none
    int64_t reader, writer; // thread handles, -1 for none
    os64_bell_t rbell, wbell;
    uint8_t *rest;          // the parent link's bytes read past the start
    size_t rest_length;

    // Shared with the threads, under `lock`.
    os64_lock_t lock;
    LinkNode *rq_head, *rq_tail;
    uint32_t rq_records;
    uint64_t rq_bytes;
    LinkNode *sq_head, *sq_tail;
    uint64_t sq_bytes;
    LinkNode *free_nodes;
    // `stopped`: the reader met a broken rule and reads no more.
    bool eof, stopped, ended_mid, timed_out, read_failed, write_failed, reader_done, writer_done, retired;
    bool state_busy;
    uint32_t rule;
    uint64_t out_records, out_bytes;

    // A thread has something for the page (atomic).
    uint32_t rang;
    // The page list's size, published for the reader's bound (atomic).
    uint32_t page_records_seen;
    uint64_t page_bytes_seen;

    // The page's own.
    LinkNode *page_head, *page_tail;
    uint32_t page_records;
    uint64_t page_bytes;
    bool p_eof, p_stopped, p_ended_mid, p_timed_out, p_read_failed, p_write_failed, p_reader_done, p_writer_done;
    uint32_t p_rule;
    bool ended, killed;
    bool close_taken;       // the parent link: CLOSE applied, the window leaving
    uint64_t close_by_us;   // CLOSE asked: the child's end-of-file by then, or it is killed; 0 for none
    uint64_t state_sent;
    uint64_t in_records, in_bytes, full;
    uint64_t arrivals[LINKS_ARRIVALS];
    links_end_t end;
    uint32_t end_rule;
    LinkNode state_node;
    uint8_t state_bytes[STATE_BYTES];
    // The record that ends this side's writing (CLOSE, SEVER, CLOSING or
    // the END at leaving), in the slot's own node so it needs no memory. A
    // link writes at most one: `term_queued` once it is on its way.
    LinkNode term_node;
    uint8_t term_bytes[SEND_INLINE];
    bool term_queued;
    uint8_t start_policy;   // the start NAVIGATE's opener_policy, kept while ASKING may rewrite it
    // A question (LINKS_ASKED, LINKS_ASKED_UNLINKED): nothing starts until
    // links_answer. `unlinked`: the window has no link (noopener), its
    // start bytes held here while asked; its token is never a page's.
    // `hello`: HELLO as composed without the jar's bit, and its length,
    // so start() can put it again in place once the watch is decided.
    bool question, unlinked;
    owl_hello_t hello;
    size_t hello_length;

    // The jar (the page's own). `jar_on`: the link is told the jar's
    // changes; `told_through` is its cursor, `told_us` the clock of the
    // turn it was last told at or after. `jar_end_owed`: HELLO said the
    // opener's first tell follows, and the JAR completing it has not been
    // queued.
    bool jar_on, jar_end_owed;
    uint64_t told_through, told_us;
    uint64_t jar_told_changes, jar_told_records, jar_heard_changes, jar_heard_records;
    uint64_t jar_same, jar_dropped, jar_refused;

    // The lanes (the page's own). `lanes_given` is the counter a lane's
    // number comes from; `ended_told`: env.ended has been called.
    uint32_t lanes_given;
    bool ended_told;
    uint64_t lanes_closed, port_out, port_in, port_no_lane, port_full;
    // The PORT at the head the page answered LATER is not asked again
    // before `port_later_us` (0: none held); `port_later` counts LATERs.
    uint64_t port_later_us, port_later;
} LinkSlot;

// A lane's number is (count << 1) | role, held in 32 bits.
#define LANES_GIVEN_MAX 0x7FFFFFFFu

typedef struct {
    int64_t pid;
    bool used;
    bool exit_owed;
} LinkRow;

struct links {
    links_env_t env;
    LinkSlot *slots[LINKS_SLOTS];
    uint64_t generations[LINKS_SLOTS];
    LinkRow rows[LINKS_PROCESSES];
    links_counts_t counts;
    links_token_t parent;
    bool disowned;
    bool focused;           // FOCUS applied this pass
    char doc_address[OWL_ADDRESS_MAX + 1];
    char doc_origin[OWL_ORIGIN_MAX + 1];
    uint64_t doc_serial;
    // What each slot's last link came to, kept as its slot was freed
    // (links_last).
    bool has_last[LINKS_SLOTS];
    links_info_t last[LINKS_SLOTS];
    char last_origin[LINKS_SLOTS][OWL_ORIGIN_MAX + 1];
    // The jar: watched while a link is told (`scratch` is a tell's bytes
    // before they are queued), `told_oldest` the last stamp given to
    // env.jar->told, `now_us` the last turn's clock, which a tell outside
    // the turn is stamped with.
    bool watching;
    uint8_t *scratch;
    uint64_t told_oldest, now_us;
    // The opened window's first load (links_hold): `hold_superseded`,
    // another navigation began while it was held (the parent link's
    // NAVIGATE, or one the face told with links_hold_supersede).
    bool holding, hold_end_seen, hold_superseded;
    uint64_t hold_by_us;
};

_Static_assert(LINKS_JAR_CAP <= OWL_JAR_CHANGES_MAX, "a tell's bytes fit one JAR");

static const char *const kLinkRuleNames[] = {
    "hello not first", "hello again", "version", "role", "direction", "javascript", "no memory", "policy",
    "jar changes", "lane",
};
_Static_assert(sizeof(kLinkRuleNames) / sizeof(kLinkRuleNames[0]) == LINKS_RULE_PAST_LAST - LINKS_RULE_HELLO_NOT_FIRST,
               "a name for each of the link's own rules");

const char *links_rule_name(uint32_t rule)
{
    if (rule < LINKS_RULE_HELLO_NOT_FIRST) return owl_rule_name((owl_rule_t)rule);
    uint32_t i = rule - LINKS_RULE_HELLO_NOT_FIRST;
    if (i >= sizeof(kLinkRuleNames) / sizeof(kLinkRuleNames[0])) return "unknown rule";
    return kLinkRuleNames[i];
}

static const char *const kEndNames[] = {
    "none", "end of file", "ended mid-record", "closing", "broken", "severed", "hello timeout",
    "killed", "spawn failed", "write failed", "read failed", "no memory",
};
_Static_assert(sizeof(kEndNames) / sizeof(kEndNames[0]) == LINKS_ENDS, "a name for each end");

const char *links_end_name(links_end_t end)
{
    if ((unsigned)end >= sizeof(kEndNames) / sizeof(kEndNames[0])) return "unknown";
    return kEndNames[end];
}

static uint32_t deadline_ms(uint32_t asked, uint32_t standard) { return asked ? asked : standard; }

static void copy_text(char *out, size_t capacity, const char *text)
{
    size_t n = os64_strlen(text);
    if (n >= capacity) n = capacity - 1;
    os64_memcpy(out, text, n);
    out[n] = 0;
}

static owl_span_t text_span(const char *s) { return (owl_span_t){(const uint8_t *)s, (uint32_t)os64_strlen(s)}; }

// ── Tokens ───────────────────────────────────────────────────────────────

static links_token_t token_of(const LinkSlot *s) { return (s->generation << 4) | (s->index + 1); }

static LinkSlot *slot_of(const links_t *t, links_token_t token)
{
    if (!t || token == LINKS_NO_TOKEN) return NULL;
    uint64_t low = token & 15u;
    if (low == 0 || low > LINKS_SLOTS) return NULL;
    LinkSlot *s = t->slots[low - 1];
    if (!s || s->generation != token >> 4) return NULL;
    return s;
}

static bool live(const LinkSlot *s)
{
    if (s->closing) return false;
    return s->state == LINKS_ASKING || s->state == LINKS_STARTING || s->state == LINKS_OPEN;
}

// ── Rings ────────────────────────────────────────────────────────────────

// A thread tells the page to look at this link.
static void page_ring(LinkSlot *s)
{
    __atomic_store_n(&s->rang, 1u, __ATOMIC_RELEASE);
    s->t->env.ring(s->t->env.opaque);
}

static void ring(os64_bell_t *bell)
{
    if (bell->handle >= 0) os64_bell_ring(bell);
}

// ── The table ────────────────────────────────────────────────────────────

static links_t *table_new(const links_env_t *env)
{
    links_t *t = os64_malloc(sizeof(*t));
    if (!t) return NULL;
    os64_memset(t, 0, sizeof(*t));
    t->env = *env;
    for (uint32_t i = 0; i < LINKS_SLOTS; i++) t->generations[i] = 1;
    copy_text(t->doc_address, sizeof(t->doc_address), "about:blank");
    copy_text(t->doc_origin, sizeof(t->doc_origin), "null");
    return t;
}

links_t *links_make(const links_env_t *env) { return table_new(env); }

static LinkSlot *slot_new(links_t *t, uint32_t index)
{
    LinkSlot *s = os64_malloc(sizeof(*s));
    if (!s) return NULL;
    os64_memset(s, 0, sizeof(*s));
    s->t = t;
    s->index = index;
    s->generation = t->generations[index];
    s->in = s->out = s->copy = -1;
    s->row = -1;
    s->reader = s->writer = -1;
    s->rbell = (os64_bell_t)OS64_BELL_NONE;
    s->wbell = (os64_bell_t)OS64_BELL_NONE;
    s->state_node.bytes = s->state_bytes;
    s->term_node.bytes = s->term_bytes;
    t->slots[index] = s;
    return s;
}

static void node_free(links_t *t, LinkNode *n)
{
    if (n->pack) t->env.pack_free(n->pack);
    if (n->own_bytes) os64_free(n->bytes);
    os64_free(n);
}

static void list_free(LinkSlot *s, LinkNode *n)
{
    while (n) {
        LinkNode *next = n->next;
        if (n != &s->state_node && n != &s->term_node) node_free(s->t, n);
        n = next;
    }
}

static void info_of(const LinkSlot *s, links_info_t *out);

// The slot's threads are joined (or never ran): its storage goes and the
// generation moves, so every token that named it now names nothing. What
// the link came to stays for the record.
static void slot_free(LinkSlot *s)
{
    links_t *t = s->t;
    uint32_t i = s->index;
    // A question freed before its answer was withdrawn.
    if (s->question) t->counts.withdrawn++;
    info_of(s, &t->last[i]);
    copy_text(t->last_origin[i], sizeof(t->last_origin[i]), s->mirror_origin);
    t->last[i].origin = t->last_origin[i];
    t->last[i].pid = -1;
    t->has_last[i] = true;
    list_free(s, s->rq_head);
    list_free(s, s->sq_head);
    list_free(s, s->page_head);
    list_free(s, s->free_nodes);
    os64_bell_close(&s->rbell);
    os64_bell_close(&s->wbell);
    if (s->rest) os64_free(s->rest);
    t->generations[s->index]++;
    t->slots[s->index] = NULL;
    os64_free(s);
}

static int32_t row_take(links_t *t, int64_t pid)
{
    for (uint32_t i = 0; i < LINKS_PROCESSES; i++)
        if (!t->rows[i].used) {
            t->rows[i] = (LinkRow){pid, true, false};
            return (int32_t)i;
        }
    return -1;
}

static uint32_t processes(const links_t *t)
{
    uint32_t n = 0;
    for (uint32_t i = 0; i < LINKS_PROCESSES; i++) n += t->rows[i].used;
    // A link in ASKING is a process to come.
    for (uint32_t i = 1; i < LINKS_SLOTS; i++) n += t->slots[i] && t->slots[i]->state == LINKS_ASKING;
    return n;
}

// ── The page list ────────────────────────────────────────────────────────

static void page_publish(LinkSlot *s)
{
    __atomic_store_n(&s->page_records_seen, s->page_records, __ATOMIC_RELEASE);
    __atomic_store_n(&s->page_bytes_seen, s->page_bytes, __ATOMIC_RELEASE);
}

// The head of the page list is done with. When the list falls below half
// of either bound, a reader held for room may read again.
static void page_pop(LinkSlot *s)
{
    LinkNode *n = s->page_head;
    bool was_half = s->page_records >= LINKS_RECEIVE_RECORDS / 2 || s->page_bytes >= LINKS_RECEIVE_BYTES / 2;
    // A PORT held for LATER is the head: its deadline goes with it, taken
    // or dropped, or the page would be woken for it ever after.
    s->port_later_us = 0;
    s->page_head = n->next;
    if (!s->page_head) s->page_tail = NULL;
    s->page_records--;
    s->page_bytes -= n->length;
    page_publish(s);
    node_free(s->t, n);
    bool is_half = s->page_records >= LINKS_RECEIVE_RECORDS / 2 || s->page_bytes >= LINKS_RECEIVE_BYTES / 2;
    if (was_half && !is_half) ring(&s->rbell);
}

static void page_drop_all(LinkSlot *s)
{
    while (s->page_head) page_pop(s);
}

// ── Sending ──────────────────────────────────────────────────────────────

// A send node from the free list, or a new one.
static LinkNode *send_node(LinkSlot *s)
{
    os64_lock_acquire(&s->lock);
    LinkNode *n = s->free_nodes;
    if (n) s->free_nodes = n->next;
    os64_lock_release(&s->lock);
    if (!n) {
        n = os64_malloc(sizeof(*n) + SEND_INLINE);
        if (!n) return NULL;
    }
    *n = (LinkNode){.bytes = (uint8_t *)(n + 1)};
    return n;
}

static void send_append(LinkSlot *s, LinkNode *n)
{
    os64_lock_acquire(&s->lock);
    bool was_empty = s->sq_head == NULL;
    if (s->sq_tail) s->sq_tail->next = n;
    else s->sq_head = n;
    s->sq_tail = n;
    s->sq_bytes += n->length + n->pack_length;
    os64_lock_release(&s->lock);
    if (was_empty) ring(&s->wbell);
}

// Whether `bytes` more wait behind what is queued within LINKS_SEND_BYTES.
// Every record but the slot's last is held to it, so a writer held by a
// peer that reads nothing holds a bounded queue.
static bool send_room(LinkSlot *s, uint64_t bytes)
{
    os64_lock_acquire(&s->lock);
    bool room = s->sq_bytes + bytes <= LINKS_SEND_BYTES;
    os64_lock_release(&s->lock);
    return room;
}

// A node had and not queued, back on the free list; its pack stays the
// caller's.
static void send_unneeded(LinkSlot *s, LinkNode *n)
{
    n->pack = NULL;
    os64_lock_acquire(&s->lock);
    n->next = s->free_nodes;
    s->free_nodes = n;
    os64_lock_release(&s->lock);
}

// The bytes `follow` adds behind a record, or UINT64_MAX when one is out
// of owl's bounds.
static uint64_t follow_bytes(const links_port_record_t *follow, size_t count)
{
    uint64_t bytes = 0;
    for (size_t i = 0; i < count; i++) {
        if (follow[i].lane == 0 || follow[i].pack_length == 0 || follow[i].pack_length > OWL_PACK_MAX)
            return UINT64_MAX;
        bytes += OWL_PORT_HEAD_BYTES + follow[i].pack_length;
    }
    return bytes;
}

// `head` queued with a PORT for each of `follow` behind it, or none of
// them: every node is had before any is queued, so a refusal takes no pack.
static links_answer_t send_batch(LinkSlot *s, LinkNode *head, const links_port_record_t *follow, size_t count)
{
    LinkNode *nodes = NULL, **tail = &nodes;
    for (size_t i = 0; i < count; i++) {
        LinkNode *n = send_node(s);
        if (!n) {
            while (nodes) {
                LinkNode *next = nodes->next;
                send_unneeded(s, nodes);
                nodes = next;
            }
            send_unneeded(s, head);
            s->full++;
            return LINKS_IS_FULL;
        }
        n->type = OWL_PORT;
        n->length = (uint32_t)owl_put_port_head(n->bytes, SEND_INLINE, follow[i].lane, (uint32_t)follow[i].pack_length);
        n->pack = follow[i].pack;
        n->pack_length = (uint32_t)follow[i].pack_length;
        *tail = n;
        tail = &n->next;
    }
    send_append(s, head);
    while (nodes) {
        LinkNode *next = nodes->next;
        nodes->next = NULL;
        send_append(s, nodes);
        nodes = next;
    }
    s->port_out += count;
    return LINKS_OK;
}

// ── The jar ──────────────────────────────────────────────────────────────

static bool delivering(const LinkSlot *s);

typedef enum { TELL_HELD, TELL_EXEMPT } TellRoom;

// What the jar has for link `s` past its cursor, queued as JARs behind what
// the link has queued already. Each JAR is held to the send bound but for
// TELL_EXEMPT, the tell ahead of a record that ends the link's writing.
// The JAR whose changes reach the jar's latest stamp carries OWL_JAR_END
// while one is owed, and an empty JAR carries it when nothing was left to
// tell. True when the cursor reached the latest stamp; false when a JAR did
// not fit or memory was short (counted in `full`), the cursor then after
// the last JAR queued, so nothing is skipped and the rest is told later.
static bool jar_tell(LinkSlot *s, TellRoom room)
{
    links_t *t = s->t;
    if (!s->jar_on || !t->watching || s->term_queued || s->state == LINKS_ASKING) return true;
    const links_jar_t *jar = t->env.jar;
    uint64_t target = jar->tells(t->env.opaque);
    if (s->told_through >= target && !s->jar_end_owed) return true;
    s->told_us = t->now_us;
    while (s->told_through < target || s->jar_end_owed) {
        uint64_t through = s->told_through;
        size_t n = 0;
        if (through < target) {
            // A change is not told back to the link it came from, by the
            // slot's number. The opener's first tell skips nothing: the
            // window has told nothing yet, and what a slot's last occupant
            // brought is marked with the same number. A change of the
            // window's own echoed in a tell that goes in pieces applies
            // as `same`. The window's parent link owes no END, so it skips
            // what its opener told it.
            uint8_t skip = s->jar_end_owed ? 0 : (uint8_t)(s->index + 1);
            n = jar->tell(t->env.opaque, s->told_through, skip, t->scratch, LINKS_JAR_CAP, &through);
            // Nothing covered: the jar was short of memory to sort.
            if (through == s->told_through) {
                s->full++;
                return false;
            }
        }
        bool end = s->jar_end_owed && through >= target;
        // Bytes to send, or the END owed on none; otherwise the stamps
        // covered were this link's own changes, which it is not told.
        if (n > 0 || end) {
            size_t size = OWL_JAR_HEAD_BYTES + n;
            LinkNode *node = room == TELL_EXEMPT || send_room(s, size) ? send_node(s) : NULL;
            uint8_t *bytes = node ? os64_malloc(size) : NULL;
            if (!bytes) {
                if (node) os64_free(node);
                s->full++;
                return false;
            }
            owl_put_jar_head(bytes, size, end ? OWL_JAR_END : 0, (uint32_t)n);
            os64_memcpy(bytes + OWL_JAR_HEAD_BYTES, t->scratch, n);
            int32_t changes = jar->changes(t->scratch, n);
            node->type = OWL_JAR;
            node->bytes = bytes;
            node->own_bytes = true;
            node->length = (uint32_t)size;
            send_append(s, node);
            s->jar_told_records++;
            s->jar_told_changes += changes > 0 ? (uint64_t)changes : 0;
        }
        s->told_through = through;
        if (end) s->jar_end_owed = false;
    }
    return true;
}

// A link the jar's changes are still told to: its cursor holds back what
// the jar may forget.
static bool jar_live(const LinkSlot *s)
{
    return s->jar_on && !s->term_queued && !s->ended && delivering(s);
}

// The first link to be told: the jar starts stamping. False when it will
// not (cookies off, no memory); the link is then told nothing.
static bool jar_begin(links_t *t)
{
    if (t->watching) return true;
    if (!t->env.jar) return false;
    t->scratch = os64_malloc(LINKS_JAR_CAP);
    if (!t->scratch) return false;
    if (!t->env.jar->watch(t->env.opaque)) {
        os64_free(t->scratch);
        t->scratch = NULL;
        return false;
    }
    t->watching = true;
    t->told_oldest = 0;
    return true;
}

static void jar_end(links_t *t)
{
    t->env.jar->unwatch(t->env.opaque);
    os64_free(t->scratch);
    t->scratch = NULL;
    t->watching = false;
    t->told_oldest = 0;
    // A link left over is told nothing: a later watch starts its stamps
    // again, and only the links made then are told them.
    for (uint32_t i = 0; i < LINKS_SLOTS; i++)
        if (t->slots[i]) t->slots[i]->jar_on = false;
}

// After the turn: the jar forgets what every live link has heard, and stops
// stamping when no link is told.
static void jar_settle(links_t *t)
{
    if (!t->watching) return;
    bool any = false;
    uint64_t oldest = UINT64_MAX;
    for (uint32_t i = 0; i < LINKS_SLOTS; i++) {
        const LinkSlot *s = t->slots[i];
        if (!s || !jar_live(s)) continue;
        any = true;
        if (s->told_through < oldest) oldest = s->told_through;
    }
    if (!any) {
        jar_end(t);
        return;
    }
    if (oldest > t->told_oldest) {
        t->told_oldest = oldest;
        t->env.jar->told(t->env.opaque, oldest);
    }
}

// A link owes a tell: the jar has changed past its cursor, or its END is
// owed.
static bool jar_owed(const LinkSlot *s)
{
    const links_t *t = s->t;
    if (!s->jar_on || !t->watching || s->term_queued || s->state == LINKS_ASKING) return false;
    return s->jar_end_owed || s->told_through < t->env.jar->tells(t->env.opaque);
}

// The turn's tell: at most once in LINKS_TELL_MS for each link.
static void jar_pace(LinkSlot *s, uint64_t now_us)
{
    if (!jar_owed(s)) return;
    if (s->told_us != 0 && now_us - s->told_us < (uint64_t)LINKS_TELL_MS * 1000) return;
    jar_tell(s, TELL_HELD);
}

// A JAR heard, applied to the jar as from this link (its changes were
// checked whole as the reader took it). The parent link's END ends the
// first load's wait.
static void jar_hear(LinkSlot *s, const owl_jar_t *heard)
{
    links_t *t = s->t;
    const links_jar_t *jar = t->env.jar;
    s->jar_heard_records++;
    if (!s->child && (heard->bits & OWL_JAR_END)) t->hold_end_seen = true;
    if (!jar) return;
    int32_t changes = jar->changes(heard->changes.bytes, heard->changes.length);
    s->jar_heard_changes += changes > 0 ? (uint64_t)changes : 0;
    links_jar_applied_t counts = {0, 0, 0, 0};
    if (!jar->apply(t->env.opaque, heard->changes.bytes, heard->changes.length, (uint8_t)(s->index + 1), &counts)) {
        s->jar_refused++;
        return;
    }
    s->jar_same += counts.same;
    s->jar_dropped += counts.dropped;
}

// The record that ends this side's writing, in the slot's own node: it
// cannot fail, and a link that has queued one queues no second (the writer
// closes its end after the first). Type 0 is the END at leaving, which
// writes nothing. The jar's changes the link has not heard go ahead of it,
// whatever the queue holds: a window that sets a cookie and closes must
// not lose the cookie to a full queue.
static void send_terminal(LinkSlot *s, owl_type_t type, uint8_t why)
{
    if (s->term_queued) return;
    jar_tell(s, TELL_EXEMPT);
    s->term_queued = true;
    LinkNode *n = &s->term_node;
    *n = (LinkNode){.type = (uint8_t)type, .bytes = s->term_bytes, .last = true};
    if (type == OWL_SEVER) n->length = (uint32_t)owl_put_sever(n->bytes, SEND_INLINE, why);
    else if (type != 0) n->length = (uint32_t)owl_put_empty(n->bytes, SEND_INLINE, type);
    send_append(s, n);
}

// ── Opening ──────────────────────────────────────────────────────────────

static bool scheme_is_javascript(const char *address)
{
    static const char kScheme[] = "javascript:";
    for (size_t i = 0; i < sizeof(kScheme) - 1; i++) {
        char c = address[i];
        if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
        if (c != kScheme[i]) return false;
    }
    return true;
}

static bool span_scheme_is_javascript(owl_span_t s)
{
    char head[12] = {0};
    for (uint32_t i = 0; i < 11 && i < s.length; i++) head[i] = (char)s.bytes[i];
    return scheme_is_javascript(head);
}

static const char *or_blank(const char *address) { return address && address[0] ? address : "about:blank"; }
static const char *or_null(const char *origin) { return origin && origin[0] ? origin : "null"; }

static owl_navigate_t navigate_fields(const char *address, bool replace, const char *from, uint8_t from_policy,
                                      const char *initiator, bool activation, const links_sent_t *sent)
{
    owl_navigate_t navigate = {
        .bits = (uint8_t)((replace ? OWL_NAVIGATE_REPLACE : 0) | (activation ? OWL_NAVIGATE_ACTIVATION : 0)),
        .referrer_policy = from_policy,
        .address = text_span(or_blank(address)),
        .from = text_span(from ? from : ""),
        .initiator = text_span(or_null(initiator)),
    };
    if (sent) {
        navigate.bits |= (uint8_t)(OWL_NAVIGATE_POST | (sent->downgrade ? OWL_NAVIGATE_DOWNGRADE : 0));
        navigate.type = text_span(sent->type ? sent->type : "");
        // A length past 32 bits stays past owl's bound, which refuses it.
        navigate.body = (owl_span_t){sent->body, sent->body_length > OWL_BODY_MAX ? OWL_BODY_MAX + 1
                                                                                  : (uint32_t)sent->body_length};
    }
    return navigate;
}

// HELLO, STATE (when linked) and NAVIGATE: what an opener writes into an
// empty pipe before its child runs. 0 when a field breaks owl's rules.
// `jar`: the opener's first tell follows them.
// HELLO for `ask`, without the jar's bit: start() adds it when the link
// watches the jar.
static owl_hello_t hello_of(const links_open_ask_t *ask)
{
    uint8_t bits = (uint8_t)((ask->popup ? OWL_HELLO_POPUP : 0) | (ask->noopener ? OWL_HELLO_NOOPENER : 0) |
                             (ask->noreferrer ? OWL_HELLO_NOREFERRER : 0));
    return (owl_hello_t){.version = OWL_VERSION, .role = OWL_ROLE_OPENER, .bits = bits, .cookies = ask->cookies,
                         .width = ask->width, .height = ask->height,
                         .name = {(const uint8_t *)ask->name, (uint32_t)ask->name_length}};
}

// HELLO, STATE (a linked window's) and NAVIGATE into `out`: the length, 0
// when they do not fit. `hello_length` and `navigate_at` say where HELLO
// ends and NAVIGATE begins.
static size_t compose_start(uint8_t *out, const links_open_ask_t *ask, size_t *hello_length, size_t *navigate_at)
{
    owl_hello_t hello = hello_of(ask);
    size_t at = owl_put_hello(out, OWL_START_MAX, &hello);
    if (at == 0) return 0;
    *hello_length = at;
    if (!ask->noopener) {
        owl_state_t state = {text_span(or_blank(ask->document_address)), text_span(or_null(ask->document_origin))};
        size_t n = owl_put_state(out + at, OWL_START_MAX - at, &state);
        if (n == 0) return 0;
        at += n;
    }
    *navigate_at = at;
    owl_navigate_t navigate = navigate_fields(ask->address, false, ask->noreferrer ? "" : ask->from,
                                              ask->from_policy, ask->document_origin, ask->activation, ask->sent);
    navigate.opener_policy = ask->opener_policy;
    size_t n = owl_put_navigate(out + at, OWL_START_MAX - at, &navigate);
    return n == 0 ? 0 : at + n;
}

static bool write_all(int32_t handle, const uint8_t *bytes, size_t n)
{
    while (n > 0) {
        int64_t wrote = os64_write(handle, bytes, n);
        if (wrote <= 0) return false;
        bytes += wrote;
        n -= (size_t)wrote;
    }
    return true;
}

// Collect what has finished, at the limit: a window that has exited is no
// longer counted against it.
static void reap_now(links_t *t)
{
    int64_t pid;
    while ((pid = t->env.reap(t->env.opaque)) > 0)
        if (!links_reaped(t, pid)) t->env.reaped_other(t->env.opaque, pid);
}

// A window started with no link from its start bytes (HELLO and NAVIGATE,
// in its slot 0), no end of any pipe left here: false, counted, when the
// pipe or the spawn fails.
static bool spawn_unlinked(links_t *t, const uint8_t *start, size_t length)
{
    int32_t down[2];
    int64_t pid = -1;
    if (length != 0 && os64_pipe(down) >= 0) {
        bool written = write_all(down[1], start, length);
        os64_close(down[1]);
        if (written) pid = t->env.spawn(t->env.opaque, down[0], -1, -1);
        os64_close(down[0]);
    }
    if (pid <= 0) {
        t->counts.spawn_failed++;
        return false;
    }
    row_take(t, pid);
    t->counts.unlinked++;
    return true;
}

static links_open_answer_t open_unlinked(links_t *t, const links_open_ask_t *ask)
{
    uint8_t *start = os64_malloc(OWL_START_MAX);
    if (!start) {
        t->counts.refused_memory++;
        return LINKS_REFUSED;
    }
    size_t hello_length, navigate_at;
    size_t length = compose_start(start, ask, &hello_length, &navigate_at);
    bool started = spawn_unlinked(t, start, length);
    os64_free(start);
    return started ? LINKS_UNLINKED : LINKS_REFUSED;
}

// The window opened by the ask's name for a document of the asker's origin,
// whichever context of this window asked for it unless the ask is kept to
// its own. Two opaque origins both read "null" and are not one, so there
// the context is what they share.
static LinkSlot *find_named(const links_t *t, const links_open_ask_t *ask)
{
    if (ask->name_length == 0 || ask->name_length > OWL_NAME_MAX) return NULL;
    const char *origin = or_null(ask->document_origin);
    const bool own_only = ask->own_only || os64_streq(origin, "null");
    for (uint32_t i = 1; i < LINKS_SLOTS; i++) {
        LinkSlot *s = t->slots[i];
        if (!s || !live(s) || s->unlinked || s->name_length != ask->name_length) continue;
        if (own_only && s->context != ask->context) continue;
        if (os64_memcmp(s->name, ask->name, ask->name_length) != 0) continue;
        if (!os64_streq(s->asked_origin, origin)) continue;
        return s;
    }
    return NULL;
}

bool links_named(const links_t *t, const links_open_ask_t *ask)
{
    return t && find_named(t, ask) != NULL;
}

links_open_answer_t links_open(links_t *t, const links_open_ask_t *ask, links_token_t *token)
{
    *token = LINKS_NO_TOKEN;
    // Refused before a name is looked up: a found window would be sent a
    // NAVIGATE its side answers by breaking the link.
    if (scheme_is_javascript(ask->address)) {
        t->counts.refused_javascript++;
        return LINKS_REFUSED;
    }
    LinkSlot *found = find_named(t, ask);
    if (found) {
        if (ask->address[0] &&
            links_navigate(t, token_of(found), ask->address, false, ask->noreferrer ? "" : ask->from,
                           ask->from_policy, ask->document_origin, ask->activation, ask->sent) != LINKS_OK) {
            t->counts.refused_full++;
            return LINKS_REFUSED;
        }
        t->counts.found++;
        *token = token_of(found);
        return LINKS_FOUND;
    }
    if (ask->popups == LINKS_POPUPS_OFF) {
        t->counts.refused_popups++;
        return LINKS_REFUSED;
    }
    if (processes(t) >= LINKS_PROCESSES) reap_now(t);
    if (processes(t) >= LINKS_PROCESSES) {
        t->counts.refused_limit++;
        return LINKS_REFUSED;
    }
    if (ask->name_length > OWL_NAME_MAX) {
        t->counts.refused_name++;
        return LINKS_REFUSED;
    }
    // The person's own press is never asked about, even with a question
    // up: a page's question must not be a way to stop links working.
    bool asked = false;
    if (!ask->pressed) {
        // After a No, only a press brings this top document a window.
        if (ask->said_no && !ask->activation) {
            t->counts.refused_after_no++;
            return LINKS_REFUSED;
        }
        asked = ask->popups == LINKS_POPUPS_ASK || !ask->touched;
        if (asked && ask->question_up) {
            t->counts.refused_busy++;
            return LINKS_REFUSED;
        }
    }
    if (ask->noopener && !asked) return open_unlinked(t, ask);
    uint32_t index = 0;
    for (uint32_t i = 1; i < LINKS_SLOTS && index == 0; i++)
        if (!t->slots[i]) index = i;
    if (index == 0) {
        t->counts.refused_limit++;
        return LINKS_REFUSED;
    }
    LinkSlot *s = slot_new(t, index);
    if (!s) {
        t->counts.refused_memory++;
        return LINKS_REFUSED;
    }
    // The jar is watched from start(), not from here: a question can stay
    // up for minutes, and a watching link's cursor would hold back what the
    // jar forgets all that time.
    s->start_policy = ask->opener_policy;
    s->start_length = compose_start(s->start, ask, &s->hello_length, &s->navigate_at);
    if (s->start_length == 0) {
        slot_free(s);
        t->counts.spawn_failed++;
        return LINKS_REFUSED;
    }
    s->hello = hello_of(ask);
    s->hello.name = (owl_span_t){s->name, (uint32_t)ask->name_length};
    s->question = asked;
    s->unlinked = ask->noopener;
    s->child = true;
    s->state = LINKS_ASKING;
    s->context = ask->context;
    s->cluster = ask->context ? ask->cluster : NULL;
    os64_memcpy(s->name, ask->name, ask->name_length);
    s->name_length = (uint32_t)ask->name_length;
    copy_text(s->asked_origin, sizeof(s->asked_origin), or_null(ask->document_origin));
    copy_text(s->mirror_address, sizeof(s->mirror_address), "about:blank");
    copy_text(s->mirror_origin, sizeof(s->mirror_origin), s->asked_origin);
    s->state_sent = t->doc_serial;
    *token = token_of(s);
    if (asked) {
        t->counts.asked++;
        if (!s->unlinked) t->counts.opened++;
        return s->unlinked ? LINKS_ASKED_UNLINKED : LINKS_ASKED;
    }
    t->counts.opened++;
    t->env.ring(t->env.opaque);
    return LINKS_OPENED;
}

links_answer_kind_t links_answer(links_t *t, links_token_t token, links_say_t say)
{
    LinkSlot *s = t ? slot_of(t, token) : NULL;
    if (!s || s->state != LINKS_ASKING || !s->question) return LINKS_ANSWER_NONE;
    if (say != LINKS_SAY_YES) {
        if (say == LINKS_SAY_NO) {
            t->counts.answered_no++;
            s->question = false;
        }
        // A withdrawn question is counted where its slot is freed.
        s->state = LINKS_CLOSED;
        slot_free(s);
        return LINKS_ANSWER_CLOSED;
    }
    t->counts.answered_yes++;
    s->question = false;
    if (!s->unlinked) {
        t->env.ring(t->env.opaque);
        return LINKS_ANSWER_STARTING;
    }
    bool started = spawn_unlinked(t, s->start, s->start_length);
    s->state = LINKS_CLOSED;
    slot_free(s);
    return started ? LINKS_ANSWER_STARTED : LINKS_ANSWER_FAILED;
}

bool links_asking(const links_t *t, links_token_t token)
{
    const LinkSlot *s = t ? slot_of((links_t *)t, token) : NULL;
    return s && s->state == LINKS_ASKING && s->question;
}

// ── The threads ──────────────────────────────────────────────────────────

static int64_t reader_main(void *arg);
static int64_t writer_main(void *arg);

static bool threads_start(LinkSlot *s)
{
    char name[24];
    os64_snprintf(name, sizeof(name), "link-read-%u", (unsigned)s->index);
    s->reader = os64_thread_named(reader_main, s, name);
    if (s->reader < 0) {
        s->reader = -1;
        return false;
    }
    os64_snprintf(name, sizeof(name), "link-write-%u", (unsigned)s->index);
    s->writer = os64_thread_named(writer_main, s, name);
    if (s->writer < 0) {
        // The reader runs alone. The page ends the link as a failed write
        // at its next turn; the peer reads this end-of-file and closes its
        // own, which is the reader's end.
        s->writer = -1;
        os64_close(s->out);
        s->out = -1;
        os64_lock_acquire(&s->lock);
        s->writer_done = true;
        s->write_failed = true;
        os64_lock_release(&s->lock);
        page_ring(s);
    }
    return true;
}

// The page ends a link that will not start: nothing of it is running.
static void start_failed(LinkSlot *s, links_end_t end)
{
    s->state = LINKS_CLOSED;
    s->end = end;
    if (end == LINKS_END_NO_MEMORY) s->t->counts.refused_memory++;
    else s->t->counts.spawn_failed++;
    slot_free(s);
}

// ASKING to STARTING: the pipes, the start bytes, the spawn, the threads.
static void start(LinkSlot *s)
{
    links_t *t = s->t;
    // The first link watches the jar. HELLO says a tell follows whenever
    // the link is told the jar, stamped or not yet: a cookie set before the
    // start is written goes in that tell, ahead of the window's first
    // request. A jar with nothing costs one empty END and a turn of hold.
    // HELLO's length does not change with its bits, so it is put again in
    // place, ahead of the STATE and NAVIGATE composed at the open.
    s->jar_on = jar_begin(t);
    s->jar_end_owed = s->jar_on;
    if (s->jar_on) {
        s->hello.bits |= OWL_HELLO_JAR;
        if (owl_put_hello(s->start, s->hello_length, &s->hello) != s->hello_length) {
            start_failed(s, LINKS_END_SPAWN_FAILED);
            return;
        }
    }
    int32_t down[2], up[2];
    if (os64_pipe(down) < 0) {
        start_failed(s, LINKS_END_SPAWN_FAILED);
        return;
    }
    if (os64_pipe(up) < 0) {
        os64_close(down[0]);
        os64_close(down[1]);
        start_failed(s, LINKS_END_SPAWN_FAILED);
        return;
    }
    int64_t pid = -1;
    if (os64_bell_make(&s->rbell) >= 0 && os64_bell_make(&s->wbell) >= 0 &&
        write_all(down[1], s->start, s->start_length))
        pid = t->env.spawn(t->env.opaque, down[0], up[1], up[0]);
    os64_close(up[1]);
    if (pid <= 0) {
        os64_close(down[0]);
        os64_close(down[1]);
        os64_close(up[0]);
        start_failed(s, LINKS_END_SPAWN_FAILED);
        return;
    }
    s->row = row_take(t, pid);
    s->in = up[0];
    s->out = down[1];
    s->copy = down[0];
    s->state = LINKS_STARTING;
    // The jar's first tell goes ahead of what the page queued while the
    // link was asked for (a POST in the same script as the open): no
    // thread runs yet, so the queue is set aside and put back behind it.
    // A tell short of memory sends what it could not after them, its END
    // with it, which the window's first load still waits for.
    os64_lock_acquire(&s->lock);
    LinkNode *asked = s->sq_head, *asked_tail = s->sq_tail;
    uint64_t asked_bytes = s->sq_bytes;
    s->sq_head = s->sq_tail = NULL;
    s->sq_bytes = 0;
    os64_lock_release(&s->lock);
    jar_tell(s, TELL_HELD);
    os64_lock_acquire(&s->lock);
    if (asked) {
        if (s->sq_tail) s->sq_tail->next = asked;
        else s->sq_head = asked;
        s->sq_tail = asked_tail;
        s->sq_bytes += asked_bytes;
    }
    os64_lock_release(&s->lock);
    if (!threads_start(s)) {
        // No thread holds an end: close them and end the window.
        os64_close(s->in);
        os64_close(s->out);
        os64_close(s->copy);
        if (s->row >= 0) {
            t->env.kill(t->env.opaque, pid);
            t->rows[s->row].exit_owed = true;
        }
        start_failed(s, LINKS_END_NO_MEMORY);
    }
}

// The reader's own: what it needs past the shared fields.
typedef struct {
    LinkSlot *s;
    owl_reader_t owl;
    LinkNode *partial;
    bool hello_seen;
    // A CLOSE or a SEVER passed. Its sender reads its end to end-of-file
    // while it runs, so it frees this side's writer, and the copy is not
    // read: every byte taken there is one the sender's reader would lose.
    bool peer_finishing;
} Reading;

static void reader_report(LinkSlot *s, bool *flag, uint32_t rule)
{
    os64_lock_acquire(&s->lock);
    *flag = true;
    if (rule && !s->rule) s->rule = rule;
    os64_lock_release(&s->lock);
    page_ring(s);
}

static bool retired_now(LinkSlot *s)
{
    os64_lock_acquire(&s->lock);
    bool retired = s->retired;
    os64_lock_release(&s->lock);
    return retired;
}

// A whole record against the link's rules. The page applies what passes.
static uint32_t record_rule(Reading *r, const LinkNode *n)
{
    LinkSlot *s = r->s;
    if (n->type == OWL_HELLO) {
        if (r->hello_seen) return LINKS_RULE_HELLO_AGAIN;
        owl_hello_t hello;
        owl_rule_t rule = owl_parse_hello(n->bytes, n->length, &hello);
        if (rule != OWL_OK) return rule;
        if (hello.version != OWL_VERSION) return LINKS_RULE_VERSION;
        if (hello.role != OWL_ROLE_OPENED) return LINKS_RULE_ROLE;
        r->hello_seen = true;
        return LINKS_RULE_NONE;
    }
    if (!r->hello_seen) return LINKS_RULE_HELLO_NOT_FIRST;
    switch (n->type) {
    case OWL_STATE: {
        owl_state_t state;
        return owl_parse_state(n->bytes, n->length, &state);
    }
    case OWL_NAVIGATE: {
        owl_navigate_t navigate;
        owl_rule_t rule = owl_parse_navigate(n->bytes, n->length, &navigate);
        if (rule != OWL_OK) return rule;
        // A policy is the start's alone, which the start's reader takes.
        if (navigate.opener_policy != 0) return LINKS_RULE_POLICY;
        return span_scheme_is_javascript(navigate.address) ? LINKS_RULE_JAVASCRIPT : LINKS_RULE_NONE;
    }
    case OWL_JAR: {
        // Checked whole here, on the reader, so a JAR the page reaches
        // applies all its changes or the link broke before it.
        owl_jar_t jar;
        owl_rule_t rule = owl_parse_jar(n->bytes, n->length, &jar);
        if (rule != OWL_OK) return rule;
        const links_jar_t *env = s->t->env.jar;
        return env && env->changes(jar.changes.bytes, jar.changes.length) < 0 ? LINKS_RULE_JAR : LINKS_RULE_NONE;
    }
    case OWL_MESSAGE: {
        owl_message_t message;
        return owl_parse_message(n->bytes, n->length, &message);
    }
    case OWL_SEVER: {
        uint8_t why;
        return owl_parse_sever(n->bytes, n->length, &why);
    }
    // A lane's own rules (whose bit it carries, whether it is live) are
    // the page's: the reader reads no pack.
    case OWL_PORT: {
        owl_port_t port;
        return owl_parse_port(n->bytes, n->length, &port);
    }
    case OWL_PORT_CLOSE: {
        uint32_t lane;
        return owl_parse_port_close(n->bytes, n->length, &lane);
    }
    case OWL_CLOSE: return s->child ? LINKS_RULE_DIRECTION : LINKS_RULE_NONE;
    case OWL_CLOSING: return s->child ? LINKS_RULE_NONE : LINKS_RULE_DIRECTION;
    default: return LINKS_RULE_NONE;  // FOCUS
    }
}

// Hand a whole record to the page, then hold while the records the page
// has not taken are at either bound, counted over both lists.
static void reader_queue(LinkSlot *s, LinkNode *n)
{
    n->queued_us = (uint64_t)os64_micros();
    n->number = s->t->env.number();
    os64_lock_acquire(&s->lock);
    if (s->retired) {
        os64_lock_release(&s->lock);
        node_free(s->t, n);
        return;
    }
    bool was_empty = s->rq_head == NULL;
    if (s->rq_tail) s->rq_tail->next = n;
    else s->rq_head = n;
    s->rq_tail = n;
    s->rq_records++;
    s->rq_bytes += n->length;
    os64_lock_release(&s->lock);
    if (was_empty) page_ring(s);
    for (;;) {
        os64_lock_acquire(&s->lock);
        uint64_t records = s->rq_records + __atomic_load_n(&s->page_records_seen, __ATOMIC_ACQUIRE);
        uint64_t bytes = s->rq_bytes + __atomic_load_n(&s->page_bytes_seen, __ATOMIC_ACQUIRE);
        bool hold = !s->retired && (records >= LINKS_RECEIVE_RECORDS || bytes >= LINKS_RECEIVE_BYTES);
        os64_lock_release(&s->lock);
        if (!hold) return;
        os64_bell_wait(&s->rbell, OS64_WAIT_FOREVER);
    }
}

// Feed bytes to owl; a rule (owl's or the link's) when the stream broke.
static uint32_t reader_feed(Reading *r, const uint8_t *bytes, size_t n)
{
    while (n > 0) {
        size_t used;
        owl_event_t e;
        owl_event_kind_t kind = owl_take(&r->owl, bytes, n, &used, &e);
        bytes += used;
        n -= used;
        if (kind == OWL_BROKEN) return e.rule;
        if (kind == OWL_NEED) {
            LinkNode *node = os64_malloc(sizeof(*node) + e.length);
            if (!node) return LINKS_RULE_NO_MEMORY;
            *node = (LinkNode){.type = e.type, .length = e.length, .bytes = (uint8_t *)(node + 1)};
            r->partial = node;
            owl_give(&r->owl, node->bytes);
            continue;
        }
        if (kind == OWL_RECORD) {
            LinkNode *node = r->partial;
            r->partial = NULL;
            if (!node) {
                node = os64_malloc(sizeof(*node));
                if (!node) return LINKS_RULE_NO_MEMORY;
                *node = (LinkNode){.type = e.type};
            }
            uint32_t rule = record_rule(r, node);
            if (rule != LINKS_RULE_NONE) {
                node_free(r->s->t, node);
                return rule;
            }
            if (node->type == OWL_CLOSE || node->type == OWL_SEVER) r->peer_finishing = true;
            reader_queue(r->s, node);
        }
    }
    return LINKS_RULE_NONE;
}

// The writer is done, or becomes done within `ms`: it rings when it is.
static bool writer_done_within(LinkSlot *s, uint32_t ms)
{
    int64_t by = (int64_t)os64_micros() + (int64_t)ms * 1000;
    for (;;) {
        os64_lock_acquire(&s->lock);
        bool done = s->writer_done;
        os64_lock_release(&s->lock);
        if (done) return true;
        int64_t left_us = by - (int64_t)os64_micros();
        if (left_us <= 0) return false;
        os64_bell_wait(&s->rbell, (uint64_t)(left_us + 999) / 1000);
    }
}

// Once retired, the writer may be held in a write into a peer that is
// gone, which only a read of this side's own copy can free. The drain is
// for that writer alone. Every byte it takes is one the peer loses if the
// peer is still reading this pipe, so a writer that finishes by itself
// within LINKS_DRAIN_MS is left to, and nothing is read. One still not
// done then is held, so the pipe holds bytes: a poll takes them, and polls
// go on while they find bytes, waiting again when one finds none. Polls
// only: the kernel keeps one waiting reader a pipe, and a drain parked in
// the copy could take that place from a peer still parked reading it,
// leaving the peer asleep.
static void reader_drain(LinkSlot *s, uint8_t *buffer, size_t capacity)
{
    if (s->copy < 0) return;
    bool wait = true;
    for (;;) {
        if (wait && writer_done_within(s, LINKS_DRAIN_MS)) return;
        int64_t n = os64_read_for(s->copy, buffer, capacity, 0);
        if (n == 0 || (n < 0 && n != OS64_ERR_TIMEOUT)) return;  // end-of-file: the writer has closed
        wait = n == OS64_ERR_TIMEOUT;
    }
}

static int64_t reader_main(void *arg)
{
    LinkSlot *s = arg;
    Reading r = {.s = s, .hello_seen = !s->child};
    owl_reader_init(&r.owl);
    uint8_t buffer[4096];
    uint32_t rule = LINKS_RULE_NONE;
    bool ended = false;
    if (s->rest_length) rule = reader_feed(&r, s->rest, s->rest_length);
    // A child's whole HELLO is owed by one deadline, fixed here at STARTING.
    int64_t hello_by = (int64_t)os64_micros() + (int64_t)deadline_ms(s->t->env.hello_ms, LINKS_HELLO_MS) * 1000;
    bool timed_out = false;
    while (rule == LINKS_RULE_NONE && !ended) {
        int64_t n;
        if (!r.hello_seen && !timed_out) {
            int64_t left_us = hello_by - (int64_t)os64_micros();
            n = left_us <= 0 ? OS64_ERR_TIMEOUT
                             : os64_read_for(s->in, buffer, sizeof(buffer), (uint64_t)(left_us + 999) / 1000);
            if (n == OS64_ERR_TIMEOUT) {
                // The window is killed; its end-of-file follows, read below.
                timed_out = true;
                reader_report(s, &s->timed_out, LINKS_RULE_NONE);
                continue;
            }
        } else {
            n = os64_read(s->in, buffer, sizeof(buffer));
        }
        if (n > 0) {
            if (!timed_out) rule = reader_feed(&r, buffer, (size_t)n);
        } else if (n == 0) {
            if (!timed_out && owl_take_ended(&r.owl)) reader_report(s, &s->ended_mid, LINKS_RULE_NONE);
            reader_report(s, &s->eof, LINKS_RULE_NONE);
            ended = true;
        } else {
            reader_report(s, &s->read_failed, LINKS_RULE_NONE);
            ended = true;
        }
    }
    if (rule != LINKS_RULE_NONE) reader_report(s, &s->stopped, rule);
    if (r.partial) node_free(s->t, r.partial);
    while (!retired_now(s)) os64_bell_wait(&s->rbell, OS64_WAIT_FOREVER);
    if (!r.peer_finishing) reader_drain(s, buffer, sizeof(buffer));
    if (s->copy >= 0) os64_close(s->copy);
    os64_close(s->in);
    os64_lock_acquire(&s->lock);
    s->reader_done = true;
    os64_lock_release(&s->lock);
    page_ring(s);
    return 0;
}

static int64_t writer_main(void *arg)
{
    LinkSlot *s = arg;
    bool closed = false;
    for (;;) {
        os64_lock_acquire(&s->lock);
        if (s->retired) {
            os64_lock_release(&s->lock);
            break;
        }
        LinkNode *n = s->sq_head;
        if (n) {
            s->sq_head = n->next;
            if (!s->sq_head) s->sq_tail = NULL;
        }
        os64_lock_release(&s->lock);
        if (!n) {
            os64_bell_wait(&s->wbell, OS64_WAIT_FOREVER);
            continue;
        }
        bool ok = n->length == 0 || write_all(s->out, n->bytes, n->length);
        if (ok && n->pack) ok = write_all(s->out, n->pack, n->pack_length);
        uint8_t type = n->type;
        bool last = n->last;
        uint64_t size = (uint64_t)n->length + n->pack_length;
        if (n->pack) s->t->env.pack_free(n->pack);
        n->pack = NULL;
        if (n->own_bytes) os64_free(n->bytes);
        n->own_bytes = false;
        os64_lock_acquire(&s->lock);
        s->sq_bytes -= size;
        if (ok && type != 0) {
            s->out_records++;
            s->out_bytes += size;
        }
        bool state_free = n == &s->state_node;
        if (state_free) {
            s->state_busy = false;
        } else if (n != &s->term_node) {
            n->next = s->free_nodes;
            s->free_nodes = n;
        }
        if (!ok) s->write_failed = true;
        os64_lock_release(&s->lock);
        // A document that changed while the node was busy was not handed
        // off: the page's next turn sends the latest.
        if (state_free) page_ring(s);
        if (!ok) break;
        if (last) {
            os64_close(s->out);
            closed = true;
            break;
        }
    }
    if (!closed) os64_close(s->out);
    os64_lock_acquire(&s->lock);
    s->writer_done = true;
    os64_lock_release(&s->lock);
    ring(&s->rbell);  // a drain waiting for this writer ends its wait
    page_ring(s);
    return 0;
}

// ── The opened window ────────────────────────────────────────────────────

static owl_span_t keep(uint8_t *into, owl_span_t s)
{
    os64_memcpy(into, s.bytes, s.length);
    return (owl_span_t){into, s.length};
}

// The start's records into `start`; NULL when whole, else why it is none.
static const char *start_read(int32_t in, links_start_t *start)
{
    owl_reader_t owl;
    owl_reader_init(&owl);
    // Which record is wanted next: HELLO, STATE (when linked), NAVIGATE.
    enum { WANT_HELLO, WANT_STATE, WANT_NAVIGATE, DONE } want = WANT_HELLO;
    uint8_t buffer[4096];
    while (want != DONE) {
        int64_t n = os64_read_for(in, buffer, sizeof(buffer), 0);
        if (n <= 0) return n == 0 ? "the start ended early" : "no start records";
        size_t at = 0;
        while (at < (size_t)n && want != DONE) {
            size_t used;
            owl_event_t e;
            owl_event_kind_t kind = owl_take(&owl, buffer + at, (size_t)n - at, &used, &e);
            at += used;
            if (kind == OWL_BROKEN) return owl_rule_name(e.rule);
            if (kind == OWL_NEED) {
                if (e.length > sizeof(start->payload)) return "a start record too long";
                owl_give(&owl, start->payload);
                continue;
            }
            if (kind != OWL_RECORD) continue;
            if (want == WANT_HELLO) {
                if (e.type != OWL_HELLO || owl_parse_hello(e.payload, e.length, &start->hello) != OWL_OK)
                    return "no HELLO first";
                if (start->hello.version != OWL_VERSION) {
                    start->other_version = true;
                    return "a HELLO of another version of yonder";
                }
                if (start->hello.role != OWL_ROLE_OPENER) return "a HELLO this window does not speak";
                start->hello.name = keep(start->name, start->hello.name);
                want = start->hello.bits & OWL_HELLO_NOOPENER ? WANT_NAVIGATE : WANT_STATE;
            } else if (want == WANT_STATE) {
                if (e.type != OWL_STATE || owl_parse_state(e.payload, e.length, &start->state) != OWL_OK)
                    return "no STATE after HELLO";
                start->state.address = keep(start->state_address, start->state.address);
                start->state.origin = keep(start->state_origin, start->state.origin);
                start->has_state = true;
                want = WANT_NAVIGATE;
            } else {
                if (e.type != OWL_NAVIGATE || owl_parse_navigate(e.payload, e.length, &start->navigate) != OWL_OK)
                    return "no NAVIGATE to start";
                if (span_scheme_is_javascript(start->navigate.address)) return "a javascript: start";
                start->navigate.address = keep(start->address, start->navigate.address);
                start->navigate.from = keep(start->from, start->navigate.from);
                start->navigate.initiator = keep(start->initiator, start->navigate.initiator);
                want = DONE;
            }
        }
        // What came with the last start record is the parent link's.
        if (want == DONE) {
            start->rest_length = (size_t)n - at;
            os64_memcpy(start->rest, buffer + at, start->rest_length);
        }
    }
    return NULL;
}

void links_start_read(int32_t in, links_start_t *start)
{
    os64_memset(start, 0, sizeof(*start));
    start->why = start_read(in, start);
    start->ok = start->why == NULL;
    if (start->ok) start->other_version = false;
}

static void close_ends(int32_t in, int32_t out, int32_t copy)
{
    if (in >= 0) os64_close(in);
    if (out >= 0) os64_close(out);
    if (copy >= 0) os64_close(copy);
}

links_t *links_make_opened(const links_env_t *env, const links_start_t *start, int32_t in, int32_t out,
                           int32_t copy)
{
    // An unlinked window has no parent link to put these ends on. An opener
    // of another version is answered with this build's HELLO, which it
    // refuses by its version rule and can say so; the pipe is empty, so the
    // write never waits.
    if (!start->ok || (start->hello.bits & OWL_HELLO_NOOPENER)) {
        if (!start->ok && start->other_version && out >= 0) {
            owl_hello_t back = {.version = OWL_VERSION, .role = OWL_ROLE_OPENED, .width = -1, .height = -1};
            uint8_t hello[OWL_HEADER_BYTES + OWL_HELLO_MAX];
            size_t length = owl_put_hello(hello, sizeof(hello), &back);
            if (length) (void)write_all(out, hello, length);
        }
        close_ends(in, out, copy);
        return NULL;
    }
    links_t *t = table_new(env);
    LinkSlot *s = t ? slot_new(t, 0) : NULL;
    if (s && start->rest_length) {
        s->rest = os64_malloc(start->rest_length);
        if (s->rest) {
            os64_memcpy(s->rest, start->rest, start->rest_length);
            s->rest_length = start->rest_length;
        }
    }
    LinkNode *hello = s ? send_node(s) : NULL;
    if (!hello || (start->rest_length && !s->rest) || os64_bell_make(&s->rbell) < 0 || os64_bell_make(&s->wbell) < 0) {
        if (hello) os64_free(hello);
        if (s) slot_free(s);
        if (t) os64_free(t);
        close_ends(in, out, copy);
        return NULL;
    }
    s->state = LINKS_OPEN;
    s->in = in;
    s->out = out;
    s->copy = copy;
    os64_memcpy(s->mirror_address, start->state.address.bytes, start->state.address.length);
    s->mirror_address[start->state.address.length] = 0;
    os64_memcpy(s->mirror_origin, start->state.origin.bytes, start->state.origin.length);
    s->mirror_origin[start->state.origin.length] = 0;
    owl_hello_t back = {.version = OWL_VERSION, .role = OWL_ROLE_OPENED, .cookies = start->hello.cookies,
                        .width = -1, .height = -1};
    hello->type = OWL_HELLO;
    hello->length = (uint32_t)owl_put_hello(hello->bytes, SEND_INLINE, &back);
    send_append(s, hello);
    t->parent = token_of(s);
    s->jar_on = jar_begin(t);
    if (start->hello.bits & OWL_HELLO_JAR) {
        t->holding = true;
        t->hold_by_us = (uint64_t)os64_micros() + (uint64_t)LINKS_JAR_MS * 1000;
    }
    if (!threads_start(s)) {
        if (t->watching) jar_end(t);
        slot_free(s);
        os64_free(t);
        close_ends(in, out, copy);
        return NULL;
    }
    return t;
}

links_token_t links_parent(const links_t *t) { return t ? t->parent : LINKS_NO_TOKEN; }

// ── The verbs ────────────────────────────────────────────────────────────

void links_state(const links_t *t, links_token_t link, links_mirror_t *out)
{
    const LinkSlot *s = slot_of(t, link);
    if (!s || !live(s)) {
        *out = (links_mirror_t){.closed = true, .serial = s ? s->serial : 0, .address = "", .origin = "null"};
        return;
    }
    *out = (links_mirror_t){.closed = false, .serial = s->serial, .address = s->mirror_address,
                            .origin = s->mirror_origin};
}

links_answer_t links_post(links_t *t, links_token_t link, const char *origin, const char *target, uint8_t *pack,
                          size_t pack_length, const links_port_record_t *follow, size_t follow_count)
{
    LinkSlot *s = slot_of(t, link);
    if (!s || !live(s)) return LINKS_IS_CLOSED;
    owl_message_t m = {text_span(origin), text_span(target), {pack, (uint32_t)pack_length}};
    uint64_t behind = follow_bytes(follow, follow_count);
    if (pack_length > OWL_PACK_MAX || behind == UINT64_MAX) {
        s->full++;
        return LINKS_IS_FULL;
    }
    size_t head = owl_size_message_head(&m);
    if (head == 0) return LINKS_IS_CLOSED;
    // The cookies set before the post reach the peer before it does.
    if (!jar_tell(s, TELL_HELD)) return LINKS_IS_FULL;
    LinkNode *n = send_room(s, head + pack_length + behind) ? send_node(s) : NULL;
    if (!n) {
        s->full++;
        return LINKS_IS_FULL;
    }
    n->type = OWL_MESSAGE;
    n->length = (uint32_t)owl_put_message_head(n->bytes, SEND_INLINE, &m);
    n->pack = pack;
    n->pack_length = (uint32_t)pack_length;
    return send_batch(s, n, follow, follow_count);
}

links_answer_t links_lane(links_t *t, links_token_t link, uint32_t *lane)
{
    *lane = 0;
    LinkSlot *s = slot_of(t, link);
    // A window not started has no document a port could reach.
    if (!s || !live(s) || s->state == LINKS_ASKING) return LINKS_IS_CLOSED;
    if (s->lanes_given >= LANES_GIVEN_MAX) return LINKS_IS_FULL;
    s->lanes_given++;
    *lane = s->lanes_given << 1 | (s->child ? OWL_ROLE_OPENER : OWL_ROLE_OPENED);
    return LINKS_OK;
}

links_answer_t links_port_post(links_t *t, links_token_t link, uint32_t lane, uint8_t *pack, size_t pack_length,
                               const links_port_record_t *follow, size_t follow_count)
{
    LinkSlot *s = slot_of(t, link);
    if (!s || !live(s) || lane == 0) return LINKS_IS_CLOSED;
    uint64_t behind = follow_bytes(follow, follow_count);
    if (pack_length == 0 || pack_length > OWL_PACK_MAX || behind == UINT64_MAX) {
        s->full++;
        return LINKS_IS_FULL;
    }
    if (!jar_tell(s, TELL_HELD)) return LINKS_IS_FULL;
    LinkNode *n = send_room(s, OWL_PORT_HEAD_BYTES + pack_length + behind) ? send_node(s) : NULL;
    if (!n) {
        s->full++;
        return LINKS_IS_FULL;
    }
    n->type = OWL_PORT;
    n->length = (uint32_t)owl_put_port_head(n->bytes, SEND_INLINE, lane, (uint32_t)pack_length);
    n->pack = pack;
    n->pack_length = (uint32_t)pack_length;
    links_answer_t answer = send_batch(s, n, follow, follow_count);
    if (answer == LINKS_OK) s->port_out++;
    return answer;
}

links_answer_t links_port_close(links_t *t, links_token_t link, uint32_t lane)
{
    LinkSlot *s = slot_of(t, link);
    if (!s || !live(s) || lane == 0) return LINKS_IS_CLOSED;
    LinkNode *n = send_node(s);
    if (!n) return LINKS_IS_FULL;
    n->type = OWL_PORT_CLOSE;
    n->length = (uint32_t)owl_put_port_close(n->bytes, SEND_INLINE, lane);
    send_append(s, n);
    s->lanes_closed++;
    return LINKS_OK;
}

static void retire(LinkSlot *s);

// The reader's report of a broken rule, made by the page: the link ends at
// the turn as it would had the reader met the rule, and the reader, which
// reads on until the peer's end-of-file, hands over nothing more.
void links_break(links_t *t, links_token_t link, uint32_t rule)
{
    LinkSlot *s = slot_of(t, link);
    if (!s || s->ended || s->state == LINKS_ASKING || !delivering(s)) return;
    os64_lock_acquire(&s->lock);
    s->stopped = true;
    if (!s->rule) s->rule = rule;
    os64_lock_release(&s->lock);
    s->state = s->child ? LINKS_CLOSED : LINKS_ORPHANED;
    retire(s);
    page_ring(s);
}

// CLOSE is queued whatever the queue holds, and its deadline is the page's:
// a writer held behind a peer that reads nothing never writes it, and the
// turn past `close_by_us` kills that child all the same.
links_answer_t links_close(links_t *t, links_token_t link, uint64_t now_us)
{
    LinkSlot *s = slot_of(t, link);
    if (!s || !live(s) || !s->child) return LINKS_IS_CLOSED;
    if (s->state == LINKS_ASKING) {
        // Nothing was started: the slot goes now.
        s->state = LINKS_CLOSED;
        slot_free(s);
        return LINKS_OK;
    }
    send_terminal(s, OWL_CLOSE, 0);
    s->closing = true;
    s->close_by_us = now_us + (uint64_t)deadline_ms(t->env.close_ms, LINKS_CLOSE_MS) * 1000;
    return LINKS_OK;
}

links_answer_t links_focus(links_t *t, links_token_t link)
{
    LinkSlot *s = slot_of(t, link);
    if (!s || !live(s)) return LINKS_IS_CLOSED;
    LinkNode *n = send_room(s, OWL_HEADER_BYTES) ? send_node(s) : NULL;
    if (!n) {
        s->full++;
        return LINKS_IS_FULL;
    }
    n->type = OWL_FOCUS;
    n->length = (uint32_t)owl_put_empty(n->bytes, SEND_INLINE, OWL_FOCUS);
    send_append(s, n);
    return LINKS_OK;
}

links_answer_t links_navigate(links_t *t, links_token_t link, const char *address, bool replace, const char *from,
                              uint8_t from_policy, const char *initiator, bool activation, const links_sent_t *sent)
{
    LinkSlot *s = slot_of(t, link);
    if (!s || !live(s)) return LINKS_IS_CLOSED;
    // The peer answers a javascript: NAVIGATE by breaking the link.
    if (address && scheme_is_javascript(address)) return LINKS_IS_JAVASCRIPT;
    owl_navigate_t navigate = navigate_fields(address, replace, from, from_policy, initiator, activation, sent);
    if (s->state == LINKS_ASKING) {
        // Nothing is written yet: this NAVIGATE is the start's, and keeps
        // the start's policy.
        navigate.opener_policy = s->start_policy;
        size_t n = owl_put_navigate(s->start + s->navigate_at, OWL_START_MAX - s->navigate_at, &navigate);
        if (n == 0) return LINKS_IS_FULL;
        s->start_length = s->navigate_at + n;
        return LINKS_OK;
    }
    size_t size = owl_size_navigate(&navigate);
    if (!jar_tell(s, TELL_HELD)) return LINKS_IS_FULL;
    LinkNode *n = size && send_room(s, size) ? send_node(s) : NULL;
    uint8_t *bytes = n ? os64_malloc(size) : NULL;
    if (!bytes) {
        if (n) os64_free(n);
        s->full++;
        return LINKS_IS_FULL;
    }
    n->type = OWL_NAVIGATE;
    n->bytes = bytes;
    n->own_bytes = true;
    n->length = (uint32_t)owl_put_navigate(bytes, size, &navigate);
    send_append(s, n);
    return LINKS_OK;
}

void links_disown(links_t *t) { t->disowned = true; }
bool links_disowned(const links_t *t) { return t && t->disowned; }

void links_document(links_t *t, const char *address, const char *origin)
{
    copy_text(t->doc_address, sizeof(t->doc_address), or_blank(address));
    copy_text(t->doc_origin, sizeof(t->doc_origin), or_null(origin));
    t->doc_serial++;
}

// A severed, closed or orphaned link takes nothing more; a link closing at
// this side's CLOSE still hears what its window says before it goes.
static bool delivering(const LinkSlot *s)
{
    return s->state != LINKS_SEVERED && s->state != LINKS_CLOSED && s->state != LINKS_ORPHANED;
}

// The link delivers nothing from now on. A link whose last record is
// queued already (its CLOSE) writes no SEVER.
static void sever(LinkSlot *s, uint8_t why)
{
    if (s->state == LINKS_ASKING) {
        s->state = LINKS_CLOSED;
        slot_free(s);
        return;
    }
    s->state = LINKS_SEVERED;
    s->end = LINKS_END_SEVERED;
    send_terminal(s, OWL_SEVER, why);
}

void links_context_ended(links_t *t, const void *context)
{
    if (!t || !context) return;
    for (uint32_t i = 1; i < LINKS_SLOTS; i++) {
        LinkSlot *s = t->slots[i];
        if (s && delivering(s) && s->context == context) sever(s, OWL_SEVER_CONTEXT_ENDED);
    }
}

void links_cluster_retired(links_t *t, const void *cluster)
{
    if (!t || !cluster) return;
    for (uint32_t i = 1; i < LINKS_SLOTS; i++) {
        LinkSlot *s = t->slots[i];
        if (s && delivering(s) && s->cluster == cluster) sever(s, OWL_SEVER_CLUSTER_RETIRED);
    }
}

// Every link still delivering, the parent's too: the document that made
// them is not the one now in the window (WINDOW_OPEN.md § 3). A link
// closing at this side's CLOSE is severed and counted as well, or the
// window's last messages would reach the new document; it writes no
// SEVER, its CLOSE being its last record, and was told the jar with it.
uint32_t links_policy_sever(links_t *t)
{
    if (!t) return 0;
    uint32_t severed = 0;
    for (uint32_t i = 0; i < LINKS_SLOTS; i++) {
        LinkSlot *s = t->slots[i];
        if (!s || !delivering(s)) continue;
        sever(s, OWL_SEVER_POLICY);
        severed++;
    }
    t->counts.severed_by_policy += severed;
    return severed;
}

uint32_t links_tell_all(links_t *t)
{
    if (!t) return 0;
    uint32_t told = 0;
    for (uint32_t i = 0; i < LINKS_SLOTS; i++) {
        LinkSlot *s = t->slots[i];
        if (s && jar_live(s)) {
            jar_tell(s, TELL_HELD);
            told++;
        }
    }
    return told;
}

void links_hold_supersede(links_t *t)
{
    if (t && t->holding) t->hold_superseded = true;
}

links_hold_t links_hold(links_t *t, uint64_t now_us)
{
    if (!t || !t->holding) return LINKS_HOLD_NONE;
    const LinkSlot *s = slot_of(t, t->parent);
    links_hold_t end;
    if (t->hold_superseded) {
        end = LINKS_HOLD_SUPERSEDED;
        t->counts.hold_superseded++;
    } else if (t->hold_end_seen) {
        end = LINKS_HOLD_END;
        t->counts.hold_end++;
    } else if (!s || s->ended || !delivering(s)) {
        end = LINKS_HOLD_ENDED;
        t->counts.hold_ended++;
    } else if (now_us >= t->hold_by_us) {
        end = LINKS_HOLD_LATE;
        t->counts.hold_late++;
    } else {
        return LINKS_HOLD_WAITING;
    }
    t->holding = false;
    return end;
}

// ── The page's turn ──────────────────────────────────────────────────────

// Under the lock once: the reader's records onto the page list, and the
// threads' flags.
static void take(LinkSlot *s)
{
    os64_lock_acquire(&s->lock);
    if (s->rq_head) {
        if (s->page_tail) s->page_tail->next = s->rq_head;
        else s->page_head = s->rq_head;
        s->page_tail = s->rq_tail;
        s->page_records += s->rq_records;
        s->page_bytes += s->rq_bytes;
        s->in_records += s->rq_records;
        s->in_bytes += s->rq_bytes;
        s->rq_head = s->rq_tail = NULL;
        s->rq_records = 0;
        s->rq_bytes = 0;
        page_publish(s);
    }
    s->p_eof = s->eof;
    s->p_stopped = s->stopped;
    s->p_ended_mid = s->ended_mid;
    s->p_timed_out = s->timed_out;
    s->p_read_failed = s->read_failed;
    s->p_write_failed = s->write_failed;
    s->p_reader_done = s->reader_done;
    s->p_writer_done = s->writer_done;
    s->p_rule = s->rule;
    os64_lock_release(&s->lock);
}

static void retire(LinkSlot *s)
{
    os64_lock_acquire(&s->lock);
    s->retired = true;
    os64_lock_release(&s->lock);
    page_drop_all(s);
    ring(&s->rbell);
    ring(&s->wbell);
}

// The records ahead of the first MESSAGE, in order.
static void apply(LinkSlot *s)
{
    links_t *t = s->t;
    while (s->page_head) {
        LinkNode *n = s->page_head;
        if (!delivering(s)) {
            page_pop(s);
            continue;
        }
        if (n->type == OWL_MESSAGE) return;
        switch (n->type) {
        case OWL_HELLO:
            if (s->state == LINKS_STARTING) s->state = LINKS_OPEN;
            break;
        case OWL_STATE: {
            owl_state_t state;
            owl_parse_state(n->bytes, n->length, &state);
            os64_memcpy(s->mirror_address, state.address.bytes, state.address.length);
            s->mirror_address[state.address.length] = 0;
            os64_memcpy(s->mirror_origin, state.origin.bytes, state.origin.length);
            s->mirror_origin[state.origin.length] = 0;
            s->serial++;
            break;
        }
        case OWL_NAVIGATE: {
            owl_navigate_t navigate;
            owl_parse_navigate(n->bytes, n->length, &navigate);
            // A later navigation replaces the held first load, which never
            // began: links_hold answers SUPERSEDED, and the face drops it.
            if (!s->child && t->holding) t->hold_superseded = true;
            t->env.navigate(t->env.opaque, token_of(s), s->context, &navigate);
            break;
        }
        case OWL_JAR: {
            owl_jar_t jar;
            owl_parse_jar(n->bytes, n->length, &jar);
            jar_hear(s, &jar);
            break;
        }
        case OWL_FOCUS:
            if (!t->focused) t->env.focus(t->env.opaque);
            t->focused = true;
            break;
        case OWL_CLOSE:
            s->close_taken = true;
            t->env.leave(t->env.opaque);
            break;
        case OWL_CLOSING:
            s->state = LINKS_CLOSED;
            s->end = LINKS_END_CLOSING;
            break;
        case OWL_SEVER:
            s->state = s->child ? LINKS_SEVERED : LINKS_ORPHANED;
            s->end = LINKS_END_SEVERED;
            break;
        case OWL_PORT: {
            // What makes the page answer LATER may last (a runtime in a
            // task, or one that cannot begin one), so the head is asked
            // again at a deadline links_wake_us gives the page, not at a
            // bell: a ring would turn the page as fast as it can for as
            // long as the answer lasts.
            if (s->port_later_us != 0 && t->now_us < s->port_later_us) return;
            owl_port_t port;
            owl_parse_port(n->bytes, n->length, &port);
            links_port_taken_t how = t->env.port ? t->env.port(t->env.opaque, token_of(s), &port) : LINKS_PORT_NO_LANE;
            if (how == LINKS_PORT_LATER) {
                s->port_later++;
                s->port_later_us = t->now_us + (uint64_t)LINKS_LATER_MS * 1000;
                return;
            }
            s->port_in++;
            if (how == LINKS_PORT_NO_LANE) s->port_no_lane++;
            else if (how == LINKS_PORT_FULL) s->port_full++;
            if (how == LINKS_PORT_BROKEN || how == LINKS_PORT_LOST) {
                page_pop(s);
                links_break(t, token_of(s), how == LINKS_PORT_BROKEN ? LINKS_RULE_LANE : LINKS_RULE_NO_MEMORY);
                return;
            }
            break;
        }
        case OWL_PORT_CLOSE: {
            uint32_t lane;
            owl_parse_port_close(n->bytes, n->length, &lane);
            s->lanes_closed++;
            if (!t->env.port_closed || !t->env.port_closed(t->env.opaque, token_of(s), lane)) s->port_no_lane++;
            break;
        }
        }
        page_pop(s);
    }
}

// The link's stream has ended, as far as the page has taken.
static bool stream_over(const LinkSlot *s)
{
    return s->p_eof || s->p_stopped || s->p_timed_out || s->p_read_failed || s->p_write_failed;
}

// A link whose stream has ended, once nothing it sent is left ahead of it.
static void end_if_ended(LinkSlot *s)
{
    links_t *t = s->t;
    if (s->ended || !stream_over(s) || s->page_head) return;
    // An opened window that took CLOSE is leaving: the opener's end-of-file
    // follows the CLOSE, and the link runs on until the writer has written
    // what the window queued as it left, CLOSING last, so the opener hears
    // all of it.
    if (s->close_taken && !s->p_writer_done) return;
    s->ended = true;
    if (s->end == LINKS_END_NONE || s->end == LINKS_END_CLOSING || s->end == LINKS_END_SEVERED) {
        links_end_t end = s->p_rule ? LINKS_END_BROKEN
                          : s->p_timed_out ? LINKS_END_HELLO_TIMEOUT
                          : s->p_ended_mid ? LINKS_END_MID_RECORD
                          : s->p_read_failed ? LINKS_END_READ_FAILED
                          : s->p_write_failed && !s->p_eof ? LINKS_END_WRITE_FAILED
                          : LINKS_END_EOF;
        // What the peer said before it went stays the reason.
        if (s->end == LINKS_END_NONE || end != LINKS_END_EOF) s->end = end;
    }
    s->end_rule = s->p_rule;
    if (s->p_rule == LINKS_RULE_JAR) s->jar_refused++;
    if (s->p_rule == LINKS_RULE_VERSION) t->counts.other_version++;
    if (s->child) {
        if (s->state != LINKS_SEVERED) s->state = LINKS_CLOSED;
    } else {
        s->state = LINKS_ORPHANED;
    }
    if (s->row >= 0) {
        LinkRow *row = &t->rows[s->row];
        // A window that closed its end is on its way out (or orphaned and
        // living on, which a reap that finds nothing costs no more than).
        if (row->used && (s->p_eof || s->p_timed_out)) row->exit_owed = true;
        if (s->p_timed_out && row->used && !s->killed) {
            t->env.kill(t->env.opaque, row->pid);
            s->killed = true;
        }
    }
    retire(s);
}

// A child asked to CLOSE whose end-of-file has not reached the page and
// whose process this link still owns: the link's deadline is one to keep.
static bool close_owed(const LinkSlot *s)
{
    return s->close_by_us != 0 && !s->killed && !s->p_eof && s->row >= 0;
}

// A reaped row is no longer the link's (links_reaped clears `row`), so the
// pid killed here is always the child the CLOSE was for.
static void kill_if_late(LinkSlot *s, uint64_t now_us)
{
    links_t *t = s->t;
    if (!close_owed(s) || now_us < s->close_by_us) return;
    LinkRow *row = &t->rows[s->row];
    s->killed = true;
    t->env.kill(t->env.opaque, row->pid);
    row->exit_owed = true;
    if (s->end == LINKS_END_NONE) s->end = LINKS_END_KILLED;
}

// The page's document, to a live link at most once a pass, in the slot's
// own node: a STATE allocates nothing, and only the latest is sent.
static void state_hand_off(LinkSlot *s)
{
    links_t *t = s->t;
    if (s->state_sent == t->doc_serial || s->writer < 0 || !live(s) || s->state == LINKS_ASKING) return;
    os64_lock_acquire(&s->lock);
    bool busy = s->state_busy || s->retired;
    os64_lock_release(&s->lock);
    if (busy) return;
    owl_state_t state = {text_span(t->doc_address), text_span(t->doc_origin)};
    LinkNode *n = &s->state_node;
    *n = (LinkNode){.type = OWL_STATE, .bytes = s->state_bytes};
    n->length = (uint32_t)owl_put_state(n->bytes, STATE_BYTES, &state);
    s->state_sent = t->doc_serial;
    if (n->length == 0) return;
    os64_lock_acquire(&s->lock);
    s->state_busy = true;
    os64_lock_release(&s->lock);
    send_append(s, n);
}

// A join reads the thread's handle and leaves it open: each is closed here.
static void join_if_done(LinkSlot *s)
{
    if (!s->ended || !s->p_reader_done || !s->p_writer_done) return;
    if (s->reader >= 0) {
        os64_thread_join((int32_t)s->reader, NULL);
        os64_close((int32_t)s->reader);
    }
    if (s->writer >= 0) {
        os64_thread_join((int32_t)s->writer, NULL);
        os64_close((int32_t)s->writer);
    }
    slot_free(s);
}

void links_turn(links_t *t, uint64_t now_us)
{
    if (!t) return;
    t->focused = false;
    t->now_us = now_us;
    for (uint32_t i = 0; i < LINKS_SLOTS; i++) {
        LinkSlot *s = t->slots[i];
        if (!s) continue;
        if (s->state == LINKS_ASKING) {
            // A question waits for links_answer: nothing of it runs.
            if (s->question) continue;
            start(s);
            s = t->slots[i];
            if (!s) continue;
        }
        if (__atomic_exchange_n(&s->rang, 0u, __ATOMIC_ACQ_REL)) take(s);
        apply(s);
        end_if_ended(s);
        kill_if_late(s, now_us);
        // The jar's changes go ahead of the document's STATE, as they went
        // ahead of everything the page asked for since the last turn.
        jar_pace(s, now_us);
        state_hand_off(s);
        if (!s->ended_told && !delivering(s)) {
            s->ended_told = true;
            if (t->env.ended) t->env.ended(t->env.opaque, token_of(s));
        }
        join_if_done(s);
    }
    jar_settle(t);
}

uint64_t links_wake_us(const links_t *t)
{
    uint64_t wake = UINT64_MAX;
    if (!t) return wake;
    for (uint32_t i = 0; i < LINKS_SLOTS; i++) {
        const LinkSlot *s = t->slots[i];
        if (!s) continue;
        if (close_owed(s) && s->close_by_us < wake) wake = s->close_by_us;
        uint64_t tell_us = s->told_us + (uint64_t)LINKS_TELL_MS * 1000;
        if (jar_owed(s) && tell_us < wake) wake = tell_us;
        if (s->port_later_us != 0 && s->port_later_us < wake) wake = s->port_later_us;
    }
    if (t->holding && t->hold_by_us < wake) wake = t->hold_by_us;
    return wake;
}

bool links_message_peek(const links_t *t, uint32_t slot, links_message_t *out)
{
    if (!t || slot >= LINKS_SLOTS) return false;
    const LinkSlot *s = t->slots[slot];
    if (!s || !s->page_head || s->page_head->type != OWL_MESSAGE || !delivering(s)) return false;
    const LinkNode *n = s->page_head;
    out->link = token_of(s);
    out->context = s->context;
    out->queued_us = n->queued_us;
    out->number = n->number;
    owl_parse_message(n->bytes, n->length, &out->message);
    return true;
}

void links_message_taken(links_t *t, uint32_t slot, links_arrival_t arrival)
{
    LinkSlot *s = slot < LINKS_SLOTS ? t->slots[slot] : NULL;
    if (!s || !s->page_head || s->page_head->type != OWL_MESSAGE) return;
    if ((unsigned)arrival < LINKS_ARRIVALS) s->arrivals[arrival]++;
    page_pop(s);
    // The turn stopped at this MESSAGE: what waited behind it, or the
    // link's end waiting on an empty list, is the next turn's, and the
    // reader that queued it may never ring again.
    if (s->page_head || (!s->ended && stream_over(s))) t->env.ring(t->env.opaque);
}

// ── Children ─────────────────────────────────────────────────────────────

bool links_reaped(links_t *t, int64_t pid)
{
    if (!t || pid <= 0) return false;
    for (uint32_t i = 0; i < LINKS_PROCESSES; i++)
        if (t->rows[i].used && t->rows[i].pid == pid) {
            t->rows[i] = (LinkRow){0};
            // The row may be taken by the next window started: no link
            // keeps naming it.
            for (uint32_t j = 0; j < LINKS_SLOTS; j++)
                if (t->slots[j] && t->slots[j]->row == (int32_t)i) t->slots[j]->row = -1;
            return true;
        }
    return false;
}

bool links_exit_owed(const links_t *t)
{
    if (!t) return false;
    for (uint32_t i = 0; i < LINKS_PROCESSES; i++)
        if (t->rows[i].used && t->rows[i].exit_owed) return true;
    return false;
}

// ── Leaving ──────────────────────────────────────────────────────────────

void links_leave(links_t *t)
{
    if (!t) return;
    for (uint32_t i = 0; i < LINKS_SLOTS; i++) {
        LinkSlot *s = t->slots[i];
        if (!s) continue;
        if (s->state == LINKS_ASKING) {
            s->state = LINKS_CLOSED;
            slot_free(s);
            continue;
        }
        if (s->writer < 0) continue;
        // CLOSING on the parent link, END on the rest: the writer closes
        // its end after what is queued and this. A link whose CLOSE or SEVER
        // is queued already ends after that one.
        send_terminal(s, !s->child && s->state == LINKS_OPEN ? OWL_CLOSING : (owl_type_t)0, 0);
    }
}

bool links_flushed(links_t *t)
{
    if (!t) return true;
    for (uint32_t i = 0; i < LINKS_SLOTS; i++) {
        LinkSlot *s = t->slots[i];
        if (!s || s->writer < 0) continue;
        os64_lock_acquire(&s->lock);
        bool done = s->writer_done;
        os64_lock_release(&s->lock);
        if (!done) return false;
    }
    return true;
}

// ── The record ───────────────────────────────────────────────────────────

void links_info(const links_t *t, uint32_t slot, links_info_t *out)
{
    os64_memset(out, 0, sizeof(*out));
    const LinkSlot *s = t && slot < LINKS_SLOTS ? t->slots[slot] : NULL;
    if (!s) {
        out->state = LINKS_FREE;
        out->generation = t && slot < LINKS_SLOTS ? t->generations[slot] : 0;
        out->pid = -1;
        return;
    }
    info_of(s, out);
}

bool links_last(const links_t *t, uint32_t slot, links_info_t *out)
{
    if (!t || slot >= LINKS_SLOTS || !t->has_last[slot]) return false;
    *out = t->last[slot];
    return true;
}

static void info_of(const LinkSlot *s, links_info_t *out)
{
    const links_t *t = s->t;
    os64_memset(out, 0, sizeof(*out));
    LinkSlot *w = (LinkSlot *)s;
    os64_lock_acquire(&w->lock);
    out->out_records = s->out_records;
    out->out_bytes = s->out_bytes;
    os64_lock_release(&w->lock);
    out->state = s->state;
    out->generation = s->generation;
    out->token = token_of(s);
    out->closing = s->closing;
    out->question = s->question;
    out->unlinked = s->unlinked;
    out->context = s->context;
    out->origin = s->mirror_origin;
    out->in_records = s->in_records;
    out->in_bytes = s->in_bytes;
    out->full = s->full;
    for (uint32_t i = 0; i < LINKS_ARRIVALS; i++) out->arrivals[i] = s->arrivals[i];
    out->jar_told_changes = s->jar_told_changes;
    out->jar_told_records = s->jar_told_records;
    out->jar_heard_changes = s->jar_heard_changes;
    out->jar_heard_records = s->jar_heard_records;
    out->jar_same = s->jar_same;
    out->jar_dropped = s->jar_dropped;
    out->jar_refused = s->jar_refused;
    out->lanes_opened = s->lanes_given;
    out->lanes_closed = s->lanes_closed;
    out->port_out = s->port_out;
    out->port_in = s->port_in;
    out->port_no_lane = s->port_no_lane;
    out->port_full = s->port_full;
    out->port_later = s->port_later;
    out->end = s->end;
    out->rule = s->end_rule;
    out->pid = s->row >= 0 && t->rows[s->row].used ? t->rows[s->row].pid : -1;
}

void links_counts(const links_t *t, links_counts_t *out)
{
    *out = t->counts;
    out->live = 0;
    for (uint32_t i = 0; i < LINKS_PROCESSES; i++) out->live += t->rows[i].used;
}

void links_free(links_t *t)
{
    if (!t) return;
    if (t->watching) jar_end(t);
    for (uint32_t i = 0; i < LINKS_SLOTS; i++)
        if (t->slots[i]) slot_free(t->slots[i]);
    os64_free(t);
}
