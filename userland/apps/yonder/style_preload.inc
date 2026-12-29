// Document-owned style preloads. A staged or measured stylesheet table borrows
// this account; response bytes remain here until a live consumer completes.

static bool style_request_read(const os64_html_node_t *node, StyleRequest *r)
{
    *r = (StyleRequest){.mode = WAY_MODE_NO_CORS, .credentials = WAY_CREDENTIALS_INCLUDE,
                        .policy = WAY_POLICY_UNSAID};
    if (node == NULL)
        return true;
    const os64_html_attr_t *cors = os64_html_attr(node, "crossorigin");
    if (cors != NULL) {
        r->mode = WAY_MODE_CORS;
        r->credentials = os64_streq_nocase(cors->value, "use-credentials")
                         ? WAY_CREDENTIALS_INCLUDE : WAY_CREDENTIALS_SAME_ORIGIN;
    }
    r->policy = element_policy(node, WAY_POLICY_WRITER_PLAIN);
    const os64_html_attr_t *integrity = os64_html_attr(node, "integrity");
    if (integrity != NULL && integrity->value[0] != '\0') {
        r->integrity = copy_text(integrity->value);
        if (r->integrity == NULL)
            return false;
    }
    return true;
}

static bool style_request_same(const StyleRequest *a, const StyleRequest *b)
{
    return a->mode == b->mode && a->credentials == b->credentials && a->policy == b->policy &&
           os64_streq(a->integrity != NULL ? a->integrity : "", b->integrity != NULL ? b->integrity : "");
}

static void style_job_request(Page *p, const StyleRequest *r, const char *url, yonder_sheet_job_t *job)
{
    const os64_html_document_t *doc = page_doc(p);
    job->kind = YONDER_JOB_SHEET;
    job->agent = g.way.agent;
    os64_strcopy(job->url, sizeof(job->url), url);
    if (doc->charset != NULL)
        os64_strcopy(job->environment, sizeof(job->environment), doc->charset);
    job->quirks = doc->quirks == OS64_HTML_QUIRKS;
    request_origin(p, p->document, &job->request.origin);
    job->request.prohibits_mixed = request_prohibits_mixed(p);
    job->request.mode = r->mode;
    job->request.credentials = r->credentials;
    os64_strcopy(job->request.method, sizeof(job->request.method), "GET");
    job->hooks.jar = g.way.jar;
    job->hooks.cache = g.cache;
    hooks_name(&job->hooks, referrer_as(page_referrer(p), r->policy));
    job->request.policy = job->hooks.policy;
    way_origin_t from;
    request_origin(p, 0, &from);
    hooks_ask_from(&job->hooks, &from, WAY_DEST_STYLE);
    job->keep = s_diag.keep;
    char words[160];
    yonder_diag_t *diag = frames_diag(p);
    job->tap = net_tap(diag, YONDER_NET_SHEET, net_body_in_d(diag, "a sheet", words, sizeof(words)));
}

static bool style_rel(const os64_html_node_t *node, const char *wanted)
{
    const os64_html_attr_t *rel = os64_html_attr(node, "rel");
    const char *at = rel != NULL ? rel->value : "";
    size_t len = os64_strlen(wanted);
    while (*at) {
        while (*at == ' ' || (*at >= '\t' && *at <= '\r')) at++;
        const char *start = at;
        while (*at && *at != ' ' && !(*at >= '\t' && *at <= '\r')) at++;
        if ((size_t)(at - start) != len) continue;
        bool same = true;
        for (size_t i = 0; same && i < len; i++) same = (start[i] | 0x20) == wanted[i];
        if (same) return true;
    }
    return false;
}

static bool preload_request_attribute(const char *name)
{
    static const char *const names[] = {
        "href", "rel", "as", "crossorigin", "referrerpolicy", "integrity", "media", "type"
    };
    for (size_t i = 0; name != NULL && i < sizeof(names) / sizeof(*names); i++)
        if (os64_streq(name, names[i])) return true;
    return false;
}

// Invalidate event generations using the document's existing mutation log.
// Retained responses remain available to a compatible stylesheet consumer.
static bool style_request_changed(const Preloads *map, const os64_html_node_t *node, uint64_t version,
                                   const os64_html_change_entry_t *changes, int64_t n)
{
    if (n < 0 || os64_html_shadow_including_root(node) != map->doc->document) return true;
    for (const os64_html_change_entry_t *c = changes; c != NULL; c = c->next) {
        if (c->version <= version) continue;
        if (c->kind == OS64_HTML_CHANGE_ATTR && c->attr_ns == NULL &&
            ((c->target == node && preload_request_attribute(c->attr_name)) ||
             (c->target->tag == OS64_HTML_TAG_BASE && os64_streq(c->attr_name, "href")))) return true;
        for (size_t k = 0; k < c->nremoved; k++)
            for (const os64_html_node_t *at = node; at != NULL; at = os64_html_shadow_including_parent(at))
                if (at == c->removed[k]) return true;
    }
    return false;
}

