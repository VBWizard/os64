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
static void sheet_failed_lines(const char *line, unsigned long times, const char *what) {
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

/* A request the page gave up is no failure of a sheet: `give_up` is what the
 * page does while the job `out` is at a worker, and the older answer comes
 * before any rebuild. `css` NULL is a server that is not there. */
static void sheet_failed_given_up(void) {
#define PRE "<link id=pre rel=preload as=style href=/x.css>"
#define USE "<link id=use rel=stylesheet href=/x.css>"
#define PRE_LINE "FAILED sheet: https://fixture.test/x.css: fake: no answer"
    static const struct { const char *what, *html, *id, *name, *value; bool parse_out; int status; const char *line; } kGone[]={
        {"a link changed, its preload out",PRE USE,"use","href","/y.css",false,200,NULL},
        {"a link changed, its preload out, an error",PRE USE,"use","href","/y.css",false,404,NULL},
        {"a link changed, its preload out and nothing there: the preload's",PRE USE,"use","href","/y.css",false,0,PRE_LINE},
        {"a link changed, its preload in",PRE USE,"use","href","/y.css",true,200,NULL},
        {"a link changed, its preload in, an error",PRE USE,"use","href","/y.css",true,404,NULL},
        {"a link that stops naming a sheet, its preload in",PRE USE,"use","rel","x",true,404,NULL},
        {"a preload changed, nothing there",PRE,"pre","href","/y.css",false,0,NULL},
        {"a preload made a sheet's link, nothing there: the sheet's",PRE,"pre","rel","stylesheet",false,0,PRE_LINE},
        {"nothing given up, an error: the sheet's",PRE USE,"use","title","t",true,404,"FAILED sheet: https://fixture.test/x.css: HTTP 404"},
    };
    char code[512], what[256];
    for (size_t i=0;i<sizeof(kGone)/sizeof(kGone[0]);i++) {
        fake_fetch_reset();
        if (kGone[i].status!=0) fake_answer(NULL,"https://fixture.test/x.css",kGone[i].status,"Content-Type: text/css\r\n","p{}");
        fake_answer(NULL,"https://fixture.test/y.css",200,"Content-Type: text/css\r\n","p{}");
        frames_load_page("<!doctype html><p>-</p>","https://fixture.test/page",true);
        snprintf(code,sizeof(code),"document.body.insertAdjacentHTML('beforeend',`%s`)",kGone[i].html);
        snprintf(what,sizeof(what),"sheet given up: %s",kGone[i].what);
        check(frames_js(code) && nsheet_jobs==1,what);
        if (kGone[i].parse_out) check(style_worker_land("/x.css",true) && nsheet_jobs==1,what);
        check(os64_html_set_attr(g.page.way.doc,probe_id(kGone[i].id),kGone[i].name,kGone[i].value,strlen(kGone[i].value))==OS64_HTML_OK,what);
        check(style_worker_land("/x.css",!kGone[i].parse_out),what);
        sheet_failed_settle();
        sheet_failed_lines(kGone[i].line,1,what);
        frames_load_drop();
    }
#undef PRE
#undef USE
#undef PRE_LINE
    /* A link disabled and enabled is asked for again: the older request's
     * error is no line, nor is the one of its @import. The script has run
     * and its page's next table is not made. */
    for (int import=0;import<2;import++) {
        fake_fetch_reset();
        fake_answer(NULL,"https://fixture.test/top.css",200,"Content-Type: text/css\r\n","@import url(/x.css);p{}");
        fake_answer(NULL,"https://fixture.test/x.css",404,"Content-Type: text/css\r\n","p{}");
        frames_load_page("<!doctype html><p>-</p>","https://fixture.test/page",true);
        check(frames_js(import ? "document.body.insertAdjacentHTML('beforeend','<link id=use rel=stylesheet href=/top.css>')"
                               : "document.body.insertAdjacentHTML('beforeend','<link id=use rel=stylesheet href=/x.css>')") &&
              (!import || style_worker_land("/top.css",false)) && nsheet_jobs==1,"sheet given up: a link's or its @import's request is out");
        /* The script's task alone, without the rebuild its turn ends with. */
        check(yonder_scripts_address(g.page.scripts,"javascript:void(function(){var l=document.getElementById('use');"
                                     "l.disabled=true;l.disabled=false}())",NULL),"sheet given up: the script is queued");
        for (int n=0;n<4 && !link_asked_again(&g.page,g.page.sheets[0]);n++) {
            PassClock pass={0};
            const char *ran="";
            os64_js_outcome_t out={0};
            (void)realms_task(&g.page,g.page.scripts,true,true,&pass,&ran,&out);
        }
        check(g.page.nsheets==1+import && link_asked_again(&g.page,g.page.sheets[0]) && g.page.sheets[import]->waiting,
              "sheet given up: disabled and enabled, and no table made since");
        check(style_worker_land("/x.css",false),"sheet given up: the older request answers");
        sheet_failed_lines(NULL,0,import ? "sheet given up: an @import of a link asked for again" : "sheet given up: a link asked for again");
        sheet_failed_settle();
        sheet_failed_lines("FAILED sheet: https://fixture.test/x.css: HTTP 404",1,"sheet given up: the newer request's error is said");
        frames_load_drop();
    }
    fake_fetch_reset();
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
    sheet_failed_given_up();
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
            sheet_failed_lines(kWays[w].events && kWhys[i].status!=0 && i<3 ? NULL : line,1,what);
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
        sheet_failed_lines(kKinds[i].line,1,what);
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
    sheet_failed_lines("FAILED sheet: https://fixture.test/x.css: no worker to fetch it",1,"sheet failed: no worker");
    check(g.page.record_owed,"sheet failed: a new line has the record written again");
    g.page.record_owed=false;
    check(frames_js("document.body.insertAdjacentHTML('beforeend','<style>p{color:red}</style>')"),"sheet failed: the sheets rebuilt");
    sheet_failed_settle();
    sheet_failed_lines("FAILED sheet: https://fixture.test/x.css: no worker to fetch it",2,"sheet failed: asked again at a rebuild, on its one line");
    check(!g.page.record_owed,"sheet failed: a line the record has does not write it again");
    g.pool=(os64_work_pool_t *)&pool_fake;
    frames_load_drop();
    /* A frame's is on the page's record. */
    fake_fetch_reset();
    fake_answer(NULL,"https://fixture.test/f.css",404,"Content-Type: text/css\r\n","p{}");
    sheet_failed_page("<iframe srcdoc=\"<!doctype html><link rel=stylesheet href=/f.css>\"></iframe>");
    if (s_frames_switch) sheet_failed_lines("FAILED sheet: https://fixture.test/f.css: HTTP 404",1,"sheet failed: a frame's");
    frames_load_drop();
    fake_fetch_reset();
}
