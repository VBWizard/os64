#include "internal.h"
#include "os64/fmt.h"

/* POSTED MESSAGES (HTML § 9.3.3, "Posting messages"): window.postMessage,
 * onmessage and onmessageerror (WINDOW_DOCUMENT.md § P2b; IFRAME.md § The
 * cluster and the window proxy, postMessage). A window posts to itself or,
 * in a cluster, to another window through the WindowProxy its context's
 * `parent`, `top` and `frames[i]` answer; the proxy's own postMessage,
 * the one member a cross-origin window offers to call, takes the same steps
 * (d_window_post_message).
 *
 *   - Three windows take part, and each step names the one it uses. The
 *     TARGET is the window whose postMessage it is. The POSTER is the
 *     incumbent settings object's window (d_origin_binding): the script
 *     that called, or the one that prepared the callback calling, which is
 *     neither the method's window nor necessarily the current realm, and
 *     may be a window whose document left (below). The
 *     CURRENT realm, the method's own (the engine's current settings),
 *     writes the clone and owns the call's scratch, as StructuredSerialize
 *     has it; its DataCloneError is thrown in ctx, so it is of the realm
 *     of the function that was called (patch 0051). A binding without
 *     origin settings can
 *     name no other window (d_member_callback confines its postMessage to
 *     itself), so it is target and poster both.
 *   - postMessage(message, targetOrigin, transfer) and postMessage(message,
 *     {transfer, targetOrigin}): targetOrigin "*" is any document, "/" the
 *     poster's own origin (the default), and anything else must parse as
 *     an absolute URL, whose origin it is, or the call is a SyntaxError
 *     before the message is serialized. Then the message is written (the
 *     clone, clone.c), its transfer list's buffers detached and ports
 *     shipped (§ A PORT MOVES below), and queued at
 *     the target window: one task per message, oldest first, run by the
 *     host (os64_dom_message_fire). The message keeps the poster's origin,
 *     serialized, and its WindowProxy as the source.
 *   - A target whose document is no longer active is posted nothing: the
 *     call returns undefined, before the message is written or after, and
 *     detaches and ships nothing. Unlike HTML a message to one is not serialized, so
 *     it throws no DataCloneError. A current realm whose own document is
 *     no longer active, at the call or during it, refuses with
 *     InvalidStateError, as a retired activity's calls do; the target is
 *     asked first, so a retired window's kept method called on that window
 *     returns quietly. A POSTER whose document left posts, as Chrome 159's
 *     removed and navigated-away frames' code does (kit
 *     chrome_f36_retired.txt, `pm`): the message keeps its origin, and its
 *     source is its WindowProxy while its context still shows it (a removed
 *     frame's), null once the context shows another document. It posts
 *     through a live window's method (a same-origin target's own); across
 *     origins the method is the wrapper its own realm made, so the current
 *     realm is its retired one and the rule before refuses (Chrome's answer
 *     to that is not captured: DEBTS.md). Only a poster of a page that went
 *     refuses. A poster with origin settings and no
 *     browsing context refuses too: it has no WindowProxy to be the source,
 *     and its raw global is no other window's to hold.
 *   - The task: when the target's document is not of the targetOrigin's
 *     origin as it runs (binding origins compared as tuples, an opaque one
 *     by its token, so two opaque origins never match though both serialize
 *     "null"), the message is dropped without a word, as HTML drops it;
 *     when nothing could hear a message or a messageerror
 *     (os64_dom_listens), it is dropped without entering the engine, which
 *     no page can tell. Otherwise the clone is read in the target's realm
 *     and a MessageEvent `message` is fired at the window, its data the
 *     copy, its origin and source the poster's, its lastEventId "" and its
 *     ports those the message carried; a copy the reader refuses with an exception a script
 *     could catch fires `messageerror` instead, with the same origin and
 *     source and no data: a CryptoKey posted to a frame whose context is
 *     not secure, where there is no such interface (clone.c). The
 *     allocator's refusal and the deadline end the task
 *     (d_exception_catchable) rather than fire an event.
 *   - A message posted during a message's task is a task of its own, after
 *     the task that posted it: the setImmediate trick's whole premise. The
 *     host runs each window's tasks; one running a cluster fires each
 *     binding it hosts.
 *
 * MESSAGE CHANNELS (HTML § 9.4): `new MessageChannel()` makes two
 * entangled MessagePorts; what one posts goes to the other, a MessageEvent
 * with no origin and no source, fired at the port receiving it. A port's
 * messages ride its window's queue above as tasks of their own, so the
 * host runs them as it runs the window's (os64_dom_message_fire), each
 * port's in the order sent; a port that has not started (start(), or its
 * onmessage set) keeps what it is sent on a list of its own until it does,
 * and those join the queue then, behind whatever was posted meanwhile, as
 * the standard's separate task sources allow. Each port holds its partner,
 * traced, so an entangled pair lives while either is reachable, as a
 * scheduler's channel must (React posts to one port and hears on the
 * other); a queued message holds the port it goes to until its task runs.
 * close() disentangles the pair: what is posted after goes nowhere, and
 * what reached the closed port is dropped.
 *
 * A PORT MOVES (HTML § 9.4.4's transfer steps): either door's transfer
 * list may hold ports, which the message carries (clone.c § TRANSFER) and
 * which arrive as new ports in the receiving window, its event's ports.
 *   - Shipped once the post commits (d_port_ship): the sent port leaves its
 *     binding's list of ports, what was queued for it leaves the queue for
 *     its own list, in order, and it is inert from then on, as other
 *     browsers have it: start, close and postMessage on it do nothing and
 *     it hears nothing. Its partner still holds it, so what the partner
 *     posts meanwhile waits on that list.
 *   - Landed when the receiving task's event is made (d_port_land): the
 *     arrived port takes the partner, which now holds it instead, and the
 *     waiting messages, not started. A message posted to a partner that a
 *     getter sent on during the post follows it.
 *   - Given up when the message carrying it is freed unread (dropped,
 *     refused at its task, or its window departed): disentangled, its
 *     messages dropped, as if it had arrived and been closed. A message
 *     whose list holds the port it is posted to is serialized, its ports
 *     shipped, and given up whole (HTML's doomed message). So is one
 *     whose port a getter ships during its own post, where HTML fixes the
 *     target before serializing and would deliver it.
 *
 * The window's queue nodes are the receiving binding's memory, whichever
 * window posted them, and nothing bounds them (DEBTS.md); a port's are the
 * memory of the binding whose port posted them, and stay so wherever the
 * port they go to lands, since d_free charges a block back to the binding
 * that made it. A message's clone is the engine's, charged as the page's
 * own values are; the poster's window each window message holds is one of
 * the registry's values (messages_held). A port's message holds its port
 * instead, an engine value no registry counts, freed with the message
 * (d_message_drain at teardown).
 *
 * THE BINDING'S OWN TASKS ride the same queue (d_message_task): a node
 * with a `run` holds the object its task is for (a FileReader), as a
 * port's message holds its port, freed with the node, and runs in its turn
 * whoever listens; a native one (d_message_native) holds native state
 * instead, released with the node (a storage event's record). */

/* What a message's targetOrigin asked for. An opaque origin is the same
 * as itself only, by its token (way_origin_same): "/" from an
 * origin-bearing document with one is T_ORIGIN like any other, and only a
 * binding without origin settings, whose opaque origin has no token and
 * whose every message is to itself, asks T_POSTER. A URL with an opaque
 * origin is no document's. */
enum { T_ANY, T_POSTER, T_ORIGIN, T_NONE };

