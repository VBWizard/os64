/* A RESPONSE'S SANDBOX, yonder's half (IFRAME.md § Sandbox, as built in
 * F3.19): a document's word is ORed with what its response's
 * Content-Security-Policy refuses, which libway reads into way_head_t's
 * `sandbox` (test_way_fetch_host.c has that half). A frame's response
 * adds to its attribute's snapshot; a page's response is its word alone,
 * for that document and not the next. Each word with refusals is said on
 * the page's record. With frames off a page refused an origin parses with
 * scripts off and gets no host. Values are Chrome 159's (the frames-f3
 * kit's f319 captures and its click/c3_sbx.html). Included by
 * test_yonder_scripts_host.c after the frames sandbox cases, whose
 * helpers it uses. */

#define CSP_READ "<p id=out>-</p><noscript><p id=n>ns</p></noscript>" \
    "<script>var r;try{r=String(self.origin)+'|'+typeof localStorage.length}catch(e){r=String(self.origin)+'|'+e.name}" \
    "document.getElementById('out').textContent=r</script>"
#define CSP_LINE "its response's Content-Security-Policy sandboxes it"
#define CSP_FRAMES_OFF "FAILED sandbox: an opaque origin needs frames = on; the page is read with scripts off"

/* The next csp_page's window: the Modern Web switch off. */
static bool csp_classic;
/* The page `rest` (padded), arrived at `url` with the response word
 * `word`, as the worker posts it for a trip of the browser's. */
static void csp_page_at(const char *url, uint32_t word, const char *rest) {
    stream_window();
    g.scripts_on=true; g.script_ms=5000; now_ms=100; g.modern=!csp_classic;
    start_trip(url,NULL,NULL,NAV_GO,WAY_BY_BROWSER,NULL);
    char *html=pad_page(rest);
    way_head_t h=stream_head("text/html","",false);
    os64_strcopy(h.url,sizeof(h.url),url);
    h.sandbox=word;
    yonder_mail_post_head(g.stream.mail,&h);
    stream_post_body((const uint8_t *)html,strlen(html),YONDER_STREAM_CHUNK);
    stream_post_verdict(true,OS64_FETCH_OK,"");
    free(html);
}
static void csp_page(uint32_t word, const char *rest) { csp_page_at("http://fixture.test/final",word,rest); }
static bool csp_settled(void) { return loop_settle() && view_turns(); }
static bool csp_record_has(const char *line) {
    static char record[16384];
    if (g.page.diag==NULL) return false;
    yonder_diag_render(g.page.diag,record,sizeof(record));
    return strstr(record,line)!=NULL;
}
static bool csp_out_is(const char *want, const char *what) {
    if (probe_text_is("out",want)) return true;
    printf("csp sandbox: %s read [%s], wanted [%s]\n",what,probe_text_of("out"),want);
    return false;
}

/* A PAGE ITS RESPONSE SANDBOXES: every refusal; allow-scripts alone; both
 * allow-scripts and allow-same-origin; and the next document's word,
 * which is its own response's. */
static void csp_root_cases(const char *mode) {
    char what[200];
    csp_page(WAY_SANDBOX_ALL,CSP_READ);
    snprintf(what,sizeof(what),"csp sandbox (%s): a page its response sandboxes runs none of its scripts",mode);
    check(csp_settled() && g.page.sandbox==WAY_SANDBOX_ALL && csp_out_is("-","all"),what);
    snprintf(what,sizeof(what),"csp sandbox (%s): its noscript is parsed as markup, and it is said on its record",mode);
    check(probe_text_is("n","ns") && csp_record_has("sandbox http://fixture.test/final") && csp_record_has(CSP_LINE) &&
          csp_record_has("no allow-scripts, no allow-same-origin"),what);
    way_origin_t o;
    page_origin(&g.page,&o);
    way_origin_t asks;
    request_origin(&g.page,7,&asks);
    snprintf(what,sizeof(what),"csp sandbox (%s): its origin is opaque, and its requests ask as one with no Referer",mode);
    check(o.opaque && asks.opaque && os64_streq(page_referrer_address(&g.page),""),what);
    /* The next document is its own response's: no word, and its script
     * runs with its tuple origin. */
    start_trip("http://fixture.test/next",NULL,NULL,NAV_GO,WAY_BY_BROWSER,NULL);
    char *html=pad_page(CSP_READ);
    way_head_t h=stream_head("text/html","",false);
    os64_strcopy(h.url,sizeof(h.url),"http://fixture.test/next");
    yonder_mail_post_head(g.stream.mail,&h);
    stream_post_body((const uint8_t *)html,strlen(html),YONDER_STREAM_CHUNK);
    stream_post_verdict(true,OS64_FETCH_OK,"");
    free(html);
    snprintf(what,sizeof(what),"csp sandbox (%s): the next document, sent no sandbox, is not sandboxed",mode);
    check(csp_settled() && g.page.sandbox==0 && csp_out_is("http://fixture.test|number","next") &&
          !csp_record_has(CSP_LINE),what);
    /* Back to the first: a new trip, whose response says its word again,
     * and the page is sandboxed again by that word, not by a kept one. */
    session_go(-1,WAY_BY_BROWSER,NULL);
    yonder_trip_t *back=fnav_trip();
    bool asked=back!=NULL && os64_streq(back->url,"http://fixture.test/final");
    if (asked) {
        html=pad_page(CSP_READ);
        h=stream_head("text/html","",false);
        os64_strcopy(h.url,sizeof(h.url),"http://fixture.test/final");
        h.sandbox=WAY_SANDBOX_ALL;
        yonder_mail_post_head(g.stream.mail,&h);
        stream_post_body((const uint8_t *)html,strlen(html),YONDER_STREAM_CHUNK);
        stream_post_verdict(true,OS64_FETCH_OK,"");
        free(html);
    }
    snprintf(what,sizeof(what),"csp sandbox (%s): Back to it, its response's word again sandboxes it again",mode);
    check(asked && csp_settled() && os64_streq(g.page.way.url,"http://fixture.test/final") &&
          g.page.sandbox==WAY_SANDBOX_ALL && csp_out_is("-","back"),what);
    loop_drop();

    /* allow-scripts alone: with frames on its scripts run in an opaque
     * origin, storage refused; with frames off, closed. */
    csp_page(WAY_SANDBOX_ALL & ~WAY_SANDBOX_SCRIPTS,CSP_READ);
    if (s_frames_switch) {
        check(csp_settled() && csp_out_is("null|SecurityError","allow-scripts") && !csp_record_has(CSP_FRAMES_OFF),
              "csp sandbox (frames on): allow-scripts runs its scripts in an opaque origin, storage refused");
        /* Given one at once (frames_origin), not a tuple the binding's
         * door refuses and yonder asks again as opaque, which says so. */
        check(!csp_record_has("tuple-refused"),
              "csp sandbox (frames on): its binding is given the opaque origin first time");
        check(probe_id("n")==NULL || !probe_text_is("n","ns"),
              "csp sandbox (frames on): and its noscript is not parsed as markup");
    } else {
        check(csp_settled() && csp_out_is("-","allow-scripts") && g.page.scripts==NULL && probe_text_is("n","ns") &&
              !page_scripting(&g.page),
              "csp sandbox (frames off): allow-scripts refused an origin runs nothing, no host, noscript shown");
        check(csp_record_has(CSP_FRAMES_OFF) && csp_record_has(CSP_LINE),
              "csp sandbox (frames off): and its record says frames = on is needed");
    }
    loop_drop();

    csp_page(WAY_SANDBOX_ALL & ~(WAY_SANDBOX_SCRIPTS|WAY_SANDBOX_ORIGIN),CSP_READ);
    snprintf(what,sizeof(what),"csp sandbox (%s): allow-scripts allow-same-origin runs them with its tuple origin",mode);
    check(csp_settled() && csp_out_is("http://fixture.test|number","both") && !csp_record_has(CSP_FRAMES_OFF) &&
          csp_record_has(CSP_LINE),what);
    loop_drop();
}

