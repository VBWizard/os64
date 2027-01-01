/* WHO MAY READ A FILE OF THIS MACHINE, in yonder (way_file_refused, asked
 * where the pool's jobs open one, local_read.h, and by the doors that read
 * a file themselves). A page from the network, and whatever document it
 * makes, reads none by any door; a file: page and the frames that hold its
 * origin read them, and a data:, blob: or sandboxed document of its does
 * not. Values are Chrome 159's and Firefox's (the frames-f3 kit's
 * workerscope/filedoor/), but for a file: page's scripts asked for with
 * `crossorigin` (DEBTS.md). A picture, a module, an iframe and a followed
 * link are told in their own cases too. Included by
 * test_yonder_scripts_host.c, whose helpers it uses. */

/* A document that asks by three doors whose jobs a case lands by hand, and
 * of which a page is told nothing but that it failed: a script, a font, and
 * a worker's importScripts. `who` is in each address, so a job says whose
 * it is. No double quote, number sign or percent: it is a srcdoc's value,
 * a data: address and a template's text as it stands. */
#define DOOR_FONT(who) \
    "<style>@font-face{font-family:Door;src:url(file:///doors/" who "/f.ttf)}p{font-family:Door}</style><p id=x>-</p>" \
    "<script>var said='-';function say(w){said+=' '+w;document.getElementById('x').textContent=said}</script>"
#define DOOR_ASKS(who) DOOR_FONT(who) \
    "<script src=file:///doors/" who "/s.js onload=say('ran') onerror=say('refused')></script>" \
    "<script>try{new Worker(URL.createObjectURL(new Blob([`importScripts('file:///doors/" who "/i.js')`])))}" \
    "catch(e){say(e.name)}</script>"
#define DOOR_IN_FRAMES \
    "<iframe id=s srcdoc=\"" DOOR_ASKS("s") "\"></iframe>" \
    "<iframe id=d src=\"data:text/html," DOOR_ASKS("d") "\"></iframe>" \
    "<iframe id=x sandbox=allow-scripts srcdoc=\"" DOOR_ASKS("x") "\"></iframe>" \
    "<iframe id=o sandbox='allow-scripts allow-same-origin' srcdoc=\"" DOOR_ASKS("o") "\"></iframe>" \
    "<iframe id=n></iframe><iframe id=b></iframe>" \
    "<textarea id=nt>" DOOR_ASKS("n") "</textarea><textarea id=bt>" DOOR_ASKS("b") "</textarea>" \
    "<script>var v=function(i){return document.getElementById(i)};" \
    "v('b').src=URL.createObjectURL(new Blob([v('bt').value],{type:'text/html'}));" \
    "v('n').contentDocument.write(v('nt').value);v('n').contentDocument.close()</script>"

typedef struct {
    const char *who, *what;
    bool may;                       // it reads files
    bool works;                     // it starts a worker of its own blob: address (DEBTS.md: an opaque document does not)
} door_asker_t;

static bool door_tail(const char *url, const char *tail) {
    size_t n=strlen(url), t=strlen(tail);
    return n>=t && strcmp(url+n-t,tail)==0;
}
/* What the pool's reader answers the job that asked for `url` with `hooks`
 * and whether it opened anything to answer it. */
static bool door_reads(const way_hooks_t *hooks, const char *url) {
    uint8_t *bytes=NULL; size_t len=0; int before=slurps;
    yonder_local_t got=yonder_local_read(hooks,url,4096,&bytes,&len);
    os64_free(bytes);
    check((got==YONDER_LOCAL_REFUSED)==(slurps==before),"file door: a file refused is never opened, and one that is not is");
    return got!=YONDER_LOCAL_REFUSED;
}
/* The job out for the font, or below the script, whose address ends in
 * `tail`. */
static const yonder_webfont_job_t *door_font(const char *tail) {
    for (int i=0;i<nfont_jobs;i++) if (door_tail(font_jobs[i].job->url,tail)) return font_jobs[i].job;
    return NULL;
}
static const yonder_script_job_t *door_script(const char *tail) {
    for (int i=0;i<nscript_jobs;i++) if (door_tail(script_jobs[i].job->url,tail)) return script_jobs[i].job;
    return NULL;
}
/* The script of the worker `p`'s document started from its own blob:
 * address, landed as its bytes. */
