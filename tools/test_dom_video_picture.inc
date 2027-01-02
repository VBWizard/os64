/* A VIDEO AS A PICTURE (libdom/media.c § d_media_still; IMAGE_BITMAP.md
 * § Slice 3): what drawImage and createImageBitmap take from a <video> in
 * each of its states, held to Chrome 159's rows
 * (tools/bitmap_captures/chrome159_videos.txt, whose page asks with the
 * same draw() and bitmap() as below), whose pixels may be read back, and
 * the life and the cost of the kept picture. The player is the media
 * cases' fake host with a picture added: number n of twenty is the
 * capture's clip's, its left half 5 + 11.65n grey and its right half the
 * grey of 21 - n. */

typedef struct {
    bool shown, tainted, refused, moves;    /* moves: each ask for pixels finds a later picture */
    uint32_t number;
    unsigned asks, made, rests;
} VideoPicture;
static VideoPicture video_pictures[sizeof(media_sessions) / sizeof(media_sessions[0])];
static char video_told[200];
static unsigned video_tellings;

/* The end of a task as yonder's scripts have it: a picture is lent for one. */
static void video_task_over(DomFixture *f)
{
    os64_js_outcome_t outcome = {0};
    os64_dom_script_ended(f->binding, "video picture", &outcome);
}
static void video_script(DomFixture *f, const char *source, const char *name)
{
    dom_script(f, source, name);
    video_task_over(f);
}

static VideoPicture *video_picture_of(void *session) { return &video_pictures[(MediaSession *)session - media_sessions]; }
static uint32_t video_grey(uint32_t n)
{
    uint32_t v = (uint32_t)(5 + 11.65 * n + 0.5);
    return 0xff000000u | v << 16 | v << 8 | v;
}
static os64_dom_media_still_answer_t video_still(void *opaque, void *session, os64_dom_media_still_t *still)
{
    (void)opaque;
    VideoPicture *p = video_picture_of(session);
    p->asks++;
    if (!p->shown) return OS64_DOM_MEDIA_STILL_NONE;
    if (still->pixels == NULL) return OS64_DOM_MEDIA_STILL_READY;
    if (p->refused) return OS64_DOM_MEDIA_STILL_REFUSED;
    still->origin_clean = !p->tainted;
    p->number += p->moves;
    if (still->number == p->number + 1) return OS64_DOM_MEDIA_STILL_READY;
    check(((uintptr_t)still->pixels & 63) == 0, "video picture: its pixels are aligned");
    p->made++;
    for (uint32_t y = 0; y < still->height; y++)
        for (uint32_t x = 0; x < still->width; x++)
            still->pixels[(size_t)y * still->width + x] = video_grey(x < still->width / 2 ? p->number : 21 - p->number);
    still->number = p->number + 1;
    return OS64_DOM_MEDIA_STILL_READY;
}
static void video_still_rest(void *opaque, void *session) { (void)opaque; video_picture_of(session)->rests++; }
static void video_still_refused(void *opaque, const os64_html_node_t *node, uint32_t width, uint32_t height, const char *why)
{
    (void)opaque;
    video_tellings++;
    snprintf(video_told, sizeof(video_told), "%s %ux%u %s", node->name, width, height, why);
}

