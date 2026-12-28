/* test_fetch_fake.inc — libfetch's contract (fetch/fetch.h), faked, for the
 * hosts that run the fetch job (yonder/fetch_job.c): its own suite
 * (tools/test_yonder_fetch_job_host.c), the scripted-page host and the WPT
 * runner. libfetch's own behaviour is proved against a scripted peer by
 * tools/test_fetch_host.c; this fake keeps the parts of the contract the job
 * relies on, and RECORDS every request, so a case can say which requests a
 * page made: the method, the fields, the Origin and the cookies, and the
 * order and Connection line the request was handed.
 *
 *   - headers_for is asked before the "dial", with the hop's address and
 *     whether its transport is encrypted (an https address is, here);
 *   - every final-head field reaches on_header in order, an omitted line by
 *     its name with a NULL value, and each Set-Cookie reaches on_set_cookie,
 *     all inside open;
 *   - a request with a method_name follows no redirect: a 301, 302, 303,
 *     307 or 308 ends as REDIRECT_STOPPED with its head readable;
 *   - one with an on_hop and no method_name is asked about each redirect
 *     and follows it as libfetch does (fetch.h's verdicts: WHOLE by
 *     default, a DOWNGRADE or a SELF only on FOLLOW, nothing past
 *     max_hops), a Location taken whole (the cases spell it absolute);
 *     a stopped one is REDIRECT_STOPPED, its hop in the detail;
 *   - an answer may fail before any head (fake_answer_t's fail and
 *     fail_reason: a TLS failure, say);
 *   - a HEAD's answer and a 204, 205 or 304 have no body;
 *   - max_body is refused on the read that would pass it, as LIMIT;
 *   - a read the caller's `cancelled` answers yes to is INTERRUPTED;
 *   - a body may arrive in pieces, or break part way (fake_answer_t's
 *     piece and cut), with a host's hook run between reads;
 *   - a tap (fetch.h's os64_fetch_tap_t) hears each hop in libfetch's order:
 *     begin, sent (an HTTP/1.1 head whose request line names the whole
 *     address, then Host, the fields asked for, the extra and body lines),
 *     each field, headed, each piece, and one end: redirected, failed, at
 *     the body's end or its failure, or at close.
 *
 * An answer comes from fake_answers (the first whose method, when it names
 * one, and address match), else from fake_resolve when a host set one; an
 * address with neither is a DIAL_FAILED fetch. Each host uses the helpers it
 * needs, so they are marked unused. */

#include <stddef.h>
#include <strings.h>

#include "fetch/fetch.h"

typedef struct {
    const char *method;         /* NULL: any */
    const char *url;            /* the whole address, no fragment */
    int32_t status;
    const char *reason;
    const char *headers;        /* "Name: value\r\n" lines, wire order */
    const char *omitted;        /* "name\r\n" lines read by name alone */
    const char *body;
    size_t body_len;            /* 0 with a body: its strlen */
    /* A body that arrives in pieces: at most `piece` bytes a read (0: as
     * many as asked for), and, with `cut`, a connection that BROKE once
     * `cut` bytes were read. */
    size_t piece, cut;
    /* Not OK: the fetch fails so before any head, its reason this. */
    os64_fetch_status_t fail;
    const char *fail_reason;
} fake_answer_t;

/* Called before each read that hands over bytes, with the bytes read so
 * far: a host turns its window there, as it would while a worker waits on
 * the wire. NULL calls nothing. */
static void (*fake_read_hook)(size_t at);

#define FAKE_ANSWERS 64
static fake_answer_t fake_answers[FAKE_ANSWERS];
static int nfake_answers;
/* A host's own answers (the WPT runner's checkout). `scratch` holds
 * whatever the answer points into, the fake's to free after the fetch. */
static bool (*fake_resolve)(const char *method, const char *url, fake_answer_t *out, char **scratch);
/* Told each request as it is sent, its body whole, when a host set one. */
static void (*fake_sent)(const char *method, const char *url, const char *body, size_t body_len);

typedef struct {
    char method[64];
    char url[512];
    char fields[OS64_FETCH_HOP_FIELDS_MAX]; /* headers_for's lines, whole */
    char extra[9000];           /* extra_headers */
    char body_headers[1024];
    char accept[512];
    bool accept_given;          /* opt.accept was passed, "" included (sent empty) */
    bool identity;
    char body[256];
    size_t body_len;
    char content_type[128];     /* opt.content_type, the body's, "" for none */
    char order[OS64_FETCH_ORDER_MAX];   /* opt.order, "" for none */
    bool keep_alive;
    char h2_priority[32];       /* opt.h2_priority, "" for none */
} fake_request_t;

