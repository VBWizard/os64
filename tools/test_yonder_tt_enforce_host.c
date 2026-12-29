/* test_yonder_tt_enforce_host.c: one of the enforcement pages of
 * tools/tt_captures, visited by yonder's own window as the WPT runner visits
 * a page (test_yonder_wpt_host.c, included whole), and the rows it reports
 * printed as tt_cap.sh keeps Chrome's. tools/test_yonder_tt_enforce.sh
 * builds it, runs it and holds the rows to the captures.
 *
 *   yonder-tt-enforce --captures <tools/tt_captures> --page <file>
 *                     --mode <mode> [--header <mode>=<line>]...
 *
 * It answers what tt_serve.py answers: a tt_* file at /<mode>/<file>, under
 * the headers MODES names for the mode, which the driver takes from
 * that file (`meta: <policy>` for one the page's META slot takes), and the
 * query's own csp=, ro=, h= and status=, and the same at localhost, another
 * origin; /hold's gif at once; and a POST to /report, whose body is the answer once
 * it holds a DONE line. Nothing is sent to a report-uri, so /csp_report is
 * never asked. */
#define WPT_HOST_NO_MAIN
#include "test_yonder_wpt_host.c"

#define TT_HOST "http://127.0.0.1:8811/"
#define TT_OTHER "http://localhost:8811/"

static const char *tt_captures;
static struct { const char *mode, *line; } tt_headers[64];
static size_t tt_nheaders;
static char *tt_report;
static size_t tt_report_len;

/* A query's value, percent- and plus-decoded, malloc'd. */
static char *tt_decoded(const char *at, size_t n) {
    char *out=wpt_must(malloc(n+1));
    size_t k=0;
    for(size_t i=0;i<n;i++) {
        if(at[i]=='%' && i+2<n && isxdigit((unsigned char)at[i+1]) && isxdigit((unsigned char)at[i+2])) {
            char hex[3]={at[i+1],at[i+2],0};
            out[k++]=(char)strtol(hex,NULL,16); i+=2;
        } else out[k++]=at[i]=='+' ? ' ' : at[i];
    }
    out[k]='\0';
    return out;
}

static char *tt_serve(const char *url, size_t *len, char **headers) {
    bool other=strncmp(url,TT_OTHER,strlen(TT_OTHER))==0;
    if(!other && strncmp(url,TT_HOST,strlen(TT_HOST))!=0) return NULL;
    const char *path=url+strlen(other ? TT_OTHER : TT_HOST);
    wpt_own_status=200;
    size_t plen=strcspn(path,"?#");
    const char *query=path[plen]=='?' ? path+plen+1 : "";
    const char *slash=memchr(path,'/',plen);
    if((plen==4 && !strncmp(path,"hold",4)) || (plen==6 && !strncmp(path,"report",6))) {
        static const unsigned char kGif[]={0x47,0x49,0x46,0x38,0x39,0x61,1,0,1,0,0x80,0,0,0,0,0,0xff,0xff,0xff,0x21,
            0xf9,4,1,0,0,0,0,0x2c,0,0,0,0,1,0,1,0,0,2,2,0x44,1,0,0x3b};
        *len=sizeof(kGif);
        char *gif=wpt_must(malloc(*len+1));
        memcpy(gif,kGif,*len); gif[*len]='\0';
        *headers=wpt_strdup("");
        return gif;
    }
    if(slash==NULL || strncmp(slash+1,"tt_",3)!=0 || memchr(slash+1,'/',(size_t)(path+plen-slash-1))!=NULL) return NULL;
    char *file=wpt_fmt("%s/%.*s",tt_captures,(int)(path+plen-slash-1),slash+1);
    char *bytes=wpt_slurp(file,len);
    free(file);
    if(bytes==NULL) return NULL;
    *headers=wpt_strdup("");
    char *meta=wpt_strdup("");
    size_t mlen=(size_t)(slash-path);
    for(size_t i=0;i<tt_nheaders;i++) {
        if(strlen(tt_headers[i].mode)!=mlen || strncmp(tt_headers[i].mode,path,mlen)!=0) continue;
        const char *line=tt_headers[i].line;
        if(!strncmp(line,"meta: ",6)) {
            char *value=wpt_escape(line+6);
            wpt_append(&meta,wpt_fmt("<meta http-equiv=\"Content-Security-Policy\" content=\"%s\">",value));
            free(value);
        } else wpt_append(headers,wpt_fmt("%s\r\n",line));
    }
    for(const char *q=query;*q!='\0' && *q!='#';) {
        size_t n=strcspn(q,"&#"), skip=strcspn(q,"=")+1;
        const char *name=!strncmp(q,"csp=",4) ? "Content-Security-Policy: "
                        : !strncmp(q,"ro=",3) ? "Content-Security-Policy-Report-Only: " : !strncmp(q,"h=",2) ? "" : NULL;
        if(!strncmp(q,"status=",7)) wpt_own_status=atoi(q+7);
        if(name!=NULL) {
            char *value=tt_decoded(q+skip,n-skip);
            wpt_append(headers,wpt_fmt("%s%s\r\n",name,value));
            free(value);
        }
        q+=n;
        if(*q=='&') q++;
    }
    char *slot=strstr(bytes,"<!--META-->");
    if(slot!=NULL && meta[0]!='\0') {
        char *joined=wpt_fmt("%.*s%s%s",(int)(slot-bytes),bytes,meta,slot+strlen("<!--META-->"));
        free(bytes);
        bytes=joined;
        *len=strlen(bytes);
    }
    free(meta);
    return bytes;
}

