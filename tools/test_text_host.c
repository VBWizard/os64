#include "text_internal.h"
#include "os64/text_draw.h"
#include "os64/draw.h"
#include "os64/charset.h"
#include "fake_backend.h"
#include "os64/str.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static size_t checks,live,allocations,deny;
static const char *current="setup";
#define CHECK(x) do {checks++;if(!(x)){fprintf(stderr,"FAIL %s:%d [%s]: %s\n",__FILE__,__LINE__,current,#x);exit(1);}}while(0)
typedef union {max_align_t align;size_t bytes;} block;
static void *alloc(void *ctx,size_t bytes)
{
    (void)ctx;allocations++;
    if (deny && allocations==deny) return NULL;
    block *b=malloc(sizeof(*b)+bytes);if(!b)return NULL;
    b->bytes=bytes;live+=bytes;return b+1;
}
static void release(void *ctx,void *p,size_t bytes)
{
    (void)ctx;block *b=(block *)p-1;CHECK(b->bytes==bytes);live-=bytes;free(b);
}
static os64_text_context_t *c;
static os64_text_context_t *create(size_t total,size_t cache)
{
    os64_text_options_t o={.memory={NULL,alloc,release},.backend=os64_fake_font_backend(),.memory_cap=total,.cache_cap=cache};
    os64_text_context_t *context=NULL;CHECK(os64_text_create(&o,&context)==OS64_FONT_OK);return context;
}
static os64_text_font_t *open_font(os64_text_context_t *ctx,uint8_t name)
{
    os64_text_font_t *f=NULL;os64_font_face_options_t o={16,OS64_FONT_HINT_NORMAL};
    CHECK(os64_text_font_open(ctx,&name,1,&o,&f)==OS64_FONT_OK);return f;
}
static bool rect_eq(os64_font_rect_t a,os64_font_rect_t b)
{return a.x0==b.x0 && a.y0==b.y0 && a.x1==b.x1 && a.y1==b.y1;}
#include "text_vectors.h"

static os64_text_run_t *layout(os64_text_context_t *ctx,os64_text_font_t *f,
    const uint8_t *bytes,size_t length,os64_text_encoding_t encoding,int32_t cell)
{
    os64_text_layout_t o={.fonts=&f,.font_count=1,.encoding=encoding,.tab_interval=512,.cell_advance=cell};
    os64_text_run_t *r=NULL;CHECK(os64_text_layout(ctx,bytes,length,&o,&r)==OS64_FONT_OK);return r;
}
static void lifetimes(void)
{
    current="cache ownership";c=create(0,1);os64_text_font_t *f=open_font(c,'P');
    os64_text_run_t *a=layout(c,f,(const uint8_t *)"iW",2,0,0);
    os64_text_run_t *b=layout(c,f,(const uint8_t *)"i",1,0,0);
    CHECK(a->images[0]==b->images[0] && c->cache_bytes>c->cache_cap);
    text_image *image=a->images[0];uint8_t saved=image->view.coverage[0];
    CHECK(text_evict(c)==0 && image->view.coverage[0]==saved);
    CHECK(os64_text_destroy(c)==OS64_FONT_BUSY);
    os64_text_font_release(f);CHECK(os64_text_destroy(c)==OS64_FONT_BUSY);
    os64_text_run_release(a);CHECK(b->images[0]->view.coverage[0]==saved);
    os64_text_run_release(b);CHECK(c->cache_bytes==0 && c->fonts==NULL);
    CHECK(os64_text_destroy(c)==OS64_FONT_OK && live==0);
    current="reload identity";c=create(0,0);
    uint8_t source='P';os64_font_face_options_t o={16,0};
    CHECK(os64_text_font_open(c,&source,1,&o,&f)==OS64_FONT_OK);
    source='M';os64_text_font_t *g=NULL;CHECK(os64_text_font_open(c,&source,1,&o,&g)==OS64_FONT_OK);
    a=layout(c,f,(uint8_t *)"i",1,0,0);b=layout(c,g,(uint8_t *)"i",1,0,0);
    CHECK(a->view.advance_x==192 && b->view.advance_x==512);
    CHECK(a->view.glyphs[0].font_identity!=b->view.glyphs[0].font_identity);
    CHECK(a->images[0]!=b->images[0]);
    os64_text_run_release(a);os64_text_run_release(b);os64_text_font_release(f);os64_text_font_release(g);
    CHECK(os64_text_destroy(c)==OS64_FONT_OK && live==0);
    /* Two sizes of one file are two faces over one copy of its bytes, which
     * lives until the last of them is released; equal bytes from another
     * buffer are the same file. */
    current="one copy per file";c=create(0,0);
    uint8_t one='P',two='P';os64_font_face_options_t small={16,0},big={32,0};
    CHECK(os64_text_font_open(c,&one,1,&small,&f)==OS64_FONT_OK);
    CHECK(os64_text_font_open(c,&two,1,&big,&g)==OS64_FONT_OK);
    CHECK(f->identity!=g->identity && f->file==g->file && f->file->refs==2 && c->files->next==NULL);
    os64_text_font_release(f);CHECK(c->files==g->file && g->file->refs==1);
    a=layout(c,g,(uint8_t *)"i",1,0,0);CHECK(a->view.glyph_count==1);
    os64_text_run_release(a);os64_text_font_release(g);
    CHECK(c->files==NULL && os64_text_destroy(c)==OS64_FONT_OK && live==0);
}
static void shared_runs(void)
{
    current="shared run survives original owner and cache pressure";
    CHECK(os64_text_run_retain(NULL)==OS64_FONT_BAD_ARGUMENT);
    os64_text_run_release(NULL);
    c=create(0,1);os64_text_font_t *f=open_font(c,'P');
    os64_text_run_t *source=layout(c,f,(const uint8_t *)"iW",2,0,0);
    os64_text_run_t *copy=source;
    os64_text_run_view_t before,after;
    CHECK(os64_text_run_view(source,&before)==OS64_FONT_OK);
    size_t allocated=allocations,bytes=c->live;
    c->cap=c->live;deny=allocations+1;
    CHECK(os64_text_run_retain(copy)==OS64_FONT_OK);
    CHECK(allocations==allocated && c->live==bytes && c->runs==1);
    deny=0;c->cap=OS64_TEXT_MEMORY_DEFAULT;
    text_image *image=source->images[0];uint8_t coverage=image->view.coverage[0];
    os64_text_run_release(source);
    for (unsigned i=0;i<8;i++) {
        os64_text_run_t *pressure=layout(c,f,(const uint8_t *)"AVej",4,0,0);
        os64_text_run_release(pressure);
        CHECK(image->view.coverage[0]==coverage);
    }
    os64_text_font_release(f);
    CHECK(os64_text_destroy(c)==OS64_FONT_BUSY && c->runs==1);
    CHECK(text_evict(c)==0 && image->view.coverage[0]==coverage);
    CHECK(os64_text_run_view(copy,&after)==OS64_FONT_OK);
    CHECK(after.bytes==before.bytes && after.glyphs==before.glyphs && after.carets==before.carets);
    CHECK(after.byte_count==2 && !memcmp(after.bytes,"iW",2) && after.advance_x==before.advance_x);
    os64_text_caret_t caret;
    CHECK(os64_text_caret(copy,2,OS64_TEXT_AFTER,&caret)==OS64_FONT_OK && caret.x==before.advance_x);
    CHECK(os64_text_hit(copy,0,&caret)==OS64_FONT_OK && caret.byte_offset==0);
    os64_text_run_release(copy);
    CHECK(c->runs==0 && c->fonts==NULL && c->cache_bytes==0);
    CHECK(os64_text_destroy(c)==OS64_FONT_OK && live==0);

    current="shared empty run, overflow and reverse release order";
    c=create(0,1);f=open_font(c,'P');source=layout(c,f,NULL,0,0,0);copy=source;
    CHECK(os64_text_run_retain(copy)==OS64_FONT_OK && c->runs==1);
    copy->refs=SIZE_MAX;allocated=allocations;bytes=c->live;
    CHECK(os64_text_run_retain(copy)==OS64_FONT_LIMIT && copy->refs==SIZE_MAX);
    CHECK(allocations==allocated && c->live==bytes && c->runs==1);
    copy->refs=2; // Restore the two real owners after the overflow probe.
    os64_text_run_release(copy);
    os64_text_font_release(f);
    CHECK(os64_text_destroy(c)==OS64_FONT_BUSY);
    CHECK(os64_text_run_view(source,&after)==OS64_FONT_OK && after.byte_count==0 && after.caret_count==1);
    os64_text_run_release(source);
    CHECK(os64_text_destroy(c)==OS64_FONT_OK && live==0);
}

