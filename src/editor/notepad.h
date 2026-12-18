#ifndef MDV_NOTEPAD_H
#define MDV_NOTEPAD_H

#include <SDL3/SDL.h>

/* A Notepad-style editor pane: a Windows rich edit control in plain-text
 * mode (what Windows 11's Notepad is built on), placed as a child window
 * over the editor rectangle of mdv's window. It is the editor when Neovim
 * is not available, or always with --notepad. Plain text, no wrapping,
 * multi-level undo, Ctrl+S saves; mdv's own shortcuts are handed back to
 * mdv as SDL key events. Elsewhere than Windows notepad_available() is
 * false and the rest does nothing. */

/* Pushed as wake_event with user.code NOTEPAD_EVENT_CODE; call
 * notepad_take_events() for what happened. */
#define NOTEPAD_EVENT_CODE 5
enum {
    NOTEPAD_CHANGED = 1,  /* the text changed (typing, paste, undo) */
    NOTEPAD_SCROLLED = 2, /* the view may have scrolled */
    NOTEPAD_FOCUSED = 4,  /* the editor got keyboard focus (a click) */
};

bool notepad_available(void);
/* Creates the (hidden) pane inside `window`. Once. */
bool notepad_create(SDL_Window *window, Uint32 wake_event);
void notepad_destroy(void);
int notepad_take_events(void);

/* Pixel rectangle inside the window's client area; NULL hides the pane. */
void notepad_set_rect(const SDL_FRect *r);
void notepad_set_font_px(int px);
void notepad_set_colors(SDL_Color bg, SDL_Color fg, bool dark);
/* Gives the pane keyboard focus, or hands it back to mdv's window. */
void notepad_focus(bool want);

/* Shows `path` in the pane. Unsaved text of the file shown before is kept
 * in memory and comes back when that file is shown again. */
bool notepad_open_file(const char *path);
const char *notepad_file(void);
/* The text, UTF-8 with \n line ends (SDL_free it). */
char *notepad_text(size_t *len);
bool notepad_modified(void);
bool notepad_save(void);
/* Files with unsaved text (the one shown included), and saving them all. */
int notepad_unsaved_count(void);
bool notepad_save_all(void);
/* Re-reads the file shown, dropping unsaved text. */
bool notepad_reload(void);
/* The file shown changed on disk: re-read it unless it has unsaved text or
 * is what the pane already holds. True if the text was replaced. */
bool notepad_check_disk(void);

/* Scroll sync. Lines count from 1; at_end: the last line is in view. */
int notepad_top_line(bool *at_end);
/* 0 scrolls to the end. */
void notepad_scroll_to_line(int line);

#endif
