# WINDOW_OPEN.md — a page opens a window: a second yonder and a pipe

*Modern Web arc. Design by Fable, 2026-12-11, at `integration-1211`
710267ed9. A design, not an as-built record: each slice adds its own
"As built" section when it lands. It replaces IFRAME.md's decision 9 and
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
party's own sign-in pages and ends by calling
`window.opener.postMessage(result, origin)`. yonder has no `window.open`,
so the page stops at a TypeError.

That is the whole of what this pattern needs, and it is what this design
builds: **open, closed, close, focus, a message each way, and a
navigation each way.** The library never touches the other window's
document.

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
  and each side's state. A link belongs to a yonder PROCESS (its window),
  not to a page: it outlives every navigation on both sides, as a
  browsing context does.
- **Parent link / child link**: the opened yonder has one parent link; any
  yonder has up to 8 child links. A window can be both.
- **Handle**: the JavaScript object that stands for the window at the other
  end. `window.open` returns one; `window.opener` is one; a `message`
  event's `source` is one.
- **Mirror**: what a side last heard of the other: whether it is closed,
  and the address of its document. Reads are answered from the mirror, so
  no read ever waits on the pipe.

## 4. The setting

`popups = allow | ask | off` in `yonder.conf`, and a row in Settings.
The default is **ask**.

| Setting | `window.open` from a page |
|---|---|
| `off` | returns `null`. The status line says the page tried to open a window, and the record counts it. |
| `ask` | returns a handle at once; the question bar asks "This page wants to open a window at *host*. Open it?". **Yes** starts the window. **No**, or the page leaving, closes the link: the page sees a window its person closed. |
| `allow` | starts the window at once, **when the person has pressed a key or a button on this page** (the host's sticky activation, `yonder_scripts_activated`, which a page's frames share). A page nobody has touched is asked about, as under `ask`: that is the window an advertisement opens. |

Returning the handle before the answer is what a pipe buys. Other
browsers' blocked `open` returns `null`, and the person allows the window
and presses the page's button again. Here the page waits on a window that
is, as far as it can tell, slow to arrive.

Bounds, under every setting: 8 child links a window; one question at a
time (an `open` while a question is up returns `null` and is counted);
and an `open` that names an open child link's name navigates that window
instead of making another (§ 6).

`noopener` (in the features, or `rel=noopener`, or a link's
`target=_blank`, which implies it) asks for a window with no link: under
`allow` and `ask` it is `context_open`, today's new window, and `open`
returns `null` as the standard says. A `target=_blank` link opening a new
window is new behaviour (it replaces the page today), and it is the
person's own press, so it is not asked about.

## 5. The pipe

`os64_pipe` twice, and `os64_spawn_redirected("/bin/yonder", argv, down[0],
up[1], -1, 0)`: the child reads the opener's records on slot 0 and writes
its own on slot 1. Its arguments are `--opened --name=<name>
--size=<w>x<h> <address>`. The opener closes its copies of the child's
ends at once (io.h: mandatory), so each pipe has one writer and one
reader, and **the end of a process is an end-of-file at the other**: that
is how a side learns the other is gone, with no heartbeat.

A yonder started with `--opened` writes nothing else to slot 1 (the
builder audits every print in the program; diagnostics that went to slot 1
go to slot 2), and takes its first record's magic as proof that slot 0 is
a link. Started by hand at a terminal, the magic does not come, and it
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
| HELLO | both, first | version | the link is up |
| STATE | both | the document's address | sent at HELLO and at every commit: the mirror's address |
| MESSAGE | both | sender's origin, target origin, a packed clone | `postMessage` |
| NAVIGATE | both | an address, replace or not | `w.location = ...`, `opener.location = ...` |
| FOCUS | both | none | `focus()` |
| CLOSE | opener to opened | none | `w.close()` |
| CLOSING | opened to opener | none | the opened window is closing (its script, its person, or CLOSE) |

