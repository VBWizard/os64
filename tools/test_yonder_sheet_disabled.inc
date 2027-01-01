/* A STYLE SHEET TURNED OFF (SHEET_RULES.md § 8): a sheet whose disabled
 * flag is set gives the page's cascade nothing and keeps its entry, its
 * parse and its imports; the flag holds across every table made over again;
 * and a link whose `disabled` ATTRIBUTE goes is asked for again, in one
 * task or two. The suite runs every case with frames off and on. Widths are
 * read off the SHOWN tree, and off #m where a script measured. */

#define OFF_M "document.getElementById('m').textContent="
/* Each link's load and error, in order, in #out. */
#define OFF_LOG "<p id=out></p><script>var log=[];['load','error'].forEach(function(k){" \
    "document.addEventListener(k,function(e){if(e.target.tagName!=='LINK')return;log.push(k+' '+e.target.id);" \
    "document.getElementById('out').textContent=log.join('|')},true)})</script>"
#define OFF_W(id) "document.getElementById('" id "').offsetWidth"

/* A style's sheet and the style itself: off and on at once for the script
 * that did it and for the shown tree, in its own place among the sheets,
 * with no parse and no table entry lost, and an off sheet's edited rule
 * showing once it is on. */
static void sheet_off_style(void) {
    loop_page("<style>div{width:10px}</style><style id=s>div{width:20px;color:#ff0000}</style>"
              "<style>#b{width:30px}</style><div id=a>a</div><div id=b>b</div><p id=m>-</p>");
    check(load_settle() && rules_w("a")==20 && rules_w("b")==30 && g.page.sheets_off==0,"sheet off (style): all on");
    const SheetParse *parse=rules_parse("s");
    int32_t table=g.page.nsheets;
    check(rules_js(RULES_S "S.disabled=true;var o=" OFF_W("a") ";S.disabled=false;var n=" OFF_W("a") ";S.disabled=true;"
                   OFF_M "[o,n," OFF_W("a") "].join()") && load_settle() &&
          probe_text_is("m","10,20,10") && rules_w("a")==10 && rules_w("b")==30 && rules_color("a")==0,
          "sheet off (style): off, on and off again, each measured by the script, and off on the shown tree");
    check(g.page.sheets_off==1 && g.page.nsheets==table && rules_parse("s")==parse && rules_entry("s")->ready,
          "sheet off (style): its entry stays, its parse the same one");
    uint64_t version=os64_html_version(g.page.way.doc), rendered=g.page.rendered_version;
    check(rules_js(RULES_S "S.disabled=true;document.getElementById('s').disabled=1") && load_settle() &&
          os64_html_version(g.page.way.doc)==version && g.page.rendered_version==rendered,
          "sheet off (style): the value it had rebuilds nothing");
    check(rules_js(RULES_S "S.cssRules[0].style.width='25px'") && load_settle() && rules_w("a")==10,
          "sheet off (style): a rule edited while it is off shows nothing");
    check(rules_js("document.getElementById('s').disabled=false") && load_settle() && rules_w("a")==25 &&
          rules_w("b")==30 && rules_color("a")==0xff0000 && g.page.sheets_off==0,
          "sheet off (style): the style's own `disabled` turns it on, in its place, with the edit");
    /* `media` and `title` are the same sheet; a new text is a new one. */
    check(rules_js("var s=document.getElementById('s');s.disabled=true;s.media='all';s.title=''") && load_settle() &&
          rules_w("a")==10,"sheet off (style): a media written keeps it off");
    check(rules_js("document.getElementById('s').textContent='div{width:40px}'") && load_settle() && rules_w("a")==40 &&
          g.page.sheets_off==0,"sheet off (style): a new text is a new sheet, on");
    loop_drop();
}

/* The rest of what a sheet gives a page: a custom property, and an @import,
 * which goes with its parent and is not fetched again. */
