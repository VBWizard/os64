/* THE WRITERS (SHEET_RULES.md § 4): garb_write_values, garb_selectors_write,
 * garb_rule_kind and garb_rule_write.
 *
 * `--writers` holds them to hand cases: the capture's (a browser's cssText
 * and selectorText for the forms a script inserts, report-a.json), each
 * written as ours where ours keeps what the browser made canonical, with
 * the capture's value beside it; Syntax 3 § 9's pairs that need a comment
 * between them; every row of the selector writer's table; snprintf's
 * contract at every cap; the status a rule answers when a read runs short,
 * with each allocation failing in turn; and WHOLE SHEETS, the rule all the
 * writers keep: a sheet's rules written and parsed again give a cascade
 * what the sheet gave it (cascade_answer's dump, its winners and faces).
 *
 * The driver modes run css-parsing-tests' inputs through them (fed by
 * test_garb_suite.py): `roundtrip` writes each input's component values
 * and reads them back, the same values (same_read says what "same"
 * allows) and the same text written again; `rule-roundtrip` writes each
 * rule of a sheet a cascade reads, which parses back to one rule of the
 * same kind that writes the same text; `anb-write` writes An+B through a
 * selector; `sheet-write` writes a sheet's rules, as the page given beside
 * it reads them, for the suite's own whole-sheet comparison over the
 * cascade pages. */

static const garb_reading_t kWriteReading = {false, false};

// A rule's text, whatever its length: the snprintf contract's second call.
static char *rule_text(garb_parsed_t *owner, const garb_rule_t *r, garb_reading_t how, garb_status_t *st)
{
    size_t len;
    char probe[1];
    *st = garb_rule_write(owner, r, how, probe, sizeof(probe), &len);
    if (*st != GARB_OK)
        return NULL;
    char *text = malloc(len + 1);
    size_t again;
    *st = garb_rule_write(owner, r, how, text, len + 1, &again);
    if (*st != GARB_OK || again != len) {
        free(text);
        if (*st == GARB_OK)
            *st = GARB_INVALID;
        return NULL;
    }
    return text;
}

static char *values_text(const garb_value_t *v, int32_t n)
{
    size_t len = garb_write_values(v, n, NULL, 0);
    char *text = malloc(len + 1);
    garb_write_values(v, n, text, len + 1);
    return text;
}

static bool texts_equal(const char *a, size_t alen, const char *b, size_t blen)
{
    return alen == blen && memcmp(a, b, alen) == 0;
}

static bool same_values_read(const garb_value_t *a, int32_t na, const garb_value_t *b, int32_t nb, int depth);

// Whether `b`, read back from the text `a` was written as, is `a`: kinds,
// texts, numbers as written, a hash's kind, an identifier's or unit's
// `escaped`, every block's contents. Allowed to differ, because they are
// written as text that reads back as something else that means the same:
// a URL is read back as a `url(` function holding one string of its text;
// an unmatched bracket outside every block, as the identifier it was
// written as; a string's `eof` (it is written closed); a bad URL's text.
static bool same_value_read(const garb_value_t *a, const garb_value_t *b, int depth)
{
    if (a->kind == GARB_URL)
        return b->kind == GARB_FUNCTION && texts_equal(b->text, b->len, "url", 3) && b->nchildren == 1 &&
               b->children[0].kind == GARB_STRING && texts_equal(a->text, a->len, b->children[0].text, b->children[0].len);
    if (a->kind == GARB_UNMATCHED && depth == 0)
        return b->kind == GARB_IDENT && b->len == 1 && b->text[0] == a->open;
    if (a->kind != b->kind)
        return false;
    switch (a->kind) {
    case GARB_IDENT:
        return texts_equal(a->text, a->len, b->text, b->len) && a->escaped == b->escaped;
    case GARB_AT_KEYWORD:
    case GARB_STRING:
    case GARB_DELIM:
        return texts_equal(a->text, a->len, b->text, b->len);
    case GARB_HASH:
        return texts_equal(a->text, a->len, b->text, b->len) && a->id == b->id;
    case GARB_NUMBER:
    case GARB_PERCENTAGE:
        return texts_equal(a->text, a->len, b->text, b->len) && a->integer == b->integer;
    case GARB_DIMENSION:
        return texts_equal(a->text, a->len, b->text, b->len) && a->integer == b->integer &&
               texts_equal(a->unit, a->unit_len, b->unit, b->unit_len) && a->escaped == b->escaped;
    case GARB_FUNCTION:
        return texts_equal(a->text, a->len, b->text, b->len) &&
               same_values_read(a->children, a->nchildren, b->children, b->nchildren, depth + 1);
    case GARB_BLOCK:
        return a->open == b->open && same_values_read(a->children, a->nchildren, b->children, b->nchildren, depth + 1);
    case GARB_UNMATCHED:
        return a->open == b->open;
    default:
        return true;
    }
}

// Lists the same under same_value_read, a run of white space on either
// side matching a run on the other, and one white space more allowed in
// `b` after a `\` delimiter or a bad string, which are written with the
// newline that ends them.
static bool same_values_read(const garb_value_t *a, int32_t na, const garb_value_t *b, int32_t nb, int depth)
{
    int32_t i = 0, j = 0;
    bool loose = false;
    while (i < na || j < nb) {
        bool aw = i < na && a[i].kind == GARB_WHITESPACE, bw = j < nb && b[j].kind == GARB_WHITESPACE;
        if (aw || bw) {
            if (aw != bw && !(bw && loose))
                return false;
            while (i < na && a[i].kind == GARB_WHITESPACE)
                i++;
            while (j < nb && b[j].kind == GARB_WHITESPACE)
                j++;
            loose = false;
            continue;
        }
        if (i >= na || j >= nb || !same_value_read(&a[i], &b[j], depth))
            return false;
        loose = a[i].kind == GARB_BAD_STRING || (a[i].kind == GARB_DELIM && a[i].len == 1 && a[i].text[0] == '\\');
        i++;
        j++;
    }
    return true;
}

// Values written, read back, compared, and written again: NULL when all
// holds, else what failed. `cut`: their parse was incomplete. A block
// past GARB_DEPTH_MAX was kept empty, and written as an empty block at
// that depth it is read back cut short again.
static const char *values_round_trip(const garb_value_t *v, int32_t n, bool cut, char **written)
{
    *written = values_text(v, n);
    garb_parsed_t back;
    if (garb_parse_values(*written, strlen(*written), &back) != GARB_OK || (back.incomplete && !cut)) {
        garb_free(&back);
        return "the text does not parse whole";
    }
    const char *why = NULL;
    if (!same_values_read(v, n, back.values, back.nvalues, 0))
        why = "the text reads back as other values";
    else {
        char *again = values_text(back.values, back.nvalues);
        if (strcmp(again, *written) != 0)
            why = "the values read back write other text";
        free(again);
    }
    garb_free(&back);
    return why;
}

static void print_json_string(const char *s, size_t n)
{
    putchar('"');
    for (size_t i = 0; i < n; i++) {
        unsigned char c = (unsigned char)s[i];
        if (c == '"' || c == '\\')
            printf("\\%c", c);
        else if (c < 0x20)
            printf("\\u%04x", c);
        else
            putchar(c);
    }
    putchar('"');
}

// ── Driver modes ────────────────────────────────────────────────────────

static void write_roundtrip(const char *text, size_t len)
{
    garb_parsed_t r;
    (void)garb_parse_values(text, len, &r);
    char *written;
    const char *why = values_round_trip(r.values, r.nvalues, r.incomplete, &written);
    if (why == NULL)
        puts("ok");
    else {
        printf("FAIL %s: ", why);
        print_json_string(written, strlen(written));
        putchar('\n');
    }
    free(written);
    garb_free(&r);
}

