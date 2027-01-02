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
without `noopener`; a link or a form aimed at `_blank` or at a name no
frame of the page has (by its own `target` or `formtarget`, or the
document's `<base target>`); a script's
`click()` or submission of either. In order (`links_open`):

1. A `javascript:` address is refused, and an open that names an open
   child link's name is that window (below).
2. `off`: refused. The status line says the page tried to open a window,
   and the record counts it. A link or a form aimed at `_blank`, or at a
   name whose window is not open, is followed in the document it is in
   instead, and counted.
3. **The limit**: 8 live windows that this window's pages have opened,
   linked or not, counted by process (an unlinked one until it is reaped,
   one held for an answer as a process to come). A ninth is refused and
   counted.
4. **Whether to ask.** A link or a form the person pressed or sent
   themselves is never asked about under any setting but `off`: libdom
   already tells that press from a script's (`user_activated`, the default
   action of a trusted click). Otherwise: an ask with no activation after
   the person answered No on this page is refused, and the status line
   says a press asks again. Under `ask`, always. Under `allow`, only when
   nobody has pressed a key or a button on this page (the host's sticky
   activation, `yonder_scripts_activated`, which a page's frames share):
   that is the window an advertisement opens.
5. **One question at a time**: an ask that would be asked while a question
   is up is refused and counted.

An open that is asked about, or that starts a window, consumes the page's
transient activation, so one press asks one question.

The question bar asks "*origin of the asking context* wants to open a
window at *host*. Open it?" (`admit_words`: "A page" for an opaque origin,
no host for an address without one). **Yes** starts the window. **No**, or
Esc, closes the link and marks the page; the asking context ending, a
worker's or a request's question taking the bar, and Settings turning
windows off withdraw it.

**Then the kind of window.** A LINKED window: `open` returns a handle at
once, before any answer. That is what a pipe buys: other browsers' blocked
`open` returns `null`, and the person allows the window and presses the
page's button again; here the page waits on a window that is, as far as it
can tell, slow to arrive, and a No reads as a window its person closed. An
UNLINKED window, for `noopener`, `noreferrer` (which implies `noopener`
and sends no referrer, HTML's window open steps, step 12),
`rel=noopener`, and `target=_blank` without `rel=opener` (which implies
it): `open` returns `null` whatever the answer, as the standard says, and
the window that starts has no opener. It is started the same way as a
linked one, its start records written into a pipe of which no end is kept
(§ 6), so it is counted, asked about, and given the initiator and the
cookies the same way. A link with `rel=opener` is linked, and so is one
aimed at a NAME without `noopener` or `noreferrer`; no handle to either is
held.

An ask that names an open child link's name, `window.open`'s or a link's
or a form's, navigates that window instead of making another; that passes
steps 2 and 4 and not 3. Who finds it is § WO.5's, as built (A name).

A link or a form aimed at `_blank`, or at a name no frame and no window
has, opens a new window, which sends a form's POST itself (§ WO.5, as
built, A form's POST).

## 5. The pipe

`os64_pipe` twice, `down` and `up`, and `os64_spawn_redirected("/bin/yonder",
argv, down[0], up[1], up[0], 0)`: the child reads the opener's records on
slot 0, writes its own on slot 1, and holds on slot 2 a READ end of its own
outgoing pipe (below). Its arguments are `--opened` and nothing about the
page: the address, the name, the size and who asked arrive as records, so
the first load and every later one take the same door (below). The opener
closes its copy of `up[1]` at once (io.h: mandatory) and keeps `down[0]`.

**No SIGPIPE: each side keeps a read end of its own outgoing pipe** (the
"copy": the opener's `down[0]`, the child's slot 2). os64 raises SIGPIPE
at a write into a pipe with no reader, and its default ends the whole
program, so the surviving browser would die of its popup closing. With the
copy held, a write never finds no reader: a write into a window that has
gone blocks once the pipe is full, and nothing else. A handled SIGPIPE was
the other way, and was not taken: the kernel publishes it to every thread
of the task (DEBTS.md). The copy is read by nothing until the link is
retired; then, if a writer is held in such a write, the reader thread
drains it (below) to free the writer.

**One writer an end, kept so.** The end of a process is then an
end-of-file at the other, which is how a side learns the other is gone,
with no heartbeat. Two things would break it, and both are closed:

- *A program the opened window starts.* `os64_spawn` hands a child this
  process's own slots 0 to 2, which in an opened yonder are the link: a
  Roam shown on a download's folder, or an unlinked window, would hold the
  pipes open after the popup exits, and could write into the record stream.
  So yonder gets one spawn door, `yonder_spawn`, and in an opened yonder it
  gives every child `/dev/null` for slots 0 to 2. The host suite fails on
  an `os64_spawn*` or `os64_launch_file` call in yonder outside that door.
- *yonder's own prints.* A yonder started with `--opened` writes nothing
  but records to slot 1 and reads nothing but records from slot 0: its own
  lines go to the kernel log (`say`), its pages' `console.log` to
  `/dev/null`, and slot 2, a read end, takes no write. Two of libos64's
  prints still reach slot 1 (DEBTS.md; § WO.3b, as built, has the table).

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
| STATE | both | the document's address and its origin, serialized | sent at HELLO and at every commit: the mirror. An address does not always say its document's origin (a popup's first `about:blank` is its opener's; a `data:` document's is opaque), so the origin travels too; before HELLO the mirror is `about:blank` of the opener document's origin (§ WO.2, as built) |
| NAVIGATE | both | an address, replace or not, and **the initiator**: the asking document's address and origin, the address its Referer is made of or none, and the referrer policy it is made under (the asking element's own word, else the document's), whether the ask had the person's activation, (on the first, from the opener) the opener policy the first document starts from (§ 6), and, for a form's POST, its type and body and whether it leaves an encrypted document (§ WO.5, as built, A form's POST) | the first load; `w.location = ...`; `opener.location = ...` |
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
does not parse **breaks the link**, as does a record against the link's
own rules (a record before HELLO, a second HELLO, another version or role,
CLOSE sent to an opener or CLOSING to an opened window, a NAVIGATE to a
`javascript:` address): the side that saw it stops reading, closes its
writing end, and treats the other as gone; the record says which rule
broke. The other side is not killed for it: it reads an end-of-file, and
an opened window lives on with no opener. Nothing is skipped or resynced: the two ends are the same
build of the same program, so a bad record is a bug, and a link that limps
on would hide it. A side never sends a `javascript:` NAVIGATE: an `open`
that names a window, and a navigation through a handle, refuse the address
before anything is written, and the page reports a refused navigation,
not a closed link.

The framing (build a record, take records off a byte stream that arrives
in pieces) is a pure core, `apps/yonder/owl.c`, with no yonder headers:
host-tested beside a model under ASan, every split point of every record,
and a mutant harness.

**Threads, and their bounds.** The page's thread never waits on a pipe.

- *Reading.* Each link has a reader thread that blocks in `os64_read`,
  completes records, puts them on the link's receive queue and rings the
  window (`os64_gui_event_ring`); the page's loop takes them as tasks, in
  order. A reader holds while the records the page is not done with, the
  ones it has handed over and the ones the page has taken and not yet
  delivered, reach 256 or 16 MiB; the page rings it when they fall below
  half. So a page that is not taking its records pushes back through the
  pipe to the sender's own bound and nothing grows without limit. Retiring
  a link wakes a reader that is waiting for room.
- *Writing.* Writes go to a send queue of at most 16 MiB a link, drained by
  a writer thread. Every record but the link's last is held to that bound:
  a `postMessage` that would overflow it throws `QuotaExceededError` (the
  link's answer FULL), a NAVIGATE or a FOCUS past it is FULL too, and the
  record counts each. A STATE goes in a node the link keeps for it, at most
  one a pass and only the latest, so a document change allocates nothing;
  when the writer gives the node back it rings the page, which sends the
  latest document if it changed meanwhile.
- *The last record.* The record that ends a side's writing (CLOSE, SEVER,
  CLOSING, or the END a leaving window queues, which writes nothing) goes
  in a second node the link keeps, whatever is queued. A link writes one:
  the writer closes its end after it, and a second asks for nothing more.
  So ending a link never needs memory and never waits on the bound.
- *A write into a window that has gone* blocks (above), and is freed by
  the DRAIN, the reader thread's last act once its link is retired. The
  peer may still be reading that pipe, and every byte the drain takes is
  one the peer loses, so the drain is for a HELD writer alone: it first
  waits up to 20 ms on a bell the writer rings when it closes, reading
  nothing, and a writer done by then is left to. One still not done is
  held, so the pipe holds bytes: the drain POLLS the copy (a read with no
  patience) while polls find bytes, and waits again when one finds none,
  until end-of-file. It is never parked in the copy: the kernel keeps one
  waiting reader a pipe, so a drain parked there could take the place of a
  peer still parked reading it, and the peer would sleep with nothing to
  wake it. A reader that took the peer's CLOSE or SEVER does not drain at
  all: their sender reads its end to end-of-file, which frees this side's
  writer.
- *Ending.* A side that has nothing more to say closes its writing end,
  which is the other reader's end-of-file. A reader ends at end-of-file, a
  broken rule, or a read that fails; an end-of-file inside a record is
  recorded as such ("ended mid-record": the other side died writing). A
  side never abandons a thread blocked in a read: an opened process whose
  whole HELLO has not come 10 s after STARTING (one deadline for the whole
  record, fixed at STARTING, so a child that dribbles bytes cannot stretch
  it) is killed by its process ID, and so is one whose end-of-file has not
  reached the opener's page 3 s after CLOSE was asked; the kill closes its
  ends, and the reader reads that end-of-file. The CLOSE deadline is the
  page's, kept at its turn with the time it reads once a pass, and its
  loop sleeps no longer than the earliest one: a child that is not reading
  holds the writer behind a full pipe, so the CLOSE may never be written,
  and the child is killed all the same. A kill names a process the link
  still owns: a reaped window's row is no link's from the reap on, so the
  next window started may take it and is never killed for a CLOSE that
  was not its own.
- *What is queued when a window closes.* A popup's last act is commonly
  `opener.postMessage(done)` then `window.close()`. A closing window drains
  its send queues first, for at most 2 s, then writes CLOSING and ends. A
  queue that cannot drain because the other side is gone is dropped. A
  window closed by its opener's CLOSE does the same: the opener's
  end-of-file follows the CLOSE, and the window's link runs on past it
  until its writer has written what the window queued as it left, CLOSING
  last.

## 6. The lifecycle

**A child link, at the opener:**

| State | Enters | `w.closed` | A `postMessage` to it | Leaves |
|---|---|---|---|---|
| ASKING | admitted: held for the person's answer when asked (`question`), else until the next turn | false | queued in the link; one carrying a port is refused (`links_lane` answers CLOSED) | not asked, or Yes: STARTING at the next turn. No, a withdrawn question, CLOSE, or the asking context ends: the slot is free at once, nothing started |
| STARTING | the spawn succeeded | false | queued in the link | HELLO: OPEN. End-of-file or a broken link: CLOSED. No whole HELLO 10 s after STARTING: CLOSED, and the window killed |
| OPEN | HELLO | false | written | CLOSING, end-of-file, a broken link: CLOSED. SEVER either way, or the opener's context ending: SEVERED |
| SEVERED | above | true | dropped | its threads and queues retired: the slot is free |
| CLOSED | above; a spawn that failed | true | dropped, as to any closed window | its threads and queues retired: the slot is free |

**CLOSE** (`w.close()`) is read as closed at once, in any state: `closed`
is true and every verb on the link answers CLOSED from the moment it is
asked, while the link itself runs on: the window's last messages still
arrive, then its CLOSING and its end-of-file, or its kill 3 s after CLOSE
was asked. A closing link is still filed under its context: the context
ending, or its cluster retiring, makes it SEVERED at once, so it delivers
nothing more, a message already read included; no SEVER is written behind
the CLOSE, which is the link's last record.

**An unlinked window has no link.** Its HELLO (with the `noopener` bit) and
first NAVIGATE are written into a pipe of which the opener keeps no end,
and the window is started on it with `/dev/null` in slots 1 and 2. It holds no
slot once started; it holds one of the eight places of § 4's limit until it
is reaped, as a linked window does. One that is asked about holds a slot in
ASKING, its start records kept there, until the answer: Yes starts it from
them and frees the slot, No frees the slot (`links_answer`).

A handle names a link by slot and generation. **A free slot is taken
again with the next generation**, so a page that opens and closes windows
all day never runs out, and a handle kept to an old link reads `closed`
and reaches nothing, whatever now holds its slot.

**The parent link, at the opened window:** OPEN from its HELLO; ORPHANED
at end-of-file, SEVER or a broken link, when `window.opener` becomes
`null`. The window stays open and usable. An unlinked window has no parent
link at all: it reads `noopener` in its HELLO and makes its table of links
as an ordinary window does.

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
there, in the caller); each `MessagePort` in the transfer list is given a
lane of the link (§ WO.6, as built); the clone is packed (§ 7); a JAR record goes first
if the sender's jar has changes this link has not heard (§ 8); the MESSAGE
is queued behind it; and only then are the transfer list's buffers
detached, so a post refused anywhere before (the pack's bounds, a full
queue) leaves them as they were. At the other end the page's loop takes the JAR, then
the MESSAGE: it compares the target origin with the origin of the document
NOW in the context the link belongs to (not when it was sent: a context
that navigated in between must not get another origin's message), and,
when it matches, fires `message` on that document's window with `origin`
the sender's, `source` the handle and `data` the unpacked clone (a pack
the unpacker refuses, or whose read throws a catchable error, fires
`messageerror` instead: § WO.1, as built). So a
frame that opened a window gets the reply in the frame, checked against
the frame's origin. A mismatch drops it and the record counts it on the
link's line, beside the origin at the other end: this is the line that
says why a sign-in went nowhere.

## 7. What libdom gains

