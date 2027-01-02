/* A CANVAS THAT TAKES A PAGE'S VIDEO, IN YONDER (IMAGE_BITMAP.md § Slice 3):
 * the pick made for it, the box told of a picture it moved, the plane left
 * to its show thread, the kept picture's end on a page with nothing else to
 * do, and a refusal on the page's record. What the two functions answer is
 * libdom's (test_dom_video_picture.inc) and what the player gives is
 * libmedia's (test_media_player_fed_host.c); the player here is
 * `fake_picture` (test_yonder_scripts_host.c). */

#define VPIC_DRAW "x.drawImage(v,0,0);out.textContent=String(x.getImageData(9,9,1,1).data[0]/8)"
static void vpic_page(uint32_t last) {
    fake_picture=(__typeof__(fake_picture)){.on=true,.last=last};
    fake_media_on=true;
    fake_media_opens=0;
    fpic_page("<!doctype html><p id=out>-</p><video id=v width=320 height=180 muted src=clip.mp4></video>"
              "<script>var v=document.getElementById('v'),out=document.getElementById('out'),"
              "x=document.createElement('canvas').getContext('2d')</script>");
    for (int i=0;i<4;i++) { now_ms+=20; fpic_settle(); (void)media_turn(); }
    fpic_settle();
    check(fake_media_opens==1 && s_videos[0].node!=NULL && frames_js("out.textContent=v.videoWidth+'x'+v.videoHeight") &&
          probe_text_is("out","64x48"),"video picture: a page's video has a picture's size");
    fake_picture.frames=fake_picture.stills=fake_picture.rests=0;
    fake_picture.number=0;
}
static void vpic_drop(void) {
    fpic_drop();
    fake_media_on=false;
    fake_picture=(__typeof__(fake_picture)){0};
    os64_memset(&s_videos[0],0,sizeof(s_videos[0]));
}

static void video_picture_cases(void)
{
    Video *v=&s_videos[0];
    vpic_page(3);
    uint64_t pictures=s_cost.video_pictures;
    check(frames_js(VPIC_DRAW) && probe_text_is("out","3"),"video picture: drawn, the one picked at the call");
    check(v->frame.serial==3 && v->frame.pixels==fake_picture_pixels && s_cost.video_pictures>pictures,
          "video picture: the box has the picture the canvas moved on to");
    int64_t now=os64_micros(),period=s_frames.period_us>0?(int64_t)s_frames.period_us:16667;
    check(fake_picture.period==period && fake_picture.blank==(int64_t)frame_plan_next_blank_us(&s_frames,(uint64_t)now),
          "video picture: picked for the next blank of the display");
    int stills=fake_picture.stills;
    pictures=s_cost.video_pictures;
    check(frames_js(VPIC_DRAW) && fake_picture.stills==stills && s_cost.video_pictures==pictures,
          "video picture: drawn again, converted once and the box not marked");

    /* One picture a task, and one look for it, however many copies. */
    fake_picture.last=4;
    int frames=fake_picture.frames;
    check(frames_js("x.drawImage(v,0,0);x.drawImage(v,0,0);x.drawImage(v,0,0)") && fake_picture.frames==frames+2 &&
          fake_picture.stills==stills+1,"video picture: three copies in a task, picked once");

    /* While the plane is on, its show thread picks. */
    frames=fake_picture.frames;
    fake_picture.last=9;
    int plane=v->plane_state;
    v->plane_state=OS64_MEDIA_PLANE_ON;
    check(frames_js(VPIC_DRAW) && fake_picture.frames==frames && probe_text_is("out","4"),
          "video picture: on its plane, nothing is picked for it");
    v->plane_state=plane;
    /* A video past the slots yonder draws is lent all the same. */
    Video was=*v;
    os64_memset(v,0,sizeof(*v));
    check(frames_js(VPIC_DRAW) && probe_text_is("out","6") && v->node==NULL && v->frame.serial==0,
          "video picture: one with no slot of yonder's is picked and lent");
    *v=was;

    /* Kept five seconds after the last ask, then let go by the media turn. */
    now_ms+=700;
    check(frames_js(VPIC_DRAW),"video picture: drawn a last time");
    (void)media_turn();
    check(yonder_scripts_media_next(g.page.scripts)==yonder_now_ms()+5000,
          "video picture: its end is owed a turn, five seconds on");
    now_ms+=4999;
    (void)media_turn();
    check(fake_picture.rests==0,"video picture: kept until then");
    now_ms+=1;
    (void)media_turn();
    check(fake_picture.rests==1 && yonder_scripts_media_next(g.page.scripts)==UINT64_MAX,
          "video picture: then let go, with the converter, and nothing more owed");
    /* The loop of an idle page: it sleeps till the moment the schedule hands
     * the ticker, takes its media turn, and schedules again. */
    check(frames_js(VPIC_DRAW),"video picture: taken again by a page that then goes idle");
    (void)media_turn();
    uint64_t taken=yonder_now_ms();
    for (int pass=0;pass<100 && fake_picture.rests==1;pass++) {
        pictures_schedule();
        if (ticker_due==YONDER_NEVER || ticker_due>taken+60000) break;
        if (ticker_due>now_ms) now_ms=ticker_due;
        (void)media_turn();
    }
    check(fake_picture.rests==2 && yonder_now_ms()==taken+5000,
          "video picture: an idle page's loop wakes to let it go, five seconds on");

    fake_picture.tainted=true;
    check(frames_js("x.canvas.width=64;x.drawImage(v,0,0);try{x.getImageData(0,0,1,1);out.textContent='read'}"
                    "catch(e){out.textContent=e.name}") && probe_text_is("out","SecurityError"),
          "video picture: what the session says may not be read taints the canvas");
    fake_picture.tainted=false;

    /* Refused for a reason of this browser's: the record says which video,
     * its size and why, once. */
    fake_picture.refused=true;
    check(frames_js("x.canvas.width=64;x.drawImage(v,0,0);x.drawImage(v,0,0);out.textContent='a'+x.getImageData(9,9,1,1).data[3];"
                    "createImageBitmap(v).catch(function(e){out.textContent+=e.name})"),"video picture: refused");
    fpic_settle();
    check(probe_text_is("out","a0InvalidStateError"),"video picture: nothing is drawn, and no bitmap made");
    static char record[16384];
    yonder_diag_render(g.page.diag,record,sizeof(record));
    const char *told=strstr(record,"video picture: video 1, for a canvas: 64x48: no memory to convert it");
    check(told!=NULL && strstr(told+1,"video picture: ")==NULL,"video picture: the record says so, once");
    vpic_drop();
}