#define FAKE_REQUESTS 64
static fake_request_t fake_requests[FAKE_REQUESTS];
static int nfake_requests;
static int fake_reads, fake_closes, fake_opens;

__attribute__((unused)) static void fake_fetch_reset(void) {
    memset(fake_answers,0,sizeof(fake_answers)); nfake_answers=0;
    memset(fake_requests,0,sizeof(fake_requests)); nfake_requests=0;
    fake_reads=fake_closes=fake_opens=0;
    fake_resolve=NULL;
    fake_sent=NULL;
    fake_read_hook=NULL;
}

__attribute__((unused)) static fake_answer_t *fake_answer(const char *method, const char *url, int32_t status, const char *headers,
                                  const char *body) {
    fake_answer_t *a=&fake_answers[nfake_answers++];
    memset(a,0,sizeof(*a));
    a->method=method; a->url=url; a->status=status; a->reason=status==200?"OK":"Fine";
    a->headers=headers?headers:""; a->body=body;
    return a;
}

/* The fields of request `i` that a case asks about, "" when it has none. */
__attribute__((unused)) static const char *fake_field(int i, const char *name, char *out, size_t cap) {
    out[0]='\0';
    if(i<0 || i>=nfake_requests) return out;
    const char *blocks[3]={fake_requests[i].fields,fake_requests[i].extra,fake_requests[i].body_headers};
    size_t n=strlen(name);
    for(int b=0;b<3;b++) {
        for(const char *p=blocks[b];*p;) {
            const char *colon=strchr(p,':'), *end=strstr(p,"\r\n");
            if(colon==NULL || end==NULL) break;
            if((size_t)(colon-p)==n && strncasecmp(p,name,n)==0) {
                snprintf(out,cap,"%.*s",(int)(end-colon-2),colon+2);
                return out;
            }
            p=end+2;
        }
    }
    return out;
}

struct os64_fetch {
    fake_answer_t a;
    char *scratch;
    size_t at, body_len;
    bool bodiless, over;
    uint64_t max_body;
    os64_fetch_head_t head;
    os64_fetch_status_t status;
    os64_fetch_detail_t detail;
    char location[2048];
    char reason[256];
    const os64_fetch_tap_t *tap;
    bool tap_open;              /* the tap heard this hop begin and not yet end */
    bool (*cancelled)(void *ctx);
    void *ctx;
};

/* The hop's end, said once. */
static void fake_tap_end(os64_fetch_t *f, os64_fetch_status_t status, bool redirected, const char *why) {
    if(!f->tap_open) return;
    f->tap_open=false;
    if(f->tap->end) f->tap->end(f->tap->ctx,status,redirected,why);
}

static bool fake_redirect(int32_t s) { return s==301||s==302||s==303||s==307||s==308; }
/* The redirects followed to reach the fetch being opened (os64_fetch_open
 * follows one by opening its target). */
static uint32_t fake_hops_in;
static void fake_fetch_free(os64_fetch_t *f) { free(f->scratch); os64_free(f); }

/* The redirect `f` answered `url` with, judged as libfetch judges a hop and
 * put to the caller's on_hop: the fetch of its target, or `f` itself,
 * stopped, when it is not followed. */
