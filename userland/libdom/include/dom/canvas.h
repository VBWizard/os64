#ifndef OS64_DOM_CANVAS_H
#define OS64_DOM_CANVAS_H
#include <dom/dom.h>
#include <canvas/canvas.h>
#include <os64/font_provider.h>

typedef enum { OS64_DOM_IMAGE_PENDING, OS64_DOM_IMAGE_READY, OS64_DOM_IMAGE_BROKEN,
               OS64_DOM_IMAGE_REFUSED } os64_dom_image_status_t;
/* A synchronous read-only image loan. acquire does not enter script. READY
 * supplies source raster dimensions and origin-clean status; pixels=true also
 * asks for sRGB pixels, which are NULL, whatever the dimensions, for a
 * picture that draws nothing. density (zero-initialized providers default to 1 unless
 * density_set) converts source pixels to natural CSS dimensions. release is
 * called for every acquire, including status-only queries and refusal. Providers
 * must keep the view stable until release and may not lend decoder-private
 * storage that can change on a worker. A zeroed provider reports pending. */
typedef struct {
    draw2d_surface_t surface;
    bool origin_clean;
    void *token;
    double density;
    bool density_set;
    const char *current_src;         // borrowed until release
    /* The completed current request, zero for legacy providers. An event is
     * owed when it is not the one last reported, and an element adopted into
     * another document keeps that number, so a provider answering for
     * several documents gives no number twice. */
    uint64_t generation;
    bool pending, empty;            // pending replacement, or no selected source
    bool rows_missing;              // shown, with part of its file damaged or absent
    bool vector;                    // an SVG, which acquire_sized draws at any size
    bool no_size;                   // an SVG without both a width and a height in absolute lengths
} os64_dom_image_view_t;
typedef struct {
    os64_dom_image_status_t (*acquire)(void *,const os64_html_node_t *,bool pixels,os64_dom_image_view_t *);
    void (*release)(void *,os64_dom_image_view_t *);
    void *opaque;
    void (*update)(void *);         // task-boundary request submission, without script reentry
    /* A number that moves whenever any acquire's answer could, asked after
     * each update os64_dom_image_event makes, before a pass over the
     * wrapped image elements and after one, without script reentry. While
     * it and what the binding saw itself stay the same, a pass that found
     * nothing owed leaves the next nothing to find, and the next is not
     * made; moved by a pass or the update after it, it has the same call
     * make one more. NULL, or 0 returned, makes one pass a call. */
    uint64_t (*answers)(void *);
    /* acquire with pixels, of an SVG drawn `width` by `height`; what is no
     * SVG is lent as acquire lends it. NULL refuses. */
    os64_dom_image_status_t (*acquire_sized)(void *,const os64_html_node_t *,uint32_t width,uint32_t height,
        os64_dom_image_view_t *);
    /* An image bitmap the page asked for and did not get for this
     * browser's own reason, `why`, in English; its size, or zeros where
     * none was reached. For the host's record, without script reentry.
     * NULL hears none. */
    void (*bitmap_refused)(void *,uint32_t width,uint32_t height,const char *why);
} os64_dom_image_provider_t;
/* Pictures decoded from a Blob's bytes, each call made on the binding's
 * thread. submit copies the bytes and answers a handle, or NULL when it
 * takes no more; `owner` is the binding's, zero until submit names it. poll
 * answers 0 while it is decoded, 1 with a whole raster picture's pixels,
 * which stay until release, and -1 for bytes that are none. release ends a
 * handle in any state. A window's host may decode elsewhere and turns the
 * window's media queue (dom/media.h) once one is ready; a worker's decodes
 * inside poll and never answers 0, since a worker asks once, in the task
 * that settles the promise. */
typedef struct {
    void *(*submit)(uint64_t *owner,const uint8_t *bytes,size_t length);
    int (*poll)(void *job,draw2d_surface_t *pixels);
    void (*release)(void *job);
} os64_dom_bitmap_decode_t;
/* The host resolves its existing font families and lays out a retained run.
 * No script reentry. Inputs are borrowed for the call; success transfers run
 * ownership to the caller. No drawing state or markup crosses this boundary. */
