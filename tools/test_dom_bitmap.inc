/* PICTURES A SCRIPT HOLDS (libdom/image_bitmap.c, IMAGE_BITMAP.md): what
 * createImageBitmap answers held to Chrome 159's capture, whose window an
 * error, a bitmap and a promise belong to, whether a picture's origin
 * follows it, and the life of a Blob's decode. The decoders themselves are
 * yonder's scripts host's (test_yonder_bitmap.inc). */

/* The engine's own words for a call that never reaches the function, and the
 * canvas's for drawImage's count of arguments. */
static const AnswerDiffers kBitmapDiffer[] = {
    {NULL, "new createImageBitmap", "throws TypeError: createImageBitmap is not a constructor"},
    {NULL, "ImageBitmap()", "throws TypeError: must be called with new"},
    {NULL, "drawn with 4 arguments", "rejects TypeError: drawImage requires three, five or nine arguments"},
};

static void bitmap_answers_case(void)
{
    static const AnswersRun run = {
        "bitmap", "tools/bitmap_captures/chrome159_bitmap.txt",
        "tools/bitmap_captures/bitmap_answers.js", "bitmap_answers", 150,
        kBitmapDiffer, sizeof(kBitmapDiffer) / sizeof(kBitmapDiffer[0])};
    size_t length = 0, size = 0;
    char *capture = gpu_read(run.capture, &length), *script = gpu_read(run.script, &size);
    check(capture != NULL && script != NULL, "bitmap: the capture and its page script are read");
    if (capture != NULL && script != NULL) answers_case(&run, "https://page.test/", false, capture, length, script);
    free(script);
    free(capture);
}

/* A bitmap cloned and sent, in a window and in a worker, and what a
 * worker's createImageBitmap answers. Chrome has the operation on
 * WorkerGlobalScope.prototype, as WebIDL says; a worker's operations here are
 * the global object's own. */
static const AnswerDiffers kBitmapCloneDiffer[] = {
    {"worker", "the function", "function,true,true,true,createImageBitmap,1"},
};

static void bitmap_clone_answers_case(void)
{
    static const char kBoth[] =
        "function bitmap_copies(realm,hand){if(realm!=='worker'){bitmap_clones(realm,hand);return}"
        "bitmap_worker_answers(realm,function(first){bitmap_clones(realm,function(rows){hand(first.concat(rows))})})}";
    static const AnswersRun run = {
        "bitmap copies", "tools/bitmap_captures/chrome159_bitmap_clones.txt",
        "tools/bitmap_captures/bitmap_clones.js", "bitmap_copies", 27,
        kBitmapCloneDiffer, sizeof(kBitmapCloneDiffer) / sizeof(kBitmapCloneDiffer[0])};
    size_t length = 0, size = 0, more = 0;
    char *capture = gpu_read(run.capture, &length), *clones = gpu_read(run.script, &size);
    char *worker = gpu_read("tools/bitmap_captures/bitmap_worker_answers.js", &more);
    check(capture != NULL && clones != NULL && worker != NULL, "bitmap copies: the capture and its scripts are read");
    if (capture != NULL && clones != NULL && worker != NULL) {
        size_t cap = size + more + sizeof(kBoth) + 3;
        char *script = malloc(cap);
        if (script == NULL) abort();
        snprintf(script, cap, "%s\n%s\n%s", clones, worker, kBoth);
        for (int realm = 0; realm < 2; realm++)
            answers_case(&run, "https://page.test/", realm != 0, capture, length, script);
        free(script);
    }
    free(worker);
    free(clones);
    free(capture);
}

/* A decoder of the test's own: a Blob is its first letter, `n` no picture
 * and any other a 2 by 2 one, and it is ready once `bitmap_ready` holds the
 * letter. */
typedef struct { char letter; uint32_t pixels[4]; } BitmapProbe;
static const char *bitmap_ready = "";
static unsigned bitmap_taken, bitmap_given_back, bitmap_room;
static char bitmap_order[32];
static void *bitmap_probe_submit(uint64_t *owner, const uint8_t *bytes, size_t length)
{
    if (bitmap_taken - bitmap_given_back >= bitmap_room) return NULL;
    *owner = 7;
    BitmapProbe *probe = calloc(1, sizeof(*probe));
    probe->letter = length != 0 ? (char)bytes[0] : 'n';
    for (int i = 0; i < 4; i++) probe->pixels[i] = 0xff102030;
    size_t at = strlen(bitmap_order);
    if (at + 1 < sizeof(bitmap_order)) bitmap_order[at] = probe->letter, bitmap_order[at + 1] = 0;
    bitmap_taken++;
    return probe;
}
static int bitmap_probe_poll(void *job, draw2d_surface_t *pixels)
{
    BitmapProbe *probe = job;
    if (strchr(bitmap_ready, probe->letter) == NULL) return 0;
    if (probe->letter == 'n') return -1;
    *pixels = (draw2d_surface_t){probe->pixels, 2, 2, 8, sizeof(probe->pixels), DRAW2D_ARGB8_STRAIGHT};
    return 1;
}
static void bitmap_probe_release(void *job)
{
    bitmap_given_back++;
    free(job);
}
static const os64_dom_bitmap_decode_t kBitmapProbe = {bitmap_probe_submit, bitmap_probe_poll, bitmap_probe_release};
static void bitmap_probe_reset(const char *ready, unsigned room)
{
    bitmap_ready = ready;
    bitmap_room = room;
    bitmap_taken = bitmap_given_back = 0;
    bitmap_order[0] = 0;
}
static int bitmap_fire(os64_dom_t *dom)
{
    os64_js_outcome_t out;
    int fired = 0;
    while (fired < 64 && os64_dom_media_fire(dom, &out)) fired++;
    return fired;
}

