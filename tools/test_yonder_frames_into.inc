/* THE PAGE'S PARSER BUILDING INTO A FRAME'S DOCUMENT: a page script moves
 * an element the parser still holds open into a same-origin frame's
 * document, and the markup after it is parsed there (libhtml tree.c,
 * attach: a parser step on a node or a parent another member owns goes
 * through that member's verbs). Through yonder's own stream loop, frames
 * on. Each expectation is Chrome 159's for the same markup (the kit's
 * frames-f3/takeback, tb4 to tb6); the frame's stylesheet link is listed
 * but this loop never lands its fetch, as for a link a verb inserts there
 * (under QEMU both load). Included by test_yonder_scripts_host.c. */

/* The page every case starts with: `log`, a script-made frame and `who`. */
static const char kIntoHead[] =
    "<p id=out>-</p><script>var log=[],frameDoc,frameWin;"
    "function who(d){return d===document?'main':d===frameDoc?'frame':'other'}"
    "function q(id){return frameDoc.getElementById(id)||document.getElementById(id)}"
    "document.addEventListener('DOMContentLoaded',function(){log.push('dcl')})</script>"
    "<iframe id=f></iframe><script>frameWin=document.getElementById('f').contentWindow;"
    "frameDoc=frameWin.document;frameWin.log=log</script>";

/* Whether a script fetch for an address ending in `tail` is out. */
static bool into_script_asked(const char *tail) {
    for (int i=0;i<nscript_jobs;i++) {
        const char *url=script_jobs[i].job->url;
        size_t n=strlen(url), t=strlen(tail);
        if (n>=t && strcmp(url+n-t,tail)==0) return true;
    }
    return false;
}
/* The window's turns, the frames' loads and the clock moved on `ms`. */
static bool into_settle(uint64_t ms) {
    bool settled=loop_settle();
    frames_scripts_settle(); (void)frames_load_settle(NULL); frames_scripts_settle();
    now_ms+=ms;
    return loop_settle() && settled;
}
static char s_into_said[2048];
/* The page's trip, held: a picture job takes the fake pool's one slot. */
static void *s_into_trip;
/* `markup` after kIntoHead as a page of the stream loop; then `reader`
 * (NULL: none), which writes into #out, run as the page's code; what #out
 * says. */
static const char *into_page(const char *markup, const char *reader) {
    char html[8192];
    snprintf(html,sizeof(html),"%s%s",kIntoHead,markup);
    loop_page(html);
    s_into_trip=pool_work.job;
    pool_open=true; g.pool=(os64_work_pool_t *)&pool_fake;
    bool settled=into_settle(500) && into_settle(500);
    check(settled,"into: the page settles");
    if (reader!=NULL) check(frames_js(reader),"into: the reader runs");
    os64_strcopy(s_into_said,sizeof(s_into_said),probe_text_of("out"));
    return s_into_said;
}
static void into_drop(void) {
    /* This harness runs no picture job: one is released unanswered, and
     * the page's trip whose slot it took after it. */
    if (frames_picture_out()!=NULL) {
        pool_work.release(pool_work.job,NULL); memset(&pool_work,0,sizeof(pool_work));
        if (s_into_trip!=NULL) yonder_trip_release(s_into_trip,NULL);
    }
    s_into_trip=NULL;
    pool_open=false; g.pool=NULL;
    loop_drop();
    fake_fetch_reset();
}
static bool into_is(const char *got, const char *want) {
    if (got!=NULL && os64_streq(got,want)) return true;
    printf("frames into: read [%s]\n                wanted [%s]\n",got!=NULL ? got : "(none)",want);
    return false;
}

