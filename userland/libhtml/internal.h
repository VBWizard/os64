#ifndef HTML_INTERNAL_H
#define HTML_INTERNAL_H
#include "html/html.h"
#include "os64/mem.h"
#include <stddef.h>
#include "os64/str.h"

#define H_EOF 0xffffffffu
#define H_ARRAY(a) (sizeof(a) / sizeof((a)[0]))
typedef os64_html_node_t HNode;
typedef os64_html_attr_t HAttr;
typedef struct {
    char *s;
    size_t len, cap;
} HBuf;
typedef struct HBlock HBlock;
typedef struct HChange HChange;
typedef struct HDoc HDoc;
/* An open-addressed table of shadow roots' slot assignments (shadow.c),
 * `cap` zero or a power of two. */
typedef struct {
    struct HSlots **e;
    size_t cap, used;
} HSlotTable;
/* Node bodies carry uniform lifetime metadata, including embedded nodes and
 * isolated fragment staging. The first word retains the kind-specific data. */
typedef struct {
    size_t word;
    uint32_t holds;
    uint8_t flags, creation_realm;
    uint16_t parser_refs;
    HDoc *allocation_owner;
    HNode *document;
    size_t unit_holds; /* sum of native and parser references in a pending unit */
    uint64_t stamp;
    HNode *pending_next, *pending_prev, *live_prev, *live_next;
    /* The fragment parser's index for a node it made (fragment.c), and the
     * node's serial: a number no other node of its allocation arena had before
     * it (HDoc.serials), so a node and a later one at the same address
     * are told apart (shadow.c's reported assignments). */
    uint32_t ordinal, serial;
} HMeta;
/* HMeta.flags' bits. The field is full: the next flag widens it. */
#define H_NODE_PACKED 1u
#define H_NODE_EMBEDDED 2u
#define H_NODE_PENDING 4u
#define H_NODE_QUEUED 8u
#define H_NODE_RETIRED 16u /* unheld candidate with its retirement stamp fixed */
#define H_NODE_WAIT 64u    /* queued for an older snapshot to leave */
#define H_NODE_FRESH 32u   /* detachment completed at the storage epoch */
#define H_NODE_LINKED 128u /* has had a parent: no longer the node its maker made */
static inline HMeta *h_meta(const HNode *n) { return (HMeta *)(n + 1); }
/* A node slot on its arena's free list (HDoc.free_nodes) is POISONED in a
 * build with AddressSanitizer, all of it but the `next` that links the list.
 * A freed slot is zeroed, then reused by the next node made, so a pointer
 * kept to a freed node reads zeros or a stranger and nothing else says it
 * was ever freed; poisoned, the first read through it is a report. Slots are
 * sixteen-byte aligned and `next` is a pointer, so both poisoned spans
 * begin and end on ASan's eight-byte granules. A build without the
 * sanitizer compiles both to nothing. */
