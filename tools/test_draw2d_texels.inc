#include "../userland/libdraw2d/paint_internal.h"

/* Keep expected sampling modes beside the inputs, independent of the
 * classifier. A route regression can leave both bytes and damage intact. */
static void texel_oracle(void)
{
    enum { ALIGNED, FILTERED, AFFINE };
    static const struct {
        os64_geometry_map_t map;
        unsigned mode;
        uint32_t ox, oy;
    } maps[] = {
        {{1,0,0,1,0,0}, ALIGNED,0,0}, {{1,0,0,1,3,2}, ALIGNED,3,1},
        {{1,0,0,1,-8,-5}, ALIGNED,4,3}, {{1,0,0,1,-500,30}, ALIGNED,0,0},
        {{1,0,0,1,500,-30}, ALIGNED,0,0}, {{1,0,0,1,0x1p31,-0x1p31}, ALIGNED,0,0},
        {{1,0,0,1,-2147483649.,0}, FILTERED,2147483649u,0},
        {{1,0,0,1,0,2147483649.}, FILTERED,0,0},
        {{1,0,0,1,-4294967295.,-4294967295.}, FILTERED,UINT32_MAX,UINT32_MAX},
        {{1,0,0,1,-1e120,1e120}, FILTERED,0,0},
        {{1,0,0,1,.5,0}, FILTERED,3,0}, {{1,0,0,1,0,-.25}, FILTERED,0,1},
        {{.5,0,0,1,0,0}, FILTERED,2,2}, {{1,0,0,2,0,0}, FILTERED,1,0},
        {{3.7,0,0,.5,-.35,1.25}, FILTERED,3,2}, {{2,0,0,3.7,-1,-4}, FILTERED,0,1},
        {{-1,0,0,-1,260,8}, FILTERED,0,0}, {{-.5,0,0,-2,35,11}, FILTERED,1,1},
        {{0,0,0,0,4.5,1}, FILTERED,0,0},
        {{1,.1,0,1,0,0}, AFFINE,1,1}, {{1,0,-.2,1,0,0}, AFFINE,1,1},
    };
    enum { W = 267, H = 7, STRIDE = W + 3, N = STRIDE * H };
    uint32_t straight[N], premul[N], dst[N], ref[N];
    draw2d_pixel_t wide[N], dst16[N], ref16[N];
    uint8_t mask[W*H], clip[W*H], rows[H] = {0,255,77,255,0,1,0};
    uint32_t seed = 917;
    for (unsigned i = 0; i < N; ++i) {
        seed = seed * 1664525u + 1013904223u;
        uint32_t p = i%5 == 0 ? seed | 0xff000000u : i%5 == 1 ? 0 : i%5 == 2 ? seed & 0xffffff : seed;
        straight[i] = p;
        wide[i] = draw2d_color(p,65535,65535);
        premul[i] = i%5 == 2 ? p : draw2d_pack(wide[i]);
        if (i < W*H) {
            unsigned x = i%W;
            mask[i] = x < 2 || x >= W-2 || i%7 == 0 ? 0 : i%3 ? 255 : seed >> 24;
            clip[i] = i%4 == 0 ? 0 : i%4 == 1 ? 255 : seed >> 16;
        }
    }
    draw2d_surface_t sources[] = {
        {straight,W,H,STRIDE*4,sizeof(straight),DRAW2D_ARGB8_STRAIGHT},
        {premul,W,H,STRIDE*4,sizeof(premul),DRAW2D_ARGB8_PREMULTIPLIED},
        {wide,W,H,STRIDE*8,sizeof(wide),DRAW2D_ARGB16_PREMULTIPLIED},
    };
    for (size_t k = 0; k < sizeof(maps)/sizeof(*maps); ++k)
    for (unsigned smooth = 0; smooth <= 1; ++smooth)
    for (unsigned src = 0; src < 3; ++src)
    for (unsigned wide_dest = 0; wide_dest <= 1; ++wide_dest)
    for (unsigned form = 0; form < 3; ++form)
    for (unsigned n = 0; n <= DRAW2D_LIGHTER + 3; ++n) {
        draw2d_image_t image = {sources[src], maps[k].map, smooth};
        draw2d_surface_t d = wide_dest ?
            (draw2d_surface_t){dst16,W,H,STRIDE*8,sizeof(dst16),DRAW2D_ARGB16_PREMULTIPLIED} :
            (draw2d_surface_t){dst,W,H,STRIDE*4,sizeof(dst),DRAW2D_ARGB8_PREMULTIPLIED};
        draw2d_surface_t reference = d;
        reference.pixels = wide_dest ? (void *)ref16 : (void *)ref;
        memset(d.pixels, 0x53, d.capacity);
        memcpy(reference.pixels, d.pixels, d.capacity);
        draw2d_composite_t op = {n <= DRAW2D_LIGHTER ? n : DRAW2D_SOURCE_OVER,
                                 n <= DRAW2D_LIGHTER ? 65535 : n == DRAW2D_LIGHTER+1 ? 30123 :
                                 n == DRAW2D_LIGHTER+2 ? 0 : 65534};
        bool single = maps[k].mode == ALIGNED || (!smooth && maps[k].mode != AFFINE);
        bool over = !wide_dest && n == 0 && form != 2;
        draw2d_image_route_t expected = single ?
            (over && src < 2 ? DRAW2D_IMAGE_TEXEL_STORE : DRAW2D_IMAGE_TEXEL_BLEND) :
            (over && src == 0 && maps[k].mode == FILTERED ? DRAW2D_IMAGE_SCALED : DRAW2D_IMAGE_GENERAL);
        const uint8_t *cl = form == 2 ? clip : NULL;
        CHECK(draw2d_image_route(d.format,&image,op,cl != NULL) == expected);
        uint32_t ox = maps[k].ox, oy = maps[k].oy;
        draw2d_damage_t got;
        if (!form)
            CHECK(draw2d_paint_image_rows_at(&d,rows,H,&image,ox,oy,op,W*H,&got) == DRAW2D_OK);
        else
            CHECK(draw2d_paint_image_at(&d,mask,cl,W*H,&image,ox,oy,op,W*H,&got) == DRAW2D_OK);
        draw2d_damage_t want = draw2d_paint_general(&reference,form ? mask : rows,cl,
            (draw2d_solid_t){0},op,&image,NULL,ox,oy,!form);
        CHECK(!memcmp(d.pixels,reference.pixels,d.capacity));
        CHECK(got.x0 == want.x0 && got.y0 == want.y0 && got.x1 == want.x1 && got.y1 == want.y1);
    }
}
