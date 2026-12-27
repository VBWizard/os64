/* getBBox FROM THE LAYOUT (svg.h § THE MEASURE SCENES): the shapes of the
 * measuring capture (Chrome 159's answers, the kit's chrome_svgm.txt),
 * row by row, each answered from the scene the page's drawing is made
 * from. The last three rows are Chrome's in the kit's svgt_mutcases.html:
 * an ellipse of no width is placed at its centre less its radii, and a
 * percentage in defs resolves against the root while its use's instance
 * resolves it against the svg holding the use. This host opens no system
 * face (s_faces), so a text has no face, is omitted and answers zeros
 * here, and the root's box is its shapes' alone (the capture's root row
 * counts its text, five pixels lower). Text measured with real faces is
 * the SVG host's (test_yonder_svg_text_measure.inc). */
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
    "<ellipse id=ellipseZero cx=560 cy=60 rx=0 ry=10 />" \
    "<defs><rect id=defPct width='50%' height=10 /></defs>" \
    "<svg id=narrow x=400 y=300 width=60 height=20><use id=usePct href='#defPct' /></svg>" \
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
    "tpPath:200,380,300,0 text1:0,0,0,0 root:10,20,530,360 inHiddenSvg:0,0,0,0 " \
    "ellipseZero:560,50,0,20 defPct:0,0,300,10 usePct:0,0,30,10"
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
        /* getComputedTextLength through the same provider: no face, 0. */
        "if(document.getElementById('text1').getComputedTextLength()!==0)bad.push('length');"
        /* The per-character members through it too: no face, so the text
           has no characters, and an index into it is refused. */
        "var t1=document.getElementById('text1');"
        "if(t1.getNumberOfChars()!==0)bad.push('count '+t1.getNumberOfChars());"
        "['getStartPositionOfChar','getEndPositionOfChar','getExtentOfChar','getRotationOfChar'].forEach(function(m){"
        "try{t1[m](0);bad.push(m)}catch(e){if(e.name!=='IndexSizeError')bad.push(m+' '+e.name)}});"
        "try{t1.getSubStringLength(0,1);bad.push('sub')}catch(e){if(e.name!=='IndexSizeError')bad.push('sub '+e.name)}"
        "if(t1.getCharNumAtPosition(document.getElementById('root').createSVGPoint())!==-1)bad.push('at');"
        "document.getElementById('result').textContent=bad.length?'failed '+bad.join('; '):'passed '+n;"
        "}catch(e){document.getElementById('result').textContent='failed '+e.name+' '+e.message}</script>",true);
    for(unsigned i=0;i<20;i++)if(!script_turn())break;
    if(!probe_text_is("result","passed 40"))fprintf(stderr,"SVG measure: %s console %s\n",probe_text_of("result"),yonder_host_console);
    check(probe_text_is("result","passed 40"),"SVG getBBox: the capture's shapes, groups, use, viewports and the not rendered");
    check(g.page.svg_glyphs == NULL, "SVG measure: a text measured makes no glyph cache");
    probe_drop();
}

/* getBBox where the painter refuses (svg.c § measure_refuses; the kit's
 * chrome_svgm_refuse.txt is Chrome 159's, Firefox's the same). Each case is
 * a group holding the subject sN beside a plain rectangle bN. Paint and
 * overflow are never computed for a box, so those rows are Chrome's (a
 * var() inside a use's instance is the exception). A kind yonder does not draw
 * answers zeros and its group leaves it out; geometry yonder cannot resolve
 * refuses its element (with the groups under it, and the use whose instance
 * holds it) and its group leaves it out; a line's x1 in em reads as 0, as it
 * is drawn. The rows that differ from Chrome's are the booked gaps (DEBTS),
 * and the rectangle beside answers in every case. */
#define SVG_MEASURE_REFUSE \
    "<svg id=root width=800 height=600><defs>" \
    "<mask id=m><rect width=10 height=10 fill=white /></mask>" \
    "<filter id=f><feGaussianBlur stdDeviation=2 /></filter>" \
    "<marker id=mk markerWidth=4 markerHeight=4><rect width=4 height=4 /></marker>" \
    "<linearGradient id=lg><stop offset=0 stop-color=red /><stop offset=1 stop-color=blue /></linearGradient></defs>" \
    "<g id=g1><rect id=s1 x=10 y=10 width=20 height=20 style='fill-opacity:calc(0.5)' /><rect id=b1 x=40 y=10 width=10 height=10 /></g>" \
    "<g id=g2><rect id=s2 x=10 y=40 width=20 height=20 style='stroke-opacity:calc(0.5)' stroke=black /><rect id=b2 x=40 y=40 width=10 height=10 /></g>" \
    "<g id=g3><rect id=s3 x=10 y=70 width=20 height=20 style='opacity:calc(0.5)' /><rect id=b3 x=40 y=70 width=10 height=10 /></g>" \
    "<g id=g4><rect id=s4 x=10 y=100 width=20 height=20 stroke=black style='stroke-width:1em' /><rect id=b4 x=40 y=100 width=10 height=10 /></g>" \
    "<g id=g5><rect id=s5 x=10 y=130 width=20 height=20 stroke=black style='stroke-miterlimit:calc(4)' /><rect id=b5 x=40 y=130 width=10 height=10 /></g>" \
    "<g id=g6><path id=s6 d='M10 170 L60 170' stroke=black stroke-dasharray='4 2' pathLength=10 /><rect id=b6 x=70 y=160 width=10 height=10 /></g>" \
    "<g id=g7><rect id=s7 x=10 y=190 width=20 height=20 stroke=black style='stroke-dasharray:1em' /><rect id=b7 x=40 y=190 width=10 height=10 /></g>" \
    "<g id=g8><rect id=s8 x=10 y=220 width=20 height=20 stroke=black vector-effect=non-scaling-stroke /><rect id=b8 x=40 y=220 width=10 height=10 /></g>" \
    "<g id=g9><rect id=s9 x=10 y=250 width=20 height=20 fill='url(#lg)' color-interpolation=linearRGB /><rect id=b9 x=40 y=250 width=10 height=10 /></g>" \
    "<g id=g10><rect id=s10 x=10 y=280 width=20 height=20 mask='url(#m)' /><rect id=b10 x=40 y=280 width=10 height=10 /></g>" \
    "<g id=g11><rect id=s11 x=10 y=310 width=20 height=20 filter='url(#f)' /><rect id=b11 x=40 y=310 width=10 height=10 /></g>" \
    "<g id=g12><path id=s12 d='M10 350 L60 350' stroke=black marker-end='url(#mk)' /><rect id=b12 x=70 y=340 width=10 height=10 /></g>" \
    "<g id=g13><rect id=s13 x=10 y=370 width=20 height=20 stroke=black paint-order=stroke /><rect id=b13 x=40 y=370 width=10 height=10 /></g>" \
    "<g id=g14><rect id=s14 x=10 y=400 width=20 height=20 fill='url(#nope)' /><rect id=b14 x=40 y=400 width=10 height=10 /></g>" \
    "<g id=g15><svg id=s15 x=10 y=430 width=40 height=20 style='overflow:scroll'><rect id=i15 width=60 height=30 /></svg><rect id=b15 x=60 y=430 width=10 height=10 /></g>" \
    "<g id=g16><svg id=s16 x=10 y=460 width=40 height=20 style='overflow-x:hidden;overflow-y:visible'><rect id=i16 width=60 height=30 /></svg><rect id=b16 x=60 y=460 width=10 height=10 /></g>" \
    "<g id=g17><rect id=s17 x=10 y=490 width=20 height=20 style='fill-opacity:var(--nope, calc(0.25))' /><rect id=b17 x=40 y=490 width=10 height=10 /></g>" \
    "<g id=g20><text id=s20 x=200 y=30>Hi</text><rect id=b20 x=260 y=10 width=10 height=10 /></g>" \
    "<g id=g21><image id=s21 x=200 y=50 width=30 height=20 /><rect id=b21 x=260 y=50 width=10 height=10 /></g>" \
    "<g id=g22><foreignObject id=s22 x=200 y=80 width=40 height=20><div>x</div></foreignObject><rect id=b22 x=260 y=80 width=10 height=10 /></g>" \
    "<g id=g23><a id=s23 href='#x'><rect id=i23 x=200 y=110 width=20 height=20 /></a><rect id=b23 x=260 y=110 width=10 height=10 /></g>" \
    "<g id=g24><switch id=s24><rect id=i24 x=200 y=140 width=20 height=20 /></switch><rect id=b24 x=260 y=140 width=10 height=10 /></g>" \
    "<g id=g30><rect id=s30 x=1em y=10 width=20 height=20 /><rect id=b30 x=400 y=10 width=10 height=10 /></g>" \
    "<g id=g31><rect id=s31 x=350 y=40 height=20 style='width:calc(10px + 5px)' /><rect id=b31 x=400 y=40 width=10 height=10 /></g>" \
    "<g id=g32><line id=s32 x1=1em y1=70 x2=380 y2=80 stroke=black /><rect id=b32 x=400 y=70 width=10 height=10 /></g>" \
    "<g id=g33><rect id=s33 x=350 y=100 width=20 height=20 style='rotate:30deg' /><rect id=b33 x=400 y=100 width=10 height=10 /></g>" \
    "<g id=g34><rect id=s34 x=350 y=130 width=20 height=20 transform='rotate(' /><rect id=b34 x=400 y=130 width=10 height=10 /></g>" \
    "<g id=g35><rect id=s35 x=350 y=160 width=20 height=20 style='transform:translate(1em)' /><rect id=b35 x=400 y=160 width=10 height=10 /></g>" \
    "<g id=g36><use id=s36 href='other.svg#x' x=5 y=5 /><rect id=b36 x=400 y=190 width=10 height=10 /></g>" \
    "<g id=g37><svg id=s37 x=350 y=220 width=40 height=20 viewBox='0 0 zz'><rect id=i37 width=10 height=10 /></svg><rect id=b37 x=400 y=220 width=10 height=10 /></g>" \
    "<g id=g38><rect id=s38 x=350 y=250 width=20 height=20 style='transform-origin:0 0' /><rect id=b38 x=400 y=250 width=10 height=10 /></g>" \
    "<symbol id=sym40><path class=ic d='M0 0h10v10z' /></symbol>" \
    "<g id=g40><use id=s40 href='#sym40' x=200 y=200 /><rect id=b40 x=260 y=200 width=10 height=10 /></g>" \
    "<g id=g41><g id=s41 style='transform-origin:0 0'><g id=i41><rect id=r41 x=200 y=230 width=10 height=10 /></g></g>" \
    "<rect id=b41 x=260 y=230 width=10 height=10 /></g>" \
    "<g id=g42><rect id=s42 style='display:none' transform='rotate(' x=200 y=260 width=10 height=10 />" \
    "<rect id=b42 x=260 y=260 width=10 height=10 /></g>" \
    "<g id=g43><rect id=s43 x=300 y=280 width=20 height=20 transform='translate(50) rotate(' />" \
    "<rect id=b43 x=390 y=280 width=10 height=10 /></g>" \
    "<g id=g44><rect id=s44 x=300 y=310 width=20 height=20 rx=1em /><rect id=b44 x=390 y=310 width=10 height=10 /></g>" \
    "</svg>"