A bad magic, an unknown type, a length over the bound or a payload that
does not parse **breaks the link**: both pipes are closed, the mirror says
closed, the record says which rule broke. Nothing is skipped or resynced:
the two ends are the same build of the same program, so a bad record is a
bug, and a link that limps on would hide it.

The framing (build a record, take records off a byte stream that arrives
in pieces) is a pure core, `apps/yonder/owl.c`, with no yonder headers:
host-tested beside a model under ASan, every split point of every record,
and a mutant harness.

**Threads.** The page's thread never waits on a pipe. Each link has a
reader thread that blocks in `os64_read`, completes records, puts them on
a locked queue and rings the window (`os64_gui_event_ring`); the page's
loop takes them as tasks. Writes go to a bounded queue (16 MiB a link) that
a writer thread drains; a `postMessage` that would overflow it throws
`DataCloneError` and the record counts it. The reader ends at end-of-file.
A child that does not end within 3 s of CLOSE is killed by its process ID,
which is what gives the opener's reader its end-of-file; a side never
abandons a thread blocked in a read.

## 6. The lifecycle

**A child link, at the opener:**

| State | Enters | `w.closed` | A `postMessage` to it | Leaves |
|---|---|---|---|---|
| ASKING | `open` under `ask`, or untouched page under `allow` | false | queued in the link | Yes: STARTING. No, or the page navigates or the window closes: CLOSED |
| STARTING | the spawn succeeded | false | queued in the link | HELLO: OPEN. End-of-file or 10 s with no HELLO: CLOSED |
| OPEN | HELLO | false | written | CLOSING, end-of-file or a broken link: CLOSED |
| CLOSED | above; a spawn that failed | true | dropped, as to any closed window | the slot is free once no page's handle names it |

A handle names a link by slot and generation, so a handle a page kept to a
link long gone reads `closed` and reaches nothing. A slot is not reused
while the page that made its link is still the window's page.

