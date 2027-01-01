#include <float.h>

static void source_choice(const char *set,const char *src,double size,double dpr,
    const char *url,double density)
{
    os64_page_source_t out;
    os64_page_source_status_t status=os64_page_source_select(set,src,size,dpr,&out);
    check(status==OS64_PAGE_SOURCE_OK && out.length==strlen(url) &&
        !memcmp(out.url,url,out.length) && out.density==density,"responsive: parsed source choice and density");
}

static void responsive_parser_cases(void)
{
    source_choice("a 1x, b 2x","fallback",400,1,"a",1);
    source_choice("a 1x, b 2x","fallback",400,1.25,"b",2);
    source_choice("a 1x, b 2x","fallback",400,4,"b",2);
    source_choice("b 2x","fallback",400,1,"fallback",1);
    source_choice("a 400w, b 800w","fallback",400,2,"b",2);
    source_choice("a 400w, b 800w","fallback",800,1,"b",1);
    source_choice("a 1x, duplicate 1x, b 2x",NULL,400,1,"a",1);
    source_choice("a 1x 2x, b -1x, c 0w, d 10h, good 2x",NULL,400,1,"good",2);
    source_choice("data:image/png,a,b 1x, c 2x",NULL,400,1,"data:image/png,a,b",1);
    source_choice("a,b",NULL,400,1,"a,b",1);
    source_choice("a,,, b 2x",NULL,400,1,"a",1);
    source_choice("a 400w 200h",NULL,200,1,"a",2);
    source_choice("a .5x, b 1e0x",NULL,200,0.75,"b",1);
    source_choice("bad calc(1, 2)x, good 1x",NULL,200,1,"good",1);
    source_choice("bad 1.x, bad +1x, good 0x",NULL,200,1,"good",0);
    source_choice("bad -1x"," fallback ",400,1,"fallback",1);
    source_choice("huge 9e99999999999999999999999x",NULL,400,1,"huge",DBL_MAX);
    os64_page_source_t out;
    check(os64_page_source_select("a 1w 1x",NULL,400,1,&out)==OS64_PAGE_SOURCE_EMPTY,
          "responsive: conflicting descriptor rejects its candidate");
    char many[1600];many[0]=0;for(int i=0;i<129;i++)strcat(many,"a 1x, ");
    check(os64_page_source_select(many,NULL,400,1,&out)==OS64_PAGE_SOURCE_LIMIT && !out.url,
          "responsive: candidate limit refuses the complete set");
    char descriptor[160];memset(descriptor,'1',sizeof(descriptor));
    descriptor[0]='a';descriptor[1]=' ';descriptor[158]='x';descriptor[159]=0;
    check(os64_page_source_select(descriptor,NULL,400,1,&out)==OS64_PAGE_SOURCE_LIMIT,
          "responsive: overlong descriptor is an explicit resource refusal");
    garb_env_t env={.width=800,.height=600,.resolution=2};
    check(garb_image_source_size("auto, 400px",env)==400,"responsive sizes: ineligible auto falls through");
    check(garb_image_source_size("auto",env)==800,"responsive sizes: exhausted list uses viewport");
    check(garb_image_source_size("(max-width: 700px) 100vw, 50vw",env)==400,
          "responsive sizes: media conditions select a CSS viewport length");
    check(garb_image_source_size("calc(100vw - 40px)",env)==760,"responsive sizes: CSS calc lengths");
    check(garb_image_source_size("min(500px, 60vw)",env)==480,"responsive sizes: CSS min lengths");
    check(garb_image_source_size("clamp(100px, 50vw, 300px)",env)==300,"responsive sizes: CSS clamp lengths");
    check(garb_image_source_size("50%, -2px, var(--size), 10em",env)==160,
          "responsive sizes: unsupported or invalid entries fall through to initial-font lengths");
}

static void responsive_drain(void)
{
    for(int i=0;i<20;i++) {
        pictures_feed(&g.page);
        if(!pool_work.job)break;
        check(sizes_run(),"responsive: selected picture worker completes");
    }
}

static void responsive_serial_pool(void)
{
    /* This fixture pool has one picture slot. Reserve the other admission
     * slots so simultaneous display/native requests queue rather than hitting
     * its deliberate submission-refusal door. The real pool has all slots. */
    g.page.in_flight=PICTURES_AT_ONCE-1;
}