static bool video_fixture(DomFixture *f)
{
    memset(video_pictures, 0, sizeof(video_pictures));
    video_told[0] = 0;
    video_tellings = 0;
    media_fixture(f);
    if (!fixture_ready(f)) return false;
    os64_dom_media_provider_t provider = media_provider;
    provider.still = video_still;
    provider.still_rest = video_still_rest;
    provider.still_refused = video_still_refused;
    os64_dom_set_media(f->binding, &provider);
    /* The capture's words are Chrome's, which the page has when it is shown
     * that agent. */
    check(JS_SetErrorDialect(gpu_context(f), JS_ERROR_DIALECT_V8) == 0, "video picture: Chrome's words");
    dom_script(f, STORAGE_ASSERT
        "var canvas=(w,h)=>{var c=document.createElement('canvas');c.width=w;c.height=h;return c.getContext('2d')};"
        "var px=(x,X,Y)=>[...x.getImageData(X,Y,1,1).data];var frame=p=>Math.round((p[0]-5)/11.65);"
        "var seen=x=>{try{var a=px(x,4,4);if(!a[3])return 'nothing drawn';"
        "var d=x.getImageData(0,0,200,200).data,w=0,h=0;"
        "for(var i=0;i<200;i++){if(d[(4*200+i)*4+3])w=i+1;if(d[(i*200+4)*4+3])h=i+1}"
        "return 'frame '+frame(a)+', '+w+'x'+h+', right '+(px(x,w-4,4)[0]>a[0]?'brighter':'darker')}"
        "catch(e){return 'tainted '+e.name}};"
        "var draw=v=>{var x=canvas(200,200);try{x.drawImage(v,0,0)}catch(e){return 'throws '+e.name}return seen(x)};"
        "var bitmap=(v,a)=>createImageBitmap(v,...(a||[])).then(b=>{var x=canvas(200,200);x.drawImage(b,0,0);"
        "return b.width+'x'+b.height+' '+seen(x)},e=>'rejects '+e.name+': '+e.message);"
        "var D,B;var take=(v,a)=>{D=draw(v);B='waits';bitmap(v,a).then(s=>{B=s})};"
        "var video=(src,more)=>{var v=document.createElement('video');v.muted=true;Object.assign(v,more||{});"
        "if(src)v.src=src;document.body.append(v);return v};var v;",
        "video picture: the capture's questions");
    return true;
}

/* `taken` is what the last take() left; the answers the capture's words. */
static void video_answer(DomFixture *f, const char *what, const char *drawn, const char *made)
{
    char source[700], name[160];
    snprintf(source, sizeof(source), STORAGE_ASSERT "assert(D===%s,'drawImage: '+D);assert(B===%s,'createImageBitmap: '+B);",
             drawn, made);
    snprintf(name, sizeof(name), "video picture: %s", what);
    video_script(f, source, name);
}
static void video_asked(DomFixture *f, const char *what, const char *drawn, const char *made)
{
    char name[160];
    snprintf(name, sizeof(name), "video picture: %s, asked", what);
    video_script(f, "take(v)", name);
    video_answer(f, what, drawn, made);
}
#define VIDEO_NONE "'nothing drawn'"
#define VIDEO_UNUSABLE \
    "\"rejects InvalidStateError: Failed to execute 'createImageBitmap' on 'Window': The image source is not usable.\""
#define VIDEO_NO_PICTURE VIDEO_NONE, VIDEO_UNUSABLE

/* A session whose metadata has come, `width` by `height`, its first picture
 * not yet shown. */
static VideoPicture *video_probed(DomFixture *f, size_t session, uint32_t width, uint32_t height)
{
    MediaSession *s = &media_sessions[session];
    media_turn(f, "video picture: opened");
    check(media_opened == session + 1, "video picture: has its session");
    s->facts.probed = s->facts.seekable = true;
    s->facts.duration = 2;
    s->facts.arrived = 2;
    s->facts.picture = width != 0;
    s->facts.width = width;
    s->facts.height = height;
    media_turn(f, "video picture: its metadata");
    return &video_pictures[session];
}
static VideoPicture *video_shown(DomFixture *f, size_t session, uint32_t width, uint32_t height, uint32_t number)
{
    VideoPicture *p = video_probed(f, session, width, height);
    MediaSession *s = &media_sessions[session];
    s->facts.current = s->facts.future = s->facts.enough = true;
    p->shown = true;
    p->number = number;
    media_turn(f, "video picture: its first picture");
    return p;
}

