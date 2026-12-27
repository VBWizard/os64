/* A FILE AIMED AT A FRAME (IFRAME.md § A file aimed at a frame; yonder.c
 * frame_file): it is offered to save by the page's own question, the frame
 * keeps its document, its iframe hears no load, and the page's load goes
 * on. Each row is what Chrome 159 does (the frames-f3 kit's
 * chrome_door_*.txt), but where one says otherwise. The trips run for real
 * against the fake libfetch, so the file is libway's to recognise. */

#define FF_ZIP "Content-Type: application/zip\r\nContent-Disposition: attachment; filename=\"named.zip\"\r\n"
#define FF_PLAIN_ZIP "Content-Type: application/zip\r\n"

static int ff_dirs;
static void ff_forget(void) {
    os64_free(s_ask.url);
    os64_free(s_ask.referrer);
    os64_dom_blob_release(s_ask.blob);
    s_ask.url=s_ask.referrer=NULL;
    s_ask.blob=NULL;
}
static bool ff_asks(const char *url, const char *name) {
    return s_ask.url!=NULL && os64_streq(s_ask.url,url) && os64_streq(s_ask.name,name);
}
static void ff_check(bool ok, const char *name) {
    if (!ok) {
        static char record[65536];
        record[0]='\0';
        Page *root=g.page.diag!=NULL ? &g.page : load_root();
        if (root!=NULL && root->diag!=NULL) yonder_diag_render(root->diag,record,sizeof(record));
        fprintf(stderr,"%s: asks [%s] as [%s] from [%s], status [%s]\n%s\n",name,s_ask.url ? s_ask.url : "nothing",
                s_ask.url ? s_ask.name : "",s_ask.referrer ? s_ask.referrer : "",g.status_rest,record);
    }
    check(ok,name);
}
static void ff_settle(void) {
    frames_scripts_settle();
    now_ms+=60;
    frames_scripts_settle();
}
/* Frame `a` of nc_frame_page's page still shows its document, its timers
 * running, and its iframe has heard its first load alone. */
static bool ff_kept(void) {
    Page *a=frames_of(&g.page,"a");
    bool ok=frames_js("window.k0=document.getElementById('a').contentWindow.kt");
    ff_settle();
    a=frames_of(&g.page,"a");
    return ok && a!=NULL && a->load==NULL && os64_streq(frames_text_in(a,"x"),"kid") &&
           nc_out("[loads,document.getElementById('a').contentWindow.location.pathname,"
                  "document.getElementById('a').contentWindow.kt>k0].join()","1,/kid.html,true");
}

/* The ways a page or its frame asks, nobody pressing: each offers the file,
 * asked for as the frame's own request was. */
static void ff_doors(void) {
    static const struct { const char *how, *code, *referrer; } rows[]={
        {"the frame's location, set by the page","document.getElementById('a').contentWindow.location.href='/f.zip'",
         "https://fixture.test/page"},
        {"its src set","document.getElementById('a').src='/f.zip'","https://fixture.test/page"},
        {"the frame's own script","document.getElementById('a').contentWindow.eval(\"setTimeout(function(){location.href='/f.zip'},0)\")",
         "https://fixture.test/kid.html"},
        {"a link of the page's aimed at it","var l=document.createElement('a');l.href='/f.zip';l.target='a';"
         "document.getElementById('a').contentWindow.name='a';document.body.appendChild(l);l.click()","https://fixture.test/page"},
        {"a form of the page's aimed at it","var f=document.createElement('form');f.action='/f.zip';f.target='a';"
         "document.getElementById('a').contentWindow.name='a';document.body.appendChild(f);f.submit()","https://fixture.test/page"},
    };
    char what[260];
    for (size_t i=0;i<sizeof(rows)/sizeof(*rows);i++) {
        Page *a=nc_frame_page();
        check(a!=NULL && nc_out("loads","1"),"frame files: the frame's first document loaded once");
        fake_answer(NULL,"https://fixture.test/f.zip",200,FF_ZIP,"PK");
        fake_answer(NULL,"https://fixture.test/f.zip?",200,FF_ZIP,"PK");
        check(frames_js(rows[i].code),"frame files: the frame is sent to a file");
        ff_settle();
        snprintf(what,sizeof(what),"frame files: %s: the file is offered to save, by its server's name",rows[i].how);
        ff_check((ff_asks("https://fixture.test/f.zip","named.zip") || ff_asks("https://fixture.test/f.zip?","named.zip")) &&
                 frames_record_has("frame file https://fixture.test/f.zip") &&
                 frames_record_has(": application/zip, sent as an attachment: offered to save, and the frame keeps its document") &&
                 !frames_record_has("FAILED"),what);
        snprintf(what,sizeof(what),"frame files: %s: it is fetched again as the frame's request, nobody's press",rows[i].how);
        ff_check(s_ask.url!=NULL && s_ask.asked.dest==WAY_DEST_IFRAME && !s_ask.asked.activation &&
                 os64_streq(s_ask.asked.origin.host,"fixture.test") && os64_streq(s_ask.referrer,rows[i].referrer),what);
        snprintf(what,sizeof(what),"frame files: %s: the frame keeps its document, running, and hears no load",rows[i].how);
        ff_check(ff_kept(),what);
        ff_forget();
        frames_load_drop();
    }
}