static void responsive_window_cases(void)
{
    sizes_open("<!doctype html><picture><source type='image/avif' srcset='bad.avif'>"
        "<source id=s media='(min-width: 600px)' type='image/png' srcset='data:image/png,SIZED%20400x200 2x'>"
        "<img id=pic src='data:image/png,SIZED%2080x40'><source srcset='after.png'></picture>","RASTER");
    responsive_serial_pool();pictures_start(&g.page);responsive_drain();
    const os64_html_node_t *node=probe_id("pic");
    ImageSource *source=image_source(&g.page,node);
    check(source && strstr(source->url,"400x200") && source->density==2,
          "responsive picture: preceding supported matching source wins");
    int32_t w=0,h=0;
    check(replaced_size(&g.page,node,&w,&h) && w==200 && h==100,
          "responsive layout: 2x natural size is density corrected");
    os64_dom_image_view_t view;
    check(canvas_source(g.page.way.doc,node,false,&view)==OS64_DOM_IMAGE_READY,
          "responsive: metadata shares the completed display selection");
    responsive_drain();
    check(canvas_source(g.page.way.doc,node,true,&view)==OS64_DOM_IMAGE_READY &&
          view.surface.width==400 && view.density==2 && strstr(view.current_src,"400x200"),
          "responsive Canvas: selected raster and density are distinct");
    canvas_source_release(g.page.way.doc,&view);
    uint64_t before=source->generation;
    image_sources_environment(&g.page,500,600,1000);responsive_drain();
    check(source->generation>before && strstr(source->url,"80x40") && source->density==1,
          "responsive picture: resize changes the matching source");
    check(canvas_source(g.page.way.doc,node,false,&view)==OS64_DOM_IMAGE_READY && view.surface.width==80,
          "responsive resize: display and native selection converge");
    canvas_source_release(g.page.way.doc,&view);
    sizes_close();
    /* An icon's two registered names, and not the two Chrome 159 passes over. */
    check(image_type_supported("image/x-icon") && image_type_supported("image/vnd.microsoft.icon") &&
          !image_type_supported("image/ico") && !image_type_supported("image/x-win-bitmap"),
          "responsive picture: a source of an icon's type is taken");

    sizes_open("<!doctype html><base href='https://a.test/images/'><img id=pic srcset='small.png 400w, large.png 800w' sizes='auto, 400px'>",
        "SIZED 400x200");
    responsive_serial_pool();pictures_start(&g.page);source=image_source(&g.page,probe_id("pic"));
    check(os64_page_nimages(page_model(&g.page))==1 && source &&
          !strcmp(source->url,"https://a.test/images/small.png") && source->density==1,
          "responsive: srcset-only images are cataloged and resolve against base");
    responsive_drain();
    image_sources_environment(&g.page,800,600,2000);
    check(!strcmp(source->url,"https://a.test/images/large.png") && source->density==2,
          "responsive: effective DPR chooses 2x without multiplying viewport zoom twice");
    responsive_drain();sizes_close();

    sizes_open("<!doctype html><img id=pic srcset='data:image/png,SIZED%20256x256 10000x'>","RASTER");
    responsive_serial_pool();pictures_start(&g.page);responsive_drain();
    check(replaced_size(&g.page,probe_id("pic"),&w,&h) && w==0 && h==0,
          "responsive: loaded subpixel natural size does not become an unknown placeholder");
    sizes_close();
}

static void responsive_set(const os64_html_node_t *node,const char *name,const char *value)
{
    check(os64_html_set_attr(g.page.way.doc,(os64_html_node_t *)node,name,value,strlen(value))==OS64_HTML_OK,
          "responsive: attribute mutation accepted");
}