static void video_state_cases(void)
{
    DomFixture f;
    if (!video_fixture(&f)) return;
    video_script(&f, "v=video()", "video picture: a video with no src");
    video_asked(&f, "no src", VIDEO_NO_PICTURE);
    video_script(&f, "v.src='steps.mp4'", "video picture: given a src");
    video_asked(&f, "src just set", VIDEO_NO_PICTURE);
    VideoPicture *p = video_probed(&f, 0, 64, 48);
    MediaSession *s = &media_sessions[0];
    video_asked(&f, "at loadedmetadata, before a picture", VIDEO_NO_PICTURE);
    check(f.binding->canvas_bytes < 1u << 20 && p->made == 0, "video picture: none yet makes nothing");

    /* Decoded and in no document: Chrome 159, headless, answers "nothing
     * drawn" until its compositor has shown one; here the picture is lent
     * as soon as the player has it. */
    video_script(&f, "v.remove()", "video picture: out of the document");
    p->shown = true;
    s->facts.current = s->facts.future = s->facts.enough = true;
    media_turn(&f, "video picture: a picture");
    video_asked(&f, "a picture, never in the document", "'frame 0, 64x48, right brighter'", "'64x48 frame 0, 64x48, right brighter'");
    video_script(&f, "document.body.append(v)", "video picture: in the document");
    video_asked(&f, "in the document", "'frame 0, 64x48, right brighter'", "'64x48 frame 0, 64x48, right brighter'");
    video_script(&f, "v.width=128;v.height=30", "video picture: a box of its own");
    video_asked(&f, "width=128 height=30 attributes", "'frame 0, 64x48, right brighter'", "'64x48 frame 0, 64x48, right brighter'");
    video_script(&f, "v.style.display='none'", "video picture: no box");
    video_asked(&f, "display none", "'frame 0, 64x48, right brighter'", "'64x48 frame 0, 64x48, right brighter'");

    /* A seek: the picture before it until the player shows the new one. */
    video_script(&f, "v.currentTime=1.05;take(v)", "video picture: a seek just asked");
    video_answer(&f, "just asked to seek", "'frame 0, 64x48, right brighter'", "'64x48 frame 0, 64x48, right brighter'");
    video_script(&f, "v.addEventListener('seeking',()=>take(v),{once:true})", "video picture: hears seeking");
    media_turn(&f, "video picture: seeking");
    video_answer(&f, "at seeking", "'frame 0, 64x48, right brighter'", "'64x48 frame 0, 64x48, right brighter'");
    video_script(&f, "D=B=0;v.addEventListener('seeked',()=>take(v),{once:true})", "video picture: hears seeked");
    p->number = 10;
    s->facts.seeked = s->seek_generation;
    s->facts.position = 1.05;
    media_turn(&f, "video picture: seeked");
    video_answer(&f, "at seeked", "'frame 10, 64x48, right brighter'", "'64x48 frame 10, 64x48, right brighter'");

    /* Playing: the picture of now; one task's two draws are one picture,
     * and a bitmap is the picture of its call. */
    video_script(&f, "v.play().catch(()=>{})", "video picture: plays");
    media_turn(&f, "video picture: playing");
    p->number = 12;
    unsigned made = p->made;
    video_script(&f, STORAGE_ASSERT "assert(draw(v)===draw(v));take(v)", "video picture: playing, twice in a task");
    check(p->made == made + 1, "video picture: a picture drawn twice is made once");
    p->number = 13;
    video_answer(&f, "playing, the picture of its call", "'frame 12, 64x48, right darker'", "'64x48 frame 12, 64x48, right darker'");
    /* A task long enough for the video to move on under it: its parts are
     * of one picture, its microtasks' too, and the next task's is the next. */
    p->moves = true;
    video_script(&f, STORAGE_ASSERT
        "var x=canvas(200,200),y=canvas(200,200),z;x.drawImage(v,0,0,32,48,0,0,32,48);x.drawImage(v,32,0,32,48,32,0,32,48);"
        "y.drawImage(v,0,0);assert(seen(x)==='frame 14, 64x48, right darker',seen(x));assert(seen(x)===seen(y),seen(y));"
        "Promise.resolve().then(()=>{z=draw(v)})", "video picture: a long task, in parts");
    video_script(&f, STORAGE_ASSERT "assert(z==='frame 14, 64x48, right darker',z);assert(draw(v)==='frame 15, 64x48, right darker')",
               "video picture: and the next task");
    p->moves = false;
    /* Drawn at another size it takes libdraw2d's fast route, a canvas's copy
     * of it the general one: the same pixels. */
    video_script(&f, STORAGE_ASSERT
        "var c=canvas(64,48),a=canvas(90,70),b=canvas(90,70);c.drawImage(v,0,0);a.drawImage(v,3.3,1.6,81,55);"
        "b.drawImage(c.canvas,3.3,1.6,81,55);a.drawImage(v,10,5,40,30,20,20,13,9);b.drawImage(c.canvas,10,5,40,30,20,20,13,9);"
        "var p=a.getImageData(0,0,90,70).data,q=b.getImageData(0,0,90,70).data;"
        "assert(p.every((n,i)=>n===q[i]));assert(new Set(p).size>6,'flat')", "video picture: scaled, as a canvas's copy is");
    p->number = 19;
    s->facts.ended = true;
    s->facts.position = 2;
    media_turn(&f, "video picture: played to its end");
    video_asked(&f, "after ended", "'frame 19, 64x48, right darker'", "'64x48 frame 19, 64x48, right darker'");
    video_script(&f, "v.remove()", "video picture: taken out of the document");
    video_asked(&f, "taken out of the document", "'frame 19, 64x48, right darker'", "'64x48 frame 19, 64x48, right darker'");

    video_script(&f, "v.addEventListener('emptied',()=>take(v),{once:true});v.src='steps.mp4?2'", "video picture: a new src");
    media_turn(&f, "video picture: emptied");
    video_answer(&f, "at emptied, a new src", VIDEO_NO_PICTURE);
    video_asked(&f, "the new src, opening", VIDEO_NO_PICTURE);
    video_shown(&f, 1, 64, 48, 2);
    video_asked(&f, "the new src, with a picture", "'frame 2, 64x48, right brighter'", "'64x48 frame 2, 64x48, right brighter'");
    video_script(&f, "v.removeAttribute('src');v.load()", "video picture: its src taken away");
    video_asked(&f, "src taken away and load()", VIDEO_NO_PICTURE);

    video_script(&f, "v=video('steps.mp4')", "video picture: one that will fail");
    video_shown(&f, 2, 64, 48, 2);
    video_script(&f, "v.src='gone.mp4'", "video picture: a file that is not there");
    media_turn(&f, "video picture: opening it");
    media_sessions[3].facts.error = OS64_DOM_MEDIA_ERR_SRC_NOT_SUPPORTED;
    media_turn(&f, "video picture: failed");
    video_script(&f, STORAGE_ASSERT "assert(v.error&&v.error.code===4)", "video picture: has an error");
    video_asked(&f, "a file that is not there, after a picture", VIDEO_NO_PICTURE);
    video_script(&f, "v=video('steps.mp4')", "video picture: one that breaks");
    video_shown(&f, 4, 64, 48, 2);
    media_sessions[4].facts.error = OS64_DOM_MEDIA_ERR_DECODE;
    media_turn(&f, "video picture: broke");
    video_asked(&f, "a decode error after a picture", VIDEO_NO_PICTURE);

    video_script(&f, "v=video('sound.mp4')", "video picture: a sound alone");
    video_probed(&f, 5, 0, 0);
    video_asked(&f, "a sound alone", VIDEO_NO_PICTURE);
    check(video_pictures[5].asks == 0, "video picture: a sound is not asked for a picture");
    video_script(&f, "v=video('',{preload:'none'});v.src='steps.mp4'", "video picture: preload none");
    media_turn(&f, "video picture: preload none, a turn");
    video_asked(&f, "preload none", VIDEO_NO_PICTURE);
    /* A document no window shows lends nothing, as an img there does. */
    video_script(&f, "v=document.implementation.createHTMLDocument('').createElement('video');v.src='steps.mp4'",
               "video picture: in a document with no window");
    video_asked(&f, "a document with no window", VIDEO_NO_PICTURE);
    video_script(&f, STORAGE_ASSERT
        "var a=new Audio('sound.mp4');assert(draw(a)==='throws TypeError',draw(a));"
        "bitmap(a).then(s=>{B=s})", "video picture: an audio element");
    video_script(&f, STORAGE_ASSERT
        "assert(B===\"rejects TypeError: Failed to execute 'createImageBitmap' on 'Window': The provided value is not of type '"
        "(Blob or HTMLCanvasElement or HTMLImageElement or HTMLVideoElement or ImageBitmap or ImageData or OffscreenCanvas or "
        "SVGImageElement or VideoFrame)'.\",B)", "video picture: an audio element is no source");
    check(video_tellings == 0, "video picture: none of these is a refusal of this browser's");
    fixture_free(&f);
}