**The parent link, at the opened window:** OPEN from its HELLO; ORPHANED
at end-of-file or a broken link, when `window.opener` becomes `null` (the
standard's answer for an opener whose browsing context is gone).

**Across a navigation.** The link stays. The opened window's
`window.opener` is a handle again in each new document, which is how a
sign-in that crosses four pages still answers the page that opened it. The
opener's new page has no variable holding its handles, and gets one back
by name: `window.open("", "a_name")` returns a handle to the open child
link of that name without navigating it, when the asking page's origin is
the origin that opened it.

**A message's journey.** `w.postMessage(value, targetOrigin, transfer)`:
the value is cloned as any `postMessage` clones it (a failure throws
there, in the caller); a transfer list holding a `MessagePort` throws
`DataCloneError` (§ 9); the clone is packed (§ 7); the sender's jar is
written if it has changed (§ 8); the record is queued. At the other end
the loop's task reads the jar if it has changed on disk, compares the
target origin with the origin of the window's document NOW (not when it
was sent: a window that navigated in between must not get another
origin's message), and, when it matches, fires `message` on the top
document's window with `origin` the sender's, `source` the handle and
`data` the unpacked clone. A mismatch drops it and the record counts it
with both origins: this is the line that says why a sign-in went nowhere.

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
binding. What its keys answer:

| Key | Answer |
|---|---|
| `closed` | the mirror |
| `close()` | the host's `close` for a child link; for the parent link nothing (a window does not close its opener) |
| `focus()` | the host's `focus`; `blur()` nothing |
| `postMessage()` | § 6 |
| `location` | a guarded Location: setting it, or its `href`, and `replace()`, are the host's `navigate`. Reading `href` and its parts answers from the mirror WHEN the mirror's origin is the reader's, and throws SecurityError otherwise |
| `window`, `self`, `frames`, `top`, `parent` | the handle |
| `length` | 0 |
| `opener` | on a child's handle, the reader's own window; on the parent's, `null` |

The mirror's `location` is the one same-origin kindness: a page that polls
`w.location.href` in a `try` until its own origin comes back, to read a
result out of the address, works. It reads a value one record old at most.

**The seam** (dom.h; the builder's design state settles the spelling):
`options.window_open(opaque, address, name, features) → link or 0`;
`options.window_link(opaque, link, verb, ...)` for post, close, focus and
navigate; `os64_dom_window_arrived(dom, link, origin, bytes, length)` for
a MESSAGE; `os64_dom_window_mirror(dom, link, closed, address)`;
`os64_dom_window_opener(dom, link)` at a document's birth. libdom keeps no
link's state but the mirror the host gave it; the host owns the table.

**Also:** `window.open(address, "_self" | "_parent" | "_top")` is a
navigation of that context, which exists, and returns its proxy.
`window.close()` ends a window that `--opened` started, and stays nothing
for any other. `document.open(address, name, features)` with three
arguments is `window.open` (DEBTS.md's row for it is paid). A nested
frame's read of `top.opener` answers the top document's handle.

## 8. What yonder gains

- **The link table and its threads** (§§ 5, 6), in a file of its own
  (`apps/yonder/links.c`), which knows pipes, threads and records and no
  page.
- **The opened role**: `--opened`, `--name`, `--size` (clamped to the
  screen, at least 200 by 150); an ordinary window with its ordinary
  toolbar and address field, since a person signing in must be able to
  read where they are.
- **Cookies cross before the news of them.** Two yonders share one jar
  file, written at most once a second and read before a navigation. A
  sign-in sets a cookie in the opened window and posts "done"; the opener's
  next request must carry it. So: a side with an open link writes its jar,
  if changed, before it sends MESSAGE or CLOSING, and a side that takes
  either reads the jar first if the file has changed. It costs a write
  only when a cookie changed.
- **The setting, the question, the status lines** (§ 4), and
  `target=_blank`.
- **The record.** Each side's page record gains a `windows:` block: each
  link's name, state, the mirror's address, records and bytes each way,
  messages delivered, and messages dropped with both origins. Read it
  first when a sign-in goes nowhere.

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
- Features other than the size, and `noopener`.
- `window.opener = null` and other writes to `opener`: an own property, as
  today.

## 10. Slices

No kernel, ABI or libos64 change is expected; the builder's design state
for WO.3 says so or says what is missing (`os64_gui_window_focus` for a
window whose program does not hold the focus is the one to check).

| Slice | What | Proof |
|---|---|---|
| **WO.1** | libdom: `d_clone_pack`, `d_clone_unpack` | host: round trips of every kind the clone takes, across two runtimes; a corpus of broken packs under ASan; every allocation failed; mutants |
| **WO.2** | libdom: `window.open`, the handle, `opener`, the seam, `close()`, the three-argument `document.open` | host: two bindings in two runtimes joined by a test host that carries the seam's calls as bytes; every key of the handle and every refusal; the lifecycle table row by row; mutants |
| **WO.3** | yonder: `owl.c`, `links.c`, the opened role, cookies, the record | host: the framing core; the scripts host with a loopback link. QEMU: `tools/pages/window-open.html` and the page it opens, from `file:` and from `tools/pages_serve.py` at two origins, both windows' shots read |
| **WO.4** | yonder: the setting, the question bar, Settings, the status lines, `target=_blank`, `noopener` | QEMU: each setting, Yes and No, an untouched page under `allow`, a ninth window |

Each slice goes to Codex. Each brings its own mutant harness, run once
when its review is clean. WO.1 and WO.2 may be read together.

## 11. Text this changes

IFRAME.md decision 9 and ruling 2; WINDOW_DOCUMENT.md's line that
`window.open` returns `null`; DEBTS.md's rows "Frames are behind a
switch... and there is no `window.open` either way" and "`open()` with
three arguments opens nothing"; WORKERS.md § The packed clone (built, and
where); `browsing.c`'s and `window_proxy.inc`'s comments that there is no
script-created window or opener relation; `context_open`'s comment;
MODERN_WEB.md's excluded list if it names `window.open`.
