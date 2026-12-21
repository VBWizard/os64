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
`f1-chrome.json`, `f2-chrome.json` and `f3-chrome.json` beside them. The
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
| `x.blur()` on an element not focused; `old.focus()` again; `focus()` on something not focusable; `body.focus()`, `html.focus()`, `body.blur()` | nothing | none | unchanged | c04, c05, c06, c07, c08, d01 |
| A listener for `blur` or `focusout` of old moves focus to c | the inner steps run whole; the outer target is ABANDONED | `blur` old (rel new), [`focus` c (rel null), `focusin` c (rel null)], `focusout` old (rel null) | focused = c; new never focused | c11, c12 |
| A listener for `focus` of new moves focus to b | the inner steps run whole; the outer `focusin` is SKIPPED | `focus` new, [`blur` new (rel b), `focusout` new (rel b), `focus` b (rel new), `focusin` b (rel new)] | focused = b | c10 |
| `new.blur()` inside new's own `focus` listener | inner unfocus; outer `focusin` skipped | `focus` new, [`blur` new (rel null), `focusout` new (rel null)] | focused = NONE | c13 |
| The focused element (or an ancestor) removed or moved, by a script's verb | unfocus, DURING the verb | `blur` (rel null), `focusout` (rel null) | focused = NONE | c14, c15, a04 |
| The focused element's `tabindex` removed, leaving it not focusable | unfocus, during the attribute's verb | `blur` (rel null), `focusout` (rel null) | focused = NONE | d08 (§ 12 Q1) |
| The focused element made disabled, `display: none`, `visibility: hidden`, inert, `type=hidden`, or a link losing `href` | nothing in the task; the RENDERING UPDATE unfocuses it, after the frame callbacks | `blur` (rel null), `focusout` (rel null) at the update | focused = NONE | a01, a02, a03, d07, d09, e02, e03 |
| The same, undone before the update | nothing | none | unchanged | e04 |
| An element shown or enabled earlier in the same task, then `focus()` | focus (its style is fresh) | as c01 / c02 | focused = new | c09 |
| An untrusted `new FocusEvent('focus')` dispatched | an event, not a step | the event alone | unchanged | c21 |
| `preventDefault()` in `focus` or `focusin` | nothing more | — | unchanged by it | c17 |
| `label.click()` | focus the labelled control | as c01 / c02 | focused = the control | d05 |
| `button.click()` | nothing for focus | — | unchanged | d06 |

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
   `select`, `textarea`; `a` and `area` with `href` in no namespace (an
   `area` in a `map` an image uses), SVG `a` with `href`; `iframe`;
   `summary` that is its `details`' first summary; `audio` and `video`
   with `controls`; an element whose `tabindex` parses as an integer
   (`-1` included, d08); an editing host (`contenteditable`). Readonly
   inputs and radios are focusable. `label`, `body` and `html` are not
   (c07, d01).
3. It is not disabled: its own `disabled`, or a disabled `fieldset`
   ancestor outside that fieldset's first `legend` (c07; `disabled()` in
   window.c is the rule, extended to the fieldset form).
4. It is not inert: no `inert` ancestor (c07).
5. It is not inside a closed `details`, outside its summary (c07).
6. It is BEING RENDERED and visible: neither it nor an ancestor is
   `display: none`, the `hidden` attribute included through the UA sheet,
   and it is `visibility: visible` (c07).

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
cannot hide anything).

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
  that widget takes the focus, with its caret;
- it has none (a link, a `tabindex` element, an editing host, a control
  whose widget is hidden because it is scrolled out of the clip, a frame's
  media element): the view takes the focus, and the page's key events go to
  the focused element (§ 8);
- NONE: the view takes the focus, as a press on empty page does today.

