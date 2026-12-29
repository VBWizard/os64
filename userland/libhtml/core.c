#include "internal.h"
#include "html/retention.h"
#include "os64/io.h"
#include "os64/proc.h"

/* Blocks are owned by the document, including parser scratch until finish.
 * Charging capacity and headers makes the arena limit a retained-memory bound,
 * rather than a count of requested payload bytes. Growth charges both blocks
 * while copying; the returned document reports its peak as well as live cost.
 * `stamp` is a storage epoch. On a live block, which sits on its allocation
 * owner's `blocks` list, it is the epoch the block was made at; on a retired
 * one, which sits on `retired`, the epoch of the change that replaced it.
 * A retired block stays on its ledger's (`owner`'s) list; `retired_by` is
 * the document whose tree held it when it was replaced. It is judged
 * against that document's pins and every member's widened ones
 * (d_retirement_held). The header keeps payloads
 * 16-byte aligned. */
struct HBlock {
    HBlock *prev, *next;
    size_t size;
    uint64_t stamp;
    HDoc *retired_by;
    HDoc *owner;
};
static const char *const tag_names[] = {
#include "tags.inc"
};

size_t h_len(const char *s)
{
    size_t n = 0;
    if (s)
        while (s[n])
            n++;
    return n;
}
bool h_eq(const char *a, const char *b)
{
    if (!a || !b)
        return a == b;
    while (*a && *a == *b) {
        a++;
        b++;
    }
    return *a == *b;
}
bool h_in(const char *name, const char *set)
{
    if (!name)
        return false;
    /* Sets are fixed grammar words. Bound comparisons by those words, not by
     * the possibly enormous unknown element name supplied by the document. */
    while (*set) {
        const char *start = set;
        while (*set && *set != ' ')
            set++;
        size_t len = (size_t)(set - start), i = 0;
        while (i < len && name[i] && name[i] == start[i])
            i++;
        if (i == len && name[i] == 0)
            return true;
        if (*set)
            set++;
    }
    return false;
}
bool h_space(uint32_t c)
{
    return c == 9 || c == 10 || c == 12 || c == 13 || c == 32;
}
bool h_alpha(uint32_t c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}
uint32_t h_lower(uint32_t c)
{
    return c >= 'A' && c <= 'Z' ? c + 32 : c;
}

void h_refuse(os64_html_parser_t *p, int64_t status)
{
    if (!p->status->refusal)
        p->status->refusal = status;
}
bool h_work(os64_html_parser_t *p, uint64_t n)
{
    if (p->status->refusal)
        return false;
    if (n > p->opt.max_work - p->status->work) {
        h_refuse(p, OS64_HTML_WORK_EXHAUSTED);
        return false;
    }
    p->status->work += n;
    return true;
}
void h_error(os64_html_parser_t *p, const char *name)
{
    size_t n = p->status->parse_errors;
    if (n < H_ARRAY(p->status->first_errors))
        p->status->first_errors[n] = (os64_html_parse_error_t){p->offset, name};
    if (n != SIZE_MAX)
        p->status->parse_errors++;
}
// A region the heap takes for the block is booked to d_alloc's caller
// (os64/mem.h, the `_from` doors).
void *__attribute__((noinline)) d_alloc(HDoc *d, size_t size, int64_t *why)
{
    const void *caller = __builtin_return_address(0);
    if (size > SIZE_MAX - sizeof(HBlock) ||
        size + sizeof(HBlock) > d->budget - d->pub.arena_bytes ||
        (d->charge_group && size + sizeof(HBlock) > d->charge_group->limit - d->charge_group->bytes)) {
        *why = OS64_HTML_ARENA_EXHAUSTED;
        return NULL;
    }
    HBlock *b = os64_malloc_from(sizeof(*b) + size, caller);
    if (!b) {
        *why = OS64_HTML_NO_MEMORY;
        return NULL;
    }
    b->size = sizeof(*b) + size;
    b->stamp = d_epoch(d);
    b->retired_by = NULL;
    b->owner = d;
    b->prev = NULL;
    b->next = d->blocks;
    if (b->next)
        b->next->prev = b;
    d->blocks = b;
    d->pub.arena_bytes += b->size;
    if (d->charge_group) {
        d->charge_group->bytes += b->size;
        if (d->charge_group->bytes > d->charge_group->peak) d->charge_group->peak = d->charge_group->bytes;
    }
    if (d->pub.arena_bytes > d->pub.peak_arena_bytes)
        d->pub.peak_arena_bytes = d->pub.arena_bytes;
    unsigned char *out = (unsigned char *)(b + 1);
    for (size_t i = 0; i < size; i++)
        out[i] = 0;
    return out;
}
void *d_node_alloc(HDoc *d, size_t size, int64_t *why)
{
    void *out = d_alloc(d, size, why);
    if (out)
        d_node_register(d, out, H_NODE_PACKED);
    return out;
}
/* Publish the complete staged ledger without allocating. */
void d_transfer_blocks(HDoc *to, HDoc *from)
{
    HBlock *tail = from->blocks;
    if (!tail)
        return;
    for (HBlock *b = tail; b; b = b->next) {
        b->stamp = d_epoch(to);
        b->owner = to;
        tail = b;
    }
    tail->next = to->blocks;
    if (to->blocks)
        to->blocks->prev = tail;
    to->blocks = from->blocks;
    from->blocks = NULL;
    if (from->live_nodes) {
        for (HNode *n = from->live_nodes; n; n = h_meta(n)->live_next)
            h_meta(n)->allocation_owner = to;
        HNode *last = from->live_nodes;
        while (h_meta(last)->live_next)
            last = h_meta(last)->live_next;
        h_meta(last)->live_next = to->live_nodes;
        if (to->live_nodes)
            h_meta(to->live_nodes)->live_prev = last;
        to->live_nodes = from->live_nodes;
        from->live_nodes = NULL;
    }
    to->pub.arena_bytes += from->pub.arena_bytes - sizeof(*from);
    to->pub.node_count += from->pub.node_count;
    to->records += from->records;
    to->form_inputs += from->form_inputs;
    from->form_inputs = 0;
    to->iframes += from->iframes;
    from->iframes = 0;
    from->pub.arena_bytes = sizeof(*from);
}
/* h_alloc, in arena `d`. */
static void *d_alloc_for(os64_html_parser_t *p, HDoc *d, size_t size)
{
    if (p->status->refusal)
        return NULL;
    int64_t why = OS64_HTML_OK;
    void *out = d_alloc(d, size, &why);
    if (!out)
        h_refuse(p, why);
    return out;
}
void *h_alloc(os64_html_parser_t *p, size_t size)
{
    return d_alloc_for(p, p->d, size);
}
static void block_unlink(HBlock **list, HBlock *b)
{
    if (b->prev)
        b->prev->next = b->next;
    else
        *list = b->next;
    if (b->next)
        b->next->prev = b->prev;
}
void h_free(HDoc *d, void *ptr)
{
    if (!ptr)
        return;
    HBlock *b = (HBlock *)ptr - 1;
    /* An adopted node may combine its original body with newer attributes
     * or text allocated by its destination. Each block names its ledger. */
    d = b->owner;
    block_unlink(&d->blocks, b);
    if (d->charge_group) d->charge_group->bytes -= b->size;
    d->pub.arena_bytes -= b->size;
    os64_free(b);
}

/* ── Pins and retirement (DOM.md § The mutation core) ────────────────────
 *
 * A pin records the storage epoch when its snapshot borrowed its document's
 * tree, and a snapshot reads only that tree: what it borrowed were nodes
 * whose owner document was the pinned one. So a thing retired at epoch S
 * from document Y (its tree held it then) is held by
 * - a pin of Y below S: Y's snapshot may have borrowed it; and
 * - a pin of another member X below S and below X's `left_at`: something
 *   left X for another member after that pin was taken, so X's snapshot
 *   may be borrowing what is now elsewhere. A pin taken after the
 *   departure saw none of it.
 * A node's owner document changes from one member to another in
 * os64_html_adopt, which records the departure (d_left) unless what moves
 * is a lone node no pin could have read (dom.c, may_be_borrowed); the parser's links
 * across members are the verbs' insert, which adopts (tree.c, attach), and
 * h_link refuses to change a node's member. Document-local revisions remain
 * independent for change readers. */
bool d_retirement_held(const HDoc *from, uint64_t stamp)
{
    for (const HDoc *m = from->group ? from->group->first : from; m;
         m = from->group ? m->group_next : NULL) {
        uint64_t below = m == from || m->left_at > stamp ? stamp : m->left_at;
        for (size_t i = 0; i < H_PINS; i++)
            if (m->pins[i] && m->pins[i] < below) return true;
    }
    return false;
}
/* Every pin of `from` holds a value at or below the epoch now, so the epoch
 * after it is past them all. A pin taken later, before the epoch moves, is
 * below it too and holds more than it needs to, until it goes. */
void d_left(HDoc *from)
{
    uint64_t now = d_epoch(from);
    if (now == UINT64_MAX)
        d_fatal("libhtml: departure version overflow\n");
    if (from->left_at <= now)
        from->left_at = now + 1;
}
static void retired_free(HDoc *d, HBlock *b)
{
    block_unlink(&d->retired, b);
    d->retired_bytes -= b->size;
    if (d->charge_group) d->charge_group->bytes -= b->size;
    d->pub.arena_bytes -= b->size;
    os64_free(b);
}
/* `d` is the document whose tree holds what `ptr` belonged to: a verb that
 * replaces bytes has checked that it owns the node (`ours`), and the parser
 * names the node's own document. The block's ledger may be another
 * member's (an adopted node's older bytes). */
void d_retire(HDoc *d, void *ptr)
{
    if (!ptr)
        return;
    if (!d_retirement_held(d, d_epoch(d))) {
        h_free(d, ptr);
        return;
    }
    /* Still charged to the arena: a snapshot that never lets go must not
     * make replaced bytes free. Its links are the block's own, so retiring
     * allocates nothing and cannot fail. */
    HBlock *b = (HBlock *)ptr - 1;
    b->retired_by = d;
    d = b->owner;
    block_unlink(&d->blocks, b);
    b->stamp = d_epoch(d);
    b->prev = NULL;
    b->next = d->retired;
    if (b->next)
        b->next->prev = b;
    d->retired = b;
    d->retired_bytes += b->size;
}
static void reclaim(HDoc *d)
{
    for (HBlock *b = d->retired, *next; b; b = next) {
        next = b->next;
        if (!d_retirement_held(b->retired_by, b->stamp))
            retired_free(d, b);
    }
}
#ifdef HTML_RECLAIM_TEST
uint64_t h_stamp_max(const HDoc *d)
{
    uint64_t most = 0;
    for (size_t i = 0; i < H_PINS; i++)
        if (d->pins[i] > most) most = d->pins[i];
    for (const HBlock *b = d->blocks; b; b = b->next)
        if (b->stamp > most) most = b->stamp;
    for (const HBlock *b = d->retired; b; b = b->next)
        if (b->stamp > most) most = b->stamp;
    return most;
}
void h_retired_each(const HDoc *d, void (*visit)(const HDoc *from, uint64_t stamp, void *context), void *context)
{
    for (const HBlock *b = d->retired; b; b = b->next)
        visit(b->retired_by, b->stamp, context);
}
#endif
/* Whether a snapshot may be pointing at a live block made at epoch `born`:
 * a pin taken before the block existed cannot be. */
