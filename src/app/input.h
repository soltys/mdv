#ifndef MDV_INPUT_H
#define MDV_INPUT_H

/* Keyboard and mouse: input_event() handles one SDL event, routing it to
 * the help, search, tabs, the preview or the editor pane. */

#include <SDL3/SDL.h>
#include <stdbool.h>

/* Returns false when mdv should quit. */
bool input_event(const SDL_Event *e);

void input_set_cursor(SDL_SystemCursor id);
void input_set_hand_cursor(bool hand);
/* After scrolling, the content under a still mouse has changed. */
void input_hover_at_mouse(void);
/* Middle-click autoscroll: a step per frame while it is on. */
void input_step_autoscroll(void);
void input_draw_autoscroll(SDL_Renderer *r);

#endif
