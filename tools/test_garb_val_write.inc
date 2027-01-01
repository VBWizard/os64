/* THE VALUE WRITER'S WALK (garb_val_write, garb_decl_splits): what the
 * writer writes, libgarb reads back as the same value.
 *
 * Every name libgarb reads a declaration by (garb_prop_name_at: the
 * longhands, the shorthands, the aliases, the flow-relative names) is given
 * every sample below, in standards mode and in quirks mode; its own grammar
 * takes the ones it takes. For each declaration read, each longhand it sets
 * is written and the text read again as that longhand, under the same
 * reading, which must set that longhand alone to the same value (same_val:
 * the same structure, numbers bit for bit, keywords and text byte for
 * byte). A shorthand's longhands are written as the style split writes
 * them, which is the path that matters.
 *
 * The writer may refuse only what it says it refuses: a value holding an
 * image, a colour rgb() would clamp, a longhand outside the written
 * families. Any other refusal fails the walk, so a refusal cannot hide a
 * kind the writer gets wrong. The families whose readings drop a part
 * (font, text-decoration) must be refused by garb_decl_splits
 * unless given a CSS-wide keyword, and every longhand a written shorthand
 * sets must have taken at least one sample that is not a CSS-wide keyword,
 * or the walk names it: coverage cannot shrink quietly. Values no reading
 * makes, built by hand, hold the refusals no sample can reach
 * (val_write_refusals), and a colour's text is pinned to what Chrome 159
 * writes, which no round trip can see when the reading loses a keyword
 * (val_write_colours). */

static const char *const kWalkNumbers[] = {
    "0", "-0", "1", "-1", "0.5", "-2.75", "1.0000001", "2.5e-7", "1e-7", "1e300", "-1e300",
    "123456", "1234567", "0.1", "0.3", "1e21", "1e23", "9007199254740993", "123.456789",
    "1e6", "1.7976931348623157e308", "1e-320", "0.000001", "0.0001234", "3.14159265358979",
    "100000000000000000000000000", "0.30000000000000004", "4", "2",
};
static const char *const kWalkUnits[] = {"", "px", "%", "em", "s", "ms", "deg", "fr"};
static const char *const kWalkOtherUnits[] = {"rem", "ex", "ch", "vw", "vh", "vmin", "vmax", "pt",
                                              "pc", "cm", "mm", "in", "Q", "grad", "rad", "turn",
                                              "PX", "Em"};
