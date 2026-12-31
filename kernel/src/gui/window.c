// window.c — the window system (GUI layer 3): z-order, decorations,
// hit-testing, per-window event queues.
//
// LOCKING: every function here assumes the caller holds kGuiLock (see
// gui/gui_internal.h). That's what makes the singly-owned z-list and the
// SPSC-ish event queues safe with zero locking code in this file.

#include "gui/window.h"
#include "gui/gui_internal.h"
#include "os64/gui.h"    // OS64_GUI_TITLE_MAX — the ABI's copy of the title
                         // capacity, pinned to ours by the assert below (the
                         // log.c/klog_format.h precedent: renumbering stops
                         // the build instead of lying to ring 3)
_Static_assert(GUI_WINDOW_COVERED == OS64_GUI_WINDOW_COVERED,
               "the COVERED flag crosses the ring boundary through get_state");
_Static_assert(GUI_WINDOW_FULL_SCREEN == OS64_GUI_WINDOW_FULL_SCREEN,
               "the FULL_SCREEN flag crosses the ring boundary through get_state");
_Static_assert(GUI_WINDOW_TITLE_MAX == OS64_GUI_TITLE_MAX,
               "gui/window.h and abi os64/gui.h disagree on the title capacity");
#include "gui/surface.h"
#include "gui/compositor.h"
#include "gui/visible.h"

#include "CONFIG.h"
#include "kernel.h"      // kTicksSinceStart — the stamp on a synthesized event
#include "kmalloc.h"
#include "memset.h"
#include "printd.h"
#include "scheduler.h"   // scheduler_wake_or_owe — event_wait's alarm bell
#include "strcpy.h"
#include "strcmp.h"      // strncmp — wm_set_title's no-change test
#include <limits.h>
#include "os64/text_profile.h"
#include "video.h"       // kFrameBuffer — the screen IS the canvas capacity
#include "micros.h"      // micros_now — what the black edge's fill holds the lock for

extern struct Framebuffer kFrameBuffer;

// Z-order list. s_top is frontmost (first hit-tested), s_bottom is nearest
// the desktop (first composited). Both NULL when no windows exist.
static window_t *s_top = NULL;
static window_t *s_bottom = NULL;
static window_t *s_focused = NULL;
static uint32_t s_next_id = 1;

static os64_decor_view_t s_decoration;

// Removing the last button can change both height and minimum width.
// Measure, hit test and paint from the same filtered recipe.
static void window_recipe(const os64_decor_header_t *recipe, uint32_t flags,
                          os64_decor_header_t *out)
{
    os64_decor_filter_controls(recipe, (flags & GUI_WINDOW_HAS_SETTINGS) != 0,
                               !(flags & GUI_WINDOW_NO_MAXIMIZE), out);
}

static uint32_t decoration_min_width(const os64_decor_view_t *v,uint32_t flags)
{
    if(!wm_has_titlebar(flags))return 0;
    if(!v->header)return flags & GUI_WINDOW_HAS_SETTINGS ? 64 : 0;
    os64_decor_header_t h;
    window_recipe(v->header,flags,&h);
    return os64_decor_min_width(&h);
}
static rect_t fallback_settings(const window_t *w)
{
    return (rect_t){w->frame.w-26,GUI_BORDER_WIDTH+2,20,GUI_TITLEBAR_HEIGHT-GUI_BORDER_WIDTH-4};
}

static os64_decor_insets_t decoration_insets(const os64_decor_view_t *v, uint32_t flags)
{
	if (flags & (GUI_WINDOW_DESKTOP | GUI_WINDOW_FULL_SCREEN)) return (os64_decor_insets_t){0};
	if (flags & GUI_WINDOW_NO_DECORATIONS) return (os64_decor_insets_t){1,1,1,1};
	if (v->header) {
        os64_decor_header_t h;
        window_recipe(v->header,flags,&h);
        return os64_decor_insets(&h,true);
    }
	return (os64_decor_insets_t){GUI_BORDER_WIDTH,GUI_TITLEBAR_HEIGHT,GUI_BORDER_WIDTH,GUI_BORDER_WIDTH};
}

os64_decor_insets_t wm_decoration_insets(uint32_t flags)
{ return decoration_insets(&s_decoration, flags); }
uint32_t wm_border_color(bool active)
{
	if (s_decoration.header) return active?s_decoration.header->active_border:s_decoration.header->inactive_border;
	return active?WINDOW_BORDER_FOCUSED:WINDOW_BORDER_UNFOCUSED;
}

uint32_t wm_decoration_min_width(uint32_t flags)
{
	return decoration_min_width(&s_decoration,flags);
}
uint32_t wm_decoration_hit(const window_t *w,int32_t x,int32_t y)
{
	if (!wm_has_titlebar(w->flags) || wm_is_hidden(w)) return 0;
	int64_t lx=(int64_t)x-w->frame.x,ly=(int64_t)y-w->frame.y;
	if (lx<0 || ly<0 || lx>=w->frame.w || ly>=w->frame.h) return 0;
    if(!s_decoration.header) {
        rect_t r=fallback_settings(w);
        return (w->flags & GUI_WINDOW_HAS_SETTINGS) && lx>=r.x && ly>=r.y &&
            lx<r.x+r.w && ly<r.y+r.h ? OS64_DECOR_SETTINGS : 0;
    }
    os64_decor_header_t h;
    window_recipe(s_decoration.header,w->flags,&h);
	os64_decor_layout_t layout;
	if (!os64_decor_layout(&h,w->frame.w,w->frame.h,true,&layout)) return 0;
	return os64_decor_hit(&h,&layout,(int32_t)lx,(int32_t)ly);
}
uint32_t wm_decoration_disabled(const window_t *w)
{
	if (w->flags & GUI_WINDOW_NO_MAXIMIZE) return 1u << OS64_DECOR_MAXIMIZE;
	rect_t target=(w->flags & GUI_WINDOW_MAXIMIZED)?w->restoreFrame:
		(rect_t){0,0,(int32_t)kFrameBuffer.width,(int32_t)kFrameBuffer.height};
	rect_t clamped=wm_clamp_frame(w,target);
	return clamped.w!=target.w || clamped.h!=target.h ? (1u<<OS64_DECOR_MAXIMIZE):0;
}
void wm_decoration_state(window_t *w,uint32_t hover,uint32_t pressed)
{
	if (w->decor_hover==hover && w->decor_pressed==pressed) return;
	w->decor_hover=hover;w->decor_pressed=pressed;
	gui_damage_add_locked((rect_t){w->frame.x,w->frame.y,w->frame.w,wm_chrome_top(w->flags)});
}
void wm_decoration_action(window_t *w,uint32_t action,uint64_t tick)
{
	if (!w || (w->flags & GUI_WINDOW_DESKTOP) || wm_is_hidden(w) || wm_modal_child(w) ||
		((w->flags & GUI_WINDOW_POPUP) && action!=OS64_DECOR_CLOSE)) return;
	if (action==OS64_DECOR_CLOSE) {
		input_event_t close={.type=INPUT_EVENT_WINDOW_CLOSE,.tick=tick};
		wm_deliver_event(w,&close);
    } else if(action==OS64_DECOR_SETTINGS && (w->flags & GUI_WINDOW_HAS_SETTINGS)) {
        input_event_t request={.type=INPUT_EVENT_SETTINGS,.tick=tick};
        wm_deliver_event(w,&request);
	} else if (action==OS64_DECOR_MINIMIZE) wm_set_minimized(w,true);
	else if (action==OS64_DECOR_MAXIMIZE) wm_set_maximized(w,!(w->flags & GUI_WINDOW_MAXIMIZED));
	else if (action==OS64_DECOR_PIN) wm_set_pinned(w,!wm_is_pinned(w));
}

static bool decoration_frame(rect_t old, os64_decor_insets_t before,
	os64_decor_insets_t after, bool maximized, rect_t *out)
{
	int64_t x=(int64_t)old.x+before.left-after.left;
	int64_t y=(int64_t)old.y+before.top-after.top;
	int64_t width=(int64_t)old.w-before.left-before.right+after.left+after.right;
	int64_t height=(int64_t)old.h-before.top-before.bottom+after.top+after.bottom;
	if (maximized) { x=y=0; width=kFrameBuffer.width; height=kFrameBuffer.height; }
	else {
		int64_t grip=width<32?width:32;
		if (x+width<grip) x=grip-width;
		if (x>(int64_t)kFrameBuffer.width-grip) x=(int64_t)kFrameBuffer.width-grip;
		if (y<0) y=0;
		if (y>(int64_t)kFrameBuffer.height-after.top) y=(int64_t)kFrameBuffer.height-after.top;
	}
	if (width<=after.left+after.right || height<=after.top+after.bottom ||
		width>wm_dim_max() || height>wm_dim_max() || after.top>=(int32_t)kFrameBuffer.height ||
		x<INT32_MIN || y<INT32_MIN || x+width>INT32_MAX || y+height>INT32_MAX) return false;
	*out=(rect_t){(int32_t)x,(int32_t)y,(int32_t)width,(int32_t)height};
	return true;
}

