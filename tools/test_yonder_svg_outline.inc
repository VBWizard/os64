/* THE OUTLINE'S MEMBERS AGAINST THE CAPTURED PAGES (getTotalLength,
 * getPointAtLength, isPointInStroke, pathLength): each page of
 * tools/svg_captures named below runs here as it ran in Chrome 159, and
 * every row it reports is held to the row Chrome's run reported. A row
 * whose answer differs is named in kOutlineOurs with the answer yonder
 * gives, so a change of either side is seen; DEBTS.md says why each
 * differs. The page's report and its held-open image, which only served
 * the capture, are replaced by the comparison (kOutlineStub). */
static const struct {
    const char *page, *key, *ours;
} kOutlineOurs[] = {
    // A length past a float's range, and a join that turns almost all the way.
    {"svg_path_ends", "big", "Infinity|0,0 1,0|"},
    {"svg_path_ends", "miterbig", "100.01000213623047||true false false true"},
    // The order of a prototype's names, and the engine's words.
    {"svg_path_length", "plen.own", "constructor,pathLength,getPointAtLength,getTotalLength,isPointInFill,isPointInStroke"},
    {"svg_path_length", "plen.anim.own", "constructor,baseVal,animVal"},
    {"svg_path_length", "plen.anim.set", "THROW TypeError: no setter for property"},
    // A number written is read back from its attribute, six digits of it.
    {"svg_path_length", "plen.write 123456.789", "123457 [123457]"},
    // CSS's d property is not read.
    {"svg_path_length", "len.css.d", "5"},
    // isPointInFill of a shape under a root that is display: none.
    {"svg_no_box", "box.abs", "40|111|0"},
    // The computed keyword of an effect both draw as none.
    {"svg_no_box", "ve.non-scaling-size", "1000|non-scaling-size"},
    {"svg_no_box", "ve.non-rotation", "1000|non-rotation"},
    {"svg_no_box", "ve.fixed-position", "1000|fixed-position"},
    // A stroke this cannot outline covers no point.
    {"svg_no_box", "st.wem", ".....................................|0000000000|0|miter,8px"},
    {"svg_no_box", "st.wcalc", ".....................................|0000000000|0|miter,6px"},
    {"svg_no_box", "st.arcs", ".....................................|0000000000|0|arcs,10px"},
    {"svg_no_box", "st.mclip", "###################################..|1111100000|1|miter-clip,10px"},
    {"svg_no_box", "st.ml", "###################################..|1111100000|1|miter,10px"},
    // getScreenCTM does not count CSS zoom.
    {"svg_unscaled_stroke", "htmlzoom", "5.000 5.000 40.000|1,0,0,1"},
    // A marker's own viewBox, and what a switch chooses.
    {"svg_unscaled_chain", "g.in.marker", "0.6000"},
    {"svg_unscaled_chain", "switch", "out"},
    // Sums of seven rounded dashes that fall just short of seven, in floats.
    {"svg_loose_ends", "end.h7.round", ".....##############################################........."},
    {"svg_loose_ends", "end.h7.square", ".....##############################################........."},
    {"svg_ring_dashes", "zero.h7.round", "#.#.#.#.#.#.#.#.#.#.."},
    {"svg_ring_dashes", "zero.h7.square", "#.#.#.#.#.#.#.#.#.#.."},
    {"svg_ring_dashes", "zero.h7a.round", "#.#.#.#.#.#.#.#.#.#.."},
    {"svg_ring_dashes", "zero.h7a.square", "#.#.#.#.#.#.#.#.#.#.."},
    // The browsers' butt end of a curve too short to have one is a dot.
    {"svg_loose_ends", "tiny.subc.butt", "####################################|................|00"},
    // Dashes round an arc that the svg squeezes, where Chrome's arc is
    // measured coarsely (Firefox's answer is another).
    {"svg_ring_dashes", "fixed.flat.c.fixed", "####....####....####......#####....####......####....####....###"},
    // An unreadable viewBox or preserveAspectRatio refuses the measure
    // scene, and in a nested svg the chain of a non-scaling stroke.
#define REFUSED "T:InvalidStateError:SVG measure refused"
#define UNREAD_VIEW(key, shape, box)                                                     \
    {"svg_loose_ends", "vb." key, shape "|11110|" REFUSED "|" REFUSED},                  \
    {"svg_loose_ends", "vb." key "n", shape "|00000|" REFUSED "|" box}
#define UNREAD_FIT(key)                                                                               \
    {"svg_loose_ends", "vb." key, "20|true|false|true|111000000|11000|" REFUSED "|" REFUSED},         \
    {"svg_loose_ends", "vb." key "n", "20|true|false|true|111000000|00000|" REFUSED "|5,5"}
    UNREAD_VIEW("px", "60|true|true|true|111111110", "20,10"),
    UNREAD_VIEW("three", "60|true|true|true|111111110", "20,10"),
    UNREAD_VIEW("word", "60|true|true|true|111111110", "20,10"),
    UNREAD_VIEW("neg", "60|true|true|true|111111110", "20,10"),
    UNREAD_VIEW("five", "60|true|true|true|111111110", "20,10"),
    UNREAD_VIEW("nan", "60|true|true|true|111111110", "20,10"),
    UNREAD_FIT("pword"), UNREAD_FIT("plong"), UNREAD_FIT("pextra"), UNREAD_FIT("pcase"), UNREAD_FIT("pdefer"),
#undef UNREAD_VIEW
#undef UNREAD_FIT
    // A size in a unit yonder's svg does not resolve; and a fill's hit with
    // no svg above, which holds its points.
#define UNIT(key)                                                                                              \
    {"svg_loose_ends", "unit." key ".in", REFUSED "|" REFUSED "|T:InvalidStateError:SVG fill query refused|false"}, \
    {"svg_loose_ends", "unit." key ".bare", REFUSED "|" REFUSED "|T:InvalidStateError:SVG fill query refused|false"}
    UNIT("in"), UNIT("mm"), UNIT("em"), UNIT("ex"), UNIT("rem"), UNIT("ch"), UNIT("vw"), UNIT("calc"), UNIT("calcp"),
#undef UNIT
#undef REFUSED
    {"svg_loose_ends", "unit.num.bare", "30|1,0|true|false"},
    // A display: none frame is laid out for a read, in no area.
    {"svg_measure_frames", "none.stroke.p", "true true"},
    {"svg_measure_frames", "none.fill.p", "true"},
    {"svg_measure_frames", "none.stroke.r", "true true"},
    {"svg_measure_frames", "none.fill.r", "true"},
    {"svg_measure_frames", "none.len.q", "60"},
    {"svg_measure_frames", "none.at.q", "5,0"},
    {"svg_measure_frames", "none.stroke.q", "true true"},
    {"svg_measure_frames", "none.fill.q", "true"},
    // A path in a removed frame has no provider to measure it.
#define NO_LENGTH                                                                                         \
    "THROW InvalidStateError: Failed to execute 'getTotalLength' on 'SVGGeometryElement': This element is " \
    "non-rendered element."
#define NO_POINT                                                                                               \
    "THROW InvalidStateError: Failed to execute 'getPointAtLength' on 'SVGGeometryElement': The element is in " \
    "an inactive document."
    {"svg_measure_frames", "gone.len.p", NO_LENGTH},
    {"svg_measure_frames", "gone.at.p", NO_POINT},
    {"svg_measure_frames", "later.len.p", NO_LENGTH},
    {"svg_measure_frames", "later.at.p", NO_POINT},
#undef NO_LENGTH
#undef NO_POINT
};
/* Two answers are one when they differ only in numbers a hundred-thousandth
 * apart: Chrome measures a curve in floats. */
