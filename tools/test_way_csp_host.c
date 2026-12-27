// test_way_csp_host.c — a document's Trusted Types policies (way/csp.h) on
// the host, under the sanitizers.
//
// First CHROME'S ROWS: tools/tt_captures/tt_hand_policies.html loads a frame
// for each of its header cases and asks it to make thirteen policies, set an
// innerHTML and eval. Here each case's headers are heard and the same
// questions put to the list, and the answers written as the capture writes
// them: which names are made, and every violation event with its order, its
// disposition and its policy's text. Then the grammar's edges Chrome was not
// asked about one by one, the bounds, a closed list, a list handed on, and
// the lines a head can hold cut at every byte, each heard from a buffer of
// exactly its own length. Last, every allocation refused in turn.

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "way/csp.h"

static int checks, failures;
static size_t allocations, fail_at, live;

void *os64_malloc(size_t size)
{
    if (++allocations == fail_at) return NULL;
    void *at = malloc(size != 0 ? size : 1);
    if (at != NULL) live++;
    return at;
}

void os64_free(void *at)
{
    if (at != NULL) live--;
    free(at);
}

void *os64_memcpy(void *to, const void *from, size_t n) { return memcpy(to, from, n); }
void *os64_memmove(void *to, const void *from, size_t n) { return memmove(to, from, n); }
int os64_memcmp(const void *a, const void *b, size_t n) { return memcmp(a, b, n); }

static void expect(bool ok, const char *name, const char *more)
{
    checks++;
    if (ok) return;
    failures++;
    fprintf(stderr, "FAIL: %s%s%s\n", name, more != NULL ? ": " : "", more != NULL ? more : "");
}

#define CSP "Content-Security-Policy"
#define RO "Content-Security-Policy-Report-Only"

// The value from a buffer of exactly its length, so a read past it is ASan's.
static way_csp_list_t *hear(way_csp_list_t *list, const char *name, const char *value, size_t length)
{
    char *exact = malloc(length != 0 ? length : 1);
    memcpy(exact, value, length);
    list = way_csp_hear(list, name, strlen(name), exact, length);
    free(exact);
    return list;
}

static way_csp_list_t *heard(const char *value) { return hear(NULL, CSP, value, strlen(value)); }

static way_csp_list_t *meta(way_csp_list_t *list, const char *value, size_t length)
{
    char *exact = malloc(length != 0 ? length : 1);
    memcpy(exact, value, length);
    list = way_csp_meta(list, exact, length);
    free(exact);
    return list;
}

static size_t count(const way_csp_list_t *list)
{
    way_csp_policy_t p;
    size_t n = 0;
    while (way_csp_at(list, n, &p)) n++;
    return n;
}

// Whether every policy of the one line admits `name`.
static bool admits(const char *value, const char *name, bool taken)
{
    way_csp_list_t *list = heard(value);
    way_csp_policy_t p;
    bool all = true;
    for (size_t i = 0; way_csp_at(list, i, &p); i++) all = all && way_csp_name(&p, name, strlen(name), taken);
    way_csp_release(list);
    return all;
}

static bool requires(const char *value)
{
    way_csp_list_t *list = heard(value);
    bool yes = way_csp_requires(list);
    way_csp_release(list);
    return yes;
}

// ── Chrome's rows ───────────────────────────────────────────────────────

#define T "trusted-types "
#define R "require-trusted-types-for "
typedef struct {
    const char *name, *enforce[2], *report;
} Case;

