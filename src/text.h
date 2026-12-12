#ifndef MDV_TEXT_H
#define MDV_TEXT_H

/* mdv's own SDL_ttf text engine: a glyph atlas like SDL_ttf's renderer text
 * engine, plus ClearType-style subpixel (LCD) glyphs drawn in two passes
 * with custom blend modes, so each colour channel of a pixel gets its own
 * coverage. Falls back to SDL_ttf's grayscale glyphs where the renderer has
 * no custom blending (the software renderer), when Windows has ClearType
 * off, or with MDV_FONT_AA=grayscale. */

#include <stdbool.h>
#include <stddef.h>
#include <SDL3/SDL.h>
#include <SDL3_ttf/SDL_ttf.h>

/* Called by fonts.c for every font it opens: the font file's bytes (alive
 * as long as the font), its size and hinting, so subpixel glyphs can be
 * rasterised from the same outlines SDL_ttf lays out. Unregistered fonts
 * (the colour emoji font) always get SDL_ttf's own glyph images. */
void mdv_text_register_font(TTF_Font *font, const void *data, size_t size, float px,
                           TTF_HintingFlags hinting);

/* Main thread, between frames: these fonts are about to be closed. Drops
 * their subpixel faces and every engine's cached glyphs (and atlas space),
 * so a font later opened at the same address never finds stale glyphs. */
void mdv_text_forget_fonts(TTF_Font *const *fonts, int count);

TTF_TextEngine *mdv_text_engine_create(SDL_Renderer *renderer);
void mdv_text_engine_destroy(TTF_TextEngine *engine);

/* Whether text is drawn with subpixel glyphs now; false while grayscale is
 * forced (PNG export) or unsupported. */
bool mdv_text_subpixel(TTF_TextEngine *engine);
/* Forces grayscale glyphs (true) or restores the default (false). */
void mdv_text_force_grayscale(TTF_TextEngine *engine, bool gray);

/* Replaces TTF_DrawRendererText for texts made with mdv_text_engine_create. */
bool mdv_text_draw(TTF_Text *text, float x, float y);

/* Glyphs drawn by glyph index rather than from text (math: stretched
 * delimiters and size variants have no character). A glyph font is a font
 * file's bytes at one pixel size, rasterised by FreeType without hinting;
 * made once per (bytes, size) and kept for the whole run. Main thread. */
typedef struct MdvGlyphFont MdvGlyphFont;
MdvGlyphFont *mdv_glyph_font(const void *data, size_t size, float px);

typedef struct MdvGlyph {
    MdvGlyphFont *font;
    unsigned int index;   /* glyph index in the font */
    float x, y;           /* pen position on the baseline */
} MdvGlyph;

/* Draws glyphs (any mix of fonts) in one colour, like mdv_text_draw:
 * subpixel where the engine draws text that way, else grayscale. */
bool mdv_text_draw_glyphs(TTF_TextEngine *engine, const MdvGlyph *glyphs, int count, SDL_Color color);

#if MDV_TIMING
/* Startup log: what drawing text cost since the previous call (new glyphs
 * rasterised, atlas uploads, subpixel faces opened), as one short line. */
void mdv_text_timing_take(char *buf, size_t size);
#endif

#endif