/* A message names no binding and no context: what the task needs of its
 * poster (the origin's text, the target origin and the source) is taken
 * when it is posted, so the poster's document may depart, or its context be
 * discarded, before the task runs without anything here going stale. */
struct DMessage {
    DMessage *next;
    DClone *clone;
    JSValue source;
    /* A port's message: the MessagePort it goes to, held while the message
     * is on the window's queue; JS_UNDEFINED for the window's own messages
     * and for one waiting on its port's list for the port to start. */
    JSValue port;
    char *origin;              /* the poster's document's origin, serialized */
    way_origin_t *target;      /* T_ORIGIN: the origin the target's document must have */
    uint8_t target_kind;
    uint64_t posted;           /* the host's now_ms when it was posted, for how long it has waited */
    uint64_t number;           /* its place among the queued tasks, had as it joins the queue */
    /* The host's now_us when it was posted: its event's timeStamp, as other
     * browsers stamp a message at its postMessage (CLOCKS.md § 4); the
     * arrival's instant for one that came down a lane from another window. */
    uint64_t posted_us;
    /* The binding's own task (d_message_task): run with what it holds, in
     * place of a message's steps; NULL for a message. */
    DMessageTask run;
    JSValue held;
    uint32_t token;
    const char *kind;
    /* A native task (d_message_native): run with what it holds, released
     * with the node; NULL for every other. */
    DMessageNative native_run;
    void *native;
    void (*native_release)(void *native);
};

/* A post to another window or a worker (lanes.inc, A PORT CROSSES A LINK):
 * the ask, its verb, origins and lane filled in by the door, and who
 * carries it, a handle's holder or the posting binding. `worker`: the link
 * is a worker's, whose asks go to the workers provider. */
typedef struct {
    DHandle *handle;
    os64_dom_t *provider;
    os64_dom_link_t link;
    os64_dom_link_ask_t ask;
    bool worker;
} DFarPost;
static int far_post(os64_dom_t *dom, JSContext *ctx, DFarPost *post, DClone *clone, const JSValue *transfer,
                    size_t count);

static uint64_t now_ms(const os64_dom_t *dom)
{
    return d_host_now_ms(dom);
}

static char *text_copy(os64_dom_t *dom, const char *text)
{
    size_t length = os64_strlen(text);
    char *copy = d_alloc(dom, length + 1);
    if (copy != NULL) os64_memcpy(copy, text, length + 1);
    return copy;
}

/* The origin a binding's messages carry and are judged by: its document's
 * (d_document_origin). */
static void message_origin(const os64_dom_t *dom, way_origin_t *out)
{
    d_document_origin(dom, out);
}

/* A message's engine half released (the registry's value, the clone, the
 * port or the object a binding task holds), and its node freed. */
static void message_free(os64_dom_t *dom, DMessage *message)
{
    if (message->run != NULL) JS_FreeValueRT(dom->engine, message->held);
    if (message->native_release != NULL) message->native_release(message->native);
    JS_FreeValueRT(dom->engine, message->port);
    if (!JS_IsUndefined(message->source)) {
        JS_FreeValueRT(dom->engine, message->source);
        dom->messages_held--;
    }
    d_clone_free(dom->engine, message->clone);
    d_free(dom, message->origin);
    d_free(dom, message->target);
    d_free(dom, message);
}

static void message_enqueue(os64_dom_t *dom, DMessage *message)
{
    message->next = NULL;
    message->number = os64_dom_task_number();
    if (dom->messages_last != NULL) dom->messages_last->next = message;
    else dom->messages = message;
    dom->messages_last = message;
}

/* postMessage's targetOrigin, parsed as HTML's window post message steps
 * parse it, into the message: "/" is the poster's origin, its token kept.
 * The text and the URL are scratch of `dom`'s (the current realm's
 * binding); the target origin is the message's, the target's memory. -1 with
 * an exception pending. */
static int target_origin(os64_dom_t *dom, os64_dom_t *target, const os64_dom_t *poster, JSContext *ctx,
                         DString *text, DMessage *message)
{
    way_origin_t origin;
    if (text->data == NULL || (text->length == 1 && text->data[0] == '/')) {
        message_origin(poster, &origin);
        message->target_kind = origin.opaque && origin.id == 0 ? T_POSTER : T_ORIGIN;
    } else if (text->length == 1 && text->data[0] == '*') {
        message->target_kind = T_ANY;
        return 0;
    } else {
        char *parsed = d_alloc(dom, OS64_DOM_URL_MAX);
        if (parsed == NULL) {
            d_error(ctx, "QuotaExceededError", "DOM message quota exceeded");
            return -1;
        }
        int result = d_url_parse_absolute(dom, ctx, text, parsed);
        if (result <= 0) {
            d_free(dom, parsed);
            if (result == 0) d_error(ctx, "SyntaxError", "postMessage's targetOrigin is not a URL");
            return -1;
        }
        way_origin_of(parsed, 0, &origin);
        d_free(dom, parsed);
        message->target_kind = origin.opaque ? T_NONE : T_ORIGIN;
    }
    if (message->target_kind != T_ORIGIN) return 0;
    message->target = d_alloc(target, sizeof(*message->target));
    if (message->target == NULL) {
        d_error(ctx, "QuotaExceededError", "DOM message quota exceeded");
        return -1;
    }
    *message->target = origin;
    return 0;
}

/* The checks a post makes after it has begun. The writer (`current`) whose
 * document left during the call refuses, as any retired activity's call
 * does; the poster refuses only once its page went, a retired poster
 * posting (the header). So does a poster with origin settings and no
 * context of its own, which has no WindowProxy to be the message's source:
 * its raw global is no other window's to hold. A target whose document
 * left answers nothing. 1 to go on, 0 to return quietly, -1 with the
 * exception pending. */
static int post_live(os64_dom_t *poster, os64_dom_t *current, os64_dom_t *target, JSContext *ctx)
{
    if (d_closed(poster)) {
        d_error(ctx, "InvalidStateError", "The posting document's page has gone");
        return -1;
    }
    if (poster->binding_origin != NULL && poster->browsing_context == NULL) {
        d_error(ctx, "InvalidStateError", "The posting document has no browsing context");
        return -1;
    }
    if (!d_delivery_active(current)) {
        d_error(ctx, "InvalidStateError", "The postMessage method's document is inactive");
        return -1;
    }
    return d_delivery_active(target) ? 1 : 0;
}

/* HTML's window post message steps given the target window (the header
 * says which window each step uses, and what an inactive target or poster
 * answers), the WebIDL overloads told apart as WebIDL tells them (a third
 * argument, or a second that is a string, a number or a boolean, is the
 * targetOrigin form). The poster is the incumbent's window only for a
 * target with origin settings: one without them posts to itself. */