/* A person's press on a link in the frame says so in the download's
 * request; and yes to the question starts it. */
static void ff_pressed(void) {
    char what[200];
    for (int modern=1;modern>=0;modern--) {
        Page *a=fi_page("","https://fixture.test/k.html",
                        "<style>body{margin:0}a{display:block;width:300px;height:150px}</style><p id=x hidden>kid</p>"
                        "<a href=/f.zip>the file</a>",modern);
        fake_answer(NULL,"https://fixture.test/f.zip",200,FF_PLAIN_ZIP,"PK");
        fi_click(150,80);
        fi_settle();
        snprintf(what,sizeof(what),"frame files (%s): a link pressed in the frame offers its file, named by its address",
                 modern ? "modern" : "classic");
        a=frames_of(&g.page,"a");
        ff_check(a!=NULL && ff_asks("https://fixture.test/f.zip","f.zip") && s_ask.asked.activation &&
                 os64_streq(frames_text_in(a,"x"),"kid"),what);
        os64_work_id_t (*was)(const os64_work_t *)=pool_submit_hook;
        int32_t row=s_ndownloads;
        const yonder_download_job_t *job=csp_download_yes();
        snprintf(what,sizeof(what),"frame files (%s): yes to it fetches the file as the frame's link asked",
                 modern ? "modern" : "classic");
        ff_check(job!=NULL && os64_streq(job->hooks.referrer,"https://fixture.test/k.html") &&
                 job->hooks.metadata.activation && job->hooks.metadata.dest==WAY_DEST_IFRAME,what);
        if (door_download!=NULL) yonder_download_release(door_download,NULL);
        while (s_ndownloads>row) download_forget(s_ndownloads-1);
        pool_submit_hook=was;
        frames_load_drop();
    }
}

/* A frame whose own src is a file, as its page loads: offered though nobody
 * asked, wherever the frame is from, however small it is and whether it is
 * shown; its iframe hears no load and the page's load comes. Inside a
 * sandboxed frame it is Chrome's token that says. */
