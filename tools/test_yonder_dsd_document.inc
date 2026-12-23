/* DECLARATIVE SHADOW ROOTS IN A NAVIGATION'S DOCUMENT: a page's own
 * `<template shadowrootmode>` becomes its host's root when shadow trees are
 * on (yonder.conf's `shadow_dom`), with scripts on or off, through yonder's
 * own stream loop, so a script inside a root stops the parse as it does
 * anywhere and the page's verbs act on a host the parser still holds open.
 * Each case asserts the tree Chrome 159 makes of the same markup, captured
 * (MEMBERS.md § Declarative shadow roots in the document, as built), but
 * for a host moved into another frame's document, where DEBTS.md books the
 * difference and the case gives Chrome's tree in a comment. libhtml's own
 * cases of the parse are tools/test_html_dsd_document.inc. */

/* The script every case's page starts with: `log` for the root's scripts,
 * `keep` for a host the page takes out of the tree, and done(), which
 * writes into #out the log, the host's root and light children and the
 * host's parent's name. */
static const char kDsdHead[] =
    "<script>var log=[],keep=null;function done(){var k=keep||document.getElementById('h');"
    "document.getElementById('out').textContent=log.join(',')+' | root:'+"
    "(k&&k.shadowRoot?k.shadowRoot.innerHTML:'-')+' | light:'+(k?k.innerHTML:'-')+' | parent:'+"
    "(k&&k.parentNode?k.parentNode.nodeName:'-')}</script>";

static char s_dsd_said[2048];
/* `markup` after `head` (NULL: none), then #out and a script running
 * `tail`, as a page of yonder's stream loop with shadow trees on; what the
 * page wrote into #out once it has arrived, or what went wrong. */
static const char *dsd_page_with(const char *head, const char *markup, const char *tail) {
    bool had=s_shadow_dom;
    s_shadow_dom=true;
    char html[4096];
    snprintf(html,sizeof(html),"%s%s<p id=out>-</p><script>%s</script>",head!=NULL ? head : "",markup,tail);
    loop_page(html);
    bool settled=loop_settle();
    if (!settled || g.page.tree==NULL)
        snprintf(s_dsd_said,sizeof(s_dsd_said),"(%s)",settled ? "never arrived" : "never settled");
    else
        os64_strcopy(s_dsd_said,sizeof(s_dsd_said),probe_text_of("out"));
    loop_drop();
    s_shadow_dom=had;
    return s_dsd_said;
}
static const char *dsd_page(const char *markup) { return dsd_page_with(kDsdHead,markup,"done()"); }
/* As dsd_page, scripts on, the page's bytes in two feeds of the stream:
 * `first`, every turn the window takes then, and `second`. */
static const char *dsd_page_feeds(const char *first, const char *second) {
    bool had=s_shadow_dom;
    s_shadow_dom=true;
    stream_window();
    g.scripts_on=true; g.script_ms=5000; now_ms=100;
    start_trip("http://fixture.test/p",NULL,NULL,NAV_GO,WAY_BY_BROWSER,NULL);
    char rest[2048];
    snprintf(rest,sizeof(rest),"%s%s",kDsdHead,first);
    char *head=pad_page(rest);
    way_head_t h=stream_head("text/html","",false);
    yonder_mail_post_head(g.stream.mail,&h);
    stream_post_body((const uint8_t *)head,strlen(head),YONDER_STREAM_CHUNK);
    bool settled=loop_settle();
    snprintf(rest,sizeof(rest),"%s<p id=out>-</p><script>done()</script>",second);
    stream_post_body((const uint8_t *)rest,strlen(rest),YONDER_STREAM_CHUNK);
    stream_post_verdict(true,OS64_FETCH_OK,"");
    settled=loop_settle() && settled;
    if (!settled || g.page.tree==NULL)
        snprintf(s_dsd_said,sizeof(s_dsd_said),"(%s)",settled ? "never arrived" : "never settled");
    else
        os64_strcopy(s_dsd_said,sizeof(s_dsd_said),probe_text_of("out"));
    free(head);
    loop_drop();
    s_shadow_dom=had;
    return s_dsd_said;
}
/* Whether `got` is `want`, saying what it was when it is not. */
static bool dsd_is(const char *got, const char *want) {
    if (os64_streq(got,want)) return true;
    printf("declarative document: read [%s]\n                 wanted [%s]\n",got,want);
    return false;
}
/* The children of `host`'s root, serialized; "-" with no root. */
static const char *dsd_root_of(const os64_html_node_t *host) {
    if (host==NULL || host->shadow_root==NULL) return "-";
    (void)os64_html_serialize(host->shadow_root,true,false,s_dsd_said,sizeof(s_dsd_said));
    return s_dsd_said;
}

