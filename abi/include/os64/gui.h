// os64/gui.h — the GUI boundary, as ring 3 sees it (L0 of LIBDRAW.md).
//
// The GUI syscall boundary is defined here for userland: the
// three structs (rect, surface, input event), the window flags, the error
// values, the color constants, and thin inline wrappers over the raw
// syscalls. The rect is the one struct both sides share outright
// (os64/rect.h). For the others the kernel keeps its own headers
// (gui/gui_types.h, gui/input.h — written dependency-free precisely so this
// day could come), and gui_client.c carries _Static_asserts pinning BOTH
// sides to the same sizes and offsets: if either definition drifts, the
// KERNEL BUILD breaks, not a pixel. (The ext2 superblock plays the same
// trick with its on-disk offsets — a layout that two parties must agree on
// gets a tripwire, not trust.)
//
// Coordinates are CONTENT-local, origin top-left. Color is XRGB8888 (the X
// byte reserved for future alpha). Drawing never crosses the ring — an app
// draws into its mapped canvas and only publish() takes a syscall; that
// cost model is GRAPHICS.md's founding rule ("syscalls carry handles,
// rects, and signals — never pixels").

#ifndef OS64_GUI_H
#define OS64_GUI_H

#include <stdint.h>
#include <stdbool.h>
#include "os64/syscall.h"
#include "os64/syscall_numbers.h"
#include "os64/signal.h"   // OS64_INTERRUPTED — the one answer for "a signal cut your wait short"
#include "os64/rect.h"     // os64_gui_rect_t, shared with the kernel

// ── Errors (gui_client.h's values, verbatim) ────────────────────────────────
#define OS64_GUI_ERR_INVALID_HANDLE  (-1)
#define OS64_GUI_ERR_NO_RESOURCES    (-2)
#define OS64_GUI_ERR_BAD_ARGS        (-3)
#define OS64_GUI_ERR_BUSY            (-7) // child windows or another event waiter
#define OS64_GUI_ERR_BELOW_MINIMUM   (-9)
#define OS64_GUI_ERR_ABOVE_CAPACITY  (-10)
#define OS64_GUI_ERR_SCREEN_FIT      (-11)
#define OS64_GUI_ERR_NOT_FOCUSED     (-8) // owned popup parent lost focus
// A blocking wait (os64_gui_event_wait) cut short by a signal. NOT a GUI
// error of its own: it is THE system-wide sentinel, OS64_INTERRUPTED, because
// the signal contract promises every interrupted blocking call answers the
// same value and a program written to that contract must not have to know
// which subsystem it was waiting on. Was -6 until Codex #29 rd19, with
// NOT_RUNNING on -4 — so a GUI program checking for OS64_INTERRUPTED would
// have read "no desktop" instead.
#define OS64_GUI_ERR_INTERRUPTED     OS64_INTERRUPTED
#define OS64_GUI_ERR_NOT_OWNER       (-5)   // exists, and is none of your business
#define OS64_GUI_ERR_NOT_RUNNING     (-6)   // boot without the GUI flag — treat as SKIP (was -4; moved for the sentinel above)

// ── Window flags ────────────────────────────────────────────────────────────
#define OS64_GUI_WINDOW_NO_DECORATIONS  (1u << 0)   // no titlebar; 1px border stays (honored since 2026-08-23)
// Creation dimensions may name content directly; the WM adds current chrome
// atomically. Legacy calls keep their outer-frame interpretation.
#define OS64_GUI_CREATE_CONTENT_SIZE (1ull << 32)
// With CONTENT_SIZE, clamp the requested content and position so its frame
// fits the screen, using the same locked decoration snapshot as creation.
#define OS64_GUI_CREATE_FIT_SCREEN (1ull << 33)
// Opt in to a canvas reserved at birth content size, for borderless pinned
// menus. Larger menus require a replacement window. Omit this for resizable
// applications such as a pinned, borderless clock. Create-only, not readback.
#define OS64_GUI_CREATE_POPUP_CAPACITY (1ull << 34)
// Start maximized, retaining the requested normal rectangle for Restore.
// Ordinary unowned windows only; applied before the initial surface is read.
// Preserves START_UNFOCUSED's creation-time focus behavior.
#define OS64_GUI_CREATE_MAXIMIZED (1ull << 35)
// One primary window per executable name. A repeat launch requests activation
// of the existing primary and returns OS64_GUI_ERR_BUSY.
#define OS64_GUI_CREATE_PRIMARY (1ull << 36)
// A decorated modal child supplies a same-task owner handle. It shares
// the parent's pin, minimization and switcher entry. Background questions
// open immediately above their parent without taking focus.
#define OS64_GUI_CREATE_MODAL (1ull << 37)
// An owned popup is born and focused atomically only while this same-task
// parent remains focused. Zero retains unowned creation behavior. Owner bits
// are create-only; readback flags do not contain them. START_UNFOCUSED with
// a nonzero owner is refused. Destroy an owner's children before the owner.
#define OS64_GUI_CREATE_OWNER_SHIFT 48
#define OS64_GUI_CREATE_OWNER_MASK (0xffffull << OS64_GUI_CREATE_OWNER_SHIFT)
#define OS64_GUI_WINDOW_TITLE_UTF8 (1u << 8) // W1 title text; legacy titles remain Latin-1
#define OS64_GUI_WINDOW_HAS_SETTINGS (1u << 9) // opt in to the Settings titlebar action
// Independent frame policies. NO_RESIZE blocks interactive sizing while
// retaining application sizing and automatic layout. NO_MAXIMIZE also
// excludes maximized birth. Modal ownership does not imply either policy.
#define OS64_GUI_WINDOW_NO_MAXIMIZE (1u << 11)
#define OS64_GUI_WINDOW_NO_RESIZE   (1u << 12)
#define OS64_GUI_WINDOW_START_UNFOCUSED (1u << 1)   // born on top, declines focus
#define OS64_GUI_WINDOW_PINNED           (1u << 2)   // born in the always-on-top band