/* Per case: the subject, its group and what is inside it; R is a refusal.
 * The rectangle beside answers its own box in every case. */
static const struct {
    unsigned n;
    const char *rows, *what;
} svg_refuse_rows[] = {
    {1, "s:10,10,20,20 g:10,10,40,20", "fill-opacity: calc()"},
    {2, "s:10,40,20,20 g:10,40,40,20", "stroke-opacity: calc()"},
    {3, "s:10,70,20,20 g:10,70,40,20", "opacity: calc()"},
    {4, "s:10,100,20,20 g:10,100,40,20", "stroke-width in em"},
    {5, "s:10,130,20,20 g:10,130,40,20", "stroke-miterlimit: calc()"},
    {6, "s:10,170,50,0 g:10,160,70,10", "a dash with pathLength"},
    {7, "s:10,190,20,20 g:10,190,40,20", "a dash in em"},
    {8, "s:10,220,20,20 g:10,220,40,20", "vector-effect"},
    {9, "s:10,250,20,20 g:10,250,40,20", "a gradient fill in linearRGB"},
    {10, "s:10,280,20,20 g:10,280,40,20", "mask"},
    {11, "s:10,310,20,20 g:10,310,40,20", "filter"},
    {12, "s:10,350,50,0 g:10,340,70,10", "a marker"},
    {13, "s:10,370,20,20 g:10,370,40,20", "paint-order"},
    {14, "s:10,400,20,20 g:10,400,40,20", "a fill naming no paint server"},
    {17, "s:10,490,20,20 g:10,490,40,20", "a var() falling back to calc() in a paint"},
    {15, "s:0,0,60,30 i:0,0,60,30 g:10,430,60,30", "overflow: scroll, which clips no box"},
    {16, "s:0,0,60,30 g:10,460,60,30", "a one-axis overflow"},
    {20, "s:0,0,0,0 g:260,10,10,10", "text with no face answers zeros and its group leaves it out"},
    {21, "s:0,0,0,0 g:260,50,10,10", "image answers zeros and its group leaves it out"},
    {22, "s:0,0,0,0 g:260,80,10,10", "foreignObject answers zeros and its group leaves it out"},
    {23, "s:0,0,0,0 i:200,110,20,20 g:260,110,10,10", "a answers zeros, its rect its own box"},
    {24, "s:0,0,0,0 i:200,140,20,20 g:260,140,10,10", "switch answers zeros, its rect its own box"},
    {30, "s:R g:400,10,10,10", "x in em refuses the rect alone"},
    {31, "s:R g:400,40,10,10", "width: calc() refuses the rect alone"},
    {32, "s:0,70,380,10 g:0,70,410,10", "x1 in em reads as 0, as it is drawn"},
    {33, "s:R g:400,100,10,10", "rotate refuses the rect alone"},
    {34, "s:350,130,20,20 g:350,130,60,20", "an unreadable transform is measured as none"},
    {35, "s:R g:400,160,10,10", "a transform in em refuses the rect alone"},
    {36, "s:R g:400,190,10,10", "a use of another document refuses the use alone"},
    {37, "s:R i:0,0,10,10 g:400,220,10,10", "an unreadable viewBox refuses the svg alone, its rect answering its own"},
    {38, "s:R g:400,250,10,10", "transform-origin refuses the rect alone"},
    {40, "s:R g:260,200,10,10", "a var() inside a use's instance refuses the use"},
    {41, "s:R i:R r:200,230,10,10 g:260,230,10,10", "a group under a refused group refuses with it, a rect answers its own"},
    {42, "s:0,0,0,0 g:260,260,10,10", "display: none with an unreadable transform answers zeros"},
    {43, "s:300,280,20,20 g:300,280,100,20", "a transform unreadable after a readable part is measured as none"},
    {44, "s:R g:390,310,10,10", "rx in em refuses the rect, whose resolved place and size add nothing"},
};
static void svg_measure_refusal_cases(void)
{
    char rows[2048] = "";
    for (size_t k = 0; k < sizeof(svg_refuse_rows) / sizeof(svg_refuse_rows[0]); k++) {
        char one[128];
        snprintf(one, sizeof(one), "%s%u|%s", k ? ";" : "", svg_refuse_rows[k].n, svg_refuse_rows[k].rows);
        strncat(rows, one, sizeof(rows) - strlen(rows) - 1);
    }
    char page[16384];
    snprintf(page, sizeof(page),
        "<!doctype html><style>body{margin:0}svg{display:block}.ic{fill:var(--c)}</style><p id=result>pending</p>"
        SVG_MEASURE_REFUSE
        "<script>try{var out=[];"
        "function r2(v){return String(Math.round(v*100)/100)}"
        "function box(id){try{var b=document.getElementById(id).getBBox();return [b.x,b.y,b.width,b.height].map(r2).join()}"
        "catch(e){return e.name==='InvalidStateError'&&e.message==='SVG measure refused'?'R':e.name}}"
        "'%s'.split(';').forEach(function(c){var p=c.split('|'),n=p[0],bad=[];"
        "p[1].split(' ').forEach(function(w){var q=w.split(':'),got=box(q[0]+n);if(got!==q[1])bad.push(q[0]+' '+got)});"
        "var b=document.getElementById('b'+n),want=[b.getAttribute('x'),b.getAttribute('y'),'10,10'].join();"
        "if(box('b'+n)!==want)bad.push('b '+box('b'+n));"
        "out.push(n+(bad.length?'='+bad.join(','):'=ok'))});"
        "out.push('root='+box('root'));"
        "document.getElementById('result').textContent=' '+out.join(' ')+' ';"
        "}catch(e){document.getElementById('result').textContent='failed '+e.name+' '+e.message}</script>",
        rows);
    probe_page(page, true);
    for (unsigned i = 0; i < 20; i++)
        if (!script_turn())
            break;
    const char *got = probe_text_of("result");
    for (size_t k = 0; k < sizeof(svg_refuse_rows) / sizeof(svg_refuse_rows[0]); k++) {
        char want[32], name[160];
        snprintf(want, sizeof(want), " %u=ok ", svg_refuse_rows[k].n);
        snprintf(name, sizeof(name), "SVG getBBox where the painter refuses: %s, the rect beside answering",
                 svg_refuse_rows[k].what);
        if (!strstr(got, want))
            fprintf(stderr, "SVG measure refusal %u: %s\n", svg_refuse_rows[k].n, got);
        check(strstr(got, want) != NULL, name);
    }
    /* The root's box is what it draws: the refused and the undrawn left out,
     * the line from the x1 it reads (0). */
    check(strstr(got, " root=0,10,410,500 ") != NULL, "SVG getBBox where the painter refuses: the root measures");
    probe_drop();
}