static bool door_worker_land(const Page *p, const char *source) {
    char url[OS64_FETCH_URL_MAX];
    uint64_t serial=p!=NULL && page_host(p)!=NULL ? yonder_scripts_window_serial(page_host(p)) : 0;
    for (int i=0;i<nscript_jobs && serial!=0;i++) {
        const yonder_script_job_t *job=script_jobs[i].job;
        if (job->worker==0 || job->import || job->page!=serial) continue;
        snprintf(url,sizeof(url),"%s",job->url);
        return script_land(url,source);
    }
    return false;
}
/* Every sheet job run by the real worker, as the pool would. */
static void door_sheets(void) {
    while (nsheet_jobs>0) {
        os64_work_id_t id=sheet_jobs[0].id; void *job=sheet_jobs[0].job, *out=NULL;
        memmove(&sheet_jobs[0],&sheet_jobs[1],(size_t)--nsheet_jobs*sizeof(sheet_jobs[0]));
        (void)yonder_sheet_run(job,NULL,NULL,&out);
        reaped(id,job,out);
    }
}
static void door_begin(const char *html, const char *url) {
    frames_fonts_begin();
    pool_submit_hook=fpic_submit; pool_cancel_hook=fpic_cancel;
    frames_load_page(html,url,true);
    s_worker_reads_move=true;
    workers_begin();
    webfonts_feed(&g.page,&s_web,true);
}
/* The page left alone until nothing it asked for is out but its scripts and
 * its fonts, which a case lands. */
static void door_settle(void) {
    for (int round=0;round<6;round++) {
        fpic_settle();
        door_sheets();
        (void)frames_lay_all();
        posters_turn();
    }
}
static void door_end(void) {
    yonder_workers_leave_begin(s_workers);
    yonder_workers_free(s_workers); s_workers=NULL;
    check(link_threads_open()==0,"file door: the leave closes every worker's thread");
    s_worker_reads_move=false;
    while (nscript_jobs>0) yonder_script_release(script_jobs[--nscript_jobs].job,NULL);
    while (nrequest_jobs>0) yonder_fetch_release(request_jobs[--nrequest_jobs].job,NULL);
    webfonts_leave();
    fnav_trip_drop();
    frames_load_drop();
    while (nfpic_jobs>0) yonder_picture_release(fpic_take(0),NULL);
    while (nfont_jobs>0) yonder_webfont_release(font_jobs[--nfont_jobs].job,NULL);
    pool_submit_hook=NULL; pool_cancel_hook=NULL;
    frames_fonts_end();
}

/* Each document asks by the three doors; each job's own reader is asked
 * who may, and each is landed as its worker would answer it. */
