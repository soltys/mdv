#ifndef MDV_ACTIONS_H
#define MDV_ACTIONS_H

/* What the shortcuts (keymap.c) and the title bar buttons do. */

#include <stdbool.h>
#include "keymap.h"

/* Runs a keyboard shortcut's action (arg: see KeyBinding). False when
 * it does not apply now (the key then goes on to the pane). */
bool action_run(Action a, int arg);

/* Ctrl+C: rich text (HTML plus plain text). Ctrl+Shift+C: plain text. */
void action_copy_selection(bool rich);
/* The copy button of code block `item`: its code as plain text. */
void action_copy_code_block(int item);
void action_copy_path(void);         /* F2 */
void action_reload(void);            /* F5 */
void action_toggle_theme(void);      /* F8 */
void action_toggle_serif(void);      /* F7 */
void action_open_dialog(void);       /* Ctrl+O, Ctrl+Shift+N */
void action_save_png_dialog(void);   /* F12 */
/* Preview zoom, 50% to 300% in steps of 10%. */
void action_set_zoom(float zoom);
/* The preview's base text size, 10 to 32 px (saved); zoom multiplies it. */
void action_set_text_size(float px);
void action_toggle_outline(void);    /* Ctrl+Shift+T */

#endif
