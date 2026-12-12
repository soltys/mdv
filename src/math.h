#ifndef MDV_MATH_H
#define MDV_MATH_H

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>

/* LaTeX math ($x_1$, $$\frac{a}{b}$$, ```math) turned into text that the
 * normal text layout can draw: Greek letters and symbols as Unicode,
 * variables in italics, x_1 / x^2 as <sub> / <sup> runs, \frac{a}{b} as
 * a/b, \sqrt{x} as √x, \mathbb{R} as ℝ, \text{..} upright. Not a TeX
 * engine: fractions stay on one line and scripts do not nest, but
 * formulas read the way they would be written by hand in plain text.
 *
 * Each run of text goes to `emit` with ST_* style bits (ST_ITALIC,
 * ST_BOLD, ST_SUB, ST_SUP). A "\n" run is a line break (\\ in display
 * math). */
typedef void (*MathEmit)(void *ud, const char *s, size_t n, uint16_t style);

void math_render(const char *src, size_t n, bool display, MathEmit emit, void *ud);

/* GitHub's rule for $...$: the text between the dollars must not start or
 * end with a space, and the closing $ must not be followed by a digit
 * ("costs $5 and $10" is not math). src[0, n) is the whole $...$ with
 * delimiters of `delim` dollars; `next` is the character after it (0 at
 * the end). */
bool math_inline_ok(const char *src, size_t n, size_t delim, char next);

#endif
