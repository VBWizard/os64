# Message boxes

Use a message box when a window needs a decision before it can continue.
Run `/tests/msgbox` on a graphical boot to try the four examples. The
fixture displays the reply and does no SQL or file operations.

![Save script question with Save, Don't Save and Cancel buttons](message-box.png)

## Choose the actions

Include `os64/ui_message_box.h`. Choose the buttons that describe the
decision. A custom set has one to three captions and an explicit cancel
reply. Its replies follow the order of the captions, independent of spelling.

```c
os64_ui_message_box_t *box = NULL;
os64_ui_message_options_t options = {
    .title = "Open transaction",
    .message = "There is an open transaction in fruit.db.",
    .detail = "Commit your changes or roll them back before closing the database.",
    .icon = OS64_UI_MESSAGE_WARNING,
    .buttons = OS64_UI_MESSAGE_CUSTOM,
    .labels = {"Commit", "Roll Back", "Cancel"},
    .cancel = OS64_UI_REPLY_THIRD
};
```

| Button set | Replies in display order | Default cancellation |
|---|---|---|
| OK | OK | OK |
| OK_CANCEL | OK, CANCEL | CANCEL |
| YES_NO | YES, NO | NO |
| YES_NO_CANCEL | YES, NO, CANCEL | CANCEL |
| RETRY_CANCEL | RETRY, CANCEL | CANCEL |
| CUSTOM | FIRST, SECOND, THIRD as supplied | Required |

Use the prefix `OS64_UI_MESSAGE_` for sets and `OS64_UI_REPLY_` for
replies. Set `initial` to focus a particular reply. Otherwise cancellation
has focus. Tab and Shift+Tab cycle through buttons. Enter or Space activates
the focused button on release. Escape and the window close command select
`cancel`. Choose a harmless cancel action. For example, use a three-way
save prompt when the user must be able to return to the document.

The icon choices are PLAIN, INFO, QUESTION, WARNING and ERROR. Use the
same message prefix. The control copies the text at open. Supply single-line
Western UTF-8 strings. The title limit is 31 bytes, each caption 63 bytes,
and the message and optional detail 512 bytes each. The two paragraphs wrap
within a shared 32-line limit. A long path may wrap between text clusters.
If wrapping or wide buttons enlarge the box at open, the window manager
shifts the frame as needed to keep the buttons on screen. The control
refuses content it cannot fit. A font change that does not fit keeps the
previous layout.

## Integrate with the event loop

1. Register the parent with the UI dispatcher. Queue the decision in your
   event handler. Between turns, after closing menus and waiting for
   `os64_ui_dispatcher_can_create`, call
   `os64_ui_message_box_open(&box, &dispatcher, parent, &options)`.
   Initialize the slot to NULL. A busy slot keeps its current box.
2. On success, run normal dispatcher turns. Read
   `os64_ui_message_box_result(box)` after each turn. Leave the box open
   while the reply is `OS64_UI_REPLY_PENDING`. The first reply sticks.
3. Copy the reply, then call `os64_ui_message_box_close(&box)` between
   turns. On BUSY run a nonblocking dispatcher turn and retry. Input
   queued for the parent may still need to drain. If native destruction
   fails, retain the box and dispatcher for another close attempt.
4. On successful close the slot is NULL. Act on the copied reply once.
   Check that the operation still applies to the same document or connection
   if background work could have changed it. A failed open authorizes no
   action. If an open into an empty slot failed and left a box, close it.

The dispatcher discards queued parent input, close and settings commands
before menus or shortcuts can act on them. A repeat launch activates the
pair. Repaints, resize notifications, worker events and appearance changes
continue. Keep related background commands from bypassing the decision.
Close the box before destroying its parent. Nested boxes on the same
parent or on a box are refused.

## Window behavior

The window manager keeps the prompt above its parent. Clicking the parent,
including its frame buttons, brings the question forward and consumes the
click. Other windows remain usable. Alt+Tab lists the pair once. Minimize
and restore act on both windows. Pinning or unpinning the prompt changes
the parent's pin and that choice persists after the reply.

Drag the prompt by its title bar. The box sizes itself to its content and
has no maximize or interactive resize controls. Ctrl+Alt+F can take the
parent out of full screen. Close the question before entering full screen.

Press Alt+F4 once to cancel. Holding F4 counts as one press. A second
distinct press within five seconds while the same prompt still has focus
and the first request is unread can terminate the **whole application**.
A busy application may also be slow to read a request. Give it time if
you have unsaved work.

## Verify

Run `python3 tools/test_file_dialog_host.py` for real-font layout, results,
parent and sibling routing, queued input, cancellation and cleanup failures.
Run `python3 tools/test_ui_action_host.py --menu` for menu and dispatcher
regressions. For a desktop check, open Transaction, try clicking Exit on
the parent, then press Enter. The fixture should report Cancel. Open
Save script and press Tab then Enter. Expect Don't Save.

Run `/tests/msgbox --stall` afresh for each recovery test. It pauses
event polling for 30 seconds starting when the first question opens.
Keep that question focused.

- **Normal recovery.** Press Alt+F4 once during the pause. When polling
  resumes, the queued request cancels the question and the parent stays
  open. Two presses more than five seconds apart during the pause have
  the same result. The later press starts a fresh five-second interval.
- **Forced exit.** During the pause, press Alt+F4 twice within five
  seconds, releasing F4 between presses. The whole fixture should exit.

After the pause the fixture handles input normally. If the question has
already closed, another Alt+F4 targets the parent.