static const char *const kWalkSamples[] = {
    // calc() and the comparisons
    "calc(1px + 2em)", "calc(100% - 10px)", "calc(2 * 3px)", "calc(1px / 3)",
    "calc((1px + 2%) * 2)", "min(10%, 3px)", "max(1px, 2em, 3vw)", "clamp(1px, 50%, 10px)",
    "calc(1px + min(2%, 3px))", "calc(-1px - -2px)", "calc(5px)", "calc(50%)",
    "calc(1.0000001px + 2.5e-7em)", "calc(1s + 2ms)", "calc(1deg + 1rad)", "calc(2 * 3)",
    "calc(50% + 0px)", "calc(100% - (1px + 2em))", "calc(1px * 2 / 4)", "calc(2)",
    "calc(1e300px + 1px)", "min(1px, max(2px, 3%))", "calc(3 / 2 * 1em)",
    // colours
    "red", "Red", "#0f08", "#12345678", "#abc", "rgb(1.5, 2.25, 3.125)", "rgba(0, 0, 0, 0.5)",
    "rgb(255 255 255 / 0.3)", "rgb(300, -5, 0)", "hsl(120 50% 50%)", "hwb(10 20% 30%)",
    "currentcolor", "currentColor", "transparent", "color(srgb 1 0 0)", "lab(50 20 30)",
    "rgb(0.1, 0.2, 0.3)", "rgba(1, 2, 3, 1e-7)", "rgb(255 0 0 / 50%)", "rebeccapurple",
    // keywords
    "auto", "none", "normal", "solid", "dashed", "dotted", "double", "hidden", "inset",
    "outset", "groove", "ridge", "thin", "medium", "thick", "visible", "scroll", "clip",
    "row", "column", "row-reverse", "column-reverse", "wrap", "nowrap", "wrap-reverse",
    "center", "start", "end", "flex-start", "flex-end", "self-start", "self-end", "stretch",
    "baseline", "first baseline", "last baseline", "space-between", "space-around",
    "space-evenly", "safe center", "unsafe end", "left", "right", "top", "bottom", "legacy",
    "legacy left", "right legacy", "content", "min-content", "max-content", "fit-content",
    "infinite", "alternate", "reverse", "alternate-reverse", "forwards", "backwards", "both",
    "paused", "running", "ease", "linear", "ease-in", "ease-out", "ease-in-out",
    "step-start", "step-end", "disc", "circle", "square", "decimal", "lower-roman",
    "DISC", "inside", "outside", "invert", "span", "repeat", "no-repeat", "repeat-x",
    "repeat-y", "space", "round", "repeat space", "cover", "contain", "border-box",
    "padding-box", "content-box", "fill-box", "stroke-box", "view-box", "no-clip", "add",
    "subtract", "intersect", "exclude", "alpha", "luminance", "match-source", "dense",
    "row dense", "AUTO", "Solid", "no-common-ligatures", "small-caps common-ligatures",
    // the CSS-wide keywords
    "inherit", "initial", "unset", "revert", "revert-layer", "INHERIT",
    // easing functions
    "cubic-bezier(0.1, 0.7, 1, 0.1)", "cubic-bezier(0, -1e7, 1, 2.5e-7)", "steps(4)",
    "steps(4, jump-start)", "steps(2, jump-none)", "steps(1, end)", "steps(3, START)",
    "cubic-bezier(0.3333333333333333, 0, 1, 1.0000001)",
    // names and strings
    "foo", "Foo", "-foo", "--x", "\\31 abc", "a\\ b", "h\xc3\xa9llo", "\"h\xc3\xa9llo\"",
    "\"a b\"", "\"quo\\\"te\"", "\"back\\\\slash\"", "\"none\"", "\"default\"",
    "\"initial\"", "\"a\\a b\"", "\"\"", "\"\\2022\"", "\"x\"", "'single'", "default",
    "\"span\"",
    // urls
    "url(a.png)", "url(\"a b.png\")", "url('q\"uote.png')", "url(x\\ y)", "url()",
    "url(\"\")",
    // grid lines
    "span 2", "span foo", "span \"x\"", "2 foo", "-3", "span 1e3", "1e3", "span 2.0",
    "1 / 3", "span 2 / foo", "foo / span bar", "auto / -1", "span 2 / a", "1 / 2 / 3 / 4",
    "a / b / c", "a / b", "Foo / foo",
    // images, which the writer refuses
    "linear-gradient(red, blue)", "image-set(\"a.png\" 1x)", "radial-gradient(red, blue)",
    "url(a.png), linear-gradient(red, blue)",
    // comma layers
    "1s, 2s", "a, b", "none, url(a.png)", "ease, steps(2)", "0s, 1e-7s, 1.0000001s",
    "running, paused", "1, infinite, 2.5", "\"x\", y, \"none\"", "center, left",
    "10px 20px, left", "repeat-x, space round", "border-box, content-box", "add, exclude",
    "alpha, luminance", "auto, cover, 10px auto",
    // sides, corners, borders
    "1px 2px", "1px 2px 3px", "1px 2px 3px 4px", "auto 10%",
    "calc(1px + 2em) min(10%, 3px)", "1.0000001px 2.5e-7px", "1px -2px 3e-7px auto",
    "1px solid red", "thin dashed rgb(1.5, 2, 3)", "medium none currentcolor",
    "red solid", "5px rgb(300, 0, 0) dotted", "solid dashed", "red green",
    "#0f08 hsl(120 50% 50%) color(srgb 1 0 0) lab(50 20 30)", "thin medium thick 3px",
    "thick dotted invert", "1px 2px / 3px", "10% 20% 30% 40% / 1px 2px 3px 4px",
    "1px / 2px 3px", "calc(1px + 2%) 3em",
    // flex and alignment
    "1 2", "1 2 3px", "2 30%", "0 0 auto", "1 1 content", "1e-7 2.5e-7 calc(1px + 2%)",
    "row wrap", "column-reverse nowrap", "wrap row", "normal 5%", "1px 2.5e-7%",
    "center start", "first baseline end", "safe center unsafe end", "stretch legacy left",
    "hidden scroll", "visible clip", "auto hidden",
    // lists
    "url(\"a b.png\") inside", "square outside none", "\"\\2022\" inside", "none inside",
    "inside url(a.png) circle", "none none", "foo url(a.png)", "linear-gradient(red, blue) disc",
    // animations
    "1s \"quoted name\", 2s plain", "slide 2s ease-in 1s infinite alternate both paused",
    "3s steps(4, jump-start) 2 reverse forwards", "1s cubic-bezier(0.1, 0.7, 1, 0.1) 0.5s",
    "x 1e-7s", "\"none\" 1s", "ease ease", "1s 2s 3 \"a b\"", "none 1s, \"none\" 2s",
    "1s linear infinite \\31 x", "h\xc3\xa9llo 2.5e-7s", "infinite 1e15 1s",
    "1e13s", "1e12ms",
    // positions
    "right 10px top 5%", "left 3em bottom calc(1px + 2em)", "10px 20px", "right 10px top",
    "bottom 10px right", "center top", "right calc(1px + 2em) bottom 1.0000001px",
    "top", "right", "50% center", "left -2.5e-7px top 1e300px",
    // masks
    "url(a.png) luminance", "url(a.png) center / contain no-repeat border-box content-box subtract",
    "url(a.png) no-clip", "url(a.png), none", "content-box no-clip",
    "repeat-x left 10px top 20px / 5px auto padding-box alpha intersect",
    "none center / 1px 2px round space fill-box", "border-box padding-box",
    "url(\"a b.png\") 10% 20% / auto 5em",
    // backgrounds, an attachment in each
    "fixed", "local", "Fixed", "scroll, fixed, local", "red fixed", "rgba(1, 2, 3, 0.5) local",
    "url(a.png) fixed", "url(a.png) local repeat-y right 10px top / cover content-box text",
    "url(a.png) fixed, none scroll, rgb(1, 2, 3)", "fixed red", "local border-box padding-box",
    "linear-gradient(red, blue) fixed", "url(a.png) 1px 2px / 3px fixed no-repeat green",
};

