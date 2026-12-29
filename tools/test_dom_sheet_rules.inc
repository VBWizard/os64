/* A STYLE SHEET'S RULES (libdom/rules.c; SHEET_RULES.md § 5): cssRules,
 * insertRule, deleteRule, CSSRuleList, CSSRule and its kinds, a rule's
 * style, a sheet's life, and the host's text. The expected texts are the
 * Firefox capture's (the kit's frames/captures/sheet-rules/RESULT.md)
 * where libgarb's writer agrees, and the writer's where it keeps a value
 * as written (DEBTS.md), the capture's beside it in a comment. */

#include <garb/garb.h>

/* THE STANDING INVARIANT: what the host is handed for a changed sheet
 * parses to exactly as many rules as the sheet's cssRules lists, so no
 * rule's text closes its block or opens another. hostRules(id) answers the
 * rule count of the joined text os64_dom_sheet_text gives for the element
 * with that id, or -1 when it gives no text to count (the sheet unchanged,
 * or Changed with a join that could not be made); hostAdopted(i) answers
 * it for the document's i-th adopted sheet. The
 * script's agree(el, S) asks after every mutation in the family. */
static DomFixture *s_rules_fixture;

static int32_t rules_in(const char *text, size_t len)
{
    garb_parsed_t parsed;
    if (garb_parse_sheet_text(text, len, &parsed) != GARB_OK) return -2;
    int32_t rules = 0;
    for (int32_t i = 0; i < parsed.nitems; i++) rules += parsed.items[i].kind == GARB_ITEM_RULE;
    garb_free(&parsed);
    return rules;
}

static JSValue rules_host_count(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv, int magic)
{
    (void)self;
    DomFixture *f = s_rules_fixture;
    if (f == NULL || argc < 1) return JS_NewInt32(ctx, -1);
    os64_dom_adopted_sheet_t out;
    if (magic == 1) {
        uint32_t index;
        if (JS_ToUint32(ctx, &index, argv[0]) < 0) return JS_EXCEPTION;
        os64_dom_adopted_sheet_t sheets[8];
        size_t n = os64_dom_adopted(f->binding, f->document->document, sheets, 8);
        return JS_NewInt32(ctx, index < n && sheets[index].text != NULL ? rules_in(sheets[index].text, sheets[index].length)
                                                                        : -1);
    }
    const char *id = JS_ToCString(ctx, argv[0]);
    if (id == NULL) return JS_EXCEPTION;
    const os64_html_node_t *node = native_id(f->document->document, id);
    JS_FreeCString(ctx, id);
    if (node == NULL || !os64_dom_sheet_text(f->binding, node, &out) || out.text == NULL) return JS_NewInt32(ctx, -1);
    return JS_NewInt32(ctx, rules_in(out.text, out.length));
}

static void rules_host_install(DomFixture *f)
{
    os64_js_outcome_t out;
    JSContext *ctx = os64_js_context(f->runtime, OS64_JS_ABI_ID, &out);
    JSValue global = ctx != NULL ? JS_GetGlobalObject(ctx) : JS_UNDEFINED;
    check(ctx != NULL &&
          JS_SetPropertyStr(ctx, global, "hostRules",
                            JS_NewCFunctionMagic(ctx, rules_host_count, "hostRules", 1, JS_CFUNC_generic_magic, 0)) >= 0 &&
          JS_SetPropertyStr(ctx, global, "hostAdopted",
                            JS_NewCFunctionMagic(ctx, rules_host_count, "hostAdopted", 1, JS_CFUNC_generic_magic, 1)) >= 0,
          "sheet rules: the host's rule count installed");
    if (ctx != NULL) JS_FreeValue(ctx, global);
    s_rules_fixture = f;
}

#define RULES_ASSERT "function assert(x,m){if(!x)throw Error(m||'assertion');}" \
    "function throwsName(f,n){try{f()}catch(e){return e.name===n||(n==='TypeError'&&e instanceof TypeError)}return false;}" \
    "function agree(el,S,w){if(typeof hostRules!=='function'||!S||S.ownerNode!==el)return;" \
    "if(!el.id)el.id='sr-'+(globalThis.srIds=(globalThis.srIds||0)+1);var n=hostRules(el.id);" \
    "assert(n<0||n===S.cssRules.length,(w||'')+': the host reads '+n+' rules of '+S.cssRules.length);}" \
    "function sheet(text,doc){doc=doc||document;var s=doc.createElement('style');if(text)s.textContent=text;" \
    "doc.head.appendChild(s);return s;}"

/* Each form insertRule takes, read back as its text and selector. */
static void dom_sheet_rules_form_cases(DomFixture *f)
{
    dom_script(f, RULES_ASSERT
        "function one(t){var s=sheet();var S=s.sheet;var i=S.insertRule(t,0);var r=S.cssRules[0];"
        "assert(i===0&&S.cssRules.length===1&&r instanceof CSSStyleRule&&r instanceof CSSRule&&r.type===1&&"
        "Object.getPrototypeOf(r)===CSSStyleRule.prototype,'a style rule: '+t);agree(s,S,t);s.remove();return r;}"
        "function form(t,css,sel){var r=one(t);assert(r.cssText===css,t+' reads '+r.cssText);"
        "if(sel!==undefined)assert(r.selectorText===sel,t+' selects '+r.selectorText);}"
        "form('a{color:red}','a { color: red; }','a');"
        /* Firefox: margin: 0px. */
        "form('  a  ,  b  >  c  {  color : red  ;  margin : 0  }  ','a, b > c { color: red; margin: 0; }','a, b > c');"
        "form('a{}','a { }','a');"
        "form('a{color:red','a { color: red; }');"
        "form('a{content:\"abc','a { content: \"abc\"; }');"
        /* Firefox: calc(3px). */
        "form('a{width:calc(1px + 2px','a { width: calc(1px + 2px); }');"
        "form('a{color:red!important}','a { color: red !important; }');"
        /* Firefox: color: red. */
        "form('A:HOVER{COLOR:RED}','A:hover { color: RED; }','A:hover');"
        "form('a{colour:red;color:blue}','a { color: blue; }');"
        "form('a{color:notacolor;margin:1px}','a { margin: 1px; }');"
        "form('a{--x:  1 2  ;color:var(--x)}','a { --x: 1 2; color: var(--x); }');"
        "form('a{color:red;color:blue}','a { color: blue; }');"
        /* Firefox: margin: 1px 2px. */
        "form('a{margin:1px 2px 1px 2px}','a { margin: 1px 2px 1px 2px; }');"
        /* Firefox: rgb(255, 0, 0). */
        "form('a{color:#F00}','a { color: #F00; }');"
        "form('.a\\\\:b{color:red}','.a\\\\:b { color: red; }','.a\\\\:b');"
        "form('#\\\\31 23{color:red}','#\\\\31 23 { color: red; }','#\\\\31 23');"
        "form('a[href=x]{color:red}','a[href=\"x\"] { color: red; }');"
        "form(\"a[href='x y']{color:red}\",'a[href=\"x y\"] { color: red; }');"
        "form('a::before{content:\"x\"}','a::before { content: \"x\"; }');"
        "form('a{background:url(  x.png  )}','a { background: url(\"x.png\"); }');"
        "form('a{content:\"</style>\"}','a { content: \"</style>\"; }');"
        /* Firefox keeps the nested rule: the cascade does not read it. */
        "form('a{color:red; b{color:blue}}','a { color: red; }','a');"
        "form('a+b~c d{color:red}','a + b ~ c d { color: red; }');"
        "form('li:nth-child( 2n + 1 ){color:red}','li:nth-child(2n+1) { color: red; }');"
        "form('a:not( .b , .c ){color:red}','a:not(.b, .c) { color: red; }');"
        /* Firefox: 1.5, 10px, 0.5. */
        "form('a{line-height:1.50;width:+10px;opacity:.5}','a { line-height: 1.50; width: +10px; opacity: .5; }');"
        "form(\"a{content:'it\\\\'s'}\",'a { content: \"it\\'s\"; }');"
        "form('a{;;color:red;;}','a { color: red; }');"
        "form('a{} /* c */','a { }');form('/* c */ a{}','a { }');"
        /* The index: none and undefined are 0; the length appends. */
        "var s=sheet('x{}'),S=s.sheet;assert(S.insertRule('b{}')===0&&S.cssRules[0].selectorText==='b','no index is 0');"
        "assert(S.insertRule('c{}',undefined)===0&&S.cssRules[0].selectorText==='c','undefined is 0');"
        "assert(S.insertRule('d{}',S.cssRules.length)===3&&S.cssRules[3].selectorText==='d','the length appends');"
        "assert(S.insertRule('e{}','1')===1&&S.cssRules[1].selectorText==='e','an index converts');"
        "agree(s,S,'the index');s.remove();"
        /* A `}` a sheet's own parse keeps in a top-level prelude stays as it
         * stood, where it closes nothing. */
        "var p=sheet(),P=p.sheet;assert(P.insertRule('@media x } {a{}}',0)===0&&P.cssRules.length===1,'a } in a prelude');"
        "agree(p,P,'a } in a prelude');p.remove();",
        "sheet-rules-forms");
}