/* A PAGE ITS RESPONSE REFUSES AN ORIGIN HAS ONE OPAQUE IDENTITY, made when
 * its word arrives (stream_take_word) and held by its Page: its origin,
 * what its requests ask as, what its binding is given and what its blob
 * URLs belong to are the same, so its own URLs are found by it, by its
 * scripts and its host's doors, and not by its address's tuple or another
 * opaque origin (BLOB_URLS.md § 6). Frames on: with frames off it runs
 * none. */
static void csp_root_blob_case(void) {
    if (!s_frames_switch) return;
    csp_page(WAY_SANDBOX_ALL & ~WAY_SANDBOX_SCRIPTS,"<p id=out>-</p><p id=u>-</p><script>"
             "var u=URL.createObjectURL(new Blob(['own']));document.getElementById('u').textContent=u;"
             "fetch(u).then(function(r){return r.text()})"
             ".then(function(t){document.getElementById('out').textContent=t},"
             "function(e){document.getElementById('out').textContent=e.name})</script>");
    bool settled=csp_settled();
    /* Its fetch of its own URL is answered from the entry by the fetch
     * job, run here as the pool would. */
    while (request_land("")) settled=csp_settled() && settled;
    way_origin_t page, asks, requester, bound;
    page_origin(&g.page,&page);
    request_origin(&g.page,7,&asks);
    const char *address=NULL;
    bool told=yonder_scripts_requester(g.page.scripts,&requester,&address);
    bool made=os64_dom_blob_origin(yonder_scripts_binding(g.page.scripts),&bound);
    check(settled && page.opaque && page.id!=0 && told && made && way_origin_same(&page,&asks) &&
          way_origin_same(&page,&requester) && way_origin_same(&page,&bound),
          "csp sandbox (frames on): its origin, its requests', its binding's and its blob URLs' are one identity");
    check(csp_out_is("own","blob"),"csp sandbox (frames on): its script reads its own blob URL");
    char url[160];
    snprintf(url,sizeof(url),"%s",probe_text_of("u"));
    os64_dom_blob_store_t *store=yonder_scripts_blobs(g.page.scripts);
    os64_dom_blob_answer_t door=OS64_DOM_BLOB_NONE, tuple_answer=OS64_DOM_BLOB_NONE, other_answer=OS64_DOM_BLOB_NONE;
    os64_dom_blob_t *b=yonder_scripts_blob_take(g.page.scripts,url,&door);
    os64_dom_blob_release(b);
    way_origin_t tuple, other;
    way_origin_of("http://fixture.test/final",0,&tuple);
    check(os64_dom_host_opaque_origin(&other),"csp sandbox (frames on): another opaque origin is issued");
    os64_dom_blob_t *t=os64_dom_blob_url_take(store,url,&tuple,&tuple_answer);
    os64_dom_blob_t *o=os64_dom_blob_url_take(store,url,&other,&other_answer);
    check(strncmp(url,"blob:null/",10)==0 && b!=NULL && door==OS64_DOM_BLOB_FOUND && t==NULL &&
          tuple_answer==OS64_DOM_BLOB_OTHER && o==NULL && other_answer==OS64_DOM_BLOB_OTHER,
          "csp sandbox (frames on): its host's door finds its URL, its address's tuple and another opaque origin do not");
    os64_dom_blob_release(t);
    os64_dom_blob_release(o);
    loop_drop();
}

/* WHO A PAGE ITS RESPONSE REFUSES AN ORIGIN ASKS AS (f319 t_sa2, t_nav2):
 * its scripts' fetches as an opaque origin (frames on: with frames off it
 * runs none), and the link a person follows in it with no Referer and as
 * a request of no origin; with allow-same-origin, its tuple and its
 * address, the control. */
static void csp_root_asks_cases(const char *mode) {
    char what[200];
    for (int same=0;same<2;same++) {
        uint32_t word=WAY_SANDBOX_ALL & ~(WAY_SANDBOX_SCRIPTS|WAY_SANDBOX_AUTOMATIC);
        if (same) word&=~WAY_SANDBOX_ORIGIN;
        int before=nrequest_jobs;
        csp_page(word,"<a href=/next>next</a><script>fetch('/x.json')</script>");
        bool settled=csp_settled();
        const yonder_fetch_job_t *asked=NULL;
        for (int i=before;i<nrequest_jobs;i++)
            if (os64_streq(request_jobs[i].job->url,"http://fixture.test/x.json")) asked=request_jobs[i].job;
        if (s_frames_switch) {
            snprintf(what,sizeof(what),"csp sandbox (frames on): its script's fetch asks as %s",
                     same ? "its tuple origin" : "an opaque origin");
            check(settled && asked!=NULL && (same ? !asked->request.origin.opaque &&
                                                    os64_streq(asked->request.origin.host,"fixture.test")
                                                  : asked->request.origin.opaque),what);
        }
        follow_link(0);
        yonder_trip_t *t=fnav_trip();
        snprintf(what,sizeof(what),"csp sandbox (%s): a link followed in it is asked %s",mode,
                 same ? "with its address and origin" : "with no Referer, as no origin");
        check(t!=NULL && os64_streq(t->url,"http://fixture.test/next") &&
              (same ? os64_streq(t->referrer,"http://fixture.test/final") && !t->metadata.origin.opaque &&
                      os64_streq(t->metadata.origin.host,"fixture.test")
                    : os64_streq(t->referrer,"") && t->metadata.origin.opaque),what);
        if (t==NULL || !(same ? os64_streq(t->referrer,"http://fixture.test/final") : os64_streq(t->referrer,"")))
            printf("csp sandbox: %s: trip %s referrer [%s] opaque %d\n",what,t!=NULL ? t->url : "(none)",
                   t!=NULL ? t->referrer : "",t!=NULL && t->metadata.origin.opaque);
        fnav_trip_drop();
        loop_drop();

        /* Its own location.reload() (reload_as, which that ends at) starts
         * from its opaque origin, which Chrome 159 asks cross-site (f319
         * t_rl3; the site is the hop's to work out, way_metadata_hop); with
         * allow-same-origin, from its tuple. */
        csp_page(word,"<p>again</p>");
        settled=csp_settled();
        reload_as(WAY_BY_PAGE,NULL);
        t=fnav_trip();
        snprintf(what,sizeof(what),"csp sandbox (%s): its own reload is asked %s",mode,
                 same ? "from its tuple" : "with no Referer from an opaque origin");
        check(settled && t!=NULL && os64_streq(t->url,"http://fixture.test/final") &&
              (same ? !t->metadata.origin.opaque && os64_streq(t->metadata.origin.host,"fixture.test")
                    : os64_streq(t->referrer,"") && t->metadata.origin.opaque),what);
        fnav_trip_drop();
        loop_drop();

        /* And when it is the reply to a form, the form sent again on the
         * person's yes (resend_form) starts from the same origin. */
        csp_page(word,"<p>sent</p>");
        settled=csp_settled();
        g.page.sent=(os64_page_request_t){.url=copy_text("http://fixture.test/final"),.method=OS64_PAGE_METHOD_POST,
                                          .scheme="http",.leaves_machine=true};
        reload_as(WAY_BY_PAGE,NULL);
        bool resent=g.asker==ASK_REQUEST;
        if (resent) bar_answered(true);
        t=fnav_trip();
        snprintf(what,sizeof(what),"csp sandbox (%s): its own reload of a form's reply sends the form again %s",mode,
                 same ? "from its tuple" : "from an opaque origin");
        check(settled && resent && t!=NULL && os64_streq(t->url,"http://fixture.test/final") &&
              (same ? !t->metadata.origin.opaque && os64_streq(t->metadata.origin.host,"fixture.test")
                    : t->metadata.origin.opaque),what);
        fnav_trip_drop();
        loop_drop();

        /* Its script's navigation (frames on: with frames off it runs no
         * script) starts from the same origin (navigation_perform). */
        if (s_frames_switch) {
            csp_page(word,"<script>setTimeout(function(){location.href='/scripted'},0)</script>");
            settled=csp_settled();
            t=fnav_trip();
            snprintf(what,sizeof(what),"csp sandbox (frames on): its script's navigation is asked %s",
                     same ? "with its address and origin" : "with no Referer, as no origin");
            check(settled && t!=NULL && os64_streq(t->url,"http://fixture.test/scripted") &&
                  (same ? os64_streq(t->referrer,"http://fixture.test/final") && !t->metadata.origin.opaque
                        : os64_streq(t->referrer,"") && t->metadata.origin.opaque),what);
            fnav_trip_drop();
            loop_drop();
        }
    }
}