// tt_hand_policies.html's H.
static const Case kCases[] = {
    {"no policy", {0}, 0},
    {"names", {T "one two"}, 0},
    {"names, any whitespace", {T "  one\ttwo  "}, 0},
    {"directive name upper case", {"TRUSTED-TYPES one"}, 0},
    {"directive name mixed, require", {"Require-Trusted-Types-For 'script'"}, 0},
    {"names keep their case", {T "One"}, 0},
    {"no value", {"trusted-types"}, 0},
    {"'none'", {T "'none'"}, 0},
    {"'NONE'", {T "'NONE'"}, 0},
    {"'none' and a name", {T "'none' one"}, 0},
    {"a name and 'none'", {T "one 'none'"}, 0},
    {"'none' and 'allow-duplicates'", {T "'none' 'allow-duplicates'"}, 0},
    {"star", {T "*"}, 0},
    {"star and none", {T "* 'none'"}, 0},
    {"star and dups", {T "* 'allow-duplicates'"}, 0},
    {"'allow-duplicates' and a name", {T "'allow-duplicates' one"}, 0},
    {"'ALLOW-DUPLICATES' and a name", {T "'ALLOW-DUPLICATES' one"}, 0},
    {"'allow-duplicates' alone", {T "'allow-duplicates'"}, 0},
    {"an unknown keyword and a name", {T "'foo' one"}, 0},
    {"a name outside the grammar", {T "one a!b two"}, 0},
    {"the grammar's punctuation", {T "a-b#c=d_e/f@g.h%i"}, 0},
    {"a non-ASCII name", {T "caf\xe9 one"}, 0}, // the page's own encoding of it on the wire
    {"first of two directives", {T "one; trusted-types two"}, 0},
    {"two policies on one line", {T "one, " T "one two"}, 0},
    {"two lines", {T "one two", T "two"}, 0},
    {"empty policies", {", ;; ," T "one"}, 0},
    {"require", {R "'script'"}, 0},
    {"require, SCRIPT", {R "'SCRIPT'"}, 0},
    {"require, no quotes", {R "script"}, 0},
    {"require, no value", {"require-trusted-types-for"}, 0},
    {"require, unknown", {R "'style'"}, 0},
    {"require, unknown and script", {R "'style' 'script'"}, 0},
    {"require, wildcard", {R "*"}, 0},
    {"require, first of two", {R "'style'; " R "'script'"}, 0},
    {"require twice", {R "'script'", R "'script'"}, 0},
    {"require and names", {R "'script'; " T "one"}, 0},
    {"originalPolicy's whitespace", {"  " R "  'script' ;  " T "one ; img-src \t* ;; "}, 0},
    {"script-src with no unsafe-eval, and require", {"script-src 'unsafe-inline' 'self'; " R "'script'"}, 0},
    {"script-src 'trusted-types-eval', and require",
     {"script-src 'unsafe-inline' 'self' 'trusted-types-eval'; " R "'script'"}, 0},
    {"script-src 'trusted-types-eval' alone", {"script-src 'unsafe-inline' 'self' 'trusted-types-eval'"}, 0},
    {"sandbox and require", {"sandbox allow-scripts allow-same-origin; " R "'script'"}, 0},
    {"report-only names", {0}, T "one"},
    {"report-only require", {0}, R "'script'"},
    {"enforce and report-only require", {R "'script'"}, R "'script'"},
    {"enforce names, report-only other names", {T "one two"}, T "two"},
    {"a report-only require sent before an enforced one", {0}, R "'script'"},
    {"report-only and enforced lines in turn", {0}, T "one"},
    {"a report-only require, and a meta that requires", {0}, R "'script'"},
};
// What some of them are sent after those lines, an "RO:" one report-only,
// and the frame's own <meta>.
static const struct {
    const char *name, *lines[3], *meta;
} kAfter[] = {
    {"a report-only require sent before an enforced one", {R "'script'"}, 0},
    {"report-only and enforced lines in turn", {T "two", "RO:" T "three", R "'script'"}, 0},
    {"a report-only require, and a meta that requires", {0}, R "'script'"},
};
#define CASES (sizeof(kCases) / sizeof(kCases[0]))

// tt_hand_policies_f.html's names, in its order: `one` is asked for twice.
static const char *const kNames[] = {"one", "one", "two", "three", "One", "a!b", "a-b#c=d_e/f@g.h%i", "caf\xc3\xa9",
                                     "", "none", "'none'", "*", "default"};
#define NAMES (sizeof(kNames) / sizeof(kNames[0]))

static char s_text[1 << 16];
static size_t s_length;