static void door_askers(const char *html, const char *url, const door_asker_t *askers, size_t n) {
    char tail[64], what[200], line[200];
    door_begin(html,url);
    /* The page itself, which was parsed before the fake pool was there. */
    check(frames_js("var s=document.createElement('script');s.onload=function(){say('ran')};s.onerror=function(){say('refused')};"
                    "s.src='file:///doors/p/s.js';document.body.appendChild(s);"
                    "try{new Worker(URL.createObjectURL(new Blob([\"importScripts('file:///doors/p/i.js')\"])))}"
                    "catch(e){window.threw=e.name}"),"file door: the page asks");
    door_settle();
    for (size_t i=0;i<n;i++) {
        const door_asker_t *a=&askers[i];
        Page *p=os64_streq(a->who,"p") ? &g.page : frames_of(&g.page,a->who);
        snprintf(tail,sizeof(tail),"/doors/%s/s.js",a->who);
        const yonder_script_job_t *s=door_script(tail);
        snprintf(what,sizeof(what),"file door: %s asks for a script, and %s",a->what,a->may ? "reads it" : "is refused it");
        check(p!=NULL && s!=NULL && door_reads(&s->hooks,s->url)==a->may,what);
        (void)script_land(tail,a->may ? "say('source')" : NULL);
        door_settle();
        snprintf(what,sizeof(what),"file door: %s hears of its script what came",a->what);
        const char *said=p!=NULL ? frames_text_in(p,"x") : "";
        bool told=strncmp(said,a->may ? "- source ran" : "- refused",a->may ? 12 : 9)==0;
        check(told,what);
        if (!told) fprintf(stderr,"  said %s\n",said);

        snprintf(tail,sizeof(tail),"/doors/%s/f.ttf",a->who);
        const yonder_webfont_job_t *f=door_font(tail);
        snprintf(what,sizeof(what),"file door: %s asks for a font, and %s",a->what,a->may ? "reads it" : "is refused it");
        check(f!=NULL && door_reads(&f->hooks,f->url)==a->may,what);
        if (f!=NULL) (void)frames_font_land(f->table,tail,a->may ? "A" : NULL,YONDER_LOCAL_REFUSED_WHY);

        char import[96];
        snprintf(import,sizeof(import),"importScripts('file:///doors/%s/i.js')",a->who);
        snprintf(what,sizeof(what),"file door: %s starts a worker, if its origin is one",a->what);
        check(door_worker_land(p,import)==a->works,what);
        snprintf(tail,sizeof(tail),"/doors/%s/i.js",a->who);
        for (int spin=0;a->works && spin<20000 && door_script(tail)==NULL;spin++) {
            windows_turn(); workers_turn(); link_nap();
        }
        const yonder_script_job_t *w=door_script(tail);
        snprintf(what,sizeof(what),"file door: %s's worker imports a script, and is refused it",a->what);
        check(a->works ? w!=NULL && w->import && w->hooks.metadata.from_worker && !door_reads(&w->hooks,w->url) : w==NULL,what);
        if (w!=NULL) (void)script_land(tail,NULL);
    }
    door_settle();
    const char *record=request_record_text();
    for (size_t i=0;i<n;i++) {
        const door_asker_t *a=&askers[i];
        snprintf(line,sizeof(line),"FAILED file: a script: " YONDER_LOCAL_REFUSED_WHY ": file:///doors/%s/s.js",a->who);
        snprintf(what,sizeof(what),"file door: the record says why %s's script did not come, if it was refused",a->what);
        check((strstr(record,line)!=NULL)==!a->may,what);
        /* The page's fonts have a line for whatever fails them. */
        snprintf(line,sizeof(line),os64_streq(a->who,"p") ? "FAILED font-fetch: file:///doors/%s/f.ttf: " YONDER_LOCAL_REFUSED_WHY :
                 "FAILED file: a frame's font: " YONDER_LOCAL_REFUSED_WHY ": file:///doors/%s/f.ttf",a->who);
        check((strstr(record,line)!=NULL)==!a->may,"file door: and its font");
        snprintf(line,sizeof(line),"FAILED file: a worker's imported script: " YONDER_LOCAL_REFUSED_WHY ": file:///doors/%s/i.js",
                 a->who);
        check((strstr(record,line)!=NULL)==a->works,"file door: and its worker's import");
    }
    door_end();
}

/* The other ways a page can name a file, each asked by a page from the
 * network beside the file: page the same markup reads one for (or,
 * `never`, that reads none either, as in Chrome). */
typedef struct {
    const char *what, *html, *script;   // put in the page once it is there: its markup, then its script
    const char *said;                   // on the network page's record
    bool never;
} door_shut_t;
/* An element's own picture is refused as its source is chosen, and no job
 * is made; a picture of a style's, or a poster, by the job that would read
 * it. The record says which. */