static void warm_run_allocations(void)
{
    /* Cached glyphs leave only the run's own storage to allocate. The copied
     * bytes and caret data must survive both the input and the warming run. */
    char long_line[4097];memset(long_line,'i',sizeof(long_line)-1);long_line[sizeof(long_line)-1]=0;
    const char *cases[]={"AVeWi", "\t\t", "", long_line};
    for (size_t n=0;n<sizeof(cases)/sizeof(cases[0]);n++) {
        current="one allocation for a warm run, including empty and tabs";
        c=create(0,1);os64_text_font_t *f=open_font(c,'P');
        uint8_t input[sizeof(long_line)];size_t length=strlen(cases[n]);memcpy(input,cases[n],length);
        os64_text_run_t *warm=layout(c,f,input,length,0,0);
        os64_text_run_view_t expected,actual;
        CHECK(os64_text_run_view(warm,&expected)==OS64_FONT_OK);
        size_t before=allocations;deny=before+2;
        os64_text_run_t *r=layout(c,f,input,length,0,0);
        CHECK(allocations==before+1);deny=0;
        CHECK(os64_text_run_view(r,&actual)==OS64_FONT_OK);
        CHECK(actual.advance_x==expected.advance_x && actual.glyph_count==expected.glyph_count &&
              actual.caret_count==expected.caret_count && rect_eq(actual.ink,expected.ink));
        for (size_t i=0;i<actual.glyph_count;i++) {
            CHECK(actual.glyphs[i].glyph_index==expected.glyphs[i].glyph_index &&
                  actual.glyphs[i].x==expected.glyphs[i].x);
        }
        for (size_t i=0;i<actual.caret_count;i++) {
            CHECK(actual.carets[i].byte_offset==expected.carets[i].byte_offset &&
                  actual.carets[i].x==expected.carets[i].x);
        }
        memset(input,0,sizeof(input));os64_text_run_release(warm);os64_text_font_release(f);
        CHECK(actual.byte_count==length && (!length || !memcmp(actual.bytes,cases[n],length)));
        os64_text_caret_t end;
        CHECK(os64_text_caret(r,length,OS64_TEXT_AFTER,&end)==OS64_FONT_OK && end.x==actual.advance_x);
        os64_text_run_release(r);
        CHECK(os64_text_destroy(c)==OS64_FONT_OK && live==0);
    }
}

static void failures(void)
{
    current="allocation-denial cleanup";
    for(size_t point=1;point<30;point++) {
        c=create(0,0);os64_text_font_t *f=open_font(c,'P');
        os64_text_run_t *held=layout(c,f,(uint8_t *)"W",1,0,0);
        size_t baseline=allocations;deny=baseline+point;
        os64_text_layout_t o={.fonts=&f,.font_count=1,.tab_interval=512};
        os64_text_run_t *r=(void *)1;
        os64_font_status_t status=os64_text_layout(c,(uint8_t *)"AVeWi",5,&o,&r);
        CHECK(status==OS64_FONT_OK || (status==OS64_FONT_NO_MEMORY && !r));
        CHECK(held->view.advance_x==576 && held->images[0]->view.coverage[0]==34);
        deny=0;os64_text_run_release(r);os64_text_run_release(held);os64_text_font_release(f);
        CHECK(os64_text_destroy(c)==OS64_FONT_OK && live==0);
    }
    current="context cap with pinned run";c=create(0,0);os64_text_font_t *f=open_font(c,'P');
    os64_text_run_t *held=layout(c,f,(uint8_t *)"W",1,0,0);
    c->cap=c->live;size_t before=allocations;
    os64_text_layout_t o={.fonts=&f,.font_count=1,.tab_interval=512};os64_text_run_t *r=(void *)1;
    CHECK(os64_text_layout(c,(uint8_t *)"i",1,&o,&r)==OS64_FONT_LIMIT && !r);
    CHECK(allocations==before && held->view.advance_x==576);
    c->cap=OS64_TEXT_MEMORY_DEFAULT;r=layout(c,f,(uint8_t *)"i",1,0,0);
    os64_text_run_release(r);os64_text_run_release(held);os64_text_font_release(f);
    CHECK(os64_text_destroy(c)==OS64_FONT_OK && live==0);
    current="cap recovers by evicting unpinned entries";c=create(0,0);f=open_font(c,'P');
    r=layout(c,f,(uint8_t *)"AVeWi",5,0,0);os64_text_run_release(r);
    CHECK(c->cache_bytes>0);c->cap=c->live+256;
    r=layout(c,f,(uint8_t *)"j",1,0,0);CHECK(r->view.advance_x==256);
    os64_text_run_release(r);os64_text_font_release(f);CHECK(os64_text_destroy(c)==OS64_FONT_OK && live==0);
}

