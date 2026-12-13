#ifndef MDV_VIEW_H
#define MDV_VIEW_H

#include <SDL3/SDL.h>
#include <SDL3_ttf/SDL_ttf.h>
#include "document.h"
#include "images.h"
#include "theme.h"

/* A run of text (or an image) placed by the layout engine. Positions are
 * relative to the owning paragraph's origin. TTF_Text objects are created
 * lazily the first time a fragment is drawn. */
typedef struct Frag {
    float x, y, w, h;         /* w includes pad_l / pad_r */
    float pad_l, pad_r;       /* room kept for an inline code background */
    float ax, ay;             /* absolute document position (selection) */
    int item;                 /* owning item index */
    uint32_t str, len;        /* absolute offset into Document.strings */
    TTF_Font *font;
    TTF_Text *text;
    SDL_Color color;
    uint16_t style;
    bool joined;              /* continues the word of the previous fragment (broken
                                 because it was wider than the line) */
    uint32_t url, url_len;
    uint32_t href, href_len;  /* image inside a link: the link's target */
    Image *img;
    struct MathBox *math;     /* a typeset formula (ST_MATH): drawn instead of the text */
} Frag;

typedef struct Para {
    int first, count;         /* range in View.frags */
    float w, h;
} Para;

typedef struct ViewCell {
    Para para;
    float x, y;               /* relative to the item origin */
} ViewCell;

typedef struct ViewItem {
    const Block *block;
    Para para;
    Para marker;
    Para lang;                /* code: the language label; alerts: the title word */
    Para icon;                /* alerts: the title icon */
    ViewCell *cells;          /* tables */
    float *col_w;
    float *row_h;
    float x, y, w, h;         /* text box, document coordinates (pixels) */
    float box_y, box_h;       /* background box (code, tables) */
    float hscroll;            /* code blocks: horizontal scroll of long lines */
    /* ```mermaid blocks drawn as diagrams (mermaid_render.h); NULL when
     * the block is shown as code. Parsed when the block is first laid out. */
    struct MermaidDiagram *mermaid;
    bool mermaid_tried;
    bool show_code;           /* the diagram's toggle button chose the code */
    float diagram_w, diagram_h;
} ViewItem;

/* A position in the laid-out text: fragment index + byte offset in it.
 * Fragments are stored in document order, so positions compare simply. */
typedef struct SelPos {
    int frag;
    uint32_t off;
} SelPos;

typedef struct View {
    TTF_TextEngine *engine;
    Theme theme;
    Document *doc;
    ViewItem *items;
    int item_count;
    int laid;                 /* items [0, laid) have a layout */
    float next_y;             /* where item `laid` goes */

    Frag *frags;
    int frag_count, frag_cap;

    float scale;              /* display scale, 1.0 = 96 DPI */
    float body_px;            /* body text size at 100%, VIEW_BODY_PX_MIN..MAX (16) */
    float width, height;      /* viewport, pixels */
    float scroll;
    float content_height;     /* of the laid-out part (grows) */

    TTF_Text *msg_title;
    TTF_Text *msg_body;

    bool has_sel;
    SelPos sel_anchor, sel_focus;

    /* Every match of the search, tinted (view_set_highlight). hl holds
     * start / end pairs, found again when the frags change. */
    char hl_query[256];
    SelPos *hl;
    int hl_count, hl_cap;
    int hl_frags;             /* frag_count hl was found for, -1 = stale */

    /* Copy button of code blocks: shown on the block under the mouse. */
    int hover_code;           /* item index, -1 = none */
    bool hover_button;        /* the mouse is on the button itself */
    bool hover_diagram;       /* ... on the "open diagram" button beside it */
    bool hover_toggle;        /* ... on the diagram / code toggle button */
    int copied_item;          /* shows a check mark until cleared, -1 = none */
    TTF_Text *icon_copy, *icon_check, *icon_diagram, *icon_code, *icon_graph;

    /* Body text in Source Serif 4 instead of Open Sans (F7, --serif, the "Aa"
     * button). Change it with view_set_serif(). */
    bool serif;
    bool mouse_inside;        /* the mouse is over the preview */
    /* Overlay scroll bar on the right edge: thin, wider while the mouse is
     * near it or its thumb is being dragged. */
    bool hover_scrollbar;
    bool scrollbar_drag;
    float scrollbar_grab;     /* mouse y minus thumb top, while dragging */
    bool exporting;           /* drawing for F12: no scroll bar */
    /* Typeset formulas by (source, style, size); frags point into it.
     * Entries no layout used are dropped when a new layout starts. */
    struct ViewMath *math;
    int math_count, math_cap;
} View;

void view_init(View *v, TTF_TextEngine *engine, const Theme *theme);
void view_destroy(View *v);

/* Takes ownership of doc (may be NULL). keep_scroll keeps the position
 * (live preview); otherwise the view starts at the top. */
void view_set_document(View *v, Document *doc, bool keep_scroll);

/* New viewport size / scale. Lays out what is visible now; the rest of the
 * document follows in view_layout_more() calls. */
void view_layout(View *v, float width, float height, float scale);

/* Images finished loading: re-layout keeping the position. */
void view_relayout(View *v);

/* Continues the incremental layout for about budget_ms. Returns true while
 * more remains. */
bool view_layout_more(View *v, Uint64 budget_ms);
bool view_layout_pending(const View *v);

