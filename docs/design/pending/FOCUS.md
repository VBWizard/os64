# Focus: a script's focus() and blur() at once

The design state for HTML's focusing steps in yonder. A script's
`focus()` and `blur()` take effect during the call, as in other browsers:
`document.activeElement` names the element when `focus()` returns, `blur`,
`focusout`, `focus` and `focusin` are sent during the call in other
browsers' order with their `relatedTarget`, `:focus` and its kin match the
DOM's focused element, and a person's click or Tab runs the same steps.

Every "Chrome" below was captured in the kit's headless Chrome 159 on a
127.0.0.1 page: `~/os64-opus-kit/focus/f1.html` (cases c01 to c22, a01 to
a04), `f2.html` with `f2frame.html` (k01 to k08, a parent and a
same-origin frame) and `f3.html` (d01 to d10, e01 to e04), answers in
`f1-chrome.json`, `f2-chrome.json` and `f3-chrome.json` beside them. A
person's presses and keys are `f4.html` (p01 to p09), driven with trusted
input through Chrome's debugging pipe by `drive.py`, answers in
`f4-chrome.json`; what a click inside a label is the label's is `f5.html`
(`drive5.py`, `f5-chrome.json`); whose click a label's control hears
(p10) and `blur()` on a shadow host (b01 to b03) are `f6.html`
(`drive6.py`, `f6-chrome.json`). Every capture is headless. The
case that started this is the settle page's three `focus()` calls
(`~/os64-opus-kit/chrome-like/settle/motion.html`): in Chrome each fires
`focus` and `focusin` during the call and `activeElement` is the field when
it returns (`reports/chrome159-motion-real-20261220-204749.json`); in
yonder `activeElement` is not the field, `focus` arrives 10 to 20 ms later
and `focusin` never does (`reports/yonder-names-20261221-002742.json`).

## Where each part lives

| Part | Where |
|---|---|
| A document's focused element, the cluster's focused document, the steps, the events | `libdom/focus.c` (new), `internal.h` (`D_EVENT_FOCUSIN`, `D_EVENT_FOCUSOUT`, appended) |
| What is focusable | `libdom/focus.c` over `mixin.c`'s `focusable()` (which `tabIndex` keeps reading) and `window.c`'s `disabled()` |
| `focus()`, `blur()`, `activeElement`, `hasFocus()`, `ShadowRoot.activeElement` | `libdom/window.c` (A_FOCUS, A_BLUR call the steps), `document.c` (`active_element`, `focus_read` read libdom's state) |
| The removal check | `libdom/focus.c`'s mutation consumer, acted on at the [CEReactions] pop (`custom.c`) and at the focus step |
| The rendering update's check, THE FOCUS STEP | `libdom/focus.c` (`os64_dom_focus_step`, new), which yonder calls in its rendering step after the animation frame callbacks, beside the resize and intersection steps |
| `:focus`, `:focus-within`, `:focus-visible` | libhtml's state bits (`html.h` § ELEMENT STATE), libgarb `select.c` (P_USER_ACTION split), `cascade.c` (a state change marks only where a rule reads that state) |
| The host following, and a person's click and Tab | yonder.c (`asks_perform_with_fallback`'s focus ask, `focus_follow`), `frames_input.inc` (`focus_page_move`, `focus_chain_answer`) |

## 1. The lifecycle

**The states.** Three facts, each with one owner.

| Fact | Values | Owner | Read by |
|---|---|---|---|
| A document's FOCUSED ELEMENT | NONE, or one connected focusable element of that document (or of a shadow tree in it) | libdom, per document | `activeElement`, `ShadowRoot.activeElement`, the state bits, the target of the page's key events |
| The cluster's FOCUSED DOCUMENT | one document of the cluster (its top-level one at birth), or NONE | libdom, per cluster (the top-level binding alone when there is no cluster) | `hasFocus()`, which windows hear `focus` and `blur`, the parent's `activeElement` |
| The window has the SYSTEM'S FOCUS | yes / no | yonder (its GUI window); libdom asks `options.focus` | `hasFocus()` |
| The host's KEYBOARD FOCUS and caret | a libui widget (a control's, a player's, the chrome's) or the view | yonder | where a key goes first |

Only documents on the FOCUS CHAIN have a focused element: the focused
document and, above it, each ancestor whose iframe holds it. When focus
leaves a document its focused element goes to NONE (k02: Factive=body once
the parent's field takes focus).

**The transitions.** Each row is one call into the steps; the events are
in the order sent. "old" is the focused element when the steps begin, "new"
the target. relatedTarget is written `(rel x)`.

| What happens | Steps | Events, in order | After | Chrome |
|---|---|---|---|---|
| `new.focus()`, nothing focused | focus | `focus` new (rel null), `focusin` new (rel null) | focused = new | c01 |
| `new.focus()`, old focused | unfocus old, focus new | `blur` old (rel new), `focusout` old (rel new), `focus` new (rel old), `focusin` new (rel old) | focused = new | c02 |
| `old.blur()` | unfocus old | `blur` old (rel null), `focusout` old (rel null) | focused = NONE; activeElement body | c03 |
| `host.blur()` with the focus inside its shadow tree, its root delegating or not | unfocus the focused element | `blur` it (rel null), `focusout` it (rel null) | focused = NONE; activeElement body | b01, b02 |
| `x.blur()` on an element not focused, a host whose tree does not hold the focus (b03); `old.focus()` again; `focus()` on something not focusable; `body.focus()`, `html.focus()`, `body.blur()` | nothing | none | unchanged | c04, c05, c06, c07, c08, d01 |
| A listener for `blur` or `focusout` of old moves focus to c | the inner steps run whole; the outer target is ABANDONED | `blur` old (rel new), [`focus` c (rel null), `focusin` c (rel null)], `focusout` old (rel null) | focused = c; new never focused | c11, c12 |
| A listener for `focus` of new moves focus to b | the inner steps run whole; the outer `focusin` is SKIPPED | `focus` new, [`blur` new (rel b), `focusout` new (rel b), `focus` b (rel new), `focusin` b (rel new)] | focused = b | c10 |
| `new.blur()` inside new's own `focus` listener | inner unfocus; outer `focusin` skipped | `focus` new, [`blur` new (rel null), `focusout` new (rel null)] | focused = NONE | c13 |
| The focused element (or an ancestor) removed or moved, by a script's verb | unfocus, DURING the verb | `blur` (rel null), `focusout` (rel null) | focused = NONE | c14, c15, a04 (headless) |
| The focused element's `tabindex` removed, leaving it not focusable | unfocus, during the attribute's verb | `blur` (rel null), `focusout` (rel null) | focused = NONE | d08 (§ 12 Q1) |
| The focused element made disabled, `display: none`, `visibility: hidden`, inert, `type=hidden`, or a link losing `href` | nothing in the task; the RENDERING UPDATE unfocuses it, after the frame callbacks | `blur` (rel null), `focusout` (rel null) at the update | focused = NONE | a01, a02, a03, d07, d09, e02, e03 |
| The same, undone before the update | nothing | none | unchanged | e04 |
| An element shown or enabled earlier in the same task, then `focus()` | focus (its style is fresh) | as c01 / c02 | focused = new | c09 |
| An untrusted `new FocusEvent('focus')` dispatched | an event, not a step | the event alone | unchanged | c21 |
| `preventDefault()` in `focus` or `focusin` | nothing more | — | unchanged by it | c17 |
| `label.click()` | focus the labelled control | as c01 / c02 | focused = the control | d05 |
| `button.click()` | nothing for focus | — | unchanged | d06 |
| A person's press, `mousedown` prevented | nothing | none | unchanged; the caret stays, the next key types where it did | p01 |
| A person's press on b whose `focus` listener blurs b | as c13 | `blur` a (rel b), `focusout` a (rel b), `focus` b (rel a), [`blur` b (rel null), `focusout` b (rel null)] | focused = NONE; keys go to the body | p02 |
| A person's press inside a `tabindex` element, on a child that is not focusable | focus the nearest focusable ancestor | as c02, at the ancestor | focused = the ancestor | p04 |
| A person's press on empty page | unfocus | `change` if owed, `blur` (rel null), `focusout` (rel null) | focused = NONE | p03, p04, p08 |
| A person's Tab from an edited field | unfocus, focus the next | `keydown` Tab at the field, `change`, `blur` (rel next), `focusout`, `focus` next (rel field), `focusin`, `keyup` Tab at next | focused = next | p03 |
| `new.focus()` while the GUI window is without the person's focus | focus, events held | none | focused = new; `:focus-within` alone; `hasFocus()` false | j01, j03 |
| The window gains the person's focus, an element focused | none | `focus` it (rel null), `focusin` it (rel null), as one task | unchanged; `:focus` and `:focus-visible` too | j02, j04 |
| The window loses it, an element focused | none | `blur` it (rel null), `focusout` it (rel null), as one task | unchanged (activeElement stands); `:focus-within` alone | j04 mirrored: the windowed capture is owed, and `test_dom_focus.inc` marks the rows built from the mirror |
| The window gains or loses it with nothing focused | none | none | unchanged; no state change | — |
| A focused frame removed by its parent | none: the frame's document goes, with its bits | none, in either document | the parent's: body at once | k09 |

**The event shapes** (c16, d02): every one is a `FocusEvent`, trusted,
`composed` true, `cancelable` false, `view` the window, `detail` 0.
`focus` and `blur` do not bubble; `focusin` and `focusout` do. With the
Modern Web switch off they are plain `Event`s, as every host event is then
(`os64_dom_event_kind_t`). `focus()` and `blur()` answer undefined (d10).

**activeElement during the steps** (c02): body while `blur` and `focusout`
run, new while `focus` and `focusin` run. So focused is set to NONE before
`blur` is sent and to new before `focus` is sent, and the re-entry rules
fall out of two comparisons: after `blur` and `focusout`, is focused still
NONE (else abandon new, and `focusout` names no relatedTarget); after
`focus`, is focused still new (else skip `focusin`).

## 2. What is focusable

An element is focusable when every test passes, cheapest first:

1. It is connected, in a document with a browsing context.
2. It is a FOCUSABLE KIND (c07): `input` but not `type=hidden`; `button`,
   `select`, `textarea`; `a` and `area` with `href` in no namespace, SVG
   `a` with `href`; `iframe`; `summary` that is its `details`' first
   summary; `audio` and `video` with `controls`; an element whose
   `tabindex` parses as an integer (`-1` included, d08); an editing host:
   `contenteditable` true or `plaintext-only` (an empty value is true) on
   an HTML element whose parent is not editable, the parent's editability
   being the first `true`, `plaintext-only` or `false` up its node-tree
   chain, a missing or unknown value inheriting, and a chain that reaches
   the document or a shadow root not editable (f16 E1 to E11). Readonly
   inputs and radios are focusable. `label`, `body` and `html` are not
   (c07, d01).
3. It is not disabled: its own `disabled`, or a disabled `fieldset`
   ancestor outside that fieldset's first `legend` (c07; `disabled()` in
   window.c is the rule, extended to the fieldset form). A `fieldset` is
   never refused for being disabled: Chrome focuses one by its `tabindex`
   (f16 D9, D10), though HTML counts it actually disabled.