#if defined(__SANITIZE_ADDRESS__)
#define H_POISON_SLOTS 1
#elif defined(__has_feature)
#if __has_feature(address_sanitizer)
#define H_POISON_SLOTS 1
#endif
#endif
#ifdef H_POISON_SLOTS
void __asan_poison_memory_region(void const volatile *addr, size_t size);
void __asan_unpoison_memory_region(void const volatile *addr, size_t size);
static inline void h_slot_poison(HNode *n)
{
    size_t link = offsetof(HNode, next), after = link + sizeof(n->next);
    __asan_poison_memory_region(n, link);
    __asan_poison_memory_region((char *)n + after, sizeof(*n) + sizeof(HMeta) - after);
}
static inline void h_slot_unpoison(HNode *n) { __asan_unpoison_memory_region(n, sizeof(*n) + sizeof(HMeta)); }
#else
static inline void h_slot_poison(HNode *n) { (void)n; }
static inline void h_slot_unpoison(HNode *n) { (void)n; }
#endif
/* Snapshot slots record storage epochs; document revisions stay local. */
#define H_PINS 16
struct HDoc {
    os64_html_document_t pub;
    struct os64_html_group *group, *charge_group;
    HDoc *group_next;
    HNode *node_document;
    uint8_t creation_realm;
    HBlock *blocks;
    size_t budget;
    unsigned char *permanent;
    size_t permanent_left, permanent_chunk;
    /* Embedded nodes carry the same trailing metadata as allocated bodies. */
    HNode root;
    HMeta root_meta;
    HNode html;
    HMeta html_meta;
    /* Nonzero allocation identity stamped into document_id. Adoption keeps
     * this mark and the physical ledger; mutable node-document metadata
     * determines which document's mutation services apply. */
    uint32_t id;
    /* Set by a verb that moves a node. A parser still building the document
     * reads it: the tree is then no longer what its stack of open elements
     * says it is, so it stops relying on the stack for what a link needs to
     * be true (tree.c, attach). */
    bool disturbed;
    /* A parser is telling a change of its own (os64_html_change_t's
     * `parsed`): set around each telling. */
    bool parser_tells;
    /* Number of occupied snapshot slots in this arena. */
    uint8_t pinned;
    /* DOM.md, the mutation core. `version` moves whenever a verb changes
     * what a reader can see, and once in each call of a parser that parses
     * anything. Pins store the separate group epoch (the local revision for
     * an ungrouped arena); zero marks a free slot. `retired` holds this
     * arena's replaced blocks that a snapshot may still point at, each
     * judged against the pins of the document it was retired from and
     * every member's widened pins (d_retirement_held). */
    uint64_t version;
    /* The moves of `version` that a STATE change of USER_ACTION bits alone
     * made (os64_html_version_beyond_state). */
    uint64_t state_moves;
    uint64_t pins[H_PINS];
    os64_html_pin_t pin_handles[H_PINS];    /* what os64_html_pin answered for each held slot */
    HBlock *retired;
    size_t retired_bytes;
    /* An epoch past every pin this document held when a node a pin could
     * have read last left it for another member (d_left), zero while none
     * has. A pin of this
     * document below it may be borrowing what is now another member's, so
     * it holds that member's retirements too (d_retirement_held). */
    uint64_t left_at;
    size_t records;     /* live form_owner records: a move with none skips its walk */
    /* Owned HTML inputs with an unnamespaced form attribute, including
     * detached nodes and template contents. Zero rules out explicit owners;
     * reclaiming such a node must remove its contribution. */
    size_t form_inputs;
    /* Declarative templates whose document is this one that something
     * still referred to as they left an open stack, and so were left
     * charged rather than freed (h_stack_leave, the census's
     * `templates_kept`). */
    size_t templates_kept;
    size_t max_depth;   /* the parse's limit on open elements: see h_depth_limit */
    /* The input and work limits the arena's own parser was given, which a
     * parser of a document of its own in this arena takes per open: what
     * a script streams into one is the page's content by another door. */
    size_t max_bytes;
    uint64_t max_work;
    /* The document in `pub` was parsed as an iframe srcdoc document, which
     * a reopen of it is parsed as too. */
    bool srcdoc;
    /* Second parsers in this arena that are not yet finished, abandoned
     * or promoted: a document of its own's (os64_html_parser_for_document)
     * and an arrival's or a reopen's until its promote
     * (os64_html_parser_for_arrival, os64_html_parser_for_reopen). Each
     * holds parser references, so the arena may not be freed under it. */
    size_t writers;
    size_t held, pending_units; /* public holds and detached unit identities */
    HNode *live_nodes, *pending_nodes, *waiting_nodes, *free_nodes;
    os64_html_parser_t *parser; /* active parser references protect identity */
    /* The arrival or reopen parser from its construction until its promote
     * or its release, NULL otherwise: one at a time
     * (os64_html_parser_for_arrival, os64_html_parser_for_reopen). */
    os64_html_parser_t *arrival;
    /* os64_html_observe's listener, or NULL. */
    void (*changed)(void *opaque, const os64_html_change_t *change);
    void *changed_opaque;
    os64_html_reader_t *readers;
    HChange *log_head, *log_tail;
    /* The newest CHILDREN entry in the log, or NULL: an entry at or before
     * it keeps its place (log_merge). */
    HChange *log_barrier;
    /* The ATTR and TEXT entries after log_barrier, by target and attribute
     * name, so that log_merge finds the one a change takes the place of
     * without walking the log: open addressing, NULL a free slot, LOG_GONE
     * (dom.c) a deleted one; `log_index_used` counts the slots not free.
     * `log_index_broken`: it could not grow, and log_merge walks the log
     * until the log is next empty. */
    HChange **log_index;
    size_t log_index_cap, log_index_used;
    bool log_index_broken;
    size_t log_bytes, log_limit;
    uint64_t log_floor;
    bool log_limited;
    /* Plain entries the log let go of (no names, no node arrays: a STATE
     * or a TEXT change), kept for the next plain change so that a focus
     * move, a few STATE changes, allocates nothing in steady state
     * (dom.c log_spare_take). At most LOG_SPARES; past that an entry is
     * freed, and with none kept log_change allocates as for any entry.
     * Linked through `prev`; freed when the last reader goes. Their bytes
     * stay charged to the arena, not to log_bytes. */
    HChange *log_spares;
    uint32_t log_nspares;
    /* Each shadow root's slot assignment as last computed, and as last
     * reported to os64_html_slot_changes (shadow.c): open-addressed tables
     * keyed by the root. `slot_dirty` lists the roots a change may have
     * reassigned since they were last reported; `shadows` is set when the
     * document gets its first shadow root, attached or cloned, and stays
     * set, so a document with none pays nothing for this. */
    HSlotTable slots, reported;
    const HNode **slot_dirty;
    size_t slot_dirty_n, slot_dirty_cap;
    bool slot_dirty_all; /* a mark was lost: the next report compares every shadow root */
    bool shadows;
    uint32_t serials;   /* the last node serial given out (HMeta.serial) */
    /* The document's live ranges (range.c), or NULL: a mutation with none
     * tests this one pointer and runs no range step. */
    struct os64_html_range *ranges;
    /* Owned HTML iframe elements, connected or not, template contents
     * included (os64_html_iframe_count). A tag never changes, so the count
     * moves where a node is made, adopted, merged or reclaimed, and only
     * there. A placement reads it to decide whether to walk for the stamp
     * below. */
    size_t iframes;
    /* THE PLACEMENT STAMP (os64_html_iframe_placed): rises when a subtree
     * holding an HTML iframe is linked into or unlinked from a tree of this
     * document (h_link, h_detach). The subtree is walked only while a count
     * says an iframe exists, and nothing allocates. */
    uint64_t iframe_placed;
    /* THE NAVIGATE STAMP (os64_html_iframe_navigate_stamp): rises with each mark
     * an attribute verb sets on an iframe of this document (dom.c,
     * iframe_navigate_mark). */
    uint64_t iframe_navigate;
};
/* A group coordinates retention, not document mutation notifications. The
 * first member owns the detached-unit queues; physical ledgers stay separate. */