bool wm_set_decoration(const os64_decor_view_t *view, void **retired)
{
	if (!view || !view->header || !retired) return false;
	*retired=NULL;
	// Preflight the same deterministic geometry that the commit pass uses.
	// A full-screen window has no chrome now, but the frame it goes back to
	// (fullFrom) has the chrome of the state beneath, so that frame takes the
	// same correction as any other window's.
	for (window_t *w=s_top;w;w=w->below) {
		uint32_t flags=w->flags & ~GUI_WINDOW_FULL_SCREEN;
		rect_t geom=(w->flags & GUI_WINDOW_FULL_SCREEN)?w->fullFrom:w->frame;
		if (!wm_has_titlebar(flags)) continue;
		os64_decor_insets_t old=wm_decoration_insets(flags), next=decoration_insets(view,flags);
		rect_t frame,restore;
		bool maximized=(w->flags & GUI_WINDOW_MAXIMIZED)!=0;
		if (!decoration_frame(geom,old,next,maximized,&frame)) {
			printd(DEBUG_GUI, "wm: decoration refused: window %u (%s): frame geometry\n", w->id, w->title);
			return false;
		}
		if (frame.w<(int32_t)decoration_min_width(view,flags)) {
			printd(DEBUG_GUI, "wm: decoration refused: window %u (%s): decoration minimum width\n", w->id, w->title);
			return false;
		}
		int32_t cw=frame.w-next.left-next.right,ch=frame.h-next.top-next.bottom;
		if (cw>(int32_t)w->canvas_cap_w || ch>(int32_t)w->canvas_cap_h) {
			printd(DEBUG_GUI, "wm: decoration refused: window %u (%s): canvas capacity\n", w->id, w->title);
			return false;
		}
		if (maximized && (cw<(int32_t)w->min_content_w || ch<(int32_t)w->min_content_h)) {
			printd(DEBUG_GUI, "wm: decoration refused: window %u (%s): maximized content minimum\n", w->id, w->title);
			return false;
		}
		if (maximized && (!decoration_frame(w->restoreFrame,old,next,false,&restore) ||
			restore.w<(int32_t)decoration_min_width(view,flags))) {
			printd(DEBUG_GUI, "wm: decoration refused: window %u (%s): restore geometry or minimum width\n", w->id, w->title);
			return false;
		}
	}
	os64_decor_view_t previous=s_decoration;
	gui_decoration_changed();
	s_decoration=*view;
	for (window_t *w=s_top;w;w=w->below) {
		uint32_t flags=w->flags & ~GUI_WINDOW_FULL_SCREEN;
		if (!wm_has_titlebar(flags)) continue;
		os64_decor_insets_t old=decoration_insets(&previous,flags), next=wm_decoration_insets(flags);
		bool maximized=(w->flags & GUI_WINDOW_MAXIMIZED)!=0;
		if (w->flags & GUI_WINDOW_FULL_SCREEN) {
			// Only the frames it goes back to move; the screen stays its own.
			(void)decoration_frame(w->fullFrom,old,next,maximized,&w->fullFrom);
			if (maximized)
				(void)decoration_frame(w->restoreFrame,old,next,false,&w->restoreFrame);
			continue;
		}
		rect_t frame=w->frame,old_frame=w->frame;
		(void)decoration_frame(old_frame,old,next,maximized,&frame);
		if (maximized) {
			(void)decoration_frame(w->restoreFrame,old,next,false,&w->restoreFrame);
			(void)wm_resize(w,frame);
		} else w->frame=frame;
		gui_damage_add_locked(rect_union(old_frame,frame));
	}
	*retired=(void *)previous.header;
	return true;
}

// Initial client pixels are independent of the installed decoration palette.
#define WINDOW_CONTENT_INITIAL    GUI_COLOR_LIGHT_GRAY

// Focus recency, see window_t.focusSerial, and the owner word
// wm_focus_owner publishes. EVERY assignment to s_focused goes through
// focus_window so neither can be forgotten at one site — which is the whole
// reason it is a function and not a field write.
static uint64_t s_focus_serial = 0;
static uint64_t s_focus_owner = 0;   // wm_focus_owner's word
// Owner IDs are stable across handle reuse. A retiring child no longer
// blocks focus succession. The live list and links share kGuiLock.
static window_t *live_owner(const window_t *w, uint32_t id)
{
    window_t *p = id ? wm_window_by_id(id) : NULL;
    return p && !p->retiring && p->owner == w->owner ? p : NULL;
}

window_t *wm_modal_child(const window_t *parent)
{
    if (!parent || parent->retiring || parent->modal_owner_id) return NULL;
    for (window_t *p = s_top; p; p = p->below)
        if (p->modal_owner_id == parent->id && !p->retiring && p->owner == parent->owner)
            return p;
    return NULL;
}

static window_t *modal_parent(const window_t *w)
{
    return live_owner(w, w->modal_owner_id);
}

bool wm_is_pinned(const window_t *w)
{
    const window_t *parent = modal_parent(w);
    return ((parent ? parent : w)->flags & GUI_WINDOW_PINNED) != 0;
}

static window_t *immediate_owner(const window_t *w)
{
    return live_owner(w, w->popup_owner_id ? w->popup_owner_id : w->modal_owner_id);
}

window_t *wm_focus_root(window_t *w)
{
    window_t *p;
    while (w && (p = immediate_owner(w))) w = p;
    return w;
}

// Menu focus keeps its owning title active. A dialog has its own title.
static window_t *active_title(window_t *w)
{
    window_t *p;
    while (w && (p = live_owner(w, w->popup_owner_id))) w = p;
    return w;
}

static void damage_focus_chain(window_t *w)
{
    for (; w; w = immediate_owner(w)) gui_damage_add_locked(w->frame);
}

static void front_set(window_t *next, window_t *anchor);

// The window band 3 belongs to when `w` has focus: its focus root, if that
// is full screen and showing; else none (window_t.front).
static window_t *front_for(window_t *w)
{
	window_t *root = wm_focus_root(w);
	return root && (root->flags & GUI_WINDOW_FULL_SCREEN) && !wm_is_hidden(root) &&
	       !root->retiring ? root : NULL;
}

static void focus_window(window_t *w)
{
	window_t *old = s_focused;
	window_t *child = wm_modal_child(w);
	if (child) w = child;
	if (old && old != w) old->event_queue.close_armed = false;
	s_focused = w;
	if (w) {
		w->focusSerial = ++s_focus_serial;
		window_t *parent = modal_parent(w);
		if (parent) parent->focusSerial = w->focusSerial;
	}
	__atomic_store_n(&s_focus_owner, w ? w->owner : 0, __ATOMIC_RELEASE);
	// Band 3 follows focus (a refocus of the window that has it moves nothing).
	front_set(front_for(w), wm_focus_root(w));

	// Tell both ends (INPUT_EVENT_WINDOW_FOCUS, input.h). Every focus change
	// passes through here — birth, death, raise — which is why the event is
	// raised here so each caller shares the rule: a popup menu must learn that
	// a NEW window stole its focus just as surely as that a click did. The
	// sibling bit is the same-owner test; `w` may be NULL when the last
	// window dies. wm_deliver_event's wake is legal from a client syscall
	// (create/destroy) as well as the compositor: it is the public wake
	// variant, the one pipe_read uses from thread context.
	if (old == w)
		return;
    damage_focus_chain(old);
    damage_focus_chain(w);
	// 0 is the not-a-task sentinel, never a real owner, so two windows
	// carrying it are strangers rather than siblings — otherwise a popup
	// would decline to dismiss for a window that belongs to nobody.
	bool sibling = (old != NULL && w != NULL &&
	                old->owner != 0 && old->owner == w->owner);
	if (old != NULL) {
		input_event_t ev = {
			.type  = INPUT_EVENT_WINDOW_FOCUS,
			.focus = { .gained = 0, .sibling = sibling ? 1 : 0,
                       .other_handle = sibling ? w->client_handle : 0 },
			.tick  = kTicksSinceStart,
		};
		wm_deliver_event(old, &ev);
	}
	if (w != NULL) {
		input_event_t ev = {
			.type  = INPUT_EVENT_WINDOW_FOCUS,
			.focus = { .gained = 1, .sibling = sibling ? 1 : 0,
                       .other_handle = sibling ? old->client_handle : 0 },
			.tick  = kTicksSinceStart,
		};
		wm_deliver_event(w, &ev);
	}
}

static void unlink_window(window_t *w)
{
	if (w->above)
		w->above->below = w->below;
	else
		s_top = w->below;
	if (w->below)
		w->below->above = w->above;
	else
		s_bottom = w->above;
	w->above = w->below = NULL;
}

// Stacking bands, highest first.
//   4  ATTENTION — compact alert indicator, independent of keyboard focus
//   3  FRONT    — the full-screen window whose own focus chain holds focus,
//                 and its dialogs and menus (s_front)
//   2  PINNED   — above ordinary windows
//   1  ordinary — everything else
//   0  DESKTOP  — always at the bottom; the thing clicks land on when they
//                 land on nothing
//
// Expressed as a NUMBER rather than as two more branches, because the old
// two-band code already carried the warning: "three copies of find the band
// boundary is three chances to disagree". A rank makes link_on_top and
// at_band_top agree. Modal children take the parent's pin band. Rank 3
// follows focus, so front_set relinks the windows it moves.
//
// The attention band follows wm_corner_policy. The front band follows focus. front_set, which
// focus_window calls at every focus change, moves s_front and relinks the
// windows whose rank that changed (window_t.front), so the list is sorted
// by band again before anything else reads it, as link_on_top assumes.
static window_t *s_front = NULL;
static uint64_t s_front_since_tick;   // when s_front last changed, for /sys/gui
//
// A full-screen window that has lost band 3 is ordinary whatever its pin
// says: pinned, it would sit over the window that took focus and cover the
// whole screen. The pin belongs to the state beneath and ranks it again
// when the window leaves full screen.
static int band_of(const window_t *w)
{
	if (w->attention) return 4;
	if (w->front) return 3;
	const window_t *parent = modal_parent(w);
	if (parent) w = parent;
	if ((w->flags & GUI_WINDOW_PINNED) && !(w->flags & GUI_WINDOW_FULL_SCREEN)) return 2;
	if (w->flags & GUI_WINDOW_DESKTOP) return 0;
	return 1;
}

