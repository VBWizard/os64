/* Western default language, GSUB singles and ligatures.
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

enum { LIG_RULES = 16384, LIG_SINGLES = 8192, LIG_COMPONENTS = 131072, LIG_DEPTH = 64 };
_Static_assert(sizeof(LigRule)==16 && LIG_RULES+LIG_SINGLES<=UINT16_MAX,
               "rule size and font-order priority");
_Static_assert(3*(sizeof(LigPlan)+(LIG_RULES+LIG_SINGLES)*sizeof(LigRule)) <= 2*1024*1024,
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
    unsigned glyphs, visits, subtables, components, rules, singles, passes;
    bool optional[16], optional_rclt;
    uint16_t indices[16];
    LigPlan *plan;
} LigReader;

static os64_font_status_t lig_directory(LigSlice file, LigSlice *table, unsigned *visits)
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
    } else if (version!=0x10000) return OS64_FONT_UNSUPPORTED;
    *table=g;
    *visits=n;
    return OS64_FONT_OK;
}

/* Coordinates arrive in fvar order after avar. Bias into a nonnegative
 * range before division so negative halves round toward positive infinity. */
static int lig_coordinate(int32_t blend)
{
    return (int)(((int64_t)blend+65536+2)/4)-16384;
}

static os64_font_status_t lig_variation(LigSlice g, const os64_font_instance_t *axes,
                                        uint32_t *offset)
{
    *offset=0;
    if (lig32(g.data)!=0x10001 || !lig32(g.data+10)) return OS64_FONT_OK;
    LigSlice records;
    if (!lig_slice(g,lig32(g.data+10),8,&records)) return OS64_FONT_MALFORMED;
    if (lig32(records.data)!=0x10000) return OS64_FONT_UNSUPPORTED;
    uint32_t count=lig32(records.data+4);
    if (count>256) return OS64_FONT_LIMIT;
    if (!lig_array(records,8,count,8)) return OS64_FONT_MALFORMED;
    for (unsigned i=0;i<count;i++) {
        const uint8_t *record=records.data+8+8*i;
        bool matches=true;
        if (lig32(record)) {
            LigSlice set;
            if (!lig_slice(records,lig32(record),2,&set)) return OS64_FONT_MALFORMED;
            unsigned n=lig16(set.data);
            if (n>16) return OS64_FONT_LIMIT;
            if (!lig_array(set,2,n,4)) return OS64_FONT_MALFORMED;
            for (unsigned j=0;j<n;j++) {
                LigSlice condition;
                if (!lig_slice(set,lig32(set.data+2+4*j),2,&condition)) return OS64_FONT_MALFORMED;
                if (lig16(condition.data)!=1) {matches=false;continue;}
                if (condition.len<8) return OS64_FONT_MALFORMED;
                unsigned index=lig16(condition.data+2);
                if (index>=axes->count) {matches=false;continue;}
                int value=lig_coordinate(axes->axes[index].normalized);
                int lo=(int16_t)lig16(condition.data+4), hi=(int16_t)lig16(condition.data+6);
                if (value<lo || value>hi) matches=false;
            }
        }
        if (!matches) continue;
        uint32_t at=lig32(record+4);
        if (!at) return OS64_FONT_OK;
        LigSlice sub;
        if (!lig_slice(records,at,4,&sub)) return OS64_FONT_MALFORMED;
        if (lig32(sub.data)!=0x10000) continue;
        *offset=(uint32_t)(sub.data-g.data);
        break;
    }
    return OS64_FONT_OK;
}

/* Lower bound preserves the first alternate for duplicate feature indices. */
static bool lig_feature(LigSlice features, LigSlice replacements, unsigned idx,
                        LigSlice *feature)
{
    if (replacements.data) {
        unsigned lo=0,n=lig16(replacements.data+4),hi=n;
        while (lo<hi) {
            unsigned mid=lo+(hi-lo)/2;
            if (lig16(replacements.data+6+6*mid)<idx) lo=mid+1;
            else hi=mid;
        }
        if (lo<n && lig16(replacements.data+6+6*lo)==idx)
            return lig_slice(replacements,lig32(replacements.data+8+6*lo),4,feature);
    }
    return lig_slice(features,lig16(features.data+6+6*idx),4,feature);
}