/* The size asked is videoWidth by videoHeight, the box's; parts, sizes and
 * turns are an img's. */
static void video_size_cases(void)
{
    DomFixture f;
    if (!video_fixture(&f)) return;
    video_script(&f, "v=video('wide.mp4')", "video picture: pixels twice as wide as tall");
    video_shown(&f, 0, 128, 48, 0);
    video_asked(&f, "pixels twice as wide as tall", "'frame 0, 128x48, right brighter'", "'128x48 frame 0, 128x48, right brighter'");
    video_script(&f, "bitmap(v,[10,0,20,10]).then(s=>{B=s})", "video picture: a crop");
    video_script(&f, STORAGE_ASSERT "assert(B==='20x10 frame 0, 20x10, right darker',B)", "video picture: a crop of 10,0,20,10");
    video_script(&f, "v=video('steps.mp4')", "video picture: parts");
    VideoPicture *p = video_shown(&f, 1, 64, 48, 0);
    video_script(&f, STORAGE_ASSERT
        "var x=canvas(200,200);x.drawImage(v,10,0,40,48,5,5,80,96);"
        "var got=[frame(px(x,9,9)),px(x,80,9)[0]>128,px(x,90,9)[3]].join();assert(got==='0,true,0',got);"
        "x=canvas(200,200);x.drawImage(v,0,0,100,100);"
        "got=[frame(px(x,9,9)),px(x,99,99)[3],px(x,101,9)[3]].join();assert(got==='0,255,0',got);"
        "x=canvas(200,200);x.drawImage(v,60,0,40,48,0,0,40,48);"
        "got=[px(x,2,9)[3],px(x,5,9)[3]].join();assert(got==='255,0',got);", "video picture: nine arguments, five, a part past its edge");
    video_script(&f, "var R=[];[[{resizeWidth:32,resizeHeight:24}],[{imageOrientation:'flipY'}]].forEach((a,i)=>bitmap(v,a).then(s=>{R[i]=s}))",
               "video picture: resized and turned over");
    video_script(&f, STORAGE_ASSERT
        "assert(R.join('|')==='32x24 frame 0, 32x24, right brighter|64x48 frame 0, 64x48, right brighter',R.join('|'))",
        "video picture: a resize, flipY");
    /* What the arguments alone refuse is refused before the video is looked at. */
    unsigned asks = p->asks;
    video_script(&f, "[[0,0,0,4],[{resizeWidth:0}]].forEach((a,i)=>bitmap(v,a).then(s=>{R[i]=s}))", "video picture: no width");
    video_script(&f, STORAGE_ASSERT
        "assert(R.join('|')===\"rejects RangeError: Failed to execute 'createImageBitmap' on 'Window': The crop rect width is 0.|"
        "rejects InvalidStateError: Failed to execute 'createImageBitmap' on 'Window': The options's resizeWidth or resizeHeight is 0.\",R.join('|'))",
        "video picture: a crop of no width, resizeWidth 0");
    check(p->asks == asks, "video picture: a refused call does not look at the video");
    /* The video changes size in mid-play: the next picture is the new size. */
    media_sessions[1].facts.width = 100;
    media_turn(&f, "video picture: another size");
    video_asked(&f, "another size", "'frame 0, 100x48, right brighter'", "'100x48 frame 0, 100x48, right brighter'");
    fixture_free(&f);
}