/* The rows of tools/bitmap_captures/bitmap_detached.html asked again: the
 * windows here are one cluster's, C the frame. A function called with no
 * receiver acts for the window it is of, as every one of yonder's does and
 * as WebIDL says; Chrome 159 refuses this one. The refusal of a receiver
 * that is no window is in the binding's own words. */
#define BITMAP_REFUSED(kind, words) \
    "rejects " kind ": Failed to execute 'createImageBitmap' on 'Window': " words " frame promise frame"
#define BITMAP_NOT_ONE \
    "The provided value is not of type '(Blob or HTMLCanvasElement or HTMLImageElement or HTMLVideoElement or " \
    "ImageBitmap or ImageData or OffscreenCanvas or SVGImageElement or VideoFrame)'."
static const AnswerDiffers kBitmapFrameDiffer[] = {
    {NULL, "live frame, its function alone, canvas", "resolves 4x4 bitmap frame promise frame"},
    {NULL, "live frame, its alone, blob", "resolves 2x2 bitmap frame promise frame"},
    {NULL, "live frame, ours on it, blob", "resolves 2x2 bitmap frame promise frame"},
    {NULL, "live frame, its on us, blob", "resolves 2x2 bitmap here promise here"},
    {NULL, "live frame, its alone, no width", BITMAP_REFUSED("RangeError", "The crop rect width is 0.")},
    {NULL, "live frame, its alone, undefined", BITMAP_REFUSED("TypeError", BITMAP_NOT_ONE)},
    {NULL, "removed frame, its function alone, canvas", "waits"},
    {NULL, "removed frame, its alone, blob", "returns undefined"},
    {NULL, "removed frame, its on us, blob", "resolves 2x2 bitmap here promise here"},
    {NULL, "removed frame, its alone, no width", BITMAP_REFUSED("RangeError", "The crop rect width is 0.")},
    {NULL, "removed frame, its alone, undefined", BITMAP_REFUSED("TypeError", BITMAP_NOT_ONE)},
    {NULL, "its blob, removed while it decodes", "waits"},
    {NULL, "ours on an object", "rejects TypeError: Expected a Window receiver here promise here"},
};