/* A limit in the scene ends the whole measure: a polyline whose points are
 * past what the adapter reads refuses no element alone, and every read of
 * the root answers QuotaExceededError (svg.h § yonder_svg_bbox). */
static void svg_measure_limit_cases(void)
{
    probe_page("<!doctype html><p id=result>pending</p>"
        "<svg width=200 height=100><rect id=r x=1 y=2 width=3 height=4 /><polyline id=p points='0,0 5,5' /></svg>"
        "<script>function name(id){try{document.getElementById(id).getBBox();return 'ok'}catch(e){return e.name}}"
        "document.getElementById('p').setAttribute('points','1,1 '.repeat(270000));"
        "document.getElementById('result').textContent=name('r')+' '+name('p');</script>", true);
    for (unsigned i = 0; i < 20; i++)
        if (!script_turn())
            break;
    if (!probe_text_is("result", "QuotaExceededError QuotaExceededError"))
        fprintf(stderr, "SVG measure limit: %s\n", probe_text_of("result"));
    check(probe_text_is("result", "QuotaExceededError QuotaExceededError"),
          "SVG getBBox: a limit in the scene refuses every read of the root as QuotaExceededError");
    probe_drop();
}

/* getCTM and getScreenCTM FROM THE LAYOUT (svg.h, yonder_svg_ctm): the
 * kit's svgt_slice3.html, Chrome 159's answers in chrome_slice3.txt (the
 * ctm. and sctm. rows), and from cptr on svgt_ctm4.html's (chrome_ctm4.txt),
 * each row "id:getCTM/getScreenCTM" rounded to four places as the capture
 * is. Two rows are yonder's refusals where Chrome answers, booked with
 * getBBox's (DEBTS, "getBBox refuses an element whose geometry yonder
 * cannot resolve"): css2's transform-origin, and vbbad's root viewBox of
 * negative width, which refuses every element of its root. A viewBox of
 * zero width draws nothing, and its matrices and boxes are measured as
 * under no viewBox, as Chrome measures them (zr, zn, znr, bbox.zero).
 * CSS zoom is a property yonder does not know (sctm.zoom is not asked). */
#define SVG_CTM_PAGE \
    "<!doctype html><style>body{margin:0;height:3000px}#root{position:absolute;left:30px;top:50px}" \
    "#boxed{position:absolute;left:500px;top:60px;border:5px solid #888;padding:7px}#hidsvg{display:none}</style>" \
    "<p id=result>pending</p>" \
    "<svg id=root width=400 height=300 viewBox='0 0 200 150'>" \
    "<rect id=r0 x=10 y=10 width=20 height=20 />" \
    "<g id=g1 transform='translate(10 20) rotate(30)'><rect id=r1 transform='scale(2)' width=5 height=5 /></g>" \
    "<svg id=n1 x=50 y=10 width=100 height=50 viewBox='0 0 10 10'><rect id=r2 x=1 y=1 width=2 height=2 /></svg>" \
    "<svg id=n2 x=50 y=70 width=100 height=50 viewBox='0 0 10 10' preserveAspectRatio=none>" \
    "<rect id=r3 x=1 y=1 width=2 height=2 /></svg>" \
    "<svg id=n3 x=150 y=0 width=40 height=40><rect id=r4 x=2 y=3 width=4 height=4 /></svg>" \
    "<rect id=css1 x=0 y=100 width=10 height=10 style='transform:translate(5px,6px)' />" \
    "<rect id=css2 x=20 y=100 width=10 height=10 style='transform:rotate(90deg);transform-origin:center;transform-box:fill-box' />" \
    "<rect id=dn x=0 y=0 width=5 height=5 style='display:none' transform='translate(3 4)' />" \
    "<g style='display:none'><rect id=dnin width=5 height=5 transform='translate(3 4)' /></g>" \
    "<defs><rect id=def1 width=5 height=5 transform='translate(7 8)' /></defs>" \
    "<symbol id=sym><rect id=symr width=5 height=5 transform='translate(1 1)' /></symbol>" \
    "<use id=use1 href='#sym' x=100 y=100 />" \
    "<clipPath id=cp><rect id=cpr width=5 height=5 transform='translate(2 2)' /></clipPath>" \
    "<text id=t1 x=60 y=140 transform='translate(1 2)'>Ab<tspan id=ts1>cd</tspan></text>" \
    "<a id=a1 href='#' transform='translate(4 4)'><rect id=ar width=3 height=3 /></a>" \
    "<path id=pl d='M0 0 L30 40' fill=none stroke=black />" \
    "<path id=ptr d='M0 0 L30 40' transform='scale(3)' fill=none />" \
    "<clipPath id=cpt transform='translate(5 6)'><rect id=cptr transform='translate(1 1)' width=10 height=10 /></clipPath>" \
    "<mask id=mk transform='translate(5 6)'><rect id=mkr width=10 height=10 /></mask>" \
    "<svg id=ns x=10 y=20 transform='translate(3 4)'><rect id=nsr width=10 height=10 /></svg>" \
    "<g transform='translate(7 8)'><svg id=ns2 x=1 y=2 transform='scale(2)' viewBox='0 0 10 10' width=20 height=20>" \
    "<rect id=ns2r width=1 height=1 /></svg></g>" \
    "<defs><rect id=dbad transform='translate(1 1) bogus(3)' width=1 height=1 /></defs>" \
    "</svg>" \
    "<svg id=zero width=100 height=100 viewBox='0 0 0 50' style='position:absolute;left:300px;top:400px'>" \
    "<g id=zg><rect id=zr transform='translate(2 3)' x=1 y=1 width='10%' height=4 /></g></svg>" \
    "<svg id=zero2 width=100 height=100 style='position:absolute;left:300px;top:600px'><g id=zg2>" \
    "<svg id=zn x=7 y=9 transform='translate(1 1)' viewBox='0 0 0 10' width=50 height=50>" \
    "<rect id=znr transform='translate(2 3)' x=1 y=1 width='10%' height=4 /></svg>" \
    "<rect x=80 y=80 width=5 height=5 /></g></svg>" \
    "<svg id=boxed width=100 height=100><rect id=bx width=5 height=5 /></svg>" \
    "<svg id=hidsvg width=100 height=100><rect id=inhid width=5 height=5 transform='translate(1 1)' /></svg>" \
    "<div style='position:absolute;left:700px;top:300px;width:100px;height:100px;transform:rotate(90deg);transform-origin:0 0'>" \
    "<svg id=txsvg width=50 height=50 style='display:block'><rect id=txr width=5 height=5 /></svg></div>" \
    "<div id=scroller style='position:absolute;left:700px;top:500px;width:100px;height:60px;overflow:scroll'>" \
    "<div style='height:200px;padding-top:40px'><svg id=scsvg width=50 height=50 style='display:block'>" \
    "<rect id=scr width=5 height=5 /></svg></div></div>" \
    "<svg id=fxsvg width=50 height=50 style='position:fixed;left:900px;top:20px'><rect id=fxr width=5 height=5 /></svg>"
