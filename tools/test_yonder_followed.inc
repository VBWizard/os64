/* A FRAME'S OWN LINKS AND FORMS (yonder's followed.inc; IFRAME.md § As
 * built, F.10.3): what goes on the wire for each, where it is aimed, and
 * each way out of the wait between the ask and the frames' turn. What the
 * browsers do is Chrome 159's and Firefox 161's (kit frames-f3/named,
 * chrome_nt*.txt and firefox_nt*.txt), a row's name saying where yonder
 * differs. What a press reaches is the input suite's; the reading of a
 * link and a form is the DOM host's. */

/* The kid: a link and a form its script names, and a door for the page to
 * run code in it whatever its origin. */
#define FW_KID "<style>html,body{margin:0}a,button{display:block;width:100px;height:25px;margin:0;border:0;padding:0}" \
    "#log{height:20px;margin:0}</style><a id=l href=/to>l</a><form id=f action=/send><input type=hidden name=q value=one>" \
    "<button id=b name=b value=1>go</button></form><p id=log></p><div id=p style=height:4000px>p</div><script>" \
    "var l=document.getElementById('l'),f=document.getElementById('f'),b=document.getElementById('b');" \
    "function L(s){var o=document.getElementById('log');o.textContent+=(o.textContent?'|':'')+s}" \
    "onmessage=function(e){(0,eval)(e.data)}</script>"
#define FW_ORIGIN "https://fixture.test"

static int fw_from;     /* the first request the case made */

/* Every address no case answers: a page that says how it was asked. */
static bool fw_answer(const char *method, const char *url, fake_answer_t *out, char **scratch) {
    char *body=malloc(1024);
    snprintf(body,1024,"<p id=x>%s %s</p>",method,url);
    memset(out,0,sizeof(*out));
    out->method=method; out->url=url; out->status=200; out->reason="OK"; out->headers=FI_HTML_TYPE; out->body=body;
    *scratch=body;
    return true;
}
static const char *fw_short(const char *url) {
    size_t n=strlen(FW_ORIGIN);
    return url[0]=='\0' ? "-" : strncmp(url,FW_ORIGIN,n)==0 && url[n]=='/' ? url+n : url;
}

/* What the case has sent, in order: a frame's as "METHOD /to [body] from
 * /k.html", " pressed" for a person's; then the page's own trip, which the
 * fixture lands nowhere, after "page ". */
static const char *fw_went(void) {
    static char out[2048];
    size_t n=0;
    out[0]='\0';
    for (int i=fw_from;i<nfake_requests && i<FAKE_REQUESTS;i++) {
        const fake_request_t *q=&fake_requests[i];
        char from[256], user[16];
        fake_field(i,"Referer",from,sizeof(from));
        fake_field(i,"Sec-Fetch-User",user,sizeof(user));
        n+=(size_t)snprintf(out+n,sizeof(out)-n,"%s%s %s",n ? ", " : "",q->method,fw_short(q->url));
        if (q->body_len) n+=(size_t)snprintf(out+n,sizeof(out)-n," [%.*s]",(int)q->body_len,q->body);
        n+=(size_t)snprintf(out+n,sizeof(out)-n," from %s%s",fw_short(from),user[0] ? " pressed" : "");
    }
    const yonder_trip_t *t=trip_now();
    if (t!=NULL) {
        bool post=t->has_request && t->request.method==OS64_PAGE_METHOD_POST;
        n+=(size_t)snprintf(out+n,sizeof(out)-n,"%spage %s %s",n ? ", " : "",post ? "POST" : "GET",fw_short(t->url));
        if (post) n+=(size_t)snprintf(out+n,sizeof(out)-n," [%.*s]",(int)t->request.body_len,(const char *)t->request.body);
        snprintf(out+n,sizeof(out)-n," from %s%s",fw_short(trip_line(t)),t->metadata.activation ? " pressed" : "");
    }
    return out;
}

/* The page at /page with the kid at `url` in frame `a`, `more` after it,
 * settled, and whatever is asked from here on answered. */
static Page *fw_open(const char *url, const char *attrs, const char *kid, const char *more, bool modern) {
    fi_frame_attrs=attrs;
    Page *a=fi_page(more,url,kid,modern);
    fi_frame_attrs="";
    fw_from=nfake_requests;
    fake_resolve=fw_answer;
    return a;
}
static void fw_drop(void) {
    fake_resolve=NULL;
    if (g.stream.active) stream_drop();
    if (pool_work.job!=NULL) { yonder_trip_release(pool_work.job,NULL); memset(&pool_work,0,sizeof(pool_work)); }
    frames_load_drop();
}
/* `code` run in the window `window` names from the page, by its own hand:
 * the task ends with the frames' turn still to come. */
static bool fw_tell(const char *window, const char *code) {
    char line[1024];
    snprintf(line,sizeof(line),"%s.postMessage(\"%s\",'*')",window,code);
    return frames_js(line) && script_turn();
}
static void fw_check(bool ok, const char *name) {
    if (!ok) {
        static char record[16384];
        yonder_diag_render(g.page.diag,record,sizeof(record));
        fprintf(stderr,"%s: went [%s], out [%s], status [%s] [%s]\n%s\n",name,fw_went(),probe_text_of("out"),
                g.status_text,g.status_rest,record);
    }
    check(ok,name);
}

/* THE TABLE: `act` runs in the kid (or in the page, `by_page`, with `w` its
 * window), and `went` is what goes on the wire. */
typedef struct {
    const char *name, *act, *went;
    const char *says;       /* a line of the record, NULL for none looked for */
    const char *log;        /* what the kid's log reads after, NULL not asked */
    const char *out;        /* and the page's `out` */
    const char *attrs, *url;
    bool by_page;
} FwRow;
#define FW_OTHER "https://other.test/k.html"

