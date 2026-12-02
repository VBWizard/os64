#ifndef GUI_WINDOW_H
#define GUI_WINDOW_H
#include "os64/decoration.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "gui/gui_types.h"
#include "gui/input.h"
#include "gui/event_queue.h"
#include "gui/plane.h"

// The window system (GUI layer 3): window objects, z-order, decorations,
// hit-testing, event routing.
//
// LOCKING: every function here must be called with kGuiLock held (see
// gui/gui_internal.h). window.c contains no locking of its own.

#define GUI_WINDOW_TITLE_MAX   32
// The smallest content area a window may have. A degenerate canvas would
// ripple NULLs and zero-width surfaces through the compositor, so creation
// refuses one — and ring 3 needs to KNOW that (os64/gui.h publishes it and
// gui_client.c asserts the two agree), because an app that computes a canvas
// size from data, as an image viewer does, will otherwise hand over a legal
// picture and be told its window is bad.
#define GUI_MIN_CONTENT        8

// Compiled fallback geometry, also published as legacy ABI defaults.
// Installed decorations derive their metrics from the prepared font.
#define GUI_TITLEBAR_HEIGHT    20
#define GUI_BORDER_WIDTH       1

// Default minimum content for RESIZE; popup floors are capped by birth
// capacity. Ordinary defaults are deliberately larger
// than wm_create's 8x8 degenerate-surface guard, and for a different reason:
// creation's floor exists so a 0-wide surface can't ripple NULLs through the
// compositor, while this one exists so a drag can't produce a window with
// nothing in it. (Ctrl+Alt+drag means even a postage stamp is still grabbable
// — this floor is about usefulness, not rescue.)
#define GUI_WINDOW_MIN_CONTENT_W  64
#define GUI_WINDOW_MIN_CONTENT_H  32