static void bitmap_frame_cases(void)
{
    static const char kAsk[] =
        "globalThis.answered=[];globalThis.said={};globalThis.W={ImageBitmap:C.ImageBitmap,Promise:C.Promise,Error:C.Error,"
        "DOMException:C.DOMException};globalThis.fn=C.createImageBitmap;"
        "globalThis.of=(o,n)=>o instanceof globalThis[n]?'here':o instanceof W[n]?'frame':'other';"
        "globalThis.realmOf=e=>e instanceof Error||e instanceof DOMException?'here':"
        "e instanceof W.Error||e instanceof W.DOMException?'frame':'other';"
        "globalThis.T=function(q,f){var v;try{v=f()}catch(e){said[q]='throws '+e.name+': '+e.message+' '+realmOf(e);return}"
        "if(!v||!v.then){said[q]='returns '+v;return}said[q]='waits';"
        "Promise.prototype.then.call(v,b=>{said[q]='resolves '+b.width+'x'+b.height+' bitmap '+of(b,'ImageBitmap')+"
        "' promise '+of(v,'Promise')},e=>{said[q]='rejects '+e.name+': '+e.message+' '+realmOf(e)+' promise '+of(v,'Promise')})};"
        "globalThis.c=document.createElement('canvas');c.width=c.height=4;c.getContext('2d').fillRect(0,0,4,4);"
        "globalThis.png=new Blob(['a']);"
        "globalThis.fc=C.document.createElement('canvas');fc.width=fc.height=3;fc.getContext('2d');"
        "globalThis.ask=function(n){"
        "T(n+'its function alone, canvas',()=>fn(c));T(n+'its function on it, canvas',()=>fn.call(C,c));"
        "T(n+'ours on it, canvas',()=>createImageBitmap.call(C,c));T(n+'its on us, canvas',()=>fn.call(globalThis,c));"
        "T(n+'its alone, blob',()=>fn(png));"
        "T(n+'ours on it, blob',()=>createImageBitmap.call(C,png));T(n+'its on us, blob',()=>fn.call(globalThis,png));"
        "T(n+'its alone, no width',()=>fn(c,0,0,0,1));T(n+'its alone, undefined',()=>fn(undefined));"
        "T(n+'ours on it, no width',()=>createImageBitmap.call(C,c,0,0,0,1));"
        "T(n+'ours on it, undefined',()=>createImageBitmap.call(C,undefined));"
        "T(n+'ours on it, no arguments',()=>createImageBitmap.call(C))};"
        "ask('live frame, ');T('ours on us, the frame\\'s canvas',()=>createImageBitmap(fc));"
        "T('ours on an object',()=>createImageBitmap.call({},c));T('ours on null',()=>createImageBitmap.call(null,c));";
    CeFixture f;
    size_t length = 0;
    char *capture = gpu_read("tools/bitmap_captures/chrome159_bitmap_detached.txt", &length);
    if (capture == NULL || !authority_open(&f, OS64_JS_TEARDOWN_FATAL, 0)) {
        check(false, "bitmap frames: fixture");
        if (capture != NULL) ce_close(&f);
        free(capture);
        return;
    }
    chrome_agent = GPU_AGENT;
    for (int i = 0; i < 5; i++) {
        os64_dom_set_user_agent(f.bindings[i], chrome_agent_of, NULL);
        os64_dom_set_bitmap_decode(f.bindings[i], &kBitmapProbe);
    }
    bitmap_probe_reset("a", 32);
    realm_script(ce_realms[0], kAsk, "bitmap frames: a live frame asked");
    bitmap_fire(f.bindings[2]);
    bitmap_fire(f.bindings[0]);
    bitmap_ready = "";
    realm_script(ce_realms[0], "T('its blob, removed while it decodes',()=>fn(png));retireC();ask('removed frame, ');"
                 "T('ours on us, a removed frame\\'s canvas',()=>createImageBitmap(fc));", "bitmap frames: and a removed one");
    bitmap_ready = "a";
    bitmap_fire(f.bindings[2]);
    bitmap_fire(f.bindings[0]);
    /* An img of a frame's is yonder's to lend (test_yonder_bitmap.inc). */
    realm_script(ce_realms[0], "for(var q in said)answered.push('window|'+q+'|'+said[q]);", "bitmap frames: the rows");
    JSContext *ctx = ce_contexts[0];
    JSValue global = JS_GetGlobalObject(ctx), differ = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, global, "capture", JS_NewStringLen(ctx, capture, length));
    for (size_t i = 0; i < sizeof(kBitmapFrameDiffer) / sizeof(kBitmapFrameDiffer[0]); i++)
        JS_SetPropertyStr(ctx, differ, kBitmapFrameDiffer[i].question, JS_NewString(ctx, kBitmapFrameDiffer[i].ours));
    JS_SetPropertyStr(ctx, global, "differ", differ);
    JS_SetPropertyStr(ctx, global, "realm", JS_NewString(ctx, "window"));
    JS_SetPropertyStr(ctx, global, "rows", JS_NewInt32(ctx, 29));
    JS_FreeValue(ctx, global);
    realm_script(ce_realms[0], "capture=capture.split('\\n').filter(l=>!/frame's img/.test(l)).join('\\n')",
                 "bitmap frames: the capture less its imgs");
    JSValue differs = JS_Eval(ctx, kAnswersCompare, strlen(kAnswersCompare), "bitmap frames: compare", JS_EVAL_TYPE_GLOBAL);
    if (JS_IsException(differs)) differs = JS_GetException(ctx);
    const char *text = JS_ToCString(ctx, differs);
    if (text == NULL || *text) fprintf(stderr, "bitmap frames: the rows that differ:\n%s\n", text ? text : "?");
    check(text != NULL && !*text, "bitmap frames: whose error, whose bitmap and whose promise, as Chrome's");
    JS_FreeCString(ctx, text);
    JS_FreeValue(ctx, differs);
    ce_close(&f);
    check(bitmap_taken == bitmap_given_back, "bitmap frames: every decode is given back");
    free(capture);
}

/* A picture whose origin may not be read keeps that through every door: a
 * bitmap of it, of a canvas it was drawn on and of such a bitmap, cut,
 * resized or turned, taints the canvas it is drawn on; and one that may be
 * read leaves it readable. */
