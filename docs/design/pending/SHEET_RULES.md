# A style sheet's rules (SHEET_RULES.md, design state)

Fable, 2026-12-10. Approved in outline by Chris the same day ("Lets do
it"). This file ships as `docs/design/pending/SHEET_RULES.md` with the
first slice's code. Values about other browsers are from the kit's
`frames/captures/sheet-rules/RESULT.md` (Firefox 161), never from memory.

## 1. Why

libdom's CSSStyleSheet says what it is and nothing of what it holds
(`sheets.c`; DEBTS "A style sheet says what it is, not what it holds"). Two
things a search page does at load need what it holds, and each failure is
an exception that takes a module's start with it:

- **A sanitizer** makes a document (`createHTMLDocument`), puts a `style`
  in its head, and does `sheet.insertRule(text, 0)`; if `cssRules.length`
  is 1 and `cssRules[0] instanceof CSSStyleRule` it takes
  `cssRules[0].cssText` as the safe form of the text. Nothing is painted.
- **A late-CSS check** reads the last rule of a `style` it just appended:
  `instanceof CSSStyleRule && selectorText === "sentinel"`.

Two more uses on the same page need the page to FOLLOW a change:
`sheet.insertRule(text, sheet.cssRules.length)` into a live sheet, and
`rule.style[name] = value` on a rule just inserted.

## 2. What is built, and what is not

Built (three slices, § 7):

- `CSSStyleSheet`: `cssRules`, `rules` (the same list), `insertRule`,
  `deleteRule`, for a `style` element's sheet and a constructed sheet.
- `CSSRuleList`: `length`, `item`, indices, iteration.
- `CSSRule`: `cssText` (reads; a write does nothing), `type`,
  `parentStyleSheet`, `parentRule`, the type constants.
- `CSSStyleRule`: `selectorText` (reads and writes), `style`.
- One interface for each at-rule the cascade reads (`@media`, `@supports`,
  `@layer` block and statement, `@import`, `@font-face`, `@keyframes`), so
  `instanceof` and `type` answer truthfully, with `cssText` and the parent
  links and nothing else.
- The page's cascade follows a sheet a script changed.

Not built; each gets a DEBTS row with the slice that leaves it:

- A linked sheet's rules. libdom has none of its text. Its `cssRules`,
  `insertRule` and `deleteRule` throw SecurityError, which is what a page
  already meets on every sheet from another origin.
- The inside of a grouping rule (`cssRules`, `insertRule`, `media`,
  `conditionText`), a keyframes rule's keyframes, an import's `href`.
- Canonical values: `#F00` reads back as written, not `rgb(255, 0, 0)`;
  `margin: 0` not `0px`; shorthands are not collapsed. This is libdom's
  standing rule for an inline style (DEBTS "An inline style keeps its text
  as written"), and a rule's declarations follow it.
- `addRule`, `removeRule`, `sheet.media`. (The `disabled` setter came
  after the three slices: § 8.)
- A rule kind the cascade does not read (`@container`, `@page`,
  `@namespace`, `@property`) is not in the list and `insertRule` refuses it
  with SyntaxError, as it refuses an at-rule no browser knows. The list
  holds what the engine honours.

## 3. The design in one paragraph

A sheet's rules are TEXT, one canonical string a rule, held by libdom on
the sheet's record; nothing parsed is kept. The strings are made the first
time a script asks for the rules, by parsing the sheet's text with libgarb
and writing each top-level rule back out. `insertRule` parses its argument
as exactly one rule, refuses anything else, and stores what libgarb writes
back, so a rule's text is always whole: every block, function, string and
URL closed by the writer, whatever the input left open. That property is
the sanitizer's whole reason for asking. A sheet a script has CHANGED hands
the host its rules joined as one text, with a generation, and the host
parses that in place of the element's own text: the same contract a
constructed sheet already has (`adopted.c`, `os64_dom_adopted`).

Rejected: keeping libgarb's parse alive per sheet and editing it in place
(the parse is an arena of up to 96 MiB a sheet, built to be read once and
freed; the cascade keys its kept read on a parse's serial); and holding
source ranges into the element's text (a second kind of rule beside the
inserted ones, and the unclosed last rule of a sheet would swallow
whatever was joined after it).

## 4. libgarb: three pure additions (slice SR.1)

1. **`garb_write_values`**: component values to CSS text (CSS Syntax § 9):
   identifiers and hashes escaped, strings double-quoted and escaped,
   URLs as `url("…")`, every function and block closed, a run of white
   space one space. A NUMBER IS WRITTEN AS IT WAS WRITTEN (the token keeps
   its source): `garb_css_number` rounds to six significant digits, and a
   rule's text is what the cascade reads next (§ 3), so `z-index:
   2147483647` must come back as itself. The property the suite holds:
   parsing what it wrote gives the values it was given.
2. **`garb_selectors_write`** (select.c, where the parsed selector is):
   a selector list as CSSOM writes it, by the table in the capture
   (`a, b > c`, `A:hover`, `a[href="x"]`, `li:nth-child(2n+1)`,
   `a:not(.b, .c)`, `.a\:b`, `#\31 23`).
3. **`garb_rule_kind`**: which rule this is to the cascade (style, media,
   supports, layer block, layer statement, import, font-face, keyframes,
   charset, or not a rule the cascade reads), asked with the same reading
   options the cascade uses, and from the same test the cascade applies, so
   the list and the cascade cannot disagree about what counts.

And one composed of them, **`garb_rule_write`**: a rule's canonical text.
A style rule is `<selectors> { <declarations> }` (`a { }` when empty), a
declaration `name: value;` with ` !important` before the semicolon, the
name lowercased unless it is a custom property. A declaration libgarb
would not read (`garb_read_declaration`, the test `style.c` applies) is
left out; a later declaration of the same name replaces an earlier one
when it is READ, sets every longhand the earlier one sets and is not
less important (the cascade could never apply the earlier one). One HELD
waiting on var() never replaces an earlier one: a reader that cannot
replace its var() may fall back to the earlier (a keyframe's does), and
keeping both is always lossless where leaving one out only ever tidies;
a held earlier one under a read later one is left out. Finding the
earlier ones costs each declaration a look at every later one, so a
block of more than 1,024 declarations (`TIDY_MAX`, write.c) is written
with every declaration it keeps and none left out: past the limit a
rule's text may hold one a later one overrides, which is lossless, and
no index by name is built to avoid it. Values are
written by `garb_write_values`'s rules but for a closing bracket that
closed nothing in the source, which a rule's text writes as it stood
(`garb_write_values` writes it `\)`, since its text may be put anywhere):
the rule's text sets every value at the nesting the source had it at, so
the bracket closes nothing there either. A `}` is the exception inside a
block the writer writes (a style rule's, a keyframe's, `@font-face`'s): a
declaration whose value holds one outside every block of that value is
left out. No sheet's parse makes one there, since the `}` closes the
block, so no rule a sheet's parse gives loses anything; a rule made by
hand from parsed values (libdom's `rule.style`, SR.2) can hold one, and
written it would close the block and open another rule. A `)` or `]`
stays as it stood (it closes nothing a `{` opened), and so does a `}` in
a top-level prelude, where only a sheet's own parse puts one. A custom
property whose value is not a `<declaration-value>` is left out too, as
Syntax 3 says, where the cascade still reads one (DEBTS.md). A
grouping rule's rules are written inside it in the capture's layout. Rules
nested in a STYLE rule are left out: the cascade does not read them
(GARB.md § Booked, CSS Nesting), and the writer follows the cascade.

**The rule all four keep: the writer is LOSSLESS TO THE CASCADE.** A
cascade reading what was written reads what it read from the original.
SR.3 hands a changed sheet's written text to the cascade in place of the
element's own, so anything the cascade honours and the writer drops or
rounds is a page that changes when a script inserts one unrelated rule.
The suite holds it over whole sheets, not only over single rules.

Host suite beside the css-parsing-tests harness, with mutants, in the
slice's own PR.

## 5. libdom (slice SR.2)

### 5.1 The records

On a sheet's record (`DValueMore`), beside `constructed`:

    DSheetRules { DRule **rule; size_t n, cap;      the list, in order
                  uint64_t generation;               moves at each change
                  bool changed;                      a script changed it
                  char *joined; size_t joined_len;   the host's text, made
                  uint64_t joined_generation; }      when asked, kept
    DRule { kind; char *text; size_t len;            canonical, whole
            DSheet *sheet;                           NULL once taken out
            DValue *wrapper, *style; }               made when first asked

A rule's wrapper is made the first time a script reaches it and kept while
the rule is in the list, so `cssRules[0] === cssRules[0]`; the sheet marks
its rules' wrappers and a wrapper marks its sheet. `cssRules[i]` and
`length` cost no parse after that, and `length` and `item(i)` no
allocation; an index read turns its key into engine strings, as every
live list's does (DEBTS.md).

`rule.style` is `style.c`'s declaration object over another store: today
its store is the element's `style` attribute; it gains a second, a rule's
declaration text. One implementation of `setProperty`, `cssText`, `length`
and the named properties serves both.

### 5.2 A sheet's states

| State | What holds | `cssRules` | The host parses |
|---|---|---|---|
| **None** | the element names no sheet, or is in no document | `sheet` is null | nothing |
| **Unread** | a sheet object exists; no records | makes the records, goes to Read | the element's text |
| **Read** | records made from the text; `changed` false | the list | the element's text |
| **Changed** | a script inserted, deleted or edited a rule | the list | the sheet's joined text, by generation, or no text when it cannot be joined |
| **Detached** | the element left, or its sheet was made again | the list it had (empty if never read) | nothing of it |

A constructed sheet has the same Unread, Read and Changed; its text is
`DSheetText`, and `replace` / `replaceSync` drop its records (each rule
handed out says `parentStyleSheet` null) and return it to Unread.

### 5.3 Events

| Event | Effect |
|---|---|
| `insertRule(text, i)` | index checked (IndexSizeError), text parsed as one rule (SyntaxError: none, more than one, a bad selector, a kind not read), place checked (HierarchyRequestError: `@charset` anywhere; an `@import` after another kind; another kind before an `@import`; `@import` into a constructed sheet is SyntaxError). Then the record, generation + 1, Changed, the owner's root touched. Returns `i`. Nothing changes on a throw |
| `deleteRule(i)` | IndexSizeError past the end. The record leaves the list: its `sheet` is NULL, its text stays, its wrapper owns it from then. Generation + 1, Changed, touch |
| `rule.style` written | the rule's text is made again from its selector and the new declarations. Generation + 1, Changed, touch. A rule taken out is edited the same way and changes no sheet |
| `rule.selectorText = s` | `s` parsed as a selector list; bad: nothing happens; good: as above |
| a `style`'s children or text change or its `type` is set; a `link`'s `disabled` is put on, its `href` or `type` takes another value, or an attribute leaves it naming no sheet; either is moved, removed or adopted | the element's sheet object is Detached (`ownerNode` null, records kept) and the element has no sheet object until one is asked for, which is then a new Unread one over the element's text. This replaces "made once and kept on the node's record" in `sheets.c` |
| a `style`'s or `link`'s `media` or `title` is set; a `link`'s `href` or `type` is written with the value it has | nothing: the sheet object, its rules and its disabled flag stay. HTML makes a sheet's media and title references to the attributes, and Chrome 159 keeps the sheet; Firefox 161 makes a new one, for a `link` too |
| a `link`'s sheet's rules are asked for | `cssRules`, `insertRule` and `deleteRule` throw SecurityError, as a cross-origin sheet's do: libdom has none of its text |
| `disabled` written, on any sheet | the flag (§ 8) |
| the realm dies | the records go with the binding's values |

A sheet object is made in the binding and realm of the node's record, as
the node's `style` is, so a frame's `style` read from its parent gives the
frame's CSSStyleSheet; the binding whose document holds the node hears its
changes.

One departure from the capture, stated in the code where it is made: a
sheet Detached before its rules were ever read reads as empty (Firefox
still has its rules; libdom no longer has the text they would be made
from). Writing a deleted rule's `style` works here and throws in Firefox.

### 5.4 Touching the document

A change to a sheet with an owner calls `os64_html_touch` at the owner's
root, as an adoption does, since no node moved and the host restyles when
the document's version does. `getComputedStyle` in the same task then
reads the new rule, by the path a `style`'s text change already takes.

A change touches a root only when it is one a host reads: the window's
document node, or a shadow root whose host connects it to that document
(`d_sheet_root_touch`, through `d_in_window_tree`, which asks libhtml's
`os64_html_shadow_including_root`). A made document's sheets touch
nothing: `createHTMLDocument`, `createDocument`, `new Document()`,
`DOMParser` and a template's inert document all make their nodes in the
window's own document object (`implementation.c`, `native_document`),
whose one version a touch moves, so the touch bought the page a rebuild
and nothing else; no host reads a made document's sheets. The same holds
for a constructed sheet: one adopted only by a made document touches
nothing, and one adopted by both the made document and the window's
touches the window's document once. A made document's TREE changes still
move the window's version (DEBTS.md).

### 5.5 Cost

Reading `cssRules` the first time parses the sheet once and holds its
rules' text: about the sheet's size again, charged to the binding's
allocator, QuotaExceededError when that refuses. `insertRule` parses and
writes one rule. Nothing is joined, and the host parses nothing, until the
host next styles: a page that inserts a thousand rules in one task costs a
thousand small parses, one join and one sheet parse.

The document's listener is registered at a binding's first sheet object,
so a page that never reads `sheet` pays nothing for a sheet's life: a
`style`'s text change costs what a `div`'s does. Once registered, a record
costs one load unless it names an element whose sheet object the binding
holds, and a removal walks the removed nodes and each held sheet's
element's ancestors (`rules.c`, `sheet_watch`). `sheet_watch` allocates
nothing and calls nothing in the engine. (What a link enabled again costs
is § 8.4's.)

## 6. The host (slice SR.3)

    bool os64_dom_sheet_text(const os64_dom_t *dom, const os64_html_node_t *node,
                             os64_dom_adopted_sheet_t *out);

True when `node`'s current sheet is Changed: `out` is its joined text and
generation, valid until the sheet's next change. A Changed sheet's text is
its rules' joined or NONE, never the text it had before a script changed
them: when the join cannot be made for want of memory, `out` has the key
and generation with a NULL text, and the host leaves the sheet out, as one
it has no memory for, and asks again at its next rebuild (no version moves
for it); `os64_dom_adopted` writes such an adopted sheet the same way. Read
back, the element's own text would restore a deleted rule. For a `style` whose
`sheet` no script has read since its sheet was made it is false from one
load of the node (`D_BINDING_SHEET`, the bit the listener reads), so
asking for every `style` at every rebuild costs a page nothing more.
yonder's sheet table asks
it where it gathers a `style`'s text (`yonder.c`, the source's
`inline_text`), and an entry whose text is the sheet's is known by the
key and generation as well as the text (§ 6.1). `@import`s in a changed sheet are the
table's to fetch, as for any inline text. A made document's sheets belong
to no page and are never asked for.

Acceptance: `tools/pages/sheet-rules.html`, standing alone from a file,
which runs the sanitizer's steps and the sentinel check, inserts a rule
that colours a box, edits it through `rule.style`, deletes it, and says
what it saw; its title carries the count. Read on a shot in QEMU before
any install line.

### 6.1 As built (SR.3)

yonder asks through `yonder_scripts_sheet_text` (scripts.c), and its
sheet table (`yonder.c`) follows the door's three answers:

- **The pair is on the Sheet ENTRY**, not on the parse it shares: each
  `style` entry keeps the key and generation it was made from
  (`rules_key`, `rules_generation`). An entry whose joined text could not
  be made has a pair and no parse, and its `told` still has to be carried
  by the key, so the pair cannot live on a parse it does not have.
- **`sheet_inline` shares a parse** the old table holds for the element by
  the pair, then by the joined text (a script that changes a rule and
  changes it back), then, for a sheet no script changed, by the children's
  text as before. A NULL text is LEFT OUT: no parse, nothing owed, asked
  again at the next rebuild.
- **`told` is carried by the sheet**: by its key once a script changed its
  rules (a rule change makes no new sheet and fires nothing), and by the
  children's text otherwise (LOAD_EVENTS.md § 3.3). A text put back as it
  was is the same sheet here, which other browsers fire `load` again for
  (DEBTS.md).
- **`sheets_stale`** asks whether any `style` entry no longer says what the
  element's sheet says, by the pair or, for an entry read from its text,
  by the children, and whether any link was asked for again (§ 8.4).
  `arrive_now` restages when it is true, and so does a frame's first
  gathering. Its text half fixes a bug older than SR.3: a
  `style`'s text set by a parser-inserted script after the stream had
  taken the element was never read, since the stream's table moved to the
  arriving page and nothing asked again.
- **A changed sheet whose joined text is past `GARB_SHEET_MAX`** is a parse
  refused, left out as one; a CSSOM change owes no event, so neither `load`
  nor `error` follows for an element already told. libdom's own binding
  budget (8 MiB) refuses the rules before their joined text can pass the
  limit, but the budget yonder gives a page (its share of
  `page_memory_mb`) does not, so a script reaches it; the host case runs
  under that budget.
- **A made document's sheet touches nothing** (§ 5.4), so a sanitizer's
  rule steps move no version of the page's and make no rebuild. Its tree
  steps still do (DEBTS.md).

The cases are `tools/test_yonder_sheet_rules.inc`, one or more for each row
of the lifecycle table, run with frames off and on
(`YONDER_SHEET_RULES_ONLY=1` runs them alone);
`tools/test_yonder_sheet_rules_mutants.py` breaks each rule.

## 7. Slices

| Slice | What | Proof |
|---|---|---|
| SR.1 | libgarb's writers and `garb_rule_kind` | host suite + its mutants |
| SR.2 | libdom: the records, the interfaces, the sheet's life | DOM host cases (the capture's tables as cases), both profiles |
| SR.3 | yonder reads a changed sheet; the acceptance page | QEMU, the page from a file, the shot read |

SR.2 without SR.3 lets a script change a rule the page does not follow, so
the two reach Chris together. Each is one PR, Codex reviews each, and each
runs its own mutants once its review is clean.

## 8. A sheet turned off: `disabled`

Accepted 2026-12-29, from 185 cases answered by Chrome 159 and Firefox 161
(26 of them differently) and by yonder before it. Where the two part, HTML's
answer is taken for every agent string.

### 8.1 The three `disabled`s

| Member | What it is |
|---|---|
| `sheet.disabled` (StyleSheet.prototype) | the sheet's own flag, read and written; any value becomes a boolean |
| `style.disabled` (HTML's and SVG's) | the flag of the style's sheet. With no sheet it reads false and a set is not kept. The `disabled` ATTRIBUTE on a `style` means nothing |
| `link.disabled` | the ATTRIBUTE, which decides whether the link has a sheet at all; the flag of the sheet it has is apart from it, so `link.sheet.disabled = true` leaves it false |

`new CSSStyleSheet({disabled})` sets the flag of a constructed sheet.

### 8.2 Where the flag lives, and its life

One bool on libdom's record of the sheet (`struct DSheetRules`), for an
element's sheet and a constructed one alike. There is no second copy: the
elements' members and the host read that one.

| Event | The flag | The host is told by |
|---|---|---|
| a sheet object is made | false, or the constructor's option | nothing |
| set to the value it has | as it was | nothing: no version moves |
| set to the other value | set | the touch a rule change makes (§ 5.4); the rules' generation stays |
| rules inserted, deleted or edited; `replace`, `replaceSync` | kept | as for any rule change |
| the element's sheet object is Detached (§ 5.3) | the old object keeps it; the next is false | the change that Detached it |
| set on a Detached sheet | set | nothing |

Reading `style.disabled`, or clearing it on a style no script has read the
sheet of, makes no sheet object. Setting it makes one, since the flag needs
a home; the binding holds the object for as long as it is the element's, so a flag set and every
script reference let go holds across a collection.

### 8.3 The page

`page_lay_out_over` (yonder.c) leaves a sheet that is off out of the
cascade's input, for the sheets the model lists and for each tree's
adoptions, asking libdom at each layout (`os64_dom_sheet_disabled`, and
`disabled` in `os64_dom_adopted`'s rows). What follows from that place:

- A sheet's `@import`s go with it, since they are the parent's to bring in.
- The skip is per adoption: two constructed sheets with one text share a
  table entry and a parse, and not the flag.
- The table entry, its parse and its imports stay, so a sheet turned on
  fetches and parses nothing, and one turned off before its import landed
  has the import when it comes on.
- A geometry or computed-style read inside the script goes through the same
  function over the measuring table, and no table made over again can lose
  a flag it does not hold.

The cost: a page that never reads a sheet object pays one load of the node
a sheet at each layout. A flag that moves changes the cascade's input, so
it costs what a sheet added or removed costs: a fresh cascade and a whole
layout (DEBTS.md, "Every change to a sheet's rules").

The page's record says how many its last layout left out: `sheets: 46, 45
ready, 1 off`, and nothing of it when none is. One that is off is still
ready, so the one not ready there is another.

### 8.4 A link disabled and enabled

HTML fetches a link's sheet again when its `disabled` attribute goes, and
fires `load` or `error` again; until it lands the link's sheet styles
nothing (Firefox applies the old one at once). Across two tasks the page's
rebuild between them drops the entry. In ONE task the link looks at the end
as it did at the start, so libdom keeps, for each link whose `disabled` was
taken off, the document's version when it last was
(`os64_dom_link_enabled`; `d_link_changed`, one test in the document's
listener for a page that never does it, and a row of 16 bytes for each link
it is done to, kept while the document's scripts live). A table entry knows
the version it was made at (`Sheet.asked_at`), and one older than its
link's enabling is neither reused nor told for: the link is asked for as a
new one is. The answer is a version and is never used up, so a measurement
in between and the shown page's rebuild read the same one.

Who asks again:

| The page | At |
|---|---|
| on screen | its rebuild after the task: the new table does not take the old entry |
| streaming | the stream's next look for sheets, after each script: the entry is let go in place, with its imports (`sheets_let_go_asked_again`), and the link sent for as one just found, so the next parser script and the first paint wait for it |
| parsed, about to be shown (a toggle at `DOMContentLoaded`) | `arrive`, the same way, before it counts what the first paint waits for |
| waiting for its other sheets | `arrive_now`, whose `sheets_stale` restages it; the first paint does not wait again |
| a frame, toggled while it was parsed | its first gathering, by `sheets_stale` |

A change-log reader was tried first and refused: one open from a page's
first linked sheet makes the parser log every node it adds.

### 8.5 Cases

libdom's are in `tools/test_dom_sheet_rules.inc` (`--sheet-rules`), yonder's
in `tools/test_yonder_sheet_disabled.inc` (run alone with
`YONDER_SHEET_RULES_ONLY=1`), and `tools/pages/sheet-disabled.html` is the
page to press.
