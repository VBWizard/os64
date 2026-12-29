# The members other browsers have and yonder lacks

The design state for building, for real, the DOM members and style names
that the experiment's hollow stand-ins proved pages look for. It settles
what the brief (the kit's `chrome-like/MEMBERS_BRIEF.md`) asks to settle
before code, as the architect's first review amended it.

Chris's rulings (2026-12-20) are the frame, and every section answers to
them:

1. A reflected content attribute and an event-handler property are built
   for real.
2. A simple method is built for real.
3. A style name yonder does not draw exists only as a member of the style
   object: it reads `""`, a set leaves it empty, nothing is stored or drawn,
   a sheet's declaration of it is dropped, and `CSS.supports` and
   `@supports` keep answering no. Groups A, B and C.
4. Group D (another spelling of a property yonder draws) becomes a real
   alias and answers yes.
5. Group E exists as a name only, checked against a capture.
6. The transition names are the transitions builders' (TRANSITIONS.md),
   not this design's.
7. A member goes in only if it is in the HTML, DOM, CSSOM or another
   standard's IDL, or two engines ship it.

The architect's first review (the kit's `members/DESIGN_REVIEW_1.md`,
2026-12-20) accepted the architecture and ruled which members go in and in
what order. Its rulings R1 to R10 are applied below: the sampled set and
its forms (§ The sampled set), the Chrome agent's key (§ What is keyed on
the Chrome agent), one shape for the style object (§ The style object),
the order (§ Slices), and the answers to the first round's questions.

Two files beside this one carry the data, one row per member or name.
They are the design's record: once a slice's table is in code, the table
is the truth.

- `MEMBERS_SORT.tsv`: every accessor, constant and method of the
  experiment's lists (394 accessors and constants and 178 methods, the
  experiment's duplicates removed), and the six names of the sampled set
  the experiment did not list, with its kind, its content attribute and
  reflection rule, whether Firefox 161 has it, the IDL file that defines
  it, and (review 1) whether it is on the sampled set, what it becomes
  there, which agent has it, and its slice.
- `MEMBERS_STYLE.tsv`: the experiment's 441 style names with their group,
  their treatment here, the twin of an alias, and what Chrome 159 does with
  `initial` and `CSS.supports`.

## Where every claim comes from

Every statement below about another browser comes from a capture, never
from memory. The captures are in the kit's `members/` folder and were made
on 2026-12-20:

| Capture | What it is |
|---|---|
| `reports/chrome159.txt` | The kit's headless Chrome 159 on a 127.0.0.1 page (`pages/members.html` with `pages/probe.js`): 894 interfaces, each prototype's and constructor's members with their descriptors, a sweep of every getter, setter and function (what it does on the prototype and on a plain object, its source text, its own names), instances' own names and chains, window's handlers, every experiment member's presence, and what each experiment accessor reflects across a run of attribute values |
| `reports/chrome159-style.txt` | The same Chrome on the style object: for each of the 441 names, where it lives, its descriptor, what it reads, what setting `initial` and then the computed value does, `cssText` after, and `CSS.supports` |
| `reports/chrome159-calls.txt`, `reports/firefox161-calls.txt` | Both browsers on `pages/calls.html`: what each unavailable feature's member does when called on a page nobody has touched, and which spellings of a style name are own properties |
| `reports/firefox161.txt` | Firefox 161 headless on the same probe: 673 interfaces |
| `reports/yonder.txt` | yonder on the same probe, run in its headless WPT runner (an ASan build of this branch's base), split into pages small enough for the runner |
| `captures/table.tsv`, `captures/sort.tsv` | The join of those with the IDL index made from the pinned WPT checkout's `interfaces/*.idl` (`idl_index.py`) and the sort's judgments (`sort.py`) |
| `reports/chrome159-review1.txt` | Chrome 159 on `pages/review1.html` (review 1): the sampled set's walk, a style object's own names and every verb on one, the computed declaration, `fromElement` and `toElement` across event types, `focusGroup` and `focusGroupStart`, the numbers a mouse event carries on a page of known boxes, UIEvent's two nullable members, `contentEditable`, the aria element reflections, and the forms R3 names |
| `reports/chrome159-review1b.txt`, `-review1c.txt` | The style names Chrome lists and does not enumerate, the list's order once declarations exist, and the names it lists and has no property for |

The tools that made and read them (`serve.py`, `probe.js`, `compare.py`,
`sort_table.py`, `sort.py`, `mk_tsv.py`, `r7.py`, `review1_tsv.py`) are
beside the captures. The capture test reads its own copies under
`tools/members/` (§ Proof).

## The sampled set

The architect's bench records (names and counts only) show what a page that
judges browsers reads of yonder's own objects: one to three style names on a
new `div`'s style, and one or two members on an `img` element it makes and
on a `MouseEvent` it makes with `createEvent`, each drawn from a current
Chrome's whole list. A drawn name that is absent turns the run away. So
the **sampled set** is every name reachable on those three objects: the
chains HTMLImageElement, HTMLElement, Element, Node, EventTarget;
MouseEvent, UIEvent, Event; and a style object. Nothing else is known to be
read, and off the sampled set the sort stands as written (R1).

**The rule on the sampled set: every name Chrome 159 lists exists**, built
for real, or in one of R3's honest forms (null, or throwing
NotSupportedError), except five protective names that wait for their
features. A name that is not real, or that exists only because Chrome
lists it, is installed under a Chrome agent alone (§ What is keyed on the
Chrome agent).

The walk, as the host test makes it (§ Proof): every own name of every
prototype on the chain, Object.prototype and `constructor` left out, with
yonder's default options (the Modern Web and shadow trees on). On this
branch's base, under yonder's agent and under Chrome's alike (no member of
these chains is agent-keyed today):

| Chain | Chrome 159 | yonder | Chrome has, yonder lacks | yonder has, Chrome lacks |
|---|---:|---:|---:|---:|
| an `img` element | 396 | 209 | 187 | 0 |
| a `MouseEvent` (createEvent) | 52 | 42 | 10 | 0 |

The 197 absences, by what this design makes of them (`MEMBERS_SORT.tsv`'s
`sampled` rows, which also carry `blur`, `click` and `focus`, present on
Element today):

| What | Names | Agent | Slice |
|---|---:|---|---|
| Reflections (R): `role`, the 43 ARIA strings, `elementTiming`, HTMLElement's 12 and img's 13 | 70 | every | 2 |
| The seven aria element reflections (R3) | 7 | every | 2 |
| `contentEditable` (a reflection) and `isContentEditable` (false) (R3) | 2 | every | 2 |
| `part` (a DOMTokenList over `part`; not in the experiment's lists) | 1 | every | 2 |
| Handlers (H) of the standards | 31 | every | 3 |
| Simple attributes (A): img's `x`, `y`, `currentCSSZoom`, MouseEvent's six numbers (§ The numbers a mouse event carries), `customElementRegistry` | 10 | every | 4 |
| Simple methods (M): the namespace walk, `webkitMatchesSelector`, `getHTML`, `setHTMLUnsafe` and the five `Unsafe` partial updates, `moveBefore`, `checkVisibility`, `scrollIntoView`, `decode`, `getElementsByTagNameNS` | 16 | every | 4 |
| R3's Chrome-keyed forms, and the safe partial updates, `focusGroup`, `attributeStyleMap` and `startViewTransition` (the table below) | 46 | Chrome | 5 |
| `requestPointerLock` (F:U) | 1 | every | 6 |
| The transition handlers (T) | 8 | | the transitions builders |
| `inert`, `popover`, `showPopover`, `hidePopover`, `togglePopover` | 5 | | out until their features (R3) |

After slice 5 the sampled set's absences under a Chrome agent are the five
protective names and the transition handlers until that builder lands;
under yonder's own agent they are those and the 46 Chrome-keyed names.

**R3's forms, by name** (all Chrome-keyed; Chrome 159's answers from
`reports/chrome159-review1.txt`):