static void write_rule_roundtrip(const char *text, size_t len)
{
    garb_parsed_t sheet;
    (void)garb_parse_sheet_text(text, len, &sheet);
    int checked = 0;
    const char *why = NULL;
    char *failed = NULL;
    for (int32_t i = 0; i < sheet.nitems && why == NULL; i++) {
        if (sheet.items[i].kind != GARB_ITEM_RULE)
            continue;
        const garb_rule_t *r = sheet.items[i].rule;
        garb_rule_kind_t kind = garb_rule_kind(&sheet, r, kWriteReading);
        if (kind == GARB_RULE_NONE)
            continue;
        garb_status_t st;
        char *one = rule_text(&sheet, r, kWriteReading, &st);
        if (one == NULL) {
            why = "a rule a cascade reads does not write";
            failed = strdup("");
            continue;
        }
        garb_parsed_t back;
        if (garb_parse_one_rule(one, strlen(one), &back) != GARB_OK)
            why = "the text is not one rule";
        else if (garb_rule_kind(&back, back.rule, kWriteReading) != kind)
            why = "the text is a rule of another kind";
        else {
            char *again = rule_text(&back, back.rule, kWriteReading, &st);
            if (again == NULL || strcmp(again, one) != 0)
                why = "the rule read back writes other text";
            free(again);
        }
        garb_free(&back);
        if (why != NULL)
            failed = one;
        else
            free(one);
        checked++;
    }
    if (why == NULL)
        printf("ok %d\n", checked);
    else {
        printf("FAIL %s: ", why);
        print_json_string(failed, strlen(failed));
        putchar('\n');
    }
    free(failed);
    garb_free(&sheet);
}

// An+B written through `x:nth-child(…)`: the selector's text, or null when
// the selector does not read; FAIL when what it writes does not read back
// to the same text.
static void write_an_plus_b_mode(const char *text, size_t len)
{
    char *prelude = malloc(len + 16);
    int n = sprintf(prelude, "x:nth-child(");
    memcpy(prelude + n, text, len);
    memcpy(prelude + n + len, ")", 2);
    garb_parsed_t r;
    (void)garb_parse_values(prelude, strlen(prelude), &r);
    garb_selectors_t *sel = garb_selectors_parse(&r, r.values, r.nvalues, OS64_HTML_NO_QUIRKS, false);
    if (sel == NULL)
        puts("null");
    else {
        char out[256];
        garb_selectors_write(sel, out, sizeof(out));
        garb_parsed_t back;
        (void)garb_parse_values(out, strlen(out), &back);
        garb_selectors_t *again = garb_selectors_parse(&back, back.values, back.nvalues, OS64_HTML_NO_QUIRKS, false);
        char twice[256] = "";
        if (again != NULL)
            garb_selectors_write(again, twice, sizeof(twice));
        if (strcmp(out, twice) != 0)
            printf("FAIL ");
        print_json_string(out, strlen(out));
        putchar('\n');
        garb_free(&back);
    }
    garb_free(&r);
    free(prelude);
}

// A sheet's text from its rules': each rule a cascade reads but @charset,
// written as `how` reads it, one a line. NULL when a rule does not write.
static char *sheet_text(const char *text, size_t len, garb_reading_t how)
{
    garb_parsed_t sheet;
    (void)garb_parse_sheet_text(text, len, &sheet);
    char *out = NULL;
    size_t size = 0;
    FILE *to = open_memstream(&out, &size);
    bool ok = true;
    for (int32_t i = 0; i < sheet.nitems; i++) {
        if (sheet.items[i].kind != GARB_ITEM_RULE)
            continue;
        garb_rule_kind_t kind = garb_rule_kind(&sheet, sheet.items[i].rule, how);
        if (kind == GARB_RULE_NONE || kind == GARB_RULE_CHARSET)
            continue;
        garb_status_t st;
        char *one = rule_text(&sheet, sheet.items[i].rule, how, &st);
        if (one == NULL) {
            ok = false;
            continue;
        }
        fprintf(to, "%s\n", one);
        free(one);
    }
    fclose(to);
    garb_free(&sheet);
    if (!ok) {
        free(out);
        return NULL;
    }
    return out;
}

// `page`, when given: the page the sheet is read in, whose mode says how
// (quirks, as a cascade of it reads its sheets).
static void write_sheet_mode(const char *text, size_t len, const char *page, size_t plen)
{
    garb_reading_t how = kWriteReading;
    if (page != NULL) {
        os64_html_options_t opt = os64_html_options_default();
        os64_html_parser_t *hp = os64_html_parser_new(&opt);
        os64_html_parser_feed(hp, page, plen);
        os64_html_document_t *doc = os64_html_parser_finish(hp);
        how.quirks = doc->quirks == OS64_HTML_QUIRKS;
        os64_html_document_free(doc);
    }
    char *out = sheet_text(text, len, how);
    if (out == NULL)
        puts("null");
    else {
        print_json_string(out, strlen(out));
        putchar('\n');
    }
    free(out);
}

// ── --writers ───────────────────────────────────────────────────────────

static int s_writer_failures;

static void writer_expect(const char *what, bool ok, const char *got, const char *want)
{
    if (ok)
        return;
    s_writer_failures++;
    fprintf(stderr, "FAIL writers %s\n  want: %s\n  got:  %s\n", what, want != NULL ? want : "(none)",
            got != NULL ? got : "(none)");
}

// The capture's forms (report-a.json): the text a script inserts, the
// rule's text and its selectorText. `want` NULL: the form is REFUSED —
// garb_parse_one_rule does not answer one rule, or it answers one whose
// kind is NONE. A `want` that is not the capture's says the capture's in
// its comment: ours writes values and preludes as the source wrote them,
// where a browser writes them canonical.
typedef struct {
    const char *name, *given, *want, *sel;
    garb_rule_kind_t kind;
} WriterCase;