static void ff_own_src(void) {
    static const struct { const char *name, *attrs, *src, *headers; int32_t status; const char *asks, *as; } rows[]={
        {"of the page's own site","","/f.zip",FF_ZIP,200,"http://fixture.test/f.zip","named.zip"},
        {"of another site","","http://other.test/f.zip",FF_ZIP,200,"http://other.test/f.zip","named.zip"},
        {"of another site, not displayed"," style=display:none","http://other.test/f.zip",FF_ZIP,200,
         "http://other.test/f.zip","named.zip"},
        {"of another site, 0 by 0"," width=0 height=0 style=border:0","http://other.test/f.zip",FF_ZIP,200,
         "http://other.test/f.zip","named.zip"},
        {"with no Content-Disposition, by its type alone","","http://other.test/f.zip",FF_PLAIN_ZIP,200,
         "http://other.test/f.zip","f.zip"},
        {"whose server forbids framing (X-Frame-Options)","","http://other.test/f.zip",
         FF_ZIP "X-Frame-Options: DENY\r\n",200,"http://other.test/f.zip","named.zip"},
        {"whose policy forbids framing (frame-ancestors)","","http://other.test/f.zip",
         FF_ZIP "Content-Security-Policy: frame-ancestors 'none'\r\n",200,"http://other.test/f.zip","named.zip"},
        {"sandboxed, with allow-downloads"," sandbox=allow-downloads","http://other.test/f.zip",FF_ZIP,200,
         "http://other.test/f.zip","named.zip"},
        {"sandboxed, without allow-downloads"," sandbox=allow-scripts","http://other.test/f.zip",FF_ZIP,200,NULL,NULL},
        {"whose own response says sandbox, which is a document's","","http://other.test/f.zip",
         FF_ZIP "Content-Security-Policy: sandbox\r\n",200,"http://other.test/f.zip","named.zip"},
        {"after a redirect to another site","","/go","Location: http://other.test/f.zip\r\n",302,
         "http://other.test/f.zip","named.zip"},
    };
    char what[260], html[1024];
    for (size_t i=0;i<sizeof(rows)/sizeof(*rows);i++) {
        const char *asked=rows[i].src[0]=='/' ? (rows[i].status==302 ? "http://fixture.test/go" : "http://fixture.test/f.zip")
                                              : rows[i].src;
        fake_answer(NULL,asked,rows[i].status,rows[i].headers,"PK");
        if (rows[i].status==302) fake_answer(NULL,"http://other.test/f.zip",200,FF_ZIP,"PK");
        snprintf(html,sizeof(html),FLOAD_LOG "<iframe id=b%s src=%s onload=\"note('b')\"></iframe>",rows[i].attrs,rows[i].src);
        load_open(html);
        fload_settle();
        snprintf(what,sizeof(what),"frame files: a frame's own src %s: %s",rows[i].name,
                 rows[i].asks!=NULL ? "the file is offered" : "nothing is offered, and the record says why");
        if (rows[i].asks!=NULL)
            ff_check(ff_asks(rows[i].asks,rows[i].as) && !s_ask.asked.activation &&
                     load_record_says(strcmp(rows[i].headers,FF_PLAIN_ZIP)==0
                                          ? "application/zip, not a page: offered to save"
                                          : "application/zip, sent as an attachment: offered to save"),what);
        else
            ff_check(s_ask.url==NULL && g.status_rest[0]!='O' &&
                     load_record_says("FAILED sandbox: a file (the sandbox has no allow-downloads): "
                                      "http://other.test/f.zip"),what);
        snprintf(what,sizeof(what),"frame files: a frame's own src %s: its iframe hears no load, the page's load comes, "
                 "and the frame is no failure",rows[i].name);
        Page *b=frames_of(load_root(),"b");
        ff_check(os64_streq(load_log(),"page") && b!=NULL && os64_streq(b->way.url,"about:blank") &&
                 load_record_says("0 loaded, 0 refused or failed, 0 loading, 1 stopped by a navigation"),what);
        ff_forget();
        load_drop();
    }
}

/* A document its server forbids framing is refused as it was: only a file
 * goes past that rule. */
static void ff_framing(void) {
    static const char *const headers[]={
        "Content-Type: text/html\r\nX-Frame-Options: DENY\r\n",
        "Content-Type: text/html\r\nContent-Security-Policy: frame-ancestors 'none'\r\n",
    };
    for (size_t i=0;i<sizeof(headers)/sizeof(*headers);i++) {
        fake_answer(NULL,"http://other.test/d.html",200,headers[i],"<p>no</p>");
        load_open(FLOAD_LOG "<iframe id=b src=http://other.test/d.html onload=\"note('b')\"></iframe>");
        fload_settle();
        ff_check(s_ask.url==NULL && load_record_says("0 loaded, 1 refused or failed"),
                 i==0 ? "frame files: a document under X-Frame-Options is refused, not offered"
                      : "frame files: a document under frame-ancestors is refused, not offered");
        load_drop();
    }
}