#define DOOR_SOURCE "FAILED picture: file:///doors/p.svg: a file, which this document may not show"
#define DOOR_CANDIDATE "FAILED picture: : the address was refused"
#define DOOR_JOB "FAILED picture-fetch: file:///doors/p.svg: " YONDER_LOCAL_REFUSED_WHY
static const door_shut_t kDoorsShut[]={
    {"a picture","<img src=file:///doors/p.svg>",NULL,DOOR_SOURCE,false},
    {"a background picture","<p style=\"background-image:url(file:///doors/p.svg)\">-</p>",NULL,DOOR_JOB,false},
    {"a picture's srcset","<img srcset='file:///doors/p.svg 1x'>",NULL,DOOR_CANDIDATE,false},
    {"a <picture>'s source","<picture><source srcset=file:///doors/p.svg><img></picture>",NULL,DOOR_CANDIDATE,false},
    {"a background attribute","<table background=file:///doors/p.svg><tr><td>-</table>",NULL,DOOR_JOB,false},
    {"an image button's picture","<input type=image src=file:///doors/p.svg>",NULL,DOOR_SOURCE,false},
    {"a mask","<p style=\"mask-image:url(file:///doors/p.svg)\">-</p>",NULL,DOOR_JOB,false},
    {"a video's poster","<video poster=file:///doors/p.svg width=90 height=60></video>",NULL,DOOR_JOB,false},
    {"an SVG's use","<svg width=60 height=60><use href='file:///doors/p.svg#a'/></svg>",NULL,NULL,true},
    {"an SVG's image","<svg width=60 height=60><image href='file:///doors/p.svg' width=60 height=60 /></svg>",NULL,NULL,true},
    {"a style sheet","<link rel=stylesheet href=file:///doors/c.css>",NULL,"a style sheet: " YONDER_LOCAL_REFUSED_WHY ": file:///doors/c.css",false},
    {"an @import","<style>@import url(file:///doors/c.css);</style>",NULL,"a style sheet: " YONDER_LOCAL_REFUSED_WHY ": file:///doors/c.css",false},
    {"a preloaded sheet","<link rel=preload as=style href=file:///doors/c.css>",NULL,
     "a preloaded style sheet: " YONDER_LOCAL_REFUSED_WHY ": file:///doors/c.css",false},
    {"an iframe","<iframe src=file:///doors/h.html></iframe>",NULL,"local-file-refused",false},
    {"an iframe that is a picture","<iframe src=file:///doors/p.svg></iframe>",NULL,"local-file-refused",false},
    {"a frame's location","<iframe id=f></iframe>","document.getElementById('f').contentWindow.location='file:///doors/h.html'",
     "local-file-refused",false},
    {"a srcdoc frame's own location","<iframe srcdoc=\"<script>location='file:///doors/h.html'</script>\"></iframe>",NULL,
     "local-file-refused",false},
    {"a data: frame's own location","<iframe src=\"data:text/html,<script>location='file:///doors/h.html'</script>\"></iframe>",
     NULL,"local-file-refused",true},
    {"a fetch","","fetch('file:///doors/t.txt').catch(function(){})","file:///doors/t.txt",true},
    {"an XMLHttpRequest","","var x=new XMLHttpRequest;x.open('GET','file:///doors/t.txt');x.send()","file:///doors/t.txt",true},
    {"a module","","var s=document.createElement('script');s.type='module';s.src='file:///doors/m.js';document.body.appendChild(s)",
     NULL,true},
    {"a worker's own script","","try{new Worker('file:///doors/m.js')}catch(e){}",NULL,true},
    {"a beacon","","try{navigator.sendBeacon('file:///doors/t.txt','x')}catch(e){}",NULL,true},
    {"a download link","<a id=a download href=file:///doors/t.txt>a</a>","document.getElementById('a').click()",NULL,false},
};
/* `markup` put at the end of the page on screen, then `script` run in it. */
static bool door_put(const char *markup, const char *script) {
    char code[1024];
    snprintf(code,sizeof(code),"document.body.insertAdjacentHTML('beforeend',`%s`);%s",markup,script!=NULL ? script : "");
    return frames_js(code);
}
static void door_shut(void) {
    char what[200];
    fake_put("/doors/p.svg",picture_svg_source,strlen(picture_svg_source));
    fake_put("/doors/c.css","p{width:300px}",14);
    fake_put("/doors/h.html","<p id=x>h</p>",13);
    fake_put("/doors/t.txt","text",4);
    fake_put("/doors/m.js","1",1);
    for (size_t i=0;i<sizeof(kDoorsShut)/sizeof(kDoorsShut[0]);i++) {
        const door_shut_t *d=&kDoorsShut[i];
        for (int file=0;file<2;file++) {
            int before=slurps;
            door_begin("<p>-</p>",file ? "file:///home/page.html" : "https://fixture.test/page");
            check(door_put(d->html,d->script),"file door: the page asks");
            door_settle();
            while (nrequest_jobs>0 && request_land("")) door_settle();
            bool read=slurps!=before, want=file && !d->never;
            snprintf(what,sizeof(what),"file door: %s of a file, asked for by %s, is %s",d->what,
                     file ? "a file: page" : "a page from the network",want ? "read" : "not read");
            check(read==want,what);
            if (!file && d->said!=NULL) {
                const char *record=request_record_text();
                snprintf(what,sizeof(what),"file door: and the record of the page refused %s says so",d->what);
                check(strstr(record,d->said)!=NULL,what);
                if (strstr(record,d->said)==NULL) fprintf(stderr,"%s\n",record);
            }
            door_end();
        }
    }
    /* A sound opens a player only for the page that may read it. */
    for (int file=0;file<2;file++) {
        fake_media_on=true; fake_media_opens=0;
        door_begin("<p>-</p>",file ? "file:///home/page.html" : "https://fixture.test/page");
        check(door_put("<audio preload=auto src=file:///doors/a.wav></audio>","document.querySelector('audio').load()"),
              "file door: the page asks for a sound");
        for (int i=0;i<6;i++) { now_ms+=300; script_turn(); players_ask_run(); media_turn(); }
        door_settle();
        check((fake_media_opens>0)==(file!=0),file ? "file door: a file: page's sound of a file is opened"
                                                   : "file door: a network page's sound of a file is not opened");
        if (!file) check(strstr(request_record_text(),YONDER_LOCAL_REFUSED_WHY)!=NULL,"file door: and its record says why");
        door_end();
        fake_media_on=false;
    }
}

