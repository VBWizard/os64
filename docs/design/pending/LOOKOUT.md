# Lookout

Desktop design proposal · December 2026

Lookout puts the time, network links and serious system errors in one small instrument in the upper-right corner. On an ordinary day you glance at the clock. On the day a filesystem stops accepting writes, you can see that something happened while the application you were using still has the keyboard.

![Two enlarged views of the proposed corner. The quiet tower, Ethernet, Wi-Fi and clock are on the left. On the right an amber badge shows one new error and the panel identifies the root filesystem as read-only.](lookout/corner-study.png)

*Enlarged concept study. The two views show the same corner at different times. The timestamp and network readings illustrate the interaction.*

## A minute at the desktop

- **Quiet.** A small lookout tower, an Ethernet jack, a Wi-Fi glyph and the time share one titlebar-free surface. The clock uses steady-width digit slots. Aim for roughly 160 × 32 pixels at the normal Interface font size, then measure to fit the actual type and hit targets. Reserve the width of the alert marker so a new error doesn't move the clock. Use the desktop's Interface face and colors.
- **A new error.** The tower lights amber and gains a steady exclamation mark and count. The symbol and number carry the meaning in monochrome as well. The corner repaints in place. Typing, pointer capture and focus stay with the current application. A disconnected cable or unused Wi-Fi adapter is ordinary status and doesn't light the tower.
- **Looking closer.** Click anywhere on the instrument, or activate it from the desktop menu with the keyboard. A panel opens inward, aligned with the right edge. Put the newest error in view immediately. One row gives the time, what changed and which mount was affected. Expanding the row reveals the operation and diagnostic details available from the producer. With no recent errors, one line says so. Escape or a second click on the instrument closes the panel and returns focus to the previous window. Clicking another window dismisses the panel and lets that window take focus.
- **Seen and still broken.** An entry counts as seen when its summary is visible in the open panel. Scrolled-off entries keep their unread state. Reading an entry clears its contribution to the badge. A root mount which is still read-only keeps a visible status line in the panel, even after its event has been read. Recovery updates that line while the original event keeps its place in history.
- **Power.** The proposed footer has one quiet “Power…” button. It opens “Restart…” and “Shut down…”. Confirmation names the requested action and gives initial focus to Cancel. Use the same orderly shutdown path as the command-line tools. The power module can be omitted independently.

## What each module owns

| Module | In the corner | In the panel |
| --- | --- | --- |
| Clock | Local time, down to the minute | Date and local time |
| Wired | Jack glyph, with distinct up and down shapes | Each detected wired adapter and its reported link state |
| Wi-Fi | Radio glyph with a disconnected mark when appropriate | Association and network name when the driver supplies them |
| Alerts | Tower and unread count | Recent events and current affected mounts |
| Power | Uses no corner space | Power actions |

Start with built-in modules selected through the normal Os64 config search order. Each supplies an optional compact view, a panel section and a refresh request. Lookout owns layout, focus and redraw scheduling. Adding a module should amount to registering its views and source. Turning one off removes its space and polling. Keep the tower as the panel opener when alerts are disabled. Preserve access from the desktop menu when the corner is hidden.

Use per-device link information from `/sys/net/<card>` for Ethernet. A live link alone cannot establish internet reachability. Distinguish missing hardware, a reported disconnection and unavailable status. Verify what the wireless driver can actually report before choosing whether to draw signal-strength bars. Follow the clock's minute boundary and refresh network state at a modest independent cadence. Idle Lookout should let a running game have the CPU between changes.

## Where an error comes from

The first event is a live ext2 mount changing from writable to read-only. Record one event at the transition, carrying the mount, reason, event time and sequence. A retry against that same read-only mount adds no further event. Keep test fixtures and routine replay messages out of the live event feed. The VT1 and kernel-log reporting in [the ext2 change](https://github.com/VBWizard/os64/pull/795) remains available on a text boot.

Propose a bounded, boot-local kernel history exposed through a read-only snapshot. Publication must work while storage is failing, with fixed-size records, bounded copying and no file I/O on the failing path. Give each reader a consistent snapshot and oldest/newest sequence numbers. If earlier events have rolled out, show “Earlier errors expired” rather than silently implying a complete history. Before wall time is available, show time since boot. Query current mount state separately so an aged-out event cannot hide a mount that still needs attention. On startup, show retained events from this boot. For a first version, restarting Lookout may mark retained events unread again.

This lets Lookout start after the failure or while the log volume is unwritable. When logd can write, the log supplies the longer diagnostic history across boots. Future producers can join when they have a specific user-visible loss of service to report.

## Desktop fit and review

The shipped `etc/gui.conf` offers gclock as a commented startup example, and the desktop menu can launch it directly. Make Lookout selectable through those same routes. Preserve existing personal startup files and the standalone clock for people who selected it. Review whether a fresh desktop should start Lookout by default. Constrain the panel to the visible desktop at small resolutions and large Interface sizes, with scrolling through the history and a reachable close action.

The key interaction to try in a disposable guest is to keep typing in another app while a test mount goes read-only. The tower should gain one unread mark, the app should keep receiving those keystrokes, and opening Lookout should identify the same mount and reason as VT1 and the log. Repeat with Lookout started late, with the log volume unavailable, and after the event buffer wraps. Check keyboard activation and dismissal, two simultaneous network links, unavailable Wi-Fi telemetry, and cancellation of each power action.

One visual choice remains open for review. A quiet corner can stay visible over a fullscreen game, or yield the screen and let the tower appear when an unread serious error arrives. The latter is the proposed starting point. In either case the panel opens only on request.