struct os64_html_group {
    HDoc *first, *last;
    size_t bytes, peak, limit;
    uint64_t epoch;
};
static inline HDoc *d_lifetime(HDoc *d) { return d->group ? d->group->first : d; }
static inline uint64_t d_epoch(const HDoc *d) { return d->group ? d->group->epoch : d->version; }
static inline bool d_group_contains(const HDoc *d, const HDoc *other)
{
    return d == other || (d->group && d->group == other->group);
}
static inline HDoc *d_node_document_owner(const HNode *n)
{
    HDoc *arena = h_meta(n)->allocation_owner;
    /* Fragment staging keeps a private ledger until transfer, even though
     * its published nodes already name the destination document. */
    if (arena->node_document) return arena;
    return h_meta(n->kind == OS64_HTML_DOCUMENT ? n : h_meta(n)->document)->allocation_owner;
}
void d_ranges_adopted(HDoc *from, HDoc *to);
void d_document_walk(HNode *root, HNode *document);
void d_version_advance(HDoc *d);
/* Whether a pin may still be borrowing what was retired at epoch `stamp`
 * from `from`, the document whose tree held it (core.c, Pins and
 * retirement). */
bool d_retirement_held(const HDoc *from, uint64_t stamp);
/* A node has left `from`'s tree for another member's: every pin `from`
 * holds now may be borrowing it (core.c, Pins and retirement). */
void d_left(HDoc *from);
_Static_assert(offsetof(HDoc, root_meta) == offsetof(HDoc, root) + sizeof(HNode) &&
               offsetof(HDoc, html_meta) == offsetof(HDoc, html) + sizeof(HNode),
               "an embedded node's private word must sit where h_word looks for it");

/* The private word after a node: a DOCUMENT's associated inert template
 * document; a TEXT, COMMENT or PI buffer capacity (zero
 * when its bytes are a literal or lie in a permanent chunk, so are never
 * freed alone); an ELEMENT's flags; the owner of a FRAGMENT that is a
 * template's contents or a shadow root (dom.c's `host`). */
static inline size_t *h_word(const HNode *n)
{
    return &h_meta(n)->word;
}
#define H_ATTRS_INLINE ((size_t)2) /* ELEMENT: attributes lie in its reclaimable node block */
#define H_ATTRS_PRIVATE ((size_t)1)   /* ELEMENT: its attribute records are its own blocks */
#define H_IFRAME_NAVIGATE ((size_t)4)  /* ELEMENT, an HTML iframe: it must navigate again (os64_html_iframe_navigate_marked) */
#define H_IFRAME_ADDRESSED ((size_t)8) /* ELEMENT, an HTML iframe: connected with an address (os64_html_iframe_addressed) */
#define H_IFRAME_BIRTH ((size_t)16)    /* ELEMENT, an HTML iframe: connected with none, its turn not taken (os64_html_iframe_birth_owed) */
#define H_IFRAME_BORN ((size_t)32)     /* ELEMENT, an HTML iframe: the about:blank it is born with is its document at this connection (os64_html_iframe_born) */
#define H_IFRAME_LOADED ((size_t)64)   /* ELEMENT, an HTML iframe: its turn found the birth load its own (os64_html_iframe_birth_loaded) */
#define H_IFRAME_PARSED ((size_t)128)  /* ELEMENT, an HTML iframe: connected by the document's parser (os64_html_iframe_parsed) */