static void sheet_off_parts(void) {
    unsigned submits=sheet_submits;
    loop_page("<style>#b{width:var(--w,12px)}</style><style id=s>@import 'i.css';:root{--w:50px}</style>"
              "<div id=b>b</div><div id=c>c</div>");
    check(load_settle() && sheet_land("/i.css","#c{width:60px}") && load_settle() && rules_w("b")==50 &&
          rules_w("c")==60 && sheet_submits==submits+1,"sheet off (parts): all on");
    check(rules_js(RULES_S "S.disabled=true") && load_settle() && rules_w("b")==12 && rules_w("c")!=60,
          "sheet off (parts): its custom property and its import go with it");
    check(rules_js(RULES_S "S.disabled=false") && load_settle() &&
          rules_w("b")==50 && rules_w("c")==60 && sheet_submits==submits+1 && nsheet_jobs==0,
          "sheet off (parts): all of it back, nothing fetched");
    loop_drop();
    /* An import of a sheet turned off before it came is fetched, and waits.
     * The sheet is a script's, since the first tree waits for a parsed one's. */
    loop_page("<div id=a>a</div>");
    check(load_settle() && rules_js("var s=document.createElement('style');s.id='s';s.textContent='@import \"late.css\";';"
                                    "document.head.appendChild(s);s.disabled=true") && load_settle() &&
          sheet_land("/late.css","#a{width:60px}") &&
          load_settle() && rules_w("a")!=60,"sheet off (parts): an import that lands under an off sheet");
    check(rules_js(RULES_S "S.disabled=false") && load_settle() && rules_w("a")==60 && nsheet_jobs==0,
          "sheet off (parts): applies once its parent is on");
    loop_drop();
}

/* An SVG `style` is a sheet of the same document, turned off the same way. */
static void sheet_off_svg(void) {
    loop_page("<style>div{width:10px}</style><svg width=1 height=1><style id=s>div{width:20px}</style></svg><div id=a>a</div>");
    check(load_settle() && rules_w("a")==20,"sheet off (svg): on");
    check(rules_js(RULES_S "S.disabled=true;if(!document.getElementById('s').disabled)throw 1") && load_settle() &&
          rules_w("a")==10 && rules_js("document.getElementById('s').disabled=false") && load_settle() && rules_w("a")==20,
          "sheet off (svg): off by its sheet, on by its element");
    loop_drop();
}

/* The flag is held for the element, not for the page's script: with every
 * reference let go and the engine's heap collected, another change's
 * rebuild leaves the sheet off. */
static void sheet_off_collected(void) {
    loop_page("<style>div{width:10px}</style><style id=s>div{width:20px}</style><div id=a>a</div><p id=t>t</p>");
    check(load_settle() && rules_js(RULES_S "S.disabled=true;S=null") && load_settle() && rules_w("a")==10,
          "sheet off (collected): off");
    holders_collect();
    holders_collect();
    check(rules_js("document.getElementById('t').textContent='z'") && load_settle() && probe_text_is("t","z") &&
          rules_w("a")==10 && g.page.sheets_off==1,"sheet off (collected): a collection and a rebuild leave it off");
    check(rules_js("if(!document.getElementById('s').disabled)throw 1;document.getElementById('s').disabled=false") &&
          load_settle() && rules_w("a")==20,"sheet off (collected): it reads off, and is turned on");
    loop_drop();
}

/* A link's sheet: its flag fetches nothing and fires nothing, and goes with
 * the sheet when the link names another address. */
static void sheet_off_link(void) {
    unsigned submits=sheet_submits;
    loop_page("<style>div{width:10px}</style>" OFF_LOG "<link id=s rel=stylesheet href=a.css><div id=a>a</div>");
    check(loop_settle() && sheet_land("/a.css","div{width:20px}") && load_settle() && rules_w("a")==20 &&
          probe_text_is("out","load s"),"sheet off (link): loaded");
    check(rules_js(RULES_S "S.disabled=true;if(document.getElementById('s').disabled)throw 1") && load_settle() &&
          rules_w("a")==10 && rules_js("document.getElementById('s').disabled=false") && load_settle() && rules_w("a")==10,
          "sheet off (link): off, and its attribute, not there, turns nothing on");
    check(rules_js(RULES_S "S.disabled=false") && load_settle() && rules_w("a")==20 && probe_text_is("out","load s") &&
          sheet_submits==submits+1 && nsheet_jobs==0,"sheet off (link): on, with no fetch and no event");
    check(rules_js(RULES_S "S.disabled=true;document.getElementById('s').href='a.css'") && load_settle() && rules_w("a")==10,
          "sheet off (link): the same address is the same sheet, off");
    check(rules_js("document.getElementById('s').href='b.css'") && load_settle() && sheet_land("/b.css","div{width:30px}") &&
          load_settle() && rules_w("a")==30,"sheet off (link): another address is another sheet, on");
    loop_drop();
}