static const FwRow kFwRows[]={
    /* A link, by its target. */
    {.name="a link with no target goes in its frame",.act="l.click()",.went="GET /to from /k.html"},
    {.name="_self goes in the frame",.act="l.target='_SELF';l.click()",.went="GET /to from /k.html"},
    {.name="target='' goes in the frame",.act="l.target='';l.click()",.went="GET /to from /k.html"},
    {.name="_parent goes to the page",.act="l.target='_parent';l.click()",.went="page GET /to from /k.html"},
    {.name="_top goes to the page",.act="l.target='_Top';l.click()",.went="page GET /to from /k.html"},
    {.name="the base's target aims a link",.act="document.head.innerHTML='<base target=_top>';l.click()",
     .went="page GET /to from /k.html"},
    {.name="a link's own target='' takes the base's",
     .act="document.head.innerHTML='<base target=_top>';l.target='';l.click()",.went="page GET /to from /k.html"},
    {.name="a link never in the document",.act="var n=document.createElement('a');n.href='/n';n.click()",
     .went="GET /n from /k.html"},
    {.name="an SVG link's click follows nothing here (DEBTS.md)",
     .act="var n=document.createElementNS('http://www.w3.org/2000/svg','a');n.setAttribute('href','/n');"
          "document.body.appendChild(n);n.dispatchEvent(new MouseEvent('click',{bubbles:true,cancelable:true}))",.went=""},

    /* Whose request it is. */
    {.name="noreferrer sends no Referer from a link",.act="l.rel='noreferrer';l.click()",.went="GET /to from -"},
    {.name="and none to the page",.act="l.rel='noreferrer';l.target='_top';l.click()",.went="page GET /to from -"},
    {.name="noopener alone keeps it",.act="l.rel='noopener';l.click()",.went="GET /to from /k.html"},
    {.name="a form's noreferrer keeps it",.act="f.rel='noreferrer';f.submit()",.went="GET /send?q=one from /k.html"},
    /* The policy is the act's: what the document says while the ask waits
     * for the frames' turn is the next request's. */
#define FW_SAYS(word) "document.head.innerHTML='<meta name=referrer content=" word ">';"
    {.name="a link keeps the policy it was clicked under",.act="l.click();" FW_SAYS("no-referrer"),.went="GET /to from /k.html"},
    {.name="and gains no looser one",.act=FW_SAYS("no-referrer") "l.click();" FW_SAYS("unsafe-url"),.went="GET /to from -"},
    {.name="one aimed at the page keeps it",.act="l.target='_top';" FW_SAYS("origin") "l.click();" FW_SAYS("unsafe-url"),
     .went="page GET /to from /"},
    {.name="and a frame's form",.act=FW_SAYS("no-referrer") "f.submit();" FW_SAYS("unsafe-url"),.went="GET /send?q=one from -"},
    {.name="another origin's frame sends its own origin to its own server",.url=FW_OTHER,.act="l.click()",
     .went="GET https://other.test/to from https://other.test/k.html"},

    /* A form. */
    {.name="submit() goes in the frame",.act="f.submit()",.went="GET /send?q=one from /k.html"},
    {.name="a button's click sends the button",.act="b.click()",.went="GET /send?q=one&b=1 from /k.html"},
    {.name="requestSubmit(button) too",.act="f.requestSubmit(b)",.went="GET /send?q=one&b=1 from /k.html"},
    {.name="a POST sends its body in the frame",.act="f.method='post';b.click()",.went="POST /send [q=one&b=1] from /k.html"},
    {.name="a POST to _parent sends its body in the page",.act="f.method='post';f.target='_parent';f.submit()",
     .went="page POST /send [q=one] from /k.html"},
    {.name="a button's formtarget wins over the form's",
     .act="f.target='_top';b.setAttribute('formtarget','_self');b.click()",.went="GET /send?q=one&b=1 from /k.html"},
    {.name="submit() reads the form's",.act="f.target='_top';b.setAttribute('formtarget','_self');f.submit()",
     .went="page GET /send?q=one from /k.html"},
    {.name="a form changed after its submission goes as it was",
     .act="f.method='post';f.submit();f.q.value='two';f.action='/no';f.target='_top'",.went="POST /send [q=one] from /k.html"},
    {.name="a form removed after it goes",.act="f.submit();f.remove()",.went="GET /send?q=one from /k.html"},
    {.name="a cancelled submit sends nothing",.act="f.onsubmit=function(){return false};b.click()",.went=""},
    {.name="a dialog form sends nothing",.act="f.method='dialog';f.submit()",.went=""},
    {.name="a POST to the document's own address and a place in it is a request",
     .act="f.method='post';f.action='#p';f.submit()",.went="POST /k.html [q=one] from /k.html"},

    /* The last asked for a window is the one that goes. */
    {.name="two links: the last",.act="l.click();l.href='/two';l.click()",.went="GET /two from /k.html"},
    {.name="a link and a form: the last",.act="l.click();f.submit()",.went="GET /send?q=one from /k.html"},
    {.name="a link and then a location: the location",.act="l.click();location.href='/loc'",.went="GET /loc from /k.html"},
    {.name="a location and then a link: the link",.act="location.href='/loc';l.click()",.went="GET /to from /k.html"},
    {.name="a src set after a link: the src",.by_page=true,.act="w.l.click();a.src='/src'",.went="GET /src from /page"},
    {.name="a link after a src: the link",.by_page=true,.act="a.src='/src';w.l.click()",.went="GET /to from /k.html"},
    {.name="a srcdoc set after a link: the srcdoc",.by_page=true,.act="w.l.click();a.srcdoc='<p id=x>doc</p>'",.went=""},
    {.name="document.open() on the frame lets go of it",.by_page=true,
     .act="w.l.click();w.document.open();w.document.write('<p id=log>new</p>');w.document.close()",.went="",.log="new"},
    {.name="a link to the page, then the page's location: the location",.by_page=true,
     .act="w.l.target='_top';w.l.click();location.href='/mine'",.went="page GET /mine from /page"},
    {.name="the page's location, then a frame's link to it: the link",.by_page=true,
     .act="location.href='/mine';w.l.target='_top';w.l.click()",.went="page GET /to from /k.html"},
    {.name="the page's own link, then a frame's to it: the frame's",.by_page=true,
     .act="var n=document.createElement('a');n.href='/mine';n.click();w.l.target='_top';w.l.click()",
     .went="page GET /to from /k.html"},
    {.name="a frame's link to the page, then the page's own link: the page's",.by_page=true,
     .act="w.l.target='_top';w.l.click();var n=document.createElement('a');n.href='/mine';n.click()",
     .went="page GET /mine from /page"},
    {.name="a link to the page and one in the frame go to both",.act="l.click();l.target='_top';l.href='/two';l.click()",
     .went="GET /to from /k.html, page GET /two from /k.html"},

    /* The asker or its target gone before the turn. */
    {.name="the frame removed after its link to the page: the page goes",.by_page=true,
     .act="w.l.target='_top';w.l.click();a.remove()",.went="page GET /to from /k.html"},
    {.name="the frame removed after a link in it: nothing",.by_page=true,.act="w.l.click();a.remove()",.went=""},
    {.name="the frame removed by the click's own listener: nothing",.by_page=true,
     .act="w.l.target='_top';w.l.onclick=function(){a.remove()};w.l.click()",.went=""},

    /* A place in the frame's own document, and beside something waiting. */
    {.name="#p moves in the document",.act="onhashchange=function(){L('at '+location.hash)};l.href='#p';l.click()",.went="",
     .log="at #p"},
    {.name="#p beside a location goes nowhere",.act="location.href='/loc';l.href='#p';l.click()",.went="GET /loc from /k.html"},
    {.name="#p beside a followed link goes nowhere",.act="l.click();l.href='#p';l.click()",.went="GET /to from /k.html"},
    {.name="#p beside a POST to a place in the document goes nowhere",
     .act="f.method='post';f.action='#p';f.submit();l.href='#p';l.click()",.went="POST /k.html [q=one] from /k.html"},
    {.name="#p and then #log: the last",.act="onhashchange=function(){L(location.hash)};l.href='#p';l.click();"
     "l.href='#log';l.click()",.went="",.log="#log"},
    {.name="the page's own #p beside a location of its goes nowhere",.by_page=true,
     .act="location.href='/mine';var n=document.createElement('a');n.href='#out';n.click()",
     .went="page GET /mine from /page"},
    {.name="the page's own #p beside a frame's link to it goes nowhere",.by_page=true,
     .act="w.l.target='_top';w.l.click();var n=document.createElement('a');n.href='#out';n.click()",
     .went="page GET /to from /k.html"},
    /* And a script's own move within the document beside a link that leaves
     * it (chrome_nt_js2.txt). */
    {.name="a link, then location.hash: the link",.act="l.click();location.hash='p'",.went="GET /to from /k.html"},
    {.name="a link, then replace() of a place: the link",.act="l.click();location.replace('#p')",.went="GET /to from /k.html"},
    {.name="a location, then location.hash: the place, where browsers go to the location (DEBTS.md)",
     .act="onhashchange=function(){L(location.hash)};location.href='/loc';location.hash='p'",.went="",.log="#p"},
    {.name="a link to #p, then location.hash: the last",
     .act="onhashchange=function(){L(location.hash)};l.href='#p';l.click();location.hash='log'",.went="",.log="#log"},
    {.name="a link, then a reload of a document at a place: the reload",
     .act="history.replaceState(null,'','#p');l.click();location.reload()",.went="GET /k.html from /k.html"},
    {.name="a link, then a location of code: both",
     .act="l.click();location.href='javascript:void(parent.document.getElementById(\\\\'out\\\\').textContent=\\\\'ran\\\\')'",
     .went="GET /to from /k.html",.out="ran"},
    {.name="a link to the page, then the page's location.hash: the link",.by_page=true,
     .act="w.l.target='_top';w.l.click();location.hash='out'",.went="page GET /to from /k.html"},
    {.name="and the frame's of the page: the link",.act="l.target='_top';l.click();top.location.hash='out'",
     .went="page GET /to from /k.html"},
    {.name="a link to the page, then the page's form that goes nowhere: the link",.by_page=true,
     .act="w.l.target='_top';w.l.click();var n=document.createElement('form');n.method='dialog';"
          "document.body.appendChild(n);n.submit()",.went="page GET /to from /k.html"},

    /* A script's address. */
    {.name="javascript: runs in the frame",.act="l.href='javascript:void L(1)';l.click()",.went="",.log="1"},
    {.name="as a form's action too",.act="f.action='javascript:void L(1)';f.submit()",.went="",.log="1"},
    {.name="aimed at a page of its origin it runs there",
     .act="l.href='javascript:void(document.getElementById(\\\\'out\\\\').textContent=\\\\'top\\\\')';l.target='_top';l.click()",
     .went="",.log="",.out="top"},
    {.name="aimed at a page of another origin it runs nowhere",.url=FW_OTHER,
     .act="l.href='javascript:void L(1)';l.target='_top';l.click()",.went="",.log=""},
    {.name="aimed at _blank it runs in the frame (DIVERGENCES.md)",.act="l.href='javascript:void L(1)';l.target='_blank';l.click()",
     .went="",.log="1"},
    {.name="followed after a location it lets go of nothing",.act="location.href='/loc';l.href='javascript:void 0';l.click()",
     .went="GET /loc from /k.html"},

    /* An address no frame loads leaves the frame. */
    {.name="mailto: leaves the frame as it is",.act="l.href='mailto:x@example.test';l.click()",.went="",
     .says="not navigated:",.log=""},
    {.name="an address that does not parse goes nowhere",.act="l.href='http://[bad';l.click()",.went="",.says="link refused",
     .log=""},
    {.name="a file's address from a web page goes nowhere",.act="l.href='file:///etc/os64.conf';l.click()",.went="",
     .says="not navigated:",.log=""},

    /* Who may navigate the page (chrome_nt_xsite.txt; with no press this
     * refuses what that headless Chrome lets through, as Firefox does). */
    {.name="_top from another origin's frame, no press, is refused",.url=FW_OTHER,.act="l.target='_top';l.click()",.went="",
     .says="without the person's activation"},
    {.name="_parent from it the same",.url=FW_OTHER,.act="l.target='_parent';l.click()",.went="",
     .says="without the person's activation"},
    {.name="a sandbox without the token refuses _top",.attrs=" sandbox='allow-scripts allow-same-origin'",
     .act="l.target='_top';l.click()",.went="",.says="its sandbox does not allow"},
    {.name="and its form's",.attrs=" sandbox='allow-scripts allow-same-origin allow-forms'",
     .act="f.target='_parent';f.submit()",.went="",.says="its sandbox does not allow"},
    {.name="with allow-top-navigation it goes, naming no address",.attrs=" sandbox='allow-scripts allow-top-navigation'",
     .act="l.target='_top';l.click()",.went="page GET /to from -"},
    {.name="with the by-user-activation token and no press it is refused",
     .attrs=" sandbox='allow-scripts allow-top-navigation-by-user-activation'",.act="l.target='_top';l.click()",.went="",
     .says="its sandbox does not allow"},
    {.name="a sandboxed frame navigates itself, naming no address",.attrs=" sandbox=allow-scripts",.act="l.click()",
     .went="GET /to from -"},
    {.name="a sandbox without allow-forms sends no form",.attrs=" sandbox=allow-scripts",.act="f.submit()",.went="",
     .says="the sandbox has no allow-forms"},
};

