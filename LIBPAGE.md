# LIBPAGE.md — a tree in, what the page MEANS out

*Written 2026-09-12 by Fable, for Opus to build, after the seven review
rounds of PR #98 (`wend`) and Chris's rulings of the same morning. The
name `libpage` is a placeholder until Chris settles it; nothing below
depends on the name.*

## The ruling

Three rulings, all Chris's, all 2026-09-12:

1. **This layer is built to the standard, whole, before a page asks.** The
   campaign's stance — implement a thing when something asks for one — stays
   for FEATURES (frames, table alignment, images in a text face). It never
   licensed a half-rule, and every P1 on PR #98 was a half-rule: a
   submitter's method honoured for `input` and not `button`, a disabled
   `fieldset` honoured on the visible walk and not the hidden one. The
   precedent is libhtml: built to the WHATWG algorithm with a pinned suite,
   and parsing was not the hard part BECAUSE of that. What a parsed page
   means gets the same treatment. The alternative is what the first weeks of
   the graphical browser would otherwise be: several stop-and-build-
   conformance rounds a day.
2. **JavaScript comes after the initial daily-driver graphical browser is
   done.** Not never. So nothing here may assume the tree never changes: the
   page model is DERIVED from the tree and can be rebuilt from it, and a
   person's edits are kept apart from the model so a rebuild does not lose
   them. A mutable DOM is the engine's problem on the day JS arrives; this
   library must merely not make that day worse.
3. **PR #98 takes this as a stacked PR**, both merging together. `wend`
   stops taking instance fixes; the three findings Opus predicted after round
   seven (`method=dialog`, `formmethod=dialog`, a disabled default button)
   are fixed here, at the one door, and nowhere else.

The design test for everything below: **where is the single place this rule
is decided?** Six sites computed "which submitter applies and what does it
impose" across two files of `wend`; nine P1s came through those six doors.
A rule with two implementation sites grows a third the next time the
surface grows. That is the whole diagnosis, and it is why this is a library
and not a tidier `render.c`.

## Where it sits

```
  face (wend today; the graphical browser later)   draws, edits, asks, navigates
  ─────────────────────────────────────────────── the seam ───────────────────
  libpage                                          what the page offers, and what
                                                   leaves the machine when it is used
  libhtml (the tree)   libos64 url (resolution)    below it
  libfetch                                         carries what libpage produces
```

- **Above the seam** is everything a face does with its own hands: draw the
  page in cells or pixels, take keystrokes, keep a history, ask a person a
  question. A face never decides what a control's value is, which form a
  control belongs to, or what a submission sends. It asks.
- **Below the seam**, libpage answers from the tree. It holds no history, no
  terminal, no window, and never asks a person anything: it states FACTS
  ("this request leaves an encrypted page for a plain one") and the face
  decides what to do with them. The confirm that saved passwords in three
  rounds stays a face concern; the fact it needs is libpage's.
- libhtml's tree exposes read-only views owned by its document; mutation
  goes through libhtml's verbs. libpage keeps
  pointers into it when ownership permits, and copies normalized values into
  model or state storage when needed. libos64's URL
  parser (`os64/url.h`) is the only URL code; libpage calls it and never
  re-implements a byte of it.
- libfetch carries the request body and content type libpage builds; the
  request owns those bytes through the synchronous fetch open. The corpus
  checks the bytes of all three enctypes independently of the transport.

Both faces link it. That is the point: the graphical browser inherits every
rule below byte for byte, because a form is submitted identically whether it
is drawn in cells or in pixels.

## What goes in

- **A document**: libhtml's `os64_html_document_t`, complete or refused
  (a refusal still yields a tree; libpage builds what there is and reports
  `incomplete`). Its `charset` is the document's encoding, which the
  entry-list encoding falls back to.
- **The document's URL**: where the page CAME FROM — libfetch's final `url`
  after redirects, with a scheme-default port handed over as 0 the way
  `os64/url.h` asks. This is the address that decides whether a request is
  a downgrade, and it is NOT the base URL: a page can move its base to
  `http://` with `<base href>` while the page that collected the values
  stays encrypted (round 2). Two addresses, two jobs, never conflated.
- **Edits**, later: what a person typed into a box, ticked, or chose. These
  are the standard's "dirty value" and they live in libpage, keyed by the
  control, because "an untouched value goes out as the page's own bytes,
  only a change is stored" (round 1) is a rule about what leaves the
  machine, not about drawing.

## What comes out

**The page model**, built in tree order through dependency-ordered passes, each item
carrying the `os64_html_node_t *` it came from so a face can find its own
geometry for it. Faces render nodes; libpage never learns about rows,
cells or pixels.

- **Links**: every `a` and `area` with an `href`, and every `frame` and
  `iframe` whose `src` names something (a face that cannot draw a
  document inside a document offers each as a destination; an empty or
  blank `src` is the blank page, which is nowhere to go), resolved
  against the base;
  whether the reference asked for a fragment at all (the text cannot tell
  `href="#"` from `href=""`); whether it names THIS document (a move, not a
  fetch).
- **Images**: every `img` and `input type=image` whose `src` names something,
  with the `src` resolved against the base and the `alt` as written (NULL
  when absent — `alt=""` says "decoration" and absence says nothing). An
  empty or blank `src` is not listed: such an image is drawn broken rather
  than fetching the page it sits on as a picture — the standard's rule
  for the empty string, and browsers' for white space. Where a picture comes
  from is a fact about the page; how big it is stays on the node, for
  whoever lays the page out (LAYOUT.md).
- **Backgrounds**: every `body`, `table`, `thead`, `tbody`, `tfoot`, `tr`,
  `td` and `th` whose `background` attribute is not empty — the Rendering
  chapter's `background-image` for the old web — with the address resolved
  against the base, for the reason a picture's is. The attribute on any
  other element is nobody's, and is not listed. A face with nowhere to put
  a picture behind text (wend) reads none of them.
- **Style sheets**: every `style` element and every `link` whose `rel`
  holds `stylesheet` and not `alternate`, in document order — the order
  the cascade ranks them in (GARB.md) — a link's `href` resolved against
  the base, `media` as written. A `type` other than CSS, a `disabled`
  link and an `href` that is empty or white space are not listed; an SVG
  `style` is SVG's.
