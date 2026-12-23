/* A FRAME'S SRCDOC DOCUMENT (IFRAME.md, as built in F.12.1 to F.12.3): an
 * iframe with a `srcdoc` navigates to a document of the attribute's bytes,
 * copied when the navigation is asked and read from memory (no request),
 * at about:srcdoc, inheriting its parent's origin and base, parsed as an
 * iframe srcdoc document (no quirks), its referrer the parent's origin
 * alone. The attribute wins over `src`: a `src` set or removed under it
 * navigates nothing, and its removal falls back to `src`. An about:srcdoc
 * address, by `src` or by `location`, is the same document with no bytes.
 * Values are Chrome 159's (the F3.2 captures). Included by
 * test_yonder_scripts_host.c after the modules' and the keep's cases,
 * whose helpers it uses. */

/* What the root's script reads of frame `a`'s document: its address, its
 * base, its referrer, its mode and the text of its element `x`. */
static const char *srcdoc_read(void) {
    frames_scripts_settle();
    (void)frames_js("var w=document.getElementById('a').contentWindow,d=w.document,x=d.getElementById('x');"
                    "document.getElementById('out').textContent=[w.location.href,d.baseURI,d.referrer,d.compatMode,"
                    "x?x.textContent:'-'].join('|')");
    return frames_text_in(&g.page,"out");
}
static bool srcdoc_is(const char *got, const char *want) {
    if (got!=NULL && os64_streq(got,want)) return true;
    printf("frames srcdoc: read [%s], wanted [%s]\n",got!=NULL ? got : "(none)",want);
    return false;
}