static void fw_rows(void) {
    char name[256];
    for (size_t i=0;i<sizeof(kFwRows)/sizeof(kFwRows[0]);i++) {
        const FwRow *r=&kFwRows[i];
        Page *a=fw_open(r->url!=NULL ? r->url : FW_ORIGIN "/k.html",r->attrs!=NULL ? r->attrs : "",FW_KID,"",true);
        bool told;
        if (r->by_page) {
            char code[1024];
            snprintf(code,sizeof(code),"var a=document.getElementById('a'),w=a.contentWindow;%s",r->act);
            told=frames_js(code);
        } else {
            told=fw_tell("frames[0]",r->act);
        }
        /* The act's task over, nothing has gone yet but what the page asked
         * of itself. */
        bool waited=nfake_requests==fw_from;
        fi_settle();
        fi_settle();
        snprintf(name,sizeof(name),"followed: %s",r->name);
        const char *log=r->log!=NULL ? frames_text_in(frames_of(&g.page,"a"),"log") : NULL;
        bool ok=a!=NULL && told && waited && os64_streq(fw_went(),r->went) && (r->says==NULL || frames_record_has(r->says)) &&
                (log==NULL || os64_streq(log,r->log)) && (r->out==NULL || probe_text_is("out",r->out)) && s_pages_followed==0;
        if (!ok) fprintf(stderr,"%s: want [%s], told %d, waited %d, waiting %d, log [%s]\n",name,r->went,told,waited,
                         (int)s_pages_followed,log!=NULL ? log : "(not asked)");
        fw_check(ok,name);
        fw_drop();
    }
}

/* From a frame in a frame: _parent is the frame between, and _top the page. */
static void fw_depth(void) {
    static const struct { const char *act, *went, *name; } rows[]={
        {"l.click()","GET /to from /k.html","a grandchild's link goes in it"},
        {"l.target='_parent';l.click()","GET /to from /k.html","_parent goes in the frame round it"},
        {"l.target='_top';l.click()","page GET /to from /k.html","_top goes to the page"},
        {"f.method='post';f.target='_parent';f.submit()","POST /send [q=one] from /k.html","a POST to _parent too"},
    };
    char name[160];
    for (size_t i=0;i<sizeof(rows)/sizeof(rows[0]);i++) {
        fake_answer(NULL,FW_ORIGIN "/k.html",200,FI_HTML_TYPE,FW_KID);
        Page *m=fw_open(FW_ORIGIN "/m.html","","<iframe id=g src=/k.html></iframe>","",true);
        fi_settle();
        bool kid=m!=NULL && frames_of(m,"g")!=NULL;
        bool told=fw_tell("frames[0].frames[0]",rows[i].act);
        fi_settle();
        fi_settle();
        snprintf(name,sizeof(name),"followed: %s",rows[i].name);
        m=frames_of(&g.page,"a");
        /* Which of the two frames landed on it. */
        const Page *g1=m!=NULL ? frames_of(m,"g") : NULL;
        bool between=frames_text_in(m,"x")[0]!='\0', in=frames_text_in(g1,"x")[0]!='\0';
        fw_check(kid && told && os64_streq(fw_went(),rows[i].went) && in==(i==0) && between==(i==1 || i==3),name);
        fw_drop();
    }
    /* A sandboxed frame may not navigate the frame between, its parent. */
    fake_answer(NULL,FW_ORIGIN "/k.html",200,FI_HTML_TYPE,FW_KID);
    (void)fw_open(FW_ORIGIN "/m.html","","<iframe id=g sandbox='allow-scripts allow-same-origin allow-top-navigation' "
                  "src=/k.html></iframe>","",true);
    fi_settle();
    bool told=fw_tell("frames[0].frames[0]","l.target='_parent';l.click()");
    fi_settle();
    fw_check(told && fw_went()[0]=='\0' && frames_record_has("its sandbox does not allow"),
             "followed: a sandboxed frame's _parent that is not the page is refused, whatever its tokens");
    fw_drop();
    /* The frame between taken away in the click's task: the grandchild goes
     * with it. */
    fake_answer(NULL,FW_ORIGIN "/k.html",200,FI_HTML_TYPE,FW_KID);
    (void)fw_open(FW_ORIGIN "/m.html","","<iframe id=g src=/k.html></iframe>","",true);
    fi_settle();
    told=frames_js("frames[0].frames[0].l.click();document.getElementById('a').remove()");
    bool waited=s_pages_followed==1;
    fi_settle();
    fw_check(told && waited && fw_went()[0]=='\0' && s_pages_followed==0,
             "followed: a link in a frame whose parent frame is removed after it: nothing");
    fw_drop();
    /* So does a location of code, which would run in this same turn. */
    fake_answer(NULL,FW_ORIGIN "/k.html",200,FI_HTML_TYPE,FW_KID);
    (void)fw_open(FW_ORIGIN "/m.html","","<iframe id=g src=/k.html></iframe>","",true);
    fi_settle();
    told=frames_js("frames[0].frames[0].location='javascript:void(top.document.getElementById(\"out\").textContent=\"ran\")';"
                   "document.getElementById('a').remove()");
    fi_settle();
    fw_check(told && !probe_text_is("out","ran"),
             "followed: a location of code in a frame whose parent frame is removed after it: nothing");
    fw_drop();
}

