# `:hover` and `:active`

How a page's hover and pressed styles follow the pointer. FOCUS.md is the
focus's half of the same machinery (the state bits, the cascade's state
gate); POINTER_EVENTS.md is the events a page hears. What a page asks here
is Selectors 4 § 9 (the user action pseudo-classes) and HTML § 4.16.3 (what
is "being activated" and "designated"); where those leave a choice, the
answer is Chrome 159's, captured from our own probe pages (kit
`frames-f3/click/reports`, `chrome-h1*`).

| Part | Where |
|---|---|
| The bits | libhtml `html.h` § ELEMENT STATE: `OS64_HTML_STATE_HOVER`, `OS64_HTML_STATE_ACTIVE` |
| A bit along a flat-tree chain, and the record of the nodes it is on | libdom `state_chain.c` (`DStateChain`, internal.h), shared with `:focus-within` |
| The two states from the pointer's samples | libdom `pointer.c` (`hover_to`, `active_to`, `d_pointer_fixup`) |
| A document no binding's pointer is told of | libdom `dom/pointer.h`, `os64_dom_pointer_bare_*` |
| The window: which way each document is written, a press in a frame | yonder `hover_input.inc` |
| What a rule reads, and the quirk | libgarb `select.c` (`kUserActions`, `links_alone`) |
| What a move restyles, and when it restyles nothing | libgarb `cascade.c` (`mark_state`, `garb_cascade_state_may_read`), libflow `pending.inc`, `reuse_snapshot.inc` |

## 1. What matches

- **`:hover`** matches the element the pointer events go to and every
  flat-tree ancestor of it, `html` included. In a shadow tree that is the
  inner element there and the host outside; for a slotted child, the child,
  its slot and the host.
- **A `<label>` on the chain brings its labelled control**, wherever that
  control is, without the control's own ancestors.
- **`:hover` follows the events' target**, so with a pointer captured
  (`setPointerCapture`) it stays at the capture's element while the pointer
  is over something else, until the release's `mouseup` has run, before its
  `lostpointercapture` and `click`; and it follows the element under a
  pointer that has not moved when the page moves beneath it, because the
  re-hit CLICK-2 makes once a display frame is a sample like any other.
- **`:active`** stands on the chain of what the first button pressed, any
  button, from before `pointerdown` until the last button is up, before
  `pointerup`. It stays there wherever the pointer is dragged.
  `preventDefault()` changes nothing of it, and a disabled button matches
  both.
- Both are written before the first event of the sample that moved them, so
  a `mouseover` listener finds its target matching and a `mouseout` listener
  finds its own no longer matching.
- **The pointer leaving the window** clears `:hover` at once, or once a
  press held at the time is over: until then the document pressed in matches
  at its root. The window losing the keyboard's focus changes nothing while
  no button is down, since the pointer has not moved; with one down it
  cancels the gesture (§ 2). (Chrome's answer to that one has no capture,
  DEBTS.md.)
- **Keys set neither.** Chrome's Space on a focused button sets `:active`
  there while it is down; DEBTS.md has the row.

**In a quirks document** a compound that says `:hover` or `:active` and
nothing beside it but `*` matches links alone (the Quirks Mode Standard § 3.1):
`:hover`, `.menu :hover` and `*:active` do, `p:hover`, `:hover:first-child`,
`:hover::before`, a nested `&:hover` and `:is(:hover)` do not
(`chrome-h1quirk-20261226-153350`). The compound then reads `href` too, so a
link made of a hovered `<a>` is restyled.

## 2. The records

Each document has two, one a bit (`DStateChain`): the nodes the bit was
written on, foot first, each held. Every transition clears what the RECORD
names, never what climbing the tree as it stands would find, since the tree
can change under a chain that stands.

| What happens | `:hover`'s record | `:active`'s record |
|---|---|---|
| no pointer: a binding's birth, the window left | empty | empty |
| the pointer over E | E's chain | unchanged |
| the first button down at E | E's chain | E's chain |
| held, the pointer over F | F's chain, or the capture's | unchanged |
| a second button down, or one of two up | follows the pointer | unchanged |
| the last button up | follows the pointer | empty |
| the gesture cancelled | follows the boundary the cancel sends | empty |
| a recorded node removed | moved to the nearest ancestor left, at the end of the script call that removed it, beside the focus's fixup; the host's own record, at the window's next pointer event | the same |
| a node the host removed (the parser) | the same, before the next sample's first event | the same |
| a recorded node adopted by another document | its bit cleared where it is now, by the record that holds it | the same |
| the flat tree changed under it (a slot removed, a shadow root attached) | recorded again at the next sample | stands as written until it moves |
| memory for the record refused | the old chain cleared, nothing written: no bit stands that no record names | the same |
| the binding closed | cleared, the nodes released | the same |

A chain is as long as the tree is deep, with a control more for a label on
it, so its cap is libhtml's depth limit; the record's two buffers double as they fill and are counted in the
binding's budget.