// flags
// NO TITLEBAR. Honored since 2026-08-23 (it was reserved from birth): the
// window keeps its 1-pixel border on all four sides — a window with no edge
// at all is unfindable on a desktop — and loses the configured titlebar. Content
// size is preserved for ordinary windows; maximized windows retain their
// screen-sized frame. A creation flag for clients
// AND a toggle for the user (Ctrl+Alt+T), because "hide the title" is a
// thing you decide while looking at the window, not only when writing the
// program. Ctrl+Alt+left-drag still moves it — the chord gestures were
// designed to need no chrome, and this is the day that pays off.
#define GUI_WINDOW_NO_DECORATIONS (1u << 0)
// Created on top of the z-order but WITHOUT stealing focus (unless nothing
// holds it yet — somebody must). Born 2026-08-17, the day the P5 booted the
// GUI with no mouse: which window got focus at boot was a RACE between the
// compositor's thread (the hello and console windows it drew then, both
// since retired) and the demo tasks, and on a machine with no pointer the
// loser is stuck wherever the race left it. The demos wore this flag so the
// console deterministically ended up focused — the thing you TYPE at is the
// thing that should be listening first. Today its wearer is the desktop
// shell (so the apps it starts get the keyboard, not the wallpaper), and
// the "unless nothing holds it yet" clause is what focuses the desktop on
// a boot that starts nothing.
#define GUI_WINDOW_START_UNFOCUSED (1u << 1)
// Title bytes use the shared Western UTF-8 profile instead of legacy Latin-1.
#define GUI_WINDOW_TITLE_UTF8 (1u << 8)
#define GUI_WINDOW_HAS_SETTINGS (1u << 9) // opt in to the Settings titlebar action
// PIN ON TOP (2026-08-23): the window lives in the upper band of the z-list
// and cannot be buried by an ordinary raise. The user can toggle it with
// Ctrl+Alt+P, and clients whose persisted state asks for it can request it
// at creation. (twm's f.raise-or-lower era had no
// such thing; it arrived with fvwm's StaysOnTop in 1994 and every desktop
// since has kept it, because a clock or a terminal you want to keep seeing
// is a real need.)
#define GUI_WINDOW_PINNED          (1u << 2)
// MAXIMIZED (2026-08-23): the frame is the whole screen and restoreFrame
// remembers where it came from. Ctrl+Alt+M toggles; so does a double-click
// on the titlebar (the 1990 habit). Restore retains this flag and the saved
// frame if its size would need clamping to the current limits. A manual
// move or resize clears it — the user has taken the geometry back, and a
// later "restore" to a frame they
// have since abandoned would be a surprise. The capacity reservation is
// what makes this trivial: the screen IS the canvas capacity, so a
// maximize can never fail and never allocates (window.h's canvas_cap_w).
#define GUI_WINDOW_MAXIMIZED       (1u << 3)
// MINIMIZED (2026-08-23): off the glass — not composited, not hit-tested,
// occluding nothing — but alive: it keeps its place in the z-list, its
// event queue, its canvas, and its focus recency. Ctrl+Alt+N hides; there
// is no taskbar and no launcher yet, so Alt+Tab is the way back: a
// minimized window stays in the recency walk and is drawn DIM in the
// switcher strip, and it comes back only if the hold ENDS on it — walking
// past does nothing (see the switcher chapter in GRAPHICS.md for the rule
// that had to die, and why). (Focus leaves a minimized window at once, to the next most recent —
// typing into something you cannot see is the one thing this must never
// allow.)
#define GUI_WINDOW_MINIMIZED       (1u << 4)
// THE DESKTOP (2026-08-25): this window lives in the BOTTOM band of the
// z-list and nothing can get beneath it. It is what makes a ring-3 desktop
// shell possible — the shell is an ordinary client that happens to be
// unburiable-from-below, exactly as X11's desktop programs are ordinary
// clients over a server-owned root window.
//
// WHAT THE FLAG BUYS — the whole list, because an earlier "only a z-band"
// here was contradicted by its own next paragraph (Codex #31 rd4/rd5):
//   - the bottom z-band (band_of); nothing can be placed beneath it;
//   - NO CHROME, whatever the decoration bit says: wm_chrome_top and
//     wm_border_width answer 0, wm_has_titlebar answers false, and
//     composite_one paints neither border nor titlebar;
//   - it is skipped by the Alt+Tab walk (wm_recency_ids — a desktop is not
//     something you tab TO, it is what is left when you tab away from
//     everything), and the first Alt+Tab FROM it lands on the most recent app;
//   - pin, maximize, minimize and decorate decline it at the wm_ setters
//     (desktop_declines); the chord move/resize gestures and Alt+F4 decline
//     it in the compositor, since those have no setter to guard.
//
// WHAT IT DOES NOT TAKE AWAY: the desktop is still focusable, still
// hit-tested, still gets keys and clicks and its own event queue — because
// being an INPUT TARGET is half the reason the shell owns a window at all. A
// click that lands on no application lands on the desktop, which is where a
// root menu (twm, 1987) and a launcher come from. Its owner may destroy it.
//
// ANY client may set it, and a second one is not an error: the bands are a
// z-order rule, not a privilege. Two desktop windows simply stack at the
// bottom in the usual order. os64 has no privilege model to hang "only the
// real desktop may do this" on, and inventing one for a stacking hint would
// be a lock on the wrong door.
#define GUI_WINDOW_DESKTOP         (1u << 5)
// NOBODY CAN SEE IT (2026-08-27): minimized, or entirely behind one window
// above it (wm_rect_is_occluded's single-window containment), or a text
// terminal holds the glass. Kernel-owned — never a creation flag — and set
// by wm_cover_sweep_locked, which the compositor runs at every pass after
// the window manager has had its say. It is the verdict as of the last
// pass: a pass runs when there is something to draw or deliver, and a
// switch to a text terminal makes none (tty_focus nudges the compositor
// only on the way back; both keyboard drivers switch inside the driver), so
// the flag can lag such a switch either way (DEBTS). Published through
// gui_window_get_state so a client can stop working for an audience of
// nobody; the COVERED/UNCOVERED events announce each flip.
#define GUI_WINDOW_COVERED         (1u << 7)
// FULL SCREEN: the frame is the screen and there is no chrome at all (the
// insets answer 0, as for the desktop), and while the window or a popup it
// owns has focus it ranks above every band (band_of's 3). It is a LAYER over
// the state beneath, not a replacement for it: MAXIMIZED stays as it was,
// fullFrom holds the frame to go back to, maximize, the decoration toggle,
// wm_move and the chord's move and resize gestures decline until the
// window leaves, a content size asked is kept for the frame it goes back
// to (gui_window_set_content_size), and a new minimum waits for the leaving
// too (wm_set_min_size). A pin it keeps ranks it only after it leaves
// (band_of). wm_set_full_screen is the one door, for the client call and
// Ctrl+Alt+F alike.
#define GUI_WINDOW_FULL_SCREEN     (1u << 10)

