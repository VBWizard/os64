// picture.c — a picture fetched and decoded on a worker (picture.h).

#include "picture.h"
#include "diag.h"
#include "dom/dom.h"
#include "fetch_job.h"
#include "local_read.h"
#include "net_record.h"
#include "outlive.h"
#include "scale.h"
#include "os64/fmt.h"
#include "os64/mem.h"
#include "os64/proc.h"
#include "os64/str.h"

yonder_picture_backing_t *yonder_picture_backing_new(void)
{
    yonder_picture_backing_t *b=os64_calloc(1,sizeof(*b));
    if(b)b->refs=1;
    return b;
}
yonder_picture_backing_t *yonder_picture_backing_hold(yonder_picture_backing_t *b)
{
    if(b)__atomic_add_fetch(&b->refs,1,__ATOMIC_RELAXED);
    return b;
}
void yonder_picture_backing_free(yonder_picture_backing_t *b)
{
    if(!b || __atomic_sub_fetch(&b->refs,1,__ATOMIC_ACQ_REL))return;
    os64_free(b->bytes);os64_image_free(&b->image);os64_free(b);
}

// Raster admission and the first layout choose which representation to retain.
// Sequences own their input; refused sequences keep no separate body. A data:
// URL already supplies immutable bytes.
static void preserve_body(const yonder_picture_job_t *j,yonder_picture_t *p,uint8_t **bytes,size_t len)
{
    if(!j->recoverable || j->data_url || p->status!=OS64_IMAGE_OK || p->kind!=YONDER_PICTURE_RASTER)return;
    p->encoded=yonder_picture_backing_new();
    if(!p->encoded) {
        p->status=OS64_IMAGE_NO_MEMORY;
        os64_strcopy(p->why,sizeof(p->why),"no memory for image reconstruction owner");
        return;
    }
    p->encoded->bytes=*bytes;p->encoded->length=len;*bytes=NULL;
}

// Negotiated image types, then anything: a server that labels a GIF
// as text/plain still sent a GIF, and the decoder reads the bytes, not the
// label. An SVG MIME type selects XML validation. A browser preset asks
// with its browser's list instead
// (agent.c; way_fetch_hooks puts it in).
#define PICTURE_ACCEPT "image/svg+xml, " OS64_IMAGE_ACCEPT ", */*;q=0.5"
_Static_assert(sizeof(PICTURE_ACCEPT) <= OS64_FETCH_ACCEPT_MAX,
               "libfetch refuses an Accept longer than OS64_FETCH_ACCEPT_MAX");

// XML candidates are validated by the namespace-aware parser. Looking for an
// arbitrary <svg substring would accept HTML wrappers and comments as SVG.
static bool xml_candidate(const uint8_t *bytes, size_t len)
{
    if (len >= 2 && ((bytes[0] == 0xff && bytes[1] == 0xfe) ||
                     (bytes[0] == 0xfe && bytes[1] == 0xff)))
        return true;
    size_t at = len >= 3 && bytes[0] == 0xef && bytes[1] == 0xbb && bytes[2] == 0xbf ? 3 : 0;
    while (at < len && (bytes[at] == ' ' || bytes[at] == '\t' || bytes[at] == '\r' || bytes[at] == '\n'))
        ++at;
    return at < len && bytes[at] == '<';
}
static bool header_content_type(const char *name)
{
    const char *expected="content-type";
    for(size_t i=0;i<12;i++)if((name[i]|32)!=expected[i])return false;
    return true;
}
static bool svg_type(const char *s)
{
    const char *type = "image/svg+xml";
    if (!s) return false;
    while (*type) {
        char c = *s++;
        if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
        if (c != *type++) return false;
    }
    return !*s || *s == ';' || *s == ' ' || *s == '\t';
}
static os64_image_status_t svg_failure(svg_status_t st, yonder_picture_t *p)
{
    const char *why = st == SVG_CANCELLED ? "cancelled" :
                      st == SVG_LIMIT ? "SVG exceeded its limits" :
                      st == SVG_NO_MEMORY ? "no memory for SVG" :
                      st == SVG_UNSUPPORTED ? "unsupported SVG document" : "malformed SVG document";
    os64_strcopy(p->why, sizeof(p->why), why);
    return st == SVG_NO_MEMORY ? OS64_IMAGE_NO_MEMORY :
           st == SVG_LIMIT ? OS64_IMAGE_LIMIT :
           st == SVG_UNSUPPORTED ? OS64_IMAGE_UNSUPPORTED :
           st == SVG_CANCELLED ? OS64_IMAGE_IO_ERROR : OS64_IMAGE_MALFORMED;
}

