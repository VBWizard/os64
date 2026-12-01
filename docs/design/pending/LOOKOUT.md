# Lookout

Desktop design proposal · December 2026

Lookout puts the time, network links, output volume and serious system errors in one small instrument in the upper-right corner. On an ordinary day you glance at the clock. On the day a filesystem stops accepting writes, you can see that something happened while the application you were using still has the keyboard.

![The quiet corner has a tower, Ethernet, Wi-Fi, speaker and clock. The open panel shows a red tower and one critical storage event with an Acknowledge button, followed by volume, mute and link controls.](lookout/audio-alert-study.png)

*Enlarged concept study. Both views show the same desktop corner. The volume and network readings are illustrative.*

The native guest panel below shows a retained ext2 error. The event occurred during mount, before Lookout started. Acknowledgement quiets the lantern while the separate read-only line follows the current mount state.

![Lookout in Os64 showing an unacknowledged storage event, the affected mount, volume controls and the Ethernet link.](lookout/guest-storage-alert.png)

## Appearance

Use the two studies as visual references for the tower silhouette, line icons, thin inset separators, full-height slots, steady clock digits and right-aligned panel. Use the current Appearance Workshop theme for their rendering. The compact strip, open panel and Arrange preview share the same drawing and measurement code. Theme padding, control radius and the Interface font size determine how much room the composition needs.

Use libui's panel background and border for surfaces, label foreground for clock digits and icon strokes, separator color for dividers and focus ring for keyboard focus. Use standard libui controls for the settings, volume slider and action buttons. Let the installed window decoration draw the editor's frame. For the critical lantern, propose a shared theme color with a red default for existing themes. The current libui palette has no critical-alert color. Keep the exclamation mark and count readable in the theme's foreground even when the alert hue is hard to distinguish.

Follow the Workshop **Interface** font family and size for the clock, panel and Arrange controls. Standard controls draw from their libui context. Lookout must enroll its windows in font updates, dispatch appearance changes, and use the current theme when painting custom icons and surfaces. On a live font change, remeasure the digit slots and panel and keep the corner anchored. Use gclock's clock measurement and the libui settings dialog's font handling as precedents.

For visual acceptance, compare guest screenshots with the studies under a similar dark theme. With Arrange open and a layout edit pending, apply a light theme and a larger Interface font. Check the live corner, panel and preview for legible text and focus, aligned separators, steady clock width and an intact edit. Check the critical badge in both themes.

## Application boundary

Lookout runs as a standalone userland application, `/bin/lookout`. The desktop shell can launch it through the existing `start = /bin/lookout` entry in `gui.conf`. This follows the same process boundary as grootmenu, which receives the wallpaper click coordinates at launch. Lookout can also start from a shell in a graphical session and obtain its own screen dimensions through `os64_gui_screen_info`. Launch and normal child reaping are the desktop shell's entire role. Lookout owns its windows, modules and settings and reads status directly from the relevant system interfaces.

The window manager stacks a focused fullscreen window above pinned windows. That already lets the quiet corner disappear behind a game. Showing the critical tower above that game while preserving its focus and pointer capture requires window-manager support for a compact alert overlay. Lookout supplies the alert content and handles acknowledgement. The window manager owns its placement in the stacking order and input routing. Starting a second copy from the desktop menu should activate the existing Lookout panel so there is one tower and one reminder timer. The window manager currently omits desktop and popup windows from the Alt+Tab list. Give ordinary GUI clients a switcher preference independent of focusability and stacking so Lookout can follow its saved setting.

## A minute at the desktop