// POPUP — DERIVED AT BIRTH, NEVER A CLIENT FLAG. A window created with no
// chrome AND always-on-top is a menu, a cascade, a tooltip: something that
// exists only until you look away. wm_create latches the bit; popup_declines
// (window.c) reads it to refuse the chrome verbs.
//
// LATCHED rather than re-read from the live flag word, because a chord can
// change either half afterwards. Reading them live was wrong in both
// directions: unpinning a menu cleared the test and handed back the
// full-screen sheet, and pinning a borderless gterm confiscated its titlebar
// toggle. What a window IS was settled when it was made.
#define GUI_WINDOW_POPUP           (1u << 6)

// EVERY FLAG BIT IS UNIQUE, and the build says so. Two slices born on
// different branches each took bit 6 — POPUP and COVERED — and merged
// without a textual conflict, so a minimized terminal read as a popup and
// declined to come back. The ABI asserts pin each side's copy to the
// other's; this one pins the kernel's flags to EACH OTHER.
_Static_assert((GUI_WINDOW_NO_DECORATIONS ^ GUI_WINDOW_START_UNFOCUSED ^ GUI_WINDOW_PINNED ^
                GUI_WINDOW_MAXIMIZED ^ GUI_WINDOW_MINIMIZED ^ GUI_WINDOW_DESKTOP ^
                GUI_WINDOW_COVERED ^ GUI_WINDOW_POPUP ^ GUI_WINDOW_TITLE_UTF8 ^ GUI_WINDOW_HAS_SETTINGS ^
                GUI_WINDOW_FULL_SCREEN) ==
               (GUI_WINDOW_NO_DECORATIONS | GUI_WINDOW_START_UNFOCUSED | GUI_WINDOW_PINNED |
                GUI_WINDOW_MAXIMIZED | GUI_WINDOW_MINIMIZED | GUI_WINDOW_DESKTOP |
                GUI_WINDOW_COVERED | GUI_WINDOW_POPUP | GUI_WINDOW_TITLE_UTF8 | GUI_WINDOW_HAS_SETTINGS |
                GUI_WINDOW_FULL_SCREEN),
               "two window flags share a bit");

// Alt+F4 twice within this long (5s) on a window without a popup owner
// escalates to task-wide SIGTERM. Owned popups repeat the close request.
#define GUI_CLOSE_ESCALATE_TICKS   (5 * TICKS_PER_SECOND)

// Compiled fallback palette. Consumers of the active palette use
// wm_titlebar_color/wm_border_color under the GUI lock.
#define WINDOW_TITLEBAR_FOCUSED   0xff2a62b8
#define WINDOW_TITLEBAR_UNFOCUSED 0xff6a6f78
#define WINDOW_BORDER_FOCUSED     0xffd8dce4
#define WINDOW_BORDER_UNFOCUSED   0xff40444c