static const WriterCase kWriterCases[] = {
    {"plain", "a{color:red}", "a { color: red; }", "a", GARB_RULE_STYLE},
    // The capture: `a, b > c { color: red; margin: 0px; }`.
    {"spaced", "  a  ,  b  >  c  {  color : red  ;  margin : 0  }  ", "a, b > c { color: red; margin: 0; }",
     "a, b > c", GARB_RULE_STYLE},
    {"empty", "a{}", "a { }", "a", GARB_RULE_STYLE},
    {"unclosed", "a{color:red", "a { color: red; }", "a", GARB_RULE_STYLE},
    {"unclosedString", "a{content:\"abc", "a { content: \"abc\"; }", "a", GARB_RULE_STYLE},
    // The capture: `a { width: calc(3px); }`.
    {"unclosedParen", "a{width:calc(1px + 2px", "a { width: calc(1px + 2px); }", "a", GARB_RULE_STYLE},
    {"important", "a{color:red!important}", "a { color: red !important; }", "a", GARB_RULE_STYLE},
    // The capture: `A:hover { color: red; }`.
    {"upper", "A:HOVER{COLOR:RED}", "A:hover { color: RED; }", "A:hover", GARB_RULE_STYLE},
    {"unknownProp", "a{colour:red;color:blue}", "a { color: blue; }", "a", GARB_RULE_STYLE},
    {"badValue", "a{color:notacolor;margin:1px}", "a { margin: 1px; }", "a", GARB_RULE_STYLE},
    {"custom", "a{--x:  1 2  ;color:var(--x)}", "a { --x: 1 2; color: var(--x); }", "a", GARB_RULE_STYLE},
    {"dup", "a{color:red;color:blue}", "a { color: blue; }", "a", GARB_RULE_STYLE},
    // The capture: `a { margin: 1px 2px; }`.
    {"shorthand", "a{margin:1px 2px 1px 2px}", "a { margin: 1px 2px 1px 2px; }", "a", GARB_RULE_STYLE},
    // The capture: `a { color: rgb(255, 0, 0); }`.
    {"hexColor", "a{color:#F00}", "a { color: #F00; }", "a", GARB_RULE_STYLE},
    {"escapedIdent", ".a\\:b{color:red}", ".a\\:b { color: red; }", ".a\\:b", GARB_RULE_STYLE},
    {"idNum", "#\\31 23{color:red}", "#\\31 23 { color: red; }", "#\\31 23", GARB_RULE_STYLE},
    {"attr", "a[href=x]{color:red}", "a[href=\"x\"] { color: red; }", "a[href=\"x\"]", GARB_RULE_STYLE},
    {"attrQ", "a[href='x y']{color:red}", "a[href=\"x y\"] { color: red; }", "a[href=\"x y\"]", GARB_RULE_STYLE},
    {"pseudo", "a::before{content:\"x\"}", "a::before { content: \"x\"; }", "a::before", GARB_RULE_STYLE},
    {"url", "a{background:url(  x.png  )}", "a { background: url(\"x.png\"); }", "a", GARB_RULE_STYLE},
    {"urlQ", "a{background:url(\"x y.png\")}", "a { background: url(\"x y.png\"); }", "a", GARB_RULE_STYLE},
    {"comment", "a/*c*/b{/*d*/color:red/*e*/}", NULL, NULL, GARB_RULE_NONE},
    {"lt", "a{content:\"</style>\"}", "a { content: \"</style>\"; }", "a", GARB_RULE_STYLE},
    // The capture: `a {\n  color: red;\n  & b { color: blue; }\n}`. The
    // cascade reads no rule a style rule holds, so the text holds none
    // (GARB.md § Booked, CSS Nesting).
    {"nested", "a{color:red; b{color:blue}}", "a { color: red; }", "a", GARB_RULE_STYLE},
    {"universal", "*{color:red}", "* { color: red; }", "*", GARB_RULE_STYLE},
    {"comb", "a+b~c d{color:red}", "a + b ~ c d { color: red; }", "a + b ~ c d", GARB_RULE_STYLE},
    {"nth", "li:nth-child( 2n + 1 ){color:red}", "li:nth-child(2n+1) { color: red; }", "li:nth-child(2n+1)",
     GARB_RULE_STYLE},
    {"not", "a:not( .b , .c ){color:red}", "a:not(.b, .c) { color: red; }", "a:not(.b, .c)", GARB_RULE_STYLE},
    // The capture: `a { line-height: 1.5; width: 10px; opacity: 0.5; }`.
    {"number", "a{line-height:1.50;width:+10px;opacity:.5}", "a { line-height: 1.50; width: +10px; opacity: .5; }",
     "a", GARB_RULE_STYLE},
    {"string1", "a{content:'it\\'s'}", "a { content: \"it's\"; }", "a", GARB_RULE_STYLE},
    {"semis", "a{;;color:red;;}", "a { color: red; }", "a", GARB_RULE_STYLE},
    // The refusals.
    {"two", "a{} b{}", NULL, NULL, GARB_RULE_NONE},
    {"emptyText", "", NULL, NULL, GARB_RULE_NONE},
    {"spaces", "   ", NULL, NULL, GARB_RULE_NONE},
    {"badSelector", "a>>>{color:red}", NULL, NULL, GARB_RULE_NONE},
    {"noBlock", "a", NULL, NULL, GARB_RULE_NONE},
    {"justBlock", "{color:red}", NULL, NULL, GARB_RULE_NONE},
    {"trailing", "a{} x", NULL, NULL, GARB_RULE_NONE},
    {"trailingComment", "a{} /* c */", "a { }", "a", GARB_RULE_STYLE},
    {"leadingComment", "/* c */ a{}", "a { }", "a", GARB_RULE_STYLE},
    // The capture refuses it at insertRule (HierarchyRequestError); its
    // kind is CHARSET, which a sheet's list of rules leaves out.
    {"charset", "@charset \"utf-8\";", "@charset \"utf-8\";", NULL, GARB_RULE_CHARSET},
    // The capture takes @namespace, @page and @container; libgarb reads
    // none of them, so their kind is NONE.
    {"namespace", "@namespace svg url(http://www.w3.org/2000/svg);", NULL, NULL, GARB_RULE_NONE},
    {"importRule", "@import url(nothing.css);", "@import url(\"nothing.css\");", NULL, GARB_RULE_IMPORT},
    {"media", "@media print{a{color:red}}", "@media print {\n  a { color: red; }\n}", NULL, GARB_RULE_MEDIA},
    {"keyframes", "@keyframes k{from{opacity:0}}", "@keyframes k {\n0% { opacity: 0; }\n}", NULL,
     GARB_RULE_KEYFRAMES},
    {"fontFace", "@font-face{font-family:q}", "@font-face { font-family: q; }", NULL, GARB_RULE_FONT_FACE},
    {"supports", "@supports (color:red){a{color:red}}", "@supports (color:red) {\n  a { color: red; }\n}", NULL,
     GARB_RULE_SUPPORTS},
    {"unknownAt", "@nothing here{a{}}", NULL, NULL, GARB_RULE_NONE},
    {"page", "@page{margin:1cm}", NULL, NULL, GARB_RULE_NONE},
    {"layer", "@layer a;", "@layer a;", NULL, GARB_RULE_LAYER_STATEMENT},
    {"container", "@container (min-width:1px){a{color:red}}", NULL, NULL, GARB_RULE_NONE},
    {"breakout", "a{color:red} } b{color:blue", NULL, NULL, GARB_RULE_NONE},
    {"closeBrace", "}", NULL, NULL, GARB_RULE_NONE},
    // The live sheet's rules (its `@import` after them is not one).
    {"live one", ".one{color:red}", ".one { color: red; }", ".one", GARB_RULE_STYLE},
    // The capture: `@media (min-width: 1px) {…}`: the prelude as written.
    {"live media", "@media (min-width:1px){.two{color:blue}}", "@media (min-width:1px) {\n  .two { color: blue; }\n}",
     NULL, GARB_RULE_MEDIA},
    {"live keyframes", "@keyframes spin{from{opacity:0}to{opacity:1}}",
     "@keyframes spin {\n0% { opacity: 0; }\n100% { opacity: 1; }\n}", NULL, GARB_RULE_KEYFRAMES},
    // The capture: `src: local("y")`.
    {"live font-face", "@font-face{font-family:x;src:local(y)}", "@font-face { font-family: x; src: local(y); }",
     NULL, GARB_RULE_FONT_FACE},
    {"live supports", "@supports (display:grid){.s{color:red}}", "@supports (display:grid) {\n  .s { color: red; }\n}",
     NULL, GARB_RULE_SUPPORTS},
    // The capture: `.last > b { margin: 0px; }`.
    {"live last", ".last  >  b{margin:0}", ".last > b { margin: 0; }", ".last > b", GARB_RULE_STYLE},

    // Past the capture: what the cascade passes over is not written, and
    // what it reads is, as the writer's contract says.
    {"dup important first", "a{color:red!important;color:blue}", "a { color: red !important; color: blue; }", "a",
     GARB_RULE_STYLE},
    {"dup important last", "a{color:red;color:blue!important}", "a { color: blue !important; }", "a", GARB_RULE_STYLE},
    {"dup keeps its place", "a{color:red;margin:0;COLOR:blue}", "a { margin: 0; color: blue; }", "a", GARB_RULE_STYLE},
    {"dup shorthand", "a{margin:1px;margin-top:2px;margin:3px}", "a { margin-top: 2px; margin: 3px; }", "a",
     GARB_RULE_STYLE},
    {"dup custom exact", "a{--x:1;--X:2;--x:3}", "a { --X: 2; --x: 3; }", "a", GARB_RULE_STYLE},
    {"var held", "a{color:var(--c);margin:var(--m) 1px}", "a { color: var(--c); margin: var(--m) 1px; }", "a",
     GARB_RULE_STYLE},
    // A later declaration held on var() leaves no earlier one out, a
    // custom property's included; a later one read leaves out an earlier
    // one held.
    {"dup later held", "a{color:red;color:var(--c)}", "a { color: red; color: var(--c); }", "a", GARB_RULE_STYLE},
    {"dup later held important", "a{color:red;color:var(--c)!important}",
     "a { color: red; color: var(--c) !important; }", "a", GARB_RULE_STYLE},
    {"dup earlier held", "a{color:var(--c);color:red}", "a { color: red; }", "a", GARB_RULE_STYLE},
    {"dup both held", "a{color:var(--b);color:var(--c)}", "a { color: var(--b); color: var(--c); }", "a",
     GARB_RULE_STYLE},
    {"dup custom later held", "a{--x:1;--x:var(--y)}", "a { --x: 1; --x: var(--y); }", "a", GARB_RULE_STYLE},
    {"dup custom earlier held", "a{--x:var(--y);--x:1}", "a { --x: 1; }", "a", GARB_RULE_STYLE},
    {"keyframes later held", "@keyframes k{to{opacity:.5;opacity:var(--missing)}}",
     "@keyframes k {\n100% { opacity: .5; opacity: var(--missing); }\n}", NULL, GARB_RULE_KEYFRAMES},
    // A closing bracket that closed nothing closes nothing in the text:
    // written as it stood, in a value and in a prelude.
    {"unmatched in a value", "p{--x:Arial;font-family:var(--x) )}", "p { --x: Arial; font-family: var(--x) ); }",
     "p", GARB_RULE_STYLE},
    {"unmatched square", "a{color:red ]}", "a { }", "a", GARB_RULE_STYLE},
    {"unmatched held", "a{margin:var(--m) ] 1px}", "a { margin: var(--m) ] 1px; }", "a", GARB_RULE_STYLE},
    {"unmatched after a word", "a{margin:var(--m) x)y}", "a { margin: var(--m) x)y; }", "a", GARB_RULE_STYLE},
    {"unmatched in a prelude", "@media print ){a{}}", "@media print ) {\n  a { }\n}", NULL, GARB_RULE_MEDIA},
    {"unmatched in a nested prelude", "@media print{@supports (x:y) ]{a{}}}",
     "@media print {\n  @supports (x:y) ] {\n  a { }\n}\n}", NULL, GARB_RULE_MEDIA},
    {"unmatched in a layer", "@layer a ];", "@layer a ];", NULL, GARB_RULE_LAYER_STATEMENT},
    {"unmatched in an import", "@import url(x) screen );", "@import url(\"x\") screen );", NULL, GARB_RULE_IMPORT},
    {"unmatched in a lang", "a:lang(en ]){color:red}", "a:lang(en ]) { color: red; }", "a:lang(en ])",
     GARB_RULE_STYLE},
    // A unit that starts as an exponent does is escaped only after a
    // number with none of its own.
    {"unit after an exponent", "@font-face{font-family:x;src:url(x);unicode-range:U+1e0e3}",
     "@font-face { font-family: x; src: url(\"x\"); unicode-range: U/**/+1e0e3; }", NULL, GARB_RULE_FONT_FACE},
    {"var unknown property", "a{colour:var(--c)}", "a { }", "a", GARB_RULE_STYLE},
    {"custom not a declaration-value", "a{--x:a ) b;--y:\"x\n;--z:ok}", "a { --z: ok; }", "a", GARB_RULE_STYLE},
    {"custom empty", "a{--x:;}", "a { --x: ; }", "a", GARB_RULE_STYLE},
    {"name lowered", "a{MARGIN-TOP:1PX}", "a { margin-top: 1PX; }", "a", GARB_RULE_STYLE},
    {"font-face every descriptor", "@font-face{font-weight:bold;font-weight:nonsense;src:url(a.woff);color:red}",
     "@font-face { font-weight: bold; font-weight: nonsense; src: url(\"a.woff\"); }", NULL, GARB_RULE_FONT_FACE},
    // A face's descriptors are all written, two of one name that both read
    // among them: the face's reader chooses among them, not the writer.
    {"font-face a descriptor twice", "@font-face{font-family:p;src:url(a.woff);font-family:q;src:url(b.woff)}",
     "@font-face { font-family: p; src: url(\"a.woff\"); font-family: q; src: url(\"b.woff\"); }", NULL,
     GARB_RULE_FONT_FACE},
    {"font-face with a prelude", "@font-face x{font-family:q}", NULL, NULL, GARB_RULE_NONE},
    {"keyframes kept", "@keyframes k{from{opacity:0;animation-name:x;--c:1;color:red!important}50%,TO{opacity:.5}"
     "bad{opacity:1}120%{opacity:1}@media x{}}",
     "@keyframes k {\n0% { opacity: 0; }\n50%, 100% { opacity: .5; }\n}", NULL, GARB_RULE_KEYFRAMES},
    {"keyframes easing", "@keyframes k{to{animation-timing-function:ease;animation-timing-function:linear}}",
     "@keyframes k {\n100% { animation-timing-function: linear; }\n}", NULL, GARB_RULE_KEYFRAMES},
    // @-webkit-keyframes, a string name and an empty one: not from the
    // capture.
    {"keyframes prefixed", "@-WEBKIT-keyframes \"k\"{}", "@-webkit-keyframes \"k\" {\n}", NULL, GARB_RULE_KEYFRAMES},
    {"keyframes no name", "@keyframes none{}", NULL, NULL, GARB_RULE_NONE},
    // An empty grouping rule, one holding what the cascade passes over, and
    // one nested in another: CSSOM's layout, not from the capture.
    {"media empty", "@MEDIA print{}", "@media print {\n}", NULL, GARB_RULE_MEDIA},
    {"media children", "@media print{@import url(x);@charset \"x\";a>>>{}@nothing;b{}@layer l;}",
     "@media print {\n  b { }\n  @layer l;\n}", NULL, GARB_RULE_MEDIA},
    {"media nested", "@media print{@supports (x:y){a{color:red}}}",
     "@media print {\n  @supports (x:y) {\n  a { color: red; }\n}\n}", NULL, GARB_RULE_MEDIA},
    {"media no block", "@media print;", NULL, NULL, GARB_RULE_NONE},
    {"layer block", "@layer{a{}}", "@layer {\n  a { }\n}", NULL, GARB_RULE_LAYER_BLOCK},
    // `@import "x.css"` keeps its string: not from the capture.
    {"import string", "@import \"x.css\" screen;", "@import \"x.css\" screen;", NULL, GARB_RULE_IMPORT},
    {"import with a block", "@import url(x){}", NULL, NULL, GARB_RULE_NONE},
    {"style nested left out", "a{color:red;&:hover{color:blue}@media print{color:green}margin:0}",
     "a { color: red; margin: 0; }", "a", GARB_RULE_STYLE},
};

