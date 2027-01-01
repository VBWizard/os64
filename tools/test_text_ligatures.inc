/* Synthetic SFNT directory with one GSUB. The hosted face supplies the
 * contract fixture's cmap and masks. Glyphs 1..4 are i W A V. */
#define U16(n) ((n)>>8), ((n)&255)
static const uint8_t lig_file[]={
    0,1,0,0, U16(1), U16(16), U16(0), U16(0),
    'G','S','U','B', 0,0,0,0, 0,0,0,28, 0,0,0,138,
    /* 28 */ U16(1),U16(0),U16(10),U16(30),U16(46),
    /* 38 */ U16(1),'l','a','t','n',U16(8),U16(4),U16(0),U16(0),U16(65535),U16(1),U16(0),
    /* 58 */ U16(1),'l','i','g','a',U16(8),U16(0),U16(2),U16(1),U16(0),
    /* 74 */ U16(2),U16(6),U16(48),
    /* 80: iWi -> W before iW -> A. */
    U16(4),U16(0),U16(1),U16(8),
    U16(1),U16(8),U16(1),U16(14),
    U16(1),U16(1),U16(1),
    U16(2),U16(6),U16(14),
    U16(2),U16(3),U16(2),U16(1),
    U16(3),U16(2),U16(2),
    /* 122: extension with Coverage 2, WW -> V. */
    U16(7),U16(0),U16(1),U16(8),
    U16(1),U16(4),0,0,0,8,
    U16(1),U16(8),U16(1),U16(18),
    U16(2),U16(1),U16(2),U16(2),U16(0),
    U16(1),U16(4),U16(4),U16(2),U16(2)
};
#undef U16
_Static_assert(sizeof(lig_file)==166,"fixture offsets");

static os64_font_status_t lig_open(os64_font_engine_t *e,const uint8_t *bytes,size_t n,
        const os64_font_face_options_t *o,os64_font_face_t **out)
{
    (void)bytes;(void)n;
    return os64_fake_font_backend()->face_open(e,(const uint8_t *)"P",1,o,out);
}