/* Whether the page may read the pixels back is the host's to say, and it
 * follows the picture through a canvas and a bitmap. */
static void video_origin_cases(void)
{
    DomFixture f;
    if (!video_fixture(&f)) return;
    video_script(&f, "v=video('https://other.test/steps.mp4')", "video picture: another origin's");
    VideoPicture *p = video_shown(&f, 0, 64, 48, 0);
    p->tainted = true;
    video_asked(&f, "another origin", "'tainted SecurityError'", "'64x48 tainted SecurityError'");
    video_script(&f, STORAGE_ASSERT
        "var c=canvas(9,9);c.drawImage(v,0,0);throws('SecurityError',()=>c.canvas.toDataURL());"
        "c=canvas(9,9);c.drawImage(v,0,0,0,9,0,0,9,9);c.getImageData(0,0,1,1);", "video picture: another origin, toDataURL; a part of no width");
    video_script(&f, "v=video('',{crossOrigin:'anonymous'});v.src='https://other.test/steps.mp4'", "video picture: asked with CORS");
    video_shown(&f, 1, 64, 48, 0);
    check(media_sessions[1].cors == OS64_DOM_MEDIA_CORS_ANONYMOUS, "video picture: the host is asked with CORS");
    video_asked(&f, "another origin, crossOrigin, allowed", "'frame 0, 64x48, right brighter'", "'64x48 frame 0, 64x48, right brighter'");
    video_script(&f, "v=video('',{crossOrigin:'anonymous'});v.src='https://other.test/steps.mp4'", "video picture: and not allowed");
    media_turn(&f, "video picture: and not allowed, opening");
    media_sessions[2].facts.error = OS64_DOM_MEDIA_ERR_SRC_NOT_SUPPORTED;
    media_turn(&f, "video picture: and not allowed, failed");
    video_asked(&f, "another origin, crossOrigin, not allowed", VIDEO_NO_PICTURE);
    fixture_free(&f);
}

