/* The strokes of tools/svg_captures/svg_stroke.html and what Chrome answered
 * for each: a shape line says the path, its stroke and a box; the 48 rows
 * after it are isPointInStroke over that box at 64 x 48 points, four points
 * a hex digit, the first the high bit. */
#define GRID_X 64
#define GRID_Y 48
typedef struct {
    char id[32], d[512];
    os64_geometry_stroke_t stroke;
    double dash[16], offset, box[4];
    size_t dashes;
    bool inside[GRID_Y][GRID_X];
} StrokeGrid;
static os64_geometry_point_t grid_point(const StrokeGrid *g, int x, int y)
{
    /* A page's point is a DOMPoint's, and the member takes it as floats. */
    return (os64_geometry_point_t){
        (float)(g->box[0] + (g->box[2] - g->box[0]) * (x + 0.4371) / GRID_X),
        (float)(g->box[1] + (g->box[3] - g->box[1]) * (y + 0.5613) / GRID_Y)};
}
static bool grid_next(FILE *f, StrokeGrid *g)
{
    static const char *caps[] = {"butt", "round", "square"};
    char line[1024], cap[16], join[16], dash[128];
    while (fgets(line, sizeof(line), f)) {
        if (strncmp(line, "shape|", 6))
            continue;
        *g = (StrokeGrid){0};
        CHECK(sscanf(line, "shape|%31[^|]|%511[^|]|%lf|%15[^|]|%15[^|]|%lf|%127[^|]|%lf|%lf %lf %lf %lf",
                     g->id, g->d, &g->stroke.width, cap, join, &g->stroke.miter_limit, dash,
                     &g->offset, &g->box[0], &g->box[1], &g->box[2], &g->box[3]) == 12);
        for (unsigned i = 0; i < 3; ++i)
            if (!strcmp(cap, caps[i]))
                g->stroke.cap = (os64_geometry_cap_t)i;
        g->stroke.join = !strcmp(join, "bevel")   ? OS64_GEOMETRY_BEVEL
                         : !strcmp(join, "round") ? OS64_GEOMETRY_ROUND_JOIN
                                                  : OS64_GEOMETRY_MITER;
        if (strcmp(dash, "none"))
            for (char *at = dash, *end; g->dashes < 16; at = end) {
                double v = strtod(at, &end);
                if (end == at)
                    break;
                g->dash[g->dashes++] = v;
            }
        for (int y = 0; y < GRID_Y; ++y) {
            CHECK(fgets(line, sizeof(line), f) && !strncmp(line, "row|", 4));
            const char *hex = strrchr(line, '|') + 1;
            for (int x = 0; x < GRID_X; ++x) {
                char h = hex[x / 4];
                int v = h <= '9' ? h - '0' : h - 'a' + 10;
                g->inside[y][x] = v >> (3 - x % 4) & 1;
            }
        }
        return true;
    }
    return false;
}
static svg_stroke_options_t grid_options(const StrokeGrid *g)
{
    return (svg_stroke_options_t){.geometry = os64_freetype_geometry_v1(),
                                  .map = {1, 0, 0, 1, 0, 0},
                                  .stroke = g->stroke,
                                  .dash = {g->dashes ? g->dash : NULL, g->dashes, g->offset},
                                  .max_geometry_work = OS64_GEOMETRY_WORK_DEFAULT};
}
