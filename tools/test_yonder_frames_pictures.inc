/* A FRAME'S PICTURES TOLD TO ITS SCRIPTS (IFRAME.md § A picture's events):
 * the `load` and `error` of an img in a frame's document or made in its
 * realm, decode()'s settling, what the img answers of itself, its pixels
 * for a canvas, an img moved between a page's document and a frame's, and
 * the page's record of a frame's pictures. Values are Chrome 159's and
 * Firefox 161's (the frames-f3 kit's framepics/), which answer alike in
 * every kind of frame. A page with frames off has no frame.
 * Included by test_yonder_scripts_host.c, whose helpers it uses. */

#define FPIC(w, h) "data:image/png,SIZED%20" #w "x" #h
#define FPIC_BROKEN "data:image/png,not-a-picture"

/* What a frame's document runs: `told(n, img)` puts in #x every event the
 * img hears, with what it answers of itself then. */
#define FPIC_TOLD "<p id=x>-</p><script>var said=[],x=document.getElementById('x');" \
    "function say(s){said.push(s);x.textContent=said.join(' ')}" \
    "function told(n,i){i.onload=function(){say(n+':load:'+i.complete+':'+i.naturalWidth+'x'+i.naturalHeight)};" \
    "i.onerror=function(){say(n+':error:'+i.complete+':'+i.naturalWidth)};return i}</script>"

/* Ways a script waits for a picture: one it puts in the document, one
 * never in it, one it decodes, one that cannot be read, and that one
 * decoded. */
#define FPIC_WAYS FPIC_TOLD "<script>var a=told('put',document.createElement('img'));a.src='" FPIC(20,10) "';" \
    "document.body.appendChild(a);" \
    "var b=told('new',new Image());b.src='" FPIC(30,10) "';" \
    "var c=new Image();c.src='" FPIC(40,10) "';c.decode().then(function(){say('decode:'+c.naturalWidth)}," \
    "function(e){say('decode:'+e.name)});" \
    "var d=told('bad',new Image());d.src='" FPIC_BROKEN "';" \
    "var e=new Image();e.src='" FPIC_BROKEN "';e.decode().then(function(){say('undecoded')}," \
    "function(z){say('refused:'+z.name)});" \
    "said.push('doc:'+(b.ownerDocument===document)+':'+new Image().complete)</script>"

/* The pictures' jobs out, in the order the pool was given them: the shared
 * fake holds one, and a page asks for several at once. */
static struct { os64_work_id_t id; yonder_picture_job_t *job; } fpic_jobs[32];
static int nfpic_jobs;
static os64_work_id_t fpic_submit(const os64_work_t *work) {
    if (*(const uint32_t *)work->job!=YONDER_JOB_PICTURE) {
        pool_submit_hook=NULL;
        os64_work_id_t id=os64_work_submit(g.pool,work);
        pool_submit_hook=fpic_submit;
        return id;
    }
    if (nfpic_jobs==32) return 0;
    fpic_jobs[nfpic_jobs].id=++pool_ids; fpic_jobs[nfpic_jobs].job=work->job;
    return fpic_jobs[nfpic_jobs++].id;
}
static yonder_picture_job_t *fpic_take(int i) {
    yonder_picture_job_t *job=fpic_jobs[i].job;
    memmove(&fpic_jobs[i],&fpic_jobs[i+1],(size_t)(--nfpic_jobs-i)*sizeof(fpic_jobs[0]));
    return job;
}
static bool fpic_cancel(os64_work_id_t id) {
    for (int i=0;i<nfpic_jobs;i++) if (fpic_jobs[i].id==id) { yonder_picture_release(fpic_take(i),NULL); return true; }
    return false;
}
static void fpic_page(const char *html) {
    pool_submit_hook=fpic_submit; pool_cancel_hook=fpic_cancel;
    frames_load_page(html,"https://fixture.test/page",true);
}
static void fpic_drop(void) {
    frames_load_drop();
    check(nfpic_jobs==0,"frames pictures: the page's drop leaves no picture out");
    pool_submit_hook=NULL; pool_cancel_hook=NULL;
}
/* The frames' tasks and pictures, each picture run and arrived in turn,
 * until neither has work. */