JSValue d_window_post_message(os64_dom_t *target, JSContext *ctx, int argc, JSValueConst *argv)
{
    /* A target whose document left answers nothing, first: a kept method
     * of a retired window called on that window returns quietly. Then the
     * writer. The engine's current realm and ctx are both the method's,
     * the realm of the function that was called: its settings, and where
     * its errors are thrown; for a target with origin settings a
     * current realm no live member owns (a retired window's method, kept
     * and called on a live target) refuses before anything is converted,
     * as the writer that retires during the call does. A target without
     * origin settings is its caller's own window, whose binding writes. */
    if (!d_delivery_active(target)) return JS_UNDEFINED;
    os64_dom_t *current = target->binding_origin != NULL ? d_settings_binding(target, OS64_JS_SETTINGS_CURRENT)
                                                         : d_binding(ctx);
    if (current == NULL && target->binding_origin != NULL) {
        d_error(ctx, "InvalidStateError", "The postMessage method's document is inactive");
        return JS_EXCEPTION;
    }
    if (current == NULL) return JS_EXCEPTION;
    if (argc < 1) return JS_ThrowTypeError(ctx, "postMessage needs a message");
    bool string_form = argc >= 3 ||
        (argc == 2 && !JS_IsUndefined(argv[1]) && !JS_IsNull(argv[1]) && !JS_IsObject(argv[1]));
    DString origin_text = {0};
    JSValue *transfer = NULL;
    size_t count = 0;
    int converted = 0;
    if (string_form) {
        converted = d_string_text(current, ctx, argv[1], &origin_text, true) ? 0 : -1;
        if (converted == 0 && argc >= 3 && !JS_IsUndefined(argv[2])) {
            converted = d_sequence(current, ctx, argv[2], D_SEQUENCE_MAX, &transfer, &count);
            if (converted == 0) converted = d_clone_objects(ctx, transfer, count);
        }
    } else {
        /* WindowPostMessageOptions: the inherited member, transfer, read
         * before its own, targetOrigin. */
        converted = d_clone_transfer(current, ctx, argc, argv, 1, &transfer, &count);
        if (converted == 0 && argc > 1 && JS_IsObject(argv[1])) {
            JSValue value = d_dictionary_get(ctx, argv[1], "targetOrigin");
            converted = JS_IsException(value) ? -1
                      : JS_IsUndefined(value) ? 0 : d_string_text(current, ctx, value, &origin_text, true) ? 0 : -1;
            JS_FreeValue(ctx, value);
        }
    }
    /* Read once the arguments are converted, as the steps read it; the
     * conversions run the page's code and may retire any of the three. */
    os64_dom_t *poster = converted < 0 ? NULL
                       : target->binding_origin != NULL ? d_origin_binding(target, OS64_JS_SETTINGS_INCUMBENT) : target;
    if (converted == 0) converted = post_live(poster, current, target, ctx);
    uint64_t posted = converted > 0 ? now_ms(target) : 0;
    uint64_t posted_us = converted > 0 ? d_host_now_us(target) : 0;
    DMessage *message = converted > 0 ? d_alloc(target, sizeof(*message)) : NULL;
    if (message != NULL) {
        *message = (DMessage){.source = JS_UNDEFINED, .port = JS_UNDEFINED, .posted = posted,
                              .posted_us = posted_us};
        way_origin_t origin;
        char text[WAY_ORIGIN_TEXT_MAX];
        message_origin(poster, &origin);
        message->origin = text_copy(target, way_origin_serialize(&origin, text, sizeof(text)) ? text : "null");
        if (message->origin == NULL) {
            d_error(ctx, "QuotaExceededError", "DOM message quota exceeded");
            converted = -1;
        } else if (target_origin(current, target, poster, ctx, &origin_text, message) < 0) converted = -1;
    } else if (converted > 0) {
        d_error(ctx, "QuotaExceededError", "DOM message quota exceeded");
        converted = -1;
    }
    d_string_free(current, &origin_text);
    /* The source is the poster's WindowProxy, the object its context's
     * `parent`, `top` and `frames[i]` answer, taken before the clone so that
     * making it, the first time, can refuse without anything detached; null
     * for a poster its context no longer shows (the header). A poster
     * without a context is a binding without origin settings posting to
     * itself (post_live refused any other), whose own window is the
     * source. */
    if (converted > 0) {
        const DBrowsingContext *context = poster->browsing_context;
        message->source = context == NULL ? d_window_identity(poster, ctx)
                        : context->window != poster ? JS_NULL : d_window_proxy(ctx, poster->browsing_context);
        if (JS_IsException(message->source)) {
            message->source = JS_UNDEFINED;
            converted = -1;
        } else target->messages_held++;
    }
    /* Written after every argument and the targetOrigin, so a refusal of
     * either detaches and ships nothing. */
    if (converted > 0) {
        message->clone = d_clone_write(current, ctx, argv[0], transfer, count);
        if (message->clone == NULL) converted = -1;
    }
    /* Serialization can run getters that retire any of the three. */
    if (converted > 0) converted = post_live(poster, current, target, ctx);
    /* Posted: the transfer list is the message's now, its ports shipped. */
    if (converted > 0) d_clone_detach(ctx, message->clone, transfer, count);
    d_sequence_free(ctx, transfer, count);
    if (converted <= 0) {
        if (message != NULL) message_free(target, message);
        return converted < 0 ? JS_EXCEPTION : JS_UNDEFINED;
    }
    message_enqueue(target, message);
    return JS_UNDEFINED;
}

/* postMessage through a handle (window_open.inc): HTML's window post message
 * steps with the target window in another program. The arguments are
 * converted as d_window_post_message converts them; the message is written
 * here and posted by far_post's steps (lanes.inc, A PORT CROSSES A LINK): its ports
 * given lanes, packed, handed to the host as the link's POST, and the
 * transfer list detached only once the host has taken it, so a refusal
 * anywhere leaves it as it was. A drained handle, or a link not live,
 * answers nothing; a link whose queue is full refuses with
 * QuotaExceededError. */
JSValue d_link_post(os64_dom_t *reader, JSContext *ctx, DHandle *h, int argc, JSValueConst *argv)
{
    if (argc < 1) return JS_ThrowTypeError(ctx, "postMessage needs a message");
    bool string_form = argc >= 3 ||
        (argc == 2 && !JS_IsUndefined(argv[1]) && !JS_IsNull(argv[1]) && !JS_IsObject(argv[1]));
    DString origin_text = {0};
    JSValue *transfer = NULL;
    size_t count = 0;
    int converted = 0;
    if (string_form) {
        converted = d_string_text(reader, ctx, argv[1], &origin_text, true) ? 0 : -1;
        if (converted == 0 && argc >= 3 && !JS_IsUndefined(argv[2])) {
            converted = d_sequence(reader, ctx, argv[2], D_SEQUENCE_MAX, &transfer, &count);
            if (converted == 0) converted = d_clone_objects(ctx, transfer, count);
        }
    } else {
        converted = d_clone_transfer(reader, ctx, argc, argv, 1, &transfer, &count);
        if (converted == 0 && argc > 1 && JS_IsObject(argv[1])) {
            JSValue value = d_dictionary_get(ctx, argv[1], "targetOrigin");
            converted = JS_IsException(value) ? -1
                      : JS_IsUndefined(value) ? 0 : d_string_text(reader, ctx, value, &origin_text, true) ? 0 : -1;
            JS_FreeValue(ctx, value);
        }
    }
    os64_dom_t *poster = converted < 0 ? NULL
                       : reader->binding_origin != NULL ? d_origin_binding(reader, OS64_JS_SETTINGS_INCUMBENT) : reader;
    if (converted == 0) converted = post_live(poster, reader, reader, ctx);
    /* The target origin as the host carries it: "*", or a serialized
     * origin, "null" for one no document has. */
    DMessage scratch = {.source = JS_UNDEFINED, .port = JS_UNDEFINED};
    if (converted > 0 && target_origin(reader, reader, poster, ctx, &origin_text, &scratch) < 0) converted = -1;
    d_string_free(reader, &origin_text);
    char target_text[WAY_ORIGIN_TEXT_MAX] = "*";
    if (converted > 0 && scratch.target_kind != T_ANY &&
        (scratch.target == NULL || !way_origin_serialize(scratch.target, target_text, sizeof(target_text))))
        os64_strcopy(target_text, sizeof(target_text), "null");
    d_free(reader, scratch.target);
    /* A link not live answers nothing, as a window whose document left does. */
    if (converted > 0 && !d_handle_live(h)) converted = 0;
    DClone *clone = converted > 0 ? d_clone_write(reader, ctx, argv[0], transfer, count) : NULL;
    if (converted > 0 && clone == NULL) converted = -1;
    /* Serialization can run getters that retire either binding. */
    if (converted > 0) converted = post_live(poster, reader, reader, ctx);
    if (converted > 0) {
        way_origin_t origin;
        char origin_text_out[WAY_ORIGIN_TEXT_MAX];
        message_origin(poster, &origin);
        if (!way_origin_serialize(&origin, origin_text_out, sizeof(origin_text_out)))
            os64_strcopy(origin_text_out, sizeof(origin_text_out), "null");
        DFarPost post = {.handle = h, .link = d_handle_link(h),
                         .ask = {.verb = OS64_DOM_LINK_POST, .origin = origin_text_out, .target_origin = target_text}};
        converted = far_post(reader, ctx, &post, clone, transfer, count);
    }
    d_clone_free(reader->engine, clone);
    d_sequence_free(ctx, transfer, count);
    return converted < 0 ? JS_EXCEPTION : JS_UNDEFINED;
}