/* THE DOORS A PAGE'S WORD CLOSES: a javascript: address, a meta refresh
 * and a window. allow-same-origin alone, so the page has a host both
 * ways and its scripts are what is refused. */
static void csp_root_door_cases(const char *mode) {
    char what[200];
    csp_page(WAY_SANDBOX_ALL & ~WAY_SANDBOX_ORIGIN,CSP_READ);
    check(csp_settled() && g.page.scripts!=NULL && csp_out_is("-","doors"),"csp sandbox: the doors' page");
    bool queued=yonder_scripts_address(g.page.scripts,"javascript:document.getElementById('out').textContent='ran'",NULL);
    (void)script_turn();
    snprintf(what,sizeof(what),"csp sandbox (%s): a javascript: address in it runs nothing, and says why",mode);
    check(queued && csp_out_is("-","javascript:") &&
          csp_record_has("FAILED sandbox: a javascript: address (the sandbox has no allow-scripts)"),what);
    loop_drop();

    /* A refresh at once is refused with no allow-scripts (a_rf_*), and
     * followed with it: the control. */
    for (int allow=0;allow<2;allow++) {
        uint32_t word=allow ? WAY_SANDBOX_ALL & ~(WAY_SANDBOX_SCRIPTS|WAY_SANDBOX_AUTOMATIC) : WAY_SANDBOX_ALL;
        csp_page(word,"<meta http-equiv=refresh content='0;url=/elsewhere'><p id=out>-</p>");
        bool settled=loop_settle();
        bool going=g.stream.active;
        if (allow) {
            yonder_trip_t *t=fnav_trip();
            snprintf(what,sizeof(what),"csp sandbox (%s): with allow-scripts its meta refresh is followed, asked with "
                     "no Referer as no origin",mode);
            check(settled && going && !csp_record_has("a <meta http-equiv=refresh>") && t!=NULL &&
                  os64_streq(t->referrer,"") && t->metadata.origin.opaque,what);
        } else {
            snprintf(what,sizeof(what),"csp sandbox (%s): without allow-scripts its meta refresh goes nowhere, said once",
                     mode);
            check(settled && !g.stream.active && os64_streq(g.page.way.url,"http://fixture.test/final") &&
                  csp_record_has("FAILED sandbox: a <meta http-equiv=refresh> (the sandbox has no allow-scripts)"),what);
        }
        loop_drop();
    }

    /* A person's submission (the submit button, Enter in the field), in
     * either input: without allow-forms it sends nothing, fires no submit
     * event and says one line; with it the submit event fires and the form
     * goes, the control. */
    static const char *const forms_line="FAILED sandbox: a form's submission (the sandbox has no allow-forms)";
    for (int classic=0;classic<2;classic++)
        for (int enter=0;enter<2;enter++)
            for (int allow=0;allow<2;allow++) {
                uint32_t word=WAY_SANDBOX_ALL & ~(WAY_SANDBOX_SCRIPTS|WAY_SANDBOX_AUTOMATIC|WAY_SANDBOX_ORIGIN);
                if (allow) word&=~WAY_SANDBOX_FORMS;
                csp_classic=classic;
                csp_page(word,"<style>html,body{margin:0}input{display:block;width:100px;height:25px;margin:0;"
                         "border:0}</style><p id=out style=position:absolute;left:300px;top:0>-</p>"
                         "<form action=/send><input id=f name=q value=v><input type=submit id=s></form>"
                         "<script>document.addEventListener('submit',function(e){"
                         "document.getElementById('out').textContent='submit';e.preventDefault()})</script>");
                csp_classic=false;
                bool settled=csp_settled();
                fi_view();
                fi_ui_click(50,12);
                if (enter) fi_key('\r'); else fi_ui_click(50,37);
                (void)csp_settled();
                unsigned long said=frames_record_times(forms_line);
                snprintf(what,sizeof(what),"csp sandbox (%s, %s): %s %s allow-forms %s",mode,
                         classic ? "classic" : "modern",enter ? "Enter in the field" : "the submit button",
                         allow ? "with" : "without",
                         allow ? "fires submit, said nothing" : "fires no submit and says one line");
                bool ok=settled && (allow ? said==0 && probe_text_is("out","submit")
                                          : said==1 && probe_text_is("out","-") && !g.stream.active);
                check(ok,what);
                if (!ok)
                    printf("csp sandbox: %s: said %lu, out [%s], stream %d\n",what,said,probe_text_of("out"),
                           g.stream.active);
                loop_drop();
            }

    /* Enter in a form with no submit button, its one field required and
     * empty, without allow-forms: the submission stops before validation,
     * so no invalid and no submit fire (Chrome 159, kit frames-f3/click
     * c3_sbx.html, form A), and it says one line. */
    for (int classic=0;classic<2;classic++) {
        csp_classic=classic;
        csp_page(WAY_SANDBOX_ALL & ~(WAY_SANDBOX_SCRIPTS|WAY_SANDBOX_AUTOMATIC|WAY_SANDBOX_ORIGIN),
                 "<style>html,body{margin:0}input{display:block;width:100px;height:25px;margin:0;border:0}</style>"
                 "<p id=out style=position:absolute;left:300px;top:0>-</p>"
                 "<form action=/send><input id=f name=q required></form>"
                 "<script>for(const t of ['invalid','submit'])document.addEventListener(t,function(e){"
                 "document.getElementById('out').textContent=t;e.preventDefault()},true)</script>");
        csp_classic=false;
        bool settled=csp_settled();
        fi_view();
        fi_ui_click(50,12);
        fi_key('\r');
        (void)csp_settled();
        unsigned long said=frames_record_times(forms_line);
        snprintf(what,sizeof(what),"csp sandbox (%s, %s): Enter in a buttonless form's empty required field without "
                 "allow-forms fires no invalid and no submit, and says one line",mode,classic ? "classic" : "modern");
        bool ok=settled && said==1 && probe_text_is("out","-") && !g.stream.active;
        check(ok,what);
        if (!ok)
            printf("csp sandbox: %s: said %lu, out [%s], stream %d\n",what,said,probe_text_of("out"),g.stream.active);
        loop_drop();
    }

    /* A form a person sends from a page whose word refuses it an origin
     * (allow-forms alone) is asked with no Referer, as no origin
     * (form_sent, page_navigation_from), as Chrome 159 sends one (f319
     * t_fpost2: Origin null). */
    csp_page(WAY_SANDBOX_ALL & ~WAY_SANDBOX_FORMS,"<style>html,body{margin:0}input{display:block;width:100px;"
             "height:25px;margin:0;border:0}</style><form action=/send><input id=f name=q value=v>"
             "<input type=submit id=s></form>");
    bool settled=csp_settled();
    fi_view();
    fi_ui_click(50,12);
    fi_ui_click(50,37);
    (void)csp_settled();
    yonder_trip_t *t=fnav_trip();
    snprintf(what,sizeof(what),"csp sandbox (%s): a form a person sends from it is asked with no Referer, as no origin",
             mode);
    check(settled && t!=NULL && os64_streq(t->url,"http://fixture.test/send?q=v") && os64_streq(t->referrer,"") &&
          t->metadata.origin.opaque,what);
    if (t==NULL || !os64_streq(t->url,"http://fixture.test/send?q=v"))
        printf("csp sandbox: %s: trip %s\n",what,t!=NULL ? t->url : "(none)");
    fnav_trip_drop();
    loop_drop();
}

/* A FRAME ITS RESPONSE SANDBOXES (frames on): the response's word is ORed
 * into the attribute's snapshot at the frame's head, so a frame with no
 * attribute is sandboxed by its header alone, one with allow-scripts
 * keeps its header's other refusals, a frame inside it has its word, and
 * the next document of the frame, sent no header, is not. */