typedef struct {
    int checked, written, refused_ok, failed;
    bool covered[GARB_NPROPS];
} WalkTally;

static bool val_bits_equal(double a, double b)
{
    uint64_t x, y;
    memcpy(&x, &a, sizeof(x));
    memcpy(&y, &b, sizeof(y));
    return x == y;
}

static bool same_val(const garb_val_t *a, const garb_val_t *b);

static bool same_calc(const garb_calc_t *a, const garb_calc_t *b)
{
    if (a->op != b->op || a->nargs != b->nargs)
        return false;
    if (a->op == GARB_CALC_LEAF)
        return same_val(&a->leaf, &b->leaf);
    for (int32_t k = 0; k < a->nargs; k++) {
        if ((a->op == GARB_CALC_SUM || a->op == GARB_CALC_PRODUCT) && a->invert[k] != b->invert[k])
            return false;
        if (!same_calc(a->args[k], b->args[k]))
            return false;
    }
    return true;
}

static bool same_text(const char *a, size_t na, const char *b, size_t nb)
{
    return na == nb && (na == 0 || memcmp(a, b, na) == 0);
}

static bool same_val(const garb_val_t *a, const garb_val_t *b)
{
    if (a->kind != b->kind || a->nitems != b->nitems || (a->nitems > 0 && a->comma != b->comma))
        return false;
    if ((a->keyword == NULL) != (b->keyword == NULL) ||
        (a->keyword != NULL && strcmp(a->keyword, b->keyword) != 0))
        return false;
    for (int32_t k = 0; k < a->nitems; k++)
        if (!same_val(&a->items[k], &b->items[k]))
            return false;
    switch (a->kind) {
    case GARB_V_LENGTH: case GARB_V_ANGLE: case GARB_V_TIME:
        if (a->nitems == 0 && a->unit != b->unit)
            return false;
        return a->nitems > 0 || val_bits_equal(a->number, b->number);
    case GARB_V_PERCENTAGE: case GARB_V_NUMBER:
        return val_bits_equal(a->number, b->number);
    case GARB_V_COLOR:
        return a->color.current == b->color.current && a->color.keyword == b->color.keyword &&
               (a->color.current ||
                (val_bits_equal(a->color.r, b->color.r) && val_bits_equal(a->color.g, b->color.g) &&
                 val_bits_equal(a->color.b, b->color.b) && val_bits_equal(a->color.a, b->color.a)));
    case GARB_V_URL: case GARB_V_STRING: case GARB_V_IMAGE:
        return same_text(a->text, a->len, b->text, b->len);
    case GARB_V_CALC:
        return same_calc(a->calc, b->calc);
    default:
        return true;
    }
}

