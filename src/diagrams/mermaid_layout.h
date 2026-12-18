#ifndef MDV_MERMAID_LAYOUT_H
#define MDV_MERMAID_LAYOUT_H

#include "mermaid_model.h"

/* Text measuring for the layout (the renderer passes SDL_ttf here). */
typedef struct MermaidMetrics {
    void *ctx;
    float (*text_w)(void *ctx, const char *s, size_t n, uint8_t style); /* MERMAID_TXT_* */
    float line_h;             /* distance between two lines of text */
    float small_line_h;       /* the same for MERMAID_TXT_SMALL */
    float font_px;
    float scale;              /* 1.0 = 96 DPI; every distance is multiplied by it */
} MermaidMetrics;

/* Places a parsed diagram: flowcharts and class diagrams get a layered
 * (Sugiyama-style) layout, sequence diagrams a column per participant,
 * gantt charts a row per task. The scene points
 * into doc's strings (it adds a few, like autonumbers, to doc's arena), so
 * keep doc alive while the scene is used. */
bool mermaid_layout(MermaidDoc *doc, const MermaidMetrics *m, MermaidScene *out);

/* The outline of a node shape in the box (x, y, w, h) as a polygon
 * (x, y pairs); returns the number of points (at most max). s is the
 * scale, for fixed-size details. */
int mermaid_shape_outline(MermaidShape shape, float x, float y, float w, float h, float s,
                          float *pts, int max);

#endif