static os64_fetch_t *fake_hop(os64_fetch_t *f, const char *url, const os64_fetch_options_t *opt) {
    os64_fetch_hop_t *hop=&f->detail.hop;
    memset(hop,0,sizeof(*hop));
    hop->status=f->a.status;
    hop->number=fake_hops_in+1;
    os64_url_t from, to;
    bool from_parsed=os64_url_parse(url,&from)==OS64_URL_OK;
    if(!f->head.has_location || f->location[0]=='\0') hop->kind=OS64_FETCH_HOP_NONE;
    else if(os64_url_parse(f->location,&to)!=OS64_URL_OK) hop->kind=OS64_FETCH_HOP_UNUSABLE;
    else if(strcmp(to.scheme,"http") && strcmp(to.scheme,"https")) hop->kind=OS64_FETCH_HOP_SCHEME;
    else if(from_parsed && !strcmp(from.scheme,"https") && !strcmp(to.scheme,"http")) hop->kind=OS64_FETCH_HOP_DOWNGRADE;
    else if(!strcmp(f->location,url)) hop->kind=OS64_FETCH_HOP_SELF;
    else hop->kind=OS64_FETCH_HOP_WHOLE;
    if(hop->kind!=OS64_FETCH_HOP_NONE && hop->kind!=OS64_FETCH_HOP_UNUSABLE) {
        snprintf(hop->whole,sizeof(hop->whole),"%s",f->location);
        hop->target=to;
        if(hop->target.port==0) hop->target.port=!strcmp(to.scheme,"https")?443:80;
    }
    os64_fetch_verdict_t verdict=opt->on_hop(opt->ctx,hop);
    bool follow=verdict!=OS64_FETCH_HOP_STOP &&
        (hop->kind==OS64_FETCH_HOP_WHOLE ||
         ((hop->kind==OS64_FETCH_HOP_DOWNGRADE || hop->kind==OS64_FETCH_HOP_SELF) && verdict==OS64_FETCH_HOP_FOLLOW));
    if(!follow) { f->status=OS64_FETCH_REDIRECT_STOPPED; return f; }
    uint32_t most=opt->max_hops!=0 ? opt->max_hops : OS64_FETCH_HOPS_DEFAULT;
    if(fake_hops_in+1>most) {
        f->status=OS64_FETCH_TOO_MANY_HOPS;
        fake_tap_end(f,f->status,false,"fake: too many redirects");
        return f;
    }
    char next[sizeof(f->location)];
    snprintf(next,sizeof(next),"%s",f->location);
    fake_tap_end(f,OS64_FETCH_OK,true,"redirected; its body was not read");
    fake_fetch_free(f);
    fake_hops_in++;
    os64_fetch_t *there=os64_fetch_open(next,opt);
    fake_hops_in--;
    return there;
}

