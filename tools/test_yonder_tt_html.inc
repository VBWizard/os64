/* The pages of tools/tt_captures that ask what a page's markup and
 * scripts do without any Trusted Types policy, each run whole in the page
 * loop (its parser, its script fetches, its timers) and its rows held to
 * Chrome 159's: tt_html_outer.html (outerHTML's setter),
 * tt_html_runscripts.html (the HTMLUnsafe family's `runScripts`),
 * tt_html_prepare.html (a connected script filled later) and
 * tt_html_first.html (the page's first scripts, changed before they run). A
 * row that is not
 * Chrome's is named below, with the row yonder gives. */

typedef struct {
    const char *page, *row;   /* the row's section|name|key */
    bool off;                 /* with the frames switch off alone */
    const char *here;         /* its value here; NULL: no such row */
    const char *why;
} TtHtmlNamed;

static const TtHtmlNamed kTtHtmlNamed[] = {
#include "test_yonder_tt_html_named.inc"
};

static void load_open(const char *html);
static void fload_settle(void);
static void load_drop(void);
static void load_open_first(const char *first);
static void load_open_rest(const char *rest);

/* `text` with its first `from` replaced; freed. */
static char *tt_html_put(char *text, const char *from, const char *to)
{
    char *at = text != NULL ? strstr(text, from) : NULL;
    if (at == NULL) {
        check(false, "tt html: the page has what is replaced");
        return text;
    }
    size_t head = (size_t)(at - text), room = strlen(text) + strlen(to) + 1;
    char *out = malloc(room);
    snprintf(out, room, "%.*s%s%s", (int)head, text, to, at + strlen(from));
    free(text);
    return out;
}

/* The value of the line `<any realm>|row|` among `lines`, NULL without one;
 * `*length` its length. Each line begins with the capture's mode. */
static const char *tt_html_value(const char *lines, const char *row, size_t *length)
{
    size_t n = strlen(row);
    for (const char *at = lines; at != NULL && *at != '\0'; at = strchr(at, '\n') != NULL ? strchr(at, '\n') + 1 : NULL) {
        const char *key = at;
        for (int bars = 0; bars < 2 && *key != '\0' && *key != '\n'; key++) bars += *key == '|';
        if (strncmp(key, row, n) != 0 || key[n] != '|') continue;
        *length = strcspn(key + n + 1, "\n");
        return key + n + 1;
    }
    return NULL;
}

