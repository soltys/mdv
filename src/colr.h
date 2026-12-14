#ifndef MDV_COLR_H
#define MDV_COLR_H

/* COLRv1 colour glyphs painted with HarfBuzz's raster library, through
 * FreeType's SVG renderer hooks (see colr.c). */
#include <stddef.h>

/* The bytes of the COLRv1 emoji font; they must stay valid for good. */
void mdv_colr_register(const void *data, size_t size);

/* SVG_RendererHooks that SDL_ttf installs in place of plutosvg's. */
const void *mdv_ft_svg_hooks(void);

#endif