4. It is not inert: no `inert` ancestor (c07).
5. It is not inside a closed `details`, outside its summary (c07).
6. It is BEING RENDERED and visible: neither it nor an ancestor is
   `display: none`, the `hidden` attribute included through the UA sheet,
   it is not `display: contents` itself (no box of its own; Chrome's f15
   E), and it is `visibility: visible` (c07). Two kinds have no box of
   their own to ask about. An `area` is its shape on its picture: the
   first `img` of the document (tree order, no shadow tree) whose
   `usemap` is `#` and its `map`'s `name` or `id`, exactly, must be
   rendered, visible and not inert, wherever the map is; an `object`
   carries no map (f16 A1 to A15). Canvas fallback content asks its
   nearest `canvas` instead, since a canvas the page draws lays out none
   of its fallback (f16 F1); the fallback's own `visibility` is not read.

Test 6 is the only one that needs style, and it goes last so a `focus()` on
a `div`, a `span` or a disabled control costs no style at all. **libdom asks
the text-style provider** (`dom/text_style.h`): a priming call with `element`
NULL makes yonder's style current, a layout only when the tree changed since
the last one, then one lookup answers `rendered` and `visible`. That is HTML's
"being rendered" in exactly the shape this test needs, and it is what makes
c09 true: an element shown earlier in the same task reads as shown, because
the priming call sees the change. A loop of `focus()` calls with no tree
change between them pays one lookup each; one that changes the tree each
time pays what an `offsetWidth` read would. A frame's document asks its own
binding's provider. With no provider, test 6 passes (a host with no style
cannot hide anything), except for an area whose map no picture uses. An
area's test walks the document for its picture, a walk made for an area
alone. A person's press or key names an element the host
shows, so test 6 is not asked of THAT element; an element reached from it,
a shadow root's delegate or an ancestor the press climbs to, is asked as a
script's `focus()` would ask it (Chrome's f15: a `display: none` or
`visibility: hidden` first input is passed over for the visible one after
it, and a press on a visible child does not focus a `tabindex` box round
it that is `visibility: hidden` or `display: contents`).

### HTML's focusable areas, one row a kind