**The packed clone** is WORKERS.md's, built here because this needs it
first (`userland/libdom/clone_pack.c`; § WO.1, as built):
`d_clone_pack(ctx, clone, lanes, &length) → bytes`, freed with
`d_clone_pack_free`, and `d_clone_unpack(dom, ctx, bytes, length, ...,
&refusal) → DClone` (a port's transfer slot carries its lane, and only
a pack that crosses a link holds one: § WO.6, as built). They take a context and not a runtime because this
engine reads a string, makes one and interns an atom only through a
context, and unpack takes the binding because a BigInt beyond 64 bits is
made through its held `BigInt`. A header and the items; a primitive as a
tagged scalar; a key as its index or its text; a `DData`'s bytes and
strings copied. Workers take it unchanged. One thing differs from
WORKERS.md's text: there, a pack no reader can take is "only a bug". Here
the bytes come off a pipe, so `d_clone_unpack` is written as a parser of
bytes it does not trust: every length checked against what is left, every
count against a bound, and refused memory unwinding what was built. Depth
needs no bound of its own: neither the unpacker nor `d_clone_read`
recurses (their stacks are heap arrays), and a value's depth is at most
its item count. Its proof is a corpus of broken packs under ASan beside
the round-trip suite, and every allocation failed in turn.

**The handle** is an object of the cross-origin kind, and libdom has that
kind once: `window_cross_names` and the proxy's handlers
(window_proxy.inc) already say which seventeen keys a window of another
origin shows and that every other get, set, define and delete throws a
SecurityError. A handle is that same behaviour over a target that is not a
binding. It is made for a browsing context, the one that opened the window
or, in the opened window, the top one, and it is the same object each time
that context's documents ask for it while a script holds it, so
`event.source === w` holds (one nobody holds is collected, and the next is
one no script can tell apart). What its keys answer:

| Key | Answer |
|---|---|
| `closed` | the host's `state` for the link, asked at each read |
| `close()` | the host's `close` for a child link; for the parent link nothing (a window does not close its opener) |
| `focus()` | the host's `focus`; `blur()` nothing |
| `postMessage()` | § 6 |
| `location` | a guarded Location: setting it, or its `href`, and `replace()`, are the host's `navigate`, with the caller's snapshot. Reading `href` and its parts, `toString()` and `assign()` answer from the mirror WHEN the mirror's origin is the reader's, and throw SecurityError otherwise; a closed mirror answers every reader `""` (`"null"` for `origin`), and a navigation through it asks a host that answers CLOSED. The part setters, `reload()` and every other key throw SecurityError for every reader (DEBTS.md) |
| `window`, `self`, `frames`, `top`, `parent` | the handle |
| `length` | 0 |
| `opener` | on a child's handle, the opener context's own window; on the parent's, `null` |

The mirror's `location` is the one same-origin kindness: a page that polls
`w.location.href` in a `try` until its own origin comes back, to read a
result out of the address, works. It reads a value one record old at most.

**`window.opener`'s setter** is HTML's: `null` tells the host the link is
DISOWNED; any other value defines an own property, as today.

**The seam** is `dom/windows.h`, a provider the host sets on each binding
(§ WO.2, as built has its calls). libdom keeps no link's state: it asks
the host's `state` for a link's mirror at each read, rather than holding a
mirror the host pushes, so a STATE that arrives while no handle is held
needs no store in libdom. The host's take of a MESSAGE is the task that
delivers it (`os64_dom_window_message`), so there is one bounded queue,
not two. A context's end happens inside libdom (a frame's element
removed, a discard), so libdom tells the host (`context_ended`). The birth
call (`os64_dom_window_opened`) is made at every top document of an opened
window, severed, disowned and unlinked ones too: `window.close()` needs to
know a script opened the window, and a message on a disowned link still
needs the parent's handle as its source.

**Also:** `window.open(address, "_self" | "_parent" | "_top")` is a
navigation of that context, which exists, and returns its proxy, with
`noopener` too (Chrome and Firefox agree). A frame of this window found by
name is navigated and returned. `window.close()` and `top.close()` from
one of its frames end a window a script opened, and stay nothing for any
other. `document.open(address, name, features)` with three arguments is
`window.open` (DEBTS.md's row for it is paid). A nested frame's read of
`top.opener` answers the top document's handle. A sandboxed document is
refused a new window unless its sandbox has both `allow-popups` and
`allow-popups-to-escape-sandbox`, since yonder makes no sandboxed window
(`windows_ask`, one line on the record, `null` to the page; IFRAME.md
§ Sandbox, as built in F3.3b; DEBTS.md for `allow-popups` alone).

## 8. What yonder gains

- **The link table and its threads** (§§ 5, 6), in a file of its own
  (`apps/yonder/links.c`), which knows pipes, threads and records and no
  page.
- **The opened role**: `--opened`; the size from HELLO, clamped to the
  screen, at least 200 by 150; an ordinary window with its ordinary
  toolbar and address field, since a person signing in must be able to
  read where they are.
- **The spawn door, and the copies that keep SIGPIPE away** (§ 5).
- **One jar across a link, in memory.** The file cannot carry it: a
  session cookie (one with no expiry, which is what many sign-ins set) is
  never written; under `cookies = session` nothing is; and a window tells
  that the file changed by its size and its second, which a same-length
  replacement inside one second defeats. So cookies cross on the pipe:
  - a JAR record carries the sender's jar changes that this link has not
    heard, with everything the jar keeps of each (the session ones, the
    host-only and HttpOnly marks, SameSite, the age, and removals). The jar
    numbers its changes for its links apart from the file's numbering,
    which skips a session cookie and is reset by every save: each change
    takes the jar's next stamp, a window keeps for each link the stamp it
    has told that link through, and libway's calls give the changes after
    a stamp as bytes and lay those bytes over another jar (`way_jar_watch`,
    `way_jar_tell`, `way_jar_apply`; jar.h § Linked windows).
  - the opener's first JAR, after HELLO, is everything the file does not
    hold: its session cookies, or under `cookies = session` its whole jar.
  - a JAR goes at a page's turn when there are changes to tell and 250 ms
    have passed since the link's last one, and at once before every
    NAVIGATE, MESSAGE, CLOSING and SEVER and before the window writes its
    cookie file. The receiver's loop lays it over its jar before it takes
    the record behind it, and before it writes its own file. So by the
    time a `message` handler runs, its first request already carries what
    the other window set.
  - a change heard on a link is told on the window's other links and never
    back on the one it came from, and is numbered for the file as the
    window's own change is, so following a file the other window has not
    yet written does not put the older value back.
  - the opened window takes its cookie mode from HELLO. Under `off` no JAR
    is sent and a JAR heard is dropped. A cookie never reaches a script by
    this road: the jar's own HttpOnly rule still stands between it and
    `document.cookie`.

  The file keeps its job for cookies that outlive the windows; its
  size-and-second weakness between two UNLINKED windows is a DEBTS row,
  and so is the one change the order around a save leaves to race (a
  cookie changed twice within a second).
- **The opener policy** (§ 6): the header read on a top-level response,
  the check, and SEVER.
- **Admission, the question, the status lines** (§ 4), and
  `target=_blank`.
- **The record.** Each side's page record gains a `windows:` block: the
  window's role, the setting, the opens and the refusals by cause, and a
  line a link: its generation and state, why it ended, whether it is filed
  under the window or a frame, the origin of the document at its other end
  (its opener's, on the parent link, and whether the window disowned it),
  records and bytes each way, the sends answered FULL, and messages by how
  they arrived (delivered,
  `messageerror`, origin mismatch, unheard, no document, failed). Never an
  address, a name, a message's contents or a cookie; cookies told and heard
  are WO.4's counts, a port's lanes and records WO.6's. Read it first when
  a sign-in goes nowhere.
- **A replay** (REPLAY.md § 5) is one window alone: it is opened by no
  window, opens none and answers no question, and `popups` is none of its
  inputs. It reads a kept record's `windows:` block, and a page whose
  window was opened by another, or whose block counts any window asked
  for (opened, found, unlinked, a question, a refusal, a `_blank` read in
  place), is unjudged for it, by name, and never compared. A block that
  counts nothing is judged as no block is. The counts are the window's
  since it first asked, so the later pages of a window that asked are
  unjudged too.

## 9. Not built, each a DEBTS.md row

- Same-origin windows reaching each other's documents and functions (§ 2).
- A port's lane relayed by a window outliving that window, and a relayed
  message that carries a port (§ WO.6, as built).
- A `MessagePort` whose waiting messages carry ports, sent to another
  window: `DataCloneError` (§ WO.6, as built).
- `MessagePort`'s `close` event.
- An `ArrayBuffer` in a transfer list across a link is copied, and
  detached at the sender, as a transfer is.
- `sessionStorage` copied into the opened window, as the standard copies it.
- A `storage` event in one window for a change made in another.
- A name that crosses the pipe: a window finds by name the windows it
  opened itself, and not its opener, its opener's other windows, or a
  frame of any of them.
- A POST form with more to send than a window's start holds (a body of
  over 32 KiB, or a type of over 255 bytes) aimed at a window: it is sent
  in the document it is in, the page's or a frame's, and the status line
  says so.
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
does not hold the focus is the one to check). libway changes in WO.4;
WO.1 makes one of its MIME predicates public (`way_mime_quoted_byte`), so
its library is rebuilt with that slice too.

| Slice | What | Proof |
|---|---|---|
| **WO.1** | libdom: `d_clone_pack`, `d_clone_unpack` | host: round trips of every kind the clone takes, across two runtimes; a corpus of broken packs under ASan; every allocation failed; mutants |
| **WO.2** | libdom: `window.open`, the handle and its context, `opener` and its setter, the seam, `close()`, the three-argument `document.open` | host: two bindings in two runtimes joined by a test host that carries the seam's calls as bytes; every key of the handle and every refusal; a frame as the opener, and its context ending; the lifecycle table row by row; mutants |
| **WO.3** | yonder: `owl.c`, `links.c`, the opened role, the spawn door, no SIGPIPE, the queues' bounds, the initiator on NAVIGATE, the record. `popups` is read as `off` (the default until WO.5) or `allow`, with the limit | host: the framing core; the scripts host with a loopback link; a stalled receiver held at its bounds and closed cleanly; a ninth open after eight closes with an old handle kept. QEMU: each side closed in turn with a write pending in the other, which stays usable; a popup closed with Roam open, and the opener hears it; a two-origin fixture whose server shows the first load's and a remote navigation's `Referer` and fetch metadata |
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
| 2. A write racing a close can end the surviving browser | § 5: each side keeps a read end of its own outgoing pipe, so no write raises SIGPIPE; the drain frees a writer held by a window that has gone (a handler, the first answer, was dropped in WO.3's design state) |
| 3. A grandchild can keep a dead popup's pipe alive | § 5: one spawn door, `/dev/null` for an opened window's children |
| 4. The navigation records lose the initiator | § 5: no address on the command line; every load is a NAVIGATE with its initiator |
| 5. The opener relation needs a severing rule | §§ 4, 6: `noreferrer`; the setter's DISOWNED; the opener policy and SEVER |
| 6. A frame that opens a window cannot get its reply | §§ 3, 6, 7: the opener end belongs to the calling context. A frame caller is supported, not refused |
| 7. Unlinked opens can bypass admission | § 4: admission before the kind of window; an unlinked window is started as a linked one is and counted the same; a script's click is not the person's |
| 8. The receive queue can grow without bound | § 5: 256 records and 16 MiB, with push-back |
| 9. Sequential closes can exhaust the slots | § 6: a free slot is taken again with the next generation |
| The first end-to-end acceptance test | § 10: WO.4's acceptance, as written |

## WO.1, as built (2026-12-11, Opus)

`userland/libdom/clone_pack.c`, declared in `internal.h` beside the rest
of the clone; the wire form is its header comment. No caller in this
slice: WO.2's post and its MESSAGE delivery are the first.

**The calls.**

```c
uint8_t *d_clone_pack(JSContext *ctx, const DClone *clone, size_t *length);
void d_clone_pack_free(uint8_t *bytes);
DClone *d_clone_unpack(os64_dom_t *dom, JSContext *ctx, const uint8_t *bytes, size_t length,
                       DUnpackRefusal *refusal);   /* { rule, at } */
```

- **Pack** gives one buffer of libos64's heap, charged to no engine, which
  any thread frees with `d_clone_pack_free`; or NULL with an exception
  pending: `DataCloneError` for a record past a bound or holding a
  `MessagePort`, `QuotaExceededError` when the heap refuses, or what the
  engine threw reading a string. Pack detaches nothing and ships nothing.
- **Unpack** gives a record of the receiving engine that `d_clone_read`
  takes unchanged; or NULL with `refusal.rule` naming the rule the bytes
  broke and `refusal.at` the offset of the field that broke it, and no
  exception pending; or NULL with `D_UNPACK_NONE` and the receiving
  engine's own exception pending (memory, the deadline).
- clone.c's one change is a 35th held intrinsic, `BigInt` (`H_BIGINT`),
  through which unpack makes a BigInt beyond 64 bits from its text.

**What WO.2 must do with them.**

- **The post's order:** write, pack, queue the pack, and only then
  `d_clone_detach`. A refusal at the pack or at a full queue then leaves
  the transfer list's buffers as they were.
- **The receiver tells three outcomes apart.** A refusal (`rule` not
  `D_UNPACK_NONE`) is `messageerror`. NULL with `D_UNPACK_NONE` is the
  receiving engine failing, which is not a `messageerror`: the task ends
  as `message_make` ends one whose engine refused. And a record unpacked
  can still make `d_clone_read` throw a catchable error (a CryptoKey
  where the context is not secure; a RegExp source its constructor refuses,
  which a forged pack can carry): that is `messageerror` too.
- **Telling a catchable throw from the engine's failure** must be done
  inside the task's budgeted call, as `message_make` does.
  `d_exception_catchable` outside one answers true whenever a realm
  exists, even after an out-of-memory error.

**The bounds** (each refused at the sender as `DataCloneError` where the
sender can see it, so a legitimate value meets them there and not as a
`messageerror`):

| Bound | Value | Why |
|---|---|---|
| a pack's length | `D_CLONE_PACK_MAX`, 16 MiB - 64 KiB | § 5's 16 MiB MESSAGE, with room for its two origins |
| items | `D_CLONE_PACK_ITEMS`, 2^20 | the receiver pays about 150 bytes an item where the wire pays 1 to 4; 2^20 keeps a link from amplifying a small pack into an engine's sticky failure. A CryptoKey counts as 8 (`D_CLONE_PACK_KEY_ITEMS`; WEB_CRYPTO.md § A key in a message has the measure) |
| BigInt digits beyond 64 bits, all of a pack's | `D_CLONE_PACK_BIG_DIGITS`, 2^20 | decimal conversion is quadratic in the digits; one BigInt is held to the engine's parse ceiling, 310,688 digits |
| transfer slots | `D_SEQUENCE_MAX`, 65,536 | the sender's own transfer list bound |
| the views past a resizable buffer's bytes, their ends summed | at most `D_CLONE_PACK_MAX` | clone.c's reader grows the buffer to each one's end and back; summed, so a pack of many such views cannot make the receiver grow a buffer over and over. The sender cannot see it, so only the receiver refuses it |

Depth has no bound of its own (§ 7). The suite's 200,000-deep list and
200,000-long cause chain cross in both profiles.

**What a pack costs.** Pack walks the record once into one buffer whose
first size is 64 bytes, 16 an item and a transfer slot, and every buffer's,
blob's, key's and bitmap's bytes, so the common message is one allocation (the suite counts exactly one for
a hundred numbers). It makes no engine allocation but a temporary for each
string the engine does not hold as one piece of ASCII and for each BigInt
beyond 64 bits. Unpack allocates the record's items and a table of
where each object is once, a stack of open containers grown by doubling,
and then only what the record holds.