static void fpic_settle(void) {
    for (int quiet=0,round=0;round<200 && quiet<2;round++) {
        frames_scripts_settle();
        frames_resources();
        for (Page *c=&g.page;c!=NULL;c=(Page *)frames_next_in(&g.page,c)) pictures_feed(c);
        quiet=nfpic_jobs>0 ? 0 : quiet+1;
        if (nfpic_jobs==0) continue;
        yonder_picture_job_t *job=fpic_take(0);
        void *out=NULL;
        (void)yonder_picture_run(job,NULL,NULL,&out);
        picture_arrived(job,out);
        yonder_picture_release(job,out);
    }
}
/* `c`'s element x says `what` once. */
static bool fpic_says(const Page *c, const char *what) {
    const char *said=frames_text_in(c,"x"), *at=strstr(said,what);
    return at!=NULL && strstr(at+1,what)==NULL;
}
/* The five ways' answers in `c`, each told once. */
static bool fpic_ways(const Page *c) {
    static const char *const want[]={"doc:true:true","put:load:true:20x10","new:load:true:30x10","decode:40",
                                     "bad:error:true:0","refused:EncodingError"};
    bool all=c!=NULL;
    for (size_t i=0;i<sizeof(want)/sizeof(want[0]) && all;i++) all=fpic_says(c,want[i]);
    if (!all) fprintf(stderr,"frames pictures: said %s\n",frames_text_in(c,"x"));
    return all;
}

