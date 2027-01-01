# IFRAME.md — a document inside a document: frames, realms and the window proxy

*Tier 1 of the Modern Web arc ([MODERN_WEB.md](MODERN_WEB.md)). Design
by Fable; code reconciliation by Quinn, 2026-11-09, against `userland`
`91ad9413` (through percentage heights, PR #517). This is a design, not
an implementation or an acceptance report. The navigation-history and
popup rulings below stand. The source map distinguishes existing code
from the ownership, realm and host-loop work still required. Historical
corpus counts are dated observations, not a new census.*

*HTTP/2 coordination was checked against Fable's design at `425e6c99`;
H2.0's bell and H2.2's connection cap are dependencies only where named
below, not capabilities claimed for this source baseline. The next arc
is frames, then Workers. Delivery is one PR a slice into the
`frames-integration` branch, which Chris reviews whole before `userland`
(§ The cut; ruled 2026-12-04).*

## What this settles

1. **A frame's content is a Page, and the window holds a TREE of Pages.**
   Today one yonder window owns one `Page` on screen and one in each of
   two waiting roles. After this, every `Page` has a parent (NULL at the
   root), the frame element it fills, and its child frames; `g.page`
   stays the root the address bar, the stop button, the history and the
   record belong to, and each waiting role is the root of its own tree.
   Everything a Page owns today (document, sheets, cascade, layout tree,
   pictures, scroll, script host, serial) a frame's Page owns the same
   way, so the frame's loading, layout and painting are the code that
   loads, lays out and paints a page, called once more per frame. No
   second kind of page exists.
2. **One engine runtime per top-level page, one realm per document.** The
   JavaScript runtime stays the top-level page's (its heap, its memory
   limit, its job queue, its teardown); each document in the tree gets a
   realm of its own, a QuickJS context in that runtime, with its own
   global object, intrinsics and prototypes. Sharing one runtime across
   this tree is Yonder's implementation choice, not a requirement that
   HTML puts cross-origin documents in one agent. Documents that can
   synchronously share objects need coordinated execution; QuickJS
   contexts can share objects inside one runtime, but runtimes cannot.
   The runtime stays on its creating thread. Frames get no dedicated
   execution threads; their animation joins the window's rendering loop
   (§ Scheduling and animation). libjs gains realms; libdom
   gains the per-runtime CLUSTER that owns what is shared (the class
   registrations, the document-to-binding registry) and one binding per
   document; a new node wrapper uses its document's realm, whoever first
   asks for it. Adoption preserves an already-created wrapper's identity
   and prototype (§ Retained ownership).
3. **Script sees the window proxy and never the global object.** One
   proxy per browsing context, the same JavaScript object across every
   document that context shows, forwarding to the current document's
   global. `window`, `self`, `globalThis`, `frames`, the `this` of a
   sloppy function and of a top-level script answer that context's proxy;
   `top`, `parent` and `contentWindow` answer the appropriate context's
   proxy. Identity holds across the
   boundary (`parent.frames[0] === window` inside the frame is true, and
   `window.top === window` in a top-level page stays true). The engine
   substitutes the global object for an undefined `this` at
   `OP_push_this`; the proposed engine patch makes that substitute a
   per-context value the binding sets to the proxy. The rest of the
   global/WindowProxy behavior has its own proof in F1.
4. **Cross-origin access follows HTML's security algorithms.** Two
   documents are same-origin when their origins compare equal, exactly
   (scheme, host, port; an opaque origin only to itself). Across origins
   the proxy answers `window`, `self`, `location` (as a location proxy
   whose only verbs are setting `href` and `replace`), `close`,
   `closed`, `focus`, `blur`, `frames`, `length`, `top`, `opener`,
   `parent`, `postMessage`, and indexed child windows. The restricted
   child-target-name case in WindowProxy's `[[GetOwnProperty]]` also applies;
   arbitrary element IDs/names do not grant cross-origin access.
   Implement HTML's WindowProxy and Location
   internal methods, including descriptor/enumeration behavior and the
   specified `then`/symbol fallbacks; a blanket "everything else throws"
   is not that contract (§ The cluster and the window proxy).
   `document.domain` never relaxes it (P1-W's `originAgentCluster` is
   true, the modern default).
5. **A frame lays out AFTER its parent, paints clipped inside its box,
   and is hit through its box.** An `iframe` is a replaced box whose
   size comes from CSS and its attributes and never from its content, so
   the parent's layout finishes without the child, and each frame's
   `flow_layout` then runs as a sibling call with the box's content size
   as its viewport. Nothing nests inside `flow_layout`, which is what
   lets yonder's one-at-a-time layout state stay one at a time. A frame
   whose layout inputs are unchanged can reuse its existing layout.
6. **A frame's navigation adds no session entry.** Back and forward move
   the top-level page only; a frame navigating (its `src` set, a link
   followed inside it, `location` assigned, `pushState`) replaces its
   own current entry and pushes nothing into the joint history; a
   same-document change does not replace the document. The standard's
   joint session history makes Back step through a page's ad rotations,
   which is the web's most-complained-about behaviour, and one person on
   one machine gets the useful half. DIVERGENCES.md row. Ruled (§ Rulings).
7. **A removed frame's backing is not freed under its running script.**
   Removal or navigation updates observable context state at the specified
   point; destructive host cleanup waits until the running task and its
   checkpoint have unwound. The task removing a frame may be its own
   script. A departed document keeps the backing needed by retained
   nodes, functions and native objects (the parent may have kept
   `contentDocument`, a Blob or a
   Canvas context). The existing wrapper registry holds values strongly;
   "free at the last wrapper finalizer" is not an implemented lifetime
   mechanism. F1 must prove the release model in § Retained ownership
   before F2 can retire child documents independently.