// Whether the writer may refuse `v`: it holds an image, or a colour
// outside what rgb() keeps.
static bool walk_may_refuse(const garb_val_t *v)
{
    if (v->kind == GARB_V_IMAGE)
        return true;
    if (v->kind == GARB_V_COLOR && !v->color.current) {
        const double ch[4] = {v->color.r, v->color.g, v->color.b, v->color.a};
        for (int k = 0; k < 4; k++)
            if (!(ch[k] >= 0 && ch[k] <= (k < 3 ? 255 : 1)))
                return true;
    }
    for (int32_t k = 0; k < v->nitems; k++)
        if (walk_may_refuse(&v->items[k]))
            return true;
    return false;
}

// One longhand's value, written and read back as that longhand.
static void walk_one(WalkTally *t, garb_reading_t how, const char *decl_text, garb_prop_t prop,
                     const garb_val_t *v, bool expect_written)
{
    char text[4096];
    t->checked++;
    size_t len = garb_val_write(prop, v, text, sizeof(text));
    if (len == GARB_WRITE_REFUSED) {
        if (text[0] != '\0') {
            printf("val-write: %s: %s refused but left text \"%s\"\n", decl_text, garb_prop_name(prop), text);
            t->failed++;
        } else if (expect_written && !walk_may_refuse(v) && v->kind != GARB_V_WIDE) {
            char dump[512];
            garb_val_dump(v, dump, sizeof(dump));
            printf("val-write: %s%s: %s refused %s\n", how.quirks ? "quirks " : "", decl_text,
                   garb_prop_name(prop), dump);
            t->failed++;
        } else {
            t->refused_ok++;
        }
        return;
    }
    if (len >= sizeof(text)) {
        printf("val-write: %s: %s wrote %zu bytes, past the walk's buffer\n", decl_text, garb_prop_name(prop), len);
        t->failed++;
        return;
    }
    if (!expect_written && v->kind != GARB_V_WIDE) {
        printf("val-write: %s: %s wrote \"%s\" for a longhand outside the written families\n",
               decl_text, garb_prop_name(prop), text);
        t->failed++;
        return;
    }
    // snprintf's contract: the length asked for whatever the cap, and a
    // cut text ends in a NUL inside it.
    char small[4];
    memset(small, 'x', sizeof(small));
    if (garb_val_write(prop, v, NULL, 0) != len || garb_val_write(prop, v, small, sizeof(small)) != len ||
        memchr(small, '\0', sizeof(small)) == NULL) {
        printf("val-write: %s: %s broke snprintf's contract\n", decl_text, garb_prop_name(prop));
        t->failed++;
        return;
    }
    char again[4352];
    int n = snprintf(again, sizeof(again), "%s: %s", garb_prop_name(prop), text);
    garb_parsed_t r;
    garb_set_t sets[GARB_SETS_MAX];
    int32_t got = GARB_DECL_INVALID;
    if (garb_parse_one_declaration(again, (size_t)n, &r) == GARB_OK)
        got = garb_read_declaration(&r, &r.decl, how, sets);
    if (got != 1 || sets[0].prop != prop || !same_val(&sets[0].value, v)) {
        char was[512], now[512] = "";
        garb_val_dump(v, was, sizeof(was));
        if (got == 1)
            garb_val_dump(&sets[0].value, now, sizeof(now));
        printf("val-write: %s%s: %s wrote \"%s\": read back %d sets (%s), was %s\n",
               how.quirks ? "quirks " : "", decl_text, garb_prop_name(prop), text, (int)got, now, was);
        t->failed++;
    } else {
        t->written++;
        if (v->kind != GARB_V_WIDE)
            t->covered[prop] = true;
    }
    garb_free(&r);
}

static bool walk_name_drops(const char *name)
{
    return strcmp(name, "font") == 0 || strcmp(name, "text-decoration") == 0;
}