/* A frame inside a sandboxed frame is refused all its holder is, whatever
 * its own attribute allows; inside one with allow-downloads it is not. */
static void ff_inside(void) {
    for (int allowed=0;allowed<2;allowed++) {
        char html[600];
        fake_answer(NULL,"http://other.test/f.zip",200,FF_ZIP,"PK");
        fake_answer(NULL,"http://fixture.test/k.html",200,"Content-Type: text/html\r\n",
                    "<iframe id=n sandbox=allow-downloads src=http://other.test/f.zip></iframe>");
        snprintf(html,sizeof(html),FLOAD_LOG "<iframe id=b sandbox='allow-scripts%s' src=/k.html "
                 "onload=\"note('b')\"></iframe>",allowed ? " allow-downloads" : "");
        load_open(html);
        fload_settle();
        ff_check((s_ask.url!=NULL)==(allowed!=0) &&
                 load_record_says(allowed ? "sent as an attachment: offered to save" : "FAILED sandbox: a file (the sandbox has no allow-downloads)"),
                 allowed ? "frame files: inside a sandboxed frame with allow-downloads a file is offered"
                         : "frame files: inside a sandboxed frame without it none is, whatever the inner frame allows");
        ff_check(os64_streq(load_log(),"b,page"),"frame files: and the frame round it and the page load");
        ff_forget();
        load_drop();
    }
}

/* A frame's document its response sandboxes: it may send itself to a file
 * only with allow-downloads, by its script, its link or a frame of its own;
 * the page round it, which nothing sandboxes, may send that frame to one
 * either way. */
static void ff_sandboxed_asker(void) {
    static const struct { const char *how, *body, *page; bool theirs; } rows[]={
        {"its own script's location","<script>setTimeout(function(){location.href='/f.zip'},0)</script>",NULL,true},
        {"its own link, clicked by its script","<a id=l href=/f.zip>f</a><script>setTimeout(function(){"
         "document.getElementById('l').click()},0)</script>",NULL,true},
        {"a frame of its own","<iframe src=/f.zip></iframe>",NULL,true},
        {"its iframe's src, set by the page round it","<p>k</p>","document.getElementById('b').src='/f.zip'",false},
        {"a link of the page round it, by its window's name","<script>name='b'</script>",
         "var l=document.createElement('a');l.href='/f.zip';l.target='b';document.body.appendChild(l);l.click()",false},
    };
    char what[260], headers[160];
    for (size_t i=0;i<sizeof(rows)/sizeof(*rows);i++)
        for (int allowed=0;allowed<2;allowed++) {
            snprintf(headers,sizeof(headers),"Content-Type: text/html\r\nContent-Security-Policy: sandbox allow-scripts%s\r\n",
                     allowed ? " allow-downloads" : "");
            fake_answer(NULL,"https://fixture.test/k.html",200,headers,rows[i].body);
            fake_answer(NULL,"https://fixture.test/f.zip",200,FF_ZIP,"PK");
            frames_load_page("<iframe id=b name=b src=/k.html></iframe>","https://fixture.test/page",true);
            ff_settle();
            if (rows[i].page!=NULL) {
                check(s_ask.url==NULL && frames_js(rows[i].page),"frame files: the page sends its frame to a file");
                ff_settle();
            }
            bool saved=allowed || !rows[i].theirs;
            snprintf(what,sizeof(what),"frame files: a document its response sandboxes %s allow-downloads, %s: %s",
                     allowed ? "with" : "without",rows[i].how,saved ? "the file is offered" : "nothing is, and the record says why");
            ff_check(saved ? ff_asks("https://fixture.test/f.zip","named.zip")
                           : s_ask.url==NULL && frames_record_has("FAILED sandbox: a file (the sandbox has no allow-downloads): "
                                                                  "https://fixture.test/f.zip"),what);
            ff_forget();
            frames_load_drop();
        }
}

