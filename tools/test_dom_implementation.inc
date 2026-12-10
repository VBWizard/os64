/* DOMIMPLEMENTATION AND THE DOCUMENTS IT MAKES (libdom/implementation.c;
 * LIBDOM.md § Documents of their own): a case per sentence of the
 * contract. document.implementation and its interface; createHTMLDocument's
 * tree, titled and not; jQuery's feature test, verbatim; a node made in a
 * new document adopted into the page and found there; which document a
 * node belongs to through every way it can be made, moved, taken out and
 * copied; what a document with no window cannot do (location, cookies,
 * defaultView, write, navigation, submission, focus, its scripts and its
 * handler attributes); createDocument and createDocumentType with their
 * refusals; hasFeature; the receivers; every allocation the binding
 * makes failed in turn; and the two jQuerys the kept corpus carries,
 * whole and unedited, booting. */

#define IMPL_ASSERT STORAGE_ASSERT

/* A file's bytes, the harness's malloc; NULL when it cannot be read. */
static char *implementation_file(const char *path, size_t *length)
{
    FILE *file = fopen(path, "rb");
    if (file == NULL) return NULL;
    char *text = NULL;
    size_t cap = 0, n = 0;
    for (;;) {
        if (n + 1 >= cap) {
            cap = cap ? cap * 2 : 65536;
            text = realloc(text, cap);
            if (text == NULL) abort();
        }
        size_t got = fread(text + n, 1, cap - n - 1, file);
        if (got == 0) break;
        n += got;
    }
    bool failed = ferror(file) != 0;
    fclose(file);
    if (failed) { free(text); return NULL; }
    text[n] = '\0';
    *length = n;
    return text;
}

/* A library run whole in a page of the classic fixture, then `after`,
 * which holds it to what booting means. The page's engine takes a source
 * of a megabyte, as a page's does in yonder. `moved` is the message it
 * died with before, said by name when it dies with it again. */
static void implementation_library(const char *path, const char *after, const char *what,
                                   const char *moved)
{
    size_t length = 0;
    char *source = implementation_file(path, &length);
    char line[256];
    snprintf(line, sizeof(line), "%s: the file reads", what);
    check(source != NULL, line);
    if (source == NULL) return;
    DomFixture f = fixture_base(0, 0, 0);
    os64_js_destroy(f.runtime);
    os64_js_config_t config = fixture_config();
    config.limits.source_bytes = 1024 * 1024;
    f.runtime = create_fixture(&config);
    os64_js_outcome_t outcome;
    f.binding = os64_dom_create(f.runtime, f.document, f.state, NULL, &outcome);
    if (!fixture_ready(&f)) { free(source); return; }
    os64_js_status_t result = os64_js_run(f.runtime, source, length, path, &outcome);
    if (moved != NULL) {
        snprintf(line, sizeof(line), "%s: no longer stops at \"%s\"", what, moved);
        check(result == OS64_JS_OK || strstr(outcome.message, moved) == NULL, line);
    }
    if (result != OS64_JS_OK)
        fprintf(stderr, "%s: status=%d message=%s\n%s\n", what, result, outcome.message, outcome.stack_trace);
    snprintf(line, sizeof(line), "%s: the library runs to its end", what);
    check(result == OS64_JS_OK, line);
    snprintf(line, sizeof(line), "%s: it works", what);
    if (result == OS64_JS_OK) dom_script(&f, after, line);
    free(source);
    fixture_free(&f);
}

/* What booting means for either jQuery: it is on window, it selects, it
 * parses markup into nodes the page then holds, and an event bound through
 * it is heard. */
#define JQUERY_WORKS IMPL_ASSERT \
    "assert(typeof jQuery==='function'&&window.$===jQuery,'on window');" \
    "assert($('#box p').length===2&&$('#one').text()==='one','selects');" \
    "var made=$('<p class=made>new</p>');made.appendTo('#box');" \
    "assert(document.querySelectorAll('#box .made').length===1,'parses and appends');" \
    "var parsed=$.parseHTML('<b id=parsed>x</b><script>window.ran=1</'+'script>');" \
    "assert(parsed.length===1&&parsed[0].nodeName==='B','parseHTML leaves its scripts out');" \
    "$('#box').append(parsed);assert(document.getElementById('parsed')===parsed[0],'the parsed node is the page\\'s');" \
    "assert(window.ran===undefined,'no script ran');" \
    "var heard=0;$('#two').on('click',function(){heard++});$('#two').trigger('click');" \
    "assert(heard===1,'an event is heard');" \
    "assert($('#field').val()==='default','a value');"

/* jQuery 1.12's support probes set an input's type and then its checked
 * (`c.type="checkbox",c.checked=!0`): with no `type` the input stayed a
 * text input and libpage refused its checkedness. Past that, the library
 * reads `e.attributes[name].expando` (its focusin probe), which died while
 * the binding had no `attributes` (attr.c builds it). The library is held
 * to booting whole, which is past both. */
#define JQUERY_1_ATTRIBUTES "cannot read property of undefined"
#define JQUERY_1_WORKS "assert(jQuery.support.appendChecked===true&&jQuery.support.checkClone===true," \
    "'support.appendChecked');assert(jQuery.support.focusin===false,'the focusin probe read attributes');"

static void implementation_jquery_cases(void)
{
    implementation_library("tools/fixtures/jquery-3.5.1.js", JQUERY_WORKS
        "assert(jQuery.fn.jquery==='3.5.1');"
        /* the feature test the library ran at load */
        "assert(jQuery.support.createHTMLDocument===true,'support.createHTMLDocument');",
        "jQuery 3.5.1", "createHTMLDocument");
    implementation_library("tools/fixtures/jquery-1.12.4.js", JQUERY_WORKS
        "assert(jQuery.fn.jquery==='1.12.4');" JQUERY_1_WORKS, "jQuery 1.12.4", JQUERY_1_ATTRIBUTES);
    /* The corpus's own build is not in the tree (it carries the vendor's
     * additions to the library); it is run when the harness is told where
     * a copy is, and said to be skipped when not. */
    const char *aem = getenv("OS64_JQUERY_AEM");
    if (aem != NULL && *aem != '\0')
        implementation_library(aem, JQUERY_WORKS "assert(jQuery.fn.jquery==='1.12.4-aem');" JQUERY_1_WORKS,
                               "jQuery 1.12.4-aem", JQUERY_1_ATTRIBUTES);
    else
        printf("DOM implementation: jQuery 1.12.4-aem skipped: OS64_JQUERY_AEM names no copy of it\n");
}

