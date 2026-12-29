/* Static SFNT, Western default language, GSUB ligature substitution.
 * A rule borrows its validated trailing glyph IDs from the owning file.
 * All offsets below are relative to the table which contains the field,
 * except extension offsets, which start at their extension subtable. */
typedef struct {
    const uint8_t *tail;
    uint16_t first, count, replacement, priority;
} LigRule;

typedef struct text_ligatures {
    uint32_t glyphs;
    unsigned passes, end[16];
    uint64_t starters[4];
    LigRule rules[];
} LigPlan;

enum { LIG_RULES = 16384, LIG_COMPONENTS = 131072, LIG_DEPTH = 64 };
_Static_assert(3*(sizeof(LigPlan)+LIG_RULES*sizeof(LigRule)) <= 2*1024*1024,
               "bound the three cached feature masks together");

typedef struct {
    const uint8_t *data;
    size_t len;
} LigSlice;

static uint16_t lig16(const uint8_t *p)
{
    return ((uint16_t)p[0]<<8) | p[1];
}
static uint32_t lig32(const uint8_t *p)
{
    return ((uint32_t)lig16(p)<<16) | lig16(p+2);
}
static bool lig_slice(LigSlice parent, size_t offset, size_t min, LigSlice *out)
{
    if (!offset || offset>parent.len || min>parent.len-offset) return false;
    *out=(LigSlice){parent.data+offset,parent.len-offset};
    return true;
}
static bool lig_array(LigSlice s, size_t at, unsigned count, unsigned stride)
{
    return at<=s.len && count<=(s.len-at)/stride;
}

typedef struct {
    LigSlice lookups;
    unsigned glyphs, visits, subtables, components, rules, passes;
    uint16_t indices[16];
    LigPlan *plan;
} LigReader;