/* A person's javascript: link in a frame of an opaque origin whose document
 * no script has run in: it asks itself, and runs. */
static void fw_opaque(bool modern) {
    probe_modern_off=!modern;
    frames_load_page(FI_PARENT "<iframe id=a src=\"data:text/html,<style>html,body{margin:0}a{display:block;width:100px;"
        "height:25px}</style><a href='javascript:void(document.getElementById(`x`).textContent=`ran`)'>l</a><p id=x>-</p>\">"
        "</iframe>",FW_ORIGIN "/page",true);
    probe_modern_off=false;
    fi_settle();
    fi_settle();
    fw_from=nfake_requests;
    Page *a=frames_of(&g.page,"a");
    bool bare=a!=NULL && a->frame_host==NULL && os64_streq(frames_text_in(a,"x"),"-");
    fi_ui_click(110,60);
    fi_settle();
    fw_check(bare && os64_streq(frames_text_in(frames_of(&g.page,"a"),"x"),"ran"),
             modern ? "followed (modern): a javascript: link in a data: frame no script has run in runs"
                    : "followed (classic): a javascript: link in a data: frame no script has run in runs");
    fw_drop();
}

/* A PERSON'S OWN, under each input: pressed, the request says so, and a
 * press lets another origin's frame navigate the page. */
static void fw_pressed(bool modern) {
    static const struct { const char *kid, *went, *name; int32_t y; bool other; } rows[]={
        {"","GET /to from /k.html pressed","a link pressed",60,false},
        {"l.setAttribute('target','_top')","page GET /to from /k.html pressed","a link to _top pressed",60,false},
        {"l.setAttribute('target','_top')","page GET https://other.test/to from https://other.test/k.html pressed",
         "a link to _top pressed in another origin's frame",60,true},
        {"","GET /send?q=one&b=1 from /k.html pressed","a button pressed",85,false},
        {"f.setAttribute('method','post')","POST /send [q=one&b=1] from /k.html pressed","a POST's button pressed",85,false},
        {"f.setAttribute('method','post');f.setAttribute('target','_top')",
         "page POST /send [q=one&b=1] from /k.html pressed","a POST's to _top",85,false},
        /* What a submit listener does to the button stops nothing
         * (chrome_nt_sub.txt). */
        {"f.addEventListener('submit',function(){b.setAttribute('disabled','')})","GET /send?q=one from /k.html pressed",
         "a button its submit disables",85,false},
        {"f.addEventListener('submit',function(){b.parentNode.removeChild(b)})","GET /send?q=one from /k.html pressed",
         "a button its submit removes",85,false},
        {"f.addEventListener('submit',function(){b.setAttribute('type','button')})",
         "GET /send?q=one from /k.html pressed","a button its submit retypes",85,false},
        {"f.addEventListener('submit',function(){f.parentNode.removeChild(f)})","","a form its submit takes out",85,false},
        {"f.addEventListener('submit',function(e){e.preventDefault()})","","a form its submit cancels",85,false},
    };
    char name[200], kid[2048];
    for (size_t i=0;i<sizeof(rows)/sizeof(rows[0]);i++) {
        snprintf(kid,sizeof(kid),FW_KID "<script>%s</script>",rows[i].kid);
        Page *a=fw_open(rows[i].other ? FW_OTHER : FW_ORIGIN "/k.html","",kid,"",modern);
        fi_ui_click(110,rows[i].y);
        fi_settle();
        fi_settle();
        snprintf(name,sizeof(name),"followed (%s): %s",modern ? "modern" : "classic",rows[i].name);
        fw_check(a!=NULL && os64_streq(fw_went(),rows[i].went) && s_pages_followed==0,name);
        fw_drop();
    }
    /* A link its binding followed is not the window's to follow again: one
     * that opens a window is counted, where a second load takes the first
     * one's place and shows nothing. */
    Page *a=fw_open(FW_ORIGIN "/k.html","",FW_KID "<script>l.setAttribute('target','nobody')</script>","",modern);
    fi_ui_click(110,60);
    links_counts_t c;
    memset(&c,0,sizeof(c));
    if (s_links!=NULL) links_counts(s_links,&c);
    if (s_links!=NULL) windows_table_free();
    fi_settle();
    fw_check(a!=NULL && fw_went()[0]=='\0' && c.opened==1 && c.found==0 && c.asked==0,
             modern ? "followed (modern): a link pressed is followed once"
                    : "followed (classic): a link pressed is followed once");
    fw_drop();
}

/* The page's own button, disabled or taken away by its submit listener:
 * the form goes, the button's own value with it only if it still has one. */
static void fw_root_button(bool modern) {
    static const struct { const char *act, *to, *name; } rows[]={
        {"","/send?q=one&b=1","a page's button pressed"},
        {"b.setAttribute('disabled','')","/send?q=one","a page's button its submit disables"},
        {"b.parentNode.removeChild(b)","/send?q=one","a page's button its submit removes"},
        {"f.parentNode.removeChild(f)","","a page's form its submit takes out"},
    };
    char name[200], html[1024];
    for (size_t i=0;i<sizeof(rows)/sizeof(rows[0]);i++) {
        snprintf(html,sizeof(html),"<style>html,body{margin:0}button{display:block;width:100px;height:25px;margin:0;border:0;"
                 "padding:0}</style><form id=f action=/send><input type=hidden name=q value=one><button id=b name=b value=1>go"
                 "</button></form><script>var f=document.getElementById('f'),b=document.getElementById('b');"
                 "f.addEventListener('submit',function(){%s})</script>",rows[i].act);
        probe_modern_off=!modern;
        frames_load_page(html,FW_ORIGIN "/page",true);
        probe_modern_off=false;
        fi_settle();
        fi_view();
        forms_place();
        fi_ui_click(50,12);
        (void)view_turns();
        const yonder_trip_t *t=trip_now();
        snprintf(name,sizeof(name),"followed (%s): %s",modern ? "modern" : "classic",rows[i].name);
        bool ok=t!=NULL ? os64_streq(fw_short(t->url),rows[i].to) && t->metadata.activation : rows[i].to[0]=='\0';
        if (!ok) fprintf(stderr,"%s: trip [%s]\n",name,t!=NULL ? t->url : "");
        check(ok,name);
        fw_drop();
    }
}