- **Anchors**: every `id` and every old-style `<a name>`, the names a
  fragment is matched against: the fragment as the address spells it, then
  its percent-decoding (HTML's two tries; round 7: a heading with a space
  in its name is reached by the second).
- **Forms**: every `form`, with its `id`, its resolved action (or the
  refusal: unresolvable, too long), its method, its enctype, its
  `accept-charset`, its `novalidate`, and its listed controls.
- **Controls**: every submittable element — `input` of every type, `button`,
  `select` with its `option`s and `optgroup`s, `textarea` — with its form
  owner, its name, its value as the standard defines it after sanitization,
  its disabled state (own attribute, or a disabled `fieldset` ancestor
  outside that fieldset's first `legend`), its `readonly`, whether it sits
  under a `hidden` attribute (drawn nowhere, still submitted), and for
  buttons which submitter overrides it carries.
- **A declared refresh**: the `meta` pragma that asks to send a reader
  somewhere with no redirect and no script, with its delay, its resolved
  address, and whether that address is the page it was declared on.
- **The base**: the first `base` with an `href`, wherever libhtml kept it —
  the body too, since libhtml leaves a misplaced one where it found it
  (round 7) — an EMPTY href included, because `<base href="">` resolves to
  the document URL and outranks a later base (round 5).

**Requests**, from the one door. Activating something yields exactly one of:

- `NAVIGATE` — a URL (with the fragment the reference or action asked for
  carried separately, since an address cannot hold it), a method, an
  enctype, and for POST a body; plus the FACTS a face must know before it
  sends: `downgrade` (the document is `https` and this request is not),
  `leaves_machine` (an http/https navigation, as opposed to a `mailto:` or
  `data:` the face handles some other way).
- `FRAGMENT` — a move inside this document to a named anchor, or to the
  top for `#` and for `#top` when nothing claims the name. No fetch.
- `NOTHING` — the standard says a browser does nothing: a `dialog` method
  (the form closes a dialog and sends nothing to any server), a disabled
  default button on implicit submission, an implicit submission blocked by
  two or more text-like fields when the form has no submit button, a
  disabled control activated.
- `REFUSED`, by name — an action that does not resolve, a URL longer than
  an address may be, a scheme this browser does not navigate. A refusal is a
  verdict, not a fallback: an action too long to resolve was once sent to
  the page's own host instead, which is a different host to be wrong about
  (round 7).

The face gets one enum and one struct, and the wire never sees anything the
door did not produce.

## The rules, by family

Each family names its section of the standard, the single function that
decides it, and the finding that taught it. The corpus (below) is organised
by these families, and coverage is counted per family.

**A. The base and reference resolution** (§4.2.3 `base`, URL §5). One
door: `page_resolve(page, ref, out, &asked_fragment)`. First `base` with an
`href` wins, empty included; a relative reference resolves against it; an
EMPTY reference names the document itself (every reload link on the old
web, round 3); a scheme-default port is never spelled into a link (the
`:443` finding); a reference that does not resolve or does not fit is a
refusal, never a fallback. Fragment-only references never fetch. What a
page WRITES in a reference is percent-encoded part by part before it
resolves, as the URL Standard's parser does and every browser follows: a
path in UTF-8 (controls, space, `"<>`\`{}` and anything past ASCII), a
query in the document's encoding (a windows-1252 page's query is
windows-1252, and a character it cannot hold is `&#NNN;`, escaped), a
fragment in UTF-8 with the URL parser's fragment set escaped (controls,
space, `"<>` and the backtick, and anything past ASCII), an escape the page
wrote kept as written. An opaque address (`mailto:`,
`data:`, `javascript:`) keeps its punctuation and spaces. `os64/url.h`
refuses such bytes, rightly, for an address a PERSON types — the page's
rule lives here. So does the reading of `file:///path`: its EMPTY host is
url.h's "no host", but the URL Standard reads it as this machine, so a
page read from disk resolves its references beside it and they keep the
empty host. `os64_page_url_absolute` applies the file-host rule to an
address a page's resource names in turn — a style sheet's `@import` — but
not the encoding rule above it: an `@import` of a name past ASCII is
refused where a link to it is encoded and followed. `os64_page_resolve_in`
applies ALL of it, for an address a script names (a `src`, a `location`
ask): the document's own steps, its base as the tree stands now, on a
scratch page with no model, so a script and a link in one document can
never disagree about where an address goes. With no document (a script's
`new URL`), it takes no `<base href>`, and a query is UTF-8. An absolute
reference resolved with nothing to resolve against still has its dot
segments removed. `os64_page_resolve_in_alloc` is the same answer in
memory of its own, and spells an opaque `data:` URL at any length, by the
same cleaning and a lowercase scheme: a `data:` URL carries its document in
itself, so it may be longer than the 8 KiB an address is held to (a page's
module written as one). The model's pictures follow the same rule: an
image's `src` and a `background` attribute keep a `data:` address whole
past that limit (`p_resolve_picture`), because a search page's inline
thumbnails run past it; links and forms do not, since the address of a page
is a different thing to hand on. Two more answers come off the
same kind of scratch page, for a document still being parsed, so they
cannot disagree with the model that will be built when it ends:
`os64_page_sheets_in` lists the sheets the tree names by the model's own
rule and order (one predicate, `os64_page_names_sheet`, serves both, and the host
suite holds the walk against the model on the corpus), and
`os64_page_base_in` answers the base a model would have, which a `style`
element's `@import` resolves against.