typedef struct window
{
    // Z-order links. `above` points toward the front of the screen,
    // `below` toward the desktop.
    struct window *above, *below;

    uint32_t  id;
    uint32_t  flags;

    // When this window last took focus, as a monotonic serial (window.c's
    // s_focus_serial, stamped wherever s_focused is assigned). Alt+Tab
    // orders windows by THIS, not by z-order: the day pin-on-top arrived
    // (2026-08-23) a pinned window held the top of the list while focus
    // went elsewhere, and a cycle that read recency off the stacking order
    // stopped toggling back. Recency is its own fact; this is where it lives.
    uint64_t  focusSerial;

    // Where the window was before it was maximized — what Ctrl+Alt+M puts
    // back. Meaningful only while GUI_WINDOW_MAXIMIZED is set.
    rect_t    restoreFrame;

    // The frame leaving full screen goes back to (the screen's own frame,
    // chrome included, when the window was maximized before). Meaningful
    // only while GUI_WINDOW_FULL_SCREEN is set.
    rect_t    fullFrom;

    // Set at each full-screen edge, cleared by the owner's next publish of
    // pixels, which blacks out whatever of the content it does not cover
    // (wm_full_screen_blank_end): until then composite_one paints the
    // content black and composes no plane, because what the window holds is
    // a picture of its old size and its planes' places were agreed for its
    // old box.
    bool      blank_until_publish;

    // Ranked in band 3, above every other band: this window's focus root is
    // the full-screen window that holds focus (window.c's s_front). Written
    // only by front_set and wm_create, so band_of reads a fact that does not
    // change while the list is being relinked; front_moving is front_set's
    // own mark for the windows it is relinking.
    bool      front;
    bool      front_moving;

    // When Alt+F4 last asked this window to close (kTicksSinceStart), 0 if
    // not armed. Owned popups leave this unarmed. For other windows a second
    // ask within GUI_CLOSE_ESCALATE_TICKS escalates to task-wide SIGTERM — see
    // INPUT_EVENT_WINDOW_CLOSE in input.h for why the first one is only a
    // request.
    uint64_t  closeAskedTick;
    uint32_t decor_hover, decor_pressed;

    // The task that created this window through the client API (task.h
    // taskID), or 0 for a window no task is behind. Stamped by wm_create
    // from the value the client call hands it, because the birth focus grab
    // inside needs it — see wm_create's comment below.
    //
    // What ownership MEANS is a client-API concept: gui_client.c enforces it
    // on every handle lookup, and gui_task_destroy_windows sweeps by it on
    // task exit. The wm_ layer also validates popup associations and the sibling bit —
    // focus_window asks whether the window that just took the focus belongs
    // to the same task as the one losing it. A kernel thread can own a
    // window the same way, and simply never exits to trigger the sweep.
    uint64_t  owner;
    uint32_t  popup_owner_id; // immutable same-task parent, zero for unowned
    uint16_t  client_handle;  // assigned before birth focus notifications
    bool      retiring;      // task sweep excludes doomed focus successors

    char primary_app[128];   // executable name for duplicate-launch activation, empty on secondary windows
    bool skip_switcher;      // opt out of keyboard cycling while remaining focusable
    bool attention;          // raised alert without taking keyboard focus
    char      title[GUI_WINDOW_TITLE_MAX];

    // Effective content floors; popup defaults are capped by birth capacity.
    uint32_t min_content_w, min_content_h;

    rect_t    frame;      // screen rect INCLUDING decorations
    surface_t content;    // what the COMPOSITOR composites (the front buffer)
    // The client's drawing target (the back buffer). gui_window_get_surface
    // hands this out; gui_window_publish snapshots the damage rect
    // canvas→content under kGuiLock, so the compositor only ever sees
    // finished frames (GRAPHICS.md "Atomic frames" — snapshot-on-publish).
    // TWO FLAVORS since the surface pivot (2026-08-17):
    //   kernel-backed (canvas_task_phys == 0): pixels is a kmalloc buffer,
    //     surface_free's to release — the kernel-thread clients' world.
    //   task-backed: pixels is the KERNEL's HHDM alias of task-owned pages
    //     that are ALSO mapped into the owning task's address space at
    //     canvas_task_va (USER|WRITE|NO_EXECUTE, eagerly backed). The task
    //     draws through its VA, publish snapshots through the alias — the
    //     same physical memory, one copy, zero pixels crossing the ring.
    surface_t canvas;
    uint64_t  canvas_task_phys;   // 0 = kernel-backed; else the extent base
    uintptr_t canvas_task_va;     // where the OWNER task sees the canvas
    uint32_t  canvas_pages;       // extent length, for the unmap

    // THE RESIZE RESERVATION (2026-08-19). Both pixel stores are allocated at
    // this capacity and REPORT the current content size; their pitch_px is
    // cap_w for life. Everything good about resize in os64 falls out of that
    // one decision:
    //   * a resize moves no pixels — the image already drawn stays at the
    //     same offsets, because the row stride never changes;
    //   * a resize allocates nothing and therefore CANNOT FAIL;
    //   * and for the task-backed canvas, the kernel never unmaps a live user
    //     page, so there is no TLB shootdown and no window during which the
    //     owner could write through a stale entry into recycled memory. That
    //     last one is the whole reason this shape was chosen over
    //     realloc-and-remap; the hazard it avoids is silent, not a fault.
    // Ordinary windows reserve at least the screen (up to wm_dim_max());
    // callers opting into popup capacity reserve birth content size. Both
    // stores share this capacity through wm_canvas_capacity_for. Committing
    // lazily is possible but needs a task reference or
    // a deferred-work channel to map pages into a foreign address space
    // safely — booked in DEBTS rather than built.
    uint32_t  canvas_cap_w, canvas_cap_h;

    // Routed input and synthesized window facts share this queue. The owning
    // app drains it through poll/wait. event_queue.h defines ring overflow;
    // coalesced appearance generations precede input and pointer snapshots
    // follow it, independently of ring capacity.
    gui_event_queue_t event_queue;

    // The frame request (FRAME_CLOCK.md § 6, its states), under kGuiLock:
    // `frame_wanted` is set by gui_frame_request and cleared by the answer
    // (wm_frame_answer_locked); `frame_drawn` is set by every publish and
    // cleared by every request, so a request can ask "has this window drawn
    // since it last asked?"; `frame_epoch` is the compositor's pass epoch
    // when the request was made (gui_frame_epoch_locked), so a frame
    // answers only requests made before its pass.
    bool      frame_wanted;
    bool      frame_drawn;
    uint64_t  frame_epoch;

    // The thread parked in gui_event_wait on this window, or NULL. Owned by
    // the WAITER (it registers and unregisters itself, console_read's
    // discipline — a stale slot is a spurious wake later); the deliverer
    // only reads it to aim a wake. Owner-checked windows mean the waiter is
    // always a thread of the owning task, which is what makes teardown
    // safe: a task's windows die in its own exit path, before its threads
    // do, so the slot can never outlive the thread it names.
    // (struct s_thread is thread_t's tag — forward-declared so this header
    // stays free of kernel includes, same bargain compositor.h struck.)
    struct s_thread *waiter;

    // The window's planes (plane.h), each slot under kGuiLock. A window
    // with any slot in use cannot be destroyed.
    gui_plane_t planes[GUI_WINDOW_PLANES];
} window_t;