os64_fetch_t *os64_fetch_open(const char *url, const os64_fetch_options_t *opt) {
    os64_fetch_t *f=os64_calloc(1,sizeof(*f));
    if(f==NULL) return NULL;
    fake_opens++;
    const char *method=opt->method_name?opt->method_name:opt->method==OS64_FETCH_METHOD_POST?"POST":"GET";
    if(nfake_requests<FAKE_REQUESTS) {
        fake_request_t *q=&fake_requests[nfake_requests++];
        snprintf(q->method,sizeof(q->method),"%s",method);
        snprintf(q->url,sizeof(q->url),"%s",url);
        snprintf(q->extra,sizeof(q->extra),"%s",opt->extra_headers?opt->extra_headers:"");
        snprintf(q->body_headers,sizeof(q->body_headers),"%s",opt->body_headers?opt->body_headers:"");
        snprintf(q->accept,sizeof(q->accept),"%s",opt->accept?opt->accept:"");
        q->accept_given=opt->accept!=NULL;
        q->identity=opt->identity;
        snprintf(q->order,sizeof(q->order),"%s",opt->order?opt->order:"");
        q->keep_alive=opt->keep_alive;
        snprintf(q->h2_priority,sizeof(q->h2_priority),"%s",opt->h2_priority?opt->h2_priority:"");
        q->body_len=opt->body_len;
        snprintf(q->content_type,sizeof(q->content_type),"%s",opt->content_type?opt->content_type:"");
        if(opt->body) memcpy(q->body,opt->body,opt->body_len<sizeof(q->body)?opt->body_len:sizeof(q->body)-1);
    }
    os64_url_t u;
    bool parsed=os64_url_parse(url,&u)==OS64_URL_OK;
    bool encrypted=parsed && !strcmp(u.scheme,"https");
    if(parsed && u.port==0) u.port=encrypted?443:80;
    f->tap=opt->tap;
    f->cancelled=opt->cancelled;
    f->ctx=opt->ctx;
    if(f->tap!=NULL) {
        f->tap_open=true;
        if(f->tap->begin) f->tap->begin(f->tap->ctx,url,method,fake_hops_in);
    }
    if(opt->cancelled && opt->cancelled(opt->ctx)) {
        f->status=OS64_FETCH_INTERRUPTED;
        fake_tap_end(f,f->status,false,"fake: cancelled");
        return f;
    }
    char fields[OS64_FETCH_HOP_FIELDS_MAX];
    fields[0]='\0';
    if(opt->headers_for && parsed) {
        if(!opt->headers_for(opt->ctx,&u,encrypted,fields,sizeof(fields))) {
            f->status=OS64_FETCH_REQUEST_FAILED;
            fake_tap_end(f,f->status,false,"fake: the request's fields were refused");
            return f;
        }
        if(nfake_requests<=FAKE_REQUESTS) snprintf(fake_requests[nfake_requests-1].fields,sizeof(fake_requests[0].fields),"%s",fields);
    }
    bool found=false;
    for(int i=0;i<nfake_answers && !found;i++)
        if((fake_answers[i].method==NULL || !strcmp(fake_answers[i].method,method)) && !strcmp(fake_answers[i].url,url)) {
            f->a=fake_answers[i]; found=true;
        }
    if(fake_sent!=NULL) fake_sent(method,url,opt->body,opt->body_len);
    if(!found && fake_resolve!=NULL) found=fake_resolve(method,url,&f->a,&f->scratch);
    if(!found) {
        f->status=OS64_FETCH_DIAL_FAILED; snprintf(f->reason,sizeof(f->reason),"fake: no answer for %s %s",method,url);
        fake_tap_end(f,f->status,false,f->reason);
        return f;
    }
    if(f->a.fail!=OS64_FETCH_OK) {
        f->status=f->a.fail;
        snprintf(f->reason,sizeof(f->reason),"%s",f->a.fail_reason?f->a.fail_reason:"fake: it failed");
        fake_tap_end(f,f->status,false,f->reason);
        return f;
    }
    if(f->tap!=NULL && f->tap->sent) {
        size_t cap=strlen(method)+strlen(url)+strlen(fields)+(opt->extra_headers?strlen(opt->extra_headers):0)+
                   (opt->body_headers?strlen(opt->body_headers):0)+(parsed?strlen(u.host):0)+64;
        char *text=malloc(cap);
        if(text!=NULL) {
            int n=snprintf(text,cap,"%s %s HTTP/1.1\r\nHost: %s\r\n%s%s%s\r\n",method,url,parsed?u.host:"",fields,
                           opt->extra_headers?opt->extra_headers:"",opt->body_headers?opt->body_headers:"");
            os64_fetch_sent_t sent={.text=text,.text_len=(size_t)n,.body=opt->body,.body_len=opt->body_len};
            f->tap->sent(f->tap->ctx,&sent);
            free(text);
        }
    }
    if(f->a.body && f->a.body_len==0) f->a.body_len=strlen(f->a.body);
    /* The head, line by line, as libfetch hands it over. */
    for(const char *p=f->a.headers?f->a.headers:"";*p;) {
        const char *colon=strchr(p,':'), *end=strstr(p,"\r\n");
        if(colon==NULL || end==NULL) break;
        const char *v=colon+1; while(*v==' ') v++;
        size_t nlen=(size_t)(colon-p), vlen=(size_t)(end-v);
        if(opt->on_header) opt->on_header(opt->ctx,p,nlen,v,vlen);
        if(f->tap!=NULL && f->tap->field) f->tap->field(f->tap->ctx,p,nlen,v,vlen);
        if(nlen==10 && !strncasecmp(p,"set-cookie",10) && opt->on_set_cookie && parsed)
            opt->on_set_cookie(opt->ctx,&u,encrypted,v,vlen);
        if(nlen==8 && !strncasecmp(p,"location",8)) {
            snprintf(f->location,sizeof(f->location),"%.*s",(int)vlen,v);
            f->head.has_location=true;
        }
        /* What the reply says about keeping it, as libfetch reports it
         * (fetch.h's keep), and its type. */
        static const struct { const char *name; size_t off; } kKeep[]={
            {"cache-control",offsetof(os64_fetch_keep_t,cache_control)},{"pragma",offsetof(os64_fetch_keep_t,pragma)},
            {"etag",offsetof(os64_fetch_keep_t,etag)},{"last-modified",offsetof(os64_fetch_keep_t,last_modified)},
            {"expires",offsetof(os64_fetch_keep_t,expires)},{"date",offsetof(os64_fetch_keep_t,date)},
            {"age",offsetof(os64_fetch_keep_t,age)},{"vary",offsetof(os64_fetch_keep_t,vary)}};
        for(size_t k=0;k<sizeof(kKeep)/sizeof(kKeep[0]);k++)
            if(nlen==strlen(kKeep[k].name) && !strncasecmp(p,kKeep[k].name,nlen))
                snprintf((char *)&f->head.keep+kKeep[k].off,OS64_FETCH_KEEP_FIELD,"%.*s",(int)vlen,v);
        if(nlen==12 && !strncasecmp(p,"content-type",12))
            snprintf(f->head.content_type,sizeof(f->head.content_type),"%.*s",(int)vlen,v);
        /* The length it says, which the body here need not have. */
        if(nlen==14 && !strncasecmp(p,"content-length",14)) {
            f->head.has_length=true;
            f->head.length=strtoull(v,NULL,10);
        }
        p=end+2;
    }
    for(const char *p=f->a.omitted?f->a.omitted:"";*p;) {
        const char *end=strstr(p,"\r\n");
        if(end==NULL) break;
        if(opt->on_header) opt->on_header(opt->ctx,p,(size_t)(end-p),NULL,0);
        if(f->tap!=NULL && f->tap->field) f->tap->field(f->tap->ctx,p,(size_t)(end-p),NULL,0);
        p=end+2;
    }
    f->head.status=f->a.status;
    f->head.method=opt->method;
    snprintf(f->head.reason,sizeof(f->head.reason),"%s",f->a.reason?f->a.reason:"");
    if(f->tap!=NULL && f->tap->headed) f->tap->headed(f->tap->ctx,f->head.status,f->head.reason,false);
    f->head.location=f->location;
    f->head.encrypted=encrypted;
    snprintf(f->head.url_text,sizeof(f->head.url_text),"%s",url);
    f->head.hops=fake_hops_in;
    f->bodiless=!strcmp(method,"HEAD") || f->a.status==204 || f->a.status==205 || f->a.status==304;
    f->max_body=opt->max_body;
    f->body_len=f->bodiless?0:f->a.body_len;
    f->status=opt->method_name && fake_redirect(f->a.status) ? OS64_FETCH_REDIRECT_STOPPED : OS64_FETCH_OK;
    if(opt->on_hop!=NULL && opt->method_name==NULL && fake_redirect(f->a.status)) return fake_hop(f,url,opt);
    return f;
}
/* What libfetch has counted of the body so far, as far as the fake knows:
 * the bytes handed over. */