/* What insertRule refuses, and that a refusal changes nothing. */
static void dom_sheet_rules_refusal_cases(DomFixture *f)
{
    dom_script(f, RULES_ASSERT
        "var s=sheet('x{}'),S=s.sheet;S.cssRules;globalThis.refusedSheet=s;"
        "function refused(t,n,i){var before=S.cssRules.length;"
        "assert(throwsName(function(){S.insertRule(t,i===undefined?0:i)},n),JSON.stringify(t)+' is not '+n);"
        "assert(S.cssRules.length===before,JSON.stringify(t)+' changed the sheet');agree(s,S,t);}"
        "['a{} b{}','','   ','a>>>{color:red}','a','{color:red}','a{} x','a/*c*/b{color:red}',"
        "'a{color:red} } b{color:blue','}','@nothing here{a{}}','@namespace x url(y)','@page{margin:0}',"
        "'@container (min-width:1px){a{}}','@property --x{syntax:\"*\";inherits:false}']"
        ".forEach(function(t){refused(t,'SyntaxError')});"
        "refused('@charset \"utf-8\";','HierarchyRequestError');"
        "refused('@import url(x.css);','HierarchyRequestError',1);"
        "refused('a{}','IndexSizeError',2);refused('a{}','IndexSizeError',-1);"
        "assert(throwsName(function(){S.insertRule()},'TypeError'),'no arguments');"
        "assert(throwsName(function(){S.deleteRule()},'TypeError'),'deleteRule: no arguments');"
        "assert(throwsName(function(){S.deleteRule(1)},'IndexSizeError'),'deleteRule: past the end');"
        /* The order @import keeps: first, after @layer statements only. */
        "var t=sheet('@import url(a.css);'),T=t.sheet;"
        "assert(T.cssRules.length===1&&T.cssRules[0] instanceof CSSImportRule,'an import counts');"
        "assert(throwsName(function(){T.insertRule('a{}',0)},'HierarchyRequestError'),'a style rule before an import');"
        /* A rule no sheet reads is a SyntaxError wherever it would go. */
        "assert(throwsName(function(){T.insertRule('a>>>{}',0)},'SyntaxError'),'a rule no sheet reads, before an import');"
        "assert(T.insertRule('@layer l;',0)===0,'a layer statement before an import');"
        "assert(T.insertRule('@import url(b.css);',1)===1&&T.insertRule('@import url(c.css);',3)===3,"
        "'an import among the leading imports and layer statements');"
        "assert(throwsName(function(){T.insertRule('@layer m{a{}}',0)},'HierarchyRequestError'),'a layer block before an import');"
        "assert(T.insertRule('a{}',4)===4&&throwsName(function(){T.insertRule('@import url(d.css);',5)},"
        "'HierarchyRequestError'),'an import after a style rule');agree(t,T,'the imports');"
        /* An import the cascade does not count is not listed. */
        "var u=sheet('a{} @import url(x.css); b{}');assert(u.sheet.cssRules.length===2,'a late import is not a rule');"
        "var v=sheet('@charset \"utf-8\"; a{}');assert(v.sheet.cssRules.length===1,'@charset is not a rule');"
        "t.remove();u.remove();v.remove();",
        "sheet-rules-refusals");
    /* A refused insert moves no version and makes nothing for the host. */
    const os64_html_node_t *node = f->document->head->last_child;
    uint64_t version = os64_html_version(f->document);
    dom_script(f, RULES_ASSERT
        "var S=refusedSheet.sheet;['a{} b{}','@charset \"x\";'].forEach(function(t){try{S.insertRule(t,0)}catch(e){}});"
        "try{S.insertRule('a{}',9)}catch(e){}",
        "sheet-rules-refusals-quiet");
    os64_dom_adopted_sheet_t out;
    check(os64_html_version(f->document) == version && node != NULL && !os64_dom_sheet_text(f->binding, node, &out),
          "sheet rules: a refused insert moves no version and changes nothing the host reads");
    dom_script(f, "refusedSheet.remove();delete globalThis.refusedSheet;", "sheet-rules-refusals-done");
}

/* The at-rules the cascade reads, each its own interface. */
static void dom_sheet_rules_at_rule_cases(DomFixture *f)
{
    dom_script(f, RULES_ASSERT
        "var s=sheet(),S=s.sheet;"
        "function at(t,C,type,css){var i=S.insertRule(t,S.cssRules.length);var r=S.cssRules[i];"
        "assert(r instanceof C&&r instanceof CSSRule&&Object.getPrototypeOf(r)===C.prototype&&"
        "Object.getPrototypeOf(C.prototype)===CSSRule.prototype&&r.type===type,t+' is '+C.name);"
        "assert(r.cssText===css,t+' reads '+JSON.stringify(r.cssText));"
        "assert(!('selectorText' in r)&&!('style' in r),t+' has no style rule members');agree(s,S,t);}"
        "at('@import url(x.css);',CSSImportRule,3,'@import url(\"x.css\");');"
        "at('@layer a, b;',CSSLayerStatementRule,0,'@layer a, b;');"
        "at('@media print{a{color:red}}',CSSMediaRule,4,'@media print {\\n  a { color: red; }\\n}');"
        /* A prelude as written, as a value is. */
        "at('@supports (display:grid){a{}}',CSSSupportsRule,12,'@supports (display:grid) {\\n  a { }\\n}');"
        "at('@layer x{a{}}',CSSLayerBlockRule,0,'@layer x {\\n  a { }\\n}');"
        "at('@font-face{font-family:x;src:url(x.woff)}',CSSFontFaceRule,5,"
        "'@font-face { font-family: x; src: url(\"x.woff\"); }');"
        /* libgarb writes a keyframe's selector as a percentage, as Firefox
         * reads it, and keyframes unindented. */
        "at('@keyframes k{from{opacity:0}}',CSSKeyframesRule,7,'@keyframes k {\\n0% { opacity: 0; }\\n}');"
        "s.remove();",
        "sheet-rules-at-rules");
}

/* The interfaces and constants, and the names with the switch off. */
static void dom_sheet_rules_interface_cases(DomFixture *f)
{
    dom_script(f, RULES_ASSERT
        "var K={STYLE_RULE:1,CHARSET_RULE:2,IMPORT_RULE:3,MEDIA_RULE:4,FONT_FACE_RULE:5,PAGE_RULE:6,"
        "KEYFRAMES_RULE:7,KEYFRAME_RULE:8,NAMESPACE_RULE:10,SUPPORTS_RULE:12};"
        "for(var k in K)assert(CSSRule[k]===K[k]&&CSSRule.prototype[k]===K[k],'the constant '+k);"
        "['CSSRule','CSSRuleList','CSSStyleRule','CSSImportRule','CSSMediaRule','CSSFontFaceRule',"
        "'CSSKeyframesRule','CSSSupportsRule','CSSLayerBlockRule','CSSLayerStatementRule'].forEach(function(n){"
        "assert(typeof window[n]==='function'&&throwsName(function(){new window[n]()},'TypeError'),n+' is an interface')});"
        "assert(typeof CSSGroupingRule==='undefined'&&typeof CSSConditionRule==='undefined','no grouping interfaces');"
        "assert(Object.getPrototypeOf(CSSStyleRule.prototype)===CSSRule.prototype,'CSSStyleRule over CSSRule');"
        "var bad=false;try{Object.getOwnPropertyDescriptor(CSSRule.prototype,'cssText').get.call({})}"
        "catch(e){bad=e instanceof TypeError}assert(bad,'the brand is checked');"
        "bad=false;try{Object.getOwnPropertyDescriptor(CSSStyleSheet.prototype,'cssRules').get.call({})}"
        "catch(e){bad=e instanceof TypeError}assert(bad,'the sheet\\'s brand is checked');",
        "sheet-rules-interfaces");
}

static void dom_sheet_rules_off_cases(void)
{
    os64_dom_options_t options = os64_dom_default_options();
    options.modern = false;
    DomFixture off = fixture_new(&options);
    if (!fixture_ready(&off)) return;
    dom_script(&off, RULES_ASSERT
        "assert(typeof CSSRule==='undefined'&&typeof CSSRuleList==='undefined'&&typeof CSSStyleRule==='undefined',"
        "'no rule names with the switch off');",
        "sheet-rules-off");
    fixture_free(&off);
}

/* Identity, liveness, and what cannot be written. */
static void dom_sheet_rules_identity_cases(DomFixture *f)
{
    dom_script(f, RULES_ASSERT
        "var s=sheet('a{} b{}'),S=s.sheet,L=S.cssRules;"
        "assert(L instanceof CSSRuleList&&L===S.cssRules&&S.rules===L,'one list, `rules` its old name');"
        "assert(L.length===2&&L[0]===L[0]&&L.item(0)===L[0]&&L.item(9)===null&&L[9]===undefined,'its items');"
        "assert(L[0].parentStyleSheet===S&&L[0].parentRule===null,'a rule\\'s parents');"
        "var st=L[0].style;assert(st===L[0].style&&st.parentRule===L[0]&&st instanceof CSSStyleDeclaration,'a rule\\'s style');"
        "assert(Object.keys(L).join()==='0,1','its keys');var seen=[];for(var r of L)seen.push(r);"
        "assert(seen.length===2&&seen[1]===L[1],'iterable');"
        "L[0]=5;L[5]=5;assert(L[0] instanceof CSSStyleRule&&L[5]===undefined&&L.length===2,'indices cannot be written');"
        "S.insertRule('c{}',2);assert(L.length===3&&L[2].selectorText==='c','live');agree(s,S,'live');"
        "var r=L[0];r.type=9;r.parentStyleSheet=null;r.cssText='z{}';"
        "assert(r.type===1&&r.parentStyleSheet===S&&r.cssText==='a { }','type, parentStyleSheet and cssText do not change');"
        "s.remove();",
        "sheet-rules-identity");
}