// NO_DECORATIONS together with PINNED **at create** says POPUP — a menu, a
// cascade, a tooltip. The WM latches that at birth, and such a window
// DECLINES the chrome verbs (maximize, minimize, show-titlebar): a menu
// filling the screen could not dismiss itself, because dismissal is
// focus-loss and nothing would be left to click. Move and resize are
// unaffected. Setting or clearing either flag LATER changes nothing — a
// borderless window you pin afterwards keeps every verb it had.
// THE DESKTOP BAND: born at the BOTTOM of the z-list, where nothing can get
// beneath it. This is what lets a desktop shell be an ordinary ring-3
// program — the same arrangement X11 has always had, where the server owns
// the root window and the thing drawing your wallpaper is just a client.
//
// THE WHOLE CONTRACT (Codex #31 rd4 caught an earlier "and NOTHING ELSE"
// that the next sentences contradicted). A desktop window:
//   - lives in the bottom z-band; nothing can be placed beneath it;
//   - has NO CHROME — no titlebar and no border, whatever its decoration
//     bit says; its frame IS its canvas (os64_gui_frame_for_content agrees);
//   - is still focusable and still receives keys and clicks, because being
//     the target for a click that lands on no application is half the point
//     (that click is where a root menu and a launcher come from);
//   - is skipped by the Alt+Tab walk (and the first Alt+Tab FROM it lands on
//     the most recently used app);
//   - declines pin, maximize, minimize, the decoration toggle, the chord
//     move/resize gestures and Alt+F4 — Alt+F4 on your desktop is a gesture
//     nobody means. Its owner can still destroy it.
//
// Setting it is not a claim of authority: a second desktop window is legal
// and simply stacks at the bottom too. os64 has no privilege model, and
// inventing one for a stacking hint would be a lock on the wrong door.
//
// The ONE combination refused is DESKTOP together with PINNED, which asks to
// be at the bottom and the top at once. create() answers BAD_ARGS rather than
// picking a winner — see gui_client.c for why silently resolving it was worse
// than refusing.
#define OS64_GUI_WINDOW_DESKTOP          (1u << 5)   // born in the bottom band

// ── Chrome, and how to size a window for the picture you want to show ───────
//
// os64_gui_window_create takes FRAME dimensions — the outside of the window,
// chrome included. Your canvas is what is LEFT after the WM takes its border
// and titlebar, so asking for a 200x150 frame gets you a 198x129 canvas, and
// a 200x150 image drawn into it loses two columns and twenty-one rows.
//
// These constants describe the compiled fallback, not installed decorations.
// Use os64_gui_window_create_content for an exact content-size request.
#define OS64_GUI_BORDER_WIDTH     1
#define OS64_GUI_TITLEBAR_HEIGHT  20

// The smallest canvas a window may have. Create REFUSES anything smaller
// rather than rounding it up, so an app that derives its size from data — an
// image viewer being the obvious one — has to clamp before it asks, or a
// perfectly good 4x4 picture decodes and then cannot be shown.
#define OS64_GUI_MIN_CONTENT      8

// The largest FRAME side create will accept (Codex #30 rd6 — the third
// unpublished WM rule in three rounds, after the chrome and the minimum;
// the question the rd4 note asked has its answer: "what else is the window
// manager keeping to itself?" — this). It is also the memory bound, because
// a window's canvas is reserved at CAPACITY, and the rule is (Codex #30 rd11
// corrected an earlier wording that had it wrong both ways):
//
//     ordinary capacity = min(max(screen, content), wm_dim_max())
//     CREATE_POPUP_CAPACITY = birth content dimensions
//     wm_dim_max() = max(OS64_GUI_WINDOW_DIM_MAX, screen width, screen height)
//
// For ordinary windows: the screen, raised to the content if born larger, and
// never past the ceiling; and since the desktop shell moved to ring 3 the
// ceiling is this constant OR the screen, whichever is larger, so the screen
// is ALWAYS reservable in full (a fullscreen shell on a 5K panel is not
// refused at the door). So a small window on an 800x600 screen reserves
// 800x600 (a resize up to fullscreen costs no allocation), and this constant
// is the floor every app may rely on, not the cap the screen is held to.
// An app that derives a size from data — a viewer with a 5000-pixel image —
// clamps to THE SCREEN before asking (os64_gui_screen_info), and a request
// that fits the screen is never refused for size; on a panel wider than this
// constant it may also ask up to the screen. This constant is what an app
// may rely on WITHOUT asking the screen size. window.c asserts the WM's own
// constant equals this one.
// Popups created with the wrapper reserve birth size; resizing preserves address/pitch
// but cannot grow past that capacity. Create a replacement for a larger menu.
#define OS64_GUI_WINDOW_DIM_MAX   4096

// Legacy fallback-only arithmetic. Kept for source compatibility and fixed
// bare-frame popups; do not use it to size dynamically decorated windows.
static inline void os64_gui_frame_for_content(uint32_t content_w, uint32_t content_h,
                                              uint64_t flags,
                                              uint32_t *frame_w, uint32_t *frame_h)
{
    if (flags & OS64_GUI_WINDOW_DESKTOP) {
        if (frame_w) *frame_w = content_w;
        if (frame_h) *frame_h = content_h;
        return;
    }
    uint32_t top = (flags & OS64_GUI_WINDOW_NO_DECORATIONS)
                       ? OS64_GUI_BORDER_WIDTH : OS64_GUI_TITLEBAR_HEIGHT;
    if (frame_w) *frame_w = content_w + 2u * OS64_GUI_BORDER_WIDTH;
    if (frame_h) *frame_h = content_h + top + OS64_GUI_BORDER_WIDTH;
}

// READ-ONLY state, reported by os64_gui_window_get_state and IGNORED at
// create — gui_window_create masks the flag word down to the CREATION bits
// above, so naming these here cannot let an app claim them at birth.
// They are published because an app SAVING its geometry needs to know it is
// not saving a maximized or minimized frame as its ordinary position.
#define OS64_GUI_WINDOW_MAXIMIZED        (1u << 3)
#define OS64_GUI_WINDOW_MINIMIZED        (1u << 4)
// Nobody can see this window, as of the compositor's last pass: it is
// minimized, or it sits entirely behind one window above it, or a text
// terminal holds the glass. Kernel-tracked, never yours to set. A pass runs
// when there is something to draw or deliver, and a switch TO a text
// terminal makes none, so for a moment either side of such a switch the
// flag can lag it (DEBTS). The frame clock reads it to stop an animation
// nobody is watching (os64_frame_clock_bind); an app with its own loop reads
// it after a WINDOW_COVERED/UNCOVERED event. THIS FLAG IS THE TRUTH and the
// event is only the nudge: a queue is 64 deep and drops the newest when
// full, so an app that trusted the last event it saw could sleep forever.
#define OS64_GUI_WINDOW_COVERED          (1u << 7)
// os64_gui_window_set_full_screen hides chrome and fills the screen.
// While the window or its menu or dialog has focus, the family sits above
// pinned windows. MAXIMIZED retains its previous value. State reports the
// live screen rectangle, so skip saving geometry while this flag is set.
#define OS64_GUI_WINDOW_FULL_SCREEN      (1u << 10)