static void preloads_sync(Preloads *map)
{
    const os64_html_change_entry_t *changes = NULL;
    int64_t n = os64_html_changes(map->reader, &changes);
    for (int32_t i = 0; i < map->count; i++) {
        StylePreload *entry = &map->entries[i];
        if (entry->active && style_request_changed(map, entry->node, entry->version, changes, n))
            entry->active = false;
        if (entry->consumer_active &&
            style_request_changed(map, entry->consumer, entry->consumer_version, changes, n))
            entry->consumer_active = false;
    }
}

static bool preload_consumer_valid(void *ctx)
{
    StylePreload *entry = ctx;
    preloads_sync(entry->owner);
    return entry->consumer_active;
}

static bool preload_event_valid(void *ctx)
{
    StylePreload *entry = ctx;
    preloads_sync(entry->owner);
    return entry->active;
}

static void preloads_tell(Page *p)
{
    if (p->preloads == NULL || p->measuring) return;
    preloads_sync(p->preloads);
    yonder_scripts_t *host = page_host(p);
    for (int32_t i = 0; i < p->preloads->count; i++) {
        StylePreload *entry = &p->preloads->entries[i];
        if (entry->active && entry->settled && !entry->told) {
            entry->told = yonder_scripts_owe_guarded(host, entry->node,
                           !entry->fetched, preload_event_valid, entry);
            if (entry->told)
                work_left();
        }
    }
}

static void preload_refused(Page *p, const char *why)
{
    os64_debug_log(why);
    yonder_diag_fact(p == &g.stream.page ? g.stream.diag : p->diag, "style preload", why);
}

static void preloads_free(Page *p)
{
    Preloads *map = p->preloads;
    if (map == NULL) return;
    for (int32_t i = 0; i < map->count; i++) {
        StylePreload *entry = &map->entries[i];
        if (entry->id != 0 && g.pool != NULL) os64_work_cancel(g.pool, entry->id);
        yonder_sheet_release(NULL, entry->response);
        os64_html_release(map->doc, entry->node);
        if (entry->consumer != NULL) os64_html_release(map->doc, entry->consumer);
        os64_free(entry->url);
        os64_free(entry->request.integrity);
    }
    os64_html_reader_free(map->reader);
    os64_free(map);
    p->preloads = NULL;
}

static Preloads *preloads_get(Page *p)
{
    Page *owner = p->reuse_sheets != NULL ? p->reuse_sheets : p;
    if (owner->preloads == NULL) {
        Preloads *map = os64_calloc(1, sizeof(*map));
        if (map == NULL) return NULL;
        map->doc = page_doc(p);
        map->document = ++g.pages_made;
        map->reader = os64_html_reader_new((os64_html_document_t *)map->doc, os64_html_version(map->doc));
        if (map->reader == NULL) { os64_free(map); return NULL; }
        owner->preloads = map;
    }
    return p->preloads = owner->preloads;
}

