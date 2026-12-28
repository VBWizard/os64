// followed.inc: a frame's own links and forms, the page's own aimed at one
// of its frames or at a window, and which frame a name names (IFRAME.md
// § As built, F.10.3). Included by yonder.c; the scripted host includes
// yonder.c whole.
//
// A LINK FOLLOWED OR A FORM SENT IN A FRAME, or in the page and aimed
// elsewhere, is read whole as its click or its submission acts, by libdom
// (the `follow` option) or by yonder where the click has no activation of
// libdom's, and aimed there and then: at its own document, that document's
// parent or the page (admit.h), at the frame its target names (§ A name),
// or at a window, new or opened by that name, which is asked for at once
// (windows_aimed). Aimed at a Page it waits there and is performed in the
// frames' turn, after the asking task, by the door a script's `location`
// takes (page_navigate).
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
// Chrome 159 and Firefox). A javascript: address does not wait here and lets
// go of nothing: it is the frame's own ask (§ A frame's javascript: address).

typedef struct Followed {
    os64_page_request_t request;        // what is sent; the root's request or a frame's load takes its body
    // The asker as it stood at the ask: its address (the Referer), base,
    // origin, encryption and sandbox word (`restrictions`). The snapshot's
    // other fields are the policy's and are not written.
    os64_dom_frame_nav_snapshot_t from;
    // `activated`: a person's act, or the asker's activation live (PageAsk).
    bool by_person, activated, replace;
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
                   .request = &f->request, .way = f->way, .sandbox = (uint32_t)f->from.restrictions,
                   .activated = f->activated};
    page_navigate(p, f->url, &ask);
    followed_free(f);
}

// Whether `url`, resolved, which writes its scheme small, is code.
static bool code_scheme(const char *url)
{
    return os64_strlen(url) >= 11 && os64_memcmp(url, "javascript:", 11) == 0;
}