static os64_text_run_t *shaped(os64_text_font_t *font,const char *word,unsigned features)
{
    os64_text_layout_t o={.fonts=&font,.font_count=1,.tab_interval=512};
    os64_text_run_t *run=NULL;
    CHECK(os64_text_layout_features(c,(const uint8_t *)word,strlen(word),&o,features,&run)==OS64_FONT_OK);
    CHECK(!memcmp(run->view.bytes,word,strlen(word)));
    return run;
}
static void lig_word(uint8_t *p,unsigned n)
{
    p[0]=(uint8_t)(n>>8);p[1]=(uint8_t)n;
}
static void lig_size(uint8_t *p,unsigned n)
{
    lig_word(p+24,(n-28)>>16);lig_word(p+26,n-28);
}
static void lig_limit(const uint8_t *data,size_t len, const os64_font_face_options_t *fo)
{
    os64_text_font_t *f=NULL;
    CHECK(!os64_text_font_open(c,data,len,fo,&f));
    os64_text_run_t *r=shaped(f,"iWiW",1);
    CHECK(r->view.glyph_count==4 && !f->file->plans[0] && f->file->plan_reason[0]==OS64_FONT_LIMIT);
    os64_text_run_release(r);os64_text_font_release(f);
}
static void ligature_limits(const os64_font_face_options_t *fo)
{
    uint8_t *p=calloc(1,140000);
    CHECK(p);
    memcpy(p,lig_file,sizeof(lig_file));
    lig_word(p+4,4096);
    lig_limit(p,sizeof(lig_file),fo);
    lig_word(p+4,1);
    lig_size(p,28+1048577);
    lig_limit(p,sizeof(lig_file),fo);
    memcpy(p,lig_file,sizeof(lig_file));
    lig_size(p,140000);
    lig_word(p+54,65535); // LangSys visits
    lig_limit(p,140000,fo);
    memcpy(p,lig_file,sizeof(lig_file));
    lig_size(p,180);
    lig_word(p+68,17);
    for (unsigned i=0;i<17;i++) lig_word(p+70+2*i,i);
    lig_word(p+36,104-28);lig_word(p+104,17);
    lig_limit(p,180,fo);
    memcpy(p,lig_file,sizeof(lig_file));
    lig_size(p,600);
    lig_word(p+84,257);
    lig_limit(p,600,fo);

    // Expand the first set using repeated offsets. Count each reference
    // even though the underlying bytes are shared.
    const unsigned cases[][2]={{16385,2},{2049,64},{1,65},{2048,64},{16384,2}};
    for (size_t i=0;i<sizeof(cases)/sizeof(*cases);i++) {
        unsigned n=cases[i][0],depth=cases[i][1],at=104+2*n,len=at+2+2*depth;
        memcpy(p,lig_file,104);
        lig_size(p,len);
        lig_word(p+68,1);lig_word(p+70,0);
        lig_word(p+102,n);
        for (unsigned j=0;j<n;j++) lig_word(p+104+2*j,at-102);
        lig_word(p+at,3);lig_word(p+at+2,depth);
        for (unsigned j=1;j<depth;j++) lig_word(p+at+2+2*j,1);
        if (i<3) {
            lig_limit(p,len,fo);
            continue;
        }
        os64_text_font_t *f=NULL;
        CHECK(!os64_text_font_open(c,p,len,fo,&f));
        char word[4096+1];memset(word,'i',4096);word[4096]=0;
        os64_text_run_t *r=shaped(f,word,1);
        CHECK(r->view.glyph_count==4096/depth && r->view.glyphs[4096/depth-1].byte_begin==4096-depth);
        os64_text_run_release(r);os64_text_font_release(f);
    }
    free(p);
}
static void ligature_cases(void)
{
    current="GSUB order, extension, caret and failure";
    os64_font_backend_t backend=*os64_fake_font_backend();
    backend.face_open=lig_open;
    os64_text_options_t opt={.memory={NULL,alloc,release},.backend=&backend,.cache_cap=1};
    CHECK(os64_text_create(&opt,&c)==OS64_FONT_OK);
    os64_font_face_options_t fo={16,0};
    os64_text_font_t *font=NULL,*other=NULL;
    CHECK(os64_text_font_open(c,lig_file,sizeof(lig_file),&fo,&font)==OS64_FONT_OK);
    os64_text_layout_t o={.fonts=&font,.font_count=1,.tab_interval=512};
    os64_text_run_t *r=NULL;
    const uint8_t word[]="iWiW";
    CHECK(os64_text_layout_features(c,word,4,&o,8,&r)==OS64_FONT_BAD_ARGUMENT && !r);
    o.encoding=OS64_TEXT_CP437;o.cell_advance=512;
    CHECK(os64_text_layout_features(c,word,4,&o,1,&r)==OS64_FONT_BAD_ARGUMENT && !r);
    o.encoding=0;o.cell_advance=0;
    deny=allocations+2; // run storage succeeds, plan allocation fails
    CHECK(os64_text_layout_features(c,word,4,&o,1,&r)==OS64_FONT_NO_MEMORY && !r);
    CHECK(!font->file->plans[0] && !font->file->plan_reason[0]);
    deny=0;
    r=shaped(font,"iWiW",1);
    CHECK(r->view.glyph_count==1 && r->view.glyphs[0].glyph_index==4);
    CHECK(r->view.caret_count==2 && r->view.advance_x==448 && r->view.glyphs[0].byte_end==4);
    os64_text_caret_t pt;size_t fit;os64_font_rect_t box;
    CHECK(!os64_text_hit(r,224,&pt) && pt.byte_offset==4);
    CHECK(!os64_text_fit(r,447,&fit) && fit==0);
    CHECK(!os64_text_caret(r,2,OS64_TEXT_BEFORE,&pt) && !pt.x);
    CHECK(!os64_text_caret(r,2,OS64_TEXT_AFTER,&pt) && pt.x==448);
    CHECK(os64_text_selection(r,1,4,&box)==OS64_FONT_BAD_ARGUMENT);
    CHECK(!os64_text_selection(r,0,4,&box) && box.x1==448);
    os64_text_run_release(r);
    r=shaped(font,"?",3);
    os64_font_face_info_t info;
    CHECK(os64_text_glyph_font_info(r,0,&info)==OS64_FONT_MISSING && !info.family[0]);
    os64_text_run_release(r);
    r=shaped(font,"iWV",3);
    CHECK(r->view.glyph_count==2 && r->view.glyphs[1].x==384 && r->view.carets[1].x==384);
    os64_text_run_release(r);
    r=shaped(font,"iW",2);CHECK(r->view.glyph_count==2);os64_text_run_release(r);
    r=shaped(font,"i W\tiW",3);CHECK(r->view.glyph_count==4 && r->view.caret_count==6);os64_text_run_release(r);
    os64_text_range_t range={'i','i'};
    CHECK(!os64_text_font_open_like(font,&fo,&range,1,&other));
    os64_text_font_t *split[]={other,font};
    o.fonts=split;o.font_count=2;
    CHECK(!os64_text_layout_features(c,word,2,&o,1,&r));
    CHECK(r->view.glyph_count==2 && r->view.glyphs[0].font_identity!=r->view.glyphs[1].font_identity);
    os64_text_run_release(r);
    os64_text_font_release(other);os64_text_font_release(font);

    uint8_t bytes[sizeof(lig_file)];
    for (size_t n=1;n<sizeof(bytes);n++) {
        memcpy(bytes,lig_file,n);
        if (n>=28) bytes[27]=(uint8_t)(n-28);
        CHECK(!os64_text_font_open(c,bytes,n,&fo,&font));
        r=shaped(font,"iWiW",1);CHECK(r->view.glyph_count==4);
        os64_text_run_release(r);os64_text_font_release(font);
    }
    const size_t bad[]={33,35,37,45,47,57,65,71,77,83,87,91,95,101,105,109,111,113,129,133,137,155,159,161};
    for (size_t i=0;i<sizeof(bad)/sizeof(*bad);i++) {
        memcpy(bytes,lig_file,sizeof(bytes));bytes[bad[i]]=255;
        CHECK(!os64_text_font_open(c,bytes,sizeof(bytes),&fo,&font));
        r=shaped(font,"iWiW",1);CHECK(r->view.glyph_count==4);
        CHECK(font->file->plan_reason[0]!=OS64_FONT_OK);
        os64_text_run_release(r);os64_text_font_release(font);
    }
    memcpy(bytes,lig_file,sizeof(bytes));
    bytes[105]=14;bytes[107]=6; // short rule first
    memcpy(bytes+40,"DFLT",4);
    bytes[52]=bytes[53]=0; // required feature index
    CHECK(!os64_text_font_open(c,bytes,sizeof(bytes),&fo,&font));
    r=shaped(font,"iWi",2);
    CHECK(r->view.glyph_count==2 && r->view.glyphs[0].glyph_index==3);
    os64_text_run_release(r);os64_text_font_release(font);
    memcpy(bytes,lig_file,sizeof(bytes));bytes[109]=9; // zero-advance replacement
    CHECK(!os64_text_font_open(c,bytes,sizeof(bytes),&fo,&font));
    r=shaped(font,"iWiiW",1);
    CHECK(r->view.glyph_count==4 && r->view.glyphs[3].glyph_index==3 && r->view.glyphs[3].byte_begin==3);
    os64_text_run_release(r);os64_text_font_release(font);
    memcpy(bytes,lig_file,sizeof(bytes));
    bytes[111]=2; // iW -> W before another iW -> A
    CHECK(!os64_text_font_open(c,bytes,sizeof(bytes),&fo,&font));
    r=shaped(font,"iW",1);
    CHECK(r->view.glyph_count==1 && r->view.glyphs[0].glyph_index==2);
    os64_text_run_release(r);os64_text_font_release(font);
    ligature_limits(&fo);
    CHECK(os64_text_destroy(c)==OS64_FONT_OK && live==0);
}
