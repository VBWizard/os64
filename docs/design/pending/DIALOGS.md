# Window-modal dialogs and frame controls

**S.4.2a · Implementation in #1103** · [Tracker](SQLITE.md) · [Message box API](../../MESSAGE_BOX.md)

A prompt must stay above the window asking the question. Switching to a
different document or application must still work. Whether a window can
be maximized is a separate choice. A file picker benefits from more space
even when it blocks its parent. A short confirmation needs room for its
text and buttons.

This slice covers the window manager, the GUI ABI and the libos64
message box in one PR. The [file picker](#file-picker-follow-up) has a
separate migration. Quarry still owns decisions about shared documents
and connections.

## Reproduction on #1102

In `/tests/msgbox`, open Transaction. Click the examples window's title
bar. It covers the question. Click Exit in the examples window. The same
question reappears and Exit has no effect. With the question in front,
a click on the parent's content can briefly show the parent above it.

In `kernel/src/gui/compositor.c`, button down raises the hit window before
deciding who handles the press. A title bar press stays in the compositor.
A content press reaches `userland/libos64/ui_dispatcher.c`, which discards
the event and requests focus for the child. By then the parent may have
been painted in front. A focus callback in the toolkit would still arrive
too late. Both paths need the same decision before the first raise.

## Behavior

| User action while a message box is open | Result |
|---|---|
| Click the parent, including its border, title bar or frame buttons | Bring the pair forward with focus on the prompt. Consume the gesture. |
| Drag the prompt by its title bar | Move the prompt independently. |
| Double-click the prompt title bar, press Ctrl+Alt+M or try to resize it | Keep the measured size. No maximize button or resize affordance. |
| Close the prompt, press Escape or press Alt+F4 once | Request its configured cancel reply. See [stalled prompts](#stalled-prompts) for a second press. |
| Minimize the prompt | Hide the pair together. Restore both with the prompt in front. |
| Pin or unpin the prompt | Change the parent's pin. The last choice survives closing the prompt. |
| Switch to another window, including a sibling | The other window works normally. Ordinary prompts have no global pin. |
| Select the parent in Alt+Tab or request its focus | Show one entry for the pair and return to the prompt. |
| Press Ctrl+Alt+F | Leave full screen if the parent is already there. Decline entry while the question is open. |

The parent stays stationary during the decision. Leaving full screen
deliberately restores its saved geometry. Clicking the parent's Minimize
control recalls the question. Minimizing from the prompt hides both windows.

## Creation and sizing

* Add independent creation flags `OS64_GUI_WINDOW_NO_MAXIMIZE` and
  `OS64_GUI_WINDOW_NO_RESIZE`. Publish both in state readback and check
  the ABI mirrors and masks. Unflagged windows retain their behavior.
  Reject maximized birth with NO_MAXIMIZE. Defer a minimize restriction
  until there is a caller for it.
* Use the same filtered frame definition for painting, layout, minimum
  frame width and hit testing, including after switching a Frame Studio
  theme. Enforce restrictions at the action and gesture paths too. Check
  double-click, chords and captured actions on release. NO_RESIZE blocks
  interactive sizing. The owner can still request measured content sizes,
  set minimums and accommodate font or decoration changes. This preserves
  the fitted growth in #1102.
* Add an explicit `OS64_GUI_CREATE_MODAL` discriminator with the existing
  owner handle field. A modal window is decorated and may be moved. Keep
  its owner ID distinct from `popup_owner_id`. Existing menus retain their
  focus and dismissal rules. Validate the handle range before packing it.
  A message box requests modal ownership, NO_MAXIMIZE and NO_RESIZE.
  The parent supplies the pin state. Reject an independent pin at birth.
  Drop the toolkit's creation-time copy of the parent's PINNED flag.
* Under the GUI lock check the parent handle belongs to the caller and
  record the stable window ID. After off-lock allocation, resolve the
  handle again and revalidate owner, ID, lifetime and eligibility before
  publication. Reject desktop, popup, attention and switcher-excluded
  parents and incompatible child modes (unfocused, primary, undecorated,
  popup or maximized birth). A competing child, active owned popup or
  nested request returns BUSY. Keep nesting as an admission rule. Store
  one immutable `modal_owner_id` on the child. Resolve IDs against live
  same-task windows and skip retiring members. A bounded walk of the
  live list finds the child. Do not carry a parent pointer across unlock.
* Install the link before birth focus or composition. Sample the parent's
  **current** state in that lock hold, including changes during allocation.
  A change of focus affects placement and still permits a modal open.
  Keep the existing focus checks on menu creation. If creation fails,
  unwind allocations. An old kernel refuses a decorated owner request.
  Propagate the failure without opening an unowned question or inferring
  consent.

| Parent at publication | Placement and focus |
|---|---|
| Focused | Insert directly above the parent in its band, then focus the child. |
| Visible but unfocused | Insert directly above the parent, beneath windows already above it. Leave focus and recency unchanged. |
| Minimized | Insert hidden with the parent. First restore shows both and focuses the child. |
| Gone, retiring or handle reused | Refuse without changing focus, stacking or the replacement window. |

The background cases bypass both the normal top-of-band insertion and
the ordinary birth fallback that takes focus when no window has it. A
worker can report a failed save while another application stays active.

## Which window owns each operation?

The **focus root** is the document window reached by following popup and
modal owner IDs. The **input target** for a blocked document is its prompt.
Keep menu-specific checks on the popup link. A menu opened by a prompt can
still be dismissed back to that prompt. The table maps the readers in
`kernel/src/gui` to the ownership rules.

| Reader | Follow the modal link? |
|---|---|
| `window.c` · `wm_focus_root` | Yes. Follow either owner kind with the same task and lifetime checks. |
| `damage_focus_chain` | Yes. Damage both frames when focus changes. |
| `front_for` | Yes. A focused prompt retains the full-screen parent's front band above pinned windows. |
| `focus_window` calling `front_set` | Yes for the anchor. Redirect a blocked focus candidate to its child before emitting focus events. |
| `front_set` membership walk | Yes. Move both members together and preserve their relative order. |
| `wm_create` link storage | Store the appropriate link before insertion. Keep the popup latch separate from modal ownership. |
| `wm_create` initial front membership | Yes. Recognize either owner kind at birth, before linking. |
| `wm_destroy` focus succession | Yes. Prefer the immediate live visible owner if the departing child held focus. |
| `wm_set_full_screen` eligibility | Check the root and refuse entry for either member while blocked. Allow exit on the parent. |
| `wm_set_full_screen` band refresh | Yes. Recompute both members on exit, including the pinned case. |
| Frame painting in `window.c` | Follow popup links for the active title. Stop at the prompt so the blocked parent looks inactive. |
| `gui_client.c` · `gui_window_destroy` | Check both child kinds. Return BUSY while a child lives. |
| Corner placement and attention check | Yes for full-screen ownership. Refuse changes that would split the pair or remove its switcher entry. |
| `compositor.c` · placement completion | No. A dragged dialog has its own placement. Keep the menu exclusion. |
| Alt+Tab first step | Yes. Compare the root with the first switcher entry so one press leaves the pair. |
| Alt+F4 escalation test | No. Apply the prompt's unread-request rule to the focused dialog. Menus stay exempt. |
| Alt+F4 arming | No. Track the prompt's request independently. A menu never arms its owner. |
| Ctrl+Alt+F | Yes. Resolve to the parent for exit. No entry via the chord or client call. |

## Activation, stacking and visibility

* Separate restacking from focus. On activation, restore the pair if
  needed and relink parent then child under one lock. Emit focus for
  the child without a transient parent focus or an intervening paint.
  Reject parent move, maximize and resize gestures during the decision.
  Use the same target for direct focus, switcher selection and automatic
  succession, including loss of another window.
* Use one switcher entry under the parent's ID. Account for the child's
  actual focus in the parent's recency. A background birth leaves the
  order alone. Resolve the selection again on Alt release in case the
  question opened or closed during the hold.
* Hide both members before choosing a focus successor. Restore both
  before focusing the prompt. The parent owns the pin bit. Either member's
  pin request updates that bit and relinks the pair in order. Derive the
  prompt's band from the parent, including the full-screen override.
  Use the effective pin for both state queries, frame painters, toggles
  and chord reporting. Damage both frames and notify both clients of a
  change. Closing the prompt needs no pin restoration.

## Pointer input and the dispatcher

In the compositor, test for a blocked parent before raising, hit testing
controls or starting a gesture. Activate the prompt and consume the press.
Drain matching releases even with several buttons down or a prompt closed
mid-press. Do not replay coordinates into the prompt. Cancel parent grabs,
frame captures and title bar double-click history on entry. Preserve
input-loss recovery. Ignore parent wheel and motion events.

In `pointer_state_locked`, treat a blocked hit as no target. A hovered
parent gets its final `POINTER_STATE` with `inside = 0`. Suppress further
enters until unblocked. Reconcile again on close even for a stationary
pointer. Apply the same exclusion to decoration hover. Keep
`os64_ui_cancel_gestures` at open to clear widget hover immediately.

Retain the dispatcher gate through a refused close and until queued parent
commands have drained. Handle parent events before menus and shortcuts.

| Parent event | Action while blocked |
|---|---|
| Key, button, motion, wheel, pointer inside, close, settings | Discard without any focus call. Stale input must not reclaim focus. |
| Pointer leave | Clear widget hover without invoking a command. |
| ACTIVATE | Request focus on the parent once. The kernel restores and activates the pair. A repeat launch is an explicit request. |
| Paint, resize, appearance, input loss, focus, worker and other lifecycle events | Continue normal dispatch. |

Callers copy the first reply and act once after successful close. See the
[message box guide](../../MESSAGE_BOX.md) for the dispatcher contract.

## Stalled prompts

Keep the desktop recovery gesture. A second **distinct** Alt+F4 press
within `GUI_CLOSE_ESCALATE_TICKS` (five seconds) can request task-wide
SIGTERM if the first keyboard close is still unread on that same focused
prompt. Reading the request disarms escalation even if the prompt stays
open. A new press then requests cancellation again. Unread means the
client has not dequeued the request. A busy client can also be slow to
read, so a timeout alone never triggers termination.

* Arm on an Alt+F4 press, require an intervening F4 release, and consume
  typematic repeats. Disarm on dequeue, focus loss, input loss, VT change,
  expiry or destruction. Clear stale parent escalation on modal entry.
  Neither Escape nor the title bar close button arms escalation. Preserve
  ordinary window and menu behavior. Track F4 through release even
  when Alt comes up first. A held F4 must not start a new close on the
  parent when the child disappears.
* Track the pending keyboard close under the GUI lock. Give it a coalesced
  slot on the prompt so a full input ring cannot lose the request. Include
  it in the pending and waiter wake paths. Preserve ordering against ring
  input by counting the older records at admission and reducing that count
  on removal, eviction or loss compaction of those records. Deliver the
  close on the next ring turn once the count reaches zero. A retry without
  an active timer restarts the interval on the pending close. A poll or
  wait that removes it clears the slot and timer together. A readiness
  check consumes neither.
* Decide escalation under the lock and deliver SIGTERM after unlocking,
  as for ordinary windows. The gesture targets the task and can end other
  documents in that task. A program that reads events but declines to
  close remains terminable from a terminal.

## Destruction

Mark the departing child retiring before resolving the parent's next
input target. Return focus to a visible live parent if the prompt held it.
Otherwise preserve the current application's focus. On a task sweep mark
the family retiring before succession and tolerate either destruction
order. Never reattach a recycled handle to a previous question.

## File picker follow-up

A parent title bar can still bring the parent above its file picker.
`ui_file_dialog.c` registers an ordinary window. Quarry filters parent
events in its own `app.picking` path. The [GUI debt ledger](../../../DEBTS.md#gui-all-graphicsmd-future-work)
tracks migration after S.4.2a, including a picker asking a nested question
while keeping its own resize and maximize controls.

## Acceptance

- **Host and kernel tests.** Exercise independent flags, contradictory
  requests, frame layouts with and without buttons, both keyboard and
  mouse actions and ordinary window maximize/restore. Check ownership,
  competing opens, handle reuse, failed destruction, task exit and focus
  succession. Run dialog, menu, pin, placement, sizing, event queue and
  decoration regressions.
- **Background requests.** Change focus or minimize during allocation.
  Check that the new prompt waits above its parent or hidden with it.
  The foreground app retains focus and switcher order. Queued keys and
  clicks leave it there. Launch the primary again and verify ACTIVATE
  restores both windows and focuses the question.
- **Switching and full screen.** One Alt+Tab from the pair must land on
  the previous program. Open a prompt over a full-screen parent with a
  pinned window behind it. That window stays underneath. Exit full screen
  with Ctrl+Alt+F, attempt reentry, then close and verify normal entry.
- **Close recovery.** Use a disposable task that stops polling after open.
  Two distinct Alt+F4 presses within five seconds terminate that task.
  In a second run consume the first close and keep the prompt open. The
  next press requests close again. Test a held key, expired interval,
  focus loss, full queue, loss compaction, poll, wait and readiness checks.
  Verify earlier input retains its place ahead of the close.
- **QEMU.** Repeat the reproduction with instrumentation at the focus
  change and composition paths. A screenshot of the end state cannot
  exclude a one-frame flash. Assert no intervening parent focus or frame
  above the prompt and no new example, close, drag or accidental reply.
  Include a release over a reply button and a close while a press is held.
  Open from the keyboard over a hovered parent button. Check the leave
  and restored hover on close without moving the pointer.
- **Desktop.** Test the fixture with alternate frame themes, large text
  and a long prompt near the screen edge. Switch away and back, pin and
  unpin from the prompt and through the parent API, then confirm the
  last choice persists after close. Minimize and restore, close while
  another app is active and try a maximized parent. Verify unrelated
  windows, menus and the file picker retain their behavior.

## Verification in #1103

The `window_modal` late kernel test exercises admission, background and
minimized parents, focus, switcher membership, pin ownership and teardown.
The host suites cover queue ordering across ring wrap, close recovery,
dispatcher routing, frame filtering, placement and sizing.

During a QEMU run, temporary focus and composition checks observed no
blocked parent taking focus or covering its prompt across 130 composition
checks. Holding Alt+F4 canceled the prompt and left the examples window
open. Two separate presses ended `/tests/msgbox --stall`. A separate
desktop run exercised the full-screen override with a pinned clock.
A temporary primary-window fixture placed a sibling in front, then
requested a duplicate primary. Creation returned BUSY, the original
pair came forward and Enter canceled the question.

On the P5, the controls and message followed frame and appearance
changes, including a large font. Parent clicks produced no visible flash.
The prompt moved and resisted interactive resize. Minimization hid the
pair, and the prompt reflected and changed the parent's pin. With the
fixture responding, separate close requests dismissed the prompt and
then the parent.

In QEMU with the same binaries, Alt+F4 presses roughly eight seconds
apart during the 30-second stall left both windows visible until polling
resumed. The question then reported Cancel. A later Alt+F4 closed the
parent with exit code 0. On a fresh launch, presses roughly two seconds
apart during the stall produced SIGTERM and removed both windows.