static void bitmap_origin_cases(void)
{
    DomFixture f = fixture_new(NULL);
    if (!fixture_ready(&f)) return;
    os64_dom_image_provider_t provider = {.acquire = canvas_test_image, .release = canvas_test_return};
    os64_dom_set_images(f.binding, &provider);
    canvas_image_loans = canvas_image_returns = 0;
    dom_script(&f, STORAGE_ASSERT
        "globalThis.seen=[];globalThis.left=0;"
        "var img=src=>{var i=new Image();i.src=src;return i};"
        "var on=i=>{var c=document.createElement('canvas');c.width=c.height=2;c.getContext('2d').drawImage(i,0,0);return c};"
        "var C=createImageBitmap,doors={"
        "'an img':i=>C(i),'a canvas':i=>C(on(i)),'a cut':i=>C(i,0,0,1,1),'a cut outside it':i=>C(i,9,9,1,1),"
        "'a resize':i=>C(i,{resizeWidth:5}),'a turn':i=>C(i,{imageOrientation:'flipY'}),"
        "'a bitmap':i=>C(i).then(b=>C(b)),'a bitmap cut':i=>C(i).then(b=>C(b,0,0,1,1)),"
        "'a bitmap resized':i=>C(i).then(b=>C(b,{resizeWidth:3,resizeQuality:'pixelated'})),"
        "'a canvas of a bitmap':i=>C(i).then(b=>C(on(b)))};"
        "for(let n in doors)for(let kind of ['clean','tainted']){left++;doors[n](img(kind)).then(b=>{var c=on(b),read='read';"
        "try{c.getContext('2d').getImageData(0,0,1,1)}catch(e){read=e.name}"
        "seen.push(n+' '+kind+' '+read);left--},e=>{seen.push(n+' '+e);left--})}",
        "bitmap origins: asked");
    dom_script(&f, STORAGE_ASSERT
        "assert(left===0&&seen.length===20,left+' left');"
        "for(var s of seen)assert(/ clean read$| tainted SecurityError$/.test(s),s);",
        "bitmap origins: each door keeps what may be read");
    /* The same bitmap drawn on a readable canvas, and kept from a clone. */
    dom_script(&f, STORAGE_ASSERT
        "globalThis.done=0;createImageBitmap((()=>{var i=new Image();i.src='tainted';return i})()).then(b=>{"
        "var c=document.createElement('canvas'),x=c.getContext('2d');x.fillRect(0,0,1,1);x.getImageData(0,0,1,1);"
        "x.drawImage(b,0,0,1,1,0,0,1,1);throws('SecurityError',()=>c.toDataURL());"
        "throws('DataCloneError',()=>structuredClone(b));throws('DataCloneError',()=>structuredClone({a:[b]}));"
        "throws('DataCloneError',()=>structuredClone(5,{transfer:[b]}));"
        "var m=new MessageChannel();throws('DataCloneError',()=>m.port1.postMessage(b));"
        "throws('DataCloneError',()=>m.port1.postMessage(5,[b]));throws('DataCloneError',()=>postMessage(b,'*'));"
        "assert(b.width===2,'and it stays the sender\\'s');done++});",
        "bitmap origins: a clone is asked");
    dom_script(&f, STORAGE_ASSERT "assert(done===1)", "bitmap origins: a draw taints, and no clone is made");
    check(canvas_image_loans == canvas_image_returns, "bitmap origins: every picture is given back");
    fixture_free(&f);
}

/* An SVG 4 by 2 that draws nothing, or, asked "refused", one its host does
 * not draw. */
static uint32_t bitmap_svg_asks, bitmap_svg_draws, bitmap_svg_out;
static os64_dom_image_status_t bitmap_svg_sized(void *opaque, const os64_html_node_t *node, uint32_t width,
                                                uint32_t height, os64_dom_image_view_t *out)
{
    (void)opaque;
    bitmap_svg_draws++;
    bitmap_svg_out++;
    *out = (os64_dom_image_view_t){.surface = {NULL, width, height, (size_t)width * 4, 0, DRAW2D_ARGB8_STRAIGHT},
                                   .vector = true};
    return !strcmp(os64_html_attr(node, "src")->value, "refused") ? OS64_DOM_IMAGE_REFUSED : OS64_DOM_IMAGE_READY;
}
static os64_dom_image_status_t bitmap_svg_own(void *opaque, const os64_html_node_t *node, bool pixels,
                                              os64_dom_image_view_t *out)
{
    if (pixels) return bitmap_svg_sized(opaque, node, 4, 2, out);
    bitmap_svg_asks++;
    bitmap_svg_out++;
    *out = (os64_dom_image_view_t){.surface = {NULL, 4, 2, 16, 32, DRAW2D_ARGB8_STRAIGHT}, .vector = true};
    return OS64_DOM_IMAGE_READY;
}
static void bitmap_svg_back(void *opaque, os64_dom_image_view_t *view)
{ (void)opaque; (void)view; bitmap_svg_out--; }
static char bitmap_svg_said[80];
static void bitmap_svg_refused(void *opaque, uint32_t width, uint32_t height, const char *why)
{ (void)opaque; snprintf(bitmap_svg_said, sizeof bitmap_svg_said, "%ux%u %s", width, height, why); }

