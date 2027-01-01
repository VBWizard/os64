/* A minimal GSUB 1.1, with the contract backend supplying the outlines.
 * Base rclt converts A to i. The first alternate adds A to V after the
 * iW ligature, the second disables rclt. The condition uses axis 1. */
enum { AXIS_FILE=264 };
static void axis_file(uint8_t *p)
{
    memset(p,0,AXIS_FILE);
    memcpy(p,lig_file,38);
    lig_size(p,AXIS_FILE);
    lig_word(p+30,1);lig_word(p+32,14);lig_word(p+34,36);lig_word(p+36,62);
    lig_word(p+40,162);
    memcpy(p+42,lig_file+38,20);
    lig_word(p+58,2);lig_word(p+62,1);
    lig_word(p+64,2);
    memcpy(p+66,"liga",4);lig_word(p+70,14);
    memcpy(p+72,"rclt",4);lig_word(p+76,20);
    lig_word(p+80,1);lig_word(p+82,1);lig_word(p+86,1);
    lig_word(p+90,3);lig_word(p+92,8);lig_word(p+94,28);lig_word(p+96,70);
    /* Signed delta with Coverage 1, then the fixture's ligature. */
    lig_word(p+98,1);lig_word(p+102,1);lig_word(p+104,8);
    lig_word(p+106,1);lig_word(p+108,6);lig_word(p+110,65534);
    lig_word(p+112,1);lig_word(p+114,1);lig_word(p+116,3);
    memcpy(p+118,lig_file+80,42);
    /* Extension to an explicit single replacement. */
    lig_word(p+160,7);lig_word(p+164,1);lig_word(p+166,8);
    lig_word(p+168,1);lig_word(p+170,1);lig_word(p+174,8);
    lig_word(p+176,2);lig_word(p+178,8);lig_word(p+180,1);lig_word(p+182,4);
    lig_word(p+184,1);lig_word(p+186,1);lig_word(p+188,3);
    /* FeatureVariations. First record matches [-0.5,0.5], second unconditional. */
    lig_word(p+190,1);lig_word(p+196,2);
    lig_word(p+200,24);lig_word(p+204,38);lig_word(p+212,58);
    lig_word(p+214,1);lig_word(p+218,6);
    lig_word(p+220,1);lig_word(p+222,1);lig_word(p+224,0xe000);lig_word(p+226,8192);
    lig_word(p+228,1);lig_word(p+232,1);lig_word(p+234,1);lig_word(p+238,12);
    lig_word(p+242,2);lig_word(p+244,0);lig_word(p+246,2);
    lig_word(p+248,1);lig_word(p+252,1);lig_word(p+254,1);lig_word(p+258,12);
}
static os64_font_status_t axis_open(os64_font_engine_t *e, const uint8_t *p, size_t n,
    const os64_font_face_options_t *fo, const os64_font_setting_t *settings, size_t count,
    os64_font_instance_t *info, os64_font_face_t **out)
{
    *info=(os64_font_instance_t){.count=2};
    info->axes[0].normalized=65536;
    info->axes[1].normalized=count?settings[0].value:0;
    return lig_open(e,p,n,fo,out);
}
static os64_text_font_t *axis_base(const uint8_t *p,size_t n)
{
    os64_text_font_t *f=NULL;
    os64_font_face_options_t fo={16,0};
    CHECK(!os64_text_font_open_base(c,p,n,&fo,&f));
    return f;
}
static os64_text_font_t *axis_at(os64_text_font_t *base,int value,unsigned px)
{
    os64_text_font_t *f=NULL;
    os64_font_face_options_t fo={px,0};
    os64_font_setting_t setting={0x4c494654,value};
    CHECK(!os64_text_font_open_instance(base,&fo,NULL,0,&setting,1,&f));
    return f;
}
static void axis_shape(os64_text_font_t *f,const char *s,unsigned mask,unsigned id)
{
    os64_text_run_t *r=shaped(f,s,mask);
    CHECK(r->view.glyph_count==1 && r->view.glyphs[0].glyph_index==id);
    CHECK(r->view.caret_count==2 && r->view.glyphs[0].byte_end==strlen(s));
    os64_text_run_release(r);
}
static void axis_case(uint8_t *p,unsigned mask,unsigned id)
{
    os64_text_font_t *f=axis_base(p,AXIS_FILE);
    axis_shape(f,"iW",mask,id);
    os64_text_font_release(f);
}
static void axis_unchanged(uint8_t *p,size_t n,os64_font_status_t reason)
{
    os64_text_font_t *f=axis_base(p,n);
    os64_text_run_t *r=shaped(f,"iW",5);
    CHECK(r->view.glyph_count==2);
    CHECK(f->selection_status==reason ||
          (f->file->variable_plans && f->file->variable_plans->entries[0].reason==reason));
    os64_text_run_release(r);os64_text_font_release(f);
}
static void axis_cases(void)
{
    current="axis-selected GSUB passes";
    os64_font_backend_t backend=*os64_fake_font_backend();
    backend.face_open=lig_open;backend.face_open_instance=axis_open;
    os64_text_options_t opt={.memory={NULL,alloc,release},.backend=&backend};
    CHECK(!os64_text_create(&opt,&c));
    uint8_t p[AXIS_FILE];
    axis_file(p);
    os64_text_font_t *base=axis_base(p,sizeof(p));
    os64_text_layout_t o={.fonts=&base,.font_count=1,.tab_interval=512};
    os64_text_run_t *r=NULL;
    for (unsigned i=2;i<=3;i++) {
        deny=allocations+i;
        CHECK(os64_text_layout_features(c,(const uint8_t *)"AW",2,&o,5,&r)==OS64_FONT_NO_MEMORY && !r);
        deny=0;
        CHECK(!base->file->variable_plans || !base->file->variable_plans->count);
    }
    axis_shape(base,"AW",5,4);
    axis_shape(base,"iW",5,4);
    axis_shape(base,"iW",1,3);
    axis_shape(base,"A",4,1);
    axis_shape(base,"A",0,3);
    r=shaped(base,"AW",5);
    os64_text_caret_t pt;
    CHECK(!os64_text_hit(r,224,&pt) && pt.byte_offset==2);
    text_plan_cache *cache=base->file->variable_plans;
    struct text_ligatures *plan=cache->entries[0].plan;
    os64_text_font_t *near=axis_at(base,123,24),*far=axis_at(base,65536,24);
    axis_shape(near,"AW",5,4);
    CHECK(cache->entries[0].plan==plan);
    axis_shape(far,"iW",5,3);axis_shape(far,"A",4,3);
    for (unsigned i=1;i<=7;i++) {
        axis_shape(near,"A",i,i&4?1:3);
        axis_shape(far,"A",i,3);
    }
    CHECK(cache->count==8 && r->view.glyphs[0].glyph_index==4);
    for (unsigned i=0;i<8;i++) CHECK(cache->entries[i].mask!=1);
    axis_shape(base,"AW",5,4);
    os64_text_run_release(r);
    os64_text_font_release(near);os64_text_font_release(far);
    /* Inclusive boundaries and the adjacent half steps, in 16.16. */
    for (int side=-1;side<=1;side+=2) for (int d=-5;d<=5;d++) {
        int value=side*32768+d;
        os64_text_font_t *f=axis_at(base,value,16);
        axis_shape(f,"iW",5,value>=-32770 && value<32770?4:3);
        os64_text_font_release(f);
    }
    /* A static first choice cannot consume RCLT for a later face. */
    os64_font_face_options_t fo={16,0};
    os64_text_range_t range={'i','i'};
    os64_text_font_t *first=NULL;
    CHECK(!os64_text_font_open_ranged(c,lig_file,sizeof(lig_file),&fo,&range,1,&first));
    os64_text_font_t *fonts[]={first,base};
    o.fonts=fonts;o.font_count=2;
    CHECK(!os64_text_layout_features(c,(const uint8_t *)"iA",2,&o,4,&r));
    CHECK(r->view.glyph_count==2 && r->view.glyphs[1].glyph_index==1 &&
          r->view.glyphs[1].font_identity==base->identity);
    os64_text_run_release(r);os64_text_font_release(first);os64_text_font_release(base);

    current="GSUB variation record precedence";
    axis_file(p);lig_word(p+200,0);axis_case(p,5,4);
    axis_file(p);lig_word(p+214,0);axis_case(p,5,4);
    axis_file(p);lig_word(p+220,2);axis_case(p,5,3);
    axis_file(p);lig_word(p+222,2);axis_case(p,5,3);
    axis_file(p);lig_word(p+228,2);axis_case(p,5,3);
    axis_file(p);lig_word(p+204,0);
    base=axis_base(p,sizeof(p));axis_shape(base,"A",4,1);os64_text_font_release(base);
    axis_file(p);lig_word(p+196,0);axis_case(p,5,3);
    axis_file(p);lig_word(p+182,9); /* zero advance replays the original bytes */
    base=axis_base(p,sizeof(p));r=shaped(base,"AW",5);
    CHECK(r->view.glyph_count==2 && r->view.glyphs[0].glyph_index==3 && r->view.glyphs[1].glyph_index==2);
    os64_text_run_release(r);os64_text_font_release(base);
    current="optional, shared and required rclt";
    axis_file(p);lig_word(p+160,6);
    base=axis_base(p,sizeof(p));axis_shape(base,"iW",5,3);axis_shape(base,"iW",5,3);
    CHECK(base->file->variable_plans->count==2 && base->file->variable_plans->entries[1].retry);
    os64_text_font_release(base);
    lig_word(p+82,2);axis_unchanged(p,sizeof(p),OS64_FONT_UNSUPPORTED);
    axis_file(p);lig_word(p+160,6);lig_word(p+56,1);axis_unchanged(p,sizeof(p),OS64_FONT_UNSUPPORTED);
    axis_file(p);lig_word(p+204,0);lig_word(p+98,6);axis_case(p,5,3);
    axis_file(p);lig_word(p+182,65535);axis_unchanged(p,sizeof(p),OS64_FONT_MALFORMED);
    axis_file(p);lig_word(p+234,2);axis_unchanged(p,sizeof(p),OS64_FONT_MALFORMED);
    axis_file(p);lig_word(p+202,65535);axis_unchanged(p,sizeof(p),OS64_FONT_MALFORMED);
    axis_file(p);lig_word(p+196,257);axis_unchanged(p,sizeof(p),OS64_FONT_LIMIT);
    axis_file(p);lig_word(p+214,17);axis_unchanged(p,sizeof(p),OS64_FONT_LIMIT);
    axis_file(p);lig_word(p+232,257);axis_unchanged(p,sizeof(p),OS64_FONT_LIMIT);
    CHECK(!os64_text_destroy(c) && !live);
}