// Link `w` at the top of ITS BAND: directly beneath the lowest window of any
// HIGHER band, and above everything of its own band or lower.
static void link_on_top(window_t *w)
{
	window_t *above = NULL;   // the window that will sit directly above w
	int band = band_of(w);
	for (window_t *p = s_top; p && band_of(p) > band; p = p->below)
		above = p;

	w->above = above;
	w->below = above ? above->below : s_top;
	if (w->below)
		w->below->above = w;
	else
		s_bottom = w;
	if (above)
		above->below = w;
	else
		s_top = w;
}

// A background question must not jump over an unrelated window.
static void link_above(window_t *child, window_t *parent)
{
    child->below = parent;
    child->above = parent->above;
    if (child->above) child->above->below = child;
    else s_top = child;
    parent->above = child;
}

static void restack_pair(window_t *parent, window_t *child)
{
    if (child) unlink_window(child);
    unlink_window(parent);
    link_on_top(parent);
    gui_damage_add_locked(parent->frame);
    if (child) {
        link_above(child, parent);
        gui_damage_add_locked(child->frame);
    }
}

// Is `w` already as high as its band allows? (wm_raise's "nothing to relink"
// test, which used to be `s_top == w` — true for an ordinary window only when
// nothing is pinned.)
static bool at_band_top(const window_t *w)
{
	return w->above == NULL || band_of(w->above) > band_of(w);
}

// Link `w` directly beneath `anchor`, which is linked and of w's band.
static void link_beneath(window_t *w, window_t *anchor)
{
	w->above = anchor;
	w->below = anchor->below;
	if (w->below)
		w->below->above = w;
	else
		s_bottom = w;
	anchor->below = w;
}

// Make `next` the window ranked in band 3 with its focus family (NULL: no
// window), relinking every window whose rank changes. A window leaving the
// band goes directly beneath `anchor` when that is of its new band and not
// itself moving (the focus root that took focus from it: a full-screen
// window you Alt+Tab away from drops just beneath where you went, not to the
// top of the ordinary band above it), else to the top of its new band.
// Movers are relinked lowest first, each at the top of its band or beneath
// the anchor, which keeps their order among themselves.
static void front_set(window_t *next, window_t *anchor)
{
	bool any = false;
	for (window_t *w = s_bottom; w; w = w->above) {
		bool member = next != NULL && !w->retiring && wm_focus_root(w) == next;
		if (member != w->front) {
			w->front = member;
			w->front_moving = any = true;
		}
	}
	if (next != s_front)
		s_front_since_tick = kTicksSinceStart;
	s_front = next;
	if (!any)
		return;
	if (anchor && anchor->front_moving)
		anchor = NULL;
	for (;;) {
		window_t *m = s_bottom;
		while (m && !m->front_moving)
			m = m->above;
		if (!m)
			break;
		m->front_moving = false;
		unlink_window(m);
		if (!m->front && anchor && band_of(anchor) == band_of(m))
			link_beneath(m, anchor);
		else
			link_on_top(m);
		gui_damage_add_locked(m->frame);
	}
}

// /sys/gui's counts (wm_full_screen_status), under kGuiLock.
static uint64_t s_fs_entered, s_fs_entered_by_chord, s_fs_left, s_fs_left_by_chord, s_fs_gone;
static uint64_t s_fs_blank_ends, s_fs_blank_fills, s_fs_blank_fill_worst_us;

void wm_full_screen_status(wm_full_screen_status_t *out)
{
	uint32_t now = 0;
	for (const window_t *w = s_top; w; w = w->below)
		if (w->flags & GUI_WINDOW_FULL_SCREEN)
			now++;
	*out = (wm_full_screen_status_t){
		.front_id = s_front ? s_front->id : 0,
		.front_owner = s_front ? s_front->owner : 0,
		.front_since_tick = s_front ? s_front_since_tick : 0,
		.full_screen_now = now,
		.entered = s_fs_entered, .entered_by_chord = s_fs_entered_by_chord,
		.left = s_fs_left, .left_by_chord = s_fs_left_by_chord, .gone = s_fs_gone,
		.blank_ends = s_fs_blank_ends, .blank_fills = s_fs_blank_fills,
		.blank_fill_worst_us = s_fs_blank_fill_worst_us,
	};
}

window_t *wm_create(const char *title, rect_t frame, uint32_t flags, uint64_t owner,
                    uint16_t client_handle, uint32_t popup_owner_id, bool popup_capacity,
                    window_t *modal_parent)
{
	// Content = frame minus chrome; refuse degenerate sizes rather than
	// letting a 0-wide surface ripple NULLs through the compositor.
	int32_t content_w = frame.w - 2 * wm_border_width(flags);
	int32_t content_h = frame.h - wm_chrome_top(flags) - wm_border_width(flags);
	if (content_w < GUI_MIN_CONTENT || content_h < GUI_MIN_CONTENT ||
		frame.w<(int32_t)wm_decoration_min_width(flags))
		return NULL;

	if (s_next_id == 0) return NULL; // IDs held by owner links must not wrap.
	window_t *w = kmalloc(sizeof(window_t));
	if (!w)
		return NULL;
	memset(w, 0, sizeof(window_t));
	w->min_content_w = GUI_WINDOW_MIN_CONTENT_W;
	w->min_content_h = GUI_WINDOW_MIN_CONTENT_H;
	w->owner = owner;
    w->client_handle = client_handle;
    w->popup_owner_id = popup_owner_id;
    w->modal_owner_id = modal_parent ? modal_parent->id : 0;

	// Both stores are reserved at CAPACITY and report the content size — the
	// reservation that makes resize free of allocation, of pixel motion, and
	// (for the task-backed canvas gui_window_create swaps in below) of any
	// need to unmap a live user page. See canvas_cap_w's comment in window.h.
	uint32_t cap_w, cap_h;
	wm_canvas_capacity_for(content_w, content_h, popup_capacity, &cap_w, &cap_h);
	w->canvas_cap_w = cap_w;
	w->canvas_cap_h = cap_h;
    if (w->min_content_w > cap_w) w->min_content_w = cap_w;
    if (w->min_content_h > cap_h) w->min_content_h = cap_h;

	if (surface_init_capacity(&w->content, (uint32_t)content_w, (uint32_t)content_h,
	                          cap_w, cap_h) != 0) {
		kfree(w);
		return NULL;
	}
	// The client-facing back buffer (see window.h). Filled identically to
	// content so a client's first PARTIAL present doesn't snapshot garbage
	// around its damage rect.
	if (surface_init_capacity(&w->canvas, (uint32_t)content_w, (uint32_t)content_h,
	                          cap_w, cap_h) != 0) {
		surface_free(&w->content);
		kfree(w);
		return NULL;
	}
	surface_fill_rect(&w->content,
	                  (rect_t){0, 0, content_w, content_h}, WINDOW_CONTENT_INITIAL);
	surface_fill_rect(&w->canvas,
	                  (rect_t){0, 0, content_w, content_h}, WINDOW_CONTENT_INITIAL);

	w->id = s_next_id++;
	w->flags = flags;
	// Latched from the CREATION flags so a later chord cannot change it —
	// see GUI_WINDOW_POPUP.
	if ((flags & GUI_WINDOW_NO_DECORATIONS) && (flags & GUI_WINDOW_PINNED))
		w->flags |= GUI_WINDOW_POPUP;
	w->frame = frame;
	strncpy(w->title, title ? title : "", GUI_WINDOW_TITLE_MAX);
	w->title[GUI_WINDOW_TITLE_MAX - 1] = '\0';

	// Sample visibility and activation after off-lock allocation. A
	// minimized or background owner can acquire a question without focus.
	w->front = s_front && (popup_owner_id || modal_parent) && wm_focus_root(w) == s_front;
	if (modal_parent) {
		modal_parent->closeAskedTick = 0;
		gui_block_parent(modal_parent);
		w->flags |= modal_parent->flags & GUI_WINDOW_MINIMIZED;
		link_above(w, modal_parent);
		if (s_focused == modal_parent) focus_window(w);
	} else {
		link_on_top(w);
		if (!(flags & GUI_WINDOW_START_UNFOCUSED) || s_focused == NULL)
			focus_window(w);
	}
	gui_damage_add_locked(w->frame);

	printd(DEBUG_GUI, "wm: created window %u '%s' at (%d,%d) %dx%d\n",
		w->id, w->title, frame.x, frame.y, frame.w, frame.h);
	return w;
}

void wm_destroy(window_t *w)
{
	// FIRST: whatever the compositor is holding this window BY — a titlebar
	// drag, a Ctrl+Alt gesture, a rubber band — stops naming it now, while the
	// pointer is still valid to compare. See gui_grab_release's comment for
	// the use-after-free this closes.
	gui_grab_release(w);

	gui_damage_add_locked(w->frame);   // repaint what the window covered
    w->retiring = true;
    if (s_focused == w) {
        window_t *next = immediate_owner(w);
        if (next && (next->owner != w->owner || next->retiring || wm_is_hidden(next)))
            next = NULL;
        if (next) wm_raise(next);
        else {
            next = w->below;
            while (next && (next->retiring || wm_is_hidden(next))) next = next->below;
            if (!next) {
                next = s_top;
                while (next && (next->retiring || wm_is_hidden(next))) next = next->below;
            }
            focus_window(next);
        }
    }
    // A full-screen front whose focus sat in a popup it owns: the band must
    // not name a window that is about to be freed.
    if (s_front == w)
        front_set(NULL, NULL);
    if (w->flags & GUI_WINDOW_FULL_SCREEN)
        s_fs_gone++;
    unlink_window(w);
	surface_free(&w->canvas);
	surface_free(&w->content);
	kfree(w);
}