Asks coalesce by reading the state, so a script that calls `focus()` a
hundred times in one task moves the widget once, and the eight-ask limit
(`g.asks`) no longer loses a focus. **Following never runs a step**: yonder
setting a widget's focus because libdom asked must not send events back,
which today's `focus_follow` would (it queues IN_BLUR and IN_FOCUS from any
widget focus change). The ask carries libdom's FOCUS GENERATION, a count the
steps move; `focus_follow` sends nothing for a widget change it made to
match that generation.

**A control's uncommitted edit** (HTML's focus update steps: a text field
the person changed since it took focus fires `change` before `blur`) is the
host's knowledge, since the value lives in libpage's model. libdom asks one
new hook in the unfocusing steps, `options.commit(opaque, node)`, which
answers whether the control owes `change` and marks it committed; libdom
sends `change` then, before `blur`. This is what today's IN_CHANGE does for
the person's own focus moves; through the hook a script's `blur()` and a
fixup commit too.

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
   move the generation, update the state bits; ask `commit` and send
   `change` if owed; send `blur` at old (rel target); send `focusout` at old
   (rel target if focused is still NONE, else null). If focused is no
   longer NONE, a listener moved focus: return.
4. If `target` is NULL, queue the ask and return.
5. Set focused to target, move the generation, update the state bits;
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
`delegatesFocus` given `focus()` focuses its first focusable descendant in
the shadow tree (d04); without it, it is not focusable unless its own kind
makes it so.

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
the check after the queue it pushed. The check: the focused element is still
connected and still of a focusable kind, else `d_focus_run(NULL, FIXUP)` at
that document. A removal no script verb made (the parser, the host) is
checked at the next focus step. The wrapper exists while custom elements
do, a Modern Web row (`modern.c`); with the Modern Web off the check runs at
the focus step alone (§ 12 Q2).

**AT THE RENDERING UPDATE: everything else** (a01, a02, a03, d07, d09,
e02, e03). The focus step (`os64_dom_focus_step`), which yonder calls in
its rendering step after the animation frame callbacks, runs the full
focusable test (§ 2) on each focused element of the chain and unfocuses one
that fails, as one task. e04 follows: a control disabled and enabled again within a
task is never unfocused, because nobody looked in between. `type=hidden`
and a lost `href` wait for the update although they change the kind, which
is Chrome's answer (d07, d09, e02, e03) and the reason the verb-time check
looks at `tabindex` only.

## 6. :focus, :focus-within, :focus-visible

Three libhtml state bits beside FULLSCREEN, set by libdom through
`os64_html_set_state` as the steps change focus:

- FOCUS on the focused element of a document on the focus chain. Not on an
  iframe whose document holds focus (k01, k06: the iframe matches neither
  `:focus` nor `:focus-within`).
- FOCUS_WITHIN on the focused element and each of its ancestors in the
  flat tree, a shadow host included (d03).
- FOCUS_VISIBLE on the focused element when the focus is shown: a Tab
  always; a press only for a control that takes typing (a text field, a
  textarea, an editing host); a script's `focus()` when the person's last
  input was a key or there was none (c20, a fresh page: true on a `div`
  with `tabindex`), or the target takes typing, else when the element
  losing focus had FOCUS_VISIBLE. That is the standard's suggested
  heuristic, and the one other browsers use.