HTML lists what may be a focusable area as a table of kinds. Each row here
says how libdom answers it and what Chrome 159 answers. Codes name rows of
the kit's capture pages: c07, d01 and d08 are `f1`'s, the f15 rows
`f15`'s, and the rest `f16`'s, which asks each element three ways (a
script's `focus()`, a press at it, Tab from a button before it). **Tab is
the exception in every row**: yonder's Tab walks the window's widgets
(form controls and players, § 8), so a kind with no widget is never
reached by a key; that is DEBTS "Tab reaches only the window's widgets",
and the rows speak of `focus()` and a press.

| HTML's kind | libdom | Chrome 159 | Verdict |
|---|---|---|---|
| an element with a `tabindex` that parses | focusable, `-1` included; `abc` and `""` are not | the same (c07, d08, K3, K4) | agrees |
| `a` with `href` | focusable, `href=""` included; `a` without is not | the same (K1, K2) | agrees |
| `button`, `input` not `type=hidden`, `select`, `textarea` | focusable; an `option` is not | the same (c07, K5, K10, K12) | agrees |
| `summary` that is its `details`' first | focusable; a second is not | the same (H5, H7) | agrees |
| an editing host | inherited editability read up the node tree (test 2) | the same: a nested `contenteditable` under an editable parent is no host, and a press on it focuses the host round it; `false` between makes a host; an unknown value inherits; a shadow root's child inherits nothing; an SVG element's attribute counts for nothing (E1 to E11) | agrees |
| the document in design mode | `designMode` is absent | `html` is an editing host | DEBTS "An editing host takes the focus but not the keys" |
| a navigable container: `iframe` | focusable | focusable (K6) | agrees |
| a navigable container: `object`, `embed` | not a focusable kind | focusable while showing a document (K7, K8) | DEBTS "An `object` or `embed` showing a document is not focusable" |
| `audio`, `video` with `controls` | focusable as the element | the same (c07, K11) | agrees |
| a user agent's sub-widget (a video's control buttons, a number field's spinner) | the element is the focus | the element is the focus; the keyboard moves inside it | DEBTS "A user-agent sub-widget is not a focus target of its own" |
| an `area` shape | its picture decides (test 6): the first `img` using its map, rendered, visible, not inert; no `object` | the same (A1 to A15); a `usemap` without `#`, or in another case, uses no map | agrees |
| a scrollable region | never focusable | `overflow: auto` or `scroll` with overflow: `focus()` focuses it, Tab only when it holds nothing focusable, a press never (S1 to S3) | DEBTS "A scroller is never focusable" |
| the viewport | `body.focus()` and `html.focus()` do nothing; with nothing focused, `activeElement` is the body | the same (d01, V2) | agrees |
| canvas fallback content | focusable while its canvas is rendered; its own `visibility` is not read | focusable (F1) | agrees |
| other fallback | follows what yonder lays out: an `object`'s fallback is laid out, a `video`'s is not | an `object` that fails shows its fallback, focusable (F2); a `video`'s is not rendered (F3) | agrees where yonder draws what Chrome draws; an `object` that loads in Chrome hides a fallback yonder shows (the `object` row) |
| inside a closed `details`, outside its summary | refused | refused (c07, H4) | agrees |
| `hidden`, `hidden=until-found`, `display: none` | refused (not rendered) | refused (H1, H2) | agrees |
| `content-visibility: hidden` | follows yonder, which draws the subtree | refused (H3) | DEBTS "`content-visibility: hidden` hides nothing" |
| `inert` | refused, up the flat tree | refused (c07, H6) | agrees |
| `visibility: hidden`; `opacity: 0`; a box of no size; `display: contents` | refused; focusable; focusable; refused | the same, and a visible child of a hidden parent is focusable (f15 B, H8, H9, H10, K13) | agrees |
| a disabled control | refused, `tabindex` or not | refused (D1, D2) | agrees |
| `disabled` on what is no control | means nothing | the same (D3) | agrees |
| a disabled `fieldset`'s descendants | its controls refused, outside its first `legend`; links, `tabindex` elements, `object` and `output` focusable | the same (c07, D4 to D8, D11, D12) | agrees |
| a disabled `fieldset` itself, or one inside one | focusable by its `tabindex` (test 3) | focusable (D9, D10) | agrees |
| `dialog` | closed is `display: none`, refused; `open` focusable | the same (G1, G2) | agrees |
| a modal `dialog`, a popover | `showModal` and `showPopover` are absent: a popover stays hidden and refused, and nothing outside a dialog is made inert | `showModal` makes the rest inert and focuses inside (G4); an open popover is focusable | DEBTS "The top layer is the Fullscreen API's alone" |
| `img`, `label` | not focusable | the same (K9, K14) | agrees |
| SVG `a` with `href` | focusable | the same (c07, K15) | agrees |

## 3. The two states, and who owns each

**libdom owns the truth a script sees.** A document's focused element and
the cluster's focused document change during `focus()`, `blur()` and the
fixups, and `activeElement`, `hasFocus()` and the state bits read them.
`options.focus` stops answering "what is focused": it answers only whether
the window has the system's focus.

**yonder owns the keyboard focus and caret, and FOLLOWS.** libdom's steps,
having changed the state, queue the existing `OS64_DOM_ACTIVATE_FOCUS` ask
(BLUR when the chain ends in NONE). When yonder performs it after the task,
it does not take the ask's node as the answer: it reads libdom's state as it
stands then (`os64_dom_focused`, new) and puts its keyboard focus there:

- the focused element has a shown widget (a control's, a root player's):
  that widget takes the focus, with its caret (a widget already holding
  it keeps its caret where it was);
- it has none (a link, a `tabindex` element, an editing host, a control
  whose widget is hidden because it is scrolled out of the clip, a frame's
  media element): the view takes the focus, and the page's key events go to
  the focused element (§ 8);
- NONE: the view takes the focus, as a press on empty page does today.

Asks coalesce by reading the state, so a script that calls `focus()` a
hundred times in one task moves the widget once, and inside the focused
document the eight-ask limit (`g.asks`) no longer loses a focus: the
reconcile reads the state whether an ask arrived or not. A `focus()` into
another document still needs its ask to arrive, since the reconcile reads
only the focused document's. **Following never runs a step**: yonder
setting a widget's focus because libdom asked must not send events back,
which today's `focus_follow` would (it queues IN_BLUR and IN_FOCUS from any
widget focus change). The follow records the widget it set as the one the
window has already followed (`g.focus_seen`), so `focus_follow` sees no
move and sends nothing for it; the ask needs no generation. A request that
reaches libdom for the element already focused is a no-op by § 4's first
step anyway, so a missed suppression costs nothing but the request.

**RECONCILING, ASK OR NO ASK.** A follow driven by asks alone misses the
moves that run no step: a press whose `mousedown` was prevented (p01), or
whose focus a listener took away again (p02), may have moved libui's focus
inside the press, and no ask comes to put it back. So at the end of every
window event's inputs (`inputs_run`), presses and Tabs among them, yonder
RECONCILES: it reads the focused document's state and puts its keyboard
focus where § 3's rules say, whether or not an ask was queued. A widget
already holding the focus it should have is left alone, caret and all. The
reconcile is the same function the ask's performance calls
(`focus_to_dom`).

**The keyboard moves only while it is the page's.** While the person is in
the window's own controls (the address field, the bar), neither a
reconcile nor a script's `focus()` takes the keyboard from them, as in
other browsers: the document's focused element is recorded, and it has the
keyboard when the person comes back to the page.

**A widget made after the steps takes the keyboard when it shows.** A
`focus()` at a script the first load runs (i01, i02) has no widget to
give: the steps run, `activeElement` and the bits say so at once, and the
ask is performed while the page is not yet shown. The widget is made by
the first layout, so when a control's widget is shown (`control_hidden`)
and its element is the focused document's focused element, it takes the
keyboard as the reconcile would give it (`focus_to_dom`, the keyboard
still the page's), with nothing sent: the steps ran. No window event has
to come first. A control hidden while focused (scrolled out of the clip)
takes the keyboard back the same way when it shows again. A frame's own
`focus()` at its load brings the window's focus into the frame as any
script's move into another document does (§ 10, Frames in F1): the frame
becomes the focused document, the parent's `activeElement` the iframe.

**A binding is never born not knowing the window's focus.** A page's
runtime, or a frame's host, can be made after the person focused a field
(its first keyup heard by an `onkeyup` attribute). The new binding takes
the element the window follows as focused with no events
(`os64_dom_focus_adopt`, asked of yonder through the scripts host's
`keyboard_at`), so the reconcile that follows does not read "nothing
focused" and take the field's keyboard. A runtime or a frame's host made
by a focus move itself takes the move as its first word instead, and
adopts nothing (`os64_dom_focus_adopt` with no element), which still
clears what yonder wrote bare. Before either, the binding is told the
window's word (`window_word`, `os64_dom_window_focus`): one born while
the GUI window is without the focus, or while the address field holds
the keyboard, focuses its first element as `:focus-within` alone and
sends nothing until the word comes (j01, j03). The word is
`focus_window_word`, which `hasFocus()` answers from too.

**A control's uncommitted edit** (HTML's focus update steps: a text field
the person changed since it took focus fires `change` before `blur`) is the
host's knowledge, since the value lives in libpage's model. libdom calls
one new hook, `options.commit(opaque, node, leaving)`: with `leaving`
false as an element takes focus, where the host keeps the control's value
as it is then; with `leaving` true in the unfocusing steps, where the host
answers whether the value differs from the one kept, and keeps the new one.
libdom sends `change` on a true answer, before `blur` (p03). This is what
today's IN_CHANGE does for the person's own focus moves; through the hook a
script's `blur()` and a fixup commit too. A person's move no binding hears
(no runtime yet) keeps the value in the window, as the hook would have;
a binding made later adopts the focus and asks no `commit`, so the field's
`change` is judged from the value it held when the person reached it.

## 4. The steps

`d_focus_run(dom, target, cause)`, where `target` is an element or NULL (an
unfocus) and `cause` is SCRIPT, PERSON_KEY, PERSON_POINTER or FIXUP. All of
`focus()`, `blur()`, `label.click()`, the fixups, a person's click and Tab
come here.

1. If `target` is not NULL and not focusable (§ 2), or is the focused
   element, return. If `target` is NULL and nothing is focused in this
   document, return. Nothing is allocated on this path.
2. If `target` is in another document of the cluster than the focused one,
   run the FRAMES steps (§ 7) and return.
3. old = the focused element. If old is not NULL: set focused to NONE,
   update the state bits; ask `commit` and send
   `change` if owed; send `blur` at old (rel target); send `focusout` at old
   (rel target if focused is still NONE, else null). If focused is no
   longer NONE, a listener moved focus: return.