/* XML admits one data-node level below its element-depth limit. For HTML,
 * the document is at 0 and a template's contents count as its children.
 * `max_depth` bounds the HTML parser's stack of OPEN
 * elements, and a tree can be deeper than its stack ever was: `</form>`
 * takes the form off the stack while what it contains stays open, so
 * `<form><div></form>` over and over nests two levels for each entry the
 * stack keeps. A removed form is never the parent of another, which makes
 * twice the stack the most a parse can build; the verbs hold the tree to
 * the same number, so no walker meets a tree a parse could not have made. */
static inline size_t h_depth_limit(const HDoc *d)
{
    if (d->pub.is_xml)
        return d->max_depth == SIZE_MAX ? SIZE_MAX : d->max_depth + 1;
    return d->max_depth > (SIZE_MAX - 2) / 2 ? SIZE_MAX : 2 * d->max_depth + 2;
}
typedef enum { H_CHAR, H_START, H_END, H_COMMENT, H_DOCTYPE, H_END_INPUT } HType;
typedef struct {
    HType type;
    HBuf name, data, public_id, system_id;
    HAttr *attrs, *last_attr;
    uint32_t ch;
    bool self_closing, acknowledged, force_quirks, has_public, has_system;
} HToken;
typedef enum {
    T_DATA,
    T_RCDATA,
    T_RAWTEXT,
    T_SCRIPT,
    T_PLAIN,
    T_TAG_OPEN,
    T_END_OPEN,
    T_TAG_NAME,
    T_RC_LT,
    T_RC_END_OPEN,
    T_RC_END_NAME,
    T_RAW_LT,
    T_RAW_END_OPEN,
    T_RAW_END_NAME,
    T_SCRIPT_LT,
    T_SCRIPT_END_OPEN,
    T_SCRIPT_END_NAME,
    T_ESCAPE_START,
    T_ESCAPE_START_DASH,
    T_ESCAPED,
    T_ESCAPED_DASH,
    T_ESCAPED_DASH_DASH,
    T_ESCAPED_LT,
    T_ESCAPED_END_OPEN,
    T_ESCAPED_END_NAME,
    T_DOUBLE_START,
    T_DOUBLE,
    T_DOUBLE_DASH,
    T_DOUBLE_DASH_DASH,
    T_DOUBLE_LT,
    T_DOUBLE_END,
    T_BEFORE_ATTR,
    T_ATTR_NAME,
    T_AFTER_ATTR,
    T_BEFORE_VALUE,
    T_VALUE_DQ,
    T_VALUE_SQ,
    T_VALUE_UQ,
    T_AFTER_VALUE,
    T_SELF_CLOSE,
    T_BOGUS_COMMENT,
    T_DECLARATION,
    T_COMMENT_START,
    T_COMMENT_START_DASH,
    T_COMMENT,
    T_COMMENT_LT,
    T_COMMENT_LT_BANG,
    T_COMMENT_LT_BANG_DASH,
    T_COMMENT_LT_BANG_DASH_DASH,
    T_COMMENT_END_DASH,
    T_COMMENT_END,
    T_COMMENT_END_BANG,
    T_DOCTYPE,
    T_BEFORE_DOCTYPE_NAME,
    T_DOCTYPE_NAME,
    T_AFTER_DOCTYPE_NAME,
    T_DOCTYPE_KEYWORD,
    T_AFTER_PUBLIC,
    T_BEFORE_PUBLIC,
    T_PUBLIC_DQ,
    T_PUBLIC_SQ,
    T_AFTER_PUBLIC_ID,
    T_BETWEEN_IDS,
    T_AFTER_SYSTEM,
    T_BEFORE_SYSTEM,
    T_SYSTEM_DQ,
    T_SYSTEM_SQ,
    T_AFTER_SYSTEM_ID,
    T_BOGUS_DOCTYPE,
    T_CDATA,
    T_CDATA_BRACKET,
    T_CDATA_END,
    T_REFERENCE,
    T_NAMED_REFERENCE,
    T_AMBIGUOUS,
    T_NUMERIC,
    T_HEX_START,
    T_DEC_START,
    T_HEX,
    T_DEC
} HState;
typedef enum {
    M_INITIAL,
    M_BEFORE_HTML,
    M_BEFORE_HEAD,
    M_HEAD,
    M_HEAD_NOSCRIPT,
    M_AFTER_HEAD,
    M_BODY,
    M_TEXT,
    M_TABLE,
    M_TABLE_TEXT,
    M_CAPTION,
    M_COLGROUP,
    M_TABLE_BODY,
    M_ROW,
    M_CELL,
    M_SELECT,
    M_SELECT_TABLE,
    M_TEMPLATE,
    M_AFTER_BODY,
    M_FRAMESET,
    M_AFTER_FRAMESET,
    M_AFTER_AFTER_BODY,
    M_AFTER_AFTER_FRAMESET
} HMode;
typedef struct {
    HNode **v;
    size_t n, cap;
} HNodes;
struct os64_html_parser {
    HDoc *d;
    /* How the parse stands: its refusal, work, errors, input, mode and
     * landmarks. The arena's own parser keeps them on the document
     * (`&d->pub`); a second parser keeps a block of its own, so that
     * nothing it meets is said of the page, until an arrival's or a
     * reopen's promote makes its status the arena's
     * (os64_html_document_promote).
     * The arena's facts (its bytes and node count) stay on `d->pub` for
     * every parser. */
    os64_html_document_t *status;
    /* The document the parse builds and its `html` element: the arena's
     * embedded pair, or a second parser's document and an element made for
     * it. */
    HNode *root, *html;
    /* `second`: the parse has an `html` element of its own rather than the
     * arena's embedded one (os64_html_parser_for_document's,
     * os64_html_parser_for_arrival's and os64_html_parser_for_reopen's),
     * for a document other than the arena's current one, or for that one
     * again (`reopen`). Its nodes are born that document's, it holds a
     * status block of its own until a promote, and it owns no arena, so
     * destroying it is abandoning it. */
    bool second;
    /* `made`: os64_html_parser_for_document's, and always `second`. Its
     * input is script-written text appended at the end, it never stops, and
     * `created_binding` is ORed onto each HTML `script` element it makes
     * outside a template's contents (the host's bits). */
    bool made;
    /* `reopen`: os64_html_parser_for_reopen's, and always `second`. It
     * builds the arena's CURRENT document again, in place (its root is
     * `d->pub.document`, never a node of its own), with the page parser's
     * behaviour: it stops at scripts and takes `write`, `resume` and `end`.
     * Its input is script-written text, as a made parser's is (`append`, no
     * fed byte, no sniff), and os64_html_document_promote makes it the
     * arena's parser as it does an arrival. Until then the arena is
     * reopening (dom.c): the verbs let the document's element go. */
    bool reopen;
    uint8_t created_binding;
    os64_html_options_t opt;
    size_t offset;
    HState state, return_state;
    HMode mode, original_mode;
    HToken token;
    HBuf attr_name, attr_value, temporary, last_start, table_text;
    bool attr_active, duplicate_attr, foster, frameset_ok, ignore_lf;
    HNodes stack, formatting;
    HMode *templates;
    size_t templates_n, templates_cap;
    HNode *form, *head;
    const HNode *fragment_context; /* borrowed read-only for this isolated parse */
    /* A parse that allows declarative shadow roots: its caller's policy,
     * borrowed for the parse (a fragment parse's argument, or a document
     * parse's os64_html_options_t.declarative). NULL for every other parse.
     * A declarative template is on the open stack and in no tree, and its
     * `template_contents` is the root it made (its host's, not the
     * template's: the root's word names the host). h_stack_leave clears it
     * as the template leaves the stack, and in a document parse frees the
     * template at the end of the token (`left_templates`) unless something
     * still refers to it as it leaves, when it is kept charged and counted
     * (HDoc.templates_kept). */
    const os64_html_declarative_t *declarative;
    /* Declarative templates that have left the open stack in the token
     * being processed and that nothing else refers to, linked through
     * `next` (a template in no tree has no sibling to name there). h_tree
     * frees them once the token's handler has returned, and the parser's
     * release frees what its own trim left: a handler may still read the
     * node it has just popped, as the pop-until-a-template loops do. */
    HNode *left_templates;
    bool started, eof_sent, previous_cr, form_borrowed;
    unsigned char prescan[1024];
    size_t prescan_len;
    unsigned encoding;
    uint32_t decoder_cp, decoder_min, high_surrogate;
    unsigned decoder_need, decoder_seen, decoder_first_min, decoder_first_max;
    size_t decoder_offset, surrogate_offset;
    int utf16_byte;
    HBuf charset_label;
    uint32_t number;
    size_t reference_match, reference_index;
    bool reference_hex;
    void (*token_sink)(struct os64_html_parser *, const HToken *, void *);
    void *sink_context;
    /* Scripting (DOM.md, the parser with scripting on). `script` is the
     * element the parse is stopped at. Input that arrives while it is stopped
     * waits in `hold`, read from `hold_at`. The hold is input and not tree:
     * it is the heap's and not the arena's, so that a document costs the
     * same arena however its bytes were cut, and `max_bytes` is what bounds
     * it. `parsed` is how many bytes of the input have gone to the decoder
     * or been skipped as a byte order mark: the offset of the next one, and
     * below `prescan_len` the place the sniff window has been replayed to. */
    HNode *script;
    unsigned char *hold;
    size_t hold_len, hold_cap, hold_at, parsed;
    /* document.write (DOM_D9.md). `written` is text a script wrote, UTF-8,
     * read from `written_at` ahead of every other input. `running` is the
     * script whose task is writing, from its first write until the host
     * says it is done (`resume`) or the parser ends: its text goes in at
     * `insertion`, and the input is read only as far as that point, because
     * it may write again. The written text is input, the heap's and not the
     * arena's, as the hold is. */
    HNode *running;
    /* Whether `script` is still the parser's own: stopped at, and the host
     * has not said it is taking it (html.h, os64_html_script_taken). */
    bool script_held;
    char *written;
    size_t written_len, written_cap, written_at, insertion;
    /* `ended`: the host said the input is over. `cut`: it ran past
     * `max_bytes`, and the input ends at the cut: nothing behind a written
     * cut waits, and nothing later is taken (end_at_cut). Either is acted
     * on when everything waiting has been parsed. `straight`:
     * os64_html_parser_finish is running, which does not
     * stop. `moved`: this call has moved the document's version. */
    bool ended, cut, straight, moved;
};