static os64_font_status_t lig_select(LigReader *r, LigSlice file, unsigned mask)
{
    if (file.len<12) return OS64_FONT_MISSING;
    uint32_t flavor=lig32(file.data);
    if (flavor!=0x10000 && flavor!=0x4f54544f && flavor!=0x74727565) return OS64_FONT_UNSUPPORTED;
    unsigned n=lig16(file.data+4);
    if (n>4095) return OS64_FONT_LIMIT;
    if (!lig_array(file,12,n,16)) return OS64_FONT_MALFORMED;
    LigSlice g={0};
    for (unsigned i=0;i<n;i++) {
        const uint8_t *e=file.data+12+16*i;
        if (lig32(e)!=0x47535542) continue; /* GSUB */
        unsigned len=lig32(e+12);
        if (len>1024*1024) return OS64_FONT_LIMIT;
        if (g.data || len<10 || !lig_slice(file,lig32(e+8),len,&g)) return OS64_FONT_MALFORMED;
        g.len=len;
    }
    if (!g.data) return OS64_FONT_MISSING;
    uint32_t version=lig32(g.data);
    if (version==0x10001) {
        if (g.len<14) return OS64_FONT_MALFORMED;
        if (lig32(g.data+10)) return OS64_FONT_UNSUPPORTED;
    } else if (version!=0x10000) return OS64_FONT_UNSUPPORTED;
    LigSlice scripts,features,script,lang;
    if (!lig_slice(g,lig16(g.data+4),2,&scripts) ||
        !lig_slice(g,lig16(g.data+6),2,&features) ||
        !lig_slice(g,lig16(g.data+8),2,&r->lookups)) return OS64_FONT_MALFORMED;
    unsigned ns=lig16(scripts.data),nf=lig16(features.data),nl=lig16(r->lookups.data);
    if (!lig_array(scripts,2,ns,6) || !lig_array(features,2,nf,6) ||
        !lig_array(r->lookups,2,nl,2)) return OS64_FONT_MALFORMED;
    r->visits=n+ns;
    unsigned latin=0,dflt=0;
    for (unsigned i=0;i<ns;i++) {
        const uint8_t *e=scripts.data+2+6*i;
        uint32_t tag=lig32(e);
        unsigned *slot=tag==0x6c61746e?&latin:tag==0x44464c54?&dflt:NULL; /* latn, DFLT */
        if (slot) {
            if (*slot || !lig16(e+4)) return OS64_FONT_MALFORMED;
            *slot=lig16(e+4);
        }
    }
    if (!latin && !dflt) return OS64_FONT_MISSING;
    if (!lig_slice(scripts,latin?latin:dflt,4,&script) ||
        !lig_array(script,4,lig16(script.data+2),6)) return OS64_FONT_MALFORMED;
    if (!lig16(script.data)) return OS64_FONT_MISSING;
    if (!lig_slice(script,lig16(script.data),6,&lang) || lig16(lang.data)) return OS64_FONT_MALFORMED;
    unsigned count=lig16(lang.data+4);
    if (!lig_array(lang,6,count,2)) return OS64_FONT_MALFORMED;
    r->visits+=count+1;
    if (r->visits>65536) return OS64_FONT_LIMIT;
    for (unsigned i=0;i<=count;i++) {
        unsigned idx=lig16(lang.data+(i?4+2*i:2));
        if (!i && idx==0xffff) continue;
        if (idx>=nf) return OS64_FONT_MALFORMED;
        const uint8_t *e=features.data+2+6*idx;
        uint32_t tag=lig32(e);
        unsigned bit=tag==0x6c696761?OS64_TEXT_LIGA:tag==0x726c6967?OS64_TEXT_RLIG:0;
        if (!i && !bit) return OS64_FONT_UNSUPPORTED;
        if (i && !(mask&bit)) continue;
        LigSlice feature;
        if (!lig_slice(features,lig16(e+4),4,&feature)) return OS64_FONT_MALFORMED;
        unsigned m=lig16(feature.data+2);
        if (!lig_array(feature,4,m,2)) return OS64_FONT_MALFORMED;
        r->visits+=m;
        if (r->visits>65536) return OS64_FONT_LIMIT;
        for (unsigned j=0;j<m;j++) {
            unsigned lookup=lig16(feature.data+4+2*j);
            if (lookup>=nl) return OS64_FONT_MALFORMED;
            unsigned k=0;
            while (k<r->passes && r->indices[k]<lookup) k++;
            if (k<r->passes && r->indices[k]==lookup) continue;
            if (r->passes==16) return OS64_FONT_LIMIT;
            for (unsigned a=r->passes++;a>k;a--) r->indices[a]=r->indices[a-1];
            r->indices[k]=lookup;
        }
    }
    return r->passes?OS64_FONT_OK:OS64_FONT_MISSING;
}