window_t *wm_topmost_at(int32_t x, int32_t y)
{
	for (window_t *w = s_top; w; w = w->below)
		if (!wm_is_hidden(w) && rect_contains_point(w->frame, x, y))
			return w;
	return NULL;
}

void wm_raise(window_t *w)
{
	window_t *old_focus = s_focused;

	// Restack the pair without an intermediate focus event. The blocked
	// parent must stay below its prompt even in the full-screen band.
	window_t *parent = modal_parent(w);
	window_t *child = parent ? w : wm_modal_child(w);
	if (child) {
		restack_pair(parent ? parent : w, child);
		w = child;
	} else if (!at_band_top(w) && w != s_front) {
		unlink_window(w);
		link_on_top(w);
		// Newly exposed stacking: repaint the whole raised frame.
	}
	focus_window(w);

	// Titlebars repaint on focus change (color flips on both windows).
	if (old_focus && old_focus != w)
		gui_damage_add_locked(old_focus->frame);
	gui_damage_add_locked(w->frame);
}

// THE DESKTOP DECLINES THE WM VERBS THAT WOULD MAKE IT VANISH OR FLOAT.
// Guarded HERE, at the setters, rather than at the chord handlers: the
// chords are one caller among several (the client syscalls are another, and
// a taskbar will be a third), and a rule enforced at the door every caller
// walks through cannot be forgotten by the next one. Pin is included
// because "always on top" and "always at the bottom" are a contradiction,
// not a preference.
static bool desktop_declines(const window_t *w, const char *verb)
{
	if (!(w->flags & GUI_WINDOW_DESKTOP))
		return false;
	printd(DEBUG_GUI, "wm: %s declined — window %u is the desktop\n",
	       verb, w->id);
	return true;
}

// A POPUP DECLINES THE CHROME VERBS, at the same door and for the same
// reason. What a popup is, and why it is a latched bit, is
// GUI_WINDOW_POPUP's comment in window.h.
//
// MAXIMIZE is the hazard: a full-screen menu cannot dismiss itself, because
// dismissal is focus-loss and nothing else is left to click. DECORATE shifts
// the frame out from under the geometry the program placed itself by;
// MINIMIZE hides a window whose program goes on polling it. Move and resize
// are deliberately NOT here — they leave a popup usable, just misplaced.
static bool popup_declines(const window_t *w, const char *verb)
{
	if (!(w->flags & GUI_WINDOW_POPUP))
		return false;
	printd(DEBUG_GUI, "wm: %s declined — window %u is a popup\n", verb, w->id);
	return true;
}

// FULL SCREEN DECLINES THE GEOMETRY VERBS: the frame is the screen's until
// the window leaves, and a maximize, a decoration toggle or a move applied
// underneath would change a frame nobody can see, or the screen-sized one.
// Leave first (GUI_WINDOW_FULL_SCREEN).
static bool full_screen_declines(const window_t *w, const char *verb)
{
	if (!(w->flags & GUI_WINDOW_FULL_SCREEN))
		return false;
	printd(DEBUG_GUI, "wm: %s declined — window %u is full screen\n", verb, w->id);
	return true;
}

void wm_set_title(window_t *w, const char *title, bool utf8)
{
	char next[GUI_WINDOW_TITLE_MAX];
	strncpy(next, title ? title : "", GUI_WINDOW_TITLE_MAX);
	next[GUI_WINDOW_TITLE_MAX - 1] = '\0';
	uint32_t flags = utf8 ? (w->flags | GUI_WINDOW_TITLE_UTF8)
	                      : (w->flags & ~GUI_WINDOW_TITLE_UTF8);
	if (flags == w->flags && strncmp(next, w->title, GUI_WINDOW_TITLE_MAX) == 0)
		return;
	strncpy(w->title, next, GUI_WINDOW_TITLE_MAX);
	w->flags = flags;
	// The encoding bit changes how the text is drawn and no inset
	// (decoration_insets does not read it), so the frame and content stay
	// put and only the titlebar is repainted. A window showing no titlebar
	// has nothing to repaint; showing it again repaints the frame.
	if (wm_has_titlebar(w->flags))
		gui_damage_add_locked((rect_t){w->frame.x, w->frame.y, w->frame.w,
		                               wm_chrome_top(w->flags)});
	printd(DEBUG_GUI, "wm: window %u retitled '%s'\n", w->id, w->title);
}

void wm_corner_return_focus(window_t *w)
{
	if (!s_focused || s_focused->owner != w->owner) return;
	window_t *recent = NULL;
	for (window_t *p = s_top; p; p = p->below) {
		if (p->owner == w->owner || p->retiring || wm_is_hidden(p) || (p->flags & GUI_WINDOW_POPUP))
			continue;
		if (!recent || p->focusSerial > recent->focusSerial) recent = p;
	}
	if (recent) wm_raise(recent);
}

void wm_corner_policy(window_t *w, bool skip, bool attention)
{
	w->skip_switcher = skip;
	if (w->attention == attention) return;
	unlink_window(w);
	w->attention = attention;
	link_on_top(w);
	gui_damage_add_locked(w->frame);
}

void wm_set_pinned(window_t *w, bool pinned)
{
	window_t *parent = modal_parent(w);
	if (parent) w = parent;
	if (desktop_declines(w, "pin"))
		return;
	if (pinned == ((w->flags & GUI_WINDOW_PINNED) != 0))
		return;
	if (pinned)
		w->flags |= GUI_WINDOW_PINNED;
	else
		w->flags &= ~GUI_WINDOW_PINNED;
	window_t *child = wm_modal_child(w);
	if (!(w->flags & GUI_WINDOW_FULL_SCREEN))
		restack_pair(w, child);
	else {
		gui_damage_add_locked(w->frame);
		if (child) gui_damage_add_locked(child->frame);
	}
	input_event_t changed = {.type=INPUT_EVENT_WINDOW_PIN_CHANGED,.tick=kTicksSinceStart};
	wm_deliver_event(w, &changed);
	if (child) wm_deliver_event(child, &changed);
}

void wm_set_decorated(window_t *w, bool decorated)
{
	if (w->modal_owner_id || wm_modal_child(w) || desktop_declines(w,"decorate") || popup_declines(w,"decorate") ||
	    full_screen_declines(w,"decorate")) return;
	if (decorated == !(w->flags & GUI_WINDOW_NO_DECORATIONS)) return;
	uint32_t next_flags=decorated?w->flags & ~GUI_WINDOW_NO_DECORATIONS:w->flags | GUI_WINDOW_NO_DECORATIONS;
	os64_decor_insets_t before=wm_decoration_insets(w->flags),after=wm_decoration_insets(next_flags);
	bool maximized=(w->flags & GUI_WINDOW_MAXIMIZED)!=0;
	rect_t frame,restore=w->restoreFrame,old=w->frame;
	if (!decoration_frame(old,before,after,maximized,&frame) ||
		frame.w<(int32_t)wm_decoration_min_width(next_flags)) return;
	if (maximized) {
		int32_t cw=frame.w-after.left-after.right,ch=frame.h-after.top-after.bottom;
		if (cw<(int32_t)w->min_content_w || ch<(int32_t)w->min_content_h ||
			cw>(int32_t)w->canvas_cap_w || ch>(int32_t)w->canvas_cap_h ||
			!decoration_frame(restore,before,after,false,&restore) ||
			restore.w<(int32_t)wm_decoration_min_width(next_flags)) return;
	}
	gui_decoration_changed();
	w->flags=next_flags;
	if (maximized) { w->restoreFrame=restore; (void)wm_resize(w,frame); }
	else w->frame=frame;
	gui_damage_add_locked(rect_union(old,frame));
}

static void set_maximized(window_t *w, bool maximized, bool raise)
{
	// A desktop already fills the screen; "maximize" would be a no-op that
	// still clobbered restoreFrame, and un-maximizing would then shrink your
	// desktop to a window.
	if (wm_modal_child(w) || desktop_declines(w, "maximize") || popup_declines(w, "maximize") ||
	    full_screen_declines(w, "maximize"))
		return;
	if (maximized == ((w->flags & GUI_WINDOW_MAXIMIZED) != 0))
		return;
	if (maximized) {
		if (wm_decoration_disabled(w) & (1u<<OS64_DECOR_MAXIMIZE)) return;
		gui_geometry_changing(w);
		w->restoreFrame = w->frame;
		w->flags |= GUI_WINDOW_MAXIMIZED;
		// Interactive maximization raises and focuses the window so the
		// action is visible. Birth already placed it atop its band and
		// decided focus, including START_UNFOCUSED's existing-owner case.
		if (raise) wm_raise(w);
		wm_resize(w, (rect_t){0, 0, (int32_t)kFrameBuffer.width, (int32_t)kFrameBuffer.height});
	} else {
		// The saved rectangle may predate a larger application minimum (for
		// example, after changing fonts). Keep the maximized state and saved
		// rectangle until Restore can honor that size without clamping it.
		rect_t target = wm_clamp_frame(w, w->restoreFrame);
		if (target.w != w->restoreFrame.w || target.h != w->restoreFrame.h) {
			printd(DEBUG_GUI, "wm: window %u restore refused: saved content %dx%d, minimum %ux%u\n",
			       w->id, w->restoreFrame.w - 2 * wm_border_width(w->flags),
			       w->restoreFrame.h - wm_chrome_top(w->flags) - wm_border_width(w->flags),
			       w->min_content_w, w->min_content_h);
			return;
		}
		bool already_there = target.x == w->frame.x && target.y == w->frame.y &&
		                     target.w == w->frame.w && target.h == w->frame.h;
		gui_geometry_changing(w);
		if (already_there || wm_resize(w, target))
			w->flags &= ~GUI_WINDOW_MAXIMIZED;
	}
}