/* What comes back: a page is the frame's new document, a 204 leaves the one
 * it had, and a POST's body goes under its own type. */
static void fw_answers(void) {
    Page *a=fw_open(FW_ORIGIN "/k.html","",FW_KID,"",true);
    check(fw_tell("frames[0]","f.method='post';f.submit()"),"followed: a POST asked");
    a=frames_of(&g.page,"a");
    check(a!=NULL && a->followed!=NULL && s_pages_followed==1 && fw_went()[0]=='\0',
          "followed: a form waits on the Page it is aimed at until the frames' turn");
    fi_settle();
    a=frames_of(&g.page,"a");
    fw_check(a!=NULL && os64_streq(frames_text_in(a,"x"),"POST https://fixture.test/send") &&
             os64_streq(fake_requests[fw_from].content_type,"application/x-www-form-urlencoded") &&
             os64_streq(a->way.url,FW_ORIGIN "/send"),
             "followed: a POST's answer is the frame's document, asked under the form's type");
    /* Its load is a GET again (DEBTS.md). */
    check(frames_js("frames[0].location.reload()"),"followed: the POST's document reloaded");
    fi_settle();
    fw_check(strstr(fw_went(),", GET /send from")!=NULL,"followed: a reload of a POST's document is a GET (DEBTS.md)");
    fw_drop();

    fake_answer(NULL,FW_ORIGIN "/nc",204,"","");
    a=fw_open(FW_ORIGIN "/k.html","",FW_KID,"",true);
    fake_answer(NULL,FW_ORIGIN "/nc",204,"","");
    check(fw_tell("frames[0]","L('kept');l.href='/nc';l.click()"),"followed: a 204's link");
    fi_settle();
    a=frames_of(&g.page,"a");
    fw_check(fi_asked(FW_ORIGIN "/nc")==1 && os64_streq(frames_text_in(a,"log"),"kept"),
             "followed: a 204 leaves the frame the document it had");
    fw_drop();

    /* A blob: address, revoked in the same task. */
    a=fw_open(FW_ORIGIN "/k.html","",FW_KID,"",true);
    check(fw_tell("frames[0]","var u=URL.createObjectURL(new Blob(['<p id=x>blob</p>'],{type:'text/html'}));l.href=u;"
                  "l.click();URL.revokeObjectURL(u)"),"followed: a blob: address's link");
    fi_settle();
    fw_check(os64_streq(frames_text_in(frames_of(&g.page,"a"),"x"),"blob"),
             "followed: a blob: address followed and revoked in one task shows its document");
    fw_drop();

    /* And one aimed at a window, which could not load it. */
    a=fw_open(FW_ORIGIN "/k.html","",FW_KID,"",true);
    check(fw_tell("frames[0]","l.href=URL.createObjectURL(new Blob(['<p id=x>blob</p>'],{type:'text/html'}));"
                  "l.target='_blank';l.click()"),"followed: a blob: address's link to a window");
    fi_settle();
    fw_check(os64_streq(frames_text_in(frames_of(&g.page,"a"),"x"),"blob"),
             "followed: a blob: address aimed at a window shows its document in the frame");
    fw_drop();
}

/* A place in a document whose one script is its body's onhashchange: the
 * move admits it, and with `modern` on it hears it (without, onhashchange is
 * no handler and the event is not there: libdom's modern.c); one with no
 * such attribute stays without a window. */
static void fw_handler(bool modern) {
    static const char *const bodies[]={
        "<body onhashchange=\"document.getElementById('x').textContent=location.hash\">", "<body>"};
    char kid[1024], name[160];
    for (int i=0;i<2;i++) {
        snprintf(kid,sizeof(kid),"<style>html,body{margin:0}a{display:block;width:100px;height:25px}</style>%s"
                 "<a href='#here'>l</a><p id=x>-</p>",bodies[i]);
        Page *a=fw_open(FW_ORIGIN "/k.html","",kid,"",modern);
        bool bare=a!=NULL && a->frame_host==NULL;
        fi_ui_click(110,60);
        fi_settle();
        a=frames_of(&g.page,"a");
        snprintf(name,sizeof(name),"followed (%s): a place's link in a frame no script has admitted, %s",
                 modern ? "modern" : "classic",i==1 ? "admits nothing" : modern ? "its body's onhashchange hears it"
                                                                                : "its address moves");
        fw_check(bare && a!=NULL && os64_streq(a->way.url,FW_ORIGIN "/k.html#here") && fw_went()[0]=='\0' &&
                 os64_streq(frames_text_in(a,"x"),i==0 && modern ? "#here" : "-") && (a->frame_host!=NULL)==(i==0),
                 name);
        fw_drop();
    }
}

/* A link pressed in a frame is followed in the frames' turn, which comes
 * after the pages' in a pass, so that pass rings for the one that runs what
 * the link left, with nothing else on the page to do it: passes run while
 * they ring, and the last does not. */
static bool fw_pass(void) {
    bool stream=stream_turn();
    bool more=frames_load_turn();
    bool coming=coming_turn();
    bool ready=script_turn();
    frames_turn();
    bool rang=frames_load_bell(more);
    return script_followup(ready,false) || rang || stream || coming;
}
/* The turns of a page still arriving come before the frames' loads' and the
 * frames' turn, so what those leave it (a frame that failed as its load
 * started, a file: address with no file; a javascript: address given its
 * frame) is for the next pass, whatever the shown page's turn finds. */
static void fw_arriving(void) {
    static const struct { const char *frame, *says, *name; bool failed; } rows[]={
        {"src=missing.html onload=\"document.getElementById('out').textContent='loaded'\"","loaded",
         "followed: a frame that fails on a page still arriving: its iframe's load runs before the page's script comes",true},
        {"src=\"javascript:void(parent.document.getElementById('out').textContent='ran')\"","ran",
         "followed: a javascript: address in a frame of a page still arriving runs before the page's script comes",false}};
    char page[512];
    for (size_t i=0;i<sizeof(rows)/sizeof(rows[0]);i++) {
        pool_open=true; g.pool=(os64_work_pool_t *)&pool_fake;
        snprintf(page,sizeof(page),"<p id=out>-</p><iframe id=a %s></iframe>"
                 "<script src=http://fixture.test/hold.js></script><p>",rows[i].frame);
        fake_put("/home/page.html",page,strlen(page));
        stream_window();
        g.scripts_on=true; g.script_ms=5000; now_ms=100;
        start_trip("file:///home/page.html",NULL,NULL,NAV_GO,WAY_BY_BROWSER,NULL);
        int n=0;
        while (n<200 && fw_pass()) n++;
        Page *a=g.stream.active ? frames_of(&g.stream.page,"a") : NULL;
        bool good=n<200 && a!=NULL && a->frame_failed==rows[i].failed && g.stream.stopped &&
                  os64_streq(frames_text_in(&g.stream.page,"out"),rows[i].says);
        check(good,rows[i].name);
        if (!good) fprintf(stderr,"followed: %d passes, arriving %d, stopped %d, frame %s, said %s\n",n,g.stream.active,
                           g.stream.stopped,a==NULL ? "none" : a->frame_failed ? "failed" : "not failed",
                           g.stream.active ? frames_text_in(&g.stream.page,"out") : "?");
        loop_drop();
        pool_open=false; g.pool=NULL;
        /* No later case's page of this name is this file. */
        fake_files[fake_file("/home/page.html")].used=false;
    }
}
/* Work queued inside the shown page's own turn, which then answers that it
 * ran nothing: a frame owed more loads than a turn has steps, none of them
 * heard. The turn's end drops a task's mark and not this one, so the loop
 * goes round until all are taken, and then sleeps. */