/* The page's verbs on a host whose root the parse still fills: a script
 * in the root runs, and what it does to the host is Chrome's tree. */
static void dsd_document_action_cases(void) {
    check(dsd_is(dsd_page("<div id=h><template shadowrootmode=open><p>a</p><script>log.push('ran')</script>"
                          "<p>b</p></template></div><p>after</p>"),
                 "ran | root:<p>a</p><script>log.push('ran')</script><p>b</p> | light: | parent:BODY"),
          "declarative document: the template becomes the host's root, a script in it runs, the root fills on");
    check(dsd_is(dsd_page("<div id=h><template shadowrootmode=open><p>a</p><script>log.push('ran');keep=h;h.remove()"
                          "</script><p>b</p></template><i>in-h</i></div><p>after</p>"),
                 "ran | root:<p>a</p><script>log.push('ran');keep=h;h.remove()</script><p>b</p> | light:<i>in-h</i>"
                 " | parent:-"),
          "declarative document: a host the root's script removes gets the rest of the root and its light child");
    check(dsd_is(dsd_page("<section id=s></section><div id=h><template shadowrootmode=open><p>a</p>"
                          "<script>log.push('ran');s.append(h)</script><p>b</p></template><i>in-h</i></div><p>after</p>"),
                 "ran | root:<p>a</p><script>log.push('ran');s.append(h)</script><p>b</p> | light:<i>in-h</i>"
                 " | parent:SECTION"),
          "declarative document: a host the root's script moves is filled where it now is");
    /* A document the page's script makes is in the page's arena, so the
     * parse goes on into a host adopted there, wherever it now is. */
    check(dsd_is(dsd_page("<div id=h><template shadowrootmode=open><p>a</p><script>log.push('ran');keep=h;"
                          "var d=document.implementation.createHTMLDocument('');d.body.append(h);"
                          "window.KD=d;log.push('owner-same:'+(keep.ownerDocument===document)+' in-d:'+d.body.contains(keep))"
                          "</script><p>b</p></template><i>in-h</i></div><p>after</p>"),
                 "ran,owner-same:false in-d:true | root:<p>a</p><script>log.push('ran');keep=h;"
                 "var d=document.implementation.createHTMLDocument('');d.body.append(h);window.KD=d;"
                 "log.push('owner-same:'+(keep.ownerDocument===document)+' in-d:'+d.body.contains(keep))</script><p>b</p>"
                 " | light:<i>in-h</i> | parent:BODY"),
          "declarative document: a host adopted by a document the page made gets the rest of the root and its light child");
    /* The same, before the template's start tag: the host is still the
     * parser's arena's, so the template makes its root. Chrome 159: root
     * <p>a</p>, light <script/><i>in-h</i>, parent BODY. */
    check(dsd_is(dsd_page("<div id=h><script>keep=h;var d=document.implementation.createHTMLDocument('');d.body.append(h);"
                          "window.KD=d;log.push('in-d:'+d.body.contains(keep))</script><template shadowrootmode=open>"
                          "<p>a</p></template><i>in-h</i></div><p>after</p>"),
                 "in-d:true | root:<p>a</p> | light:<script>keep=h;var d=document.implementation.createHTMLDocument('');"
                 "d.body.append(h);window.KD=d;log.push('in-d:'+d.body.contains(keep))</script><i>in-h</i> | parent:BODY"),
          "declarative document: a host a made document adopts before its template still gets its root");
    /* Into a frame's document, another arena of the lifetime group, the
     * parser does not build (DEBTS.md, "A parser does not build into another
     * frame's arena"): its later links under the adopted host are refused
     * one by one and the rest of the page is parsed. Chrome 159 parses on
     * into the host where it now is: root <p>a</p><script/><p>b</p>, light
     * child <i>in-h</i>, in the frame's document. The adopted host keeps
     * its slot, so the template still on the open stack reads a live root
     * when it leaves. */
    if (s_frames_switch) {
        check(dsd_is(dsd_page("<div id=h><template shadowrootmode=open><p>a</p><script>log.push('ran');keep=h;"
                              "var f=document.createElement('iframe');document.body.append(f);"
                              "f.contentDocument.body.append(h);log.push('in-f:'+f.contentDocument.body.contains(keep))"
                              "</script><p>b</p></template><i>in-h</i></div><p>after</p>"),
                     "ran,in-f:true | root:<p>a</p><script>log.push('ran');keep=h;var f=document.createElement('iframe');"
                     "document.body.append(f);f.contentDocument.body.append(h);"
                     "log.push('in-f:'+f.contentDocument.body.contains(keep))</script> | light: | parent:BODY"),
              "declarative document: a host adopted into a frame's document is not built into; the page goes on");
        /* The frame goes too, its document with it, before the template's
         * end tag: the host is the page arena's slot, held by the open
         * stack. */
        check(dsd_is(dsd_page("<div id=h><template shadowrootmode=open><p>a</p><script>log.push('ran');"
                              "var f=document.createElement('iframe');document.body.append(f);"
                              "f.contentDocument.body.append(h);f.remove();f=null</script><p>b</p></template>"
                              "<i>in-h</i></div><p>after</p>"),
                     "ran | root:- | light:- | parent:-"),
              "declarative document: a host adopted into a frame's document that then goes leaves the parse sound");
        /* Adopted into the frame's document before its template's start
         * tag, the host is no declarative host: its template is an
         * ordinary one, and like every later link of the parse under the
         * host it is left out, so the frame's host has no root (a root
         * here would be made in the page's arena and its slot booked on
         * the page's document). The frame then goes and the page reports a
         * slot change, under the host build's slot poison. Chrome 159 makes
         * the root there: root <p>a</p>, light <script/><i>in-h</i>, in
         * the frame's document. */
        check(dsd_is(dsd_page("<div id=h><script>keep=h;var f=document.createElement('iframe');document.body.append(f);"
                              "f.contentDocument.body.append(h);log.push('in-f:'+f.contentDocument.body.contains(keep))"
                              "</script><template shadowrootmode=open><slot></slot><p>a</p></template><i>in-h</i></div>"
                              "<p>after</p><script>log.push('root-null:'+(keep.shadowRoot===null));f.remove();f=null;"
                              "keep=null;var o=document.createElement('div');o.attachShadow({mode:'open'}).innerHTML="
                              "'<slot></slot>';o.shadowRoot.firstChild.onslotchange=function(){log.push('slotchange')};"
                              "document.body.append(o);o.append(document.createElement('span'))</script>"),
                     "in-f:true,root-null:true,slotchange | root:- | light:- | parent:-"),
              "declarative document: a host adopted into a frame's document before its template gets no root; the page goes on");
    }
    /* A host the root's script removes and nothing holds: the open stack
     * keeps it, and its root, until the template's end tag. */
    check(dsd_is(dsd_page("<div id=h><template shadowrootmode=open><p>a</p><script>log.push('ran');h.remove()</script>"
                          "<p>b</p></template><i>in-h</i></div><p>after</p>"),
                 "ran | root:- | light:- | parent:-"),
          "declarative document: a host removed and let go before the template ends leaves the parse sound");
    /* The same, the template's end tag in a later feed of the stream, a
     * timer's task run between the two. */
    check(dsd_is(dsd_page_feeds("<div id=h><template shadowrootmode=open><p>a</p><script>log.push('ran');h.remove();"
                                "setTimeout(function(){log.push('timer')},0)</script><p>b</p>",
                                "</template><i>in-h</i></div><p>after</p>"),
                 "ran,timer | root:- | light:- | parent:-"),
          "declarative document: a host let go while the stream waits for the template's end leaves the parse sound");
    check(dsd_is(dsd_page("<div id=h><template shadowrootmode=open><p>a</p><script>var r=h.attachShadow({mode:'open'});"
                          "log.push('same:'+(r===h.shadowRoot)+' kids:'+r.childNodes.length)</script><p>b</p></template>"
                          "</div><p>after</p>"),
                 "same:true kids:0 | root:<p>b</p> | light: | parent:BODY"),
          "declarative document: attachShadow of the same mode empties the declarative root, which then fills on");
    check(dsd_is(dsd_page("<div id=h><template shadowrootmode=open><p>a</p><script>try{h.attachShadow({mode:'closed'});"
                          "log.push('no-throw')}catch(e){log.push(e.name)}</script><p>b</p></template></div>"),
                 "NotSupportedError | root:<p>a</p><script>try{h.attachShadow({mode:'closed'});log.push('no-throw')}"
                 "catch(e){log.push(e.name)}</script><p>b</p> | light: | parent:BODY"),
          "declarative document: attachShadow of the other mode is refused and the root kept");
    check(dsd_is(dsd_page("<div id=h><template shadowrootmode=open><p>a</p><script>document.write('<p>w</p>')</script>"
                          "<p>b</p></template></div>"),
                 " | root:<p>a</p><script>document.write('<p>w</p>')</script><p>w</p><p>b</p> | light: | parent:BODY"),
          "declarative document: what a script in the root writes goes into the root");
    check(dsd_is(dsd_page("<div id=h><template shadowrootmode=open><p>a</p>"
                          "<script>document.write('</template><p>after-w</p>')</script><p>b</p></template></div>"),
                 " | root:<p>a</p><script>document.write('</template><p>after-w</p>')</script>"
                 " | light:<p>after-w</p><p>b</p> | parent:BODY"),
          "declarative document: a written </template> closes the root; the rest goes to the host, the page's own "
          "</template> ignored");
    check(dsd_is(dsd_page("<div id=h><template shadowrootmode=open><p>a</p><script>document.open();"
                          "document.write('<p>new</p>');document.close()</script><p>b</p></template></div>"),
                 " | root:<p>a</p><script>document.open();document.write('<p>new</p>');document.close()</script>"
                 "<p>new</p><p>b</p> | light: | parent:BODY"),
          "declarative document: document.open and close inside the root do nothing, the write lands in it");
}

