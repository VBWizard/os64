/* THE HTML FAMILY (MEMBERS.md's HTML family slice): getHTML, setHTMLUnsafe
 * and the Unsafe partial updates on Element, CharacterData and ShadowRoot,
 * with the fragment parser's declarative shadow roots, and
 * Document.parseHTMLUnsafe (MEMBERS.md § Declarative shadow roots in the
 * document, as built). The capture pages
 * (tools/members/html_dsd.js) run page by page, each on a fixture of its
 * own with shadow trees on, and their lines are compared with Chrome 159's
 * (tools/members/chrome159_html_dsd.txt) line for line. A thrown exception
 * is compared by its name: the message is each engine's own words.
 * kHtmlDiffer lists the lines yonder answers otherwise, by their test's
 * name, each with its reason; a listed line that agrees fails, so the list
 * cannot go stale. MEMBERS_PRINT=1 prints yonder's lines. */

#define HTML_SANITIZER "a sanitizer other than undefined throws NotSupportedError: yonder has no Sanitizer (DEBTS.md)"
#define HTML_MANUAL "manual slot assignment is not built: attachShadow refuses it and a declarative template makes a named root (DEBTS.md)"
#define HTML_RECORDS "a replace all is several mutation records, not one (DEBTS.md)"
#define HTML_UPGRADE "a defined custom element a fragment parse makes is upgraded only when connected (DEBTS.md)"
static const struct { const char *test, *reason; } kHtmlDiffer[] = {
    {"F6 outerHTML set", "outerHTML has no setter (MEMBERS.md difference 9)"},
    {"I1 records", HTML_RECORDS},
    {"U7 records for template setHTMLUnsafe", HTML_RECORDS},
    {"W1 records when attachShadow empties a declarative root", HTML_RECORDS},
    {"O1 options sanitizer", HTML_SANITIZER},
    {"O2 options sanitizer default string", HTML_SANITIZER},
    {"O3 options bogus", HTML_SANITIZER},
    {"O7 sanitizer removes declarative?", HTML_SANITIZER},
    {"J18 declarative with slotassignment", HTML_MANUAL},
    {"E6b slotassignment manual", HTML_MANUAL},
    {"J19 all attributes order", "getHTML writes no shadowrootslotassignment and no shadowrootcustomelementregistry (DEBTS.md)"},
    {"E7b registry", "shadowrootcustomelementregistry is ignored: a declarative root takes its document's registry (DEBTS.md)"},
    {"L3 detached context: upgrade?", HTML_UPGRADE},
    {"L5 innerHTML detached upgrade", HTML_UPGRADE},
};

/* How much of `line` is compared: all of it, but a thrown exception's
 * message. */
static size_t html_line_key(const char *line)
{
    const char *thrown = strstr(line, ": THROWS ");
    if (thrown == NULL) return strlen(line);
    const char *message = strstr(thrown, " (");
    return message != NULL ? (size_t)(message - line) : strlen(line);
}

/* The line's test name: what comes before its first ": ". */
static bool html_line_test(const char *line, const char *test)
{
    size_t n = strlen(test);
    return !strncmp(line, test, n) && line[n] == ':' && line[n + 1] == ' ';
}

/* The capture pages' lines as yonder answers them, joined by newlines, or
 * NULL. */
static char *html_capture_run(void)
{
    char *pages = members_file("html_dsd.js");
    if (pages == NULL) return NULL;
    size_t cap = 1 << 16, used = 0;
    char *all = malloc(cap);
    if (all == NULL) abort();
    all[0] = 0;
    char *page = pages;
    bool ok = true;
    for (int number = 1; page != NULL && ok; number++) {
        char *next = strstr(page, "\n//==== page\n");
        if (next != NULL) *next = 0;
        os64_dom_options_t options = os64_dom_default_options();
        options.shadow_trees = true;
        options.ranges = true;
        DomFixture f = fixture_new(&options);
        ok = f.binding != NULL;
        check(ok, "members: a fixture for an HTML family capture page");
        char label[64];
        snprintf(label, sizeof(label), "members: the HTML family's capture page %d", number);
        ok = ok && dom_script(&f, "var o=document.createElement('pre');o.id='out';document.body.append(o);", label);
        ok = ok && dom_script(&f, page, label);
        ok = ok && dom_script(&f, "var o=document.getElementById('out');o.setAttribute('data-out',o.textContent);", label);
        if (ok) {
            const os64_html_node_t *out = native_id(f.document->document, "out");
            const os64_html_attr_t *attr = out != NULL ? os64_html_attr(out, "data-out") : NULL;
            ok = attr != NULL;
            size_t n = ok ? strlen(attr->value) : 0;
            while (ok && used + n + 2 > cap) {
                cap *= 2;
                if ((all = realloc(all, cap)) == NULL) abort();
            }
            if (ok) {
                if (used) all[used++] = '\n';
                memcpy(all + used, attr->value, n + 1);
                used += n;
            }
        }
        if (f.binding != NULL) fixture_free(&f);
        page = next != NULL ? next + strlen("\n//==== page\n") : NULL;
    }
    free(pages);
    if (!ok) {
        free(all);
        return NULL;
    }
    return all;
}