const os64_fetch_progress_t *os64_fetch_progress(const os64_fetch_t *f) {
    static os64_fetch_progress_t p;
    memset(&p,0,sizeof(p));
    p.produced=f->at;
    return &p;
}
os64_fetch_status_t os64_fetch_status(const os64_fetch_t *f) { return f->status; }
const os64_fetch_detail_t *os64_fetch_detail(const os64_fetch_t *f) { return &f->detail; }
const os64_fetch_head_t *os64_fetch_head(const os64_fetch_t *f) {
    return f->status==OS64_FETCH_OK || f->status==OS64_FETCH_REDIRECT_STOPPED ? &f->head : NULL;
}
int64_t os64_fetch_read(os64_fetch_t *f, void *buf, size_t cap) {
    fake_reads++;
    if(f->over) return f->status==OS64_FETCH_OK||f->status==OS64_FETCH_REDIRECT_STOPPED ? 0 : -1;
    if(cap==0) return -1;
    if(f->cancelled && f->cancelled(f->ctx)) {
        f->over=true; f->status=OS64_FETCH_INTERRUPTED;
        fake_tap_end(f,f->status,false,"fake: cancelled");
        return -1;
    }
    /* The status is the last outcome's: a read's, once one is made. */
    size_t left=f->body_len-f->at;
    if(f->a.cut!=0 && f->at>=f->a.cut) {
        f->over=true; f->status=OS64_FETCH_BROKE;
        fake_tap_end(f,f->status,false,"fake: the connection broke");
        return -1;
    }
    if(left==0) { f->over=true; f->status=OS64_FETCH_OK; fake_tap_end(f,f->status,false,NULL); return 0; }
    if(fake_read_hook!=NULL) fake_read_hook(f->at);
    size_t n=cap<left?cap:left;
    if(f->a.piece!=0 && n>f->a.piece) n=f->a.piece;
    if(f->a.cut!=0 && f->at+n>f->a.cut) n=f->a.cut-f->at;
    if(f->max_body && f->at+n>f->max_body) {
        if(f->at>=f->max_body) {
            f->over=true; f->status=OS64_FETCH_LIMIT;
            fake_tap_end(f,f->status,false,"fake: past the body's limit");
            return -1;
        }
        n=(size_t)(f->max_body-f->at);
    }
    memcpy(buf,f->a.body+f->at,n); f->at+=n;
    if(f->tap!=NULL && f->tap->piece) f->tap->piece(f->tap->ctx,buf,n);
    return (int64_t)n;
}
const char *os64_fetch_reason(os64_fetch_t *f) { return f->reason[0]?f->reason:"fake: the fetch failed"; }
void os64_fetch_close(os64_fetch_t *f) {
    if(f==NULL) return;
    fake_closes++;
    fake_tap_end(f,f->cancelled && f->cancelled(f->ctx) ? OS64_FETCH_INTERRUPTED : f->status,false,
                 "closed by its caller before the body's end");
    free(f->scratch);
    os64_free(f);
}