**What unpack holds beyond the form.** clone.c's reader makes some
objects without their page-facing constructors, so unpack holds what a
constructor guarantees wherever something later relies on it: an
ImageData's array is a `Uint8ClampedArray` of exactly 4 x width x height
elements over a buffer that is not resizable; an ImageBitmap has a width and
a height, exactly 4 x width x height bytes, each colour at most its alpha
(the drawing library's premultiplied form); a Blob's or File's type has
only bytes some Blob's type can hold, every one an HTTP quoted-string
token code point (`d_blob_type_holdable`), so no CR or LF reaches the
header lines XHR and FormData write a type into; a CryptoKey is one an
import or a generation here makes, a point's place on its curve apart
(`d_crypto_key_shape_ok`, `d_crypto_key_material_ok`; WEB_CRYPTO.md § A key
in a message); and an array's own
`length` is never a key, as defining it would coerce the value. The other
kinds are made by the engine's own constructors (wrappers, `Date` with its
time clip, `RegExp`, `Map`, `Set`), or reach no consumer that relies on
more than the form gives (a File's name, which the multipart encoder
escapes; its `lastModified`; a `DOMException`'s name, whose `code` is a
lookup, and its message; an error's message and stack).

**The proof** (`tools/test_dom_host.sh --clone-pack`,
`tools/test_dom_clone_pack.inc`):

- round trips of every kind the clone takes, packed in one runtime and
  unpacked, packed again byte for byte, read and checked by a script in a
  second runtime with a binding of its own; identity and cycles; every
  bound at its edge on both sides;
- forged packs, one for each rule, each refused with its rule and offset,
  among them each constructor's fact above broken, beside the legitimate
  values at its edge taken;
- a corpus: every prefix of each pack refused, and each byte changed (eight
  values at each position of a pack of 4 KiB or less, a sample of a larger
  one, and multi-byte changes), every change refused or taken and, when
  taken, packing to the same bytes and read without a fault, under ASan
  and UBSan. 25 packs give 58,122 changes;
- every allocation failed in turn, the binding's and the engine's, in
  pack and in unpack, with nothing leaked and a refused unpack never
  reported as a refusal;
- `tools/test_clone_pack_mutants.py`, one mutant for each rule.

`--clone-pack` runs in 10.6 s in the target profile and 23.6 s sanitized.

**Booked** (DEBTS.md § Classic browser scripting): pack's engine temporary
for a string that is not one piece of ASCII; views a getter left past
their buffer's bytes mid-clone, ending past 16 MiB - 64 KiB together,
which pack and arrive as `messageerror`; the item and digit bounds as `DataCloneError`s
`structuredClone` does not give; a long BigInt's decimal text.

## WO.2, as built (2026-12-11, Opus)

`userland/libdom/include/dom/windows.h` is the seam;
`userland/libdom/window_open.inc` (included by `window.c`) holds
`window.open`, the handle, the mirror Location, the opened window's own
members and the arrival; `message.c`'s `d_link_post` is the post through
a handle; `browsing_context.inc`'s `context_end_windows` tells the host a
frame that asked has ended. No caller sets a provider yet: with none,
`window.open` answers `null` for a new window, as it did.

**The seam.** The host sets `os64_dom_windows_t` on each binding with
`os64_dom_set_windows`:

| Call | When | |
|---|---|---|
| `named(opaque, asker, name, length)` | a name `open` was given that is no keyword | the context of the window's own of that name, admitting its frame if need be, or NULL |
| `open(opaque, source, context, address, name, name_length, &features)` | a new window, or a name `named` found nobody for | answers a link, or `OS64_DOM_NO_LINK` for a refusal and for an unlinked window |
| `link(opaque, link, &ask)` | POST, CLOSE, FOCUS, NAVIGATE, DISOWN | OK, CLOSED, or FULL for a POST |
| `state(opaque, link, &out)` | each read of `closed`, `location`, `opener` and each post | closed, a serial, the address, the origin |
| `context_ended(opaque, context)` | a frame context that asked for a window has ended | once a context, after the commit, never for a root |
| `close_self(opaque)` | `window.close()` in a window a script opened | |

The host calls in with `os64_dom_window_opened(top, parent_link, flags)`
before any author script of an opened window's top document (flags
`BY_SCRIPT`, `POPUP`, `DISOWNED`), and `os64_dom_window_message(dom,
link, &message, &refusal)` for each MESSAGE, freeing the pack with
`os64_dom_pack_free` after. libdom calls the provider on the page's
thread, under a provider loan; a call into this header from inside a
task or a loan is refused (`BUSY`, `REFUSED`).

**`window.open`'s steps.** After the arguments are converted (which runs
script, and so may remove this window's frame), a window that is not
fully active asks nothing and answers `null`, a keyword included: its
binding or the entry not delivering, or its context discarded or its
iframe gone from its document. That is Chrome 159's answer from a frame
that removed itself; Firefox 161 throws an error no standard names
(captured). The address is resolved against the entry document
(SyntaxError when it cannot be). An empty target is `_blank`.
HTML's features tokenizer and popup check: `width`/`innerwidth`,
`height`/`innerheight`, `popup`, `noopener`, `noreferrer` (which sets
`noopener`), and the bar features for the popup check alone. `noopener`
and `noreferrer` are taken out before the popup check (HTML's open steps
7 and 8), so `"noopener"` alone is no popup and `"noopener,width=300"`
is one. A `null`
features is no features (WebIDL's [LegacyNullToEmptyString]: no popup,
captured in both browsers), while the text `"null"` names one and so is
a popup; a `null` address or target is the text `"null"`. The target
is chosen among THIS window's contexts (the one whose `open` was called;
the entry only resolves and is the host's `source`). Chrome 159 and
Firefox 161 both answer `parent.open("", "_self")` called from a child
frame with the parent (captured), where HTML's text takes the entry's
context:

- `_self`, `_parent`, `_top`, any case: that context is navigated when an
  address was given and its proxy returned, with `noopener` too (Chrome
  159 and Firefox 161 agree).
- a name: asked of the host (`windows.named`, dom/windows.h), which knows
  the frames no script has touched as well as those with a context. yonder
  looks it up as it does a link's target, by the same function (IFRAME.md
  § As built, F.10.3, "A NAME"): the asking frame, its own frames, then the
  page and its frames, passing over one the asker may not navigate, and
  the frame found joins the page's scripts there, since `open` returns its
  window. A host with no lookup finds nothing. It is navigated when an
  address was given and returned; with `noopener` it is navigated and
  `null` returned. That is Chrome's answer; **Firefox 161 skips the name
  search under `noopener` and opens a new top window**.
- anything else is the host's `open`, filed under the asking frame's
  context, or none for the top. A frame that called `open` is marked
  whatever the host answered, so a window it started unlinked still ends
  with it. `null` for no provider, a refusal and `noopener`; otherwise the
  handle for the link.

`document.open` with three arguments is `window.open` on the document's
window; on a document with no window or one not fully active (a frame
that removed its own iframe among them), InvalidAccessError, as both
browsers throw.

**The handle** is a `Window` with a null prototype and window_cross_names'
seventeen keys, whatever the two origins: the other window is another
program. Its methods and accessors are functions made in each reader's
realm and kept, so `w.close === w.close` in one realm and not across two.
It is listed weakly where its link is filed (the context, or the binding
with none); the finalizer unlists it, a drain clears every listed one's
link (it then reads closed), and what it holds it traces. `closed` asks
`state`; `close()` asks CLOSE on a child's handle and nothing on the
parent's; `opener` is the holder's window on a child's handle and `null`
on the parent's; setting `location` navigates.