// Create a window whose FRAME is `frame` (content is automatically inset by
// the chrome), put it on top, focus it, and damage it. Returns NULL if the
// content surface can't be allocated.
// `owner` is recorded BEFORE the birth focus grab, because that grab tells
// the window losing focus whether the newcomer is a sibling of its own
// (INPUT_EVENT_WINDOW_FOCUS's sibling bit) — a cascade's child born with
// owner 0 read as a stranger and dismissed the menu that opened it. The wm_
// layer records the value and compares it for that bit; what ownership MEANS
// — who may look a handle up, whose exit collects the window — is
// gui_client's.
window_t *wm_create(const char *title, rect_t frame, uint32_t flags, uint64_t owner,
                    uint16_t client_handle, uint32_t popup_owner_id, bool popup_capacity);

// Follow immutable popup links to the owning ordinary/root window.
window_t *wm_focus_root(window_t *w);

// Unlink/free and conditionally return focus to the popup parent. The client
// API enforces child-first destruction. Damages the vacated area.
void wm_destroy(window_t *w);

// Topmost unhidden window whose frame contains the point, or NULL if none
// does. The desktop shell's window is a window like any other, so while it
// runs a click on bare wallpaper answers with ITS window, not with NULL.
window_t *wm_topmost_at(int32_t x, int32_t y);

// Bring to front and focus (damages both titlebars when focus moves).
void wm_raise(window_t *w);

// Move the frame origin (drag). Damages the vacated and occupied areas.
void wm_move(window_t *w, int32_t x, int32_t y);

// Replace the title and its encoding (GUI_WINDOW_TITLE_UTF8 set or clear),
// and damage the titlebar if the window has one. `title` is copied and cut
// to GUI_WINDOW_TITLE_MAX as wm_create cuts it. A no-op when neither changes.
void wm_set_title(window_t *w, const char *title, bool utf8);

// Pin (or unpin) a window — see GUI_WINDOW_PINNED. Re-places it at the top
// of its new band and damages its frame. A no-op if already in that state.
void wm_corner_return_focus(window_t *w);
void wm_corner_policy(window_t *w, bool skip, bool attention);
void wm_set_pinned(window_t *w, bool pinned);