void *h_permanent(os64_html_parser_t *p, size_t size);
void *h_alloc(os64_html_parser_t *p, size_t size);
void h_free(HDoc *d, void *ptr);
/* The same two allocators for a caller with no parser: the failure is the
 * caller's answer (`*why`) and the document's `refusal`, which records how
 * the parse ended, is left alone. */
void *d_permanent(HDoc *d, size_t size, int64_t *why);
void *d_alloc(HDoc *d, size_t size, int64_t *why);
/* Drops a shadow root's cached and reported slot assignment as the root
 * is freed. */
void h_slots_forget(HDoc *d, const HNode *root);
/* Marks the shadow roots a change may have reassigned (shadow.c). */
void h_slots_note(HDoc *d, const os64_html_change_t *c);
void h_slots_mark(HDoc *d, const HNode *root);
void d_shadow_link(HDoc *d, HNode *host, HNode *root, uint8_t options);
/* A root has just been attached to `host` in a document a reader may be
 * reading: the change log gets one CHILDREN entry on the host, nothing
 * added or removed, at the version as it stands. The listener is told
 * nothing: DOM queues no mutation record for attaching a root. */
void d_shadow_attached(HDoc *d, HNode *host);
void d_shadows_arrived(HDoc *d, HNode *root);
/* Frees a node that is in no tree, no unit and no list, alone. */
void d_node_free(HDoc *d, HNode *n);
void *d_node_alloc(HDoc *d, size_t size, int64_t *why);
void d_transfer_blocks(HDoc *to, HDoc *from);
HDoc *d_xml_document_new(size_t budget, size_t depth, int64_t *why);
void d_node_register(HDoc *d, HNode *node, uint32_t flags);
HNode *d_node_new(HDoc *d, os64_html_node_kind_t kind, int64_t *why);
/* Queue after the mutation's version change, then collect after all of the
 * verb's links and form-owner repairs are complete. Neither allocates. */