/* Writing a rule through its style and its selector. */
static void dom_sheet_rules_writing_cases(DomFixture *f)
{
    dom_script(f, RULES_ASSERT
        "var s=sheet('a{}'),S=s.sheet,r=S.cssRules[0];"
        "r.style.color='red';r.style.setProperty('margin-top','1px','important');r.style.setProperty('bogus','1');"
        "assert(r.cssText==='a { color: red; margin-top: 1px !important; }',r.cssText);"
        "assert(r.style.cssText==='color: red; margin-top: 1px !important;',r.style.cssText);"
        "assert(r.style.color==='red'&&r.style.getPropertyPriority('margin-top')==='important'&&r.style.length===2,"
        "'the style reads its rule');"
        /* Firefox: margin: 0px. */
        "agree(s,S,'set');"
        "r.style.cssText='margin:0;bogus:1';assert(r.cssText==='a { margin: 0; }',r.cssText);agree(s,S,'cssText');"
        "r.style.removeProperty('margin');assert(r.cssText==='a { }',r.cssText);agree(s,S,'removeProperty');"
        /* The style split, as an inline style's (test_dom_view.inc). */
        "r.style.cssText='margin:1px 2px !important;color:red';assert(r.style.marginLeft==='2px','read inside');"
        "r.style.marginTop='5px';"
        "assert(r.style.marginRight==='2px'&&r.style.getPropertyPriority('margin-right')==='important'&&r.style.length===5,r.cssText);"
        "assert(r.style.removeProperty('margin-left')==='2px'&&r.style.length===4,r.cssText);agree(s,S,'split');"
        "r.style.cssText='';"
        "r.style='color:blue';assert(r.cssText==='a { color: blue; }','style is PutForwards: '+r.cssText);"
        "r.selectorText='b  >  c';assert(r.cssText==='b > c { color: blue; }'&&r.selectorText==='b > c',r.cssText);"
        "agree(s,S,'selectorText');"
        "r.selectorText='>>>';r.selectorText='';assert(r.selectorText==='b > c','a bad selector changes nothing');"
        /* What no sheet's parse puts in a prelude is no selector list: a
         * block, a `}`, an at-keyword first, a `;`. */
        "['x{y}','x{}','x}','x } y','}','@media x','@font-face','x;y',';'].forEach(function(t){r.selectorText=t;"
        "assert(r.selectorText==='b > c'&&S.cssRules.length===1,JSON.stringify(t)+' is no selector');agree(s,S,t);});"
        "r.style.cssText='color:red}z{color:blue';"
        "assert(S.cssRules.length===1&&r.selectorText==='b > c','a brace in the declarations closes nothing');"
        "agree(s,S,'a brace');"
        /* A `}` outside every block of a declaration's value is no sheet's
         * parse: the writer leaves the declaration out, held or not, so the
         * rule's text closes once (cascade.h, garb_rule_write). */
        "function closes(set,css){var n=S.cssRules.length;r.style.cssText='margin:1px';set();"
        "assert(S.cssRules.length===n,'a } made a rule');"
        "assert(r.cssText.indexOf('}')===r.cssText.length-1,'a } before the last: '+r.cssText);"
        "assert(css===undefined||r.cssText===css,r.cssText);agree(s,S,r.cssText);"
        "assert(hostRules(s.id)===1,'the host reads the changed sheet');}"
        "closes(function(){r.style.cssText='color: var(--a) } b { color: red }'},'b > c { }');"
        "closes(function(){r.style.setProperty('color','var(--a) } b { color: red }')},'b > c { margin: 1px; }');"
        "closes(function(){r.style.setProperty('--x','1 } b { color: red }')});"
        "closes(function(){r.style.cssText='--x: var(--y) } b { color: red }; margin: 2px'});"
        "closes(function(){r.style.cssText='color: red } b { color: blue }'});"
        /* A `)` or `]` closes nothing a `{` opened, and stands; a `}` inside
         * a function or a block of the value is inside it. */
        "closes(function(){r.style.cssText='color: var(--a) )'},'b > c { color: var(--a) ); }');"
        "closes(function(){r.style.cssText='color: var(--a) ]'},'b > c { color: var(--a) ]; }');"
        "r.style.cssText='color: var(--a, })';assert(r.cssText==='b > c { color: var(--a, }); }',r.cssText);"
        "agree(s,S,'a } inside a function');"
        /* A bad string and a bad URL at the end of a hand-made list: written
         * as tokens that end where a sheet's would, inside the declaration. */
        "r.style.cssText='color: var(--a) \"x\\n';assert(S.cssRules.length===1,'a bad string');agree(s,S,'a bad string');"
        "r.style.cssText='color: var(--a) url(a b';assert(S.cssRules.length===1,'a bad URL');agree(s,S,'a bad URL');"
        "r.style.cssText='color: var(--a) \"x';assert(S.cssRules.length===1,'an open string');agree(s,S,'an open string');"
        "r.style.cssText='color: var(--a) \\\\';assert(S.cssRules.length===1,'a lone backslash');"
        "agree(s,S,'a lone backslash');"
        "r.style.cssText='color: var(--a) /* c';assert(S.cssRules.length===1,'an open comment');"
        "agree(s,S,'an open comment');"
        "s.remove();",
        "sheet-rules-writing");
}

/* deleteRule, and a rule taken out. */
static void dom_sheet_rules_delete_cases(DomFixture *f)
{
    dom_script(f, RULES_ASSERT
        "var s=sheet('a{} b{}'),S=s.sheet,L=S.cssRules,b=L[1];"
        "assert(S.deleteRule(1)===undefined&&L.length===1,'deleteRule');agree(s,S,'deleteRule');"
        "assert(b.cssText==='b { }'&&b.parentStyleSheet===null,'the rule out keeps its text and has no sheet');"
        "assert(throwsName(function(){S.deleteRule(1)},'IndexSizeError'),'past the end');"
        "b.style.color='red';assert(b.cssText==='b { color: red; }'&&L.length===1&&L[0].cssText==='a { }',"
        "'a rule out is edited and changes no sheet');agree(s,S,'a rule out');"
        "S.deleteRule(0);assert(L.length===0,'empty');agree(s,S,'empty');s.remove();",
        "sheet-rules-delete");
}

/* The engine's count on the object the global `name` holds, less the
 * reading's own; -1 when it holds no object. */
static int rules_object_count(DomFixture *f, const char *name)
{
    os64_js_outcome_t out;
    JSContext *ctx = os64_js_context(f->runtime, OS64_JS_ABI_ID, &out);
    if (ctx == NULL) return -1;
    JSValue global = JS_GetGlobalObject(ctx);
    JSValue value = JS_GetPropertyStr(ctx, global, name);
    int count = JS_IsObject(value) ? __js_rc(JS_VALUE_GET_PTR(value))->ref_count - 1 : -1;
    JS_FreeValue(ctx, value);
    JS_FreeValue(ctx, global);
    return count;
}

/* A listed rule's wrapper holds one count on its sheet, and a rule taken
 * out gives it back (rules.c, rule_unlist); a rule never wrapped held
 * none. Read off the sheet object's count: the binding's registry holds
 * a count of its own on a sheet, so whether a collection takes the sheet
 * cannot show the hold. */
static void dom_sheet_rules_holder_cases(DomFixture *f)
{
    dom_script(f, RULES_ASSERT "var s=sheet('a{} b{} c{}');globalThis.held=s.sheet;held.cssRules[1];",
               "sheet-rules-holder-setup");
    int listed = rules_object_count(f, "held");
    dom_script(f, "held.deleteRule(2);", "sheet-rules-holder-unwrapped");
    int unwrapped = rules_object_count(f, "held");
    dom_script(f, "held.deleteRule(1);", "sheet-rules-holder-wrapped");
    int wrapped = rules_object_count(f, "held");
    char got[96];
    snprintf(got, sizeof(got), "sheet rules: a deleted rule's hold on its sheet (counts %d, %d, %d)", listed,
             unwrapped, wrapped);
    check(listed > 0 && unwrapped == listed && wrapped == listed - 1, got);
    dom_script(f, "held.ownerNode.remove();delete globalThis.held;", "sheet-rules-holder-done");
}

