#ifndef MDV_TABBAR_H
#define MDV_TABBAR_H

/* The tab strip: one tab per open file, in a row under the title bar. It
 * is only shown while more than one file is open, so a single file looks
 * the same as before tabs existed. This file only draws the strip and
 * says what is under the mouse; tabs.c owns the tabs themselves. */

#include <stdbool.h>
#include <SDL3/SDL.h>
#include <SDL3_ttf/SDL_ttf.h>
#include "theme.h"

enum { TABPART_NONE, TABPART_TAB, TABPART_CLOSE, TABPART_PLUS };

typedef struct TabLabel {
    TTF_Text *text;
    char *str;            /* what text was made from (ellipsized name) */
} TabLabel;

typedef struct TabBar {
    float scroll;         /* pixels the row is scrolled left (many tabs) */
    int hover;            /* tab under the mouse, -1 = none */
    int hover_part;       /* TABPART_* under the mouse */
    int shown_active;     /* active tab at the last draw (kept in view) */
    /* Geometry of the last draw, window pixels. */
    SDL_FRect area;
    float tabs_end;       /* tabs are clipped here; the "+" column follows */
    SDL_FRect *rects;     /* one per tab, already scrolled */
    SDL_FRect *close;     /* close button of each tab */
    int count, cap;
    SDL_FRect plus;       /* "+" (open a file) after the last tab */
    /* Cached texts. */
    TabLabel *labels;
    int label_cap;
    TTF_Font *font;
    TTF_Text *close_glyph, *plus_glyph;
    TTF_Font *glyph_font;
} TabBar;

/* Height of the strip at this display scale. */
float tabbar_height(float scale);

/* names[i] is the label of tab i (the file name). rect is in window
 * pixels. */
void tabbar_draw(TabBar *tb, SDL_Renderer *r, TTF_TextEngine *engine, const SDL_FRect *rect,
                 const Theme *th, const char *const *names, int count, int active,
                 bool window_active, float scale);

/* What is at window pixel (x, y): returns a TABPART_* and sets *tab for
 * TABPART_TAB / TABPART_CLOSE. */
int tabbar_hit(const TabBar *tb, float x, float y, int *tab);
/* The tab whose slot holds x (for dragging tabs to a new place; y is not
 * checked), -1 if none. */
int tabbar_slot_at(const TabBar *tb, float x);
/* Returns true when the look changed. */
bool tabbar_set_hover(TabBar *tb, int tab, int part);
void tabbar_scroll_by(TabBar *tb, float dx);
/* Labels change (a tab was opened, closed, renamed or moved). */
void tabbar_drop_texts(TabBar *tb);
void tabbar_free(TabBar *tb);

#endif
