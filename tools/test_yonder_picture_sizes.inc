/* Pictures kept at the size they are drawn (PICTURE_SIZES.md): the pure
 * rules in scale.c, the worker that reduces a decode, and the page that
 * asks, judges, resamples and draws. The fixture decoder's "SIZED <w>x<h>"
 * is the picture; the network is picture_http_bytes. */

static double sizes_min(double a, double b) { return a < b ? a : b; }
static double sizes_max(double a, double b) { return a > b ? a : b; }
static uint32_t sizes_round(double v) { return (uint32_t)(v + 0.5); }

static uint32_t sizes_ref_pixel(const uint32_t *src, uint32_t sw, uint32_t sh, uint32_t dw,
                                uint32_t dh, uint32_t ox, uint32_t oy)
{
    /* The definition, in doubles: every source pixel weighed by the area of
     * it under the output pixel, and by its alpha. */
    double x0 = (double)ox * sw / dw, x1 = (double)(ox + 1) * sw / dw;
    double y0 = (double)oy * sh / dh, y1 = (double)(oy + 1) * sh / dh;
    double a = 0, c[3] = {0, 0, 0}, area = 0;
    for (uint32_t y = (uint32_t)y0; y < sh && y < y1; y++)
        for (uint32_t x = (uint32_t)x0; x < sw && x < x1; x++) {
            double w = (sizes_min(x1, x + 1.0) - sizes_max(x0, x)) * (sizes_min(y1, y + 1.0) - sizes_max(y0, y));
            uint32_t p = src[(size_t)y * sw + x];
            double wa = w * (p >> 24);
            area += w;
            a += wa;
            c[0] += wa * ((p >> 16) & 0xff);
            c[1] += wa * ((p >> 8) & 0xff);
            c[2] += wa * (p & 0xff);
        }
    if (a == 0)
        return 0;
    return sizes_round(a / area) << 24 | sizes_round(c[0] / a) << 16 | sizes_round(c[1] / a) << 8 |
           sizes_round(c[2] / a);
}

static void sizes_pure_cases(void)
{
    uint32_t kw, kh;
    yonder_picture_kept_size(400, 200, 100, 50, &kw, &kh);
    check(kw == 100 && kh == 50, "sizes: a rectangle of the picture's shape is kept exactly");
    yonder_picture_kept_size(400, 200, 200, 50, &kw, &kh);
    check(kw == 200 && kh == 100, "sizes: the axis that asks more is met, the other keeps the shape");
    yonder_picture_kept_size(400, 200, 30, 90, &kw, &kh);
    check(kw == 180 && kh == 90, "sizes: and so on the other axis");
    yonder_picture_kept_size(400, 200, 401, 10, &kw, &kh);
    check(kw == 400 && kh == 200, "sizes: never past its own size");
    yonder_picture_kept_size(400, 200, 0, 50, &kw, &kh);
    check(kw == 400 && kh == 200, "sizes: no rectangle keeps it whole");
    yonder_picture_kept_size(1000, 1, 3, 3, &kw, &kh);
    check(kw == 1000 && kh == 1, "sizes: a strip met on its short axis stays whole");
    yonder_picture_kept_size(7, 3, 2, 1, &kw, &kh);
    check(kw == 3 && kh == 1, "sizes: the other axis rounds up");
    yonder_picture_kept_size(3, 7, 1, 2, &kw, &kh);
    check(kw == 1 && kh == 3, "sizes: and rounds up when it is the height");
    /* Asked again of its own answer, it answers no less: a picture kept at
     * what it said is never found smaller than it needs. */
    uint32_t seed = 12345, bad = 0;
    for (int i = 0; i < 20000; i++) {
        seed = seed * 1103515245u + 12345u;
        uint32_t nw = 1 + (seed >> 8) % 3000, nh = 1 + (seed >> 3) % 2000;
        seed = seed * 1103515245u + 12345u;
        uint32_t dw = 1 + (seed >> 8) % 3500, dh = 1 + (seed >> 3) % 2500, aw, ah;
        yonder_picture_kept_size(nw, nh, dw, dh, &kw, &kh);
        yonder_picture_kept_size(nw, nh, kw, kh, &aw, &ah);
        bad += aw < kw || ah < kh || kw > nw || kh > nh || kw == 0 || kh == 0 ||
               kw < (dw < nw ? dw : nw) || kh < (dh < nh ? dh : nh);
    }
    check(bad == 0, "sizes: the kept size covers what was asked, within the picture, and is stable asked of itself");

    /* The reduction against the definition, alpha included. */
    static const uint32_t shapes[][4] = {{8, 8, 4, 4}, {7, 5, 3, 2}, {13, 9, 13, 3}, {6, 6, 1, 1},
                                         {1, 9, 1, 4}, {9, 1, 2, 1}, {31, 17, 10, 6}, {5, 5, 5, 5}};
    for (size_t s = 0; s < sizeof(shapes) / sizeof(shapes[0]); s++) {
        uint32_t sw = shapes[s][0], sh = shapes[s][1], dw = shapes[s][2], dh = shapes[s][3];
        uint32_t *src = os64_malloc((size_t)sw * sh * 4), *dst = os64_malloc((size_t)dw * dh * 4);
        for (uint32_t i = 0; i < sw * sh; i++) {
            seed = seed * 1103515245u + 12345u;
            uint32_t a = (seed >> 24) % 4 == 0 ? 0 : (seed >> 16) & 0xff;
            src[i] = a << 24 | (seed & 0xffffff);
        }
        check(yonder_reduce_picture(src, sw, sh, dst, dw, dh), "sizes: a reduction runs");
        uint32_t off = 0;
        for (uint32_t y = 0; y < dh; y++)
            for (uint32_t x = 0; x < dw; x++) {
                uint32_t got = dst[y * dw + x], want = sizes_ref_pixel(src, sw, sh, dw, dh, x, y);
                for (int c = 0; c < 32; c += 8) {
                    int d = (int)((got >> c) & 0xff) - (int)((want >> c) & 0xff);
                    if (d > 1 || d < -1)
                        off++;
                }
            }
        check(off == 0, "sizes: each pixel the alpha-weighed average of the pixels under it");
        os64_free(src);
        os64_free(dst);
    }
    /* The comparison above allows one either way for the doubles' own error,
     * so the rounding is asked for with averages that are exact halves. */
    static const uint32_t halves[2][2] = {{0xff0a141e, 0xff0b151f}, {0x80282828, 0x81282828}};
    uint32_t half[2] = {0, 0};
    check(yonder_reduce_picture(halves[0], 2, 1, &half[0], 1, 1) && half[0] == 0xff0b151f,
          "sizes: a colour halfway between two is rounded up, in every channel");
    check(yonder_reduce_picture(halves[1], 2, 1, &half[1], 1, 1) && half[1] == 0x81282828,
          "sizes: and so is an alpha");
    uint32_t one = 0xff102030, out = 0xdeadbeef;
    check(!yonder_reduce_picture(&one, 1, 1, &out, 2, 1) && !yonder_reduce_picture(&one, 1, 1, &out, 0, 1) &&
          out == 0xdeadbeef, "sizes: a reduction that would grow, or to nothing, is refused untouched");
    uint32_t clear[4] = {0, 0, 0, 0};
    check(yonder_reduce_picture(clear, 2, 2, &out, 1, 1) && out == 0, "sizes: transparent stays transparent");
}