// A display raster bigger than the rectangle it must cover is kept at the
// size that covers it (PICTURE_SIZES.md), and the full decode is let go
// here. With no memory for the smaller copy, or cancelled, it stays whole:
// a picture kept too big is still the picture, and the page's budget
// judges it at arrival as it judges any. A resample's rectangle is already
// a kept size (the page's need), so it is taken as it is, held to the
// picture: worked out again, its rounding up could answer a size the page
// judges owed another resample, and that one the same, forever.
static void keep_smaller(const yonder_picture_job_t *job, bool (*cancelled)(void *), void *context,
                         yonder_picture_t *p)
{
    uint32_t kw, kh;
    if (job->resample && job->cover_w > 0 && job->cover_h > 0) {
        kw = job->cover_w < p->image.width ? job->cover_w : p->image.width;
        kh = job->cover_h < p->image.height ? job->cover_h : p->image.height;
    } else {
        yonder_picture_kept_size(p->image.width, p->image.height, job->cover_w, job->cover_h, &kw, &kh);
    }
    if ((kw == p->image.width && kh == p->image.height) || (cancelled && cancelled(context)))
        return;
    uint32_t *small = os64_malloc((size_t)kw * kh * sizeof(*small));
    if (small == NULL)
        return;
    if (!yonder_reduce_picture(p->image.pixels, p->image.width, p->image.height, small, kw, kh)) {
        os64_free(small);
        return;
    }
    os64_image_free(&p->image);
    p->image.pixels = small;
    p->image.width = kw;
    p->image.height = kh;
}

// Bytes of no format yonder decodes, named by what they begin as. Text that
// opens with a tag and is no SVG (a web page a server sent in a picture's
// place) is no picture at all, rather than one in a format yonder lacks.
static os64_image_status_t unknown_format(const char *name, yonder_picture_t *p)
{
    if (os64_strcmp(name, "html") == 0 || os64_strcmp(name, "markup") == 0)
        os64_strcopy(p->why, sizeof(p->why), "not a picture");
    else
        p->format = name;
    return OS64_IMAGE_UNKNOWN_FORMAT;
}

// What the decoder says of a refused picture or of one that is not whole,
// for the page's record: its word, the rows that came where some did not,
// and what the picture's own header says it is. The bytes are never in the
// record, so this is what tells two faults apart. Empty when it says nothing.
static void say_told(const os64_image_told_t *told, bool shown, char *out, size_t cap)
{
    out[0] = '\0';
    if (told->why == NULL)
        return;
    char rows[48] = "", header[72] = "";
    if (shown)
        os64_snprintf(rows, sizeof(rows), " after %u of %u rows", (unsigned)told->rows_shown, (unsigned)told->rows);
    if (told->colour != NULL)
        os64_snprintf(header, sizeof(header), ", %u x %u, %u-bit %s%s", (unsigned)told->width, (unsigned)told->height,
                      (unsigned)told->bit_depth, told->colour, told->interlaced ? " interlaced" : "");
    os64_snprintf(out, cap, "%s%s%s", told->why, rows, header);
}

