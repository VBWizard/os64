// The painter's cases, each recording worked out by hand from the layout
// (whose own dumps libflow's harness proves) and the drawing rules in
// paint.c: the canvas, the bevel tones, the diagonal corners, decorations,
// the atoms, and the viewport cut.
//
// Tones: the test ink 0x101010 bevels to 0x080808 (half to black) and
// 0x878787 (half to white: 0x10 + 0xef / 2); an hr's #808080 to 0x404040
// and 0xbfbfbf.

static void paint_cases(void)
{
    // The body's background is the canvas's (CSS 2.1 §14.2): it fills the
    // whole viewport, and the body does not paint it again over its box.
    // "Hi" sits on a 20px line at y 16 (the p's margin collapses with the
    // body's): half-leading 2, ascent 12, baseline 30.
    paint_case("canvas: the body's background fills the view",
               "<!doctype html><body bgcolor=#ffff00><p>Hi", 100, (os64_gui_rect_t){0, 0, 100, 50},
               "fill 0 0 100 50 #ffff00\n"
               "text \"Hi\" 8 30 #101010\n");
    paint_case("canvas: with no background anywhere, the paper",
               "<!doctype html><p>Hi", 100, (os64_gui_rect_t){0, 0, 100, 50},
               "fill 0 0 100 50 #fefefe\n"
               "text \"Hi\" 8 30 #101010\n");

    // A picture behind the body is the canvas's too, colour or none: tiled
    // across the whole viewport from the page's corner, so a view scrolled
    // down 20 still tiles from (0, 0). The body does not draw it again.
    paint_case("canvas: the body's picture, with no colour, over the paper",
               "<!doctype html><body background=sky.gif><p>Hi", 100,
               (os64_gui_rect_t){0, 0, 100, 50},
               "fill 0 0 100 50 #fefefe\n"
               "backdrop 0 0 100 50 from 0 0 origin 0 0 100 52\n"
               "text \"Hi\" 8 30 #101010\n");
    paint_case("canvas: the body's picture over its colour, scrolled",
               "<!doctype html><body bgcolor=#ffff00 background=sky.gif><p>Hi", 100,
               (os64_gui_rect_t){0, 20, 100, 50},
               "fill 0 20 100 50 #ffff00\n"
               "backdrop 0 20 100 50 from 0 0 origin 0 0 100 52\n"
               "text \"Hi\" 8 30 #101010\n");

    // table border=2 is a 2px outset in the ink; its cell a 1px inset.
    // Outset: top and left the lighter tone, bottom and right the darker.
    // Row 1 of the top gives up one column at each end (ceil(1*2/2)), and
    // the sides start where the top's rows stop reaching: column 0 at y 9,
    // column 1 at y 10.
    paint_case("borders: outset table, inset cell, mitred corners",
               "<!doctype html><table border=2><tr><td>x</table>", 200,
               (os64_gui_rect_t){0, 0, 200, 100},
               "fill 0 0 200 100 #fefefe\n"
               "fill 8 8 20 1 #878787\n"
               "fill 9 9 18 1 #878787\n"
               "fill 8 39 20 1 #080808\n"
               "fill 9 38 18 1 #080808\n"
               "fill 8 9 1 30 #878787\n"
               "fill 9 10 1 28 #878787\n"
               "fill 27 9 1 30 #080808\n"
               "fill 26 10 1 28 #080808\n"
               "fill 12 12 12 1 #080808\n"
               "fill 12 35 12 1 #878787\n"
               "fill 12 13 1 22 #080808\n"
               "fill 23 13 1 22 #878787\n"
               "text \"x\" 14 28 #101010\n");

    // The same page through a viewport 10 wide at (10, 9): every fill cut
    // to it, what lies wholly outside it never drawn.
    paint_case("clip: fills are cut to the viewport",
               "<!doctype html><table border=2><tr><td>x</table>", 200,
               (os64_gui_rect_t){10, 9, 10, 20},
               "fill 10 9 10 20 #fefefe\n"
               "fill 10 9 10 1 #878787\n"
               "fill 12 12 8 1 #080808\n"
               "fill 12 13 1 16 #080808\n"
               "text \"x\" 14 28 #101010\n");

    // Hacker News's shape: a row's background under its cells, a cell's
    // over it. Baselines at 11 + 14.
    paint_case("tables: a row's background, then a cell's",
               "<!doctype html><table><tr bgcolor=#ff6600><td>x<td bgcolor=#00ff00>y</table>", 200,
               (os64_gui_rect_t){0, 0, 200, 50},
               "fill 0 0 200 50 #fefefe\n"
               "fill 10 10 22 22 #ff6600\n"
               "fill 22 10 10 22 #00ff00\n"
               "text \"x\" 11 25 #101010\n"
               "text \"y\" 23 25 #101010\n");
    // A cell's picture over its colour, tiled from its border box's corner.
    paint_case("tables: a cell's picture over its colour",
               "<!doctype html><table><tr bgcolor=#ff6600><td>x<td bgcolor=#00ff00 background=c.gif>y"
               "</table>",
               200, (os64_gui_rect_t){0, 0, 200, 50},
               "fill 0 0 200 50 #fefefe\n"
               "fill 10 10 22 22 #ff6600\n"
               "fill 22 10 10 22 #00ff00\n"
               "backdrop 22 10 10 22 from 22 10 origin 22 10 10 22\n"
               "text \"x\" 11 25 #101010\n"
               "text \"y\" 23 25 #101010\n");

    // The hr is a 1px inset in #808080, 2px tall, so its sides have no
    // rows left to draw. The link's underline is one pixel (16px / 16)
    // one pixel below the baseline, in the link's colour; the line-through
    // 3/10 of the size above it (30 - 4). The picture's 1px solid border
    // frames a 40x30 content box. The text field is Chrome's native well
    // (FORMS_PAINT.md § 6): its 151x23 border box filled white with 2px
    // corners (the corner pixels' coverage), then its 1px #767676 edge on
    // the same curve, and the control is handed its content box, inside
    // the chapter's 2px border and 1px 2px padding, with its inks: the
    // field's black and the placeholder's #757575.
    paint_case("decorations, a rule, a picture and a control",
               "<!doctype html><p><a href=x>go</a> <s>no</s><hr><img src=known.png border=1> <input>",
               200, (os64_gui_rect_t){0, 0, 200, 140},
               "fill 0 0 200 140 #fefefe\n"
               "fill 8 52 184 1 #404040\n"
               "fill 8 53 184 1 #bfbfbf\n"
               "text \"go\" 8 30 #1010ee\n"
               "fill 8 31 16 1 #1010ee\n"
               "text \" \" 24 30 #101010\n"
               "text \"no\" 28 30 #101010\n"
               "fill 28 26 16 1 #101010\n"
               "fill 8 62 42 1 #101010\n"
               "fill 8 93 42 1 #101010\n"
               "fill 8 63 1 30 #101010\n"
               "fill 49 63 1 30 #101010\n"
               "image 9 63 40 30\n"
               "fill 9 100 149 1 #ffffff\n"
               "fill 8 100 1 1 #ffffff/81\n"
               "fill 158 100 1 1 #ffffff/81\n"
               "fill 9 101 149 1 #ffffff\n"
               "fill 8 101 1 1 #ffffff/238\n"
               "fill 158 101 1 1 #ffffff/238\n"
               "fill 8 102 151 1 #ffffff\n"
               "fill 8 103 151 1 #ffffff\n"
               "fill 8 104 151 1 #ffffff\n"
               "fill 8 105 151 1 #ffffff\n"
               "fill 8 106 151 1 #ffffff\n"
               "fill 8 107 151 1 #ffffff\n"
               "fill 8 108 151 1 #ffffff\n"
               "fill 8 109 151 1 #ffffff\n"
               "fill 8 110 151 1 #ffffff\n"
               "fill 8 111 151 1 #ffffff\n"
               "fill 8 112 151 1 #ffffff\n"
               "fill 8 113 151 1 #ffffff\n"
               "fill 8 114 151 1 #ffffff\n"
               "fill 8 115 151 1 #ffffff\n"
               "fill 8 116 151 1 #ffffff\n"
               "fill 8 117 151 1 #ffffff\n"
               "fill 8 118 151 1 #ffffff\n"
               "fill 8 119 151 1 #ffffff\n"
               "fill 8 120 151 1 #ffffff\n"
               "fill 9 121 149 1 #ffffff\n"
               "fill 8 121 1 1 #ffffff/238\n"
               "fill 158 121 1 1 #ffffff/238\n"
               "fill 9 122 149 1 #ffffff\n"
               "fill 8 122 1 1 #ffffff/81\n"
               "fill 158 122 1 1 #ffffff/81\n"
               "fill 8 100 1 1 #767676/81\n"
               "fill 9 100 149 1 #767676\n"
               "fill 158 100 1 1 #767676/81\n"
               "fill 8 101 1 1 #767676/238\n"
               "fill 9 101 1 1 #767676/34\n"
               "fill 157 101 1 1 #767676/34\n"
               "fill 158 101 1 1 #767676/238\n"
               "fill 8 102 1 1 #767676\n"
               "fill 158 102 1 1 #767676\n"
               "fill 8 103 1 1 #767676\n"
               "fill 158 103 1 1 #767676\n"
               "fill 8 104 1 1 #767676\n"
               "fill 158 104 1 1 #767676\n"
               "fill 8 105 1 1 #767676\n"
               "fill 158 105 1 1 #767676\n"
               "fill 8 106 1 1 #767676\n"
               "fill 158 106 1 1 #767676\n"
               "fill 8 107 1 1 #767676\n"
               "fill 158 107 1 1 #767676\n"
               "fill 8 108 1 1 #767676\n"
               "fill 158 108 1 1 #767676\n"
               "fill 8 109 1 1 #767676\n"
               "fill 158 109 1 1 #767676\n"
               "fill 8 110 1 1 #767676\n"
               "fill 158 110 1 1 #767676\n"
               "fill 8 111 1 1 #767676\n"
               "fill 158 111 1 1 #767676\n"
               "fill 8 112 1 1 #767676\n"
               "fill 158 112 1 1 #767676\n"
               "fill 8 113 1 1 #767676\n"
               "fill 158 113 1 1 #767676\n"
               "fill 8 114 1 1 #767676\n"
               "fill 158 114 1 1 #767676\n"
               "fill 8 115 1 1 #767676\n"
               "fill 158 115 1 1 #767676\n"
               "fill 8 116 1 1 #767676\n"
               "fill 158 116 1 1 #767676\n"
               "fill 8 117 1 1 #767676\n"
               "fill 158 117 1 1 #767676\n"
               "fill 8 118 1 1 #767676\n"
               "fill 158 118 1 1 #767676\n"
               "fill 8 119 1 1 #767676\n"
               "fill 158 119 1 1 #767676\n"
               "fill 8 120 1 1 #767676\n"
               "fill 158 120 1 1 #767676\n"
               "fill 8 121 1 1 #767676/238\n"
               "fill 9 121 1 1 #767676/34\n"
               "fill 157 121 1 1 #767676/34\n"
               "fill 158 121 1 1 #767676/238\n"
               "fill 8 122 1 1 #767676/81\n"
               "fill 9 122 149 1 #767676\n"
               "fill 158 122 1 1 #767676/81\n"
               "control 0 12 103 143 17 ink 00000000 placeholder 00757575\n");

    // Markers as shapes, 16 / 3 = 5 px across, left of the marker's
    // quarter-em of trailing space: x = rect.x + (12 - 4 - 5) / 2, top =
    // baseline - 16 * 3 / 10 - 5 / 2. A pixel is in the disc when
    // (2c+1-5)^2 + (2r+1-5)^2 <= 25: rows of 3, 5, 5, 5, 3. The circle
    // takes away what is inside diameter 3 (<= 9): its middle rows keep
    // only their ends. Content first, then the markers (a box's marker
    // follows its content in the tree), innermost list first.
    paint_case("markers: disc, circle and square drawn as shapes",
               "<!doctype html><ul><li>a<ul><li>b<ul><li>c</ul></ul></ul>", 200,
               (os64_gui_rect_t){0, 0, 200, 100},
               "fill 0 0 200 100 #fefefe\n"
               "text \"a\" 48 30 #101010\n"
               "text \"b\" 88 50 #101010\n"
               "text \"c\" 128 70 #101010\n"
               "fill 117 64 5 5 #101010\n"
               "fill 78 44 3 1 #101010\n"
               "fill 77 45 1 1 #101010\n"
               "fill 81 45 1 1 #101010\n"
               "fill 77 46 1 1 #101010\n"
               "fill 81 46 1 1 #101010\n"
               "fill 77 47 1 1 #101010\n"
               "fill 81 47 1 1 #101010\n"
               "fill 78 48 3 1 #101010\n"
               "fill 38 24 3 1 #101010\n"
               "fill 37 25 5 1 #101010\n"
               "fill 37 26 5 1 #101010\n"
               "fill 37 27 5 1 #101010\n"
               "fill 38 28 3 1 #101010\n");

    // A marker's symbol is FILLED as its text is (-webkit-text-fill-color,
    // as Chrome draws it): the outer disc above, rows of 3, 5, 5, 5 and 3,
    // in the fill's blue, not the colour's red — and so is the item's text.
    paint_page_case("a shape marker takes the fill colour",
                    "<!doctype html><style>ul { color: #ff0000; -webkit-text-fill-color: #0000ff }"
                    "</style><ul><li>a</ul>",
                    200, (os64_gui_rect_t){0, 0, 200, 100}, true,
                    "fill 0 0 200 100 #fefefe\n"
                    "text \"a\" 48 30 #0000ff\n"
                    "fill 38 24 3 1 #0000ff\n"
                    "fill 37 25 5 1 #0000ff\n"
                    "fill 37 26 5 1 #0000ff\n"
                    "fill 37 27 5 1 #0000ff\n"
                    "fill 38 28 3 1 #0000ff\n");

    expect("bevel: lighter and darker halve the distance",
           yonder_lighter(0x000000) == 0x7f7f7f && yonder_darker(0xffffff) == 0x7f7f7f &&
               yonder_lighter(0x808080) == 0xbfbfbf && yonder_darker(0x808080) == 0x404040,
           NULL);

    // overflow: hidden (GARB.md, G5): the p is 100 wide in a 50-by-10 div
    // that hides, so its red is cut to the div's padding box, and its
    // text — drawn whole by its verb — is handed that box as its clip.
    // A frame's document is not loaded into its box: the box stands in for
    // it with where it is, as a link (YONDER_DIAGNOSTICS.md § Batch 3).
    paint_case("a frame is drawn as a stand-in naming its document",
               "<!doctype html><iframe src=/poll></iframe>",
               400, (os64_gui_rect_t){0, 0, 400, 100},
               "fill 0 0 400 100 #fefefe\n"
               "fill 8 8 304 1 #080808\n"
               "fill 9 9 302 1 #080808\n"
               "fill 8 9 1 91 #080808\n"
               "fill 9 10 1 90 #080808\n"
               "fill 311 9 1 91 #878787\n"
               "fill 310 10 1 90 #878787\n"
               "stand-in iframe link 0 10 10 300 150 ink 0000ee paper f0f0f0\n");
    // Where scripting is on, a canvas is a replaced box of its width and
    // height attributes (300 by 150 without them), its fallback not shown,
    // and stands in for the drawing nothing here makes; where it is off,
    // its fallback is laid out as any element's content.
    s_paint_scripting = true;
    paint_case("a canvas is drawn as a stand-in at its own size",
               "<!doctype html><canvas>fallback</canvas>",
               400, (os64_gui_rect_t){0, 0, 400, 200},
               "fill 0 0 400 200 #fefefe\n"
               "stand-in canvas link -1 8 8 300 150 ink 505050 paper f0f0f0\n");
    paint_case("a canvas's width and height attributes are its size, a bad one its default",
               "<!doctype html><canvas width=40 height=20></canvas><canvas width=-1 height=x></canvas>",
               400, (os64_gui_rect_t){0, 0, 400, 200},
               "fill 0 0 400 200 #fefefe\n"
               "stand-in canvas link -1 8 138 40 20 ink 505050 paper f0f0f0\n"
               "stand-in canvas link -1 48 8 300 150 ink 505050 paper f0f0f0\n");
    s_paint_scripting = false;
    paint_case("with scripting off a canvas is its fallback",
               "<!doctype html><canvas>fallback</canvas>",
               400, (os64_gui_rect_t){0, 0, 400, 100},
               "fill 0 0 400 100 #fefefe\n"
               "text \"fallback\" 8 22 #101010\n");
    // An inline-block (or inline-flex) canvas with scripting off is an
    // atom that is no replaced box: its fallback is drawn, and no stand-in.
    paint_page_case("an inline-block canvas with scripting off is its fallback alone",
                    "<!doctype html><style>canvas{display:inline-block}</style><canvas>fallback</canvas>",
                    400, (os64_gui_rect_t){0, 0, 400, 100}, true,
                    "fill 0 0 400 100 #fefefe\n"
                    "text \"fallback\" 8 22 #101010\n");
    paint_page_case("an inline-flex canvas with scripting off is its fallback alone",
                    "<!doctype html><style>canvas{display:inline-flex}</style><canvas>fallback</canvas>",
                    400, (os64_gui_rect_t){0, 0, 400, 100}, true,
                    "fill 0 0 400 100 #fefefe\n"
                    "text \"fallback\" 8 22 #101010\n");
    paint_page_case("overflow: hidden cuts what is inside it",
                    "<!doctype html><style>body { margin: 0 } div { width: 50px; height: 10px;"
                    " overflow: hidden; background: #00ff00 } p { margin: 0; width: 100px;"
                    " background: #ff0000 }</style><div><p>ab cd ef</p></div>",
                    200, (os64_gui_rect_t){0, 0, 200, 100}, true,
                    "fill 0 0 200 100 #fefefe\n"
                    "fill 0 0 50 10 #00ff00\n"
                    "fill 0 0 50 10 #ff0000\n"
                    "text \"ab cd ef\" 0 14 #101010 clip 0 0 50 10\n");
    // A fixed header is painted where it is on the glass: scrolled 500
    // down, its background at the view's top, 500, and its text on its
    // baseline 14 below that — after the page, which is under it.
    paint_page_case("a fixed header is painted where the scroll puts it",
                    "<!doctype html><style>body { margin: 0 } p { margin: 0; height: 1000px }"
                    " div { position: fixed; top: 0; left: 0; right: 0; height: 30px;"
                    " background: #00ff00 }</style><p>long</p><div>top</div>",
                    200, (os64_gui_rect_t){0, 500, 200, 100}, true,
                    "fill 0 500 200 100 #fefefe\n"
                    "fill 0 500 200 30 #00ff00\n"
                    "text \"top\" 0 514 #101010\n");
    // A sticky header written at the top rides the view down: scrolled
    // 500, it is drawn at 500 like the fixed one, its text with it, over
    // the paragraph it was written before.
    paint_page_case("a sticky header is painted where the scroll pushes it",
                    "<!doctype html><style>body { margin: 0 } p { margin: 0; height: 1000px }"
                    " div { position: sticky; top: 0; height: 30px; background: #00ff00 }"
                    "</style><div>top</div><p>long</p>",
                    200, (os64_gui_rect_t){0, 500, 200, 100}, true,
                    "fill 0 500 200 100 #fefefe\n"
                    "fill 0 500 200 30 #00ff00\n"
                    "text \"top\" 0 514 #101010\n");

    // The blend (PILE3.md). A translucent colour reaches the verbs with
    // its alpha, for them to lay over what is there: 0.5 is 128 of 255,
    // 0.25 is 64.
    paint_page_case("a translucent background and text keep their alpha",
                    "<!doctype html><style>body { margin: 0 } div { height: 20px;"
                    " background: rgba(255, 0, 0, 0.5); color: rgba(0, 0, 255, 0.25) }"
                    "</style><div>a</div>",
                    200, (os64_gui_rect_t){0, 0, 200, 100}, true,
                    "fill 0 0 200 100 #fefefe\n"
                    "fill 0 0 200 20 #ff0000/128\n"
                    "text \"a\" 0 14 #0000ff/64\n");
    // A block below full opacity is a stacking context, painted whole
    // where a positioned box of z-index 0 would be — after the flow it sits
    // in, so the paragraph written after it is painted first — and as ONE
    // group: its bounds when it opens, its alpha (0.5: 128) when it closes.
    paint_page_case("a block below full opacity is one group, after the flow",
                    "<!doctype html><style>body { margin: 0 } p { margin: 0; height: 20px }"
                    " .h { opacity: 0.5; height: 20px; background: #00ff00 }</style>"
                    "<div class=h>a</div><p>b</p>",
                    200, (os64_gui_rect_t){0, 0, 200, 100}, true,
                    "fill 0 0 200 100 #fefefe\n"
                    "text \"b\" 0 34 #101010\n"
                    "group 0 0 200 20\n"
                    "fill 0 0 200 20 #00ff00\n"
                    "text \"a\" 0 14 #101010\n"
                    "end group 128\n");
    // An inline-block, inline-flex or inline-grid is an atom on its line and
    // a content box inside it, one element: its translucent background is
    // laid ONCE, by the atom, or 0.5 would land as 0.75 (Quinn, #202).
    static const char *const kInlineContainers[] = {"inline-block", "inline-flex",
                                                    "inline-grid"};
    for (size_t k = 0; k < sizeof(kInlineContainers) / sizeof(kInlineContainers[0]); k++) {
        char html[256];
        snprintf(html, sizeof(html),
                 "<!doctype html><style>body { margin: 0 } span { display: %s; width: 40px;"
                 " height: 40px; background: rgba(255, 0, 0, 0.5) }</style><span></span>",
                 kInlineContainers[k]);
        paint_page_case("an inline container's translucent frame is painted once", html, 200,
                        (os64_gui_rect_t){0, 0, 200, 100}, true,
                        "fill 0 0 200 100 #fefefe\n"
                        "fill 0 0 40 40 #ff0000/128\n");
    }

    // The border styles (PILE3.md § The box's edge), on a top side alone, 20
    // wide. Dashed 2px: dashes 6 long, 6 apart, from the box's edge, on
    // each of its two rows. Dotted 2px: squares 2 across, 2 apart. Double
    // 3px: the outer and inner thirds, the middle row left. Ridge 2px is a
    // groove turned over: its outer row the lighter tone (#808080 to
    // #bfbfbf), its inner the darker (#404040).
    struct { const char *style, *want; } kEdges[] = {
        {"2px dashed #ff0000",
         "fill 0 0 6 1 #ff0000\nfill 12 0 6 1 #ff0000\n"
         "fill 0 1 6 1 #ff0000\nfill 12 1 6 1 #ff0000\n"},
        {"2px dotted #ff0000",
         "fill 0 0 2 1 #ff0000\nfill 4 0 2 1 #ff0000\nfill 8 0 2 1 #ff0000\n"
         "fill 12 0 2 1 #ff0000\nfill 16 0 2 1 #ff0000\n"
         "fill 0 1 2 1 #ff0000\nfill 4 1 2 1 #ff0000\nfill 8 1 2 1 #ff0000\n"
         "fill 12 1 2 1 #ff0000\nfill 16 1 2 1 #ff0000\n"},
        {"3px double #ff0000", "fill 0 0 20 1 #ff0000\nfill 0 2 20 1 #ff0000\n"},
        {"2px ridge #808080", "fill 0 0 20 1 #bfbfbf\nfill 0 1 20 1 #404040\n"},
    };
    for (size_t k = 0; k < sizeof(kEdges) / sizeof(kEdges[0]); k++) {
        char html[256], want[512];
        snprintf(html, sizeof(html),
                 "<!doctype html><style>body { margin: 0 } div { width: 20px; height: 0;"
                 " border-top: %s }</style><div></div>",
                 kEdges[k].style);
        snprintf(want, sizeof(want), "fill 0 0 200 100 #fefefe\n%s", kEdges[k].want);
        paint_page_case("a border style is drawn as it says", html, 200,
                        (os64_gui_rect_t){0, 0, 200, 100}, true, want);
    }

    // A rounded corner, worked in 1/256 px: a 4px red square with 2px
    // corners. Row 0's middle is 384 above where the curve ends, so it
    // is in by 512 - isqrt(512^2 - 384^2) = 174: its whole pixels 1 and 2,
    // and pixels 0 and 3 at the 82 of 256 the span covers — alpha 81. Row
    // 1 is 128 above, in by 17: pixels 0 and 3 at 239 of 256, alpha 238.
    // The bottom rows mirror them.
    paint_page_case("a rounded background follows its corners, smoothed across",
                    "<!doctype html><style>body { margin: 0 } div { width: 4px; height: 4px;"
                    " border-radius: 2px; background: #ff0000 }</style><div></div>",
                    200, (os64_gui_rect_t){0, 0, 200, 100}, true,
                    "fill 0 0 200 100 #fefefe\n"
                    "fill 1 0 2 1 #ff0000\nfill 0 0 1 1 #ff0000/81\nfill 3 0 1 1 #ff0000/81\n"
                    "fill 1 1 2 1 #ff0000\nfill 0 1 1 1 #ff0000/238\nfill 3 1 1 1 #ff0000/238\n"
                    "fill 1 2 2 1 #ff0000\nfill 0 2 1 1 #ff0000/238\nfill 3 2 1 1 #ff0000/238\n"
                    "fill 1 3 2 1 #ff0000\nfill 0 3 1 1 #ff0000/81\nfill 3 3 1 1 #ff0000/81\n");

    // A square shadow with no blur is rectangles: its shape (20x10 moved
    // 5, 5 — so 5..25 by 5..15) less the border box (0..20 by 0..10)
    // leaves a band below and a band at the right.
    paint_page_case("an unblurred square shadow is its shape less the box",
                    "<!doctype html><style>body { margin: 0 } div { width: 20px; height: 10px;"
                    " box-shadow: 5px 5px #ff0000 }</style><div></div>",
                    200, (os64_gui_rect_t){0, 0, 200, 100}, true,
                    "fill 0 0 200 100 #fefefe\n"
                    "fill 5 10 20 5 #ff0000\n"
                    "fill 20 5 5 5 #ff0000\n");
    // A shadow its negative spread collapses — -10px off a 10px-tall box —
    // has no shape, so nothing of it is drawn, blur and offset and all.
    paint_page_case("a shadow its spread collapses paints nothing",
                    "<!doctype html><style>body { margin: 0 } div { width: 20px; height: 10px;"
                    " box-shadow: 30px 0 20px -10px #ff0000 }</style><div></div>",
                    200, (os64_gui_rect_t){0, 0, 200, 100}, true,
                    "fill 0 0 200 100 #fefefe\n");
    // A text's shadow is the run again in the shadow's colour, moved by its
    // offset, painted under it.
    paint_page_case("a text shadow is the run again, under it",
                    "<!doctype html><style>p { text-shadow: 1px 2px #ff0000 }</style><p>Hi", 100,
                    (os64_gui_rect_t){0, 0, 100, 50}, true,
                    "fill 0 0 100 50 #fefefe\n"
                    "text \"Hi\" 9 32 #ff0000\n"
                    "text \"Hi\" 8 30 #101010\n");

    // Gradients, each pixel worked by hand from its middle (PILE3.md §
    // Gradients). To the right across 4px: t = 1/8, 3/8, 5/8, 7/8 of black
    // to white.
    paint_page_case("a linear gradient, pixel by pixel",
                    "<!doctype html><style>body { margin: 0 } div { width: 4px; height: 1px;"
                    " background: linear-gradient(to right, #000000, #ffffff) }</style><div></div>",
                    200, (os64_gui_rect_t){0, 0, 200, 100}, true,
                    "fill 0 0 200 100 #fefefe\n"
                    "pixels 0 0 4 1 ff202020 ff606060 ff9f9f9f ffdfdfdf\n");
    // Hard stops, repeated: red for 1px, blue for 1px, again.
    paint_page_case("a repeating gradient with hard stops",
                    "<!doctype html><style>body { margin: 0 } div { width: 4px; height: 1px;"
                    " background: repeating-linear-gradient(to right, #ff0000 0 1px,"
                    " #0000ff 1px 2px) }</style><div></div>",
                    200, (os64_gui_rect_t){0, 0, 200, 100}, true,
                    "fill 0 0 200 100 #fefefe\n"
                    "pixels 0 0 4 1 ffff0000 ff0000ff ffff0000 ff0000ff\n");
    // A circle to its closest side, 2px, in a 4px square: the inner four
    // pixels sqrt(0.5)/2 out (red a5, blue 5a), the middles of the edges
    // sqrt(2.5)/2 (35, ca), the corners past the end — the last stop's.
    paint_page_case("a radial gradient, pixel by pixel",
                    "<!doctype html><style>body { margin: 0 } div { width: 4px; height: 4px;"
                    " background: radial-gradient(circle closest-side, #ff0000, #0000ff) }"
                    "</style><div></div>",
                    200, (os64_gui_rect_t){0, 0, 200, 100}, true,
                    "fill 0 0 200 100 #fefefe\n"
                    "pixels 0 0 4 4 ff0000ff ff3500ca ff3500ca ff0000ff"
                    " ff3500ca ffa5005a ffa5005a ff3500ca ff3500ca ffa5005a ffa5005a ff3500ca"
                    " ff0000ff ff3500ca ff3500ca ff0000ff\n");
    // A conic gradient's turn starts at the top and runs clockwise about
    // the centre: hard stops at the quarters fill each quadrant with one
    // colour, no pixel's middle on a boundary.
    paint_page_case("a conic gradient, quadrant by quadrant",
                    "<!doctype html><style>body { margin: 0 } div { width: 4px; height: 4px;"
                    " background: conic-gradient(#ff0000 0 25%, #0000ff 25% 50%, #00ff00 50% 75%,"
                    " #ffff00 75%) }</style><div></div>",
                    200, (os64_gui_rect_t){0, 0, 200, 100}, true,
                    "fill 0 0 200 100 #fefefe\n"
                    "pixels 0 0 4 4 ffffff00 ffffff00 ffff0000 ffff0000 ffffff00 ffffff00 ffff0000 ffff0000"
                    " ff00ff00 ff00ff00 ff0000ff ff0000ff ff00ff00 ff00ff00 ff0000ff ff0000ff\n");
    paint_page_case("a conic gradient's turn starts where `from` says",
                    "<!doctype html><style>body { margin: 0 } div { width: 4px; height: 4px;"
                    " background: conic-gradient(from 90deg, #ff0000 0 25%, #0000ff 25% 50%,"
                    " #00ff00 50% 75%, #ffff00 75%) }</style><div></div>",
                    200, (os64_gui_rect_t){0, 0, 200, 100}, true,
                    "fill 0 0 200 100 #fefefe\n"
                    "pixels 0 0 4 4 ff00ff00 ff00ff00 ffffff00 ffffff00 ff00ff00 ff00ff00 ffffff00 ffffff00"
                    " ff0000ff ff0000ff ffff0000 ffff0000 ff0000ff ff0000ff ffff0000 ffff0000\n");
    // A pixel whose middle is the centre is at the turn's start, whatever
    // the sign of zero its offset works out to: red here, not the blue of
    // half a turn on (a stop at half the turn itself would answer either).
    paint_page_case("a conic gradient's centre pixel is at its start",
                    "<!doctype html><style>body { margin: 0 } div { width: 1px; height: 1px;"
                    " background: conic-gradient(#ff0000 0 25%, #0000ff 25%) }</style><div></div>",
                    200, (os64_gui_rect_t){0, 0, 200, 100}, true,
                    "fill 0 0 200 100 #fefefe\n"
                    "pixels 0 0 1 1 ffff0000\n");
    paint_page_case("a repeating conic gradient repeats round the turn",
                    "<!doctype html><style>body { margin: 0 } div { width: 4px; height: 4px;"
                    " background: repeating-conic-gradient(#ff0000 0 25%, #0000ff 25% 50%) }"
                    "</style><div></div>",
                    200, (os64_gui_rect_t){0, 0, 200, 100}, true,
                    "fill 0 0 200 100 #fefefe\n"
                    "pixels 0 0 4 4 ff0000ff ff0000ff ffff0000 ffff0000 ff0000ff ff0000ff ffff0000 ffff0000"
                    " ffff0000 ffff0000 ff0000ff ff0000ff ffff0000 ffff0000 ff0000ff ff0000ff\n");
    // A rounded box cuts its gradient to its corners: each pixel's alpha
    // times how much of it the row's span covers. A 2px radius in a 4px
    // square: the top and bottom rows' spans start 174/256 px in (82/256
    // of the edge pixel, alpha 51), the middle rows' 17/256 (239/256, ee).
    paint_page_case("a rounded gradient is cut to its corners",
                    "<!doctype html><style>body { margin: 0 } div { width: 4px; height: 4px;"
                    " border-radius: 2px; background: linear-gradient(#ff0000, #ff0000) }"
                    "</style><div></div>",
                    200, (os64_gui_rect_t){0, 0, 200, 100}, true,
                    "fill 0 0 200 100 #fefefe\n"
                    "pixels 0 0 4 4 51ff0000 ffff0000 ffff0000 51ff0000"
                    " eeff0000 ffff0000 ffff0000 eeff0000 eeff0000 ffff0000 ffff0000 eeff0000"
                    " 51ff0000 ffff0000 ffff0000 51ff0000\n");
    // The body's gradient is the canvas's, its tile the root's box: a page
    // 4px tall repeats it every 4px down the whole view, as the browsers
    // do — the first pixel 1/8 down it, the last 7/8.
    paint_page_case("a body's gradient is the canvas's, tiled by the root",
                    "<!doctype html><style>html { height: 4px } body { margin: 0;"
                    " background: linear-gradient(#ff0000, #0000ff) }</style>",
                    200, (os64_gui_rect_t){0, 0, 200, 100}, true,
                    "fill 0 0 200 100 #fefefe\n"
                    "pixels 0 0 200 100 ffdf0020 ff2000df\n");

    // background-size, -origin and -clip (PILE3.md § Backgrounds). A 2px
    // tile repeated across 4px: each copy's pixels 1/4 and 3/4 along.
    paint_page_case("a gradient sized to a 2px tile repeats every 2px",
                    "<!doctype html><style>body { margin: 0 } div { width: 4px; height: 1px;"
                    " background: linear-gradient(to right, #000000, #ffffff) 0 0 / 2px 1px }"
                    "</style><div></div>",
                    200, (os64_gui_rect_t){0, 0, 200, 100}, true,
                    "fill 0 0 200 100 #fefefe\n"
                    "pixels 0 0 4 1 ff404040 ffbfbfbf ff404040 ffbfbfbf\n");
    // One box keyword is the origin and the clip: the gradient's tile is
    // the 2x1 content box inside 1px of padding, and only it is painted.
    paint_page_case("a content-box gradient is placed in and cut to the content",
                    "<!doctype html><style>body { margin: 0 } div { width: 2px; height: 1px;"
                    " padding: 1px; background: linear-gradient(to right, #000000, #ffffff)"
                    " content-box }</style><div></div>",
                    200, (os64_gui_rect_t){0, 0, 200, 100}, true,
                    "fill 0 0 200 100 #fefefe\n"
                    "pixels 1 1 2 1 ff404040 ffbfbfbf\n");
    // Layers (PILE3.md § Layers) paint from the bottom up: under, the 4px
    // black-to-white line; over it, a red 2px tile that does not repeat —
    // its pixels past the tile left as they are.
    paint_page_case("layers paint from the bottom up",
                    "<!doctype html><style>body { margin: 0 } div { width: 4px; height: 1px;"
                    " background: linear-gradient(#ff0000, #ff0000) 0 0 / 2px 1px no-repeat,"
                    " linear-gradient(to right, #000000, #ffffff) }</style><div></div>",
                    200, (os64_gui_rect_t){0, 0, 200, 100}, true,
                    "fill 0 0 200 100 #fefefe\n"
                    "pixels 0 0 4 1 ff202020 ff606060 ff9f9f9f ffdfdfdf\n"
                    "pixels 0 0 4 1 ffff0000 ffff0000 00000000 00000000\n");
    // The colour is cut by the BOTTOM layer's clip, the border box here,
    // and each layer by its own: the top one to the content box.
    paint_page_case("the colour takes the bottom layer's clip, each layer its own",
                    "<!doctype html><style>body { margin: 0 } div { width: 2px; height: 2px;"
                    " padding: 1px; background: #ff0000;"
                    " background-image: linear-gradient(#00ff00, #00ff00),"
                    " linear-gradient(#0000ff, #0000ff);"
                    " background-clip: content-box, border-box }</style><div></div>",
                    200, (os64_gui_rect_t){0, 0, 200, 100}, true,
                    "fill 0 0 200 100 #fefefe\n"
                    "fill 0 0 4 4 #ff0000\n"
                    "pixels 0 0 4 4 ff0000ff ff0000ff ff0000ff ff0000ff ff0000ff ff0000ff"
                    " ff0000ff ff0000ff ff0000ff ff0000ff ff0000ff ff0000ff ff0000ff ff0000ff"
                    " ff0000ff ff0000ff\n"
                    "pixels 1 1 2 2 ff00ff00 ff00ff00 ff00ff00 ff00ff00\n");
    // A sheet's picture is asked for by its layer, over the gradient under
    // it.
    paint_page_case("a picture layer is drawn by its index, over the layer under it",
                    "<!doctype html><style>body { margin: 0 } div { width: 2px; height: 1px;"
                    " background: url(a.png) no-repeat, linear-gradient(#0000ff, #0000ff) }"
                    "</style><div></div>",
                    200, (os64_gui_rect_t){0, 0, 200, 100}, true,
                    "fill 0 0 200 100 #fefefe\n"
                    "pixels 0 0 2 1 ff0000ff ff0000ff\n"
                    "backdrop 0 0 2 1 layer 0 origin 0 0 2 1\n");
    // The colour is cut too, and to the text it is not drawn at all.
    paint_page_case("a colour is cut to the clip box",
                    "<!doctype html><style>body { margin: 0 } div { width: 2px; height: 2px;"
                    " padding: 1px; background: #ff0000; background-clip: content-box }"
                    " p { margin: 0; width: 2px; height: 2px; background: #00ff00;"
                    " background-clip: text }</style><div></div><p></p>",
                    200, (os64_gui_rect_t){0, 0, 200, 100}, true,
                    "fill 0 0 200 100 #fefefe\n"
                    "fill 1 1 2 2 #ff0000\n");
    // A percentage padding is cut where layout put the content: 10% of the
    // 200px page is 20px a side.
    paint_page_case("a colour is cut to the content box a percentage padding placed",
                    "<!doctype html><style>body { margin: 0 } div { width: 4px; height: 2px;"
                    " padding: 10%; background: #ff0000; background-clip: content-box }"
                    "</style><div></div>",
                    200, (os64_gui_rect_t){0, 0, 200, 100}, true,
                    "fill 0 0 200 100 #fefefe\n"
                    "fill 20 20 4 2 #ff0000\n");
    // An attachment is drawn as `scroll` whatever it says: the picture is
    // placed against its own box, 1px in, and the rest of the declaration
    // holding `fixed` or `local` paints as it says (DEBTS.md).
    paint_page_case("a fixed gradient is placed against its own box, sized and repeated",
                    "<!doctype html><style>body { margin: 0 } div { width: 4px; height: 1px;"
                    " margin-left: 1px;"
                    " background: linear-gradient(to right, #000000, #ffffff) fixed 0 0 / 2px 1px }"
                    "</style><div></div>",
                    200, (os64_gui_rect_t){0, 0, 200, 100}, true,
                    "fill 0 0 200 100 #fefefe\n"
                    "pixels 1 0 4 1 ff404040 ffbfbfbf ff404040 ffbfbfbf\n");
    paint_page_case("a fixed picture is drawn by its layer in its own box",
                    "<!doctype html><style>body { margin: 0 } div { width: 2px; height: 1px;"
                    " background: url(a.png) no-repeat fixed, linear-gradient(#0000ff, #0000ff) local }"
                    "</style><div></div>",
                    200, (os64_gui_rect_t){0, 0, 200, 100}, true,
                    "fill 0 0 200 100 #fefefe\n"
                    "pixels 0 0 2 1 ff0000ff ff0000ff\n"
                    "backdrop 0 0 2 1 layer 0 origin 0 0 2 1\n");
    paint_page_case("a local colour is drawn, cut to its clip",
                    "<!doctype html><style>body { margin: 0 } div { width: 2px; height: 2px;"
                    " padding: 1px; background: red local content-box }</style><div></div>",
                    200, (os64_gui_rect_t){0, 0, 200, 100}, true,
                    "fill 0 0 200 100 #fefefe\n"
                    "fill 1 1 2 2 #ff0000\n");
    // With the Modern Web switch off the shorthand takes the word and drops
    // it, as before libgarb read the longhand, and paints the rest.
    s_paint_modern_off = true;
    paint_page_case("modern off: a fixed gradient still paints, the word dropped",
                    "<!doctype html><style>body { margin: 0 } div { width: 4px; height: 1px;"
                    " margin-left: 1px;"
                    " background: linear-gradient(to right, #000000, #ffffff) fixed 0 0 / 2px 1px }"
                    "</style><div></div>",
                    200, (os64_gui_rect_t){0, 0, 200, 100}, true,
                    "fill 0 0 200 100 #fefefe\n"
                    "pixels 1 0 4 1 ff404040 ffbfbfbf ff404040 ffbfbfbf\n");
    s_paint_modern_off = false;
    // A colour stop left out is spread between the COLOUR stops round it,
    // not from a hint (§ 3.5.3): white sits at 50%, so black to white is
    // bent by the hint at 10% (a fifth of its stretch: f^(ln 0.5 / ln 0.2))
    // and white to black is straight.
    paint_page_case("a hint does not move the stops left out",
                    "<!doctype html><style>body { margin: 0 } div { width: 4px; height: 1px;"
                    " background: linear-gradient(to right, #000000, 10%, #ffffff,"
                    " #000000 100%) }</style><div></div>",
                    200, (os64_gui_rect_t){0, 0, 200, 100}, true,
                    "fill 0 0 200 100 #fefefe\n"
                    "pixels 0 0 4 1 ff8c8c8c ffe1e1e1 ffbfbfbf ff404040\n");
    // A repeating gradient with nothing to repeat over is one colour: the
    // average of its stops spread from 0 to 1 — red and blue halved.
    paint_page_case("a repeating gradient of no length is its average",
                    "<!doctype html><style>body { margin: 0 } div { width: 4px; height: 1px;"
                    " background: repeating-linear-gradient(to right, #ff0000 0,"
                    " #0000ff 0) }</style><div></div>",
                    200, (os64_gui_rect_t){0, 0, 200, 100}, true,
                    "fill 0 0 200 100 #fefefe\n"
                    "pixels 0 0 4 1 ff800080 ff800080 ff800080 ff800080\n");
    // An ellipse of no width is a gradient across x mirrored about the
    // centre (§ 3.2.3): 1.5px and 0.5px from it, of 2px to blue.
    paint_page_case("an ellipse of no width still paints",
                    "<!doctype html><style>body { margin: 0 } div { width: 4px; height: 1px;"
                    " background: radial-gradient(0 10px, #ff0000, #0000ff 2px) }</style>"
                    "<div></div>",
                    200, (os64_gui_rect_t){0, 0, 200, 100}, true,
                    "fill 0 0 200 100 #fefefe\n"
                    "pixels 0 0 4 1 ff4000bf ffbf0040 ffbf0040 ff4000bf\n");
    // A calc() radius that works out negative is 0 where it is used (Values
    // 4 § 10.12), as Chrome computes it: an ellipse 0 wide is the mirrored
    // gradient above, pixel for pixel.
    paint_page_case("a negative calc() radius is 0",
                    "<!doctype html><style>body { margin: 0 } div { width: 4px; height: 1px;"
                    " background: radial-gradient(calc(1px - 2px) 10px, #ff0000, #0000ff 2px) }"
                    "</style><div></div>",
                    200, (os64_gui_rect_t){0, 0, 200, 100}, true,
                    "fill 0 0 200 100 #fefefe\n"
                    "pixels 0 0 4 1 ff4000bf ffbf0040 ffbf0040 ff4000bf\n");
    // A repeat shorter than a pixel is its average (§ 3.6), each pair of
    // stops weighted by its share of the length: red to white is a tenth
    // of it, white to blue nine tenths (both exact in libflow's 1/64 px),
    // so (r, g, b) = (.55, .5, .95).
    paint_page_case("a repeat shorter than a pixel is its weighted average",
                    "<!doctype html><style>body { margin: 0 } div { width: 4px; height: 1px;"
                    " background: repeating-linear-gradient(to right, #ff0000 0, #ffffff .0625px,"
                    " #0000ff .625px) }</style><div></div>",
                    200, (os64_gui_rect_t){0, 0, 200, 100}, true,
                    "fill 0 0 200 100 #fefefe\n"
                    "pixels 0 0 4 1 ff8c80f2 ff8c80f2 ff8c80f2 ff8c80f2\n");
    // A repeating ellipse of no height is the same weighted average.
    paint_page_case("a repeating ellipse of no height is its weighted average",
                    "<!doctype html><style>body { margin: 0 } div { width: 4px; height: 1px;"
                    " background: repeating-radial-gradient(10px 0, #ff0000 0, #ffffff 1px,"
                    " #0000ff 10px) }</style><div></div>",
                    200, (os64_gui_rect_t){0, 0, 200, 100}, true,
                    "fill 0 0 200 100 #fefefe\n"
                    "pixels 0 0 4 1 ff8c80f2 ff8c80f2 ff8c80f2 ff8c80f2\n");
    // One of no height is the last stop's colour everywhere.
    paint_page_case("an ellipse of no height is its last colour",
                    "<!doctype html><style>body { margin: 0 } div { width: 4px; height: 1px;"
                    " background: radial-gradient(10px 0, #ff0000, #0000ff) }</style>"
                    "<div></div>",
                    200, (os64_gui_rect_t){0, 0, 200, 100}, true,
                    "fill 0 0 200 100 #fefefe\n"
                    "pixels 0 0 4 1 ff0000ff ff0000ff ff0000ff ff0000ff\n");
    // currentColor is the colour of the box it is drawn for: a gradient
    // taken by `inherit`, and an inherited text shadow, are the child's.
    paint_page_case("an inherited gradient's currentColor is the child's",
                    "<!doctype html><style>body { margin: 0 } div { width: 4px;"
                    " color: #00ff00; background-image: linear-gradient(currentColor,"
                    " currentColor) } p { margin: 0; height: 1px; color: #0000ff;"
                    " background-image: inherit }</style><div><p></p></div>",
                    200, (os64_gui_rect_t){0, 0, 200, 100}, true,
                    "fill 0 0 200 100 #fefefe\n"
                    "pixels 0 0 4 1 ff00ff00 ff00ff00 ff00ff00 ff00ff00\n"
                    "pixels 0 0 4 1 ff0000ff ff0000ff ff0000ff ff0000ff\n");
    paint_page_case("an inherited text shadow's currentColor is the child's",
                    "<!doctype html><style>div { color: #ff0000;"
                    " text-shadow: 1px 2px currentColor } p { color: #0000ff }</style>"
                    "<div><p>Hi", 100, (os64_gui_rect_t){0, 0, 100, 50}, true,
                    "fill 0 0 100 50 #fefefe\n"
                    "text \"Hi\" 9 32 #0000ff\n"
                    "text \"Hi\" 8 30 #0000ff\n");

    // A background clipped to the text (PILE3.md § The text clip) is drawn
    // through a TEXT CLIP: its bounds, the text in white into the mask,
    // then its colour and gradient into the group, and its close. On an
    // inline box, the piece's own text — "Hi" on its piece 0 2 12 16, as
    // the next case finds it — and the piece is its clip box. The text
    // then paints in its fill, here its colour, over the clip.
    paint_page_case("an inline background clipped to the text is drawn through its text",
                    "<!doctype html><style>body { margin: 0 } span {"
                    " background: #00ff00 linear-gradient(#ff0000, #ff0000);"
                    " background-clip: text }</style><span>Hi</span>",
                    100, (os64_gui_rect_t){0, 0, 100, 50}, true,
                    "fill 0 0 100 50 #fefefe\n"
                    "clip 0 2 12 16\n"
                    "text \"Hi\" 0 14 #ffffff clip 0 2 12 16\n"
                    "fill clip\n"
                    "fill 0 2 12 16 #00ff00\n"
                    "pixels 0 2 12 16 ffff0000 ffff0000\n"
                    "end clip\n"
                    "text \"Hi\" 0 14 #101010\n");
    // An inline box's picture is placed on its piece as its gradient is —
    // the piece its origin and clip box — and clipped to its text the same
    // way, so a span whose url() background shows through its text has
    // one (#262, Codex).
    paint_page_case("an inline picture is drawn on its piece",
                    "<!doctype html><style>body { margin: 0 } span {"
                    " background: url(a.png) }</style><span>Hi</span>",
                    100, (os64_gui_rect_t){0, 0, 100, 50}, true,
                    "fill 0 0 100 50 #fefefe\n"
                    "backdrop 0 2 12 16 layer 0 origin 0 2 12 16\n"
                    "text \"Hi\" 0 14 #101010\n");
    paint_page_case("an inline picture clipped to the text is drawn through its text",
                    "<!doctype html><style>body { margin: 0 } span {"
                    " background: url(a.png); background-clip: text; color: transparent }"
                    "</style><span>Hi</span>",
                    100, (os64_gui_rect_t){0, 0, 100, 50}, true,
                    "fill 0 0 100 50 #fefefe\n"
                    "clip 0 2 12 16\n"
                    "text \"Hi\" 0 14 #ffffff clip 0 2 12 16\n"
                    "fill clip\n"
                    "backdrop 0 2 12 16 layer 0 origin 0 2 12 16\n"
                    "end clip\n"
                    "text \"Hi\" 0 14 #000000/0\n");
    // A block's clip is its border box, 0 0 100 20; its text's ink is "Hi"
    // (0 2 12 16) and its 1px shadow, so the clip's bounds are 0 2 13 17.
    // Into the mask go the text and its underline — a pixel thick, a pixel
    // under the baseline at 14 — in white, but not the shadow, which is
    // drawn with the text: over the clip, then the text in its transparent
    // fill, then the underline in the colour.
    paint_page_case("a block's text clip: text and underline in the mask, the shadow over it",
                    "<!doctype html><style>body { margin: 0 } div {"
                    " background: linear-gradient(#ff0000, #ff0000); -webkit-background-clip: text;"
                    " -webkit-text-fill-color: transparent; text-decoration: underline;"
                    " text-shadow: 1px 1px #0000ff }</style><div>Hi</div>",
                    100, (os64_gui_rect_t){0, 0, 100, 50}, true,
                    "fill 0 0 100 50 #fefefe\n"
                    "clip 0 2 13 17\n"
                    "text \"Hi\" 0 14 #ffffff clip 0 0 100 20\n"
                    "fill 0 15 12 1 #ffffff\n"
                    "fill clip\n"
                    "pixels 0 0 100 20 ffff0000 ffff0000\n"
                    "end clip\n"
                    "text \"Hi\" 1 15 #0000ff\n"
                    "text \"Hi\" 0 14 #000000/0\n"
                    "fill 0 15 12 1 #101010\n");
    // The clip is the border box too: "Hi" is 12 across in a 6px div, so
    // the clip's bounds stop at 6 (0 2 6 16), and so does the pen's view —
    // the text past the border box is neither in the mask nor drawn into.
    paint_page_case("a text clip is cut to its border box",
                    "<!doctype html><style>body { margin: 0 } div { width: 6px;"
                    " background: linear-gradient(#ff0000, #ff0000); background-clip: text;"
                    " color: transparent }</style><div>Hi</div>",
                    100, (os64_gui_rect_t){0, 0, 100, 50}, true,
                    "fill 0 0 100 50 #fefefe\n"
                    "clip 0 2 6 16\n"
                    "text \"Hi\" 0 14 #ffffff clip 0 0 6 20\n"
                    "fill clip\n"
                    "pixels 0 0 6 20 ffff0000 ffff0000\n"
                    "end clip\n"
                    "text \"Hi\" 0 14 #000000/0\n");
    // A clip with nothing to draw — no colour, no picture, no gradient —
    // draws nothing, and the transparent text is not rescued: Chrome shows
    // nothing there either.
    paint_page_case("a text clip with no background draws nothing",
                    "<!doctype html><style>body { margin: 0 } div {"
                    " background-clip: text; color: transparent }</style><div>Hi</div>",
                    100, (os64_gui_rect_t){0, 0, 100, 50}, true,
                    "fill 0 0 100 50 #fefefe\n"
                    "text \"Hi\" 0 14 #000000/0\n");
    // A clip the face refuses is never the gradient as a box over the
    // transparent text, nor nothing: the text, in the clip, in one colour —
    // the middle of #000000 to #c80000, #640000 — and then its own
    // transparent fill.
    s_clip_refused = true;
    paint_page_case("a refused text clip draws its text in the gradient's middle",
                    "<!doctype html><style>body { margin: 0 } div {"
                    " background: linear-gradient(#000000, #c80000); background-clip: text;"
                    " color: transparent }</style><div>Hi</div>",
                    100, (os64_gui_rect_t){0, 0, 100, 50}, true,
                    "fill 0 0 100 50 #fefefe\n"
                    "text \"Hi\" 0 14 #640000 clip 0 0 100 20\n"
                    "text \"Hi\" 0 14 #000000/0\n");
    s_clip_refused = false;
    // A clip the face made whose layers then find no memory — the
    // gradient's pixels — is rescued as a refused one is, over what it
    // laid: the text in the gradient's middle, not a headline gone.
    s_paint_starved = true;
    paint_page_case("a text clip whose gradient finds no memory still draws its words",
                    "<!doctype html><style>body { margin: 0 } div {"
                    " background: linear-gradient(#000000, #c80000); background-clip: text;"
                    " color: transparent }</style><div>Hi</div>",
                    100, (os64_gui_rect_t){0, 0, 100, 50}, true,
                    "fill 0 0 100 50 #fefefe\n"
                    "clip 0 2 12 16\n"
                    "text \"Hi\" 0 14 #ffffff clip 0 0 100 20\n"
                    "fill clip\n"
                    "end clip\n"
                    "text \"Hi\" 0 14 #640000 clip 0 0 100 20\n"
                    "text \"Hi\" 0 14 #000000/0\n");
    s_paint_starved = false;
    s_clip_refused = true;
    // Its colour, when it has one, at full opacity: a half-transparent
    // #c80000 rescues the text in #c80000.
    paint_page_case("a refused text clip draws its text in its colour, opaque",
                    "<!doctype html><style>body { margin: 0 } div {"
                    " background-color: rgba(200, 0, 0, 0.5); background-clip: text;"
                    " color: transparent }</style><div>Hi</div>",
                    100, (os64_gui_rect_t){0, 0, 100, 50}, true,
                    "fill 0 0 100 50 #fefefe\n"
                    "text \"Hi\" 0 14 #c80000 clip 0 0 100 20\n"
                    "text \"Hi\" 0 14 #000000/0\n");
    s_clip_refused = false;
    // An inline element's gradient is painted on its piece of the line,
    // the piece its tile: one solid-colour gradient covers the piece
    // exactly, under the text.
    paint_page_case("an inline gradient paints its piece",
                    "<!doctype html><style>body { margin: 0 } span {"
                    " background: linear-gradient(#ff0000, #ff0000) }</style><span>Hi</span>",
                    100, (os64_gui_rect_t){0, 0, 100, 50}, true,
                    "fill 0 0 100 50 #fefefe\n"
                    "pixels 0 2 12 16 ffff0000 ffff0000\n"
                    "text \"Hi\" 0 14 #101010\n");

    // The canvas's background is placed in the ROOT's origin box, whichever
    // element it came from (Backgrounds 3 § 2.11.2): the body's 2px tile,
    // its origin the content box, sits inside the root's 1px of padding.
    paint_page_case("a canvas background is placed in the root's origin box",
                    "<!doctype html><style>html { padding: 1px } body { margin: 0;"
                    " background: linear-gradient(#ff0000, #ff0000) no-repeat;"
                    " background-size: 2px 2px; background-origin: content-box }</style>",
                    4, (os64_gui_rect_t){0, 0, 4, 4}, true,
                    "fill 0 0 4 4 #fefefe\n"
                    "pixels 0 0 4 4 00000000 00000000 00000000 00000000"
                    " 00000000 ffff0000 ffff0000 00000000 00000000 ffff0000 ffff0000 00000000"
                    " 00000000 00000000 00000000 00000000\n");
    // The canvas's background is drawn across the canvas whatever
    // background-clip says, `text` included (§ 2.11.1) — Chrome fills it —
    // while the body's own box, the canvas owner, draws nothing of it.
    paint_page_case("a canvas background ignores background-clip: text",
                    "<!doctype html><style>html { height: 4px } body { margin: 0;"
                    " background: #00ff00 linear-gradient(#ff0000, #ff0000);"
                    " background-clip: text }</style>",
                    4, (os64_gui_rect_t){0, 0, 4, 4}, true,
                    "fill 0 0 4 4 #00ff00\n"
                    "pixels 0 0 4 4 ffff0000 ffff0000 ffff0000 ffff0000 ffff0000 ffff0000"
                    " ffff0000 ffff0000 ffff0000 ffff0000 ffff0000 ffff0000 ffff0000 ffff0000"
                    " ffff0000 ffff0000\n");
    // Groups nest, each laid over what was under it when it opened, and a
    // group none of which shows opens empty: the far one at 520, cut to a
    // view that ends at 100, has no height.
    paint_page_case("groups nest; one out of view opens empty",
                    "<!doctype html><style>body { margin: 0 } div { opacity: 0.5 }"
                    " .in { height: 20px; background: #0000ff }"
                    " .far { margin-top: 500px; height: 20px }</style>"
                    "<div><div class=in></div></div><div class=far></div>",
                    200, (os64_gui_rect_t){0, 0, 200, 100}, true,
                    "fill 0 0 200 100 #fefefe\n"
                    "group 0 0 200 20\n"
                    "group 0 0 200 20\n"
                    "fill 0 0 200 20 #0000ff\n"
                    "end group 128\n"
                    "end group 128\n"
                    "group 0 520 200 0\n"
                    "end group 128\n");
    // A box turned a quarter about its centre (50, 10) is DRAWN THROUGH
    // (PILE3.md § Transforms, the painter): (x, y) goes to (60 - y, x -
    // 40). The face is asked to lay its own coordinates through that, and
    // only what can show: the view taken back is 40 to 140 across and -140
    // to 60 down, so of its 100 by 20, the part from 40 across — from 39,
    // a pixel more for the bilinear sample at the edge. Inside, it paints
    // where it was laid out.
    paint_page_case("a turned block is laid through its matrix, painted in its own place",
                    "<!doctype html><style>body { margin: 0 } .t { width: 100px; height: 20px;"
                    " background: #00ff00; transform: rotate(90deg) }</style><div class=t></div>",
                    200, (os64_gui_rect_t){0, 0, 200, 100}, true,
                    "fill 0 0 200 100 #fefefe\n"
                    "through 39 0 61 20 0 1000 -1000 0 60000 -40000 clip 0 0 200 100\n"
                    "fill 39 0 61 20 #00ff00\n"
                    "end through 255\n");
    // KEPT DRAWINGS (PILE3.md § Transforms, the painter: Kept drawings). The
    // same turned block, with a 20px square in its left end that the view
    // taken back does not reach. A face that keeps drawings is asked
    // first, with the tree, the box, its `drawn` (0: laid out, no tick
    // since), the group's own bounds whole and the scroll. Answered NO, it
    // is painted as above, the square cut away.
    s_keeps = true;
    static const char kKeptPage[] =
        "<!doctype html><style>body { margin: 0 } .t { width: 100px; height: 20px;"
        " background: #00ff00; transform: rotate(90deg) } .c { width: 20px; height: 20px;"
        " background: #0000ff }</style><div class=t><div class=c></div></div>";
    s_keep_answer = YONDER_KEEP_NO;
    paint_page_case("a face that keeps is asked first; answered no, it is painted as ever",
                    kKeptPage, 200, (os64_gui_rect_t){0, 0, 200, 100}, true,
                    "fill 0 0 200 100 #fefefe\n"
                    "keep? div drawn 0 bounds 0 0 100 20 scroll 0 0 tree set\n"
                    "through 39 0 61 20 0 1000 -1000 0 60000 -40000 clip 0 0 200 100\n"
                    "fill 39 0 61 20 #00ff00\n"
                    "end through 255\n");
    // MAKE: opened with all of its bounds and painted whole, the square
    // the view cannot show included, and kept at its close.
    s_keep_answer = YONDER_KEEP_MAKE;
    paint_page_case("made to be kept, a turned block is painted whole and kept",
                    kKeptPage, 200, (os64_gui_rect_t){0, 0, 200, 100}, true,
                    "fill 0 0 200 100 #fefefe\n"
                    "keep? div drawn 0 bounds 0 0 100 20 scroll 0 0 tree set\n"
                    "through 0 0 100 20 0 1000 -1000 0 60000 -40000 clip 0 0 200 100 make\n"
                    "fill 0 0 100 20 #00ff00\n"
                    "fill 0 0 20 20 #0000ff\n"
                    "end through 255 kept\n");
    // HAVE: opened with its bounds, nothing painted inside, its close laying
    // what was kept.
    s_keep_answer = YONDER_KEEP_HAVE;
    paint_page_case("a kept turned block is laid with nothing painted",
                    kKeptPage, 200, (os64_gui_rect_t){0, 0, 200, 100}, true,
                    "fill 0 0 200 100 #fefefe\n"
                    "keep? div drawn 0 bounds 0 0 100 20 scroll 0 0 tree set\n"
                    "through 0 0 100 20 0 1000 -1000 0 60000 -40000 clip 0 0 200 100 have\n"
                    "end through 255\n");
    // A HAVE the face refuses (the drawing was let go) is opened again as
    // NO, and painted as ever.
    s_have_refused = true;
    paint_page_case("a kept drawing let go is painted as ever",
                    kKeptPage, 200, (os64_gui_rect_t){0, 0, 200, 100}, true,
                    "fill 0 0 200 100 #fefefe\n"
                    "keep? div drawn 0 bounds 0 0 100 20 scroll 0 0 tree set\n"
                    "through 39 0 61 20 0 1000 -1000 0 60000 -40000 clip 0 0 200 100\n"
                    "fill 39 0 61 20 #00ff00\n"
                    "end through 255\n");
    s_have_refused = false;
    // What a kept drawing cannot hold spoils it: made, painted whole, and
    // not kept. A turned group inside the face has no memory for, drawn
    // upright: a later paint might lay it.
    // The square turned about its own centre: asked, refused as MAKE and
    // again as NO, so drawn upright where it was laid out.
    s_keep_answer = YONDER_KEEP_MAKE;
    s_inner_through_refused = true;
    paint_page_case("a group inside drawn upright spoils the keeping",
                    "<!doctype html><style>body { margin: 0 } .t { width: 100px; height: 20px;"
                    " background: #00ff00; transform: rotate(90deg) } .c { width: 20px;"
                    " height: 20px; background: #0000ff; transform: rotate(90deg) }</style>"
                    "<div class=t><div class=c></div></div>",
                    200, (os64_gui_rect_t){0, 0, 200, 100}, true,
                    "fill 0 0 200 100 #fefefe\n"
                    "keep? div drawn 0 bounds 0 0 100 20 scroll 0 0 tree set\n"
                    "through 0 0 100 20 0 1000 -1000 0 60000 -40000 clip 0 0 200 100 make\n"
                    "fill 0 0 100 20 #00ff00\n"
                    "keep? div drawn 0 bounds 0 0 20 20 scroll 0 0 tree set\n"
                    "fill 0 0 20 20 #0000ff\n"
                    "end through 255\n");
    s_inner_through_refused = false;
    // A layer refused inside: its group drawn plain, which a later paint
    // might not.
    s_filter_refused = true;
    paint_page_case("a layer refused inside spoils the keeping",
                    "<!doctype html><style>body { margin: 0 } .t { width: 100px; height: 20px;"
                    " background: #00ff00; transform: rotate(90deg) } .c { width: 20px;"
                    " height: 20px; background: #0000ff; filter: invert(1) }</style>"
                    "<div class=t><div class=c></div></div>",
                    200, (os64_gui_rect_t){0, 0, 200, 100}, true,
                    "fill 0 0 200 100 #fefefe\n"
                    "keep? div drawn 0 bounds 0 0 100 20 scroll 0 0 tree set\n"
                    "through 0 0 100 20 0 1000 -1000 0 60000 -40000 clip 0 0 200 100 make\n"
                    "fill 0 0 100 20 #00ff00\n"
                    "group 0 0 20 20\n"
                    "fill 0 0 20 20 #0000ff\n"
                    "end group 255\n"
                    "end through 255\n");
    s_filter_refused = false;
    // A picture inside comes, moves and goes with no tick to say so.
    paint_page_case("a picture inside spoils the keeping",
                    "<!doctype html><style>body { margin: 0 } .t { width: 100px; height: 20px;"
                    " background: #00ff00; transform: rotate(90deg) } img { display: block;"
                    " width: 20px; height: 20px }</style>"
                    "<div class=t><img src=p.png></div>",
                    200, (os64_gui_rect_t){0, 0, 200, 100}, true,
                    "fill 0 0 200 100 #fefefe\n"
                    "keep? div drawn 0 bounds 0 0 100 20 scroll 0 0 tree set\n"
                    "through 0 0 100 20 0 1000 -1000 0 60000 -40000 clip 0 0 200 100 make\n"
                    "fill 0 0 100 20 #00ff00\n"
                    "image 0 0 20 20 clip 0 0 100 20\n"
                    "end through 255\n");
    // Made whole, the walk culls nothing inside: moved 30 back and turned a
    // quarter about (50, 10) — (x, y) to (30 - y, x - 40) — the square at
    // the start lands above the view, and where an upright drawing puts
    // it, 30 back, is left of it, so the walk passes it by unless asked
    // for all.
    paint_page_case("made whole, the walk hands over what it would cull",
                    "<!doctype html><style>body { margin: 0 } .t { width: 100px; height: 20px;"
                    " background: #00ff00; transform: translateX(-30px) rotate(90deg) }"
                    " .c { width: 20px; height: 20px; background: #0000ff }</style>"
                    "<div class=t><div class=c></div></div>",
                    200, (os64_gui_rect_t){0, 0, 200, 100}, true,
                    "fill 0 0 200 100 #fefefe\n"
                    "keep? div drawn 0 bounds 0 0 100 20 scroll 0 0 tree set\n"
                    "through 0 0 100 20 0 1000 -1000 0 30000 -40000 clip 0 0 200 100 make\n"
                    "fill 0 0 100 20 #00ff00\n"
                    "fill 0 0 20 20 #0000ff\n"
                    "end through 255 kept\n");
    // A kept drawing is laid layer and all: a filtered turned box opens no
    // layer when its drawing is kept.
    s_keep_answer = YONDER_KEEP_HAVE;
    paint_page_case("a kept filtered block opens no layer",
                    "<!doctype html><style>body { margin: 0 } .t { width: 100px; height: 20px;"
                    " background: #00ff00; transform: rotate(90deg); filter: invert(1) }</style>"
                    "<div class=t></div>",
                    200, (os64_gui_rect_t){0, 0, 200, 100}, true,
                    "fill 0 0 200 100 #fefefe\n"
                    "keep? div drawn 0 bounds 0 0 100 20 scroll 0 0 tree set\n"
                    "through 0 0 100 20 0 1000 -1000 0 60000 -40000 clip 0 0 200 100 have\n"
                    "end through 255\n");
    s_keep_answer = YONDER_KEEP_MAKE;
    // Each other thing a kept drawing cannot hold spoils it: a frame's
    // stand-in, a control, a background picture, a mask picture.
    paint_page_case("a frame inside spoils the keeping",
                    "<!doctype html><style>body { margin: 0 } .t { width: 100px; height: 20px;"
                    " background: #00ff00; transform: rotate(90deg) } iframe { display: block;"
                    " width: 20px; height: 20px; border: 0 }</style>"
                    "<div class=t><iframe src=f.html></iframe></div>",
                    200, (os64_gui_rect_t){0, 0, 200, 100}, true,
                    "fill 0 0 200 100 #fefefe\n"
                    "keep? div drawn 0 bounds 0 0 100 20 scroll 0 0 tree set\n"
                    "through 0 0 100 20 0 1000 -1000 0 60000 -40000 clip 0 0 200 100 make\n"
                    "fill 0 0 100 20 #00ff00\n"
                    "stand-in iframe link 0 0 0 20 20 ink 0000ee paper f0f0f0\n"
                    "end through 255\n");
    paint_page_case("a control inside spoils the keeping",
                    "<!doctype html><style>body { margin: 0 } .t { width: 100px; height: 20px;"
                    " background: #00ff00; transform: rotate(90deg) }</style>"
                    "<div class=t><input type=checkbox></div>",
                    200, (os64_gui_rect_t){0, 0, 200, 100}, true,
                    "fill 0 0 200 100 #fefefe\n"
                    "keep? div drawn 0 bounds 0 0 160 26 scroll 0 0 tree set\n"
                    "through 0 0 160 26 0 1000 -1000 0 60000 -40000 clip 0 0 200 100 make\n"
                    "fill 0 0 100 20 #00ff00\n"
                    "control 0 0 0 160 20\n"
                    "end through 255\n");
    paint_page_case("a background picture inside spoils the keeping",
                    "<!doctype html><style>body { margin: 0 } .t { width: 100px; height: 20px;"
                    " background: #00ff00; transform: rotate(90deg) } .c { width: 20px;"
                    " height: 20px; background-image: url(p.png) }</style>"
                    "<div class=t><div class=c></div></div>",
                    200, (os64_gui_rect_t){0, 0, 200, 100}, true,
                    "fill 0 0 200 100 #fefefe\n"
                    "keep? div drawn 0 bounds 0 0 100 20 scroll 0 0 tree set\n"
                    "through 0 0 100 20 0 1000 -1000 0 60000 -40000 clip 0 0 200 100 make\n"
                    "fill 0 0 100 20 #00ff00\n"
                    "backdrop 0 0 20 20 layer 0 origin 0 0 20 20\n"
                    "end through 255\n");
    paint_page_case("a mask picture inside spoils the keeping",
                    "<!doctype html><style>body { margin: 0 } .t { width: 100px; height: 20px;"
                    " background: #00ff00; transform: rotate(90deg) } .c { width: 20px;"
                    " height: 20px; background: #0000ff; mask-image: url(m.png) }</style>"
                    "<div class=t><div class=c></div></div>",
                    200, (os64_gui_rect_t){0, 0, 200, 100}, true,
                    "fill 0 0 200 100 #fefefe\n"
                    "keep? div drawn 0 bounds 0 0 100 20 scroll 0 0 tree set\n"
                    "through 0 0 100 20 0 1000 -1000 0 60000 -40000 clip 0 0 200 100 make\n"
                    "fill 0 0 100 20 #00ff00\n"
                    "filter 0 0 20 20\n"
                    "fill 0 0 20 20 #0000ff\n"
                    "filter 0 0 20 20\n"
                    "backdrop 0 0 20 20 mask 0 origin 0 0 20 20\n"
                    "take\n"
                    "end filter 0 #101010 255 cover 0\n"
                    "end through 255\n");
    paint_page_case("an inline box's picture inside spoils the keeping",
                    "<!doctype html><style>body { margin: 0 } .t { width: 100px; height: 20px;"
                    " transform: rotate(90deg) } span { background-image: url(p.png) }</style>"
                    "<div class=t><span>Hi</span></div>",
                    200, (os64_gui_rect_t){0, 0, 200, 100}, true,
                    "fill 0 0 200 100 #fefefe\n"
                    "keep? div drawn 0 bounds 0 0 100 20 scroll 0 0 tree set\n"
                    "through 0 0 100 20 0 1000 -1000 0 60000 -40000 clip 0 0 200 100 make\n"
                    "backdrop 0 2 12 16 layer 0 origin 0 2 12 16\n"
                    "text \"Hi\" 0 14 #101010 clip 0 0 100 20\n"
                    "end through 255\n");
    // A canvas is a replaced box where scripting is on.
    s_canvas_verb = true;
    s_paint_scripting = true;
    paint_page_case("a canvas inside spoils the keeping",
                    "<!doctype html><style>body { margin: 0 } .t { width: 100px; height: 20px;"
                    " background: #00ff00; transform: rotate(90deg) } canvas { display: block }</style>"
                    "<div class=t><canvas width=20 height=20></canvas></div>",
                    200, (os64_gui_rect_t){0, 0, 200, 100}, true,
                    "fill 0 0 200 100 #fefefe\n"
                    "keep? div drawn 0 bounds 0 0 100 20 scroll 0 0 tree set\n"
                    "through 0 0 100 20 0 1000 -1000 0 60000 -40000 clip 0 0 200 100 make\n"
                    "fill 0 0 100 20 #00ff00\n"
                    "canvas 0 0 20 20 clip 0 0 100 20\n"
                    "end through 255\n");
    s_canvas_verb = false;
    s_paint_scripting = false;
    paint_page_case("a background attribute's picture inside spoils the keeping",
                    "<!doctype html><style>body { margin: 0 } .t { width: 100px; height: 20px;"
                    " transform: rotate(90deg) } table { border-spacing: 0 } td { padding: 0;"
                    " width: 20px; height: 20px }</style>"
                    "<div class=t><table><tr><td background=p.png></td></tr></table></div>",
                    200, (os64_gui_rect_t){0, 0, 200, 100}, true,
                    "fill 0 0 200 100 #fefefe\n"
                    "keep? div drawn 0 bounds 0 0 100 20 scroll 0 0 tree set\n"
                    "through 0 0 100 20 0 1000 -1000 0 60000 -40000 clip 0 0 200 100 make\n"
                    "backdrop 0 0 20 20 from 0 0 origin 0 0 20 20\n"
                    "end through 255\n");
    // A MAKE the face cannot open (its sheets past its limits) is opened
    // again as NO, cut to what shows.
    s_make_refused = true;
    paint_page_case("a making the face refuses is opened again as no",
                    kKeptPage, 200, (os64_gui_rect_t){0, 0, 200, 100}, true,
                    "fill 0 0 200 100 #fefefe\n"
                    "keep? div drawn 0 bounds 0 0 100 20 scroll 0 0 tree set\n"
                    "through 39 0 61 20 0 1000 -1000 0 60000 -40000 clip 0 0 200 100\n"
                    "fill 39 0 61 20 #00ff00\n"
                    "end through 255\n");
    s_make_refused = false;
    // Nothing inside a kept drawing that is laid opens anything: a
    // filtered child at the group's corner, whose blur would reach a
    // square round the origin, opens no layer. The blur's reach, three box
    // blurs of 2, grows the group's bounds 12 all round.
    s_keep_answer = YONDER_KEEP_HAVE;
    paint_page_case("a filtered child inside a kept drawing opens no layer",
                    "<!doctype html><style>body { margin: 0 } .t { width: 100px; height: 20px;"
                    " background: #00ff00; transform: rotate(90deg) } .c { width: 20px;"
                    " height: 20px; background: #0000ff; filter: blur(4px) }</style>"
                    "<div class=t><div class=c></div></div>",
                    200, (os64_gui_rect_t){0, 0, 200, 100}, true,
                    "fill 0 0 200 100 #fefefe\n"
                    "keep? div drawn 0 bounds -12 -12 112 44 scroll 0 0 tree set\n"
                    "through -12 -12 112 44 0 1000 -1000 0 60000 -40000 clip 0 0 200 100 have\n"
                    "end through 255\n");
    s_keep_answer = YONDER_KEEP_MAKE;
    // A text clip the face cannot make: its text drawn in one colour.
    s_clip_refused = true;
    paint_page_case("a text clip drawn in one colour spoils the keeping",
                    "<!doctype html><style>body { margin: 0 } .t { width: 100px; height: 20px;"
                    " transform: rotate(90deg); background: linear-gradient(#ff0000, #0000ff);"
                    " background-clip: text; color: transparent }</style>"
                    "<div class=t>Hi</div>",
                    200, (os64_gui_rect_t){0, 0, 200, 100}, true,
                    "fill 0 0 200 100 #fefefe\n"
                    "keep? div drawn 0 bounds 0 0 100 20 scroll 0 0 tree set\n"
                    "through 0 0 100 20 0 1000 -1000 0 60000 -40000 clip 0 0 200 100 make\n"
                    "text \"Hi\" 0 14 #800080 clip 0 0 100 20\n"
                    "text \"Hi\" 0 14 #000000/0 clip 0 0 100 20\n"
                    "end through 255\n");
    s_clip_refused = false;
    s_keeps = false;
    s_keep_answer = YONDER_KEEP_NO;
    // A face with no room for it has it drawn upright where its origin
    // goes: moved 30 across first, the centre goes 30 across.
    s_through_refused = true;
    paint_page_case("a turned block the face cannot lay is drawn upright, moved",
                    "<!doctype html><style>body { margin: 0 } .t { width: 100px; height: 20px;"
                    " background: #00ff00; transform: translateX(30px) rotate(90deg) }</style>"
                    "<div class=t></div>",
                    200, (os64_gui_rect_t){0, 0, 200, 100}, true,
                    "fill 0 0 200 100 #fefefe\n"
                    "fill 30 0 100 20 #00ff00\n");
    s_through_refused = false;
    // What clips it from outside is the face's to lay it inside, not the
    // painter's to cut its own coordinates by. Laid 40 down in a 50 tall
    // wrapper and turned about (10, 50) — (x, y) to (60 - y, x + 40) — what
    // lands above 50 is its own left 10 (and a pixel more for the bilinear
    // sample at the edge), all 20 of its height: so much is painted, and the
    // clip goes to the face.
    paint_page_case("what clips a turned block from outside is laid by, not painted by",
                    "<!doctype html><style>body { margin: 0 } .w { display: flow-root; overflow: clip; height: 50px }"
                    " .t { margin-top: 40px; width: 20px; height: 20px; background: #00ff00;"
                    " transform: rotate(90deg) }</style><div class=w><div class=t></div></div>",
                    200, (os64_gui_rect_t){0, 0, 200, 100}, true,
                    "fill 0 0 200 100 #fefefe\n"
                    "through 0 40 11 20 0 1000 -1000 0 60000 40000 clip 0 0 200 50\n"
                    "fill 0 40 11 20 #00ff00\n"
                    "end through 255\n");
    // A matrix that collapses an axis draws nothing — scaleX(0), and a turn
    // edge-on, rotateX(90deg) — nor does a turn that sends the box out of
    // the view, though upright it would be in it: turned back a quarter
    // about its corner (0, 0), (x, y) goes to (y, -x), all of it above the
    // view.
    paint_page_case("a collapsed or turned-away block paints nothing",
                    "<!doctype html><style>body { margin: 0 } div { width: 100px; height: 20px;"
                    " background: #00ff00 } .z { transform: scaleX(0) }"
                    " .away { transform-origin: 0 0; transform: rotate(-90deg) }"
                    " .edge { transform: rotateX(90deg) }</style>"
                    "<div class=away></div><div class=z></div><div class=edge></div>",
                    200, (os64_gui_rect_t){0, 0, 200, 100}, true,
                    "fill 0 0 200 100 #fefefe\n");
    // Refused, it is drawn upright still inside what clips it from outside:
    // turned about its centre, upright it is where it was laid out, and the
    // 50 tall wrapper cuts its foot.
    s_through_refused = true;
    paint_page_case("a turned block drawn upright keeps the clip outside it",
                    "<!doctype html><style>body { margin: 0 } .w { display: flow-root; overflow: clip;"
                    " height: 50px } .t { margin-top: 40px; width: 20px; height: 20px;"
                    " background: #00ff00; transform: rotate(90deg) }</style>"
                    "<div class=w><div class=t></div></div>",
                    200, (os64_gui_rect_t){0, 0, 200, 100}, true,
                    "fill 0 0 200 100 #fefefe\n"
                    "fill 0 40 20 10 #00ff00\n");
    s_through_refused = false;
    // A scale near zero (1e-11, still above what cannot be undone) takes
    // the view back past both of a rect's limits, as wide as one can say;
    // its edge pixel is added without overflowing, and the box is laid
    // through, not dropped upright.
    paint_page_case("a block scaled near zero is laid through",
                    "<!doctype html><style>body { margin: 0 } .t { width: 100px; height: 20px;"
                    " background: #00ff00; transform: scaleX(1e-11) }</style><div class=t></div>",
                    200, (os64_gui_rect_t){0, 0, 200, 100}, true,
                    "fill 0 0 200 100 #fefefe\n"
                    "through 0 0 100 20 0 0 0 1000 50000 0 clip 0 0 200 100\n"
                    "fill 0 0 100 20 #00ff00\n"
                    "end through 255\n");
    // Past the painter's 64 open groups, a turned box is not painted.
    {
        static char deep[8192];
        size_t at = 0;
        at += (size_t)snprintf(deep + at, sizeof(deep) - at,
                               "<!doctype html><style>body { margin: 0 } i { display: block;"
                               " opacity: 0.99 } .t { width: 100px; height: 20px;"
                               " background: #00ff00; transform: rotate(90deg) }</style>");
        for (int k = 0; k < 64; k++)
            at += (size_t)snprintf(deep + at, sizeof(deep) - at, "<i>");
        snprintf(deep + at, sizeof(deep) - at, "<div class=t></div>");
        // 64 groups, each holding the turned box's bounds taken out: 40 to
        // 60 across and -40 to 60 down, cut to the view.
        static char want[8192];
        size_t w = (size_t)snprintf(want, sizeof(want), "fill 0 0 200 100 #fefefe\n");
        for (int k = 0; k < 64; k++)
            w += (size_t)snprintf(want + w, sizeof(want) - w, "group 0 0 200 60\n");
        for (int k = 0; k < 64; k++)
            w += (size_t)snprintf(want + w, sizeof(want) - w, "end group 252\n");
        paint_page_case("a turned block past the deepest kept group is not painted", deep, 200,
                        (os64_gui_rect_t){0, 0, 200, 100}, true, want);
    }
    // Turned and translucent, it is one group, laid through at its alpha.
    paint_page_case("a turned translucent block is one group, laid through at its alpha",
                    "<!doctype html><style>body { margin: 0 } .t { width: 100px; height: 20px;"
                    " background: #00ff00; opacity: 0.5; transform: rotate(90deg) }</style>"
                    "<div class=t></div>",
                    200, (os64_gui_rect_t){0, 0, 200, 100}, true,
                    "fill 0 0 200 100 #fefefe\n"
                    "through 39 0 61 20 0 1000 -1000 0 60000 -40000 clip 0 0 200 100\n"
                    "fill 39 0 61 20 #00ff00\n"
                    "end through 128\n");
}
