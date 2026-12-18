/* COLRv1 colour glyphs (Noto Color Emoji) painted by HarfBuzz's raster
 * library, inside FreeType.
 *
 * FreeType reads COLRv1 but cannot paint it, and SDL_ttf only knows
 * FreeType's bitmaps. So the build (tools/font_trim.c --keep-only-colrv1) gives the
 * emoji font a tiny stand-in SVG table: every COLRv1 glyph points to one
 * empty document that starts with COLR_MARKER. FreeType hands such glyphs
 * to the SVG renderer hooks, and SDL_ttf installs these hooks instead of
 * plutosvg's (cmake/Dependencies.cmake). For a stand-in document they size
 * and paint the glyph from the COLR table with hb-raster; real SVG glyphs
 * (none in mdv's fonts today) still go to plutosvg.
 *
 * The font's bytes come from mdv_colr_register() (src/render/fonts.c, when the
 * emoji font is unpacked): FreeType's face reads it through a stream, and
 * one HarfBuzz font over the same bytes serves every size. */
#include "colr.h"

#include <SDL3/SDL.h>
#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_OTSVG_H
#include <hb.h>
#include <hb-ot.h>
#include <hb-raster.h>

#define COLR_MARKER "<svg id=\"mdv-colrv1\""

static SDL_Mutex *lock;
static SDL_InitState init_state;
static hb_font_t *font;           /* over the registered bytes, scale = upem */
static float upem;

/* Stand-in for the glyph being loaded, between preset_slot and render. */
typedef struct State {
    const SVG_RendererHooks *svg;  /* plutosvg's hooks */
    FT_Pointer svg_state;
    bool colr;                     /* the cached glyph is a COLRv1 one */
    float scale;                   /* pixels per font unit */
    hb_raster_extents_t extents;
} State;

static void ensure_init(void)
{
    if (SDL_ShouldInit(&init_state)) {
        lock = SDL_CreateMutex();
        SDL_SetInitialized(&init_state, true);
    }
}

void mdv_colr_register(const void *data, size_t size)
{
    ensure_init();
    SDL_LockMutex(lock);
    if (!font && data && size) {
        hb_blob_t *blob = hb_blob_create((const char *)data, (unsigned)size,
                                         HB_MEMORY_MODE_READONLY, NULL, NULL);
        hb_face_t *face = hb_face_create(blob, 0);
        hb_blob_destroy(blob);
        if (hb_ot_color_has_paint(face)) {
            font = hb_font_create(face);
            upem = (float)hb_face_get_upem(face);
        }
        hb_face_destroy(face);
    }
    SDL_UnlockMutex(lock);
}

static bool is_stand_in(FT_GlyphSlot slot)
{
    const FT_SVG_Document doc = (FT_SVG_Document)slot->other;
    const size_t n = sizeof COLR_MARKER - 1;
    return doc && doc->svg_document_length >= n && SDL_memcmp(doc->svg_document, COLR_MARKER, n) == 0;
}

/* Paint context for this glyph at this size: base transform from font
 * units to pixels (y up) and the glyph's box in pixels. */
static hb_raster_paint_t *begin(float scale, FT_UInt glyph, hb_raster_extents_t *extents)
{
    hb_glyph_extents_t ge;
    if (!font || !hb_font_get_glyph_extents(font, glyph, &ge)) return NULL;
    hb_raster_paint_t *paint = hb_raster_paint_create_or_fail();
    if (!paint) return NULL;
    hb_raster_paint_set_transform(paint, scale, 0, 0, scale, 0, 0);
    if (!hb_raster_paint_set_glyph_extents(paint, &ge) ||
        !hb_raster_paint_get_extents(paint, extents)) {
        hb_raster_paint_destroy(paint);
        return NULL;
    }
    return paint;
}