// Where a window IS and what state it is in — the readback half of create.
//
// x/y/width/height describe the FRAME, in exactly the units
// os64_gui_window_create takes, so a saved state hands straight back to a
// later create with nothing to convert. (get_surface reports the CONTENT
// area, which is the drawing question; this is the placement question.)
typedef struct {
    int32_t  x, y;              // frame origin on screen
    uint32_t width, height;     // frame size, chrome included
    uint32_t flags;             // OS64_GUI_WINDOW_* as they stand right now
} os64_gui_window_state_t;

// The window title's capacity, NUL included (gui/window.h's value, verbatim
// — window.c static-asserts the two stay equal). This is ABI because the
// boundary REFUSES an over-long title with BAD_ARGS rather than truncating
// it — the house convention for every string crossing ring 3 — which makes
// fitting the title the APP's job and this number the app's business.
// (Discovered the honest way, 2026-08-21: `scribe /fat/boot/limine/
// limine.conf` put the whole path in its title and got -3 at the door.)
#define OS64_GUI_TITLE_MAX 32

// ── The shared palette (gui_types.h's values, verbatim) ─────────────────────
#define OS64_GUI_COLOR_BLACK      0xff000000u
#define OS64_GUI_COLOR_WHITE      0xffffffffu
#define OS64_GUI_COLOR_GRAY       0xff808080u
#define OS64_GUI_COLOR_LIGHT_GRAY 0xffc0c0c0u
#define OS64_GUI_COLOR_DARK_GRAY  0xff404040u
#define OS64_GUI_COLOR_RED        0xffcc3333u
#define OS64_GUI_COLOR_GREEN      0xff33aa55u
#define OS64_GUI_COLOR_BLUE       0xff3355ccu
#define OS64_GUI_COLOR_YELLOW     0xffe0c040u
#define OS64_GUI_COLOR_DESKTOP    0xff2a5566u

// ── The three boundary structs ──────────────────────────────────────────────
// The rect is one definition for both sides (os64/rect.h, which the kernel's
// gui_types.h includes). The surface and the input event are layout-locked
// against the kernel's gui_types.h / input.h by the asserts in gui_client.c:
// do not reorder their fields on either side alone.

typedef struct os64_gui_surface
{
    uint32_t *pixels;    // your mapped canvas — draw here, then publish
    uint32_t width;      // in pixels
    uint32_t height;
    // Pixels per row — and NOT the same thing as width. A canvas is mapped at
    // its CAPACITY (see below), so pitch_px is the capacity's width and stays
    // put for the window's whole life while width/height move with the
    // window. Always address a pixel as pixels[y * pitch_px + x]; a canvas
    // whose pitch you assumed was its width draws a beautiful diagonal
    // staircase the first time somebody resizes it.
    //
    // WHY IT WORKS THIS WAY (the resize contract, 2026-08-19): the canvas is
    // reserved and mapped ONCE at capacity, so a resize never moves your
    // pointer and never relocates a pixel — the image you already drew is
    // still exactly where you left it, and the kernel never has to unmap a
    // page out from under a running app. That is the whole reason resizing
    // is cheap here instead of a lifetime problem.
    uint32_t pitch_px;
} os64_gui_surface_t;

// Input event types (input.h's values, verbatim).
#define OS64_GUI_EVENT_KEY_DOWN          1
#define OS64_GUI_EVENT_KEY_UP            2
#define OS64_GUI_EVENT_MOUSE_MOVE        3
#define OS64_GUI_EVENT_MOUSE_BUTTON_DOWN 4
#define OS64_GUI_EVENT_MOUSE_BUTTON_UP   5
// Your content area changed size. Re-fetch geometry with
// os64_gui_window_get_surface (the POINTER is unchanged — only width/height
// move) and repaint the whole thing: the newly exposed strip holds the
// window's background color, not your pixels.
#define OS64_GUI_EVENT_WINDOW_RESIZE     6
// A close request lets the application save, ask or exit. A second
// Alt+F4 within five seconds can terminate the task. For a modal child
// this requires a distinct press while the keyboard close remains unread.
// Owned menus receive repeat requests without escalation.
#define OS64_GUI_EVENT_WINDOW_CLOSE      7
// Keyboard focus arrived at (`focus.gained` = 1) or left (0) this window.
// Focus is what a click, Alt+Tab, or a new window's birth moves — you get
// this for every change that touches one of your windows, and you can
// ignore it. libui cancels interaction on focus loss. A popup menu must
// vanish when you click anywhere else, and a focus change is the only way
// it can see "anywhere else". `focus.sibling` = 1 means the window on the
// other end of the change belongs to YOUR task — a cascade's submenu taking
// focus from its parent — so a menu can tell "the user moved into my own
// submenu" from "the user went elsewhere". `other_handle` identifies the
// same-task other party at delivery, or is zero. Handles can be reused after
// destroy: drain surviving queues after destruction before reusing identities
// in a single-threaded toolkit. This field is not a persistent window ID.
#define OS64_GUI_EVENT_WINDOW_FOCUS      8
// Your window just became invisible / visible again (OS64_GUI_WINDOW_COVERED
// flipped). A NUDGE, not the state: re-read the flag with
// os64_gui_window_get_state before acting on it, because events can be
// dropped and this pair can arrive out of step with a queue that was full.
// The frame clock answers these for any app that uses it; an app with its
// own loop (gterm) uses them to stop painting while it keeps working.
#define OS64_GUI_EVENT_WINDOW_COVERED    9
#define OS64_GUI_EVENT_WINDOW_UNCOVERED  10
// Latest pointer presence and content-local position, coalesced separately
// from the input ring and delivered after queued input. Intermediate boundary
// crossings may collapse; the final snapshot survives a full input queue.
// This updates hover only: it is not a drag motion or a button transition.
#define OS64_GUI_EVENT_POINTER_STATE    11
// Coalesced session generation, independent of input-ring capacity.
#define OS64_GUI_EVENT_APPEARANCE       12
// Wheel notches at the pointer, without changing focus. dy > 0 scrolls down
// (wheel toward the user); dx > 0 scrolls right. Drivers without tilt use 0.
// x/y are content-local, and buttons/modifiers are the packet's state.
#define OS64_GUI_EVENT_MOUSE_WHEEL      13
// Worker notification, coalesced by OR outside the input ring. The mask is
// application-defined; drain the shared work record when this arrives.
#define OS64_GUI_EVENT_DOORBELL         14
#define OS64_GUI_EVENT_SETTINGS         15 // app opens/focuses its settings window
// Ordered input was dropped/evicted. Cancel pressed keys/buttons, drag state
// and partial key decoding. Pending key/mouse records are discarded at this
// notification, so pre-loss presses cannot re-arm clients after their reset.
// Window/control records and coalesced state remain. The first loss precedes
// ring events; repeated loss yields to a retained control between notices.
// Appearance and selected doorbell/placement turns can precede it; no payload.
#define OS64_GUI_EVENT_INPUT_LOST       16
// Completed user move/resize, coalesced by component outside the input ring.
// Frame x/y and content width/height; use only fields named by changed.
// Automatic fitting, maximize/restore and layout changes do not originate it.
#define OS64_GUI_EVENT_WINDOW_PLACEMENT 17
// Pin state changed through the frame, keyboard or client API. No payload;
// query get_state. This hint can be dropped on overflow; reconcile on input loss.
#define OS64_GUI_EVENT_WINDOW_PIN_CHANGED 18
// The display's frame, answering os64_gui_frame_request: the window was
// shown at the end of a frame that reached the glass. Coalesced outside the
// input ring: at most one waits unread, and a newer replaces it.
// `frame.number` counts the display's refreshes, so a rise of more than one
// between two answers means refreshes went by unanswered: a frame held at a
// missed blank, a blank passed over, or a stretch with no frame at all.
// Answers are given only for frames that reached the glass. `frame.blank` is
// micros() at the instant that frame's blank began, the same meaning with
// or without anything copied, so successive answers are a period apart.
// `frame.period_ns` is the refresh period (measured, or the free clock's).
#define OS64_GUI_EVENT_FRAME 19
// The window entered or left full screen, by its program's call or by the
// person's Ctrl+Alt+F. No payload: read OS64_GUI_WINDOW_FULL_SCREEN with
// get_state. Coalesced outside the input ring, so a full queue cannot lose
// it. A size change arrives as WINDOW_RESIZE besides, in the ring. Either
// way, repaint the whole content and publish it: until the window publishes
// it shows black (os64_gui_window_set_full_screen).
#define OS64_GUI_EVENT_WINDOW_FULL_SCREEN 20
// A second primary launch requested activation. Coalesced per window.
#define OS64_GUI_EVENT_ACTIVATE 21
#define OS64_GUI_PLACEMENT_X      (1u << 0)
#define OS64_GUI_PLACEMENT_Y      (1u << 1)
#define OS64_GUI_PLACEMENT_WIDTH  (1u << 2)
#define OS64_GUI_PLACEMENT_HEIGHT (1u << 3)
#define OS64_GUI_PLACEMENT_ALL    15u
_Static_assert(OS64_GUI_EVENT_INPUT_LOST == 16, "input-loss event ABI");
_Static_assert(OS64_GUI_EVENT_MOUSE_WHEEL == 13, "wheel event ABI");
_Static_assert(OS64_GUI_EVENT_FRAME == 19, "frame event ABI");