/* Two files a page's frame came to one after the other have a line each. */
static void ff_lines(void) {
    check(nc_frame_page()!=NULL,"frame files: a frame to send twice");
    fake_answer(NULL,"https://fixture.test/1.zip",200,FF_PLAIN_ZIP,"PK");
    fake_answer(NULL,"https://fixture.test/2.zip",200,FF_PLAIN_ZIP,"PK");
    check(frames_js("document.getElementById('a').src='/1.zip'"),"frame files: the frame is sent to a file");
    ff_settle();
    ff_forget();
    check(frames_js("document.getElementById('a').src='/2.zip'"),"frame files: and to another");
    ff_settle();
    ff_check(ff_asks("https://fixture.test/2.zip","2.zip") && frames_record_has("frame file https://fixture.test/1.zip: ") &&
             frames_record_has("frame file https://fixture.test/2.zip: "),
             "frame files: two files one after the other are both on the record");
    ff_forget();
    frames_load_drop();
}

/* Two frames' files at once: the bar asks one question at a time, a
 * page's rule, and the record says the other was not asked. */
static void ff_two(void) {
    fake_answer(NULL,"http://other.test/1.zip",200,FF_PLAIN_ZIP,"PK");
    fake_answer(NULL,"http://other.test/2.zip",200,FF_PLAIN_ZIP,"PK");
    load_open(FLOAD_LOG "<iframe id=b src=http://other.test/1.zip onload=\"note('b')\"></iframe>"
              "<iframe id=c src=http://other.test/2.zip onload=\"note('c')\"></iframe>");
    fload_settle();
    bool first=ff_asks("http://other.test/1.zip","1.zip"), second=ff_asks("http://other.test/2.zip","2.zip");
    ff_check((first && load_record_says("FAILED frame: a file, not saved (another file's question is up): "
                                        "http://other.test/2.zip")) ||
             (second && load_record_says("FAILED frame: a file, not saved (another file's question is up): "
                                         "http://other.test/1.zip")),
             "frame files: of two frames' files at once one is asked about, and the record says the other was not");
    ff_check(os64_streq(load_log(),"page"),"frame files: neither of the two iframes hears a load, and the page's comes");
    ff_forget();
    load_drop();
}

/* THE HEAD DECIDES. Once a file's head has come the question is up and
 * stays, the frame removed or the page left, as a page's own stays
 * when the page is left (Chrome saves such a file to its end); before the
 * head the load ends with the frame or the page and nothing is asked. */
static void ff_leaving(void) {
    char what[200];
    for (int head=0;head<2;head++)
        for (int page=0;page<2;page++) {
            Page *a=nc_frame_page();
            check(a!=NULL,"frame files: a frame to leave");
            fake_answer(NULL,"https://fixture.test/f.zip",200,FF_ZIP,"PK");
            if (!head) s_frames_slow_url="https://fixture.test/f.zip";
            check(frames_js("document.getElementById('a').src='/f.zip'"),"frame files: the frame is sent to a file");
            frames_scripts_settle();
            a=frames_of(&g.page,"a");
            bool under_way=a!=NULL && a->load!=NULL;
            if (page) {
                frames_load_drop();
            } else {
                check(frames_js("document.getElementById('a').remove()"),"frame files: the frame is removed");
                frames_scripts_settle();
            }
            s_frames_slow_url=NULL;
            if (!page) frames_scripts_settle();
            snprintf(what,sizeof(what),"frame files: %s %s the file's head: %s",page ? "the page left" : "the frame removed",
                     head ? "after" : "before",head ? "the question stays" : "the load ends and nothing is asked");
            ff_check(head ? !under_way && ff_asks("https://fixture.test/f.zip","named.zip")
                          : under_way && s_ask.url==NULL,what);
            ff_forget();
            if (!page) frames_load_drop();
        }
}

/* A form's POST answered with a file cannot be fetched again: the frame
 * keeps its document, and the status line and the record say why nothing
 * was saved. One the frame can show is shown, sent as an attachment or
 * not, since that is the one way left to have it. */