// One declaration: each longhand it sets through the writer.
static void walk_decl(WalkTally *t, garb_reading_t how, const char *name, const char *value,
                      const bool *written)
{
    char decl_text[1024];
    int n = snprintf(decl_text, sizeof(decl_text), "%s: %s", name, value);
    garb_parsed_t r;
    if (garb_parse_one_declaration(decl_text, (size_t)n, &r) != GARB_OK) {
        garb_free(&r);
        return;
    }
    garb_set_t sets[GARB_SETS_MAX];
    int32_t got = garb_read_declaration(&r, &r.decl, how, sets);
    if (got > 0) {
        bool wide = true;
        for (int32_t k = 0; k < got; k++)
            wide = wide && sets[k].value.kind == GARB_V_WIDE;
        bool splits = garb_decl_splits(&r.decl, how.modern_off, sets, got);
        if (splits != (wide || !walk_name_drops(name))) {
            printf("val-write: %s: garb_decl_splits answered %s\n", decl_text, splits ? "yes" : "no");
            t->failed++;
        }
        if (splits)
            for (int32_t k = 0; k < got; k++)
                walk_one(t, how, decl_text, sets[k].prop, &sets[k].value, written[sets[k].prop]);
    }
    garb_free(&r);
}

// Values no reading makes today, built by hand, which the writer must
// refuse all the same: a colour past rgb()'s range (rgb() clamps, and no
// colour function libgarb reads goes past it), a NaN, and each refused
// kind given to a written longhand. And a CSS-wide keyword is written for
// a longhand outside the written families, and garb_decl_splits answers
// for a reading with modern_off, which the walk does not read with.
static int val_write_refusals(void)
{
    int failed = 0;
    char out[64];
    garb_val_t v;
    struct { const char *what; garb_prop_t prop; garb_vkind_t kind; double number, r, a; } rows[] = {
        {"a red channel past 255", GARB_BORDER_TOP_COLOR, GARB_V_COLOR, 0, 255.5, 1},
        {"a negative red channel", GARB_BORDER_TOP_COLOR, GARB_V_COLOR, 0, -0.5, 1},
        {"an alpha past 1", GARB_OUTLINE_COLOR, GARB_V_COLOR, 0, 0, 1.5},
        {"a NaN channel", GARB_OUTLINE_COLOR, GARB_V_COLOR, 0, NAN, 1},
        {"a NaN length", GARB_MARGIN_TOP, GARB_V_LENGTH, NAN, 0, 1},
        {"an image", GARB_LIST_STYLE_IMAGE, GARB_V_IMAGE, 0, 0, 1},
        {"a track list", GARB_MARGIN_TOP, GARB_V_TRACKS, 0, 0, 1},
        {"a transform list", GARB_MARGIN_TOP, GARB_V_FUNCTIONS, 0, 0, 1},
        {"a ratio", GARB_FLEX_GROW, GARB_V_RATIO, 0, 0, 1},
        {"a longhand outside the families", GARB_COLOR, GARB_V_LENGTH, 1, 0, 1},
    };
    for (size_t k = 0; k < sizeof(rows) / sizeof(rows[0]); k++) {
        memset(&v, 0, sizeof(v));
        v.kind = rows[k].kind;
        v.number = rows[k].number;
        v.color.r = rows[k].r;
        v.color.a = rows[k].a;
        v.text = "linear-gradient";
        v.len = strlen(v.text);
        memset(out, 'x', sizeof(out));
        if (garb_val_write(rows[k].prop, &v, out, sizeof(out)) != GARB_WRITE_REFUSED || out[0] != '\0') {
            printf("val-write: %s was not refused\n", rows[k].what);
            failed = 1;
        }
    }
    memset(&v, 0, sizeof(v));
    v.kind = GARB_V_WIDE;
    v.keyword = "inherit";
    if (garb_val_write(GARB_COLOR, &v, out, sizeof(out)) != 7 || strcmp(out, "inherit") != 0) {
        printf("val-write: a CSS-wide keyword outside the families was not written\n");
        failed = 1;
    }
    // A reading with modern_off drops `background`'s attachment, so the
    // shorthand does not split there, but for a CSS-wide keyword; with the
    // switch on it splits.
    static const struct { const char *decl; bool off, on; } kSplits[] = {
        {"background: red", false, true}, {"background: url(a.png) fixed red", false, true},
        {"background: inherit", true, true}, {"background-position: 1px 2px", true, true},
    };
    for (size_t k = 0; k < sizeof(kSplits) / sizeof(kSplits[0]); k++) {
        for (int off = 0; off < 2; off++) {
            garb_reading_t how = {.modern_off = off == 1};
            garb_parsed_t r;
            garb_set_t sets[GARB_SETS_MAX];
            bool splits = false;
            if (garb_parse_one_declaration(kSplits[k].decl, strlen(kSplits[k].decl), &r) == GARB_OK) {
                int32_t got = garb_read_declaration(&r, &r.decl, how, sets);
                splits = got > 0 && garb_decl_splits(&r.decl, how.modern_off, sets, got);
            }
            garb_free(&r);
            if (splits != (off ? kSplits[k].off : kSplits[k].on)) {
                printf("val-write: %s %s modern_off: garb_decl_splits answered %s\n", kSplits[k].decl,
                       off ? "with" : "without", splits ? "yes" : "no");
                failed = 1;
            }
        }
    }
    return failed;
}