static void csp_frame_cases(void) {
    if (!s_frames_switch) return;
    fake_answer(NULL,"https://fixture.test/h.html",200,SANDBOX_HTML "Content-Security-Policy: sandbox\r\n",
                "<p id=x>h</p><script>document.getElementById('x').textContent='ran'</script>");
    fake_answer(NULL,"https://fixture.test/hs.html",200,
                SANDBOX_HTML "Content-Security-Policy: sandbox allow-scripts\r\n",
                "<p id=x>-</p><iframe id=kid src=k.html></iframe>"
                "<script>document.getElementById('x').textContent=String(self.origin)</script>");
    fake_answer(NULL,"https://fixture.test/e.html",200,
                SANDBOX_HTML "Content-Security-Policy: sandbox allow-scripts\r\n",
                "<p id=x>-</p><script>var r=String(self.origin);try{r+='|'+parent.document.title}catch(e){r+='|'+e.name}"
                "try{r+='|'+localStorage.length}catch(e){r+='|'+e.name}document.getElementById('x').textContent=r</script>");
    fake_answer(NULL,"https://fixture.test/u.html",200,
                SANDBOX_HTML "Content-Security-Policy: sandbox allow-scripts allow-same-origin\r\n",
                "<p id=x>-</p><script>document.getElementById('x').textContent=String(self.origin)</script>");
    fake_answer(NULL,"https://fixture.test/k.html",200,SANDBOX_HTML,"<p id=x>k</p>");
    fake_answer(NULL,"https://fixture.test/p.html",200,SANDBOX_HTML,"<p id=x>p</p>");
    frames_load_page("<p id=out>-</p><iframe id=a src=h.html></iframe>"
                     "<iframe id=b sandbox='allow-scripts allow-same-origin' src=hs.html></iframe>"
                     "<iframe id=e src=e.html></iframe><iframe id=u sandbox=allow-scripts src=u.html></iframe>",
                     "https://fixture.test/page",true);
    frames_scripts_settle();
    Page *a=frames_of(&g.page,"a"), *b=frames_of(&g.page,"b");
    check(a!=NULL && a->sandbox==WAY_SANDBOX_ALL && sandbox_opaque(a) && os64_streq(frames_text_in(a,"x"),"h"),
          "csp sandbox: a frame its header sandboxes, with no attribute, is opaque and runs no script");
    check(frames_record_has("sandbox https://fixture.test/h.html") && frames_record_has(CSP_LINE),
          "csp sandbox: and the page's record says which response sandboxed it");
    check(b!=NULL && !(b->sandbox&WAY_SANDBOX_SCRIPTS) && (b->sandbox&WAY_SANDBOX_ORIGIN) &&
          os64_streq(frames_text_in(b,"x"),"null"),
          "csp sandbox: allow-same-origin on the attribute does not lift the header's refusal of an origin");
    /* The adversary's pages (kit breakout/, Chrome 159's rows in the
     * F3.19 brief): h_csp_only, no attribute and the header allowing
     * scripts, reaches neither its parent nor storage; d_cspunion2, an
     * attribute refusing an origin that the header would allow, stays
     * opaque. */
    Page *e=frames_of(&g.page,"e"), *u=frames_of(&g.page,"u");
    check(e!=NULL && sandbox_opaque(e) && os64_streq(frames_text_in(e,"x"),"null|SecurityError|SecurityError"),
          "csp sandbox: a frame whose header alone allows scripts reaches neither its parent nor storage");
    check(u!=NULL && (u->sandbox&WAY_SANDBOX_ORIGIN) && sandbox_opaque(u) && os64_streq(frames_text_in(u,"x"),"null"),
          "csp sandbox: a header cannot lift what the attribute refuses: the frame stays opaque");
    Page *kid=b!=NULL ? frames_of(b,"kid") : NULL;
    check(kid!=NULL && kid->sandbox==b->sandbox && kid->frame_origin.opaque,
          "csp sandbox: a frame in a document its header sandboxed has that document's word");
    (void)frames_js("document.getElementById('a').src='p.html'");
    frames_scripts_settle();
    a=frames_of(&g.page,"a");
    check(a!=NULL && os64_streq(a->way.url,"https://fixture.test/p.html") && a->sandbox==0 && !a->frame_origin.opaque,
          "csp sandbox: the frame's next document, sent no header, is not sandboxed");
    frames_load_drop();
}

/* THE WAYS ENTER'S IMPLICIT SUBMISSION ENDS (yonder.c implicit_run), with
 * allow-forms and without: what the document hears, Chrome 159's rows (kit
 * frames-f3/click c4_sbx.html, reports/chrome-c4sbx-20261226-173053) but
 * for the capture's two method=dialog ones. The two rows whose listener
 * takes the button out of its form are HTML's rule, not captured. A
 * sandbox without allow-forms refuses the submission alone, before it is
 * validated, so the default button hears its click there and one its
 * listener made a reset button resets. In a page its response sandboxes
 * and, with frames on, in a frame its attribute does. The refusal is one
 * line on the record, said at the form's door too for a form that would not
 * have submitted (two fields, a disabled default button), and not said of a
 * field or a button in no form, which has no submission to refuse; a reset
 * button in no form resets nothing. */
