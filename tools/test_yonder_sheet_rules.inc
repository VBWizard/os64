/* A `style` ELEMENT'S SHEET FOLLOWS ITS RULES (SHEET_RULES.md § 6, SR.3):
 * once a script inserts, deletes or edits a rule, yonder's sheet table
 * reads the element's sheet from its rules' joined text
 * (yonder_scripts_sheet_text), shares the parse while the pair or the text
 * is the same, carries the element's `load` by its sheet, and finds what a
 * script changed before the page or a frame was gathered (sheets_stale).
 * One case for each row of the design's lifecycle table; the suite runs
 * every one with frames off and on. Widths are read off the SHOWN tree. */

#define RULES_S "var S=document.getElementById('s').sheet;"

/* Runs `code` as a task of the shown page, and the rebuild that follows. */
static bool rules_js(const char *code) {
    char address[16384];
    snprintf(address,sizeof(address),"javascript:void(function(){%s}())",code);
    return yonder_scripts_address(g.page.scripts,address,NULL) && script_turn();
}
static const flow_box_t *rules_box(const char *id) {
    return g.page.tree!=NULL && probe_id(id)!=NULL ? flow_box_for(g.page.tree,probe_id(id)) : NULL;
}
static int32_t rules_w(const char *id) {
    const flow_box_t *box=rules_box(id);
    return box!=NULL ? flow_box_doc_rect(box,scroll_now()).w : -1;
}
static uint32_t rules_color(const char *id) {
    const flow_box_t *box=rules_box(id);
    return box!=NULL && box->style!=NULL ? box->style->color : 0;
}
/* The table's entry for the element `id`, NULL when it has none. */
static const Sheet *rules_entry(const char *id) {
    int32_t e=probe_id(id)!=NULL ? sheet_of(&g.page,probe_id(id)) : -1;
    return e>=0 ? g.page.sheets[e] : NULL;
}
static const SheetParse *rules_parse(const char *id) {
    const Sheet *sh=rules_entry(id);
    return sh!=NULL ? sh->source : NULL;
}

/* Row 3: insertRule, a rule's style, its selectorText and deleteRule each
 * restyle the shown tree, and a geometry read sees what the shown page
 * will. */
static void sheet_rules_follow(void) {
    loop_page("<style id=s>div{width:10px;color:#000001}</style><div id=a>a</div><div id=b>b</div><p id=m>-</p>");
    check(load_settle() && rules_w("a")==10,"sheet rules: the style's text styles");
    check(rules_js(RULES_S "S.insertRule('#a{width:20px;color:#ff0000}',1);"
                   "document.getElementById('m').textContent=String(document.getElementById('a').offsetWidth)") &&
          load_settle() && rules_w("a")==20 && rules_color("a")==0xff0000 && probe_text_is("m","20"),
          "sheet rules: an inserted rule styles the shown tree, and the script measures it");
    const Sheet *sh=rules_entry("s");
    check(sh!=NULL && sh->rules_key!=0 && sh->source!=NULL && sh->ready,
          "sheet rules: the entry is read from the sheet's rules");
    check(rules_js(RULES_S "S.cssRules[1].style.width='30px'") && load_settle() && rules_w("a")==30,
          "sheet rules: a rule's style edited restyles");
    check(rules_js(RULES_S "S.cssRules[1].selectorText='#b'") && load_settle() && rules_w("a")==10 &&
          rules_w("b")==30 && rules_color("b")==0xff0000,
          "sheet rules: a rule's selectorText moves it");
    check(rules_js(RULES_S "S.deleteRule(1)") && load_settle() && rules_w("b")==10 && rules_color("b")==1,
          "sheet rules: a deleted rule styles nothing");
    loop_drop();
}

/* Row 3, the pair's two halves: two `style` elements each changed once
 * stand at the same generation under different keys, and a sheet made
 * again and changed once stands at the generation the old one stood at,
 * under a new key. */
