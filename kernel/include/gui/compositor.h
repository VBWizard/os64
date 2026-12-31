#ifndef GUI_COMPOSITOR_H
#define GUI_COMPOSITOR_H

#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>

// The GUI is an optional subsystem, like AHCI/NVMe: the OS runs fully without
// it. Enabled via the GUI kernel cmdline flag; when off, nothing GUI-related
// is initialized and boot behavior is identical to a pre-GUI kernel.
extern bool kEnableGUI;

// Create and submit the compositor kernel task ("/guicomp") and, later, the
// demo app tasks. Called from kernel_init() after post-boot tests, only when
// kEnableGUI is set.
void gui_start(void);

// Where the compositor will be pinned: a CPU number, or THREAD_NO_AFFINITY.
// kernel_init uses this to route the input IRQs (1, 12) at the same core,
// so a keystroke or mouse packet ends the compositor's hlt-wait directly
// instead of waiting for a scheduler pass. Decided from boot facts alone,
// so it gives the same answer before gui_start as after.
uint64_t gui_compositor_affinity(void);

// The frame clock's nudge (FRAME_CLOCK.md § 9): new damage, input or a
// return to the screen calls it, and when the compositor is halted with the
// clock stopped, its CPU is interrupted so the halt ends now, not at the
// lease. Takes no lock: callable under kGuiLock, under the input queue's
// lock, and from interrupt handlers. A burst costs one interrupt (the first
// call takes the flag that says the compositor is halted).
void gui_frame_nudge(void);

// A window's frame request arrived (gui_frame_request, under kGuiLock): it
// is counted in /sys/gui's frame requests, and the compositor counts it
// among its work until its next pass has seen the waiters, so a stopped
// compositor starts its clock, and nudges it.
void gui_frame_request_arrived(void);
// A plane's wait that may be shown arrived (plane.c, under kGuiLock): the
// same start and nudge, uncounted (a plane's frames are counted on its own
// /sys/gui line).
void gui_frame_wait_arrived(void);

// The compositor's pass epoch, under kGuiLock: it moves on at each pass's
// count of waiters, and a request is stamped with it, so a frame answers
// only requests made before its pass (wm_frame_answer_locked).
uint64_t gui_frame_epoch_locked(void);

// What the frame clock is doing, for /sys/gui. `restart` starts the
// since-read times again. The counts live with the compositor's
// (gui_lock_counts); this is the clock's state, place and times.
typedef struct {
	const char *off_why;        // NULL while the clock is on
	bool running;               // else stopped
	const char *stop_why;       // why it is stopped
	bool free;                  // running without a beam
	uint32_t cpu;               // the compositor's CPU
	bool reserve_dial;          // /sys/gui's `reserve on|off`
	bool reserve_applies;       // enough CPUs for the reservation at all
	bool reserved;              // in force now
	uint32_t lead_us;           // the lead in use
	uint64_t running_us, stopped_us, starts;
	uint64_t running_since_read_us, stopped_since_read_us, starts_since_read;
	uint64_t frame_wake_fires, cut_fires, lease_fires;   // timer fires on its CPU, since boot
	uint64_t stalls, stall_longest_us;        // the stall tripwire's episodes, since boot
	// Frame requests (FRAME_CLOCK.md § 6), clock on or off: made, answered,
	// and held back (a frame that ended while a waiting window was covered,
	// one per window per frame); the frame number; who waits now.
	uint64_t fr_requests, fr_answered, fr_held_back, fr_number;
	uint32_t fr_waiting_shown, fr_waiting_covered;
} gui_frame_clock_status_t;
void gui_frame_clock_status(gui_frame_clock_status_t *out, bool restart);

// The stall tripwire (FRAME_CLOCK.md § 8): from the BSP's pass, once a
// tick, with the scheduler's queue lock held. Logs an episode of more than
// half a second with damage owed and nothing shown, or with work to do and
// the compositor's loop standing still; never acts on one.
void gui_frame_clock_watch_locked(void);

// A line written to /sys/gui: `reserve on` or `reserve off` (the
// reservation's dial), or `stall <ms>`, 1 to 5000 (the compositor stands
// still once, which is how the stall tripwire is proved). 0 if taken.
long gui_frame_clock_command(const char *line, size_t length);

// The compositor daemon thread body (task_create name-matches "/guicomp" to
// this, same recipe as logd/kworker). daemon=true means loop forever.
bool guicomp_thread(bool daemon);

#include "gui/gui_types.h"