/* THE KEPT PICTURE: one block a video from its first draw, charged to the
 * page's canvas bytes, which a draw a frame adds nothing to; let go five
 * seconds after the last ask, and with the session. */
static void video_kept_cases(void)
{
    DomFixture f;
    if (!video_fixture(&f)) return;
    video_script(&f, "v=video('steps.mp4');var x=canvas(200,200),same;createImageBitmap(new ImageData(64,48)).then(b=>{same=b})",
               "video kept: a video and a bitmap of its size");
    /* With no picture to lend yet, an ask keeps nothing: no byte charged to
     * the page, and no turn owed to let one go. */
    VideoPicture *p = video_probed(&f, 0, 64, 48);
    video_script(&f, "x.drawImage(same,0,0)", "video kept: the canvas is made");
    size_t before = f.binding->canvas_bytes;
    video_script(&f, "x.drawImage(v,0,0)", "video kept: drawn before there is a picture");
    check(p->asks == 1 && f.binding->canvas_bytes == before, "video kept: none to lend, and nothing is made for it");
    check(os64_dom_media_next(f.binding) == UINT64_MAX, "video kept: nor is a turn owed for it");
    p = video_shown(&f, 0, 64, 48, 0);
    check(f.binding->canvas_bytes == before && os64_dom_media_next(f.binding) == UINT64_MAX,
          "video kept: nothing is owed a turn");
    video_script(&f, "x.drawImage(v,0,0)", "video kept: the first draw");
    size_t kept = f.binding->canvas_bytes - before;
    check(kept >= 64 * 48 * 4 && kept < 64 * 48 * 4 + 512, "video kept: one picture's bytes, charged to the page");
    check(os64_dom_media_next(f.binding) == p2b_ms + 5000, "video kept: owed a turn in five seconds");

    /* What a draw costs beyond a bitmap's: nothing. */
    JSContext *ctx = gpu_context(&f);
    size_t cost[2];
    for (int video = 0; video < 2; video++) {
        const char *source = video ? "(function(){x.drawImage(v,0,0)})" : "(function(){x.drawImage(same,0,0)})";
        JSValue step = JS_Eval(ctx, source, strlen(source), "video kept", JS_EVAL_TYPE_GLOBAL);
        JS_FreeValue(ctx, JS_Call(ctx, step, JS_UNDEFINED, 0, NULL));
        video_task_over(&f);
        size_t at = attempts + dom_attempts;
        unsigned made = p->made;
        for (int i = 0; i < 10; i++) {
            p->number = (uint32_t)i + 1;
            JS_FreeValue(ctx, JS_Call(ctx, step, JS_UNDEFINED, 0, NULL));
            video_task_over(&f);
        }
        cost[video] = attempts + dom_attempts - at;
        check(p->made - made == (video ? 10 : 0), "video kept: a new picture at each draw");
        JS_FreeValue(ctx, step);
    }
    check(cost[0] == cost[1], "video kept: a draw a frame allocates no more than a bitmap's");
    check(f.binding->canvas_bytes == before + kept, "video kept: and keeps no more");

    /* The five seconds are the last ask's: the turn after it starts them. */
    p2b_advance(3000);
    media_turn(&f, "video kept: the turn after the asks");
    check(os64_dom_media_next(f.binding) == p2b_ms + 5000, "video kept: five seconds from the last ask");
    p2b_advance(4999);
    media_turn(&f, "video kept: a moment under five seconds");
    check(f.binding->canvas_bytes == before + kept && p->rests == 0, "video kept: still kept");
    p2b_advance(1);
    media_turn(&f, "video kept: five seconds");
    check(f.binding->canvas_bytes == before && p->rests == 1, "video kept: let go, and the host told");
    check(os64_dom_media_next(f.binding) == UINT64_MAX, "video kept: owed nothing again");
    media_turn(&f, "video kept: another turn");
    check(p->rests == 1, "video kept: told once");
    p->number = 5;
    video_asked(&f, "after it was let go", "'frame 5, 64x48, right brighter'", "'64x48 frame 5, 64x48, right brighter'");
    check(f.binding->canvas_bytes >= before + kept, "video kept: kept again");
    before = f.binding->canvas_bytes;
    video_script(&f, "v.src='other.mp4'", "video kept: another load");
    check(f.binding->canvas_bytes == before - kept, "video kept: goes with its session");
    check(p->rests == 1, "video kept: a closed session is not told");
    fixture_free(&f);
}

