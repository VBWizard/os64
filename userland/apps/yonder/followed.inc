// followed.inc: a frame's own links and forms (IFRAME.md § As built,
// F.10.3). Included by yonder.c; the scripted host includes yonder.c whole.
//
// A LINK FOLLOWED OR A FORM SENT IN A FRAME is read whole as its click or
// its submission acts, by libdom (the `follow` option) or by yonder where
// the click has no activation of libdom's, and aimed there and then: at the
// frame itself, its parent or the page (admit.h), or at a new window. It
// waits on the Page it is aimed at and is performed in the frames' turn,
// after the asking task, by the door a script's `location` takes
// (page_navigate).
//
//   what happens to one that waits       what becomes of it
//   another follow into the same Page    replaced: the last one asked goes
//   a `location` accepted for the Page   let go (script_navigation_accepted)
//   one that is a place in the document  nothing when this one leaves the
//   or a javascript: address             document: both are performed
//   a `src` or `srcdoc` set after it     let go as the mark is followed
//   document.open() on a frame's         let go (frame_reopen_commit); the
//                                        page's own is refused (scripts.c)
//   the page's own ask made after it,    let go as that one is taken
//   to leave its document
//   its Page freed or departed           freed with it
//   its asker removed or navigated       nothing: it holds no node of it
//
// Putting one lets go of what waited at the target's other doors
// (os64_dom_context_navigation_held), but for a place in the target's own
// document: that one goes nowhere while something waits that leaves the
// document (`<a href="#" onclick="location='/next'">` goes to /next in
// Chrome 159 and Firefox). A javascript: address waits nowhere and lets go
// of nothing: its code is queued at once (§ A frame's javascript: address).

typedef struct Followed {
    os64_page_request_t request;        // what is sent; the root's request or a frame's load takes its body
    // The asker as it stood at the ask: its address (the Referer), base,
    // origin and encryption. The snapshot's other fields are the policy's
    // and are not written.
    os64_dom_frame_nav_snapshot_t from;
    bool by_person, replace;
    way_ask_t way;
    uint64_t at_us;
    os64_dom_blob_t *blob;              // held
    way_csp_list_t *policies;           // held (followed_policies)
    char url[];                         // the whole address, its fragment included
} Followed;

static void followed_free(Followed *f)
{
    os64_page_request_free(&f->request);
    os64_dom_blob_release(f->blob);
    way_csp_release(f->policies);
    os64_free(f);
}

// What waits on `p`, taken from it; NULL for nothing.
static Followed *followed_take(Page *p)
{
    Followed *f = p->followed;
    if (f != NULL) {
        p->followed = NULL;
        s_pages_followed--;
    }
    return f;
}

static void followed_drop(Page *p)
{
    Followed *f = followed_take(p);
    if (f != NULL)
        followed_free(f);
}

static void followed_perform(Page *p)
{
    Followed *f = followed_take(p);
    PageAsk ask = {.from = f->from.source_url, .origin = &f->from.source_origin, .by_person = f->by_person,
                   .replace = f->replace, .base = f->from.source_base[0] != '\0' ? f->from.source_base : NULL,
                   .encrypted = f->from.source_encrypted, .at_us = f->at_us, .blob = f->blob, .policies = f->policies,
                   .request = &f->request, .way = f->way};
    page_navigate(p, f->url, &ask);
    followed_free(f);
}

// Whether `url`, resolved, which writes its scheme small, is code.
static bool code_scheme(const char *url)
{
    return os64_strlen(url) >= 11 && os64_memcmp(url, "javascript:", 11) == 0;
}

// Whether the link or form that waits on `p` takes it to another document.
static bool followed_leaves(const Page *p)
{
    return p->followed != NULL && (p->followed->request.method == OS64_PAGE_METHOD_POST ||
                                   !page_place(p, p->followed->url));
}

// The policies a document that `asker`'s link or form to `url` makes in
// `target` takes, as they stand now, held (TRUSTED_TYPES.md § 5.3): the
// asker's, but for about:srcdoc, whose document is made of the one holding
// the iframe, whoever asks (libdom's navigation_policies, for a location).
static way_csp_list_t *followed_policies(Page *asker, Page *target, const char *url)
{
    static const char kSrcdoc[] = "about:srcdoc";
    bool srcdoc = target->parent != NULL && before_fragment(url) == sizeof(kSrcdoc) - 1 &&
                  os64_memcmp(url, kSrcdoc, sizeof(kSrcdoc) - 1) == 0;
    return page_policies(srcdoc ? target->parent : asker);
}

// Whether something waits that takes `p` to another document.
static bool page_leaving(const Page *p)
{
    if (followed_leaves(p))
        return true;
    if (p->parent != NULL && os64_html_iframe_navigate_marked(p->frame))
        return true;
    return os64_dom_navigation_leaves(p->parent != NULL ? yonder_frame_binding(p->frame_host)
                                                        : yonder_scripts_binding(page_scripts(p)));
}