// The capacity rule, in ONE place because two allocators must agree on it:
// wm_create sizes the kernel-side stores with it, and gui_window_create sizes
// the task-backed canvas extent with it. A window may be created larger than
// the screen (the client API allows up to wm_dim_max() — 4096, or the screen
// if it is larger), so ordinary capacity is the larger of the two.
// The explicit create-time popup_capacity option selects birth-sized capacity.
uint32_t wm_dim_max(void);   // the largest side a window may have
void wm_canvas_capacity_for(int32_t content_w, int32_t content_h, bool popup_capacity,
                            uint32_t *cap_w, uint32_t *cap_h);

// The frame this window would actually ADOPT for a requested one: content
// clamped to [per-window minimum, capacity], then re-inflated by the
// chrome. Exported so an interactive resize can PREVIEW exactly what it will
// commit — the rubber band and wm_resize share this function precisely so the
// outline can never promise a size the window then refuses.
rect_t wm_clamp_frame(const window_t *w, rect_t frame);

// Validate both floors against capacity before changing either. Zero uses the
// default floor; success grows a too-small window without shrinking it.
bool wm_set_min_size(window_t *w, uint32_t width, uint32_t height);

// Resize to `frame` (screen rect INCLUDING decorations), clamping the content
// to [per-window minimum, the canvas capacity]. Because both pixel
// stores were reserved at capacity this only re-reports their size, paints
// whatever the growth newly exposed, damages old ∪ new, and hands the owner
// an INPUT_EVENT_WINDOW_RESIZE. It allocates nothing and cannot fail; the
// return value is whether anything actually CHANGED, which is what lets a
// caller skip a redundant repaint at the end of a drag that went nowhere.
bool wm_resize(window_t *w, rect_t frame);

// Census for /sys/gui: how many windows exist, and what their two pixel
// stores cost. Follows this header's locking rule — caller holds kGuiLock.
//
// The bytes matter because HALF of them are structurally invisible from
// /proc: the canvas is task memory and shows in the owner's heap range, but
// the content surface is kmalloc'd and belongs to no address space a process
// can inspect. Found the hard way 2026-08-19, when Chris read 0x301000 of
// canvas out of gterm's status file and reasonably concluded that was the
// whole cost. A window is the only object in os64 that spends memory in two
// worlds at once, so it needs a file that adds them up.
void wm_census_locked(uint32_t *count, uint64_t *surface_bytes);

// Find a live window by id, without dereferencing anything but the z-list.
// The id (not the pointer) is the safe handle to hold across a lock release:
// a freed window_t could be re-kmalloc'd at the same address, and comparing
// pointers alone would happily match its replacement.
window_t *wm_window_by_id(uint32_t id);

window_t *wm_focused(void);

// The focused window's owner task ID, 0 when nothing is focused (or no task
// is behind the window, or there is no desktop). One word, stored beside
// every assignment of the focus under kGuiLock and read here with an atomic
// load, so a reader that may not take kGuiLock (the media keys' rule, from
// kusb) can ask.
uint64_t wm_focus_owner(void);

// Snapshot every window's id (the safe handle — see wm_window_by_id) in
// MOST-RECENTLY-FOCUSED order, the focused window first. Returns how many
// were written, at most `max`. Alt+Tab walks this snapshot rather than any
// live list — originally because every raise it performed rewrote the live
// state under it, and now (since the switcher strip, 2026-08-23) for the
// stronger reason that a hold must not change the scene AT ALL: the picture
// the user is choosing from has to be the one that was there when they
// started, or the cell under the highlight moves as they walk.
//
// There is no companion "stamp the focused window" call: the hold's commit
// goes through wm_raise/wm_set_minimized, which focus and stamp on their own.
// (wm_touch_focus lived here until the switcher; its whole purpose was to put
// back a recency stamp that raise-as-feedback kept taking, and nothing raises
// during a hold any more.)
size_t wm_recency_ids(uint32_t *ids, size_t max);
#define ALTTAB_RING_MAX 16   // the most a snapshot holds; the cycle covers the top sixteen

// Deliver an event and wake its waiter; event_queue.h defines overflow policy.
void wm_deliver_event(window_t *w, const input_event_t *ev);
// Caller holds kGuiLock through publication and this broadcast.
void wm_appearance_changed(uint64_t generation);

// Pop for the owner side; false when empty.
bool wm_pop_event(window_t *w, input_event_t *out);
// Is anything queued? The peek-wait's question (gui_event_wait with no out).
static inline bool wm_has_event(const window_t *w)
{
    return gui_event_queue_pending(&w->event_queue);
}

