#include "scripts.h"
#include "bytecode.h"
#include "fetch_job.h"
#include "script_job.h"
#include "modules.h"
#include "importmap.h"
#include "ticker.h"
#include "page/page.h"
#include "os64/js_engine.h"
#include "os64/date.h"
#include "os64/fmt.h"
#include "os64/mem.h"
#include "os64/proc.h"
#include "os64/str.h"
#include "os64/io.h"
#include "tls/tls.h"
#include "way/csp.h"
#include "way/sandbox.h"

/* Read on the window owner thread, including after a page owner is freed. */
static size_t teardown_leaks;

size_t yonder_scripts_teardown_leaks(void) { return teardown_leaks; }

// A page's scripts, at most: a page with more is refused the rest.
#define SCRIPT_COUNT_MAX 4096

typedef enum {
    MODE_BLOCKING,      // parser-inserted, neither defer nor async: the parse waits
    MODE_DEFER,         // parser-inserted `defer src`: after the parse, in order
    MODE_ASYNC,         // `async src`, or a connected `src`: as it lands
    // A connected inline script the ring runs: an import map, or a classic
    // script refused (too long) and failed in its turn, since a refusal
    // cannot be reported inside the verb (connected).
    MODE_INLINE,
    MODE_INSIDE,        // a connected classic inline script libdom runs inside the verb: never queued
    MODE_ADDRESS        // a `javascript:` link's code: ready at once, no node
} Mode;

typedef enum { STATE_FETCHING, STATE_READY, STATE_FAILED, STATE_DONE } State;

typedef struct {
    const os64_html_node_t *node;   // held; NULL for MODE_ADDRESS
    Mode mode;
    State state;
    uint64_t job;                   // while FETCHING
    char *source;
    size_t length;
    // A script changed while its parser read it, in a document whose policy
    // asks about a script's text: judged when its turn comes, before it runs.
    bool asks;
    // A `src` script whose body the cache holds: its compiled form, when
    // one was kept for this text, and where a compile's is kept. Freed
    // with the source.
    yonder_bytecode_t *bytecode;
    const char *why;                // FAILED: what the status line says instead
    char name[OS64_JS_SOURCE_NAME_CAP];
    // A `src` script's whole address, which `name` (the engine's source
    // name) may be too short to hold; NULL for an inline script. Freed with
    // the host. The address asked for until the fetch answers, then the
    // response's, after its redirects (yonder_scripts_fetched): where the
    // script came from is what HTML names it by, and mutes it by when its
    // element asked for it without CORS.
    char *address;
    // What its element said when it was prepared of how it and what it
    // imports are asked for (HTML's script fetch options), which its errors
    // are judged by when it runs, whatever the element says by then.
    os64_dom_script_options_t options;
    // HTML's "from an external file": prepared with a `src` attribute,
    // fetchable or not. Such a script fires `load` at its element after it
    // ran, and `error` when it failed (script_event).
    bool external;
    // A module script (modules.h): its graph's entry in its document's map,
    // FETCHING until the whole graph is compiled. A module is never
    // MODE_BLOCKING nor MODE_INLINE: HTML defers a parser-inserted one and
    // runs every other when its graph is ready.
    bool module;
    int32_t entry;
    // An import map script (importmap.h): MODE_BLOCKING when the parser
    // met it, so it registers before the parse goes on, as HTML executes
    // one at once; MODE_INLINE when a script connected it. `base` is the
    // document's base URL when it was prepared, which its addresses are
    // normalized against; freed with the host.
    bool importmap;
    char *base;
    // HTML is done with it when it is prepared: an import map registers
    // there, and a `src` that is no address has its `error` queued there.
    // Its turn here comes later, and is had whatever document its element
    // belongs to by then (run_item).
    bool settled;
    // MODE_INSIDE, while libdom runs it: when connected answered RUN, and
    // the item opened before it (Scripts.inside_top), or -1. `written`: a
    // script a written parse stopped at (Scripts.written_inside), which
    // has the insertion point while it runs, `writing_before` the host's
    // `writing` to put back after.
    int64_t began;
    int32_t inside_below;
    bool written, writing_before;
    // MODE_ADDRESS asked by a frame's navigation (yonder_scripts_address_string):
    // its completion value is kept when it is a string and handed to the
    // host (options.address_string) once it has run.
    bool string_wanted;
} Item;

// A sheet's `load` or `error`, owed to its element (yonder_scripts_owe).
typedef struct {
    const os64_html_node_t *node;
    bool failed;
    bool (*valid)(void *);
    void *ctx;
} Owed;

// The trees standing that may read a binding's script effects, each with
// the generation it was laid out at (os64_dom_effects_mark); `pinned` when
// one could not be kept here, and then nothing buried is freed while the
// binding lives, nor the binding itself once its page goes.
typedef struct {
    struct { const void *tree; uint64_t mark; } trees[16];
    bool pinned;
} TreeMarks;

struct yonder_scripts {
    os64_html_document_t *doc;
    os64_page_state_t *state;
    yonder_scripts_options_t options;
    // The retired runtime's heap high-water mark, read as it went
    // (yonder_scripts_heap_peak answers a live runtime's own).
    size_t heap_peak;
    char url[OS64_DOM_URL_MAX];
    // The address did not fit `url`, which holds its start: set wherever
    // `url` is copied, read by yonder_scripts_referrer.
    bool url_cut;
    // The entry state the session moved the document to before its
    // binding was made (yonder_scripts_history_moved), handed to the
    // binding when ensure_runtime makes it. JSON, owned; NULL for none.
    char *entry_state;
    os64_js_runtime_t *runtime;
    uint64_t measured_runtime;
    os64_dom_t *dom;
    // The page's blob URL store (BLOB_URLS.md), handed to every binding the
    // page makes and to the doors that take its entries; NULL when there
    // was no memory for it, and URL.createObjectURL then refuses. How many
    // of its refusals at the bound the record has a line for.
    os64_dom_blob_store_t *blobs;
    size_t blob_refused_said;
    // The origin its binding named and took blob URLs as
    // (os64_dom_blob_origin), kept when the binding goes (blob_as_keep), so
    // the doors that go on taking for the document ask as the same one.
    way_origin_t blob_as;
    bool blob_as_kept;
    // The layout counts a retired binding had, kept for the report that
    // asks after its task.
    const char *(*user_agent)(void *);
    void *user_agent_opaque;
    os64_dom_cookies_t cookies;
    os64_dom_geometry_stats_t last_geometry_stats;
    // How many refused responses the record has a line for (judged).
    uint64_t refused_said;
    // When the view's events were last asked for (yonder_scripts_view_step,
    // or a member's yonder_frame_view_step), on the now_ms clock: what
    // yonder_scripts_view_due measures against.
    uint64_t view_asked_ms;
    bool cleanup_yield;             // alternate cleanup with ordinary ready work
    bool dead;                      // a sticky outcome retired the runtime
    // The page is being left (yonder_scripts_leave), and the budget its
    // tasks have from then on (yonder_scripts_leave_limit); 0 before.
    bool leaving;
    uint64_t leave_ms;
    // A person's focus move is making the runtime (focus_move): the move
    // itself tells the new binding where the focus goes, so ensure_runtime
    // hands it nothing first.
    bool focus_moving;
    Item *items;
    uint32_t count, cap;
    int32_t blocking;               // the item the parse is stopped at, or -1
    // The newest MODE_INSIDE item libdom is running, or -1: runs nest (a
    // script run inside a verb connects another), so the open ones are a
    // stack through Item.inside_below, and script_ran closes its top.
    int32_t inside_top;
    // The item run_item is running, or -1: with the open MODE_INSIDE ones,
    // what the document open steps leave (reopen_release).
    int32_t running;
    // HTML's ignore-destructive-writes counter: scripts of this document
    // from an external file, or modules, being run (run_item). A write
    // from one of them with no insertion point is ignored (insertion).
    uint32_t destructive;
    // The script a written parse stopped at and the binding is about to
    // run inside the call that wrote it (reopen_verb): connected marks its
    // item `written`, so it has the insertion point and its record line
    // says so.
    const os64_html_node_t *written_inside;
    // READY items in the order they became ready (HTML runs an async
    // script "as soon as possible", which is the order it landed in).
    uint32_t *ready;
    uint32_t ready_head, ready_count;
    // Sheets' events the window owes their elements, fired from
    // `owed[owed_next]` up to `owed_count` in the order owed, each node held
    // until it is fired (LOAD_EVENTS.md § 3.2).
    Owed *owed;
    uint32_t owed_next, owed_count, owed_cap;
    uint32_t defer_next;            // the next `defer` item to consider, by index
    uint32_t inline_count;          // names an inline script: #inline-<n>
    uint32_t address_count;         // names a link's script: javascript:#inline-<n>
    uint32_t async_runs;            // MODE_ASYNC items run or failed (yonder_scripts_async_runs)
    uint32_t async_last;            // the last of them done before `load` began, its index + 1; 0 for none
    uint64_t async_last_us;         // when, on `timing`'s clock
    uint64_t tasks;
    // The blocking script is running: its document.write reaches the
    // parser. `written` is what the last task handed over, for the audit.
    bool writing;
    uint64_t written;
    // Which types the document's on<type> attributes name, at the tree
    // version it was last looked at: a page whose only script is a handler
    // attribute has no runtime until an event one of them names.
    uint64_t handlers_version;
    bool handlers_scanned;
    os64_dom_handler_mask_t handlers;
    // The document's placement stamp (os64_html_iframe_placed) when its
    // iframes' birth loads were last turned (yonder_scripts_births): one
    // that has not moved since has no iframe placed to look for.
    uint64_t births_placed;
    // HTML's sticky activation: a person's key, press or click has reached
    // this window, or a window whose notification reaches it
    // (activation_notify; yonder_scripts_activated).
    bool activated;
    // When the last of those arrived (yonder_now_us), for the transient
    // activation the Fullscreen API uses up and a navigation reads; -1 for
    // none since the last use in any window of the page.
    int64_t activated_us;
    // A root's: the person said No to a window it asked for
    // (yonder_scripts_say_no).
    bool said_no;
    // A root's: its navigation policy accepted an ask since the frames'
    // turn last took them (yonder_scripts_navigations_owed).
    bool navs_owed;
    // Whether the document holds a media element, as of the tree version
    // it was last looked at (media_in_document): a page with no script
    // gets its runtime for one.
    uint64_t media_version;
    bool media_scanned, media_found;
    char note[256];
    // The whole address of the script the last task ran, NULL when it was
    // an inline script, an event or a timer (yonder_scripts_task_address).
    const char *task_address;
    // The page's navigation timing, which its binding reads when asked.
    os64_dom_timing_t timing;
    // How long the last task's script took the engine to evaluate, in
    // microseconds; -1 when the last task evaluated none
    // (yonder_scripts_task_us). And whether what it evaluated was read
    // from the script's kept bytecode rather than compiled.
    int64_t task_us;
    bool task_from_bytecode;
    // The document's readiness, moved at the parse's end
    // (yonder_scripts_interactive) and by the dispatches this host makes
    // (os64_dom_readiness_after) whether or not a binding hears them yet:
    // a binding made late, at the first script after the page's load, is
    // made with it. And the options' referrer, the host's own copy.
    os64_dom_readiness_t readiness;
    char *referrer;
    // A member whose document inherits its creator's base (about:blank or
    // about:srcdoc), or was given one (Page.frame_base: an about:blank a
    // script asked for, the asker's document base at the ask; the document
    // of a javascript: address's string, that of the document it
    // replaced): that fallback base, a copy (yonder_frame_document_t.base),
    // which its scripts' addresses and its binding resolve against
    // (fallback_base); NULL for any other host, whose fallback base is its
    // own address, for a member whose document another's script reopened
    // (reopen_commit), whose base is its new address, and for an
    // inheriting member whose creator's base could not be read or kept,
    // which then resolves only absolute references.
    char *base;
    // A member whose document's cookies are its holder's
    // (yonder_frame_document_t.cookies_of_holder): the address its holder's
    // cookies are of, or the root's, a copy, which its
    // document.cookie is of (requester_address, member_asks_as); NULL for
    // any other host, whose cookies are its own address's, and for a member
    // whose document another's script reopened (reopen_commit), whose
    // cookies are its new address's.
    char *requester;
    // The document's module map when the Modern Web surface is on, its
    // realm's loader (modules.h): a root's made with its runtime, a
    // member's when its binding is bound (member_bound). `modules_page` is
    // what every map of the page holds together, a root's own, lent to its
    // members' maps until each is dropped (children_end drops them all
    // before the engine goes).
    yonder_modules_t *modules;
    yonder_modules_page_t modules_page;
    // A binding retired while the page's trees may still read its script
    // effects (os64_dom_effects_held): drained, its engine gone, and kept
    // until the scripts go and, past them, until the last of those trees
    // goes (Orphan).
    os64_dom_t *retired_dom;
    // The page's trees standing that were laid out with its effects, with
    // the generation each was laid out at (yonder_scripts_tree_made).
    // On s_living while the scripts are, so a tree that goes finds its page.
    // A member's are its MemberTrees entry's (`trees`), from its first.
    // `refused_in`: the cluster entry of a member one of whose trees found
    // no memory for an entry, and `refused_dom` its binding. That tree is
    // followed by nothing, so neither is any tree of the member's after it
    // (member_marks), since a later entry would release what it reads; the
    // binding holds all it buries until the member is freed, after its
    // frame's trees (member_free).
    TreeMarks marks;
    struct MemberTrees *trees;
    struct Kept *refused_in;
    os64_dom_t *refused_dom;
    yonder_scripts_t *living_next;
    // With `frames` on: the page's root context while the runtime lives,
    // and the entry that holds the document's cluster past this host
    // (Kept), made before the cluster is.
    os64_dom_context_t *context;
    struct Kept *kept;
    // The binding took the window's name (options.window_name_take), so its
    // name is the window's from then on (yonder_scripts_window_name).
    bool window_named;
    // The binding's origin (`frames`), which frame_origin gives a frame of
    // this page's document admitted with no origin of its own (the host
    // passes none for an about:blank document, whose origin is its
    // parent's). A member's is its frame's as bound (member_asks_as): the
    // origin its document's requests are made from.
    way_origin_t origin;
    // Its frames' hosts (yonder_frame_t), in the order they were admitted:
    // ended by retire before anything else (children_end), detached from
    // this host when it is freed. `frames_failed`: a frame's finish, or a
    // frame's admission, answered that the runtime failed, so the root is
    // retired at the window's next safe moment (yonder.c's frames_turn).
    struct yonder_frame *frames;
    bool frames_failed;
    // The members of frame bindings that could not be finished, one an
    // admission or a navigation refused or one a navigation replaced: such
    // a binding stays departed and unfinished,
    // made with its member as its host, until the cluster drains at this
    // host's retire, so its member is freed when this host is, after
    // retire, chained through `orphan_next`.
    yonder_scripts_t *orphans, *orphan_next;
    // The members whose storage may have a commit pending, so the window
    // asks this host for its storage's next commit and settles it
    // (yonder_scripts_storage_due, _settle) without a walk of every frame.
    // A member joins, through `storage_next`, when a task touches its
    // storage, whichever realm's task it is: libdom asks the area's
    // provider at its first touch in a task, a write's or a read's, before
    // the write (local_identity, session_identity: storage_list). Each
    // task's end settles the listed members (judged), and a member leaves
    // when a settle finds nothing pending (storage_follow) or when it ends
    // (member_end; its binding's finish commits the rest). A page whose
    // frames have nothing pending has an empty list.
    yonder_scripts_t *storage_owed, *storage_next;
    bool storage_listed;
    // A FRAME'S MEMBER HOST (`frames`; F7C2's note § 1): the host of one
    // frame's document, made with its frame (yonder_frame_admit) and freed
    // with it (yonder_frame_free): `frame` its frame (NULL for a root, so it
    // is what marks a member) and `root` the page's root host (NULL for a
    // root, and for a member once its root is freed). A member's
    // per-document fields are its own: its document, address, per-task
    // records, items, owed events and modules. It has no runtime and no
    // blob store (`runtime` and `blobs` stay NULL; no item runs in a
    // member): the public readers of the runtime's facts (the heap, the
    // collector, the ledger), of the blob store, of the task count, of the
    // budget and of whether it is alive read the root's through top(), and
    // a member writes none of them. Its binding and context are its
    // frame's, which the frame departs and finishes, and the binding's
    // providers are the member's own (member_bound). `options` is a copy of
    // the root's at making, acting for the frame's document in place of the
    // page's (member_new).
    yonder_scripts_t *root;
    struct yonder_frame *frame;
    // The serial that names this host's WINDOW to what the window owns: a
    // script's requests, which libdom holds and fails itself when the
    // window is kept for another document, and the providers installed
    // with the binding. `options.serial` names its DOCUMENT (a script
    // item's fetch, a module's): the two are equal until a frame keeps its
    // window for its next document (yonder_frame_keep), which gives the
    // member that document's serial and leaves this one.
    uint64_t window_serial;
    // A member's binding's realm, which its classic scripts run in
    // (run_item), its module tasks open in (run_module) and its module map
    // is the loader of (member_bound); NULL for a root, whose scripts and
    // map are the runtime's primary realm's.
    os64_js_realm_t *realm;
};

// A FRAME'S HOST (`frames`; IFRAME.md § The Page tree): what a touched
// frame's Page holds, its binding and its context, borrowing the root
// host's runtime and cluster, and the member host its document's tasks run
// through (`own`). It owns no Kept entry and never retires: its root ends
// it (children_end) and the cluster's drain stops it. The Page owns its
// storage and frees it once its state is DONE or DEAD (yonder_frame_free).
//   LIVE      admitted; its context answers while not removed
//   DEPARTED  its context discarded (by its own discard or an ancestor's),
//             its binding departed, the finish owed
//   DONE      finished: its providers are detached
//   DEAD      its root retired before the finish answered OK, so the
//             cluster's drain stopped it
// Its member is ended (member_end) whenever it leaves LIVE, since the
// binding the member's tasks reach is departed from then on. A member
// ended while its frame stays LIVE (the member's own retire) leaves the
// frame LIVE and serving nothing (yonder_frame_serves).
typedef enum { FRAME_LIVE, FRAME_DEPARTED, FRAME_DONE, FRAME_DEAD } FrameState;
struct yonder_frame {
    yonder_scripts_t *root;     // NULL once the root host is freed
    struct yonder_frame *next;  // on the root's list
    os64_dom_t *binding;
    os64_dom_context_t *context;
    uint64_t generation;        // the context's, as admitted or as its last navigation left it
    way_origin_t origin;        // its binding's; frame_origin's answer for a frame of its document admitted with none
    FrameState state;
    yonder_scripts_t *own;      // its document's member host, a new one when a navigation replaces the binding
};

static yonder_scripts_t *s_living;

// The host whose runtime `s`'s tasks run in: a member's root, a root
// itself. A member whose root is freed is its own, and ended (dead).
static yonder_scripts_t *top(const yonder_scripts_t *s)
{
    return (yonder_scripts_t *)(s->root != NULL ? s->root : s);
}

// THE RUNTIME AND THE BLOB STORE `s`'s tasks use: its top's. A member has
// neither of its own, so every read of either for a task, a module map or
// a request goes through these; only the root's own making and retirement
// touch the fields themselves. NULL while the top has none (before its
// first need of script, after its retire, and for a member whose root is
// freed).
static os64_js_runtime_t *runtime_of(const yonder_scripts_t *s)
{
    return top(s)->runtime;
}

static os64_dom_blob_store_t *blobs_of(const yonder_scripts_t *s)
{
    return top(s)->blobs;
}

// A DOOR ONLY A ROOT HOST IS ASKED THROUGH, asked of a member: true, and
// the caller refuses. A door is root-only when what it acts on is the
// page's and not one document's: what a member has none of (the runtime
// and what is made or measured on it, the host's own storage, which its
// frame frees), or a step of the page on screen's loop that a frame's turn
// does not run. In the host build
// (YONDER_SCRIPTS_TRIPWIRES) it ends the run, so the scripted-page suite
// proves no member reaches one. In yonder the refusal is never taken: the
// window asks a root-only door of a Page's own host (yonder.c
// page_scripts), which a frame's Page does not have, and hands a member
// only to the doors one document has, through its frame Page (page_host)
// or its frame (yonder_frame_member).
static bool member_refused(const yonder_scripts_t *s)
{
    if (s == NULL || s->frame == NULL)
        return false;
#ifdef YONDER_SCRIPTS_TRIPWIRES
    os64_exit((int32_t)OS64_PAGE_FATAL_EXIT);
#endif
    return true;
}

// A page's binding its scripts outlived: freed when the last tree that
// may read its effects goes (yonder_scripts_tree_gone).
typedef struct Orphan Orphan;
struct Orphan {
    Orphan *next;
    os64_dom_t *dom;
    TreeMarks marks;
};
static Orphan *s_orphans;

// A member's trees (`frames`): those its frame's Page laid out with the
// member's script effects, and the binding they read, which is its
// cluster's and freed only with it (Kept). Made at the member's first such
// tree, on its cluster's list; when the member is freed it lets go of the
// entry (`member` NULL), which goes then if no tree stands, else with its
// last tree, or with the cluster.
typedef struct MemberTrees MemberTrees;
struct MemberTrees {
    MemberTrees *next;
    struct Kept *kept;
    yonder_scripts_t *member;   // NULL once the member is freed
    os64_dom_t *dom;
    TreeMarks marks;
};

// A page's cluster (`frames`): the document and its state are the
// cluster's once admission has consumed them, and freeing the cluster
// frees them, after its bindings. So it is freed at the LAST of three
// moments: the host goes (yonder_scripts_free, which moves its marks
// here), the page lets go of its document (yonder_scripts_document_free),
// and the last tree that may read any of its bindings' effects goes, the
// root's or a frame's (MemberTrees), and no member whose tree found no
// entry still lives (`members_refused`, member_marks). A cluster with a
// tree whose row could not be kept (pinned marks) is never freed, nor the
// document it holds, as a pinned binding is never freed. Made before the
// cluster, so a cluster is never without its entry.
typedef struct Kept Kept;
struct Kept {
    Kept *next;
    os64_dom_cluster_t *cluster;
    os64_html_document_t *doc;
    os64_page_state_t *state;
    os64_dom_t *dom;            // the root binding, the cluster's record until it is freed
    TreeMarks marks;            // the host's, once it has gone
    MemberTrees *members;
    int32_t members_refused;    // living members a tree of which found no entry
    bool owned;                 // admission consumed the document and state
    bool host_gone, page_gone;
};
static Kept *s_kept;

// What `marks_drop` returns: whether a row was the tree's, and whether any
// tree is left.
typedef enum { MARKS_NOT_MINE, MARKS_LEFT, MARKS_EMPTY } MarksDropped;

// Struck the tree's row, released what was buried before the oldest left.
// With none left the binding holds back nothing (UINT64_MAX, dom.h's
// rule): in a cluster, whose bindings release against the oldest any of
// them still holds, a binding whose trees have all gone would otherwise
// keep every other's buried effects from then on.
static MarksDropped marks_drop(TreeMarks *m, os64_dom_t *dom, const void *tree)
{
    size_t n = sizeof(m->trees) / sizeof(m->trees[0]), i = 0;
    while (i < n && m->trees[i].tree != tree)
        i++;
    if (i == n)
        return MARKS_NOT_MINE;
    m->trees[i].tree = NULL;
    bool left = m->pinned;
    uint64_t oldest = UINT64_MAX;
    for (size_t k = 0; k < n; k++)
        if (m->trees[k].tree != NULL) {
            left = true;
            if (m->trees[k].mark < oldest)
                oldest = m->trees[k].mark;
        }
    if (!m->pinned)
        os64_dom_effects_release(dom, oldest);
    return left ? MARKS_LEFT : MARKS_EMPTY;
}

// Whether a tree that may read the effects still stands, or one could not
// be followed.
static bool marks_standing(const TreeMarks *m)
{
    bool standing = m->pinned;
    for (size_t i = 0; i < sizeof(m->trees) / sizeof(m->trees[0]); i++)
        standing = standing || m->trees[i].tree != NULL;
    return standing;
}

static void kept_unlink(Kept *k)
{
    for (Kept **at = &s_kept; *at != NULL; at = &(*at)->next)
        if (*at == k) {
            *at = k->next;
            return;
        }
}

// The cluster freed, and its entry, once the host, the page and every tree
// have let go of it (Kept), its members' entries with it: a member still
// held by its frame's Page forgets its own.
static void kept_settle(Kept *k)
{
    if (!k->host_gone || !k->page_gone || marks_standing(&k->marks) || k->members_refused > 0)
        return;
    for (MemberTrees *e = k->members; e != NULL; e = e->next)
        if (marks_standing(&e->marks))
            return;
    kept_unlink(k);
    while (k->members != NULL) {
        MemberTrees *e = k->members;
        k->members = e->next;
        if (e->member != NULL)
            e->member->trees = NULL;
        os64_free(e);
    }
    os64_dom_cluster_free(k->cluster);
    os64_free(k);
}

// The entry `e` off its cluster's list and freed.
static void member_trees_free(MemberTrees *e)
{
    for (MemberTrees **at = &e->kept->members; *at != NULL; at = &(*at)->next)
        if (*at == e) {
            *at = e->next;
            break;
        }
    os64_free(e);
}

static void release_item(yonder_scripts_t *s, Item *it)
{
    if (it->state == STATE_FETCHING && it->job != 0 && s->options.cancel != NULL)
        s->options.cancel(s->options.opaque, it->job);
    it->job = 0;
    os64_free(it->source);
    it->source = NULL;
    yonder_bytecode_free(it->bytecode);
    it->bytecode = NULL;
    if (it->node != NULL)
        os64_html_release(s->doc, it->node);
    it->node = NULL;
    it->state = STATE_DONE;
}

// Member `m` on its root's list of members whose storage a task touched
// (Scripts.storage_owed), if it is not on it: no allocation, one flag. A
// root's own storage is asked of it directly.
static void storage_list(yonder_scripts_t *m)
{
    if (m->frame == NULL || m->root == NULL || m->storage_listed)
        return;
    m->storage_next = m->root->storage_owed;
    m->root->storage_owed = m;
    m->storage_listed = true;
}

// Member `m` off that list, if it is on it.
static void storage_unlist(yonder_scripts_t *m)
{
    if (!m->storage_listed)
        return;
    for (yonder_scripts_t **at = m->root != NULL ? &m->root->storage_owed : NULL; at != NULL && *at != NULL;
         at = &(*at)->storage_next)
        if (*at == m) {
            *at = m->storage_next;
            break;
        }
    m->storage_next = NULL;
    m->storage_listed = false;
}

// After member `m`'s storage settled: off its root's list once it has no
// commit pending.
static void storage_follow(yonder_scripts_t *m)
{
    if (m->dom == NULL || os64_dom_storage_due(m->dom) == UINT64_MAX)
        storage_unlist(m);
}

// Every member on root `s`'s list settled (a task's end for each, and the
// commit of what is due) and followed, so one with nothing pending leaves.
static void storage_listed_settle(yonder_scripts_t *s)
{
    for (yonder_scripts_t *m = s->storage_owed, *next; m != NULL; m = next) {
        next = m->storage_next;
        os64_dom_storage_settle(m->dom);
        storage_follow(m);
    }
}

// The binding's blob origin kept on the host before the host lets go of
// the binding (yonder_scripts_blob_take asks as it from then on).
static void blob_as_keep(yonder_scripts_t *s)
{
    if (s->dom != NULL && !s->blob_as_kept)
        s->blob_as_kept = os64_dom_blob_origin(s->dom, &s->blob_as);
}

// A MEMBER ENDS: its items released (their fetches cancelled, their nodes
// let go, an inner run's that libdom never closed among them), its owed
// events' nodes released, its module map ended (its
// fetches cancelled and the map refusing, with no call into the engine,
// since this may run with script on the stack), and nothing of it runs
// again (dead). The map's handles go when it is dropped: once its binding
// is finished (frame_step, member_free) or at the root's retire
// (children_end), the engine idle each time. Its binding is its frame's,
// which departs and finishes it; the member forgets it. A second call
// finds it dead and does nothing, so every path that may end it may call
// this without asking whether another already has.
static void member_end(yonder_scripts_t *m)
{
    if (m == NULL || m->dead)
        return;
    blob_as_keep(m);
    storage_unlist(m);
    m->dead = true;
    m->blocking = -1;
    m->inside_top = -1;
    for (uint32_t i = 0; i < m->count; i++)
        if (m->items[i].state == STATE_FETCHING || m->items[i].state == STATE_READY)
            release_item(m, &m->items[i]);
    for (uint32_t i = m->owed_next; i < m->owed_count; i++)
        os64_html_release(m->doc, m->owed[i].node);
    m->owed_next = m->owed_count = 0;
    yonder_modules_end(m->modules);
    m->dom = NULL;
    m->context = NULL;
}

// A frame leaves LIVE: its member ends with it.
static void frame_leaves(yonder_frame_t *f, FrameState state)
{
    f->state = state;
    member_end(f->own);
}

// Frames discarded with an ancestor: their context's generation has moved
// past the one they were admitted at, so their bindings are departed too.
static void frames_departed_with(yonder_scripts_t *s)
{
    for (yonder_frame_t *f = s->frames; f != NULL; f = f->next)
        if (f->state == FRAME_LIVE && os64_dom_context_generation(f->context) != f->generation)
            frame_leaves(f, FRAME_DEPARTED);
}

// One step of a frame's departure: its context discarded while LIVE, then
// its binding finished. True once it is DONE or DEAD. A BUSY leaves the
// state for a later try and says so in `*busy`; any other answer to the
// discard counts it as made (a discard an ancestor's already made reads
// BAD_ARGUMENT; a failed runtime, FAILED_RUNTIME). A finish that says the
// runtime failed marks the root to go at its next safe moment
// (frames_failed), and the frame waits for that root's drain. `removed` is
// the discard's reason (os64_dom_context_discard): true only when the
// frame's element, or an ancestor frame's, left its document.
static bool frame_step(yonder_frame_t *f, bool removed, bool *busy)
{
    os64_js_outcome_t out;
    *busy = false;
    if (f->state == FRAME_LIVE) {
        os64_js_status_t status = os64_dom_context_discard(f->context, f->generation, removed, &out);
        if (status == OS64_JS_BUSY) {
            *busy = true;
            return false;
        }
        frame_leaves(f, FRAME_DEPARTED);
        if (status == OS64_JS_OK && f->root != NULL)
            frames_departed_with(f->root);
    }
    if (f->state == FRAME_DEPARTED) {
        os64_js_status_t status = os64_dom_depart_finish(f->binding, &out);
        // Finished, so the engine is idle: its document's map lets go of
        // its handles now, not inside a task.
        if (status == OS64_JS_OK) {
            f->state = FRAME_DONE;
            yonder_modules_drop(f->own->modules);
        }
        else if (status == OS64_JS_BUSY)
            *busy = true;
        else if (f->root != NULL)
            f->root->frames_failed = true;
    }
    return f->state == FRAME_DONE || f->state == FRAME_DEAD;
}

// THE ROOT'S TEARDOWN of its frames, retire's first step (a frame also
// departs alone, when it goes or its document is replaced: the host's
// frames_depart, yonder_frame_navigate): each one
// still LIVE is discarded and each departed one finished, before the root's
// own binding departs and the cluster drains. Every caller of retire runs
// with the engine idle (a loop step, or after the run that judged returned),
// so neither call is expected to answer BUSY. A frame left unfinished is
// marked DEAD, which the drain below covers (it stops every member), and
// counted (yonder_scripts_frames_left): apart when a call answered BUSY, so
// a case can say none did, and otherwise because the runtime failed (a
// budget's overrun leaves it so, and then neither call can be made). Every
// frame's member host is ended here whatever its frame's state, and its
// module map dropped, a member's waiting on the orphan list too, so what
// its items and modules hold of the engine goes before the engine does.
// The page is going, not the frames' elements, so no discard here is a
// removal: their realms run nothing more.
static size_t frames_left, frames_left_busy;
size_t yonder_scripts_frames_left(size_t *busy)
{
    if (busy != NULL)
        *busy = frames_left_busy;
    return frames_left;
}
static void children_end(yonder_scripts_t *s)
{
    if (member_refused(s))
        return;
    bool busy;
    for (yonder_frame_t *f = s->frames; f != NULL; f = f->next) {
        if (!frame_step(f, false, &busy)) {
            frames_left++;
            frames_left_busy += busy;
            frame_leaves(f, FRAME_DEAD);
        }
        member_end(f->own);
        yonder_modules_drop(f->own->modules);
    }
    for (yonder_scripts_t *m = s->orphans; m != NULL; m = m->orphan_next)
        yonder_modules_drop(m->modules);
}

