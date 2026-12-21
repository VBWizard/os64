/* The members other browsers have (docs/design/pending/MEMBERS.md). */

#define MEMBERS_ASSERT "function assert(x,m){if(!x)throw Error(m||'assertion');}" \
    "function throws(n,f){let caught=false;try{f()}catch(e){caught=true;" \
    "assert(e.name===n,'wanted '+n+' got '+e.name+': '+e.message)}assert(caught,'no '+n);}"

/* Document.prototype's location (slice 0): its getter and setter refuse a
 * receiver that is not a document, as the window's do, so a setter taken
 * off the prototype navigates nothing when called on another object. A
 * document of this binding still reads its window's Location and still
 * navigates by a set. */
static void members_location_receiver_cases(void)
{
    DomFixture f = event_fixture(event_html, "http://fixture.test/dir/page.html");
    if (!fixture_ready(&f)) return;
    dom_script(&f, MEMBERS_ASSERT
        "var pair=Object.getOwnPropertyDescriptor(Document.prototype,'location');"
        "assert(pair&&pair.get&&pair.set,'Document.prototype has the accessor');"
        "throws('TypeError',()=>pair.set.call({},'http://fixture.test/elsewhere'));"
        "throws('TypeError',()=>pair.set.call(window,'http://fixture.test/elsewhere'));"
        "throws('TypeError',()=>pair.set.call(document.body,'http://fixture.test/elsewhere'));"
        "throws('TypeError',()=>pair.get.call({}));"
        "throws('TypeError',()=>pair.get.call(document.documentElement));"
        "assert(pair.get.call(document)===location,'a document reads its window\\'s Location');",
        "members: Document.prototype's location refuses another receiver");
    os64_dom_navigation_t ask;
    bool asked = os64_dom_take_navigation(f.binding, &ask);
    check(!asked, "members: a refused location set asks for no navigation");
    if (asked && ask.node != NULL) os64_html_release(f.document, ask.node);
    dom_script(&f, "document.location='http://fixture.test/next.html';", "members: document.location's set");
    asked = os64_dom_take_navigation(f.binding, &ask);
    check(asked && strcmp(ask.url, "http://fixture.test/next.html") == 0,
          "members: a document's location set still navigates");
    if (asked && ask.node != NULL) os64_html_release(f.document, ask.node);
    fixture_free(&f);
}

static void dom_members_cases(void)
{
    members_location_receiver_cases();
}