#define SVG_CTM_ROWS \
    "root:2,0,0,2,0,0/2,0,0,2,30,50 r0:2,0,0,2,0,0/2,0,0,2,30,50 g1:1.7321,1,-1,1.7321,20,40/1.7321,1,-1,1.7321,50,90 " \
    "r1:3.4641,2,-2,3.4641,20,40/3.4641,2,-2,3.4641,50,90 n1:10,0,0,10,150,20/10,0,0,10,180,70 " \
    "r2:5,0,0,5,75,10/10,0,0,10,180,70 n2:20,0,0,10,100,140/20,0,0,10,130,190 r3:10,0,0,5,50,70/20,0,0,10,130,190 " \
    "n3:2,0,0,2,300,0/2,0,0,2,330,50 r4:1,0,0,1,150,0/2,0,0,2,330,50 css1:2,0,0,2,10,12/2,0,0,2,40,62 " \
    "css2:InvalidStateError/InvalidStateError dn:2,0,0,2,0,0/2,0,0,2,30,50 dnin:2,0,0,2,6,8/2,0,0,2,36,58 " \
    "def1:2,0,0,2,14,16/2,0,0,2,44,66 symr:1,0,0,1,1,1/2,0,0,2,32,52 use1:2,0,0,2,0,0/2,0,0,2,30,50 " \
    "cpr:2,0,0,2,4,4/2,0,0,2,34,54 t1:2,0,0,2,2,4/2,0,0,2,32,54 ts1:2,0,0,2,2,4/2,0,0,2,32,54 " \
    "a1:2,0,0,2,8,8/2,0,0,2,38,58 ar:2,0,0,2,8,8/2,0,0,2,38,58 bx:1,0,0,1,0,0/1,0,0,1,512,72 " \
    "boxed:1,0,0,1,0,0/1,0,0,1,512,72 inhid:1,0,0,1,0,0/1,0,0,1,0,0 hidsvg:1,0,0,1,0,0/1,0,0,1,0,0 " \
    "pl:2,0,0,2,0,0/2,0,0,2,30,50 ptr:6,0,0,6,0,0/6,0,0,6,30,50 " \
    "cptr:2,0,0,2,12,14/2,0,0,2,42,64 mkr:2,0,0,2,0,0/2,0,0,2,30,50 ns:2,0,0,2,26,48/2,0,0,2,56,98 " \
    "nsr:1,0,0,1,13,24/2,0,0,2,56,98 ns2:8,0,0,8,18,24/8,0,0,8,48,74 ns2r:4,0,0,4,2,4/8,0,0,8,48,74 " \
    "dbad:2,0,0,2,0,0/2,0,0,2,30,50 zr:1,0,0,1,2,3/1,0,0,1,302,403 zn:1,0,0,1,8,10/1,0,0,1,308,610 znr:1,0,0,1,10,13/1,0,0,1,310,613"
static void svg_ctm_cases(void)
{
    probe_page(SVG_CTM_PAGE
        "<script>try{var NS='http://www.w3.org/2000/svg',bad=[],n=0,root=document.getElementById('root');"
        "function el(id){return document.getElementById(id)}"
        "function r4(v){return String(Math.round(v*10000)/10000)}"
        "function mx(m){return [m.a,m.b,m.c,m.d,m.e,m.f].map(r4).join()}"
        "function ask(f){try{return mx(f())}catch(e){return e.name}}"
        "function want(k,got,w){n++;if(got!==w)bad.push(k+' '+got)}"
        "'" SVG_CTM_ROWS "'.split(' ').forEach(function(row){var p=row.split(':'),w=p[1].split('/'),e=el(p[0]);"
        "want('ctm.'+p[0],ask(()=>e.getCTM()),w[0]);want('sctm.'+p[0],ask(()=>e.getScreenCTM()),w[1]);});"
        "var g=el('g1').getCTM();want('prec.ctm',String(g.a)+' '+String(g.b),'1.7320508075688774 0.9999999999999999');"
        "want('prec.sctm',String(el('r2').getScreenCTM().e),'180');"
        "want('ctm.tag',String(el('r0').getCTM()),'[object SVGMatrix]');"
        "want('ctm.fresh',String(el('r0').getCTM()===el('r0').getCTM()),'false');"
        "var c=el('r1').getCTM();c.a=99;want('ctm.write',mx(el('r1').getCTM()),'3.4641,2,-2,3.4641,20,40');"
        "var d=document.createElementNS(NS,'rect');d.setAttribute('transform','translate(1 2)');"
        "want('ctm.detached',mx(d.getCTM())+' '+mx(d.getScreenCTM()),'1,0,0,1,0,0 1,0,0,1,0,0');"
        "var ds=document.createElementNS(NS,'svg'),dr=document.createElementNS(NS,'rect');ds.appendChild(dr);"
        "want('ctm.detsvg',mx(dr.getCTM())+' '+mx(dr.getScreenCTM()),'1,0,0,1,0,0 1,0,0,1,0,0');"
        "el('r0').setAttribute('transform','translate(1 1)');want('ctm.live',mx(el('r0').getCTM()),'2,0,0,2,2,2');"
        "el('r0').setAttribute('transform','translate(1 1) bogus(3)');want('ctm.badtr',mx(el('r0').getCTM()),'2,0,0,2,0,0');"
        "el('r0').removeAttribute('transform');"
        "window.scrollTo(0,100);want('sctm.scroll',mx(el('r0').getScreenCTM())+' scrollY '+window.scrollY,'2,0,0,2,30,-50 scrollY 100');"
        "window.scrollTo(0,0);"
        "want('sctm.htmltx',mx(el('txr').getScreenCTM())+' ctm '+mx(el('txr').getCTM()),'0,1,-1,0,700,300 ctm 1,0,0,1,0,0');"
        "var a=mx(el('scr').getScreenCTM());el('scroller').scrollTop=30;"
        "want('sctm.scroller',a+' then '+mx(el('scr').getScreenCTM()),'1,0,0,1,700,540 then 1,0,0,1,700,510');"
        "el('scroller').scrollTop=0;"
        "a=mx(el('fxr').getScreenCTM());window.scrollTo(0,100);"
        "want('sctm.fixed',a+' then '+mx(el('fxr').getScreenCTM()),'1,0,0,1,900,20 then 1,0,0,1,900,20');"
        "window.scrollTo(0,0);"
        "root.setAttribute('viewBox','0 0 -5 10');"
        "want('ctm.vbbad',ask(()=>el('r0').getCTM())+' '+ask(()=>el('r0').getScreenCTM()),'InvalidStateError InvalidStateError');"
        "root.setAttribute('viewBox','0 0 200 150');"
        "function bb(id){var b=el(id).getBBox();return [b.x,b.y,b.width,b.height].map(r4).join()}"
        "want('bbox.zero',['zr','zg','znr','zn','zg2'].map(bb).join(' '),'1,1,10,4 3,4,10,4 1,1,5,4 3,4,5,4 11,14,74,71');"
        "try{SVGGraphicsElement.prototype.getCTM.call(document.body);bad.push('brand')}catch(e){if(e.name!=='TypeError')bad.push('brand '+e.name)}"
        "document.getElementById('result').textContent=bad.length?'failed '+bad.join('; '):'passed '+n;"
        "}catch(e){document.getElementById('result').textContent='failed '+e.name+' '+e.message}</script>", true);
    for (unsigned i = 0; i < 20; i++)
        if (!script_turn())
            break;
    // 38 elements asked both ways, then the 15 rows after them.
    if (!probe_text_is("result", "passed 91"))
        fprintf(stderr, "SVG CTM: %s console %s\n", probe_text_of("result"), yonder_host_console);
    check(probe_text_is("result", "passed 91"),
          "SVG getCTM and getScreenCTM: Chrome's answers for the capture's elements, scrolls and states");
    probe_drop();
}

/* getCTM and getScreenCTM of every way an element is out of the drawn
 * scene (SVG_TEXT.md § 11, the table): the kit's svg_text/svgt_out.html,
 * svgt_out2.html and svgt_out3.html in one root, each row Chrome 159's
 * answer (chrome_out.txt, chrome_out2.txt, chrome_out3.txt), or
 * InvalidStateError where yonder refuses (DEBTS.md § SVG, the refusals). */