static void sheet_rules_two_sheets(void) {
    loop_page("<style id=s1>div{width:10px}</style><style id=s2>#b{width:15px}</style>"
              "<div id=a>a</div><div id=b>b</div>");
    check(load_settle() && rules_w("a")==10 && rules_w("b")==15,"sheet rules (two): the texts style");
    check(rules_js("document.getElementById('s1').sheet.insertRule('#a{width:21px}',1);"
                   "document.getElementById('s2').sheet.insertRule('#b{width:22px}',1)") &&
          load_settle() && rules_w("a")==21 && rules_w("b")==22,
          "sheet rules (two): each sheet keeps its own rules");
    const Sheet *one=rules_entry("s1"), *two=rules_entry("s2");
    check(one!=NULL && two!=NULL && one->rules_generation==two->rules_generation &&
          one->rules_key!=two->rules_key,"sheet rules (two): one generation, two keys");
    uint64_t key=one!=NULL ? one->rules_key : 0, generation=one!=NULL ? one->rules_generation : 0;
    check(rules_js("var s=document.getElementById('s1');s.textContent='div{width:10px}';"
                   "s.sheet.insertRule('#a{width:34px}',1)") && load_settle() && rules_w("a")==34,
          "sheet rules (two): a sheet made again and changed once is read from its own rules");
    one=rules_entry("s1");
    check(one!=NULL && one->rules_key!=key && one->rules_generation==generation,
          "sheet rules (two): the new sheet stands at the old one's generation under a new key");
    loop_drop();
}

/* Row 7: a rebuild with nothing changed in the sheet shares its parse, and
 * the cascade is updated, not built. Row 8: a rule written with the value
 * it had moves the version and the generation, and shares the parse by its
 * text. */
static void sheet_rules_unchanged(void) {
    loop_page("<style id=s>div{width:10px}</style><div id=a>a</div><p id=t>t</p>");
    check(load_settle() && rules_js(RULES_S "S.insertRule('#a{width:20px}',1)") && load_settle() &&
          rules_w("a")==20,"sheet rules (unchanged): the rule styles");
    const SheetParse *parse=rules_parse("s");
    uint64_t serial=parse!=NULL ? parse->parsed.serial : 0;
    uint32_t parses=live_parses();
    const garb_cascade_t *cascade=g.page.cascade;
    uint64_t updates=cascade!=NULL ? garb_cascade_updates(cascade) : 0;
    check(rules_js("document.getElementById('t').textContent='z'") && load_settle() && probe_text_is("t","z"),
          "sheet rules (unchanged): another change rebuilds");
    check(parse!=NULL && rules_parse("s")==parse && parse->parsed.serial==serial && live_parses()==parses &&
          g.page.cascade==cascade && garb_cascade_updates(g.page.cascade)>updates && rules_w("a")==20,
          "sheet rules (unchanged): the changed sheet's parse is shared, and the cascade updated, not built");
    const Sheet *sh=rules_entry("s");
    uint64_t generation=sh!=NULL ? sh->rules_generation : 0, version=os64_html_version(g.page.way.doc);
    updates=garb_cascade_updates(g.page.cascade);
    check(rules_js(RULES_S "var r=S.cssRules[1];r.style.width=r.style.width") && load_settle(),
          "sheet rules (same text): a rule written with its own value");
    sh=rules_entry("s");
    check(sh!=NULL && sh->rules_generation>generation && os64_html_version(g.page.way.doc)>version &&
          rules_parse("s")==parse && live_parses()==parses && g.page.cascade==cascade &&
          garb_cascade_updates(g.page.cascade)>updates && rules_w("a")==20,
          "sheet rules (same text): the version and generation move, the parse is shared by its text, "
          "the cascade updated");
    loop_drop();
}

/* Rows 3, 5, 5a, 6: a rule change fires no `load` at the element; a change
 * of its text does, and so does a text change with a rule inserted in the
 * same task, whether the sheet it replaces was read from its text or from
 * its rules, and the element put back after a rule change. */