void wm_set_maximized(window_t *w, bool maximized)
{
	set_maximized(w, maximized, true);
}

void wm_maximize_at_birth(window_t *w)
{
	set_maximized(w, true, false);
}

void wm_set_minimized(window_t *w, bool minimized)
{
	// Restore selects the document in the switcher. The desktop has no
	// such entry, and a modal child shares its parent's entry.
	window_t *parent = modal_parent(w);
	if (parent) w = parent;
	window_t *child = wm_modal_child(w);
	if (desktop_declines(w, "minimize") || popup_declines(w, "minimize"))
		return;
	if (minimized == wm_is_hidden(w))
		return;
	if (minimized) {
		gui_geometry_changing(w);
		gui_cancel_decoration(w);
		w->flags |= GUI_WINDOW_MINIMIZED;
		gui_damage_add_locked(w->frame);   // what it covered comes back
		if (child) {
			gui_block_parent(child);
			child->flags |= GUI_WINDOW_MINIMIZED;
			gui_damage_add_locked(child->frame);
		}
		if (s_focused == w || (child && s_focused == child)) {
			// Focus goes to the most recently used VISIBLE window — which is
			// what Alt+Tab would have picked — not merely the next one down
			// the stack. NULL if nothing is left showing; keys then go
			// nowhere, which beats going somewhere invisible.
			window_t *next = NULL;
			for (window_t *c = s_top; c; c = c->below)
				if (!c->retiring && !wm_is_hidden(c) && (next == NULL || c->focusSerial > next->focusSerial))
					next = c;
			focus_window(next);
			if (next)
				gui_damage_add_locked(next->frame);   // its titlebar turns blue
		}
	} else {
		w->flags &= ~GUI_WINDOW_MINIMIZED;
		if (child) child->flags &= ~GUI_WINDOW_MINIMIZED;
		wm_raise(w);   // back on top, focused, damaged
	}
}

// Would the window take the screen's size, chrome-less, without clamping?
// The question maximize's titlebar button and Ctrl+Alt+M are withheld by
// (wm_decoration_disabled: does wm_clamp_frame's minimum or reservation
// change the screen-sized frame?), asked of full screen's content, which
// has no chrome and so no decoration minimum. Not the same answer: a
// minimum a little under the screen withholds maximize, whose chrome eats
// into the screen, and still fits full screen.
static bool wm_full_screen_fits(const window_t *w)
{
	return kFrameBuffer.width >= w->min_content_w && kFrameBuffer.height >= w->min_content_h &&
	       kFrameBuffer.width <= w->canvas_cap_w && kFrameBuffer.height <= w->canvas_cap_h;
}

wm_full_screen_result_t wm_set_full_screen(window_t *w, bool on, bool by_chord)
{
	if (on == ((w->flags & GUI_WINDOW_FULL_SCREEN) != 0))
		return WM_FULL_SCREEN_DONE;
	if (w->modal_owner_id || (on && wm_modal_child(w)) || desktop_declines(w, "full screen") || popup_declines(w, "full screen"))
		return WM_FULL_SCREEN_DECLINED;
	rect_t screen = {0, 0, (int32_t)kFrameBuffer.width, (int32_t)kFrameBuffer.height};
	if (on) {
		// The person must be using it: its own focus chain holds focus, and
		// the glass is the desktop's rather than a text terminal's. A program
		// in the background cannot take the screen.
		if (wm_focus_root(s_focused) != w || wm_is_hidden(w) || !gui_owns_glass())
			return WM_FULL_SCREEN_UNFOCUSED;
		if (!wm_full_screen_fits(w))
			return WM_FULL_SCREEN_NO_FIT;
		gui_geometry_changing(w);
		gui_cancel_decoration(w);
		w->fullFrom = w->frame;
		w->flags |= GUI_WINDOW_FULL_SCREEN;   // the insets are 0 from here
		(void)wm_resize(w, screen);
	} else {
		gui_geometry_changing(w);
		gui_cancel_decoration(w);
		w->flags &= ~GUI_WINDOW_FULL_SCREEN;
		// Back exactly where it was: the saved frame, which is the screen
		// with chrome when the window was maximized before, through the
		// same clamp as every resize (a minimum raised meanwhile wins).
		(void)wm_resize(w, w->fullFrom);
	}
	w->blank_until_publish = true;
	gui_damage_add_locked(rect_union(w->frame, screen));
	if (on) {
		s_fs_entered++;
		s_fs_entered_by_chord += by_chord;
	} else {
		s_fs_left++;
		s_fs_left_by_chord += by_chord;
	}
	// Band 3 is the focused full-screen window's: re-reading focus moves the
	// window in on entering and out on leaving.
	bool was_front = w->front;
	front_set(front_for(s_focused), wm_focus_root(s_focused));
	// Leaving from beneath another window: front_set moved nothing, but a
	// pin the window kept ranks it in band 2 again (band_of), so it is
	// relinked at that band's top.
	if (!on && !was_front && (w->flags & GUI_WINDOW_PINNED))
		restack_pair(w, wm_modal_child(w));
	input_event_t ev = {.type = INPUT_EVENT_WINDOW_FULL_SCREEN, .tick = kTicksSinceStart};
	wm_deliver_event(w, &ev);
	printd(DEBUG_GUI, "wm: window %u %s full screen\n", w->id, on ? "entered" : "left");
	return WM_FULL_SCREEN_DONE;
}

bool wm_full_screen_blank_end(window_t *w, rect_t local)
{
	if (!w->blank_until_publish)
		return false;
	w->blank_until_publish = false;
	s_fs_blank_ends++;
	if (local.x != 0 || local.y != 0 || (uint32_t)local.w != w->content.width ||
	    (uint32_t)local.h != w->content.height) {
		uint64_t t0 = micros_now();
		surface_fill_rect(&w->content, (rect_t){0, 0, (int32_t)w->content.width, (int32_t)w->content.height},
		                  GUI_COLOR_BLACK);
		uint64_t took = micros_now() - t0;
		s_fs_blank_fills++;
		if (took > s_fs_blank_fill_worst_us)
			s_fs_blank_fill_worst_us = took;
	}
	return true;
}

void wm_move(window_t *w, int32_t x, int32_t y)
{
	if (w->attention) wm_corner_policy(w, w->skip_switcher, false);
	if (full_screen_declines(w, "move"))
		return;
	gui_cancel_decoration(w);
	// A moved window is no longer "the maximized one": the user took its
	// geometry back (see GUI_WINDOW_MAXIMIZED). Cleared before the move so a
	// restore can never return it to a place it has since left.
	w->flags &= ~GUI_WINDOW_MAXIMIZED;
	rect_t old = w->frame;
	w->frame.x = x;
	w->frame.y = y;
	gui_damage_add_locked(rect_union(old, w->frame));
}

// The client API's own ceiling: a window may be CREATED bigger than the
// screen (up to WINDOW_CAP_MAX a side), so capacity can never simply be "the
// screen" — it is the screen or the window, whichever is larger.
#define WINDOW_CAP_MAX 4096u
// Published to ring 3 as OS64_GUI_WINDOW_DIM_MAX (Codex #30 rd6), so an app
// can clamp before it asks; pinned here the way the title capacity is above.
_Static_assert(WINDOW_CAP_MAX == OS64_GUI_WINDOW_DIM_MAX,
               "gui/window.c and abi os64/gui.h disagree on the largest window side");

// ...OR THE SCREEN, WHICHEVER IS LARGER (Codex #31 rd2). 4096 was a bare
// constant in gui_window_create, and a framebuffer wider than that — a 5K
// panel is 5120 across — would have refused the desktop shell's own
// fullscreen window at the door, before it read gui.conf, so nothing in the
// GUI would have started. The screen is the one size every window system
// must be able to hold. ONE function answers the ceiling for both the
// create check and the capacity clamp below, because two copies of it were
// how the constant and the screen disagreed in the first place.
uint32_t wm_dim_max(void)
{
	uint32_t m = WINDOW_CAP_MAX;
	if (kFrameBuffer.width > m)  m = kFrameBuffer.width;
	if (kFrameBuffer.height > m) m = kFrameBuffer.height;
	return m;
}

void wm_canvas_capacity_for(int32_t content_w, int32_t content_h, bool popup_capacity,
                            uint32_t *cap_w, uint32_t *cap_h)
{
    uint32_t cw = popup_capacity ? (uint32_t)content_w : kFrameBuffer.width;
    uint32_t ch = popup_capacity ? (uint32_t)content_h : kFrameBuffer.height;

	// Never smaller than what the window already is, or the surface it is
	// asked to hold would not fit its own reservation.
	if (content_w > 0 && (uint32_t)content_w > cw)
		cw = (uint32_t)content_w;
	if (content_h > 0 && (uint32_t)content_h > ch)
		ch = (uint32_t)content_h;

	if (cw > wm_dim_max())
		cw = wm_dim_max();
	if (ch > wm_dim_max())
		ch = wm_dim_max();

	*cap_w = cw;
	*cap_h = ch;
}