/* A picture that draws nothing is a clear bitmap, however it is cut and
 * resized, and keeps its origin; its pixels are asked for once each time. */
static void bitmap_clear_cases(void)
{
    DomFixture f = fixture_new(NULL);
    if (!fixture_ready(&f)) return;
    os64_dom_image_provider_t provider = {.acquire = bitmap_svg_own, .release = bitmap_svg_back,
        .acquire_sized = bitmap_svg_sized, .bitmap_refused = bitmap_svg_refused};
    os64_dom_set_images(f.binding, &provider);
    dom_script(&f, "globalThis.img=new Image();img.src='clear';globalThis.no=new Image();no.src='refused';", "bitmap clear: its imgs");
    bitmap_svg_asks = bitmap_svg_draws = bitmap_svg_out = 0;
    dom_script(&f, STORAGE_ASSERT
        "globalThis.seen=[];[[img],[img,{resizeWidth:8}],[img,{resizeWidth:3,resizeHeight:3}],[img,1,1,2,1],"
        "[img,1,1,2,1,{resizeWidth:6}],[img,-9,-9,2,2],[img,{imageOrientation:'flipY'}]].forEach((a,i)=>createImageBitmap(...a).then(b=>{"
        "var c=document.createElement('canvas'),x=c.getContext('2d');x.drawImage(b,0,0);var read='read';"
        "try{x.getImageData(0,0,1,1)}catch(e){read=e.name}seen[i]=b.width+'x'+b.height+read},e=>seen[i]=e.name))",
        "bitmap clear: seven asked");
    check(bitmap_svg_draws == 7 && bitmap_svg_asks == 7, "bitmap clear: each is drawn once");
    dom_script(&f, STORAGE_ASSERT "assert(seen.join()==='4x2,8x4,3x3,2x1,6x3,2x2,4x2'.replace(/(?=,|$)/g,'SecurityError'),seen.join())",
               "bitmap clear: seven made, their origin with them");
    check(bitmap_svg_said[0] == 0, "bitmap clear: none is refused");
    dom_script(&f, STORAGE_ASSERT "globalThis.seen=[];for(let a of [[no],[no,{resizeWidth:8}]])createImageBitmap(...a).catch(e=>seen.push(e.name))",
               "bitmap clear: one its host does not draw");
    dom_script(&f, STORAGE_ASSERT "assert(seen.join()==='InvalidStateError,InvalidStateError',seen.join())", "bitmap clear: is refused");
    check(!strcmp(bitmap_svg_said, "8x4 an SVG too large to draw"), "bitmap clear: and its host told, with its size");
    check(bitmap_svg_out == 0, "bitmap clear: every picture is given back");
    fixture_free(&f);
}

/* A Blob's decode: answered in the order asked whatever order the decoder
 * ends in, four of them out at once, one the decoder has no room for kept
 * till another comes back, each in a task of its own; and a window with
 * some out leaves them unanswered and gives every one back. */
