/* PICTURES A SCRIPT HOLDS, IN YONDER (IMAGE_BITMAP.md): createImageBitmap of
 * an img as yonder shows it and of a Blob as bitmap_decode.c decodes it,
 * held to Chrome 159's capture; in a page's frames; and a decode's end when
 * the page or the frame that asked is left. What the function itself
 * answers is libdom's (test_dom_bitmap.inc).
 *
 * This host decodes a PNG and a GIF with yonder's own decoders and refuses
 * the rest, so the rows of an img or a Blob of the other kinds are left out
 * here; bitmap_pictures.html run in yonder itself asks them all. */

#define BITMAP_HOST_SKIPS "/^(img|Blob), (webp|bmp|ico|jpeg)$/"

/* Where the answer is not Chrome's: an SVG with no size of its own takes
 * the size asked (DIVERGENCES.md), one sized in `em` counts as having none,
 * one of 16 million pixels is not drawn at that size, and a PNG with all its
 * rows is taken whatever follows them (DEBTS.md), and the big Blob here is a
 * JPEG. */
#define BITMAP_TOO_LARGE "rejects InvalidStateError(11): Failed to execute 'createImageBitmap' on 'Window': " \
    "The ImageBitmap could not be allocated."
#define BITMAP_NO_SIZE "rejects InvalidStateError(11): Failed to execute 'createImageBitmap' on 'Window': " \
    "The image element contains an SVG image without natural dimensions, and no resize options are specified."
#define BITMAP_WHOLE "4x4 [255,0,0,255 0,255,0,255 0,0,255,255 0,0,0,255]"
#define BITMAP_QUARTERS "8x8 [255,0,0,255 0,255,0,255 0,0,255,255 0,0,0,255]"
#define BITMAP_RED "8x8 [255,0,0,255 255,0,0,255 255,0,0,255 255,0,0,255]"
static const struct { const char *question, *ours; } bitmap_differs[]={
    {"img, png, a sum wrong after the last row",BITMAP_WHOLE},
    {"Blob, png, a sum wrong after the last row",BITMAP_WHOLE},
    {"img, svg with a view box alone, 8 by 8",BITMAP_QUARTERS},
    {"img, svg with a view box alone, cut 0 0 4 4, 8 by 8",BITMAP_RED},
    {"img, svg with no size at all, 8 by 8","8x8 [255,0,0,255 0,0,0,0 0,0,0,0 0,0,0,0]"},
    {"img, svg with no size at all, cut 0 0 4 4, 8 by 8",BITMAP_QUARTERS},
    {"img, svg 4 wide, a view box of 4, 8 by 8",BITMAP_QUARTERS},
    {"img, svg 4 wide, a view box of 4, cut 0 0 4 4, 8 by 8",BITMAP_RED},
    {"img, svg 4 high, a view box of 4, 8 by 8",BITMAP_QUARTERS},
    {"img, svg 4 high, a view box of 4, cut 0 0 4 4, 8 by 8",BITMAP_RED},
    {"img, svg 4 wide, 8 by 8","8x8 [255,0,0,255 0,255,0,255 0,0,0,0 0,0,0,0]"},
    {"img, svg 4 wide, cut 0 0 4 4, 8 by 8","8x8 [255,0,0,255 255,0,0,255 0,0,255,255 0,0,255,255]"},
    {"img, svg 100% wide and high, 8 by 8",BITMAP_QUARTERS},
    {"img, svg 100% wide and high, cut 0 0 4 4, 8 by 8",BITMAP_RED},
    {"img, svg 1em wide and high",BITMAP_NO_SIZE},
    {"img, svg 1em wide and high, 8 wide",BITMAP_NO_SIZE},
    {"img, svg 1em wide and high, 8 high",BITMAP_NO_SIZE},
    {"img, svg 1em wide and high, cut 0 0 4 4",BITMAP_NO_SIZE},
    {"img, svg 4000 by 4000, a view box of 4",BITMAP_TOO_LARGE},
    {"img, svg 4000 by 4000, a view box of 4, cut 0 0 4 4",BITMAP_TOO_LARGE},
    {"img, svg 4000 by 4000, a view box of 4, cut 0 0 4 4, 8 by 8",BITMAP_TOO_LARGE},
    {"when each settles","blob of no width rejected, canvas resolved, canvas resolved, 20 turns, blob resolved, "
                         "text rejected, big blob rejected"},
};