- **Quiet.** A small lookout tower, an Ethernet jack, a Wi-Fi glyph, a speaker and the time share one titlebar-free surface. Use the desktop's Interface face and colors. Size the strip to its enabled modules and font, with steady-width clock digits and room for the alert marker. In fullscreen the quiet corner yields the screen.
- **A mount goes read-only.** The lantern at the top of the tower turns steady red and gains an exclamation mark and pending count. Use the upper-right corner for the raised alert and restore the user’s strip position when they open it. Over a fullscreen game, or when the configured strip exceeds the attention band’s size limit, show just the compact tower. If the Interface face cannot fit the bounded badge, draw its count with the embedded 8×16 face. Leave the keyboard, focus and pointer capture with the game. A disconnected cable or unused radio is ordinary status.
- **Opening Lookout.** Click the corner or activate Lookout from the desktop menu with the keyboard. Ctrl+Alt+drag moves the strip. The panel follows the strip’s right edge and opens above it when there is more room there than below. Keep the panel within the desktop. Put pending critical events first. Each card names the time, consequence and affected mount, with diagnostic details available on expansion. Escape or a second click on the corner dismisses the panel and returns focus to the prior window. Clicking another window dismisses the panel and lets that window take focus.
- **Acknowledging an error.** Give the event its own **Acknowledge** button, reachable with Tab and Enter or Space. Inspecting details, adjusting the volume and closing the panel leave acknowledgement untouched. The button acknowledges that event's sequence number. Other pending events keep their red indicator and reminder. After the last acknowledgement, the tower goes quiet and gives a fullscreen app its corner back when the panel closes. The event stays in history, and a mount that is still read-only keeps a status line until it recovers.
- **Power.** The proposed footer has one quiet “Power…” button. It opens “Restart…” and “Shut down…”. Confirmation names the requested action and gives initial focus to Cancel. Use the same orderly shutdown path as the command-line tools. The power module can be omitted independently.

## What each module owns

| Module | In the corner | In the panel |
| --- | --- | --- |
| Clock | Local time, down to the minute | Date and local time |
| Wired | Jack glyph, with distinct up and down shapes | Each detected wired adapter and its reported link state |
| Wi-Fi | Radio glyph with a disconnected mark when appropriate | Association and network name when the driver supplies them |
| Audio | Speaker waves indicate output level, a slash indicates silence | System volume slider, numeric percentage and Mute/Unmute |
| Alerts | Tower and pending critical count | Per-event acknowledgement, recent events and affected mounts |
| Power | Uses no corner space | Power actions |

Start with built-in modules selected through the normal Os64 config search order. Each supplies an optional compact view, a panel section and a refresh request. Lookout owns layout, focus and redraw scheduling. Adding a module should amount to registering its views and source. Turning one off removes its space and polling. Keep the tower as the panel opener when alerts are disabled. Preserve access from the desktop menu when the corner is hidden.

Use per-device link information from `/sys/net/<card>` for Ethernet. A live link alone cannot establish internet reachability. Distinguish missing hardware, a reported disconnection and unavailable status. Verify what the wireless driver can actually report before choosing whether to draw signal-strength bars. Follow the clock's minute boundary and refresh network state at a modest independent cadence. Idle Lookout should let a running game have the CPU between changes.

## Arrange Lookout

**Stay on top** controls the corner's ordinary window pin. Propose it on by default, as in the shipped gclock configuration. Turning it off lets other ordinary windows cover the corner. A focused fullscreen app covers the quiet corner with either setting. A critical event can still raise the compact tower until acknowledgement. Its overlay leaves the ordinary pin and the Alt+Tab preference intact.

Follow Pulse's settings integration. Create the corner as a borderless, initially unfocused ordinary window and apply the desired pin with `os64_gui_window_set_pinned` after creation. Combining borderless and pinned flags at creation gives the window popup behavior and precludes toggling its pin through that API. The frame pin, Ctrl+Alt+P and the checkbox all refer to the same window-manager state. Read it back on a pin-change event. In Arrange, preview an edit until **Save layout** applies it. Saving unrelated layout changes preserves an externally changed pin. If the window manager refuses a pin change, show the actual state and report the failure.