static os64_font_status_t small_engine(const os64_font_engine_options_t *options,os64_font_engine_t **out)
{
    os64_font_engine_options_t o=*options;o.memory_cap=400;
    return os64_fake_font_backend()->engine_create(&o,out);
}
static os64_font_status_t reverse_pair(os64_font_face_t *face,uint32_t left,uint32_t right,os64_font_pos_t *out)
{
    (void)face;(void)left;(void)right;*out=-10000;return OS64_FONT_OK;
}
static unsigned lookup_refusals,lookup_calls;
static os64_font_status_t refusing_lookup(os64_font_face_t *face,uint32_t scalar,uint32_t *out)
{
    lookup_calls++;
    if(lookup_refusals) {lookup_refusals--;*out=0;return OS64_FONT_LIMIT;}
    return os64_fake_font_backend()->lookup(face,scalar,out);
}
static void backend_limits(void)
{
    current="backend cap distinct from context cap";
    os64_font_backend_t backend=*os64_fake_font_backend();backend.engine_create=small_engine;
    os64_text_options_t options={.memory={NULL,alloc,release},.backend=&backend};
    CHECK(os64_text_create(&options,&c)==OS64_FONT_OK);
    os64_text_font_t *f=open_font(c,'P');os64_text_run_t *held=layout(c,f,(uint8_t *)"W",1,0,0),*r=NULL;
    os64_text_layout_t o={.fonts=&f,.font_count=1,.tab_interval=512};
    os64_font_status_t result=os64_text_layout(c,(uint8_t *)"AV",2,&o,&r);
    CHECK(result==OS64_FONT_LIMIT && !r);
    CHECK(c->refusal==OS64_FONT_OK && c->live<c->cap && held->view.advance_x==576);
    os64_text_run_release(held);
    r=layout(c,f,(uint8_t *)"AV",2,0,0);CHECK(r->view.advance_x==832);
    os64_text_run_release(r);os64_text_font_release(f);CHECK(os64_text_destroy(c)==OS64_FONT_OK && live==0);
    current="lookup cap retry requires eviction and is bounded";
    backend=*os64_fake_font_backend();backend.lookup=refusing_lookup;options.backend=&backend;
    CHECK(os64_text_create(&options,&c)==OS64_FONT_OK);f=open_font(c,'P');
    held=layout(c,f,(uint8_t *)"W",1,0,0);os64_text_run_release(held);
    lookup_calls=0;lookup_refusals=1;
    r=layout(c,f,(uint8_t *)"A",1,0,0);CHECK(lookup_calls==2);
    lookup_calls=0;lookup_refusals=1;
    CHECK(os64_text_layout(c,(uint8_t *)"V",1,&o,&held)==OS64_FONT_LIMIT && !held && lookup_calls==1);
    os64_text_run_release(r);lookup_calls=0;lookup_refusals=2;
    CHECK(os64_text_layout(c,(uint8_t *)"V",1,&o,&r)==OS64_FONT_LIMIT && !r && lookup_calls==2);
    lookup_refusals=0;
    os64_text_font_release(f);CHECK(os64_text_destroy(c)==OS64_FONT_OK && live==0);
    current="kerning cannot reverse insertion boundaries";
    backend=*os64_fake_font_backend();backend.pair_adjust=reverse_pair;options.backend=&backend;
    CHECK(os64_text_create(&options,&c)==OS64_FONT_OK);f=open_font(c,'P');
    r=layout(c,f,(uint8_t *)"AV",2,0,0);
    CHECK(r->view.advance_x==896 && r->view.carets[1].x==448);
    os64_text_run_release(r);os64_text_font_release(f);CHECK(os64_text_destroy(c)==OS64_FONT_OK && live==0);
}
static void geometry(void)
{
    current="clips, blending and atomic paint failure";c=create(0,0);os64_text_font_t *f=open_font(c,'P');
    os64_text_layout_t overflow={.fonts=&f,.font_count=1,.tab_interval=512,.encoding=OS64_TEXT_LATIN1,.cell_advance=INT32_MAX};
    os64_text_run_t *rejected=NULL;size_t before=allocations;
    CHECK(os64_text_layout(c,(uint8_t *)"WW",2,&overflow,&rejected)==OS64_FONT_LIMIT && !rejected);
    CHECK(allocations==before);

    os64_text_run_t *r=layout(c,f,(uint8_t *)"iW",2,0,0);
    uint32_t pixels[20*20];for(size_t n=0;n<400;n++)pixels[n]=0xff000000;
    os64_gui_surface_t s={pixels,16,20,20};
    CHECK(os64_text_draw(r,&s,(os64_gui_rect_t){1,1,5,9},0,10,0xffffff)==OS64_FONT_OK);
    CHECK(pixels[1*20+1]==0xff111111 && pixels[1*20+3]==0xff222222);
    CHECK(pixels[0]==0xff000000 && pixels[1*20+6]==0xff000000 && pixels[19]==0xff000000);
    uint32_t copy[400];memcpy(copy,pixels,sizeof(copy));
    CHECK(os64_text_draw(r,&s,(os64_gui_rect_t){0,0,16,20},INT32_MAX,10,0xffffff)==OS64_FONT_LIMIT);
    CHECK(memcmp(copy,pixels,sizeof(copy))==0);
    CHECK(os64_text_draw(r,&s,(os64_gui_rect_t){0,0,0,20},INT32_MAX,10,0xffffff)==OS64_FONT_OK);
    os64_text_run_release(r);
    r=layout(c,f,(uint8_t *)"WW",2,OS64_TEXT_LATIN1,256);
    for(size_t n=0;n<400;n++)pixels[n]=0xff000000;
    CHECK(os64_text_draw(r,&s,(os64_gui_rect_t){0,0,16,20},0,12,0xffffff)==OS64_FONT_OK);
    CHECK(pixels[3*20+7]==0xff222222 && pixels[3*20+8]==0xff000000);
    os64_text_run_release(r);
    os64_text_layout_t o={.fonts=&f,.font_count=1,.tab_origin=100,.tab_interval=512};
    CHECK(os64_text_layout(c,(uint8_t *)"\t",1,&o,&r)==OS64_FONT_OK && r->view.advance_x==100);
    os64_text_run_release(r);
    o.tab_origin=INT32_MAX;o.tab_interval=INT32_MAX;
    CHECK(os64_text_layout(c,(uint8_t *)"i\tW",3,&o,&r)==OS64_FONT_LIMIT && !r);
    CHECK(os64_text_layout(c,(uint8_t *)"\n",1,&o,&r)==OS64_FONT_BAD_ARGUMENT && !r);
    CHECK(os64_text_layout(c,NULL,1,&o,&r)==OS64_FONT_BAD_ARGUMENT && !r);
    CHECK(os64_text_layout(c,(uint8_t *)"x",OS64_TEXT_BYTES_MAX+1u,&o,&r)==OS64_FONT_LIMIT && !r);
    /* Tracking: after every cluster but a tab, the run's last too; a negative
     * one holds a cluster at no width, never back past its start. */
    current="letter spacing";
    o=(os64_text_layout_t){.fonts=&f,.font_count=1,.tab_interval=512,.letter_spacing=64};
    CHECK(os64_text_layout(c,(uint8_t *)"iWi",3,&o,&r)==OS64_FONT_OK && r->view.advance_x==1152);
    CHECK(r->view.carets[1].x==256 && r->view.carets[2].x==896 && r->view.carets[3].x==1152);
    CHECK(r->view.glyphs[1].x==256 && r->view.glyphs[2].x==896);
    os64_text_run_release(r);
    CHECK(os64_text_layout(c,(uint8_t *)"i\ti",3,&o,&r)==OS64_FONT_OK && r->view.advance_x==768);
    CHECK(r->view.carets[1].x==256 && r->view.carets[2].x==512);
    os64_text_run_release(r);
    o.letter_spacing=-1000;
    CHECK(os64_text_layout(c,(uint8_t *)"iWi",3,&o,&r)==OS64_FONT_OK && r->view.advance_x==0);
    CHECK(r->view.carets[1].x==0 && r->view.carets[2].x==0 && r->view.carets[3].x==0);
    os64_text_run_release(r);
    o.letter_spacing=INT32_MAX;
    CHECK(os64_text_layout(c,(uint8_t *)"iWi",3,&o,&r)==OS64_FONT_LIMIT && !r);
    CHECK(os64_text_layout(c,(uint8_t *)"i",1,&o,&r)==OS64_FONT_LIMIT && !r);
    o=(os64_text_layout_t){.fonts=&f,.font_count=1,.tab_interval=512,.encoding=OS64_TEXT_LATIN1,
                           .cell_advance=256,.letter_spacing=64};
    CHECK(os64_text_layout(c,(uint8_t *)"WW",2,&o,&r)==OS64_FONT_BAD_ARGUMENT && !r);
    current="clips, blending and atomic paint failure";
    o=(os64_text_layout_t){.fonts=&f,.font_count=1,.tab_origin=INT32_MAX,.tab_interval=INT32_MAX};
    os64_text_font_t *dups[]={f,f};o.fonts=dups;o.font_count=2;
    CHECK(os64_text_layout(c,NULL,0,&o,&r)==OS64_FONT_BAD_ARGUMENT && !r);
    os64_text_font_release(f);CHECK(os64_text_destroy(c)==OS64_FONT_OK && live==0);
}
static void unicode_profile(void)
{
    current="complete W1 composition table";
    /* Independently selected expected rows generated from pinned source by the
     * Python runner; the test encodes the original source and checks decoding. */
    #include "text_composition_tests.h"
    const uint8_t invalid[]={0xc0,0x80,0xed,0xa0,0x80,0xf4,0x90,0x80,0x80};
    for(size_t n=0;n<sizeof(invalid);n++) {
        text_cluster d=text_decode(invalid,sizeof(invalid),n,0,false);
        CHECK(d.end==n+1 && d.scalar==TEXT_MARKER);
    }
    const uint8_t nonletter[]={0xc3,0x97,0xcc,0x81};
    text_cluster d=text_decode(nonletter,4,0,0,false);CHECK(d.end==2 && !d.extra_marker);
    d=text_decode(nonletter,4,2,0,false);CHECK(d.end==4 && d.scalar==TEXT_MARKER);
    uint8_t *long_marks=malloc(OS64_TEXT_BYTES_MAX);CHECK(long_marks!=NULL);
    long_marks[0]='q';for(size_t n=1;n+1<OS64_TEXT_BYTES_MAX;n+=2){long_marks[n]=0xcc;long_marks[n+1]=0x81;}
    d=text_decode(long_marks,OS64_TEXT_BYTES_MAX-1,0,0,false);
    CHECK(d.end==OS64_TEXT_BYTES_MAX-1 && d.scalar=='q' && d.extra_marker);free(long_marks);
}
static void bitmap(void)
{
    current="bitmap and scalable cell graphics";c=create(0,0);os64_text_font_t *f=NULL;
    CHECK(os64_text_font_bitmap(c,&f)==OS64_FONT_OK);
    os64_text_run_t *r=layout(c,f,(uint8_t *)"iW",2,OS64_TEXT_LATIN1,0);
    CHECK(r->view.advance_x==1024);os64_text_run_release(r);
    for(unsigned charset=0;charset<2;charset++) for(unsigned byte=0;byte<256;byte++) {
        if(byte==10)continue;
        uint32_t old_pixels[128],new_pixels[128];
        for(size_t n=0;n<128;n++)old_pixels[n]=new_pixels[n]=0xff223344;
        os64_gui_surface_t old_surface={old_pixels,8,16,8},new_surface={new_pixels,8,16,8};
        uint8_t b=(uint8_t)byte;
        os64_draw_text_charset(&old_surface,0,0,(char *)&b,1,0xffddeeff,0xff223344,
            charset?OS64_CHARSET_CP437:OS64_CHARSET_LATIN1);
        r=layout(c,f,&b,1,charset?OS64_TEXT_CP437:OS64_TEXT_LATIN1,512);
        CHECK(os64_text_draw(r,&new_surface,(os64_gui_rect_t){0,0,8,16},0,12,0xffddeeff)==OS64_FONT_OK);
        /* Missing box characters gain procedural coverage by the F2 contract;
         * the old API remains the oracle for the compatibility glyphs. */
        uint32_t cp=charset?os64_cp437_codepoint(b):b;
        if(!(charset && cp>=0x2500 && cp<=0x259f && !text_bitmap_rows(cp)))
            CHECK(memcmp(old_pixels,new_pixels,sizeof(old_pixels))==0);
        os64_text_run_release(r);
    }

    os64_text_font_release(f);f=open_font(c,'P');
    const uint8_t lines[]={0xc4,0xb3,0xdb,0xdc,0xb0};
    r=layout(c,f,lines,sizeof(lines),OS64_TEXT_CP437,20*64);
    CHECK(r->view.advance_x==100*64 && r->view.glyph_count==5);
    const os64_font_glyph_view_t *a=&r->images[0]->view,*b=&r->images[1]->view;
    CHECK(a->width==20 && a->height==16 && a->coverage[8*20]==255 && a->coverage[8*20+19]==255);
    CHECK(b->coverage[10]==255 && b->coverage[15*20+10]==255);
    CHECK(r->images[2]->view.coverage[0]==255 && r->images[2]->view.coverage[319]==255);
    CHECK(r->images[3]->view.coverage[0]==0 && r->images[3]->view.coverage[319]==255);
    os64_text_run_release(r);os64_text_font_release(f);CHECK(os64_text_destroy(c)==OS64_FONT_OK && live==0);
    /* The outer and inner rails each turn through the top-left double corner. */
    CHECK(text_box_pixel(0x2554,8,12,24,32)==255);
    CHECK(text_box_pixel(0x2554,14,18,24,32)==255);
    CHECK(text_box_pixel(0x2554,12,16,24,32)==0);
    CHECK(text_box_pixel(0x2554,8,11,24,32)==0);
    CHECK(text_box_pixel(0x250c,11,15,24,32)==255);
    CHECK(text_box_pixel(0x250c,11,14,24,32)==0);
    CHECK(text_box_pixel(0x250c,10,15,24,32)==0);
    /* Vertical double rules must survive cells narrower than their rail gap. */
    for(uint32_t width=1;width<=8;width++) {
        size_t upper=0,lower=0;
        for(uint32_t x=0;x<width;x++) {
            upper+=text_box_pixel(0x2551,x,0,width,16)!=0;
            lower+=text_box_pixel(0x2551,x,15,width,16)!=0;
        }
        CHECK(upper>0 && upper==lower);
    }
    for(uint32_t cp=0x2500;cp<=0x259f;cp++) {
        size_t ink=0;for(uint32_t y=0;y<32;y++)for(uint32_t x=0;x<24;x++)ink+=text_box_pixel(cp,x,y,24,32)!=0;
        CHECK(ink>0 && ink<=24*32);
    }
}