static void fw_in_turn(void) {
    Page *a=fw_open(FW_ORIGIN "/k.html","","<p>k","",true);
    int before=0, n=0;
    while (before<50 && fw_pass()) before++;
    bool still=a!=NULL && before<50 && !fw_pass() && a->frame_events_owed==0;
    for (int i=0;still && i<12;i++) frame_owe(a,FRAME_OWES_ELEMENT_LOAD);
    /* The bell for the owing itself: what is left is what a turn leaves. */
    s_work_left=false;
    bool nothing=!script_turn() && s_work_left && a!=NULL && a->frame_element_loads==7;
    while (n<50 && script_followup(false,false)) { n++; (void)script_turn(); }
    bool good=still && nothing && n==2 && a->frame_element_loads==0 && a->frame_events_owed==0;
    fw_check(good,"followed: work a turn that ran no script leaves is rung for until it is done");
    if (!good) fprintf(stderr,"followed: still %d, nothing %d, %d passes, %d loads owed\n",still,nothing,n,
                       a!=NULL ? a->frame_element_loads : -1);
    fw_drop();
}
/* A full screen request a frame's script makes is refused (yonder gives no
 * frame a full screen host) at the frame's view step, which has a cadence:
 * the asking marks the step owed, the ticker is told of it, and the pass it
 * wakes runs the event, with nothing moved in the frame's view. */
static void fw_refused_full_screen(void) {
    Page *a=fw_open(FW_ORIGIN "/k.html","","<p id=x>-</p><script>onmessage=e=>(0,eval)(e.data);"
        "document.onfullscreenerror=()=>{document.getElementById('x').textContent='refused'}</script>","",true);
    int before=0, n=0;
    now_ms+=2*YONDER_SCRIPTS_VIEW_CADENCE_MS;   /* the views' first steps, done and paid */
    while (before<50 && fw_pass()) before++;
    pictures_schedule();
    bool still=a!=NULL && before<50 && !a->frame_view_owed && ticker_due>now_ms+YONDER_SCRIPTS_VIEW_CADENCE_MS;
    bool told=still && frames_js("frames[0].postMessage(\"document.body.requestFullscreen().catch(()=>0)\",'*')");
    while (n<50 && fw_pass()) n++;
    pictures_schedule();
    bool timed=ticker_due<=now_ms+YONDER_SCRIPTS_VIEW_CADENCE_MS;
    if (timed && ticker_due>now_ms) now_ms=ticker_due;
    while (n<50 && fw_pass()) n++;
    bool good=told && n<50 && timed && os64_streq(frames_text_in(a,"x"),"refused") && !a->frame_view_owed;
    fw_check(good,"followed: a frame's refused full screen is heard at the view step its asking has the loop wake for");
    if (!good) fprintf(stderr,"followed: still %d (%d passes), told %d, %d passes, timed %d, said %s\n",still,before,
                       told,n,timed,a!=NULL ? frames_text_in(a,"x") : "?");
    fw_drop();
}
static void fw_rings(void) {
    static const struct { const char *link, *says, *name; } rows[]={
        {"href='#here'","#here","a place in the frame: its hashchange"},
        {"href='/page#out' target=_top","page #out","a place in the page: the page's hashchange"},
        {"href='about:blank'","loaded","an empty document: its iframe's load"}};
    char kid[512], name[200];
    for (size_t i=0;i<sizeof(rows)/sizeof(rows[0]);i++) {
        snprintf(kid,sizeof(kid),"<style>html,body{margin:0}a{display:block;width:100px;height:25px}</style>"
                 "<body onhashchange='parent.say(location.hash)'><a %s>l</a><iframe name=b></iframe>",rows[i].link);
        Page *a=fw_open(FW_ORIGIN "/k.html","",kid,"<script>function say(t){"
            "document.getElementById('out').textContent=t}onhashchange=()=>say('page '+location.hash)</script>",true);
        int before=0, n=0;
        while (before<50 && fw_pass()) before++;
        bool still=a!=NULL && frames_js("document.getElementById('a').onload=()=>say('loaded')");
        while (before<50 && fw_pass()) before++;
        still=still && before<50 && !fw_pass() && probe_text_of("out")[0]=='\0';
        fi_ui_click(110,60);
        while (n<50 && fw_pass()) n++;
        script_rebuild();
        snprintf(name,sizeof(name),"followed: a pressed link rings the loop for what it leaves, and no more: %s",rows[i].name);
        bool good=still && n>0 && n<50 && probe_text_is("out",rows[i].says);
        fw_check(good,name);
        if (!good) fprintf(stderr,"followed: still %d (%d passes), %d passes, said %s\n",still,before,n,probe_text_of("out"));
        fw_drop();
    }
}

/* _blank, by whether windows may open: under `popups = off` it goes in the
 * frame itself. */
static void fw_blank(void) {
    static const struct { const char *act, *went, *name; bool off, asks; } rows[]={
        {"l.target='_blank';l.click()","","a _blank link asks for a window",false,true},
        {"f.target='_blank';f.submit()","","a _blank GET form asks for one",false,true},
        {"f.method='post';f.target='_blank';f.submit()","","a _blank POST form asks for one",false,true},
        {"l.target='_blank';l.click()","GET /to from /k.html","with popups off a _blank link goes in the frame",true,false},
        {"f.method='post';f.target='_blank';f.submit()","POST /send [q=one] from /k.html",
         "with popups off a _blank POST form goes in the frame",true,false},
    };
    links_popups_t popups=s_popups;
    char name[160];
    for (size_t i=0;i<sizeof(rows)/sizeof(rows[0]);i++) {
        s_popups=rows[i].off ? LINKS_POPUPS_OFF : LINKS_POPUPS_ASK;
        uint64_t in_place=s_aimed_in_place;
        (void)fw_open(FW_ORIGIN "/k.html","",FW_KID,"",true);
        bool told=fw_tell("frames[0]",rows[i].act);
        links_counts_t c;
        memset(&c,0,sizeof(c));
        if (s_links!=NULL) links_counts(s_links,&c);
        bool asked=c.asked==1 && g.asker==ASK_WINDOW;
        if (g.asker==ASK_WINDOW) bar_answered(false);
        fi_settle();
        snprintf(name,sizeof(name),"followed: %s",rows[i].name);
        fw_check(told && asked==rows[i].asks && os64_streq(fw_went(),rows[i].went) &&
                 s_aimed_in_place==in_place+(rows[i].off ? 1u : 0u),name);
        fw_drop();
        if (s_links!=NULL) windows_table_free();
    }
    s_popups=popups;
}

/* A page with its scripts off has a frame's links and forms all the same,
 * a person's alone, and says so of a script's address. */
static void fw_scripts_off(void) {
    static const struct { const char *kid, *went, *name; int32_t y; } rows[]={
        {"<a href=/to>l</a>","GET /to from /k.html pressed","a link pressed",60},
        {"<a href=/to target=_top>l</a>","page GET /to from /k.html pressed","a link to _top pressed",60},
        {"<form action=/send method=post><input type=hidden name=q value=one><button>go</button></form>",
         "POST /send [q=one] from /k.html pressed","a POST's button pressed",60},
        {"<a href='javascript:void 0'>l</a>","","a javascript: link pressed",60},
        {"<a href='#p'>l</a><p id=p>p</p>","","a place's link pressed",60},
    };
    char name[160], html[1024], kid[1024];
    for (size_t i=0;i<sizeof(rows)/sizeof(rows[0]);i++) {
        snprintf(kid,sizeof(kid),"<style>html,body{margin:0}a,button{display:block;width:100px;height:25px;margin:0;border:0;"
                 "padding:0}</style>%s",rows[i].kid);
        fake_answer(NULL,FW_ORIGIN "/k.html",200,FI_HTML_TYPE,kid);
        snprintf(html,sizeof(html),FI_PARENT "<iframe id=a src=/k.html></iframe>");
        frames_load_page(html,FW_ORIGIN "/page",false);
        fi_settle();
        fi_settle();
        fw_from=nfake_requests;
        fake_resolve=fw_answer;
        fi_ui_click(110,rows[i].y);
        fi_settle();
        snprintf(name,sizeof(name),"followed (scripts off): %s",rows[i].name);
        fw_check(os64_streq(fw_went(),rows[i].went) && s_pages_followed==0 &&
                 (i!=3 || strstr(g.status_rest,"scripts are off")!=NULL) &&
                 (i!=4 || os64_streq(frames_of(&g.page,"a")->way.url,FW_ORIGIN "/k.html#p")),name);
        fw_drop();
    }
}