// Modifier bits (the kernel's keyboard_modifiers_t, verbatim). Carried by
// key events and — since resize — by mouse events too.
#define OS64_GUI_MOD_SHIFT (1u << 0)
#define OS64_GUI_MOD_CTRL  (1u << 1)
#define OS64_GUI_MOD_ALT   (1u << 2)
#define OS64_GUI_MOD_CAPS  (1u << 3)
#define OS64_GUI_MOD_NUM   (1u << 4)
// Not a modifier: WHICH KEYBOARD. Set on every event from a USB (HID)
// keyboard, clear from PS/2. It rides in this byte because the `scancode`
// field means different things on the two paths — PS/2 set-1 make code
// versus HID usage — and a key with no ASCII (an F-key, an arrow) cannot
// be named any other way. Match printable keys by `ascii` and never look
// at this; match F-keys with it (F1 is 0x3B on PS/2 and 0x3A on HID).
#define OS64_GUI_MOD_HID   (1u << 7)

// Mouse buttons: bit positions in `mouse.buttons`, and the value carried in
// `mouse.button` on DOWN/UP. These crossed the boundary from the day mouse
// events did — the number was in every event and its MEANING was kernel-only
// (gui/input.h), so a client comparing `button == 1` was writing a magic
// number and hoping. gterm's right-click paste is the consumer that asked
// (2026-08-21); the kernel static-asserts the two copies agree.
#define OS64_GUI_MOUSE_LEFT   0
#define OS64_GUI_MOUSE_RIGHT  1
#define OS64_GUI_MOUSE_MIDDLE 2

typedef struct os64_gui_event
{
    uint8_t type;
    union {
        struct {
            char    ascii;      // 0 when the key has no glyph
            uint8_t scancode;   // PS/2 set-1 make code
            uint8_t modifiers;
        } key;
        struct {
            int32_t x, y;       // CONTENT-local cursor position
            int16_t dx, dy;     // motion pixels, or signed notches for WHEEL
            uint8_t buttons;    // current button state bitmask
            uint8_t button;     // which button changed (DOWN/UP)
            uint8_t modifiers;  // OS64_GUI_MOD_* at event time
        } mouse;
        struct {
            int32_t w, h;       // the NEW content size
        } resize;
        struct {
            uint8_t gained;     // 1 = focus arrived here, 0 = it left
            uint8_t sibling;    // 1 = the other window is one of your own
            uint16_t other_handle; // same-task party at delivery; 0 otherwise
        } focus;
        struct {
            int32_t x, y;       // content-local; meaningful when inside = 1
            uint8_t inside;     // pointer is over exposed content owned by this window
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
            // Split words preserve the event union's four-byte ABI alignment
            // (OS64_GUI_EVENT_FRAME says what each means).
            uint32_t number_lo, number_hi;
            uint32_t blank_lo, blank_hi;
            uint32_t period_ns;
        } frame;
    };
    uint64_t tick;              // enqueue ticks; zero for synthesized INPUT_LOST
} os64_gui_event_t;

static inline uint64_t os64_gui_appearance_generation(const os64_gui_event_t *ev)
{
    return ((uint64_t)ev->appearance.generation_hi << 32) | ev->appearance.generation_lo;
}

static inline uint64_t os64_gui_frame_number(const os64_gui_event_t *ev)
{
    return ((uint64_t)ev->frame.number_hi << 32) | ev->frame.number_lo;
}

static inline uint64_t os64_gui_frame_blank_us(const os64_gui_event_t *ev)
{
    return ((uint64_t)ev->frame.blank_hi << 32) | ev->frame.blank_lo;
}

// ── L0: the wrappers (thin by doctrine — all logic is kernel-side) ──────────