static void implementation_shape_cases(void)
{
    DomFixture f = fixture_new(NULL);
    if (!fixture_ready(&f)) return;
    dom_script(&f, IMPL_ASSERT
        "var i=document.implementation;assert(i===document.implementation,'[SameObject]');"
        "assert(i instanceof DOMImplementation&&Object.getPrototypeOf(i)===DOMImplementation.prototype);"
        "throws('TypeError',()=>new DOMImplementation());"
        "assert(Object.prototype.toString.call(i)==='[object DOMImplementation]');"
        "var d=i.createHTMLDocument('t');assert(d.implementation!==i&&d.implementation===d.implementation,"
        "'one per document');"
        "assert(i.hasFeature()===true&&i.hasFeature('Core','9')===true,'hasFeature answers true');"
        "var p=DOMImplementation.prototype;"
        "for(const k of ['createHTMLDocument','createDocument','createDocumentType','hasFeature'])"
        "throws('TypeError',()=>p[k].call({}));"
        "throws('TypeError',()=>p.createHTMLDocument.call(document));"
        "var g=Object.getOwnPropertyDescriptor(Document.prototype,'implementation').get;"
        "throws('TypeError',()=>g.call(document.body));"
        "assert(p.createDocumentType.length===3&&p.createDocument.length===2&&p.createHTMLDocument.length===0);",
        "implementation: the object and its interface");
    dom_script(&f, IMPL_ASSERT
        "var t=document.doctype;assert(t===document.firstChild&&t instanceof DocumentType&&t.nodeType===10);"
        "assert(t.name==='html'&&t.publicId===''&&t.systemId===''&&t.nodeName==='html'&&t.nodeValue===null);"
        "assert(typeof t.remove==='function'&&typeof t.before==='function'&&t.nextElementSibling===undefined);"
        "var n=Object.getOwnPropertyDescriptor(DocumentType.prototype,'name').get;"
        "throws('TypeError',()=>n.call(document.body));"
        "assert(Object.prototype.toString.call(t)==='[object DocumentType]');",
        "implementation: the window's doctype and DocumentType");
    fixture_free(&f);

    os64_dom_options_t options = os64_dom_default_options();
    options.modern = false;
    f = fixture_new(&options);
    if (!fixture_ready(&f)) return;
    dom_script(&f, IMPL_ASSERT
        "assert(typeof DOMImplementation==='undefined'&&typeof DocumentType==='undefined');"
        "var d=document.implementation.createHTMLDocument('t');assert(d.body.nodeName==='BODY');"
        "assert(document.doctype.name==='html');",
        "implementation: with the switch off, the classic surface and no interface objects");
    fixture_free(&f);
}

static void implementation_html_document_cases(void)
{
    DomFixture f = fixture_new(NULL);
    if (!fixture_ready(&f)) return;
    dom_script(&f, IMPL_ASSERT
        "var d=document.implementation.createHTMLDocument('the title');"
        "assert(d instanceof Document&&d.nodeType===9&&d.childNodes.length===2&&d.ownerDocument===null);"
        "assert(d.doctype===d.firstChild&&d.doctype.name==='html'&&d.doctype.publicId===''&&d.doctype.systemId==='');"
        "var h=d.documentElement;assert(h===d.lastChild&&h.nodeName==='HTML'&&h.childNodes.length===2);"
        "assert(d.head===h.firstChild&&d.body===h.lastChild&&d.head.nodeName==='HEAD'&&d.body.nodeName==='BODY');"
        "assert(d.head.childNodes.length===1&&d.head.firstChild.nodeName==='TITLE');"
        "assert(d.head.firstChild.firstChild.data==='the title'&&d.body.childNodes.length===0);"
        "assert(d.body.ownerDocument===d&&d.doctype.ownerDocument===d,'its nodes are its own');"
        "assert(d!==document&&document.body!==d.body,'a new document, not the window\\'s');",
        "createHTMLDocument: the document with a title");
    dom_script(&f, IMPL_ASSERT
        "var d=document.implementation.createHTMLDocument();"
        "assert(d.head.childNodes.length===0,'no title asked for, no title element');"
        "d=document.implementation.createHTMLDocument(undefined);assert(d.head.childNodes.length===0);"
        "d=document.implementation.createHTMLDocument('');"
        "assert(d.head.childNodes.length===1&&d.head.firstChild.childNodes.length===1&&"
        "d.head.firstChild.firstChild.data==='','the empty title is a title');"
        "d=document.implementation.createHTMLDocument(null);assert(d.head.firstChild.textContent==='null');"
        "d=document.implementation.createHTMLDocument({toString(){return 'made'}});"
        "assert(d.head.firstChild.textContent==='made');",
        "createHTMLDocument: no title, an empty one, and converted ones");
    /* jQuery 3's support.createHTMLDocument, as the library writes it. */
    dom_script(&f, IMPL_ASSERT
        "var body=document.implementation.createHTMLDocument('').body;"
        "body.innerHTML='<form></form><form></form>';"
        "assert(body.childNodes.length===2,'jQuery\\'s feature test');",
        "createHTMLDocument: jQuery's feature test, verbatim");
    dom_script(&f, IMPL_ASSERT
        "var d=document.implementation.createHTMLDocument('');"
        "var made=d.createElement('DIV');assert(made.nodeName==='DIV'&&made.ownerDocument===d,'createElement folds');"
        "var text=d.createTextNode('words');made.appendChild(text);d.body.appendChild(made);"
        "made.id='there';made.expando=7;var heard=0;made.addEventListener('click',()=>heard++);"
        "assert(d.querySelector('#there')===made&&document.querySelector('#there')===null);"
        "d.body.innerHTML='<p class=k>a</p><p class=k>b</p>';"
        "assert(d.querySelectorAll('.k').length===2&&d.getElementsByTagName('p').length===2);"
        "assert(made.parentNode===null&&made.ownerDocument===d,'taken out by innerHTML, still the new document\\'s');"
        "document.body.appendChild(made);"
        "assert(made.ownerDocument===document&&text.ownerDocument===document,'adopted with its subtree');"
        "assert(document.querySelector('#there')===made&&document.getElementById('there')===made,"
        "'the page\\'s queries find it');"
        "assert(made.expando===7&&made.textContent==='words','the same object');"
        "made.click();assert(heard===1,'its listener moved with it');",
        "createHTMLDocument: a node made there, adopted into the page and read back");
    fixture_free(&f);
}

/* Which document a node belongs to (DOM § 4.4, "node document"), through
 * each way a node is made, moved, taken out and copied. */
