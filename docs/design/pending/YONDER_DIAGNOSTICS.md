# YONDER_DIAGNOSTICS.md — the page file and the badge

Status: BRIEF, written 2026-10-08 by Fable at Chris's request, for the
builder of the slice. Opus builds, Fable reviews. The "as built" section
joins this file with the code, in the slice's PR. It runs after D11
(#229) and before the performance slice, so the first P5 run after it
lands is the first census of the Modern Web arc.

**Why.** When a site misbehaves on the P5 there is no way to tell whether
yonder did something wrong or the page asked for something yonder does not
have. The status line says one thing and the next hover erases it. This
slice makes yonder write down, per page, what the page asked for that is
not there and what went wrong, in a form that answers one grep. It is also
the Modern Web census: the files accrue from daily use, and a tally of
them ranks what to build first.

## Obligation 1: the page file

- `diagnostics = <directory>` in yonder.conf. Absent means off. Yonder
  makes the directory if its parent exists; otherwise the status line
  says so once per run and nothing is written. Chris points it at
  /tmp/yonder for a day and at /home/yonder/pages to keep.
- One file per page load: `<host>-<seq>.txt`, the sequence per run,
  zero-padded to four digits so `ls` sorts in browse order. The first
  line carries the full address; the name only has to be findable.
- Written when the page arrives, again when its last picture and font are in, and
  when it is left (navigation, reload, close), because the asks keep coming after load: timers,
  clicks, a script that dies on hover. The departure write is complete.
  Write a temp beside it and rename over, the `os64_conf_write` shape.
- **The keyword rule.** Two uppercase tokens, `MISSING` and `FAILED`,
  begin the record lines and appear nowhere else in the file. A file with
  neither says the page used nothing yonder knows it lacks and nothing
  went wrong: a layout fault on such a page is OURS. The verdict is on
  line two: `verdict: clean` or `verdict: 7 MISSING, 2 FAILED`.
  `grep -L 'MISSING\|FAILED'` lists the clean files, `grep -l FAILED` the
  ones to read. The proof asserts the tokens are exclusive to record
  lines.
- `MISSING <kind> <name>`, once per name, with a count: a global reached
  for that is not there (bare `fetch`, `window.fetch`, `self.fetch`), a
  member of the platform's own objects reached for that is not there
  (`member Navigator.connection`; the member census below), a name a
  page's question found missing (`asked-global x`, `asked-member
  Navigator.x`: patch 0063, below), a
  script yonder refuses to run (`type=module`, a worker, a service worker
  registration), an element whose content is not drawn (canvas, video,
  audio, SVG with Modern Web off, a custom element), a CSS property, at-rule or function the cascade
  skipped, a font family with neither a page face nor a system family
  (the resolver's: PILE3.md § Web fonts).
- `FAILED <what>: <message>`: a script that died with its message and
  source name, one stopped at the execution limit, out of memory in
  layout or reading, a link refused and why, a font file that did not
  fetch, unwrap or open, and `FAILED unsupported: canvas`, once a page
  however many canvases it has, where scripting is on (DEBTS.md, "Loud
  for canvas only", for the kinds only counted). Inline SVG render refusals
  produce `FAILED svg`; supported inline SVG is not counted as missing. Everything the status line
  says today and then loses.
- Plain lines for the rest: final address after redirects, time to
  arrive, bytes, scripts by source name with outcome, layouts and their
  time including those scripts forced, images, sheets.
- **The instrument changes nothing the page sees.** A global miss is
  recorded at the engine's miss on the global object and the answer
  stays what it is (undefined, or the ReferenceError). The known-names
  approach, installing accessors for `fetch` and friends that record and
  return undefined, is REFUSED: `'fetch' in window` and `hasOwnProperty`
  would say yes, and pages feature-detect with exactly those. If the hook
  needs the engine, it is patch 0008 in the series, with context, under
  `tools/test_js_prepare.py`'s rules. Property misses on elements are
  NOT recorded (a page's own `el.flag` misses legitimately); a missing
  element method shows up as FAILED when called, and silent feature
  detection on an element is the stated gap. Misses on the platform's own
  objects are the member census's (below).
- The counters live whether or not the setting is on; the setting decides
  the file.
- Existing `--script-audit` log lines stay as they are, so the log's
  timeline still correlates with the file.

## Obligation 2: the badge

- At the right end of the status bar, present only when nonzero, per
  page: `MISSING 7  FAILED 2` (ASCII; the terminals are Latin-1). The
  same tokens as the file, so what you see is what you grep.
- The existing status text keeps the rest of the bar; the badge is its
  own label at the right edge, so hover addresses never push it around.
- Clicking it does nothing in this slice. Showing the current file as a
  page in yonder is a later, small slice.

## Proof

- Scripted-page host: a dying script writes a FAILED line and the verdict
  counts it; a timer dying after arrival changes the departure write and
  not the arrival one; `typeof fetch` records MISSING global fetch and
  the page's path is unchanged (`'fetch' in window` is false, the
  oracle); a clean page writes `verdict: clean` and no token anywhere; a
  module script and a canvas each record their kind; setting absent
  writes nothing while the badge still counts; directory with no parent
  says so once.
- Token exclusivity: the harness scans every file the cases wrote for the
  tokens outside record lines.
- Mutants: the departure rewrite skipped; a miss counted twice; the
  tokens leaking into a plain line.
- Guest: `/diag.html` on the harness server, then `cat` the file.

## Record

DOM.md gets a row pointing here. The "as built" section of this file
ships in the slice's PR with the code, and names anything above that was
built differently and why.

## As built

Status: built by Opus, 2026-10-08, for Fable's review.

**Where it lives.** `userland/apps/yonder/diag.c` is the record and its
file: pure but for the writer, with no clock and no window. Each `Page`
owns a `yonder_diag_t` from the start of its navigation. `start_trip` and
`open_local` begin it, the stream carries it, `stream_finish` hands it to
the page, and `page_clear` writes it and frees it, which makes that the
departure write. A struct copy of a Page borrows the record and never ends
it. A load that never became a page writes its record from `stream_drop`.
The arrival write is in `arrive_now`, after `load` has run. When the page's
last picture is in, shown or not, `reaped` writes it again
(`diag_pictures_in`), because pictures arrive after the page does.

**The engine hook is patch 0008**, `JS_SetGlobalMissHandler`. It is
reached through libdom's `os64_dom_set_global_miss`, which yonder's script
host installs when it makes a runtime. A QuickJS lookup has two ends that
say "not found". One is `JS_GetPropertyInternal`'s. The other is the
interpreter's inline field read (`GET_FIELD_INLINE`), which never calls it
when the chain is plain, so `window.fetch` reached only that one. Both
call `js_hear_global_miss`. The name arrives in a stack buffer, so hearing
it allocates nothing, and the lookup's answer follows unchanged.
`tools/test_js_prepare.py` pins both hunks' placement, and an exact-context
drift check covers the inline one.

**The member census is patch 0052**, `JS_SetMemberMissHandler` and
`JS_SetMemberMissHeard`, reached through libdom's
`os64_dom_set_member_miss`, which yonder's script host installs beside the
global hook. When it is installed, before a page's scripts, libdom marks
the objects it watches and keeps a table of what each is heard as: every
constructor on window and its `prototype` (the platform's interfaces and
the language's own, the only constructors there before a page runs), and
`navigator`, `screen`, `performance`, `history`, `location` and the
document, as `Navigator`, `Screen`, `Performance`, `History`, `Location`
and `Document`, those of them the window has (a classic page's has no
`screen` and no `performance`). Reading every constructor on window makes
each of libdom's families (LIBDOM.md § The families), so a window's
memory measured with diagnostics on includes every family: the saving
the families make is measured with diagnostics off. A lookup on a watched object itself that
runs off the end of its chain is heard with the object, at the same two
ends of a lookup as a global miss and behind the same one test, so with
diagnostics off the lookup path costs what it did. With the frames'
switch on, `EventTarget.prototype` is an exotic object, and the engine's
own field read hands a lookup that reaches it over to it, keeping the
first object as the receiver; patch 0064 hears that as the receiver's own
miss when no object between has the name, so a watched prototype under
`EventTarget` (`HTMLElement.prototype`) is heard with the switch on as
with it off. **An instance of a platform interface is heard as that
interface** (patch 0064, `JS_SetMemberInstancesHeard`): libdom marks each
watched prototype for its instances too, so a 2D context's missing member
is `MISSING member CanvasRenderingContext2D.x`, named for the instance's
immediate prototype; for an object that is neither marked nor an
instance of a marked prototype the engine reads the object's flags, its
shape's prototype and that prototype's flags to answer no. Four kinds
of instance are left out, each for a reason of its own: a node or an
event (a page hangs its own names on them), a style declaration (what it
lacks is a CSS property, the style engine's gap), an instance of an
interface with named properties (it answers names from data, so a missing
name is a missing datum), and the language's own (an array, a promise).
An object a page made with `Object.create` over a platform prototype is
heard as an instance, since the engine sees only its immediate prototype;
a page's subclass's instance, whose immediate prototype is the page's, is
not. **A module's `import.meta` is heard as `import.meta`**: libjs marks
each as it makes it (`module_meta`), and libdom knows a marked object it
has no entry for by its having no prototype (`census_named`), so
`MISSING member import.meta.env` is a page that read what its module's
`import.meta` lacks, and an `asked-member` line one that asked; a listing
of it is `import.meta` in the `listed:` line. A framed
page's `location` is an object that forwards its lookups to the one behind it,
where the engine hears nothing for it, so that forward tells the miss
itself (`location_get`), as a window proxy tells a global's. The line is
`MISSING member Navigator.connection` for
an instance or a prototype and `MISSING member Notification::permission`
for the constructor itself, counted once a name; the line is put together
on the stack, so a name heard before allocates nothing.

**A window's objects are its own census's** (patch 0064). The engine hands
a hearing to the window whose realm made the object, whichever window's
script reached it, so a frame's `parent.navigator.x` is the parent's
`member Navigator.x`, the top page's `frames[0].x` is the frame's `global
x`, and a question about or a listing of another window or its objects is
that window's. yonder installs the census in every window of a page and
gives every window the page's one record, so each line lands there. A
hearing needs the census on in three windows: the one reached, the one
whose script reaches, and the one the act runs in, which is the script's
own unless a builtin of another window does it (a builtin runs in its own
window, so a frame's `parent.Object.keys(parent.navigator)` runs in the
parent). A script that calls a builtin of a third window whose census is
off is therefore not heard (yonder gives every window of a record the
census or none, so the corner does not arise there). A read with no script
running, a host's own, needs the first window and the third; a question
and a listing are heard only when a script made them. A window of another
origin is heard for nothing. A window whose document has gone (a removed
frame, a frame that navigated) is heard for what libdom may still enter, its
provider gate deciding as it does for the window's own script, and a
proxy kept from before is the window it shows now.

**A page's questions and listings are patch 0063.** Pages feature-detect
by asking rather than reading as often as not, so a question that finds a
name missing is heard too, as a line of a kind of its own: `asked-global`
beside a read's `global`, `asked-member` beside a read's `member`, in the
same shape (`Interface.name`, `Interface::name`), through the same filter
of made-up names, one line a name with its count. `'x' in window` and a read of
`window.x` together are two lines:

    MISSING global x (1)
    MISSING asked-global x (1)

A question is its own kind because a record keeps what a lookup's line
always meant, so a record from before the questions were heard and one
after say the same thing on the lines they share, and because which names
a page only asked about, and never read, cannot be told afterwards from
one line counting both. Each `asked-` line is a `MISSING` line like any
other, in the verdict and the badge. The engine tells a question to
handlers of its own (`JS_SetGlobalAskHandler`, `JS_SetMemberAskHandler`),
which libdom passes on as `os64_dom_set_global_asked` and
`os64_dom_set_member_asked`; the miss handlers hear reads alone. It hears
a question where the page asks
it, at the operator and the builtins, after the answer is in hand and
without changing it, and never inside its own `JS_HasProperty`, which is
also how the engine resolves a global variable a page makes. Heard: `in`
and `Reflect.has` answering no; and an own-property question
(`hasOwnProperty`, `Object.hasOwn`, `Object.getOwnPropertyDescriptor`,
`Reflect.getOwnPropertyDescriptor`, `propertyIsEnumerable`) answering no
for a name nothing on the object's chain has either, since
`navigator.hasOwnProperty('userAgent')` is no in every browser (the name
is the prototype's) and is no gap. A question is heard as a read is, by
the object asked: a window (its proxy, `window`, `frames[0]`, `parent`,
is that window), a watched object itself, or an instance of a platform
interface, heard as that interface (the instances above, with the same
kinds left out). Each is heard by its window's census (the window a proxy
shows, or the window that made the object), and only for a script of
that window's origin, which holds for a listing too, so another origin's
listing of a frame's `location` is heard for nothing; a window's proxy is
heard only while that window's census is on. A chain with a page's `Proxy` on it is not heard,
as a read it answers is not, and the census asks such a chain nothing:
it looks for the Proxy before it asks any object on the chain for a name,
so none of the page's traps runs. A page's `Proxy` over a watched object
(`'x' in new Proxy(navigator, {})`) is the page's object and is not heard:
it reads as a read through it does, and costs no line.

A LISTING is the other way a page learns what an object has, and it names
no member, so it is not a miss: it is one plain line, a fact,

    listed: Window 3, Navigator 1, Notification:: 1, others 2

each object listed for a page's script, in the order first listed, named
as a member line names it (`Interface`, or `Interface::` for the
constructor itself), and how many times. `, others <n>` ends the line only
when a listing could not be named in it: past 32 objects, or an object's
name of 64 bytes or more (`YONDER_DIAG_LISTED_MAX`,
`YONDER_DIAG_LISTED_NAME`). The line is written after the other plain
lines and grows in place, so a later write of the record holds the larger
counts. It is neither token, so it is no part of the verdict or the badge.
Listed: `Object.keys`, `values`, `entries`, `getOwnPropertyNames` and
`getOwnPropertyDescriptors`, `Reflect.ownKeys`, `for-in` (the object it
starts at; the prototypes it goes on to are the walk's), a spread
(`{...navigator}`), `Object.assign(x, navigator)` and `JSON.stringify`,
since the language's own listing for a page is the page's; a
serialization the browser makes with the language's JSON for a page's
call (`Response.json(navigator)`) lists the same way. Not listed:
`getOwnPropertySymbols` (no names), libdom's own enumerations (making
the census lists window with `JS_GetOwnPropertyNames`), and a window of
another origin, whose listing gives only the names any origin may reach.
A listing of another same-origin window or of its objects is that
window's, whichever window's script made it with whichever window's
`Object.keys`.

A question or a listing is heard when a script is on the stack, and that
has two edges. A script the browser runs in the
page's window for its own implementation (the streams) counts as the
page's, as its reads always have. And a builtin called with no script on
the stack is not heard: that is the browser's own call, and it is also
how a builtin runs when a page hands it to a promise or a timer as the
callback itself (`Promise.resolve(navigator).then(Object.keys)`), which
the engine cannot tell apart, so that page's listing goes unheard.
`[navigator].map(Object.keys)` has the page's script beneath it and is
heard. libdom names what it
hears from the member census's table, so the watched objects are listed
only while that hook is installed (`os64_dom_set_member_listed`).

What a question or a listing costs: with diagnostics off, one test of the
pointer the global census already tests at each place one is heard, and
nothing else. With it on, a question's name is in a stack buffer, as a
read's is, and its line is put together on the stack, so a name heard
before allocates nothing; a
listing allocates nothing for an object listed before, the record's tally
being a fixed table of its own.

What is counted and what is not:

- Counted: a name read on one of those objects itself or on an instance
  of a platform interface (above), by `.name`, `['name']`, `typeof`, or an
  optional call, that none of its chain has, as a `member` line; and a
  page's question about one of them that found the name missing, in the
  forms above, as an `asked-member` line. An instance's listing is not
  heard.
  The engine's own reads count as a page's do, since the lookup is the
  same one: `JSON.stringify(navigator)` asks for `toJSON`, and
  `Array.from` asks for `length`. So a line says a name was asked for and
  not found, by the page or by the language on its behalf; whether
  another browser has it is the comparison's to say, since `toJSON` is a
  member of some interfaces and not of others. That holds for an
  instance too: `JSON.stringify` of a value holding a `URLSearchParams`
  or a `DOMException` makes a `toJSON` line for its interface when the
  interface has none, and no filter takes it out. `then` alone is left out
  of member lines, read or asked, a window's or a worker's
  (`yonder_diag_member_counted`, diag.h): the language asks
  it of every value a promise is resolved with, so each platform object a
  page's promise carried would be a line nobody asked for.
- Not counted: the four kinds of instance above (nodes and events, style
  declarations, named properties, the language's), a page's subclass's
  instance, and every other object, including one whose chain passes
  through a watched object further up (`Object.create(navigator)`), a
  lookup that starts at a watched prototype on another object's behalf (a
  window proxy's or another exotic object's forward, `super`,
  `Reflect.get` with another receiver), save one that begins at an exotic
  prototype for a receiver whose plain chain reaches it without the name,
  which looks to the engine as the field read's resumed walk does and is
  heard as it, whatever made it; and a page's own constructors (made
  after the census began, as is an interface a later change of agent
  adds); a window of another origin, which a script may not reach (a read
  or a question is refused, and its listing gives only the names any
  origin may reach), and anything a script of another origin does to
  what it may reach (a frame's `location`); and a window or object whose
  own census is off; a
  found member, a symbol, an index; a question answered yes, and an own
  question about a name the object's chain has.
- A name a page plainly made up for itself is left out: one that does not
  start with a letter, one holding anything but letters and digits (except
  an UPPER_CASE constant's underscores, `DOM_DELTA_LINE`), and one longer
  than 64 characters (`_cache`, `$data`, `my_flag`, `__zone_symbol__x`). A
  page's camelCase name (`navigator.myApp`) is counted, as a global's is:
  the census across pages tells it from a platform gap.
- A vendor-prefixed member (`webkitTemporaryStorage`) is counted, unlike a
  prefixed CSS name: Chrome still has many of them, and pages ask.

**The cascade's half is in libgarb**: `garb_cascade_skips`, a tally the
build keeps of each property with no reader, each at-rule it keeps no rule
of, each function no reader accepts in a declaration it dropped, and each
value it dropped or approximated. A tally that finds no room never marks
the cascade incomplete. `MISSING font` is the font resolver's
(PILE3.md § Web fonts), not this tally's.

**A file, in the shape the build writes** (`/tests/pages/diag.html`, left
by Reload, so this is the departure write; the times are an example, and
a timer's task keeps the plain `failed`, since it evaluates no script):

    address: file:///tests/pages/diag.html
    verdict: 7 MISSING, 2 FAILED
    MISSING script module (1)
    MISSING global fetch (1)
    MISSING global nothere (1)
    MISSING element canvas (1)
    MISSING css-property aspect-ratio (1)
    MISSING css-function color-mix (1)
    MISSING css-at-rule keyframes (1)
    FAILED script file:///tests/pages/diag.html#inline-1: ReferenceError: 'nothere' is not defined (1)
    FAILED script file:///tests/pages/diag.html#timer-1: TypeError: cannot read property 'x' of null (1)
    script file:///tests/pages/diag.html#inline-1: failed in 1840 us
    bytes: 967
    final address: file:///tests/pages/diag.html
    body: html
    arrived after: 271 ms
    laid out at: 828 px in 70 ms
    written: when the page was left
    pictures: 0, 0 shown, 0 could not be read, 0 past the memory kept, 0 still coming, 0 not asked for
    sheets: 1, 1 ready
    script file:///tests/pages/diag.html#timer-1: failed

**A scripted page's heap**: `script heap: peak <n.n> MiB of <n> MiB`, the
most its runtime's heap held against the limit it was made with
(`yonder.conf`'s `script_memory_mb`), read again at each write and kept
from a runtime the page retired. A runtime stopped by a limit says which:
`execution stopped after <n> s`, `the script heap's <n> MiB ran out`, `a
script longer than <n> MiB once decoded` or `too many jobs in one turn`,
each followed by `(this page runs without script)`. (A stack overflow is
an ordinary exception, libjs's CONTRACT.md, and stops nothing.)

**A `javascript:` link's script** (MODERN_WEB.md slice 0c) is a script of
the page's, run as one task, and recorded as one: `script
javascript:#inline-<n>: ran in <n> us`, numbered apart from the page's
inline scripts (the first link followed is `#inline-1`, whatever the page
holds), and a failure `FAILED script javascript:#inline-<n>: <message>`.
A link whose script could not be queued (the page out of scripts, or
memory) says `FAILED script javascript:: the link's script could not be
queued`. The libway refusal such a link used to leave, `FAILED link
refused`, no longer happens.

A promise a task rejected and nothing handled by the end of its microtask
checkpoint, and no `unhandledrejection` listener cancelled, is a failure of
that task (MODERN_WEB.md § P2a): `FAILED script <the script's address, or
the event's or timer's name>: unhandled rejection: <reason>`, the reason
said as libdom reads it without running the page's code (an Error's name
and message, a primitive as it is). The task's first failure and sixteen
rejections after it are a line each, and the rest one line counting them,
`... : and <n> more unhandled rejections`; the status line says the task's
first failure, as it always has. A record finds a line by its key, so a
page that fails without end costs each failure a few probes.

