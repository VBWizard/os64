#include "icon.h"
#include "icon_job.h"

// ── A page's icon (PAGE_ICON.md) ────────────────────────────────────────
//
// Asked for once the page's `load` has fired, as other browsers ask, whether
// or not anybody looks at it: the links of its `head`, or /favicon.ico when
// none names one, one request at a time in icon.c's order. The pool fetches,
// decodes and draws it (icon_job.h); the picture is shown at the address
// field's left. The table below remembers it for the site's next page.
//
// THE STATES. No PageIcon: `load` has not fired, or the page is of a kind
// that has no icon (page_icon_begin), and nothing is asked. A PageIcon with
// `id`: one address is with the pool. With none: the walk is over, and what
// it found, if anything, is shown. The page's going (page_icon_free) ends any
// of them, and with it a request that is out: the pool cancels the job and
// frees its product, so what it would have brought is never seen.

struct PageIcon {
    // The document the links are of, its document element held: the links are
    // read again only while both are the page's, so what document.open()
    // writes over the page is not asked for (Chrome 159).
    os64_html_document_t *doc;
    const os64_html_node_t *root;
    os64_html_reader_t *reader;     // NULL without the memory: the links are not read again
    uint64_t version;               // the document's when it was last read
    yonder_icon_link_t *links;      // their addresses this struct's own
    size_t n;
    yonder_icon_walk_t walk;
    os64_work_id_t id;
    // A Reload asks again for a picture the table holds, while it shows it.
    bool reload;
    bool any;                       // `pixels` are shown, of `shown`, whose mark is `mark`
    yonder_icon_pixels_t pixels;
    char *shown;
    uint32_t mark;
    uint64_t moved;                 // s_icon_moves when `pixels` were last given
    // For the record, of the walk of `links`: addresses given to the pool,
    // and links that gave nothing, with why the last one did not.
    int32_t asked, failed;
    char why[64];
    char how[96];                   // the picture shown, in the record's words
};
static uint64_t s_icon_moves;

// The most links of one page read: past it the rest are not looked at.
#define ICON_LINKS_MAX 128

// THE ICONS OF THE SITES SEEN, in this window's memory: a site's second page
// asks for nothing, whatever the first answer said of caching, and an
// address that was not there (404) is not asked for again (Chrome 159).
// Keyed by the page's origin and the icon's address.
#define ICON_TABLE 128
typedef struct {
    char *key;                      // NULL for an empty entry
    yonder_icon_pixels_t *pixels;   // NULL: there is no such icon
    uint32_t mark, width, height;
    uint64_t used;
} IconKnown;
static IconKnown s_icons_known[ICON_TABLE];
static uint64_t s_icons_uses;

// `address`'s key in the table for a page of origin `from`, os64_malloc'd.
// NULL for one the table does not keep: an opaque origin names no site, and
// a data: or blob: address costs no request.
static char *icon_key(const way_origin_t *from, const char *address)
{
    char origin[WAY_ORIGIN_TEXT_MAX];
    if (from->opaque || os64_memcmp(address, "http", 4) != 0 ||
        !way_origin_serialize(from, origin, sizeof(origin)))
        return NULL;
    size_t room = os64_strlen(origin) + 1 + os64_strlen(address) + 1;
    char *key = os64_malloc(room);
    if (key != NULL)
        os64_snprintf(key, room, "%s %s", origin, address);
    return key;
}

static IconKnown *icon_known(const char *key)
{
    for (size_t i = 0; key != NULL && i < ICON_TABLE; i++)
        if (s_icons_known[i].key != NULL && os64_streq(s_icons_known[i].key, key)) {
            s_icons_known[i].used = ++s_icons_uses;
            return &s_icons_known[i];
        }
    return NULL;
}

// `icon`, which came or was not there (404), remembered under `key`, which
// is the table's from here. The entry used longest ago makes room. Without
// memory nothing is remembered.
static void icon_remember(char *key, const yonder_icon_t *icon)
{
    if (key == NULL)
        return;
    IconKnown *k = icon_known(key);
    for (size_t i = 0; k == NULL && i < ICON_TABLE; i++)
        if (s_icons_known[i].key == NULL)
            k = &s_icons_known[i];
    if (k == NULL) {
        k = &s_icons_known[0];
        for (size_t i = 1; i < ICON_TABLE; i++)
            if (s_icons_known[i].used < k->used)
                k = &s_icons_known[i];
    }
    yonder_icon_pixels_t *pixels = icon->ok ? os64_malloc(sizeof(*pixels)) : NULL;
    if (icon->ok && pixels == NULL) {
        os64_free(key);
        return;
    }
    if (pixels != NULL)
        *pixels = icon->pixels;
    os64_free(k->key);
    os64_free(k->pixels);
    *k = (IconKnown){key, pixels, icon->mark, icon->width, icon->height, ++s_icons_uses};
}