// Whether the document in `target`, or one above it, is of `origin`: what
// makes it familiar to a document of that origin (yonder_may_navigate).
static bool page_familiar(Page *target, const way_origin_t *origin)
{
    for (Page *p = target; p != NULL; p = p->parent) {
        way_origin_t own;
        frame_js_origin(p, &own);
        if (way_origin_same(&own, origin))
            return true;
    }
    return false;
}

// `address`, a javascript: address of the document `from` describes, that
// of `asker`, asked of `target`'s document.
static void followed_code(Page *asker, Page *target, const char *address, const os64_dom_frame_nav_snapshot_t *from,
                          bool by_person)
{
    if (!page_runs_scripts(target) || (target->parent == NULL && page_scripts(target) == NULL)) {
        if (by_person)
            status_rest("That runs a script, and this page's scripts are off or have stopped.");
        return;
    }
    if (target->parent != NULL) {
        PageAsk ask = {.origin = &from->source_origin, .by_person = by_person, .own = asker == target};
        frame_js_ask(target, address, &ask, false);
        return;
    }
    way_origin_t own;
    frame_js_origin(target, &own);
    if (way_origin_same(&own, &from->source_origin) &&
        !yonder_scripts_address(page_scripts(target), address, NULL))
        say_failed(frames_diag(target), "script javascript:", "the link's script could not be queued");
}

// Frame `c`'s link (`link`) or form, read as it acted, goes to where `door`
// aims it: `request`, taken here, `blob` the entry a blob: address named,
// `by_person` a press or a submission of theirs. A POST aimed at _blank, whose
// body no window's start can carry, a javascript: address aimed there, and
// anything aimed there under `popups = off`, goes to the frame itself
// (WINDOW_OPEN.md § 9). `rel=noreferrer` empties a link's Referer, and not
// a form's, as Chrome 159 sends them; a local page's address is not a
// Referer and stays, being what lets it name another file.
static void frame_followed(Page *c, os64_page_request_t *request, admit_t door, bool link, os64_dom_blob_t *blob,
                           bool by_person)
{
    const bool code = os64_streq(request->scheme, "javascript");
    char address[OS64_FETCH_URL_MAX];
    if (door.door == ADMIT_NAMED) {
        yonder_diag_missing(frames_diag(c), "frame",
                            link ? "link in a frame aimed at a name" : "form in a frame aimed at a name", 1);
        os64_page_request_free(request);
        return;
    }
    if (request->url == NULL ||
        !blank_address(request->url, request->fragment, request->has_fragment, address, sizeof(address))) {
        say_failed(frames_diag(c), link ? "link refused" : "form refused",
                   os64_page_reason_name(OS64_PAGE_REASON_TOO_LONG));
        os64_page_request_free(request);
        return;
    }
    if ((door.door == ADMIT_BLANK_UNLINKED || door.door == ADMIT_BLANK_LINKED) && !code &&
        request->method == OS64_PAGE_METHOD_GET) {
        if (s_popups != LINKS_POPUPS_OFF) {
            os64_page_request_free(request);
            windows_blank(c, address, door, by_person);
            return;
        }
        s_blank_in_place++;
    }
    Page *target = door.door == ADMIT_PARENT ? c->parent : door.door == ADMIT_TOP ? page_root(c) : c;
    Followed *f = os64_malloc(sizeof(*f) + os64_strlen(address) + 1);
    if (f == NULL) {
        say_failed(frames_diag(c), link ? "link refused" : "form refused",
                   os64_page_reason_name(OS64_PAGE_REASON_NO_MEMORY));
        os64_page_request_free(request);
        return;
    }
    os64_memset(f, 0, sizeof(*f));
    f->request = *request;
    os64_memset(request, 0, sizeof(*request));
    // An address too long to record is refused, as a `location` from there is.
    if (!page_asker(c, &f->from)) {
        say_failed(frames_diag(c), link ? "link refused" : "form refused",
                   os64_page_reason_name(OS64_PAGE_REASON_TOO_LONG));
        followed_free(f);
        return;
    }
    os64_strcopy(f->url, os64_strlen(address) + 1, address);
    // A document no script has run in keeps no activation but its Page's.
    yonder_scripts_t *host = page_host(c);
    const bool activated = by_person || (host != NULL ? yonder_scripts_activation_transient(host)
                                                      : c->touched && yonder_now_us() - c->touched_us <=
                                                                          YONDER_ACTIVATION_US);
    const yonder_nav_verdict_t verdict =
        yonder_may_navigate(c->sandbox, target == c ? YONDER_NAV_SELF : target->parent == NULL ? YONDER_NAV_TOP
                                                                                               : YONDER_NAV_OTHER,
                            activated, page_familiar(target, &f->from.source_origin));
    if (verdict != YONDER_NAV_ALLOWED) {
        yonder_diag_failed(frames_diag(c), "navigation", yonder_nav_refusal(verdict));
        followed_free(f);
        return;
    }
    if (code) {
        followed_code(c, target, f->url, &f->from, by_person);
        followed_free(f);
        return;
    }
    if (f->request.method == OS64_PAGE_METHOD_GET && page_place(target, f->url) && page_leaving(target)) {
        followed_free(f);
        return;
    }
    f->request.downgrade = f->from.source_encrypted && os64_streq(f->request.scheme, "http");
    if (link && door.noreferrer &&
        !(os64_strlen(f->from.source_url) >= 7 && os64_memcmp(f->from.source_url, "file://", 7) == 0))
        f->from.source_url[0] = '\0';
    f->by_person = by_person;
    f->replace = page_navigation_replaces(target, link && activated);
    f->way = !link ? WAY_ASK_SEND : by_person ? WAY_ASK_NEVER : WAY_ASK_GO;
    f->at_us = (uint64_t)yonder_now_us();
    f->blob = os64_dom_blob_hold(blob);
    f->policies = followed_policies(c, target, f->url);
    followed_drop(target);
    target->followed = f;
    s_pages_followed++;
    // What waited at the target's other doors is older, and is let go.
    if (target->parent == NULL)
        os64_dom_context_navigation_held(yonder_scripts_context(page_scripts(target)));
    else if (yonder_frame_context(target->frame_host) != NULL)
        os64_dom_context_navigation_held(yonder_frame_context(target->frame_host));
    else
        os64_html_iframe_navigate_clear(target->frame);
}