rect_t wm_clamp_frame(const window_t *w, rect_t frame)
{
	// Frame in, content out — the same inset wm_create applies, so the two
	// can never disagree about where the client area begins.
	int32_t content_w = frame.w - 2 * wm_border_width(w->flags);
	int32_t content_h = frame.h - wm_chrome_top(w->flags) - wm_border_width(w->flags);

	int32_t decor_min=(int32_t)wm_decoration_min_width(w->flags)-2*wm_border_width(w->flags);
	if (content_w<decor_min) content_w=decor_min;
	// Clamp into [minimum, reservation]. Clamping rather than refusing is
	// deliberate: this is driven by a mouse, and a drag that runs past a
	// limit should STOP at the limit, not abandon the whole gesture.
	if (content_w < (int32_t)w->min_content_w)
		content_w = (int32_t)w->min_content_w;
	if (content_h < (int32_t)w->min_content_h)
		content_h = (int32_t)w->min_content_h;
	if ((uint32_t)content_w > w->canvas_cap_w)
		content_w = (int32_t)w->canvas_cap_w;
	if ((uint32_t)content_h > w->canvas_cap_h)
		content_h = (int32_t)w->canvas_cap_h;

	// Re-derive the frame from the clamped content so the chrome the
	// compositor draws and the surface the client draws stay the same window.
	frame.w = content_w + 2 * wm_border_width(w->flags);
	frame.h = content_h + wm_chrome_top(w->flags) + wm_border_width(w->flags);
	return frame;
}

bool wm_set_min_size(window_t *w, uint32_t width, uint32_t height)
{
    uint32_t floor_w = GUI_WINDOW_MIN_CONTENT_W, floor_h = GUI_WINDOW_MIN_CONTENT_H;
    if (w->flags & GUI_WINDOW_POPUP) {
        if (floor_w > w->canvas_cap_w) floor_w = w->canvas_cap_w;
        if (floor_h > w->canvas_cap_h) floor_h = w->canvas_cap_h;
    }
    if (width < floor_w) width = floor_w;
    if (height < floor_h) height = floor_h;
	if (width > w->canvas_cap_w || height > w->canvas_cap_h)
		return false;
	// A full-screen window's content is the screen, and must not be below
	// its minimum while it stays there.
	if ((w->flags & GUI_WINDOW_FULL_SCREEN) &&
	    (width > kFrameBuffer.width || height > kFrameBuffer.height))
		return false;
	if (width != w->min_content_w || height != w->min_content_h) {
		gui_geometry_changing(w);
		// An outline computed with the previous limits must not commit later.
		gui_cancel_resize(w);
		gui_cancel_decoration(w);
		gui_damage_add_locked(w->frame);
		w->min_content_w = width;
		w->min_content_h = height;
	}
	// A full-screen window keeps the screen's size; leaving applies the new
	// minimum through wm_resize's clamp.
	if (!(w->flags & GUI_WINDOW_FULL_SCREEN))
		wm_resize(w, w->frame);
	return true;
}

bool wm_resize(window_t *w, rect_t frame)
{
	if (w->attention) wm_corner_policy(w, w->skip_switcher, false);
	// The SAME clamp the rubber band previewed with — one function, so what
	// the user let go of is what they get. (When these were two copies of the
	// arithmetic they would have agreed right up until the first time one of
	// them changed.)
	frame = wm_clamp_frame(w, frame);
	int32_t content_w = frame.w - 2 * wm_border_width(w->flags);
	int32_t content_h = frame.h - wm_chrome_top(w->flags) - wm_border_width(w->flags);

	uint32_t old_cw = w->content.width;
	uint32_t old_ch = w->content.height;
	rect_t old_frame = w->frame;

	// The frame's own size counts too: a change of insets (full screen's
	// edge) can change the frame and leave the content as it was.
	if (frame.x == old_frame.x && frame.y == old_frame.y &&
	    frame.w == old_frame.w && frame.h == old_frame.h &&
	    (uint32_t)content_w == old_cw && (uint32_t)content_h == old_ch)
		return false;   // a gesture that ended where it started

	gui_cancel_decoration(w);
	// The resize itself: two size fields. No allocation, no copy, no pixel
	// relocation — the reservation already holds every pixel either surface
	// will ever address, at offsets that do not move because pitch does not
	// move. A false here would mean the capacity bookkeeping had gone wrong;
	// leave the window exactly as it was and say so.
	if (!surface_set_size(&w->content, (uint32_t)content_w, (uint32_t)content_h,
	                      w->canvas_cap_w, w->canvas_cap_h) ||
	    !surface_set_size(&w->canvas, (uint32_t)content_w, (uint32_t)content_h,
	                      w->canvas_cap_w, w->canvas_cap_h)) {
		printd(DEBUG_GUI, "wm: window %u resize to %dx%d refused by its own capacity %ux%u\n",
			w->id, content_w, content_h, w->canvas_cap_w, w->canvas_cap_h);
		surface_set_size(&w->content, old_cw, old_ch, w->canvas_cap_w, w->canvas_cap_h);
		surface_set_size(&w->canvas, old_cw, old_ch, w->canvas_cap_w, w->canvas_cap_h);
		return false;
	}

	// Paint what growing newly exposed. Those pixels are whatever the buffer
	// last held there — zeroes on a first grow, an older frame's picture on a
	// second — and the client cannot fix them until it processes the resize
	// event below. BOTH surfaces get it for the same reason wm_create fills
	// both: content is what the compositor shows in the meantime, and canvas
	// is what a PARTIAL publish would otherwise snapshot garbage from.
	rect_t grown[2];
	int grown_count = 0;
	if ((uint32_t)content_w > old_cw)
		grown[grown_count++] = (rect_t){(int32_t)old_cw, 0,
		                                content_w - (int32_t)old_cw, content_h};
	if ((uint32_t)content_h > old_ch)
		grown[grown_count++] = (rect_t){0, (int32_t)old_ch,
		                                content_w, content_h - (int32_t)old_ch};
	for (int i = 0; i < grown_count; i++) {
		surface_fill_rect(&w->content, grown[i], WINDOW_CONTENT_INITIAL);
		surface_fill_rect(&w->canvas, grown[i], WINDOW_CONTENT_INITIAL);
	}

	w->frame = frame;
	gui_damage_add_locked(rect_union(old_frame, w->frame));

	// Tell the owner to refresh its surface and layout after a size change.
	// This covers automatic adjustments as well as gestures; the compositor
	// separately reports completed user placement for preference persistence.
	input_event_t ev = {
		.type = INPUT_EVENT_WINDOW_RESIZE,
		.resize = { .w = content_w, .h = content_h },
		.tick = kTicksSinceStart,
	};
	wm_deliver_event(w, &ev);

	printd(DEBUG_GUI, "wm: window %u resized to %dx%d content at (%d,%d)\n",
		w->id, content_w, content_h, frame.x, frame.y);
	return true;
}

void wm_census_locked(uint32_t *count, uint64_t *surface_bytes)
{
	uint32_t n = 0;
	uint64_t bytes = 0;

	for (const window_t *w = s_bottom; w; w = w->above) {
		n++;
		uint64_t cap_bytes = (uint64_t)w->canvas_cap_w * w->canvas_cap_h * 4;
		// content is always kmalloc'd at capacity...
		bytes += cap_bytes;
		// ...and the canvas is either the same kind of buffer (kernel-backed
		// windows) or a page-rounded task extent, which is the number that
		// actually left the physical allocator.
		bytes += (w->canvas_task_phys != 0)
		             ? (uint64_t)w->canvas_pages * PAGE_SIZE
		             : cap_bytes;
	}

	*count = n;
	*surface_bytes = bytes;
}

window_t *wm_window_by_id(uint32_t id)
{
	for (window_t *w = s_bottom; w; w = w->above)
		if (w->id == id)
			return w;
	return NULL;
}

window_t *wm_focused(void)
{
	return s_focused;
}

uint64_t wm_focus_owner(void)
{
	return __atomic_load_n(&s_focus_owner, __ATOMIC_ACQUIRE);
}

size_t wm_recency_ids(uint32_t *ids, size_t max)
{
	// Insertion-sort by focusSerial, newest first, as the z-list is walked.
	// Sixteen entries at most; the sort is the simplest thing that is
	// obviously right, which is the correct tool at this size.
	uint64_t serials[ALTTAB_RING_MAX];
	size_t n = 0;
	if (max > ALTTAB_RING_MAX)
		max = ALTTAB_RING_MAX;
	for (window_t *w = s_top; w; w = w->below) {
		// Dialog focus stamps the document's recency. Selecting the
		// document resolves its current prompt when the hold ends.
		if (w->modal_owner_id || w->skip_switcher || (w->flags & (GUI_WINDOW_DESKTOP | GUI_WINDOW_POPUP)))
			continue;
		size_t i = n;
		while (i > 0 && serials[i - 1] < w->focusSerial) {
			if (i < max) { ids[i] = ids[i - 1]; serials[i] = serials[i - 1]; }
			i--;
		}
		if (i < max) { ids[i] = w->id; serials[i] = w->focusSerial; }
		if (n < max)
			n++;
	}
	return n;
}