static void writer_cases(void)
{
    for (size_t k = 0; k < sizeof(kWriterCases) / sizeof(kWriterCases[0]); k++) {
        const WriterCase *c = &kWriterCases[k];
        garb_parsed_t r;
        garb_status_t st = garb_parse_one_rule(c->given, strlen(c->given), &r);
        garb_rule_kind_t kind = st == GARB_OK ? garb_rule_kind(&r, r.rule, kWriteReading) : GARB_RULE_NONE;
        char what[96];
        snprintf(what, sizeof(what), "%s: kind", c->name);
        char kinds[32];
        snprintf(kinds, sizeof(kinds), "%d", (int)kind);
        char want_kind[32];
        snprintf(want_kind, sizeof(want_kind), "%d", (int)c->kind);
        writer_expect(what, kind == c->kind, kinds, want_kind);
        if (st == GARB_OK) {
            char out[512];
            size_t len;
            garb_status_t ws = garb_rule_write(&r, r.rule, kWriteReading, out, sizeof(out), &len);
            snprintf(what, sizeof(what), "%s: cssText", c->name);
            if (c->want == NULL)
                writer_expect(what, ws == GARB_INVALID && len == 0 && out[0] == '\0', out, "(GARB_INVALID)");
            else
                writer_expect(what, ws == GARB_OK && len == strlen(out) && strcmp(out, c->want) == 0, out, c->want);
        }
        if (c->sel != NULL) {
            garb_selectors_t *sel = garb_selectors_parse(&r, r.rule->prelude, r.rule->nprelude, OS64_HTML_NO_QUIRKS,
                                                         false);
            char out[256];
            garb_selectors_write(sel, out, sizeof(out));
            snprintf(what, sizeof(what), "%s: selectorText", c->name);
            writer_expect(what, strcmp(out, c->sel) == 0, out, c->sel);
        }
        garb_free(&r);
    }
}