// Everything the runtime touched goes, in DOM.md's order: its frames
// (children_end), the lists (no queued task may reach a dead runtime; an
// inner run's item libdom never closed goes with them), the
// binding's registries, the engine, the binding's records. Holds on nodes
// outlive the engine. A member owns no runtime: its retire is its own end
// (member_end), and a task's sticky outcome in a frame retires the root
// instead (judged).
static void retire(yonder_scripts_t *s)
{
    if (s->frame != NULL) {
        member_end(s);
        return;
    }
    // Before its frames end: a frame whose context cannot be discarded
    // tells the windows provider nothing, and its links go all the same.
    if (s->options.retiring != NULL)
        s->options.retiring(s->options.opaque, s);
    children_end(s);
    blob_as_keep(s);
    s->dead = true;
    s->blocking = -1;
    s->inside_top = -1;
    for (uint32_t i = 0; i < s->count; i++)
        if (s->items[i].state == STATE_FETCHING || s->items[i].state == STATE_READY)
            release_item(s, &s->items[i]);
    if (s->dom != NULL)
        s->last_geometry_stats = os64_dom_geometry_stats(s->dom, false);
    // The modules' fetches and handles go before the engine they belong to.
    yonder_modules_drop(s->modules);
    // A cluster member drains with its cluster (os64_dom_drain does nothing
    // to one).
    if (s->kept != NULL)
        os64_dom_cluster_drain(s->kept->cluster);
    else
        os64_dom_drain(s->dom);
    s->heap_peak = os64_js_heap_peak(s->runtime);
    os64_js_teardown_report_t report;
    os64_js_destroy_report(s->runtime, &report);
    if (report.leaked) {
        if (teardown_leaks != SIZE_MAX) teardown_leaks++;
        // A desktop launch's stderr belongs to another VT. Keep the verdict
        // in the kernel log so logd preserves the page and reclaimed totals.
        char line[OS64_JS_SOURCE_NAME_CAP + 128];
        os64_snprintf(line, sizeof(line),
                      "Yonder: reclaimed JavaScript teardown leak at %s (%lu blocks, %lu bytes)",
                      s->url, (unsigned long)report.reclaimed_blocks, (unsigned long)report.reclaimed_bytes);
        os64_debug_log(line);
    }
    if (s->kept != NULL) {
        // The binding is the cluster's record and goes with the cluster
        // (Kept), the effects the trees read with it. A cluster that never
        // took the document holds nothing of the page's and goes now.
        s->context = NULL;
        if (s->kept->owned) {
            if (s->dom != NULL)
                s->retired_dom = s->dom;
        } else {
            kept_unlink(s->kept);
            os64_dom_cluster_free(s->kept->cluster);
            os64_free(s->kept);
            s->kept = NULL;
        }
    } else if (os64_dom_effects_held(s->dom) && s->retired_dom == NULL)
        s->retired_dom = s->dom;
    else
        os64_dom_free(s->dom);
    s->runtime = NULL;
    s->dom = NULL;
}

static bool sticky(os64_js_status_t status)
{
    return status == OS64_JS_LIMIT || status == OS64_JS_CANCELLED ||
           status == OS64_JS_HOST_FAILURE || status == OS64_JS_FAILED_RUNTIME;
}

// A script that threw leaves the jobs it queued before it threw: `run`
// drains only after a script that finished (CONTRACT.md § Results: "the
// host drains them or destroys the runtime"). HTML runs them, after any
// script, at the checkpoint that follows it, so they run here. Until they
// do, the runtime refuses every next task as busy: the page's `load`
// went undelivered on google.com. The script's own failure stays the
// task's; a job that throws, or a module's late failure a job surfaces, is
// passed over as the next job runs (the task keeps one failure; realm-directed
// errors also reach the window reporting path), and a sticky outcome (the time
// limit, memory) replaces it, so the runtime is retired.
static void drain_after_exception(yonder_scripts_t *s, os64_js_outcome_t *out)
{
    os64_js_outcome_t jobs = *out;
    while (jobs.jobs_pending) {
        os64_js_status_t r = os64_js_drain_jobs(runtime_of(s), UINT64_MAX, &jobs);
        if (sticky(r)) {
            *out = jobs;
            return;
        }
        if (r != OS64_JS_OK && r != OS64_JS_MORE_JOBS && r != OS64_JS_EXCEPTION &&
            r != OS64_JS_UNHANDLED_REJECTION)
            return;
    }
}

// A task is over for one binding: for its storage (its next touch asks the
// store again, and what is due commits), and for the responses its bytes
// could not be kept for (XHR_BYTES.md), which failed as a network error
// the page heard; the record says so in one FAILED line counted once a
// response, so a page that met its body bound is never a clean one. The
// record is the root's, so a member's line is keyed with its frame's
// address (`response in <address>`).
static void settled(yonder_scripts_t *s)
{
    os64_dom_storage_settle(s->dom);
    uint64_t refused = 0;
    os64_dom_body_stats(s->dom, NULL, &refused);
    if (s->refused_said >= refused)
        return;
    char key[OS64_DOM_URL_MAX + 16];
    if (s->frame != NULL)
        os64_snprintf(key, sizeof(key), "response in %s", s->url);
    else
        os64_strcopy(key, sizeof(key), "response");
    for (; s->refused_said < refused; s->refused_said++)
        yonder_diag_failed(s->options.diag, key,
                           "its bytes could not be kept (past the page's body bound, or no memory): "
                           "it failed as a network error");
}

// A task's outcome, judged: counted, the task over for its binding and,
// for a frame's task, for the root's too (a same-origin frame's script
// reaches its parent's storage and requests), and for every member whose
// storage a task has touched (Scripts.storage_owed: a task in one realm
// may write another's), and a sticky outcome retires
// the runtime. One runtime is the page's: a frame's runaway task retires
// the root, whose retire ends every frame (DEBTS.md, a frame's runaway
// script ends the page's scripts).
static void judged(yonder_scripts_t *s, const os64_js_outcome_t *out)
{
    yonder_scripts_t *root = top(s);
    root->tasks++;
    if (s != root)
        settled(s);
    settled(root);
    storage_listed_settle(root);
    if (sticky(out->status))
        retire(root);
}

static void inline_name(yonder_scripts_t *s, Item *it);
static void broken(void *opaque, const char *sentence);
static bool nomodule(yonder_scripts_t *s, const os64_html_node_t *script);
static Item *item_new(yonder_scripts_t *s, const os64_html_node_t *script, Mode mode);
static void fail_item(yonder_scripts_t *s, Item *it, const char *why);

// A script a verb connected (libdom's options.script_connected). A classic
// inline script is answered RUN, and libdom runs it inside the verb
// (SCRIPT_INSIDE.md): its item is opened here, on top of the member's open
// ones (inside_top), and closed by script_ran. One too long to run keeps
// MODE_INLINE and is failed on the ring, in its turn, since nothing may
// enter JS here. Everything else is the queue's (yonder_scripts_connected).
// A script a written parse stopped at comes the same way, once the binding
// has marked it started (reopen_verb, Scripts.written_inside).
static os64_dom_script_answer_t connected(void *opaque, const os64_html_node_t *script)
{
    yonder_scripts_t *s = opaque;
    bool written = s != NULL && script == s->written_inside;
    if (written)
        s->written_inside = NULL;
    if (s == NULL || s->dead || os64_dom_script_kind(script) != OS64_DOM_SCRIPT_CLASSIC ||
        os64_html_attr_ns(script, NULL, "src") != NULL) {
        yonder_scripts_connected(s, script);
        return OS64_DOM_SCRIPT_TAKEN;
    }
    if (nomodule(s, script))
        return OS64_DOM_SCRIPT_TAKEN;
    // At most the source a runtime is created with (ensure_runtime), as
    // inline_source counts it; libdom copies the text for the run.
    size_t length = 0;
    bool given = os64_dom_script_text(s->dom, script, &length) != NULL;
    bool fits = length <= SCRIPT_SOURCE_MAX;
    for (const os64_html_node_t *n = given ? NULL : script->first_child; n != NULL && fits; n = n->next)
        if (n->kind == OS64_HTML_TEXT) {
            fits = n->text_len <= SCRIPT_SOURCE_MAX - length;
            length += fits ? n->text_len : 0;
        }
    Item *it = item_new(s, script, fits ? MODE_INSIDE : MODE_INLINE);
    if (it == NULL)
        return OS64_DOM_SCRIPT_TAKEN;
    inline_name(s, it);
    if (!fits) {
        fail_item(s, it, "the inline script is longer than a script may be");
        return OS64_DOM_SCRIPT_TAKEN;
    }
    it->began = os64_micros();
    it->inside_below = s->inside_top;
    s->inside_top = (int32_t)(it - s->items);
    // A script its written parse stopped at has that parse's insertion
    // point while it runs (insertion), as the script a page's parse is
    // stopped at has (yonder_scripts_run_blocking).
    if (written) {
        it->written = true;
        it->writing_before = s->writing;
        s->writing = true;
    }
    return OS64_DOM_SCRIPT_RUN;
}

static const char kInsideOrder[] = "an inline script run inside a verb ended out of the order it began in";

// How a script run inside a verb ended (libdom's options.script_ran): the
// top open item closed, its time and outcome a fact under the record's key
// (yonder_scripts_record_key), and released. It is no task: the task that
// connected it holds its time and its count, and an exception it threw is
// reported through the binding as a listener's is, so nothing here reaches
// task_said's totals, the timeline or judged. A written one gives back the
// insertion point it had (connected) and is said to have run inside the
// write. A dead
// member released its items at its end; a closing that is not the top's
// is a broken rule, and the stack is left as it was.
static void script_ran(void *opaque, const os64_html_node_t *script, const os64_dom_script_ran_t *ran)
{
    yonder_scripts_t *s = opaque;
    if (s == NULL || s->dead)
        return;
    int32_t at = s->inside_top;
    if (at < 0 || s->items[at].node != script || s->items[at].mode != MODE_INSIDE) {
        broken(s, kInsideOrder);
        return;
    }
    Item *it = &s->items[at];
    s->inside_top = it->inside_below;
    if (it->written)
        s->writing = it->writing_before;
    int64_t us = os64_micros() - it->began;
    const char *where = it->written ? "inside the write that wrote it" : "inside the script that connected it";
    char value[OS64_JS_MESSAGE_CAP + 96];
    if (ran->status == OS64_JS_OK)
        os64_snprintf(value, sizeof(value), "ran in %ld us %s", (long)us, where);
    else if (ran->status == OS64_JS_EXCEPTION || sticky(ran->status))
        os64_snprintf(value, sizeof(value), "failed in %ld us %s: %s", (long)us, where,
                      ran->message != NULL ? ran->message : "");
    else
        os64_snprintf(value, sizeof(value), "did not run %s: %s", where, ran->message != NULL ? ran->message : "");
    char key[2 * OS64_DOM_URL_MAX + 16];
    yonder_scripts_record_key(it->name, NULL, s != top(s) ? s->url : NULL, key, sizeof(key));
    yonder_diag_fact(s->options.diag, key, value);
    release_item(s, it);
}

static void activate(void *opaque, const os64_html_node_t *node, os64_dom_activation_t what)
{
    yonder_scripts_t *s = opaque;
    if (s->options.activate != NULL)
        s->options.activate(s->options.opaque, node, what);
}

static bool follow(void *opaque, const os64_dom_follow_t *ask)
{
    yonder_scripts_t *s = opaque;
    return s->options.follow != NULL && s->options.follow(s->options.opaque, s, ask);
}

// document.write from the binding this host acts for, a page's or a
// frame's, through the options' writer, which finds the parse of the
// document it is given. Only the script the parse is stopped at, or a
// script a written parse stopped at (connected), has an insertion point
// here; a listener, a timer or a script that did not stop the parse has
// none, and the binding asks for the open steps (the reopen table below).
static int64_t write(void *opaque, const char *utf8, size_t length)
{
    yonder_scripts_t *s = opaque;
    if (!s->writing || s->options.write == NULL)
        return OS64_HTML_BAD_ARGUMENT;
    s->written += length;
    return s->options.write(s->options.opaque, utf8, length);
}

// THE DOCUMENT REOPENED (libdom's os64_dom_reopen_t; IFRAME.md § A frame's
// document reopened): the binding's questions answered here where they are
// this host's (the insertion point, the counter, the items), and handed to
// the options' table (its opaque, the document) for the parse and the
// load, which are the window's.

static os64_dom_insertion_t insertion(void *opaque)
{
    yonder_scripts_t *s = opaque;
    if (s->writing)
        return OS64_DOM_INSERTION_POINT;
    return s->destructive > 0 ? OS64_DOM_INSERTION_NONE_IGNORED : OS64_DOM_INSERTION_NONE;
}

// What the old document had out goes with it at open(): every item but
// the one running and those libdom is running inside a verb, so a
// deferred, fetching, ready or stopped-at script of the old document never
// runs, while a script that called open() runs to its end (its run
// releases its own item). The owed sheet events go too: their elements
// were the old document's.
static void reopen_release(yonder_scripts_t *s)
{
    for (uint32_t i = 0; i < s->count; i++) {
        bool open = (int32_t)i == s->running;
        for (int32_t at = s->inside_top; at >= 0 && !open; at = s->items[at].inside_below)
            open = (int32_t)i == at;
        if (!open)
            release_item(s, &s->items[i]);
    }
    s->blocking = -1;
    s->ready_head = s->ready_count = 0;
    for (uint32_t i = s->owed_next; i < s->owed_count; i++)
        os64_html_release(s->doc, s->owed[i].node);
    s->owed_next = s->owed_count = 0;
}

static int64_t reopen_prepare(void *opaque)
{
    yonder_scripts_t *s = opaque;
    if (s->dead || s->options.reopen == NULL || s->options.reopen->prepare == NULL)
        return OS64_HTML_BAD_ARGUMENT;
    int64_t status = s->options.reopen->prepare(s->options.opaque);
    if (status == OS64_HTML_OK)
        reopen_release(s);
    return status;
}

static void reopen_commit(void *opaque, const char *url, bool muted)
{
    yonder_scripts_t *s = opaque;
    if (s->dead || s->options.reopen == NULL || s->options.reopen->commit == NULL)
        return;
    s->readiness = OS64_DOM_LOADING;
    if (url != NULL) {
        s->url_cut = os64_strcopy(s->url, sizeof(s->url), url) >= sizeof(s->url);
        // The new document's fallback base is its address, as the binding's
        // is, and its cookies are its address's: what it inherited from its
        // creator went with the document it was born as.
        os64_free(s->base);
        s->base = NULL;
        os64_free(s->requester);
        s->requester = NULL;
    }
    s->options.reopen->commit(s->options.opaque, url, muted);
}

// The written parse's verbs: the options' answer, and the script it says
// the binding runs inside the call kept for connected.
static int64_t reopen_verb(yonder_scripts_t *s, int verb, const char *utf8, size_t length, os64_dom_written_t *out)
{
    const os64_dom_reopen_t *r = s->options.reopen;
    s->written_inside = NULL;
    if (s->dead || r == NULL)
        return OS64_HTML_BAD_ARGUMENT;
    int64_t status = OS64_HTML_BAD_ARGUMENT;
    if (verb == 0 && r->append != NULL)
        status = r->append(s->options.opaque, utf8, length, out);
    else if (verb == 1 && r->resume != NULL)
        status = r->resume(s->options.opaque, out);
    else if (verb == 2 && r->close != NULL)
        status = r->close(s->options.opaque, out);
    s->written_inside = status != OS64_HTML_BAD_ARGUMENT ? out->inside : NULL;
    // The readiness the binding's end will leave (window.c written_end),
    // kept here as the host's dispatches keep it, so an event owed later
    // moves neither a second time.
    if (status != OS64_HTML_BAD_ARGUMENT && (out->end & OS64_DOM_WRITTEN_ENDED))
        s->readiness = OS64_DOM_COMPLETE;
    return status;
}

static int64_t reopen_append(void *opaque, const char *utf8, size_t length, os64_dom_written_t *out)
{
    return reopen_verb(opaque, 0, utf8, length, out);
}

static int64_t reopen_resume(void *opaque, os64_dom_written_t *out)
{
    return reopen_verb(opaque, 1, NULL, 0, out);
}

static int64_t reopen_close(void *opaque, os64_dom_written_t *out)
{
    return reopen_verb(opaque, 2, NULL, 0, out);
}

static const os64_dom_reopen_t kReopen = {insertion, reopen_prepare, reopen_commit, reopen_append, reopen_resume,
                                          reopen_close};
// A root's document is never reopened (DEBTS.md): its table answers the
// insertion point and the counter alone, so libdom refuses its open() and
// its late write() before readying anything, and ignores a write the
// counter covers.
static const os64_dom_reopen_t kReopenRoot = {insertion, NULL, NULL, NULL, NULL, NULL};

// A name the page's window did not have: the census's, with the answer
// the page gets left as it is (YONDER_DIAGNOSTICS.md).
static void global_missed(void *opaque, const char *name)
{
    yonder_scripts_t *s = opaque;
    yonder_diag_missing(s->options.diag, "global", name, 1);
}

// A name the page ASKED its window for and was told no ('x' in window,
// hasOwnProperty, a descriptor query): a line of its own kind,
// `asked-global`, beside the reads' `global`, so a name read and asked is
// two lines and a record can tell which names a page only asked about
// (YONDER_DIAGNOSTICS.md).
static void global_asked(void *opaque, const char *name)
{
    yonder_scripts_t *s = opaque;
    yonder_diag_missing(s->options.diag, "asked-global", name, 1);
}

// A member the platform's own object did not have: `member:` lines of
// the census, written `Interface.name` for an instance or a prototype and
// `Interface::name` for the constructor itself (YONDER_DIAGNOSTICS.md),
// for a name yonder_diag_member_counted counts. The name is put together
// on the stack: a name heard before costs its count and nothing allocated.
static void member_missed(void *opaque, const char *interface, const char *name, bool statics)
{
    yonder_scripts_t *s = opaque;
    if (!yonder_diag_member_counted(name))
        return;
    char line[160];
    int n = os64_snprintf(line, sizeof(line), "%s%s%s", interface, statics ? "::" : ".", name);
    if (n > 0 && (size_t)n < sizeof(line))
        yonder_diag_missing(s->options.diag, "member", line, 1);
}

// A member the page ASKED a platform object for and was told no: an
// `asked-member` line, named and filtered as member_missed names and
// filters a read's, on the stack as its is.
static void member_asked(void *opaque, const char *interface, const char *name, bool statics)
{
    yonder_scripts_t *s = opaque;
    if (!yonder_diag_member_counted(name))
        return;
    char line[160];
    int n = os64_snprintf(line, sizeof(line), "%s%s%s", interface, statics ? "::" : ".", name);
    if (n > 0 && (size_t)n < sizeof(line))
        yonder_diag_missing(s->options.diag, "asked-member", line, 1);
}

// The page listed the own names of window or of a platform object: the
// record's `listed:` line, the object named as a member line names it,
// `Interface::` for the constructor itself (YONDER_DIAGNOSTICS.md). The
// name is put together on the stack, and the record's tally allocates
// nothing for an object listed before. A name cut short here is still too
// long for the record's table, which counts it among its `others`.
static void member_listed(void *opaque, const char *interface, bool statics)
{
    yonder_scripts_t *s = opaque;
    char object[96];
    _Static_assert(sizeof(object) > YONDER_DIAG_LISTED_NAME, "a name cut short must still be one the record cannot hold");
    if (os64_snprintf(object, sizeof(object), "%s%s", interface, statics ? "::" : "") > 0)
        yonder_diag_listed(s->options.diag, object);
}

// A rule found broken, the binding's (libdom's options.broken) or the order
// of the inner runs (script_ran): the page's record says which, as a page
// failure, since no one script did it.
static void broken(void *opaque, const char *sentence)
{
    yonder_scripts_t *s = opaque;
    yonder_diag_failed(s->options.diag, "page", sentence);
}

// What a script asked and libdom did not do (libdom's options.refused): a
// page failure line, beside the page parser's own refusal for a stream it
// wrote that was cut, so it shows in a reading.
static void refused(void *opaque, const char *sentence)
{
    yonder_scripts_t *s = opaque;
    yonder_diag_failed(s->options.diag, "page", sentence);
}

// A door the document's sandbox refused it (libdom's
// options.sandbox_refused, told once a door a document): a FAILED line
// under "sandbox" naming the door, so a sandboxed frame's missing form or
// script shows in a reading.
static void sandbox_refused(void *opaque, const char *sentence)
{
    yonder_scripts_t *s = opaque;
    yonder_diag_failed(s->options.diag, "sandbox", sentence);
}

// A listener for `unload` in a document its Permissions-Policy keeps the
// event from (libdom's options.unload_refused), in the words Chrome 159
// prints on its console.
static void unload_refused(void *opaque)
{
    yonder_scripts_t *s = opaque;
    yonder_diag_failed(s->options.diag, "permissions",
                       "Permissions policy violation: unload is not allowed in this document.");
}

// A failure the task left beyond the one its outcome carries (libdom's
// options.failed: a rejection, or an error the binding reported): a FAILED
// line under the key the outcome's gets (yonder.c's task_said), the
// script's whole address when the task is a `src` script's, and said as
// that one is, with where it happened (yonder_scripts_failure).
static void failed(void *opaque, const char *task, const char *message, const char *stack)
{
    yonder_scripts_t *s = opaque;
    char key[OS64_DOM_URL_MAX + 16];
    os64_snprintf(key, sizeof(key), "script %s", s->task_address != NULL ? s->task_address : task);
    char failure[OS64_JS_MESSAGE_CAP + OS64_DOM_URL_MAX + 64];
    yonder_scripts_failure(s, s->task_address, message, stack, failure, sizeof(failure));
    yonder_diag_failed(s->options.diag, key, failure);
}

static uint64_t now_ms(void *opaque)
{
    yonder_scripts_t *s = opaque;
    return s->options.now_ms != NULL ? s->options.now_ms(s->options.opaque) : 0;
}

// performance.now()'s clock: yonder's (yonder_now_us), the clock the
// timing's milestones are marked on and a display frame's time is told in.
static uint64_t now_us(void *opaque)
{
    (void)opaque;
    return yonder_now_us();
}

static void timing(void *opaque, os64_dom_timing_t *out)
{
    yonder_scripts_t *s = opaque;
    *out = s->timing;
}

static uint32_t zoom(void *opaque)
{
    yonder_scripts_t *s = opaque;
    return s->options.zoom != NULL ? s->options.zoom(s->options.opaque) : 1000;
}

// document.activeElement's and hasFocus()'s: the window's answer for this
// page's document.
static bool focus(void *opaque, const os64_html_node_t **focused)
{
    yonder_scripts_t *s = opaque;
    return s->options.focus(s->options.opaque, focused);
}

// HTML's `change` owed when the focus leaves a control: the window's word,
// for this page's document.
static bool commit(void *opaque, const os64_html_node_t *node, bool leaving)
{
    yonder_scripts_t *s = opaque;
    return s->options.commit(s->options.opaque, node, leaving);
}

// crypto.getRandomValues' and randomUUID's bytes: the system's entropy, read
// by the door every TLS handshake draws from (libtls's os64_tls_entropy).
static bool entropy(void *opaque, uint8_t *out, size_t length)
{
    (void)opaque;
    return os64_tls_entropy(out, length);
}

// The page's storage providers: the window's store (storage.h), with the
// page's record for a commit the store was too full to keep. The identity
// is asked at a task's first touch of the area, whichever realm's task it
// is, so a member is listed with its root there (storage_list).
static uint64_t local_identity(void *opaque, const char *origin)
{
    yonder_scripts_t *s = opaque;
    storage_list(s);
    return yonder_storage_identity(s->options.storage, OS64_DOM_STORAGE_LOCAL, origin);
}

static int64_t local_load(void *opaque, const char *origin, void *out, size_t cap)
{
    yonder_scripts_t *s = opaque;
    return yonder_storage_load(s->options.storage, OS64_DOM_STORAGE_LOCAL, origin, out, cap);
}

static os64_dom_storage_status_t local_commit(void *opaque, const char *origin, const void *changes,
                                              size_t length)
{
    yonder_scripts_t *s = opaque;
    return yonder_storage_commit(s->options.storage, OS64_DOM_STORAGE_LOCAL, origin, changes, length,
                                 s->options.diag);
}

static uint64_t session_identity(void *opaque, const char *origin)
{
    yonder_scripts_t *s = opaque;
    storage_list(s);
    return yonder_storage_identity(s->options.storage, OS64_DOM_STORAGE_SESSION, origin);
}

static int64_t session_load(void *opaque, const char *origin, void *out, size_t cap)
{
    yonder_scripts_t *s = opaque;
    return yonder_storage_load(s->options.storage, OS64_DOM_STORAGE_SESSION, origin, out, cap);
}

static os64_dom_storage_status_t session_commit(void *opaque, const char *origin, const void *changes,
                                                size_t length)
{
    yonder_scripts_t *s = opaque;
    return yonder_storage_commit(s->options.storage, OS64_DOM_STORAGE_SESSION, origin, changes, length,
                                 s->options.diag);
}

// A script's requests (dom.h § A SCRIPT'S REQUESTS): the window's, by its
// window serial, so one made by a frame's first document and answered
// after the window was kept for the next finds the window, whose libdom
// discards the answer to a request it cut.
static uint64_t net_start(void *opaque, const os64_dom_request_t *request, uint32_t token)
{
    yonder_scripts_t *s = opaque;
    return s->options.request != NULL ? s->options.request(s->options.opaque, s->window_serial, token, request) : 0;
}

static void net_cancel(void *opaque, uint64_t id)
{
    yonder_scripts_t *s = opaque;
    if (s->options.cancel != NULL)
        s->options.cancel(s->options.opaque, id);
}

static bool net_run(void *opaque, const os64_dom_request_t *request, bool (*stop)(void *stop_ctx), void *stop_ctx,
                    os64_dom_response_t *response)
{
    yonder_scripts_t *s = opaque;
    return s->options.run != NULL &&
           s->options.run(s->options.opaque, s->window_serial, request, stop, stop_ctx, response);
}

static void net_release(void *opaque, os64_dom_response_t *response)
{
    yonder_scripts_t *s = opaque;
    if (s->options.release != NULL)
        s->options.release(s->options.opaque, response);
}

static void net_more(void *opaque, uint64_t id)
{
    yonder_scripts_t *s = opaque;
    if (s->options.more != NULL)
        s->options.more(s->options.opaque, id);
}

static void net_leave(void *opaque, uint64_t id)
{
    yonder_scripts_t *s = opaque;
    s->options.leave(s->options.opaque, id);
}

static yonder_modules_t *module_map_new(yonder_scripts_t *s);

size_t yonder_script_stack_limit(size_t stack)
{
    if (stack < YONDER_SCRIPT_HEADROOM + YONDER_SCRIPT_STACK_MIN)
        return YONDER_SCRIPT_STACK_MIN;
    size_t limit = stack - YONDER_SCRIPT_HEADROOM;
    return limit > YONDER_SCRIPT_STACK_MAX ? YONDER_SCRIPT_STACK_MAX : limit;
}

static bool hex_word(const char **text, uintptr_t *value)
{
    const char *p = *text;
    unsigned digits = 0;
    *value = 0;
    for (;; p++) {
        unsigned c = (unsigned char)*p, n;
        if (c >= '0' && c <= '9') n = c - '0';
        else if (c >= 'a' && c <= 'f') n = c - 'a' + 10;
        else if (c >= 'A' && c <= 'F') n = c - 'A' + 10;
        else break;
        if (++digits > 16)
            return false;
        *value = *value * 16 + n;
    }
    *text = p;
    return digits != 0;
}

// The size of the stack this thread runs on: its row in /proc/self/maps,
// `[stack:<tid>]`, the one whose bounds hold one of its locals; 0 when it
// cannot be read. yonder's scripts run on its main thread, whose size its
// program declares (SCRIPT_STACK.md § 4). The map is read into a static
// buffer, so the read takes none of the stack it is measuring.
static size_t own_stack_bytes(void)
{
    static char maps[32768];
    int64_t handle = os64_open("/proc/self/maps", "r");
    if (handle < 0)
        return 0;
    size_t length = 0;
    while (length < sizeof(maps) - 1) {
        int64_t got = os64_read((int32_t)handle, maps + length, sizeof(maps) - 1 - length);
        if (got <= 0)
            break;
        length += (size_t)got;
    }
    os64_close((int32_t)handle);
    maps[length] = '\0';
    uintptr_t here = (uintptr_t)&handle;
    for (const char *line = maps; *line != '\0';) {
        const char *end = os64_strchr(line, '\n');
        const char *stop = end != NULL ? end : line + os64_strlen(line);
        const char *p = line;
        uintptr_t low, high;
        if (hex_word(&p, &low) && *p++ == '-' && hex_word(&p, &high) && here >= low && here < high) {
            for (const char *l = p; l < stop; l++)
                if (*l == '[')
                    return stop - l >= 7 && os64_memcmp(l, "[stack:", 7) == 0 ? (size_t)(high - low) : 0;
            return 0;
        }
        if (end == NULL)
            break;
        line = end + 1;
    }
    return 0;
}

// The binding's origin (`frames`): the page's own, from its committed
// address, or an opaque token of this cluster for an address with no tuple
// origin (file:, data:, about:blank), keeping a file: address's mark.
// way_origin_of names no cluster's token, so its opaque answer is never
// used as one. A page whose sandbox refuses it an origin (WAY_SANDBOX_ORIGIN,
// its response's Content-Security-Policy) is bound with its own opaque one
// whatever its address: the host token its page minted
// (options.sandbox_origin), which its requests carried before this, else a
// fresh token of the cluster. A token refused leaves the origin zeroed,
// which the binding's door refuses, so that page runs nothing.
static void frames_origin(yonder_scripts_t *s, os64_dom_cluster_t *cluster, way_origin_t *origin)
{
    if (s->options.sandbox & WAY_SANDBOX_ORIGIN) {
        if (s->options.sandbox_origin.opaque && s->options.sandbox_origin.id != 0)
            *origin = s->options.sandbox_origin;
        else if (!os64_dom_cluster_opaque_origin(cluster, origin))
            os64_memset(origin, 0, sizeof(*origin));
        return;
    }
    way_origin_of(s->url, 0, origin);
    if (origin->opaque && !os64_dom_cluster_opaque_origin_for(cluster, origin, origin))
        os64_memset(origin, 0, sizeof(*origin));
}

// The page's cluster and its document's binding in it (`frames`), every
// aggregate limit unbounded: one member, whose own caps bound the page as
// they bound a standalone binding (the document's max_arena_bytes, the
// state's, options.max_bytes and the binding's body and canvas caps). The
// entry that keeps the cluster comes first; a cluster the document's
// admission refused is freed by retire, the page keeping its document.
static bool frames_admit(yonder_scripts_t *s, const os64_dom_options_t *options, os64_js_outcome_t *out)
{
    if (member_refused(s)) {
        out->status = OS64_JS_HOST_FAILURE;
        return false;
    }
    Kept *k = os64_calloc(1, sizeof(*k));
    if (k == NULL) {
        out->status = OS64_JS_HOST_FAILURE;
        os64_strcopy(out->message, sizeof(out->message), "no memory for the page's cluster");
        return false;
    }
    const os64_dom_cluster_limits_t limits = {SIZE_MAX, SIZE_MAX, SIZE_MAX, SIZE_MAX, SIZE_MAX};
    k->cluster = os64_dom_cluster_create_with_browser_jobs(s->runtime, &limits, out);
    if (k->cluster == NULL) {
        os64_free(k);
        return false;
    }
    k->doc = s->doc;
    k->state = s->state;
    k->next = s_kept;
    s_kept = k;
    s->kept = k;
    os64_js_realm_t *realm = os64_js_primary_realm(s->runtime, OS64_JS_ABI_ID, out);
    if (realm == NULL)
        return false;
    way_origin_t origin;
    frames_origin(s, k->cluster, &origin);
    os64_dom_admission_t a = os64_dom_create_in_realm_with_origin_and_audio(k->cluster, realm, s->doc, s->state,
        options, &origin, s->options.web_audio, s->options.audio_live, out);
    // A tuple the door will not take as written (its own round trip through
    // the URL parser) is asked again as the origin that grants least, and
    // said when that is what let the binding be made.
    if (a.binding == NULL && !a.consumed && out->status == OS64_JS_BAD_ARGUMENT && !origin.opaque &&
        os64_dom_cluster_opaque_origin(k->cluster, &origin)) {
        a = os64_dom_create_in_realm_with_origin_and_audio(k->cluster, realm, s->doc, s->state, options, &origin,
                                                          s->options.web_audio, s->options.audio_live, out);
        if (a.binding != NULL)
            yonder_diag_failed(s->options.diag, "origin", "tuple-refused; read as opaque");
    }
    k->owned = a.consumed;
    s->dom = a.binding;
    s->origin = origin;
    return a.binding != NULL;
}