static void put(const char *text, size_t length)
{
    if (length >= sizeof(s_text) - s_length) abort();
    memcpy(s_text + s_length, text, length);
    s_text[s_length += length] = '\0';
}
static void puts_(const char *text) { put(text, strlen(text)); }

static void event(const way_csp_policy_t *p, const char *directive, const char *sample)
{
    puts_(p->enforce ? "event enforce " : "event report ");
    puts_(directive);
    puts_(" sample=");
    puts_(sample);
    puts_(" policy=[");
    put(p->text, p->text_len);
    puts_("]\n");
}

// What the frame says of its list: a line of names, then its events.
static void ask(const way_csp_list_t *list, bool script_src)
{
    static char events[1 << 16];
    bool made[NAMES] = {false};
    way_csp_policy_t p;
    s_length = 0;
    s_text[0] = '\0';
    for (size_t i = 0; i < NAMES; i++) {
        bool taken = false, refused = false;
        for (size_t k = 0; k < i; k++) taken = taken || (made[k] && strcmp(kNames[k], kNames[i]) == 0);
        for (size_t k = 0; way_csp_at(list, k, &p); k++) {
            if (way_csp_name(&p, kNames[i], strlen(kNames[i]), taken)) continue;
            event(&p, "trusted-types", kNames[i]);
            refused = refused || p.enforce;
        }
        made[i] = !refused;
    }
    bool any = false;
    static const char *const kSamples[] = {"Element innerHTML\\pq", "eval\\p1"};
    for (size_t s = 0; s < 2; s++)
        for (size_t k = 0; way_csp_at(list, k, &p); k++)
            if (p.requires) {
                any = true;
                if (s == 0 || !script_src) event(&p, "require-trusted-types-for", kSamples[s]);
            }
    expect(any == way_csp_requires(list), "way_csp_requires is any policy's requires", NULL);
    memcpy(events, s_text, s_length + 1);
    s_length = 0;
    for (size_t i = 0; i < NAMES; i++) {
        puts_(i != 0 ? ", \"" : "\"");
        puts_(kNames[i]);
        puts_(made[i] ? "\" made" : "\" TypeError");
    }
    puts_("\n");
    puts_(events);
}

// The rows of one case: its names, then its events. The frame's innerHTML
// and eval are read from the events they raised. A script-src judges eval by
// itself, so a case with one is held to its innerHTML's alone.
static size_t rows_of(const char *file, const Case *c, char *out, size_t cap)
{
    static const char kInner[] = "event enforce require-trusted-types-for sample=Element innerHTML";
    char start[200];
    size_t used = 0, rows = 0;
    int head = snprintf(start, sizeof(start), "hand|policies|header|%s|", c->name);
    bool script_src = strncmp(c->name, "script-src", 10) == 0;
    out[0] = '\0';
    for (const char *at = file; at != NULL && *at != '\0'; at = strchr(at, '\n') != NULL ? strchr(at, '\n') + 1 : NULL) {
        size_t length = strcspn(at, "\n");
        if (length < (size_t)head || strncmp(at, start, (size_t)head) != 0) continue;
        const char *row = at + head;
        bool names = row[0] == '0' && row[1] == '|';
        row = strchr(row, '|') + 1;
        length -= (size_t)(row - at);
        rows++;
        if (!names && strncmp(row, "event ", 6) != 0) continue;
        if (!names && script_src && strncmp(row, kInner, sizeof(kInner) - 1) != 0) continue;
        if (used + length + 2 > cap) abort();
        memcpy(out + used, row, length);
        used += length;
        out[used++] = '\n';
        out[used] = '\0';
    }
    return rows;
}