static void bitmap_job_cases(void)
{
    os64_dom_blob_store_t *store = os64_dom_blob_store_new(0);
    DomFixture f = blob_fixture("https://page.test/", store, NULL);
    if (!fixture_ready(&f)) {
        os64_dom_blob_store_free(store);
        return;
    }
    os64_js_outcome_t out;
    static const char kHeard[] =
        "globalThis.heard=[];globalThis.b=n=>createImageBitmap(new Blob([n])).then(v=>heard.push(n+v.width),e=>heard.push(n+e.name));";
    /* What is not a Blob's is heard of a microtask late, a refusal at once. */
    dom_script(&f, "globalThis.o=[];(()=>{var c=document.createElement('canvas');createImageBitmap(c).then(()=>o.push('made'));"
                   "createImageBitmap(c,0,0,0,1).catch(()=>o.push('refused'));Promise.resolve().then(()=>o.push('next'))})();",
               "bitmap order: a canvas asked, then refused, then a microtask");
    dom_script(&f, STORAGE_ASSERT "assert(o.join()==='refused,next,made',o.join())", "bitmap order: is Chrome's");
    dom_script(&f, STORAGE_ASSERT "var e;globalThis.none=0;createImageBitmap(new Blob(['a'])).catch(e=>{"
                   "assert(e.name==='InvalidStateError');none++});", "bitmap jobs: a host with no decoder");
    check(bitmap_fire(f.binding) == 1, "bitmap jobs: answered in a task all the same");
    dom_script(&f, STORAGE_ASSERT "assert(none===1)", "bitmap jobs: with no picture");

    os64_dom_set_bitmap_decode(f.binding, &kBitmapProbe);
    bitmap_probe_reset("bc", 32);
    dom_script(&f, kHeard, "bitmap jobs: one asks");
    dom_script(&f, "b('a');b('b');b('c');b('n');b('d');b('e');", "bitmap jobs: six Blobs");
    check(bitmap_taken == 4 && !strcmp(bitmap_order, "abcn"), "bitmap jobs: four are out at once");
    check(!os64_dom_media_due(f.binding) && bitmap_fire(f.binding) == 0, "bitmap jobs: the second waits for the first");
    bitmap_ready = "abc";
    check(os64_dom_media_due(f.binding) && os64_dom_media_fire(f.binding, &out), "bitmap jobs: the first's task");
    dom_script(&f, STORAGE_ASSERT "assert(heard.join()==='a2',heard.join())", "bitmap jobs: answers one Blob");
    check(bitmap_taken == 5, "bitmap jobs: and sends the next to the decoder");
    bitmap_ready = "abcden";
    check(bitmap_fire(f.binding) == 5, "bitmap jobs: a task each");
    dom_script(&f, STORAGE_ASSERT "assert(heard.join()==='a2,b2,c2,nInvalidStateError,d2,e2',heard.join())",
               "bitmap jobs: in the order asked");
    check(bitmap_taken == 6 && bitmap_given_back == 6, "bitmap jobs: each given back");

    /* Room for one at a time, then for none. */
    bitmap_probe_reset("abc", 1);
    dom_script(&f, "heard=[];b('a');b('b');b('c');", "bitmap jobs: three, and room for one");
    check(bitmap_taken == 1 && bitmap_fire(f.binding) == 3, "bitmap jobs: each waits for room");
    dom_script(&f, STORAGE_ASSERT "assert(heard.join()==='a2,b2,c2',heard.join())", "bitmap jobs: and has its picture");
    bitmap_probe_reset("a", 0);
    dom_script(&f, "heard=[];b('a');", "bitmap jobs: no room, with none out");
    check(bitmap_fire(f.binding) == 1, "bitmap jobs: is answered, not kept");
    dom_script(&f, STORAGE_ASSERT "assert(heard.join()==='aInvalidStateError',heard.join())", "bitmap jobs: with no picture");

    /* The bytes are the bitmap's from the call on: the Blob collected and a
     * blob: address of it revoked change nothing. A Blob that is part of
     * another is its own bytes. */
    bitmap_probe_reset("yz", 1);
    dom_script(&f, "heard=[];(()=>{var k=new Blob(['z']),u=URL.createObjectURL(k),p=createImageBitmap(k);URL.revokeObjectURL(u);"
                   "p.then(v=>heard.push('z'+v.width));createImageBitmap(new Blob(['xyz']).slice(1,2)).then(v=>heard.push('y'+v.width))})();",
               "bitmap jobs: Blobs nobody holds");
    JS_RunGC(JS_GetRuntime(gpu_context(&f)));
    check(bitmap_fire(f.binding) == 2, "bitmap jobs: are decoded");
    dom_script(&f, STORAGE_ASSERT "assert(heard.join()==='z2,y2',heard.join())", "bitmap jobs: their bytes kept");
    check(!strcmp(bitmap_order, "zy"), "bitmap jobs: a slice is its own bytes");

    bitmap_probe_reset("", 2);
    dom_script(&f, "heard=[];b('a');b('b');b('c');", "bitmap jobs: a window is left with three out");
    blob_done(&f, store);
    check(bitmap_taken == 2 && bitmap_given_back == 2, "bitmap jobs: and gives back what it had out");
}

static DomFixture bitmap_worker(void)
{
    DomFixture f = {0};
    os64_js_outcome_t out;
    os64_js_config_t config = fixture_config();
    os64_dom_options_t options = worker_options_for_test();
    os64_dom_worker_settings_t settings = {&options, "", 0, OS64_DOM_NO_LINK, true};
    p2b_ms = 100;
    f.runtime = create_fixture(&config);
    f.binding = os64_dom_create_worker(f.runtime, &settings, &out);
    check(f.binding != NULL, "bitmap worker: a worker's binding");
    if (f.binding == NULL) return f;
    os64_dom_set_bitmap_decode(f.binding, &kBitmapProbe);
    return f;
}

/* A worker's Blobs, whose decoder ends inside its poll: each answered in a
 * message's turn, in the order asked, the oldest alone with the decoder; a
 * worker that ends with some asked gives that one back; and one with no
 * memory for the message is refused, its bytes and promise let go. */