static void bitmap_chrome_case(void) {
    static const char head[]="<p id=out>-</p><script type=text/plain id=capture>", next[]="</script><script>",
        ask[]="</script><script>var answered=null;bitmap_pictures('window',function(r){answered=r;"
              "document.getElementById('out').textContent='answered'});</script>";
    char *script=classic_source("tools/bitmap_captures","bitmap_pictures.js");
    char *capture=classic_source("tools/bitmap_captures","chrome159_pictures.txt");
    if (script==NULL || capture==NULL) { free(script); free(capture); return; }
    size_t size=strlen(script)+strlen(capture)+sizeof(head)+sizeof(next)+sizeof(ask);
    char *html=malloc(size);
    snprintf(html,size,"%s%s%s%s%s",head,capture,next,script,ask);
    /* The capture's words are Chrome's, and so is the agent that has them. */
    for (size_t i=0;i<yonder_agent_npresets();i++)
        if (way_chrome_major(yonder_agent_preset(i)->agent)!=0) probe_agent=yonder_agent_preset(i)->agent;
    check(probe_agent!=NULL,"bitmap: a Chrome agent among the presets");
    fpic_page(html);
    probe_agent=NULL;
    free(html); free(script); free(capture);
    for (int i=0;i<400 && !os64_streq(frames_text_in(&g.page,"out"),"answered");i++) fpic_settle();
    check(os64_streq(frames_text_in(&g.page,"out"),"answered"),"bitmap: every picture is asked");
    check(frames_js("window.differ={}"),"bitmap: the rows that differ");
    for (size_t i=0;i<sizeof(bitmap_differs)/sizeof(bitmap_differs[0]);i++) {
        char code[640];
        snprintf(code,sizeof(code),"differ[\"%s\"]=\"%s\";",bitmap_differs[i].question,bitmap_differs[i].ours);
        check(frames_js(code),"bitmap: a row that differs");
    }
    check(frames_js("var want={},got={},bad=[],skip=" BITMAP_HOST_SKIPS ",n=0;"
        "document.getElementById('capture').textContent.split('\\n').forEach(function(l){var p=l.split('|');"
        "if(l&&!skip.test(p[1])){want[p[1]]=p.slice(2).join('|');n++}});"
        "answered.forEach(function(l){var p=l.split('|');if(!skip.test(p[1]))got[p[1]]=p.slice(2).join('|')});"
        "for(var q in differ){if(want[q]===differ[q])bad.push(q+': named as a difference and is none');want[q]=differ[q]}"
        "for(var q in want)if(got[q]!==want[q])bad.push(q+'\\n  ours   '+got[q]+'\\n  wanted '+want[q]);"
        "for(var q in got)if(!(q in want))bad.push(q+': no row of the capture');"
        "document.getElementById('out').textContent=bad.length?bad.join('\\n'):'the same '+n;"),"bitmap: the rows compared");
    if (!os64_streq(frames_text_in(&g.page,"out"),"the same 142"))
        fprintf(stderr,"bitmap: the rows that differ:\n%s\n",frames_text_in(&g.page,"out"));
    check(os64_streq(frames_text_in(&g.page,"out"),"the same 142"),"bitmap: each picture answers as Chrome's");
    check(nbitmap_jobs==0,"bitmap: every decode was let go of");
    fpic_drop();
}

/* Three black pixels by three. */
#define BITMAP_PNG "iVBORw0KGgoAAAANSUhEUgAAAAMAAAADCAAAAABzQ+pjAAAAC0lEQVR42mNgQAAAAAwAAe/oMyUAAAAASUVO" \
    "RK5CYII="

/* A frame asks as the page does, whatever its origin, and one that has gone
 * with a decode out is answered nothing. */
#define BITMAP_ASK "createImageBitmap(new Blob([Uint8Array.from(atob('" BITMAP_PNG "'),function(c){return c.charCodeAt(0)})]))" \
    ".then(function(m){document.getElementById('x').textContent='drawn '+m.width},"  \
    "function(e){document.getElementById('x').textContent=e.name})"
static void bitmap_frame_page_cases(void) {
    if (!s_frames_switch) return;
    static const struct { const char *name, *markup; } kinds[]={
        {"same origin","<iframe id=a src=f.html></iframe>"},
        {"sandboxed, opaque","<iframe id=a sandbox=allow-scripts src=f.html></iframe>"},
    };
    for (size_t i=0;i<sizeof(kinds)/sizeof(kinds[0]);i++) {
        char name[120];
        fake_answer(NULL,"https://fixture.test/f.html",200,"Content-Type: text/html\r\n",
                    "<p id=x>-</p><script>" BITMAP_ASK "</script>");
        fpic_page(kinds[i].markup);
        fpic_settle();
        snprintf(name,sizeof(name),"bitmap: %s: a frame's Blob is decoded",kinds[i].name);
        check(os64_streq(frames_text_in(frames_of(&g.page,"a"),"x"),"drawn 3"),name);
        fpic_drop();
    }
    fake_answer(NULL,"https://fixture.test/f.html",200,"Content-Type: text/html\r\n","<p id=x>-</p><script>" BITMAP_ASK "</script>");
    bitmap_pool_held=true;
    fpic_page("<iframe id=a src=f.html></iframe>");
    fpic_settle();
    check(nbitmap_jobs==1 && os64_streq(frames_text_in(frames_of(&g.page,"a"),"x"),"-"),"bitmap: a frame waits for its decode");
    check(frames_js("document.getElementById('a').remove()"),"bitmap: the frame is taken out");
    fpic_settle();
    check(nbitmap_jobs==0,"bitmap: and its decode with it");
    bitmap_pool_held=false;
    fpic_drop();
}