static void chrome_rows(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (f == NULL) {
        expect(false, "the capture opens", path);
        return;
    }
    static char file[1 << 20], want[1 << 16];
    size_t got = fread(file, 1, sizeof(file) - 1, f);
    fclose(f);
    file[got] = '\0';
    size_t rows = 0, all = 0;
    for (const char *at = file; (at = strstr(at, "hand|policies|header|")) != NULL; at++) all++;
    for (size_t i = 0; i < CASES; i++) {
        const Case *c = &kCases[i];
        way_csp_list_t *list = NULL;
        for (size_t k = 0; k < 2 && c->enforce[k] != NULL; k++) list = hear(list, CSP, c->enforce[k], strlen(c->enforce[k]));
        if (c->report != NULL) list = hear(list, RO, c->report, strlen(c->report));
        for (size_t a = 0; a < sizeof(kAfter) / sizeof(kAfter[0]); a++) {
            if (strcmp(kAfter[a].name, c->name) != 0) continue;
            for (size_t k = 0; k < 3 && kAfter[a].lines[k] != NULL; k++) {
                bool report = strncmp(kAfter[a].lines[k], "RO:", 3) == 0;
                const char *line = kAfter[a].lines[k] + (report ? 3 : 0);
                list = hear(list, report ? RO : CSP, line, strlen(line));
            }
            if (kAfter[a].meta != NULL) list = meta(list, kAfter[a].meta, strlen(kAfter[a].meta));
        }
        size_t of = rows_of(file, c, want, sizeof(want));
        rows += of;
        ask(list, strncmp(c->name, "script-src", 10) == 0);
        expect(of != 0 && strcmp(s_text, want) == 0, "as Chrome 159 answers", c->name);
        if (strcmp(s_text, want) != 0) fprintf(stderr, "--- Chrome\n%s--- here\n%s", want, s_text);
        way_csp_release(list);
    }
    expect(rows == all && all != 0, "every header row of the capture belongs to a case here", NULL);
    printf("way csp: %zu cases, %zu rows of Chrome's\n", CASES, rows);
}

// ── The grammar ─────────────────────────────────────────────────────────