/* Which templates become roots in a navigation's document, and what is
 * told of a root's birth. */
static void dsd_document_shape_cases(void) {
    check(dsd_is(dsd_page("<div id=h><template shadowrootmode=open><p>1</p></template>"
                          "<template shadowrootmode=open><p>2</p></template></div>"),
                 " | root:<p>1</p> | light:<template shadowrootmode=\"open\"><p>2</p></template> | parent:BODY"),
          "declarative document: a second declarative template on the host stays an ordinary template");
    check(dsd_is(dsd_page_with(kDsdHead,"<body><template shadowrootmode=open><p>x</p></template>",
                               "document.getElementById('out').textContent=(document.body.shadowRoot?"
                               "document.body.shadowRoot.innerHTML:'-')+' '+document.querySelectorAll('template').length"),
                 "<p>x</p> 0"),
          "declarative document: body is a host");
    check(dsd_is(dsd_page_with(kDsdHead,"<template shadowrootmode=open><p>x</p></template>",
                               "document.getElementById('out').textContent=document.head.querySelectorAll('template')"
                               ".length"),
                 "1"),
          "declarative document: a template in head stays an ordinary template");
    check(dsd_is(dsd_page("<a id=h href=#><template shadowrootmode=open><b>x</b></template></a>"),
                 " | root:- | light:<template shadowrootmode=\"open\"><b>x</b></template> | parent:BODY"),
          "declarative document: an element that cannot host a root keeps the template");
    check(dsd_is(dsd_page_with(NULL,
                               "<script>window.rec=[];new MutationObserver(function(l){l.forEach(function(m){"
                               "rec.push(m.type+':'+m.target.nodeName+':'+m.addedNodes.length)})}).observe(document,"
                               "{subtree:true,childList:true,attributes:true});</script>"
                               "<div id=h><template shadowrootmode=open><p>a</p></template></div>"
                               "<script>window.mo=rec.join('|')</script>",
                               "document.getElementById('out').textContent=mo"),
                 "childList:HTML:1|childList:BODY:1|childList:BODY:1|childList:SCRIPT:1"),
          "declarative document: an observer of the document hears the host and the script, nothing of the root");
}