#ifdef TEXT_REAL
typedef struct {size_t count,stop;bool open;double last_x;} OutlineProbe;
static os64_font_status_t outline_probe(void *opaque,const os64_geometry_command_t *cmd)
{
    OutlineProbe *p=opaque;
    if(p->stop&&p->count==p->stop)return OS64_FONT_NO_MEMORY;
    ++p->count;
    if(cmd->verb==OS64_GEOMETRY_MOVE){CHECK(!p->open);p->open=true;p->last_x=cmd->p[0].x;}
    else {CHECK(p->open);if(cmd->verb==OS64_GEOMETRY_CLOSE)p->open=false;}
    return OS64_FONT_OK;
}
#endif
typedef struct {os64_geometry_command_t cmd[4096];size_t count;} OutlineRecord;
static os64_font_status_t outline_record(void *opaque,const os64_geometry_command_t *cmd)
{
    OutlineRecord *r=opaque;
    if(r->count==sizeof(r->cmd)/sizeof(r->cmd[0]))return OS64_FONT_NO_MEMORY;
    r->cmd[r->count++]=*cmd;return OS64_FONT_OK;
}
/* Each glyph's own contours, moved to the glyph's place, are the run's
 * contours command for command, and the glyphs' bounds so moved unite to
 * the run's. */