4. If `target` is NULL, queue the ask and return.
5. Set focused to target, update the state bits;
   scroll it into view unless `preventScroll` (§ 10's F4); send `focus` at
   target (rel old). If focused is no longer target, return. Send `focusin`
   at target (rel old). Queue the ask.

**Events are made only when someone listens.** Each of the four is built
only when `d_event_listens` says a listener or handler for its kind exists
in the cluster (or a handler attribute in this document); otherwise the
step sets the state and sends nothing.

**Shadow trees** (d03): the focused element may be in a shadow tree; the
document's `activeElement` retargets to the host (libdom's `active_element`
already does), `ShadowRoot.activeElement` names the inner element while
focus is in that tree and null after, and the events dispatched at the
inner element are retargeted by the ordinary event path. A shadow host with
`delegatesFocus` given `focus()` focuses HTML's focus delegate (d04, f13):
the first descendant of its root, in the node tree's order, with an
`autofocus` attribute and a focusable area, else the first with one; a
nested host's focusable area is what its own root delegates to when that
delegates, else the host itself if focusable, so a non-delegating root is
never entered, and a slotted light node is never reached (f14). Without
`delegatesFocus` a host is not focusable unless its own kind makes it so.
Inertness and a closed details are asked up the FLAT tree (f12): an input
slotted under an inert wrapper in the shadow tree is inert.

**AUTOFOCUS** (HTML's autofocus candidates, as Chrome times them: i04,
i05, m6). Each binding keeps its document's candidates (`focus.c`
§ AUTOFOCUS): an element with an `autofocus` attribute inserted into the
window's tree is appended, or moved to the end if listed already, up to
`D_AUTOFOCUS`; setting the attribute on an element already in the tree
adds nothing. A binding made after its document was parsed in part or
whole (the runtime comes at the page's first need of script) takes the
elements already there in tree order (`d_focus_gather`), and a document
holding a candidate that has no binding when its parse ends is given one
then (yonder's `doc_has_autofocus`), whether or not it has a script host:
the root at its arrival (`autofocus_bind`) and a frame by joining
(`frame_join`). The candidates are heard by libdom's mutation listener,
which a binding has under the Modern Web or with frames on, so with both
off the bind is not made and autofocus does nothing (§ 11).

The list is FLUSHED at the rendering update, at its start, before the
Web Animations update and the animation frame callbacks
(`autofocus_steps`, in a display frame of a window not covered), as
Chrome 159 does: in `af-raf.html` (the kit's `af-raf-chrome.json`) the
candidate's `focus` comes before the first `scroll` event, the first
animation frame callback and `animationstart`, each of which reads it as
`activeElement`. yonder's view events (`resize`, `scroll`) are tasks at
their own cadence (MODERN_WEB.md § Slice 1b), so one due before the first
open frame runs before the flush, where Chrome's reads the candidate. It
is never flushed at an inline script, so a script after the element reads
`activeElement` as the body (i04).

WHAT ASKS FOR THE FRAME. The steps of the update run only in an open
frame of the display (`script_turn`), and a window asks the compositor for
one only when frame work is due (`frame_work_due`, `pictures_schedule`).
A page with no script, or whose script sets a timer and nothing more, asks
for none of its own, so each step with work names the asker that opens its
frame. Every asker answers "nothing" with scripts off, the window covered,
or nothing owed, so an idle page asks for no frame.

| The step, in `script_turn`'s order | Gated on an open frame | What asks for its frame when it has work |
|---|---|---|
| Autofocus's flush (`autofocus_steps`) | yes | `focus_frame_due`: a share of the tree holds candidates while `autofocus_processed` is clear (`os64_dom_autofocus_owed`, which needs the binding able to run the task, so a share that cannot be flushed asks for nothing) |
| The focus asks (`focus_asks_now`) | no: every turn | none needed |
| The root's Web Animations update | yes | `animation_next` (`yonder_scripts_web_animations_next`) |
| The frames' Web Animations updates (`frames_web_animations`) | yes | `animation_next` (each frame's `yonder_frame_rendering_next`) |
| The root's animation frame callbacks | yes | `animation_next` (`yonder_scripts_animation_next`) |
| The frames' callbacks (`frames_animation_frames`) | yes | `animation_next` (each frame's `yonder_frame_rendering_next`) |
| The focus steps (`focus_steps`, § 5) | yes | `focus_frame_due`: the root or a frame its turns serve owes its step (`os64_dom_focus_step_owed`: a removal to answer, or a focused element whose document or style moved since the step last judged it), so a timer that disables or hides the focused field on an otherwise idle page brings the blur at the next frame |

The scripts host opens a frame only when the window asked for one in the
cases that check these askers (`host_frame_asked`, the `frame asked for`
cases), each of which also checks that a further look asks for nothing.

The focus a flush asks for reaches the WINDOW before the animation frame
callbacks too (`focus_asks_now`, after the flush in `script_turn`): the
focus and blur asks the turn's task and the flush made are carried out
and the inputs they queued run, so a frame's candidate brings the
windows' `blur` and `focus`, then the frame's `focus` and `focusin`, and
both documents' callbacks read the parent's `activeElement` the iframe
and the frame's `hasFocus()` true, as Chrome 159 does (the kit's
`af-fraf-chrome.json`, a frame's candidate and a parent's timer
focusing the frame's field). A constraint report waiting holds every ask
to the turn's end, where the report's own focus keeps its place among
them; a form's reset and a navigation are always carried out there.

A document's TARGET (HTML's target element, `Page.targeted`) is the
element the fragment its address names now names, decided in one place
(`page_target`) at every change of that fragment, root and frame alike:
its arrival, a fragment navigation (a link, `location.hash`), and a
traversal between its own entries. HTML scrolls to the fragment, and so
sets the target, only at the first two; Chrome 159 moves it at the
traversal too, and yonder does as Chrome. `pushState` and
`replaceState` move the address and leave the target, in HTML and in
Chrome (the kit's `af-target-chrome.json`). An empty fragment, `top`
and a name naming nothing leave no target.

HTML keeps one list and one AUTOFOCUS PROCESSED flag for the top-level
document. yonder keeps each document's share in its binding and the flag
on the root's `Page` (`Page.autofocus_processed`), so it lives exactly as
long as the root document: a frame removed or navigated leaves it as it
was, and a new root document starts with it clear. The window makes the
shares one list, the root's first, then its frames' in tree order. A
binding is told one of two things, and they are different: DROP (its
share may not join this tree's flush: the share is emptied and the
binding goes on taking candidates) and CLOSE (the tree's flush is done:
the share is emptied and the binding takes no more). Only the window sets
the flag, and a binding closes only because the flag is set.

| At a flush, or when | The share | Its binding | `autofocus_processed` |
|---|---|---|---|
| An element with `autofocus` inserted into the window's tree, the binding open | the element appended, or moved to the end, while there is room | — | — |
| A binding made after its document's parse began (`d_focus_gather`) | the candidates in the tree, in tree order | — | — |
| No share holds a candidate | — | — | read, not changed |
| A share holds a candidate and the flag is set | every share closed | closed | stays set |
| The root's focused area is not the root document (an element of the root focused, or the focus in a frame), or the root is targeted (`Page.targeted`) | every share closed | closed | set |
| A frame's share whose document has an ancestor document of another origin (HTML's insertion steps ask it of every ancestor, and Chrome 159 refuses a frame of the top's origin nested in one of another: the kit's `af-nest-chrome.json`) | dropped | open | not changed |
| A frame's share whose document, or a frame document above it, is targeted (a frame's `Page.targeted`) | dropped | open | not changed |
| A share whose candidates are all gone from the tree or have no focusable area | emptied, one by one | open | not changed |
| A share's candidate with a focusable area found | the steps run on it, in a task | every share closed | set |
| A frame removed or navigated | goes with its binding; the new document's binding starts open | — | not changed |
| A new root document | new bindings, open | — | clear (a new `Page`) |

The flush runs the steps on the first candidate still in the tree whose
focusable area is found (a disabled one is passed over, m6), in a task
with the script rule for `:focus-visible`. Whether the root's focused
area is the root document is asked of the root alone: a frame's binding
that still remembers a focused element while the root has the focus
changes nothing, as HTML asks only the top-level document. Removing a
candidate before the flush takes it out of the running: it is skipped as
not in the tree.