static void bitmap_worker_cases(void)
{
    static const char kHeard[] =
        "globalThis.heard=[];globalThis.b=n=>createImageBitmap(new Blob([n])).then(v=>heard.push(n+v.width),e=>heard.push(n+e.name));";
    os64_js_outcome_t out;
    bitmap_probe_reset("abcdefn", 32);
    DomFixture f = bitmap_worker();
    if (f.binding == NULL) return worker_fixture_free(&f);
    dom_script(&f, kHeard, "bitmap worker: one asks");
    dom_script(&f, "b('a');b('n');b('b');b('c');b('d');b('e');setTimeout(()=>heard.push('timer'),0)", "bitmap worker: six Blobs");
    check(!os64_dom_media_due(f.binding), "bitmap worker: no media queue holds them");
    check(bitmap_taken == 1, "bitmap worker: the decoder has the first, and no copy of the rest");
    check(os64_dom_message_fire(f.binding, &out), "bitmap worker: the first is a message's turn");
    check(bitmap_taken == 2 && bitmap_given_back == 1, "bitmap worker: the second follows the first");
    dom_script(&f, WORKER_ASSERT "assert(heard.join()==='a2',heard.join())", "bitmap worker: which answers one");
    answers_pump(f.binding, p2b_ms + 100);
    dom_script(&f, WORKER_ASSERT "assert(heard.join()==='a2,nInvalidStateError,b2,c2,d2,e2,timer',heard.join())",
               "bitmap worker: the rest follow in the order asked");
    check(bitmap_taken == 6 && bitmap_given_back == 6, "bitmap worker: each given back");
    bitmap_probe_reset("ab", 32);
    dom_script(&f, "b('a');b('b')", "bitmap worker: ends with two asked");
    worker_fixture_free(&f);
    check(bitmap_taken == 1 && bitmap_given_back == 1, "bitmap worker: and gives back the one it had out");
    size_t refused = 0;
    bool done = false, quiet = true;
    for (size_t cut = 1; cut < 200 && !done; cut++) {
        bitmap_probe_reset("a", 4);
        f = bitmap_worker();
        if (f.binding == NULL) return worker_fixture_free(&f);
        JSContext *ctx = gpu_context(&f);
        static const char kStep[] = "(function(){return globalThis.createImageBitmap(new globalThis.Blob(['a'])).then})";
        JSValue step = JS_Eval(ctx, kStep, sizeof(kStep) - 1, "bitmap worker", JS_EVAL_TYPE_GLOBAL);
        cut_arm(&binding_cut, dom_attempts + cut);
        JSValue value = JS_Call(ctx, step, JS_UNDEFINED, 0, NULL);
        for (int fired = 0; fired < 8 && os64_dom_message_fire(f.binding, &out); fired++) {}
        done = !cut_end(&binding_cut);
        if (!done) refused++;
        if (JS_IsException(value)) JS_FreeValue(ctx, JS_GetException(ctx));
        quiet = quiet && !JS_HasException(ctx);
        JS_FreeValue(ctx, value);
        JS_FreeValue(ctx, step);
        worker_fixture_free(&f);
        quiet = quiet && bitmap_taken == bitmap_given_back;
    }
    check(done && quiet, "bitmap worker: the binding's allocations refused");
    printf("bitmap worker: the binding's allocations refused %zu times\n", refused);
}

/* A clone in the page's own runtime copies no pixels: the bytes are given
 * back when the last bitmap of them is closed, and a message never read
 * lets its go with the window. */
static void bitmap_shared_cases(void)
{
    DomFixture f = fixture_new(NULL);
    if (!fixture_ready(&f)) return;
    dom_script(&f, "createImageBitmap(new ImageData(1024,1024)).then(b=>{globalThis.b=b});", "bitmap shared: one of four megabytes");
    size_t one = f.binding->body_bytes;
    check(one >= 4u << 20, "bitmap shared: is charged to the page");
    dom_script(&f, "globalThis.copy=structuredClone([b,b,new Map([[b,b]])])[0];", "bitmap shared: cloned");
    check(f.binding->body_bytes == one, "bitmap shared: costs no more");
    dom_script(&f, "b.close();", "bitmap shared: the first closed");
    check(f.binding->body_bytes == one, "bitmap shared: the copy holds the pixels");
    dom_script(&f, "globalThis.moved=structuredClone(copy,{transfer:[copy]});", "bitmap shared: the copy sent");
    check(f.binding->body_bytes == one, "bitmap shared: costs no more either");
    dom_script(&f, STORAGE_ASSERT "assert(copy.width===0&&moved.width===1024);moved.close();", "bitmap shared: and the last closed");
    check(f.binding->body_bytes == 0, "bitmap shared: gives them back");
    dom_script(&f, "createImageBitmap(new ImageData(64,64)).then(b=>{globalThis.ch=new MessageChannel();"
                   "ch.port1.postMessage(b);postMessage(b,'*',[b])});", "bitmap shared: two messages nobody reads");
    check(f.binding->body_bytes >= 64 * 64 * 4, "bitmap shared: hold a bitmap's pixels");
    fixture_free(&f);
}