// What one wm_composite did, for /sys/gui.
typedef struct {
	uint64_t painted;   // pixels the background and the windows wrote
	bool stopped;       // the claim walk stopped early and the old painter took the rest
	bool fault;         // the pieces did not add up to the rectangle: a geometry bug
} wm_composite_result_t;

// Paint `damage` (screen coords, on the screen) into the backbuffer, each
// pixel by the one layer that can be seen there: the topmost window over it
// (chrome + content) or, under no window, `background` (OCCLUSION.md). The
// claim walk (visible.h) splits `damage` into the piece each window owns;
// when it stops early, what it left is painted the old way, the background
// and then every window touching it bottom-up, and `stopped` says so. The
// band, the switcher and the cursor above are the compositor's business.
wm_composite_result_t wm_composite(surface_t *backbuffer, const surface_t *background, rect_t damage);

// Paint `w` into `dst`, whose coordinates are the screen's, inside `view`
// (which lies within `dst`): what wm_composite does for a piece `w` owns,
// with whatever decoration is installed. Answers whether that decoration
// painted the titlebar (false: the plain one, or none). `w` need not be in
// the z-list, which is what lets test_window_opacity paint windows nobody
// sees. Caller holds kGuiLock.
bool wm_paint_window(surface_t *dst, const window_t *w, rect_t view);

// The part of `screen_rect` no window above `w` covers: what a publish of
// it can change on the glass. Writes the pieces to `out` (room for `max`, at
// least 1) and answers how many; more than `max` become one, their bounding
// box. 0 means none of it can be seen, which is also the answer for a
// minimized `w`. Caller holds kGuiLock.
size_t wm_visible_damage(const window_t *w, rect_t screen_rect, rect_t *out, size_t max);

// Is this screen rect completely hidden behind ONE window above `w`? The
// cover sweep's question. Caller holds kGuiLock.
bool wm_rect_is_occluded(const window_t *w, rect_t screen_rect);

// Recompute GUI_WINDOW_COVERED for every window and announce each flip with
// a COVERED/UNCOVERED event. kGuiLock held. Cheap enough to run every
// compositor frame (a dozen windows, each asked about the ones above it).
void wm_cover_sweep_locked(void);

// Frame requests (FRAME_CLOCK.md § 6), kGuiLock held, both judged by the
// cover sweep's last verdict. How many windows want a frame, shown and
// covered; and the answer: `answer` delivered to every shown window whose
// request was made before epoch `before` (the frame's pass), its request
// cleared; a covered one is left wanting (counted in *held_back), and a
// later request waits for the next frame. Returns how many were answered.
void wm_frame_waiters_locked(uint32_t *shown, uint32_t *covered);
uint32_t wm_frame_answer_locked(const input_event_t *answer, uint64_t before, uint32_t *held_back);

// Four-sided geometry is derived from the current immutable decoration.
// Call under kGuiLock, including sizing at the client boundary.
os64_decor_insets_t wm_decoration_insets(uint32_t flags);
uint32_t wm_decoration_min_width(uint32_t flags);
uint32_t wm_decoration_hit(const window_t *, int32_t x, int32_t y);
uint32_t wm_decoration_disabled(const window_t *);
void wm_decoration_state(window_t *, uint32_t hover, uint32_t pressed);
void wm_decoration_action(window_t *, uint32_t action, uint64_t tick);
bool wm_set_decoration(const os64_decor_view_t *view, void **retired);
uint32_t wm_titlebar_color(bool active);
uint32_t wm_border_color(bool active);
static inline int32_t wm_chrome_top(uint32_t flags)
{ return wm_decoration_insets(flags).top; }
static inline int32_t wm_border_width(uint32_t flags)
{ return wm_decoration_insets(flags).left; }

// Where the content area sits on screen (for event coordinate translation
// and publish-rect mapping).
static inline rect_t wm_content_rect_on_screen(const window_t *w)
{
    return (rect_t){
        w->frame.x + wm_border_width(w->flags),
        w->frame.y + wm_chrome_top(w->flags),
        (int32_t)w->content.width,
        (int32_t)w->content.height,
    };
}