/* Who decides: a definition whose name disables shadow refuses the root
 * when the parse meets the template, which needs a binding with that
 * definition; a definition made after the template does not take the root
 * back. */
static void dsd_document_policy_cases(void) {
    static const char kDefine[]=
        "customElements.define('x-no',class extends HTMLElement{static disabledFeatures=['shadow']})";
    char markup[1024];
    snprintf(markup,sizeof(markup),"<script>%s</script><x-no id=h><template shadowrootmode=open><p>x</p></template>"
             "</x-no>",kDefine);
    check(dsd_is(dsd_page(markup)," | root:- | light:<template shadowrootmode=\"open\"><p>x</p></template> | parent:BODY"),
          "declarative document: a host whose definition disables shadow keeps the template");
    /* The template comes before any script, so yonder has made no binding
     * when the parse meets it: no definition can exist yet. Chrome 159:
     * the definition is made, the root stands, the upgrade fails on it and
     * attachShadow is refused. */
    char tail[1024];
    snprintf(tail,sizeof(tail),"var log=[];try{%s;log.push('defined')}catch(e){log.push(e.name)}"
             "try{h.attachShadow({mode:'open'});log.push('attached')}catch(e){log.push(e.name)}"
             "document.getElementById('out').textContent=log.join(',')+' | root:'+(h.shadowRoot?h.shadowRoot.innerHTML:'-')"
             "+' | upgraded:'+(h instanceof customElements.get('x-no'))",kDefine);
    check(dsd_is(dsd_page_with(NULL,"<x-no id=h><template shadowrootmode=open><p>x</p></template></x-no>",tail),
                 "defined,NotSupportedError | root:<p>x</p> | upgraded:false"),
          "declarative document: a definition made after the template does not take the root back");
}

