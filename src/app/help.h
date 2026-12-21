#ifndef MDV_HELP_H
#define MDV_HELP_H

/* F1: every shortcut, in a panel over the whole window (the list comes
 * from keymap.c). */

#include <SDL3/SDL.h>
#include <stdbool.h>

typedef struct Help {
    bool shown;
    float scroll;        /* its body's scroll offset in px (small windows) */
    float max;           /* largest scroll, set when it is drawn */
} Help;

void help_toggle(void);
/* Display scale times the preview zoom: the help follows Ctrl+= / - / 0. */
float help_scale(void);
void help_scroll_by(float dy);
/* A key while the help is shown; it closes on any key but the ones that
 * scroll it (zoom keys are handled before, in input.c). */
void help_key(SDL_Keycode key);
void help_draw(SDL_Renderer *r);

#endif