void d_detached(HDoc *d, HNode *node);
void d_collect(HDoc *d);
#ifdef HTML_RECLAIM_TEST
extern size_t h_reclaim_visits; /* host-only cost probe, absent from target builds */
/* The highest pin or block stamp of an arena (host-only, for the cases that
 * hold a group's stamps to its epoch). */
uint64_t h_stamp_max(const HDoc *d);
/* Each block on an arena's `retired` list, with the document it was retired
 * from and its stamp (host-only, for the pin model's precision check). */
void h_retired_each(const HDoc *d, void (*visit)(const HDoc *from, uint64_t stamp, void *context), void *context);
#endif
void d_unpin_collect(HDoc *d);
void d_ref(HDoc *d, const HNode *node, bool parser, bool add);
void d_linking(HDoc *d, HNode *parent, HNode *node);
void d_unlinking(HDoc *d, HNode *node);
/* Live ranges' steps (range.c, RANGE.md § 4), each run only when the
 * document has a range: removing (before `node` is unlinked), inserting
 * (before a node is linked into `parent` before `before`), replace data,
 * split a Text node, and normalize's merge of `current` into `into`. */
void d_ranges_unlinking(HDoc *d, HNode *node);
void d_ranges_linking(HDoc *d, HNode *parent, HNode *before);
void d_ranges_replaced(HDoc *d, HNode *node, uint32_t offset, uint32_t count, uint32_t length);
void d_ranges_split(HDoc *d, HNode *node, HNode *tail, uint32_t offset);
void d_ranges_merged(HDoc *d, HNode *into, HNode *current, uint32_t length);
/* UTF-16 units over UTF-8 bytes (range.c): a string's length in units, and
 * the byte where unit `unit` starts, snapped down to its code point's start
 * so a surrogate pair is never split. */