| What happens | After the load's rendering update | Chrome |
|---|---|---|
| One candidate | it is focused, `:focus` and `:focus-visible`, its widget has the keyboard | i04, i05 |
| `activeElement` read by an inline script after the candidate | body, then the candidate after the update | i04 |
| Two candidates | the first | m6 |
| The first removed by a script, the second also a candidate | the second | m6 |
| The first removed, no second | nothing | m6 |
| The first disabled, the second a candidate | the second | m6 |
| The first disabled, no second | nothing | m6 |
| The address names an element of the page | nothing | m6 |
| The address names none | the candidate | m6 |
| A script focused another element first | that element | — |
| A candidate a script inserted | it | — |
| The attribute set on an element already in the tree | nothing | — |
| A same-origin frame's candidate, nothing focused in the parent | it, the frame the focused document, the parent's `activeElement` the iframe | m6 |
| The same with the parent's field focused | nothing; the parent's field keeps it | m6 |
| A frame of another origin's candidate | nothing | m6 |
| The same, then a candidate the root's script inserts | the root's candidate (the refusal set nothing) | — |
| A same-origin frame's candidate after its frame's own script focused one of its fields and the root took the focus back | the candidate (only the root's focus is asked) | — |
| A frame's candidate focused, the frame removed, then a candidate the root's script inserts | nothing (the flag is the root's) | — |
| A candidate in a frame of the root's origin nested in a frame of another origin | nothing | af-nest |
| The same nested in a frame of the root's origin | it | af-nest |
| A same-origin frame's address names an element of it | nothing | m6 (its frame row: the parent focused too) |
| A fragment navigation to an element after the load, then a candidate a timer inserts | nothing | af-target |
| Arrived at an element, then the fragment cleared, or set to a name naming nothing, then a candidate | the candidate | af-target |
| Arrived at an element, a traversal back to the entry before it, then a candidate | the candidate | af-target |
| `pushState` to an element's fragment, then a candidate | the candidate | af-target |
| A same-origin frame's own fragment navigation to an element, then its candidate | nothing | af-target (the frame's own) |
| A same-origin frame arrived at an element, its fragment cleared, then its candidate | the candidate | af-target (the frame's own) |
| A same-origin frame's candidate, then both documents' first animation frame callbacks | the windows' `blur` and `focus`, the frame's `focus` and `focusin`, then the callbacks, each reading the parent's `activeElement` the iframe, the frame's the candidate and its `hasFocus()` true | af-fraf |
| A parent's timer focuses the frame's field, then the callbacks | the same after the task, the call itself reading the split state (§ 10 Frames in F1) | af-fraf |
| A page with a script host and no binding when its parse ends (`<script nomodule>` under the Modern Web) | the candidate | — |
| Scripts off | nothing (§ 11) | — |
| The Modern Web and frames both off | nothing (§ 11) | — |

## 5. When focus leaves on its own

Chrome has two times, and so does this design.

**DURING THE VERB: removal and the focusable kind going away.** libdom's
mutation consumer (fullscreen.c's shape) sets a flag when a CHILDREN change
removes anything while a document holds focus, or when an ATTR change
touches the focused element's `tabindex`. A consumer may not call out with
the tree mid-change, so the flag is acted on when the verb ends: the DOM's
mutating members are [CEReactions] in the standard's IDL (`ce_reactions.inc`
wraps `removeChild`, `remove`, `innerHTML`, `textContent`,
`removeAttribute` and the rest), and the outermost `d_reactions_pop` runs
the check BEFORE the reactions the call queued, and again after them for
what they removed (Chrome's m13: a wrapper's `disconnectedCallback` hears
its focused input already blurred, and a focus it makes is its own). The
check: the focused element is still connected and still of a focusable
kind, else `d_focus_run(NULL, FIXUP)` at that document. The consumer holds
the focused element a removal took, and a moved one back in the tree is
let go only while it is still the focus, so a focus made between the
removal and the check (a host's move, which waits for the focus step) is
never taken for it. Chrome sends the removal's blur while the element is
still in the tree, so a listener above it hears it; ours is sent after,
at the element alone (DEBTS). A removal no script verb made (the parser, the host) is
checked at the next focus step. The wrapper exists while custom elements
do, a Modern Web row (`modern.c`); with the Modern Web off the check runs at
the focus step alone (§ 12 Q2).

**AT THE RENDERING UPDATE: everything else** (a01, a02, a03, d07, d09,
e02, e03). The focus step (`os64_dom_focus_step`), which yonder calls in
its rendering step after the animation frame callbacks (and whose work
asks for that frame, § 4's table of askers), runs the full
focusable test (§ 2) on each focused element of the chain and unfocuses one
that fails, as one task, and records FOCUS_WITHIN again for one that stays
(§ 6). It judges again only when the document has moved beyond its focus
bits or the host's style generation moved (`os64_dom_set_style_generation`,
`dom/text_style.h`): style changes with the document still, and Chrome
blurs a field a media query hides on a resize at the next rendering update
(m14; a rule the CSSOM inserts, `sheet.disabled` and a rule hiding it do
the same). yonder's generation is its Page's count of trees given, which a
layout and a kept restyle each move, and a sentinel while the page on
screen owes a layout for its view, sheets, pictures or fonts, so the step
asks and the asking lays out in the same update (`script_style_generation`;
`loop_view_focus_style` in the scripts host). e04 follows: a control disabled and enabled again within a
task is never unfocused, because nobody looked in between. `type=hidden`
and a lost `href` wait for the update although they change the kind, which
is Chrome's answer (d07, d09, e02, e03) and the reason the verb-time check
looks at `tabindex` only.

## 6. :focus, :focus-within, :focus-visible

Three libhtml state bits beside FULLSCREEN, written by libdom through
`os64_html_set_state` (`focus.c`'s `own_bits`) as the focus moves, before
the events (activeElement and the bits agree inside every handler):

- FOCUS_WITHIN on the focused element and each of its ancestors in the
  flat tree, a shadow host and a slot included (b14, b16). It follows the
  binding's focused element alone: with the GUI window unfocused it stays
  (j01). An iframe holds it when the iframe itself is focused (b20), and
  nothing while its document holds the focus (k01, k06, b17): no bit
  crosses a document's edge.
- FOCUS on the focused element and on each shadow host whose tree holds it
  (b14, b15), only while the window has the system's focus
  (`os64_dom_window_focus`; j01, j02).
- FOCUS_VISIBLE on the focused element when the focus is shown, with the
  same window condition. A person's move by key shows it; one by a press
  shows it on what takes typing (a text field, a textarea, an editing
  host). A script's `focus()` follows its `focusVisible` option, else shows
  it unless the last focus in that document was a person's press and no
  key has come since (b09 to b13, b25). The flag is `focus_pointer`, each
  binding's own: a press through that binding's steps that focuses an
  element sets it; a press that focuses nothing (only lets the focus go)
  or lands on the element already focused leaves it as it was, since the
  flag says how the last focus was MADE (m10: a press on a button, then
  on the empty page, then a script's `focus()`, shows no ring; a Tab
  before the same press, it does). A KEY move there and every key the
  page has clear it (`os64_dom_key_seen`, told to every binding of the
  tree, a modifier alone included), and that key shows the ring on the
  element focused: a pressed button matches `:focus-visible` from the
  first key (m10). A key typed into the window's own controls (the
  address field) is not the page's input and changes neither. A document
  with no binding keeps the same flag in the window (`s_focus_pressed`,
  set by a press that moves the focus into a page's widget). A press in
  one document does not decide another's: a press on the parent's
  button, then the frame's own `focus()` of its field, shows the ring,
  and so do a press in the frame (on its field or its button) then the
  parent's script focusing the parent's field, and a press on a parent's button then the parent's
  script focusing the frame's field (m8, its `xdoc` ways, same-origin and
  cross-origin where they can be). The element losing focus
  does not decide it (b11).
- A script's `focus()` that moves the focus into another document, run
  from a timer or a message rather than inside a window event, carries
  the window's focus there after the task, before the turn's animation
  frame callbacks (`focus_asks_now` runs the inputs `focus_page_move`
  queued, and `focus_state_sync` with them; one asked later in the turn
  waits for the next turn's start), so
  the field matches `:focus` and draws its ring without waiting for the
  person's next move (m8: every way into a frame's field shows it, in
  Chrome, same-origin and cross-origin).

Only bits that MOVE are written: FOCUS_WITHIN from the element left up to
the nearest common ancestor with the element reached, and down from there;
the common ancestor keeps it through the `blur` (e02, e04). The binding
RECORDS the chain it wrote FOCUS_WITHIN on (each node held), and a move or
a loss clears that record, not the flat tree as it stands then: a slot
removed, a `slot` attribute changed, a shadow root attached to an
ancestor or an assigned node replacing focused fallback content cuts the
focused element off its flat ancestors before its blur, and a blur
listener can remove the common ancestor the bit was left on; a climb of
the tree as it is now would leave those ancestors matching
`:focus-within` with nothing focused (`test_dom_focus.inc`
`dom_focus_within_chain_cases`). The same changes made while the element
keeps the focus are answered at the focus step: when the document has
moved beyond its state bits (`os64_html_version_beyond_state`), the step
records the chain again along the flat tree as it stands, the shared tail
untouched and an unchanged chain not written
(`dom_focus_within_flat_cases`). Chrome 159 keeps the chain it set at the
focus instead (the focus kit's m12: after `slot` moves from a to b, then
a blur and a focus, both wrappers match, for good), which no page can
use; Selectors 4 and the moveBefore WPT test want the flat tree's.

**A document with no binding has bits too.** A page with scripts off, or
a frame whose binding does not exist yet, has no libdom to write them, so
yonder writes them through `os64_dom_focus_bare` with its own pointer flag
and the window's word, and restyles the shown page when they moved. A
binding's first word on the focus (`os64_dom_focus_adopt`, given at every
birth, with no element for a binding made by a focus move) clears them,
so a binding starts from its own.

libgarb's `P_USER_ACTION` reads each pseudo-class's own bit, `:focus`,
`:focus-within` and `:focus-visible` here and `:hover` and `:active` from
the pointer (HOVER.md); after a pseudo-element each matches nothing. The
chain and its record are one piece of code for `:focus-within` and those
two (libdom `state_chain.c`).

**A state change restyles only where a rule reads that state.** A STATE
change carries `state_moved`, the bits it moved, and the selectors'
dependency summary says where each bit is read. A moved bit no rule reads
marks nothing; one read only in subject compounds (`input:focus`,
`.box:focus-within`) marks the element alone; one read left of a
combinator is a key of the selector readers, and marks the reach of each
reader whose filters pass at the element, the readers found by the
element's own id, classes and type, and more of them than are worth asking
marked unasked (cascade.c `state_readers`); one read in an `of S` takes
the attribute path's subtree and sibling walk; one read inside `:has()`
climbs to the anchors. One read in a slot's compound of a
`::slotted()` rule (`slot:focus-within::slotted(x)`) matches at the slot
but styles what is assigned to it, so it marks the assigned elements,
and a `:has()` there does the same when it turns at the slot; a slot read
only in its own subjects still marks itself alone. FOCUS_VISIBLE always
counts as read in a subject, because libflow's user-agent ring reads it
and is no rule the cascade sees. `:fullscreen`'s bit, and a STATE change
that names no bits, mark the subtree as before.

**The ring is the user agent's `:focus-visible` outline.** libflow's
`sheet()` gives an element with FOCUS_VISIBLE `outline: auto 1px #101010`,
offset 1px on a link and 2px on a checkbox (Chrome's computed values),
and paint.c draws `auto` as Chrome does: two tones (a dark 2px ring, 1px
of white outside it), inside the border box of a text field, over the
border's outer 2px, whether the field is the native well or a box of the
page's own (a background, a border, a radius, `appearance: none`: the
kit's m4 and m11 captures), and across the outline edge otherwise, its
corners the box's radius plus the growth. Where a widget is drawn over
the box (a button the face draws, a checkbox), the dark ring lies wholly
outside the border box at least, so the widget does not cover it; Chrome
draws a button's inside, over its border, which yonder's widget would
hide. Where both rings lie is libflow's (`flow_focus_ring`, asked of the
tree, so the painter's widths are at the zoom the tree was laid out at,
the one its ink is measured at, whatever its view's zoom), and every
pixel they paint is the box's outline as libflow measures it
(`flow_outline_ink`): its ink, the outline walk a repaint's part asks and
what the box draws for `flow_box_covered`, so a focus move repainted in
parts reaches the white edge where the ring comes and where it goes
(`fp_ring_ink` and the forms-paint damage case 14).
An author's `outline: none` takes it away, an author's outline draws in its
place, and an inline box's pieces each get a ring (one round all of them is
a DEBTS row).

**A focus move restyles in place.** The bits move the document's version,
which the readers that never read them must not take as a change. libhtml
counts the version moves made by changes of `OS64_HTML_STATE_USER_ACTION`
bits alone, the focus's among them, and
`os64_html_version_beyond_state` is the version less those: yonder's model
of the page, libpage's reading and a frame's widget list key on it, so a
focus move rebuilds none of them. The cascade updates, the shown tree is
restyled in place (`flow_restyle_in_place`, PAINT when only paint moved),
and the controls are placed, not built again. Each `focus()` asks whether
its target is rendered, which brings the style current, so the move before
it is restyled then, as Chrome recalculates style there. So, the counts the
hosts pin for a hundred `focus()` calls alternating between two fields
(`test_yonder_focus.inc`'s count case, `test_html_changes.inc`'s
`t_change_log_state`):

- 0 layouts: each move's restyle is kept in the shown tree, the model is
  never rebuilt, and the version beyond the state does not move (with no
  author rule, the user agent's ring alone reads a moved bit);
- the change log allocates nothing a move in steady state: libhtml keeps
  up to 32 plain change entries (no names, no node arrays) the log let go
  of, for the next STATE or TEXT change, and frees one past the cap. The
  restyle in place allocates what it builds (DEBTS);
- a keydown with no press since writes no change, and the window's loss
  and activation with nothing focused cost nothing: no change, no
  allocation.

**Where a move still costs a layout.** The first two are DEBTS rows:

- a quirks-mode page: libflow keeps no restyle in place there;
- a cascade renewed rather than updated: an update past the cascade's
  retained budget, or one that reaches more than half the elements
  (`GARB_UPDATE_BROAD`, which a rule like `html:focus-within body` makes of
  a first or last focus), builds a new cascade, and a tree whose records
  point into the old one cannot be kept;
- a rule that gives a focused `<button>` a box of its own (`button:focus {
  background: ... }`): the page drawing the box is what keeps a button
  from being the face's own (`f_button_faced`), so it is placement there,
  as it is when a class does it. At any other element it is paint.

A rule reading a focus bit left of a combinator costs no layout, but
restyles the whole reach of each element whose bit moved and that its
compound's filters pass (`.row:focus-within label`: a row's subtree), the
page's when the compound passes at the root (the DEBTS row for a state
read left of a combinator names what stays broad).

## 7. Frames

libdom already holds the frame tree (`struct os64_dom_context`: `parent`,
`frame_element`, `frame_holder`, `active`), so the cluster's focused
document is one pointer on the cluster, and the steps cross documents
without the host.

**Focus moving into another document** (k01, k03, the frame's own script
or the parent's script calling the frame field's `focus()`): with the
focused document P and target in F,

1. unfocus P's chain from the bottom up, each document's focused element as
   § 4 step 3 with rel null (k01: `blur` pa rel null);
2. `blur` at each window leaving the chain, bottom up (P's window);
3. set the focused document to F; each ancestor of F's focused element
   becomes the iframe holding the chain (for `activeElement`; no state bit);
4. `focus` at each window joining the chain, top down (F's window);
5. focus target in F as § 4 step 5, rel null.

k02 is the same walk the other way: `blur` fi, `focusout` fi, F's window
`blur`, P's window `focus`, `focus` pa, `focusin` pa.

**`iframe.focus()` from the parent** (k06) is a focus of the iframe element
in P: § 4 with rel the iframe (`blur` pa rel fr, `focusout` pa rel fr), then
the window walk (P's window `blur`, F's window `focus`), then `focus` and
`focusin` at the iframe (rel pa). F's activeElement is its body; the iframe
matches no state.

**`contentWindow.focus()`** (k07) and a frame's own `window.focus()`:
unfocus P's chain, P's window `blur`, F's window `focus`, F's
activeElement its body. The top-level window's `focus()` and `blur()` stay
no-ops (c22; a page does not take the person's window).

**`activeElement` in an ancestor** is the iframe holding the chain (k01,
k05: still the iframe after the frame's field is blurred, since F stays the
focused document). **`hasFocus()`** is "the window has the system's focus
and this document is on the chain" (k01: both true; start: P true, F
false).

**A focused frame removed** (k08): its document leaves the cluster with no
events, the focused document becomes NONE, and the parent's activeElement
is its body and `hasFocus()` false, until the next focus change. § 12 Q3.

**The host** follows the focused document as it follows an element, by
reading libdom's state at the ask: yonder's `focus_page_move` and
`focus_chain_answer` read libdom's focused document instead of `g.focus_doc`
and `g.focus_node`, which retire.

## 8. A person's click and Tab

**Both become requests to libdom.** Today a widget takes focus on its own
press or on Tab, and `focus_follow` turns that into queued IN_BLUR, IN_CHANGE
and IN_FOCUS events. Instead:

- **A press** that was not prevented (`mousedown`'s default) asks libdom to
  run the click focusing steps at the pressed node as a task
  (`os64_dom_focus_at(dom, node, OS64_DOM_FOCUS_POINTER)`): the nearest
  inclusive ancestor in the flat tree that is focusable is the target, and
  with none the target is NULL (focus leaves the focused element, as a
  press on empty page does in other browsers). A press in a frame runs it in
  the frame's document; the frames steps do the rest. As built, yonder
  queues it (`focus_press`) after a primary `mousedown` nobody cancelled
  that left the keyboard focus off every page widget; a press that reached
  a widget is that widget's move, as Tab's is. The view taking the keyboard
  focus for the press sends nothing of its own in the press's document:
  the press's steps let go of the element left there, so its
  `relatedTarget` names the element the press reached (p04).
- **A label's click** focuses its labelled control and clicks it (d05,
  p09): libdom's activation for a label, which `label.click()` and a
  person's click both reach. A click whose target is interactive content
  inside the label, the control itself included, is that content's alone.
  The control hears the click the label heard (p10): a person's is
  trusted at the control, with the press's detail and place, and what it
  activates is the person's (a labelled submit's navigation is
  user-activated); `label.click()`'s is untrusted, as the script's.
- **Tab** keeps libui's order over the widgets (`os64_ui_focus_next`). When
  Tab lands on a page widget, yonder asks libdom to focus that widget's
  element (`OS64_DOM_FOCUS_KEY`). When the view takes the focus from a
  page widget with no press (Escape in a field), yonder asks libdom to let
  that element go (`OS64_DOM_FOCUS_LET_GO`). **What Tab may land on is
  libdom's answer**: a Tab whose KEY move libdom refuses (no task ran, and
  its focus is elsewhere: a control inside an `inert` subtree has a widget
  libui orders) carries on to the next widget in the same direction
  (`tab_carry_on`), stopping where it began when every candidate is
  refused.
- A press on a widget, or Tab onto one, may already have moved libui's
  focus. At the end of every window event's inputs yonder reconciles
  (§ 3), so a prevented `mousedown` leaves the focus and the caret where
  they were (p01) and a listener that took the focus away wins (p02).
- **Keys from the view go to the focused element**: `keydown`, `keypress`
  and `keyup` dispatched by the view target the DOM's focused element, or
  the body with none, which is what lets a `tabindex` element or a link
  hear its keys.
- **The view's default key actions survive.** A key no listener prevented
  still does what it does today with the body as target: Space and
  Shift+Space, the arrows, PageUp and PageDown, Home and End scroll the
  page (p05); one a listener prevented does not (p06).
- **Enter and Space on what has no widget are booked** (§ 11). Other
  browsers make Enter on a focused link a click at it from the person
  (p07a: `keydown`, `click`, the link followed), and Enter on a focused
  button a click at `keydown`, Space at `keyup` (p07b). It is more than a
  few lines over the existing dispatch: libdom has no door for a trusted
  click a key makes, with its activation, and Space's click waits for a
  `keyup` whose `keydown` nobody prevented. A button with a widget keeps
  its widget's own handling.

What Tab does not reach is booked (§ 11): links, `tabindex` elements and
editing hosts are not in libui's order, and a positive `tabindex` orders
nothing.

## 9. Cost

- **A `focus()` or `blur()` that changes nothing** costs the tests in § 2
  up to the first that fails, or the comparison with the focused element.
  No allocation, no style, no event. The rendered test runs only for an
  element that passes the other five.
- **A `focus()` that changes focus** costs at most one style priming (a
  layout only if the tree changed since the last one), four events (each
  made only when listened for), two `commit` calls, and one ask; from F2,
  the state-bit writes of the elements whose bits moved (each a change-log
  entry and a version move) and § 6's restyle.
- **A version moved by a state bit alone lays nothing out** on a
  standards-mode page whose cascade updates. The priming call asks whether
  the layout is current; the cascade marks only where a rule reads a moved
  bit (§ 6), and the restyle of what it marked is kept in the shown tree
  when no box moves. The count is § 6's.
- **The host's follow** is one widget focus change per task however many
  steps ran.
- **The fixup** costs the rendering update one focusable test per document
  on the chain (usually one), and the verb-time check a flag test per
  mutation and one connectedness walk per verb that removed something while
  focus was held.

## 10. Slices

Each slice ends with the DOM host run, the yonder scripts host run, the
WPT focus directory's update, and a QEMU page load of its page.

**F1, the steps in one document, in two commits** so a regression in
typing can be found by bisecting. F1 and F3 stay out of libgarb and libflow.

*F1 (a).* libdom's focused element; § 2's test; § 4's steps and the two
new event kinds; `focus()`, `blur()`, `activeElement`,
`ShadowRoot.activeElement`; the ask, yonder following and reconciling
(§ 3); the `commit` hook; the person's existing
focus moves (a press on a widget, Tab) routed into the same steps. After
(a) every existing host case about typing, Tab order, change-before-blur
and frames input passes with only the event order changed.

*F1 (b).* A press on a focusable element that has no widget (§ 8's press,
p04); keys from the view to the focused element and their default actions
(§ 8); a label's click, `label.click()` and a person's (d05, p09). Enter
and Space on what has no widget are booked (§ 11).

*Frames in F1.* Each document's focused element is libdom's. A person's
move from one document to another is completed by yonder as today, inside
the press task: the element's `blur` in the document left, the windows'
`blur` and `focus`, then the element's steps in the document reached. A
SCRIPT's move into another document is queued: in the call the reached
document's binding focuses the target without the window's word, so it
sends nothing and lights only `:focus-within`, and its `activeElement`
moves; the `blur` in the document left, the windows' events, and the
target's `focus` and `focusin` with its `:focus` come after the task,
in that order, when yonder runs the inputs `focus_to_dom` and
`focus_page_move` queued and `focus_state_sync` gives the target its
word: in the same turn, before its animation frame callbacks
(`focus_asks_now`), for a move a task or autofocus's flush asked for,
and at the next turn's start for one asked later. Until then a script
reads a split state. DEBTS.md's row "A
script's `focus()` into another document of the window is completed
after the call"
is the record, with what each read answers; the one `change` such a move
loses (one commit value, `g.commit_node`, for the whole window) has a row
of its own.
An ancestor's `activeElement` is the iframe holding the focus, answered
through `options.focus` as today. F3 moves all of it into libdom.

Host tests: a new `tools/test_dom_focus.inc` with one case per row of § 1
that F1 covers (c01 to c13, c16, c17, c21, d01 to d06, d10) and § 2's
priming count; `test_yonder_document.inc`'s `document_focus_case` flips to
the synchronous answer; `test_yonder_frames_input.inc`'s `fi_widgets` order
cases (`:1241`) and `test_yonder_scripts_host.c`'s `input_activation` and
`input_ui_events` move to the four-event order; p01 (a prevented
`mousedown` leaves `activeElement` and the caret), p02, p03, p04, p05 (one
default key action), p06, p08, p09; the count of § 6's first line, which F1 meets
with no bits: a hundred `focus()` calls alternating between two fields, 0
layouts and 0 elements restyled.
Page: `tools/pages/focus-order.html`, judged by eye in QEMU: each case's
log on screen, and the plain person's path (click a field, type, Tab to the
next, type, click empty page) with its log, which must look and feel as it
does today.