/* A page left with decodes out leaves none, and its memory with them; and
 * one too large is refused, the page's record saying why. */
static void bitmap_page_left_case(void) {
    fpic_page("<p id=x>-</p>");
    fpic_settle();
    fpic_drop();
    size_t before=live;
    bitmap_pool_held=true;
    fpic_page("<p id=x>-</p>");
    check(frames_js(BITMAP_ASK ";" BITMAP_ASK),"bitmap: a page asks for two");
    fpic_settle();
    check(nbitmap_jobs==2 && os64_streq(frames_text_in(&g.page,"x"),"-"),"bitmap: both wait");
    fpic_drop();
    bitmap_pool_held=false;
    check(nbitmap_jobs==0,"bitmap: a page left takes its decodes with it");
    check(live==before,"bitmap: and their memory");

    fpic_page("<p id=x>-</p>");
    check(frames_js("createImageBitmap(document.createElement('canvas'),{resizeWidth:100000,resizeHeight:100000})"
                    ".catch(function(e){document.getElementById('x').textContent=e.name})"),"bitmap: one of ten thousand million");
    fpic_settle();
    check(os64_streq(frames_text_in(&g.page,"x"),"InvalidStateError"),"bitmap: is refused");
    static char record[16384];
    yonder_diag_render(g.page.diag,record,sizeof(record));
    check(strstr(record,"image bitmap: 100000x100000: more pixels than one may hold")!=NULL,"bitmap: and the record says why");
    fpic_drop();
}

/* A bitmap handed to a worker and handed back, cloned and sent, as Chrome's
 * capture of bitmap_clones.html has it (its rows of both). */
static void bitmap_worker_echo_case(void) {
    char *capture=classic_source("tools/bitmap_captures","chrome159_bitmap_clones.txt");
    char *script=classic_source("tools/bitmap_captures","bitmap_worker.js");
    const char *want=capture!=NULL ? strstr(capture,"both|") : NULL;
    check(want!=NULL && script!=NULL,"bitmap worker: the capture has its rows");
    if (want==NULL || script==NULL) { free(capture); free(script); return; }
    workers_page("<p id=out>-</p><script>var all=[],worker=new Worker('bitmap_worker.js');"
        "function pattern(){return createImageBitmap(new ImageData(new Uint8ClampedArray([255,0,0,255,0,255,0,128]),2,1))}"
        "function shown(b){if(!b.width)return b.width+'x'+b.height;var c=document.createElement('canvas'),x=c.getContext('2d');"
        "x.drawImage(b,0,0);return b.width+'x'+b.height+' '+Array.from(x.getImageData(0,0,b.width,b.height).data).join()}"
        "function echo(send,back){return pattern().then(function(b){return new Promise(function(done){"
        "worker.onmessage=function(e){all.push('both|to a worker '+(send?'sent':'cloned')+', back '+(back?'sent':'cloned')+'|'+"
        "e.data.was+' there; '+shown(e.data.back)+'; ours '+b.width+'x'+b.height);done()};"
        "worker.postMessage({echo:b,back:back},send?[b]:[])})})}"
        "echo(false,false).then(function(){return echo(true,true)}).then(function(){return echo(true,false)}).then(function(){"
        "document.getElementById('out').textContent=all.join('\\n')+'\\n'})</script>");
    /* The questions it can import are the DOM host's to ask. */
    char *own=strstr(script,"importScripts(");
    if (own!=NULL) while (*own!=0 && *own!='\n') *own++=' ';
    check(script_land("/bitmap_worker.js",script),"bitmap worker: its script is landed");
    check(workers_settle(),"bitmap worker: the bitmaps come to rest");
    const char *out=frames_text_in(&g.page,"out");
    if (!os64_streq(out,want)) fprintf(stderr,"bitmap worker: ours\n%s\nwanted\n%s\n",out,want);
    check(os64_streq(out,want),"bitmap worker: a bitmap there and back is as Chrome's");
    workers_page_drop();
    free(script); free(capture);
}

/* A worker's Blobs, decoded on its thread; and one that ends, or is ended,
 * with some asked takes them with it. */