static void frames_srcdoc_cases(void) {
    const char *html_type="Content-Type: text/html\r\n";
    if (!s_frames_switch) {
        frames_load_page("<p id=out>-</p><iframe id=a srcdoc='<p id=x>s</p>'></iframe>","https://fixture.test/page",true);
        frames_turn();
        check(g.page.first_child==NULL,"frames srcdoc (frames off): a srcdoc iframe has no Page");
        frames_load_drop();
        return;
    }

    /* The birth: a Page at once on its about:blank, the srcdoc load QUEUED
     * with the attribute's bytes copied; then read from memory, no trip,
     * its script run, the document inheriting. Twice, the heap counted
     * after the first (the window keeps what a page first uses). */
    for (int pass=0;pass<2;pass++) {
        size_t before=live;
        frames_load_page("<p id=out>-</p><iframe id=a srcdoc=\"<p id=x>hi</p>"
                         "<script>document.getElementById('x').textContent+=' ran'</script>\"></iframe>",
                         "https://fixture.test/dir/page",true);
        frames_turn();
        Page *a=frames_of(&g.page,"a");
        const os64_html_attr_t *attr=a!=NULL ? os64_html_attr(a->frame,"srcdoc") : NULL;
        check(a!=NULL && attr!=NULL && os64_streq(a->way.url,"about:blank") && a->load!=NULL && a->load->srcdoc &&
              a->load->state==FRAME_LOAD_QUEUED && a->load->bytes_len==strlen(attr->value) &&
              a->load->bytes!=(const uint8_t *)attr->value &&
              memcmp(a->load->bytes,attr->value,a->load->bytes_len)==0,
              "frames srcdoc: born on about:blank, its srcdoc load queued with the attribute's bytes copied");
        (void)frames_load_turn();
        check(nframe_jobs==0,"frames srcdoc: its load starts with no trip");
        check(srcdoc_is(srcdoc_read(),"about:srcdoc|https://fixture.test/dir/page|https://fixture.test/|CSS1Compat|hi ran"),
              "frames srcdoc: at about:srcdoc, the parent's base, the parent's origin as referrer, its script run");
        way_origin_t parent;
        page_origin(&g.page,&parent);
        char base[OS64_FETCH_URL_MAX];
        check(a->frame_srcdoc && a->frame_inherits && way_origin_same(&a->frame_origin,&parent) &&
              page_base_address(a,base,sizeof(base)) && os64_streq(base,"https://fixture.test/dir/page") &&
              !frames_requested("about:srcdoc") && fake_count("about:srcdoc")==0,
              "frames srcdoc: it inherits the parent's origin and base, and nothing was requested");
        frames_load_drop();
        if (pass==1) check(live==before,"frames srcdoc: the page's drop returns the heap");
    }

    /* No quirks whatever its doctype; its own <base href> wins; a relative
     * script src inside resolves against the parent's base. */
    {
        frames_load_page("<p id=out>-</p><iframe id=a srcdoc=\"<!DOCTYPE HTML PUBLIC '-//W3C//DTD HTML 4.01 "
                         "Transitional//EN'><p id=x>q</p>\"></iframe>","https://fixture.test/page",true);
        check(srcdoc_is(srcdoc_read(),"about:srcdoc|https://fixture.test/page|https://fixture.test/|CSS1Compat|q"),
              "frames srcdoc: a quirks doctype leaves it in no-quirks mode");
        frames_load_drop();
        frames_load_page("<p id=out>-</p><iframe id=a srcdoc=\"<base href='https://fixture.test/other/'>"
                         "<p id=x>b</p>\"></iframe>","https://fixture.test/page",true);
        check(srcdoc_is(srcdoc_read(),"about:srcdoc|https://fixture.test/other/|https://fixture.test/|CSS1Compat|b"),
              "frames srcdoc: its own <base href> wins over the inherited base");
        frames_load_drop();
        frames_load_page("<p id=out>-</p><iframe id=a srcdoc=\"<p id=x>-</p><script src=s.js></script>\"></iframe>",
                         "https://fixture.test/dir/page",true);
        frames_scripts_settle();
        check(script_land("https://fixture.test/dir/s.js","document.getElementById('x').textContent='rel'"),
              "frames srcdoc: a relative script src is fetched from the parent's directory");
        frames_scripts_settle();
        check(os64_streq(frames_text_in(frames_of(&g.page,"a"),"x"),"rel"),"frames srcdoc: and runs inside");
        frames_load_drop();
    }

    /* Its modules resolve against the parent's base too: an inline module's
     * import and its src are fetched from the parent's directory, once each.
     * A <link rel=modulepreload> alone asks for nothing (a frame's document
     * is never preloaded, DEBTS.md); beside the import, its module is
     * fetched when the import asks, once. */
    {
        fake_answer(NULL,"https://fixture.test/dir/p.js",200,FMOD_JS,"export const p='preloaded'");
        fake_answer(NULL,"https://fixture.test/dir/m.js",200,FMOD_JS,"document.getElementById('m').textContent='src'");
        frames_load_page("<p id=out>-</p><iframe id=a srcdoc='<link rel=modulepreload href=p.js><p id=x>-</p>'>"
                         "</iframe>","https://fixture.test/dir/page",true);
        frames_scripts_settle();
        fmod_settle();
        check(frames_of(&g.page,"a")!=NULL && frames_of(&g.page,"a")->frame_srcdoc &&
              fmod_sent("https://fixture.test/dir/p.js")==0 && fmod_job("p.js",NULL)<0,
              "frames srcdoc: a module preload alone asks for nothing");
        frames_load_drop();
        fake_answer(NULL,"https://fixture.test/dir/p.js",200,FMOD_JS,"export const p='preloaded'");
        fake_answer(NULL,"https://fixture.test/dir/m.js",200,FMOD_JS,"document.getElementById('m').textContent='src'");
        frames_load_page("<p id=out>-</p><iframe id=a srcdoc=\"<link rel=modulepreload href=p.js><p id=x>-</p>"
                         "<p id=m>-</p><script type=module src=m.js></script><script type=module>"
                         "import {p} from './p.js';document.getElementById('x').textContent=p</script>\"></iframe>",
                         "https://fixture.test/dir/page",true);
        frames_scripts_settle();
        fmod_settle();
        Page *a=frames_of(&g.page,"a");
        check(a!=NULL && os64_streq(frames_text_in(a,"x"),"preloaded") && os64_streq(frames_text_in(a,"m"),"src") &&
              fmod_sent("https://fixture.test/dir/p.js")==1 && fmod_sent("https://fixture.test/dir/m.js")==1,
              "frames srcdoc: its module src and import resolve against the parent's base, fetched once each");
        frames_load_drop();
    }

    /* THE DECISION: srcdoc wins over src (no request for src); a src set
     * or removed under it navigates nothing; srcdoc changed, or set to the
     * value it has, navigates again (a new window); removed, the frame
     * falls back to its src; removed with no src, about:blank. */
    {
        fake_answer(NULL,"https://fixture.test/g.html",200,html_type,"<p id=x>src g</p>");
        frames_load_page("<p id=out>-</p><iframe id=a src=f.html srcdoc='<p id=x>doc</p>'></iframe>",
                         "https://fixture.test/page",true);
        check(srcdoc_is(srcdoc_read(),"about:srcdoc|https://fixture.test/page|https://fixture.test/|CSS1Compat|doc") &&
              !frames_requested("https://fixture.test/f.html"),
              "frames srcdoc: srcdoc wins over src, and src is not requested");
        Page *a=frames_of(&g.page,"a");
        uint64_t commits=a->frame_commits;
        (void)frames_js("var f=document.getElementById('a');f.contentWindow.mark='m';f.src='g.html'");
        frames_scripts_settle();
        (void)frames_js("document.getElementById('a').removeAttribute('src')");
        frames_scripts_settle();
        check(a->frame_commits==commits && !frames_requested("https://fixture.test/g.html") &&
              frames_js("document.getElementById('out').textContent=String(document.getElementById('a').contentWindow.mark)") &&
              os64_streq(frames_text_in(&g.page,"out"),"m"),
              "frames srcdoc: a src set or removed under srcdoc navigates nothing");
        (void)frames_js("document.getElementById('a').srcdoc='<p id=x>two</p>'");
        check(srcdoc_is(srcdoc_read(),"about:srcdoc|https://fixture.test/page|https://fixture.test/|CSS1Compat|two") &&
              a->frame_commits==commits+1,
              "frames srcdoc: a changed srcdoc navigates");
        (void)frames_js("var f=document.getElementById('a');f.contentWindow.mark='n';f.srcdoc=f.srcdoc");
        frames_scripts_settle();
        check(a->frame_commits==commits+2 &&
              frames_js("document.getElementById('out').textContent=String(document.getElementById('a').contentWindow.mark)") &&
              os64_streq(frames_text_in(&g.page,"out"),"undefined"),
              "frames srcdoc: set to the value it has, it navigates again, a new window");
        (void)frames_js("var f=document.getElementById('a');f.src='g.html';f.removeAttribute('srcdoc')");
        frames_scripts_settle();
        check(srcdoc_is(srcdoc_read(),"https://fixture.test/g.html|https://fixture.test/g.html|https://fixture.test/page|"
                                      "BackCompat|src g") && !a->frame_srcdoc && !a->frame_inherits,
              "frames srcdoc: removed, the frame falls back to its src");
        (void)frames_js("var f=document.getElementById('a');f.srcdoc='<p id=x>3</p>'");
        frames_scripts_settle();
        (void)frames_js("var f=document.getElementById('a');f.removeAttribute('src');f.removeAttribute('srcdoc')");
        frames_scripts_settle();
        check(a->frame_srcdoc==false && os64_streq(a->way.url,"about:blank") && a->frame_inherits,
              "frames srcdoc: removed with no src, about:blank");
        frames_load_drop();
    }

    /* KEPT: a srcdoc frame touched before its document arrives shows it in
     * the window it was born with (the insertion fact counts srcdoc), still
     * inheriting: its base the parent's, its cookies of the parent's
     * address, its referrer the parent's origin. */
    {
        Page *a=keep_page("<iframe id=a srcdoc='<p id=x>kept</p>'></iframe>","");
        yonder_scripts_t *m=a!=NULL ? yonder_frame_member(a->frame_host) : NULL;
        check(a!=NULL && a->frame_keepable && m!=NULL,"frames srcdoc: inserted with a srcdoc and touched, keepable");
        check(keep_is(keep_read(",w.document.baseURI,w.document.referrer,w.document.getElementById('x').textContent"),
                      "true|e1|about:srcdoc|https://fixture.test/page|https://fixture.test/|kept"),
              "frames srcdoc: its document is shown in the window it was born with, inheriting");
        way_origin_t origin, parent;
        const char *address=NULL;
        page_origin(&g.page,&parent);
        check(a->frame_inherits && a->frame_srcdoc && yonder_scripts_requester(m,&origin,&address) &&
              address!=NULL && os64_streq(address,"https://fixture.test/page") && way_origin_same(&origin,&parent),
              "frames srcdoc: the kept member asks as the parent's origin, its cookies the parent's address's");
        frames_load_drop();
    }
    /* Kept under a parent of an opaque origin too, a file: page's, whose
     * born window was bound with the cluster's token for it: the srcdoc
     * document inherits that window's origin, not a new opaque one. */
    {
        frames_load_page("<p id=out>-</p><iframe id=a srcdoc='<p id=x>kept</p>'></iframe>",
                         "file:///home/page.html",true);
        (void)frames_js("var w=document.getElementById('a').contentWindow; w.expando='e1'; window.kept=w;");
        check(keep_is(keep_read(",w.document.getElementById('x').textContent"),"true|e1|about:srcdoc|kept"),
              "frames srcdoc: under a file: page its document is shown in the window it was born with");
        frames_load_drop();
    }

    /* ABOUT:SRCDOC BY ADDRESS: by src and by a script's location, an empty
     * srcdoc document, inheriting, no request, no quirks; a fragment kept. */
    {
        frames_load_page("<p id=out>-</p><iframe id=a src='about:srcdoc#z'></iframe>","https://fixture.test/page",true);
        check(srcdoc_is(srcdoc_read(),"about:srcdoc#z|https://fixture.test/page|https://fixture.test/|CSS1Compat|-"),
              "frames srcdoc: src=about:srcdoc is an empty srcdoc document at the address asked");
        Page *a=frames_of(&g.page,"a");
        check(a!=NULL && a->frame_srcdoc && a->frame_inherits && nframe_jobs==0,
              "frames srcdoc: inheriting, with no request");
        frames_load_drop();
        frames_load_page("<p id=out>-</p><iframe id=a></iframe>","https://fixture.test/page",true);
        (void)frames_js("document.getElementById('a').contentWindow.location='about:srcdoc'");
        check(srcdoc_is(srcdoc_read(),"about:srcdoc|https://fixture.test/page|https://fixture.test/|CSS1Compat|-"),
              "frames srcdoc: a script's location to about:srcdoc is the same empty document");
        frames_load_drop();
    }

    /* Its history.length, read at its parse, is the page's (Chrome 159: the
     * joint session's, which its first load adds nothing to). */
    {
        frames_load_page("<p id=out>-</p><iframe id=a srcdoc='<script>parent.hl=history.length</script>'></iframe>",
                         "https://fixture.test/page",true);
        frames_scripts_settle();
        check(frames_js("document.getElementById('out').textContent=String(window.hl-history.length)") &&
              srcdoc_is(frames_text_in(&g.page,"out"),"0"),
              "frames srcdoc: its history.length at its parse is the page's");
        frames_load_drop();
    }

    /* A RELOAD reads the attribute again: the content again, its script
     * run a second time, in a new window. */
    {
        frames_load_page("<p id=out>-</p><iframe id=a srcdoc='<p id=x>r</p><script>parent.runs=(parent.runs||0)+1"
                         "</script>'></iframe>","https://fixture.test/page",true);
        frames_scripts_settle();
        (void)frames_js("var w=document.getElementById('a').contentWindow;w.mark='m';w.location.reload()");
        frames_scripts_settle();
        check(frames_js("document.getElementById('out').textContent=[window.runs,"
                        "String(document.getElementById('a').contentWindow.mark),"
                        "document.getElementById('a').contentWindow.location.href].join('|')") &&
              srcdoc_is(frames_text_in(&g.page,"out"),"2|undefined|about:srcdoc"),
              "frames srcdoc: a reload runs its document again in a new window");
        frames_load_drop();
    }

    /* A srcdoc inside a srcdoc loads (about:srcdoc in its chain is no
     * recursion), the top's base and origin; and the element's load. */
    {
        frames_load_page("<p id=out>-</p><iframe id=a onload='window.loads=(window.loads||0)+1' "
                         "srcdoc=\"<iframe id=in srcdoc='<p id=y>deep</p>'></iframe>\"></iframe>",
                         "https://fixture.test/dir/page",true);
        frames_scripts_settle();
        Page *a=frames_of(&g.page,"a"), *in=a!=NULL ? frames_of(a,"in") : NULL;
        char base[OS64_FETCH_URL_MAX];
        check(in!=NULL && os64_streq(in->way.url,"about:srcdoc") && in->frame_srcdoc &&
              os64_streq(frames_text_in(in,"y"),"deep") && page_base_address(in,base,sizeof(base)) &&
              os64_streq(base,"https://fixture.test/dir/page"),
              "frames srcdoc: a srcdoc in a srcdoc loads, with the top's base");
        check(frames_js("document.getElementById('out').textContent=String(window.loads)") &&
              srcdoc_is(frames_text_in(&g.page,"out"),"1"),
              "frames srcdoc: its iframe hears one load");
        frames_load_drop();
    }
}