**B. Form owner** (§4.10.17.3). One door: `page_form_owner(page, control)`,
settled ONCE for every control after the walk and before anything asks, so
a question during rendering is answerable (round 7's structural miss). The
`form=` attribute names a form by `id` anywhere in the document; a name that
matches no form leaves the control in NO form, not the nearest one (round
4); otherwise libhtml's `form_owner` insertion record takes precedence over
nearest `form` ancestry. Table parsing can leave a form empty while controls
in its table rows belong to it. The B7 corpus cases cover explicit and
implicit submission through that parser association; `form=` still wins.

**C. The submitter** (§4.10.21.2, §4.10.21.3 implicit submission). One
door: `page_submitter(page, form, activated)` → the submitter element or
none, and `page_submitter_overrides(submitter)` → the effective action,
method, enctype, novalidate. Both `input type=submit|image` and `button`
(whose default type IS submit) are submitters, through the same code — the
crash on Wikipedia's Search was this rule finished for one element type
(round 3). Explicit activation names the submitter. Implicit submission
(Enter in a box) fires the form's DEFAULT BUTTON: the first submit control
in tree order whose owner is that form, wherever it stands — inside a
`hidden` subtree (round 6), out of reach of any cursor, bound by `form=`
from document scope (round 7). If that button is disabled, NOTHING. If the
form has no submit control at all: NOTHING when more than one field blocks
implicit submission (an `input` whose type is text, search, url, tel,
email, password, number or one of the date types — `readonly` does not
exempt one; `wend`'s own rule that only a form with one thing left to
answer sends itself is a face's patience layered on top, not this one),
otherwise the form submits with itself as submitter and no overrides. A submitter's own `formaction` (presence
recorded apart from the string — `formaction=""` is the page, round 4),
`formmethod`, `formenctype`, `formnovalidate` overrule the form's.

**D. Constructing the entry list** (§4.10.21.4). One door:
`page_entry_list(page, form, submitter, &entries)`. Tree order — visible
controls and `type=hidden` and everything under a `hidden` attribute in ONE
list, because the order is what a server sees exactly when two controls
share a name (the truth pass, round 5). Skipped: a control with a
`datalist` ancestor; a disabled one (own attribute, disabled `fieldset`
ancestry with the first-`legend` exception, on every path — round 7 found
the hidden path without it); a submit control that is not the submitter;
an unchecked checkbox or radio; a control with no name unless it is an
image button. A `select` contributes every selected option that is not
disabled (own attribute or its `optgroup`'s), `multiple` or not; the
option's value is its `value` attribute or its text. A checkbox or radio
with no `value` attribute sends `on`; `value=""` sends the empty string
(round 5). A radio GROUP is one name under one OWNER, searched over the
whole document (round 7), and a nameless radio is in no group. An image
button sends `name.x` and `name.y`, or `x` and `y` when it has no name
(round 7), never its value. A `file` input sends its filename, empty when
no file. A hidden input named `_charset_` sends the selected encoding's
name whatever its `value` attribute says (round 7 found it going out
empty). `dirname` appends the control's DIRECTIONALITY as the standard
defines it: `dir=ltr` or `rtl` on the control or the nearest ancestor that
says; `dir=auto` decided by the value's first strong character (an R or AL
before any L means `rtl`); `ltr` when nothing decides. The Bidi_Class
ranges that needs are GENERATED, not written (the 2026-09-12 entry on
Q5). A `readonly` control IS sent; `readonly` means nothing on
ticks and lists (round 7). Every name and value has its line breaks
normalised to CRLF before encoding (round 5's `%0A`).

**E. The encoding** (§4.10.21.7-9). One door: `page_encode(entries,
enctype, encoding, &bytes)`. The encoding is the first label in the form's
`accept-charset` that names an encoding libhtml supports — asked of
libhtml's OWN label lookup (issue #99 asks it to export the one it has;
a second copy of that table is the thing this library exists to stop) —
else the document's encoding, else UTF-8; then the standard's output-
encoding step turns either UTF-16 into UTF-8, so what can actually leave
is UTF-8 or windows-1252. Values are held as UTF-8 (the tree's text and
the dirty value alike) and encoded at serialisation: UTF-8 as they are;
windows-1252 through the encoder libhtml exports from the same table its
decoder reads (issue #99 again); and a code point the encoding cannot
hold becomes a numeric character reference `&#NNN;` — the standard's
`html` error mode — whose `&`, `#` and `;` are then percent-encoded like
any other byte, so it reads `%26%231234%3B` on the wire. That last step
is the classic mistake and has its own corpus case. Three serialisers, each the
standard's: `application/x-www-form-urlencoded` (the safe set is
alphanumerics and `*-._`; space is `+`; everything else percent-encoded
from the selected encoding); `multipart/form-data` (RFC 7578 — a
boundary, one part per entry, a file part carries `filename`);
`text/plain` (`name=value` lines, CRLF). An invalid `enctype` or
`formenctype` is urlencoded, which is what the standard says an invalid
value means. The body is built for POST and passed unchanged to libfetch; the corpus
checks the bytes of each enctype.

**F. Method, action, and where the data goes** (§4.10.21.3 steps 17-22).
One door: `page_activate` (below) applies the standard's table. Method is
`get`, `post`, or `dialog`; an invalid or absent method is `get`. `dialog`
is NOTHING — the form closes a dialog and no server hears of it; a
`formmethod=dialog` is the same NOTHING through the submitter's door. The
action is resolved through family A; absent or empty means the document
URL. Then by scheme and method: `http`/`https` GET replaces the action's
query with the urlencoded entry list and keeps the action's fragment (a
form's `#name` was once dropped where a link's was kept, round 2); POST
carries the body with the enctype's content type. The standard's table
for the rest: `data:` GET mutates the query like http; `data:` POST,
`ftp:` and `javascript:` (both methods) navigate to the action with no
data at all; `mailto:` GET puts the entry list in the header query and
`mailto:` POST puts it in the body. Anything else is a refusal by name.

**G. Links and fragment navigation** (§4.6, §7.4.2.2). One door:
`page_activate` on a link. The resolved URL compared to the document URL
WITHOUT fragment decides fetch or move; `#` is the top; `#top` is the top
when no anchor claims it; a match is made against the fragment as spelled,
then decoded.