**The mirror Location** shows a reader of another origin the six keys a
cross-origin Location shows (`href`'s setter, `replace`, `then` and three
symbols), and a reader of the mirror's origin also `href`, the parts,
`toString` and `assign`. Its `origin` is the state's origin, so a popup's
first `about:blank` reads as its opener's. Every other key throws
SecurityError for every reader (DEBTS.md). A navigation through it is
resolved against the entry document and asked as NAVIGATE with the
incumbent as `source`. **A closed mirror is an empty Location for every
reader**: the same-origin keys shown, `href`, `toString()` and each part
`""`, `origin` `"null"`, and `assign`, `replace` and the `href` setter
asked of a host that answers CLOSED, so none of them throws and a page
polling `w.location.href` then `w.closed` reaches its `closed` check; the
keys it does not have and the part setters still throw. That is Firefox
161's `""`; Chrome 159 keeps the last address, which libdom, holding no
state of a link, does not have. A poll of a live link costs no
allocation: `closed` is one call, `href` one call, an origin check kept
for the serial when it costs a parse (a closed mirror's is not kept), and
the string kept from the last read while the serial stands.

**The post** (`d_link_post`): the overloads converted as
`d_window_post_message` converts them; the target origin parsed (`*`,
`/`, or an absolute URL's origin; SyntaxError) and carried as `*`, a
serialized origin, or `null` for one no document has; a `MessagePort` in
the transfer list is DataCloneError before the value is read (WO.6 gives
it a lane instead: § WO.6, as built); a link not
live answers `undefined` with nothing read; then write, pack, POST. OK:
the transfer list's buffers are detached and the pack is the host's.
CLOSED (a getter may close the link mid-write): the pack freed, nothing
detached, `undefined`. FULL: the pack freed, nothing detached,
QuotaExceededError.

**The arrival** (`os64_dom_window_message`), in order: NO_DOCUMENT (no
binding, closed, not delivering, no provider); REFUSED (inside a task or
a loan, or a field missing); MISMATCH unless the target origin is `*` or
the origin of the document now in the binding; UNHEARD when nothing
listens to `message` or `messageerror`, the engine untouched; then one
task. In it the source is the handle for the link (the parent's for the
opened window's parent link), the pack is unpacked and read in the
target's realm. A pack the unpacker refuses is `messageerror` with no data
and ERROR with its rule and offset; a read that throws a catchable error
is the same with rule 0; the engine failing is FAILED and no event.
Otherwise MESSAGE.

**The opened window's own members.** `window.opener` is the parent link's
handle while the link is live and the window not disowned, `null`
otherwise and in every frame. Setting it to `null` marks the window
disowned and asks DISOWN once; any other value defines an own property.
`window.close()`, and `top.close()` from a frame of either origin, call
`close_self` once in a window opened `BY_SCRIPT`. A `POPUP` window's
`locationbar` and the other bars read `visible` false. A message on a
disowned link still arrives with a source.

**A context's end.** A frame context marked as having asked is ended
when its element leaves the page (inside the removal) or when the commit
that discards it is done (after `context_change`'s commit and
`os64_dom_context_replace`'s), once, the mark cleared as it is told. A
root is never marked.

**Decided here.**

- **`window.name`** is the window's (IFRAME.md § The window's name): WO.3's
  opened window starts with the name the opener asked for, and yonder
  carries a name a script sets to the window's next document, frames off
  (the binding's own store, libdom `browsing_context.inc` § THE WINDOW'S
  NAME) or on (the root context's). A root keeps its name whatever the
  origin of the document it commits, as Chrome 159 does where HTML clears
  a non-auxiliary window's (DIVERGENCES.md); a navigation the opener
  policy moves into another browsing context group clears it
  (`coop_departs`).
- **The host's `state` is a plain read of its table on the page's
  thread**: no lock, no allocation, no clock, since a page polls it.
- **The host's take of a MESSAGE is the task**: libdom does not queue
  arrivals; § 5's bounds are the only queue.
- REFUSED covers a call from inside a loan and a message with a field
  missing alike; nothing else in this slice needed a separate answer.

**What WO.3 must do.**

- STATE carries the origin (§ 5's record); before HELLO, `state` answers
  `about:blank` with the opener document's origin.
- Set the provider on every binding of the window, the root and each
  frame's, before any author script; call `os64_dom_window_opened` in
  `ensure_runtime` beside `frames_root` for an opened window, for every
  top document, severed, disowned and unlinked ones included.
- Pass the opened name as the root context's name.
- Resolve an arrival's binding at the arrival: the page's binding for a
  window-filed link, `os64_dom_context_active(context, generation)` for a
  frame-filed one; count NO_DOCUMENT.
- Count the arrival's verdicts in the `windows:` block, with both origins
  for MISMATCH.
- `open`'s name lookup and origin check; a token that is never 0; CLOSE of
  an ASKING link closing it at once.
- Sever a retired cluster's frame-filed links without being told (a
  cluster freed whole tells nothing).
- Consume the source's transient activation when it starts a window (not
  captured: § 4's question).

**The proof** (`tools/test_dom_host.sh --window-open`,
`tools/test_dom_window_open.inc`): a fake host that keeps the links as
slot and generation, carries each POST as the pack's bytes into another
binding's runtime through `os64_dom_window_message`, and answers `state`
from its table. Three standalone windows (a.test, b.test, a.test again):
the handle's shape and every refusal, the features table (`noopener` and
`noreferrer` alone and together no popup) and a `null` features, the
keywords,
`_self` navigating, three-argument `document.open`, no provider, a link
named again, a slot taken again with an old handle kept, collection; a
post and its reply with `event.source === w`, MISMATCH, UNHEARD, a refused
pack, a forged RegExp, NO_DOCUMENT, REFUSED inside a loan, FULL, transfers
and a port, a link closed by a getter; the mirror cross-origin and
same-origin, its navigations, a poll of 1,000 reads of each with no
allocation, and both closed, read empty without a throw, also when the
host still answers the last address, origin and serial; the opened
window's opener, disown and close, and an opener whose link has closed;
`noopener` null when the host links anyway. A window with frames: the
keywords, which look no name up, a name the host finds, one it makes a
frame for as it is asked, one it finds nobody for left to its `open`, and
a removed frame's, a named frame with `noopener`, a cross-realm function, `top.close()` from either frame,
`context_ended` on removal (a frame whose one ask was unlinked included)
and after a replace's commit, never for the root, a frame that removed
its own iframe (or had it removed inside the
address's conversion) and one whose realm retired inside it opening
nothing and answering `null`, a keyword included, the three-argument
`document.open` there throwing, `context_ended` still told once, and the
opened top's name kept across an origin change. Every
allocation refused in turn across an open, a post, a location read and an
arrival; and in an arrival alone, in each heap, where every refusal FAILS
and dispatches nothing, the listeners counted outside the page's runtime.
`tools/test_window_open_mutants.py`, one mutant for each rule,
55 of them, each built under the suite's `-Werror`.

`--window-open` makes 409 checks in about 1 s in the target profile and
2,644 in about 43 s sanitized, where the sweep refuses 248 allocations and
the arrival's own refusals fail 90 arrivals.

**Booked** (DEBTS.md § Classic browser scripting): the mirror's other
keys; HTML's termination nesting level; `w.opener` after the opened window disowned; the name search's
reach and order; `window.name` with frames off and across navigations; a
`MessagePort` across a link; `window.open` with the Modern Web switch off.
The row "`open()` with three arguments opens nothing" is paid.

## WO.3a, as built (2026-12-12, Opus)

The first half of WO.3: the records, the link table and the spawn door.
Nothing in yonder calls `links.c` yet; WO.3b gives it the opened role, the
provider, the record's `windows:` block and the page's turn.

**`apps/yonder/owl.c`** (`owl.h`) is the framing of § 5, pure: a writer
for each record, which refuses a field past its bound (a name of 255
bytes, an address of 8,191, an origin of 512, a form's type of 255 and its
body of 32 KiB, a pack of 16 MiB - 64 KiB) by answering 0, and a reader
that takes bytes in whatever pieces they come, hands the caller a NEED for
a payload's buffer so a record is never copied twice, and names the rule a
broken stream broke. The three start records' largest total,
`OWL_START_MAX`, is held under 64 KiB by a `_Static_assert`, so the opener
can write them whole into the empty pipe before the window runs
(`kernel/include/pipe.h`'s capacity, named in the comment, since a kernel
header cannot be included). JAR is a known type in WO.4 and unknown here.

**`apps/yonder/links.c`** (`links.h`) is §§ 5 and 6 behind `links_env_t`
(spawn, kill, reap, ring, the records that act), so the host suite drives
it over POSIX:

- *The table*: slot 0 the parent link, slots 1 to 8 child links; a token
  is `(generation << 4) | (slot + 1)`, never 0. ASKING links and started
  windows not yet reaped, linked or not, count against the limit of 8, and
  an open at the limit reaps once first (a pid that is not a window's is
  handed back). A reap clears the row from every link that names it. The
  open's order: `javascript:`, a name already open that the asker finds
  (navigated, FOUND; WO.5, as built, A name), popups off, the limit, a name over 255,
  then unlinked or a new slot.
- *Starting*, at the page's next turn: two pipes, the start records
  written into `down`, the spawn on `(down[0], up[1], up[0])`, `up[1]`
  closed, `down[0]` kept as the copy, the two threads. A pipe, a bell or a
  spawn that fails frees the slot, which reads closed.
- *The reader* feeds owl, checks the link's rules and hands whole records
  over under the link's lock; the page moves them to its own list in one
  take. It holds at 256 records or 16 MiB across both lists, and the page
  rings it when they fall below half. Its HELLO deadline is one for the
  whole record, fixed as it starts; at it the window is killed and the
  reader reads on, discarding, to the end-of-file the kill gives it.
- *The writer* writes queued records and a MESSAGE's pack without copying
  it, and closes its end after the link's last record (CLOSE, SEVER,
  CLOSING or the END a leave queues), which is the slot's own node
  (`send_terminal`): a link queues one, it needs no memory and the send
  bound does not hold it. POST, NAVIGATE and FOCUS answer FULL past the
  bound, or with no memory for their node.
- *CLOSE's deadline* is the page's: `links_close` takes the caller's time
  and sets `close_by_us`, `links_turn` takes the caller's time for the pass
  and kills a closing child whose end-of-file the page has not taken by
  then, and `links_wake_us` answers the earliest such deadline for the
  page's sleep. `links.c` reads no clock on the page's thread for it.
- *Retiring* (end-of-file, a broken rule, a failed read or write, a HELLO
  timeout) drops what the page had not taken and wakes both threads; the
  writer stops at its next record, and the reader drains its copy as § 5
  says: nothing if the writer is done within 20 ms or the peer sent CLOSE
  or SEVER, otherwise polls while they find bytes. The page joins both,
  closes their handles and frees the slot, and the generation moves. An
  opened window's parent link that took CLOSE is retired only once its
  writer is done.
- *STATE* goes in the slot's own node, at most one a turn and the latest;
  the writer rings the page when it gives the node back.
- *The page's bell.* The threads ring it when they hand something over;
  `links_message_taken` rings it when a record or the link's end waits
  behind the MESSAGE taken, since the turn stopped there.
- *The opened side*: `links_start_read` takes the start records off slot 0
  without waiting (and any bytes past them, for the parent link's reader);
  `links_make_opened` puts the parent link on slots 0 to 2, OPEN, its
  first record a HELLO back carrying the cookie mode it was given. It
  refuses a start that is not whole or is unlinked; an unlinked window
  makes its table with `links_make`.

**The spawn door** is `yonder_spawn(argv, why)` in `yonder.c`: Roam on a
download's folder and a new window on an address go through it, handing
the child `s_spawn_slot` in slots 0 to 2 (-1, this window's own; an
opened window's start sets it to `/dev/null`). `tools/test_yonder_host.sh`
fails on an `os64_spawn*` or `os64_launch_file` call in `apps/yonder`
outside `yonder_spawn` and `yonder_spawn_linked`; the linked form, for
the opened window's own start, comes with its caller in WO.3b.

**Decided here.**

- **A CLOSE ends at the window's CLOSING.** The opened window reads CLOSE
  and leaves (`env.leave`, which calls `links_leave`), and its link outlives
  the opener's end-of-file until the writer has written the messages
  queued before and during the leave, then CLOSING. The opener hears them
  all and records `closing`.
- **A context ending severs a closing link too.** The match is "filed
  there and still delivering", so a link whose CLOSE is on its way stops
  delivering at once; its CLOSE stays the last record written.
- **`javascript:` is refused before a name is looked up**, and a handle's
  navigation to it answers `LINKS_IS_JAVASCRIPT`: the receiver would
  break a healthy link for it.
- **A broken rule kills nobody.** The side that saw it stops; the other
  reads an end-of-file, and a window lives on with no opener. Its process
  row stays until a reap finds it.
- **An exit is owed** (`links_exit_owed`) after a window's end-of-file, a
  HELLO timeout or a kill: the page reaps then. A window orphaned by a
  broken rule or a SEVER may live on, so its row waits for the reap at the
  limit or the page's own.
- **A writer that will not start** ends the link as a failed write at the
  page's next turn, its end closed, so the window reads an end-of-file;
  the reader runs on until the window closes its own. A reader that will
  not start ends the window.
- **An arrival with no memory breaks the link** (`no memory`), rather than
  dropping a record and limping on.

**The proof.** `tools/test_owl_host.sh`: a model encoder and reader beside
owl's, every record type at its bounds and past them, every split point
and pieces of 1, 2, 3, 7 and 4,093 bytes, every prefix of every stream,
each broken rule and end-of-file at every offset; under ASan and UBSan.
`tools/test_owl_mutants.py`, 68 mutants. `tools/test_yonder_links_host.sh`
under ASan and UBSan, then ThreadSanitizer, with SIGPIPE at its default (a
raise ends the suite) and any read of a copy with patience counted as a
failure: the loopback link both ways (HELLO, STATE, NAVIGATE with its
initiator, MESSAGE, FOCUS, CLOSE, the found name and its context and
origin, the mirror before HELLO); SEVER by context and by cluster; forty
CLOSEs with the window's messages in flight and more posted as it
leaves, every one arriving before CLOSING, and forty SEVERs with messages
in flight, the end staying severed with no rule, neither window reading
its copy; a SEVER reaching a window whose writer is held while its
opener's page does not turn, the window reading nothing until the
opener's reader frees the writer; the
refusals, a failed spawn, pipe and bell; an unlinked window; the limit,
an unlinked ninth and an old token; each owl rule and each link rule at
an opener and at an opened window, and starts that are none; HELLO's
whole-record deadline against a window that sends four bytes and then
two; CLOSE's kill on the page's own clock, set by hand (a held 1 MiB post,
then CLOSE: not at the deadline less a microsecond, killed at it; a window
whose end-of-file comes in time, never), and a window reaped at the limit
before its end-of-file reached the page, whose row the next window takes
and which the deadline then does not kill; a window killed mid-record
with the writer held in a 1 MiB record, freed within 2 s by polls while
they find bytes; a broken record inside a CLOSE's deadline, the writer
done and the copy unread; a MESSAGE with a NAVIGATE or the end behind it,
and a STATE behind a held post with a second document skipped, each
reached with passes only on the page's bell; 1,200 NAVIGATEs behind a
held writer stopping at the send bound with FULL, FOCUS and POST FULL
there, and a CLOSE and a SEVER still the last record written; every
allocation refused across a sever, a close and a leave; a context or a
cluster ending a link before and after its CLOSE, a message already read
not delivered; `javascript:` refused by name and by handle with the link
still open; each receive bound alone and both at once with FULL; STATE
allocating nothing; every allocation refused in turn; leaving. Each copy's
reads are counted by whose copy it is, and the thread handles still open
at the end of every case (a join leaves its handle open, as libos64's
does). `tools/test_yonder_links_mutants.py`, 79 mutants, the two left out
named in its docstring.

## WO.3b, as built (2026-12-12, Opus)

The second half of WO.3: `links.c` wired into yonder's loop, the opened
role, the provider on every binding, and the record's `windows:` block.
With `popups = allow` in `yonder.conf` a page's `window.open` starts a
second yonder joined by a pipe. Everything lives in `yonder.c` § WINDOWS A
SCRIPT OPENS.

- **The provider** (`kWindows`, `dom/windows.h`) is on every binding, a
  frame's included, with the `opened` and `retiring` hooks
  (`scripts.h`). `windows_open` reads the initiator's origin, the
  referrer (none under `noreferrer`) and the transient activation the
  moment the script calls. An open that starts a window, linked or not,
  consumes the activation. A found name does not.
- **The table is NULL until it is first needed**: an open, or an opened
  window's start. Every hook into the loop (`windows_turn`, `windows_due`,
  the queued task's message, the record, the leave) answers nothing for a
  NULL table, so a window that never opens one runs the checks and
  nothing else.
- **The page's turn** (`windows_turn`) runs once a pass, after relayout
  and before the stream and every task: the document's STATE when the
  page's address or serial moved (`links_document`), `links_turn`, each
  mirror's origin parsed when its serial moved (so `state` allocates
  nothing), and the head messages no document will take, counted as
  `no document`. The open that returns a link reads its mirror's origin
  too (`windows_mirror_read`), so a handle is readable in the task that
  made it. `windows_due` offers a closing child's deadline to the
  loop's sleep.
- **A link MESSAGE is a queued task** of the document now filed under its
  context: the page on screen's for the window's own links, the frame's
  member for a frame's. `ordinary_task` compares the earliest one's
  arrival with the realm's other tasks (`windows_message_at`), and
  `windows_message_fire` runs it as one task. A message the engine refused
  waits for a later turn. Every other arrival is taken, and counted by how
  it arrived.
- **The opened role.** `--opened` is found before anything prints. The
  start is read off slot 0 without waiting (`links_start_read`), every
  program the window starts holds `/dev/null` in slots 0 to 2
  (`s_spawn_slot`), and so does its scripts' console. The window takes
  the size HELLO carried, clamped to the screen and at least 200 by 150,
  at 100,80, and neither reads nor saves the person's yonder placement.
  `windows_start` makes the parent link on slots 0 to 2
  (`links_make_opened`) and performs the first NAVIGATE as its
  initiator's navigation. A start that is not whole is logged, and the
  window carries on with no opener and no first address, still printing
  to the kernel log and `/dev/null`.
- **NAVIGATE** goes through `windows_navigate` as a navigation its
  initiator asked: Referer, fetch metadata and a downgrade are judged from
  `from` and the initiator, as a script's own navigation is (a form's POST
  as a form's is: § WO.5, as built, A form's POST), and a
  frame-filed link navigates its frame. A handle's navigation to
  `javascript:` is refused and the status line says so.
- **Severing.** A browsing context ending (`windows_context_ended`) and a
  root's cluster retiring (`windows_retiring`) sever the links filed with
  them. `opener = null` is `links_disown`, and a later document of the
  window reads `opener` null and `OS64_DOM_OPENED_DISOWNED`.
- **`window.close()` in an opened window** ends the loop ("the page
  closed its window (window.close)"). CLOSE from the opener ends it too.
- **Leaving.** `windows_leave` runs after every page's unload has queued
  what it said, so CLOSING follows the page's last messages.
  `windows_flushed` runs after the window is destroyed: it gives the
  writers up to 2 s (`LINKS_FLUSH_MS`) and polls `links_flushed` every
  5 ms, because there is no GUI bell to wait on once the window is gone.
  A peer that reads nothing holds a writer only that long, and the exit
  ends it. Finished children are collected at the next turn
  (`children_turn`), never waited for. A window's pid frees its row in the
  table, and any other pid is one of `g.children`.
- **`popups`** (`settings.c`): `allow` or `off`, and `off` when the key is
  absent. `ask`, another value or an unreadable file are read as `off`,
  and the status line says so at start-up, among the other settings that
  could not be had. A refused open puts its cause in the status line
  (`windows_refused_said`): that sentence, or for a plain `off` the line
  naming `popups = allow`, the limit, a long name, or no memory.
- **The record.** `diag_windows` writes the block of § 8 at each write of
  the record: arrival, pictures in, leaving, and the reading chord. A live
  page's file therefore holds the state at its last write. For example, an
  opener's link reads `starting` at arrival and `closed` when the page is
  left. The block's lines are the role and setting (`an opener`, `opened
  by a script`, popups, live links of 8, opens found and unlinked); the
  refusals by cause; one line a child link (generation, state, close
  asked, the slot's last link, filed under the window or a frame, the
  mirror's origin, records and bytes each way, the sends answered FULL,
  arrivals by kind, why it ended); and one parent line (the same
  counts, the opener's origin and whether it was disowned). No address,
  name, message contents or cookie is recorded. A window with no table
  writes no block.

**Where yonder prints, in an opened window** (§ 5's print rule):

| What | Where |
|---|---|
| yonder's own lines (`say`) | the kernel log |
| the pages' `console.log` | `/dev/null` (DEBTS) |
| programs the window starts | `/dev/null` in slots 0 to 2 |
| slot 2 | nothing writes it |
| `ui_theme.c`'s "libui: unusable startup theme", `fmt.c`'s tripwire | slot 1, the link (DEBTS) |

The last row breaks the link if it ever prints: the opener's handle reads
closed and its posts go nowhere, while the window stays on screen with
`opener` null. libos64 is outside this slice, so it is booked.

**Decided here.**

- **An opened window's slot 1 is never written by yonder**, and the
  framing has no resynchronizing record, so one stray line ends the link.
  That is why `say` was found before anything else in `main`.
- **The window's own link messages are tasks of the page on screen**, in
  `ordinary_task` beside its other tasks, so they arrive with frames off
  as well as on; a frame's are its member's tasks.
- **A closing window's link outlives its window on screen** for at most
  2 s: the window is gone from the screen at once and the process follows
  once its writers are done.
- **A new window's mirror has its creator's origin, as the creator's
  binding holds it**, until the window says otherwise. HTML gives the
  initial `about:blank` its creator's origin; the table carries that
  origin serialized, and a `file:` page's serializes as `null`, which
  parses to an opaque origin equal to nothing. So `windows_open` takes the
  binding's own (`yonder_scripts_origin`), an opaque one with its
  cluster's identity, and `w.location.href` read at once answers
  `about:blank`, as in Chrome 159, from `file:` as from `http`. A binding
  made with frames off has no origin of its own, so there a `file:`
  page's read throws (DEBTS). Firefox was not captured: in headless
  screenshot mode its `window.open` answers `null`.

**The proof.** `tools/test_yonder_scripts_host.sh` gains the loopback
link (`test_yonder_windows.inc`, `test_yonder_windows_os.inc`). The window
a page opens is a forked copy of the suite, so both ends of each link are
`yonder.c` and libdom over `links.c` on real pipes. The cases: an open
refused with `popups` off; the exchange (a handle, `closed false`, hello
and the answer each way with `source` and `origin` right, the name the
window was given); the window disowning its opener, then going to a
second document that reads `opener` null and closes itself; the opener
sending the window elsewhere (`w.location`) and the window sending the
opener elsewhere (`opener.location`), each landing with its initiator's
Referer and origin; `w.close()` and `w.closed`; a frame's link filed
under its context, the frame removed severing it at once, and a retired
cluster severing a frame's link. Every link ends and every window is
reaped before the table goes. Frames off: 26,083 checks; frames on:
54,316; 0 failed, 339 s for both. `tools/test_yonder_host.sh` (the spawn
door among its checks): 2,742 checks, 0 failed, 15 s.
`tools/test_yonder_links_host.sh`: 2,909 checks under ASan, UBSan and
ThreadSanitizer, ten runs of 27 s, every run identical, after its shim's
condition variables were moved to the monotonic clock the links read.

**QEMU** (headless, frames on unless said, `popups = allow`):

1. *Each side closed with a write pending in the other.* An opener posting
   a 1 MiB string every 50 ms to a window that closes itself after 3 s: the
   opener reads `closed true` with 14 of its posts refused FULL, still
   takes typed input, and follows a link (its record: out 16 records,
   13,632,139 bytes, full 14, ended `closing`). A window posting to its
   opener every 50 ms while the opener is closed by Alt+F4: the window
   reads `opener null`, keeps ticking and follows a link (its record:
   `orphaned`, ended `end of file`). No window was killed in either run.
2. *Roam.* A popup saves a picture, opens its Downloads panel and picks
   "Show in Roam", then is closed: the opener reads `closed true` at its
   next 200 ms poll and Roam stays open. An opener does the same and is
   closed: its popup reads `opener null` right after the last of the 619
   records the opener heard, keeps ticking, and Roam stays open.
3. *Two origins* (`tools/window_open_serve.py`, 127.0.0.1). The server's
   log: the first load of `b.test/child.html` carries `Referer:
   http://a.test:8741/`; `w.location` to `b.test/child2.html` carries the
   opener's `http://a.test:8741/`; `opener.location` to `a.test/after.html`
   carries the window's `http://b.test:8742/`. The same pages in headless
   Chrome 159 send the same Referers. Neither sends `Sec-Fetch-*` to
   these plain-`http` hosts, since Fetch Metadata goes only to a
   potentially trustworthy URL (`way_origin_trustworthy`). The headers on
   an `https` hop are left to WO.4's fixture.
4. *The page a person opens*, `tools/pages/window-open.html` from `file:`:
   its button opens the child beside it, which shows "saying hello" and
   "heard back". Once the child closes itself the page shows five `pass`
   lines, among them `its address at once: about:blank`, read in the task
   that opened the window, and `window.open: 5 of 5`. With the mirror read
   at the open taken out by hand, that line reads `FAIL reading its
   address at once threw SecurityError` and the count `4 of 5`; with the
   read put back but the creator's origin left out, the same. With
   `popups = off` its first line is the failure naming `popups = allow`,
   then `window.open: 0 of 5` (seen at `0 of 4`, before the fifth step).
   With frames off the fifth step fails as the DEBTS row says.

**A window that makes no link is what it was.** The yonder of d93ddc6cc
(before this half) was built out of tree with the build's own compile and
link lines. Only yonder's own files differ between the two, so it runs on
the same libraries. It ran beside the new one, `--exit-when-loaded`, on
four pages with no `open` call (`frames-scripts`, `frames-layout`,
`dom-classic`, `canvas-pixels`): frames on, then frames off on a boot
with `popups = off`. Each pair of records was diffed verbatim and with
every number masked. No new record has a `windows:` line. The census,
holders and element lines are identical in all sixteen records. Every
other line that differs is the binary's path, the record's random claim,
or a time: timings, a timeline line present only past its threshold,
which task was longest, a timer already past when handed over. The heap
pools taken moved both ways, one more for the new build on one page and
two fewer on another, with the live count equal each time. Each run
printed the same line on the terminal. Beside that, the scripts host
suite's checks on pages with no `open` (most of its 26,083 frames-off
and 54,316 frames-on) pass unchanged.

## WO.4a, as built (2026-12-12, Opus)

libway alone: the jar's changes told over a link, and the opener policy.
Nothing in yonder calls either yet; WO.4b wires them (the JAR record, the
hold of the first load, SEVER by policy).

**The jar's links** (`jar.c` § Linked windows, `jar.h` the contract).

- `way_jar_watch` starts the link numbering at a window's first link. It
  stamps what the file would not tell the other window: each session
  cookie, each cookie whose line the file's reader would not take back,
  each change no file has heard, with `whole` (`cookies = session`) every
  cookie, and each removal no file has heard. `way_jar_unwatch` drops the
  stamps at the last link's end.
- Each change after that takes the next stamp, under the jar's lock:
  a cookie stored (`hear`, and an applied set), a site's removal, a
  cookie let go past a limit (stamped ahead of the set that caused it,
  `stored`), each cookie Clear lets go, and a cookie past its expiry whose
  latest change a link may not have heard: stamped after `heard`, the
  stamp every live link has heard through (`way_jar_told`'s, 0 until it is
  first given). That link holds the version before, which its own clock
  does not let go. The expiry of a cookie every link has heard is not
  stamped: each jar purges it by the same clock. Nor is what a jar
  learns from the file, and a line taken from the file forgets a removal
  of that cookie still waiting to be told, since the line is the other
  window's newer word. A set and a removal of one cookie are never both
  waiting: a set forgets the removal.
- `way_jar_tells` is the latest stamp, read without the lock (an acquire
  load), which is what lets a turn ask "anything new?" for nothing. The
  RING (`way_jar_watch`'s `ring(ctx)`) is called at the first change after
  each tell, outside the lock, by the thread that made it: a page that
  sets `document.cookie` every frame rings once a tell, not once a set.
- `way_jar_tell` writes the changes after a cursor in stamp order. A
  cookie a limit let go for a set is stamped ahead of the set, so however
  a face cuts the changes into tells the removal arrives first and the
  receiver lets go of the same cookie, not one of its own choosing. A
  change from link `skip` is left out (never told back). What does not
  fit ends the bytes before it, `*through` short of the latest; a change
  a later one replaced moves `*through` past it with no bytes.
  `WAY_JAR_CHANGE_MAX` is the room one change can take.
- `way_jar_apply` validates the whole record before it changes anything:
  the op, the lengths against what a jar holds (a set's name and value
  together within `WAY_COOKIE_BYTES_MAX` and not both empty, a domain and
  a path within
  libos64's URL fields, the path rooted and with no NUL, no control byte
  in a name, a value or a domain but a tab in the first two), the flags a
  removal or a set may carry, SameSite.
  Bytes that break it are a broken peer, and are refused whole. Then the
  receiver's expired cookies go, as before a hear, so a limit never lets
  a live cookie go in an expired one's place. Each set replaces its
  namesake keeping the receiver's age for it (RFC 6265 § 5.3 step 11), or
  is new with the age it was told; one equal to the jar's cookie in every
  field counts `same`, and stamps nothing and rings nothing; one already
  past its expiry is a removal of its namesake from that link, noted for
  the file and told on, since the version the receiver and its other
  links hold is older than the one that expired (`dropped` when there is
  no namesake). The receiver's own limits hold after each set, and what
  they let go is `evicted`, stamped ahead of the set and told on. A jar
  refusing cookies drops every change.
- **An applied change is numbered for the file** as the jar's own is,
  when the file keeps it. Without it the receiver's next following of a
  file the sender had not yet written took the old value back: the
  sign-in case ((a'') below).
- `way_jar_told` forgets the removals every live link has heard, and
  keeps that stamp as `heard`. At
  `WAY_COOKIES_MAX` removals waiting, the oldest is forgotten, and the
  other window keeps that cookie until its own rules or the file let it
  go.

**The record's entries**: an op byte (0 a set, 1 a removal); the name and
value, the domain, the path, each a 16-bit length and its bytes; a flags
byte (1 host-only, 2 Secure, 4 HttpOnly); SameSite, a byte; the expiry
and the creation, 64-bit; all little-endian. A removal carries the name,
the domain, the path and a flags byte holding host-only alone, and
nothing else.

**The interleavings, traced before tell and apply were written**
(`tools/test_way_jar.inc`, `cookie_link_interleavings`):

- (a) one change numbered in both windows, each then saving, in both
  orders: the file and both jars end at the change.
- (a') numbered, with the sender's NEXT change still on its way when the
  receiver saves: the receiver writes the older value over the newer one
  the sender saved, the sender takes it back at its next following, and
  the receiver's next save puts the newer back. The coordinator ruled
  the order around a save (C4): a window tells every live link before it
  writes its file, whatever the pacing; it applies what its links told it
  before it writes; and a tell that cannot be queued (FULL) does not hold
  the save, since a file held behind a stalled window loses more on a
  crash than the race costs. (a'+) drives the two jars in that order and
  both ends hold the newer value whichever saves first; (a') stays as the
  record of the case the order leaves, the DEBTS row "A cookie changed
  twice within a second". The cure if a page ever needs it is a held
  mark and a saved-through stamp (C6), not built.
- (a'') unnumbered: the receiver's next navigation follows a file the
  sender has not written and takes the old value back. That is the
  sign-in, so an applied change is numbered.
- (b) `cookies = session` emptying the file as one of two windows leaves
  is what any two windows do today, linked or not; a sentence in the same
  DEBTS row, no cure.

**The pacing, and the case it leaves.** WO.4b tells a link at the first
page's turn 250 ms past its last tell, and at once ahead of NAVIGATE,
MESSAGE, CLOSING, SEVER and a save. So a window that navigates ITSELF within a quarter second of a
change the other window made, with no record between them, makes its first
request without that change; its next request has it. No page found needs
more, and there is no DEBTS row for it.

**The opener policy** (`opener_policy.c`, `way/opener_policy.h`).

- The header is read as RFC 9651 § 4.2 reads an item: one token, case
  significant, its parameters parsed and ignored, every bare item's
  grammar checked (integers, decimals, strings, tokens, byte sequences,
  booleans, Dates and Display Strings). A value that is not one of the
  four, two lines (one value joined by ", ", no item), a line too long to
  read, or a response from an address that is not potentially trustworthy
  is `unsafe-none`. A Date parameter is RFC 9651's and Firefox 161 takes
  it; Chrome 159 refuses the value (RFC 8941's items had no Dates). yonder
  takes it. The NAME `localhost` is not trustworthy in os64
  (DIVERGENCES.md, the browser's script requests), so a policy served from
  `http://localhost` is `unsafe-none`, where both browsers honour it.
- `way_coop_hear` keeps one head's lines as they arrive (`way_open` sees
  each header and keeps no block), `way_coop_of_heard` answers from them.
  `way_open` sets `way_head_t.opener_policy` from the final head, or from
  the redirect's own head when the load stops at that hop; a head made any
  other way holds `unsafe-none`. HTML also judges each redirect followed,
  and yonder does not (DEBTS.md).
- `way_coop_initial` gives a new window's first document its creator's
  top's policy when the creator is same-origin with that top, else
  `unsafe-none`. `way_coop_switch` is HTML § 7.1.3.2's check, the popup
  variant for a window still on its initial `about:blank` and the ordinary
  one ("not matching") after.
- **`noopener-allow-popups` is honoured** as HTML and Chrome 159 do.
  Firefox 161 reads it as `unsafe-none`: of the 64 captured cases (each
  read from both windows, 128 readings) it keeps the link in 12 (24
  readings) where Chrome and HTML cut it (DIVERGENCES.md).

**The capture** (the rig stays in the kit): an opener of each policy
opened a popup to a page of each policy, on its own origin and another,
directly and through a page with no policy. The 64 rows are data in
`tools/test_opener_policy_capture.inc`, with the browsers' versions.
Chrome's answers equal `way_coop_switch`'s in all 64, Firefox's in all 64
with `noopener-allow-popups` read as `unsafe-none`.

**Proof.** `tools/test_way_host.sh` (the jar's links among libway's
cases, with the four cases of the PR's first review: a set and its
eviction cut into two tells, an applied set at a limit with an expired
cookie held, an unheard replacement expiring before its tell, a set
expired on the way relayed to a third window), 729 checks;
`tools/test_opener_policy_host.sh 3000`, 6,288
checks; `tools/test_way_fetch_host.sh`, 223 checks, among them the head's
policy over a live loopback server, a redirect stopped and followed. Two
mutant harnesses, `tools/test_opener_policy_mutants.py` (58) and
`tools/test_way_jar_link_mutants.py` (68): each break's text is found
once and each builds under `-Werror`; neither has been run, by the
coordinator's ruling (the slice adds no threaded code). Each harness's
docstring names the breaks no test could tell.

## WO.4b, as built (2026-12-12, Opus)

yonder wires WO.4a: linked windows tell each other their jar's changes,
an opened window's first load waits for its opener's cookies, and a
top-level head whose opener policy switches cuts the window's links.

**owl** (`owl.h`). A JAR record (type 2) carries a bits byte and the
changes as `way_jar_tell` wrote them, which owl never reads inside;
`OWL_JAR_END` marks the record that completes an opener's first tell.
HELLO's `OWL_HELLO_JAR` says that tell follows the start. SEVER's why
gains `OWL_SEVER_POLICY`. The start's NAVIGATE carries `opener_policy`,
0 for none or the way_coop_t of the new window's first, blank document
plus one; a later NAVIGATE carrying one breaks the link
(`LINKS_RULE_POLICY`).

**links** (`links.h` § THE JAR'S CHANGES GO AHEAD, `links_jar_t`).

- The face hands the table its jar as `links_env_t.jar`. The first link
  watches it (`way_jar_watch`, refused while cookies are off, `whole`
  when the window keeps no file: no file, or `cookies = session`), and
  each link keeps a cursor, the stamp it has been told through.
- A link is told at the page's turn at most once in `LINKS_TELL_MS`
  (250 ms), and at once ahead of a POST, a NAVIGATE, and each record that
  ends a side's writing (CLOSE, CLOSING, SEVER, the end of a leaving
  window). A JAR is held to the send bound as a POST is: when one does not
  fit, the cursor stays after the last JAR queued, so nothing is skipped,
  and the POST or NAVIGATE behind it answers FULL. The JAR ahead of a
  record that ends the writing is queued whatever the queue holds, as
  that record is.
- When the opener tells the link its jar (the watch is refused while
  cookies are off), HELLO's JAR bit is set, whether or not the jar has
  anything stamped yet, and the link's first JAR after the start's records
  is a tell from stamp 0, ended by a JAR marked END (an empty one when
  nothing was left). A cookie set between the open and the start's write
  goes in that tell; a jar with nothing costs one empty END and a turn of
  the window's hold.
- The reader thread checks a JAR's changes whole as it takes the record
  (`changes`, libway's pure `way_jar_tell_changes`); a JAR that breaks the
  format breaks the link (`LINKS_RULE_JAR`, counted `refused`). The page's
  turn applies it, ahead of any MESSAGE behind it. A change applied from
  one link is told on to the others and not back: the jar marks it with
  the link's slot number, and a tell leaves out that number's changes.
  The opener's first tell to a window leaves out nothing, since a slot
  reused while the jar stays watched would otherwise skip what its last
  occupant brought (a session cookie a sign-in set), and the new window
  has told nothing yet; a change of the window's own echoed in a first
  tell that goes in pieces applies there as `same`.
- `links_policy_sever` tells each link still delivering what it has not
  heard, then severs it with `OWL_SEVER_POLICY`. A link closing at this
  side's CLOSE is severed too, so the window's last messages do not reach
  the new document; it writes no SEVER (its CLOSE is its last record, the
  jar told ahead of it), and it is counted in `severed by policy` like the
  rest. `links_tell_all` tells every link whatever
  the pace says, and answers how many links the jar is told over.
- `links_hold`: an opened window whose HELLO set the JAR bit holds its
  first NAVIGATE until the parent link's END is applied, the link ends, or
  `LINKS_JAR_MS` (2 s) pass from the start, each answered once and counted
  (`hold_end`, `hold_ended`, `hold_late`). A NAVIGATE from the parent link
  applied while it waits (`window.open(url)`, then `w.location` when a
  fetch answers) supersedes the held one, which never began, as a later
  navigation cancels an earlier one: the answer is `SUPERSEDED`, counted
  `hold_superseded`, and it wins over an END applied in the same turn. A
  navigation the window begins itself while it waits supersedes it the
  same way, told by `links_hold_supersede`. `links_wake_us` offers the
  deadline and a paced tell's, so the window sleeps no longer.

**Which thread runs the new code.** The reader thread runs one new thing:
the JAR case of its record check, which calls `way_jar_tell_changes` on
the record's own bytes (a pure function of its arguments). The watch, the
tells, the applies, the hold, the sever and the record all run on the
page's thread, and no jar call is made with a link's lock held.

**yonder.**

- The jar adapter (`kLinksJar`) passes the window's jar to the links; its
  clock is the wall's seconds, read at a watch and at each JAR applied.
  `WAY_JAR_CHANGE_MAX <= LINKS_JAR_CAP` is asserted, so a cursor never
  stalls behind a change too long to tell.
- **The order around a save** (`cookies_turn`; WO.4a's (a'+)): the pass
  applies what its links brought in `windows_turn`, early in the pass;
  then, when the cookie file's write is due, `links_tell_all` tells every
  link what it has not heard, and only then is the file written. A tell
  the queue has no room for does not hold the write. At the end,
  `windows_leave`'s last tells precede the last write.
- **Clear cookies** is told to the linked windows (each cookie that went,
  as a removal), and the status line says "Cleared this window's cookies
  and its linked windows': N gone."
- **The hold**: `windows_start` sets the first document's opener policy
  from the start's NAVIGATE, makes the links, and holds the NAVIGATE when
  `links_hold` says it waits; `windows_turn` performs it at the hold's
  end, and drops it when the answer is `SUPERSEDED`: the opener's own
  NAVIGATE was made in that turn's `links_turn`, or the window began a
  top-level navigation itself (an address typed, a favourite, a reload).
  A top-level navigation that loads a document passes `trip_send` or, for
  a file, `open_local`, and each tells `links_hold_supersede`; the held start's
  own trip begins after the hold is answered, so it supersedes nothing.
  The loop turns, paints and takes input meanwhile.
- **The opener policy** is checked once per top-level head, in
  `coop_commit`, as the head is taken (stream_turn) and at `open_local`'s
  head, which decides nothing (a file sends no policy). The new window's
  first policy is `way_coop_initial` of this window's, asked with the
  open (0 under `noopener`).
- **The record**: each link's `jar told <changes>/<records>, heard
  <changes>/<records>, same, refused, dropped`; the window's `policy
  switches` and `severed by policy`; a `windows jar` fact with the hold's
  endings (`end`, `link ended`, `late`, `superseded`) and `removals
  forgotten` (`way_jar_forgotten`: removals a jar let
  go untold at its limit or on no memory). Counts only: the host suites
  search every recorded line for the test cookies.

**The opener policy's lifecycle.** `s_coop` is the document on screen:
what the next head is checked against and what a window this one opens
starts from. The cut is decided when a head is taken; the document's
policy moves when the old document departs.

| state | event | what happens |
|---|---|---|
| a window starts | an ordinary start | `s_coop` = unsafe-none, opaque origin, initial blank |
| an opened window starts | the start's NAVIGATE read | `s_coop` = its `opener_policy` less one (unsafe-none for 0), the initiator's origin, initial blank (the popup variant of the check) |
| `s_coop` | a top-level head taken | `way_coop_switch` against `s_coop`. A switch, at once: every link told then severed (`OWL_SEVER_POLICY`), `policy switches` counted, whatever the body does after (the window's name was cleared here too until IFRAME F3.8 moved its clear to the departure, the next row). Either way the head's policy, its origin and not-blank wait on the stream (`g.stream.coop`, owed) |
| owed | the old page departs (`stream_parser`, where every navigation's page is first parsed: a fetched page, a text body, a picture's or sound's page, a file) | the owed policy becomes `s_coop`, and a head that switched clears the window's name (F3.8, yonder.c § The window's name) |
| owed | the load ends with no page (`stream_failed`, `stream_drop`, Stop) | dropped with the stream: `s_coop` is as it was, and a window opened after starts from it |
| owed | a second navigation before the departure | the new trip's stream starts with nothing owed, and its own head decides |
| a held start | END applied / the link ends / 2 s | the NAVIGATE is performed, counted by its ending |
| a held start | a NAVIGATE from the opener applied (with or without END in the same turn) | that NAVIGATE is made; the held one is dropped, counted `superseded` |
| a held start | the window begins a top-level navigation itself (`trip_send`, `open_local`) | that navigation goes on; the held one is dropped at the hold's end, counted `superseded` |
| no hold | HELLO without the JAR bit (cookies off), or no link | the NAVIGATE is performed at the start |

**Every way a top-level document is made, and the check.**

| way | where it commits | the check |
|---|---|---|
| a fetched page (HTML) | its head taken in stream_turn, the old page departing at once | at the head, with the head's policy |
| a text body | the same head; the parser at its third byte or at the end | at the head, not the parse |
| a picture or sound page | the same head | at the head, with that response's policy |
| an HTTP error status shown as a page | the same path | at the head |
| a load that fails | no page: the old page stays and the status line says why | none if no head came; a head that came was checked when taken (Chrome's rule) |
| a load answered 204 or 205 | no page: libway refuses the head (`way_open`, `no_content`), so the old page stays, its own status line back (IFRAME.md § No content) | none: no head reaches the window, so its policy neither severs nor clears the name (Chrome 159's `n_coop204`, `n_open_coop204`) |
| `about:blank` or `data:` at the top | refused by libfetch; no head, no page | none |
| `blob:` at the top | refused by name | none |
| `file:` | open_local's head, then the parser | at the head, unsafe-none with the file's opaque origin, deciding nothing |
| a history step with no fetch | same-document only (a fragment, `pushState`); a cross-document step is a trip | none, or at the trip's head |
| a reload, a form sent again | a trip | at the head |
| `document.open` | the same document | none |
| an opened window's start | its initial blank's policy from the start's NAVIGATE; its first load a trip | at that trip's head, the popup variant |
| an opened window that never navigates | stays the initial blank | none |
| a frame | never | the policy is the top level's alone |

Pages never come from the cache (way_open is uncached), so every fetched
top-level head carries its own policy lines.

**The case the pacing leaves.** A change waits at most 250 ms for its
tell, and goes at once ahead of a NAVIGATE, a MESSAGE, a CLOSING and a
SEVER. So a window that navigates ITSELF within a quarter second of a
change the other window made, with no record between them, makes its
first request without that change; its next request has it. No page found
needs more, and there is no DEBTS row for it.

**Trying it.** The pages need two origins and real cookies, so they come
from a server, not from file:. On the host, `tools/window_open_serve.py`
(add `--https` for the https pages below); in the guest, `/home/hosts` naming
`a.test`, `b.test` and `example.test` at 10.0.2.2, and `yonder.conf`
with `scripts = on`, `popups = allow` and `cookies = on`. Each page's
first window opens at its Open button (§ WO.5, as built; under `popups =
ask` the bar asks first, and the coop pages, which open eight at a time,
want `allow`). Then, in yonder:
`http://a.test:8741/login.html` (every line `pass`, and the server's
`/api sid=present js=present`), `login.html?p` (`p=new`),
`three.html` (`k3=present`), and `coop.html?opener=same-origin` on
`http://a.test:8741` (nothing cut). The https pages
(`https://example.test:8743/coop.html?opener=<policy>` runs the sixteen
cases and the server prints the tally, `&run=<name>` labelling it;
`&pair=same-origin` opens a
switched pair to look at, `&common` for the sign-in shape) need
`tls.conf` naming a store that holds the fixture root, which belongs only
in a test VM's own copy of `/home`.

**The acceptance in QEMU** (`tools/window_open_serve.py --https`, the guest's `/home` holding `hosts`,
a `tls.conf` naming a store of the public roots and the fixture root, and
`yonder.conf` with scripts, frames, popups and cookies on):

1. The sign-in: the server reads `/callback sets sid`, then `/api
   sid=present js=present`; the opener shows every line `pass`,
   `w.closed: true`, and takes typing after. The sign-in window's record
   reads `jar told 2/2`; neither the windows lines of any record, the
   kernel log nor the server's output holds a cookie's name with its
   value. The one place a value appears is a record's `cookies:` head
   fact, which keeps the cookies the page's first script reads, for a
   replay (`diag_cookies`). With the tell ahead of a POST
   taken out by hand, the page FAILs: `sid=present js=absent`, the
   response's cookie having crossed on the paced tell and the script's,
   set just before the post, arriving after the message. Put back and
   rebuilt.
2. The same-length replacement: `/api p=new`, and the window opened
   second held its first load until the opener's END (`first load held:
   end 1`).
3. The policy pairs: for each of the four opener policies, `matches
   Chrome 159: 16 of 16` (64 of 64), each severed popup's record reading
   `severed by policy 1` and its parent link `ended: severed`. A switched
   pair: both windows open, the popup answering Tab and the opener
   typing. The https
   hops' `Sec-Fetch-Site`, `-Mode`, `-Dest` and `-User`, and the referer's
   shape, match headless Chrome's on every request both made.
4. The common case: linked, the popup's message heard, `w.closed` false,
   then true when it closes.
5. Plain http: `matches nothing cut: 16 of 16` for two opener policies,
   `severed by policy 0`.
6. `cookies = off`: `/api sid=absent js=absent`, the message and the close
   as in step 1, both records `jar told 0/0, heard 0/0`, nothing held.
7. Three windows: `/api3 k3=present`; the middle window's records read
   `heard 1/1` from its child and `told 1/1` to its opener; what it told
   the child is one record, the start's tell of the two cookies it heard
   from its own opener, so nothing went back.
8. A window sent elsewhere while its first load is held
   (`http://a.test:8741/blank.html`: `open('')`, then `w.location` 50 ms
   later): the window lands `b.test /landed.html`, the opener reads `the
   window landed the second address: pass`, and the window's record reads
   `superseded 1`. With `?first` the window is opened at `b.test
   /first.html`, which the server never sees requested; the window lands
   the second address, `superseded 1`. An `open('')` start carries no
   address, so only `?first` shows the order the rule keeps.

No hold reached its 2 s deadline in any record of the run (33 ended by
END). After the review's changes, steps 1 and 2 were run again: every
line `pass`, `/api sid=present js=present`, then `/api p=new`, each
sign-in window's record `end 1` (an opener with nothing stamped now holds
its window for one empty END). Step 1 was run once more after the first
review round's fixes: every line `pass`, `/api sid=present js=present`,
the sign-in window `end 1, superseded 0` (its own start's trip begins
after the hold is answered, and supersedes nothing).

**Proof.** Host suites: libway 744, owl 41,138, opener policy 6,322 (3,000
fuzz rounds; 40,322 at the default 20,000), links 3,389, fetch job 811,
way_fetch 223, frame policy 453, scripts 26,129 with frames off and
54,362 with them on, each 0 failed.
The scripts suite's window cases cover the hold (the first script in the
opened window reads the opener's cookie), a held start superseded by the
opener's `w.location` and by an address typed in the window (the window
lands the second address, counted; each fails with the held start
performed anyway), a set then a post crossing, the
order around a save through yonder's own turns, Clear cookies told, the
policy's head and departure (a switch severs, clears the name and counts;
a load that fails after its head leaves `s_coop`, so a window opened
after starts from the old policy; a second navigation replaces what was
owed), and a record holding no cookie. The links suite holds a reused
slot told its last occupant's cookie, and a closing link the policy
severs, counted, with its queued MESSAGE never delivered. Mutants for
links grow to 126 and
for the jar's links to 73, each found once and built under `-Werror`, not
run.

## WO.6, as built (2026-12-12, Opus)

**What it is.** A `MessagePort` in the transfer list of a post to another
window, through the handle or on a port whose partner is in another
window, crosses the link as a LANE: a number both windows agree on. At
each end the lane is a FAR port, an ordinary `DPort` no script holds,
entangled with the visible port on its side (`userland/libdom/lanes.inc`
has the table; `message.c` the far port's post). What the visible port
posts reaches the far port, which packs it and hands it to the host as a
PORT record; a PORT that arrives is unpacked and queued at the far port's
partner, the page's port, by the door a local post uses. A port that has
arrived can be moved on to a frame of the window, or to another window
(a relay), as any port can.

**Lanes.** A lane is `count << 1 | role`: the count is the LINK's (yonder's
`links_lane`, one counter a link slot, so a lane never repeats on a link
across the runtimes a navigating page goes through), and the low bit is
the role of the window that gave it (0 the opener, 1 the opened window),
so the two sides never collide. A lane is never 0. At most
`OS64_DOM_LANES_MAX` (64) lanes a link are open in one runtime: a post that
would pass it is a DataCloneError with nothing reserved, and a receiver
over it (the two counts differ while a PORT_CLOSE is in flight) closes
that lane and lands the rest.

**The wire** (`OWL_VERSION` 2): a pack's transfer slot may be a port, flag
2 and its lane (clone_pack.c's header); `OWL_PORT` is a lane and a pack,
bounded as a MESSAGE is; `OWL_PORT_CLOSE` is a lane. The reader thread
holds both records to owl's size rules and a lane that is not 0, and
reads no pack. Whether a pack's lanes carry the sender's bit and are not
already live is checked on the page thread by the unpack; a pack that
breaks either breaks the link (`LINKS_RULE_LANE`), as a malformed record
does.

**The post** (both doors take these steps when the target is far):

| Step | What | A refusal | The transfer list after |
|---|---|---|---|
| convert, write, live | as a post in one window | as there | untouched |
| reserve | a lane asked of the host for each port in the transfer list (a port whose waiting messages carry ports was refused before this step); a far port made for each, RESERVED | over the bound DataCloneError, memory QuotaExceededError, a link not live nothing; every reservation dropped, nothing said on the link | untouched |
| pack | the message, and each waiting message as a PORT for its port's lane; one whose bytes made no record goes as one byte no unpack takes, so the other side queues the messageerror this side would have | as reserve | untouched |
| tell | one ask: the POST or PORT_POST, with the waiting messages behind it, queued all or nothing under the send bound | FULL QuotaExceededError (DIVERGENCES § Classic browser scripting), CLOSED nothing; reservations dropped | untouched |
| commit | each port shipped, its far port taking its partner; the waiting messages, sent, freed; SHIPPED | none | detached, shipped |

A port whose waiting messages carry ports is refused with DataCloneError
before anything is reserved (DEBTS.md), and a far port whose partner is
another far port (a relay) passes a message on and drops one that carries
a port, closing that port's lane; at FULL a relay drops and counts.

**The lifecycle of a lane:**

| State | Enters | Leaves |
|---|---|---|
| RESERVED | the post's reserve | the post taken: SHIPPED. Refused: dropped, nothing said |
| SHIPPED | the commit | either end disentangled: CLOSE_OWED |
| LANDING | the arriving record's unpack made the far port and a stand-in | the event made, the stand-in's partner moved to the event's port: LANDED. Either end disentangled: CLOSE_OWED |
| LANDED | above | either end disentangled: CLOSE_OWED |
| CLOSE_OWED | a store, never a host call, so a disentangle inside a collection is safe | the host's settle at its turn tells the PORT_CLOSE: ended; a settle that cannot enter the provider (the document departed, the cluster poisoned or recovering) leaves it owed for the drain or a later settle |

Any state ends without a word when a PORT_CLOSE arrives or the link ends.
An end is disentangled by `close()`, a record freed unread giving its
port up, the port's document going (a top's drain, a frame's departure:
a departed binding is never reused, so its lanes end then and not with
the cluster), or the runtime retiring, which tells every close it owes
before it goes. A port the document had shipped and not yet landed is
not its own any more: a frame that sends an arrived port to its parent
and departs before the parent's task leaves that lane open, and a PORT
arriving meanwhile is read by the binding the host passed and kept on
the port's own list, as a local post to a port in flight is. A record no
runtime unpacked (no document, the target origin, nothing listening, a
messageerror) has its lanes closed back by the host from a scan of the
pack's slots that needs no engine (`os64_dom_pack_lanes`); a close back
that no memory can hold breaks the link (`LINKS_RULE_NO_MEMORY`), since
no runtime owes a lane it never opened and nothing would tell it again.

**The strong hold.** The table holds each lane's far port, so a port
whose `onmessage` was set on a local variable lives while the lane does:
held by nothing but its far partner, the pair would be collected and the
other window's replies lost, which is exactly the sign-in's shape. Other
browsers keep such a port too while its other end can post to it, so it
is no debt; `OS64_DOM_LANES_MAX` bounds what a page can pin this way
until its document goes.

**yonder.** A PORT is offered to the page on screen's top binding, then
to the stream's page's (whose scripts run during its parse and can post
through `opener` before it is shown); lanes are unique on a link, so one
of them holds it. The env's `port` may answer that a record waits (the
engine busy): links keeps it and the records behind it, and asks again
10 ms later (`LINKS_LATER_MS`, a deadline the page's wait meets), never
at a bell, since what makes the engine answer so may last.
At each turn yonder settles the closes owed, retrying one refused for
memory every 100 ms rather than every pass. A window with no link table
reads nothing new. The record's line for each link gains `lanes N live,
N opened, N closed; port records out N, in N; for no lane N; dropped full
N; asked later N` (opened: lanes this side gave; closed: PORT_CLOSEs sent
and taken; asked later: each time the page answered that a record waits,
so a stuck one shows as a count that climbs).

**Another version.** HELLO's version is `OWL_VERSION`: 2 when the ports
came, 4 when NAVIGATE gained a referrer policy (ORIGIN.md § 11a), 5 since
it carries a form's POST (§ WO.5, as built). A window started by an opener
of another version (an older yonder still running after an install)
answers with its own HELLO and says on its status line that it was
opened by another version of yonder, and to restart yonder; the opener,
if it is this version or later, counts `another version` on its record's
`windows:` line and says the same on its own status line. An older opener
breaks the link with its own rule `version`. An older window started by
this opener reads a HELLO it does not speak and writes nothing back, so
the opener sees end-of-file and counts nothing.

**Trying it.** The fixture server (`tools/window_open_serve.py`, on
127.0.0.1) serves `http://a.test:8741/login-port.html?way=1` (the opener
hands the sign-in window a port, the completion comes back on it) and
`?way=2` (the window hands the opener a port, the opener answers on it,
the completion comes back on it). After the page's Open button (§ WO.5,
as built) each prints eight lines, `the completion came on the port:
pass` and `the request carried both cookies: pass` among them, or `FAIL:
no completion on the port within 30 s`. `/tests/pages/window-open.html` from `file:` sends its child a
port and takes one back: `window.open: 7 of 7`. Restart yonder after
installing this: a yonder already running is the previous version.

**Proof.** QEMU (headless, the fixture on 127.0.0.1): `?way=1` and
`?way=2` each eight lines with `/api sid=present js=present` on the
server; the WO.4b sign-in (`login.html`) as before; `window-open.html`
`7 of 7`, its records mirroring each other (the opener `lanes 0 live, 1
opened, 2 closed; port records out 1, in 2`, the child `1 opened, 2
closed; out 2, in 1`). With the PORT record not sent the page stopped at
`a port went to the window` and the server saw no `/api`; put back and
rebuilt, `?way=1` passed again, and on the final image (with a frame's
departure ending its lanes) `?way=2` and `window-open.html` again. Host suites: owl 76,643, links 3,496,
the clone pack probe 201,522 (203,481 sanitized), the window.open probe
1,139 (6,597 sanitized), and the DOM suite in full, 703,502 checks
(1,199,748 sanitized), each 0 failed. The window.open probe covers the post both ways, waiting
messages behind a shipped port, a port inside a port's message, every
refusal leaving the list as it was, the bound, the stream page standing
in as a third runtime, a relay, a link ended with lanes live, a drained
window's closes, a drain whose first port is finalized with the next
(held only by its far partner, holding the next by an expando), a frame
holding arrived ports and its departure closing them, a port the frame
ships to its parent before departing hearing a PORT that arrived in
between, a waiting message with no record crossing as a
messageerror, a close owed when the document departs kept for the drain,
and every allocation failed in turn; its fake link holds owl's pack
bound, as yonder's links do. The links suite holds a PORT answered LATER
to its deadline, with no bell, and breaks a link with
`LINKS_RULE_NO_MEMORY` when the page answers that a close back was lost. Mutants written and checked to apply once
and build under `-Werror`, not run: owl 93, links 156, clone pack 78,
window.open 82.

## WO.5, as built (2026-12-12, Opus)

**What it is.** Admission in full (§ 4): `popups = ask`, the default; the
question bar; Settings' windows row; the status lines; and the doors that
reach it besides `window.open`: a link or a form aimed at `_blank` or at
a window's name.
No kernel, ABI or libos64 change. owl carries a form's POST (below), which
is `OWL_VERSION` 5.

**Admission** is `links_open`, read from what `windows_ask` gathers the
moment a document asks (yonder.c): the setting, the asking context and its
cluster, the document's address and origin, the referrer (none for
`noreferrer`), the person's activation (`pressed`, or the host's transient
activation), whether the top document has been used (`touched`, its sticky
activation) and whether it was told No (`said_no`), and whether any
question is up or owed. In order:

| Step | Refused with | Counted | The status line |
|---|---|---|---|
| a `javascript:` address | null | `refused_javascript` | — |
| the name of an open child link this document finds (A name, below) | the found window, navigated | `found` | — |
| that window, whose link has no room for the address | null | `refused_full` | "The window that link names is too busy to take it; nothing was sent." |
| `off` | null | `refused_popups` | "A page asked to open a window; Settings has windows off." |
| 8 processes live, an asked slot counting as one | null | `refused_limit` | "A page asked for more windows than eight; the ninth was refused." |
| a name over 255 bytes | null | `refused_name` | "... by a name over 255 bytes; it was refused." |
| not pressed, the top document told No, no transient activation | null | `refused_after_no` | "A window this page asked for was refused after a No; press its button to be asked again." |
| not pressed, asked (`ask`, or `allow` on a page nobody has used), and a question up | null | `refused_busy` | "A page asked for a window while a question was up; it was refused." |
| not asked | a handle (linked) or null (unlinked); the window starts | `opened`, `unlinked` | — |
| asked | a handle at once (linked) or null (unlinked); the bar asks | `asked` | — |

An open that is asked, or that starts a window, consumes the asking
host's transient activation (`windows_ask`), so one press asks one
question and a second open in the same handler is a page asking on its
own.