static void icons_forget(void)
{
    for (size_t i = 0; i < ICON_TABLE; i++) {
        os64_free(s_icons_known[i].key);
        os64_free(s_icons_known[i].pixels);
        s_icons_known[i] = (IconKnown){0};
    }
}

static void icon_links_free(yonder_icon_link_t *links, size_t n)
{
    for (size_t i = 0; i < n; i++)
        os64_free((char *)links[i].url);
    os64_free(links);
}

static void page_icon_free(Page *p)
{
    PageIcon *icon = p->icon;
    if (icon == NULL)
        return;
    p->icon = NULL;
    if (icon->id != 0 && g.pool != NULL)
        os64_work_cancel(g.pool, icon->id);
    os64_html_reader_free(icon->reader);
    if (icon->root != NULL)
        os64_html_release(icon->doc, icon->root);
    icon_links_free(icon->links, icon->n);
    os64_free(icon->shown);
    os64_free(icon);
}

// The icon shown for `p`, as a Favorite keeps it (yonder_icon_text), or NULL.
static char *page_icon_text(const Page *p)
{
    return p->icon != NULL && p->icon->any ? yonder_icon_text(&p->icon->pixels) : NULL;
}

static void icon_fact(Page *p)
{
    PageIcon *icon = p->icon;
    char line[512];
    int n = os64_snprintf(line, sizeof(line), "%s", icon->any ? icon->how : "none");
    if (icon->any && n > 0 && (size_t)n < sizeof(line)) {
        char named[256];
        n += os64_snprintf(line + n, sizeof(line) - (size_t)n, " %s",
                           picture_name(icon->shown, 200, named, sizeof(named)));
    }
    if (n > 0 && (size_t)n < sizeof(line))
        n += os64_snprintf(line + n, sizeof(line) - (size_t)n, "; %d of %lu asked for%s", (int)icon->asked,
                           (unsigned long)icon->n, icon->id != 0 ? ", one still out" : "");
    if (icon->failed > 0 && n > 0 && (size_t)n < sizeof(line))
        os64_snprintf(line + n, sizeof(line) - (size_t)n, "; %d gave nothing, the last: %s", (int)icon->failed,
                      icon->why);
    yonder_diag_fact(frames_diag(p), "icon", line);
}

static void icon_failed(PageIcon *icon, const char *why)
{
    icon->failed++;
    os64_strcopy(icon->why, sizeof(icon->why), why);
}

// The picture at `address` is the one shown.
static void icon_show(PageIcon *icon, const char *address, const yonder_icon_pixels_t *pixels, uint32_t mark,
                      uint32_t width, uint32_t height, const char *from)
{
    char *shown = copy_text(address);
    if (shown == NULL) {
        icon_failed(icon, "no memory");
        return;
    }
    os64_free(icon->shown);
    icon->shown = shown;
    icon->pixels = *pixels;
    icon->any = true;
    icon->mark = mark;
    icon->moved = ++s_icon_moves;
    os64_snprintf(icon->how, sizeof(icon->how), "shown, %ux%u, %s,", width, height, from);
}