static void implementation_owner_cases(void)
{
    DomFixture f = fixture_new(NULL);
    if (!fixture_ready(&f)) return;
    dom_script(&f, IMPL_ASSERT
        "var d=document.implementation.createHTMLDocument('');"
        "assert(d.createComment('c').ownerDocument===d&&d.createTextNode('t').ownerDocument===d&&"
        "d.createDocumentFragment().ownerDocument===d,'made there');"
        "var p=document.getElementById('one');d.body.appendChild(p);"
        "assert(p.ownerDocument===d&&p.firstChild.ownerDocument===d,'the window\\'s node moved there');"
        "p.remove();assert(p.ownerDocument===d,'and taken out, still there');"
        "document.body.appendChild(p);assert(p.ownerDocument===document);"
        "document.body.removeChild(p);assert(p.ownerDocument===document,'taken out of the page, the page\\'s');"
        "var s=d.createElement('s');d.body.appendChild(s);s.appendChild(d.createTextNode('a'));"
        "var merged=document.createTextNode('b'),empty=document.createTextNode('');"
        "s.appendChild(merged);s.appendChild(empty);"
        "s.normalize();assert(merged.parentNode===null&&empty.parentNode===null&&s.firstChild.data==='ab');"
        "assert(merged.ownerDocument===d&&empty.ownerDocument===d,'taken out by normalize, still there');"
        "var tail=s.firstChild.splitText(1);assert(tail.ownerDocument===d&&tail.parentNode===s,'split there');"
        "var q=d.createElement('q');var r=d.createElement('r');q.appendChild(r);"
        "assert(r.ownerDocument===d,'under a node made there');"
        "var copy=q.cloneNode(true);assert(copy.ownerDocument===d&&copy.firstChild.ownerDocument===d,'a copy');"
        "d.body.appendChild(q);var old=d.body.replaceChild(d.createElement('x'),q);"
        "assert(old===q&&q.ownerDocument===d,'replaced out');"
        "var e=document.createElement('e');d.body.append(e);e.replaceWith(document.createElement('y'));"
        "assert(e.ownerDocument===d,'replaced with replaceWith');"
        "var kids=d.createElement('div');d.body.appendChild(kids);var kid=d.createElement('i');kids.appendChild(kid);"
        "kids.textContent='';assert(kid.ownerDocument===d,'taken out by textContent');"
        "var f2=d.createDocumentFragment();var g=d.createElement('g');f2.appendChild(g);document.body.appendChild(f2);"
        "assert(g.ownerDocument===document&&f2.ownerDocument===d,'a fragment\\'s children, not the fragment, are adopted');"
        "assert(document.ownerDocument===null&&d.ownerDocument===null);"
        /* Native metadata survives detachment even without a root wrapper. */
        "d.body.innerHTML='<div><b id=deep>x</b></div>';var deep=d.getElementById('deep');"
        "assert(deep.ownerDocument===d);d.body.innerHTML='';"
        "assert(deep.parentNode.parentNode===null&&deep.ownerDocument===d,'an unwrapped root retains its Document');",
        "ownerDocument through creation, moves, removals, replacements and copies");
    fixture_free(&f);
}

/* importNode and adoptNode (DOM § 4.5): a copy in the receiver's document,
 * shallow unless `deep` converts to true, the original left where it was;
 * the node itself moved, out of its parent, with its descendants and its
 * Attrs; an Attr either way; and the refusals. */
static void implementation_import_adopt_cases(void)
{
    DomFixture f = fixture_new(NULL);
    if (!fixture_ready(&f)) return;
    dom_script(&f, IMPL_ASSERT
        "var d=document.implementation.createHTMLDocument('');"
        "var div=d.body.appendChild(d.createElement('div'));div.appendChild(d.createElement('span'));"
        "var shallow=[document.importNode(div),document.importNode(div,undefined),document.importNode(div,false),"
        "document.importNode(div,0)];"
        "assert(shallow.every(c=>c.ownerDocument===document&&c.firstChild===null&&c!==div),'shallow');"
        "var deep=document.importNode(div,'yes');"
        "assert(deep.ownerDocument===document&&deep.firstChild.ownerDocument===document,'deep');"
        "assert(div.parentNode===d.body&&div.ownerDocument===d&&div.firstChild.ownerDocument===d,'the original stays');"
        "var t=document.createElement('template');t.innerHTML='<p id=x><b>y</b></p>text';"
        "var got=document.importNode(t.content,true);"
        "assert(got.nodeType===11&&got.ownerDocument===document&&got.firstChild.id==='x'&&"
        "got.firstChild.firstChild.textContent==='y'&&got.lastChild.data==='text','a template\\'s contents');"
        "assert(t.content.childNodes.length===2,'the template keeps its contents');"
        "var a=d.createAttributeNS('http://example.com/','p:name');a.value='value';var ia=document.importNode(a);"
        "assert(ia!==a&&ia.prefix==='p'&&ia.namespaceURI==='http://example.com/'&&ia.localName==='name'&&"
        "ia.value==='value'&&ia.ownerElement===null&&ia.ownerDocument===document&&a.ownerDocument===d,'an Attr');"
        "d.body.setAttribute('k','on');var on=d.body.getAttributeNode('k'),io=document.importNode(on);"
        "assert(io.value==='on'&&io.ownerElement===null&&io.ownerDocument===document&&on.ownerElement===d.body,"
        "'an Attr on an element, copied');"
        "throws('NotSupportedError',()=>document.importNode(d));"
        "throws('TypeError',()=>document.importNode({}));throws('TypeError',()=>document.importNode());"
        "throws('TypeError',()=>document.importNode.call(document.body,div));"
        /* adoptNode */
        "var y=d.createElement('y');y.setAttribute('data-a','1');var ya=y.getAttributeNode('data-a');"
        "y.appendChild(d.createTextNode('t'));d.body.appendChild(y);"
        "assert(document.adoptNode(y)===y&&y.parentNode===null&&y.ownerDocument===document&&"
        "y.firstChild.ownerDocument===document,'moved out of its parent');"
        "assert(y.getAttributeNode('data-a')===ya&&ya.ownerDocument===document,'its Attrs with it');"
        "document.body.appendChild(y);assert(y.ownerDocument===document&&y.parentNode===document.body);"
        "assert(document.adoptNode(y)===y&&y.parentNode===null&&y.ownerDocument===document,'the same document');"
        "var dt=document.doctype;assert(document.adoptNode(dt)===dt&&dt.parentNode===null&&"
        "dt.ownerDocument===document&&document.doctype===null,'a doctype');document.insertBefore(dt,document.firstChild);"
        "var on=document.createElement('i');on.setAttribute('k','v');var at=on.getAttributeNode('k');"
        "assert(d.adoptNode(at)===at&&at.ownerElement===null&&!on.hasAttribute('k')&&at.value==='v'&&"
        "at.ownerDocument===d,'an Attr on an element comes off it');"
        "var free=document.createAttribute('f');assert(d.adoptNode(free)===free&&free.ownerDocument===d);"
        "throws('NotSupportedError',()=>document.adoptNode(d));throws('NotSupportedError',()=>d.adoptNode(document));"
        "throws('TypeError',()=>document.adoptNode('x'));"
        "throws('TypeError',()=>document.adoptNode.call(y,y));",
        "importNode and adoptNode: copies, moves, Attrs and refusals");
    fixture_free(&f);
}