// Syntax 3 § 9: component values (as source, parsed) and the text they are
// written as. Each must read back as the same values (same_values_read).
static const struct {
    const char *given, *want;
} kValueCases[] = {
    {"a/**/b", "a/**/b"},
    {"a/**/b(", "a/**/b()"},
    {"a/**/(x)", "a/**/(x)"},
    {"a/**/1", "a/**/1"},
    {"a/**/-", "a/**/-"},
    {"a/**/-->", "a/**/-->"},
    {"a/**/url(x)", "a/**/url(\"x\")"},
    {"1/**/a", "1/**/a"},
    {"1/**/%", "1/**/%"},
    {"1/**/2", "1/**/2"},
    {"1/**/2%", "1/**/2%"},
    {"1/**/-", "1-"},
    {"1/**/-/**/-", "1-/**/-"},
    {"1/**/-/**/a", "1-/**/a"},
    {"1px/**/a", "1px/**/a"},
    {"1px/**/-", "1px/**/-"},
    {"#a/**/b", "#a/**/b"},
    {"#1/**/b", "#1/**/b"},
    {"@a/**/b", "@a/**/b"},
    {"-/**/1", "-/**/1"},
    {"-/**/a", "-/**/a"},
    {"-/**/-", "-/**/-"},
    {"#/**/a", "#/**/a"},
    {"@/**/a", "@/**/a"},
    {"@/**/-", "@/**/-"},
    {"@/**/1", "@1"},
    {"./**/1", "./**/1"},
    {"./**/a", ".a"},
    {"+/**/1", "+/**/1"},
    {"+/**/1%", "+/**/1%"},
    {"//**/*", "//**/*"},
    {"*/**//", "*/"},
    {"</**/!/**/-->", "</**/!-->"},
    {"</**/!/**/-/**/-", "</**/!-/**/-"},
    {"</**/!/**/--", "</**/!--"},
    // `--` and `>` would read as `-->`: the tokenizer tests for it before
    // an identifier.
    {"--/**/>", "--/**/>"},
    {"--a/**/>", "--a>"},
    {"a/**/>", "a>"},
    {"-/**/-/**/>", "-/**/->"},
    {"\\2d -/**/>", "\\2d -/**/>"},
    {"a/**/+10px", "a/**/+10px"},
    {"1/**/.5", "1/**/.5"},
    {"+12 1e3 -.5e-2 1E+2 1.50 0010", "+12 1e3 -.5e-2 1E+2 1.50 0010"},
    // A unit the source escaped is escaped where it starts, an exponent's
    // `e` among them; one it did not escape is not.
    {"1\\65 3", "1\\65 3"},
    {"1\\65 -3", "1\\65 -3"},
    {"1e", "1e"},
    {"1em", "1em"},
    {"1e-x", "1e-x"},
    {"1\\70 x", "1\\70 x"},
    {"1\\31 x", "1\\31 x"},
    // After a number with an exponent of its own it cannot run on into the
    // number, so it needs no escape; and its escape, when it does, is
    // written whatever else in it is escaped.
    {"1e0e3", "1e0e3"},
    {"1E+0e-3", "1E+0e-3"},
    {"1e0\\65 3", "1e0\\65 3"},
    {".5\\65 3", ".5\\65 3"},
    {"1\\65 3\\:", "1\\65 3\\:"},
    {"1\\65 -3\\:", "1\\65 -3\\:"},
    {"\"a\\\"b\\\\c\\a d\"", "\"a\\\"b\\\\c\\a d\""},
    {"'it\\'s'", "\"it's\""},
    {"\"abc", "\"abc\""},
    {"url(a\\ b)", "url(\"a b\")"},
    {"url(  a  )", "url(\"a\")"},
    {"url( \"a\" )", "url( \"a\" )"},
    {"#\\31 23", "#\\31 23"},
    {"#123", "#123"},
    {"#-1", "#-1"},
    {"#a\\:b", "#a\\:b"},
    {"\\-", "\\-"},
    {"-\\31 ", "-\\31 "},
    {"\\31 a", "\\31 a"},
    {"a\\:b", "a\\:b"},
    {"\\61 b", "\\61 b"},
    {"--x", "--x"},
    {"-x", "-x"},
    {"a\\1 b", "a\\1 b"},
    {"\xc3\xa9t\xc3\xa9", "\xc3\xa9t\xc3\xa9"},
    {"\\e9 t", "\\e9 t"},
    {"U+0-7F", "U/**/+0/**/-7F"},
    {"\\55 +0-7F", "\\55 /**/+0/**/-7F"},
    {"\\55", "\\55 "},
    {"\\75", "\\75 "},
    {")", "\\)"},
    {"]", "\\]"},
    {"}", "\\}"},
    {"a)b", "a/**/\\)/**/b"},
    {"(])", "(])"},
    // An unmatched closer inside a block is written as it stood, not as an
    // identifier, so nothing is written between it and what it follows.
    {"(a])", "(a])"},
    {"[)]", "[)]"},
    {"(})", "(})"},
    {"f(])", "f(])"},
    {"\"a\nb", "\"\nb"},
    {"\"a\n", "\"\n"},
    {"url(a b)", "url(x x)"},
    {"url(a\"b)", "url(x x)"},
    {"(a", "(a)"},
    {"[a", "[a]"},
    {"{a", "{a}"},
    {"f(a", "f(a)"},
    {"a   b", "a b"},
    {"a /**/ b", "a b"},
    {"<!-- -->", "<!-- -->"},
    {"a:b;c,d", "a:b;c,d"},
    {"@\\31 x", "@\\31 x"},
    {"\\\n", "\\\n"},
    {"\\\na", "\\\na"},
    {"\\\n\\\n", "\\\n\\\n"},
};

static void writer_values(void)
{
    for (size_t k = 0; k < sizeof(kValueCases) / sizeof(kValueCases[0]); k++) {
        garb_parsed_t r;
        (void)garb_parse_values(kValueCases[k].given, strlen(kValueCases[k].given), &r);
        char *written;
        const char *why = values_round_trip(r.values, r.nvalues, false, &written);
        char what[160];
        snprintf(what, sizeof(what), "values %s", kValueCases[k].given);
        writer_expect(what, strcmp(written, kValueCases[k].want) == 0, written, kValueCases[k].want);
        snprintf(what, sizeof(what), "values %s: %s", kValueCases[k].given, why != NULL ? why : "");
        writer_expect(what, why == NULL, written, "(reads back the same)");
        free(written);
        garb_free(&r);
    }
    // Values no tokenizer makes, which a caller may hand in: a `\`
    // delimiter with no newline after it, an exponent-looking unit that
    // was not escaped, a number with no text, a NUL in an identifier.
    garb_value_t made[] = {
        {.kind = GARB_DELIM, .text = "\\", .len = 1},
        {.kind = GARB_IDENT, .text = "a", .len = 1},
        {.kind = GARB_WHITESPACE},
        {.kind = GARB_DIMENSION, .text = "1", .len = 1, .integer = true, .number = 1, .unit = "e3", .unit_len = 2},
        {.kind = GARB_WHITESPACE},
        {.kind = GARB_NUMBER, .number = 2.5},
        {.kind = GARB_WHITESPACE},
        {.kind = GARB_DIMENSION, .number = 2.5, .unit = "e3", .unit_len = 2},
        {.kind = GARB_WHITESPACE},
        {.kind = GARB_IDENT, .text = "a\0b", .len = 3},
    };
    char out[128];
    garb_write_values(made, (int32_t)(sizeof(made) / sizeof(made[0])), out, sizeof(out));
    writer_expect("values made by hand", strcmp(out, "\\\na 1\\65 3 2.5 2.5\\65 3 a\xEF\xBF\xBD" "b") == 0, out,
                  "\\\\\\na 1\\65 3 2.5 2.5\\65 3 a\\xEF\\xBF\\xBDb");
}

// Every two values side by side, and every three of the delimiters and
// `--`, written and read back as the same values: so a pair the § 9
// table and its additions miss, because the tokenizer looks ahead past
// where a token starts, cannot hide behind the cases written by hand.
// Each text is one value as the tokenizer reads it.
static const char *const kAdjacent[] = {
    "--", "\\-", "a", "--a", "-", "+", ".", "<", ">", "!", "/", "*", "#", "@", "1", ".5", "1e3", "1px", "1e3px",
    "5%", "\"s\"", "url(x)", "#h", "#1", "@k", "<!--", "-->", "f(x)", "(x)", "[x]", "{x}", ")", "]", "}", ",", ":",
    ";", "%", "-1", "+.5", "\\61 ",
};
static const char *const kAdjacentThree[] = {"--", "-", "+", ".", "<", ">", "!", "/", "*", "#", "@"};

static int adjacent_one(const garb_value_t *const *v, int n, int *checked)
{
    garb_value_t row[3];
    for (int k = 0; k < n; k++)
        row[k] = *v[k];
    char *written;
    const char *why = values_round_trip(row, n, false, &written);
    (*checked)++;
    if (why != NULL) {
        char what[160];
        snprintf(what, sizeof(what), "adjacent %d: %s", n, why);
        writer_expect(what, false, written, "(reads back the same)");
    }
    free(written);
    return why != NULL;
}