static void grammar(void)
{
    // Which lines are heard.
    static const struct {
        const char *name;
        bool counts;
    } kLines[] = {{CSP, true}, {"content-SECURITY-policy", true}, {RO, true}, {"Content-Security-Polic", false},
                  {"Content-Security-Policy ", false}, {"X-Content-Security-Policy", false}, {"", false},
                  {"Content-Security-Policy-Report-Onl", false}};
    for (size_t i = 0; i < sizeof(kLines) / sizeof(kLines[0]); i++) {
        way_csp_list_t *list = hear(NULL, kLines[i].name, "trusted-types", 13);
        expect((list != NULL) == kLines[i].counts, "a line's name", kLines[i].name);
        way_csp_policy_t p;
        if (list != NULL) {
            expect(way_csp_at(list, 0, &p) && p.enforce == (strlen(kLines[i].name) == strlen(CSP)), "its disposition",
                   kLines[i].name);
            expect(!way_csp_at(list, 1, &p), "and nothing after it", kLines[i].name);
        }
        way_csp_release(list);
    }
    expect(way_csp_hear(NULL, NULL, 0, "trusted-types", 13) == NULL, "a line with no name", NULL);
    // Which policies are kept: those that name one of the two directives.
    static const struct {
        const char *value;
        size_t kept;
    } kKept[] = {{"", 0}, {",", 0}, {" ; ;", 0}, {"img-src *", 0}, {"img-src *, script-src 'self'", 0},
                 {"trusted-typesx", 0}, {"xtrusted-types", 0}, {"trusted-types:", 0},
                 {"trusted-types", 1}, {"img-src *; trusted-types", 1}, {"trusted-types,", 1},
                 {R "'style'", 1}, {"img-src *, trusted-types, default-src x, trusted-types a", 2},
                 {"img-src trusted-types", 0}, {"trusted\vtypes", 0}, {"trusted-types\vone", 0}, {"\ftrusted-types\none", 1}};
    for (size_t i = 0; i < sizeof(kKept) / sizeof(kKept[0]); i++) {
        way_csp_list_t *list = heard(kKept[i].value);
        expect(count(list) == kKept[i].kept && (list == NULL) == (kKept[i].kept == 0), "policies kept", kKept[i].value);
        way_csp_release(list);
    }
    // A name, and a token.
    expect(admits(T "a", "a", false) && !admits(T "a", "A", false) && !admits(T "a", "aa", false) &&
               !admits(T "aa", "a", false) && !admits(T "a", "", false) && !admits(T "a", "a", true),
           "a name is whole, keeps its case, and is made once", NULL);
    expect(admits(T "b a", "a", false) && admits(T "a\fb", "b", false) && admits(T "a\rb\n", "b", false),
           "any of a value's tokens, split at any whitespace", NULL);
    static const char kIn[] = "AZaz09-#=_/@.%", kOut[] = "!\"$&'()*+,:;<>?[\\]^`{|}~ \t\v";
    for (const char *c = kIn; *c != '\0'; c++) {
        char name[] = {*c, '\0'}, value[] = "trusted-types x x";
        value[14] = *c;
        expect(admits(T "*", name, false) && admits(value, name, false), "a character the grammar has", name);
    }
    for (const char *c = kOut; *c != '\0'; c++) {
        char name[] = {*c, '\0'}, value[] = "trusted-types x x";
        if (*c != ',' && *c != ';' && *c != '*') value[14] = *c;
        expect(!admits(T "*", name, false) && !admits(value, name, false), "a character the grammar lacks", name);
    }
    expect(!admits(T "*", "a\x80", false) && admits(T "*", "", false) && !admits(T "**", "a", false),
           "`*` admits a name the grammar has and the empty one, and only as a whole token", NULL);
    expect(admits(T "a 'allow-duplicates'", "a", true) && admits(T "'Allow-Duplicates' a", "a", true) &&
               !admits(T "a allow-duplicates", "a", true) && !admits(T "a 'allow-duplicates", "a", true),
           "'allow-duplicates' wherever it stands, quoted, in any case", NULL);
    expect(admits(R "'script'", "any!", true) && admits(T "a, " R "'script'", "a", false) &&
               !admits(T "a, " T "b", "a", false),
           "a policy with no trusted-types says nothing of names, and each that has one is asked", NULL);
    expect(admits(T "a; trusted-types", "a", false) && !admits("trusted-types; " T "a", "a", false),
           "the first trusted-types is the one", NULL);
    // What a directive skipped for its bytes leaves, and what it does not.
    expect(!requires(R "'script' \x80") && requires(R "'style' \x80; " R "'script'") &&
               admits(T "\xc3\xa9; " T "a", "a", false) && !admits(T "\xc3\xa9; " T "a", "b", false) &&
               requires("img-src \xff; " R "'script'"),
           "a directive with a byte past ASCII is as if it were not there, and it alone", NULL);
    expect(requires(R "'script'") && !requires(R "'Script'") && !requires(R "'script'x") && !requires(R "x'script'") &&
               !requires(R "'scrip'") && requires(R "a\t'script'\fb") && !requires("require-trusted-types-for'script'"),
           "'script', whole and as it is spelled", NULL);
    // A text is the policy's own, and its names are in it.
    way_csp_list_t *list = heard("x-src a, \t img-src b;  trusted-types  a  b ; font-src c \t, trusted-types");
    way_csp_policy_t p;
    static const char kText[] = "img-src b;  trusted-types  a  b ; font-src c";
    expect(way_csp_at(list, 0, &p) && p.text_len == sizeof(kText) - 1 && memcmp(p.text, kText, p.text_len) == 0 &&
               p.names == p.text + 27 && p.names_len == 4 && p.limits && !p.requires,
           "a policy's text is trimmed and otherwise as sent", NULL);
    expect(way_csp_at(list, 1, &p) && p.text_len == 13 && p.names_len == 0 && p.limits, "the next one's", NULL);
    way_csp_release(list);
}

// ── Lists: adding, handing on, closing ──────────────────────────────────

static bool is_closed(const way_csp_list_t *list, size_t before)
{
    way_csp_policy_t p;
    return count(list) == before + 1 && way_csp_at(list, before, &p) && p.text_len == 0 && p.enforce && p.requires && p.limits &&
        !way_csp_name(&p, "a", 1, false) && !way_csp_name(&p, "", 0, false) && way_csp_requires(list);
}