static void glyph_outlines_match_run(const os64_text_run_t *run)
{
    static OutlineRecord whole,one;
    whole.count=0;os64_geometry_bounds_t run_bounds,united={.empty=true};
    CHECK(os64_text_run_outline(run,4096,outline_record,&whole,&run_bounds)==OS64_FONT_OK);
    size_t at=0;
    for(size_t i=0;i<run->view.glyph_count;++i) {
        one.count=0;os64_geometry_bounds_t b;
        CHECK(os64_text_glyph_outline(run,i,4096,outline_record,&one,&b)==OS64_FONT_OK);
        double dx=run->view.glyphs[i].x/64.0,dy=run->view.glyphs[i].y/64.0;
        for(size_t k=0;k<one.count;++k,++at) {
            CHECK(at<whole.count&&whole.cmd[at].verb==one.cmd[k].verb);
            unsigned n=one.cmd[k].verb==OS64_GEOMETRY_CLOSE?0:one.cmd[k].verb==OS64_GEOMETRY_CUBIC?3:one.cmd[k].verb==OS64_GEOMETRY_QUADRATIC?2:1;
            for(unsigned p=0;p<n;++p)CHECK(whole.cmd[at].p[p].x==one.cmd[k].p[p].x+dx&&whole.cmd[at].p[p].y==one.cmd[k].p[p].y+dy);
        }
        if(!b.empty) {
            b.x_min+=dx;b.x_max+=dx;b.y_min+=dy;b.y_max+=dy;
            if(united.empty)united=b;
            else {
                if(b.x_min<united.x_min)united.x_min=b.x_min;
                if(b.y_min<united.y_min)united.y_min=b.y_min;
                if(b.x_max>united.x_max)united.x_max=b.x_max;
                if(b.y_max>united.y_max)united.y_max=b.y_max;
            }
        }
        if(one.count) {
            CHECK(os64_text_glyph_outline(run,i,one.count-1,NULL,NULL,&b)==OS64_FONT_LIMIT&&b.empty);
            CHECK(os64_text_glyph_outline(run,i,one.count,NULL,NULL,&b)==OS64_FONT_OK);
        }
    }
    CHECK(at==whole.count&&united.empty==run_bounds.empty);
    CHECK(united.x_min==run_bounds.x_min&&united.y_min==run_bounds.y_min&&united.x_max==run_bounds.x_max&&united.y_max==run_bounds.y_max);
    os64_geometry_bounds_t b={.empty=false};
    CHECK(os64_text_glyph_outline(run,run->view.glyph_count,4096,NULL,NULL,&b)==OS64_FONT_BAD_ARGUMENT&&b.empty);
    CHECK(os64_text_glyph_outline(NULL,0,4096,NULL,NULL,&b)==OS64_FONT_BAD_ARGUMENT&&b.empty);
    CHECK(os64_text_glyph_outline(run,0,4096,NULL,NULL,NULL)==OS64_FONT_BAD_ARGUMENT);
}
#include "test_text_ligatures.inc"
#include "test_text_variations.inc"
#ifdef TEXT_REAL
#include "font_unwrap.h"
void *os64_malloc(size_t size) {return malloc(size);}
void os64_free(void *memory) {free(memory);}

/* Replay the backend's known table-version and axis-count cases on
 * the decoded switch fixture. The text API must still select the heavier
 * glyph when optional metrics fall back, and reopen the original after
 * a rejected base. */
static void real_switch_recovery(uint8_t *sfnt,size_t n,const os64_font_face_options_t *fo)
{
    static const struct {
        const char *tag;
        unsigned field, value;
        os64_font_status_t expected;
    } cases[]={
        {"avar",6,1,OS64_FONT_MALFORMED},
        {"gvar",4,3,OS64_FONT_MALFORMED},
        {"HVAR",0,2,OS64_FONT_OK},
        {"MVAR",0,2,OS64_FONT_OK}
    };
    CHECK(n>=12);
    unsigned count=sfnt[4]*256u+sfnt[5];
    CHECK(count<=(n-12)/16);
    for(size_t i=0;i<sizeof(cases)/sizeof(*cases);i++) {
        const uint8_t *entry=sfnt+12;
        unsigned j=0;
        while(j<count && memcmp(entry,cases[i].tag,4)) {j++;entry+=16;}
        CHECK(j<count);
        size_t at=0,len=0;
        for(unsigned k=0;k<4;k++) {
            at=at*256+entry[8+k];
            len=len*256+entry[12+k];
        }
        CHECK(at<=n && len<=n-at && cases[i].field+2<=len);
        uint8_t *field=sfnt+at+cases[i].field, saved[2];
        memcpy(saved,field,2);
        lig_word(field,cases[i].value);
        os64_text_font_t *base=NULL;
        os64_font_status_t st=os64_text_font_open_base(c,sfnt,n,fo,&base);
        memcpy(field,saved,2);
        CHECK(st==cases[i].expected);
        if(st!=OS64_FONT_OK) {
            CHECK(!base);
            CHECK(!os64_text_font_open_base(c,sfnt,n,fo,&base));
        }
        axis_shape(base,"A",7,1);
        os64_font_setting_t settings[]={{0x4c494654,65536},{0x77676874,900*65536}};
        os64_text_font_t *heavy=NULL;
        CHECK(!os64_text_font_open_instance(base,fo,NULL,0,settings,2,&heavy));
        os64_text_font_release(base);
        os64_text_run_t *run=shaped(heavy,"A",7);
        os64_text_font_release(heavy);
        CHECK(run->view.glyph_count==1 && run->view.glyphs[0].glyph_index==3);
        glyph_outlines_match_run(run);
        os64_text_run_release(run);
    }
}

static void real_feature_switch(const char *dir)
{
    current="two-axis substitution in SFNT, WOFF and WOFF2";
    const char *files[]={"switch.ttf","switch.woff","switch.woff2"};
    os64_text_options_t options={.memory={NULL,alloc,release},.backend=os64_freetype_backend_v1()};
    CHECK(!os64_text_create(&options,&c));
    os64_font_face_options_t fo={100,OS64_FONT_HINT_NONE};
    for (unsigned i=0;i<3;i++) {
        char path[1024];snprintf(path,sizeof(path),"%s/%s",dir,files[i]);
        FILE *file=fopen(path,"rb");CHECK(file && !fseek(file,0,SEEK_END));
        long length=ftell(file);CHECK(length>0);rewind(file);
        uint8_t *bytes=malloc(length);CHECK(bytes && fread(bytes,1,length,file)==(size_t)length);fclose(file);
        size_t n=length;
        uint8_t *sfnt=bytes;
        if (i==1) CHECK(!yonder_font_unwrap_woff(bytes,length,&sfnt,&n));
        if (i==2) {
            CHECK(!options.backend->unwrap_woff2(c->engine,bytes,length,&sfnt,&n));
            real_switch_recovery(sfnt,n,&fo);
        }
        os64_text_font_t *base=NULL;
        CHECK(!os64_text_font_open_base(c,sfnt,n,&fo,&base));
        if (i==2) text_free(c,sfnt);
        if (i==1) os64_free(sfnt);
        free(bytes);
        axis_shape(base,"A",7,1);
        const int cases[][3]={{650,32765,1},{649,65536,1},{650,32768,3},{900,65536,3}};
        for (unsigned j=0;j<4;j++) {
            os64_font_setting_t settings[]={{0x4c494654,cases[j][1]},{0x77676874,cases[j][0]*65536}};
            os64_text_font_t *f=NULL;
            CHECK(!os64_text_font_open_instance(base,&fo,NULL,0,settings,2,&f));
            axis_shape(f,"A",3,1);
            os64_text_run_t *r=shaped(f,"A",4);
            CHECK(r->view.glyph_count==1 && r->view.glyphs[0].glyph_index==(unsigned)cases[j][2]);
            glyph_outlines_match_run(r);
            os64_text_run_release(r);os64_text_font_release(f);
        }
        os64_text_font_release(base);
    }
    CHECK(!os64_text_destroy(c) && !live);
}