/* A worker's own fetch of a file, the worker being one either page may
 * start (a data: address's). */
static void door_worker_fetches(void) {
    char what[160];
    for (int file=0;file<2;file++) {
        const char *who=file ? "a file: page" : "a page from the network";
        door_begin("<p id=x>-</p>",file ? "file:///home/page.html" : "https://fixture.test/page");
        int before=slurps;
        check(door_put("","window.w=new Worker('data:text/javascript,1');"
                       "w.onmessage=function(e){document.getElementById('x').textContent=e.data}"),"file door: the page starts a worker");
        snprintf(what,sizeof(what),"file door: %s's worker is given its script",who);
        check(script_land("data:text/javascript,1","fetch('file:///doors/t.txt').then(function(){postMessage('read')},"
                          "function(){postMessage('refused')})"),what);
        const char *said="";
        for (int spin=0;spin<20000 && strcmp(said=frames_text_in(&g.page,"x"),"-")==0;spin++) {
            (void)request_land("/t.txt"); windows_turn(); workers_turn(); (void)script_turn(); link_nap();
        }
        snprintf(what,sizeof(what),"file door: %s's worker fetches a file, and is refused it",who);
        check(strcmp(said,"refused")==0 && slurps==before,what);
        door_end();
    }
}

/* A sheet job for a file its asker may not read. The page refuses one
 * before it makes a job, so this is the worker's own refusal. */
static void door_sheet_job(void) {
    static const char *const pages[]={"https://a.test/page","file:///home/page.html"};
    fake_put("/doors/c.css","p{width:300px}",14);
    for (size_t i=0;i<2;i++) {
        yonder_sheet_job_t *j=os64_calloc(1,sizeof(*j));
        os64_strcopy(j->url,sizeof(j->url),"file:///doors/c.css");
        way_origin_of(pages[i],1,&j->hooks.metadata.origin);
        int before=slurps;
        void *out=NULL;
        (void)yonder_sheet_run(j,NULL,NULL,&out);
        const yonder_sheet_t *s=out;
        if (i==0)
            check(s!=NULL && !s->ok && os64_streq(s->why,YONDER_LOCAL_REFUSED_WHY) && slurps==before,
                  "file door: a network page's sheet job for a file fails, and says it was refused");
        else
            check(s!=NULL && s->ok && slurps==before+1,"file door: and a file: page's reads it");
        yonder_sheet_release(j,out);
    }
}

