/* AN ABOUT:BLANK A SCRIPT ASKS A FRAME FOR (IFRAME.md, as built in
 * F.12.6; DEBTS row 629 paid): the asker's document, in a new window, as
 * other browsers make it: of the asker's origin as bound (an opaque one
 * the same identity, except that a file's ask makes a new opaque origin
 * the asker cannot reach, as Chrome does) and its encryption, its fallback base the asker's
 * document base as it was at the ask, its referrer the asker's origin
 * alone, its cookies of the address its parent's are of and none while
 * its origin is not that address's. An about:blank nobody
 * asked for (the birth, a src removed or set to about:blank) stays its
 * parent's. Values are Chrome 159's (the F3.2c captures). Included by
 * test_yonder_scripts_host.c after the srcdoc cases. */

/* The member and the facts frame_document_of gives frame `c`. */
static yonder_scripts_t *blank_member(Page *c) {
    return c!=NULL && c->frame_host!=NULL ? yonder_frame_member(c->frame_host) : NULL;
}
static bool blank_facts(Page *c, const char *origin_host, const char *base, const char *referrer) {
    if (c==NULL) {
        printf("frames blank: no frame\n");
        return false;
    }
    yonder_frame_document_t document;
    frame_document_text_t text;
    frame_document_of(c,&document,&text);
    bool ok=c->frame_asked && !c->frame_inherits && os64_streq(c->way.url,"about:blank") &&
            !c->frame_origin.opaque && os64_streq(c->frame_origin.host,origin_host) &&
            document.base!=NULL && os64_streq(document.base,base) && document.cookies_of_holder &&
            (referrer==NULL ? document.referrer==NULL : document.referrer!=NULL && os64_streq(document.referrer,referrer));
    if (!ok)
        printf("frames blank: asked %d inherits %d url %s origin %s base %s referrer %s\n",c->frame_asked,
               c->frame_inherits,c->way.url,c->frame_origin.opaque ? "(opaque)" : c->frame_origin.host,
               document.base!=NULL ? document.base : "(none)",document.referrer!=NULL ? document.referrer : "(none)");
    return ok;
}
/* What frame `m`'s document.cookie reads, and the address the jar was
 * asked for ("-" when it was asked nothing). */
static const char *blank_cookie_read(yonder_scripts_t *m, char *out, size_t cap) {
    bool whole;
    os64_strcopy(fake_cookie_url,sizeof(fake_cookie_url),"-");
    (void)script_cookies_get(m,out,cap,&whole);
    return fake_cookie_url;
}

/* The origin `p`'s document was bound with (the root's, or its frame
 * member's): an opaque one carries its cluster's token. */
static bool blank_origin_of(Page *p, way_origin_t *out) {
    return p!=NULL && yonder_scripts_origin(p->parent==NULL ? page_scripts(p) : blank_member(p),out);
}
/* A script's `blank_storage(w)`: what w's localStorage is, or what reading
 * it throws. */
#define BLANK_STORAGE "function blank_storage(w){try{return typeof w.localStorage}catch(e){return e.name}}"