Bits that do not move are not written. A move on one element writes
nothing; a move to a sibling writes the two elements and leaves their
ancestors alone.

## 3. The window's documents

`hover_input.inc` decides, for each document of the tree on screen, which of
two ways writes its states.

- **By its binding**, from the samples the Modern Web's input sends it: the
  root while scripts run, and a frame that has a binding of its own.
- **By the host**, with a record for the document (`Page.pointer_bare`):
  scripts off or ended, the classic input, a frame no script has. The bits
  are the same, by the same code. The shown document's style is then brought
  up to date after the event, since it has no rendering step to do it, and a
  frame's in the frames' own steps later in the pass (`states_moved`).

A page a navigation leaves stays on screen until the next one is laid out.
Its bindings close when the reply starts to be parsed, and the host writes
what the pointer is over from there (`page_departs`), so a menu open on the
link followed does not shut.

A binding's first sample takes the host's record away, and with it every bit
it set, before writing its own, a press in progress included.

**Frames.** The document round a frame matches `:hover` at the frame's
element while the pointer is inside. A press in a frame matches `:active` at
the frame's element in each document round it as well; those hear no event of
it, so the host says so (`os64_dom_pointer_frame_press`). While the button is
held the frame keeps the pointer: dragged outside, the frame matches its root
element, and the documents round it stay as they were until the release,
which moves `:hover` to what the pointer is over (Chrome's waits for the
next move). A
frame removed or navigated while it is pressed takes its own record with it,
and the documents round it keep `:active` until the release, wherever that
comes.

**Frames of another origin are treated the same.** Chrome's are in another
process and its parent never learns of a pointer in one, so there the
`<iframe>` never matches, and a frame the pointer was dragged out of keeps
its states until the pointer returns. yonder has one process, and does what
HTML describes for every frame (IFRAME.md, "As built, F.10.1").

## 4. What a move costs

**Where no rule reads a bit that moved, nothing is styled or laid out.** The
state change is one the cascade does not read
(`garb_cascade_state_may_read`), so `flow_pending` answers NONE and the
shown tree is current at the new version as it stands.

**Where a rule reads it**, the cascade marks what that rule can turn
(FOCUS.md § 6): the element for a subject (`a:hover`), the reach of the
readers whose filters pass at the element for a bit left of a combinator
(`.menu:hover .item`), found by the element's id, classes and type
(DEBTS.md names what stays broad). The restyle is kept in the shown tree
when it only paints, and a layout copies whatever the move did not restyle:
the elements above the pointer are the page's largest boxes, and their
state is no reason to lay them out again (`reuse_snapshot.inc`).

**A document's log holds one entry for each element and set of bits moved**
since its last structural change, however often the pointer crosses it
(libhtml dom.c, MERGING), so a page that owes no layout for an hour of
pointer movement still has its history.

**In a frame** the same two answers hold, by the frames' own steps: where no
rule reads the bits the frame's tree is current as it stands
(`frame_advance`), and where one does the frame is laid out from the sheets
it has, its cascade updated. No restyle is kept in a frame's shown tree, so
a colour that turns costs the frame a layout (DEBTS.md).

**A hover rule on a property with a transition** starts one, and what that
costs is TRANSITIONS.md § 10's. On a page or a frame where the cost rule
(`MOTION_COST_MS`) has stopped what would move it, its layouts or its
ticks, the move's own layout shows the end value: a page too slow to fade
still shows what is hovered.

A quirks-mode page with a hover rule is laid out whole at each move that
turns it, as it is for any change (DEBTS.md).

**Reading it.** yonder's `d` writes a `pointer moves` line, for the time
since the last one: the events, how many moved a bit and the changes logged,
the elements marked, and how each was made current (restyled in place, with
nothing restyled, laid out), with the time from the event. It reads the
clock once an event and once more for each time the page is made current in
it, and not at all with the layout profile off. `tools/hovercost_host.sh` and
`/tests/hovercost` measure the cascade's part alone.

## 5. The tests

- `tools/test_dom_host.sh --hover`: the captures' rows, the records'
  lifecycle, each allocation refused.
- `YONDER_HOVER_ONLY=1 tools/test_yonder_scripts_host.sh`: the window, in
  each way a document is written, over a frame of each origin, and what the
  moves cost.
- `tools/test_garb_host.sh --updates`: what a moved bit marks, a move no
  rule reads, the quirk.
- `tools/test_libflow_host.sh --graft`: a hovered page's layout reused, the
  pending verdicts. `tools/test_html_dom_host.sh`: the log's merging.
- `YONDER_STOPPED_ONLY=1 tools/test_yonder_scripts_host.sh`: a hover, and a
  class's change, on a page or a frame the cost rule has stopped.
- `tools/pages/hover.html`, `slow-page.html` for a page too slow to
  animate, and `slow-load.html` for one slow only to load: by hand, their
  steps on the page.