/* window.postMessage: the window it is a member of, the receiver a WindowProxy
 * forwarded or the defining one (d_member_callback), is the target. */
static JSValue post_message(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv, int magic,
                            JSValue *data)
{
    os64_dom_t *target = d_member_callback(ctx, self, &magic, data, OS64_JS_ABI_ID);
    return target != NULL ? d_window_post_message(target, ctx, argc, argv) : JS_EXCEPTION;
}

/* Whether the target's document is of the origin the message asked for,
 * as the task runs. */
static bool target_matches(const os64_dom_t *dom, const DMessage *message)
{
    if (message->target_kind == T_ANY || message->target_kind == T_POSTER) return true;
    if (message->target_kind == T_NONE) return false;
    way_origin_t origin;
    message_origin(dom, &origin);
    return way_origin_same(&origin, message->target);
}

/* The event a message's task fires, made in the task: its data the clone
 * read in the target's realm, or messageerror when the reader refused with
 * a catchable exception. */
static JSValue message_make(os64_dom_t *dom, JSContext *ctx, void *arg)
{
    DMessage *message = arg;
    /* A port's message has no origin and no source (HTML § 9.4.4). */
    bool port = !JS_IsUndefined(message->port);
    const char *origin = port ? "" : message->origin;
    JSValueConst source = port ? JS_NULL : message->source;
    /* A message that came down a lane as bytes no record could be made of
     * (os64_dom_port_message) is a messageerror. */
    if (message->clone == NULL)
        return d_message_event_new(dom, ctx, "messageerror", JS_NULL, origin, source, JS_UNDEFINED,
                                   message->posted_us);
    /* The ports the message carries arrive with the copy and are its
     * event's ports, entangled only once the event exists: a refusal
     * before then frees the record, which gives them up. */
    JSValue data = d_clone_read(dom, ctx, message->clone);
    if (!JS_IsException(data)) {
        JSValue ports = d_clone_ports(ctx, message->clone);
        if (JS_IsException(ports)) {
            JS_FreeValue(ctx, data);
            return JS_EXCEPTION;
        }
        JSValue event = d_message_event_new(dom, ctx, "message", data, origin, source, ports, message->posted_us);
        if (!JS_IsException(event)) d_clone_land(ctx, message->clone);
        return event;
    }
    if (!d_exception_catchable(ctx)) return JS_EXCEPTION;
    JS_FreeValue(ctx, JS_GetException(ctx));
    return d_message_event_new(dom, ctx, "messageerror", JS_NULL, origin, source, JS_UNDEFINED, message->posted_us);
}

static DValue *port_target(JSValueConst port);

uint64_t os64_dom_message_next(const os64_dom_t *dom)
{
    return d_delivery_active(dom) && dom->messages != NULL ? dom->messages->posted : UINT64_MAX;
}

uint64_t d_message_number(const os64_dom_t *dom)
{
    return dom->messages != NULL ? dom->messages->number : UINT64_MAX;
}

const char *os64_dom_message_kind(const os64_dom_t *dom)
{
    return dom != NULL ? dom->message_ran : NULL;
}

int d_message_task(os64_dom_t *dom, JSContext *ctx, const char *kind, DMessageTask run, JSValueConst held,
                   uint32_t token)
{
    DMessage *message = d_alloc(dom, sizeof(*message));
    if (message == NULL) {
        d_error(ctx, "QuotaExceededError", "DOM message quota exceeded");
        return -1;
    }
    *message = (DMessage){.source = JS_UNDEFINED, .port = JS_UNDEFINED, .posted = now_ms(dom), .run = run,
                          .held = JS_DupValue(ctx, held), .token = token, .kind = kind};
    message_enqueue(dom, message);
    return 0;
}

DMessage *d_message_reserve(os64_dom_t *dom)
{
    DMessage *message = d_alloc(dom, sizeof(*message));
    if (message != NULL) *message = (DMessage){.source = JS_UNDEFINED, .port = JS_UNDEFINED, .held = JS_UNDEFINED};
    return message;
}

void d_message_reserved_post(os64_dom_t *dom, DMessage *message, const char *kind, DMessageTask run,
                             uint32_t token)
{
    message->posted = now_ms(dom);
    message->run = run;
    message->token = token;
    message->kind = kind;
    message_enqueue(dom, message);
}

void d_message_reserved_free(os64_dom_t *dom, DMessage *message)
{
    if (message != NULL) d_free(dom, message);
}

bool d_message_native(os64_dom_t *dom, const char *kind, DMessageNative run, void *native,
                      void (*release)(void *native))
{
    DMessage *message = d_alloc(dom, sizeof(*message));
    if (message == NULL) return false;
    *message = (DMessage){.source = JS_UNDEFINED, .port = JS_UNDEFINED, .held = JS_UNDEFINED, .posted = now_ms(dom),
                          .kind = kind, .native_run = run, .native = native, .native_release = release};
    message_enqueue(dom, message);
    return true;
}

bool os64_dom_message_fire(os64_dom_t *dom, os64_js_outcome_t *outcome)
{
    return os64_dom_message_fire_until(dom, UINT64_MAX, outcome);
}

bool os64_dom_message_fire_until(os64_dom_t *dom, uint64_t before, os64_js_outcome_t *outcome)
{
    if (outcome != NULL) os64_memset(outcome, 0, sizeof(*outcome));
    if (outcome == NULL || !d_delivery_active(dom)) return false;
    for (bool dropped = false; d_delivery_active(dom) && dom->messages != NULL; dropped = true) {
        DMessage *message = dom->messages;
        /* Past one dropped, a message queued behind a timer, or behind what
         * the host holds, waits for that task, which may add a listener for
         * it. A timer whose time came since the host looked is behind them
         * all (timer.c). */
        if (dropped && (d_timer_number(dom) < message->number || before < message->number)) return false;
        dom->messages = message->next;
        if (dom->messages == NULL) dom->messages_last = NULL;
        /* The binding's own task runs whoever listens: it changes state a
         * page reads without an event (a reader's result). */
        if (message->run != NULL) {
            dom->message_ran = message->kind;
            message->run(dom, message->held, message->token, outcome);
            message_free(dom, message);
            return true;
        }
        if (message->native_run != NULL) {
            dom->message_ran = message->kind;
            message->native_run(dom, message->native, outcome);
            message_free(dom, message);
            return true;
        }
        /* A port's message goes to its port unless that port has closed;
         * the window's to the window when its targetOrigin still holds and
         * something listens. */
        DValue *port = JS_IsUndefined(message->port) ? NULL : port_target(message->port);
        bool heard = !JS_IsUndefined(message->port)
            ? port != NULL
            : target_matches(dom, message) &&
              (os64_dom_listens(dom, "message") || os64_dom_listens(dom, "messageerror"));
        if (heard) {
            dom->message_ran = "message";
            d_host_dispatch(dom, NULL, port, "message", message_make, message, NULL, outcome);
        }
        message_free(dom, message);
        if (heard) return true;
    }
    return false;
}

