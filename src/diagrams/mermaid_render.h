#ifndef MDV_MERMAID_RENDER_H
#define MDV_MERMAID_RENDER_H

/* Mermaid diagrams drawn natively in the preview: what view.c uses.
 * Flowcharts, sequence and class diagrams and Gantt charts; for anything else
 * mermaid_diagram_create() returns NULL and the block stays code (its
 * "open in the browser" button works either way). */

#include <stdbool.h>
#include <stddef.h>
#include <SDL3/SDL.h>
#include <SDL3_ttf/SDL_ttf.h>
#include "theme.h"

typedef struct MermaidDiagram MermaidDiagram;

/* Whether a fenced code block's info string means Mermaid. */
bool mermaid_is_lang(const char *lang, size_t len);

/* Parses the block's source (pure C, no fonts); NULL when the diagram
 * type is not drawn natively or there is nothing to draw. */
MermaidDiagram *mermaid_diagram_create(const char *src, size_t len);

/* Lays the diagram out for the display scale (main thread: measures text
 * with SDL_ttf). Cheap when the scale did not change. Returns false if
 * there is nothing to draw; *w and *h get its size in pixels. */
bool mermaid_diagram_layout(MermaidDiagram *d, float scale, float *w, float *h);

/* Draws it with its top-left corner at (x, y), in the theme's code block
 * colours (Catppuccin). */
void mermaid_diagram_draw(MermaidDiagram *d, SDL_Renderer *r, TTF_TextEngine *engine, const Theme *theme,
                          float x, float y);

void mermaid_diagram_destroy(MermaidDiagram *d);

#endif