static const char kOutlineStub[] =
    "function same(v,w){var n=/-?[0-9][0-9.]*(e-?[0-9]+)?/g,a=v.match(n)||[],b=w.match(n)||[];"
    "return v===w||v.replace(n,'#')===w.replace(n,'#')&&a.length===b.length&&"
    "a.every(function(x,i){return Math.abs(x-b[i])<=1e-5*Math.max(1,Math.abs(b[i]))})}"
    "window.addEventListener=function(){};window.Image=function(){return document.createElement('span')};"
    "window.XMLHttpRequest=function(){};XMLHttpRequest.prototype={open:function(){},send:function(text){"
    "var want={},seen=0,bad=[];wanted.split('\\n').forEach(function(l){var i=l.indexOf('|');if(i>0)want[l.slice(0,i)]=l.slice(i+1)});"
    "text.split('\\n').forEach(function(l){var i=l.indexOf('|'),k=l.slice(0,i),v=l.slice(i+1);if(i<=0)return;seen++;"
    "var w=k in ours?ours[k]:want[k];if(k in ours&&ours[k]===want[k])bad.push('now as captured: '+k);"
    "if(w===undefined||!same(v,w))bad.push(k+': '+v+' WANT '+w)});"
    "if(seen!==Object.keys(want).length)bad.push('rows '+seen+' of '+Object.keys(want).length);"
    "var r=document.createElement('p');r.id='verdict';r.textContent=bad.length?bad.length+' differ\\n'+bad.join('\\n'):'rows '+seen;"
    "document.body.append(r)}};";

/* `text` in single quotes, as a script's string, onto the end of `out`. */
static size_t outline_quote(char *out, size_t at, const char *text)
{
    out[at++] = '\'';
    for (; *text; text++) {
        if (*text == '\n' || *text == '\'' || *text == '\\')
            out[at++] = '\\';
        out[at++] = *text == '\n' ? 'n' : *text;
    }
    out[at++] = '\'';
    return at;
}

static char *outline_file(const char *name, const char *suffix)
{
    char path[256];
    os64_snprintf(path, sizeof(path), "tools/svg_captures/%s%s", name, suffix);
    FILE *file = fopen(path, "rb");
    if (file == NULL)
        return NULL;
    (void)fseek(file, 0, SEEK_END);
    long size = ftell(file);
    rewind(file);
    char *text = size >= 0 ? malloc((size_t)size + 1) : NULL;
    if (text != NULL)
        text[fread(text, 1, (size_t)size, file)] = '\0';
    (void)fclose(file);
    return text;
}