static yonder_picture_job_t *sizes_job(uint32_t cw, uint32_t ch)
{
    yonder_picture_job_t *job = os64_calloc(1, sizeof(*job));
    check(job != NULL, "sizes: job allocated");
    job->kind = YONDER_JOB_PICTURE;
    job->generation = g.page.identity;
    os64_strcopy(job->url, sizeof(job->url), "https://t.test/a.png");
    job->cover_w = cw;
    job->cover_h = ch;
    return job;
}

static void sizes_worker_cases(void)
{
    size_t baseline = live;
    picture_http_bytes = "SIZED 400x200"; picture_http_type = "image/png"; picture_http_status = 200;
    picture_http_failure = false;
    void *out = NULL;
    yonder_picture_job_t *job = sizes_job(100, 50);
    check(yonder_picture_run(job, NULL, NULL, &out) == 1, "sizes: a covered decode succeeds");
    yonder_picture_t *p = out;
    check(p && p->width == 400 && p->height == 200 && p->image.width == 100 && p->image.height == 50 &&
          p->cost == 100u * 50u * 4u, "sizes: the worker keeps the covering size, and says the natural one");
    check(p && (p->image.pixels[0] >> 24) == 0xff && (p->image.pixels[0] & 0xff) == 0x40,
          "sizes: the kept pixels are the picture's");
    check(p && p->fetched && p->served == WAY_SERVED_NETWORK && p->body_bytes == 13 &&
          p->decoded && p->reduced,
          "sizes: worker observations separate fetched entity bytes from retained pixels");
    yonder_picture_release(job, out);
    job = sizes_job(0, 0); out = NULL;
    (void)yonder_picture_run(job, NULL, NULL, &out); p = out;
    check(p && p->image.width == 400 && p->image.height == 200, "sizes: no rectangle keeps it whole");
    yonder_picture_release(job, out);
    job = sizes_job(800, 10); out = NULL;
    (void)yonder_picture_run(job, NULL, NULL, &out); p = out;
    check(p && p->image.width == 400 && p->image.height == 200, "sizes: a rectangle past it keeps it whole");
    yonder_picture_release(job, out);
    /* A Canvas source ignores display reduction, including a resample hint. */
    for (unsigned mode = 1; mode <= 3; mode++) {
        job = sizes_job(10, 5); out = NULL;
        job->canvas_request = mode;
        job->resample = true;
        job->data_url = copy_text("data:image/png,SIZED%20400x200");
        check(yonder_picture_run(job, NULL, NULL, &out) == 1, "sizes: Canvas source decoded");
        p = out;
        check(p && p->image.width == 400 && p->image.height == 200 && p->origin_clean,
              "sizes: Canvas retains natural-resolution pixels and data-image origin");
        yonder_picture_release(job, out);
    }
    /* An SVG asked to cover a rectangle is a document all the same. */
    picture_http_bytes = picture_svg_source; picture_http_type = "image/svg+xml";
    job = sizes_job(10, 5); job->svg_enabled = true; out = NULL;
    check(yonder_picture_run(job, NULL, NULL, &out) == 1 && ((yonder_picture_t *)out)->svg &&
          ((yonder_picture_t *)out)->width == 64, "sizes: an SVG keeps its document");
    yonder_picture_release(job, out);
    picture_http_bytes = "SIZED 400x200"; picture_http_type = "image/png";
    /* Every allocation cut: a picture all the same, whole or kept smaller,
     * or a failure, and nothing left behind; and a cancel before the
     * reduction keeps it whole. */
    job = sizes_job(100, 50); out = NULL;
    size_t before = attempts;
    (void)yonder_picture_run(job, NULL, NULL, &out);
    size_t allocations = attempts - before;
    yonder_picture_release(job, out);
    for (size_t i = 1; i <= allocations; i++) {
        job = sizes_job(100, 50); out = NULL;
        cut_arm(&engine_cut, attempts + i);
        int64_t v = yonder_picture_run(job, NULL, NULL, &out);
        cut_disarm(&engine_cut);
        p = out;
        check(v != 1 || (p && p->width == 400 && (p->image.width == 100 || p->image.width == 400) &&
                         p->cost == (size_t)p->image.width * p->image.height * 4u),
              "sizes: a cut allocation leaves a whole picture or a kept one, costed as it is");
        yonder_picture_release(job, out);
        check(live == baseline, "sizes: a cut allocation leaves nothing");
    }
    picture_http_bytes = NULL; picture_http_type = NULL;
    check(live == baseline, "sizes: the worker cases leave nothing behind");
}