/* A sheet's life: each cause makes the element's sheet again (b.html). */
static void dom_sheet_rules_life_cases(DomFixture *f)
{
    dom_script(f, RULES_ASSERT
        "function life(name,change,gone){var s=sheet('p{}'),S=s.sheet;S.insertRule('i{}',1);agree(s,S,name);"
        "change(s);var T=s.sheet;agree(s,T,name+', made again');"
        "assert(T!==S&&S.ownerNode===null,name+': a new object, and the old has no owner');"
        "if(gone)assert(T===null,name+': no sheet');"
        "else assert(T.ownerNode===s&&T.cssRules.length===1&&T.cssRules[0].selectorText==='p',name+': the element\\'s text');"
        "assert(S.cssRules.length===2&&S.cssRules[1].selectorText==='i',name+': the old keeps its rules');"
        "assert(S.insertRule('q{}',0)===0&&S.cssRules.length===3,name+': the old takes insertRule');"
        "s.remove();}"
        "life('text set',function(s){s.textContent='p{}'});"
        "life('a text child',function(s){s.appendChild(document.createTextNode(''))});"
        "life('a comment child',function(s){s.appendChild(document.createComment('c'))});"
        "life('data',function(s){s.firstChild.data='p{}'});"
        "life('innerHTML',function(s){s.innerHTML='p{}'});"
        "life('type',function(s){s.type='text/css'});"
        "life('type removed',function(s){s.setAttribute('type','text/css');s.sheet;s.removeAttribute('type')});"
        "life('moved',function(s){document.body.appendChild(s)});"
        "life('removed and put back',function(s){s.remove();document.head.appendChild(s)});"
        "life('adopted',function(s){document.implementation.createHTMLDocument('').head.appendChild(s)});"
        "life('another language',function(s){s.type='text/plain'},true);"
        "life('removed',function(s){s.remove()},true);"
        "life('its parent removed',function(s){var d=document.createElement('div');document.body.appendChild(d);"
        "d.appendChild(s);s.sheet;d.remove()},true);"
        /* What does not make it again: its media and title are references
         * to the attributes (HTML § 4.2.6; Chrome 159 too, Firefox 161
         * makes a new sheet), and its rules and flag stay with it. */
        "var s=sheet('p{}'),S=s.sheet;s.id='x';s.setAttribute('data-x','1');s.setAttributeNS('urn:x','media','print');"
        "s.setAttributeNS('urn:x','type','x');"
        "var o=sheet('a{}');o.textContent='b{}';document.head.appendChild(document.createElement('i'));"
        "assert(s.sheet===S&&S.ownerNode===s,'other attributes, another style, a sibling');"
        "S.insertRule('i{}',1);S.disabled=true;s.media='screen';s.title='t';s.removeAttribute('media');s.title='';"
        "assert(s.sheet===S&&S.ownerNode===s&&S.disabled&&S.cssRules.length===2,'media and title');"
        "S.deleteRule(1);S.disabled=false;"
        /* Read before, never: a sheet made again before its rules were
         * read reads empty (DEBTS.md). */
        "var u=sheet('a{} b{}'),U=u.sheet;u.textContent='c{}';"
        "assert(U.cssRules.length===0&&u.sheet.cssRules.length===1,'unread, then made again: empty');"
        /* A removed element's rule is still edited, and still its sheet's. */
        "var r=S.cssRules[0];s.remove();r.style.color='red';"
        "assert(r.cssText==='p { color: red; }'&&r.parentStyleSheet===S,'a removed element\\'s rule');"
        /* Converting an argument runs script, which may make it again. */
        "var w=sheet('p{}'),W=w.sheet;W.cssRules;"
        "assert(W.insertRule({toString:function(){w.remove();return 'a{}'}},0)===0&&W.cssRules.length===2&&"
        "W.ownerNode===null&&w.sheet===null,'an argument that removes the element');"
        /* A link's sheet: its rules refused, as a cross-origin sheet's. It is
         * made again when its href or type takes another value, when it stops
         * naming a sheet (its rel, or its disabled attribute) and when it
         * leaves; an href written as it was, its media and its other
         * attributes leave it. */
        "var l=document.createElement('link');l.rel='stylesheet';l.href='a.css';document.head.appendChild(l);var K=l.sheet;"
        "assert(K instanceof CSSStyleSheet,'a link\\'s sheet');"
        "['cssRules','rules'].forEach(function(n){assert(throwsName(function(){return K[n]},'SecurityError'),'a link\\'s '+n)});"
        "assert(throwsName(function(){K.insertRule('a{}',0)},'SecurityError')&&"
        "throwsName(function(){K.deleteRule(0)},'SecurityError'),'a link\\'s insertRule and deleteRule');"
        "l.href='a.css';l.media='print';l.title='t';l.id='li';l.rel='stylesheet';l.setAttributeNS('urn:x','x:href','z.css');"
        "assert(l.sheet===K&&K.ownerNode===l,'a link\\'s attributes');"
        "function again(name,change,back){var A=l.sheet;A.disabled=true;change();"
        "assert(A.ownerNode===null&&A.disabled,name+': the old sheet has no owner and keeps its flag');"
        "if(back){assert(l.sheet===null,name+': no sheet');back();}"
        "assert(l.sheet!==null&&l.sheet!==A&&l.sheet.ownerNode===l&&!l.sheet.disabled,name+': a new sheet, on');}"
        "again('href',function(){l.href='b.css'});"
        "again('a longer href',function(){l.href='b.css?1'});"
        "again('type put on',function(){l.type='text/css'});"
        "again('type off',function(){l.removeAttribute('type')});"
        "again('href off and on',function(){l.removeAttribute('href')},function(){l.href='b.css?1'});"
        "again('rel',function(){l.rel='x'},function(){l.rel='stylesheet'});"
        "again('disabled',function(){l.disabled=true},function(){l.disabled=false});"
        "K=l.sheet;l.disabled=false;l.removeAttribute('disabled');assert(l.sheet===K,'an attribute that was not there');"
        "l.remove();assert(K.ownerNode===null&&l.sheet===null,'a link taken out');"
        "o.remove();u.remove();",
        "sheet-rules-life");
}

/* THE DISABLED FLAG (CSSOM § 6.1; HTML § 4.2.6): the answers are Chrome
 * 159's and Firefox 161's (the kit's frames-f3/sheetdis captures). */