#define CSP_ENTER_BUTTON "<input type=submit id=s>"
#define CSP_ENTER_CLICK(js) "<script>document.getElementById('s').addEventListener('click',function(e){var s=e.target;" js "})</script>"
typedef struct {
    const char *name, *field, *rest, *form, *after;
    const char *forms, *none;   /* the events, with allow-forms and without */
    bool typed, refused;        /* a key typed first; the refusal said */
    const char *classic;        /* with allow-forms, where the Modern Web's
                                 * validation is off; NULL as `forms` */
} CspEnter;
static const CspEnter csp_enter_rows[] = {
    {"no button, an empty required field","required","","","","invalid f","",false,true,"submit F"},
    {"no button","value=v","","","","submit F","",false,true,NULL},
    {"no button, two fields","value=v","<input id=g name=g>","","","","",false,true,NULL},
    {"no button, a novalidate form","required","","novalidate","","submit F","",false,true,NULL},
    {"a button, an empty required field","required",CSP_ENTER_BUTTON,"","","click s|invalid f","click s",false,true,
     "click s|submit F"},
    {"a button","value=v",CSP_ENTER_BUTTON,"","","click s|submit F","click s",false,true,NULL},
    {"a formnovalidate button","required","<input type=submit id=s formnovalidate>","","","click s|submit F","click s",
     false,true,NULL},
    {"an image button","value=v","<input type=image alt=go id=s>","","","click s|submit F","click s",false,true,NULL},
    {"a disabled default button","value=v","<input type=submit id=s disabled><input type=submit id=t>","","","","",
     false,true,NULL},
    {"a reset button before it","value=v","<input type=reset id=r>" CSP_ENTER_BUTTON,"","","click s|submit F","click s",
     false,true,NULL},
    {"a click cancelled","value=v",CSP_ENTER_BUTTON,"",CSP_ENTER_CLICK("e.preventDefault()"),"click s","click s",
     false,false,NULL},
    {"a click that makes it a plain button","value=v",CSP_ENTER_BUTTON,"",CSP_ENTER_CLICK("s.type='button'"),"click s",
     "click s",false,false,NULL},
    {"a click that makes it a reset button","value=v",CSP_ENTER_BUTTON,"",CSP_ENTER_CLICK("s.type='reset'"),
     "click s|reset F","click s|reset F",false,false,NULL},
    {"a click that disables it","value=v",CSP_ENTER_BUTTON,"",CSP_ENTER_CLICK("s.setAttribute('disabled','')"),
     "click s","click s",false,false,NULL},
    {"a click that removes it","value=v",CSP_ENTER_BUTTON,"",CSP_ENTER_CLICK("s.remove()"),"click s","click s",
     false,false,NULL},
    {"a click that removes the field","value=v",CSP_ENTER_BUTTON,"",
     CSP_ENTER_CLICK("document.getElementById('f').remove()"),"click s|submit F","click s",false,true,NULL},
    {"an edited field, a button","value=v",CSP_ENTER_BUTTON,"","","change f|click s|submit F","change f|click s",
     true,true,NULL},
    {"an edited field, no button","value=v","","","","change f|submit F","change f",true,true,NULL},
    {"a field in no form","form=none",CSP_ENTER_BUTTON,"","","","",false,false,NULL},
    {"a click that takes it out of its form","value=v",CSP_ENTER_BUTTON,"",CSP_ENTER_CLICK("s.setAttribute('form','none')"),
     "click s","click s",false,false,NULL},
    {"a click that makes it a reset button in no form","value=v",CSP_ENTER_BUTTON,"",
     CSP_ENTER_CLICK("s.type='reset';s.setAttribute('form','none')"),"click s","click s",false,false,NULL},
};
static const char *csp_enter_page(const CspEnter *row) {
    static char html[2048];
    snprintf(html,sizeof(html),"<style>html,body{margin:0}input{display:block;width:100px;height:25px;margin:0;"
             "border:0}</style><p id=out style=position:absolute;left:300px;top:0></p>"
             "<form id=F action=/send %s><input id=f name=q %s>%s</form><script>"
             "['change','click','invalid','submit','reset'].forEach(function(t){document.addEventListener(t,function(e){"
             "if(t=='submit')e.preventDefault();if(t=='click'&&e.target.id=='f')return;"
             "var o=document.getElementById('out');o.textContent+=(o.textContent?'|':'')+t+' '+e.target.id},true)})"
             "</script>%s",row->form,row->field,row->rest,row->after);
    return html;
}
static void csp_enter_cases(const char *mode) {
    static const char *const line="FAILED sandbox: a form's submission (the sandbox has no allow-forms)";
    char what[300];
    for (int frame=0;frame<=(s_frames_switch ? 1 : 0);frame++)
        for (int classic=0;classic<2;classic++)
            for (int allow=0;allow<2;allow++)
                for (size_t i=0;i<sizeof(csp_enter_rows)/sizeof(csp_enter_rows[0]);i++) {
                    const CspEnter *row=&csp_enter_rows[i];
                    const char *want=!allow ? row->none : classic && row->classic ? row->classic : row->forms;
                    const char *heard="(no frame)";
                    bool settled=true;
                    if (frame) {
                        char html[2048];
                        fake_answer(NULL,"https://fixture.test/f.html",200,FI_HTML_TYPE,csp_enter_page(row));
                        snprintf(html,sizeof(html),FI_PARENT "<iframe id=a sandbox='allow-scripts%s' src=f.html></iframe>",
                                 allow ? " allow-forms" : "");
                        probe_modern_off=classic;
                        frames_load_page(html,"https://fixture.test/page",true);
                        probe_modern_off=false;
                        fi_settle();
                        fi_settle();
                    } else {
                        uint32_t word=WAY_SANDBOX_ALL & ~(WAY_SANDBOX_SCRIPTS|WAY_SANDBOX_AUTOMATIC|WAY_SANDBOX_ORIGIN);
                        csp_classic=classic;
                        csp_page(allow ? word & ~WAY_SANDBOX_FORMS : word,csp_enter_page(row));
                        csp_classic=false;
                        settled=csp_settled();
                        fi_view();
                    }
                    unsigned long before=frames_record_times(line);
                    if (frame) fi_ui_click(110,60); else fi_ui_click(50,12);
                    if (row->typed) fi_key('x');
                    fi_key('\r');
                    if (frame) fi_settle(); else (void)csp_settled();
                    unsigned long said=frames_record_times(line)-before;
                    Page *a=frame ? frames_of(&g.page,"a") : NULL;
                    if (!frame) heard=probe_text_of("out");
                    else if (a!=NULL) heard=frames_text_in(a,"out");
                    snprintf(what,sizeof(what),"csp sandbox (%s, %s, %s): Enter %s allow-forms, %s: hears [%s]%s",mode,
                             classic ? "classic" : "modern",frame ? "a frame" : "the page",allow ? "with" : "without",
                             row->name,want,!allow && row->refused ? ", refused in one line" : "");
                    bool ok=settled && heard!=NULL && os64_streq(heard,want) && !g.stream.active &&
                            said==(!allow && row->refused ? 1 : 0);
                    check(ok,what);
                    if (!ok) printf("%s: heard [%s], said %lu, stream %d\n",what,heard,said,g.stream.active);
                    if (frame) frames_load_drop(); else loop_drop();
                }
}

/* A CONTROL IN NO FORM, by each door a person has to it (yonder.c
 * form_refusal_say): a click on it, a key on it, Enter in a field; with the
 * Modern Web's input and without; in a document whose scripts run and in
 * one whose sandbox refuses them, though in a frame's case the page around
 * it runs its own; with allow-forms and without. A document whose scripts
 * run hears the button's click and nothing is said, since what it does is
 * theirs. In the other the status row says it belongs to no form, once.
 * Nothing is sent, and no refusal of the sandbox's is on the record, since
 * there is no submission to refuse. A reset or a plain button says nothing
 * anywhere. */
typedef struct {
    const char *name, *control;
    enum { CSP_CLICKED, CSP_KEYED, CSP_ENTERED } how;
    bool says;
} CspFormless;
static void csp_formless_cases(const char *mode) {
    static const CspFormless rows[]={
        {"a click on a submit button","<input type=submit id=s>",CSP_CLICKED,true},
        {"a click on a button element","<button id=s>b</button>",CSP_CLICKED,true},
        {"a click on an image button","<input type=image alt=go id=s>",CSP_CLICKED,true},
        {"a space on a submit button","<input type=submit id=s>",CSP_KEYED,true},
        {"Enter in a field","<input type=submit id=s>",CSP_ENTERED,true},
        {"a click on a reset button","<input type=reset id=s>",CSP_CLICKED,false},
        {"a click on a plain button","<input type=button id=s>",CSP_CLICKED,false},
    };
    static const char *const refused="FAILED sandbox: a form's submission (the sandbox has no allow-forms)";
    char what[300];
    for (int frame=0;frame<=(s_frames_switch ? 1 : 0);frame++)
        for (int classic=0;classic<2;classic++)
            for (int allow=0;allow<2;allow++)
                for (int scripted=0;scripted<2;scripted++)
                    for (size_t i=0;i<sizeof(rows)/sizeof(rows[0]);i++) {
                        const CspFormless *row=&rows[i];
                        /* The root's own click under the Modern Web's input
                         * says nothing there: DEBTS.md's row. */
                        if (!frame && !classic && !scripted && row->how==CSP_CLICKED && row->says) continue;
                        char child[1024], html[1024];
                        snprintf(child,sizeof(child),"<style>html,body{margin:0}input,button{display:block;width:100px;"
                                 "height:25px;margin:0;border:0;padding:0}</style>"
                                 "<p id=out style=position:absolute;left:300px;top:0></p><input id=f name=q value=v>%s"
                                 "<script>addEventListener('click',function(e){if(e.target.id=='s')"
                                 "document.getElementById('out').textContent+='c'})</script>",row->control);
                        if (frame) {
                            fake_answer(NULL,"https://fixture.test/f.html",200,FI_HTML_TYPE,child);
                            snprintf(html,sizeof(html),FI_PARENT "<iframe id=a sandbox='%s%s' src=f.html></iframe>",
                                     scripted ? "allow-scripts" : "",allow ? " allow-forms" : "");
                            probe_modern_off=classic;
                            frames_load_page(html,"https://fixture.test/page",true);
                            probe_modern_off=false;
                            fi_settle();
                            fi_settle();
                        } else {
                            uint32_t word=WAY_SANDBOX_ALL & ~WAY_SANDBOX_ORIGIN;
                            if (scripted) word&=~(WAY_SANDBOX_SCRIPTS|WAY_SANDBOX_AUTOMATIC);
                            if (allow) word&=~WAY_SANDBOX_FORMS;
                            csp_classic=classic;
                            csp_page(word,child);
                            csp_classic=false;
                            (void)csp_settled();
                            fi_view();
                            forms_place();
                        }
                        unsigned long before=probe_reasons_said;
                        int asked=nfake_requests;
                        int32_t x=frame ? 110 : 50, y=frame ? 60 : 12;
                        fi_ui_click(x,row->how==CSP_CLICKED ? y+25 : y);
                        if (row->how==CSP_KEYED) { fi_key('\t'); fi_key(' '); }
                        if (row->how==CSP_ENTERED) fi_key('\r');
                        if (frame) fi_settle(); else (void)csp_settled();
                        unsigned long said=probe_reasons_said-before, want=row->says && !scripted ? 1 : 0;
                        Page *a=frame ? frames_of(&g.page,"a") : &g.page;
                        const char *heard=a==NULL ? "(no frame)" : frame ? frames_text_in(a,"out") : probe_text_of("out");
                        bool row_says=status_says(os64_page_reason_name(OS64_PAGE_REASON_NO_FORM));
                        snprintf(what,sizeof(what),"csp sandbox (%s, %s, %s): %s in no form, %s allow-forms, where scripts "
                                 "%s: %s",mode,classic ? "classic" : "modern",frame ? "a frame" : "the page",row->name,
                                 allow ? "with" : "without",scripted ? "run" : "do not run",
                                 want ? "says it belongs to no form, once" : "says nothing");
                        bool ok=heard!=NULL && os64_streq(heard,scripted && row->how!=CSP_ENTERED ? "c" : "") &&
                                said==want && row_says==(want!=0) && frames_record_times(refused)==0 &&
                                nfake_requests==asked && !g.stream.active;
                        check(ok,what);
                        if (!ok) printf("%s: heard [%s], said %lu, the row [%s]\n",what,heard,said,g.status_text);
                        if (frame) frames_load_drop(); else loop_drop();
                    }
}