static char *repeated(const char *start, char fill, size_t length)
{
    char *text = malloc(length + 1);
    memset(text, fill, length);
    memcpy(text, start, strlen(start));
    text[length] = '\0';
    return text;
}

static void lists(void)
{
    way_csp_list_t *first = heard(T "one"), *kept = way_csp_hold(first);
    way_csp_list_t *second = meta(first, R "'script'", 34);
    expect(second != kept && count(second) == 2 && count(kept) == 1 && !way_csp_requires(kept) && way_csp_requires(second),
           "a policy heard makes another list, and the one handed on stays", NULL);
    expect(hear(second, CSP, "img-src *", 9) == second && meta(second, "", 0) == second &&
               way_csp_meta(second, NULL, 0) == second && hear(second, "Server", "trusted-types", 13) == second,
           "one that adds nothing makes none", NULL);
    way_csp_list_t *copy = NULL;
    expect(way_csp_copy(second, &copy) && copy != second && count(copy) == 2, "a copy is another list", NULL);
    way_csp_policy_t a, b;
    for (size_t i = 0; i < 2; i++)
        expect(way_csp_at(second, i, &a) && way_csp_at(copy, i, &b) && a.text != b.text && a.text_len == b.text_len &&
                   memcmp(a.text, b.text, a.text_len) == 0 && a.requires == b.requires && a.limits == b.limits &&
                   a.enforce == b.enforce && (!a.limits || a.names - a.text == b.names - b.text) && a.names_len == b.names_len,
               "with the same policies, none of its bytes the first's", NULL);
    way_csp_release(copy);
    way_csp_release(second);
    way_csp_release(kept);
    expect(way_csp_copy(NULL, &copy) && copy == NULL && way_csp_hold(NULL) == NULL && !way_csp_requires(NULL) &&
               count(NULL) == 0, "no list: nothing to copy, hold or ask", NULL);
    way_csp_release(NULL);
    expect(live == 0, "every list is freed with its last hold", NULL);

    // A line the HTTP layer could not keep.
    way_csp_list_t *list = way_csp_hear(NULL, RO, strlen(RO), NULL, 0);
    expect(list == NULL, "an unread report-only line is ignored", NULL);
    list = way_csp_hear(heard(T "one"), CSP, strlen(CSP), NULL, 0);
    expect(is_closed(list, 1), "an unread enforced line closes the list, whose policies stay", NULL);
    expect(way_csp_hear(list, CSP, strlen(CSP), NULL, 0) == list && hear(list, CSP, T "two", 17) == list &&
               meta(list, T "two", 17) == list && is_closed(list, 1),
           "a closed list hears nothing more", NULL);
    expect(way_csp_copy(list, &copy) && copy != list && is_closed(copy, 1), "its copy is closed", NULL);
    way_csp_release(copy);
    way_csp_release(list);

    // <meta>'s bound: the text of the policies kept, whole document over.
    char *half = repeated("trusted-types ", 'a', WAY_CSP_META_MAX / 2), *other = repeated("img-src ", 'b', WAY_CSP_META_MAX * 2);
    list = meta(NULL, half, WAY_CSP_META_MAX / 2);
    for (int i = 0; i < 4; i++) list = meta(list, other, WAY_CSP_META_MAX * 2);
    list = hear(list, CSP, half, WAY_CSP_META_MAX / 2);
    list = meta(list, half, WAY_CSP_META_MAX / 2);
    expect(count(list) == 3, "64 KiB of kept <meta> text fits, whatever else metas and headers held", NULL);
    list = meta(list, "img-src *", 9);
    expect(count(list) == 3, "a meta that asks for neither directive never closes it", NULL);
    kept = way_csp_hold(list);
    list = meta(list, "trusted-types", 13);
    expect(is_closed(list, 3) && count(kept) == 3, "a policy past it closes the list, and not the one handed on", NULL);
    way_csp_release(list);
    way_csp_release(kept);
    list = meta(NULL, half, WAY_CSP_META_MAX / 2);
    way_csp_list_t *wide = NULL;
    char *over = repeated("trusted-types ", 'a', WAY_CSP_META_MAX / 2 + 1);
    wide = meta(way_csp_hold(list), over, WAY_CSP_META_MAX / 2 + 1);
    expect(is_closed(wide, 1), "one byte past it does", NULL);
    way_csp_release(wide);
    wide = hear(NULL, CSP, other, WAY_CSP_META_MAX * 2);
    way_csp_release(wide);
    expect(wide == NULL, "a header's long policy that asks for neither is passed by", NULL);
    char *sent = repeated("trusted-types ", 'a', WAY_CSP_META_MAX * 2);
    wide = hear(NULL, CSP, sent, WAY_CSP_META_MAX * 2);
    way_csp_policy_t whole;
    expect(count(wide) == 1 && way_csp_at(wide, 0, &whole) && whole.text_len == WAY_CSP_META_MAX * 2,
           "the bound is not a header's: its policy is kept whole at twice that", NULL);
    way_csp_release(wide);
    free(sent);
    way_csp_release(list);
    free(half);
    free(other);
    free(over);
    expect(live == 0, "and all of it is freed", NULL);
}