static void preloads_start(Page *p)
{
    if (p->measuring || !p->modern || page_doc(p) == NULL) return;
    if (p->preloads != NULL) preloads_sync(p->preloads);
    const os64_html_document_t *doc = page_doc(p);
    garb_env_t view = css_view(g.view.bounds.w, g.view.bounds.h, g.zoom);
    view.scripting = p->scripting;
    for (const os64_html_node_t *node = doc->document; node != NULL;
         node = os64_html_shadow_including_next(doc->document, node)) {
        if (node->kind != OS64_HTML_ELEMENT || node->ns != OS64_HTML_NS_HTML ||
            node->tag != OS64_HTML_TAG_LINK || !style_rel(node, "preload")) continue;
        const os64_html_attr_t *as = os64_html_attr(node, "as"), *href = os64_html_attr(node, "href");
        if (as == NULL || !os64_streq_nocase(as->value, "style") || href == NULL || !href->value[0]) continue;
        const os64_html_attr_t *media = os64_html_attr(node, "media"), *type = os64_html_attr(node, "type");
        if (media != NULL && !garb_media_text_matches(media->value, view)) continue;
        if (type != NULL && type->value[0]) {
            char mime[WAY_MIME_ESSENCE_MAX], charset[WAY_MIME_CHARSET_MAX];
            if (!way_mime_parse(type->value, os64_strlen(type->value), mime, sizeof(mime), charset, sizeof(charset)) ||
                !os64_streq(mime, "text/css")) continue;
        }
        Preloads *map = preloads_get(p);
        if (map == NULL) { preload_refused(p, "style preload: no memory for document state"); break; }
        bool known = false;
        for (int32_t i = 0; i < map->count; i++)
            known |= map->entries[i].node == node && map->entries[i].active;
        if (known) continue;
        if (map->count == STYLE_PRELOAD_MAX) {
            if (!map->refused) preload_refused(p, "style preload: document entry limit reached");
            map->refused = true;
            break;
        }
        char base[OS64_FETCH_URL_MAX];
        if (!os64_page_base_in(doc, p->way.url, base, sizeof(base))) continue;
        char resolved[OS64_FETCH_URL_MAX];
        if (!os64_page_url_absolute(base, href->value, resolved, sizeof(resolved))) continue;
        // A preload goes ahead of its sheet over the wire or the disk; a
        // blob: sheet is taken from the page's store when it is sent for
        // (sheet_fetch), which a preload would answer without.
        if (os64_memcmp(resolved, "http://", 7) != 0 && os64_memcmp(resolved, "https://", 8) != 0 &&
            os64_memcmp(resolved, "file://", 7) != 0) continue;
        StylePreload *entry = &map->entries[map->count];
        if (!style_request_read(node, &entry->request) || (entry->url = copy_text(resolved)) == NULL) {
            os64_free(entry->request.integrity);
            os64_memset(entry, 0, sizeof(*entry));
            preload_refused(p, "style preload: no memory for request identity");
            break;
        }
        entry->owner = map;
        entry->node = node;
        os64_html_hold(doc, node);
        entry->version = os64_html_version(doc);
        entry->active = true;
        int32_t index = map->count++;
        yonder_sheet_job_t *job = g.pool != NULL ? os64_calloc(1, sizeof(*job)) : NULL;
        if (job != NULL) {
            style_job_request(p, &entry->request, resolved, job);
            job->preload = true;
            job->page = map->document;
            job->index = index;
            os64_work_t work = {yonder_sheet_run, yonder_sheet_release, job, SHEET_RESERVE};
            entry->id = pool_give(&work, frames_diag(p));
            if (entry->id == 0) yonder_sheet_release(job, NULL);
        }
        if (entry->id == 0) {
            entry->settled = true;
            preload_refused(p, "style preload: request could not be submitted");
            sheet_failed_note(p, resolved, "no memory to ask for it, or no worker");
            entry->failure_said = true;
        }
    }
    preloads_tell(p);
}

static void sheet_owe(Page *p, Sheet *sh, bool failed);
static void sheet_failed_said(Page *p, const Sheet *sh, const char *url, const char *why);

static void preload_parse(Page *p, Sheet *sh, StylePreload *entry)
{
    if (sh->id != 0 || !entry->settled) return;
    yonder_sheet_job_t *job = g.pool != NULL ? os64_calloc(1, sizeof(*job)) : NULL;
    if (job == NULL) goto refused;
    const yonder_sheet_t *response = entry->response;
    style_job_request(p, &sh->request,
                      response != NULL && !entry->body_dropped ? response->url : entry->url, job);
    job->page = p->serial;
    job->index = sh->at;
    job->input_present = !entry->body_dropped;
    if (response != NULL && job->input_present) {
        job->input_fetched = response->fetched;
        job->input_usable = response->usable;
        job->input_len = response->kept_len;
        os64_strcopy(job->input_label, sizeof(job->input_label), response->label);
        os64_strcopy(job->input_why, sizeof(job->input_why), response->why);
        job->input = os64_malloc(job->input_len != 0 ? job->input_len : 1);
        if (job->input == NULL) { yonder_sheet_release(job, NULL); goto refused; }
        os64_memcpy(job->input, response->kept, job->input_len);
    }
    os64_work_t work = {yonder_sheet_run, yonder_sheet_release, job, SHEET_RESERVE};
    sh->id = pool_give(&work, frames_diag(p));
    if (sh->id != 0) return;
    yonder_sheet_release(job, NULL);
refused:
    sh->waiting = false;
    if (sh->holds) p->sheets_waiting--;
    sheet_failed_said(p, sh, entry->url, "no memory to read it, or no worker");
    sheet_owe(p, sh, true);
}

static bool preload_join(Page *p, Sheet *sh, const char *url)
{
    if (p->preloads == NULL) return false;
    for (int32_t i = p->preloads->count - 1; i >= 0; i--) {
        StylePreload *entry = &p->preloads->entries[i];
        if (entry->consumed || !os64_streq(entry->url, url) ||
            entry->request.mode != sh->request.mode || entry->request.credentials != sh->request.credentials ||
            entry->request.policy != sh->request.policy ||
            (sh->request.integrity != NULL &&
             !os64_streq(entry->request.integrity != NULL ? entry->request.integrity : "", sh->request.integrity)) ||
            (entry->consumer != NULL && (!entry->consumer_active || entry->consumer != sh->node))) continue;
        if (entry->consumer == NULL && sh->node != NULL) {
            entry->consumer = sh->node;
            entry->consumer_active = true;
            entry->consumer_version = os64_html_version(p->preloads->doc);
            os64_html_hold(p->preloads->doc, sh->node);
        }
        // Imports have no element identity across restages, so they cannot
        // claim an entry whose pending consumer must survive those restages.
        if (sh->node == NULL) continue;
        sh->preload = i + 1;
        sh->waiting = true;
        if (sh->holds) p->sheets_waiting++;
        preload_parse(p, sh, entry);
        return true;
    }
    return false;
}