/* Asked while the page is still loading: the frame's own goes, and one for
 * the page waits for the turn as well. */
static void fw_early(void) {
    static const struct { const char *act, *went, *name; } rows[]={
        {"l.click()","GET /to from /k.html","a link its own script clicks as the frame loads"},
        {"l.target='_top';l.click()","page GET /to from /k.html","and one to the page"},
        {"f.method='post';f.submit()","POST /send [q=one] from /k.html","and a POST"},
    };
    char name[160], kid[2048];
    for (size_t i=0;i<sizeof(rows)/sizeof(rows[0]);i++) {
        snprintf(kid,sizeof(kid),FW_KID "<script>%s</script>",rows[i].act);
        fake_answer(NULL,FW_ORIGIN "/to",200,FI_HTML_TYPE,"<p id=x>to</p>");
        fake_answer(NULL,FW_ORIGIN "/send",200,FI_HTML_TYPE,"<p id=x>send</p>");
        (void)fw_open(FW_ORIGIN "/k.html","",kid,"",true);
        fi_settle();
        fw_from=1;      /* after the kid's own document */
        snprintf(name,sizeof(name),"followed: %s",rows[i].name);
        fw_check(os64_streq(fw_went(),rows[i].went),name);
        fw_drop();
    }
    /* A frame's link to the page clicked as the page's last bytes are read,
     * by the load its last frame was born owing (stream_births): it waits on
     * the page arriving and goes with it onto the screen. */
    load_open("<p id=out></p><script>var ready=1</script><iframe id=a onload=\"var d=this.contentDocument,"
              "l=d.createElement('a');l.href='/to';l.target='_top';d.body.appendChild(l);l.click();"
              "document.getElementById('out').textContent='in'\"></iframe>");
    for (int i=0;i<50 && g.stream.active;i++) (void)stream_turn();
    fw_check(g.page.followed!=NULL && s_pages_followed==1 && os64_streq(probe_text_of("out"),"in"),
             "followed: a link to the page clicked as the page's last bytes are read arrives with it, waiting");
    fload_settle();
    const yonder_trip_t *t=trip_now();
    fw_check(t!=NULL && os64_streq(t->url,"http://fixture.test/to") && s_pages_followed==0,"followed: and goes");
    load_drop();
    /* One that waits on a page arriving when somewhere else is asked for. */
    Followed *f=os64_calloc(1,sizeof(*f)+1);
    g.stream.page.followed=f;
    s_pages_followed++;
    stream_drop();
    check(f!=NULL && s_pages_followed==0,"followed: what waits on a page still arriving goes when the page is given up");
}

/* WHO MAY NAVIGATE WHOM, the rule alone (scripts.h), over every sandbox
 * word it reads, relation, activation and familiarity. */
static void fw_policy(void) {
    static const uint32_t words[]={0,WAY_SANDBOX_NAVIGATION,WAY_SANDBOX_NAVIGATION|WAY_SANDBOX_TOP,
                                   WAY_SANDBOX_NAVIGATION|WAY_SANDBOX_TOP|WAY_SANDBOX_TOP_USER};
    unsigned wrong=0;
    for (size_t w=0;w<sizeof(words)/sizeof(words[0]);w++)
        for (int to=YONDER_NAV_SELF;to<=YONDER_NAV_OTHER;to++)
            for (int activated=0;activated<2;activated++)
                for (int familiar=0;familiar<2;familiar++) {
                    yonder_nav_verdict_t want;
                    bool under=to==YONDER_NAV_DESCENDANT || to==YONDER_NAV_OPENED;
                    if (words[w]!=0 && ((to==YONDER_NAV_TOP && (w==3 || (w==2 && !activated))) || to==YONDER_NAV_OTHER))
                        want=YONDER_NAV_SANDBOXED;
                    else if (to==YONDER_NAV_SELF || familiar || (to==YONDER_NAV_TOP && (activated || w==1)))
                        want=YONDER_NAV_ALLOWED;
                    else
                        want=to==YONDER_NAV_TOP ? YONDER_NAV_TOP_UNACTIVATED : YONDER_NAV_NOT_FAMILIAR;
                    yonder_nav_verdict_t got=yonder_may_navigate(words[w],(yonder_nav_to_t)to,activated,familiar);
                    if (got!=want || (yonder_nav_refusal(got)[0]=='\0')!=(got==YONDER_NAV_ALLOWED)) {
                        fprintf(stderr,"followed: may_navigate(%zu,%d,%d,%d) = %d, want %d%s\n",w,to,activated,familiar,
                                (int)got,(int)want,under ? " (under)" : "");
                        wrong++;
                    }
                }
    check(wrong==0,"followed: who may navigate whom, over the sandbox's words, the relations, the press and the familiar");
}

/* NO MEMORY: each allocation from the ask to the frame's request refused in
 * turn. The form goes whole or not at all, nothing is left waiting, and the
 * page's drop gives the heap back. */
static void fw_refusals(void) {
    unsigned rows=0, went=0, left=0;
    char name[200];
    for (size_t cut=0;cut<=8000;cut+=cut<80 ? 1 : 41) {
        size_t before=live;
        Page *a=fw_open(FW_ORIGIN "/k.html","",FW_KID,"",true);
        check(a!=NULL && frames_js("var w=document.getElementById('a').contentWindow;w.f.method='post';w.setTimeout("
                                   "function(){w.f.submit()},0)"),"followed refusal: a submission queued");
        if (cut!=0) cut_arm(&engine_cut,attempts+cut);
        /* The task that asks, then the frames' turn that performs it. */
        (void)script_turn();
        frames_turn();
        bool reached=cut!=0 && cut_end(&engine_cut);
        fi_settle();
        fi_settle();
        const char *was=fw_went();
        bool whole=strncmp(was,"POST /send [q=one] from ",24)==0;
        if (whole) went++; else left++;
        snprintf(name,sizeof(name),"followed refusal %zu: a form goes whole or not at all, and waits nowhere",cut);
        fw_check((whole || strstr(was,"/send")==NULL) && s_pages_followed==0,name);
        fw_drop();
        snprintf(name,sizeof(name),"followed refusal %zu: the page's drop gives the heap back",cut);
        check(cut==0 || live==before,name);
        if (cut==0) { check(whole,"followed refusal: uncut, the form goes"); continue; }
        if (!reached) break;
        rows++;
    }
    printf("followed refusal: %u allocations refused, the first 80 each; the form went %u times, %u did not\n",rows,went,left);
    check(rows>0 && went>1 && left>0,"followed refusal: the sweep reached the ask's allocations");
}

/* THE Origin OF A FORM'S POST by the document that sent it (ORIGIN.md
 * § 11): Chrome 159's rows (the kit's origin_c1). A frame's is read off the
 * request it made; the page's own trip lands nowhere here, so its is the
 * one its load would write on its first hop. */