static void real_instances(const char *dir)
{
    current="retained variable instances";
    char path[1024];snprintf(path,sizeof(path),"%s/axes.ttf",dir);
    FILE *file=fopen(path,"rb");CHECK(file && !fseek(file,0,SEEK_END));
    long length=ftell(file);CHECK(length>0);rewind(file);
    uint8_t *bytes=malloc(length);CHECK(bytes && fread(bytes,1,length,file)==(size_t)length);fclose(file);
    os64_text_options_t options={.memory={NULL,alloc,release},.backend=os64_freetype_backend_v1(),.cache_cap=1};
    CHECK(!os64_text_create(&options,&c));
    os64_text_font_t *base=NULL,*heavy=NULL,*small=NULL,*reset=NULL;
    os64_font_face_options_t fo={100,OS64_FONT_HINT_NORMAL};
    CHECK(os64_text_font_open(c,bytes,length,&fo,&base)==OS64_FONT_UNSUPPORTED && !base);
    CHECK(!os64_text_font_open_base(c,bytes,length,&fo,&base));free(bytes);
    os64_font_setting_t setting={0x77676874,900*65536};
    os64_text_range_t range={'A','A'};
    size_t start=allocations;
    CHECK(!os64_text_font_open_instance(base,&fo,&range,1,&setting,1,&heavy));
    /* The last allocation copies the resolved axes onto the text handle. */
    size_t cost=allocations-start, held=live;
    deny=allocations+cost;
    CHECK(os64_text_font_open_instance(base,&fo,&range,1,&setting,1,&reset)==OS64_FONT_NO_MEMORY &&
          !reset && live==held);
    deny=0;
    CHECK(base->file==heavy->file && base->identity!=heavy->identity && heavy->range_count==1);
    setting.value=0;
    os64_text_run_t *a=layout(c,base,(const uint8_t *)"A",1,0,0);
    os64_text_run_t *b=layout(c,heavy,(const uint8_t *)"A",1,0,0);
    CHECK(a->images[0]!=b->images[0] && a->view.advance_x==60*64 && b->view.advance_x==85*64);
    CHECK(!os64_text_font_open_instance(heavy,&fo,NULL,0,NULL,0,&reset));
    os64_font_instance_t instance;
    CHECK(!os64_text_font_instance(reset,&instance) && instance.count==2 &&
          instance.axes[0].value==400*65536);
    fo.pixel_height=50;
    CHECK(!os64_text_font_open_like(heavy,&fo,NULL,0,&small));
    CHECK(!os64_text_font_instance(small,&instance) && instance.axes[0].value==900*65536);
    os64_text_font_release(reset);os64_text_font_release(small);
    os64_text_font_release(heavy);os64_text_font_release(base);
    CHECK(os64_text_destroy(c)==OS64_FONT_BUSY);
    CHECK(!os64_text_glyph_instance(b,0,&instance) && instance.axes[0].value==900*65536);
    CHECK(!os64_text_glyph_instance(a,0,&instance) && instance.axes[0].value==400*65536);
    CHECK(os64_text_glyph_instance(a,1,&instance)==OS64_FONT_BAD_ARGUMENT && !instance.count);
    glyph_outlines_match_run(a);glyph_outlines_match_run(b);
    os64_text_run_release(a);os64_text_run_release(b);
    CHECK(!os64_text_destroy(c) && !live);
}