/* A picture that is there and cannot be lent: nothing drawn, no bitmap, and
 * the host's record told once a session, with the reason. */
static void video_refused_cases(void)
{
    static const char kRefused[] =
        "\"rejects InvalidStateError: Failed to execute 'createImageBitmap' on 'Window': The ImageBitmap could not be allocated.\"";
    DomFixture f;
    if (!video_fixture(&f)) return;
    video_script(&f, "v=video('steps.mp4')", "video refused: a video");
    VideoPicture *p = video_shown(&f, 0, 64, 48, 3);
    /* The size of its block, from one that was lent and let go. */
    video_script(&f, "var x=canvas(1,1);x.drawImage(v,0,0)", "video refused: lent once");
    size_t block = f.binding->canvas_bytes;
    media_turn(&f, "video refused: the turn after the ask");
    p2b_advance(5000);
    media_turn(&f, "video refused: its picture let go");
    block -= f.binding->canvas_bytes;
    check(block >= 64 * 48 * 4, "video refused: the size of its block");

    /* No memory for the picture. */
    fail_size = block;
    video_asked(&f, "no memory for it", VIDEO_NONE, kRefused);
    fail_size = 0;
    check(video_tellings == 1 && strcmp(video_told, "video 64x48 no memory for it") == 0, video_told);
    video_asked(&f, "memory again", "'frame 3, 64x48, right brighter'", "'64x48 frame 3, 64x48, right brighter'");
    /* The host's own: a scaler it could not have. */
    p->refused = true;
    video_asked(&f, "no memory to convert it", VIDEO_NONE, kRefused);
    check(video_tellings == 1, "video refused: told once a session");
    p->refused = false;
    video_asked(&f, "converted again", "'frame 3, 64x48, right brighter'", "'64x48 frame 3, 64x48, right brighter'");

    video_script(&f, "v=video('steps.mp4?2')", "video refused: another");
    video_shown(&f, 1, 64, 48, 3)->refused = true;
    video_asked(&f, "another, no memory to convert it", VIDEO_NONE, kRefused);
    check(video_tellings == 2 && strcmp(video_told, "video 64x48 no memory to convert it") == 0, video_told);

    /* One pixel over what a picture may hold, and one as large as may be. */
    video_script(&f, "v=video('large.mp4')", "video refused: too large");
    VideoPicture *large = video_shown(&f, 2, 8388609, 1, 3);
    video_asked(&f, "too large", VIDEO_NONE, kRefused);
    check(large->made == 0 && strcmp(video_told, "video 8388609x1 more pixels than one may hold") == 0, video_told);

    /* The page's canvas memory: four of 32 MB are its 128, the last over it. */
    video_script(&f, "var held=[0,1,2].map(i=>{var c=canvas(4096,2048);c.fillRect(0,0,1,1);return c});v=video('uhd.mp4')",
               "video refused: a page with 96 MB of canvas");
    VideoPicture *uhd = video_shown(&f, 3, 4096, 2048, 3);
    video_tellings = 0;
    video_script(&f, "var x=canvas(200,200);x.drawImage(v,0,0);x.drawImage(v,0,0);D=seen(x);B='waits';createImageBitmap(v,0,0,4,4).catch(e=>{B=e.message})",
               "video refused: over the page's memory, asked");
    video_script(&f, STORAGE_ASSERT "assert(D==='nothing drawn',D);assert(/could not be allocated\\.$/.test(B),B)",
               "video refused: over the page's memory");
    check(uhd->made == 0 && video_tellings == 1 && strcmp(video_told, "video 4096x2048 over the page's canvas memory") == 0, video_told);
    /* A canvas gives its old pixels back at its next use. */
    video_script(&f, "var c=held.pop();c.canvas.width=1;c.fillRect(0,0,1,1);x.drawImage(v,0,0);D=seen(x)",
               "video refused: one canvas given back");
    video_script(&f, STORAGE_ASSERT "assert(D==='frame 3, 200x200, right darker'||D==='frame 3, 200x200, right brighter',D)",
               "video refused: and it is lent");
    check(uhd->made == 1, "video refused: made once there is room");
    fixture_free(&f);
}

