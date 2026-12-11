# WINDOW_OPEN.md — a page opens a window: a second yonder and a pipe

*Modern Web arc. Design by Fable, 2026-12-11, at `integration-1211`
e4e2f88a5; revised the same day after Quinn's review
(`WINDOW_OPEN_REVIEW.md`, nine findings, all taken: § 12 says where each
went). A design, not an as-built record: each slice adds its own "As
built" section when it lands. It replaces IFRAME.md's decision 9 and
ruling 2 ("`window.open` stays a blocked popup"), which said a second
window was "the window model's design, not the frame's". This is that
design. Chris ruled the shape (a second process and a pipe) and the
setting (allow, ask, off) on 2026-12-11.*

## 1. What asked for it

A login page offers "continue with" a third party. Its button is a frame
of the third party's, which works since the iframe arc. A press makes the
third party's library, running in the login page, call

```js
w = window.open(address, "a_name", "width=500,height=600");
if (!w || w.closed) fail(); w.focus();
```

and then wait for a `message` event whose `source` is `w` and whose
`origin` is the third party's. The window it opened shows the third
party's own sign-in pages, which set the cookie that says who signed in,
and ends by calling `window.opener.postMessage(result, origin)`. The login
page's handler then makes a request that must carry that cookie. yonder has
no `window.open`, so the page stops at a TypeError.

That is what this design builds: **open, closed, close, focus, a message
each way, a navigation each way, and one cookie jar between the two.** The
library never touches the other window's document.

## 2. The decision

**The opened window is a second yonder process**, as "Open Link in New
Window" already makes one (`context_open`), **with a pair of pipes to the
yonder that opened it.** Each side holds a small object in JavaScript that
stands for the other window, and every operation on it becomes a record on
the pipe.

Rejected:

- **A second window in the same process, in the opener's cluster.** It is
  the faithful one (two same-origin windows could reach each other's
  documents), and yonder cannot host it without becoming a different
  program: the top-level page is file-scope state (`g.page` by address in
  about 360 places, the scroll, the paint cache, the parse, the web fonts),
  and the JavaScript runtime and the DOM cluster are made for one top-level
  page and retired when it navigates (`ensure_runtime`, `retire`). That
  refactor is tabs, and it is not this slice.
- **A floating panel in the opener's window, built from a frame.** A frame
  needs a parent element at every step (its box, its layout, its paint, its
  input, its scripts member); the panel would die when the opener
  navigates; and a sign-in page would be shown with no address field of the
  browser's own, inside a page that could draw a false one.

**What the decision costs**, said once here and booked in DEBTS.md: two
windows of the same origin cannot reach into each other. `w.document`,
`w.someFunction()` and `window.opener.someFunction()` throw a
SecurityError, as they do in other browsers when the two are of different
origins. Everything a window of ANOTHER origin may do in other browsers
works here, for every pair of windows.

## 3. The words

- **Link**: one opener-and-opened pair: two pipes, the opened process's ID,
  and each side's state.
- **The opener end belongs to a browsing context**, the one whose script
  called `open`: the window's top-level context, or a frame's. The top-level
  context lives as long as the window and through every navigation of it;
  a frame's lives through that frame's navigations and ends when its
  element leaves the page or the page above it navigates. The link ends
  with its context (§ 6). **The opened end belongs to the opened window's
  top-level context.**
- **Parent link / child link**: the opened yonder has one parent link; any
  yonder has up to 8 child links. A window can be both.
- **Handle**: the JavaScript object that stands for the window at the other
  end. `window.open` returns one; `window.opener` is one; a `message`
  event's `source` is one.
- **Mirror**: what a side last heard of the other: whether it can still be
  reached, and the address of its document. Reads are answered from the
  mirror, so no read ever waits on the pipe.
- **Severed**: the two windows are both open and no longer stand for each
  other. The opener's handle reads `closed`; the opened window's `opener`
  is `null`.

## 4. The setting, and admission

`popups = allow | ask | off` in `yonder.conf`, and a row in Settings.
The default is **ask**.

**Admission comes first and is the same for every window a page asks
for**, whatever kind of window it then gets: `window.open`, with or
without `noopener`; a link or form with `target=_blank`; a script's
`click()` on such a link. In order:

1. `off`: refused. The status line says the page tried to open a window,
   and the record counts it.
2. **The limit**: 8 live windows that this window's pages have opened,
   linked or not, counted by process (an unlinked one until it is reaped).
   A ninth is refused and counted.
3. **One question at a time**: an ask while a question is up is refused
   and counted.