static void real_fonts(const char *dir)
{
    current="real FreeType integration";
    const char *names[]={"DejaVuSans.ttf","DejaVuSansMono.ttf","SourceSans3-Regular.otf","SourceCodePro-Regular.otf"};
    for(size_t n=0;n<4;n++) {
        char path[1024];snprintf(path,sizeof(path),"%s/%s",dir,names[n]);
        FILE *file=fopen(path,"rb");CHECK(file!=NULL);CHECK(fseek(file,0,SEEK_END)==0);
        long length=ftell(file);CHECK(length>0);rewind(file);
        uint8_t *source=malloc((size_t)length);CHECK(source!=NULL);
        CHECK(fread(source,1,(size_t)length,file)==(size_t)length);fclose(file);
        os64_text_options_t options={.memory={NULL,alloc,release},.backend=os64_freetype_backend_v1(),.cache_cap=1024};
        CHECK(os64_text_create(&options,&c)==OS64_FONT_OK);
        os64_font_face_options_t fo={32,OS64_FONT_HINT_NORMAL};os64_text_font_t *f=NULL;
        CHECK(os64_text_font_open(c,source,(size_t)length,&fo,&f)==OS64_FONT_OK);free(source);
        const uint8_t composed[]={0xc3,0xa9},decomposed[]={'e',0xcc,0x81};
        os64_text_run_t *a=layout(c,f,composed,sizeof(composed),0,0),*b=layout(c,f,decomposed,sizeof(decomposed),0,0);
        CHECK(a->view.glyph_count==1 && b->view.glyph_count==1 && a->view.advance_x==b->view.advance_x);
        CHECK(a->images[0]==b->images[0] && b->view.carets[1].byte_offset==3);
        uint32_t p[128*64],q[128*64];memset(p,0,sizeof(p));memset(q,0,sizeof(q));
        os64_gui_surface_t ps={p,128,64,128},qs={q,128,64,128};
        CHECK(os64_text_draw(a,&ps,(os64_gui_rect_t){0,0,128,64},4,40,0xffffff)==OS64_FONT_OK);
        CHECK(os64_text_draw(b,&qs,(os64_gui_rect_t){0,0,128,64},4,40,0xffffff)==OS64_FONT_OK);
        CHECK(memcmp(p,q,sizeof(p))==0);
        size_t ink=0;for(size_t j=0;j<128*64;j++)ink+=p[j]!=0;CHECK(ink>0);
        os64_text_run_release(a);os64_text_run_release(b);
        if (n==0) {
            // DejaVu Sans, Western default language. HarfBuzz chooses
            // glyph 5044 for ffi, and the original IDs 73 73 76 without liga.
            a=shaped(f,"ffi",OS64_TEXT_RLIG);
            CHECK(a->view.glyph_count==3 && a->view.glyphs[0].glyph_index==73 &&
                  a->view.glyphs[1].glyph_index==73 && a->view.glyphs[2].glyph_index==76);
            os64_text_run_release(a);
            a=shaped(f,"éffi",OS64_TEXT_LIGA|OS64_TEXT_RLIG);
            CHECK(a->view.glyph_count==2 && a->view.glyphs[1].glyph_index==5044);
            CHECK(a->view.glyphs[1].byte_begin==2 && a->view.glyphs[1].byte_end==5);
            CHECK(a->view.caret_count==3 && a->view.carets[2].byte_offset==5);
            CHECK(a->images[1]->view.width && a->images[1]->view.height);
            glyph_outlines_match_run(a);
            os64_text_font_t *other=NULL;
            os64_font_face_options_t small={16,OS64_FONT_HINT_NORMAL};
            CHECK(!os64_text_font_open_like(f,&small,NULL,0,&other));
            struct text_ligatures *plan=f->file->plans[2];
            b=shaped(other,"ffi",OS64_TEXT_LIGA|OS64_TEXT_RLIG);
            CHECK(plan && other->file->plans[2]==plan && b->view.glyph_count==1);
            CHECK(b->images[0]!=a->images[1] && b->view.glyphs[0].glyph_index==5044);
            os64_text_font_release(other);
            os64_font_face_info_t actual;
            CHECK(!os64_text_glyph_font_info(b,0,&actual) && !strcmp(actual.family,"DejaVu Sans"));
            CHECK(os64_text_glyph_font_info(b,1,&actual)==OS64_FONT_BAD_ARGUMENT && !actual.family[0]);
            CHECK(os64_text_glyph_font_info(b,0,NULL)==OS64_FONT_BAD_ARGUMENT);
            glyph_outlines_match_run(b);
            os64_text_run_release(a);os64_text_run_release(b);
        }
        a=layout(c,f,(uint8_t *)"AV",2,0,0);
        CHECK(a->view.caret_count==3 && a->view.carets[1].x==a->view.glyphs[1].x);
        printf("real %s: AV advance %d/64, V origin %d/64, ink pixels %zu\n",names[n],a->view.advance_x,a->view.glyphs[1].x,ink);
        CHECK(os64_text_run_retain(a)==OS64_FONT_OK);
        os64_text_run_release(a); // The second owner keeps the real face and glyphs alive.
        os64_text_font_release(f);CHECK(os64_text_destroy(c)==OS64_FONT_BUSY);
        os64_geometry_bounds_t bounds,measured;OutlineProbe probe={0};
        CHECK(os64_text_run_outline(a,4096,outline_probe,&probe,&bounds)==OS64_FONT_OK);
        CHECK(!probe.open&&probe.count>10&&!bounds.empty&&bounds.x_max>20&&bounds.y_min<0);
        CHECK(os64_text_run_outline(a,4096,NULL,NULL,&measured)==OS64_FONT_OK);
        CHECK(bounds.x_min==measured.x_min&&bounds.y_min==measured.y_min&&bounds.x_max==measured.x_max&&bounds.y_max==measured.y_max);
        CHECK(os64_text_run_outline(a,probe.count-1,NULL,NULL,&measured)==OS64_FONT_LIMIT&&measured.empty);
        size_t commands=probe.count;
        for(size_t cut=1;cut<commands;++cut) {
            probe=(OutlineProbe){.stop=cut};
            CHECK(os64_text_run_outline(a,4096,outline_probe,&probe,&measured)==OS64_FONT_NO_MEMORY&&measured.empty);
        }
        CHECK(os64_text_run_outline(a,commands,NULL,NULL,&measured)==OS64_FONT_OK);
        glyph_outlines_match_run(a);
        probe=(OutlineProbe){.stop=1};
        CHECK(os64_text_glyph_outline(a,1,4096,outline_probe,&probe,&measured)==OS64_FONT_NO_MEMORY&&measured.empty);

        CHECK(os64_text_draw(a,&ps,(os64_gui_rect_t){0,0,128,64},4,40,0xffffff)==OS64_FONT_OK);
        os64_text_run_release(a);CHECK(os64_text_destroy(c)==OS64_FONT_OK && live==0);
    }
}
#endif
static os64_text_font_t *open_ranged(os64_text_context_t *ctx,uint8_t name,
    const os64_text_range_t *ranges,size_t count)
{
    os64_text_font_t *f=NULL;os64_font_face_options_t o={16,OS64_FONT_HINT_NORMAL};
    CHECK(os64_text_font_open_ranged(ctx,&name,1,&o,ranges,count,&f)==OS64_FONT_OK);return f;
}
/* A font opened with ranges answers only inside them; a layout passes any
 * other scalar on to the next font, and past the last to the marker. */