**H. Value sanitization** (§4.10.5.1, per input type). One door:
`page_control_value(control)`, which every other family calls and nothing
else reads the attribute behind. Draft one: the single-line types (`text`,
`search`, `tel`, `password`) with line breaks removed, which is the
standard's sanitization for them; `url` and `email` with line breaks
removed and surrounding whitespace stripped; `hidden` and `textarea`
verbatim (then the line-break rule of D at submission); `number` and the
date family sanitised to the empty string when the value does not parse
as the type requires; `checkbox`/`radio`/`submit`/`image`/`button` as D
says. Anything not listed is `text`, which is the
standard's own fallback for an unknown type. The number and date types'
values are also numbers, both ways (0f's P5): `os64_page_node_value_as`
reads one as family I's judge does, `os64_page_node_set_value_as` spells
a number as the type's string and sets it (empty for one the type cannot
spell, a date outside years 1 to 275760), and `os64_page_node_step` is
`stepUp` and `stepDown`, in exact decimal over min, max and step as the
judge reads them.

**I. Constraint validation** (§4.10.20). One door: `page_validate(page,
form, submitter)`, run before the entry list unless the form's `novalidate`
or the submitter's `formnovalidate` says not to. A form that does not
validate is NOTHING, with the first failing control reported so a face can
put the cursor on it. It asks, control by control, the judge a script's
`validity` asks too (`os64_page_node_validity`, 0f's P4): from the node
and the live state, so a control no model holds is judged as well. The
judge says `required` (empty field, a required group with nothing ticked
— a radio with no name is in no group — a list whose only pick is its
placeholder, an unticked box), the typed values (`email` and its lists,
`url`), `maxlength`/`minlength` on a person's dirty value, `min`, `max`
and `step` over the value read as a number (a date as milliseconds, a
month as months since 1970, a week as its Monday, a time as milliseconds
since midnight; a time whose max is below its min wraps past midnight),
the step judged in exact decimal from its base (the min, else the value
attribute, else the type's default), a person's text a number or date
type could not hold, and a custom message.
`pattern` is the engine's regular expression, so the caller matches it;
the model's own submission has none, and judges no pattern. A
submission the page's scripts already validated, before its submit event,
says so (`os64_page_activate_validated`) and is not validated again, as
HTML validates once; any other (scripts off, the Modern Web switch off,
no runtime yet, an image button) is validated here without its pattern,
except a form that submits itself (`form.submit()`, which validates
nothing; and `requestSubmit()` with no submitter, which the binding
validated with the switch on and nothing validates with it off).
**Booked**: that pattern (DEBTS.md § libpage).

**K. The navigation a document declares** (the `refresh` pragma directive
and its shared declarative refresh steps). One door:
`os64_page_refresh(page)` → the refresh the page asks for, or none.
`<meta http-equiv="refresh" content="0;URL=...">` is the only way a page can
send a reader somewhere with no server redirect and no script, which is why
it is still everywhere — and why a page that draws to NOTHING is not a page
with nothing to say. DuckDuckGo's HTML results wrap every link in a click
logger that answers 200 with a script for a browser that runs one and this
for a browser that does not; we are the reader that fallback was written
for, and `noscript`'s contents are already in the tree for exactly that
reason. THE GRAMMAR IS WRITTEN AS THE STANDARD WRITES IT, jumps included:
the `url` keyword is scanned a letter at a time and left at three different
points, each keeping a DIFFERENT candidate address, so `content="0;used=x"`
asks for an address called `used=x`. A tidier parser is one that disagrees
with every browser. The first VALID pragma in tree order wins and an invalid
one declares nothing, which is what leaves a later one free to. An address
that will not resolve abandons the whole pragma rather than refreshing
somewhere else. Following it goes through the SAME door a link does, so the
request carries `downgrade` and `leaves_machine` — and that matters more
here than for a link, because this hop is invisible to the fetch: libfetch
judges the redirects inside one fetch and this is a new fetch that starts
where the page said.

**J. Facts, not questions.** Every request carries `downgrade` and
`leaves_machine`. libpage never confirms anything; the face's confirm —
and the type-ahead discipline that kept a queued `y` from answering it
(rounds 2 and 5) — stay above the seam, because they are about a person and
a terminal, not about a page.

## The one door

```c
typedef struct os64_page os64_page_t;

os64_page_t *os64_page_build(const os64_html_document_t *doc,
                             const char *document_url,
                             const os64_page_options_t *opt,
                             os64_page_state_t *state); // opt/state NULL = defaults/private
void         os64_page_free(os64_page_t *page);

// The model, by index, in tree order. Every item names its node — AND THE
// NODE NAMES ITS ITEM, settled at build. The face draws by walking the tree
// and must ask "which control is this node?"; a face keeping its own
// counter would be a second walk skipping different subtrees, which is the
// two-sites failure wearing a hat.
int32_t                  os64_page_nlinks(const os64_page_t *);
const os64_page_link_t  *os64_page_link(const os64_page_t *, int32_t i);
int32_t                  os64_page_link_for(const os64_page_t *, const os64_html_node_t *);    // -1: not a link
int32_t                  os64_page_nforms(const os64_page_t *);
const os64_page_form_t  *os64_page_form(const os64_page_t *, int32_t i);
int32_t                  os64_page_ncontrols(const os64_page_t *);
const os64_page_control_t *os64_page_control(const os64_page_t *, int32_t i);
int32_t                  os64_page_control_for(const os64_page_t *, const os64_html_node_t *); // -1: not a control
const os64_html_node_t  *os64_page_anchor(const os64_page_t *, const char *name); // exact lookup of a name as given; NULL if absent or incomplete
os64_page_reason_t os64_page_resolve_fragment(const os64_page_t *, const char *, const os64_html_node_t **); // navigation result, including top and refusal

// Live values belong to shared node state. A resize does not rebuild the
// width-independent model; a document mutation does.
os64_page_state_t *os64_page_state_create(os64_html_document_t *, size_t max_bytes);
void os64_page_state_free(os64_page_state_t *);
os64_page_t *os64_page_rebuild(const os64_page_t *old);
// A person's edits retain the model's control-index entrance.
int64_t os64_page_set_text(os64_page_t *, int32_t control, const char *utf8, size_t len);
int64_t os64_page_set_checked(os64_page_t *, int32_t control, bool on);   // a radio unticks its group
int64_t os64_page_set_chosen(os64_page_t *, int32_t control, int32_t option, bool on);
// Put a form back the way the page wrote it, which is what a reset button
// does: the door reports one as NOTHING with a RESET reason and a face that
// draws the button calls this, the same split as the downgrade confirm.
int64_t os64_page_reset(os64_page_t *, int32_t form);

// The navigation the DOCUMENT declares (family K), or NULL for a page that
// declares none. Followed through the door like anything else.
const os64_page_refresh_t *os64_page_refresh(const os64_page_t *);

// THE DOOR. `what` is a link, a submit control, an implicit submission from
// a control (Enter in a box), or the refresh the page declared. Everything
// in families B-K runs here and nowhere else. The request owns its bytes
// whatever the verdict; free it.
typedef enum { OS64_PAGE_NAVIGATE, OS64_PAGE_FRAGMENT, OS64_PAGE_NOTHING, OS64_PAGE_REFUSED } os64_page_verdict_t;
os64_page_verdict_t os64_page_activate(const os64_page_t *, os64_page_what_t what,
                                       os64_page_request_t *out);
void os64_page_request_free(os64_page_request_t *);
```

`os64_page_request_t` carries: the URL and its fragment; `method`;
`enctype` and the content type it implies; `body`/`body_len` for POST;
`downgrade`; `leaves_machine`; and for NOTHING and REFUSED a `reason` from
one enum with one value per rule that can say no (`DIALOG`,
`DEFAULT_BUTTON_DISABLED`, `IMPLICIT_BLOCKED`, `INVALID` with the control,
`BAD_ACTION`, `TOO_LONG`, `SCHEME`). A face renders reasons; it never
invents one.

Everything is pure computation over the tree: no I/O, no syscalls, no
terminal, no allocation that is not accounted for (the allocation-failure
sweep runs here as it runs in libhtml).

## Bounds

- **No question is asked once per control.** A page is an attacker's lever,
  and libhtml's size limit is the attacker's budget, so anything answered
  per control must not cost the size of the page. Radio groups are chained
  and linked at build, and validation judges each group once; a disabled
  fieldset's first legend is found once, as the walk enters it; a
  `dir=auto` element's direction is found once per submission. The host
  suite builds and submits one page carrying tens of thousands of each.
- **The forms table is swept once**, at build, so `form=` is answerable
  during the walk.
- **Sizes ride libhtml's.** A page libhtml accepted is a page libpage
  builds; a URL that does not fit `OS64_URL_*` is a refusal at family A;
  a body that would exceed a stated `max_body` is a refusal at family E.
- **Nothing here blocks.** A face that wants to cancel cancels its fetch;
  libpage has nothing to cancel.

## Fragment and geometry handoff

`os64_page_resolve_fragment` selects a destination node from the fragment
as the address spells it, then from its percent-decoding (HTML § Find a
potential indicated element). IDs take precedence over legacy names, with
tree order breaking ties within each group. A decoding that holds a NUL
names nothing, because no name holds one; the prefix is never a substitute
target. Opaque URLs lowercase their scheme while preserving
payload bytes and case. Failure to retain the canonical document URL fails
construction, so an unnormalized fallback cannot turn a local move into a
fetch. An empty fragment means the top; a decoding that is `top` in any
case is a fallback only when no node claims either spelling. A nonempty lookup
on an incomplete model refuses with `NO_MEMORY`, because even a positive
partial-index match might have lost to an omitted ID. The older
`os64_page_anchor` lookup returns NULL on incomplete models; navigation uses
the reason-bearing resolver.

Wend records source-node rows during rendering and rebuilds that geometry
at each width. It consumes the node supplied by same-document activation;
after a fetch it resolves the full request-owned fragment against the new
model. Request strings outlive destruction of the source view. Geometry
lookup neither compares names nor chooses a fallback. Hidden, omitted, or
unrendered targets have no row, and incomplete rendering refuses geometry
lookup; those cases preserve the reader's position. Empty rendered elements
bind to the next opened row, or the final row at document end. Inert element
kinds such as `area`, metadata and column declarations do not get geometry;
neither do images rendered as empty alt text or frames without a destination.

A refresh candidate that cannot be retained because allocation failed stays
published with `NO_MEMORY`. Later pragmas cannot replace it. Invalid or
unrepresentable addresses still declare no refresh. Wend reports a retained
refusal before inspecting the candidate's delay or displaying its URL.

Links, frames, refreshes and form submissions all use this handoff: a
frame is a link the model resolves, and a form's `#name` rides the request
exactly as a link's does.

HTTP, HTTPS and FTP form targets must parse with the project's hierarchical
URL grammar before entry-list construction. This check covers explicit
actions, submitter overrides, and fallback document URLs. Authority-less
spellings such as `http:foo` are refused, rather than repaired using the full
URL Standard's special-scheme rules.

The `max_body` option bounds HTTP POST bodies. Entry lists carried in URLs
(GET and mail POST) use the URL ceiling and return `TOO_LONG`, including
expansion and the final action/query combination. Effective readonly is
published only for applicable control types; validation consumes that same
flag. Reset and inert buttons are barred, while submit and image buttons
are not barred solely for their type. Directionality walks scoped text,
excluding bidi isolation and defined-dir subtrees, and uses current control
values where the HTML auto-directionality algorithm calls for them.

## Control state and allocation failure

Construction sanitizes defaults, settles radio groups by name and form
owner, and normalizes select defaults before capturing the reset answer.
Live control state belongs to `os64_page_state_t`, keyed by control node
and by each option node. It retains normalized checkedness/selectedness,
their attribute defaults and dirty flags, dirty text and default-value
caches. Option labels and fallback submission text occupy separate fields.
A file input holds no selected file; markup cannot supply one.

The document owner creates state with a byte ceiling (zero selects 16 MiB).
The cap includes headers, records, tables, strings and operation scratch. A build
retains default records where normalization differs from markup and keeps
existing records; ordinary untouched options and ticks need no dense table
of defaults. Property assignment can spend the cap on a whole group. New
records reuse spare live lookup capacity at commit; larger pending batches
have a private index, and the live lookup is copied when it needs to grow.
The owner frees state after its models. Passing NULL to `os64_page_build` creates
private state shared until the last model, including rebuilt models, is
freed. State does not itself pin the document; each model does. Freeing
explicit state while models borrow it stops with the PAGE badge.

`os64_page_retain` adds an owner-thread reference and `os64_page_free` drops
one; the final release frees the model and its pin. Flow layouts retain their
model, so callers may replace their own reference before replacing geometry.
`os64_page_shared_state` returns a borrowed pointer to either explicit or
private shared state, valid while a model reference remains alive.

Text assignments share the sanitizer with initial values, using capped
scratch. Record reservations complete before dirty properties change.
Successful publication updates live model views before replaced text or
cache bytes are freed. Failed setters and failed rebuilds preserve live
state, its revision, published views and allocation accounting.

`os64_page_rebuild` builds alongside the old model at the current document
version. Any incomplete candidate returns NULL. Normalization runs over the
candidate's connected controls, stages records and choices, then commits
without further allocation. Detached nodes retain their state and radio
members outside the candidate are left alone. Reset allocates nothing and
restores the current model's retained normalized defaults.

The index-based edit verbs and reset reject a model whose document version
has changed with STALE. Activation checks the same gate before following
links, refreshes or form submissions. Incomplete models remain inspectable,
but person edits, reset and form submission return NO_MEMORY. A failed
rebuild leaves the old presentation available and its stale actions refused.

Text records retain whether the last assignment was a person edit, because
minlength/maxlength checks require that origin in addition to dirty state.
An equal script assignment can change that origin and the state revision
while retaining the value bytes.

Script-facing value, checked and selectedIndex verbs take a node, including
one never inserted, and do not apply person-access checks. Text values use
dirty state; hidden, button and checkbox/radio values write the HTML value
attribute. File values accept empty only. Select assignments choose by
current option position/value and store the result by option identity; a
script may clear a size-one list. Attribute writes advance HTML's version;
dirty state does not. The nonzero state revision advances on effective
control changes and successful normalization, so a renderer can notice an
edit that leaves the HTML version unchanged. Getter-only cache fills do not
advance it; an effective change during dirty re-sanitization does. Current
dirty getters allocate nothing; after an HTML mutation they stage
re-sanitization for current type and constraints. A file-mode observation
clears a prior dirty value permanently. Historical value-mode transitions
between observations use `os64_page_node_set_attr`, described below; a
current-tree snapshot cannot reconstruct them. Default sanitization may cache
bytes within the cap and return NO_MEMORY without changing outputs.

Attribute writes stage a prospective attribute view and control effects,
reserve state, then commit through libhtml's atomic attribute batch before
publishing state. This records type changes, constraint sanitization and
radio/select regrouping even when no getter runs between changes. A text
value transferred to the value attribute and a type change publish together.
Failure preserves tree/state revisions, borrowed values and accounting.

The node-based insert, replace, remove and replace-children entrances stage
affected control state before changing the tree, then publish without another
allocation. Radio groups and select choices therefore reflect each move,
including moves between detached trees. Replaced children are subject to
libhtml's hold/pin reclamation rules. Bindings use these state-aware
entrances, and presentation watches both HTML and state revisions.
Plans walk moving subtrees, reserve affected old/new option lists and clean
textarea parents, and scan named radio peers when a move or explicit form-owner
ID can change their groups. Libhtml's owned explicit-input count rules out
ID planning when zero.
Detached inputs and template contents are included, so nonzero remains a
conservative trigger. A reserved record supplies a temporary stage link,
cleared on success/refusal. Unrelated tree edits keep sparse records sparse,
allocate no control state and skip model publication. Template contents keep
their independent tree when the template host moves.

Numeric contracts, independent checks and compatibility limits are recorded
in [LIBPAGE_REVIEW.md](LIBPAGE_REVIEW.md). The public contract is in `page.h`.

The state-aware clone entrance copies INPUT current value, checkedness and dirty
flags, and TEXTAREA current value/dirty flag into a detached same-document copy.
Other controls initialize from cloned markup. Copied state owns its bytes;
refusal preserves source state and published values, and success advances
neither revision. Detached HTML preparation can remain document-owned on refusal.
A clean shallow textarea clone retains a current value independently of its
empty child list. State-aware tree and CharacterData entrances observe each
subsequent real direct child mutation, including changes restored between reads.
Direct libhtml mutations reconcile the observed text but cannot recover that
intermediate history. The public contracts are in `page.h`.

## Proof before integration

**The corpus is the durable artefact.** Markup in, expected request out,
host-side under ASan, exactly the way `tools/test_wend_host.sh` runs today.
It outlives every renderer written over it, which is the property the
first draft lacked: 62 findings of specification reading stored in a file
marked throwaway.

- **Preserve the review knowledge from wend.** The request cases and the
  state regressions retain rules independently of terminal rendering.
  `tools/test_libpage_state.inc` checks construction, edits, reset, submission,
  and isolated allocation failures with recovery.
- **The printed step ratio is an inventory.** A case referencing a step
  establishes neither complete branch coverage nor an exhaustive list of
  standard requirements. Expected results must also be checked against the
  supported standard. The default suite checks numeric conversion against
  libc and range normalization against an independent Decimal oracle;
  `tools/test_libpage_host.sh --numeric-boundary` runs four focused range checks.
- **URL resolution can run the web platform's own data.** `urltestdata.json`
  is pure data; a host case can feed it to `os64/url.h` through family A,
  and whatever fails there is a libos64 finding, not a libpage one. The form
  submission tests in WPT are mostly script-driven, so family D-F cases are
  ours, written from the algorithm's steps.
- **The pathological page** (lists five deep round a `pre`, form-in-table-
  in-form, unclosed inline tags, an empty `select`, a readonly textarea, a
  disabled fieldset with a bold legend) stays, and grows the three predicted
  findings.
- **The allocation-failure sweep** asks every control what it would send at
  every failure point, as the `wend` sweep does at 700 deep today.
- **In the guest**, a local server's access log is the last word — `GET
  /A?x=1` and `GET /B?x=2` from two radio groups proved round seven on the
  wire, and runtime claims require a corresponding guest probe.

## Booked before the first line (the known-debt rule)

| Debt | Why it waits | Trigger |
|---|---|---|
| `file` inputs with a file | no face can pick one | the graphical browser's file dialog |
| Cookie storage, referrer policy | navigator-owned; libfetch provides per-hop header hooks | the first site that needs a session |
| An SVG or MathML `a` is not a link | a foreign element is not an HTML one however it is spelled, and no text face draws SVG. The walk DESCENDS into foreign subtrees, so HTML inside a `foreignObject` is still seen; it is the foreign element itself that is passed over | the graphical browser, which draws SVG and will meet a link inside one |
| `pattern` in a submission the model judges alone | libpage has no regular expressions, and HTML's pattern is the engine's | a page whose scripts do not run that needs its pattern kept |

## What the consumers owe

- **`wend`**: every link, frame, form and refresh goes through the door,
  and every edit through `os64_page_set_*`; its renderer keeps the walk,
  the wrap, the fold and the cells, and draws each control as the model
  says it stands. A spot is a place on the screen and an index into the
  model, nothing else. The face keeps drawing, the edit prompt, history,
  confirm and its type-ahead discipline, the scheme list, submitting the request,
  and rendering a request's `reason`.
- **The graphical browser**: links against the same library and adds
  nothing to it that is about pixels.
- **libhtml**: supplies the parser's `form_owner` insertion record, the
  encoding label lookup, and the windows-1252 encoder (issue #99). libpage
  consumes these exports instead of reconstructing parser state or copying
  the encoding table.
- **libfetch** (Fable): a request body, when the first login is worth
  doing.

## PR #98's shape

TWO pieces, stacked. **A** is the library and its corpus (#100, with the
independent repair in #103). **B** is the `wend` lift on top of it: the six
submitter sites and the wire half of `render.c` deleted, the door called in
their place, and the three predicted findings (`method=dialog`,
`formmethod=dialog`, a disabled default button) closed in the face by
being closed in the library. `husk` rode along with A: it stopped treating
an address as a filename pattern, because a `?` in a query was making
`wend <url>` unrunnable unquoted.

Review tier: A is not app code. Its bugs are the class the nine P1s came
from — passwords in query strings — so it takes Codex rounds (requested by
Chris's hand, as always), with a whole-file read of my own each round the
way PR #52's security-shaped files got one; the corpus is what makes those
rounds converge instead of wander. B is deletions and call sites: reviewed
here, tested by Chris in the guest. The `Under review` banner
on BROWSER.md comes down with this ruling written in its place: the rung
between parsing and layout is what a page MEANS, it is built to the
standard whole, and it lives in this library.

## Design changes during implementation

### 2026-10-02: D3 shared node state and snapshot rebuilding

DOM.md's detached-control example changed the edit-table ownership: keeping
it inside a model would discard a detached value when that model went away.
`state.c` now owns capped state separately; `os64_page_build` takes it as a
fourth argument, with NULL preserving the private-state consumer pattern.
Every in-tree consumer must rebuild against the changed signature.

`os64_page_rebuild` pins a current snapshot beside the old one and stages
normalization until all allocations have succeeded. Model views share state,
while borrowed HTML bytes remain protected by each model's pin. The STALE
gate prevents an old model from sending typed values to an action a script
has since changed. The script entrance exists because disabled, readonly
and hidden controls are assignable by script, and input value modes decide
whether assignment changes live state or an HTML attribute.

State's revision is separate from the HTML version: dirty property changes
need a rendering signal too. Defaults for checkedness and selectedness stay
in node records separately from dirty flags, which keeps a selection tied to
its option when that option moves. A successful rebuild normalizes connected
radio groups by name and form owner, with the last checked member winning;
checks retained in other detached trees do not join that group.

The document owner frees models, then explicit state, then the document.
Private state remains until its last model. The 16 MiB default cap includes
headers, tables, records, strings and script-operation scratch. Default-value
cache refresh checks the HTML version; returned bytes last through unchanged
reads and equal assignments, until their value changes, that cache refreshes
after a tree mutation, or state is freed.

Every persistent state key holds its node, including option/default-cache
records. A reservation acquires the hold before a native mutation; abort
releases it and commit transfers it to state until destruction. Models hold
their node fields, option nodes and identity-map values, with paired releases
at final model teardown. Their document pins separately protect snapshot
strings. Holds decide whether a detached subtree can retire; pins decide when
its bytes can be reclaimed. Yonder's node-keyed widgets, script schedule,
details flips and saved box-scroll positions follow the same pairing rule.

The independent `tools/test_libpage_rebuild.inc` checks detach/reinsert,
never-inserted assignment, both setter entrances and value modes, option
identity, shared old/new publication, STALE, caps, pins, normalization failure
atomicity, allocation sweeps and random walks. Its measured results and the
consumer/guest evidence belong in DOM.md's D3 as-built section.

### 2026-09-12: family K, because a real page needed it

Chris followed result 19 on a DuckDuckGo search in `wend` and got "that
answer has nothing in it this browser can show". Nothing was broken: the
address resolved correctly, the fetch worked, the parse worked, and the page
genuinely has no text. DuckDuckGo's HTML endpoint does not redirect with
HTTP at all — it answers 200 with a click logger whose whole body is two
ways of saying "go here", a script and a `noscript` `meta` refresh. Every
result link on every search does the same thing.

So the campaign's own stance fired: implement a thing when something asks
for one, and the search engine a text browser would actually use asks for
this on every link. It is family K above, and it lands with the library
rather than in a renderer because a refresh is a NAVIGATION — it resolves
against the base, it can carry a page from encrypted to plain, and it can
name the page it is already on. Both faces will want it identically.

Three rules about whether to OBEY one stayed with the face, because each is
about a person reading rather than about a page: a delay is patience to
spend and wend has no timer in its key loop, so a delayed refresh is
reported and its address offered at the `g` prompt, for the reader's own
Enter; an immediate same-document refresh without a
fragment is not followed, while one with a fragment uses fragment navigation;
and a chain of fetched refreshes is capped the way libfetch caps redirects. The redirector is also NOT remembered in the
history, or `b` bounces straight off it back into the page it was sending
you away from.

`wend` therefore holds an `os64_page_t` now and calls through the door for
this one rule. That is the first real consumer of the library and it makes
the declared edge honest, and the rest of the wire semantics move onto the
same model with the renderer's lift.

### 2026-09-12: what the building changed, and why

Twelve departures from the text above, each because writing the code made
the text either wrong or under-specified. Nothing here changes a RULING.

1. **`leaves_machine` means "this puts bytes on a network"**, so `ftp:` is
   true where the text's parenthetical ("an http/https navigation") read as
   false. The name has to be true, and the question a face actually has
   underneath — "can my fetch library carry this?" — is answered by the
   SCHEME, which the request now spells. Two facts, two fields, neither
   pretending to be the other.
2. **A LINK is never refused for its scheme.** The standard's table refuses
   an unknown scheme for a form SUBMISSION and says nothing about a link, so
   a link's scheme is stated and the face decides. Which schemes a browser
   follows is a property of the browser, not of the page.
3. **The edit table owns edits, and the model publishes its views.** Keyed
   by node, never by index, exactly as ruled. A control's value borrows its
   edit bytes; checkedness and selectedness publish scalar views. D3 moves
   this storage into shared document-owned state. Two copies of one fact is what
   this library exists to prevent, and a face that read the wrong one would
   be the same bug in a new place.
4. **No work budget on the radio search.** Every radio sharing a name is
   CHAINED at build, so settling a group is a walk of the group instead of a
   walk of the document, and the whole build is linear (a disabled
   fieldset's first legend, found once per control until PR #98's review
   caught it, is found once per fieldset). *Bounds*' "must not
   regress" is satisfied by construction; a knob that could never fire would
   be a knob that lies about the cost.
5. **libpage owns the scheme default-port table**, which `os64/url.h`
   declines as policy and will not carry. It is not new ownership — it moved
   out of `wend`'s renderer — but it now also normalises a `<base href>`
   that spells `:443`, which the first draft did only for the document URL.
6. **Two additions to `os64/url.h`, both grammar it lacked.**
   `os64_url_spell` is `os64_url_parse`'s inverse: an address could be taken
   apart and not written back down, so canonicalising one meant assembling
   it by hand. `os64_url_scheme_of` answers which scheme a reference names
   WITHOUT requiring the parser to take it apart, which is the only way to
   learn that `mailto:` is a scheme when the parser's answer for it is "not
   a URL". And `os64_memcmp` was promoted out of the compiler-only body in
   `str.c`, which its own comment invited the first real consumer to do.
7. **A reset button is a FACT, not an action.** Activating one is NOTHING
   with `RESET`, and `os64_page_reset` is the verb a face calls — the same
   split as the downgrade confirm, and for the same reason. Four reasons
   joined the enum for rules that can say no and had no name: `RESET`,
   `NO_SUBMISSION`, `NO_ANCHOR`, and the edit door's `NO_CONTROL` /
   `WRONG_KIND`.
8. **Range normalization uses bounded decimal grid arithmetic.** Finite
   binary64 conversion uses private musl and Ryū adapters. Bounds, midpoint,
   step base and upward tie-breaking share one path for construction and
   edits. LIBPAGE_REVIEW.md records the numeric contract and browser
   precision-edge differences.
9. **The multipart boundary is DERIVED FROM THE CONTENT**, so the option for
   pinning one is gone. A library that does no I/O has no randomness to draw
   on and needs none: a boundary must be ABSENT from the content, so it is
   hashed from the content and lengthened until it does not appear. That
   also makes a submission reproducible, which is what lets a case check its
   bytes.
10. **`dirname` is sent for a textarea and for a text or search input**,
    which is §4.10.21.4's own list, though the attribute is spelled on more
    types than the submission step reads.
11. **An unclaimed fragment that is not `top` moves NOWHERE** (the last step
    of scrolling to a fragment), rather than falling back to the top of the document: guessing
    would throw away the place a person was reading.
12. **The build is three passes, not one walk** — ids, then forms, then the
    model — because each needs what the last one found. Ownership and lookup
    indexes remain stable during edits; submission may inspect source
    attributes and subtree directionality.

### 2026-09-12: Opus's read — seven questions, seven rulings

1. **Node-to-item lookup.** Taken. `os64_page_control_for`,
   `os64_page_link_for`, settled at build, and `os64_page_anchor` returns
   the NODE a fragment names. The face draws by walking the tree; a parallel
   counter would be a second walk skipping different subtrees, which is the
   two-sites failure again. Landed in *The one door*.
2. **Where the windows-1252 encoder lives.** In libhtml, exported from the
   same table its decoder reads — not in libpage (a second copy of the
   table), not in libos64 (which stays independent of the parser's data by
   its own rule, `library.mk`). The `&#NNN;` fallback stays in libpage,
   because that error mode is form submission's rule, not the encoding's.
   Landed in family E; the ask is on issue #99.
3. **The label lookup.** Same answer, same issue: libhtml exports the lookup
   it has. One request to Quinn covers the form-owner pointer, the label
   lookup and the encoder.
4. **Edits versus rebuild.** The September implementation kept edits inside
   the page, keyed by node pointer. D3's October design supersedes that
   ownership: explicit state survives models and detached nodes, and
   `os64_page_rebuild` is implemented. The width-independent model still
   needs no rebuild for a resize.
5. **`dir=auto` for `dirname`.** Build it, per ruling 1 — but the weight is
   DATA, not code, and data is generated. A `tools/gen_bidi_table.py` in
   the shape of `tools/gen_html_tables.py` (which makes `entities.inc` from
   the pinned WHATWG file) emits the L / R / AL ranges from a pinned
   Unicode `DerivedBidiClass.txt`; the first-strong scan over them is
   twenty lines. It goes in libos64 beside the UTF-8 helpers, because the
   graphical browser's layout of Hebrew and Arabic text is its second
   customer and is not far off. The corpus case is live, not skipped.
6. **Review tier.** Codex rounds on the library PR, at Chris's hand; the
   lift reviewed here. Landed in *The plan for PR #98*.
7. **One PR or two.** Two, stacked, merging together. Same place.