static void writer_adjacent(void)
{
    enum { N = sizeof(kAdjacent) / sizeof(kAdjacent[0]), N3 = sizeof(kAdjacentThree) / sizeof(kAdjacentThree[0]) };
    garb_parsed_t parsed[N];
    const garb_value_t *one[N];
    for (int k = 0; k < N; k++) {
        (void)garb_parse_values(kAdjacent[k], strlen(kAdjacent[k]), &parsed[k]);
        one[k] = parsed[k].nvalues == 1 ? &parsed[k].values[0] : NULL;
        if (one[k] == NULL)
            writer_expect("adjacent: a text that is not one value", false, kAdjacent[k], "(one value)");
    }
    const garb_value_t *three[N3] = {0};
    for (int k = 0; k < N3; k++)
        for (int j = 0; j < N; j++)
            if (strcmp(kAdjacentThree[k], kAdjacent[j]) == 0)
                three[k] = one[j];
    int checked = 0, failed = 0;
    for (int a = 0; a < N; a++)
        for (int b = 0; b < N && one[a] != NULL; b++)
            if (one[b] != NULL)
                failed += adjacent_one((const garb_value_t *[]){one[a], one[b]}, 2, &checked);
    for (int a = 0; a < N3; a++)
        for (int b = 0; b < N3; b++)
            for (int c = 0; c < N3; c++)
                failed += adjacent_one((const garb_value_t *[]){three[a], three[b], three[c]}, 3, &checked);
    for (int k = 0; k < N; k++)
        garb_free(&parsed[k]);
    printf("libgarb writers: %d pairs and triples of values side by side, %d failed\n", checked, failed);
}

// The selector writer's table (SHEET_RULES.md § 4): each prelude, the
// text it is written as, which must read back to a list writing the same.
static const struct {
    const char *given, *want;
} kSelectorCases[] = {
    {"a", "a"},
    {"A:HOVER", "A:hover"},
    {"*|a", "a"},
    {"|a", "|a"},
    {"*", "*"},
    {"*|*", "*"},
    {"|*", "|*"},
    {"*.a", "*.a"},
    {"#\\31 23", "#\\31 23"},
    {".a\\:b", ".a\\:b"},
    {"[href=x]", "[href=\"x\"]"},
    {"[*|href]", "[*|href]"},
    {"[|href]", "[href]"},
    {"[a='x' i]", "[a=\"x\" i]"},
    {"[a=x s]", "[a=\"x\" s]"},
    {"[a~=x][b|=x][c^=x][d$=x][e*=x]", "[a~=\"x\"][b|=\"x\"][c^=\"x\"][d$=\"x\"][e*=\"x\"]"},
    {"[a=\"\\\"\"]", "[a=\"\\\"\"]"},
    {"a::before", "a::before"},
    {"a:before", "a::before"},
    {"a::BEFORE", "a::before"},
    {"a:hover::before:focus", "a:hover::before:focus"},
    {"::placeholder", "::placeholder"},
    // The prefixed placeholder is written as it was named, its case folded,
    // as Chrome serializes it.
    {"a::-webkit-input-placeholder", "a::-webkit-input-placeholder"},
    {"a::-WEBKIT-Input-Placeholder", "a::-webkit-input-placeholder"},
    {"a::placeholder, a::-webkit-input-placeholder", "a::placeholder, a::-webkit-input-placeholder"},
    {"a ::first-line", "a ::first-line"},
    {"::slotted(.x)", "::slotted(.x)"},
    {"a::slotted(b.c)", "a::slotted(b.c)"},
    {":host", ":host"},
    {":host(.x)", ":host(.x)"},
    {"a:not( .b , .c )", "a:not(.b, .c)"},
    {":is(a,b)", ":is(a, b)"},
    {":MATCHES(a)", ":matches(a)"},
    {":any(a)", ":any(a)"},
    {":where(a, ::before)", ":where(a)"},
    {":is()", ":is()"},
    {":has(> a, + b, ~ c, d)", ":has(> a, + b, ~ c, d)"},
    {"li:nth-child( 2n + 1 )", "li:nth-child(2n+1)"},
    {":nth-child(odd)", ":nth-child(2n+1)"},
    {":nth-child(EVEN)", ":nth-child(2n)"},
    {":nth-child(-n+3)", ":nth-child(-n+3)"},
    {":nth-child(n)", ":nth-child(n)"},
    {":nth-child(+n)", ":nth-child(n)"},
    {":nth-child(0n+5)", ":nth-child(5)"},
    {":nth-child(-5)", ":nth-child(-5)"},
    {":nth-child(-2n-1)", ":nth-child(-2n-1)"},
    {":nth-child(n- 1)", ":nth-child(n-1)"},
    {":nth-last-of-type(3n)", ":nth-last-of-type(3n)"},
    {":nth-of-type(2n+0)", ":nth-of-type(2n)"},
    {":nth-last-child(1 of .a,.b)", ":nth-last-child(1 of .a, .b)"},
    {":nth-child(2n+1 of p)", ":nth-child(2n+1 of p)"},
    {":lang( en )", ":lang(en)"},
    {":lang(en ])", ":lang(en ])"},
    {":dir(rtl)", ":dir(rtl)"},
    {"a+b~c d", "a + b ~ c d"},
    {"a>b", "a > b"},
    {"a , b", "a, b"},
    {":-WEBKIT-full-screen", ":-webkit-full-screen"},
    {":FOCUS-VISIBLE", ":focus-visible"},
    {":visited:target:indeterminate", ":visited:target:indeterminate"},
    {":root:empty:link:any-link:enabled:disabled:checked", ":root:empty:link:any-link:enabled:disabled:checked"},
    {":first-child:last-child:only-child:first-of-type:last-of-type:only-of-type",
     ":first-child:last-child:only-child:first-of-type:last-of-type:only-of-type"},
    {":required:optional:read-only:read-write:defined:scope:fullscreen",
     ":required:optional:read-only:read-write:defined:scope:fullscreen"},
    {":active:focus:focus-within", ":active:focus:focus-within"},
    {"\\31 a", "\\31 a"},
    {"a\\ b", "a\\ b"},
};

static void writer_selectors(void)
{
    for (size_t k = 0; k < sizeof(kSelectorCases) / sizeof(kSelectorCases[0]); k++) {
        garb_parsed_t r;
        (void)garb_parse_values(kSelectorCases[k].given, strlen(kSelectorCases[k].given), &r);
        garb_selectors_t *sel = garb_selectors_parse(&r, r.values, r.nvalues, OS64_HTML_NO_QUIRKS, false);
        char out[256] = "(not a selector)", twice[256] = "(does not read back)";
        if (sel != NULL)
            garb_selectors_write(sel, out, sizeof(out));
        garb_parsed_t back;
        (void)garb_parse_values(out, strlen(out), &back);
        garb_selectors_t *again = garb_selectors_parse(&back, back.values, back.nvalues, OS64_HTML_NO_QUIRKS, false);
        if (again != NULL)
            garb_selectors_write(again, twice, sizeof(twice));
        char what[160];
        snprintf(what, sizeof(what), "selector %s", kSelectorCases[k].given);
        writer_expect(what, strcmp(out, kSelectorCases[k].want) == 0, out, kSelectorCases[k].want);
        snprintf(what, sizeof(what), "selector %s: written again", kSelectorCases[k].given);
        writer_expect(what, strcmp(twice, out) == 0, twice, out);
        garb_free(&back);
        garb_free(&r);
    }
}

// snprintf's contract at every cap: the whole length answered, what fits
// written and ended with a NUL, nothing past `cap` touched.
static void writer_truncation(void)
{
    static const char kValues[] = "a/**/b \"q\\\"\" #\\31 x 1\\65 3 url(x) )";
    static const char kRule[] = "@media print{a,b>c{color:red;--x:1}@font-face{src:url(x)}}";
    garb_parsed_t v, r;
    (void)garb_parse_values(kValues, sizeof(kValues) - 1, &v);
    (void)garb_parse_one_rule(kRule, sizeof(kRule) - 1, &r);
    garb_selectors_t *sel = garb_selectors_parse(&v, v.values, 1, OS64_HTML_NO_QUIRKS, false);
    char whole[512];
    size_t vlen = garb_write_values(v.values, v.nvalues, whole, sizeof(whole));
    char rwhole[512];
    size_t rlen;
    (void)garb_rule_write(&r, r.rule, kWriteReading, rwhole, sizeof(rwhole), &rlen);
    char swhole[64];
    size_t slen = garb_selectors_write(sel, swhole, sizeof(swhole));
    for (int which = 0; which < 3; which++) {
        size_t full = which == 0 ? vlen : which == 1 ? rlen : slen;
        const char *text = which == 0 ? whole : which == 1 ? rwhole : swhole;
        for (size_t cap = 0; cap <= full + 1; cap++) {
            char buf[600];
            memset(buf, 'X', sizeof(buf));
            size_t got;
            if (which == 0)
                got = garb_write_values(v.values, v.nvalues, cap == 0 ? NULL : buf, cap);
            else if (which == 1)
                (void)garb_rule_write(&r, r.rule, kWriteReading, buf, cap, &got);
            else
                got = garb_selectors_write(sel, buf, cap);
            size_t kept = cap == 0 ? 0 : (full < cap - 1 ? full : cap - 1);
            bool ok = got == full && (cap == 0 || (memcmp(buf, text, kept) == 0 && buf[kept] == '\0')) &&
                      buf[cap == 0 ? 0 : cap] == 'X';
            if (!ok) {
                char what[64];
                snprintf(what, sizeof(what), "truncation %d at cap %zu", which, cap);
                writer_expect(what, false, buf, text);
                break;
            }
        }
    }
    garb_free(&v);
    garb_free(&r);
}