static void frames_into_cases(void) {
    if (!s_frames_switch) return;

    /* tb4: what is parsed after the move is the frame's, and acts as the
     * frame's: one text node grown, a nested frame born in it, its sheets,
     * its custom element definition, no form across trees, its base, its
     * title, its template contents' document, the agency's clones. */
    check(into_is(into_page(
        "<script>class MainCE extends HTMLElement{connectedCallback(){log.push('ce main')}}"
        "customElements.define('x-ce',MainCE);frameWin.eval(\"class FrameCE extends HTMLElement{"
        "connectedCallback(){log.push('ce frame')}}customElements.define('x-ce',FrameCE);window.FrameCE=FrameCE\")</script>"
        "<form id=pf><div id=blk>abc<script>frameDoc.body.appendChild(document.getElementById('blk'));"
        "document.currentScript.remove();log.push('moved')</script>def<img id=im src=i.png>"
        "<iframe id=kid srcdoc=\"<title>kid</title><script>top.log.push('kid in '+(parent===top.frameWin?'frame':'main'))</script>\"></iframe>"
        "<link id=l1 rel=stylesheet href=s1.css><style id=st>#t2{color:rgb(4, 5, 6)}</style><p id=t2>two</p>"
        "<x-ce id=xc></x-ce><input id=fi><base href='https://fixture.test/based/'><title>FrameTitle</title>"
        "<template id=tp><i>in template</i></template><b><i><div id=fb>x</b>tail</div></form>",
        "var blk=q('blk'),o=[];"
        "['blk','kid','l1','st','t2','xc','fi','tp','fb'].forEach(function(id){o.push(who(q(id).ownerDocument))});"
        "var c=[];for(var n=q('fb');n!==frameDoc.body;n=n.parentNode)c.push(n.nodeName+':'+who(n.ownerDocument));"
        "var tp=q('tp'),inert=frameDoc.createElement('template').content.ownerDocument;"
        "document.getElementById('out').textContent=[o.join(),blk.parentNode===frameDoc.body,"
        "JSON.stringify(Array.from(blk.childNodes).filter(function(n){return n.nodeType===3}).map(function(n){return n.data})),"
        "q('kid').contentDocument.title,document.styleSheets.length+'/'+frameDoc.styleSheets.length,!!q('l1').sheet,"
        "frameWin.getComputedStyle(q('t2')).color,q('xc') instanceof frameWin.FrameCE,q('xc') instanceof MainCE,"
        "q('fi').form,frameDoc.baseURI,frameDoc.title,tp.content.ownerDocument===inert,tp.content.childNodes.length,"
        "c.join('<'),q('fb').innerHTML,log.join()].join('|')"),
        "frame,frame,frame,frame,frame,frame,frame,frame,frame|true|[\"abcdef\"]|kid|0/2|true|rgb(4, 5, 6)|true|false|"
        "|https://fixture.test/based/|FrameTitle|true|1|DIV:frame<I:frame<DIV:frame|<b>x</b>tail|"
        "moved,ce frame,dcl,kid in frame"),
          "into: what the parser makes after the move is the frame's document's, and acts as its");
    /* Its picture is the frame's to ask for (this harness runs no picture
     * job, so the case reads the request and not the load). */
    const Page *frame=frames_of(&g.page,"f");
    const yonder_picture_job_t *picture=frames_picture_out();
    check(frame!=NULL && picture!=NULL && strstr(picture->url,"/i.png")!=NULL && picture->generation==frame->identity,
          "into: an img parsed into the frame's tree asks for its picture as the frame's");
    into_drop();

    /* tb4 and tb5: a script parsed into the frame's tree is over at once
     * (HTML's prepare: the parser's document is not the element's):
     * nothing fetched, nothing run, no event, and the page's parse goes on
     * to its end, its own last script landing in the frame's leftover
     * formatting element with the rest. Marked started, none of them runs
     * when a script moves it back. */
    fake_answer(NULL,"http://fixture.test/bs.js",200,"Content-Type: text/javascript\r\n","top.log.push('bs ran')");
    check(into_is(into_page(
        "<form><div id=blk><script>frameDoc.body.appendChild(document.getElementById('blk'));"
        "document.currentScript.remove();log.push('moved')</script>"
        "<script id=s2>log.push('s2 ran')</script>"
        "<script id=bs src=bs.js onload=\"top.log.push('bs load')\" onerror=\"top.log.push('bs error')\"></script>"
        "<script id=pm type=module>top.log.push('pm ran')</script>"
        "<b><i><div id=fb>x</b>tail</div></form><script id=end>log.push('end ran')</script><p id=last>last</p>",
        "document.getElementById('out').textContent=[who(q('end').ownerDocument),q('end').parentNode.nodeName,"
        "who(q('last').ownerDocument),log.join()].join('|')"),
        "frame|I|frame|moved,dcl"),
          "into: a script parsed into the frame's tree is not run, and the page's parse reaches its end");
    check(!into_script_asked("bs.js"),"into: its src is not fetched");
    check(frames_js("['s2','bs','pm','end'].forEach(function(id){document.body.appendChild(frameDoc.getElementById(id))})") &&
          into_settle(500) && frames_js("document.getElementById('out').textContent=log.join()") &&
          into_is(probe_text_of("out"),"moved,dcl") && !into_script_asked("bs.js"),
          "into: moved back into the page's document, none of them runs");
    into_drop();

    /* tb5: a deferred, an async and an inline module script the page's
     * parser prepared, moved into the frame's document before they run:
     * none runs and none fires an event (the run's own check, run_item). */
    (void)into_page(
        "<script id=df defer src=df.js onload=\"top.log.push('df load')\" onerror=\"top.log.push('df error')\"></script>"
        "<script id=as async src=as.js onload=\"top.log.push('as load')\"></script>"
        "<script id=md type=module>top.log.push('md ran')</script>"
        "<script>['df','as','md'].forEach(function(id){frameDoc.body.appendChild(document.getElementById(id))});"
        "log.push('moved')</script><p>after</p>",NULL);
    (void)script_land("df.js","top.log.push('df ran')");
    (void)script_land("as.js","top.log.push('as ran')");
    check(into_settle(500) && frames_js("document.getElementById('out').textContent=log.join()") &&
          into_is(probe_text_of("out"),"moved,dcl"),
          "into: a deferred, an async and a module script moved into the frame before they run do not run");
    check(frames_js("['df','as','md'].forEach(function(id){document.body.appendChild(frameDoc.getElementById(id))})") &&
          into_settle(500) && frames_js("document.getElementById('out').textContent=log.join()") &&
          into_is(probe_text_of("out"),"moved,dcl") && !into_script_asked("df.js") && !into_script_asked("as.js"),
          "into: moved back into the page's document, none of them runs");
    into_drop();

    /* tb6: a parser-blocking script moved by a timer while its fetch is
     * out is not run and fires no event, and the parse goes on. */
    {
        char html[2048];
        snprintf(html,sizeof(html),"%s%s",kIntoHead,
                 "<script>setTimeout(function(){frameDoc.body.appendChild(document.getElementById('wt'));"
                 "log.push('timer moved wt')},300)</script>"
                 "<script id=wt src=wt.js onload=\"top.log.push('wt load')\" onerror=\"top.log.push('wt error')\"></script>"
                 "<p id=after>after</p><script>log.push('after ran')</script>");
        loop_page(html);
        pool_open=true; g.pool=(os64_work_pool_t *)&pool_fake;
        bool settled=into_settle(500);
        bool out=into_script_asked("wt.js");
        settled=into_settle(500) && settled;
        bool landed=script_land("wt.js","top.log.push('wt ran')");
        settled=into_settle(500) && settled;
        check(settled && out && landed && frames_js("document.getElementById('out').textContent=log.join()") &&
              into_is(probe_text_of("out"),"timer moved wt,after ran,dcl"),
              "into: a blocking script moved into the frame while its fetch is out is not run, and the parse goes on");
        into_drop();
    }

    /* pause7: the frame navigates between two feeds of the page, after the
     * move, so the parser's open element is in the frame's OLD document,
     * which nothing shows. The parser goes on building into it as Chrome
     * 159 does: what it parses there is that document's, an iframe there
     * is given no window, a script there does not run, and the page's own
     * markup after the element closes is parsed into the page. */
    {
        stream_window();
        g.scripts_on=true; g.script_ms=5000; now_ms=100;
        start_trip("http://fixture.test/p",NULL,NULL,NAV_GO,WAY_BY_BROWSER,NULL);
        char first[2048];
        snprintf(first,sizeof(first),"%s%s",kIntoHead,
                 "<script>var old;</script><div id=blk><script>old=frameDoc;"
                 "frameDoc.body.appendChild(document.getElementById('blk'));"
                 "document.getElementById('f').srcdoc='<title>new</title><p>new document</p>';"
                 "log.push('moved')</script>");
        char *head=pad_page(first);
        way_head_t h=stream_head("text/html","",false);
        yonder_mail_post_head(g.stream.mail,&h);
        stream_post_body((const uint8_t *)head,strlen(head),YONDER_STREAM_CHUNK);
        pool_open=true; g.pool=(os64_work_pool_t *)&pool_fake;
        bool settled=into_settle(500) && into_settle(500);
        /* The frame shows its new document before the rest arrives. */
        Page *frame=frames_of(stream_page(),"f");
        bool navigated=frame!=NULL && os64_streq(frame->way.url,"about:srcdoc");
        static const char second[]=
            "<p id=late>late</p><iframe id=n2 srcdoc=\"<script>top.log.push('n2 loaded')</script>\"></iframe>"
            "<script>log.push('old doc script ran')</script></div>"
            "<p id=tail>tail</p><script>log.push('tail ran')</script>";
        stream_post_body((const uint8_t *)second,strlen(second),YONDER_STREAM_CHUNK);
        stream_post_verdict(true,OS64_FETCH_OK,"");
        settled=into_settle(500) && into_settle(500) && settled;
        check(settled && navigated,"into: the frame navigated between the feeds, and the page settles");
        check(frames_js("var late=old.getElementById('late'),n2=old.getElementById('n2');"
                        "document.getElementById('out').textContent=[late&&late.ownerDocument===old,"
                        "n2?String(n2.contentWindow):'missing',document.getElementById('f').contentDocument.title,"
                        "!!document.getElementById('tail'),log.join()].join('|')") &&
              into_is(probe_text_of("out"),"true|null|new|true|moved,tail ran,dcl"),
              "into: the parser goes on into the retired document, where nothing loads or runs, and the page goes on");
        free(head);
        into_drop();
    }

    /* tb5: a script written while the insertion point is in the page's
     * own tree runs, after a move of another element into the frame.
     * (Chrome runs it inside the write, before `wrote`; yonder runs it once
     * the writer is done, DEBTS.md "A script document.write writes runs
     * after its writer", so the case does not read the order.) */
    check(into_is(into_page(
        "<div id=blk><script>frameDoc.body.appendChild(document.getElementById('blk'));log.push('moved')</script></div>"
        "<script>document.write('<script id=ws>log.push(\"written ran\")<\\/script>');log.push('wrote')</script>",
        "document.getElementById('out').textContent=[who(q('ws').ownerDocument),log.indexOf('written ran')>=0,"
        "log.indexOf('wrote')>=0].join('|')"),
        "main|true|true"),
          "into: a script written into the page's own tree still runs");
    into_drop();
}