**The doors** (each reaches `windows_ask`; `pressed` is never asked):

| Door | Where | `pressed` | Linked |
|---|---|---|---|
| `window.open` | `windows_open`, the seam | no | unless `noopener` / `noreferrer` |
| a link aimed at a window (its `target`, else `<base target>`: `_blank`, or a name no frame has), the person's press or Enter | `windows_aimed`, by way of `frame_followed` | yes | `_blank`: `rel=opener` without `noopener` / `noreferrer`, on a page with scripts. A name: unless `noopener` / `noreferrer`, scripts or none |
| the same link, a script's `click()` (`user_activated` false) | the same | no | the same |
| a form aimed at a window (the submitter's `formtarget`, else the form's `target`, else `<base target>`; Enter takes the form's first submitting control's) sent by the person | the same | yes | as a link |
| the same form, a script's `submit()` or `requestSubmit()` | the same | no | as a link |
| any of the four in a frame (IFRAME.md § As built, F.10.3) | the same | the person's, yes; a script's, no | as a link, when the frame has a context or can be given one |

Where a link or a form goes is decided once, as it acts (`aimed_page`,
followed.inc): the document of a Page, or a window. A window is asked for
in that task, so two links clicked in one task ask twice, and the page's
own `location` beside one still goes. A POST with more to send than the
record to a window holds is sent in the document it is in (A form's POST,
below), a `javascript:` address runs there
(DIVERGENCES.md), and an address a window could not load (`mailto:`, a
`blob:` of this window's) is that document's to follow or refuse
(`window_loads`). A `target` naming a frame of the page is followed in that
frame (IFRAME.md § As built, F.10.3); with `frames` off no frame is looked
for, so no name can be known to be nobody's, and one is followed in place.
Under `popups = off` a link or a form aimed at `_blank`, or at a name
with no open window, is followed in the document it is in, counted `aimed
at a window, read in place`. `<base target>` is libpage's
`os64_page_base_target`, read from the first `base` with a `target` as
the model is built, in the walk that finds the base URL.

**A name** (`find_named`, links.c). A link or a form finds an open window
of that name when its document's origin is the one the window was opened
for, and either that origin is not opaque or its context is the one that
opened it. A document sandboxed without navigation finds only what its own
context opened, and so does `window.open`, whose handle would otherwise be
on a window whose messages come to another document (DEBTS.md). A link or
a form that finds one sends it the address; a person's press raises it
too, or nothing would be seen to happen, and a script's does not.
`noopener` finds a window as other browsers do, and the one it opens is
not found again.

| What | Becomes of the ask |
|---|---|
| the name's window is open | navigated, whatever `popups` says |
| its question is still up, or owed, and a script asks | the question's address changes, and Yes opens that one |
| the same, and the person presses | the press is the Yes: the window starts at the press's address (`window_question_pressed`) |
| it was closed, or the question answered No | asked for again, as a new window |
| `off`, and none open | in place, counted |
| refused (a sandbox without popups, the limit, a name over 255 bytes, after a No, another question up, no memory, no room to send the found window the address) | nothing is followed, never in place, and the status line says why |
| the frame that opened it is removed | the window stays, unlinked, and its name is not found |

**A form's POST** (`links_sent_t`, links.h; `windows_request`, yonder.c).
The window makes the request, so what it needs goes to it in the NAVIGATE:
the address, the form's `Content-Type` and its body, and, as with any
NAVIGATE, the address and policy its Referer is made of and the initiator,
whose site `Sec-Fetch-Site` is judged against and whose origin the `Origin`
line names (ORIGIN.md § 11).
From then on it is that window's page: a Reload asks and sends the form
again, and Back to it asks for its address, by the rules every page has.

- **The bound.** A body of 32 KiB and a type of 255 bytes, since a start
  is written whole into an empty pipe of 64 KiB before there is a window to
  read it. A window that is already open is held to the same bound, so
  whether a form fits does not depend on what is open. A form over it goes
  in the document it is in, which is what the person asked for but for the
  place, and the status line says: "That form is too large to send to
  another window; its answer opened here." (`form_fits_window`,
  followed.inc; counted with `aimed at a window, read in place`). A
  sandbox that refuses the window refuses such a form too: nothing is sent.