4. **Whether to ask.** A link the person pressed themselves is never asked
   about under any setting but `off`: libdom already tells that press from
   a script's (`user_activated`, the default action of a trusted click).
   Otherwise: under `ask`, always. Under `allow`, only when nobody has
   pressed a key or a button on this page (the host's sticky activation,
   `yonder_scripts_activated`, which a page's frames share): that is the
   window an advertisement opens.

The question bar asks "*origin of the asking context* wants to open a
window at *host*. Open it?". **Yes** starts the window. **No**, or the
asking context ending, closes the link.

**Then the kind of window.** A LINKED window: `open` returns a handle at
once, before any answer. That is what a pipe buys: other browsers' blocked
`open` returns `null`, and the person allows the window and presses the
page's button again; here the page waits on a window that is, as far as it
can tell, slow to arrive, and a No reads as a window its person closed. An
UNLINKED window, for `noopener`, `noreferrer` (which implies `noopener`
and sends no referrer, HTML's window open steps, step 12),
`rel=noopener`, and `target=_blank` (which implies it): `open` returns
`null` whatever the answer, as the standard says, and the window that
starts has no opener. It is started the same way as a linked one and
severed at birth (§ 6), so it is counted, asked about, and given the
initiator and the cookies the same way.

An `open` that names an open child link's name navigates that window
instead of making another, when the asking context is the one that opened
it; that passes steps 1 and 4 and not 2.

A `target=_blank` link opening a new window is new behaviour (it replaces
the page today).

## 5. The pipe

`os64_pipe` twice, and `os64_spawn_redirected("/bin/yonder", argv, down[0],
up[1], -1, 0)`: the child reads the opener's records on slot 0 and writes
its own on slot 1. Its arguments are `--opened` and nothing about the
page: the address, the name, the size and who asked arrive as records, so
the first load and every later one take the same door (below). The opener
closes its copies of the child's ends at once (io.h: mandatory).

**One writer and one reader an end, kept so.** The end of a process is
then an end-of-file at the other, which is how a side learns the other is
gone, with no heartbeat. Two things would break it, and both are closed:

- *A program the opened window starts.* `os64_spawn` hands a child this
  process's own slots 0 and 1, which in an opened yonder are the link: a
  Roam shown on a download's folder, or an unlinked window, would hold the
  pipe open after the popup exits, and could write into the record stream.
  So yonder gets one spawn door, and in an opened yonder it gives every
  child `/dev/null` for slots 0 and 1. The host suite fails on an
  `os64_spawn` call in yonder outside that door.
- *yonder's own prints.* A yonder started with `--opened` writes nothing
  but records to slot 1 (the builder audits every print; diagnostics go to
  slot 2) and reads nothing but records from slot 0.

A yonder started with `--opened` by hand at a terminal gets no HELLO, and
runs as an ordinary window with no opener.

**A record** is a header and a payload:

| Field | Size | |
|---|---|---|
| magic | 4 | `OWL1` |
| type | 1 | below |
| flags | 1 | |
| reserved | 2 | zero |
| length | 4 | of the payload, at most 16 MiB |

| Type | Direction | Payload | Meaning |
|---|---|---|---|
| HELLO | both, first | version; from the opener also the name, the size, the cookie mode, and `noopener` | the link is up |
| JAR | both | cookie changes (§ 8) | sent before any record below that the other side might act on |
| STATE | both | the document's address | sent at HELLO and at every commit: the mirror's address |
| NAVIGATE | both | an address, replace or not, and **the initiator**: the asking document's address and origin, the referrer to send or none, whether the ask had the person's activation, and (on the first, from the opener) the opener policy the first document starts from (§ 6) | the first load; `w.location = ...`; `opener.location = ...` |
| MESSAGE | both | sender's origin, target origin, a packed clone | `postMessage` |
| FOCUS | both | none | `focus()` |
| CLOSE | opener to opened | none | `w.close()` |
| CLOSING | opened to opener | none | the opened window is closing (its script, its person, or CLOSE) |
| SEVER | both | why | this end no longer stands for a window the other may reach; both windows stay open |

**The initiator travels with the navigation.** yonder decides a downgrade
question and a request's `Referer` and fetch metadata from the document
that asked (`scripts.c`'s snapshot, taken at the ask; `request_navigate`'s
`from`, `initiator` and `by`). A window started from an address on its
command line has none of that, so the opened window's first page is not on
its command line: it is its first NAVIGATE, and it and every later one are
performed as a navigation requested by that initiator. The snapshot is
taken when the script calls, not when the record is written.

A bad magic, an unknown type, a length over the bound or a payload that
does not parse **breaks the link**: the side that saw it stops reading,
closes its writing end, and treats the other as gone; the record says
which rule broke. Nothing is skipped or resynced: the two ends are the same
build of the same program, so a bad record is a bug, and a link that limps
on would hide it.

The framing (build a record, take records off a byte stream that arrives
in pieces) is a pure core, `apps/yonder/owl.c`, with no yonder headers:
host-tested beside a model under ASan, every split point of every record,
and a mutant harness.

**Threads, and their bounds.** The page's thread never waits on a pipe.

- *Reading.* Each link has a reader thread that blocks in `os64_read`,
  completes records, puts them on the link's receive queue and rings the
  window (`os64_gui_event_ring`); the page's loop takes them as tasks, in
  order. The receive queue holds at most 256 records and 16 MiB; a reader
  that finds it full stops reading until the page's thread has taken some,
  so a page that is not taking its records pushes back through the pipe to
  the sender's own bound and nothing grows without limit. Retiring a link
  wakes a reader that is waiting for room.
- *Writing.* Writes go to a send queue of at most 16 MiB a link, drained by
  a writer thread. A `postMessage` that would overflow it throws
  `DataCloneError` and the record counts it.
- *A write to a pipe nobody reads.* A writer can be the first to learn the
  other side is gone, and os64 raises SIGPIPE for that, whose default ends
  the whole program: the surviving browser would die of its popup closing.
  yonder installs a SIGPIPE handler when it makes or joins its first link;
  the write then answers `OS64_INTERRUPTED`, and the writer drops what it
  had queued and retires the link as at an end-of-file.
- *Ending.* A side that has nothing more to say closes its writing end,
  which is the other reader's end-of-file; a reader ends at end-of-file and
  nowhere else. A side never abandons a thread blocked in a read: an
  opened process that has not ended 3 s after CLOSE is killed by its
  process ID, which closes its ends.
- *What is queued when a window closes.* A popup's last act is commonly
  `opener.postMessage(done)` then `window.close()`. A closing window drains
  its send queues first, for at most 2 s, then writes CLOSING and ends. A
  queue that cannot drain because the other side is gone is dropped.

## 6. The lifecycle

**A child link, at the opener:**

| State | Enters | `w.closed` | A `postMessage` to it | Leaves |
|---|---|---|---|---|
| ASKING | admission asks | false | queued in the link | Yes: STARTING. No, or the asking context ends: CLOSED |
| STARTING | the spawn succeeded | false | queued in the link | HELLO: OPEN. End-of-file or 10 s with no HELLO: CLOSED |
| OPEN | HELLO | false | written | CLOSING, end-of-file, a broken link: CLOSED. SEVER either way, or the opener's context ending: SEVERED |
| SEVERED | above; an unlinked window once its first NAVIGATE is written | true | dropped | its threads and queues retired: the slot is free |
| CLOSED | above; a spawn that failed | true | dropped, as to any closed window | its threads and queues retired: the slot is free |

A handle names a link by slot and generation. **A free slot is taken
again with the next generation**, so a page that opens and closes windows
all day never runs out, and a handle kept to an old link reads `closed`
and reaches nothing, whatever now holds its slot.

**The parent link, at the opened window:** OPEN from its HELLO; ORPHANED
at end-of-file, SEVER or a broken link, when `window.opener` becomes
`null`. The window stays open and usable. An unlinked window is ORPHANED
from its HELLO (`noopener`).

**When the opener relation ends while both windows live.** Three causes,
one outcome each:

- *The opener's context ends* (a frame that opened the window leaves the
  page, or the page above it navigates): the opener writes SEVER. The
  opened window's `opener` is `null`, as HTML gives a window whose opener
  browsing context is gone.
- *`window.opener = null` in the opened window* (HTML's setter: null clears
  the opener browsing context; any other value defines an own property).
  The opened window marks its parent link DISOWNED: `window.opener` reads
  `null` in this document and every later one. Nothing is written: the
  opener's handle still works, as it does in other browsers, where only
  the opened window's way back is cut.
- *A Cross-Origin-Opener-Policy response* that puts a window's new
  document in a browsing context group of its own. A site sends it to say
  "no window that opened me, and none I open, may hold on to me". The rule
  is HTML's ("check if COOP values require a browsing context group
  switch", with the popup variant for a window's first document), computed
  from the response's policy and origin and the current document's, when a
  top-level navigation's response headers arrive and before its document
  exists. When it says switch, the window writes SEVER on EVERY link it
  has, parent and child: the handle at the other end reads `closed`, this
  window's new document has no `opener`, and both windows stay open. The
  policy is read from `Cross-Origin-Opener-Policy` on a secure response
  (`unsafe-none`, `same-origin-allow-popups`, `same-origin`,
  `noopener-allow-popups`; anything else, and any response that is not
  secure, is `unsafe-none`). The parse and the check are a pure core in
  libway beside `frame_policy.c`, host-tested as the standard's table and
  with mutants. yonder reads no such header today; with no way to open a
  window it never needed to.

  The common case is the one that must keep working: a login page that
  sends `same-origin-allow-popups` opens a sign-in window whose pages send
  nothing, and the check says no switch.

  *To settle by capture before code (WO.4's design state):* which policy a
  new window's first, blank document starts from. The check takes it as an
  input; the builder reads HTML's "creating a new auxiliary browsing
  context" for it and confirms with a two-origin page in Chrome and
  Firefox. The first NAVIGATE carries the value, so the opened window
  never has to ask.

**Across an ordinary navigation** the link stays. The opened window's
`window.opener` is a handle again in each new document (unless DISOWNED),
which is how a sign-in that crosses four pages still answers the page that
opened it. The opener's new page has no variable holding its handles, and
gets one back by name: `window.open("", "a_name")` returns a handle to the
open child link of that name without navigating it, when the asking
context is the one that opened it and its document's origin is the origin
that did.

**A message's journey.** `w.postMessage(value, targetOrigin, transfer)`:
the value is cloned as any `postMessage` clones it (a failure throws
there, in the caller); a transfer list holding a `MessagePort` throws
`DataCloneError` (§ 9); the clone is packed (§ 7); a JAR record goes first
if the sender's jar has changes this link has not heard (§ 8); the MESSAGE
is queued behind it. At the other end the page's loop takes the JAR, then
the MESSAGE: it compares the target origin with the origin of the document
NOW in the context the link belongs to (not when it was sent: a context
that navigated in between must not get another origin's message), and,
when it matches, fires `message` on that document's window with `origin`
the sender's, `source` the handle and `data` the unpacked clone. So a
frame that opened a window gets the reply in the frame, checked against
the frame's origin. A mismatch drops it and the record counts it with both
origins: this is the line that says why a sign-in went nowhere.

## 7. What libdom gains

**The packed clone** is WORKERS.md's, built here because this needs it
first: `d_clone_pack(rt, clone) → bytes` and `d_clone_unpack(rt, bytes,
length) → DClone`, as that document's § The packed clone specifies them
(a header and the items; a primitive as a tagged scalar; a key atom as its
string; a `DData`'s bytes and strings copied). Workers take it unchanged.
One thing differs from that text: there, a pack no reader can take is "only
a bug". Here the bytes come off a pipe, so `d_clone_unpack` is written as a
parser of bytes it does not trust: every length checked against what is
left, every count against a bound, depth bounded, and refused memory
unwinding what was built. Its proof is a fuzzer's corpus under ASan beside
the round-trip suite, and every allocation failed in turn.

**The handle** is an object of the cross-origin kind, and libdom has that
kind once: `window_cross_names` and the proxy's handlers
(window_proxy.inc) already say which seventeen keys a window of another
origin shows and that every other get, set, define and delete throws a
SecurityError. A handle is that same behaviour over a target that is not a
binding. It is made for a browsing context, the one that opened the window
or, in the opened window, the top one, and it is the same object each time
that context's documents ask for it, so `event.source === w` holds. What
its keys answer:

| Key | Answer |
|---|---|
| `closed` | the mirror |
| `close()` | the host's `close` for a child link; for the parent link nothing (a window does not close its opener) |
| `focus()` | the host's `focus`; `blur()` nothing |
| `postMessage()` | § 6 |
| `location` | a guarded Location: setting it, or its `href`, and `replace()`, are the host's `navigate`, with the caller's snapshot. Reading `href` and its parts answers from the mirror WHEN the mirror's origin is the reader's, and throws SecurityError otherwise |
| `window`, `self`, `frames`, `top`, `parent` | the handle |
| `length` | 0 |
| `opener` | on a child's handle, the opener context's own window; on the parent's, `null` |

The mirror's `location` is the one same-origin kindness: a page that polls
`w.location.href` in a `try` until its own origin comes back, to read a
result out of the address, works. It reads a value one record old at most.

**`window.opener`'s setter** is HTML's: `null` tells the host the link is
DISOWNED; any other value defines an own property, as today.

**The seam** (dom.h; the builder's design state settles the spelling):
`options.window_open(opaque, context, address, name, features, snapshot) →
link or 0`, where the snapshot is the navigation snapshot libdom already
takes at an ask; `options.window_link(opaque, link, verb, ...)` for post,
close, focus, navigate and disown; `os64_dom_window_arrived(dom, context,
link, origin, bytes, length)` for a MESSAGE; `os64_dom_window_mirror(dom,
link, closed, address)`; `os64_dom_window_opener(dom, link)` at a top
document's birth, which the host does not call for a severed, disowned or
`noopener` link. libdom keeps no link's state but the mirror the host gave
it; the host owns the table and tells libdom when a context that owns
links has ended.

**Also:** `window.open(address, "_self" | "_parent" | "_top")` is a
navigation of that context, which exists, and returns its proxy.
`window.close()` ends a window that `--opened` started, and stays nothing
for any other. `document.open(address, name, features)` with three
arguments is `window.open` (DEBTS.md's row for it is paid). A nested
frame's read of `top.opener` answers the top document's handle. yonder
gives a sandboxed frame no page at all, so no sandboxed context calls
`open`.

## 8. What yonder gains

- **The link table and its threads** (§§ 5, 6), in a file of its own
  (`apps/yonder/links.c`), which knows pipes, threads and records and no
  page.
- **The opened role**: `--opened`; the size from HELLO, clamped to the
  screen, at least 200 by 150; an ordinary window with its ordinary
  toolbar and address field, since a person signing in must be able to
  read where they are.
- **The spawn door and the SIGPIPE handler** (§ 5).
- **One jar across a link, in memory.** The file cannot carry it: a
  session cookie (one with no expiry, which is what many sign-ins set) is
  never written; under `cookies = session` nothing is; and a window tells
  that the file changed by its size and its second, which a same-length
  replacement inside one second defeats. So cookies cross on the pipe:
  - a JAR record carries the sender's jar changes that this link has not
    heard, with everything the jar keeps of each (the session ones, the
    host-only and HttpOnly marks, SameSite, the age, and removals). libway
    gains the two calls for it over the jar's numbered changes
    (`way_jar_changes`): the changes after a number as bytes, and those
    bytes laid over a jar as `way_jar_overlay` lays a file's.
  - the opener's first JAR, after HELLO, is everything the file does not
    hold: its session cookies, or under `cookies = session` its whole jar.
  - a JAR goes before every NAVIGATE, MESSAGE and CLOSING when there are
    changes to tell, and the receiver's loop lays it over its jar before it
    takes the record behind it. So by the time a `message` handler runs,
    its first request already carries what the other window set.
  - a change heard on a link is told on the window's other links and never
    back on the one it came from.
  - the opened window takes its cookie mode from HELLO. Under `off` no JAR
    is sent and a JAR heard is dropped. A cookie never reaches a script by
    this road: the jar's own HttpOnly rule still stands between it and
    `document.cookie`.

  The file keeps its job for cookies that outlive the windows; its
  size-and-second weakness between two UNLINKED windows is a DEBTS row.
- **The opener policy** (§ 6): the header read on a top-level response,
  the check, and SEVER.
- **Admission, the question, the status lines** (§ 4), and
  `target=_blank`.
- **The record.** Each side's page record gains a `windows:` block: each
  link's name, state and why it left the last one, the context it belongs
  to, the mirror's address, records and bytes each way, cookies told and
  heard (counts, never values), messages delivered, and messages dropped
  with both origins. Read it first when a sign-in goes nowhere.

## 9. Not built, each a DEBTS.md row

- Same-origin windows reaching each other's documents and functions (§ 2).
- A `MessagePort` or any other transfer across a link: `DataCloneError`.
  An `ArrayBuffer` in the transfer list is copied, and detached at the
  sender, as a transfer is.
- `sessionStorage` copied into the opened window, as the standard copies it.
- A `storage` event in one window for a change made in another.
- A link or form whose `target` names a window: it opens a new unlinked
  window, as `_blank` does.
- A message sent by a FRAME of the opened window arrives with `source` the
  window's handle, not the frame's.
- "Always allow this site": the setting is one answer for every site.
- Features other than the size, `noopener` and `noreferrer`.
- The opener policy's reporting: `Cross-Origin-Opener-Policy-Report-Only`,
  `report-to`, and the isolation `same-origin` gains with an embedder
  policy (`same-origin` is taken as `same-origin`).
- Session cookies between two windows with no link between them (two
  yonders started by hand, or "Open Link in New Window"), and the cookie
  file's identity being its size and second.

## 10. Slices

No kernel, ABI or libos64 change is expected; WO.3's design state says so
or says what is missing (`os64_gui_window_focus` for a window whose program
does not hold the focus is the one to check). libway changes in WO.4.

| Slice | What | Proof |
|---|---|---|
| **WO.1** | libdom: `d_clone_pack`, `d_clone_unpack` | host: round trips of every kind the clone takes, across two runtimes; a corpus of broken packs under ASan; every allocation failed; mutants |
| **WO.2** | libdom: `window.open`, the handle and its context, `opener` and its setter, the seam, `close()`, the three-argument `document.open` | host: two bindings in two runtimes joined by a test host that carries the seam's calls as bytes; every key of the handle and every refusal; a frame as the opener, and its context ending; the lifecycle table row by row; mutants |
| **WO.3** | yonder: `owl.c`, `links.c`, the opened role, the spawn door, SIGPIPE, the queues' bounds, the initiator on NAVIGATE, the record. `popups` is read as `off` (the default until WO.5) or `allow`, with the limit | host: the framing core; the scripts host with a loopback link; a stalled receiver held at its bounds and closed cleanly; a ninth open after eight closes with an old handle kept. QEMU: each side closed in turn with a write pending in the other, which stays usable; a popup closed with Roam open, and the opener hears it; a two-origin fixture whose server shows the first load's and a remote navigation's `Referer` and fetch metadata |
| **WO.4** | libway: the jar's changes as bytes; the opener policy's parse and check. yonder: JAR records, SEVER | host: both cores, with mutants. QEMU, **the end-to-end acceptance**: a login page and a popup on two origins; the popup sets a session cookie, posts its completion to the login page's explicit origin and closes; the opener checks `event.origin` and `event.source === w`, and from inside the handler makes a request the server must see the cookie on; then `w.closed` is true and the opener still answers input. Again with a same-length replacement of a persistent cookie; again with each policy pair of § 6 |
| **WO.5** | yonder: admission in full (`ask`, the question bar, the default), Settings, the status lines, `target=_blank`, `noopener`, `noreferrer` | QEMU: each setting, Yes and No; an untouched page under `allow`; an unlinked ninth window refused; a script's `click()` on a `target=_blank` link asked about under `ask`, and the person's own press not |

Each slice goes to Codex. Each brings its own mutant harness, run once
when its review is clean. WO.1 and WO.2 may be read together.

## 11. Text this changes

IFRAME.md decision 9 and ruling 2; WINDOW_DOCUMENT.md's line that
`window.open` returns `null`; DEBTS.md's rows "Frames are behind a
switch... and there is no `window.open` either way" and "`open()` with
three arguments opens nothing"; WORKERS.md § The packed clone (built, and
where); `browsing.c`'s and `window_proxy.inc`'s comments that there is no
script-created window or opener relation; `context_open`'s comment;
`cookies.h`'s "TWO WINDOWS, ONE FILE"; MODERN_WEB.md's excluded list if it
names `window.open`.

## 12. Quinn's review, and where each finding went

| Finding | Taken as |
|---|---|
| 1. The cookie handoff misses session cookies | § 8: cookies cross on the pipe, ahead of the record that depends on them. The file handoff is gone from the link |
| 2. A write racing a close can end the surviving browser | § 5: a SIGPIPE handler; the writer retires the link |
| 3. A grandchild can keep a dead popup's pipe alive | § 5: one spawn door, `/dev/null` for an opened window's children |
| 4. The navigation records lose the initiator | § 5: no address on the command line; every load is a NAVIGATE with its initiator |
| 5. The opener relation needs a severing rule | §§ 4, 6: `noreferrer`; the setter's DISOWNED; the opener policy and SEVER |
| 6. A frame that opens a window cannot get its reply | §§ 3, 6, 7: the opener end belongs to the calling context. A frame caller is supported, not refused |
| 7. Unlinked opens can bypass admission | § 4: admission before the kind of window; an unlinked window is a link severed at birth; a script's click is not the person's |
| 8. The receive queue can grow without bound | § 5: 256 records and 16 MiB, with push-back |
| 9. Sequential closes can exhaust the slots | § 6: a free slot is taken again with the next generation |
| The first end-to-end acceptance test | § 10: WO.4's acceptance, as written |