8. **An overrun has a runtime-wide fallback.** The script budget stays
   per task, including synchronous calls across realms. The
   [F.3 brief](IFRAME_F3_RETIREMENT.md#budget-and-interrupt-decision)
   selects the conservative fallback: an overrun retires the script tree,
   while ordinary document departure leaves siblings running. Per-child
   timeout recovery remains a separate extension requiring heap/native
   unwind proofs, interrupted-realm attribution and a defined boundary
   for retained calls. DEBTS/DIVERGENCES record this F.3 foundation's fallback;
   it does not clear libjs's sticky failure latch. F.16 tracks child-local
   recovery, and F.11 requires its proof or explicit fallback acceptance.
9. **Out of this design, each with its row:** `window.open` to a new
   window and `opener` (P3a answers `null`, the blocked popup, and the
   status line says a popup was blocked; a second GUI window is the
   window model's design, not the frame's: WINDOW_OPEN.md is that design,
   and the open makes a second yonder once the person says Yes, or at
   once under `popups = allow` on a page they have used, and `opener` is
   the opener's handle); `frameset` and `frame` (a
   layout mode of their own); a `MessagePort` sent to a worker (a port
   between windows moves since F.18, § postMessage's As built (F.18); the
   worker half, across threads, is Workers W3);
   Content Security Policy beyond `frame-ancestors`; a third-party
   cookie policy (cookies keep today's by-destination rule until the
   SameSite row is paid, and this design records what that row needs
   from frames); `loading=lazy` (eager, which the standard allows).

## What the tree is today

The facts this design moves, checked at `91ad9413`, the first and third
bullets as F.6 left them. Paths below are under `userland/` unless
otherwise stated; function names are search anchors.

- **A tree of Pages under each role.** `g.page` is on screen;
  `g.coming.page` waits for its sheets; `g.stream.page` is arriving;
  `g.finishing.page` points at `stream_finish`'s own local while its
  DOMContentLoaded runs, a root of its own (yonder.c, `struct Page`).
  Each holds its frames by links (§ The Page tree, As built (F.6)), and
  nothing makes a frame before F.7. `page_of_host`, `scripts_for` and
  the arrivals find a page by walking every tree (`PageWalk`), and the
  loop's timer and storage scans walk the same way; `page_of_doc`
  compares the roots and reads a frame's document's slot.
- **One runtime per Page, one context per runtime, one binding per
  runtime.** `ensure_runtime` (scripts.c) makes the runtime at the first
  script; `struct os64_js_runtime` holds one `JSContext`
  (libjs/runtime/runtime.c); CONTRACT.md forbids consumers creating
  another; `os64_dom_create` refuses a runtime that already registered
  its classes and installs `window`, `self` and `frames` as the global
  itself (core.c). **Since 10/23:** `top`, `parent`, `length`,
  `frameElement`, `origin`, `isSecureContext` and `originAgentCluster`
  are answered by one function from the window's browsing context
  (browsing.c `context_answer`, P1-W, built as § What the open slices do
  now asked), so the frame slice teaches that function what a frame's
  context answers and reshapes no member.
- **A document knows no URL and no origin.** The URL is `way_page_t.url`,
  copied into the script host and the binding (`dom->url`); the origin is
  computed from it on every ask (`d_origin`, url.c; `request_origin`
  in yonder.c, which gives an opaque origin the page's serial). Every
  script request carries its page's origin and serial (`request_job`);
  pictures and web fonts name their page by `Page.identity`, and a web
  font's job names its document's table too (`table`: 0 for the page on
  screen's, a frame table's serial otherwise, F.9.6): a root's job naming
  a Page no longer on screen is let go, and so is a frame's naming a
  table that is gone; navigations, and the page on screen's web fonts,
  read their referrer from `g.page`'s way, a frame's web fonts from the
  frame's own address.
  **Since 10/23:** WIRE.md's `Sec-Fetch-Dest`, `-Site`, `-Mode` and `-User`
  are sent (agent.c's header orders per request kind), computed from the
  requesting page; a frame's navigation needs `Sec-Fetch-Dest: iframe`
  and `-Site` from the initiator document, which is a destination kind
  and a document argument, not a new header.
- **An `iframe` is a link with a grey box.** libhtml parses it as raw
  text (tree.c); libpage lists its `src` as a link; libflow makes it a
  replaced box, 300 by 150 CSS px with a 2 px inset border (boxes.c,
  layout.c, style.c); yonder's frame stand-in draws "Frame: <address>"
  (yonder.c, the `frame_label` text) and a click follows the link in the
  whole window; `diag`'s nothing-list (`kNothing` in yonder.c) counts it
  under `MISSING element iframe`. **Since 10/23:** libdom has frames.c,
  `HTMLIFrameElement` with `src` alone, a modern row installed by
  `d_frames_install`; its header says it is this design's start. F1
  fills it in.
- **Layout and paint assume one page.** `lay_out_page_reclaim` fills the
  single static `s_env` and is not reentrant; `glass_image` and
  `frame_label` read `g.page`; `view_read` answers scroll only for
  `p == &g.page`; `s_measured` is one measurement cache for a page not on
  screen; the viewport is `g.view.bounds`; scroll is the single pair
  `g.sx`/`g.sy`. **Since 10/23:** RELAYOUT's memo and GARB's cascade are
  per Page as asked; Shadow DOM's hit testing and focus already record
  the document beside the node (`g.focus_node`/`g.focus_doc`), which is
  the half of "focus is one node in one document across the tree" that
  F2 needed; the other half is the Page.
- **The loop works on `g.page.scripts`.** `script_turn` and `page_event`
  address the shown page; the timer scan walks the fixed array above.
  Timers are per binding (`dom->timers`); the promise jobs are the
  runtime's. **Since 10/23:** the load events (LOAD_EVENTS.md) owe a
  script's and a sheet's `load` from the page's host, and
  `os64_dom_interactive` and `os64_dom_readiness_after` move readiness for
  the document in hand;
  a frame's "delay the load event" is one more clause in the same
  `loaded` condition, as § The Page tree says.
- **Messaging crosses windows in a cluster** (F.5; the as-built
  paragraph under § postMessage). message.c's `d_window_post_message`
  takes the incumbent's window as the poster, writes the clone (clone.c)
  in the current realm and reads it in the target's, judges the origin at
  delivery, and runs one task per message, oldest first. clone.c's header
  says the record is no realm's. `MessageChannel` and `MessagePort` landed
  11/07: a port's messages ride the same queue, and since F.18 a port in a
  transfer list moves to the receiving realm, entangled still (§
  postMessage's As built (F.18)). `contentWindow`, `contentDocument`,
  `frameElement` (null), `opener` (null) and `window.open` (absent:
  DEBTS.md's frames row) are where 10/23 left them; `opener` and
  `window.open` are WINDOW_OPEN.md's since.
- **Still open from 0e:** P3a's `open` with a target and `stop` have not
  landed; its `window.name` has (§ The window's name). P3c (window named access) has: the Window's
  named properties are every binding's since 2026-12-21, and its DEBTS
  row ("Window named access is absent") is paid. The sentences § What the
  open slices do now gives P3a still bind whoever builds it, before or
  after F1.

- **Runtime state is more than a context.** `libjs/runtime/runtime.c`
  keeps one context, script host, module loader, rejection registry,
  console state and active outcome. `libdom/core.c`'s `d_context` compares
  the caller with that one context, and `d_callback` uses it too. F1 must
  separate runtime-wide state from realm-specific state and audit the
  binding entry points, not just permit a second `JS_NewContext`.
- **Retirement destroys the engine.** `apps/yonder/scripts.c`'s `retire`
  drops modules, drains the DOM, destroys the runtime and frees or retains
  the binding. `yonder_scripts_depart` calls it. `page_departs` addresses
  the root. None is a child-realm teardown operation as it stands.
- **Extra documents share an arena.** `libdom/implementation.c` makes
  windowless documents in the binding's existing libhtml arena;
  `document_take` changes node-document bookkeeping there. `node.c`'s
  `d_node` rejects a node not owned by `dom->document`. That is not
  adoption between independently allocated frame documents.
- **Wrappers and native bytes have owners.** `DValue` is strongly retained
  by the binding; its sparse fields are in `DValueMore` (`internal.h`).
  `kept.c`'s XHR/Blob bodies retain a `dom` pointer and can be released
  from an engine finalizer. `os64_dom_free` frees those owners under the
  existing engine-before-binding teardown contract. Sharing an engine
  requires a new lifetime proof, not an earlier call to that free.
- **Web Animations A is integrated.** `webanimation.c` supplies the
  document timeline and script effects; `animation.c` samples effects
  before rAF callbacks. `yonder.c`'s `animation_next` and `script_turn`
  address the shown root. Layout reads effects through `page_script_effects`;
  `tree_free` calls `yonder_scripts_tree_gone`. `scripts.c` can retain a
  drained binding while a layout tree still borrows its effects.
- **Memory policy and image ownership are already substantial.**
  `yonder_page_memory_split` supplies tree/cascade/DOM ceilings;
  `MEMORY_CENSUS.md` records owner accounts. Image I2/I3 share source
  selection and display ownership between markup and Canvas. Frames must
  preserve those accounts and providers, with the child viewport used
  for responsive image selection, rather than reintroduce native copies.
- **The context menu exists.** `context_menus_make`/`context_open` provide
  link, picture and download actions. The three frame-specific actions
  described below still need implementation and frame-aware hit results.

## The Page tree (yonder)

**The struct.** `Page` gains `parent` (the Page whose document holds the
frame element; NULL at a root), `frame` (the `iframe` node this Page
fills; NULL at a root), `first_child`/`next_sibling` (its frames, in tree
order), a reference to its stable browsing context, the
`sandbox` flags in force, and a `Stream *stream` of its own (the
navigation arriving for this frame, if one is). `g.stream`'s fields that
describe an arriving page (`parser`, `serial`, `timing`, the mailbox's
generation, the kept-bytes state) become that `Stream` struct, allocated
per load; the root's is the one the address row, the stop button and the
question bar refer to, and `g.nav` keeps naming it. Every per-page static
named above (`s_env`, `s_laying`, `s_measured`, `g.sx`/`g.sy`, the
`g.page` reads in `glass_image`, `frame_label`, `view_read`, the referrer
and arrival-matching reads) moves onto the Page or into the call. The
rule for every builder from now on, in this slice and before it: **the
Page in hand, never `g.page`**. `g.page` means "the root the window
shows", and code that means "the page this node belongs to" asks
`page_of_doc`.

**As built (F.6).** `Page` has `parent`, `frame` (borrowed: a node of the
parent's document, not held, since a child is freed before its parent's
document on every path), `first_child` and `next_sibling` (attach
appends, so a Page's frames are in the order they were made), and
`identity`, the number its pictures' and web fonts' jobs name it by for
its whole life: its first serial, a root's being its navigation's.
`serial` could not be that number, since it names the sheet table and
moves at every rebuild. A root is held by value, in a role slot of `g`
or, while the code moving it between slots holds it, in that code's
local (`stream_finish`'s `fresh`, `coming_show`'s `page`); a child is on
the heap, owned by its parent. A Page changes slots through
`page_move` (the whole struct, its frames re-parented to the new slot,
the old slot left empty) or `page_children_move` (the frames alone,
which `stream_finish` uses as it hands the arriving page's fields to its
own local); every other struct copy (`measured_layout`,
`sheets_restage`, `script_rebuild`) borrows the links, and only
`page_clear` frees them, frames first, as `stream_drop` does for the
arriving page. `page_departs` retires the frames' scripts before the
root's. The visit is `PageWalk`: the roots in their roles (on screen,
`stream_finish`'s local during its DOMContentLoaded, waiting for its
sheets, arriving), each depth first by the links, with no allocation and
no stack. `page_of_host`, `scripts_for`, `scripts_doc`,
`sheet_of_work` (sheets), `page_of_identity` (pictures and fonts) and
the preload lookup walk it, and so do the timer and storage scans
(`pictures_schedule`, `storage_turn`, `storage_clear`); `page_of_doc`
compares the roots and reads a frame's document's slot (F.9.5.1, As
built). `g.stream` is a
`Stream`, the window's one; a frame's own is F.7's. What still addresses
`g.page` by design: the web-font table `s_web`, the shown root's (a font
of any other root is let go; a frame's document keeps a table of its own,
F.9.6), a picture's effects
on the window (marks, the layout's picture revision, a layout or a
judging owed, the badge, and resamples, which
`pictures_judge` asks for the shown page alone), the intersection and
idle deadlines, the title and the pointer menu (`g.page_serial`, the
count of pages shown), and the painting and input paths (F.9, F.10).
`page_child_new` is the birth door: the browser calls it from F.7, and
the host's page tree case (`tools/test_yonder_page_tree.inc`) calls it
now.

**As built (F.7.1).** yonder.conf's `frames` (a developer key with no row
in the dialog, read at start) is off unless it says `on`, and off a page
is what it was before the key, its record byte for byte. On, it turns on
two things for every page. The WINDOW PROXY: the page's document is
admitted into a cluster of its own (`frames_admit` in scripts.c, through
`os64_dom_create_in_realm_with_origin_and_audio`, every aggregate limit
`SIZE_MAX`, since one member's own caps bound it as they bound a
standalone binding), and its root context is made last, after every
provider and before any author script, so `window`, `self`, `top`,
`parent` and the realm's global `this` are the proxy. The BROWSER-JOB
POLICY with the composed callback settings, which that cluster's
constructor (`os64_dom_cluster_create_with_browser_jobs`) sets whatever
`browser_jobs` says. The runtime, the cluster, the binding and the
context come at the page's first need of script, as F.7.15 built it
(below). A start that fails retires the host and the page is read
without scripts; when the need was a script's turn, a FAILED line names
that script. The
binding's origin is the committed address's tuple, or an
opaque token of the cluster for an address with none (`file:`, `data:`,
`about:blank`); a tuple the door refuses as written is asked again as an
opaque token, and a FAILED line says so when that is what made the
binding. Once the cluster holds the document and state, the page hands
them to `yonder_scripts_document_free` in place of their own frees, and
the cluster is freed at the last of three moments (the host goes, the
page lets go of its document, the last tree that may read the binding's
effects goes), its entry (`Kept`) made before the cluster so one never
exists without the other. Who may navigate the root is decided by who
asks: a link followed or a form submitted in the root's own document
(libdom `window.c` `d_follow`), and a script whose entry and incumbent
settings are both the root's (`asks_for_itself`), keep the binding's own
queue; a child's binding never does, and its links and forms are offered to
the host (F.10.3, as built). The record names `frames: on` only when it
is. `tools/test_yonder_scripts_host.sh` runs every case off and then on,
and `tools/pages/js-bench.html` prices the proxy and the policy on the
P5 (its RESULT lines go to yonder's standard output, so `yonder
--exit-when-loaded /tests/pages/js-bench.html > /tmp/js-bench.txt`
keeps them). A record made with frames on replays with the switch off
(DEBTS.md, the replay corpus).
The window has named properties (an element's id, or a form's, image's,
embed's or object's name, read as `window.x`), with frames on or off: they
are the Window's, not the switch's (since 2026-12-21; until then only a
frames-on binding offered them). So a name the window lacks is asked of the
window's name index however it is read, and twice read as `window.x` when
the page has a record (the miss census); js-bench's misses parts price it.
With frames off no frame is ever found, and the elements alone answer.

**As built, F.7.10 (#842): a binding asks its hot questions through a
pass.** The questions a binding asks on every call (which realm a context
is, the settings for a role, the budget, a callback's capture) went through
libjs's checked entry points, which zero a whole outcome, compare the ABI
string and walk the outcomes in use on every call. A binding now opens a
pass when it is made (`os64_js_query_open`, the one checked call, which
compares the ABI and records the runtime and its incarnation; it holds no
resource) and closes it when it is freed, and asks through the fast forms
(`os64_js_query_*`). They leave out only what is constant for the pass's
life and what success never needs, keep every check that can change
between calls, and refuse a pass never opened, closed, or whose incarnation is
not its runtime's (libjs CONTRACT.md § Fast queries has the table). The checked
entry points are unchanged, and the fast forms are libdom's alone.
`tools/frames_cost.sh` measures the switch on the host, on against off of
one build, in ratios (never P5 times); after this cure window is 5.4x, dom
1.24x and callbacks 1.28x, from 10.6x, 1.35x and 1.33x. js-bench is one
page a part (`js-bench-<part>.html`), each going to the next and each
inside a 1.5 s budget, which is what lets `--exit-when-loaded` see the set
through, since it leaves a page whose only work for 3 s has been timers;
`js-bench-all.html` runs every part in one page.

**As built, F.7.11 (#843): named access asks a name index.** Named access asks a name index, not the document
(libdom `window_index.inc`). A binding's first named lookup after it is
installed walks the document tree once and builds a table from each
name's atom to a slot that is known, holding how many connected elements
supply the name (0, 1, or 2 for more) and the first of them, or unknown;
a name with no slot is supplied by none. A consumer of the document's
listener (`mutation.c`) keeps it from then on, and never takes a count
from a record, since libhtml's records do not promise the tree as it was
before (a node replaced by its own child is already in place when its
removal is told; two attributes set together are told after the final
list): a record only marks names unknown, an `id`'s or embed, form, img
or object `name`'s old value and the element's names now, and the names
of every element in a child list change's added and removed subtrees,
with no test of where they are and no pairing across records. A lookup
of an unknown name walks the tree for that name alone and the slot is
known again, so the answer is always the tree's, read after the change.
Upkeep runs inside libhtml's listener and does no more than make an atom
and grow the table; when either fails, or the table would grow while
three quarters of it is unknown (a page churning names it never asks
for), the table is dropped and the next lookup builds it again, or walks
when that fails too. One predicate says which names an element supplies,
and the build, the upkeep and every walk ask it. A lookup allocates no
string for its name unless the name is a number or not ASCII, the census
is handed the atom, and the table is the binding's memory (`names` among
its kinds), its storage freed with the binding. A page that asks no
named lookup builds no table and registers no consumer; installation's
own reads of absent globals still walk (`window_index_open`), and
stopping the listener releases the table, since nothing would keep it,
so a lookup with the listener stopped walks and the first after it
restarts builds afresh. The DOM and yonder host suites build with
`OS64_DOM_NAME_INDEX_CHECK`, which answers every lookup by a walk too,
checks the whole table against the tree at a lookup once the document has
changed (every known slot exact, every name the tree supplies holding a
slot), and stops at the first disagreement; the product never sets it.
On `tools/frames_cost.sh`, with F.7.12's forward, a miss read as
`window.x` is about 2.3x the switch off, from 671x, and costs the same
on 30 named elements as on 3000; `objread` is 3.0x to 3.2x;
`touched` (a name read right after a change marked it) pays one walk of
the document per read, as before the index.

**As built, F.7.12 (#844): a document's script reaches its own window
without the cross-realm checks.** The checks a script's access to a
window makes (which realm a native runs in, which realm called a Window
member, whether the asker is same origin with the window behind a proxy)
are skipped when one rule holds, `d_own_realm` (internal.h): the asking realm is
the target's own realm, and that realm's document is its context's active
one. Same realm is same origin by identity; the active test keeps a
departed document's script, whose realm is still its own, away from the
document now behind its old proxy. The realm the rule compares is the
one each full path resolves: the native caller for a Window member and
the current realm for the proxy, both the caller's; for `d_context`, the
context the native was handed, which since F.7.21 is the libdom
function's own realm, so there the rule asks nothing of the caller
(F.7.21's paragraph says what `d_context` answers). The own-realm paths
keep the runtime's admission checks (libjs's `os64_js_query_lendable` and
`os64_js_query_settings_open`, what each full path's query checks before
it resolves) and skip only the source lookup and the origin compare. On
the rule a native skips the cluster walk, a Window member skips the
search for its source, and the proxy forwards get, set and has of a key that is no index to the
raw global (libjs patch 0049 reads an index off the atom), passing the
raw global as the receiver only when it was given the proxy and the
proxy is the global's identity, so script still sees the proxy as `this`
and another receiver is kept. delete, define, own keys and descriptors
keep the full path, and anything that fails the rule takes it unchanged.
After this cure the host driver reads window 2.6x and dom 1.1x, from
5.2x and 1.23x; what remains on `window.` is the bare `window` read, the
admission checks and the forward itself (DEBTS.md, H).

**As built, F.7.13 (#845): a queued microtask is one allocation and one
clock read.** Under the browser-job policy `queueMicrotask` made a holder
object for its capture, the holder's record and the engine's job entry,
and read the clock three times a job. Engine patch 0050 lets an owned job
carry a payload inside its queue entry (`JS_EnqueueJobPayload`, a run and
a finalize hook), so the capture rides in the entry and the engine
finalizes it once, whether the job runs, is discarded or meets failed
code. The payload's callback asked through `os64_js_query_job_callback`,
which, as a payload job's first callback, stood on the observation that
admitted the job and left the clock to the one after it; listeners,
scheduled and synchronous callbacks asked through the pass's
`os64_js_query_callback_with_settings`. F.7.14 retired the job form and
its mark: every callback reached inside a call now reads no clock, and
the payload's callback asks through the pass's form like the rest (libjs
CONTRACT.md § Fast queries gives the rule and its bound).
Measured on the host driver, policy alone (`jobs` against off): callbacks
1.10x and micro1 1.35x (from 1.28x and 2.21x); with the switch on, evt1
1.09x, callbacks 1.16x and micro1 1.64x (from 1.23x, 1.29x and 2.48x). A
callback's settings scope costs the callback and not the calls inside it,
and a timer firing's ten clock reads are both modes' (DEBTS.md).

**As built, F.7.15 (#847): with the switch on, the root's runtime comes
at the page's first need.** The first need is what it always was with
the switch off (`ensure_runtime` in scripts.c): a script's turn, classic
or module; an import map; a `javascript:` address; an event dispatched
to the page (an attribute's handler among them); a form's validation; a
media element's turn; a press on a modern page. Until then a page has a
host and no runtime, cluster, binding or context, so a page with no
script makes none. Whenever the need comes, the document and its state
join the cluster as its FIRST member, after the model and the layout's
tree already borrow them: libhtml admits a first member with a parser,
pins and readers, and libpage admits a first state with models
borrowing it (`os64_page_state_group_check` gives the reason: ungrouped,
no value block is marked shared, so a join changes no block and no
model). A later member is admitted with them too (as built, F.7.17). Measured on
the host driver (`tools/frames_cost.sh --start`, ratios on this
machine): a page with no script starts in the same time with the switch
on as off (0.94x to 1.09x) and makes 0 runtimes, where mode `eager`, the
order before F.7.15, makes one a page and costs about 220 times as much;
js-bench.html's start is 1.01x off. The P5 showed a page with no script
arriving in 49 ms with the switch on against 22 ms off; that page is not
yet measured on the P5 with this change.

**As built, F.7.21: a member runs in its own realm, whoever calls it.**
libdom's operations and attributes are made with
`JS_NewCFunctionDataOwnRealm` (libjs patch 0051): the engine hands the
body the context the function was made in, as WebIDL's operations and
attributes run in their relevant realm, and keeps the realm current
before the call as `NATIVE_CALLER` for the checks that ask. So is every
other libdom function a page can hold: the `[CEReactions]` trampoline
custom elements put over a member (custom.c), and the cross-origin
descriptors' functions, which are made in the reader's realm, so a
cross-origin caller's error is its own and a same-origin sibling calling
another reader's copy gets that reader's. A copy is made for the realm
current at the read and handed to it alone, and everything a cross-origin
reader can obtain through the proxy and the guarded Location is a
primitive, a proxy, or an object made in its own realm (the table after
this paragraph), whichever window reads which. In particular a
cross-origin method's function performs the ORIGINAL operation and is
named for it, whatever the target holds under that name (captured in
Firefox 161): `window_cross_descriptor` never reads the target's own
property, because a page may store any object of its realm there (a
global `var close` is enough), and from any object a realm can reach the
`Function` and the global of the realm that made it. So a copy never
reaches a realm of another origin: an object crosses an origin through
that surface, which hands over nothing a page stored, or through
`postMessage`, on a window or a port, which clones what it carries and
refuses a function (`frameElement` and `contentDocument` answer `null`
across origins). So a parent calling
`w.matchMedia`, `w.getComputedStyle`, a frame canvas's `getContext`, `new
w.Image`, `new w.Event` or `w.AbortSignal.timeout` gets the frame's
objects, measured against the frame's view, and a refusal is the frame's
`DOMException` or `TypeError`; a member refused to a cross-origin
receiver throws its own realm's `SecurityError`. What a member leaves
behind follows its owner (captured in Firefox 161): a promise the frame's
`fetch` rejects for its parent is the frame's, its rejection told to the
frame's window and to nobody once the frame has gone, and a signal a frame
makes from its parent's `AbortSignal.timeout` is the parent's and aborts
after the frame has gone. `d_context` (core.c) therefore asks nothing of
a function's caller: that a member's own binding is open, its cluster
neither poisoned nor drained, the ABI libjs's, and its realm usable.
Refusing a caller because its binding is closed would be wrong by the
web's rules once departed frames close (F.15): a detached document's
script that still runs may call its parent's members in other browsers.
Who may call is `member_access`'s question for a Window member
(`NATIVE_CALLER`), and reachability's for any other. An exotic hook (a
proxy's, a document's named properties) is the exception: it is handed
the accessing realm's context, and `d_context` still refuses one that
no usable member owns, so a realm outside the cluster may call a
document's members taken from their prototypes but may not look a name
up on the document. No departed binding is closed today, so no page can
see it; F.15, which closes them, owes the question. The probe in `native_call_contexts.h`
holds the engine half, a call and a construction; `test_dom_host.sh
--own-realm` holds each family both ways, what is left behind, the
trampoline's own refusal and a realm outside the cluster calling a
frame's members; `--window-proxy` holds the cross-origin copies and
walks the table below for children reading their parent and the parent
its children, after each target stored objects, another origin's copies
and replacement functions under the method names; and
`test_own_realm_mutants.py` breaks each converted site a case can see. Measured on the host bench (six
interleaved runs a build, one CPU): a getter, a method, an object made and
a throw cost the same per call before and after within the runs' spread,
frameless and framed, with the same allocations and clock reads.

What a reader of another origin can obtain, through a WindowProxy
(`window_proxy.inc`) and the guarded Location (`location_exotic.inc`).
"The reader's" is the realm current at the access, or, for a copy a
same-origin sibling handed it, that sibling's:

| The reader | Gets | Because |
|---|---|---|
| reads `window`, `self`, `frames`, `top`, `parent`, `opener`, `closed`, `length` | the reader's getter; its result a WindowProxy, `null`, a boolean or a number | `window_cross_descriptor` makes the getter; `window_cross_call` answers with `d_window_identity`, `d_window_proxy`, `JS_NULL` or a number |
| reads `location` | the reader's getter; its result the target's guarded Location | a window a proxy compares has an origin, so `d_location_exotic_install` replaced its Location |
| sets `location` | the reader's setter; `undefined` or the reader's error | `location_member`, run in the setter's realm |
| reads `close`, `focus`, `blur`, `postMessage` | the reader's function, named for the operation, never what the target stored | `window_cross_descriptor` makes it for the key alone |
| calls one | `undefined`, or the reader's error | `window_cross_call`, `d_window_post_message` |
| reads an index or a child's name | a WindowProxy, or the reader's `SecurityError` | `window_child_descriptor`, `window_denied(ctx)` |
| reads `then` or the three symbols | `undefined` | `window_get_own`'s last loop |
| reads anything else; defines, deletes, sets any key but `location` | the reader's `SecurityError` | `window_denied(ctx)`: the hook is handed the accessing realm |
| asks for a descriptor | an object of the reader's realm holding the answers above | the engine makes it in the calling function's realm |
| asks `Reflect.ownKeys`, `in`, `Object.getPrototypeOf`, `Object.isExtensible` | an array of the reader's realm of strings and symbols; a boolean; `null`; a boolean | `window_proxy_keys`, `window_proxy_has`, `window_proxy_prototype` |
| reads Location's `href` setter or `replace` | the reader's function; calling it, `undefined` or the reader's error | `location_cached_function`, made in `source->realm` |
| reads Location's `then` or the symbols | `undefined` | `location_cross_descriptor` |
| reads Location's `href`, or a key of it not named above, or defines, deletes or sets any key but `href`; asks its prototype, its keys | the reader's `SecurityError`; `null`; an array of the reader's realm | `navigation_denied(ctx)`, `location_prototype`, `location_keys` |

**As built, F.21.15 (F3.7): a member called on another window's object acts
on that window.** The realm a member RUNS in is its own (F.7.21); the
window it ACTS on, and the realm it MAKES what it hands back in, are its
receiver's. A page that takes a member from one same-origin window's
interface and calls it on another window's object (a frame's
`History.prototype.pushState` on the page's `history`, the regression
that found the class) gets what Chrome 159 gives: the page's history
moves, and its state object is the page's. libdom resolves the receiver
once a call (libdom internal.h § d_receiver_binding, LIBDOM.md § The
receiver's window): an object each window holds one of by identity
(`history`, a selection, `crypto`, `crypto.subtle`, and Navigator,
Screen and the plugin lists, which already did) is found by a walk of
the cluster bounded by its count, one compare for the member's own;
an object whose record names its binding (Performance and its timing
objects, a Range, a TreeWalker or NodeIterator, a MediaQueryList, a
Storage) is read from the record; a document's makers (`createEvent`,
`createRange`, `createTreeWalker`, `createNodeIterator`) and
`scrollingElement` take the binding the document was made in, as
`d_wrap` does. What the member makes is made in the receiver's realm
(`d_receiver_realm`, retired or not: the state object, a selection's
Range, a SubtleCrypto method's promise, Performance's entry lists and a
mark's or measure's detail, a Range's rects, a `getComputedStyle`
declaration, the event, the range, the walker, the `matchMedia` list,
the `structuredClone` copy); what it throws is made in its own realm,
as Chrome 159 makes it, with Chrome's two exceptions kept (a WebIDL
default `toJSON`'s object is the member's, `structuredClone`'s
DataCloneError the receiver's). A promise a member's steps make (a
SubtleCrypto method's, fetch's, a body's or a blob's read, `decode`,
`play`, the fullscreen pair, `lock`, `whenDefined`, `replace`) is the
receiver's realm's, and so are its value and what a step rejects it
with, while a refusal before the steps (conversion, normalization,
`exitFullscreen` with no fullscreen element) is a promise of the
member's realm, and fetch's network error is the member's inside the
receiver's promise: each as Chrome 159 makes it for a live frame's
member, a removed one's and a navigated one's (the kit's
chrome_f36b_d.txt and chrome_f36b_e.txt; internal.h `d_object_realm`). A Window member called
with no `this` keeps its own window as the default receiver, and Window
and Location keep their own checks (`d_member_access`). WebIDL asks no
security question of these objects, since a script reaches another
window's only through a checked read of that window; libdom adds one
TRIPWIRE, asked by every member that finds its window from its receiver
when that window is another's (`d_receiver_admit`, which
`d_receiver_binding` ends in): the receiver's binding must be of the
member's cluster, and the caller's code of its origin, else the
receiver TypeError, a caller with no settings included. The origin is
asked as § A retired realm asks it (`os64_js_query_origin_realm`), so a
removed or navigated-away frame's code calling its own member on a
same-origin window's object is answered, as Chrome 159 answers it (the
kit's chrome_f36_xrecv.txt). A node's
members keep the node rules instead. A receiver whose window has gone,
its departure finished or not, answers by its own window's rules, as
Chrome's do: History's and a Storage refuse with a SecurityError, and
a Selection, a Range's clone, a Performance's clock and entry list and
a document's makers answer, made in the removed frame's realm. Where it
differs, the DEBTS.md rows booked with F3.7 say what: what asks a
removed document's host service (Navigator, Screen, a mark, a Range's
rects, a MediaQueryList's match), a cross-origin window's `postMessage` called
on another window, a navigation entry's members, `location` on
`Document.prototype`, a removed frame's interfaces, the
members the sweep did not read (named there, with what it did read), the
secure-context members proved on the host alone, and `visualViewport`
and `document.fonts`, which are not built. The proof:
`test_dom_host.sh --frames-door` (each member both ways, page to frame
and frame to page, the realm of what it makes and of what it throws, a
plain object refused, and a removed frame's objects after its departure
has finished), `--binding-authority` (the tripwire against another
origin's caller, History's and Storage's, a forged state of no
settings, and an opaque origin's sibling admitted), and
`tools/test_dom_receivers_mutants.py`; the kit's `f37_probe.html` and
`f37r_probe.html` (what is made, what is thrown, a removed frame's
objects) read in Chrome 159 and in yonder under QEMU.

**As built, F.9.1 (#855): a frame fetches and holds its own sheets and
pictures.** A frame's Page gathers what its own document names, in its own
table and under its own identity, so every arrival finds the frame
(`sheet_of_work`, `page_of_identity`) and marks it (`frame_owed`), never
the page on screen (`yonder.c` § A frame's subresources). While its
document is parsed, the sheets the parse has revealed are sent for as the
stream's are (`os64_page_sheets_in`, the `style` still arriving skipped);
once it is parsed its model is built (`frame_model`, the one function that
makes a frame's model, at need) and its pictures gathered
(`pictures_start`); the pictures its sheets put behind or over its boxes,
a background's or a mask's, are sent for after each layout of it
(`frame_lay_out` calls `css_pictures`, the walk after the page on
screen's layouts), since libpage's lists hold no sheet's picture and a
mask whose picture never comes hides its box; a later change to the document rebuilds the model and
restages the sheet table from it (`sheets_restage`), so a sheet removed
from it goes. A frame with no box or an empty one gathers the same. A
commit, and the Page's freeing, let what the old document gathered go
while that document still exists (`frame_document_leave`: sheets and
preloads hold its nodes), cancelling what it has out. A picture's body in
a frame is shown in the document `image_page` writes, as the page's is; a
sound's is a MISSING line. THE IDLE PASS IS ONE COMPARE:
`frames_resources`, after the frames' turn, walks the frames only when
`s_frames_owed` was set (the shape of the loads' owed mark) by a commit, a
load step, a script task or a frame's arrival, all earlier in the pass
than it; a frame of a departed page asks for nothing more. What a frame's
sub-resource request carries: its origin (`Sec-Fetch-Site`, CORS, mixed
content) is the frame document's (`request_origin`), an about:blank
document's being the one it inherited, and the picture worker takes the
request's origin from the job's Fetch Metadata rather than from the
referrer; the referrer is the frame document's, under its policy
(`page_referrer`, ORIGIN.md § 11a); a relative address resolves against the
document's base, an about:blank document's fallback being its creator's
(`page_base_address`, under the model and the sheet scan alike, and
handed to the frame's member host and its libdom binding as the
document's fallback base, `yonder_frame_document_t.base` and
`os64_dom_options_t.base_url`, at its admission and at each commit, so
its scripts' addresses, `baseURI`, a relative `fetch` and its reflected
addresses resolve against the same base); cookies
are the jar's as for the page (DEBTS.md, "A frame's load sends the jar's
Lax and Strict cookies"). What a frame's scripts hear of its pictures, the
choice of a `srcset` or a `picture` in it, and its pictures on the record
are § A picture's events. Not built, each a DEBTS.md row: a frame's sheets
on a record (F.11) and a ceiling on the pictures of a whole tree
of frames (F.8). Cases: `tools/test_yonder_scripts_host.sh`'s frames resource
cases (`YONDER_FRAMES_ONLY=load`): a sheet mid-parse under the frame's
serial and origin, its arrival marking the frame, the model and picture
once parsed, an idle pass walking nothing and allocating nothing, a
picture failing, a commit and a removal cancelling what was out, the page
departing mid-parse, and an about:blank frame's script-written sheet and
picture asked for from its inherited origin against its parent's base;
and a picture's document in a frame among the load cases.

**As built, F.9.2 (#857): a frame is laid out after its parent, its box's
content box the viewport.** `frames_lay_out` is a step of the loop after
the frames' subresources (`yonder.c` § A frame's layout): a frame is laid
out (`page_lay_out` on its own Page, at the zoom its root was laid out at)
in its box's content box in its parent's tree (`yonder_content_rect`), so
`%`, `vw`/`vh` and its media queries answer the frame; its parent is never
laid out again for it. THE IDLE PASS IS ONE COMPARE: the frames are walked
only when `s_frames_layout_owed` was set, by an event that can change what
a frame's layout reads: a layout of a Page that holds frames (its boxes
may have moved), a frame's gathering that found its document changed, or
its form state, zoom or settings moved with the document unchanged since
the walk last judged it (`frame_moved`: the walk records what it judged a
frame at whatever came of it, laid out, refused or passed over, so a frame
with no box or a refused one sets the mark once a change and not at every
task), a
frame's sheet or picture arriving (`frame_owes`), or the end of the
sheets' wait (`pictures_schedule`); a script task does not set it, so a
script-busy page's passes walk the frames for their subresources and not
for their layouts. In the walk, a frame whose document, zoom, settings,
form state (`laid_view_moved`, which the page on screen's restyle asks
too) and parent's tree are as it last saw them costs field compares (the
parent's tree is known by `tree_given`, a number each new tree is given),
and so does a frame whose box was found absent or empty in the tree it is
looking at; it looks its box up again when its parent has a new tree, and
is laid out only if that box's size changed. A frame is laid out once its
document is parsed and gathered, and not while its parent frame owes a
layout of its own; a frame with no box or an empty content box is never
laid out, is when its box gains area, and keeps its tree when the area
goes unless its sheets are restaged meanwhile (below). Its first layout waits for the sheets it found whose media hold in
its own viewport at the settings it will be laid out at (judged again when
either moves in the wait), `SHEETS_WAIT_MS` at most from when they were asked for,
the deadline offered to the ticker (`pictures_schedule`), after which they
lapse as the page's do (`stream_sheets_hold`'s rule); the wait reads the
clock once a walk. A layout refused (no memory, the cascade's ceiling) is
marked with what it was tried at (`frame_judged`) and passed over until one
of those moves or a sheet or picture of its own arrives, the record saying
so once; one refused after restaging its sheets keeps the new table and
the requests it made and gives up its tree and cascade, which name the old
table's sheets, so it draws nothing until a layout of it succeeds. A laid-out frame's sheet table
is restaged at its next layout, the old table kept until the new cascade
replaces the one naming its sheets; a document moved only in its elements'
state bits names the same sheets and keeps its table (HOVER.md § 4). That wait is sound only where the
layout is sure to come: a frame no layout is sure to reach (`frame_stalled`:
its box absent or empty, or a frame round it with no tree, no box, or its
layout refused at what it reads now) is restaged at once and gives up its
tree and cascade for it (`frame_restage_now`), so a sheet its document
links is asked for at once and it is laid out, with that sheet, when its
layout comes; a refused layout restages the frames inside it that owe one
in its own walk. THE BUDGET: at least one owed frame a
pass, then more while their layouts have taken under 8 ms, the frames on
screen first, each in the tree's order so a frame follows the frame
holding it; the time is what `page_lay_out` counts into its stage, and the
clock is read after each layout for the counter's rate; what is left rings
`BELL_FRAMES`. A commit lets the old tree, cascade and scrolled boxes go
with the old document (`frame_document_leave`). The
record counts a frame's layouts with every other and apart in the
reading's layouts line (`of them frames'`), and the thread reading has a
call of its own (`frames laid out`). The tree a frame's layout makes is
painted in its box by F.9.3 (below). Not built,
each a DEBTS.md row: a frame laid out while its document streams, and
`img srcset` chosen from in a frame (F.9.3). Cases:
`tools/test_yonder_scripts_host.sh`'s frames layout cases
(`YONDER_FRAMES_ONLY=layout`): the content box at the page's zoom, a media
query and `vh` answering the frame, one layout counted as a frame's, an
idle pass walking nothing, reading no clock and allocating nothing, a walk
with nothing owed laying nothing out, a commit dropping the tree, empty
and absent boxes, the sheets' wait ended by an arrival and by its
deadline, a nested frame, the settings and a control's value, a refused
layout and one refused after its restage, a restage under a live cascade
and one in a frame with no box, a restage under a refused parent frame and
one its parent's refusal makes,
thirty hidden frames costing no
lookups, sixty-four waiting frames reading the clock once a walk, a
frame's sheets judged in its viewport and again when dark pages switch on
in the wait, its wait counted from the ask,
a frame waiting for its parent frame's own layout, a box empty in one
axis, a frame with no linked sheet and a sheet that fails, layouts again
after a zoom, a window resize and a parent script's write, a commit
letting the cascade go, a frameless page costing the same on and off,
the counter's rate unknown (one frame a pass), 40 frames on a spent
budget and on an unspent one, and the 64-frame script-busy pass's cost
(host nanoseconds).

**As built, F.9.3 (#859): a frame is painted in its box.** The painter asks a
`frame` verb (paint.h, the table's last) for a frame box after its
background and border, in the painter's order, before the stand-in; the
face's (`pane_frame`, yonder.c) finds the box's frame Page among its
parent's (`frames_child_of`) and paints that Page's tree onto the targets
open now, through a pane of its own: the parent's targets moved by the
content box's corner and cut to it and to what the parent is painting,
the parent's verbs with the child pane as their context, so every group,
layer and matrix open round the frame box composes over the frame's
pixels as over a picture's, and a frame inside it is painted the same
way. The face's verbs read their Page from the pane (`GlassPane.page`)
where they read the page on screen: its pictures, SVG, model, canvases
and a stand-in's label; a control in a frame draws inert (the widgets
are the page on screen's, F.10.2). A frame is painted at its own scroll
(`page_scroll`), its bars over it (both F.9.4's, below),
on a TRANSPARENT paper (`FRAME_PAPER`, alpha 0, whose fills draw nothing
and which stays transparent on a dark page), so a frame whose root
and body have no background shows its parent, relit when dark, as other
browsers do; a frame not laid out yet, or one that gave up its tree (a
committed navigation to its next document, its sheets restaged with no
box, or a layout refused after restaging them, F.9.2), draws nothing and
shows its parent too. A box with no Page draws the stand-in: every frame
box with `frames = off`, a script-made `<frame>`, and a GOING Page's
box (`frame_going`, waiting for its host to depart), which
`frames_child_of` passes over. The record counts an iframe as
`MISSING element iframe` only where it draws the stand-in
(`diag_elements` asks `frames_child_of`); one whose load was refused or
failed is the `frames` line's. Each
frame's Page keeps its own paint cache (`frame_paint_cache`, made at its
first paint, `FRAME_PAINT_CACHE_BUDGET`, 8 MiB, emptied when its tree
goes, freed with the Page), since a cache ages its entries at each
paint's start and a frame's paint runs inside its parent's: one holds 8
MiB at most and 64 frames 512 MiB, beside the window's (DEBTS.md, "The
paint caches of a page's frames have no ceiling together", F.8, and "A
frame's paint cache holds 8 MiB whatever the frame's size"). A cache
that finds no memory is not asked for again until the frame's next
layout, so a short machine's paints make no attempt each. What a frame
marks is marked on its box, and only for a frame that can show (F.9.4,
below). A page with
no frame, or with `frames = off`, paints what it did, the verb table one
pointer longer and `paint_box` reading it only for a frame box; a repaint
that does not meet a frame's box paints no frame, and a scroll of the
parent repaints the frames in view and lays none out. THE DEPTH is the
paint's own: the pane carries how many frames deep it paints, and a
frame deeper than `FRAME_PAINT_DEPTH` (16, twice `WAY_FRAME_DEPTH_MAX`)
draws nothing. `way_frame_bounds` bounds what a load reaches, not where a
frame is born, and a script can build frames inside frames past it.
Measured 2026-12-06 at `-O2` with the
stack painted (`-fstack-usage` agrees): a whole paint of an empty page
takes 13.9 KB, a typical page of cards 20.4 KB, the stand-in alone 15.3
KB, an iframe under 100, 250 and 500 nested divs 28.1, 47.3 and 79.3 KB,
500 opacity contexts 14.4 KB; so a level costs about 10 KB plus 128 bytes
for each box above the frame's box, and a layout's boxes nest no deeper
than libflow's `F_DEPTH_MAX` (512), so a level is 75 KB at worst. Sixteen
levels take about 0.3 to 0.35 MB on typical pages and about 1.3 MB at
worst, against the window thread's 4 MiB; layout's own worst (740 KB,
SCRIPT_STACK.md § 2) runs at the same depth of the loop and never inside
a paint. Not built, each a DEBTS.md row: a frame's
animations and moving pictures (F.8), a video in a frame (before F.11's
acceptance), the paint caches' ceiling (F.8), replaced content cut to its
box's `border-radius`, a frame laid out while its document streams, and a
backdrop inside a transparent frame, which reads its parent's pixels
under the frame's box where other browsers read the frame's alone. A
canvas in a frame is drawn through the frame's member (F.9.5.1, below).
Cases: `tools/test_yonder_scripts_host.sh`'s frames paint cases
(`YONDER_FRAMES_ONLY=paint`, `tools/test_yonder_frames_paint.inc`), read
from `view_paint`'s own pixels: a frame not laid out transparent, its
layout marking its content box, a repaint away from it painting no frame,
its document filling its content box from its top and cut to it, a
scroll of the parent laying nothing out and leaving the frame at its own
scroll, a picture of the frame's coming in and drawn, a transparent frame
light and dark, a frame of another origin inside a frame, a turned frame
box turning its document, a `<frame>`'s stand-in, the chain at the depth bound
painting its deepest document, two sibling frames each drawing its own,
a frame cut by an `overflow:hidden` box round it and by a repaint's part,
a committed navigation marking the frame's box and emptying the cache, a
layer refused before a frame still counted after it, an opacity group
round a frame, a hidden frame's picture and a frame laid out out of view
marking nothing, a refused cache asked for once, a script's chain of
frames stopped at `FRAME_PAINT_DEPTH`, a frame's canvas drawn
and a script's change drawn, and a page with no frame painting the same
pixels, allocations and clock reads with the switch off and on.

**As built, F.9.4: a frame's damage, its own scroll and its bars.** What
a frame's document marks is marked where it shows (`frames_mark`): in its
document's coordinates, less the frame's scroll, cut to its content box,
moved to where the painter puts that box in its parent's document
(`yonder_content_rect` at `flow_box_doc_offset`, at the parent's scroll),
and so up the frames to the page on screen, where `mark_part` takes it as
a part, counted as a frame's in the record's parts. The painter's own
marks reach it through `doc_mark`, which sends a Page's part to
`mark_part` or `frames_mark`; a frame's layout, a picture of its coming
in, its tree going, and its scroll or a scrolled box's moving mark its
whole view. A frame whose box, or a box round it in its parent's tree or
in any frame's up the chain, draws as a group, through a matrix, or may
start to (`damage_unbounded`, the rule a canvas's damage keeps), marks the
whole view (`WHOLE_FRAME`), as does a part that would land past what 32
bits can say; one whose box, or an ancestor frame's, is missing from its
parent's tree marks nothing. Only a frame that CAN SHOW marks
at all: laid out, at an area, and some of it painted in the view
(`frame_on_screen`, which places its content box as the painter does,
the scroll under a fixed box and every matrix included, at each frame's
own scroll, through every frame up to the page on screen, and answers
yes where it cannot say), so the frames nobody sees,
hidden, empty or scrolled away, spoil no kept drawing even under a group,
and what brings one into view (its parent's layout, a scroll) marks what
it shows. A frame has a SCROLL of its own
(`frame_scroll`, read through `page_scroll`, 0,0 at each new document),
held inside its document by `frame_scroll_set` at every move and after
every layout; `pane_frame` paints the child at it. A fragment in the
frame's address (the final address's, else the one asked for) is kept at
its commit and scrolled to after its first layout (`page_reveal`, the
page on screen's rule), which scrolls the frame and not its parent. THE
WHEEL (`wheel_in`, from `wheel_box` for the page on screen) is offered
first to the frame under the pointer, when that frame is laid out, the
paint draws it (no deeper than `FRAME_PAINT_DEPTH`), neither its box nor
a box round it in its parent's tree is drawn through a matrix (libflow's
`flow_box_through`: a transform that only moves a box is no matrix, and
`flow_box_doc_offset` carries its move), and the point is inside its
content box, and so down the frames; then to the page's scrolled boxes,
innermost outward; then, for a frame, to its own view on the axes a
person may scroll. Those axes are decided when they can change and kept
on the frame's Page (`frame_person_decide`: at each layout of the frame,
and when its parent's document version moves, which a `scrolling`
attribute set by script moves, marking the frame's view when the answer
changed so its bar follows): none for `scrolling` no, off or noscroll,
and not an axis its root, or its body under a visible root, hides or
clips. The wheel and the bars read the kept answer, so neither looks up
an attribute. What cannot move passes the notch out, which is CSS
Overscroll's chaining, chained afresh at each notch (DEBTS.md, "A wheel's
notches are chained one at a time"). Its BARS (`frame_bars`) are drawn
over its paint into every target, inside the same cut: its scrolled
boxes' (`box_bars`, per Page), then over them its own, one on each axis a
person may scroll where its document reaches past its view, the thumb
held to its track (`box_bar`); like overlay bars they take no room from
the content (DEBTS.md, "A frame's scroll bars are drawn over its
content"). A scroll of the parent repaints the frames in view and lays
none out. Cases: `tools/test_yonder_frames_scroll.inc`, beside the paint
cases (`YONDER_FRAMES_ONLY=paint`): a part mapped through the frame's
scroll and its parent's and cut to its content box, a part out of view
marking nothing, a part under an effect marking the whole view, a frame
inside a frame (less its own scroll and its parent frame's, cut to its
parent frame's content box), a frame in a scrolled container, the wheel
scrolling the frame then its parent and back, the frame painted at its
scroll with its bar, `scrolling=no` and a hidden root left still and
barless, `scrolling` set on the element and removed by script (decided
at the frames' turn, the frame's content box marked, the bar following),
repaints and notches deciding
nothing again, the thumb held to its track over a view that outgrew the
one laid out, a turned frame and a frame in a turned box passing the wheel
on, a frame in a translated box (a centred lightbox's among them), under
`rotate(0)` and under `scale(1)` scrolled by it, the wheel entering no
frame past the paint's depth, a relayout holding the
scroll inside a shorter document, and a fragment scrolling the frame to
its target and the parent not. For the eye, `tools/pages/frames-scrolled.html`,
judged from screendumps by `tools/frames_scrolled_probe.py`: a frame
with its bar, one opened at its fragment, one with `scrolling=no`, and
one in a box moved by translate, before and after the wheel over each of
the three that differ.

**As built, F.9.6 (#868): a frame's document keeps its own web fonts.** The
page on screen's table is `s_web`, static as it was; a frame's document's
is on the heap (`struct WebFonts`, `Page.web`), made on the Page
`page_of_doc` names by that document's first layout whose cascade has an
`@font-face` rule, from the layout's font dependencies
(`frame_font_dependencies`, `webfonts_table_make`), so it is there before
the layout's first lookup, and a copy laid out for a measurement borrows
it. `page_web` says which table a Page's lookups read and makes nothing:
`s_web` for the root on screen, a frame's own, and none for another root
or a frame with no table, whose text draws in the system's faces. The
web-font functions take the Page and its table. A frame's table keeps its
own digest of its rules and its own met characters, so a frame's layout
moves the window's fonts revision only for a change of its own (the
revision is still the window's: DEBTS.md), and the page on screen's
characters are counted again only at a layout of the root
(`webfonts_layout_now`: `s_root_layouts` for `s_web`, every layout's
count for a frame's table), so a frame laid out between two of its root's
layouts leaves the root's graft as it was. A table's character sets
(`WebFontSets`, 340 KiB) are made when one of its faces first has a range
to meet (`webfonts_sets_make`). A frame's source is asked for as its
document: its origin (`request_origin`), its blob entries
(`yonder_scripts_blob_take`, as the frame's document, through its member,
`page_host`, since a restage gives the frame's Page a serial its member
does not have; a frame's pictures and sheets take theirs the same way), its own address as the referrer (`hooks_name`).
`page_host` is the one door from a Page to its host: a sheet's and a
preload's `load` and `error` are owed through it (`sheet_owe`,
`preloads_tell`), and its adoptions are read through it (`sheets_adopted`,
the layout's scopes), so a frame's restaged Page reaches its member; the
serial lookup, `scripts_for`, stays where an answer carries a host's
serial and no Page is at hand. A frame's turn runs the sheets' events owed
its member (`frame_queued_task`, `yonder_frame_owed_fire`), after a ready
script and its pictures' events (§ A picture's events) and before its
timers and messages. Its job names the
table's serial (`yonder_webfont_job_t.table`, from `s_web_tables`, a
window-wide count, so no serial is given twice), and a job that comes
back reaches a table only while its frame's table has that serial
(`webfont_frame_reaped`): a job of a document a commit replaced, or of a
frame gone, touches nothing. A frame's face arriving, failing or held
marks the frame for a layout (`webfonts_move`, `frame_owes`), not the
root's settle. The root's frame font snapshot reports a failed source's
state. The snapshot omits error messages and leaves the badge unchanged
(DEBTS.md, frame font failures). After
each layout of a frame, its table is fed and, for a layout refused, its
held files failed (`frame_lay_out`), as the root's layout does for
`s_web`; the layout consumes what the frame owed BEFORE the feed, so a
held file the feed opens, or a size refused for room, is owed the next
layout, and the walk keeps its mark for it (`frames_lay_out`). The workers stopping fail what every frame's table had out
(`webfonts_orphaned`). The table goes with its document (`frame_document_leave`
calls `webfonts_table_free`: its jobs cancelled, its files and faces let
go, its counts given back), and the frame's next document makes its own.
A page's frames together keep at most `WEBFONT_FILES_MAX` files and
`WEBFONT_HELD_MAX` held bytes, beside the page on screen's own (the
root's `frame_font_files` and `frame_font_held`; a source past the files
is refused with one line on the root's record, `frames_diag`), and the
bytes of their tables, character sets and owned font keys (including the
copied ranges) are counted in `frame_font_bytes`. A refusal moved to the
retry list keeps its charge. Aggregate admission is tracked under F.8 in
DEBTS.md. The counts move with the frames when a
page arrives (`page_children_move`), and an arriving page's frames fetch
their faces from their first layout. A face the page and a frame both
name is fetched and held by each (ruled: no adoption across tables;
DEBTS.md), the text engine sharing one open face for the same bytes. A
page with no frame, and `frames = off`, run as before: a lookup
(`page_fonts`) on the host's ASan build, three interleaved runs before
and after, took 3.65 to 3.84 µs before and 3.70 to 3.79 after, and a
canvas text measure 6.3 to 7.7 µs both ways, which is noise. Cases:
`tools/test_yonder_frames_fonts.inc` (`YONDER_FRAMES_ONLY=fonts`, and
`=fonts-cost` for the timings): a frameless page makes no table, and its
lookups allocate only the system family's own, read no clock and move
no revision; a frame's
layout makes its table and a frame with no face has none; its face asked
for under its identity and serial, arriving into its table and marking
the frame and not the page on screen; the parent drawing in its own face
and the frame naming the parent's family in neither; a frame's lookup
short of memory said on no record; a frame laid out between two of its
root's layouts leaving the root's graft, digest, met set and revision and
counting no root character; the workers stopping; a failure in the
frame's table reported without its URL; a file held for room, its
refused layout failing it and the next layout opening it and the layout
after drawing in it; a size refused for room drawn in the face by the
layout after; a blob: face and a blob: picture a frame's script inserts
after a restage, each taking its entry from the frame's store; a
stylesheet `<link>`, a failing one and a style preload a frame's script
inserts, its Page restaged by the first, each heard by the frame's
script, and a sheet its
document adopts found after the restage; a commit
freeing the table and the next document's made under a new serial, with
jobs of the tables one and two commits gone touching nothing; a
departure; two frames naming one file; a cross-origin frame's request; the
tree's ceiling over three frames; and an arrived page's frame keeping its
table. Mutants: the F.9.6 group of `tools/test_fonts_mutants.py`. QEMU
page: `tools/pages/frames-fonts.html` (`tools/pages/fonts.sh` first),
whose frame's two checks read its layout from its script, F.9.5's.

**As built, F.9.5.1: what a frame's script reads, and its canvas.** A
frame answers its script's geometry from its own layout, under the page
on screen or under a root still arriving or held. A read (a box, a
scroll, a style, `elementFromPoint`, a range's rects, a scroll asked
for) makes the frame current first (`frame_current`, F9F_RULINGS.md).
The root first: the page on screen by its own rule (`script_current`), a
root not on screen measured beside itself at the view's size
(`measured_for`, the layout its own reads use). Then each frame on the
chain from the root's frame down, gathered if its document moved and
laid out now in its box, on screen or not, with no budget, a first
layout waiting for its sheets laid out with what has arrived: under the
page on screen when it owes a layout (F.9.2's `frame_layout_owes`),
under a root not on screen in its box in its parent's layout (the
root's measured one for the root's frame), at the zoom that is measured
at, whenever its tree was laid out from anything else. Frames off the
chain are not touched. What it lays out is charged to the reading script
as the root's reads are. No frame's read is refused, under any root:
what cannot be laid out (a root that could not be laid out or
measured, a frame going, a refusal, no memory) reads as a frame with no
box, zeros, no element under a point, no rects, a computed style whose
every property is the empty string (libdom's answer for an element with
no style; the page on screen's own refusal keeps its
`InvalidStateError`), and a scroll moves nothing, quietly, so a start-up
script that sizes its canvas from its box never meets an exception, as
in other browsers (F9F_RULINGS.md, F9f-1's three deviations, question
3). Under any root a refused layout of the frame stands for every read
after it until what that layout was tried at moves
(`frame_refusal_holds`, asked by `frame_lay_out`, the door every attempt
at a frame's layout goes through: the walk's, a read's, and a read's at
0 by 0 for a frame with no box), each read answering zeros. A frame with no box in its parent's layout, an
empty one, or one past `FRAME_PAINT_DEPTH`, and every frame below such a
one, reads as laid out at 0 by 0 (`frame_boxless_current`: laid out then,
once, and kept until its box has area; `pane_frame` paints no tree of no
area), which is what we believe other browsers do and is NOT captured. A
frame still being parsed is measured beside itself at its box's size
(`measured_layout`). The providers' frame arm (`frame_of_doc`, asked
only of a document not the page on screen's) finds the frame by
`page_of_doc`, which compares the roots in their roles and then reads
the document's embedder slot (libhtml's `embedder`, which libhtml never
reads): `page_doc_set`, through which every assignment of a frame
Page's document goes (its about:blank, a commit, a load's finish or
failure, a leave, a free), keeps the slot naming the Page exactly while
it shows that document, so no Page is walked, and a document a frame
left, which its cluster may keep, answers no Page. The slot's frame is
answered once a climb from it reaches a root in its role (`page_roots`):
a frame of a root a move holds in a local answers none. A going frame is
answered, and reads as one with nothing laid out. The arm reads the
frame's tree at its laid size, the zoom it was laid out at and its own
scroll: `script_geometry`, `script_hit` (its viewport its content box,
an image map's `<area>` answered as on the page on screen, through
`element_in`), `script_text_rects`, `layout_current`, `view_scroll`
(`frame_scroll_set`) and `view_scroll_element` (its scrolled boxes,
marked through `frames_mark`); a frame with nothing laid out answers
each provider's empty success: zeros, no element and no rects, every
computed property empty, a point outside an SVG shape's fill,
`innerText` as for an element not rendered (its text), and scrolls
that move nothing (`read_unlaid_answers` is that rule for the callers
of `layout_current`). The observers' two batch providers,
`script_intersections` and `script_resizes`, answer a frame's document
the empty success whatever the frame has laid out: every pair or target
as one with no box, not intersecting and 0 by 0. A parent's observer
reaches them (a ResizeObserver on an element of the frame, an
IntersectionObserver whose root is in it or, with the implicit root,
whose target is), and libdom holds a whole step for a member's first
two refusals in a row, then passes that member's pairs over and owes
them (`D_OBSERVER_PATIENCE`, a count of each member's own), so a refusal
there would hold the parent's observations for two steps and then leave
the refused pairs owed, and the step asking again, for ever. Its VIEW
(`frame_view`) is its iframe's content box in its parent's current
layout, in CSS pixels (`frame_view_box`): the parent is made current
through the door a box read takes (the root by `script_current` or
`measured_for`, a parent frame by `frame_current`), so a box read and a
view read in one task agree, and the box found is kept while the
parent's layout is the one it was found in (`frame_view_tree`, the
layout's count among the trees given, and `frame_view_ticks`, the boxes'
moves without a new tree), so a read with nothing owed is compares. No
box, a parent frame with no box or still being parsed, or a parent that
cannot be made current reads 0 by 0, and so does a frame past the
paint's depth, which makes nothing above it current. Its scroll is its own;
`outerWidth` stays the window's, and so do `devicePixelRatio` and
`screen`, as in other browsers. What its view announces (`resize`,
`scroll`, a media list's `change`) runs in the frame's turn
(`frame_view_turn`) when something it could hear moved: its first layout
(`frame_lay_out`), its view found at a new size, zoom or setting
(`frame_view_found`, the one place that decides a frame's view changed,
asked wherever its box is found: by the layouts' walk in each parent's
tree it looks in, by a layout, by a read; so a frame whose box goes,
laid out or not, hears one `resize` to 0 by 0 and its media lists'
changes, and hears its box's size when it has one again, while a frame
born with no box hears nothing until it has one; below a parent frame
whose view is 0 by 0 its view is 0 by 0, and a change is carried to
the frames inside, `frames_view_inside`, which finds each again in the
frame's tree when that was laid out at the new view and leaves them to
the walk after the frame's layout otherwise: a walk of the frame's
frames when its view changes and nothing when it does not), or its scroll
(`frame_scroll_set`) marks it (`frame_view_owe`, which marks no frame
whose member is not alive, since nothing would pay it) and counts it at
its root (`frames_view_owed`), and the mark goes when its binding has no
event left, so display frames with nothing moved ask no frame's view. A
frame's view step is paced as the root's (`frame_view_due`, the root's
pacing of its member, judged by the pass's own reading of the clock, so
a pass reads no clock for any frame it judges): an owed step not yet due is a deadline the loop
wakes for, so a scroll listener that scrolls at every event does not run
ahead of the frame's timers. In
the frame's turn (`realms_frame`) the view step comes after the script
its parse waits for and the steps its load owes that are due now, so a
load held by a sheet or a child frame holds it back no more than it
holds the frame's timers, and before its queued task, to which a view
step with nothing to say hands on in the same turn. A root's host that
retires or goes pays its frames' view steps (`frames_turn`): nobody is
left to hear them, and no mark outlives its servicer. A
frame's binding compares its size with what its scripts were last TOLD
(libdom's `told_by_reads`): before its first view step a read of
`innerWidth` or `innerHeight` records what it answered, so a size read
before the frame had a box (0 by 0) is corrected by one `resize` and an
axis never read announces nothing; from the first step on the step
compares with its own last run, as HTML's resize steps do, so a parent
that widens its frame and reads the frame's `innerWidth` in one task
does not swallow the frame's `resize`. A frame of ANOTHER ORIGIN reads the
same way: its reads force its ancestors' layout and it learns only its
own box's size. No script runs inside a paint, a layout, a provider's
call or the observers' measurement, so no read, a frame's or the root's,
is made there (the root's own rule, which a frame's read keeps), and no
step holds a tree across a script, since each provider reads the trees
again, so a layout a child forces frees nothing a parent's running step
holds (a parent's observer callback that lays out its frame
and itself is a case, under ASan). A FRAME'S CANVAS is drawn: libdom's
damage visit is the cluster's (a cluster's records are one table), so the
root's one visit after a pass finds every member's canvases, a parent's
script drawing on its child's canvas included. The visit takes the
canvases listed with damage, as the root's alone did, and runs only when
libdom's count of the cluster's canvas touches (`os64_dom_canvas_touches`:
a draw, a reset or a new size, a return to the tree) moved since the
root last visited (`canvas_visited_at`), so a pass with no canvas damage
costs what it did and a read that makes the page current costs one
compare. `canvas_damage_mark` routes each to its document's Page, the
root's by one compare and a frame's by `page_of_doc` (its document's
slot, no walk), and marks it through `frames_mark`; a canvas the frame
cannot show (`frame_on_screen`, false for a going frame and one with no
box, then the frame's own view), and one in a frame that never had a
tree, is acknowledged unseen and marks nothing;
`pane_canvas` reads the frame's host and keeps what a smoothed draw
keeps in the frame's paint cache. A part of a frame's document is joined
with every backdrop of that document it reaches (`flow_backdrop_damage`)
before it is carried up. The cost, on the host (ASan build, ratios on
that machine, two runs, each a loop of 2000): a box read with nothing
changed takes 2.7 to 3.1 µs at the root, 3.0 to 3.1 µs in a frame and 2.9
to 3.3 µs alternating between two frames, beside 0.6 µs for the loop
alone, so a frame's read costs what the root's does (measured while
`page_of_doc` walked the Pages, which the slot takes away); an idle pass
with 0, 1 and 40 admitted frames still reads the clock 5 times and
allocates nothing (8.0, 8.1 and 19 to 20 µs). Not built, each a DEBTS.md
row: the one measured slot a frame still being parsed shares with its
root under a root not on screen, a frame's forced layouts on the status line, the paint-only
shortcut for a frame's box reads, and a scroll into view carried to the
parent (`scrollIntoView`'s does carry: MEMBERS.md § scrollIntoView's seam). Cases:
`tools/test_yonder_frames_geometry.inc` (`YONDER_FRAMES_ONLY=geometry`):
a frame's canvas drawn by its own script, by its parent's and by its own
task, each marked where it shows, a frame's marked in each of 100 passes
and eight frames' over 100 passes found with no walk, a draw then 100
box reads visited and marked once; its keeps in the frame's cache; a canvas out of the
frame's view, a frame out of the page's, one with no box and one that
never had a tree acknowledged unseen, and a going frame's marking
nothing; forty frames, the last read a thousand times, walking no Page
more than ten reads do, a touched about:blank answering no Page once its
frame navigates and the new document answering the frame, a removed
frame's reads answering zeros and no element, and a document its cluster
keeps past its frame's free answering no Page, every answer compared
with a walk of the Pages (`YONDER_PAGE_OF_DOC_CHECK`); a frame off
screen that no walk laid out reading its box for its view, a thousand
view reads in a task costing what ten do (no layout of the frame, a box
lookup and the parent's layout once a task, never once a read),
a parent's widening read back in its task, `matchMedia` asked in the
frame agreeing with its media queries, and a widened then navigated
frame's parse-time read; a parent's read of its widened frame's
`innerWidth` leaving the frame its `resize`; `elementFromPoint`
answering an image map's area; a computed style read empty where
nothing is laid out; a timer set at a scroll listener's first event
running before the next view step, and that step a rendering
opportunity later; a part joined with a backdrop and
one out of its reach not; the view at two zooms; a box read with nothing
changed laying nothing out and a parent's write read back laying the
frame out once; `scrollTo`, `scrollTop` and `elementFromPoint` in the
frame; its scroll announced once; a wider box heard as one `resize` and a
media list's `change`; a frame whose load waits for its sheet hearing
its `resize` and running its timer before its load fires; a root retired
by a runaway with a frame's view step marked, the mark and the root's
count cleared at the frames' turn, an idle pass owing nothing, and a
later layout and scroll of the frame marking nothing;
display frames over one quiet frame and over 64
asking nothing; the two cross-realm reads; a parent's observer laying out
its frame and itself; a read whose layout of the frame is refused
reading zeros, not an exception, a read after it with nothing changed
reading zeros too, the frame's scroll then quiet, one after the
frame changes laying it out, and a refusal that keeps the frame's tree
(a new zoom, nothing to restage) reading zeros, not that tree; a frame with no
box read at 0 by 0, laid out once, painted not at all, and corrected by
one `resize` when given its box; two frames read in turn, each read
laying out only its own chain; a frame's start-up script reading its
canvas's box, its body's `offsetWidth` and its view under a root shown,
held for its sheet, waiting on a blocking script and still arriving,
each its box and no exception, two deep as well, a frame with no box
there reading zeros and its view 0 by 0, a frame two deep there whose
first layout is refused reading zeros for its boxes and its box in its
parent's layout for its view, a refused layout under such a root tried
once over a hundred reads with nothing moved, a frame narrowed between two of its reads laid out
again at its new box, and, once the root is shown, a frame whose box
changed meanwhile hearing one `resize`, and a view step owed while the
page arrived taken once it is shown, its root's count moved with it;
and, in the paint cases, a frame
below the paint's bound read as one with no box with only it laid out.

**As built, F.10.1 (#863): input reaches a frame.** A person's pointer and
keys reach the document they are in, whichever frame of the page on
screen's tree that is (`frames_input.inc`, beside `pointer_input.inc`).
THE DEEP HIT (`page_hit_deep`) takes the window point down through each
laid-out frame whose content box holds it, through the scroll and every
matrix its box is painted through, to the document it lands in, with the
point in each level's viewport and document, as deep as the paint
(`FRAME_PAINT_DEPTH`). A box that is no iframe costs the hit a tag
compare (`frame_page_at`), and the frames a resting pointer is in are
found by a compare a level against the hover chain, which is the hit's
memo; only an iframe the pointer has just come to walks its parent's
frames. THE HOVER CHAIN (`s_hover`) is what each document from the root
down was last told the pointer is over: a parent hears its frame element
entered and left and never a move, a press or a point inside, and a
frame hears its own boundary events at its own coordinates. The Modern
Web's input sends each document's samples through that document's own
pointer state (`pointer_frames`, `hover_chain_modern`), the boundary
samples saying no button is down, since a binding takes a sample's
buttons for its own pressed state; a press of any button in a frame
keeps every sample in that frame until every button is up, its hit cut
at the frame's document (`s_gesture`), which is other browsers' implicit
capture across documents. A gesture cannot outlive its buttons: a sample
saying no button is down ends it whatever became of its release, and so
does a frame that can no longer be pointed at. A gesture that ends
without its own release ends in one function (`gesture_end`), which
leaves the frame's binding agreeing: its gesture cancelled (its capture
and its suppressed compatibility events with it), its hover levels
forgotten and the binding owing the word that the pointer left, a move
with no button down that ends libdom's drain after a cancel, so the next
input to reach it is delivered whole. The classic input queues the same boundaries as `mouseover`
and `mouseout`, as it does at the root (no `mouseenter` or `mouseleave`
there either), and follows no drag: a primary press in a frame is held
for its release alone (`frame_press_hold`, `s_press_page`), the click
the frame's when the release is on the node pressed, and a move saying
no button is down lets the press go. Every press in both inputs is let
go through one function (`press_let_go`). `:hover` AND `:active` FOLLOW THE
SAME LEVELS (HOVER.md § 3): the frame's element matches `:hover` in its
parent while the pointer is in the frame, and `:active` while a press made
in the frame is held, wherever it is dragged. A frame of ANOTHER ORIGIN does
the same, which is where yonder parts from Chrome: Chrome 159 keeps such a
frame in another process, so its parent goes on matching what the pointer
was over before it entered, the frame's element matches neither, and a frame
the pointer was dragged out of keeps its states after the release (frames-f3
kit, `click/reports/chrome-h1f2-20261225-160330`). yonder has one process,
and does for every frame what HTML describes and Chrome's same-origin frames
do. THE FOCUSED DOCUMENT
(`s_focus_page`) moves to a document when an unprevented primary press
lands in it, in both inputs (a cancelled `mousedown` and a press of
another button leave it where it was), and to a control's document when
the focus reaches that control's widget (F.10.2); a frame that goes gives it to its
parent's document with no event (HTML's focus fixup fires none). Each
move with page scripts tells it (`focus_follow`): the window left hears
`blur`, then the window reached hears `focus`, and no frame element
hears either, which is Chrome's order in both directions (the capture
logs F10_FOCUS_CAPTURE_chrome.txt and F10_FOCUS_CAPTURE_firefox.txt,
taken with `tools/pages/frames-focus-capture.html`, agree on the
elements and differ only in Firefox's way out, which also fires at the
document); with none it moves silently (`focus_quiet`).
`activeElement` up the chain is the frame element and `hasFocus()` is
true along the chain and false off it (`focus_chain_answer`); a
cross-origin frame behaves as a same-origin one, `relatedTarget` null.
Keys go to the focused document. A scroll key the focused frame's
document does not cancel scrolls that frame's own view
(`frame_key_scroll`, through F.9.4's `frame_scroll_set`) as the page on
screen's is scrolled by the same key, on the axes a person may scroll it
(`frame_person`), and nothing chains out: the page round it never moves.
Each input in a frame is one frame task
judged at the root, F.7.5's accounting (`yonder_frame_input_fire`,
`yonder_frame_pointer_fire`); a press or a key whose type the frame
document's handler attributes name admits an untouched frame
(`frame_door`, then `frame_join`), a move never does, and a press is the
frame's and its ancestors' activation, kept on each frame's Page
(`frames_touch`) so that a host born after it is born activated
(`frame_join`), and the press or key notifies the page's live
same-origin hosts as Chrome 159 does (§ The person's activation). With the Modern Web's input a click in a frame runs its
activation in the frame's realm, as other browsers' does: a checkbox or
a radio button changes and fires `input` and `change`, its widget
following (F.10.2),
and a submit control fires `submit` and sends its form; the classic input
runs no activation, and a control's widget sends its events (F.10.2). A
link followed or a form sent in a frame is F.10.3's, as built. A stand-in
clicked in a frame does nothing but write the root's record
(`frame_click_default`); a stand-in at the top keeps its door to the
source. A frame lets go of its input in three steps, each a function
called at the step it names: when its tree is dropped
(`input_treeless`), the hover chain forgets it and the levels under it,
with the Modern Web's input each binding owing the word that the pointer
left at its next sample (`frame_pointer_stale`; the classic input sends
no `mouseout` for want of a place), and its gesture and press end, while the focus
stays, because a restage passes and moving the focus would take a
person out of the field they are typing in, so keys go on reaching its
document; from its element's removal the focused document is its
parent's (`focus_page` asks whether each frame up the chain is still in
its parent's document), so the script that removed it reads its own
body as the active element and a key goes to the parent; when it is
marked going (`input_going`), the focus moves to its parent and its
queued mouse and key inputs are passed over; and before its Page is freed or its document leaves it
(`input_scrub`), every state naming it or its document lets go. A page
with no frame pays a few compares an input, and none of this runs. A
move measured on the host's ASan build, mean of 2000 after 1000 untimed
(`YONDER_FRAMES_MOVE_NS=1`), takes about 9.2, 11.7 and 13.0 us in the
Modern Web's input with no frame, in a frame and two deep, and 3.8, 5.7
and 7.0 us in the classic; over an ordinary box of a page with seventeen
frames it takes 19.6 and 12.8 us, where the same page with a `div` in
each frame's place takes 19.2 and 12.8 (the time is the boxes', and the
frames add the hit's tag compare); none allocates or reads the clock more
than the frameless move. Not built, each a DEBTS.md row: a stand-in
clicked in a frame, and a frame's `window.focus()`; a frame's form controls and Tab are F.10.2's (below); the wheel into a
frame is F.9.4's. Cases: `tools/test_yonder_scripts_host.sh`'s frames
input cases (`YONDER_FRAMES_ONLY=input`,
`tools/test_yonder_frames_input.inc`), in both input modes: a click in
a same-origin and a cross-origin frame at its own point and none in its
parent, a frame in a frame's click leaving no document above it
pressed, a transformed frame hit where it is drawn, the hover chain into
and out of a frame, a gesture dragged out of its frame and released
outside, a press whose release is lost, the focus moved in and out with
its events and readings and a cross-origin frame's, a cancelled press
and a right press leaving it, keys to the focused document, the scroll
keys scrolling the focused frame and never its parent, a cancelled one
scrolling nothing and none moving a frame with `scrolling=no`, a click
in a scrolled frame landing on the node under it with its client and
page points, admission by a press and none by a move,
activation kept for a host born later, a link, a form's sender, a
checkbox, a radio button and a stand-in clicked in a frame, a stand-in
at the top, and a click on a frame's border, the scrub of a frame
removed under the pointer, its press and the focus, by script and by
its own or its parent's handler in the input's own task, of one
navigated under them and of one whose tree or box goes mid-press, and
the move's cost at depths 0, 1 and 2 and beside seventeen frames against
their frameless twin, and a frame's mousedown, keydown and wheel-scroll
listeners writing a style in the frame and its parent and reading both
layouts back under the input that ran them (ASan reads any tree held
across them as a failure; a classic binding takes no view step, so there
the wheel scrolls the frame unheard). QEMU pages: `tools/pages/frames-input.html` (served on two
ports, `frames input 8/8`) and `frames-lamplighter.html` (line 4, WASD
moves the keeper in its frame).

**As built, F.10.2: a frame's form controls take input, and Tab enters and
leaves a frame.** A widget is kept by its control's node and the Page
whose document holds it (`FormWidget.page`), so two documents' model
indices never name each other's controls (`form_widget(p, control)`), and
every read of a control goes to its own Page's model. THE COUNT: a
frame's layout counts its model's controls (`frame_forms_count`,
`Page.form_controls`), its document's leaving uncounts them, and the
root keeps how many of its tree's Pages count any
(`frames_with_controls`); while that is 0 the build, the place and the
sync are the root's alone and a page with no frame, or with frames off,
runs as before. THE LIST (`forms_run`) is the root's controls in tree
order with each frame's run spliced in before the first control its
element precedes, so Tab enters a frame after the control before its
iframe and leaves to the one after, Shift+Tab the other way, a frame with
no controls adding nothing, a frame inside a frame the same at its place
in its parent's run (to the paint's depth). The order of a frame element
and a control is a walk up both to one parent (`node_precedes`), asked
only where the list is rebuilt: a key, a paint or a pass rebuilds it only
when a tree's controls changed (a listener adding one, a frame's layout
counting anew); a frame in a shadow tree is judged to precede nothing (a
DEBTS.md row). THE PLACE (`frame_controls_place`): a frame's widgets
share one climb of the frames above it (`frame_climb_take`, the same
steps `frame_on_screen` takes and, pinned equal by a case, `frames_mark`'s),
which gives the window rect the frame's view shows in, the widgets' clip,
and each control's place (`frame_climb_place`); each level's view is taken
less the bars it shows (`frame_view_unbarred`, which asks the function
the bars' paint asks, `frame_bars_shown`), so a widget stops short of a
frame's bar; a
widget is hidden where nothing of it is in the clip, or where the deep hit
at the centre of what is seen of it lands on something else
(`frame_control_reachable`). It is placed when something may have moved
it: a layout, a scroll of any level, a forms build (`frame_forms_moved`
marks a frame's, `forms_frames_turn`, a loop step after the frames'
layouts, answers it with two flags compared while nothing is owed); at a
scroll of the root's view alone, a frame found outside the window's view
at its last place is not climbed while that scroll cannot have brought it
in (`frame_view_still_off`). THE INPUTS: a frame's widget queues its input in its
own document (`widget_input`), at the frame point a pointer activation
took down to it (`page_point_down`) or at 0,0 for a key's, and
`frame_input_run` sends what the root's widget would: `input`, `change`,
`focus` and `blur`, a tick put back in the frame's model when its click
is cancelled, a reset button's `reset` and its form's reset in the
frame's model, a submit control's and Enter's `submit`, each validated
first as the root's is (`page_validates_in`: an invalid form fires
`invalid` and no `submit`). A FRAME'S FORM HAS THE ROOT'S DOOR
(`form_send`, given the frame's Page): every submission a person
starts in a frame, with scripts or without, Enter in a field, a submit
control's click or key, an image button, reaches the function the
root's does, which asks the frame's model whether the form would submit
(its validation, the rules of implicit submission, a control with no
form) and says a refusal as the root's is said, the invalid control's
sentence and the focus on its widget in the frame (`form_refusal_say`).
What is sent, by a person or by a frame's script's `submit()` and
`requestSubmit()`, goes as F.10.3, as built, says (below).
THE TREE A DISPATCH
LEAVES: a frame's listeners may mark it going or navigate it, so after
every dispatch the step that follows asks `frame_input_still` (the Page's
identity, compared before the Page is read, its document, and the chain)
and finds its control again by node, as the root's default actions do;
`inputs_run` returns at once if the window's page was replaced during an
input. With the Modern Web's input a press on a frame control's widget,
or on anything inside it (a button's span), is replayed into libui, as
the root's is, for its focus, caret and pressed state, also in a frame
with no script; with the classic input libui hits the widget itself.
GOING IS THE CHAIN'S (`page_gone_for_input`): a frame inside a frame that
goes is gone for input with it, its host still serving. THE FOCUS crosses documents in Chrome's order: the
control's `blur`, the window blur of the document left, the window focus
of the one reached, the control's `focus`, `relatedTarget` only within
one document (`focus_follow`). A script's `focus()`, `blur()`, `reset()`
and `reportValidity()` act for any document of the shown tree
(`shown_page_of_doc`), and a frame's task that changed its form state,
or a parent's that changed a same-origin child's, is seen after the task:
`script_rebuild` compares every counted frame's version when a task wrote
a page state or changed a document anywhere in the program since it last
compared (`os64_page_state_epoch`, `os64_html_versions_moved`; one compare
of two counters otherwise). That walk visits every frame of the tree, at
most its 64, each a compare or two for a frame with nothing new (DEBTS.md,
"a task's change visits every frame"). A person's own write through a
widget is no such move: typing (`forms_flush`), a tick (`check_changed`)
and a choice in a list (`option_chosen`) count their write out
(`s_forms_epoch`), so a key, a tick or a choice in a frame or in the page's
own visits no frame. A gesture in a frame has one door, chosen at its
press: the press admits an untouched frame whose handler attributes name
anything the press may cause (its own types, and for a primary press that
may move the focus or press a control, every type a control's input sends:
`press_door_types`), before the press is dispatched; a press that reaches
no binding leaves its release to the frame's native defaults, whatever
admits the frame meanwhile (`s_gesture_native`). A frame's widgets go before its document does
(`forms_scrub`, from `input_scrub`) and when it goes for input
(`input_going`), the focus passing to the view. Not built, a DEBTS.md
row: a frame's player widget.
Cases (`YONDER_FRAMES_ONLY=input`, both input modes): the list's order
with a frame of none skipped, the widget's place and clip, Tab and
Shift+Tab into and out of a frame and a frame in a frame with the queued
events' order, a key, a press, the frame going with its field focused,
reset, Enter, a script's value and `focus()` in a frame, a frame's
handler for each kind of input asking the window to a local file
(asked without a throw, the frame being the page's origin, and refused at
the frames' turn since a page from the network may not go to a file; the
input ending in its tree, under ASan), a frame re-inserted
by its own handler sending nothing, a press on a button's span, a
scriptless frame's controls with scripts on and off, the first click on a
checkbox, choice in a list, key in a field and click on a button in a
frame whose handler attributes alone can hear them heard once each (the
checkbox's frame admitted at the press, its binding hearing the move), a
release whose press reached no binding staying native when the frame is
admitted between them, validation by
Enter, key and click, a full-width field clipped short of the frame's
bar, a frame in a going frame hearing and sending nothing, a navigation ending only
its own frame's press; ten Tabs making no compare, ten keys in a frame's
field beside sixteen frames making no build, no compare, no frame visit
and at most a place a key of that frame alone, ten keys in the page's own
field visiting no frame, nor ten ticks of a frame's checkbox and ten
choices in its list, a press on the page's own field after the frame's
taking the focus back, a timer writing the page's field visiting
each of sixteen frames once a task and building, laying out and
allocating nothing more than the page whose frames hold no control, an
idle pass of the loop over 64 frames
with controls building, placing and climbing nothing and allocating
nothing outside its paint (the paint the same as the frames' with no
controls), one place and one climb for a frame's scroll and for the
page's, and five climbs for a page scroll with twenty frames, five on
screen; and in the frames scroll cases, the climb and `frames_mark`
placing one rect of a frame in a frame in a scrolled container alike.
QEMU page: `tools/pages/frames-forms.html` (served on two ports, `frames
forms 8/8`, its last line a frame with no script read back by the
parent).

**As built, F.10.3: a frame's own links and forms.** A link followed or a
form sent inside a frame, by a person or by a script, with scripts or
without, goes where its target says when that is a keyword: the frame (no
target, `_self`), the frame or page round it (`_parent`), the page
(`_top`), or a new window (`_blank`, WINDOW_OPEN.md § 4); and the page's
links and forms and a frame's alike go to the frame whose NAME their target
is (A NAME, below). A name no frame has is a window's: the one open by it,
or a new one, for the page's elements and a frame's alike (WINDOW_OPEN.md
§ WO.5, as built, A name). `frames` and `popups` are the only switches;
`modern` changes nothing here. What the browsers do was captured first, in
Chrome 159 and Firefox 161 (kit `frames-f3/named`: `chrome_nt*.txt`,
`firefox_nt*.txt`), and Chrome's answer is the one followed but where a row
below says otherwise.

READ WHOLE, AS IT ACTS. The link's address, target, rel and download, and
the form's whole request (method, address, body and its type, target, rel),
are read when the click's or the submission's listeners are done
(`os64_page_link_ask`, `os64_page_form_ask`), into one block that holds no
node, so nothing the page does afterwards changes what goes: a link or a
form removed, a field, a target or an address rewritten in the same task.
The page's own forms are read the same way, in place as well. A submission
is DECIDED before its `submit` event: a listener that disables, retypes or
removes the button stops nothing (its entry goes with the form only while
it is still that form's enabled submit button), one that takes the form out
of the document does (`chrome_nt_sub.txt`; `form_send_decided`). libdom
offers each to the host through one option, `follow` (`dom.h`); yonder
takes a frame's and leaves the page's own in its binding's queue
(`script_follow`, `followed.inc`).

WHERE IT WAITS. The ask is put on the PAGE it is aimed at
(`Page.followed`), with the asker's address, base, origin and encryption as
they stand, and performed in the frames' turn after the asking task,
through `page_navigate`, which carries its method, body, type and the
person's press into the frame's load (`FrameLoad`). One waits a Page.

| What happens to one that waits | What becomes of it | Case (`YONDER_FRAMES_ONLY=followed`) |
|---|---|---|
| another follow into the same Page | replaced, the last asked goes | "two links: the last", "a link and a form: the last" |
| a `location` accepted for the Page after it | dropped | "a link and then a location: the location" |
| that `location` a place in the document, or a `javascript:` address | both are performed, and the document goes where the link did | "a link, then location.hash: the link", "a link, then a location of code: both", "a link to the page, then the page's location.hash: the link" |
| a `location` waiting when it is asked | that one is dropped | "a location and then a link: the link" |
| a `src` or `srcdoc` set after it; before it | dropped; the mark is cleared | "a src set after a link: the src", "a srcdoc set after a link: the srcdoc", "a link after a src: the link" |
| `document.open()` on the frame | dropped | "document.open() on the frame lets go of it" |
| the page's own ask after it; before it | dropped; that one is dropped | "a frame's link to the page, then the page's own link: the page's", "the page's own link, then a frame's to it: the frame's" |
| its Page's element removed, or that of a frame round it | freed with the Page | "the frame removed after a link in it: nothing", "a link in a frame whose parent frame is removed after it: nothing" |
| the page it waits on arrives, or is given up while arriving | it goes with the page; freed | "a link to the page clicked as the page's last bytes are read arrives with it, waiting", "what waits on a page still arriving goes when the page is given up" |
| its asker removed | nothing: it holds nothing of it | "the frame removed after its link to the page: the page goes" |
| its asker removed by the click's own listener | never asked | "the frame removed by the click's own listener: nothing" |
| no memory for it, at any allocation | nothing goes, or it goes whole | `fw_refusals`, each of the first eighty refused in turn |

BESIDE A NAVIGATION THAT WAITS, three kinds of ask let go of nothing
(`chrome_nt_own.txt`, `chrome_nt_js.txt`): a place in the target's own
document goes nowhere while something waits that leaves the document (so
`<a href="#" onclick="location='/next'">` goes to `/next`), a `javascript:`
address has its code run beside it (§ A frame's javascript: address, for a
frame's), and a `blob:` address with
`download` is a download. The page's own links obey the first two
(`root_link_beside`); its own download takes the place of a `location` that
waits (DEBTS.md). What is aimed at a window waits nowhere: the window is
asked for as the element acts, and lets go of nothing.

WHO MAY. `yonder_may_navigate` (scripts.h) is the one rule for a script's
`location` and for these, pure over the asker's sandbox word, the target's
relation to it, the activation and familiarity: the sandbox first, then the
asker's own frame, then anything familiar, then the page of another origin
with the person's activation. So `_top` from another origin's frame goes
with a press and is refused without one, one counted FAILED line. The
capture's headless Chrome followed the link with no press, and
`top.location` too, and its answer is not taken as Chrome's: Firefox
refuses both (`firefox_nt_toplocation.txt`), and so does yonder. A
`javascript:` address
runs in the document it is aimed at when that is the asker, whatever its
origin, or of the asker's origin, by that document's own policy (§ A
frame's javascript: address), and nowhere otherwise.

A NAME (`named_target`, followed.inc § A name) is looked up as the click or
the submission acts, by one function for a link, a form and `window.open`
(`windows_named`, WINDOW_OPEN.md), so the three cannot disagree: the asker
itself, then its own frames, then the page and all of its frames, each in
shadow-including tree order with a frame's own frames before the next. Case
and spaces count. The page's own name outranks its frames' when the page
asks. A frame the asker may not navigate is passed over and the search goes
on, so another origin's frame finds the later frame of its own origin; the
page is not passed over, and a navigation of it is judged as `_top`'s is.

What a frame is called is its element's `name` as the frame was BORN
(`Page.frame_name`), then whatever its `window.name` is set to; the
attribute changed later names nothing, whether or not a script has touched
the frame, and a frame taken out and put back is a new one, named by the
attribute again (one no script has touched is not: DEBTS.md, "A P frame
moved within its document keeps its Page"). A frame put into the page by
the task that clicks is born by the lookup, since the frames' turn has not
come to it; one that an insertion under way has not reached
(`os64_dom_frame_unturned`) is no window and is not found. No script runs
in a lookup.

The target itself is `os64_page_target`'s (libpage): the element's own, or
the `<base>`'s when it has none or an empty one, and `_blank` for one that
holds both a tab or newline and a `<`. HTML's text keeps an empty one from
the base; the browsers do not (DIVERGENCES.md).

Two places where the frame matters more than the link: `#place` aimed at a
frame is this document's address with that place, loaded there, and moves
nothing here; and a `javascript:` address runs in the frame, when that is
of the asker's origin and its sandbox lets it run scripts, by that
frame's policy.

THE REST. A link's `rel=noreferrer` sends no Referer and a form's sends it,
as Chrome does, but for a form that was too large for the window it was aimed
at (WINDOW_OPEN.md § WO.5, as built, A form's POST); a sandboxed frame without `allow-same-origin` names no
address. A POST's answer is the frame's document, a 204 leaves the frame
the one it had, and no entry is added to the history (DEBTS.md). A frame
whose document ran no script has a window made for it when its `<body
onhashchange>` would hear a place's link (`frame_door`; the event is one
of `modern`'s, the move is not). A page not yet shown performs what is
aimed at a frame of it, and what a frame aims at it, and not a link or a
form of its own that goes in place (DEBTS.md). A link or a form aimed at a
frame and answered with a file offers the file to save (§ A file aimed at a
frame). A form's POST aimed at a window is sent by the window, and one too
large to hand to it goes in the frame (WINDOW_OPEN.md § WO.5, as built, A
form's POST). Not built, each a DEBTS.md row: a name of a window this one did
not open, the reload of a POST's document as a POST, a stand-in clicked in a
frame.

Cases: `tools/test_yonder_followed.inc` (the table, both inputs' presses, a
frame in a frame, windows, scripts off, a page still loading, the policy
over every word and relation, no memory), `tools/test_yonder_named.inc`
(names: where each is found and by whom, `window.open` by the same rule,
what happens between the click and the turn, presses with scripts off and
on, no memory), `tools/test_yonder_windows.inc` (a name a window has, and a
form's POST to a window, from the page and from a frame), the DOM host's
link-ask part (the reading) and frames-door part (`follow`,
`os64_dom_navigation_leaves`), and `tools/test_libpage_host.c`. Page for the
eye, served: `tools/pages/frames-named.html`.

**A file aimed at a frame.** A frame's navigation can come to a body
yonder shows as no document: a zip, a PDF, an `application/octet-stream`
blob, or a reply of any type its server sent as an attachment. It is a
FILE, and it goes through the door a page's own file goes through
(`download_ask`, § Downloads in yonder.c): the Save question, one at a
time, its refusals, and a fetch of its own after the person's Yes. The
request that fetches it is the frame's navigation over again: an iframe's
Fetch Metadata, its initiator and Referer, and activation when a person's
press asked. Chrome 159 saves it whoever asked and pressed or not, a
frame's own `src` as its page loads included, and in a frame of another
site, one not displayed or 0 by 0, and after a redirect. yonder asks in all
of them but one: a file nobody pressed for that would be the frame's first
document is offered in the frame's box and raises no question (§ A file
nobody pressed for, below). A PDF is where the two part: Chrome shows it in
the frame and asks nothing (`named/chrome_door_disp.txt`), and yonder has
no viewer, so to it a PDF is a file as any other (DEBTS.md).

| what came | what happens, where a question is raised |
|---|---|
| a file by GET, http or https | asked about, by its server's name or its address's |
| a file by POST | not saved, since a GET of the address cannot fetch it: the status line and the record say so |
| a `blob:` file | asked about, the question holding the bytes the frame took |
| a `data:` file | the page's refusal of any `data:` address (DEBTS.md) |
| any file, where the frame's sandbox (its `sandbox` attribute or one round it) or the asking document's (its response's too) has no `allow-downloads` | not saved; the record says why |
| a file whose own response says `sandbox` | as any other: it sandboxes a document, and this makes none |
| any file, with a question already up | not saved; the question is brought forward and the record says so |
| 204 or 205 | no file, whatever else the head says |

THE FRAME KEEPS ITS DOCUMENT, still running, as at a 204 (`frame_keeps`):
its iframe hears no `load`, and its page's `load` no longer waits for it. A
`blob:` or `data:` file is known at the ask, so there it aborts nothing
either. THE HEAD DECIDES: once the file's head has come the question is up,
and it stays when the frame is removed or the page is left; before that the
load ends with the frame and nothing is asked. A FILE IS JUDGED BEFORE THE
FRAMING RULE (libway's `way_open`): `X-Frame-Options` and `frame-ancestors`
speak for a document that would be shown in the frame, and a file is not,
so it is offered where a document is refused. AN ATTACHMENT IS WHAT THE
FINAL HEAD'S `Content-Disposition` SAYS (`way_disposition_saves`), for a
page's own load as for a frame's: the word before the first `;`, in any
case, saves when it is `attachment` or any other token but `inline`, and a
line with no token there (`filename=x`, a quoted `"attachment"`) is as if
it were not sent. A POST's attachment of a type yonder shows is shown,
since it could not be saved (DEBTS.md). A redirect's own line says nothing
of what it leads to (`named/chrome_door_disp.txt`,
`chrome_door_dtype.txt`). A SANDBOX IS THE FRAME'S AND THE ASKER'S: a
frame's document its response sandboxes may not send itself to a file, by
script, link or a frame of its own, while the page round it, unsandboxed,
may send that frame to one (`named/chrome_door_own.txt`). The
record's line is `frame file <address>:` with the type, or `FAILED frame: a
file, not saved (why)`, or `FAILED sandbox:`. There is no bound on the
questions a page can raise with files nobody pressed for (DEBTS.md). Cases:
`tools/test_yonder_frame_files.inc` (`YONDER_FRAMES_ONLY=files`) and
`tools/test_way_fetch_host.c`; the captures are the frames-f3 kit's
`named/chrome_door_*.txt`.

**A file nobody pressed for.** A question takes the window's keys and clicks
until it is answered, so one must not come up because a page EMBEDS a file.
Once the file's head is known, the first of these rows that fits says what
happens:

| the ask | what happens |
|---|---|
| the frame's sandbox, or the asking document's, has no `allow-downloads` | nothing asked, nothing drawn, the record says why; `allow-downloads` given later brings nothing back for that file |
| a person pressed: a link or form of theirs, or a script's ask while the ASKING document's activation was live (a Download button whose listener gives a hidden frame the address) | the question, above |
| nobody pressed, and the frame has shown a document of its own or been written into | the question: a script's navigation, as a page's own is |
| nobody pressed, and the frame still holds the document it was born with | THE LINE |

The last row is any depth and any site, a `src` a script sets later on an
empty frame, a second file into a frame showing a line, a reload of the
page and Back to it. The activation is the asking document's alone: a press
in the page arms no other site's frame in it, and one already spent or run
out arms nothing. Nor does it arm an iframe the page's own markup brings,
in a page still arriving when the person first clicks in it: libhtml says
which iframes its parser put there (`os64_html_iframe_parsed`), and only one
a script made, wrote as a fragment or gave its address is a script's ask.

THE LINE is a widget over the frame's view, one of the frame's own run of
the widget list (`frame_line.inc`, `offer.h`), so it is placed and reached
by Tab as a control of the frame's is. A widget is painted over all the page
draws, so the line is cut to where the pointer reaches the frame: under a
header that stays while the page scrolls, or in a box that cuts the frame,
the rest of it shows. That is judged at the middle, out to each side and at
the corners; something small over the frame and at none of those is drawn
over.

It says the file's name (as the question would offer it), its kind in a
person's words, its size when the head gave one, and its host when its site
is not the top page's, so a line inside another site's frame cannot pass
for the page's own; and it has a Save button. The name, the type and the
host are a server's words: each is cut to its part of the box, a name
keeping its extension and a host its end. A smaller box gets one line, then
Save alone, and under that the line counts as not shown. Another site's file
has no Save alone, and no form at all in a box where its host, or the last
twelve bytes of a long one, could not be read.

Nothing past the head is fetched for it: the load ends there, and what came
in the head's own packets is dropped. SAVE IS A PRESS: it goes through
`download_ask` with activation set and the frame's own load as the
initiator, so the page's refusals stand, and the file is fetched whole after
the person's Yes. No document hears the press or the key, and it neither
touches the page nor activates it. The line stays after the question, to be
pressed again.

| state | on the glass | the record |
|---|---|---|
| shown | the line; the status row says nothing | `frame file <address>: <type>, not a page: a line in the frame offers it` (an attachment's says "sent as an attachment" for "not a page") |
| not shown: no box, too small, or a script put something in the empty document | nothing; the status row says once "A file came for a part of this page that is not shown: <name>." | "... its frame is not shown, so nothing offers it" |
| the box not laid out yet | nothing | "... its frame is not drawn yet, so nothing offers it yet" |
| cannot be saved from here (a `data:` file, a POST's) | the line, "It cannot be saved from here.", no Save | `FAILED frame: a file, not saved (why)` |
| Save pressed | the question | "... offered to save, by the line in the frame" |
| another file, nobody pressing | that file's line in its place | a line of its own beside the first's (the record is by address, so two frames with one file's address share a line, the last to change it speaking) |
| the frame's document replaced or written into, the frame removed, the page left | the line goes; a question it raised stays | nothing more |

What a script sees is what it sees of any file a frame is sent to: no
`load` at the iframe, the page's `load` on time, and about:blank still
there. Chrome's answers are the same for an archive; for a PDF it fires
`load` and commits the viewer's document, and here no document came (the
PDF row of DEBTS.md has the cost). A file that comes for a frame nobody can
see is said and not offered (DEBTS.md). `object` and `embed` load nothing
here. Cases: `tools/test_yonder_frame_line.inc`, in the same group;
`tools/test_yonder_frame_file_mutants.py` breaks this section's rules and
those of the one above; the captures are `named/chrome_born.txt`; the page
read by eye is `tools/pages/frame-embed.html`.

**Context identity is not a Page address.** Pages are copied and replaced
by the existing navigation paths (`arrive_now`, `stream_finish`). A
browsing context owns its stable WindowProxy and target name, with a
reference to its active Page; replacing the document changes that
reference, not the proxy identity. Retained old documents cannot become
the new document merely because a Page slot was reused. Resource deliveries
carry the owning document/load identity; check it before attaching a late
picture, font, script or response. Preserve the existing serial checks
while extending their lookup to the tree.

**Origin is document state.** Store the committed origin (tuple or opaque
identity), URL, base URL and relevant navigation policy separately.
`about:blank` and `srcdoc` can inherit an origin without having their
parent's URL; sandboxing can make an HTTPS document opaque. URL parsing
alone, as used by several existing callers, cannot answer these cases.
Audit fetch, storage, cookies, messaging, secure-context checks and proxy
access against that state; redirects must not preserve an obsolete
origin. Ancestor security affects secure-context eligibility too.

**As built, F3.1 (F.20): a document's origin is the one it was bound with.** `d_document_origin` (libdom url.c) answers a binding's stored origin, `binding_origin`, and for a binding made without one the origin of the address it was made at, worked out once as the binding is made (`address_origin`), so a read parses nothing; what judges a document asks it: `self.origin`, `document.domain` both ways, the storage key, the storage and cookie refusal, the origin a blob or MediaSource URL is named under, a Request's referrer, whether a script's error is muted, a message's origin and a worker script's admission. `location.origin` and a URL's `origin` are an address's and do not ask, so an about:blank frame reads its parent's `self.origin` and `"null"` for `location.origin`, as Chrome 159 does. An opaque origin is refused both storage areas and `document.cookie` (a SecurityError, after a cookie-averse document's `""`) unless it is a file document's, which keeps its areas in memory, as other browsers do; one function, `d_document_storage_refused`, decides it for both. Two same-origin documents of one page share one area, so each sees the other's write in the same task (§ The `storage` event, As built, F.21.21). That exception is carried in the origin VALUE: libway marks an opaque origin made from a `file:` URL (`way_origin_t.file`, which decides no comparison and no serialization), and a cluster's opaque token keeps the mark when a host re-tokens such an origin (`os64_dom_cluster_opaque_origin_for`, which yonder's frames use), so an about:blank frame of a file page keeps its storage and a data: one is refused. A kept born window's storage area was keyed by the origin it inherited, which is the kept document's, so the keep does not remake it. A worker's own requests are left on its address's origin: `script_allowed` already holds a worker's script to the creating document's stored origin. A frame's media requests stay on the address too, until a frame has a media provider (DEBTS.md, the frame providers row). The window's document and every HTML document wrap with an `HTMLDocument.prototype` between them and `Document.prototype`, a document `createDocument` makes with an `XMLDocument.prototype`, both levels empty and present with the modern switch off, their illegal constructors on window with it on; `XMLHttpRequest.responseXML` makes no document (DEBTS.md, "No document from a response"), and `DOMParser`'s XML types still throw where Chrome answers an XMLDocument (DEBTS.md, "`DOMParser` parses HTML only"). `HTMLObjectElement` and `HTMLEmbedElement` are interfaces of their own with `contentDocument`, `contentWindow` and `getSVGDocument()` answering null (an object holds no browsing context) and their plain reflections; the rest of object's members are a DEBTS.md row.

**Birth: a frame exists the moment its element is in a document.** When
an `iframe` element is inserted into a document that has a browsing
context (the parser's insertion, or a script's `appendChild`), yonder
makes its Page at once with an `about:blank` document (an empty
`html`/`head`/`body` from libhtml, no fetch), whose origin is the
creator document's origin unless sandboxing requires an opaque one, and
whose referrer/base policy comes from its creator. This is synchronous
because pages
depend on it: `iframe.contentDocument.write(...)` right after
`appendChild` is how old libraries and most ad code build a frame. The
Page is cheap; the REALM is not made until something needs it (the
first script in the frame, or the first touch of its `contentWindow` or
`contentDocument` from outside), so a page with forty empty frames costs
forty small documents and no contexts. The parser's insertion reaches
yonder through the stream's own tree walk after each slice (where
libpage finds sheets today, `os64_page_sheets_in`); a script's insertion
reaches it through the mutation core's insertion verbs, the same place
RELAYOUT.md's 5a change log is written.

**Load: `src` is a navigation of the frame.** A frame with a non-empty
`src` starts a load when its element is inserted. Attribute changes follow
HTML's processing rules, including reassigning `src`, removing it and
`srcdoc` taking precedence; a changed-string test is not that algorithm.
The load is a navigation through the pool as the
window's is (`start_trip`'s judgement, `way_judge`, the mixed-content
rule against the embedding document and every ancestor: an `http:` frame
in an `https:` page is blocked, as browsers do), with these
frame-only steps once the head arrives:

- **May it be framed?** `X-Frame-Options: DENY` refuses; `SAMEORIGIN`
  refuses unless every ancestor document's origin equals the frame's;
  CSP's `frame-ancestors` directive (the one CSP directive this design
  parses; the rest is Tier 1's CSP slice) is checked against the
  ancestor chain, and when present wins over `X-Frame-Options`. A
  refused frame shows an empty document, fires `load`, and the record
  gets one `FAILED frame refused-by-server` line. Honouring this is not
  for our safety; it is the server's instruction about its own page, and
  a page that assumes it is never framed breaks in ways that look like
  ours.
- **`sandbox`.** The flags close doors yonder and libdom have: without
  `allow-scripts` the frame runs none of its own script; without
  `allow-same-origin` its origin is opaque; without `allow-forms` a form inside it does not submit; without
  an allowed top-navigation path a `_top` target or `top.location`
  assignment from inside is refused. `allow-top-navigation-by-user-activation`
  requires a real transient user-activation check; it must not grant
  unconditional navigation. Without `allow-popups` a sandboxed frame's
  `window.open` opens no window. Flags the slice cannot mean (`allow-modals`,
  `allow-pointer-lock`, `allow-presentation`, `allow-orientation-lock`)
  cannot grant an unimplemented capability. Inherited restrictions and
  the element's restrictions determine the new document's active flags;
  changing the attribute does not unsandbox the loaded document. F3's
  implementation checks HTML's flag propagation and navigation rules.

  **As built, F3.3a (F.13.2 to F.13.6): the word and libdom's doors.**
  libway's `way/sandbox.h` is HTML's sandboxing flag set as a word, one
  bit a flag (`WAY_SANDBOX_ALL` is all nineteen); `way_sandbox_parse`
  turns an attribute into one (no attribute is 0; any value, the empty
  one included, is every flag less what its tokens lift) and
  `way_sandbox_token` says what a token lifts, 0 for one it does not know,
  which is how an iframe's `sandbox.supports()` answers Chrome 159's
  fourteen. A binding is made with a word (`os64_dom_options_t.sandbox`, 0
  for none), and a keep's arrival carries the word the window takes at the
  commit. A worker's binding is made with 0; whether a sandboxed document's
  `new Worker` starts one goes by the document's origin, which the worker
  takes (`script_allowed`): with `allow-same-origin` a script of that
  origin starts, as Chrome 159 starts it, and an opaque origin is refused
  any script but a data: one. Two rules hold at every door that makes a binding or
  gives a window a document: a frame's word holds every bit of the word of
  the document holding it (birth, the initial about:blank, a replace and
  the keep's prepare refuse one that does not, BAD_ARGUMENT), and a word
  refusing an origin is refused a tuple origin and a binding with no
  origin, which would answer its address's. libdom shuts the doors that go
  by the document or its window and need no record of whose code asked.
  Without `allow-scripts`: a script a verb connects is marked started and
  never offered; `os64_dom_script_start`, the parser's handover, marks one
  and answers 0, which the host must honour by running nothing for it,
  classic, module or import map, and going on with the parse;
  `os64_dom_import_map` refuses; a handler attribute reads as none and is
  never compiled, and at a keep's commit the window's handler slots forget
  the old document's attributes (one compiled from an attribute is
  emptied, so the arrival's attribute is a new set under the new word,
  while a function assigned to a window handler stays and runs, as the
  kept window's own properties do); a page's `setTimeout` and `setInterval` answer a fresh id
  and queue nothing (clearing one is harmless), and a page timer set before
  a keep gave the window such a word is dropped unrun at the next fire; scripting
  is disabled for the document, so `<noscript>` parses as markup and
  `(scripting)` reads `none`. Without `allow-forms` a submission returns
  before validation and before `submit` fires; without `allow-modals`
  `alert` shows nothing, `confirm` answers false and `prompt` null; and
  `document.domain`'s setter throws a SecurityError in any sandboxed
  document, `allow-same-origin` or not, as Chrome does. Each refusal of
  these tells the host's `sandbox_refused` one sentence, at most once a door
  for each document (the binding's `sandbox_told` mask, cleared with the
  word at a keep), so a page asking a thousand times costs one line and
  nothing allocates after it; the hook is called as every host hook is, so
  a retired binding tells nothing and a host calling back in from it is
  refused as re-entrant. A frame's navigation request carries its
  source's word as `restrictions`, which the binding writes after the
  policy's snapshot; judging a `_top` navigation by it is yonder's, as are
  the frame's word itself, its opaque origin, autofocus and popups
  (F3.3b). The automatic-features flag (`WAY_SANDBOX_AUTOMATIC`) is set and
  lifted as HTML says and nothing reads it: Chrome 159 plays a sandboxed
  frame's media without a gesture whatever its tokens, so no gate is to be
  added from the spec. Code another realm hands the flagged realm still
  runs: Chrome lets a callback run by the realm that registered it, a
  parent's listener on a sandboxed frame's node runs and so does a call of
  the frame's `eval` from outside; callbacks the flagged realm's own code
  registers are not gated by that rule either (DEBTS.md, "A sandboxed
  frame's own callbacks run"). Cases: `--frames-door`'s sandbox cases;
  `tools/test_way_sandbox_host.sh`.

  **As built, F3.3b (F.13.7 to F.13.10): yonder's half.** Every HTML
  iframe gets a Page, a sandboxed one included (`frames_iframe`). A
  frame's word is taken ONCE, when its navigation is performed at the
  frames' turn, before its verdict (`frame_sandbox_snapshot`: the
  element's `sandbox` attribute parsed, ORed with the word of the Page
  holding it). A script's ask is recorded in its task and performed at
  that turn, so a parent that changes the attribute in the same task as
  the ask moves the word; HTML and Chrome 159 take it at the ask (DEBTS.md,
  "A frame's sandbox is read at the frames' turn"). It is kept on the
  FrameLoad, and
  given by every commit to the Page and its document (`Page.sandbox`,
  `yonder_frame_document_t.sandbox`, the binding's options): the fetched
  commit, the kept window's, the srcdoc's, the about:blank a script asks
  for and the failure's empty document alike, so an attribute changed
  while the load is out reaches the next navigation and not this one. The
  frame born about:blank takes the word its iframe has at birth, and one
  sent to about:blank with another word since is given a new document with
  that one (`chrome_f37y.txt`; sent to about:blank#x it keeps the document
  it has). The document of a `javascript:` address's string takes no
  snapshot: its word is the replaced document's (§ A frame's javascript:
  address). A word refusing an origin makes the Page's origin opaque, a
  new one at each commit, whatever the address or inheritance would have
  given (`frame_commit_facts`), and such a load keeps no born window
  (`frame_keep`: libdom refuses a tuple origin under that word, and an
  opaque arrival is not the window's origin). Every place yonder asks
  whether two Pages are of one origin asks their bound origins
  (`frame_bound_origin`, `page_bound_origin`): the binding's when the Page
  has one, its own Page origin otherwise, which is opaque wherever the
  word says. After this slice no yonder reader compares two Page origins
  for sameness except through bound origins; a new one that does is a
  review finding. A document whose word refuses scripts parses with
  scripting off and is never offered its scripts (`frame_runs_own_scripts`:
  `frame_open` and `frame_stop` ask it; scripts.c's `sandbox_refuses_script`
  refuses a script handed to the document's host and marks it started),
  so `<noscript>` shows and nothing is fetched for a `src`
  (DEBTS.md, "A scripts-off frame's scripts are not fetched"). Its parser
  stops at no script, so a parser-inserted script there is not marked
  started, and a parent that moves one into its own document runs it
  (DEBTS.md, "A scripts-off frame's parsed scripts are not marked
  started"). THE
  SANDBOX'S NAVIGATION RULE is one function, `yonder_sandbox_lets_navigate`
  (scripts.c): given the source's word and the target's relation to it
  (itself, a descendant, its top, a window its own context opened,
  anything else), a sandboxed source may move or end only itself, its
  descendants, a window it opened (HTML's one permitted sandboxed
  navigator; DEBTS.md, "A sandboxed frame's opened windows"), and its top
  under the exception. Every door a script moves or ends a context
  through asks it: the frame doors (`navigation_sandbox_allows`, which
  finds the relation from the contexts), a window handle's navigation and
  close (`windows_sandbox_lets`, from the links: the opener's link and a
  window another context opened are another window), and `close()` of an
  opened top from a frame (`windows_close_self`). A window handle's
  `focus`, `blur` and `postMessage` move nothing, and it carries no
  `history`. A top's `history` traverses that top's own session when its
  own scripts call it, and a call from a frame, on its own `history` or
  its top's, asks yonder nothing (libdom's `asks_for_itself`; § 6), and
  `window.open(url, name)` navigates a frame it finds by name through the
  frames' gate and finds only windows the asking context opened (links.c
  `find_named`), so neither is another door. A frame's
  navigation of another context is judged in three steps
  (`navigation_verdict`): the SANDBOX GATE (the rule;
  a SecurityError otherwise, one
  line on the record), then the top's exception (`allow-top-navigation`
  lifts the activation rule, as Chrome 159 lets it; with
  `allow-top-navigation-by-user-activation` alone the source's transient
  activation decides), then the rule every frame's navigation keeps.
  `window.open` from a sandboxed document opens no new window unless its
  word lifts both auxiliary contexts and their inheritance
  (`allow-popups` with `allow-popups-to-escape-sandbox`), since yonder
  makes no sandboxed window: one line on the record and `null` to the
  page (`windows_ask`; `allow-popups` alone is refused too, DEBTS.md).
  A person's submission of a form in a document whose word has no
  `allow-forms` is refused as a script's is, before its invalid and
  `submit` events and at yonder's form door (`form_sandbox_refuses`): the
  submission alone, so the default button Enter clicks hears its click, and
  one its listener made a reset button resets (`implicit_run`, Chrome 159's
  rows). It is said once on the record in libdom's words: where the frame's
  binding ran the click's activation, libdom refused it and said so first,
  and the door refuses it again without a second line. Autofocus in any
  sandboxed frame is refused
  (`autofocus_refused`, as Chrome 159 refuses it), and a sandboxed
  document whose word refuses an origin names no Referer for its own
  requests, pictures, fonts, sheets and its scripts' fetches, as Fetch's
  referrer of an opaque origin is none, nor for the navigations it asks or
  a frame loaded under it, whose `document.referrer` is then empty too
  (`page_referrer_address`, as Chrome 159 sends none). Kept differences, each a DEBTS.md row: a
  named `window.open` target, the frame's own `focus()`, and allow-popups
  alone. Cases: `YONDER_FRAMES_ONLY=sandbox tools/test_yonder_scripts_host.sh`
  (`tools/test_yonder_frames_sandbox.inc`), the sandbox mutants of
  `tools/test_yonder_frame_scripts_mutants.py`, and
  `tools/pages/frames-sandbox.html` read by eye.

  **As built, F3.19 (F.21.30 and F.21.31): the sandbox a response asks
  for.** A document's response can sandbox it: `Content-Security-Policy:
  sandbox <tokens>` refuses what the attribute's value would, through the
  attribute's own parser. libway hears it on the leg (`load.c`
  `leg_header`, `way_csp_sandbox_hear`, pure, in `sandbox.c`): only a
  header named `Content-Security-Policy` counts, never the Report-Only one;
  a header is split on `,` into policies and each policy on `;` into
  directives, a directive's name is its first run of non-space matched
  whole and without case (`sandboxed` and `sandbox-x` are not it), the
  first `sandbox` directive of a policy is read and later ones in it are
  not, and every policy's and every header line's refusals are unioned, as
  Chrome 159 unions them (the kit's f319 captures). A header line past the
  fetch layer's 8 KB arrives with no value, and a line that could not be
  read sandboxes with no allowances (`WAY_SANDBOX_ALL`; DIVERGENCES.md). A
  redirect's word is set aside at the hop (`hop_ask`, beside the opener
  policy's lines) and the final head's is the head's
  (`way_head_t.sandbox`); a load that stops at a redirect shows that
  head's. A page load never asks the cache and sends no validators, so no
  word is ever read from a stored head; a 304 sent to one anyway is shown
  as the page it is, with its own word. THE MAKER is one function,
  `way_sandbox_document(holder, attribute, response)` (`way/sandbox.h`):
  what the holder passes down, ORed with the attribute's parse, ORed with
  the response's word, so the stricter of the three wins flag by flag and
  no header can lift what an attribute or a holder refuses. A frame's
  snapshot is its first two (`frame_sandbox_word`) and its head ORs in the
  third (`frame_load_step`), so every commit path after the head gives the
  Page the whole word as F3.3b's path gave it the snapshot; the frames a
  document holds take that whole word as their holder's. A page is held by
  nothing and has no attribute: its word is its response's alone, taken at
  its head before its parse begins, its first subresource is asked for or
  its host is made (`stream_take_word`), and the next document's word is
  that document's response's, so a navigation from a sandboxed page is not
  sandboxed and a reload is again. A page from a file takes 0. A page's
  word reads where a frame's does: its origin is opaque (`page_origin`),
  its own requests ask as an opaque origin with no Referer
  (`request_origin`, `page_referrer`), its scripts' too
  (`yonder_scripts_requester`, which answers one equal to nothing for a
  `src` script asked for before the binding is made), as do the
  navigations it asks, a script's and a person's (`page_referrer_address`,
  `page_navigation_from`), its own reload and a form's reply it sends
  again (`reload_as`, `resend_form`; Chrome 159 asks that reload
  cross-site, the kit's f319 t_rl3), a person's Save of a link on it
  (`download_ask_page`), an attachment it navigates to (asked as the trip
  that found it was, `g.stream.page.asked`, as Chrome 159's one request is:
  the kit's f319 t_att_sa, cross-site with no Referer), and its media elements, each Range request
  included (`media_origin`, through `script_requester`; yonder asks for no
  favicon, and has no EventSource, WebSocket or beacon to ask with), its binding is given a fresh opaque origin of
  its cluster (scripts.c `frames_origin`), its scripts, `<noscript>` and
  `(scripting)` follow the word (`stream_runs_scripts`, `page_scripting`),
  a `javascript:` address in it runs nothing without `allow-scripts`
  (`yonder_scripts_address`, the door the page's `javascript:` link
  reaches, as Chrome 159 runs none), its `<meta http-equiv=refresh>` is neither followed nor
  offered without `allow-scripts` (`refresh_if_declared`, as Chrome 159
  refuses the redirect), and `window.open`, forms (a person's submission
  before its validation and its submit event) and the modals are refused
  as in a frame. Its mixed content is judged by its address, as Blink
  judges an opaque origin by the one it was made from: an https page whose
  word refuses an origin prohibits the http requests of its scripts, its
  sheets, its CORS pictures and its media (each Range request included),
  its workers' and its frames' loads, as it did with no word
  (`page_precursor_prohibits_mixed`, carried as
  `way_request_t.prohibits_mixed`, `yonder_media_request_t.prohibits_mixed`
  and `way_frame_load_t.prohibits_mixed` into `way_frame_mixed`'s
  `prohibited`); a frame's opaque origin is not
  judged so (DEBTS.md). Autofocus stays a frame's rule: Chrome 159
  focuses an `autofocus` control in a page its response sandboxes and
  refuses it in a sandboxed frame as a cross-origin subframe's. With
  `frames = off` the standalone binding has no opaque origin to give, so a
  page whose word refuses an origin parses with scripting off and gets no
  host at all (`stream_wants_host`): closed, never run with the origin it
  asked not to have. Every response whose word refuses something is said
  on the page's record (`sandbox_said`: `sandbox <address>` and the tokens
  it is without), and the frames-off closing of a page whose scripts
  setting is on in one `FAILED sandbox` line beside it. Kept differences, each a DEBTS.md row: a worker's script
  response is not read, the rest of CSP is not enforced, and
  `allow-downloads` is read for a frame's navigation alone (§ A file aimed
  at a frame), never for a page's own. Cases:
  `tools/test_way_sandbox_host.sh` (the header's parse and the maker),
  `tools/test_way_fetch_host.sh` (the leg, the redirect, the cache, the
  304), `YONDER_FRAMES_ONLY=csp tools/test_yonder_scripts_host.sh`
  (`tools/test_yonder_csp_sandbox.inc`, both frames modes: a page and a
  frame its response sandboxes, the doors, the adversary's four pages,
  Back to a sandboxed page, its mixed content and its data: worker, and
  the origin of its `src` script, media, form, script navigation, reload
  and a person's Save); `tools/test_yonder_media_threads_host.sh` (a media
  session's fetch asks as its request's origin and Referer);
  the `csp-*` mutants of `tools/test_way_sandbox_mutants.py` and
  `tools/test_yonder_csp_sandbox_mutants.py`; and
  `tools/pages/frames-csp-sandbox.html` (served by `tools/pages_serve.py`,
  whose `?csp=` sends the line) read by eye.
- **`srcdoc`** is a document from a string: a stream fed from memory, no
  request, with the parent's origin unless the sandbox makes it opaque,
  and the inherited base URL used for relative references. That mechanism
  is also the cure DECLINED.md names for a `javascript:` link's string
  result, and this is
  where it is built (cut F3).
- **Nested depth and count are bounded**: a frame inside a frame inside a
  frame past depth 8, or a tree past 64 frames, gets an empty document
  and a `FAILED frame too-many` line. Pages that recurse into themselves
  exist; depth and live-count limits supplement allocation budgets and
  are stated in named constants. Count initial blank and loading frames,
  not just completed ones. Retained departed documents remain charged
  even after their active frame slots are released.

**As built (F.7.3).** The three judgements are libway's, pure, in
`way/frame_policy.h`, and a frame's load is their caller (tracker row
F.7.7 says whether it is wired). `way_frame_bounds` takes the
frame's chain length and the frames with a Page in the tree, and answers
`too-deep` past `WAY_FRAME_DEPTH_MAX` (8) before `too-many` at
`WAY_FRAME_TREE_MAX` (64). `way_frame_mixed` runs before each hop, the
first request and every redirect target, against the chain, and against
the caller's `prohibited` for what the chain's origins cannot say (an
opaque origin made for an https page).
`way_frame_framing` reads the final head: every enforced
`Content-Security-Policy` policy with `frame-ancestors` must match every
document of the chain, and only when none has it does `X-Frame-Options`
decide, by HTML § 7.7's set of values. The header says where it departs
from the specifications and why: each policy parsed alone, as Chromium
parses; a path in a source matching only when empty or "/"; an
IP-addressed ancestor matched by a host source naming that address or by
`*` as the whole host, as Chromium matches; mixed content prohibited
under https documents only, as for sub-resources; and a framing line too
long to read, or a block that cannot be walked to its end, refusing as
`policy-unreadable` unless a refusal already read stands (DEBTS). The
chain is nearest first and
holds committed origins, opaque ones included, which match no source.
`tools/test_frame_policy_host.sh` runs its decision table and
`tools/test_frame_policy_mutants.py` breaks each rule.

**The load event waits for the frames.** A document's `load` fires only
when its own sub-resources and every child frame's `load` have fired or
failed (HTML's "delay the load event"); the frame element fires `load`
after its document's. The condition yonder's `loaded` already computes
gains one clause: no child frame still loading. A frame that is refused,
over the bound, or whose fetch failed counts as finished.

**Departure.** Three doors, one cleanup rule: the Page is marked departing,
and destructive cleanup runs after the current task and its microtask
checkpoint. Observable removal/context changes are not deferred merely
to make reclamation easier; test immediate reads after `iframe.remove()`.
The doors are the element's removal from its document (the mutation
core's removal verbs and the parser's own), the frame's navigation (the
new document replaces the old on arrival, as the window's does), and the
parent's departure, which deactivates its children first, depth-first;
retained backing may outlive the active document tree. Departure drops the
frame's stream and cancels its tasks and requests. It detaches host
providers and releases display resources in their ownership order,
including layout trees' borrowed animation effects. It retains the
backing needed by surviving JS/native objects (§ Retained ownership).
It must not call today's `retire` unchanged: that destroys the shared
runtime. A frame departing while its own script is on the
stack is the case the end-of-task rule exists for; the harness carries it
(a frame removing itself from a click handler, and from a timer).

**Layout.** `lay_out_page_reclaim` runs for the parent with the frame
boxes sized by CSS and the `width`/`height` attributes (the replaced
oracle gains no frame case; the box's size is never the content's). When
the parent's tree is final, each child frame whose box content size
differs from its `laid_width`/`laid_height`, or whose document version
moved, is laid out with that size as its viewport and its own zoom
inherited from the window; `css_view` for a frame is the frame's size, so
media queries inside it answer for the frame (that is what the nine
excluded `cssom-view` pages measure). The order is depth-first after the
parent, so a frame's frame follows. Reuse RELAYOUT.md's per-Page memo
with the child viewport/environment. A parent change that does not alter
the child's layout inputs need not rebuild the child's layout.

**Paint and hit testing.** The parent's paint reaches the frame box and,
instead of today's label, paints the child: `yonder_paint` for the
child's tree with the box's content rectangle as the viewport, the
child's own scroll, clipped to the box and translated to it; the border
and background of the box are the parent's. A frame's paint cache is its
Page's. `flow_hit` at the parent lands in a frame box, and the hit
recurses into the child with the point translated, so hover, click, focus
and the wheel reach the child's document and its binding; the child's
`page_event` dispatch is the parent's code with the child's Page. The
wheel over a frame scrolls the frame while it can scroll in that
direction, then the parent (the chaining browsers do); `scrolling=no` and
`overflow: hidden` on the frame's root make it never scroll. Focus is one
node in one document across the tree (`g.focus_*` records the Page as
well as the node); Tab order crosses into a frame's focusable nodes in
tree order and out again. `frameborder=0` and the UA border stay as they
are.

**The record and the corpus.** The record is the top-level page's, as
today. A frame's lines fold into it: its `MISSING` and `FAILED` lines are
counted with the page's (one reader, one tally, no second grammar), and
one fact line `frames: <n> loaded, <m> refused` is added. `iframe` leaves
`diag_elements`' nothing-list; `frame` stays on it. With `keep_pages` on,
a frame's bytes are kept beside the page as a sub-resource of kind
`frame` with its address, so a kept page replays with its frames answered
from disk through the same reader. The replay grammar also needs the
ownership/generation metadata described in § The oracle. A frame refused
by the server is recorded, not
kept.

**Target names.** A link or form inside a frame with `target=_parent` or
`_top` navigates that ancestor (subject to the sandbox); `_self` and no
target navigate the frame; a name that matches a frame's `name` in the
tree (nearest first, then the whole tree) navigates that frame;
`_blank`, and a name no frame has, are a window's (WINDOW_OPEN.md § 4 and
§ WO.5, as built, A name). Built (F.10.3, as built, which says how a name is
looked for). `window.open` with `_self`, `_parent`, `_top` or a frame's
name is the same navigation ask; with anything else it asks for a window.

**The right-click menu** (YONDER_HONEY_DO.md § 5, built; its verbs are
chosen by what is under the pointer) gains three verbs when the pointer
is over a frame: **Open frame here** (the window navigates to the
frame's current address, the frame's document becoming the page),
**Open frame in new window** (`yonder <address>`, the honey-do's rule),
and **Copy frame address**. Over a link inside a frame the link's verbs
come first and the frame's after. This is the door Chris asked for on
2026-10-23: a way to the page that is IN the frame that is not a click,
because once frames are real a click inside one is the frame's own.
These frame-specific verbs are F2 work on the existing menu. Hit testing
must return the owning Page as well as the node, so a link inside a child
uses the child's URL and policy. An initial blank or `srcdoc` document
has no independent fetchable address: opening its URL alone does not
reproduce its content or inherited security context. Offer address verbs
only when their action is meaningful; do not substitute the parent's URL.

## Scheduling and animation

Frames share the window thread for script, DOM, layout and painting.
Fetching and decoding keep using the existing worker services. No frame
owns a second timer thread or rendering loop. The host selects runnable
documents fairly, preserves task ordering within each source and performs
the shared runtime's microtask checkpoints at the specified boundaries.
A child that keeps posting messages must not starve its siblings or the
next rendering opportunity. A long synchronous call can still delay the
tree; Workers are the separate execution facility, not an iframe flag.

Extend the deadline scan and `script_turn` beyond the fixed root hosts:
include timers, posted messages, script/load deliveries, view steps,
observers, Web Animations, rAF, CSS motion and animated pictures. Take a
stable rendering-opportunity snapshot; callbacks can navigate, remove or
insert frames. New documents do not slip into an already collected batch,
and retired documents are checked again before dispatch. Sample time from
one monotonic clock and translate through the document's timing origin;
do not equate independently navigated documents' `performance.now()` values.
Keep Web Animations sampling before that document's rAF callbacks, and
preserve the existing microtask checkpoints and paint acknowledgement.

Layout/paint and Canvas damage use the owning Page and its viewport,
scroll, clipping and transforms. A dirty child does not require rebuilding
an unchanged parent's layout. Window occlusion and document visibility
need distinct treatment: a CSS-hidden iframe is not automatically a
`document.hidden` transition. Carry the existing hidden-motion policy
through the tree and test hide/show, nested frames and navigation while
an animation callback runs. Pin borrowed effect data until
`yonder_scripts_tree_gone` releases the corresponding layout tree.

**As built, F.8.1: a frame's animations move.** Each Page holds its
animations' cost state, one `Motion` (the layouts' half and the ticks'),
and the cost rule's functions take the Page, so a frame is held to the
rule the page on screen is (MOTION_COST_MS, each half paced to half the
time). A frame's layout reads its member's script effects, and the member
follows the trees laid out with them (TreeMarks, `tree_gone`), as the
root's host does. A frame's Web Animations update step runs after the
root's in the window's display frames (`frames_web_animations`), and its
document's `getAnimations` reads the timeline its frame's last layout
built, made current first (`css_animations_of` through `layout_current`).
A root keeps the list of its frames whose layout left motion to show
(`Page.frames_moving`, singly linked from the root to heap frames, moved
with them by `page_children_move`). In an open display frame, after the
page's own motion, each listed frame that can be seen and has a layout or
a tick due by its own rule has its layout asked of the frames' walk, or
its tick run at the frame's time (`frames_motion`). The walk makes the
layout before the paint while its budget lasts, recorded as the frame of
the layouts' half; one it puts off begins in the display frame that
makes it. A
tick marks where it shows in the page on screen through the frame's
PLACE (`frame_place`): whether it is shown and, per level from the frame
up, its box's size and offset, judged again only when the place stamp
moved (the trees given, the boxes moved without a new tree, the scrolls,
the places struck when a frame above goes or loses its tree, the
window's view and scroll, the full screen layer), so a frame animation
that only ticks, with nothing else on the page moving, costs no walk of
the frames above it and no `flow_box_for`. The stamp's counts are the
whole page's, so any Page's new tree has every moving frame's place
judged again (DEBTS: "A root animation that moves boxes has every moving
frame's place judged again each display frame"). A
frame that cannot be seen (out of view, or not drawn for its own box's
`visibility` or a frame's above it, the painter's own test; one under
`opacity: 0` can be seen, as other browsers render it) is neither ticked
nor asks for a display frame;
coming into view, it is brought to now before the paint, which is what
brought it in (a scroll's, its first layout's) and not charged to its
animations, and its ticks begin in the next display frame; a tick not
taken then asks for nothing, and the next display frame's tick, finding
no room in turn, has its layout stand in. The frames'
ticks share a budget of 4 ms a display frame on the counter, past which
the rest wait for the next, which begins with the first put off. The
clock is read once for a display frame's animations, at the first page
that ticks or is laid out for them (`motion_begin`). Each page is charged
its own tick or layout as the counter measured it (a layout standing in
for a tick not taken costs that tick's work too), and the window's paint,
measured on the counter around it, which every page that moved in the
display frame shares whole (DEBTS: "A display frame's paint is charged
whole to every page that moved in it"); nothing is found by subtraction,
so work no page recorded is charged to none. A paint whose whole view
something else forced (the parent's scroll, its layout, a picture: yonder
`whole_forced`) is charged to no page, the root's rule (PILE3.md § Before
a whole view is painted), so a frame whose tick shares a display frame
with the parent's scroll goes on moving (F.9.7); a whole view an
animation's work made is still charged, and wins over a forced one in the
same display frame: a frame's own tick or layout under a group of the
parent's, a parent's animation that resizes a frame under a group, a
backdrop that widens a tick's part to the view. The record's paint line counts the frames'
own paint caches beside the window's. Before its
first layout's frame, a frame's animations are held to its own last
layout, on the counter. A frame's layout refused, while the refusal
holds, holds its layouts' half still, said as "its layout was refused",
and its ticks go on; a tick that then finds no room stops them, since no
layout can stand in. A frame's pause is said
on the root's record as a line of its own naming the frame's address
("animations in frame ..."); the status row stays the root's. The costs
are compared before any tree is walked for what is left to show. Each
frame is asked once a pass whether its callbacks or its update step are
due, and an open display frame's rendering step asks each once more,
for both of its parts (DEBTS: "Every LIVE frame is asked whether its
animations are due"). Measured on
the host: a moving frame's place judged again costs 560 to 850 ns for one
level, which a root animation that moves boxes spends at each of its ticks
for each shown moving frame (DEBTS: "A root animation that moves boxes has
every moving frame's place judged again each display frame").
`tools/test_yonder_frames_motion.inc` holds the cases, and
`tools/test_yonder_frames_motion_mutants.py` breaks each rule.

## Retained ownership

F1 needs an explicit ownership table before independent realm retirement
is enabled: runtime/cluster; context and global; binding and wrapper
registry; document arena; host providers; and native payloads retained by
JS objects. Name the strong references, the point host activity stops,
and the point each allocation can actually be reclaimed. Today's
engine-before-binding teardown is the baseline to preserve for the root,
not a child-teardown recipe.

The table must cover nodes and listeners, custom-element callbacks,
Range/Selection, Canvas objects, XHR/Blob/ArrayBuffer backing (`kept.c`),
queued clones, and layout's borrowed Web Animation effects. A parent
holding a child-created object must not leave its finalizer pointing into
a freed binding. Keeping the whole retired binding until the runtime
dies is a possible conservative implementation, but then repeated frame
navigation retains memory: account for it, bound it, and state the limit
in the implementation PR. Do not claim last-reference reclamation without
implementing how the strong wrapper registry releases those references.

Cross-arena adoption is additional work in libhtml and libdom. Current
`createHTMLDocument`/DOMParser nodes inhabit the creator's arena, and
`d_node` checks that arena's ownership. F1 must define how a frame's node
can move without copying its JS identity, changing an existing wrapper's
prototype, losing listeners/custom-element state, or freeing its original
backing too soon. Document ownership and wrapper creation realm are
different facts. Prove adoption both ways, destination mutation, and
departure of either document; merely changing `DValue.document` is not
an implementation.

Memory limits apply to the frame tree as well as individual documents.
The shared engine heap remains one account. Establish aggregate admission
for tree, cascade, DOM, pictures, Canvas and kept bodies using the existing
owner counters and census; creating a frame must not multiply the root's
full allowances unchecked. Local limits may remain subdivisions. The F2
brief names the aggregate ceilings and refusal behavior before code, with
tests for many frames and repeated navigation retaining old objects.
Worker budgets remain a separate part of WORKERS.md.

## Realms (libjs)

**The contract change.** CONTRACT.md's "consumers must not create
additional contexts" becomes "consumers create realms through the
library and nothing else": `os64_js_realm_create(runtime, outcome)`
returns a realm handle wrapping a new `JSContext` in the runtime (the
intrinsics installed as the primary's are). F.3 supplies engine retirement,
DOM departure mark/finish and staged child installation (see
[the lifecycle contract](../../../userland/libdom/LIBDOM.md)): no new
document-owned task runs, and ineligible jobs are suppressed before execution. The context and its native backing
remain retained until root teardown, within the cumulative slot and byte
limits in that brief; retirement does not release the context reference.
Direct calls to retained functions remain under the live caller's enclosing
budget and do not reactivate the departed document. The primary context remains available
through the existing single-document API. Realm-aware run, timer and
event entry points extend it; compatibility wrappers select the primary.

**Global `this`.** The engine needs a retained, GC-marked per-context
global-this value, distinct from the global object's storage. The binding
sets it to the WindowProxy when installing the complete proxy path.
`OP_push_this` is one consumer; default script evaluation, compiled script
evaluation and indirect eval also select global this. `JS_EvalThis` accepts
an explicit receiver, and the writable `globalThis` property is a separate
binding concern. The [F.4 brief](IFRAME_F4_SECURITY.md) defines the audit,
strict/module distinctions, construction/teardown proof and small cuts.
Default standalone behavior stays unchanged. No single opcode edit proves
WindowProxy identity or security.

**Context-sensitive services.** The library owns the runtime/context
opaque slots. Its realm API must expose the correct context while
preserving those slots, class-ID synchronization and the single-thread
contract. Module-loader callbacks are installed per runtime but receive a
`JSContext`; route them to that realm's module map and import map. Route
script attribution, rejection reporting, console state and output to the
proper host too. `d_context`, `d_binding` and `d_callback` must distinguish
the calling realm from the object/provider's owning document; replacing
one equality test with "same runtime" does not establish authorization.
As built since F.7.21, the two halves live apart: a libdom function's
`ctx` is its own realm (libjs patch 0051), so those three answer only
for the owning binding, and the calling realm is asked where it decides
something, by `member_access` (`NATIVE_CALLER`) for a Window member and
by the proxy and Location exotics (the current realm).

**Budgets and outcomes.** The memory limit, job queue and stack limit stay
the runtime's. Cross-realm calls and checkpoints keep the enclosing task's
deadline and job count. F.3 retains runtime-wide sticky failures, including
execution/job limits and cancellation. A timeout in B called from A ends
the shared script runtime; ordinary departure uses the lifecycle API rather
than runtime cancellation. A local native admission refusal is distinct from
an engine allocation failure. The outcome already distinguishes EXECUTION,
JOBS and MEMORY limit reasons. Child-local recovery additionally needs proven
unwind soundness and attribution of the realms on the interrupted stack; a
reason code alone does not establish either. The
[F.3 interrupt decision](IFRAME_F3_RETIREMENT.md#budget-and-interrupt-decision)
defines the audit and the additional proof required before a future split.

**Promise jobs** are the runtime's one queue and run in order whatever
realm queued them, which is the standard's "one event loop per agent".
A job of a retired realm must be filtered before it executes (which
jobs of a removed frame's realm still run is § A retired realm's).
`JS_ExecutePendingJob` reports the context of the job it executes; checking
that output afterward is too late. F1 must provide a pre-execution
selection/filter hook or remove that realm's queued jobs safely in the
engine port, with tests for mixed live/retired jobs and their order. A
promise retained by another realm also needs an explicit settlement and
callback-lifetime test. Do not destroy the shared runtime to discard one
document's queue.

## The cluster and the window proxy (libdom)

**The cluster.** `os64_dom_cluster_t`, one per runtime, made by the first
`os64_dom_create` on that runtime and freed after the last binding: it
holds the class registrations (made once; today's refusal of a second
binding becomes a join), the registry from `os64_html_document_t *` to
its binding, and the list of departed documents waiting on their
wrappers. `os64_dom_create` takes the cluster's runtime and a realm and
makes one binding per document, as today's does for the page: its own
`window` (the global), `document`, `location`, `history`, `navigator`,
timers, listeners, requests, storage areas, providers. The fields are
largely per binding already, but class registration, context validation,
host attribution and retained ownership still require the changes above.

**A node's creation realm is fixed before it is wrapped.** Record its
creation realm slot in native metadata, including parser-created nodes that
script has not reached. Resolve that realm's binding through the cluster
when materializing the wrapper, not the node's possibly changed current
document or the binding in hand. So when the
parent's script walks `iframe.contentDocument.body.children`, the
wrappers it receives are the child's, with the child's prototypes, and
`child.contentDocument.body instanceof HTMLElement` is false in the
parent and true in the child, as in a browser. The node's owning document
can change before or after wrapper creation: adoption preserves the node's
creation realm and an existing wrapper's identity and prototype. The
[F.2 brief](IFRAME_F2_OWNERSHIP.md) gives the three-realm, never-wrapped-node
counterexample and proposed native lifetime model. Its arena, document bookkeeping and
lifetime follow § Retained ownership; the current windowless-document
adoption path does not move across arenas.

**The window proxy** is a class with exotic methods (the shape patch 0008's
global-miss hook and storage.c's legacy-platform objects already use):
one instance per stable browsing context, surviving document replacement
within that context. Its target is the
current document's binding; it forwards get, set, has, delete,
define and own-keys to that binding's global when the asking realm's
document is same-origin with the target's, and answers the cross-origin
algorithms (§ What this settles 4) otherwise. The caller is resolved from
the engine's execution context at the operation, with borrowed methods,
getters and callbacks tested across realms. `JS_GetRuntime` returns a
runtime, not a "current context"; the realm bridge must preserve HTML's
current, entry and incumbent settings where each API requires them. Indexed
children are accessible across origins; the restricted child-target-name
case follows HTML's WindowProxy algorithm with Chrome's set of names, which
is wider than HTML's ([the proxy's property boundary](IFRAME_F4_WINDOW_PROXY.md)).
General element named access does not bypass the origin check.
The named lookup for everything else is P3c's. `window`, `self`,
`globalThis`, `frames` read through the proxy answer the proxy; `top`
and `parent` answer the ancestors' proxies; `frameElement` answers the
element when the parent's document is same-origin and `null` otherwise;
`opener` is `null`. `document.defaultView` answers the proxy. Every
place today's core.c installs the global as its own `window`, `self`,
`frames` (core.c) installs the proxy instead, and browsing.c's
`context_answer` answers `top`, `parent`, `length` and `frameElement`
for a frame's context as it answers them for a root today.

**`location` across origins** follows HTML's Location exotic methods:
`href` settable and `replace` callable, with the specified descriptor,
enumeration and fallback behavior; its URL is not readable. The
assignment is a navigation ask of that context, from
the asking document, subject to the target's sandbox when it is a `_top`
ask from inside.

**`HTMLIFrameElement`** (frames.c, today `src` alone) gets the rest of its
members: `src`, `srcdoc`, `name`, `sandbox` (a `DOMTokenList`,
the slice 0d shape), `allow` (reflected, no effect), `allowFullscreen`,
`width`, `height`, `referrerPolicy`, `loading`, `contentWindow` (the
proxy), `contentDocument` (the document when same-origin, else `null`),
`getSVGDocument()` (`null`). It stays the modern.c row `d_frames_install` installs, with the kill
switch taking the whole of frames away: with `modern` off an `iframe` is the box it is today, which is
what rule 4 asks (a frame that exists and misbehaves is worse than the
grey box every page already copes with). Yonder has a switch of its own
beside it, `frames = on|off` in `yonder.conf`: off, a page's binding is
the standalone one it has always been, with no cluster, no proxy and no
child, so the same build can be compared both ways; on, every page's
window is its context's proxy whether or not it holds a frame, because
the proxy must be the global `this` before the first script runs.

**`postMessage(message, targetOrigin, transfer)`** on a proxy: the
message is cloned with the structured-clone writer in the caller's realm
and read in the target's (clone.c's pair, whose header says the record is
no realm's: P2b's `structuredClone` and `window.postMessage` use it with
one realm; this is the pair with two), `transfer` accepts ArrayBuffers
and refuses ports, as message.c does today (a port crossing to another
realm or a worker is WORKERS.md's W3); `targetOrigin` is `*`, `/` (the caller's origin) or a URL
whose origin must equal the target document's origin at delivery time,
or the message is dropped without an error; the delivery is a task in
the target document's queue dispatching a `MessageEvent` at its window
with `data`, `origin` (the caller's serialised origin), `source` (the
caller's proxy), `lastEventId` empty and `ports` empty. P2b has the clone
and queued delivery with the target also the caller (`post_message`
sets `poster = target`). F1 must derive the real poster and retain the
right origin, source proxy and receiving document across navigation.
Opaque-origin equality uses the opaque-origin token, not two serialized
`"null"` strings. Test navigation and departure between posting and
delivery; the source does not acquire the target's privileges.

**As built (F.5).** `d_window_post_message` (message.c) takes the steps
for the Window's own `postMessage` and the cross-origin proxy's. The
poster is the incumbent settings object's binding (`d_settings_binding`,
core.c, which the navigation authority asks too). The clone is written
by the current realm's binding, the method's (the engine's current
settings; a DataCloneError is of the realm of the function that was
called, as every libdom function's error is since F.7.21), and read in
the target's. The message
keeps the poster's origin serialized, its target origin as a
`way_origin_t` judged at delivery against the target's binding origin
(`way_origin_same`: opaque origins by token), and the poster's context
proxy as `source`; it names no binding and no context, so the poster may
depart before the task runs. A post to a window whose document is no
longer active returns undefined, before its arguments are read or after
serialization, queuing and detaching nothing: unlike HTML no
DataCloneError is thrown for one; that check comes first. A method's
window that has retired, before the call or during it, refuses with
InvalidStateError (so a retired window's kept method refuses on a live
target and is quiet on its own window), as do a poster whose page has
gone and a poster with origin settings and no context of its own, which
has no proxy to be the source. A poster whose realm has retired posts
(§ A retired realm) when the method it calls is a live window's, as a
same-origin target's own `postMessage` is: its proxy is the source while
its context still shows its document, and null once the context shows
another. Across origins the method it calls is the cross-origin wrapper
its own realm made, whose window is the retired one, so it refuses. The writer knows an object by its engine class, so another
realm's Map or Blob is written as what it is. A message queued for a document that is replaced
or discarded never runs and is freed at its departure. `messageerror`
is what a CryptoKey becomes in a frame whose context is not secure, which
has no such interface (WEB_CRYPTO.md § A key in a message); yonder gives
every binding one Modern Web switch, so the other interfaces a record names
exist where it is read. A host running a
cluster fires each binding it hosts (`os64_dom_message_fire`).
`tools/test_dom_frame_message.inc` (`--frame-message`) is the proof. The
writer refusing only its own binding's Location, History, Navigator,
PluginArray and MimeTypeArray is a DEBTS row, and so is the queue's
charge to the receiver, which nothing bounds.

**As built (F.18, #878): a port moves.** A `MessagePort` in a transfer
list, through the window's `postMessage`, a port's or `structuredClone`,
moves to where the record is read, entangled still. The writer (clone.c)
numbers the list before the value is walked, refusing an object met twice
or one that is neither an ArrayBuffer nor a port, and takes each entry as
it stands after the walk, whose getters may close or send a port: one
closed or shipped refuses the clone whole, and a refused clone ships
nothing. A port's own door refuses the port itself, and a message carrying
its partner is HTML's doomed message, never made. Once the write has
succeeded `d_clone_detach` ships each port (`d_port_ship`, message.c):
what it was sent and has not run leaves its binding's queue for its own
list, in order, and the shipped original is inert, delivering nothing and
closing to no effect. The reader makes a new port in the receiving realm
(`d_port_arrive`), and once the event exists `d_clone_land` gives it the
partner and the waiting list, not started; the event's `ports` is those
ports, frozen, in list order, and `MessageEventSource` takes a port. A
record freed unread (a target origin no window has, a departed target, a
refused event) gives its ports up at once (`d_port_give_up`), each
disentangled and what waited for it freed in one loop (`messages_free`)
at a constant depth of C stack however long a chain of ports a page
builds. A port's mark traces the ports the messages on its own list carry,
so a cycle of ports held only by such messages is the engine's to collect.
A port's message is its poster binding's memory wherever it waits, and
goes back to that binding when freed. The record carries the port object,
which serves windows of one runtime; a port to a worker is W3's (DEBTS).
`tools/test_dom_port_transfer.inc` is the proof, its one-window cases run
in a cluster member and in a standalone binding, with the scripted host's
port between frames and `/tests/pages/frames-port.html`; WPT's
webmessaging/ joins the runner, its frame pages excluded by name.

**As built (F.19): a frame's window is born with console and Intl.** A
window's realm is born with what the host gives every window, decided in
one place (`apps/yonder/scripts.c` `realm_birth`): the console, writing
where the page's lines go, and with the Modern Web surface ECMA-402's Intl
(INTL.md section 9.4; a classic page's frames have the console and no Intl, as
the page has). The page's realm takes it through the runtime's installers;
a frame's through its installation's `birth` (`dom/dom.h`), which
libdom's child setup installs with `os64_js_realm_install_output` and
`os64_js_realm_install_intl` before the binding, since the engine takes
those only in a realm that has evaluated nothing. So every realm a frame
has, the parser's, an inserted one, an about:blank one, and the new realm
after it navigates, finds a console and Intl of its own (`w.console !==
console`), whose group depth, counts and timers are the realm's own. A
birth the engine would refuse is BAD_ARGUMENT before anything is
consumed; an install's engine refusal fails the child as any setup
refusal does. A frame's birth keeps 4 to 8 KiB of script heap for the
console and about 350 KiB more for Intl, inside the child headroom. The proof:
`tools/test_dom_frame_birth.inc` (`--frame-birth`, with the engine sweep
over the stage and the birth), the scripted host's frame console cases,
and `/tests/pages/frames-console.html`. A worker is not born here.

**The `storage` event** is queued for other eligible documents sharing
the storage area; it is not a synchronous callback in the writing task.
Same-origin frames share the top-level context's sessionStorage, while
localStorage follows its origin key. Reuse the window's `yonder_storage_t`
provider and make changes visible coherently before the next reader,
including a synchronous same-origin cross-frame call in the same task.
The existing per-binding maps commit at settle points, so shared
in-process storage needs explicit synchronization, not just event firing.
No-op writes emit no event. The cross-window event half remains deferred.

**As built, F.21.21 and F.21.22 (F3.14): one storage for the page, and
the `storage` event.** Chrome 159 is the reference (the kit's
`f314_probe.html` and its capture `chrome_f314.txt`). ONE AREA: libdom
keeps one area per origin VALUE and kind on the cluster (libdom
storage.c § ONE AREA FOR THE PAGE),
and each window's `localStorage` and `sessionStorage` is a view of it,
an object of its own in its own realm. So every same-origin document of
the page reads another's write in the same task, both ways, with `length`
and `key(i)` agreeing and an iteration seeing a frame's write midway. The
key is the document's origin value (`d_document_origin`), so:
- a frame sandboxed with `allow-same-origin`, a born blank, a srcdoc
  frame and a `blob:` frame of the page's origin are views of the page's
  area;
- a cross-origin frame has areas of its own and never sees the page's
  keys, values or `length`;
- an opaque document is refused both areas, as F3.1 has it.

The quota is counted once for the page. `key(i)`'s order stays the map's,
insertion with a removal moving the last key into its place; Chrome's
order differed between captures and HTML leaves it to the browser.

THE PROVIDER stays the binding's: a call for the area goes through the
provider of the member making it (the first touch through the touching
view's binding, a commit through the settling or draining one), so no
provider outlives its binding. `dom.h` asks a host to give a cluster's
members providers that reach one store, and a member with none is
skipped. What is changed while no view's binding has a provider is the
map's alone until the first touch through a provider HANDS IT OVER as
changes (`hand_over`). A first touch while the provider is out on a loan
(a script run inside another member's commit) reads the map without
asking and asks at the next task's touch, as a failed load retries.

A WINDOW GONE: a view whose window has gone refuses with SecurityError at
once, in the task that removed its frame or replaced its document,
through `d_window_gone`, the predicate `closed` answers from (#963's
activity check alone let a removed frame's Storage answer until the
discard). The changes it made stay in the area's list, committed by
another member's settle or by its own binding's drain, so a frame removed
in the task it wrote in, the only writer, still reaches the store.

THE EVENT: a write that changes an area makes a record (key, old and new
values, the writer document's address), kept on the cluster in write
order across areas until the writer's task closes (`d_task_close` →
`d_storage_events_flush`). Then each window that hears it gets a task of
its own on its queue (`d_message_native`, which the host runs as any
posted message, `os64_dom_message_fire`). That task fires a trusted
StorageEvent at the window, not bubbling and not cancelable, whose
`storageArea` is that window's own Storage of the kind. A window hears
a write when it is another window of the page (never a worker, never the
writer), its window has not gone, and its document's origin is the
area's. That is asked again at the flush, and then only of a window that
listens for `storage` (a counted kind since, `D_EVENT_STORAGE`, so
`onstorage` counts). So:
- a listener added later in the writer's task hears it;
- a window removed in that task, or before its task runs, does not;
- a writer removed in its own task is still heard, with its address.

What sends nothing: setting a key's own value, removing an absent key,
and `clear()` of an empty area. `clear()` sends key, old and new values
all null.

A record is made only when some window could hear the write, so a page
with no other window of its origin allocates nothing for its events. A
record is made before the write changes anything, so one whose record
cannot be made throws QuotaExceededError and changes nothing. One task's
records hold at most twice the quota per area; a write past that has no
event, counted on the cluster as `storage_events_dropped` (DEBTS.md). A
task the flush cannot queue for a window is counted as
`storage_events_unqueued`, and the other windows still hear it. The host
tests read both counts; nothing prints them.

Where yonder departs from Chrome: Chrome queues at each write and yonder
at the task's close, so the event's place among other tasks the writer
queued at the listener may differ. Chrome's order there varied between
runs, as did the order among documents, which here is the cluster's.

STORAGEEVENT is an interface (event.c § STORAGEEVENT): its constructor
reads key, newValue, oldValue, storageArea and url in that order, with
defaults null, null, null, null and `""`, and throws a TypeError for a
`storageArea` that is not a Storage. `createEvent('StorageEvent')` makes
one with `initStorageEvent`, and a dispatched one is untrusted. Another
WINDOW (a popup) is not this slice: it sees the page's write only after
the page commits, and hears no event (DEBTS.md).

Cases:
- `tools/test_dom_frames_door.c`'s storage cases (`door_storage_share_cases`,
  per capture row: the same task both ways, local and session, the
  origins, the quota, the refusal, the only writer removed, the mixed
  providers, the mid-loan touch, forget, drain) and its storage event
  cases (`door_storage_event_cases`: who hears, every field, the order,
  the no-ops, the removals, the late listener, `onstorage`, the
  interface);
- `tools/test_dom_storage_events.inc` (part `storage-events`): no
  allocation across 1,000 writes with no peer, the cap, and an
  allocation sweep from the write to the event;
- the provider retirement part (`tools/test_dom_provider_retirement.inc`),
  whose two windows are one origin: the parent reads the departed
  child's owed write, and the child's drain commits the parent's clear
  of the area they share;
- the storage engine's own parts, unchanged.

Mutants: `tools/test_dom_storage_frames_mutants.py`. WPT: webstorage's
StorageEvent constructor and `initStorageEvent` pages, and createEvent's
StorageEvent aliases. QEMU page: `/tests/pages/frames-storage.html`,
served, reads 11/11 in yonder as in Chrome 159.

**As built (F.17).** The front door is `userland/libdom/include/dom/frames.h`, exported from `libdom.so` (`tools/test_dom_frames_exports.sh` holds the list), and a host uses it on a cluster made with the composed callback settings (`os64_dom_cluster_create_with_browser_jobs`, or another constructor built on `..._with_stream_callback_settings`). A ROOT: `os64_dom_create_in_realm_with_origin` for the top document's binding, then, before any author script runs in it, `os64_dom_context_create(cluster, NULL, binding, NULL, name, ...)`, which makes the context and its proxy and installs the proxy as the realm's globalThis in one call. A CHILD: `os64_dom_create_child_with_origin` for the frame's document, then `os64_dom_context_create(cluster, parent, child, iframe, name, ...)` with the iframe connected in the parent's active document and its `name` attribute as the name; the context holds the element with a node hold, is placed among its siblings at creation in the elements' shadow-including tree order (and not moved after: with no hook, a moved or removed frame keeps its record and its index until the host discards it, `frames.length` counts it meanwhile though its `contentWindow` reads null, and an element put back before the discard finds its old context; with a hook, F.7.16 below), and answers `contentWindow`, `contentDocument` and `frameElement`. A child may be made with script on the stack: the host's `os64_dom_frames_wanted` hook is asked by those two getters for a connected iframe with no context, and may make it then. A NAVIGATION: `os64_dom_frames_navigation_policy` once; a script's ask reaches the policy, `os64_dom_context_navigation_dispatch` takes the accepted request, the host loads the new document as a child binding, and `os64_dom_context_replace(context, generation, candidate, ...)` publishes it behind the same proxy, with the outgoing binding and every descendant departed (the host finishes each with `os64_dom_depart_finish`). A REMOVAL: `os64_dom_context_discard(context, generation, ...)` at the host's next safe point, which tombstones the subtree and releases its frame elements; a holder's departure finish and cluster teardown release them too. Replace, discard, a root's creation, navigation dispatch, the policy and the hook need the engine idle and refuse BUSY otherwise. `tools/test_dom_frames_door.c` drives every step through public headers alone (`tools/test_dom_host.sh --frames-door`).

**As built, F.7.16: with a hook, the window counts frames.** A host that makes a frame's context only when script touches it (yonder's, from F.7.4) sets the hook, and while a cluster has one, `window.length`, `frames[i]` and named access count what HTML counts: the iframes of the window's document tree, in tree order, whether a context holds them yet or not, from a list on the holder binding keyed on the document's placement stamp (`os64_html_iframe_placed`, which F.7.4 added: it moves only when a subtree holding an iframe is placed or removed) and made by a walk at the first read after it moved (`d_frame_list`, browsing_context.inc § The frames the window counts). An iframe in a shadow tree is not counted and not named, and its `contentWindow` still answers. Reading a frame that no context holds asks the hook, from `frames[i]`, from a name (an untouched frame is named by its `name` attribute as it reads then, a live one by its context's name, and the name index, F.7.11, counts the iframes offering a name beside the elements supplying it, since a frame comes first) and from a cross-origin reader's name; `length`, a has-check, a delete and a key listing ask nothing, but enumerating the window (`for (k in window)`, `Object.keys`) reads each listed index back for its enumerable bit, and that read asks for every frame no context holds (DEBTS.md, "enumerating the window's keys makes every untouched frame", gated on F.8). A frame the hook makes nothing for is REFUSED, remembered by a bit on the iframe's node (`D_BINDING_FRAME_REFUSED`) and not asked for again until the iframe is removed or moved; it is still counted, and reads null (DIVERGENCES.md, "A frame can be refused a window"). At a removal that takes a frame's iframe out of the holder's document, or a move within it (HTML runs an iframe's removing steps at every move), a consumer of the holder's listener marks the context `frame_removed`: its window reads closed, it is counted no more, its iframe holds no live context, and the iframe put back, in the same task or later, is a new frame; every frame inside it is removed with it (its window reads closed, its `parent` and `top` null, and no iframe of its document is offered to the hook). The consumer passes over a removal from a DocumentFragment that is no shadow root (a drained fragment's record: nothing in a fragment was connected) and a removed run of leaves, and otherwise costs a record the removed nodes plus each live frame's depth, never their product. Whether a record's parent is connected when it is read is no test, since libhtml tells a verb's records after all of its changes: `replaceChild(iframe, itsAncestor)` tells the iframe's removal with its old parent already detached. A frame is marked only when its iframe, as the record is read, lies under a node of the removed run, which it did before the verb or because the verb moved it, so a mark is always a removal: the run's nodes carry a bit (`D_BINDING_FRAME_RUN`) for the length of that one call while each live child's iframe climbs to meet it. While a refusal is outstanding the consumer also walks the removed content for refusal bits, and clears them by the same reasoning. A holder registers it at its first child context made while the cluster has a hook, at a hook set while it has children, or at its first refusal; the discard is still the host's at the end of the task. With no hook the readers count child contexts as before and nothing of the above runs, save three things: each reader asks whether frames are counted (one load of the hook), a context's `frame_removed` is read where its link is, and a watch registered while there was a hook stays registered and returns at once (unless a refusal made then is outstanding, whose bit it clears when the iframe is removed). The name index counts the frame kind only in a table built while the cluster had a hook, and a table built the other way is rebuilt at its next lookup, so with no hook a named walk stops at the second element as it did before F.7.16. Measured 2026-12-05 with `tools/frames_cost.sh`'s driver on one host CPU (ratios on this machine, medians of 9 interleaved trials). Beside no frame on/off is level with the base tree within the spread: `listset` (a list of 3000 items assigned by `innerHTML` over the last one) 1.06 against 1.01, `listempty` (the list assigned into an empty element, then emptied) 1.03 against 1.07, `churn` 1.09 against 1.09, `detached` (the list assigned and emptied in an element in no document) 1.05 against 1.04. Beside 40 live frames on/off reads `listset40` 1.54, `listempty40` 1.56, `churn40` 1.21, `churnk40` 1.29 and `detached40` 1.41; the base tree's driver has no hook and makes no frame, so most of that is the 40 children themselves, and the watch's share is what the same build with the watch compiled out measures in `on`: the watch costs `listset40` 21%, `listempty40` 16%, `churnk40` 11% and `detached40` 12%. That share is the live frames' climbs: libhtml tells a removal one node a record, so emptying a list of 3000 items is 3000 records, each climbing from 40 iframes, wherever the list is (a watch that passed over removals from a parent no longer connected cost `detached40` 2%, and missed a frame moved by a replace). Every other part of the table reads on/off level with the base tree, with the same clock reads. Cases: `tools/test_dom_frames_door.c`'s readers, under the name index's check build; the move cases take each verb shape whose records libhtml tells after its changes (`replaceChild` of the iframe's ancestor, `replaceWith`, `replaceChildren`, `append` and `insertBefore` of an iframe deep in a sibling, `replaceChild` of the iframe by itself, and its ancestor moved), with a live frame and with a refused one.

**As built, F.7.17: a later member joins with its borrowers.** A frame's document may join the page's cluster as a LATER member of its lifetime group with whatever borrows it standing: libhtml's `os64_html_group_check` refuses only a document already grouped, a charge past the group's limit and an epoch with fewer than two steps left, and libpage's `os64_page_state_group_check` refuses only a grouped state, a private owner, a second state of one document and a charge past the cap. Each borrower survives for its own reason, written beside the check (libhtml `core.c`): a parser keeps node pointers held by parser references, scratch blocks, the heap's input and offsets, none of which a join moves, and that holds inside a parser call as well as between two; a hold is a count on the node, and the units waiting for release move with the queues to the first member; a reader counts the document's own version, which a join leaves alone; a range keeps its nodes through its own document. A pin is the one borrower that keeps a number a join changes, and the add translates the joiner's numbers into the group's: with G the group's epoch, its pins and live blocks go to G+1, its retired blocks and node stamps to G+2, and the epoch to G+2, so its pins hold none of another member's retirements, see all of its own live blocks, and hold what it retired before the join. That retention is conservative (each joiner pin holds every block the joiner retired before the join, even one retired before that pin was taken; toward the rest of the group the joiner's pins behave like pins taken at the join when a parser asks whether it may grow a text in place, so while one stands an older member's parser moves each text node it grows once, and the old block is judged like any retirement, by the pins of the document holding the node and the widened pins of the rest, libhtml `core.c` § Pins and retirement; exact retention would rank the pin numbers). On libpage's side an ungrouped state has no value block marked shared, even when its document already shares an HTML group whose verbs move nodes between documents: `p_publish` marks a value only for a control whose node another document owns, and finds its record through `p_state_for_node`, which for an ungrouped state searches that state alone, so another document's node finds no record; migration, the other place a value is marked, needs a second state in the state's group to hold the node, since `tree_change` refuses a node no state of the group holds. So a state joins with its models and changes no block. yonder refuses no frame for a borrower, and its record says no such reason. The join costs, from the built `core.c` on one host CPU (medians, a ratio on this machine): 0.1 µs at 6 nodes, 8.2 µs at 1,004 and 143 µs at 10,004, allocating nothing; `tools/frames_cost.sh`'s parts read level with the base tree in both modes (the `off` column within 2% for every part, three interleaved trials). Cases: `tools/test_html_ownership.inc`'s later-borrowers cases (a parsing child with a pin, a hold, a retired block and a waiting unit joining behind a first member whose epoch is below the child's version and above it, each borrowed string reading true and the document parsing to the same tree as one never joined; a pin from before the join on a text grown after it; a join from the listener at each record of one parser call; a held node in a removed subtree; a reader; a range; the epoch's room; `os64_html_group_free` ending the program on a later member's standing pin), the random walk's join step, with a conservative oracle and every stamp held to the epoch, libpage's later member with a model (its borrowed value surviving a publish after the join, a shared value retired while the model lives) and its ungrouped state in an HTML group (another member's node moved under it by libhtml while its model stands, then the join: a value replaced after it freed, not retired, and the model reading the new one), and the scripted-page host's borrower case and its sweep refusing each allocation of an admission whose document a model and a hold borrow, the root retired after each with no fatal. Mutants: `tools/test_iframe_ownership_mutants.py` breaks each step of the translation and the three pin rules it stands on.

**As built, F.7.4 and F.7.6: a frame is born and departs in yonder.** With `frames = on`, every connected iframe of a Page's document (a sandboxed one included since F3.3b) has a child Page by the end of the pass that connected it, whether or not anything laid the page out: born (state P) with an about:blank document and state of its own and no host, the Page holding its iframe element (`yonder.c` § Frames). Births are found without a listener: libhtml keeps a count of the HTML iframes a document owns (`os64_html_iframe_count`) and a PLACEMENT STAMP (`os64_html_iframe_placed`) that rises only when a subtree holding one is linked into or unlinked from a tree of the document, walking a placed subtree only while the count is above zero; once a pass, after the last step that can run script, `frames_turn` compares each Page's stamp with the one its frames were last matched at and walks the document once only when it moved, so a page with no iframe pays one load a Page a pass and nothing allocates. libdom's window frame list is keyed on the same stamp. Script touching a frame first births it inside the host's hook, set with the root context (`scripts.c` `ensure_runtime`, so the root's runtime exists whenever it runs), which admits it (state L): the about:blank document and state join the root's cluster under today's library rule, and the frame gets a binding (no providers, its document's origin, which for about:blank is its parent's, the window's clocks), a realm and a context, whose host borrows the root's runtime and cluster, owns no `Kept` and never retires (`yonder_frame_t`). A refusal (state R) is remembered by libdom on the element and said once on the root's record: `frame: not admitted: the page has made 65 windows, its own among them, the limit (discarded ones count)`, `... the page's script memory has no room for another window` (libdom's admission asks the engine for 8 MiB of headroom, and a departed frame's realm keeps its memory until the page goes), or `... its window could not be made` (DIVERGENCES.md, "A frame can be refused a window"). With scripts off a Page never has a host. A frame goes when its element leaves the document (the walk no longer finds it) or its context reads removed (libdom marks a removed or moved frame at the removal, so script sees it at once); at the end of that pass its host and its frames' hosts are discarded and finished (a BUSY waits for a later pass), then the Page is freed, its document with it unless admission made it the cluster's, which keeps it until the page goes (DEBTS.md, "a frame that was touched keeps its window's slot"). A moved frame is born again. THE ROOT'S TEARDOWN is its `retire` (a frame also departs alone: when it goes, and, from C1b on, when a commit replaces the document it showed, whose own frames go with it), whose first step (`children_end`) discards and finishes every frame of the root before the root departs and the cluster drains: the holder's navigation, the window's close, a change of the scripts setting, a stream drop, a failed layout and a sticky outcome all reach it, and `page_clear` and `stream_drop` depart a root with frames before its frames go. Every caller of `retire` runs with the engine idle, so neither call answers BUSY there; a frame left unfinished is the drain's, counted (`yonder_scripts_frames_left`, a BUSY apart), which is what a budget's overrun inside a frame's function does, since it fails the runtime and neither call can then be made. `os64_dom_cluster_frames_removed` is the count that says whether any context was removed since a host last looked. **Still to come:** a frame is still the grey box (F.9 paints it); its `src` is loaded by PR C (C1b: a frame navigates at birth and when its `src` changes, its document its own address's origin, and a frame with a window keeps it across the commit, `yonder.c` § A frame's load; the `load` events are C3's); its turns are F.7.5's, below. Cases: `tools/test_yonder_scripts_host.sh`'s frames child cases (births by the parser, by script and by a timer, the touch, removal and the put-back, a touched frame gaining `sandbox` (it stays, its word read at its next navigation), going frames freed by a teardown before their settle, a frame in a frame, the holder navigating, scripts turned off, the close, a stream dropped, a root retired by its budget inside a frame's function, a borrower and every allocation of its admission refused in turn, the cap's 65th, 40 untouched frames' birth cost), libhtml's stamp cases at every verb and in the random walk, and `--frames-door`'s removal readers. QEMU pages: `/tests/pages/frames-birth.html` and `/tests/pages/frames-loop.html`.

**As built, F.7.5: a frame's turns.** A LIVE frame's timers, intervals, posted messages, its binding's own queued tasks (a port's message, a FileReader's read) and animation frames run in the window's loop (`yonder.c` § The rotation, F7B3_RULINGS.md). A PASS RUNS ONE TASK, as before frames, and with frames the realm that runs it rotates: the root and its LIVE frames in tree order (depth first), taken cyclically from the one after the realm that ran the last task, which the root's Page keeps by the frame Page's identity (`turn_last`, 0 for the root); the first with a task due runs it and nobody else runs one that pass (`realms_task`). A pass ends without a task only when no realm has one due: a realm whose work was due can run nothing (a frame whose due messages nobody hears is only rid of them), and its turn then hands the pass to the next in the order, each realm offered it at most once a pass (`realms_frames`). A turn that runs nothing runs no script, so the order is still the one taken before any script ran. A frame's turn is its queued task, by the root's rule (the first queued, `queued_task`; MODERN_WEB.md § The order of the queued tasks), so with the root and two frames all busy the tasks run root, frame 1, frame 2, root, and a frame with nothing due is passed over without spending a turn. The root's turn is the sequence it always ran: cleanup, a history event, the view's event on screen, then `ordinary_task`; its idle callback runs only in a pass where no realm ran a task. A page with no frame takes the root's turn without a look. The same function serves the page on screen (`script_turn`), the page arriving (`stream_task`) and the page waiting for its sheets (`coming_turn`), so a frame's timer that an inline script arms while the page streams fires before the stream ends. A frame is served while `yonder_frame_serves` says so (scripts.c): its host LIVE, its root host alive, its context active as admitted and not read removed, since a removed context reads active until its discard at the end of the pass. Its task is the root's in every account: the root's per-task records start again, the frame's storage settles after it, and the outcome is judged on the root (`judged`), so a throw is a FAILED line on the root's record under the frame's address, said once and counted, and an overrun or an exhausted heap retires the root, whose one door ends every frame first, safe because the frame's task has returned; no turn serves a DEAD frame after. A message posted to a frame waits on that frame's queue and runs in its turn; one posted to a removed frame never runs, and goes with the frame at its discard and finish. THE PASS'S CLOCK: the shown page's turn reads the clock where its first step needs it, and again after anything that ran script (a task, a history event's handler, a batch of callbacks), so nothing script queued is judged by a time from before it (`PassClock`, through the rotation, `ordinary_task`, `queued_task`, the idle check and the frame section's steps). The bell's question (`script_followup`) is asked after the paint at a time it reads itself, in a pass that ran script or painted, so what a callback or a history event's handler queued, and a timer that fell due during the paint, ring the bell at once; a pass that did neither asks nothing, though one that left work (a streamed answer's task after the pages' turns, `s_task_ran`; a hashchange a followed link owes a frame, a step a turn's cap leaves due, or the page's new address for the windows linked to it, `s_work_left`) rings once more whatever is owed. Host counts: an idle pass 5 reads and its script steps 3 (9 and 7 before), a pass with a task 9 and 7 (11 and 9 before). THE ANIMATION FRAMES: in an open frame of the display, after the root's callbacks, each LIVE frame's run in tree order, stamped with the display frame's time, one batch a display frame (`frames_animation_frames`); which frames are due is asked at a time read after the root's callbacks, so a frame's callback the root's asked for runs in the same display frame. That phase serves several realms in one pass, and a callback can remove a frame or navigate, so the frames are taken before any runs and each is checked before its turn (active, not removed, LIVE, its root the page on screen's host and alive); a frame Page freed since they were taken (`s_frames_freed`, which `page_child_free` counts) ends the phase. A navigation a callback asks waits for the phase's end like any task's ask, and `close()` does nothing. THE SLEEP AND THE BELL: the ticker is handed each served frame's next timer (`pictures_schedule`), never a removed frame's; the frame work's due takes the frames' asked animation frames (`animation_next`), so an idle frame keeps no display frame coming; and the bell rings again after a pass that ran while the root or a served frame has a task due (`scripts_owed_at`, a check of each frame's context and a compare, no clock), or after one that left work a turn had not seen, a page's or the linked windows' (`s_task_ran`, `s_work_left`; the rule is at the loop, in `main`). Nothing polls. What a frame's script does not get yet, each a DEBTS.md row and one DIVERGENCES.md entry: its idle callbacks, its Web Animations, CSS animation ticks and observers (F.9), its view and history events, and input (F.10, of which F.10.1 brings the pointer, the keys and the focus). What one task a pass costs (N busy frames make a round N+1 passes) is the DEBTS.md row "With frames, the loop runs one task a pass across all the page's realms", with the host's figures: an idle pass with 0, 1 and 40 idle LIVE frames reads the clock 5 times and allocates nothing in each, and takes 7.2, 7.7 and 17.2 µs. `tools/frames_cost.sh`'s `ctimer1` is `timer1`'s chain of 200 zero-delay timers armed in a frame's window and fired on the frame's binding, against the page's own with the switch off: on/off 1.52 where `timer1`'s is 1.10, with the same allocations and clock reads a round (ratios on one host CPU); where the difference goes is the DEBTS.md row "A timer in a frame costs more than one in the page". Cases: `tools/test_yonder_scripts_host.sh`'s frames turns cases (`YONDER_FRAMES_ONLY=turns` runs them alone): each source in a frame and its order beside the root's, round robin, starvation, a frame with no host, the sleep, messages to a live and a removed frame, the five animation-frame cases and the frees counter, an idle frame and the display, a frame's throw, overrun and exhausted heap, teardown with a frame's timer pending, the page arriving, and the followup's time (a task an animation frame's callback or a hashchange handler queues across a millisecond, a timer due during the paint). QEMU page: `/tests/pages/frames-turns.html`.

**As built, F.7.18 in part (PR C2b-1, #858): a frame's classic scripts run.** A frame's MEMBER host (C2a, #856) acts for the frame's document: its serial (the frame Page's, new at each commit), its `document.referrer` (`frame_referrer_now`), its encryption (the head's, an inheriting document's its parent's), its cookies through the root's door keyed by the member, so by the frame's own address, its user agent, and every provider the root gives its page's document given the frame's document as opaque, the binding's options and providers made by the same three functions as the root's (`binding_options`, `binding_presenters`, `binding_services`), less those of the page on screen alone (media, Media Source, audio decoding, full screen, history: DEBTS.md, the frame's providers row), so a frame's binding no longer has the "no providers" F.7.4 gave it. Its CSS animations provider answers for its frame's own timeline (F.8.1, `css_animations_of`): a CSS animation in a frame's document advances with the window's display frames and sends `animationend` in the frame's realm, shown or scrolled out of view (`tools/test_yonder_frames_motion.inc`, `frames_motion_events`). A runtime and a blob store are its root's (`runtime_of`, `blobs_of`), and its classic scripts run in its binding's realm (`run_item`). THE STOP: a frame's parser stops at a script by the root's rule with the settings the frame took from its page (`frame_stop`): scripts off, or a module or import map on a page without the Modern Web surface, resume at once; on a Modern page a frame's module and import map go to its member as a classic script does, in the frame's own module map since F.7.20 (below; C2b-1 passed them over with a MISSING line); a classic script goes to the frame's member, which decides as the root's host decides (`yonder_scripts_parser_stop`). A stop it takes leaves the load STOPPED (`FrameLoad.stopped`), fed nothing and passed over by the loads' turn; the end's own stop is marked `ending`. THE JOIN: a frame's first script admits it as script reading it would (`frame_join`), its parent first when that is a frame no script has touched, and makes the root's host and binding first when the root has none (`frame_root_host`, `stream_host_make` on an arriving page, `yonder_scripts_bind`), so a page with no script of its own and one scripted frame spends two windows (DEBTS.md, "a frame that was touched keeps its window's slot"). A frame refused a window says why once on the root's record and parses the rest of its document without scripts (`scriptless`), asking nothing again; a root whose runtime cannot be made at that first script retires and says so as a task's retire is said (`frame_bind_failed`). A parse stopped at a script whose member serves no more (its root retired, say) owes the loop's tasks nothing: the loads' turn takes it on, scriptless (`frame_stop_orphaned`), and a task that retires its realm rings that turn. A frame's `document.lastModified` is its own response's (`Page.frame_modified`). A frame's document asks as its frame's origin as bound, an about:blank one's the origin it inherited, for its `src` scripts, `fetch()`, `XMLHttpRequest` and `document.cookie`, whose address is then that of the document it inherits from (yonder.c `script_requester`, scripts.c `member_asks_as`); a page's own path is as it was. A frame's storage commit that a task left pending is the loop's, whichever realm's task wrote it: the member joins its root's list when a task touches its storage (scripts.c `storage_owed`, `storage_list` from the providers' identity, which libdom asks at a task's first touch of an area), every task's end settles the listed members, the root's storage due time and settle read the list, and a member leaves it when a settle finds nothing pending or it ends, so a page whose frames have nothing pending asks its own binding alone; Clear page storage forgets the frames' maps too. A page's arrival keeps whether it came encrypted (`stream_finish`), which an about:blank frame made after it inherits. THE FRAME'S TURN: in the rotation a frame whose parse waits at a script it can take now (`frame_stop_due`: the source in hand, a connected script ready, or the script run) runs a connected script first, one a turn, then the reactions and mutation records owed at the end tag of a script nothing has decided yet (`FrameLoad.undecided`: HTML's checkpoint before a script is prepared, whose callbacks may change it, take it out or replace the document), then the script the parse waits for, a task each, then resumes the parse as the parser carrying on, which the loads' turn feeds again, or which is done or over there (`frame_resume`); otherwise a ready script of its document's, then its queued task (`frame_queued_task`; the plan had it go through `ordinary_task` over the member, and it does not). The tasks are the root's in every account, as F.7.5's are: a throw is a FAILED line on the root's record under the frame's address. The pass's walks key a document's host on `frame_host` (`page_host`), which `scripts_for` and `page_of_host` use, since the page-tree cases make frame Pages with scripts of their own and no frame host. A member whose binding could not be finished, one an admission or a navigation refused or one a navigation replaced, waits for the root's retire on the root's orphan list, and a member's free releases every item. A frame's `document.write`, its `DOMContentLoaded` and readiness, its deferred scripts and a navigation's cancel of its script fetches are C2b-2's (the next paragraph). What a frame's script reads of its geometry is F.9.5.1's (§ As built, F.9.5.1). The cost: an idle pass walks every frame in the rotation (`realms_frames` from `script_turn`, F.7.5's walk), and C2b-1 adds a compare a frame (`frame_stop_due`) and, for an admitted frame, the member's ready check (`yonder_scripts_pending`, a call and three loads); on the host (ASan build, a ratio on that machine) an idle pass with 64 admitted idle frames reads the clock 5 times, allocates nothing and takes 29.5 µs, against 8.2 µs with one and 9.2 with none, and the bell's question over 64 idle frames 5.8 µs. A page with no frame, and `frames = off`, run as before. Cases: `tools/test_yonder_scripts_host.sh`'s frame script cases (`YONDER_FRAMES_ONLY=scripts` runs them alone): an inline script at its place in the frame's realm, a connected script before the parse goes on, a blocking `src` asked at the frame's address with the parse waiting and the load, bytes still in its mail, taking no step, a cross-origin frame's message and its refused read of the parent's document, a throw on the root's record, the windows run out (the refusal said once more), scripts off, the navigation's start in both orders (the abort's since F3.15), a second run returning the heap, a frame freed holding a failed script it has not reported (a frame's modules and import maps are F.7.20's cases, `YONDER_FRAMES_ONLY=modules`), the root retired with every slot stopped at a script and a frame queued, a frame removed while stopped at a script, a frame's first script on a root shown with no host, a navigation refused its window with the candidate's finish refused too, a navigation whose old binding's finish is refused, the root's runtime refused at a frame's first script, and a frame's `document.lastModified` and `document.referrer`. Mutants: `tools/test_yonder_frame_scripts_mutants.py`. QEMU page: `/tests/pages/frames-scripts.html`, served on two ports.

**As built, F.7.18 (PR C2b-2, #860): a frame's document is parsed as a page's is, and asks as its origin.** THE WRITE: a frame's `document.write` from the script its parse is stopped at goes into the parser building the frame's document, at its insertion point (yonder.c `script_write`, `frame_parser_of`, a look at each of the FRAMES_AT_ONCE slots), and the written script runs as one of the frame's; what decides a write is the insertion point, which only the script the parse is stopped at holds while it runs (`s->writing`, set by `yonder_scripts_run_blocking`), so any other write, a timer's during the parse or after it, throws InvalidStateError, as a page's does. THE PARSE'S END: when a frame's document is parsed, to its end or as far as a stopped load read (`frame_parse_over`), its load's order begins (LOAD_ORDER.md, `Page.load_order`), and it is owed `DOMContentLoaded` (`Page.frame_events_owed`'s `FRAME_OWES_DOM_LOADED`). In the rotation a frame owing it runs what that order says comes first, a task a turn, the readiness's move to "interactive" and its `readystatechange` among them, then dispatches `DOMContentLoaded` at its document as a task of its own (`frame_loaded_task`, `yonder_frame_dispatch_fire`), with the member's timing marks. A member made after the parse starts "interactive" (`frame_document_of` gives `parsed`) and is owed none. Its `load` follows, which moves it to "complete" (F.7.8 as built). The page's own `DOMContentLoaded` waits for no frame's. THE NAVIGATION'S START: C2b-2 stopped the shown document's script fetches there (a supersede); F3.15 (A) replaced that with the abort HTML and Chrome make (§ A frame's navigation aborts its document). The navigation's kind is judged before the load in hand is touched: a `javascript:` address loads nothing and so ends nothing, and the parse goes on. THE ORIGIN TABLE: a frame's `fetch()` and `XMLHttpRequest` go out as its document's origin (C2b-1's `script_requester`), so a cross-origin frame's request to its page's own origin is a cross-origin request carrying the frame's `Origin` and judged by CORS, and a same-origin frame's is a same-origin request. Storage and cookies are per origin and address: a same-origin frame's `localStorage` is its page's, a cross-origin frame's its own origin's, and a frame's `document.cookie` its own address's. The cost: an idle pass's walk gains one compare a frame (`frame_owed_due` reads the owed word before anything else); the parse's end reads the clock once. A page with no frame, and `frames = off`, run as before. Cases (`YONDER_FRAMES_ONLY=scripts`): the write during a frame's parse and its script, the write going into the writer's document alone while its page still arrives and while another, cross-origin frame parses, a timer's write refused, `DOMContentLoaded` waiting for a deferred script whose source is out and then `readystatechange` and `DOMContentLoaded` reading "interactive", what runs between the parse's end and the load (LOAD_ORDER.md § 5), the page's `DOMContentLoaded` beside a frame on the arriving path, a frame admitted after its parse, and one admitted while a text body's first bytes are awaited, the navigation's start over fetching scripts and over a parse stopped at one, a navigated document and the blank one that replaced it hearing no `DOMContentLoaded` the first was owed, a `javascript:` address set mid-parse leaving the parse to end, a cross-origin frame's `fetch()` of its page's origin refused and allowed by CORS with its `Origin`, its `XMLHttpRequest` refused and a same-origin frame's read, and storage and cookies per origin. Mutants: `tools/test_yonder_frame_scripts_mutants.py`, C2b-1's refusals replaced by C2b-2's rules. QEMU page: `/tests/pages/frames-scripts.html`, whose frames now also write during their parse, hear their `DOMContentLoaded`, keep and read storage, and fetch across origins.

**As built, F.7.8 (PR C3a): a frame's load, and the parent's wait for it.** THE EVENTS: what a frame's turn owes is one word of bits (`Page.frame_events_owed`, `FRAME_OWES_*`): its `DOMContentLoaded` (F.7.18's), its LOAD STEP, and its iframe's `load`. The step is owed when its parse is over (`frame_parse_over`, a frame with no member too, the iframes its document holds born first, `frames_follow`, and the sheets it names gathered and sent for, `frame_gather`, since a small document is parsed whole before the frames' subresources step runs: everything its load waits for is known before the step is judged) or when a blank or media document is committed by a navigation, and runs once its `DOMContentLoaded` has been dispatched, its sheets are in or their wait has run out (`frame_sheets_coming`, whatever their media: a `media=print` sheet holds the load and not the layout, so the loop's schedule offers the wait's end for the load itself while the sheets are all that holds it, past or not, `frame_load_waits_on_sheets`, one compare a Page while its load step is not owed: whether the wait is over is the judge's alone, and a judge at or after the deadline never answers "held", so a past deadline is offered only until the pass it wakes; a sheet never asked for holds nothing; `frame_load_ready` lists what a frame's load waits for, and its pictures and an `async` script still out do not hold it), and no frame of its own is loading (`frame_load_ready`): it dispatches `load` at its window, which moves its readiness to "complete" and fires `readystatechange` (`frame_load_task`, with its timing marks), and a member made later starts "complete" (`yonder_frame_document_t.loaded`). Then its iframe hears `load` as a task of the PARENT's realm (`frame_element_load_task`, the root's host or the parent frame's member, `page_realm`), so the order across the tree is the child's window, its iframe, then the parent's own window. A refused or failed navigation (bounds, framing, mixed content, the network, a body no page is made of) owes the iframe's `load` alone (`frame_fails`): `load` for every outcome, never `error`. An iframe with no `src`, or `about:blank`, hears one `load`, at its insertion since F3.5 (§ The born blank's load), and its blank document reads "complete"; one with a `src` hears none for the blank it starts with. A `javascript:` address, at the birth or set later, runs in the frame's document, and which `load` follows is § A frame's javascript: address's. A document's own (its `DOMContentLoaded` and its window's load, `FRAME_OWES_DOCUMENT`) go with it at a navigation or a commit; an iframe load owed for a load that has finished does not. What is owed is owed once per event: the iframe's loads are a count (`Page.frame_element_loads`), since a refusal can land before the last load's is heard, and the window's load is owed for a blank or media commit only when the commit happened (`frame_blank` says), a failed one owing the iframe's `load` as a failure does. THE COUNT: every Page counts the frames it holds whose load it waits for (`frames_loading`); a frame joins at birth or at a navigation made before its parent's `load` has begun (`frame_count_join`; a frame queued behind the loads' limit is one), with a host or none, and one born after never does. The count goes with the frames when a Page moves (`page_children_move`): frames made while a page streams are counted on the stream's Page and arrive with it. A frame leaves by `frame_count_leave` ALONE: its iframe's `load` (unless it is loading again: a handler of its window's load that sets its address keeps the parent waiting for that load), its departure (`frames_going`, `page_child_free`, which covers its parent's departure), its parent's wait running out, and the end of every wait in a page that departed (`frames_wait_end`). THE ROOT: with no frame still loading, the root's `load` stays inline at its arrival, exactly as before (`page_load_fire`, also frames off); otherwise its wait begins there, and once the count is zero and no script of the page holds it either (LOAD_ORDER.md) its turn fires it (`page_load_due`, `page_load_turn`), so a script or a frame that the last iframe's `load` listener adds holds it too, as in Chrome. THE BOUND: a Page's wait ends `FRAMES_WAIT_MS` (10 s) after its own conditions are met (`frames_wait_begin`: a root shown, a frame's parse over), one clock value taken then; each frame the wait holds carries `FRAME_HOLDS_WAIT`, and the deadline is compared in that frame's turn with the pass's own time, so no pass reads the clock more; the loop's schedule offers the deadline beside each Page's timers, one compare a Page in the walk the schedule already makes (`pictures_schedule`), so the loop comes round at it when nothing else does. The deadline exists only while the wait is on: `frames_wait_set` is the deadline the Page's conditions set, `frames_wait_due` holds it while the count is above zero, and the count reaching zero, the load step, a commit and a departed root's end of its waits (`frames_wait_end`) clear it, so no past deadline is left to wake the loop. At the deadline every frame the wait holds leaves the count at once (`frames_wait_run_out`), marked as having held it, the parent's `load` fires, and a late frame still fires its own and its iframe's (DIVERGENCES.md). THE COUNT IS THE TREE'S: a frame's load state is kept for every frame of a frames-on tree, a host or none (frames met before the page's first script, a page whose only scripts are handler attributes, a page with scripts off), and a host made later finds it true. A step nobody hears is bookkeeping: with no live host at the root (never made, freed, or retired), the steps run in the frames' turn (`frames_unheard_turn`, through `frame_owed_task`, which runs no script then) while the root's mark is up (`Page.frames_owed`: put up when something is owed or waited for in such a tree, and for every unheard root when a host goes, `s_frames_hosts_moved`), and the mark comes down when nothing is owed and no wait is on; such a root's `load` makes the page loaded at once. A count reaching zero makes somebody look again, whether or not a script ran: in a heard tree the pass's close rings for the turn that judges the Page's own step (`s_frames_look`), in an unheard one the root's mark does. THE RECORD: a `frames` line in every write of the record and in a reading taken by hand (`diag_frames`, called by `diag_observe`; the departure's is taken by `page_clear` before the frames go): how many frames are loaded, refused or failed, and still loading, and whether the page's load stopped waiting, for how many and which. RE-ENTRANCY: each step changes what it changes before its dispatch, and a frame a handler removes is freed only at the end of the pass, its iframe hearing nothing once it has left the document. The cost: an idle pass asks a frame owed nothing one compare, as before (the F.7.5 row); the steps run only while owed, and a step nobody hears runs no task (an iframe's `load` at a root with no `load` listener, `yonder_scripts_listens`, included), so the turn takes the frame's next step or passes on, as `realms_task` hands a pass on; the frames' turn asks each root one compare for its mark, and while a mark is up it costs one walk of the tree and one clock read a pass. A frame's `load` does not wait for its pictures, as the root's does not (DOM_D7.md § Booked). Cases (`YONDER_FRAMES_ONLY=scripts`, `frames_load_event_cases`): the root's inline load before its first task, frames on and off; the order, nested; a frame made while the page streams; a loaded frame sent to about:blank; about:blank and no `src`; a refused and a failed frame; a frame born once the page's load is owed, uncounted; the bound to the millisecond, its record line and the late frame, a frame born while the wait is on, and the wait running out on a frame whose deferred script is out; each exit (departure, as the frame is marked going; the parent's departure; a queued frame; the load); the departure write's frames line; the re-entrant handlers (removal in each, a navigation in the frame's own load and in the page's, a frame added in an iframe's load); a frame's load waiting for its sheet, and for its sheets' deadline; an idle pass with loaded frames against a frameless one; an iframe's load the root cannot hear taking no turn; an iframe above the page's first script met before the rest of the page, a `<body onload>` page with no script element, and a frame whose first script comes after its own iframe; a scriptless frame parsed whole holding an iframe, and an iframe a frame's script writes at the end of its parse; two iframe loads owed before the first is heard; `javascript:` at the birth and set later; a frame parent's wait run out with its `DOMContentLoaded` held, and a departed page's waits ended; a count reaching zero by a step that ran no script, three levels deep; frames on with scripts off (the record says loaded, and an idle pass after the bound asks no wake and no clock read more than a frameless page's); the page's host freed and retired while its wait is on; the tripwires after each (the count is true, and a deadline is held only while its wait is on and is not past). Mutants: `tools/test_yonder_frame_scripts_mutants.py`. QEMU pages: `/tests/pages/frames-scripts.html` gains the loads, and `/tests/pages/frames-load.html` has a nested, a scriptless wrapper's, a refused, a failed, a self-removing and a slow frame; `/tests/pages/frames-load-early.html`, opened as `frames-load-early.html?rate=1500`, has its frames met, and one loaded, before its script has arrived.

**As built, F.7.22 (PR C3b): a frame's navigations.** THE POLICY: with frames on, the root host sets the cluster's navigation policy with its root context (scripts.c § The navigation policy, `os64_dom_frames_navigation_policy`), so libdom's requests (dom/frames.h § NAVIGATION: every ask to navigate a context but a parentless document's of itself) are judged rather than refused whole. The rule is HTML's "familiar with": a source may navigate its own context, and any target that is, or has above it, a document of the source's origin (a source that is itself above the target is such a document), so a parent of any origin may navigate its child, and a frame its sibling when the two share an origin or the sibling's parent is of the frame's. A frame of another origin than the top page navigates it only with the person's transient activation (Chromium's and Firefox's rule beside HTML's), which the snapshot carries from the source (`yonder_scripts_activation_transient`, the same 5 s window as `yonder_scripts_activation_consume`, read without using it up). ACTIVATION IS A DOCUMENT'S, never the frame slot's: a member holds it by three routes, and none hands an old document's to a new one. The input's own dispatch door notes it on the member that hears it (§ F.10.1, `activation_note`), and a member is made for one document; a press in a frame notes it on the host of each ancestor's document there now (`frames_touch`, HTML's activation notification); and the frame Page keeps when a person's input last reached it (`touched_us`), which a host made later for that document is born with (`frame_join`), and which a commit of another document ends (`frame_commit`), so a touch on a frame still loading, or on a scriptless one whose `src` its parent then changes, is not the new document's, while a touch after its commit and before its first script is. The root's activation is its host's, and each of the root's documents has a host of its own. The snapshot's `target_loaded` is the target Page's `loaded`, so libdom makes a navigation of a document not yet completely loaded, asked with no activation, a replacement. A refusal is libdom's SecurityError at the call and one FAILED `navigation` line on the root's record a kind (the asking document's window gone, or the target's, both the snapshot's; not familiar; the top without activation), counted, never one a call. WHEN: an accepted ask puts up the root host's mark (`yonder_scripts_navigations_owed`) and nothing more; the frames' turn, after the asking task has ended, takes the asks while the mark is up (`frames_navigations`). A REQUEST OUTLIVES ITS SOURCE (dom/frames.h § NAVIGATION, #867's third review): the policy judges the source at the ask and at no later point, and the snapshot records the source's address and origin there (`navigation_source`), so the request is performed from them whatever becomes of the source before its turn: removed (as Firefox 161 performs it), emptied or sent elsewhere by its parent's `src`, replaced even by a document of another origin, or navigated by its own ask in the same task. libdom hands the take the request naming its target alone, so nothing at the take reads the source's window, and the document that replaced it lends the request nothing. Only the target voids a request: a later ask of it, or its departure (a child target goes with a source that empties itself). The root's request, which may replace the page and its tree, is taken before the frames' walk and performed after it; the frames' are walked, each Page's frames before the Page, taken (`yonder_scripts_navigation_take`, which checks the policy's generation and the target's again) and performed one at a time, the walk starting again after each perform, until a walk performs nothing. A request the take drops, its target's document having moved on, is one counted line a kind on the record ("dropped at its turn"), so a lost ask is seen; it and the snapshot's two refusals are defences nothing reaches today, and the comment at each says what does not reach it and what would (scripts.c, `yonder_scripts_navigation_take`, `navigation_snapshot`). A source whose address does not fit the record is refused with a line of its own. FOR ONE CONTEXT ONE NAVIGATION WAITS, THE LAST ASKED, WHICHEVER DOOR IT CAME THROUGH. A navigation of a context waits between its ask and its perform at three doors: the context's request (another document's ask, or any ask of a frame's own), a root's own ask in its binding's queue (its `location`, link, form and history calls, taken after its task by `asks_perform`), and a frame's `src` mark, followed by the frames' turn. Each ask lets go of what waits at the other doors, so nothing compares ages at the perform: a context holds one request, so a second ask replaces the first; an accepted request lets go of the root's own ask and unmarks the frame's `src` (libdom, `context_navigate`); a root's own ask lets go of the context's request (`d_navigate`); and the frames' turn, following a `src` mark, lets go of the frame's request (`frames_follow`, `os64_dom_context_navigation_cancel`), which by then was asked before the set, since an ask after it would have cleared the mark. HTML starts each navigation at its ask and the start aborts the one under way, and an ask replaced is not given back when the one that replaced it is later refused or goes stale, as HTML restarts no aborted navigation. Navigations performed at their ask (a person's, a page's refresh, a pointer's link when no script asked) are no door, and let go of nothing: one can meet a request still waiting only when that request was asked earlier in the same pass, and then the request, the older ask, is performed after it and wins (DEBTS.md); for the link a click follows this is the rule the root's own queue already keeps, a script's ask in the click winning over the link. A frame asking the top page to navigate finishes its task before the turn takes it to the root's own door. THE DOOR is `page_navigate(Page *p, const char *url, const PageAsk *ask)`: a Page and an absolute address, asked from `ask->from` and `ask->origin` (the asking document's address and origin as its ask recorded them; a NULL `from`, the target's parent for a frame and the target itself for a root, as they are now), `by_person` (a root's request carries it, and a frame's load, F.10.3), `replace` (libdom's decision) and `replace_asked` (`replace()` itself); `ask` may be NULL for a frame, never for a root. It carries a GET, or the request a form made (`ask->request`: a method, a body and its type; F.10.3). It judges nothing about who may ask: that was decided at the ask. A frame's navigation whose address differs from its document's only in its fragment is a FRAGMENT NAVIGATION (`frame_fragment_go`): no request, no load (one in hand goes on), its binding told first (`yonder_frame_fragment`), then its address moves, a `hashchange` is owed as a task of the frame's (`FRAME_OWES_HASHCHANGE`, its events on `Page.events`, let go at a commit and never holding a `load`), and its view scrolls to the fragment, an empty one being the top, now or at its next layout (`Page.frame_fragment_owed`). A frame's own fragment navigation moves after its task, not inside the setter (DEBTS.md, tracker row F.7.23). Any other is its load (`frame_navigate_to`, `frame_navigate` being the parent's `src`), its request's Referer and initiator the SOURCE's address and origin rather than the parent's; what the request named, judged from the asker's address and referrer policy as they were at the ask, is the document's `document.referrer`, kept at its commit (`Page.frame_referrer`). A frame's `reload()` is a load of its own address. `replace()` and `assign()` are the same in a frame, which adds no history (DIVERGENCES.md; DEBTS.md, "Back does not step a frame's navigation"); at the top page they stay apart. A `javascript:` address a script sends a frame to runs in the frame's document, and the frame's load and parse go on until a string it leaves is committed (§ A frame's javascript: address). A root's navigation is `page_go_url`, the root's own navigations' branch (`navigation_perform`) taken out whole, from the asking document's address and with its origin as the request's initiator, handed down and never rebuilt from the address (`start_trip_as`, `trip_send`: an about:blank frame's origin is its parent's), and a fragment navigation of the page from a frame obeys its `replace()`; `page_navigation_replaces` now asks the asker's transient activation, so a click's navigation while the page's `load` waits for its frames pushes an entry (C3a's DEBTS row, paid). THE COST: an ask to navigate a context is two walks of the Pages, for its target's `loaded` (`navigation_loaded`) and for its source's address and origin (`navigation_source`, with a copy of that address), walks of the root's frame list for the source's and the target's hosts (`host_of_binding`, twice in the snapshot and once for the source and once for each of the target's ancestors in the verdict, so about the target's depth times the frames), and, when the source has had input, a clock read; an accepted one adds a store; a take judges nothing again; the frames' turn asks each root one compare for its mark, and a pass with nothing asked walks nothing, reads no clock and allocates nothing (`s_frames_nav_walks`, the counting case). OUT OF C3b: a link's or a form's `target=` naming a frame (DEBTS.md), and a link followed or a form sent in a frame, which is F.10.3's, as built, through the door above. A frame that navigates itself at every load does so forever, the page's own turn running between its loads (DEBTS.md, trigger F.8); an `about:blank` a frame is sent to by another document takes its parent's origin (DEBTS.md). The incumbent stands as libdom gives it (the source is the incumbent settings' binding, the URL resolved against the entry's base); WPT's `html/browsers/browsing-the-web/navigating-across-documents/source`, fetched and run, passes none of its five pages, because the WPT runner loads no frame (DEBTS.md, which names them). Cases (`YONDER_FRAMES_ONLY=nav`, also in `=scripts` and the whole run: `frames_navigation_cases`, `frames_navigation_fairness_cases`, `frames_navigation_asker_cases`, `frames_navigation_review_cases`): a removed asker's ask of the page performed from its address and origin, whether it removed itself or its parent did; a frame's `replace()` of the page's fragment pushing no entry and its assignment one; an about:blank frame sending the page from the origin it inherited; an empty fragment scrolling a frame to its top, laid out or waiting for its layout; activation refused across a commit (a click on a scriptless frame whose `src` then changes, a touch on a loading frame) and kept for a touch after the commit; the page's new document with none; an activation older than five seconds, and the page's activated while the frame's is not, both refused; eight ways a frame of another origin asks the page (`top.location`, its `href` and `replace`, `parent`, `window.top`, a borrowed `replace`, the borrowed `href` setter, `Reflect.apply`), each refused with the frame as the source; frames three deep, allowed by a document two above the target, and found as the source of their asks; a chain of asks that empty frames as the walk goes, the last still performed; a frame's ask and the page's in one task, the frame before and after the asker in the tree; an asker that asks the page and empties itself, and one that asks its sibling and empties itself, both still sent from its address; a request outliving its source (`frames_navigation_source_cases`): the page, a sibling and a parent each asked by a source that is then removed, emptied by its `src`, sent elsewhere by its `src`, or replaced by a document of an opaque origin, each still sent from the source's address and origin, and a child that goes with its asker, removed or emptied, never sent; `javascript:` with a load in hand; a commit letting an owed `hashchange` go; the counting case; the page navigating its frame, nothing done in the call and the turn doing it in one walk with the page's Referer and initiator; two asks in a task, the last performed; `replace()` in a frame; a parent navigating a frame of another origin; a frame of another origin refused its sibling, a SecurityError said once, then a loop of three asks one line counted four; a frame of the page's origin navigating that frame's sibling of another origin, its own address the Referer and kept for `document.referrer`; the top refused without activation; a fragment in a frame (its `hashchange`, no load); a frame's reload; `javascript:`; a frame sending its sibling of its origin on, the sibling's new document reading the frame's address as `document.referrer`; a click in the frame of another origin, its task ending before the page navigates from its origin; a frame reloading at every load with the page's turn running between its loads; a frame of the page's origin navigating the page before it has loaded, replacing its entry; a click's navigation pushing and a script's replacing while the page's `load` waits for a frame; the last ask through any door, a frame's function asking the page and then the page asking for itself, the other order (nothing starting after the task), and a frame's `src` and `location` set in one task, each order (the `src` unmarked at the request's ask). Mutants: `tools/test_yonder_frame_scripts_mutants.py`. QEMU page: `/tests/pages/frames-nav.html` (with `frames-nav-child.html`, served on two ports).

**As built, F.7.20 (PR C2c): a frame's modules and import maps run in its own realm.** THE MAP: every document has a module map of its own (modules.h), which is its realm's loader and compiles in that realm: the root's in the runtime's primary realm, made with its runtime; a member's in its binding's realm, made at `member_bound` when the Modern Web surface is on. It is made there and not at the first module because libjs lets a realm be given its loader only before it has evaluated script, so a map made later could never serve an `import()` made after the frame's first classic script. A module's task opens in its member's realm (`run_module`). The same URL in a parent and a frame is two modules, each fetched and compiled once in its realm, and the bytecode cache serves a blob either realm kept to the other, in both orders. THE REQUEST: a frame's module is fetched through its member's request path, so in cors mode as its document's origin (a cross-origin module's request carries the frame's `Origin`, and one without the server's allow is refused as the root's is), with same-origin credentials and the frame document's address as its referrer (HTML's is the importer's, root and frame alike: DEBTS.md). THE IMPORT MAP: a frame's import map merges into its own map: the parent's never applies to the frame, nor the frame's to the parent. A frame function the parent calls imports in the function's realm, through the frame's map; code the parent hands a frame's `eval` imports as the parent, an eval's code keeping its caller's active script (ECMA-262 PerformEval). THE LIFETIME: `member_end` ends the map (its fetches cancelled, the map refusing from then on, no call into the engine, since it may run with script on the stack); `frame_step` drops it once the binding is finished (its handles let go, the realm's loader released, the page's totals given back its count and bytes); the root's retire drops every member's map, an orphan's too, before the engine goes (`children_end`); `member_free` drops whatever is left. A removed frame's promise jobs run after it departs (§ A retired realm), so a frame module's top-level `await` resumes, as Chrome 159's does, and its late throw surfaces nowhere the page can see, while the parent's own `await` goes on. An `import()` reached through a frame function the parent kept past the removal returns its promise, fetches nothing and rejects it with a TypeError, as Firefox 161 does: the load's job runs, and libjs's module normaliser refuses a retired realm before the loader is asked. A parent navigating with a frame's graph half fetched takes the whole tree's fetches with it, and nothing of the old graph lands in the next page. THE RECORD: the page's compiles are one `modules compiled` line, its frames' counted in with an `of them N in frames` tail. The caps (2048 modules, 48 MiB of source) are the page's, counted on the root HOST's `yonder_modules_page_t` (never on a Page, which is struct-copied between roles), a module past either refused before its slot or its source is stored, all of them on one counted line, `FAILED modules: refused past the page's caps (...)`: a FAILED line, since a page that far along has filled the room plain lines share. A refused module, and an importer that fails because its import was refused, gets no line of its own from the map. When it is a module script's entry, its element still hears `error` and has the one line any failed module script has, its element's. THE COST: an idle pass asks each admitted frame's map whether it owes anything (`yonder_modules_owed`, a call and three loads, since the map keeps a count of its PENDING modules at every state write), and a settle with nothing pending walks nothing. A frame module's failed fetch or wrong type is a FAILED `script <url>` line on the root's record, as a frame's classic script's is, and `error` at its element; a syntax or evaluation error is the frame window's `error`, and the parent hears nothing. keep_pages keeps no frame module (DEBTS.md, a frame's sheets and pictures on no record). The two MISSING lines a frame's module and import map used to give are gone; with frames off, and on a page without the surface, nothing changed (the non-modern MISSING lines stay). Proved by the scripted host's module cases (`YONDER_FRAMES_ONLY=modules`, `tools/test_yonder_frames_modules.inc`), the `mod-*` mutants in `tools/test_yonder_frame_scripts_mutants.py`, and `tools/pages/frames-modules.html`, a game made of modules in a cross-origin frame. DEBTS.md also names: a dynamic `import()` holds the window's thread, a frame's as the root's; a frame's `modulepreload` is not preloaded.

**As built, F.12.1 to F.12.3 (F3.2b): a frame shows its `srcdoc`.** THE DECISION (HTML's "process the iframe attributes"): an iframe with a `srcdoc` navigates to a document of its bytes, whatever its `src` says; libhtml's NAVIGATE MARK (`os64_html_iframe_navigate_marked`, renamed from the src mark) is raised by any set of `srcdoc`, the value it has included, by its removal, and by a `src` set or removed only while the element has no `srcdoc`, so a `src` change under a `srcdoc` navigates nothing and a removed `srcdoc` falls back to `src`, or to about:blank. libhtml's INSERTION FACT counts a `srcdoc` present at insertion as an address (WINDOW_KEPT.md rule 1), so a srcdoc frame touched before its document arrives keeps its born window, as Chrome 159 does, under a parent of an opaque origin too (a file: page's): the srcdoc arrival is of the origin the born window was bound with, the cluster's token for it (scripts.c `keep_origin`). THE LOAD: `frame_navigate_to` copies the attribute's bytes into the FrameLoad when the navigation is asked (a later change cannot reach this load), the load reads them from memory with no trip, its step spending no turn of the frames' loads (every running srcdoc load steps in a turn beside one fetched frame's: `frames_load_turn`, so a page of many srcdoc frames is not held a pass for each before its `load`), and the parser is told it reads an IFRAME SRCDOC DOCUMENT (`os64_html_options_t.srcdoc`: no quirks mode whatever the doctype says, no missing-doctype error). The document is at about:srcdoc and INHERITS: its origin is its parent's, its fallback base its parent's document base (F.12.4's path), its cookies of its parent's address (a kept one keeps the member's requester: `yonder_frame_renew`'s `inherits`), and its `document.referrer` its parent's address judged against about:srcdoc under the parent's referrer policy, as another origin and, from https, a downgrade: by the default an http parent's origin alone and nothing of an https one (`frame_referrer`, shared by the commit and the keep). libway answers any about:srcdoc address, by `src` or a script's `location`, query and fragment kept, as `WAY_FRAME_SRCDOC` before its recursion test (an ancestor at about:srcdoc is no recursion): the same inheriting document with no bytes. The about:blank a frame is born with reads `readyState` "complete" whatever load is queued behind it, a srcdoc one or a fetched one (`frame_document_of`'s `loaded`), as Chrome 159's initial about:blank does. `Page.frame_srcdoc` records that the document shown came from a srcdoc navigation, and a reload of it reads the iframe's `srcdoc` again while it has one (DEBTS.md names where that differs from HTML). The proof: `tools/test_html_dom_host.sh --iframe-count --arrival` (the mark, the insertion fact, the parse), `tools/test_frame_policy_host.sh` (about:srcdoc), `YONDER_FRAMES_ONLY=srcdoc tools/test_yonder_scripts_host.sh` (`tools/test_yonder_frames_srcdoc.inc`), their mutants (`tools/test_html_iframe_mutants.py`, `tools/test_frame_policy_mutants.py`, `tools/test_yonder_frame_scripts_mutants.py`), and `tools/pages/frames-srcdoc.html` read by eye. Kept differences: a frame's navigation adds no session entry (DEBTS.md, a frame's Back), a link inside a frame (F.10.3), and a srcdoc frame's `sandbox` (F.13, as built in F3.3b under § Sandbox).
**As built, F.12.6 (F3.2c): an about:blank a script asks a frame for is the asker's document.** THE RULE (DEBTS.md's row on a frame another document sends to about:blank, paid): a frame a script sends to about:blank by its `location` (itself, its parent, a sibling or an ancestor: `frame_navigate_to` given an address and an asker) commits a NEW document in a NEW window, whatever it showed, its born about:blank included, after the asking task (`frame_blank` with the ask), as Chrome 159 does (frames-f3 kit `chrome_f32_c.txt`, `chrome_f32_c2.txt` captures 1 to 10). That document is the asker's: of its origin as the asker's binding was made with, an opaque one the same identity, so a data: page reaches the blank it asked for (`navigation_source` records `yonder_scripts_origin`, the bound origin, and scripts.c's `frame_origin` binds an opaque origin that carries the cluster's token as it is, minting a new one only for an opaque origin with none) — EXCEPT a file's ask, Chrome's exception: a blank a document of a file's origin asks for is a NEW opaque origin, with no file mark, which the asker cannot reach (`frame_blank`; the born blank it never asked for stays reachable; what Chrome grants inside such a blank cannot be seen, since it runs no script and nobody reaches it, so the mark is off, the answer that grants nothing) —, its encryption, and its fallback base, the asker's document base AS IT WAS AT THE ASK (a `<base href>` moved later in the asking task is not seen); its `document.referrer` is the asker's address judged against about:blank under the asker's referrer policy, as another origin and, from https, a downgrade (`frame_referrer`); and its cookies are of the address its PARENT's cookies are of, the parent's own or, for a parent that inherits, the address of the document it inherits from (`yonder_frame_document_t.cookies_of_holder`, the member's requester), none while its origin is not that address's: the cookie door reads empty and drops a write (`script_cookie_address`). The asker's record travels with the request (libdom `os64_dom_frame_nav_snapshot_t.source_base` and `source_encrypted`, filled by yonder's `navigation_source`; `yonder_navigation_t`; `PageAsk`) and is kept by the Page (`frame_asked`, `frame_base`, `frame_referrer`), so it outlives the asker. A RELOAD of any about:blank is asked by the frame itself, so it is a new document of the frame's own facts, its base as at the reload's ask and its referrer none (capture 10): of the frame's origin as bound, which a data: page's reaches, and a new one when that origin is a file's, which a file: page does not (frames-f3 kit `chrome_f32_file.txt`). An about:blank NOBODY asked for stays its parent's and inherits as before: the birth, a `src` removed or set to about:blank; and an about:srcdoc by any route (F.12.1 to F.12.3). The proof: `YONDER_FRAMES_ONLY=blank tools/test_yonder_scripts_host.sh` (`tools/test_yonder_frames_blank.inc`: the grandchild the top blanks, the parent that blanks its own frame, a same-origin child at another path, the born blank asked with the base moved after, the unasked blanks, a reload, and opaque askers: a data: page's blank and its reload, reached; a file: page's born blank, reached, then its reload and a blanked file: frame, not reached; a file: frame blanking itself; and the top reopening a blank it asked for, under a child of its origin and of another, after which the document's base and cookies are its new address's, § A frame's document reopened, frames-f3 kit `chrome_f34_ask.txt`), its mutants (`tools/test_yonder_frame_scripts_mutants.py`; the reopen's in `tools/test_frame_written_mutants.py`), and `tools/pages/frames-blank.html` read by eye. Kept differences: a `src` a file: page's script sets to about:blank stays its parent's, reachable, where Chrome makes it a new opaque origin (DIVERGENCES.md); an about:blank another yonder window's script asks for has no base and reads as in the clear (DEBTS.md); a frame's navigation adds no session entry (DEBTS.md, a frame's Back), so stepping back never reaches such a document.

## A frame's document reopened

*As built, F3.4 (tracker rows F.21.1 to F.21.5). The design record was
the F3 design state's § 7 and builder C's gate-1 design; the answers are
Chrome 159's, captured, unless a sentence says HTML's text.*

`document.open()`, `write()` and `close()` on a FRAME's window document
after its parse build the document again in the same Document node, as
HTML's document open steps do. The root's document is not reopened
(DEBTS.md: `open()` after its parse throws `InvalidStateError`, as before;
its member hands libdom a table that answers the insertion point alone,
and libdom throws before it readies anything, so the refusal walks
nothing of the document).

**Who owns what.** libhtml gives the parse: a reopen parser over the arena's
current document (html.h § A REOPEN), made before anything changes and
promoted once the document is empty. libdom owns what a script sees: the
origin check, the erase of the document's and the window's listeners and
handlers, the emptying, the address, the readiness, the written inline
script run inside the call, and the events of the end fired inside it
(LIBDOM.md § `document.write`, dom.h § THE WINDOW'S DOCUMENT REOPENED).
yonder owns the parser and the load: a frame's `FrameLoad` in the state
WRITTEN, with no trip, no mail and no running slot, so it is in none of
the loads' counts and never holds a place under `FRAMES_AT_ONCE`.

**open(), in order.** (1) The entry document's origin is compared with the
document's, each the one its binding stores (`d_document_origin`; a
document is of its own origin even when that is opaque): another origin
is SecurityError. (2) A
script the document's parser is stopped at, or one a written parse is
running, is running: the document is answered unchanged. (3) The host
constructs the reopen parser (`frame_reopen_prepare`; scripting is the
frame's, `c->scripting`, set in that one place), and only then ends the
load in hand, whatever its state (a fetching one never commits, a parsing
one is abandoned, a WRITTEN one's parser too); at the same moment the
member releases every item but the running ones, so a deferred script or
one still being fetched of the old document never runs and an async script
that called `open()` runs to its end. A refusal here throws and changes
nothing: an `open()` refused before the erase leaves the document, its
listeners and its load as they were. (4) libdom ends a FRAME's navigation
the host has not taken, as HTML's open steps stop the navigable's loading:
the request waiting on its context (`d_navigation_cancel`) and a `src` or
`srcdoc` set and not yet followed (`os64_html_iframe_navigate_clear`), so
nothing navigates after the written document; a top-level window's own
ask goes on, as in Chrome 159 (the frames-f3 kit's `h3`, `g3`, `h4`,
`topopen`). It then erases and empties the document, its address the entry document's without its fragment (a
document its own script opens keeps its own, and its base, as below), its
readiness `loading`. (5) The host promotes the
parse (`frame_reopen_commit`), which libhtml keeps an iframe srcdoc
document's, in no-quirks mode with no doctype, whoever opened it (Chrome
159), drops what it gathered and laid out of the
old document (its sheets and pictures still out are cancelled, and a new
serial keeps one arriving anyway out of the new document's), forgets what
the frame owed of the old load, keeps its timers and session entries, takes
the new address when another document's script gave it one, which is its fallback base from then on (a base the born
`about:blank` inherited from its creator, or an asked `about:blank` kept
from its asker, `Page.frame_base`, goes, in the binding, `dom->base_url`,
and in the member, its `base`; the born document is no
longer keepable, an asked one is asked no more, `Page.frame_asked`, and a
srcdoc document is a srcdoc one no more,
`Page.frame_srcdoc`, so a reload loads the new address and not the
iframe's `srcdoc`), asks for cookies as that address (the member's
`requester`, its creator's or its holder's address, goes); told no address,
as for a document its own script opened, all of that stays as it was: a
srcdoc document's relative addresses still resolve against its creator's
base (Chrome 159, a srcdoc, a born and an asked `about:blank`, a
`javascript:` address's string, a `blob:` and a fetched document); keeps the
encryption it had (inherited, or an asked one's asker's, kept at its
commit) so an `about:blank` frame inside it inherits the same, keeps its
`document.referrer` (`Page.frame_referrer`), and is
back in its parent's count of loading frames. An `open()` while the
iframe hears a load (from the frame's turn, or the one libdom fires
inside a call, which tells the commit) raises the document's MUTE FLAG
(HTML's mute iframe load flag, `Page.frame_load_muted`), cleared only
when another document commits: no load of that document reaches the
iframe, inside a call or as a later task, so a listener that reopens
the document with something holding its load is heard once. An `open()`
inside the iframe's birth load (§ The born blank's load) raises the flag
the same way (libdom's `d_birth_hearing`, told to the commit). A
removal that fails part way is thrown after the commit: with an element
left the promote is refused, so no written parse is in hand and a later
`write()` opens again.

**write().** At the running script's insertion point when there is one.
Otherwise, while a script from a file or a module of this document runs,
it is ignored and answers `undefined` (HTML's ignore-destructive-writes
counter, root and frame, lowered when the script has run and before its
own `load` fires; the module half is HTML's text, not captured).
Otherwise it goes to the WRITTEN parse in hand, or runs the open steps
first (HTML's implicit open). A classic inline script the parse stops at
runs inside the write that wrote it (the record says so: "inside the write
that wrote it"), and the parse resumes; a blocking `src` script (and an
import map) stops it for the frame's turn, which runs it and resumes, and
text written meanwhile waits behind it; `defer`, `async` and a module do
not stop it.

**close(), and the end.** `close()` ends the input; inside a written
script it ends the input behind that script, and the end comes in the
outer write once the script returns. When a call reaches the end, the
frame's parse is over (its sheets gathered, its frames' wait begun) and
libdom fires, there and then: readiness `interactive`; `DOMContentLoaded`,
unless deferred scripts hold it; readiness `complete`, whatever is held;
then the window's `load` and the iframe's `load` in its parent's realm,
unless something holds the load (a sheet or picture still coming, a
written iframe, whose Page is born at the frames' turn, or a written
`style` element, which Chrome takes after the call). What is held is owed
as the frame's tasks, whose dispatches find the readiness already
`complete` and move nothing (an "already there" dispatch). An `open()` and
`close()` inside the iframe's own `load` fires it no second load (the mute
flag, above). ONE END, ONE IFRAME LOAD (Chrome 159, the kit's
`chrome_f34_wload.txt`): an `open()` from a listener of the window's
`load`, inside the call or at the frame's turn, does not take the iframe's
`load` back, which follows with the document `loading` again; and a
document reopened and closed inside the window's `load` fires its
readiness and `DOMContentLoaded` but no load of its own (libdom's
`window_loading`, set by its own end and by the host's dispatch), so the
iframe hears one load, never two. That holds when the reopened document's
end is held past the call too (a written `style`): libdom tells the host
in each verb's answer that the call ran inside the window's `load`
(`os64_dom_written_t.window_loading`), and the load the host then owes is
taken at the frame's turn with nothing dispatched, the window's or the
element's (`Page.frame_load_unheard`). An `open()` from a listener earlier in
the end ends the sequence; Chrome carries the old end on after one from a
`DOMContentLoaded` or `complete` listener that writes nothing (DEBTS.md).
A frame never closed stays `loading`, and its parent's load waits for it
no longer than `FRAMES_WAIT_MS`, as for any frame still loading; what
has been written to it is gathered and laid out as it grows, at the
loop's steps between the calls that write it (a fetched parse is
modelled at its end, which a written one may never reach).

**The WRITTEN load against the rest of yonder.** It ends with its frame (a
navigation, the element leaving, the page dropped). A written parse
libhtml refuses (past the depth limit, an open element moved into another
document) says so on the record ("failed (what was written is ...)") and
ends inside the call as the end does (`frame_written_over`), firing
nothing there: what was read is shown, and its `DOMContentLoaded` and
`load` are owed as the frame's tasks. A write finds its parser through the document (`frame_of_doc`)
since it has no slot. Inside the call yonder births and departs no frames
and touches no input (the binding is borrowed), so the document's frames
wait for the frames' turn, and the emptying keeps the old document's input
states as any script's removal does while `frame_document_drop` lets the
rest of it go. When the root's scripts retire
while a written parse waits at a blocking script, the parse stays stopped
(DEBTS.md).

Cases: libdom's half against a host of its own, `tools/test_dom_frame_write.inc`
(`--frame-write`); yonder's, `tools/test_yonder_frames_written.inc`
(`YONDER_FRAMES_ONLY=written`). Page read by eye:
`tools/pages/frames-written.html`.

## The born blank's load

*As built, F3.5 (tracker rows F.21.6 to F.21.8). The design record was
builder C's F3.5 design state and Fable's rulings on it; the answers are
Chrome 159's, captured in the kit (`chrome_f35.txt`, `chrome_f34_birth.txt`,
`chrome_f35_bound.txt`).*

An iframe connected with no address keeps the `about:blank` it is born
with, and other browsers fire that document's `load` at its iframe at the
insertion: inside `appendChild` for a script's, before the next script
for the parser's. yonder used to fire it as a later task of the parent's;
it now fires it where Chrome does, with one ruled difference.

**Which iframes (libhtml, html.h § THE BIRTH LOAD).** At the link that
connects it, an HTML iframe with no `srcdoc` and a `src` that is absent,
empty or only white space, or `about:blank` with an optional query, is
OWED its birth load (`H_IFRAME_BIRTH`), sandboxed or not. `about:blank#x`
is owed none (Chrome answers a fragment of the born document with no
load), nor is anything that addresses a document. Each connecting link
owes it again (a move, a clone inserted), and an unlink ends the debt.
A link that connects an iframe with no address records THE BORN FACT
(`H_IFRAME_BORN`): this connection's document is the born `about:blank`,
a fragment's included, since `about:blank#x` keeps that document. At the
turn the attributes are judged as they then stand, as Chrome's
post-connection steps judge them: an address set, or removed, between
the insertion and the turn decides it there, and the fact is cleared if
the born document does not stand; the load is heard only when it stands
with no fragment. A turn TAKES every
debt it visits (`os64_html_iframe_birth_take`, which settles the fact and
answers whether the load is the born document's), heard or not, and a door that stops early (no memory) takes
the rest unheard, so a debt taken is ended and no later turn finds it.
After the turn, an attribute that navigates the frame ends the fact, and
that navigation owes its own load as any later `src` does (K7); before
it, a set or a removal changes nothing by itself. The browser asks this
one fact (`os64_html_iframe_born`) and never derives it again from the
attributes of a later moment; what the turn answered is kept beside it
(`os64_html_iframe_birth_loaded`), for a frame sent on before the
browser saw it. A `src` of spaces is the born
`about:blank` at both ends (Chrome 159: one load, inside the call, and
the document `about:blank`; kit `chrome_f35_class.txt`).

**Who fires it (libdom, frames.h § THE BORN BLANK'S LOAD).** Four doors,
each in tree order, each taking the debt whether or not anything hears
the load: a verb's move (`d_tree_change` collects the iframes with the
scripts and runs both after the move, `d_connected_run`), innerHTML
(which replaces the children by another road, `d_births_under`), a written parse's `write()` and `close()` (before each
script the parse runs inside the call and before its end,
`d_births_nested`, which walks the document only when its placement stamp
has moved since the window's last walk, so a write that placed no iframe
pays one compare), and the document's own parser, whose host calls
`os64_dom_births` at each parser stop, before any script of the window
runs. The load is dispatched only when the window is active, the iframe
is in its document's tree, and something could hear it: an `onload`
attribute on the iframe, or a `load` listener or handler property
anywhere in the cluster. No window is made for it; a listener's own touch
of `contentWindow` makes one, as any touch does. While a door turns its
list, an iframe still owed has not had its turn, and a touch makes it no
window (`d_frame_ask`): the first of a fragment of two reads the second's
`contentWindow` null in its load, as in Chrome (K9), whose iframe gets its
window at its own turn of the post-connection steps. An `open()` of the born
document inside its birth load mutes the reopened document's loads, as
one inside the written end's iframe load does (§ A frame's document
reopened).

**The bound.** Birth loads dispatched inside one another stop at
Chrome's depth, 43 (`D_BIRTH_DEPTH_MAX`): an iframe inserted by the 43rd's
listener is connected, has its window, hears no load, and nothing is
thrown. At a small native stack the engine's own stack error may come
first; the document stays sound either way.

**The kept difference (ruled, DIVERGENCES.md).** The parser's iframe hears
its load at the parser's next stop, not at the iframe: a listener may see
siblings the same parse slice inserted after it, which in Chrome are not
there yet (K20). Everything else in the capture reads as Chrome's.

**yonder.** The root's parser calls `stream_births` at each stop and at
the stream's end; a frame's turn fires its document's births before
anything else (`realms_frame`, `yonder_frame_births_fire`), and a frame
with births owed has a task due. Both are gated by the document's
placement stamp, so a document that placed no iframe since the last turn
walks nothing. A page that never ran a script makes its runtime for them
only when an `onload` attribute could hear one, and otherwise drops the
debts. The frame a born blank makes owes its iframe no load of its own
(`frame_navigate_to`'s `born`), whether the frames' turn or a touch makes
it first, and a birth the bounds refuse fails without owing one; a
`javascript:` `src` at the birth owes one once its code has run (§ A
frame's javascript: address). A frame no
script admitted holds its own iframes' births until something admits it
(DEBTS.md).

Cases: libdom's against the frames door host, `tools/test_dom_frames_door.c`
(`--frames-door`: the kinds, every verb, fragments, moves, clones,
templates, shadow trees, nesting, removal and a throw inside the load,
the attributes as they stand at the turn, the memory refusal, a turn
stopped early taking the rest, the parser's door, the bound at two stack
sizes); the cost of a write that places no iframe, `--frame-write`;
yonder's, `YONDER_FRAMES_ONLY=born` (the attributes changed between the
insertion and the turn, a `src` of spaces, a sandboxed born blank). Page
read by eye:
`tools/pages/frames-born-load.html`, which also shows the body's `onload`
below.

## The body's onload

*As built, F3.5 (tracker row F.21.9; Chrome 159's answers in the kit's
`chrome_f34_bodyon.txt`).*

A frame's window is made when a script first needs it (F.7.18's MEMBER),
so a frame no script touched had none, and a body's `onload` there, the
window's `load` handler a document carries without a script, never ran.
Other browsers run it once, at the frame's load, before its iframe's.

**The door.** At a frame's load step, a frame with no member whose
document's body, or frameset, has an `onload` attribute, and whose
document runs scripts of its own (`frame_runs_own_scripts`: the page runs
scripts and the document's sandbox word does not refuse them), is
admitted (`frame_join`, which refuses a frame refused, windowless or
going) before the window's `load` is dispatched;
the attribute becomes the window's handler as the window is made, and the
dispatch runs it. A frame without the attribute is still given no window.
The test is one attribute read on the `html` element's children, paid only
by a frame with no member.

**The reopen.** An `open()` empties the document and erases its window's
listeners, and the erase makes the window's handler slots forget the text
they last saw (`d_window_handlers_erase`), so a written body feeds them
anew. Without it, a body written with the same `onload` text as the old
one compared unchanged and left the slot empty: Chrome runs the old text
at the element load and the written one at the written document's load,
whatever its text.

Cases: the DOM host's `--frame-write` (the same text written again),
yonder's `YONDER_FRAMES_ONLY=born` (a srcdoc body, a fetched body, a
frameset, no attribute, a refused document, scripts off, the three
reopens). Page read by eye: `tools/pages/frames-born-load.html`.

## The window's name

*As built, F3.8 (tracker rows F.21.10 and F.21.11; Chrome 159's answers in the kit's
`chrome_f38.txt`).*

`window.name` is the window's, not the document's: a name a page sets is
read by the next document the window shows, whatever its origin or site,
with an opener or without one (the capture's `t_xback`, `t_xsite_back`,
`w_noopener_x`, `w_opener_null`). Chrome 159 clears it in one
case, an opener-policy switch committed with a document (`w_coop`,
`w_coop_later`); a
navigation that ends with no page clears nothing (`t_coop_204`'s load1,
read after a 204 carrying the policy). The name a page sets is carried as
it stands when the page is left, so a traversal shows the current name,
not the one its entry was left with (`t_hist`). HTML clears a top-level,
non-auxiliary window's name on an origin-changing commit; yonder follows
the capture, and a name a page sets is readable by the next site the
window visits (DIVERGENCES.md § Windows a page opens).

**The carry** (yonder.c § The window's name). yonder makes a cluster, and
a binding, for each top document, so the name passes between them through
the window: HELLO gives an opened window its first; a top document's
binding takes it before any author script (scripts.h `window_name_take`),
into its root context's name with frames on or the binding's own with
frames off; the binding's retire gives it back (`retiring`,
`yonder_scripts_window_name`), whatever the retire's cause, and the window
lets its name go at exit only after every page is cleared. A document that
makes no binding (scripts off, a text body) takes nothing, so the name passes it by.
The clear moved from the head (`coop_commit`, where the sever stays) to
the departure (`coop_departs`).

**No cap.** A context's name is heap storage charged to the cluster at its
length (`d_browsing_context_rename`, ADMISSION_REFUSED on the budget or
the memory, the old name kept); the frameless store is the binding's
memory. A carried copy that cannot be had leaves the next document's name
"" and the navigation goes on. HELLO's 255 bytes stay (DEBTS: "`window.open`
with a name over 255 bytes answers `null`").

**libdom.** `context_change_commit` no longer clears a root's name on an
origin change: the name outlives the document, and its one clear is the
host's to know (`dom/windows.h` § THE WINDOW'S NAME). One accessor pair,
`os64_dom_window_name` and `os64_dom_window_name_set`, reads and writes
whichever store holds the name: the context's while the binding has one,
`frameless_name` while it is in no cluster, never both.

**With frames off** no context holds the name, and it is still found by
its own page: `window.open(url, ownName)` (`frameless_named`, libdom) and a
link or form aimed at it navigate the window. It is the one name there is
then.

**The events a page meets as it is left** (LEAVING.md): the copy is made
before the first of them that yonder raises, `pagehide`, so a set in one is
not carried, as in Chrome. Chrome's `beforeunload` comes earlier and a set
there is carried; yonder does not raise it (DEBTS.md).

Cases: the DOM host's `--window-name` (the accessor, the frameless store,
the budget, the cuts, a root replaced cross-origin keeping its name),
yonder's `YONDER_WINDOW_NAME_ONLY` (frames off and on: the probe's carry
rows, a reload, a link, a replace, another origin and site, a redirect,
Back,
a 204, the policy, the opened window, the memory cuts, a retired root,
the four leaving events, the window closed with a coming page holding the
name) and `YONDER_WINDOWS_ONLY`'s policy and exchange
cases; their mutants are `tools/test_window_name_mutants.py`. Page read
by eye: `tools/pages/frames-name.html`. The 204 or 205 row it booked is
paid by § No content.

## No content

*As built, F3.9 (tracker rows F.21.12 and F.21.13; Chrome 159's answers in
the kit's `chrome_f39.txt`).*

A navigation answered `204 No Content` or `205 Reset Content` makes no
document (HTML's navigate returns there): the window, or the frame, stays
on the document it shows, at its address, its place in the session kept
and its scripts running, as Chrome 159 does for a link, a redirect to a
204, `location.replace`, a form by GET and by POST, a reload, Back, and a
205 (`n_link204` and the rows beside it); a 205 resets no form
(`n_form205_reset`).

**libway judges it, once, at the final head** (`way_open`): after the
framing a frame is refused by, which HTML judges first, and before a byte
of body is read, the trip ends with no page and the leg says so
(`way_leg_t.no_content`, the status, with `why` OK and a sentence). Every
navigation goes through `way_open`: yonder's top trips and frame trips,
and wend's loads (`way_load`), where a load answered so is a load that
returns no page (`leg->no_content` tells it from a failure): the page
shown stays, with the sentence, and a first page answered so opens the
session on an empty page with the sentence, as a success. A page's own
requests (its scripts, sheets, pictures, fonts, media, workers, `fetch`
and `XMLHttpRequest`) are not navigations and do not go through it, so a
204 reaches them as it always did: a `fetch` and an `XMLHttpRequest` read
the status and an empty body.

**At the top** (yonder.c `stream_no_content`): the trip's verdict carries
the mark (`yonder_verdict_t.no_content`), and the stream's turn drops the
stream with no head ever taken, so nothing departs and no opener policy
is committed: the window's name is kept and no link is severed
(`n_coop204`, `n_open_coop204`). A traversal that came to one ends. The
page's own status line comes back, and the record keeps one fact,
`no content: 204`, and no FAILED line. A window with no page yet (one
opened onto a 204) stays open and empty (`n_open204`). A 204's
`Set-Cookie` is kept (`n_cookie204`). The question bar, if one was up, was
taken down as the trip began (`trip_send`) and is not asked again. A page
still arriving when the trip began was dropped with it; Chrome keeps it
with its parse stopped (DEBTS: "A page still arriving is lost when a
navigation it starts is answered 204 or 205").

**In a frame** (yonder.c `frame_no_content`): the frame's load ends with
its document kept, a fact on the page's record, and the iframe hears no
`load` for it (`n_frame_kidnav204`, `n_frame_srcset204`). A frame its
parent's count holds owes its RELEASE (`FRAME_OWES_RELEASE`): at its turn
once nothing holds the kept document it leaves that count
(`frame_release_task`, `FRAME_LEAVES_NO_CONTENT`; `n_markup_frame204`),
so its parent's `load` waits as Chrome's does. WHAT HOLDS IT
(`frame_release_ready`) is one rule: a frame inside the kept document
still loading holds it, whatever made the document (`kept_loading` `gk`,
`pmf`, `waf`), and its sheets hold it only when a navigation parsed it,
its parse ended or cut (`a`, `c`, `pm`), not when `document.open()` began
it, closed or not (`Page.frame_written`; `wa`, `wbs`). Chrome's pictures
follow the sheets' rule (`d`, `e`, `pmi` hold; `wai`, `wbi` do not) and
hold nothing in yonder. The release is a document's own, gone
with it at the next navigation's start, a commit or a reopen, and any
other leave of the count (the parent's bounded wait, the frame's removal,
the page leaving) takes it, so the count moves once. The record's frames
line counts a kept document as stopped by a navigation, not as loading
(`Page.frame_kept`). A frame born with an
address answered so keeps its initial `about:blank`, empty, and hears no
`load` at all (`n_frame_src204`). The document it keeps is the one the
navigation's start aborted (§ A frame's navigation aborts its document):
"complete", what its parse had reached and no more, its sheets, frames
and pictures loading, the script its parser waited for and its `defer`
scripts never run, and the `DOMContentLoaded` or window's `load` it was
owed never comes, so its iframe hears no `load` (`kept_loading`). Its
timers, listeners and messages run, as they did while the trip was out,
and so do the scripts it is given after the answer, inline or by `src`,
and its fetches (`n_frame_alive204`). Where yonder and Chrome part
(DIVERGENCES.md, "A frame's navigation aborts its document at the
frames' turn"): Chrome's parent `load` waits for the kept document's
pictures and `async` scripts as well, which hold no frame's `load` in
yonder. A form submitted in a frame and answered 204 leaves it the
document it had (`n_frame_form204`; F.10.3, as built); a link of another
document's aimed at a frame by its name waits for names (DEBTS.md), and its
row (`n_frame_target204`) with it.

**The events a page meets as it is left**: for a navigation that comes to
a 204, Chrome fires `beforeunload` alone, in the document the navigation
would have left, the top's or the frame's (`pagehide` and `unload` never
come); yonder raises none of them for one either, `beforeunload` being one
it does not have (LEAVING.md, DEBTS.md).

Cases: yonder's `YONDER_NO_CONTENT_ONLY` (`tools/test_yonder_no_content.inc`:
the top's trips run for real against the fake libfetch, frames off and
on; a frame's navigations, its late scripts, the frames born so, and a
frame still loading when its navigation starts (its load or its
`DOMContentLoaded` owed, its parse stopped at a script),
frames on; a script's `fetch` and `XMLHttpRequest`), the window-name 204
case, and the libway host's no-content heads (`tools/test_way_fetch_host.sh`:
both statuses, a redirect, a POST, a body sent anyway, the framing first,
the leg's next load unmarked); their mutants are
`tools/test_no_content_mutants.py`. Page read by eye, served:
`tools/pages/frames-nocontent.html`, whose `?status=204` and `205`
`tools/pages_serve.py` answers with no body, and whose frame still
loading (`frames-nocontent-held.html`) is held by a sheet its `?delay`
makes late; and `tools/pages/frames-release.html`, four pages whose
frame is sent to a 204 with a sheet or a frame of its own late, the line
saying when each page's `load` came (a parsed document's sheet and a
written one's frame hold it; a written one's sheet, closed or not, does
not).

## A frame's navigation aborts its document

**As built, F3.15 (A).** When a frame's navigation starts, the document
it shows is ABORTED, as HTML's navigate aborts it and as Chrome 159 does
(the frames-f3 kit's `chrome_f315.txt` is the record, row by row; its
design state is `F315_DESIGN_STATE.md` with Amendment 1). One door does
it, `frame_abort` (yonder.c), reached from `frame_navigate_to` once the
navigation is judged to take the load's place, so a `javascript:`
address aborts nothing until the string it leaves is committed
(`frame_js_commit`):

1. The parse, if one is going on, is abandoned where it stands
   (`os64_html_parser_abandon`): what had been fed and not parsed is
   thrown away, as Chrome parses no more of it.
2. The cut document gets the parse's end's work, which fires nothing
   (`frame_parse_end_work`, split from `frame_parse_over`): it is shown,
   its frames are born and its sheets and pictures asked for, its
   autofocus candidate is taken (`kp`, `af`).
3. The load in hand ends (`frame_load_end`).
4. Its scripts abort (`yonder_scripts_abort`): the script its parser
   waits for, its `defer` scripts and its deferred modules are released
   and never run; its async scripts and modules, the scripts a script
   inserts, its timers, messages and fetches run on (`o2`, `n`, `tr`,
   `sd`, `mo`). A sheet holds no script and a frame's script waits for no
   sheet, so step 2 before step 4 leaves nothing pointing at a released
   script.
5. Its readiness turns "complete" (`frame_abort_state`: the member's
   mirror and the binding, `yonder_scripts_complete`, libdom's
   `os64_dom_abort`, which fires nothing and counts the navigation entry
   queued, so a buffered observer made later is handed it and one made
   before is told nothing; or, for a frame with no member yet,
   `Page.frame_aborted`, which `frame_document_of` reads). Only a
   readiness that MOVED does the rest, and the thing holding it says
   whether it moved: the member when there is one, else the Page. Then
   `Page.frame_aborted` is set, its timing gains `domComplete` and nothing
   more (`kp`), and the one `readystatechange` the move fires is owed,
   `FRAME_OWES_ABORTED`, dispatched at the frame's next turn
   (`yonder_frame_aborted_fire`), whose task runs in the frame's realm
   before an iframe `load` owed beside it.
6. Its `DOMContentLoaded` and `load` are owed no more, nor its iframe a
   `load` for it.

A document already "complete" (born blank, loaded, written and closed,
or aborted already) moves nothing and owes nothing, so a second
navigation before the first commits fires the event once (`v3`), and a
written document whose end fired "complete" while a sheet holds its load
hears nothing more (`wa`); one written and not closed moves (`wb`,
`wb2`). The owed event goes with its
document: a commit (`frame_commit_facts`) and a reopen
(`frame_reopen_commit`) clear it. A frame REMOVED takes the door's
readiness alone, in `frames_going` (removed), so a document its parent
holds reads "complete" (`i2`), with no event, as its realm retires; its
parse and scripts are left to its departure, since a parse whose
blocking script was released would go on. The door runs between tasks,
with no script of the frame's running: an ask made inside a script waits
for the frames' turn. `s_frames_abort_inside` counts a door run that
found one, yonder's `d` reading prints it when it is not 0 ("aborted
under their own script"), and the scripted host asserts 0 at its end. A
document a 204 or 205 left in place is counted in the record's frames
line as "stopped by a navigation" (`Page.frame_kept`): an aborted one,
and a born `about:blank` the answer kept, which was never aborted (§ No
content). Where yonder and Chrome part, and the
refusals before a start: DIVERGENCES.md, "A frame's navigation aborts
its document at the frames' turn" and "A frame's navigation refused
before it starts".

Cases: `YONDER_FRAMES_ONLY=abort` (`tools/test_yonder_frames_abort.inc`:
a complete document, a second navigation, the deferred and async
modules, a frame with no member, the removal, a commit, a blank and a
reopen before the turn, the four asks of H1, the kept partial document,
a sheet landing after the abort, the frames line's count, and the
tripwire made to fire), the frame script cases
(`YONDER_FRAMES_ONLY=scripts`), the no-content cases, and the DOM host's
`document` part (`os64_dom_abort`). Mutants:
`tools/test_frame_abort_mutants.py`. Page read by eye, served:
`tools/pages/frames-abort.html`.

## data: and blob: frames

**As built, F3.16b (F.12.7, F.12.8).** A frame given a `data:` or a
`blob:` address loads it from memory, with no request, as Chrome 159
does; the frames-f3 kit's `F316_DESIGN_STATE.md` is the design (its
rules L1 to L12) and `chrome_f316.txt` (rows D and B) and
`chrome_f316b.txt` (rows C and W) the record. The top level is
unchanged: a root's `data:` and `blob:` stay refused (DEBTS.md, "A blob:
URL cannot be opened as a page").

- **The verdicts.** libway's `way_frame_address` answers
  `WAY_FRAME_DATA` and `WAY_FRAME_BLOB` after the recursion test, under
  any document. Mixed content does not apply: nothing is fetched.
- **The bytes, at the ask** (`frame_memory_take`, yonder.c, called by
  `frame_navigate_to` BEFORE the document shown is aborted). A `data:`
  address is decoded by Fetch's processor (`yonder_fetch_data_url`); one
  it does not take fails the frame with a line. A `blob:` address's entry
  is, in order: the one the navigation request carries (a `location` set
  in a script: libdom took it at the ask,
  `os64_dom_frame_nav_request_t.blob`); the one libdom kept for the
  iframe (below); else a take at the host's turn as the asker's origin.
  An entry of another origin navigates NOTHING, aborts nothing and fires
  no `load`, with a line saying it is another origin's than the asker's
  (the address it quotes names which); no entry at all (never made,
  revoked) fails the frame. The type (an empty one is `text/plain`) is
  judged by libway's `way_body_of_type`, the rule a fetched head's body
  is judged by: HTML a document, text a text document, a picture an image
  document; a type that is no page navigates nothing and is a file
  (§ A file aimed at a frame). A blob is read in place, with
  no copy; the load holds it (`FrameLoad.blob`) until `frame_load_end`.
- **Where a blob: entry is taken.** HTML parses an iframe's `src`, and
  takes its entry, inside the script's call, while the host meets the
  frame a pass later, when the page may have revoked it. So libdom's
  `d_frame_act`, which every change record reaches, takes the entry at a
  `src` set on a connected iframe and at an iframe connected with one, as
  the element's document's blob origin, and the binding keeps it in a
  short table (`os64_dom_t.frame_blobs`, one row an iframe, at most
  `D_FRAME_BLOBS_MAX` (`WAY_FRAME_TREE_MAX`) rows) until the host takes it
  (`os64_dom_frame_blob_take`, dom/frames.h § A FRAME'S BLOB ADDRESS). A
  row is made only for a `blob:` address the take finds, the `src`
  resolved first by the resolver the navigation uses, so a spelling the
  URL parser reads as one (the scheme in capitals, spaces around it, a
  tab or a newline inside it) is kept as Chrome 159 keeps it
  (`chrome_f316_spell.txt` in the frames-f3 kit); a row's element
  is borrowed and the row dropped by the record that removes it. A row
  goes too when nothing will follow its `src`: the host refuses the frame
  (bounds, recursion, too long), a navigation of the frame or a
  `document.open()` in it unmarks the `src` (`d_frame_unmark`), or a kept
  window's arrival replaces the document holding the iframe
  (`keep_settle`). Past the cap, or with no memory for a row, nothing is
  kept and the host takes at its turn, so an address revoked in the same
  script fails that frame.
- **Its encoding.** An HTML or text document whose bytes and type name
  no encoding takes its parent's when it is of the parent's origin, as
  HTML's container document rule says, for a frame of any scheme but a
  srcdoc (judged in `frame_open`: an HTML body through libhtml's
  `inherited_charset`, under its own `<meta>`, which a kept window's
  arrival parser takes as the page parser does; a text body's set there,
  a UTF-16 parent's passed over): a blob: of the page's origin decodes as
  the page does, a data: one, or one under a sandbox refusing an origin,
  as windows-1252 (Chrome 159, `chrome_f316e.txt` in the frames-f3 kit,
  E1 to E10 and E12).
- **An image document's picture** is the entry its navigation took
  (`Page.frame_picture`, from the commit until the document goes), not
  one taken again at the picture pass, so a revoked address, or an image
  document of an opaque origin, still shows it.
- **The document.** A data: document's origin is a new opaque one; a
  blob: document's is its entry's, a new opaque one when the entry's is
  opaque, opaque too under a sandbox refusing an origin. Its address is
  its base, and its referrer is judged against its own address
  (`frame_referrer`), so by the default an http asker's data: document has
  its origin alone and its same-origin blob: one its whole address
  (`Page.frame_memory`), and an https asker's have none, as Chrome's.
  A blob: document of the page's origin in a frame showing its born blank
  keeps that window (WINDOW_KEPT.md). Its `document.cookie` reads `""`
  and drops a write (Chrome's row C1; the cookie door answers so for any
  address not http or https). `isSecureContext` is judged by its origin
  (`d_secure_context`), so a data: one is false and a blob: one the
  page's answer. A reload reads the address again: a revoked blob fails.
- **An address too long.** A `src` longer than an address may be here
  (`OS64_URL_REF_MAX`) fails the frame, whatever its scheme, with a line
  naming the bound (DEBTS.md, the address cap).

Kept differences (the design's § 10): a `data:` file is not saved;
`text/xml` and `application/json` shown as text; the inline styles
Chrome puts on its text and image documents; a frame's Back. Cases:
`YONDER_FRAMES_ONLY=local tools/test_yonder_scripts_host.sh`
(`tools/test_yonder_frames_local.inc`), the DOM host's frames door part
(`door_frame_blob_cases`: each door, the replace, the removal, the cap,
the navigation request), libway's verdict and body tables
(`tools/test_frame_policy_host.c`, `tools/test_way_host.c`). Page read by
eye, served: `tools/pages/frames-data-blob.html`.

## A picture's events

*A frame's pictures take the page's path (as built 2026-12-27). The rules
are HTML's "update the image data", the `Image()` constructor and
`decode()` (§ 4.8.3 and 4.8.4.3); the answers are Chrome 159's and Firefox
161's in every kind of frame: same origin, another origin, sandboxed with
and without an origin, `srcdoc`, an about:blank its parent writes, and a
frame in a frame (`framepics/` in the frames-f3 kit). They differ from each
other in little: the order of a `load` and a decode's settling, a decode
out when its img is moved (Chrome refuses it, and so does yonder), a blob
URL revoked in the task that set it (an error in Chrome and yonder), and
the `currentSrc` of an address that will not parse (empty in Firefox and
yonder).*

THE RULE: an img belongs to the document it is in now. Its source is
chosen for that document's view, asked for as that document's request, and
its `load` or `error` is a task of that document's window, an event of
that realm. `new w.Image()` is an img of `w`'s document wherever the
script that calls it lives. An img adopted into another document is loaded
again there and told there; its decodes out are refused by the move.

HOW: every Page keeps the table of its document's image sources
(`image_sources.inc`), and the image provider (`canvas_source`) answers
for the Page whose document holds the img, so `complete`, `naturalWidth`,
`currentSrc`, `decode()` and `drawImage` read the same record in a frame
as in the page (`image_sources_served`: the page on screen, one not yet
shown while it hears that it is left (LEAVING.md § 3), and a frame until it
goes or its page departs). A move to another document clears what
an img's last event was for (`d_images_adopted`), so it is owed its event
again even where it was told before, and a selection's number is unique in
the program (`s_image_generations`), so two documents' answers are never
taken for one. A frame's turn runs the events and the decodes they
settle (`frame_queued_task`), one a turn. The view a `srcset`, `sizes` or
`<source media>` is judged in is the frame's box; a first choice that
reads it waits until the box is known, so the frame does not load one
candidate for no width and then another (`image_view_known`).

| What | The page | A frame, any kind | Detached, in a frame's realm | Case |
|---|---|---|---|---|
| `load`, `error` | told | told, in the frame's realm | told | frames pictures: the page itself; each kind; a frame in a frame; an about:blank |
| `complete`, `naturalWidth`, `currentSrc` | answered | answered | answered | the same |
| `decode()` | settles after the event | the same | the same | the same; and "each move refuses the decode" |
| `src` set twice, again, empty, none | the second; again; `error`; nothing | the same | the same | "a src set twice" to "an empty src" |
| `srcset`, `picture` | by the window's view | by the frame's view | by the frame's view | "srcset in a frame is chosen for the frame's view" |
| moved while loading, and back | told where it is | told where it is | told where it is | "the page's img goes to the frame" |
| `drawImage` | drawn | drawn; a no-cors picture taints an opaque origin's canvas | drawn | "a frame's Image is drawn on the frame's canvas" |
| a file's, asked by a document not of a file's origin | an error, asked of nobody | the same, a sandboxed file's among them | the same | "a file's picture is refused a network page" |
| its frame removed or navigated | | nothing told; `complete` true, `naturalWidth` 0 | the same | "an img of a frame that went" |
| in a document no window shows | nothing asked, nothing told, `complete` true; loads once moved into a window's | the same | | "an img in a document a script made"; the DOM host's frames door |
| a CSS background or mask arriving | its page laid out and painted | the frame laid out and its box painted | | frames paint: the frame's masks and pictures behind |
| `<input type=image>`, `<link rel=preload as=image>`, SVG `<image>` | not told (DEBTS.md) | not told | | |
| a video's poster | shown | not shown (DEBTS.md, a `<video>` in a frame) | | |
| the `Image` of a worker | no such name | no such name | | the DOM host's worker cases |

Where yonder still differs from both browsers it does so in the page and
its frames alike (DEBTS.md, Canvas image-source lifecycle: markup handlers
nobody reached, the window's `load` not waiting, `loading=lazy`);
`currentSrc` names a new source in the task that set it, where theirs is
empty until a microtask, and a broken picture's `decode()` is refused after
its `error`, not before. A decode out when its frame is removed is never
settled, and an img of a frame's that outlives a `document.open()` there is
loaded and told again (DEBTS.md).

A layout measured for a script that reads geometry is made from a copy of
the Page. The copy shares the Page's image sources and its picture table,
so it asks for nothing (`image_sources_served`).

THE RECORD: a page's record counts each frame's pictures and names the
ones that could not be read (YONDER_DIAGNOSTICS.md § A frame's pictures).
Cases: `YONDER_FRAMES_ONLY=pictures tools/test_yonder_scripts_host.sh`
(`tools/test_yonder_frames_pictures.inc`), and the DOM host's frames door
part (`door_keep_image_cases`, the decode cases). Page read by eye:
`tools/pages/frames-pictures.html`.

## A frame's javascript: address

**As built, F.12.5.** A frame sent to a `javascript:` address, by its
`src` or its `location`, runs the code in its document, and a string the
code leaves becomes the frame's next document, as Chrome 159 and Firefox
do; the frames-f3 kit's `F37_JS_DESIGN_STATE.md` is the design (rules R1
to R6, the rulings in its § 7) and `chrome_f37j.txt` to `chrome_f37z.txt`
(rows J to Z, Firefox beside them) the record. A top-level `javascript:`
address is unchanged (DECLINED.md).

- **Who may ask.** The code runs only when the asker's origin is the
  frame's current document's. For the parent's `src` a document that
  inherits the parent's origin is of it by that alone: an opaque origin (a
  `file:` page's, a `data:` frame's) is named only by its binding, and a
  document's first script may be the iframe's own address, with nothing
  bound yet (rows U, by the kind of document that made the frame).
  **One ask of another origin's runs** (`frame_js_parents`). An iframe
  born with code in a document sandboxed without `allow-same-origin` is of
  an opaque origin of its own, which its parent is not, and the code runs
  all the same, in that origin: it and its string's document read
  `self.origin` as null and `parent.document` as a SecurityError, and the
  parent is refused the same way. Chrome does so whether an attribute or a
  response sandboxes the document (`chrome_f37u4.txt`, `chrome_f37u6.txt`);
  HTML's text and Firefox run nothing. It is so only for the address the
  iframe was inserted with, the one ask its birth makes: one its `src`
  gives it in a later task, or its `location` at any time, runs nothing,
  whatever the first address came to (`chrome_f37u7.txt`).
  **The iframe's own `sandbox`, as it reads now, must allow an origin**
  (`frame_js_boxed`): while it lacks `allow-same-origin` no code runs in
  the frame, whoever asks, its own document among them
  (`chrome_f37x.txt`, 99 rows of what the attribute was and has
  become; Firefox runs the same ones). For a link or a form it is read as
  the element acts; for a `src` or a `location`, when the frames' turn
  performs the ask, where those browsers read it at the ask itself
  (`chrome_f37y.txt`; DEBTS.md, "A frame's sandbox is read at the frames'
  turn"). Whether scripts run is the document's word alone: without
  `allow-scripts` there nothing runs.
  Otherwise a `location.href` or `location.replace()` from another origin
  throws a SecurityError in the setter, before anything is queued (libdom
  `context_navigate`); a `src` set from another origin runs nothing. Nor
  does a frame whose sandbox lacks `allow-scripts`, one whose scripts are
  off, or one whose page's scripts have stopped.
  **An ask that is refused is said**, on the page's record, with its
  reason: the asker's other origin, a `sandbox` without `allow-same-origin`
  or without `allow-scripts`, scripts off or stopped, another ask still
  waiting to run, or no window or memory for it. Code a navigation or a
  `document.open()` cancels is not said: it runs in no browser.
- **When it runs.** The ask queues the code as a task of the frame's
  document (`yonder_scripts_address_string`), one at a time: a second ask
  while one waits is dropped.
  **A frame no script has touched** has no window to queue it in, and
  yonder can make none while libdom is inside its `follow` call
  (`s_follow_answering`), which is where a script's `click()` or `submit()`
  asks, and where a frame the lookup of a name gives birth to asks for its
  own `src`. The address is kept on the
  frame's Page (`Page.js_kept`), and the frames' turn joins the frame and
  queues it. The page's load waits for it, and a navigation of the frame
  cancels it, as for one queued at the ask. The kit's
  `named/chrome_door_js.txt` is the capture: a link, a form's action and
  `window.open` at a named frame run the code there whether or not a
  script has touched it. A navigation of the frame that begins while
  the code waits cancels it (`frame_js_cancel`), and so does a
  `document.open()` on its document (`frame_js_reopened`, rows M, O and
  P): the code never runs. One that begins after the run and before the
  string is acted on, the code's own among them, drops the string, even
  when it only comes to about:blank or is answered 204 (rows Sc).
- **What it leaves.** Only a string primitive navigates: `undefined`, a
  number, an object, a `String` object and a throw leave the frame as it
  is, and fire nothing. The string, up to `SCRIPT_SOURCE_MAX` bytes, is
  handed to the frames' turn (`address_string`, then `frame_js_turn`), which
  feeds it from memory as `text/html` in UTF-8 (`frame_js_commit`): the
  frame's current address (about:blank on a born blank), the current
  document's origin GIVEN and not derived from the address (on a `file:`
  page a new one of a file's, as a `file:` frame has: the page and the
  string's document do not reach each other, and a second `src` runs
  nothing; Chrome's, rows U, where Firefox keeps the document's), the
  replaced document's sandbox, a new window, and the replaced document's
  referrer (Chrome's; none where that is the about:blank a frame inserted
  with an address was born with, which has none itself, rows T), encryption, the
  status a violation says (TRUSTED_TYPES.md § 5.11), and fallback base, the last a copy as it was then, when that was not the
  document's own address (rows N: a born blank's string resolves against
  the base its page had). Its cookies are its
  address's, so an about:blank's string has none, as in Chrome (Firefox
  gives it the page's); a srcdoc document's string keeps the page's (both).
  **The sandbox is the replaced document's whole word**, whatever refused
  it: a string has no response, so what a `Content-Security-Policy: sandbox`
  refused the document it replaces it is refused too, and a second string
  after it, until the frame is sent to a page or to about:blank
  (`chrome_f37v.txt`, Firefox the same). The iframe's `sandbox` is not read
  again: tokens it has gained or lost since that document was made wait for
  a navigation (`chrome_f37w.txt`; Firefox reads it again). The replaced
  document's Content-Security-Policy list and referrer policy, as they
  stand, are the string document's too (`page_policies`), as in Chrome.
  A string over a document the code itself reopened navigates too, though
  that parse is still open (Chrome; Firefox drops the string). A longer
  string, or one there is no memory to keep or to load, navigates nothing
  and says so on the record.
- **The page's load** waits for an asked address, from the ask until the
  frames' turn has acted on what it left (`frame_js_holds`), so the
  string's document and its iframe's load come before it, and so does the
  code of an address that leaves none (`chrome_f37q.txt`, rows Q, Firefox
  the same).
- **At the birth.** An iframe born with a `javascript:` `src` holds its
  birth load until the code has run. The load of a string's document, of
  a navigation begun before the code ran or by it, or of the document
  `document.open()` began there, takes its place, so one
  load fires (`chrome_f37l.txt`, `chrome_f37m.txt` and `chrome_f37s.txt`,
  Firefox the same), and none for a document left open or a navigation
  answered 204; anything else, a refusal included, fires the held load,
  before the page's own. A frame inserted with an address that was answered
  204 has heard no load, so code its `src` then asks fires one too (Chrome;
  Firefox none, row Sdvoid); one inserted without an address had its birth
  load then, and hears no other from code that leaves no string, unless
  its `src` was set before its turn, which leaves it no birth load
  (`os64_html_iframe_birth_loaded`; row Sevoid, Firefox none). With a
  sandbox the table is Chrome's: `""` and `allow-scripts` alone fire no
  load, `allow-same-origin` alone fires the birth load and says the
  sandbox refused the script, both tokens show the string.
- **Where yonder differs** (DEBTS.md): a string that reaches the frames'
  turn with a load in hand is dropped; a frame performs only the last
  `src` set of a task; an address asked by `location`, any address, as
  the page finishes parsing does not hold the page's load; and a frame
  inserted with an address that was answered 204, then sent to code by its
  `location`, hears no load when the code leaves no string, as in Firefox,
  where Chrome fires one (row Sdlocvoid), and nor does one born at
  `about:blank#x` that a later `src` sends to such code
  (`chrome_f37u5.txt`). One Chrome answer is not
  copied: when a string replaces a string's document, or a written one, at
  about:blank, Chrome's `contentDocument` is null for the parent though
  the document says it is of the parent's origin (rows Mwrs, Ntwice and
  O); yonder and Firefox answer the document of a string over a string.

### Where a javascript: string is taken to be run

Every such string becomes code in one function, `address_queue`
(`apps/yonder/scripts.c`): it is handed the address still
percent-encoded, decodes it, and queues it as a task of the document whose
host it is given (`MODE_ADDRESS`). Two functions there call it:

- `yonder_scripts_address`: a link or area of the page on screen, followed
  by a person or by a script's `click()` (`link_followed`, and
  `root_link_beside` beside an ask that waits), or one a frame aims at the
  page (`followed_code`). It runs in the page's document, and its string is
  dropped. One of the page's that names a frame is that frame's address
  (below).
- `yonder_scripts_address_string`, from `frame_js_queue`: a frame's address,
  as `frame_js_ask` judged it.
  It runs in the frame's document. A link or a form aimed at the frame
  asks it, the frame's own, another frame's or the page's
  (`followed_code`), and so does `frame_navigate_to`, for:
  - the iframe's `src`, at the birth or set later, asked by the parent
    document (`frame_navigate`, no `PageAsk`);
  - the frame's `location` (`href`, `assign()`, `replace()`), asked by the
    document whose script set it (libdom `context_navigate`, then
    `frames_navigation_perform` and `page_navigate`; `PageAsk` carries the
    asker's origin and address), and `window.open` given the name of one
    of the page's frames of its own origin, which sets that frame's
    `location` (libdom `d_window_open`), as in Chrome and Firefox
    (`chrome_f37u7.txt`). A frame of another origin runs nothing and
    `open()` throws nothing, where a `location` does (`open_navigate`,
    `chrome_f37z.txt`; it answers the frame, as Firefox does, and Chrome
    opens another window: DEBTS.md).

**A page opened from a file runs one string a frame.** The string's
document of a frame such a page made has a file's origin of its own, so
the page and it do not reach each other, and a second `javascript:`
address the page gives that frame runs nothing (Chrome 159,
`chrome_f37u.txt` and `chrome_f37u2.txt`; `frame_js_commit`). In Firefox
the string's document keeps the page's origin, and the second address runs
(`firefox_f37u.txt`).

These take a `javascript:` string and run nothing: the page's own
`location`, an address typed and the `action` of a form of the page's own
aimed at no frame (libway refuses the scheme, `way_judge` in `session.c`);
`window.open` of a new or another window, and another window's `location`
(`links_open` and `links_navigate`, `apps/yonder/links.c`).

Cases: `YONDER_FRAMES_ONLY=javascript tools/test_yonder_scripts_host.sh`
(`tools/test_yonder_frames_javascript.inc`, with frames off too), the DOM
host's navigation authority part (the SecurityError and the same-origin
asks), and `tools/test_js_runtime_host.sh --string-results` (the engine's
side: each kind, and every allocation of a string run refused). Page read
by eye, served: `tools/pages/frames-javascript.html`.

## A retired realm

**As built, F3.6.** A frame's realm retires when its frame is removed or
navigates away, and code the page kept from it (a function, a promise
chain) can still run. Chrome 159 is the rule here, captured by probe pages
the frames-f3 kit holds (`chrome_f36.txt`, `chrome_f36_k4.txt`,
`chrome_f36_nav.txt`, `chrome_f36_recv.txt`, `chrome_f36_retired.txt`);
each host case cites the row it follows. The rule in one line: a retired
realm keeps answering the question of whose code runs, so it is judged by
its origin, and every act it reaches asks its own gate.

**The origin question.** libjs answers two questions of a role.
`os64_js_query_settings_realm` asks whether a realm may act, which a
retired realm may not; `os64_js_query_origin_realm` asks only whose code
holds the role, which a retired realm still answers and a failed or
staged one does not (userland/libjs/CONTRACT.md § Fast queries). libdom's
`d_origin_binding` is the second over a cluster's members, refusing a
binding whose page has gone (`d_closed`), and `d_settings_binding` stays
the first. Reads ask the origin; acts ask the settings.

**Access** (core.c `member_access`). A retired caller reads and changes
any window of its origin, the page's and a live frame's included, and is
refused another origin's on every member a live caller is refused, given
the cross-origin members (`focus`, `closed`, `postMessage`) as a live
caller is given them. A removed sandboxed frame keeps its opaque origin,
so it reads nothing of the page's. A caller whose page has gone is
refused. The receiver's tripwire (core.c `receiver_caller_admitted`)
asks the same origin question, so the retired code's own History,
Storage and Performance members called on a same-origin window's
objects act on that window (`chrome_f36_xrecv.txt`, `xhlen`, `xls`,
`xperf`). So do the page's calls of members it kept from a removed
frame (`kept.call(history, ...)`): the frame's own
`Function.prototype.call` makes the frame's retired realm the native
caller, and that realm is of the page's origin (`chrome_f37k.txt`,
context K).

**Its window and its code's names.** A removed frame's kept window
answers `closed` true, no parent, top or frame element, its document
kept with no view, its Location the document's address, and its `name`
"" (a set converts and changes nothing). Its `structuredClone`, called by
another realm's code, answers undefined and reads nothing; its own
realm's code, and a call with no script's settings behind it, still
clone, which is how a body its Streams tee is read after it went
(clone.c). A navigated-away window's members answered from its browsing
context (`name`, `length`, `parent`, `top`, `frameElement`, `closed`,
`opener`, `close`, `location`) answer for the window its frame shows now,
called bare by the old code or kept and called on the proxy, and hold
their caller to that window with each member's own cross-origin word, so
its `name` is the frame's, read and written, and a SecurityError across
origins (core.c `d_context_window`; `chrome_f36_wname.txt`,
`chrome_f36x.txt`). A Location object kept from it follows the frame's
document shown now, its entry held to that document (window.c
`location_member`, IFRAME_F4_LOCATION_CONTEXT.md), where Chrome reads
the old document's address and navigates nothing (DIVERGENCES.md). After a
navigation the old code's own names (`window`, `self`, `globalThis`)
are the frame's proxy, which shows the new window, while its bare
`document` is its own old document and a bare `setTimeout` is the old
window's, taken and never run as Chrome takes it (core.c
`d_member_callback`, timer.c `timer_set`; DIVERGENCES.md names the one
call Chrome answers otherwise).

**Its jobs** (libjs runtime.c, the table above `job_eligible`). A promise
job whose incumbent is retired runs either way; one whose owner or entry
is retired runs only when the frame was removed (`retired_by_removal`,
set when the host's discard says the frame's element, or an ancestor
frame's, left its document, `os64_dom_context_discard`'s `removed`, for
that frame and its descendants, and never changed: a realm navigated
earlier stays navigated, and a discard for another reason, a refused
navigation's, a replaced holder document's, the page's going, retires
as navigated). Host jobs, finalization and Web IDL callbacks of a retired
realm never run. When the page goes, libdom's drain closes every retired
realm's jobs (`os64_js_realm_close_jobs`), so nothing of a removed frame
runs after its page.

**Its acts.** Each names its caller and asks its own gate:

| act | a retired caller | Chrome's row |
|---|---|---|
| Location's setters, `assign`, `replace` (window.c `location_member`) and an opened window's (window_open.inc `handle_navigate`) | the value converted to a string, then nothing parsed, nothing navigated, nothing thrown | `hrefset`, `lochash`, `locnav`, `assign`, `sethash`, `search`, `badhref` |
| `location.reload()` | the document reloads, through the cluster's door (it names no source but the document) | `reload` |
| `postMessage` on a live window's own method (message.c) | posted; `source` its proxy while its context shows its document, null after; `origin` its own | `pm`, `reply` |
| `window.open` called on a live window (window_open.inc) | the open asked as that window's own (the entry's popups and sandbox question); the handle readable by origin | `open` |
| timers, rAF, idle callbacks, `queueMicrotask`, listeners, handlers, observers, a media session's action handler on a live window | taken with a live call's answer, and never run: a callback whose realm or incumbent has retired is not queued, and an observer or a handler keeps it to be refused at its call; a NodeFilter throws Chrome's Error, "The provided callback is no longer runnable." (`chrome_f36b_ce.txt`); `customElements.define` refuses (DEBTS.md) (report.c `d_capture_retired`; libjs runtime.c `realm_call` refuses one whose realm retired after it was registered) | `chrome_f36b.txt`, the `A` rows |
| the same on its own window | answered as Chrome answers and never run (F36B's second PR): a timer, a frame or an idle callback is 0 and queues nothing, a listener add stores nothing, a handler set sets nothing, an observer is made and never delivers, the window's own `queueMicrotask` queues none of its own callbacks (and runs a live window's: libdom browsing.c `queue_callback`). The timer, the frame, the idle callback and the handler set are the owner's door's INERT answers (internal.h § THE OWNER'S DOOR, the inert table `inert_rows.txt`); the observer is made through `d_owner_look`; a listener add and a microtask of the retired realm's own are taken and dropped without a throw for their callback's realm (report.c `d_capture_retired`); a timer or a microtask the retired realm's own code sets on its window, whose incumbent no capture holds, is taken and queues nothing (timer.c `timer_set`, browsing.c `queue_callback`) | `chrome_f36w.txt`, the `R` rows; `chrome_f36w_mq.txt`; `chrome_f36_k4.txt`, `gtimer` and `gmicro` |

**Cases.** libjs: `removal.h` (the job table, kind by kind, the close)
and `settings_bridge.h` (the origin query beside the settings query).
DOM host: `--window-identity` (the reads, the old code's names, the
acts, the jobs, the drain), `--window-authority` and
`--binding-authority` (the retired caller's alert and Location replace,
and the receiver's tripwire answering a retired caller of the
receiver's origin and refusing a retired opaque one),
`--frame-message` (a retired poster), `--window-open` (a retired frame's
open for the page, its handle's navigations), `--window-name` (a
navigated-away window's name), `--part retirement` (a retired realm's
Response read and cloned), `--frames-door` (with a removed frame's
kept members called on the page's objects, after the discard and after
the departure has finished) and `--location-context`.
Scripted-page host: `tools/test_yonder_frames_modules.inc` (a removed
frame's `await` resumes; its `import()` rejects). Mutants (written,
anchors checked, not run): `tools/test_js_realms_mutants.py` removal-*,
`tools/test_dom_frames_door_mutants.py` retire-*,
`tools/test_window_name_mutants.py` (the retired window's name), and
`tools/test_dom_mutants.py` message-poster-*. Run:
`tools/test_dom_receivers_mutants.py` receiver-retired-caller-refused,
kept-call-retired-caller-refused and receiver-tripwire-dropped.

## The person's activation

**As built, CLICK-3.** HTML keeps a person's activation per window and
spreads it by its activation notification, to the window's ancestors and
its same-origin descendants. yonder spreads it across a page's hosts as
Chrome 159 does, which reaches every same-origin window of the page,
siblings included (its rows are the kit's
`frames-f3/click/CLICK3_STATE.md`, U1 to U14, each host case citing its
row).

**Which input.** A button pressed, a click, and a key's `keydown` other
than Escape and a modifier pressed alone (Shift, Control, Alt, AltGraph,
Meta, CapsLock; scripts.c `key_activates`). A key pressed with a
modifier held counts. A move and the wheel do not.

**The notification** (scripts.c `activation_notify`). The input marks
the host that heard it, the host of each window above it whatever its
origin, and the host of every live window of the page whose origin is
the same as its own, compared as origins: an opaque origin matches only
itself, so a sandboxed frame's press reaches itself and its ancestors,
and never its sandboxed sibling from the same address. Every door that
delivers the person's input to a host notifies for it
(`activation_note`, `yonder_scripts_pointer`), and input that reaches the
page by way of yonder rather than an event (a media key, a sound's own
page) notifies through `yonder_scripts_activation_notify`. A press in a
frame with no serving host, where no door runs, notifies that frame's
same-origin windows from `frames_touch`
(`yonder_scripts_activation_notify_origin`). `frames_touch` marks each
ancestor's host alone (`yonder_scripts_activate`) rather than notifying
from it: a notification there would carry a cross-origin frame's press
to the top's same-origin frames. A frame's activation is also kept on its
Page for a host made after the input; what that mark does not follow is
a DEBTS row.

**Using it up** (`yonder_scripts_activation_consume`). The asking host's
transient activation decides, as before; using it up clears every host's
of the page, so one popup or one fullscreen request leaves no window a
second, but for a host made later from its Page's mark (the DEBTS row).
`hasBeenActive` is never cleared.

**`navigator.userActivation`** (libdom window.c, modern.c's row). One
`UserActivation` a window, the same object at each read, its
`isActive` and `hasBeenActive` asked of the host's provider
(`os64_dom_set_user_activation`, dom.h) at every read, which yonder sets
on every binding it presents from the host's own two answers. No
constructor; a getter called on anything else throws TypeError, and one
taken from another window's prototype answers for the window its
receiver belongs to (internal.h § THE RECEIVER'S BINDING). A worker
has the interface object and no navigator member. A window that has
departed (a removed frame's, kept by its page) reads false and false: its
departure detached the provider, and the notification visits live hosts
alone.

**What this changes for activation's readers.** Each reads the asking
window's own host, as before (the top was already activated by a press in
any frame, through `frames_touch`). Two things are new: a same-origin
frame is activated by a press in the top or in a same-origin sibling, so
it may now open a window, go fullscreen or start sound after one; and
using the activation up spans the page, so a frame's popup leaves the top
none for a second one. A cross-origin or sandboxed frame gains nothing
from a press outside it, so its navigation of the top still needs its
own.

Cases: DOM host `--part modern,worker,child-install` (the interface's
shape, a provider moving the answers, a worker, two windows two objects,
each window's getters called on the other's objects); scripted-page host
`YONDER_FRAMES_ONLY=input` (`fi_user_activation`: U3, U5 to U8, U10,
U13, U14, and a frame with no script). Mutants:
`tools/test_yonder_frames_input_mutants.py` ua-* and
`tools/test_interfaces_mutants.py` ua-*, run after review.

## What the open slices do now

Source reconciliation at `91ad9413`; these are integration obligations,
not a claim that the remaining changes are one-line extensions.

- **0e P1-W — DONE as asked.** `frameElement`, `length`, `top`, `parent`,
  `origin`, `isSecureContext`, `originAgentCluster` are answered by
  browsing.c's `context_answer` from the window's browsing context, none
  installed as a constant; its comment names this section. F1 teaches
  that function a frame's context.
- **0e P2b — DONE as asked.** message.c's `MessageEvent` and message task
  have separate poster/target roles, presently the same binding;
  clone.c's record is runtime-owned. F1 supplies caller attribution,
  the second binding and their lifetime rules.
- **0e P3a — HALF LANDED.** `window.name` lives on the browsing context's
  name, and on the binding's own with no context, and is the window's
  across its navigations (§ The window's name, F3.8). Not landed: `open`
  with `_self`/`_parent`/`_top` is a navigation ask that takes a stable
  target context.
- **0e P3c — LANDED** (F.4's WindowProperties, every binding's since
  2026-12-21): named access on the window resolves frames by name first
  (the standard's order: the child contexts, then the tree's named
  elements); a binding with no origin has no child contexts, and its
  elements alone answer. DEBTS: "Window named access is absent", paid.
- **Slice 3 (modules) — LANDED, map per host.** `struct yonder_modules`
  hangs off the page's script host with the runtime, the import map and
  the record's compile totals. Since F.7.20 a frame's member host has a
  map of its own too, its realm's loader (libjs keeps a loader per realm),
  and the compile totals and the caps are the page's, kept on the root
  host (§ As built, F.7.20).
- **RELAYOUT 5b/5c — LANDED as asked.** The cascade and the memo are per
  Page; a frame's box is replaced with no intrinsic size.
- **WIRE.md PR 1 — LANDED.** `Sec-Fetch-*` are sent per request kind
  (agent.c); a frame's navigation is `Sec-Fetch-Dest: iframe` with
  `-Site` from the initiator document and no `-User`, one more kind.
- **WIRE.md PR 2 and the SameSite row — the sentence stands.** A request
  carries its "site for cookies", the top-level page's site, beside its
  URL from the day the SameSite row is paid. Derivation must include the
  ancestor chain: the top-level site alone is insufficient for a child
  under a cross-site ancestor. Until then cookies follow the existing
  destination policy, with this gap explicitly retained in DEBTS.
- **Shadow DOM, Range, load events — landed after the list and touched
  it.** Focus records `(node, document)` already; a Range is one
  document's and never crosses; a document's `load` is owed through
  `os64_dom_readiness_after` for the document in hand. These are useful
  seams, but host routing, child load blockers, cross-realm wrappers and
  lifetime tests are still frame work.
- **Every yonder change from now on.** The Page in hand, never `g.page`,
  and no new file-level static that is really a page's. Root-specific
  browser chrome may deliberately use `g.page`; document operations must
  receive or resolve their owner. F2 audits both categories.

## HTTP/2 coordination

H2.2 places a shared connection admission queue beneath fetch: HTTP/1
requests for the same pool key queue behind the six-connection limit;
the later H2 transport multiplexes streams under its own limits. A
frame uses the existing fetch/pool path and owns its request lifetime,
not a private connection pool. Queued requests count as pending, and
cancelling a frame removes its queued/in-flight work without cancelling
a sibling's shared connection. Test many same-host frames when H2.2 is
available. F1/F2 do not depend on HTTP/2 protocol support.

If frame or Worker work needs a thread to wait for another, use H2.0's
`os64/bell.h` once landed. Its one-waiter/many-ringers notification wakes
a consumer to inspect its synchronized queue; rings are not payloads or
message counts. Keep payload ownership, cancellation and teardown in the
queue protocol. Do not introduce a new pipe-based wake for that use.
The window's existing GUI/ticker notification path need not be replaced
just to implement frames. WORKERS.md's waits are that bell.

## Workers

WORKERS.md (2026-11-07) gives a page dedicated workers: a thread and a
runtime of its own per worker, messages as packed clones through
mailboxes, fetches relayed through the window. It hangs off this design
at three points, stated here so neither doc bends the other:

- **A worker belongs to a document, and a document is a Page's.** The
  `Worker` constructor runs in a realm; the worker it makes is owned by
  that realm's Page (its origin, its base URL, its CSP when there is one),
  listed on that Page, and terminated when that Page departs — a frame's
  departure ends the frame's workers and leaves the parent's alone.
  Carry the document identity, not just the window identity, in the
  worker's fetch relay and queued delivery.
- **A worker has a separate runtime.** Its own realm executes on its
  worker thread; it does not join the frame tree's runtime/cluster. The clone's
  packed form (W1) is what crosses, so a message to a worker is bytes and
  a message to a frame is the record — the same writer, two readers.
- **A port's transfer** to a frame is F.18's (§ postMessage, As built
  (F.18)): the record carries the port object, which serves windows of
  one runtime. To a worker it is W3's, which needs the packed form.

## The oracle

web-platform-tests at the runner's pin (`a699fb16` at this revision).
Use the runner's two origins and extend its fixture serving to child
document requests. Audit redirects, response headers, dynamically served
resources and HTTPS needs per test; a local file mapping is not proof of
those wire behaviors. The directories below are the target set; the
window-object and messaging subsets are already fetched. Add missing
directories to `tools/wpt_fetch.sh`. Each implementation PR names its
REQUIRED files from the pinned checkout, records a fresh baseline and
has Fable read that selection:

- `html/browsers/origin/cross-origin-objects/` — the cross-origin list,
  property by property, with the exceptions. Select the complete security
  cases from the pin; this is the test of ruling 4 that the reviewer
  reads first.
- `html/browsers/the-window-object/` — the indexed and named frames
  and their property descriptors, `self-et-al` across
  frames, `frameElement`.
- `html/browsers/windows/` — browsing-context names, nesting, `top`,
  `parent`, the initial about:blank.
- `html/semantics/embedded-content/the-iframe-element/` — `src`,
  `srcdoc`, `sandbox`, `load`, `contentDocument`, the load-event delay.
- `webmessaging/` — `postMessage` origin rules, `source`, `data`,
  `origin`, and since F.18 its pages that move a port through a frame
  (`event.ports`, `postMessage_MessagePorts_sorigin`,
  `Transferred_objects_unusable`, `postMessage_dup_transfer_objects`),
  which `tools/wpt/expected/webmessaging.txt` excludes by name until the
  runner has a frame.
- `html/browsers/browsing-the-web/navigating-across-documents/` — the
  frame navigations; the pages that need `window.open` excluded by name.

Revisit the frame exclusions in `css/cssom-view` and `dom/nodes`, fetch's
`multi-globals` and `response-clone-iframe`, and `webstorage` event pages.
The old counts (nine view pages, 488 node failures) are historical, not
this refresh's measurements. A two-realm DOM harness can test F1 without
visible frames; WPT pages that create real iframe elements also need the
host integration from F2. Do not claim those passes at F1 merely because
the binding can construct a second realm.

The WPT, scripted and replay hosts include Yonder's loop, but their fake
wire, completion conditions and root-only observations still need frame
coverage. Record child URL, parent/document identity and load generation
in retained resources, so two frames using the same URL or navigating
repeatedly replay unambiguously. Update record grammar/parsers, fixtures
and backward compatibility together; this is more than an exclusion edit.

The host harnesses: the DOM host gains a two-document runtime (one
cluster, two realms, two bindings, no layout, no network) and proves the
proxy's forwarding, the cross-origin list with a mutant per property, the
wrapper-per-document rule, `postMessage` across realms with the clone,
and the retired-realm rules (a job of a retired realm runs only as § A
retired realm allows; the
ownership model retains backing while reachable objects need it and
reclaims it at its documented boundary). Exercise retained Blob bytes,
Canvas objects, functions and adopted nodes, not just `contentDocument`.
Use ASan/UBSan with leak checking enabled, including the supported
outside-sandbox run if sandbox attachment is denied. The scripted-page
host gains frames: the about:blank at
insertion, `contentDocument.write` into it, `src` loads answered from
the harness's fake wire, the load delay, the depth and count bound, the
server's refusal, each sandbox flag with a mutant, a frame removing
itself from its own handler and from a timer, the layout-after-parent
order with a viewport-driven media query, hit testing through the box,
and the record's folded counts. Add simultaneous parent/child animation,
child-only damage, stale network arrivals, aggregate-memory refusal,
repeated frame creation/removal, and fairness under a busy sibling. The
replay host covers nested/repeated-URL frames and navigation, including
an old corpus record with no frame resources.

## The cut

The mergeable slice map and status live in [IFRAME_TRACKER.csv](IFRAME_TRACKER.csv).
[IFRAME_TRACKER.md](IFRAME_TRACKER.md) defines its upkeep, the slices
the stages below break into, the order they are built in and the rules
that hold a slice to its size (its § The 2026-12-04 recut). Detailed
tasks belong in each slice's implementation brief.

| Cut | Builds | Oracle | Owner |
|---|---|---|---|
| F1 | realms and realm-aware services in libjs; pre-execution job filtering; the cluster, cross-arena ownership/adoption, context validation, WindowProxy and Location security, cross-realm messaging; independent retirement only after its proof | two-document host cases, retained-object and adoption tests, interrupt/failure injection; WPT subsets runnable without the F2 host | Builder assigned per PR; **Fable reads** security and lifetimes; libjs owner confirms interrupt soundness; Codex review |
| F2 | stable browsing contexts and Page trees; per-frame navigation and response policy; shared scheduling/animation; aggregate admission; layout, paint, input, menus, diagnostics/replay; refuse sandboxed and unsupported srcdoc loads until F3 | host cases and newly runnable frame WPT files; mixed-origin/nested frames, animation and navigation in QEMU and on the P5 | Builder assigned per PR; **Fable reads** departure and scheduling; Codex review |
| F3 | the stream fed from memory (`srcdoc`, and the `javascript:` string result DECLINED.md names); `sandbox`'s flags; the `storage` event across the tree | `the-iframe-element`'s `srcdoc` and `sandbox` pages; `webstorage`'s event pages | Opus; Chris |

F1/F2/F3 are dependency stages, not three mandatory large branches. F1
also touches libhtml ownership and the script host, even before F2 changes
visible frame layout. Suggested reviewable cuts are:

1. Realm API and runtime-service routing, preserving the existing
   single-document entry points and behavior.
2. Binding/arena ownership, cross-document adoption and retirement proofs
   in a two-document harness.
3. WindowProxy/Location gates and cross-realm messaging; enable them only
   with the complete security and lifetime contract.
4. Host Page/context routing, then visible frame loading, rendering/input
   and replay in coherent increments. No shipped intermediate step may
   run a frame while silently ignoring its sandbox or framing policy.
5. F3's srcdoc, sandbox and coherent storage/event behavior.

Each cut is a PR into the `frames-integration` branch, merged there by
Fable after Codex's clean round; `userland` is merged into that branch as
it moves, and the branch reaches `userland` through Chris's review of
the whole of it. A long-lived branch is the price of merging without him
slice by slice: it is where he tests the arc as it grows. The slice's
brief states the concrete ownership and budget decisions and the test
set before its code.

Each PR states its applicable WPT counts before and after, the tally's
`iframe` count against the records, the corpus count, and for F2 the P5
on the Tier 1 acceptance pages beside Chrome, by outcome and not by name.
MODERN_WEB.md gains the as-built sections; DEBTS.md's frames row ("No
frames: an `iframe` has no document, and there is no `window.open`") is
split when F2 lands: embedded documents can be paid without marking
`window.open`, deferred sandbox/srcdoc behavior or joint session history
as implemented. Keep the remaining rows and explicit divergences visible.

## Rulings

Both ruled by Chris on 2026-10-23 as leaned, "until I actually use it
and have a chance to regret my decision": the day the P5 says otherwise,
the row reopens and this section says why.

1. **A frame's navigation adds no session entry** (ruling 6). The lean
   is stated there. The alternative is the standard's joint history,
   which costs a design of its own and gives Back the behaviour people
   install extensions to remove.
2. **`window.open` stays a blocked popup** through this design, with the
   status line saying so. The lean is yes; the alternative is a second
   GUI window per `open`, which is the honey-do's "new window before
   tabs" and a design about windows, not frames. WINDOW_OPEN.md is that
   design and replaces this ruling: a second yonder per `open`, asked
   about under `popups = ask`, its default.

The 2026-12-04 workflow ruling (IFRAME_TRACKER.csv Q1) replaces the
2026-11-09 one of short-lived cuts landing on `userland`: the cuts gather
on `frames-integration`, Fable merging, Chris reviewing the whole. Ownership and
aggregate-budget details called out above require implementation briefs
and proof; they are not silently settled by this document's older claims.


## Risks named

- **The proxy on every global access.** Each `window.x` read crosses one
  exotic get and one forward. The DOM host measures the scripted
  fixtures before and after; the budget is a few percent, and if it is
  more, the fix is caching the forward's target per call site, not
  exposing the global.

  **As measured on the P5 (F.7.2, 2026-12-05).** `yonder
  --exit-when-loaded` on the JS benchmark's parts, Chris's `yonder.conf` with
  and without `frames = on`, milliseconds for 10 rounds, 3 runs each;
  before is install 2ef389d31, after is d88e42175 (F.7.10 to F.7.13):

  | part | before off -> on | after off -> on |
  |---|---|---|
  | window (~460K accesses a round) | 128 -> 1284 (x10) | 129 -> 299 (x2.3); +37 ns an access, was +250 |
  | dom | 48 -> 62 (+29%) | 35 -> 40 (+13%, runs 38 to 42); new chained page 37 -> 39 |
  | misses `window.x` (3000 named) | 4.5 -> 1925 | 4.4 -> 8.1; +185 ns a miss, was 96 us |
  | misses `typeof x` | 5.5 -> 960 | 5.1 -> 6.3 |
  | misses `'x' in window` | 3.9 -> 958 | 3.9 -> 7.9 |
  | plain | 78 -> 94.5 | old page 80 -> 94; new chained page 79 -> 77 (the arena cliff, not the switch) |
  | bare `document` read x100K (new part gdoc) | - | 38 -> 58: +20 ns a read |
  | protoread (new) | - | 1.0 -> 2.5 |
  | startup, timers (new) | - | 65 -> 65; 509 -> 509 |
  | callbacks as shipped (each round ends on a `setTimeout(0)`, so rounded to the timer tick) | 300 -> 400 | 281 -> 317 |
  | callbacks, no timer at the end (5000 events, thens and microtasks a round) | - | 177 -> 228.5 (+29%) |
  | of which an event listener (50,000; 2 runs) | - | 76.8 -> 114.7: +760 ns (+49%) |
  | of which a promise reaction (50,000; 2 runs) | - | 82.1 -> 83.3: 0 |
  | of which a microtask (50,000; 2 runs) | - | 34.4 -> 42.6: +164 ns (+24%) |

  Not re-measured: a page with no scripts, which arrived 22 ms off and
  49 ms on before the cures (cure E is in F.7.4's design).

  What was ruled: Chris accepted `window.` access at 2.3 times
  switch-off on 2026-12-05, and the engine's forwarding object that would
  take it lower stays booked. The plain row is the engine's allocator
  (its arena cliff) and not the switch: the new chained page reads 79 ->
  77. The listener's +760 ns was two clock reads a listener call,
  each a system call on os64 (about 365 ns on the P5, measured: a million
  `Date.now()` against a million `Math.abs`); F.7.14 removed both (a
  callback reached inside a call reads no clock, libjs CONTRACT.md § Fast
  queries), and the listener row after it is not yet measured on the P5.
- **Realm retirement while objects live.** A retained function can enter
  its creation realm after its frame leaves. Retain valid backing and
  define which host activity is disabled; existing windowless documents
  are not a substitute for this lifecycle. Tests must distinguish memory
  safety, continued access to detached objects, and any deliberate
  departure-policy divergence.
- **Adoption across arenas.** The existing same-arena operation is not
  the required implementation. F1's ownership proof is a dependency of
  shipping frame documents that can exchange nodes.
- **The bound.** Depth 8 and 64 frames are chosen for the Tier 1
  acceptance pages using the original census (146 `iframe` lines across
  41 sites). Recheck those assumptions in F2; active frame count alone
  does not bound memory retained by departed documents.

## Source references for the implementation briefs

- [HTML agents and agent clusters](https://html.spec.whatwg.org/multipage/webappapis.html#agents-and-agent-clusters)
- [HTML WindowProxy and cross-origin operations](https://html.spec.whatwg.org/multipage/nav-history-apis.html#crossoriginproperties-(-o-))
- [HTML iframe processing and sandbox](https://html.spec.whatwg.org/multipage/iframe-embed-object.html#the-iframe-element)
- [QuickJS runtime/context and class contracts](https://bellard.org/quickjs/quickjs.html#Runtime-and-contexts)

Standards describe observable behavior; the source map above describes
what Yonder has built. A proposed API or a listed oracle is not evidence
that its behavior already exists or passes.
