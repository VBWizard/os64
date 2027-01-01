/* AN ADDRESS'S FRAGMENT, AT EVERY DOOR (DOM.md § An address's fragment, at
 * every door): whichever door starts the trip, the request goes without the
 * fragment, the document's address keeps it, the page's scripts read it at
 * parse, and a new way's arrival scrolls to the element it names as HTML
 * finds it (as spelled, then decoded); a reload and a traversal keep their
 * scroll. The wire cases run the real fetch job against the fake libfetch
 * and read the request as it was handed over. Chrome 159 does each of these
 * (the kit's fragment-doors captures). */

/* A tall page: its address's tail, hash and search read at parse into
 * #out, a link to its own #b, and five targets a thousand pixels apart:
 * x, the id `a%41` (or one that is no target, `spelled` false), aA, `a b`
 * and b. */
static const char *fd_page(bool spelled) {
    static char html[1024];
    snprintf(html,sizeof(html),
        "<style>body{margin:0}div{height:1000px}h2{margin:0;height:20px}</style>"
        "<p id=out>-</p><a id=tob href=#b>b</a><div></div><h2 id=x>x</h2><div></div><h2 id='%s'>s</h2><div></div>"
        "<h2 id=aA>d</h2><div></div><h2 id='a b'>sp</h2><div></div><h2 id=b>b</h2><div></div>"
        "<script>document.getElementById('out').textContent="
        "location.href.split('/').pop()+'|'+location.hash+'|'+location.search</script>",
        spelled ? "a%41" : "none");
    return html;
}
/* Whether the view is at the target `id`: within a tenth of the thousand
 * pixels between targets of its box's top. */
static bool fd_at(const char *id) {
    const os64_html_node_t *n=probe_id(id);
    const flow_box_t *box=n!=NULL && g.page.tree!=NULL ? flow_box_for(g.page.tree,n) : NULL;
    return box!=NULL && g.sy>=box->rect.y-100 && g.sy<=box->rect.y+100;
}
static void fd_window(void) {
    stream_window();
    g.scripts_on=true; g.script_ms=5000; now_ms=100; g.modern=true;
}
static const char *fd_trip_url(void) {
    const yonder_trip_t *t=pool_work.job;
    return t!=NULL ? t->url : "(no trip)";
}
/* The window's trip run for real against the fake libfetch, then reaped as
 * the pool would. */
static bool fd_never_cancelled(void *ctx) { (void)ctx; return false; }
static bool fd_trip_land(void) {
    yonder_trip_t *job=pool_work.job;
    if(job==NULL) return false;
    os64_work_id_t id=pool_work_id;
    memset(&pool_work,0,sizeof(pool_work));
    void *got=NULL;
    (void)yonder_trip_run(job,fd_never_cancelled,NULL,&got);
    reaped(id,job,got);
    return true;
}
static int fd_request(const char *url) {
    for(int i=nfake_requests-1;i>=0;i--) if(os64_streq(fake_requests[i].url,url)) return i;
    return -1;
}