/* The same click where the frame runs no scripts of its own and the page
 * around it listens to it: the click goes through the frame's binding,
 * which has nothing to report of a button in no form, and it is said there
 * too, once. A required field left empty, in a form of the frame's, is the
 * binding's to report, and this door says nothing of it. The Modern Web's
 * DOM alone: the classic one gives the page no way into the frame. */
static void csp_formless_heard_cases(const char *mode) {
    char what[300], html[2048];
    if (!s_frames_switch) return;
    for (int allow=0;allow<2;allow++)
        for (int form=0;form<2;form++) {
            fake_answer(NULL,"https://fixture.test/f.html",200,FI_HTML_TYPE,form
                ? "<style>html,body,form{margin:0}input{display:block;width:100px;height:25px;margin:0;border:0;padding:0}"
                  "</style><form><input name=q required><input type=submit id=s></form>"
                : "<style>html,body{margin:0}input{display:block;width:100px;height:25px;margin:0;border:0;padding:0}"
                  "</style><input name=q value=v><input type=submit id=s>");
            snprintf(html,sizeof(html),FI_PARENT "<iframe id=a sandbox='allow-same-origin%s' src=f.html></iframe>",
                     allow ? " allow-forms" : "");
            frames_load_page(html,"https://fixture.test/page",true);
            fi_settle();
            fi_settle();
            check(frames_js("document.getElementById('a').contentDocument.addEventListener('click',()=>L('c'))"),
                  "csp sandbox: the page listens to a click in its frame");
            unsigned long before=probe_reasons_said;
            fi_ui_click(110,85);
            fi_settle();
            unsigned long said=probe_reasons_said-before;
            bool row_says=status_says(os64_page_reason_name(OS64_PAGE_REASON_NO_FORM));
            snprintf(what,sizeof(what),"csp sandbox (%s): a click on a submit button in %s, %s allow-forms, in a frame "
                     "without scripts that the page listens to: %s",mode,form ? "a form" : "no form",
                     allow ? "with" : "without",form ? "the door says nothing" : "says it belongs to no form, once");
            bool ok=probe_text_is("out","c") && row_says==!form && said==(form ? 0u : 1u);
            check(ok,what);
            if (!ok) printf("%s: heard [%s], said %lu, the row [%s]\n",what,probe_text_of("out"),said,g.status_text);
            frames_load_drop();
        }
}

/* MIXED CONTENT FROM A PAGE ITS RESPONSE REFUSES AN ORIGIN (Mixed Content
 * § 4.3): judged by its address, as Blink judges an opaque origin by the
 * one it was made from, so an https page prohibits its sheet's, its
 * picture's, its frame's and its scripts' http requests as it did with no
 * word, though their origin is opaque; an http page does not, the control.
 * Its sheet and picture are asked for both ways, its frame and scripts with
 * frames on (with frames off it runs none and loads no frame). */
static void csp_root_mixed_cases(const char *mode) {
    char what[240];
    for (int https=1;https>=0;https--) {
        const char *url=https ? "https://fixture.test/final" : "http://fixture.test/final";
        const char *says=https ? "prohibits" : "does not prohibit";
        /* Its sheet, asked for as it parses (the page then waits for it). */
        csp_page_at(url,WAY_SANDBOX_ALL & ~WAY_SANDBOX_SCRIPTS,"<link rel=stylesheet href=http://plain.test/s.css>");
        bool settled=csp_settled();
        const yonder_sheet_job_t *sheet=frames_sheet_job("plain.test/s.css");
        snprintf(what,sizeof(what),"csp sandbox (%s): an %s page its response refuses an origin %s its sheet's http "
                 "request, made as an opaque origin",mode,https ? "https" : "http",says);
        check(settled && sheet!=NULL && sheet->request.origin.opaque && sheet->request.prohibits_mixed==(https==1),what);
        loop_drop();

        /* Its picture, frame and script, on the page arrived with that word. */
        int before=nrequest_jobs;
        probe_sandbox=WAY_SANDBOX_ALL & ~WAY_SANDBOX_SCRIPTS;
        frames_load_page("<img crossorigin=anonymous src=http://plain.test/p.png width=10 height=10>"
                         "<iframe id=f src=http://plain.test/f.html></iframe>"
                         "<script>fetch('http://plain.test/x')</script>",url,s_frames_switch);
        probe_sandbox=0;
        pictures_start(&g.page);
        const yonder_picture_job_t *pic=frames_picture_out();
        snprintf(what,sizeof(what),"csp sandbox (%s): and %s its picture's",mode,says);
        check(pic!=NULL && os64_streq(pic->url,"http://plain.test/p.png") && pic->prohibits_mixed==(https==1),what);
        if (pic!=NULL) {
            /* Run and reaped as the pool would (picture.c carries the
             * flag into the fetch's request): an https page's refuses
             * before it dials, an http page's asks. */
            int asked=nfake_requests;
            yonder_picture_job_t *job=pool_work.job;
            os64_work_id_t id=pool_work_id;
            memset(&pool_work,0,sizeof(pool_work));
            void *out=NULL;
            (void)yonder_picture_run(job,NULL,NULL,&out);
            snprintf(what,sizeof(what),"csp sandbox (%s): its picture's fetch is %s",mode,
                     https ? "refused before any request" : "asked");
            check((nfake_requests==asked)==(https==1),what);
            reaped(id,job,out);
        }
        if (s_frames_switch) {
            frames_turn();
            (void)frames_load_turn();   /* the frame's trip asked for, not landed */
            (void)script_turn();
            const yonder_fetch_job_t *asked=NULL;
            for (int i=before;i<nrequest_jobs;i++)
                if (os64_streq(request_jobs[i].job->url,"http://plain.test/x")) asked=request_jobs[i].job;
            snprintf(what,sizeof(what),"csp sandbox (frames on): and %s its script's fetch",says);
            check(asked!=NULL && asked->request.origin.opaque && asked->request.prohibits_mixed==(https==1),what);
            const yonder_trip_t *frame=NULL;
            for (int i=0;i<nframe_jobs;i++)
                if (os64_streq(frame_jobs[i].job->url,"http://plain.test/f.html")) frame=frame_jobs[i].job;
            snprintf(what,sizeof(what),"csp sandbox (frames on): and %s its frame's load, which its chain cannot say",
                     says);
            check(frame!=NULL && frame->frame->n==1 && frame->frame->chain[0].opaque &&
                  frame->frame->prohibits_mixed==(https==1),what);
        }
        frames_load_drop();
    }
}