static bool pinned_since(const HDoc *d, uint64_t born)
{
    for (const HDoc *m = d->group ? d->group->first : d; m;
         m = d->group ? m->group_next : NULL)
        for (size_t i = 0; i < H_PINS; i++)
            if (m->pins[i] >= born && m->pins[i]) return true;
    return false;
}
/* Lifetime misuse ends the program rather than freeing identities or bytes
 * whose holders may still read them, as a stomped heap canary does. */
static void fatal(const char *sentence)
{
    os64_write(2, sentence, h_len(sentence));
    os64_exit((int32_t)OS64_HTML_FATAL_EXIT);
}
/* Every document's births and version moves, counted together
 * (os64_html_versions_moved). Atomic, since nothing says one program makes
 * and changes its documents from one thread. */
static uint64_t s_versions_moved;
static void d_versions_moved(void)
{
    __atomic_add_fetch(&s_versions_moved, 1, __ATOMIC_RELAXED);
}
uint64_t os64_html_versions_moved(void)
{
    return __atomic_load_n(&s_versions_moved, __ATOMIC_RELAXED);
}
void d_version_advance(HDoc *d)
{
    if (d->version == UINT64_MAX || (d->group && d->group->epoch == UINT64_MAX))
        fatal("libhtml: mutation epoch exhausted\n");
    d->version++;
    if (d->group) d->group->epoch++;
    d_versions_moved();
}

os64_html_group_t *os64_html_group_create(size_t max_bytes)
{
    if (max_bytes < sizeof(os64_html_group_t)) return NULL;
    os64_html_group_t *group = os64_calloc(1, sizeof(*group));
    if (group) {
        group->bytes = group->peak = sizeof(*group);
        group->limit = max_bytes;
        group->epoch = 1;
    }
    return group;
}

static void queue_join(HNode **head, HNode *other)
{
    if (!other) return;
    HNode *tail = other;
    while (h_meta(tail)->pending_next) tail = h_meta(tail)->pending_next;
    h_meta(tail)->pending_next = *head;
    if (*head) h_meta(*head)->pending_prev = tail;
    *head = other;
}

/* A document joins with whatever borrows it, as the first member or a later
 * one: no borrower keeps anything a join moves but a pin's number, which the
 * add translates.
 * - A PARSER keeps node pointers held by parser references, scratch blocks,
 *   the heap's input and plain offsets: a join rewrites stamps and splices
 *   queues and moves no node, so each stays what it was, and what the parser
 *   allocates afterwards is charged to the group. That holds inside a call
 *   too: the parser keeps no epoch of its own, and a join made from the
 *   document's listener at any record of a call leaves it the same document
 *   (the ownership cases, "inside a parser call").
 * - A HOLD is a count on the node and its allocation owner; a held detached
 *   unit is on no queue, and `pending_units` moves with the queues, so a
 *   release finds it through the first member.
 * - A READER counts the document's own `version`, which a join leaves alone.
 * - A RANGE holds its boundary nodes and offsets through its own document.
 * - A PIN holds an epoch number from the document's own counter while it is
 *   alone; the add makes it one of the group's: a first member's counter
 *   becomes the group's epoch, a later member's pins are renumbered
 *   (os64_html_group_add). */
int64_t os64_html_group_check(os64_html_group_t *group, os64_html_document_t *doc)
{
    HDoc *d = (HDoc *)doc;
    if (!group || !d || d->group || d->charge_group)
        return OS64_HTML_BAD_ARGUMENT;
    if (d->pub.arena_bytes > group->limit - group->bytes)
        return OS64_HTML_ARENA_EXHAUSTED;
    if (group->epoch > UINT64_MAX - 2) return OS64_HTML_BAD_ARGUMENT;
    return OS64_HTML_OK;
}

/* The first member keeps every number it has: the group takes its version as
 * the epoch. A later member's numbers come from a counter of its own, so they
 * are translated, with G the group's epoch before the join:
 * - its pins and live blocks to G+1. Every stamp already in the group is at
 *   most G but a waiting unit's delayed one (G+1), so the joiner's pins hold
 *   no other member's retirement, and a joiner pin counts as seeing each of
 *   the joiner's live blocks (pinned_since), as one taken at or after the
 *   block was made would, even where the pin came first;
 * - its retired blocks and every node stamp to G+2, above its pins, so what
 *   it retired before the join stays until those pins go (a node's stamp
 *   means something only on a detached unit, and a later detach rewrites
 *   it);
 * - the epoch to G+2, so whatever is retired from now on is above them too.
 * Every member's `left_at` is zero at its join: a node moves only between
 * members of one group, so a document alone has lost none, and no pin of the
 * joiner holds another member's retirement. An older member's pin holds the
 * joiner's retirements, those from before the join included, only while it
 * is widened: below that member's `left_at` (d_retirement_held).
 * The retention is conservative. Each joiner pin holds every block the
 * joiner retired before the join, even one retired before that pin was
 * taken, until the pins go. Toward the rest of the group, the joiner's pins
 * behave like pins taken at the join for pinned_since: each counts as
 * seeing every other member's live block, so while it stands an older
 * member's parser moves each text node it grows once and retires the old
 * block, which is judged like any other: by the pins of the document that
 * holds the node, and the widened pins of the rest. Exact retention would
 * rank the pin numbers, and no case needs it. */
int64_t os64_html_group_add(os64_html_group_t *group, os64_html_document_t *doc,
                            uint8_t creation_realm)
{
    int64_t status = os64_html_group_check(group, doc);
    if (status != OS64_HTML_OK) return status;
    HDoc *d = (HDoc *)doc;
    if (!group->first) {
        group->first = d;
        group->epoch = d->version;
    } else {
        uint64_t seen = group->epoch + 1, retired = group->epoch + 2;
        for (size_t i = 0; i < H_PINS; i++)
            if (d->pins[i]) d->pins[i] = seen;
        for (HBlock *b = d->blocks; b; b = b->next) b->stamp = seen;
        for (HBlock *b = d->retired; b; b = b->next) b->stamp = retired;
        for (HNode *n = d->live_nodes; n; n = h_meta(n)->live_next)
            h_meta(n)->stamp = retired;
        group->epoch = retired;
        queue_join(&group->first->pending_nodes, d->pending_nodes);
        queue_join(&group->first->waiting_nodes, d->waiting_nodes);
        group->first->pending_units += d->pending_units;
        d->pending_nodes = d->waiting_nodes = NULL;
        d->pending_units = 0;
        group->last->group_next = d;
    }
    group->last = d;
    d->group = d->charge_group = group;
    d->creation_realm = creation_realm;
    for (HNode *n = d->live_nodes; n; n = h_meta(n)->live_next)
        h_meta(n)->creation_realm = creation_realm;
    group->bytes += d->pub.arena_bytes;
    if (group->bytes > group->peak) group->peak = group->bytes;
    return OS64_HTML_OK;
}

size_t os64_html_group_bytes(const os64_html_group_t *group) { return group ? group->bytes : 0; }
size_t os64_html_group_peak(const os64_html_group_t *group) { return group ? group->peak : 0; }
os64_html_document_t *os64_html_node_owner(const HNode *node)
{
    return node ? &d_node_document_owner(node)->pub : NULL;
}
bool os64_html_same_group(const os64_html_document_t *a, const os64_html_document_t *b)
{
    return a && b && d_group_contains((const HDoc *)a, (const HDoc *)b);
}
uint8_t os64_html_node_creation_realm(const HNode *node) { return node ? h_meta(node)->creation_realm : 0; }
const HNode *os64_html_node_document(const HNode *node)
{
    return node ? (node->kind == OS64_HTML_DOCUMENT ? node : h_meta(node)->document) : NULL;
}
void os64_html_group_free(os64_html_group_t *group)
{
    if (!group) return;
    for (HDoc *d = group->first; d; d = d->group_next)
        if (d->held || d->pinned || d->readers || d->ranges || d->parser || d->writers)
            fatal("libhtml: group freed with live borrowers\n");
    for (HDoc *d = group->first, *next; d; d = next) {
        next = d->group_next;
        d->group = NULL;
        os64_html_document_free(&d->pub);
    }
    if (group->bytes != sizeof(*group)) fatal("libhtml: group accounting mismatch\n");
    os64_free(group);
}

