// test_libflow_fonts.c — the font backend libflow's layout dumps are
// computed against by hand.
//
// tools/fonts' fake backend proves the text ENGINE and deliberately does
// not scale with the pixel size; a layout test needs the opposite — an h1
// has to be taller than a paragraph — and needs every number a pencil can
// reach. So here every metric is a simple fraction of the pixel size H:
//
//   ascent 3H/4, descent H/4, line height 5H/4 (16px: 12, 4, 20)
//   advance, proportional faces: H/4 for a space and for the narrow
//   glyphs  i l j t f r 1 . , : ; ' ! |  (16px: 4)
//                                H*3/4 for  m w M W @  (16px: 12)
//                                H/2 for everything else (16px: 8)
//   advance, the monospace face: H/2 for every glyph (16px: 8)
//   average advance H/2; widest extent H*3/4, the monospace face's H/2
//
// No kerning, and no ink — every glyph is zero-area — but one: the
// inverted question mark (U+00BF) inks 8 pixels left of its origin, an
// italic's bearing, so a case can see ink past an advance; its coverage
// is all 0, since nothing here rasterises. Every scalar from U+0020 up is
// present. The single-byte fixture names are S serif,
// A sans, M mono; bold and italic change nothing but the label.

#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "os64/font_backend.h"
#include "test_libflow_fonts.h"

struct os64_font_engine {
    os64_font_memory_t memory;
    uint32_t faces, glyphs;
};

struct os64_font_face {
    os64_font_engine_t *engine;
    uint8_t kind;
    bool wide;
    uint32_t px;
};

struct os64_font_glyph {
    os64_font_engine_t *engine;
    os64_font_pos_t advance;
    uint32_t px;
    bool overhangs;
};

#define OVERHANG_PX 8
static const uint8_t kNoCoverage[256 * 64];

static void *mem_alloc(os64_font_engine_t *e, size_t n)
{
    return e->memory.alloc(e->memory.context, n);
}

static void mem_free(os64_font_engine_t *e, void *p, size_t n)
{
    e->memory.free(e->memory.context, p, n);
}

static os64_font_status_t engine_create(const os64_font_engine_options_t *o,
                                        os64_font_engine_t **out)
{
    *out = NULL;
    if (o == NULL || o->memory.alloc == NULL || o->memory.free == NULL)
        return OS64_FONT_BAD_ARGUMENT;
    os64_font_engine_t *e = o->memory.alloc(o->memory.context, sizeof(*e));
    if (e == NULL)
        return OS64_FONT_NO_MEMORY;
    memset(e, 0, sizeof(*e));
    e->memory = o->memory;
    *out = e;
    return OS64_FONT_OK;
}

static os64_font_status_t engine_destroy(os64_font_engine_t *e)
{
    if (e == NULL)
        return OS64_FONT_OK;
    if (e->faces != 0 || e->glyphs != 0)
        return OS64_FONT_BUSY;
    mem_free(e, e, sizeof(*e));
    return OS64_FONT_OK;
}

static os64_font_status_t engine_stats(os64_font_engine_t *e, os64_font_engine_stats_t *out)
{
    memset(out, 0, sizeof(*out));
    out->live_faces = e->faces;
    out->live_glyphs = e->glyphs;
    return OS64_FONT_OK;
}

// Synthetic static SFNT, latn default, liga: fi -> W. At 16px this
// changes two 4px glyphs into a single 12px glyph.
const uint8_t flow_test_ligatures[108] = {
    0,1,0,0, 0,1,0,16,0,0,0,0, 'G','S','U','B',0,0,0,0, 0,0,0,28, 0,0,0,80,
    0,1,0,0, 0,10,0,30,0,44,
    0,1,'l','a','t','n',0,8, 0,4,0,0, 0,0,255,255,0,1,0,0,
    0,1,'l','i','g','a',0,8, 0,0,0,1,0,0,
    0,1,0,4, 0,4,0,0,0,1,0,8, 0,1,0,8,0,1,0,14,
    0,1,0,1,0,'f', 0,1,0,4, 0,'W',0,2,0,'i'
};

static os64_font_status_t face_open(os64_font_engine_t *e, const uint8_t *bytes, size_t length,
                                    const os64_font_face_options_t *o, os64_font_face_t **out)
{
    *out = NULL;
    bool ligatures = length == sizeof(flow_test_ligatures) && !memcmp(bytes, flow_test_ligatures, length);
    if (!ligatures && (length != 1 || (bytes[0] != 'S' && bytes[0] != 'A' && bytes[0] != 'M')))
        return OS64_FONT_UNSUPPORTED;
    os64_font_face_t *f = mem_alloc(e, sizeof(*f));
    if (f == NULL)
        return OS64_FONT_NO_MEMORY;
    f->engine = e;
    f->wide = false;
    f->kind = ligatures ? 'A' : bytes[0];
    f->px = o->pixel_height;
    e->faces++;
    *out = f;
    return OS64_FONT_OK;
}