/* With scripts off there is no binding, and the root is made: the page
 * draws it, its own style and its slot. */
static void dsd_document_scripts_off_cases(void) {
    bool had=s_shadow_dom;
    s_shadow_dom=true;
    loop_scripts_off=true;
    loop_page("<div id=h><template shadowrootmode=open><style>p{margin-left:40px}</style><p id=in>a</p><slot></slot>"
              "<script>document.title='ran'</script></template><i id=light>light</i></div><p id=after>after</p>");
    check(loop_settle() && g.page.tree!=NULL,"declarative document, scripts off: the page arrives");
    const os64_html_node_t *host=probe_id("h");
    check(dsd_is(dsd_root_of(host),"<style>p{margin-left:40px}</style><p id=\"in\">a</p><slot></slot>"
                                   "<script>document.title='ran'</script>"),
          "declarative document, scripts off: the template is the host's root");
    const os64_html_node_t *in=host!=NULL && host->shadow_root!=NULL ? host->shadow_root->first_child->next : NULL;
    const flow_box_t *inner=in!=NULL ? flow_box_for(g.page.tree,in) : NULL;
    const flow_box_t *outer=flow_box_for(g.page.tree,probe_id("after"));
    check(inner!=NULL && outer!=NULL && inner->rect.x==outer->rect.x+40 &&
          flow_box_for(g.page.tree,probe_id("light"))!=NULL,
          "declarative document, scripts off: the root is laid out with its own style, the light child slotted");
    loop_drop();
    loop_scripts_off=false;
    s_shadow_dom=had;
}