- **The question.** A form that leaves an encrypted page for an address
  that is not is asked about first, as it is in place: in the new window,
  whose request it is. The window reads that from the address its Referer
  is made of, whether or not the policy lets one go, and a `noreferrer`
  form or a document of an opaque origin sends the window none, so the
  NAVIGATE carries a bit that says it (`OWL_NAVIGATE_DOWNGRADE`). Either is
  enough: a record with the bit clear silences nothing the address shows.
  The bit travels in the record alone and is sent to no server.
- **A form that hides its page** (`rel=noreferrer`) sends no Referer and
  `Origin: null`, as in Chrome 159. The NAVIGATE says so in its referrer
  policy, which is then no-referrer (ORIGIN.md § 11a): an empty Referer
  alone does not, since a document with no address to name still names its
  origin. The window's Reload keeps the policy. One over the bound hides its
  page where it is sent in place: the size of a form does not change who is
  told. One kept in place by `popups = off` is a form sent in place, whose
  `rel` counts for nothing, and names its page.
- **Whose act it is.** `Sec-Fetch-User: ?1` goes when the asker had the
  person's activation as it asked, for a form, a link and a script's
  address alike, and the window's Reload says it again. A form that starts
  a window with an opener says none, as in Chrome 159, where a link that
  starts one does say it. A GET's record does not say which of the two
  asked, so a GET form says it there too (DIVERGENCES.md). A page such an
  act sends the window on from did not leave by itself, and Back in that
  window returns to it.