void d_node_register(HDoc *d, HNode *n, uint32_t flags)
{
    HMeta *m = h_meta(n);
    n->xml_document = d->pub.is_xml;
    m->flags = flags;
    m->creation_realm = d->creation_realm;
    m->allocation_owner = d;
    m->document = d->node_document ? d->node_document : d->pub.document;
    m->live_next = d->live_nodes;
    if (d->live_nodes)
        h_meta(d->live_nodes)->live_prev = n;
    d->live_nodes = n;
}
HNode *d_node_new(HDoc *d, os64_html_node_kind_t kind, int64_t *why)
{
    HNode *n = d->free_nodes;
    if (n) {
        d->free_nodes = n->next;
        h_slot_unpoison(n);
        unsigned char *bytes = (unsigned char *)n;
        for (size_t i = 0; i < sizeof(*n) + sizeof(HMeta); i++)
            bytes[i] = 0;
    } else
        n = d_permanent(d, sizeof(*n) + sizeof(HMeta), why);
    if (n) {
        n->kind = kind;
        n->document_id = d->id;
        h_meta(n)->serial = ++d->serials;
        d_node_register(d, n, 0);
        d->pub.node_count++;
    }
    return n;
}
void d_fatal(const char *sentence) { fatal(sentence); }
void os64_html_set_binding(const HNode *node, uint8_t bits) { ((HNode *)node)->binding = bits; }
void os64_html_hold(const os64_html_document_t *doc, const HNode *node)
{
    if (!doc || !node || !d_group_contains((const HDoc *)doc, h_meta(node)->allocation_owner))
        fatal("libhtml: hold of a node outside the lifetime group\n");
    HDoc *d = h_meta(node)->allocation_owner;
    if (d->held == SIZE_MAX)
        fatal("libhtml: document hold count overflow\n");
    d_ref(d, node, false, true);
    d->held++;
}
void os64_html_release(const os64_html_document_t *doc, const HNode *node)
{
    if (!doc || !node || !d_group_contains((const HDoc *)doc, h_meta(node)->allocation_owner) ||
        !h_meta(node)->holds || !h_meta(node)->allocation_owner->held)
        fatal("libhtml: release of a node that is not held\n");
    HDoc *d = h_meta(node)->allocation_owner;
    d_ref(d, node, false, false);
    d->held--;
    d_collect(d);
}
size_t d_owned_bytes(const HDoc *owner, const HNode *n)
{
    size_t size = (h_meta(n)->flags & H_NODE_PACKED) && h_meta(n)->allocation_owner == owner
                    ? ((HBlock *)n - 1)->size : 0;
    if ((n->kind == OS64_HTML_TEXT || n->kind == OS64_HTML_COMMENT || n->kind == OS64_HTML_PI) &&
        *h_word(n))
        if (((HBlock *)n->text - 1)->owner == owner) size += ((HBlock *)n->text - 1)->size;
    if (n->kind == OS64_HTML_ELEMENT && (*h_word(n) & H_ATTRS_PRIVATE))
        for (const HAttr *a = n->attrs; a; a = a->next)
            if (((HBlock *)a - 1)->owner == owner) size += ((HBlock *)a - 1)->size;
    return size;
}
uint64_t os64_html_version(const os64_html_document_t *doc)
{
    return doc ? ((const HDoc *)doc)->version : 0;
}
uint64_t os64_html_version_beyond_state(const os64_html_document_t *doc)
{
    return doc ? ((const HDoc *)doc)->version - ((const HDoc *)doc)->state_moves : 0;
}
bool d_form_input(const HNode *node)
{
    if (node->kind != OS64_HTML_ELEMENT || node->ns != OS64_HTML_NS_HTML ||
        node->tag != OS64_HTML_TAG_INPUT)
        return false;
    for (const HAttr *attr = node->attrs; attr; attr = attr->next)
        if (!attr->ns && h_eq(attr->name, "form"))
            return true;
    return false;
}
size_t os64_html_form_input_count(const os64_html_document_t *doc)
{
    return doc ? ((const HDoc *)doc)->form_inputs : 0;
}
size_t os64_html_iframe_count(const os64_html_document_t *doc)
{
    return doc ? ((const HDoc *)doc)->iframes : 0;
}
uint64_t os64_html_iframe_placed(const os64_html_document_t *doc)
{
    return doc ? ((const HDoc *)doc)->iframe_placed : 0;
}
uint64_t os64_html_iframe_navigate_stamp(const os64_html_document_t *doc)
{
    return doc ? ((const HDoc *)doc)->iframe_navigate : 0;
}
bool os64_html_iframe_navigate_marked(const os64_html_node_t *node)
{
    return node && d_iframe(node) && (*h_word(node) & H_IFRAME_NAVIGATE);
}
void os64_html_iframe_navigate_clear(const os64_html_node_t *node)
{
    if (node && d_iframe(node))
        *h_word(node) &= ~H_IFRAME_NAVIGATE;
}
bool os64_html_iframe_addressed(const os64_html_node_t *node)
{
    return node && d_iframe(node) && (*h_word(node) & H_IFRAME_ADDRESSED);
}
bool os64_html_owns_node(const os64_html_document_t *doc, const os64_html_node_t *node)
{
    return doc && node && (node->kind == OS64_HTML_DOCUMENT ? node : h_meta(node)->document)->document_id
        == ((const HDoc *)doc)->id;
}
/* A handle is its slot and a serial number no other pin in the program has
 * had, so one that was let go already, or that belongs to another document,
 * matches nothing. A handle that was only the slot would come round again,
 * and its stale twin would then release a pin some other snapshot holds.
 * Documents on different threads draw from the one counter, so it is
 * advanced atomically. */
static uint64_t pin_serial;
os64_html_pin_t os64_html_pin(const os64_html_document_t *doc)
{
    /* The pin table is the document's own bookkeeping, not its content. */
    HDoc *d = (HDoc *)doc;
    if (!d)
        return 0;
    for (size_t i = 0; i < H_PINS; i++)
        if (!d->pins[i]) {
            d->pins[i] = d_epoch(d);
            d->pinned++;
            d->pin_handles[i] = __atomic_add_fetch(&pin_serial, 1, __ATOMIC_RELAXED) * H_PINS + i;
            return d->pin_handles[i];
        }
    return 0;
}
void os64_html_unpin(const os64_html_document_t *doc, os64_html_pin_t pin)
{
    HDoc *d = (HDoc *)doc;
    if (!d || !pin)
        return;
    size_t slot = pin % H_PINS;
    if (!d->pins[slot] || d->pin_handles[slot] != pin)
        fatal("libhtml: unpin of a pin that is not held\n");
    d->pins[slot] = 0;
    d->pinned--;
    for (HDoc *m = d->group ? d->group->first : d; m;
         m = d->group ? m->group_next : NULL) reclaim(m);
    d_unpin_collect(d);
}
size_t os64_html_retired_bytes(const os64_html_document_t *doc)
{
    return doc ? ((const HDoc *)doc)->retired_bytes + d_pending_bytes((const HDoc *)doc) : 0;
}

/* Stable nodes and strings share geometrically grown arena chunks. Scratch
 * buffers use individually releasable ledger blocks so replacing a buffer does
 * not retain every old capacity until document_free. Both charge one budget. */
void *d_permanent(HDoc *d, size_t size, int64_t *why)
{
    if (size > SIZE_MAX - 15) {
        *why = OS64_HTML_ARENA_EXHAUSTED;
        return NULL;
    }
    size = (size + 15) & ~(size_t)15;
    if (size > d->permanent_left) {
        size_t cap = d->permanent_chunk ? d->permanent_chunk * 2 : 4096;
        if (cap > 256 * 1024)
            cap = 256 * 1024;
        if (cap < size)
            cap = size;
        size_t available = d->budget - d->pub.arena_bytes;
        if (available > sizeof(HBlock) && cap > available - sizeof(HBlock))
            cap = available - sizeof(HBlock);
        if (cap < size) {
            *why = OS64_HTML_ARENA_EXHAUSTED;
            return NULL;
        }
        unsigned char *chunk = d_alloc(d, cap, why);
        if (!chunk)
            return NULL;
        d->permanent = chunk;
        d->permanent_left = cap;
        d->permanent_chunk = cap;
    }
    void *out = d->permanent;
    d->permanent += size;
    d->permanent_left -= size;
    return out;
}
void *h_permanent(os64_html_parser_t *p, size_t size)
{
    if (p->status->refusal)
        return NULL;
    int64_t why = OS64_HTML_OK;
    void *out = d_permanent(p->d, size, &why);
    if (!out)
        h_refuse(p, why);
    return out;
}
char *h_copy(os64_html_parser_t *p, const char *s, size_t n)
{
    if (n == SIZE_MAX) {
        h_refuse(p, OS64_HTML_ARENA_EXHAUSTED);
        return NULL;
    }
    char *out = h_permanent(p, n + 1);
    if (out)
        for (size_t i = 0; i < n; i++)
            out[i] = s[i];
    return out;
}
/* h_buf_bytes, growing the buffer in arena `d`. */
static bool buf_bytes(os64_html_parser_t *p, HDoc *d, HBuf *b, const char *s, size_t n)
{
    if (p->status->refusal)
        return false;
    if (n >= SIZE_MAX - b->len) {
        h_refuse(p, OS64_HTML_ARENA_EXHAUSTED);
        return false;
    }
    size_t need = b->len + n + 1;
    if (need > b->cap) {
        size_t cap = b->cap ? b->cap : 32;
        while (cap < need) {
            if (cap > SIZE_MAX / 2) {
                cap = need;
                break;
            }
            cap *= 2;
        }
        char *out = d_alloc_for(p, d, cap);
        if (!out)
            return false;
        for (size_t i = 0; i < b->len; i++)
            out[i] = b->s[i];
        for (size_t i = 0; i < n; i++)
            out[b->len + i] = s[i];
        h_free(p->d, b->s);
        b->s = out;
        b->cap = cap;
    } else {
        for (size_t i = 0; i < n; i++)
            b->s[b->len + i] = s[i];
    }
    b->len += n;
    b->s[b->len] = 0;
    return true;
}
bool h_buf_bytes(os64_html_parser_t *p, HBuf *b, const char *s, size_t n)
{
    return buf_bytes(p, p->d, b, s, n);
}
/* `c` as UTF-8 in `s`; its length. */
static size_t h_utf8(uint32_t c, char s[4])
{
    size_t n;
    if (c < 0x80) {
        s[0] = (char)c;
        n = 1;
    } else if (c < 0x800) {
        s[0] = (char)(0xc0 | (c >> 6));
        s[1] = (char)(0x80 | (c & 63));
        n = 2;
    } else if (c < 0x10000) {
        s[0] = (char)(0xe0 | (c >> 12));
        s[1] = (char)(0x80 | ((c >> 6) & 63));
        s[2] = (char)(0x80 | (c & 63));
        n = 3;
    } else {
        s[0] = (char)(0xf0 | (c >> 18));
        s[1] = (char)(0x80 | ((c >> 12) & 63));
        s[2] = (char)(0x80 | ((c >> 6) & 63));
        s[3] = (char)(0x80 | (c & 63));
        n = 4;
    }
    return n;
}
bool h_buf_put(os64_html_parser_t *p, HBuf *b, uint32_t c)
{
    char s[4];
    return h_buf_bytes(p, b, s, h_utf8(c, s));
}
/* DOM.md's "grow in place". A text node's bytes are a block of the node's
 * own once its private word holds a capacity, and the tree can be read
 * between two calls of the parser. A snapshot built then pinned an epoch no
 * older than the block and may be pointing into it, so the block is not
 * written to and not freed: the text moves to a block of its own first, and
 * the old one is retired. A pin older than the block never saw it, and the
 * block the move makes is newer than every pin, so a text node is moved
 * once for each snapshot taken, not once for each character. */
