/* A LINK ITS PAGE HAS HAD CLICKED, followed as its click read it
 * (yonder.c follow_link_ask): a link that stays and one that is gone by
 * the turn go to the same place by the same body. What a click reads is
 * the DOM host's (test_dom_link_ask.inc); here it is what the window does
 * with it. The rows are Chrome 159's, but where one says DEBTS.md. */
#define LINK_ASK_PAGE "<p id=out>-</p><p><a id=a href=/first>a link</a></p><p><a id=b href=/second>another</a></p>" \
    "<p style='height:3000px'>tall</p><p id=here>here</p><script>var a=document.getElementById('a')," \
    "b=document.getElementById('b'),here=document.getElementById('here'),log=[];" \
    "onhashchange=function(){log.push(location.hash);document.getElementById('out').textContent=log.join()}</script>"

/* The trip the window has made, by its address after the fixture's host;
 * "" for none. */
static const char *link_ask_went(void) {
    const yonder_trip_t *t=trip_now();
    return t!=NULL ? t->url+strlen("http://fixture.test") : "";
}
static void link_ask_page(const char *html) {
    load_open(html);
    now_ms=(uint64_t)clock_us/1000+1000;
    fload_settle();
}

/* An address: where the trip goes, whom it is from, and that it is the
 * page's own asking. */
static void link_ask_went_cases(void) {
    static const struct { const char *name, *script, *to; } rows[]={
        {"kept","a.click()","/first"},
        {"removed","a.click();a.remove()","/first"},
        {"removed in its listener","a.onclick=function(){a.remove()};a.click()","/first"},
        {"never in the page","var n=document.createElement('a');n.href='/made';n.click()","/made"},
        {"its address changed after","a.click();a.href='/later'","/first"},
        {"its address gone after","a.click();a.removeAttribute('href')","/first"},
        {"the page emptied after","a.click();document.body.textContent=''","/first"},
        {"moved to another document after",
         "a.click();document.implementation.createHTMLDocument('').body.appendChild(a)","/first"},
        {"download put on after, gone","a.click();a.download='x';a.remove()","/first"},
        {"two, both removed: the last","a.click();b.click();a.remove();b.remove()","/second"},
        {"and then a location: the last","a.click();a.remove();location.href='/third'","/third"},
        {"after a location: the last","location.href='/third';a.click();a.remove()","/first"},
        {"cancelled","a.onclick=function(){a.remove();return false};a.click()",""},
        {"another page's place, and that page's address taken after",
         "a.href='/later#here';a.click();history.pushState(null,'','/later')","/later"},
    };
    for(size_t i=0;i<sizeof(rows)/sizeof(*rows);i++) {
        char name[160];
        link_ask_page(LINK_ASK_PAGE);
        check(frames_js(rows[i].script),"link asks: the click");
        snprintf(name,sizeof(name),"link asks: %s: %s",rows[i].name,rows[i].to[0] ? rows[i].to : "nothing");
        const yonder_trip_t *t=trip_now();
        bool right=os64_streq(link_ask_went(),rows[i].to) &&
            (t==NULL || (t->metadata.site==WAY_SITE_SAME_ORIGIN && !t->metadata.activation &&
                         os64_streq(t->referrer,g.page.way.url)));
        if(!right) fprintf(stderr,"%s: went '%s' from '%s'\n",name,link_ask_went(),t!=NULL ? t->referrer : "");
        check(right,name);
        load_drop();
    }
}

/* rel=noreferrer followed here (chrome_ref.txt): no Referer, for a pressed
 * link and a clicked one, read at the click; the request is still the
 * page's own, and same-origin. */
