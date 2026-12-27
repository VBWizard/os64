# WINDOW_KEPT.md — a frame's first document in the window it was born with

*A slice of the frames arc ([IFRAME.md](IFRAME.md)). HTML reuses the
Window of a frame's initial about:blank for the frame's first same-origin
document: script that took the frame's window, armed a timer on it or
wrote an expando to it while the about:blank showed finds all of that
still there when the document arrives. This file is the contract, the
lifecycle, who owns what, what Chrome 159 was measured doing, and where
os64 differs.*

## The contract

**A frame keeps its window for its first document when all of these
hold**, and otherwise the document gets a window of its own, as every
other navigation does:

1. **Its iframe was inserted with an address**: when the element became
   connected it had a `srcdoc` (any value, empty too), or a `src` whose
   value, with ASCII whitespace stripped, is neither empty nor
   `about:blank` (ASCII case-insensitive, optionally followed by `?` or
   `#`). libhtml decides this at the insertion and records it on the
   element (`H_IFRAME_ADDRESSED`, read with `os64_html_iframe_addressed`);
   a `srcdoc` or `src` set later, even in the same task, does not count.
   This is what Chrome does (variants b, c, i, j below, and a srcdoc
   frame touched before its document arrives, frames-f3 kit
   `chrome_f32.txt`'s `kept:` rows), not what HTML says (§ Divergences).
   A srcdoc document kept is still one that inherits: its origin, base
   and cookie address stay its parent's.
2. **No document has committed through the frame since**, and the frame
   has not been sent to about:blank before its first document (yonder's
   `Page.frame_keepable`, which `frames_birth` sets when the birth queued
   the address's load). A later `src` change before the first answer
   keeps eligibility: the insertion counts, not the address that finally
   commits (variant g).
3. **A script reached the window while the about:blank showed**, so the
   frame was admitted (yonder admits a frame at its first touch or its
   first script). Its context was then made INITIAL
   (`os64_dom_context_create_initial`). An untouched frame's first
   document commits with no window to keep, and the window made for it
   later is not initial.
4. **The arrival is same origin with the window** (`way_origin_same`; an
   opaque origin is the same only as its own token) and is a document the
   HTML parser reads: HTML, text, or yonder's picture page. A sound's page
   in a frame is an empty stand-in and takes a new window (§ Debts).
5. **libdom's prepare agrees** (`os64_dom_context_keep_prepare`): the
   engine and the cluster are quiescent and the binding is at rest. A
   refusal changes nothing and the arrival takes the ordinary path.

## What is kept and what begins again

The binding IS the window, so nothing moves between objects: each field
of the binding is either the window's and kept, or the document's and
reset at the commit to describe the new document.

| kept (the window's) | begins again (the document's) |
|---|---|
| the global, the window proxy, every object script took from them (`location`, `history`, `navigator`, `performance`, `customElements` and its definitions, constructors) | `document` (the arrival's), its address, referrer, fallback base, Last-Modified, `readyState` "loading" |
| expandos and top-level `var`s, `window.name` | a new Selection (the left document's `getSelection()` answers null) |
| timers and intervals, window listeners (`load`, `DOMContentLoaded`, `message`) and `on*` properties: they fire for the new document | a new navigation timing entry, on the same `performance.timeOrigin` |
| user activation, sticky and transient (the member's, and yonder's `touched`) | `history.state` null, the session entries of the about:blank |
| storage, the realm, the context, the member host | the script items, owed events and module map (yonder's member) |

**The document left behind** stays in the arena with its nodes, a
document with no window: `defaultView` null, `readyState` "complete",
`getSelection()` null, its `compatMode` as it was, its scripts never run
again, its media elements paused and let go. It answers as a document
`createHTMLDocument` made does.

**Requests the about:blank still has out** are cancelled with their
producers at the commit. Each fails in a task of its own on the window's
message queue, in the order the requests were made: a fetch rejects with
TypeError, an XMLHttpRequest takes its abort steps (`readystatechange` at
DONE with status 0, then `abort` and `loadend`). An answer the producer
still delivers for a cut request is discarded, and an XMLHttpRequest's
timeout that comes due before the failure does nothing.

## The lifecycle

Columns: the frame's context, its binding and realm, yonder's member host
(`f->own`), and the arena's documents. **K** rows are the kept window.

| # | state | context | binding / realm | member | documents |
|---|---|---|---|---|---|
| 1 | born, untouched | none | none | none | arena A, its document the empty about:blank D1 |
| 2 | touched (admitted) | made; initial when rules 1 and 2 hold | B1 / R1 | M1 | A: D1 |
| 3 | its load queued or fetching | unchanged | unchanged, serving timers, fetches, messages | M1 unchanged: its about:blank is "complete" already, so the navigation's start aborts nothing (nothing released, nothing owed) | unchanged |
| 4 | head in, not kept | replaced: B2 active, generation + 1, not initial | B2 / R2; B1 departed and finished | M2; M1 ended and freed | a new arena A2 |
| 4K | head in, kept | generation + 1, not initial | **B1 / R1 kept** | **M1 renewed** | A: D2 the arena's document, D1 held in A |
| 4K-r | kept, refused at the prepare, the parser or the commit | unchanged by the keep, then row 4 | as row 4 | as row 4 | the arrival parser destroyed before its promote gives back every node it made: A as it was |
| 5 | navigated again | row 4 | new | new | new arena; A goes with the cluster |
| 6 | removed, or its page departing | discarded | departed and finished | ended | A, both documents in it, freed once by the cluster |

What holds in every K row: everything fallible (the prepare, the arrival
parser) comes before anything changes, and libdom's commit refuses only
when something ran since its prepare, which leaves the record and the
parser the caller's. The window is never half kept.

## Who does what

**libhtml** (`html.h` § AN ARRIVAL, AND THE PROMOTE).
`os64_html_parser_for_arrival` makes a new DOCUMENT node in the frame's
arena and a parser with the page parser's behaviour that builds it;
`os64_html_document_promote` makes that document the arena's and the
parser the arena's own, moves the arena's version and placement stamp,
and tells the mutation listener nothing (no node moved).

**libdom** (`frames.h` § A FRAME'S FIRST DOCUMENT and § THE KEEP;
`window_keep.inc`).
`os64_dom_context_keeps` is the pure question. The keep is three calls,
because the host's fallible step (the arrival parser) comes between
libdom's checks and its commit: the PREPARE checks and makes everything
the commit will use (the address, referrer and fallback base copies, the
Selection, the
navigation entry, one message per request in flight), the COMMIT is
allocation-free and promotes the parser, swaps the per-document fields,
discards descendant contexts and settles (the left document's media, the
census, the window's name index, the request cut), and ABANDON frees an
unused record. The prepare refuses BUSY for any of: the engine or the
cluster not quiescent; a script, event, timer, frame or idle callback,
report, installation or name listing under way; a fullscreen element or
request; a Web Animation the binding holds; a CSS animation its last
animation step saw.

**yonder** (`yonder.c` `frame_keep`, `frame_commit_kept`; `scripts.c`
`member_renew`).
- `frame_open` is the one door for a frame's HTML, text and picture
  bodies, so the decision is made there once, by `frame_keep`: the
  prepare, the arrival parser in the frame's arena, then the kept commit.
  Any refusal before the commit takes `frame_commit`, the ordinary path.
- `frame_commit_kept` drops the frame's own frames, commits through
  libdom (`yonder_frame_keep`), lets go of what the Page gathered of the
  left document (`frame_document_leave`, which moves the Page's serial),
  writes the facts every commit writes (`frame_commit_facts`), and renews
  the member for the new document (`yonder_frame_renew`). The arena and
  state stay the cluster's, and the person's touch stays.
- **A member host has two serials.** The WINDOW serial, set at admission
  and kept by the renewal, names what the window owns: a script's
  requests (libdom fails a cut one itself) and the providers installed
  with the binding. The DOCUMENT serial, the Page's at each commit, names
  what the document owns: a script item's fetch, a module's. Each answer
  is routed by the one that names its owner (`scripts_for_window`,
  `scripts_for_document`), never either, so an answer meant for the
  about:blank's items finds nothing once the window shows the next
  document.
- **The renewal** keeps the binding, realm, context, window serial,
  activation, storage and trees; it releases and drops the items (the new
  document's begin at 1), lets go of owed events, ends the module map and
  makes the new document's at once (the engine idle), and takes the new
  document's address, referrer, fallback base, encryption, Last-Modified
  and serial.
- **Input keyed on a frame** (`frame_input_still`, `PointerDefault`)
  compares the Page's commit count (`frame_commits`) as well as its
  identity and arena pointer: a kept commit leaves both of those
  unchanged, and the count moves at every commit. The Page's serial would
  not do, since a restyle that restages its sheets moves it too.

## What was measured

Chrome 159, headless, against a local probe on 127.0.0.1: a parent page
takes references to and arms things on its frame's window while the frame
shows its born about:blank, sends it to a same-origin document answered
300 ms later, and reads everything 2.5 s after that document's `load`.

| variant | what it does | Chrome 159 |
|---|---|---|
| a | `src` set before the iframe is appended | **kept**: every object the same but `document`; timers, intervals, window listeners, `onload`, expando, `var`, `customElements` definitions, `timeOrigin` kept; a fetch in flight rejects with TypeError at the commit; `pagehide` fires; the left document reads `defaultView` null, "complete", "about:blank" |
| b | appended with no `src`, armed, then `src` set in the same task | new realm |
| c | as b with nothing armed | new realm |
| d | as b, `src` set 100 ms later | new realm |
| e | a real click in the about:blank, then the document | activation kept (`hasBeenActive`, `isActive` true in the new document) |
| f | `pushState` on the about:blank, then the document | the push replaced the initial entry; the new document reads `length` 2, `state` null |
| g | `src` changed to a second address before the first answers | the second keeps the window |
| h | `src` set to about:blank before the first answer, then to an address | about:blank commits a new document on the same window; the address then gets a new realm |
| i | `src` "about:blank" before the append, the address in the same task | new realm |
| j | appended with no `src`, `src` set unread, the window first read 100 ms later | new realm |
| k | XMLHttpRequests in flight at the commit | `readystatechange` 4 / status 0, `abort`, `loadend`, inside the commit |
| l | `open`/`write`/`close` on the left document | as on any document a script made |
| m | the first document a same-origin `text/plain` body | kept, exactly as a |
| n | the first document a same-origin picture | kept, exactly as a |

`getSelection()` is a new object after the keep in a, m and n; the left
document's answers null.

## Divergences

Each is a line in `DIVERGENCES.md` too.

- **Eligibility is the insertion's, as in Chrome, not HTML's.** HTML
  reuses the initial about:blank's Window however the address arrived;
  os64 keeps it only for an iframe inserted with a `srcdoc` or an address
  (variants b, c, d, i, j).
- **A navigation to about:blank before the first document keeps the born
  document** and fires nothing at its window (the iframe has its `load`),
  where Chrome commits a new about:blank on the same window and fires its
  `DOMContentLoaded` and `load`. What a script put in the born document
  stays here and goes there. The next document gets a new realm in both
  (variant h).
- **The requests the about:blank leaves behind fail a task later**, after
  the new document has taken the window, where Chrome fails them inside
  the commit, before the new document's first script.
- **The keep is refused while the binding is busy**: a fullscreen element
  or request, a Web Animation the window holds, or a CSS animation still
  running in the about:blank make the arrival take a new window, where
  HTML would keep it.
- **A Selection held from before the keep throws** TypeError from its
  members, where other browsers answer it as an empty selection.
- **A navigation timing entry held from before the keep reads the new
  document's times**, where other browsers' keeps its own.

No `pagehide` fires at the commit, where Chrome fires one: yonder fires
`pagehide` for no document, which is a feature of its own and not this
slice's difference.

## Debts

Rows in `DEBTS.md`:
- one DocumentTimeline serves both documents of a kept window;
- a `pushState` on the born about:blank adds a session entry, where HTML
  and Chrome replace the initial one (variant f);
- a frame's first sound document gets a new window;
- a module the about:blank loaded is served to the next document of the
  kept window when it imports the same address, since the engine's module
  records are per realm;
- an image in a document with no window still fires its `load` and
  `error` events;
- a media element a script carries from the about:blank into the new
  document plays nothing until a `load()`;
- an XMLHttpRequest the keep cut, opened again by a script before its
  failure's task, never fires `abort`.