/* A link's `disabled` attribute put on and taken off: HTML fetches the
 * sheet again and fires `load` again, and until it lands the link has none.
 * In two tasks, then in one, which leaves the link as it was but for the
 * version libdom keeps of its enabling; then
 * later rebuilds, which ask for nothing more; and the failed fetch, whose
 * `error` comes again. Another link beside it is left alone. */
static void sheet_off_attribute(void) {
    unsigned submits=sheet_submits;
    loop_page("<style>div{width:10px}</style>" OFF_LOG "<link id=s rel=stylesheet href=a.css>"
              "<link id=o rel=stylesheet href=o.css><div id=a>a</div><p id=m>-</p><p id=t>t</p>");
    check(loop_settle() && sheet_land("/a.css","div{width:20px}") && sheet_land("/o.css","p{margin:0}") && load_settle() &&
          rules_w("a")==20 && probe_text_is("out","load s|load o"),"link disabled: loaded");
    check(rules_js("document.getElementById('s').disabled=true") && load_settle() && rules_w("a")==10 && nsheet_jobs==0 &&
          rules_js("document.getElementById('s').disabled=false") && load_settle() && rules_w("a")==10 &&
          sheet_out("/a.css") && nsheet_jobs==1 && sheet_land("/a.css","div{width:20px}") && load_settle() &&
          rules_w("a")==20 && probe_text_is("out","load s|load o|load s"),
          "link disabled: off, then on in a later task, fetched and told again");
    check(rules_js("var l=document.getElementById('s'),S=l.sheet;l.disabled=true;var o=" OFF_W("a") ";l.disabled=false;"
                   OFF_M "[o," OFF_W("a") "," OFF_W("a") ",S.ownerNode===null,l.sheet!==S].join()") && load_settle() &&
          probe_text_is("m","10,10,10,true,true") && rules_w("a")==10 && sheet_out("/a.css") && nsheet_jobs==1,
          "link disabled: off and on in one task: no sheet to the script or the page until it is fetched");
    check(rules_js("document.getElementById('t').textContent='y'") && load_settle() && sheet_out("/a.css") && nsheet_jobs==1 &&
          sheet_land("/a.css","div{width:21px}") && load_settle() && rules_w("a")==21 &&
          probe_text_is("out","load s|load o|load s|load s"),
          "link disabled: it lands across another rebuild, what was fetched applies, and load comes once");
    unsigned after=sheet_submits;
    check(after>submits && rules_js("document.getElementById('t').textContent='z'") && load_settle() && nsheet_jobs==0 &&
          sheet_submits==after && rules_w("a")==21 &&
          probe_text_is("out","load s|load o|load s|load s"),
          "link disabled: a later rebuild asks for nothing more");
    /* The attribute off and on with no measurement between, then a failure. */
    check(rules_js("var l=document.getElementById('s');l.toggleAttribute('disabled');l.toggleAttribute('disabled')") &&
          load_settle() && sheet_land("/a.css",NULL) && load_settle() && rules_w("a")==10 &&
          probe_text_is("out","load s|load o|load s|load s|error s"),
          "link disabled: a fetch that fails the second time is told as an error");
    check(rules_js("var l=document.getElementById('s');l.disabled=true;l.disabled=false") && load_settle() &&
          sheet_land("/a.css","div{width:22px}") && load_settle() && rules_w("a")==22,
          "link disabled: a failed one is asked for again");
    /* Off while its fetch is out: no sheet and no event. */
    check(rules_js("document.getElementById('out').textContent='';log=[];var l=document.getElementById('s');"
                   "l.disabled=true;l.disabled=false") && load_settle() && sheet_out("/a.css") &&
          rules_js("document.getElementById('s').disabled=true") && load_settle() && nsheet_jobs==0 && rules_w("a")==10 &&
          probe_text_of("out")[0]=='\0',"link disabled: off while its fetch is out, the fetch dropped, nothing told");
    loop_drop();
}

/* What a parser-inserted script did after the stream took a sheet is on the
 * arriving page's first tree: a style turned off, and a link that had
 * landed disabled and enabled, which is asked for again at once. A later
 * script and the first paint wait for it as for any link, and nothing of
 * its old sheet is left, an @import's rules among them. One toggled at
 * DOMContentLoaded holds the first paint too, and one toggled while its
 * fetch is out is told once. */