// The page's root context, showing its binding: the realm's global `this`
// becomes its proxy. A refusal leaves the binding as it was; a context made
// and then discarded departs the binding, which is finished here. Either
// way the caller retires the host. The context is born with no name: the
// window's is given after (window_named).
static bool frames_root(yonder_scripts_t *s, os64_js_outcome_t *out)
{
    if (member_refused(s)) {
        out->status = OS64_JS_HOST_FAILURE;
        return false;
    }
    os64_dom_context_result_t root = os64_dom_context_create(s->kept->cluster, NULL, s->dom, NULL, "", out);
    if (root.context == NULL && root.consumed) {
        os64_js_outcome_t finish;
        (void)os64_dom_depart_finish(s->dom, &finish);
    }
    s->context = root.context;
    return root.context != NULL;
}

// WHAT EVERY WINDOW'S REALM IS BORN WITH, the page's and each frame's
// alike: the console, writing where the page's lines go, and with the
// Modern Web surface ECMA-402's Intl (INTL.md section 9.4: a classic page keeps
// the engine it was written against, with no Intl at all). The page's realm
// takes it through the runtime's installers, a frame's through its
// installation, so a frame's script finds what the page's does.
static int32_t s_console_handle = 1;

void yonder_scripts_console(int32_t handle)
{
    s_console_handle = handle;
}

int32_t yonder_scripts_console_handle(void)
{
    return s_console_handle;
}

static os64_dom_realm_birth_t realm_birth(const yonder_scripts_t *s)
{
    return (os64_dom_realm_birth_t){OS64_JS_OUTPUT_CONSOLE, s_console_handle,
                                    s->options.modern ? OS64_JS_LOCALE : NULL};
}

static bool realm_born(os64_js_runtime_t *runtime, const os64_dom_realm_birth_t *birth, os64_js_outcome_t *out)
{
    return os64_js_install_output(runtime, birth->output_handle, birth->output_names, out) == OS64_JS_OK &&
           (birth->locale == NULL || os64_js_install_intl(runtime, birth->locale, out) == OS64_JS_OK);
}

// What `s`'s document resolves a relative reference against before its own
// `<base href>`: HTML's fallback base URL, its creator's base for a member
// whose document inherits one (yonder_scripts_t.base), else its address.
static const char *fallback_base(const yonder_scripts_t *s)
{
    return s->base != NULL ? s->base : s->url;
}

// THE PROVIDERS A BINDING IS MADE WITH, a root's or a member's: what `s`
// answers for its own document, `s` the opaque of the ones this file keeps
// and its options' providers given their own opaques. The surfaces of the
// page on screen alone (its media, the fed source, full screen, the
// session's history, CSS animations, audio) are a root's: a member's
// binding has none of them, so a frame's document reads them as a document
// with no host for them does (DEBTS.md, the frame's providers row). The
// windows a script opens are the window's, which every document in it
// asks: a member's binding has them too. The options come first,
// the providers set after the binding is made in two halves, the state the
// session gave the document handed over between them (ensure_runtime).
static void binding_options(yonder_scripts_t *s, os64_dom_options_t *options)
{
    *options = os64_dom_default_options();
    if (s->options.dom_bytes != 0)
        options->max_bytes = s->options.dom_bytes;
    options->modern = s->options.modern;
    options->shadow_trees = s->options.shadow_trees;
    options->ranges = s->options.ranges;
    options->media_source = s->frame == NULL && s->options.media_source;
    options->alert = s->options.alert;
    options->alert_opaque = s->options.opaque;
    options->url = s->url;
    options->base_url = s->base;
    options->now_ms = now_ms;
    options->script_connected = connected;
    options->script_ran = script_ran;
    options->activate = activate;
    options->follow = follow;
    options->write = write;
    options->reopen = s->options.reopen == NULL ? NULL : s->frame != NULL ? &kReopen : &kReopenRoot;
    options->now_us = now_us;
    options->timing = timing;
    if (s->options.screen.width > 0 && s->options.screen.height > 0)
        options->screen = s->options.screen;
    options->memory = s->options.memory;
    options->zoom = zoom;
    options->broken = broken;
    options->refused = refused;
    options->sandbox_refused = sandbox_refused;
    options->unload_refused = s->options.unload_refused ? unload_refused : NULL;
    options->sandbox = s->options.sandbox;
    options->policies = s->options.policies;
    options->referrer_policy = s->options.referrer_policy;
    options->policies_asked = s->options.policies_asked;
    options->response_status = s->options.response_status;
    options->failed = failed;
    options->entropy = entropy;
    options->readiness = s->readiness;
    options->referrer = s->referrer;
    options->last_modified = s->options.last_modified != 0 ? s->options.last_modified : OS64_DOM_NO_DATE;
    options->focus = s->options.focus != NULL ? focus : NULL;
    options->commit = s->options.commit != NULL ? commit : NULL;
    options->host_opaque = s;
    options->blobs = blobs_of(s);
}

static bool frame_media_activated(void *opaque)
{
    return yonder_scripts_activated(opaque);
}

// navigator.userActivation's answers: this host's own activation, which
// the page-wide notification and consumption keep (activation_notify,
// yonder_scripts_activation_consume).
static bool user_activation_state(void *opaque, bool *active, bool *been)
{
    const yonder_scripts_t *s = opaque;
    *been = yonder_scripts_activated(s);
    *active = yonder_scripts_activation_transient(s);
    return true;
}

// The providers of the document's presentation: its layout's answers, its
// canvases' sources, CSS animations, Web Audio and its activation, plus a
// root's media elements, full screen and history.
static void binding_presenters(yonder_scripts_t *s)
{
    bool root = s->frame == NULL;
    os64_dom_set_audio_graph(s->dom, s->options.audio_graph);
    if (s->options.audio_render_observer)
        os64_dom_set_audio_render_observer(s->dom, s->options.audio_render_observer);
    os64_dom_set_audio_decode(s->dom, s->options.audio_decode);
    os64_dom_set_bitmap_decode(s->dom, s->options.bitmap_decode);
    if (root) {
        os64_dom_set_audio_source_duration(s->dom, s->options.audio_source_duration);
    }
    os64_dom_set_geometry(s->dom, s->options.geometry, s->options.opaque);
    os64_dom_set_svg_hit(s->dom, s->options.svg_hit, s->options.opaque);
    os64_dom_set_svg_measure(s->dom, s->options.svg_measure, s->options.opaque);
    os64_dom_set_hit(s->dom, s->options.hit, s->options.opaque);
    os64_dom_set_text_rects(s->dom, s->options.text_rects, s->options.opaque);
    os64_dom_set_intersections(s->dom, s->options.intersections, s->options.opaque);
    os64_dom_set_resizes(s->dom, s->options.resizes, s->options.opaque);
    if (s->options.view.read != NULL)
        os64_dom_set_view(s->dom, &s->options.view);
    os64_dom_set_computed(s->dom, s->options.computed, s->options.opaque);
    os64_dom_set_text_style(s->dom, s->options.text_style, s->options.opaque);
    os64_dom_set_style_generation(s->dom, s->options.style_generation, s->options.opaque);
    os64_dom_set_images(s->dom,&s->options.images);
    os64_dom_set_draw_image_observer(s->dom,s->options.draw_image_observer,s->options.opaque);
    if (root) {
        os64_dom_set_media(s->dom, &s->options.media);
        if (s->options.media_source)
            os64_dom_set_fed(s->dom, &s->options.fed);
        if (s->options.fullscreen.enter != NULL)
            os64_dom_set_fullscreen(s->dom, &s->options.fullscreen);
    } else {
        // Web Audio checks the gesture on this Window. The parent's
        // media element sessions and activation belong to its document.
        os64_dom_set_media(s->dom, &(os64_dom_media_provider_t){
            .opaque=s, .activated=frame_media_activated
        });
    }
    os64_dom_set_user_activation(s->dom, &(os64_dom_user_activation_t){
        .opaque = s, .state = user_activation_state
    });
    os64_dom_set_text(s->dom,&s->options.canvas_text);
    if (root && s->options.history.update != NULL)
        os64_dom_set_history(s->dom, &s->options.history);
    if (s->options.css_animations.count != NULL)
        os64_dom_set_css_animations(s->dom, &s->options.css_animations);
    if (s->options.timer_sites)
        (void)os64_dom_timer_sites(s->dom, true);
}

// The providers of what the document asks of the network and the store:
// its user agent, its cookies, its storage, its record's census of missing
// globals, its requests, the windows it opens and the workers it starts.
static void binding_services(yonder_scripts_t *s)
{
    if (s->options.windows.open != NULL)
        os64_dom_set_windows(s->dom, &s->options.windows);
    if (s->options.workers.start != NULL)
        os64_dom_set_workers(s->dom, &s->options.workers);
    os64_dom_set_user_agent(s->dom, s->user_agent, s->user_agent_opaque);
    os64_dom_set_cookies(s->dom, &s->cookies);
    if (s->options.storage != NULL) {
        const os64_dom_storage_t local = {local_identity, local_load, local_commit, s};
        const os64_dom_storage_t session = {session_identity, session_load, session_commit, s};
        os64_dom_set_storage(s->dom, OS64_DOM_STORAGE_LOCAL, &local);
        os64_dom_set_storage(s->dom, OS64_DOM_STORAGE_SESSION, &session);
    }
    if (s->options.diag != NULL) {
        os64_dom_set_global_miss(s->dom, global_missed, s);
        os64_dom_set_member_miss(s->dom, member_missed, s);
        os64_dom_set_member_listed(s->dom, member_listed, s);
        os64_dom_set_global_asked(s->dom, global_asked, s);
        os64_dom_set_member_asked(s->dom, member_asked, s);
    }
    if (s->options.request != NULL) {
        const os64_dom_network_t network = {net_start, net_cancel, net_run, net_release, s, net_more,
                                            s->options.leave != NULL ? net_leave : NULL};
        os64_dom_set_network(s->dom, &network);
    }
}

static bool navigation_snapshot(void *opaque, os64_dom_t *source, os64_dom_t *target,
                                os64_dom_frame_nav_snapshot_t *out);
static bool navigation_allow(void *opaque, const os64_dom_frame_nav_request_t *r, os64_dom_frame_nav_phase_t phase);

// The runtime and its binding, made at the page's first need of script;
// with `frames` on, the binding in a cluster of its own and its root context
// (frames_admit, frames_root). The document and its state join that cluster
// then as its first member, which they may do with the parser, the trees'
// pins and the models already borrowing them (os64_html_group_check,
// os64_page_state_group_check). The heap
// is the host's (options.memory_bytes, yonder.conf's script_memory_mb), else
// libjs's standalone profile, and so is the binding's budget
// (options.dom_bytes, libdom's share of page_memory_mb), else libdom's
// default; source is yonder's own limit
// (SCRIPT_SOURCE_MAX), which the fetches refuse past by a body's bytes and
// the runtime by its decoded text, which can be longer. The stack
// is the engine's share of yonder's window thread, which layout shares
// (SCRIPT_STACK.md): the thread's size, read once, less layout's headroom
// (yonder_script_stack_limit). The deadline is the page's task budget, and
// the job cap a backstop only: a job costs time, which the deadline already
// bounds. Teardown reclaims and reports a leak rather than ending the window
// (DOM_D8.md). A member makes nothing: its frame's admission bound its
// document in the root's runtime, so it answers whether that binding still
// serves; one that does not is ended by its caller's retire, which for a
// member touches nothing of the root's.
static void focus_born(yonder_scripts_t *s, bool adopt);
static bool ensure_runtime(yonder_scripts_t *s, os64_js_outcome_t *out)
{
    static size_t engine_stack;
    if (s->frame != NULL) {
        if (!s->dead && yonder_frame_serves(s->frame))
            return true;
        out->status = OS64_JS_HOST_FAILURE;
        os64_strcopy(out->message, sizeof(out->message), "the frame's window is gone");
        return false;
    }
    if (s->runtime != NULL)
        return true;
    if (engine_stack == 0)
        engine_stack = yonder_script_stack_limit(own_stack_bytes());
    os64_js_config_t config = {os64_js_default_limits()};
    config.limits.stack_bytes = engine_stack;
    config.limits.source_bytes = SCRIPT_SOURCE_MAX;
    if (s->options.memory_bytes != 0)
        config.limits.memory_bytes = s->options.memory_bytes;
    config.limits.execution_ms = s->options.execution_ms;
    config.limits.jobs_per_turn = (uint64_t)1 << 20;
    if (os64_js_create_with_teardown(&config, OS64_JS_TEARDOWN_RECLAIM, OS64_JS_ABI_ID,
                                     &s->runtime, out) != OS64_JS_OK)
        return false;
    if (s->options.task_marker) {
        // A replacement runtime can reuse the same allocation.
        static uint64_t serial;
        if (os64_js_marker_set(s->runtime, s->options.task_marker, s->options.task_phase) == OS64_JS_OK &&
            os64_js_marker_measure(s->runtime, s->options.task_metrics) == OS64_JS_OK)
            s->measured_runtime = ++serial;
    }
    // The ledger from the first compile on; one that cannot be had leaves
    // the page unmeasured, never unrun.
    if (s->options.ledger)
        (void)os64_js_ledger_enable(s->runtime, s->options.ledger_profile ? OS64_JS_LEDGER_PROFILE : 0,
                                    s->options.ledger_sample_ticks);
    /* The browser-settings constructor opens an installation task, and so
     * does the cluster's. Facilities requiring an unused realm must be
     * installed before that task begins. */
    bool early = s->options.browser_jobs || s->options.frames;
    const os64_dom_realm_birth_t birth = realm_birth(s);
    if (early && !realm_born(s->runtime, &birth, out))
        return false;
    os64_dom_options_t options;
    binding_options(s, &options);
    if (s->options.frames) {
        if (!frames_admit(s, &options, out))
            return false;
    } else {
        s->dom = os64_dom_create_with_audio_renderer(s->runtime, s->doc, s->state, &options,
            s->options.browser_jobs, s->options.web_audio, s->options.audio_live, out);
    }
    binding_presenters(s);
    // The state the session gave the document before there was a binding
    // to tell (a traversal's or a reload's entry): a binding that cannot
    // take it is not built, so the page never reads a state the window
    // does not have.
    if (s->dom != NULL && s->entry_state != NULL &&
        !os64_dom_history_moved(s->dom, s->url, s->entry_state, os64_strlen(s->entry_state))) {
        out->status = OS64_JS_HOST_FAILURE;
        return false;
    }
    os64_free(s->entry_state);
    s->entry_state = NULL;
    binding_services(s);
    if (s->dom == NULL || (!early && !realm_born(s->runtime, &birth, out))) {
        // A runtime a binding could not be built in is not evaluated again.
        out->status = OS64_JS_HOST_FAILURE;
        return false;
    }
    // A window a script opened says so, at every top document.
    os64_dom_link_t parent = OS64_DOM_NO_LINK;
    uint32_t opened_flags = 0;
    bool opened = s->options.opened != NULL && s->options.opened(s->options.opaque, &parent, &opened_flags);
    // The root context last, with every provider in place and before any
    // author script runs in the realm, which the door asks of its host.
    if (s->options.frames && !frames_root(s, out))
        return false;
    // THE WINDOW'S NAME, taken from the window before any author script and
    // given to the store the binding uses, the root context's or, with
    // frames off, the binding's own: yonder makes a cluster for each top
    // document, so this is how the name survives its navigations. Once
    // taken it is this binding's, whatever the set answers, and a set that
    // fails (no memory) leaves the document's name "": the page is still
    // shown (yonder.c § The window's name).
    if (s->options.window_name_take != NULL) {
        size_t length = 0;
        char *name = s->options.window_name_take(s->options.opaque, &length);
        s->window_named = true;
        if (name != NULL && os64_dom_window_name_set(s->dom, name, length) != OS64_JS_OK)
            os64_debug_log("yonder: the window's name did not fit; the page reads it empty");
        os64_free(name);
    }
    // The host's hook, once the root context is made: it is asked only from
    // a script's read of a frame, and a script runs only in a runtime this
    // has made, so the root's runtime, binding and context exist whenever
    // the hook runs; after retire no script of the page runs to ask.
    if (s->options.frames && s->options.frame_wanted != NULL &&
        os64_dom_frames_wanted(s->kept->cluster, s->options.frame_wanted, s->options.opaque, out) != OS64_JS_OK)
        return false;
    // The navigation policy, before any author script can ask (§ The
    // navigation policy): without one libdom refuses every request.
    if (s->options.frames) {
        os64_dom_frame_nav_policy_t policy = {s, navigation_snapshot, navigation_allow};
        if (os64_dom_frames_navigation_policy(s->kept->cluster, &policy, out) != OS64_JS_OK)
            return false;
    }
    // The opened window's birth (dom/windows.h), before any author script:
    // what `opener`, `close()` and the bars answer. A binding that will not
    // take it runs as an ordinary window's, which the log says.
    if (opened) {
        os64_js_outcome_t born;
        if (os64_dom_window_opened(s->dom, parent, opened_flags, &born) != OS64_JS_OK)
            os64_debug_log("yonder: an opened window's document was not told it was opened");
    }
    // The module map comes with the runtime, so a classic script's
    // dynamic import() has its loader; a map that cannot be made leaves
    // the page's modules failing, not its classic scripts.
    if (s->options.modern)
        s->modules = module_map_new(s);
    // The window's focus, before any author script: a binding is never born
    // not knowing where the person left it (a field focused before the
    // page's first script, an on<type> attribute's first event). A binding
    // made for a person's move takes the move as its first word instead.
    focus_born(s, !s->focus_moving);
    return true;
}

// A binding's first knowledge of the window's focus (scripts.h
// window_word, keyboard_at): the word, so a binding born while the window
// is without the focus holds its first focus as :focus-within alone and
// sends nothing for it, then the binding's first word on the focus
// (os64_dom_focus_adopt), which clears the bits yonder wrote bare: the
// keyboard's element taken with no events when `adopt`, else none, for a
// binding whose first word is the person's move it was made for, which
// would otherwise focus one element while another kept the bare bits.
// Telling the window's word first is what keeps the adopted element
// unlit; with nothing focused yet it runs no task.
static void focus_born(yonder_scripts_t *s, bool adopt)
{
    if (s->options.window_word != NULL && !s->options.window_word(s->options.opaque)) {
        os64_js_outcome_t told;
        bool ran = false;
        (void)os64_dom_window_focus(s->dom, false, &ran, &told);
    }
    const os64_html_node_t *at = NULL;
    if (adopt && s->options.keyboard_at != NULL)
        at = s->options.keyboard_at(s->options.opaque);
    (void)os64_dom_focus_adopt(s->dom, at);
}

static char *keep(const char *text);

// A navigation timing whose origin is now, with no milestone yet: a
// document whose navigation did not say when it began.
static void timing_begun(os64_dom_timing_t *t)
{
    t->origin_us = now_us(NULL);
    os64_time_t wall;
    if (os64_time(&wall) == 0 && wall.ticks_per_second != 0)
        t->origin_epoch_us = wall.epoch * 1000000 +
            (int64_t)((uint64_t)wall.ticks_into_second * 1000000 / wall.ticks_per_second);
    for (int i = 0; i < OS64_DOM_TIMING_COUNT; i++)
        t->at[i] = OS64_DOM_TIMING_NOT_YET;
}

yonder_scripts_t *yonder_scripts_new(os64_html_document_t *doc, os64_page_state_t *state,
                                     const yonder_scripts_options_t *options)
{
    if (doc == NULL || state == NULL || options == NULL || os64_page_state_document(state) != doc)
        return NULL;
    yonder_scripts_t *s = os64_calloc(1, sizeof(*s));
    if (s == NULL)
        return NULL;
    s->doc = doc;
    s->state = state;
    s->activated_us = -1;
    s->living_next = s_living;
    s_living = s;
    s->options = *options;
    s->options.policies = way_csp_hold(options->policies);
    s->window_serial = options->serial;
    s->blobs = os64_dom_blob_store_new(0);
    s->options.url = NULL;
    s->options.timing = NULL;
    s->options.referrer = NULL;
    // A referrer that cannot be kept is none: the page reads "" rather
    // than a page that is not its own.
    s->referrer = keep(options->referrer);
    s->url_cut = os64_strcopy(s->url, sizeof(s->url), options->url != NULL ? options->url : "about:blank") >=
                 sizeof(s->url);
    s->blocking = -1;
    s->inside_top = -1;
    s->running = -1;
    s->task_us = -1;
    if (options->timing != NULL) {
        s->timing = *options->timing;
    } else {
        // No navigation said when it began: the host's making is the origin.
        timing_begun(&s->timing);
    }
    return s;
}

os64_dom_geometry_stats_t yonder_scripts_geometry_stats(yonder_scripts_t *s, bool reset)
{
    if (s == NULL)
        return (os64_dom_geometry_stats_t){0};
    if (s->dom != NULL)
        return os64_dom_geometry_stats(s->dom, reset);
    os64_dom_geometry_stats_t result = s->last_geometry_stats;
    if (reset)
        s->last_geometry_stats = (os64_dom_geometry_stats_t){0};
    return result;
}

static void member_free(yonder_scripts_t *m);

void yonder_scripts_free(yonder_scripts_t *s)
{
    // A member goes with its frame (yonder_frame_free).
    if (s == NULL || member_refused(s))
        return;
    for (yonder_scripts_t **at = &s_living; *at != NULL; at = &(*at)->living_next)
        if (*at == s) {
            *at = s->living_next;
            break;
        }
    retire(s);
    // Trees laid out with its effects may still stand (a page's tree goes
    // after its scripts): the drained binding waits for the last of them.
    bool standing = marks_standing(&s->marks);
    // A binding no tree could be followed for (pinned), or with no room
    // to wait, is kept: no moment is known to be safe to free it. A
    // cluster's binding waits in its Kept entry, below.
    if (s->kept != NULL) {
        s->kept->dom = s->retired_dom;
        s->kept->marks = s->marks;
    } else if (!standing) {
        os64_dom_free(s->retired_dom);
    } else if (s->retired_dom != NULL && !s->marks.pinned) {
        Orphan *o = os64_calloc(1, sizeof(*o));
        if (o != NULL) {
            o->dom = s->retired_dom;
            o->marks = s->marks;
            o->next = s_orphans;
            s_orphans = o;
        }
    }
    for (uint32_t i = 0; i < s->count; i++) {
        release_item(s, &s->items[i]);
        os64_free(s->items[i].address);
        os64_free(s->items[i].base);
    }
    os64_free(s->items);
    os64_free(s->ready);
    for (uint32_t i = s->owed_next; i < s->owed_count; i++)
        os64_html_release(s->doc, s->owed[i].node);
    os64_free(s->owed);
    yonder_modules_free(s->modules);
    os64_free(s->entry_state);
    os64_free(s->referrer);
    // After the binding, whose finalizers release the entries its objects
    // held; a retired binding kept for a standing tree only ever releases
    // entries, which outlive the store, and never names, takes or revokes
    // one (its windows ended at the retire, and no context of its cluster
    // changes after it).
    os64_dom_blob_store_free(s->blobs);
    // Its frames' hosts are their Pages' (retire left each DONE or DEAD, and
    // each member ended), so they are only let go of here.
    while (s->frames != NULL) {
        yonder_frame_t *f = s->frames;
        s->frames = f->next;
        f->root = NULL;
        f->next = NULL;
        if (f->own != NULL)
            f->own->root = NULL;
    }
    while (s->orphans != NULL) {
        yonder_scripts_t *m = s->orphans;
        s->orphans = m->orphan_next;
        member_free(m);
    }
    // Last, once every hold this host had on the document is released: the
    // cluster may free the document now, if the page has let go of it.
    Kept *kept = s->kept;
    way_csp_release(s->options.policies);
    os64_free(s);
    if (kept != NULL) {
        kept->host_gone = true;
        kept_settle(kept);
    }
}

void yonder_scripts_document_free(os64_html_document_t *doc, os64_page_state_t *state)
{
    for (Kept *k = s_kept; k != NULL; k = k->next)
        if (k->owned && ((doc != NULL && k->doc == doc) || (state != NULL && k->state == state))) {
            k->page_gone = true;
            kept_settle(k);
            return;
        }
    os64_page_state_free(state);
    os64_html_document_free(doc);
}

os64_dom_context_t *yonder_scripts_context(const yonder_scripts_t *s)
{
    return s != NULL ? s->context : NULL;
}

os64_dom_t *yonder_scripts_binding(const yonder_scripts_t *s)
{
    return s != NULL ? s->dom : NULL;
}

uint64_t yonder_scripts_frames_removed(const yonder_scripts_t *s)
{
    return s != NULL && s->kept != NULL && !s->dead ? os64_dom_cluster_frames_removed(s->kept->cluster) : 0;
}

uint64_t yonder_scripts_quiet_acts(const yonder_scripts_t *s)
{
    return s != NULL && s->kept != NULL && !s->dead ? os64_dom_cluster_quiet_acts(s->kept->cluster) : 0;
}

bool yonder_scripts_frames_failed(const yonder_scripts_t *s)
{
    return s != NULL && s->frames_failed && !s->dead;
}

// ── The navigation policy (dom/frames.h § NAVIGATION; IFRAME.md § As built, F.7.22)
//
// libdom makes a request of every ask to navigate a context but a
// document's of itself at the top, and refuses all of them while no policy
// is set; this is the page's, set with its root context (ensure_runtime).
// Its opaque is the root host. libdom asks it only from a script's ask and
// from the frames' turn's take, and neither happens once the root has
// retired: the drained cluster runs no script and refuses the take.
//
// THE RULE (HTML's "familiar with"): a source may
// navigate its own context, and any target that is, or has above it, a
// document of the source's origin (a source that is itself above the
// target is such a document). Chromium and Firefox add one refusal: a
// frame of another origin than the top page navigates it only with the
// person's transient activation, which the snapshot carries from the
// source, unless it is sandboxed with `allow-top-navigation`, which Chrome
// takes as that permission. A sandboxed source is held to its sandbox first
// (yonder_may_navigate's steps). A refusal is a SecurityError at the call
// (libdom's) and one counted FAILED line a kind on the root's record, never
// one a call: a source or a target that is no live window of the page (the
// snapshot's), a target the source's sandbox forbids, a target the source
// is not familiar with, the top page without the person's activation. The
// rule is applied at the ask and at no later
// point (A REQUEST OUTLIVES ITS SOURCE, frames.h § NAVIGATION). A request
// the take drops (its target's document has changed since the ask) is one
// counted line a kind too, so a lost ask is seen on the record.

// The host acting for `binding`: the root's own, or a live frame's member.
// NULL for a binding of no window this page holds.
static yonder_scripts_t *host_of_binding(yonder_scripts_t *s, const os64_dom_t *binding)
{
    if (binding == NULL)
        return NULL;
    if (s->dom == binding)
        return s;
    for (struct yonder_frame *f = s->frames; f != NULL; f = f->next)
        if (f->state == FRAME_LIVE && f->binding == binding)
            return f->own;
    return NULL;
}

// One window's sticky and transient activation, from `now`.
static void activation_mark(yonder_scripts_t *h, int64_t now)
{
    h->activated = true;
    h->activated_us = now;
}

// The activation notification, for the person's input that reached `s`'s
// window now, as Chrome 159 spreads it (HTML's reaches the same-origin
// windows below the document alone): that window, each window above it
// whatever its origin, and every window of the page whose origin is the
// same as its own (compared as origins, so an opaque origin matches only
// itself and two sandboxed siblings never activate each other). Only LIVE frames' hosts
// are marked: a removed or departing frame's window is no longer the
// page's, and its kept navigator.userActivation reads false through its
// detached binding.
static void activation_notify(yonder_scripts_t *s)
{
    int64_t now = (int64_t)yonder_now_us();
    activation_mark(s, now);
    yonder_scripts_t *t = top(s);
    if (s->context != NULL)
        for (os64_dom_context_t *c = os64_dom_context_parent(s->context); c != NULL;
             c = os64_dom_context_parent(c)) {
            yonder_scripts_t *h = host_of_binding(t, os64_dom_context_active(c, os64_dom_context_generation(c)));
            if (h != NULL)
                activation_mark(h, now);
        }
    yonder_scripts_activation_notify_origin(t, &s->origin);
}

bool yonder_scripts_activation_transient(const yonder_scripts_t *s)
{
    return s != NULL && s->activated_us >= 0 && yonder_now_us() - s->activated_us <= YONDER_ACTIVATION_US;
}

void yonder_scripts_say_no(yonder_scripts_t *s)
{
    if (s != NULL)
        s->said_no = true;
}

bool yonder_scripts_said_no(const yonder_scripts_t *s)
{
    return s != NULL && s->said_no;
}

bool yonder_sandbox_lets_navigate(uint32_t word, yonder_nav_to_t to, bool activated)
{
    if (!(word & WAY_SANDBOX_NAVIGATION))
        return true;
    switch (to) {
    case YONDER_NAV_SELF:
    case YONDER_NAV_DESCENDANT:
    case YONDER_NAV_OPENED:
        return true;
    case YONDER_NAV_TOP:
        return !(word & WAY_SANDBOX_TOP) || (!(word & WAY_SANDBOX_TOP_USER) && activated);
    case YONDER_NAV_OTHER:
        break;
    }
    return false;
}

// THE RULE's steps: the sandbox's gate refuses what the source's word
// forbids; a sandboxed source whose word lets it navigate the top without
// the person's act (WAY_SANDBOX_TOP clear) may do so whatever its origin,
// the token being that permission, as Chrome 159 honours it; everything
// else is its own, a familiar one, or the top with the activation.
yonder_nav_verdict_t yonder_may_navigate(uint32_t word, yonder_nav_to_t to, bool activated, bool familiar)
{
    if (!yonder_sandbox_lets_navigate(word, to, activated))
        return YONDER_NAV_SANDBOXED;
    if (to == YONDER_NAV_SELF || familiar)
        return YONDER_NAV_ALLOWED;
    if (to == YONDER_NAV_TOP)
        return activated || (word != 0 && !(word & WAY_SANDBOX_TOP)) ? YONDER_NAV_ALLOWED : YONDER_NAV_TOP_UNACTIVATED;
    return YONDER_NAV_NOT_FAMILIAR;
}

const char *yonder_nav_refusal(yonder_nav_verdict_t verdict)
{
    switch (verdict) {
    case YONDER_NAV_ALLOWED:
        break;
    case YONDER_NAV_SANDBOXED:
        return "refused: a sandboxed document asked to navigate a window its sandbox does not allow it to";
    case YONDER_NAV_TOP_UNACTIVATED:
        return "refused: a frame of another origin asked the page to navigate without the person's activation";
    case YONDER_NAV_NOT_FAMILIAR:
        return "refused: a document asked to navigate a frame neither of its origin nor under one of its origin";
    }
    return "";
}

// What a request's target is to its source: its own context, one under it,
// the top (above every context of the window), or another.
static yonder_nav_to_t navigation_relation(const os64_dom_frame_nav_request_t *r)
{
    yonder_nav_to_t to = YONDER_NAV_OTHER;
    if (r->target_context == r->source_context)
        to = YONDER_NAV_SELF;
    else if (os64_dom_context_parent(r->target_context) == NULL)
        to = YONDER_NAV_TOP;
    else
        for (os64_dom_context_t *c = os64_dom_context_parent(r->target_context); c != NULL;
             c = os64_dom_context_parent(c))
            if (c == r->source_context)
                to = YONDER_NAV_DESCENDANT;
    return to;
}

// THE RULE for a script's request, its sandbox word the snapshot's
// `restrictions`, which libdom writes. A source that is no window here is
// familiar with nothing; the snapshot has refused it by then.
static yonder_nav_verdict_t navigation_verdict(yonder_scripts_t *s, const os64_dom_frame_nav_request_t *r)
{
    const yonder_scripts_t *source = host_of_binding(s, r->source);
    bool familiar = false;
    for (os64_dom_context_t *c = r->target_context; c != NULL && !familiar; c = os64_dom_context_parent(c)) {
        const yonder_scripts_t *h = host_of_binding(s, os64_dom_context_active(c, os64_dom_context_generation(c)));
        familiar = source != NULL && h != NULL && way_origin_same(&h->origin, &source->origin);
    }
    return yonder_may_navigate((uint32_t)r->snapshot.restrictions, navigation_relation(r),
                               r->snapshot.transient_activation, familiar);
}