typedef struct {
    os64_font_status_t (*layout)(void *,const os64_font_family_list_t *,bool bold,bool italic,
        uint32_t pixel_height,const uint8_t *,size_t,os64_text_run_t **);
    void *opaque;
} os64_dom_text_provider_t;
#pragma GCC visibility push(default)
/* Installs the decoder createImageBitmap(blob) uses, NULL or a table with a
 * member missing for none, with which every Blob is refused as no picture.
 * Not while one is being decoded. */
void os64_dom_set_bitmap_decode(os64_dom_t *,const os64_dom_bitmap_decode_t *);
void os64_dom_set_text(os64_dom_t *,const os64_dom_text_provider_t *);
/* A draw with valid arguments, timed after their conversion to avoid charging
 * reentrant script. A source that could not be borrowed has ready=false and
 * its lookup lasts through return. All timestamps use os64_js_ledger_now.
 * The observer borrows the record synchronously and must not enter JS. */
typedef struct {
    canvas_image_trace_t canvas;
    uint64_t began, acquired, finished;
    bool ready;
} os64_dom_image_draw_t;
typedef void (*os64_dom_draw_image_fn)(void *, const os64_dom_image_draw_t *);
void os64_dom_set_draw_image_observer(os64_dom_t *, os64_dom_draw_image_fn, void *);
void os64_dom_set_images(os64_dom_t *,const os64_dom_image_provider_t *);
/* Poll wrapped image elements for a completed request. No script enters here;
 * consume marks one event delivered before the host dispatches it as a task.
 * With the provider's answers, a poll when nothing could have changed since
 * one that found nothing walks no element. */
bool os64_dom_image_event(os64_dom_t *,const os64_html_node_t **,bool *failed,bool consume);
/* Asks the provider once about every image element the scripts of `dom`'s
 * cluster hold, each through the member whose document it is in, so a host
 * that is leaving the page has heard of each address given to one. The
 * poll above stops at the first event it owes. Owner thread, no script
 * entered. */
void os64_dom_images_read(os64_dom_t *dom);
/* After the host dispatches the load (failed false) or error event that
 * os64_dom_image_event answered for `node`, the decode() promises the image
 * had kept when that event was taken settle, as one task: resolved after a
 * load, rejected with EncodingError after an error or a change to the
 * source. A promise made after a change to the source during the event
 * waits for its own request's report. False, with `outcome` not written,
 * when none were kept. Owner thread, between tasks. */
bool os64_dom_image_settle(os64_dom_t *,const os64_html_node_t *node,bool failed,os64_js_outcome_t *outcome);
/* Borrow a read-only premultiplied bitmap from an existing context; never
 * creates a JS context. Applies pending resets. False for absent/lost/closed
 * contexts. The view expires at the next Canvas call or DOM mutation. */
bool os64_dom_canvas_bitmap(os64_dom_t *, const os64_html_node_t *, canvas_bitmap_t *);
/* Visit connected canvases with pending presentation damage: in a cluster,
 * those of every member's document, whichever member is passed (the node
 * says which document holds it), each connected to its own. No script runs;
 * the callback must not mutate the DOM or Canvas. A NULL damage pointer means
 * a pending reset and requires conservative invalidation. Otherwise width,
 * height and damage use bitmap coordinates; the record is borrowed for this
 * callback. Visiting does not acknowledge damage or apply pending resets. */
typedef void (*os64_dom_canvas_damage_fn)(void *,const os64_html_node_t *,uint32_t,uint32_t,
                                         const draw2d_damage_t *);
void os64_dom_canvas_visit_damage(os64_dom_t *,os64_dom_canvas_damage_fn,void *);
/* How many times a canvas of the cluster (or of the binding, outside one)
 * was drawn on, given a new size or reset, or put back in the tree: every
 * way a canvas comes onto the visit's list or gains damage there. While it
 * has not moved since a visit, another finds nothing that visit did not. */
uint64_t os64_dom_canvas_touches(const os64_dom_t *);
/* After synchronous successful consumption of this canvas, with no script
 * or DOM mutation between the bitmap lookup and acknowledgement. Failure
 * leaves damage pending. */
void os64_dom_canvas_painted(os64_dom_t *, const os64_html_node_t *);
#pragma GCC visibility pop
#endif
