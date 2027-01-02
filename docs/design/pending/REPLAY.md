# REPLAY.md — the kept page, its record, and what a replay is

*Written by Fable on 2026-10-22, after five Codex rounds and five cold
reads of PR #326 found fifty-odd ways the corpus gate could say "clean"
about something it had not seen, each round the same kind as the last:
a reader with no grammar, a replay with no stated inputs, a process with
state between pages. Chris's ruling: stop and design it. This document is
the contract the code is held to from here; MODERN_WEB.md § Slice 0b, as
built records what was built against it, and the briefs' rule "a tool
that is a gate gets its format designed before it is built" is this
document's lesson, written into MODERN_WEB_BRIEFS.md.*

## What this settles

1. **A record is a text in one grammar, and there is one grammar.** Every
   line of a page record, a replay record and a kept index matches exactly
   one production below or the file is not a record. The grammar lives in
   `tools/yonder_record_grammar.txt` as vectors (`<kind or REFUSED> TAB
   <line>`, and for the rules no single line can break, a whole record:
   `record:read` or `record:REFUSED <why>` TAB its lines joined by `¶`),
   and the Python reader and the C reader each run every vector and must
   agree (a `replay:` record vector is the Python reader's alone, the one
   reader of a replay's record); a reader that classifies a line the vectors do not
   cover is extended by adding the vector first. Reconciliation (counts
   adding up) never rescues a line the grammar refuses. Both readers
   refuse the same records and lines; which rule a reader NAMES for one
   that breaks more than one is that reader's order (the Python reader
   holds a record to its `end` before reading its lines, the C reader
   stops at its first bad line), so a vector states a reason only where
   every reader that runs it gives that reason, and a vector that states
   one breaks that rule alone. The reader bounds a record by its grammar
   and takes the rest as yonder's (a value within a production that
   yonder never writes, such as a script time past its setting's range,
   a head string past the buffer it was written from, or a `.txt` under
   a name no claim makes): the row "The reader bounds a record by its
   grammar and nothing else" in the tree's DECLINED.md says why.
2. **A replay has a stated input list, and takes every input from the
   record or the kept files, never from the harness, except the three
   it says it fakes.** The list is § 3. A kept record missing a required
   input is unjudged, never defaulted.
3. **Three invariants, each enforced by structure, each with a mutant
   that proves the structure:** (I) only a page replayed to a verdict is
   judged, and its state is in a record that is whole or absent; (II)
   nothing is written under a name the record did not claim, and no
   record is paired with files that are not its own; (III) no state
   crosses from one page's replay to another's, because they share no
   process.
4. **A check without a mutant is not a check.** Every refusal and every
   requirement in this document has a case in the suite AND a hand mutant
   that removes the check and must fail that case; the mutant lists are
   part of the suite, not a reviewer's afterthought, and there are two:
   `tools/test_yonder_replay_mutants.py` holds the readers', the
   runner's and the diff's, and those of yonder's writing rules that
   reach the replay (the claim's proof by its nonce, the inputs on the
   record, the window-change marks), and
   `tools/test_yonder_diag_mutants.py` holds the rest of yonder's own
   (the page file, the badge, a placeholder that is not whole). Five
   cold reads found cases that passed with their fix deleted; this is
   why.
5. **Older kept pages stay readable.** A format moves only by adding; a
   reader names the version it read and the defaults it took for what
   that version lacks, in the replay record, so a diff never compares a
   page against a different understanding of itself.

## 1. The three files of a kept page

Under the diagnostics directory, for a page claimed as `<host>-<nnnn>`:

| file | written by | when | holds |
|---|---|---|---|
| `<name>.txt` | yonder, through the claim | claimed at load start (the placeholder), replaced whole at arrival and at departure | the page record (§ 2) |
| `<name>.html` | yonder, through the claim | once the parser has had every byte, written whole by the lane | the bytes the parser was fed, after transfer decoding, before character decoding |
| `<name>.d/index` and `<name>.d/<n>.{js,css,...}` | yonder, through the claim | each product in the order it reached the window, written by the lane; the index rewritten whole after the files it names, once for all the lane wrote together | the sub-resources the page fetched, as the window received them (§ 4) |
| `<name>.net/index.txt` and `<name>.net/<nnnn>.txt` | yonder, through the claim, with `diagnostics_network` on | made at the first message kept; a message's file rewritten whole while it changes, and once more when it ends or the page leaves; the index after them | each message the page's requests sent and what came back (YONDER_DIAGNOSTICS.md § The network record). No replay reads it |

