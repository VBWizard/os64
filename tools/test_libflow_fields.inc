// A text field's box (FORMS_PAINT.md § 6, P3a): the chapter's declarations
// for a text field, what an author's rule takes from them, which box the
// field is drawn in (flow_style_t.field), and the size it is laid out at.

// The line the cascade's dump gives `tag`'s first element, cut at the
// newline, into `out`.
static void field_line(const char *dump, const char *tag, char *out, size_t cap)
{
    out[0] = '\0';
    if (dump == NULL)
        return;
    size_t n = strlen(tag);
    for (const char *at = dump; *at != '\0';) {
        const char *s = at;
        while (*s == ' ')
            s++;
        const char *end = strchr(s, '\n');
        if (end == NULL)
            end = s + strlen(s);
        if (strncmp(s, tag, n) == 0 && s[n] == ' ') {
            snprintf(out, cap, "%.*s", (int)(end - s), s);
            return;
        }
        at = *end != '\0' ? end + 1 : end;
    }
}

// The cascade's dump of `html`'s first `tag` is `want`.
static void field_style(const char *name, const char *html, const char *tag, const char *want)
{
    char *got = cascade_dump_of(html, 800, 600);
    char line[512], detail[1200];
    field_line(got, tag, line, sizeof(line));
    snprintf(detail, sizeof(detail), "got \"%s\", want \"%s\"", line, want);
    expect(name, strcmp(line, want) == 0, detail);
    free(got);
}

// The layout dump of `html` at `zoom` holds `want` (a box's line, its
// newline included).
static void field_box(const char *name, const char *html, uint32_t zoom, const char *want)
{
    uint32_t was = kEnv.zoom;
    kEnv.zoom = zoom;
    char *got = cascade_layout_of(html, 800);
    kEnv.zoom = was;
    bool ok = got != NULL && strstr(got, want) != NULL;
    expect(name, ok, NULL);
    if (!ok)
        fprintf(stderr, "---- want a line\n%s---- got\n%s----\n", want, got ? got : "(null)\n");
    free(got);
}

static void field_computed(const char *name, const char *html, const char *id, int32_t prop,
                           const char *want)
{
    Sheeted p;
    sheeted_open(&p, html, 800, 600);
    flow_tree_t *tree = flow_layout(p.doc, p.page, 800, &p.env);
    flow_computed_t *c = tree != NULL ? flow_computed_new(tree, &p.env, computed_find(p.doc->document, id), NULL)
                                      : NULL;
    if (c != NULL)
        computed_is(c, name, prop, want);
    else
        expect(name, false, "no layout");
    flow_computed_free(c);
    flow_free(tree);
    sheeted_close(&p);
}

