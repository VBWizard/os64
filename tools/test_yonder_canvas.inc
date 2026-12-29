/* Real script, layout and window painter: pixel-only changes reuse the tree. */
static void canvas_partial_repaint(uint32_t *pixels)
{
    os64_draw_ctx_t partial={0};
    partial.surf.width=partial.surf.pitch_px=800;partial.surf.height=600;partial.surf.pixels=pixels;
    view_paint(&g.view,&partial,NULL);
    yonder_paint_cache_free(g.paint_cache);g.paint_cache=NULL;
    yonder_scratch_free(g.paint_scratch);g.paint_scratch=NULL;
}
static void canvas_damage_cases(void)
{
    const char *styles[]={"","object-fit:contain;object-position:20% 70%", "transform:rotate(8deg)","opacity:0.6",
        "filter:blur(4px)","filter:drop-shadow(25px 10px 3px blue)","mix-blend-mode:multiply"};
    for(unsigned i=0;i<sizeof(styles)/sizeof(styles[0]);++i) {
        char html[1200];snprintf(html,sizeof(html),
            "<!doctype html><style>body{margin:0;background:white}canvas{display:block;width:300px;height:200px;"
            "border:2px solid black;%s}#cover{position:absolute;left:65px;top:35px;width:20px;height:20px;background:blue}</style>"
            "<canvas id=c width=200 height=100></canvas><div id=cover></div>"
            "<script>var x=document.getElementById('c').getContext('2d');x.fillStyle='red';x.fillRect(0,0,200,100);</script>"
            "<script>x.clearRect(40,30,10,10);</script>",styles[i]);
        probe_page(html,true);script_turn();g.sy=30;
        uint32_t *before=stand_in_shot();g.ui.dirty=(os64_gui_rect_t){0};script_turn();
        check(g.ui.dirty.w>0 && (i<2?g.ui.dirty.w<100:g.ui.dirty.w>=800),
              "Canvas: scrolled/object-fit damage stays small; effects keep the viewport fallback");
        canvas_partial_repaint(before);uint32_t *whole=stand_in_shot();
        check(!memcmp(before,whole,800u*600u*sizeof(uint32_t)),
              "Canvas: partial repaint matches full with scroll, object-fit, overlap and effects");
        os64_free(before);os64_free(whole);probe_drop();
    }
}
/* The off-canvas caster contributes only its blurred shadow to damage. */
static void canvas_shadow_damage_cases(void)
{
    const char *styles[]={"","object-fit:contain;object-position:20% 70%","transform:rotate(8deg)","opacity:0.6",
        "filter:blur(4px)","filter:drop-shadow(25px 10px 3px blue)","mix-blend-mode:multiply"};
    for(unsigned i=0;i<sizeof(styles)/sizeof(styles[0]);i++) {
        char html[1400];snprintf(html,sizeof(html),
            "<!doctype html><style>body{margin:0;background:white}canvas{display:block;width:300px;height:200px;"
            "border:2px solid black;%s}#cover{position:absolute;left:65px;top:35px;width:20px;height:20px;background:blue}</style>"
            "<canvas id=c width=200 height=100></canvas><div id=cover></div>"
            "<script>var x=document.getElementById('c').getContext('2d');x.fillStyle='red';x.fillRect(0,0,200,100);</script>"
            "<script>x.shadowColor='blue';x.shadowOffsetX=60;x.shadowOffsetY=40;x.shadowBlur=8;x.fillRect(-20,0,8,8);</script>",styles[i]);
        probe_page(html,true);script_turn();g.sy=30;
        flow_tree_t *tree=g.page.tree;uint64_t version=os64_html_version(page_doc(&g.page));
        uint32_t *before=stand_in_shot();g.ui.dirty=(os64_gui_rect_t){0};script_turn();
        check(tree==g.page.tree&&version==os64_html_version(page_doc(&g.page))&&g.ui.dirty.w>0,
              "Canvas: off-bitmap caster produces shadow damage without layout");
        canvas_partial_repaint(before);uint32_t *whole=stand_in_shot();
        check(!memcmp(before,whole,800u*600u*sizeof(uint32_t)),
              "Canvas: blurred shadow partial paint matches full with scroll, fit, overlap and effects");
        os64_free(before);os64_free(whole);probe_drop();
    }
}
/* Exercise size attribution through the JS binding and native renderer. */
static void canvas_image_reading_cases(void)
{
    const char *html = "<canvas id=c width=240 height=180></canvas><script>"
        "var src=document.createElement('canvas');src.width=4;src.height=4;"
        "var brush=src.getContext('2d');brush.fillStyle='red';brush.fillRect(0,0,4,4);"
        "var ctx=document.getElementById('c').getContext('2d');"
        "ctx.drawImage(src,0,0,240,180);ctx.drawImage(src,40,40,50,50);"
        "ctx.drawImage(src,2,2,4,4);ctx.drawImage(src,900,900);"
        "ctx.drawImage(src,-2,0);ctx.globalAlpha=.5;ctx.drawImage(src,8,8);"
        "ctx.globalAlpha=1;ctx.imageSmoothingEnabled=false;ctx.drawImage(src,0,0,8,8);"
        "ctx.drawImage(new Image(),0,0);</script>";
    yonder_ledger_t saved = s_ledger;
    for (unsigned enabled = 0; enabled <= 1; enabled++) {
        s_ledger = enabled ? YONDER_LEDGER_PROFILE : YONDER_LEDGER_ON;
        probe_page(html, true);
        if (!g.page.diag)
            g.page.diag = yonder_diag_new("https://fixture.test/draw", 1, 0);
        cost_reset();
        script_turn();
        diag_paint_reading(&g.page, 1);
        const char *line = yonder_diag_fact_value(g.page.diag, "canvas drawImage reading 1");
        if (enabled) {
            check(line && strstr(line, "1-1024 px: 4 calls") && strstr(line, "1025-16384 px: 1 calls") &&
                  strstr(line, "over 16384 px: 1 calls, 43200 box pixels") &&
                  strstr(line, "no coverage box: 1 calls") && strstr(line, "source unavailable: 1 calls"),
                  "drawImage: scaled background, sprites, outside and unavailable sources counted apart");
            check(line && strstr(line, "texel stored 3, texel blended 1, scaled 0, general 0") &&
                  strstr(line, "texel stored 0, texel blended 0, scaled 0, general 1") &&
                  s_cost.image_draws[IMAGE_NO_BOX].routes[DRAW2D_IMAGE_NONE]==1 &&
                  s_cost.image_draws[IMAGE_UNAVAILABLE].routes[DRAW2D_IMAGE_NONE]==1,
                  "drawImage: aligned, negative, nearest and faded copies count apart from filtered draws");
            const ImageDrawCost *large = &s_cost.image_draws[IMAGE_LARGE];
            check(large->source && large->outline && large->mask && large->paint &&
                  large->total >= large->source + large->outline + large->mask + large->paint,
                  "drawImage: timed source, outline, raster mask and pixel loop fit within the draw");
            cost_reset();
            diag_paint_reading(&g.page, 2);
            const char *empty = yonder_diag_fact_value(g.page.diag, "canvas drawImage reading 2");
            check(empty && !strcmp(empty, "no draws") &&
                  yonder_diag_fact_value(g.page.diag, "canvas drawImage reading 1"),
                  "drawImage: readings reset their span and retain earlier results");
        } else {
            check(!line && !s_cost.image_draws[IMAGE_LARGE].calls,
                  "drawImage: the ordinary ledger leaves the detailed probe off");
        }
        probe_drop();
    }
    s_ledger = saved;
}
#ifndef YONDER_HOST_FAKES_ONLY
static char *classic_source(const char *directory, const char *name);
static bool frames_js(const char *code);