static void dom_sheet_rules_disabled_cases(DomFixture *f)
{
    dom_script(f, RULES_ASSERT
        "function own(p,n){return Object.getOwnPropertyDescriptor(p,n);}"
        "[[StyleSheet.prototype,'StyleSheet'],[HTMLStyleElement.prototype,'style'],[SVGStyleElement.prototype,'SVG style']]"
        ".forEach(function(p){var d=own(p[0],'disabled');assert(d&&typeof d.get==='function'&&typeof d.set==='function'&&"
        "d.enumerable&&d.configurable,p[1]+' has the accessor');"
        "[{},document.createElement('p'),null].forEach(function(o){"
        "assert(throwsName(function(){d.get.call(o)},'TypeError')&&throwsName(function(){d.set.call(o,true)},'TypeError'),"
        "p[1]+': a wrong receiver')});});"
        "assert(!own(CSSStyleSheet.prototype,'disabled')&&own(SVGStyleElement.prototype,'sheet').set===undefined,'where it is');"
        "assert(throwsName(function(){own(HTMLStyleElement.prototype,'disabled').get.call(document.createElement('link'))},"
        "'TypeError'),'a link is no style');"
        /* Any value is a boolean; the flag is the object's. */
        "var s=sheet('p{} q{}'),S=s.sheet;assert(S.disabled===false&&s.disabled===false,'on at first');"
        "[[1,true],[0,false],['',false],['false',true],[null,false],[{},true],[undefined,false],[NaN,false]].forEach(function(v){"
        "S.disabled=v[0];assert(S.disabled===v[1]&&s.disabled===v[1],'the sheet, set to '+String(v[0]));"
        "S.disabled=!v[1];s.disabled=v[0];assert(S.disabled===v[1]&&s.disabled===v[1],'the style, set to '+String(v[0]));});"
        /* Off, it is listed, the same object, read and written. */
        "S.disabled=true;assert(s.sheet===S&&S.ownerNode===s&&Array.prototype.indexOf.call(document.styleSheets,S)>=0,"
        "'off, still listed');"
        "assert(S.insertRule('i{}',2)===2&&S.cssRules.length===3&&S.disabled,'rules read and written');agree(s,S,'off');"
        "S.deleteRule(2);assert(S.disabled,'a deleted rule');"
        /* The attribute means nothing on a style. */
        "assert(!s.hasAttribute('disabled'),'no attribute');S.disabled=false;s.setAttribute('disabled','');"
        "assert(!s.disabled&&!S.disabled&&s.sheet===S,'the attribute on a style');"
        /* A sheet made again starts on, and the old one keeps its flag. */
        "S.disabled=true;s.textContent='p{}';assert(!s.disabled&&!s.sheet.disabled&&S.disabled,'made again: on');"
        "S.disabled=false;assert(!S.disabled&&!s.disabled,'the old one is still set');"
        "s.disabled=true;s.remove();assert(!s.disabled,'taken out: false');s.disabled=true;assert(!s.disabled,'and not kept');"
        "document.head.appendChild(s);assert(!s.disabled&&!s.sheet.disabled,'put back: on');s.remove();"
        /* No sheet: false, and a set is not kept. */
        "var n=document.createElement('style');n.disabled=true;assert(n.disabled===false&&!n.hasOwnProperty('disabled'),'no sheet');"
        "n.type='text/plain';document.head.appendChild(n);n.disabled=true;assert(!n.disabled&&n.sheet===null,'another language');"
        "n.remove();"
        /* A made document's style. */
        "var m=sheet('p{}',document.implementation.createHTMLDocument(''));m.disabled=true;"
        "assert(m.disabled&&m.sheet.disabled,'a made document\\'s style');"
        /* A link: the sheet's flag is not the attribute. */
        "var l=document.createElement('link');l.rel='stylesheet';l.href='a.css';document.head.appendChild(l);"
        "l.sheet.disabled=true;assert(l.disabled===false&&!l.hasAttribute('disabled'),'a link\\'s sheet off');"
        "l.disabled=false;assert(l.sheet.disabled,'its attribute not there to take off');l.remove();"
        /* An SVG style. */
        "var g=document.createElementNS('http://www.w3.org/2000/svg','svg'),v=document.createElementNS("
        "'http://www.w3.org/2000/svg','style');v.textContent='a{}';assert(v.sheet===null&&v.disabled===false,'an SVG style out');"
        "g.appendChild(v);document.body.appendChild(g);v.disabled=true;"
        "assert(v.sheet instanceof CSSStyleSheet&&v.sheet.ownerNode===v&&v.sheet.disabled&&v.disabled,'an SVG style');"
        "assert(throwsName(function(){own(SVGStyleElement.prototype,'disabled').get.call(g)},'TypeError'),'an svg is no style');"
        "g.remove();",
        "sheet-disabled");
    /* What the host reads, and the version that tells it to: moved by a
     * change, not by the value it had; a style with no sheet object is
     * enabled, and reading or clearing its flag makes none. */
    dom_script(f, RULES_ASSERT "var s=sheet('a{}');s.id='flag';globalThis.fs=s;", "sheet-disabled-host-setup");
    const os64_html_node_t *node = native_id(f->document->document, "flag");
    check(node != NULL && !os64_dom_sheet_disabled(f->binding, node), "sheet disabled: a sheet no script read is on");
    if (node == NULL) return;
    uint64_t version = os64_html_version(f->document);
    uint8_t binding = node->binding;
    dom_script(f, "if(fs.disabled)throw Error('on');fs.disabled=false;", "sheet-disabled-host-read");
    check(node->binding == binding && os64_html_version(f->document) == version,
          "sheet disabled: read and cleared, a style makes no sheet object and moves nothing");
    dom_script(f, "fs.disabled=true;", "sheet-disabled-host-off");
    uint64_t off = os64_html_version(f->document);
    check(os64_dom_sheet_disabled(f->binding, node) && off > version, "sheet disabled: off, and the version moved");
    dom_script(f, "fs.disabled=true;fs.sheet.disabled=true;", "sheet-disabled-host-same");
    check(os64_dom_sheet_disabled(f->binding, node) && os64_html_version(f->document) == off,
          "sheet disabled: the value it had moves no version");
    os64_dom_adopted_sheet_t out;
    check(!os64_dom_sheet_text(f->binding, node, &out), "sheet disabled: the flag changes no rule");
    /* Every script reference let go and collected, the flag stands. */
    os64_js_outcome_t outcome;
    JSContext *ctx = os64_js_context(f->runtime, OS64_JS_ABI_ID, &outcome);
    dom_script(f, "delete globalThis.fs;", "sheet-disabled-host-drop");
    if (ctx != NULL) {
        JS_RunGC(JS_GetRuntime(ctx));
        JS_RunGC(JS_GetRuntime(ctx));
    }
    check(ctx != NULL && os64_dom_sheet_disabled(f->binding, node),
          "sheet disabled: a collection with no script reference left keeps the flag");
    dom_script(f, "var s=document.getElementById('flag');if(!s.disabled||!s.sheet.disabled)throw Error('after a collection');"
                  "globalThis.old=s.sheet;s.remove();", "sheet-disabled-host-after");
    version = os64_html_version(f->document);
    dom_script(f, "old.disabled=false;old.disabled=true;delete globalThis.old;", "sheet-disabled-host-detached");
    check(os64_html_version(f->document) == version, "sheet disabled: a sheet no element names moves nothing");
    /* When each link was last enabled: at the `disabled` attribute's going,
     * whichever verb took it, and at nothing else. More links than the first
     * rows hold, each keeping its own answer. */
    dom_script(f, "globalThis.ls=[];for(var i=0;i<9;i++){var l=document.createElement('link');l.rel='stylesheet';"
                  "l.href='a.css';l.id='on'+i;document.head.appendChild(l);ls.push(l)}"
                  "var o=document.createElement('style');o.id='on-style';document.head.appendChild(o);"
                  "o.setAttribute('disabled','');o.removeAttribute('disabled');"
                  "ls[0].disabled=false;ls[0].removeAttribute('disabled');ls[0].setAttribute('disabled','');"
                  "ls[0].setAttribute('disabled','x');ls[1].setAttributeNS('urn:x','disabled','');"
                  "ls[1].removeAttributeNS('urn:x','disabled');", "links-enabled-setup");
    const os64_html_node_t *link[9];
    char id[] = "on0";
    for (size_t i = 0; i < 9; i++) { id[2] = (char)('0' + i); link[i] = native_id(f->document->document, id); }
    check(os64_dom_link_enabled(f->binding, link[0]) == 0 && os64_dom_link_enabled(f->binding, link[1]) == 0 &&
          os64_dom_link_enabled(f->binding, native_id(f->document->document, "on-style")) == 0 &&
          os64_dom_link_enabled(NULL, link[0]) == 0,
          "link enabled: not by the attribute put on, one never there, another namespace's or a style's");
    static const char *const kEnable[] = {
        "ls[0].disabled=false;", "ls[1].disabled=true;ls[1].disabled=false;",
        "ls[2].toggleAttribute('disabled');ls[2].toggleAttribute('disabled');",
        "ls[3].setAttribute('disabled','');ls[3].removeAttributeNode(ls[3].getAttributeNode('disabled'));",
        "ls[4].disabled=true;ls[4].disabled=false;", "ls[5].disabled=true;ls[5].disabled=false;",
        "ls[6].disabled=true;ls[6].disabled=false;", "ls[7].disabled=true;ls[7].disabled=false;",
        "ls[8].disabled=true;ls[8].disabled=false;",
    };
    uint64_t at[9];
    for (size_t i = 0; i < 9; i++) {
        dom_script(f, kEnable[i], "links-enabled");
        at[i] = os64_dom_link_enabled(f->binding, link[i]);
        check(at[i] == os64_html_version(f->document), "link enabled: at the version the attribute went");
    }
    dom_script(f, "ls[4].disabled=true;ls[4].href='b.css';ls[4].disabled=false;", "links-enabled-again");
    check(os64_dom_link_enabled(f->binding, link[4]) == os64_html_version(f->document),
          "link enabled: again, the later version");
    for (size_t i = 0; i < 9; i++)
        if (i != 4) check(os64_dom_link_enabled(f->binding, link[i]) == at[i], "link enabled: the others as they were");
    dom_script(f, "ls.forEach(function(l){l.remove()});delete globalThis.ls;"
                  "document.getElementById('on-style').remove();", "links-enabled-drop");
}

/* A shadow host taken out makes its tree's style's sheet again, and an
 * SVG style's sheet is made again as an HTML one is. */