/* A network address that answers with a file's: the job that followed it
 * opens nothing, whoever asked. */
static void door_redirected(void) {
    static const char *const pages[]={"https://a.test/page","file:///home/page.html"};
    for (size_t i=0;i<2;i++) {
        fake_fetch_reset();
        fake_answer(NULL,"https://a.test/r.css",302,"Location: file:///doors/c.css\r\n",NULL);
        yonder_sheet_job_t *j=os64_calloc(1,sizeof(*j));
        os64_strcopy(j->url,sizeof(j->url),"https://a.test/r.css");
        way_origin_of(pages[i],1,&j->request.origin);
        way_origin_of(pages[i],1,&j->hooks.metadata.origin);
        j->request.mode=WAY_MODE_NO_CORS; j->request.credentials=WAY_CREDENTIALS_INCLUDE;
        os64_strcopy(j->request.method,sizeof(j->request.method),"GET");
        os64_strcopy(j->hooks.referrer,sizeof(j->hooks.referrer),pages[i]);
        int before=slurps;
        void *out=NULL;
        (void)yonder_sheet_run(j,NULL,NULL,&out);
        check(out==NULL || !((yonder_sheet_t *)out)->ok,"file door: a sheet redirected to a file is no sheet");
        check(slurps==before,"file door: and no file was opened");
        yonder_sheet_release(j,out);
    }
    fake_fetch_reset();
}

/* The page on screen sent to a file by its own script, a link and a form.
 * libpage sends no form to a file: address, whoever's it is (DEBTS.md). */
static void door_navigations(void) {
    static const struct { const char *what, *html, *script; bool goes; } kGo[]={
        {"its location","","location='file:///doors/h.html'",true},
        {"a link","<a id=a href=file:///doors/h.html>a</a>","document.getElementById('a').click()",true},
        {"a link to a picture","<a id=a href=file:///doors/p.svg>a</a>","document.getElementById('a').click()",true},
        {"a form","<form id=a action=file:///doors/h.html></form>","document.getElementById('a').submit()",false},
        {"its refresh",NULL,NULL,true},
    };
    char what[160];
    for (size_t i=0;i<sizeof(kGo)/sizeof(kGo[0]);i++)
        for (int file=0;file<2;file++) {
            int before=slurps;
            bool goes=file!=0 && kGo[i].goes;
            door_begin(kGo[i].html!=NULL ? "<p>-</p>" : "<meta http-equiv=refresh content='0;url=file:///doors/h.html'><p>-</p>",
                       file ? "file:///home/page.html" : "https://fixture.test/page");
            if (kGo[i].html!=NULL) check(door_put(kGo[i].html,kGo[i].script),"file door: the page goes");
            else refresh_if_declared();
            for (int k=0;k<8;k++) door_settle();
            bool went=pool_work.job!=NULL || slurps!=before || strstr(g.page.way.url,"/doors/")!=NULL;
            snprintf(what,sizeof(what),"file door: %s takes %s to a file: %s",kGo[i].what,
                     file ? "a file: page" : "a page from the network",goes ? "it goes" : "it stays");
            check(went==goes,what);
            door_end();
        }
}

/* A frame that a file: page gave a document which may not read a file, sent
 * to one by its own script, its own link or its reload: the document it
 * shows stays (Chrome 159: the kit's workerscope/filedoor/nav). */