// Whether a window can be started or sent at `url`, resolved. A window runs
// no javascript: address (links_open), a blob: one names an entry of this
// process's, and an address yonder does not fetch (mailto:) would leave a
// window with nothing in it: the document that asked says so instead.
static bool window_loads(const char *url)
{
    char scheme[OS64_URL_SCHEME_MAX];
    return os64_url_scheme_of(url, scheme, sizeof(scheme)) &&
           (os64_streq(scheme, "http") || os64_streq(scheme, "https") || os64_streq(scheme, "file") ||
            os64_streq(scheme, "about"));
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

// Whether `asker`'s document, of `origin`, may navigate `target`
// (yonder_may_navigate). A target is familiar when its document, or one
// above it, is of that origin; the asker is one above its own frames
// whatever its origin compares equal to (an opaque one no binding was made
// with equals nothing).
static yonder_nav_verdict_t page_may_navigate(Page *asker, Page *target, const way_origin_t *origin, bool activated)
{
    yonder_nav_to_t to = target == asker ? YONDER_NAV_SELF : target->parent == NULL ? YONDER_NAV_TOP : YONDER_NAV_OTHER;
    bool familiar = false;
    for (Page *p = target; p != NULL; p = p->parent) {
        way_origin_t own;
        frame_js_origin(p, &own);
        familiar = familiar || p == asker || way_origin_same(&own, origin);
        // Asked of every ancestor, familiar by then or not: a sandbox lets
        // its document navigate the frames under it, which may be of its
        // own origin, and no other.
        if (p == asker && p != target)
            to = YONDER_NAV_DESCENDANT;
    }
    return yonder_may_navigate(asker->sandbox, to, activated, familiar);
}

// ── A name ──────────────────────────────────────────────────────────────
//
// WHICH PAGE A NAME NAMES, for a link's or a form's target and for
// window.open's (windows_named): the asker itself, then its own frames,
// then the page and every frame of it, each in shadow-including tree order
// with a frame's own frames before the next (HTML's "choosing a
// navigable"). A frame of that name the asker may not navigate is passed
// over; the page is not, and the navigation is judged where it is made. A
// frame inserted, or taken out and put back, in the task under way is born
// here if that task's end has not come to it (frames_match), as a script
// reading it would have it born (frame_wanted); one whose insertion has not
// come to it yet is no window and has no name. No script runs in any of
// this.

// The name of `p`'s window, `*length` bytes that may hold NULs; NULL for
// none. A context's own name, which a script may have changed; with no
// context to hold it, a frame's as it was born and the page's as it was
// carried here. A frame has none until a script touches it, and none once
// the page's scripts have ended, when it still shows its document and is
// still aimed at.
static const char *page_name(Page *p, size_t *length)
{
    const char *name;
    if (p->parent == NULL) {
        name = yonder_scripts_window_name(page_scripts(p), length);
        return name != NULL ? name : window_name_kept(length);
    }
    os64_dom_t *binding = p->frame_host != NULL ? yonder_frame_binding(p->frame_host) : NULL;
    if (binding != NULL)
        return os64_dom_window_name(binding, length);
    name = p->frame_name;
    *length = name != NULL ? os64_strlen(name) : 0;
    return name;
}

typedef struct {
    Page *asker;
    way_origin_t origin;        // the asker's document's
    const char *name;
    size_t length;
} NameAsk;

static bool name_names(const NameAsk *ask, Page *p)
{
    size_t length;
    const char *name = page_name(p, &length);
    return name != NULL && length == ask->length && os64_memcmp(name, ask->name, length) == 0 &&
           (p->parent == NULL ||
            page_may_navigate(ask->asker, p, &ask->origin, false) == YONDER_NAV_ALLOWED);
}

static Page *named_under(const NameAsk *ask, Page *p)
{
    const os64_html_document_t *doc = frames_doc(p);
    if (doc == NULL || (p->first_child == NULL && os64_html_iframe_placed(doc) == p->frames_placed))
        return NULL;
    const os64_html_node_t *root = doc->document;
    for (const os64_html_node_t *n = root; n != NULL; n = os64_html_shadow_including_next(root, n)) {
        if (!frames_iframe(n))
            continue;
        Page *c = frames_child_of(p, n);
        if (c != NULL && yonder_frame_removed(c->frame_host)) {
            frames_going(c, true);
            c = NULL;
        }
        if (c == NULL && !os64_dom_frame_unturned(yonder_scripts_binding(page_host(p)), n))
            c = frames_birth(p, doc, n);
        if (c == NULL)
            continue;
        if (name_names(ask, c))
            return c;
        Page *in = named_under(ask, c);
        if (in != NULL)
            return in;
    }
    return NULL;
}

// NULL for a name nobody has, and for every name but the page's own while
// its frames are not Pages (`frames` off).
static Page *named_target(Page *asker, const char *name, size_t length)
{
    if (length == 0)
        return NULL;
    NameAsk ask = {.asker = asker, .name = name, .length = length};
    frame_js_origin(asker, &ask.origin);
    if (name_names(&ask, asker))
        return asker;
    if (!s_frames_switch)
        return NULL;
    Page *found = named_under(&ask, asker);
    Page *root = page_root(asker);
    if (found == NULL && root != asker)
        found = name_names(&ask, root) ? root : named_under(&ask, root);
    return found;
}

// The Page a link or a form of document `p` goes to through `door`; NULL
// for a window, a new one or the one opened by its name. Decided once, as
// the link or the form acts: a page's own ask that waits in its binding is
// not looked up again when it is performed. What is aimed at a window goes
// in `p` itself where no window can take it (`fit`: an address one cannot
// load, or a form with more to send than the record to it holds,
// WINDOW_OPEN.md § 9), and, under
// `popups = off`, where none of its name is open. With `frames` off a
// name is not looked up (named_target), so a window opened for it might
// take what a frame of the page should have, and `p` keeps it.
// `*too_large`, set when it is that size which keeps it in `p`.
typedef enum { WINDOW_FITS, WINDOW_CANNOT_LOAD, WINDOW_TOO_LARGE } window_fit_t;
static Page *aimed_page(Page *p, admit_t door, window_fit_t fit, bool *too_large)
{
    switch (door.door) {
    case ADMIT_PARENT:
        return p->parent != NULL ? p->parent : p;
    case ADMIT_TOP:
        return page_root(p);
    case ADMIT_NAMED: {
        Page *found = named_target(p, door.name, os64_strlen(door.name));
        if (found != NULL)
            return found;
        if (!s_frames_switch)
            return p;
        break;
    }
    case ADMIT_BLANK:
        break;
    default:
        return p;
    }
    if (fit == WINDOW_CANNOT_LOAD)
        return p;
    if (s_popups != LINKS_POPUPS_OFF || (door.door == ADMIT_NAMED && windows_finds(p, door.name))) {
        // A sandbox that refuses the window refuses it at any size
        // (windows_ask says it): nothing is sent in place of it.
        if (fit == WINDOW_FITS || (p->sandbox & (WAY_SANDBOX_AUXILIARY | WAY_SANDBOX_PROPAGATES)))
            return NULL;
        *too_large = true;
    }
    s_aimed_in_place++;
    return p;
}

// The Page a link read as its click left it goes to, or a form as it was
// sent: the document's own for one that goes nowhere.
static Page *link_aimed(Page *p, const os64_page_link_ask_t *link)
{
    if (link == NULL)
        return p;
    const char *url = link->href.refused == OS64_PAGE_REASON_OK ? link->href.url : NULL;
    bool too_large;
    return aimed_page(p, admit_door(link->target, link->rel),
                      url != NULL && window_loads(url) ? WINDOW_FITS : WINDOW_CANNOT_LOAD, &too_large);
}

// What a window can take of a form's request: an address it can load, and
// of a POST a type and a body the record to the window holds (owl.h).
static window_fit_t form_fits_window(const os64_page_request_t *request)
{
    if (request->url == NULL || !window_loads(request->url))
        return WINDOW_CANNOT_LOAD;
    return request->body_len <= OWL_BODY_MAX &&
                   (request->content_type == NULL || os64_strlen(request->content_type) <= OWL_CONTENT_TYPE_MAX)
               ? WINDOW_FITS
               : WINDOW_TOO_LARGE;
}

// A form kept in its own place by its size carries that word with its
// request (os64_page_request_t.in_place), and hides its page if the window
// would have (rel=noreferrer): where the answer is shown changes nothing
// about who is told.
static Page *form_aimed(Page *p, os64_page_form_ask_t *ask)
{
    if (ask == NULL || ask->verdict != OS64_PAGE_NAVIGATE)
        return p;
    const admit_t door = admit_door(ask->target, ask->rel);
    Page *target = aimed_page(p, door, form_fits_window(&ask->request), &ask->request.in_place);
    ask->request.no_referrer = ask->request.in_place && door.noreferrer;
    return target;
}

// `address`, a javascript: address of the document `from` describes, that
// of `asker`, asked of `target`'s document.
static void followed_code(Page *asker, Page *target, const char *address, const os64_dom_frame_nav_snapshot_t *from,
                          bool by_person)
{
    if (!page_runs_scripts(target) || (target->parent == NULL && page_scripts(target) == NULL)) {
        yonder_diag_failed(frames_diag(asker), "navigation",
                           "not run: a javascript: address aimed at a document whose scripts are off or have stopped");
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
    if (!way_origin_same(&own, &from->source_origin))
        yonder_diag_failed(frames_diag(target), "navigation",
                           "not run: a javascript: address aimed at the page by a frame of another origin");
    else if (!yonder_scripts_address(page_scripts(target), address, NULL))
        say_failed(frames_diag(target), "script javascript:", "the link's script could not be queued");
}

// `url` with `fragment` behind a '#', in `out`. False when it does not fit.
static bool followed_address(const char *url, const char *fragment, bool has_fragment, char *out, size_t cap)
{
    if (os64_strcopy(out, cap, url) >= cap)
        return false;
    size_t n = os64_strlen(out);
    return !has_fragment || fragment == NULL ||
           (size_t)os64_snprintf(out + n, cap - n, "#%s", fragment) < cap - n;
}

// A link (`link`) or a form of document `c`, a frame's or the page's own
// aimed elsewhere, read as it acted, goes to `target` (aimed_page of
// `door`), or, for NULL, to a window (windows_aimed): `request`, taken
// here, `blob` the entry a blob: address named, `by_person` a press or a
// submission of theirs. In a Page `rel=noreferrer` empties a link's
// Referer, and not a form's, as Chrome 159 sends them, but for a form that
// a window could not take (form_aimed); a window's is windows_ask's. A
// local page's address is not a Referer and stays, being what lets it name
// another file.
static void frame_followed(Page *c, Page *target, os64_page_request_t *request, admit_t door, bool link,
                           os64_dom_blob_t *blob, bool by_person)
{
    const bool code = os64_streq(request->scheme, "javascript");
    char address[OS64_FETCH_URL_MAX];
    if (request->url == NULL ||
        !followed_address(request->url, request->fragment, request->has_fragment, address, sizeof(address))) {
        say_failed(frames_diag(c), link ? "link refused" : "form refused",
                   os64_page_reason_name(OS64_PAGE_REASON_TOO_LONG));
        os64_page_request_free(request);
        return;
    }
    if (target == NULL) {
        links_sent_t sent = {.type = request->content_type, .body = request->body, .body_length = request->body_len,
                             .downgrade = page_encrypted(c) && os64_streq(request->scheme, "http"),
                             .no_referrer = door.noreferrer};
        windows_aimed(c, address, request->method == OS64_PAGE_METHOD_POST ? &sent : NULL, door, by_person);
        os64_page_request_free(request);
        return;
    }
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
    f->from.restrictions = c->sandbox;
    os64_strcopy(f->url, os64_strlen(address) + 1, address);
    // A document no script has run in keeps no activation but its Page's.
    yonder_scripts_t *host = page_host(c);
    const bool activated = by_person || (host != NULL ? yonder_scripts_activation_transient(host)
                                                      : c->touched && yonder_now_us() - c->touched_us <=
                                                                          YONDER_ACTIVATION_US);
    const yonder_nav_verdict_t verdict = page_may_navigate(c, target, &f->from.source_origin, activated);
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
    if (((link && door.noreferrer) || f->request.no_referrer) &&
        !(os64_strlen(f->from.source_url) >= 7 && os64_memcmp(f->from.source_url, "file://", 7) == 0))
        f->from.source_url[0] = '\0';
    f->by_person = by_person;
    f->activated = activated;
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

// A link of document `c`'s, as its click left it (NULL: no memory to read
// it), going to `target` (link_aimed). A blob: one with `download` is a
// download, as the page's own is.
static void frame_link_followed(Page *c, Page *target, const os64_page_link_ask_t *link, os64_dom_blob_t *blob,
                                bool by_person)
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
    frame_followed(c, target, &request, admit_door(link->target, link->rel), true, blob, by_person);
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
    return link->same_document && link->href.has_fragment;
}

// libdom's `follow` (dom.h), of the document of `source`: a frame's is
// taken here whatever comes of it, and so is the page's own aimed at one of
// its frames or at a window; the rest of the page's own is its binding's. A
// frame its own click's listener took away or put elsewhere (going, though
// its element may stand in the page again) follows nothing.
static bool script_followed(const yonder_scripts_t *source, const os64_dom_follow_t *ask)
{
    Page *p = page_of_host(source);
    if (p == NULL)
        return false;
    const bool form = ask->kind == OS64_DOM_NAVIGATE_SUBMIT;
    if (p->parent != NULL && page_gone_for_input(p)) {
        os64_page_form_ask_free(ask->form);
    } else {
        Page *target = form ? form_aimed(p, ask->form) : link_aimed(p, ask->link);
        if (p->parent == NULL && target == p) {
            if (form || !root_link_beside(page_scripts(p), p, ask->link))
                return false;
        } else if (form) {
            form_sent(p, target, ask->form, NAV_GO, ask->user_activated ? WAY_BY_PERSON : WAY_BY_PAGE);
        } else {
            frame_link_followed(p, target, ask->link, ask->blob, ask->user_activated);
        }
    }
    os64_page_link_ask_free(ask->link);
    os64_dom_blob_release(ask->blob);
    return true;
}

static bool script_follow(void *opaque, const yonder_scripts_t *source, const os64_dom_follow_t *ask)
{
    (void)opaque;
    s_follow_answering = true;
    bool taken = script_followed(source, ask);
    s_follow_answering = false;
    return taken;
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