// Returns a window handle > 0, or a negative OS64_GUI_ERR_*. NOT_RUNNING
// means this boot has no GUI — a well-mannered app treats that as SKIP.
static inline int64_t os64_gui_window_create(const char *title,
                                             int32_t x, int32_t y,
                                             uint32_t w, uint32_t h,
                                             uint64_t flags)
{
    return (int64_t)os64_syscall6(SYSCALL_GUI_WINDOW_CREATE, (uint64_t)title,
                                  (uint64_t)(int64_t)x, (uint64_t)(int64_t)y,
                                  w, h, flags);
}

// Requests content dimensions and interprets title as UTF-8.
static inline int64_t os64_gui_window_create_content(const char *title,
    int32_t x, int32_t y, uint32_t width, uint32_t height, uint64_t flags)
{
    return os64_gui_window_create(title,x,y,width,height,
        flags | OS64_GUI_CREATE_CONTENT_SIZE | OS64_GUI_WINDOW_TITLE_UTF8);
}

// Reject out-of-range handles before packing the owner field.
static inline int64_t os64_gui_modal_create(const char *title, int64_t parent,
    int32_t x, int32_t y, uint32_t width, uint32_t height, uint64_t flags)
{
    if (parent <= 0 || parent > UINT16_MAX || (flags & OS64_GUI_CREATE_OWNER_MASK))
        return OS64_GUI_ERR_BAD_ARGS;
    return os64_gui_window_create_content(title, x, y, width, height,
        flags | OS64_GUI_CREATE_MODAL | ((uint64_t)parent << OS64_GUI_CREATE_OWNER_SHIFT));
}

// Rename an owned window; its titlebar repaints with the new name. The title
// crosses as create's does: OS64_GUI_TITLE_MAX bytes with its NUL, an
// over-long or unreadable one REFUSED (BAD_ARGS) rather than cut, and the
// old title left in place. `flags` is OS64_GUI_WINDOW_TITLE_UTF8 to draw the
// text as UTF-8, or 0 for legacy Latin-1; it replaces the encoding the window
// was created with, and get_state reports the one in force. Any other bit is
// BAD_ARGS. Returns 0, BAD_ARGS, or the per-window INVALID_HANDLE / NOT_OWNER.
static inline int64_t os64_gui_window_set_title(int64_t handle, const char *title,
                                                uint64_t flags)
{
    return (int64_t)os64_syscall3(SYSCALL_GUI_WINDOW_SET_TITLE,
                                  (uint64_t)handle, (uint64_t)title, flags);
}

// BUSY leaves the window intact while it owns a menu or modal child.
static inline int64_t os64_gui_window_destroy(int64_t handle)
{
    return (int64_t)os64_syscall2(SYSCALL_GUI_WINDOW_DESTROY,
                                  (uint64_t)handle, 0);
}

// Fills *out with your canvas: a task-local pointer you draw through at
// memory speed. Geometry is the CONTENT area (frame minus chrome).
static inline int64_t os64_gui_window_get_surface(int64_t handle,
                                                  os64_gui_surface_t *out)
{
    return (int64_t)os64_syscall2(SYSCALL_GUI_WINDOW_GET_SURFACE,
                                  (uint64_t)handle, (uint64_t)out);
}

// damage NULL = the whole content. The kernel snapshots the damage rect
// canvas→content under its lock — the screen only ever shows frames you
// FINISHED (GRAPHICS.md "Atomic frames").
static inline int64_t os64_gui_window_publish(int64_t handle,
                                              const os64_gui_rect_t *damage)
{
    return (int64_t)os64_syscall2(SYSCALL_GUI_WINDOW_PUBLISH,
                                  (uint64_t)handle, (uint64_t)damage);
}

// 1 = event copied out, 0 = queue empty, negative = error.
static inline int64_t os64_gui_event_poll(int64_t handle,
                                          os64_gui_event_t *out)
{
    return (int64_t)os64_syscall2(SYSCALL_GUI_EVENT_POLL,
                                  (uint64_t)handle, (uint64_t)out);
}

// Notify a window owned by this task, including from a worker thread.
// Returns 0 or a negative OS64_GUI_ERR_*; zero mask is BAD_ARGS. Pending
// masks are ORed, survive input-ring overflow, and wake event_wait (also
// its NULL-output form). tick records the latest coalesced ring. This is a
// hint to inspect shared state, not a count or payload queue. Synchronize
// that state separately, and join workers before destroying their window:
// window handles may be reused after destruction.
static inline int64_t os64_gui_event_ring(int64_t handle, uint32_t mask)
{
    return (int64_t)os64_syscall2(SYSCALL_GUI_EVENT_RING,
                                  (uint64_t)handle, mask);
}

// Ask for the display's next frame for an owned window (FRAME_CLOCK.md § 6).
// One-shot: the answer is one OS64_GUI_EVENT_FRAME, at the end of the next
// frame that reaches the glass while the window is shown (a covered window
// is answered once it is shown again), and the program asks again for the
// one after. Asking twice before the answer is one request. Returns 0 when
// asked, or a negative OS64_GUI_ERR_*; an unknown flag is BAD_ARGS.
// OS64_GUI_FRAME_IF_DRAWN asks only if the window has published since its
// last request, and otherwise returns OS64_GUI_FRAME_IDLE and asks nothing:
// a program with nothing new to show is not a frame's customer, and must
// not keep the display's clock running (it sleeps instead).
#define OS64_GUI_FRAME_IF_DRAWN 1u
#define OS64_GUI_FRAME_IDLE     1
static inline int64_t os64_gui_frame_request(int64_t handle, uint32_t flags)
{
    return (int64_t)os64_syscall2(SYSCALL_GUI_FRAME_REQUEST,
                                  (uint64_t)handle, flags);
}

// Take the window's frame answer if one waits, leaving every other event
// queued: 1 with *out filled, 0 when none waits, or a negative
// OS64_GUI_ERR_*. Never blocks. For a pacer inside a program's own event
// loop (libos64's os64_frame_wait), which must not consume the events the
// program's poll is for, and cannot tell from a peek-wait (event_wait with
// NULL) which kind is waiting. A program that reads its queue gets the same
// answer from poll; whichever reads first takes it.
static inline int64_t os64_gui_frame_take(int64_t handle, os64_gui_event_t *out)
{
    return (int64_t)os64_syscall2(SYSCALL_GUI_FRAME_TAKE,
                                  (uint64_t)handle, (uint64_t)out);
}