/* A root whose children arrive in two feeds of the stream has both. */
static void dsd_document_streamed_cases(void) {
    bool had=s_shadow_dom;
    s_shadow_dom=true;
    stream_window();
    g.scripts_on=false; now_ms=100;
    start_trip("http://fixture.test/p",NULL,NULL,NAV_GO,WAY_BY_BROWSER,NULL);
    char *first=pad_page("<div id=h><template shadowrootmode=open><p id=in1>one</p>");
    static const char second[]="<p id=in2>two</p></template><i>light</i></div><p id=after>after</p>";
    way_head_t h=stream_head("text/html","",false);
    yonder_mail_post_head(g.stream.mail,&h);
    stream_post_body((const uint8_t *)first,strlen(first),YONDER_STREAM_CHUNK);
    (void)loop_settle();
    const os64_html_node_t *host=g.stream.parser!=NULL ? probe_id_in(os64_html_parser_document(g.stream.parser),"h") : NULL;
    check(host!=NULL && host->shadow_root!=NULL && host->shadow_root->first_child!=NULL &&
          host->shadow_root->first_child==host->shadow_root->last_child,
          "declarative document, streamed: after the first feed the root holds its first child");
    stream_post_body((const uint8_t *)second,strlen(second),YONDER_STREAM_CHUNK);
    stream_post_verdict(true,OS64_FETCH_OK,"");
    check(loop_settle() && g.page.tree!=NULL,"declarative document, streamed: the page arrives");
    host=probe_id("h");
    const os64_html_node_t *one=host!=NULL && host->shadow_root!=NULL ? host->shadow_root->first_child : NULL;
    const os64_html_node_t *two=one!=NULL ? one->next : NULL;
    check(one!=NULL && two!=NULL && flow_box_for(g.page.tree,one)!=NULL && flow_box_for(g.page.tree,two)!=NULL,
          "declarative document, streamed: both feeds' children are in the root and laid out");
    free(first);
    loop_drop();
    s_shadow_dom=had;
}

/* A page whose first script is inside a root: the script binding is made
 * while the declarative template is open, and the root, what was parsed
 * into it before the script and what is parsed after, stay in the page's
 * document, where a handler attribute compiles and a definition the
 * script made upgrades. No kDsdHead here, since its script would make the
 * binding first. Chrome 159's is the same. */
static void dsd_document_binding_cases(void) {
    check(dsd_is(dsd_page_with(NULL,
                               "<div id=h><template shadowrootmode=open><p id=b>before</p><script>var LOG=[];"
                               "var r=document.getElementById('h').shadowRoot;LOG.push('root:'+(r.ownerDocument===document)+"
                               "' before:'+(r.getElementById('b').ownerDocument===document));customElements.define('x-up',"
                               "class extends HTMLElement{connectedCallback(){LOG.push('upgraded')}});window.R=r</script>"
                               "<p id=a onclick=\"LOG.push('clicked')\">after</p><x-up></x-up></template></div>",
                               "LOG.push('after:'+(R.getElementById('a').ownerDocument===document));R.getElementById('a').click();"
                               "LOG.push('is-up:'+(R.querySelector('x-up') instanceof customElements.get('x-up')));"
                               "document.getElementById('out').textContent=LOG.join(',')"),
                 "root:true before:true,upgraded,after:true,clicked,is-up:true"),
          "declarative document: a page's first script inside a root leaves the root in the page's document");
}

/* A frame's document is a navigation's too: in a window of its own, and in
 * the window it was born with (frame_keep), where a definition made in
 * that window before the document arrived holds for it, as Chrome 159's. */
