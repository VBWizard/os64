// sheet.c — stylesheet response acquisition and parsing on a worker.

#include "sheet.h"
#include "dom/dom.h"
#include "fetch_job.h"
#include "local_read.h"
#include "net_record.h"
#include "os64/fmt.h"
#include "os64/mem.h"
#include "os64/str.h"

// Preloading ends at acquisition. Activation parses the same response bytes;
// a fetch's load event does not promise that the response is usable as CSS.
static void sheet_body(const yonder_sheet_job_t *j, yonder_sheet_t *s, uint8_t *bytes, size_t len)
{
    if (j->preload) {
        s->ok = s->fetched;
    } else if (s->usable) {
        garb_status_t parsed = garb_parse_sheet(bytes != NULL ? bytes : (const uint8_t *)"", len,
                                                s->label[0] ? s->label : NULL,
                                                j->environment[0] ? j->environment : NULL, &s->parsed);
        s->ok = parsed == GARB_OK;
        if (!s->ok)
            os64_strcopy(s->why, sizeof(s->why),
                         parsed == GARB_TOO_BIG ? "larger than a sheet yonder reads" : "no memory to read it");
    }
    if (j->preload || (j->keep && s->ok)) {
        s->kept = bytes;
        s->kept_len = len;
    } else {
        os64_free(bytes);
    }
}

int64_t yonder_sheet_run(void *job, bool (*cancelled)(void *ctx), void *ctx, void **out)
{
    yonder_sheet_job_t *j = job;
    yonder_sheet_t *s = os64_calloc(1, sizeof(*s));
    if (s == NULL)
        return -1;
    *out = s;
    os64_strcopy(s->url, sizeof(s->url), j->url);
    if (cancelled != NULL && cancelled(ctx)) {
        os64_strcopy(s->why, sizeof(s->why), "cancelled");
        return 0;
    }
    if (j->input_present) {
        s->fetched = j->input_fetched;
        s->usable = j->input_usable;
        os64_strcopy(s->why, sizeof(s->why), j->input_why);
        os64_strcopy(s->label, sizeof(s->label), j->input_label);
        uint8_t *bytes = j->input;
        j->input = NULL;
        sheet_body(j, s, bytes, j->input_len);
        return s->ok ? 1 : 0;
    }
    // A stylesheet beside a local document has no response MIME or charset.
    uint8_t *file = NULL;
    size_t file_len = 0;
    yonder_local_t local = yonder_local_read(&j->hooks, j->url, GARB_SHEET_MAX, &file, &file_len);
    if (local != YONDER_LOCAL_NONE) {
        if (local != YONDER_LOCAL_READ) {
            os64_strcopy(s->why, sizeof(s->why), local == YONDER_LOCAL_REFUSED ? YONDER_LOCAL_REFUSED_WHY
                                                 : "no such file, or it could not be read");
            return 0;
        }
        s->fetched = s->usable = true;
        sheet_body(j, s, file, file_len);
        return s->ok ? 1 : 0;
    }
    yonder_fetch_job_t *fetch = os64_calloc(1, sizeof(*fetch));
    if (fetch == NULL) {
        os64_strcopy(s->why, sizeof(s->why), "no memory to fetch it");
        return 0;
    }
    // The nested request borrows URL and policy from the worker job; free its
    // structure directly, not with the owning script-fetch release function.
    fetch->url = j->url;
    fetch->blob = j->blob;
    fetch->agent = j->agent;
    fetch->identity = j->hooks.identity;
    fetch->request = j->request;
    fetch->request.names_origin = way_identity_element_origin(j->hooks.identity);
    fetch->max_body = GARB_SHEET_MAX;
    fetch->jar = j->hooks.jar;
    fetch->cache = j->hooks.cache;
    fetch->tap = j->tap;
    os64_strcopy(fetch->referrer, sizeof(fetch->referrer), j->hooks.referrer);
    void *product = NULL;
    yonder_fetch_style_run(fetch, cancelled, ctx, &product);
    os64_free(fetch);
    yonder_fetched_t *got = product;
    if (got == NULL) {
        os64_strcopy(s->why, sizeof(s->why), "no memory to fetch it");
        return 0;
    }
    j->hooks.cookies_short = got->cookies_short;
    s->fetched = got->ok;
    if (!got->ok) {
        os64_strcopy(s->why, sizeof(s->why), got->why);
    } else {
        os64_strcopy(s->url, sizeof(s->url), got->url);
        char mime[WAY_MIME_SERIALIZED_MAX] = "";
        if (!way_mime_of_headers(got->headers, got->headers_len, mime, sizeof(mime), s->label, sizeof(s->label))) {
            yonder_fetched_free(got);
            s->fetched = false;
            os64_strcopy(s->why, sizeof(s->why), "no memory to read its type");
            return 0;
        }
        way_origin_t final;
        way_origin_of(s->url, 0, &final);
        bool same = way_origin_same(&j->request.origin, &final);
        bool answered = got->status >= 200 && got->status < 300;
        s->usable = answered && (os64_streq(mime, "text/css") || (j->quirks && same));
        if (!answered)
            os64_snprintf(s->why, sizeof(s->why), "HTTP %d", (int)got->status);
        else if (!s->usable)
            os64_snprintf(s->why, sizeof(s->why), "%.96s, not CSS", mime[0] != '\0' ? mime : "no type");
        uint8_t *bytes = got->body;
        got->body = NULL;
        sheet_body(j, s, bytes, got->body_len);
    }
    yonder_fetched_free(got);
    return s->ok ? 1 : 0;
}

void yonder_sheet_release(void *job, void *product)
{
    yonder_sheet_t *s = product;
    if (s != NULL) {
        garb_free(&s->parsed);
        os64_free(s->kept);
        os64_free(s);
    }
    yonder_sheet_job_t *j = job;
    if (j != NULL) {
        os64_free(j->input);
        os64_dom_blob_release(j->blob);
        yonder_net_tap_done(j->tap);
    }
    os64_free(j);
}