static void link_ask_noreferrer_cases(void) {
    static const struct { const char *name, *script; bool named; } rows[]={
        {"pressed, without it",NULL,true},
        {"pressed, with it","a.rel='nofollow NoReferrer'",false},
        {"pressed, noopener alone","a.rel='noopener'",true},
        {"clicked","a.rel='noreferrer';a.click()",false},
        {"clicked and removed","a.rel='noreferrer';a.click();a.remove()",false},
        {"clicked, taken off after","a.rel='noreferrer';a.click();a.removeAttribute('rel')",false},
        {"clicked, put on after","a.click();a.rel='noreferrer'",true},
        {"put on in a listener","a.onclick=function(){a.rel='noreferrer'};a.click()",false},
    };
    for(size_t i=0;i<sizeof(rows)/sizeof(*rows);i++) {
        char name[160];
        link_ask_page(LINK_ASK_PAGE);
        bool press=strncmp(rows[i].name,"pressed",7)==0;
        if(rows[i].script!=NULL) check(frames_js(rows[i].script),"link asks: rel's script");
        if(press) input_click_at("a");
        const yonder_trip_t *t=trip_now();
        snprintf(name,sizeof(name),"link asks: noreferrer, %s: %s",rows[i].name,rows[i].named ? "the page named" : "no Referer");
        bool right=t!=NULL && os64_streq(link_ask_went(),"/first") && t->metadata.activation==press &&
                   os64_streq(t->referrer,rows[i].named ? g.page.way.url : "") &&
                   os64_streq(g.stream.referrer,t->referrer) &&
                   t->metadata.site==WAY_SITE_SAME_ORIGIN && os64_streq(t->metadata.origin.host,"fixture.test");
        if(!right) fprintf(stderr,"%s: went '%s' from '%s'\n",name,link_ask_went(),t!=NULL ? t->referrer : "");
        check(right,name);
        load_drop();
    }
    /* A local page's link still reaches another file. */
    stream_window();
    g.scripts_on=true; g.script_ms=5000;
    slurp_path="/tests/pages/a.html"; slurp_bytes="<a id=next rel=noreferrer href=b.html>next</a>";
    open_address(slurp_path,NAV_GO,NULL,NULL);
    check(loop_settle() && probe_id("next"),"link asks: a local page");
    slurp_path="/tests/pages/b.html"; slurp_bytes="<p id=out>linked file</p>";
    follow_link(os64_page_link_for(page_model(&g.page),probe_id("next")));
    check(g.stream.active && g.stream.local!=NULL && loop_settle() && probe_text_is("out","linked file"),
          "link asks: noreferrer, from a local page to a file: the file opens");
    slurp_path=NULL;
    loop_drop();
    /* A follow the bar asks about first keeps both: no Referer, and the
     * page's origin. */
    loop_asked="https://fixture.test/p"; loop_final="https://fixture.test/final"; loop_encrypted=true;
    link_ask_page("<p id=out>-</p><a id=a rel=noreferrer href='http://fixture.test/first'>a link</a>");
    loop_asked=loop_final=NULL; loop_encrypted=false;
    check(frames_js("document.getElementById('a').click()"),"link asks: a downgrade's click");
    check(g.asker==ASK_REQUEST && g.pending_referrer[0]=='\0' && os64_streq(g.pending_initiator.host,"fixture.test") &&
          os64_streq(g.pending_initiator.scheme,"https"),
          "link asks: noreferrer, a downgrade the bar asks about: no Referer, and the page's origin");
    bar_answered(false);
    load_drop();
}

/* A place in this page: the move made at the follow, its element looked
 * for in the page as it is by then. */
static void link_ask_place_cases(void) {
    static const struct { const char *name, *script; bool scrolls; } rows[]={
        {"the link kept","a.href='#here';a.click()",true},
        {"the link removed","a.href='#here';a.click();a.remove()",true},
        {"its element removed after","a.href='#here';a.click();here.remove();a.remove()",false},
        /* DEBTS.md, "A link to a place in its own page moves the address
         * after the click's task": Chrome 159 scrolls nowhere for the first
         * of these, and leaves the second at the address the state gave. */
        {"its element named after","here.id='';a.href='#here';a.click();here.id='here'",true},
        {"the page's address changed after","a.href='#here';a.click();history.replaceState(null,'','/later')",true},
    };
    for(size_t i=0;i<sizeof(rows)/sizeof(*rows);i++) {
        char name[160];
        link_ask_page(LINK_ASK_PAGE);
        check(frames_js(rows[i].script),"link asks: a place's click");
        (void)view_turns();
        snprintf(name,sizeof(name),"link asks: a place, %s: the address and hashchange, %s",rows[i].name,
                 rows[i].scrolls ? "scrolled to" : "scrolled nowhere");
        size_t n=strlen(g.page.way.url);
        bool right=n>5 && os64_streq(g.page.way.url+n-5,"#here") && probe_text_is("out","#here") &&
                   trip_now()==NULL && (g.sy>0)==rows[i].scrolls;
        if(!right) fprintf(stderr,"%s: at %s, heard '%s', scrolled %d\n",name,g.page.way.url,probe_text_of("out"),g.sy);
        check(right,name);
        load_drop();
    }
}