bool h_text_put(os64_html_parser_t *p, HDoc *d, HNode *n, uint32_t c)
{
    size_t *cap = h_word(n);
    if (*cap && pinned_since(d, ((HBlock *)n->text - 1)->stamp)) {
        char *own = d_alloc_for(p, d, *cap);
        if (!own)
            return false;
        for (size_t i = 0; i < n->text_len; i++)
            own[i] = n->text[i];
        d_retire(d, (char *)n->text);
        n->text = own;
    }
    HBuf b = {*cap ? (char *)n->text : NULL, n->text_len, *cap};
    char s[4];
    if (!buf_bytes(p, d, &b, s, h_utf8(c, s)))
        return false;
    n->text = b.s;
    n->text_len = b.len;
    *cap = b.cap;
    return true;
}
void h_buf_reset(HBuf *b)
{
    b->len = 0;
    if (b->s)
        b->s[0] = 0;
}
bool h_nodes_push(os64_html_parser_t *p, HNodes *list, HNode *n)
{
    if (list->n == list->cap) {
        size_t cap = list->cap ? list->cap * 2 : 16;
        if (cap < list->cap || cap > SIZE_MAX / sizeof(HNode *)) {
            h_refuse(p, OS64_HTML_ARENA_EXHAUSTED);
            return false;
        }
        HNode **v = h_alloc(p, cap * sizeof(*v));
        if (!v)
            return false;
        for (size_t i = 0; i < list->n; i++)
            v[i] = list->v[i];
        h_free(p->d, list->v);
        list->v = v;
        list->cap = cap;
    }
    list->v[list->n++] = n;
    if (n)
        d_ref(p->d, n, true, true);
    return true;
}
void h_nodes_trim(os64_html_parser_t *p, HNodes *list, size_t length)
{
    while (list->n > length) {
        HNode *n = list->v[--list->n];
        if (p->declarative && list == &p->stack)
            h_stack_leave(p, n);
        else if (n)
            d_ref(p->d, n, true, false);
    }
}
void h_stack_leave(os64_html_parser_t *p, HNode *n)
{
    if (!n)
        return;
    bool declarative = h_declarative_template(n);
    if (declarative)
        n->template_contents = NULL;
    d_ref(p->d, n, true, false);
    if (!declarative || p->fragment_context)
        return;
    const HMeta *m = h_meta(n);
    if (m->parser_refs || m->holds) {
        d_node_document_owner(n)->templates_kept++;
        return;
    }
    n->next = p->left_templates;
    p->left_templates = n;
}
void h_templates_free(os64_html_parser_t *p)
{
    while (p->left_templates) {
        HNode *n = p->left_templates;
        p->left_templates = n->next;
        n->next = NULL;
        d_node_free(p->d, n);
    }
}
void h_ref_set(os64_html_parser_t *p, HNode **slot, HNode *n)
{
    if (*slot == n)
        return;
    if (n)
        d_ref(p->d, n, true, true);
    if (*slot && !(slot == &p->form && p->form_borrowed))
        d_ref(p->d, *slot, true, false);
    *slot = n;
    if (slot == &p->form)
        p->form_borrowed = false;
}
HNode *h_current(os64_html_parser_t *p)
{
    return p->stack.n ? p->stack.v[p->stack.n - 1] : p->root;
}
const HNode *h_birth_document(const os64_html_parser_t *p)
{
    if (p->second)
        return p->root;
    return p->d->node_document ? p->d->node_document : p->d->pub.document;
}
HNode *h_node(os64_html_parser_t *p, os64_html_node_kind_t kind)
{
    if (p->status->refusal)
        return NULL;
    int64_t why = OS64_HTML_OK;
    uint32_t ordinal = (uint32_t)p->d->pub.node_count;
    HNode *n = d_node_new(p->d, kind, &why);
    if (!n) {
        h_refuse(p, why);
        return NULL;
    }
    h_meta(n)->ordinal = ordinal;
    /* A second parser's node is born its document's rather than the
     * arena's, which nothing can tell apart: h_link sets a node's document,
     * and its template contents', as it links it, and a node never linked
     * is nobody's to reach (both documents are this arena's, so the owner
     * an iframe count asks for is the same). Born right, its link is spared
     * that walk (d_document_walk). */
    if (p->second)
        h_meta(n)->document = p->root;
    return n;
}
/* Whether `n`'s subtree, shadow trees included, holds an HTML iframe. A
 * template's contents are left out: they stay in their own tree when the
 * template moves. Asked only while a count says the document owns an
 * iframe, so a document that owns none never walks. */
static bool holds_iframe(const HNode *n)
{
    for (const HNode *at = n; at; at = os64_html_shadow_including_next(n, at))
        if (d_iframe(at))
            return true;
    return false;
}
/* The placement stamp moves for `n` going into or out of a tree of `stamp`'s
 * document. `owner` is the document whose count covers `n`'s iframes; both
 * are asked, since a node crossing documents may be counted by either.
 * True when it moved: `n` holds an iframe. */
static bool iframe_placement(HDoc *stamp, const HDoc *owner, const HNode *n)
{
    if (!(stamp->iframes || owner->iframes) || !holds_iframe(n))
        return false;
    stamp->iframe_placed++;
    return true;
}
/* Whether an iframe's `src` value is an address (os64_html_iframe_addressed):
 * with ASCII whitespace stripped from both ends, not empty and not
 * about:blank, ASCII case-insensitive, with or without a query or a
 * fragment after it. Judged on the raw value with no base: a relative value
 * is an address whatever it resolves to. */
static bool iframe_src_addresses(const char *value)
{
    while (*value == ' ' || *value == '\t' || *value == '\n' || *value == '\f' || *value == '\r')
        value++;
    size_t length = h_len(value);
    while (length > 0 && (value[length - 1] == ' ' || value[length - 1] == '\t' || value[length - 1] == '\n' ||
                          value[length - 1] == '\f' || value[length - 1] == '\r'))
        length--;
    if (length == 0)
        return false;
    static const char blank[] = "about:blank";
    size_t n = sizeof(blank) - 1;
    if (length < n)
        return true;
    for (size_t i = 0; i < n; i++)
        if ((value[i] | (value[i] >= 'A' && value[i] <= 'Z' ? 0x20 : 0)) != blank[i])
            return true;
    return length > n && value[n] != '?' && value[n] != '#';
}
/* Whether an iframe's attributes address a document (os64_html_iframe_addressed):
 * a `srcdoc` in no namespace, whatever its value, or a `src` that
 * iframe_src_addresses takes. */
static bool iframe_addresses(const HNode *iframe)
{
    const HAttr *src = os64_html_attr_ns(iframe, NULL, "src");
    return os64_html_attr_ns(iframe, NULL, "srcdoc") || (src && src->value && iframe_src_addresses(src->value));
}
/* Whether an iframe's attributes keep the about:blank it is born with and
 * owe that document's load at its turn (os64_html_iframe_birth_owed): it
 * addresses nothing (iframe_addresses) and its `src`, if any, has no
 * fragment, since about:blank#x is a fragment navigation of the born
 * document, which keeps it and which other browsers answer with no load.
 * Its value is then empty or about:blank with an optional query, so a `#`
 * anywhere in it is the fragment's. */
static bool iframe_born_blank(const HNode *iframe)
{
    if (iframe_addresses(iframe))
        return false;
    const HAttr *src = os64_html_attr_ns(iframe, NULL, "src");
    if (src && src->value)
        for (const char *at = src->value; *at; at++)
            if (*at == '#')
                return false;
    return true;
}
/* THE INSERTION FACT AND THE BIRTH LOAD: `n`, just linked, holds an iframe.
 * If the link connected it (its shadow-including root is a document), each
 * HTML iframe in its subtree, shadow trees included and a template's
 * contents not, is decided now from its `srcdoc` and `src` as they stand:
 * addressed, or born, and owed its turn unless its about:blank carries a
 * fragment (iframe_born_blank); a link into a disconnected tree decides
 * nothing. The insertion fact keeps this answer; the born fact of one owed
 * its turn is settled there (iframe_birth_settle). */
static void iframe_addressed_decide(HNode *n)
{
    if (os64_html_shadow_including_root(n)->kind != OS64_HTML_DOCUMENT)
        return;
    for (HNode *at = n; at; at = (HNode *)os64_html_shadow_including_next(n, at))
        if (d_iframe(at)) {
            *h_word(at) &= ~(H_IFRAME_ADDRESSED | H_IFRAME_BIRTH | H_IFRAME_BORN | H_IFRAME_LOADED | H_IFRAME_PARSED);
            if (iframe_addresses(at))
                *h_word(at) |= H_IFRAME_ADDRESSED;
            else
                *h_word(at) |= H_IFRAME_BORN | (iframe_born_blank(at) ? H_IFRAME_BIRTH : 0);
        }
}
/* The tag is read before the climb to the root, so a parse pays one step for
 * each node it links once the document owns an iframe, and nothing before. */
void h_iframes_parsed(HNode *n)
{
    if (n->kind != OS64_HTML_ELEMENT || d_node_document_owner(n)->iframes == 0)
        return;
    for (HNode *at = n; at; at = (HNode *)os64_html_shadow_including_next(n, at))
        if (d_iframe(at) && os64_html_shadow_including_root(at)->kind == OS64_HTML_DOCUMENT)
            *h_word(at) |= H_IFRAME_PARSED;
}
bool os64_html_iframe_parsed(const os64_html_node_t *node)
{
    return node && d_iframe(node) && (*h_word(node) & H_IFRAME_PARSED);
}
/* `n`, about to be unlinked, holds an iframe: its iframes are owed no turn
 * and keep no born document, wherever the subtree goes. */
static void iframe_births_end(HNode *n)
{
    for (HNode *at = n; at; at = (HNode *)os64_html_shadow_including_next(n, at))
        if (d_iframe(at))
            *h_word(at) &= ~(H_IFRAME_BIRTH | H_IFRAME_BORN);
}
/* An iframe's turn: its debt taken, and its attributes judged as they stand,
 * as other browsers judge them at that turn: its born fact kept only while
 * they still address nothing (iframe_addresses). True when the load is the
 * born document's: born, and no fragment (iframe_born_blank), since a
 * fragment set before the turn is a fragment navigation of the born
 * document, which keeps it and fires no load. The answer is kept
 * (os64_html_iframe_birth_loaded). */