libgarb's `P_USER_ACTION` splits: `:focus`, `:focus-within` and
`:focus-visible` read their bits, `:hover` and `:active` keep answering
false (DEBTS's row narrows to those two).

**A state change restyles only where a rule reads that state.** Today a
CHANGE_STATE is marked as an attribute change is (`mark_changed`), and a
focus move sets bits on every ancestor, the root element included; marked
that way, every focus move would restyle most of the page. libgarb's
dependency summary gains one bit per state pseudo-class the rules read
(`garb_selector_dependencies_t`), the change entry carries the bits as they
were (`state_was`, so the cascade sees which bits moved), and a state change
whose moved bits no rule reads marks nothing. A page with no `:focus` rule
restyles nothing when focus moves, and one with `input:focus` restyles two
elements.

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

**The host** follows the focused document as it follows an element: the
ask names the generation, and yonder's `focus_page_move` and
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
  the frame's document; the frames steps do the rest.
- **Tab** keeps libui's order over the widgets (`os64_ui_focus_next`). When
  Tab lands on a page widget, yonder asks libdom to focus that widget's
  element (`OS64_DOM_FOCUS_KEY`).
- A press on a widget, or Tab onto one, may already have moved libui's
  focus; that is harmless, because after the task the host follows libdom
  (§ 3) and a listener that moved focus elsewhere wins.
- **Keys from the view go to the focused element**: `keydown`, `keypress`
  and `keyup` dispatched by the view target the DOM's focused element, or
  the body with none, which is what lets a `tabindex` element or a link
  hear its keys.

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
  made only when listened for), one `commit` call, `1 + depth` state-bit
  writes (each a change-log entry and a version move), and one ask. The
  restyle those bits cause is zero with no focus rule in the sheets (§ 6).
- **The host's follow** is one widget focus change per task however many
  steps ran.
- **The fixup** costs the rendering update one focusable test per document
  on the chain (usually one), and the verb-time check a flag test per
  mutation and one connectedness walk per verb that removed something while
  focus was held.

## 10. Slices

Each slice ends with the DOM host run, the yonder scripts host run, the
WPT focus directory's update, and a QEMU page load of its page.

**F1, the steps in one document.** libdom's focused element and
generation; § 2's test; § 4's steps and the two new event kinds; `focus()`,
`blur()`, `activeElement`, `ShadowRoot.activeElement`, `label.click()`;
the ask carrying the generation, yonder following (§ 3) and `focus_follow`
sending nothing for its own follow; the `commit` hook; a person's press and
Tab as requests (§ 8); key events to the focused element.
Host tests: a new `tools/test_dom_focus.inc` with one case per row of § 1
that F1 covers (c01 to c13, c16, c17, c21, d01 to d06, d10) and a priming
count for § 2's cost; `test_yonder_document.inc`'s `document_focus_case`
flips to the synchronous answer; `test_yonder_frames_input.inc`'s
`fi_widgets` order cases (`:1241`) and `test_yonder_scripts_host.c`'s
`input_activation` and `input_ui_events` move to the four-event order.
Page: `tools/pages/focus-order.html` (each case's log on screen).

**F2, fixup and the state bits.** § 5 both times; § 6's bits, libgarb's
split and the dependency-gated restyle.
Host tests: c14, c15, a01 to a04, d07 to d09, e02 to e04; libgarb cases for
each pseudo-class and for the restyle marking nothing without a focus
rule; c20. Page: `tools/pages/focus-styles.html` (a ring on the focused
field, a highlighted container with `:focus-within`), judged by eye.

**F3, frames.** § 7: the cluster's focused document, the windows' `focus`
and `blur`, `contentWindow.focus()`, `hasFocus()`, the frame removed;
yonder's frame focus reading libdom's.
Host tests: k01 to k08 in `test_yonder_frames_input.inc` (fi_focus,
fi_going and fi_focus_rule change with it). Page:
`tools/pages/focus-frames.html` with a same-origin frame.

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
- **`autofocus`**, and the dialog and popover focusing steps.
- **A focus scroll in a nested scroll container or a frame's parent**
  (DEBTS's scroll-into-view row).
- **A caret in an editing host**: it takes focus and its key events, but
  no caret or typing.
- **`:hover` and `:active`**: the existing row narrows to them.
- **`visibilityState`** and the window's `focus` and `blur` on the GUI
  window's own focus (the `hasFocus()` row, narrowed to that).

Rows paid by the slices: `focus()` after the task (F1), `focusin` and
`focusout` never fired (F1), `:focus` and kin never matching (F2, narrowed
to `:hover`/`:active`), a frame's `window.focus()` doing nothing (F3).

## 12. Questions for Fable, each with my lean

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