// The answers around the text: the marks a call leaves, and the statuses
// that are not OK.
static void writer_statuses(void)
{
    garb_parsed_t r;
    char out[64];
    size_t len = 99;
    (void)garb_parse_one_rule("a{color:red}", 12, &r);
    r.incomplete = true;
    garb_status_t st = garb_rule_write(&r, r.rule, kWriteReading, out, sizeof(out), &len);
    writer_expect("a mark the parse had is kept", st == GARB_OK && r.incomplete, out, "a { color: red; }, incomplete");
    r.incomplete = false;
    (void)garb_rule_write(&r, r.rule, kWriteReading, out, sizeof(out), &len);
    writer_expect("a whole write leaves no mark", !r.incomplete, out, "not incomplete");
    garb_free(&r);
    (void)garb_parse_one_rule("x>>>{}", 6, &r);
    strcpy(out, "untouched");
    st = garb_rule_write(&r, r.rule, kWriteReading, out, sizeof(out), &len);
    writer_expect("a rule of kind NONE", st == GARB_INVALID && len == 0 && out[0] == '\0', out, "GARB_INVALID, empty");
    garb_free(&r);
    // A style rule whose selectors' read runs short, its owner's arena
    // held below what it already holds, is SHORT and written as NO_MEMORY:
    // the rule is one, and the room to read it was not there. A NONE here
    // would tell a caller that the text is no rule at all.
    (void)garb_parse_one_rule("a.b{color:red}", 14, &r);
    r.arena_max = 1;
    garb_rule_kind_t short_kind = garb_rule_kind(&r, r.rule, kWriteReading);
    r.incomplete = false;
    strcpy(out, "untouched");
    st = garb_rule_write(&r, r.rule, kWriteReading, out, sizeof(out), &len);
    writer_expect("a selector read cut short", short_kind == GARB_RULE_SHORT && st == GARB_NO_MEMORY && len == 0 &&
                  out[0] == '\0' && r.incomplete, out, "GARB_RULE_SHORT; GARB_NO_MEMORY, empty, incomplete");
    garb_free(&r);
    // Grouping rules as deep as the cascade reads, and one deeper.
    for (int depth = 16; depth <= 17; depth++) {
        char text[512] = "";
        for (int k = 0; k < depth; k++)
            strcat(text, "@media all{");
        strcat(text, "a{color:red}");
        for (int k = 0; k < depth; k++)
            strcat(text, "}");
        (void)garb_parse_one_rule(text, strlen(text), &r);
        char big[2048];
        st = garb_rule_write(&r, r.rule, kWriteReading, big, sizeof(big), &len);
        bool ok = depth == 16 ? st == GARB_OK && strstr(big, "a { color: red; }") != NULL
                              : st == GARB_TOO_BIG && len == 0 && big[0] == '\0';
        writer_expect(depth == 16 ? "nested as deep as the cascade reads" : "nested deeper than the cascade reads", ok,
                      big, depth == 16 ? "GARB_OK" : "GARB_TOO_BIG");
        garb_free(&r);
    }
}

// A style rule made by hand from parsed values, as libdom's rule.style
// makes one (rules.c style_text): a selector list and declarations, each
// parsed as component values. A `}` outside every block of a declaration's
// value never comes from a sheet's parse; written, it would close the
// block, so the declaration is left out (cascade.h's contract), and the
// text reads back as one rule. A `)` or `]`, or a `}` inside a function,
// is written as it stood.
static void writer_hand_made(void)
{
    static const struct {
        const char *what, *declarations, *want;
    } kCases[] = {
        {"a held value's }", "color: var(--a) } b { color: red }", "a { }"},
        {"a held value's } after a kept one", "margin: 1px; color: var(--a) } b { color: red }", "a { margin: 1px; }"},
        {"a custom property's }", "--x: 1 } b { color: red }", "a { }"},
        {"a custom property holding var() and a }", "--x: var(--y) } b { color: red }", "a { }"},
        {"a plain value's }", "color: red } b { color: blue }", "a { }"},
        {"a held value's } before a kept one", "color: var(--a) }; margin: 2px", "a { margin: 2px; }"},
        {"a held value's )", "color: var(--a) )", "a { color: var(--a) ); }"},
        {"a held value's ]", "color: var(--a) ]", "a { color: var(--a) ]; }"},
        {"a } inside a function", "color: var(--a, })", "a { color: var(--a, }); }"},
        {"a } inside a block", "color: var(--a) [}]", "a { color: var(--a) [}]; }"},
    };
    for (size_t k = 0; k < sizeof(kCases) / sizeof(kCases[0]); k++) {
        garb_parsed_t prelude, block, back;
        (void)garb_parse_values("a", 1, &prelude);
        (void)garb_parse_values(kCases[k].declarations, strlen(kCases[k].declarations), &block);
        garb_rule_t rule = {.prelude = prelude.values, .nprelude = prelude.nvalues, .has_block = true,
                            .block = block.values, .nblock = block.nvalues};
        garb_status_t st;
        char *text = garb_rule_kind(&block, &rule, kWriteReading) == GARB_RULE_STYLE
            ? rule_text(&block, &rule, kWriteReading, &st) : NULL;
        int32_t rules = 0;
        if (text != NULL && garb_parse_sheet_text(text, strlen(text), &back) == GARB_OK) {
            for (int32_t i = 0; i < back.nitems; i++)
                rules += back.items[i].kind == GARB_ITEM_RULE;
            garb_free(&back);
        }
        writer_expect(kCases[k].what, text != NULL && strcmp(text, kCases[k].want) == 0 && rules == 1, text,
                      kCases[k].want);
        free(text);
        garb_free(&prelude);
        garb_free(&block);
    }
}

// A block of 1,024 declarations is tidied (cascade.h's contract); one of
// 1,025 is written with every declaration it keeps, an overridden one
// among them.
static void writer_tidy_limit(void)
{
    for (int count = 1024; count <= 1025; count++) {
        size_t cap = 64 + (size_t)count * 16;
        char *text = malloc(cap);
        size_t len = (size_t)sprintf(text, "a{color:red;color:blue;");
        for (int k = 2; k < count; k++)
            len += (size_t)sprintf(text + len, "margin-top:1px;");
        len += (size_t)sprintf(text + len, "}");
        garb_parsed_t r;
        (void)garb_parse_one_rule(text, len, &r);
        garb_status_t st;
        char *one = rule_text(&r, r.rule, kWriteReading, &st);
        bool red = one != NULL && strstr(one, "color: red;") != NULL;
        bool blue = one != NULL && strstr(one, "color: blue;") != NULL;
        int margins = 0;
        for (const char *at = one; at != NULL && (at = strstr(at, "margin-top")) != NULL; at++)
            margins++;
        bool ok = count == 1024 ? !red && blue && margins == 1 : red && blue && margins == count - 2;
        writer_expect(count == 1024 ? "a block at the tidying limit is tidied"
                                    : "a block past the tidying limit is written whole",
                      ok, one != NULL ? (red ? "color: red; kept" : "color: red; left out") : "(no text)",
                      count == 1024 ? "color: red; left out, one margin-top" : "color: red; kept, every margin-top");
        free(one);
        garb_free(&r);
        free(text);
    }
}