static void sheet_off_stream(void) {
    loop_page("<style>div{width:10px}</style><style id=s>div{width:20px}</style><div id=a>a</div>"
              "<script>document.getElementById('s').disabled=true</script><p>tail</p>");
    check(loop_settle() && g.page.tree!=NULL && rules_w("a")==10,"sheet off (stream): off on the first tree");
    check(rules_js(RULES_S "S.disabled=false") && load_settle() && rules_w("a")==20,"sheet off (stream): and on");
    loop_drop();
    unsigned submits=sheet_submits;
    loop_page("<style>div{width:10px}</style>" OFF_LOG "<link id=s rel=stylesheet href=a.css><div id=a>a</div><div id=b>b</div>"
              "<script>var w=" OFF_W("a") "+','+" OFF_W("b") ",l=document.getElementById('s');l.disabled=true;l.disabled=false;"
              "w+=','+" OFF_W("a") ";</script><script>l.title=w+','+" OFF_W("a") "+','+" OFF_W("b") "</script><p>tail</p>");
    check(loop_settle() && sheet_land("/a.css","@import 'i.css';#a{width:20px}") && loop_settle() &&
          sheet_land("/i.css","#b{width:30px}"),"sheet off (stream): the script waited for the link and its import");
    check(loop_settle() && sheet_out("/a.css") && nsheet_jobs==1 && g.stream.active,
          "sheet off (stream): a link toggled by a parser script is asked for again, and the next script waits");
    check(sheet_land("/a.css","#a{width:21px}") && loop_settle() && g.page.tree!=NULL &&
          attr_is(probe_id("s"),"title","20,30,10,21,10") && rules_w("a")==21 && rules_w("b")==10,
          "sheet off (stream): each script's widths, and the first tree has the new sheet and nothing of the old");
    if (g.page.diag==NULL) g.page.diag=diag_new_claimed("http://fixture.test/sheet-off",1);
    diag_observe(&g.page,"test");
    const char *line=g.page.diag!=NULL ? yonder_diag_fact_value(g.page.diag,"sheets") : NULL;
    check(g.page.nsheets==4 && line!=NULL && strcmp(line,"2, 2 ready")==0,
          "sheet off (stream): the record counts neither the old sheet nor its import");
    check(load_settle() && nsheet_jobs==0 && sheet_submits==submits+3 && rules_w("a")==21 &&
          probe_text_is("out","load s|load s"),"sheet off (stream): told again, and asked for no more");
    loop_drop();
    /* A script's measurement after its toggle is kept with the count of
     * sheets ready then, and the link's landing again makes that count: a
     * timer that measures before the document changes is given the new
     * sheet's width, not the kept one. The body comes on as half a tag,
     * which has the stream look for sheets and changes no document. */
    static const char kHalf[]="<p ", kRest[]=">tail</p><script>document.getElementById('a').title=later</script>";
    loop_page_begin("<style>div{width:10px}</style><link id=s rel=stylesheet href=a.css><div id=a>a</div>"
                    "<script>var l=document.getElementById('s'),later='';setTimeout(function(){later=" OFF_W("a") "+''},100);"
                    "l.disabled=true;l.disabled=false;window.now=" OFF_W("a") "</script>");
    bool toggled=loop_settle() && sheet_land("/a.css","div{width:20px}") && loop_settle();
    stream_post_body((const uint8_t *)kHalf,sizeof(kHalf)-1,YONDER_STREAM_CHUNK);
    check(toggled && loop_settle() && sheet_out("/a.css"),
          "sheet off (stream): a link toggled while the body is still coming is asked for again");
    bool again=sheet_land("/a.css","div{width:21px}") && loop_settle();
    now_ms+=200;
    again=again && loop_settle() && g.stream.active;
    stream_post_body((const uint8_t *)kRest,sizeof(kRest)-1,YONDER_STREAM_CHUNK);
    stream_post_verdict(true,OS64_FETCH_OK,"");
    check(again && loop_settle() && attr_is(probe_id("a"),"title","21"),
          "sheet off (stream): and once it lands the next measurement has it");
    loop_drop();
    loop_page("<style>div{width:10px}</style>" OFF_LOG "<link id=s rel=stylesheet href=a.css><div id=a>a</div>"
              "<script>document.addEventListener('DOMContentLoaded',function(){var l=document.getElementById('s');"
              "l.disabled=true;l.disabled=false})</script>");
    check(loop_settle() && sheet_land("/a.css","div{width:20px}") && loop_settle() && sheet_out("/a.css") &&
          g.coming.active && g.page.tree==NULL,"sheet off (stream): toggled at DOMContentLoaded, the first paint waits");
    check(sheet_land("/a.css","div{width:21px}") && load_settle() && rules_w("a")==21 && nsheet_jobs==0 &&
          probe_text_is("out","load s|load s"),"sheet off (stream): and has it");
    loop_drop();
    loop_page(OFF_LOG "<link id=s rel=stylesheet href=a.css media=print><script>var l=document.getElementById('s');"
              "l.disabled=true;l.disabled=false</script><p>tail</p>");
    check(loop_settle() && sheet_out("/a.css") && nsheet_jobs==1 && sheet_land("/a.css","div{}") && load_settle() &&
          nsheet_jobs==0 && probe_text_is("out","load s"),"sheet off (stream): toggled while its fetch is out, told once");
    loop_drop();
    /* By a timer, while the parsed page waits for another sheet: the fetch
     * that was out lands and tells nothing, and the arrival asks again. */
    loop_page("<style>div{width:10px}</style>" OFF_LOG "<link id=s rel=stylesheet href=a.css media=print><div id=a>a</div>"
              "<script>setTimeout(function(){var l=document.getElementById('s');l.media='all';l.disabled=true;l.disabled=false},100)"
              "</script><link id=o rel=stylesheet href=o.css>");
    check(loop_settle() && g.coming.active && sheet_out("/a.css"),"sheet off (waiting): the page waits for its other sheet");
    now_ms+=200;
    check(loop_settle() && g.coming.active && sheet_land("/a.css","div{width:20px}") && loop_settle() &&
          sheet_land("/o.css","p{margin:0}") && loop_settle() && g.page.tree!=NULL && rules_w("a")==10 && sheet_out("/a.css"),
          "sheet off (waiting): a link a timer toggled is asked for again as the page arrives");
    check(sheet_land("/a.css","div{width:21px}") && load_settle() && rules_w("a")==21 && nsheet_jobs==0 &&
          probe_text_is("out","load o|load s"),"sheet off (waiting): and told once, by the later fetch");
    loop_drop();
}