#define SVG_OUT_PAGE \
    "<!doctype html><style>body{margin:0}</style><p id=result>pending</p>" \
    "<svg id=root width=200 height=200 viewBox='0 0 100 100' style='position:absolute;left:10px;top:20px'>" \
    " <defs><g id=dg transform='translate(5 6)'><rect id=defs1 transform='translate(1 2)' width=4 height=4 /></g>" \
    "<rect id=uorig transform='translate(1 2)' width=4 height=4 /><g id=dgp transform='translate(5 6)'>" \
    "<rect id=dtp1 style='translate:3px 4px' transform='translate(1 2)' width=4 height=4 />" \
    "<rect id=dtp2 style='rotate:90deg' transform='translate(1 2)' width=4 height=4 />" \
    "<rect id=dtp3 style='scale:2' transform='translate(1 2)' width=4 height=4 />" \
    "<rect id=dtp4 style='transform-origin:10px 10px' transform='rotate(90)' width=4 height=4 /></g></defs>" \
    "<symbol id=sy><rect id=sym1 transform='translate(1 2)' width=4 height=4 /></symbol>" \
    "<symbol id=sy2 viewBox='0 0 10 10' width=20 height=20>" \
    "<rect id=sym2 transform='translate(1 2)' width=4 height=4 /></symbol><use href='#sy2' x=30 y=0 />" \
    "<use href='#uorig' x=40 y=3 transform='translate(3 3)' /><clipPath id=cp transform='translate(5 6)'>" \
    "<rect id=cp1 transform='translate(1 2)' width=4 height=4 /></clipPath><mask id=mk transform='translate(5 6)'>" \
    "<rect id=mk1 transform='translate(1 2)' width=4 height=4 /></mask><marker id=mr transform='translate(5 6)'>" \
    "<rect id=mr1 transform='translate(1 2)' width=4 height=4 /></marker>" \
    "<pattern id=pt transform='translate(5 6)' width=10 height=10>" \
    "<rect id=pt1 transform='translate(1 2)' width=4 height=4 /></pattern><switch transform='translate(5 6)'>" \
    "<rect id=sw1 requiredExtensions='http://example.invalid/x' transform='translate(1 2)' width=4 height=4 />" \
    "<rect id=sw2 transform='translate(1 2)' width=4 height=4 />" \
    "<rect id=sw3 transform='translate(1 2)' width=4 height=4 /></switch>" \
    "<foreignObject x=10 y=10 width=50 height=50 transform='translate(5 6)'>" \
    "<svg xmlns='http://www.w3.org/2000/svg' id=fosvg width=20 height=20>" \
    "<rect id=fo1 transform='translate(1 2)' width=4 height=4 /></svg></foreignObject>" \
    "<g transform='translate(5 6)'><rect id=dnl style='display:none' transform='translate(1 2)' width=4 height=4 />" \
    "</g><g style='display:none' transform='translate(5 6)'>" \
    "<rect id=dni style='display:inherit' transform='translate(1 2)' width=4 height=4 /></g>" \
    "<g transform='translate(5 6)'><g style='display:none'>" \
    "<rect id=dninh2 style='display:inherit' transform='translate(1 2)' width=4 height=4 /></g></g>" \
    "<g id=dng style='display:none' transform='translate(5 6)'>" \
    "<rect id=dna transform='translate(1 2)' width=4 height=4 /></g>" \
    "<svg id=dns style='display:none' x=10 y=10 width=20 height=20>" \
    "<rect id=dnsr transform='translate(1 2)' width=4 height=4 /></svg><g style='display:none'>" \
    "<svg id=dnsi style='display:inherit' x=10 y=10 width=20 height=20>" \
    "<rect id=dnsir transform='translate(1 2)' width=4 height=4 /></svg></g>" \
    "<svg id=zw x=10 y=20 width=0 height=50 transform='translate(3 4)'>" \
    "<rect id=zwr transform='translate(1 2)' width=4 height=4 /></svg>" \
    "<svg id=zh x=10 y=20 width=50 height=0 transform='translate(3 4)'>" \
    "<rect id=zhr transform='translate(1 2)' width=4 height=4 /></svg>" \
    "<svg id=mvb x=10 y=20 width=50 height=50 viewBox='0 0 a b'>" \
    "<rect id=mvbr transform='translate(1 2)' width=4 height=4 /></svg><g style='display:none'>" \
    "<svg id=mvbh x=10 y=20 width=50 height=50 viewBox='0 0 a b'>" \
    "<rect id=mvbhr transform='translate(1 2)' width=4 height=4 /></svg></g>" \
    "<svg id=mvbn style='display:none' x=10 y=20 width=50 height=50 viewBox='0 0 a b'>" \
    "<rect id=mvbnr transform='translate(1 2)' width=4 height=4 /></svg>" \
    "<svg id=zvb x=10 y=20 width=50 height=50 viewBox='0 0 0 10'>" \
    "<rect id=zvbr transform='translate(1 2)' width=4 height=4 /></svg><g style='display:none'>" \
    "<svg id=zvbh x=10 y=20 width=50 height=50 viewBox='0 0 0 10'>" \
    "<rect id=zvbhr transform='translate(1 2)' width=4 height=4 /></svg></g><g transform='translate(5 6)'>" \
    "<rect id=tp1 style='translate:3px 4px' transform='translate(1 2)' width=4 height=4 />" \
    "<rect id=tp2 style='rotate:90deg' transform='translate(1 2)' width=4 height=4 />" \
    "<rect id=tp3 style='scale:2' transform='translate(1 2)' width=4 height=4 />" \
    "<rect id=tp4 style='transform-origin:10px 10px' transform='rotate(90)' width=4 height=4 /></g><defs>" \
    "<rect id=ref width=4 height=4 /></defs><g transform='translate(5 6)'>" \
    "<rect id='Arect' style='display:none' transform='translate(1 2)' width='4' height='4'/></g>" \
    "<g transform='translate(5 6)'><circle id='Acircle' style='display:none' transform='translate(1 2)' r='2'/></g>" \
    "<g transform='translate(5 6)'><path id='Apath' style='display:none' transform='translate(1 2)' d='M0 0h4v4z'/>" \
    "</g><g transform='translate(5 6)'><text id='Atext' style='display:none' transform='translate(1 2)'>t</text>" \
    "</g><g transform='translate(5 6)'>" \
    "<image id='Aimage' style='display:none' transform='translate(1 2)' width='4' height='4'/></g>" \
    "<g transform='translate(5 6)'><use id='Ause' style='display:none' href='#ref' transform='translate(1 2)'/></g>" \
    "<g transform='translate(5 6)'><g id='Ag' style='display:none' transform='translate(1 2)'>" \
    "<rect id='Agc' transform='translate(1 2)' width='4' height='4'/></g></g><g transform='translate(5 6)'>" \
    "<svg id='Asvg' style='display:none' x='7' y='8' width='20' height='20' transform='translate(1 2)'>" \
    "<rect id='Asvgc' transform='translate(1 2)' width='4' height='4'/></svg></g><g transform='translate(5 6)'>" \
    "<a id='Aa' style='display:none' transform='translate(1 2)'>" \
    "<rect id='Aac' transform='translate(1 2)' width='4' height='4'/></a></g>" \
    "<g style='display:none' transform='translate(5 6)'>" \
    "<rect id='Brect' style='display:inherit' transform='translate(1 2)' width='4' height='4'/></g>" \
    "<g style='display:none' transform='translate(5 6)'>" \
    "<circle id='Bcircle' style='display:inherit' transform='translate(1 2)' r='2'/></g>" \
    "<g style='display:none' transform='translate(5 6)'>" \
    "<path id='Bpath' style='display:inherit' transform='translate(1 2)' d='M0 0h4v4z'/></g>" \
    "<g style='display:none' transform='translate(5 6)'>" \
    "<text id='Btext' style='display:inherit' transform='translate(1 2)'>t</text></g>" \
    "<g style='display:none' transform='translate(5 6)'>" \
    "<image id='Bimage' style='display:inherit' transform='translate(1 2)' width='4' height='4'/></g>" \
    "<g style='display:none' transform='translate(5 6)'>" \
    "<use id='Buse' style='display:inherit' href='#ref' transform='translate(1 2)'/></g>" \
    "<g style='display:none' transform='translate(5 6)'>" \
    "<g id='Bg' style='display:inherit' transform='translate(1 2)'>" \
    "<rect id='Bgc' transform='translate(1 2)' width='4' height='4'/></g></g>" \
    "<g style='display:none' transform='translate(5 6)'>" \
    "<svg id='Bsvg' style='display:inherit' x='7' y='8' width='20' height='20' transform='translate(1 2)'>" \
    "<rect id='Bsvgc' transform='translate(1 2)' width='4' height='4'/></svg></g>" \
    "<g style='display:none' transform='translate(5 6)'>" \
    "<a id='Ba' style='display:inherit' transform='translate(1 2)'>" \
    "<rect id='Bac' transform='translate(1 2)' width='4' height='4'/></a></g>" \
    "<g style='display:none' transform='translate(5 6)'>" \
    "<rect id='Crect' transform='translate(1 2)' width='4' height='4'/></g>" \
    "<g style='display:none' transform='translate(5 6)'><circle id='Ccircle' transform='translate(1 2)' r='2'/></g>" \
    "<g style='display:none' transform='translate(5 6)'><path id='Cpath' transform='translate(1 2)' d='M0 0h4v4z'/>" \
    "</g><g style='display:none' transform='translate(5 6)'><text id='Ctext' transform='translate(1 2)'>t</text>" \
    "</g><g style='display:none' transform='translate(5 6)'>" \
    "<image id='Cimage' transform='translate(1 2)' width='4' height='4'/></g>" \
    "<g style='display:none' transform='translate(5 6)'><use id='Cuse' href='#ref' transform='translate(1 2)'/></g>" \
    "<g style='display:none' transform='translate(5 6)'><g id='Cg' transform='translate(1 2)'>" \
    "<rect id='Cgc' transform='translate(1 2)' width='4' height='4'/></g></g>" \
    "<g style='display:none' transform='translate(5 6)'>" \
    "<svg id='Csvg' x='7' y='8' width='20' height='20' transform='translate(1 2)'>" \
    "<rect id='Csvgc' transform='translate(1 2)' width='4' height='4'/></svg></g>" \
    "<g style='display:none' transform='translate(5 6)'><a id='Ca' transform='translate(1 2)'>" \
    "<rect id='Cac' transform='translate(1 2)' width='4' height='4'/></a></g><g transform='translate(5 6)'>" \
    "<rect id='Drect' style='visibility:hidden' transform='translate(1 2)' width='4' height='4'/></g>" \
    "<g transform='translate(5 6)'>" \
    "<circle id='Dcircle' style='visibility:hidden' transform='translate(1 2)' r='2'/></g>" \
    "<g transform='translate(5 6)'>" \
    "<path id='Dpath' style='visibility:hidden' transform='translate(1 2)' d='M0 0h4v4z'/></g>" \
    "<g transform='translate(5 6)'><text id='Dtext' style='visibility:hidden' transform='translate(1 2)'>t</text>" \
    "</g><g transform='translate(5 6)'>" \
    "<image id='Dimage' style='visibility:hidden' transform='translate(1 2)' width='4' height='4'/></g>" \
    "<g transform='translate(5 6)'>" \
    "<use id='Duse' style='visibility:hidden' href='#ref' transform='translate(1 2)'/></g>" \
    "<g transform='translate(5 6)'><g id='Dg' style='visibility:hidden' transform='translate(1 2)'>" \
    "<rect id='Dgc' transform='translate(1 2)' width='4' height='4'/></g></g><g transform='translate(5 6)'>" \
    "<svg id='Dsvg' style='visibility:hidden' x='7' y='8' width='20' height='20' transform='translate(1 2)'>" \
    "<rect id='Dsvgc' transform='translate(1 2)' width='4' height='4'/></svg></g><g transform='translate(5 6)'>" \
    "<a id='Da' style='visibility:hidden' transform='translate(1 2)'>" \
    "<rect id='Dac' transform='translate(1 2)' width='4' height='4'/></a></g><defs><g transform='translate(5 6)'>" \
    "<rect id='Erect' transform='translate(1 2)' width='4' height='4'/></g></defs><defs>" \
    "<g transform='translate(5 6)'><circle id='Ecircle' transform='translate(1 2)' r='2'/></g></defs><defs>" \
    "<g transform='translate(5 6)'><path id='Epath' transform='translate(1 2)' d='M0 0h4v4z'/></g></defs><defs>" \
    "<g transform='translate(5 6)'><text id='Etext' transform='translate(1 2)'>t</text></g></defs><defs>" \
    "<g transform='translate(5 6)'><image id='Eimage' transform='translate(1 2)' width='4' height='4'/></g></defs>" \
    "<defs><g transform='translate(5 6)'><use id='Euse' href='#ref' transform='translate(1 2)'/></g></defs><defs>" \
    "<g transform='translate(5 6)'><g id='Eg' transform='translate(1 2)'>" \
    "<rect id='Egc' transform='translate(1 2)' width='4' height='4'/></g></g></defs><defs>" \
    "<g transform='translate(5 6)'><svg id='Esvg' x='7' y='8' width='20' height='20' transform='translate(1 2)'>" \
    "<rect id='Esvgc' transform='translate(1 2)' width='4' height='4'/></svg></g></defs><defs>" \
    "<g transform='translate(5 6)'><a id='Ea' transform='translate(1 2)'>" \
    "<rect id='Eac' transform='translate(1 2)' width='4' height='4'/></a></g></defs>" \
    "<svg id=zwv x=10 y=20 width=0 height=50 viewBox='0 0 10 10' transform='translate(3 4)'>" \
    "<rect id=zwvr transform='translate(1 2)' width=4 height=4 /></svg>" \
    "<svg id=dnsv style='display:none' x=10 y=10 width=20 height=20 viewBox='0 0 10 10' transform='translate(3 4)'>" \
    "<rect id=dnsvr transform='translate(1 2)' width=4 height=4 /></svg><g style='display:none'>" \
    "<svg id=hsv x=10 y=10 width=20 height=20 viewBox='0 0 10 10' transform='translate(3 4)'>" \
    "<rect id=hsvr transform='translate(1 2)' width=4 height=4 /></svg></g>" \
    "<clipPath id=cpn style='display:none' transform='translate(5 6)'>" \
    "<rect id=cpnr transform='translate(1 2)' width=4 height=4 /></clipPath><mask id=mkn style='display:none'>" \
    "<rect id=mknr transform='translate(1 2)' width=4 height=4 /></mask><symbol id=syn style='display:none'>" \
    "<rect id=synr transform='translate(1 2)' width=4 height=4 /></symbol><marker id=mrn style='display:none'>" \
    "<rect id=mrnr transform='translate(1 2)' width=4 height=4 /></marker><pattern id=ptn style='display:none'>" \
    "<rect id=ptnr transform='translate(1 2)' width=4 height=4 /></pattern><defs id=dfn style='display:none'>" \
    "<g transform='translate(5 6)'><rect id=dfnr transform='translate(1 2)' width=4 height=4 /></g></defs>" \
    "<g transform='translate(5 6)'><a style='display:none' transform='translate(1 2)'>" \
    "<g id=ag transform='translate(1 2)'><rect id=agr transform='translate(1 2)' width=4 height=4 /></g></a></g>" \
    "<g transform='translate(5 6)'><svg style='display:none' x=7 y=8 width=20 height=20>" \
    "<g id=sg transform='translate(1 2)'><rect id=sgr transform='translate(1 2)' width=4 height=4 /></g></svg></g>" \
    "<g transform='translate(5 6)'><g style='display:none' transform='translate(1 2)'>" \
    "<g id=gg style='display:none' transform='translate(1 2)'>" \
    "<rect id=ggr transform='translate(1 2)' width=4 height=4 /></g></g></g><g transform='translate(5 6)'>" \
    "<text id=tn style='display:none' transform='translate(1 2)'>t<tspan id=tsn>u</tspan></text></g>" \
    "<g transform='translate(5 6)'><g style='display:none'><text id=tg transform='translate(1 2)'>t<tspan id=tsg>" \
    "u</tspan></text></g></g><g transform='translate(5 6)'><switch style='display:none' transform='translate(1 2)'>" \
    "<rect id=swn transform='translate(1 2)' width=4 height=4 /></switch></g><g id=swg transform='translate(5 6)'>" \
    "<switch id=swt transform='translate(1 2)'><g id=swc transform='translate(1 2)'>" \
    "<rect id=swcr transform='translate(1 2)' width=4 height=4 /></g></switch></g><g transform='translate(5 6)'>" \
    "<foreignObject id=fon transform='translate(1 2)' x=3 y=4 width=10 height=10></foreignObject></g>" \
    "<use id=un style='display:none' href='#root' x=3 y=4 transform='translate(1 2)' />" \
    "<g transform='translate(5 6)'>" \
    "<rect id=vh style='visibility:hidden' transform='translate(1 2)' width=4 height=4 /></g>" \
    "<g transform='translate(5 6)'><rect id=op0 style='opacity:0' transform='translate(1 2)' width=4 height=4 />" \
    "</g></svg>"