static void sheet_rules_load(void) {
    loop_page("<p id=out>0</p><style id=s onload=\"var o=document.getElementById('out');"
              "o.textContent=String(+o.textContent+1)\">div{width:10px}</style><div id=a>a</div>");
    check(load_settle() && probe_text_is("out","1") && rules_w("a")==10,"sheet rules (load): the style's load");
    check(rules_js(RULES_S "S.insertRule('#a{width:20px}',1)") && load_settle() && rules_w("a")==20 &&
          rules_js(RULES_S "S.cssRules[1].style.width='30px'") && load_settle() && rules_w("a")==30 &&
          probe_text_is("out","1"),
          "sheet rules (load): rule changes fire no load");
    check(rules_js("document.getElementById('s').textContent='div{width:40px}'") && load_settle() &&
          rules_w("a")==40 && probe_text_is("out","2"),
          "sheet rules (load): a text change is a new sheet, read from its text, and fires load");
    check(rules_js("var s=document.getElementById('s');s.textContent='div{width:50px}';"
                   "s.sheet.insertRule('#a{width:60px}',1)") && load_settle() &&
          rules_w("a")==60 && probe_text_is("out","3"),
          "sheet rules (load): a text change and a rule inserted in one task fire load once");
    check(rules_js(RULES_S "S.insertRule('#a{width:70px}',2)") && load_settle() && rules_w("a")==70 &&
          probe_text_is("out","3"),"sheet rules (load): a rule inserted into the new sheet fires none");
    check(rules_js("var s=document.getElementById('s');s.textContent='div{width:80px}';"
                   "s.sheet.insertRule('#a{width:90px}',1)") && load_settle() &&
          rules_w("a")==90 && probe_text_is("out","4"),
          "sheet rules (load): a sheet read from its rules, made again and changed in one task, fires load");
    check(rules_js("var s=document.getElementById('s'),p=s.parentNode;p.removeChild(s);p.appendChild(s)") &&
          load_settle() && rules_w("a")==80 && probe_text_is("out","5"),
          "sheet rules (load): put back after a rule change, a new sheet from its text, and load again");
    loop_drop();
}

/* Row 4: a refused call moves no version and rebuilds nothing. */
static void sheet_rules_refused(void) {
    loop_page("<style id=s>div{width:10px}</style><div id=a>a</div>");
    check(load_settle() && rules_js(RULES_S "S.insertRule('#a{width:20px}',1)") && load_settle(),
          "sheet rules (refused): a rule inserted");
    uint64_t version=os64_html_version(g.page.way.doc), rendered=g.page.rendered_version;
    const SheetParse *parse=rules_parse("s");
    check(rules_js(RULES_S "try{S.insertRule('#a{}',9)}catch(e){}try{S.deleteRule(9)}catch(e){}"
                   "try{S.insertRule('a{}b{}',0)}catch(e){}try{S.insertRule('@import \"x.css\";',2)}catch(e){}") &&
          load_settle() && os64_html_version(g.page.way.doc)==version && g.page.rendered_version==rendered &&
          rules_parse("s")==parse && rules_w("a")==20,
          "sheet rules (refused): refused calls move no version, and nothing is rebuilt or parsed");
    loop_drop();
}

/* Row 3's imports: one already in when the sheet changes is found again,
 * not fetched; one a script inserts is fetched once, styles when it lands,
 * and is found at the next rebuild. */