// The snapshot, at the ask: the source's activation, whether the target
// has loaded, and the source's address, origin, base and encryption (the
// options' navigation_source), which the request carries to its perform
// (its `restrictions`, the source's sandbox word, libdom writes after),
// so it is performed from the document that asked whatever becomes of
// that document's window before its turn. The source's authority is judged here
// and at no later point: a source allowed now and replaced, even by a
// document of another origin, before the frames' turn is still performed,
// from this record, as HTML starts a navigation at its ask; and no later
// point reads the source's window, so the document that replaces it lends
// the request nothing of its own. A source whose address does not fit the
// record is refused with its line.
// A source or a target that is no live window of this page is refused
// with its line. NOTHING REACHES THAT REFUSAL TODAY, and
// no case does: a frame stops being LIVE once its context is discarded,
// alone (frame_step) or with an ancestor's (frames_departed_with), and
// libdom's identity check, which runs before the snapshot, refuses an ask
// from or to a discarded context's document; otherwise only when its
// runtime has failed (frame_step) or the root retires (children_end),
// and neither runs script after.
// It becomes reachable when a window libdom still holds current is not
// LIVE in the root's frame list: a frame able to run script before it is
// LIVE, or LIVE ending before its context is discarded.
static bool navigation_snapshot(void *opaque, os64_dom_t *source, os64_dom_t *target,
                                os64_dom_frame_nav_snapshot_t *out)
{
    yonder_scripts_t *s = opaque;
    const yonder_scripts_t *from = host_of_binding(s, source), *to = host_of_binding(s, target);
    if (from == NULL || to == NULL) {
        yonder_diag_failed(s->options.diag, "navigation",
            from == NULL ? "refused: the asking document's window is gone"
                         : "refused: the window asked to navigate is gone");
        return false;
    }
    bool fits = s->options.navigation_source != NULL
        ? s->options.navigation_source(s->options.opaque, from, out)
        : os64_strcopy(out->source_url, sizeof(out->source_url), from->url) < sizeof(out->source_url) &&
          os64_strcopy(out->source_base, sizeof(out->source_base), from->url) < sizeof(out->source_base);
    if (!fits) {
        yonder_diag_failed(s->options.diag, "navigation",
            "refused: the asking document's address is too long to carry");
        return false;
    }
    if (s->options.navigation_source == NULL) {
        out->source_origin = from->origin;
        out->source_encrypted = false;
    }
    out->transient_activation = yonder_scripts_activation_transient(from);
    out->target_loaded = s->options.navigation_loaded == NULL || s->options.navigation_loaded(s->options.opaque, to);
    return true;
}

// At the ask, after a snapshot that found both windows, the verdict is
// said (a refusal's line; an acceptance marks the root, navs_owed, and the
// window is told of it for an older ask of its own, navigation_accepted).
// At the take the request is allowed as it stands: the ask judged it, and
// libdom hands the take a request naming its target alone (frames.h
// § NAVIGATION, A REQUEST OUTLIVES ITS SOURCE), which libdom has already
// checked is the document it was asked of.
static bool navigation_allow(void *opaque, const os64_dom_frame_nav_request_t *r, os64_dom_frame_nav_phase_t phase)
{
    yonder_scripts_t *s = opaque;
    if (phase != OS64_DOM_FRAME_NAV_ENQUEUE)
        return true;
    yonder_nav_verdict_t verdict = navigation_verdict(s, r);
    if (verdict == YONDER_NAV_ALLOWED) {
        s->navs_owed = true;
        if (s->options.navigation_accepted != NULL)
            s->options.navigation_accepted(s->options.opaque, host_of_binding(s, r->target),
                                           r->action == OS64_DOM_FRAME_NAV_RELOAD ? NULL : r->url);
        return true;
    }
    yonder_diag_failed(s->options.diag, "navigation", yonder_nav_refusal(verdict));
    return false;
}

// The take's copy, made inside libdom's dispatch, where nothing may be
// published: the frames' turn performs it after the dispatch returns.
typedef struct {
    yonder_scripts_t *root;
    yonder_navigation_t *out;
    bool taken;
} NavTake;

static void navigation_consume(void *opaque, const os64_dom_frame_nav_request_t *r)
{
    NavTake *take = opaque;
    yonder_navigation_t *out = take->out;
    out->action = r->action;
    out->replace = r->kind == OS64_DOM_NAVIGATE_REPLACE;
    out->activated = r->snapshot.transient_activation;
    os64_strcopy(out->url, sizeof(out->url), r->url);
    os64_strcopy(out->from, sizeof(out->from), r->snapshot.source_url);
    os64_strcopy(out->base, sizeof(out->base), r->snapshot.source_base);
    out->origin = r->snapshot.source_origin;
    out->asked_us = r->asked_us;
    out->encrypted = r->snapshot.source_encrypted;
    out->sandbox = (uint32_t)r->snapshot.restrictions;
    // The request's are lent for this call only.
    out->blob = os64_dom_blob_hold(r->blob);
    out->policies = way_csp_hold(r->policies);
    out->referrer_policy = r->referrer_policy;
    out->request_policy = r->request_policy;
    take->taken = true;
}

bool yonder_scripts_navigations_owed(const yonder_scripts_t *root)
{
    return root != NULL && root->navs_owed;
}

void yonder_scripts_navigations_clear(yonder_scripts_t *root)
{
    if (root != NULL)
        root->navs_owed = false;
}

bool yonder_scripts_navigation_take(yonder_scripts_t *root, os64_dom_context_t *context, yonder_navigation_t *out)
{
    if (root == NULL || context == NULL || member_refused(root) || root->dead || root->kept == NULL)
        return false;
    NavTake take = {root, out, false};
    os64_js_outcome_t outcome;
    os64_memset(&outcome, 0, sizeof(outcome));
    if (os64_dom_context_navigation_dispatch(context, navigation_consume, &take, &outcome) && take.taken)
        return true;
    // libdom answers BAD_ARGUMENT for a request it held and let go: its
    // target's document has moved on, or the policy changed, since the ask.
    // NOTHING REACHES THAT DROP TODAY: a request waits only until its
    // task's frames' turn, the page sets its policy once (with its root
    // context) and never changes it, and in the turn a target's document
    // changes only by a commit that spends or lets go of its request first
    // (its own perform, its `src` followed) or takes its context with it
    // (an ancestor's, whose frames the walk then passes over, and which
    // the walk makes after theirs).
    // It becomes reachable when a request waits across a commit of its
    // target, as one held past its turn would.
    if (outcome.status == OS64_JS_BAD_ARGUMENT)
        yonder_diag_failed(root->options.diag, "navigation",
            "dropped at its turn: the document it was to navigate has changed since the ask");
    return false;
}

// The origin a frame's document is bound with: `origin` when it is a tuple,
// or an opaque one that already carries the cluster's token (an
// about:blank a script asked for is its asker's origin as bound, the same
// identity: yonder.c navigation_source); a new opaque token of the
// cluster's when it is opaque with none (a refused or failed load's empty
// document, a file:, whose mark it keeps, and the blank a file's document
// asks for, yonder.c frame_blank); and with no `origin`, the one
// an about:blank document inherits, its holder's (the root's for a frame
// of the root's document). False when the cluster gives no token.
static bool frame_origin(yonder_scripts_t *s, const yonder_frame_t *holder, const way_origin_t *origin,
                         way_origin_t *out)
{
    if (origin == NULL) {
        *out = holder != NULL ? holder->origin : s->origin;
        return true;
    }
    *out = *origin;
    return !out->opaque || out->id != 0 || os64_dom_cluster_opaque_origin_for(s->kept->cluster, out, out);
}

// The address a host's document.cookie is of: a member's whose cookies are
// its holder's, the address of that document (Scripts.requester); any
// other's, its own.
static const char *requester_address(const yonder_scripts_t *s)
{
    return s->requester != NULL ? s->requester : s->url;
}

// Member `m` of root `s`'s page asks as its frame's origin `bound`
// (frame_origin's): its requests are made from it, and a document whose
// cookies are its holder's (`holders`:
// yonder_frame_document_t.cookies_of_holder) has them of the address
// `holder`'s are of, or the root's. False on no memory for that address.
static bool member_asks_as(yonder_scripts_t *m, const yonder_scripts_t *s, const yonder_frame_t *holder,
                           bool holders, const way_origin_t *bound)
{
    m->origin = *bound;
    if (!holders)
        return true;
    m->requester = keep(requester_address(holder != NULL ? holder->own : s));
    return m->requester != NULL;
}

// A binding for member `m`'s document, a frame of root `s`'s page, bound
// with `origin` (frame_origin's), made with the member's options
// (binding_options), whether the document that holds the frame (`holder`'s,
// NULL for the root's) is a secure context, its clocks the window's and its
// navigation timing the member's, its realm born as the page's
// (realm_birth). CHILD_ACTIVE, shown
// in no context yet and with none of the providers set after a binding is
// made (member_bound gives them once it is shown); `why` says what a
// refusal was.
static os64_dom_child_t frame_binding(yonder_scripts_t *s, const yonder_frame_t *holder, yonder_scripts_t *m,
                                      const way_origin_t *origin, yonder_frame_why_t *why)
{
    os64_dom_options_t options;
    binding_options(m, &options);
    options.holder = os64_dom_secure_context(holder != NULL ? holder->binding : s->dom) ? OS64_DOM_HOLDER_SECURE
                                                                                         : OS64_DOM_HOLDER_INSECURE;
    os64_dom_installation_t installation = {.engine_headroom = OS64_DOM_CHILD_ENGINE_HEADROOM,
                                            .now_ms = now_ms(m), .now_us = yonder_now_us(), .timing = m->timing,
                                            .birth = realm_birth(s)};
    os64_js_outcome_t out;
    os64_dom_child_t child = os64_dom_create_child_with_origin_and_audio(s->kept->cluster, m->doc,
        m->state, &options, &installation, origin, m->options.web_audio, &out);
    *why = YONDER_FRAME_ADMITTED;
    if (child.state != OS64_DOM_CHILD_ACTIVE) {
        if (child.state == OS64_DOM_CHILD_RUNTIME_FAILED)
            s->frames_failed = true;
        // An unconsumed admission refusal is the engine's headroom or the
        // native memory for the binding (yonder's cluster sets no other
        // limit); the headroom is asked after, since the runtime says which.
        bool refused = !child.consumed && out.status == OS64_JS_ADMISSION_REFUSED;
        *why = out.status == OS64_JS_REALM_LIMIT ? YONDER_FRAME_LIMIT
             : refused && os64_js_heap_headroom(runtime_of(s)) < OS64_DOM_CHILD_ENGINE_HEADROOM ? YONDER_FRAME_MEMORY
             : YONDER_FRAME_FAILED;
    }
    return child;
}

// A MEMBER HOST for a frame of `root`'s page, its document `doc` at `url`
// (F7C2's note § 1), acting for `document`: the root's options, copied,
// with the frame's serial, referrer, fallback base, encryption and
// Last-Modified, its readiness "interactive" for a document already parsed
// and "complete" for one whose load has begun, and every provider the root
// gives its page's document (`options.opaque`, and the view's, the images',
// the canvas text's and the CSS animations' when they are that document)
// given the frame's, the view's size told by what its scripts read
// (os64_dom_view_provider_t.told_by_reads); its cookies the root's door
// with the member in the root host's
// place, so they are of the address the frame's document asks as
// (yonder_scripts_requester, set once its origin is bound: member_asks_as);
// its navigation timing
// the document's (yonder_frame_document_t.timing), else begun now. Its
// binding is made by frame_binding and its context given it
// when its frame's is made. NULL on no memory, before anything is bound.
static yonder_scripts_t *member_new(yonder_scripts_t *root, yonder_frame_t *f, os64_html_document_t *doc,
                                    os64_page_state_t *state, const char *url, const yonder_frame_document_t *document)
{
    yonder_scripts_t *m = os64_calloc(1, sizeof(*m));
    if (m == NULL)
        return NULL;
    m->referrer = keep(document != NULL ? document->referrer : NULL);
    m->base = keep(document != NULL ? document->base : NULL);
    if (document != NULL && ((document->referrer != NULL && m->referrer == NULL) ||
                             (document->base != NULL && m->base == NULL))) {
        os64_free(m->referrer);
        os64_free(m->base);
        os64_free(m);
        return NULL;
    }
    m->options = root->options;
    m->options.serial = document != NULL ? document->serial : 0;
    m->window_serial = m->options.serial;
    m->options.encrypted = document != NULL && document->encrypted;
    m->options.sandbox = document != NULL ? document->sandbox : 0;
    m->options.policies = document != NULL ? way_csp_hold(document->policies) : NULL;
    m->options.referrer_policy = document != NULL ? document->referrer_policy : WAY_POLICY_UNSAID;
    m->options.policies_asked = document != NULL && document->policies_asked;
    m->options.response_status = document != NULL ? document->response_status : 0;
    // The root's response's word, which is not its frames'. No event of a
    // leaving is dispatched in a frame (DEBTS.md).
    m->options.unload_refused = false;
    m->options.last_modified = document != NULL ? document->last_modified : 0;
    m->readiness = document == NULL  ? OS64_DOM_LOADING
                 : document->loaded  ? OS64_DOM_COMPLETE
                 : document->parsed  ? OS64_DOM_INTERACTIVE
                                     : OS64_DOM_LOADING;
    void *page = root->options.opaque;
    m->options.opaque = doc;
    if (m->options.view.opaque == page)
        m->options.view.opaque = doc;
    // A frame's first answers may come before its box is known (yonder.c's
    // frame_view): what its scripts read is what the view step compares.
    m->options.view.told_by_reads = true;
    if (m->options.images.opaque == page)
        m->options.images.opaque = doc;
    if (m->options.canvas_text.opaque == page)
        m->options.canvas_text.opaque = doc;
    if (m->options.css_animations.opaque == page)
        m->options.css_animations.opaque = doc;
    m->cookies = root->cookies;
    if (m->cookies.opaque == root)
        m->cookies.opaque = m;
    m->user_agent = root->user_agent;
    m->user_agent_opaque = root->user_agent_opaque;
    m->root = root;
    m->frame = f;
    m->doc = doc;
    m->state = state;
    m->blocking = -1;
    m->inside_top = -1;
    m->running = -1;
    m->task_us = -1;
    m->activated_us = -1;
    if (document != NULL && document->timing != NULL)
        m->timing = *document->timing;
    else
        timing_begun(&m->timing);
    m->url_cut = os64_strcopy(m->url, sizeof(m->url), url != NULL ? url : "about:blank") >= sizeof(m->url);
    return m;
}

// The member's binding, shown in `context`: its providers given it, the
// member's to answer from now on. Only once the binding is shown, so a
// binding refused a context, which stays departed and unfinished until the
// cluster drains, holds none of them; a binding's finish commits its
// storage and cancels its requests through them, so the member outlives
// every finish of a binding it was given.
// With the Modern Web surface on, its module map is made here, at once and
// not at its first module: libjs lets a realm be given its loader only
// before it has evaluated script while the runtime runs, so a map made at
// a later need could never serve an import() made after the frame's first
// classic script. A map that cannot be made leaves the document's modules
// failing, as a root's does (ensure_modules tries again for each).
static yonder_modules_t *module_map_new(yonder_scripts_t *s);
static void member_bound(yonder_scripts_t *m, const os64_dom_child_t *child, os64_dom_context_t *context)
{
    m->dom = child->binding;
    m->realm = child->realm;
    m->context = context;
    binding_presenters(m);
    binding_services(m);
    if (m->root->leaving)
        os64_dom_leaving(m->dom);
    if (m->options.modern)
        m->modules = module_map_new(m);
    // The window's focus, as a root's binding takes it (ensure_runtime): a
    // frame's field focused before its frame had a host keeps the keyboard.
    focus_born(m, true);
}

// A member ended and its storage freed. Its map is dropped here when no
// earlier step dropped it: the member is freed once its binding is
// finished, or after its root's retire dropped every member's map.
static void member_free(yonder_scripts_t *m)
{
    if (m == NULL)
        return;
    member_end(m);
    yonder_modules_drop(m->modules);
    yonder_modules_free(m->modules);
    // A tree of its that still stands keeps its entry, which goes with
    // the last of them (tree_gone) or with the cluster.
    if (m->trees != NULL) {
        m->trees->member = NULL;
        if (!marks_standing(&m->trees->marks))
            member_trees_free(m->trees);
        m->trees = NULL;
    }
    // A member whose tree found no entry: every tree laid out with a member
    // is its frame Page's, shown or measured, and the Page drops them as it
    // leaves its document, before it lets go of the member, so none is left
    // to read what the binding held for them. That is released, and the
    // cluster no longer waits for the member.
    if (m->refused_in != NULL) {
        Kept *k = m->refused_in;
        m->refused_in = NULL;
        os64_dom_effects_release(m->refused_dom, UINT64_MAX);
        k->members_refused--;
        kept_settle(k);
    }
    for (uint32_t i = 0; i < m->count; i++) {
        release_item(m, &m->items[i]);
        os64_free(m->items[i].address);
        os64_free(m->items[i].base);
    }
    os64_free(m->items);
    os64_free(m->ready);
    os64_free(m->owed);
    os64_free(m->entry_state);
    os64_free(m->referrer);
    os64_free(m->base);
    os64_free(m->requester);
    way_csp_release(m->options.policies);
    os64_free(m);
}

yonder_frame_admission_t yonder_frame_admit(yonder_scripts_t *s, yonder_frame_t *holder, os64_html_document_t *doc,
                                            os64_page_state_t *state, const os64_html_node_t *element,
                                            const char *url, const way_origin_t *origin,
                                            const yonder_frame_document_t *document)
{
    yonder_frame_admission_t result = {NULL, YONDER_FRAME_FAILED, false};
    if (s == NULL || s->dead || s->context == NULL || (holder != NULL && holder->state != FRAME_LIVE))
        return result;
    yonder_frame_t *f = os64_calloc(1, sizeof(*f));
    if (f == NULL)
        return result;
    f->own = member_new(s, f, doc, state, url, document);
    bool holders = origin == NULL || (document != NULL && document->cookies_of_holder);
    if (f->own == NULL || !frame_origin(s, holder, origin, &f->origin) ||
        !member_asks_as(f->own, s, holder, holders, &f->origin)) {
        member_free(f->own);
        os64_free(f);
        return result;
    }
    os64_dom_child_t child = frame_binding(s, holder, f->own, &f->origin, &result.why);
    result.consumed = child.consumed;
    if (child.state != OS64_DOM_CHILD_ACTIVE) {
        member_free(f->own);
        os64_free(f);
        return result;
    }
    os64_js_outcome_t out;
    os64_dom_context_t *parent = holder != NULL ? holder->context : s->context;
    const char *named = document != NULL ? document->name : NULL;
    os64_dom_context_result_t made = document != NULL && document->initial
        ? os64_dom_context_create_initial(s->kept->cluster, parent, child.binding, element, named, &out)
        : os64_dom_context_create(s->kept->cluster, parent, child.binding, element, named, &out);
    if (made.context == NULL) {
        // The binding shows nothing and never will: departed, unless the
        // door did that with the context it consumed. Admission runs with
        // script on the stack, where a finish answers BUSY (frames.h), so
        // the binding stays departed and unfinished, its realm slot the
        // cluster's, until the cluster drains at the root's retire; its
        // member, the host it was made with, waits for that with the root
        // (orphans).
        member_end(f->own);
        f->own->orphan_next = s->orphans;
        s->orphans = f->own;
        os64_free(f);
        result.why = out.status == OS64_JS_REALM_LIMIT ? YONDER_FRAME_LIMIT : YONDER_FRAME_FAILED;
        if (!made.consumed) {
            os64_js_outcome_t gone;
            (void)os64_dom_depart(child.binding, &gone);
        }
        return result;
    }
    f->root = s;
    f->binding = child.binding;
    f->context = made.context;
    f->generation = os64_dom_context_generation(made.context);
    f->state = FRAME_LIVE;
    member_bound(f->own, &child, f->context);
    yonder_frame_t **last = &s->frames;
    while (*last != NULL)
        last = &(*last)->next;
    *last = f;
    result.frame = f;
    result.why = YONDER_FRAME_ADMITTED;
    return result;
}

yonder_frame_admission_t yonder_frame_navigate(yonder_frame_t *f, yonder_frame_t *holder, os64_html_document_t *doc,
                                               os64_page_state_t *state, const char *url, const way_origin_t *origin,
                                               const yonder_frame_document_t *document)
{
    yonder_frame_admission_t result = {NULL, YONDER_FRAME_FAILED, false};
    yonder_scripts_t *s = f != NULL ? f->root : NULL;
    if (s == NULL || s->dead || f->state != FRAME_LIVE || (holder != NULL && holder->state != FRAME_LIVE))
        return result;
    // The new document's member first, so no memory for it refuses the
    // navigation before anything is bound.
    way_origin_t bound;
    os64_dom_child_t child = {0};
    yonder_scripts_t *next = member_new(s, f, doc, state, url, document);
    bool holders = origin == NULL || (document != NULL && document->cookies_of_holder);
    if (next != NULL && frame_origin(s, holder, origin, &bound) && member_asks_as(next, s, holder, holders, &bound))
        child = frame_binding(s, holder, next, &bound, &result.why);
    result.consumed = child.consumed;
    os64_js_outcome_t out;
    os64_dom_t *old = f->binding;
    if (child.state == OS64_DOM_CHILD_ACTIVE &&
        os64_dom_context_replace(f->context, f->generation, child.binding, &out) == OS64_JS_OK) {
        // The outgoing binding was departed by the replace, and its frames'
        // with their contexts; this host has no provider storage of its own
        // to keep for it, so it is finished now, the engine idle. The old
        // document's member ends before the finish and is freed after it,
        // since the finish reaches the providers it was given; a finish
        // that did not answer OK leaves the binding unfinished, holding
        // them, so its member waits for the root's retire (orphans), as a
        // refused candidate's does below.
        yonder_scripts_t *gone = f->own;
        member_end(gone);
        f->own = next;
        f->binding = child.binding;
        f->generation = os64_dom_context_generation(f->context);
        f->origin = bound;
        member_bound(next, &child, f->context);
        frames_departed_with(s);
        if (os64_dom_depart_finish(old, &out) == OS64_JS_OK) {
            member_free(gone);
        } else {
            s->frames_failed = true;
            gone->orphan_next = s->orphans;
            s->orphans = gone;
        }
        result.frame = f;
        result.why = YONDER_FRAME_ADMITTED;
        return result;
    }
    // Refused: the candidate, if one was made, shows nothing and is
    // departed; the frame's context is discarded, so its window reads
    // closed, and the document goes on without a binding, as a frame
    // refused its first window does.
    // A candidate whose finish did not answer OK keeps its member, the host
    // it was made with, until the root's retire (orphans).
    bool finished = true;
    if (child.state == OS64_DOM_CHILD_ACTIVE) {
        if (result.why == YONDER_FRAME_ADMITTED)
            result.why = out.status == OS64_JS_REALM_LIMIT ? YONDER_FRAME_LIMIT : YONDER_FRAME_FAILED;
        os64_js_outcome_t gone;
        finished = os64_dom_depart(child.binding, &gone) == OS64_JS_OK &&
                   os64_dom_depart_finish(child.binding, &gone) == OS64_JS_OK;
    }
    if (finished) {
        member_free(next);
    } else {
        member_end(next);
        next->orphan_next = s->orphans;
        s->orphans = next;
    }
    // The frame's element stays where it was: the document it showed was
    // navigated away from, so its realm retires as a navigation's does and
    // its continuations run no more.
    bool busy;
    (void)frame_step(f, false, &busy);
    return result;
}

// A MEMBER RENEWED for the next document its kept window shows (frames.h,
// the keep): the window's are kept (its binding, realm and context, its
// window serial, its activation, its storage and the trees laid out with
// its effects, its count of tasks), the document's begin again. Its items
// are released and dropped, so the next document's begin at 1 and an
// answer still on its way for one of them finds no item; its owed events'
// nodes are let go; its module map ENDS, as the window's document's module
// map is that document's, and the next document's is made at once, as
// member_bound makes one, while the engine is idle (the keep's commit asks
// it to be). The document's own facts are `url`'s and `document`'s, its
// cookies of its own address, or, for a document that `inherits` (a srcdoc
// document), still of the address the born about:blank's were of, its
// holder's (Scripts.requester), and its navigation timing, the document's
// (whose origin the window took at the commit when it was not the window's
// own: frames.h, the keep's arrival), else begun again on the origin the
// window keeps. A module map that cannot be made leaves the document's
// modules failing, as one member_bound could not make does.
static void member_renew(yonder_scripts_t *m, const char *url, bool inherits, const yonder_frame_document_t *document)
{
    m->blocking = -1;
    m->inside_top = -1;
    for (uint32_t i = 0; i < m->count; i++) {
        release_item(m, &m->items[i]);
        os64_free(m->items[i].address);
        os64_free(m->items[i].base);
    }
    m->count = 0;
    m->ready_head = m->ready_count = 0;
    m->defer_next = 0;
    m->inline_count = m->address_count = 0;
    for (uint32_t i = m->owed_next; i < m->owed_count; i++)
        os64_html_release(m->doc, m->owed[i].node);
    m->owed_next = m->owed_count = 0;
    yonder_modules_drop(m->modules);
    yonder_modules_free(m->modules);
    m->modules = m->options.modern ? module_map_new(m) : NULL;
    m->writing = false;
    m->handlers_scanned = false;
    m->media_scanned = false;
    m->task_address = NULL;
    m->note[0] = '\0';
    os64_free(m->entry_state);
    m->entry_state = NULL;
    if (!inherits) {
        os64_free(m->requester);
        m->requester = NULL;
    }
    char *referrer = keep(document != NULL ? document->referrer : NULL);
    os64_free(m->referrer);
    m->referrer = referrer;
    // As the referrer: one that cannot be kept leaves the document's own
    // address its scripts' fallback base.
    char *base = keep(document != NULL ? document->base : NULL);
    os64_free(m->base);
    m->base = base;
    m->options.serial = document != NULL ? document->serial : 0;
    m->options.encrypted = document != NULL && document->encrypted;
    m->options.sandbox = document != NULL ? document->sandbox : 0;
    way_csp_release(m->options.policies);
    m->options.policies = document != NULL ? way_csp_hold(document->policies) : NULL;
    m->options.referrer_policy = document != NULL ? document->referrer_policy : WAY_POLICY_UNSAID;
    m->options.policies_asked = document != NULL && document->policies_asked;
    m->options.response_status = document != NULL ? document->response_status : 0;
    m->options.last_modified = document != NULL ? document->last_modified : 0;
    m->readiness = OS64_DOM_LOADING;
    if (document != NULL && document->timing != NULL) {
        m->timing = *document->timing;
    } else {
        for (int i = 0; i < OS64_DOM_TIMING_COUNT; i++)
            m->timing.at[i] = OS64_DOM_TIMING_NOT_YET;
    }
    m->url_cut = os64_strcopy(m->url, sizeof(m->url), url != NULL ? url : "about:blank") >= sizeof(m->url);
}

// The origin an arrival in frame `f`'s kept window is of: `origin`, or
// with none, for a document that inherits (a srcdoc document), the one its
// born about:blank was bound with, which is its holder's as frame_origin
// gives it, a cluster's token when that is opaque (a file: page's), so the
// two compare equal however opaque origins are tokened.
static const way_origin_t *keep_origin(const yonder_frame_t *f, const way_origin_t *origin)
{
    return origin != NULL ? origin : &f->origin;
}

bool yonder_frame_keeps(const yonder_frame_t *f, const way_origin_t *origin)
{
    return f != NULL && f->state == FRAME_LIVE && f->root != NULL && !f->root->dead && f->own != NULL &&
           !f->own->dead && os64_dom_context_keeps(f->context, f->generation, keep_origin(f, origin));
}

os64_dom_keep_t *yonder_frame_keep_prepare(yonder_frame_t *f, const os64_dom_keep_arrival_t *arrival)
{
    if (arrival == NULL || !yonder_frame_keeps(f, arrival->origin))
        return NULL;
    os64_dom_keep_arrival_t own = *arrival;
    own.origin = keep_origin(f, arrival->origin);
    os64_js_outcome_t out;
    os64_dom_keep_t *keep = os64_dom_context_keep_prepare(f->context, f->generation, f->binding, &own, &out);
    if (keep == NULL && out.status == OS64_JS_FAILED_RUNTIME)
        f->root->frames_failed = true;
    return keep;
}

bool yonder_frame_keep(yonder_frame_t *f, os64_dom_keep_t *keep, os64_html_parser_t *arrival)
{
    if (f == NULL || keep == NULL || f->root == NULL || f->state != FRAME_LIVE)
        return false;
    os64_js_outcome_t out;
    if (os64_dom_context_keep_commit(keep, arrival, &out) != OS64_JS_OK)
        return false;
    f->generation = os64_dom_context_generation(f->context);
    // The commit discarded the contexts of the frames the left document
    // held and departed their bindings; theirs are departed here too.
    frames_departed_with(f->root);
    return true;
}

void yonder_frame_renew(yonder_frame_t *f, const char *url, bool inherits, const yonder_frame_document_t *document)
{
    if (f != NULL && f->own != NULL)
        member_renew(f->own, url, inherits, document);
}

bool yonder_frame_removed(const yonder_frame_t *f)
{
    return f != NULL && f->state == FRAME_LIVE && os64_dom_context_removed(f->context);
}

// A frame serves while it is LIVE, its root lives, its member lives and its
// context answers. A member ended while its frame stays LIVE (its own
// retire, or its runtime refused) serves nothing: its frame owes no task,
// so the loop is not woken for tasks every fire would refuse.
bool yonder_frame_serves(const yonder_frame_t *f)
{
    return f != NULL && f->state == FRAME_LIVE && f->root != NULL && !f->root->dead &&
           f->own != NULL && !f->own->dead &&
           os64_dom_context_active(f->context, f->generation) != NULL && !os64_dom_context_removed(f->context);
}

yonder_scripts_t *yonder_frame_root(const yonder_frame_t *f)
{
    return f != NULL ? f->root : NULL;
}

uint64_t yonder_frame_timer_next(const yonder_frame_t *f)
{
    return yonder_frame_serves(f) ? os64_dom_timer_next(f->binding) : UINT64_MAX;
}

uint64_t yonder_frame_message_next(const yonder_frame_t *f)
{
    return yonder_frame_serves(f) ? os64_dom_message_next(f->binding) : UINT64_MAX;
}

os64_dom_task_t yonder_frame_task_due(const yonder_frame_t *f, uint64_t now, uint64_t *number)
{
    return os64_dom_task_due(yonder_frame_serves(f) ? f->binding : NULL, now, number);
}

uint64_t yonder_frame_task_next(const yonder_frame_t *f)
{
    if (!yonder_frame_serves(f))
        return UINT64_MAX;
    if (yonder_scripts_pending(f->own) || f->own->owed_next < f->own->owed_count ||
        yonder_scripts_images_pending(f->own) || yonder_scripts_media_pending(f->own))
        return 0;
    uint64_t timer = os64_dom_timer_next(f->binding), message = os64_dom_message_next(f->binding);
    return timer < message ? timer : message;
}

const char *yonder_frame_message_kind(const yonder_frame_t *f)
{
    const char *kind = f != NULL ? os64_dom_message_kind(f->binding) : NULL;
    return kind != NULL ? kind : "message";
}

uint64_t yonder_frame_animation_next(const yonder_frame_t *f)
{
    return yonder_frame_serves(f) ? os64_dom_animation_next(f->binding) : UINT64_MAX;
}

uint64_t yonder_frame_rendering_next(const yonder_frame_t *f, uint64_t *step)
{
    if (!yonder_frame_serves(f)) {
        *step = UINT64_MAX;
        return UINT64_MAX;
    }
    uint64_t asked = os64_dom_animation_next(f->binding);
    *step = os64_dom_web_animations_next(f->binding);
    return asked;
}

static bool dispatch_event(yonder_scripts_t *s, const os64_html_node_t *node, const os64_dom_event_t *event,
                           bool *prevented, os64_js_outcome_t *out);
static void activation_note(yonder_scripts_t *s, const os64_dom_event_t *event);