/* The page side: one picture at a time in the fixture pool's slot. */
static void sizes_open(const char *html, const char *picture)
{
    probe_page(html, false);
    picture_http_bytes = picture; picture_http_type = "image/png"; picture_http_status = 200;
    picture_http_failure = false;
    fake_resolve=picture_resolve;
    pool_open = true; g.pool = (os64_work_pool_t *)&pool_fake; memset(&pool_work, 0, sizeof(pool_work));
}
static void sizes_close(void)
{
    if (pool_work.job != NULL) { pool_work.release(pool_work.job, NULL); memset(&pool_work, 0, sizeof(pool_work)); }
    pool_open = false; g.pool = NULL;
    if (g.page.diag != NULL) { yonder_diag_free(g.page.diag); g.page.diag = NULL; }
    probe_drop();
    picture_http_bytes = NULL; picture_http_type = NULL; picture_http_failure = false;
    fake_resolve=NULL;
}
static const yonder_picture_job_t *sizes_held(void)
{
    const yonder_picture_job_t *job = pool_work.job;
    return job != NULL && job->kind == YONDER_JOB_PICTURE ? job : NULL;
}
/* The job in the pool, run, arrived and fed after as reaped() does. */
static bool sizes_run(void)
{
    pictures_feed(&g.page);
    yonder_picture_job_t *job = pool_work.job;
    if (job == NULL || job->kind != YONDER_JOB_PICTURE) return false;
    memset(&pool_work, 0, sizeof(pool_work));
    void *out = NULL;
    int64_t v = yonder_picture_run(job, NULL, NULL, &out);
    picture_arrived(job, out);
    yonder_picture_release(job, out);
    pictures_feed(&g.page);
    return v == 1;
}
static void sizes_layout(uint32_t zoom)
{
    g.zoom = zoom;
    check(page_lay_out(&g.page, 800, 600, zoom, &g.page), "sizes: layout");
    css_pictures(&g.page);
}
static os64_gui_rect_t sizes_box(const char *id)
{
    const flow_box_t *b = flow_box_for(g.page.tree, probe_id(id));
    return b != NULL ? b->rect : (os64_gui_rect_t){0, 0, 0, 0};
}