static void sheet_rules_imports(void) {
    unsigned submits=sheet_submits;
    loop_page("<style id=s>@import 'i.css'; div{width:10px}</style><div id=a>a</div><p id=t>t</p>");
    check(load_settle() && sheet_land("/i.css","#a{width:40px}") && load_settle() && rules_w("a")==40 &&
          sheet_submits==submits+1,"sheet rules (imports): the style's import lands");
    check(rules_js(RULES_S "S.insertRule('#a{color:#ff0000}',S.cssRules.length)") && load_settle() &&
          rules_w("a")==40 && rules_color("a")==0xff0000 && sheet_submits==submits+1 && nsheet_jobs==0,
          "sheet rules (imports): an import already in is found again, not fetched");
    check(rules_js(RULES_S "S.insertRule('@import url(j.css)',0)") && load_settle() &&
          sheet_submits==submits+2 && sheet_out("/j.css"),
          "sheet rules (imports): an import a script inserts is sent for once");
    check(sheet_land("/j.css","#a{height:7px}") && load_settle() && rules_box("a")!=NULL &&
          rules_box("a")->rect.h==7 && rules_w("a")==40,"sheet rules (imports): it styles when it lands");
    check(rules_js("document.getElementById('t').textContent='z'") && load_settle() &&
          sheet_submits==submits+2 && nsheet_jobs==0 && rules_box("a")->rect.h==7,
          "sheet rules (imports): the next rebuild finds both, and fetches neither");
    loop_drop();
}

/* Row 9: a changed sheet whose joined text will not parse (past
 * GARB_SHEET_MAX) is left out, and a CSSOM change owes no event: neither
 * load nor error after the element was told. The rules are many, each
 * small, under the binding budget yonder gives a page by default
 * (page_memory_mb's share, far past libdom's own 8 MiB, which would refuse
 * the rules before their joined text could pass the limit). */
static void sheet_rules_unparsable(void) {
    page_memory_set((yonder_page_memory_t){.dom=(size_t)64<<20});
    loop_page("<p id=out>0 0</p><style>div{width:10px}</style><style id=s onload=\"var o=document.getElementById('out');"
              "var n=o.textContent.split(' ');o.textContent=(+n[0]+1)+' '+n[1]\" "
              "onerror=\"var o=document.getElementById('out');var n=o.textContent.split(' ');"
              "o.textContent=n[0]+' '+(+n[1]+1)\">#a{width:20px}</style><div id=a>a</div><p id=m>-</p>");
    check(load_settle() && probe_text_is("out","1 0") && rules_w("a")==20,"sheet rules (unparsable): told once");
    check(rules_js(RULES_S "var one='#a{--x:'+'a'.repeat(1<<20)+'}',m=document.getElementById('m');"
                   "try{for(var i=1;i<=9;i++)S.insertRule(one,i);m.textContent=String(S.cssRules.length)}"
                   "catch(e){m.textContent=e.name}") &&
          load_settle() && probe_text_is("m","10") && rules_w("a")==10 && probe_text_is("out","1 0"),
          "sheet rules (unparsable): rules past what a sheet may hold leave it out, telling nothing");
    check(rules_js(RULES_S "while(S.cssRules.length>1)S.deleteRule(1)") && load_settle() && rules_w("a")==20 &&
          probe_text_is("out","1 0"),"sheet rules (unparsable): the rules gone, the sheet styles again");
    loop_drop();
    page_memory_set((yonder_page_memory_t){0});
}

/* Rows 10a and 10b: every allocation of the turn that deletes a rule and
 * rebuilds refused in turn, libdom's join among them (a NULL text: left
 * out, never the element's own text, which holds the deleted rule) and
 * yonder's own. A rebuild that completes never shows the deleted rule; the
 * next rebuild with memory shows the rest. A parse the cut left short is
 * the exception the adopted case names (DEBTS.md). */
