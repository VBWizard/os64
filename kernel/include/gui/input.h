#ifndef GUI_INPUT_H
#define GUI_INPUT_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

#include "os64/gui.h"   // the ring-3 names these constants must keep matching
#include "os64/mouse.h"

// Unified input event queue — layer 2 of the GUI.
//
// One ring carries keyboard AND mouse events in arrival order, so the
// compositor sees a single interleaved timeline (a click can't jump ahead of
// the keystroke that preceded it). Device drivers and /dev/glass produce
// events; the compositor's frame loop consumes them.
//
// HARD RULE for producers: IRQ handlers enqueue or update deferred text-VT
// scroll state, without painting. They must never wake
// threads (scheduler_wake_task_waiter -> scheduler_trigger does sti/hlt,
// which is fatal in IRQ context). The compositor polls each frame instead.

typedef enum input_event_type
{
    INPUT_EVENT_KEY_DOWN = 1,
    INPUT_EVENT_KEY_UP,
    INPUT_EVENT_MOUSE_MOVE,
    INPUT_EVENT_MOUSE_BUTTON_DOWN,
    INPUT_EVENT_MOUSE_BUTTON_UP,
    // The WM sends content-size changes to the window's queue for layout and
    // repaint, covering gestures and automatic adjustments. Sharing the event
    // loop with input avoids a separate geometry channel. This record does
    // not pass through the device-input ring consumed by the compositor.
    INPUT_EVENT_WINDOW_RESIZE,
    // Synthesized like RESIZE (2026-08-23): the user asked for this window
    // to go away (Alt+F4). It is a REQUEST, delivered to the owner, because
    // the window is the app's — an editor with unsaved work gets to say so.
    // The window system never closes a window itself; what it does if the
    // request is ignored is escalate (Alt+F4 again = SIGTERM to the task)
    // for windows without a popup owner. Owned popups repeat the request
    // without risking the document in their task.
    INPUT_EVENT_WINDOW_CLOSE,
    // Synthesized (2026-08-25, the root-menu slice): keyboard focus arrived
    // at, or left, this window. GRAPHICS.md § Event delivery had already
    // filed "focus" under events — a fact about a WINDOW, told to the app
    // that owns it. The first customer is a popup menu, which must vanish
    // the moment you click somewhere else, and "somewhere else" is exactly
    // a focus change it cannot otherwise see. `focus.sibling` says whether
    // the other party belongs to the SAME task: a cascade's child taking
    // focus from its parent is not "somewhere else", and without that bit
    // every submenu click would dismiss the menu that opened it.
    INPUT_EVENT_WINDOW_FOCUS,
    // Synthesized by wm_cover_sweep_locked when a window's COVERED flag
    // flips. The flag is the state; these only say it changed.
    INPUT_EVENT_WINDOW_COVERED,
    INPUT_EVENT_WINDOW_UNCOVERED,
    INPUT_EVENT_POINTER_STATE,
    INPUT_EVENT_APPEARANCE,
    INPUT_EVENT_MOUSE_WHEEL,
    INPUT_EVENT_DOORBELL,
    INPUT_EVENT_SETTINGS,
    INPUT_EVENT_INPUT_LOST,
    INPUT_EVENT_WINDOW_PLACEMENT,
    INPUT_EVENT_WINDOW_PIN_CHANGED,
    // The answer to a frame request (FRAME_CLOCK.md § 6); coalesced outside
    // the ring, as the doorbell is.
    INPUT_EVENT_FRAME,
    // The window entered or left full screen (wm_set_full_screen); no
    // payload, coalesced outside the ring so a full queue cannot lose it.
    INPUT_EVENT_WINDOW_FULL_SCREEN,
    INPUT_EVENT_ACTIVATE,
} input_event_type_t;