/* The page's own code in an address, as the click read it. */
static void link_ask_script_case(void) {
    link_ask_page(LINK_ASK_PAGE);
    check(frames_js("a.href=\"javascript:void(document.getElementById('out').textContent='ran')\";a.click();"
                    "a.href=\"javascript:void(document.getElementById('out').textContent='later')\";a.remove()"),
          "link asks: a script address's click");
    (void)view_turns();
    check(probe_text_is("out","ran") && trip_now()==NULL,
          "link asks: a removed link's javascript: address runs, as it was at the click");
    load_drop();
}

/* A new window, for a link gone by the turn as for one that stays. */
static void link_ask_blank_cases(void) {
    static const struct { const char *name, *script; bool asks; } rows[]={
        {"kept","a.target='_blank';a.click()",true},
        {"removed","a.target='_blank';a.click();a.remove()",true},
        {"its target gone after","a.target='_blank';a.click();a.removeAttribute('target')",true},
        {"its target put on after","a.click();a.target='_blank'",false},
        {"by the base's target, removed","var e=document.createElement('base');e.target='_blank';"
         "document.head.appendChild(e);a.click();e.remove();a.remove()",true},
    };
    links_popups_t popups=s_popups;
    s_popups=LINKS_POPUPS_ASK;
    for(size_t i=0;i<sizeof(rows)/sizeof(*rows);i++) {
        char name[160];
        links_counts_t c;
        link_ask_page(LINK_ASK_PAGE);
        check(frames_js(rows[i].script),"link asks: a _blank link's click");
        memset(&c,0,sizeof(c));
        if(s_links!=NULL) links_counts(s_links,&c);
        snprintf(name,sizeof(name),"link asks: aimed at _blank, %s: %s",rows[i].name,
                 rows[i].asks ? "a window is asked about, and the page stays" : "followed here");
        check(rows[i].asks ? c.asked==1 && g.asker==ASK_WINDOW && trip_now()==NULL
                           : c.asked==0 && g.asker==ASK_NONE && os64_streq(link_ask_went(),"/first"),name);
        if(g.asker==ASK_WINDOW) bar_answered(false);
        load_drop();
        if(s_links!=NULL) windows_table_free();
    }
    /* The model's row, which no click has read, aimed by the base. With no
     * window allowed it is followed here and counted, which tells its door
     * without a second yonder started. */
    s_popups=LINKS_POPUPS_OFF;
    link_ask_page("<base target=_blank><p id=out>-</p><a id=a href=/first>a link</a>");
    uint64_t in_place=s_aimed_in_place;
    follow_link(os64_page_link_for(page_model(&g.page),probe_id("a")));
    check(s_aimed_in_place==in_place+1 && os64_streq(link_ask_went(),"/first"),
          "link asks: aimed at _blank by the base's target, the row pressed, no windows allowed: counted, and followed here");
    load_drop();
    s_popups=popups;
}

/* A name no window has, for a link gone by the turn as for one that stays:
 * a window is asked about. With `frames` off it goes in place (DEBTS.md),
 * as its click read it. */