/* A link that took a preload's response: disabled and enabled, it fetches
 * for itself, once; its sheet's flag asks for nothing; and one handed a
 * failure asks again. */
static void sheet_off_preload(void) {
    static const char css[]="#a{width:160px}";
    for (int fails=0; fails<2; fails++) {
        fake_fetch_reset();
        fake_answer(NULL,"http://fixture.test/s.css",fails ? 404 : 200,"Content-Type: text/css\r\n",css);
        loop_page("<style>div{width:10px}</style><link id=s rel=preload as=style href=s.css "
                  "onload=\"document.getElementById('out').textContent+='L'\" "
                  "onerror=\"document.getElementById('out').textContent+='E'\"><p id=out></p><div id=a>a</div><script>0</script>");
        check(loop_settle() && style_worker_land("/s.css",true) && load_settle() &&
              rules_js("document.getElementById('s').rel='stylesheet'") && load_settle() &&
              style_worker_land("/s.css",false) && load_settle() && rules_w("a")==(fails ? 10 : 160) &&
              nfake_requests==1 && probe_text_is("out",fails ? "LE" : "LL"),
              "sheet off (preload): the link took the preload's response");
        if (!fails) {
            check(rules_js(RULES_S "S.disabled=true") && load_settle() && rules_w("a")==10 &&
                  rules_js(RULES_S "S.disabled=false") && load_settle() && rules_w("a")==160 && nsheet_jobs==0,
                  "sheet off (preload): its sheet off and on fetches nothing");
        }
        check(rules_js("var l=document.getElementById('s');l.disabled=true;l.disabled=false") && load_settle() &&
              nsheet_jobs==1 && style_worker_land("/s.css",false) && load_settle() &&
              rules_w("a")==(fails ? 10 : 160) && probe_text_is("out",fails ? "LEE" : "LLL"),
              "sheet off (preload): its link off and on is asked for again and told once");
        check(rules_js("document.getElementById('s').disabled=true") && load_settle() && rules_w("a")==10 &&
              nsheet_jobs==0 && probe_text_is("out",fails ? "LEE" : "LLL"),"sheet off (preload): and off");
        loop_drop();
    }
    fake_fetch_reset();
}