/* A document with no window: everything that would reach the host or the
 * page's parser does nothing, or says why not. Its writes go to a parser of
 * its own (test_dom_made_write.inc has those cases). */
static void implementation_windowless_cases(void)
{
    DomFixture f = event_fixture(event_html, "http://fixture.test/dir/page.html");
    if (!fixture_ready(&f)) return;
    os64_dom_cookies_t cookies = {cookie_get, cookie_set, NULL, NULL};
    os64_dom_set_cookies(f.binding, &cookies);
    cookie_heard[0] = 0;
    write_answer = OS64_HTML_OK;
    dom_script(&f, IMPL_ASSERT
        "var d=document.implementation.createHTMLDocument('');globalThis.d=d;"
        "assert(d.location===null&&document.location===location,'no location');"
        "throws('TypeError',()=>{d.location='http://fixture.test/'});"
        "assert(d.cookie===''&&document.cookie==='a=1; b=2','cookie-averse');d.cookie='z=9';"
        "d.write('<p id=w>');assert(d.getElementById('w')!==null&&d.readyState==='loading','a write opens it');"
        "assert(d.close()===undefined&&d.readyState==='complete','close ends it');"
        "assert(d.defaultView===null&&document.defaultView===window,'no window for defaultView');"
        "assert(d.scrollingElement===d.documentElement,'its root scrolls');",
        "windowless: location, cookies, the parser and its view");
    check(cookie_heard[0] == 0, "windowless: a cookie set reaches no provider");
    check(writes == 0, "windowless: a write reaches no host parser");
    os64_dom_navigation_t ask;
    dom_script(&f, IMPL_ASSERT
        "d.body.innerHTML='<a id=far href=\"/far\">x</a><form id=f action=/send><input id=i>"
        "<button id=b>go</button></form>';"
        "var clicked=0;d.getElementById('far').addEventListener('click',()=>clicked++);"
        "d.getElementById('far').click();assert(clicked===1,'the click is an event');"
        "d.getElementById('b').click();d.getElementById('f').submit();d.getElementById('f').requestSubmit();"
        "d.getElementById('i').focus();d.getElementById('i').blur();",
        "windowless: a link, a form and focus");
    check(!os64_dom_take_navigation(f.binding, &ask), "windowless: no navigation or submission is asked for");
    check(activations == 0, "windowless: no focus or blur reaches the host");
    dom_script(&f, IMPL_ASSERT
        "d.body.innerHTML='<p id=h onclick=\"window.handled=1\">h</p>';var h=d.getElementById('h');"
        "assert(h.onclick===null,'a handler attribute is not compiled');h.click();assert(window.handled===undefined);"
        "document.body.appendChild(h);assert(typeof h.onclick==='function');h.click();assert(window.handled===1,"
        "'until the element is the window\\'s');",
        "windowless: handler attributes");
    connected_count = 0;
    dom_script(&f, IMPL_ASSERT
        "d.body.innerHTML='<script>window.parsedRan=1</'+'script>';"
        "var s=d.createElement('script');s.textContent='window.madeRan=1';d.body.appendChild(s);"
        "document.body.appendChild(d.body.firstChild);document.body.appendChild(s);"
        "var fresh=d.createElement('script');fresh.textContent='window.freshRan=1';document.body.appendChild(fresh);",
        "windowless: scripts set into it, connected to it, then moved into the page");
    check(connected_count == 1, "windowless: only the script first connected to the page is handed to the host");
    connected_count = 0;
    dom_script(&f, IMPL_ASSERT
        "var pd=new DOMParser().parseFromString('<script>window.parsedDocRan=1</'+'script>','text/html');"
        "document.body.appendChild(pd.querySelector('script'));",
        "DOMParser: its document's script moved into the page");
    check(connected_count == 0, "DOMParser: a parsed document's script is born started, never handed to the host");
    fixture_free(&f);
}

/* A body's window-reflecting handlers (onload, onfocus, onblur) are
 * window's only for the window's body (HTML § 8.1.8.1, "determining the
 * target of an event handler"); a new document's body has none. */
static void implementation_reflection_cases(void)
{
    DomFixture f = fixture_new(NULL);
    if (!fixture_ready(&f)) return;
    dom_script(&f, IMPL_ASSERT
        "var mine=function(){};window.onload=mine;assert(document.body.onload===mine,'the window\\'s body reflects');"
        "var z=document.implementation.createHTMLDocument('');"
        "assert(z.body.onload===null,'a new document\\'s body reads null');"
        "z.body.onload=function(){};assert(window.onload===mine&&z.body.onload===null,'and an assignment changes nothing');"
        "z.body.setAttribute('onload','window.hijacked=1');z.body.setAttribute('onfocus','window.hijacked=1');"
        "assert(window.onload===mine&&window.onfocus===null,'nor does its attribute');"
        "var r=document.implementation.createHTMLDocument('').createElement('frameset');r.onblur=function(){};"
        "assert(r.onblur===null&&window.onblur===null,'a frameset of its own neither');"
        "z.body.onclick=function(){};assert(typeof z.body.onclick==='function','a handler that does not reflect is its own');",
        "reflected handlers: only the window's body reaches window");
    fixture_free(&f);
}

/* DOM's connected is any document's tree; running a script asks for the
 * window's (internal.h's two kinds of connected). */
static void implementation_connected_cases(void)
{
    DomFixture f = fixture_new(NULL);
    if (!fixture_ready(&f)) return;
    dom_script(&f, IMPL_ASSERT
        "var d=document.implementation.createHTMLDocument('');"
        "assert(d.body.isConnected===true&&document.body.isConnected===true,'in a document, any document');"
        "assert(d.createElement('p').isConnected===false&&document.createElement('p').isConnected===false);"
        "d.body.innerHTML='<form id=f></form><input id=i form=f><input id=j form=nothing>';"
        "var form=d.getElementById('f');"
        "assert(form.elements.length===1&&form.elements[0]===d.getElementById('i'),"
        "'a form attribute names a form in its own document\\'s tree');"
        "document.body.appendChild(d.getElementById('i'));assert(form.elements.length===0,'and only there');",
        "connected: isConnected and a form attribute in a document of its own");
    /* Scripting is the page's (the fixture's options have it on), and off
     * for a node of a document with no window: noscript's contents are
     * markup there, and text in the page. */
    dom_script(&f, IMPL_ASSERT
        "var z=document.implementation.createHTMLDocument('');"
        "z.body.innerHTML='<noscript><b>x</b></noscript>';"
        "assert(z.body.firstChild.firstChild.nodeType===1,'innerHTML in a document of its own: markup');"
        "assert(z.body.innerHTML==='<noscript><b>x</b></noscript>','and serialized as markup');"
        "z.body.firstChild.insertAdjacentHTML('afterend','<noscript><i>y</i></noscript>');"
        "assert(z.body.lastChild.firstChild.nodeType===1,'insertAdjacentHTML there: markup');"
        "var e=document.getElementById('box');e.innerHTML='<noscript><b>x</b></noscript>';"
        "assert(e.firstChild.firstChild.nodeType===3,'in the page: text');",
        "scripting: a document with no window parses noscript as markup");
    fixture_free(&f);
}