// V is the layout fixture's two-axis web font. Its uppercase A grows
// with weight. The other fixtures keep the static opener's metrics.
static os64_font_status_t face_open_instance(os64_font_engine_t *e, const uint8_t *bytes, size_t length,
    const os64_font_face_options_t *o, const os64_font_setting_t *settings, size_t n,
    os64_font_instance_t *instance, os64_font_face_t **out)
{
    *instance = (os64_font_instance_t){0};
    if (length != 1 || bytes[0] != 'V')
        return face_open(e, bytes, length, o, out);
    instance->count = 2;
    instance->axes[0] = (os64_font_axis_t){0x77676874,100<<16,400<<16,900<<16,400<<16,0};
    instance->axes[1] = (os64_font_axis_t){0x4c494654,-65536,0,65536,0,0};
    for (size_t i = 0; i < n; i++)
        for (uint32_t j = 0; j < instance->count; j++)
            if (settings[i].tag == instance->axes[j].tag)
                instance->axes[j].value = settings[i].value;
    os64_font_status_t st = face_open(e, (const uint8_t *)"A", 1, o, out);
    if (st == OS64_FONT_OK)
        (*out)->wide = instance->axes[0].value >= 600 * 65536;
    return st;
}

static void face_close(os64_font_face_t *f)
{
    if (f == NULL)
        return;
    f->engine->faces--;
    mem_free(f->engine, f, sizeof(*f));
}

static os64_font_status_t face_info(os64_font_face_t *f, os64_font_face_info_t *out)
{
    memset(out, 0, sizeof(*out));
    out->glyph_count = 0x110000;
    out->flags = f->kind == 'M' ? OS64_FONT_FACE_FIXED_WIDTH : 0;
    const char *family = f->kind == 'S' ? "Test Serif" : f->kind == 'A' ? "Test Sans" : "Test Mono";
    memcpy(out->family, family, strlen(family) + 1);
    memcpy(out->style, "Regular", 8);
    int32_t h = (int32_t)f->px * OS64_FONT_UNIT;
    out->ascent = h * 3 / 4;
    out->descent = h / 4;
    out->line_height = h * 5 / 4;
    out->avg_advance = h / 2;
    out->max_extent = f->kind == 'M' ? h / 2 : h * 3 / 4;
    return OS64_FONT_OK;
}

static os64_font_status_t lookup(os64_font_face_t *f, uint32_t scalar, uint32_t *index)
{
    (void)f;
    *index = 0;
    if (scalar < 0x20 || scalar == 0x7F || scalar >= 0x110000)
        return OS64_FONT_MISSING;
    *index = scalar;
    return OS64_FONT_OK;
}

static os64_font_status_t pair_adjust(os64_font_face_t *f, uint32_t left, uint32_t right,
                                      os64_font_pos_t *delta)
{
    (void)f;
    *delta = 0;
    return left == 0 || right == 0 ? OS64_FONT_BAD_ARGUMENT : OS64_FONT_OK;
}

static os64_font_pos_t advance(const os64_font_face_t *f, uint32_t scalar)
{
    int32_t h = (int32_t)f->px * OS64_FONT_UNIT;
    if (f->kind == 'M')
        return h / 2;
    if (scalar < 0x80 && strchr(" iljtfr1.,:;'!|", (int)scalar) != NULL)
        return h / 4;
    if (scalar < 0x80 && strchr("mwMW@", (int)scalar) != NULL)
        return h * 3 / 4;
    return h / 2;
}

static os64_font_status_t render(os64_font_face_t *f, uint32_t index, os64_font_glyph_t **out)
{
    *out = NULL;
    if (index == 0)
        return OS64_FONT_BAD_ARGUMENT;
    os64_font_glyph_t *g = mem_alloc(f->engine, sizeof(*g));
    if (g == NULL)
        return OS64_FONT_NO_MEMORY;
    g->engine = f->engine;
    g->advance = advance(f, f->wide && index == 'A' ? 'W' : index);
    g->px = f->px;
    g->overhangs = index == 0xBF;
    f->engine->glyphs++;
    *out = g;
    return OS64_FONT_OK;
}

static os64_font_status_t glyph_view(os64_font_glyph_t *g, os64_font_glyph_view_t *out)
{
    memset(out, 0, sizeof(*out));
    out->advance_x = g->advance;
    uint32_t width = OVERHANG_PX + (uint32_t)(g->advance / OS64_FONT_UNIT);
    uint32_t height = g->px * 3 / 4;
    if (g->overhangs && width * height <= sizeof(kNoCoverage)) {
        out->width = out->stride = width;
        out->height = height;
        out->left = -OVERHANG_PX;
        out->top = -(int32_t)height;
        out->ink = (os64_font_rect_t){-OVERHANG_PX * OS64_FONT_UNIT, -(int32_t)height * OS64_FONT_UNIT,
                                      g->advance, 0};
        out->coverage = kNoCoverage;
    }
    return OS64_FONT_OK;
}

static void glyph_release(os64_font_glyph_t *g)
{
    if (g == NULL)
        return;
    g->engine->glyphs--;
    mem_free(g->engine, g, sizeof(*g));
}

static const os64_font_backend_t s_backend = {
    .revision = OS64_FONT_BACKEND_REVISION,
    .struct_size = sizeof(os64_font_backend_t),
    .engine_create = engine_create,
    .engine_destroy = engine_destroy,
    .engine_stats = engine_stats,
    .face_open = face_open,
    .face_open_instance = face_open_instance,
    .face_close = face_close,
    .face_info = face_info,
    .lookup = lookup,
    .pair_adjust = pair_adjust,
    .render = render,
    .glyph_view = glyph_view,
    .glyph_release = glyph_release,
};

const os64_font_backend_t *flow_test_backend(void)
{
    return &s_backend;
}