static void canvas_copy_page(void)
{
    char *html = classic_source("tools/pages", "canvas-copy.html");
    if (!html) return;
    uint64_t saved_now = now_ms;
    yonder_ledger_t saved = s_ledger;
    s_ledger = YONDER_LEDGER_PROFILE;
    probe_page(html,true);
    free(html);
    frame_close();
    script_turn();
    static const struct { const char *button; draw2d_image_route_t route; } cases[] = {
        {NULL,DRAW2D_IMAGE_TEXEL_STORE}, {NULL,DRAW2D_IMAGE_TEXEL_STORE},
        {"shift",DRAW2D_IMAGE_GENERAL}, {"shift",DRAW2D_IMAGE_TEXEL_STORE},
        {"alpha",DRAW2D_IMAGE_TEXEL_BLEND}, {"alpha",DRAW2D_IMAGE_TEXEL_STORE},
        {"scale",DRAW2D_IMAGE_GENERAL}, {"smooth",DRAW2D_IMAGE_TEXEL_STORE}
    };
    for (size_t i=0; i<sizeof(cases)/sizeof(*cases); ++i) {
        if (cases[i].button) {
            char code[96];
            snprintf(code,sizeof(code),"document.getElementById('%s').click()",cases[i].button);
            check(frames_js(code),"Canvas copy page: dispatch button");
        }
        cost_reset();
        now_ms += i==1 ? 1100 : 20;
        host_frame();script_turn();
        const ImageDrawCost *large=&s_cost.image_draws[IMAGE_LARGE];
        check(large->calls==2 && large->routes[cases[i].route]==2,
              "Canvas copy page: two full layers on the selected route");
        if (i==1) {
            const char *meter=probe_text_of("meter");
            check(meter && strstr(meter,"fps") && strstr(meter,"ms per drawImage"),
                  "Canvas copy page: frame and call timings displayed");
        }
        motion_painted();frame_close();
    }
    probe_drop();
    now_ms=saved_now;
    s_ledger=saved;
}
#endif