// Where is my window, and what state is it in? Fills *out with the FRAME
// rect and the live flag word.
//
// THE POINT IS PERSISTENCE. Everything a user does to a window — drag it,
// resize it, Ctrl+Alt+P to pin it, Ctrl+Alt+T to drop the titlebar — happens
// in the window system, and until this call existed an app had no way to
// learn any of it. So it could not save what you had arranged, and every
// launch put the window back where the PROGRAM thought it belonged. Reading
// this at exit and writing it through os64_conf_write is the whole recipe.
static inline int64_t os64_gui_window_get_state(int64_t handle,
                                                os64_gui_window_state_t *out)
{
    return (int64_t)os64_syscall2(SYSCALL_GUI_WINDOW_GET_STATE,
                                  (uint64_t)handle, (uint64_t)out);
}

// Restore and focus within the stacking band. A request on either
// member of a modal pair restores both and focuses the question.
static inline int64_t os64_gui_window_focus(int64_t handle)
{ return (int64_t)os64_syscall1(SYSCALL_GUI_WINDOW_FOCUS, (uint64_t)handle); }

// Change the stacking band without taking focus. A modal child shares
// the parent's pin. Either handle changes it for the pair.
// Uses the same state as the frame pin and Ctrl+Alt+P. Desktop and popup
// windows are refused. Returns 0, or a negative OS64_GUI_ERR_* without change.
static inline int64_t os64_gui_window_set_pinned(int64_t handle,bool pinned)
{ return (int64_t)os64_syscall2(SYSCALL_GUI_WINDOW_SET_PINNED,(uint64_t)handle,pinned?1:0); }

// Maximum footprint and edge insets for a primary window to claim attention.
#define OS64_GUI_ATTENTION_MAX_WIDTH 256
#define OS64_GUI_ATTENTION_MAX_HEIGHT 128
#define OS64_GUI_ATTENTION_MAX_INSET 16
#define OS64_GUI_CORNER_SKIP_SWITCHER 1u
#define OS64_GUI_CORNER_ATTENTION 2u
#define OS64_GUI_CORNER_RETURN_FOCUS 4u
// Anchor an owned window and apply its switcher and attention preferences.
// Placement during a modal decision is refused for either member.
// Returns 1 with another application in focused fullscreen, 0 otherwise.
// OS64_GUI_CORNER_ATTENTION requests a bounded primary indicator during a pending alarm.
// OS64_GUI_CORNER_RETURN_FOCUS alone restores the most recent other application and ignores the insets.
static inline int64_t os64_gui_corner_place(int64_t h, unsigned options, unsigned right, unsigned top)
{ return (int64_t)os64_syscall4(SYSCALL_GUI_CORNER_PLACE, h, options, right, top); }

// Put an owned ordinary window over the whole screen, or bring it back.
//   - Entering is refused for a desktop, popup or either member of a
//     modal pair (BAD_ARGS). An existing full-screen parent can leave.
//     Entry also fails when
//     neither the window nor a popup it owns has focus, or a text terminal
//     holds the screen (NOT_FOCUSED); and when the screen is smaller than
//     the window's minimum or larger than its reservation (SCREEN_FIT).
//   - Leaving a full-screen window is always allowed, and returns it to
//     exactly where it was: maximized if it was, else its old frame.
//   - Either way the window gets OS64_GUI_EVENT_WINDOW_FULL_SCREEN, and
//     WINDOW_RESIZE when its size changed. Repaint the whole content and
//     publish it: until the window next publishes pixels the compositor
//     shows its content black and none of its planes, and what that publish
//     does not cover stays black, so the glass never shows the old picture
//     at the new size. (A publish of plane edits with an empty damage
//     rectangle publishes no pixels.)
//   - Losing focus to another program does not leave full screen: the
//     window drops beneath the one that took focus and comes back over
//     ordinary and pinned windows when focused. Ctrl+Alt+F acts like this
//     call for the focused document. The window manager consumes it. No program
//     sees it.
// Asking for the state the window is already in succeeds and changes nothing.
static inline int64_t os64_gui_window_set_full_screen(int64_t handle, bool on)
{ return (int64_t)os64_syscall2(SYSCALL_GUI_WINDOW_SET_FULL_SCREEN, (uint64_t)handle, on ? 1 : 0); }

// Set minimum drawable dimensions, excluding borders/titlebar. Zero or a
// value below the WM floor uses that floor (64x32, capped per dimension by a
// popup's birth capacity). The minimum must fit the
// window's existing canvas reservation; otherwise BAD_ARGS leaves it unchanged.
// A successful call grows an undersized window and emits WINDOW_RESIZE if its
// size changes; lowering a limit does not shrink it. A full-screen window
// keeps the screen's size: a minimum larger than the screen is BAD_ARGS
// while it is full screen, and a smaller one is applied when it leaves. Re-fetch the surface after
// success before drawing. An active WM resize gesture is cancelled when the
// limits change; the WM consumes its remaining mouse releases. Drag, maximize,
// and restore honor these content limits even if the resulting frame extends
// beyond the screen. Returns 0 or a GUI error;
// only the owning task can change a window's limits.
static inline int64_t os64_gui_window_set_min_size(int64_t handle,
                                                   uint32_t width, uint32_t height)
{
    return (int64_t)os64_syscall3(SYSCALL_GUI_WINDOW_SET_MIN_SIZE,
                                  (uint64_t)handle, width, height);
}

// Request exact content dimensions on an owned ordinary window. Desktop and
// popup targets are refused. BELOW_MINIMUM, ABOVE_CAPACITY and SCREEN_FIT
// leave geometry and gestures unchanged. The complete frame uses the current
// decoration metrics: preserve its top-left where possible, otherwise shift
// it onto the screen. Sizes are refused rather than silently reduced.
// Maximized windows update their normal restore frame only; their visible
// surface stays maximized. A full-screen window updates the frame it goes
// back to (with the chrome of its state beneath), or its restore frame when
// it was maximized before; its visible surface stays the screen. No-op
// requests succeed. Visible changes emit
// WINDOW_RESIZE, never WINDOW_PLACEMENT; refresh the surface after success.
// Focus, pin and minimization state are preserved. Valid requests cancel an
// active resize gesture using the compositor's normal release-draining rules.
static inline int64_t os64_gui_window_set_content_size(int64_t handle,
                                                        uint32_t width,uint32_t height)
{
    return (int64_t)os64_syscall3(SYSCALL_GUI_WINDOW_SET_CONTENT_SIZE,
                                  (uint64_t)handle,width,height);
}

static inline int64_t os64_gui_screen_info(uint32_t *width, uint32_t *height)
{
    return (int64_t)os64_syscall2(SYSCALL_GUI_SCREEN_INFO,
                                  (uint64_t)width, (uint64_t)height);
}