static void implementation_document_cases(void)
{
    DomFixture f = fixture_new(NULL);
    if (!fixture_ready(&f)) return;
    dom_script(&f, IMPL_ASSERT
        "var I=document.implementation,HTML='http://www.w3.org/1999/xhtml',SVG='http://www.w3.org/2000/svg';"
        "var e=I.createDocument(null,'');assert(e instanceof Document&&e.childNodes.length===0&&e.documentElement===null);"
        "assert(I.createDocument('','',null).childNodes.length===0&&I.createDocument(null,null).childNodes.length===0);"
        "var x=I.createDocument(HTML,'html');assert(x.documentElement.nodeName==='html'&&x.childNodes.length===1,"
        "'an XHTML document keeps its HTML elements\\' names as written');"
        "assert(x.documentElement.ownerDocument===x,'its root is its own');"
        "var t=I.createDocumentType('svg','-//W3C//DTD SVG 1.1//EN','http://www.w3.org/Graphics/SVG/1.1/DTD/svg11.dtd');"
        "var s=I.createDocument(SVG,'svg',t);"
        "assert(s.firstChild===t&&s.doctype===t&&s.documentElement.nodeName==='svg'&&t.ownerDocument===s);"
        "assert(s.head===null&&s.body===null&&s.location===null,'an SVG document has no head or body');"
        "assert(I.createDocument(HTML,'template').documentElement.nodeName==='template');",
        "createDocument: with no root, a root, and a doctype before it");
    dom_script(&f, IMPL_ASSERT
        "var I=document.implementation,HTML='http://www.w3.org/1999/xhtml',SVG='http://www.w3.org/2000/svg';"
        "var x=I.createDocument(HTML,'');var kept=x.createElement('DiV');"
        "assert(kept.outerHTML.indexOf('<DiV')===0,'an XML document keeps the case');"
        "var g=I.createDocument(SVG,'').createElement('g');assert(g.namespaceURI===null&&g.localName==='g','an SVG document\\'s createElement makes no namespace');"
        "var n=I.createDocument(null,'').createElement('Root');assert(n.namespaceURI===null&&n.tagName==='Root'&&n.prefix===null,"
        "'an XML document\\'s, the case kept');"
        "assert(I.createDocument(null,'root').documentElement.namespaceURI===null,'createDocument in no namespace');"
        "var o=I.createDocument('urn:other','p:root').documentElement;"
        "assert(o.namespaceURI==='urn:other'&&o.prefix==='p'&&o.localName==='root'&&o.tagName==='p:root','another namespace, a prefix');"
        "var q=document.createElementNS(SVG,'s:rect');assert(q.prefix==='s'&&q.localName==='rect'&&q.tagName==='s:rect','a prefixed SVG element');"
        "var h=document.createElementNS(HTML,'h:div');assert(h.prefix==='h'&&h.tagName==='H:DIV'&&h instanceof HTMLDivElement,'a prefixed HTML element');"
        "assert(document.createElementNS(null,'free').namespaceURI===null,'createElementNS in no namespace');"
        "throws('NamespaceError',()=>I.createDocument(null,'a:b'));"
        "throws('NamespaceError',()=>I.createDocument(HTML,'xml:b'));"
        "throws('NamespaceError',()=>I.createDocument(HTML,'xmlns'));"
        "throws('NamespaceError',()=>I.createDocument('http://www.w3.org/2000/xmlns/','a'));"
        "throws('InvalidCharacterError',()=>I.createDocument(HTML,'1a'));"
        "throws('InvalidCharacterError',()=>I.createDocument(HTML,':a'));"
        "throws('InvalidCharacterError',()=>I.createDocument(HTML,'a b'));"
        "throws('TypeError',()=>I.createDocument(HTML,'html',document.body));"
        "throws('TypeError',()=>I.createDocument(HTML));"
        "assert(I.createDocument(SVG,'svg:svg').documentElement.nodeName==='svg:svg','a prefix');"
        /* the standard's split at the first colon, as WPT's createElementNS
         * table at the pin has it: not XML's QName */
        "for(const ok of ['0:a','f:o:o','prefix::local','a:_','\u037E:a'])"
        "assert(I.createDocument(SVG,ok).documentElement.nodeName===ok,ok);"
        "for(const bad of ['a:0','foo:',':foo','namespaceURI:{','a: b'])"
        "throws('InvalidCharacterError',()=>I.createDocument(SVG,bad));",
        "createDocument: the XML document's createElement, and the refusals");
    dom_script(&f, IMPL_ASSERT
        "var I=document.implementation;var d=I.createHTMLDocument('');"
        "var t=d.implementation.createDocumentType('x.y','pub','sys');"
        "assert(t.name==='x.y'&&t.publicId==='pub'&&t.systemId==='sys'&&t.nodeType===10&&t.ownerDocument===d);"
        "assert(I.createDocumentType('','','').name===''&&I.createDocumentType('a','','').ownerDocument===document);"
        "throws('InvalidCharacterError',()=>I.createDocumentType('a b','',''));"
        "throws('InvalidCharacterError',()=>I.createDocumentType('a>','',''));"
        "throws('InvalidCharacterError',()=>I.createDocumentType('a\\0','',''));"
        "throws('InvalidCharacterError',()=>I.createDocumentType('\\t','',''));"
        "throws('TypeError',()=>I.createDocumentType('a',''));"
        "var o=I.createDocument(null,'',t);assert(o.doctype===t&&t.ownerDocument===o,'moved into another');"
        "t.remove();assert(o.doctype===null&&t.ownerDocument===o);"
        "var w=document.doctype;var moved=I.createDocument(null,'',w);"
        "assert(moved.doctype===w&&document.doctype===null&&w.ownerDocument===moved,'even the window\\'s');",
        "createDocumentType: its strings, its document, its refusals, and moving one");
    fixture_free(&f);
}