#define SVG_OUT_ROWS \
    "defs1:2,0,0,2,12,16/2,0,0,2,22,36 dtp1:InvalidStateError/InvalidStateError " \
    "dtp2:InvalidStateError/InvalidStateError dtp3:InvalidStateError/InvalidStateError " \
    "dtp4:InvalidStateError/InvalidStateError uorig:2,0,0,2,2,4/2,0,0,2,12,24 sym1:1,0,0,1,1,2/2,0,0,2,12,24 " \
    "sym2:1,0,0,1,1,2/2,0,0,2,12,24 cp1:2,0,0,2,12,16/2,0,0,2,22,36 mk1:2,0,0,2,2,4/2,0,0,2,12,24 " \
    "mr1:2,0,0,2,2,4/2,0,0,2,12,24 pt1:2,0,0,2,2,4/2,0,0,2,12,24 sw1:InvalidStateError/InvalidStateError " \
    "sw2:InvalidStateError/InvalidStateError sw3:InvalidStateError/InvalidStateError " \
    "fosvg:InvalidStateError/InvalidStateError fo1:InvalidStateError/InvalidStateError " \
    "dnl:2,0,0,2,10,12/2,0,0,2,20,32 dni:2,0,0,2,10,12/2,0,0,2,20,32 dninh2:2,0,0,2,10,12/2,0,0,2,20,32 " \
    "dng:2,0,0,2,10,12/2,0,0,2,20,32 dna:2,0,0,2,12,16/2,0,0,2,22,36 dns:2,0,0,2,20,20/2,0,0,2,30,40 " \
    "dnsr:1,0,0,1,10,10/2,0,0,2,30,40 dnsi:2,0,0,2,20,20/2,0,0,2,30,40 dnsir:1,0,0,1,10,10/2,0,0,2,30,40 " \
    "zw:2,0,0,2,26,48/2,0,0,2,36,68 zwr:1,0,0,1,14,26/2,0,0,2,38,72 zh:2,0,0,2,26,48/2,0,0,2,36,68 " \
    "zhr:1,0,0,1,14,26/2,0,0,2,38,72 mvb:InvalidStateError/InvalidStateError " \
    "mvbr:InvalidStateError/InvalidStateError mvbh:InvalidStateError/InvalidStateError " \
    "mvbhr:InvalidStateError/InvalidStateError mvbn:2,0,0,2,20,40/2,0,0,2,30,60 mvbnr:1,0,0,1,10,20/2,0,0,2,30,60 " \
    "zvb:2,0,0,2,20,40/2,0,0,2,30,60 zvbr:1,0,0,1,11,22/2,0,0,2,32,64 zvbh:2,0,0,2,20,40/2,0,0,2,30,60 " \
    "zvbhr:1,0,0,1,11,22/2,0,0,2,32,64 tp1:InvalidStateError/InvalidStateError " \
    "tp2:InvalidStateError/InvalidStateError tp3:InvalidStateError/InvalidStateError " \
    "tp4:InvalidStateError/InvalidStateError Arect:2,0,0,2,10,12/2,0,0,2,20,32 Acircle:2,0,0,2,10,12/2,0,0,2,20,32 " \
    "Apath:2,0,0,2,10,12/2,0,0,2,20,32 Atext:2,0,0,2,10,12/2,0,0,2,20,32 Aimage:2,0,0,2,10,12/2,0,0,2,20,32 " \
    "Ause:2,0,0,2,10,12/2,0,0,2,20,32 Ag:2,0,0,2,12,16/2,0,0,2,22,36 Agc:2,0,0,2,14,20/2,0,0,2,24,40 " \
    "Asvg:2,0,0,2,24,28/2,0,0,2,34,48 Asvgc:1,0,0,1,7,8/2,0,0,2,34,48 Aa:2,0,0,2,10,12/2,0,0,2,20,32 " \
    "Aac:2,0,0,2,10,12/2,0,0,2,20,32 Brect:2,0,0,2,10,12/2,0,0,2,20,32 Bcircle:2,0,0,2,10,12/2,0,0,2,20,32 " \
    "Bpath:2,0,0,2,10,12/2,0,0,2,20,32 Btext:2,0,0,2,10,12/2,0,0,2,20,32 Bimage:2,0,0,2,10,12/2,0,0,2,20,32 " \
    "Buse:2,0,0,2,10,12/2,0,0,2,20,32 Bg:2,0,0,2,12,16/2,0,0,2,22,36 Bgc:2,0,0,2,14,20/2,0,0,2,24,40 " \
    "Bsvg:2,0,0,2,24,28/2,0,0,2,34,48 Bsvgc:1,0,0,1,7,8/2,0,0,2,34,48 Ba:2,0,0,2,10,12/2,0,0,2,20,32 " \
    "Bac:2,0,0,2,10,12/2,0,0,2,20,32 Crect:2,0,0,2,12,16/2,0,0,2,22,36 Ccircle:2,0,0,2,12,16/2,0,0,2,22,36 " \
    "Cpath:2,0,0,2,12,16/2,0,0,2,22,36 Ctext:2,0,0,2,12,16/2,0,0,2,22,36 Cimage:2,0,0,2,12,16/2,0,0,2,22,36 " \
    "Cuse:2,0,0,2,12,16/2,0,0,2,22,36 Cg:2,0,0,2,12,16/2,0,0,2,22,36 Cgc:2,0,0,2,14,20/2,0,0,2,24,40 " \
    "Csvg:2,0,0,2,26,32/2,0,0,2,36,52 Csvgc:1,0,0,1,9,12/2,0,0,2,38,56 Ca:2,0,0,2,12,16/2,0,0,2,22,36 " \
    "Cac:2,0,0,2,14,20/2,0,0,2,24,40 Drect:2,0,0,2,12,16/2,0,0,2,22,36 Dcircle:2,0,0,2,12,16/2,0,0,2,22,36 " \
    "Dpath:2,0,0,2,12,16/2,0,0,2,22,36 Dtext:2,0,0,2,12,16/2,0,0,2,22,36 Dimage:2,0,0,2,12,16/2,0,0,2,22,36 " \
    "Duse:2,0,0,2,12,16/2,0,0,2,22,36 Dg:2,0,0,2,12,16/2,0,0,2,22,36 Dgc:2,0,0,2,14,20/2,0,0,2,24,40 " \
    "Dsvg:2,0,0,2,26,32/2,0,0,2,36,52 Dsvgc:1,0,0,1,9,12/2,0,0,2,38,56 Da:2,0,0,2,12,16/2,0,0,2,22,36 " \
    "Dac:2,0,0,2,14,20/2,0,0,2,24,40 Erect:2,0,0,2,12,16/2,0,0,2,22,36 Ecircle:2,0,0,2,12,16/2,0,0,2,22,36 " \
    "Epath:2,0,0,2,12,16/2,0,0,2,22,36 Etext:2,0,0,2,12,16/2,0,0,2,22,36 Eimage:2,0,0,2,12,16/2,0,0,2,22,36 " \
    "Euse:2,0,0,2,12,16/2,0,0,2,22,36 Eg:2,0,0,2,12,16/2,0,0,2,22,36 Egc:2,0,0,2,14,20/2,0,0,2,24,40 " \
    "Esvg:2,0,0,2,26,32/2,0,0,2,36,52 Esvgc:1,0,0,1,9,12/2,0,0,2,38,56 Ea:2,0,0,2,12,16/2,0,0,2,22,36 " \
    "Eac:2,0,0,2,14,20/2,0,0,2,24,40 zwv:2,0,0,2,26,48/2,0,0,2,36,68 zwvr:1,0,0,1,14,26/2,0,0,2,38,72 " \
    "dnsv:2,0,0,2,20,20/2,0,0,2,30,40 dnsvr:1,0,0,1,10,10/2,0,0,2,30,40 hsv:4,0,0,4,26,28/4,0,0,4,36,48 " \
    "hsvr:2,0,0,2,15,18/4,0,0,4,40,56 cpnr:2,0,0,2,0,0/2,0,0,2,10,20 mknr:2,0,0,2,0,0/2,0,0,2,10,20 " \
    "synr:1,0,0,1,0,0/2,0,0,2,10,20 mrnr:2,0,0,2,2,4/2,0,0,2,12,24 ptnr:2,0,0,2,0,0/2,0,0,2,10,20 " \
    "dfn:2,0,0,2,0,0/2,0,0,2,10,20 dfnr:2,0,0,2,0,0/2,0,0,2,10,20 ag:2,0,0,2,10,12/2,0,0,2,20,32 " \
    "agr:2,0,0,2,10,12/2,0,0,2,20,32 sg:1,0,0,1,7,8/2,0,0,2,34,48 sgr:1,0,0,1,7,8/2,0,0,2,34,48 " \
    "gg:2,0,0,2,14,20/2,0,0,2,24,40 ggr:2,0,0,2,16,24/2,0,0,2,26,44 tn:2,0,0,2,10,12/2,0,0,2,20,32 " \
    "tsn:2,0,0,2,10,12/2,0,0,2,20,32 tg:2,0,0,2,12,16/2,0,0,2,22,36 tsg:2,0,0,2,12,16/2,0,0,2,22,36 " \
    "swn:2,0,0,2,10,12/2,0,0,2,20,32 swg:2,0,0,2,10,12/2,0,0,2,20,32 swt:2,0,0,2,12,16/2,0,0,2,22,36 " \
    "swc:InvalidStateError/InvalidStateError swcr:InvalidStateError/InvalidStateError " \
    "fon:2,0,0,2,12,16/2,0,0,2,22,36 un:2,0,0,2,0,0/2,0,0,2,10,20 vh:2,0,0,2,12,16/2,0,0,2,22,36 " \
    "op0:2,0,0,2,12,16/2,0,0,2,22,36"