// Every allocation of a write failing alone (the read of a block, a
// selector list, a declaration's value, the writer's own flags): the
// answer is the whole text, or NO_MEMORY with nothing written and the
// owner marked, and nothing leaks. A grouping rule, whose rules' reads
// run short inside it, and a style rule. No failure here falls inside a
// style rule's own selector read, so writer_statuses cuts one short by
// the arena's cap.
static void writer_sweep(void)
{
    static const char *const kRules[] = {
        "@media print{a.b:not(.c),d>e{color:red;color:blue;margin:var(--m) 1px;--x:1;background:url(x.png)}"
        "@font-face{font-family:q;src:url(a.woff) format(\"woff\")}@keyframes k{from{opacity:0}50%{opacity:.5}}"
        "@supports (display:grid){f{grid-template-columns:repeat(3,1fr)}}g{}}",
        "a.b:not(.c) > d:nth-child(2n+1 of .e), :is(f, g h)::before{color:red;margin:var(--m) 1px;--x:1}",
    };
    size_t base = live, worst = 0;
    int failures = 0, short_ = 0;
    for (size_t k = 0; k < sizeof(kRules) / sizeof(kRules[0]); k++) {
        size_t rlen = strlen(kRules[k]);
        garb_parsed_t r;
        (void)garb_parse_one_rule(kRules[k], rlen, &r);
        char whole[2048];
        size_t len;
        allocations = 0;
        (void)garb_rule_write(&r, r.rule, kWriteReading, whole, sizeof(whole), &len);
        size_t most = allocations;
        worst += most;
        garb_free(&r);
        fail_single = true;
        for (size_t at = 1; at <= most; at++) {
            (void)garb_parse_one_rule(kRules[k], rlen, &r);
            char out[2048];
            allocations = 0;
            fail_at = at;
            garb_status_t st = garb_rule_write(&r, r.rule, kWriteReading, out, sizeof(out), &len);
            fail_at = 0;
            bool ok = st == GARB_OK ? strcmp(out, whole) == 0 && !r.incomplete
                                    : st == GARB_NO_MEMORY && len == 0 && out[0] == '\0' && r.incomplete;
            short_ += st == GARB_NO_MEMORY;
            if (!ok && failures++ == 0) {
                char what[64];
                snprintf(what, sizeof(what), "sweep %zu, allocation %zu failing", k, at);
                writer_expect(what, false, out, whole);
            }
            garb_free(&r);
        }
        fail_single = false;
    }
    if (live != base) {
        writer_expect("sweep leaked", false, NULL, NULL);
        live = base;
    }
    printf("libgarb writers sweep: each of %zu allocations of a write failed alone, %d answered NO_MEMORY, "
           "the rest the whole text%s\n", worst, short_, failures == 0 ? "" : " -- FAILED");
}

// The keyframes named `k` the sweep's page's #main has from a sheet, as
// garb_keyframes answers them: what no dump of winners holds.
static char *keyframes_answer(const char *text, size_t len)
{
    garb_parsed_t r;
    (void)garb_parse_sheet((const uint8_t *)text, len, NULL, NULL, &r);
    garb_sheet_in_t in = {.sheet = &r};
    garb_env_t env = {.width = 800, .height = 600};
    garb_cascade_t *c = garb_cascade(&in, 1, s_sweep_doc, env);
    char *out = NULL;
    size_t size = 0;
    FILE *to = open_memstream(&out, &size);
    const garb_keyframe_t *f;
    int32_t nf = garb_keyframes(c, by_id(s_sweep_doc->document, "main"), "k", 1, &f);
    fprintf(to, "%d keyframes\n", (int)nf);
    for (int32_t j = 0; j < nf; j++) {
        fprintf(to, "  %g%%:", f[j].offset * 100);
        for (int32_t s = 0; s < f[j].nsets; s++) {
            char val[512];
            garb_val_dump(&f[j].sets[s].value, val, sizeof(val));
            fprintf(to, "%s %s: %s", s ? ";" : "", garb_prop_name(f[j].sets[s].prop), val);
        }
        fputc('\n', to);
    }
    fclose(to);
    garb_cascade_free(c);
    garb_free(&r);
    return out;
}

// THE WRITER IS LOSSLESS TO THE CASCADE, over whole sheets: each corpus
// sheet's rules written (sheet_text) and parsed again give the cascade the
// sweep's dump of what it read (cascade_answer: every element's winners,
// and the faces) the sheet itself gave it; and hand sheets, each a form a
// writer once lost, give it that and #main's keyframes `k` too.
static void writer_whole_sheets(void)
{
    static const char *const kSheets[] = {"tools/garb_corpus/sweep.css", "tools/garb_corpus/garb-imported.css",
                                          "tools/garb_corpus/garb-linked.css"};
    static const char *const kHandSheets[] = {
        // A later declaration held on var() that a keyframe's reader
        // cannot replace: it falls back to the earlier one.
        "#main{animation-name:k}@keyframes k{to{opacity:.5;opacity:var(--missing)}}",
        // A closing bracket that closed nothing makes the held value
        // invalid when it is replaced.
        "p{--x:Arial;font-family:var(--x) )}",
        "p{--x:1px;margin:var(--x) ]}",
        // A unicode-range whose number has an exponent of its own: the
        // unit after it needs no escape, and an escape refuses the range.
        "@font-face{font-family:x;src:url(x);unicode-range:U+1e0e3}",
        // `--` before `>`, which written together read as `-->`.
        "@supports selector(--/**/> p) { p { color:red } }",
    };
    os64_html_options_t opt = os64_html_options_default();
    os64_html_parser_t *hp = os64_html_parser_new(&opt);
    os64_html_parser_feed(hp, kSweepPage, sizeof(kSweepPage) - 1);
    s_sweep_doc = os64_html_parser_finish(hp);
    for (size_t k = 0; k < sizeof(kHandSheets) / sizeof(kHandSheets[0]); k++) {
        const char *text = kHandSheets[k];
        char *written = sheet_text(text, strlen(text), kWriteReading);
        bool inc_a = false, inc_b = false;
        char *a = cascade_answer(text, strlen(text), &inc_a);
        char *b = written != NULL ? cascade_answer(written, strlen(written), &inc_b) : NULL;
        char *ka = keyframes_answer(text, strlen(text));
        char *kb = written != NULL ? keyframes_answer(written, strlen(written)) : NULL;
        char what[160];
        snprintf(what, sizeof(what), "whole sheet %s", text);
        writer_expect(what, b != NULL && !inc_a && !inc_b && strcmp(a, b) == 0, written, text);
        snprintf(what, sizeof(what), "whole sheet %s: keyframes", text);
        writer_expect(what, kb != NULL && strcmp(ka, kb) == 0, kb, ka);
        free(a);
        free(b);
        free(ka);
        free(kb);
        free(written);
    }
    for (size_t k = 0; k < sizeof(kSheets) / sizeof(kSheets[0]); k++) {
        FILE *f = fopen(kSheets[k], "rb");
        if (f == NULL) {
            writer_expect(kSheets[k], false, "(cannot open)", NULL);
            continue;
        }
        static char text[1 << 20];
        size_t len = fread(text, 1, sizeof(text), f);
        fclose(f);
        char *written = sheet_text(text, len, kWriteReading);
        bool inc_a = false, inc_b = false;
        char *a = cascade_answer(text, len, &inc_a);
        char *b = written != NULL ? cascade_answer(written, strlen(written), &inc_b) : NULL;
        char what[128];
        snprintf(what, sizeof(what), "whole sheet %s", kSheets[k]);
        writer_expect(what, b != NULL && !inc_a && !inc_b && strcmp(a, b) == 0, b, a);
        if (b != NULL && strcmp(a, b) == 0)
            printf("libgarb writers: %s written rule by rule, %zu bytes, cascades as the sheet does\n", kSheets[k],
                   strlen(written));
        free(a);
        free(b);
        free(written);
    }
    os64_html_document_free(s_sweep_doc);
    s_sweep_doc = NULL;
}

static int writers(void)
{
    writer_cases();
    writer_values();
    writer_adjacent();
    writer_selectors();
    writer_truncation();
    writer_statuses();
    writer_hand_made();
    writer_tidy_limit();
    writer_sweep();
    writer_whole_sheets();
    printf("libgarb writers: %zu rule cases, %zu value cases, %zu selector cases, %d failed\n",
           sizeof(kWriterCases) / sizeof(kWriterCases[0]), sizeof(kValueCases) / sizeof(kValueCases[0]),
           sizeof(kSelectorCases) / sizeof(kSelectorCases[0]), s_writer_failures);
    return s_writer_failures == 0 ? 0 : 1;
}