/* The page's arena running out under createHTMLDocument and
 * createDocument is refused by its name, whichever node's creation it
 * stops at: the status is read after the call that wrote it. */
static void implementation_arena_cases(void)
{
    static const char *const kMakers[] = {
        "document.implementation.createHTMLDocument('a title')",
        "document.implementation.createDocument('http://www.w3.org/1999/xhtml','html')",
    };
    for (size_t m = 0; m < sizeof(kMakers) / sizeof(kMakers[0]); m++) {
        DomFixture f = fixture_base(24 * 1024, 0, 0);
        if (f.runtime == NULL || f.state == NULL) return;
        os64_js_outcome_t outcome;
        f.binding = os64_dom_create(f.runtime, f.document, f.state, NULL, &outcome);
        if (!fixture_ready(&f)) return;
        char source[512];
        snprintf(source, sizeof(source), IMPL_ASSERT
                 "var name='none';for(var i=0;i<100000;i++){try{%s}catch(e){name=e.name;break}}"
                 "assert(name==='QuotaExceededError','the arena refusal: '+name);", kMakers[m]);
        dom_script(&f, source, "arena: a document made past the page's arena is QuotaExceededError");
        fixture_free(&f);
    }
}

/* Every allocation each operation makes, the binding's own and the
 * engine's, failed in turn (test_dom_storage.inc's sweeps). */
static void implementation_allocation_cases(void)
{
    static const char *const kOperations[] = {
        "document.implementation",
        "document.implementation.createHTMLDocument('t')",
        "document.implementation.createHTMLDocument()",
        "document.implementation.createDocument('http://www.w3.org/2000/svg','svg',"
        "document.implementation.createDocumentType('svg','p','s'))",
        "document.implementation.createHTMLDocument('').body.innerHTML='<form></form><form></form>'",
        "var d=document.implementation.createHTMLDocument('');document.body.appendChild(d.createElement('p'))",
        "var d=document.implementation.createHTMLDocument('');var p=d.createElement('p');d.body.appendChild(p);"
        "p.remove();p.ownerDocument;p.cloneNode(true)",
        "var t=document.createElement('template');t.innerHTML='<p><b>x</b></p>';document.importNode(t.content,true)",
        "var d=document.implementation.createHTMLDocument('');var p=d.createElement('p');d.body.appendChild(p);"
        "p.setAttribute('a','b');document.adoptNode(p.getAttributeNode('a'));document.adoptNode(p)",
        "document.doctype.name",
        "var d=document.createElement('div');d.innerHTML='<svg><use xlink:href=\"#a\"></use></svg><p>x</p>';"
        "new XMLSerializer().serializeToString(d)",
    };
    binding_sweep("implementation", kOperations, sizeof(kOperations) / sizeof(kOperations[0]), NULL);
    engine_sweep("implementation", kOperations, sizeof(kOperations) / sizeof(kOperations[0]), NULL);
}

static void implementation_control_type_cases(void)
{
    DomFixture f = fixture_new(NULL);
    if (!fixture_ready(&f)) return;
    dom_script(&f, IMPL_ASSERT
        "var i=document.createElement('input');assert(i.type==='text','absent is text');"
        "i.checked=true;assert(i.checked===true,'a text input keeps its checkedness');i.checked=false;"
        "i.setAttribute('type','CheckBox');assert(i.type==='checkbox','its keyword in any case');"
        "i.setAttribute('type','nonsense');assert(i.type==='text','another word is text');"
        "i.type='RADIO';assert(i.getAttribute('type')==='RADIO'&&i.type==='radio','setting it sets the attribute');"
        "i.type='checkbox';i.checked=true;assert(i.checked===true,'a checkbox made by type is checkable');"
        "var b=document.createElement('button');assert(b.type==='submit');b.type='reset';assert(b.type==='reset');"
        "b.setAttribute('type','x');assert(b.type==='submit');"
        "var s=document.getElementById('select');assert(s.type==='select-one');s.setAttribute('multiple','');"
        "assert(s.type==='select-multiple');s.type='other';assert(s.type==='select-multiple'&&!s.hasAttribute('type'));"
        "var t=document.createElement('textarea');assert(t.type==='textarea');t.type='x';assert(t.type==='textarea');"
        "var g=Object.getOwnPropertyDescriptor(HTMLInputElement.prototype,'type').get;"
        "throws('TypeError',()=>g.call(document.body));assert(!('type' in document.body));",
        "a control's type: input, button, select and textarea");
    fixture_free(&f);
}

/* new Document(), CDATASection and ProcessingInstruction (data_nodes.c):
 * what WPT's dom/common.js builds its test trees from. */
static void implementation_data_cases(void)
{
    DomFixture f = fixture_new(NULL);
    if (!fixture_ready(&f)) return;
    dom_script(&f, IMPL_ASSERT
        "var d=new Document();assert(d instanceof Document&&d.childNodes.length===0&&d.documentElement===null,'empty');"
        "class Mine extends Document{};assert(new Mine() instanceof Mine,'a subclass');"
        "var e=d.createElement('Mixed');assert(e.namespaceURI===null&&e.tagName==='Mixed','no namespace, case kept');"
        "var c=d.createCDATASection('1234');assert(c instanceof CDATASection&&c instanceof Text&&c.nodeType===4&&"
        "c.nodeName==='#cdata-section'&&c.data==='1234'&&c.ownerDocument===d,'a CDATA section');"
        "assert(Object.getPrototypeOf(CDATASection.prototype)===Text.prototype&&Object.getPrototypeOf(CDATASection)===Text);"
        "throws('NotSupportedError',()=>document.createCDATASection('x'));"
        "throws('InvalidCharacterError',()=>d.createCDATASection('a]]>b'));"
        "throws('TypeError',()=>new CDATASection());"
        "var p=document.createProcessingInstruction('xml-stylesheet','href=\"a\"');"
        "assert(p instanceof ProcessingInstruction&&p instanceof CharacterData&&p.nodeType===7&&p.target==='xml-stylesheet'&&"
        "p.nodeName==='xml-stylesheet'&&p.data==='href=\"a\"'&&p.length===8,'a processing instruction, in an HTML document too');"
        "throws('InvalidCharacterError',()=>document.createProcessingInstruction('1x','d'));"
        "throws('InvalidCharacterError',()=>document.createProcessingInstruction('x','?>'));"
        "throws('InvalidCharacterError',()=>document.createProcessingInstruction('\\u00d7',''));"
        "throws('InvalidCharacterError',()=>document.createProcessingInstruction('\\u00b7x',''));"
        "assert(document.createProcessingInstruction('x\\u00b7\\u00e9','').target==='x\\u00b7\\u00e9','Unicode name characters by code point');"
        "var host=document.createElement('p');document.body.appendChild(host);"
        "host.appendChild(c.cloneNode());assert(host.firstChild.nodeType===4,'a clone keeps the kind');"
        "var w=document.createTreeWalker(host,NodeFilter.SHOW_CDATA_SECTION);assert(w.nextNode()===host.firstChild,"
        "'SHOW_CDATA_SECTION shows it');"
        "host.appendChild(new Text('a'));host.insertBefore(new Text('z'),host.firstChild);"
        "assert(host.childNodes[2].wholeText==='z1234a'&&host.childNodes[1].wholeText==='z1234a','wholeText runs through a CDATA section');"
        "host.normalize();assert(host.childNodes.length===3&&host.childNodes[1].nodeType===4,'normalize leaves it alone');"
        "var tail=host.childNodes[1].splitText(2);assert(tail.nodeType===4&&tail.data==='34','its split tail is one too');"
        "host.appendChild(p);assert(host.lastChild===p&&p.parentNode===host,'a PI goes in a tree');"
        "assert(!d.createCDATASection('x').isEqualNode(d.createTextNode('x')),'a CDATA section equals no Text');"
        "var z=document.createElementNS(null,'z');z.innerHTML='<b>y</b>';"
        "assert(z.firstChild.localName==='b'&&z.textContent==='y','innerHTML in no namespace parses');"
        "var X='http://www.w3.org/1999/xhtml',d2=new Document();d2.appendChild(d2.createElementNS(X,'DIV'));"
        "assert(d2.getElementsByTagName('DIV').length===1&&d2.getElementsByTagName('div').length===0,"
        "'an XML document matches an HTML element\\'s name as written');"
        "assert(document.createElementNS(X,'x:div').outerHTML==='<div></div>','a known namespace serializes its local name');"
        "assert(d.createElementNS('urn:o','o:k').outerHTML==='<o:k></o:k>','another one its qualified name');",
        "new Document(), CDATASection, ProcessingInstruction");
    fixture_free(&f);
}

