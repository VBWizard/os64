# The event names of transitions, and DOM's legacy types

The design state for the part of TRANSITIONS.md § 8 that needs no
transition to exist: DOM's legacy `webkit` event types, the eight handler
properties, `TransitionEvent`, and the CSS animation events made for a page
that listens only by a legacy name. When the transitions design lands this
file's sections are folded into its § 8 and the file goes.

Every "Chrome" below was captured in the kit's headless Chrome 159 on a
127.0.0.1 page, in real time: `~/os64-opus-kit/transitions/names/n1.html`
(cases n01 to n40, f01 to f06, fr01 to fr08) and `n2.html` (g01 to g05),
answers in `n1-chrome.json` and `n2-chrome.json` beside them; c15, c23, c24
and s16 are TRANSITIONS.md § 11's capture. Chrome agreed with DOM § 2.10's
inner invoke in every case.

## Where each part lives

| Part | Where |
|---|---|
| The eight new kinds, and the handler name a kind has | `libdom/event.c` (`kinds[]`, appended after the last kind), `internal.h` (`D_EVENT_*`) |
| The legacy pass | `libdom/event.c`: `invoke_target` over an inner pass that also says whether it found a listener of the event's type |
| A path node with no wrapper and a legacy handler attribute | `libdom/event.c` (`path_entry`) |
| What `os64_dom_listens` answers | `libdom/event.c` (`os64_dom_listens`, over an internal by-kind count) |
| The handler properties on window, Document's and Element's prototypes | `libdom/webanimation.c`'s install, beside the four `onanimation...` (Modern Web switch on, as they are) |
| `TransitionEvent` | `libdom/webanimation.c`, beside `AnimationEvent`; `createEvent`'s table in `event.c` |

## The kinds and their names

`transitionrun`, `transitionstart`, `transitionend`, `transitioncancel`,
`webkitAnimationStart`, `webkitAnimationEnd`, `webkitAnimationIteration` and
`webkitTransitionEnd` become event kinds: counted by `listen_counts`, with
a handler slot, a handler property and a content attribute, and a bit in
`os64_dom_handler_mask_t` (82 kinds of its 128). They are appended, so no
kind's number moves, and they are Modern Web kinds as the CSS animation
events are (`handler_on`).

**A kind's handler name is `on` and its type in ASCII lowercase**:
`onwebkitanimationend` hears `webkitAnimationEnd` (Chrome f01, n26, f05;
`onwebkitAnimationEnd` is no property, f01c). One helper makes the name, and
the property, the attribute lookup (for an SVG element too, whose names are
not folded) and a compiled attribute handler's function name all take it
from there; `"on" + type` is no longer spelled anywhere. Attribute names
already match a kind ignoring case (`handler_kind`).

**The legacy map** is kind to kind: `animationstart` → `webkitAnimationStart`,
`animationend` → `webkitAnimationEnd`, `animationiteration` →
`webkitAnimationIteration`, `transitionend` → `webkitTransitionEnd`. Nothing
else has one: `animationcancel`, `transitionrun`, `transitionstart` and
`transitioncancel` do not (n33 hears no `webkitAnimationCancel`).

## Who hears what

T is the event's target, A its parent; "std" is the standard type, "legacy"
its webkit name; a handler is an `on...` property. What runs is listed in
order as who: `event.type`, `eventPhase`. Every row is Chrome's answer.

