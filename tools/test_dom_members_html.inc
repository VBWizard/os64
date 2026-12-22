/* THE HTML FAMILY (MEMBERS.md's HTML family slice): getHTML, setHTMLUnsafe
 * and the Unsafe partial updates on Element, CharacterData and ShadowRoot,
 * with the fragment parser's declarative shadow roots. The capture pages
 * (tools/members/html_dsd.js) run page by page, each on a fixture of its
 * own with shadow trees on, and their lines are compared with Chrome 159's
 * (tools/members/chrome159_html_dsd.txt) line for line. A thrown exception
 * is compared by its name: the message is each engine's own words.
 * kHtmlDiffer lists the lines yonder answers otherwise, by their test's
 * name, each with its reason; a listed line that agrees fails, so the list
 * cannot go stale. MEMBERS_PRINT=1 prints yonder's lines. */

#define HTML_PARSE_UNSAFE "Document.parseHTMLUnsafe is left out (MEMBERS.md's HTML family slice)"
#define HTML_SANITIZER "a sanitizer other than undefined throws NotSupportedError: yonder has no Sanitizer (DEBTS.md)"
#define HTML_MANUAL "manual slot assignment is not built: attachShadow refuses it and a declarative template makes a named root (DEBTS.md)"
#define HTML_RECORDS "a replace all is several mutation records, not one (DEBTS.md)"
#define HTML_UPGRADE "a defined custom element a fragment parse makes is upgraded only when connected (DEBTS.md)"
static const struct { const char *test, *reason; } kHtmlDiffer[] = {
    {"lengths", HTML_PARSE_UNSAFE},
    {"F5 parseHTMLUnsafe", HTML_PARSE_UNSAFE},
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
    {"Q1 reflections", "shadowRootMode is held back (MEMBERS.md difference 19)"},
    {"L3 detached context: upgrade?", HTML_UPGRADE},
    {"L5 innerHTML detached upgrade", HTML_UPGRADE},
    {"W7 declarative root focus delegate", "delegatesFocus is reported, and focus is not delegated, for any root (DEBTS.md)"},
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
 * document's markup; and the cost the slice adds to innerHTML. */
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
    fixture_free(&f);

    /* With shadow trees off: no ShadowRoot members, and setHTMLUnsafe
     * parses as innerHTML does, the template kept. */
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
        "assert(h.getHTML()===h.innerHTML&&typeof ShadowRoot==='undefined','getHTML is innerHTML');",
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

static void members_html_cases(void)
{
    members_html_capture_cases();
    members_html_own_cases();
}
