/* getBBox FROM THE LAYOUT (svg.h § THE MEASURE SCENES): the shapes of the
 * measuring capture (Chrome 159's answers, the kit's chrome_svgm.txt),
 * row by row, each answered from the scene the page's drawing is made
 * from. Text is measured by a later slice and answers zeros here, so the
 * root's box is its shapes' alone (the capture's root row counts its text,
 * five pixels lower). */
#define SVG_MEASURE_SHAPES \
    "<svg id=root width=600 height=400>" \
    "<rect id=rect x=10 y=20 width=50 height=30 fill=red />" \
    "<rect id=rectStroke x=70 y=20 width=50 height=30 fill=none stroke=black stroke-width=10 />" \
    "<rect id=rectZero x=5 y=5 width=0 height=0 />" \
    "<rect id=rectRound x=130 y=20 width=50 height=30 rx=8 />" \
    "<circle id=circle cx=220 cy=40 r=20 />" \
    "<ellipse id=ellipse cx=280 cy=40 rx=25 ry=12 />" \
    "<line id=line x1=320 y1=20 x2=380 y2=60 stroke=black stroke-width=4 />" \
    "<polyline id=polyline points='400,20 440,60 470,25' fill=none stroke=black />" \
    "<polygon id=polygon points='490,20 540,60 500,60' />" \
    "<path id=pathLines d='M10 100 L60 100 L60 140 Z' />" \
    "<path id=pathCubic d='M80 140 C90 90 140 90 150 140' fill=none stroke=black />" \
    "<path id=pathQuad d='M170 140 Q195 80 220 140' fill=none stroke=black />" \
    "<path id=pathArc d='M240 120 A30 20 0 0 1 300 120' fill=none stroke=black />" \
    "<path id=pathArcLarge d='M320 120 A20 20 0 1 0 360 120' fill=none stroke=black />" \
    "<path id=pathRel d='m380 100 h40 v30 h-40 z' />" \
    "<path id=pathMulti d='M440 100 L470 100 M440 130 L480 140' />" \
    "<path id=pathEmpty />" \
    "<path id=pathMoveOnly d='M500 100' />" \
    "<path id=pathLen d='M10 160 L110 160' pathLength=10 stroke=black stroke-dasharray=1 />" \
    "<g id=group><rect x=10 y=180 width=20 height=20 /><circle cx=60 cy=200 r=10 /></g>" \
    "<g id=groupT transform='translate(100 170)'><rect id=inT x=10 y=10 width=20 height=20 transform='scale(2)' /></g>" \
    "<g id=groupNest transform='translate(200 170) rotate(30)'><g transform='scale(1.5)'>" \
    "<rect id=inNest x=0 y=0 width=20 height=10 /></g></g>" \
    "<g id=groupEmpty />" \
    "<defs><rect id=defRect x=0 y=0 width=15 height=25 /></defs>" \
    "<use id=use href='#defRect' x=300 y=180 />" \
    "<rect id=hidden x=350 y=180 width=20 height=20 style='display:none' />" \
    "<rect id=invis x=380 y=180 width=20 height=20 visibility=hidden />" \
    "<svg id=inner x=420 y=170 width=100 height=50 viewBox='0 0 50 25'><rect id=inInner x=5 y=5 width=10 height=10 /></svg>" \
    "<text id=text1 x=10 y=260>Hello world</text>" \
    "<path id=tpPath d='M200 380 L500 380' fill=none />" \
    "</svg>" \
    "<svg id=vb width=200 height=100 viewBox='0 0 100 50'><rect id=inVb x=10 y=10 width=20 height=10 /></svg>" \
    "<svg width=10 height=10 style='display:none'><rect id=inHiddenSvg width=5 height=5 /></svg>"
#define SVG_MEASURE_ROWS \
    "rect:10,20,50,30 rectStroke:70,20,50,30 rectZero:5,5,0,0 rectRound:130,20,50,30 circle:200,20,40,40 " \
    "ellipse:255,28,50,24 line:320,20,60,40 polyline:400,20,70,40 polygon:490,20,50,40 pathLines:10,100,50,40 " \
    "pathCubic:80,102.5,70,37.5 pathQuad:170,110,50,30 pathArc:240,100,60,20 pathArcLarge:320,120,40,20 " \
    "pathRel:380,100,40,30 pathMulti:440,100,40,40 pathEmpty:0,0,0,0 pathMoveOnly:500,100,0,0 " \
    "pathLen:10,160,100,0 group:10,180,60,30 groupT:20,20,40,40 inT:10,10,20,20 groupNest:0,0,30,15 " \
    "inNest:0,0,20,10 groupEmpty:0,0,0,0 defRect:0,0,15,25 use:300,180,15,25 hidden:0,0,0,0 " \
    "invis:380,180,20,20 inner:5,5,10,10 inInner:5,5,10,10 vb:10,10,20,10 inVb:10,10,20,10 " \
    "tpPath:200,380,300,0 text1:0,0,0,0 root:10,20,530,360 inHiddenSvg:0,0,0,0"