| Chrome | Listening | What runs |
|---|---|---|
| n01 | T: std listener | T: animationend, 2 |
| n02 | T: legacy listener | T: webkitAnimationEnd, 2 |
| n03, n03b | T: both listeners, either order | T std only |
| n04 | T: std handler | handler: animationend, 2 |
| n05, c24 | T: legacy handler | handler: webkitAnimationEnd, 2 (a TransitionEvent for webkitTransitionEnd) |
| n06 | T: std handler, legacy listener | std handler only |
| n07, c23 | T: legacy handler, std listener (or std handler) | std only |
| n08, n08b | T: legacy handler and legacy listener | both, in list order (the handler's place is where it was first set) |
| n09 | A: legacy listener | A: webkitAnimationEnd, 3 |
| n10 | T: std; A: legacy | T: animationend, 2; A: webkitAnimationEnd, 3 (each object is asked alone) |
| n12 | A: legacy capture listener | A: webkitAnimationEnd, 1 |
| n11 | A: std capture listener, legacy bubble listener | A std (capturing) only: found in both of A's invokes |
| n13 | A: std bubble listener, legacy capture listener | A std (bubbling) only |
| n14 | T: std capture listener, legacy bubble listener | T std only (the target is invoked twice, found both times) |
| n15 | T: std `once` capture listener, legacy bubble listener | T std, then T legacy: the once listener is gone by the target's second invoke |
| n15b | T: std `once` capture listener, legacy capture listener | T std only (one invoke) |
| n16 | T: std `once` iteration listener, legacy listener; two iterations | first: std; second: legacy |
| n17 | T: std listener that removes A's std listener; A: std, legacy | T std, A legacy |
| n18 | T: std added and removed before; legacy | T legacy |
| n19 | A: legacy capture listener that adds an A std bubble listener; A legacy bubble listener | A legacy (1); A's new std (3); A's legacy bubble listener does not run |
| n20 | T: legacy listener that adds a T std listener; a second legacy listener | both legacy listeners; the new std one not in this dispatch |
| n21 | T: `onanimationend = 5` (reads null); legacy | T legacy |
| n22 | T: `onanimationend = {}`; legacy | nothing: an object is a handler |
| n23 | T: std handler set, then null; legacy | T legacy |
| n24 | T: std content attribute; legacy | the attribute's handler only |
| n25 | T: std content attribute that does not compile; legacy | nothing: a handler that failed to compile is still a handler |
| n26 | T: legacy content attribute | handler: webkitAnimationEnd, 2 |
| n27 | T: `webkitanimationend`, `WebkitAnimationEnd`, `webkitAnimationEnd` | only the exact name |
| n28 | T: legacy; a script dispatches `new AnimationEvent('animationend')` | nothing: only a trusted event is offered again |
| n28b | T: legacy and std; a script dispatches `new Event('webkitAnimationEnd')` | T legacy (its own type), not the std one |
| n30 | T: legacy listener that stops propagation; A: legacy | T only |
| n31 | the document and the window: legacy listeners; the window: legacy handler | document (3), window listener (3), window handler (3) |
| c15 | T: std; the document: std and legacy | T, the document's std |
| n34 | T: `transitionrun` and `webkitTransitionEnd` listeners | transitionrun, then webkitTransitionEnd: another standard type does not count |
| n35 | A: std `transitionend` capture listener, `webkitTransitionEnd` listener | A std only |
| n36, n38 | T: the three legacy animation names; a legacy `once` | start, iteration, end, each by its legacy name; once is once |
| n29 | inside a legacy listener | `type` webkitAnimationEnd, an AnimationEvent, trusted, target and currentTarget T; after the dispatch `type` is animationend again |

## What "found" counts

At each object the dispatch invokes (the target twice, capturing then
bubbling, as DOM does), the inner pass walks the records up to the cut
taken when that invoke began and finds a record that is not removed and
whose type is the event's type. **The capture flag does not matter** (n11,
n13, n14). A listener counts; a handler slot counts unless it is empty:
`D_SLOT_FUNCTION` (any object, n22), `D_SLOT_UNCOMPILED` and `D_SLOT_ERROR`
(n25), each slot brought up to date with its attribute first. When nothing
is found, the event is trusted, its kind has a legacy twin and propagation
has not stopped, the event's `type` becomes the legacy name (the event's
own string kept aside, a pointer swap, put back however the pass ends) and
the pass runs again at the same object, phase and cut.

| What happens | Its effect on found |
|---|---|
| Removed before the invoke began (n18), or by a listener before this object's invoke (n17) | Not found: a removed record never counts |
| A `once` listener that ran at the target's capturing invoke (n15) | Not found at the bubbling invoke: it was removed when it ran |
| A `once` listener at this invoke | Found: it is not removed until it runs, so the legacy pass does not run |
| Added by a listener before this object's invoke began (n19's later invoke) | Found, and it runs: it is inside this invoke's cut |
| Added during this invoke (n20) | Beyond the cut: neither found nor run, at this invoke |
| A handler set to a non-object (n21) or null (n23) | Its slot is empty: not found |

The swap is sound because nothing writes `DEvent.type` during a dispatch:
`initEvent` and `initCustomEvent` do nothing while the event is
dispatching, and the code slice checks every writer.

**A path node with no wrapper** gets one when it has the event's handler
attribute or, for a trusted event, its legacy twin's: a parent's
`onwebkitanimationend` attribute must be heard (`path_entry`, both at path
building and at a node looked at again).

## What `os64_dom_listens` answers

| Asked for | True when, anywhere in the cluster |
|---|---|
| `animationstart`, `animationend`, `animationiteration`, `transitionend` | a listener or a handler for it **or for its legacy twin**, or either's content attribute in a tree (lean, Q1) |
| `animationcancel`, `transitionrun`, `transitionstart`, `transitioncancel` | a listener, a handler or a content attribute for it |
| A legacy name | a listener, a handler or a content attribute for it |
| A type that is no kind | true, as today |

So the answer is "could anything hear a trusted event of this type", which
is what every caller asks: the host's input dispatch gates, and
`css_listening`, which keeps asking for its four standard types and so
makes the CSS animation events for a page listening only by a legacy name.
TRANSITIONS.md § 8's transition twin asks for its four. The count is read
by kind index (`listen_counts`, the attribute mask), no string compared.

## TransitionEvent