// Titlebar presence is semantic, independent of a particular font height.
static inline bool wm_has_titlebar(uint32_t flags)
{ return !(flags & (GUI_WINDOW_DESKTOP | GUI_WINDOW_NO_DECORATIONS | GUI_WINDOW_FULL_SCREEN)); }
static inline bool wm_point_in_titlebar(const window_t *w, int32_t x, int32_t y)
{
    return wm_has_titlebar(w->flags) && rect_contains_point(
        (rect_t){w->frame.x, w->frame.y, w->frame.w, wm_chrome_top(w->flags)}, x, y);
}

// Toggle between the configured decoration and the 1px bare frame. Ordinary
// content retains its size/position subject to titlebar reachability; maximized
// frames stay screen-sized and refuse a toggle that violates content minima.
void wm_set_decorated(window_t *w, bool decorated);

// Maximize to the screen, or restore the remembered frame when its size
// fits the current limits without clamping; otherwise keep it maximized. See
// GUI_WINDOW_MAXIMIZED. Goes through wm_resize, so the owner gets its
// resize event exactly as it would for a drag.
void wm_set_maximized(window_t *w, bool maximized);

// Apply initial maximized geometry after installing the client canvas,
// preserving wm_create's stacking and focus decisions. Caller holds kGuiLock.
void wm_maximize_at_birth(window_t *w);

// Hide from the glass, or bring back (restored = raised + focused). See
// GUI_WINDOW_MINIMIZED.
void wm_set_minimized(window_t *w, bool minimized);

// Enter or leave full screen (GUI_WINDOW_FULL_SCREEN), the one door for the
// client call and Ctrl+Alt+F. Entering asks that the window is ordinary
// (not the desktop, not a popup), that it or a popup it owns has focus and
// the glass is the desktop's, and that the screen fits its minimum and its
// reservation; leaving always succeeds. Either edge goes through wm_resize
// (one WINDOW_RESIZE when the size changed), posts the coalesced
// WINDOW_FULL_SCREEN event and sets blank_until_publish. Asking for the
// state it is already in is WM_FULL_SCREEN_DONE and changes nothing.
// `by_chord` says who asked, for /sys/gui's counts only.
typedef enum {
	WM_FULL_SCREEN_DONE,
	WM_FULL_SCREEN_DECLINED,    // the desktop or a popup
	WM_FULL_SCREEN_UNFOCUSED,   // neither it nor its popup has focus, or a text terminal holds the glass
	WM_FULL_SCREEN_NO_FIT,      // the screen is under its minimum or over its reservation
} wm_full_screen_result_t;
wm_full_screen_result_t wm_set_full_screen(window_t *w, bool on, bool by_chord);

// /sys/gui's full-screen line, under kGuiLock: the window ranked above
// every band now (0: none) and since when, and the edges since boot.
typedef struct {
	uint32_t front_id;
	uint64_t front_owner;
	uint64_t front_since_tick;   // when it last took band 3
	uint32_t full_screen_now;    // windows full screen now, front or not
	uint64_t entered, entered_by_chord;
	uint64_t left, left_by_chord, gone;   // gone: destroyed while full screen
	uint64_t blank_ends;                  // black edges ended by a publish
	uint64_t blank_fills;                 // of them, by a partial publish: the content filled black first
	uint64_t blank_fill_worst_us;         // that fill's longest, under kGuiLock
} wm_full_screen_status_t;
void wm_full_screen_status(wm_full_screen_status_t *out);
// The same, taking kGuiLock itself (gui_client.c), for /sys/gui.
void gui_full_screen_status(wm_full_screen_status_t *out);

// A publish of `local` (content coordinates) is about to copy its pixels:
// end the window's black edge if it has one (window_t.blank_until_publish)
// and say so. Any publish of pixels ends it, so a program that publishes in
// pieces is never left black; one that covers less than the whole content
// would uncover the rest of it, the old picture at the old layout, so that
// rest is filled black first, timed for /sys/gui (one fill under the lock,
// at an edge and not again until the next). Under kGuiLock.
bool wm_full_screen_blank_end(window_t *w, rect_t local);

// Hidden from the glass? The one test composite, hit-testing and occlusion
// all ask, so they cannot disagree about what "hidden" means.
static inline bool wm_is_hidden(const window_t *w)
{
    return (w->flags & GUI_WINDOW_MINIMIZED) != 0;
}

#endif // GUI_WINDOW_H