/* One captured page: `rows` is how many it reports. */
static void svg_outline_page(const char *name, unsigned rows)
{
    char *page = outline_file(name, ".html"), *want = outline_file(name, "_headless159.txt"), label[128], verdict[32];
    os64_snprintf(label, sizeof(label), "SVG outline: %s, every row as captured but those named", name);
    char *html = page && want ? malloc(strlen(page) + 2 * strlen(want) + 16384) : NULL;
    if (html == NULL) {
        check(false, label);
        free(page);
        free(want);
        return;
    }
    size_t at = (size_t)sprintf(html, "<!DOCTYPE html><script>var wanted=");
    at = outline_quote(html, at, want);
    at += (size_t)sprintf(html + at, ",ours={};");
    for (size_t i = 0; i < sizeof(kOutlineOurs) / sizeof(kOutlineOurs[0]); i++) {
        if (kOutlineOurs[i].page == NULL || strcmp(kOutlineOurs[i].page, name) != 0)
            continue;
        at += (size_t)sprintf(html + at, "ours[");
        at = outline_quote(html, at, kOutlineOurs[i].key);
        at += (size_t)sprintf(html + at, "]=");
        at = outline_quote(html, at, kOutlineOurs[i].ours);
        html[at++] = ';';
    }
    (void)sprintf(html + at, "%s</script>%s", kOutlineStub, page);
    frames_load_page(html, "https://fixture.test/page", true);
    frames_scripts_settle();
    (void)frames_lay_all();
    (void)frames_js("run()");
    frames_scripts_settle();
    now_ms += 1000; /* the frames' page asks again from a timer */
    frames_scripts_settle();
    os64_snprintf(verdict, sizeof(verdict), "rows %u", rows);
    bool right = probe_text_is("verdict", verdict);
    check(right, label);
    if (!right)
        fprintf(stderr, "%s: %s\nconsole: %s\n", name, probe_text_of("verdict"), yonder_host_console);
    frames_load_drop();
    free(html);
    free(page);
    free(want);
}

/* What a read costs the page, and whose the kept geometry is. */
#define SVG_OUTLINE_PARSE                                                                          \
    "<svg width=100 height=50><path id=p d='M0 0h30v40' stroke-width=4 /><rect id=r width=10 height=12 /></svg>" \
    "<p id=out>-</p><script>var p=document.getElementById('p'),r=document.getElementById('r'),"    \
    "out=document.getElementById('out');out.textContent=p.getTotalLength()+' '+p.isPointInStroke({x:15,y:1})</script>"
static void svg_outline_cost_cases(void)
{
    loop_page(SVG_OUTLINE_PARSE "<p>tail</p>");
    check(loop_settle() && probe_text_is("out", "70 true") && g.page.svg_measures != NULL && g.page.svg_bytes > 0 &&
              g.stream.page.svg_measures == NULL && g.stream.page.svg_bytes == 0,
          "SVG outline: a parse-time read's geometry goes with the page shown, charged to it");
    (void)yonder_scripts_geometry_stats(g.page.scripts, true);
    check(frames_js("p.setAttribute('d','M0 0h50');r.setAttribute('width',20);"
                    "for(var i=0,s=0;i<50;i++)s+=p.getPointAtLength(i).x;out.textContent=p.getTotalLength()+' '+s") &&
              yonder_scripts_geometry_stats(g.page.scripts, true).layouts == 0 && probe_text_is("out", "50 1225"),
          "SVG outline: a path's length and points make no layout, whatever the page owes");
    check(frames_js("r.setAttribute('width',30);out.textContent=r.getTotalLength()+r.getPointAtLength(40).x") &&
              yonder_scripts_geometry_stats(g.page.scripts, true).layouts == 1 && probe_text_is("out", "114"),
          "SVG outline: a shape's length reads its size from a layout made current, once");
    yonder_svg_cache_free(g.page.svg_cache);
    g.page.svg_cache = NULL;
    yonder_svg_measures_free(g.page.svg_measures);
    g.page.svg_measures = NULL;
    check(g.page.svg_bytes == 0, "SVG outline: the kept geometry's charge is the shown page's to give back");
    loop_drop();
}

static void svg_outline_cases(void)
{
    svg_outline_page("svg_measure_states", 105);
    svg_outline_page("svg_path_ends", 46);
    svg_outline_page("svg_path_length", 49);
    svg_outline_page("svg_no_box", 50);
    svg_outline_page("svg_unscaled_stroke", 18);
    svg_outline_page("svg_unscaled_chain", 17);
    svg_outline_page("svg_loose_ends", 134);
    svg_outline_page("svg_ring_dashes", 88);
    svg_outline_page("svg_number_text", 39);
    if (s_frames_switch)
        svg_outline_page("svg_measure_frames", 60);
    svg_outline_cost_cases();
}