static void responsive_mutation_cases(void)
{
    sizes_open("<!doctype html><img id=pic src='data:image/png,SIZED%2080x40'>","RASTER");
    responsive_serial_pool();pictures_start(&g.page);responsive_drain();
    const os64_html_node_t *node=probe_id("pic");os64_dom_image_view_t view;
    canvas_source(g.page.way.doc,node,false,&view);responsive_drain();
    int32_t count=g.page.npics;
    responsive_set(node,"srcset","data:image/png,SIZED%20120x60 1x");
    check(canvas_source(g.page.way.doc,node,false,&view)==OS64_DOM_IMAGE_READY && view.pending && view.surface.width==80,
          "responsive mutation: old complete image remains available while replacement waits");
    responsive_set(node,"srcset","data:image/png,SIZED%20160x80 1x");
    canvas_source(g.page.way.doc,node,false,&view);
    check(g.page.npics==count && !pool_work.job,"responsive mutation: related changes coalesce before submission");
    pictures_feed(&g.page);
    check(g.page.npics==count+1 && picture_find(&g.page,"data:image/png,SIZED%20120x60")<0,
          "responsive mutation: skipped intermediate source never enters fetch catalog");
    responsive_set(node,"srcset","data:image/png,SIZED%20200x100 1x");
    responsive_drain();
    check(canvas_source(g.page.way.doc,node,false,&view)==OS64_DOM_IMAGE_READY && !view.pending &&
          view.surface.width==200 && strstr(view.current_src,"200x100"),
          "responsive mutation: obsolete completions cannot replace newer selection");
    responsive_set(node,"srcset","data:image/png,broken 1x, data:image/png,SIZED%20240x120 2x");
    pictures_feed(&g.page);
    for(int i=0;i<10 && pool_work.job;i++)(void)sizes_run();
    check(canvas_source(g.page.way.doc,node,false,&view)==OS64_DOM_IMAGE_BROKEN &&
          picture_find(&g.page,"data:image/png,SIZED%20240x120")<0,
          "responsive failure: broken selected candidate does not download alternatives");
    responsive_set(node,"src","");responsive_set(node,"srcset","bad -1x");
    check(canvas_source(g.page.way.doc,node,false,&view)==OS64_DOM_IMAGE_BROKEN && !view.pending,
          "responsive: invalid source set without fallback settles as broken");
    responsive_set(node,"srcset","");
    check(canvas_source(g.page.way.doc,node,false,&view)==OS64_DOM_IMAGE_BROKEN && !view.pending,
          "responsive: an empty src settles as broken");
    check(os64_html_remove_attr(g.page.way.doc,(os64_html_node_t *)node,"src")==OS64_HTML_OK,"responsive: src removed");
    canvas_source(g.page.way.doc,node,false,&view);
    check(view.empty && !view.pending,"responsive: clearing sources completes without an image");
    sizes_close();
}

static void responsive_script_cases(void)
{
    probe_page("<!doctype html><img id=pic srcset='data:image/png,SIZED%20400x200 2x'>"
        "<canvas id=c width=220 height=110></canvas><p id=out>waiting</p>"
        "<script>var loads=0,i=document.getElementById('pic'),c=document.getElementById('c').getContext('2d');"
        "i.onload=function(){if(++loads>1){document.getElementById('out').textContent='duplicate';return;}"
        "var hits=0,listen=function(){hits++;};i.addEventListener('probe',listen);i.dispatchEvent(new Event('probe'));"
        "i.removeEventListener('probe',listen);i.dispatchEvent(new Event('probe'));i.onclick=listen;i.onclick=null;"
        "if(hits!==1){document.getElementById('out').textContent='listener changes after completion';return;}"
        "c.imageSmoothingEnabled=false;c.drawImage(i,0,0);"
        "if(i.clientWidth!==200 || i.clientHeight!==100){document.getElementById('out').textContent='stale geometry';return;}"
        "var edge=c.getImageData(200,0,1,1).data[3];"
        "c.clearRect(0,0,220,110);c.drawImage(i,50,20,1,1,0,0,1,1);"
        "var p=c.getImageData(0,0,1,1).data;"
        "document.getElementById('out').textContent=i.naturalWidth+','+i.naturalHeight+','+edge+','+p[0]+','+p[1]+','+(i.currentSrc.indexOf('400x200')>=0);};"
        "</script>",true);
    data_pool_open();responsive_serial_pool();pictures_start(&g.page);script_turn();
    for(int t=0;t<8;t++){responsive_drain();script_turn();}
    /* Nearest-neighbor samples the center of the 2x2 source crop. */
    check(probe_text_is("out","200,100,0,101,41,true"),
          "responsive Canvas: completed-image listener changes and density-correct natural size, destination and crop");
    uint64_t generation=image_source(&g.page,probe_id("pic"))->generation;
    responsive_set(probe_id("pic"),"sizes","200px");
    script_turn();responsive_drain();script_turn();
    check(image_source(&g.page,probe_id("pic"))->generation==generation &&
          probe_text_is("out","200,100,0,101,41,true"),
          "responsive: irrelevant sizes change keeps the completed density selection");
    data_pool_close();probe_drop();

    probe_page("<!doctype html><p id=out>waiting</p><script>"
        "var i=new Image(),s=document.createElement('source');s.srcset='a 1x';s.sizes='20px';s.media='all';s.type='image/png';"
        "i.onload=function(){document.getElementById('out').textContent=i.naturalWidth+','+i.complete+','+s.srcset+','+(s instanceof HTMLSourceElement);};"
        "i.srcset='data:image/png,SIZED%2080x40 2x';i.sizes='auto, 400px';"
        "</script>",true);
    data_pool_open();responsive_serial_pool();script_turn();
    for(int t=0;t<8;t++){responsive_drain();script_turn();}
    check(probe_text_is("out","40,true,a 1x,true"),
          "responsive detached Image: srcset-only load event and reflected source properties");
    data_pool_close();probe_drop();
}