// A link of frame `c`'s, as its click left it (NULL: no memory to read it).
// A blob: one with `download` is a download, as at the root.
static void frame_link_followed(Page *c, const os64_page_link_ask_t *link, os64_dom_blob_t *blob, bool by_person)
{
    os64_page_reason_t refused = link == NULL ? OS64_PAGE_REASON_NO_MEMORY : link->href.refused;
    if (refused == OS64_PAGE_REASON_OK && link->download != NULL && blob_follow(link, blob))
        return;
    os64_page_request_t request = {0};
    if (refused == OS64_PAGE_REASON_OK) {
        if (!request_for(link->href.url, "", &request))
            refused = OS64_PAGE_REASON_NO_MEMORY;
        else if (link->href.has_fragment &&
                 (request.fragment = copy_text(link->href.fragment != NULL ? link->href.fragment : "")) == NULL)
            refused = OS64_PAGE_REASON_NO_MEMORY;
    }
    if (refused != OS64_PAGE_REASON_OK) {
        os64_page_request_free(&request);
        say_failed(frames_diag(c), "link refused", os64_page_reason_name(refused));
        return;
    }
    request.has_fragment = link->href.has_fragment;
    frame_followed(c, &request, admit_door(NULL, link->target, NULL, link->rel), true, blob, by_person);
}

// The page's own link is its binding's to keep (navigation_perform), but for
// one that must not take the place of an ask waiting there that leaves the
// document: a place in it goes nowhere, and a javascript: address has its
// code queued beside it. True when it was one of those.
static bool root_link_beside(yonder_scripts_t *host, Page *p, const os64_page_link_ask_t *link)
{
    if (link == NULL || link->href.url == NULL || !page_leaving(p))
        return false;
    if (code_scheme(link->href.url)) {
        if (!yonder_scripts_address(host, link->href.url, link->href.has_fragment ? link->href.fragment : NULL))
            say_failed(frames_diag(p), "script javascript:", "the link's script could not be queued");
        return true;
    }
    const admit_door_t door = admit_door(NULL, link->target, NULL, link->rel).door;
    return link->same_document && link->href.has_fragment && door != ADMIT_BLANK_UNLINKED &&
           door != ADMIT_BLANK_LINKED;
}

// libdom's `follow` (dom.h), of the document of `source`: a frame's is
// taken here whatever comes of it, and the page's own is its binding's. A
// frame its own click's listener took away or put elsewhere (going, though
// its element may stand in the page again) follows nothing.
static bool script_follow(void *opaque, const yonder_scripts_t *source, const os64_dom_follow_t *ask)
{
    (void)opaque;
    Page *p = page_of_host(source);
    if (p == NULL)
        return false;
    if (p->parent == NULL) {
        if (ask->kind != OS64_DOM_NAVIGATE_FOLLOW || !root_link_beside(page_scripts(p), p, ask->link))
            return false;
    } else if (page_gone_for_input(p)) {
        os64_page_form_ask_free(ask->form);
    } else if (ask->kind == OS64_DOM_NAVIGATE_SUBMIT) {
        form_sent(p, ask->form, NAV_GO, ask->user_activated ? WAY_BY_PERSON : WAY_BY_PAGE);
    } else {
        frame_link_followed(p, ask->link, ask->blob, ask->user_activated);
    }
    os64_page_link_ask_free(ask->link);
    os64_dom_blob_release(ask->blob);
    return true;
}

// scripts.h's navigation_accepted: a script's `location` for `target`'s
// document is newer than what waits on its Page, and takes its place, but
// for code of that document's, which only runs there, and a place in it,
// when what waits leaves the document: that one is performed too, and the
// document goes where the link did (Chrome 159 and Firefox 161).
static void script_navigation_accepted(void *opaque, const yonder_scripts_t *target, const char *url)
{
    (void)opaque;
    Page *p = s_pages_followed > 0 ? page_of_host(target) : NULL;
    if (p != NULL && !(url != NULL && (code_scheme(url) || (page_place(p, url) && followed_leaves(p)))))
        followed_drop(p);
}