static bool iframe_birth_settle(HNode *iframe)
{
    size_t word = *h_word(iframe) & ~H_IFRAME_BIRTH;
    if ((word & H_IFRAME_BORN) && iframe_addresses(iframe))
        word &= ~H_IFRAME_BORN;
    bool loads = (word & H_IFRAME_BORN) != 0 && iframe_born_blank(iframe);
    *h_word(iframe) = word | (loads ? H_IFRAME_LOADED : 0);
    return loads;
}
bool os64_html_iframe_birth_owed(const os64_html_node_t *node)
{
    return node && d_iframe(node) && (*h_word(node) & H_IFRAME_BIRTH);
}
bool os64_html_iframe_birth_take(const os64_html_node_t *node)
{
    return node && d_iframe(node) && (*h_word(node) & H_IFRAME_BIRTH) && iframe_birth_settle((HNode *)node);
}
bool os64_html_iframe_born(const os64_html_node_t *node)
{
    return node && d_iframe(node) && (*h_word(node) & H_IFRAME_BORN);
}
bool os64_html_iframe_birth_loaded(const os64_html_node_t *node)
{
    return node && d_iframe(node) && (*h_word(node) & H_IFRAME_LOADED);
}
void os64_html_iframe_births_drop(os64_html_document_t *doc)
{
    if (!doc || !((HDoc *)doc)->iframes)
        return;
    HNode *root = &((HDoc *)doc)->root;
    for (HNode *at = root; at; at = (HNode *)os64_html_shadow_including_next(root, at))
        if (d_iframe(at) && (*h_word(at) & H_IFRAME_BIRTH))
            (void)iframe_birth_settle(at);
}
void h_detach(HDoc *d, HNode *n)
{
    if (!n->parent)
        return;
    if (iframe_placement(d_node_document_owner(n), d_node_document_owner(n), n))
        iframe_births_end(n);
    /* The ranges first: a boundary leaving the subtree moves its hold while
     * the subtree is still counted in its unit, so h_unlink's accounting
     * moves the holds that remain, not one already gone. */
    if (d->ranges)
        d_ranges_unlinking(d, n);
    h_unlink(d, n);
}
/* `n` unlinked with no range step: for a node no live range can name —
 * collection frees only a unit with no holds, and a range holds both its
 * boundary nodes, so no boundary is in it or at its parent. */
void h_unlink(HDoc *d, HNode *n)
{
    if (!n->parent)
        return;
    d_unlinking(d, n);
    if (n->prev)
        n->prev->next = n->next;
    else
        n->parent->first_child = n->next;
    if (n->next)
        n->next->prev = n->prev;
    else
        n->parent->last_child = n->prev;
    n->parent = n->prev = n->next = NULL;
}
/* DOM's insert (§ 4.2.3): the live ranges move by `before`'s index in the
 * tree as it stands, the node still where it was (step 5), and only then is
 * the node taken out of its old parent (adopt, step 7.1). A node moved
 * earlier among its own siblings is where the order shows. */
void h_attach(HDoc *d, HNode *parent, HNode *before, HNode *n)
{
    if (d->ranges)
        d_ranges_linking(d, parent, before);
    h_detach(d, n);
    h_link(d, parent, before, n);
}
/* `n`, which has no parent, linked under `parent` before `before`, with no
 * range step: the caller ran it. */
void h_link(HDoc *d, HNode *parent, HNode *before, HNode *n)
{
    HNode *document = parent == &d->root && d->node_document ? d->node_document
                        : (HNode *)os64_html_node_document(parent);
    bool frames = iframe_placement(d_node_document_owner(parent), d_node_document_owner(n), n);
    if (h_meta(n)->document != document) {
        /* A node of another member reaches this tree through the verbs,
         * which adopt it first and record the departure there (d_left),
         * unless it is a lone node no pin could have read (dom.c,
         * may_be_borrowed). A link that changes a node's member here would
         * leave that member's pins holding none of it, so it ends the
         * program. */
        HDoc *left = d_node_document_owner(n);
        d_document_walk(n, document);
        if (left != d_node_document_owner(n))
            d_fatal("libhtml: a link changed a node's member without adopting it\n");
    }
    h_meta(n)->flags |= H_NODE_LINKED;
    d_linking(d, parent, n);
    n->parent = parent;
    n->next = before;
    n->prev = before ? before->prev : parent->last_child;
    if (n->prev)
        n->prev->next = n;
    else
        parent->first_child = n;
    if (before)
        before->prev = n;
    else
        parent->last_child = n;
    if (frames)
        iframe_addressed_decide(n);
}
os64_html_tag_t os64_html_tag_from_name(const char *name)
{
    for (size_t i = 1; i < H_ARRAY(tag_names); i++)
        if (h_eq(name, tag_names[i]))
            return (os64_html_tag_t)i;
    return OS64_HTML_TAG_UNKNOWN;
}
const char *os64_html_tag_name(os64_html_tag_t tag)
{
    return (unsigned)tag < H_ARRAY(tag_names) && tag != OS64_HTML_TAG_UNKNOWN ? tag_names[tag]
                                                                              : NULL;
}
const HAttr *os64_html_attr(const HNode *e, const char *name)
{
    if (e && e->kind == OS64_HTML_ELEMENT)
        for (const HAttr *a = e->attrs; a; a = a->next)
            if (h_eq(a->name, name))
                return a;
    return NULL;
}
const char *h_local_name(const char *name, const char *ns)
{
    if (ns && name)
        for (const char *c = name; *c; c++)
            if (*c == ':')
                return c + 1;
    return name;
}
const HAttr *os64_html_attr_ns(const HNode *e, const char *ns, const char *local)
{
    if (e && e->kind == OS64_HTML_ELEMENT && local)
        for (const HAttr *a = e->attrs; a; a = a->next)
            if (h_eq(a->ns, ns) && h_eq(h_local_name(a->name, a->ns), local))
                return a;
    return NULL;
}
const char *os64_html_status_name(int64_t s)
{
    switch (s) {
    case OS64_HTML_OK:
        return "OS64_HTML_OK";
    case OS64_HTML_SCRIPT:
        return "OS64_HTML_SCRIPT";
    case OS64_HTML_TOO_LARGE:
        return "OS64_HTML_TOO_LARGE";
    case OS64_HTML_ARENA_EXHAUSTED:
        return "OS64_HTML_ARENA_EXHAUSTED";
    case OS64_HTML_NO_MEMORY:
        return "OS64_HTML_NO_MEMORY";
    case OS64_HTML_TOO_DEEP:
        return "OS64_HTML_TOO_DEEP";
    case OS64_HTML_WORK_EXHAUSTED:
        return "OS64_HTML_WORK_EXHAUSTED";
    case OS64_HTML_HIERARCHY:
        return "OS64_HTML_HIERARCHY";
    case OS64_HTML_NOT_FOUND:
        return "OS64_HTML_NOT_FOUND";
    case OS64_HTML_BAD_TEXT:
        return "OS64_HTML_BAD_TEXT";
    case OS64_HTML_ROOT_REQUIRED:
        return "OS64_HTML_ROOT_REQUIRED";
    case OS64_HTML_BAD_ARGUMENT:
        return "OS64_HTML_BAD_ARGUMENT";
    case OS64_HTML_NOT_SUPPORTED:
        return "OS64_HTML_NOT_SUPPORTED";
    case OS64_HTML_INVALID_NODE_TYPE:
        return "OS64_HTML_INVALID_NODE_TYPE";
    case OS64_HTML_INDEX_SIZE:
        return "OS64_HTML_INDEX_SIZE";
    default:
        return "OS64_HTML_UNKNOWN_STATUS";
    }
}
void os64_html_document_free(os64_html_document_t *doc)
{
    if (!doc)
        return;
    HDoc *d = (HDoc *)doc;
    if (d->group)
        fatal("libhtml: group owns this document\n");
    if (d->readers)
        fatal("libhtml: a document was freed while change readers still owned it\n");
    if (d->held)
        fatal("libhtml: a document was freed while nodes were still held\n");
    if (d->writers)
        fatal("libhtml: a document was freed while a second parser of its arena was open\n");
    for (size_t i = 0; i < H_PINS; i++)
        if (d->pins[i])
            fatal("libhtml: a document was freed while a snapshot still had it pinned\n");
    while (d->retired)
        retired_free(d, d->retired);
    while (d->blocks)
        h_free(d, d->blocks + 1);
    if (d->charge_group) d->charge_group->bytes -= sizeof(*d);
    os64_free(d);
}
void os64_html_parser_destroy(os64_html_parser_t *p)
{
    if (!p)
        return;
    /* A second parser owns no arena: destroying it is abandoning it. */
    if (p->second) {
        os64_html_parser_abandon(p);
        return;
    }
    os64_free(p->hold);     /* the heap's, so the ledger below does not free it */
    os64_free(p->written);
    os64_html_document_free(&p->d->pub);
}

os64_html_options_t os64_html_options_default(void)
{
    /* Defaults leave corpus headroom while bounding arena growth and charged
     * parser work. Refusal tests use smaller explicit limits
     * (tools/test_html_driver.c); measured costs are recorded in LIBHTML.md. */
    return (os64_html_options_t){NULL, 8u * 1024u * 1024u, 64u * 1024u * 1024u, 512, 100000000,
                                 false, NULL, false, NULL};
}
/* Where HDoc.id comes from: a count of the documents the program has begun.
 * It does not come round. A mark given out twice could sit on two live
 * documents at once, each taking the other's nodes for its own, so when the
 * count is spent the answer is zero and no further document is made.
 * Documents are made on more than one thread, so it is advanced atomically. */
uint32_t h_document_serial;
static uint32_t document_mark(void)
{
    uint32_t seen = __atomic_load_n(&h_document_serial, __ATOMIC_RELAXED);
    do {
        if (seen == UINT32_MAX)
            return 0;
    } while (!__atomic_compare_exchange_n(&h_document_serial, &seen, seen + 1, true, __ATOMIC_RELAXED,
                                          __ATOMIC_RELAXED));
    return seen + 1;
}
HDoc *d_xml_document_new(size_t budget, size_t depth, int64_t *why)
{
    if (budget < sizeof(HDoc)) {
        *why = OS64_HTML_ARENA_EXHAUSTED;
        return NULL;
    }
    HDoc *d = os64_calloc(1, sizeof(*d));
    if (!d) {
        *why = OS64_HTML_NO_MEMORY;
        return NULL;
    }
    d->budget = budget;
    d->version = 1;
    d_versions_moved();
    d->max_depth = depth;
    d->pub.is_xml = true;
    d->pub.arena_bytes = d->pub.peak_arena_bytes = sizeof(*d);
    d->id = document_mark();
    if (!d->id) {
        *why = OS64_HTML_NO_MEMORY;
        os64_html_document_free(&d->pub);
        return NULL;
    }
    d->root.kind = OS64_HTML_DOCUMENT;
    d->root.document_id = d->id;
    d->pub.document = &d->root;
    d->pub.node_count = 1;
    d_node_register(d, &d->root, H_NODE_EMBEDDED);
    return d;
}
const os64_html_node_t *os64_html_document_element(const os64_html_document_t *doc)
{
    for (const HNode *n = doc && doc->document ? doc->document->first_child : NULL; n; n = n->next)
        if (n->kind == OS64_HTML_ELEMENT)
            return n;
    return NULL;
}
const char *os64_html_namespace_uri(const os64_html_node_t *node)
{
    if (!node || node->kind != OS64_HTML_ELEMENT)
        return NULL;
    switch (node->ns) {
    case OS64_HTML_NS_HTML:
        return "http://www.w3.org/1999/xhtml";
    case OS64_HTML_NS_SVG:
        return "http://www.w3.org/2000/svg";
    case OS64_HTML_NS_MATHML:
        return "http://www.w3.org/1998/Math/MathML";
    case OS64_HTML_NS_OTHER:
        return node->namespace_uri;
    case OS64_HTML_NS_NONE:
        return NULL;
    }
    return NULL;
}
/* THE PAGE PARSER'S OPTIONS, one door for a parser of a document of its
 * own and an arrival's: every field of `asked` but the four limits, which
 * stay `p`'s own (a page parser's are its document's, an arrival's its
 * arena's), and the charset label copied into the parser's buffer. A field
 * os64_html_options_t gains therefore reaches both without a line here.
 * false on no memory, with p->opt.charset NULL. */