_Static_assert(INPUT_EVENT_ACTIVATE == OS64_GUI_EVENT_ACTIVATE, "event ABI: activation");
_Static_assert(INPUT_EVENT_WINDOW_RESIZE    == OS64_GUI_EVENT_WINDOW_RESIZE,    "event ABI: resize");
_Static_assert(INPUT_EVENT_WINDOW_CLOSE     == OS64_GUI_EVENT_WINDOW_CLOSE,     "event ABI: close");
_Static_assert(INPUT_EVENT_WINDOW_FOCUS     == OS64_GUI_EVENT_WINDOW_FOCUS,     "event ABI: focus");
_Static_assert(INPUT_EVENT_WINDOW_COVERED   == OS64_GUI_EVENT_WINDOW_COVERED,   "event ABI: covered");
_Static_assert(INPUT_EVENT_WINDOW_UNCOVERED == OS64_GUI_EVENT_WINDOW_UNCOVERED, "event ABI: uncovered");
_Static_assert(INPUT_EVENT_POINTER_STATE == OS64_GUI_EVENT_POINTER_STATE, "event ABI: pointer state");

_Static_assert(INPUT_EVENT_APPEARANCE == OS64_GUI_EVENT_APPEARANCE, "event ABI: appearance");
_Static_assert(INPUT_EVENT_MOUSE_WHEEL == OS64_GUI_EVENT_MOUSE_WHEEL, "event ABI: wheel");
_Static_assert(INPUT_EVENT_SETTINGS == OS64_GUI_EVENT_SETTINGS, "event ABI: settings");
_Static_assert(INPUT_EVENT_INPUT_LOST == OS64_GUI_EVENT_INPUT_LOST, "event ABI: input loss");
_Static_assert(INPUT_EVENT_DOORBELL == OS64_GUI_EVENT_DOORBELL, "event ABI: doorbell");
_Static_assert(INPUT_EVENT_WINDOW_PLACEMENT == OS64_GUI_EVENT_WINDOW_PLACEMENT, "event ABI: placement");
_Static_assert(INPUT_EVENT_WINDOW_PIN_CHANGED == OS64_GUI_EVENT_WINDOW_PIN_CHANGED, "event ABI: pin state");
_Static_assert(INPUT_EVENT_FRAME == OS64_GUI_EVENT_FRAME, "event ABI: frame");
_Static_assert(INPUT_EVENT_WINDOW_FULL_SCREEN == OS64_GUI_EVENT_WINDOW_FULL_SCREEN, "event ABI: full screen");

// Mouse button bit positions (in `buttons`, and named in `button` for the
// BUTTON_DOWN/UP events). These numbers are ABI — they ride out to ring 3 in
// every mouse event — so os64/gui.h publishes the same three under their
// public names and the static-asserts below stop the two copies from ever
// drifting apart (the log.c/klog_format.h precedent: a mismatch stops the
// build instead of lying to a client).
#define INPUT_MOUSE_BUTTON_LEFT   0
#define INPUT_MOUSE_BUTTON_RIGHT  1
#define INPUT_MOUSE_BUTTON_MIDDLE 2

_Static_assert(INPUT_MOUSE_BUTTON_LEFT   == OS64_GUI_MOUSE_LEFT,   "mouse button ABI: left");
_Static_assert(INPUT_MOUSE_BUTTON_RIGHT  == OS64_GUI_MOUSE_RIGHT,  "mouse button ABI: right");
_Static_assert(INPUT_MOUSE_BUTTON_MIDDLE == OS64_GUI_MOUSE_MIDDLE, "mouse button ABI: middle");