#define FW_FORM(id, method) "<form id=" id " method=" method " action=" FW_ORIGIN "/send><input name=q value=one></form>"
#define FW_FORMED FW_FORM("f","post") "<script>var f=document.getElementById('f');" \
    "onmessage=function(e){(0,eval)(e.data)}</script>"
static const char *fw_origins(void) {
    static char out[1024];
    size_t n=0;
    out[0]='\0';
    for (int i=fw_from;i<nfake_requests && i<FAKE_REQUESTS;i++) {
        const fake_request_t *q=&fake_requests[i];
        if (strstr(q->url,"/send")==NULL) continue;
        char origin[300];
        fake_field(i,"Origin",origin,sizeof(origin));
        n+=(size_t)snprintf(out+n,sizeof(out)-n,"%s%s %s",n ? ", " : "",q->method,origin[0] ? origin : "-");
    }
    const yonder_trip_t *t=trip_now();
    if (t!=NULL) {
        bool post=t->has_request && t->request.method==OS64_PAGE_METHOD_POST;
        char origin[WAY_ORIGIN_TEXT_MAX];
        way_origin_t to;
        way_origin_of(t->url,0,&to);
        bool named=post && way_navigation_origin(&t->metadata,t->policy,false,&to,origin,sizeof(origin));
        snprintf(out+n,sizeof(out)-n,"%spage %s %s",n ? ", " : "",post ? "POST" : "GET",named ? origin : "-");
    }
    return out;
}
static void fw_posts_origin(void) {
    static const struct { const char *name, *url, *attrs, *prep, *act, *want; bool by_page; } rows[]={
        {.name="a frame's own",.act="f.submit()",.want="POST " FW_ORIGIN},
        {.name="to another site",.act="f.action='https://other.test/send';f.submit()",.want="POST " FW_ORIGIN},
        {.name="with rel=noreferrer, in place",.act="f.rel='noreferrer';f.submit()",.want="POST " FW_ORIGIN},
        {.name="sent as a GET",.act="f.method='get';f.submit()",.want="GET -"},
        {.name="to _parent",.act="f.target='_parent';f.submit()",.want="page POST " FW_ORIGIN},
        {.name="another origin's frame",.url="https://other.test/k.html",.act="f.submit()",.want="POST https://other.test"},
        {.name="another origin's frame, to _top",.url="https://other.test/k.html",
         .attrs=" sandbox='allow-scripts allow-forms allow-same-origin allow-top-navigation'",
         .act="f.target='_top';f.submit()",.want="page POST https://other.test"},
        {.name="a sandboxed frame",.attrs=" sandbox='allow-scripts allow-forms'",.act="f.submit()",.want="POST null"},
        {.name="a sandboxed frame, to _top",.attrs=" sandbox='allow-scripts allow-forms allow-top-navigation'",
         .act="f.target='_top';f.submit()",.want="page POST null"},
        {.name="a sandboxed frame that keeps its origin",.attrs=" sandbox='allow-scripts allow-forms allow-same-origin'",
         .act="f.submit()",.want="POST " FW_ORIGIN},
        {.name="a srcdoc frame",.attrs=" srcdoc=\"" FW_FORMED "\"",.act="f.submit()",.want="POST " FW_ORIGIN},
        {.name="a sandboxed srcdoc frame",.attrs=" sandbox='allow-scripts allow-forms' srcdoc=\"" FW_FORMED "\"",
         .act="f.submit()",.want="POST null"},
        {.name="an about:blank frame",.attrs=" src=about:blank",.by_page=true,
         .act="var d=a.contentDocument;d.body.innerHTML=pf.outerHTML;d.forms[0].submit()",.want="POST " FW_ORIGIN},
        {.name="a data: frame",.attrs=" src=\"data:text/html," FW_FORMED "\"",.act="f.submit()",.want="POST null"},
        {.name="a blob: frame",.prep="a.src=URL.createObjectURL(new Blob([\"" FW_FORMED "\"],{type:'text/html'}))",
         .act="f.submit()",.want="POST " FW_ORIGIN},
        {.name="the page's, into a frame",.url="https://other.test/k.html",.attrs=" name=k",.by_page=true,
         .act="pf.target='k';pf.submit()",.want="POST " FW_ORIGIN},
        {.name="the page's",.by_page=true,.act="pf.submit()",.want="page POST " FW_ORIGIN},
        {.name="the page's, by requestSubmit()",.by_page=true,.act="pf.requestSubmit()",.want="page POST " FW_ORIGIN},
        {.name="the page's GET form",.by_page=true,.act="pf.method='get';pf.submit()",.want="page GET -"},
        /* What the sender's own policy hides (Chrome 159, the kit's
         * co1-origin). */
        {.name="a no-referrer frame's, to its own origin",.act=FW_SAYS("no-referrer") "f.submit()",.want="POST null"},
        {.name="a no-referrer frame's, to another",
         .act=FW_SAYS("no-referrer") "f.action='https://other.test/send';f.submit()",.want="POST null"},
        {.name="a no-referrer page's",.by_page=true,.act=FW_SAYS("no-referrer") "pf.submit()",.want="page POST null"},
        {.name="a same-origin page's, to its own origin",.by_page=true,.act=FW_SAYS("same-origin") "pf.submit()",
         .want="page POST " FW_ORIGIN},
        {.name="a same-origin page's, to another",.by_page=true,
         .act=FW_SAYS("same-origin") "pf.action='https://other.test/send';pf.submit()",.want="page POST null"},
        {.name="an unsafe-url page's, to another",.by_page=true,
         .act=FW_SAYS("unsafe-url") "pf.action='https://other.test/send';pf.submit()",.want="page POST " FW_ORIGIN},
    };
    char name[160];
    for (size_t i=0;i<sizeof(rows)/sizeof(rows[0]);i++) {
        Page *a=fw_open(rows[i].url!=NULL ? rows[i].url : FW_ORIGIN "/k.html",rows[i].attrs!=NULL ? rows[i].attrs : "",
                        FW_FORMED,FW_FORM("pf","post"),true);
        check(frames_js("var a=document.getElementById('a'),pf=document.getElementById('pf')"),
              "followed: the page's own form");
        if (rows[i].prep!=NULL) {
            check(frames_js(rows[i].prep),"followed: the frame's document made");
            fi_settle();
            fi_settle();
            fw_from=nfake_requests;
        }
        bool told=rows[i].by_page ? frames_js(rows[i].act) : fw_tell("frames[0]",rows[i].act);
        fi_settle();
        fi_settle();
        snprintf(name,sizeof(name),"followed: the Origin of a form's POST, %s: %s",rows[i].name,rows[i].want);
        bool ok=a!=NULL && told && os64_streq(fw_origins(),rows[i].want);
        if (!ok) fprintf(stderr,"%s: told %d, had [%s]\n",name,told,fw_origins());
        fw_check(ok,name);
        fw_drop();
    }
}
#undef FW_FORM
#undef FW_FORMED

#include "test_yonder_named.inc"

static void frames_followed_cases(void) {
    uint64_t started_cycles=s_started_cycles;
    int64_t started_us=s_started_us, step_was=clock_step;
    frames_budget(false);
    fw_policy();
    for (int modern=1;modern>=0;modern--) fw_root_button(modern);
    if (s_frames_switch) {
        fw_rows();
        fw_depth();
        for (int modern=1;modern>=0;modern--) {
            fw_pressed(modern);
            fw_handler(modern);
            fw_opaque(modern);
        }
        fw_rings();
        fw_in_turn();
        fw_refused_full_screen();
        fw_arriving();
        fw_answers();
        fw_posts_origin();
        fw_blank();
        fw_scripts_off();
        fw_early();
        fw_refusals();
    }
    frames_named_cases();
    s_started_cycles=started_cycles; s_started_us=started_us; clock_step=step_was;
}