The claim (`yonder_diag_claim`) is the only way any of these names is
written: `<name>.txt` is created exclusively (os64's `"x"` open) holding
`verdict: unwritten <nonce>`, and `.html`, `.d` and `.net` must not exist
by that name, with `keep_pages` and `diagnostics_network` on or off (a
`.net` folder there when its first message comes is another's: `mkdir`
refuses it, and the record keeps no messages); a name that cannot be claimed is
passed over, and a placeholder not known to be whole on disk (no
memory for it, a write or close that failed) is no claim, since its
name is not known to be this claim's: the file is removed, or, when the
unlink cannot remove it, left as a file no reader takes for a page (a
placeholder, or less than one), and the name is passed over. After 64
names nothing is written.
The nonce is a random
64-bit value of the claim's (`/dev/random`; where that cannot be read,
the clock, the sequence and the record's address mixed), in sixteen hex
digits, and every record the claim writes carries it too, as the plain
fact `claim: <nonce>`. The write of the record proves the claimed file is
still ITS OWN before renaming over it: it re-reads the file and replaces
it only when the nonce there is its own. A file gone, or one another
yonder claimed after it went (another nonce), means the name is someone
else's now: nothing is written, and that is said once, as a failed write
is.

## 2. The record

A record is lines separated by `\n`, bytes are UTF-8, and NO line
contains a `\r`, a NUL, or any byte below 0x20 other than the `\t` the
escape never leaves (a control byte in a value is spelled `\xHH`), and
no field decodes to a NUL (`\x00`: a string would end at it) or to bytes
that are not UTF-8 (`\xFF`: a value must decode to UTF-8 as well as be
written in it). A record that breaks that anywhere is not a record. The
lines:

```
record      := address (verdict | state verdict?) (head | plain | token | replay)* end?
                                       (in any order after the second line: yonder writes its tokens first)
address     := "address: " text
verdict     := "verdict: clean" | "verdict: unwritten" (" " nonce)?
             | "verdict: " count1 " MISSING" | "verdict: " count1 " FAILED"
             | "verdict: " count1 " MISSING, " count1 " FAILED"
state       := "REPLAY state: verdict"
             | "REPLAY state: " ("incomplete" | "unfinished" | "unjudged") " " text
head        := head-key ": " head-value     (the head set below)
plain       := key ": " value               (any other key)
token       := "MISSING " kind " " name " (" count ")"
             | "FAILED " what ": " message " (" count ")"
replay      := "REPLAY incomplete " text | "REPLAY unfinished " text
             | "REPLAY unjudged: " text
             | "REPLAY inputs stated:" (" " statable "=" value)+   (each key once; a space in
                                                                     a value spelled \x20)
             | "REPLAY inputs defaulted:" (" " defaulted)+     (each name once)
             | "REPLAY kept: assumed whole (version 1)"
             | "REPLAY budget: " count " s"
             | "REPLAY not reproduced:" (" " known-kind)+       (each kind once)
end         := "end"
count       := "0" | [1-9][0-9]{0,9}      (no leading zero, at most UINT32_MAX)
count1      := [1-9][0-9]{0,9}            (a verdict names no token it has no line of)
clock       := "0" | [1-9][0-9]{0,15}     (epoch milliseconds, at most 2^53-1)
statable    := "zoom" | "appearance" | "motion" | "animate" | "modern" | "scripts"
             | "script-seconds" | "laid-out-at" | "agent" | "tz"
defaulted   := "cookies" | "clock"
nonce       := [0-9a-f]{16}
known-kind  := "font-fetch" | "image" | "picture-fetch"
```

THE HEAD SET is what both readers parse a value of; any other key is a
plain fact, its value any text:

| key | value |
|---|---|
| `status` | count, then optionally ` ` and the reason |
| `body` | `html` \| `text` \| `image` |
| `encrypted` | `yes` \| `no` |
| `scripts`, `modern`, `animate` | `on` \| `off` |
| `appearance` | `light` \| `dark` |
| `motion` | `full` \| `reduce` |
| `kept` | `whole` \| `not whole: ` text |
| `bytes`, `kept lines`, `zoom`, `script seconds` | count |
| `laid out at` | count [`x` count] ` px` [` in ` count ` ms`] |
| `clock` | clock |
| `agent`, `tz` | text, not empty |
| `final address`, `content-type`, `charset`, `TLS`, `cookies` | text, maybe empty |

yonder writes them in a room of their own (28 lines, counted apart from
the 512 the plain lines may take), except `bytes`, which it writes in
the plain room: a record that ran out of plain room may lose it, and says
it lost lines. The room holds two plain facts as well, so that no number
of plain lines can push them out: `frames`, and `network`, which a
record keeping messages carries (`<n> messages kept in <name>.net, <n>
not kept; it holds what was sent and answered: cookies, session keys and
whatever was typed into a form`); both readers take them as plain.

- The SECOND line is the verdict for a page record and the state for a
  replay record; nothing else may stand there.
- `name`, `what` and `message` are non-empty; the separators (` `, `: `,
  ` (`) are required, not inferred; `kind` is one word.
- **`end` is required** of a replay record (`REPLAY state:`) and of a
  kept page's record of version 2 (§ 3) that carries `kept lines:` or
  `kept:`; any other may lack it (the census records written before it
  existed, and the kept pages of version 1). Nothing may follow
  `end`, and nothing yonder writes can render as that line alone.
- **Escapes.** A value is written through one escape and read through one
  unescape, both ONE PASS LEFT TO RIGHT in both readers: `\\` for a
  backslash, `\xHH` for a byte that may not appear raw, `%25` for a `%`
  that a reader would otherwise take for part of a token's spelling
  (`M%49SSING`, `F%41ILED`), and the two token spellings decoded as the
  words they stand for. The readers' decoders are held equal by vectors
  with every escape in every position. What a field decodes to must be
  UTF-8 with no NUL, as the file itself must be: every decoded value is
  an input to some reader, and an escape spells a byte that may not stand
  raw, never one that is no part of a character.
- **Numbers.** One bounded-decimal parser per reader: ASCII digits only,
  no sign, no leading zero past a lone `0`, at most ten digits, at most
  UINT32_MAX (a clock: sixteen digits, at most 2^53-1), nothing trailing.
  Everything numeric (counts, `bytes`, `kept lines`, `zoom`, the clock,
  the index's numbers and version, the runner's own `--seconds`, and the
  sequence in a record's name once its zero padding is passed over) goes
  through it.
- **A line a reader parses one value from stands at most once.** The
  address, the verdict or state, `end`, each key of the head set, and
  each `REPLAY` line other than `incomplete`/`unfinished`/`unjudged`
  (`inputs stated`, `inputs defaulted`, `kept: assumed whole`, `budget`,
  `not reproduced`) appears once or not at all, and so does an index's
  version line (§ 4); a second occurrence is not a record, or not an
  index, and the reader names it (``a second `kept:` ``). Tokens
  (`MISSING`/`FAILED`) and plain facts may repeat, and so may `REPLAY
  unjudged:`, which yonder writes once for lost lines and once for a
  setting changed during the load, both on one record. A second
  `address:`, a second verdict, a second `kept:` after `kept: whole`, a
  line past `end`, a line the grammar does not know: not a record. Whole
  records are vectors too (`record:` and `replay:` in the vector file).

## 3. The replay's inputs

A replay reads a page in the window it was read in. Every input has one
source; "the harness" is a source only where this table says so, and
the rows that say so are the whole of what a replay fakes.

| input | source | head fact | required |
|---|---|---|---|
| the page's bytes | `<name>.html` | `bytes: N` must equal the file's length, which is all that binds them to the record (below) | yes |
| that the page was kept whole | record | `kept: whole` (a record without `kept:` is not a kept page) | yes (v1: assumed when unsaid, named) |
| the address, final address | record | `address:`, `final address:` the response's, after its redirects, taken at the head; what the page's own scripts later do to its address (`pushState`) is not it | yes |
| the head: status, content type, charset, encrypted, body kind | record | `status:`, `content-type:`, `charset:`, `encrypted:`, `body:` (local pages: `body:` only) | yes |
| TLS | record | `TLS:` read into the head and written back on the replay's record; nothing else on the page reads it | when said |
| the sub-resources | `.d/index` and files | `kept lines: N` must equal the index's lines, and each line names its job (§ 4), which is all that binds them to the record (below) | yes (v1: when said) |
| the window's size | record | `laid out at: WxH px` (claim; rewritten at arrival with the layout time) | yes (v1: stated when unsaid, named) |
| the modern switch | record | `modern:` | yes (v1: stated when unsaid, named) |
| scripts, their budget | record | `scripts:`, `script seconds:` | yes (v1: stated when unsaid, named) |
| zoom, appearance, motion, animations | record | `zoom:`, `appearance:`, `motion:`, `animate:` | yes (v1: stated when unsaid, named) |
| the user agent | record | `agent:` | yes (v2; v1: stated, named) |
| the script-visible cookies | record | `cookies:` the jar's `document.cookie` string at the head: for the final address and its transport, after the head's own redirects and Set-Cookie (every hop's is heard before the head is posted; trailers are dropped), before the page is fed a byte, HttpOnly excluded; the replay's jar hands it back unchanged | yes (v2; v1: the harness's, named) |
| the clock | record | `clock:` epoch milliseconds at claim | yes (v2; v1: the harness's, named) |
| the zone | record | `tz:` the zone in force at claim | yes (v2; v1: stated, named) |
| the clock while the page runs | the harness | — | stated: `Date` reads the record's clock, frozen; it does not move while the page runs |
| the window's time | the harness | — | stated: an idle turn moves the window's milliseconds a 10 ms tick; they are yonder's one clock (`yonder_now_us`), which `performance.now()`, the navigation's timing and the animations read, so those stand still within a turn; the microsecond clock that times the work (`os64_micros`) moves 1 ms each time it is read; and the replay ends at a 60 s virtual budget (`--seconds`), which every judged replay record states (`REPLAY budget: <seconds> s`) and the diff compares |
| the window's frames | the harness | — | stated: a turn that finds frame work due (`frame_work_due`) opens a frame of the display at the window's time, and the turn closes it. Of that work the replay's turn runs the animation frame's callbacks, the Web Animations step and the pointer's re-hit (inside `script_turn`); never the CSS layouts and ticks or the resize step, which it does not call. It never paints, but it ends each turn as the window ends one after its paint (`motion_painted`), so a page that asks for the next frame from a frame's callback gets it. A frame is answered no sooner than 16 ms of the window's clock after the last, and that clock moves in 10 ms ticks, so frames asked for one after another are answered 20 ms apart. A frame the page's scripts asked for (the animation frame's callbacks, the Web Animations step, a frame's own steps) keeps the replay going while it waits, so a page whose scripts ask for every next frame runs until the budget is spent; the CSS motion and the resize step, which the replay does not run, keep nothing going |
| the fetch's end | the harness | — | stated: a page from the network is posted whole before the first turn, with a verdict of OK always; the record keeps what the parser was fed, not how the fetch ended |
| when products arrive | the harness | — | stated: each script or sheet job is answered at the top of the next turn, in the kept order, never between the chunks of the page's own parse |
| a page's dedicated workers | the harness | — | stated: they run on threads of their own (WORKERS.md), reading the window's millisecond clock and a microsecond clock of their own, and never move the window's. No turn is taken while one runs, nor any stage of one that could take what a worker sent (the parse, the waiting page, the page's scripts, the bodies): before each the harness waits, in the host's time and reading no clock, until every worker is at rest or waits on the window (a request for it to take, a synchronous request's or an import's answer only it can give; `yonder_workers_state`). A turn that leaves the page's scripts nothing to run moves the clock a tick; one that leaves them a task (a worker's answer to what the turn sent it) is followed by another at the same time. So a worker's answer is taken at the same time however soon its thread ran, and what two workers send at once is taken in the order their threads were made: a queued task's number (MODERN_WEB.md, "The order of the queued tasks") goes by the replay's turns, and in a turn the page's own come first, then each worker's. A replay therefore cannot show which of two threads queued first within a turn, so an order that turns on it is the live hosts' to prove (`tools/test_yonder_workers_host.c` `case_order`, `tools/test_yonder_workers_page.inc` `workers_order_case`). Two things still follow the host: a worker that answers a port's message while the turn's take is under way may be heard in that take or the next, and one the page posts to and then terminates may or may not have answered first. A page whose record turns on either can come to two records. A worker's own timer is run when the clock passes it but does not keep the replay going: a page with nothing else to wait for ends before it. A worker still running after 30 s of the host's time ends the replay UNFINISHED, `a worker never came to rest`: a wait only the host's time could end has no place in a record two runs compare. Not reproduced, and booked: a worker waiting on a synchronous request or an import polls its deadlines every 50 ms of the host's time, each poll a read of its own clock, so a wait that long moves that clock by the host's time, and a deadline that passes lets it run on while the clock moves. A synchronous request is refused within a turn; an import the corpus never kept is never answered, and makes the page incomplete already |
| a script's requests | the harness | — | stated: an asynchronous request (`fetch()`, an asynchronous `XMLHttpRequest`), the page's or a worker's, is never answered. A synchronous `XMLHttpRequest`, the page's or a worker's, is refused at once with a network error (the harness's network has no answer for it, `FAILED request: ... (synchronous)`), because nothing else in a replay can end it: the requester waits on the answer, and a worker would wait out its script budget, which only the host's time decides |
| the request | the harness | — | stated: a page that was the reply to a POST is fed back as a GET's |
| the cookie jar | the harness | — | stated: read-only, and it holds the record's string and nothing more; what the page sets with `document.cookie=`, a `Set-Cookie` from any fetch the page makes after the head (one its first script waits for included), a cookie the page still on screen set, and an expiry are not seen in a replay, so a script that read the jar after any of those where the page was kept reads the head's string here |
| the script heap | the harness | — | stated: yonder's default (`YONDER_SCRIPT_MEMORY_MB_DEFAULT`); a record does not say which `script_memory_mb` its page ran with (DEBTS.md), so a page kept under another heap replays under the default |
| the heap a script reads (`performance.memory`) | the harness | — | not reproduced: the readings are the replaying process's own heap, so a page that draws them, or acts on them, comes to a record of its own in each process. The self-test keeps no such page (`tools/pages/performance-memory.html` is left out) |
| the document's ceilings | the harness | — | stated: yonder's default (`YONDER_PAGE_MEMORY_MB_DEFAULT`, cut by `yonder_page_memory_split`); a record does not say which `page_memory_mb` its page ran with (DEBTS.md), so a page kept under another budget replays under the default |
| the text face | the harness | — | stated: bitmap face, so measurements differ from the P5's |
| pictures and fonts | not fetched | — | stated: their fetch-decided outcomes are not reproduced (§ 5) |
| modules | not fetched | — | stated: a module's fetch, like an asynchronous request a script makes, is not answered; its kept `module` line is read and not served (§ 4) |
| the screen | the harness | — | stated: `screen`, and the device-width, device-height and device-aspect-ratio media features, answer libdom's default, 1024 × 768, not the display the page was kept on |
| page storage | the harness | — | stated: `localStorage` and `sessionStorage` start empty and live in memory for the replay alone; no profile folder is read or written |
| the system's randomness | the harness | — | stated: `crypto.getRandomValues` and `crypto.randomUUID` read a fixed sequence from a fixed seed, begun afresh for each page (each replays in a process of its own), not the bytes the page was given where it was kept |
| how the page was reached | the harness | — | stated: by its address, always (`performance.navigation.type` 0, the navigation entry's `navigate`), whether it was kept on a reload, Back or a link |
| the redirects followed | the harness | — | stated: `redirectCount` is 0; the record keeps no count |
| the session history | the harness | — | stated: every page arrives as a new way in a window with no history: `history.length` 1, `history.state` null, no scroll restored, whether it was kept on a reload, Back, Forward or a link, and whatever entries were around it |
| the window's frame | the harness | — | stated: `outerWidth` and `outerHeight` answer the root's bounds as the harness lays them out around the record's view, not the frame the page was kept in; the replay never sets yonder's frame size (`g.frame_w`, `g.frame_h`), and the record does not keep it |

**A kept file is bound to its record by what the record says of it, and
nothing else** (version 2; version 1 by what it says, § 3's versions
and § 4): the page's bytes by their length, the index by its line
count, and each product by its index line alone (number, kind, address,
job identity), with no size at all. The corpus is the person's own,
written by one yonder under the claim's exclusive open and copied whole,
so a file under the right name, of the right length where a length is
said, is that page's. Bytes of the same length swapped under a record
would replay as the page, and a stale product of ANY length under a
number this page's index uses would replay as the page's (a copy
interrupted inside `.d/`; on the machine that kept it, the claim's rule
that `.d` must not exist yet is what rules that out). Binding them by
content (a digest in both readers) is declined, and the row "Kept bytes
bound to their record by length" in the tree's DECLINED.md says why and
what would reopen it.

**Privacy, said plainly:** a kept page already holds the bytes of a
logged-in page; with `cookies:` it also holds the tokens the page could
read. A kept corpus is exactly as private as the browsing was, and
`keep_pages` is a setting the person turns on knowing that. The record
never holds an HttpOnly cookie, which no script could read either.

**The window changed during a load**: yonder compares, at every write of
the record, the agent, scripts on or off, the modern switch, the zoom,
appearance, motion, animations and the script budget with what the claim
wrote, and, at arrival, the view the page was laid out in with the
claim's. One that differs gives the record `REPLAY unjudged: settings
changed during the load` and the page is not replayable; a replay cannot
be two windows. A view that moves AFTER the page arrived is not compared:
it also moves when yonder's own bars come and go (a replay of a bing.com
page shrank its view 40 px that way), which a replay of the page
reproduces, and the record cannot tell that from a person resizing the
window. The clock is what it was at the claim and the cookies what the
jar held at the head, by definition, and neither is compared; what the
jar held after the head is no input at all (the jar's row above).

**Versions.** The index's first line carries its format, `# yonder kept
index <v>`; a record is of version 2 when it says any input version 2
added (`agent:`, `cookies:`, `clock:`, `tz:`), and of version 1 when it
says none, and a record and its index of different versions are damage. A reader accepts every
version it knows. **Version 1** is a record without `agent`, `cookies`,
`clock` and `tz`, with or without `end`, and an index of six fields, no
job identity. A REPLAY TAKES NO INPUT SILENTLY FROM THE HARNESS, and for
version 1 that means:

- The head facts the version 1 builds wrote stay REQUIRED: `status`,
  `content-type`, `charset`, `encrypted`, `body`, `final address`,
  `bytes`. Those builds wrote `content-type` and `charset` only when the
  server named one, so in a version 1 record their absence is that
  format's spelling of empty, and reads as empty.
- The WINDOW's inputs (`zoom`, `appearance`, `motion`, `animate`,
  `modern`, `scripts`, `script seconds`, the view's `laid out at` with
  width and height) and the agent and the zone, when its record does not
  say them, are STATED BY THE PERSON running the replay, never guessed:
  `--window zoom=1000,appearance=dark,...,laid-out-at=WxH,agent=...,tz=...`
  (an item ends at a comma a known key and `=` follow, so an agent string
  may hold commas). The replay record names each it took, with its value:
  `REPLAY inputs stated: zoom=1000 ...`. One the record does not say and
  the flag does not state leaves the page UNJUDGED, named ("its record
  does not say its `zoom` and --window does not state it"). A `laid out
  at` of a width alone (the census-era form) says no view.
- The cookies and the clock, which nobody can state for a page recorded
  before them, are the harness's, named: `REPLAY inputs defaulted:
  cookies clock`.
- KEPT: a record that says `kept:` is a kept page; `kept: not whole`
  refuses it. A version 1 record that says no `kept:` (the 2026-10-21
  corpus predates it) is kept when its `.html` is beside it, ASSUMED
  WHOLE: its `bytes:` must equal the file's length and its `kept lines`,
  when it says one, the index's lines, and the replay record says
  `REPLAY kept: assumed whole (version 1)`.
- Its jobs are matched by kind and address in kept order.

The diff compares two records of a page only when both were run with the
same statement and took the same defaults, so both sides of a measurement
run with the same `--window`. **Version 2** is strict: `--window` states
nothing for it. A version the reader does not know is damage. An index
with no first line, or a first line that is not the version line, is
damage.

## 4. The index

```
index    := version (comment | line)*
version  := "# yonder kept index " count
comment  := "#" text      -- never beginning "# yonder kept index ": a line
                           -- spelled so is the version line or damage, so a
                           -- second version line is never read as a comment
line     := count TAB kind TAB fields
fields   := (script | sheet)   -- v2: address TAB came|failed TAB final TAB label TAB identity
                               -- v1: the same without identity
          | module             -- v2 only: address TAB came|failed TAB final TAB label TAB identity,
                               -- the identity the page's module map's token
```

A `module` line is read and never served: a module's fetch is the page's
own request, which a replay does not answer (§ 3), so the line answers no
job and is never "never asked for". It is there for the census, which
reads a page's sources from its folder; a module page's replay waits on
its import and is UNFINISHED, as it was before modules were kept.

Lines are numbered 1..N in order, each once; a number repeated, skipped
or out of order is damage. A line of a kind the reader does not know is
damage, so the slice that keeps a new kind (slice 2's `fetch`, for one)
teaches both readers that kind in the same change. Fields hold
no raw control byte and decode to no NUL; the C reader never re-splits a field with a
NUL-terminated routine. A job is matched to a line by kind, address and
identity (v1: kind and address, in kept order); each line answers one
job; a job with no line left is `REPLAY incomplete`; a line no job took
is `REPLAY incomplete never asked for`.

A style preload's fetch is a `sheet` line, its identity the preload's
place in its page's table of preloads marked as a preload's, with the top
bit of the 32-bit number set (2147483648 and up; a stylesheet's is its
place in its own table, below that), so a preload and a stylesheet for one
address at the same place in their two tables are two jobs and not one
(`yonder_diag_sheet_identity`, diag.h, which the keeper and the replay
both call). It is kept as a sheet's is: `came` only
when its response was CSS. The stylesheet that consumes the preload is
fed those bytes and fetches nothing, so it has no line of its own; one
whose preload's bytes were not retained fetches, and is kept as any sheet.
A preload whose fetch succeeded with a response that was not CSS is kept
`failed`, since the line has no field for "fetched, not CSS", so its
replay answers it as a fetch that failed and the element's `load` becomes
`error` (§ 8).

A dedicated worker's script is a `script` line too (WORKERS.md), its
identity the low 32 bits of the worker's token, `(serial << 4) | 15`
(31, 47, ...), which carries no mark of its own: a page script at that
place in its page's table, fetching the same address, would be one job
with it. Both then carry that address's bytes, so the replay answers
either alike; the preload's top bit is the precedent if it ever
matters.

## 5. What a replay reproduces, and what it judges

Reproduced and compared: every `MISSING` and `FAILED` kind except those
decided by a fetch the replay does not perform: `image` (a fetched
picture's format), `picture-fetch`, `font-fetch`. A replay record names
them on `REPLAY not reproduced:` and a reader refuses any other word
there. `MISSING picture-scheme`, `FAILED picture` for a refused or
never-asked address, and `MISSING font` are decided without a fetch and
are compared. A sheet that failed where the page was kept fails in its
replay too, so its `FAILED sheet` line is compared, by its address: the
index keeps no reason, and the line's is `it failed where the page was
kept`. A line the page's input produced on the machine that kept
it (a click handler's `FAILED`, an event's `MISSING`) is not reproduced,
since a replay dispatches no input; the diff compares two replays of one
corpus with each other and never a kept record with its replay, so both
sides lack those lines alike.

The page's state, decided in ONE function from the run itself (never by
reading the record back): UNJUDGED (anything in § 2-4 refused; the kept
record lost lines, or says settings changed during the load; its window
asked for a window, or was opened by one; a harness
check failed; the window's own record lost lines; the write faulted; the
child died) outranks UNFINISHED (no
verdict reached: never arrived, busy for ever, a job out at the budget)
outranks INCOMPLETE (an index line unmatched either way, a navigation the
page started) outranks VERDICT. Only VERDICT pages are judged clean or
compared; the tally counts VERDICT records and a census record's kept
lines whatever it lost, and names a placeholder as damage.

**A replay is one window alone.** It is opened by no window, opens none
and answers no question, and the `popups` setting that decided what a
page's ask came to is none of its inputs. So a kept record whose
`windows` block (WINDOW_OPEN.md § 8) says the window was opened by
another (`windows: opened by ...`) is UNJUDGED "it is a window another
opened, and a replay is one window alone"; one whose block counts any
window asked for, whatever came of it (opened, found, unlinked, a
question asked, an ask refused, one read in place), is UNJUDGED
"its window asked for a window, and a replay is one window alone"; and
one whose block lacks one of those counts is UNJUDGED as not counting
what its window asked for. None is compared or counted clean. A block
that counts nothing is judged as a record with no block is: its lines
are plain facts, which a replay does not state and nothing compares,
since the diff compares replays and never a kept record with its
replay. The block counts since the window first asked, so every later
page of a window that asked reads as asking too, and is unjudged with
it.

## 6. One process per page

The runner forks a child per kept page. The child: replays, writes the
record through the door (temp, fsync, rename; the temporary opened
`O_CREAT|O_EXCL|O_NOFOLLOW`), `_exit`s with a status from a table the
header states (the state, with flags for clean, leaked and defaulted;
none in the sanitizers' range, none below 64). The parent: holds no fake state, starts no thread before the
fork, resets `SIGCHLD` to default at start, waits with `waitpid` retried
on `EINTR` only, enforces a wall-clock limit per child (10 minutes; past
it the child is killed and the page is UNJUDGED "timed out"), REMOVES the
child's temporary (`<name>.txt.<pid>.new`) if the child left one, reads
the child's record, and trusts the record's state line and the exit
status only when they agree: a child that died, exited outside the
table, exited without a record, or whose record disagrees with its exit,
gets a record the parent writes: `REPLAY state: unjudged the replay died:
<signal or status>`. A production run replays nothing in the parent; the
self-test keeps its fixtures in a child too, so children start clean.

The OUT-DIR: a whole run writes into one that holds no records, and is
refused otherwise; OUT-DIR must not be KEPT-DIR, compared by device and
inode so a bind mount is the same directory; one that cannot be listed
refuses the run; and `--only` (a partial run) removes a page's old record
before its child starts, so a record that cannot be written now leaves
none rather than the old one, and one it cannot remove refuses the run.

## 7. The proof

- The grammar vectors, run by both readers, including every refusal in
  this document and every one the five rounds named (leading zeros,
  signs, Unicode digits, NUL, CR anywhere, an empty index, a second
  address, an escape in every position).
- The real records: the 1,601 census records read as VERDICT; the 601
  records kept on 2026-10-21/22 read as version 1, and every kept page
  among them replays with what was stated and defaulted named, or is
  unjudged by a rule above (MODERN_WEB.md § Slice 0b, as built, has the
  count and the statement it was run with).
- The runner self-test: one page per rule in § 2-6, each with the cut or
  the damage that ONLY that rule can catch (a case that another rule
  catches first proves nothing). Every fixture it keeps must replay to
  its own record and complete, except one that went elsewhere by itself
  where it was kept: the debt below books its replay as going only as far
  as going, so it must stop at that navigation, to where the page went,
  and be incomplete for nothing else, and the self-test counts it apart.
  Each page that started a worker is replayed once more with every thread
  that waited for a ring slow to go on after it, and must come to the
  same record.
  Two kinds of fixture are written out apart from the kept pages: one
  whose window asked for a window (§ 5), whose replay must be unjudged
  for that, and at least one fixture does; and one that never arrived
  waiting on a module, which the keeping run fetches no more than a
  replay does (§ 4), so yonder kept nothing but its record, which must
  not say `kept:`.
- **The mutants**: the two harnesses rule 4 names apply one hand mutant
  per rule in § 1-7 between them (`tools/test_yonder_diag_mutants.py`
  yonder's own, among them § 1's placeholder that is not whole;
  `tools/test_yonder_replay_mutants.py` the rest), every rule, not a sample (rule 4: the
  required-fact table minus each entry; each input not applied; the
  identity compare, the numbering check, each-line-one-job, each refusal
  of the readers, the version checks, the end rule, the claim's proof,
  the window-change marks, the parent's wait, limit, exit table,
  agreement and temp removal, and the diff's rules) and requires its
  suite to FAIL on each. Both are run by the PR before Codex (the
  replay's by `tools/test_yonder_replay_host.sh --mutants`, the
  diagnostics' through `tools/mutants_parallel.py`) and listed in the PR
  body with their counts.
- The diff: pairs by name AND address, and only records that took the
  same inputs from the harness, were run with the same `--window`
  statement and were given the same budget; judges VERDICT pages only; exits 2 on
  anything unjudged on either side and on a page only AFTER has (BEFORE
  did not replay it); else 1 on a regression, a broken page (UNFINISHED
  after), a `newly incomplete` page, or one missing from AFTER; and
  compares only the reproduced kinds.

## 8. Booked, with triggers

| debt | trigger |
|---|---|
Each is a row in DEBTS.md § The replay corpus.

| debt | trigger |
|---|---|
| the text face is the harness's bitmap face, so measured layout differs from the P5's | a replay regression that is a measurement |
| `screen` and the device-* media features answer libdom's default, not the display the page was kept on | a page whose MISSING lines, or whose layout, depend on it |
| page storage starts empty on a replay | a kept page whose record differs from its replay's by what it had stored (a consent banner shown or not) |
| a replay is always reached by address | a kept page reached by a reload or Back whose scripts read how it was reached |
| `redirectCount` is 0 on a replay | a census page that reads `redirectCount` |
| a replay's session history is a new window's | a kept page reached by a reload, Back or Forward, or with entries around it, whose scripts read `history.length` or `history.state`, or whose replay differs by where it is scrolled |
| `outerWidth` and `outerHeight` answer the harness's root | a kept page whose MISSING lines, or whose layout, depend on the window's outer size |
| a kept corpus holds script-visible cookies | the day the filesystem has modes, the record is written closed |
| the page's record and its messages are written on the window's thread | browsing with diagnostics on visibly hitching, or a slow-task record naming a record's write |
| a page that navigates replays only as far as going | pages that redirect by script often enough that their incomplete records hide what slices change |
| pictures and fonts are not fetched on replay | a slice whose work is pictures or fonts wanting the corpus to judge it |
| modules are kept but not served on replay | a slice whose proof is a module page's replay (a GitHub page drawing, Intl's A2) |
| a form's reply replays as a GET | a kept page from a form whose scripts read what was posted |
| a record made with `frames = on` replays with the switch off | before a frames-on record is replayed to judge a change |
| a style preload fetched as something other than CSS replays as a failed fetch, its `load` an `error` | a kept page whose preload of a non-CSS response its scripts react to (no fixture preloads one) |