static void sheet_rules_no_memory(void) {
    unsigned completed=0, left_out=0, short_parses=0;
    for(size_t cut=1;;cut++) {
        probe_page("<!doctype html><style>body{margin:0}p{display:block;width:10px}</style>"
            "<style id=s>#out{width:44px} #out{width:55px}</style><p id=out>o</p><p id=t>t</p><script>"
            "var S=document.getElementById('s').sheet;S.insertRule('#out{color:red}',2);"
            "setTimeout(function(){S.deleteRule(1);document.body.setAttribute('data-deleted','yes')},0);"
            "</script>",true);
        check(script_turn() && rules_w("out")==55,"sheet rules (no memory): the second rule styles");
        cut_arm(&engine_cut, attempts+cut);
        bool rendered=script_turn();
        bool reached=cut_end(&engine_cut);
        int32_t width=rules_w("out");
        bool cut_short=false;
        for(int32_t e=0;e<g.page.nsheets;e++)
            if(g.page.sheets[e]->inline_style && g.page.sheets[e]->source!=NULL &&
               g.page.sheets[e]->source->parsed.incomplete) cut_short=true;
        if(rendered && attr_is(g.page.way.doc->body,"data-deleted","yes")) {
            completed++;
            if(width==10) left_out++;
            check(width!=55,"sheet rules (no memory): a rebuild after the delete never shows the deleted rule");
        }
        check(os64_html_set_attr(g.page.way.doc,probe_id("t"),"class","next",4)==OS64_HTML_OK,
              "sheet rules (no memory): the next change");
        for(int i=0;i<3 && page_rebuild_owed(&g.page);i++) (void)script_rebuild();
        if(cut_short) short_parses++;
        else if(attr_is(g.page.way.doc->body,"data-deleted","yes"))
            check(rules_w("out")==44,"sheet rules (no memory): the next rebuild with memory shows the rest");
        probe_drop();
        if(!reached) break;
    }
    check(left_out>0 && completed>0,"sheet rules (no memory): some refusal leaves the sheet out of a completed rebuild");
    printf("Yonder sheet rules cuts: left out %u of %u completed, %u parses cut short\n",
           left_out,completed,short_parses);
}

/* Row 12: what parser-inserted scripts change after the stream took a
 * `style` is on the arriving page's first tree: a rule inserted; a rule
 * changed twice, the second time after the stream took the sheet already
 * changed (the pair, not only whether it changed); and the element's text
 * set (the children against a source read from them, which arrived with the
 * old text before sheets_stale). */
static void sheet_rules_stream(void) {
    loop_page("<style id=s>div{width:10px}</style><div id=a>a</div>"
              "<script>document.getElementById('s').sheet.insertRule('#a{width:30px}',1)</script><p>tail</p>");
    check(loop_settle() && g.page.tree!=NULL && rules_w("a")==30,
          "sheet rules (stream): a rule a parser script inserted is on the first tree");
    loop_drop();
    loop_page("<div id=a>a</div><script>var s=document.createElement('style');s.textContent='div{width:10px}';"
              "document.head.appendChild(s);s.sheet.insertRule('#a{width:20px}',1)</script><p>mid</p>"
              "<script>document.styleSheets[0].cssRules[1].style.width='50px'</script><p>tail</p>");
    check(loop_settle() && g.page.tree!=NULL && rules_w("a")==50,
          "sheet rules (stream): a sheet changed again after the stream took it changed is on the first tree");
    loop_drop();
    loop_page("<style id=s>div{width:10px}</style><div id=a>a</div>"
              "<script>document.getElementById('s').textContent='div{width:40px}'</script><p>tail</p>");
    check(loop_settle() && g.page.tree!=NULL && rules_w("a")==40,
          "sheet rules (stream): a style's text a parser script set is on the first tree");
    loop_drop();
}

/* Row 15: a made document's sheet (a sanitizer's rule steps) touches
 * nothing (libdom, sheet_touch), so the page's version does not move and
 * the page is neither rebuilt nor given a new sheet table. Its TREE steps
 * still move the page's version, since a made document's nodes live in the
 * page's document object: today's answer, asserted so the day it changes
 * the case says so (DEBTS.md, "A made document's tree changes move the
 * page's version"). */