static void tt_sent(const char *method, const char *url, const char *body, size_t body_len) {
    if(strcmp(method,"POST")!=0 || strncmp(url,TT_HOST "report",strlen(TT_HOST "report"))!=0 || body==NULL) return;
    tt_report=wpt_must(realloc(tt_report,tt_report_len+body_len+2));
    memcpy(tt_report+tt_report_len,body,body_len);
    tt_report_len+=body_len;
    tt_report[tt_report_len++]='\n';
    tt_report[tt_report_len]='\0';
}

/* The report once it is whole. */
static char *tt_reported(void) {
    if(tt_report==NULL || strstr(tt_report,"\nDONE\n")==NULL) return NULL;
    char *text=tt_report;
    tt_report=NULL;
    return text;
}

int main(int argc, char **argv) {
    const char *page=NULL, *mode=NULL;
    for(int i=1;i<argc;i+=2) {
        if(i+1==argc) return 2;
        if(!strcmp(argv[i],"--captures")) tt_captures=argv[i+1];
        else if(!strcmp(argv[i],"--page")) page=argv[i+1];
        else if(!strcmp(argv[i],"--mode")) mode=argv[i+1];
        else if(!strcmp(argv[i],"--header") && strchr(argv[i+1],'=')!=NULL &&
                tt_nheaders<sizeof(tt_headers)/sizeof(tt_headers[0])) {
            char *line=strchr(argv[i+1],'=');
            *line='\0';
            tt_headers[tt_nheaders].mode=argv[i+1];
            tt_headers[tt_nheaders++].line=line+1;
        } else return 2;
    }
    if(tt_captures==NULL || page==NULL || mode==NULL) return 2;
    wpt_root=tt_captures;
    wpt_dir="trusted-types";    /* its frames load, as that directory's do */
    wpt_serve_own=tt_serve;
    wpt_sent_own=tt_sent;
    wpt_script_memory=(size_t)YONDER_SCRIPT_MEMORY_MB_DEFAULT<<20;
    os64_text_options_t options={.memory={.alloc=probe_alloc,.free=probe_free},
        .backend=flow_test_backend(),.memory_cap=8*1024*1024};
    check(os64_text_create(&options,&probe_text)==OS64_FONT_OK,"text context");
    check(os64_text_font_bitmap(probe_text,&probe_font)==OS64_FONT_OK,"bitmap face");
    char *url=wpt_fmt(TT_HOST "%s/%s",mode,page), *lines=NULL;
    size_t len=0;
    char *html=tt_serve(url,&len,&lines);
    if(html==NULL) { fprintf(stderr,"tt enforce: no %s\n",page); return 2; }
    wpt_outcome_t out;
    memset(&out,0,sizeof(out));
    char *rows=wpt_visit(url,html,len,lines,4*WPT_LONG_BUDGET_MS,tt_reported,&out);
    free(html); free(lines); free(url);
    if(rows==NULL) {
        /* What the page had sent, and what it and its frames said of errors. */
        fprintf(stderr,"tt enforce: %s/%s: %s\n%s%s\n",mode,page,out.why,
                tt_report!=NULL ? tt_report : "",yonder_host_console);
        return 1;
    }
    fputs(rows,stdout);
    free(rows);
    return failures==0 ? 0 : 1;
}
