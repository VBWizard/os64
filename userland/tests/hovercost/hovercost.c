// hovercost — what a pointer move costs libgarb's update: the bits it turns
// on the elements it enters and leaves, a style sheet that reads them, and
// garb_cascade_update. A libgarb without the pointer's bit is timed by
// FOCUS_WITHIN, read through the same gate (cascade.c mark_state).
//
//   hovercost            every row, the best of 5 rounds
//   hovercost N          the best of N rounds (1 to 99)
//
// Two pages. The NAV rows walk a menu bar, 8 menus of 12 items above 300
// paragraphs, item by item. The TOWER rows are the ask's worst shape: two
// chains of 30 nested elements over a leaf, the pointer moving from the one
// leaf to the other, so a move turns the bit on 62 elements, with a sheet
// of about 1,000 readers of the bit at most.
//
// Each line: the bits a move turned, the elements it marked, the time a
// move took (turning the bits included), and what building the cascade
// took. A move whose update is refused builds the cascade again, and that
// is in its time, as it is for a page. It touches only garb's public API,
// so one source times two versions of the library; tools/hovercost_host.sh
// builds it for the host, against any tree.

#include "garb/garb.h"
#include "garb/cascade.h"
#include "html/html.h"
#include "os64/fmt.h"
#include "os64/io.h"
#include "os64/mem.h"
#include "os64/proc.h"
#include "os64/str.h"

#ifdef OS64_HTML_STATE_HOVER
#define BIT          OS64_HTML_STATE_HOVER
#define READS        ":hover"
#else
#define BIT          OS64_HTML_STATE_FOCUS_WITHIN
#define READS        ":focus-within"
#endif
#define DEEP         30
#define PARAGRAPHS   300
#define MENUS        8
#define ITEMS        12
#define PAGE_BYTES   (256u * 1024u)
#define SHEET_BYTES  (64u * 1024u)
#define CHAIN        64
#define STOPS        (MENUS * (ITEMS + 1))

typedef struct { char *text; size_t cap, n; } Text;
static void put(Text *t, const char *s)
{
    size_t n = os64_strlen(s);
    if (t->n + n >= t->cap) return;
    os64_memcpy(t->text + t->n, s, n + 1);
    t->n += n;
}
static Text s_page, s_sheet;
static void start(Text *t, const char *s) { t->n = 0; put(t, s); }
static void paragraphs(const char *cls)
{
    char b[128];
    os64_snprintf(b, sizeof(b), "<p>Some text <b>bold</b> <span%s>more</span></p>", cls);
    for (int i = 0; i < PARAGRAPHS; i++) put(&s_page, b);
}

static os64_html_node_t *by_id(os64_html_node_t *n, const char *id)
{
    if (n->kind == OS64_HTML_ELEMENT) {
        const os64_html_attr_t *a = os64_html_attr(n, "id");
        if (a != NULL && a->value != NULL && os64_streq(a->value, id)) return n;
    }
    for (os64_html_node_t *c = n->first_child; c != NULL; c = c->next) {
        os64_html_node_t *r = by_id(c, id);
        if (r != NULL) return r;
    }
    return NULL;
}

// One page, one sheet, and the places the pointer visits in turn.
typedef struct {
    os64_html_document_t *doc;
    garb_parsed_t sheet;
    garb_sheet_in_t in;
    garb_cascade_t *c;
    os64_html_node_t *stop[STOPS];
    int nstops;
    os64_html_node_t *chain[CHAIN];     // the elements the bit is on
    int nchain;
    int64_t build_us;
} Row;