void view_scroll_by(View *v, float dy);
/* Scrolls the code block under viewport position (x, y) sideways by dx
 * pixels. Returns false if there is no code block there or its lines all
 * fit (the caller can then use the event for something else). */
bool view_hscroll_at(View *v, float x, float y, float dx);
void view_scroll_to(View *v, float y);
void view_scroll_to_end(View *v);
/* Scrolls so the block containing source line `line` (1-based) is on top. */
void view_scroll_to_line(View *v, int line);
/* Scrolls so item (= block) idx starts at the top of the viewport. */
void view_scroll_to_item(View *v, int idx);
/* Scrolled all the way down (and not at the top). */
bool view_at_end(const View *v);
/* The source line shown at the top of the viewport (1-based). */
int view_top_line(const View *v);
float view_line_height(const View *v);

/* Copy button of code blocks. view_hover updates which block shows the
 * button for the mouse at viewport position (x, y) (pass a negative x when
 * the mouse left the viewer) and returns true when a redraw is needed. */
bool view_hover(View *v, float x, float y);
/* Item index of the copy button under (x, y), -1 if none. */
int view_copy_button_at(View *v, float x, float y);
/* Diagram code blocks (```mermaid, ```plantuml, ...) also get a button
 * that opens the diagram on a web site. Item index of that button under
 * (x, y), -1 if none. */
int view_diagram_button_at(View *v, float x, float y);
/* Site that renders the item's diagram ("mermaid.live"), NULL if none. */
const char *view_diagram_site(View *v, int item);
/* URL showing the item's diagram (SDL_free it), NULL if not a diagram. */
char *view_diagram_url(View *v, int item);
/* Blocks mdv draws as diagrams have a button that switches between the
 * diagram and its code. Item index of that button under (x, y), -1 if
 * none. */
int view_toggle_button_at(View *v, float x, float y);
/* Whether the item shows the code now. */
bool view_shows_code(const View *v, int item);
/* Switches the item between diagram and code, keeping the position. */
void view_toggle_code(View *v, int item);
/* The raw code of a code block item (SDL_free it), NULL if not one. */
char *view_code_text(View *v, int item);
/* Shows a check mark on the item's button (-1 removes it). */
void view_set_copied(View *v, int item);

/* Switches the body text between Open Sans and Source Serif 4, keeping the
 * scroll position. Returns true when it changed. */
bool view_set_serif(View *v, bool serif);

/* Base text size of the preview in px at 100% zoom and scale (default 16),
 * rounded and clamped; every text size of the page follows it, margins and
 * the page width do not. Returns true when it changed (and lays out again). */
#define VIEW_BODY_PX_DEFAULT 16.0f
#define VIEW_BODY_PX_MIN 10.0f
#define VIEW_BODY_PX_MAX 32.0f
bool view_set_body_px(View *v, float px);

/* Link under a viewport position (pixels); returns false if none. */
bool view_link_at(View *v, float x, float y, const char **url, size_t *len);

void view_draw(View *v, SDL_Renderer *r);
/* Scroll bar, in viewport pixels. view_scrollbar_press() returns false when
 * (x, y) is not on the bar; on the thumb it starts a drag, on the track it
 * pages towards the mouse. */
bool view_scrollbar_press(View *v, float x, float y);
void view_scrollbar_drag(View *v, float y);
void view_scrollbar_release(View *v);
/* The code block button under the mouse, viewport pixels: 0 none, 1 the
 * copy button, 2 the "open diagram" button. */
int view_hovered_button_rect(const View *v, SDL_FRect *out);
/* Lays out the whole document now (which also requests every image). */
void view_layout_all(View *v);
/* The narrowest preview width with no wasted margin: the text column's
 * maximum plus the side margins (mdv --png's default width). */
float view_natural_width(float scale);
/* Draws the whole document into a new surface (F12, save as PNG). On
 * failure returns NULL and sets *error. */
SDL_Surface *view_render_surface(View *v, SDL_Renderer *r, const char **error);

/* Text selection; x/y are viewport pixels. */
void view_select_start(View *v, float x, float y);
void view_select_extend(View *v, float x, float y);
void view_select_all(View *v);
void view_select_clear(View *v);
bool view_has_selection(const View *v);
/* Selected text as UTF-8 (SDL_free it), NULL when nothing is selected. */
char *view_selection_text(View *v);
/* The selection as an HTML fragment (headings, lists, emphasis, links,
 * code with its colours, tables), for rich-text paste. SDL_free it. */
char *view_selection_html(View *v);
/* Start of the selection (the current search match). */
SelPos view_selection_start(const View *v);

/* Search: the first visible text position, and a search for q from `from`
 * forwards or backwards, wrapping around. A match becomes the selection and
 * is scrolled into view. Case-insensitive unless q has a capital letter. */
SelPos view_top_pos(View *v);
/* index / total (either may be NULL): which match it is, counted from the
 * top of the document from 1, and how many there are (0 when none). */
bool view_search(View *v, const char *q, SelPos from, bool forward, bool *wrapped, int *index, int *total);
/* Tints every match of q (same case rule as view_search); NULL or "" stops. */
void view_set_highlight(View *v, const char *q);

/* Centered two-line message, used for the welcome and error screens. */
void view_draw_message(View *v, SDL_Renderer *r, const char *title, const char *body);

#endif