// Block until an event arrives (1 = copied out), the window dies
// (INVALID_HANDLE), a signal interrupts it (INTERRUPTED), or another thread
// already waits on this window (BUSY). The idle
// answer to a poll loop: an app that waits costs NOTHING until somebody
// types at it — no cadence, no polling, just sleep until the compositor
// says otherwise.
//
// out == NULL: wait until an event is QUEUED and return 1 without taking
// it — your next os64_gui_event_poll gets it. This is how the frame clock
// sleeps while your window is covered without stealing your keystrokes,
// your Alt+F4, or the UNCOVERED nudge from the loop that must handle them.
static inline int64_t os64_gui_event_wait(int64_t handle,
                                          os64_gui_event_t *out)
{
    return (int64_t)os64_syscall2(SYSCALL_GUI_EVENT_WAIT,
                                  (uint64_t)handle, (uint64_t)out);
}

// Wait for any window owned by this task, without consuming its event. Returns
// 1 and a handle, INVALID_HANDLE if none remain, INTERRUPTED on signal, or
// BUSY if another thread waits on any owned window. Single-window wait uses
// the same one-waiter rule. Readiness is a hint: poll may find no event or a
// destroyed/reused handle; serialize window lifecycle with dispatch in clients.
// New windows join a parked wait on its next wake/backstop pass.
// Output must be writable; it is reset to zero before waiting, including on
// failure. A successful return replaces it with the ready handle.
static inline int64_t os64_gui_event_wait_any(int64_t *out_handle)
{
    return (int64_t)os64_syscall1(SYSCALL_GUI_EVENT_WAIT_ANY, (uint64_t)out_handle);
}

// Current screen-space content rectangle, read atomically with decoration
// insets. Owner-only snapshot, not a reservation on the window's position.
static inline int64_t os64_gui_window_get_content_rect(int64_t handle,
                                                       os64_gui_rect_t *out)
{
    return (int64_t)os64_syscall2(SYSCALL_GUI_WINDOW_GET_CONTENT_RECT,
                                  (uint64_t)handle, (uint64_t)out);
}

// Native popup with content dimensions. Owner 0 is the standalone launcher
// form; a positive owner must be a live focused window of this task. Failure
// creates no window. The wrapper refuses truncation of a supplied handle.
static inline int64_t os64_gui_popup_create(const char *title, int64_t owner,
    int32_t x, int32_t y, uint32_t width, uint32_t height)
{
    if (owner < 0 || owner > UINT16_MAX) return OS64_GUI_ERR_INVALID_HANDLE;
    uint64_t flags = OS64_GUI_WINDOW_NO_DECORATIONS | OS64_GUI_WINDOW_PINNED |
                     OS64_GUI_CREATE_POPUP_CAPACITY |
                     OS64_GUI_CREATE_CONTENT_SIZE | OS64_GUI_CREATE_FIT_SCREEN |
                     ((uint64_t)owner << OS64_GUI_CREATE_OWNER_SHIFT);
    return (int64_t)os64_syscall6(SYSCALL_GUI_WINDOW_CREATE, (uint64_t)title,
                                  (uint64_t)x, (uint64_t)y, width, height, flags);
}

// ── Planes (docs/design/pending/VIDEO_PLANE.md § 3) ───────────────────────────
// A PLANE is a second pair of pixel stores a window owns: a canvas the
// creating thread draws in and a front copy the compositor reads. It shows
// where the window's content lets it through: inside the plane's clip the
// content is see-through, except inside its overlay rectangles, where each
// content pixel's top byte says how much of the content covers the picture
// (255 all content, 0 all picture, premultiplied between). A plane has no
// frame, no z-order and no events; it is named by its window and its NAME.
//
//   - plane_create gives the plane stores of the smallest capacity class
//     holding w x h (640x360, 1280x720, 1920x1080, 2560x1440, 3840x2160);
//     it has no place yet, so nothing shows. The calling thread is its
//     CREATOR: only it may ask for the surface, publish or destroy. Refused:
//     a zero size (BAD_ARGS), past the largest class (ABOVE_CAPACITY), over
//     the task's budget (OVER_BUDGET), no free slot or no memory
//     (NO_RESOURCES).
//   - plane_publish copies w x h of the canvas to the front: the plane's
//     picture. While the plane has a place the picture cannot change size
//     (PLANE_PICTURE); a zero size or one past the capacity is BAD_ARGS.
//   - A place is given, moved or taken away (hide) only by a window publish
//     carrying edits, so a hole in the content and the plane behind it
//     reach the glass together. The publish's damage must cover what an
//     edit changes the reading of: a place shown, hidden or moved, its old
//     clip and its new; a change to the overlays alone, the new overlays.
//     After the edits no two of the window's clips may meet, each clip lies
//     inside the content, each overlay inside its clip, and the overlays'
//     union stays within the budget. A place that is not empty needs a
//     picture whose size is its origin's. An edit with an empty clip is a
//     hide; a list naming one plane twice, or with `_reserved` not zero, is
//     BAD_ARGS. A publish with no edits is the window's plain publish.
//   - plane_destroy is refused while the plane has a place. A window with
//     planes cannot be destroyed. A creating thread that ends takes its
//     planes out with it (hidden, then destroyed); the task's death takes
//     every plane.
//   - plane_frame_wait (the creator) parks until the display's next frame
//     while the plane is SHOWN (its window not covered, its place not
//     empty, its clip meeting what of the window is visible on the screen),
//     a poke, or the patience's end. A plane that is not shown is answered
//     nothing and the wait goes on. The answer is one wait's: its
//     request, and anything owed it, end with it, so a frame never reaches
//     the next wait. A caught signal ends it with INTERRUPTED. Shown
//     waiters keep the display's frame clock running, as a window's frame
//     request does.
//   - plane_poke (any thread of the owner) ends the creator's wait, or its
//     next one if none is under way. One poke is owed at most.
#define OS64_GUI_PLANES 4
#define OS64_GUI_PLANE_OVERLAYS 8
#define OS64_GUI_PLANE_EDITS_MAX 4

#define OS64_GUI_ERR_NOT_CREATOR    (-12) // a plane call from a thread that did not create it
#define OS64_GUI_ERR_NO_PLANE       (-13) // no such plane, or a name from before it was destroyed
#define OS64_GUI_ERR_OVER_BUDGET    (-14) // the task's planes would hold more than the kernel allows
#define OS64_GUI_ERR_PLANE_DAMAGE   (-15) // a publish's damage does not cover what its edits change
#define OS64_GUI_ERR_PLANE_OVERLAP  (-16) // clips meet, a clip leaves the content, an overlay its clip, the overlays are over budget, or a rectangle has a negative size or a far edge past INT32_MAX
#define OS64_GUI_ERR_PLANE_PICTURE  (-17) // a place with no picture of its origin's size, or a resize while placed