static os64_font_status_t lig_select(LigReader *r, LigSlice g, unsigned mask,
                                     uint32_t offset, bool variable)
{
    if (!variable && lig32(g.data)==0x10001 && lig32(g.data+10)) return OS64_FONT_UNSUPPORTED;
    LigSlice scripts,features,script,lang,replacements={0};
    if (!lig_slice(g,lig16(g.data+4),2,&scripts) ||
        !lig_slice(g,lig16(g.data+6),2,&features) ||
        !lig_slice(g,lig16(g.data+8),2,&r->lookups)) return OS64_FONT_MALFORMED;
    unsigned ns=lig16(scripts.data),nf=lig16(features.data),nl=lig16(r->lookups.data);
    if (!lig_array(scripts,2,ns,6) || !lig_array(features,2,nf,6) ||
        !lig_array(r->lookups,2,nl,2)) return OS64_FONT_MALFORMED;
    r->visits+=ns;
    if (offset) {
        if (!lig_slice(g,offset,6,&replacements)) return OS64_FONT_MALFORMED;
        unsigned n=lig16(replacements.data+4);
        if (n>256) return OS64_FONT_LIMIT;
        if (!lig_array(replacements,6,n,6)) return OS64_FONT_MALFORMED;
        r->visits+=n;
        for (unsigned i=0;i<n;i++) {
            const uint8_t *record=replacements.data+6+6*i;
            unsigned idx=lig16(record);
            if (idx>=nf || (i && idx<lig16(record-6))) return OS64_FONT_MALFORMED;
        }
    }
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
        unsigned bit=tag==0x6c696761?OS64_TEXT_LIGA:tag==0x726c6967?OS64_TEXT_RLIG:
                     variable && tag==0x72636c74?OS64_TEXT_RCLT:0;
        if (!i && !bit) return OS64_FONT_UNSUPPORTED;
        if (i && !(mask&bit)) continue;
        LigSlice feature;
        if (!lig_feature(features,replacements,idx,&feature)) return OS64_FONT_MALFORMED;
        unsigned m=lig16(feature.data+2);
        if (!lig_array(feature,4,m,2)) return OS64_FONT_MALFORMED;
        r->visits+=m;
        if (r->visits>65536) return OS64_FONT_LIMIT;
        for (unsigned j=0;j<m;j++) {
            unsigned lookup=lig16(feature.data+4+2*j);
            if (lookup>=nl) return OS64_FONT_MALFORMED;
            unsigned k=0;
            while (k<r->passes && r->indices[k]<lookup) k++;
            bool optional=i && bit==OS64_TEXT_RCLT;
            if (k<r->passes && r->indices[k]==lookup) {
                r->optional[k]&=optional;
                continue;
            }
            if (r->passes==16) return OS64_FONT_LIMIT;
            for (unsigned a=r->passes++;a>k;a--) {
                r->indices[a]=r->indices[a-1];
                r->optional[a]=r->optional[a-1];
            }
            r->optional[k]=optional;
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
    if (n>LIG_RULES-(r->rules-r->singles)) return OS64_FONT_LIMIT;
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
static os64_font_status_t lig_subtable(LigReader *r, LigSlice sub, unsigned type)
{
    unsigned format=lig16(sub.data);
    if (format!=1 && !(type==1 && format==2)) return OS64_FONT_UNSUPPORTED;
    unsigned field=lig16(sub.data+4);
    bool array=type==4 || format==2;
    LigSlice cov;
    if ((array && (!field || !lig_array(sub,6,field,2))) ||
        !lig_slice(sub,lig16(sub.data+2),4,&cov)) return OS64_FONT_MALFORMED;
    unsigned fmt=lig16(cov.data),n=lig16(cov.data+2),at=0,previous=0;
    if (fmt!=1 && fmt!=2) return OS64_FONT_UNSUPPORTED;
    unsigned stride=fmt==1?2:6;
    if (!lig_array(cov,4,n,stride)) return OS64_FONT_MALFORMED;
    for (unsigned i=0;i<n;i++) {
        const uint8_t *e=cov.data+4+stride*i;
        unsigned lo=lig16(e),hi=fmt==1?lo:lig16(e+2);
        if (lo<=previous || hi<lo || hi>=r->glyphs ||
            (fmt==2 && lig16(e+4)!=at) || (array && hi-lo>=field-at))
            return OS64_FONT_MALFORMED;
        for (unsigned id=lo;id<=hi;id++,at++) {
            if (type==4) {
                os64_font_status_t st=lig_set(r,sub,at,id);
                if (st!=OS64_FONT_OK) return st;
            } else {
                if (r->singles==LIG_SINGLES) return OS64_FONT_LIMIT;
                unsigned out=format==1?(uint16_t)(id+field):lig16(sub.data+6+2*at);
                if (!out || out>=r->glyphs) return OS64_FONT_MALFORMED;
                if (r->plan) r->plan->rules[r->rules]=(LigRule){NULL,id,1,out,r->rules};
                r->rules++;
                r->singles++;
            }
        }
        previous=hi;
    }
    return !array || at==field?OS64_FONT_OK:OS64_FONT_MALFORMED;
}

static os64_font_status_t lig_read(LigReader *r)
{
    r->rules=r->singles=r->components=r->subtables=0;
    for (unsigned i=0;i<r->passes;i++) {
        r->optional_rclt=r->optional[i];
        LigSlice lookup;
        if (!lig_slice(r->lookups,lig16(r->lookups.data+2+2*r->indices[i]),6,&lookup))
            return OS64_FONT_MALFORMED;
        unsigned type=lig16(lookup.data),n=lig16(lookup.data+4);
        if ((type!=1 && type!=4 && type!=7) || lig16(lookup.data+2)) return OS64_FONT_UNSUPPORTED;
        if (!n || !lig_array(lookup,6,n,2)) return OS64_FONT_MALFORMED;
        r->subtables+=n;
        if (r->subtables>256) return OS64_FONT_LIMIT;
        unsigned inner=type;
        for (unsigned j=0;j<n;j++) {
            LigSlice sub;
            if (!lig_slice(lookup,lig16(lookup.data+6+2*j),type==7?8:6,&sub))
                return OS64_FONT_MALFORMED;
            if (type==7) {
                unsigned target=lig16(sub.data+2);
                if (lig16(sub.data)!=1 || (target!=1 && target!=4)) return OS64_FONT_UNSUPPORTED;
                if (j && inner!=target) return OS64_FONT_MALFORMED;
                inner=target;
                if (!lig_slice(sub,lig32(sub.data+4),6,&sub)) return OS64_FONT_MALFORMED;
            }
            os64_font_status_t st=lig_subtable(r,sub,inner);
            if (st!=OS64_FONT_OK) return st;
        }
        if (r->plan) r->plan->end[i]=r->rules;
    }
    return r->rules?OS64_FONT_OK:OS64_FONT_MISSING;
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

/* Entries move to the front on use. Handles keep a program offset,
 * not a pointer into the cache. prepare_span finishes with the borrowed
 * plan before selecting another one. */
static void lig_room(os64_text_context_t *c, text_plan_cache *cache, size_t cost)
{
    /* Reserve space for cache metadata, allocation headers and the reader. */
    _Static_assert(sizeof(text_plan_cache)+sizeof(LigReader)+9*sizeof(max_align_t)<4096,
                   "plan overhead reservation");
    while (cache->count==8 || cache->bytes+cost>2*1024*1024-4096) {
        text_plan_entry *old=&cache->entries[--cache->count];
        cache->bytes-=old->cost;
        text_free(c,old->plan);
    }
}
static text_plan_entry *lig_front(text_plan_cache *cache, size_t i)
{
    text_plan_entry entry=cache->entries[i];
    for (;i;i--) cache->entries[i]=cache->entries[i-1];
    cache->entries[0]=entry;
    return cache->entries;
}

static void lig_note(os64_font_status_t *reason, os64_font_status_t st)
{
    if (*reason==OS64_FONT_OK) *reason=st;
}

static os64_font_status_t lig_plan(os64_text_font_t *font, unsigned mask, const LigPlan **out,
                                   os64_font_status_t *reason)
{
    text_file *file=font->file;
    *out=NULL;
    if (!file) return OS64_FONT_OK;
    text_plan_cache *cache=NULL;
    LigSlice g={0};
    unsigned visits=0;
    if (!font->instance) {
        mask&=~OS64_TEXT_RCLT;
        if (!mask) return OS64_FONT_OK;
        if (file->plan_reason[mask-1]!=OS64_FONT_OK) {
            lig_note(reason,file->plan_reason[mask-1]);
            return OS64_FONT_OK;
        }
        const LigPlan *p=file->plans[mask-1];
        if (p) {
            if (p->glyphs==font->info.glyph_count) *out=p;
            return OS64_FONT_OK;
        }
    } else {
        if (!font->selected) {
            font->selection_status=lig_directory((LigSlice){file->bytes,file->length},&g,&visits);
            if (font->selection_status==OS64_FONT_OK)
                font->selection_status=lig_variation(g,font->instance,&font->substitution);
            font->selected=true;
        }
        if (font->selection_status!=OS64_FONT_OK) {
            lig_note(reason,font->selection_status);
            return OS64_FONT_OK;
        }
        cache=file->variable_plans;
        if (!cache) {
            cache=text_alloc(font->context,sizeof(*cache));
            if (!cache) return font->context->refusal;
            *cache=(text_plan_cache){0};
            file->variable_plans=cache;
        }
    }
    for (;;) {
        if (cache) {
            size_t i=0;
            while (i<cache->count && (cache->entries[i].offset!=font->substitution ||
                                     cache->entries[i].mask!=mask)) i++;
            if (i<cache->count) {
                const text_plan_entry *entry=lig_front(cache,i);
                lig_note(reason,entry->reason);
                if (entry->retry) {mask&=~OS64_TEXT_RCLT;continue;}
                if (entry->plan && entry->plan->glyphs==font->info.glyph_count) *out=entry->plan;
                return OS64_FONT_OK;
            }
        }
        os64_font_status_t st=OS64_FONT_OK;
        if (!g.data) st=lig_directory((LigSlice){file->bytes,file->length},&g,&visits);
        LigReader reader={.glyphs=font->info.glyph_count,.visits=visits};
        if (st==OS64_FONT_OK) st=lig_select(&reader,g,mask,font->substitution,font->instance!=NULL);
        if (st==OS64_FONT_OK) st=lig_read(&reader);
        lig_note(reason,st);
        size_t cost=st==OS64_FONT_OK?sizeof(LigPlan)+reader.rules*sizeof(LigRule):0;
        if (cache) lig_room(font->context,cache,cost);
        LigPlan *p=NULL;
        if (st==OS64_FONT_OK) {
            /* Size by the validated rule count. The second walk reads the
             * same immutable bytes and fills this allocation in font order. */
            p=text_alloc(font->context,cost);
            if (!p) return font->context->refusal;
            *p=(LigPlan){.passes=reader.passes,.glyphs=reader.glyphs};
            reader.plan=p;
            st=lig_read(&reader);
            if (st!=OS64_FONT_OK) {text_free(font->context,p);return st;}
            for (unsigned i=0,start=0;i<p->passes;start=p->end[i++])
                lig_sort(p->rules+start,p->end[i]-start);
            for (unsigned i=0;i<reader.rules;i++) {
                unsigned id=p->rules[i].first;
                p->starters[(id>>6)&3]|=1ull<<(id&63);
            }
        }
        if (cache) {
            bool retry=st==OS64_FONT_UNSUPPORTED && reader.optional_rclt && (mask&OS64_TEXT_RCLT);
            size_t i=cache->count++;
            cache->entries[i]=(text_plan_entry){p,font->substitution,mask,st,retry,cost};
            cache->bytes+=cost;
            lig_front(cache,i);
            /* With no optional bits, the language's required index can
             * still select a lookup. It cannot itself trigger a retry. */
            if (retry) {mask&=~OS64_TEXT_RCLT;continue;}
        } else {
            file->plans[mask-1]=p;
            file->plan_reason[mask-1]=st;
        }
        *out=p;
        return OS64_FONT_OK;
    }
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