// Hands `address` to the pool, NULL when it is with it and why it is not
// otherwise. The link's own `crossorigin` and `referrerpolicy` say nothing
// of the request (Chrome 159): it is the document's, as a picture's is.
static const char *icon_submit(Page *p, const char *address)
{
    way_origin_t from;
    request_origin(p, 0, &from);
    bool data = data_address(address, os64_strlen(address)), blob = os64_memcmp(address, "blob:", 5) == 0;
    bool file = os64_memcmp(address, "file:", 5) == 0;
    // The pool's reader asks this again of the job's own asker
    // (yonder_local_read).
    if (file && way_file_refused(&from, address))
        return YONDER_LOCAL_REFUSED_WHY;
    if (!file && !data && !blob && os64_memcmp(address, "http", 4) != 0)
        return "an address yonder does not ask for";
    // An https page's http icon is not asked for, where its picture is asked
    // for over https (Chrome 159).
    if (way_mixed_blocked(&from, address) ||
        (request_prohibits_mixed(p) && os64_memcmp(address, "http:", 5) == 0 && !way_url_trustworthy(address)))
        return "http on an https page";
    yonder_icon_job_t *job = g.pool != NULL ? os64_calloc(1, sizeof(*job)) : NULL;
    if (job == NULL)
        return "no memory or no worker to ask for it";
    yonder_picture_job_t *j = &job->picture;
    j->kind = YONDER_JOB_ICON;
    j->generation = p->identity;
    j->agent = g.way.agent;
    j->svg_enabled = p->modern;
    j->dark = s_dark;
    j->reduced_motion = s_reduce_motion;
    j->prohibits_mixed = request_prohibits_mixed(p);
    if (data && (j->data_url = copy_text(address)) == NULL) {
        yonder_icon_release(job, NULL);
        return "no memory";
    }
    if (!data) {
        os64_strcopy(j->url, sizeof(j->url), address);
        j->blob = picture_blob(p, address);
    }
    j->hooks.jar = g.way.jar;
    j->hooks.cache = g.cache;
    hooks_name(&j->hooks, page_referrer(p));
    hooks_ask_from(&j->hooks, &from, WAY_DEST_ICON);
    j->tap = net_tap(frames_diag(p), YONDER_NET_ICON, "a picture's bytes are not kept");
    j->hooks.tap = yonder_net_tap_calls(j->tap);
    os64_work_t work = {yonder_icon_run, yonder_icon_release, job, PICTURE_RESERVE};
    p->icon->id = pool_give(&work, frames_diag(p));
    if (p->icon->id == 0) {
        yonder_icon_release(job, NULL);
        return "the workers would not take it";
    }
    return NULL;
}

// The walk on to its next request or its end.
static void icon_step(Page *p)
{
    PageIcon *icon = p->icon;
    const yonder_icon_link_t *link;
    way_origin_t from;
    request_origin(p, 0, &from);
    while (icon->id == 0 && (link = yonder_icon_walk_next(&icon->walk)) != NULL) {
        char *key = icon_key(&from, link->url);
        const IconKnown *k = icon_known(key);
        os64_free(key);
        if (k != NULL && k->pixels == NULL) {
            icon_failed(icon, "HTTP 404, known from before");
            continue;
        }
        if (k != NULL && !icon->reload) {
            if (yonder_icon_walk_came(&icon->walk, k->mark))
                icon_show(icon, link->url, k->pixels, k->mark, k->width, k->height, "known from before");
            continue;
        }
        if (k != NULL && !icon->any)
            icon_show(icon, link->url, k->pixels, k->mark, k->width, k->height, "known from before");
        const char *why = icon_submit(p, link->url);
        if (why != NULL)
            icon_failed(icon, why);
        else
            icon->asked++;
    }
    icon_fact(p);
}

// A request's answer, from the pool: the one that is out, since a page or a
// walk that ends cancels its own.
static void icon_arrived(const yonder_icon_job_t *job, const yonder_icon_t *got)
{
    const char *address = job->picture.data_url != NULL ? job->picture.data_url : job->picture.url;
    Page *p = page_of_identity(job->picture.generation);
    PageIcon *icon = p != NULL ? p->icon : NULL;
    if (icon == NULL)
        return;
    icon->id = 0;
    if (got != NULL && (got->ok || got->gone))
        icon_remember(icon_key(&job->picture.hooks.metadata.origin, address), got);
    if (got == NULL || !got->ok)
        icon_failed(icon, got != NULL ? got->why : "no memory");
    else if (yonder_icon_walk_came(&icon->walk, got->mark))
        icon_show(icon, address, &got->pixels, got->mark, got->width, got->height,
                  !got->fetched                       ? "the page's own"
                  : got->served == WAY_SERVED_KEPT ? "kept"
                                                      : "network");
    icon_step(p);
}