// Mark a screen-space rectangle as needing recomposite+flush. Safe to call
// from any thread context (takes the GUI lock); NOT from IRQ handlers.
void gui_damage_add(rect_t screen_rect);

// Panic path: unseat the compositor with a single lock-free store so its
// flushes stop and panic text renders raw on the framebuffer. Safe from ANY
// context.
void gui_emergency_disable(void);

// A window is about to be freed — drop any interactive grab that names it.
// Called by wm_destroy under kGuiLock, which makes it the ONE place a dying
// window can undo the compositor's pointer to it.
//
// This closes a hole that predates resize and was never reachable by accident
// only because nothing had ever died mid-gesture: the drag state held a raw
// window_t*, and a task exiting while the user held its titlebar (a `kill`
// from another VT is all it takes) left the next MOUSE_MOVE calling wm_move on
// freed memory. A write, not a fault — the lazy-HHDM tripwire would not have
// caught it, since the kmalloc'd window_t stays mapped until it is reused.
struct window;
void gui_grab_release(const struct window *w);

// End parent gestures before a modal child takes input. Keep release
// ownership and let pointer reconciliation report the hover transition.
void gui_block_parent(const struct window *w);

// Cancel controls for w (NULL selects the current control gesture), clear
// their visual state, and retain consumed edges until release. kGuiLock held.
void gui_cancel_decoration(const struct window *w);

// Cancel the WM resize outline under kGuiLock, retaining the WM's mouse grab
// through the remaining button releases. Client grabs and moves are unaffected.
// Used when size constraints change or the resize target is destroyed.
void gui_cancel_resize(const struct window *w);
// Finish applied moves, cancel resize outlines and drain releases under kGuiLock.
void gui_decoration_changed(void);
// Finish/cancel a gesture on this window before an automatic WM adjustment.
// Caller holds kGuiLock; unrelated windows' gestures are left alone.
void gui_geometry_changing(const struct window *w);

// ── VT8 glass ownership (the VT8 chapter in GRAPHICS.md, 2026-08-19) ────────
// True once gui_start has seated the compositor as VT8's shell. Stays false
// for the machine's whole life on a boot without the GUI flag — VT8 is then
// an ordinary text terminal.
bool gui_vt8_seated(void);
// The one predicate everything paints by: seated AND VT8 focused. tty.c's
// projection and keyboard.c's input fork read it; the compositor's flush
// loop is gated on it.
bool gui_owns_glass(void);
// The backbuffer, the canonical screen image (GRAPHICS.md invariant 1), or
// NULL before the compositor has allocated it — on a boot without the GUI,
// that is forever. Its pixels live for the life of the machine once
// allocated; /dev/glass reads them (gui/glass.h).
const surface_t *gui_backbuffer(void);
// tty_focus's handoff INTO the GUI: one lock-free store and the frame
// clock's nudge, which takes no lock either (both safe from the keyboard
// IRQ, where VT switches happen); the compositor converts it to a
// full-screen repaint on its next frame.
void gui_vt8_focus_gained(void);

// The window census, locked and safe to call from anywhere in thread context
// — /sys/gui's supplier. Answers 0/0 when the GUI is off, so a caller needs
// no kEnableGUI check of its own. See wm_census_locked for why the byte count
// is worth publishing at all.
void gui_census(uint32_t *windows, uint64_t *surface_bytes);

// Task-lifecycle hook: destroy every window the dying task still owns,
// BEFORE its pages are torn down — GRAPHICS.md's ownership rule, "windows
// die before pages, always, on every exit path". Called from task.c's exit
// teardown (windows vanish when the app dies, not when it is buried) and
// again from task_destroy as belt-and-suspenders for any path that buries
// without a clean exit. Idempotent — the second call finds nothing — and a
// free no-op when the GUI is off or the task never made a window. Takes
// kGuiLock; GUI state is upper-half, so this is safe under any CR3.
//
// Takes the TASK, not just its id, since the surface pivot: a task-backed
// canvas is mapped in the dying task's own page tables, and giving those
// pages back (nothing else records them — they are deliberately not VMAs)
// needs the pml4v to unmap from. Must therefore run while the address
// space is still intact — which both call sites already guarantee.
struct task;
void gui_task_destroy_windows(struct task *t);

// Alt+F4's second press: SIGTERM the task that owns a window which ignored
// its close request. The caller excludes owned popups and desktop windows.
// Runs OUTSIDE kGuiLock (it takes scheduler locks).
// Kernel-thread owners are refused. See gui_client.c.
void gui_window_terminate_owner(uint64_t owner);

#endif // GUI_COMPOSITOR_H