/* A WORKER OF A PAGE ITS RESPONSE REFUSES AN ORIGIN (frames on: with frames
 * off the page runs no script): one of its address is refused, since an
 * opaque origin is no worker's script's (libdom worker.c script_allowed),
 * and a data: one runs in an opaque origin of its own, its http fetch
 * prohibited as the page's are (request_prohibits_mixed). */
static void csp_root_worker_case(void) {
    if (!s_frames_switch) return;
    fake_fetch_reset();
    probe_sandbox=WAY_SANDBOX_ALL & ~WAY_SANDBOX_SCRIPTS;
    workers_page("<p id=out>-</p><script>var r;try{new Worker('w.js');r='made'}catch(e){r=e.name}"
                 "var w=new Worker('data:text/javascript,0');"
                 "w.onmessage=function(e){document.getElementById('out').textContent=r+' '+e.data}</script>");
    probe_sandbox=0;
    check(script_land("data:text/javascript,0",
                      "fetch('http://plain.test/w').then(function(){postMessage(self.origin+' got')},"
                      "function(){postMessage(self.origin+' refused')})"),
          "csp sandbox (frames on): a data: worker is the only one its page may start, and it starts");
    const yonder_fetch_job_t *asked=NULL;
    for (int i=0;i<200000 && asked==NULL;i++) {
        windows_turn(); workers_turn();
        for (int k=0;k<nrequest_jobs;k++)
            if (os64_streq(request_jobs[k].job->url,"http://plain.test/w")) asked=request_jobs[k].job;
        if (asked==NULL) link_nap();
    }
    check(asked!=NULL && asked->request.origin.opaque && asked->request.prohibits_mixed,
          "csp sandbox (frames on): the worker's http fetch is made as an opaque origin, prohibited mixed content");
    check(workers_request_land("/w") && workers_settle() && csp_out_is("SecurityError null refused","worker"),
          "csp sandbox (frames on): its page cannot start a worker of its address; the data: one's origin is null "
          "and its fetch is refused");
    workers_page_drop();
    fake_fetch_reset();
}

/* A classic src script of a page whose response's word refuses it an
 * origin (allow-scripts, frames on: with frames off it runs none) is asked
 * as its opaque origin, naming no Referer (script_fetch, script_requester);
 * with allow-same-origin, as its tuple, naming it. */
static void csp_root_src_script_case(void) {
    if (!s_frames_switch) return;
    char what[200];
    for (int same=0;same<2;same++) {
        uint32_t word=WAY_SANDBOX_ALL & ~(WAY_SANDBOX_SCRIPTS|WAY_SANDBOX_AUTOMATIC);
        if (same) word&=~WAY_SANDBOX_ORIGIN;
        csp_page(word,"<p id=out>-</p><script src=/s.js></script>");
        const yonder_script_job_t *job=NULL;
        for (int i=0;i<200 && job==NULL;i++) {
            (void)script_turn();
            for (int k=0;k<nscript_jobs;k++)
                if (os64_streq(script_jobs[k].job->url,"http://fixture.test/s.js")) job=script_jobs[k].job;
            if (job==NULL) (void)loop_settle();
        }
        /* Asked before its binding is made, as the page's own opaque
         * identity, which the binding is then given: the page still on its
         * stream, its parse waiting for the script. */
        way_origin_t own;
        page_origin(g.stream.active ? &g.stream.page : &g.page,&own);
        snprintf(what,sizeof(what),"csp sandbox (frames on): its src script is asked %s",
                 same ? "as its tuple, naming it" : "as its page's opaque origin, naming no Referer");
        check(job!=NULL && (same ? !job->hooks.metadata.origin.opaque &&
                                   os64_streq(job->hooks.metadata.origin.host,"fixture.test") &&
                                   os64_streq(job->hooks.referrer,"http://fixture.test/final")
                                 : job->hooks.metadata.origin.opaque && own.id!=0 &&
                                   way_origin_same(&job->hooks.metadata.origin,&own) &&
                                   job->hooks.referrer[0]=='\0'),what);
        if (job!=NULL) (void)script_land("/s.js","0");
        (void)csp_settled();
        loop_drop();
    }
}

/* A media element of a page whose response's word refuses it an origin asks
 * as the opaque origin its scripts' requests ask as, and names no Referer,
 * even for a sound at its own address; with the word gone, the same page's
 * asks as its tuple and names itself. Its mixed content is judged as its
 * scripts' is: an https page refuses http media sandboxed or not (by the
 * prohibition its request carries, or by its tuple origin), and an http
 * page refuses none. Refused is what way_main_fetch answers, at the first
 * hop and at a redirect's, from the two facts the media request carries
 * (media.c hands both to each loader job: the media threads host's origin
 * case). With frames
 * off a sandboxed page runs no scripts and so has no binding to open a
 * media session from. */
static bool csp_media_refuses(const char *first, const char *then) {
    way_request_t r; memset(&r,0,sizeof(r));
    r.origin=fake_media_origin; r.prohibits_mixed=fake_media_prohibits_mixed;
    r.mode=WAY_MODE_CORS; r.credentials=WAY_CREDENTIALS_SAME_ORIGIN; r.redirect=WAY_REDIRECT_FOLLOW;
    os64_strcopy(r.method,sizeof(r.method),"GET");
    way_request_start(&r,first);
    way_refusal_t why;
    if (way_main_fetch(&r,first,&why)==WAY_HOP_REFUSED) return why==WAY_REFUSE_MIXED;
    if (then==NULL) return false;
    bool drop;
    if (way_redirect_follow(&r,302,first,then,&drop)!=WAY_FOLLOW_GO) return false;
    return way_main_fetch(&r,then,&why)==WAY_HOP_REFUSED && why==WAY_REFUSE_MIXED;
}
static void csp_root_media_case(const char *mode) {
    char what[240];
    for (int secure=1; secure>=0; secure--)
        for (int sandboxed=1; sandboxed>=0; sandboxed--) {
            const char *page=secure ? "https://fixture.test/page" : "http://fixture.test/page";
            const char *sound=secure ? "https://fixture.test/a.mp3" : "http://fixture.test/a.mp3";
            char html[256];
            snprintf(html,sizeof(html),"<!doctype html><audio crossorigin=anonymous preload=auto src=%s></audio>"
                     "<script>document.querySelector('audio').load()</script>",sound);
            fake_media_on=true; fake_media_opens=0;
            probe_sandbox=sandboxed ? WAY_SANDBOX_ALL & ~WAY_SANDBOX_SCRIPTS : 0;
            probe_url=secure ? NULL : page;
            probe_page(html, true);
            probe_sandbox=0; probe_url=NULL;
            for (int i=0;i<8;i++) { now_ms+=300; script_turn(); players_ask_run(); media_turn(); }
            bool opened=fake_media_opens>0 && os64_streq(fake_media_url,sound);
            /* http media, and a redirect to it from a trustworthy http
             * address (an https one's is refused as a downgrade whatever
             * the page, way_redirect_follow), each refused as mixed. */
            bool refuses=opened && csp_media_refuses("http://plain.test/a.mp3",NULL);
            bool redirect=opened && csp_media_refuses("http://127.0.0.1/a.mp3","http://plain.test/a.mp3");
            const char *scheme=secure ? "https" : "http";
            if (sandboxed && !s_frames_switch) {
                snprintf(what,sizeof(what),"csp sandbox (%s): a sandboxed %s page runs no scripts, so opens no media "
                         "session",mode,scheme);
                check(!opened,what);
            } else if (sandboxed) {
                snprintf(what,sizeof(what),"csp sandbox (%s): a sandboxed %s page's <audio crossorigin> of its own "
                         "address asks as an opaque origin, naming no Referer, and %s http media and a redirect to it",mode,scheme,
                         secure ? "refuses" : "does not refuse");
                check(opened && fake_media_origin.opaque && fake_media_referrer[0]=='\0' && refuses==(bool)secure &&
                      redirect==(bool)secure,what);
            } else {
                snprintf(what,sizeof(what),"csp sandbox (%s): an unsandboxed %s page's <audio> asks as its tuple, names "
                         "its address, and %s http media and a redirect to it",mode,scheme,
                         secure ? "refuses" : "does not refuse");
                check(opened && !fake_media_origin.opaque && os64_streq(fake_media_origin.host,"fixture.test") &&
                      os64_streq(fake_media_referrer,page) && refuses==(bool)secure && redirect==(bool)secure,what);
            }
            probe_drop();
            fake_media_on=false;
        }
}