static void dom_sheet_rules_shadow_cases(void)
{
    os64_dom_options_t options = os64_dom_default_options();
    options.shadow_trees = true;
    DomFixture f = fixture_new(&options);
    if (!fixture_ready(&f)) return;
    rules_host_install(&f);
    dom_script(&f, RULES_ASSERT
        "var h=document.createElement('div');document.body.appendChild(h);var root=h.attachShadow({mode:'open'});"
        "var s=document.createElement('style');s.textContent='p{}';root.appendChild(s);var S=s.sheet;S.cssRules;"
        "assert(S.ownerNode===s,'a shadow tree\\'s style');h.remove();"
        "assert(S.ownerNode===null&&s.sheet===null,'its host removed');document.body.appendChild(h);"
        "assert(s.sheet!==S&&s.sheet.cssRules.length===1,'put back: a new sheet');"
        "var g=document.createElementNS('http://www.w3.org/2000/svg','svg');document.body.appendChild(g);"
        "var v=document.createElementNS('http://www.w3.org/2000/svg','style');v.textContent='a{}';g.appendChild(v);"
        "var L=document.styleSheets,V=L[L.length-1];assert(V.ownerNode===v&&V.cssRules.length===1,'an SVG style');"
        "v.textContent='a{} b{}';assert(V.ownerNode===null&&L[L.length-1]!==V&&L[L.length-1].cssRules.length===2,"
        "'an SVG style\\'s sheet made again');g.remove();h.remove();"
        /* A constructed sheet: replace drops its rules. */
        "var c=new CSSStyleSheet();c.replaceSync('a{color:red} b{}');var C=c.cssRules,a=C[0];"
        "assert(C.length===2&&c.insertRule('c{}',2)===2,'a constructed sheet\\'s rules');"
        "c.replaceSync('z{}');assert(c.cssRules===C&&C.length===1&&a.parentStyleSheet===null,'replaceSync drops them');"
        "c.replaceSync('@import url(x.css); a{}');assert(C.length===1,'an import is no rule of a constructed sheet');"
        "assert(throwsName(function(){c.insertRule('@import url(y.css);',0)},'SyntaxError'),'nor one inserted');"
        /* The rules are read after the arguments' conversions, which may
         * replace them. */
        "assert(c.insertRule('x{}',{valueOf:function(){c.replaceSync('p{} q{}');return 2}})===2&&C.length===3&&"
        "C[2].selectorText==='x'&&C[0].selectorText==='p','an index that replaces the rules');"
        "assert(C.item({valueOf:function(){c.replaceSync('r{}');return 0}}).selectorText==='r','an item that replaces them');"
        "c.replaceSync('@import url(x.css); a{}');"
        "globalThis.adopted=c;document.adoptedStyleSheets=[c];",
        "sheet-rules-shadow");
    /* The host reads an adopted sheet's rules once a script changed them. */
    const os64_html_node_t *doc = f.document->document;
    os64_dom_adopted_sheet_t got[2];
    size_t n = os64_dom_adopted(f.binding, doc, got, 2);
    uint64_t generation = n == 1 ? got[0].generation : 0, version = os64_html_version(f.document);
    static const char kGiven[] = "@import url(x.css); a{}";
    check(n == 1 && got[0].length == sizeof(kGiven) - 1 && memcmp(got[0].text, kGiven, sizeof(kGiven) - 1) == 0,
          "sheet rules: an adopted sheet gives the text replace gave it before a change");
    dom_script(&f, RULES_ASSERT "adopted.insertRule('q{color:red}',0);"
               "adopted.cssRules[1].style.cssText='color: var(--a) } b { color: red }';"
               "assert(hostAdopted(0)===adopted.cssRules.length,'the host reads '+hostAdopted(0)+' rules');"
               "adopted.cssRules[1].style.cssText='';",
               "sheet-rules-adopted-insert");
    n = os64_dom_adopted(f.binding, doc, got, 2);
    static const char kJoined[] = "q { color: red; }\na { }";
    check(n == 1 && got[0].generation > generation && got[0].length == sizeof(kJoined) - 1 &&
          memcmp(got[0].text, kJoined, sizeof(kJoined) - 1) == 0 && os64_html_version(f.document) > version,
          "sheet rules: an adopted sheet's changed rules, joined, a new generation, the version moved");
    /* The join refused after a delete: no text, never replace's, and the
     * next ask joins again under the same generation. */
    dom_script(&f, "adopted.deleteRule(0);", "sheet-rules-adopted-delete");
    got[0] = (os64_dom_adopted_sheet_t){0, 0, "untouched", 9, false};
    cut_arm(&binding_cut, dom_attempts + 1);
    n = os64_dom_adopted(f.binding, doc, got, 2);
    cut_disarm(&binding_cut);
    uint64_t refused_generation = got[0].generation;
    check(n == 1 && got[0].text == NULL && got[0].length == 0 && refused_generation > generation,
          "sheet rules: an adopted sheet's refused join is no text");
    n = os64_dom_adopted(f.binding, doc, got, 2);
    check(n == 1 && got[0].generation == refused_generation && got[0].length == 5 &&
          memcmp(got[0].text, "a { }", 5) == 0,
          "sheet rules: an adopted sheet's next ask joins again, the same generation");
    dom_script(&f, "adopted.replaceSync('y{}');", "sheet-rules-adopted-replace");
    n = os64_dom_adopted(f.binding, doc, got, 2);
    check(n == 1 && got[0].length == 3 && memcmp(got[0].text, "y{}", 3) == 0,
          "sheet rules: replace starts again from its text");
    /* The disabled flag of a constructed sheet: the option, the setter, a
     * replace that keeps it, and each sheet its own with one text. */
    dom_script(&f, RULES_ASSERT
        "[[undefined,false],[null,false],[{},false],[{disabled:true},true],[{disabled:0},false],[{disabled:'x'},true],"
        "[{disabled:undefined},false],[function(){},false]].forEach(function(o){"
        "var c=new CSSStyleSheet(o[0]);assert(c.disabled===o[1]&&c.cssRules.length===0,'the option '+String(o[0]))});"
        "assert(!new CSSStyleSheet().disabled,'no option');"
        "[5,'x',true].forEach(function(o){assert(throwsName(function(){new CSSStyleSheet(o)},'TypeError'),'options '+o)});"
        "assert(throwsName(function(){new CSSStyleSheet({get disabled(){throw new RangeError('r')}})},'RangeError'),"
        "'an option that throws');"
        "assert(throwsName(function(){CSSStyleSheet({disabled:true})},'TypeError'),'called without new');"
        "adopted.disabled=true;adopted.replaceSync('y{}');assert(adopted.disabled,'replaceSync keeps the flag');"
        "var two=new CSSStyleSheet();two.replaceSync('y{}');document.adoptedStyleSheets=[adopted,two];"
        "adopted.replace('y{}').then(function(){globalThis.replaced=adopted.disabled});",
        "sheet-disabled-constructed");
    n = os64_dom_adopted(f.binding, doc, got, 2);
    check(n == 2 && got[0].disabled && !got[1].disabled && got[0].length == got[1].length,
          "sheet disabled: two constructed sheets with one text, one of them off");
    version = os64_html_version(f.document);
    dom_script(&f, "if(replaced!==true)throw Error('replace keeps the flag');adopted.disabled=true;", "sheet-disabled-same");
    check(os64_html_version(f.document) == version, "sheet disabled: a constructed sheet's value it had moves no version");
    dom_script(&f, "adopted.disabled=false;", "sheet-disabled-on");
    n = os64_dom_adopted(f.binding, doc, got, 2);
    check(n == 2 && !got[0].disabled && os64_html_version(f.document) > version,
          "sheet disabled: a constructed sheet turned on, the version moved");
    fixture_free(&f);
}

/* The two uses SHEET_RULES.md § 1 names, a sanitizer's in a made document
 * and a late-CSS check's in the page. */
static void dom_sheet_rules_use_cases(DomFixture *f)
{
    dom_script(f, RULES_ASSERT
        "assert(document.createElement('style').sheet===null,'a style in no document has no sheet');"
        "var d=document.implementation.createHTMLDocument('');assert(d.createElement('style').sheet===null,'nor in a made one');"
        "var st=sheet('',d),sh=st.sheet;"
        "assert(sh instanceof CSSStyleSheet&&sh.cssRules instanceof CSSRuleList&&sh.cssRules.length===0,'a made document\\'s style');"
        "assert(sh.insertRule('a{color:red;background:url(x',0)===0&&sh.cssRules.length===1&&"
        "sh.cssRules[0] instanceof CSSStyleRule&&sh.cssRules[0].cssText==='a { color: red; background: url(\"x\"); }',"
        "'the sanitizer\\'s whole text: '+sh.cssRules[0].cssText);"
        "var s=sheet('a{} sentinel{color:red}'),L=s.sheet.cssRules,last=L[L.length-1];"
        "assert(last instanceof CSSStyleRule&&last.selectorText==='sentinel','the late-CSS check');s.remove();",
        "sheet-rules-uses");
}

/* The reading a rule is made and edited with: its document's mode. */
static void dom_sheet_rules_quirks_cases(void)
{
    DomFixture f = document_fixture("<html><head></head><body><p>quirks</p></body></html>", "utf-8", NULL);
    if (!fixture_ready(&f)) return;
    rules_host_install(&f);
    dom_script(&f, RULES_ASSERT
        "assert(document.compatMode==='BackCompat','a quirks page');"
        "var s=sheet('a{width:10}'),r=s.sheet.cssRules[0];assert(r.cssText==='a { width: 10; }','the page keeps it: '+r.cssText);"
        "r.style.height='20';assert(r.style.height==='20','its rule\\'s style takes it');agree(s,s.sheet,'quirks');"
        "var d=document.implementation.createHTMLDocument(''),m=sheet('a{width:10}',d).sheet.cssRules[0];"
        "assert(m.cssText==='a { }','a made document drops it: '+m.cssText);"
        "m.style.height='20';assert(m.style.height==='','nor does its rule\\'s style');"
        /* Its style reads with its document's mode, never the page's that
         * the write runs in: a value only the page takes replaces nothing. */
        "m.style.height='5px';m.style.height='20';"
        "assert(m.style.height==='5px'&&m.cssText==='a { height: 5px; }','a value its document refuses: '+m.cssText);",
        "sheet-rules-quirks");
    fixture_free(&f);
}