static void ff_post(void) {
    for (int zip=0;zip<2;zip++) {
        Page *a=nc_frame_page();
        check(a!=NULL,"frame files: a frame to send a form to");
        fake_answer("POST","https://fixture.test/make",200,
                    zip ? FF_ZIP : "Content-Type: text/html\r\nContent-Disposition: attachment\r\n","<p id=x>made</p>");
        check(frames_js("document.getElementById('a').contentWindow.name='a';var f=document.createElement('form');"
                        "f.method='post';f.action='/make';f.target='a';document.body.appendChild(f);f.submit()"),
              "frame files: a POST is sent to the frame");
        ff_settle();
        if (zip) {
            ff_check(s_ask.url==NULL && strstr(g.status_rest,"that is application/zip")!=NULL &&
                     strstr(g.status_rest,"cannot display or save this POST response")!=NULL &&
                     frames_record_has("FAILED frame: a file, not saved (that is application/zip"),
                     "frame files: a POST's file is not asked for again, and the status line and the record say so");
            ff_check(ff_kept(),"frame files: a POST's file leaves the frame its document");
        } else {
            a=frames_of(&g.page,"a");
            ff_check(s_ask.url==NULL && a!=NULL && os64_streq(frames_text_in(a,"x"),"made"),
                     "frame files: a POST's attachment the frame can show is shown");
        }
        ff_forget();
        frames_load_drop();
    }
}

/* The page's own load, its trip run for real: a document sent as an
 * attachment is asked about and the page stays; a POST's is shown. */
static void ff_page(void) {
    for (int post=0;post<2;post++) {
        Page *a=nc_frame_page();
        check(a!=NULL,"frame files: a page to send to an attachment");
        fake_answer(post ? "POST" : NULL,"https://fixture.test/d.html",200,
                    "Content-Type: text/html\r\nContent-Disposition: attachment; filename=said.html\r\n","<p id=x>shown</p>");
        check(frames_js(post ? "var f=document.createElement('form');f.method='post';f.action='/d.html';"
                               "document.body.appendChild(f);f.submit()"
                             : "setTimeout(function(){location.href='/d.html'},0)"),"frame files: the page is sent to it");
        now_ms+=10;
        bool sent=fnav_until_trip()!=NULL && fd_trip_land();
        (void)loop_settle();
        ff_check(sent && (post ? s_ask.url==NULL && probe_text_is("x","shown")
                               : ff_asks("https://fixture.test/d.html","said.html") && probe_text_is("out","-") &&
                                 os64_streq(g.page.way.url,"https://fixture.test/page")),
                 post ? "frame files: a page's own POST answered with an attachment it can show is shown"
                      : "frame files: a page's own load of an attachment is asked about, and the page stays");
        ff_forget();
        fnav_trip_drop();
        frames_load_drop();
    }
}

/* A file the page made: a blob: one is offered with its bytes, a press or
 * not; a data: one meets the page's own refusal. Neither navigates. */
static void ff_made_here(void) {
    Page *a=nc_frame_page();
    check(a!=NULL,"frame files: a frame to give a blob");
    check(frames_js("var u=URL.createObjectURL(new Blob(['abc'],{type:'application/zip'}));"
                    "document.getElementById('a').src=u;URL.revokeObjectURL(u)"),"frame files: the page gives it a blob");
    ff_settle();
    ff_check(s_ask.url!=NULL && s_ask.blob!=NULL && os64_dom_blob_length(s_ask.blob)==3 &&
             frames_record_has("frame file blob:") && frames_record_has("application/zip, not a page: offered to save"),
             "frame files: a blob: file is offered with the bytes the frame took, its address revoked since");
    ff_check(ff_kept(),"frame files: a blob: file leaves the frame its document");
    ff_forget();
    check(frames_js("document.getElementById('a').src='data:application/zip,abc'"),"frame files: the page gives it a data: file");
    ff_settle();
    ff_check(s_ask.url==NULL && strstr(g.status_rest,"can be saved")!=NULL &&
             frames_record_has("FAILED frame: a file, not saved (no address yonder saves from): data:application/zip,abc"),
             "frame files: a data: file meets the refusal a page's own meets");
    ff_check(ff_kept(),"frame files: a data: file leaves the frame its document");
    frames_load_drop();
    /* As a frame's first address: the frame is settled at the ask. */
    load_open(FLOAD_LOG "<iframe id=b src='data:application/zip,abc' onload=\"note('b')\"></iframe>");
    fload_settle();
    Page *b=frames_of(load_root(),"b");
    ff_check(os64_streq(load_log(),"page") && b!=NULL && os64_streq(b->way.url,"about:blank") &&
             load_record_says("0 loaded, 0 refused or failed, 0 loading, 1 stopped by a navigation"),
             "frame files: a frame born at a data: file hears no load, holds nothing back, and is not said to be loading");
    load_drop();
}