static bool parser_options(os64_html_parser_t *p, const os64_html_options_t *asked)
{
    const os64_html_options_t limits = p->opt;
    p->opt = *asked;
    p->opt.max_bytes = limits.max_bytes;
    p->opt.max_work = limits.max_work;
    p->opt.max_depth = limits.max_depth;
    p->opt.max_arena_bytes = limits.max_arena_bytes;
    p->declarative = asked->declarative;
    p->opt.charset = NULL;
    if (asked->charset && !h_buf_bytes(p, &p->charset_label, asked->charset, h_len(asked->charset)))
        return false;
    p->opt.charset = asked->charset ? p->charset_label.s : NULL;
    return true;
}
os64_html_parser_t *os64_html_parser_new(const os64_html_options_t *options)
{
    os64_html_options_t opt = options ? *options : os64_html_options_default();
    if (opt.max_arena_bytes < sizeof(HDoc))
        return NULL;
    HDoc *d = os64_calloc(1, sizeof(*d));
    if (!d)
        return NULL;
    d->budget = opt.max_arena_bytes;
    d->version = 1;
    d_versions_moved();
    d->max_depth = opt.max_depth;
    d->max_bytes = opt.max_bytes;
    d->max_work = opt.max_work;
    d->srcdoc = opt.srcdoc;
    d->pub.arena_bytes = d->pub.peak_arena_bytes = sizeof(*d);
    os64_html_parser_t bootstrap = {0};
    bootstrap.d = d;
    bootstrap.status = &d->pub;
    os64_html_parser_t *p = h_alloc(&bootstrap, sizeof(*p));
    d->id = p ? document_mark() : 0;
    if (!d->id) {
        os64_html_document_free(&d->pub);
        return NULL;
    }
    p->d = d;
    p->status = &d->pub;
    p->root = &d->root;
    p->html = &d->html;
    p->opt = opt; // its limits; the rest is parser_options', below
    p->frameset_ok = true;
    p->utf16_byte = -1;
    d->root.kind = OS64_HTML_DOCUMENT;
    d->html.kind = OS64_HTML_ELEMENT;
    d->html.name = "html";
    d->html.tag = OS64_HTML_TAG_HTML;
    d->root.document_id = d->html.document_id = d->id;
    d->pub.document = &d->root;
    d->pub.html = &d->html;
    d->pub.node_count = 2;
    d_node_register(d, &d->root, H_NODE_EMBEDDED);
    d_node_register(d, &d->html, H_NODE_EMBEDDED);
    d->parser = p;
    d_ref(d, &d->root, true, true);
    d_ref(d, &d->html, true, true);
    if (!parser_options(p, &opt)) {
        os64_html_document_free(&d->pub);
        return NULL;
    }
    return p;
}
static os64_html_document_t *release(os64_html_parser_t *p);
/* A SECOND PARSER: one that builds `document`, a DOCUMENT node of `d`'s
 * arena, in place: a document of its own, an arrival's new one, or for a
 * reopen the arena's current document, which may be the embedded one. Its
 * status block is its own (see `status` in internal.h), its caps are the
 * arena's own parser's, and its html element is a new one, made here for
 * `document`; the embedded html is the arena's parser's. The caller sets
 * what the kind of parser adds (a document of its own's `made`, an
 * arrival's encoding and scripting, a reopen's `reopen`). NULL with `*why`
 * set on no memory, and nothing kept. */
static os64_html_parser_t *second_parser(HDoc *d, HNode *document, int64_t *why)
{
    os64_html_parser_t *p = d_alloc(d, sizeof(*p), why);
    os64_html_document_t *block = p ? d_alloc(d, sizeof(*block), why) : NULL;
    HNode *html = block ? d_node_new(d, OS64_HTML_ELEMENT, why) : NULL;
    if (!html) {
        if (block)
            h_free(d, block);
        if (p)
            h_free(d, p);
        return NULL;
    }
    html->name = "html";
    html->ns = OS64_HTML_NS_HTML;
    html->tag = OS64_HTML_TAG_HTML;
    h_meta(html)->document = document;
    p->d = d;
    p->status = block;
    p->root = document;
    p->html = html;
    p->second = true;
    p->opt = os64_html_options_default();
    p->opt.max_bytes = d->max_bytes;
    p->opt.max_work = d->max_work;
    p->opt.max_depth = d->max_depth;
    p->opt.max_arena_bytes = d->budget;
    p->frameset_ok = true;
    p->utf16_byte = -1;
    d_ref(d, p->root, true, true);
    d_ref(d, p->html, true, true);
    d->writers++;
    return p;
}
/* A DOCUMENT OF ITS OWN, WRITTEN (HTML § 8.4, a script-created parser):
 * a second parser that builds in place, in the arena that owns `document`,
 * so that an element a verb moves out of it (into the page) goes on
 * receiving what later appends add, as browsers do. It starts as a
 * fragment parser does (UTF-8, no sniff, a late meta inert), and its
 * scripting is off, so it never stops. */
os64_html_parser_t *os64_html_parser_for_document(os64_html_document_t *doc, os64_html_node_t *document,
                                                  uint8_t created_binding, int64_t *status)
{
    HDoc *d = (HDoc *)doc;
    int64_t why = OS64_HTML_OK;
    if (!d || !document || document->kind != OS64_HTML_DOCUMENT || document == d->pub.document ||
        !os64_html_owns_node(doc, document) || d->pub.is_xml || document->xml_document) {
        if (status)
            *status = OS64_HTML_BAD_ARGUMENT;
        return NULL;
    }
    os64_html_parser_t *p = second_parser(d, (HNode *)document, &why);
    if (p) {
        p->made = true;
        p->created_binding = created_binding;
        /* Zero encoding is the decoder's UTF-8 state, without a sniff/BOM pass. */
        p->started = p->straight = true;
    }
    if (status)
        *status = why;
    return p;
}
/* The same parser with "allow declarative shadow roots": the policy is the
 * page parser's field, so a made document's templates take the same path
 * a navigation's do. */
os64_html_parser_t *os64_html_parser_for_document_declarative(os64_html_document_t *doc, os64_html_node_t *document,
                                                              uint8_t created_binding,
                                                              const os64_html_declarative_t *declarative,
                                                              int64_t *status)
{
    os64_html_parser_t *p = os64_html_parser_for_document(doc, document, created_binding, status);
    if (p)
        p->opt.declarative = p->declarative = declarative;
    return p;
}
/* AN ARRIVAL: a second parser with the page parser's behaviour, for a
 * document that comes to a window whose arena already holds one. It makes
 * its document node here, so no caller can hand it one already used, and
 * its options are `options`', through the page parser's door
 * (parser_options); its limits are the arena's. One at a time, and only
 * once the arena's own
 * parse is over: the promote makes it the arena's parser. */
os64_html_parser_t *os64_html_parser_for_arrival(os64_html_document_t *doc, const os64_html_options_t *options,
                                                 int64_t *status)
{
    HDoc *d = (HDoc *)doc;
    int64_t why = OS64_HTML_OK;
    if (!d || d->pub.is_xml || d->node_document || d->parser || d->arrival) {
        if (status)
            *status = OS64_HTML_BAD_ARGUMENT;
        return NULL;
    }
    os64_html_options_t asked = options ? *options : os64_html_options_default();
    HNode *document = d_node_new(d, OS64_HTML_DOCUMENT, &why);
    os64_html_parser_t *p = document ? second_parser(d, document, &why) : NULL;
    if (p && !parser_options(p, &asked)) {
        why = p->status->refusal ? p->status->refusal : OS64_HTML_NO_MEMORY;
        release(p);
        p = NULL;
        document = NULL;
    }
    if (!p) {
        if (document)
            d_detached(d, document);
        d_collect(d);
        if (status)
            *status = why;
        return NULL;
    }
    d->arrival = p;
    if (status)
        *status = OS64_HTML_OK;
    return p;
}
/* A REOPEN: the arrival's twin for document.open() on a window's document,
 * which builds the arena's CURRENT document again rather than a new one,
 * so the Document node (and its script wrapper) stays. Its input is text,
 * as a made document's is: UTF-8, appended, no sniff. It may be made while
 * the arena's own parser is open, so a host can make it before it ends
 * the parse it replaces; the promote waits for that parser to be gone.
 * Construction links nothing: the html element it makes stays unlinked
 * until the parse after the promote needs it. */
os64_html_parser_t *os64_html_parser_for_reopen(os64_html_document_t *doc, const os64_html_options_t *options,
                                                int64_t *status)
{
    HDoc *d = (HDoc *)doc;
    int64_t why = OS64_HTML_OK;
    if (!d || d->pub.is_xml || d->node_document || d->arrival) {
        if (status)
            *status = OS64_HTML_BAD_ARGUMENT;
        return NULL;
    }
    os64_html_options_t asked = options ? *options : os64_html_options_default();
    os64_html_parser_t *p = second_parser(d, d->pub.document, &why);
    if (!p) {
        if (status)
            *status = why;
        return NULL;
    }
    p->reopen = true;
    /* Zero encoding is the decoder's UTF-8 state, without a sniff/BOM pass.
     * So no encoding is ever chosen here, and the options that choose one
     * (charset, inherited_charset) are not taken: only the two that act on
     * text already decoded. Whether it is an iframe srcdoc document is the
     * document's, whoever opens it. */
    p->started = true;
    p->opt.scripting = asked.scripting;
    p->opt.declarative = p->declarative = asked.declarative;
    p->opt.srcdoc = d->srcdoc;
    d->arrival = p;
    if (status)
        *status = OS64_HTML_OK;
    return p;
}
const os64_html_document_t *os64_html_parser_status(const os64_html_parser_t *p)
{
    return p ? p->status : NULL;
}
/* ── The parse, call by call ─────────────────────────────────────────────
 *
 * Bytes reach the decoder in the order they were fed, from three places: the
 * sniff window (`prescan`) once the encoding is chosen, then the hold, then
 * the caller's own buffer, which is read where it lies when nothing is
 * waiting ahead of it. A parse stopped at a script takes no byte further:
 * what is fed meanwhile joins the hold. Text a script writes is read ahead of
 * all three: the standard inserts it just before the next input character,
 * and a script may run while the window is still being replayed. */