/* ── MessageChannel and MessagePort (HTML § 9.4) ─────────────────────── */

static JSClassID port_slot, channel_slot;

typedef struct DPort {
    DValue target;              /* first: the plain target's entry, in the object */
    /* The binding whose realm made the port. A shipped port keeps it, since
     * its engine is that binding's and it was listed in that binding's
     * ports, but its messages are no longer that binding's to deliver. */
    os64_dom_t *dom;
    JSValue partner;            /* the entangled port, traced; JS_UNDEFINED once disentangled */
    /* Shipped: sent in a transfer list, the port a record carries, which
     * leaves its binding's list of ports and is inert from then on, as
     * other browsers have it; detached is closed or shipped. */
    bool started, closed, shipped;
    /* What it was sent and has not started on, or was sent while it was
     * shipped, in order, each holding no port; and how many of those
     * carry ports of their own, which port_mark traces. */
    DMessage *pending, *pending_last;
    size_t pending_ports;
    struct DPort *previous, *next;      /* weak membership in dom->ports */
    /* A FAR port (lanes.inc, A PORT CROSSES A LINK): the stand-in for an end in
     * another window, whose lane this is. It is never listed, never
     * started and never queued on, and no script holds it; what reaches it
     * goes down the lane. NULL for every other port, and for a far one
     * once its lane has ended. */
    DLane *far;
} DPort;

/* A lane's state (lanes.inc, A PORT CROSSES A LINK, has the table). */
enum { L_RESERVED, L_SHIPPED, L_LANDING, L_LANDED, L_CLOSE_OWED };

struct DLane {
    DLane *next;
    DLanes *table;
    os64_dom_link_t link;
    uint32_t lane;
    uint8_t state;
    bool tried;                 /* its PORT_CLOSE answered FULL at this settle */
    bool worker;                /* the link is a worker's: told through the workers provider */
    /* The far port, held while the lane is live; JS_UNDEFINED for a lane
     * closed as it arrived (past OS64_DOM_LANES_MAX). */
    JSValue proxy;
};

/* Its PORT_CLOSE owed: a store, since a disentangle runs inside a
 * collection, where the host may not be called. */
static void lane_owe(DLane *entry)
{
    if (entry->state == L_CLOSE_OWED) return;
    entry->state = L_CLOSE_OWED;
    entry->table->owed++;
}

typedef struct {
    JSValue port1, port2;
} DChannel;

static DPort *port_of(JSValueConst value)
{
    return JS_GetOpaque(value, os64_js_class_id(&port_slot));
}

static JSValue port_new(os64_dom_t *dom, JSContext *ctx);

int d_port_state(JSValueConst value)
{
    DPort *p = port_of(value);
    return p == NULL ? 0 : p->closed || p->shipped ? -1 : 1;
}

/* The entry a port's message is dispatched at, or NULL once it is
 * detached. */
static DValue *port_target(JSValueConst port)
{
    DPort *p = port_of(port);
    return p != NULL && !p->closed && !p->shipped ? &p->target : NULL;
}

static bool same_object(JSValueConst a, JSValueConst b)
{
    return JS_IsObject(a) && JS_IsObject(b) && JS_VALUE_GET_PTR(a) == JS_VALUE_GET_PTR(b);
}

/* A message, holding no port, put at the end of the port's own list. */
static void pending_append(DPort *p, DMessage *message)
{
    message->next = NULL;
    if (p->pending_last != NULL) p->pending_last->next = message;
    else p->pending = message;
    p->pending_last = message;
    if (d_clone_port_slots(message->clone) != 0) p->pending_ports++;
}

/* The port's own list taken whole, put before `work`: what port_mark
 * traced leaves its care in one step, with nothing allocated and no
 * script run. */
static DMessage *pending_take(DPort *p, DMessage *work)
{
    if (p->pending == NULL) return work;
    p->pending_last->next = work;
    work = p->pending;
    p->pending = p->pending_last = NULL;
    p->pending_ports = 0;
    return work;
}

static void port_unlist(DPort *p)
{
    if (p->previous != NULL) p->previous->next = p->next;
    else if (p->dom->ports == p) p->dom->ports = p->next;
    if (p->next != NULL) p->next->previous = p->previous;
    p->previous = p->next = NULL;
}

/* Neither port holds the other. The partner may be one the same
 * collection has already finalized: the engine clears a finalized
 * object's class and opaque (quickjs.c free_object, "p->class_id = 0"
 * after the finalizer runs) and keeps its shell while references remain,
 * so port_of answers NULL for it, and the hold on it is still released
 * here. Or the partner may be live to that collection, held by nothing
 * but this port, which the page keeps: then the last hold on it goes
 * here, and the engine, which frees nothing at a count of zero while it
 * removes cycles (quickjs.c __JS_FreeValueRT, the
 * JS_GC_PHASE_REMOVE_CYCLES test), leaves it and what waits on it to the
 * next collection. A pair with a far end owes its lane's PORT_CLOSE: the
 * window at the other end loses this end. Releasing the partner's hold
 * can finalize p, so nothing of p is read after it: the last release is
 * of the local copy, which keeps the partner alive until then. */
static void port_disentangle(JSRuntime *rt, DPort *p)
{
    DPort *other = port_of(p->partner);
    JSValue partner = p->partner;
    p->partner = JS_UNDEFINED;
    if (p->far != NULL) lane_owe(p->far);
    if (other != NULL && other->far != NULL) lane_owe(other->far);
    if (other != NULL) {
        JSValue back = other->partner;
        other->partner = JS_UNDEFINED;
        JS_FreeValueRT(rt, back);
    }
    JS_FreeValueRT(rt, partner);
}

/* Messages taken off ports' lists, freed, and with each the ports it
 * shipped and never landed given up in the same loop: each disentangled
 * and its own list joining the work. A chain of ports, each carried by a
 * message waiting on the last, is so freed at a constant depth of C stack
 * however long a page makes it. These messages are a port's, which have
 * no source, so freeing one touches no binding's count of windows held;
 * which binding is passed matters only for its engine, and each node goes
 * back to the binding it was taken from (d_free reads the owner from the
 * block). */
static void messages_free(os64_dom_t *dom, DMessage *work)
{
    while (work != NULL) {
        DMessage *message = work;
        work = message->next;
        for (size_t i = 0; i < d_clone_port_slots(message->clone); i++) {
            DPort *carried = port_of(d_clone_port(message->clone, i));
            if (carried == NULL) continue;
            work = pending_take(carried, work);
            port_disentangle(dom->engine, carried);
        }
        message_free(dom, message);
    }
}

/* What waited for the port goes on the window's queue, each now holding
 * the port, in the order it was sent. */
static void port_start(JSContext *ctx, JSValueConst self, DPort *p)
{
    if (p->started || p->closed || p->shipped || !d_delivery_active(p->dom)) return;
    p->started = true;
    while (p->pending != NULL) {
        DMessage *message = p->pending;
        p->pending = message->next;
        message->port = JS_DupValue(ctx, self);
        message_enqueue(p->dom, message);
    }
    p->pending_last = NULL;
    p->pending_ports = 0;
}