/* Expand one coverage range and repeat one eight-component rule.
 * Request glyphs from the drawable part of the synthetic space. */
static os64_font_status_t axis_large_info(os64_font_face_t *face,os64_font_face_info_t *info)
{
    os64_font_status_t st=os64_fake_font_backend()->face_info(face,info);
    if (!st) info->glyph_count=10000;
    return st;
}
static void axis_limits(void)
{
    current="GSUB expanded single and shared plan ceilings";
    os64_font_backend_t backend=*os64_fake_font_backend();
    backend.face_open=lig_open;backend.face_open_instance=axis_open;backend.face_info=axis_large_info;
    os64_text_options_t opt={.memory={NULL,alloc,release},.backend=&backend};
    CHECK(!os64_text_create(&opt,&c));
    unsigned n=16384,rule=346+2*n,len=rule+18;
    uint8_t *p=calloc(1,len);CHECK(p);
    axis_file(p);lig_size(p,len);
    lig_word(p+70,200);lig_word(p+266,2);lig_word(p+270,1); /* liga selects 0 and 1 */
    lig_word(p+242,0);
    lig_word(p+36,252);lig_word(p+280,2);lig_word(p+282,6);lig_word(p+284,34);
    memcpy(p+286,p+98,14);lig_word(p+298,1);
    lig_word(p+300,2);lig_word(p+302,1);lig_word(p+304,3);lig_word(p+306,8194);
    memcpy(p+314,p+118,22);lig_word(p+328,22);
    lig_word(p+344,n);
    for (unsigned j=0;j<n;j++) lig_word(p+346+2*j,rule-344);
    lig_word(p+rule,3);lig_word(p+rule+2,8);
    for (unsigned i=1;i<8;i++) lig_word(p+rule+2+2*i,1);
    os64_text_font_t *base=axis_base(p,len),*other=axis_at(base,65536,20);
    for (unsigned mask=1;mask<8;mask+=2) {
        axis_shape(base,"iiiiiiii",mask,3);
        axis_shape(other,"A",mask,4);
    }
    text_plan_cache *cache=base->file->variable_plans;
    CHECK(cache->count==5 && cache->bytes<2*1024*1024 && cache->bytes>1900000);
    os64_text_font_release(base);os64_text_font_release(other);
    lig_word(p+306,8195);axis_unchanged(p,len,OS64_FONT_LIMIT);
    /* Reach the last variation record after 255 nonmatching sets.
     * The matching set references its condition 16 times and the table
     * repeats one feature 256 times. The first replacement wins. */
    axis_file(p);memset(p+198,0,len-198);lig_size(p,len);
    lig_word(p+196,256);
    unsigned set=2300,sub=2400,alternate=sub+6+6*256;
    for (unsigned i=0;i<256;i++) {
        unsigned record=198+8*i;
        lig_word(p+record+2,(i==255?set:2260)-190);
        lig_word(p+record+6,sub-190);
    }
    lig_word(p+2260,1);lig_word(p+2264,6);
    lig_word(p+2266,1);lig_word(p+2268,0);lig_word(p+2272,100);
    lig_word(p+set,16);
    for (unsigned i=0;i<16;i++) lig_word(p+set+4+4*i,66);
    lig_word(p+set+66,1);lig_word(p+set+68,1);lig_word(p+set+72,100);
    lig_word(p+sub,1);lig_word(p+sub+4,256);
    for (unsigned i=0;i<256;i++) {
        lig_word(p+sub+6+6*i,1);
        lig_word(p+sub+10+6*i,alternate-sub+(i?6:0));
    }
    lig_word(p+alternate+2,1);lig_word(p+alternate+4,2);
    base=axis_base(p,len);axis_shape(base,"iW",5,4);os64_text_font_release(base);
    lig_word(p+sub+12,0);
    axis_unchanged(p,len,OS64_FONT_MALFORMED);
    free(p);

    /* Bound repeated lookups and subtables even when their offsets
     * refer to the same bytes. The first lookup consumes the iW pair. */
    len=28+1048576;
    p=calloc(1,len);CHECK(p);
    axis_file(p);lig_size(p,len);
    lig_word(p+70,200);lig_word(p+266,16);lig_word(p+36,400-28);
    lig_word(p+400,16);
    for (unsigned i=0;i<16;i++) {
        lig_word(p+268+2*i,i);
        lig_word(p+402+2*i,40);
    }
    lig_word(p+440,4);lig_word(p+444,16);
    for (unsigned i=0;i<16;i++) lig_word(p+446+2*i,40);
    memcpy(p+480,lig_file+88,34);
    lig_word(p+242,0);
    base=axis_base(p,len);axis_shape(base,"iW",5,3);os64_text_font_release(base);
    lig_word(p+444,17);lig_word(p+478,40);
    axis_unchanged(p,len,OS64_FONT_LIMIT);
    lig_word(p+444,16);
    /* Two directory/script visits, three language indices and one
     * replacement leave 65,530 referenced indices. */
    lig_word(p+70,600-64);lig_word(p+602,65530);
    base=axis_base(p,len);axis_shape(base,"iW",5,3);os64_text_font_release(base);
    lig_word(p+602,65531);axis_unchanged(p,len,OS64_FONT_LIMIT);
    free(p);
    CHECK(!os64_text_destroy(c) && !live);
}