static void members_html_capture_cases(void)
{
    char *ours = html_capture_run();
    check(ours != NULL, "members: the HTML family's capture pages report");
    char *capture = members_file("chrome159_html_dsd.txt");
    if (ours == NULL || capture == NULL) {
        free(ours);
        free(capture);
        return;
    }
    bool print = getenv("MEMBERS_PRINT") != NULL;
    char *mine = ours, *theirs = capture, *a, *b;
    unsigned differ = 0, stale = 0;
    while ((b = members_line(&theirs)) != NULL) {
        a = members_line(&mine);
        if (print && a != NULL) printf("MEMBERS-H %s\n", a);
        bool listed = false;
        for (size_t i = 0; i < sizeof(kHtmlDiffer) / sizeof(kHtmlDiffer[0]); i++)
            if (html_line_test(b, kHtmlDiffer[i].test)) listed = true;
        bool same = a != NULL && html_line_key(a) == html_line_key(b) && strncmp(a, b, html_line_key(b)) == 0;
        if (!same && !listed) {
            differ++;
            fprintf(stderr, "members: an HTML family line differs from Chrome 159's\n  ours:   %s\n  Chrome: %s\n",
                    a != NULL ? a : "(none)", b);
        }
        if (same && listed) {
            stale++;
            fprintf(stderr, "members: a listed HTML family line agrees with Chrome 159's: %s\n", b);
        }
    }
    while ((a = members_line(&mine)) != NULL) {
        differ++;
        fprintf(stderr, "members: an HTML family line beyond Chrome's: %s\n", a);
    }
    check(differ == 0, "members: the HTML family answers as Chrome 159's, but the lines listed");
    check(stale == 0, "members: every listed HTML family line still differs");
    free(ours);
    free(capture);
}

/* What the captures do not ask: attachShadow's refusal of manual slots on
 * a host with no root; the members with shadow trees off; an XML
 * document's markup; the cost the slice adds to innerHTML; and getHTML's
 * shadowRoots listed in either order. */
