#ifndef MDV_VIEW_INTERNAL_H
#define MDV_VIEW_INTERNAL_H

/* Shared by the view_*.c files only: sizes, small helpers and the
 * functions one part of the view calls in another. */

#include "view.h"

#define BODY_PX       16.0f /* default body text size (View.body_px) */
#define MAX_WIDTH     920.0f
#define MARGIN        32.0f
#define LIST_INDENT   26.0f
#define QUOTE_INDENT  18.0f
#define DETAILS_INDENT 18.0f /* content of <details>: under the summary text, past its ▼ */
#define CODE_PAD      14.0f
#define CELL_PAD_X    12.0f
#define CELL_PAD_Y    7.0f
/* Line height of body text, as a multiple of the font's line skip. Open Sans
 * and Source Serif 4 have a line skip of ~1.37 em, so 1.25 gives lines
 * ~1.7 em apart (as 1.45 did with Roboto's 1.17 em). */
#define LINE_FACTOR   1.25f
#define CODE_SPAN_PAD 3.0f   /* inline code background beyond the glyphs */
#define KBD_PAD 5.0f         /* <kbd> key cap beyond the glyphs */

extern const float view_heading_scale[7]; /* by heading level, 0 = body */

static inline void set_color(SDL_Renderer *r, SDL_Color c)
{
    SDL_SetRenderDrawColor(r, c.r, c.g, c.b, c.a);
}

/* Blocks whose box_y / box_h hold their full extent: code, tables, and
 * the first paragraph of a GitHub alert (its title is above it->y). */
static inline bool is_boxed(const Block *b)
{
    return b->kind == BLOCK_CODE || b->kind == BLOCK_HTML || b->kind == BLOCK_TABLE || b->alert_title;
}


/* The last block of a GitHub alert: the next one is not in it (another
 * alert starts, or none). The bar stops there and a gap follows. */
static inline bool alert_ends(const View *v, int idx)
{
    if (!v->items[idx].block->alert) return false;
    if (idx + 1 >= v->item_count) return true;
    const Block *n = v->items[idx + 1].block;
    return !n->alert || n->alert_title;
}

/* The diagram a code block draws now: NULL when it has none or its
 * toggle button chose the code. */
static inline struct MermaidDiagram *item_diagram(const ViewItem *it)
{
    return it->show_code ? NULL : it->mermaid;
}

/* Width of what a code block shows: its longest line, or its diagram. */
static inline float item_content_w(const ViewItem *it)
{
    return item_diagram(it) ? it->diagram_w : it->para.w;
}

/* ---------------------------------------------- between the view files -- */

/* view.c */
/* Lays out items up to idx (or until y_limit is passed, if > 0). */
void view_layout_until(View *v, int idx, float y_limit);
/* Lays everything out again, keeping the place on screen at ratio of the height. */
void view_relayout_anchored(View *v, float ratio);
float view_item_top(const ViewItem *it);
/* view_select.c */
void view_sel_range(const View *v, SelPos *a, SelPos *b);
char view_frag_sep(const View *v, int i);
void view_draw_selection(View *v, SDL_Renderer *r);
void view_draw_highlights(View *v, SDL_Renderer *r);

#endif