static char *responsive_replace(char *text,const char *from,const char *to)
{
    size_t count=0,n=strlen(from),m=strlen(to);
    for(char *p=text;(p=strstr(p,from));p+=n)count++;
    size_t cap=strlen(text)+count*m+1;
    char *out=malloc(cap),*at=out,*p=text,*hit;
    if(!out){free(text);return NULL;}
    while((hit=strstr(p,from))) {
        size_t part=(size_t)(hit-p);memcpy(at,p,part);at+=part;
        memcpy(at,to,m);at+=m;p=hit+n;
    }
    strcpy(at,p);free(text);return out;
}

static void responsive_gallery_case(void)
{
    size_t len;char *html=memory_fixture_read("image-responsive.html",&len);
    if(!html)return;
    for(int scale=1;scale<=2;scale++) {
        char name[64];snprintf(name,sizeof(name),"image-responsive-%dx.png",scale);
        char *png=memory_fixture_read(name,&len);
        char *base=png?data_b64(png,len):NULL;free(png);
        if(!base){free(html);return;}
        char *url=malloc(strlen(base)+32);
        if(!url){os64_free(base);free(html);return;}
        sprintf(url,"data:image/png;base64,%s",base);os64_free(base);
        html=responsive_replace(html,name,url);free(url);if(!html)return;
    }
    probe_page(html,true);free(html);
    data_pool_open();responsive_serial_pool();pictures_start(&g.page);
    for(int turn=0;turn<10;turn++){script_turn();responsive_drain();}
    const char *ids[]={"fixed-result","width-result","picture-result","detached-result"};
    for(unsigned i=0;i<4;i++)
        check(!strncmp(probe_text_of(ids[i]),"PASS:",5),"responsive gallery: real PNG, delivered script and immediate Canvas pass");
    ImageSource *width=image_source(&g.page,probe_id("width-image"));
    check(width && width->density==1,"responsive gallery: 100% chooses the 160w source");
    g.zoom=2000;image_sources_environment(&g.page,800,600,g.zoom);
    for(int turn=0;turn<8;turn++){responsive_drain();script_turn();}
    check(width && width->density==2 && !strncmp(probe_text_of("width-result"),"PASS:",5),
          "responsive gallery: 200% chooses 320w and keeps natural dimensions");
    os64_dom_event_t click={.type="click"};os64_js_outcome_t outcome;
    check(yonder_scripts_dispatch(g.page.scripts,probe_id("replace"),&click,NULL,&outcome)==OS64_JS_OK,
          "responsive gallery: replacement button executes");
    for(int turn=0;turn<8;turn++){responsive_drain();script_turn();}
    check(!strncmp(probe_text_of("detached-result"),"PASS:",5),"responsive gallery: detached replacement completes");
    data_pool_close();probe_drop();
}