static garb_cascade_t *cascade(Row *r)
{
    return garb_cascade(&r->in, 1, r->doc, (garb_env_t){.width = 1200, .height = 900});
}
// The bit off what the pointer left and on what it entered; how many moved.
static int move_to(Row *r, os64_html_node_t *to)
{
    os64_html_node_t *now[CHAIN];
    int n = 0;
    for (os64_html_node_t *x = to; x != NULL && x->kind == OS64_HTML_ELEMENT && n < CHAIN; x = x->parent) now[n++] = x;
    int i = r->nchain, j = n;
    while (i > 0 && j > 0 && r->chain[i - 1] == now[j - 1]) { i--; j--; }
    for (int k = 0; k < i; k++) os64_html_set_state(r->doc, r->chain[k], r->chain[k]->state & ~BIT);
    for (int k = 0; k < j; k++) os64_html_set_state(r->doc, now[k], now[k]->state | BIT);
    os64_memcpy(r->chain, now, sizeof(now));
    r->nchain = n;
    return i + j;
}
// The update a move is owed; false for one refused, the cascade built again.
static bool update(Row *r)
{
    if (garb_cascade_update(r->c)) return true;
    garb_cascade_free(r->c);
    r->c = cascade(r);
    return false;
}
static bool row_open(Row *r)
{
    os64_html_options_t opt = os64_html_options_default();
    os64_html_parser_t *p = os64_html_parser_new(&opt);
    if (p == NULL) return false;
    os64_html_parser_feed(p, s_page.text, s_page.n);
    r->doc = os64_html_parser_finish(p);
    if (r->doc == NULL) return false;
    garb_parse_sheet_text(s_sheet.text, s_sheet.n, &r->sheet);
    r->in = (garb_sheet_in_t){.sheet = &r->sheet};
    int64_t t0 = os64_micros();
    r->c = cascade(r);
    r->build_us = os64_micros() - t0;
    return r->c != NULL;
}
// `laps` times over the stops, timed whole: a clock read costs a good part
// of a cheap update. A lap more, untimed, counts what a move marks.
static void row_run(Row *r, const char *label, int laps, int rounds)
{
    int moves = laps * r->nstops;
    int64_t best = INT64_MAX;
    for (int k = 0; k < r->nstops && r->c != NULL; k++) { move_to(r, r->stop[k]); update(r); }
    for (int round = 0; round < rounds && r->c != NULL; round++) {
        int64_t t0 = os64_micros();
        for (int m = 0; m < moves && r->c != NULL; m++) { move_to(r, r->stop[m % r->nstops]); update(r); }
        int64_t us = os64_micros() - t0;
        if (us < best) best = us;
    }
    uint64_t moved = 0, marked = 0, refused = 0;
    for (int k = 0; k < r->nstops && r->c != NULL; k++) {
        moved += (uint64_t)move_to(r, r->stop[k]);
        if (update(r)) marked += garb_cascade_update_marks(r->c).marked;
        else refused++;
    }
    if (r->c == NULL) {
        os64_printf("%-12s no memory for its cascade\n", label);
        return;
    }
    uint64_t tenths = (uint64_t)best * 10 / (uint64_t)moves;
    os64_printf("%-12s %lu.%lu us a move | %lu moved, %lu marked, %lu of %d refused | build %lu us\n", label,
                tenths / 10, tenths % 10, moved / (uint64_t)r->nstops, marked / (uint64_t)r->nstops, refused, r->nstops,
                (uint64_t)r->build_us);
}
static void row_close(Row *r)
{
    garb_cascade_free(r->c);
    garb_free(&r->sheet);
    if (r->doc != NULL) os64_html_document_free(r->doc);
}

static void nav_row(const char *label, const char *css, int rounds)
{
    static Row r;
    char b[128];
    r = (Row){0};
    start(&s_sheet, "p{color:#333} ");
    put(&s_sheet, css);
    start(&s_page, "<!doctype html><html><body><nav id=nav>");
    for (int m = 0; m < MENUS; m++) {
        os64_snprintf(b, sizeof(b), "<ul class=menu id=m%d><li class=title>M%d</li>", m, m);
        put(&s_page, b);
        for (int i = 0; i < ITEMS; i++) {
            os64_snprintf(b, sizeof(b), "<li class=item><a id=a%d_%d href=#>x</a></li>", m, i);
            put(&s_page, b);
        }
        put(&s_page, "</ul>");
    }
    put(&s_page, "</nav><main id=main>");
    paragraphs("");
    put(&s_page, "</main></body></html>");
    if (row_open(&r)) {
        // Every item of a menu, then off the bar.
        for (int m = 0; m < MENUS; m++)
            for (int i = 0; i <= ITEMS; i++) {
                os64_snprintf(b, sizeof(b), "a%d_%d", m, i);
                r.stop[r.nstops++] = by_id(r.doc->document, i < ITEMS ? b : "main");
            }
        row_run(&r, label, 3, rounds);
    } else {
        os64_printf("%-12s no memory for its page\n", label);
    }
    row_close(&r);
}