/* A canvas given a 'webgpu' context paints as one nobody has drawn on: its
 * own background, through a resize, a refused 2D context and an export,
 * while a second canvas the page falls back to is drawn as ever. */
static void canvas_webgpu_case(void)
{
    const char *page="<!doctype html><style>body{margin:0;background:white}canvas{display:block;width:80px;height:80px;"
        "background:lime}</style><canvas id=c width=8 height=8></canvas><canvas id=b width=8 height=8></canvas>"
        "<p id=result></p><script>var c=document.getElementById('c'),b=document.getElementById('b'),"
        "gpu=c.getContext('webgpu');var x=b.getContext('2d');x.fillStyle='red';x.fillRect(0,0,8,8);</script>"
        "<script>c.width=16;c.toDataURL();x.drawImage(c,0,0);document.getElementById('result').textContent="
        "[!!gpu,c.getContext('webgpu')===gpu,c.getContext('2d')===null].join();</script>";
    probe_page(page,true);
    for(int turn=0;turn<2;turn++) {
        script_turn();
        uint32_t *px=stand_in_shot();
        check((px[40*800+40]&0xffffff)==0x00ff00,"Canvas: one bound to WebGPU paints its background and nothing over it");
        check((px[120*800+40]&0xffffff)==0xff0000,"Canvas: the 2D canvas beside it is drawn, drawImage of the blank one too");
        os64_free(px);
    }
    check(probe_text_is("result","true,true,true"),"Canvas: bound to WebGPU, it gives no 2D context");
    probe_drop();
}