// A colour's text. The walk catches a writer that gives a keyword the
// reading did not keep, or loses one it kept, because same_val compares
// the keyword; it cannot catch a reading that never keeps one, since the
// writer then writes rgb() and reads back the same value. So each form is
// pinned to what Chrome 159 gives back: a keyword as the keyword,
// lowercase, an omitted background colour as `transparent`, and any other
// colour as rgb(), a hex that names a colour too. And same_val must tell
// `red` from `#f00`, or the walk passes a writer that loses the keyword.
static int val_write_colours(void)
{
    int failed = 0;
    static const struct { const char *decl; garb_prop_t prop; const char *want; } kColours[] = {
        {"background-color: blue", GARB_BACKGROUND_COLOR, "blue"},
        {"background-color: BLUE", GARB_BACKGROUND_COLOR, "blue"},
        {"background-color: RebeccaPurple", GARB_BACKGROUND_COLOR, "rebeccapurple"},
        {"background-color: transparent", GARB_BACKGROUND_COLOR, "transparent"},
        {"background-color: currentColor", GARB_BACKGROUND_COLOR, "currentcolor"},
        {"background-color: #00f", GARB_BACKGROUND_COLOR, "rgb(0, 0, 255)"},
        {"background-color: #f00", GARB_BACKGROUND_COLOR, "rgb(255, 0, 0)"},
        {"background-color: rgb(0 0 255)", GARB_BACKGROUND_COLOR, "rgb(0, 0, 255)"},
        {"background-color: hsl(240 100% 50%)", GARB_BACKGROUND_COLOR, "rgb(0, 0, 255)"},
        {"background-color: rgba(0, 0, 0, 0)", GARB_BACKGROUND_COLOR, "rgba(0, 0, 0, 0)"},
        {"background: url(a.png)", GARB_BACKGROUND_COLOR, "transparent"},
        {"border: 1px solid blue", GARB_BORDER_TOP_COLOR, "blue"},
    };
    const garb_reading_t standard = {0};
    for (size_t k = 0; k < sizeof(kColours) / sizeof(kColours[0]); k++) {
        char out[64] = "";
        garb_parsed_t r;
        garb_set_t sets[GARB_SETS_MAX];
        int32_t got = GARB_DECL_INVALID;
        if (garb_parse_one_declaration(kColours[k].decl, strlen(kColours[k].decl), &r) == GARB_OK)
            got = garb_read_declaration(&r, &r.decl, standard, sets);
        for (int32_t j = 0; j < got; j++)
            if (sets[j].prop == kColours[k].prop)
                garb_val_write(sets[j].prop, &sets[j].value, out, sizeof(out));
        garb_free(&r);
        if (strcmp(out, kColours[k].want) != 0) {
            printf("val-write: %s: %s wrote \"%s\", not \"%s\"\n", kColours[k].decl,
                   garb_prop_name(kColours[k].prop), out, kColours[k].want);
            failed = 1;
        }
    }
    static const char *const kRed[] = {"background-color: red", "background-color: #f00"};
    garb_val_t red[2];
    for (int k = 0; k < 2; k++) {
        garb_parsed_t r;
        garb_set_t sets[GARB_SETS_MAX];
        memset(&red[k], 0, sizeof(red[k]));
        if (garb_parse_one_declaration(kRed[k], strlen(kRed[k]), &r) == GARB_OK &&
            garb_read_declaration(&r, &r.decl, standard, sets) == 1)
            red[k] = sets[0].value; // a colour holds nothing in the parse's arena
        garb_free(&r);
    }
    if (red[0].kind != GARB_V_COLOR || red[1].kind != GARB_V_COLOR || same_val(&red[0], &red[1])) {
        printf("val-write: same_val did not tell `red` from `#f00`\n");
        failed = 1;
    }
    return failed;
}