static void door_stays(void) {
    static const struct { const char *what, *script; } kStays[]={
        {"its reload","location.reload()"},
        {"its own location","location='file:///doors/h.html'"},
        {"its own link","var a=document.createElement('a');a.href='file:///doors/h.html';document.body.appendChild(a);a.click()"},
    };
    char kid[400], what[160];
    for (size_t i=0;i<sizeof(kStays)/sizeof(kStays[0]);i++) {
        int n=snprintf(kid,sizeof(kid),"<p id=x>-</p><script>document.getElementById('x').textContent='mine';%s</script>",
                       kStays[i].script);
        fake_put("/doors/z.html",kid,(size_t)n);
        int before=slurps;
        door_begin("<p>-</p>","file:///home/page.html");
        check(door_put("<iframe id=z sandbox=allow-scripts src=file:///doors/z.html></iframe>",NULL),"file door: the page asks");
        for (int k=0;k<4;k++) door_settle();
        Page *z=frames_of(&g.page,"z");
        snprintf(what,sizeof(what),"file door: a sandboxed frame of a file asks for one by %s, and keeps its document",kStays[i].what);
        check(z!=NULL && strcmp(frames_text_in(z,"x"),"mine")==0 && slurps==before+1,what);
        check(strstr(request_record_text(),"not navigated: local-file-refused: file:///doors/")!=NULL,
              "file door: and the record says so");
        door_end();
    }
}

/* Another window's navigation of this one to a file: who asked is told by
 * its address, a file's origin crossing between windows as "null". */
static void door_windows(void) {
    static const struct { const char *what, *from, *initiator; bool goes; } kAsks[]={
        {"a file: page","file:///home/page.html","null",true},
        {"a page that names no address","","null",false},
        {"a data: page","data:text/html,x","null",false},
        {"a page from the network","https://a.test/page","https://a.test",false},
        {"a sandboxed page from the network","https://a.test/page","null",false},
    };
    static const char kTo[]="file:///doors/h.html";
    char what[160];
    for (size_t i=0;i<sizeof(kAsks)/sizeof(kAsks[0]);i++) {
        door_begin("<p>-</p>","https://fixture.test/page");
        int before=slurps;
        owl_navigate_t n={.address={(const uint8_t *)kTo,sizeof(kTo)-1},
                          .from={(const uint8_t *)kAsks[i].from,(uint32_t)strlen(kAsks[i].from)},
                          .initiator={(const uint8_t *)kAsks[i].initiator,(uint32_t)strlen(kAsks[i].initiator)}};
        windows_navigate(NULL,LINKS_NO_TOKEN,NULL,&n);
        for (int k=0;k<8;k++) door_settle();
        bool went=pool_work.job!=NULL || slurps!=before || door_tail(g.page.way.url,"/h.html");
        snprintf(what,sizeof(what),"file door: %s sends another window to a file: %s",kAsks[i].what,
                 kAsks[i].goes ? "it goes" : "it stays");
        check(went==kAsks[i].goes,what);
        door_end();
    }
}

/* A job that names nobody as its asker is on its page's record, whatever it
 * asks for, a file or not; one that names somebody is not, nor one that is
 * nobody's on purpose. (Every case's jobs are asked the same as they reach
 * the fake pool, os64_work_submit.) */