// A frame's tasks run through its member, as a root's run through the
// root: the member's per-task records start again, the task runs in the
// frame's binding, and judged counts it at the root, settles both
// documents' bindings and retires the root on a sticky outcome (the task
// has returned, so no frame is busy). Nothing runs in a frame that is not
// served. The ROOT's per-task records start again too (frame_task_begin):
// a frame's task may report through the root's binding (a callback is its
// realm's, and a parent's function armed on the frame is the parent's),
// and the root's `failed` keys its line on the root's task address, which
// must not name a script of the root's that is not running.
static bool frame_task_begin(yonder_frame_t *f, os64_js_outcome_t *out)
{
    os64_memset(out, 0, sizeof(*out));
    if (!yonder_frame_serves(f))
        return false;
    f->root->written = 0;
    f->root->task_address = NULL;
    f->root->task_us = -1;
    return true;
}

bool yonder_frame_timer_fire(yonder_frame_t *f, uint64_t now, os64_js_outcome_t *out)
{
    return frame_task_begin(f, out) && yonder_scripts_timer_fire(f->own, now, out);
}

bool yonder_frame_message_fire(yonder_frame_t *f, uint64_t before, os64_js_outcome_t *out)
{
    return frame_task_begin(f, out) && yonder_scripts_message_fire(f->own, before, out);
}

bool yonder_frame_window_message(yonder_frame_t *f, os64_dom_link_t link, const os64_dom_window_message_t *message,
                                 os64_dom_arrival_t *arrival, os64_dom_arrival_refusal_t *refusal,
                                 os64_js_outcome_t *out)
{
    *arrival = OS64_DOM_ARRIVAL_NO_DOCUMENT;
    return frame_task_begin(f, out) && yonder_scripts_window_message(f->own, link, message, arrival, refusal, out);
}

bool yonder_frame_worker_item(yonder_frame_t *f, yonder_worker_item_t *item, os64_js_outcome_t *out)
{
    return frame_task_begin(f, out) && yonder_scripts_worker_item(f->own, item, out);
}

bool yonder_frame_animation_fire(yonder_frame_t *f, uint64_t now, uint64_t frame_us, os64_js_outcome_t *out)
{
    return frame_task_begin(f, out) && yonder_scripts_animation_fire(f->own, now, frame_us, out);
}

bool yonder_frame_web_animations_update(yonder_frame_t *f, uint64_t now, uint64_t frame_us, os64_js_outcome_t *out)
{
    return frame_task_begin(f, out) && yonder_scripts_web_animations_update(f->own, now, frame_us, out);
}

bool yonder_frame_image_fire(yonder_frame_t *f, os64_js_outcome_t *out)
{
    return frame_task_begin(f, out) && yonder_scripts_image_fire(f->own, out);
}

bool yonder_frame_media_fire(yonder_frame_t *f, os64_js_outcome_t *out)
{
    return frame_task_begin(f, out) && yonder_scripts_media_fire(f->own, out);
}

bool yonder_frame_owed_fire(yonder_frame_t *f, os64_js_outcome_t *out)
{
    return frame_task_begin(f, out) && yonder_scripts_owed_fire(f->own, out);
}

static bool view_step(yonder_scripts_t *s, os64_js_outcome_t *out);

bool yonder_frame_view_step(yonder_frame_t *f, os64_js_outcome_t *out)
{
    if (!frame_task_begin(f, out))
        return false;
    f->own->view_asked_ms = now_ms(f->own);
    return view_step(f->own, out);
}

bool yonder_frame_script_fire(yonder_frame_t *f, os64_js_outcome_t *out)
{
    return frame_task_begin(f, out) && yonder_scripts_step(f->own, out);
}

bool yonder_frame_connected_fire(yonder_frame_t *f, os64_js_outcome_t *out)
{
    return frame_task_begin(f, out) && yonder_scripts_step_connected(f->own, out);
}

bool yonder_frame_blocking_fire(yonder_frame_t *f, os64_js_outcome_t *out)
{
    return frame_task_begin(f, out) && yonder_scripts_run_blocking(f->own, out);
}

bool yonder_frame_dispatch_fire(yonder_frame_t *f, const os64_html_node_t *node, const os64_dom_event_t *event,
                                os64_js_outcome_t *out)
{
    if (!frame_task_begin(f, out))
        return false;
    yonder_scripts_t *m = f->own;
    m->task_address = NULL;
    m->task_us = -1;
    m->written = 0;
    // A move nothing heard ran no task, and is not counted as one.
    if (!dispatch_event(m, node, event, NULL, out))
        return false;
    judged(m, out);
    return true;
}

bool yonder_frame_interactive_fire(yonder_frame_t *f, os64_js_outcome_t *out)
{
    return frame_task_begin(f, out) && yonder_scripts_interactive(f->own, out);
}

bool yonder_frame_deferred_fire(yonder_frame_t *f, os64_js_outcome_t *out)
{
    return frame_task_begin(f, out) && yonder_scripts_step_deferred(f->own, out);
}

bool yonder_frame_aborted_fire(yonder_frame_t *f, os64_js_outcome_t *out)
{
    os64_memset(out, 0, sizeof(*out));
    if (!yonder_frame_serves(f) || !f->own->options.modern)
        return false;
    os64_dom_event_t changed = {.type = "readystatechange"};
    return yonder_frame_dispatch_fire(f, f->own->doc->document, &changed, out);
}

bool yonder_frame_fragment(yonder_frame_t *f, const char *url)
{
    if (url == NULL || !yonder_frame_serves(f))
        return false;
    yonder_scripts_t *m = f->own;
    if (!os64_dom_history_moved(m->dom, url, NULL, 0))
        return false;
    m->url_cut = os64_strcopy(m->url, sizeof(m->url), url) >= sizeof(m->url);
    return true;
}

bool yonder_frame_history_fire(yonder_frame_t *f, const os64_dom_history_event_t *event, os64_js_outcome_t *out)
{
    if (!frame_task_begin(f, out))
        return false;
    yonder_scripts_t *m = f->own;
    if (!os64_dom_listens(m->dom, event->hashchange ? "hashchange" : "popstate"))
        return false;
    m->task_address = NULL;
    m->task_us = -1;
    m->written = 0;
    os64_dom_history_event(m->dom, event, out);
    judged(m, out);
    return true;
}

bool yonder_frame_input_fire(yonder_frame_t *f, const os64_html_node_t *node, const os64_dom_event_t *event,
                             bool *prevented, os64_js_outcome_t *out)
{
    if (prevented != NULL)
        *prevented = false;
    if (!frame_task_begin(f, out))
        return false;
    yonder_scripts_t *m = f->own;
    activation_note(m, event);
    m->task_address = NULL;
    m->task_us = -1;
    m->written = 0;
    if (!dispatch_event(m, node, event, prevented, out))
        return false;
    judged(m, out);
    return true;
}

bool yonder_frame_form_validate(yonder_frame_t *f, const os64_html_node_t *form, const os64_html_node_t *submitter,
                                bool *valid, os64_js_outcome_t *out)
{
    *valid = true;
    return frame_task_begin(f, out) && yonder_scripts_form_validate(f->own, form, submitter, valid, out);
}

bool yonder_frame_pointer_fire(yonder_frame_t *f, const os64_dom_pointer_sample_t *sample,
                               os64_dom_pointer_default_t action, void *opaque, bool *ran, os64_js_outcome_t *out)
{
    *ran = false;
    if (!frame_task_begin(f, out))
        return false;
    (void)yonder_scripts_pointer(f->own, sample, action, opaque, ran, out);
    return true;
}

yonder_scripts_t *yonder_frame_member(const yonder_frame_t *f)
{
    return f != NULL ? f->own : NULL;
}

bool yonder_frame_depart(yonder_frame_t *f, bool removed)
{
    bool busy;
    return f == NULL || frame_step(f, removed, &busy);
}

os64_dom_t *yonder_frame_binding(const yonder_frame_t *f)
{
    return f != NULL && f->state == FRAME_LIVE ? f->binding : NULL;
}

os64_dom_context_t *yonder_frame_context(const yonder_frame_t *f)
{
    return f != NULL ? f->context : NULL;
}

void yonder_frame_free(yonder_frame_t *f)
{
    if (f == NULL)
        return;
    if (f->state != FRAME_DONE && f->state != FRAME_DEAD)
        os64_exit((int32_t)OS64_PAGE_FATAL_EXIT);
    if (f->root != NULL)
        for (yonder_frame_t **at = &f->root->frames; *at != NULL; at = &(*at)->next)
            if (*at == f) {
                *at = f->next;
                break;
            }
    member_free(f->own);
    os64_free(f);
}

os64_dom_blob_store_t *yonder_scripts_blobs(const yonder_scripts_t *s)
{
    return s != NULL ? blobs_of(s) : NULL;
}

os64_dom_blob_t *yonder_scripts_blob_take(yonder_scripts_t *s, const char *url, os64_dom_blob_answer_t *answer)
{
    if (answer != NULL)
        *answer = OS64_DOM_BLOB_NONE;
    if (s == NULL)
        return NULL;
    way_origin_t as;
    const char *address;
    if (s->dom != NULL) {
        if (!os64_dom_blob_origin(s->dom, &as))
            return NULL;
    } else if (s->blob_as_kept) {
        as = s->blob_as;
    } else if (!yonder_scripts_requester(s, &as, &address)) {
        way_origin_of(s->url, 0, &as);
    }
    return os64_dom_blob_url_take(blobs_of(s), url, &as, answer);
}

// A copy of `text`, NULL for none or no memory: the address is for the
// page's record, and a script runs the same without it.
static char *keep(const char *text)
{
    if (text == NULL)
        return NULL;
    size_t n = os64_strlen(text) + 1;
    char *c = os64_malloc(n);
    if (c != NULL)
        os64_memcpy(c, text, n);
    return c;
}

// A new item for `script`, holding it (a link's script has no element, and
// holds nothing). NULL past the page's cap or out of memory: that script
// does not run, as a script past a browser's limit does not.
static Item *item_new(yonder_scripts_t *s, const os64_html_node_t *script, Mode mode)
{
    if (s->count == SCRIPT_COUNT_MAX)
        return NULL;
    if (s->count == s->cap) {
        uint32_t cap = s->cap != 0 ? s->cap * 2 : 16;
        Item *items = os64_realloc(s->items, cap * sizeof(*items));
        if (items == NULL)
            return NULL;
        s->items = items;
        uint32_t *ready = os64_malloc(cap * sizeof(*ready));
        if (ready == NULL)
            return NULL;
        // The ready ring is unrolled into its new storage.
        for (uint32_t i = 0; i < s->ready_count; i++)
            ready[i] = s->ready[(s->ready_head + i) % s->cap];
        os64_free(s->ready);
        s->ready = ready;
        s->ready_head = 0;
        s->cap = cap;
    }
    Item *it = &s->items[s->count++];
    os64_memset(it, 0, sizeof(*it));
    it->node = script;
    it->mode = mode;
    it->state = STATE_READY;
    if (script != NULL) {
        os64_html_hold(s->doc, script);
        os64_dom_script_options(script, &it->options);
    }
    return it;
}

static void make_ready(yonder_scripts_t *s, Item *it)
{
    it->state = STATE_READY;
    if (it->mode == MODE_BLOCKING || it->mode == MODE_DEFER)
        return;                         // run by the parse's order, not the ring
    s->ready[(s->ready_head + s->ready_count++) % s->cap] = (uint32_t)(it - s->items);
}

// A script that cannot run is not dropped in silence: it keeps its place
// in the order and is reported there, once, as a failure of its own.
static void fail_item(yonder_scripts_t *s, Item *it, const char *why)
{
    it->job = 0;
    it->why = why;
    if (it->state == STATE_FETCHING || it->state == STATE_READY) {
        it->state = STATE_READY;    // make_ready's queue, for the async and inline kinds
        make_ready(s, it);
    }
    it->state = STATE_FAILED;
}

// An inline script's name: the document's address and its number among
// the member's inline scripts.
static void inline_name(yonder_scripts_t *s, Item *it)
{
    os64_snprintf(it->name, sizeof(it->name), "%.*s" OS64_DOM_INLINE_MARK "%u", (int)(sizeof(it->name) - 24),
                  s->url, ++s->inline_count);
}

// An inline script's source: the text its document's default policy gave
// for it, else its text children, copied now, as HTML takes a script's
// source text when it is prepared.
static bool inline_source(yonder_scripts_t *s, Item *it)
{
    inline_name(s, it);
    // At most the source a runtime is created with (ensure_runtime).
    size_t cap = SCRIPT_SOURCE_MAX, length = 0;
    const char *given = os64_dom_script_text(s->dom, it->node, &length);
    if (given != NULL) {
        it->source = length <= cap ? os64_malloc(length + 1) : NULL;
        if (it->source == NULL)
            return false;
        os64_memcpy(it->source, given, length + 1);
        it->length = length;
        return true;
    }
    for (const os64_html_node_t *n = it->node->first_child; n != NULL; n = n->next)
        if (n->kind == OS64_HTML_TEXT) {
            if (n->text_len > cap - length)
                return false;
            length += n->text_len;
        }
    it->source = os64_malloc(length + 1);
    if (it->source == NULL)
        return false;
    size_t at = 0;
    for (const os64_html_node_t *n = it->node->first_child; n != NULL; n = n->next)
        if (n->kind == OS64_HTML_TEXT) {
            os64_memcpy(it->source + at, n->text, n->text_len);
            at += n->text_len;
        }
    it->source[length] = '\0';
    it->length = length;
    return true;
}

// A data: script's source, read out of its address. It is in hand as soon as
// it is asked for, as in Chrome 159: nobody is asked, and nothing waits for
// it. The window's thread reads it, as the parser there has read the same
// bytes. Any MIME type is a script's, as any response's is.
static bool data_source(Item *it, const char *fallback)
{
    uint8_t *bytes = NULL;
    size_t length = 0;
    char type[WAY_MIME_SERIALIZED_MAX];
    if (!yonder_fetch_data_url(it->address, SCRIPT_SOURCE_MAX, &bytes, &length, type, sizeof(type)))
        return false;
    it->source = yonder_script_decode_typed(bytes, length, type, fallback, &it->length);
    os64_free(bytes);
    return it->source != NULL;
}

// A `src` script's fetch, its address resolved against the document's base.
// False when there is no address to fetch (an empty `src` among them, and a
// data: one that cannot be read): the
// caller fails the item, which then fires `error` at its element in its
// turn, and runs nothing.
static bool src_fetch(yonder_scripts_t *s, Item *it)
{
    const os64_html_attr_t *src = os64_html_attr_ns(it->node, NULL, "src");
    it->external = true;
    os64_strcopy(it->name, sizeof(it->name), src != NULL ? src->value : "script");
    it->address = keep(src != NULL ? src->value : NULL);
    // The base as the tree stands at preparation: a script before this one
    // may have added or moved it. A data: address is as long as it is.
    char *url = src != NULL && src->value[0] != '\0'
        ? os64_page_resolve_in_alloc(s->doc, fallback_base(s), src->value) : NULL;
    if (url == NULL) {
        it->settled = true;
        return false;
    }
    os64_strcopy(it->name, sizeof(it->name), url);
    os64_free(it->address);
    it->address = url;
    const os64_html_attr_t *charset = os64_html_attr_ns(it->node, NULL, "charset");
    const char *fallback = charset != NULL ? charset->value : s->doc->charset;
    if (os64_strlen(url) > 5 && os64_memcmp(url, "data:", 5) == 0) {
        it->state = STATE_READY;
        if (!data_source(it, fallback != NULL ? fallback : ""))
            return false;
        make_ready(s, it);
        return true;
    }
    it->state = STATE_FETCHING;
    it->job = s->options.fetch != NULL
        ? s->options.fetch(s->options.opaque, s->options.serial, (uint32_t)(it - s->items) + 1, url,
                           fallback != NULL ? fallback : "", &it->options)
        : 0;
    if (it->job == 0) {
        it->state = STATE_READY;
        return false;
    }
    return true;
}

// A module's request as HTML's "fetch a single module script" makes it: a
// CORS GET as `ask` says, through the page's own request path (slice 2's
// fetch job), so the page's origin rules decide it as they decide a
// fetch(). A document whose sandbox refuses it an origin has no referrer as
// a client and keeps its base URL, which its scripts' imports name; one
// whose address was cut has neither.
static void module_request(yonder_scripts_t *s, const yonder_module_ask_t *ask, os64_dom_request_t *q)
{
    const char *referrer = ask->referrer != NULL ? ask->referrer : yonder_scripts_referrer(s);
    if (referrer == NULL || (s->url_cut && os64_streq(referrer, s->url)))
        referrer = "";
    *q = (os64_dom_request_t){.url = ask->url, .method = "GET", .headers = "", .mode = WAY_MODE_CORS,
                              .credentials = ask->options.credentials, .redirect = WAY_REDIRECT_FOLLOW,
                              .policy = way_policy_or(ask->options.policy, os64_dom_referrer_policy(s->dom)),
                              .referrer = referrer,
                              .initiator = OS64_DOM_BY_MODULE};
}

// A module's blob: address is taken when its graph asks for it, the
// standard's "fetch a module script" (BLOB_URLS.md § 1.8); the request
// holds its own reference, and this one goes when it is made. Its job
// carries the DOCUMENT's serial, since its answer goes into the
// document's module map by index, and a map of the document before a
// kept window's next one must take nothing meant for that one's.
static uint64_t module_start(void *opaque, const yonder_module_ask_t *ask, uint32_t token)
{
    yonder_scripts_t *s = opaque;
    os64_dom_request_t q;
    module_request(s, ask, &q);
    q.blob = yonder_scripts_blob_take(s, ask->url, NULL);
    uint64_t id = s->options.request != NULL ? s->options.request(s->options.opaque, s->options.serial, token, &q) : 0;
    os64_dom_blob_release(q.blob);
    return id;
}

// A dynamic import's fetch stops when the task that asked runs out of its
// budget, as a synchronous XMLHttpRequest's does.
static bool module_stop(void *opaque)
{
    yonder_scripts_t *s = opaque;
    os64_js_outcome_t out;
    os64_js_runtime_t *runtime = runtime_of(s);
    return runtime == NULL || os64_js_check_budget(runtime, OS64_JS_ABI_ID, &out) != OS64_JS_OK;
}

// A module run to its end inside the task that asked, which nothing can
// outlive: it asks by the window's serial, as a synchronous request does.
static bool module_run_now(void *opaque, const yonder_module_ask_t *ask, os64_dom_response_t *response)
{
    yonder_scripts_t *s = opaque;
    os64_dom_request_t q;
    module_request(s, ask, &q);
    q.blob = yonder_scripts_blob_take(s, ask->url, NULL);
    bool ran = s->options.run != NULL &&
               s->options.run(s->options.opaque, s->window_serial, &q, module_stop, s, response);
    os64_dom_blob_release(q.blob);
    return ran;
}

static bool module_document_base(void *opaque, char *out, size_t cap)
{
    yonder_scripts_t *s = opaque;
    return os64_page_base_in(s->doc, fallback_base(s), out, cap);
}

static os64_dom_imports_t module_script(void *opaque, const char *name, os64_dom_script_options_t *options,
                                        const char **address)
{
    yonder_scripts_t *s = opaque;
    return os64_dom_script_imports(s->dom, name, options, address);
}

static void module_release(void *opaque, os64_dom_response_t *response)
{
    yonder_scripts_t *s = opaque;
    if (s->options.release != NULL)
        s->options.release(s->options.opaque, response);
}

static void module_keep(void *opaque, const yonder_bytecode_t *where, uint8_t *blob, size_t length)
{
    yonder_scripts_t *s = opaque;
    s->options.keep_bytecode(s->options.opaque, where, blob, length);
}

static void module_kept(void *opaque, uint32_t token, const char *url, const char *final, const char *source,
                        size_t length)
{
    yonder_scripts_t *s = opaque;
    s->options.kept_module(s->options.opaque, s->options.diag, token, url, final, source, length);
}

// The document's module map, with its network, in its realm: a member's
// binding's, a root's the runtime's primary realm. The page's totals are
// its root's (Scripts.modules_page). A frame's map keeps no module source
// on the record: its tokens are its own map's indices and would name the
// root's modules there, and a replay loads no frame (DEBTS.md, a frame's
// sheets on no record). NULL with no realm or no memory, or
// when the realm refuses its loader (member_bound says when).
static yonder_modules_t *module_map_new(yonder_scripts_t *s)
{
    os64_js_outcome_t out;
    os64_js_realm_t *realm = s->realm != NULL ? s->realm
                           : s->frame == NULL && runtime_of(s) != NULL
                           ? os64_js_primary_realm(runtime_of(s), OS64_JS_ABI_ID, &out) : NULL;
    if (realm == NULL || s->dead)
        return NULL;
    const yonder_modules_net_t net = {s, module_start, net_cancel, module_run_now, module_release,
                                      module_document_base, module_script,
                                      s->options.keep_bytecode != NULL ? module_keep : NULL,
                                      s->options.kept_module != NULL && s->frame == NULL ? module_kept : NULL};
    return yonder_modules_new(realm, &top(s)->modules_page, s->frame != NULL, &net, s->options.diag);
}

// The document's runtime and its module map, for a module script or an
// import map. False when there is none to be had: the runtime could not be
// made (and is retired, as a run's failure retires it; a member's retire
// is its own end), memory ran out, or the member's realm refused the map
// as its loader.
static bool ensure_modules(yonder_scripts_t *s)
{
    os64_js_outcome_t out;
    if (!ensure_runtime(s, &out)) {
        retire(s);
        return false;
    }
    if (s->modules == NULL)
        s->modules = module_map_new(s);
    return s->modules != NULL;
}

// Each module item whose graph has settled: ready to run, or failed in its
// place in the order.
static void modules_progress(yonder_scripts_t *s)
{
    for (uint32_t i = 0; i < s->count; i++) {
        Item *it = &s->items[i];
        if (!it->module || it->state != STATE_FETCHING)
            continue;
        const char *why;
        yonder_graph_t graph = yonder_modules_graph(s->modules, it->entry, &why);
        if (graph == YONDER_GRAPH_READY)
            make_ready(s, it);
        else if (graph == YONDER_GRAPH_FAILED)
            fail_item(s, it, why);
    }
}

// A module script prepared (HTML's "prepare the script element", module
// branch): its graph begun in its document's map, `src`'s fetched from its
// address, an inline one's compiled from its text. It runs as `mode` says
// once the graph is ready.
static void module_prepare(yonder_scripts_t *s, const os64_html_node_t *script, Mode mode)
{
    Item *it = item_new(s, script, mode);
    if (it == NULL)
        return;
    it->module = true;
    it->entry = -1;
    // The item is named by its index from here: the map may run a script
    // host's callback, and a new item may move the table.
    uint32_t index = (uint32_t)(it - s->items);
    if (!ensure_modules(s)) {
        if (!s->dead)
            fail_item(s, &s->items[index], "no memory for the page's modules");
        return;
    }
    (void)os64_dom_script_start(s->dom, script);
    it = &s->items[index];
    int32_t entry;
    const os64_html_attr_t *src = os64_html_attr_ns(script, NULL, "src");
    if (src != NULL) {
        it->external = true;
        // A data: module at any length (os64_page_resolve_in_alloc): it
        // carries its source in its address.
        char *url = src->value[0] != '\0' ? os64_page_resolve_in_alloc(s->doc, fallback_base(s), src->value) : NULL;
        os64_strcopy(it->name, sizeof(it->name), url != NULL ? url : src->value);
        if (url == NULL) {
            it->settled = true;
            fail_item(s, it, "the script's address cannot be fetched");
            return;
        }
        it->address = url;
        entry = yonder_modules_entry_src(s->modules, url, &it->options);
    } else {
        if (!inline_source(s, it)) {
            fail_item(s, it, "the inline script is longer than a script may be");
            return;
        }
        entry = yonder_modules_entry_inline(s->modules, it->source, it->length, it->name, &it->options);
        it = &s->items[index];
        os64_free(it->source);
        it->source = NULL;
    }
    if (entry < 0) {
        fail_item(s, it, "the page has more modules than yonder keeps");
        return;
    }
    it->entry = entry;
    it->state = STATE_FETCHING;
    modules_progress(s);
}

// An import map script prepared (HTML's "prepare the script element",
// importmap branch): its text and the document's base URL taken now, to be
// registered when it runs (import_map_run). HTML fetches no import map: one
// with `src` is a failure of its own, reported in its place, and fires
// `error` at its element there (script_event).
static Item *import_map_prepare(yonder_scripts_t *s, const os64_html_node_t *script, bool parser)
{
    Item *it = item_new(s, script, parser ? MODE_BLOCKING : MODE_INLINE);
    if (it == NULL)
        return NULL;
    it->importmap = it->settled = true;
    it->external = os64_html_attr_ns(script, NULL, "src") != NULL;
    // The item is named by its index from here, as a module's is. The
    // runtime and its binding are made now, as a module script makes them:
    // the binding parses the map.
    uint32_t index = (uint32_t)(it - s->items);
    if (!ensure_modules(s)) {
        if (!s->dead)
            fail_item(s, &s->items[index], "no memory for the page's modules");
        return s->dead ? NULL : &s->items[index];
    }
    (void)os64_dom_script_start(s->dom, script);
    it = &s->items[index];
    char base[OS64_DOM_URL_MAX];
    if (!inline_source(s, it))
        fail_item(s, it, "the import map is longer than a script may be");
    else if (os64_html_attr_ns(script, NULL, "src") != NULL)
        fail_item(s, it, "an import map is never fetched: its src is not read");
    else if (!os64_page_base_in(s->doc, fallback_base(s), base, sizeof(base)) || (it->base = keep(base)) == NULL)
        fail_item(s, it, "the page's base URL could not be read");
    else
        make_ready(s, it);
    return it;
}

typedef struct {
    yonder_import_map_t *parsed;
    const char *base;
} MapWalk;

static bool import_map_entry(void *opaque, const char *scope, const char *key, const char *value)
{
    MapWalk *walk = opaque;
    return yonder_import_map_add(walk->parsed, walk->base, scope, key, value);
}

// An import map script run (HTML's "execute the script element" for an
// import map, "register an import map"): its text parsed by the binding as
// one task, each entry normalized here against the base URL it was
// prepared with, and the result merged into the window's map. A map that
// threw was reported at the window by the parse, and registers nothing.
static void import_map_run(yonder_scripts_t *s, Item *it, const char *name, os64_js_outcome_t *out)
{
    MapWalk walk = {yonder_import_map_new(), it->base};
    if (walk.parsed == NULL) {
        out->status = OS64_JS_EXCEPTION;
        os64_strcopy(out->message, sizeof(out->message), "no memory for the import map");
        os64_strcopy(out->source_name, sizeof(out->source_name), name);
        return;
    }
    const os64_dom_import_map_walk_t walker = {&walk, import_map_entry};
    int64_t began = os64_micros();
    os64_dom_import_map(s->dom, name, it->source, it->length, &walker, out);
    int64_t ended = os64_micros();
    s->task_us = began >= 0 && ended >= began ? ended - began : -1;
    os64_strcopy(out->source_name, sizeof(out->source_name), name);
    if (out->status != OS64_JS_OK) {
        yonder_import_map_free(walk.parsed);
        judged(s, out);
        return;
    }
    if (!yonder_modules_import_map(s->modules, walk.parsed)) {
        out->status = OS64_JS_EXCEPTION;
        os64_strcopy(out->message, sizeof(out->message), "no memory to register the import map");
    }
    judged(s, out);
}

