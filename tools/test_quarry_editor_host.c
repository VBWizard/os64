// Use the application parser, Scribe buffer, workspace and pinned SQLite.
// The host supplies memory and counts help output calls.
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "layout.h"
#include "workbench.h"
#include "workspace.h"
#include "startup.h"
#include <os64/args.h>

static bool no_memory;
void *os64_malloc(size_t n) { return no_memory ? NULL : malloc(n); }
void *os64_realloc(void *p, size_t n) { return no_memory ? NULL : realloc(p, n); }
void os64_free(void *p) { free(p); }
static unsigned prints;
int32_t os64_printf(const char *fmt, ...) { (void)fmt; ++prints; return 0; }
int32_t os64_hprintf(int32_t fd, const char *fmt, ...)
{ (void)fd; (void)fmt; ++prints; return 0; }

#define ARGS(...) q_parse_startup(sizeof((char *[]){"quarry",__VA_ARGS__})/sizeof(char *), \
                                  (char *[]){"quarry",__VA_ARGS__}, &a)
static void arguments(void)
{
    q_startup a;
    assert(!ARGS() && !a.database && !a.script);
    assert(!ARGS("fruit.db") && !strcmp(a.database,"fruit.db") && !a.script);
    assert(!ARGS("a file.SQL") && !strcmp(a.script,"a file.SQL") && !a.database);
    assert(!ARGS("db","seed.sql") && !strcmp(a.database,"db") && !strcmp(a.script,"seed.sql"));
    assert(!ARGS("seed.sql","db") && !strcmp(a.database,"db") && !strcmp(a.script,"seed.sql"));
    assert(!ARGS("--sql=init","-d","data.sql") && !strcmp(a.database,"data.sql") && !strcmp(a.script,"init"));
    assert(!ARGS("--database=fruit","-s","seed") && !strcmp(a.database,"fruit") && !strcmp(a.script,"seed"));
    assert(!ARGS("--","-name.sql") && !strcmp(a.script,"-name.sql"));
    assert(!ARGS("folder.sql/fruit") && a.database && !a.script);
    assert(!prints);
    assert(ARGS("-h") == OS64_ARG_HELP && prints);
    assert(ARGS("--help") == OS64_ARG_HELP);
    assert(ARGS("-s") == OS64_ARG_ERROR);
    assert(ARGS("--bad") == OS64_ARG_ERROR);
    assert(ARGS("a","b") == OS64_ARG_ERROR);
    assert(ARGS("a.sql","--sql=b") == OS64_ARG_ERROR);
    assert(ARGS("") == OS64_ARG_ERROR);
    char path[Q_PATH+1];
    memset(path,'x',Q_PATH);
    path[Q_PATH]=0;
    assert(ARGS(path) == OS64_ARG_ERROR);
    path[Q_PATH-1]=0;
    assert(!ARGS(path));
}

static void expect(sbuf_t *b, const char *want)
{
    char *actual = editor_sql(b, NULL);
    assert(actual && !strcmp(actual,want));
    free(actual);
}