static void sizes_page_cases(void)
{
    /* A box layout has fixed: asked for at its size from the start. */
    sizes_open("<!doctype html><style>body{margin:0}img{display:block}</style>"
               "<img id=pic src='https://t.test/a.png' width=100 height=50>", "SIZED 400x200");
    pictures_start(&g.page);
    const yonder_picture_job_t *job = sizes_held();
    check(job && job->cover_w == 100 && job->cover_h == 50 && !job->resample,
          "sizes: a fixed box asks to be covered from the first ask");
    check(sizes_run() && g.page.pics[0].width == 400 && g.page.pics[0].image.width == 100 &&
          g.page.kept_bytes == 100u * 50u * 4u + 13, "sizes: and arrives at that size, its own size kept apart");
    sizes_layout(1000);
    check(g.page.resample_owed == 0 && sizes_held() == NULL, "sizes: a picture kept at its need is left alone");
    sizes_close();

    /* Two fixed boxes: the first ask covers the larger, whichever the page
     * names last. */
    sizes_open("<!doctype html><style>body{margin:0}img{display:block}</style>"
               "<img src='https://t.test/a.png' width=200 height=100>"
               "<img src='https://t.test/a.png' width=100 height=50>", "SIZED 400x200");
    pictures_start(&g.page);
    job = sizes_held();
    check(g.page.npics == 1 && job && job->cover_w == 200 && job->cover_h == 100,
          "sizes: two fixed boxes are asked for at the larger");
    sizes_close();

    /* A fixed box beside one that waits on the picture: the waiting box may
     * need every pixel, so the fixed one's size is not asked for. */
    sizes_open("<!doctype html><style>body{margin:0}img{display:block}</style>"
               "<img src='https://t.test/a.png' width=100 height=50>"
               "<img src='https://t.test/a.png'>", "SIZED 400x200");
    pictures_start(&g.page);
    job = sizes_held();
    check(g.page.npics == 1 && job && job->cover_w == 0 && job->cover_h == 0,
          "sizes: one box that waits on the picture asks for it whole, whatever the others fix");
    sizes_close();

    /* A background at its own size tiles by the picture's natural size, not
     * by the smaller pixels an earlier use had it kept at: it is drawn, and
     * so needed, whole. */
    sizes_open("<!doctype html><style>body{margin:0}img{display:block}"
               "div{width:400px;height:200px;background:url(https://t.test/a.png) no-repeat}</style>"
               "<img src='https://t.test/a.png' width=100 height=50><div></div>", "SIZED 400x200");
    pictures_start(&g.page);
    check(sizes_run() && g.page.npics == 1 && g.page.pics[0].image.width == 100,
          "sizes: a fixed box has it kept small before a background is laid out");
    sizes_layout(1000);
    job = sizes_held();
    check(job && job->resample && job->cover_w == 400 && job->cover_h == 200,
          "sizes: a background at its own size needs the picture's own size, not the kept one");
    sizes_close();

    sizes_open("<!doctype html><p>Canvas source</p>", "SIZED 400x200");
    int32_t canvas_index = picture_for_mode(&g.page, "data:image/png,SIZED%20400x200", 1);
    pictures_feed(&g.page);
    job = sizes_held();
    check(canvas_index >= 0 && job && job->canvas_request == 1,
          "sizes: shared submission preserves Canvas request mode");
    check(sizes_run() && g.page.pics[canvas_index].origin_clean &&
          g.page.pics[canvas_index].image.width == 400,
          "sizes: Canvas catalog receives full-size origin-clean pixels");
    sizes_close();

    /* A box that waits on the picture: asked for whole, then judged. */
    sizes_open("<!doctype html><style>body{margin:0}img{display:block;width:100px}</style>"
               "<img id=pic src='https://t.test/a.png'>", "SIZED 400x200");
    g.page.diag = diag_new_claimed("http://s.test/", 1);
    pictures_start(&g.page);
    job = sizes_held();
    check(job && job->cover_w == 0 && job->cover_h == 0, "sizes: a box that waits on the picture asks for it whole");
    check(sizes_run() && g.page.pics[0].image.width == 400, "sizes: and it arrives whole");
    sizes_layout(1000);
    os64_gui_rect_t was = sizes_box("pic");
    job = sizes_held();
    check(was.w == 100 && was.h == 50 && job && job->resample && job->cover_w == 100 && job->cover_h == 50,
          "sizes: drawn at a quarter, it is asked for again at the size drawn");
    size_t held = live;
    check(sizes_run() && g.page.pics[0].image.width == 100 && g.page.pics[0].image.height == 50 &&
          g.page.pics[0].width == 400 && g.page.kept_bytes == 20013 && g.page.pics[0].cost == 20013,
          "sizes: early full arrival reduces to the display raster plus encoded reconstruction");
    check(!g.page.pics[0].full && g.page.pics[0].encoded, "sizes: reduction releases the unborrowed full raster and retains exact bytes");
    sizes_layout(1000);
    os64_gui_rect_t now = sizes_box("pic");
    check(now.x == was.x && now.y == was.y && now.w == was.w && now.h == was.h && g.page.resample_owed == 0,
          "sizes: the page lays out the same, and asks nothing more");
    uint32_t *px = stand_in_shot();
    check((px[25 * 800 + 50] & 0xff) == 0x40 && (px[25 * 800 + 50] >> 24) == 0xff,
          "sizes: the kept picture is what is painted");
    os64_free(px);
    diag_observe(&g.page, "when the page was left");
    char text[4096];
    yonder_diag_render(g.page.diag, text, sizeof(text));
    check(strstr(text, "picture sizes: 1 kept at the size they are drawn, 292 KiB less than whole") != NULL,
          "sizes: the record says what was kept smaller and what it spared");
    /* Zoomed in: asked for again bigger; out again: smaller. */
    sizes_layout(2000);
    job = sizes_held();
    check(job && job->resample && job->cover_w == 200 && job->cover_h == 100, "sizes: drawn bigger, it grows");
    check(sizes_run() && g.page.pics[0].image.width == 200, "sizes: to the size drawn");
    sizes_layout(1000);
    job = sizes_held();
    check(job && job->cover_w == 100, "sizes: and shrinks back when the zoom does");
    /* Left with a resample out: cancelled, its job and address released. */
    held = live;
    pictures_leave(&g.page);
    check(pool_work.job == NULL && !g.page.pics[0].resampling && live < held && g.page.in_flight == 0,
          "sizes: leaving the page cancels a resample through its release");
    sizes_close();

    /* Twice the area and not less: 282 pixels wide shrinks, 283 does not. */
    sizes_open("<!doctype html><style>body{margin:0}img{display:block;width:283px}</style>"
               "<img id=pic src='https://t.test/a.png'>", "SIZED 400x200");
    pictures_start(&g.page);
    check(sizes_run(), "sizes: whole at 283");
    sizes_layout(1000);
    /* The auto height is 141.5, laid out as 142, and that axis asks more. */
    check(sizes_held() == NULL && g.page.pics[0].need_w == 284 && g.page.pics[0].need_h == 142,
          "sizes: under twice the area, it is kept as it is");
    sizes_close();
    sizes_open("<!doctype html><style>body{margin:0}img{display:block;width:282px}</style>"
               "<img id=pic src='https://t.test/a.png'>", "SIZED 400x200");
    pictures_start(&g.page);
    check(sizes_run(), "sizes: whole at 282");
    sizes_layout(1000);
    job = sizes_held();
    check(job && job->resample && job->cover_w == 282 && job->cover_h == 141, "sizes: at twice the area it shrinks");
    sizes_close();

    /* A resample that fails keeps the picture, says so, and is not asked
     * for again at that size. */
    sizes_open("<!doctype html><style>body{margin:0}img{display:block;width:100px}</style>"
               "<img id=pic src='https://t.test/a.png'>", "SIZED 400x200");
    g.page.diag = diag_new_claimed("http://s.test/", 2);
    pictures_start(&g.page);
    check(sizes_run(), "sizes: whole first");
    sizes_layout(1000);
    cut_arm(&engine_cut, attempts+1);
    bool refused_run=sizes_run();cut_disarm(&engine_cut);
    check(!refused_run && g.page.pics[0].image.width == 400 && g.page.pics[0].state == PIC_SHOWN &&
          sizes_held() == NULL, "sizes: a failed resample keeps the picture, and does not ask again at once");
    sizes_layout(1000);
    check(sizes_held() == NULL, "sizes: nor at the next layout, the need unchanged");
    yonder_diag_render(g.page.diag, text, sizeof(text));
    check(strstr(text, "could not be had again at the size it is drawn") != NULL && strstr(text, "FAILED") == NULL,
          "sizes: on the record as a fact, not a failure");
    picture_http_failure = false;
    sizes_layout(2000);
    check(sizes_held() != NULL, "sizes: a new need asks again");
    sizes_close();

    /* Past the memory kept whole: asked for again at the size drawn. */
    sizes_open("<!doctype html><style>body{margin:0}img{display:block;width:100px}</style>"
               "<img id=pic src='https://t.test/a.png'>", "SIZED 400x200");
    g.page.diag = diag_new_claimed("http://s.test/", 3);
    pictures_start(&g.page);
    g.page.kept_bytes = PICTURES_KEPT_MAX - 30000;
    check(sizes_run() && g.page.pics[0].state == PIC_NOT_KEPT && g.page.not_kept == 1 &&
          g.page.pics[0].width == 400 && g.pictures_moved, "sizes: past the memory whole, its size is kept");
    sizes_layout(1000);
    check(sizes_box("pic").h == 50, "sizes: its frame is laid out at its size");
    job = sizes_held();
    check(job && job->resample && job->cover_w == 100, "sizes: and it is asked for at the size drawn");
    check(sizes_run() && g.page.pics[0].state == PIC_SHOWN && g.page.not_kept == 0 &&
          g.page.kept_bytes == PICTURES_KEPT_MAX - 30000 + 20013, "sizes: which fits, and is shown");
    yonder_diag_render(g.page.diag, text, sizeof(text));
    check(strstr(text, "kept at the size it is drawn: whole, it was past the memory kept") != NULL,
          "sizes: the record says so");
    g.page.kept_bytes = 0;
    sizes_close();

    /* Two uses: the larger need wins. */
    sizes_open("<!doctype html><style>body{margin:0}img{display:block;width:100px}"
               "div{width:300px;height:150px;background-image:url(https://t.test/a.png);"
               "background-size:200px 100px}</style><img src='https://t.test/a.png'><div></div>",
               "SIZED 400x200");
    pictures_start(&g.page);
    check(sizes_run(), "sizes: two uses, one picture");
    sizes_layout(1000);
    job = sizes_held();
    check(g.page.npics == 1 && job && job->cover_w == 200 && job->cover_h == 100,
          "sizes: kept at the larger of its uses");
    sizes_close();
    /* The larger use walked first: the smaller one after it takes nothing
     * away. */
    sizes_open("<!doctype html><style>body{margin:0}img{display:block;width:100px}"
               "div{width:300px;height:150px;background-image:url(https://t.test/a.png);"
               "background-size:200px 100px}</style><div></div><img src='https://t.test/a.png'>",
               "SIZED 400x200");
    pictures_start(&g.page);
    check(sizes_run(), "sizes: two uses, the larger first");
    sizes_layout(1000);
    job = sizes_held();
    check(g.page.npics == 1 && job && job->cover_w == 200 && job->cover_h == 100,
          "sizes: and the larger still wins");
    sizes_close();

    /* A resample owed while the pool has no place for it, and a zoom that
     * needs the picture whole before one is free: nothing is owed now, so
     * nothing is asked for when the place comes. */
    sizes_open("<!doctype html><style>body{margin:0}img{display:block;width:100px}</style>"
               "<img src='https://t.test/a.png'>", "SIZED 400x200");
    pictures_start(&g.page);
    check(sizes_run(), "sizes: whole, for a resample that waits");
    g.page.in_flight = PICTURES_AT_ONCE;
    sizes_layout(1000);
    check(sizes_held() == NULL && g.page.resample_owed == 1, "sizes: with every place taken, the resample waits");
    sizes_layout(4000);
    check(g.page.resample_owed == 0 && !g.page.pics[0].resample_owed,
          "sizes: drawn whole again, the resample it waited for is withdrawn");
    g.page.in_flight = 0;
    pictures_feed(&g.page);
    check(sizes_held() == NULL && g.page.pics[0].image.width == 400, "sizes: and is not asked for later");
    sizes_close();

    /* The canvas's picture is drawn in the ROOT's origin box. */
    sizes_open("<!doctype html><style>html{margin:0}body{margin:100px;height:50px;"
               "background:url(https://t.test/a.png) no-repeat;background-size:100% 100%}</style>",
               "SIZED 1600x800");
    pictures_start(&g.page);
    sizes_layout(1000);
    check(sizes_run(), "sizes: the canvas's picture arrives");
    sizes_layout(1000);
    job = sizes_held();
    const flow_box_t *root = flow_root(g.page.tree);
    uint32_t kw, kh;
    yonder_picture_kept_size(1600, 800, (uint32_t)root->rect.w, (uint32_t)root->rect.h, &kw, &kh);
    check(job && job->cover_w == kw && job->cover_h == kh && kw == 800,
          "sizes: the canvas's picture is kept at the root's origin box, not the body's");
    sizes_close();

    /* A mask's picture is sent for and kept at the size it is drawn, as a
     * background's is (MASKS.md § 6); a reference to an SVG <mask> is no
     * picture to send for (§ 8). */
    sizes_open("<!doctype html><style>body{margin:0}div{width:300px;height:150px;"
               "mask:url(https://t.test/a.png) no-repeat;mask-size:200px 100px}"
               "p{mask:url(#m)}</style><div></div><p>x</p>",
               "SIZED 400x200");
    pictures_start(&g.page);
    sizes_layout(1000);
    check(sizes_run(), "sizes: a mask's picture arrives");
    sizes_layout(1000);
    job = sizes_held();
    check(g.page.npics == 1 && job && job->cover_w == 200 && job->cover_h == 100,
          "sizes: a mask's picture is kept at the size it is drawn, and a reference is none");
    sizes_close();

    /* An SVG is drawn from its document: never resampled. */
    sizes_open("<!doctype html><style>body{margin:0}img{display:block;width:16px}</style>"
               "<img src='https://t.test/a.svg'>", picture_svg_source);
    picture_http_type = "image/svg+xml";
    pictures_start(&g.page);
    check(sizes_run() && g.page.pics[0].kind == YONDER_PICTURE_SVG, "sizes: the SVG arrives");
    sizes_layout(1000);
    check(sizes_held() == NULL && g.page.resample_owed == 0, "sizes: an SVG is not resampled");
    check(g.page.pics[0].need_w == 0 && g.page.pics[0].need_h == 0,
          "sizes: the size an SVG is drawn at is never recorded as a size to keep");
    sizes_close();

    /* No memory to ask for a resample: a fact, the picture as it was, and
     * the same need is not retried. */
    sizes_open("<!doctype html><style>body{margin:0}img{display:block;width:100px}</style>"
               "<img id=pic src='https://t.test/a.png'>", "SIZED 400x200");
    pictures_start(&g.page);
    check(sizes_run(), "sizes: whole, again");
    check(page_lay_out(&g.page, 800, 600, 1000, &g.page), "sizes: laid out");
    size_t at = live;
    cut_arm(&engine_cut, attempts + 1);          /* the resample's job, the walk's first ask */
    css_pictures(&g.page);
    cut_disarm(&engine_cut);
    check(g.page.pics[0].image.width == 400 && !g.page.pics[0].resampling && g.page.resample_owed == 0 &&
          sizes_held() == NULL && live == at, "sizes: a resample with no memory to ask is not asked, nothing held");
    sizes_layout(1000);
    check(sizes_held() == NULL && g.page.resample_owed == 0, "sizes: repeated judgement does not retry a refused submission");
    sizes_layout(2000);
    check(sizes_held() != NULL, "sizes: a different need permits resample submission again");
    sizes_close();

    /* Codex #444 rd1: a picture behind a box arrives moving nothing, and
     * is judged all the same, with no layout (pictures_settle); its
     * resample, a kept size already, comes back exactly that size and is
     * not asked for again (7x3 drawn 2x1: the need 3x1 worked out again
     * would be 3x2, still twice it, forever); and an --exit-when-loaded
     * run is not settled while it is out. */
    sizes_open("<!doctype html><style>body{margin:0}div{width:2px;height:1px;"
               "background:url(https://t.test/a.png) no-repeat;background-size:2px 1px}</style><div></div>",
               "SIZED 7x3");
    pictures_start(&g.page);
    sizes_layout(1000);
    job = sizes_held();
    check(job && !job->resample && job->cover_w == 0, "sizes: a picture behind a box is asked for whole");
    check(sizes_run() && g.page.pics[0].image.width == 7 && !g.pictures_moved && g.pictures_judge_owed,
          "sizes: it arrives whole, moving nothing, owed a judgement");
    pictures_settle();
    job = sizes_held();
    check(!g.pictures_judge_owed && job && job->resample && job->cover_w == 3 && job->cover_h == 1,
          "sizes: judged with no layout, it is asked for at the size drawn");
    check(g.page.waiting == 0 && !exit_settled(), "sizes: a run waiting to leave waits for the resample");
    check(sizes_run() && g.page.pics[0].image.width == 3 && g.page.pics[0].image.height == 1,
          "sizes: the resample is the kept size asked for, not worked out again");
    check(sizes_held() == NULL && g.page.resample_owed == 0 && g.page.in_flight == 0,
          "sizes: and nothing more is asked");
    /* A resample that comes back no different changes nothing, and is not
     * asked for at that need again, whatever sent it. */
    uint32_t *kept_px = g.page.pics[0].image.pixels;
    yonder_picture_job_t *same = sizes_job(3, 1);
    same->resample = true;
    void *same_out = NULL;
    (void)yonder_picture_run(same, NULL, NULL, &same_out);
    g.page.pics[0].resampling = true;
    g.page.in_flight++;
    g.page.pics[0].need_w = 3;
    g.page.pics[0].need_h = 1;
    picture_arrived(same, same_out);
    yonder_picture_release(same, same_out);
    check(g.page.pics[0].image.pixels == kept_px && g.page.pics[0].refused_w == 3 &&
          g.page.pics[0].refused_h == 1 && g.page.resample_owed == 0 && g.page.in_flight == 0,
          "sizes: a resample no different from what is kept is not asked for again");
    sizes_close();

    /* Drawn pixelated: its pixels kept hard by the painter, so kept whole. */
    sizes_open("<!doctype html><style>body{margin:0}img{display:block;image-rendering:pixelated}</style>"
               "<img id=pic src='https://t.test/a.png' width=100 height=50>", "SIZED 400x200");
    pictures_start(&g.page);
    job = sizes_held();
    check(job && job->cover_w == 0 && job->cover_h == 0, "sizes: a pixelated box asks for it whole");
    check(sizes_run() && g.page.pics[0].image.width == 400, "sizes: and it arrives whole");
    sizes_layout(1000);
    check(sizes_held() == NULL && g.page.resample_owed == 0 && g.page.pics[0].need_w == 400,
          "sizes: and is never kept smaller");
    sizes_close();

    /* Codex #444 rd2: a refusal lasts while its need does; a zoom away and
     * back asks again. */
    sizes_open("<!doctype html><style>body{margin:0}img{display:block;width:100px}</style>"
               "<img id=pic src='https://t.test/a.png'>", "SIZED 400x200");
    pictures_start(&g.page);
    check(sizes_run(), "sizes: whole, for the refusal");
    sizes_layout(1000);
    cut_arm(&engine_cut, attempts+1);
    bool refused_again=sizes_run();cut_disarm(&engine_cut);
    check(!refused_again && g.page.pics[0].refused_w == 100, "sizes: refused at 100 x 50");
    picture_http_failure = false;
    sizes_layout(1500);
    job = sizes_held();
    check(job && job->cover_w == 150 && sizes_run() && g.page.pics[0].image.width == 150 &&
          g.page.pics[0].refused_w == 0, "sizes: another need lets the refusal go");
    sizes_layout(1000);
    job = sizes_held();
    check(job && job->resample && job->cover_w == 100, "sizes: and back at the refused need, it is asked again");
    sizes_close();

    /* Codex #444 rd2: the record's line stays true when a zoom grows every
     * picture back whole. */
    sizes_open("<!doctype html><style>body{margin:0}img{display:block;width:100px}</style>"
               "<img id=pic src='https://t.test/a.png'>", "SIZED 400x200");
    g.page.diag = diag_new_claimed("http://s.test/", 4);
    pictures_start(&g.page);
    check(sizes_run(), "sizes: whole, for the record");
    sizes_layout(1000);
    check(sizes_run() && g.page.pics[0].image.width == 100, "sizes: kept smaller");
    diag_observe(&g.page, "when its pictures and fonts were in");
    sizes_layout(4000);
    check(sizes_run() && g.page.pics[0].image.width == 400, "sizes: zoomed in, grown back whole");
    diag_observe(&g.page, "when the page was left");
    yonder_diag_render(g.page.diag, text, sizeof(text));
    check(strstr(text, "picture sizes: 0 kept at the size they are drawn, 0 KiB less than whole") != NULL &&
          strstr(text, "picture sizes: 1 kept") == NULL, "sizes: the record says none are kept smaller now");
    sizes_close();
}