typedef struct os64_gui_plane_surface
{
    uint32_t *pixels;      // the canvas, one pointer for the plane's life
    uint32_t pitch_px;     // pixels between the starts of two rows
    uint32_t cap_w, cap_h; // the most a picture may be
    uint32_t _reserved;
} os64_gui_plane_surface_t;

// One edit: a plane's new place, or `hide`. All rectangles are the
// window's content's: `origin` is where the picture's first pixel lands and
// its size, `clip` the part of the content the plane shows through, and the
// overlays (`noverlays` of them) lie inside the clip.
typedef struct os64_gui_plane_edit
{
    uint32_t plane;        // the plane's name
    uint32_t hide;         // nonzero: the place becomes empty (the rest is ignored)
    os64_gui_rect_t origin;
    os64_gui_rect_t clip;
    uint32_t noverlays;
    uint32_t _reserved;    // zero
    os64_gui_rect_t overlay[OS64_GUI_PLANE_OVERLAYS];
} os64_gui_plane_edit_t;

// What ended a plane's wait, and the plane's committed state then.
#define OS64_GUI_PLANE_FRAME     1   // the display's frame, while the plane was shown
#define OS64_GUI_PLANE_POKED     2   // a poke (owed, or arriving during the wait)
#define OS64_GUI_PLANE_PATIENCE  3   // the patience ran out
#define OS64_GUI_PLANE_WAIT_FOREVER 0xFFFFFFFFu   // patience that never runs out
typedef struct os64_gui_plane_frame
{
    uint32_t why;            // OS64_GUI_PLANE_FRAME, _POKED or _PATIENCE
    uint32_t period_ns;      // FRAME: the display's period
    uint64_t number;         // FRAME: the frame's number (a count of refreshes, as a window's)
    uint64_t blank_us;       // FRAME: when its blank began, micros()'s clock
    uint32_t placed;         // the place is not empty
    uint32_t _reserved;
    uint64_t place_changes;  // the window publishes that have changed the place
} os64_gui_plane_frame_t;

// The kernel reads these structs as they are, so their layout is pinned
// here alone.
_Static_assert(sizeof(os64_gui_plane_surface_t) == 24, "gui plane surface ABI: 24 bytes");
_Static_assert(sizeof(os64_gui_plane_edit_t) == 176, "gui plane edit ABI: 176 bytes");
_Static_assert(__builtin_offsetof(os64_gui_plane_edit_t, overlay) == 48, "gui plane edit ABI: overlays at 48");
_Static_assert(sizeof(os64_gui_plane_frame_t) == 40, "gui plane frame ABI: 40 bytes");

// Answers the plane's name (> 0), or a negative OS64_GUI_ERR_*.
static inline int64_t os64_gui_plane_create(int64_t handle, uint32_t width, uint32_t height)
{
    return (int64_t)os64_syscall3(SYSCALL_GUI_PLANE_CREATE, (uint64_t)handle, width, height);
}
static inline int64_t os64_gui_plane_surface(int64_t handle, uint32_t plane, os64_gui_plane_surface_t *out)
{
    return (int64_t)os64_syscall3(SYSCALL_GUI_PLANE_SURFACE, (uint64_t)handle, plane, (uint64_t)out);
}
static inline int64_t os64_gui_plane_publish(int64_t handle, uint32_t plane, uint32_t width, uint32_t height)
{
    return (int64_t)os64_syscall4(SYSCALL_GUI_PLANE_PUBLISH, (uint64_t)handle, plane, width, height);
}
static inline int64_t os64_gui_plane_destroy(int64_t handle, uint32_t plane)
{
    return (int64_t)os64_syscall2(SYSCALL_GUI_PLANE_DESTROY, (uint64_t)handle, plane);
}
// 0 with *out filled, or a negative OS64_GUI_ERR_* (INTERRUPTED for a
// caught signal, *out untouched). Patience 0 asks for no frame: it answers
// a poke owed, or the patience, at once. A wait whose *out cannot be
// written answers BAD_ARGS after it has ended, a poke it took taken.
static inline int64_t os64_gui_plane_frame_wait(int64_t handle, uint32_t plane, uint32_t patience_ms,
                                                os64_gui_plane_frame_t *out)
{
    return (int64_t)os64_syscall4(SYSCALL_GUI_PLANE_FRAME_WAIT, (uint64_t)handle, plane, patience_ms, (uint64_t)out);
}
static inline int64_t os64_gui_plane_poke(int64_t handle, uint32_t plane)
{
    return (int64_t)os64_syscall2(SYSCALL_GUI_PLANE_POKE, (uint64_t)handle, plane);
}
// The window's publish with up to OS64_GUI_PLANE_EDITS_MAX edits, accepted
// whole or refused whole (nothing changes when refused).
static inline int64_t os64_gui_window_publish_edits(int64_t handle, const os64_gui_rect_t *damage,
                                                    const os64_gui_plane_edit_t *edits, uint32_t count)
{
    return (int64_t)os64_syscall4(SYSCALL_GUI_WINDOW_PUBLISH_EDITS, (uint64_t)handle, (uint64_t)damage,
                                  (uint64_t)edits, count);
}

// ── The layout lock, this side ──────────────────────────────────────────────
// The same numbers are asserted against the KERNEL structs in gui_client.c;
// a divergence on either side refuses to build.
_Static_assert(sizeof(os64_gui_rect_t) == 16, "gui rect ABI: 16 bytes");
_Static_assert(sizeof(os64_gui_surface_t) == 24, "gui surface ABI: 24 bytes");
_Static_assert(sizeof(os64_gui_event_t) == 32, "gui event ABI: 32 bytes");
_Static_assert(OS64_GUI_EVENT_WINDOW_PLACEMENT == 17, "placement event ABI");
_Static_assert(__builtin_offsetof(os64_gui_event_t, placement.changed) == 20,
               "gui placement mask ABI");
_Static_assert(__builtin_offsetof(os64_gui_event_t, focus.other_handle) == 6, "focus handle ABI");
_Static_assert(__builtin_offsetof(os64_gui_event_t, doorbell.mask) == 4,
               "gui event ABI: doorbell at offset 4");
_Static_assert(__builtin_offsetof(os64_gui_event_t, key) == 4,
               "gui event ABI: union at offset 4");
_Static_assert(__builtin_offsetof(os64_gui_event_t, tick) == 24,
               "gui event ABI: tick at offset 24");

#endif // OS64_GUI_H