/* XMLSerializer (DOM Parsing § 3.1): the XML serialization of what the
 * page holds, namespaces declared where they change. The expectations are
 * WPT's XMLSerializer-serializeToString.html where it covers a case, and
 * the standard's algorithm where it does not. */
static void implementation_serializer_cases(void)
{
    DomFixture f = fixture_new(NULL);
    if (!fixture_ready(&f)) return;
    dom_script(&f, IMPL_ASSERT
        "function eq(a,b,m){assert(a===b,(m||'')+': '+a+' !== '+b)}"
        "var s=new XMLSerializer(),X='http://www.w3.org/1999/xhtml';"
        "assert(s instanceof XMLSerializer&&typeof s.serializeToString==='function','the interface');"
        "throws('TypeError',()=>s.serializeToString({}));throws('TypeError',()=>XMLSerializer.prototype.serializeToString.call({},document.body));"
        "var d=document.createElement('div');d.innerHTML='<p class=\"a&quot;b\">x &amp; y<br>z\\u00a0</p><img>';"
        "eq(s.serializeToString(d),'<div xmlns=\"'+X+'\"><p class=\"a&quot;b\">x &amp; y<br />z\\u00a0</p><img /></div>','an HTML subtree');"
        "eq(s.serializeToString(document.createElement('span')),'<span xmlns=\"'+X+'\"></span>','an empty element that is not void');"
        "var f=new DocumentFragment;f.append(document.createElement('div'),document.createElement('span'));"
        "eq(s.serializeToString(f),'<div xmlns=\"'+X+'\"></div><span xmlns=\"'+X+'\"></span>','a fragment (WPT)');"
        "var img=document.createElement('img');img.append(document.createElement('style'),document.createElement('style'));"
        "eq(s.serializeToString(img),'<img xmlns=\"'+X+'\"><style></style><style></style></img>','a void element with children (WPT)');"
        "var v=document.createElement('div');v.innerHTML='<svg><circle r=\"1\"></circle><use xlink:href=\"#a\"></use></svg>';"
        "eq(s.serializeToString(v),'<div xmlns=\"'+X+'\"><svg xmlns=\"http://www.w3.org/2000/svg\"><circle r=\"1\"/>"
        "<use xmlns:xlink=\"http://www.w3.org/1999/xlink\" xlink:href=\"#a\"/></svg></div>','SVG inside HTML, and a namespaced attribute keeps its own unbound prefix');"
        "var w=document.createElement('div');w.innerHTML='<svg xmlns:xlink=\"http://www.w3.org/1999/xlink\"><use xlink:href=\"#a\"></use>"
        "<g><use xlink:href=\"#b\" xml:lang=\"en\"></use></g></svg>';"
        "eq(s.serializeToString(w),'<div xmlns=\"'+X+'\"><svg xmlns=\"http://www.w3.org/2000/svg\" xmlns:xlink=\"http://www.w3.org/1999/xlink\">"
        "<use xlink:href=\"#a\"/><g><use xlink:href=\"#b\" xml:lang=\"en\"/></g></svg></div>',"
        "'a declared prefix serves the subtree, and xml: needs no declaration');"
        "eq(s.serializeToString(w.firstChild.firstChild),'<use xmlns=\"http://www.w3.org/2000/svg\" "
        "xmlns:xlink=\"http://www.w3.org/1999/xlink\" xlink:href=\"#a\"/>','out of its scope, the prefix is declared again');"
        "var w2=document.createElement('div');w2.innerHTML='<svg xmlns:xlink=\"http://www.w3.org/1999/xlink\"><use xlink:href=\"#a\"></use></svg>"
        "<svg><use xlink:href=\"#b\"></use></svg>';"
        "eq(s.serializeToString(w2),'<div xmlns=\"'+X+'\"><svg xmlns=\"http://www.w3.org/2000/svg\" xmlns:xlink=\"http://www.w3.org/1999/xlink\">"
        "<use xlink:href=\"#a\"/></svg><svg xmlns=\"http://www.w3.org/2000/svg\"><use xmlns:xlink=\"http://www.w3.org/1999/xlink\" "
        "xlink:href=\"#b\"/></svg></div>','a declaration ends with the element that made it');"
        "var w3=document.createElement('div');w3.innerHTML='<svg xmlns:xlink=\"urn:other\"><use xlink:href=\"#c\"></use></svg>';"
        "eq(s.serializeToString(w3.firstChild),'<svg xmlns=\"http://www.w3.org/2000/svg\" xmlns:xlink=\"urn:other\">"
        "<use xmlns:ns1=\"http://www.w3.org/1999/xlink\" ns1:href=\"#c\"/></svg>','a prefix bound elsewhere is generated');"
        "var w4=document.createElement('div');w4.innerHTML='<svg xmlns:xlink=\"urn:other\"><use xlink:href=\"#d\"></use></svg>';"
        "var q=document.createElementNS('urn:q','ns1:x');q.appendChild(w4.firstChild);"
        "eq(s.serializeToString(q),'<ns1:x xmlns:ns1=\"urn:q\"><svg xmlns=\"http://www.w3.org/2000/svg\" xmlns:xlink=\"urn:other\">"
        "<use xmlns:ns2=\"http://www.w3.org/1999/xlink\" ns2:href=\"#d\"/></svg></ns1:x>','a generated prefix skips a spelling in force');"
        "var y=new Document(),r1=y.createElementNS('urn:a','p:root');"
        "r1.appendChild(y.createElementNS('urn:b','p:child')).appendChild(y.createElementNS('urn:a','p:grandchild'));"
        "eq(s.serializeToString(r1),'<p:root xmlns:p=\"urn:a\"><p:child xmlns:p=\"urn:b\"><p:grandchild xmlns:p=\"urn:a\"/>"
        "</p:child></p:root>','a prefix a descendant rebound is declared again, not trusted');"
        "var w5=document.createElement('div');w5.innerHTML='<svg xmlns:xlink=\"urn:a\"><g xmlns:xlink=\"urn:b\"><g xmlns:xlink=\"urn:a\"></g></g></svg>';"
        "eq(s.serializeToString(w5.firstChild),'<svg xmlns=\"http://www.w3.org/2000/svg\" xmlns:xlink=\"urn:a\"><g xmlns:xlink=\"urn:b\">"
        "<g xmlns:xlink=\"urn:a\"/></g></svg>','a declaration restoring a shadowed binding is kept');"
        "var n=document.createElement('div');n.appendChild(document.createElementNS('urn:foo','p:x'));"
        "n.appendChild(document.createElementNS(null,'plain'));"
        "n.appendChild(document.createElementNS('http://www.w3.org/XML/1998/namespace','foo')).appendChild("
        "document.createElementNS('http://www.w3.org/XML/1998/namespace','bar'));"
        "eq(s.serializeToString(n),'<div xmlns=\"'+X+'\"><p:x xmlns:p=\"urn:foo\"/>"
        "<plain xmlns=\"\"/><xml:foo><xml:bar/></xml:foo></div>','a prefix kept, the default reset, and the XML namespace (WPT)');"
        "var t=document.createElement('template');t.innerHTML='<b>x</b>';"
        "eq(s.serializeToString(t),'<template xmlns=\"'+X+'\"><b>x</b></template>','a template is its contents');"
        "var a=document.createElement('i');a.setAttribute('t','a\\tb\\nc\\rd<>&');a.appendChild(document.createComment('c'));"
        "a.appendChild(document.createTextNode('<&>'));"
        "eq(s.serializeToString(a),'<i xmlns=\"'+X+'\" t=\"a&#9;b&#10;c&#13;d&lt;&gt;&amp;\"><!--c-->&lt;&amp;&gt;</i>','escapes');"
        "eq(s.serializeToString(document.createAttribute('x')),'','an Attr is the empty string (WPT)');"
        "eq(s.serializeToString(document.createTextNode('a<b')),'a&lt;b','a text node alone');"
        "var x=new Document(),r3=x.createElementNS('uri2','p:root');r3.appendChild(x.createElementNS('uri1','p:child'));"
        "eq(s.serializeToString(r3),'<p:root xmlns:p=\"uri2\"><p:child xmlns:p=\"uri1\"/></p:root>','an ancestor\\'s prefix rebound');"
        "var r5=x.createElementNS('urn:a','p:root'),c5=r5.appendChild(x.createElementNS('urn:b','p:child'));"
        "c5.setAttributeNS('http://www.w3.org/2000/xmlns/','xmlns:p','urn:a');"
        "eq(s.serializeToString(r5),'<p:root xmlns:p=\"urn:a\"><ns1:child xmlns:ns1=\"urn:b\"/></p:root>',"
        "'an element\\'s own redundant xmlns:p bars declaring p again');"
        "var r4=x.createElementNS('uri1','root');r4.setAttribute('xmlns','uri1');var c4=r4.appendChild(x.createElementNS('uri1','c'));"
        "c4.setAttribute('xmlns','uri1');r4.appendChild(x.createElement('m')).setAttribute('xmlns','uri1');"
        "eq(s.serializeToString(r4),'<root xmlns=\"uri1\"><c/><m xmlns=\"\"/></root>','a redundant or inconsistent xmlns is dropped');"
        "var cd=x.createElement('k');cd.appendChild(x.createCDATASection('a<b'));cd.appendChild(x.createProcessingInstruction('t','d'));"
        "eq(s.serializeToString(cd),'<k><![CDATA[a<b]]><?t d?></k>','CDATA and a processing instruction');"
        "eq(s.serializeToString(x),'','an empty document');",
        "xml-serializer");
    /* The feed's use: a fragment serialized, its XHTML namespace taken out,
     * and the markup put back with insertAdjacentHTML reads as it did. */
    dom_script(&f, IMPL_ASSERT
        "var src='<faceplate-batch><article data-x=\"1\"><a href=\"/r?a=1&amp;b=2\">t</a><br><img alt=\"\">"
        "<svg><use xlink:href=\"#icon\"></use></svg></article></faceplate-batch>';"
        "var t=document.createElement('template');t.innerHTML=src;"
        "var m=new XMLSerializer().serializeToString(t.content).replace(/xmlns=\"[^\"]*html[^\"]*\"/g,'');"
        "var host=document.body.appendChild(document.createElement('div'));host.insertAdjacentHTML('beforeend',m);"
        "var want=src.replace('<svg>','<svg xmlns=\"http://www.w3.org/2000/svg\">')"
        ".replace('<use ','<use xmlns:xlink=\"http://www.w3.org/1999/xlink\" ');"
        "assert(host.innerHTML===want,'round trip (the SVG keeps the declarations the strip leaves): '+host.innerHTML);"
        "var at=host.querySelector('use').attributes.getNamedItem('xlink:href');"
        "assert(at&&at.namespaceURI==='http://www.w3.org/1999/xlink'&&at.value==='#icon','the icon\\'s href comes back in XLink');",
        "xml-serializer-feed");
    fixture_free(&f);
}

static void dom_implementation_cases(void)
{
    implementation_shape_cases();
    implementation_html_document_cases();
    implementation_owner_cases();
    implementation_data_cases();
    implementation_import_adopt_cases();
    implementation_windowless_cases();
    implementation_reflection_cases();
    implementation_connected_cases();
    implementation_document_cases();
    implementation_control_type_cases();
    implementation_arena_cases();
    implementation_jquery_cases();
    implementation_serializer_cases();
}
#undef IMPL_ASSERT