/* The document's version moves once in each call of the parser that parses
 * anything, and before the first thing it parses: whatever was built or
 * pinned between two calls is then older than every block this call makes
 * and every block it retires (DOM.md, the mutation core). It is said by
 * whoever is about to hand the decoder a byte, and not by the decoder, which
 * would say it a byte at a time. */
void h_moving(os64_html_parser_t *p)
{
    if (!p->moved) {
        p->moved = true;
        d_version_advance(p->d);
    }
}
static void hold_free(os64_html_parser_t *p)
{
    os64_free(p->hold);
    p->hold = NULL;
    p->hold_len = p->hold_cap = p->hold_at = 0;
}
static void written_free(os64_html_parser_t *p)
{
    os64_free(p->written);
    p->written = NULL;
    p->written_len = p->written_cap = p->written_at = p->insertion = 0;
}
/* The next character of the written text, which was checked as UTF-8 when it
 * was written. */
static uint32_t written_next(os64_html_parser_t *p)
{
    const unsigned char *u = (const unsigned char *)p->written + p->written_at;
    unsigned n = u[0] < 0x80 ? 1 : u[0] < 0xe0 ? 2 : u[0] < 0xf0 ? 3 : 4;
    uint32_t cp = n == 1 ? u[0] : u[0] & (0x7fu >> n);
    for (unsigned i = 1; i < n; i++)
        cp = cp << 6 | (u[i] & 0x3fu);
    p->written_at += n;
    return cp;
}
/* Stopped: at a script, and not the one whose writes are being parsed. */
static bool stopped(const os64_html_parser_t *p)
{
    return p->script && p->script != p->running;
}
static bool refuse_foreign(os64_html_parser_t *p);
void h_pump(os64_html_parser_t *p)
{
    if (!p->started)
        return;
    /* While a script runs, what it wrote is read as far as where it writes
     * next, and nothing behind that point: the rest of the input follows
     * whatever it writes after. */
    size_t written_end = p->running ? p->insertion : p->written_len;
    bool waiting = p->written_at < written_end ||
                   (!p->running && (p->parsed < p->prescan_len || p->hold_at < p->hold_len));
    /* What waits may have waited behind a script that adopted an element
     * the parse links under into another arena: it is not parsed there. */
    if (!p->status->refusal && !stopped(p) && waiting && !refuse_foreign(p))
        h_moving(p);
    while (!p->status->refusal && !stopped(p)) {
        if (p->written_at < written_end) {
            /* A script's written text has no byte offset of its own: a
             * diagnostic gets the input's position at the point it went in.
             * A document of its own's input, and a reopen's, is all
             * written text, so its position is the character's own in that
             * text: the bytes written so far less those not yet read. */
            p->offset = p->made || p->reopen ? p->status->input_bytes - (p->written_len - p->written_at)
                                             : p->parsed;
            h_codepoint(p, written_next(p));
        } else if (p->running)
            break;
        else if (p->parsed < p->prescan_len) {
            size_t at = p->parsed++;
            h_decode(p, p->prescan[at], at);
        } else if (p->hold_at < p->hold_len)
            h_decode(p, p->hold[p->hold_at++], p->parsed++);
        else
            break;
    }
    /* A document of its own, or a reopened one, is written to many times a
     * second by a page that streams: its buffer keeps its capacity, so a
     * write allocates nothing once the buffer has grown to the largest one. */
    if (p->written_at == p->written_len) {
        if (p->made || p->reopen)
            p->written_len = p->written_at = p->insertion = 0;
        else
            written_free(p);
    }
    if (p->hold_at == p->hold_len)
        hold_free(p);
}
/* Keep `n` bytes for later. False, and the parse refused, when the heap has
 * no room. */
static bool hold_bytes(os64_html_parser_t *p, const unsigned char *s, size_t n)
{
    if (n > p->hold_cap - p->hold_len) {
        size_t cap = p->hold_cap ? p->hold_cap : 4096;
        while (cap - p->hold_len < n)
            cap = cap > SIZE_MAX / 2 ? SIZE_MAX : cap * 2;
        unsigned char *grown = os64_malloc(cap);
        if (!grown) {
            h_refuse(p, OS64_HTML_NO_MEMORY);
            return false;
        }
        for (size_t i = 0; i < p->hold_len; i++)
            grown[i] = p->hold[i];
        os64_free(p->hold);
        p->hold = grown;
        p->hold_cap = cap;
    }
    for (size_t i = 0; i < n; i++)
        p->hold[p->hold_len + i] = s[i];
    p->hold_len += n;
    return true;
}
/* `max_bytes` has cut the input, and the input ends at the cut. A fed cut
 * falls at the end of everything, so dropping the rest of the chunk is all
 * it takes; a written one falls at the insertion point, in the middle, so
 * what waited behind it (the written text after that point, the sniff
 * window's unreplayed rest, the hold) is past the end and is dropped too.
 * There is one end: the first cut makes it and nothing later moves it.
 * Whatever comes later, fed or written, is not taken: the limit is spent,
 * including the few bytes a character-boundary cut left unused. Script
 * stops before the cut still stop; they come before the end. */
static void end_at_cut(os64_html_parser_t *p)
{
    p->cut = true;
    if (p->running)
        p->written_len = p->insertion;
    if (p->prescan_len > p->parsed)
        p->prescan_len = p->parsed;
    hold_free(p);
}
/* Whether an element a document of its own's parser may link under next is
 * owned by another arena of the group: a verb adopted it into another
 * binding's document. The tree builder's links into another member
 * (tree.c, attach) are not proved for these parsers, whose birth document
 * and ledger differ from a page parser's (DEBTS.md), so the parse refuses
 * instead. What the tree
 * builder may link under, clone or tie a control to next is an open
 * element or an open template's contents (which a verb can adopt without
 * its template), the head or form element, an element in the formatting
 * list, or the html element; the document itself is never adopted. */
static bool foreign(const os64_html_parser_t *p)
{
    const os64_html_document_t *doc = &p->d->pub;
    if (!os64_html_owns_node(doc, p->html) || (p->head && !os64_html_owns_node(doc, p->head)) ||
        (p->form && !os64_html_owns_node(doc, p->form)))
        return true;
    for (size_t i = 0; i < p->stack.n; i++) {
        const HNode *open = p->stack.v[i];
        if (!os64_html_owns_node(doc, open) ||
            (open->template_contents && !os64_html_owns_node(doc, open->template_contents)))
            return true;
    }
    for (size_t i = 0; i < p->formatting.n; i++)
        if (p->formatting.v[i] && !os64_html_owns_node(doc, p->formatting.v[i]))
            return true;
    return false;
}
/* A document of its own's parser, or a reopen's, refused when `foreign`
 * says so, before it parses anything waiting or given; the answer is
 * whether the parse is refused, for that or for anything earlier. A script it stopped at may adopt such an element while
 * text waits behind the stop, and a verb may between two calls, so the
 * question is asked wherever text is about to be parsed (the pump, the
 * end) and by a verb before it takes any text, so a refused verb takes
 * none. The refusal ends the parse: what was parsed stays where it is,
 * and what waits is never parsed. */
static bool refuse_foreign(os64_html_parser_t *p)
{
    if (!p->status->refusal && (p->made || p->reopen) && foreign(p))
        h_refuse(p, OS64_HTML_NOT_SUPPORTED);
    return p->status->refusal != 0;
}
/* What a call answers. The end of the input, said by the host or met at
 * `max_bytes`, is acted on here, once nothing is waiting to be parsed: a
 * parse that is not stopped and not refused has parsed all it was given.
 * The end may still link (table text held back, open elements popped), so
 * for a document of its own or a reopened one it is refused as a pump is,
 * here, where every way of ending its input arrives. */
static int64_t settle(os64_html_parser_t *p)
{
    if (p->cut || p->ended)
        refuse_foreign(p);
    if ((p->cut || p->ended) && !p->status->refusal) {
        /* A document shorter than the sniff window is parsed here, and may
         * stop like any other. */
        if (!p->started)
            h_encoding_start(p);
        if (!p->script) {
            h_decode_finish(p);
            if (p->cut) {
                /* The end is parsed before the byte refusal is recorded, so a
                 * tag or character reference cut by the limit has prefix-EOF
                 * semantics. */
                p->status->truncated = true;
                h_refuse(p, OS64_HTML_TOO_LARGE);
            }
        }
    }
    return p->status->refusal ? p->status->refusal : p->script ? OS64_HTML_SCRIPT : OS64_HTML_OK;
}
int64_t os64_html_parser_feed(os64_html_parser_t *p, const void *bytes, size_t len)
{
    if (!p)
        return OS64_HTML_NO_MEMORY;
    if (p->status->refusal)
        return p->status->refusal;
    /* A document of its own, or a reopened one, takes text by append,
     * never bytes. */
    if (p->ended || p->made || p->reopen)
        return OS64_HTML_BAD_ARGUMENT;
    p->moved = false;
    const unsigned char *s = bytes;
    size_t left = p->cut ? 0 : p->opt.max_bytes - p->status->input_bytes;
    size_t take = len < left ? len : left;
    /* Past the sniff window and not stopped, the bytes are parsed as they
     * come. */
    if (take && p->started && !p->script)
        h_moving(p);
    for (size_t i = 0; i < take && !p->status->refusal;) {
        if (p->script) {
            if (hold_bytes(p, s + i, take - i))
                p->status->input_bytes += take - i;
            break;
        }
        p->status->input_bytes++;
        if (!p->started) {
            p->prescan[p->prescan_len++] = s[i++];
            if (p->prescan_len == sizeof(p->prescan))
                h_encoding_start(p);
        } else
            h_decode(p, s[i++], p->parsed++);
    }
    if (len > left)
        p->cut = true;
    return settle(p);
}
os64_html_node_t *os64_html_parser_script(const os64_html_parser_t *p)
{
    return p ? p->script : NULL;
}
os64_html_node_t *os64_html_parser_open_text(const os64_html_parser_t *p)
{
    return p != NULL && p->mode == M_TEXT && p->stack.n != 0 ? p->stack.v[p->stack.n - 1] : NULL;
}
bool os64_html_text_unfinished(const os64_html_node_t *node)
{
    const HDoc *d = node != NULL ? h_meta(node)->allocation_owner : NULL;
    return d != NULL && (os64_html_parser_open_text(d->parser) == node || os64_html_parser_open_text(d->arrival) == node);
}
static bool stopped_at(const os64_html_parser_t *p, const os64_html_node_t *node)
{
    return p != NULL && p->script == node && p->script_held;
}
bool os64_html_script_stopped(const os64_html_node_t *node)
{
    const HDoc *d = node != NULL ? h_meta(node)->allocation_owner : NULL;
    return d != NULL && (stopped_at(d->parser, node) || stopped_at(d->arrival, node));
}
static void take_from(os64_html_parser_t *p, const os64_html_node_t *node)
{
    if (p != NULL && p->script == node)
        p->script_held = false;
}
void os64_html_script_taken(const os64_html_node_t *node)
{
    HDoc *d = node != NULL ? h_meta(node)->allocation_owner : NULL;
    if (d == NULL)
        return;
    take_from(d->parser, node);
    take_from(d->arrival, node);
}
/* `n` bytes of a write, at the insertion point, which moves past them. False,
 * and the parse refused, when the heap has no room. */