static void tt_html_page(const char *name)
{
    char path[64], label[200], url[96];
    snprintf(path, sizeof(path), "tt_html_%s.html", name);
    char *html = classic_source("tools/tt_captures", path);
    snprintf(path, sizeof(path), "chrome_html_%s.txt", name);
    char *want = classic_source("tools/tt_captures", path);
    char *steps = classic_source("tools/tt_captures", "tt_hand_steps.js");
    char *mark_js = classic_source("tools/tt_captures", "tt_hand_mark.js");
    char *first_js = classic_source("tools/tt_captures", "tt_hand_first.js");
    if (html == NULL || want == NULL || steps == NULL || mark_js == NULL || first_js == NULL) goto done;
    size_t room = strlen(steps) + 256;
    char *inlined = malloc(room);
    snprintf(inlined, room, "<script>%s\nself.fetch=function(u,o){var p=document.createElement('pre');p.id='report';"
             "p.textContent=o.body;document.body.appendChild(p)}</script>", steps);
    html = tt_html_put(html, "<script src=\"tt_hand_steps.js\"></script>", inlined);
    free(inlined);
    html = tt_html_put(html, "hold.src = ", "hold.title = ");
    snprintf(url, sizeof(url), "http://127.0.0.1:8811/none/tt_html_%s.html", name);
    fake_fetch_reset();
    fake_answer("GET", "http://127.0.0.1:8811/none/tt_hand_mark.js", 200, MODULE_JS, mark_js);
    loop_asked = loop_final = url;
    load_open(html);
    loop_asked = loop_final = NULL;
    /* Half a minute of the page's clock is more than its steps take. */
    for (int i = 0; i < 6000 && probe_id("report") == NULL; i++) {
        fload_settle();
        while (script_land("tt_hand_mark.js", mark_js) || script_land("tt_hand_mark.js?2", mark_js) ||
               script_land("tt_hand_mark.js?3", mark_js) || request_land("tt_hand_mark.js") ||
               script_land("tt_hand_first.js?1", first_js) || script_land("tt_hand_first.js?2", first_js) ||
               script_land("tt_hand_first.js?3", first_js) || script_land("tt_hand_first.js?again", first_js))
            fload_settle();
        now_ms += 5;
        script_turn();
    }
    char *got = strdup(probe_text_of("report"));
    snprintf(label, sizeof(label), "tt html %s: the page ran to its end", name);
    check(strstr(got, "DONE") != NULL, label);
    unsigned same = 0, named = 0, bad = 0;
    bool met[sizeof(kTtHtmlNamed) / sizeof(kTtHtmlNamed[0])] = {0};
    for (int side = 0; side < 2; side++) {
        const char *lines = side == 0 ? want : got, *other = side == 0 ? got : want;
        for (const char *at = lines; at != NULL && *at != '\0';
             at = strchr(at, '\n') != NULL ? strchr(at, '\n') + 1 : NULL) {
            size_t length = strcspn(at, "\n"), n = 0, m = 0, bars = 0, from = 0;
            char row[400];
            for (; n < length && bars < 5; n++) if (at[n] == '|' && ++bars == 2) from = n + 1;
            if (bars < 5 || n - from > sizeof(row)) continue;
            snprintf(row, sizeof(row), "%.*s", (int)(n - 1 - from), at + from);
            const char *value = at + n, *mate = tt_html_value(other, row, &m);
            if (side == 1 && mate != NULL) continue;
            if (mate != NULL && m == length - n && memcmp(value, mate, m) == 0) {
                same++;
                continue;
            }
            const char *here = side == 0 ? mate : value;
            size_t here_length = side == 0 ? m : length - n;
            bool said = false;
            for (size_t i = 0; i < sizeof(met) / sizeof(met[0]); i++) {
                const TtHtmlNamed *d = &kTtHtmlNamed[i];
                if (strcmp(d->page, name) != 0 || strcmp(d->row, row) != 0 || (d->off && s_frames_switch)) continue;
                if (d->here == NULL ? here != NULL
                                    : here == NULL || strlen(d->here) != here_length || memcmp(d->here, here, here_length) != 0)
                    continue;
                met[i] = said = true;
            }
            if (said) {
                named++;
                continue;
            }
            bad++;
            fprintf(stderr, "tt html %s: %s\n  chrome %.*s\n  here   %.*s\n", name, row,
                    side == 0 ? (int)(length - n) : 6, side == 0 ? value : "(none)",
                    here != NULL ? (int)here_length : 6, here != NULL ? here : "(none)");
        }
    }
    for (size_t i = 0; i < sizeof(met) / sizeof(met[0]); i++)
        if (strcmp(kTtHtmlNamed[i].page, name) == 0 && !(kTtHtmlNamed[i].off && s_frames_switch) && !met[i]) {
            bad++;
            fprintf(stderr, "tt html %s: a difference named is not met: %s\n", name, kTtHtmlNamed[i].row);
        }
    printf("tt html %s: %u rows as Chrome's, %u named differences, %u neither\n", name, same, named, bad);
    snprintf(label, sizeof(label), "tt html %s: every row is Chrome's or named", name);
    check(bad == 0 && same > 0, label);
    free(got);
    load_drop();
done:
    free(html);
    free(want);
    free(steps);
    free(mark_js);
    free(first_js);
}

/* A script the page's parser is still reading is the parser's: what a
 * script puts into it meanwhile prepares nothing, and it runs once, whole,
 * at its end. */