// `n` readers, `before` N `after`, and `others` more by a class no element
// has, each left of `right`; the towers' elements hold the class kD and
// data-k=kD at depth D, and `extra` classes no rule names.
static void tower_row(const char *label, int n, const char *before, const char *after, const char *right, int others,
                      int extra, int rounds)
{
    static Row r;
    char b[128];
    r = (Row){0};
    start(&s_sheet, "");
    for (int i = 0; i < others; i++) {
        os64_snprintf(b, sizeof(b), ".z%d" READS " %s{color:red}", i, right);
        put(&s_sheet, b);
    }
    for (int i = 0; i < n; i++) {
        os64_snprintf(b, sizeof(b), "%s%d%s" READS " %s{color:red}", before, i, after, right);
        put(&s_sheet, b);
    }
    start(&s_page, "<!doctype html><html><body>");
    for (int t = 0; t < 2; t++) {
        for (int d = 0; d < DEEP; d++) {
            os64_snprintf(b, sizeof(b), "<div data-k=k%d class='k%d", d, d);
            put(&s_page, b);
            for (int e = 0; e < extra; e++) {
                os64_snprintf(b, sizeof(b), " util-%d", e);
                put(&s_page, b);
            }
            put(&s_page, "'>");
        }
        os64_snprintf(b, sizeof(b), "<span class=x id=leaf%d>y</span>", t);
        put(&s_page, b);
        for (int d = 0; d < DEEP; d++) put(&s_page, "</div>");
    }
    paragraphs(" class=x");
    put(&s_page, "</body></html>");
    if (row_open(&r)) {
        r.stop[r.nstops++] = by_id(r.doc->document, "leaf0");
        r.stop[r.nstops++] = by_id(r.doc->document, "leaf1");
        row_run(&r, label, 50, rounds);
    } else {
        os64_printf("%-12s no memory for its page\n", label);
    }
    row_close(&r);
}

int main(int argc, char **argv)
{
    int rounds = 5;
    if (argc > 1) {
        const char *s = argv[1];
        rounds = 0;
        while (*s >= '0' && *s <= '9' && rounds < 100) rounds = rounds * 10 + (*s++ - '0');
        if (argc > 2 || *s != '\0' || rounds < 1 || rounds > 99) {
            os64_printf("usage: hovercost [rounds, 1 to 99]\n");
            return 1;
        }
    }
    s_page = (Text){os64_malloc(PAGE_BYTES), PAGE_BYTES, 0};
    s_sheet = (Text){os64_malloc(SHEET_BYTES), SHEET_BYTES, 0};
    if (s_page.text == NULL || s_sheet.text == NULL) {
        os64_printf("hovercost: no memory for the pages\n");
        return 1;
    }
    nav_row("nav none", ".item{display:none} a{color:blue}", rounds);
    nav_row("nav subject", ".item{display:none} a{color:blue} a" READS "{color:red} .menu" READS "{background:#eee}",
            rounds);
    nav_row("nav child", ".item{display:none} a{color:blue} .menu" READS " > .item{display:block}", rounds);
    nav_row("nav desc", ".item{display:none} a{color:blue} .menu" READS " .item a{color:red}", rounds);
    nav_row("nav root", "html" READS " body{background:#fff}", rounds);
    tower_row("1000 class", 1000, ".k", "", ".x", 0, 0, rounds);
    tower_row("1000 none", 1000, ".q", "", ".x", 0, 0, rounds);
    tower_row("100 class", 100, ".k", "", ".x", 0, 0, rounds);
    tower_row("100 +24", 100, ".k", "", ".x", 0, 24, rounds);
    tower_row("8 class", 8, ".k", "", ".x", 0, 0, rounds);
    tower_row("1000 attr", 1000, "[data-k=k", "]", ".x", 0, 0, rounds);
    tower_row("1000 type", 1000, "div[data-k=k", "]", ".x", 0, 0, rounds);
    tower_row("16 attr", 16, "[data-k=k", "]", ".x", 0, 0, rounds);
    tower_row("17 attr", 17, "[data-k=k", "]", ".x", 0, 0, rounds);
    tower_row("16 no attr", 16, "[data-k=q", "]", ".x", 0, 0, rounds);
    // The ask alone. No element is what the readers reach, so what a mark
    // restyles costs next to nothing and a move is the ask's own time: 16
    // readers to ask; and with them 32 classes to look for among 1,000
    // other readers, the most an ask does.
    tower_row("ask 16", 16, "[data-k=q", "]", ".y", 0, 0, rounds);
    tower_row("ask most", 16, "[data-k=q", "]", ".y", 1000, 31, rounds);
    os64_free(s_page.text);
    os64_free(s_sheet.text);
    return 0;
}
