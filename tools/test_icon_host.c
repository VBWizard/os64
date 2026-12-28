// test_icon_host.c: yonder's choice of a page's icon (icon.h) against what
// Chrome 159 did with our own pages, headless, 2026-12-27. Each row is a page
// of that capture: its links in document order, the addresses Chrome asked
// for in the order it asked, and the one it showed. The pictures' sizes are in
// their addresses, as the capture's server read them: `?n=32`, 16 without one,
// an `.svg` a drawing, `/404/` nothing.

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../userland/apps/yonder/icon.h"

static int s_checks, s_failed;

static void check(const char *name, bool ok, const char *got)
{
    s_checks++;
    if (!ok) {
        s_failed++;
        printf("FAIL: %s: %s\n", name, got);
    }
}

#define LINKS 40

// `links` is `address|sizes` a link, separated by `;` (no `|`: no attribute).
// Returns the links read into `out`, their text in `text`.
static size_t read_links(const char *links, char *text, size_t cap, yonder_icon_link_t *out)
{
    size_t n = 0;
    snprintf(text, cap, "%s", links);
    for (char *at = text; at != NULL && *at != '\0';) {
        char *next = strchr(at, ';');
        if (next != NULL)
            *next++ = '\0';
        char *sizes = strchr(at, '|');
        if (sizes != NULL)
            *sizes++ = '\0';
        out[n++] = (yonder_icon_link_t){.url = at, .mark = yonder_icon_sizes_mark(sizes)};
        at = next;
    }
    return n;
}

// What the capture's server answered `url` with, as a mark; 0 for a 404.
static uint32_t served(const char *url)
{
    const char *n = strstr(url, "?n=");
    if (strncmp(url, "/404/", 5) == 0)
        return 0;
    if (strstr(url, ".svg") != NULL)
        return yonder_icon_svg_mark();
    uint32_t c = n != NULL ? (uint32_t)atoi(n + 3) : 16;
    return yonder_icon_mark(&(yonder_icon_size_t){c, c}, 1);
}

// Walks to the end, writing `asked asked > shown`; `*shown` and `*mark` are
// what stood before and what stands after.
static void walk(const char *links, char *shown, size_t shown_cap, uint32_t *mark, char *out, size_t cap)
{
    char text[2048];
    yonder_icon_link_t l[LINKS];
    yonder_icon_walk_t w;
    size_t n = read_links(links, text, sizeof(text), l), at = 0;
    yonder_icon_walk_begin(&w, l, n, shown[0] != '\0' ? shown : NULL, *mark);
    for (const yonder_icon_link_t *k; (k = yonder_icon_walk_next(&w)) != NULL;) {
        at += (size_t)snprintf(out + at, cap - at, "%s ", k->url);
        uint32_t m = served(k->url);
        if (m != 0 && yonder_icon_walk_came(&w, m)) {
            snprintf(shown, shown_cap, "%s", k->url);
            *mark = m;
        }
    }
    snprintf(out + at, cap - at, "> %s", shown[0] != '\0' ? shown : "-");
}