uint32_t h_utf16_length(const char *s, size_t n);
size_t h_utf16_byte(const char *s, size_t n, uint32_t unit);
void d_fatal(const char *sentence);
size_t d_owned_bytes(const HDoc *owner, const HNode *node);
size_t d_pending_bytes(const HDoc *d);
bool d_form_input(const HNode *node);
/* Whether the node is an HTML iframe element (HDoc.iframes). */
static inline bool d_iframe(const HNode *node)
{
    return node->kind == OS64_HTML_ELEMENT && node->ns == OS64_HTML_NS_HTML && node->tag == OS64_HTML_TAG_IFRAME;
}
HNode *h_parse_fragment(os64_html_document_t *doc, const HNode *context,
                       const char *utf8, size_t len, bool scripting, bool keep_root,
                       uint64_t max_work, uint64_t *work, int64_t *status);
/* os64_html_parse_fragment_declarative with its work budget chosen. */
HNode *h_parse_fragment_declarative(os64_html_document_t *doc, const HNode *context, const char *utf8,
                                   size_t len, bool scripting, const os64_html_declarative_t *declarative,
                                   uint64_t max_work, uint64_t *work, int64_t *status);
void h_fragment_start(os64_html_parser_t *p);
/* Give up a ledger block something may have borrowed: freed at once when no
 * pinned snapshot is older than the change that replaced it, else kept
 * until the last such pin lets go. Call it after d_version_advance. */
void d_retire(HDoc *d, void *ptr);
/* One more character on a TEXT node, which a snapshot taken between two
 * calls of the parser may be reading (core.c). Its bytes grow in arena `d`,
 * the member whose node it is. */
bool h_text_put(os64_html_parser_t *p, HDoc *d, HNode *n, uint32_t cp);
/* Parse what is waiting, as far as the next stop (core.c). */
void h_pump(os64_html_parser_t *p);
/* UTF-8 as the Encoding Standard decodes it, and no NUL: the rule for text a
 * verb puts in the tree and for text a script writes into the parser
 * (dom.c). */
bool d_text_ok(const char *s, size_t n);
/* Said before a call of the parser parses its first byte, or the end of the
 * input: the document's version moves, once for the call (core.c). */
void h_moving(os64_html_parser_t *p);

/* What the parser asks of the verbs' own rules (dom.c). One that takes
 * `steps` adds what it walked, for the parser to charge as work.
 *
 * `d_place` links `node` under `parent` before `before` when the verbs'
 * validity rules allow it, and answers which rule did not. `d_unlink` takes
 * a node out of its parent, parting controls from forms as a verb's remove
 * does. Both keep the landmarks true. `d_place` leaves form owners alone:
 * the caller that has moved a node which had a parent says so afterwards
 * with `d_parted`, naming the root of the tree the node began in
 * (`d_root`, asked before the move). */
int64_t d_place(HDoc *d, HNode *parent, HNode *node, HNode *before, uint64_t *steps);
/* The verbs' insertion test (os64_html_validate_insert), its walks counted
 * in *steps. */
int64_t d_may_insert(HDoc *d, HNode *parent, HNode *node, HNode *before, uint64_t *steps);
void d_unlink(HDoc *d, HNode *node, uint64_t *steps);
HNode *d_root(HNode *n, uint64_t *steps);
void d_parted(HDoc *d, HNode *moved, HNode *old_root, uint64_t *steps);
/* Seat `html`, the element a parse reserved for `document`, if the
 * document has no element. */
void d_seat_html(HDoc *d, HNode *document, HNode *html);
/* `to` shares permanent parser attributes; private records and attributes
 * inline in a reclaimable fragment node are copied. */
bool d_attrs_inherit(HDoc *d, const HNode *from, HNode *to, int64_t *why);
/* One more attribute on an element that has none of that name. */
int64_t d_attr_add(HDoc *d, HNode *e, const HAttr *a);

/* What the listener is told (os64_html_observe), by the verbs and by the
 * parser (dom.c). A link is read in two halves, because the standard's
 * records name where things stood before the link: `d_seen` before it,
 * `d_tell_placed` after, with `replaced` the node a replace took out (or
 * NULL). Each does nothing without a listener. */
typedef struct {
    HNode *previous;                     /* the insertion's previous sibling */
    HNode *from, *from_prev, *from_next; /* the parent a moved node left, its siblings there */
    HNode *first;                        /* a fragment's children: the first, how many */
    size_t count;
    HNode *adopted_from;                 /* told as the change's adopted_from (html.h) */
} HSeen;
void d_seen(const HDoc *d, HNode *parent, HNode *node, HNode *before, HSeen *seen);
/* `was`, the document a node belonged to before a placement under `parent`
 * adopted it, when it is not the parent's document; NULL when it is. */
