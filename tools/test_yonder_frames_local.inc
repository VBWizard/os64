/* A FRAME GIVEN A DATA: OR BLOB: ADDRESS (IFRAME.md § data: and blob:
 * frames, F.12.7 and F.12.8): its document is read from memory at the ask,
 * no request; a data: one is of a new opaque origin, a blob: one of its
 * entry's; the entry is taken where the src is set or the iframe
 * connected (libdom's row) or at the navigation's ask, so a page that
 * revokes in the same script is still served; another origin's entry and a
 * body that is no page (a file: test_yonder_frame_files.inc) navigate
 * nothing and abort nothing; an entry gone
 * fails the frame, and so does a src longer than an address may be here.
 * Values are Chrome 159's (the frames-f3 kit's chrome_f316.txt, rows D and
 * B, and chrome_f316b.txt, rows C and W). With frames off no frame is
 * made. Included by test_yonder_scripts_host.c after the blob cases, whose
 * helpers it uses. */

/* What a data: or blob: document's own script writes into its element `r`:
 * its origin, scheme, whether its base is its address, its domain,
 * referrer and name, what reaching its parent's document, its storage and
 * its cookie answer, and whether it is a secure context. Double quotes
 * only, no `#` and no `%`, so it sits in a single-quoted attribute and in a
 * data: address alike. */
#define LOCAL_READER "<p id=r>-</p><script>function t(f){try{var v=f();return v===null?\"[null]\":" \
    "typeof v==\"object\"?\"obj\":\"[\"+v+\"]\"}catch(e){return \"!\"+e.name}}" \
    "document.getElementById(\"r\").textContent=[origin,location.protocol,document.baseURI===location.href," \
    "document.domain,document.referrer,name,t(function(){return parent.document})," \
    "t(function(){return localStorage}),t(function(){return document.cookie}),isSecureContext].join(\"|\")" \
    "</script>"
/* The same, as a page's script string (its end tag split). */
#define LOCAL_READER_JS "<p id=r>-</p><script>function t(f){try{var v=f();return v===null?\"[null]\":" \
    "typeof v==\"object\"?\"obj\":\"[\"+v+\"]\"}catch(e){return \"!\"+e.name}}" \
    "document.getElementById(\"r\").textContent=[origin,location.protocol,document.baseURI===location.href," \
    "document.domain,document.referrer,name,t(function(){return parent.document})," \
    "t(function(){return localStorage}),t(function(){return document.cookie}),isSecureContext].join(\"|\")" \
    "<\\/script>"
#define LOCAL_DATA_ANSWER "null|data:|true|||fa|!SecurityError|!SecurityError|!SecurityError|false"
#define LOCAL_BLOB_ANSWER "https://fixture.test|blob:|true|fixture.test||fb|obj|obj|[]|true"
/* A page script's maker of a blob: URL of `s`, typed text/html. */
#define LOCAL_MK "<script>function mk(s,t){return URL.createObjectURL(new Blob([s],{type:t===undefined?" \
    "'text/html':t}))}</script>"
#define LOCAL_GIF "R0lGODlhAQABAIAAAAAAAP///yH5BAEAAAAALAAAAAABAAEAAAIBRAA7"

static bool local_is(const char *got, const char *want, const char *what) {
    if (got!=NULL && os64_streq(got,want)) return true;
    printf("frames local %s: read [%s], wanted [%s]\n",what,got!=NULL ? got : "(none)",want);
    return false;
}
/* Whether `doc` holds an element named `tag`. */
static bool local_has_tag(const os64_html_document_t *doc, const char *tag) {
    if (doc==NULL) return false;
    for (os64_html_node_t *n=doc->document;n;n=(os64_html_node_t *)next_within(n,doc->document))
        if (n->kind==OS64_HTML_ELEMENT && os64_streq(n->name,tag)) return true;
    return false;
}
/* The `load` events each iframe heard, as LOCAL_COUNT counted them in the
 * page's `L`. The handler makes `L` itself: this host parses a page whole
 * before its scripts run (probe_page), so a markup iframe's load can come
 * before the page's first script. */
static const char *local_loads(void) {
    frames_scripts_settle();
    (void)frames_js("var L=window.L||{};document.getElementById('out').textContent=Object.keys(L).sort().map("
                    "function(k){return k+L[k]}).join(' ')");
    return frames_text_in(&g.page,"out");
}
#define LOCAL_COUNT(id) "onload=\"var C=window.L||(window.L={});C." id "=(C." id "||0)+1\""
/* The fake jar's answer by the address as libway's script door gives it:
 * the page's cookies to an http or https address, none to any other. */
static const char *local_web_cookies(const char *page_url, bool encrypted) {
    (void)encrypted;
    return strncmp(page_url,"http://",7)==0 || strncmp(page_url,"https://",8)==0 ? fake_cookie_read : "";
}

