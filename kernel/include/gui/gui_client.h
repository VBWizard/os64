#ifndef GUI_CLIENT_H
#define GUI_CLIENT_H

#include <stdint.h>
#include "gui/gui_types.h"
#include "gui/input.h"
#include "os64/gui.h"   // os64_gui_window_state_t — one struct, both rings

// The GUI client API — the ONLY interface apps use. Kernel-thread apps call
// these as plain functions today; each is shaped to become a syscall
// unchanged (handle-based, ≤6 register-sized args, int64_t result, negative
// = error). The reserved syscall numbers live in syscall_numbers.h; the
// future user_ptr_mask for each call is noted at its definition in
// gui_client.c. See GRAPHICS.md for the migration recipe.

#define GUI_ERR_INVALID_HANDLE  (-1)
#define GUI_ERR_NO_RESOURCES    (-2)
#define GUI_ERR_BAD_ARGS        (-3)
// A blocking wait was cut short by a signal — console_read's rule, worn by
// gui_event_wait: a pending terminate outranks the wait. Since the signals
// arc this is not only "the caller is dying": a task with a HANDLER
// installed gets this back, the handler is armed on the syscall's exit, and
// the program decides whether to wait again. Which is exactly the contract
// OS64_INTERRUPTED (-4) spells out for EVERY interrupted blocking call in the
// system — so this value IS that value (Codex #29 rd19). It was -6 with
// NOT_RUNNING sitting on -4, which meant a GUI program following the common
// signal API would read "interrupted" as "no desktop". The renumbering is
// pinned by a _Static_assert in gui_client.c; the ABI header defines its
// copy as OS64_INTERRUPTED outright.
#define GUI_ERR_INTERRUPTED     (-4)
// Handle exists but belongs to another task. Distinct from INVALID_HANDLE
// on purpose: "no such window" and "exists, and is none of your business"
// are different answers, and only the first should tempt a caller to retry.
#define GUI_ERR_NOT_OWNER       (-5)
// Booted without the GUI. Moved from -4 to make room for the common
// INTERRUPTED sentinel above — every consumer names it symbolically.
#define GUI_ERR_NOT_RUNNING     (-6)
#define GUI_ERR_BUSY            (-7)
#define GUI_ERR_NOT_FOCUSED     (-8)
#define GUI_ERR_BELOW_MINIMUM OS64_GUI_ERR_BELOW_MINIMUM
#define GUI_ERR_ABOVE_CAPACITY OS64_GUI_ERR_ABOVE_CAPACITY
#define GUI_ERR_SCREEN_FIT OS64_GUI_ERR_SCREEN_FIT

// Create a window (frame includes decorations). Returns a handle > 0.
int64_t gui_window_create(const char *title, int32_t x, int32_t y,
                          uint32_t w, uint32_t h, uint64_t flags);

int64_t gui_window_destroy(int64_t handle);

// Rename an owned window. `title` is a KERNEL string (the syscall copies it
// in first); `flags` is GUI_WINDOW_TITLE_UTF8 or 0. os64/gui.h carries the
// contract.
int64_t gui_corner_place(int64_t handle,uint64_t options,uint64_t right,uint64_t top);
int64_t gui_window_set_pinned(int64_t handle,uint64_t pinned);
// Enter (1) or leave (0) full screen; os64/gui.h carries the contract and
// wm_set_full_screen the rules.
int64_t gui_window_set_full_screen(int64_t handle, uint64_t on);
int64_t gui_window_set_title(int64_t handle, const char *title, uint64_t flags);

// Owner-only content floors; os64/gui.h defines normalization and growth.
int64_t gui_window_focus(int64_t handle);
int64_t gui_window_set_min_size(int64_t handle, uint32_t width, uint32_t height);
// Raw dimensions are validated before narrowing; exact-size contract in os64/gui.h.
int64_t gui_window_set_content_size(int64_t handle,uint64_t width,uint64_t height);

// Get the window's drawable CANVAS (the client-owned back buffer). Draw at
// will — nothing shows until publish() snapshots your damage rect into the
// compositor-side content surface (atomic frames: the screen only ever
// shows finished frames). Under userland the canvas pages become a
// shared-memory mapping; the snapshot semantics stay identical.
int64_t gui_window_get_surface(int64_t handle, surface_t *out);

// Where the window is and what state it is in — the readback half of create.
// FRAME rect in create's units, plus the published subset of the flag word.
// (os64/gui.h carries the contract and the reason it exists.)
int64_t gui_window_get_state(int64_t handle, os64_gui_window_state_t *out);

// Publish content changes: `damage` in CONTENT coordinates (NULL = all).
// The compositor picks it up on its next frame.
int64_t gui_window_publish(int64_t handle, const rect_t *damage);

// Poll the window's event queue. 1 = event copied out, 0 = queue empty.
// Mouse coordinates in events are CONTENT-local.
int64_t gui_event_poll(int64_t handle, input_event_t *out);

// Coalesce a nonzero mask for a window owned by the calling task and wake
// its event waiter. No user pointers; GUI_ERR_* on failure, zero on success.
int64_t gui_event_ring(int64_t handle, uint32_t mask);

// Ask for the display's next frame for a window owned by the calling task
// (os64/gui.h, os64_gui_frame_request): 0 when asked, OS64_GUI_FRAME_IDLE
// when OS64_GUI_FRAME_IF_DRAWN found nothing published since the last ask,
// or GUI_ERR_*. No user pointers; never blocks.
int64_t gui_frame_request(int64_t handle, uint32_t flags);

// Take the window's frame answer if one waits (os64_gui_frame_take): 1 with
// *out filled, 0 when none, or GUI_ERR_*. Never blocks; no other event moves.
int64_t gui_frame_take(int64_t handle, input_event_t *out);

// Block until an event arrives on the window (1 = event copied out), the
// window dies under us (GUI_ERR_INVALID_HANDLE), or the caller has a signal
// pending that ends the wait (GUI_ERR_INTERRUPTED — signal_park_must_end:
// a terminate, OR any signal the app installed a handler for, SIGWINCH
// included). A nonfatal INTERRUPTED is not an error: it says the wait ended
// early (the handler has usually run on the way back to ring 3 — not
// always: a sibling may have uninstalled it), and the app simply waits
// again. The idle answer to a
// poll loop: an app that waits costs NOTHING until somebody types at it.
int64_t gui_event_wait(int64_t handle, input_event_t *out);

// Nonconsuming task-wide readiness; see os64/gui.h for conflicts and lifetime.
int64_t gui_event_wait_any(int64_t *out_handle);
int64_t gui_window_get_content_rect(int64_t handle, rect_t *out);

int64_t gui_screen_info(uint32_t *width, uint32_t *height);

#endif // GUI_CLIENT_H
