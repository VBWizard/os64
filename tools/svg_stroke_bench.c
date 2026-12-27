/* svg_stroke_bench.c: what a stroke's outline costs to make and to ask, for
 * the shapes of tools/svg_captures/svg_stroke.html, and what a measure of a
 * long path costs. A measuring tool, not a suite; test_svg_core.py --bench
 * builds it without sanitizers and runs it. Each figure is the least of
 * several rounds, so a busy machine moves it less. */
#define _POSIX_C_SOURCE 199309L
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <svg/svg.h>
#include <time.h>
#define CHECK(x)                                                                                   \
    do {                                                                                           \
        if (!(x)) {                                                                                \
            fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x);                                \
            exit(1);                                                                               \
        }                                                                                          \
    } while (0)
#include "test_svg_stroke_grid.inc"
#define ROUNDS 7
static double now_us(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1e6 + t.tv_nsec * 1e-3;
}
static os64_geometry_status_t take(void *user, size_t bytes, void **out)
{
    (void)user;
    *out = malloc(bytes);
    return *out ? OS64_GEOMETRY_OK : OS64_GEOMETRY_NO_MEMORY;
}
static void give(void *user, void *data, size_t bytes)
{
    (void)user, (void)bytes;
    free(data);
}
static svg_path_t *path_of(svg_context_t *c, const char *d)
{
    svg_path_t *p = NULL;
    svg_parse_result_t r;
    CHECK(svg_path_parse(c, (svg_string_t){d, strlen(d)}, &p, &r) == SVG_OK);
    return p;
}
static void one_shape(svg_context_t *c, const StrokeGrid *g)
{
    svg_path_t *p = path_of(c, g->d);
    svg_stroke_options_t o = grid_options(g);
    double outline = 0, hits = 0;
    size_t commands = 0;
    for (int round = 0; round < ROUNDS; ++round) {
        svg_geometry_t *out = NULL;
        double start = now_us();
        CHECK(svg_stroke_outline(c, p, &o, &out) == SVG_OK);
        double made = now_us();
        bool inside;
        for (int y = 0; y < GRID_Y; ++y)
            for (int x = 0; x < GRID_X; ++x)
                CHECK(svg_geometry_contains(c, out, grid_point(g, x, y), &inside) == SVG_OK);
        double asked = now_us();
        svg_geometry_commands(out, &commands);
        CHECK(svg_geometry_release(c, out) == SVG_OK);
        if (!round || made - start < outline)
            outline = made - start;
        if (!round || asked - made < hits)
            hits = asked - made;
    }
    CHECK(svg_path_release(c, p) == SVG_OK);
    printf("%-8s outline %9.1f us  hit %7.3f us  %5zu commands, %zu bytes\n", g->id, outline,
           hits / (GRID_X * GRID_Y), commands, commands * sizeof(os64_geometry_command_t));
}
/* A wave of `count` cubics: its measure, and a point along it. */
static void long_path(svg_context_t *c, unsigned count)
{
    char *d = malloc(count * 24 + 16), *at = d;
    CHECK(d);
    at += sprintf(at, "M0 0");
    for (unsigned i = 0; i < count; ++i)
        at += sprintf(at, "c3 9 7 -9 10 0");
    svg_path_t *p = path_of(c, d);
    double made = 0, along = 0;
    for (int round = 0; round < ROUNDS; ++round) {
        svg_measure_t *m = NULL;
        double start = now_us();
        CHECK(svg_measure_create(c, p, &m) == SVG_OK);
        double middle = now_us(), length = svg_measure_length(m);
        for (int i = 0; i < 1000; ++i) {
            os64_geometry_point_t q;
            bool empty;
            CHECK(svg_measure_point(c, m, length * i / 1000, &empty, &q) == SVG_OK);
        }
        double end = now_us();
        CHECK(svg_measure_release(c, m) == SVG_OK);
        if (!round || middle - start < made)
            made = middle - start;
        if (!round || end - middle < along)
            along = end - middle;
    }
    CHECK(svg_path_release(c, p) == SVG_OK);
    free(d);
    printf("%u cubics: measure %.1f us, a point along %.3f us\n", count, made, along / 1000);
}
int main(void)
{
    svg_options_t o = {.memory = {NULL, take, give}, .limits = svg_default_limits()};
    svg_context_t *c = NULL;
    CHECK(svg_create(&o, &c) == SVG_OK);
    FILE *f = fopen(SVG_CAPTURES "/svg_stroke_headless159.txt", "r");
    CHECK(f);
    StrokeGrid grid;
    while (grid_next(f, &grid))
        one_shape(c, &grid);
    fclose(f);
    long_path(c, 10);
    long_path(c, 1000);
    CHECK(svg_destroy(c) == SVG_OK);
    return 0;
}