/* HTML's transfer steps for a port: from now on the record carries it.
 * What it was sent and has not run leaves its binding's queue for its own
 * list, in order, to go with it, each node's hold on the port released
 * (the record and the transfer list hold it still); nothing between the
 * unlink and the link allocates or runs script. */
void d_port_ship(JSContext *ctx, JSValueConst port)
{
    DPort *p = port_of(port);
    if (p == NULL || p->closed || p->shipped) return;
    os64_dom_t *dom = p->dom;
    p->shipped = true;
    if (p->started) {
        p->started = false;
        DMessage **link = &dom->messages, *kept = NULL;
        while (*link != NULL) {
            DMessage *message = *link;
            if (message->run == NULL && same_object(message->port, port)) {
                *link = message->next;
                JS_FreeValue(ctx, message->port);
                message->port = JS_UNDEFINED;
                pending_append(p, message);
            } else {
                kept = message;
                link = &message->next;
            }
        }
        dom->messages_last = kept;
    }
    port_unlist(p);
}

JSValue d_port_arrive(os64_dom_t *dom, JSContext *ctx)
{
    JSValue prototype = JS_GetClassProto(ctx, os64_js_class_id(&port_slot));
    bool known = JS_IsObject(prototype);
    JS_FreeValue(ctx, prototype);
    if (!known) {
        d_error(ctx, "DataCloneError", "This window has no MessagePort to receive one");
        return JS_EXCEPTION;
    }
    return port_new(dom, ctx);
}

/* HTML's transfer-receiving steps: the arrived port entangled with the
 * sent one's partner, which now holds it instead, and given what waited
 * for the sent one, not started. Nothing allocated, no script run. */
void d_port_land(JSContext *ctx, JSValueConst sent, JSValueConst arrived)
{
    DPort *s = port_of(sent), *a = port_of(arrived);
    if (s == NULL || a == NULL || !s->shipped) return;
    a->partner = s->partner;
    s->partner = JS_UNDEFINED;
    DPort *other = port_of(a->partner);
    if (other != NULL) {
        JSValue old = other->partner;
        other->partner = JS_DupValue(ctx, arrived);
        JS_FreeValue(ctx, old);
        /* A port that came by a link has reached the page. */
        if (other->far != NULL && other->far->state == L_LANDING) other->far->state = L_LANDED;
    }
    a->pending = s->pending;
    a->pending_last = s->pending_last;
    a->pending_ports = s->pending_ports;
    s->pending = s->pending_last = NULL;
    s->pending_ports = 0;
}

void d_port_give_up(JSRuntime *rt, JSValueConst port)
{
    DPort *p = port_of(port);
    if (p == NULL || !p->shipped) return;
    os64_dom_t *dom = p->dom;
    DMessage *work = pending_take(p, NULL);
    port_disentangle(rt, p);
    messages_free(dom, work);
}

/* Release task payloads without closing exported ports or destroying their
 * event-target records. Queued tasks can release the last hold on a port,
 * so finish that queue first; then every listed port's own list is taken
 * before any is freed, since freeing one can finalize ports the walk has
 * yet to reach. */
void d_message_cancel(os64_dom_t *dom)
{
    while (dom->messages != NULL) {
        DMessage *message = dom->messages;
        dom->messages = message->next;
        message_free(dom, message);
    }
    dom->messages_last = NULL;
    DMessage *work = NULL;
    for (DPort *p = dom->ports; p != NULL; p = p->next) work = pending_take(p, work);
    messages_free(dom, work);
}

/* The page's ports leave its list; one whose partner is far is
 * disentangled, so the window at the other end hears its PORT_CLOSE: its
 * document is going, and nothing will be posted on it again. */
void d_message_drain(os64_dom_t *dom)
{
    d_message_cancel(dom);
    while (dom->ports != NULL) {
        DPort *p = dom->ports;
        /* Unlisted whole, the next port's back link repaired: the
         * disentangle can finalize p, and with it a port it alone held,
         * whose own unlist reads its neighbours. */
        port_unlist(p);
        DPort *partner = port_of(p->partner);
        if (partner != NULL && partner->far != NULL) port_disentangle(dom->engine, p);
    }
}

/* A departing document's ports paired across a link: each disentangled,
 * its lane's close owed. The departure keeps the binding's list for its
 * drain, and a disentangle can finalize a listed port, so each pass
 * starts again from the head. */
void d_message_far_end(os64_dom_t *dom)
{
    for (bool again = true; again;) {
        again = false;
        for (DPort *p = dom->ports; p != NULL; p = p->next) {
            DPort *partner = port_of(p->partner);
            if (partner == NULL || partner->far == NULL) continue;
            port_disentangle(dom->engine, p);
            again = true;
            break;
        }
    }
}

/* Disentangled, and what this one was sent and had not started on goes. A
 * shipped port is inert: closing it does nothing. */
static void port_close(JSContext *ctx, DPort *p)
{
    if (p->shipped) return;
    p->closed = true;
    os64_dom_t *dom = p->dom;
    DMessage *work = pending_take(p, NULL);
    port_disentangle(JS_GetRuntime(ctx), p);
    messages_free(dom, work);
}

/* The port's own list is taken before anything is released and freed
 * after the port is gone, its object no longer naming it (the engine
 * clears the opaque only once the finalizer returns), so nothing the frees
 * reach can find it half-finalized. */
static void port_finalizer(JSRuntime *rt, JSValue value)
{
    DPort *p = port_of(value);
    if (p == NULL) return;
    os64_dom_t *dom = p->dom;
    port_unlist(p);
    /* A lane's table holds its far port until the lane ends, so only an
     * engine freed with lanes undrained finalizes one still named. */
    if (p->far != NULL) p->far->proxy = JS_UNDEFINED;
    DMessage *work = pending_take(p, NULL);
    JS_FreeValueRT(rt, p->partner);
    d_event_target_finalize(rt, &p->target);
    JS_SetOpaque(value, NULL);
    js_free_rt(rt, p);
    messages_free(dom, work);
}

/* One mark for each reference the port holds: its partner, and the ports
 * the messages on its own list carry (a queued message holds its port
 * from the binding's queue, which is no object's, so nothing marks it). */
static void port_mark(JSRuntime *rt, JSValueConst value, JS_MarkFunc *mark)
{
    DPort *p = port_of(value);
    if (p == NULL) return;
    d_event_target_mark(rt, &p->target, mark);
    JS_MarkValue(rt, p->partner, mark);
    if (p->pending_ports != 0)
        for (DMessage *message = p->pending; message != NULL; message = message->next)
            d_clone_mark(rt, message->clone, mark);
}

static JSValue port_new(os64_dom_t *dom, JSContext *ctx)
{
    JSValue object = JS_NewObjectClass(ctx, (int)os64_js_class_id(&port_slot));
    if (JS_IsException(object)) return object;
    DPort *p = js_mallocz(ctx, sizeof(*p));
    if (p == NULL) {
        JS_FreeValue(ctx, object);
        return JS_EXCEPTION;
    }
    p->dom = dom;
    p->partner = JS_UNDEFINED;
    d_event_target_init(dom, &p->target, object);
    JS_SetOpaque(object, p);
    p->next = dom->ports;
    if (p->next != NULL) p->next->previous = p;
    dom->ports = p;
    return object;
}

enum { P_POST, P_START, P_CLOSE };

/* A message reaches a port: the window's queue once it has started, its
 * own list until then or while it is in flight. */
static void port_deliver(JSContext *ctx, JSValueConst receiver, DPort *target, DMessage *message)
{
    if (target->started) {
        message->port = JS_DupValue(ctx, receiver);
        message_enqueue(target->dom, message);
    } else pending_append(target, message);
}