| Names | Form |
|---|---|
| `onbeforecopy`, `onbeforecut`, `onbeforepaste`, `onsearch`, `onwebkitfullscreenchange`, `onwebkitfullscreenerror` (Element); `onmousewheel`, `onbeforexrselect`, `oninstallresult`, `onscrollsnapchange`, `onscrollsnapchanging` (HTMLElement) | Handler properties of the uncounted range (§ Handler types beyond the mask), exactly as an H row: a slot, a content attribute, `dispatchEvent` runs it |
| `MouseEvent.fromElement`, `toElement` | Real, from the event's target and relatedTarget, read when asked. For `mouseout`, `mouseleave` and the pointer pair's out and leave, `fromElement` is the target and `toElement` the relatedTarget; for every other type the other way round. Before a dispatch the target is null, so one of the two is null; `initMouseEvent`'s relatedTarget counts as a dictionary's does (Chrome: `mouseover` with a relatedTarget reads `inner/null` before dispatch and `inner/box` during and after) |
| `UIEvent.sourceCapabilities` | Real (item 8): the window's one `InputDeviceCapabilities` (`firesTouchEvents` false) on a person's mouse events, clicks, keys and focus moves; null on the pointer family, a key's click, a script's `click()`, `focus()` and `blur()`, a label's activation, and every event a page makes, which keeps its init's own value. `initUIEvent`, `initMouseEvent` and `initKeyboardEvent` reset it to null. The rows are Chrome 159's two captures (kit `frames-f3/click/ITEM8_STATE.md`) |
| `UIEvent.pseudoTarget` | null, read-only, on every event (Chrome: null on UIEvent, MouseEvent, PointerEvent, FocusEvent and a created event). TRANSITION_NAMES.md's DEBTS row books `pseudoTarget` on TransitionEvent and AnimationEvent; this one is UIEvent's, installed here, and that row's text says so when both land |
| `Element.scrollIntoViewIfNeeded` | Real: `scrollIntoView`'s seam (§ The numbers a mouse event carries, and scrolling) with the if-needed test, centring when it scrolls (its argument defaults to true); length 0 |
| `HTMLElement.focusGroupStart` | A boolean reflection of `focusgroupstart` (Chrome: false, a set writes the attribute empty, `"no"` reads true) |
| `HTMLElement.focusGroup` | A DOMTokenList over `focusgroup`, set by its value (Chrome: `{0: "toolbar", 1: "wrap"}` after a set of `"toolbar wrap"`); not in the experiment's lists |
| `ariaActionsElements` | A reflection of a list of elements (the seven's design below), over `aria-actions` |
| `activeViewTransition` (Element; Document's is off the set), `Element.pseudo()`, `HTMLElement.editContext` | null. `pseudo()` with no argument throws TypeError as any one-argument method does; Chrome answers a CSSPseudoElement for `::before`, a feature yonder lacks (difference 15). A set of `editContext` to anything but null throws TypeError (Chrome: "Failed to convert value to 'EditContext'") |
| `ariaNotify` | Does nothing and answers undefined |
| `EventTarget.when`, `Element.computedStyleMap`, `Element.setHTML`, `HTMLElement.attachInternals`, the twelve `stream…HTML` names on Element, the five safe partial updates on Element (`afterHTML`, `appendHTML`, `beforeHTML`, `prependHTML`, `replaceWithHTML`), and `Element.startViewTransition` | Exist and throw NotSupportedError when called: never a pretended success, never an unsanitized insert. `attachInternals` on an element that is no custom element throws exactly that in HTML already (Chrome does). One DEBTS row for the family names each feature. `startViewTransition` (scoped view transitions, W3C's CSS draft, absent from Firefox) joins it because `activeViewTransition` is null beside it |
| `HTMLElement.attributeStyleMap` | CSS Typed OM, which yonder lacks (Firefox and Chrome have it). Not a method, so it cannot throw when called; the question at the end proposes null |
| `inert`, `popover`, `showPopover`, `hidePopover`, `togglePopover` | **Out**, as R3 rules: they come with their features, `inert` together with the `interactivity` style property, then popover, as slices after slice 6 |

Six names of the sampled set were in none of the experiment's lists:
`getElementsByTagNameNS` (DOM, in Firefox: an M row), `part` (CSS Shadow
Parts, in Firefox: a DOMTokenList reflection), `customElementRegistry`
(DOM, in Firefox: the element's registry, `customElements` for an element
of the window's document, null for one of a document with none),
`focusGroup`, `attributeStyleMap` and `startViewTransition` (above). Each
has a row in `MEMBERS_SORT.tsv`, and the first question asks the
architect to rule on them.

### The aria element reflections

HTML's reflection of an element and of a list of elements (§ 2.6.1,
"Element" and "FrozenArray<Element>" reflections) is attribute reflection,
which rule 1 builds; the 43 ARIA strings have no accessibility tree behind
them either. Chrome 159's answers on `pages/review1.html` are the rules:

- **One element** (`ariaActiveDescendantElement`): null with no attribute.
  A set of an element writes the attribute as `""` and keeps the element
  as the explicitly set one; a set of null, or of undefined (WebIDL's
  conversion for a nullable type, and Chrome's on `pages/ariaundef.html`),
  removes the attribute and the element; a set of anything else throws
  TypeError. A read answers the
  explicitly set element when it is a descendant of one of the reflecting
  element's shadow-including ancestors (HTML's rule, and Chrome's on
  `pages/ariascope.html`): in its own tree, or in a tree a shadow host of
  it is in, so an element in a shadow tree may name one in the document
  and not the other way; one in no tree but the reflecting element's own
  detached subtree reads null, and reads as itself once inserted. With
  none set, the element the attribute's id names in the reflecting
  element's own tree (`getElementById`'s answer), else null; an empty
  value names nothing, since an empty id attribute gives an element no ID
  (Chrome's on `pages/removenone.html`).
- **A list** (the other six, and `ariaActionsElements` when slice 5
  builds it): the same,
  each item an element, a set of a list writing `""` and keeping each
  element once, at its first place (ids in the attribute are not folded:
  `"a a"` reads two); a read leaves out an item out of scope, and answers
  a frozen array, **the same array** while the elements it would hold are
  the same ones (Chrome: `l1 === l2`), and a new one once they differ (a
  set, or the attribute changed to other ids, or an id renamed). A list
  holding something that is no element throws TypeError and changes
  nothing; each value is checked as the iterable yields it, so the
  iterable is asked for nothing after the first that is no element, and
  is not closed (WebIDL's sequence conversion, and Chrome's on
  `pages/ariaiter.html`).
- **Storage, as built** (libdom `members.c`). The explicitly set element is
  kept through a `WeakRef`, so the reflection adds no hold of its own on
  it. (Every node wrapper is held by its binding until the binding is
  freed, so no test can see the reference let go; what is proved is that
  nothing else is added.) Each reflecting element that is ever set or read
  gains one store in its wrapper data (`DValueMore.aria`): slot *i* holds
  row *i*'s `WeakRef` (an array of them for a list), slot
  `D_ARIA_SLOTS + i` the cached frozen array. The store is an object with
  no prototype and every slot of it, and of a kept list, is written by
  definition, so nothing it keeps is reachable through a prototype a page
  can change (an index accessor on `Array.prototype` sees none of it). An
  attribute change marks the slot cleared (`aria_cleared`, a bit a row)
  instead of touching the store, so the attribute door does no engine
  work; a set of null marks it too, before it removes the attribute, as
  HTML's setter clears the element first: the removal's change steps run
  only for an attribute in no namespace, and there may be none (Chrome's
  on `pages/arianull.html`). `WeakRef` and its `deref` are the realm's
  own, captured at install before a page can replace them. A page that
  never touches one pays nothing.
- **Proof.** The host cases run the ariascope probe against Chrome's
  lines (`tools/members/chrome159_aria_scope.txt`) and the steps of each
  rule (`members_steps_cases`). WPT's `aria-element-reflection*.html` and
  `aria-attribute-reflection.html` left `[excluded]` and run: the
  attribute page passes whole, and the element pages' cases pass but for
  those that need a shadow tree (`attachShadow`), a computed label, or
  `aria-owns`' reflection.

### contentEditable

A real reflection as HTML says, for every agent: `"true"`, `"false"`,
`"plaintext-only"` and `"inherit"` read back as written (lowercase), a
set of `"inherit"` removes the attribute, a set of anything else throws
SyntaxError; the attribute reads `"true"` when empty, `"inherit"` when
invalid. `isContentEditable` is false, always: an element with the
attribute is not editable in yonder, which is the gap yonder has today
(DEBTS.md gains the row if there is none). Chrome answers true where it
edits (difference 14).

### The numbers a mouse event carries, and scrolling

A member whose honest value cannot be computed is not an A row (R8). Each
of MouseEvent's six numbers, where it comes from, and Chrome 159's answers
on a box at left 50, top 40, border 3, padding 7 (`pages/review1.html`, no
scroll):

| Member | Where it comes from | Chrome 159 |
|---|---|---|
| `offsetX`, `offsetY` | While the event's target is an element of the binding's cluster with a box: the event's client position less the target's padding edge, which is the geometry provider's rectangle (`x`, `y`) plus the first box's own border (`border_left`, `border_top`, which an inline has too where `client_left` reads 0); one geometry read at each read of either. With no target, a target with no box, or no provider: the page position | 17, 17 at client 70, 60; -2, -2 on the border at 51, 41; 4, 7 on a static child at 75, 70; 10, 10 on an absolutely placed span; client position before dispatch and on a detached target |
| `layerX`, `layerY` | The client position less the layer origin, as Chrome 159 measures it (so the view's scroll counts against it), the origin being what the geometry provider fills when asked with `OS64_DOM_NEED_LAYER`: the border edge, in page coordinates where its containers' scrolls have moved it, of the target if positioned, or of its nearest positioned ancestor, else the page origin. One geometry read at each read, whatever the depth, since the provider's layout knows the positioned box directly. The page position where offset answers it | 20, 20 on the box; 25, 30 on its static child (the box's layer); 10, 10 on the span; 20, 30 on the root |
| `movementX`, `movementY` | A constructed event's dictionary (Chrome: 5, -3 as given); a host `mousemove` or `pointermove` the difference of its sample's screen position from the binding's last sample, heard or not (Pointer Lock's definition), 0 for the binding's first sample and for any other type. The binding keeps the last screen position (`DPointer`); `os64_dom_event_t` already carries it | 0 on any event made without them |

The host case asserts Chrome's numbers on the same boxes through the
fixture's geometry provider.

**`scrollIntoView`'s seam** is one verb of the view provider's, `reveal`
(dom.h), given the element and the converted options (`os64_dom_reveal_t`:
CSSOM View's block and inline alignment, `start`, `center`, `end` or
`nearest`, and `container: "nearest"`). The host walks the containers: in
yonder it is libflow's `flow_scroll_reveal_aligned`, the walk a fragment's
target already took, which knows which ancestors scroll, whether the
target is fixed (then no view moves) and, through yonder's Page tree, the
frame's box in its parent, so the walk climbs to the window's view across
origins as Chrome's does. libdom walking the containers itself would need
all three, through providers that do not have them. A binding whose view
has no `reveal` scrolls the viewport alone to the geometry provider's
rectangle. The call returns `Promise<ScrollResult>` and the promise
resolves with `{interrupted: false}` at the binding's next view step
(the view provider's `step_owed` tells the host one is owed for each
promise kept, whatever moved and whatever the target, and
`os64_dom_view_owed`, which says whether the step has anything to tell,
counts it for a host that asks).
`scrollIntoViewIfNeeded` (slice 5) is planned on the same verb, with a test
of its own for whether the rectangle is wholly inside each container.

## The sort

Every member of the experiment's lists has exactly one kind.
`MEMBERS_SORT.tsv` names it for each row. The counts:

| Kind | Accessors | Methods | Total |
|---|---:|---:|---:|
| R: reflects a content attribute | 120 | | 120 |
| H: event-handler property | 108 | | 108 |
| T: transition handler, left to the transitions builders | 24 | | 24 |
| A: simple attribute (state the object already holds) | 43 | | 43 |
| K: constant | 4 | | 4 |
| M: simple method | | 53 | 53 |
| F: a member of a feature yonder lacks | 28 | 86 | 114 |
| N: not in a standard's IDL and not in two engines | 67 | 39 | 106 |
| **All** | **394** | **178** | **572** |

The brief's kinds are R, H, M, F and N. A and K are added because 47
accessors are neither a reflection nor a handler: an event's field, a
canvas text setting, a constant. They are as simple as M's methods and are
built with them. T is rule 6.

F splits by the architect's lean: **F:U** (17), a member that exists and
fails as its specification says an unavailable feature fails, and **F:O**
(97), a member left out until its feature is built, because its
specification gives no way to fail or because answering at all would
pretend.

The interfaces with the most members (the rest are in the TSV):

| Interface | Rows | R | H | T | A | K | M | F | N |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| Element | 95 | 46 | | | 1 | | 16 | 12 | 20 |
| Document | 88 | 6 | 33 | 8 | | | 3 | 17 | 21 |
| HTMLElement | 69 | 12 | 31 | 8 | | | 3 | 9 | 6 |
| SVGElement | 51 | 2 | 31 | 8 | 2 | | 2 | | 6 |
| SVGSVGElement | 25 | | | | 2 | | 6 | 17 | |
| HTMLImageElement | 16 | 13 | | | 2 | | 1 | | |
| ShadowRoot | 15 | | | | | | 7 | 1 | 7 |
| HTMLMediaElement | 13 | 2 | 2 | | 1 | | | 6 | 2 |
| HTMLCanvasElement | 12 | | | | | | 1 | 2 | 9 |
| CharacterData | 12 | | | | | | 6 | | 6 |
| HTMLIFrameElement | 10 | 6 | | | | | | 1 | 3 |
| HTMLBodyElement | 9 | | 9 | | | | | | |
| SVGTextContentElement | 9 | | | | | | | 9 | |
| CanvasRenderingContext2D | 8 | | | | 7 | | | 1 | |
| HTMLLinkElement, HTMLScriptElement | 8 each | 8 | | | | | | | |

### R: the reflections, by rule

Every R row's content attribute and rule is in the TSV's fifth column.
They fall under these rules; HTML § 2.6.1 is the reference for each, and
Chrome's R lines in the capture confirmed each on its rows:

| Rule | Rows | Members |
|---|---:|---|
| Nullable string (`DOMString?`: null when the attribute is absent) | 44 | `role` and the 43 ARIA string members (`ariaLabel`, `ariaLevel`, ... `ariaRowIndexText`) on Element |
| String | 28 | `accessKey`, `alt`, `useMap`, `align`, `border`, iframe's `scrolling`, `frameBorder`, `marginHeight`, `marginWidth`, link's `hreflang`, `imageSrcset`, `imageSizes`, `charset`, `rev`, `target`, script's `charset`, `event`, `htmlFor`, `integrity`, template's `shadowRootCustomElementRegistry` and `htmlFor`, `elementTiming`, SVG a's `download`, `ping`, `rel`, `hreflang`, `type` |
| Enumerated | 17 | `enterKeyHint`, `inputMode`, `virtualKeyboardPolicy`, `referrerPolicy` (img, script, SVG a), `decoding` (img, SVG image), `fetchPriority` (img, link, script), `loading` (img, media), `crossOrigin` (script, SVG image; nullable), template's `shadowRootMode` (held back: difference 19) and `shadowRootSlotAssignment` |
| Boolean | 10 | `autofocus` (HTML and SVG), `isMap`, `webkitdirectory`, link's `disabled`, `disableRemotePlayback`, `disablePictureInPicture`, template's `shadowRootDelegatesFocus`, `shadowRootClonable`, `shadowRootSerializable` |
| Unsigned long | 4 | img's `hspace`, `vspace`; source's `width`, `height` |
| URL | 3 | `longDesc` (img, iframe), `lowsrc` |
| HTML's own steps over an attribute | 14 | `translate`, `draggable`, `spellcheck`, `autocapitalize`, `writingSuggestions`, `autocorrect`, `nonce` (HTML and SVG), script's `async`, and Document's `fgColor`, `linkColor`, `vlinkColor`, `alinkColor`, `bgColor` |

The last row is not a plain reflection. Each member has a short algorithm
of its own in HTML, which reads its attribute and sometimes an ancestor's,
and Chrome's R lines show those algorithms working: `translate` reads
`yes` and `no`; `draggable` reads true only for `"true"` on a div;
`spellcheck` reads false only for `"false"`; `autocapitalize` reads `""`
when absent, `"sentences"` for an invalid value and `"none"` for `off`;
`nonce` is an internal slot, so a set writes no attribute and keeps the
string as given, a NUL included (a script reads it back; no native text
does), and a clone carries it as DOM says, into a clonable shadow root's
copy and a template's contents too (Chrome carries less: DEBTS, "A clone
carries every nonce slot"); a script made by a script, or copied by a
clone, reads `async` true with no attribute (the force-async flag), and so
does a parsed one once its parser is done with it. A set or removal of the
`nonce` attribute in no namespace returns the slot to following it, and
one of `async` clears the flag; both read only the attribute in no
namespace. A removal of an attribute the element does not have does
neither, since DOM runs no change steps for it, and nor does a change
by qualified name that finds an attribute of that name in a namespace
(Chrome's on `pages/removenone.html`, `clonetemplate.html` and
`nsread.html`);
Document's colours are the body element's attributes. Each gets a function
of its own, called from its row.

Every enumerated and integer rule above already exists in libdom
(`DReflection`'s `K_ENUM`, `K_UNSIGNED` and the rest, internal.h). The one
missing is the nullable string: a new kind, `K_STRING_NULLABLE`, read as
null when absent and set to null (or undefined) by removing the attribute.

### H: the handler properties

108 rows, 46 names. 31 names are GlobalEventHandlers members HTML or
another standard names (`ondblclick`, `onwheel`, `oncontextmenu`,
`ondrag...`, `ondrop`, `oncopy`, `oncut`, `onpaste`, `onselect`,
`onselectstart`, `onselectionchange`, `ontoggle`, `onbeforetoggle`,
`onbeforeinput`, `onbeforematch`, `oncancel`, `onclose`, `oncommand`,
`oncuechange`, `onformdata`, `onscrollend`, `onsecuritypolicyviolation`,
`oncontextlost`, `oncontextrestored`, `oncontentvisibilityautostatechange`,
`onpointerrawupdate`), on HTMLElement, SVGElement and Document; two are
Pointer Lock's on Document; nine are WindowEventHandlers on the body
(`onafterprint`, `onbeforeprint`, `onbeforeunload`, `onpagehide`,
`onpageshow`, `onstorage`, `onunload`, `ongamepadconnected`,
`ongamepaddisconnected`); four are media's (`onencrypted`,
`onwaitingforkey`, `onenterpictureinpicture`, `onleavepictureinpicture`).

Window is an includer of the same mixins, so the same rows put these names
on window. Chrome's window has 118 `on...` properties that yonder's lacks;
110 of them are names in the sort (these handlers, the transition names
and the rule 7 names). Of the other eight, `onslotchange` is the
shadow-tree switch's and seven are window's alone: `onpagereveal` and `onpageswap` (HTML) go in; `ondevicemotion` and
`ondeviceorientation` (DeviceOrientation, a W3C specification) go in as
handlers no event ever reaches; `ondeviceorientationabsolute`,
`onappinstalled` and `onbeforeinstallprompt` are rule 7 candidates (N
below).

A handler property is built for real (rule 1): it holds a function, its
content attribute compiles into one, a script's `dispatchEvent` of that
type runs it, and the body's WindowEventHandlers reflect window's. Whether
yonder ever fires the event is another matter: most of these are events
yonder does not raise (it has no drag and drop, no printing, no clipboard
events). A handler for an event that never comes is the truth, not a
pretence: the page asked to hear an event and will hear it if it comes.

### A and K

The 43 simple attributes read state the object holds or can compute in one
step: AnimationEvent's and AnimationPlaybackEvent's fields, HashChangeEvent's,
PopStateEvent's and MediaQueryListEvent's (yonder holds these as own data
properties on each event, where the standards put prototype accessors; this
work moves them), MouseEvent's `offsetX`/`offsetY`/`movementX`/`movementY`/
`layerX`/`layerY`, WheelEvent's `wheelDelta`/`wheelDeltaX`/`wheelDeltaY`/
`momentum`, PointerEvent's `persistentDeviceId`, the seven canvas text
settings (`lang`, `fontKerning`, `fontStretch`, `fontVariantCaps`,
`letterSpacing`, `textRendering`, `wordSpacing`), img's `x` and `y`,
input's `list`, style's `disabled`, media's `sinkId` (`""`, the default
device), `currentCSSZoom` (1), SVG's `ownerSVGElement`, `viewportElement`,
`currentScale` and `zoomAndPan`, `Performance.interactionCount`,
`Navigator.globalPrivacyControl` (false: no preference expressed, which is
also what yonder sends), and `Screen.isExtended` (false: one screen).

The four constants are `CSSRule.MARGIN_RULE`, `COUNTER_STYLE_RULE`,
`FONT_FEATURE_VALUES_RULE` and `PerformanceNavigation.TYPE_RESERVED`, each
on the prototype and the constructor as yonder's other constants are.

A canvas text setting that yonder does not draw is the one place an A row
could pretend. Each of the seven stores and reads back its value as the
standard says, and the drawing of each is a DEBTS row the slice writes.

### M: the simple methods

A method is simple when it needs no new subsystem: it is answered from the
tree, the parser, or state yonder already keeps, in one function. The 53:

- `lookupNamespaceURI`, `lookupPrefix`, `isDefaultNamespace` (DOM's
  namespace walk over the tree).
- `webkitMatchesSelector` (DOM names it as `matches`' other name).
- `getHTML`, `setHTMLUnsafe` (Element and ShadowRoot), and the `Unsafe`
  partial updates `beforeHTMLUnsafe`, `afterHTMLUnsafe`,
  `replaceWithHTMLUnsafe`, `appendHTMLUnsafe` and `prependHTMLUnsafe` on
  Element, CharacterData and ShadowRoot: the fragment parser and the
  insertion steps `insertAdjacentHTML` already uses. The safe forms run
  the HTML Sanitizer's default configuration, which yonder lacks: on the
  sampled set they throw NotSupportedError under a Chrome agent, and off
  it they are F:O (R6). They are counted under M in the sort's table and
  marked in the TSV's review columns.
- `moveBefore` (Element, Document, DocumentFragment): DOM's move steps,
  with their refusals (Chrome and Firefox both throw HierarchyRequestError
  for a node of another root, `calls.html`).
- `HTMLElement`'s `blur`, `click`, `focus` and SVGElement's `blur` and
  `focus` were on Element.prototype. Slice 4a moved them to Chrome's places
  as members.c rows over window.c's actions, MathMLElement's pair with
  them; with the Modern Web switch off Element keeps all three.
- `checkVisibility`, `scrollIntoView` (layout state yonder has).
- `HTMLCanvasElement.toBlob` (libpng encodes, as `toDataURL` does).
- `decode` (HTMLImageElement, SVGImageElement): resolves when the image is
  decoded, rejects EncodingError when it cannot be (both browsers do so for
  an image with no source, `calls.html`).
- `getCoalescedEvents`, `getPredictedEvents`: the init's lists, a fresh
  array each call, and an empty list without one, which both browsers
  answer for a constructed event. Since item 8 a person's `pointermove` and
  `pointerrawupdate` coalesce to one trusted copy of themselves for each
  target they are asked under, made when a page first asks there
  (POINTER_EVENTS.md). `getCoalescedEvents` is a secure context's only.
- `Selection.getComposedRanges` (yonder's ranges).
- `ShadowRoot.getAnimations` (Web Animations' walk, scoped).
- `hasStorageAccess` and `requestStorageAccess`: yonder has no storage
  partitioning, so a top-level page has its storage and both answer as
  both browsers do for one (`calls.html`: resolved true, resolved).
- SVGSVGElement's `suspendRedraw` (returns 1), `unsuspendRedraw`,
  `unsuspendRedrawAll`, `forceRedraw`, `deselectAll` (SVG 2 makes them do
  nothing, and both browsers do exactly that), and `getElementById`.

### F:U: a feature yonder lacks, failing as its specification says

Each exists and fails the way its own specification says an unavailable
feature fails. What both browsers did on an untouched page is beside it.

| Member | yonder answers | Chrome 159 / Firefox 161 on an untouched page |
|---|---|---|
| `Document.execCommand` | false for every command (the editing specification's execCommand: false when the command is not supported) | false / false |
| `queryCommandSupported` | false for every command: yonder supports none | true for `bold` / true for `bold` |
| `queryCommandEnabled`, `queryCommandState`, `queryCommandIndeterm` | false | false / false |
| `queryCommandValue` | `""` | `"false"` / `""` |
| `Document.pointerLockElement` | null | null / null |
| `Element.requestPointerLock` | a promise rejected with NotAllowedError without user activation, as Chrome; with it, rejected NotSupportedError. Pointer Lock gives no step for a browser that cannot lock at all: NotSupportedError is the error it uses for a lock it cannot give as asked, and this is one place the specification gives no exact way | rejected NotAllowedError (no gesture) / rejected WrongDocumentError (the document had no focus) |
| `Document.exitPointerLock` | does nothing (nothing is locked) | nothing / nothing |
| `Document.pictureInPictureElement` | null | null / null |
| `HTMLVideoElement.requestPictureInPicture` | rejected NotSupportedError (the specification's first step when Picture-in-Picture is not enabled) | rejected InvalidStateError (no metadata yet) / the same |
| `Document.exitPictureInPicture` | rejected InvalidStateError (no element is in it) | rejected InvalidStateError / the same |
| `HTMLMediaElement.mediaKeys` | null | null / null |
| `HTMLMediaElement.setMediaKeys` | resolved for null; rejected NotSupportedError for a MediaKeys, which yonder cannot make | resolved for null / the same |
| `HTMLMediaElement.setSinkId` | resolved for `""` (the default device); rejected NotFoundError for any other id | `""` resolved, other rejected SecurityError / `""` resolved, other rejected NotFoundError |
| `HTMLInputElement.showPicker`, `HTMLSelectElement.showPicker` | throws NotAllowedError without user activation; with it, opens yonder's picker where the control has one and otherwise does nothing (HTML: "show the picker, if applicable"), so this row is F:U only in its refusal | NotAllowedError / NotAllowedError |

`queryCommandSupported` is the one row where yonder's honest answer
differs from both browsers: they edit, yonder does not. A page that asks
first and is told no keeps its own fallback, which is the point.

### F:O: left out until the feature is built

Off the sampled set none of these is added (R1). Their rows on the sampled
set (the aria element reflections, `contentEditable`, `isContentEditable`,
`editContext`, `activeViewTransition`, `pseudo`, `ariaNotify`,
`computedStyleMap`, `setHTML`, `attachInternals`) take the forms § The
sampled set gives them, and the safe partial updates off the sampled set
(CharacterData's and ShadowRoot's) join this table (R6, question 4).
Each family's reason:

| Members | Why not now |
|---|---|
| `inert`, `popover`, `showPopover`, `hidePopover`, `togglePopover`, `popoverTargetElement`, `popoverTargetAction`, `command`, `commandForElement` | A page that finds these trusts the browser to lock, hide and light-dismiss content. A member with no behaviour would leave the locked page live and the hidden content showing. Chris's concern about protective features applies directly. They are a feature to build (the top layer, inertness), not a member to add |
| `designMode`, `Selection.modify` (and `contentEditable`, `isContentEditable` and `editContext` off the sampled set, where they do not occur) | Editing. A page that finds them edits through them. On the sampled set R3 builds `contentEditable` as a reflection and `isContentEditable` as false for every agent, with a DEBTS row for "not editable" (§ contentEditable), and `editContext` as a Chrome-keyed null |
| The seven `aria...Element(s)` element reflections | Moved by R3: built for real in slice 2, for every agent (§ The aria element reflections); they are attribute reflection, which needs no accessibility tree |
| `evaluate`, `createExpression`, `createNSResolver` | XPath. Nothing in the specification fails: a page calls `evaluate` and uses its result. An XPath engine is its own arc |
| `caretPositionFromPoint`, `caretRangeFromPoint` | Hit testing to a text position, which yonder's layout does not answer |
| `setStdDeviation`, `setOrientToAngle`, `setOrientToAuto`, the seven SVGAnimationElement methods, SVGSVGElement's `createSVG...` factories but `createSVGRect`, `createSVGPoint`, `createSVGMatrix`, `createSVGTransform` and `createSVGTransformFromMatrix`, `checkEnclosure`, `checkIntersection`, `getEnclosureList`, `getIntersectionList`, `pauseAnimations`, `unpauseAnimations`, `animationsPaused`, `getCurrentTime`, `setCurrentTime` | Boxes of what is drawn, SMIL and the SVG value types (SVGLength and the rest are name-only interfaces in yonder; SVGRect, SVGPoint, SVGMatrix, SVGTransform and SVGAnimatedNumber have their members). Each returns numbers a page draws with; there is no failure to give |
| `attachInternals` | Form-associated custom elements: ElementInternals does not exist |
| `computedStyleMap` | CSS Typed OM |
| `setHTML` (Element, ShadowRoot), and the safe partial updates off the sampled set | The safe form needs a sanitizer (R6, question 4); Element's throw NotSupportedError under a Chrome agent (§ The sampled set) |
| `captureStream` (canvas, media), `srcObject`, `transferControlToOffscreen`, `requestVideoFrameCallback`, `cancelVideoFrameCallback`, `addTextTrack` | Media capture, OffscreenCanvas, the video frame callback and text tracks: each returns an object of a feature that does not exist |
| `CanvasRenderingContext2D.filter` | It stores a filter the canvas would then not draw. Unlike the text settings, a filter can be how a page blurs something on purpose |
| `HTMLIFrameElement.csp` | Reflecting it tells the page the frame's policy is enforced. It is not, and a security policy must not be pretended |
| `activeViewTransition` (Document, Element), `Element.pseudo` | View transitions; CSSPseudoElement |
| ProcessingInstruction's seven attribute methods | A new DOM proposal yonder's tree cannot hold (attributes on a processing instruction) |
| `Document.ariaNotify`, `Element.ariaNotify` | No accessibility layer to notify |
| `Screen.onchange` | Screen is not an EventTarget in yonder (a chain difference below) |

### N: not in a standard and not in two engines (rule 7)

A member counts as in a standard when the pinned WPT checkout's IDL for
it comes from a WHATWG standard, a W3C working group's draft or a CSS
working group's draft (the IDL file's `Source:` line names which). An
incubation (WICG, Privacy CG, Immersive Web) or a `.tentative` IDL does
not count by itself; such a member goes in only if Firefox 161 also has
it (R6 answered yes, and WebKit's members stay out off the sampled set
until a capture shows two engines). The 106 rows left out; the 31 of
them on the sampled set take the forms § The sampled set gives them,
under a Chrome agent:

| Members | Reason |
|---|---|
| The stream partial updates: `streamHTML`, `streamHTMLUnsafe`, `streamAppendHTML`, `streamPrependHTML`, `streamBeforeHTML`, `streamAfterHTML`, `streamReplaceWithHTML` and their `Unsafe` twins (Element, CharacterData, ShadowRoot; 26 rows) | In no IDL of the checkout, absent from Firefox |
| `onbeforecopy`, `onbeforecut`, `onbeforepaste`, `onsearch`, `onwebkitfullscreenchange`, `onwebkitfullscreenerror` (Document, Element), `onmousewheel` (Document, HTMLElement, SVGElement) | Chrome's own names; in no IDL; absent from Firefox |
| `onscrollsnapchange`, `onscrollsnapchanging` | Chrome's names; the CSS draft names these events `snapchanged` and `snapchanging` |
| `onfreeze`, `onresume` (Page Lifecycle), `oninstallresult` (Web Install), `onbeforexrselect` (WebXR DOM Overlays) | Incubations; absent from Firefox |
| `xmlEncoding`, `xmlVersion`, `xmlStandalone` | Removed from DOM; absent from Firefox |
| `webkitHidden`, `webkitVisibilityState` | Prefixed twins of `hidden` and `visibilityState` (which yonder has); absent from Firefox |
| `Window.TEMPORARY`, `Window.PERSISTENT` | The old file-system API's constants; in no IDL |
| `Selection.baseNode`, `baseOffset`, `extentNode`, `extentOffset` | In no IDL (Selection API names `anchorNode` and the rest, which yonder has) |
| `MouseEvent.fromElement`, `toElement` | In no IDL; absent from Firefox. On the sampled set: real, Chrome-keyed (R3) |
| `Element.scrollIntoViewIfNeeded` | In no IDL; absent from Firefox. On the sampled set: real, Chrome-keyed (R3) |
| `SVGGraphicsElement.nearestViewportElement`, `farthestViewportElement` | Removed in SVG 2 |
| `HTMLCanvasElement.content`, `onpaint`, `onelementgeometryupdate`, `requestPaint`, `captureElementImage`, `clearElementGeometry`, `getElementImageDefaultSize`, `getElementTransform`, `updateElementGeometry` | An experiment of Chrome's (HTML in canvas); in no IDL |
| `interestForElement` (a, area, button, SVG a) | Interest invokers: a `.tentative` IDL, absent from Firefox |
| `focusGroupStart` (HTMLElement, SVGElement) | In no IDL; absent from Firefox |
| `HTMLIFrameElement.allowPaymentRequest` | Removed from HTML |
| `HTMLIFrameElement.credentialless`, `privateToken`, `Document.hasPrivateToken`, `hasRedemptionRecord`, `hasUnpartitionedCookieAccess` | Incubations; absent from Firefox |
| `HTMLInputElement.incremental` | In no IDL |
| `createValueRange` (input, textarea), `Range.expand` | In no IDL |
| `webkitAudioDecodedByteCount`, `webkitVideoDecodedByteCount`, `webkitDecodedFrameCount`, `webkitDroppedFrameCount` | In no IDL (Media Playback Quality's `getVideoPlaybackQuality` is the standard's) |
| `HTMLTemplateElement.shadowRootReferenceTarget` | In no IDL of the checkout |
| `MessageEvent.userActivation`, `UIEvent.sourceCapabilities`, `AnimationEvent.pseudoTarget`, `UIEvent.pseudoTarget` | In no IDL, or an incubation; absent from Firefox |
| `ShadowRoot.getSelection` | In no IDL; absent from Firefox |
| `Element.ariaActionsElements` | In no IDL of the checkout |
| `EventTarget.when` | Observable, an incubation; absent from Firefox |
| (window only) `ondeviceorientationabsolute`, `onappinstalled`, `onbeforeinstallprompt` | Chrome's own or an incubation's; absent from Firefox |

## The shape, proved against Chrome 159

Every row here was read off `reports/chrome159.txt`; yonder's existing
members already have the same shape where nothing else is said.

| Question | Chrome 159 | This design |
|---|---|---|
| Which prototype | The interface's: a GlobalEventHandlers member on HTMLElement, SVGElement and Document (and window itself); an HTMLOrSVGElement member on HTMLElement and SVGElement; ARIAMixin's on Element | The interface's, except where yonder already places the whole family elsewhere (the list below): the new GlobalEventHandlers rows go where yonder's existing handlers are, on Element.prototype |
| Accessor descriptor | `{get, set, enumerable: true, configurable: true}`; no setter for a readonly attribute | `d_accessor`'s, the same |
| Getter and setter names and lengths | `get alt`/0 and `set alt`/1 | the same (`d_accessor`) |
| Method descriptor | `{value, writable, enumerable, configurable}`, all true; `name` and `length` as the IDL | `d_method`'s, the same |
| A wrong receiver (a plain object) | TypeError "Illegal invocation" from the getter, the setter and a method | TypeError, with libdom's message |
| The prototype as receiver | TypeError, as a plain object | the same |
| A receiver of another element kind | TypeError | TypeError: a row is brand-checked against its interface (below) |
| An instance's own properties | none (an element has no own property; a document has `location`, an event `isTrusted`) | none: every row is on a prototype |
| `Function.prototype.toString` of a getter | `function get alt() { [native code] }`, one line | `function get alt() {` newline `    [native code]` newline `}` (QuickJS's form; an existing difference) |
| A constant | `{value, enumerable: true}`, not writable or configurable, on the prototype and the constructor | the same |
| The constructor's `length` and a member's own names | `length`, `name` in that order, no `prototype` | the same |

### Where yonder's existing shape differs from Chrome's for all members

These are not fixed here (the brief's rule). Each is a later slice or a
DEBTS row; the capture test's expectation file names each one, so none
can change unnoticed:

1. ~~**Methods are not enumerable.**~~ Paid 2026-12-25: `d_method`
   defines an operation writable, enumerable and configurable, as WebIDL
   and both browsers do (DEBTS, "WebIDL operations are not enumerable").
   485 methods of interfaces both have had differed only in this.
2. **`Function.prototype.toString` is QuickJS's three-line form.** Chrome
   prints one line; Firefox prints three lines and omits `get `.
3. **The wrong-receiver message** is libdom's ("Expected a node from this
   binding cluster"), not "Illegal invocation". Both are TypeErrors.
4. **The Event constants are not enumerable** (`NONE`, `CAPTURING_PHASE`,
   `AT_TARGET`, `BUBBLING_PHASE`, on the prototype and the constructor),
   and **Event.prototype has no `Symbol.toStringTag`**.
5. **Some HTMLElement members live on Element.prototype**:
   `offsetParent`/`offsetTop`/`offsetLeft`/`offsetWidth`/`offsetHeight`
   are on Element (Chrome: HTMLElement), and Attr carries Node's members
   itself (26). The handlers were on Element too, and the body's
   window-reflecting ones (`onblur`, `onerror`, `onfocus`, `onload`,
   `onresize`, `onscroll`) were Element's ordinary ones; slice 3 moved them
   to Chrome's places (§ Slice 3's design state), and slice 4a moved
   `blur`, `focus` and `click` (HTMLElement, SVGElement and MathMLElement),
   so this item is the rest.
6. **`Document.location` is on the prototype, not an unforgeable own
   property of each document, and its setter takes no receiver**:
   `Object.getOwnPropertyDescriptor(Document.prototype, 'location').set.call({}, x)`
   navigates the page. Found while probing (the probe had to skip that
   call). The receiver check is slice 0 and takes the second half of
   this item away when it lands; the prototype placement stays listed.
7. **[LegacyLenientThis] is not honoured**: Document's
   `onreadystatechange`, `onmouseenter` and `onmouseleave` answer undefined
   to a wrong receiver in Chrome and throw in yonder.
8. **A promise attribute throws instead of rejecting** on a wrong receiver
   (Animation's `finished` and `ready`).
9. **Setters that Chrome has and yonder lacks**: `Animation.timeline`, Document's
   `fullscreen`, `fullscreenEnabled` and `fullscreenElement`
   ([LegacyLenientSetter]), `StyleSheet.disabled`. **Setters yonder has
   and Chrome lacks**: `HTMLSelectElement.type`, `HTMLTextAreaElement.type`
   (readonly in HTML).
10. **The mixin reflections' brand check is "an element"**, not the
    interface (mixin.c's `hidden`, `lang`, `dir`, `tabIndex` and the rest
    accept any element), where elements.c's rows check the kind exactly.
11. **Event fields are own data properties of each event** (AnimationEvent,
    HashChangeEvent, PopStateEvent, MediaQueryListEvent, ...), where the
    standards put prototype accessors. The A rows move the experiment's
    ones; the rest are the same difference.
12. **Chains**: Screen is not an EventTarget; Chrome 159 has NodeRange
    between AbstractRange and Range and puts CSSConditionRule and
    CSSGroupingRule above the rules that inherit them;
    `IntersectionObserverEntry.length` is 1 in yonder and 0 in Chrome.
13. **The style object's names**: left the list with slice 1, which
    took Chrome's shape (§ The style object). One part of it stays: an
    expando on a style object lists before its indices, where Chrome lists
    the indices first, because the engine lists an exotic object's own
    names after its ordinary ones (every libdom collection's indices do
    the same).

Review 1 adds the differences its forms make on purpose:

14. **`isContentEditable` is false** on an element Chrome would edit
    (Chrome: true for `contenteditable=""`, `"true"`, `"plaintext-only"`
    and their descendants, attached or not).
15. **`Element.pseudo('::before')` is null**; Chrome answers a
    CSSPseudoElement. Both answer null for a pseudo-element that does not
    exist.
16. **`HTMLImageElement.loading` reads `"eager"`** with no attribute,
    HTML's default; Chrome 159 reads `"auto"` (R6, question 10).
17. **The style object's listing leaves out nine `epub…` names** Chrome
    lists (`epubCaptionSide` and the rest) and has no property for:
    `'epubCaptionSide' in style` is false in Chrome, its value undefined.
    yonder lists only names it answers for.
18. **`maskPositionX` and `maskPositionY`** are style names yonder draws
    and lists that Chrome 159 has not (libgarb reads the `mask-position-x`
    and `-y` longhands).
19. *None:* `HTMLTemplateElement.shadowRootMode` reflects as Chrome 159's
    does, now that the document parser makes declarative shadow roots
    (§ Declarative shadow roots in the document, as built). The number is
    kept so the others keep theirs.

## One table, not four hundred functions

libdom already reflects through tables (`DReflection` rows in elements.c,
controls.c, frames.c, media.c, video.c, shadow.c, read by
`d_reflection_get` and `d_reflection_set`). This work adds rows, one new
reflection kind and two small tables, in one new file,
`userland/libdom/members.c`, so the new members are in one place and the
existing tables are not reshuffled.

### What a row holds

As built in slice 2, a row is a reflection and where it lives:

```c
typedef struct {
    DReflection rule;   /* the property, its attribute, its kind and the
                         * kind's keywords, missing and invalid values */
    uint8_t where;      /* the D_PROTO_* whose prototype holds it, and the
                         * interface a receiver must implement */
    const char *svg;    /* an SVG element interface's name (name_only.c's
                         * row), or NULL */
    bool readonly;
    bool null_removes;  /* an enumerated attribute whose null or undefined
                         * set removes it (script's referrerPolicy) */
} DMember;
```

- **The reflection** is the existing `DReflection` and its kinds, plus
  two: `K_STRING_NULLABLE` (`role` and the 43 ARIA strings: null with no
  attribute, a set of null or undefined removes it) and `K_STEPS`, whose
  `number` names a step function in members.c for the rows with HTML's
  own steps (the ones that read an ancestor or the form owner, the nonce
  slot, a script's force async, Document's colours, contentEditable,
  `part`, and the aria element reflections, whose slot rides in
  `number`'s second byte). A
  `K_ENUM` row with no missing value reads null with no attribute
  (`crossOrigin`), and a set of null or undefined removes the attribute
  (Chrome 159 on `pages/undef.html`, for every element's `crossOrigin`).
  LegacyNullToEmptyString rows (`border`, `marginHeight`, `marginWidth`)
  are `K_STRING_NULL_EMPTY`: null writes `""`, undefined `"undefined"`.

The forms later slices add widen the row with what they need:

- **M_HANDLER** points at a handler type (below).
- **M_STATE** and **M_METHOD** point at a magic number in a switch, one
  per family file (the event fields in event.c and webanimation.c, the
  canvas settings in the canvas file, the namespace walk in node.c, and so
  on), so each member's behaviour lives beside what it reads.
- **M_CONST** points at a value.

The brand check is the interface's: the receiver must be a node of this
binding cluster whose kind is `where` or inherits it (a walk up
`d_proto_parent`, at most four steps), and, for `svg`, an SVG element with
that tag. That is WebIDL's "implements", and it is what makes a getter
taken off HTMLImageElement.prototype throw on a div, as Chrome's does.

### How the installer walks it

`d_members_install(dom, ctx, global)` runs once per binding, as the row
after `d_elements_install` in the Modern Web table (modern.c; it comes
before the custom-elements row, which wraps setters with
[CEReactions]), so every realm gets every
row: the page's, a frame's (`os64_dom_create_in_realm`,
`os64_dom_create_child`) and a second window's (`window.open`). For each
row whose gate is open it defines one accessor (`d_accessor`, with a
setter unless the form or the reflection is readonly) or one method
(`d_method`) on `dom->prototypes[where]`, or on the SVG interface's
prototype; a constant goes on the prototype and the constructor. The
handler rows for window go on the global, and the body's WindowEventHandlers
rows read and write window's slots, as the existing nine do. Nothing else
runs at start-up: no per-node state, no per-document state. A row gated
on a Chrome agent is skipped here (next section).

### What is keyed on the Chrome agent

R2: a member built for real (R, H, A, K, M, F:U) is every agent's; a name
that exists only because a current Chrome lists it (R3's forms, the
Chrome-only handler names, the undrawn style names) is there only while
the binding's agent claims Chrome, and under yonder's own agent it is
absent, so every feature question stays as honest as it is today.

- **The agent** is `d_agent_changed`'s state (classic.c): the host sets
  it after the binding is made and again whenever it changes, and
  `d_chrome_agent` (chrome.c) brings the binding's Chrome-only members to
  it, recording the major in `dom->chrome_major` only once they all match
  it.
- **A table row** gated `G_CHROME` is put in place by `put_in_place` and
  taken away by `take_away`, through one call each into members.c
  (`d_members_chrome(dom, ctx, bool shown)`), which walks the table for
  `G_CHROME` rows and defines or deletes each on its prototype. Both are
  all or nothing, as chrome.c's own members are: a refused definition
  takes every one of them away again.
- **The style names** need no install: the style object's exotic lookup
  (§ The style object) answers an undrawn name only while
  `dom->chrome_major` is not 0, and lists those names only then. A page
  holding a style object sees them appear and go with the agent.
- **A frame's realm** takes its root's agent (yonder's scripts.c gives a
  frame the root's provider) and is brought to it with the root at every
  change (`yonder_scripts_agent_changed` sets each live frame's), so a
  frame's binding runs `d_chrome_agent` for itself. **A second window**
  (`window.open`) is a yonder of its own with scripts of its own, which
  set its binding's agent by the same call. Neither inherits the opener's
  members: each binding installs its own.
- **The capture test runs both ways** (§ Proof): its differences file
  names the agent a difference is expected under.

### Handler types beyond the mask

A handler today is an event kind in `kinds[]` (event.c), counted in
`listen_counts` and given a bit in the public `os64_dom_handler_mask_t`
(128 bits), which `os64_dom_listens` and yonder's scripts read to know
which events a page listens for. 74 kinds are used; the transition-names
builder appends eight. The 46 new names here, and window's four, would
pass 128.

Most of them need no bit: the host never asks whether a page listens for
`onstorage` or `onbeforeprint`, because it never raises them. So the new
names are a second range, **uncounted handler types**: a table of type
names with the content attribute each answers to, a handler slot per
target keyed by type string (as `slot_find` already keys slots), activated
from a content attribute through `handler_kind`'s lookup extended to this
table, and invoked by dispatch as any listener is. They have no
`D_EVENT_*` number and no mask bit. The day the host needs to know whether
a page listens for one (yonder starts raising `dblclick`, say), that type
moves to the counted range, which is a row moved and a bit spent. Neither
range renumbers the other, so this work and the transition names can land
in either order.

### What it costs

Measured with `tools/frames_cost.sh` (`--start` on a page of one
paragraph, `START_NEED=1`, 100 or 200 pages, `taskset -c 10`), on the host,
on a machine shared with two other builders (load average 27 throughout,
every fenced CPU busy). Bytes held are exact and repeatable; times are not
(each mode varied by 40% between runs), so the time below is the minimum
of six runs and is a direction, not a number.

| Build and mode | Held after start | Binding, min of 6 |
|---|---:|---:|
| This branch's base (`opus/frame-window-kept`) | 2,749,659 B | 9.9 ms |
| The experiment, every stand-in | 3,488,371 B | 12.3 ms |
| The experiment without its member, method and style stand-ins | 2,918,195 B | 9.2 ms |
| The experiment with nothing of its own | 2,749,667 B | |

The experiment's stand-ins are hollow, but each is the same object a real
member is (an accessor pair or a method made per realm), so they price the
install: **its 400 accessor rows held 194,392 B (486 B a row), its 178
methods 56,976 B (320 B a method), and its 441 style names in three
spellings 333,072 B.**

This design installs about 290 accessor pairs (120 reflections, 43 simple
attributes, 4 constants, and about 120 handler pairs once each handler
name is placed on Element.prototype, Document.prototype, window and the
body) and 53 methods: **about 157 KB a realm, 5.7% of the base's held
bytes**, a little over the 5% line the SVG-names slice used, before
review 1's additions (the sampled set's 46 Chrome-keyed rows cost only
under a Chrome agent). The undrawn style names cost nothing per realm,
and R4 removes the drawn names' accessors (about 900 in three spellings
on the style prototype, and the computed prototype's set), which is
where the experiment's largest cost was. Slice 1 measured what that gave
back (§ The style object, as measured): 726,816 B a realm, a quarter of
the base, which pays for every member this design adds more than four
times over.

After start-up, a member nobody reads costs nothing: it is a property on a
prototype, it adds no field to a node, a wrapper or a document, and a
reflection reads its attribute only when called. A handler slot exists
only once a handler is set.

If the architect wants the 5% line held, the lever is a libjs patch that
makes a native accessor's functions on first touch (QuickJS already makes
some built-in properties lazily, `JS_PROP_AUTOINIT`, but only for values).
Each slice measures held bytes and binding time before and after, on a
quiet machine, and reports both; I lean to building without the patch and
deciding on the measured number.

## The style object

### One shape, Chrome's (R4)

Every style name is an **own data property** of the declaration,
`{value, writable, enumerable, configurable}`, answered by its exotic
methods (`d_style_exotic`, style.c), which already answer its indices.
Drawn names are read and written through libgarb exactly as their
accessors read and write them today; undrawn names read `""` and keep
nothing. CSSStyleDeclaration.prototype keeps its nine members and nothing
else: `cssText`, `length`, `parentRule`, `cssFloat` (an accessor, as
Chrome's is), and the five methods. The three spellings of every drawn
name stop being accessors on the prototype, which gives back their
function objects and properties in every realm (§ Slices, slice 1's
measurement). Two WPT pages in css/cssom assert the standard's shape, an
attribute on the prototype, and fail here as they fail in Chrome 159:
`cssstyledeclaration-properties.html` and the `CSSPageDescriptors ... must
inherit property "margin…"` lines of `idlharness.html`.

Chrome 159's answers on `pages/review1.html`, which are the rules:

| Verb | Chrome 159 | Here |
|---|---|---|
| read a name, any spelling | own, `ecw`, the value | the drawn name's value as `getPropertyValue` reads it; `""` for an undrawn one |
| set a name | the value is set, `cssText` follows | a drawn name: the setter's work (the same `write`); an undrawn name: the value converted to a string and nothing kept |
| set `null` | the name emptied | as the setter does today |
| `defineProperty` with a plain value | runs the set | the set |
| `defineProperty` with a getter or setter | an ordinary own property that shadows the name until it is deleted, listed once | the same: defined on the object with the exotic methods passed by, which the engine reads before them; the listing leaves the name to the engine's ordinary keys (`D_STYLE_SHADOWED`) |
| `defineProperty` asking `configurable`, `enumerable` or `writable` false (the kit's `pages/cold1.html`) | succeeds, `Reflect.defineProperty` true; a value given is set, and every attribute stays true | the same. A computed declaration refuses any of them, and a value, with NoModificationAllowedError, and lets `{}` succeed, as Chrome's does |
| `Object.preventExtensions`, `seal`, `freeze` | TypeError (`Reflect.preventExtensions` false); the object stays extensible | the same (the exotic `prevent_extensions` refuses), on both declarations |
| `delete` | true, nothing changes | true, nothing changes; a shadowing own property is deleted |
| `'color' in CSSStyleDeclaration.prototype` | false | false |
| an expando | own, `ecw` | the same, ordinary |
| where an expando and a symbol sit in `Reflect.ownKeys` (`pages/cold1.html`) | after the indices, ahead of the names | ahead of the indices, as the engine lists an exotic object's keys after its ordinary ones: DEBTS.md's row "A style object's expandos list ahead of its indices" |
| `Object.keys`, `for…in` | the indices, then the camel names (`webkitFoo` for a `-webkit-` name, `float`, not `cssFloat`); `for…in` adds the prototype's enumerable members | the same set |

**Spellings.** A name answers to its dashed spelling (lowercase only, so
`Color` is no name), its camel-cased one, and a `-webkit-` name to both
`Webkit` and `webkit` before its camel case. `cssFloat` is the
prototype's accessor and no own name, as in Chrome; `float` is the own
name.

**The lookup.** The engine gives the exotic methods an atom. Its text is
taken with `JS_ToCStringLen`, which for an ASCII string answers the
string's own bytes and allocates nothing (the index test already does
exactly this on every property read of a style object), and found, as it
is, in one hash table whose keys are every spelling of every name in two
tables:

- the **drawn** names: every name `garb_prop_name_at` enumerates
  (longhands, shorthands, aliases, flow-relative names) that
  `garb_prop_known` knows with the Modern Web switch on, each marked
  when only the switch knows it, so one table answers either switch
  (about 360 names; `kDrawn`, style.c);
- the **undrawn** names, one static table (`style_undrawn.h`) sorted by
  dashed name, answered only while `dom->chrome_major` is not 0 (§ What
  is keyed on the Chrome agent). Under yonder's own agent an undrawn name
  is no property at all, as before.

The table and its spellings are made once in the process, at the first
binding's install. An index and a symbol are answered before the search.
A key that is no name falls through to the prototype, so
`style.setProperty` and an expando cost the index test and one hash of
their bytes, and seldom a comparison.

The exotic methods take `set_property` as well as the four the indices
use, so a write runs the setter's work once; without it the engine would
make a write a read and then a definition. A miss passes the write to
the prototype with the receiver, as storage.c's `storage_set` does. A
read needs no `get_property`: the engine asks `get_own_property` for the
descriptor, which is the value and three flags, and a miss there goes on
to the prototype by itself.

**Listing** costs a read of every name: `get_own_property_names` lists
the indices and then the names, and the engine then asks
`get_own_property` for each one's descriptor to learn whether it is
enumerable (quickjs.c, `JS_GetOwnPropertyNamesInternal`), which fills in
the value. `Object.keys(style)` and `for…in` therefore read every drawn
name of the declaration. Chrome's listing is a list of 750 names a page
walks rarely; what it costs here, and the engine patch that removes the
reads, are in § As measured. The names are listed in Chrome's order, which is
strcmp's order of the listed spelling (`webkitAppRegion` among the `w`s),
so each table keeps that order, made once with it, and a listing merges
the two.

### As measured (slice 1)

`tools/frames_cost.sh` on the host, `taskset -c 10`, nine rounds of each
part of a loop file (`style_cost.js`, kept with the kit's captures),
median round, three builds side by side on one quiet hour: the slice's
base, the base with one change of the slice's libgarb half alone (below),
and the slice.

| Loop (a round) | Base | Base + filter | Slice 1 | Slice 1 against base + filter |
|---|---:|---:|---:|---:|
| drawn names read and written (`left`, `top`, `backgroundColor`), 20,000 | 1595.6 ms | 1137.1 ms | 1156.2 ms | +1.7% |
| drawn names read, 60,000 x 3 | 1458.4 ms | 1044.7 ms | 1040.7 ms | -0.4% |
| drawn names written, 30,000 x 2 | 1009.4 ms | 694.7 ms | 703.1 ms | +1.2% |
| a prototype member (`getPropertyValue`, `cssText`, `length`), 60,000 x 3 | 860.3 ms | 505.0 ms | 497.8 ms | -1.4% |
| dashed and webkit spellings, 30,000 x 3 | 1136.2 ms | 746.3 ms | 799.8 ms | +7.2% |
| `Object.keys(style)`, 200 | 9.9 ms | 6.0 ms | 415.6 ms | 70 times |
| a prototype method looked up alone, 60,000 | 2.43 ms | 2.39 ms | 3.08 ms | +11 ns a lookup |

Every loop allocates exactly what it did. The read and write loops are
the same within noise, so the shape is slice 1, not 1b (R4). The
spellings loop is 7% slower: a `webkitTransform` was a shape's hash hit
on the prototype and is now the name table's. A listing reads every drawn
name's value, because the engine reads each listed key's descriptor to
learn that it is enumerable: about 2.1 ms and 6,250 allocations a listing
here. DEBTS.md's row "Listing a style object's keys reads every name's
value" holds it and its cure, an engine patch.

The filter: the first round of measurement had the slice 20% slower on
every loop, the prototype member's included, which no name lookup could
explain. It was libgarb: every declaration's name, at every parse, walks
the alias and flow-relative rows with a case-folding compare, and the
slice's forty rows lengthened that walk by half. `unalias` now passes by
a row whose first letter differs before comparing it, which is what made
the base + filter build 30% faster than the base; the slice keeps it.

The cost per realm (`--start`, one paragraph, 200 pages, under yonder's
agent): held after start 2,749,739 B on the base and 2,022,923 B with
slice 1, the binding 5.8 ms and 3.4 ms a page (two runs each). The first
binding in a process also makes the name table, once.

### As measured (slice 2)

The same `--start` measure, with a runtime made for every page
(`START_NEED=1`), slice 1's tree against slice 2's, two runs each,
alternated, `taskset -c 10`: the binding 2.82 and 2.84 ms a page on
slice 1, 2.89 and 2.92 ms on slice 2 (+0.07 ms, 2.6%, the table's
accessors made on every realm); held after start 2,023,035 B and
2,101,603 B (+78,568 B, 3.9%). After start a member costs nothing until
it is read: an attribute change passes the hook by its first letter, and
an element a script makes is checked once for being a script.

### The computed declaration

`getComputedStyle`'s declaration takes the same shape, as Chrome's has:

- Its prototype is CSSStyleDeclaration.prototype itself; the extra
  prototype view.c makes today, with its read-only accessors for every
  name and its indices, goes. The prototype's members answer for either
  receiver: an inline or rule style, or a computed declaration, which
  view.c answers (`d_computed_member`: `cssText` reads, `setProperty`,
  `removeProperty` and a `cssText` set throw NoModificationAllowedError,
  as Chrome does).
- Every name is own data, `ecw`, in every spelling, and listed once, by
  the inline style's spelling and order, after the indices (Chrome lists
  1230 own properties for its indices and names); `cssFloat` is not
  own. A read is view.c's longhand or shorthand read.
- A set of a name throws NoModificationAllowedError ("These styles are
  computed, and therefore … read-only", Chrome's message), and so does
  `defineProperty` with a value.
- Indices are own data, `{enumerable, configurable}`, not writable.
- Undrawn names read `""` there under a Chrome agent, as on the inline
  style.

### What the undrawn names are

The undrawn names (groups A, B, C and E, and the eight group D names
that are no alias; `MEMBERS_STYLE.tsv`'s `undrawn` rows, 390 at slice 1,
the counts below; a name leaves when libgarb learns it, as
`background-attachment` has, § How a name leaves the list) need nothing
from libgarb, because libgarb does not know them: `setProperty` and
`cssText` drop them, `getPropertyValue` answers `""`, a sheet's
declaration of one is dropped by the parser, and `CSS.supports` and
`@supports` answer no, under every agent. Only their presence as
properties is the Chrome agent's.

Each name's group names its debt in DEBTS.md, one row per group, written
in slice 1:

| Group | Names | The debt |
|---|---:|---|
| A: protects or hides | 18 | Each is a protective feature to build before a page can rely on it. `-webkit-text-security`, `content-visibility`, `contain`, `interactivity` and `backface-visibility` were the five to build first in the group's note to Chris |
| B: changes what the person can do | 89 | Anchor positioning, scroll snap, scroll-driven animations, overscroll, containers and the rest |
| C: changes how a page looks | 240 | Each drawn property the page asked for and did not get |
| E: names that are not element properties | 35 | None for the 25 that Chrome also keeps empty (descriptors of `@font-face`, `@counter-style`, `@property` and the like). Chrome stores a value for ten (`app-region`, `-webkit-app-region`, `overlay`, `page-margin-safety`, `page-orientation`, `size`, `speak`, `-webkit-font-smoothing`, `-webkit-text-decorations-in-effect`, `window-drag`) and answers yes; here they read `""` and answer no like group C |
| D without an alias | 8 | `grid` and `grid-template` (shorthands libgarb does not read), `-webkit-background-size` (libgarb refuses it as an alias: one length means both sizes), `-webkit-border-horizontal-spacing`, `-webkit-border-vertical-spacing`, `-webkit-transform-origin-x`, `-y`, `-z` (halves of properties, which Chrome keeps as longhands of their own) |

The eleven transition names (`transition`, its five longhands and the
five `-webkit-transition` spellings) are not in the list: libgarb reads
them, as the transitions builders made it (rule 6). The four
`view-transition-...` names are group C and are in it.

### Group D: aliases

Of group D's 48 names, 34 are aliases of a property libgarb reads
(Chrome's `cssText` after setting one names the twin; `MEMBERS_STYLE.tsv`
names each twin): `grid-column-gap` and `grid-row-gap` (`column-gap`,
`row-gap`), `-webkit-column-gap`, `-webkit-opacity`, and the `-webkit-`
logical names (`-webkit-margin-start` is `margin-inline-start`,
`-webkit-border-after-color` is `border-block-end-color`,
`-webkit-logical-width` is `inline-size`, and so on). They become rows of
libgarb's `kAliases`, drawn names for every agent (rule 4). Thirty of them
name a flow-relative property, which is itself a `kLogical` row; `unalias`
follows the alias and then the logical row, once each, so
`-webkit-margin-start` reaches `margin-left` in yonder's one writing mode.

Six more are flow-relative longhands Chrome keeps as properties of their
own, not aliases: `border-start-start-radius`, `border-start-end-radius`,
`border-end-start-radius`, `border-end-end-radius`, `overflow-block` and
`overflow-inline`. They map to a physical property in yonder's one writing
mode exactly as `kLogical`'s rows do (`border-top-left-radius` and the
rest, `overflow-y`, `overflow-x`), and become `kLogical` rows (R6,
question 6).

The remaining eight are in the undrawn list.

### How a name leaves the list, and the test that it does

When libgarb learns a name (a `kProps`, `kAliases`, `kLogical` or
shorthand row), the name must leave the undrawn list in the same change.
A host test enforces it, in the DOM host suite's style part:

- For every name in the undrawn list, `garb_prop_known(name, len, false)`
  is false. A name that is in both fails the test, naming the name.
- For every alias and flow-relative row of group D, `garb_prop_known` is
  true, `CSS.supports(name, value)` answers yes for a value its twin takes,
  and a value set through the alias reads back through the alias. Read
  back through the twin it does not, nor does `cssText` name the twin as
  Chrome's does: an inline style keeps its text as written, which is
  DEBTS.md's row on serialization and every alias's already.
- For every undrawn name, in all three spellings, on an inline style and a
  rule's style, under a Chrome agent: the descriptor is own data `""`, a
  set leaves `""`, `cssText` does not change, `getPropertyValue` is `""`,
  `CSS.supports` is false, and a sheet declaring it leaves no trace in the
  rule's `cssText`. Under yonder's own agent the name is no property, and
  `CSS.supports` and the sheet are as before.
- The transition names are in neither the undrawn list nor the alias rows:
  they are libgarb's own (rule 6).
- A name that leaves the list leaves `tools/members/differences.txt` in
  the same change: the members part fails on a listed difference that no
  longer differs, and the style object now holds the name as Chrome's does.

A name libgarb learns as a Modern Web property (marked in `kProps`, as
`background-attachment` is) is unknown with the switch off, and is then in
neither table: under a Chrome agent with the switch off the style object
does not hold it, as it holds no other marked name.

## Frames and windows

Every member is installed by `install_binding`, which every realm goes
through, and a Chrome-keyed row by `d_chrome_agent`, which every realm's
binding runs for itself (§ What is keyed on the Chrome agent). The proof
is cases added to existing host fixtures:

- `tools/test_dom_own_realm.inc`: for every row of the table (the test
  walks the table itself, so a row added later is covered), the member
  exists on the frame's prototype, is the frame's own function (not the
  parent's), and, called by the parent through the frame's window on a
  frame element, returns and throws in the frame's realm. A reflection set
  through the frame's prototype writes the frame's element's attribute. A
  Chrome-keyed row is present in the frame when the root's agent is
  Chrome's and absent when it is yonder's, and moves with the agent.
- `tools/test_dom_window_open.inc`: the same presence check on a second
  window, and one call per form.
- The style object is checked in a frame's realm in the same case: a drawn
  name is own data there, and an undrawn name reads `""` under a Chrome
  agent and is absent under yonder's.

## Proof

- **The sampled set's walk (R7).** `tools/test_dom_members_sampled.inc`
  walks the img and MouseEvent chains in a host fixture, under yonder's
  own agent and under Chrome 159's, and compares with Chrome 159's walk
  (`tools/members/chrome159_sampled.tsv`, names only: chain, prototype,
  name, form). Every name one has and the other lacks must be listed in
  `tools/members/differences.txt` (agent, chain, side, name, reason); a
  difference not listed fails, and a listed one that no longer differs
  also fails, so the list cannot go stale. The style object's own names
  are compared the same way against `tools/members/chrome159_style_names.txt`
  (Chrome's 750, in its order). The counts on this branch's base are in
  § The sampled set; each slice's commit shortens the file.
- **A capture test.** `tools/members/chrome159.tsv` holds, for every row
  of the sort that goes in, the shape Chrome 159 had (interface, form,
  descriptor, getter and setter names and lengths, and for a reflection
  the attribute a set writes). The DOM host suite runs the probe's checks
  in yonder's binding, under both agents, and compares through the same
  differences file: the differences above, the F:O and N rows, the T rows
  until the transitions builders land, and every Chrome-keyed row under
  yonder's agent.
- **Reflection rules tested per kind, not per member.** One host case per
  `DReflection` kind and per step function, run over every row of that
  kind, using WPT's `reflection.js` values (the same run of strings,
  numbers, null and objects the WPT pages use). The nullable string kind
  and the element reflections get their own cases.
- **WPT.** The runner's `html/dom/reflection-*.html` pages already run,
  with thousands of passing lines; each slice adds the lines that newly
  pass (`accessKey`, `autofocus`, img's, link's, script's, iframe's and
  source's members) to `tools/wpt/expected/html/dom.txt`'s `[passing]`
  section. `aria-attribute-reflection.html` and
  `aria-attribute-reflection.tentative.html` (which tests
  `ariaColIndexText`, `ariaDescription` and `ariaRowIndexText`, all in the
  sort) run, their lines under `[required]`, each failing with the
  switch off. `aria-attribute-reflection-enumerated.tentative.html` stays
  in `[excluded]`: it reads the ARIA strings as enumerated keywords, and
  Chrome 159 reads them as written. The `aria-element-reflection*.html`
  pages run (§ The aria element reflections says what they reach).
- **The handlers.** One host case per handler range: a property holds a
  function and coerces a non-object to null, a content attribute compiles,
  `dispatchEvent` of the type runs it, the body's WindowEventHandlers
  members are window's, and the counted range's mask is unchanged by the
  uncounted names. A DEBTS row lists the event types a handler can be set
  for that yonder never raises (R9), written with slice 3.
- **The mouse numbers.** One host case on the boxes of § The numbers a
  mouse event carries, asserting Chrome 159's numbers.
- **The unavailable features.** One case per F:U row and per R3 form,
  asserting exactly the answer in its table.
- **Mutants** are written with each slice's code (the brand check, the
  nullable kind, each step function, the exotic's set, define and list,
  the agent key, the in-both test) and not run until the architect says.

## Slices

Each slice is buildable, testable and reviewable alone, and mergeable
alone (R10), in R5's order.

0. **`Document.location`'s receiver** (difference 6): the document
   prototype's accessor refuses any receiver that is not a document of
   this binding's cluster, as the window's is refused by
   `d_member_callback`; a document answers for its own binding's window.
   The unforgeable placement (difference 6's other half) stays a listed
   difference. Proof: a host case that the getter and setter called on a
   plain object throw TypeError and navigate nowhere, and that
   `document.location` and its set still work.
1. **Style.** R4's one shape on the inline and rule style and on the
   computed declaration, the drawn names' accessors removed, the undrawn
   list keyed on the Chrome agent, the 34 aliases and 6 flow-relative rows
   in libgarb, the in-both test, the style part of the walk, the DEBTS
   rows by group. It is slice 1 if a loop that reads and writes drawn
   names is no slower within noise; otherwise the shape waits for slice 1b
   and slice 1 is the undrawn list on today's shape. Proof: the style host
   cases, `garb_prop_known` checks, a frame's style, WPT's CSSOM pages
   unchanged or better, the loop, `Object.keys(style)` and the cost per
   realm measured before and after. Difference 13 leaves the list.
   **Built** as slice 1 (§ As measured).
2. **Reflections, the sampled set first.** `members.c` with the table and
   its installer, the brand check, `K_STRING_NULLABLE`, the element
   reflections, and the sampled set's 80 reflection rows (Element's,
   HTMLElement's and img's, `contentEditable` and `isContentEditable`,
   `part`) complete; then the other interfaces' reflections and the 14
   step functions. Proof: the walk's absences shrink by the set's rows,
   the per-kind cases, new WPT reflection lines and the ARIA pages under
   `[required]`, the frame and second-window cases, the cost measured.
   **Built** as slice 2 (§ As measured (slice 2)): the walk's img
   absences went from 187 to 107 under both agents, and a second window,
   a standalone binding, installs as the first does.
3. **Handlers, the sampled set first.** The uncounted handler-type range;
   Element's and HTMLElement's 31 standard handlers complete, then the
   rest of the 46 on their includers and window's four, content
   attributes, the body's WindowEventHandlers reflecting window, and the
   never-raised DEBTS row. Proof: the handler cases, the walk, window's
   handler list against Chrome's. **Built** as slice 3 (§ Slice 3's design
   state and its two as-built parts), with every holder's names in
   Chrome's places and the body's own six reflecting window.
4. **Simple attributes, constants and methods, the sampled set first.**
   MouseEvent's six numbers, img's `x` and `y`, `currentCSSZoom`,
   `customElementRegistry` and the sampled set's 16 methods complete
   (`scrollIntoView` through its seam); then the other A, K and M rows.
   Proof: the walk, the mouse numbers' case, one host case per method
   family, WPT's DOM and HTML pages for them. **Built** as slice 4a for
   the sampled set but two families, each its own slice after it: the
   HTML family (`getHTML`, `setHTMLUnsafe` and the `Unsafe` partial
   updates, with the tree builder's declarative shadow root behind the
   fragment parser's flag, `shadow-dom/declarative` judged first), and
   `moveBefore`, which waits for a design state of its own. The other A,
   K and M rows are 4b. The HTML family is built, the fragment parser's
   declarative roots with it (§ The HTML family, as built), and so are the
   document parser's, with `Document.parseHTMLUnsafe` (§ Declarative
   shadow roots in the document, as built).
5. **R3's Chrome-keyed forms.** The 46 rows of § The sampled set's form
   table, gated on the Chrome agent, and their DEBTS rows (the
   NotSupportedError family, `pseudoTarget` on UIEvent beside
   TRANSITION_NAMES.md's row). Proof: one case each, under both agents;
   the walk's absences under a Chrome agent are the five protective names
   and the transition handlers.
6. **Unavailable features.** The 17 F:U rows, each failing as its table
   row says. Proof: one case each, both browsers' captured answers beside
   them in the test's comments.

After slice 6, as slices of their own: `inert` with the `interactivity`
style property, then the popover family (R3).

### Slice 3's design state: where the handlers go

Ruled 2026-12-21: Chrome's place for every handler, old and new. A
GlobalEventHandlers name goes on HTMLElement.prototype, SVGElement.prototype,
MathMLElement.prototype, Document.prototype and window. A
DocumentAndElementEventHandlers name (`oncopy`, `oncut`, `onpaste`) goes on
the same holders except window. Element.prototype keeps only what Chrome
keeps there. The body's and frameset's WindowEventHandlers stay as they are.
This ends difference 5's first half for the handlers.

**What Chrome 159 has, captured** on 2026-12-21 (`hplace.html`, names and
counts in `hplace-chrome159.txt`, yonder's in `hplace-yonder-members.txt`,
all in the kit's `members/` folder):

| Holder | Chrome 159 `on…` | yonder on 2026-12-21 |
|---|---:|---:|
| Element.prototype | 8 (`onbeforecopy`, `onbeforecut`, `onbeforepaste`, `onfullscreenchange`, `onfullscreenerror`, `onsearch`, `onwebkitfullscreenchange`, `onwebkitfullscreenerror`) | 68 |
| HTMLElement.prototype | 103 | 0 |
| SVGElement.prototype | 103, the same names | 0 |
| MathMLElement.prototype | 103, the same names | no interface |
| Document.prototype | 118 | 71 |
| window (own) | 127 (no `oncopy`, `oncut` or `onpaste`) | 77 |
| HTMLBodyElement / HTMLFrameSetElement | 24 each | 9 / no interface |

Every holder has its own accessor functions. HTMLElement's and SVGElement's
`onclick` getters are different objects, and each is named `get onclick`.
A getter taken from one holder throws TypeError on an object the holder's
interface does not cover: HTMLElement's on an svg, a MathML or a urn:x
element, on document or on window; Document's on a div; SVGElement's on a
div. Element's `onfullscreenchange` reads null on a urn:x element.
(`brand.html`, `brand-chrome159.txt`)

Of yonder's 68 names on Element, the two fullscreen names stay. The other 66
move, and every one of them is a Chrome HTMLElement name. Chrome's
HTMLElement has 37 names yonder lacks:
- 31 are § H's standard handlers;
- five are the Chrome-keyed R3 names (`onmousewheel`, `onbeforexrselect`,
  `oninstallresult`, `onscrollsnapchange`, `onscrollsnapchanging`);
- one is `onslotchange`, behind the shadow-tree switch.

#### 1. Cost per realm, measured

The measurement follows § What it costs: `frames_cost.sh`, `--start`,
`START_NEED=1`, frames on, one paragraph's page 200 times, CPU 10, before
and after on the same tree.

The experiment ran on a scratch copy of 988069fbf and was not committed. It
moved every Element handler but the two fullscreen ones to three holders:
HTMLElement, SVGElement and a third prototype standing in for MathMLElement.
That is 66 names, so 132 accessors more than today.

| Build | held after start | binding ms a page (median of 8) |
|---|---:|---:|
| today | 2,095,537 | 3.05 |
| three holders, an accessor pair each (Chrome's shape) | 2,151,689 (+56,152, +2.7%) | 3.12 (+2%, inside the runs' own spread of 2.92 to 3.14) |
| three holders sharing one pair (measured over 3 runs) | 2,102,569 (+7,032, +0.3%) | no difference |

A pair costs about 425 bytes. Chrome's full set is 103 names on three
element holders where today's shape would put them on one. That is 206
pairs more than that shape, about 88 KB a realm, or 4.2%. Sharing one pair
across the three holders would cost about 11 KB (0.5%). Document and window
hold their own pairs in either shape, as they do today.

**Sharing would be visible to script in two ways.**
- `Object.getOwnPropertyDescriptor(HTMLElement.prototype, 'onclick').get
  === Object.getOwnPropertyDescriptor(SVGElement.prototype, 'onclick').get`
  would be true where Chrome says false.
- A shared getter cannot know which holder it was taken from, so it cannot
  throw as Chrome's does when HTMLElement's getter is called on an svg
  element.

**Lean: Chrome's shape**, an accessor pair per holder, for 4.2% of a realm
when all 103 names are in. That is about what § As measured (slice 2) paid
for the sampled set's reflections. The cost comes from the number of
function objects and not from the move itself. If it ever has to come down,
every pair yonder makes would shrink with it, so it is not this slice's
lever.

#### The brand check the move needs

Today a handler getter takes any event target of the binding
(`handler_property` → `target_entry`), whichever holder it was taken from.
Once the handlers are on four holders, that is a shape difference a walk can
see.

The holder's interface goes into the accessor's magic as a small code beside
the kind and `D_SET`. The codes are: any target (a plain target's own
handlers: AbortSignal, FileReader and the like), an HTML, SVG or MathML
element, Document, window, any element (Element's own handlers), and
ShadowRoot. `handler_property` checks the receiver against the code before
anything else and throws TypeError otherwise. That costs one comparison a
call and nothing a realm. Window keeps its own path: a call with no receiver
and a WindowProxy both resolve to window, as they do today.

#### 2. MathMLElement: whole

Chrome 159's MathMLElement:
- Its chain is MathMLElement → Element → Node → EventTarget.
- `new MathMLElement()` throws TypeError.
- Every element in the MathML namespace is one, whatever its name (`math`,
  `mi`, `semantics`, `annotation-xml`, an unknown `foo`, `MI` in another
  case).
- Its `tabIndex` reads -1.

Its own members, 114:
- the 103 handlers;
- `autofocus`, `dataset`, `nonce`, `tabIndex` (HTMLOrSVGElement);
- `focus`, `blur`, `style`;
- `constructor`;
- `attributeStyleMap`, `focusGroup`, `focusGroupStart`.

SVGElement's own list is the same plus `className`, `ownerSVGElement` and
`viewportElement`.

**Everything it needs already exists for HTML and SVG**, so it is built
whole in this slice:
- **A prototype kind.** `D_PROTO_MATHML`, whose parent is Element
  (`d_proto_parent`). `d_node_kind` answers it for `OS64_HTML_NS_MATHML`,
  as it answers `D_PROTO_SVG` for SVG.
- **The interface.** `MathMLElement` joins classic.c's table, illegal to
  construct as SVGElement is.
- **HTMLOrSVGElement's members.** mixin.c's `HTML_OR_SVG` mask (`tabIndex`,
  `dataset`) takes MathML's kind, and its name becomes the mixin's,
  `HTML_OR_SVG_OR_MATHML`. members.c gains `nonce` and `autofocus` rows for
  `D_PROTO_MATHML` beside SVG's. `tabIndex` reads -1 with no attribute,
  because a MathML element is not `focusable` in yonder. Chrome agrees.
- **`focus`, `blur` and `style`** are on Element in yonder, for HTML and SVG
  alike. That is difference 5's shape (and `style`'s place beside it), so a MathML element
  reaches them as an HTML element does, through the chain and not as its
  own. The walk counts them on another level, as it does for HTMLElement.
  (Slice 4a made `focus` and `blur` MathMLElement's own, as Chrome has
  them; `style` stays Element's.)
- **`attributeStyleMap`, `focusGroup` and `focusGroupStart`** are slice 5's
  Chrome-keyed forms. Their rows name HTMLElement, SVGElement and
  MathMLElement together when that slice lands, so all three stay alike in
  the meantime.
- **The handlers.** All 103 of them.

MathMLElement's own members in yonder after this slice: the handlers yonder
has at that commit, plus `autofocus`, `dataset`, `nonce`, `tabIndex` and
`constructor`. With every handler in, that is **108 against Chrome's 114**.
The six missing are the three on Element and the three slice 5 adds; slice
4a's `focus` and `blur` make it 110, `style` and slice 5's three missing.

#### 3. What the move can break

**The installers.** Each installer that names Element.prototype as a holder
of a GlobalEventHandlers name (event.c's table, media, pointer, validity,
view's `onscroll` and `onresize`, webanimation's CSS event handlers,
report's `onerror`, shadow's `onslotchange`) is changed to call one
function. That function installs a name on GlobalEventHandlers' includers
(the three element prototypes, Document and window). A second function
installs DocumentAndElementEventHandlers' names on the same holders without
window. The includer list then lives in one place. fullscreen.c keeps Element
and Document, where Chrome has them.

**An element of no namespace yonder knows** (`createElementNS('urn:x', …)`,
`createElementNS(null, …)`, an element in an XML document made by
`createDocument`):
- Today: plain Element with `onclick`, and a content attribute `onclick`
  compiles and fires on `dispatchEvent`.
- After: plain Element with no `onclick` (Chrome's answer), and its content
  attribute stops firing (Chrome's answer, captured).

The content-attribute rule changes with the move, so the IDL and the
attribute agree. `element_has_handler` and `d_handler_attribute_set` compile
a handler attribute only on an HTML, SVG or MathML element. That includes
Element's own fullscreen pair: Chrome reads null for a urn:x element's
`onfullscreenchange` after setting the attribute. `os64_dom_handler_attributes`,
the mask yonder uses to decide whether a type has listeners, asks the same
question, so an attribute on a urn:x element stops counting as a listener.

**A MathML element:**
- Today: plain Element, with `onclick`, no `dataset` and `tabIndex`
  undefined.
- After: MathMLElement with all four. Its content attribute `onclick` fires
  before and after.

**An XML document's HTML-namespace element** (`h:p`) is
HTMLParagraphElement in both browsers already and keeps its handlers.
**An XMLDocument itself** keeps them through Document.prototype. Yonder's
DOMParser has no XML, so only `createDocument` reaches these.

**A custom element before upgrade** is HTMLElement (`d_node_kind`'s
custom-name branch) and keeps every handler. **An undefined name in the HTML
namespace** is HTMLUnknownElement and keeps them too. Chrome agrees with
both.

**Yonder (the application)** reaches no handler through a prototype. It
hears events through libdom's dispatch and the handler mask, never by
property. The mask change above is its one exposure.

**The tests:**
- `test_dom_transition_names.inc` asserts the eight transition and webkit
  names on `Element.prototype`. That becomes HTMLElement and SVGElement, and
  a negative on Element.
- `test_dom_name_only.inc` asserts a parsed MathML element's constructor is
  Element. That becomes MathMLElement.
- `test_dom_report.inc`'s `'onerror' in HTMLElement.prototype` passes
  before and after.
- Nothing else in the host suites names a handler on Element.prototype or
  reads one from an element of an unknown namespace.

The slice adds cases for each row above, under both agents:
- the walk on `img`, an svg element and a MathML element;
- the brand-check throws;
- a urn:x element with no `onclick` whose attribute does not fire;
- MathMLElement's chain, constructor and `tabIndex`;
- the getters being distinct objects;
- window having no `oncopy`.

The directories that run before the move lands are `html/dom` (idlharness),
`html/webappapis`, `dom/events`, `svg` and `mathml` where they exist. Their
expectations move by additions only.

#### Which names move in the first commit

The sampled set is the `img` chain, and every name yonder has on Element is
on it. A move from Element to HTMLElement keeps the walk's count for `img`
the same and changes only the level.

**The first commit moves all 66 at once**, through the one install function,
together with MathMLElement, the brand check and the content-attribute rule.
Moving part of a family would leave a type's handlers on two levels in one
build, and the install function is one change whichever way it is split.

Its proof:
- the `img` walk's absences are unchanged in count;
- Element.prototype holds the two fullscreen names;
- the svg and MathML chains reach all 66;
- the cases above pass;
- the realm cost is measured again against this section's table.

The commits after it follow the slice as written:
- the 31 standard names complete on their includers (the sampled set's 37
  absences fall to six: the five Chrome-keyed names and `onslotchange`
  without its switch);
- then the uncounted range, window's four, and the never-raised DEBTS row.

A DEBTS row is not needed for MathML, because it is built whole. The one row
the slice writes for this section is difference 5's: struck for the
handlers, and kept for `offset*`, `focus`, `blur` and `click`.

#### As built: the first commit

- **One place installs them, by table, not one function each installer
  calls.** event.c holds three tables in Chrome 159's order:
  `kGlobalHandlers` (on the three element prototypes, Document and window),
  `kWindowHandlers` (window and HTMLBodyElement) and `kDocumentHandlers`
  (Document's own, which Chrome lists before its GlobalEventHandlers).
  Each name is installed while `handler_on` says it is a handler, the
  switch every row's name answered to. The feature rows (media, pointer,
  validity, view, webanimation, report, browsing, message, history,
  document, elements) no longer install handlers; their rows still list
  window's names, which the modern test holds. fullscreen.c keeps
  Element's pair; Document's is in `kDocumentHandlers`.
- **WindowEventHandlers and Document's own handlers moved too**, which the
  design state left as they were. The proof of order the slice owes
  (a holder's `on…` names in Chrome's order, `tools/members/chrome159_handler_order.txt`)
  could not pass without it: window and the body listed
  WindowEventHandlers in their installers' order, and Document listed the
  fullscreen pair before `onreadystatechange`.
- **The brand check's words** are `d_throw_receiver`'s: `Illegal invocation`
  under a Chrome agent, `Expected an HTMLElement` (the holder's interface)
  under yonder's.
- **The handler mask** asks `handler_element` of each element: one
  comparison of its namespace more than before, no allocation, and the walk
  is still made once per tree version.
- `tools/members/differences.txt` lost sixteen lines it should have lost
  at the transitions merge: the eight transition names are on the img
  chain since that merge, under both agents.
- **The realm, measured again** as § 1 measured it, before (472fa6e22) and
  after taking turns, eight runs each: held after start 2,095,537 before
  and 2,154,529 after (+58,992, +2.8%: the experiment's +56,152, then
  MathMLElement's interface and rows); binding a page, median 3.04 ms
  before and 3.24 ms after (+0.20 ms, +6.6%; the two sets of runs overlap
  only at their edges). § 1's +2% was inside that experiment's spread;
  this difference is not.
- **WPT**, the directories § 3 names that have expectations, beside
  `dom/nodes`, `html/browsers/the-window-object`, `uievents`,
  `pointerevents` and `custom-elements`: no pass lost that 472fa6e22 does
  not lose too, and 153 passes added (`html/dom` 96, the idlharness's
  MathMLElement and the handlers on SVGElement and MathMLElement;
  `html/webappapis/scripting` 47; `pointerevents` 10). `svg` and `mathml`
  have no expectation files.

#### As built: the rest of the slice

- **The uncounted range** is § Handler types beyond the mask as written:
  event.c's `kUncounted` names 49 types past `D_EVENT_COUNT` (the 31
  standard names but `pointerrawupdate`, which the pointer raises and so
  is a counted kind, `D_EVENT_POINTERRAWUPDATE`, since CLICK-2; Pointer
  Lock's two, the body's nine, window's four, the media elements' four),
  each with two flags, whether an `on<type>`
  content attribute is a handler for it and whether it is a
  WindowEventHandlers name and no GlobalEventHandlers one (window's and a
  body's, below). A record's kind is `type_kind`'s, found once a dispatch
  and carried through its steps: the
  counted kind, else the uncounted one; `listen_counts` and the mask take
  the counted range alone. A handler accessor's magic gave its kind one
  more bit (eight) for them.
- **Each holder's names are runs in Chrome 159's order** (event.c § THE
  RUNS): a run is a table of kinds, and a holder is the runs it lists, so
  GlobalEventHandlers' table is written once for the three element
  prototypes, Document and window, and `onpointerrawupdate`, which Chrome
  lists after the clipboard trio on the elements and Document and before
  `onpageswap` on window, is a run of its own.
- **The body's own six** (`onblur`, `onerror`, `onfocus`, `onload`,
  `onresize`, `onscroll`) are on `HTMLBodyElement.prototype`, first, as
  Chrome lists them, and reflect window's as HTML says
  (`document.body.onload = f` sets window's), beside the WindowEventHandlers
  run and the gamepad pair. That ends the body's part of difference 5.
  `HTMLFrameSetElement.prototype` has the body's names (Modern Web M2a-2a,
  `frames.c` § THE FRAMESET ROW), each its own accessor and branded to a
  frameset, reflecting window's as a body's do.
- **A window-only name's content attribute is a handler on a body-like
  element alone** (`window_handler`, `attribute_holder`), counted or not:
  `<div onpageshow>` or `<div onpopstate>` is an ordinary attribute, as a
  div has no such property, and the handler-attribute mask does not count
  it. The body's six are global handlers too, so their attributes stay
  every element's own. Chrome 159 and Firefox 161 agree on a div, an SVG
  element and a MathML element (the kit's `members/reports/wattr-*.txt`,
  `members/pages/wattr.html`). On the body, Chrome compiles no
  `onunhandledrejection` or `onrejectionhandled` attribute (its property
  is there); Firefox and HTML do, and so does yonder, which raises both.
  Chrome alone treats the outer `<svg>` like a body: its `onerror`,
  `onresize` and `onscroll` attributes set window's handler. Firefox and
  the standard do not, and neither does yonder; it is not built and has
  no DEBTS row.
- **The media holders**: `onencrypted` and `onwaitingforkey` on
  HTMLMediaElement, `onenterpictureinpicture` and `onleavepictureinpicture`
  on HTMLVideoElement, each with its holder's brand check.
- **Where Chrome and Firefox differ, Chrome's answer** (the kit's
  `members/reports/hattr-chrome.txt` and `hattr-firefox.txt`, one page,
  `members/pages/hattr.html`, in both): Chrome compiles no `onbeforematch`
  content attribute, and none for the media four; Firefox compiles all of
  those. Chrome compiles a body's `onunload` only where the page may hear
  `unload` (LEAVING.md), which that page's response did not allow. Neither
  compiles the body's gamepad pair, and Pointer Lock's two and window's four
  have no content attribute in either.
- **The modern table** gains a row with no installer listing window's new
  names (event.c installs them under the switch), and the selection row
  lists `onselect`, the one new type a feature of yonder's raises.
- **The walk**: the sampled set's handler absences fell to the
  Chrome-keyed names slice 5 builds, under both agents, and `tools/members/differences.txt`
  lost the 62 lines of the 31; the order capture gained the two media
  holders' lines, and the order test holds them.
- The DEBTS rows: the one for handlers on Element.prototype is paid
  (TRANSITION_NAMES.md's Q5 says so); difference 5's rest (`offset*`,
  `click`, `focus`, `blur`) and the never-raised handlers are booked;
  SVGElement's row says it now has members of its own.
- **The realm, measured again** as the first commit's was, against it
  (c4927bda3), taking turns, eight runs each: held after start 2,154,529
  before and 2,241,865 after (+87,336, +4.1%: 186 accessor pairs, 31 on
  each element prototype, 33 on Document, 41 on window, 15 on the body,
  two each on the media holders, about 470 bytes a pair); binding a
  page, median 3.73 ms before and 3.72 ms after, the two sets of runs
  overlapping across their whole
  spread (this machine was busier than for the first commit's runs, so
  neither median compares with those).
- **WPT**, the first commit's directories with `html/interaction/focus`
  and `html/semantics/forms/textfieldselection`, each run on this tree and
  on c4927bda3: no pass lost that c4927bda3 does not lose too, and 525
  passes added that only this tree has (`html/webappapis/scripting` 400,
  the event-handler pages for the body, frameset and window and every
  global handler; `html/dom` 54, the idlharness's new handlers;
  `textfieldselection` 45, its pages that wait for `onselect`;
  `the-window-object` 19, window's new handler names; `pointerevents` 6,
  `onpointerrawupdate`; `dom/nodes` 1). Passes both trees have and the
  expectations lack were left out.

### The HTML family, as built

The design state is the kit's `members/SLICE4A_HTML_DESIGN_STATE.md`;
what follows is what the code does.

- **The rows.** `getHTML`, `setHTMLUnsafe` and the five `Unsafe` partial
  updates are `F_HTML` rows in members.c, on Element, on CharacterData
  (`beforeHTMLUnsafe`, `afterHTMLUnsafe`, `replaceWithHTMLUnsafe`) and on
  ShadowRoot (`getHTML`, `setHTMLUnsafe`, `appendHTMLUnsafe`,
  `prependHTMLUnsafe`) at `D_PLACE_SHADOW_ROOT`, gated on the shadow
  switch, all behind the modern switch. One body serves them all,
  `d_html_member` in content.c beside innerHTML's, and each brand-checks
  its holder's kind.
- **A parse with the policy.** `setHTMLUnsafe` and the partials parse with
  `os64_html_parse_fragment_declarative` when the shadow switch is on, so a
  `<template shadowrootmode>` becomes its parent's shadow root; with the
  switch off a page has no ShadowRoot and gets innerHTML's parse, the
  template kept. Scripts in the markup are marked as innerHTML marks them,
  roots and templates' contents included, and never run, unless the
  options say `runScripts` (below). The partials hand the parsed fragment
  to the ChildNode and ParentNode verbs, so their records are those verbs'.
- **The second argument.** `undefined`, `null`, or an options object with
  no `sanitizer` (or `sanitizer: undefined`) proceeds; any other sanitizer
  throws NotSupportedError before parsing. yonder has no Sanitizer, and
  ignoring the option would hand a page that asked for filtering
  unfiltered markup (DEBTS.md).
- **`runScripts`** is read before `sanitizer`, by every member of the
  family but parseHTMLUnsafe, and any true value counts. With it the
  scripts parsed are left unstarted and `async` as made ones are, so the
  verb runs each inline one inside the call, in tree order, once all the
  markup is in; one that goes into a detached tree or a template's
  contents runs when it is connected to the window's document. A policy's
  `createParserOptions` hands its callback `{runScripts}` and keeps the
  answer's (TRUSTED_TYPES.md § 3.2). `tools/tt_captures`'
  tt_html_runscripts.html is the table: each member by each value, and what
  runs when.
- **outerHTML's setter** (`outer_html_set`, content.c) parses in the
  parent's context, a body's under a fragment or a shadow root, and puts
  what it made in the element's place by replaceChild's verb. With no
  parent it converts its value and does nothing; under a Document it throws
  NoModificationAllowedError. The parent is read after the conversion, which
  may have moved the element. Text at the two edges joins the text beside
  it, which is Chrome's alone: HTML has no such step and Firefox leaves the
  nodes apart (tt_html_outer.html).
- **getHTML** reads `serializableShadowRoots` then `shadowRoots` in WebIDL
  order and serializes with `os64_html_serialize_with`: a root is written
  as a `<template shadowrootmode>` when it is serializable and the option
  asks for those, or when it is listed in `shadowRoots`. The template
  carries `shadowrootdelegatesfocus`, `shadowrootserializable` and
  `shadowrootclonable` as the root's flags say; slot assignment and
  the registry are not written (DEBTS.md).
- **attachShadow takes back a declarative root.** On a host with a root,
  a declarative one of the same mode comes back emptied, no longer
  declarative, its flags its own; any other root is NotSupportedError.
  The refusal of `slotAssignment: 'manual'` comes after that branch, so a
  declarative root is handed back whatever init named, and a host with no
  root still throws it.
- **Where yonder differs** from the captured Chrome 159 answers, each line
  named in `tools/test_dom_members_html.inc` with its reason:
  replace-all records; the sanitizer;
  manual slots; the template's slot assignment and registry attributes,
  ignored at parse and not written; a custom element in the parsed markup
  upgraded only once it is connected. In an XML document both
  setHTMLUnsafe and innerHTML parse HTML, where Chrome parses innerHTML's
  markup as XML.

### Declarative shadow roots in the document, as built

The design state is the kit's `members/SLICE4B_DSD_DOCUMENT_DESIGN_STATE.md`;
what follows is what the code does.

- **Which parses allow them.** libhtml's `os64_html_options_t.declarative`
  is the document's "allow declarative shadow roots": a policy, NULL for
  none. A navigation's document has it whenever shadow trees are on
  (yonder's `page_html_options`, from `shadow_dom` alone, scripts on or
  off), its frames' documents and a document arriving in a kept window
  included. `Document.parseHTMLUnsafe` has it, and so does a later
  `open()` of the document it made. DOMParser, an XHR's document,
  `createHTMLDocument` and innerHTML do not.
- **The policy** answers whether a host's custom element definition
  disables shadow roots: yonder asks each window's binding for the one
  whose document holds the host (`os64_dom_disables_shadow`), so a
  document whose window has run no script refuses nothing.
  parseHTMLUnsafe's document has no registry and refuses nothing.
- **The template.** A `template` start tag with `shadowrootmode` on a
  valid host of the parse's own arena with no root attaches the root and
  pushes the template, whose contents are the root, so the parser inserts
  into it. The root's birth
  goes to the change log as `attachShadow`'s does and to no listener;
  its children arrive as ordinary inserts. The template is in no tree,
  and is freed at the end of the token that takes it off the open stack
  unless something still holds it as it leaves (`os64_html_census`'s
  `templates_kept` counts those).
- **A script in a root runs**, in a document parse with scripting, and
  the page's verbs act on a host the parser still holds open: removed or
  moved, the parse goes on into it where it is; adopted into a document of
  the page's own arena, the same. Adopted into another frame's document,
  the same too: each later link is that document's insert (libhtml tree.c,
  attach). Adopted there before its template's start tag, the host is no
  declarative host, as `attachShadow`'s rule for another arena's host has
  it, so the template is an ordinary one, linked under the host there
  (DEBTS.md books the root other browsers make). The page's first script
  may be the root's: the script binding made then associates the page's
  inert template document, which takes ordinary
  templates' contents and leaves the open root, and what is parsed into
  it, in the page's document. `attachShadow` on the open host hands back the
  root emptied, and the parse goes on into it. `document.write` inside
  the root writes into it, its own `</template>` included.
- **`shadowRootMode`** reflects, with shadow trees on, as Chrome 159's
  does: pages read it as the sign that the document parser makes roots.
- **`Document.parseHTMLUnsafe(html, options)`** parses `html` as a whole
  document with libhtml's parser for a document of its own
  (`os64_html_parser_for_document_declarative`), scripting off, so a
  doctype decides the mode, a script is kept and never runs, and noscript
  is markup. Its options are the HTML family's.
- **Proof.** libhtml's cases are `tools/test_html_dsd_document.inc` (the
  open stack's doors, the stops, the log, the end, the cost, the census
  pin); yonder's are `tools/test_yonder_dsd_document.inc`, Chrome 159's
  trees for each verb on an open host, the policy, scripts off, a root in
  two feeds, the frames, and `tools/pages/declarative-shadow-document.html`
  from its file and served; parseHTMLUnsafe's are in
  `tools/test_dom_members_html.inc`.

## The first round's questions, as answered (R6)

1. **Rule 7's line**: yes, a W3C working group's draft is a standard's
   IDL and an incubation is not; off the sampled set the N table stands.
   The six sampled names the experiment did not list are proposed in
   § The sampled set; question 1 of the next round asks for a ruling on
   them, and on `attributeStyleMap` as null.
2. **WebKit's members**: off the sampled set they stay out; on it,
   `scrollIntoViewIfNeeded` and `fromElement`/`toElement` are Chrome-keyed
   and real (R3).
3. **The protective F:O members**: out. `CanvasRenderingContext2D.filter`
   and `iframe.csp` stay out; `inert` and the popover family come after
   slice 6; `contentEditable` is built for real (it hides nothing).
4. **The safe HTML methods**: not M. On the sampled set they throw
   NotSupportedError, Chrome-keyed; off it they are F:O; the `Unsafe`
   forms are real.
5. **The style names' listing**: yes, under a Chrome agent for the
   undrawn names.
6. **The six flow-relative D names**: `kLogical`.
7. **Group A under rule 3**: as ruled, narrowed to the Chrome agent: under
   yonder's own agent `'webkitTextSecurity' in style` is false.
8. **The cost**: build and measure.
9. **`Document.location`**: slice 0, alone.
10. **`HTMLImageElement.loading`**: `eager`, listed as difference 16.
11. **The canvas text settings**: yes, with DEBTS rows.

## The second round's questions, as answered (2026-12-21)

1. **The six sampled names outside the experiment's lists**:
   `getElementsByTagNameNS`, `part` and `customElementRegistry` are real,
   for every agent; `focusGroup` is Chrome-keyed (a DOMTokenList
   reflection beside `focusGroupStart`); `attributeStyleMap` is
   Chrome-keyed and null, since a getter cannot throw NotSupportedError
   without throwing on every walk that reads it; `startViewTransition` is
   Chrome-keyed and throws NotSupportedError.
2. **The undrawn style names on a computed declaration** under a Chrome
   agent read `""`, as on the inline style, where Chrome computes a value
   for each: the name exists and nothing more, as ruled for the style
   object.