static void responsive_cors_case(void)
{
    size_t len;char *png=memory_fixture_read("image-responsive-2x.png",&len);
    if(!png)return;
    fake_reset();fake_fetch_reset();
    const char *url="https://b.test/responsive.png";
    fake_answer_t *answer=fake_answer("GET",url,200,"Content-Type: image/png\r\n",png);
    answer->body_len=len;
    for(unsigned attempt=0;attempt<2;attempt++) {
        if(attempt)answer->headers="Content-Type: image/png\r\nAccess-Control-Allow-Origin: *\r\n";
        yonder_picture_job_t *job=sizes_job(80,45);
        os64_strcopy(job->url,sizeof(job->url),url);
        os64_strcopy(job->hooks.referrer,sizeof(job->hooks.referrer),"https://a.test/page");
        job->display_cors=2;job->svg_enabled=true;
        void *out=NULL;yonder_picture_run(job,NULL,NULL,&out);
        yonder_picture_t *product=out;
        check(product && (attempt ? product->status==OS64_IMAGE_OK && product->origin_clean &&
              product->width==320 && product->image.width==80 : product->status!=OS64_IMAGE_OK),
              "responsive CORS display: enforce access policy while retaining display reduction");
        yonder_picture_release(job,product);
    }
    fake_fetch_reset();fake_reset();free(png);
}

static void responsive_first_poll(void)
{
    size_t baseline=live;
    probe_page("<!doctype html><p>detached image</p><script>var i=new Image();"
               "i.onload=function(){};i.src='data:image/png,SIZED%2080x40';</script>",true);
    data_pool_open();responsive_serial_pool();
    os64_js_outcome_t outcome;
    check(yonder_scripts_step_connected(g.page.scripts,&outcome),"responsive poll: standalone new Image script runs");
    check(g.page.image_source_count==0,"responsive poll: no metadata getter or layout has discovered the detached image");
    check(!yonder_scripts_images_pending(g.page.scripts) && sizes_held()!=NULL,
          "responsive poll: the first pending probe submits the discovered image without another task or poll");
    data_pool_close();probe_drop();check(live==baseline,"responsive poll: pending detached request releases");
}

static void responsive_invalidation_cases(void)
{
    size_t baseline=live;
    sizes_open("<!doctype html><base id=base href='https://t.test/one/'><div id=other></div>"
        "<picture id=picture><source id=source srcset='a.png 1x'><img id=i src='fallback.png'></picture>","SIZED 80x40");
    const os64_html_node_t *node=probe_id("i");
    ImageSource *source=image_source(&g.page,node);
    check(source && !strcmp(source->url,"https://t.test/one/a.png"),"responsive invalidation: initial picture/base selection");
    responsive_set(probe_id("other"),"class","changed");
    size_t before=attempts;
    check(image_source(&g.page,node)==source && attempts==before,
          "responsive invalidation: unrelated attribute does not allocate, parse sizes or resolve a URL");
    responsive_set(node,"alt","description");before=attempts;
    image_sources_flush(&g.page);
    check(attempts==before,"responsive invalidation: alt text does not reselect the image");
    responsive_set(probe_id("source"),"srcset","b.png 1x");
    check(image_source(&g.page,node)==source && !strcmp(source->url,"https://t.test/one/b.png"),
          "responsive invalidation: preceding source attribute reselects its image");
    responsive_set(probe_id("base"),"href","https://t.test/two/");
    check(image_source(&g.page,node)==source && !strcmp(source->url,"https://t.test/two/b.png"),
          "responsive invalidation: base href re-resolves the image");
    check(os64_html_insert(g.page.way.doc,(os64_html_node_t *)probe_id("other"),(os64_html_node_t *)node,NULL)==OS64_HTML_OK,
          "responsive invalidation: image moves out of picture");
    check(image_source(&g.page,node)==source && !strcmp(source->url,"https://t.test/two/fallback.png"),
          "responsive invalidation: moving out of picture selects the fallback");
    os64_html_changes_limit(g.page.way.doc,0);
    responsive_set(node,"src","lost.png");
    check(image_source(&g.page,node)==source && !strcmp(source->url,"https://t.test/two/lost.png"),
          "responsive invalidation: lost mutation history conservatively reselects");
    sizes_close();check(live==baseline,"responsive invalidation: reader and node index release");

    char html[24000];size_t used=0;
    for(int i=0;i<256;i++)used+=(size_t)snprintf(html+used,sizeof(html)-used,
        "<img id=i%d src='data:image/png,SIZED%%2080x40'>",i);
    sizes_open(html,"RASTER");
    ImageSource *sources[256];
    for(int i=0;i<256;i++){char id[16];snprintf(id,sizeof(id),"i%d",i);sources[i]=image_source(&g.page,probe_id(id));}
    for(int i=255;i>=0;i--){char id[16];snprintf(id,sizeof(id),"i%d",i);
        check(sources[i] && image_source(&g.page,probe_id(id))==sources[i],"responsive index: growth preserves independent image identities");}
    sizes_close();check(live==baseline,"responsive index: grown table releases with its page");
}