/* Constructed sheets: one adopted by the document and by a shadow root is
 * off in both; two with one text have a flag each, though the table holds
 * one entry for the text; the option makes one off. */
static void sheet_off_constructed(void) {
    bool had=s_shadow_dom;
    s_shadow_dom=true;
    loop_page("<style>div{width:10px}</style><x-h id=h></x-h><div id=a>a</div><p id=m>-</p><script>"
              "var r=document.getElementById('h').attachShadow({mode:'open'});r.innerHTML='<p>in</p>';"
              "var both=new CSSStyleSheet();both.replaceSync('div{width:20px}:host{display:block;width:21px}');"
              "document.adoptedStyleSheets=[both];r.adoptedStyleSheets=[both]</script>");
    check(load_settle() && rules_w("a")==20 && rules_w("h")==21,"sheet off (constructed): in both trees");
    check(rules_js("both.disabled=true;" OFF_M "[" OFF_W("a") "," OFF_W("h") "!==21].join()") && load_settle() &&
          probe_text_is("m","10,true") && rules_w("a")==10 && rules_w("h")!=21 && g.page.sheets_off==1,
          "sheet off (constructed): off in both, measured and shown, one sheet off");
    check(rules_js("var t=new CSSStyleSheet();t.replaceSync('div{width:20px}:host{display:block;width:21px}');"
                   "window.twin=t;document.getElementById('h').shadowRoot.adoptedStyleSheets=[t]") && load_settle() &&
          rules_w("a")==10 && rules_w("h")==21 && g.page.sheets_off==0,
          "sheet off (constructed): a twin with the same text applies where it is adopted");
    check(rules_js("both.disabled=false;twin.disabled=true") && load_settle() && rules_w("a")==20 && rules_w("h")!=21,
          "sheet off (constructed): and the other way about");
    check(rules_js("var n=new CSSStyleSheet({disabled:true});n.replaceSync('div{width:40px}');window.born=n;"
                   "document.adoptedStyleSheets=[both,n]") && load_settle() && rules_w("a")==20 &&
          rules_js("born.disabled=false") && load_settle() && rules_w("a")==40,"sheet off (constructed): made off, then on");
    loop_drop();
    s_shadow_dom=had;
}

/* The page's record says how many are off, and nothing when none is. */
static void sheet_off_record(void) {
    frames_load_page("<style>div{width:10px}</style><style id=s>div{width:20px}</style><div id=a>a</div>",
                     "https://fixture.test/page",true);
    frames_scripts_settle();
    diag_observe(&g.page,"test");
    const char *line=g.page.diag!=NULL ? yonder_diag_fact_value(g.page.diag,"sheets") : NULL;
    check(line!=NULL && strcmp(line,"2, 2 ready")==0,"sheet off (record): none off is not said");
    check(rules_js(RULES_S "S.disabled=true") && script_rebuild(),"sheet off (record): off");
    diag_observe(&g.page,"test");
    line=g.page.diag!=NULL ? yonder_diag_fact_value(g.page.diag,"sheets") : NULL;
    check(line!=NULL && strcmp(line,"2, 2 ready, 1 off")==0,"sheet off (record): one off is");
    frames_load_drop();
}

/* A frame's document: its own style and constructed sheet turned off, by
 * its script or its parent's, leave the parent's version and sheets alone. */