static void dsd_document_frame_cases(void) {
    if (!s_frames_switch) return;
    bool had=s_shadow_dom;
    s_shadow_dom=true;
    const char *html_type="Content-Type: text/html\r\n";
    static const char frame_body[]="<div id=h><template shadowrootmode=open><p>framed</p></template></div>";
    static const char custom_body[]="<x-no id=h><template shadowrootmode=open><p>framed</p></template></x-no>";

    fake_answer(NULL,"https://fixture.test/f.html",200,html_type,frame_body);
    frames_load_page("<p id=out>-</p><iframe id=a src=f.html></iframe>","https://fixture.test/page",true);
    frames_scripts_settle();
    (void)frames_load_settle(NULL);
    Page *a=frames_of(&g.page,"a");
    check(a!=NULL && dsd_is(dsd_root_of(probe_id_in(a->way.doc,"h")),"<p>framed</p>"),
          "declarative document: a frame's document makes its roots");
    frames_load_drop();

    /* The frame's first script inside a root makes the frame's binding
     * while the template is open; the root stays in the frame's document. */
    static const char script_body[]=
        "<div id=h><template shadowrootmode=open><p>-</p><script>var r=document.getElementById('h').shadowRoot;"
        "r.firstChild.textContent='own:'+(r.ownerDocument===document)</script><p id=a>-</p></template></div>"
        "<script>var s=document.getElementById('h').shadowRoot.getElementById('a');"
        "s.textContent='later:'+(s.ownerDocument===document)</script>";
    fake_answer(NULL,"https://fixture.test/f.html",200,html_type,script_body);
    frames_load_page("<p id=out>-</p><iframe id=a src=f.html></iframe>","https://fixture.test/page",true);
    frames_scripts_settle();
    (void)frames_load_settle(NULL);
    a=frames_of(&g.page,"a");
    const char *framed=a!=NULL ? dsd_root_of(probe_id_in(a->way.doc,"h")) : "-";
    bool own=strstr(framed,"<p>own:true</p>")!=NULL && strstr(framed,">later:true</p>")!=NULL;
    if (!own) printf("declarative document: frame's root [%s]\n",framed);
    check(own,"declarative document: a frame's first script inside a root leaves the root in the frame's document");
    frames_load_drop();

    fake_answer(NULL,"https://fixture.test/f.html",200,html_type,frame_body);
    a=keep_page("<iframe id=a src=f.html></iframe>","");
    check(keep_is(keep_read(""),"true|e1|https://fixture.test/f.html"),
          "declarative document: the frame's window is kept for its document");
    a=frames_of(&g.page,"a");
    check(a!=NULL && dsd_is(dsd_root_of(probe_id_in(a->way.doc,"h")),"<p>framed</p>"),
          "declarative document: a document arriving in a kept window makes its roots");
    frames_load_drop();

    fake_answer(NULL,"https://fixture.test/f.html",200,html_type,custom_body);
    a=keep_page("<iframe id=a src=f.html></iframe>",
                "w.customElements.define('x-no',class extends w.HTMLElement{static disabledFeatures=['shadow']});");
    check(keep_is(keep_read(""),"true|e1|https://fixture.test/f.html"),
          "declarative document: the window that defined the name is kept for the document");
    a=frames_of(&g.page,"a");
    check(a!=NULL && dsd_is(dsd_root_of(probe_id_in(a->way.doc,"h")),"-"),
          "declarative document: a definition made in the kept window before its document arrived refuses the root");
    frames_load_drop();

    /* A definition is its own window's: the page's does not reach a frame's
     * document, whose root is made. */
    fake_answer(NULL,"https://fixture.test/f.html",200,html_type,custom_body);
    frames_load_page("<script>customElements.define('x-no',class extends HTMLElement{static disabledFeatures=['shadow']})"
                     "</script><iframe id=a src=f.html></iframe>","https://fixture.test/page",true);
    frames_scripts_settle();
    (void)frames_load_settle(NULL);
    a=frames_of(&g.page,"a");
    check(a!=NULL && dsd_is(dsd_root_of(probe_id_in(a->way.doc,"h")),"<p>framed</p>"),
          "declarative document: a definition in the page's window leaves a frame's document its root");
    frames_load_drop();
    s_shadow_dom=had;
}