- **What is written down.** The window's side of it adds the body to no
  record: not the page record's, not the status line, not a log line. The
  network record, a setting of its own that is off until it is turned on,
  keeps the start of any request's body it is shown, this one's too.

| Held in | From | Freed |
|---|---|---|
| the form's own request | the submission | when the window has been asked, whatever it answered |
| the slot's start (ASKING), with no writer yet | the ask | a second ask of the name takes its place whole, body and all; Yes writes it to the pipe; a No, a withdrawal, the asker's end or the window's leaving frees it |
| the send queue's node | a NAVIGATE to an open window | written, or the link ends |
| the reader's payload, and `s_start` | the window's reading | with the record, and with the window |
| the window's request, then its page's (`Page.sent`) | `windows_request` | with the page, as any form's reply keeps what a Reload sends |

A window is filed under the page (no context) or under the frame's context
that asked for it, which is where its messages and its `opener` go
(`windows_filed`). A frame that can be given no context, on a page with
scripts off, opens an unlinked one each time (DEBTS.md).

**The question's lifecycle** (yonder.c § the bar; the slot's own states
are § 6's ASKING row):

| State | Enters | The bar | `w.closed` | Leaves |
|---|---|---|---|---|
| OWED | asked by a page not yet on screen (`window_question_ask`) | down | false | the page shown: UP (`window_question_raise`). A press that finds its name: Yes. The page dropped, or an UP state's withdrawals: gone, withdrawn |
| UP | asked by the page on screen, or OWED raised | "*origin* wants to open a window at *host*. Open it?" (`admit_words`) | false | Yes (the button, or the person's press of a link or a form of that name): the window starts, the bar down. No (the button, or Esc): the slot freed, `w.closed` true, the top document marked (`yonder_scripts_say_no`). Withdrawn, the slot freed and nothing marked: the asking context ends, `w.close()`, the page navigates away, a worker's or a request's question takes the bar, Settings turns windows off, the policy severs, the window leaves |
| gone | above | down | true, unless Yes started it | — |

The bar is a row of the window and freezes nothing: the page runs, its
timers fire, and its handle reads not closed until the answer. The mark
is the top document's, so a navigation clears it, and a press asks again
on a marked page.

**The setting.** `popups = allow | ask | off` in `yonder.conf`, read at
start; a value that is none of them, or a file that cannot be read, is
`ask`, and the status line says so. Settings' row is two switches, "Let
pages open windows" and "Ask before each one" (the second means nothing
while the first is off), saved to `yonder.conf` with the other rows and
applied to the window Settings is open in (DEBTS.md). Turned off with a
question up, the question is withdrawn and the status line says so.

**The record.** The page record's `windows:` line names the setting, and
a `questions:` line follows: `asked N: yes N, no N, withdrawn N; refused:
off N, a question up N, after a No N, the limit N; aimed at a window,
read in place N`.

**What a page that never asks pays.** Nothing at a turn: the table is
still made at the first open. Following a link reads it whole, its address,
its `rel` and where it is aimed, into one allocation
(`os64_page_link_ask`): when the click's listeners have run, for a
script's `click()` and, with the Modern Web switch on, a person's; at the
follow otherwise, where a link its own listener took out is not found.
`rel=noreferrer` counts for a link followed here too: its request carries
no Referer, and is still the page's own. A form's `rel` counts for a
window alone, and for a form too large for one, as in Chrome 159, which
sends the Referer of a `rel=noreferrer` form that names no window. A
form's send reads its submitter's `formtarget` and its own `target` the
same way.

**Trying it.** `/tests/pages/window-ask.html` from `file:`, with
`scripts = on` in `yonder.conf`. Its seven doors, each a button or a
link: A `window.open` at a press (under `ask`, the bar asks and the page
reads its handle not closed; Yes opens the window, which says hello); B
`window.open` six seconds after a press (asked under `ask`, refused after
a No); C a link aimed at `_blank` (never asked; its window has no
opener); D the same with `rel=opener` (its window says hello); E a script
clicking C (asked under `ask`); F eight opens at one press (under `allow`
with no other window open all eight open, and C is then refused as a
ninth); G a
page that asks as it loads (asked under `ask` and `allow`; Back withdraws
the question). Its "What to see" says what each setting does to each
door. The forms are the window-open fixture's (a `file:` page sends no
form): `http://a.test:8741/forms.html` (a GET aimed at `_blank`, a
`formtarget`, a script's `requestSubmit`, a POST, and a link to
`/based.html`, whose `<base target="_blank">` aims its links at new
windows). The fixture's other pages open their first window at an Open
button. `/tests/pages/form-window.html`, served by `tools/pages_serve.py`,
is a POST aimed at a window, step by step.

**Proof.** QEMU (headless, the fixture on 127.0.0.1), each setting booted
on its own: under `ask`, A asked with its handle not closed, Yes opened
the window and its hello was heard; C opened unasked with no opener; D
said hello; E asked, Esc's No; B after the No refused with its status
line; G asked at load, Back withdrew it; the forms 1 and 2 opened
unasked, 3 asked and Yes opened it, 4 was sent in place (a POST carried
to its window came later), 5's link opened
a window; `login.html`'s Open, then Yes, passed every line with the
server's `/api sid=present js=present`. Under `allow`, A and E opened
unasked; F, with A's window still open, opened seven and refused the
eighth; C was refused as a ninth, and G's page with them (the record:
`opened 8`, `unlinked 1`, `the limit 3`, `asked 0`); booted again, G
asked at load, and a press on No answered it; `login.html`'s Open passed every
line unasked. Under `off`, A was refused with its status line and C was
followed in place; `window-open.html` under `ask`, asked as "A page
wants to open a window" (a `file:` page's origin is opaque), then Yes:
`7 of 7`. Each Yes and No was a press on the bar's button (QMP's relative
mouse, then a button down and up), each Esc a key. Host suites: links
3,607 (44 s, its cases for every admission step, each answer, every way
a question is withdrawn, an asked unlinked window, the limit counting
asked slots, a post made while asked arriving after Yes); admit 52 (the
doors and the words, under ASan and UBSan); libpage 254,983 (19 s, the
base target among them); the scripts suite in full, 26,174 checks with
frames off and 54,413 on (6 min 20 s), and its window cases alone, 387
and 410 (51 s), which drive the question end to end over forked windows:
under `ask` a handle at once and nothing started before Yes, a second ask
refused while the bar is up, Yes starting the window; No, the after-No
refusal and its status line, a press asking again, the page going
withdrawing it, the record's `questions:` line; an untouched page asked
under `allow`; a script's `click()` on a `_blank` link asked and the
person's press not; and with frames on, the asking frame's removal
withdrawing its question. Mutants written and checked to apply once and
build under `-Werror`, not run: links 185 (29 of them new), admit 32.