static void frames_pictures_cases(void) {
    if (!s_frames_switch) return;
    const char *html_type="Content-Type: text/html\r\n";

    /* The page itself, by the same script, first: what a first picture
     * makes the program keep is made here. */
    fpic_page("<p id=out>-</p>" FPIC_WAYS);
    fpic_settle();
    check(fpic_ways(&g.page),"frames pictures: the page itself: load, error and decode of images in and out of it");
    fpic_drop();
    size_t before=live;

    /* Every kind of frame a script runs in answers as the page itself. */
    static const struct { const char *kind, *markup; } kinds[]={
        {"same origin","<iframe id=a src=f.html></iframe>"},
        {"another origin","<iframe id=a src=https://b.test/f.html></iframe>"},
        {"sandboxed, opaque","<iframe id=a sandbox=allow-scripts src=f.html></iframe>"},
        {"sandboxed, of its origin","<iframe id=a sandbox='allow-scripts allow-same-origin' src=f.html></iframe>"},
        {"not displayed","<iframe id=a style=display:none src=f.html></iframe>"},
        {"srcdoc","<iframe id=a srcdoc=\"" FPIC_WAYS "\"></iframe>"},
    };
    for (size_t i=0;i<sizeof(kinds)/sizeof(kinds[0]);i++) {
        char name[160], html[4096];
        fake_answer(NULL,"https://fixture.test/f.html",200,html_type,FPIC_WAYS);
        fake_answer(NULL,"https://b.test/f.html",200,html_type,FPIC_WAYS);
        snprintf(html,sizeof(html),"<p id=out>-</p>%s",kinds[i].markup);
        fpic_page(html);
        fpic_settle();
        snprintf(name,sizeof(name),"frames pictures: %s: load, error and decode of images in and out of its document",
                 kinds[i].kind);
        check(fpic_ways(frames_of(&g.page,"a")),name);
        fpic_drop();
        snprintf(name,sizeof(name),"frames pictures: %s: the page's drop returns the heap",kinds[i].kind);
        check(live==before,name);
    }

    /* A frame inside a frame, and an about:blank its parent writes. */
    fake_answer(NULL,"https://fixture.test/f.html",200,html_type,FPIC_WAYS);
    fake_answer(NULL,"https://fixture.test/outer.html",200,html_type,"<iframe id=in src=f.html></iframe>");
    fpic_page("<p id=out>-</p><iframe id=a src=outer.html></iframe>");
    fpic_settle();
    check(fpic_ways(frames_of(frames_of(&g.page,"a"),"in")),"frames pictures: a frame in a frame: the same answers");
    fpic_drop();
    fpic_page("<p id=out>-</p><iframe id=a></iframe>");
    frames_turn();
    check(frames_js("var w=document.getElementById('a').contentWindow,p=document.getElementById('out');"
                    "w.document.body.innerHTML='<p id=x>-</p>';window.said=[];"
                    "var i=new w.Image();i.onload=function(e){said.push('new '+(i.ownerDocument===w.document)+' '+"
                    "(e instanceof w.Event)+' '+(e.target===i)+' '+i.naturalWidth);p.textContent=said.join()};"
                    "i.src='" FPIC(50,10) "'"),
          "frames pictures: the parent makes an Image of an about:blank frame's window");
    fpic_settle();
    check(probe_text_is("out","new true true true 50"),
          "frames pictures: it is the frame's document's and its load is an event of the frame's realm");
    fpic_drop();

    /* An img's requests: the second src takes the first's place, a src set
     * again after its load loads again, an empty one is an error, and one
     * with no src hears nothing. */
    fpic_page("<p id=out>-</p><iframe id=a srcdoc=\"" FPIC_TOLD
                     "<script>var t=told('twice',new Image());t.src='" FPIC(10,10) "';t.src='" FPIC(11,10) "';"
                     "var r=new Image(),n=0;r.onload=function(){say('again'+(++n));if(n<3)r.src='" FPIC(12,10) "'};"
                     "r.src='" FPIC(12,10) "';var m=told('empty',new Image());m.src='';told('none',new Image());"
                     "</script>\"></iframe>");
    fpic_settle();
    Page *a=frames_of(&g.page,"a");
    check(fpic_says(a,"twice:load:true:11x10") && strstr(frames_text_in(a,"x"),"10x10")==NULL,
          "frames pictures: a src set twice loads its second");
    check(fpic_says(a,"again1") && fpic_says(a,"again3") && !fpic_says(a,"again4"),
          "frames pictures: a src set again to the same address loads again");
    check(fpic_says(a,"empty:error:true:0") && strstr(frames_text_in(a,"x"),"none:")==NULL,
          "frames pictures: an empty src is an error, and no src is nothing");
    fpic_drop();

    /* A frame's view chooses its picture: 150 pixels wide where the page's
     * own is wider. */
    fpic_page("<p id=out>-</p><iframe id=a width=150 height=80 srcdoc=\"" FPIC_TOLD
                     "<img id=i sizes=100vw srcset='" FPIC(100,10) " 100w, " FPIC(200,10) " 200w, " FPIC(900,10) " 900w'>"
                     "<script>told('set',document.getElementById('i'))</script>\"></iframe>");
    fpic_settle(); (void)frames_lay_all(); fpic_settle();
    a=frames_of(&g.page,"a");
    check(a!=NULL && probe_id_in(a->way.doc,"i")!=NULL && image_source(a,probe_id_in(a->way.doc,"i"))->url!=NULL &&
          strstr(image_source(a,probe_id_in(a->way.doc,"i"))->url,"200x10")!=NULL,
          "frames pictures: srcset in a frame is chosen for the frame's view");
    if (!fpic_says(a,"set:load:")) fprintf(stderr,"frames pictures: srcset said %s\n",frames_text_in(a,"x"));
    check(fpic_says(a,"set:load:"),"frames pictures: and is told once");
    diag_observe(&g.page,"test");
    check(frames_record_count("0 not asked for, in frame 1")==1 && frames_record_count("FAILED")==0,
          "frames pictures: waiting for the view is no refusal on the record");
    fpic_drop();

    /* A frame's document still being parsed or written is measured from a
     * copy of its Page, which asks for no picture. */
    static const char *const reads[]={
        "<iframe id=a srcdoc=\"" FPIC_TOLD "<script>var i=new Image();told('read',i);i.src='" FPIC(20,10) "';"
        "say('c'+i.complete+(document.body.offsetWidth>0));i.src='" FPIC(30,10) "';"
        "say(i.naturalWidth+''+(document.body.offsetWidth>0))</script><p>after\"></iframe>",
        FPIC_TOLD "<iframe id=a></iframe><script>var w=document.getElementById('a').contentWindow;"
        "w.document.open();w.document.write(\"<p>written<img src='" FPIC(40,10) "'>\");var i=told('read',new w.Image());"
        "i.src='" FPIC(20,10) "';say('c'+i.complete+(w.document.body.offsetWidth>0));i.src='" FPIC(30,10) "';"
        "say(i.naturalWidth+''+(w.document.body.offsetWidth>0))</script>"};
    for (int r=0;r<2;r++) {
        fpic_page(reads[r]);
        fpic_settle();
        const Page *told=r==0 ? frames_of(&g.page,"a") : &g.page;
        if (told==NULL || !fpic_says(told,"read:load:true:30x10"))
            fprintf(stderr,"frames pictures: measured said %s\n",told ? frames_text_in(told,"x") : "-");
        check(told!=NULL && fpic_says(told,"cfalsetrue") && fpic_says(told,"0true") && fpic_says(told,"read:load:true:30x10"),
              "frames pictures: a geometry read while the frame's document arrives leaves its pictures as they were");
        fpic_drop();
    }

    /* A file is for a file's document: the page's scripts hear an error, and
     * it is asked for by nobody. */
    fpic_page("<p id=out>-</p>" FPIC_TOLD "<img src=file:///svg-image.svg>"
              "<script>var i=new Image();told('file',i);i.src='file:///svg-image.svg'</script>");
    fpic_settle();
    check(fpic_says(&g.page,"file:error:true:0") && g.page.npics==0,
          "frames pictures: a file's picture is refused a network page, and it hears an error");
    fpic_drop();

    /* A frame's img drawn to a canvas of its own, by its load. */
    fpic_page("<p id=out>-</p><iframe id=a srcdoc=\"" FPIC_TOLD "<canvas id=c width=9 height=9></canvas>"
                     "<script>var i=new Image();i.onload=function(){var g=document.getElementById('c').getContext('2d');"
                     "g.drawImage(i,5,3,1,1,0,0,1,1);say('drawn:'+[].slice.call(g.getImageData(0,0,1,1).data).join())};"
                     "i.src='" FPIC(20,10) "'</script>\"></iframe>");
    fpic_settle();
    a=frames_of(&g.page,"a");
    check(fpic_says(a,"drawn:5,3,64,255"),"frames pictures: a frame's Image is drawn on the frame's canvas");
    fpic_drop();

    /* MOVED. An img of the page's put in a frame's document while it loads
     * is the frame's from then on: its load is told once, with an event of
     * the frame's realm, and again when it goes back. */
    fpic_page("<p id=out>-</p><iframe id=a></iframe>");
    frames_turn();
    check(frames_js("window.w=document.getElementById('a').contentWindow;window.said=[];window.i=new Image();"
                    "i.onload=function(e){said.push((e instanceof w.Event?'frame ':'page ')+i.naturalWidth+' '+"
                    "(i.ownerDocument===document));document.getElementById('out').textContent=said.join()};"
                    "i.src='" FPIC(60,10) "';w.document.body.appendChild(i)"),
          "frames pictures: the page's img goes to the frame while it loads");
    fpic_settle();
    check(probe_text_is("out","frame 60 false"),"frames pictures: its load is the frame's, once");
    if (!probe_text_is("out","frame 60 false")) fprintf(stderr,"frames pictures: moved said %s\n",probe_text_of("out"));
    check(frames_js("document.body.appendChild(i)"),"frames pictures: and it goes back");
    fpic_settle();
    check(probe_text_is("out","frame 60 false,page 60 true"),"frames pictures: where it is loaded again, the page's");
    if (!probe_text_is("out","frame 60 false,page 60 true"))
        fprintf(stderr,"frames pictures: moved back said %s\n",probe_text_of("out"));
    /* There and back before the frame's picture comes: the page told it
     * once already and tells it again. */
    check(frames_js("w.document.body.appendChild(i);document.body.appendChild(i)"),
          "frames pictures: it goes there and comes back in one task");
    fpic_settle();
    check(probe_text_is("out","frame 60 false,page 60 true,page 60 true"),
          "frames pictures: and is told again where it was told before");
    fpic_drop();

    /* A decode asked for is refused when its img goes to another document,
     * the first time and the next. */
    fpic_page("<p id=out>-</p><iframe id=a></iframe><iframe id=b></iframe>");
    frames_turn();
    check(frames_js("window.said=[];window.i=new Image();i.src='" FPIC(70,10) "';"
                    "window.ask=function(n){i.decode().then(function(){said.push(n+' decoded')},"
                    "function(e){said.push(n+' '+e.name)}).then(function(){"
                    "document.getElementById('out').textContent=said.join()})};ask('one');"
                    "document.getElementById('a').contentDocument.body.appendChild(i);ask('two');"
                    "document.getElementById('b').contentDocument.body.appendChild(i);ask('three')"),
          "frames pictures: an img asked to decode is moved, and moved again");
    fpic_settle();
    check(probe_text_is("out","one EncodingError,two EncodingError,three decoded"),
          "frames pictures: each move refuses the decode asked for before it");
    if (!probe_text_is("out","one EncodingError,two EncodingError,three decoded"))
        fprintf(stderr,"frames pictures: decodes said %s\n",probe_text_of("out"));
    fpic_drop();

    /* A document no window shows loads nothing; its img does once it is
     * put in one a window shows. */
    fpic_page("<p id=out>-</p>");
    check(frames_js("window.said=[];window.d=document.implementation.createHTMLDocument('');window.i=d.createElement('img');"
                    "i.onload=function(){said.push('load');document.getElementById('out').textContent=said.join()};"
                    "i.onerror=function(){said.push('error');document.getElementById('out').textContent=said.join()};"
                    "i.src='" FPIC(80,10) "';d.body.appendChild(i);"
                    "document.getElementById('out').textContent=i.complete+' '+i.naturalWidth+' '+(i.currentSrc==='')"),
          "frames pictures: an img in a document a script made");
    fpic_settle();
    check(probe_text_is("out","true 0 true"),"frames pictures: it is asked for by nobody and hears nothing");
    check(frames_js("document.body.appendChild(i)"),"frames pictures: put in the page");
    fpic_settle();
    check(probe_text_is("out","load"),"frames pictures: it loads there");
    int32_t asked=g.page.npics;
    check(frames_js("d.body.appendChild(i);i.src='" FPIC(70,10) "'"),"frames pictures: and moved back it is given another");
    fpic_settle();
    check(probe_text_is("out","load") && g.page.npics==asked,"frames pictures: which nobody asks for");
    fpic_drop();

    /* A frame that goes, or is given another document, with its picture
     * out: its img hears nothing. */
    size_t held=0;
    for (int round=0;round<4;round++) {
        int how=round&1;
        fake_answer(NULL,"https://fixture.test/two.html",200,html_type,"<p id=x>two</p>");
        fpic_page("<p id=out>-</p><iframe id=a></iframe>");
        frames_turn();
        check(frames_js("window.f=document.getElementById('a');window.i=new f.contentWindow.Image();"
                        "i.onload=i.onerror=function(){document.getElementById('out').textContent='told'};"
                        "i.src='" FPIC(90,10) "';f.contentDocument.body.appendChild(i)"),
              "frames pictures: a frame's img asked for");
        for (int i=0;i<20 && nfpic_jobs==0;i++) { frames_scripts_settle(); frames_resources(); }
        check(nfpic_jobs==1,"frames pictures: its picture is out");
        check(frames_js(how ? "f.src='two.html'" : "f.remove()"),"frames pictures: the frame goes, or its document");
        fpic_settle();
        check(probe_text_is("out","-") && nfpic_jobs==0,
              how ? "frames pictures: an img of a document that was left hears nothing"
                  : "frames pictures: an img of a frame that went hears nothing");
        check(frames_js("document.getElementById('out').textContent=i.complete+' '+i.naturalWidth"),
              "frames pictures: the page asks the img");
        check(probe_text_is("out","true 0"),"frames pictures: it has no picture");
        fpic_drop();
        /* The second pair holds what the first left the program keeping. */
        check(round<2 || live==held,"frames pictures: the page's drop returns the heap");
        held=live;
    }

    /* THE RECORD: a frame's pictures by its number and origin, and the ones
     * that could not be read as the page's own are said, with the frame. */
    fake_answer(NULL,"https://b.test/f.html",200,html_type,"<img src='" FPIC(20,10) "'><img src='data:image/png,%89PNG-cut-short'>");
    fpic_page("<p id=out>-</p><iframe id=n></iframe><iframe id=a src=https://b.test/f.html></iframe>");
    fpic_settle();
    diag_observe(&g.page,"test");
    a=frames_of(&g.page,"a");
    char line[160];
    snprintf(line,sizeof(line),"frame %u pictures",a!=NULL ? (unsigned)a->frame_number : 0u);
    check(a!=NULL && a->frame_number==2 && frames_record_count(line)==1 && frames_record_count("frame 1 pictures")==0,
          "frames pictures: the record counts the pictures of the frame that has some");
    check(frames_record_count("2, 1 shown, 1 could not be read, 0 past the memory kept, 0 still coming, 0 not asked for, "
                              "in frame 2 of https://b.test")==1,
          "frames pictures: with the page's own counts, and whose they are");
    check(frames_record_count("FAILED picture-fetch: data:image/png,%89PNG-cut-short")==1 &&
          frames_record_count(", in frame 2 of https://b.test")==2,
          "frames pictures: and its unread picture is on the record with its frame");
    fpic_drop();

    /* A long data: picture's line keeps its reason, its length and its first
     * bytes' kind, in a frame of a long host's too. */
    static const char kFar[]="https://a-frame-whose-host-has-a-long-name.b.test/f.html";
    char body[512];
    snprintf(body,sizeof(body),"<img src='data:image/png;base64,iVBORw0KGgo%0189d'>",0);
    fake_answer(NULL,kFar,200,html_type,body);
    fpic_page("<iframe id=a src=https://a-frame-whose-host-has-a-long-name.b.test/f.html></iframe>");
    fpic_settle();
    diag_observe(&g.page,"test");
    /* (The status's name is this host's own stub.) */
    check(frames_record_count("FAILED picture-fetch: data:image/png;base64,iVBORw0KGgo000000000000000000000...(222 bytes): would not decode (fixture "
              "status: chunk order): 150 bytes, begins as png, in frame 1 of https://a-frame-whose-host-has-a-long-name.b.test")==1,
          "frames pictures: a long data: picture's record is not cut at a long frame's name");
    fpic_drop();
}
