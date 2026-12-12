#ifndef MDV_MATH_H
#define MDV_MATH_H

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include <SDL3/SDL.h>
#include <SDL3_ttf/SDL_ttf.h>

/* LaTeX math ($x_1$, $$\frac{a}{b}$$, ```math) typeset the way TeX does it
 * (the rules of the TeXbook's Appendix G, with the sizes and gaps an
 * OpenType MATH table gives): real fractions, radicals, nested scripts,
 * limits on big operators, stretchy delimiters, accents, matrices and
 * aligned rows. The font is the embedded Noto Sans Math, read through
 * HarfBuzz's hb_ot_math API; glyphs are drawn by index with mdv's text
 * engine (text.c), so they get the same subpixel rendering as text.
 *
 * Nothing here runs for a document without math: the font is opened on
 * the first formula. Main thread only. */

typedef struct MathBox MathBox;

/* Lays out src[0, n) (without the $ delimiters) at `px`, the size of the
 * text around it. `display`: display style ($$..$$, ```math), else text
 * style. Unknown commands are shown as written. NULL only when out of
 * memory or the math font is missing. */
MathBox *math_layout(const char *src, size_t n, bool display, float px);

/* Width, height above the baseline and depth below it, in pixels. */
void math_box_size(const MathBox *box, float *w, float *ascent, float *descent);

/* Draws the box with its baseline's left end at (x, baseline). */
void math_draw(const MathBox *box, TTF_TextEngine *engine, SDL_Renderer *renderer,
               float x, float baseline, SDL_Color color);

void math_free(MathBox *box);

/* GitHub's rule for $...$: the text between the dollars must not start or
 * end with a space, and the closing $ must not be followed by a digit
 * ("costs $5 and $10" is not math). src[0, n) is the whole $...$ with
 * delimiters of `delim` dollars; `next` is the character after it (0 at
 * the end). */
bool math_inline_ok(const char *src, size_t n, size_t delim, char next);

#endif