`new TransitionEvent(type, {propertyName, elapsedTime, pseudoElement})`,
inheriting Event's interface; `length` 1; a required type (TypeError with
none), and called without `new` a TypeError (f02, f02c, f02f). Defaults `""`,
0, `""` (s16, f02); members converted as Web IDL does: `propertyName: 5` is
`"5"`, `elapsedTime: '2.5'` is 2.5, `pseudoElement: null` is `"null"`
(f02b), a non-finite `elapsedTime` a TypeError (f02d, f02e), a null init the
defaults (f02g). Chrome keeps the three as getters on the prototype
(enumerable, configurable, no setter, a getter on another event a TypeError;
f02, f02h, g04), and so does its `AnimationEvent`, where yonder's
`AnimationEvent` defines them on each event (Q2). The interface is a
non-enumerable, writable, configurable property of the window (g05).
`document.createEvent('TransitionEvent')` makes one, any case, its members
the defaults; Chrome refuses `AnimationEvent` and both `WebKit...Event`
names (f04, g03) (Q3). Chrome 159's `pseudoTarget` and `animation` members
(null by default, g01, g02) are not built (Q4).

## The handler properties

The eight, with the four `onanimation...`, on the window as its own
accessors (enumerable, configurable, getter named `get onwebkittransitionend`,
f01b), on Document's prototype, and for elements on Element's prototype as
every yonder handler is, where Chrome has them on HTMLElement's and
SVGElement's and not Element's (f01; Q5). Each reads null until set. The
body's are its own, not the window's (f06): none of these is a
window-reflecting handler.

## Frames

| Chrome | What | yonder |
|---|---|---|
| fr01 | The handler properties exist on a frame's window (own), Document's prototype and elements, as on the top document's | Each realm's install makes its own, as the `onanimation...` four are |
| fr02, fr03 | A legacy listener or handler on a frame's element hears the frame's event | The frame's member dispatches at its own nodes; the pass is the same |
| fr03b, fr03c | ...with a function from the parent's realm too | The listener's realm decides nothing about found or the pass |
| fr04 | The frame's document and window hear it by the legacy name; the parent's `iframe` element, document and window hear nothing of it, by either name (n31's listeners report any frame event) | A frame's path ends at its own window |
| fr05, fr06 | A frame's trusted event is an instance of the frame's `AnimationEvent`, `TransitionEvent` and `Event`, not the parent's | Events are made in the member's realm with its prototypes |
| fr07 | `TransitionEvent` exists in the frame's realm, a different object from the parent's; an event made in one realm is an instance only of its own realm's | Each realm installs its own interface |

## What it costs

A page that listens for none of these names: no CSS animation event is
made, as today (`css_listening` reads the same counts, by index, which is
cheaper than its four lookups by name). Every dispatch at every object
pays one test of its kind against the legacy map. Found is kept only for
the four types with a twin, riding the walk the invoke already makes, where
a slot of the event's type that does not run at this invoke is brought up
to date (an attribute lookup) to be counted; a second walk happens only for a trusted
event of the four types at an object where nothing heard it and something
is listed, and a wrapperless path node pays a second attribute lookup only
for those four types. A realm's install makes 24 accessors more. Kind
lookups by name (`d_event_kind`) compare at most eight strings more.

## Proof

- DOM host cases (`tools/test_dom_transition_names.inc`, the shape of
  `test_dom_webanimation.inc`): every row of the table above for the CSS
  animation events, made trusted through a fake `os64_dom_set_css_animations`
  provider and `os64_dom_web_animations_update`; `transitionend` →
  `webkitTransitionEnd` through a trusted plain event (`os64_dom_dispatch`,
  `OS64_DOM_EVENT_PLAIN`), since no transition record exists yet;
  `os64_dom_listens` for each name; the properties' places and names; an
  SVG element's legacy attribute; `TransitionEvent`'s members and refusals.
- The frames door suite (`tools/test_dom_frames_door.c`): fr01 to fr07, a
  child's provider giving the child's document a CSS animation.
- motion.html in yonder in QEMU: every `animation...` line and the `name`
  lines agree with Chrome's but for the times.
- Mutants written with the code (the capture flag counted, a removed record
  counted, the cut ignored, an empty or errored slot miscounted, the trusted
  gate, each map entry, the twin in `os64_dom_listens`, the lowercase name,
  `path_entry`'s legacy attribute, the type put back), run on the
  architect's word.

## Questions

- **Q1.** `os64_dom_listens` folds the legacy twin into its standard type's
  answer, so every gate (the host's input dispatch, `css_listening`, the
  transition twin) is right with no caller changed. The other way is an
  exact answer and each caller asking for both names. Lean: fold it.
- **Q2.** `TransitionEvent`'s members as prototype getters, as Chrome's,
  over the event's record (a flag and three values in `DEvent`, set by
  webanimation.c through one event.c call), and `AnimationEvent` moved to
  the same in this slice, so two sibling interfaces have one shape. The
  other way is `TransitionEvent` made as `AnimationEvent` is today, own data
  properties, and a DEBTS row for both. Lean: getters, both, now.
- **Q3.** `createEvent('TransitionEvent')` as Chrome makes it, which DOM's
  table does not list. Lean: yes, Chrome's table.
- **Q4.** `pseudoTarget` and `animation` (Chrome 159, on both interfaces):
  a DEBTS row, not this slice. Lean: book it.
- **Q5.** Element handlers stay on Element's prototype, as all of yonder's
  are; moving every handler to HTMLElement's, SVGElement's and
  MathMLElement's prototypes is its own change. Lean: a DEBTS row if there
  is none.