static void coming_show(void);

static void preload_arrived(const yonder_sheet_job_t *job, yonder_sheet_t *got)
{
    // The page whose map the job names, wherever it is in the page trees.
    PageWalk w;
    Page *p = page_walk_first(&w);
    while (p != NULL && (p->preloads == NULL || p->preloads->document != job->page))
        p = page_walk_next(&w);
    if (p == NULL || job->index < 0 || job->index >= p->preloads->count) return;
    Preloads *map = p->preloads;
    StylePreload *entry = &map->entries[job->index];
    if (entry->settled) return;
    // Kept as the page received it, as sheet_arrived keeps a sheet, under
    // the preload's place in its table marked as a preload's
    // (yonder_diag_sheet_identity), before the entry takes the bytes: a
    // replay answers the preload's own job from this line. A response
    // that came but is not CSS is kept as failed, as a sheet's is: the line
    // has no field for "fetched, not CSS", so its replay fires the
    // element's `error` where `load` fired here (REPLAY.md § 8). The
    // stylesheet that consumes the preload is fed these bytes and fetches
    // nothing, so its arrival keeps nothing more (sheet_arrived).
    bool came = got != NULL && got->fetched && got->usable;
    local_refused_note(p == &g.stream.page ? g.stream.diag : p->diag, &job->hooks, job->url, "a preloaded style sheet");
    diag_keep(p == &g.stream.page ? g.stream.diag : p->diag, YONDER_DIAG_KEPT_SHEET,
              yonder_diag_sheet_identity(job->index, true), job->url, came ? got->url : job->url,
              came ? got->label : "",
              came ? (got->kept != NULL ? (const void *)got->kept : "") : NULL, came ? got->kept_len : 0);
    entry->id = 0;
    entry->settled = true;
    entry->fetched = got != NULL && got->fetched;
    // A failure is said here as its element is told `error`. One whose
    // element was changed or removed since is told nothing, and the failure
    // is the sheet's that uses it, if one does (sheet_failed_said), as it is
    // for one that came and is no CSS, which is told `load`. A refused file
    // has its own line.
    if (!entry->fetched) {
        entry->failure_said = way_file_refused(&job->hooks.metadata.origin, job->url);
        if (!entry->failure_said && preload_event_valid(entry)) {
            sheet_failed_note(p, job->url, got != NULL ? got->why : "no memory to fetch it");
            entry->failure_said = true;
        }
    }
    if (got != NULL) {
        entry->response = os64_malloc(sizeof(*entry->response));
        if (entry->response != NULL) {
            *entry->response = *got;
            if (got->kept_len <= STYLE_PRELOAD_BYTES - map->bytes) {
                map->bytes += got->kept_len;
                got->kept = NULL;
                got->kept_len = 0;
                os64_memset(&got->parsed, 0, sizeof(got->parsed));
            } else {
                // Acquisition succeeded independently of retention. Keep its
                // verdict for load/error; activation uses the normal cache path.
                entry->body_dropped = true;
                entry->response->kept = NULL;
                entry->response->kept_len = 0;
                os64_memset(&entry->response->parsed, 0, sizeof(entry->response->parsed));
            }
        }
    }
    if (entry->response == NULL && entry->fetched) entry->body_dropped = true;
    if (entry->response == NULL || entry->body_dropped)
        preload_refused(p, "style preload: response retention failed or exceeded document limit");
    preloads_tell(p);
    for (int32_t i = 0; i < p->nsheets; i++)
        if (p->sheets[i]->preload == job->index + 1 && p->sheets[i]->waiting)
            preload_parse(p, p->sheets[i], entry);
    if (p == &g.coming.page && p->sheets_waiting == 0) coming_show();
}

static void preload_consumed(Page *p, Sheet *sh)
{
    if (sh->preload <= 0 || p->preloads == NULL) return;
    StylePreload *entry = &p->preloads->entries[sh->preload - 1];
    entry->consumed = true;
    // Keep the acquisition verdict for an owed event after releasing its body.
    if (entry->response != NULL) {
        p->preloads->bytes -= entry->response->kept_len;
        os64_free(entry->response->kept);
        entry->response->kept = NULL;
        entry->response->kept_len = 0;
    }
}