// Whether `list` holds `token` (lowercase), as `rel`'s keywords are
// compared: split on ASCII whitespace, without ASCII case.
static bool rel_has(const char *list, const char *token)
{
    size_t n = os64_strlen(token);
    for (const char *p = list; *p != '\0';) {
        while (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\f' || *p == '\r')
            p++;
        const char *start = p;
        while (*p != '\0' && *p != ' ' && *p != '\t' && *p != '\n' && *p != '\f' && *p != '\r')
            p++;
        bool same = (size_t)(p - start) == n;
        for (size_t i = 0; same && i < n; i++)
            same = (start[i] >= 'A' && start[i] <= 'Z' ? start[i] - 'A' + 'a' : start[i]) == token[i];
        if (same)
            return true;
    }
    return false;
}

// A preload's link: an HTML `link` whose rel names modulepreload, whose
// `href` is not empty, and whose `as` is a script's (absent, empty or
// "script"; a worker's destination needs a worker, and JSON and CSS
// modules are not read).
static bool preload_link(const os64_html_node_t *n)
{
    if (n->kind != OS64_HTML_ELEMENT || n->ns != OS64_HTML_NS_HTML || n->tag != OS64_HTML_TAG_LINK)
        return false;
    const os64_html_attr_t *rel = os64_html_attr(n, "rel"), *href = os64_html_attr(n, "href");
    const os64_html_attr_t *as = os64_html_attr(n, "as");
    return rel != NULL && rel_has(rel->value, "modulepreload") && href != NULL && href->value[0] != '\0' &&
           (as == NULL || as->value[0] == '\0' || os64_streq_nocase(as->value, "script"));
}

void yonder_scripts_preload(yonder_scripts_t *s)
{
    if (s == NULL || s->dead || !s->options.modern || s->doc == NULL || s->doc->document == NULL)
        return;
    const os64_html_node_t *root = s->doc->document;
    for (const os64_html_node_t *n = root; n != NULL;) {
        if (preload_link(n)) {
            char *url = os64_page_resolve_in_alloc(s->doc, fallback_base(s), os64_html_attr(n, "href")->value);
            // The map is made for the first preload, as for the first
            // module script; its runtime may retire the host.
            bool ready = url != NULL && ensure_modules(s);
            if (ready) {
                os64_dom_script_options_t options;
                os64_dom_script_options(n, &options);
                yonder_modules_preload(s->modules, url, &options);
            }
            os64_free(url);
            if (url != NULL && !ready)
                return;
        }
        // The next node in tree order.
        if (n->first_child != NULL) {
            n = n->first_child;
            continue;
        }
        while (n != root && n->next == NULL)
            n = n->parent;
        n = n != root ? n->next : NULL;
    }
}

// What a script that is not a classic one asks of the host: a module or an
// import map is prepared when the Modern Web surface is on, a frame's in
// its own document's map as the page's in the page's, else recorded as
// asked for and not got. True when the script is not a classic one (the
// caller does nothing more with it, except stop the parser at the import
// map `*map` names when it is one).
static bool not_classic(yonder_scripts_t *s, const os64_html_node_t *script, bool parser, Item **map)
{
    *map = NULL;
    os64_dom_script_kind_t kind = os64_dom_script_kind(script);
    if (kind == OS64_DOM_SCRIPT_MODULE && s->options.modern)
        module_prepare(s, script, parser && os64_html_attr_ns(script, NULL, "async") == NULL ? MODE_DEFER : MODE_ASYNC);
    else if (kind == OS64_DOM_SCRIPT_MODULE)
        yonder_diag_missing(s->options.diag, "script", "module", 1);
    else if (kind == OS64_DOM_SCRIPT_IMPORTMAP && s->options.modern)
        *map = import_map_prepare(s, script, parser);
    else if (kind == OS64_DOM_SCRIPT_IMPORTMAP)
        yonder_diag_missing(s->options.diag, "script", "importmap", 1);
    return kind != OS64_DOM_SCRIPT_CLASSIC;
}

// A classic script marked `nomodule` is the page's fallback for a browser
// without modules, and a browser with them skips it (HTML's "prepare the
// script element"), marked started so it never runs wherever it moves.
static bool nomodule(yonder_scripts_t *s, const os64_html_node_t *script)
{
    if (!s->options.modern || os64_html_attr_ns(script, NULL, "nomodule") == NULL)
        return false;
    (void)os64_dom_script_start(s->dom, script);
    return true;
}

// Whether `s`'s document's sandbox refuses it scripts (IFRAME.md § Sandbox,
// WAY_SANDBOX_SCRIPTS): then `script`, of any kind, is over before it is
// prepared, marked started by os64_dom_script_start (whose answer for such
// a document is 0, and which tells the sandbox_refused hook once), with no
// item, nothing fetched and nothing run, and a parser it would have blocked
// goes on at once. Only a script handed here is marked: such a document
// parses with scripting off, so its parser stops at no script, and a
// parser-inserted script there is left unmarked, which a parent that moves
// it into its own document then runs (DEBTS.md, "A scripts-off frame's
// parsed scripts are not marked started").
static bool sandbox_refuses_script(yonder_scripts_t *s, const os64_html_node_t *script)
{
    if (!(s->options.sandbox & WAY_SANDBOX_SCRIPTS))
        return false;
    (void)os64_dom_script_start(s->dom, script);
    return true;
}

yonder_stop_t yonder_scripts_parser_stop(yonder_scripts_t *s, os64_html_node_t *script)
{
    // A module never stops the parse: a parser-inserted one waits for it.
    // An import map does, until it is registered, as HTML executes one at
    // once, so the modules after it resolve through it.
    Item *map;
    if (s == NULL || s->dead)
        return YONDER_STOP_RESUME;
    // One no longer in a tree of a document, taken out while it was read or
    // by a callback of the checkpoint before this, is not prepared, and not
    // marked: it runs if it is put back.
    if (os64_html_shadow_including_root(script)->kind != OS64_HTML_DOCUMENT)
        return YONDER_STOP_RESUME;
    // One a script moved into another document's tree before the parser
    // finished it is over (HTML's prepare: the parser's document is not the
    // element's): marked started, so it never runs wherever it goes next,
    // and nothing is fetched or waited for.
    if (os64_html_node_document(script) != s->doc->document) {
        (void)os64_dom_script_start(s->dom, script);
        return YONDER_STOP_RESUME;
    }
    if (sandbox_refuses_script(s, script))
        return YONDER_STOP_RESUME;
    bool src = os64_html_attr_ns(script, NULL, "src") != NULL;
    bool asks = !src && os64_dom_script_asks(s->dom, script);
    // A module's text and a map's are read here, before a policy could
    // answer for them, so one that would be asked about is passed by as a
    // refused script is, unstarted (DEBTS.md).
    if (asks && os64_dom_script_kind(script) != OS64_DOM_SCRIPT_CLASSIC)
        return YONDER_STOP_RESUME;
    if (not_classic(s, script, true, &map) || nomodule(s, script)) {
        if (map == NULL || s->dead)
            return YONDER_STOP_RESUME;
        s->blocking = (int32_t)(map - s->items);
        return YONDER_STOP_BLOCK;
    }
    Mode mode = !src ? MODE_BLOCKING
              : os64_html_attr_ns(script, NULL, "async") != NULL ? MODE_ASYNC
              : os64_html_attr_ns(script, NULL, "defer") != NULL ? MODE_DEFER
              : MODE_BLOCKING;
    Item *it = item_new(s, script, mode);
    if (it == NULL)
        return YONDER_STOP_RESUME;
    it->asks = asks;
    // Started now, binding or none: a page's first async or deferred script
    // waits here while the scripts after it may move it, fill it or give it
    // another src, which must not prepare it a second time.
    (void)os64_dom_script_start(s->dom, script);
    if (!src) {
        if (!inline_source(s, it))
            fail_item(s, it, "the inline script is longer than a script may be");
        s->blocking = (int32_t)(it - s->items);
        return YONDER_STOP_BLOCK;
    }
    bool fetching = src_fetch(s, it);
    if (!fetching)
        fail_item(s, it, "the script's address cannot be fetched");
    if (mode != MODE_BLOCKING)
        return YONDER_STOP_RESUME;
    s->blocking = (int32_t)(it - s->items);
    return YONDER_STOP_BLOCK;
}

bool yonder_scripts_blocking_ready(const yonder_scripts_t *s)
{
    return s != NULL && s->blocking >= 0 && s->items[s->blocking].state != STATE_FETCHING;
}

bool yonder_scripts_blocked(const yonder_scripts_t *s)
{
    return s != NULL && !s->dead && s->blocking >= 0;
}

bool yonder_scripts_bind(yonder_scripts_t *s, os64_js_outcome_t *out)
{
    os64_memset(out, 0, sizeof(*out));
    if (s == NULL || s->dead || member_refused(s))
        return false;
    if (ensure_runtime(s, out))
        return true;
    retire(s);
    return false;
}

// A module script's graph, run as one task (HTML's "run a module script"):
// named as the page's code, since a module is fetched under CORS and so is
// never muted, with no document.currentScript (HTML gives a module none);
// the task's checkpoint drains what its evaluation queued, and what it
// left owed (its exception's error event) is settled after, as a classic
// script's is. An evaluation that awaits goes on in later tasks. The task
// is judged by the caller, after the element's own event (script_event).
// A member's task opens in its realm, as its classic scripts run there.
static void run_module(yonder_scripts_t *s, int32_t entry, const char *name, os64_js_outcome_t *out)
{
    char engine_name[32];
    if (!os64_dom_script_name(s->dom, NULL, engine_name, sizeof(engine_name)))
        os64_strcopy(engine_name, sizeof(engine_name), "module");
    int64_t began = os64_micros();
    os64_js_status_t opened = s->realm != NULL
        ? os64_js_realm_task_begin(s->realm, OS64_JS_ABI_ID, engine_name, out)
        : os64_js_task_begin(runtime_of(s), OS64_JS_ABI_ID, engine_name, out);
    if (opened == OS64_JS_OK) {
        os64_js_outcome_t closing;
        yonder_modules_run(s->modules, entry, out);
        os64_js_task_end(runtime_of(s), OS64_JS_ABI_ID, &closing);
        // The task's close drains its jobs: a failure there is the task's
        // when the run had none, and a sticky one always.
        if (sticky(closing.status) || (out->status == OS64_JS_OK && closing.status != OS64_JS_OK))
            *out = closing;
    }
    int64_t ended = os64_micros();
    s->task_us = began >= 0 && ended >= began ? ended - began : -1;
    os64_strcopy(out->source_name, OS64_JS_SOURCE_NAME_CAP, name);
    os64_dom_script_ended(s->dom, name, out);
}

// HTML's "execute the script element" ends with the element's own event:
// `error` when there was no script to run (its fetch failed, its module
// graph did not settle, an import map with `src`), else `load` once a
// script from an external file has run, whether or not it threw. It is
// part of the script's task, after the run's microtasks, so a listener
// sees what the script did and the next script has not begun, and its
// outcome is folded into the task's: the script's own failure stays the
// task's, a handler's that follows a clean run becomes it. An inline
// classic script has neither event; a module's failure is `error` whatever
// its source. A run whose outcome is sticky fires nothing, since the
// judgment after it retires the runtime. True when a listener ran.
static bool script_event(yonder_scripts_t *s, const Item *it, bool failed, os64_js_outcome_t *out)
{
    if (s->dead || it->node == NULL || sticky(out->status) || !(it->external || (failed && it->module)))
        return false;
    const os64_dom_event_t event = {.type = failed ? "error" : "load"};
    os64_js_outcome_t own;
    uint64_t calls = os64_dom_listener_calls(s->dom);
    (void)dispatch_event(s, it->node, &event, NULL, &own);
    os64_dom_outcome_fold(out, &own);
    return os64_dom_listener_calls(s->dom) != calls;
}

// The ignore-destructive-writes counter lowered for a script that raised
// it (`holds`), once: HTML lowers it when the script has run, before its
// `load` fires, so a write from that listener opens the document. False,
// for the caller to keep as `holds`.
static bool destructive_end(yonder_scripts_t *s, bool holds)
{
    if (holds)
        s->destructive--;
    return false;
}

// One script, as one task, its element's own event in it (script_event).
// What counts at its turn is HTML's "execute the script element": the
// element still belongs to this document. One taken out of the tree, moved
// or given another type since it was prepared runs all the same, as the
// kind it was prepared as, and one whose fetch failed fires its `error`;
// one that belongs to another document runs nothing and fires nothing, as
// in Chrome 159, unless HTML was done with it before that (Item.settled).
// The item is named by its index: a script that connects another grows the
// table under this call.
static bool run_item(yonder_scripts_t *s, uint32_t index, os64_js_outcome_t *out)
{
    os64_memset(out, 0, sizeof(*out));
    s->written = 0;
    Item *it = &s->items[index];
    // A frame's javascript: address hears what its run left, whatever it
    // was, once the task is over (Item.string_wanted); one that never ran
    // (skipped, failed) hears NONE.
    bool answers = it->string_wanted;
    os64_js_string_result_t answer = {.cap = SCRIPT_SOURCE_MAX};
    // A link's script has no element: it is the page's own code, and runs
    // while the page does.
    s->async_runs += it->mode == MODE_ASYNC;
    bool ours = it->mode == MODE_ADDRESS || it->settled || os64_html_node_document(it->node) == s->doc->document;
    bool runs = it->state == STATE_READY && ours;
    char name[OS64_JS_SOURCE_NAME_CAP];
    os64_strcopy(name, sizeof(name), it->name);
    s->task_address = it->address;
    s->task_us = -1;
    s->task_from_bytecode = false;
    if (it->state == STATE_FAILED) {
        out->status = OS64_JS_EXCEPTION;
        os64_strcopy(out->message, sizeof(out->message), it->why);
        os64_strcopy(out->source_name, sizeof(out->source_name), name);
        // A failure nobody heard ran nothing, and is not counted as a task;
        // a runtime its handler could not have made is retired already.
        if (ours && (script_event(s, it, true, out) || sticky(out->status)) && !s->dead)
            judged(s, out);
    }
    // HTML's ignore-destructive-writes counter for a script from an
    // external file or a module, raised while it runs and lowered before
    // its `load` event fires (destructive_end), and the item kept through
    // open() while it runs and its events fire (reopen_release).
    bool holds = runs && (it->external || it->module);
    int32_t running = s->running;
    s->running = (int32_t)index;
    if (holds)
        s->destructive++;
    if (runs && it->module && ensure_runtime(s, out)) {
        run_module(s, it->entry, name, out);
        holds = destructive_end(s, holds);
        script_event(s, &s->items[index], false, out);
        judged(s, out);
    } else if (runs && it->importmap) {
        // The map is the window's, kept with its module map, which is
        // made with the runtime that parses it.
        if (ensure_modules(s)) {
            import_map_run(s, &s->items[index], name, out);
        } else if (!s->dead) {
            out->status = OS64_JS_EXCEPTION;
            os64_strcopy(out->message, sizeof(out->message), "no memory for the page's modules");
            os64_strcopy(out->source_name, sizeof(out->source_name), name);
        }
    } else if (runs && !it->module && ensure_runtime(s, out)) {
        if (it->node != NULL && !it->asks)
            (void)os64_dom_script_start(s->dom, it->node);
        // The source moves out of the table before the run, for the same
        // reason the item is named by its index.
        char *source = it->source;
        size_t length = it->length;
        yonder_bytecode_t *bytecode = it->bytecode;
        it->source = NULL;
        it->bytecode = NULL;
        // A javascript: address's code is judged first, whoever gave the
        // address, in the document it is about to run in, and so is a
        // script changed while its parser read it; refused, or its document
        // gone by what the policy did, it runs nothing and leaves nothing.
        // The policy is the page's code: libdom answers for where the script
        // stands after it, and what kind of script it is by now is read here.
        // One given a `src` meanwhile runs that, as one connected with it.
        // The text of one made a module or an import map is passed by,
        // unstarted, as such a script is at its parser's stop.
        if (it->mode == MODE_ADDRESS || it->asks) {
            char *text;
            size_t text_length;
            bool lets = os64_dom_source_judged(s->dom, it->node, source, length, &text, &text_length, out);
            it = &s->items[index];
            if (text != NULL) {
                os64_free(source);
                source = text;
                length = text_length;
            }
            if (!lets || s->dead) {
                os64_free(source);
                yonder_bytecode_free(bytecode);
                judged(s, out);
                goto over;
            }
            if (it->asks) {
                const os64_html_node_t *script = it->node;
                bool src = os64_html_attr_ns(script, NULL, "src") != NULL;
                bool passed = src || os64_dom_script_kind(script) != OS64_DOM_SCRIPT_CLASSIC || nomodule(s, script);
                if (src || !passed)
                    (void)os64_dom_script_start(s->dom, script);
                if (src)
                    yonder_scripts_connected(s, script);
                it = &s->items[index];
                if (passed) {
                    os64_free(source);
                    yonder_bytecode_free(bytecode);
                    judged(s, out);
                    goto over;
                }
            }
        }
        // The engine's whole evaluation, compiling the source or reading its
        // kept bytecode included: the number the bytecode cache makes
        // smaller (BYTECODE_CACHE.md).
        // The engine knows the script by the binding's name for it, which is
        // how the binding tells another site's script's failures from the
        // page's (libdom's report.c); the outcome keeps the item's name.
        char engine_name[32];
        if (!os64_dom_script_name_as(s->dom, s->task_address, &it->options, engine_name, sizeof(engine_name)))
            os64_strcopy(engine_name, sizeof(engine_name), name);
        int64_t began = os64_micros();
        // document.currentScript, while it runs, while the microtasks it
        // queued drain, and while its failures' events fire: HTML's "run a
        // classic script" reports its exception and ends in the microtask
        // checkpoint (which notifies about rejected promises), and only
        // then does executing the script element put currentScript back
        // (WPT's Document.currentScript "Script microtask" sees the
        // element, and so does an error listener). os64_js_run drains them
        // itself; a run that threw drains them below. A link's script has
        // no element, and leaves it null.
        os64_dom_set_current_script(s->dom, it->node);
        // A script whose body the cache holds runs through its bytecode: the
        // kept blob, read under this run's name, or a compile whose blob is
        // kept for the next visit (the window hands it to a job to write).
        os64_js_bytecode_t bc = {0};
        if (bytecode != NULL) {
            bc.blob = bytecode->blob;
            bc.blob_length = bytecode->length;
            bc.keep = s->options.keep_bytecode != NULL;
            if (s->realm != NULL)
                os64_js_realm_run_bytecode(s->realm, source, length, engine_name, &bc, out);
            else
                os64_js_run_bytecode(runtime_of(s), source, length, engine_name, &bc, out);
        } else if (it->string_wanted) {
            os64_js_outcome_t found;
            os64_js_realm_t *realm =
                s->realm != NULL ? s->realm : os64_js_primary_realm(runtime_of(s), OS64_JS_ABI_ID, &found);
            os64_js_realm_run_string(realm, source, length, engine_name, &answer, out);
        } else if (s->realm != NULL) {
            os64_js_realm_run(s->realm, source, length, engine_name, out);
        } else {
            os64_js_run(runtime_of(s), source, length, engine_name, out);
        }
        int64_t ended = os64_micros();
        s->task_us = began >= 0 && ended >= began ? ended - began : -1;
        s->task_from_bytecode = bc.from_blob;
        if (bc.kept != NULL)
            s->options.keep_bytecode(s->options.opaque, bytecode, bc.kept, bc.kept_length);
        yonder_bytecode_free(bytecode);
        os64_free(source);
        if (out->status == OS64_JS_EXCEPTION && out->jobs_pending)
            drain_after_exception(s, out);
        os64_strcopy(out->source_name, sizeof(out->source_name), name);
        // What the script left owed: the window's error event for what it
        // threw, an unhandledrejection for each rejection nothing handled,
        // which is a failure of this script's when no listener cancels it,
        // and an error a nested dispatch reported (libdom's report.c).
        os64_dom_script_ended(s->dom, name, out);
        os64_dom_set_current_script(s->dom, NULL);
        holds = destructive_end(s, holds);
        script_event(s, &s->items[index], false, out);
        judged(s, out);
    } else if (runs) {
        os64_strcopy(out->source_name, sizeof(out->source_name), name);
        retire(s);
    }
over:
    s->running = running;
    if (s->items[index].mode == MODE_ASYNC && s->timing.at[OS64_DOM_TIMING_LOAD_START] == OS64_DOM_TIMING_NOT_YET) {
        uint64_t now = yonder_now_us();
        s->async_last = index + 1;
        s->async_last_us = now > s->timing.origin_us ? now - s->timing.origin_us : 0;
    }
    (void)destructive_end(s, holds);
    if (!s->dead)
        release_item(s, &s->items[index]);
    if (answers) {
        s->items[index].string_wanted = false;
        if (s->options.address_string != NULL)
            s->options.address_string(s->options.opaque, s, index + 1, &answer);
        os64_free(answer.text);
    }
    return true;
}

bool yonder_scripts_run_blocking(yonder_scripts_t *s, os64_js_outcome_t *out)
{
    if (!yonder_scripts_blocking_ready(s))
        return false;
    uint32_t index = (uint32_t)s->blocking;
    s->blocking = -1;
    s->writing = true;
    bool ran = run_item(s, index, out);
    s->writing = false;
    return ran;
}

bool yonder_scripts_complete(yonder_scripts_t *s)
{
    if (s == NULL || s->dead || s->readiness == OS64_DOM_COMPLETE)
        return false;
    s->readiness = OS64_DOM_COMPLETE;
    if (s->dom != NULL)
        (void)os64_dom_abort(s->dom);
    return true;
}

bool yonder_scripts_abort(yonder_scripts_t *s)
{
    if (s == NULL || s->dead)
        return false;
    s->blocking = -1;
    for (uint32_t i = 0; i < s->count; i++)
        if ((s->items[i].mode == MODE_BLOCKING || s->items[i].mode == MODE_DEFER) &&
            s->items[i].state != STATE_DONE)
            release_item(s, &s->items[i]);
    return yonder_scripts_complete(s);
}

bool yonder_scripts_running(const yonder_scripts_t *s)
{
    return s != NULL && !s->dead && (s->running >= 0 || s->inside_top >= 0);
}

// The next `defer` item that has not run, or NULL.
static Item *next_defer(yonder_scripts_t *s)
{
    while (s->defer_next < s->count &&
           (s->items[s->defer_next].mode != MODE_DEFER || s->items[s->defer_next].state == STATE_DONE))
        s->defer_next++;
    return s->defer_next < s->count ? &s->items[s->defer_next] : NULL;
}

load_script_t yonder_scripts_deferred(const yonder_scripts_t *s)
{
    const Item *d = s != NULL && !s->dead ? next_defer((yonder_scripts_t *)s) : NULL;
    if (d == NULL)
        return LOAD_SCRIPT_NONE;
    if (d->state == STATE_FETCHING)
        return LOAD_SCRIPT_OUT;
    return d->module && !d->external ? LOAD_SCRIPT_READY_INLINE : LOAD_SCRIPT_READY;
}

load_script_t yonder_scripts_async(const yonder_scripts_t *s)
{
    load_script_t found = LOAD_SCRIPT_NONE;
    for (uint32_t i = 0; s != NULL && !s->dead && i < s->count; i++) {
        if (s->items[i].mode != MODE_ASYNC || s->items[i].state == STATE_DONE || (int32_t)i == s->running)
            continue;
        if (s->items[i].state != STATE_FETCHING)
            return LOAD_SCRIPT_READY;
        found = LOAD_SCRIPT_OUT;
    }
    return found;
}

uint32_t yonder_scripts_async_runs(const yonder_scripts_t *s)
{
    return s != NULL ? s->async_runs : 0;
}

const char *yonder_scripts_async_waits(const yonder_scripts_t *s, uint32_t *count, bool *out)
{
    const char *name = NULL;
    *count = 0;
    *out = false;
    for (uint32_t i = 0; s != NULL && !s->dead && i < s->count; i++) {
        const Item *it = &s->items[i];
        if (it->mode != MODE_ASYNC || it->state == STATE_DONE || (int32_t)i == s->running)
            continue;
        ++*count;
        bool fetching = it->state == STATE_FETCHING;
        if (name == NULL || (fetching && !*out))
            name = it->name;
        *out = *out || fetching;
    }
    return name;
}

const char *yonder_scripts_async_last(const yonder_scripts_t *s, uint64_t *at_us)
{
    if (s == NULL || s->async_last == 0)
        return NULL;
    *at_us = s->async_last_us;
    return s->items[s->async_last - 1].name;
}

bool yonder_scripts_pending(const yonder_scripts_t *s)
{
    if (s == NULL || s->dead)
        return false;
    // What a running script left owed to the module map (a compile, or a
    // walk of the graphs after an import() took a fetch over) is the next
    // step's.
    return s->ready_count != 0 || yonder_modules_owed(s->modules);
}

bool yonder_scripts_fetching(const yonder_scripts_t *s)
{
    if (s == NULL || s->dead)
        return false;
    for (uint32_t i = 0; i < s->count; i++)
        if (s->items[i].state == STATE_FETCHING)
            return true;
    return false;
}

bool yonder_scripts_step(yonder_scripts_t *s, os64_js_outcome_t *out)
{
    os64_memset(out, 0, sizeof(*out));
    if (!yonder_scripts_pending(s))
        return false;
    // Between tasks, the owed compiles are made and the graphs walked
    // again, and what that readies runs in its turn; a step that readied
    // nothing ran nothing.
    if (yonder_modules_settle(s->modules)) {
        modules_progress(s);
        if (!yonder_scripts_pending(s))
            return false;
    }
    if (s->ready_count == 0)
        return false;
    uint32_t index = s->ready[s->ready_head];
    s->ready_head = (s->ready_head + 1) % s->cap;
    s->ready_count--;
    return run_item(s, index, out);
}

bool yonder_scripts_step_deferred(yonder_scripts_t *s, os64_js_outcome_t *out)
{
    os64_memset(out, 0, sizeof(*out));
    load_script_t next = yonder_scripts_deferred(s);
    return next != LOAD_SCRIPT_NONE && next != LOAD_SCRIPT_OUT &&
           run_item(s, (uint32_t)(next_defer(s) - s->items), out);
}

// The ring position of the first ready MODE_INLINE script (an import map a
// script connected, or a refused classic one), or -1.
static int32_t connected_at(const yonder_scripts_t *s)
{
    for (uint32_t i = 0; i < s->ready_count; i++)
        if (s->items[s->ready[(s->ready_head + i) % s->cap]].mode == MODE_INLINE)
            return (int32_t)i;
    return -1;
}

bool yonder_scripts_connected_pending(const yonder_scripts_t *s)
{
    return s != NULL && !s->dead && connected_at(s) >= 0;
}

bool yonder_scripts_step_connected(yonder_scripts_t *s, os64_js_outcome_t *out)
{
    os64_memset(out, 0, sizeof(*out));
    if (!yonder_scripts_connected_pending(s))
        return false;
    uint32_t at = (uint32_t)connected_at(s);
    uint32_t index = s->ready[(s->ready_head + at) % s->cap];
    // Taken out of the ring; the ones behind it keep their order.
    for (uint32_t i = at; i + 1 < s->ready_count; i++)
        s->ready[(s->ready_head + i) % s->cap] = s->ready[(s->ready_head + i + 1) % s->cap];
    s->ready_count--;
    return run_item(s, index, out);
}

void yonder_scripts_connected(yonder_scripts_t *s, const os64_html_node_t *script)
{
    if (s == NULL || s->dead || sandbox_refuses_script(s, script))
        return;
    // A module a script connected runs when its graph is ready, inline or
    // not: unlike a classic inline script, never inside the verb. An import
    // map is ready at once, as a classic inline script is.
    Item *map;
    if (not_classic(s, script, false, &map) || nomodule(s, script))
        return;
    bool src = os64_html_attr_ns(script, NULL, "src") != NULL;
    Item *it = item_new(s, script, src ? MODE_ASYNC : MODE_INLINE);
    if (it == NULL)
        return;
    if (src) {
        if (!src_fetch(s, it))
            fail_item(s, it, "the script's address cannot be fetched");
        return;
    }
    if (!inline_source(s, it)) {
        fail_item(s, it, "the inline script is longer than a script may be");
        return;
    }
    make_ready(s, it);
}

// A hex digit's value, or -1.
static int hex_value(char c)
{
    return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 :
           c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
}

// HTML's "navigate to a javascript: URL": the address after its scheme,
// its fragment joined, percent-decoded, then read as UTF-8, each byte that
// is not UTF-8 becoming U+FFFD, queued as one MODE_ADDRESS item, which
// keeps its completion value for the host when `string` says so; its token
// (its index, from 1) in `*token`.
static yonder_address_queue_t address_queue(yonder_scripts_t *s, const char *url, const char *fragment, bool string,
                                            uint32_t *token)
{
    if (s == NULL || s->dead || url == NULL)
        return YONDER_ADDRESS_FAILED;
    // A document whose sandbox refuses scripts runs none from an address
    // either: its host can exist (a page's scripts setting makes one) while
    // its word stops every script it holds.
    if (s->options.sandbox & WAY_SANDBOX_SCRIPTS) {
        sandbox_refused(s, "a javascript: address (the sandbox has no allow-scripts)");
        return YONDER_ADDRESS_REFUSED;
    }
    const char *rest = os64_strchr(url, ':');
    rest = rest != NULL ? rest + 1 : url;
    size_t length = os64_strlen(rest), extra = fragment != NULL ? os64_strlen(fragment) + 1 : 0;
    size_t cap = SCRIPT_SOURCE_MAX;
    if (length > cap || extra > cap - length)
        return YONDER_ADDRESS_FAILED;
    // What the percent-decoding leaves, then the same as UTF-8: no byte
    // grows past three, the replacement character's.
    char *bytes = os64_malloc(length + extra + 1);
    char *source = bytes != NULL ? os64_malloc(3 * (length + extra) + 1) : NULL;
    if (source == NULL) {
        os64_free(bytes);
        return YONDER_ADDRESS_FAILED;
    }
    // The address and its fragment, each decoded by the same rule; an
    // escape never spans the '#' between them.
    size_t n = 0;
    for (int part = 0; part < 2; part++) {
        const char *text = part == 0 ? rest : fragment;
        if (text == NULL)
            break;
        if (part == 1)
            bytes[n++] = '#';
        for (size_t i = 0; text[i] != '\0'; i++) {
            int high = text[i] == '%' ? hex_value(text[i + 1]) : -1;
            int low = high >= 0 ? hex_value(text[i + 2]) : -1;
            if (low >= 0) {
                bytes[n++] = (char)(high * 16 + low);
                i += 2;
            } else {
                bytes[n++] = text[i];
            }
        }
    }
    size_t at = 0;
    for (size_t i = 0; i < n;) {
        uint32_t cp;
        i += os64_utf8_decode(bytes + i, n - i, &cp);
        at += os64_utf8_encode(cp, source + at);
    }
    source[at] = '\0';
    os64_free(bytes);
    Item *it = item_new(s, NULL, MODE_ADDRESS);
    if (it == NULL) {
        os64_free(source);
        return YONDER_ADDRESS_FAILED;
    }
    os64_snprintf(it->name, sizeof(it->name), "javascript:#inline-%u", ++s->address_count);
    it->source = source;
    it->length = at;
    it->string_wanted = string;
    *token = (uint32_t)(it - s->items) + 1;
    make_ready(s, it);
    return YONDER_ADDRESS_QUEUED;
}

bool yonder_scripts_address(yonder_scripts_t *s, const char *url, const char *fragment)
{
    uint32_t token = 0;
    return address_queue(s, url, fragment, false, &token) != YONDER_ADDRESS_FAILED;
}

yonder_address_queue_t yonder_scripts_address_string(yonder_scripts_t *s, const char *url, uint32_t *token)
{
    *token = 0;
    return address_queue(s, url, NULL, true, token);
}

bool yonder_scripts_address_waiting(const yonder_scripts_t *s, uint32_t token)
{
    return s != NULL && !s->dead && token != 0 && token <= s->count && s->items[token - 1].string_wanted &&
           s->items[token - 1].state == STATE_READY;
}

bool yonder_scripts_address_running(const yonder_scripts_t *s, uint32_t token)
{
    return s != NULL && !s->dead && token != 0 && s->running == (int32_t)(token - 1);
}

void yonder_scripts_address_cancel(yonder_scripts_t *s, uint32_t token)
{
    if (!yonder_scripts_address_waiting(s, token))
        return;
    s->items[token - 1].string_wanted = false;
    release_item(s, &s->items[token - 1]);
}

void yonder_scripts_fetched(yonder_scripts_t *s, uint32_t token, const char *source, size_t length,
                            const char *final_url, yonder_bytecode_t *bytecode)
{
    if (s == NULL || s->dead || token == 0 || token > s->count || s->items[token - 1].state != STATE_FETCHING) {
        yonder_bytecode_free(bytecode);
        return;
    }
    Item *it = &s->items[token - 1];
    it->job = 0;
    it->bytecode = bytecode;
    if (source == NULL) {
        fail_item(s, it, "could not fetch the script");
        return;
    }
    // A script that came through redirects is the last address's: a
    // same-origin address that sends it on to another site is that site's
    // script, muted unless its element asked with CORS. One whose address
    // cannot be kept is not run under the address it was asked for.
    if (final_url != NULL && final_url[0] != '\0' &&
        (it->address == NULL || !os64_streq(it->address, final_url))) {
        char *moved = keep(final_url);
        if (moved == NULL) {
            fail_item(s, it, "no memory for the script's address");
            return;
        }
        os64_free(it->address);
        it->address = moved;
        os64_strcopy(it->name, sizeof(it->name), final_url);
    }
    it->source = os64_malloc(length + 1);
    if (it->source == NULL) {
        fail_item(s, it, "no memory for the script's source");
        return;
    }
    os64_memcpy(it->source, source, length);
    it->source[length] = '\0';
    it->length = length;
    make_ready(s, it);
}

// Which types the document's on<type> attributes name (libdom's own walk):
// one walk per tree version, and only while the page has no runtime.
static os64_dom_handler_mask_t handler_types(yonder_scripts_t *s)
{
    uint64_t version = os64_html_version(s->doc);
    if (s->handlers_scanned && s->handlers_version == version)
        return s->handlers;
    s->handlers = os64_dom_handler_attributes(s->doc);
    s->handlers_version = version;
    s->handlers_scanned = true;
    return s->handlers;
}

static void activation_note(yonder_scripts_t *s, const os64_dom_event_t *event);

os64_js_status_t yonder_scripts_pointer(yonder_scripts_t *s, const os64_dom_pointer_sample_t *sample,
                                         os64_dom_pointer_default_t action, void *opaque,
                                         bool *ran, os64_js_outcome_t *out)
{
    *ran = false;
    os64_memset(out, 0, sizeof(*out));
    // A press is the mousedown and the mouse's pointerdown HTML counts as
    // activation, whether or not the page listens. The sample carries only
    // where and which button: the event types are libdom's to give.
    if (s != NULL && sample->action == OS64_DOM_POINTER_DOWN)
        activation_notify(s);
    if (!s || s->dead || !s->options.modern) return OS64_JS_OK;
    s->task_address = NULL; s->task_us = -1; s->written = 0;
    if (!ensure_runtime(s, out)) { retire(s); return out->status; }
    os64_dom_pointer_dispatch(s->dom, sample, action, opaque, ran, out);
    if (*ran) judged(s, out);
    return out->status;
}
void yonder_scripts_pointer_cancel(yonder_scripts_t *s)
{
    if (s && !s->dead) os64_dom_pointer_cancel(s->dom);
}
bool yonder_scripts_pointer_active(const yonder_scripts_t *s)
{
    return s && !s->dead && os64_dom_pointer_active(s->dom);
}
void yonder_scripts_frame_press(yonder_scripts_t *s, const os64_html_node_t *frame, bool down)
{
    if (s && !s->dead && s->dom) os64_dom_pointer_frame_press(s->dom, frame, down);
}
bool yonder_scripts_press_disabled(const yonder_scripts_t *s, const os64_html_node_t *node, bool *disabled)
{
    if (!s || s->dead || !s->dom) return false;
    *disabled = os64_dom_pointer_press_disabled(s->dom, node);
    return true;
}

// One event, dispatched within whatever task the caller is running, which
// counts and judges it: true when the page listens for it somewhere, or for
// the readystatechange its move of the readiness fires (os64_dom_listens),
// which is when a host event is counted as a task. A move nothing listens
// for is dispatched and not counted. Whether a listener actually ran is
// os64_dom_listener_calls' answer.
static bool dispatch_event(yonder_scripts_t *s, const os64_html_node_t *node, const os64_dom_event_t *event,
                           bool *prevented, os64_js_outcome_t *out)
{
    os64_memset(out, 0, sizeof(*out));
    if (prevented != NULL)
        *prevented = false;
    if (s->dead)
        return false;
    // The document's readiness moves with the dispatch, heard or not; a
    // binding made by it below is made with the readiness it leaves. One
    // that already hears it moves its own by the same rule, and fires
    // readystatechange, so a move is dispatched even when nothing listens
    // to the event itself.
    os64_dom_readiness_t was = s->readiness;
    s->readiness = os64_dom_readiness_after(was, node, event->type);
    // A page that never ran a script still runs its handler attributes:
    // their runtime is made by the first event one of them names.
    if (s->dom == NULL) {
        if ((handler_types(s) & os64_dom_handler_bit(event->type)) == 0)
            return false;
        if (!ensure_runtime(s, out)) {
            retire(s);
            return false;
        }
    }
    bool moved = s->readiness != was;
    bool heard = os64_dom_listens(s->dom, event->type) ||
                 (moved && s->options.modern && os64_dom_listens(s->dom, "readystatechange"));
    if (!heard && !moved)
        return false;
    os64_dom_dispatch(s->dom, node, event, prevented, out);
    return heard;
}

bool yonder_scripts_interactive_heard(const yonder_scripts_t *s)
{
    return s != NULL && !s->dead && s->readiness == OS64_DOM_LOADING && s->options.modern &&
           os64_dom_listens(s->dom, "readystatechange");
}

bool yonder_scripts_interactive(yonder_scripts_t *s, os64_js_outcome_t *out)
{
    os64_memset(out, 0, sizeof(*out));
    if (s == NULL || s->dead || s->readiness != OS64_DOM_LOADING)
        return false;
    bool heard = yonder_scripts_interactive_heard(s);
    s->readiness = OS64_DOM_INTERACTIVE;
    s->task_address = NULL;
    s->task_us = -1;
    s->written = 0;
    // A document written and closed inside a call moved there already.
    if (s->dom != NULL && !os64_dom_interactive(s->dom, out))
        heard = false;
    // A move nothing heard ran no task, and is not counted as one.
    if (heard)
        judged(s, out);
    return heard;
}

os64_js_status_t yonder_scripts_dispatch(yonder_scripts_t *s, const os64_html_node_t *node,
                                         const os64_dom_event_t *event, bool *prevented,
                                         os64_js_outcome_t *out)
{
    os64_memset(out, 0, sizeof(*out));
    if (s != NULL) {
        s->task_address = NULL;
        s->task_us = -1;
    }
    if (prevented != NULL)
        *prevented = false;
    // The person's input counts whether or not the page listens for it.
    if (s != NULL)
        activation_note(s, event);
    if (s == NULL || s->dead)
        return OS64_JS_OK;
    s->written = 0;
    // A move nothing heard ran no task, and is not counted as one.
    if (dispatch_event(s, node, event, prevented, out))
        judged(s, out);
    return out->status;
}

// A person's move of the focus in the page's document (os64_dom_focus_at),
// within whatever task the caller is running: true when it ran one, which
// is when it is counted and judged. A page with no runtime makes one only
// when an on<type> attribute names an event the move may fire, and the
// move itself is the new binding's first word on the focus. With none, the
// move is the window's alone, and a binding made later takes the focus
// from the window (ensure_runtime's keyboard_at).
static bool focus_move(yonder_scripts_t *s, const os64_html_node_t *node, os64_dom_focus_how_t how,
                       os64_js_outcome_t *out)
{
    os64_memset(out, 0, sizeof(*out));
    if (s->dead)
        return false;
    if (s->dom == NULL) {
        os64_dom_handler_mask_t fired = os64_dom_handler_bit("focus") | os64_dom_handler_bit("blur") |
                                        os64_dom_handler_bit("change");
        // focusin's and focusout's attributes are handlers with the Modern
        // Web switch on alone (libdom's handler_on): with it off they are
        // ordinary attributes, and a runtime made for one would run nothing.
        if (s->options.modern)
            fired |= os64_dom_handler_bit("focusin") | os64_dom_handler_bit("focusout");
        if ((handler_types(s) & fired) == 0)
            return false;
        s->focus_moving = true;
        bool made = ensure_runtime(s, out);
        s->focus_moving = false;
        if (!made) {
            retire(s);
            return false;
        }
    }
    bool ran = false;
    os64_dom_focus_at(s->dom, node, how, &ran, out);
    return ran;
}

bool yonder_scripts_focus(yonder_scripts_t *s, const os64_html_node_t *node, os64_dom_focus_how_t how,
                          os64_js_outcome_t *out)
{
    os64_memset(out, 0, sizeof(*out));
    if (s == NULL)
        return false;
    s->task_address = NULL;
    s->task_us = -1;
    s->written = 0;
    if (!focus_move(s, node, how, out))
        return false;
    judged(s, out);
    return true;
}

bool yonder_frame_focus_fire(yonder_frame_t *f, const os64_html_node_t *node, os64_dom_focus_how_t how,
                             os64_js_outcome_t *out)
{
    if (!frame_task_begin(f, out))
        return false;
    yonder_scripts_t *m = f->own;
    m->task_address = NULL;
    m->task_us = -1;
    m->written = 0;
    if (!focus_move(m, node, how, out))
        return false;
    judged(m, out);
    return true;
}

bool yonder_scripts_focused(const yonder_scripts_t *s, const os64_html_node_t **focused)
{
    *focused = NULL;
    if (s == NULL || s->dead || s->dom == NULL)
        return false;
    *focused = os64_dom_focused(s->dom);
    return true;
}

bool yonder_scripts_window_focus(yonder_scripts_t *s, bool has, os64_js_outcome_t *out)
{
    os64_memset(out, 0, sizeof(*out));
    if (s == NULL || s->dead || s->dom == NULL)
        return false;
    s->written = 0;
    s->task_address = NULL;
    s->task_us = -1;
    bool ran = false;
    os64_dom_window_focus(s->dom, has, &ran, out);
    if (ran)
        judged(s, out);
    return ran;
}

bool yonder_frame_window_focus(yonder_frame_t *f, bool has, os64_js_outcome_t *out)
{
    return frame_task_begin(f, out) && yonder_scripts_window_focus(f->own, has, out);
}

bool yonder_scripts_window_has(const yonder_scripts_t *s)
{
    return s != NULL && !s->dead && os64_dom_window_has_focus(s->dom);
}

bool yonder_scripts_focus_step(yonder_scripts_t *s, os64_js_outcome_t *out)
{
    os64_memset(out, 0, sizeof(*out));
    if (s == NULL || s->dead || s->dom == NULL)
        return false;
    s->written = 0;
    s->task_address = NULL;
    s->task_us = -1;
    bool ran = false;
    os64_dom_focus_step(s->dom, &ran, out);
    if (ran)
        judged(s, out);
    return ran;
}

bool yonder_scripts_focus_step_owed(yonder_scripts_t *s)
{
    return s != NULL && !s->dead && s->dom != NULL && os64_dom_focus_step_owed(s->dom);
}

// libdom hears a binding's candidates through its mutation listener, which
// it installs under the Modern Web or in a frames cluster
// (d_create_in_realm).
bool yonder_scripts_autofocus_kept(const yonder_scripts_t *s)
{
    return s != NULL && (s->options.modern || s->options.frames);
}

bool yonder_scripts_autofocus_owed(const yonder_scripts_t *s)
{
    return s != NULL && !s->dead && os64_dom_autofocus_owed(s->dom);
}

bool yonder_scripts_autofocus_flush(yonder_scripts_t *s, bool *took, os64_js_outcome_t *out)
{
    os64_memset(out, 0, sizeof(*out));
    *took = false;
    if (!yonder_scripts_autofocus_owed(s))
        return false;
    s->written = 0;
    s->task_address = NULL;
    s->task_us = -1;
    bool ran = false;
    os64_dom_autofocus_flush(s->dom, took, &ran, out);
    if (ran)
        judged(s, out);
    return ran;
}

bool yonder_frame_autofocus_flush(yonder_frame_t *f, bool *took, os64_js_outcome_t *out)
{
    *took = false;
    return frame_task_begin(f, out) && yonder_scripts_autofocus_flush(f->own, took, out);
}

void yonder_scripts_autofocus_drop(yonder_scripts_t *s)
{
    if (s != NULL && !s->dead)
        os64_dom_autofocus_drop(s->dom);
}

void yonder_scripts_autofocus_close(yonder_scripts_t *s)
{
    if (s != NULL && !s->dead)
        os64_dom_autofocus_close(s->dom);
}

bool yonder_frame_focus_step(yonder_frame_t *f, os64_js_outcome_t *out)
{
    return frame_task_begin(f, out) && yonder_scripts_focus_step(f->own, out);
}

void yonder_scripts_key_seen(yonder_scripts_t *s)
{
    if (s != NULL && !s->dead && s->dom != NULL)
        os64_dom_key_seen(s->dom);
}

bool yonder_scripts_form_validate(yonder_scripts_t *s, const os64_html_node_t *form,
                                  const os64_html_node_t *submitter, bool *valid, os64_js_outcome_t *out)
{
    os64_memset(out, 0, sizeof(*out));
    *valid = true;
    if (s != NULL) {
        s->task_address = NULL;
        s->task_us = -1;
    }
    if (s == NULL || s->dead)
        return false;
    s->written = 0;
    if (s->dom == NULL) {
        // A page all handlers makes its runtime for an invalid handler, and
        // for a submit handler too: HTML fires submit only at a valid form,
        // so the page validates before that handler runs.
        if ((handler_types(s) & (os64_dom_handler_bit("invalid") | os64_dom_handler_bit("submit"))) == 0)
            return false;
        if (!ensure_runtime(s, out)) {
            retire(s);
            return true;
        }
    }
    bool ran = false;
    os64_dom_form_validate(s->dom, form, submitter, valid, &ran, out);
    if (ran)
        judged(s, out);
    return ran;
}

bool yonder_scripts_report_message(const yonder_scripts_t *s, const os64_html_node_t *node, char *out, size_t cap)
{
    if (s == NULL || s->dom == NULL) {
        if (out != NULL && cap != 0)
            out[0] = '\0';
        return false;
    }
    return os64_dom_report_message(s->dom, node, out, cap);
}

bool yonder_scripts_listens(yonder_scripts_t *s, const char *type)
{
    if (s == NULL || s->dead)
        return false;
    return s->dom != NULL ? os64_dom_listens(s->dom, type)
                          : (handler_types(s) & os64_dom_handler_bit(type)) != 0;
}

void yonder_scripts_set_note(yonder_scripts_t *s, const char *line)
{
    if (s != NULL)
        os64_strcopy(s->note, sizeof(s->note), line);
}

const char *yonder_scripts_note(const yonder_scripts_t *s)
{
    return s != NULL && s->note[0] != '\0' ? s->note : NULL;
}

bool yonder_scripts_finalization_pending(const yonder_scripts_t *s)
{
    return s && !member_refused(s) && !s->dead && os64_dom_finalization_task_pending(s->dom);
}

bool yonder_scripts_finalization_fire(yonder_scripts_t *s, bool idle, os64_js_outcome_t *out)
{
    os64_memset(out, 0, sizeof(*out));
    if (!yonder_scripts_finalization_pending(s)) return false;
    if (s->cleanup_yield && !idle) {
        s->cleanup_yield = false;
        return false;
    }
    s->written = 0;
    s->task_address = NULL;
    s->task_us = -1;
    if (!os64_dom_finalization_task_fire(s->dom, out)) return false;
    s->cleanup_yield = true;
    judged(s, out);
    return true;
}

uint64_t yonder_scripts_timer_next(const yonder_scripts_t *s)
{
    return s != NULL && !s->dead ? os64_dom_timer_next(s->dom) : UINT64_MAX;
}

os64_dom_task_t yonder_scripts_task_due(const yonder_scripts_t *s, uint64_t now, uint64_t *number)
{
    return os64_dom_task_due(s != NULL && !s->dead ? s->dom : NULL, now, number);
}

const char *yonder_scripts_timer_site(const yonder_scripts_t *s)
{
    return s != NULL ? os64_dom_timer_site(s->dom) : NULL;
}

void yonder_scripts_timer_counts(const yonder_scripts_t *s, os64_dom_timer_counts_t *out)
{
    os64_dom_timer_counts(s != NULL ? s->dom : NULL, out);
}

size_t yonder_scripts_held(const yonder_scripts_t *s)
{
    return s != NULL ? os64_dom_registry_count(s->dom) : 0;
}

uint64_t yonder_scripts_checks_visited(const yonder_scripts_t *s)
{
    return s != NULL ? os64_dom_checks_visited(s->dom) : 0;
}

bool yonder_scripts_timer_fire(yonder_scripts_t *s, uint64_t now, os64_js_outcome_t *out)
{
    os64_memset(out, 0, sizeof(*out));
    if (s != NULL) {
        s->written = 0;
        s->task_address = NULL;
        s->task_us = -1;
    }
    if (s == NULL || s->dead || !os64_dom_timer_fire(s->dom, now, out))
        return false;
    judged(s, out);
    return true;
}

uint64_t yonder_scripts_animation_next(const yonder_scripts_t *s)
{
    return s != NULL && !s->dead ? os64_dom_animation_next(s->dom) : UINT64_MAX;
}

bool yonder_scripts_animation_fire(yonder_scripts_t *s, uint64_t now, uint64_t frame_us, os64_js_outcome_t *out)
{
    os64_memset(out, 0, sizeof(*out));
    if (s != NULL) {
        s->written = 0;
        s->task_address = NULL;
        s->task_us = -1;
    }
    if (s == NULL || s->dead || !os64_dom_animation_fire(s->dom, now, frame_us, out))
        return false;
    judged(s, out);
    return true;
}

uint64_t yonder_scripts_web_animations_next(const yonder_scripts_t *s)
{
    return s != NULL && !s->dead ? os64_dom_web_animations_next(s->dom) : UINT64_MAX;
}

bool yonder_scripts_web_animations_update(yonder_scripts_t *s, uint64_t now, uint64_t frame_us,
                                          os64_js_outcome_t *out)
{
    os64_memset(out, 0, sizeof(*out));
    if (s != NULL) {
        s->written = 0;
        s->task_address = NULL;
        s->task_us = -1;
    }
    if (s == NULL || s->dead || !os64_dom_web_animations_update(s->dom, now, frame_us, out))
        return false;
    judged(s, out);
    return true;
}

int32_t yonder_scripts_effects(yonder_scripts_t *s, const os64_html_node_t *node,
                               const struct garb_effect *const **out)
{
    *out = NULL;
    return s != NULL && !s->dead ? os64_dom_script_effects(s->dom, node, out) : 0;
}

// Where a member's trees are followed: its entry, made on its cluster's
// list at its first tree. NULL with no memory, and NULL for every tree of
// the member's after that (`refused_in`): the tree with no entry still
// reads the binding's buried effects, and an entry made later, starting
// with none of its marks, would release them when its own trees went. The
// cluster waits for the member (Kept.members_refused), which releases
// them when it is freed. A member is made only in a cluster, so its root
// has one while the member lives.
static TreeMarks *member_marks(yonder_scripts_t *m)
{
    if (m->trees != NULL)
        return &m->trees->marks;
    Kept *k = top(m)->kept;
    if (k == NULL || m->refused_in != NULL)
        return NULL;
    MemberTrees *e = os64_calloc(1, sizeof(*e));
    if (e == NULL) {
        k->members_refused++;
        m->refused_in = k;
        m->refused_dom = m->dom;
        return NULL;
    }
    e->kept = k;
    e->member = m;
    e->dom = m->dom;
    e->next = k->members;
    k->members = e;
    m->trees = e;
    return &e->marks;
}

// The tree followed with the generation it is laid out at, which lowers
// the binding's hold (os64_dom_effects_mark) whether or not it can be
// followed: a tree with no row free pins the rows, so nothing buried is
// released from then on, and one with no entry leaves the member's later
// trees unfollowed, so nothing is released while the member lives
// (member_marks). A member
// not bound yet has no effects for a tree to read.
void yonder_scripts_tree_made(yonder_scripts_t *s, const void *tree)
{
    if (s == NULL || tree == NULL || s->dead || (s->frame != NULL && s->dom == NULL))
        return;
    uint64_t mark = os64_dom_effects_mark(s->dom);
    TreeMarks *m = s->frame != NULL ? member_marks(s) : &s->marks;
    if (m == NULL)
        return;
    for (size_t i = 0; i < sizeof(m->trees) / sizeof(m->trees[0]); i++)
        if (m->trees[i].tree == NULL) {
            m->trees[i].tree = tree;
            m->trees[i].mark = mark;
            return;
        }
    m->pinned = true;
}

void yonder_scripts_tree_gone(const void *tree)
{
    if (tree == NULL)
        return;
    for (yonder_scripts_t *s = s_living; s != NULL; s = s->living_next) {
        os64_dom_t *dom = s->dom != NULL ? s->dom : s->retired_dom;
        if (marks_drop(&s->marks, dom, tree) != MARKS_NOT_MINE)
            return;
    }
    for (Orphan **at = &s_orphans; *at != NULL; at = &(*at)->next) {
        Orphan *o = *at;
        MarksDropped d = marks_drop(&o->marks, o->dom, tree);
        if (d == MARKS_NOT_MINE)
            continue;
        if (d == MARKS_EMPTY) {
            *at = o->next;
            os64_dom_free(o->dom);
            os64_free(o);
        }
        return;
    }
    for (Kept *k = s_kept; k != NULL; k = k->next) {
        if (k->host_gone && marks_drop(&k->marks, k->dom, tree) != MARKS_NOT_MINE) {
            kept_settle(k);
            return;
        }
        for (MemberTrees *e = k->members; e != NULL; e = e->next) {
            MarksDropped d = marks_drop(&e->marks, e->dom, tree);
            if (d == MARKS_NOT_MINE)
                continue;
            if (d == MARKS_EMPTY && e->member == NULL)
                member_trees_free(e);
            kept_settle(k);
            return;
        }
    }
}

bool yonder_scripts_reactions_owed(const yonder_scripts_t *s)
{
    return s != NULL && !s->dead && os64_dom_reactions_owed(s->dom);
}

bool yonder_scripts_reactions_run(yonder_scripts_t *s, os64_js_outcome_t *out)
{
    os64_memset(out, 0, sizeof(*out));
    if (!yonder_scripts_reactions_owed(s))
        return false;
    s->written = 0;
    s->task_address = NULL;
    s->task_us = -1;
    if (!os64_dom_reactions_run(s->dom, out))
        return false;
    judged(s, out);
    return true;
}

bool yonder_scripts_births_due(const yonder_scripts_t *s)
{
    return s != NULL && !s->dead && s->options.frames && (s->frame == NULL || yonder_frame_serves(s->frame)) &&
           os64_html_iframe_placed(s->doc) != s->births_placed;
}

bool yonder_scripts_births(yonder_scripts_t *s, os64_js_outcome_t *out)
{
    os64_memset(out, 0, sizeof(*out));
    if (!yonder_scripts_births_due(s))
        return false;
    s->births_placed = os64_html_iframe_placed(s->doc);
    // A page that never ran a script hears a birth load only through an
    // iframe's `onload` attribute, which makes its runtime as any handler
    // attribute's event does; with none, nothing can hear the loads owed
    // now, and a later binding must not hear them either. A member makes
    // no runtime of its own.
    if (s->dom == NULL) {
        if (s->frame != NULL || (handler_types(s) & os64_dom_handler_bit("load")) == 0) {
            os64_html_iframe_births_drop(s->doc);
            return false;
        }
        if (!ensure_runtime(s, out)) {
            retire(s);
            return false;
        }
    }
    s->written = 0;
    s->task_address = NULL;
    s->task_us = -1;
    if (!os64_dom_births(s->dom, out))
        return false;
    judged(s, out);
    return true;
}

bool yonder_frame_reactions_fire(yonder_frame_t *f, os64_js_outcome_t *out)
{
    return frame_task_begin(f, out) && yonder_scripts_reactions_run(f->own, out);
}

bool yonder_frame_births_fire(yonder_frame_t *f, os64_js_outcome_t *out)
{
    return frame_task_begin(f, out) && yonder_scripts_births(f->own, out);
}

bool yonder_scripts_custom_failure(const yonder_scripts_t *s, const char *name, char *out, size_t cap)
{
    return s != NULL && !s->dead && os64_dom_custom_failure(s->dom, name, out, cap);
}

uint64_t yonder_scripts_message_next(const yonder_scripts_t *s)
{
    return s != NULL && !s->dead ? os64_dom_message_next(s->dom) : UINT64_MAX;
}

const char *yonder_scripts_message_kind(const yonder_scripts_t *s)
{
    const char *kind = s != NULL ? os64_dom_message_kind(s->dom) : NULL;
    return kind != NULL ? kind : "message";
}

bool yonder_scripts_message_fire(yonder_scripts_t *s, uint64_t before, os64_js_outcome_t *out)
{
    os64_memset(out, 0, sizeof(*out));
    if (s == NULL || s->dead)
        return false;
    s->written = 0;
    s->task_address = NULL;
    s->task_us = -1;
    if (!os64_dom_message_fire_until(s->dom, before, out))
        return false;
    judged(s, out);
    return true;
}

bool yonder_scripts_window_message(yonder_scripts_t *s, os64_dom_link_t link,
                                   const os64_dom_window_message_t *message, os64_dom_arrival_t *arrival,
                                   os64_dom_arrival_refusal_t *refusal, os64_js_outcome_t *out)
{
    os64_memset(out, 0, sizeof(*out));
    *arrival = OS64_DOM_ARRIVAL_NO_DOCUMENT;
    if (s == NULL || s->dead || s->dom == NULL)
        return false;
    s->written = 0;
    s->task_address = NULL;
    s->task_us = -1;
    *arrival = os64_dom_window_message(s->dom, link, message, refusal, out);
    // Only these entered the engine: a mismatch, an unheard message and a
    // refusal ran nothing to judge.
    if (*arrival != OS64_DOM_ARRIVAL_MESSAGE && *arrival != OS64_DOM_ARRIVAL_ERROR &&
        *arrival != OS64_DOM_ARRIVAL_FAILED)
        return false;
    judged(s, out);
    return true;
}

bool yonder_scripts_worker_item(yonder_scripts_t *s, yonder_worker_item_t *item, os64_js_outcome_t *out)
{
    os64_memset(out, 0, sizeof(*out));
    if (s == NULL || s->dead || s->dom == NULL)
        return false;
    s->written = 0;
    s->task_address = NULL;
    s->task_us = -1;
    if (item->kind == YONDER_WORKER_ITEM_MESSAGE) {
        os64_dom_arrival_refusal_t refusal;
        os64_dom_arrival_t arrival =
            os64_dom_worker_message(s->dom, item->token, item->pack, item->length, &refusal, out);
        // A refusal asks to be asked again; the item is dropped instead
        // (the loop runs it between tasks, where none comes), so its lanes
        // are the caller's to close as an unread pack's.
        item->unread = refusal.unread || arrival == OS64_DOM_ARRIVAL_REFUSED;
        item->lane_broken = refusal.lane;
        // Only these entered the engine.
        if (arrival != OS64_DOM_ARRIVAL_MESSAGE && arrival != OS64_DOM_ARRIVAL_ERROR &&
            arrival != OS64_DOM_ARRIVAL_FAILED)
            return false;
    } else if (item->kind == YONDER_WORKER_ITEM_ERROR) {
        // Nobody cancelled it: the record's line (WORKERS.md § What this
        // settles 8).
        bool unhandled = false;
        (void)os64_dom_worker_error(s->dom, item->token, &item->report, &unhandled, out);
        if (unhandled && item->key != NULL)
            yonder_diag_failed(yonder_scripts_diag(s), item->key, item->report.message);
    } else {
        (void)os64_dom_worker_ended(s->dom, item->token, item->failed, out);
    }
    judged(s, out);
    return true;
}

uint64_t yonder_scripts_idle_next(const yonder_scripts_t *s)
{
    return s != NULL && !s->dead ? os64_dom_idle_next(s->dom) : UINT64_MAX;
}

bool yonder_scripts_idle_run(yonder_scripts_t *s, os64_js_outcome_t *out)
{
    return yonder_scripts_idle_before(s, UINT64_MAX, UINT64_MAX, out);
}

bool yonder_scripts_idle_before(yonder_scripts_t *s, uint64_t render_due, uint64_t next_frame,
                                os64_js_outcome_t *out)
{
    os64_memset(out, 0, sizeof(*out));
    if (s == NULL || member_refused(s) || s->dead)
        return false;
    s->written = 0;
    s->task_address = NULL;
    s->task_us = -1;
    if (!os64_dom_idle_before(s->dom, render_due, next_frame, out))
        return false;
    judged(s, out);
    return true;
}

bool yonder_scripts_answered(yonder_scripts_t *s, uint32_t token, const os64_dom_response_t *response,
                             yonder_bytecode_t *bytecode, os64_js_outcome_t *out)
{
    os64_memset(out, 0, sizeof(*out));
    // A module's answer is the map's: compiled, no task run (modules.h).
    if (s != NULL && !s->dead && (token & YONDER_MODULE_TOKEN) != 0) {
        yonder_modules_answered(s->modules, token, response, bytecode);
        modules_progress(s);
        return false;
    }
    yonder_bytecode_free(bytecode);
    if (s == NULL || s->dead || !os64_dom_fetch_waiting(s->dom, token))
        return false;
    s->written = 0;
    s->task_address = NULL;
    os64_dom_fetched(s->dom, token, response, out);
    judged(s, out);
    return true;
}

// A streamed answer's step for a host whose page waits on the token, as
// yonder_scripts_answered runs a whole one.
enum { STEP_HEAD, STEP_PIECE, STEP_END };

static bool streamed_step(yonder_scripts_t *s, uint32_t token, int step, const os64_dom_response_t *head,
                          const uint8_t *bytes, size_t length, bool ok, os64_js_outcome_t *out)
{
    os64_memset(out, 0, sizeof(*out));
    if (s == NULL || s->dead || !os64_dom_fetch_waiting(s->dom, token))
        return false;
    s->written = 0;
    s->task_address = NULL;
    if (step == STEP_HEAD)
        os64_dom_fetch_head(s->dom, token, head, out);
    else if (step == STEP_PIECE)
        os64_dom_fetch_body(s->dom, token, bytes, length, out);
    else
        os64_dom_fetch_end(s->dom, token, ok, out);
    judged(s, out);
    return true;
}

bool yonder_scripts_head(yonder_scripts_t *s, uint32_t token, const os64_dom_response_t *head,
                         os64_js_outcome_t *out)
{
    return streamed_step(s, token, STEP_HEAD, head, NULL, 0, false, out);
}

bool yonder_scripts_piece(yonder_scripts_t *s, uint32_t token, const uint8_t *bytes, size_t length,
                          os64_js_outcome_t *out)
{
    return streamed_step(s, token, STEP_PIECE, NULL, bytes, length, false, out);
}

bool yonder_scripts_end(yonder_scripts_t *s, uint32_t token, bool ok, os64_js_outcome_t *out)
{
    return streamed_step(s, token, STEP_END, NULL, NULL, 0, ok, out);
}

bool yonder_scripts_take_navigation(yonder_scripts_t *s, os64_dom_navigation_t *ask)
{
    os64_memset(ask, 0, sizeof(*ask));
    return s != NULL && s->dom != NULL && os64_dom_take_navigation(s->dom, ask);
}

void yonder_scripts_set_execution_ms(yonder_scripts_t *s, uint64_t ms)
{
    if (s == NULL || ms == 0 || member_refused(s))
        return;
    s->options.execution_ms = ms;
    os64_js_outcome_t out;
    if (runtime_of(s) != NULL)
        (void)os64_js_set_execution_ms(runtime_of(s), ms, &out);
}

uint64_t yonder_scripts_execution_ms(const yonder_scripts_t *s)
{
    if (s == NULL)
        return 0;
    s = top(s);
    return s->leave_ms != 0 ? s->leave_ms : s->options.execution_ms;
}

size_t yonder_scripts_memory_bytes(const yonder_scripts_t *s)
{
    if (s == NULL) return 0;
    s = top(s);
    return s->options.memory_bytes != 0 ? s->options.memory_bytes : os64_js_default_limits().memory_bytes;
}

size_t yonder_scripts_heap_peak(const yonder_scripts_t *s)
{
    if (s == NULL) return 0;
    return runtime_of(s) != NULL ? os64_js_heap_peak(runtime_of(s)) : top(s)->heap_peak;
}

size_t yonder_scripts_heap_bytes(const yonder_scripts_t *s)
{
    return s != NULL && runtime_of(s) != NULL ? os64_js_heap_bytes(runtime_of(s)) : 0;
}

size_t yonder_scripts_wrappers(const yonder_scripts_t *s, const os64_html_node_t **out, size_t cap,
                               os64_dom_wrappers_t *counts)
{
    *counts = (os64_dom_wrappers_t){0};
    return s != NULL && s->dom != NULL ? os64_dom_wrappers(s->dom, out, cap, counts) : 0;
}

void yonder_scripts_census(yonder_scripts_t *s, yonder_census_sheet_t *sheet, bool detail)
{
    if (s == NULL || member_refused(s) || sheet == NULL || runtime_of(s) == NULL || s->dom == NULL) return;
    yonder_census_owner(sheet, "dom", os64_dom_bytes(s->dom), 0, NULL);
    yonder_census_owner(sheet, "canvas", os64_dom_canvas_bytes(s->dom), 0, NULL);
    size_t held = 0;
    os64_dom_body_stats(s->dom, &held, NULL);
    yonder_census_owner(sheet, "bodies", held, 0, NULL);
    yonder_census_owner(sheet, "script", os64_js_heap_bytes(runtime_of(s)), 0, NULL);
    // The blob URL store's named bytes (BLOB_URLS.md § 1.6): bytes the page
    // copied out of its Blobs, outside the script heap.
    os64_dom_blob_usage_t blobs = os64_dom_blob_store_usage(blobs_of(s));
    yonder_census_owner(sheet, "blob urls", blobs.bytes, blobs.entries, "entries");
    // Each createObjectURL refused at the bound gets its FAILED line: other
    // browsers do not throw there, so a page that does not catch it stops
    // without a word, and the record is where the word is.
    for (; s->blob_refused_said < blobs.refused; s->blob_refused_said++) {
        char line[128];
        os64_snprintf(line, sizeof(line), "URL.createObjectURL refused: the page's blob URLs would hold more than %zu MiB",
                      (size_t)(OS64_DOM_BLOB_STORE_MAX >> 20));
        yonder_diag_failed_seen(s->options.diag, "blob url", line);
    }
    if (!detail) return;
    for (int k = 0; k < OS64_DOM_MEM_KINDS; k++) {
        os64_dom_mem_t m = os64_dom_memory(s->dom, (os64_dom_mem_kind_t)k);
        yonder_census_dom_kind(sheet, os64_dom_mem_kind_name((os64_dom_mem_kind_t)k), m.bytes, m.blocks);
    }
    int64_t began = os64_micros();
    sheet->script_known = os64_js_heap_census(runtime_of(s), &sheet->script);
    sheet->cost_us += (uint64_t)(os64_micros() - began);
}

bool yonder_scripts_ledger_running(const yonder_scripts_t *s)
{
    os64_js_ledger_totals_t totals;
    return s != NULL && runtime_of(s) != NULL && os64_js_ledger_totals(runtime_of(s), &totals) && totals.open != 0;
}

void yonder_scripts_ledger_layout(yonder_scripts_t *s, bool begin)
{
    os64_js_runtime_t *runtime = s != NULL ? runtime_of(s) : NULL;
    if (runtime == NULL)
        return;
    if (begin)
        os64_js_ledger_push(runtime, OS64_JS_LEDGER_LAYOUT);
    else
        os64_js_ledger_pop(runtime);
}

void yonder_scripts_ledger_reset(yonder_scripts_t *s)
{
    if (s != NULL && runtime_of(s) != NULL)
        os64_js_ledger_reset(runtime_of(s));
}

const os64_js_runtime_t *yonder_scripts_ledger(const yonder_scripts_t *s)
{
    os64_js_ledger_totals_t totals;
    os64_js_runtime_t *runtime = s != NULL ? runtime_of(s) : NULL;
    return runtime != NULL && os64_js_ledger_totals(runtime, &totals) ? runtime : NULL;
}

yonder_slow_counters_t yonder_scripts_slow_counters(const yonder_scripts_t *s)
{
    if (!s || !runtime_of(s) || !top(s)->measured_runtime) return (yonder_slow_counters_t){0};
    os64_js_collector_t c;
    os64_js_collector(runtime_of(s), &c);
    if (!c.limit) return (yonder_slow_counters_t){0};
    return (yonder_slow_counters_t){top(s)->measured_runtime, c.runs, c.ticks,
                                    os64_js_marker_overflows(runtime_of(s))};
}

void yonder_scripts_collector(const yonder_scripts_t *s, os64_js_collector_t *out)
{
    os64_js_collector(s != NULL ? runtime_of(s) : NULL, out);
}

// A member is alive while it and its root are: it is ended when its frame
// leaves LIVE and when its root retires.
bool yonder_scripts_alive(const yonder_scripts_t *s)
{
    return s != NULL && !s->dead && !top(s)->dead;
}

uint64_t yonder_scripts_tasks(const yonder_scripts_t *s)
{
    return s != NULL ? top(s)->tasks : 0;
}

uint64_t yonder_scripts_written(const yonder_scripts_t *s)
{
    return s != NULL ? s->written : 0;
}

const char *yonder_scripts_task_address(const yonder_scripts_t *s)
{
    return s != NULL ? s->task_address : NULL;
}

// How many of a stack overflow's callers its FAILED line names.
#define FAILURE_CALLERS 3

// The file a FAILED line names for `frame`, into `*file` and `*length`: the
// script's address; nothing (length 0) in the task's own script, whose line
// and column alone are its place; `inline` in the page's classic inline
// scripts; and anywhere else, the engine's own name for it.
static void frame_file(const yonder_scripts_t *s, const char *own, const os64_dom_frame_t *frame,
                       const char **file, size_t *length)
{
    bool page = false;
    const char *address = s != NULL ? os64_dom_frame_script(s->dom, frame, &page) : NULL;
    // A classic script's file is the binding's name for it, a module's its
    // own address (modules.c compiles it under its URL).
    if (address == NULL && !page && own != NULL && os64_strlen(own) == frame->file_length &&
        os64_memcmp(own, frame->file, frame->file_length) == 0)
        address = own;
    *file = frame->file;
    *length = frame->file_length;
    if (address != NULL && own != NULL && os64_streq(address, own)) {
        *length = 0;
    } else if (address != NULL) {
        *file = address;
        *length = os64_strlen(address);
    } else if (page) {
        *file = "inline";
        *length = os64_strlen(*file);
    }
}

// Whether `message` ends in the engine's words for a stack that ran out:
// QuickJS's, or V8's under its error dialect. The error's kind is not looked
// at: `new RegExp` in a recursion says the same words in a SyntaxError, and
// its callers are worth naming too.
static bool overflow_words(const char *message)
{
    static const char *const kWords[] = {"stack overflow", "Maximum call stack size exceeded"};
    size_t length = os64_strlen(message);
    for (size_t i = 0; i < sizeof(kWords) / sizeof(kWords[0]); i++) {
        size_t words = os64_strlen(kWords[i]);
        if (length >= words && os64_streq(message + length - words, kWords[i]))
            return true;
    }
    return false;
}

void yonder_scripts_failure(const yonder_scripts_t *s, const char *own, const char *message, const char *stack,
                            char *out, size_t cap)
{
    os64_dom_frame_t frame;
    if (!os64_dom_stack_frame(stack, &frame)) {
        os64_strcopy(out, cap, message);
        return;
    }
    // A throw inside the browser's own script (the Streams standard) is
    // marked at the front, so the record is not read as the page using
    // something yonder lacks. The mark says where, not whose fault.
    static const char kStreams[] = OS64_DOM_STREAMS_SCRIPT;
    bool ours = frame.file_length == sizeof(kStreams) - 1 && os64_memcmp(frame.file, kStreams, frame.file_length) == 0;
    const char *file;
    size_t file_length;
    frame_file(s, own, &frame, &file, &file_length);
    os64_snprintf(out, cap, "%s%s, at %.*s%s%.*s%s%u:%u", ours ? "(in " OS64_DOM_STREAMS_SCRIPT ") " : "", message,
                  (int)frame.function_length,
                  frame.function != NULL ? frame.function : "", frame.function != NULL ? " " : "", (int)file_length,
                  file, file_length != 0 ? ":" : "", frame.line, frame.column);
    // A stack overflow's place is a recursion, which one frame does not
    // show: the frames that called it, a cycle of the same places, do
    // (YONDER_DIAGNOSTICS.md § As built). Each caller is its function and
    // line:col, with its file (frame_file's) when it is not the first
    // frame's.
    if (!overflow_words(message))
        return;
    const char *first_file = file;
    size_t first_length = file_length;
    const char *next = frame.file + frame.file_length;
    for (int k = 0; k < FAILURE_CALLERS; k++) {
        while (*next != '\0' && *next != '\n')
            next++;
        if (*next == '\0' || !os64_dom_stack_frame(next + 1, &frame))
            break;
        frame_file(s, own, &frame, &file, &file_length);
        bool elsewhere = file_length != first_length || os64_memcmp(file, first_file, file_length) != 0;
        // The task's own script, named by nothing beside a first frame in
        // another file, is named by its own name, or it would read as that
        // file's.
        if (elsewhere && file_length == 0 && own != NULL) {
            file = own;
            file_length = os64_strlen(own);
        }
        size_t at = os64_strlen(out);
        os64_snprintf(out + at, cap - at, "%s%.*s%s%.*s%s%u:%u", k == 0 ? ", called from " : ", ",
                      (int)frame.function_length, frame.function != NULL ? frame.function : "",
                      frame.function != NULL ? " " : "", elsewhere ? (int)file_length : 0, file,
                      elsewhere ? ":" : "", frame.line, frame.column);
        next = frame.file + frame.file_length;
    }
}

int64_t yonder_scripts_task_us(const yonder_scripts_t *s)
{
    return s != NULL ? s->task_us : -1;
}

bool yonder_scripts_task_from_bytecode(const yonder_scripts_t *s)
{
    return s != NULL && s->task_us >= 0 && s->task_from_bytecode;
}

yonder_diag_t *yonder_scripts_diag(const yonder_scripts_t *s)
{
    return s != NULL ? s->options.diag : NULL;
}

uint64_t yonder_scripts_document_serial(const yonder_scripts_t *s)
{
    return s != NULL ? s->options.serial : 0;
}

uint64_t yonder_scripts_window_serial(const yonder_scripts_t *s)
{
    return s != NULL ? s->window_serial : 0;
}

void yonder_scripts_set_cookies(yonder_scripts_t *s, const os64_dom_cookies_t *cookies)
{
    if (s == NULL) return;
    if (cookies != NULL) s->cookies = *cookies;
    else os64_memset(&s->cookies, 0, sizeof(s->cookies));
    os64_dom_set_cookies(s->dom, &s->cookies);
}

const char *yonder_scripts_url(const yonder_scripts_t *s)
{
    return s != NULL ? s->url : NULL;
}

void yonder_scripts_record_key(const char *name, const char *address, const char *frame_url,
                               char *out, size_t cap)
{
    size_t frame_len = frame_url != NULL ? os64_strlen(frame_url) : 0;
    bool frames_own = frame_url != NULL && os64_strlen(name) >= frame_len &&
                      os64_memcmp(name, frame_url, frame_len) == 0 && (name[frame_len] == '\0' || name[frame_len] == '#');
    if (address != NULL)
        os64_snprintf(out, cap, "script %s", address);
    else if (frame_url != NULL && !frames_own)
        os64_snprintf(out, cap, "script %s in %s", name, frame_url);
    else
        os64_snprintf(out, cap, "script %s", name);
}

bool yonder_scripts_requester(const yonder_scripts_t *s, way_origin_t *origin, const char **address)
{
    // A root asks as its address says, unless its sandbox refuses it an
    // origin: then as the opaque one its binding was given (frames_origin),
    // or, before the binding is made (a parser-blocking src script is asked
    // for before any script runs), as the one its page minted
    // (options.sandbox_origin, the one the binding is then given), or with
    // none minted as an opaque one equal to nothing.
    if (s == NULL || (s->frame == NULL && !(s->options.sandbox & WAY_SANDBOX_ORIGIN)))
        return false;
    if (origin != NULL && s->frame == NULL && s->kept == NULL)
        *origin = s->options.sandbox_origin.opaque ? s->options.sandbox_origin : (way_origin_t){.opaque = true};
    else if (origin != NULL)
        *origin = s->origin;
    *address = requester_address(s);
    return true;
}

bool yonder_scripts_origin(const yonder_scripts_t *s, way_origin_t *origin)
{
    if (s == NULL || s->dom == NULL || (s->kept == NULL && s->frame == NULL))
        return false;
    *origin = s->origin;
    return true;
}

const char *yonder_scripts_referrer(const yonder_scripts_t *s)
{
    return s != NULL && !s->url_cut && !(s->options.sandbox & WAY_SANDBOX_ORIGIN) ? s->url : NULL;
}

const char *yonder_scripts_document_referrer(const yonder_scripts_t *s)
{
    return s != NULL && s->referrer != NULL ? s->referrer : "";
}

bool yonder_scripts_encrypted(const yonder_scripts_t *s)
{
    return s != NULL && s->options.encrypted;
}

void yonder_scripts_set_url(yonder_scripts_t *s, const char *url)
{
    if (s != NULL && url != NULL)
        s->url_cut = os64_strcopy(s->url, sizeof(s->url), url) >= sizeof(s->url);
}

bool yonder_scripts_history_moved(yonder_scripts_t *s, const char *url, const char *state, size_t length)
{
    if (url == NULL || member_refused(s))
        return false;
    if (s == NULL)
        return true;
    if (s->dom != NULL && !s->dead && !os64_dom_history_moved(s->dom, url, state, length))
        return false;
    if (s->dom == NULL && !s->dead) {
        // No binding yet: the state waits for the one ensure_runtime makes.
        char *kept = NULL;
        if (state != NULL) {
            kept = os64_malloc(length + 1);
            if (kept == NULL)
                return false;
            os64_memcpy(kept, state, length);
            kept[length] = '\0';
        }
        os64_free(s->entry_state);
        s->entry_state = kept;
    }
    s->url_cut = os64_strcopy(s->url, sizeof(s->url), url) >= sizeof(s->url);
    return true;
}

uint64_t yonder_scripts_history_entry(const yonder_scripts_t *s)
{
    return s != NULL && s->dom != NULL ? os64_dom_history_entry(s->dom) : 0;
}

bool yonder_scripts_history_event(yonder_scripts_t *s, const os64_dom_history_event_t *event,
                                  os64_js_outcome_t *out)
{
    os64_memset(out, 0, sizeof(*out));
    if (s == NULL || member_refused(s) || s->dead || s->dom == NULL ||
        !os64_dom_listens(s->dom, event->hashchange ? "hashchange" : "popstate"))
        return false;
    s->written = 0;
    s->task_address = NULL;
    os64_dom_history_event(s->dom, event, out);
    judged(s, out);
    return true;
}

// `s`'s view step, a root's or a member's. The root's door
// (yonder_scripts_view_step) refuses a member and keeps the root's cadence;
// a frame's is asked when its view moved (yonder_frame_view_step).
static bool view_step(yonder_scripts_t *s, os64_js_outcome_t *out)
{
    os64_memset(out, 0, sizeof(*out));
    if (s == NULL || s->dead || s->dom == NULL)
        return false;
    s->written = 0;
    s->task_address = NULL;
    if (!os64_dom_view_step(s->dom, out))
        return false;
    judged(s, out);
    return true;
}

bool yonder_scripts_view_step(yonder_scripts_t *s, os64_js_outcome_t *out)
{
    os64_memset(out, 0, sizeof(*out));
    if (s == NULL || member_refused(s) || s->dead || s->dom == NULL)
        return false;
    s->view_asked_ms = now_ms(s);
    return view_step(s, out);
}

bool yonder_scripts_view_due(const yonder_scripts_t *s, uint64_t now)
{
    return yonder_scripts_view_due_at(s) <= now;
}

uint64_t yonder_scripts_view_due_at(const yonder_scripts_t *s)
{
    return s != NULL && !s->dead && s->dom != NULL ? s->view_asked_ms + YONDER_SCRIPTS_VIEW_CADENCE_MS
                                                   : UINT64_MAX;
}

bool yonder_scripts_view_owed(const yonder_scripts_t *s)
{
    return s != NULL && !s->dead && s->dom != NULL && os64_dom_view_owed(s->dom);
}

size_t yonder_scripts_intersections_observed(const yonder_scripts_t *s)
{
    return s != NULL && !s->dead ? os64_dom_intersections_observed(s->dom) : 0;
}

bool yonder_scripts_intersections_owed(const yonder_scripts_t *s)
{
    return s != NULL && !s->dead && os64_dom_intersections_owed(s->dom);
}

uint64_t yonder_scripts_intersections_next(const yonder_scripts_t *s)
{
    return s != NULL && !s->dead ? os64_dom_intersections_next(s->dom) : UINT64_MAX;
}

bool yonder_scripts_intersections_update(yonder_scripts_t *s)
{
    return s != NULL && !s->dead && s->dom != NULL && os64_dom_intersections_update(s->dom);
}

bool yonder_scripts_intersections_due(const yonder_scripts_t *s)
{
    return s != NULL && !s->dead && os64_dom_intersections_due(s->dom);
}

size_t yonder_scripts_resizes_observed(const yonder_scripts_t *s)
{
    return s != NULL && !s->dead ? os64_dom_resizes_observed(s->dom) : 0;
}

void yonder_scripts_body_stats(const yonder_scripts_t *s, size_t *held, uint64_t *refused)
{
    os64_dom_body_stats(s != NULL ? s->dom : NULL, held, refused);
}

bool yonder_scripts_resizes_owed(const yonder_scripts_t *s)
{
    return s != NULL && !s->dead && os64_dom_resizes_owed(s->dom);
}

bool yonder_scripts_resizes_step(yonder_scripts_t *s, os64_js_outcome_t *out)
{
    os64_memset(out, 0, sizeof(*out));
    if (s == NULL || member_refused(s) || s->dead || s->dom == NULL)
        return false;
    s->written = 0;
    s->task_address = NULL;
    if (!os64_dom_resizes_step(s->dom, out))
        return false;
    judged(s, out);
    return true;
}

bool yonder_scripts_intersections_fire(yonder_scripts_t *s, os64_js_outcome_t *out)
{
    os64_memset(out, 0, sizeof(*out));
    if (s == NULL || member_refused(s) || s->dead || s->dom == NULL)
        return false;
    s->written = 0;
    s->task_address = NULL;
    if (!os64_dom_intersections_fire(s->dom, out))
        return false;
    judged(s, out);
    return true;
}

bool yonder_scripts_scroll_manual(const yonder_scripts_t *s)
{
    return s != NULL && !s->dead && os64_dom_history_manual(s->dom);
}

void yonder_scripts_set_user_agent(yonder_scripts_t *s, const char *(*provider)(void *), void *opaque)
{
    if (s == NULL) return;
    s->user_agent = provider;
    s->user_agent_opaque = opaque;
    os64_dom_set_user_agent(s->dom, provider, opaque);
}

void yonder_scripts_agent_changed(yonder_scripts_t *s)
{
    if (s == NULL || member_refused(s)) return;
    if (s->dom != NULL) os64_dom_set_user_agent(s->dom, s->user_agent, s->user_agent_opaque);
    for (yonder_frame_t *f = s->frames; f != NULL; f = f->next)
        if (f->state == FRAME_LIVE && f->own != NULL && f->own->dom != NULL)
            os64_dom_set_user_agent(f->own->dom, f->own->user_agent, f->own->user_agent_opaque);
}

void yonder_scripts_mark(yonder_scripts_t *s, os64_dom_milestone_t which, uint64_t now_us)
{
    if (s == NULL || (unsigned)which >= OS64_DOM_TIMING_COUNT)
        return;
    s->timing.at[which] = now_us > s->timing.origin_us ? now_us - s->timing.origin_us : 0;
}

const os64_dom_timing_t *yonder_scripts_timing(const yonder_scripts_t *s)
{
    return s != NULL ? &s->timing : NULL;
}

size_t yonder_scripts_adopted(const yonder_scripts_t *s, const os64_html_node_t *root,
                              os64_dom_adopted_sheet_t *out, size_t cap)
{
    return s != NULL && s->dom != NULL ? os64_dom_adopted(s->dom, root, out, cap) : 0;
}

bool yonder_scripts_sheet_text(const yonder_scripts_t *s, const os64_html_node_t *node,
                               os64_dom_adopted_sheet_t *out)
{
    return s != NULL && s->dom != NULL && os64_dom_sheet_text(s->dom, node, out);
}

bool yonder_scripts_sheet_disabled(const yonder_scripts_t *s, const os64_html_node_t *node)
{
    return s != NULL && s->dom != NULL && os64_dom_sheet_disabled(s->dom, node);
}

uint64_t yonder_scripts_link_enabled(const yonder_scripts_t *s, const os64_html_node_t *link)
{
    return s != NULL && s->dom != NULL ? os64_dom_link_enabled(s->dom, link) : 0;
}

uint64_t yonder_scripts_storage_due(const yonder_scripts_t *s)
{
    if (s == NULL)
        return UINT64_MAX;
    uint64_t due = s->dom != NULL ? os64_dom_storage_due(s->dom) : UINT64_MAX;
    for (const yonder_scripts_t *m = s->storage_owed; m != NULL; m = m->storage_next) {
        uint64_t its = os64_dom_storage_due(m->dom);
        if (its < due)
            due = its;
    }
    return due;
}

void yonder_scripts_storage_settle(yonder_scripts_t *s)
{
    if (s == NULL)
        return;
    if (s->dom != NULL)
        os64_dom_storage_settle(s->dom);
    storage_listed_settle(s);
}

bool yonder_scripts_leave(yonder_scripts_t *s)
{
    // The events of a leaving are the Modern Web arc's surface.
    if (s == NULL || s->dead || s->frame != NULL || !s->options.modern)
        return false;
    // A body's `onunload` that is no handler here is said now: libdom has
    // the word for a listener a script adds.
    const os64_dom_handler_mask_t unload = os64_dom_handler_bit("unload"), named = handler_types(s);
    if (s->options.unload_refused && (named & unload) != 0)
        unload_refused(s);
    if (s->dom == NULL) {
        os64_js_outcome_t out;
        if ((named & (os64_dom_handler_bit("pagehide") | (s->options.unload_refused ? 0 : unload))) == 0)
            return false;
        if (!ensure_runtime(s, &out)) {
            retire(s);
            return false;
        }
    }
    s->leaving = true;
    os64_dom_leaving(s->dom);
    // What is shut to the page is shut through its frames' windows, whose
    // functions its handlers may call.
    for (yonder_frame_t *f = s->frames; f != NULL; f = f->next)
        if (f->own != NULL)
            os64_dom_leaving(f->own->dom);
    return true;
}

bool yonder_scripts_leaving(const yonder_scripts_t *s)
{
    return s != NULL && s->leaving;
}

void yonder_scripts_hide(yonder_scripts_t *s)
{
    if (s != NULL && !s->dead && s->dom != NULL)
        os64_dom_set_hidden(s->dom, true);
}

void yonder_scripts_leave_limit(yonder_scripts_t *s, uint64_t ms)
{
    if (s == NULL || s->dead || ms == 0 || member_refused(s))
        return;
    s->leave_ms = ms;
    os64_js_outcome_t out;
    if (runtime_of(s) != NULL)
        (void)os64_js_set_execution_ms(runtime_of(s), ms, &out);
}

bool yonder_scripts_unload_refused(const yonder_scripts_t *s)
{
    return s != NULL && s->options.unload_refused;
}

uint64_t yonder_scripts_listener_calls(const yonder_scripts_t *s)
{
    return s != NULL ? os64_dom_listener_calls(s->dom) : 0;
}

void yonder_scripts_depart(yonder_scripts_t *s)
{
    if (s != NULL && !s->dead)
        retire(s);
}

const char *yonder_scripts_window_name(const yonder_scripts_t *s, size_t *length)
{
    *length = 0;
    if (s == NULL || s->frame != NULL || s->dom == NULL || !s->window_named)
        return NULL;
    const char *name = os64_dom_window_name(s->dom, length);
    return name != NULL ? name : "";
}

void yonder_scripts_storage_forget(yonder_scripts_t *s)
{
    if (s == NULL)
        return;
    if (s->dom != NULL)
        os64_dom_storage_forget(s->dom);
    // The page's frames forget theirs too, so no commit a frame left
    // pending lands after the store was emptied.
    for (yonder_frame_t *f = s->frames; f != NULL; f = f->next)
        if (f->own != NULL && f->own->dom != NULL) {
            os64_dom_storage_forget(f->own->dom);
            storage_unlist(f->own);
        }
}

/* These presentation reads enter no script and create no runtime. */
bool yonder_scripts_canvas_bitmap(yonder_scripts_t *s, const os64_html_node_t *node, canvas_bitmap_t *out)
{
    return s && os64_dom_canvas_bitmap(s->dom, node, out);
}
void yonder_scripts_canvas_visit_damage(yonder_scripts_t *s,os64_dom_canvas_damage_fn visit,void *opaque)
{
    if(s)os64_dom_canvas_visit_damage(s->dom,visit,opaque);
}
uint64_t yonder_scripts_canvas_touches(const yonder_scripts_t *s)
{
    return s ? os64_dom_canvas_touches(s->dom) : 0;
}
void yonder_scripts_canvas_painted(yonder_scripts_t *s, const os64_html_node_t *node)
{
    if (s) os64_dom_canvas_painted(s->dom, node);
}

// Whether the document holds a media element: looked for once per tree
// version, and only while the page has no runtime.
static bool media_in_document(yonder_scripts_t *s)
{
    uint64_t version = os64_html_version(s->doc);
    if (s->media_scanned && s->media_version == version)
        return s->media_found;
    s->media_found = false;
    const os64_html_node_t *root = s->doc->document;
    for (const os64_html_node_t *at = root; at != NULL && !s->media_found;
         at = os64_html_shadow_including_next(root, at))
        s->media_found = at->kind == OS64_HTML_ELEMENT && at->ns == OS64_HTML_NS_HTML &&
                         (at->tag == OS64_HTML_TAG_AUDIO || at->tag == OS64_HTML_TAG_VIDEO);
    s->media_version = version;
    s->media_scanned = true;
    return s->media_found;
}

bool yonder_scripts_media_turn(yonder_scripts_t *s)
{
    if (s == NULL || s->dead || !s->options.modern)
        return false;
    // A page that never ran a script still has its media elements: the
    // binding they live in is made for the first one, as a handler
    // attribute's is (dispatch_event).
    if (s->dom == NULL) {
        if (!media_in_document(s))
            return false;
        os64_js_outcome_t out;
        if (!ensure_runtime(s, &out)) {
            retire(s);
            return false;
        }
    }
    return s->dom != NULL && os64_dom_media_turn(s->dom);
}

uint64_t yonder_scripts_media_next(const yonder_scripts_t *s)
{
    return s != NULL && !s->dead && s->options.modern && s->dom != NULL ? os64_dom_media_next(s->dom) : UINT64_MAX;
}

bool yonder_scripts_media_pending(const yonder_scripts_t *s)
{
    return s != NULL && !s->dead && s->dom != NULL && os64_dom_media_due(s->dom);
}

bool yonder_scripts_media_fire(yonder_scripts_t *s, os64_js_outcome_t *out)
{
    os64_memset(out, 0, sizeof(*out));
    if (s == NULL || s->dead || s->dom == NULL)
        return false;
    s->written = 0;
    s->task_address = NULL;
    if (!os64_dom_media_fire(s->dom, out))
        return false;
    judged(s, out);
    return true;
}

bool yonder_scripts_mse_counts(const yonder_scripts_t *s, os64_dom_mse_counts_t *out)
{
    if (s == NULL || s->dead || s->dom == NULL) {
        os64_memset(out, 0, sizeof(*out));
        return false;
    }
    return os64_dom_mse_counts(s->dom, out);
}

bool yonder_scripts_media_view(yonder_scripts_t *s, const os64_html_node_t *node, os64_dom_media_view_t *out)
{
    if (s == NULL || s->dead || s->dom == NULL) {
        os64_memset(out, 0, sizeof(*out));
        return false;
    }
    return os64_dom_media_view(s->dom, node, out);
}

os64_js_status_t yonder_scripts_media_control(yonder_scripts_t *s, const os64_html_node_t *node,
                                              os64_dom_media_control_t what, double value, os64_js_outcome_t *out)
{
    os64_memset(out, 0, sizeof(*out));
    if (s == NULL || s->dead || s->dom == NULL)
        return OS64_JS_OK;
    s->written = 0;
    s->task_address = NULL;
    s->task_us = -1;
    if (os64_dom_media_control(s->dom, node, what, value, out) && what == OS64_DOM_MEDIA_PLAY)
        judged(s, out);
    return out->status;
}

bool yonder_scripts_media_session(yonder_scripts_t *s, os64_dom_media_session_t *out)
{
    os64_memset(out, 0, sizeof(*out));
    if (s == NULL)
        return false;
    // A page with no binding (no script, no media element), or one whose
    // binding was retired, has nothing to say: stopped, an answer, not a
    // refusal. A binding with no session (the Modern Web off) answers so
    // itself.
    if (s->dead || s->dom == NULL)
        return true;
    return os64_dom_media_session_state(s->dom, out);
}

os64_js_status_t yonder_scripts_media_session_action(yonder_scripts_t *s, os64_dom_media_session_action_t action,
                                                     os64_js_outcome_t *out)
{
    os64_memset(out, 0, sizeof(*out));
    if (s == NULL || s->dead || s->dom == NULL)
        return OS64_JS_OK;
    s->written = 0;
    s->task_address = NULL;
    s->task_us = -1;
    if (os64_dom_media_session_action(s->dom, action, out))
        judged(s, out);
    return out->status;
}

bool yonder_scripts_activated(const yonder_scripts_t *s)
{
    return s != NULL && s->activated;
}

void yonder_scripts_activate(yonder_scripts_t *s)
{
    if (s != NULL)
        activation_mark(s, (int64_t)yonder_now_us());
}

void yonder_scripts_activation_notify(yonder_scripts_t *s)
{
    if (s != NULL)
        activation_notify(s);
}

void yonder_scripts_activation_notify_origin(yonder_scripts_t *t, const way_origin_t *origin)
{
    if (t == NULL || origin == NULL)
        return;
    int64_t now = (int64_t)yonder_now_us();
    if (way_origin_same(&t->origin, origin))
        activation_mark(t, now);
    for (struct yonder_frame *f = t->frames; f != NULL; f = f->next)
        if (f->state == FRAME_LIVE && f->own != NULL && way_origin_same(&f->own->origin, origin))
            activation_mark(f->own, now);
}

void yonder_scripts_activate_since(yonder_scripts_t *s, int64_t at_us)
{
    if (s != NULL) {
        s->activated = true;
        if (at_us > s->activated_us)
            s->activated_us = at_us;
    }
}

bool yonder_scripts_activation_consume(yonder_scripts_t *s, int64_t now_us)
{
    if (s == NULL || s->activated_us < 0 || now_us - s->activated_us > YONDER_ACTIVATION_US)
        return false;
    // HTML's consume user activation: every window of the page loses its
    // transient activation, whichever one used it up.
    yonder_scripts_t *t = top(s);
    s->activated_us = -1;
    t->activated_us = -1;
    for (struct yonder_frame *f = t->frames; f != NULL; f = f->next)
        if (f->own != NULL)
            f->own->activated_us = -1;
    return true;
}

void yonder_scripts_fullscreen_settled(yonder_scripts_t *s, bool entered)
{
    if (s != NULL && !s->dead)
        os64_dom_fullscreen_settled(s->dom, entered);
}

void yonder_scripts_fullscreen_exit(yonder_scripts_t *s)
{
    if (s != NULL && !s->dead)
        os64_dom_fullscreen_exit(s->dom);
}

const os64_html_node_t *yonder_scripts_fullscreen_element(const yonder_scripts_t *s)
{
    return s != NULL && !s->dead ? os64_dom_fullscreen_element(s->dom) : NULL;
}

os64_js_status_t yonder_scripts_fullscreen_request(yonder_scripts_t *s, const os64_html_node_t *node,
                                                   os64_js_outcome_t *out)
{
    os64_memset(out, 0, sizeof(*out));
    if (s == NULL || s->dead || s->dom == NULL)
        return OS64_JS_OK;
    s->written = 0;
    s->task_address = NULL;
    s->task_us = -1;
    if (os64_dom_fullscreen_request(s->dom, node, out))
        judged(s, out);
    return out->status;
}

bool yonder_scripts_fullscreen_allowed(const yonder_scripts_t *s, const os64_html_node_t *node)
{
    return s != NULL && !s->dead && s->dom != NULL && os64_dom_fullscreen_allowed(s->dom, node);
}

// A key whose press is no activation: Escape, and a modifier pressed alone
// (Chrome 159; kit frames-f3/click CLICK3_STATE.md, U3). A key pressed
// with a modifier held is the key's own press and counts.
static bool key_activates(const char *key)
{
    static const char *const kNot[] = {"Escape", "Shift", "Control", "Alt", "AltGraph", "Meta", "CapsLock"};
    if (key == NULL)
        return true;
    for (size_t i = 0; i < sizeof kNot / sizeof kNot[0]; i++)
        if (os64_streq(key, kNot[i]))
            return false;
    return true;
}

// HTML's activation-triggering input events: a key's press (key_activates),
// a button pressed, a click. Each one notifies the page (activation_notify)
// and is the moment of the transient activation (activated_us).
static void activation_note(yonder_scripts_t *s, const os64_dom_event_t *event)
{
    if (event->type == NULL)
        return;
    bool now = false;
    if (event->kind == OS64_DOM_EVENT_KEY)
        now = os64_streq(event->type, "keydown") && key_activates(event->key);
    else if (event->kind == OS64_DOM_EVENT_MOUSE || event->kind == OS64_DOM_EVENT_POINTER)
        now = os64_streq(event->type, "mousedown") || os64_streq(event->type, "pointerdown") ||
              os64_streq(event->type, "click");
    if (now)
        activation_notify(s);
}

bool yonder_scripts_images_pending(const yonder_scripts_t *s)
{ return s&&!s->dead&&os64_dom_image_event(s->dom,NULL,NULL,false); }
void yonder_scripts_images_read(const yonder_scripts_t *s)
{ if(s&&!s->dead)os64_dom_images_read(s->dom); }
bool yonder_scripts_image_fire(yonder_scripts_t *s,os64_js_outcome_t *out)
{
    const os64_html_node_t *node;bool failed;
    if(!s||s->dead||!os64_dom_image_event(s->dom,&node,&failed,true))return false;
    os64_dom_event_t event={.type=failed?"error":"load"};bool prevented=false;
    yonder_scripts_dispatch(s,node,&event,&prevented,out);
    // Its decode() promises, after the event, as their own task.
    os64_js_outcome_t settled;
    if(!s->dead&&os64_dom_image_settle(s->dom,node,failed,&settled)&&settled.status!=OS64_JS_OK&&
       out->status==OS64_JS_OK)
        *out=settled;
    return true;
}

bool yonder_scripts_owe(yonder_scripts_t *s, const os64_html_node_t *node, bool failed)
{
    return yonder_scripts_owe_guarded(s, node, failed, NULL, NULL);
}

bool yonder_scripts_owe_guarded(yonder_scripts_t *s, const os64_html_node_t *node, bool failed,
                                bool (*valid)(void *), void *ctx)
{
    if (s == NULL || s->dead || node == NULL)
        return false;
    if (s->owed_count == s->owed_cap && s->owed_next > 0) {
        s->owed_count -= s->owed_next;
        os64_memmove(s->owed, s->owed + s->owed_next, s->owed_count * sizeof(*s->owed));
        s->owed_next = 0;
    }
    if (s->owed_count == s->owed_cap) {
        if (s->owed_cap > UINT32_MAX / 2)
            return false;
        uint32_t cap = s->owed_cap != 0 ? s->owed_cap * 2 : 16;
        Owed *owed = os64_realloc(s->owed, cap * sizeof(*owed));
        if (owed == NULL)
            return false;
        s->owed = owed;
        s->owed_cap = cap;
    }
    os64_html_hold(s->doc, node);
    s->owed[s->owed_count++] = (Owed){node, failed, valid, ctx};
    return true;
}

bool yonder_scripts_owed_pending(const yonder_scripts_t *s)
{
    return s != NULL && !s->dead && s->owed_next < s->owed_count;
}

// Owed events go oldest first until one is heard: a heard one is a task,
// so a turn runs at most one, while one no listener is called for runs no
// script and costs a dispatch, and a script that inserts a `style` per
// component owes hundreds at once (LOAD_EVENTS.md § 3.2). Heard means a
// listener ran, not that the page listens for the type somewhere: one
// window `load` listener would make every element's `load` a turn of its
// own. A dispatch that failed (a runtime that could not be made for a
// handler attribute, a limit) is a task too, so its failure is reported.
bool yonder_scripts_owed_fire(yonder_scripts_t *s, os64_js_outcome_t *out)
{
    os64_memset(out, 0, sizeof(*out));
    while (s != NULL && !s->dead && s->owed_next < s->owed_count) {
        Owed one = s->owed[s->owed_next++];
        if (one.valid != NULL && !one.valid(one.ctx)) {
            os64_html_release(s->doc, one.node);
            if (s->owed_next == s->owed_count)
                s->owed_next = s->owed_count = 0;
            continue;
        }
        s->task_address = NULL;
        s->task_us = -1;
        s->written = 0;
        const os64_dom_event_t event = {.type = one.failed ? "error" : "load"};
        uint64_t calls = os64_dom_listener_calls(s->dom);
        (void)dispatch_event(s, one.node, &event, NULL, out);
        os64_html_release(s->doc, one.node);
        if (s->owed_next == s->owed_count)
            s->owed_next = s->owed_count = 0;
        if (os64_dom_listener_calls(s->dom) != calls || out->status != OS64_JS_OK) {
            if (!s->dead)               // a runtime that could not be made is retired already
                judged(s, out);
            return true;
        }
    }
    return false;
}