**F2, fixup and the state bits, in two PRs.** The transitions builder's
branch is NOT merged into it: the two arcs meet at the merge-up into the
integration branch. What they share is pinned by
`test_yonder_focus.inc`'s `focus_like_a_class_case`: a focus move reaches
style as a class toggle does, a state change the cascade's update marks
and the restyle kept in the shown tree writes. The transitions' own cases
for a focus move (f01 to f05) are owed at the merge-up and run there.

*F2a.* § 5 both times; § 6's bits, the bare door, libgarb's split and the
gate, version beyond state and the restyle in place, the UA ring and the
ring on each piece of an inline; the window's own focus (j01 to j04: the
loss built as j04's mirror, its capture owed, marked in
`test_dom_focus.inc`); P3a's exception for the focused field deleted (its
ring is the UA outline now); `author_box` paint-only except at a
`<button>`, in a commit of its own.
Host tests: c14, c15, a01 to a04, d07 to d09, e02 to e04; libgarb cases for
each pseudo-class and the gate; `test_yonder_focus.inc`'s count case
(0 layouts across a hundred moves, the change log allocating nothing, a
key and an activation with nothing to change costing nothing, j01) and
the case above; libflow's restyle cases for `author_box`; c20. Page:
`tools/pages/focus-styles.html` (a ring on the focused field, a
highlighted container with `:focus-within`, floating labels, a form with
`outline: none` and a `:focus` border, the same in a frame), judged by eye
on light and dark paper.

