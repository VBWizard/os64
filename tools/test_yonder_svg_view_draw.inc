// What is drawn under each way of writing a viewBox and a
// preserveAspectRatio, for every case of tools/svg_captures/svg_view_draw.html.
// A row of the capture holds Chrome 159's picture and the case's own markup,
// drawn here as the image it was there, and as an svg in a page where the
// svg's own size is the picture's.
#define VIEW_DRAW_WIDTH 120
#define VIEW_DRAW_HEIGHT 40
static const int kViewDrawRows[] = {3, 12, 30};
static char view_draw_letter(uint32_t argb)
{
    unsigned a = argb >> 24, r = argb >> 16 & 255, g = argb >> 8 & 255, b = argb & 255;
    unsigned most = r > g ? r : g;
    if (b > most)
        most = b;
    return a <= 63 ? '.' : a < 192 || most < 192 ? '?' : r == most ? 'r' : g == most ? 'g' : 'b';
}
static unsigned view_draw_wrong(yonder_svg_pixels_t *p, char *const *chrome)
{
    unsigned wrong = 0;
    for (int row = 0; row < 3; ++row)
        for (int x = 0; x < VIEW_DRAW_WIDTH; ++x) {
            // Nothing drawn may come back with no pixels at all.
            char drawn = p->pixels ? view_draw_letter(pixel(p, x, kViewDrawRows[row])) : '.';
            // A pixel an edge halves is the rasterizer's to judge.
            wrong += chrome[row][x] != '?' && drawn != '?' && drawn != chrome[row][x];
        }
    return wrong;
}
static void view_draw_cases(void)
{
    char *capture = geometry_file("svg_view_draw_headless159.txt");
    unsigned rows = 0, pages = 0, wrong = 0;
    for (char *line = strtok(capture, "\n"); line; line = strtok(NULL, "\n")) {
        char *name = line, *chrome[4];
        for (int i = 0; i < 4; ++i) {
            chrome[i] = strchr(i ? chrome[i - 1] : name, '|');
            assert(chrome[i]);
            *chrome[i]++ = 0;
        }
        const char *markup = chrome[3];
        SvgLedger l = {.cap = 32u << 20};
        os64_geometry_memory_t m = {&l, svg_alloc_test, svg_free_test};
        yonder_svg_pixels_t p = {0};
        yonder_svg_document_t *d = NULL;
        svg_status_t status = yonder_svg_document_parse(markup, strlen(markup), NULL, NULL, &d, NULL);
        assert(status == SVG_OK && d);
        yonder_svg_image_view_t view = {.width = VIEW_DRAW_WIDTH, .height = VIEW_DRAW_HEIGHT};
        status = yonder_svg_document_render(d, &view, &m, os64_freetype_geometry_v1(), &p);
        unsigned apart = status == SVG_OK ? view_draw_wrong(&p, chrome) : 0;
        if (status != SVG_OK || apart) {
            fprintf(stderr, "view draw %s as an image: status %d, %u pixels of the picture\n", name, status, apart);
            ++wrong;
        }
        if (status == SVG_OK)
            pixels_free(&l, &p);
        yonder_svg_document_free(d);
        ++rows;
        if (!strncmp(name, "img.", 4))
            continue;
        char html[1024];
        assert(!strncmp(markup, "<svg ", 5));
        snprintf(html, sizeof(html), "<!doctype html><svg id=art %s", markup + 5);
        Fixture f = fixture_make(html);
        status = draw_fixture(&f, &l, &p, f.box->rect);
        apart = status == SVG_OK ? view_draw_wrong(&p, chrome) : 0;
        if (status != SVG_OK || apart) {
            fprintf(stderr, "view draw %s in a page: status %d, %u pixels of the picture\n", name, status, apart);
            ++wrong;
        }
        if (status == SVG_OK)
            pixels_free(&l, &p);
        fixture_free(&f);
        ++pages;
    }
    free(capture);
    assert(!wrong && rows == 236 && pages == 177);
    printf("SVG viewBox and preserveAspectRatio: %u captured cases drawn as images, %u in a page\n", rows, pages);
}