static os64_font_status_t lig_set(LigReader *r, LigSlice sub, unsigned set_index, unsigned first)
{
    LigSlice set;
    if (!lig_slice(sub,lig16(sub.data+6+2*set_index),2,&set)) return OS64_FONT_MALFORMED;
    unsigned n=lig16(set.data);
    if (!n || !lig_array(set,2,n,2)) return OS64_FONT_MALFORMED;
    if (n>LIG_RULES-r->rules) return OS64_FONT_LIMIT;
    for (unsigned i=0;i<n;i++) {
        LigSlice rule;
        if (!lig_slice(set,lig16(set.data+2+2*i),4,&rule)) return OS64_FONT_MALFORMED;
        unsigned out=lig16(rule.data),count=lig16(rule.data+2);
        if (!out || out>=r->glyphs || count<2 || !lig_array(rule,4,count-1,2))
            return OS64_FONT_MALFORMED;
        if (count>LIG_DEPTH || count>LIG_COMPONENTS-r->components) return OS64_FONT_LIMIT;
        for (unsigned j=1;j<count;j++) {
            unsigned id=lig16(rule.data+2+2*j);
            if (!id || id>=r->glyphs) return OS64_FONT_MALFORMED;
        }
        if (r->plan) r->plan->rules[r->rules]=(LigRule){rule.data+4,first,count,out,r->rules};
        r->rules++;
        r->components+=count;
    }
    return OS64_FONT_OK;
}
static os64_font_status_t lig_subtable(LigReader *r, LigSlice sub)
{
    if (lig16(sub.data)!=1) return OS64_FONT_UNSUPPORTED;
    unsigned sets=lig16(sub.data+4);
    LigSlice cov;
    if (!sets || !lig_array(sub,6,sets,2) || !lig_slice(sub,lig16(sub.data+2),4,&cov))
        return OS64_FONT_MALFORMED;
    unsigned fmt=lig16(cov.data),n=lig16(cov.data+2),at=0,previous=0;
    if (fmt!=1 && fmt!=2) return OS64_FONT_UNSUPPORTED;
    unsigned stride=fmt==1?2:6;
    if (!lig_array(cov,4,n,stride)) return OS64_FONT_MALFORMED;
    for (unsigned i=0;i<n;i++) {
        const uint8_t *e=cov.data+4+stride*i;
        unsigned lo=lig16(e),hi=fmt==1?lo:lig16(e+2);
        if (lo<=previous || hi<lo || hi>=r->glyphs ||
            (fmt==2 && lig16(e+4)!=at) || hi-lo>=sets-at) return OS64_FONT_MALFORMED;
        for (unsigned id=lo;id<=hi;id++) {
            os64_font_status_t st=lig_set(r,sub,at++,id);
            if (st!=OS64_FONT_OK) return st;
        }
        previous=hi;
    }
    return at==sets?OS64_FONT_OK:OS64_FONT_MALFORMED;
}
static os64_font_status_t lig_read(LigReader *r)
{
    r->rules=r->components=r->subtables=0;
    for (unsigned i=0;i<r->passes;i++) {
        LigSlice lookup;
        if (!lig_slice(r->lookups,lig16(r->lookups.data+2+2*r->indices[i]),6,&lookup))
            return OS64_FONT_MALFORMED;
        unsigned type=lig16(lookup.data),n=lig16(lookup.data+4);
        if ((type!=4 && type!=7) || lig16(lookup.data+2)) return OS64_FONT_UNSUPPORTED;
        if (!n || !lig_array(lookup,6,n,2)) return OS64_FONT_MALFORMED;
        r->subtables+=n;
        if (r->subtables>256) return OS64_FONT_LIMIT;
        for (unsigned j=0;j<n;j++) {
            LigSlice sub;
            if (!lig_slice(lookup,lig16(lookup.data+6+2*j),type==7?8:6,&sub))
                return OS64_FONT_MALFORMED;
            if (type==7) {
                if (lig16(sub.data)!=1 || lig16(sub.data+2)!=4) return OS64_FONT_UNSUPPORTED;
                if (!lig_slice(sub,lig32(sub.data+4),6,&sub)) return OS64_FONT_MALFORMED;
            }
            os64_font_status_t st=lig_subtable(r,sub);
            if (st!=OS64_FONT_OK) return st;
        }
        if (r->plan) r->plan->end[i]=r->rules;
    }
    return OS64_FONT_OK;
}

/* Lexicographic order makes each prefix a contiguous range. Searching
 * that range for the next ID avoids allocating a node per prefix. A
 * completed rule precedes its extensions, with ties in font order. */
static unsigned lig_id(const LigRule *rule, unsigned depth)
{
    if (!depth) return rule->first;
    return depth<rule->count?lig16(rule->tail+2*(depth-1)):0;
}
static bool lig_before(const LigRule *a, const LigRule *b)
{
    for (unsigned i=0;i<a->count && i<b->count;i++) {
        unsigned x=lig_id(a,i),y=lig_id(b,i);
        if (x!=y) return x<y;
    }
    return a->count==b->count?a->priority<b->priority:a->count<b->count;
}
static void lig_sift(LigRule *v, unsigned n, unsigned i)
{
    LigRule item=v[i];
    while (2*i+1<n) {
        unsigned child=2*i+1;
        if (child+1<n && lig_before(&v[child],&v[child+1])) child++;
        if (!lig_before(&item,&v[child])) break;
        v[i]=v[child];i=child;
    }
    v[i]=item;
}
static void lig_sort(LigRule *v, unsigned n)
{
    for (unsigned i=n/2;i;i--) lig_sift(v,n,i-1);
    while (n>1) {
        LigRule item=v[--n];v[n]=v[0];v[0]=item;
        lig_sift(v,n,0);
    }
}