static void ranges(void)
{
    current="a font's unicode-range";c=create(0,0);
    const os64_text_range_t some[]={{'V','W'},{'A','A'},{'W','W'},{'B','C'}};
    os64_text_font_t *a=open_ranged(c,'P',some,4),*b=open_font(c,'M');
    CHECK(a->range_count==2 && a->ranges[0].first=='A' && a->ranges[0].last=='C' &&
          a->ranges[1].first=='V' && a->ranges[1].last=='W');
    os64_text_font_t *both[]={a,b};
    os64_text_layout_t o={.fonts=both,.font_count=2,.tab_interval=512};
    os64_text_run_t *r=NULL;
    CHECK(os64_text_layout(c,(const uint8_t *)"AiWe",4,&o,&r)==OS64_FONT_OK);
    CHECK(r->view.glyph_count==4 && r->view.glyphs[0].font_identity==a->identity &&
          r->view.glyphs[1].font_identity==b->identity && r->view.glyphs[2].font_identity==a->identity &&
          r->view.glyphs[3].font_identity==b->identity);
    os64_text_run_release(r);
    o=(os64_text_layout_t){.fonts=&a,.font_count=1,.tab_interval=512};
    CHECK(os64_text_layout(c,(const uint8_t *)"Ai",2,&o,&r)==OS64_FONT_OK);
    CHECK(r->view.glyphs[0].font_identity==a->identity && r->view.glyphs[1].font_identity==0);
    os64_text_run_release(r);
    /* Every scalar at the ends of the range, and the one past each. */
    const os64_text_range_t edge[]={{0x10FFFF,0x10FFFF},{0,0}};
    os64_text_font_t *e=open_ranged(c,'P',edge,2);
    CHECK(e->range_count==2 && e->ranges[0].first==0 && e->ranges[1].last==0x10FFFF);
    os64_text_font_release(e);
    /* A grid's box-drawing stand-in is the primary's only for a scalar
     * the primary answers for. */
    const os64_text_range_t ascii[]={{0x20,0x7e}};
    os64_text_font_t *t=open_ranged(c,'T',ascii,1),*u=open_font(c,'T');
    const uint8_t box[]={0xc4};
    o=(os64_text_layout_t){.fonts=&t,.font_count=1,.encoding=OS64_TEXT_CP437,.tab_interval=512,.cell_advance=512};
    CHECK(os64_text_layout(c,box,1,&o,&r)==OS64_FONT_OK && r->view.glyphs[0].font_identity==0);
    os64_text_run_release(r);
    o.fonts=&u;
    CHECK(os64_text_layout(c,box,1,&o,&r)==OS64_FONT_OK && r->view.glyphs[0].font_identity==u->identity);
    os64_text_run_release(r);
    os64_text_font_release(t);os64_text_font_release(u);
    current="another face of the same file";
    {
        size_t files=0;for (text_file *x=c->files;x;x=x->next) files++;
        os64_font_face_options_t big={24,OS64_FONT_HINT_NORMAL};
        const os64_text_range_t only_w[]={{'W','W'}};
        os64_text_font_t *like=NULL;
        CHECK(os64_text_font_open_like(b,&big,only_w,1,&like)==OS64_FONT_OK);
        size_t after=0;for (text_file *x=c->files;x;x=x->next) after++;
        CHECK(after==files && like->file==b->file && like->identity!=b->identity &&
              like->options.pixel_height==24 && like->range_count==1);
        os64_font_face_info_t info;
        CHECK(os64_text_font_info(like,&info)==OS64_FONT_OK && info.line_height==like->info.line_height &&
              !os64_strcmp(info.family,"Contract fixture"));
        CHECK(os64_text_font_info(NULL,&info)==OS64_FONT_BAD_ARGUMENT && info.line_height==0);
        os64_text_font_t *pair[]={like,b};
        o=(os64_text_layout_t){.fonts=pair,.font_count=2,.tab_interval=512};
        CHECK(os64_text_layout(c,(const uint8_t *)"Wi",2,&o,&r)==OS64_FONT_OK);
        CHECK(r->view.glyphs[0].font_identity==like->identity && r->view.glyphs[1].font_identity==b->identity);
        os64_text_run_release(r);
        os64_text_font_t *bm=NULL,*none=(void *)1;
        CHECK(os64_text_font_bitmap(c,&bm)==OS64_FONT_OK);
        CHECK(os64_text_font_open_like(bm,&big,NULL,0,&none)==OS64_FONT_BAD_ARGUMENT && !none);
        none=(void *)1;
        CHECK(os64_text_font_open_like(NULL,&big,NULL,0,&none)==OS64_FONT_BAD_ARGUMENT && !none);
        os64_text_font_release(bm);
        os64_text_font_release(like);
        /* The file outlives the font it was first opened for. */
        os64_text_font_t *base=open_font(c,'L'),*kept=NULL;
        CHECK(os64_text_font_open_like(base,&big,NULL,0,&kept)==OS64_FONT_OK && kept->file==base->file);
        os64_text_font_release(base);
        o=(os64_text_layout_t){.fonts=&kept,.font_count=1,.tab_interval=512};
        CHECK(os64_text_layout(c,(const uint8_t *)"i",1,&o,&r)==OS64_FONT_OK &&
              r->view.glyphs[0].font_identity==kept->identity);
        os64_text_run_release(r);os64_text_font_release(kept);
    }
    current="a font's unicode-range written wrong";
    os64_font_face_options_t fo={16,OS64_FONT_HINT_NORMAL};os64_text_font_t *f=(void *)1;
    uint8_t name='P';
    const os64_text_range_t backwards[]={{'B','A'}},past[]={{0x10FFFF,0x110000}};
    CHECK(os64_text_font_open_ranged(c,&name,1,&fo,backwards,1,&f)==OS64_FONT_BAD_ARGUMENT && !f);
    CHECK(os64_text_font_open_ranged(c,&name,1,&fo,past,1,&f)==OS64_FONT_BAD_ARGUMENT && !f);
    CHECK(os64_text_font_open_ranged(c,&name,1,&fo,NULL,1,&f)==OS64_FONT_BAD_ARGUMENT && !f);
    static os64_text_range_t many[OS64_TEXT_RANGES_MAX+1];
    for (size_t i=0;i<=OS64_TEXT_RANGES_MAX;i++) many[i]=(os64_text_range_t){(uint32_t)i*2,(uint32_t)i*2};
    CHECK(os64_text_font_open_ranged(c,&name,1,&fo,many,OS64_TEXT_RANGES_MAX+1,&f)==OS64_FONT_LIMIT && !f);
    many[0]=(os64_text_range_t){'B','A'};
    CHECK(os64_text_font_open_ranged(c,&name,1,&fo,many,OS64_TEXT_RANGES_MAX+1,&f)==OS64_FONT_LIMIT && !f);
    many[0]=(os64_text_range_t){0,0};
    CHECK(os64_text_font_open_ranged(c,&name,1,&fo,many,OS64_TEXT_RANGES_MAX,&f)==OS64_FONT_OK &&
          f->range_count==OS64_TEXT_RANGES_MAX);
    os64_text_font_release(f);os64_text_font_release(a);os64_text_font_release(b);
    CHECK(os64_text_destroy(c)==OS64_FONT_OK && live==0);
    current="a ranged open with each allocation refused";
    for (size_t point=1;point<6;point++) {
        c=create(0,0);size_t baseline=allocations;deny=baseline+point;f=(void *)1;
        os64_font_status_t status=os64_text_font_open_ranged(c,&name,1,&fo,some,4,&f);
        deny=0;
        CHECK((status==OS64_FONT_OK && f->range_count==2) || (status==OS64_FONT_NO_MEMORY && !f));
        os64_text_font_release(status==OS64_FONT_OK ? f : NULL);
        CHECK(os64_text_destroy(c)==OS64_FONT_OK && live==0);
    }
}
static void outline_compatibility(void)
{
    current="old backend table and bitmap outline fallback";
    size_t prefix=offsetof(os64_font_backend_t,glyph_release)+sizeof(((os64_font_backend_t *)0)->glyph_release);
    os64_font_backend_t *old=malloc(prefix);CHECK(old!=NULL);memcpy(old,os64_fake_font_backend(),prefix);
    memcpy((char *)old+offsetof(os64_font_backend_t,struct_size),&prefix,sizeof(prefix));
    os64_text_options_t options={.memory={NULL,alloc,release},.backend=old};
    CHECK(os64_text_create(&options,&c)==OS64_FONT_OK);
    os64_text_font_t *font=NULL;CHECK(os64_text_font_bitmap(c,&font)==OS64_FONT_OK);
    os64_text_run_t *run=layout(c,font,(const uint8_t *)"Ag",2,0,0);
    os64_geometry_bounds_t bounds;
    CHECK(os64_text_run_outline(run,4096,NULL,NULL,&bounds)==OS64_FONT_OK&&!bounds.empty&&bounds.x_max>8);
    CHECK(os64_text_run_outline(run,1,NULL,NULL,&bounds)==OS64_FONT_LIMIT&&bounds.empty);
    glyph_outlines_match_run(run);
    os64_text_run_release(run);os64_text_font_release(font);
    os64_font_face_options_t fo={16,OS64_FONT_HINT_NORMAL};
    os64_font_setting_t setting={0x77676874,400*65536};
    os64_text_font_t *instance=NULL;
    CHECK(!os64_text_font_open_base(c,(const uint8_t *)"P",1,&fo,&font));
    CHECK(os64_text_font_open_instance(font,&fo,NULL,0,&setting,1,&instance)==OS64_FONT_UNSUPPORTED && !instance);
    run=layout(c,font,(const uint8_t *)"A",1,0,0);
    CHECK(os64_text_run_outline(run,4096,NULL,NULL,&bounds)==OS64_FONT_UNSUPPORTED&&bounds.empty);
    CHECK(os64_text_glyph_outline(run,0,4096,NULL,NULL,&bounds)==OS64_FONT_UNSUPPORTED&&bounds.empty);
    os64_text_run_release(run);os64_text_font_release(font);
    CHECK(os64_text_destroy(c)==OS64_FONT_OK&&live==0);
    size_t short_size=prefix-1;memcpy((char *)old+offsetof(os64_font_backend_t,struct_size),&short_size,sizeof(short_size));CHECK(os64_text_create(&options,&c)==OS64_FONT_BAD_ARGUMENT);free(old);
}
int main(int argc,char **argv)
{
    (void)argc;(void)argv;
    c=create(0,0);frozen_vectors();CHECK(os64_text_destroy(c)==OS64_FONT_OK);CHECK(live==0);
    ligature_cases();axis_cases();axis_limits();lifetimes();shared_runs();warm_run_allocations();failures();backend_limits();geometry();unicode_profile();bitmap();ranges();outline_compatibility();
#ifdef TEXT_REAL
    CHECK(argc==2);real_instances(argv[1]);real_feature_switch(argv[1]);real_fonts(argv[1]);
#endif
    printf("PASS: %zu checks, F2 vectors, ownership, failure, drawing, profile and ranges\n",checks);return 0;
}