static const struct { const char *name, *links, *is; } kRows[] = {
    {"two", "/i/first.png;/i/second.png", "/i/second.png /i/first.png > /i/second.png"},
    {"three16", "/i/a.png;/i/b.png;/i/c.png", "/i/c.png /i/b.png /i/a.png > /i/c.png"},
    {"sizes", "/s?n=16|16x16;/s?n=32|32x32;/s?n=48|48x48;/s?n=192|192x192", "/s?n=32 > /s?n=32"},
    {"sizesback", "/s?n=192|192x192;/s?n=48|48x48;/s?n=32|32x32;/s?n=16|16x16", "/s?n=32 > /s?n=32"},
    {"sizesbig", "/s?n=64|64x64;/s?n=192|192x192", "/s?n=64 > /s?n=64"},
    {"sizenone32", "/i/plain.png;/s?n=32|32x32", "/i/plain.png /s?n=32 > /s?n=32"},
    {"sizeany", "/s?n=32|32x32;/i/any.svg|any", "/i/any.svg > /i/any.svg"},
    {"svgtype", "/s?n=32;/i/v.svg", "/i/v.svg /s?n=32 > /i/v.svg"},
    {"svgfirst", "/i/v.svg;/s?n=32", "/s?n=32 /i/v.svg > /s?n=32"},
    {"svgico", "/favicon.ico|32x32;/i/v.svg", "/i/v.svg > /i/v.svg"},
    {"plainany", "/favicon.ico|any;/i/v.svg", "/i/v.svg /favicon.ico > /i/v.svg"},
    {"badtype2", "/s?n=32;/i/one.png", "/i/one.png /s?n=32 > /s?n=32"},
    {"gone", "/404/one.png", "/404/one.png > -"},
    {"gonetwo", "/404/one.png|16x16;/s?n=48|48x48", "/404/one.png /s?n=48 > /s?n=48"},
    {"gonegood", "/i/good.png;/404/one.png", "/404/one.png /i/good.png > /i/good.png"},
    {"s1648", "/s?n=16|16x16;/s?n=48|48x48", "/s?n=16 > /s?n=16"},
    {"s16192", "/s?n=16|16x16;/s?n=192|192x192", "/s?n=16 > /s?n=16"},
    {"s1632ico", "/s?n=192|192x192;/favicon.ico|16x16 32x32", "/favicon.ico > /favicon.ico"},
    {"sizelies", "/s?n=16|32x32;/s?n=192|192x192", "/s?n=16 > /s?n=16"},
    {"got16then32", "/k?n=32|32x32;/u?n=16", "/u?n=16 /k?n=32 > /k?n=32"},
    {"got16then48", "/k?n=48|48x48;/u?n=16", "/u?n=16 > /u?n=16"},
    {"got16then16", "/k?n=16|16x16;/u?n=16", "/u?n=16 > /u?n=16"},
    {"got48then32", "/k?n=32|32x32;/u?n=48", "/u?n=48 /k?n=32 > /k?n=32"},
    {"got48then16", "/k?n=16|16x16;/u?n=48", "/u?n=48 /k?n=16 > /k?n=16"},
    {"got48then64", "/k?n=64|64x64;/u?n=48", "/u?n=48 > /u?n=48"},
    {"got64then48", "/k?n=48|48x48;/u?n=64", "/u?n=64 /k?n=48 > /k?n=48"},
    {"got192then16", "/k?n=16|16x16;/u?n=192", "/u?n=192 /k?n=16 > /k?n=16"},
    {"got192then64", "/k?n=64|64x64;/u?n=192", "/u?n=192 /k?n=64 > /k?n=64"},
    {"got32then32", "/k?n=32|32x32;/u?n=32", "/u?n=32 > /u?n=32"},
    {"got24then48", "/k?n=48|48x48;/u?n=24", "/u?n=24 /k?n=48 > /k?n=48"},
    {"got20then16", "/k?n=16|16x16;/u?n=20", "/u?n=20 /k?n=16 > /k?n=16"},
    {"got300then192", "/k?n=192|192x192;/u?n=300", "/u?n=300 /k?n=192 > /k?n=192"},
    {"laddermix",
     "/404/0|any;/404/1|;/404/2|x;/404/3|32x16;/404/4|16x32;/404/5|32x32 16x16;/404/6|16x16 48x48;"
     "/404/7|32x32 64x64;/404/8|32X32;/404/9|032x032;/404/10|32;/404/11|16x16;/404/12|32x32;/404/13|48x48",
     "/404/10 /404/9 /404/5 /404/2 /404/1 /404/0 /404/6 /404/12 /404/8 /404/7 /404/11 /404/13 /404/4 /404/3 > -"},
    // Not a row of the capture: an address two links name is one request.
    {"one address twice", "/i/a.png;/i/b.png;/i/a.png", "/i/a.png /i/b.png > /i/a.png"},
    {"no links", "", "> -"},
};

// The two pages of 34 sizes, every answer a 404, so the whole order shows.
static void ladders(void)
{
    static const int sizes[] = {8, 12, 15, 16, 17, 20, 24, 28, 31, 32, 33, 40, 48, 57, 60, 64, 72,
                                80, 96, 120, 128, 144, 152, 160, 180, 192, 196, 228, 255, 256, 257, 300, 512, 1024};
    static const char want[] =
        "32 16 33 40 48 57 60 64 72 80 96 120 31 17 28 20 24 15 12 8 128 144 152 160 180 192 196 228 255 256 257 300 512 1024 ";
    enum { N = sizeof(sizes) / sizeof(sizes[0]) };
    for (int back = 0; back < 2; back++) {
        char text[N][16], attr[32], got[512];
        yonder_icon_link_t l[N];
        yonder_icon_walk_t w;
        size_t at = 0;
        for (int i = 0; i < N; i++) {
            int c = sizes[back ? N - 1 - i : i];
            snprintf(text[i], sizeof(text[i]), "%d", c);
            snprintf(attr, sizeof(attr), "%dx%d", c, c);
            l[i] = (yonder_icon_link_t){.url = text[i], .mark = yonder_icon_sizes_mark(attr)};
        }
        yonder_icon_walk_begin(&w, l, N, NULL, 0);
        for (const yonder_icon_link_t *k; (k = yonder_icon_walk_next(&w)) != NULL;)
            at += (size_t)snprintf(got + at, sizeof(got) - at, "%s ", k->url);
        check(back ? "ladderback" : "ladder", strcmp(got, want) == 0, got);
    }
}