**Show Lookout in Alt+Tab** is a personal checkbox in Arrange Lookout, off by default. Saving it affects subsequent switcher walks and survives restart. With it enabled, show one Lookout entry. Selecting it and pressing Enter opens the panel. With it disabled, click the tower when the pointer is available or open Lookout from the desktop menu. A critical alert honors the same preference while the tower and chime announce it.

Lookout owns its layout editor. Its sole entry point is **Arrange Lookout…** in the Lookout panel. Layout changes apply to this applet. Controls such as system volume still act on the shared Os64 setting. Use the same preview-first idea as Appearance Workshop. Show the corner at its actual desktop size and Interface font, with its open panel directly below. Alongside it, list the available modules. The tower anchors the left side as the first module. The default strip reads **Tower | Ethernet · Wi-Fi · Audio | Clock**. Here the vertical strokes are separators and the dots indicate ordinary spacing.

![Arrange Lookout with Audio newly added after Wi-Fi. A blue outline marks its full-height slot. Two thin separators group the tower, the status icons and the clock.](lookout/arrange-study.png)

*Audio is selected in the unsaved preview. Move it, add a divider beside it, or save the arrangement.*

![The native Arrange Lookout window has a module list, a quiet preview and separate pin, switcher and sound preferences.](lookout/guest-arrange.png)

In this guest, switching the session to Paper with a 26-pixel Interface font preserved an unsaved Audio placement. The live corner still has its speaker and the preview keeps Audio in the panel.

![A red tower in the light theme and an Arrange preview with a two-line storage alert.](lookout/guest-large-type.png)

The compact strip has one row. Each component occupies the full inner height, with a width measured for its content. Center each glyph or label vertically and use the whole slot for selection and pointer input. A larger Interface font grows the row as a unit. Multiple rows are a future design question.

**Add separator** inserts a narrow, full-height layout item at the chosen boundary, including either end. Draw its vertical line slightly inset at top and bottom. Separators can be repeated, moved and removed individually using the same drag and keyboard controls as modules. Their positions belong to the saved layout and survive moving or removing a neighboring module. In the live corner they only provide spacing and a visual division.

On a fresh configuration, use that default. Once someone has saved a layout, newly registered modules appear in **Available** until chosen. For example, select Wi-Fi in the corner preview, choose **Add Audio**, and the speaker appears immediately after Wi-Fi with the clock still at the end. With no selection, insert before the clock if present, or after the last compact module. Show that position in the preview immediately. A headset connecting or disconnecting updates Audio in its chosen position.

Drag a module to move it, or use the labeled move buttons with the keyboard. Choose **Panel only** to keep its controls within reach while freeing its space in the corner. Choose **Remove** to return it to Available. Modules offer the placements they support. Power belongs in the footer, and pending critical events lead the panel whenever Alerts is enabled.

Switch between **Quiet** and **Critical alert** to see whether the badge fits beside the chosen modules. Both use the applet's own drawing and sizing with sample data. Sample volume, acknowledgement and power controls act only on that preview. Real alerts continue through the live corner while editing. **Save layout** writes the personal configuration and applies it on success. **Cancel** discards the draft. A failed save keeps the draft open and the live layout intact.

Check the design by starting from a saved corner with Wi-Fi and Clock, making Audio available, inserting it between those two modules and moving it to panel-only. Verify the preview at a large Interface font, cancel once, then save and reopen. Add two separators, move one with the keyboard, and remove a neighboring module. Both separators should retain their place among the surviving items. The saved order and placements should survive restart, and the real output volume and alert state should be identical throughout the preview exercise.

## Sound controls and reminders

The Audio module reads the system output level from `/dev/volume` and writes changes there, as gplay does for its volume keys. Show the applied level, including changes from another application or a headset. Arrow keys adjust a focused slider. Mute should silence system output and Unmute should restore the previous level. The current interface exposes a percentage from 0 to 100. Agree on shared mute and restore semantics at that interface before shipping the toggle, so two clients cannot restore conflicting saved levels.