#define BITMAP_WORKER_BLOB "new Blob([Uint8Array.from(atob('" BITMAP_PNG "'),function(c){return c.charCodeAt(0)})])"
static void bitmap_worker_blob_cases(void) {
    workers_page("<p id=out>-</p><script>var w=new Worker('blob.js'),all=[];w.onmessage=function(e){"
        "all.push(typeof e.data==='string'?e.data:e.data.width+'x'+e.data.height);"
        "document.getElementById('out').textContent=all.join()}</script>");
    check(script_land("/blob.js","var tell=function(b){postMessage(b,[b])},told=function(e){postMessage(e.name)};"
        "createImageBitmap(" BITMAP_WORKER_BLOB ").then(tell,told);createImageBitmap(new Blob(['x'])).then(tell,told);"
        "createImageBitmap(" BITMAP_WORKER_BLOB ",1,1,2,1).then(tell,told);"
        "createImageBitmap(new ImageData(1,1),{resizeWidth:3000,resizeHeight:3000}).then(tell,told);postMessage('asked')"),
        "bitmap worker: a script with Blobs is landed");
    check(workers_settle(),"bitmap worker: its Blobs come to rest");
    if (!probe_text_is("out","asked,InvalidStateError,3x3,InvalidStateError,2x1"))
        fprintf(stderr,"bitmap worker: heard %s\n",frames_text_in(&g.page,"out"));
    check(probe_text_is("out","asked,InvalidStateError,3x3,InvalidStateError,2x1"),
        "bitmap worker: each is decoded, in the order asked, after a picture refused at once");
    check(javascript_record_has("FAILED worker https://fixture.test/blob.js: image bitmap: 3000x3000: "),
        "bitmap worker: the page's record says which bitmap this browser would not make");
    workers_page_drop();
    static const struct { const char *name, *page, *worker; } ends[]={
        {"closes itself","","close()"},
        {"is terminated","w.onmessage=function(){w.terminate();document.getElementById('out').textContent='ended'};","postMessage(1)"},
    };
    for (size_t i=0;i<sizeof(ends)/sizeof(ends[0]);i++) {
        char html[512], script[1024], name[96];
        snprintf(html,sizeof(html),"<p id=out>-</p><script>var w=new Worker('ends.js');%s</script>",ends[i].page);
        snprintf(script,sizeof(script),"for(var i=0;i<9;i++)createImageBitmap(" BITMAP_WORKER_BLOB ");%s",ends[i].worker);
        workers_page(html);
        snprintf(name,sizeof(name),"bitmap worker: one that %s with nine asked",ends[i].name);
        check(script_land("/ends.js",script) && workers_settle(),name);
        workers_page_drop();
    }
}

/* An SVG is drawn once for a bitmap, at the size the bitmap has, so one too
 * large to draw at its own size still makes a small one; the page's record
 * names the size of one that was not made. */
static void bitmap_svg_case(void) {
    fpic_page("<p id=x>-</p><img id=i src=\"data:image/svg+xml,%3Csvg xmlns='http://www.w3.org/2000/svg' "
              "width='4000' height='4000' viewBox='0 0 4 4'%3E%3Cpath d='M0 0h4v4h-4z'/%3E%3C/svg%3E\">");
    /* This host lays the page out nowhere, which is what asks for an img's
     * picture; a script's look at the img asks for it too. */
    fpic_settle();
    check(frames_js("document.getElementById('i').complete"),"bitmap: a large SVG is asked for");
    fpic_settle();
    uint64_t drawn=g.page.image_pixel_reads;
    check(frames_js("createImageBitmap(document.getElementById('i'),{resizeWidth:8})"
                    ".then(function(m){document.getElementById('x').textContent=m.width+'x'+m.height},"
                    "function(e){document.getElementById('x').textContent=e.message})"),
          "bitmap: a large SVG, 8 wide");
    fpic_settle();
    if (!os64_streq(frames_text_in(&g.page,"x"),"8x8"))
        fprintf(stderr,"bitmap: a large SVG, 8 wide: %s\n",frames_text_in(&g.page,"x"));
    check(os64_streq(frames_text_in(&g.page,"x"),"8x8"),"bitmap: is made");
    check(g.page.image_pixel_reads==drawn+1,"bitmap: and drawn once");
    check(frames_js("createImageBitmap(document.getElementById('i'))"
                    ".catch(function(e){document.getElementById('x').textContent=e.name})"),"bitmap: at its own size");
    fpic_settle();
    check(os64_streq(frames_text_in(&g.page,"x"),"InvalidStateError"),"bitmap: it is refused");
    static char record[16384];
    yonder_diag_render(g.page.diag,record,sizeof(record));
    check(strstr(record,"image bitmap: 4000x4000: an SVG too large to draw")!=NULL,"bitmap: and the record says so");
    fpic_drop();
}

static void bitmap_cases(void) {
    bitmap_chrome_case();
    bitmap_svg_case();
    bitmap_frame_page_cases();
    bitmap_page_left_case();
    bitmap_worker_echo_case();
    bitmap_worker_blob_cases();
}