/* The downloads folder and each folder above it, made in the fake file
 * system for a Save dialog's ask; the count to put nfake_dirs back to after
 * it. */
static int csp_downloads_folder(void) {
    int dirs=nfake_dirs;
    char folder[256];
    (void)yonder_settings_saved_downloads(folder,sizeof(folder));
    for (char *at=folder+1;;at++)
        if (*at=='/' || *at=='\0') {
            char was=*at; *at='\0';
            if (!fake_is_dir(folder) && nfake_dirs<16) snprintf(fake_dirs[nfake_dirs++],256,"%s",folder);
            *at=was;
            if (was=='\0') break;
        }
    return dirs;
}

/* The Save dialog's yes to the question up, played as downloads_turn plays
 * it: the download's job, handed to door_submit (the caller puts
 * pool_submit_hook back), or NULL when nothing was asked. */
static const yonder_download_job_t *csp_download_yes(void) {
    pool_submit_hook=door_submit;
    door_download=NULL;
    if (s_ask.url==NULL) return NULL;
    char *url=s_ask.url, *referrer=s_ask.referrer;
    s_ask.url=s_ask.referrer=NULL;
    download_start(url,referrer,s_ask.policy,&s_ask.asked,"/home/downloads/f.txt",false,NULL);
    return door_download;
}

/* A NAVIGATION ANSWERED WITH AN ATTACHMENT, which a page's script asked for:
 * the download is fetched again, asked as the trip was (the page's, not a
 * person's: no Sec-Fetch-User) and from the trip's origin, opaque for a
 * page its response refuses an origin, so its site is worked out at the hop
 * as Chrome 159's one request is (f319 t_att_sa: cross-site, no Referer;
 * t_att_plain: same-origin, the page named); never as the browser's own
 * ask (WAY_SITE_NONE), whatever its Referer names. Frames on:
 * with frames off a sandboxed page runs no script. */
static void csp_root_attachment_case(void) {
    if (!s_frames_switch) return;
    char what[220];
    for (int same=0;same<2;same++) {
        uint32_t word=WAY_SANDBOX_ALL & ~(WAY_SANDBOX_SCRIPTS|WAY_SANDBOX_AUTOMATIC);
        if (same) word&=~WAY_SANDBOX_ORIGIN;
        csp_page(word,"<script>setTimeout(function(){location.href='/f.txt'},0)</script>");
        bool settled=csp_settled();
        yonder_trip_t *t=fnav_trip();
        bool tripped=settled && t!=NULL && os64_streq(t->url,"http://fixture.test/f.txt");
        int dirs=csp_downloads_folder();
        if (tripped) {
            yonder_verdict_t v; memset(&v,0,sizeof(v));
            v.fetch=OS64_FETCH_OK;
            os64_strcopy(v.reason,sizeof(v.reason),"That is no page: a file");
            v.offer.file=v.offer.attachment=true;
            os64_strcopy(v.offer.url,sizeof(v.offer.url),"http://fixture.test/f.txt");
            os64_strcopy(v.offer.type,sizeof(v.offer.type),"text/plain");
            os64_strcopy(v.offer.disposition,sizeof(v.offer.disposition),"attachment");
            yonder_mail_post_verdict(g.stream.mail,&v);
            (void)loop_settle();
        }
        nfake_dirs=dirs;
        os64_work_id_t (*was)(const os64_work_t *)=pool_submit_hook;
        int32_t row=s_ndownloads;
        const yonder_download_job_t *job=csp_download_yes();
        const way_metadata_t *m=job!=NULL ? &job->hooks.metadata : NULL;
        snprintf(what,sizeof(what),"csp sandbox (frames on): an attachment its script navigated to is fetched as the "
                 "page's ask, %s",same ? "from its tuple, naming it" : "from an opaque origin, naming no Referer");
        check(tripped && m!=NULL && m->site!=WAY_SITE_NONE && !m->activation &&
              (same ? !m->origin.opaque && os64_streq(m->origin.host,"fixture.test") &&
                      os64_streq(job->hooks.referrer,"http://fixture.test/final")
                    : m->origin.opaque && job->hooks.referrer[0]=='\0'),what);
        if (m==NULL || m->site==WAY_SITE_NONE)
            printf("csp sandbox: %s: tripped %d job %d site %d\n",what,tripped,job!=NULL,m!=NULL ? (int)m->site : -1);
        if (door_download!=NULL) yonder_download_release(door_download,NULL);
        while (s_ndownloads>row) download_forget(s_ndownloads-1);
        pool_submit_hook=was;
        fnav_trip_drop();
        loop_drop();
    }
}

/* A person's Save of a link on a page whose response's word refuses it an
 * origin is asked as a link that page follows is: no Referer, an opaque
 * origin, a person's (Sec-Fetch-User); the same page unsandboxed names
 * itself and asks as its tuple. The dialog's yes is played by handing the
 * question to download_start as downloads_turn does. */
static void csp_root_download_case(const char *mode) {
    char what[200];
    static const struct { bool sandboxed; way_policy_t word; } kSaves[]={
        {true,WAY_POLICY_UNSAID}, {false,WAY_POLICY_UNSAID}, {false,WAY_POLICY_NO_REFERRER}};
    for (size_t i=0;i<sizeof(kSaves)/sizeof(kSaves[0]);i++) {
        const bool sandboxed=kSaves[i].sandboxed;
        csp_page_at("https://fixture.test/page",sandboxed ? WAY_SANDBOX_ALL : 0,"<p>a page</p>");
        bool settled=csp_settled();
        int dirs=csp_downloads_folder();
        download_ask_page("http://fixture.test/f.txt", kSaves[i].word);
        nfake_dirs=dirs;
        os64_work_id_t (*was)(const os64_work_t *)=pool_submit_hook;
        int32_t row=s_ndownloads;
        const yonder_download_job_t *job=csp_download_yes();
        if (sandboxed) {
            snprintf(what,sizeof(what),"csp sandbox (%s): a person's Save of its link names no Referer and asks as an "
                     "opaque origin, a person's",mode);
            check(settled && job!=NULL && job->hooks.referrer[0]=='\0' && job->hooks.metadata.origin.opaque &&
                  job->hooks.metadata.activation,what);
        } else {
            snprintf(what,sizeof(what),"csp sandbox (%s): unsandboxed, the same Save names the page and asks as its "
                     "tuple",mode);
            check(settled && job!=NULL && os64_streq(job->hooks.referrer,"https://fixture.test/page") &&
                  !job->hooks.metadata.origin.opaque && os64_streq(job->hooks.metadata.origin.host,"fixture.test") &&
                  job->hooks.metadata.activation,what);
        }
        snprintf(what,sizeof(what),"csp sandbox (%s): a Save is asked under its element's word, else the page's",mode);
        check(job!=NULL && job->hooks.policy==way_policy_or(kSaves[i].word,WAY_POLICY_STRICT_ORIGIN_WHEN_CROSS_ORIGIN),
              what);
        if (door_download!=NULL) yonder_download_release(door_download,NULL);
        while (s_ndownloads>row) download_forget(s_ndownloads-1);
        pool_submit_hook=was;
        loop_drop();
    }
}

static void csp_sandbox_cases(void) {
    const char *mode=s_frames_switch ? "frames on" : "frames off";
    csp_root_cases(mode);
    csp_enter_cases(mode);
    csp_formless_cases(mode);
    csp_formless_heard_cases(mode);
    csp_root_door_cases(mode);
    csp_root_asks_cases(mode);
    csp_root_mixed_cases(mode);
    csp_root_worker_case();
    csp_root_blob_case();
    csp_root_src_script_case();
    csp_root_media_case(mode);
    csp_root_download_case(mode);
    csp_root_attachment_case();
    csp_frame_cases();
}