A script's FAILED line says where it failed: the first frame of its stack
that names a place in a script, after the message (`scripts.c`'s
`yonder_scripts_failure`, over libdom's `os64_dom_stack_frame`). In the
failing task's own `src` script, classic or module, that is the line and
column, `TypeError: cannot read property 'length' of undefined, at Xa
1:23456`, which finds the place in a minified script that is one line
long; in another script's function, that script's address before them,
`at boom https://site/lib.js:2:7`; in one of the page's classic inline
scripts, `inline`, `at inline:3:1`; and anywhere else, the engine's own
name for the file (`at onclick onclick attribute:2:5`; an inline
module's item name; `<input>` for a function made by eval or `new
Function`). A script's own code and an anonymous function have no name
there. Text that did not parse is no script's place: `JSON.parse` given a
page of HTML fails at the line that called it, and so does an eval of
source that does not compile. A failure whose value has no stack (a
DOMException, a thrown primitive) says its message alone (DEBTS.md). The
same message at two places is two lines; the status line says the
message alone, as before.

A stack overflow's place is a recursion, which one frame does not show,
so its line names the callers too: up to three, each its function and
`line:col`, with its file only when that is not the first frame's (named
as the first frame's file is, a classic script by its address, never the
engine's private name for it)
(`RangeError: stack overflow, at deep inline:1:29, called from deep
1:29, deep 1:29, deep 1:29`; under the Chrome agent the words are V8's,
`Maximum call stack size exceeded`). A cycle of the same places is the
recursion. A script nested deeper than its parser's stack fails with the
same error. Compiled with no script running (one the page's markup holds
or names, a module, a timer's string), it has no place and no callers to
name; compiled by a running script (`eval`, a script it appends), its
place is that script's call.

**Each failure is said on the console as well** (2026-10-31, Chris's ask),
the first time a page's record holds it: `yonder: FAILED <what>:
<message>`, through `os64_complain`, which writes the terminal yonder was
started from and the kernel log. The prefix says it is the browser
talking. A page's own `console.log` goes to standard output as the page
wrote it, with no prefix. The record keeps its line whole (a 3,666-byte
bundle address included, above), but a terminal line is read, so on the
console an address over 96 characters is cut to its scheme and host,
`/.../`, and the first 40 characters of its last part, its query dropped and its
`:line:col` kept (`diag.c`'s `console_short`). An address runs to a space,
and a comma or semicolon that ends it (the one before a stack overflow's
callers) is not its own. The console is ASCII, as a terminal reads it: a
control byte, a byte past ASCII and a backslash are written `\xNN`
(`console_put`), so a page's error text can never end, bend or clear the
line it is reported on. The whole line, its newline included, fits the
1,024 bytes `os64_complain` writes whole: `what` may take 256 of them and
the message the rest, so a long failure is cut in its message and never
loses the line's end. An address's file is the last part of its path, found
before its query, so a slash in a query never names it.

### The page's fonts (S9a4, PILE3.md § Web fonts)

A page with `@font-face` rules, or one whose layout asked for a family,
gets plain lines for its fonts at every write, after `sheets:`:

    fonts: 3 faces (0 past the most a page keeps), 2 files: 1 open, 1 failed, 0 coming
    font face 1: Web 400 normal: https://site/w.woff listed (WOFF, 34120 bytes)
    font face 2: Body 400 italic U+0-7F: format(woff2-unsupported) not read: b.woff2; https://site/b.ttf failed; https://site/c.ttf coming
    font face 3: Cjk 400 normal U+4E00-9FFF: not needed: its range is not in the page's text
    font family Web: the page's faces
    font family Body: the page's faces, none in the list, which begins with DejaVu Serif
    font family Arial: no face; the list begins with DejaVu Serif
    font family DejaVu Sans Mono: a system family

- **A face line walks its sources in order** up to the one the face is
  drawn from — every one of them when no file of the face's is kept (not
  asked for yet, never asked for, or each failed) — whole however long (only its ranges past the first 64 are
  counted, `and 4033 more`, not spelled). An open file says `listed` (the
  container and the bytes that came) when the face was in a list the
  layout of the tree on screen gave text — the text context then draws
  each glyph from the first font in the list that has it, so a listed
  face may draw none — or `came` with why it was not: `not listed since
  it came` before a layout has met it, a size refused for room or refused
  to open, or no text asked for it (the file may be another face's that
  shares it). Then `coming`, `came …, held for room to open` (the open
  waits for the room the tree on screen holds), `failed` (the reason is
  the file's `FAILED font` line — one the page's table of files had no
  room to keep among them), a `format()` or `local()` passed over, `not
  asked for yet` on a page whose tree on screen was laid out before it was
  shown (a page is laid out in its faces once it is) or for a source after
  one that failed since that layout (the next layout asks for it; a
  failed layout's held files fail without asking for one, so as not to
  lay the page out again at every batch), or `never asked
  for`: no text asked for its family, or the lists it was in had no place
  left for it (PILE3.md § Web fonts). A face that is passed over whatever
  its file says only that, in place of its sources: `not needed` when its
  ranges miss the page's text as it is at the write, `passed over` with
  the count when it has more ranges than a text font takes. A file
  several faces name is one file, and each face says how IT fared. The
  `fonts:` line counts files by their state — `open` is opened, not drawn
  — and says when more families were asked for than the 512 the record
  keeps, or when some were not kept for want of memory: the two are told
  apart. The section is written whole at each write, so a face a script's
  rebuild took away goes with it.
- **A family line is what the layout of the tree on screen found** for a
  family name it was asked, the best any of its runs found (a name one run
  listed a face of is the page's faces) — a layout that fails leaves the
  lines of the one still shown, and a name the page no longer asks for
  goes: the page's faces, the page's faces with none in the list yet, a
  system family by that name, or nothing — and the font the run's list
  begins with (the text context draws each glyph from the first font in
  the list that has it, so this is where the text starts looking, a page
  face the list puts first included). A page's arrival write has the families its layout asked for
  before it was shown. A page draws in none of its own faces until then,
  so a name they answer is the page's faces with none in the list there,
  and not MISSING; the layout on screen that follows says what they serve.
  A page let go before it was shown (its layout failed, or the navigation
  was abandoned) writes its fonts section from its own rules and the
  families its layout staged, with their MISSING lines — never from the
  files the page on screen fetched.
- The records: `FAILED font-fetch: <address>: <why>` for a file that did
  not fetch, unwrap or open (its fetch decided it, which a replay cannot
  reproduce: § The page kept), `FAILED font` for one never fetched (the
  page's table of files could not keep it, or the workers would not take
  it),
  and `MISSING font <family>` for a family with neither a page face nor a
  system family, its count the most lookups one layout made for it (each
  run of text in it, each time a list names it).
- **The second write waits for the last picture AND the last font**, and,
  as for pictures, for the layout a face that arrived owes (`written: when
  its pictures and fonts were in`) — and for anything that layout wanted
  in turn, a failed face's next source. A font that fails with no job to
  come back (no worker, a job the pool would not take, a held file
  refused again) owes the write too. The departure write is made before
  the page's fonts are let go, so it names them too.

#### Retained font samples

On a shown document with face rules, `font sample <j>` reports up to
12 distinct samples from the first 4,096 boxes. Child documents use
`frame font <n> sample <j>`. A variable placement can look like this.

    font sample 1: Sample -> Google Symbols 24pt (joined ASCII) weight=400 web=400 FILL=1

The first name is the CSS request. The next is the face that supplied
the first glyph of this run. `weight` is the computed weight and `web`
is the web selection weight. During motion the latter follows the
eased segment endpoint. The tag values are applied design coordinates
in file order, including defaults. If present, `run GSUB` describes
the first unavailable substitution plan in the run, including an
optional feature omitted on retry. `absent` means no applicable plan.
Other reported reasons include unsupported, malformed and limit.
A run can draw ordinary glyphs without a plan.

#### Frame fonts

The root's `fonts` section describes its own document. Look for
`frame font <n>` alongside `frame <n> pictures` to check a child, including
a nested one. The frame number and origin identify the document. The
snapshot reads retained layout and existing font tables without resolving
fonts again. It refreshes when the record observes a page with children,
including just before departure tears down those children. A root
without children keeps its last snapshot.

- `face <i> source <k>` shows the CSS family, a skipped format or local
  source, an unresolved address, absence from the table, or the file
  state. Sources stop at the first pending, held or open file. A file can
  serve several rules. Its state says nothing about which glyphs won.
  A range miss is against the frame's retained character census.
- `sample <j>` pairs the first named family in the style with the face
  that supplied a retained run's first glyph. A space can use a fallback
  even when a neighboring run joins correctly. A marker has no face.
  `(joined ASCII)` marks one placement covering several ASCII bytes.
  Runs requesting just a generic family are omitted. Family names are
  limited to 96 bytes on the CSS side and format hints to 32 bytes.
  The lines omit actual run text, source URLs and detailed fetch errors.
  They do not change the badge's missing or failed counts.
- The snapshot visits up to 24 laid-out or styled frames, 64 sources,
  4,096 boxes and 48 distinct samples overall. Each frame can use up to
  12 samples and 24 source lines, so a sheet with many subsets cannot
  spend the entire source budget. The report flags that per-frame source
  limit and the overall limits. It visits rules matching sampled families,
  styles and weights first, in reverse cascade order, checking ranges
  against the document when a font table exists. Other rules follow in
  cascade order while room remains. For a menu opened after load, leave
  the page with the menu still present to capture it.

#### The fonts record's state, and when each part is true

Written after six review rounds had each found a part of this the slice
had not decided. Each cell is a promise the code keeps, and each is
checked against the code before a review is asked for.

**Which moment the record describes: the tree on screen.** Nothing a
layout finds reaches the record before its tree is shown. Faces' use and
families are what the layout that made the shown tree found; files are
the shown page's, as they stand; a face's range is met against the
page's text as it is at the write.

| State | Begun | Changed | Made the record's | On a failed layout | Let go |
|---|---|---|---|---|---|
| Files (`s_web.files`) | a shown layout wants a face's source | fetch, hold, open, fail | as they stand, at every write | the files it wanted stay asked for | with the shown page (`webfonts_leave`, after the departure write) |
| Faces' use (`face_laying`) | every layout of the shown document (`webfonts_layout_begins`), whether or not its text asks for a font | each lookup of that layout | when its tree is shown (`page_show`) | the record keeps the tree on screen's | with the shown page |
| Families (`s_web.laying`) | as faces' use | each lookup: the best answer of the layout's runs, and its MISSING count; a name past the table, or with no memory, only flags it, as does a lookup that ran short before it could answer | with faces' use, MISSING lines written then and the badge told | as faces' use | with the shown page |
| An arriving page's families (`s_arriving`) | every layout of a page not yet shown that has a record | each lookup | at arrival (`arrive_now`), MISSING lines written then | its next layout begins them again | adopted, or written with the departure of a page let go unshown and freed with its record (`diag_leave`) |
| The characters (`s_web.chars`) | asked for by a lookup or a write | — | keyed by document, version and layout | — | rebuilt for whichever page asks |

**The writes.** Arrival: the adopted families, faces with no source asked
for yet. The second write: once nothing is out and the page is laid out
again — owed by the last picture or font in, by a font failure, and by
arrival itself for a page with faces, whose first layout on screen may
ask for no file at all. Departure: everything, before the fonts are let go. A page let go
unshown: its own rules and its staged families, never the shown page's
files.

**Caps: every one is said when it is passed.** Faces past 256 a page
keeps (the `fonts:` line counts them); files past 512 (a `FAILED font`
line); families past 512, or with no memory to keep (the `fonts:` line
says which, and that those names have no line here, a missing one
included — nothing about a layout reaches the record before its tree is
shown, so a name the census could not keep is written nowhere rather than
early); a table's 512 lines
(`not kept: N`); lost lines past the 4,096 the record can tell apart
(`, and more not counted`); a face's ranges past 64 (`and N more`).

**Short of memory, the record is best effort, and says when it is.**
What it writes is true; where memory ran out it says that something was
not kept — on the line it could not finish, or on its own line when it
could not even name what went — without promising to say which. Counts
stay exact while memory lasts and are marked as floors once it does not.

### What paints cost (the perf slice, YONDER_PERF.md)

The shown page's record carries two plain lines about its paints since it
was shown, or since its record was last written on asking:

    paint: 26 paints in 11.9 s (26 whole views), 10.9 Mpx of the view; 354 ticks
    paint stages: ms a paint (most): render 121.4 (130.5), view 119.5 (128.6), backgrounds 11.1 (11.6), pictures 2.9 (3.2), text 0.9 (1.0), groups 0.0 (0.0), shadows 0.0 (0.0), gradients 63.0 (69.6), warps 31.3 (36.8), publish 10.6 (11.6), ticks (a tick) 22.0 (27.1); window 1.9, the view's rest 10.1

- **`render`** is libui's whole paint, the root panel and the chrome
  included, and **`view`** the page's part of it; `window` is the
  difference. Inside the view: **`backgrounds`** (pictures behind boxes and
  the canvas), **`pictures`**, **`text`**, opacity **`groups`**, box
  **`shadows`** (their masks built and blurred, or copied out of the paint
  cache), **`gradients`** (computed pixel by pixel, or copied out of it),
  **`warps`** (turned boxes drawn through their matrix);
  `the view's rest` is the view outside those. **`laid`** is inside
  `shadows` and `gradients`: the part of them spent laying their pixels on
  the glass, the rest of each being working them out or copying them out
  of the cache. **`publish`** hands the
  damage to the compositor. **`ticks`** are per tick, not per paint: a
  tick's work finding what moved and marking it, before its paint.
  **`schedule`** is per call (handing the ticker its next deadline),
  **`tasks`** per script task (a script, a timer or an event, its run),
  **`layouts`** per layout. The `paint:` line has grown since this
  example: the layouts, how many of them were for the animations alone,
  and how many of those repainted only what they changed (YONDER_PERF.md §
  perf-4), how late frames were, the loop's longest wait, the
  script tasks by kind, the loop's passes and how many were rung for work
  a step left, the ticker's bells and its own counts, the
  deadlines already past when handed to it, by source (YONDER_PERF.md §
  Measure first), and the paint cache's counts: the blocks it found and
  made, what it let go for room, how often a picture was worked out
  without it and why, and what it holds against its budget
  (YONDER_PERF.md § perf-2). When a part was marked in the view, it names
  **the biggest part marked**, as much of it as the view holds — its size
  and place on the page, and what marked it: a canvas the page drew on or
  a form control, by its tag, id and classes, `showing or hiding the
  control` one (which marks the whole window), or `the page` for anything
  else; a part as big as the view is a whole view instead — and **the
  biggest rectangle painted**, in the view; then, always, how many marks
  the canvases and the form controls made.
  A biggest painted far past the biggest marked is many small marks the
  dirty list made one: a page of 35 controls each marked every frame
  repainted 2506x1267 of the view for marks no bigger than 166x32.
- **What keeps the page moving**, at each write:
  `animated: 3 elements: 0 draw nothing, 2 in view, 2 due within a
  second`, then one `animated <n>` line for each of the first eight due —
  `svg.anim-rotate (rotate-keyframes): box 1693,872 32x32, in view, not in
  place, ticks, due now` — its element, its first animation's name, its
  box, whether the view shows
  it, whether it repaints only where it draws, whether it ticks or moves
  by layouts, and when it is next due (libflow `flow_motion_entries`).
  The box is the element's own, or `no box, some inside` (a `display:
  contents` around boxes), or `draws nothing`. Counted due are only the
  elements the schedule asks of themselves: one whose frames repaint only
  where it draws is passed by while the view does not show it.
- Timed with the processor's counter, its rate taken from the clock across
  the same span, so the numbers are the machine's own: the P5's on the P5.
  A span with nothing painted keeps every other count and its stages
  (`nothing painted in 10.0 s; ...`): a page whose timers compute without
  changing what is shown is still on the record. A span too short to
  time, or one the counter stepped back across, says so and keeps its
  counts without the times.
  An interval whose counter stepped back (the thread moved to a core whose
  counter is behind) counts as nothing, and the line says how many.
- **Ctrl+Shift+D writes the record now** (`written: when asked`),
  wherever the keys are: no page script and no focused field can keep it,
  and it is the only reading key (a bare `d` is the page's, like any other
  key). (Not Ctrl+Alt: with a letter that is the window manager's, and
  never reaches yonder.) The record's `reading key` line says how often the
  chord was pressed against the readings kept, each reading
  keeping the counts since the last one as a numbered reading with where
  the page was scrolled — `paint reading 2: at y 2140: 96 paints in 10.1 s
  ... | ms a paint (most): render ...` — and starts them again. So each
  part of a page is measured on its own and every reading stays: scroll
  there, the chord, wait, the chord, scroll on, wait, the chord. The
  status line names the reading it wrote. `paint` and `paint stages` are
  the counts since the last reading that reached its file: one that did
  not keeps its reading in
  the record, lets the counts run on, and says so on the status line.
- **With `ledger = profile`, each reading also writes `script profile
  reading N`**: the sampled functions of that reading's span, in the
  `script profile` line's form (the costliest twenty, each where it is
  defined and what called it, its milliseconds and samples), so a quiet
  minute is read apart from the load before it. The first reading's span
  begins with the page's script and says `since the page's script began`;
  `script profile` itself is the span since the last reading. A reading
  with no memory to sort its samples says `not written` and marks the
  record short of memory, since its samples go with the reset.

- **Sample coverage.** A runtime can record 4,096 distinct function and
  caller pairs per span. Repeated observations of a pair reuse its row.
  The report ranks all recorded pairs by interpreter time. It names the
  costliest twenty and totals the other recorded pairs' time and samples
  together. A nonempty profile ends with the number of recorded pairs
  and the number of unplaced samples. Once the table fills, a sample
  for a new pair is unplaced. Existing pairs continue accumulating.
  The headline sample count includes unplaced samples. Their interpreter
  time stays in the ledger total and is absent from the ranked rows and
  the remainder.

- **The departure record keeps the final ledger span.** When the root
  script runtime retires, Yonder captures `script ledger` and
  `script ledger calls`, plus `script profile` if profiling is enabled.
  This can happen at the next navigation's parse while the old page is
  still visible. The file is written after teardown. With no manual
  reading, these lines cover the runtime from startup through retirement.
  Otherwise they cover the span since the last successful reading.
  Numbered readings stay in the record. A final span with no samples
  can legitimately report `0 samples`.

- With `ledger = profile`, **`frame pacing reading N`** reports intervals
  between display answers when Yonder asked for another frame as the last
  one closed. It counts intervals with skipped refreshes, the most skips
  in one interval, and how many gaps had a late request. A request counts
  as late when the clock just before the call already reads at least one
  reported period past the previous blank. This is an estimate of timing.
  Even an earlier call can miss the compositor's deadline.

  A rolling window keeps the first span of 30 consecutive intervals with
  the most skips. If such a span contains skips, the line gives its counts,
  its blank times in milliseconds from the reading's start when available,
  and the loop's total time in animation steps, painting and waiting
  between those answers. Other loop work can also occupy that span.
  The mean time from blank to request includes the delay before Yonder
  gets the frame event. The compositor can take its requests for a pass
  before the blank, so a request within one period can still miss it.
  When a worst span is reported, the first 30 consecutive intervals
  without skips in the reading accompany it if available.

  Each span also gives the shown page runtime's ledger breakdown between
  the answers, including any input or timer tasks. The ten most expensive
  host calls are ranked by their own time, with forced layout counted
  separately. The snapshots keep up to 64 distinct callees per endpoint.
  If the ledger exceeds that bound, the span gives totals and flags the
  omitted breakdown. A missing, open or restarted ledger at a boundary
  leaves the timing comparison available without the script breakdown.

  A pause in requests breaks the run. A new reading starts fresh, so an
  interval across a reset can contribute to the paint line's skipped
  refreshes without entering this line. With no complete chained interval
  the line is omitted. To catch a brief hitch, take a reading before play
  and another afterwards.

- With `ledger = profile`, **`canvas drawImage reading N`** groups the
  visible document's calls by the area of the destination paint box in bitmap
  pixels, after transform and clipping, including any retained raster fringe.
  A mask shared across a row still counts the painted width.
  Each group gives calls, summed box pixels and milliseconds for source
  acquisition, outline creation, coverage-mask allocation/clear/rasterization,
  and pixel sampling/compositing. Groups that reach foreground painting
  give call counts by [image route](CANVAS.md#single-texel-image-painting).
  `texel stored` includes mixed spans that need blending, `texel blended`
  uses general composition with one sample, `scaled` uses the straight-image
  bilinear path and `general` uses the full sampler. Calls that stop before
  painting or use the shadow renderer contribute no route count.
  The remaining time includes bounds, clip
  preparation, cleanup and source release. Shadow draws use their own path
  and group. Unavailable sources and draws with no coverage box are counted
  separately. Timing starts after argument validation and conversion. The
  script ledger's `drawImage` entry also includes binding dispatch and return.
  The numbered spans follow the paint readings.

### The load's timeline (load_timeline.h)

The lines above say how much each kind of work cost over a span; none says
WHEN. A page that takes a minute to load needs the order: the parse in the
first seconds, the scripts after, the layouts they forced, the first paint,
the video's first picture. So while yonder.conf names a `diagnostics`
directory, the latest navigation keeps a timeline for its first three
minutes, from the moment its record begins:

    timeline: from the navigation's start, in slices of 5 s, the window thread's steps; arrived 3.8 s, first paint 3.8 s, the video's first picture -; 39 parser calls in 690.7 ms; updates refused as broad: 1; 3 steps of 200 ms or more
    timeline layouts: by who asked, in the step they ran in, the costliest first: a script's read in the stream 30 in 971.9 ms, a script's read in scripts 1 in 53.8 ms, a page arriving in the stream 1 in 44.6 ms, after a script's changes in scripts 2 in 35.0 ms; fresh cascades by part: a script's read 2 in 36.9 ms (reading the sheets 11.0, the table 0.9, matching 25.0; 2 rules and 310 elements a build), a page arriving 1 in 12.3 ms (reading the sheets 4.1, the table 0.3, matching 8.0; 2 rules and 310 elements a build); cascades not timed whole (yonder --layout-profile times them)
    timeline 0-5 s: busy 77% of 4.9 s: the stream 3714.4 ms (tasks 2654.6, layouts 1016.5, parsing 690.7, finding sheets 26.4, arriving 100.9), waiting 1158.4 ms, paint 50.0 ms (drawing 49.6), the rest 24.4 ms; layouts 31 in 1016.5 ms (a script's read 30 in 971.9, a page arriving 1 in 44.6); script tasks 4, forcing 30 layouts in 1117.8 ms; parsed 551 KiB
    timeline longest 2: at 2.3 s, the stream 1176.1 ms; layouts in it 30 in 971.9 ms (a script's read 30 in 971.9), its script tasks forcing 30 in 1117.8 ms; its longest task script file:///home/lt.html#inline-2, 1174.8 ms, forcing 30 layouts in 1117.8 ms
    timeline broad 1: at 5.5 s, an attribute class of i#i.b at depth 4 marked 4 of 310 elements (a class 1, :has() 3); 1 of the batch's 1 changes had marked 156 when refused
    timeline parse 1: at 0.7 s, 68.5 ms: a feed of 16384 bytes, 528 KiB into the page, inside a script still open

- **The layouts a script's read forced, by phase** (with the layout
  profile on): a reading's line ends its longest task with `the longest
  task's forced layouts by phase` and then `the reading's forced layouts
  by phase`: how many and their wall time, the model rebuilds the reads
  began with, the cascade by what became of it (kept, updated, fresh by
  reason), then style, boxes, placement and the public tree, and the boxes
  they made and how many of those the graft copied. A layout is
  forced when a script's read asked for it (the read marker the timeline
  uses, kept while the profile runs), which is also what `layout needed`'s
  `forced by a read` half counts, ledger or no ledger.
- **The steps are the window loop's own** (`yonder_lt_step_t`): waiting,
  input, the window's layouts (a resize's or a zoom's, and the one that
  lays in the sheets a pass brought: LOAD_EVENTS.md § 3.2), the stream (a
  slice of the arriving page's
  parse, or one of its scripts), the page waiting for its sheets, scripts
  (the shown page's tasks), bodies and media, motion, upkeep, observers,
  paint, the turn's close. Each is timed by the clock as the loop enters
  the next, so from the loop's first step the steps cover it with no gap
  (a navigation that begins inside a step starts counting at the loop's
  next step), and a step running across a slice's edge is shared between
  the slices by time. A slice's `busy` is its time not waiting.
- **What was inside a step**, in parentheses after it: its script tasks,
  its layouts, its drawing (the whole of a paint: the backdrops' marks,
  the kept drawings, the render and the publish), the arriving page's
  parser calls (`parsing`), its looks for new sheets (`finding sheets`),
  and a page being made the shown one (`arriving`), shared between slices
  as the step is. The parts may overlap: a layout a task forced is inside
  the task too, and the arrival's layout inside the arriving. What none of
  them holds is the step's own work: the dispatcher's own, and so on.
- **Who asked for each layout** (`yonder_lt_why_t`): a script's read (a
  box, a hit, text rects, a computed style, a scroll), yonder bringing the
  shown page up to date after a script's changes, a page arriving, a sheet
  arriving, sizes arriving, the animations, the window. The outermost
  asker stands, so a rebuild a read asks for is the read's; a layout no
  site tagged says `no reason told`, so what the tagging misses shows.
  Each slice counts its layouts by asker, and `timeline layouts` counts
  every layout by asker and the step it ran in (`no step` for one made
  outside any: before the loop's first turn, or after a navigation that
  began inside a step, until the next). With `yonder
  --layout-profile`, the same line gives each asker's cascades: their
  time, and how many were built fresh.
- **What scripts forced** is each task's own count when it ends (the DOM's
  geometry statistics, the status line's "Script forced" with diagnostics
  on, never formatted with them off), so it needs no
  `ledger`; its time includes answering the read, so it can exceed the
  layouts' own.
- **Bytes parsed**: the arriving page's bytes its parser took in the slice.
- **The slowest parser calls** (`timeline parse N`), eight at most, each
  with when it began, how long, what call it was (a feed, a resume, the
  input's end, the finish), the bytes it was handed, how far into the page
  the stream had taken, and the element whose text was still open (a
  `script`, a `style`); the summary counts every call and its time.
- **Fresh cascades by part**, from libgarb itself: while the timeline runs
  yonder hands a fresh cascade its clock (`garb_cascade_limits_t.clock`),
  and libgarb keeps what reading the sheets, sizing its table and matching
  the elements cost (`garb_cascade_build_cost`). `timeline layouts` sums
  them by asker, with the rules and elements a build. This is Fable's
  "fresh-cascade split" (BRIEF_CASCADE_TRACKING_C3_ANSWERS § 2), and it
  needs no `--layout-profile`.
- **What triggered a broad refusal** (`timeline broad N`, the eight that
  marked the most; the summary counts all): libgarb keeps, for a cascade
  given a clock, the change of the batch that marked the most (its kind,
  its target, the target's depth, the attribute, how many it marked and by
  which mark: an attribute or a state, a class, a style, added subtrees,
  siblings, `:has()`, the parent's state, slots, and the readers' reaches), and the batch's size
  (`garb_cascade_broad_trigger`). Restyling marks nothing (what is under a
  changed custom property map is recomputed, not counted), so only the
  batch's changes can cross the half.
  The refusal itself is unchanged: Fable's ruling (§ 3) keeps it whole and
  adds only the record.
- **The longest steps**, sixteen at most, of 200 ms or more, each with when
  it began, the layouts inside it by who asked, its drawing, and the
  longest task inside it. Waits
  are left out: an idle page's waits would crowd the work off the list.
  Those past the list are counted with their time on the summary line.
- **The milestones**: `arrived` (the stream ended and the page is the
  shown one), the first paint after that (nothing of a streamed page is
  painted before it arrives), and the first picture a video handed the
  paint.
- **Its own room** in the record, `YONDER_DIAG_TIMELINE_FACTS`: a busy page
  fills the ordinary room long before these are written (one large
  application's record had 1473 lines not kept), and the timeline is written whole
  at each write of its navigation's record — its arrival, its last picture,
  each reading, its leaving, and a navigation stopped or failed before it
  arrived. A write in the middle of a step (the arrival's, inside the
  stream's) counts that step up to the moment of the write, from a copy,
  the timeline going on as it was. A record written after a later
  navigation began keeps the lines its last write gave it.
- **What it costs**: while it runs, readings of the clock at its hooks;
  past its last slice it stops, and its hooks cost a test of a flag. A
  cascade built while it ran keeps its clock for its life, so its updates
  go on counting their changes' marks (a few counters a change; the change
  is named only at a broad refusal) after the timeline has stopped.
  Without `diagnostics` it never starts: each hook is a test of a flag, a
  tagged asker a store putting back what it found, and libgarb, given no
  clock, counts nothing (a store of which mark is being made, per mark
  call).

### Where the thread goes, per reading (thread_reading.h)

The timeline stops after three minutes, and its slices name the loop's
steps but not the calls inside them. A page that grows heavier video by
video needs every reading said, however late, and a scripts step whose
time is more than its tasks' needs the rest named. So while yonder.conf
names a `diagnostics` directory, each reading adds five lines:

    thread reading 3: in 4900.0 ms the loop's steps took 4900.0 ms, busy 77%; scripts 1747.1 ms in 980 turns (a task found and run 820.4 ms 980 times, the rendering step after a task 640.2 ms 402 times, the pointer's events 210.0 ms 980 times, the other calls 76.5 ms 1960 times; inside: tasks 402 in 654.0 ms, layouts 3 in 120.0 ms, model rebuilds 402 in 590.1 ms, what tasks said 402 in 80.2 ms); waiting 1130.0 ms in 600 turns; ...
    slow turns reading 3: 9 of 6200 turns took 100 ms or more, 3900.0 ms in all; they began at 410, 5920, 11430, 16950, 22460, 27980, 33490, 39010, 44520 ms; the longest: (1) 680.2 ms from 16950 ms: scripts: the animations and the animation frames 600.1 ms, paint: the paint 50.0 ms, the other calls 30.1 ms; inside: tasks 2 in 610.0 ms, layouts 1 in 40.0 ms, drawing 1 in 45.0 ms; its longest task animation-frame 580.0 ms, forcing 1 layout in 40.0 ms; (2) ...
    timers reading 3: 380 timer tasks in 590.2 ms, from 12 sites; tick at the page:1:131: 300 tasks, 450.0 ms (each 1.5, the most 9.0); ...
    collector reading 3: 2 runs (2 asked by the allocation threshold, 0 of them at a threshold the limit lowered) in 160.0 ms, each 80.0 ms on average; walked 600000 objects, 300000 a run, and freed 7000 in cycles; the engine's heap 200.0 MiB before a run and 195.0 MiB after, on average; the next run waits for the engine's heap to reach 300.0 MiB; the script heap now 210.0 MiB of 512.0 MiB, 0 allocations refused at the limit; since the script began, the longest run 90.0 ms, the most walked in one 400000
    walks reading 3: 300 intersection steps walked 90000 observed targets, 300 a step, the most 310; the every-turn checks visited 1200 records in 6200 turns, the most in one 40; the timer list: 40 live now, 380 arms walked 7600 entries to find their places, 20 an arm; the binding holds 41000 values for the engine

(The numbers above are made up to show the shape.)

- **The steps are the timeline's**, and each is the sum of its CALLS: the
  loop names every call it makes (`yonder_tr_call_t`: the dispatcher's
  turn, the stream's, the coming page's; in scripts, the rendering step
  owed before a task, the fields flushed, a task found and run, the
  animations and the animation frames, the rendering step after a task,
  what the task asked of the window, the pointer's events; in the media
  step each of its turns; motion's ticks; each of upkeep's turns; the
  observers' calls; the paint and what the animations hear of it; and the
  turn's close: its bells, the look at leaving, the frame closed, the next
  moment scheduled). A call's time runs to the next call, so a step has no
  unnamed rest. Each call says how many times it was made, so a cost per
  turn can be read beside `nodes reading N`. Calls under a millisecond in
  the reading are summed as `the other calls`.
- **Inside a step**, wherever the call: its script tasks, layouts, model
  rebuilds, what the tasks said afterwards (the status line, the record's
  line, the audit) and drawing, each with a count. They may overlap: a
  layout a task forced is inside both.
- **The slow turns**: a TURN of the loop runs from the dispatcher's call
  to the next call of the dispatcher or of the wait, so its time is work
  and never sleep, and one of 100 ms or more (`TR_SLOW_TURN_MS`) is slow.
  The line gives how many of the turns that ended were slow and their
  time; when the first 48 began, in ms from the reading's start, so a
  stall on a beat shows as evenly spaced starts; and the six longest,
  whole: when each began, its four costliest calls of a millisecond or
  more by step (the rest summed, so the line's length has a bound), what ran
  inside it, and its longest task: a timer as
  `a timer set by` its site, the site as the timers line keeps it, and any
  other task by its kind and script as the timeline names it. A reading
  whose counter rate was not known when it began judges no turn and says
  so. A turn still under way when the
  line is written is not in it; one under way at a restart goes on as the
  next reading's.
- **Timers by site**: the timer tasks by the function that set them
  (libdom's `os64_dom_timer_sites`, on with page files): its name and
  where it is defined, a script by its address and an inline one as `the
  page`. Each site has its tasks, their time, each on average, the most,
  and the layouts they forced; the costliest `YONDER_TR_SITES_SHOWN` are
  shown and the rest summed. A timer set before the sites were asked, the
  binding's own, and the custom element reactions a timer turn runs
  instead of a timer are `with no site known`.
- **The collector**, from libjs's counts (`os64_js_collector`, which the
  engine keeps at every run with or without the ledger, patch 0047): the
  runs in the reading and those the allocation threshold asked for (and of
  them those at a threshold the limit lowered), their
  time, the GC objects walked and the objects, functions and modules freed
  from cycles, the engine's heap
  before and after a run, the threshold the next run waits for, the
  script heap now against its limit, and since the script began the
  longest run and the most one walked. Every run walks every GC object
  the page holds, its nodes' wrappers among them, so `a run` grows with
  what a page keeps alive. The engine starts a run only when an object is
  made past the threshold, which is half again the heap the last run left,
  held below the memory limit (patch 0048: lowered to the limit less a
  sixteenth, raised where that lowered it to a sixty-fourth above what the
  run left, then lowered to the limit less a 256th; such a run also waits
  for that 256th of growth, so the threshold the line prints can sit below
  the heap). The line says how many
  runs waited for a threshold the limit lowered, and how many allocations
  the limit refused: on a page that is truly full, the second rises while
  the runs stop.
- **The walks whose size the page sets**: the intersection steps and the
  observed targets they walked (every target of every observer, at each
  step where anything moved); the records the loop's every-turn checks
  visited (libdom's `os64_dom_checks_visited`: the wrapped images the
  image check polled, the canvases with a context the damage visit looked
  at), over the turns told and the most in one, which on a quiet page is
  0 however many wrappers it holds (a canvas the page draws on is
  visited until its drawing is painted); the timer list (kept in due order, so each
  arm, a set or an interval's re-arm, walks past the timers due before
  it), live now with the reading's arms and the entries they walked; and
  the values the binding holds for the engine (`os64_dom_registry_count`:
  wrappers, listeners, timers, observers), which every collector run
  walks.
- **A reading is the span between two**: the lines are written when the
  chord keeps a reading, and the counts start again then and when a page
  is shown. The call under way at a restart goes on as the next reading's
  first; with none under way (the first reading) the span begins at the
  first call. A page whose script was made again or let go since the
  reading began says its collector and timer list from their own start.
- **What it costs**: a read of the counter (`cycles`) and a few additions
  at each call, and one read of the checks' count at each turn's close;
  the sites' lookup at each `setTimeout`
  and `setInterval`; and nothing at all without `diagnostics` but a test
  of a flag at each call. The collector's counts are the engine's, kept
  always: one addition per object a run walks, two counter reads per run.
  The checks' count is libdom's, kept always too: one addition per check.
  libdom counts the timer list only while the sites are on.

### Slow Window tasks (slow_task.h and slow_observer.h)

With a usable diagnostics directory, the paint reading, slow turns and
load timeline carry extra detail beside their longest task if that task
lasted at least 100 ms. A long turn made of short tasks can have no such
detail. The name identifies the dispatch. It can cover several callbacks
and their promise reactions. Frames run on this Window thread too. A
message from a dedicated Worker measures delivery here.

**Elapsed time.** The fields after `task us` are in microseconds unless
otherwise marked. Selection includes setup before the first instrumented
entry, which can include constructing the runtime. Callback includes
delivery and execution. Finish covers checkpoints, including promise
jobs, and the tail after execution. A listener after a checkpoint resumes
callback time. Close measures native audio graph teardown excluding its
thread join. Join measures that wait separately. Other covers time with
no observed phase. These six fields partition elapsed time. Forced
layouts and the runtime's collector ticks overlap that partition. Runtime
deltas require the same instrumented runtime at both ends.

**Microtasks.** A task can drain several queues before returning. For
example, `microtasks 33 discarded 0 estimated us 53000 longest #3 40000`
means that the Window ran 33 ordinary jobs across its checkpoints and
discarded none as ineligible. They took about 53 ms together. The third
job accounted for about 40 ms. The ordinal counts executed jobs starting
at one. These include promise reactions and can include other engine jobs.
Grouped setup work and finalization tasks are separate.

The job clock surrounds execution, including any calls into the host.
A nested drain counts its jobs and leaves their time in the enclosing job.
Queue selection and checkpoint cleanup lie outside the measured calls.
Job time overlaps the six phases above. Two counter reads per outer job
are scaled by the dispatch's elapsed microseconds and counter ticks.
A backwards or inconsistent clock can leave the times unavailable. A
runtime created during the task can contribute jobs. Losing or replacing
an identified runtime makes the measurement unavailable.

**Script profile.** With `ledger = profile`, a slow task with eligible
samples also reports `profile polls`. These reuse the profiler's existing
interrupt checks and sampling period. The count `in jobs` is a subset.
The following three counts partition the samples.

- `bytecode` means the engine was on top of the ledger and the current
  frame identified a JavaScript function.
- `C frame` means the engine was on top with a non-bytecode frame. This
  can include a built-in or an unmarked host call.
- `other` covers missing frames and samples outside the engine category.

`busiest bytecode pair` counts the most observations of one function
and its immediate caller in this dispatch. `unplaced` counts bytecode
samples that could not be grouped, for example when the profile table
filled. The reading's script profile lists functions over a wider span.
A long operation can go without a poll. An absent poll summary gives no
evidence about the mix of work. Sample counts are neither durations nor
call counts. They can include the first 100 ms, before the separate
observer below starts sampling.

Without diagnostics, the job path skips the extra clock reads and
dispatch accounting. The ledger remains independently selectable. Its
profile table and lookup index use about 1.77 MiB of host memory per
profiled runtime. A plain ledger needs neither. The runtime allocates
this storage when profiling is first enabled, reuses it across readings
and releases it with the ledger. Sampling uses the existing engine polls
without allocating rows on the heap during a poll.

**Offline worker.** Each running segment ends at suspension or completion.
The frame count is the requested output length. Worker elapsed time runs
from its first quantum of the segment to publication of the transition.
It can include work on other graphs or descheduling. Deliberate pauses
and the wait for Window delivery fall outside it. It is separate from
the receiving task.

**Sampling.** One observer requests 50 ms waits while idle and 10 ms
waits while sampling. Dispatch can be late. After the
first 100 ms of a task, adjacent observations share their measured gap
equally, with an odd microsecond assigned to the later one. The prefix,
tail, missed intervals and gaps over 30 ms stay unsampled. Time outside a
known marker is unclassified. Fewer than two observations yield no
duration estimates. Periodic work can line up with the poll interval and
bias the estimates. A marker describes the enclosing operation even while
descheduled. Engine includes built-ins and compilation. Generic native
covers instrumented native calls and can include implicit script reentry.
GC marks cycle collection. Marker overflow contributes to unclassified
time. The ledger and its profile setting are independent of this observer.

**Thread CPU.** At startup the observer requires an unambiguous Window
thread ID. The first eligible poll and the end of a sampled task each
open that thread's procfs status. Offsets are the midpoints of the open
calls relative to task start. The final open follows the frozen task end.
The record gives the open widths and total read cost. Within this interval
charged time splits into user and system, with syscall and fault time
included in system when available. The remainder estimates off-CPU time,
which includes both blocked time and runnable time awaiting dispatch.
Kernel accounting can lag. Missing, inconsistent or ambiguous readings
leave the estimate unavailable. Neither the sample weights nor the CPU
interval should be added to elapsed time.

For a local check, open `/tests/pages/slow-tasks.html` with scripts,
modern mode, diagnostics and Web Audio enabled. Compare the page's
completion listener and promise continuation with the two render records.
The host observer suite also checks generation changes, sparse coverage,
counter validity and periodic sampling bias.

To check profile coverage, open `/tests/pages/profile-width.html` with
scripts, modern mode, diagnostics and `ledger = profile`. After PASS,
close the page. Check the final profile for the late `finalLoop` function,
more than 640 recorded pairs and zero unplaced samples. The workload
keeps 640 distinct functions alive. Sample counts vary with timing.

For a repeatable cost comparison, open `/tests/pages/task-cost.html`
with scripts and modern mode on. Compare the same page across builds
with both settings absent, with just a diagnostics directory, and with
that directory plus `ledger = profile`. Check for `PASS`. The page reports
animation frame gaps, then three rounds of arithmetic, promise chains,
string and regular expression work, and clock reads. The missed-frame
count assumes 60 Hz. These are elapsed times and can vary with scheduling.
A fast run can finish each dispatch below the reporting threshold.

Build the separate guest control with `tools/slow_observer/build_guest.sh`.
Run `/tests/slowcpu` to compare three busy intervals with three sleeps
while another thread stays busy. The last pair starts the observer with
more than one thread present. It should still sample but decline CPU
accounting. The test prints its verdict and exits.

### Built differently from the brief, and why

- **The sequence continues across runs.** A per-run sequence restarts at
  0001, and the second run into `/home/yonder/pages` would write over the
  first run's census, host for host. The first write of a run starts one
  past the highest `-NNNN.txt` already in the directory, so `ls` still
  lists in browse order across runs. Each load then CLAIMS its name as it
  begins (`yonder_diag_claim`, § The page kept, below): its file is made
  only where nothing is, and a number another yonder took meanwhile is
  passed over, so two yonders on one directory never write one name; a
  load that finds no name it can make in 64 has no file this time, and
  never writes over another's.
- **A load that never became a page has a file too**: no such file, a 404
  that was not a page, out of memory starting it, too busy to start. Each
  is `FAILED page: <the status line's sentence>`. "One file per page load"
  is read as one per load attempted, because those are the loads the
  status line used to lose.
- **The count is the last field, in parentheses, on every record line**,
  `(1)` included, so a census tally parses one shape.
- **The grep is exact, unanchored.** The verdict names only the tokens
  that have records (`verdict: 2 FAILED`, not `0 MISSING, 2 FAILED`), and
  DATA that spells a token has its second letter percent-encoded wherever
  it stands (`M%49SSING`, `F%41ILED`), in plain lines and in a record's
  kind, name, source and message alike. An address encoded that way spells
  the same address. So `grep -l MISSING` lists exactly the files with a
  MISSING record, and `grep -c FAILED` is the FAILED count, plus one for
  the verdict when there are any. A byte below 0x20, 0x7F and a backslash
  are written `\xHH` and `\\` on every line, so no message can begin a
  record line of its own. **The spelling is injective** (Codex on #326):
  a `%` of the data's own that a reader would take for part of a
  spelling, one beginning `%25` or one standing where `M%49SSING`'s or
  `F%41ILED`'s does, is written `%25`, so an address holding a literal
  `M%49SSING` is written `M%2549SSING` and reads back as itself, never as
  MISSING; every other `%` (`75%`, `%20`) is written as it is. A reader
  gets the data's bytes back by undoing `\\` and `\xHH`, then `M%49SSING`,
  `F%41ILED` and `%25` in one pass from the left (`tools/yonder_records.py`'s
  `unescape`, the replay's `rp_unescape`). Records written before this
  wrote a `%25` of their own as it was, so in those a literal `%25` reads
  back as `%`. **A `data:` address is shortened as a line is kept**
  (Chris, 2026-10-29), so for such a line the bytes back are the
  shortened ones: from the first `data:` that begins a word to its
  field's end, a run past 200 bytes keeps its first 100 and its last 40
  with `...(<n> more bytes)...` between. A data: URL is its document, so a
  module's name, a request's address or a failure's place can be
  kilobytes of percent-encoded script on one line. The page's own
  `address:` line is written whole, since a replay loads the page from it.
- **The kinds are** `global`, `member`, `asked-global` and `asked-member`
  (a page's question, apart from a read: § As built, patch 0063),
  `worker-global` and `worker-member` (the same two lines heard in a
  dedicated worker's realm, folded into its page's record when the worker
  ends; a member line filtered as the window's is), `script` (`module`), `element`,
  `css-property`, `css-at-rule`, `css-function`, `css-value` and `font`,
  and for pictures `picture-scheme` and `image`.
  `css-value` (Fable's round-one P3, ruled in by Chris) is `<property>:
  <words>` for a property libgarb reads, in two shapes. One is a
  declaration dropped though its value is bare words (`display: inline
  frob`). The other, worse because the page draws wrong, is a value read
  and laid out as something else: props.c's approximations,
  `display: flow-root`, `background-clip: text`, `conic-gradient`,
  `image-set`. A value holding a number or a string is the page's fault,
  and a prefixed word is a dialect. Fable's examples (`position: sticky`,
  `display: contents`, `overflow: clip`, `white-space: break-spaces`) are
  read and laid out today, so they correctly record nothing. A worker shows
  up as `MISSING global Worker`. A service worker registration is a
  property of `navigator`, so it is `MISSING member
  Navigator.serviceWorker`, and `FAILED` when called unguarded.
- **Every global miss is recorded, including a page's own**
  (`if (!window.myApp) window.myApp = {}` gives `MISSING global myApp`).
  At the engine's miss, a platform name and a page's name cannot be told
  apart. A list of platform names would be the known-names list over
  again, the one the brief refuses. A census across pages tells them
  apart, because a platform gap recurs on every site that uses it and a
  page's own name does not.
- **The census's first finding was `self`.** libdom did not define it,
  so `self.fetch` threw "self is not defined". libdom now defines `self`,
  `frames`, `parent` and `top` as the window (a window with no frames is
  all four), so `self.fetch` records `MISSING global fetch`.
- **A prefixed CSS name (`-webkit-…`) is not counted.** Every engine
  passes over every other engine's dialect, and counting them would bury
  the standard names a page needs under the prefixes it ships for one
  browser.
- **Which CSS functions count as missing** is decided against
  `kFunctionsRead` in `cascade.c`, the function names some reader there
  accepts. A dropped declaration naming only those was written wrong,
  which is the page's fault and not a gap.
- **The tree and the cascade are looked at on each write**, at arrival and
  at departure, as whole tallies that keep the larger count, so looking
  twice does not count twice. A sheet that came and went between the two
  is not seen. `iframe` is not on the elements list: libpage makes it a
  link.
- **The FAILED vocabulary**: `page` (reading or fetching it, or a rule
  the script binding keeps found broken: `FAILED page: an attribute left
  its element outside libdom`, libdom's `options.broken`), `layout`
  (out of memory, or the layout stopped partway), `style` (a cascade of
  the page's sheets and `style` attributes came up short, out of room or
  nested too deep, so part of its styles were not applied: a condition,
  one line however many of the page's cascades meet it, a staged
  rebuild's and a measurement's among them — but for a measurement of
  the stream's parse so far, which has no record of its own yet, so the
  page's own cascade at arrival says it if it is still short),
  `controls`, `scripts`
  (no memory for the host), `script <source name>`, `link refused`,
  `form refused`, `navigation`, and `cookies` (`FAILED cookies: left out
  of a request to <host> (N)`: a request of the page, its own or one it
  made, carried fewer of the jar's cookies than matched it, for want of
  room in the Cookie line; one line a host, and N is the most one request
  left out, not how many requests did, as a whole tally's MISSING count
  is the most it has seen. A load or a fetch names only the host of its
  hop that left out the most, so another host its redirects passed
  through that also left some out gets no line from it). A person's own form left invalid, a
  control the page disabled and a reset are libpage answers rather than
  failures, and stay off the record. An event or a timer task has no
  source name, so it gets a script line only when it fails.
- **A table holds 512 distinct lines.** Past that, the rest are counted on
  a plain line (`missing names not kept: 3`) in words that are neither
  token — each line once, however often it is asked for (a condition
  looked at each layout, a section written again whole), until room is
  found for it. Past 4,096 such lines, or with no memory to keep one's
  key, a line cannot be told from one counted already, so the count stands
  and the line says `, and more not counted`; a line that could not even
  be named for want of memory is said on its own line (`some lines not
  kept: no memory to name them`). A plain line whose latest value had no
  memory to keep says `no memory to write this line` rather than standing
  empty or keeping the value before it.
- **A failed write is said once a run**, in the log and on the status
  line. A `diagnostics` that is not a full path is logged and ignored.

### Proof

| Check | Result |
|---|---|
| libdom host (`tools/test_dom_host.sh`): eleven lookup forms, each heard or silent as it should be, `'fetch' in window` false as the oracle | 3,120 target-core and 17,766 sanitized checks, zero failures |
| `tools/test_js_prepare.py`: the series, line shifts, three context-drift refusals | 5 tests pass |
| `tools/test_js_engine_host.sh` | pass |
| libgarb host (`tools/test_garb_host.sh`): `tools/garb_corpus/skips.txt`, the cascade corpus unchanged, every allocation sweep | 5 skips pages and 18 cascade pages, zero failures |
| Scripted-page host (`tools/test_yonder_scripts_host.sh`): the brief's cases, the token scan across every file the cases wrote (a token only at the head of its own records, or on the verdict after a nonzero count), the setting absent and the parent missing | 2,526 checks, zero failures; the heap ends empty |
| Mutants (`tools/test_yonder_diag_mutants.py`): the brief's three and fifteen more | 18 caught, none missed. The first run missed a token leaking into a fact's value; the address that spells both tokens was written for it. Round one added the token in record data, the verdict naming an empty token, and the two `css-value` shapes |
| Guest (QEMU, ext2 root, desktop): `/tests/pages/diag.html`, Reload, files read host-side with `debugfs` | Badge `MISSING 7  FAILED 2`; the page reads `fetch: undefined, in window: false`; the arrival file has seven MISSING lines and one FAILED; the departure write adds the timer's FAILED; a second boot's first page is `-0002`, so the first run's `-0001` is kept. Not a P5 run |

### The page kept, and what a replay needs (Modern Web slice 0b, 2026-10-21)

REPLAY.md is the contract a kept page and a replay are held to, and
MODERN_WEB.md § Slice 0b, as built, says what was built against it; this
is what it added to the page file and beside it.

**`keep_pages = on`** in yonder.conf, beside `diagnostics =` (it keeps
nothing without it, and says so in the log), keeps each page next to its
file `<name>.txt`:

- `<name>.html`: the bytes as the parser was fed them, after the
  transfer's decoding and before the characters'. They are gathered in
  memory as the stream takes them and written when the parse has had them
  all, so a page let go before then keeps none of them.
- `<name>.d/`: each script and sheet the page fetched, as the window
  received it, in the order each came back: `<n>.js` (a script's decoded
  source), `<n>.css` (the bytes a sheet was parsed from). A fetch that
  failed is a line with no file.
- `<name>.d/index`, written whole again as it gains lines, each after the
  file it names. Its first line
  is `# yonder kept index 2`; more `#` lines say what the rest hold; every
  other line is `<n> TAB <kind> TAB` what that kind carries, numbered 1 to
  N in the order kept, a script's and a sheet's being `<url> TAB
  came|failed TAB <final> TAB <label> TAB <job>`, `<job>` the job's own
  identity (a script's token; a stylesheet's place in its page's table, a
  style preload's its place in the page's preloads with the top bit set,
  `yonder_diag_sheet_identity`), so a replay gives two jobs of one address
  each its own outcome. The index
  grows by kind (a `fetch` line, a `storage` image), and the version moves
  when a shape that exists changes (2 added `<job>`). Fonts and pictures are not
  kept, and the header says so.

**Each name is claimed as the load begins** (`yonder_diag_claim`): the
record's file is made where nothing is (os64_open's `x`), no
`<name>.html`, no `<name>.d` and no `<name>.net` may be there already, kept or not, and
with `keep_pages` the folder is then made; a number that fails any of
these is passed over for the next. So two yonders writing one directory,
a directory whose `.txt` was deleted and whose kept files were not, or a
keep-off load landing on a kept page's number, never pair a record with
another's kept files, and the bytes are never renamed over a `.html`
already there. A folder that kept nothing is removed when the record is
let go. The claim is what every write under the name takes
(`yonder_diag_claim_t`), so a record that could make none of 64 fresh
names has no claim: nothing of it is written, it is said once a run on
the status line and in the log, and no file of anyone else's is written
over. The claim writes a random nonce into its placeholder (`verdict:
unwritten <nonce>`) and every record it writes after (`claim: <nonce>`),
and the record's write proves the claimed file is still its own, by that
nonce, before replacing it: one gone, or claimed by another yonder after
it went, is not written over. A placeholder not known to be whole on
disk (no memory for it, a write or a close that failed) is therefore no
claim, since its name is not known to be this claim's: its file is
removed, or left as a file no reader takes for a page when the unlink
cannot remove it, and its number passed over.

A step of keeping that fails, or a fresh name whose folder cannot be
made, ends the keeping of that page,
is said once a run on the status line and in the log, and leaves the
plain line `kept: not whole: <why>` on the record: a step of keeping the
page failed, no memory to keep a piece of the page, no thread to write the
page, or the page is larger than is kept. The scripts and
sheets kept before it stay, and so do the page's bytes if they were
already on the disk.

**The lane that writes a kept page** (page_keeper.h; `keep_pages` off
makes none). The claim's folder apart, no file of a kept page is opened by
the window's thread: it hands each piece over, with a copy of the bytes,
and a thread that exists only while something waits writes what there is,
in the order asked, and rings the window. So a hundred sheets that arrive
together cost the window a hundred copies, and the disk a hundred files
and a few writes of the index.

| event | the kept page | the job | the record |
|---|---|---|---|
| a claim with `keep_pages`, its folder made | made, held by the record | | `kept lines: 0` |
| a claim with `keep_pages`, its folder refused, or no memory for the page or the lane | none | | `kept: not whole` |
| a chunk fed to the parser | | | gathered in the record's buffer; past 64 MiB, or with no memory for it, the page has failed and the buffer goes |
| the parser has had every byte | one more out | the buffer itself, handed over | |
| a sheet, script or module reaches the window, or has failed to come | one more out | one allocation: its line of the index, and a copy of its bytes | takes the next number |
| no memory for a job, or no thread for the lane | failed | let go | |
| the lane holds 64 MiB | | the window waits until the lane holds nothing, then the job goes | said once a run in the log |
| the thread takes what waits | | written in order, the index after each run of one page's jobs | |
| a write fails | failed | it and every later job of the page let go; another page's go on | |
| the record is written | read | | says what the disk holds: `kept lines:` the index's, `kept: whole` once the page's bytes are there and nothing has failed |
| the record is written with jobs out | read | | owed one more write, however many such writes there were |
| the lane's bell, none of an owed record's jobs out | read | | written once more, owed nothing |
| the record is let go owing nothing | freed | | freed |
| the record is let go owing a write | held | | parked; freed after that write |
| yonder leaves | freed | every one written | every owed record written, every parked one freed |

The owed write is the file and its two `kept` lines brought up to date: the
observations, the timeline and the messages are the milestone's that asked
too early. `exit_settled` counts a job out, a record parked and a record
owed a write as work, so a run that ends when yonder is quiet, as one that
ends when yonder has gone, leaves the folder whole and its record saying
so. A yonder that is KILLED loses what the lane still held; its record then
says fewer lines than were fetched, and is true of the disk. The lane's
rules are held by `tools/test_page_keeper_host.sh` (on threads, under
ThreadSanitizer and then ASan/UBSan, a refused allocation at each place one
is made; `--cost` measures what handing a piece over costs) and the
record's by the scripted-page host's `lane:` cases, which also require that
the window's thread opens no kept file; `tools/test_page_keeper_mutants.py`
breaks each.

**A replay does not reproduce what a fetch it never performs decided**:
pictures and fonts are not kept and never fetched in a replay. So yonder
writes those outcomes under kinds of their own, MISSING `image` (a fetched
picture's format) and FAILED `picture-fetch` and `font-fetch` (what a
fetch, or the bytes it brought, came to); a replay's record names those
kinds on a `REPLAY not reproduced:` line, and their lines are judged on
neither side of a comparison (`tools/yonder_corpus_diff.py`). A picture or
a font decided without a fetch (`MISSING picture-scheme`, `FAILED
picture` for an address refused or never asked for, `MISSING font`) is
reproduced and compared.

**What a record is when it cannot be judged.** A claimed name holds
`address: ...` and `verdict: unwritten` until the record replaces it, so a
yonder that dies after claiming leaves a file no reader judges or counts
(the census tally names it as damage), never a page that met nothing. And
a record that lost ANY line (no room in its tables, no memory to keep a
line or a value) says so with one marker, `REPLAY unjudged: lines lost`,
beside the counts of what went; a replay and the corpus diff take it as
unjudged, since the line it lost may be the one a change made, while the
tally counts the lines it kept. A record whose window changed under its
load says so the same way, `REPLAY unjudged: settings changed during the
load`: a setting it records that is not what the claim wrote when the
record is written (the agent, scripts on or off, the modern switch, zoom,
appearance, motion, animations, the script time limit), or a page laid
out in another view than the claim's. A replay cannot read one page in
two windows. A view that moves after the page arrived is not marked: it
also moves when yonder's own bars come and go, which a replay reproduces.
A page kept whole says `kept: whole`, the kept page a replay replays (one
of version 1, recorded before that fact, it assumes kept whole when its
bytes are beside it, and says so), and every record says `bytes: N`, what
the parser was fed, and every kept page's says `kept lines: N`, from 0
at its claim, how many lines its index holds: on the host nothing else
binds a record to its kept files (REPLAY.md § 3 states that as the rule,
and DECLINED.md's row "Kept bytes bound to their record by length" why
no digest binds them by content).

**The facts a replay rebuilds the head from**, on every page's record now:
`final address` (the response's, after its redirects; written when the
parse ends, so a page let go unshown has one too, and never again, so a
`pushState` in the page's `load` does not move it), `body` (`html`, `text` or `image`: what libway judged the
body to be), and for a page from the network `content-type` and `charset`
as the server named them (empty when it named none) and `encrypted`
(`yes`/`no`), and its `status` (`0` when its protocol has none). And the
page's other inputs, written at the claim as in force for the load,
first: `agent` (the User-Agent the window's requests carry), `clock` (the wall clock
in epoch milliseconds, which a script's `Date` starts from) and `tz` (the
zone it reads local time in: the `TZ` in force, or `<n>m`, the machine's
configured minutes east, when there is none); and, at the head, before
the parser is fed a byte, `cookies` (the jar's `document.cookie` string
then, for the final address and the transport it arrived over, with
every Set-Cookie of the head's own hops heard: libway's script door, so
never an HttpOnly cookie; one past 1 MiB, or with no memory to hold it,
is not written, and the record says it lost lines; a load that never had
a head has none). The jar can move after the head and before a script
reads it (a script's own `src` response, a sheet a script waits for, the
page still on screen, an expiry), and a replay sees none of that
(REPLAY.md § 3's jar row). A record that says any of
those four is of VERSION 2 (REPLAY.md § 3), and a replay requires all of
them; a kept page recorded before them is of version 1, and a replay of
it takes its cookies and clock from its harness, and its agent, zone and
any window input its record does not say from what the person running
it states (`--window`), saying which on its record (REPLAY.md § 3). Then
the window
it was read in: `modern` (`on`/`off`), `laid out at` (the view's `<width>x<height> px`,
again at arrival with ` in <n> ms`), `zoom` (per mille), `appearance`
(`light`/`dark`), `motion` (`full`/`reduce`), `animate` (`on`/`off`: whether
animations run),
`scripts` (`on`/`off`) and
`script seconds`. These, `TLS`, `kept` and `kept lines` have room of their
own (28 lines, counted apart from the 512 the other plain lines may take:
`yonder_diag_head_fact`), so
a page with more plain lines than that never loses one of these; it does
lose the others, and is unjudged. A replay requires every one of them its
page needs (a file's page has no status, type, charset or encryption)
rather than assume any, reads the page in the window they say, and reads
every line of the record by one grammar
(`tools/yonder_record_grammar.txt` holds its vectors). Every record
yonder writes ends with the line `end`, which both readers require of a
replay's record and of a kept page's record of version 2 (one that says
`kept:` or `kept lines:`); a kept page of version 1 may lack it, and its
`kept: whole`, written last, stands for it.

**The page's referrer policy** is a plain line each writing says again,
`referrer policy: no-referrer (its response said)`: the policy its requests
go under as it stands, and who said it (`its response said`, `a meta said`,
or `nothing said`, which is the default). Read it when a server refuses
what a page asks for: under `no-referrer` no `Referer` went. No replay
reads it.

**A script's line carries its evaluation time**: `script <address>: ran in
1520 us`, or `failed in ...`, the time `os64_js_run` took, compiling
included — or reading the script's kept bytecode instead, when it says
`ran in 80 us from its bytecode` (BYTECODE_CACHE.md). An event's or a
timer's task, and a script that never reached the engine (its fetch
failed), keep the plain `ran`/`failed`. QEMU's numbers are not a speed; the
P5's are.

**What a page's requests and modules cost** (2026-10-30, the measurement
BYTECODE_CACHE.md § 9's 7b was asked for): a script's request's line says
the body's bytes and the fetch's time, from its job's start to its answer —
`request GET <address>: 200 cors, 0 hops, 6718 bytes in 359 ms` — and the
page's module compiles are one line together, `modules compiled: 207 in
3167557 us, 8784400 bytes`, rewritten as each compiles (one line a module
would crowd a page of hundreds out of the record's facts). A module read
from its kept bytecode counts among them with its read's time, and the
line ends `, N from bytecode` when any was. A module the engine's own
loader compiles, a dynamic import's, is not in it. A request
the HTTP cache answered says so after its time (SCRIPT_CACHE.md): `, kept`
when it was served with nothing asked, `, confirmed` after a 304.

**Where an arrival went** (2026-10-30): beside `arrived after`, a
`navigation:` line gives performance.timing's milestones, each after the
navigation began — `navigation: first byte 410 ms, last byte 1630 ms,
parsed 2050 ms, DOMContentLoaded 6900 ms, load 7300 ms`: the document's
first and last bytes, its parse done, DOMContentLoaded (after the deferred
scripts and the module graphs have run), and load's end; `-` for one the
page never reached. It is how a page whose module costs fell to nothing
showed that its time was spent elsewhere. A request's line says, too, when
either is a millisecond or more, how long its job waited for a worker
(`, queued 840 ms`) and how long its answer then waited for the window
(`, heard 300 ms later`): time a request spent not being fetched.

**`yonder --exit-when-loaded <address>`** is the measuring run: yonder
leaves once the shown page has settled (streamed, its pictures and fonts
in, its record not owed, no script waiting) and no job has come back for
3 s, or after 2 minutes whatever the page is doing, and says which on its
way out. Leaving is the ordinary way out, so the page's record is written
whole. Started over ssh it opens its window on the machine's desktop as any
yonder does, and the shell has its prompt back when the record is written.

### The network record (NR, 2026-12-12)

**`diagnostics_network = on`** in yonder.conf, beside `diagnostics =` (it
keeps nothing without it, and says so in the log; off by default), keeps
each message a page's requests sent and what came back in `<name>.net/`
beside its record. **The folder holds what went over the wire as it went:
the Cookie a request carried, every Set-Cookie of an answer, a session's
keys, whatever was typed into a form.** Nothing of it is written anywhere
else: not the log, the status line or the record, which says only how
many messages were kept and where.

**What a message is.** Each request libfetch makes for the page, its
frames and their scripts: a document's and a frame document's (a form's
when it carries a body), a `fetch()`, an XHR, a beacon, a module, a classic
script, a sheet, a picture, a font, and a sound's or a video's bytes. Each hop of
a redirect is a message, and so is each CORS preflight; a request sent
again on a fresh connection, because the one it was sent on had closed,
is the same message, and its file says `twice`. An answer from the HTTP
cache, a `data:` and a `blob:` address send nothing and make none. The
tap is libfetch's (`os64_fetch_tap_t`, libfetch's fetch.h): it hears each
hop's request as libfetch wrote it, every field of the answer as read,
the decoded body's pieces, and how the hop ended, on the job's thread.

**The files.** `<nnnn>.txt` a message, numbered in the order the requests
began:

```
message: 2
asked by: fetch
asked: 412 ms after the navigation began
method: POST
address: https://a.test/api
sent: 415 ms, HTTP/1.1
answered: 470 ms, 55 ms after it was sent
ended: 471 ms, answered whole
> POST /api HTTP/1.1
> Host: a.test
> Cookie: sid=...
> Content-Type: application/json
> body: 12 bytes, shown whole
>| {"name":"x"}
< status: 200 OK
< Set-Cookie: sid=...; HttpOnly
< Content-Type: application/json
< body: 11 bytes, shown whole
<| {"ok":true}
end
```

An `after:` line ties a message to its request: `which redirected it
(redirect <n>)` for a hop after a redirect, `the same request asked
again` for a second one under one job (a validation, say), `which
redirected the request it is for` on a preflight of a redirected
request, and `the preflight in message <n>`. A head over HTTP/2 is its
fields, pseudo-fields first. A byte that is not text is `\xHH`, a
backslash `\\`. The answer's body is the decoded one, shown for a
`fetch()`, an XHR and a frame's document, and for the page's own document
unless `keep_pages` keeps it in `<name>.html`; any other is counted and
not shown, with the reason: a script's, a module's and a sheet's are kept
in `<name>.d` with `keep_pages`, and a picture's, a font's and a sound's
are not kept. The outcome is one of `answered whole`,
`redirected; its body was not read`, `a redirect, handed back to its
asker to follow or refuse` (a job that follows its own redirects, whose
next hop is the next message), `cancelled`, `ended early: <why>`,
`failed: <why>`, and, for one still out when the record is written,
`still under way when the record was written` or `the page left first`.

`index.txt` is `# yonder network record 1`, a line naming the columns,
then one line a message kept, tab-separated: its number, who asked
(`preflight ` before it for a preflight), the method, the address, the
outcome in short (`200`, `302 redirect`, `failed: <why>`), the bytes
sent and the bytes answered; and a last line, `# kept <n> of <m>; not
kept: ...`, counting what was not kept and why.

**The caps**, each counted when passed: 16 KiB shown of each body and 32
KiB of each head, the whole length said; 2,000 messages and 16 MiB a
folder, the index's 1 MiB room inside it (a message past them is not
written, and the index's last line counts it); a message's storage is
made when it begins and never grown, so no memory for it is counted too.

**The record's side.** A record keeping messages carries the head fact
`network: <n> messages kept in <name>.net, <n> not kept; it holds what
was sent and answered: cookies, session keys and whatever was typed into
a form` (in the head facts' room, so plain lines cannot push it out; a
plain fact to both readers), and each `request` line of a script's
request ends `, message <n>`, the message whose answer the page got.

**When it is written.** The window writes the folder each time it writes
the record, and between those, at most once a second, whenever a message
has ended or one more was not kept since it last wrote (the messages'
turn, `net_turn`, which a page that goes on asking after it arrived
needs: an ended message's storage waits for the write, and the index
counts what was not kept). A message whose file changed since it was
written is written again, whole, and a message that ended, or one still
out when the page leaves, is written a last time and its storage freed.
A message's index row is made with its file, from the same copy, so the
two agree; one whose write failed keeps the row of its last
good write. The index is written again whenever a row or a number on
its last line moved. The messages are
one NET object (`net_record.c`) shared by the window and the job threads
under one lock: a tap's call takes it to number a message and publish it
in the same hold and to copy what it heard into the message's storage,
the window takes it to copy a message out and writes the file after
letting it go; nothing but copying runs under it. Nothing is numbered
once the record's last write begins, so that write finds every message
there is, and a request still out keeps nothing more. A request's tap
outlives the request only while one of its messages is kept, so what the
NET holds is bounded by the caps; the NET is freed by the last of the
record and the requests to let it go.
`tools/test_yonder_net_record_host.sh` proves the object under
ThreadSanitizer and ASan, `test_yonder_fetch_job_host.sh` the taps through
a job, `test_yonder_scripts_host.sh` a page's, and
`tools/test_yonder_net_record_mutants.py` breaks each rule. A replay reads
none of it (REPLAY.md § 1).

## Batch 1: what the first census taught the instrument

Chris's first P5 census (google.com, danlegt.com, theoldnet.com and its
web.archive.org pages, suckless.org, man.openbsd.org, doc.cat-v.org,
duckduckgo.com, github.com; tallied in MODERN_WEB_CENSUS.md, bugs in
YONDER_BUGS.md) found three things a page asked for that the record could
not see, and three ways it told less than it could. A clean verdict is
now worth trusting.

- **A value read and laid out as something else is recorded.** `float`
  and `clear` join props.c's approximations (`MISSING css-value float:
  left`): libgarb reads them and libflow lays a float out in the flow, so
  suckless.org's sidebar page read clean while its text sat a page down.
  They leave the list the day floats are laid out. `@supports
  (float: left)` answers false meanwhile, which is what the list means. A
  float an HTML attribute asks for (`<img align=left>`) is not counted:
  it never reaches the cascade.
- **An HTTP error page is a failed load.** Every page from the network has
  a `status:` line, and one at 400 or above is `FAILED page: HTTP 429 Too
  Many Requests`; web.archive.org's rate-limit page read clean.
- **A picture in a format yonder does not decode is `MISSING image
  <format>`**, named by its first bytes (`yonder_diag_image_format`),
  with its address on a plain line. Bytes of no known format are
  `unknown`, never malformed; text that opens with a tag, UTF-16 or not,
  and is no SVG by its type or its first element is `FAILED picture-fetch`,
  `not a picture`. A picture that failed
  any other way is `FAILED picture-fetch` when its fetch decided it, and
  `FAILED picture` when it was never fetched (Batch 3; § The page kept).
- **A script is recorded by its whole address.** The engine's source name
  stops at OS64_JS_SOURCE_NAME_CAP (128); the host keeps each `src`
  script's address and the record names the task's script by it
  (`yonder_scripts_task_address`).
- **An old IE hack is a dialect**, like a prefixed name: a `css-value`
  word holding a control character (`display: none\9`) is not counted.
- **"not a function" names the method** (libjs patch 0009): a method a
  call fetched and found not callable is remembered, and a call reads
  `'bogus' is not a function` only when it is proved to be that fetch's
  call: same frame, slot and value, nothing but straight-line bytecode
  between the fetch and the call, and the fetched value never popped on
  the way. `o.bogus()` and `document.foo(1, el)` are named; a call whose
  arguments call or branch keeps the plain message, so a name is never
  told of another call (Quinn, #239, three rounds). A page sees the longer message, and nothing else changes.
- **`bytes:` was checked** after a P5 file matched the previous page's
  size exactly: two navigations in one window count their own bodies, and
  a case now guards it. The P5's match was most likely chance (the page
  varies around that size).

## Batch 2: what the census asked for most

The second census pass (danlegt.com, warpbox.dev, google.com again) put
three things at the top of the FAILED lines. None was new to the record;
each was a page dying on something that browsers have had since the 2000s.

- **An address is as long as 8 KiB** (url.h's OS64_URL_REF_MAX, the
  request line Apache and nginx take). The path, a resolved reference,
  libdom's OS64_DOM_URL_MAX, the request a fetch writes and the response
  line a `Location:` arrives on all follow it, so Google's 3,666-byte
  `/xjs/` bundle is fetched, and its record line names it whole.
- **`console` is the Console Standard's whole namespace** (libjs
  CONTRACT.md § Capabilities), not `log` alone: danlegt.com's
  `stamps.js` died on `console.assert`. Its lines go where `log`'s
  always went, the browser's standard output.
- **`querySelector` and `querySelectorAll`** (LIBDOM.md § Objects and
  collections), matched by libgarb's own selectors: they were ten of
  warpbox.dev's eleven failures and three of danlegt.com's seven. A
  selector that does not parse throws a SyntaxError naming it, so the
  record does too.
- **The rest of the classic DOM pages assume** (LIBDOM.md § The classic
  methods), which a census would only have found one script death at a
  time: `getElementsByClassName`/`ByName`, `matches`/`closest`,
  `append`/`prepend`/`before`/`after`/`replaceWith`/`remove`/
  `replaceChildren`, `contains`/`isConnected`, `insertAdjacent*`,
  `classList`, `dataset`, the attribute conveniences, and the reflected
  `hidden`, `lang`, `dir`, `tabIndex`, a script's `src` (wiki.osdev.org's
  Cloudflare loader set it and connected an empty script) and an anchor's
  and a link's `href`.

## Batch 3: what the census showed, and what a page needs to be read

- **An invisible control that is no field is not drawn** (Chris's ruling,
  POSITION.md ruling 6 amended): MediaWiki's menu checkbox, once #246 gave
  it its true size, was drawn as a band across every Vector page. Its
  widget stays and paints nothing (`unpainted_class`), so a click, its
  focus and Space still tick it, with the events a script listens for.
- **A frame stands in for its document**: an iframe or a frame is drawn as
  a pale panel naming where its document is, and a click there follows it
  (it always did; libpage makes a frame a link). The record counts
  `MISSING element iframe`, `frame` and `embed`; an object shows its
  fallback and is not counted. A frame a script inserts is the same
  stand-in, its `src` set as a property too since the frames row
  (LIBDOM.md § The frames row); a frame is never unsupported. A canvas
  stands in where scripting is on, "Canvas: not supported" in its corner
  inside a thin outline, with no panel: what is under a canvas shows.
- **A picture asked for by itself is shown** on a page of its own
  (YONDER.md § A picture asked for by itself), where it said "not a page".
- **`document.cookie`** (LIBDOM.md § The classic methods): MediaWiki's first
  inline script died reading it, and took the wiki's module loader with it.
- **Every picture that was not shown is named by its address**, and the
  file is written again when the page's last picture is in. Chris found
  that danlegt's status line said 81 of 82 while its record said
  `pictures: 82, 0 shown`: that was the arrival write, from before any
  picture had come, and the failed picture had no line naming it. Now a
  picture that would not fetch, came with an error, or would not decode
  is `FAILED picture-fetch: <address>: <why>`. The worker writes the why
  (`yonder_picture_t.why`): `HTTP 404`, `did not fetch (tls-failed)`,
  `could not be read`, `would not decode (malformed image)`. An error's
  body is no longer decoded as the picture: an HTML 404 page used to be
  counted as `MISSING image unknown`. A format yonder does not decode
  stays `MISSING image <format>`, with a plain line `picture <address>:
  svg, which yonder does not decode`. **Bytes that came and are no picture
  yonder shows are described after the why**
  (`yonder_picture_t.seen`): the media type the server gave them, cut at 48
  bytes, a control byte as `?` (a `blob:` picture's own type; `no type`
  for a file or a reply without one; left out for a `data:` picture, whose
  address opens with it), their length, and what the first of them are,
  whichever format failed:

  ```
  FAILED picture-fetch: https://b.test/x.png: would not decode (malformed image): type image/png, 5120 bytes, begins as webp (1)
  FAILED picture-fetch: https://b.test/y.png: not a picture: type text/html, 812 bytes, begins as html (1)
  picture https://b.test/z.jpg: avif, which yonder does not decode: type image/jpeg, 20480 bytes, begins as avif
  ```

  The names are `png`, `jpeg`, `gif`, `webp`, `bmp`, `ppm`, `ico`, `cur`,
  `tiff`, `avif`, `heif`, `jxl`, `svg`, `html`, `markup` (any other text
  that opens with a tag) and `unknown`; the bytes themselves are never in
  the record. **A PNG says what is wrong with it**, in a file of its own or
  inside an ICO: the decoder's word, then what the picture's header says it
  is, when that was read. One that is shown with rows missing has a plain
  line of its own, since its page is told that it loaded (PNG_FORMS.md):

  ```
  FAILED picture-fetch: https://b.test/x.png: would not decode (malformed image: chunk order, 16 x 16, 8-bit RGB): type image/png, 5120 bytes, begins as png (1)
  picture https://b.test/y.png: shown, not whole (truncated after 7 of 16 rows, 16 x 16, 8-bit RGB interlaced)
  ```

  Refused: `header`, `crc`, `chunk order` (also a picture with no pixels at
  all), `palette`, `unknown chunk`, `truncated`, `size`, `memory`,
  `animation` (an animation's frame that is not the picture's own).
  Not whole: `truncated` (the file ends), `deflate` (the compressed stream
  is broken), `zlib truncated` (its chunks end before it does), `crc`,
  `filter` (a row's first byte is none of the five filters), `too few rows`
  (the stream ends early). An interlaced picture's rows are counted through
  every pass. The line goes when another about the same picture (the memory
  kept) takes its place.

  One never handed to a worker is `FAILED picture` too (`no worker to
  fetch it`, `no memory to ask for it`, `the workers would not take it`),
  and one past the memory a page's pictures may keep is named on a plain
  line, since that is a limit kept and not a failure. A body yonder had no memory to hold reads `did not
  fetch (no-memory)`, never `(ok)`. A picture the page or its sheets name
  that never reaches the table is on the record too, ONCE however often a
  rebuild or a layout meets it (a set of them, `unasked_first`): one in a
  scheme nothing here fetches is `MISSING picture-scheme blob`, counted,
  and an address that was refused is `FAILED picture` as written, with
  the refusal. Met with no picture out, it writes the record then. A
  `data:` picture is decoded, not fetched, and fails as a fetched one does;
  one longer than 96 bytes is named by its opening and its length, the
  opening from 76 bytes down to 24 as what follows needs the room, so the
  line is not cut where a long `data:` run is (one with a very long
  frame's name may still be, in the middle).
  However the pictures settle, if one moved the page the record waits
  until the page is laid out again (`diag_pictures_in` leaves it
  `record_owed`, `pictures_settle` writes it), so it says what that
  layout came to. The
  `pictures:` line counts those (`not asked for`) and the ones a page left
  before they arrived (`still coming`). A layout that stopped partway is a
  condition, so it is one `FAILED layout` however often the file is
  written (`yonder_diag_failed_seen`). suckless.org's logo is an SVG; that
  is its "1 of 2".

- **A sheet that failed.** A linked, preloaded or imported sheet that will
  not style its page is `FAILED sheet: <address>: <why>`, the address
  without its query or fragment (`sheet_failed_note`), and a line the
  record did not have writes the record again:

  ```
  FAILED sheet: https://b.test/a.css: HTTP 404 (1)
  FAILED sheet: https://b.test/b.css: text/html, not CSS (1)
  FAILED sheet: http://b.test/c.css: refused: mixed content (1)
  ```

  The why is what the sheet's job came to (`yonder_sheet_t.why`): the
  status, the type it came as (`no type` for none), a refusal, or the
  fetch's own reason when nothing answered. One never handed to a worker
  says that. A failed sheet is asked for again at each rebuild, so the
  count is the times it failed. A preload has a line when its element is
  told `error`; one that came and is no CSS is told `load`, and the line
  is the sheet's that uses it. What became of a request the page itself
  gave up is no failure and has no line: its preload or link changed or
  removed before the answer, or the link disabled and enabled, which asks
  for it again; nor has one cancelled by a rebuild or a departure, whose
  answer never comes back. A file the page may not read has its
  `FAILED file` line alone. A frame's sheet is on its page's record, as
  its pictures are, without the frame's name.

- **A frame's pictures.** The `pictures:` line counts the page's own. Each
  frame that names a picture, one inside another included, has a line of
  its own after `frames:`, with the same counts:

  ```
  frame 2 pictures: 2, 1 shown, 1 could not be read, 0 past the memory kept, 0 still coming, 0 not asked for, in frame 2 of https://b.test
  FAILED picture-fetch: https://b.test/x.jpg: image fetch failed, in frame 2 of https://b.test (1)
  ```

  The number is the frame's place among all the frames the page has had,
  in the order they were made, so it stays one frame's for the page's
  life; a frame that is gone keeps the line it last had. The origin is its
  document's, `null` for a sandboxed frame without `allow-same-origin`. A
  picture of a frame's that fails or is refused is the same `FAILED` or
  `MISSING` line a page's own is, ended `, in frame <n> of <origin>`, and
  the badge counts it. A `FAILED` line's address is the picture's, cut as
  the page's is; the frame's own address is not repeated. A page with more
  than 24 such frames has lines for the first 24 and `frame pictures: <n>
  more frames with pictures`. What a frame's pictures cost to decode and
  keep, and a frame's sheets, are on no record (DEBTS.md). WHAT IT IS FOR:
  a page whose frame shows no pictures. `still coming` says they were asked
  for and did not arrive; `shown` with nothing to see says the bytes came
  and the page's script or layout did not use them; no line at all says
  the frame's document names none.