/* What the host reads of a style element, and the touch. */
static void dom_sheet_rules_host_cases(DomFixture *f)
{
    /* A style whose sheet no script read answers false from the node alone
     * (rules.c, os64_dom_sheet_text): a cost rule, which no answer can tell
     * from the find it skips, so no mutant breaks it. */
    dom_script(f, RULES_ASSERT "var n=sheet('a{}');n.id='never-read';", "sheet-rules-host-never");
    const os64_html_node_t *never = native_id(f->document->document, "never-read");
    os64_dom_adopted_sheet_t unread;
    check(never != NULL && !os64_dom_sheet_text(f->binding, never, &unread),
          "sheet rules: a sheet no script read is no text");
    dom_script(f, "document.getElementById('never-read').remove();", "sheet-rules-host-never-done");
    dom_script(f, RULES_ASSERT "var s=sheet('a{}');s.id='host-sheet';globalThis.hs=s;hs.sheet.cssRules;",
               "sheet-rules-host-setup");
    const os64_html_node_t *node = native_id(f->document->document, "host-sheet");
    os64_dom_adopted_sheet_t out, before;
    check(node != NULL && !os64_dom_sheet_text(f->binding, node, &out), "sheet rules: a sheet read is not changed");
    if (node == NULL) return;
    uint64_t version = os64_html_version(f->document);
    dom_script(f, "hs.sheet.insertRule('b{color:red}',1);", "sheet-rules-host-insert");
    static const char kJoined[] = "a { }\nb { color: red; }";
    check(os64_dom_sheet_text(f->binding, node, &out) && out.length == sizeof(kJoined) - 1 &&
          memcmp(out.text, kJoined, out.length) == 0 && out.text[out.length] == '\0' &&
          os64_html_version(f->document) > version,
          "sheet rules: an insert, its text joined for the host, the version moved");
    before = out;
    static const char *const kSteps[] = {
        "hs.sheet.deleteRule(0);",
        "hs.sheet.cssRules[0].style.color='blue';",
        "hs.sheet.cssRules[0].selectorText='c';",
    };
    static const char *const kTexts[] = {"b { color: red; }", "b { color: blue; }", "c { color: blue; }"};
    for (size_t i = 0; i < sizeof(kSteps) / sizeof(kSteps[0]); i++) {
        version = os64_html_version(f->document);
        dom_script(f, kSteps[i], "sheet-rules-host-step");
        check(os64_dom_sheet_text(f->binding, node, &out) && out.key == before.key &&
              out.generation > before.generation && out.length == strlen(kTexts[i]) &&
              memcmp(out.text, kTexts[i], out.length) == 0 && os64_html_version(f->document) > version,
              kTexts[i]);
        before = out;
        dom_script(f, RULES_ASSERT "agree(hs,hs.sheet,'a host step');", "sheet-rules-host-agree");
    }
    /* Asking again makes nothing new. */
    size_t made = dom_attempts;
    check(os64_dom_sheet_text(f->binding, node, &out) && dom_attempts == made && out.text == before.text,
          "sheet rules: an unchanged sheet's text is kept");
    /* The join refused after a delete: the sheet is Changed with no text,
     * never the element's own (which holds the deleted rule), and the next
     * ask joins again under the same generation. */
    dom_script(f, "hs.sheet.insertRule('d{}',0);", "sheet-rules-host-insert-d");
    check(os64_dom_sheet_text(f->binding, node, &out) && out.text != NULL, "sheet rules: the insert joined");
    dom_script(f, "hs.sheet.deleteRule(1);", "sheet-rules-host-refused");
    os64_dom_adopted_sheet_t refused = {0, 0, "untouched", 9, false};
    cut_arm(&binding_cut, dom_attempts + 1);
    bool answered = os64_dom_sheet_text(f->binding, node, &refused);
    cut_disarm(&binding_cut);
    check(answered && refused.text == NULL && refused.length == 0 && refused.key == before.key &&
          refused.generation > before.generation,
          "sheet rules: a refused join is a Changed sheet with no text");
    static const char kAgain[] = "d { }";
    check(os64_dom_sheet_text(f->binding, node, &out) && out.generation == refused.generation &&
          out.length == sizeof(kAgain) - 1 && memcmp(out.text, kAgain, out.length) == 0,
          "sheet rules: the next ask joins again, the same generation");
    dom_script(f, RULES_ASSERT "agree(hs,hs.sheet,'joined again');", "sheet-rules-host-refused-agree");
    /* The listener Detaches with the binding's allocator refusing, and the
     * set costs the shared allocator (libhtml's and the engine's) what the
     * same set on a div does: it allocates nothing and makes no value. */
    dom_script(f, "globalThis.held=hs.sheet;var d=document.createElement('div');d.id='host-div';"
               "document.body.appendChild(d);", "sheet-rules-host-hold");
    os64_html_node_t *div = (os64_html_node_t *)native_id(f->document->document, "host-div");
    size_t before_div = attempts;
    int64_t set_div = div != NULL ? os64_html_set_attr(f->document, div, "type", "text/css", 8) : OS64_HTML_BAD_ARGUMENT;
    size_t div_cost = attempts - before_div;
    cut_arm(&binding_cut, dom_attempts + 1);
    size_t before_style = attempts;
    int64_t set = os64_html_set_attr(f->document, (os64_html_node_t *)node, "type", "text/css", 8);
    size_t style_cost = attempts - before_style;
    bool binding_quiet = !cut_end(&binding_cut);
    check(set == OS64_HTML_OK && set_div == OS64_HTML_OK && binding_quiet && style_cost == div_cost,
          "sheet rules: the listener allocates nothing when it Detaches");
    dom_script(f, "if(held.ownerNode!==null||hs.sheet===held)throw Error('not Detached');delete globalThis.held;",
               "sheet-rules-host-held");
    /* A Detached sheet moves no version, and is no text of its element. */
    dom_script(f, "globalThis.old=hs.sheet;old.cssRules;hs.textContent='e{}';", "sheet-rules-host-detach");
    version = os64_html_version(f->document);
    dom_script(f, "old.insertRule('f{}',0);old.cssRules[0].style.color='red';old.deleteRule(0);", "sheet-rules-host-old");
    check(os64_html_version(f->document) == version && !os64_dom_sheet_text(f->binding, node, &out),
          "sheet rules: a Detached sheet's changes touch nothing");
    dom_script(f, "hs.remove();delete globalThis.hs;delete globalThis.old;", "sheet-rules-host-done");
}

/* A change touches only a root a host reads (rules.c, sheet_touch): a made
 * document's sheet moves no version, though its nodes share the window's
 * document object; a connected shadow tree's and the document's do. A
 * constructed sheet adopted only by a root in a made document, or by a
 * shadow root whose host is in no tree, moves none, and adopted in a made
 * document and by the document moves the version once. */
static void dom_sheet_rules_made_cases(void)
{
    os64_dom_options_t options = os64_dom_default_options();
    options.shadow_trees = true;
    DomFixture f = fixture_new(&options);
    if (!fixture_ready(&f)) return;
    dom_script(&f, RULES_ASSERT
        "var d=document.implementation.createHTMLDocument('');globalThis.made=sheet('a{}',d).sheet;made.cssRules;"
        "var h=document.createElement('div');document.body.appendChild(h);var r=h.attachShadow({mode:'open'});"
        "var s=document.createElement('style');s.textContent='a{}';r.appendChild(s);globalThis.shadow=s.sheet;shadow.cssRules;"
        "globalThis.page=sheet('a{}').sheet;page.cssRules;",
        "sheet-rules-made-setup");
    static const char *const kSteps[] = {
        "S.insertRule('b{color:red}',1);",
        "S.cssRules[1].style.color='blue';",
        "S.cssRules[1].selectorText='c';",
        "S.deleteRule(1);",
    };
    static const struct { const char *sheet; bool moves; } kSheets[] = {
        {"made", false}, {"shadow", true}, {"page", true},
    };
    for (size_t i = 0; i < sizeof(kSheets) / sizeof(kSheets[0]); i++) {
        for (size_t j = 0; j < sizeof(kSteps) / sizeof(kSteps[0]); j++) {
            char source[160];
            snprintf(source, sizeof(source), "var S=%s;if(!S||S.cssRules===undefined)throw Error('no sheet');%s",
                     kSheets[i].sheet, kSteps[j]);
            uint64_t version = os64_html_version(f.document);
            dom_script(&f, source, "sheet-rules-made-step");
            bool moved = os64_html_version(f.document) != version;
            char name[96];
            snprintf(name, sizeof(name), "sheet rules: %s, step %zu, %s the version", kSheets[i].sheet, j,
                     kSheets[i].moves ? "moves" : "moves not");
            check(moved == kSheets[i].moves, name);
        }
    }
    /* A shadow root moved into a made document keeps its adopted sheet
     * here: the sheet is then adopted by a root no host reads. */
    dom_script(&f, RULES_ASSERT
        "var d=document.implementation.createHTMLDocument(''),h=document.createElement('div');"
        "document.body.appendChild(h);var r=h.attachShadow({mode:'open'});"
        "globalThis.c=new CSSStyleSheet();c.replaceSync('a{}');r.adoptedStyleSheets=[c];d.body.appendChild(h);"
        "assert(r.adoptedStyleSheets.length===1&&r.adoptedStyleSheets[0]===c,'kept in the made document');",
        "sheet-rules-made-adopted-setup");
    uint64_t version = os64_html_version(f.document);
    dom_script(&f, "c.insertRule('b{}',0);c.cssRules[0].style.color='red';c.cssRules[0].selectorText='i';c.deleteRule(0);",
               "sheet-rules-made-adopted");
    check(os64_html_version(f.document) == version,
          "sheet rules: a constructed sheet adopted only in a made document moves no version");
    /* A shadow root whose host is in no tree is read by no host either. */
    dom_script(&f, "var r=document.createElement('div').attachShadow({mode:'open'});"
               "globalThis.e=new CSSStyleSheet();r.adoptedStyleSheets=[e];", "sheet-rules-loose-adopted-setup");
    version = os64_html_version(f.document);
    dom_script(&f, "e.insertRule('b{}',0);", "sheet-rules-loose-adopted");
    check(os64_html_version(f.document) == version,
          "sheet rules: a constructed sheet adopted only by a disconnected shadow root moves no version");
    dom_script(&f, "document.adoptedStyleSheets=[c];", "sheet-rules-made-adopted-both");
    version = os64_html_version(f.document);
    dom_script(&f, "c.insertRule('b{}',0);", "sheet-rules-made-adopted-both-insert");
    check(os64_html_version(f.document) == version + 1,
          "sheet rules: a constructed sheet adopted there and by the document moves the version once");
    fixture_free(&f);
}

/* A frame's sheet read from its parent is the frame's, a write through its
 * rule's style touches the frame's document, and the frame's listener
 * makes it again (SR.2 Q3). */