// Every prefix of a line that uses every rule: what is heard is a list whose
// spans lie in it.
static void prefixes(void)
{
    static const char kLine[] = " img-src *;; Trusted-Types a-b  * 'allow-duplicates' caf ; TRUSTED-TYPES x ,, "
                                R " 'x' 'script' ;\t, " T "\xc3\xa9 q; " T "'none',";
    for (size_t n = 0; n < sizeof(kLine); n++) {
        way_csp_list_t *list = hear(NULL, CSP, kLine, n);
        way_csp_policy_t p;
        for (size_t i = 0; way_csp_at(list, i, &p); i++) {
            char *text = malloc(p.text_len + 1);
            memcpy(text, p.text, p.text_len);
            text[p.text_len] = '\0';
            expect(p.text_len != 0 && strstr(kLine, text) != NULL &&
                       (!p.limits || (p.names >= p.text && p.names + p.names_len <= p.text + p.text_len)), "a prefix's policy is a piece of the line", text);
            (void)way_csp_name(&p, "a-b", 3, true);
            free(text);
        }
        expect(count(list) <= 3, "and there are no more than the line has", NULL);
        way_csp_release(list);
    }
    expect(live == 0, "a prefix's list is freed", NULL);
}

static void refused_allocations(void)
{
    size_t met = 0;
    for (size_t at = 1;; at++) {
        allocations = 0;
        fail_at = at;
        way_csp_list_t *list = heard(T "one");
        bool lost = allocations >= at;
        expect(lost ? is_closed(list, 0) : count(list) == 1, "no memory for the first list: closed", NULL);
        way_csp_list_t *before = way_csp_hold(list);
        list = meta(list, R "'script'", 34);
        expect(way_csp_requires(list), "nor for the next", NULL);
        if (!lost && allocations >= at) expect(is_closed(list, 0) && count(before) == 1, "the one before it stays", NULL);
        lost = lost || allocations >= at;
        way_csp_list_t *copy = NULL;
        bool copied = way_csp_copy(list, &copy);
        expect(copied ? count(copy) == count(list) : copy == NULL && allocations >= at, "a copy is whole or refused", NULL);
        size_t so_far = allocations;
        list = way_csp_hear(list, CSP, strlen(CSP), NULL, 0);
        expect(is_closed(list, count(list) - 1), "an unread line closes it with no memory too", NULL);
        way_csp_release(copy);
        way_csp_release(list);
        way_csp_release(before);
        expect(live == 0, "nothing is left behind", NULL);
        met = at;
        if (so_far < at && allocations < at) break;
    }
    fail_at = 0;
    expect(met >= 5, "each of the calls' allocations was refused once", NULL);
}

int main(int argc, char **argv)
{
    chrome_rows(argc > 1 ? argv[1] : "tools/tt_captures/chrome_hand_policies.txt");
    grammar();
    lists();
    prefixes();
    refused_allocations();
    printf("way csp: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