static char *memory_fixture_read(const char *name, size_t *length)
{
    char path[256];
    snprintf(path, sizeof(path), "tools/pages/%s", name);
    FILE *f = fopen(path, "rb");
    check(f != NULL, "image fixture: source opens");
    if (!f) return NULL;
    char *bytes = malloc(128 * 1024 + 1);
    if (!bytes) { fclose(f); return NULL; }
    *length = fread(bytes, 1, 128 * 1024, f);
    check(feof(f) && !ferror(f), "image fixture: source fits and reads whole");
    fclose(f);
    bytes[*length] = '\0';
    return bytes;
}

static void picture_memory_pages(void)
{
    size_t length;
    char *png = memory_fixture_read("image-memory.png", &length);
    if (!png) return;
    char *base64 = data_b64(png, length);
    free(png);
    check(base64 != NULL, "image fixture: data transport allocated");
    if (!base64) return;
    const char *modes[] = {"untouched", "metadata", "canvas", "late-layout"};
    for (unsigned m = 0; m < 4; m++) {
        char name[128];
        snprintf(name, sizeof(name), "image-memory-%s.html", modes[m]);
        char *source = memory_fixture_read(name, &length);
        if (!source) continue;
        char *at = strstr(source, "image-memory.png");
        check(at != NULL, "image fixture: source names the PNG");
        if (!at) { free(source); continue; }
        size_t cap = length + strlen(base64) + 64;
        char *html = malloc(cap);
        if (!html) { free(source); continue; }
        /* The same bytes over a data URL avoid the harness's text-only
         * HTTP transport. Production libpng still decodes the actual PNG. */
        snprintf(html, cap, "%.*sdata:image/png;base64,%s%s", (int)(at - source), source,
                 base64, at + strlen("image-memory.png"));
        probe_page(html, true);
        free(source); free(html);
        pool_open = true; g.pool = (os64_work_pool_t *)&pool_fake;
        memset(&pool_work, 0, sizeof(pool_work));
        pictures_start(&g.page);
        for (unsigned turn = 0; turn < 8; turn++) {
            script_turn();
            while (sizes_run()) {}
        }
        check(m == 0 ? probe_text_is("result", "The image is displayed; no script accesses it.") :
              m == 1 ? probe_text_is("result", "PASS: natural size 1920 x 1080") :
              m == 2 ? probe_text_is("result", "PASS: one draw in onload, immediate blue readback.") :
                       probe_text_is("result", "PASS: late layout is 160 x 90; natural size is 1920 x 1080."),
              "image fixture: delivered page completes its real script and one-shot readback");
        PictureMemory memory = picture_memory(&g.page);
        check(memory.display == 57600 && memory.native == (m == 2 ? 8294400u : 0u) &&
              memory.metadata_only == 0 && memory.encoded == 0,
              "image fixture: data URL supplies reconstruction without a body copy; only a draw promotes full pixels");
        printf("image fixture %s: display=%lu native=%lu metadata_only=%lu bytes\n", modes[m],
               (unsigned long)memory.display, (unsigned long)memory.native,
               (unsigned long)memory.metadata_only);
        sizes_close();
    }
    os64_free(base64);
}