static void tt_html_unfinished(void)
{
    static const char *const kFill[] = {"b.append(document.createComment('c'))", "b.src='never.js';b.removeAttribute('src')",
                                        "document.body.prepend(b)"};
    for (size_t i = 0; i < sizeof(kFill) / sizeof(kFill[0]); i++) {
        char first[400];
        snprintf(first, sizeof(first), "<p id=out>-</p><script>self.runs=0;setTimeout(function(){var b=document.getElementById('b');"
                 "%s;self.filled=runs+b.text},0)</script><script id=b>self.x=1;", kFill[i]);
        load_open_first(first);
        fload_settle();
        load_open_rest("runs++;self.y=2</script><script>document.getElementById('out').textContent="
                       "[runs,x,y,filled].join()</script>");
        fload_settle();
        check(probe_text_is("out", "1,1,2,0self.x=1;"), "tt html: a script still being read is not prepared by what fills it");
        if (!probe_text_is("out", "1,1,2,0self.x=1;")) fprintf(stderr, "  %s: %s\n", kFill[i], probe_text_of("out"));
        load_drop();
    }
    /* One the page ends inside of is run by nothing, moved or filled; its
     * clone is a script like another. */
    load_open("<p id=out>-</p><div id=h></div><script>self.log=[];function fill(){var z=document.getElementById('z');"
              "h.append(z);z.append(';log.push(\"t\")');z.src='never.js';z.removeAttribute('src');var n=log.length;"
              "h.append(z.cloneNode(true));document.getElementById('out').textContent=n+'|'+log.join()}</script>"
              "<script id=z>log.push('u')");
    fload_settle();
    check(frames_js("fill()") && probe_text_is("out", "0|u,t") && nscript_jobs == 0,
          "tt html: a script the page ends inside of runs only as its clone");
    if (!probe_text_is("out", "0|u,t")) fprintf(stderr, "  %s\n", probe_text_of("out"));
    load_drop();
}

/* An empty script the page's parser made and passed by: text appended after
 * the parse runs it once, a `src` set after the parse fetches and runs it
 * once, and neither happens to one the fragment parser made. The parse ends
 * without waiting for the empty ones, and the record has no line for them. */
static void tt_html_passed_by(void)
{
    load_open("<p id=out>-</p><script id=a></script><script id=b></script><div id=h></div>"
              "<script>self.log=[];var h=document.getElementById('h');h.innerHTML='<script id=c><\\/script><script id=d><\\/script>';"
              "function get(i){return document.getElementById(i)}"
              "function say(){get('out').textContent=log.join()}"
              "function fill(){for(var i=0;i<2;i++){get('a').append('log.push(\"a\");');get('b').src='late.js?b';"
              "get('c').append('log.push(\"c\");');get('d').src='late.js?d'}say()}</script>");
    fload_settle();
    check(nscript_jobs == 0 && g.page.tree != NULL, "tt html: a page with empty scripts is read to its end, nothing asked for");
    check(frames_js("fill()") && probe_text_is("out", "a"), "tt html: text put into a parsed empty script runs it once, at once");
    check(nscript_jobs == 1, "tt html: a src given a parsed empty script is asked for once, and a fragment's not at all");
    check(script_land("late.js?b", "log.push('b');"), "tt html: the src that is asked for is the parsed one's");
    fload_settle();
    check(frames_js("fill()") && probe_text_is("out", "a,b") && nscript_jobs == 0,
          "tt html: the src ran once, and filling them all again runs and asks for nothing");
    if (!probe_text_is("out", "a,b")) fprintf(stderr, "  %s\n", probe_text_of("out"));
    load_drop();
}

static void tt_html_cases(void)
{
    bool had_ranges = s_ranges, had_shadow = s_shadow_dom;
    s_ranges = s_shadow_dom = true;
    tt_html_page("outer");
    tt_html_page("runscripts");
    tt_html_page("prepare");
    tt_html_page("first");
    tt_html_unfinished();
    tt_html_passed_by();
    s_ranges = had_ranges;
    s_shadow_dom = had_shadow;
}