static void svg_out_cases(void)
{
    probe_page(SVG_OUT_PAGE
        "<script>try{var bad=[],n=0;"
        "function r4(v){return String(Math.round(v*10000)/10000)}"
        "function mx(m){return [m.a,m.b,m.c,m.d,m.e,m.f].map(r4).join()}"
        "function ask(f){try{return mx(f())}catch(e){return e.name}}"
        "function want(k,got,w){n++;if(got!==w)bad.push(k+' '+got)}"
        "'" SVG_OUT_ROWS "'.split(' ').forEach(function(row){var p=row.split(':'),w=p[1].split('/'),"
        "e=document.getElementById(p[0]);"
        "want('ctm.'+p[0],ask(()=>e.getCTM()),w[0]);want('sctm.'+p[0],ask(()=>e.getScreenCTM()),w[1]);});"
        "var d=document.implementation.createHTMLDocument('x');"
        "d.body.innerHTML='<svg width=100 height=100 viewBox=\"0 0 50 50\"><g transform=\"translate(5 6)\">"
        "<rect id=nb transform=\"translate(1 2)\" width=4 height=4 /></g></svg>';var nb=d.getElementById('nb');"
        "want('ctm.nocontext',ask(()=>nb.getCTM())+' '+ask(()=>nb.getScreenCTM()),'1,0,0,1,0,0 1,0,0,1,0,0');"
        "document.getElementById('result').textContent=bad.length?'failed '+bad.join('; '):'passed '+n;"
        "}catch(e){document.getElementById('result').textContent='failed '+e.name+' '+e.message}</script>", true);
    for (unsigned i = 0; i < 20; i++)
        if (!script_turn())
            break;
    // 136 elements asked both ways, then the document with no browsing context.
    if (!probe_text_is("result", "passed 273"))
        fprintf(stderr, "SVG out of scene: %s console %s\n", probe_text_of("result"), yonder_host_console);
    check(probe_text_is("result", "passed 273"),
          "SVG getCTM and getScreenCTM out of the drawn scene: Chrome's answers for every way, or the refusal");
    probe_drop();
}