/* A document its server sent as an attachment is a file, whatever its
 * type; one sent `inline` is shown. */
static void ff_attachment(void) {
    static const struct { const char *type, *line, *as; } rows[]={
        {"text/html","attachment","d.html"},
        {"text/html","attachment; filename=\"said.html\"","said.html"},
        {"text/plain","attachment","d.html"},
        {"image/png","attachment; filename=p.png","p.png"},
        {"text/html","inline; filename=said.html",NULL},
    };
    char what[220], headers[200], says[120];
    for (size_t i=0;i<sizeof(rows)/sizeof(*rows);i++) {
        Page *a=nc_frame_page();
        check(a!=NULL,"frame files: a frame to give an attachment");
        snprintf(headers,sizeof(headers),"Content-Type: %s\r\nContent-Disposition: %s\r\n",rows[i].type,rows[i].line);
        fake_answer(NULL,"https://fixture.test/d.html",200,headers,"<p id=x>shown</p>");
        check(frames_js("document.getElementById('a').src='/d.html'"),"frame files: the frame is sent to it");
        ff_settle();
        snprintf(what,sizeof(what),"frame files: %s sent as [%s] is %s",rows[i].type,rows[i].line,
                 rows[i].as!=NULL ? "offered by its name, and the record says how it was sent" : "shown");
        if (rows[i].as!=NULL) {
            snprintf(says,sizeof(says),"frame file https://fixture.test/d.html: %s, sent as an attachment: offered to save",
                     rows[i].type);
            ff_check(ff_asks("https://fixture.test/d.html",rows[i].as) && frames_record_has(says),what);
            ff_forget();
            ff_check(ff_kept(),"frame files: an attachment leaves the frame its document");
        } else {
            a=frames_of(&g.page,"a");
            ff_check(s_ask.url==NULL && a!=NULL && os64_streq(frames_text_in(a,"x"),"shown"),what);
        }
        ff_forget();
        frames_load_drop();
    }
    /* A frame that may not download neither saves it nor shows it. */
    fake_answer(NULL,"http://fixture.test/s.html",200,"Content-Type: text/html\r\nContent-Disposition: attachment\r\n",
                "<p id=x>shown</p>");
    load_open(FLOAD_LOG "<iframe id=b sandbox src=/s.html onload=\"note('b')\"></iframe>");
    fload_settle();
    Page *b=frames_of(load_root(),"b");
    ff_check(s_ask.url==NULL && b!=NULL && !os64_streq(frames_text_in(b,"x"),"shown") &&
             load_record_says("FAILED sandbox: a file (the sandbox has no allow-downloads)"),
             "frame files: an attachment in a frame sandboxed without allow-downloads is neither saved nor shown");
    ff_forget();
    load_drop();
}

static void frame_file_cases(void) {
    if (!s_frames_switch) return;
    ff_dirs=csp_downloads_folder();
    ff_doors();
    ff_pressed();
    ff_own_src();
    ff_framing();
    ff_inside();
    ff_sandboxed_asker();
    ff_lines();
    ff_two();
    ff_leaving();
    ff_post();
    ff_made_here();
    ff_attachment();
    ff_page();
    nfake_dirs=ff_dirs;
}
