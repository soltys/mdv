#ifndef MDV_SEARCH_H
#define MDV_SEARCH_H

/* Preview search: "/" or "?" (or Ctrl+F) then text, Enter / Esc; n / N,
 * F3 / Shift+F3 repeat it. Every match is tinted while it is on. */

#include <SDL3/SDL.h>
#include <stdbool.h>
#include "view.h"

typedef struct Search {
    bool active;         /* typing a search */
    bool back, found;
    int index, total;    /* "3 of 12" for the current match */
    char query[256];
    char last[256];      /* the last search, for n / N */
    bool last_back;
    SelPos origin;       /* where the search began */
    float scroll0;
} Search;

void search_begin(bool backward);
/* keep: Enter (keep the match and remember the search), else Esc. */
void search_end(bool keep);
/* n / N: the next match in the search's direction, or against it. */
void search_next(bool reverse);
void search_key(const SDL_KeyboardEvent *k);
void search_text(const char *text);
void search_draw_bar(SDL_Renderer *r);

#endif