/* What keeps a measure scene (svg.h § THE MEASURE SCENES), read straight
 * through yonder_svg_bbox: a second read with the same key makes no table,
 * and a read with any part of the key moved makes one again (counted on
 * the tables' own ledger). */
static unsigned s_measure_tables;
// What the measures hold between reads: allocations less frees.
static long s_measure_live;
static os64_geometry_status_t measure_table_alloc(void *ctx, size_t bytes, void **out)
{
    ++s_measure_tables;
    os64_geometry_status_t status = svg_allocate(ctx, bytes, out);
    if (status == OS64_GEOMETRY_OK)
        ++s_measure_live;
    return status;
}
static void measure_table_free(void *ctx, void *bytes, size_t size)
{
    if (bytes)
        --s_measure_live;
    svg_free(ctx, bytes, size);
}
typedef struct {
    yonder_svg_measures_t *m;
    flow_env_t env;
    const flow_tree_t *tree;
    const os64_html_node_t *node;
    double box[4];
} MeasureRead;
// One read of r->node's box: true when it answered, s_measure_tables the
// tables it made.
static bool measure_read(MeasureRead *r, uint64_t generation, uint32_t zoom)
{
    os64_geometry_memory_t scratch = {&g.page, svg_allocate, svg_free};
    double length = 0;
    s_measure_tables = 0;
    return yonder_svg_bbox(r->m, g.page.way.doc, r->env.cascade, r->tree, generation, zoom, r->node, &scratch,
                           NULL, NULL, NULL, r->box, &length) == SVG_OK;
}
static void svg_measure_key_cases(void)
{
    probe_page("<!doctype html><style>body{margin:0}svg{display:block}</style>"
        "<svg id=root width=200 height=100><polyline id=p points='10,10 30,40' /></svg>", false);
    MeasureRead r = {0};
    uint64_t layouts = 0, us = 0;
    r.tree = layout_current(g.page.way.doc, &r.env, &layouts, &us);
    os64_html_node_t *p = probe_id("p");
    r.node = p;
    s_measure_live = 0;
    r.m = yonder_svg_measures_create(&(os64_geometry_memory_t){&g.page, measure_table_alloc, measure_table_free});
    long empty = s_measure_live;
    bool ok = r.tree && p && r.m;
    uint32_t zoom = r.env.zoom;
    check(ok && measure_read(&r, 7, zoom) && s_measure_tables == 1 && r.box[0] == 10 && r.box[2] == 20 &&
              measure_read(&r, 7, zoom) && s_measure_tables == 0,
          "SVG measure scenes: a read with the key unchanged makes no table");
    check(ok && measure_read(&r, 8, zoom) && s_measure_tables == 1,
          "SVG measure scenes: another generation makes the table again");
    check(ok && measure_read(&r, 8, zoom + 100) && s_measure_tables == 1,
          "SVG measure scenes: another zoom makes the table again");
    check(ok && measure_read(&r, 0, zoom) && s_measure_tables == 1 && s_measure_live == empty &&
              measure_read(&r, 0, zoom) && s_measure_tables == 1 && s_measure_live == empty,
          "SVG measure scenes: generation 0 keeps no table");
    // The root's content box as another layout would give it.
    flow_box_t *rb = ok ? (flow_box_t *)flow_box_for(r.tree, probe_id("root")) : NULL;
    bool kept = rb && measure_read(&r, 9, zoom) && measure_read(&r, 9, zoom) && s_measure_tables == 0;
    if (rb)
        rb->content.w += 1;
    check(kept && measure_read(&r, 9, zoom) && s_measure_tables == 1,
          "SVG measure scenes: a root box of another size makes the table again");
    if (rb)
        rb->content.w -= 1;
    // A change to the document moves its version, whatever the cascade.
    check(ok && measure_read(&r, 10, zoom) &&
              os64_html_set_attr(g.page.way.doc, p, "points", "50,10 90,40", 11) >= 0 &&
              measure_read(&r, 10, zoom) && s_measure_tables == 1 && r.box[0] == 50 && r.box[2] == 40,
          "SVG measure scenes: the document's next version makes the table again");
    yonder_svg_measures_free(r.m);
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
                     "<body style='margin:0'><svg width=150 height=100 style='position:absolute;left:10px;top:20px'>"
                     "<rect id=fr x=10 y=15 width=40 height=20 /></svg>\"></iframe>",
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
    // getScreenCTM is in the frame's own viewport (chrome_slice3.txt,
    // sctm.iframe), into the frame's SVGMatrix.
    check(frames_js("var D=document.getElementById('a').contentDocument,f=D.getElementById('fr'),"
                    "m=f.getScreenCTM(),c=f.getCTM();document.getElementById('r').textContent="
                    "[m.a,m.b,m.c,m.d,m.e,m.f].join()+' ctm '+[c.a,c.b,c.c,c.d,c.e,c.f].join()+"
                    "(m instanceof D.defaultView.SVGMatrix&&!(m instanceof SVGMatrix)?' theirs':' ours')") &&
              os64_streq(probe_text_of("r"), "1,0,0,1,10,20 ctm 1,0,0,1,0,0 theirs"),
          "frames SVG measure: a frame's getScreenCTM is in the frame's viewport, its matrix the frame's");
    if (!os64_streq(probe_text_of("r"), "1,0,0,1,10,20 ctm 1,0,0,1,0,0 theirs"))
        fprintf(stderr, "frames SVG CTM: '%s'\n", probe_text_of("r"));
    // The measure gave the frame's window back: a frame added after it is
    // made in the same cluster, which a window still lent refuses.
    (void)frames_js("var b=document.createElement('iframe');b.id='b';b.srcdoc='<p id=q>here</p>';"
                    "document.body.appendChild(b)");
    frames_scripts_settle();
    check(frames_js("var q=document.getElementById('b').contentDocument.getElementById('q');"
                    "document.getElementById('r').textContent=q?q.textContent:'none'") &&
              os64_streq(probe_text_of("r"), "here"),
          "frames SVG measure: the frame's window is given back, so a frame added after is made");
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