/* With shadow trees off the document parser makes no roots. */
static void dsd_document_switch_off_cases(void) {
    bool had=s_shadow_dom;
    s_shadow_dom=false;
    loop_page("<div id=h><template shadowrootmode=open><p>a</p></template></div>");
    check(loop_settle() && g.page.tree!=NULL,"declarative document, shadow trees off: the page arrives");
    const os64_html_node_t *host=probe_id("h");
    check(host!=NULL && host->shadow_root==NULL && host->first_child!=NULL &&
          os64_streq(host->first_child->name,"template"),
          "declarative document, shadow trees off: the template stays a template");
    loop_drop();
    s_shadow_dom=had;
}

/* tools/pages/declarative-shadow-document.html, the page read by eye, from
 * its file and served, with scripts on (its rows say pass) and off (its
 * roots are made and laid out, its rows not run). */
static void dsd_document_page_cases(void) {
    char *page=classic_source("tools/pages","declarative-shadow-document.html");
    if (page==NULL) return;
    bool had=s_shadow_dom;
    s_shadow_dom=true;
    static const char *const kRows[]={
        "1. open root: attached true, light child slotted true, template left false - pass",
        "2. closed root: hidden true, template left false - pass",
        "3. scripts: the root's script ran in the host's root true - pass",
        "4. second template: kept inert true - pass",
        "5. getHTML: round trip through setHTMLUnsafe equal true - pass",
    };
    for (int way=0;way<4;way++) {
        bool file=(way&1)!=0, scripts=(way&2)==0;
        char what[96];
        snprintf(what,sizeof(what),"declarative document page (%s, scripts %s)",file ? "file" : "served",scripts ? "on" : "off");
        if (file) {
            stream_window();
            g.scripts_on=scripts; g.script_ms=5000; now_ms=100;
            slurp_path="/pages/declarative-shadow-document.html";
            slurp_bytes=page;
            open_address(slurp_path,NAV_GO,NULL,NULL);
        } else {
            loop_scripts_off=!scripts;
            loop_page(page);
        }
        bool arrived=loop_settle() && g.page.tree!=NULL;
        if (!arrived) printf("%s: never arrived\n",what);
        check(arrived,"declarative document page: the page arrives");
        for (size_t i=0;arrived && i<sizeof(kRows)/sizeof(kRows[0]);i++) {
            char id[3]={'r',(char)('1'+i),'\0'};
            char running[16];
            snprintf(running,sizeof(running),"%c. running",(char)('1'+i));
            const char *said=probe_text_of(id);
            bool ok=os64_streq(said,scripts ? kRows[i] : running);
            if (!ok) printf("%s: %s\n",what,said);
            check(ok,"declarative document page: a row says pass with scripts on, and is not run with them off");
        }
        const os64_html_node_t *one=probe_id("one"), *two=probe_id("two"), *three=probe_id("three"),
                               *four=probe_id("four");
        check(one!=NULL && one->shadow_root!=NULL && two!=NULL && two->shadow_root!=NULL && three!=NULL &&
              three->shadow_root!=NULL && four!=NULL && four->shadow_root!=NULL && four->first_child!=NULL &&
              os64_streq(four->first_child->name,"template"),
              "declarative document page: each host has its root, and the second template stays a template");
        const os64_html_node_t *drawn=one!=NULL && one->shadow_root!=NULL ? one->shadow_root->first_child : NULL;
        const flow_box_t *box=arrived && drawn!=NULL ? flow_box_for(g.page.tree,drawn) : NULL;
        check(box!=NULL && box->rect.w>0 && box->rect.h>0,"declarative document page: the root is laid out");
        if (file) slurp_path=NULL;
        loop_scripts_off=false;
        loop_drop();
    }
    s_shadow_dom=had;
    free(page);
}

static void dsd_document_cases(void) {
    dsd_document_action_cases();
    dsd_document_binding_cases();
    dsd_document_shape_cases();
    dsd_document_policy_cases();
    dsd_document_scripts_off_cases();
    dsd_document_streamed_cases();
    dsd_document_frame_cases();
    dsd_document_switch_off_cases();
    dsd_document_page_cases();
}