// Where `doc`'s icon links are looked for: an HTML document's `head`, and
// the whole of a document of another kind, an SVG drawing with an XHTML
// `link` in it. NULL for nowhere.
static const os64_html_node_t *icon_links_root(const os64_html_document_t *doc)
{
    const os64_html_node_t *root = os64_html_document_element(doc);
    if (root == NULL || root->ns != OS64_HTML_NS_HTML || root->tag != OS64_HTML_TAG_HTML)
        return root;
    for (const os64_html_node_t *n = root->first_child; n != NULL; n = n->next)
        if (n->kind == OS64_HTML_ELEMENT && n->ns == OS64_HTML_NS_HTML && n->tag == OS64_HTML_TAG_HEAD)
            return n;
    return NULL;
}

// `p`'s icon links in document order, os64_malloc'd, `*n` of them. NULL for
// none, and for no memory.
static yonder_icon_link_t *icon_links(Page *p, size_t *n)
{
    const os64_html_document_t *doc = page_doc(p);
    const os64_html_node_t *root = icon_links_root(doc);
    yonder_icon_link_t *links = NULL;
    size_t cap = 0;
    *n = 0;
    garb_env_t view = css_view(g.view.bounds.w, g.view.bounds.h, g.zoom);
    view.scripting = page_scripting(p);
    for (const os64_html_node_t *at = root; at != NULL && *n < ICON_LINKS_MAX;) {
        if (at->kind == OS64_HTML_ELEMENT && at->ns == OS64_HTML_NS_HTML && at->tag == OS64_HTML_TAG_LINK) {
            const os64_html_attr_t *rel = os64_html_attr(at, "rel"), *href = os64_html_attr(at, "href");
            const os64_html_attr_t *media = os64_html_attr(at, "media"), *sizes = os64_html_attr(at, "sizes");
            char *url = NULL;
            if (rel != NULL && yonder_icon_rel(rel->value) && href != NULL && href->value[0] != '\0' &&
                (media == NULL || garb_media_text_matches(media->value, view)))
                url = os64_page_resolve_in_alloc(doc, p->way.url, href->value);
            if (url != NULL) {
                yonder_icon_link_t *grown = links;
                if (*n == cap && (grown = os64_realloc(links, (cap + 8) * sizeof(*links))) != NULL) {
                    links = grown;
                    cap += 8;
                }
                if (grown == NULL)
                    os64_free(url);
                else
                    links[(*n)++] = (yonder_icon_link_t){
                        .url = url, .mark = yonder_icon_sizes_mark(sizes != NULL ? sizes->value : NULL)};
            }
        }
        const os64_html_node_t *next = at->first_child;
        while (next == NULL && at != root) {
            next = at->next;
            if (next == NULL)
                at = at->parent;
        }
        at = next;
    }
    return links;
}

// The page on screen has fired its `load`: its icon is looked for. A page of
// a site with no link that names one is asked for /favicon.ico; a file's only
// for what its links name; a page of any other address, this browser's own
// among them, for nothing.
static void page_icon_begin(Page *p)
{
    bool http = os64_memcmp(p->way.url, "http:", 5) == 0 || os64_memcmp(p->way.url, "https:", 6) == 0;
    bool links = http || os64_memcmp(p->way.url, "file:", 5) == 0;
    os64_html_document_t *doc = (os64_html_document_t *)page_doc(p);
    // A second `load`, of what document.open() wrote over the page, asks for
    // nothing (Chrome 159).
    if (p->icon != NULL || doc == NULL || !links)
        return;
    PageIcon *icon = os64_calloc(1, sizeof(*icon));
    if (icon == NULL)
        return;
    p->icon = icon;
    icon->reload = p->reloaded;
    icon->doc = doc;
    icon->root = os64_html_document_element(doc);
    if (icon->root != NULL)
        os64_html_hold(doc, icon->root);
    icon->version = os64_html_version(doc);
    icon->reader = os64_html_reader_new(doc, icon->version);
    icon->links = icon_links(p, &icon->n);
    if (icon->n == 0 && http) {
        way_origin_t site;
        char address[WAY_ORIGIN_TEXT_MAX + 16];
        way_origin_of(p->way.url, 0, &site);
        if (way_origin_serialize(&site, address, WAY_ORIGIN_TEXT_MAX)) {
            os64_free(icon->links);
            size_t n = os64_strlen(address);
            os64_strcopy(address + n, sizeof(address) - n, "/favicon.ico");
            char *url = copy_text(address);
            icon->links = url != NULL ? os64_calloc(1, sizeof(*icon->links)) : NULL;
            if (icon->links != NULL) {
                icon->links[0] = (yonder_icon_link_t){.url = url, .mark = YONDER_ICON_MARK_FULL};
                icon->n = 1;
            } else {
                os64_free(url);
            }
        }
    }
    yonder_icon_walk_begin(&icon->walk, icon->links, icon->n, NULL, 0);
    icon_step(p);
}

