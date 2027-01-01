/* Use the layout suite's page construction and the production font port.
 * Measure fresh layout against one parsed document and cascade. */
#define main libflow_suite_main
#include <test_libflow_host.c>
#undef main
#include <time.h>

static char *font_bytes;
static size_t font_len;

static os64_font_status_t real_fonts(void *ctx, const flow_family_list_t *families,
#ifdef FLOW_FONT_REQUEST
                                     flow_font_request_t request,
#else
                                     bool bold,
#endif
                                     bool italic, uint32_t px, os64_text_font_t *const **list,
                                     size_t *count, os64_font_face_info_t *primary)
{
#ifdef FLOW_FONT_REQUEST
    (void)request;
#else
    (void)bold;
#endif
    (void)ctx;(void)families;(void)italic;
    int i=0;
    while (i<s_nfonts && s_fonts[i].px!=px) i++;
    if (i==s_nfonts) {
        if (i==(int)(sizeof(s_fonts)/sizeof(*s_fonts))) return OS64_FONT_LIMIT;
        os64_font_face_options_t o={px,OS64_FONT_HINT_NORMAL};
        os64_font_status_t st=os64_text_font_open(s_text,(uint8_t *)font_bytes,font_len,&o,&s_fonts[i].font);
        if (st!=OS64_FONT_OK) return st;
        s_fonts[i].px=px;
        s_nfonts++;
    }
    *list=&s_fonts[i].font;*count=1;
    return os64_text_font_info(s_fonts[i].font,primary);
}

static size_t runs,glyphs,joined;
static void inspect_boxes(const flow_box_t *box)
{
    for (;box;box=box->next) {
        if (box->run) {
            os64_text_run_view_t v;
            if (os64_text_run_view(box->run,&v)!=OS64_FONT_OK) exit(3);
            runs++;
            glyphs+=v.glyph_count;
            for (size_t i=0;i<v.glyph_count;i++) {
                const os64_text_placement_t *g=&v.glyphs[i];
                if (g->byte_end-g->byte_begin>=2 && v.bytes[g->byte_begin]=='f' &&
                    (v.bytes[g->byte_begin+1]=='i' || v.bytes[g->byte_begin+1]=='l' ||
                     v.bytes[g->byte_begin+1]=='f')) joined++;
            }
        }
        inspect_boxes(box->first);
    }
}

int main(int argc,char **argv)
{
    if (argc!=4) return 2;
    size_t len;
    char *html=slurp(argv[1],&len);
    font_bytes=slurp(argv[2],&font_len);
    os64_text_options_t opt={.memory={NULL,text_alloc_cb,text_free_cb},.backend=os64_freetype_backend_v1()};
    if (!html || !font_bytes || os64_text_create(&opt,&s_text)!=OS64_FONT_OK) return 2;
    kEnv.text=s_text;kEnv.fonts=real_fonts;
    Sheeted page;
    sheeted_open(&page,html,800,600);
    int rounds=atoi(argv[3]);
    for (int i=-3;i<rounds;i++) {
        clock_t start=clock();
        flow_tree_t *tree=flow_layout(page.doc,page.page,800,&page.env);
        clock_t elapsed=clock()-start;
        if (!tree || flow_incomplete(tree)) return 3;
        if (i==-3) {
            inspect_boxes(flow_root(tree));
            fprintf(stderr,"%zu runs, %zu glyphs, %zu Latin f ligatures, cold %.3f ms\n",
                    runs,glyphs,joined,elapsed*1000.0/CLOCKS_PER_SEC);
        }
        if (i>=0) printf("%.3f\n",elapsed*1000.0/CLOCKS_PER_SEC);
        flow_free(tree);
    }
    sheeted_close(&page);text_teardown();free(html);free(font_bytes);
    return failures?1:0;
}
