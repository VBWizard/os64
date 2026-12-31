# Window-modal dialogs and frame controls

**S.4.2a · Design for review** · [Tracker](SQLITE.md) · [Message box API](../../MESSAGE_BOX.md)

A prompt must stay above the window asking the question. Switching to a
different document or application must still work. Whether a window can
be maximized is a separate choice. A file picker benefits from more space
even when it blocks its parent. A short confirmation needs room for its
text and buttons.

This proposal covers the window manager, the GUI ABI and the libos64
message box in one PR. Existing file pickers keep their current behavior.
Quarry still owns decisions about shared documents and connections.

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

## Proposed behavior

| User action while a message box is open | Result |
|---|---|
| Click the parent, including its border, title bar or frame buttons | Bring the pair forward with focus on the prompt. Consume the gesture. |
| Drag the prompt by its title bar | Move the prompt independently. |
| Double-click the prompt title bar, press Ctrl+Alt+M or try to resize it | Keep the measured size. No maximize button or resize affordance. |
| Close the prompt, press Escape or use Alt+F4 | Request its configured cancel reply. The caller decides what happens next. |
| Minimize the prompt | Hide the pair together. Restore both with the prompt in front. |
| Pin or unpin the prompt | Change the pair's pin state together. Closing the prompt leaves the parent's chosen state intact. |
| Switch to another window, including a sibling | The other window works normally. Ordinary prompts have no global pin. |
| Select the parent in Alt+Tab or request its focus | Show one entry for the pair and return to the prompt. |

**Decisions for review.** Allow minimizing the pair from the prompt.
A parent click, even on Minimize, just recalls the prompt. Keep the parent
stationary during the decision. Retain a separate minimize restriction for
callers that need it. These are proposed defaults.

## Creation and sizing

* Add independent creation flags `OS64_GUI_WINDOW_NO_MAXIMIZE`,
  `OS64_GUI_WINDOW_NO_RESIZE` and `OS64_GUI_WINDOW_NO_MINIMIZE`. Publish them
  in state readback and check the ABI mirrors and masks. Unflagged windows
  retain their behavior. Reject maximized birth with NO_MAXIMIZE.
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
  Refuse full-screen entry on the prompt. Keep Ctrl+Alt+F available to
  leave a full-screen parent. Keep the parent's saved restore frame intact.
* At admission and again under the GUI lock after allocation, validate
  a live, focused, visible ordinary parent in the same task. Match the
  original window ID as well as the handle. Refuse invalid owners, popup
  or desktop parents, a second dialog, nesting, conflicting child popups,
  attention or switcher-excluded parents and incompatible creation modes
  (unfocused, primary, undecorated, popup or maximized birth). On focus
  loss return NOT_FOCUSED and unwind allocations. Busy relationships
  return BUSY. A failed open authorizes no action.
* Install the relationship before birth focus and first composition.
  Store stable window IDs, resolve them under the GUI lock and skip retiring
  windows. A bounded search of live windows can find the child without a
  second lifetime table. Derive pin state from the parent in the same
  critical section. An older kernel that refuses the decorated owner
  request must leave the application with an open error and no answer.

## Routing and lifetime

1. **Pointer.** Before raising, testing controls or starting a gesture on a
   blocked parent, activate the prompt and consume the press. Drain matching
   releases, including multiple buttons and a prompt closed mid-press.
   Do not replay the coordinates into the prompt. Suppress parent hover,
   pointer state and wheel input. Cancel existing parent grabs, frame
   captures and title bar double-click history at the transition. Preserve
   input-loss recovery and avoid stranded pressed keys or buttons.
2. **Focus and stacking.** Resolve activation to the live child on explicit
   focus, task switching, repeated launch and automatic focus succession.
   Raise parent then child under one lock, with no intermediate parent
   focus event. Keep the prompt above its parent through pin changes and
   full-screen band changes. Preserve the parent's full-screen membership
   while its prompt has focus. Refuse corner placement that would promote
   a member into the attention band or hide it from the switcher. Audit
   direct focus assignments as well as `wm_raise`.
3. **Switcher and visibility.** Use the parent's ID and the pair's most
   recent use for the switcher. Resolve again on selection, including a
   dialog created or destroyed during the hold. Hide and restore both
   atomically. If either forbids minimization, decline it for both. Recheck
   pin, minimize, full-screen and placement requests at the native boundary
   so a direct call cannot strand one member.
4. **Close.** Parent destruction returns BUSY until the prompt is gone.
   Clear stale close escalation on entry. Repeated Alt+F4 on the prompt
   must not terminate the parent task. Keep explicit task termination
   available separately. On successful child destruction,
   remove the link before choosing focus. Focus a live visible parent if
   the prompt owned focus. Otherwise preserve the current application's
   focus. On task exit, mark the family retiring before selecting a successor
   and tolerate either destruction order. Never associate a recycled handle
   with an earlier decision.
5. **Toolkit.** Keep the dispatcher gate for already queued parent commands
   and through a failed close. Continue paint, lifecycle and worker events.
   Discard old parent input without refocusing over an unrelated application.
   Copy the first reply and act once after close succeeds. Update
   `ui_message_box.h` and the guide with the new contract when it ships.

## Acceptance

- **Host and kernel tests.** Exercise independent flags, contradictory
  requests, frame layouts with and without buttons, both keyboard and
  mouse actions and ordinary window maximize/restore. Check ownership,
  competing opens, focus loss during allocation, handle reuse, failed
  destruction, task exit and focus succession. Run dialog, menu, pin,
  placement, sizing and decoration regressions.
- **QEMU.** Repeat the reproduction with instrumentation at the focus
  change and composition paths. A screenshot of the end state cannot
  exclude a one-frame flash. Assert no intervening parent focus or frame
  above the prompt and no new example, close, drag or accidental reply.
  Include a release over a reply button and a close while a press is held.
- **Desktop.** Test the fixture with alternate frame themes, large text
  and a long prompt near the screen edge. Switch away and back, pin and
  unpin, minimize and restore, close while another app is active, and try
  a maximized and a full-screen parent. Verify unrelated windows, menus
  and the file picker retain their behavior.