static void members_html_own_cases(void)
{
    os64_dom_options_t options = os64_dom_default_options();
    options.shadow_trees = true;
    DomFixture f = fixture_new(&options);
    check(f.binding != NULL, "members: a fixture for the HTML family's own cases");
    if (f.binding == NULL) return;
    dom_script(&f, MEMBERS_ASSERT
        "var h=document.createElement('div'),e;"
        "try{h.attachShadow({mode:'open',slotAssignment:'manual'});}catch(x){e=x;}"
        "assert(e&&e.name==='NotSupportedError'&&h.shadowRoot===null,'manual on a host with no root: '+e);"
        "h.setHTMLUnsafe('<p><template shadowrootmode=open shadowrootclonable><b>1</b></template>l</p>');"
        "var p=h.firstChild,r=p.shadowRoot;"
        "assert(p.attachShadow({mode:'open',slotAssignment:'manual'})===r&&r.childNodes.length===0&&r.clonable,"
        "'a declarative root comes back emptied, its flags its own, whatever slotAssignment asks');"
        "e=null;try{p.attachShadow({mode:'open'});}catch(x){e=x;}"
        "assert(e&&e.name==='NotSupportedError','handed back once, declarative no more');",
        "members: attachShadow and a declarative root");
    /* An XML document: setHTMLUnsafe parses HTML whatever the document, as
     * HTML says, so its elements are HTML's. innerHTML does the same here,
     * where Chrome parses XML (DEBTS.md); this pins what yonder does. */
    dom_script(&f, MEMBERS_ASSERT
        "{const x=document.implementation.createDocument(null,'r',null),r=x.documentElement,h='http://www.w3.org/1999/xhtml';"
        "r.setHTMLUnsafe('<b>x</b>');"
        "assert(r.childNodes.length===1&&r.firstChild.namespaceURI===h,'setHTMLUnsafe parses HTML in an XML document');"
        "while(r.firstChild)r.firstChild.remove();"
        "r.innerHTML='<b>x</b>';"
        "assert(r.childNodes.length===1&&r.firstChild.namespaceURI===h,'innerHTML parses HTML there too');}",
        "members: setHTMLUnsafe in an XML document");
    /* THE COST (design state § 6): innerHTML set and read over markup with
     * declarative templates allocates what it did before the slice: the
     * numbers are the base tree's, measured with this case. The engine's
     * is pinned where every engine allocation reaches the count; under the
     * target allocator it moves with the heap's growth. */
    dom_script(&f, "globalThis.cost=document.createElement('div');document.body.append(cost);"
                   "globalThis.costMarkup='<p><template shadowrootmode=open><b>r</b></template>l</p><i>t</i>';",
               "members: the innerHTML cost's host");
    size_t binding = dom_attempts, engine = attempts;
    dom_script(&f, "cost.innerHTML=costMarkup;globalThis.costRead=cost.innerHTML;", "members: an innerHTML set and read");
    size_t binding_cost = dom_attempts - binding, engine_cost = attempts - engine;
    if (getenv("MEMBERS_PRINT"))
        printf("MEMBERS html: innerHTML set and read, binding allocations %zu, engine %zu\n", binding_cost, engine_cost);
    check(binding_cost == 2 && (!dom_host_engine_counts_every_allocation || engine_cost == 83),
          "members: innerHTML costs what it did before the HTML family");
    /* getHTML's shadowRoots listed in either order: each root is written
     * (the list is searched, so the order it arrives in must not matter). */
    dom_script(&f, MEMBERS_ASSERT
        "{const h=document.createElement('div'),a=document.createElement('div'),b=document.createElement('div');"
        "h.append(a,b);const ra=a.attachShadow({mode:'open'}),rb=b.attachShadow({mode:'open'});ra.append('1');rb.append('2');"
        "const want='<div><template shadowrootmode=\"open\">1</template></div>"
        "<div><template shadowrootmode=\"open\">2</template></div>';"
        "assert(h.getHTML({shadowRoots:[ra,rb]})===want&&h.getHTML({shadowRoots:[rb,ra]})===want,"
        "'both roots written, listed either way');}",
        "members: getHTML's shadowRoots in either order");
    fixture_free(&f);

    /* With shadow trees off: no ShadowRoot members and no shadowRootMode,
     * and setHTMLUnsafe parses as innerHTML does, the template kept. */
    options.shadow_trees = false;
    f = fixture_new(&options);
    check(f.binding != NULL, "members: a fixture with shadow trees off");
    if (f.binding == NULL) return;
    dom_script(&f, MEMBERS_ASSERT
        "var h=document.createElement('div');"
        "h.setHTMLUnsafe('<p><template shadowrootmode=open><b>r</b></template>l</p>');"
        "var t=h.firstChild.firstChild;"
        "assert(t.localName==='template'&&t.content.firstChild.localName==='b'&&!('shadowRoot' in h.firstChild),"
        "'the template kept');"
        "assert(h.getHTML()===h.innerHTML&&typeof ShadowRoot==='undefined','getHTML is innerHTML');"
        "assert(!('shadowRootMode' in t)&&'shadowRootClonable' in t,'no shadowRootMode');",
        "members: the HTML family with shadow trees off");
    fixture_free(&f);

    /* The receiver adopted into a frame's document while the markup's
     * toString (R3) or the options' sanitizer getter (Z3) runs: the parse
     * is the new owner's. The capture pages' fixture has no frame, so this
     * is the sixth page's step on a parent and its frame; the answer is
     * Chrome 159's for the same step with an iframe's contentDocument. */
    ChildInstallFixture cf;
    if (child_install_open(&cf, OS64_JS_TEARDOWN_FATAL, true)) {
        os64_js_outcome_t out;
        cf.pending = child_install_document();
        os64_dom_child_t child = child_install_attempt(&cf, &out);
        check(child.state == OS64_DOM_CHILD_ACTIVE, "members: a frame for the adopted receiver");
        child_install_unconsumed(&cf.pending, child);
        if (child.state == OS64_DOM_CHILD_ACTIVE) {
            child_install_publish(&cf, child, "C");
            realm_script(cf.parent, MEMBERS_ASSERT
                "function d(n){if(n.nodeType===3)return JSON.stringify(n.data);if(n.nodeType!==1)return n.nodeName;"
                "return n.localName+'['+[...n.childNodes].map(d).join(',')+']';}"
                "function adopted(viaOptions){var fd=C.document;var p=document.createElement('p');"
                "document.body.appendChild(p);var act=()=>fd.body.appendChild(p);"
                "if(viaOptions)p.appendHTMLUnsafe('<b>x</b>',{get sanitizer(){act();return undefined;}});"
                "else p.appendHTMLUnsafe({toString(){act();return '<b>x</b>';}});"
                "var b=p.firstChild;var r='p in frame '+(p.ownerDocument===fd)+' child '+(b?d(b):'none')+"
                "' child owner frame '+(b?b.ownerDocument===fd:'-');p.remove();return r;}"
                "globalThis.adopted=adopted;globalThis.want='p in frame true child b[\"x\"] child owner frame true';",
                "members: the adopted receiver's step");
            realm_script(cf.parent, MEMBERS_ASSERT "var r3=adopted(false);"
                "assert(r3===want,'R3 append, the receiver adopted into a frame document while converting: '+r3);",
                "members: a receiver adopted into a frame's document while its markup converts");
            realm_script(cf.parent, MEMBERS_ASSERT "var z3=adopted(true);"
                "assert(z3===want,'Z3 the same through the sanitizer getter: '+z3);",
                "members: a receiver adopted into a frame's document while its options convert");
        }
    }
    child_install_close(&cf, OS64_JS_TEARDOWN_FATAL);
}