static void drafts(void)
{
    const char *file="drafts.db", *provider="SQLite", *path="/fruit.db";
    const char *query="SELECT 42;\n-- 梨\n";
    q_pad pad={0}, other={0};
    sbuf_t b;
    assert(sbuf_init(&b));
    assert(pad_read(&pad,file,provider,path) && pad.ready && !pad.stored);
    assert(pad_read(&other,file,provider,path));
    assert(recall_sql(&b,query) && b.dirty);
    os64_ui_textview_t selection={.sel=true,.sel_line=1};
    char *selected=editor_sql(&b,&selection);
    assert(selected && !strcmp(selected,"SELECT 42;\n"));
    free(selected);
    assert(pad_write(&pad,file,provider,path,&b) && !b.dirty);
    assert(!strcmp(pad.stored,query));
    assert(recall_sql(&b,"different"));
    assert(!pad_write(&other,file,provider,path,&b) && b.dirty);
    expect(&b,"different");
    pad_release(&other);
    sbuf_free(&b);
    assert(sbuf_init(&b) && pad_read(&pad,file,provider,path));
    assert(pad_restore(&pad,&b,query) && !b.dirty);
    expect(&b,"");
    no_memory=true;
    assert(!pad_restore(&pad,&b,NULL));
    no_memory=false;
    expect(&b,"");
    assert(pad_restore(&pad,&b,"SELECT 42;\n-- 梨") && !b.dirty);
    expect(&b,query);
    assert(recall_sql(&b,"SELECT 43;"));
    no_memory=true;
    assert(!pad_write(&pad,file,provider,path,&b) && b.dirty);
    no_memory=false;
    assert(pad_write(&pad,file,provider,path,&b));
    assert(pad_read(&pad,file,provider,path) && !strcmp(pad.stored,"SELECT 43;"));
    assert(recall_sql(&b,""));
    assert(pad_write(&pad,file,provider,path,&b) && !pad.stored);
    assert(pad_read(&pad,file,provider,path) && !pad.stored);
    assert(recall_sql(&b,"no connection"));
    assert(pad_write(&pad,file,provider,"/",&b));
    assert(pad_read(&pad,file,provider,path) && !pad.stored);
    assert(pad_read(&pad,file,provider,"/") && !strcmp(pad.stored,"no connection"));
    no_memory=true;
    assert(!pad_read(&pad,file,provider,"/") && !pad.ready && !pad.stored);
    no_memory=false;
    assert(!pad_write(&pad,file,provider,"/",&b));
    pad_release(&pad);
    sbuf_free(&b);
}

static void layouts(void)
{
    q_metrics m = {
        .button = {0,166,54,161,180,177,80,116,138,151,130,112,137,90,
                   173,206,135,105,54,81,54,106,144,54,54},
        .control = 54, .line = 38, .document = 53, .bar = 16, .history = 190, .sql = 82
    };
    int min_w, min_h;
    q_minimum(&m, &min_w, &min_h);
    assert(min_w > 760 && min_w <= 980 && min_h > 430 && min_h <= 640);
    const int sizes[][2] = {{760,430},{min_w,min_h},{980,640},{1490,897},{1920,1080}};
    for (size_t i = 0; i < sizeof(sizes)/sizeof(sizes[0]); ++i) {
        int w = sizes[i][0], h = sizes[i][1];
        for (int state = 0; state < 4; ++state) {
            os64_gui_rect_t b[PANE_COUNT] = {0};
            q_arrange(&m, w, h, state&1, state&2, b);
            assert((b[OPEN_DB].y != b[ROLLBACK].y) == (w <= 980));
            assert(b[OBJECTS].h >= 50 && b[RECENT].h >= 50);
            if (h >= min_h) {
                assert(b[QUERY].w >= m.sql);
                assert(b[EDITOR].h >= m.document+4);
                assert(b[TABLE].h >= 2*m.document+22+m.bar);
            }
            for (int j = 1; j < PANE_COUNT; ++j) {
                if (!(state&1) && j == PAD) continue;
                if (!(state&2) && (j == KEEP || j == DISCARD)) continue;
                os64_gui_rect_t a = b[j];
                assert(a.x >= 0 && a.y >= 0 && a.w > 0 && a.h > 0);
                assert(a.x+a.w <= w && a.y+a.h <= h);
                if (j < QUIT && w >= min_w)
                    assert(a.w >= m.button[j] && a.h >= m.control);
                for (int k = j+1; k < PANE_COUNT; ++k) {
                    os64_gui_rect_t other = b[k];
                    assert(a.x+a.w <= other.x || other.x+other.w <= a.x ||
                           a.y+a.h <= other.y || other.y+other.h <= a.y);
                }
            }
        }
    }
}

int main(void)
{
    layouts();
    arguments();
    drafts();
    puts("Quarry layout, startup and scratchpad tests passed");
}