/* A VIDEO IN NO DOCUMENT AT ITS END (media.c § park_effect). One a canvas
 * has taken in the last five seconds keeps its session, and gives its last
 * picture as Chrome 159 does; five seconds after the last ask it is parked.
 * One no canvas took is parked as it ends, and its picture goes with its
 * session though readyState reads 4: Chrome draws the last one
 * (DEBTS.md). */
static void video_parked_cases(void)
{
    for (int copied = 1; copied >= 0; copied--) {
        DomFixture f;
        if (!video_fixture(&f)) return;
        video_script(&f, "v=video('steps.mp4');v.remove();var heard='';v.addEventListener('ended',()=>{heard=draw(v)})",
                   "video parked: one in no document");
        VideoPicture *p = video_shown(&f, 0, 64, 48, 0);
        video_script(&f, "v.play().catch(()=>{})", "video parked: played");
        size_t closed = media_closed;
        for (uint32_t i = 1; i < 20; i++) {
            p2b_advance(100);
            p->number = i;
            media_sessions[0].facts.position = i / 10.0;
            if (copied) video_script(&f, "D=draw(v)", "video parked: copied each turn");
            media_turn(&f, "video parked: playing");
        }
        media_sessions[0].facts.ended = true;
        media_sessions[0].facts.position = 2;
        media_turn(&f, "video parked: ended");
        video_script(&f, STORAGE_ASSERT "assert(v.ended&&v.readyState===4,v.readyState+' '+v.ended)",
                   "video parked: ended, readyState 4");
        if (!copied) {
            check(media_closed == closed + 1, "video parked: one no canvas took is parked at its end");
            video_script(&f, STORAGE_ASSERT "assert(heard==='nothing drawn',heard)", "video parked: none in its ended handler");
            video_asked(&f, "parked", VIDEO_NO_PICTURE);
            fixture_free(&f);
            continue;
        }
        video_script(&f, STORAGE_ASSERT "assert(heard==='frame 19, 64x48, right darker',heard)",
                   "video parked: the last picture in its ended handler");
        /* Ten seconds of a page that goes on copying it. */
        for (int i = 0; i < 10; i++) {
            p2b_advance(1000);
            media_turn(&f, "video parked: copied on");
            video_asked(&f, "ended, copied on", "'frame 19, 64x48, right darker'", "'64x48 frame 19, 64x48, right darker'");
        }
        media_turn(&f, "video parked: the last copy's turn");
        check(media_closed == closed, "video parked: not while a canvas takes it");
        p2b_advance(4999);
        media_turn(&f, "video parked: a moment under five seconds");
        check(media_closed == closed, "video parked: not yet");
        p2b_advance(1);
        media_turn(&f, "video parked: five seconds");
        check(media_closed == closed + 1, "video parked: five seconds after the last copy");
        check(os64_dom_media_next(f.binding) == UINT64_MAX, "video parked: nothing of it kept");
        video_asked(&f, "parked after its copies", VIDEO_NO_PICTURE);
        fixture_free(&f);
    }
}

static void dom_video_picture_cases(void)
{
    video_state_cases();
    video_size_cases();
    video_origin_cases();
    video_kept_cases();
    video_refused_cases();
    video_parked_cases();
}