static void sheet_rules_made_document(void) {
    loop_page("<style id=s>div{width:10px}</style><div id=a>a</div><p id=m>-</p>");
    check(load_settle() && rules_w("a")==10,"sheet rules (made document): the page");
    static const char *const kTree[]={
        "window.d=document.implementation.createHTMLDocument('');window.st=d.createElement('style')",
        "d.head.appendChild(st)",
    };
    for (size_t i=0;i<sizeof(kTree)/sizeof(kTree[0]);i++) {
        uint64_t version=os64_html_version(g.page.way.doc), layouts=s_root_layouts, serial=g.page.serial;
        check(rules_js(kTree[i]) && os64_html_version(g.page.way.doc)!=version && s_root_layouts>layouts &&
              g.page.serial!=serial,
              "sheet rules (made document): a made document's tree step moves the page's version and rebuilds (DEBTS.md)");
    }
    static const char *const kRules[]={
        "window.S2=st.sheet;S2.insertRule('a { color: red',0)",
        "S2.cssRules[0].style.color='blue'",
        "S2.cssRules[0].selectorText='b'",
        "S2.deleteRule(0);window.done=S2.cssRules.length===0&&S2.ownerNode===st",
    };
    for (size_t i=0;i<sizeof(kRules)/sizeof(kRules[0]);i++) {
        uint64_t version=os64_html_version(g.page.way.doc), rendered=g.page.rendered_version,
                 layouts=s_root_layouts, serial=g.page.serial;
        check(rules_js(kRules[i]) && os64_html_version(g.page.way.doc)==version &&
              g.page.rendered_version==rendered && s_root_layouts==layouts && g.page.serial==serial,
              "sheet rules (made document): a made document's rule step moves no version and makes no table");
    }
    check(rules_js("document.getElementById('m').textContent=String(window.done)") && load_settle() && probe_text_is("m","true") &&
          rules_w("a")==10,
          "sheet rules (made document): the rule steps ran, and the page's own style stands");
    loop_drop();
}

/* Row 16: a shadow root's `style` changed restyles its tree, and the
 * document's own `style` stays as it was. */
static void sheet_rules_shadow(void) {
    bool had=s_shadow_dom;
    s_shadow_dom=true;
    loop_page("<style id=s>div{width:10px}</style><x-h id=h></x-h><div id=a>a</div><script>"
              "var r=document.getElementById('h').attachShadow({mode:'open'});"
              "r.innerHTML='<style>:host{display:block;width:12px}</style><p>in</p>'</script>");
    check(load_settle() && rules_w("h")==12 && rules_w("a")==10,"sheet rules (shadow): the root's style styles its host");
    check(rules_js("var r=document.getElementById('h').shadowRoot;"
                   "r.querySelector('style').sheet.insertRule(':host{width:70px}',1);"
                   "r.querySelector('style').sheet.insertRule('div{width:71px}',2)") && load_settle() &&
          rules_w("h")==70 && rules_w("a")==10,
          "sheet rules (shadow): a rule inserted in a shadow root's style styles its tree, not the document");
    loop_drop();
    s_shadow_dom=had;
}

/* Rows 13 and 14: a frame's `style` its own parser-inserted script changed
 * before the frame was first gathered is on its first tree; changed by the
 * parent through contentDocument, the frame follows and the parent's own
 * version does not move. Frames off: no frame, and the root follows as
 * ever. */