typedef struct input_event
{
    uint8_t type;   // input_event_type_t
    union {
        struct {
            char    ascii;      // 0 when the key has no glyph (modifiers etc.)
            uint8_t scancode;   // PS/2 set-1 make code
            uint8_t modifiers;  // keyboard_modifiers_t bitmask at event time
        } key;
        struct {
            int32_t x, y;       // cursor position, screen coords (filled by
                                // unified input position tracking)
            int16_t dx, dy;     // motion pixels, or signed notches for WHEEL
            uint8_t buttons;    // current button state bitmask
            uint8_t button;     // for BUTTON_DOWN/UP: which button changed
            uint8_t modifiers;  // keyboard_modifiers_t bitmask at event time
                                // (2026-08-19) — the pointer's view of the
                                // keyboard, so a Ctrl+Alt drag can be
                                // recognized from a mouse packet alone
                                // instead of the compositor keeping its own
                                // shadow copy of modifier state and drifting
                                // out of sync with it after a VT switch.
        } mouse;
        struct {
            int32_t w, h;       // the NEW content size, in pixels
        } resize;
        struct {
            uint8_t gained;     // 1 = focus arrived here, 0 = it left
            uint8_t sibling;    // 1 = the other window is owned by the same task
            uint16_t other_handle; // same-task party at delivery; 0 otherwise
        } focus;
        struct {
            int32_t x, y;
            uint8_t inside;
        } pointer;
        struct {
            // Split words preserve the event union's four-byte ABI alignment.
            uint32_t generation_lo, generation_hi;
        } appearance;
        struct {
            uint32_t mask;
        } doorbell;
        struct {
            int32_t x, y;
            uint32_t width, height, changed;
        } placement;
        struct {
            // Split words, as appearance's (OS64_GUI_EVENT_FRAME says what
            // each means).
            uint32_t number_lo, number_hi;
            uint32_t blank_lo, blank_hi;
            uint32_t period_ns;
        } frame;
    };
    uint64_t tick;  // enqueue ticks; zero for synthesized INPUT_LOST
} input_event_t;

// Called by gui_start(). Before this, GUI events are discarded; text-VT
// wheel scrolling works independently of the compositor.
void input_init(void);

// One pointing device's held buttons and relative-motion preferences. Each
// mouse driver and each /dev/glass view owns one and passes it with each packet. A button is down while ANY
// source holds it (X's core pointer), so a DOWN edge is the first holder's
// press and an UP edge the last holder's release: a local mouse moving with
// no buttons cannot end a remote viewer's drag, nor the reverse. The owner
// serializes calls for its own source; input.c's lock covers the rest.
typedef struct input_pointer_source
{
	uint8_t buttons;   // Logical buttons currently held by this source.
	uint8_t raw_buttons;
	bool right_primary; // Latched until the physical button chord is released.
	uint16_t settings_slot; // One-based registry slot; zero uses defaults.
	uint32_t speed;
	int32_t fraction_x, fraction_y;
	char settings_key[OS64_MOUSE_KEY], settings_name[OS64_MOUSE_NAME];
} input_pointer_source_t;

// Drivers register a stable identity once the source is live. Registration is
// idempotent; a full registry retries on relative input after Forget frees a slot.
// Unregister releases held buttons and preserves saved preferences.
void input_pointer_register(input_pointer_source_t *, const char *key, const char *name);
void input_pointer_unregister(input_pointer_source_t *);
int input_mouse_snapshot(void *out, size_t capacity);
int input_mouse_apply(const void *command, size_t length);

// Producer side (IRQ-safe state updates, no painting or task wakeups).
void input_inject_key(char ascii, uint8_t scancode, uint8_t modifiers, bool pressed);
// wheel is signed notches, positive down. A GUI packet queues its wheel
// after movement and button edges, under the same lock.
void input_inject_mouse(input_pointer_source_t *src, int16_t dx, int16_t dy,
                        uint8_t buttons, int16_t wheel);
// The pointer at an ABSOLUTE position (clamped to the screen) — /dev/glass's,
// whose viewer says where rather than how far. Same events as a mouse.
void input_inject_pointer(input_pointer_source_t *src, int32_t x, int32_t y, uint8_t buttons);
// Lift every button `src` holds, where the pointer is: a source going away.
void input_release_pointer(input_pointer_source_t *src);

// Consumer side (compositor only). Returns false when the queue is empty.
bool input_pop(input_event_t *out);

// Lock-free peek: "is anything queued?" — a WAKE-UP HINT for the
// compositor's halt loop, nothing more. A racing producer can flip the
// answer a moment later; the caller must tolerate both a spurious yes and
// a just-missed no (the next timer interrupt bounds the miss).
bool input_pending(void);

#endif // GUI_INPUT_H