// The links of a page changed after its load.
static void later(void)
{
    static const struct { const char *name, *first, *then, *is; } rows[] = {
        {"late", "/i/one.png", "/i/two.png", "/i/two.png > /i/two.png"},
        {"lateadd", "/favicon.ico", "/i/two.png", "/i/two.png > /i/two.png"},
        {"lateadd2", "/i/one.png", "/i/one.png;/i/two.png", "/i/two.png > /i/one.png"},
        {"latedrop", "/i/one.png", "", "> /i/one.png"},
        {"latesame", "/i/one.png", "/i/one.png", "> /i/one.png"},
        // Not rows of the capture: a better one replaces it, a missing one does not.
        {"added better", "/i/one.png", "/i/one.png;/s?n=32|32x32", "/s?n=32 > /s?n=32"},
        {"changed to nothing", "/i/one.png", "/404/x", "/404/x > /i/one.png"},
    };
    for (size_t i = 0; i < sizeof(rows) / sizeof(rows[0]); i++) {
        char shown[64] = "", got[256];
        uint32_t mark = 0;
        walk(rows[i].first, shown, sizeof(shown), &mark, got, sizeof(got));
        walk(rows[i].then, shown, sizeof(shown), &mark, got, sizeof(got));
        check(rows[i].name, strcmp(got, rows[i].is) == 0, got);
    }
}

static void rels(void)
{
    static const struct { const char *rel; bool icon; } rows[] = {
        {"icon", true}, {"ICON", true}, {"shortcut icon", true}, {"alternate icon", true},
        {" \ticon\n", true}, {"icon stylesheet", true},
        {"shortcut", false}, {"apple-touch-icon", false}, {"apple-touch-icon-precomposed", false},
        {"mask-icon", false}, {"fluid-icon", false}, {"icons", false}, {"ico", false}, {"", false}, {NULL, false},
    };
    for (size_t i = 0; i < sizeof(rows) / sizeof(rows[0]); i++)
        check("rel", yonder_icon_rel(rows[i].rel) == rows[i].icon, rows[i].rel != NULL ? rows[i].rel : "(none)");
}

static void marks(void)
{
    static const struct { const char *sizes; uint32_t is; } rows[] = {
        {NULL, 1000000}, {"", 1000000}, {"any", 1000000}, {"ANY", 1000000}, {"32x32 any", 1000000},
        {"x", 1000000}, {"32", 1000000}, {"32x", 1000000}, {"x32", 1000000}, {"32x32x", 1000000},
        {"0x0", 1000000}, {"032x32", 1000000}, {"32x032", 1000000}, {"-32x32", 1000000},
        {"32x32", 850000}, {"32X32", 850000}, {" 32x32\t", 850000}, {"bad 32x32", 850000},
        {"16x16", 800000}, {"16x16 32x32", 1000000}, {"32x16", 1}, {"32x16 16x16", 800000},
        {"99999999999999999999x99999999999999999999", 1},
    };
    char got[64];
    for (size_t i = 0; i < sizeof(rows) / sizeof(rows[0]); i++) {
        uint32_t m = yonder_icon_sizes_mark(rows[i].sizes);
        snprintf(got, sizeof(got), "%s: %u", rows[i].sizes != NULL ? rows[i].sizes : "(none)", m);
        check("sizes", m == rows[i].is, got);
    }
    yonder_icon_size_t ico[] = {{16, 16}, {48, 48}, {32, 32}};
    check("an ICO of 16, 48 and 32", yonder_icon_mark(ico, 3) == YONDER_ICON_MARK_FULL, "");
    check("an ICO of 16 and 48", yonder_icon_mark(ico, 2) == yonder_icon_sizes_mark("48x48 16x16"), "");
    check("no picture", yonder_icon_mark(NULL, 0) == 0, "");
    // The captured bounds of a 16 where 32 is wanted, as the mean shows them.
    uint32_t sixteen = yonder_icon_sizes_mark("16x16");
    check("16 comes after 32 and before 33", sixteen < yonder_icon_sizes_mark("32x32") &&
                                                  sixteen > yonder_icon_sizes_mark("33x33"), "");
}

int main(void)
{
    char got[1024];
    for (size_t i = 0; i < sizeof(kRows) / sizeof(kRows[0]); i++) {
        char shown[64] = "";
        uint32_t mark = 0;
        walk(kRows[i].links, shown, sizeof(shown), &mark, got, sizeof(got));
        check(kRows[i].name, strcmp(got, kRows[i].is) == 0, got);
    }
    ladders();
    later();
    rels();
    marks();
    printf("icon: %d checks, %d failed\n", s_checks, s_failed);
    return s_failed != 0;
}
