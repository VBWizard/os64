/* WHOSE A BLOB URL IS, in yonder (BLOB_URLS.md § 6, as built in F3.16a):
 * one store for the page's tree, each entry found only as the origin that
 * named it, and taken with the window that named it when that window ends
 * (its frame removed, or navigated to a new window, or a frame it sits in
 * navigated), kept by a kept window,
 * and left alone by the page's own departure, whose store goes whole with
 * its host. The host's door (yonder_scripts_blob_take) asks as the
 * document a door serves. Values are Chrome 159's (the frames-f3 kit's
 * chrome_f316b.txt, rows K and R). A page with frames off has no frame;
 * its own URLs' doors are blob_door_cases' and the rest of the blob cases,
 * which run in both modes. Included by test_yonder_scripts_host.c after
 * the response sandbox's cases, whose helpers it uses. */

#define FBLOB_MAKE "<p id=x>-</p><script>document.getElementById('x').textContent=" \
    "URL.createObjectURL(new Blob(['m']))</script>"

/* What the door answers for `url` asked as `p`'s document. */
static os64_dom_blob_answer_t fblob_take(const Page *p, const char *url) {
    os64_dom_blob_answer_t answer = OS64_DOM_BLOB_FOUND;
    os64_dom_blob_t *b = yonder_scripts_blob_take(page_host(p), url, &answer);
    os64_dom_blob_release(b);
    return b != NULL ? OS64_DOM_BLOB_FOUND : answer;
}