static void picture_memory_baseline(void)
{
    sizes_open("<!doctype html><img id=pic src='data:image/png,SIZED%20400x200' width=100 height=50>",
               "SIZED 400x200");
    g.page.modern = true;
    pictures_start(&g.page);
    check(sizes_run(), "image baseline: display arrives");
    PictureMemory before = picture_memory(&g.page);
    check(before.display == 20000 && before.native == 0,
          "image baseline: untouched thumbnail has only its reduced raster");
    os64_dom_image_view_t view;
    const os64_html_node_t *node = probe_id("pic");
    check(canvas_source(g.page.way.doc, node, false, &view) == OS64_DOM_IMAGE_READY,
          "image ownership: metadata immediately uses the completed display request");
    check(!sizes_run(), "image ownership: metadata submits no worker request");
    check(canvas_source(g.page.way.doc, node, false, &view) == OS64_DOM_IMAGE_READY &&
          view.surface.width == 400 && view.surface.height == 200,
          "image baseline: metadata reports natural dimensions");
    canvas_source_release(g.page.way.doc, &view);
    PictureMemory after = picture_memory(&g.page);
    check(after.display == 20000 && after.native == 0 && after.metadata_only == 0 && after.encoded == 0 &&
          after.native_with_display_url == 0 &&
          after.display + after.native + after.encoded + after.sequence + after.svg == g.page.kept_bytes &&
          g.page.picture_kept_peak == g.page.kept_bytes,
          "image ownership: metadata needs no duplicate full raster and the ledger reconciles");
    check(g.page.picture_jobs == 1 && g.page.picture_decodes == 1 && g.page.picture_reductions == 1 &&
          g.page.picture_network == 0 && g.page.picture_network_bytes == 0,
          "image ownership: one data decode, one reduction, no metadata decode or network");
    printf("image baseline: display=%lu native=%lu metadata_only=%lu retained=%lu peak=%lu bytes\n",
           (unsigned long)after.display, (unsigned long)after.native, (unsigned long)after.metadata_only,
           (unsigned long)g.page.kept_bytes, (unsigned long)g.page.picture_kept_peak);
    check(canvas_source(g.page.way.doc, node, true, &view) == OS64_DOM_IMAGE_READY,
          "image baseline: pixel acquisition lends the same native raster");
    canvas_source_release(g.page.way.doc, &view);
    after = picture_memory(&g.page);
    check(after.metadata_only == 0 && after.native == 320000 &&
          g.page.image_metadata_reads == 2 && g.page.image_pixel_reads == 1,
          "image ownership: pixel use synchronously promotes the full raster");
    sizes_close();
}

static void picture_sizes_cases(void)
{
    sizes_pure_cases();
    sizes_worker_cases();
    sizes_page_cases();
}