// A display GIF keeps its sequence; a Canvas source decodes its default
// frame at full resolution. SVG keeps a tree rather than fixed-size pixels.
// Raster formats retain libimage's signature-based decoding contract.
static os64_image_status_t decode(const uint8_t *bytes, size_t len, const char *type,
                                   const yonder_picture_job_t *job, bool (*cancelled)(void *),
                                   void *context, yonder_picture_t *p)
{
    if (cancelled && cancelled(context))
        return svg_failure(SVG_CANCELLED, p);
    if (job->svg_enabled && (svg_type(type) || xml_candidate(bytes, len))) {
        svg_status_t st = yonder_svg_document_parse(bytes, len, cancelled, context, &p->svg, NULL);
        if (st == SVG_OK)
            st = yonder_svg_document_size(p->svg, job->dark, job->reduced_motion,
                                           cancelled, context, &p->width, &p->height);
        if (st != SVG_OK) {
            yonder_svg_document_free(p->svg);
            p->svg = NULL;
            // What neither its type nor its first element calls an SVG was
            // tried as one for its first byte alone, so a refusal of it is
            // no fault in an SVG.
            const char *name = yonder_diag_image_format(bytes, len);
            if ((st == SVG_MALFORMED || st == SVG_UNSUPPORTED || st == SVG_LIMIT) && !svg_type(type) &&
                os64_strcmp(name, "svg") != 0)
                return unknown_format(name, p);
            return svg_failure(st, p);
        }
        p->kind = YONDER_PICTURE_SVG;
        p->cost = yonder_svg_document_cost(p->svg);
        return OS64_IMAGE_OK;
    }
    if (!job->canvas_request && len >= 4 && os64_memcmp(bytes, "GIF8", 4) == 0) {
        os64_image_sequence_t *seq = NULL;
        if (os64_image_sequence_decode(bytes, len, &seq) == OS64_IMAGE_OK) {
            const os64_image_frame_t *f = os64_image_sequence_frame(seq);
            if (f->frame_count > 1) {
                // libimage's account of a handle (GIF_ANIMATION.md): the
                // copied input, the canvas, a byte a pixel of staging, and
                // at most a canvas-sized restore rectangle.
                p->kind = YONDER_PICTURE_SEQUENCE;
                p->sequence = seq;
                p->width = f->width;
                p->height = f->height;
                p->cost = len + (size_t)f->width * f->height * 9u;
                return OS64_IMAGE_OK;
            }
        }
        os64_image_sequence_free(seq);
    }
    os64_image_told_t told;
    os64_image_status_t st = os64_image_decode_told(bytes, len, 0, &p->image, &told);
    p->width = p->image.width;
    p->height = p->image.height;
    if (st == OS64_IMAGE_OK && !job->canvas_request)
        keep_smaller(job, cancelled, context, p);
    p->cost = (size_t)p->image.width * p->image.height * 4u;
    if (st == OS64_IMAGE_UNKNOWN_FORMAT)
        return unknown_format(yonder_diag_image_format(bytes, len), p);
    if (st == OS64_IMAGE_UNSUPPORTED && len >= 12 &&
             os64_memcmp(bytes, "RIFF", 4) == 0 && os64_memcmp(bytes + 8, "WEBP", 4) == 0)
        p->format = "webp";
    if (st == OS64_IMAGE_UNSUPPORTED && p->format && os64_strcmp(p->format, "webp") == 0 &&
        len >= 30 && os64_memcmp(bytes + 12, "VP8X", 4) == 0 && (bytes[20] & 2))
        os64_strcopy(p->why, sizeof(p->why), "animated");
    else if (st != OS64_IMAGE_OK) {
        char said[YONDER_PICTURE_TOLD];
        say_told(&told, false, said, sizeof(said));
        os64_snprintf(p->why, sizeof(p->why), "would not decode (%s%s%s)", os64_image_status_name(st),
                      said[0] != '\0' ? ": " : "", said);
    } else {
        say_told(&told, true, p->not_whole, sizeof(p->not_whole));
    }
    return st;
}

// What came in place of a picture, for the page's record: the media type its
// server or blob gave it, its length and what its first bytes are, so a
// reader can tell a broken file from one in another format, or from a web
// page. The type is the server's own text, so a control byte in it is
// written as `?` and a long one is cut. A data: address's is left out: the
// line names the picture by the address, which opens with it.
static void say_seen(const uint8_t *bytes, size_t len, const char *type, bool data, yonder_picture_t *p)
{
    char named[YONDER_PICTURE_TYPE_SAID + 1];
    size_t n = 0;
    if (data) {
        os64_snprintf(p->seen, sizeof(p->seen), "%lu bytes, begins as %s", (unsigned long)len,
                      yonder_diag_image_format(bytes, len));
        return;
    }
    for (; type != NULL && type[n] != '\0' && n < YONDER_PICTURE_TYPE_SAID; n++)
        named[n] = (unsigned char)type[n] < ' ' || type[n] == 0x7F ? '?' : type[n];
    named[n] = '\0';
    os64_snprintf(p->seen, sizeof(p->seen), "%s%s%s, %lu bytes, begins as %s", n != 0 ? "type " : "no type", named,
                  n == YONDER_PICTURE_TYPE_SAID && type[n] != '\0' ? "..." : "", (unsigned long)len,
                  yonder_diag_image_format(bytes, len));
}