static void sheet_rules_frames(void) {
    const char *html_type="Content-Type: text/html\r\n";
    fake_answer(NULL,"https://fixture.test/f.html",200,html_type,
                "<style>#x{height:10px;margin:0}</style><p id=x>x</p>"
                "<script>document.styleSheets[0].insertRule('#x{height:40px}',1)</script>");
    frames_load_page("<style id=s>div{width:10px}</style><div id=a>a</div>"
                     "<iframe id=a2 src=f.html style='width:300px;height:150px;border:0'></iframe>",
                     "https://fixture.test/page",true);
    if (!s_frames_switch) {
        frames_scripts_settle();
        check(g.page.first_child==NULL && rules_js(RULES_S "S.insertRule('#a{width:20px}',1)") && rules_w("a")==20,
              "sheet rules (frames off): no frame, and the root's style follows its rules");
        frames_load_drop();
        return;
    }
    frames_scripts_settle();
    (void)frames_load_settle(NULL);
    frames_resources();
    (void)frames_lay_all();
    Page *c=frames_of(&g.page,"a2");
    const flow_box_t *x=frames_box_in(c,"x");
    check(c!=NULL && x!=NULL && x->rect.h==(int32_t)zoomed_px(40,g.page.laid_zoom),
          "sheet rules (frames): a rule the frame's own script inserted is on its first tree");
    uint64_t version=os64_html_version(g.page.way.doc);
    const SheetParse *root_parse=rules_parse("s");
    check(frames_js("document.getElementById('a2').contentDocument.styleSheets[0].cssRules[1].style.height='25px'"),
          "sheet rules (frames): the parent edits the frame's rule");
    s_frames_owed=true;
    frames_resources();
    (void)frames_lay_all();
    x=frames_box_in(c,"x");
    check(x!=NULL && x->rect.h==(int32_t)zoomed_px(25,g.page.laid_zoom) &&
          os64_html_version(g.page.way.doc)==version && rules_parse("s")==root_parse,
          "sheet rules (frames): the frame follows, and the parent's version and sheets are as they were");
    frames_load_drop();
}

/* Row 13, the frame's parser having taken the `style` first: its parse
 * waits for a script, the gathering made mid-parse reads the element's
 * text, and the script then inserts a rule. The frame's first gathering
 * finds the entry stale and reads it again from the sheet's rules. */
static void sheet_rules_frame_parse_took(void) {
    if (!s_frames_switch) return;
    const char *html_type="Content-Type: text/html\r\n";
    fake_answer(NULL,"https://fixture.test/f.html",200,html_type,
                "<style>#x{height:10px;margin:0}</style><p id=x>x</p><script src=g.js></script><p id=y>y</p>");
    frames_load_page("<div id=a>a</div><iframe id=a2 src=f.html style='width:300px;height:150px;border:0'></iframe>",
                     "https://fixture.test/page",true);
    frames_scripts_settle();
    Page *c=frames_of(&g.page,"a2");
    s_frames_owed=true;
    frames_resources();
    check(c!=NULL && c->load!=NULL && c->load->parser!=NULL && c->frame_gathered_at==0 && c->nsheets==1 &&
          c->sheets[0]->inline_style && c->sheets[0]->rules_key==0,
          "sheet rules (frame parse took): mid-parse, the frame's table reads the style's text");
    check(script_land("/g.js","document.styleSheets[0].insertRule('#x{height:40px}',1)"),
          "sheet rules (frame parse took): the script lands");
    frames_scripts_settle();
    (void)frames_load_settle(NULL);
    s_frames_owed=true;
    frames_resources();
    (void)frames_lay_all();
    c=frames_of(&g.page,"a2");
    const flow_box_t *x=frames_box_in(c,"x");
    check(c!=NULL && c->frame_gathered_at!=0 && c->nsheets==1 && c->sheets[0]->rules_key!=0 && x!=NULL &&
          x->rect.h==(int32_t)zoomed_px(40,g.page.laid_zoom),
          "sheet rules (frame parse took): the first gathering reads the stale entry from its rules");
    frames_load_drop();
}

static void sheet_rules_cases(void) {
    sheet_rules_follow();
    sheet_rules_two_sheets();
    sheet_rules_unchanged();
    sheet_rules_load();
    sheet_rules_refused();
    sheet_rules_imports();
    sheet_rules_unparsable();
    sheet_rules_no_memory();
    sheet_rules_stream();
    sheet_rules_made_document();
    sheet_rules_shadow();
    sheet_rules_frames();
    sheet_rules_frame_parse_took();
}