HNode *d_adopted_from(const HNode *was, const HNode *parent);
void d_tell_placed(HDoc *d, HNode *parent, HNode *node, HNode *before, HNode *replaced,
                   const HSeen *seen, bool log);
void d_tell_removed(HDoc *d, HNode *parent, HNode *node, HNode *prev, HNode *next, bool log);
void d_tell_text(HDoc *d, HNode *node, const char *old, size_t old_len, bool log);
/* How many documents the program has begun (core.c). Here so that a test can
 * set it near its end. */
extern uint32_t h_document_serial;
bool h_buf_put(os64_html_parser_t *p, HBuf *b, uint32_t cp);
bool h_buf_bytes(os64_html_parser_t *p, HBuf *b, const char *s, size_t n);
void h_buf_reset(HBuf *b);
char *h_copy(os64_html_parser_t *p, const char *s, size_t n);
bool h_work(os64_html_parser_t *p, uint64_t n);
void h_error(os64_html_parser_t *p, const char *name);
void h_refuse(os64_html_parser_t *p, int64_t status);
bool h_eq(const char *a, const char *b);
/* An attribute name's local part: after its colon when it is in a
 * namespace, the whole name in none. */
const char *h_local_name(const char *name, const char *ns);
bool h_in(const char *name, const char *set);
size_t h_len(const char *s);
bool h_space(uint32_t cp);
bool h_alpha(uint32_t cp);
uint32_t h_lower(uint32_t cp);
bool h_nodes_push(os64_html_parser_t *p, HNodes *list, HNode *n);
/* These helpers balance the parser-owned references without collecting
 * transient token-algorithm pointers. */
void h_nodes_trim(os64_html_parser_t *p, HNodes *list, size_t length);
/* A template element a declarative template made: its contents are a
 * shadow root, whose word names the host, where an ordinary template's
 * contents name the template. */
static inline bool h_declarative_template(const HNode *n)
{
    return n->template_contents && (const HNode *)*h_word(n->template_contents) != n;
}
/* `n` leaving the open stack of a parse that allows declarative roots, in
 * place of the stack dropping its reference (the callers test
 * os64_html_parser.declarative first, so any other parse pays one pointer
 * test a pop). A declarative template lets go of its contents, its host's
 * root, before the stack's reference goes: a walk or a collection starting
 * at the template would enter the root, climb from it to the host and free
 * the host's tree. Then, in a document parse, the template is freed alone
 * if the stack's reference was the last, at the end of the token
 * (`left_templates`), and otherwise kept charged and counted
 * (HDoc.templates_kept). A fragment parse keeps it: its temporary
 * document is freed whole, and its copy indexes nodes by their count at
 * birth (fragment.c), which a free would make collide. */
void h_stack_leave(os64_html_parser_t *p, HNode *n);
/* Frees `left_templates` (h_stack_leave): no handler is running that may
 * still hold one. */
void h_templates_free(os64_html_parser_t *p);
void h_ref_set(os64_html_parser_t *p, HNode **slot, HNode *node);
HNode *h_current(os64_html_parser_t *p);
/* Keep the ordinary document dispatch to one current-node call. */
static inline HNode *h_adjusted_current(os64_html_parser_t *p)
{
    return p->fragment_context && p->stack.n == 1 ? (HNode *)p->fragment_context
                                                : h_current(p);
}
/* The document the parser's new nodes are born into (h_node). */
const HNode *h_birth_document(const os64_html_parser_t *p);
HNode *h_node(os64_html_parser_t *p, os64_html_node_kind_t kind);
void h_detach(HDoc *d, HNode *n);
void h_unlink(HDoc *d, HNode *n);
void h_attach(HDoc *d, HNode *parent, HNode *before, HNode *n);
/* `n`, which the document's parser just linked: each iframe in it now
 * connected is marked the parser's (os64_html_iframe_parsed). */
void h_iframes_parsed(HNode *n);
void h_link(HDoc *d, HNode *parent, HNode *before, HNode *n);
void h_tokenize(os64_html_parser_t *p, uint32_t cp);
void h_emit(os64_html_parser_t *p);
void h_tree(os64_html_parser_t *p, HToken *token);
void h_decode(os64_html_parser_t *p, unsigned char byte, size_t offset);
void h_decode_finish(os64_html_parser_t *p);
void h_encoding_start(os64_html_parser_t *p);
void h_codepoint(os64_html_parser_t *p, uint32_t cp);
void h_late_meta(os64_html_parser_t *p, HNode *n);
/* Read-only local list prefixes; limit is clamped by the snapshot caller. */
size_t d_retention_readers(const HDoc *, size_t limit, bool *complete);
size_t d_retention_ranges(const HDoc *, size_t limit, bool *complete);
#endif