static void frames_blob_cases(void) {
    if (!s_frames_switch) return;
    const char *html_type = "Content-Type: text/html\r\n";
    char url_a[160], url_b[160];

    /* A same-origin frame's URL is found by the page, a cross-origin
     * frame's by that frame alone. */
    fake_answer(NULL, "https://other.test/f.html", 200, html_type, FBLOB_MAKE);
    frames_load_page("<p id=out>-</p><iframe id=a srcdoc=\"" FBLOB_MAKE "\"></iframe>"
                     "<iframe id=b src=https://other.test/f.html></iframe>", "https://fixture.test/page", true);
    frames_scripts_settle();
    Page *a = frames_of(&g.page, "a"), *b = frames_of(&g.page, "b");
    snprintf(url_a, sizeof(url_a), "%s", frames_text_in(a, "x"));
    snprintf(url_b, sizeof(url_b), "%s", frames_text_in(b, "x"));
    check(a != NULL && b != NULL && strncmp(url_a, "blob:https://fixture.test/", 26) == 0 &&
          strncmp(url_b, "blob:https://other.test/", 24) == 0,
          "frames blob: each frame names a URL under its own origin");
    check(fblob_take(&g.page, url_a) == OS64_DOM_BLOB_FOUND && fblob_take(a, url_a) == OS64_DOM_BLOB_FOUND,
          "frames blob: the page and its same-origin frame find the frame's URL");
    check(fblob_take(&g.page, url_b) == OS64_DOM_BLOB_OTHER && fblob_take(a, url_b) == OS64_DOM_BLOB_OTHER &&
          fblob_take(b, url_b) == OS64_DOM_BLOB_FOUND,
          "frames blob: the cross-origin frame's URL is found by it alone");

    /* The frame removed: its window takes its URL. The other navigated:
     * its old window takes its own. */
    check(frames_js("document.getElementById('a').remove()"), "frames blob: the page removes the same-origin frame");
    frames_scripts_settle();
    check(fblob_take(&g.page, url_a) == OS64_DOM_BLOB_NONE, "frames blob: a removed frame's URL goes with its window");
    fake_answer(NULL, "https://other.test/g.html", 200, html_type, "<p id=x>g</p>");
    check(frames_js("document.getElementById('b').src='https://other.test/g.html'"),
          "frames blob: the page navigates the cross-origin frame");
    frames_scripts_settle();
    b = frames_of(&g.page, "b");
    check(b != NULL && os64_streq(frames_text_in(b, "x"), "g") && fblob_take(&g.page, url_b) == OS64_DOM_BLOB_NONE,
          "frames blob: a navigated frame's URL goes with its old window");
    frames_load_drop();

    /* A frame of a frame: the outer navigated, the inner's window ends with
     * the outer's document, and its URL with it (yonder discards the inner
     * ahead of the outer's next document: frames_drop). */
    fake_answer(NULL, "https://other.test/c.html", 200, html_type, FBLOB_MAKE "<iframe id=d srcdoc=\"" FBLOB_MAKE "\"></iframe>");
    frames_load_page("<p id=out>-</p><iframe id=c src=https://other.test/c.html></iframe>", "https://fixture.test/page", true);
    frames_scripts_settle();
    Page *c = frames_of(&g.page, "c");
    Page *d = c != NULL ? frames_of(c, "d") : NULL;
    snprintf(url_a, sizeof(url_a), "%s", c != NULL ? frames_text_in(c, "x") : "");
    snprintf(url_b, sizeof(url_b), "%s", d != NULL ? frames_text_in(d, "x") : "");
    check(d != NULL && strncmp(url_a, "blob:https://other.test/", 24) == 0 &&
          strncmp(url_b, "blob:https://other.test/", 24) == 0 && fblob_take(c, url_b) == OS64_DOM_BLOB_FOUND,
          "frames blob: a frame and its own frame each name a URL");
    fake_answer(NULL, "https://other.test/g.html", 200, html_type, "<p id=x>g</p>");
    check(frames_js("document.getElementById('c').src='https://other.test/g.html'"),
          "frames blob: the page navigates the outer frame");
    frames_scripts_settle();
    c = frames_of(&g.page, "c");
    check(c != NULL && os64_streq(frames_text_in(c, "x"), "g") && fblob_take(c, url_a) == OS64_DOM_BLOB_NONE &&
          fblob_take(c, url_b) == OS64_DOM_BLOB_NONE,
          "frames blob: a navigated frame's URL goes with its old window, and its own frame's with it");
    frames_load_drop();

    /* Three deep: the outer navigated, the windows under it end at every
     * depth, its frame's frame's included. */
    fake_answer(NULL, "https://other.test/c.html", 200, html_type, FBLOB_MAKE "<iframe id=d src=d.html></iframe>");
    fake_answer(NULL, "https://other.test/d.html", 200, html_type, FBLOB_MAKE "<iframe id=e src=e.html></iframe>");
    fake_answer(NULL, "https://other.test/e.html", 200, html_type, FBLOB_MAKE);
    frames_load_page("<p id=out>-</p><iframe id=c src=https://other.test/c.html></iframe>", "https://fixture.test/page", true);
    frames_scripts_settle();
    c = frames_of(&g.page, "c");
    d = c != NULL ? frames_of(c, "d") : NULL;
    Page *e = d != NULL ? frames_of(d, "e") : NULL;
    snprintf(url_a, sizeof(url_a), "%s", e != NULL ? frames_text_in(e, "x") : "");
    check(e != NULL && strncmp(url_a, "blob:https://other.test/", 24) == 0 && fblob_take(c, url_a) == OS64_DOM_BLOB_FOUND,
          "frames blob: a frame's frame's frame names a URL");
    fake_answer(NULL, "https://other.test/g.html", 200, html_type, "<p id=x>g</p>");
    check(frames_js("document.getElementById('c').src='https://other.test/g.html'"),
          "frames blob: the page navigates the outermost of the three");
    frames_scripts_settle();
    c = frames_of(&g.page, "c");
    check(c != NULL && os64_streq(frames_text_in(c, "x"), "g") && fblob_take(c, url_a) == OS64_DOM_BLOB_NONE,
          "frames blob: the innermost window's URL goes with the outermost's old document");
    frames_load_drop();

    /* An opaque origin with no identity (a file: page, and the srcdoc frame
     * that inherits it) names and takes as the host token its binding
     * holds, not as its address's origin, which matches nothing: the door
     * asks as the binding while it lives and, once it is gone, the page's
     * as the origin it kept from it and the frame's as its member's, the
     * one its binding was bound with (the page's departure ends every
     * binding of the tree, and leaves their URLs). */
    frames_load_page("<p id=out>-</p><script>document.getElementById('out').textContent="
                     "URL.createObjectURL(new Blob(['p']))</script>"
                     "<iframe id=a srcdoc=\"" FBLOB_MAKE "\"></iframe>", "file:///fixture/page.html", true);
    frames_scripts_settle();
    a = frames_of(&g.page, "a");
    snprintf(url_a, sizeof(url_a), "%s", frames_text_in(&g.page, "out"));
    snprintf(url_b, sizeof(url_b), "%s", a != NULL ? frames_text_in(a, "x") : "");
    check(a != NULL && strncmp(url_a, "blob:", 5) == 0 && strncmp(url_b, "blob:", 5) == 0 &&
          fblob_take(&g.page, url_a) == OS64_DOM_BLOB_FOUND && fblob_take(a, url_b) == OS64_DOM_BLOB_FOUND,
          "frames blob: a file: page and its srcdoc frame each find the URL it named");
    page_departs();
    check(fblob_take(&g.page, url_a) == OS64_DOM_BLOB_FOUND && fblob_take(a, url_b) == OS64_DOM_BLOB_FOUND,
          "frames blob: and each finds it still once its binding is gone");
    frames_load_drop();

    /* A file: frame of a file: page, an opaque origin of its own: its door
     * asks as the origin its binding named the URL as, still once its
     * member has ended with the page. */
    static const char fblob_file[] = FBLOB_MAKE;
    fake_put("/fixture/f.html", fblob_file, sizeof(fblob_file) - 1);
    frames_load_page("<p id=out>-</p><iframe id=a src=f.html></iframe>", "file:///fixture/page.html", true);
    frames_scripts_settle();
    a = frames_of(&g.page, "a");
    snprintf(url_a, sizeof(url_a), "%s", a != NULL ? frames_text_in(a, "x") : "");
    check(a != NULL && strncmp(url_a, "blob:", 5) == 0 && fblob_take(a, url_a) == OS64_DOM_BLOB_FOUND,
          "frames blob: a file: page's file: frame finds the URL it named");
    page_departs();
    check(fblob_take(a, url_a) == OS64_DOM_BLOB_FOUND,
          "frames blob: and finds it still once its member has ended with the page");
    frames_load_drop();

    /* The born blank's window kept for its first document keeps the URL
     * it named (K6: inserted with a same-origin address, the URL named
     * before that document arrives). */
    fake_answer(NULL, "https://fixture.test/k.html", 200, html_type, "<p id=x>k</p>");
    frames_load_page("<p id=out>-</p><script>var f=document.createElement('iframe');f.id='k';f.src='k.html';"
                     "document.body.appendChild(f);var w=f.contentWindow;"
                     "document.getElementById('out').textContent=w.URL.createObjectURL(new Blob(['k']))</script>",
                     "https://fixture.test/page", true);
    frames_scripts_settle();
    snprintf(url_a, sizeof(url_a), "%s", frames_text_in(&g.page, "out"));
    check(frames_js("var f=document.getElementById('k');"
                    "document.getElementById('out').textContent=(f.contentWindow===w)+'|'+"
                    "f.contentDocument.getElementById('x').textContent"),
          "frames blob: the page reads its kept frame");
    check(probe_text_is("out", "true|k") && fblob_take(&g.page, url_a) == OS64_DOM_BLOB_FOUND,
          "frames blob: a window kept for its first document keeps the URL it named");
    frames_load_drop();

    /* The page departs: nothing is revoked, a frame's URL included, so
     * the page left on screen until the next is laid out still answers a
     * late take; its store goes whole with its host. */
    frames_load_page("<p id=out>-</p><script>document.getElementById('out').textContent="
                     "URL.createObjectURL(new Blob(['p']))</script>"
                     "<iframe id=a srcdoc=\"" FBLOB_MAKE "\"></iframe>", "https://fixture.test/page", true);
    frames_scripts_settle();
    snprintf(url_a, sizeof(url_a), "%s", frames_text_in(&g.page, "out"));
    snprintf(url_b, sizeof(url_b), "%s", frames_text_in(frames_of(&g.page, "a"), "x"));
    page_departs();
    check(strncmp(url_a, "blob:", 5) == 0 && strncmp(url_b, "blob:", 5) == 0 &&
          fblob_take(&g.page, url_a) == OS64_DOM_BLOB_FOUND && fblob_take(&g.page, url_b) == OS64_DOM_BLOB_FOUND,
          "frames blob: a departed page and its frames keep their URLs for its late takes");
    frames_load_drop();
}