Alerts owns a separate **Alert sounds** preference. With it enabled, propose one short, soft two-note chime when the first critical event arrives, then one reminder every **60 seconds** while any critical event awaits acknowledgement. Use a single timer for the whole set. A second event increments the count without layering chimes or resetting the timer. Acknowledging the last event cancels the next reminder immediately. Master mute, zero volume and disabled alert sounds all silence reminders. Re-enabling sound resumes at the next scheduled reminder, with no catch-up burst. Hiding the Audio controls leaves this policy intact.

Os64 currently gives one writer ownership of `/dev/audio`. Hearing a reminder while Yonder is playing audio therefore needs a short notification sound that the audio subsystem can mix into the active output at the applied system volume. Treat simultaneous playback as an implementation requirement. Keep audio work outside the failing filesystem path. If playback is unavailable, keep the visual alert active and skip that chime.

## Where an error comes from

The first event is a live ext2 mount changing from writable to read-only. Record one event at the transition, carrying the mount, reason, event time and sequence. A retry against that same read-only mount adds no further event. Keep test fixtures and routine replay messages out of the live event feed. The VT1 and kernel-log reporting in [the ext2 change](https://github.com/VBWizard/os64/pull/795) remains available on a text boot.

Propose a bounded, boot-local kernel history exposed through a read-only snapshot. Publication must work while storage is failing, with fixed-size records, bounded copying and no file I/O on the failing path. Give each reader a consistent snapshot and oldest/newest sequence numbers. If earlier events have rolled out, show “Earlier errors expired” rather than silently implying a complete history. Before wall time is available, show time since boot. Query current mount state separately so an aged-out event cannot hide a mount that still needs attention. On startup, show retained events from this boot. Keep acknowledgement by event ID for the boot so restarting the applet cannot re-arm a silenced event. Keep the snapshot read-only and give acknowledgement a separate operation. If an unacknowledged event expires, retain an acknowledgeable summary with its count so the user can still silence the reminder.

This lets Lookout start after the failure or while the log volume is unwritable. When logd can write, the log supplies the longer diagnostic history across boots. Future producers can join when they have a specific user-visible loss of service to report.

## Desktop fit and review

The shipped `etc/gui.conf` offers gclock as a commented startup example, and the desktop menu can launch it directly. Make Lookout selectable through those same routes. Preserve existing personal startup files and the standalone clock for people who selected it. Review whether a fresh desktop should start Lookout by default. Constrain the panel to the visible desktop at small resolutions and large Interface sizes, with scrolling through the history and a reachable close action.

Test both pin settings over an ordinary window and across restart. Toggle the pin with Ctrl+Alt+P while Lookout has focus and confirm Arrange reflects the change. Raise and acknowledge a critical alert with the corner unpinned and verify it can still be covered afterward.

Check both switcher settings with a fullscreen game holding pointer capture. Alert arrival preserves capture in either setting. With Alt+Tab enabled, switch deliberately and acknowledge by keyboard. With it disabled, verify Lookout stays out of the list even during the alert, then release capture and open the tower.

In a disposable guest, keep typing in a fullscreen app playing sound while a test mount goes read-only. Verify the red tower appears, the app keeps receiving keys, and a single chime plays over uninterrupted media. Open and dismiss the panel without acknowledging. The next reminder should sound after 60 seconds. Trigger a second distinct event, acknowledge one, then the other. Verify only the final acknowledgement quiets the tower, including across an applet restart, and the affected mount still shows its live state.

Exercise master mute, zero volume, alert sounds off, a busy or absent output, and an externally changed volume. Verify muted reminders never accumulate, disabling the Audio module removes its controls, and keyboard users can still acknowledge an alert. Repeat the storage check with Lookout started late, the log volume unavailable, and after the event buffer wraps. Check two simultaneous network links, unavailable Wi-Fi telemetry, and cancellation of each power action.