// Whether `e` may have changed which links the page has, or what they name.
static bool icon_change(const Page *p, const os64_html_change_entry_t *e)
{
    const os64_html_node_t *at = e->target;
    if (at == NULL)
        return true;
    if (e->kind == OS64_HTML_CHANGE_CHILDREN)
        return at->kind == OS64_HTML_DOCUMENT || at == p->icon->root || at == icon_links_root(page_doc(p));
    return e->kind == OS64_HTML_CHANGE_ATTR && at->ns == OS64_HTML_NS_HTML &&
           (at->tag == OS64_HTML_TAG_LINK || at->tag == OS64_HTML_TAG_BASE);
}

// The end of a turn: links the page's scripts changed are read again, once
// however many times they changed, and a walk of the new ones begins when
// they are others. No link left asks for nothing, and the picture stays.
static void page_icon_follow(Page *p)
{
    PageIcon *icon = p->icon;
    const os64_html_document_t *doc = page_doc(p);
    if (icon == NULL || icon->reader == NULL || doc != icon->doc || os64_html_version(doc) == icon->version)
        return;
    icon->version = os64_html_version(doc);
    const os64_html_change_entry_t *e = NULL;
    bool changed = os64_html_changes(icon->reader, &e) < 0;
    for (; e != NULL && !changed; e = e->next)
        changed = icon_change(p, e);
    if (!changed || os64_html_document_element(doc) != icon->root)
        return;
    size_t n;
    yonder_icon_link_t *links = icon_links(p, &n);
    bool same = n == icon->n;
    for (size_t i = 0; same && i < n; i++)
        same = links[i].mark == icon->links[i].mark && os64_streq(links[i].url, icon->links[i].url);
    if (n == 0 || same) {
        icon_links_free(links, n);
        return;
    }
    if (icon->id != 0 && g.pool != NULL)
        os64_work_cancel(g.pool, icon->id);
    icon->id = 0;
    icon->asked = icon->failed = 0;
    icon->reload = false;
    icon_links_free(icon->links, icon->n);
    icon->links = links;
    icon->n = n;
    yonder_icon_walk_begin(&icon->walk, links, n, icon->any ? icon->shown : NULL, icon->mark);
    icon_step(p);
}

// ── On the glass ────────────────────────────────────────────────────────
//
// The picture beside the address field: the page's icon; while the page has
// not found its own, that of the page before it when both are one site's, so
// it does not blink as a person goes from page to page; else the icon set's
// picture of a file.

static struct {
    yonder_icon_pixels_t pixels;
    bool any;
    char site[WAY_ORIGIN_TEXT_MAX];      // whose icon it is
    uint64_t serial, state;         // the page and its icon's state it was worked out for
} s_icon_face;

static void icon_face_follow(void)
{
    const Page *p = &g.page;
    const PageIcon *icon = p->icon;
    enum { UNDECIDED_WAITING, UNDECIDED_ASKING, NOTHING, MOVED };
    uint64_t state = icon == NULL ? UNDECIDED_WAITING
                   : icon->any    ? MOVED + icon->moved
                   : icon->id     ? UNDECIDED_ASKING
                                  : NOTHING;
    if (s_icon_face.serial == g.page_serial && s_icon_face.state == state)
        return;
    s_icon_face.serial = g.page_serial;
    s_icon_face.state = state;
    way_origin_t at;
    char site[WAY_ORIGIN_TEXT_MAX] = "";
    way_origin_of(p->way.url, 0, &at);
    if (at.opaque || !way_origin_serialize(&at, site, sizeof(site)))
        site[0] = '\0';
    if (state >= MOVED) {
        s_icon_face.any = true;
        s_icon_face.pixels = icon->pixels;
        os64_strcopy(s_icon_face.site, sizeof(s_icon_face.site), site);
    } else if (state == NOTHING || site[0] == '\0' || !os64_streq(site, s_icon_face.site)) {
        if (!s_icon_face.any)
            return;
        s_icon_face.any = false;
        s_icon_face.site[0] = '\0';
    } else {
        return;
    }
    os64_ui_mark_dirty(&g.ui, &g.icon);
}
