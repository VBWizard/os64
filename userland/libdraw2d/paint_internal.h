#ifndef OS64_DRAW2D_PAINT_INTERNAL_H
#define OS64_DRAW2D_PAINT_INTERNAL_H
#include <draw2d/paint.h>

/* The general pixel loop also serves as the host tests' reference.
 * Arguments must have passed paint_mask's admission checks. */
draw2d_damage_t draw2d_paint_general(const draw2d_surface_t *, const uint8_t *coverage,
    const uint8_t *clip, draw2d_solid_t, draw2d_composite_t, const draw2d_image_t *,
    const draw2d_shader_t *, uint32_t origin_x, uint32_t origin_y, bool row_coverage);
#endif