static void wake_waiter(window_t *w)
{
	// Aim a wake at the event_wait-er. Runs in THREAD context under
	// kGuiLock — the compositor's thread, or a client's own thread inside a
	// create/destroy/ring syscall or appearance publication, since those deliver
	// from there. Never an ISR under either, which is what invariant 4 needs.
	// The wake takes only the scheduler queue lock inside, no trigger: the
	// woken thread runs on the next scheduler pass, which is the latency
	// the design already accepted. A waiter still mid-park keeps its backstop
	// and is OWED the wake, which the requeue that parks it pays — owed
	// under kGuiLock, the lock the waiter registers and voids under, so the
	// debt cannot outlive its wait (WAKE_OWED.md). The slot is NOT cleared
	// here: the waiter owns its registration, and a redundant wake at worst
	// re-checks an empty queue.
	if (w->waiter != NULL)
		scheduler_wake_or_owe(w->waiter);
}

bool wm_modal_close(window_t *w, uint64_t tick)
{
    if (gui_event_queue_modal_close(&w->event_queue, tick, GUI_CLOSE_ESCALATE_TICKS))
        return true;
    wake_waiter(w);
    return false;
}

void wm_deliver_event(window_t *w, const input_event_t *ev)
{
	int stored = gui_event_queue_push(&w->event_queue, ev);
	if (!stored) return;
	if (stored == 2)
		printd(DEBUG_GUI, "wm: window %u queue full — oldest event evicted to deliver a focus change\n", w->id);

	wake_waiter(w);
}

void wm_appearance_changed(uint64_t generation)
{
    input_event_t ev = {
        .type = INPUT_EVENT_APPEARANCE,
        .appearance = { .generation_lo = (uint32_t)generation,
                        .generation_hi = (uint32_t)(generation >> 32) },
        .tick = kTicksSinceStart,
    };
    for (window_t *w = s_top; w; w = w->below)
        wm_deliver_event(w, &ev);
}

bool wm_pop_event(window_t *w, input_event_t *out)
{
	return gui_event_queue_pop(&w->event_queue, out);
}

// Draw one window's chrome + content into the damaged part of the backbuffer.
//
// STRICTLY INSIDE `damage` — that is the contract, and it is load-bearing.
// This function used to paint the window's WHOLE frame and lean on a comment
// that said stray pixels were harmless because "backbuffer pixels outside the
// damage simply get rewritten with what they already showed." That was true
// only while a frame carried exactly ONE damage rect. The moment damage became
// a LIST (2026-08-18), painting outside rect i landed inside rect j — already
// composited in correct z-order, not yet flushed — so a lower window's repaint
// erased a higher window's pixels there and rect j pushed the wreckage to the
// glass. It showed up on the P5 as the console's background bleeding into
// gbounce: on raise, and as a trail behind the ball that appeared ONLY while
// the mouse moved over the console (a cursor rect over the console is exactly
// what makes the console repaint). Chris found it in an hour.
//
// The view makes the contract structural rather than remembered: pass the
// damage rect, draw in its coordinates, and the clipping in surface.c cannot
// be talked out of it. It is also a straight win — a 25x25 ball no longer
// repaints an entire 768x480 console underneath it.
//
// AND EVERY PIXEL OF frame ∩ damage — the other half of the contract, and
// what lets a window claim its whole frame in the claim walk (OCCLUSION.md).
// Nothing is painted under a window, so a pixel it leaves alone shows
// whatever the backbuffer held last frame. It holds because the
// insets the decoration declares, the content sized to the frame minus
// those insets (wm_create, wm_resize) and the painting below agree, on both
// the decorated and the plain path, for every decoration view the kernel
// accepts. test_window_opacity paints each kind of window over a sentinel
// colour and fails on any that survives; the decoration's paint has the same
// test on the host against prepared views (test_decoration_host.c).
static void composite_one(surface_t *backbuffer, const window_t *w, rect_t damage)
{
	surface_t view = surface_view(backbuffer, damage);
	bool focused = (w == s_focused || w == active_title(s_focused));
	// Frame in VIEW coordinates; everything below is drawn in that space.
	rect_t f = {w->frame.x - damage.x, w->frame.y - damage.y,
	            w->frame.w, w->frame.h};

	if (s_decoration.header && wm_has_titlebar(w->flags)) {
		os64_decor_surface_t dst={view.pixels,view.width,view.height,view.pitch_px};
		size_t n=0;
		while (n<GUI_WINDOW_TITLE_MAX && w->title[n]) ++n;
		os64_decor_state_t state={w->decor_hover,w->decor_pressed,wm_decoration_disabled(w),
			(w->flags & GUI_WINDOW_MAXIMIZED)!=0};
        os64_decor_header_t filtered;
        window_recipe(s_decoration.header,w->flags,&filtered);
        os64_decor_view_t effective=s_decoration;effective.header=&filtered;
		(void)os64_decor_paint(&effective,&dst,
			(os64_decor_rect_t){f.x,f.y,f.w,f.h},
			(os64_decor_rect_t){0,0,(int32_t)view.width,(int32_t)view.height},
			true,focused,wm_is_pinned(w),w->title,n,
			!(w->flags & GUI_WINDOW_TITLE_UTF8),&state);
	} else {
	// Border around everything (the titlebar overwrites the top edge) — for
	// every window that HAS one. The desktop does not: a border separates a
	// window from what is behind it, and there is nothing behind the desktop.
	// Drawing it put a 1px line around the edge of the screen that changed
	// colour whenever you clicked the wallpaper, which reads as a rendering
	// fault rather than as focus (Chris, the first afternoon the shell ran).
	if (wm_border_width(w->flags) > 0)
		surface_draw_rect(&view, f, wm_border_color(focused));

	// Titlebar with centered-ish title text (8px/glyph, 16px tall font) —
	// unless the window declined one, in which case the border IS the chrome
	// and focus shows only in the border's color.
	if (wm_has_titlebar(w->flags)) {   // not the bit: a desktop has none regardless (window.h)
		rect_t bar = {f.x + GUI_BORDER_WIDTH, f.y + GUI_BORDER_WIDTH,
		              f.w - 2 * GUI_BORDER_WIDTH, GUI_TITLEBAR_HEIGHT - GUI_BORDER_WIDTH};
		uint32_t bar_color = focused ? WINDOW_TITLEBAR_FOCUSED : WINDOW_TITLEBAR_UNFOCUSED;
		surface_fill_rect(&view, bar, bar_color);

		size_t title_len = 0;
		while (w->title[title_len] && title_len < GUI_WINDOW_TITLE_MAX - 1)
			title_len++;
		// Text clips per glyph cell against the view, so a titlebar sliced down
		// the middle by a damage rect draws its half-glyph and stops.
		char fallback[GUI_WINDOW_TITLE_MAX*2];
		const char *paint_title=w->title;
		if (w->flags & GUI_WINDOW_TITLE_UTF8) {
			size_t at=0,n=0;
			while (at<title_len) {
				os64_w1_cluster_t d=os64_w1_decode((const uint8_t *)w->title,title_len,at,false);
				fallback[n++]=(d.scalar>=32 && d.scalar<=255)?(char)d.scalar:'?';
				if (d.extra_marker) fallback[n++]='?';
				at=d.end;
			}
			paint_title=fallback;title_len=n;
		}
        int32_t title_room=bar.w-12-((w->flags & GUI_WINDOW_HAS_SETTINGS)?28:0)-
            (wm_is_pinned(w)?14:0);
        if(title_len>(size_t)(title_room>0?title_room/8:0))title_len=(size_t)(title_room>0?title_room/8:0);
		surface_draw_text(&view,bar.x+6,bar.y+(bar.h-16)/2,
			paint_title,title_len,GUI_COLOR_WHITE,bar_color);

        if(w->flags & GUI_WINDOW_HAS_SETTINGS) {
            rect_t r=fallback_settings(w);r.x+=f.x;r.y+=f.y;
            uint32_t ink=GUI_COLOR_WHITE;
            if(w->decor_hover==OS64_DECOR_SETTINGS || w->decor_pressed==OS64_DECOR_SETTINGS)
                surface_fill_rect(&view,r,WINDOW_TITLEBAR_UNFOCUSED);
            for(int line=-1;line<=1;++line) {
                int32_t y=r.y+r.h/2+line*4,x=r.x+r.w/2-5;
                surface_fill_rect(&view,(rect_t){x,y,11,1},ink);
                surface_fill_rect(&view,(rect_t){x+(line==0?7:3),y-1,1,3},ink);
            }
        }
		// Keep the pin indicator beside Settings when both are present.
		if (wm_is_pinned(w))
			surface_fill_rect(&view, (rect_t){bar.x + bar.w - 14 - ((w->flags & GUI_WINDOW_HAS_SETTINGS)?28:0), bar.y + (bar.h - 8) / 2, 8, 8},
			                  GUI_COLOR_WHITE);
	}

	}

	// Client content. Where it meets a placed plane, plane.c draws the two
	// together (VIDEO_PLANE.md § 3.4); the counts it adds to are the
	// compositor's, which is why the window is not const there. Elsewhere,
	// blit the WHOLE content rect at its view-space position
	// and let surface_blit clip both ends: it already mirrors destination
	// clipping back into the source origin, so the visible sliver comes from
	// the right pixels without any arithmetic here.
	rect_t content_screen = wm_content_rect_on_screen(w);
	// Across a full-screen edge, until the owner publishes at its new size:
	// black, and no plane (window_t.blank_until_publish). Cheaper than the
	// blit it replaces, and the old picture never shows at the new size.
	if (w->blank_until_publish) {
		surface_fill_rect(&view, (rect_t){content_screen.x - damage.x, content_screen.y - damage.y,
		                                  content_screen.w, content_screen.h}, GUI_COLOR_BLACK);
		return;
	}
	if (gui_planes_compose((window_t *)w, &view, damage, content_screen))
		return;
	surface_blit(&view, content_screen.x - damage.x, content_screen.y - damage.y,
	             &w->content,
	             (rect_t){0, 0, (int32_t)w->content.width, (int32_t)w->content.height});
}