static os64_font_status_t lig_plan(os64_text_font_t *font, unsigned mask, const LigPlan **out)
{
    text_file *file=font->file;
    *out=NULL;
    if (!file) return OS64_FONT_OK;
    unsigned slot=mask-1;
    if (file->plan_reason[slot]!=OS64_FONT_OK) return OS64_FONT_OK;
    LigPlan *p=file->plans[slot];
    if (!p) {
        LigReader reader={.glyphs=font->info.glyph_count};
        os64_font_status_t st=lig_select(&reader,(LigSlice){file->bytes,file->length},mask);
        if (st==OS64_FONT_OK) st=lig_read(&reader);
        if (st!=OS64_FONT_OK) {
            file->plan_reason[slot]=st;
            return OS64_FONT_OK;
        }
        /* Size by the validated rule count. The second walk reads the
         * same immutable bytes and fills this allocation in font order. */
        p=text_alloc(font->context,sizeof(*p)+reader.rules*sizeof(LigRule));
        if (!p) return font->context->refusal;
        *p=(LigPlan){.passes=reader.passes,.glyphs=reader.glyphs};
        reader.plan=p;
        st=lig_read(&reader);
        if (st!=OS64_FONT_OK) {text_free(font->context,p);return st;}
        for (unsigned i=0,start=0;i<p->passes;start=p->end[i++])
            lig_sort(p->rules+start,p->end[i]-start);
        /* A negative result skips lookahead, including for faces with
         * a single starter. Collisions just ask the full index. */
        for (unsigned i=0;i<reader.rules;i++) {
            unsigned id=p->rules[i].first;
            p->starters[(id>>6)&3]|=1ull<<(id&63);
        }
        file->plans[slot]=p;
    }
    if (p->glyphs==font->info.glyph_count) *out=p;
    return OS64_FONT_OK;
}

static unsigned lig_lower(const LigRule *v, unsigned lo, unsigned hi, unsigned depth, uint32_t id)
{
    while (lo<hi) {
        unsigned mid=lo+(hi-lo)/2;
        if (lig_id(&v[mid],depth)<id) lo=mid+1;
        else hi=mid;
    }
    return lo;
}

/* Scratch placements store the original cluster count in advance_x
 * until final placement. A later pass can consume an earlier match. */
static size_t lig_apply(const LigPlan *plan, os64_text_placement_t *g, size_t n)
{
    const LigRule *v=plan->rules;
    for (unsigned pass=0,first=0;pass<plan->passes;first=plan->end[pass++]) {
        size_t used=0;
        for (size_t at=0;at<n;) {
            unsigned lo=first,hi=plan->end[pass],span=0,best_span=0;
            const LigRule *best=NULL;
            for (unsigned d=0;at+d<n && lo<hi;d++) {
                span+=g[at+d].advance_x;
                uint32_t id=g[at+d].glyph_index;
                if (span>LIG_DEPTH || !id || id>UINT16_MAX) break;
                lo=lig_lower(v,lo,hi,d,id);
                if (lo==hi || lig_id(&v[lo],d)!=id) break;
                hi=lig_lower(v,lo,hi,d,id+1);
                if (v[lo].count==d+1 && (!best || v[lo].priority<best->priority)) {
                    best=v+lo;best_span=span;
                }
            }
            os64_text_placement_t item=g[at];
            if (best) {
                at+=best->count;
                item.glyph_index=best->replacement;
                item.byte_end=g[at-1].byte_end;
                item.advance_x=(int32_t)best_span;
            } else at++;
            g[used++]=item;
        }
        n=used;
    }
    return n;
}