static JSValue port_post_far(os64_dom_t *dom, JSContext *ctx, DPort *p, JSValueConst value, JSValue *transfer,
                             size_t count);

/* WebIDL's overload resolution between a sequence and a dictionary: an
 * object with an @@iterator is the sequence (an array, a Set, any
 * iterable). 1, 0, or -1 with the exception pending. */
static int is_sequence(os64_dom_t *dom, JSContext *ctx, JSValueConst value)
{
    if (!JS_IsObject(value) || dom->iterator_symbol == NULL) return 0;
    JSAtom key = JS_ValueToAtom(ctx, dom->iterator_symbol->value);
    if (key == JS_ATOM_NULL) return -1;
    JSValue method = JS_GetProperty(ctx, value, key);
    JS_FreeAtom(ctx, key);
    if (JS_IsException(method)) return -1;
    int sequence = !JS_IsUndefined(method) && !JS_IsNull(method);
    JS_FreeValue(ctx, method);
    return sequence;
}

int d_post_transfer(os64_dom_t *dom, JSContext *ctx, int argc, JSValueConst *argv, JSValue **transfer,
                    size_t *count)
{
    int sequence = argc > 1 ? is_sequence(dom, ctx, argv[1]) : 0;
    if (sequence < 0) return -1;
    if (sequence == 0) return d_clone_transfer(dom, ctx, argc, argv, 1, transfer, count);
    int converted = d_sequence(dom, ctx, argv[1], D_SEQUENCE_MAX, transfer, count);
    return converted == 0 ? d_clone_objects(ctx, *transfer, *count) : converted;
}

/* postMessage(message, transfer) and postMessage(message, {transfer})
 * (HTML's message port post message steps): the overloads told apart as
 * WebIDL tells them (is_sequence), the message serialized whatever becomes
 * of it, then sent to the port entangled with this one once it is
 * written, which the page's getters may have sent elsewhere meanwhile (the
 * message follows it), or nowhere when there is none, or when the list
 * transfers that port (HTML's doomed message, whose ports are shipped and
 * given up). A shipped port is inert: posting on it does nothing, and a
 * getter that ships this port during the post drops the message, its
 * ports shipped and given up, where HTML would still deliver it. */
static JSValue port_member(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv, int magic,
                           JSValue *data)
{
    os64_dom_t *dom = d_callback(ctx, data, OS64_JS_ABI_ID);
    if (dom == NULL) return JS_EXCEPTION;
    DPort *p = port_of(self);
    if (p == NULL) return JS_ThrowTypeError(ctx, "Expected a MessagePort");
    dom = p->dom;
    if (magic == P_START) {
        port_start(ctx, self, p);
        return JS_UNDEFINED;
    }
    if (magic == P_CLOSE) {
        port_close(ctx, p);
        return JS_UNDEFINED;
    }
    if (argc < 1) return JS_ThrowTypeError(ctx, "postMessage needs a message");
    if (p->shipped) return JS_UNDEFINED;
    JSValue *transfer = NULL;
    size_t count = 0;
    int converted = d_post_transfer(dom, ctx, argc, argv, &transfer, &count);
    bool doomed = false;
    for (size_t i = 0; converted == 0 && i < count; i++) {
        if (same_object(transfer[i], self)) {
            d_error(ctx, "DataCloneError", "A port cannot transfer itself");
            converted = -1;
        } else if (same_object(transfer[i], p->partner)) doomed = true;
    }
    /* A retired window's port posts nothing and detaches nothing. */
    d_owner_t owner = converted == 0 ? d_owner_live(dom, ctx) : (d_owner_t){D_OWNER_THROWN};
    if (owner.is == D_OWNER_INERT) {
        d_sequence_free(ctx, transfer, count);
        return d_inert(ctx, D_INERT_MESSAGECHANNEL_POSTMESSAGE);
    }
    if (owner.is != D_OWNER_LIVE) converted = -1;
    /* A partner in another window: the message crosses its lane, by the
     * steps a handle's post takes (lanes.inc, A PORT CROSSES A LINK). */
    DPort *partner = converted == 0 && !doomed ? port_of(p->partner) : NULL;
    if (partner != NULL && partner->far != NULL) return port_post_far(dom, ctx, p, argv[0], transfer, count);
    /* The node first, so a quota refusal detaches nothing; then the message
     * written and the transfer list detached and shipped, which happens
     * even with no port to receive it, as the standard serializes it all
     * the same; then the partner asked for again, since serializing runs
     * the page's getters, which may close either port or send the partner
     * on. */
    bool live = !doomed && port_of(p->partner) != NULL;
    DMessage *message = converted == 0 && live ? d_alloc(dom, sizeof(*message)) : NULL;
    if (converted == 0 && live && message == NULL) {
        d_error(ctx, "QuotaExceededError", "DOM message quota exceeded");
        converted = -1;
    }
    DClone *clone = converted == 0 ? d_clone_write(dom, ctx, argv[0], transfer, count) : NULL;
    uint64_t posted = clone != NULL ? now_ms(dom) : 0;
    uint64_t posted_us = clone != NULL ? d_host_now_us(dom) : 0;
    if (clone != NULL && (owner = d_owner_live(dom, ctx)).is != D_OWNER_LIVE) {
        d_clone_free(dom->engine, clone);
        d_free(dom, message);
        d_sequence_free(ctx, transfer, count);
        return d_owner_refusal(ctx, owner, D_INERT_MESSAGECHANNEL_POSTMESSAGE);
    }
    if (clone != NULL) d_clone_detach(ctx, clone, transfer, count);
    d_sequence_free(ctx, transfer, count);
    /* A partner in flight (shipped) takes the message on its own list
     * whatever its old binding's state, to go where it lands; one that has
     * landed is the port it landed as. */
    JSValue receiver = p->partner;
    DPort *target = port_of(receiver);
    /* A partner a getter sent to another window meanwhile is far now:
     * the message is dropped, as one to a closed partner is. */
    live = live && message != NULL && !p->closed && !p->shipped && target != NULL && !target->closed &&
           target->far == NULL && (target->shipped || d_delivery_active(target->dom));
    if (clone == NULL || !live) {
        d_free(dom, message);
        if (clone != NULL) d_clone_free(dom->engine, clone);
        return clone == NULL ? JS_EXCEPTION : JS_UNDEFINED;
    }
    *message = (DMessage){.clone = clone, .source = JS_UNDEFINED, .port = JS_UNDEFINED, .target_kind = T_ANY,
                          .posted = posted, .posted_us = posted_us};
    port_deliver(ctx, receiver, target, message);
    return JS_UNDEFINED;
}

/* A port's onmessage starts it the first time it is set, as HTML's
 * MessagePort has it; addEventListener does not. data[1] is the generic
 * handler setter this one wraps. */
static JSValue port_onmessage_set(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv, int magic,
                                  JSValue *data)
{
    (void)magic;
    JSValue result = JS_Call(ctx, data[1], self, argc, argv);
    DPort *p = port_of(self);
    if (!JS_IsException(result) && p != NULL) port_start(ctx, self, p);
    return result;
}