static void canvas_window_cases(void)
{
#ifndef YONDER_HOST_FAKES_ONLY
    canvas_copy_page();
#endif
    canvas_webgpu_case();
    canvas_image_reading_cases();
    canvas_damage_cases();canvas_shadow_damage_cases();
    probe_page("<!doctype html><canvas id=c style='color:red'></canvas><p id=result></p>"
        "<script>var c=document.getElementById('c'),x=c.getContext('2d');"
        "x.fillStyle='red';x.fillStyle='currentColor';var first=x.fillStyle;"
        "c.style.color='blue';x.fillStyle='currentColor';"
        "document.getElementById('result').textContent=first+','+x.fillStyle;</script>",true);
    script_turn();
    check(probe_text_is("result","#ff0000,#0000ff"),
          "Canvas: currentColor follows a style change between identical assignments");
    probe_drop();
    probe_page("<!doctype html><style>body{margin:0;background:white}canvas{display:block;width:400px;height:200px;border:2px solid black}</style>"
        "<canvas id=c width=200 height=100></canvas><canvas id=b width=200 height=100></canvas>"
        "<script>var c=document.getElementById('c'),x=c.getContext('2d'),b=document.getElementById('b').getContext('2d');"
        "x.fillRect(0,0,200,100);b.fillRect(0,0,200,100);</script>"
        "<script>x.clearRect(50,30,4,4);b.clearRect(60,40,4,4);</script>",true);
    script_turn();uint32_t *initial=stand_in_shot();
    g.ui.dirty=(os64_gui_rect_t){0};script_turn();
    check(g.ui.dirty.w>0 && g.ui.dirty.w<100 && g.ui.dirty.h<300 &&
          g.ui.dirty.y<70 && g.ui.dirty.y+g.ui.dirty.h>280,
          "Canvas: damage maps scaled bitmap pixels and borders for both dirty canvases");
    canvas_partial_repaint(initial);
    uint32_t *updated=stand_in_shot();
    check(!memcmp(initial,updated,800u*600u*sizeof(uint32_t)),
          "Canvas: painting only mapped damage matches repainting the whole view");
    os64_free(initial);
    check((updated[64*800+104]&0xffffff)==0xffffff &&
          (updated[288*800+124]&0xffffff)==0xffffff,
          "Canvas: scaled partial clears reach both canvas presentations");
    os64_free(updated);probe_drop();

    probe_page("<!doctype html><style>body{margin:0;background:white}canvas{display:block;width:80px;height:80px}"
        "#cover{position:absolute;left:30px;top:30px;width:20px;height:20px;background:blue}</style>"
        "<canvas id=c width=4 height=4></canvas><div id=cover></div>"
        "<script>var c=document.getElementById('c'),ctx=c.getContext('2d');"
        "ctx.fillStyle='red';ctx.fillRect(0,0,4,4);</script>"
        "<script>ctx.clearRect(0,0,4,4);ctx.fillStyle='lime';ctx.fillRect(0,0,4,4);</script>"
        "<script>c.style.width='160px';ctx.fillStyle='red';ctx.fillRect(0,0,4,4);</script>",true);
    script_turn();
    uint32_t *px=stand_in_shot();
    check((px[10*800+10]&0xffffff)==0xff0000 && (px[40*800+40]&0xffffff)==0xff,
          "Canvas: retained red pixels paint below the overlapping blue element");
    os64_free(px);
    flow_tree_t *tree=g.page.tree;
    uint64_t version=os64_html_version(page_doc(&g.page));
    g.ui.dirty=(os64_gui_rect_t){0};
    script_turn();
    check(tree==g.page.tree && version==os64_html_version(page_doc(&g.page)) && g.ui.dirty.w>0,
          "Canvas: pixel-only script dirties paint without replacing layout or DOM version");
    px=stand_in_shot();
    check((px[10*800+10]&0xffffff)==0x00ff00 && (px[40*800+40]&0xffffff)==0xff,
          "Canvas: updated pixels preserve overlapping content");
    os64_free(px);
    script_turn(); px=stand_in_shot();
    check((px[10*800+120]&0xffffff)==0xff0000 && (px[40*800+40]&0xffffff)==0xff,
          "Canvas: simultaneous CSS size and pixel changes paint using fresh geometry");
    os64_free(px); probe_drop();

    probe_page("<!doctype html><style>body{margin:0;background:white}canvas{display:block}</style>"
        "<canvas id=c width=40 height=40></canvas><script>var c=document.getElementById('c');"
        "var ctx=c.getContext('2d');ctx.fillStyle='rgba(255,0,0,0.5)';ctx.fillRect(0,0,40,40);</script>"
        "<script>c.width=c.width;</script>",true);
    script_turn();px=stand_in_shot();
    check((px[20*800+20]&0xffffff)==0xff7f7f,"Canvas: premultiplied half-red blends once over white");
    os64_free(px);tree=g.page.tree;
    g.sy=20;g.ui.dirty=(os64_gui_rect_t){0};
    script_turn();
    check(g.ui.dirty.x<=g.view.bounds.x && g.ui.dirty.y<=g.view.bounds.y &&
          g.ui.dirty.x+g.ui.dirty.w>=g.view.bounds.x+g.view.bounds.w &&
          g.ui.dirty.y+g.ui.dirty.h>=g.view.bounds.y+g.view.bounds.h,
          "Canvas: scrolled damage covers the viewport in screen coordinates");
    px=stand_in_shot();
    check(tree==g.page.tree && (px[20*800+20]&0xffffff)==0xffffff,
          "Canvas: same-value dimension reset clears visible pixels without layout");
    os64_free(px);probe_drop();

    probe_page("<!doctype html><canvas id=c width=4 height=4></canvas><p id=result></p>"
        "<script>var c=document.getElementById('c'),x=c.getContext('2d');"
        "x.fillRect(0,0,4,4);var observed=0;"
        "new MutationObserver(function(records){observed+=records.length;"
        "document.getElementById('result').textContent=observed+':'+records[0].oldValue+':'"
        "+x.getImageData(0,0,1,1).data[3];}).observe(c,{attributes:true,attributeOldValue:true});</script>"
        "<script>c.setAttribute('width','4');</script>",true);
    script_turn();script_turn();
    check(probe_text_is("result","1:4:0"),
          "Canvas and MutationObserver both receive a same-value dimension assignment");
    probe_drop();
}
