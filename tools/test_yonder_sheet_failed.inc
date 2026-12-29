/* A SHEET THAT FAILED, ON THE PAGE'S RECORD (sheet_failed_note): one FAILED
 * sheet line for each linked, preloaded or imported sheet whose fetch or
 * parse came to nothing, its address without its query, and why. Every job
 * is run by the real worker over the fake wire. */

static void sheet_failed_settle(void) {
    for (int i=0;i<6;i++) {
        frames_scripts_settle();
        (void)frames_load_settle(NULL);
        while (style_worker_land("",true) || style_worker_land("",false)) { }
    }
}
/* A page a script puts `html` in, its sheets settled. */
static void sheet_failed_page_at(const char *url, const char *html) {
    char code[2048];
    frames_load_page("<!doctype html><p>-</p>",url,true);
    snprintf(code,sizeof(code),"document.body.insertAdjacentHTML('beforeend',`%s`)",html);
    check(frames_js(code),"sheet failed: the page asks");
    sheet_failed_settle();
}
static void sheet_failed_page(const char *html) { sheet_failed_page_at("https://fixture.test/page",html); }
/* The page's FAILED sheet lines are `line` alone, `times` over; or none. */
static void sheet_failed_said(const char *line, unsigned long times, const char *what) {
    int lines=frames_record_count("FAILED sheet: ");
    bool as=line==NULL ? lines==0 : lines==1 && frames_record_count(line)==1 && frames_record_times(line)==times;
    check(as,what);
    if (!as) {
        static char record[16384];
        yonder_diag_render(g.page.diag,record,sizeof(record));
        for (const char *at=strstr(record,"FAILED sheet");at!=NULL;at=strstr(at+1,"FAILED sheet"))
            fprintf(stderr,"  said %.*s\n",(int)strcspn(at,"\n"),at);
    }
}

static void sheet_failed_cases(void) {
    static const struct { const char *what, *url; int status; const char *type, *css, *why; } kWhys[]={
        {"an error the server answered","https://fixture.test/x.css",404,"Content-Type: text/css\r\n","p{}","HTTP 404"},
        {"a page and no sheet","https://fixture.test/x.css",200,"Content-Type: text/html\r\n","<p>","text/html, not CSS"},
        {"a reply with no type","https://fixture.test/x.css",200,"","p{}","no type, not CSS"},
        {"a server that is not there","https://fixture.test/x.css",0,NULL,NULL,"fake: no answer for GET https://fixture.test/x.css?key=1"},
        {"mixed content","http://a.test/x.css",200,"Content-Type: text/css\r\n","p{}","refused: mixed content"},
    };
    static const struct { const char *what, *html; bool events; } kWays[]={
        {"a link's","<link rel=stylesheet href='%s?key=1#part'>",false},
        {"an @import's","<style>@import url('%s?key=1');</style>",false},
        {"a preload's","<link rel=preload as=style href='%s?key=1'>",true},
        {"a preload's and its link's","<link rel=preload as=style href='%s?key=1'><link rel=stylesheet href='%s?key=1'>",false},
    };
    char html[1024], line[512], asked[256], what[256];
    for (size_t i=0;i<sizeof(kWhys)/sizeof(kWhys[0]);i++)
        for (size_t w=0;w<sizeof(kWays)/sizeof(kWays[0]);w++) {
            fake_fetch_reset();
            snprintf(asked,sizeof(asked),"%s?key=1",kWhys[i].url);
            if (kWhys[i].status!=0) fake_answer(NULL,asked,kWhys[i].status,kWhys[i].type,kWhys[i].css);
            snprintf(html,sizeof(html),kWays[w].html,kWhys[i].url,kWhys[i].url);
            sheet_failed_page(html);
            snprintf(line,sizeof(line),"FAILED sheet: %s: %s",kWhys[i].url,kWhys[i].why);
            snprintf(what,sizeof(what),"sheet failed: %s sheet, %s",kWays[w].what,kWhys[i].what);
            /* A preload that came is told `load`, whatever it is. */
            sheet_failed_said(kWays[w].events && kWhys[i].status!=0 && i<3 ? NULL : line,1,what);
            frames_load_drop();
        }
    fake_fetch_reset();
    static const struct { const char *what, *page, *html, *line; } kKinds[]={
        {"a data: sheet","https://fixture.test/page","<link rel=stylesheet href='data:text/css,p{}'>",
         "FAILED sheet: data:text/css,p{}: not an address yonder fetches a sheet from"},
        {"a blob: sheet that is gone","https://fixture.test/page","<link rel=stylesheet href='blob:https://fixture.test/gone'>",
         "FAILED sheet: blob:https://fixture.test/gone: no such blob"},
        {"a file that is not there","file:///doors/page.html","<link rel=stylesheet href='file:///doors/none.css'>",
         "FAILED sheet: file:///doors/none.css: no such file, or it could not be read"},
        /* The record says a refused file as FAILED file, and once. */
        {"a file the page may not read","https://fixture.test/page","<link rel=stylesheet href='file:///doors/none.css'>",NULL},
    };
    for (size_t i=0;i<sizeof(kKinds)/sizeof(kKinds[0]);i++) {
        sheet_failed_page_at(kKinds[i].page,kKinds[i].html);
        snprintf(what,sizeof(what),"sheet failed: %s",kKinds[i].what);
        sheet_failed_said(kKinds[i].line,1,what);
        if (kKinds[i].line==NULL) check(frames_record_count("FAILED file: ")==1,"sheet failed: a refused file has the file's own line");
        frames_load_drop();
    }
    /* No worker to send it to; and a rebuild, which asks again, adds to its
     * line's count and has the record written for the first alone. */
    fake_fetch_reset();
    frames_load_page("<!doctype html><p>-</p>","https://fixture.test/page",true);
    g.pool=NULL;
    check(frames_js("document.body.insertAdjacentHTML('beforeend','<link rel=stylesheet href=/x.css>')"),"sheet failed: a link and no worker");
    sheet_failed_settle();
    sheet_failed_said("FAILED sheet: https://fixture.test/x.css: no worker to fetch it",1,"sheet failed: no worker");
    check(g.page.record_owed,"sheet failed: a new line has the record written again");
    g.page.record_owed=false;
    check(frames_js("document.body.insertAdjacentHTML('beforeend','<style>p{color:red}</style>')"),"sheet failed: the sheets rebuilt");
    sheet_failed_settle();
    sheet_failed_said("FAILED sheet: https://fixture.test/x.css: no worker to fetch it",2,"sheet failed: asked again at a rebuild, on its one line");
    check(!g.page.record_owed,"sheet failed: a line the record has does not write it again");
    g.pool=(os64_work_pool_t *)&pool_fake;
    frames_load_drop();
    /* A frame's is on the page's record. */
    fake_fetch_reset();
    fake_answer(NULL,"https://fixture.test/f.css",404,"Content-Type: text/css\r\n","p{}");
    sheet_failed_page("<iframe srcdoc=\"<!doctype html><link rel=stylesheet href=/f.css>\"></iframe>");
    if (s_frames_switch) sheet_failed_said("FAILED sheet: https://fixture.test/f.css: HTTP 404",1,"sheet failed: a frame's");
    frames_load_drop();
    fake_fetch_reset();
}