static int port_onmessage(os64_dom_t *dom, JSContext *ctx, JSValueConst prototype)
{
    if (d_event_handler_named(dom, ctx, prototype, "message") < 0) return -1;
    JSAtom atom = JS_NewAtom(ctx, "onmessage");
    if (atom == JS_ATOM_NULL) return -1;
    JSPropertyDescriptor desc;
    int found = JS_GetOwnProperty(ctx, &desc, prototype, atom);
    if (found <= 0) {
        JS_FreeAtom(ctx, atom);
        return -1;
    }
    JSValue wrap_data[2] = {dom->anchor->value, desc.setter};
    JSValue set = JS_NewCFunctionDataOwnRealm(ctx, port_onmessage_set, 1, 0, 2, wrap_data);
    if (!JS_IsException(set) && d_function_name(ctx, set, "set ", "onmessage") < 0) {
        JS_FreeValue(ctx, set);
        set = JS_EXCEPTION;
    }
    JS_FreeValue(ctx, desc.setter);
    JS_FreeValue(ctx, desc.value);
    int result = JS_IsException(set) ? -1
               : JS_DefinePropertyGetSet(ctx, prototype, atom, desc.getter, set,
                                         JS_PROP_CONFIGURABLE | JS_PROP_ENUMERABLE);
    if (JS_IsException(set)) JS_FreeValue(ctx, desc.getter);
    JS_FreeAtom(ctx, atom);
    return result < 0 ? -1 : 0;
}

static void channel_finalizer(JSRuntime *rt, JSValue value)
{
    DChannel *c = JS_GetOpaque(value, os64_js_class_id(&channel_slot));
    if (c == NULL) return;
    JS_FreeValueRT(rt, c->port1);
    JS_FreeValueRT(rt, c->port2);
    js_free_rt(rt, c);
}

static void channel_mark(JSRuntime *rt, JSValueConst value, JS_MarkFunc *mark)
{
    DChannel *c = JS_GetOpaque(value, os64_js_class_id(&channel_slot));
    if (c == NULL) return;
    JS_MarkValue(rt, c->port1, mark);
    JS_MarkValue(rt, c->port2, mark);
}

/* new MessageChannel(): two new ports, entangled. */
static JSValue channel_construct(JSContext *ctx, JSValueConst new_target, int argc, JSValueConst *argv)
{
    (void)argc; (void)argv;
    os64_dom_t *dom = d_binding(ctx);
    if (dom == NULL) return JS_EXCEPTION;
    JSValue prototype = JS_GetPropertyStr(ctx, new_target, "prototype");
    if (JS_IsException(prototype)) return prototype;
    /* A retired window's channel is made as a live one's is. */
    if (d_owner_look(dom, ctx).is == D_OWNER_THROWN) {
        JS_FreeValue(ctx, prototype);
        return JS_EXCEPTION;
    }
    JSClassID id = os64_js_class_id(&channel_slot);
    JSValue object = JS_IsObject(prototype) ? JS_NewObjectProtoClass(ctx, prototype, id) : JS_NewObjectClass(ctx, (int)id);
    JS_FreeValue(ctx, prototype);
    if (JS_IsException(object)) return object;
    DChannel *c = js_mallocz(ctx, sizeof(*c));
    if (c == NULL) {
        JS_FreeValue(ctx, object);
        return JS_EXCEPTION;
    }
    c->port1 = c->port2 = JS_UNDEFINED;
    JS_SetOpaque(object, c);
    c->port1 = port_new(dom, ctx);
    c->port2 = JS_IsException(c->port1) ? JS_EXCEPTION : port_new(dom, ctx);
    if (JS_IsException(c->port2)) {
        if (JS_IsException(c->port1)) c->port1 = JS_UNDEFINED;
        c->port2 = JS_UNDEFINED;
        JS_FreeValue(ctx, object);
        return JS_EXCEPTION;
    }
    port_of(c->port1)->partner = JS_DupValue(ctx, c->port2);
    port_of(c->port2)->partner = JS_DupValue(ctx, c->port1);
    return object;
}

static JSValue channel_member(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv, int magic,
                              JSValue *data)
{
    (void)argc; (void)argv;
    if (d_callback(ctx, data, OS64_JS_ABI_ID) == NULL) return JS_EXCEPTION;
    DChannel *c = JS_GetOpaque(self, os64_js_class_id(&channel_slot));
    if (c == NULL) return JS_ThrowTypeError(ctx, "Expected a MessageChannel");
    return JS_DupValue(ctx, magic == 0 ? c->port1 : c->port2);
}

/* The two interfaces: MessageChannel constructs; MessagePort is an Illegal
 * constructor whose prototype inherits EventTarget's (the targets row makes
 * the interface inherit EventTarget), with postMessage, start, close,
 * onmessage and onmessageerror. */
static int channel_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global)
{
    static const JSClassDef port_def = {.class_name = "MessagePort", .finalizer = port_finalizer,
                                        .gc_mark = port_mark};
    static const JSClassDef channel_def = {.class_name = "MessageChannel", .finalizer = channel_finalizer,
                                           .gc_mark = channel_mark};
    JSClassID port_id = os64_js_class_id(&port_slot), channel_id = os64_js_class_id(&channel_slot);
    if ((!JS_IsRegisteredClass(dom->engine, port_id) && JS_NewClass(dom->engine, port_id, &port_def) < 0) ||
        (!JS_IsRegisteredClass(dom->engine, channel_id) && JS_NewClass(dom->engine, channel_id, &channel_def) < 0))
        return -1;
    DValue *port = d_retain(dom, ctx, JS_NewObjectProto(ctx, dom->event_target_prototype->value));
    DValue *channel = port != NULL ? d_retain(dom, ctx, JS_NewObject(ctx)) : NULL;
    if (channel == NULL) return -1;
    JS_SetClassProto(ctx, port_id, JS_DupValue(ctx, port->value));
    JS_SetClassProto(ctx, channel_id, JS_DupValue(ctx, channel->value));
    if (d_event_target(dom, ctx, port->value, port_id, NULL) < 0 ||
        d_method(dom, ctx, port->value, "postMessage", port_member, 1, P_POST) < 0 ||
        d_method(dom, ctx, port->value, "start", port_member, 0, P_START) < 0 ||
        d_method(dom, ctx, port->value, "close", port_member, 0, P_CLOSE) < 0 ||
        port_onmessage(dom, ctx, port->value) < 0 ||
        d_event_handler_named(dom, ctx, port->value, "messageerror") < 0 ||
        d_accessor(dom, ctx, channel->value, "port1", channel_member, 0, false) < 0 ||
        d_accessor(dom, ctx, channel->value, "port2", channel_member, 1, false) < 0)
        return -1;
    JSValue port_interface = d_interface_new(ctx, "MessagePort", 0, NULL, port->value, JS_UNDEFINED);
    if (JS_IsException(port_interface) ||
        JS_DefinePropertyValueStr(ctx, global, "MessagePort", port_interface, JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE) < 0)
        return -1;
    JSValue channel_interface = d_interface_new(ctx, "MessageChannel", 0, channel_construct, channel->value,
                                                JS_UNDEFINED);
    return JS_IsException(channel_interface) ||
           JS_DefinePropertyValueStr(ctx, global, "MessageChannel", channel_interface,
                                     JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE) < 0 ? -1 : 0;
}

int d_message_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global)
{
    /* A worker's postMessage is its scope's (worker.c), not a window's. */
    if (d_clone_setup(dom, ctx, global) < 0 || d_message_event_install(dom, ctx, global) < 0 ||
        (!d_is_worker(dom) && d_method(dom, ctx, global, "postMessage", post_message, 1, 0) < 0) ||
        channel_install(dom, ctx, global) < 0)
        return -1;
    /* A window's onmessage and onmessageerror are WindowEventHandlers',
     * which event.c installs; a worker's are DedicatedWorkerGlobalScope's,
     * installed here. */
    return d_is_worker(dom) && (d_event_handler(dom, ctx, global, D_EVENT_MESSAGE) < 0 ||
                                d_event_handler(dom, ctx, global, D_EVENT_MESSAGEERROR) < 0) ? -1 : 0;
}

#include "lanes.inc"