static void fragment_door_cases(void) {
    char field[512];

    /* The address field (and the command line, which opens an address
     * through the same function): fetched bare, arrived with it. */
    fd_window();
    open_address("http://fixture.test/p#x",NAV_GO,NULL,NULL);
    check(os64_streq(fd_trip_url(),"http://fixture.test/p"),
        "fragment doors: the address field's trip fetches the address before its fragment");
    post_arriving(fd_page(true));
    check(loop_settle() && os64_streq(g.page.way.url,"http://fixture.test/final#x") &&
          probe_text_is("out","final#x|#x|"),
        "fragment doors: the document's address keeps a typed fragment, which its script reads at parse");
    check(fd_at("x"),"fragment doors: and the arrival scrolls to the element it names");
    /* A reload keeps the address and where the person was. */
    scroll_to(0,1500);
    click_reload(NULL,NULL);
    check(os64_streq(fd_trip_url(),"http://fixture.test/final"),
        "fragment doors: a reload fetches the address before its fragment");
    post_arriving(fd_page(true));
    check(loop_settle() && os64_streq(g.page.way.url,"http://fixture.test/final#x") &&
          probe_text_is("out","final#x|#x|") && g.sy==1500,
        "fragment doors: and arrives with it, the scroll where the person left it, not at the fragment");
    loop_drop();

    /* A typed path: a file's address, its query and fragment the document's;
     * a typed space is written as the URL parser writes it, and found by
     * the decoded name. */
    fd_window();
    slurp_path="/doors/t.html"; slurp_bytes=fd_page(true);
    open_address("/doors/t.html?q=1#a b",NAV_GO,NULL,NULL);
    check(loop_settle() && os64_streq(g.page.way.url,"file:///doors/t.html?q=1#a%20b") &&
          probe_text_is("out","t.html?q=1#a%20b|#a%20b|?q=1") && fd_at("a b"),
        "fragment doors: a typed path reads the file its path names and keeps the query and the fragment");
    /* A link from one file to another. */
    slurp_path="/doors/l.html"; slurp_bytes="<a id=l href='t.html#x'>t</a>";
    open_address("/doors/l.html",NAV_GO,NULL,NULL);
    check(loop_settle() && probe_id("l")!=NULL,"fragment doors: a file with a link to another arrives");
    slurp_path="/doors/t.html"; slurp_bytes=fd_page(true);
    follow_link(os64_page_link_for(page_model(&g.page),probe_id("l")));
    check(loop_settle() && os64_streq(g.page.way.url,"file:///doors/t.html#x") &&
          probe_text_is("out","t.html#x|#x|") && fd_at("x"),
        "fragment doors: a file's link to another file arrives with its fragment, scrolled to it");
    slurp_path=NULL; slurp_bytes=NULL;
    loop_drop();

    /* A script's navigation, to an escape that needs none: the page has no
     * `a%41`, so the decoded name is found. */
    loop_page("<script>onload=function(){location.href='next#a%41'}</script>");
    check(loop_settle() && g.stream.active && os64_streq(fd_trip_url(),"http://fixture.test/next"),
        "fragment doors: a script's navigation fetches the address before its fragment");
    post_arriving(fd_page(false));
    check(loop_settle() && os64_streq(g.page.way.url,"http://fixture.test/final#a%41") &&
          probe_text_is("out","final#a%41|#a%41|") && fd_at("aA"),
        "fragment doors: it arrives with the fragment as spelled, at the element its decoding names");
    loop_drop();

    /* A link, to a fragment whose spelling names an element of its own. */
    loop_page("<a id=l href='next#a%41'>go</a>");
    check(loop_settle(),"fragment doors: a page with a link arrives");
    follow_link(os64_page_link_for(page_model(&g.page),probe_id("l")));
    check(os64_streq(fd_trip_url(),"http://fixture.test/next"),
        "fragment doors: a link's trip fetches the address before its fragment");
    post_arriving(fd_page(true));
    check(loop_settle() && os64_streq(g.page.way.url,"http://fixture.test/final#a%41") &&
          probe_text_is("out","final#a%41|#a%41|") && fd_at("a%41"),
        "fragment doors: a link arrives at the element its fragment names as spelled, before the decoded one");
    /* A same-document link writes the fragment into the address as spelled. */
    follow_link(os64_page_link_for(page_model(&g.page),probe_id("tob")));
    check(os64_streq(g.page.way.url,"http://fixture.test/final#b") && fd_at("b"),
        "fragment doors: a same-document link moves the address and the view");
    loop_drop();
    loop_page("<a id=l href='#a b'>go</a><h2 id='a b'>t</h2>");
    check(loop_settle(),"fragment doors: a page with a link to a name with a space arrives");
    follow_link(os64_page_link_for(page_model(&g.page),probe_id("l")));
    check(os64_streq(g.page.way.url,"http://fixture.test/final#a%20b"),
        "fragment doors: a same-document link's space is written as the URL parser writes it");
    loop_drop();

    /* A declared refresh. */
    loop_page("<meta http-equiv=refresh content='0;url=next#x'>");
    check(loop_settle() && g.stream.active && os64_streq(fd_trip_url(),"http://fixture.test/next"),
        "fragment doors: a declared refresh fetches the address before its fragment");
    post_arriving(fd_page(true));
    check(loop_settle() && os64_streq(g.page.way.url,"http://fixture.test/final#x") && fd_at("x"),
        "fragment doors: and arrives with it, scrolled to it");
    loop_drop();

    /* A redirect whose Location names no fragment keeps the request's. */
    loop_asked="http://fixture.test/r#x"; loop_final="http://fixture.test/t";
    loop_page(fd_page(true));
    loop_asked=NULL; loop_final=NULL;
    check(loop_settle() && os64_streq(g.page.way.url,"http://fixture.test/t#x") &&
          probe_text_is("out","t#x|#x|") && fd_at("x"),
        "fragment doors: a redirect to an address with no fragment arrives with the request's");
    loop_drop();

    /* Back to an entry a fragment navigation made, after the page was left:
     * fetched, it arrives with that fragment, where the person left it. */
    loop_page(fd_page(true));
    check(loop_settle(),"fragment doors: the tall page arrives");
    follow_link(os64_page_link_for(page_model(&g.page),probe_id("tob")));
    check(os64_streq(g.page.way.url,"http://fixture.test/final#b"),"fragment doors: its link makes the entry #b");
    scroll_to(0,2500);
    start_trip("http://fixture.test/other",NULL,NULL,NAV_GO,WAY_BY_BROWSER,NULL);
    post_arriving("<p>other</p>");
    check(loop_settle() && g.page.tree!=NULL,"fragment doors: another page");
    click_back(NULL,NULL);
    check(g.stream.active && os64_streq(fd_trip_url(),"http://fixture.test/final"),
        "fragment doors: Back to the #b entry fetches the address before its fragment");
    post_arriving(fd_page(true));
    check(loop_settle() && os64_streq(g.page.way.url,"http://fixture.test/final#b") &&
          probe_text_is("out","final#b|#b|") && g.sy==2500,
        "fragment doors: and arrives with #b, the scroll where the entry was left");
    loop_drop();

    /* THE WIRE: the request line, a script's request's Referer and Origin,
     * the next page's Referer and its document.referrer, from a page whose
     * address has a fragment. */
    fake_fetch_reset();
    const char *html_type="Content-Type: text/html\r\n";
    fake_answer(NULL,"http://fixture.test/p",200,html_type,
        "<a id=l href=next>n</a><p id=out>-</p><script>fetch('data.txt',{method:'POST',body:'b'})"
        ".then(function(r){return r.text()}).then(function(t){document.getElementById('out').textContent=t})</script>");
    fake_answer(NULL,"http://fixture.test/data.txt",200,"Content-Type: text/plain\r\n","data");
    fake_answer(NULL,"http://fixture.test/next",200,html_type,
        "<p id=out>-</p><script>document.getElementById('out').textContent=document.referrer</script>");
    fd_window();
    open_address("http://fixture.test/p#x",NAV_GO,NULL,NULL);
    check(fd_trip_land() && fd_request("http://fixture.test/p")>=0 && fd_request("http://fixture.test/p#x")<0,
        "fragment doors: the request line names the address without its fragment");
    check(loop_settle() && os64_streq(g.page.way.url,"http://fixture.test/p#x"),
        "fragment doors: the page fetched for real arrives with its fragment");
    int sent=fd_request("http://fixture.test/data.txt");
    check(sent<0 && request_land("/data.txt") && (sent=fd_request("http://fixture.test/data.txt"))>=0 &&
          os64_streq(fake_field(sent,"Referer",field,sizeof(field)),"http://fixture.test/p") &&
          os64_streq(fake_field(sent,"Origin",field,sizeof(field)),"http://fixture.test"),
        "fragment doors: a script's request names the page without its fragment, and its origin");
    follow_link(os64_page_link_for(page_model(&g.page),probe_id("l")));
    check(fd_trip_land() && (sent=fd_request("http://fixture.test/next"))>=0 &&
          os64_streq(fake_field(sent,"Referer",field,sizeof(field)),"http://fixture.test/p"),
        "fragment doors: a link's request names the page it left without its fragment");
    check(loop_settle() && probe_text_is("out","http://fixture.test/p"),
        "fragment doors: and the next page's document.referrer has none");
    request_drop();

    /* A fragment longer than the arrival keeps: the address carries it
     * whole, and nothing is scrolled to, not the element a cut name would
     * find. One a byte shorter is scrolled to. */
    char name[302], url[400], page[1200];
    memset(name,'a',sizeof(name)-1); name[sizeof(name)-1]='\0';
    for(int fits=0;fits<2;fits++) {
        size_t n=fits ? FRAGMENT_KEPT_MAX-1 : 300;
        fd_window();
        snprintf(page,sizeof(page),"<style>body{margin:0}div{height:2000px}</style><p id=out>-</p><div></div>"
            "<h2 id='%.*s'>t</h2><div></div><script>document.getElementById('out').textContent=location.hash.length</script>",
            FRAGMENT_KEPT_MAX-1,name);
        snprintf(url,sizeof(url),"http://fixture.test/p#%.*s",(int)n,name);
        open_address(url,NAV_GO,NULL,NULL);
        post_arriving(page);
        char want[16];
        snprintf(want,sizeof(want),"%zu",n+1);
        check(loop_settle() && strlen(g.page.way.url)==strlen("http://fixture.test/final#")+n && probe_text_is("out",want),
            fits ? "fragment doors: a fragment the arrival keeps is the address's"
                 : "fragment doors: a fragment longer than the arrival keeps is the address's whole");
        check(fits ? g.sy>0 : g.sy==0,
            fits ? "fragment doors: and is scrolled to"
                 : "fragment doors: and scrolls nowhere, never to the element its cut name would find");
        loop_drop();
    }

    /* A fragment navigation before the page has completely loaded (its
     * parse, its DOMContentLoaded, its load) replaces the entry; after,
     * it adds one (HTML's Location-object navigate; Chrome 159). */
    loop_page("<p id=out>-</p><p id=a>a</p><p id=b>b</p><p id=c>c</p><script>var log=['start '+history.length];"
        "function o(w){log.push(w+' '+history.length+' '+location.hash);document.getElementById('out').textContent=log.join(',')}"
        "location.hash='a';o('parse');"
        "document.addEventListener('DOMContentLoaded',function(){location.hash='b';o('dcl')});"
        "addEventListener('load',function(){location.hash='c';o('load');"
        "setTimeout(function(){location.hash='a';o('timer')},10)})</script>");
    check(loop_settle() && view_turns(),"fragment doors: a page that moves its fragment as it arrives");
    now_ms+=100;
    check(loop_settle() && view_turns() &&
          probe_text_is("out","start 1,parse 1 #a,dcl 1 #b,load 1 #c,timer 2 #a") && g.way.depth==1,
        "fragment doors: its fragment navigations replace until it has loaded, then add an entry");
    click_back(NULL,NULL);
    check(os64_streq(g.page.way.url,"http://fixture.test/final#c"),
        "fragment doors: Back goes to the last fragment it had while loading");
    loop_drop();

    /* A frame's load: its document's address keeps the fragment its src
     * named, its request names neither. */
    if(s_frames_switch) {
        fake_fetch_reset();
        fake_answer(NULL,"https://fixture.test/f.html",200,"Content-Type: text/html\r\n",
            "<style>body{margin:0}</style><p id=h>-</p><div style='height:3000px'></div><p id=x>x</p>"
            "<script>document.getElementById('h').textContent=location.hash+'|'+document.URL.split('/').pop()</script>");
        frames_load_page("<p id=out>-</p><iframe id=a src='f.html#x' style='width:300px;height:150px'></iframe>",
                         "https://fixture.test/page",true);
        frames_scripts_settle();
        frames_resources();
        (void)frames_lay_all();
        Page *a=frames_of(&g.page,"a");
        int asked=fd_request("https://fixture.test/f.html");
        check(asked>=0 && fd_request("https://fixture.test/f.html#x")<0 &&
              os64_streq(fake_field(asked,"Referer",field,sizeof(field)),"https://fixture.test/page"),
            "fragment doors: a frame's request names its address without the fragment");
        check(a!=NULL && os64_streq(a->way.url,"https://fixture.test/f.html#x") && a->frame_scroll.y>0,
            "fragment doors: the frame's document keeps the fragment and is scrolled to it");
        check(frames_js("document.getElementById('out').textContent="
                        "document.getElementById('a').contentDocument.getElementById('h').textContent") &&
              probe_text_is("out","#x|f.html#x"),
            "fragment doors: the frame's script reads it at parse");
        frames_load_drop();
        fake_fetch_reset();
    }
}