static int val_write_walk(void)
{
    // The written families' longhands: what each shorthand sets (a
    // declaration of it given `initial` sets them all), but those whose
    // readings drop a part. CSSOM also writes ordered variation lists.
    bool written[GARB_NPROPS] = {[GARB_FONT_VARIATION_SETTINGS] = true};
    const garb_reading_t standard = {0};
    for (int32_t k = GARB_NPROPS; garb_prop_name_at(k) != NULL; k++) {
        const char *name = garb_prop_name_at(k);
        if (walk_name_drops(name))
            continue;
        char text[256];
        int n = snprintf(text, sizeof(text), "%s: initial", name);
        garb_parsed_t r;
        garb_set_t sets[GARB_SETS_MAX];
        if (garb_parse_one_declaration(text, (size_t)n, &r) == GARB_OK) {
            int32_t got = garb_read_declaration(&r, &r.decl, standard, sets);
            for (int32_t j = 0; got > 1 && j < got; j++)
                written[sets[j].prop] = true;
        }
        garb_free(&r);
    }
    WalkTally t;
    memset(&t, 0, sizeof(t));
    static char sample[256];
    for (int q = 0; q < 2; q++) {
        garb_reading_t how = {.quirks = q == 1};
        walk_decl(&t, how, "font-variation-settings", "'wght' 410.5, 'FILL' 1, 'wght' -0.125", written);
        for (int32_t k = 0; garb_prop_name_at(k) != NULL; k++) {
            const char *name = garb_prop_name_at(k);
            for (size_t i = 0; i < sizeof(kWalkNumbers) / sizeof(kWalkNumbers[0]); i++) {
                for (size_t u = 0; u < sizeof(kWalkUnits) / sizeof(kWalkUnits[0]); u++) {
                    snprintf(sample, sizeof(sample), "%s%s", kWalkNumbers[i], kWalkUnits[u]);
                    walk_decl(&t, how, name, sample, written);
                }
                for (size_t u = 0; i < 4 && u < sizeof(kWalkOtherUnits) / sizeof(kWalkOtherUnits[0]); u++) {
                    snprintf(sample, sizeof(sample), "%s%s", kWalkNumbers[i], kWalkOtherUnits[u]);
                    walk_decl(&t, how, name, sample, written);
                }
            }
            for (size_t i = 0; i < sizeof(kWalkSamples) / sizeof(kWalkSamples[0]); i++)
                walk_decl(&t, how, name, kWalkSamples[i], written);
        }
    }
    // Numbers the reading rounds twice: every alpha a hex colour can give
    // (its byte over 255), and numbers of nineteen digits at exponents
    // from tiny to huge, from a fixed seed.
    for (int alpha = 0; alpha < 256; alpha++) {
        snprintf(sample, sizeof(sample), "#0a141e%02x", alpha);
        walk_decl(&t, standard, "border-top-color", sample, written);
    }
    uint64_t seed = 0x9e3779b97f4a7c15ull;
    for (int i = 0; i < 4000; i++) {
        seed = seed * 6364136223846793005ull + 1442695040888963407ull;
        uint64_t mantissa = 1000000000000000000ull + (seed >> 1) % 8999999999999999999ull;
        int exponent = (int)((seed >> 40) % 700) - 350;
        snprintf(sample, sizeof(sample), "%llue%dpx", (unsigned long long)mantissa, exponent);
        walk_decl(&t, standard, "margin-top", sample, written);
        snprintf(sample, sizeof(sample), "0.%llu", (unsigned long long)mantissa);
        walk_decl(&t, standard, "flex-grow", sample, written);
    }
    int uncovered = 0;
    for (int32_t p = 0; p < GARB_NPROPS; p++)
        if (written[p] && !t.covered[p]) {
            printf("val-write: %s, a written longhand, took no sample\n", garb_prop_name((garb_prop_t)p));
            uncovered++;
        }
    int nwritten = 0;
    for (int32_t p = 0; p < GARB_NPROPS; p++)
        nwritten += written[p];
    t.failed += val_write_refusals();
    t.failed += val_write_colours();
    printf("libgarb val-write: %d values checked, %d written and read back, %d refused as the writer "
           "says it refuses, over %d written longhands%s\n",
           t.checked, t.written, t.refused_ok, nwritten,
           t.failed || uncovered ? " -- FAILED" : "");
    return t.failed || uncovered ? 1 : 0;
}