static void sheet_off_frames(void) {
    if (!s_frames_switch) return;
    bool had=s_shadow_dom;
    s_shadow_dom=true;
    fake_answer(NULL,"https://fixture.test/f.html",200,"Content-Type: text/html\r\n",
                "<style>#x,#y{height:10px;margin:0}</style><style id=s>#x{height:40px}</style><p id=x>x</p><p id=y>y</p>"
                "<script>var c=new CSSStyleSheet();c.replaceSync('#y{height:30px}');document.adoptedStyleSheets=[c]</script>");
    frames_load_page("<style id=s>div{width:20px}</style><div id=a>a</div>"
                     "<iframe id=a2 src=f.html style='width:300px;height:150px;border:0'></iframe>",
                     "https://fixture.test/page",true);
    static const struct { const char *code; int32_t x, y; } kSteps[]={
        {"0",40,30},
        {"document.getElementById('a2').contentDocument.getElementById('s').disabled=true",10,30},
        {"document.getElementById('a2').contentWindow.c.disabled=true",10,10},
        {"var d=document.getElementById('a2').contentDocument;d.getElementById('s').sheet.disabled=false;"
         "d.adoptedStyleSheets[0].disabled=false",40,30},
    };
    uint64_t version=0;
    const SheetParse *parse=NULL;
    for (size_t i=0;i<sizeof(kSteps)/sizeof(kSteps[0]);i++) {
        if (i>0) check(frames_js(kSteps[i].code),"sheet off (frames): the step runs");
        frames_scripts_settle();
        (void)frames_load_settle(NULL);
        s_frames_owed=true;
        frames_resources();
        (void)frames_lay_all();
        Page *c=frames_of(&g.page,"a2");
        const flow_box_t *x=frames_box_in(c,"x"), *y=frames_box_in(c,"y");
        check(x!=NULL && y!=NULL && x->rect.h==(int32_t)zoomed_px(kSteps[i].x,g.page.laid_zoom) &&
              y->rect.h==(int32_t)zoomed_px(kSteps[i].y,g.page.laid_zoom),"sheet off (frames): the frame follows");
        if (i==0) {
            version=os64_html_version(g.page.way.doc);
            parse=rules_parse("s");
        }
        check(os64_html_version(g.page.way.doc)==version && rules_parse("s")==parse && rules_w("a")==20 &&
              g.page.sheets_off==0,"sheet off (frames): the parent is as it was");
    }
    frames_load_drop();
    /* A link the frame's own parser script disabled and enabled is asked
     * for again at the frame's first gathering, and told once: the first
     * request's answer, if it comes, is the older one's. */
    fake_answer(NULL,"https://fixture.test/f.html",200,"Content-Type: text/html\r\n",
                "<style>#x{height:10px;margin:0}</style><script>window.n=0</script>"
                "<link id=s rel=stylesheet href=fa.css onload='n++'><p id=x>x</p>"
                "<script src=fs.js></script>");
    unsigned submits=sheet_submits;
    frames_load_page("<div id=a>a</div><iframe id=a2 src=f.html style='width:300px;height:150px;border:0'></iframe>",
                     "https://fixture.test/page",true);
    /* The frame is gathered while its parse waits for the script, so the
     * table its parser began holds the link the script toggles. */
    frames_scripts_settle();
    (void)frames_load_settle(NULL);
    s_frames_owed=true;
    frames_resources();
    check(sheet_out("/fa.css") && sheet_submits==submits+1 &&
          script_land("/fs.js","var l=document.getElementById('s');l.disabled=true;l.disabled=false"),
          "sheet off (frames): the link's fetch is out as the script after it comes");
    for (int i=0;i<4;i++) {
        frames_scripts_settle();
        (void)frames_load_settle(NULL);
        (void)sheet_land("/fa.css","#x{height:40px}");
        s_frames_owed=true;
        frames_resources();
        (void)frames_lay_all();
    }
    frames_scripts_settle();
    const flow_box_t *x=frames_box_in(frames_of(&g.page,"a2"),"x");
    check(sheet_submits==submits+2,"sheet off (frames): a link toggled by the frame's parser script is fetched again");
    check(x!=NULL && x->rect.h==(int32_t)zoomed_px(40,g.page.laid_zoom) && nsheet_jobs==0 &&
          frames_js("document.getElementById('a').title=String(document.getElementById('a2').contentWindow.n)") &&
          attr_is(probe_id("a"),"title","1"),
          "sheet off (frames): a link toggled by the frame's parser script lands and is told once");
    frames_load_drop();
    s_shadow_dom=had;
}

static void sheet_disabled_cases(void) {
    sheet_off_style();
    sheet_off_parts();
    sheet_off_svg();
    sheet_off_collected();
    sheet_off_link();
    sheet_off_attribute();
    sheet_off_stream();
    sheet_off_preload();
    sheet_off_constructed();
    sheet_off_record();
    sheet_off_frames();
}