/* Document.parseHTMLUnsafe: the document parser's parse, with scripting
 * off and declarative roots allowed, and a later open() of its document
 * allowing them too. Each answer is Chrome 159's for the same step. */
static void members_parse_html_unsafe_cases(void)
{
    os64_dom_options_t options = os64_dom_default_options();
    options.shadow_trees = true;
    DomFixture f = fixture_new(&options);
    check(f.binding != NULL, "members: a fixture for parseHTMLUnsafe");
    if (f.binding == NULL) return;
    dom_script(&f, MEMBERS_ASSERT
        "var P=Document.parseHTMLUnsafe;"
        "assert(P.length===1&&P.name==='parseHTMLUnsafe','length and name');"
        "assert(P('<p>x').compatMode==='BackCompat'&&P('<!DOCTYPE html><p>x').compatMode==='CSS1Compat',"
        "'a doctype decides the mode, as a whole document parse does');"
        "var d=P('<p>x');"
        "assert(d.URL==='about:blank'&&d.contentType==='text/html'&&d.defaultView===null&&"
        "Object.getPrototypeOf(d)===Object.getPrototypeOf(new DOMParser().parseFromString('','text/html')),"
        "'an HTML document of its own, DOMParser\\'s kind: '+d.URL+' '+d.contentType);"
        "window.ran=0;d=P('<script>window.ran=1<\\/script>');"
        "assert(window.ran===0&&d.scripts.length===1,'a script is kept and never runs');"
        "d=P('<noscript><p>n</p></noscript>');"
        "assert(d.body.innerHTML==='<p>n</p>'&&d.head.innerHTML==='<noscript></noscript>','noscript is markup');"
        "d=P('<head><template shadowrootmode=open><b>h</b></template></head>');"
        "assert(d.head.innerHTML==='<template shadowrootmode=\"open\"><b>h</b></template>',"
        "'a template whose host could not be one stays a template');"
        "d=P('<div id=h><template shadowrootmode=closed shadowrootclonable><i>c</i></template><b>l</b></div>');"
        "assert(d.getElementById('h').shadowRoot===null&&d.getElementById('h').innerHTML==='<b>l</b>',"
        "'a closed root, the template gone');"
        "d=P('<div id=h><template shadowrootmode=open shadowrootserializable><i>c</i></template></div>');"
        "assert(d.body.getHTML({serializableShadowRoots:true})==="
        "'<div id=\"h\"><template shadowrootmode=\"open\" shadowrootserializable=\"\"><i>c</i></template></div>',"
        "'getHTML writes the root back');"
        "d=P('<div id=h><template shadowrootmode=open><div id=k><template shadowrootmode=open>in</template></div>"
        "</template></div>');"
        "assert(d.getElementById('h').shadowRoot.getElementById('k').shadowRoot.innerHTML==='in','a root in a root');"
        "d=P('<div id=h><template shadowrootmode=open>1</template><template shadowrootmode=open>2</template></div>');"
        "assert(d.getElementById('h').shadowRoot.innerHTML==='1'&&"
        "d.getElementById('h').innerHTML==='<template shadowrootmode=\"open\">2</template>','a second template stays one');"
        "throws('TypeError',()=>P());"
        "assert(P(null).body.innerHTML==='null'&&P(5).body.innerHTML==='5'&&P({toString(){return '<b>s</b>'}})"
        ".body.innerHTML==='<b>s</b>','the argument is a string');"
        "assert(P.call(null,'<p>y').body.innerHTML==='<p>y</p>','this is not read');"
        "assert(P('<p>x',{}).body.innerHTML==='<p>x</p>'&&P('<p>x',{sanitizer:undefined}).body.innerHTML==='<p>x</p>',"
        "'options with no sanitizer');"
        "throws('NotSupportedError',()=>P('<p>x',{sanitizer:{}}));"
        "d=P('<div id=h><template shadowrootmode=open>a</template></div>');"
        "var h=document.adoptNode(d.getElementById('h'));"
        "assert(h.shadowRoot!==null&&h.ownerDocument===document,'an adopted host keeps its root');",
        "members: Document.parseHTMLUnsafe");
    /* Its document allows declarative roots for a later open(); a
     * DOMParser document's write keeps its templates. */
    dom_script(&f, MEMBERS_ASSERT
        "function w(d){d.open();d.write('<div id=h><template shadowrootmode=open>w</template></div>');d.close();"
        "var h=d.getElementById('h');return h?(h.shadowRoot?'root:'+h.shadowRoot.innerHTML:'none:'+h.innerHTML):'nohost';}"
        "var a=w(Document.parseHTMLUnsafe('<p>x')),b=w(new DOMParser().parseFromString('<p>x','text/html'));"
        "assert(a==='root:w','parseHTMLUnsafe document written: '+a);"
        "assert(b==='none:<template shadowrootmode=\"open\">w</template>','DOMParser document written: '+b);",
        "members: a parseHTMLUnsafe document's writes make roots, a DOMParser document's do not");
    /* The same after the document's wrapper is gone, reached again through
     * a node it holds. */
    dom_script(&f, "globalThis.kept=Document.parseHTMLUnsafe('<p>x').body;", "members: a parseHTMLUnsafe document left");
    JS_RunGC(f.binding->engine);
    dom_script(&f, MEMBERS_ASSERT
        "var d=kept.ownerDocument;d.open();d.write('<div id=h><template shadowrootmode=open>w</template></div>');"
        "d.close();var h=d.getElementById('h');"
        "assert(h&&h.shadowRoot&&h.shadowRoot.innerHTML==='w','written after its wrapper was collected: '+(h&&h.innerHTML));",
        "members: a parseHTMLUnsafe document's writes make roots after its wrapper is collected");
    /* A definition disabling shadow roots refuses no root in its document,
     * which has no registry. */
    dom_script(&f, MEMBERS_ASSERT
        "customElements.define('x-n',class extends HTMLElement{static disabledFeatures=['shadow']});"
        "var h=Document.parseHTMLUnsafe('<x-n id=h><template shadowrootmode=open>r</template></x-n>').getElementById('h');"
        "assert(h.shadowRoot!==null&&h.innerHTML==='','a definition does not reach it');",
        "members: parseHTMLUnsafe's document has no registry");
    fixture_free(&f);

    /* With shadow trees off it parses and keeps every template. */
    options.shadow_trees = false;
    f = fixture_new(&options);
    check(f.binding != NULL, "members: a parseHTMLUnsafe fixture with shadow trees off");
    if (f.binding == NULL) return;
    dom_script(&f, MEMBERS_ASSERT
        "var d=Document.parseHTMLUnsafe('<div id=h><template shadowrootmode=open>r</template></div>');"
        "assert(d.getElementById('h').firstChild.localName==='template'&&!('shadowRoot' in d.getElementById('h')),"
        "'the template kept');",
        "members: parseHTMLUnsafe with shadow trees off");
    fixture_free(&f);
}

static void members_html_cases(void)
{
    members_html_capture_cases();
    members_html_own_cases();
    members_parse_html_unsafe_cases();
}