static void svg_measure_cases(void)
{
    probe_page("<!doctype html><style>body{margin:0}svg{display:block}</style><p id=result>pending</p>"
        SVG_MEASURE_SHAPES
        "<script>try{var NS='http://www.w3.org/2000/svg',bad=[],n=0;"
        "function r2(v){return String(Math.round(v*100)/100)}"
        "function box(b){return [b.x,b.y,b.width,b.height].map(r2).join()}"
        "'" SVG_MEASURE_ROWS "'.split(' ').forEach(function(row){var p=row.split(':'),got=box(document.getElementById(p[0]).getBBox());"
        "n++;if(got!==p[1])bad.push(p[0]+' '+got);});"
        /* A fresh answer after a change, laid out again first. */
        "var r=document.getElementById('rect');r.setAttribute('width','80');"
        "if(box(r.getBBox())!=='10,20,80,30')bad.push('afterSet '+box(r.getBBox()));"
        "if(box(document.getElementById('root').getBBox())!=='10,20,530,360')bad.push('root after set');"
        /* Detached: not rendered, zeros. */
        "var d=document.createElementNS(NS,'rect');d.setAttribute('width','9');"
        "if(box(d.getBBox())!=='0,0,0,0')bad.push('detached '+box(d.getBBox()));"
        /* A box read a thousand times keeps its answer. */
        "for(var i=0;i<1000;i++)if(r.getBBox().width!==80){bad.push('repeat');break}"
        "document.getElementById('result').textContent=bad.length?'failed '+bad.join('; '):'passed '+n;"
        "}catch(e){document.getElementById('result').textContent='failed '+e.name+' '+e.message}</script>",true);
    for(unsigned i=0;i<20;i++)if(!script_turn())break;
    if(!probe_text_is("result","passed 37"))fprintf(stderr,"SVG measure: %s console %s\n",probe_text_of("result"),yonder_host_console);
    check(probe_text_is("result","passed 37"),"SVG getBBox: the capture's shapes, groups, use, viewports and the not rendered");
    probe_drop();
}

/* getBBox from a script the parser runs: the scenes are made on the page
 * still arriving, go with it when it is shown, and are freed with it when
 * the navigation is dropped first (the sanitized build's leak check is the
 * proof of the last). */
#define SVG_MEASURE_PARSE "<svg width=100 height=50><rect id=r x=3 y=4 width=10 height=12 /></svg><p id=out>-</p>" \
    "<script>var b=document.getElementById('r').getBBox();" \
    "document.getElementById('out').textContent=[b.x,b.y,b.width,b.height].join()</script>"
static void svg_measure_stream_cases(void)
{
    loop_page(SVG_MEASURE_PARSE "<p>tail</p>");
    check(loop_settle() && probe_text_is("out", "3,4,10,12") && g.page.svg_measures != NULL &&
              g.page.svg_bytes > 0 && g.stream.page.svg_measures == NULL && g.stream.page.svg_bytes == 0,
          "SVG measure: a parse-time getBBox's scenes go with the page shown, charged to it");
    check(frames_js("var b=document.getElementById('r').getBBox();"
                    "document.getElementById('out').textContent=[b.x,b.y,b.width,b.height].join(' ')") &&
              probe_text_is("out", "3 4 10 12"),
          "SVG measure: the page shown measures through the scenes it took");
    /* What they were charged comes back to the page they went with. */
    yonder_svg_cache_free(g.page.svg_cache);
    g.page.svg_cache = NULL;
    yonder_svg_measures_free(g.page.svg_measures);
    g.page.svg_measures = NULL;
    check(g.page.svg_bytes == 0, "SVG measure: the scenes' charge is the shown page's to give back");
    loop_drop();
    loop_page(SVG_MEASURE_PARSE "<script src=hold.js></script><p>tail</p>");
    (void)loop_settle();
    check(g.stream.active && g.stream.page.svg_measures != NULL && g.stream.page.svg_bytes > 0,
          "SVG measure: a parse-time getBBox makes its scenes on the page still arriving");
    loop_drop();
}

/* A frame's svg measures from the frame's layout, into the frame's
 * SVGRect; an element of a removed frame draws nothing and answers zeros. */
static void frames_svg_measure_cases(void)
{
    if (!s_frames_switch)
        return;
    frames_load_page("<p id=r>-</p><iframe id=a style='width:200px;height:120px;border:0' srcdoc=\""
                     "<svg width=150 height=100><rect id=fr x=10 y=15 width=40 height=20 /></svg>\"></iframe>",
                     "https://fixture.test/page", true);
    frames_scripts_settle();
    (void)frames_lay_all();
    check(frames_js("var D=document.getElementById('a').contentDocument,f=D.getElementById('fr'),b=f.getBBox();"
                    "window.held=f;document.getElementById('r').textContent=[b.x,b.y,b.width,b.height].join()+"
                    "(b instanceof D.defaultView.SVGRect&&!(b instanceof SVGRect)?' theirs':' ours')") &&
          os64_streq(probe_text_of("r"), "10,15,40,20 theirs"),
          "frames SVG measure: a frame's rect measures from its layout, into the frame's SVGRect");
    if (!os64_streq(probe_text_of("r"), "10,15,40,20 theirs"))
        fprintf(stderr, "frames SVG measure: '%s'\n", probe_text_of("r"));
    // In the task that removes the frame, and in a later one.
    check(frames_js("document.getElementById('a').remove();document.getElementById('r').textContent="
                    "(function(){try{var b=held.getBBox();return [b.x,b.y,b.width,b.height].join()}"
                    "catch(e){return e.name}})()") &&
              os64_streq(probe_text_of("r"), "0,0,0,0"),
          "frames SVG measure: the frame's element answers zeros in the task that removes the frame");
    frames_scripts_settle();
    (void)frames_js("document.getElementById('r').textContent=(function(){try{var b=held.getBBox();"
                    "return [b.x,b.y,b.width,b.height].join()}catch(e){return e.name}})()");
    check(os64_streq(probe_text_of("r"), "0,0,0,0"),
          "frames SVG measure: an element of a removed frame answers zeros, not an exception");
    frames_load_drop();
}