static void door_unnamed(void) {
    static union {
        uint32_t kind;
        yonder_picture_job_t picture; yonder_sheet_job_t sheet; yonder_script_job_t script; yonder_webfont_job_t font;
        yonder_fetch_job_t fetch; yonder_download_job_t download; yonder_trip_t trip; yonder_bytecode_job_t bytecode;
    } j;
    static const struct { uint32_t kind; const char *what; char *url; way_origin_t *asker; way_metadata_t *browsers; } kJobs[]={
        {YONDER_JOB_PICTURE,"a picture",j.picture.url,&j.picture.hooks.metadata.origin,NULL},
        {YONDER_JOB_SHEET,"a style sheet",j.sheet.url,&j.sheet.hooks.metadata.origin,NULL},
        {YONDER_JOB_SCRIPT,"a script",j.script.url,&j.script.hooks.metadata.origin,NULL},
        {YONDER_JOB_FONT,"a font",j.font.url,&j.font.hooks.metadata.origin,NULL},
        {YONDER_JOB_FETCH,"a script's request",NULL,&j.fetch.request.origin,NULL},
        {YONDER_JOB_DOWNLOAD,"a download",j.download.url,&j.download.hooks.metadata.origin,&j.download.hooks.metadata},
        {YONDER_JOB_TRIP,"a page",j.trip.url,&j.trip.metadata.origin,&j.trip.metadata},
        {YONDER_JOB_FRAME,"a frame's page",j.trip.url,&j.trip.metadata.origin,&j.trip.metadata},
        {99,"a job of no known kind",NULL,NULL,NULL},
        {YONDER_JOB_BYTECODE,NULL,j.bytecode.url,NULL,NULL},
    };
    char what[160], line[200], url[64];
    for (size_t i=0;i<sizeof(kJobs)/sizeof(kJobs[0]);i++)
        for (int named=0;named<3;named++) {     // by nobody, by a page, by the browser itself
            if ((named==1 && kJobs[i].asker==NULL) || (named==2 && kJobs[i].browsers==NULL)) continue;
            door_begin("<p>-</p>","https://fixture.test/page");
            memset(&j,0,sizeof(j));
            j.kind=kJobs[i].kind;
            snprintf(url,sizeof(url),"%s",kJobs[i].kind!=99 ? "https://a.test/thing" : "");
            if (kJobs[i].url!=NULL) strcpy(kJobs[i].url,url);
            else if (kJobs[i].kind==YONDER_JOB_FETCH) j.fetch.url=url;
            if (named==1) way_origin_of("https://fixture.test/page",0,kJobs[i].asker);
            if (named==2) way_metadata_navigation(kJobs[i].browsers,WAY_BY_BROWSER,NULL);
            job_asker_check(&j,g.page.diag);
            snprintf(line,sizeof(line),"FAILED asker: %s was asked for by no named document, a fault of yonder's: %s",
                     kJobs[i].what!=NULL ? kJobs[i].what : "",url);
            bool said=strstr(request_record_text(),kJobs[i].what!=NULL ? line : "FAILED asker")!=NULL;
            snprintf(what,sizeof(what),"file door: %s asked for by %s is %s the record",
                     kJobs[i].what!=NULL ? kJobs[i].what : "a compiled form",
                     named==0 ? "nobody" : named==1 ? "a page" : "the browser",
                     named==0 && kJobs[i].what!=NULL ? "on" : "not on");
            check(said==(named==0 && kJobs[i].what!=NULL),what);
            door_end();
        }
}

static void file_door_cases(void) {
    if (!s_frames_switch) return;
    static const door_asker_t kWeb[]={
        {"p","a page from the network",false,true},
        {"s","its srcdoc frame",false,true},
        {"n","its about:blank frame",false,true},
        {"o","its sandboxed frame that keeps its origin",false,true},
        {"b","its blob: frame",false,true},
        {"d","its data: frame",false,false},
        {"x","its sandboxed frame",false,false},
    };
    static const door_asker_t kFile[]={
        {"p","a file: page",true,false},
        {"s","a file: page's srcdoc frame",true,false},
        {"n","a file: page's about:blank frame",true,false},
        {"o","a file: page's sandboxed frame that keeps its origin",true,false},
        {"f","a file: page's frame of a file",true,false},
        {"b","a file: page's blob: frame",false,false},
        {"d","a file: page's data: frame",false,false},
        {"x","a file: page's sandboxed frame",false,false},
        {"y","a file: page's sandboxed frame of a file",false,false},
    };
    static const char kF[]=DOOR_ASKS("f"), kY[]=DOOR_ASKS("y");
    fake_reset();
    fake_put("/home/f.html",kF,sizeof(kF)-1);
    fake_put("/home/y.html",kY,sizeof(kY)-1);
    door_askers(DOOR_IN_FRAMES DOOR_FONT("p"),"https://fixture.test/page",kWeb,sizeof(kWeb)/sizeof(kWeb[0]));
    door_askers(DOOR_IN_FRAMES "<iframe id=f src=f.html></iframe><iframe id=y sandbox=allow-scripts src=y.html></iframe>"
                DOOR_FONT("p"),"file:///home/page.html",kFile,sizeof(kFile)/sizeof(kFile[0]));
    door_shut();
    door_worker_fetches();
    door_sheet_job();
    door_redirected();
    door_navigations();
    door_stays();
    door_windows();
    door_unnamed();
    fake_reset();
}