/* What the pixels cost is the page's to bound: a page past its bound is
 * refused as Chrome refuses, a closed bitmap gives its bytes back at once,
 * and one nobody holds when it is collected. */
static void bitmap_memory_cases(void)
{
    os64_dom_options_t options = os64_dom_default_options();
    options.max_body_bytes = 5u << 20;
    DomFixture f = fixture_new(&options);
    if (!fixture_ready(&f)) return;
    dom_script(&f, "globalThis.heard=[];globalThis.c=document.createElement('canvas');c.width=c.height=1024;"
                   "globalThis.ask=()=>createImageBitmap(c).then(b=>{heard.push(b.width);globalThis.kept=b},e=>heard.push(e.message));"
                   "ask();", "bitmap memory: one of four megabytes");
    size_t one = f.binding->body_bytes;
    check(one >= 4u << 20, "bitmap memory: is charged to the page");
    dom_script(&f, "ask();", "bitmap memory: a second");
    check(f.binding->body_bytes == one, "bitmap memory: is refused");
    dom_script(&f, "kept.close();", "bitmap memory: the first closed");
    check(f.binding->body_bytes == 0, "bitmap memory: gives its bytes back");
    dom_script(&f, "ask();", "bitmap memory: a third");
    dom_script(&f, STORAGE_ASSERT "assert(heard.length===3&&heard[0]===1024&&heard[2]===1024&&/could not be allocated\\.$/.test(heard[1]),"
                   "heard.join());kept=null;", "bitmap memory: made, refused, made");
    JS_RunGC(JS_GetRuntime(gpu_context(&f)));
    check(f.binding->body_bytes == 0, "bitmap memory: one nobody holds is collected");
    fixture_free(&f);
}

/* Each allocation refused in turn (engine_refusals says why the engine's
 * are a page each): a refused call rejects or throws, leaves no exception
 * behind and keeps no bytes. */
static void bitmap_sweep_cases(void)
{
    static const struct { const char *name, *step; } kRows[] = {
        {"a canvas", "globalThis.createImageBitmap(document.createElement('canvas'),{resizeWidth:7}).then"},
        {"a Blob", "globalThis.createImageBitmap(new globalThis.Blob(['a'])).then"},
        {"a refused one", "globalThis.createImageBitmap(5).then"},
    };
    for (size_t row = 0; row < sizeof(kRows) / sizeof(kRows[0]); row++) {
        char label[160];
        os64_dom_options_t options = os64_dom_default_options();
        snprintf(label, sizeof(label), "bitmap sweep: %s, the engine's allocations refused", kRows[row].name);
        engine_refusals(&options, label, kRows[row].step);
        size_t refused = 0;
        bool done = false, quiet = true, ended = true;
        for (size_t cut = 1; cut < 400 && !done; cut++) {
            DomFixture f = fixture_new(&options);
            if (!fixture_ready(&f)) return;
            JSContext *ctx = gpu_context(&f);
            os64_dom_set_bitmap_decode(f.binding, &kBitmapProbe);
            bitmap_probe_reset("a", 4);
            char source[320];
            snprintf(source, sizeof(source), "(function(){return %s})", kRows[row].step);
            JSValue step = JS_Eval(ctx, source, strlen(source), "bitmap sweep", JS_EVAL_TYPE_GLOBAL);
            cut_arm(&binding_cut, dom_attempts + cut);
            JSValue value = JS_Call(ctx, step, JS_UNDEFINED, 0, NULL);
            bitmap_fire(f.binding);
            done = !cut_end(&binding_cut);
            if (!done) refused++;
            if (JS_IsException(value)) JS_FreeValue(ctx, JS_GetException(ctx));
            quiet = quiet && !JS_HasException(ctx);
            ended = ended && !os64_dom_media_due(f.binding);
            JS_FreeValue(ctx, value);
            JS_FreeValue(ctx, step);
            fixture_free(&f);
            quiet = quiet && bitmap_taken == bitmap_given_back;
        }
        snprintf(label, sizeof(label), "bitmap sweep: %s, the binding's allocations refused", kRows[row].name);
        check(done && quiet && ended, label);
        printf("%s %zu times\n", label, refused);
    }
}

static void dom_bitmap_cases(void)
{
    bitmap_answers_case();
    bitmap_clone_answers_case();
    bitmap_frame_cases();
    bitmap_origin_cases();
    bitmap_clear_cases();
    bitmap_job_cases();
    bitmap_worker_cases();
    bitmap_shared_cases();
    bitmap_memory_cases();
    bitmap_sweep_cases();
}