static void frames_local_cases(void) {
    if (!s_frames_switch) {
        frames_load_page("<p id=out>-</p><iframe id=a src='data:text/html," LOCAL_READER "'></iframe>",
                         "https://fixture.test/page",true);
        frames_turn();
        check(g.page.first_child==NULL && nframe_jobs==0,
              "frames local (frames off): a data: iframe has no Page and asks for nothing");
        frames_load_drop();
        return;
    }
    const char *html_type="Content-Type: text/html\r\n";
    char html[24576], code[2048], url[256];
    fake_cookie_answer=local_web_cookies;
    int dirs=csp_downloads_folder();

    /* D1p: a data: frame in the page's markup. Twice, the heap counted
     * after the first. Read from memory with no trip, of an opaque origin,
     * at its address, its referrer none, the page being https. */
    for (int pass=0;pass<2;pass++) {
        size_t before=live;
        frames_load_page(LOCAL_MK "<p id=out>-</p><iframe id=a name=fa " LOCAL_COUNT("a")
                         " src='data:text/html," LOCAL_READER "'></iframe>","https://fixture.test/page",true);
        frames_turn();
        Page *a=frames_of(&g.page,"a");
        check(a!=NULL && a->load!=NULL && a->load->memory && a->load->blob==NULL && a->load->bytes_len>0 &&
              a->load->head.body==WAY_BODY_HTML && a->load->state==FRAME_LOAD_QUEUED,
              "frames local: a data: frame's load is queued with its bytes decoded at the ask");
        frames_scripts_settle();
        check(nframe_jobs==0 && !frames_requested(a!=NULL ? a->way.url : ""),
              "frames local: a data: frame asks for nothing");
        check(local_is(frames_text_in(a,"r"),LOCAL_DATA_ANSWER,"D1p"),
              "frames local: a data: frame's document, of an opaque origin, with no referrer");
        check(a!=NULL && a->frame_memory && !a->frame_inherits && a->frame_origin.opaque &&
              strncmp(a->way.url,"data:text/html,",15)==0,
              "frames local: at its address, of its own opaque origin");
        check(local_is(local_loads(),"a1","D1p loads"),"frames local: its iframe hears one load");
        frames_load_drop();
        if (pass==1) check(live==before,"frames local: the page's drop returns the heap");
    }

    /* D2: set later on a born blank; D4: the page through its location;
     * D3: its own location, by its own script. */
    frames_load_page(LOCAL_MK "<p id=out>-</p><iframe id=a name=fa></iframe>","https://fixture.test/page",true);
    frames_scripts_settle();
    check(frames_js("document.getElementById('a').src='data:text/html," LOCAL_READER "'"),
          "frames local: the page sets a born blank's src to a data: address");
    frames_scripts_settle();
    check(local_is(frames_text_in(frames_of(&g.page,"a"),"r"),LOCAL_DATA_ANSWER,"D2"),
          "frames local: a data: src set later loads");
    check(frames_js("document.getElementById('a').contentWindow.location.href='data:text/html,<p id=x>by location</p>"
                    "<script>location.href=\"data:text/html,<p id=x>by itself</p>\"</script>'"),
          "frames local: the page sends the frame to a data: address by its location");
    frames_scripts_settle();
    check(os64_streq(frames_text_in(frames_of(&g.page,"a"),"x"),"by itself"),
          "frames local: a data: address by the page's location, then by the frame's own, loads");
    frames_load_drop();

    /* D10: nested in a cross-origin frame that says `origin`, its referrer
     * that frame's origin; D9sb: under a sandboxed one, none. */
    fake_answer(NULL,"https://other.test/f.html",200,html_type,
                "<meta name=referrer content=origin><iframe id=n name=fa src='data:text/html," LOCAL_READER "'></iframe>");
    frames_load_page("<p id=out>-</p><iframe id=a src=https://other.test/f.html></iframe>"
                     "<iframe id=s sandbox=allow-scripts srcdoc=\"<iframe id=n name=fa src='data:text/html,"
                     "<p id=r>-</p><script>document.getElementById(&quot;r&quot;).textContent=document.referrer+&quot;|&quot;+"
                     "origin</script>'></iframe>\"></iframe>","https://fixture.test/page",true);
    frames_scripts_settle();
    Page *nested=frames_of(frames_of(&g.page,"a"),"n");
    check(nested!=NULL && strncmp(frames_text_in(nested,"r"),"null|data:|true||https://other.test/|fa|",40)==0,
          "frames local: a data: frame in a cross-origin frame has that frame's origin for its referrer");
    check(local_is(frames_text_in(frames_of(frames_of(&g.page,"s"),"n"),"r"),"|null","D9sb"),
          "frames local: a data: frame under a sandboxed one has no referrer");
    frames_load_drop();

    /* D11: its types. text/plain a text document, image/gif an image
     * document; octet-stream navigates nothing and aborts nothing (and a
     * data: file is not saved); a data: address this browser does not read
     * fails the frame. */
    frames_load_page(LOCAL_MK "<p id=out>-</p><iframe id=t " LOCAL_COUNT("t") " src='data:text/plain,plain words'></iframe>"
                     "<iframe id=g " LOCAL_COUNT("g") " src='data:image/gif;base64," LOCAL_GIF "'></iframe>"
                     "<iframe id=o " LOCAL_COUNT("o") " src='data:text/html,<p id=x>kept</p>'></iframe>"
                     "<iframe id=b " LOCAL_COUNT("b") " src='data:text/html;base64,@@@@'></iframe>",
                     "https://fixture.test/page",true);
    frames_scripts_settle();
    check(frames_doc_text_has(frames_of(&g.page,"t")->way.doc,"plain words") &&
          local_has_tag(frames_of(&g.page,"t")->way.doc,"plaintext"),
          "frames local: a data: text/plain address is a text document");
    check(local_has_tag(frames_of(&g.page,"g")->way.doc,"img"),"frames local: a data: image/gif address is an image document");
    Page *bad=frames_of(&g.page,"b");
    check(bad!=NULL && bad->frame_failed &&
          frames_record_has("FAILED frame: failed (not a data: address this browser reads, or no memory to read it): "
                            "data:text/html;base64,@@@@"),
          "frames local: a data: address with bad base64 fails the frame, and the record says so");
    check(local_is(local_loads(),"b1 g1 o1 t1","D11 loads"),"frames local: each iframe heard one load");
    check(frames_js("document.getElementById('o').src='data:application/octet-stream,zz'"),
          "frames local: the page gives a frame an octet-stream data: address");
    frames_scripts_settle();
    Page *octet=frames_of(&g.page,"o");
    check(octet!=NULL && octet->load==NULL && !octet->frame_failed && os64_streq(frames_text_in(octet,"x"),"kept") &&
          frames_record_has("FAILED frame: a file, not saved (no address yonder saves from): "
                            "data:application/octet-stream,zz"),
          "frames local: a body that is no page navigates nothing, aborts nothing, and the record says so");
    check(local_is(local_loads(),"b1 g1 o1 t1","D11octet loads"),"frames local: and its iframe hears no load");
    frames_load_drop();

    /* Q1: a src longer than an address may be here fails the frame with
     * a line naming the bound, whatever its scheme. */
    {
        size_t n=(size_t)snprintf(html,sizeof(html),"<p id=out>-</p><iframe id=a src='data:text/html,<p id=x>");
        while (n<9000) n+=(size_t)snprintf(html+n,sizeof(html)-n,"long.");
        n+=(size_t)snprintf(html+n,sizeof(html)-n,"</p>'></iframe><iframe id=w src='https://fixture.test/");
        while (n<19000) n+=(size_t)snprintf(html+n,sizeof(html)-n,"long/");
        snprintf(html+n,sizeof(html)-n,"'></iframe>");
        frames_load_page(html,"https://fixture.test/page",true);
        frames_scripts_settle();
        Page *a=frames_of(&g.page,"a"), *w=frames_of(&g.page,"w");
        check(a!=NULL && a->frame_failed && w!=NULL && w->frame_failed && nframe_jobs==0 &&
              frames_record_count("FAILED frame: too-long-address: longer than the 8191 bytes an address may have here: ")==2,
              "frames local: a data: src and a web src past the address bound each fail with a line naming it");
        check(frames_js("var r=[];for(var id of ['a','w']){try{r.push(String(document.getElementById(id).contentDocument))}"
                        "catch(e){r.push(e.name)}}document.getElementById('out').textContent=r.join()") &&
              probe_text_is("out","null,null"),
              "frames local: and the page reads neither failed document");
        frames_load_drop();
    }

    /* B1, B2same: the page's blob, revoked in the same script as its src
     * was set: loaded from the entry taken then, of the page's origin, at
     * its address, its referrer none (the page is https), its storage the
     * page's, its cookie "" (chrome_f316b.txt C1). */
    for (int pass=0;pass<2;pass++) {
        size_t before=live;
        frames_load_page(LOCAL_MK "<p id=out>-</p><iframe id=b name=fb></iframe>"
                         "<script>var u=mk('" LOCAL_READER_JS "');document.getElementById('b').src=u;"
                         "URL.revokeObjectURL(u)</script>","https://fixture.test/page",true);
        frames_scripts_settle();
        Page *b=frames_of(&g.page,"b");
        check(local_is(frames_text_in(b,"r"),LOCAL_BLOB_ANSWER,"B2same"),
              "frames local: a blob: frame revoked in the same script loads, of the page's origin, reaching it");
        way_origin_t page;
        page_origin(&g.page,&page);
        check(b!=NULL && b->frame_memory && way_origin_same(&b->frame_origin,&page) &&
              strncmp(b->way.url,"blob:https://fixture.test/",26)==0 && nframe_jobs==0,
              "frames local: at its address, of its entry's origin, nothing requested");
        frames_load_drop();
        if (pass==1) check(live==before,"frames local: the blob: page's drop returns the heap");
    }

    /* C1: a blob: document's cookie reads "" and a write is dropped, the
     * page's own untouched: its door names the blob: address, which
     * libway's script door serves nothing and takes nothing for
     * (test_way_fetch_host.c, "a blob: document's script"), as the fake
     * jar here answers by local_web_cookies. */
    fake_cookie_set[0]='\0';
    frames_load_page(LOCAL_MK "<p id=out>-</p><iframe id=b></iframe><script>var u=mk('<p id=x>-</p><script>"
                     "var r=[document.cookie];document.cookie=\"w=blob\";r.push(document.cookie);"
                     "document.getElementById(\"x\").textContent=\"[\"+r.join(\"][\")+\"]\"<\\/script>');"
                     "document.getElementById('b').src=u</script>","https://fixture.test/page",true);
    frames_scripts_settle();
    check(local_is(frames_text_in(frames_of(&g.page,"b"),"x"),"[][]","C1") && os64_streq(fake_cookie_set,"w=blob") &&
          strncmp(fake_cookie_url,"blob:https://fixture.test/",26)==0,
          "frames local: a blob: document's cookie is its blob: address's, which reads \"\" and takes no write");
    check(frames_js("document.getElementById('out').textContent=document.cookie") &&
          probe_text_is("out","session=abc; theme=dark"),
          "frames local: the page's own cookie is the page's");
    frames_load_drop();

    /* B2before: revoked before the src was set: the frame fails. B2after:
     * loaded, revoked, then reloaded by its own location: the reload
     * fails. B2turn: revoked a turn after the src was set: loaded. */
    frames_load_page(LOCAL_MK "<p id=out>-</p><iframe id=p></iframe><iframe id=q></iframe><iframe id=t></iframe>"
                     "<script>var u=mk('<p id=x>before</p>');URL.revokeObjectURL(u);document.getElementById('p').src=u;"
                     "var v=mk('<p id=x>after</p>');document.getElementById('q').src=v;"
                     "var w=mk('<p id=x>turn</p>');document.getElementById('t').src=w;"
                     "setTimeout(function(){URL.revokeObjectURL(w)},0)</script>","https://fixture.test/page",true);
    frames_scripts_settle();
    Page *p=frames_of(&g.page,"p"), *q=frames_of(&g.page,"q");
    check(p!=NULL && p->frame_failed && frames_record_has("FAILED frame: failed (no blob of that address: never made, "
                                                          "or revoked): blob:https://fixture.test/"),
          "frames local: a blob: address revoked before the src was set fails the frame");
    check(os64_streq(frames_text_in(frames_of(&g.page,"t"),"x"),"turn"),
          "frames local: one revoked a turn later loads");
    check(q!=NULL && os64_streq(frames_text_in(q,"x"),"after") &&
          frames_js("URL.revokeObjectURL(v);document.getElementById('q').contentWindow.location.reload()"),
          "frames local: a loaded blob: frame's address revoked, then reloaded");
    frames_scripts_settle();
    q=frames_of(&g.page,"q");
    check(q!=NULL && q->frame_failed && !os64_streq(frames_text_in(q,"x"),"after"),
          "frames local: the reload takes the address again, and fails");
    frames_load_drop();

    /* The loads a born blank's iframe hears (chrome_f316.txt's loads
     * rows): its birth's, then the blob: document's (B2same), the failure's
     * (B2before), the failed reload's after the blob's (B2after), and none
     * for a body that is no page (B6octet). On a page that streams in, since
     * a born blank's load is heard at the parser's stop. */
    load_open(LOCAL_MK "<p id=out>-</p><iframe id=b " LOCAL_COUNT("b") "></iframe><iframe id=p " LOCAL_COUNT("p")
              "></iframe><iframe id=q " LOCAL_COUNT("q") "></iframe><iframe id=o " LOCAL_COUNT("o") "></iframe>"
              "<script>var e=function(i){return document.getElementById(i)};"
              "var u=mk('<p>same</p>');e('b').src=u;URL.revokeObjectURL(u);"
              "var v=mk('<p>before</p>');URL.revokeObjectURL(v);e('p').src=v;"
              "var w=mk('<p>after</p>');e('q').src=w;e('o').src=mk('zz','application/octet-stream');"
              "addEventListener('load',function(){URL.revokeObjectURL(w);e('q').contentWindow.location.reload();"
              "setTimeout(function(){var L=window.L||{};e('out').textContent=Object.keys(L).sort().map("
              "function(k){return k+L[k]}).join(' ')},50)})</script>");
    fload_settle();
    now_ms+=100;
    fload_settle();
    check(local_is(load_log(),"b2 o1 p2 q3","born loads"),
          "frames local: a born blank's iframe hears its birth's load, then its blob: document's or failure's, "
          "and nothing for a body that is no page");
    ff_forget();
    load_drop();

    /* A blob: address by the page's location, revoked in the same script:
     * the request carries the entry taken at its ask. */
    frames_load_page(LOCAL_MK "<p id=out>-</p><iframe id=a srcdoc='<p id=x>first</p>'></iframe>",
                     "https://fixture.test/page",true);
    frames_scripts_settle();
    check(frames_js("var u=mk('<p id=x>by location</p>');document.getElementById('a').contentWindow.location.href=u;"
                    "URL.revokeObjectURL(u)"),"frames local: the page sends a frame to a blob: address, then revokes it");
    frames_scripts_settle();
    check(os64_streq(frames_text_in(frames_of(&g.page,"a"),"x"),"by location"),
          "frames local: the location's request carries the entry it took");
    frames_load_drop();

    /* B3, B3gone: a same-origin frame's blob framed by the page; and its
     * maker removed first, which takes its URLs: the frame fails. */
    {
        static const char maker[]="<iframe id=m srcdoc=\"<p id=x>-</p><script>document.getElementById('x').textContent="
                                  "URL.createObjectURL(new Blob(['<p id=y>three</p>'],{type:'text/html'}))</script>\">"
                                  "</iframe><iframe id=b></iframe><p id=out>-</p>";
        frames_load_page(maker,"https://fixture.test/page",true);
        frames_scripts_settle();
        snprintf(url,sizeof(url),"%s",frames_text_in(frames_of(&g.page,"m"),"x"));
        snprintf(code,sizeof(code),"document.getElementById('b').src='%s'",url);
        check(strncmp(url,"blob:https://fixture.test/",26)==0 && frames_js(code),
              "frames local: the page frames a same-origin frame's blob");
        frames_scripts_settle();
        check(os64_streq(frames_text_in(frames_of(&g.page,"b"),"y"),"three"),"frames local: a same-origin frame's blob loads");
        frames_load_drop();
        frames_load_page(maker,"https://fixture.test/page",true);
        frames_scripts_settle();
        snprintf(url,sizeof(url),"%s",frames_text_in(frames_of(&g.page,"m"),"x"));
        snprintf(code,sizeof(code),"document.getElementById('m').remove();document.getElementById('b').src='%s'",url);
        check(frames_js(code),"frames local: the maker removed, then its blob framed");
        frames_scripts_settle();
        check(frames_of(&g.page,"b")->frame_failed,"frames local: a removed maker's blob fails the frame");
        frames_load_drop();
    }

    /* B4: a cross-origin frame's blob framed by the page: no navigation at
     * all, nothing aborted, no load, a line saying whose it is. B5sb: an
     * opaque maker's, the same. */
    fake_answer(NULL,"https://other.test/maker.html",200,html_type,
                "<p id=x>-</p><script>document.getElementById('x').textContent="
                "URL.createObjectURL(new Blob(['<p id=y>four</p>'],{type:'text/html'}))</script>");
    frames_load_page("<p id=out>-</p><iframe id=m src=https://other.test/maker.html></iframe>"
                     "<iframe id=s sandbox=allow-scripts srcdoc=\"<p id=x>-</p><script>"
                     "document.getElementById('x').textContent=URL.createObjectURL(new Blob(['<p id=y>five</p>'],"
                     "{type:'text/html'}))</script>\"></iframe>"
                     "<iframe id=b " LOCAL_COUNT("b") " srcdoc='<p id=y>shown</p>'></iframe>",
                     "https://fixture.test/page",true);
    frames_scripts_settle();
    const char *cross[2]={"m","s"};
    for (int i=0;i<2;i++) {
        snprintf(url,sizeof(url),"%s",frames_text_in(frames_of(&g.page,cross[i]),"x"));
        /* The src is set under the srcdoc, which navigates nothing; the
         * srcdoc's removal is the navigation to it. */
        snprintf(code,sizeof(code),"document.getElementById('b').src='%s';"
                                   "document.getElementById('b').removeAttribute('srcdoc')",url);
        check(strncmp(url,i==0 ? "blob:https://other.test/" : "blob:null/",i==0 ? 24 : 10)==0 && frames_js(code),
              i==0 ? "frames local: the page frames a cross-origin frame's blob"
                   : "frames local: the page frames a sandboxed frame's blob");
        frames_scripts_settle();
        char line[sizeof(url)+128];
        snprintf(line,sizeof(line),"FAILED frame: not navigated: %s names a blob of another origin than the "
                                   "document that asked",url);
        check(frames_record_has(line),i==0 ? "frames local: another origin's blob navigates nothing, and says so"
                                           : "frames local: an opaque maker's blob navigates nothing, and says so");
        if (i==0)
            check(frames_js("document.getElementById('b').srcdoc='<p id=y>shown</p>'"),"frames local: shown again");
        frames_scripts_settle();
    }
    Page *b=frames_of(&g.page,"b");
    check(b!=NULL && !b->frame_failed && b->load==NULL && os64_streq(frames_text_in(b,"y"),"shown"),
          "frames local: the frame keeps the document it showed");
    check(local_is(local_loads(),"b2","B4 loads"),
          "frames local: its iframe heard its srcdoc's two loads and nothing for either other origin's blob");
    /* B4 over a load still under way: the fetched document's load goes
     * on, and it is what the frame shows. */
    fake_answer(NULL,"https://fixture.test/slow.html",200,html_type,"<p id=y>slow</p>");
    s_frames_slow_url="https://fixture.test/slow.html";
    check(frames_js("var b=document.getElementById('b');b.removeAttribute('srcdoc');"
                    "b.src='https://fixture.test/slow.html'"),
          "frames local: the frame sent to a document that is slow to come");
    frames_scripts_settle();
    b=frames_of(&g.page,"b");
    FrameLoad *under_way=b!=NULL?b->load:NULL;
    snprintf(url,sizeof(url),"%s",frames_text_in(frames_of(&g.page,"m"),"x"));
    snprintf(code,sizeof(code),"document.getElementById('b').src='%s'",url);
    check(under_way!=NULL && frames_js(code),"frames local: another origin's blob asked while that load is under way");
    frames_scripts_settle();
    b=frames_of(&g.page,"b");
    check(b!=NULL && b->load==under_way,"frames local: another origin's blob aborts no load under way");
    s_frames_slow_url=NULL;
    frames_scripts_settle();
    b=frames_of(&g.page,"b");
    check(b!=NULL && os64_streq(frames_text_in(b,"y"),"slow"),"frames local: and the load under way arrives");
    /* The same answers at a frame's first navigation, its src set before
     * it is connected (chrome_f316.txt D11octet, B4: loads 0, about:blank):
     * an octet-stream data: address, another origin's blob. */
    snprintf(code,sizeof(code),
             "function mkf(id,src){var f=document.createElement('iframe');f.id=id;"
             "f.addEventListener('load',function(){var C=window.L||(window.L={});C[id]=(C[id]||0)+1});"
             "f.src=src;document.body.appendChild(f)}"
             "mkf('q','data:application/octet-stream,abc');mkf('r','%s')",url);
    check(frames_js(code),"frames local: two frames born with addresses that navigate nothing");
    frames_scripts_settle();
    Page *fq=frames_of(&g.page,"q"), *fr=frames_of(&g.page,"r");
    check(fq!=NULL && fr!=NULL && fq->load==NULL && fr->load==NULL && !fq->frame_failed && !fr->frame_failed &&
          os64_streq(fq->way.url,"about:blank") && os64_streq(fr->way.url,"about:blank"),
          "frames local: each born with an address that navigates nothing stays at about:blank");
    check(local_is(local_loads(),"b3","B4first loads"),"frames local: and neither iframe hears a load");
    frames_load_drop();

    /* B5nestsb: an opaque maker's blob framed by that maker: loaded, of a
     * new opaque origin, reaching nobody. B5data: a data: document's,
     * framed by it: the same. */
    frames_load_page("<p id=out>-</p><iframe id=s sandbox=allow-scripts srcdoc=\"<p>s</p><script>var f=document.createElement('iframe');"
                     "f.id='n';f.src=URL.createObjectURL(new Blob(['<p id=y>-</p><script>try{parent.document;"
                     "document.getElementById(&quot;y&quot;).textContent=&quot;reached&quot;}catch(e){"
                     "document.getElementById(&quot;y&quot;).textContent=origin+&quot; &quot;+e.name+&quot; &quot;+"
                     "document.referrer}<\\/script>'],{type:'text/html'}));document.body.appendChild(f)</script>\"></iframe>"
                     "<iframe id=d src='data:text/html,<p>d</p><script>var f=document.createElement(\"iframe\");f.id=\"n\";"
                     "f.src=URL.createObjectURL(new Blob([`<p id=y>-</p><script>try{parent.document;"
                     "document.getElementById(\"y\").textContent=\"reached\"}catch(e){"
                     "document.getElementById(\"y\").textContent=origin+\" \"+e.name+\" \"+document.referrer}<\\/script>`],"
                     "{type:\"text/html\"}));document.body.appendChild(f)</script>'></iframe>",
                     "https://fixture.test/page",true);
    frames_scripts_settle();
    Page *sn=frames_of(frames_of(&g.page,"s"),"n"), *dn=frames_of(frames_of(&g.page,"d"),"n");
    check(sn!=NULL && strncmp(sn->way.url,"blob:null/",10)==0 &&
          local_is(frames_text_in(sn,"y"),"null SecurityError ","B5nestsb"),
          "frames local: a sandboxed maker's blob in its own frame is of a new opaque origin, reaching nobody");
    check(dn!=NULL && strncmp(dn->way.url,"blob:null/",10)==0 &&
          local_is(frames_text_in(dn,"y"),"null SecurityError ","B5data"),
          "frames local: a data: document's blob in its own frame, the same");
    frames_load_drop();

    /* B6: by the entry's type. Plain and no type a text document, JSON and
     * XML too (kept: no viewer, no XML document), a picture an image
     * document, octet-stream nothing at all. B7: 8 MB, read in place. */
    frames_load_page(LOCAL_MK "<p id=out>-</p><iframe id=t></iframe><iframe id=n></iframe><iframe id=j></iframe>"
                     "<iframe id=x></iframe><iframe id=g></iframe><iframe id=o></iframe>"
                     "<iframe id=big></iframe><script>var e=function(i){return document.getElementById(i)};"
                     "e('t').src=mk('plain words','text/plain');"
                     "e('n').src=URL.createObjectURL(new Blob(['untyped words']));"
                     "e('j').src=mk('{\"json\":1}','application/json');e('x').src=mk('<a>xml</a>','text/xml');"
                     "e('g').src=URL.createObjectURL(new Blob([Uint8Array.from(atob('" LOCAL_GIF "'),"
                     "function(c){return c.charCodeAt(0)})],{type:'image/gif'}));"
                     "e('o').src=mk('zz','application/octet-stream');"
                     "e('big').src=mk('<p id=y>big</p>'+'x'.repeat(8*1024*1024))</script>",
                     "https://fixture.test/page",true);
    frames_scripts_settle();
    check(frames_doc_text_has(frames_of(&g.page,"t")->way.doc,"plain words") &&
          frames_doc_text_has(frames_of(&g.page,"n")->way.doc,"untyped words") &&
          frames_doc_text_has(frames_of(&g.page,"j")->way.doc,"{\"json\":1}") &&
          frames_doc_text_has(frames_of(&g.page,"x")->way.doc,"<a>xml</a>") &&
          local_has_tag(frames_of(&g.page,"t")->way.doc,"plaintext"),
          "frames local: text/plain, no type, application/json and text/xml are text documents");
    check(local_has_tag(frames_of(&g.page,"g")->way.doc,"img"),"frames local: image/gif is an image document");
    Page *o=frames_of(&g.page,"o");
    check(o!=NULL && os64_streq(o->way.url,"about:blank") && o->load==NULL && s_ask.url==NULL && o->line!=NULL &&
          o->line->blob!=NULL && frames_record_has(": application/octet-stream, not a page: "),
          "frames local: an octet-stream blob navigates nothing, asks nothing, and has the frame's line");
    check(os64_streq(frames_text_in(frames_of(&g.page,"big"),"y"),"big"),"frames local: an 8 MB blob loads");
    frames_load_drop();

    /* E: a document whose type names no encoding takes its parent's when
     * it is of the parent's origin (chrome_f316e.txt E1, E3, E4): a blob:
     * of the page's, UTF-8 as the page is; a data: one, and a blob: in a
     * sandbox without allow-same-origin, windows-1252; and a text/plain
     * blob: of the page's, as the page (E10, E12). Each holds C3 A9. */
    frames_load_page("<meta charset=utf-8>" LOCAL_MK "<p id=out>-</p><iframe id=b></iframe>"
                     "<iframe id=d src='data:text/html,<p id=y>%C3%A9'></iframe>"
                     "<iframe id=s sandbox></iframe><iframe id=t></iframe><script>"
                     "document.getElementById('b').src=mk('<p id=y>\\u00e9');"
                     "document.getElementById('s').src=mk('<p id=y>\\u00e9');"
                     "document.getElementById('t').src=mk('\\u00e9','text/plain')</script>",
                     "https://fixture.test/page",true);
    frames_scripts_settle();
    const char *eb=frames_text_in(frames_of(&g.page,"b"),"y"), *ed=frames_text_in(frames_of(&g.page,"d"),"y"),
               *es=frames_text_in(frames_of(&g.page,"s"),"y");
    check(eb!=NULL && strlen(eb)==2 && ed!=NULL && strlen(ed)==4 && es!=NULL && strlen(es)==4,
          "frames local: a blob: of the page's origin decodes as the page does; a data: or opaque one as windows-1252");
    Page *et=frames_of(&g.page,"t");
    check(et!=NULL && local_has_tag(et->way.doc,"plaintext") && frames_doc_text_has(et->way.doc,"\xc3\xa9") &&
          !frames_doc_text_has(et->way.doc,"\xc3\x83"),
          "frames local: a text/plain blob: of the page's origin decodes as the page does");
    frames_load_drop();

    /* A blob: src past the tree's bound is refused by the bounds and never
     * read: the entry libdom kept for it goes at the refusal. */
    char many[512];
    snprintf(many,sizeof(many),LOCAL_MK "<p id=out>-</p><div id=many></div><script>"
             "var d=document.getElementById('many');"
             "for(var i=0;i<%d;i++)d.appendChild(document.createElement('iframe'));"
             "var f=document.createElement('iframe');f.id='over';d.appendChild(f);f.src=mk('<p>over')</script>",
             WAY_FRAME_TREE_MAX);
    frames_load_page(many,"https://fixture.test/page",true);
    frames_scripts_settle();
    Page *overp=frames_of(&g.page,"over");
    const os64_html_node_t *over=overp!=NULL?overp->frame:NULL;
    const os64_html_attr_t *over_src=over!=NULL?os64_html_attr(over,"src"):NULL;
    os64_dom_blob_t *left=over_src!=NULL
        ? os64_dom_frame_blob_take(yonder_scripts_binding(page_realm(&g.page)),over,over_src->value) : NULL;
    check(over_src!=NULL && left==NULL && frames_record_has("too-many"),
          "frames local: a blob: frame the bounds refuse lets its kept entry go");
    os64_dom_blob_release(left);
    frames_load_drop();

    /* The about:blank a refused frame shows is under the policies its page
     * had when the address was asked for, not the ones a <meta> adds before
     * the frames' turn (TRUSTED_TYPES.md § 5.3). */
    for (int first=0;first<2;first++) {
        static const char kAdd[]="var m=document.createElement('meta');m.httpEquiv='Content-Security-Policy';"
                                 "m.content=\"require-trusted-types-for 'script'\";document.head.appendChild(m);";
        char page[1024];
        snprintf(page,sizeof(page),"<p id=out>-</p><div id=many></div><script>"
                 "var d=document.getElementById('many');"
                 "for(var i=0;i<=%d;i++)d.appendChild(document.createElement('iframe')).id='f'+i;"
                 "%sdocument.getElementById('f%d').src='other.html';%s</script>",
                 WAY_FRAME_TREE_MAX,first?kAdd:"",WAY_FRAME_TREE_MAX,first?"":kAdd);
        snprintf(many,sizeof(many),"f%d",WAY_FRAME_TREE_MAX);
        frames_load_page(page,"https://fixture.test/page",true);
        frames_scripts_settle();
        overp=frames_of(&g.page,many);
        check(overp!=NULL && overp->frame_failed && frames_record_has("too-many") &&
              way_csp_requires(overp->policies)==(first!=0),
              first ? "frames local: a refused frame has the policy its page had at the ask"
                    : "frames local: a refused frame has no policy its page got after the ask");
        frames_load_drop();
    }

    /* A srcdoc iframe that stands after a <meta> in a frame's document
     * before its first script makes the binding: it was inserted under the
     * meta's policy, which the binding hears only then. (None stands before
     * one: a policy's meta counts in the head alone.) */
    frames_load_page("<iframe id=o srcdoc=\"<meta http-equiv=Content-Security-Policy "
                     "content=&quot;require-trusted-types-for 'script'&quot;><iframe id=v srcdoc=y></iframe>"
                     "<script>1</script>\"></iframe>","https://fixture.test/page",true);
    frames_scripts_settle();
    Page *outer=frames_of(&g.page,"o");
    Page *asked=outer!=NULL?frames_of(outer,"v"):NULL;
    check(asked!=NULL && way_csp_requires(asked->policies),
          "frames local: an iframe after its frame's <meta> policy is born under it");
    frames_load_drop();

    /* B6gif's picture is the entry its navigation took: revoked in the
     * same script, and in a sandbox whose image document has an opaque
     * origin no take could answer, its picture is still served. */
    frames_load_page(LOCAL_MK "<p id=out>-</p><iframe id=g sandbox></iframe><script>"
                     "var u=URL.createObjectURL(new Blob([Uint8Array.from(atob('" LOCAL_GIF "'),"
                     "function(c){return c.charCodeAt(0)})],{type:'image/gif'}));"
                     "document.getElementById('g').src=u;URL.revokeObjectURL(u)</script>",
                     "https://fixture.test/page",true);
    frames_scripts_settle();
    Page *gp=frames_of(&g.page,"g");
    os64_dom_blob_t *seen=gp!=NULL?picture_blob(gp,gp->way.url):NULL;
    check(gp!=NULL && local_has_tag(gp->way.doc,"img") && gp->frame_origin.opaque &&
          seen!=NULL && os64_dom_blob_length(seen)==42,
          "frames local: a revoked blob's image document in a sandbox shows the entry its navigation took");
    os64_dom_blob_release(seen);
    frames_load_drop();

    /* A sandbox without allow-same-origin: the page's blob is of an opaque
     * origin there. */
    frames_load_page(LOCAL_MK "<p id=out>-</p><iframe id=b sandbox=allow-scripts></iframe><script>"
                     "document.getElementById('b').src=mk('<p id=x>-</p><script>document.getElementById(\"x\").textContent="
                     "origin<\\/script>')</script>","https://fixture.test/page",true);
    frames_scripts_settle();
    check(local_is(frames_text_in(frames_of(&g.page,"b"),"x"),"null","sandboxed blob"),
          "frames local: a blob: document a sandbox refuses an origin is opaque");
    frames_load_drop();

    /* The kept window: a same-origin blob arriving in a frame inserted
     * with it and touched keeps the window it was born with. */
    frames_load_page(LOCAL_MK "<p id=out>-</p>","https://fixture.test/page",true);
    check(frames_js("var f=document.createElement('iframe');f.id='a';f.src=mk('<p id=x>kb</p>');"
                    "document.body.appendChild(f);var w=f.contentWindow;w.expando='e1';window.kept=w"),
          "frames local: a frame inserted with a blob: address and touched");
    check(keep_is(keep_read(""),"true|e1|blob:https://fixture.test/"),
          "frames local: its same-origin blob document is shown in the window it was born with");
    frames_load_drop();

    /* The kept window takes the parent's encoding too: its parser is the
     * arrival's (os64_html_parser_for_arrival), which once dropped the
     * inherited charset, so a UTF-8 parent's unlabelled blob read C3 A9 as
     * two windows-1252 characters there (chrome_f316e.txt E1). */
    frames_load_page("<meta charset=utf-8>" LOCAL_MK "<p id=out>-</p>","https://fixture.test/page",true);
    check(frames_js("var f=document.createElement('iframe');f.id='a';f.src=mk('<p id=y>\\u00e9</p>');"
                    "document.body.appendChild(f);var w=f.contentWindow;w.expando='e1';window.kept=w"),
          "frames local: a frame inserted with a non-ASCII blob: address and touched");
    const char *kept_e=keep_read("");
    const char *kept_y=frames_text_in(frames_of(&g.page,"a"),"y");
    check(keep_is(kept_e,"true|e1|blob:https://fixture.test/") && kept_y!=NULL && os64_streq(kept_y,"\xc3\xa9"),
          "frames local: a kept window's unlabelled blob: of the page's origin decodes as the UTF-8 page does");
    frames_load_drop();

    /* chrome_f316_spell.txt: a blob: src in any spelling the URL parser
     * reads as one, set on a connected frame (set) or before its insertion
     * (ins) and revoked in the same script, shows the document, since
     * libdom takes the entry by the address resolved as the navigation
     * resolves it. Revoked before the src is set, nothing kept it (late). */
    static const struct { const char *row, *js; } spells[] = {
        {"plain", "u"}, {"upper", "'BLOB:'+u.slice(5)"}, {"mixed", "'bLoB:'+u.slice(5)"}, {"lead", "'  '+u"},
        {"trail", "u+'  '"}, {"leadc0", "'\\x01\\x1f'+u"}, {"tab", "'bl\\tob:'+u.slice(5)"},
        {"nl", "'bl\\nob:'+u.slice(5)"}, {"cr", "'b\\rlob:'+u.slice(5)"}, {"tabafter", "'blob:\\t'+u.slice(5)"},
    };
    static const char *const spell_modes[] = {"set", "ins"};
    char spell_js[8192];
    size_t spell_n = (size_t)snprintf(spell_js, sizeof(spell_js), "var h=document.getElementById('host'),f,u;");
    for (size_t m = 0; m < 2; m++)
        for (size_t i = 0; i < sizeof(spells) / sizeof(spells[0]); i++)
            spell_n += (size_t)snprintf(spell_js + spell_n, sizeof(spell_js) - spell_n,
                                        "u=mk('<p id=y>%s.%s</p>');f=document.createElement('iframe');f.id='%s_%s';"
                                        "%sf.src=%s;%sURL.revokeObjectURL(u);",
                                        spell_modes[m], spells[i].row, spell_modes[m], spells[i].row,
                                        m == 0 ? "h.appendChild(f);" : "", spells[i].js, m == 1 ? "h.appendChild(f);" : "");
    spell_n += (size_t)snprintf(spell_js + spell_n, sizeof(spell_js) - spell_n,
                                "u=mk('<p id=y>late</p>');URL.revokeObjectURL(u);f=document.createElement('iframe');"
                                "f.id='late';f.src=u;h.appendChild(f);");
    frames_load_page(LOCAL_MK "<p id=out>-</p><div id=host></div>", "https://fixture.test/page", true);
    check(spell_n < sizeof(spell_js) && frames_js(spell_js), "frames local: the spellings' frames are made");
    frames_scripts_settle();
    for (size_t m = 0; m < 2; m++)
        for (size_t i = 0; i < sizeof(spells) / sizeof(spells[0]); i++) {
            char id[32], want[32], what[256];
            snprintf(id, sizeof(id), "%s_%s", spell_modes[m], spells[i].row);
            snprintf(want, sizeof(want), "%s.%s", spell_modes[m], spells[i].row);
            snprintf(what, sizeof(what), "frames local: a blob: src spelled %s, %s and revoked in the same script, "
                     "shows its document (chrome_f316_spell.txt %s)", spells[i].row,
                     m == 0 ? "set on a connected frame" : "set before the insertion", want);
            check(local_is(frames_text_in(frames_of(&g.page, id), "y"), want, id), what);
        }
    check(os64_streq(frames_text_in(frames_of(&g.page, "late"), "y"), ""),
          "frames local: a blob: src revoked before it was set shows nothing (chrome_f316_spell.txt late.plain)");
    frames_load_drop();

    /* W0 to W5 (chrome_f316b.txt): an iframe written while the page parses,
     * into a reopened frame document, by innerHTML, insertAdjacentHTML, a
     * plain insertion, and a detached tree appended, each revoked in the
     * same script: every one loads. W0 on a page that streams in, since
     * this host's other pages are parsed whole before their scripts run
     * (probe_page), where a write is no write at the insertion point. */
    load_open(LOCAL_MK "<p id=out>-</p><script>var u0=mk('<p id=y>w0</p>');"
              "document.write('<iframe id=w0 src='+u0+'></iframe>');URL.revokeObjectURL(u0)</script>");
    fload_settle();
    check(os64_streq(frames_text_in(frames_of(load_root(),"w0"),"y"),"w0"),
          "frames local: the iframe w0 (chrome_f316b.txt W0), written while the page parses, loads");
    load_drop();
    frames_load_page(LOCAL_MK "<p id=out>-</p><iframe id=h srcdoc='<p>host</p>'></iframe><div id=d></div>",
                     "https://fixture.test/page",true);
    frames_scripts_settle();
    check(frames_js("var e=function(i){return document.getElementById(i)};"
                    "var u1=mk('<p id=y>w1</p>'),c=e('h').contentDocument;c.open();"
                    "c.write('<iframe id=w1 src='+u1+'></iframe>');c.close();URL.revokeObjectURL(u1);"
                    "var u2=mk('<p id=y>w2</p>');e('d').innerHTML='<iframe id=w2 src='+u2+'></iframe>';URL.revokeObjectURL(u2);"
                    "var u3=mk('<p id=y>w3</p>');document.body.insertAdjacentHTML('beforeend','<iframe id=w3 src='+u3+'></iframe>');"
                    "URL.revokeObjectURL(u3);"
                    "var u4=mk('<p id=y>w4</p>'),f=document.createElement('iframe');f.id='w4';f.src=u4;"
                    "document.body.appendChild(f);URL.revokeObjectURL(u4);"
                    "var u5=mk('<p id=y>w5</p>'),g=document.createElement('div');g.innerHTML='<iframe id=w5 src='+u5+'></iframe>';"
                    "document.body.appendChild(g);URL.revokeObjectURL(u5)"),
          "frames local: iframes written by every door, each revoked in the same script");
    frames_scripts_settle();
    static const char *const written[]={"w2","w3","w4","w5"};
    for (size_t i=0;i<sizeof(written)/sizeof(written[0]);i++) {
        snprintf(code,sizeof(code),"frames local: the iframe %s (chrome_f316b.txt W%c) loads",written[i],written[i][1]);
        check(os64_streq(frames_text_in(frames_of(&g.page,written[i]),"y"),written[i]),code);
    }
    check(os64_streq(frames_text_in(frames_of(frames_of(&g.page,"h"),"w1"),"y"),"w1"),
          "frames local: the iframe w1 (chrome_f316b.txt W1), written into a reopened frame document, loads");
    frames_load_drop();
    nfake_dirs=dirs;
    fake_cookie_answer=NULL;
}