static os64_image_status_t decode_observed(const uint8_t *bytes, size_t len, const char *type,
    const yonder_picture_job_t *job, bool (*cancelled)(void *), void *ctx, yonder_picture_t *p)
{
    int64_t began = os64_micros();
    os64_image_status_t status = decode(bytes, len, type, job, cancelled, ctx, p);
    int64_t ended = os64_micros();
    p->decoded = true;
    p->body_bytes = len;
    p->decode_timed = began >= 0 && ended >= began;
    if (p->decode_timed) p->decode_us = (uint64_t)(ended - began);
    p->reduced = status == OS64_IMAGE_OK && p->kind == YONDER_PICTURE_RASTER &&
                 (p->image.width < p->width || p->image.height < p->height);
    // The bytes had their say, unlike a decode that was called off or had
    // no memory.
    if (status == OS64_IMAGE_UNKNOWN_FORMAT || status == OS64_IMAGE_MALFORMED ||
        status == OS64_IMAGE_UNSUPPORTED || status == OS64_IMAGE_LIMIT)
        say_seen(bytes, len, type, job->data_url != NULL, p);
    return status;
}

int64_t yonder_picture_run(void *job, bool (*cancelled)(void *ctx), void *ctx, void **out)
{
    yonder_picture_job_t *j = job;
    yonder_picture_t *p = os64_calloc(1, sizeof(*p));
    if (p == NULL)
        return -1;
    *out = p;
    if (cancelled && cancelled(ctx)) {
        p->status = svg_failure(SVG_CANCELLED, p);
        return 0;
    }
    if(j->source) {
        p->origin_clean=j->source_clean;
        if(j->source->bytes) {
            p->status=decode_observed(j->source->bytes,j->source->length,NULL,j,cancelled,ctx,p);
        } else {
            // The full raster is immutable. Reduction allocates its own result;
            // the job never frees or lends the catalog's source allocation.
            int64_t began=os64_micros();
            const os64_image_t *src=&j->source->image;
            p->width=src->width;p->height=src->height;
            uint32_t w=j->cover_w<src->width?j->cover_w:src->width;
            uint32_t h=j->cover_h<src->height?j->cover_h:src->height;
            p->status=OS64_IMAGE_NO_MEMORY;
            if(w && h && !(cancelled && cancelled(ctx))) {
                p->image.pixels=os64_malloc((size_t)w*h*4);
                if(p->image.pixels && yonder_reduce_picture(src->pixels,src->width,src->height,p->image.pixels,w,h)) {
                    p->image.width=w;p->image.height=h;p->cost=(size_t)w*h*4;
                    p->status=OS64_IMAGE_OK;p->reduced=w<src->width || h<src->height;
                }
            }
            int64_t ended=os64_micros();
            p->decode_timed=began>=0 && ended>=began;
            if(p->decode_timed)p->decode_us=(uint64_t)(ended-began);
        }
        return p->status==OS64_IMAGE_OK?1:0;
    }
    // A data: picture is its own address, decoded here as Fetch decodes
    // one (fetch_job.h): nothing is fetched or read. Its type is what the
    // address says, which picks SVG as a server's Content-Type would.
    if (j->data_url != NULL) {
        uint8_t *bytes = NULL;
        size_t len = 0;
        char type[WAY_MIME_SERIALIZED_MAX];
        if (!yonder_fetch_data_url(j->data_url, OS64_IMAGE_CAP_DEFAULT, &bytes, &len, type, sizeof(type))) {
            p->status = OS64_IMAGE_MALFORMED;
            os64_strcopy(p->why, sizeof(p->why), "its data: address is malformed, too big, or no memory");
        } else if (len == 0) {
            p->status = OS64_IMAGE_NO_FILE;
            os64_strcopy(p->why, sizeof(p->why), "its data: address is empty");
        } else {
            p->status = decode_observed(bytes, len, type, j, cancelled, ctx, p);
            p->origin_clean = true;
        }
        preserve_body(j,p,&bytes,len);
        os64_free(bytes);
        return p->status == OS64_IMAGE_OK ? 1 : 0;
    }
    // A blob: picture is its entry's bytes (BLOB_URLS.md), decoded in place
    // with the entry's type. Unlike a data: address, a revoked blob: URL
    // cannot be asked again, so it keeps a copy of its bytes wherever a
    // fetched picture keeps its body (preserve_body).
    if (j->blob != NULL) {
        const uint8_t *bytes = os64_dom_blob_bytes(j->blob);
        size_t len = os64_dom_blob_length(j->blob);
        if (len == 0) {
            p->status = OS64_IMAGE_NO_FILE;
            os64_strcopy(p->why, sizeof(p->why), "its blob: entry is empty");
        } else if (len > OS64_IMAGE_CAP_DEFAULT) {
            p->status = OS64_IMAGE_TOO_BIG;
            os64_strcopy(p->why, sizeof(p->why), "its blob: entry is past the picture cap");
        } else {
            p->status = decode_observed(bytes, len, os64_dom_blob_type(j->blob), j, cancelled, ctx, p);
            p->origin_clean = true;
            // The copy preserve_body keeps; without memory for it the
            // picture fails as preserve_body's own refusal does, rather
            // than keep an empty backing that claims bytes.
            uint8_t *kept = NULL;
            if (j->recoverable && p->status == OS64_IMAGE_OK && p->kind == YONDER_PICTURE_RASTER) {
                kept = os64_malloc(len);
                if (kept != NULL) {
                    os64_memcpy(kept, bytes, len);
                } else {
                    p->status = OS64_IMAGE_NO_MEMORY;
                    os64_strcopy(p->why, sizeof(p->why), "no memory for image reconstruction bytes");
                }
            }
            preserve_body(j, p, &kept, len);
            os64_free(kept);
        }
        return p->status == OS64_IMAGE_OK ? 1 : 0;
    }
    // A picture on a page read from disk is a file beside it.
    uint8_t *file = NULL;
    size_t file_len = 0;
    yonder_local_t local = yonder_local_read(&j->hooks, j->url, OS64_IMAGE_CAP_DEFAULT, &file, &file_len);
    if (local != YONDER_LOCAL_NONE) {
        p->status = OS64_IMAGE_IO_ERROR;
        if (local == YONDER_LOCAL_READ) {
            p->status = decode_observed(file, file_len, NULL, j, cancelled, ctx, p);
            // A canvas may sample a file's pixels only for a document whose
            // Referer source is itself a file.
            p->origin_clean=(os64_strlen(j->hooks.referrer)>=7&&!os64_memcmp(j->hooks.referrer,"file://",7));
            preserve_body(j,p,&file,file_len);
            os64_free(file);
        } else {
            os64_strcopy(p->why, sizeof(p->why),
                         local == YONDER_LOCAL_REFUSED ? YONDER_LOCAL_REFUSED_WHY : "could not be read");
        }
        return p->status == OS64_IMAGE_OK ? 1 : 0;
    }
    if(j->recoverable || j->canvas_request || j->display_cors) {
        yonder_fetch_job_t request={.agent=j->agent,.identity=j->hooks.identity,.url=j->url,
            .jar=j->hooks.jar,.cache=j->hooks.cache,.tap=j->tap,
            .max_body=j->outlives?YONDER_OUTLIVE_ANSWER_MAX:OS64_IMAGE_CAP_DEFAULT,
            .default_accept=j->svg_enabled?PICTURE_ACCEPT:OS64_IMAGE_ACCEPT ", */*;q=0.5"};
        unsigned mode=j->canvas_request?j->canvas_request:j->display_cors?j->display_cors:1;
        request.request.mode=mode==1?WAY_MODE_NO_CORS:WAY_MODE_CORS;
        request.request.credentials=mode==2?WAY_CREDENTIALS_SAME_ORIGIN:WAY_CREDENTIALS_INCLUDE;
        request.request.redirect=WAY_REDIRECT_FOLLOW;
        request.icon=j->hooks.metadata.dest==WAY_DEST_ICON;
        request.request.policy=j->hooks.policy;
        /* The document's origin, which hooks_ask_from set: a frame's about:blank
         * document is of the origin it inherited, which its address, the
         * referrer, does not say. */
        request.request.origin=j->hooks.metadata.origin;
        request.request.names_origin=way_identity_element_origin(j->hooks.identity);
        request.request.prohibits_mixed=j->prohibits_mixed;
        os64_strcopy(request.request.method,sizeof(request.request.method),"GET");
        os64_strcopy(request.referrer,sizeof(request.referrer),j->hooks.referrer);
        yonder_fetched_t *got=NULL;
        yonder_fetch_image_run(&request,cancelled,ctx,(void **)&got);
        if (got && got->ok) {
            p->fetched = true;
            p->served = got->served;
            p->body_bytes = got->body_len;
        }
        if(got&&got->ok)p->http_status=got->status;
        p->status=OS64_IMAGE_IO_ERROR;
        if(j->outlives) os64_strcopy(p->why,sizeof(p->why),"asked for as its page was left");
        else if(got&&got->ok&&got->status>=200&&got->status<300&&got->has_body) {
            char type[WAY_MIME_SERIALIZED_MAX]={0};
            size_t at=0;way_header_t header;
            while(way_header_next(got->headers,got->headers_len,&at,&header))
                if(header.name_len==12 && header_content_type(header.name)) {
                    size_t n=header.value_len<sizeof(type)-1?header.value_len:sizeof(type)-1;
                    os64_memcpy(type,header.value,n);type[n]=0;break;
                }
            p->status=decode_observed(got->body,got->body_len,type,j,cancelled,ctx,p);
            preserve_body(j,p,&got->body,got->body_len);
            p->origin_clean=got->type!=WAY_TYPE_OPAQUE;
        } else os64_strcopy(p->why,sizeof(p->why),got&&got->why[0]?got->why:"image fetch failed");
        if(got)j->hooks.cookies_short=got->cookies_short;
        yonder_fetched_free(got);return p->status==OS64_IMAGE_OK?1:0;
    }
    os64_fetch_options_t opt = {0};
    opt.user_agent = j->agent;
    opt.accept = j->svg_enabled ? PICTURE_ACCEPT : OS64_IMAGE_ACCEPT ", */*;q=0.5";
    j->hooks.cancelled = cancelled;
    j->hooks.cancel_ctx = ctx;
    way_whole_t body;
    p->status = OS64_IMAGE_IO_ERROR;
    if (!way_fetch_whole(&j->hooks, j->url, &opt, OS64_IMAGE_CAP_DEFAULT, &body)) {
        os64_snprintf(p->why, sizeof(p->why), "did not fetch (%s)", os64_fetch_status_name(body.fetch));
        return 0;
    }
    p->fetched = true;
    p->http_status = body.status;
    p->served = body.served;
    p->body_bytes = body.len;
    // An error's body is the server's page about the error, not the picture.
    if (cancelled && cancelled(ctx)) {
        os64_strcopy(p->why, sizeof(p->why), "cancelled");
    } else if (body.status != 0 && (body.status < 200 || body.status >= 300)) {
        p->status = OS64_IMAGE_NO_FILE;
        os64_snprintf(p->why, sizeof(p->why), "HTTP %d", (int)body.status);
    } else if (body.len == 0) {
        // Nothing came to decode — a 204, or a reply that was empty — which
        // is the server's answer, not a format nobody decodes.
        p->status = OS64_IMAGE_NO_FILE;
        if (body.status == 204 || body.status == 205)
            os64_snprintf(p->why, sizeof(p->why), "HTTP %d, no picture", (int)body.status);
        else
            os64_strcopy(p->why, sizeof(p->why), "an empty reply");
    } else {
        p->status = decode_observed(body.bytes, body.len, body.content_type, j, cancelled, ctx, p);
    }
    os64_free(body.bytes);
    return p->status == OS64_IMAGE_OK ? 1 : 0;
}

void yonder_picture_release(void *job, void *product)
{
    yonder_picture_t *p = product;
    if (p != NULL) {
        yonder_picture_backing_free(p->encoded);
        yonder_svg_document_free(p->svg);
        os64_image_free(&p->image);
        os64_image_sequence_free(p->sequence);
        os64_free(p);
    }
    if (job != NULL) {
        yonder_picture_backing_free(((yonder_picture_job_t *)job)->source);
        os64_free(((yonder_picture_job_t *)job)->data_url);
        os64_dom_blob_release(((yonder_picture_job_t *)job)->blob);
        yonder_net_tap_done(((yonder_picture_job_t *)job)->tap);
    }
    os64_free(job);
}