static void dom_sheet_rules_cluster_cases(void)
{
    ChildInstallFixture f;
    if (!child_install_open(&f, OS64_JS_TEARDOWN_FATAL, true)) {
        child_install_close(&f, OS64_JS_TEARDOWN_FATAL);
        return;
    }
    os64_js_outcome_t out;
    f.pending = child_install_document();
    os64_html_document_t *frame_doc = f.pending.document;
    os64_dom_child_t child = child_install_attempt(&f, &out);
    check(child.state == OS64_DOM_CHILD_ACTIVE, "sheet rules: a frame installed");
    child_install_unconsumed(&f.pending, child);
    if (child.state == OS64_DOM_CHILD_ACTIVE) {
        child_install_publish(&f, child, "C");
        realm_script(child.realm, RULES_ASSERT "globalThis.s=sheet('p{}');s.id='frame-sheet';s.sheet.cssRules;"
                     "globalThis.u=sheet('q{}');", "sheet-rules-cluster-frame");
        /* A frame's sheet whose FIRST read is through the parent's own
         * `sheet` accessor is still the frame's: its realm's CSSStyleSheet,
         * its rules the frame's kinds, and the object the frame reads after. */
        realm_script(f.parent, RULES_ASSERT
            "var U=Object.getOwnPropertyDescriptor(HTMLStyleElement.prototype,'sheet').get.call(C.u);"
            "assert(Object.getPrototypeOf(U)===C.CSSStyleSheet.prototype&&"
            "U.cssRules[0] instanceof C.CSSStyleRule,'a frame\\'s sheet first read from its parent');C.parentRead=U;",
            "sheet-rules-cluster-first-read");
        realm_script(child.realm, RULES_ASSERT "assert(u.sheet===parentRead,'the frame reads the same sheet');",
                     "sheet-rules-cluster-first-read-frame");
        /* The parent writes the frame's rule through its style: the write is
         * the frame's binding's, and touches the frame's document. */
        const os64_html_node_t *node = native_id(frame_doc->document, "frame-sheet");
        uint64_t version = os64_html_version(frame_doc);
        realm_script(f.parent, RULES_ASSERT "C.s.sheet.cssRules[0].style.color='red';", "sheet-rules-cluster-write");
        os64_dom_adopted_sheet_t text;
        static const char kWritten[] = "p { color: red; }";
        check(node != NULL && os64_html_version(frame_doc) > version &&
              os64_dom_sheet_text(child.binding, node, &text) && text.length == sizeof(kWritten) - 1 &&
              memcmp(text.text, kWritten, text.length) == 0,
              "sheet rules: a parent's write to a frame's rule touches the frame's document");
        realm_script(child.realm, RULES_ASSERT "assert(s.sheet.cssRules[0].style.color==='red','the frame reads it');",
                     "sheet-rules-cluster-read");
        realm_script(f.parent, RULES_ASSERT
            "var s=C.s,S=s.sheet;assert(Object.getPrototypeOf(S)===C.CSSStyleSheet.prototype&&"
            "Object.getPrototypeOf(S)!==CSSStyleSheet.prototype,'the frame\\'s CSSStyleSheet');"
            "var r=S.cssRules[0];assert(r instanceof C.CSSStyleRule&&r.selectorText==='p','the frame\\'s rule');"
            "s.textContent='i{}';assert(S.ownerNode===null&&s.sheet!==S&&s.sheet.cssRules[0].selectorText==='i',"
            "'a change in the frame\\'s document is heard');globalThis.T=s.sheet;T.cssRules;",
            "sheet-rules-cluster-parent");
        realm_script(child.realm, RULES_ASSERT "var T=s.sheet;s.remove();assert(T.ownerNode===null,'the frame removes it');",
                     "sheet-rules-cluster-remove");
        realm_script(f.parent, RULES_ASSERT "assert(T.ownerNode===null&&C.s.sheet===null,'the parent sees it');",
                     "sheet-rules-cluster-seen");
    }
    child_install_close(&f, OS64_JS_TEARDOWN_FATAL);
}

/* Every allocation each operation makes, failed in turn: the binding's,
 * then the engine's. The last makes a held sheet's element's sheet again
 * under a refused allocator: the listener allocates nothing. */
static void dom_sheet_rules_sweeps(void)
{
    static const char *const kOperations[] = {
        "var s=document.createElement('style');s.textContent='a{}b{color:red}@media print{c{}}@layer l;d{margin:0}';"
        "document.head.appendChild(s);s.sheet.cssRules.length",
        "var s=document.createElement('style');s.textContent='a{}';document.head.appendChild(s);"
        "s.sheet.insertRule('e{color:red}',1)",
        "var s=document.createElement('style');s.textContent='a{}b{}';document.head.appendChild(s);s.sheet.deleteRule(0)",
        "var s=document.createElement('style');s.textContent='a{}';document.head.appendChild(s);"
        "s.sheet.cssRules[0].style.color='blue'",
        "var s=document.createElement('style');s.textContent='a{}';document.head.appendChild(s);"
        "s.sheet.cssRules[0].selectorText='b > c'",
        "var s=document.createElement('style');s.textContent='a{}';document.head.appendChild(s);var S=s.sheet;"
        "S.cssRules;s.textContent='i{}';if(S.ownerNode!==null)throw Error('not made again')",
        "var s=document.createElement('style');s.textContent='a{}';document.head.appendChild(s);s.disabled=true;"
        "if(!s.sheet.disabled)throw Error('not off')",
        "for(var i=0;i<6;i++){var l=document.createElement('link');l.rel='stylesheet';l.href='a.css';"
        "document.head.appendChild(l);l.disabled=true;l.disabled=false}",
    };
    size_t n = sizeof(kOperations) / sizeof(kOperations[0]);
    binding_sweep("sheet rules", kOperations, n, NULL);
    engine_sweep("sheet rules", kOperations, n, NULL);
}

/* A page that never reads `sheet` pays nothing for rules in a style's
 * text change, and a page that holds one pays nothing in the listener:
 * a style's text set costs the binding what a div's does. */
static void dom_sheet_rules_cost_cases(void)
{
    static const char *const kPages[] = {
        "var e=document.createElement('div');document.head.appendChild(e);",
        "var e=document.createElement('style');document.head.appendChild(e);",
        "var e=document.createElement('style');document.head.appendChild(e);e.sheet.cssRules;",
    };
    static const char kLoop[] = "for(var i=0;i<100;i++)e.textContent='p{}';";
    size_t cost[3] = {0};
    for (size_t i = 0; i < 3; i++) {
        DomFixture f = fixture_new(NULL);
        if (!fixture_ready(&f)) return;
        dom_script(&f, kPages[i], "sheet-rules-cost-page");
        size_t start = dom_attempts;
        dom_script(&f, kLoop, "sheet-rules-cost-loop");
        cost[i] = dom_attempts - start;
        fixture_free(&f);
    }
    printf("sheet rules: 100 text sets allocate %zu (div), %zu (style, never read), %zu (style, read once)\n",
           cost[0], cost[1], cost[2]);
    check(cost[1] == cost[0] && cost[2] == cost[0],
          "sheet rules: a style's text set costs what a div's does, read or not");
    /* insertRule is linear: four runs of 500 appends, each within a few
     * allocations of the first (the list's doubling), and each append a
     * bounded number. */
    DomFixture f = fixture_new(NULL);
    if (!fixture_ready(&f)) return;
    dom_script(&f, "var S=document.head.appendChild(document.createElement('style')).sheet;S.cssRules;",
               "sheet-rules-linear-setup");
    size_t runs[4];
    for (size_t i = 0; i < 4; i++) {
        size_t start = dom_attempts;
        dom_script(&f, "for(var i=0;i<500;i++)S.insertRule('.c'+i+'{color:red}',S.cssRules.length);",
                   "sheet-rules-linear-run");
        runs[i] = dom_attempts - start;
    }
    printf("sheet rules: 500 appends allocate %zu, %zu, %zu, %zu\n", runs[0], runs[1], runs[2], runs[3]);
    bool linear = true;
    for (size_t i = 1; i < 4; i++) linear = linear && runs[i] <= runs[0] + 4;
    check(linear && runs[0] <= 500 * 8, "sheet rules: 2000 appends, each a bounded number of allocations");
    dom_script(&f, "if(S.cssRules.length!==2000)throw Error('appended '+S.cssRules.length);", "sheet-rules-linear-count");
    fixture_free(&f);
}

static void dom_sheet_rules_cases(void)
{
    DomFixture f = fixture_new(NULL);
    if (!fixture_ready(&f)) return;
    rules_host_install(&f);
    dom_sheet_rules_form_cases(&f);
    dom_sheet_rules_refusal_cases(&f);
    dom_sheet_rules_at_rule_cases(&f);
    dom_sheet_rules_interface_cases(&f);
    dom_sheet_rules_identity_cases(&f);
    dom_sheet_rules_writing_cases(&f);
    dom_sheet_rules_delete_cases(&f);
    dom_sheet_rules_holder_cases(&f);
    dom_sheet_rules_life_cases(&f);
    dom_sheet_rules_disabled_cases(&f);
    dom_sheet_rules_use_cases(&f);
    dom_sheet_rules_host_cases(&f);
    fixture_free(&f);
    dom_sheet_rules_off_cases();
    dom_sheet_rules_shadow_cases();
    dom_sheet_rules_quirks_cases();
    dom_sheet_rules_made_cases();
    dom_sheet_rules_cluster_cases();
    dom_sheet_rules_cost_cases();
}
