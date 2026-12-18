#ifndef MDV_OVERLAYS_H
#define MDV_OVERLAYS_H

/* Small things drawn over the panes: the toast (a short message at the
 * bottom), the link status bubble (the hovered link's target) and
 * tooltips for buttons. */

#include <SDL3/SDL.h>
#include <stdbool.h>

typedef struct Toast {
    char text[160];
    Uint64 until;        /* SDL_GetTicks() deadline */
} Toast;

void toast_show(const char *msg);            /* for 1.5 s */
void toast_show_ms(const char *msg, Uint32 ms);
/* The toast is on screen now. */
bool toast_visible(void);
void toast_draw(SDL_Renderer *r);

/* The link under the mouse changed (url NULL: none). */
void link_status_set(const char *url, size_t len);
void link_status_draw(SDL_Renderer *r);

/* A click hides the tooltip until the mouse goes to another button. */
void tooltip_hide_for_click(void);
void tooltip_draw(SDL_Renderer *r);

#endif