bool wm_paint_window(surface_t *dst, const window_t *w, rect_t view)
{
	composite_one(dst, w, view);
	return s_decoration.header && wm_has_titlebar(w->flags);
}

// The frames a claim walk holds at once (visible.h). More visible windows
// than this is legal: the walk stops after the last frame it holds and the
// windows below it are painted the old way, as when the pieces run out.
#define WM_CLAIM_FRAMES 32

static inline visible_rect_t as_visible(rect_t r)
{
	return (visible_rect_t){r.x, r.y, r.w, r.h};
}

static inline rect_t as_rect(visible_rect_t r)
{
	return (rect_t){r.x, r.y, r.w, r.h};
}

static inline uint64_t area_of(rect_t r)
{
	return (uint64_t)r.w * (uint64_t)r.h;
}

// The visible windows above `stop` (all of them when NULL), top-down: their
// frames and the windows themselves, at most WM_CLAIM_FRAMES. Answers how
// many there are in all, which may be more than it wrote.
//
// A window claims its whole frame because it is opaque: composite_one
// writes every pixel of frame ∩ view. The day a window can be seen
// through, it must not claim here; it is painted over what is under it,
// not instead of it.
static int32_t claim_stack(const window_t *stop, visible_rect_t *frames, window_t **windows)
{
	int32_t n = 0;
	for (window_t *w = s_top; w && w != stop; w = w->below) {
		if (wm_is_hidden(w))
			continue;
		if (n < WM_CLAIM_FRAMES) {
			frames[n] = as_visible(w->frame);
			windows[n] = w;
		}
		n++;
	}
	return n;
}

// The old painter, for what a claim walk could not finish: the background,
// then every window touching `piece`, bottom-up and inside it, so the top
// one wins as it always did. The windows the walk consumed miss the piece
// by construction and are not painted at all.
static uint64_t paint_bottom_up(surface_t *backbuffer, const surface_t *background, rect_t piece)
{
	surface_blit(backbuffer, piece.x, piece.y, background, piece);
	uint64_t painted = area_of(piece);
	rect_t overlap;
	for (window_t *w = s_bottom; w; w = w->above)
		if (!wm_is_hidden(w) && rect_intersect(w->frame, piece, &overlap)) {
			composite_one(backbuffer, w, piece);
			painted += area_of(overlap);
		}
	return painted;
}

wm_composite_result_t wm_composite(surface_t *backbuffer, const surface_t *background, rect_t damage)
{
	wm_composite_result_t result = {0};
	visible_rect_t frames[WM_CLAIM_FRAMES];
	window_t *windows[WM_CLAIM_FRAMES];
	visible_piece_t pieces[VISIBLE_PIECES_MAX];
	int32_t total = claim_stack(NULL, frames, windows);
	int32_t consumed;
	int32_t n = visible_claim(as_visible(damage), frames,
	                          total < WM_CLAIM_FRAMES ? total : WM_CLAIM_FRAMES,
	                          pieces, VISIBLE_PIECES_MAX, &consumed);
	uint64_t covered = 0;
	for (int32_t i = 0; i < n; i++) {
		rect_t piece = as_rect(pieces[i].r);
		covered += area_of(piece);
		// A window paints what it claimed, once per piece and with the piece
		// as its view: one call with a wider view would paint over pieces
		// claimed by the windows above it.
		if (pieces[i].owner != VISIBLE_UNCLAIMED) {
			composite_one(backbuffer, windows[pieces[i].owner], piece);
			result.painted += area_of(piece);
		} else if (consumed == total) {
			// Under no window at all: the background's.
			surface_blit(backbuffer, piece.x, piece.y, background, piece);
			result.painted += area_of(piece);
		} else {
			result.painted += paint_bottom_up(backbuffer, background, piece);
			result.stopped = true;
		}
	}
	result.fault = covered != area_of(damage);
	return result;
}

size_t wm_visible_damage(const window_t *w, rect_t screen_rect, rect_t *out, size_t max)
{
	visible_rect_t frames[WM_CLAIM_FRAMES];
	window_t *windows[WM_CLAIM_FRAMES];
	visible_piece_t pieces[VISIBLE_PIECES_MAX];
	// A minimized window shows nothing, and coming back damages its frame.
	if (wm_is_hidden(w))
		return 0;
	int32_t total = claim_stack(w, frames, windows);
	int32_t consumed;
	int32_t n = visible_claim(as_visible(screen_rect), frames,
	                          total < WM_CLAIM_FRAMES ? total : WM_CLAIM_FRAMES,
	                          pieces, VISIBLE_PIECES_MAX, &consumed);
	// The unclaimed pieces are what can be seen. A walk that stopped early
	// leaves some under windows it never applied; they count as seen, which
	// is more damage and never less.
	size_t seen = 0;
	rect_t bounds = {0, 0, 0, 0};
	for (int32_t i = 0; i < n; i++) {
		if (pieces[i].owner != VISIBLE_UNCLAIMED)
			continue;
		rect_t piece = as_rect(pieces[i].r);
		bounds = seen == 0 ? piece : rect_union(bounds, piece);
		if (seen < max)
			out[seen] = piece;
		seen++;
	}
	if (seen <= max)
		return seen;
	out[0] = bounds;
	return 1;
}

// Is this rect inside ONE window above `w`? The cover sweep's test: two
// windows that jointly cover a window read as not covering it, so its
// client is told to stop only in the common shape, one window over
// another. wm_visible_damage answers the exact question, the day a
// consumer wants it (DEBTS).
//
// Like claim_stack it trusts a covering frame because every window is
// opaque; a window you can see through covers nothing.
bool wm_rect_is_occluded(const window_t *w, rect_t screen_rect)
{
	if (rect_is_empty(screen_rect))
		return true;   // nothing to draw is trivially invisible

	for (const window_t *above = w->above; above; above = above->above) {
		rect_t covered;
		if (wm_is_hidden(above))
			continue;   // a minimized window covers nothing
		// Fully inside means: the intersection IS the rect itself.
		if (rect_intersect(above->frame, screen_rect, &covered) &&
		    covered.x == screen_rect.x && covered.y == screen_rect.y &&
		    covered.w == screen_rect.w && covered.h == screen_rect.h)
			return true;
	}
	return false;
}

// The other half of occlusion: telling the CLIENT. The compositor side
// (publish drops damage nobody would see) got guicomp to zero under a
// stack of hidden windows; what was left was every hidden client still
// computing and painting frames for nobody, and the only cure for that
// lives in the client. So each frame, after the window manager has moved
// whatever it moved, every window is asked the same question publish asks
// — is your whole frame behind one window above you? — plus the two ways to
// be invisible that have nothing to do with stacking: minimized, and a text
// terminal holding the glass. A changed answer flips the flag and queues
// one event. The flag is the state and the event the nudge (gui.h says why
// a client must never trust the event alone).
//
// The desktop is a window like the others here: a ring-3 client that can
// animate and bind a frame clock, covered when a maximized window hides
// all of it or a text terminal holds the glass, and owed the same answer.
void wm_cover_sweep_locked(void)
{
	bool glass = gui_owns_glass();
	// Only the part of a frame that is ON the screen can be seen, and a
	// window can be moved wholly or partly off it (wm_move does not clamp).
	// So the question is asked of the frame's intersection with the screen:
	// nothing on screen is covered, and a sliver that is on screen counts
	// only if that sliver is behind something.
	rect_t screen = {0, 0, (int32_t)kFrameBuffer.width, (int32_t)kFrameBuffer.height};
	for (window_t *w = s_top; w; w = w->below) {
		rect_t on_screen;
		bool covered = !glass || wm_is_hidden(w) ||
		               !rect_intersect(w->frame, screen, &on_screen) ||
		               wm_rect_is_occluded(w, on_screen);
		bool was = (w->flags & GUI_WINDOW_COVERED) != 0;
		if (covered == was)
			continue;
		if (covered)
			w->flags |= GUI_WINDOW_COVERED;
		else
			w->flags &= ~GUI_WINDOW_COVERED;
		input_event_t ev = {
			.type = covered ? INPUT_EVENT_WINDOW_COVERED : INPUT_EVENT_WINDOW_UNCOVERED,
			.tick = kTicksSinceStart,
		};
		wm_deliver_event(w, &ev);
	}
}

void wm_frame_waiters_locked(uint32_t *shown, uint32_t *covered)
{
	uint32_t s = 0, c = 0;
	for (window_t *w = s_top; w; w = w->below) {
		if (!w->frame_wanted)
			continue;
		if (w->flags & GUI_WINDOW_COVERED)
			c++;
		else
			s++;
	}
	*shown = s;
	*covered = c;
}

uint32_t wm_frame_answer_locked(const input_event_t *answer, uint64_t before, uint32_t *held_back)
{
	uint32_t answered = 0, held = 0;
	for (window_t *w = s_top; w; w = w->below) {
		if (!w->frame_wanted || w->frame_epoch >= before)
			continue;
		if (w->flags & GUI_WINDOW_COVERED) {
			held++;
			continue;
		}
		w->frame_wanted = false;
		wm_deliver_event(w, answer);
		answered++;
	}
	*held_back = held;
	return answered;
}
