#ifndef GUI_EVENT_QUEUE_H
#define GUI_EVENT_QUEUE_H
#include "gui/input.h"

#define GUI_WINDOW_EVENTS_MAX 64
// Protected by kGuiLock. Input keeps ring order; pointer snapshots coalesce
// outside the ring and follow its drain, so old motions cannot undo a leave.
// Appearance generations coalesce separately and precede input to avoid
// starvation while a client continuously receives pointer motion.
// Doorbells and explicit placement edits coalesce outside the ring. A service
// cursor shares turns with ring/loss/close; appearance priority and pointer-after-
// drain are ordering constraints, not participants in that rotation. A frame
// answer coalesces too (the newest replaces an unread one) and is served
// right after appearance: it comes at most once per request, so it cannot
// starve the ring, and a program pacing itself by it must not wait behind a
// full one. A full-screen change coalesces the same way and is served after
// the frame answer: it carries no payload (the program reads get_state), so
// two changes unread are one, and a window the person took out of full
// screen must hear it even through a full ring. A repeat launch coalesces
// into a separate activation request for the primary window.
typedef struct gui_event_queue {
    input_event_t events[GUI_WINDOW_EVENTS_MAX];
    uint32_t head, tail;
    input_event_t pointer;
    bool pointer_pending;
    input_event_t appearance;
    bool appearance_pending;
    input_event_t frame;
    bool frame_pending;
    uint64_t full_screen_tick;
    bool full_screen_pending;
    bool activate_pending;
    uint32_t doorbell_mask;
    uint64_t doorbell_tick;
    bool doorbell_pending;
    input_event_t placement;
    bool placement_pending;
    // A modal Alt+F4 request survives ring overflow. close_ahead counts
    // older ring entries, including controls retained across input loss.
    uint32_t close_ahead;
    uint64_t close_tick;
    bool close_pending, close_armed;
    uint8_t service_next; // doorbell=0, placement=1, ring/loss/close=2
    // Pending loss purges queued gestures whose transitions may straddle
    // the gap. Window/control records survive and get turns between notices.
    bool lost_pending;
    // After reporting loss, yield to a retained control before reporting
    // another loss; repeated overflow must not starve close/focus/resize.
    bool lost_yield_control;
} gui_event_queue_t;

// 0 = dropped, 1 = stored, 2 = stored after evicting the oldest input.
int gui_event_queue_push(gui_event_queue_t *q, const input_event_t *ev);
// Called for distinct Alt+F4 presses on a focused dialog. True asks the
// compositor to terminate the owner after dropping the GUI lock.
bool gui_event_queue_modal_close(gui_event_queue_t *q, uint64_t now, uint64_t interval);
bool gui_event_queue_pop(gui_event_queue_t *q, input_event_t *out);
static inline bool gui_event_queue_pending(const gui_event_queue_t *q)
{
    return q->close_pending || q->head != q->tail || q->pointer_pending || q->appearance_pending ||
           q->activate_pending || q->frame_pending || q->full_screen_pending || q->doorbell_pending || q->placement_pending ||
           q->lost_pending;
}
#endif