static void field_cases(void)
{
    // The chapter's declarations, Chrome's (FORMS_PAINT.md § 6's table).
    field_style("field: a text input's box and text", "<!doctype html><input>", "input",
                "input inline-block font=sans size=13.33 color=#000000 bg=#ffffff padding=1/2/1/2 "
                "border=2:inset:#767676 field=well");
    field_style("field: a number input's box is a text field's", "<!doctype html><input type=number>", "input",
                "input inline-block font=sans size=13.33 color=#000000 bg=#ffffff padding=1/2/1/2 "
                "border=2:inset:#767676 field=well");
    field_style("field: an input of an unknown type is a text field", "<!doctype html><input type=frob>",
                "input",
                "input inline-block font=sans size=13.33 color=#000000 bg=#ffffff padding=1/2/1/2 "
                "border=2:inset:#767676 field=well");
    field_style("field: a search field is sized by its border box", "<!doctype html><input type=search>",
                "input",
                "input inline-block font=sans size=13.33 color=#000000 bg=#ffffff padding=1/2/1/2 "
                "border=2:inset:#767676 border-box field=well");
    field_style("field: a textarea's box and its monospace text", "<!doctype html><textarea></textarea>",
                "textarea",
                "textarea inline-block font=mono size=13.33 color=#000000 bg=#ffffff padding=2/2/2/2 "
                "border=1:solid:#767676 field=well");
    field_style("field: a disabled field's colours, the box's at 0.3",
                "<!doctype html><input disabled>", "input",
                "input inline-block font=sans size=13.33 color=#545454 bg=#efefef/77 padding=1/2/1/2 "
                "border=2:inset:#767676/77 field=well");
    field_style("field: a disabled fieldset disables its field", "<!doctype html><fieldset disabled><input>",
                "input",
                "input inline-block font=sans size=13.33 color=#545454 bg=#efefef/77 padding=1/2/1/2 "
                "border=2:inset:#767676/77 field=well");
    field_style("field: but not one in its first legend",
                "<!doctype html><fieldset disabled><legend><input></legend></fieldset>", "input",
                "input inline-block font=sans size=13.33 color=#000000 bg=#ffffff padding=1/2/1/2 "
                "border=2:inset:#767676 field=well");
    field_style("field: a checkbox is no text field", "<!doctype html><input type=checkbox>", "input",
                "input inline-block");
    field_style("field: nor is a date", "<!doctype html><input type=date>", "input", "input inline-block");

    // An author's rule beats the chapter's, and one that draws the box
    // takes the well away; one for the text alone does not.
    field_style("field: an author's colour keeps the well",
                "<!doctype html><style>input{color:red;font-size:20px}</style><input>", "input",
                "input inline-block font=sans size=20 color=#ff0000 bg=#ffffff padding=1/2/1/2 "
                "border=2:inset:#767676 field=well");
    field_style("field: an author's background is the box",
                "<!doctype html><style>input{background:#eee}</style><input>", "input",
                "input inline-block font=sans size=13.33 color=#000000 bg=#eeeeee padding=1/2/1/2 "
                "border=2:inset:#767676 field=box");
    field_style("field: an author's border colour is the box",
                "<!doctype html><style>input{border-color:red}</style><input>", "input",
                "input inline-block font=sans size=13.33 color=#000000 bg=#ffffff padding=1/2/1/2 "
                "border=2:inset:#ff0000 field=box");
    field_style("field: a reverted border is the chapter's, and the well",
                "<!doctype html><style>input{border:3px solid red}input{border:revert}</style><input>",
                "input",
                "input inline-block font=sans size=13.33 color=#000000 bg=#ffffff padding=1/2/1/2 "
                "border=2:inset:#767676 field=well");
    field_style("field: appearance none is the box",
                "<!doctype html><style>input{appearance:none}</style><input>", "input",
                "input inline-block font=sans size=13.33 color=#000000 bg=#ffffff padding=1/2/1/2 "
                "border=2:inset:#767676 field=box");
    field_style("field: and so is its prefixed name",
                "<!doctype html><style>textarea{-webkit-appearance:none}</style><textarea></textarea>",
                "textarea",
                "textarea inline-block font=mono size=13.33 color=#000000 bg=#ffffff padding=2/2/2/2 "
                "border=1:solid:#767676 field=box");
    field_style("field: appearance auto keeps the well",
                "<!doctype html><style>input{appearance:none}input{appearance:auto}</style><input>", "input",
                "input inline-block font=sans size=13.33 color=#000000 bg=#ffffff padding=1/2/1/2 "
                "border=2:inset:#767676 field=well");

    field_computed("field: a form control's appearance is auto", "<!doctype html><input id=a>", "a",
                   GARB_APPEARANCE, "auto");
    field_computed("field: a checkbox's too", "<!doctype html><input id=a type=checkbox>", "a",
                   GARB_APPEARANCE, "auto");
    field_computed("field: anything else's is none", "<!doctype html><div id=a></div>", "a",
                   GARB_APPEARANCE, "none");
    field_computed("field: the prefixed name sets appearance",
                   "<!doctype html><style>#a{-webkit-appearance:none}</style><input id=a>", "a",
                   GARB_APPEARANCE, "none");
    field_computed("field: a compat keyword is kept as written",
                   "<!doctype html><style>#a{appearance:textfield}</style><input id=a>", "a",
                   GARB_APPEARANCE, "textfield");
    field_computed("field: the chapter's border colour", "<!doctype html><input id=a>", "a",
                   GARB_BORDER_TOP_COLOR, "rgb(118, 118, 118)");
    field_computed("field: a disabled field's, translucent", "<!doctype html><input id=a disabled>", "a",
                   GARB_BORDER_TOP_COLOR, "rgba(118, 118, 118, 0.3)");

    // The size: `size` averages and the widest extent less one (the test
    // face's average is half its size, its extent three quarters, the
    // average rounded to a whole pixel), by one line; a textarea `cols`
    // averages and a scrollbar's 15px by `rows` lines.
    field_box("field: twenty averages by a line, inside the chapter's box", "<!doctype html><input>", 0,
              "      atomic input 8 8 151 23 control 0\n");
    field_box("field: a size of its own", "<!doctype html><input size=5>", 0,
              "      atomic input 8 8 46 23 control 0\n");
    field_box("field: a size of zero is twenty", "<!doctype html><input size=0>", 0,
              "      atomic input 8 8 151 23 control 0\n");
    field_box("field: a size that is no number is twenty", "<!doctype html><input size=wide>", 0,
              "      atomic input 8 8 151 23 control 0\n");
    // Its content box is twenty rounded averages exactly: no extent, and
    // not the third of a pixel the average and its rounding differ by,
    // which a zoom of two makes a whole device pixel.
    field_box("field: a face with no average of its own adds no extent",
              "<!doctype html><style>input{font-family:no-average,sans-serif}</style><input>", 2000,
              "      atomic input 16 16 296 46 control 0\n");
    field_box("field: a textarea's columns and rows", "<!doctype html><textarea cols=10 rows=4></textarea>",
              0, "      atomic textarea 8 8 91 73 control 0\n");
    field_box("field: a larger font is a wider field",
              "<!doctype html><style>input{font-size:26.667px}</style><input>", 0,
              "      atomic input 8 8 275 39 control 0\n");
    field_box("field: an author's line height is the field's",
              "<!doctype html><style>input{line-height:30px}</style><input>", 0,
              "      atomic input 8 8 151 36 control 0\n");
    field_box("field: an author's width wins, plus the box",
              "<!doctype html><style>input{width:50px}</style><input>", 0,
              "      atomic input 8 8 58 23 control 0\n");
    field_box("field: a search field's width is its border box",
              "<!doctype html><style>input{width:50px}</style><input type=search>", 0,
              "      atomic input 8 8 50 23 control 0\n");
    field_box("field: at a zoom, the same field in device pixels", "<!doctype html><input>", 2000,
              "      atomic input 16 16 302 46 control 0\n");

    // An atomic inline's width and height are its content box's, which its
    // line places inside the border and the padding of whatever length kind
    // (flow_box_t.content), or its border box's where box-sizing says the
    // page measures that one. The column is 784px, so 5% is 39.2px.
    static const char kAtoms[] =
        "<!doctype html><style>.f{padding:1em 5%;border:3px solid}</style>"
        "<input id=t><input id=s type=search><input id=tp class=f>"
        "<img id=im width=40 height=30 class=f>"
        "<span id=ib class=f style=display:inline-block;width:50px;height:10px>x</span>"
        "<button id=bu class=f style=width:60px;height:20px>Go</button>"
        "<input id=cb type=checkbox class=f style=width:13px;height:13px>";
    static const struct { const char *what, *id, *w, *h; } kAtomWants[] = {
        {"content box: a text field's, inside the chapter's box", "t", "143px", "17px"},
        {"content box: a search field's border box, its box-sizing", "s", "151px", "23px"},
        {"content box: a field's with em and percent padding", "tp", "143px", "17px"},
        {"content box: an image's", "im", "40px", "30px"},
        {"content box: an inline-block's", "ib", "50px", "10px"},
        {"content box: a button's border box, its box-sizing", "bu", "60px", "20px"},
        {"content box: a checkbox's border box, its box-sizing", "cb", "13px", "13px"},
    };
    for (int32_t k = 0; k < F_ARRAY(kAtomWants); k++) {
        field_computed(kAtomWants[k].what, kAtoms, kAtomWants[k].id, GARB_WIDTH, kAtomWants[k].w);
        field_computed(kAtomWants[k].what, kAtoms, kAtomWants[k].id, GARB_HEIGHT, kAtomWants[k].h);
    }
    // Where the content box sits: inside the left and top sides, which
    // differ here from the right and bottom ones, so a box placed from the
    // wrong pair is caught (the painter's content edge and the bare
    // widget's insets read it).
    {
        Sheeted p;
        sheeted_open(&p, "<!doctype html><input id=a style=\"border:solid;border-width:1px 2px 3px 4px;"
                         "padding:5px 6px 7px 8px\">", 800, 600);
        flow_tree_t *tree = flow_layout(p.doc, p.page, 800, &p.env);
        const flow_box_t *b = tree != NULL ? flow_box_for(tree, computed_find(p.doc->document, "a")) : NULL;
        char detail[160] = "no box";
        bool ok = false;
        if (b != NULL) {
            int32_t l = b->content.x - b->rect.x, t = b->content.y - b->rect.y;
            int32_t r = (b->rect.x + b->rect.w) - (b->content.x + b->content.w);
            int32_t bo = (b->rect.y + b->rect.h) - (b->content.y + b->content.h);
            snprintf(detail, sizeof(detail), "sides left %d top %d right %d bottom %d, want 12 6 8 10", l, t, r,
                     bo);
            ok = l == 12 && t == 6 && r == 8 && bo == 10;
        }
        expect("content box: inside the left and top sides, not the right and bottom", ok, detail);
        flow_free(tree);
        sheeted_close(&p);
    }

    // §10.4's limits hold a field or a frame, at its default size or the
    // page's, each side alone, as Chrome 159 holds them: in a 120px column
    // `max-width: 100%` is 120px, a minimum or maximum height moves the
    // height alone, and the height stays where the width is held.
    static const char kLimits[] =
        "<!doctype html><div style=width:120px><input id=mw style=max-width:100%>"
        "<textarea id=tmw style=max-width:100%></textarea><iframe id=fr style=max-width:100%></iframe></div>"
        "<input id=mn style=min-width:250px><input id=mh style=max-height:10px>"
        "<input id=mnh style=min-height:40px><textarea id=tmn style=min-width:250px></textarea>"
        "<textarea id=tmh style=max-height:10px></textarea>"
        "<div style=width:120px><input id=wmw style=width:500px;max-width:100%>"
        "<iframe id=fwmw style=width:600px;max-width:100%></iframe></div>";
    static const struct { const char *what, *id, *w, *h; } kLimitWants[] = {
        {"limits: a field's max-width holds its default width", "mw", "120px", "17px"},
        {"limits: a textarea's too", "tmw", "120px", "33px"},
        {"limits: a frame's width is held and its height kept", "fr", "120px", "150px"},
        {"limits: a field's min-width widens it", "mn", "250px", "17px"},
        {"limits: a field's max-height holds its height alone", "mh", "143px", "10px"},
        {"limits: a field's min-height raises its height alone", "mnh", "143px", "40px"},
        {"limits: a textarea's min-width widens it", "tmn", "250px", "33px"},
        {"limits: a textarea's max-height holds its height alone", "tmh", "155px", "10px"},
        {"limits: a field's own width held keeps its height", "wmw", "120px", "17px"},
        {"limits: a frame's own width held keeps its height", "fwmw", "120px", "150px"},
    };
    for (int32_t k = 0; k < F_ARRAY(kLimitWants); k++) {
        field_computed(kLimitWants[k].what, kLimits, kLimitWants[k].id, GARB_WIDTH, kLimitWants[k].w);
        field_computed(kLimitWants[k].what, kLimits, kLimitWants[k].id, GARB_HEIGHT, kLimitWants[k].h);
    }

    // Equal fields are one height wherever they sit: stacked a line apart,
    // as ua.html's rows are, each starts at another fraction of a pixel,
    // and none is a pixel taller than the others.
    static const char kStack[] =
        "<!doctype html><input id=a><br><input id=b disabled><br><input id=c><br><input id=d type=number>"
        "<br><input id=e><br><input id=f value=x><br><input id=g>";
    static const char *const kStackIds[] = {"a", "b", "c", "d", "e", "f", "g"};
    for (int32_t k = 0; k < F_ARRAY(kStackIds); k++) {
        char what[96];
        snprintf(what, sizeof(what), "stacked: field %s is the others' height", kStackIds[k]);
        field_computed(what, kStack, kStackIds[k], GARB_HEIGHT, "17px");
    }

    // A fieldset's `disabled` restyles the field inside it, though no rule
    // of the page names either.
    {
        Sheeted p;
        sheeted_open(&p, "<!doctype html><fieldset id=f><input id=a></fieldset>", 800, 600);
        flow_tree_t *old = flow_layout(p.doc, p.page, 800, &p.env);
        os64_html_node_t *f = (os64_html_node_t *)computed_find(p.doc->document, "f");
        os64_html_set_attr(p.doc, f, "disabled", "", 0);
        restyle_round(&p, &old);
        flow_computed_t *c = old != NULL ? flow_computed_new(old, &p.env, computed_find(p.doc->document, "a"), NULL)
                                         : NULL;
        if (c != NULL)
            computed_is(c, "field: a fieldset disabled after layout restyles its field", GARB_COLOR,
                        "rgb(84, 84, 84)");
        else
            expect("field: a fieldset disabled after layout restyles its field", false, "no layout");
        flow_computed_free(c);
        os64_html_remove_attr(p.doc, f, "disabled");
        restyle_round(&p, &old);
        c = old != NULL ? flow_computed_new(old, &p.env, computed_find(p.doc->document, "a"), NULL) : NULL;
        if (c != NULL)
            computed_is(c, "field: and enabled again, enables it", GARB_COLOR, "rgb(0, 0, 0)");
        else
            expect("field: and enabled again, enables it", false, "no layout");
        flow_computed_free(c);
        flow_free(old);
        sheeted_close(&p);
    }
}