static void frames_blank_cases(void) {
    const char *html_type="Content-Type: text/html\r\n";
    if (!s_frames_switch) return;

    /* THE GRANDCHILD (capture 2): the top, of fixture.test, sends the leaf
     * of its other.test child to about:blank. The leaf's document is the
     * top's: readable by the top, its base the top's, its referrer the
     * top's origin; its cookies of its parent's address, which is of
     * another origin, so none. A reload keeps the asker's origin and base,
     * its referrer then none (capture 9). */
    {
        fake_answer(NULL,"https://other.test/b.html",200,html_type,
                    "<iframe id=leaf src=leaf.html></iframe><script>addEventListener('message',function(e){"
                    "if(e.data=='read'){var r;try{r=frames[0].document.URL}catch(x){r=x.name}"
                    "parent.postMessage('b reads '+r,'*')}})</script>");
        fake_answer(NULL,"https://other.test/leaf.html",200,html_type,"<p id=x>leaf</p>");
        frames_load_page("<p id=out>-</p><iframe id=b src='https://other.test/b.html'></iframe>"
                         "<script>addEventListener('message',function(e){document.getElementById('out').textContent=e.data})"
                         "</script>","https://fixture.test/dir/page",true);
        frames_scripts_settle();
        Page *b=frames_of(&g.page,"b"), *leaf=b!=NULL ? frames_of(b,"leaf") : NULL;
        check(leaf!=NULL && os64_streq(leaf->way.url,"https://other.test/leaf.html"),
              "frames blank: the top, its other-origin child and the child's leaf");
        (void)frames_js("var w=frames[0].frames[0];w.location='about:blank'");
        frames_scripts_settle();
        leaf=b!=NULL ? frames_of(b,"leaf") : NULL;
        check(blank_facts(leaf,"fixture.test","https://fixture.test/dir/page","https://fixture.test/"),
              "frames blank: the top's about:blank in its grandchild is the top's: origin, base, referrer");
        check(frames_js("var d=frames[0].frames[0].document;document.getElementById('out').textContent="
                        "[d.URL,d.baseURI,d.referrer].join('|')") &&
              os64_streq(frames_text_in(&g.page,"out"),"about:blank|https://fixture.test/dir/page|https://fixture.test/"),
              "frames blank: the top reads it, as other browsers let it");
        check(frames_js("frames[0].postMessage('read','*')"),"frames blank: its parent is asked to read it");
        frames_scripts_settle();
        check(os64_streq(frames_text_in(&g.page,"out"),"b reads SecurityError"),
              "frames blank: its parent, of another origin, cannot");
        char jar[64];
        check(os64_streq(blank_cookie_read(blank_member(leaf),jar,sizeof(jar)),"-") && jar[0]=='\0',
              "frames blank: its cookies are its parent's address's, of another origin: none, the jar not asked");
        os64_strcopy(fake_cookie_set,sizeof(fake_cookie_set),"-");
        check(frames_js("frames[0].frames[0].document.cookie='w=1'") && os64_streq(fake_cookie_set,"-"),
              "frames blank: and a write goes nowhere");
        uint64_t commits=leaf!=NULL ? leaf->frame_commits : 0;
        (void)frames_js("frames[0].frames[0].location.reload()");
        frames_scripts_settle();
        leaf=b!=NULL ? frames_of(b,"leaf") : NULL;
        check(leaf!=NULL && leaf->frame_commits==commits+1 &&
              blank_facts(leaf,"fixture.test","https://fixture.test/dir/page",NULL),
              "frames blank: a reload keeps the asker's origin and base, its referrer none");
        frames_load_drop();
    }

    /* THE PARENT ASKS (capture 3): the other.test child sends its own leaf
     * to about:blank: the child's origin, base and origin as referrer. */
    {
        fake_answer(NULL,"https://other.test/b.html",200,html_type,
                    "<iframe id=leaf src=leaf.html></iframe><script>addEventListener('message',function(e){"
                    "if(e.data=='blank')frames[0].location='about:blank'})</script>");
        fake_answer(NULL,"https://other.test/leaf.html",200,html_type,"<p id=x>leaf</p>");
        frames_load_page("<p id=out>-</p><iframe id=b src='https://other.test/b.html'></iframe>",
                         "https://fixture.test/page",true);
        frames_scripts_settle();
        check(frames_js("frames[0].postMessage('blank','*')"),"frames blank: the child is asked to blank its leaf");
        frames_scripts_settle();
        Page *b=frames_of(&g.page,"b"), *leaf=b!=NULL ? frames_of(b,"leaf") : NULL;
        check(blank_facts(leaf,"other.test","https://other.test/b.html","https://other.test/"),
              "frames blank: a parent's about:blank in its frame is the parent's, its referrer the parent's origin");
        char jar[64];
        check(os64_streq(blank_cookie_read(blank_member(leaf),jar,sizeof(jar)),"https://other.test/b.html"),
              "frames blank: of the parent's origin, its cookies are the parent's address's");
        frames_load_drop();
    }

    /* SAME ORIGIN, ANOTHER PATH (capture 5): the top sends the leaf of its
     * child at /sub/ to about:blank. Its base is the top's; its cookies
     * are the child's address's, a write landing there. Encrypted as the
     * top is, whatever its own document was: here the top's arrived in the
     * clear and the leaf's encrypted. */
    {
        fake_answer(NULL,"https://fixture.test/sub/c.html",200,html_type,"<iframe id=leaf src=leaf.html></iframe>");
        fake_answer(NULL,"https://fixture.test/sub/leaf.html",200,html_type,"<p id=x>leaf</p>");
        frames_load_page("<p id=out>-</p><iframe id=c src=sub/c.html></iframe>","https://fixture.test/page",true);
        frames_scripts_settle();
        g.page.encrypted=false;
        Page *c=frames_of(&g.page,"c"), *leaf=c!=NULL ? frames_of(c,"leaf") : NULL;
        check(leaf!=NULL && page_encrypted(leaf),"frames blank: the same-origin child's leaf, encrypted");
        (void)frames_js("frames[0].frames[0].location='about:blank'");
        frames_scripts_settle();
        leaf=c!=NULL ? frames_of(c,"leaf") : NULL;
        check(blank_facts(leaf,"fixture.test","https://fixture.test/page","https://fixture.test/"),
              "frames blank: a same-origin ancestor's about:blank takes its base and origin");
        check(frames_js("document.getElementById('out').textContent=frames[0].frames[0].document.cookie") &&
              os64_streq(fake_cookie_url,"https://fixture.test/sub/c.html"),
              "frames blank: its cookies are read for its parent's address");
        check(frames_js("frames[0].frames[0].document.cookie='w=1'") && os64_streq(fake_cookie_set,"w=1") &&
              os64_streq(fake_cookie_url,"https://fixture.test/sub/c.html"),
              "frames blank: and a write lands there");
        check(leaf!=NULL && !page_encrypted(leaf) && !yonder_scripts_encrypted(blank_member(leaf)),
              "frames blank: it is in the clear, as its asker was");
        frames_load_drop();
    }

    /* THE BORN BLANK ASKED (captures 6 and 8): the top sends a child's born
     * about:blank to about:blank and moves its own <base> in the same
     * task. In that task the frame still shows the document it was born
     * with; then a new document in a new window, its base the top's as it
     * was at the ask, encrypted as the top is (a blank no one asked for
     * reads as in the clear). */
    {
        fake_answer(NULL,"https://fixture.test/c.html",200,html_type,"<iframe id=leaf></iframe>");
        frames_load_page("<base href='https://fixture.test/before/'><p id=out>-</p><iframe id=c src='https://fixture.test/c.html'>"
                         "</iframe>","https://fixture.test/page",true);
        frames_scripts_settle();
        g.page.encrypted=true;
        check(frames_js("var w=frames[0].frames[0];w.mark='m';window.born=w.document;w.location='about:blank';"
                        "document.querySelector('base').href='https://fixture.test/after/';"
                        "document.getElementById('out').textContent=String(w.mark)+'|'+(w.document===window.born)") &&
              os64_streq(frames_text_in(&g.page,"out"),"m|true"),
              "frames blank: in the asking task the born document is still shown");
        frames_scripts_settle();
        Page *c=frames_of(&g.page,"c"), *leaf=c!=NULL ? frames_of(c,"leaf") : NULL;
        check(blank_facts(leaf,"fixture.test","https://fixture.test/before/","https://fixture.test/"),
              "frames blank: then the born blank is replaced, its base the top's at the ask");
        check(frames_js("var w=frames[0].frames[0];document.getElementById('out').textContent="
                        "String(w.mark)+'|'+(w.document===window.born)+'|'+w.document.baseURI") &&
              os64_streq(frames_text_in(&g.page,"out"),"undefined|false|https://fixture.test/before/"),
              "frames blank: a new document in a new window");
        check(leaf!=NULL && page_encrypted(leaf) &&
              yonder_scripts_encrypted(blank_member(leaf)),
              "frames blank: encrypted as its asker is");
        g.page.encrypted=false;
        frames_load_drop();
    }

    /* UNASKED BLANKS stay the parent's: a src removed, a src set to
     * about:blank, the birth. */
    {
        fake_answer(NULL,"https://fixture.test/f.html",200,html_type,"<p>f</p>");
        frames_load_page("<p id=out>-</p><iframe id=a src=f.html></iframe><iframe id=n></iframe>",
                         "https://fixture.test/page",true);
        frames_scripts_settle();
        Page *n=frames_of(&g.page,"n");
        check(n!=NULL && !n->frame_asked && os64_streq(n->way.url,"about:blank"),
              "frames blank: the born blank is nobody's ask");
        (void)frames_js("document.getElementById('a').src='about:blank'");
        frames_scripts_settle();
        Page *a=frames_of(&g.page,"a");
        check(a!=NULL && !a->frame_asked && a->frame_inherits && os64_streq(a->way.url,"about:blank"),
              "frames blank: a src set to about:blank inherits its parent's");
        (void)frames_js("document.getElementById('a').src='f.html'");
        frames_scripts_settle();
        (void)frames_js("document.getElementById('a').removeAttribute('src')");
        frames_scripts_settle();
        a=frames_of(&g.page,"a");
        check(a!=NULL && !a->frame_asked && a->frame_inherits && os64_streq(a->way.url,"about:blank") &&
              a->frame_base==NULL,
              "frames blank: a src removed inherits its parent's");
        frames_load_drop();
    }

    /* A RELOAD of an about:blank nobody asked for (capture 10) is asked by
     * the frame itself: a new document of its origin, its base as it was
     * at the reload's ask, its referrer none. */
    {
        frames_load_page("<base href='https://fixture.test/base/'><p id=out>-</p><iframe id=n></iframe>",
                         "https://fixture.test/page",true);
        frames_scripts_settle();
        (void)frames_js("frames[0].location.reload();document.querySelector('base').href='https://fixture.test/moved/'");
        frames_scripts_settle();
        check(blank_facts(frames_of(&g.page,"n"),"fixture.test","https://fixture.test/base/",NULL),
              "frames blank: a reload of the born blank: its base at the ask, no referrer");
        frames_load_drop();
    }

    /* AN OPAQUE ASKER: the blank is of the asker's origin as its binding
     * was made with, the same opaque identity, so the asker reaches it: a
     * data: page, opaque and no file, asking and reloading. A FILE'S ASK
     * is Chrome 159's exception (frame_blank): a new opaque origin, with
     * no file mark, which the asker cannot reach, while the born blank it
     * never asked for stays reachable: a file: page reloading its born
     * blank and blanking its file: frame, and a file: frame blanking
     * itself, whose blank neither it nor its parent is. */
    {
        frames_load_page("<p id=out>-</p><iframe id=n></iframe>","data:text/html,page",true);
        frames_scripts_settle();
        (void)frames_js("frames[0].location='about:blank'");
        frames_scripts_settle();
        Page *n=frames_of(&g.page,"n");
        way_origin_t asker, blank;
        check(n!=NULL && n->frame_asked && blank_origin_of(&g.page,&asker) && blank_origin_of(n,&blank) &&
              asker.opaque && !asker.file && way_origin_same(&asker,&blank),
              "frames blank: a data: page's asked blank is of its opaque origin as bound");
        check(frames_js("var r;try{r=frames[0].document.URL}catch(e){r=e.name}document.getElementById('out').textContent=r") &&
              os64_streq(frames_text_in(&g.page,"out"),"about:blank"),
              "frames blank: and the page reaches it");
        (void)frames_js("frames[0].location.reload()");
        frames_scripts_settle();
        n=frames_of(&g.page,"n");
        check(n!=NULL && n->frame_asked && blank_origin_of(n,&blank) && way_origin_same(&asker,&blank) &&
              frames_js("var r;try{r=frames[0].document.URL}catch(e){r=e.name}document.getElementById('out').textContent=r") &&
              os64_streq(frames_text_in(&g.page,"out"),"about:blank"),
              "frames blank: and reloaded, it is still the page's and reached");
        frames_load_drop();

        frames_load_page("<p id=out>-</p><iframe id=n></iframe>","file:///home/blank-a.html",true);
        frames_scripts_settle();
        check(frames_js(BLANK_STORAGE "var w=frames[0],r;try{r=[w.document.URL,self.origin,w.origin,blank_storage(self)==blank_storage(w)]"
                        ".join('|')}catch(e){r=e.name}document.getElementById('out').textContent=r") &&
              os64_streq(frames_text_in(&g.page,"out"),"about:blank|null|null|true"),
              "frames blank: a file: page reaches its born blank, its storage as the page's");
        (void)frames_js("frames[0].location.reload()");
        frames_scripts_settle();
        n=frames_of(&g.page,"n");
        check(n!=NULL && n->frame_asked && blank_origin_of(&g.page,&asker) && blank_origin_of(n,&blank) &&
              asker.opaque && asker.file && blank.opaque && !blank.file && !way_origin_same(&asker,&blank),
              "frames blank: reloaded, the born blank is a new opaque origin, no file's");
        check(frames_js("var r;try{r=frames[0].document.URL}catch(e){r=e.name}document.getElementById('out').textContent=r") &&
              os64_streq(frames_text_in(&g.page,"out"),"SecurityError"),
              "frames blank: which the page cannot reach");
        frames_load_drop();

        static const char frame_b[]="<p id=x>b</p><script>addEventListener('message',function(e){"
                                    "if(e.data=='self')location='about:blank'})</script>";
        fake_put("/home/blank-b.html",frame_b,sizeof(frame_b)-1);
        frames_load_page("<p id=out>-</p><iframe id=b src=blank-b.html></iframe>","file:///home/blank-a.html",true);
        frames_scripts_settle();
        Page *b=frames_of(&g.page,"b");
        check(b!=NULL && os64_streq(b->way.url,"file:///home/blank-b.html"),"frames blank: a file: page's file: frame");
        (void)frames_js("frames[0].location='about:blank'");
        frames_scripts_settle();
        b=frames_of(&g.page,"b");
        check(b!=NULL && b->frame_asked && os64_streq(b->way.url,"about:blank") && blank_origin_of(&g.page,&asker) &&
              blank_origin_of(b,&blank) && blank.opaque && !blank.file && !way_origin_same(&asker,&blank),
              "frames blank: the page blanks it: a new opaque origin, no file's");
        check(frames_js("var r;try{r=frames[0].document.URL}catch(e){r=e.name}document.getElementById('out').textContent=r") &&
              os64_streq(frames_text_in(&g.page,"out"),"SecurityError"),
              "frames blank: which the page cannot reach");
        frames_load_drop();

        frames_load_page("<p id=out>-</p><iframe id=b src=blank-b.html></iframe>","file:///home/blank-a.html",true);
        frames_scripts_settle();
        b=frames_of(&g.page,"b");
        way_origin_t own;
        check(blank_origin_of(b,&own) && blank_origin_of(&g.page,&asker) && !way_origin_same(&own,&asker),
              "frames blank: a file: frame is an opaque origin of its own");
        (void)frames_js("frames[0].postMessage('self','*')");
        frames_scripts_settle();
        b=frames_of(&g.page,"b");
        check(b!=NULL && b->frame_asked && os64_streq(b->way.url,"about:blank") && blank_origin_of(b,&blank) &&
              blank.opaque && !blank.file && !way_origin_same(&own,&blank) && !way_origin_same(&asker,&blank),
              "frames blank: blanking itself, its blank is a new opaque origin, neither its own nor the page's");
        check(frames_js("var r;try{r=frames[0].document.URL}catch(e){r=e.name}document.getElementById('out').textContent=r") &&
              os64_streq(frames_text_in(&g.page,"out"),"SecurityError"),
              "frames blank: which its parent cannot reach, as it could not reach the frame");
        frames_load_drop();
    }
}