*F2b, stacked on F2a.* The widget hand-off for a `focus()` during the
first load's scripts (§ 3), autofocus (§ 4's AUTOFOCUS: the candidates
flushed as Chrome times them), and both in frames.
Host tests: `test_yonder_focus_load.inc` (i01 and i02 launched and
navigated, with no window event after the load; § 4's autofocus table
for the root, scripts off included) and `test_yonder_focus_frames.inc`
(a frame's inline `focus()`, its autofocus rows and the processed flag's
lifecycle across the tree, modern and classic input), both in
`YONDER_FOCUS_ONLY`.

**F3, frames.** § 7: the cluster's focused document, the windows' `focus`
and `blur`, `contentWindow.focus()`, `hasFocus()`, the frame removed;
yonder's frame focus reading libdom's. A frame of ANOTHER ORIGIN is
captured first (f2's parent on one 127.0.0.1 port and its frame on another
are two origins), and the DEBTS row for focus from another origin says what
Chrome did.
Host tests: k01 to k08 in `test_yonder_frames_input.inc` (fi_focus,
fi_going and fi_focus_rule change with it), and the other-origin cases.
Page: `tools/pages/focus-frames.html` with a same-origin frame.

**F4, the focus scroll.** `focus()` scrolls the page's view so the element
shows, unless `preventScroll` (c18), synchronously, as the view's scroll
setters already are; a person's Tab onto a control scrolled out of the
clip scrolls it in, and its widget then shows and takes the focus. Nested
scroll containers and frames' parents stay booked. Host test: c18.