static FT_Error colr_preset(FT_GlyphSlot slot, FT_Bool cache, State *st)
{
    const FT_SVG_Document doc = (FT_SVG_Document)slot->other;
    /* Font units -> 26.6 pixels is x_scale / 0x10000. */
    const float scale = (float)doc->metrics.x_scale / 65536.0f / 64.0f;
    hb_raster_extents_t ext;
    SDL_LockMutex(lock);
    hb_raster_paint_t *paint = begin(scale, slot->glyph_index, &ext);
    SDL_UnlockMutex(lock);
    if (!paint) return FT_Err_Invalid_SVG_Document;
    hb_raster_paint_destroy(paint);

    /* hb-raster's image is y-up with its bottom-left at the origin. */
    slot->bitmap_left = ext.x_origin;
    slot->bitmap_top = ext.y_origin + (int)ext.height;
    slot->bitmap.width = ext.width;
    slot->bitmap.rows = ext.height;
    slot->bitmap.pitch = (int)ext.width * 4;
    slot->bitmap.pixel_mode = FT_PIXEL_MODE_BGRA;
    slot->metrics.width = (FT_Pos)ext.width * 64;
    slot->metrics.height = (FT_Pos)ext.height * 64;
    slot->metrics.horiBearingX = (FT_Pos)slot->bitmap_left * 64;
    slot->metrics.horiBearingY = (FT_Pos)slot->bitmap_top * 64;
    slot->metrics.vertBearingX = slot->metrics.horiBearingX - slot->metrics.horiAdvance / 2;
    slot->metrics.vertBearingY = (slot->metrics.vertAdvance - slot->metrics.height) / 2;
    if (slot->metrics.vertAdvance == 0) slot->metrics.vertAdvance = slot->metrics.height * 6 / 5;
    if (cache) {
        st->colr = true;
        st->scale = scale;
        st->extents = ext;
    }
    return FT_Err_Ok;
}

static FT_Error colr_render(FT_GlyphSlot slot, State *st)
{
    st->colr = false;
    hb_raster_extents_t ext;
    SDL_LockMutex(lock);
    hb_raster_paint_t *paint = begin(st->scale, slot->glyph_index, &ext);
    hb_raster_image_t *img = NULL;
    if (paint) {
        hb_raster_paint_glyph(paint, font, slot->glyph_index);
        img = hb_raster_paint_render(paint);
    }
    SDL_UnlockMutex(lock);
    if (!img) {
        if (paint) hb_raster_paint_destroy(paint);
        return FT_Err_Invalid_SVG_Document;
    }
    hb_raster_extents_t got;
    hb_raster_image_get_extents(img, &got);
    const uint8_t *src = hb_raster_image_get_buffer(img);
    const unsigned w = SDL_min(got.width, slot->bitmap.width);
    const unsigned h = SDL_min(got.height, slot->bitmap.rows);
    /* Premultiplied BGRA both sides; flip y-up rows into FreeType's
     * top-down bitmap. */
    for (unsigned y = 0; y < h; ++y) {
        SDL_memcpy(slot->bitmap.buffer + (size_t)y * (size_t)slot->bitmap.pitch,
                   src + (size_t)(got.height - 1 - y) * got.stride, (size_t)w * 4);
    }
    hb_raster_image_destroy(img);
    hb_raster_paint_destroy(paint);
    slot->bitmap.pixel_mode = FT_PIXEL_MODE_BGRA;
    slot->bitmap.num_grays = 256;
    slot->format = FT_GLYPH_FORMAT_BITMAP;
    return FT_Err_Ok;
}

/* ------------------------------------------- FreeType SVG renderer hooks -- */

const void *plutosvg_ft_svg_hooks(void);

static FT_Error hook_init(FT_Pointer *data)
{
    ensure_init();
    State *st = (State *)SDL_calloc(1, sizeof *st);
    if (!st) return FT_Err_Out_Of_Memory;
    st->svg = (const SVG_RendererHooks *)plutosvg_ft_svg_hooks();
    if (st->svg && st->svg->init_svg(&st->svg_state)) st->svg = NULL;
    *data = st;
    return FT_Err_Ok;
}

static void hook_free(FT_Pointer *data)
{
    State *st = (State *)*data;
    if (!st) return;
    if (st->svg) st->svg->free_svg(&st->svg_state);
    SDL_free(st);
}

static FT_Error hook_render(FT_GlyphSlot slot, FT_Pointer *data)
{
    State *st = (State *)*data;
    if (st->colr) return colr_render(slot, st);
    return st->svg ? st->svg->render_svg(slot, &st->svg_state) : FT_Err_Invalid_SVG_Document;
}

static FT_Error hook_preset(FT_GlyphSlot slot, FT_Bool cache, FT_Pointer *data)
{
    State *st = (State *)*data;
    if (cache) st->colr = false;
    if (is_stand_in(slot)) return colr_preset(slot, cache, st);
    return st->svg ? st->svg->preset_slot(slot, cache, &st->svg_state) : FT_Err_Invalid_SVG_Document;
}

static const SVG_RendererHooks hooks = {
    (SVG_Lib_Init_Func)hook_init,
    (SVG_Lib_Free_Func)hook_free,
    (SVG_Lib_Render_Func)hook_render,
    (SVG_Lib_Preset_Slot_Func)hook_preset,
};

const void *mdv_ft_svg_hooks(void)
{
    return &hooks;
}