/* THE LOOP'S EVERY-TURN CHECKS on a page that holds thousands of wrappers
 * (detached nodes a script keeps), two images that loaded (one a picture's)
 * and a canvas: once the loads are told, a quiet turn's checks visit no
 * record, however many the page holds; an image whose source changes, and
 * one whose picture's source changes (which only yonder sees: the script
 * never touched that source), is found and told, and the turns are quiet
 * again after; the canvas visit walks the one canvas. The provider's
 * answers here are yonder's own (canvas_source_answers). */
static void turn_check_damage(void *opaque,const os64_html_node_t *node,uint32_t w,uint32_t h,
                              const draw2d_damage_t *damage)
{ (void)opaque;(void)node;(void)w;(void)h;(void)damage; }
static uint64_t turn_check_quiet(int turns)
{
    uint64_t before=yonder_scripts_checks_visited(g.page.scripts);
    for(int t=0;t<turns;t++){(void)script_turn();(void)script_followup(true,false);}
    return yonder_scripts_checks_visited(g.page.scripts)-before;
}
static void responsive_turn_check_cases(void)
{
    probe_page("<!doctype html><img id=pic src='data:image/png,SIZED%2080x40'>"
        "<picture><source id=s srcset='data:image/png,SIZED%2060x30'><img id=pp src='data:image/png,SIZED%2010x10'></picture>"
        "<canvas id=c width=20 height=20></canvas><p id=out>waiting</p><p id=out2>waiting</p><p id=out3>waiting</p>"
        "<p id=trigger></p><p id=draw></p>"
        "<script>var held=[];for(var n=0;n<3000;n++)held.push(document.createElement('span'));"
        "var loads=0,i=document.getElementById('pic');document.getElementById('c').getContext('2d').fillRect(0,0,4,4);"
        "i.onload=function(){document.getElementById('out').textContent='loaded '+(++loads)+' '+i.naturalWidth;};"
        "var ploads=0,pp=document.getElementById('pp');"
        "pp.onload=function(){document.getElementById('out2').textContent='loaded '+(++ploads)+' '+pp.naturalWidth;};"
        "var inert=document.implementation.createHTMLDocument(''),late=inert.createElement('img');"
        "var lates=0;late.onload=function(){document.getElementById('out3').textContent='loaded '+late.naturalWidth+' '+(++lates);};"
        "late.src='data:image/png,SIZED%2050x25';"
        "new MutationObserver(function(){document.body.appendChild(late)}).observe(document.getElementById('trigger'),{attributes:true});"
        "var cv=document.getElementById('c');new MutationObserver(function(){cv.style.width='30px';"
        "cv.getContext('2d').fillRect({valueOf:function(){return cv.offsetWidth?8:8}},8,4,4)}).observe(document.getElementById('draw'),{attributes:true});"
        "</script>",true);
    // The pictures are asked for and held at the fixture's pool.
    data_pool_open();responsive_serial_pool();pictures_start(&g.page);
    // The fixture paints nothing: the drawn canvas's reset and damage wait
    // for a paint (its bitmap read, then acknowledged), so it is visited
    // after every rebuild until this stands in for one.
    (void)script_turn();
    uint64_t before=yonder_scripts_checks_visited(g.page.scripts);
    yonder_scripts_canvas_visit_damage(g.page.scripts,turn_check_damage,NULL);
    check(yonder_scripts_checks_visited(g.page.scripts)-before==1,"turn checks: the canvas visit walks the one drawn canvas");
    canvas_bitmap_t painted;
    check(yonder_scripts_canvas_bitmap(g.page.scripts,probe_id("c"),&painted),"turn checks: the canvas is painted");
    yonder_scripts_canvas_painted(g.page.scripts,probe_id("c"));
    // The turns go quiet while the images wait, and the arrivals alone
    // must move the answers to tell their loads.
    (void)turn_check_quiet(6);
    check(turn_check_quiet(10)==0 && probe_text_is("out","waiting") && probe_text_is("out2","waiting"),
          "turn checks: a quiet turn's checks visit no record of the thousands held, while the images wait");
    for(int t=0;t<12;t++){responsive_drain();script_turn();}
    check(probe_text_is("out","loaded 1 80") && probe_text_is("out2","loaded 1 60"),
          "turn checks: the images arrive and their loads are told");
    (void)turn_check_quiet(4);
    check(turn_check_quiet(10)==0,"turn checks: and the turns are quiet after");
    responsive_set(probe_id("pic"),"src","data:image/png,SIZED%2040x20");
    (void)turn_check_quiet(6);
    check(turn_check_quiet(10)==0 && probe_text_is("out","loaded 1 80"),
          "turn checks: a source changed waits for its picture, quietly");
    for(int t=0;t<8;t++){responsive_drain();script_turn();}
    check(probe_text_is("out","loaded 2 40"),"turn checks: a source changed is found and its load told");
    (void)turn_check_quiet(4);
    check(turn_check_quiet(10)==0,"turn checks: and the turns are quiet again after");
    responsive_set(probe_id("s"),"srcset","data:image/png,SIZED%2030x15");
    for(int t=0;t<12;t++){responsive_drain();script_turn();}
    check(probe_text_is("out2","loaded 2 30"),
          "turn checks: a picture's source changed, which only yonder sees, is found and its load told");
    (void)turn_check_quiet(4);
    check(turn_check_quiet(10)==0,"turn checks: and quiet again");
    // An image of a document made by script (createHTMLDocument), which no
    // window shows, is not asked for; inserted into the page it is, its
    // load told once, and the turns are quiet after.
    check(probe_text_is("out3","waiting"),"turn checks: an image of a script's document does not load there");
    responsive_set(probe_id("trigger"),"data-go","1");
    for(int t=0;t<12;t++){responsive_drain();script_turn();}
    check(probe_text_is("out3","loaded 50 1") && probe_id("trigger")->parent->last_child->tag==OS64_HTML_TAG_IMG,
          "turn checks: inserted into the page, it loads, told once");
    (void)turn_check_quiet(4);
    check(turn_check_quiet(10)==0,"turn checks: and quiet once more");
    // A drawing whose argument forces a layout: the layout's damage visit
    // runs before the rect is drawn, and the canvas, with nothing yet to
    // tell, leaves the list there. The drawing must put it back.
    responsive_set(probe_id("draw"),"data-go","1");
    (void)script_turn();
    before=yonder_scripts_checks_visited(g.page.scripts);
    yonder_scripts_canvas_visit_damage(g.page.scripts,turn_check_damage,NULL);
    check(yonder_scripts_checks_visited(g.page.scripts)-before==1,
          "turn checks: a canvas drawn after a layout its argument forced is visited");
    check(yonder_scripts_canvas_bitmap(g.page.scripts,probe_id("c"),&painted),"turn checks: and painted");
    yonder_scripts_canvas_painted(g.page.scripts,probe_id("c"));
    (void)turn_check_quiet(4);
    check(turn_check_quiet(10)==0,"turn checks: and quiet after the drawing");
    data_pool_close();probe_drop();
}

/* decode() on an image still loading settles after its load event, as its
 * own task: the page's order is load, then the promise. */
static void responsive_decode_case(void)
{
    probe_page("<!doctype html><p id=out>waiting</p><img id=i><script>"
        "var seen=[],i=document.getElementById('i');i.onload=function(){seen.push('load '+i.complete)};"
        "i.src='data:image/png,SIZED%2080x40';"
        "i.decode().then(function(){seen.push('decoded '+i.naturalWidth);"
        "document.getElementById('out').textContent=seen.join()},"
        "function(e){document.getElementById('out').textContent='rejected '+e.name});"
        "</script>",true);
    data_pool_open();responsive_serial_pool();script_turn();
    for(int t=0;t<8;t++){responsive_drain();script_turn();}
    check(probe_text_is("out","load true,decoded 80"),"responsive: decode settles after the image's load event");
    data_pool_close();probe_drop();
}

static void responsive_image_cases(void)
{
    responsive_decode_case();
    responsive_parser_cases();responsive_window_cases();responsive_mutation_cases();responsive_script_cases();
    responsive_turn_check_cases();
    responsive_gallery_case();responsive_cors_case();responsive_invalidation_cases();responsive_first_poll();
}
