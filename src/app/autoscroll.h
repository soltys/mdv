#ifndef MDV_AUTOSCROLL_H
#define MDV_AUTOSCROLL_H

#include <SDL3/SDL.h>
#include "theme.h"
#include "view.h"

/* Middle-click autoscroll in the preview, like a browser: a mark stays
 * where the middle button was clicked and the page scrolls up or down
 * while the mouse is above or below it, faster the farther away.
 * Released after a drag, the middle button ends it; after a plain click
 * it lasts until the next click, key or wheel turn. */
typedef struct Autoscroll {
    bool active;
    bool held;            /* the middle button is still down since it began */
    bool dragged;         /* ... and the mouse left the dead zone meanwhile */
    float x, y;           /* origin, window pixels */
    Uint64 tick;          /* SDL_GetTicksNS() of the last step */
} Autoscroll;

/* Starts at window pixel (x, y). False when the document is too short to
 * scroll (a browser shows no mark either). */
bool autoscroll_start(Autoscroll *a, const View *v, float x, float y);
void autoscroll_stop(Autoscroll *a);

/* Once a frame while active: how far to scroll now, in pixels (negative
 * is up). scale is the display scale. */
float autoscroll_step(Autoscroll *a, SDL_Window *w, float scale);

/* N / S resize cursor by the scrolling direction, NS in the dead zone. */
SDL_SystemCursor autoscroll_cursor(const Autoscroll *a, SDL_Window *w, float scale);

/* Input while active: true when the event is used up. Keys, clicks and the
 * wheel stop it (check a->active afterwards); so does losing focus. */
bool autoscroll_event(Autoscroll *a, const SDL_Event *e);

/* The mark at the origin, in window pixels (viewport unset). */
void autoscroll_draw(const Autoscroll *a, SDL_Renderer *r, const Theme *th, SDL_Window *w, float scale);

#endif