static void link_ask_named_cases(void) {
    static const struct { const char *name, *script; bool referrer; } rows[]={
        {"kept","a.target='other';a.click()",true},
        {"removed","a.target='other';a.click();a.remove()",true},
        {"with noreferrer","a.target='other';a.rel='noreferrer';a.click()",false},
    };
    links_popups_t popups=s_popups;
    s_popups=LINKS_POPUPS_ASK;
    for(size_t i=0;i<sizeof(rows)/sizeof(*rows);i++) {
        char name[160];
        link_ask_page(LINK_ASK_PAGE);
        check(frames_js(rows[i].script),"link asks: a named link's click");
        const yonder_trip_t *t=trip_now();
        snprintf(name,sizeof(name),"link asks: aimed at a name no window has, %s: %s",rows[i].name,
                 s_frames_switch ? "a window is asked about, and the page stays" : "followed here");
        check(s_frames_switch ? windows_counts().asked==1 && g.asker==ASK_WINDOW && t==NULL
                              : windows_counts().asked==0 && g.asker==ASK_NONE && t!=NULL &&
                                    os64_streq(link_ask_went(),"/first") &&
                                    os64_streq(t->referrer,rows[i].referrer ? g.page.way.url : ""),name);
        if(g.asker==ASK_WINDOW) bar_answered(false);
        load_drop();
        if(s_links!=NULL) windows_table_free();
    }
    s_popups=popups;
}

/* A blob: address: `download` as the click read it saves the entry the
 * click took, whatever has become of the link and the address since; with
 * no `download` it is a page yonder does not open. */
static void link_ask_blob_cases(void) {
    static const struct { const char *name, *script; bool saved; } rows[]={
        {"kept","a.download='note.txt';a.click()",true},
        {"removed, its address revoked","a.download='note.txt';a.click();a.remove();URL.revokeObjectURL(u)",true},
        {"its download gone after","a.download='note.txt';a.click();a.removeAttribute('download')",true},
        {"its download put on after","a.click();a.download='note.txt'",false},
    };
    int dirs=csp_downloads_folder();
    for(size_t i=0;i<sizeof(rows)/sizeof(*rows);i++) {
        char name[160], script[256];
        link_ask_page(LINK_ASK_PAGE);
        snprintf(script,sizeof(script),"var u=URL.createObjectURL(new Blob(['abc']));a.href=u;%s",rows[i].script);
        check(frames_js(script),"link asks: a blob: link's click");
        snprintf(name,sizeof(name),"link asks: a blob: link, %s: %s",rows[i].name,
                 rows[i].saved ? "its bytes are asked about, by its name" : "said not to open");
        check(rows[i].saved ? s_ask.url!=NULL && s_ask.blob!=NULL && os64_dom_blob_length(s_ask.blob)==3 &&
                                  os64_streq(s_ask.name,"note.txt") && trip_now()==NULL
                            : s_ask.url==NULL && trip_now()==NULL && strstr(g.status_text,"blob:")!=NULL,name);
        os64_free(s_ask.url);
        os64_free(s_ask.referrer);
        os64_dom_blob_release(s_ask.blob);
        s_ask.url=s_ask.referrer=NULL;
        s_ask.blob=NULL;
        load_drop();
    }
    nfake_dirs=dirs;
}

/* A click with no memory to read its link follows nothing, and the window
 * says so. A page that is not the one on screen follows none, and gives
 * back what its click read (the heap's own check). */
static void link_ask_refused_cases(void) {
    link_ask_page(LINK_ASK_PAGE);
    const os64_dom_navigation_t unread={.kind=OS64_DOM_NAVIGATE_FOLLOW};
    navigation_perform(g.page.scripts,&unread,true);
    check(trip_now()==NULL && os64_streq(g.status_rest,os64_page_reason_name(OS64_PAGE_REASON_NO_MEMORY)),
          "link asks: a click that had no memory to read its link goes nowhere, and the status row says why");
    load_drop();
    link_ask_page("<p id=out>-</p><a id=a href=/first>a</a><script>document.getElementById('a').click();"
                  "document.getElementById('a').remove()</script>");
    check(trip_now()==NULL,"link asks: a link followed before its page is shown goes nowhere");
    load_drop();
}

static void link_ask_yonder_cases(void) {
    link_ask_went_cases();
    link_ask_noreferrer_cases();
    link_ask_place_cases();
    link_ask_script_case();
    link_ask_blank_cases();
    link_ask_named_cases();
    link_ask_blob_cases();
    link_ask_refused_cases();
}