static bool written_insert(os64_html_parser_t *p, const char *s, size_t n)
{
    if (n > p->written_cap - p->written_len) {
        size_t cap = p->written_cap ? p->written_cap : 256;
        while (cap - p->written_len < n)
            cap = cap > SIZE_MAX / 2 ? SIZE_MAX : cap * 2;
        char *grown = os64_malloc(cap);
        if (!grown) {
            h_refuse(p, OS64_HTML_NO_MEMORY);
            return false;
        }
        for (size_t i = 0; i < p->written_len; i++)
            grown[i] = p->written[i];
        os64_free(p->written);
        p->written = grown;
        p->written_cap = cap;
    }
    for (size_t i = p->written_len; i > p->insertion; i--)
        p->written[i - 1 + n] = p->written[i - 1];
    for (size_t i = 0; i < n; i++)
        p->written[p->insertion + i] = s[i];
    p->written_len += n;
    p->insertion += n;
    return true;
}
int64_t os64_html_parser_write(os64_html_parser_t *p, const char *utf8, size_t len)
{
    if (!p)
        return OS64_HTML_NO_MEMORY;
    if (p->status->refusal)
        return p->status->refusal;
    if (!p->script || (!utf8 && len))
        return OS64_HTML_BAD_ARGUMENT;
    if (!d_text_ok(utf8, len))
        return OS64_HTML_BAD_TEXT;
    /* Once the input is cut there is no room, and no second end either: a
     * later write is ignored whole, and what was taken before the cut stands,
     * script stops and all, wherever this writer's cursor happens to be. */
    if (!len || p->cut)
        return settle(p);
    if (refuse_foreign(p))
        return p->status->refusal;
    p->moved = false;
    /* The first write of a run: its text goes just before the next input
     * character, which is where the cursor is. */
    if (!p->running) {
        h_ref_set(p, &p->running, p->script);
        p->script_held = false;
        p->insertion = p->written_at;
    }
    /* Written bytes are input, and `max_bytes` bounds them as it bounds fed
     * ones: what fits is parsed, cut on a character, and the end of the input
     * is met where the cut falls (end_at_cut). */
    size_t left = p->opt.max_bytes - p->status->input_bytes;
    size_t take = len;
    if (take > left) {
        take = left;
        while (take && ((unsigned char)utf8[take] & 0xc0) == 0x80)
            take--;
    }
    if (take) {
        if (!written_insert(p, utf8, take))
            return p->status->refusal;
        p->status->input_bytes += take;
    }
    if (take < len)
        end_at_cut(p);
    h_pump(p);
    return settle(p);
}
int64_t os64_html_parser_pass(os64_html_parser_t *p)
{
    if (!p)
        return OS64_HTML_NO_MEMORY;
    if (p->status->refusal)
        return p->status->refusal;
    if (!p->running || p->script == p->running)
        return OS64_HTML_BAD_ARGUMENT;
    p->moved = false;
    h_ref_set(p, &p->script, p->running);
    p->script_held = false;
    h_pump(p);
    return settle(p);
}
int64_t os64_html_parser_append(os64_html_parser_t *p, const char *utf8, size_t len)
{
    if (!p)
        return OS64_HTML_NO_MEMORY;
    if ((!p->made && !p->reopen) || p->ended || (!utf8 && len))
        return OS64_HTML_BAD_ARGUMENT;
    /* A reopen appends only once it is the arena's parser: before the
     * promote its nodes would join the document the host is still
     * emptying. And never while a script it stopped at is running: that
     * script's writes go in at the insertion point (`write`), and an append
     * would move the point to the end. */
    if (p->reopen && (p->d->arrival == p || p->running))
        return OS64_HTML_BAD_ARGUMENT;
    if (p->status->refusal)
        return p->status->refusal;
    if (len && !d_text_ok(utf8, len))
        return OS64_HTML_BAD_TEXT;
    /* Past a cut, as for write: ignored whole. */
    if (p->cut || !len)
        return settle(p);
    if (refuse_foreign(p))
        return p->status->refusal;
    p->moved = false;
    /* `max_bytes` bounds the text as it bounds a page's written bytes: what
     * fits is parsed, cut on a character, and the end is met at the cut. All
     * the input is written, so it always goes in at the end. */
    size_t room = p->opt.max_bytes - p->status->input_bytes;
    size_t fit = len <= room ? len : room;
    while (fit < len && fit && ((unsigned char)utf8[fit] & 0xc0) == 0x80)
        fit--;
    if (fit) {
        p->insertion = p->written_len;
        if (!written_insert(p, utf8, fit))
            return p->status->refusal;
        p->status->input_bytes += fit;
    }
    if (fit != len)
        end_at_cut(p);
    h_pump(p);
    return settle(p);
}
int64_t os64_html_parser_resume(os64_html_parser_t *p)
{
    if (!p)
        return OS64_HTML_NO_MEMORY;
    if (p->status->refusal)
        return p->status->refusal;
    if (!p->script)
        return OS64_HTML_BAD_ARGUMENT;
    p->moved = false;
    /* The script that wrote is done. If what it wrote stopped the parse at a
     * script of its own, that one is the next stop, and nothing more is
     * parsed until it has run. */
    if (p->running) {
        bool found = p->script != p->running;
        h_ref_set(p, &p->running, NULL);
        if (found)
            return settle(p);
    }
    h_ref_set(p, &p->script, NULL);
    h_pump(p);
    return settle(p);
}
int64_t os64_html_parser_end(os64_html_parser_t *p)
{
    if (!p)
        return OS64_HTML_NO_MEMORY;
    if (p->status->refusal)
        return p->status->refusal;
    /* A document of its own ends at finish, and a reopen before its
     * promote has no input to end. */
    if (p->made || (p->reopen && p->d->arrival == p))
        return OS64_HTML_BAD_ARGUMENT;
    p->moved = false;
    p->ended = true;
    return settle(p);
}
os64_html_document_t *os64_html_parser_document(os64_html_parser_t *p)
{
    return p ? &p->d->pub : NULL;
}
/* The parse is over and the document is the caller's. Scratch has the same
 * ownership ledger as nodes; freeing these buffers at transfer leaves node
 * strings and attributes alive with the document. */
static os64_html_document_t *release(os64_html_parser_t *p)
{
    HDoc *d = p->d;
    /* The arena's parser (its own, or an arrival or a reopen the promote
     * made it) seats the html element it reserved. A second parser that is
     * not the arena's leaves the arena's document and its html where they
     * are: they were never this parser's. */
    bool arenas = d->parser == p;
    if (arenas)
        d_seat_html(d, p->root, p->html);
    /* A reopen released before its promote, from a document its host
     * emptied, leaves its html element there: the landmarks name it while
     * the document has no element (dom.c, reopening), and the arena's
     * document keeps one. */
    else if (p->reopen && d->pub.html == p->html)
        d_seat_html(d, p->root, p->html);
    /* Internal tree algorithms do not collect their transient nodes. The
     * transfer drops protection for parser references at a stable boundary. */
    h_nodes_trim(p, &p->stack, 0);
    h_nodes_trim(p, &p->formatting, 0);
    h_templates_free(p);
    h_ref_set(p, &p->head, NULL);
    h_ref_set(p, &p->form, NULL);
    h_ref_set(p, &p->script, NULL);
    h_ref_set(p, &p->running, NULL);
    d_ref(d, p->root, true, false);
    d_ref(d, p->html, true, false);
    /* A second parser's html element is linked when the parse first needs
     * it. One abandoned before that was seen by nobody, and goes with the
     * rest of what the parser held; one a verb has removed is already the
     * collector's. So is an arrival's document, abandoned before its
     * promote: it never became the arena's, and a host keeps nothing an
     * arrival parses before its promote (html.h). A reopen's document is
     * the arena's own, live whether or not the promote came: never this
     * parser's to give back. */
    if (!arenas && !p->html->parent && !(h_meta(p->html)->flags & H_NODE_PENDING))
        d_detached(d, p->html);
    if (!arenas && !p->made && !p->reopen && !(h_meta(p->root)->flags & H_NODE_PENDING))
        d_detached(d, p->root);
    if (!arenas) {
        /* The mode outlives the status, which goes with the parser: the
         * end it parsed may have set it. */
        if (p->made)
            ((HNode *)p->root)->quirks = (uint8_t)p->status->quirks;
        d->writers--;
        h_free(d, p->status);
        if (d->arrival == p)
            d->arrival = NULL;
    } else
        d->parser = NULL;
    d_collect(d);
    HBuf *buffers[] = {&p->token.name, &p->token.data,   &p->token.public_id, &p->token.system_id,
                       &p->attr_name,  &p->attr_value,   &p->temporary,       &p->last_start,
                       &p->table_text, &p->charset_label};
    for (size_t i = 0; i < H_ARRAY(buffers); i++)
        h_free(d, buffers[i]->s);
    hold_free(p);
    written_free(p);
    h_free(d, p->stack.v);
    h_free(d, p->formatting.v);
    h_free(d, p->templates);
    h_free(d, p);
    return &d->pub;
}
os64_html_document_t *os64_html_parser_finish(os64_html_parser_t *p)
{
    if (!p)
        return NULL;
    /* A reopen not yet promoted parses nothing: its nodes would join the
     * document its host is still emptying. Its finish is its abandon. */
    if (p->reopen && p->d->arrival == p)
        return release(p);
    /* The input has ended and finish does not stop: what is written and what
     * is held are parsed straight through, a script in them included. */
    p->moved = false;
    p->ended = p->straight = true;
    h_ref_set(p, &p->script, NULL);
    h_ref_set(p, &p->running, NULL);
    h_pump(p);
    settle(p);
    return release(p);
}
os64_html_document_t *os64_html_parser_abandon(os64_html_parser_t *p)
{
    return p ? release(p) : NULL;
}

#include "retention.inc"