## 11. Left out, to DEBTS.md

Each becomes a DEBTS.md row, with its reason, in the slice whose work
leaves it out.

- **Sequential navigation in libdom**: links, `tabindex` elements and
  editing hosts in Tab's order, positive `tabindex` ordering, Shift+Tab
  through them. Tab stays libui's widget order.
- **The dialog and popover focusing steps** (booked in F1; `autofocus`
  itself is F2b's).
- **Autofocus with scripts off**: a page read without scripts has no
  binding, so it keeps no candidates (F2b). Nor with the Modern Web and
  frames both off: the candidates are heard by libdom's mutation
  listener, which a binding then does not have (F2b).
- **A focus scroll in a nested scroll container or a frame's parent**
  (DEBTS's scroll-into-view row).
- **A caret in an editing host**: it takes focus and its key events, but
  no caret or typing, and Space and the arrows at it scroll the page;
  editability inherited from above its parent is not read (§ 2).
- **Keys at a control whose widget is hidden** go to the view and, not
  prevented, scroll the page (§ 3).
- **A script's `focus()` into another document**: completed after the
  task rather than inside the call, its order kept, and the `change` it
  loses (§ 10 Frames in F1); F3 pays both.
- **`:hover` and `:active`**: built since (HOVER.md).
- **A `:focus-within` rule left of a combinator** restyles the whole reach
  of the compound that reads it where its filters pass, the page's when it
  sits on the root (§ 6's honest cost).
- **Focus from a frame of another origin** with no gate (§ 12 Q4), saying
  what Chrome does, from F3's capture.
- **Enter and Space on a widgetless link or button** (§ 8), booked in
  F1 (b) beside sequential navigation.
- **`visibilityState`** (the `hasFocus()` row, narrowed to it once F2a
  followed the GUI window's focus).
- **The union ring round a wrapped inline**: one ring a piece until then.
- **What a kept restyle allocates**, about twenty blocks a focus move, and
  **a quirks-mode page reusing nothing of its last layout**: both rows F2a
  measured.

Rows paid by the slices: `focus()` after the task (F1), `focusin` and
`focusout` never fired (F1), `:focus` and kin never matching (F2, narrowed
to `:hover`/`:active`), `hasFocus()` blind to the GUI window (F2a),
`autofocus` doing nothing (F2b, narrowed to scripts off and the dialog and
popover steps), a frame's `window.focus()` doing nothing (F3).

## 12. Questions for Fable, each with my lean, and the rulings

Ruled 2026-12-21: every lean below is taken. Q4's other-origin answer is
captured in F3 rather than left unknown (§ 10).

**Q1. `tabindex` removed: during the verb, or at the update?** Chrome
unfocuses during `removeAttribute('tabindex')` (d08) but waits for the
update when `href` or `type` makes the element unfocusable (d09, d07).
*Lean: match Chrome.* It costs one attribute-name test in the consumer we
need for removal anyway, and the difference is observable to a page that
reads `activeElement` straight after.

**Q2. Removal's events fire inside the verb.** That needs the
[CEReactions] pop as the place (the consumer cannot call out mid-change),
so with the Modern Web off (no custom elements, no wrapper) the check waits
for the focus step. *Lean: accept it.* The order of events is unchanged,
only their time, and with the Modern Web off they are plain `Event`s
anyway.

**Q3. A focused frame removed leaves no document focused** (k08:
`hasFocus()` false in the parent). *Lean: match Chrome* for what a script
reads; yonder's keys keep going to the top-level document's view meanwhile,
and the next press or `focus()` puts the chain back.

**Q4. A frame of another origin calling `focus()`.** The captures are
same-origin. *Lean: no gate*, the frames steps run whatever the origins, and
a DEBTS row names the activation gate other browsers may apply, to be
captured when a page needs it.

**Q5. Editing hosts and links focus with no widget.** They become
focusable for `focus()` and a press, take key events at the element, and
show `:focus`, but Tab skips them and an editing host has no caret. *Lean:
yes, in F1*, since `activeElement` and the events are what scripts read;
the rest is booked (§ 11).

**Q6. A control whose widget is hidden** (scrolled out of the clip) when
`focus()` is called with `preventScroll`. The DOM focus moves; the host's
keyboard focus goes to the view, and the widget takes it when it shows
again. *Lean: that*, rather than showing a widget outside the clip.

**Q7. The window's own `focus` and `blur` on the GUI window's focus.**
Cheap once § 7 sends window events. *Lean: leave it to its row* (the
`hasFocus()` row), since it moves `hasFocus()` for every page on the P5 and
deserves its own test on the machine.
